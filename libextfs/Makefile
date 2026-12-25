# exFAT / FAT (FatFs) and NTFS (NTFS-3G, by way of libntfs) drives over sector callbacks: see include/extfs.h
PS3DEV ?= /usr/local/ps3dev
export PSL1GHT ?= $(PS3DEV)
PREFIX := $(PS3DEV)/ppu/bin/powerpc64-ps3-elf-
CC     := $(PREFIX)gcc
AR     := $(PREFIX)ar

NTFS   := $(wildcard ntfs/*.c)
FAT    := fatfs/ff.c fatfs/ffunicode.c
SRCS   := $(NTFS) $(FAT) extfs.c extntfs.c
OBJS   := $(SRCS:%.c=build/%.o)
COMMON := -O2 -g -mcpu=cell -mminimal-toc -fno-strict-aliasing -ffunction-sections -fdata-sections -I$(PSL1GHT)/ppu/include \
          -I$(PS3DEV)/portlibs/ppu/include

all: lib/libextfs.a

lib/libextfs.a: $(OBJS)
	@mkdir -p lib
	@rm -f $@
	@$(AR) rcs $@ $(OBJS)

NTFLAGS := -DHAVE_CONFIG_H -DPS3_GEKKO -D__BYTE_ORDER=4321 -D__BIG_ENDIAN=4321 -D__LITTLE_ENDIAN=1234 \
           -D__timespec_defined -DNO_NTFS_DEVICE_DEFAULT_IO_OPS -iquote ntfs

build/ntfs/%.o: ntfs/%.c Makefile
	@mkdir -p $(@D)
	@echo libextfs/$<
	@$(CC) $(COMMON) -w $(NTFLAGS) -MMD -MP -c $< -o $@

build/extntfs.o: extntfs.c Makefile
	@mkdir -p $(@D)
	@echo libextfs/$<
	@$(CC) $(COMMON) -Wall -Wno-unused $(NTFLAGS) -Iinclude -MMD -MP -c $< -o $@

build/%.o: %.c Makefile
	@mkdir -p $(@D)
	@echo libextfs/$<
	@$(CC) $(COMMON) -Wall -Iinclude -iquote fatfs -MMD -MP -c $< -o $@

clean:
	@rm -rf build lib

-include $(OBJS:.o=.d)
.PHONY: all clean
