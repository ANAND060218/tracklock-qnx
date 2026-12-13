#define _QNX_SOURCE 1
#define _POSIX_C_SOURCE 200809L

#include "control.h"
#include "protocol.h"

#include <errno.h>
#include <fcntl.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/iofunc.h>
#include <sys/resmgr.h>
#include <sys/stat.h>
#include <unistd.h>

static vote_control_t *shared_control;
static iofunc_attr_t device_attr;

static int lock_control(void)
{
    int error = pthread_mutex_lock(&shared_control->mutex);
    if (error != 0) {
        errno = error;
        perror("pthread_mutex_lock");
        return 0;
    }
    return 1;
}

static void unlock_control(void)
{
    int error = pthread_mutex_unlock(&shared_control->mutex);
    if (error != 0) {
        errno = error;
        perror("pthread_mutex_unlock");
    }
}

static uint64_t percentile(const uint64_t *buckets, uint64_t samples,
                           unsigned int percent)
{
    uint64_t target = (samples * percent + 99u) / 100u;
    uint64_t total = 0u;
    unsigned int index;

    if (samples == 0u) {
        return 0u;
    }
    for (index = 0u; index < VOTE_HISTOGRAM_BUCKETS; ++index) {
        total += buckets[index];
        if (total >= target) {
            return index == 0u ? 1u : (UINT64_C(1) << index);
        }
    }
    return UINT64_C(1) << (VOTE_HISTOGRAM_BUCKETS - 1u);
}

static int read_status(resmgr_context_t *ctp, io_read_t *message,
                       void *ocb_data)
{
    iofunc_ocb_t *ocb = ocb_data;
    char text[1024];
    uint64_t buckets[VOTE_HISTOGRAM_BUCKETS];
    uint64_t samples;
    uint64_t p50;
    uint64_t p99;
    uint64_t max_us;
    unsigned int length;
    unsigned int amount;
    unsigned int index;
    int formatted;
    int nonblock;
    int result = iofunc_read_verify(ctp, message, ocb, &nonblock);

    if (result != EOK) {
        fprintf(stderr, "interlock read verification failed: %d\n", result);
        return result;
    }
    if (!lock_control()) {
        return _RESMGR_ERRNO(EIO);
    }
    memcpy(buckets, shared_control->histogram, sizeof(buckets));
    samples = shared_control->samples;
    max_us = shared_control->max_us;
    p50 = percentile(buckets, samples, 50u);
    p99 = percentile(buckets, samples, 99u);
    formatted = snprintf(
        text, sizeof(text),
        "mode=%s cycle=%u fault=%u faults=%llu epoch_a=%u epoch_b=%u "
        "p50_us=%llu p99_us=%llu max_us=%llu hist=",
        shared_control->mode == VOTE_NORMAL ? "NORMAL" :
        shared_control->mode == VOTE_SAFE ? "SAFE" : "INIT",
        shared_control->cycle, shared_control->fault,
        (unsigned long long)shared_control->fault_count,
        shared_control->expected_epoch[0], shared_control->expected_epoch[1],
        (unsigned long long)p50, (unsigned long long)p99,
        (unsigned long long)max_us);
    if (formatted < 0 || (size_t)formatted >= sizeof(text)) {
        unlock_control();
        return _RESMGR_ERRNO(EOVERFLOW);
    }
    length = (unsigned int)formatted;
    for (index = 0u; index < VOTE_HISTOGRAM_BUCKETS; ++index) {
        int appended = snprintf(
            text + length, sizeof(text) - length, "%s%llu",
            index == 0u ? "" : ",",
            (unsigned long long)buckets[index]);
        if (appended < 0 ||
            (size_t)appended >= sizeof(text) - length) {
            unlock_control();
            return _RESMGR_ERRNO(EOVERFLOW);
        }
        length += (unsigned int)appended;
    }
    if (length + 1u >= sizeof(text)) {
        unlock_control();
        return _RESMGR_ERRNO(EOVERFLOW);
    }
    text[length++] = '\n';
    text[length] = '\0';
    unlock_control();
    if (message->i.nbytes == 0u || ocb->offset < 0 ||
        (uint64_t)ocb->offset >= length) {
        return _IO_SET_READ_NBYTES(ctp, 0);
    }
    amount = length - (unsigned int)ocb->offset;
    if (amount > message->i.nbytes) {
        amount = message->i.nbytes;
    }
    SETIOV(ctp->iov, text + ocb->offset, amount);
    ocb->offset += amount;
    _IO_SET_READ_NBYTES(ctp, amount);
    return _RESMGR_NPARTS(1);
}

