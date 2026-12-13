#ifndef TRACKLOCK_LAYOUT_GEN_H
#define TRACKLOCK_LAYOUT_GEN_H

#include <stdint.h>

#define SECTION_COUNT 4u
#define ROUTE_COUNT 2u
#define MASK { UINT8_C(0x0D), UINT8_C(0x0E) }
#define LAST UINT8_C(0x08)
#define REQUIRED { UINT8_C(1), UINT8_C(2) }
#define LOCK_R1 UINT8_C(0x01)
#define LOCK_R2 UINT8_C(0x02)
#define GREEN_R1 UINT8_C(0x01)
#define GREEN_R2 UINT8_C(0x02)
#define REQ_R1 UINT8_C(0x01)
#define REQ_R2 UINT8_C(0x02)

#endif
