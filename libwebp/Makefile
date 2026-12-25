# The decoding half of libwebp 1.6.0 (https://chromium.googlesource.com/webm/libwebp) for the picture viewer; only the
# email addresses in its comments were taken out
PS3DEV ?= /usr/local/ps3dev
PREFIX := $(PS3DEV)/ppu/bin/powerpc64-ps3-elf-
CC     := $(PREFIX)gcc
AR     := $(PREFIX)ar
SRCS   := $(wildcard src/*/*.c)
OBJS   := $(SRCS:src/%.c=build/%.o)
CFLAGS := -O2 -g -mcpu=cell -mminimal-toc -Wall -ffunction-sections -fdata-sections -DNDEBUG -DWORDS_BIGENDIAN -I.

all: lib/libwebp.a

lib/libwebp.a: $(OBJS)
	@mkdir -p lib
	@rm -f $@
	@$(AR) rcs $@ $(OBJS)

build/%.o: src/%.c Makefile
	@mkdir -p $(@D)
	@echo libwebp/$<
	@$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

clean:
	rm -rf build lib

-include $(OBJS:.o=.d)
.PHONY: all clean