static int write_command(resmgr_context_t *ctp, io_write_t *message,
                         void *ocb_data)
{
    iofunc_ocb_t *ocb = ocb_data;
    char command[80];
    size_t count = message->i.nbytes;
    ssize_t received;
    int nonblock;
    int result = iofunc_write_verify(ctp, message, ocb, &nonblock);

    if (result != EOK) {
        fprintf(stderr, "interlock write verification failed: %d\n", result);
        return result;
    }
    if (count == 0u || count >= sizeof(command)) {
        return _RESMGR_ERRNO(EINVAL);
    }
    received = resmgr_msgread(ctp, command, count, sizeof(message->i));
    if (received != (ssize_t)count) {
        return _RESMGR_ERRNO(EIO);
    }
    (void)ocb;
    command[count] = '\0';
    fprintf(stderr, "interlock command bytes=%lu text=%s\n",
            (unsigned long)count, command);
    if (strcmp(command, "reset") == 0 || strcmp(command, "reset\n") == 0) {
        if (!lock_control()) {
            return _RESMGR_ERRNO(EIO);
        }
        if (shared_control->latest_occ != 0u) {
            unlock_control();
            return _RESMGR_ERRNO(EBUSY);
        }
        shared_control->reset_pending = 1u;
        unlock_control();
    } else if (strcmp(command, "stats reset") == 0 ||
               strcmp(command, "stats reset\n") == 0) {
        if (!lock_control()) {
            return _RESMGR_ERRNO(EIO);
        }
        memset(shared_control->histogram, 0,
               sizeof(shared_control->histogram));
        shared_control->samples = 0u;
        shared_control->max_us = 0u;
        unlock_control();
    } else if (strncmp(command, "epoch ", 6u) == 0) {
        char *end;
        unsigned long value;
        unsigned int channel;
        char *number;

        if (command[6] == 'a' && command[7] == ' ') {
            channel = 0u;
        } else if (command[6] == 'b' && command[7] == ' ') {
            channel = 1u;
        } else {
            fprintf(stderr, "unsupported interlock command: %s\n", command);
            return _RESMGR_ERRNO(EINVAL);
        }
        number = command + 8;
        errno = 0;
        value = strtoul(number, &end, 10);
        if (errno != 0 || value == 0ul || value > UINT32_MAX ||
            (*end != '\0' && *end != '\n')) {
            fprintf(stderr, "invalid epoch command: %s\n", command);
            return _RESMGR_ERRNO(EINVAL);
        }
        if (!lock_control()) {
            return _RESMGR_ERRNO(EIO);
        }
        shared_control->expected_epoch[channel] = (uint32_t)value;
        unlock_control();
    } else {
        return _RESMGR_ERRNO(EINVAL);
    }
    _IO_SET_WRITE_NBYTES(ctp, count);
    return EOK;
}

static void *resmgr_thread(void *argument)
{
    dispatch_t *dispatch;
    dispatch_context_t *context;
    resmgr_attr_t attributes;
    resmgr_connect_funcs_t connect_functions;
    resmgr_io_funcs_t io_functions;
    int attach_id;
    struct passwd *operator_account;

    shared_control = argument;
    dispatch = dispatch_create();
    if (dispatch == NULL) {
        perror("dispatch_create");
        return NULL;
    }
    memset(&attributes, 0, sizeof(attributes));
    attributes.nparts_max = 1u;
    attributes.msg_max_size = 2048u;
    operator_account = getpwnam("qnxuser");
    if (operator_account == NULL) {
        fprintf(stderr, "getpwnam qnxuser failed\n");
        (void)dispatch_destroy(dispatch);
        return NULL;
    }
    iofunc_attr_init(&device_attr, S_IFCHR | 0660, NULL, NULL);
    device_attr.uid = operator_account->pw_uid;
    device_attr.gid = operator_account->pw_gid;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_functions,
                     _RESMGR_IO_NFUNCS, &io_functions);
    io_functions.read = read_status;
    io_functions.write = write_command;
    attach_id = resmgr_attach(dispatch, &attributes, "/dev/interlock",
                              _FTYPE_ANY, 0u, &connect_functions,
                              &io_functions, &device_attr);
    if (attach_id == -1) {
        perror("resmgr_attach /dev/interlock");
        (void)dispatch_destroy(dispatch);
        return NULL;
    }
    context = dispatch_context_alloc(dispatch);
    if (context == NULL) {
        perror("dispatch_context_alloc");
        (void)dispatch_destroy(dispatch);
        return NULL;
    }
    for (;;) {
        context = dispatch_block(context);
        if (context == NULL) {
            perror("dispatch_block /dev/interlock");
            break;
        }
        if (dispatch_handler(context) == -1) {
            perror("dispatch_handler /dev/interlock");
            continue;
        }
    }
    if (context != NULL) {
        dispatch_context_free(context);
    }
    if (dispatch_destroy(dispatch) == -1) {
        perror("dispatch_destroy");
    }
    return NULL;
}

int interlock_resmgr_start(vote_control_t *control)
{
    pthread_t thread;
    int error;

    error = pthread_create(&thread, NULL, resmgr_thread, control);
    if (error != 0) {
        errno = error;
        perror("pthread_create resource manager");
        return 0;
    }
    return 1;
}
