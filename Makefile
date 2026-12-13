CC ?= cc
PYTHON ?= python3
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror
BUILD_DIR := build
EXPLORER := $(BUILD_DIR)/explore
SOURCES := engine/engine.c engine/engine_b.c engine/crc32.c \
	tools/explore_support.c tools/explore.c

.PHONY: all check clean layout-check mutants

all: $(EXPLORER)

engine/layout_gen.h: layout/junction.json tools/gen_layout.py
	$(PYTHON) tools/gen_layout.py

layout-check: engine/layout_gen.h
	$(PYTHON) tools/gen_layout.py --check

$(EXPLORER): $(SOURCES) engine/engine.h engine/layout_gen.h
	mkdir -p $(BUILD_DIR)
	$(CC) $(CFLAGS) -Iengine -o $@ $(SOURCES)

check: layout-check $(EXPLORER)
	./$(EXPLORER)
	./scripts/run_mutants.sh

mutants: $(EXPLORER)
	./scripts/run_mutants.sh

clean:
	rm -f $(EXPLORER)
