CROSS ?= aarch64-linux-gnu-
CC_TARGET = $(CROSS)gcc
SOURCES := $(wildcard apps/maps/*.c)
OBJS := $(patsubst apps/maps/%.c,build/obj/%.o,$(SOURCES))
CFLAGS_TARGET = -std=gnu11 -O2 -mcpu=cortex-a53+nocrypto -ffreestanding -nostdinc \
 -Iinclude -Iinclude/libc -Idrivers/vc -isystem $(shell $(CC_TARGET) -print-file-name=include) \
 -Wall -Wextra -Werror -D__CARDPUTER_OS__=1 -ffunction-sections -fdata-sections \
 -fno-common -fno-stack-protector -fno-pic -fno-pie

.PHONY: all test
all: build/cardputer-maps.o
build/cardputer-maps.o: $(OBJS)
	$(CROSS)ld -r -o $@ $^
build/obj/%.o: apps/maps/%.c
	mkdir -p $(@D)
	$(CC_TARGET) $(CFLAGS_TARGET) -MMD -MP -c $< -o $@
-include $(OBJS:.o=.d)

test:
	sh tests/host/maps/run.sh
	python3 -B tools/maps/test_tiles.py
	python3 -B tools/maps/test_vectors.py
	python3 -B tools/maps/test_pack.py
	python3 -B tools/maps/test_region.py
	python3 -B tools/maps/test_plateau_area.py
	python3 -B tools/maps/test_national.py
	python3 -B tools/maps/test_walk2.py
	python3 -B tools/maps/test_walk_merge.py
	python3 -B tools/maps/test_walk_layout.py
	python3 -B tools/maps/test_sd_install.py
