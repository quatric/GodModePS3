# GodModePS3: make (EBOOT.BIN and the .pkg), make self (for ps3load), make test (on the computer), make clean.
# Needs ps3toolchain, PSL1GHT and ps3libraries, with PS3DEV set, and the three libraries beside or inside this folder.
# SELFTEST=1 builds the scripted test program (source/ps3/selftest.c).
ifneq ($(MAKECMDGOALS),test)
ifeq ($(strip $(PS3DEV)),)
$(error Please set PS3DEV in your environment. export PS3DEV=<path to>/ps3dev)
endif
endif
export PSL1GHT ?= $(PS3DEV)

TITLE     := GodModePS3
TITLEID   := GMPS30000
CONTENTID := UP0001-$(TITLEID)_00-GODMODEPS3000000
VERSION   := $(shell sed -n 's/.*GMW_VERSION "\(.*\)"/\1/p' source/app.h)
# PARAM.SFO versions are NN.NN
SFOVER    := $(shell echo $(VERSION) | awk -F. '{printf "%02d.%d%d", $$1, $$2 % 10, $$3 % 10}')

lib = $(firstword $(wildcard $(CURDIR)/$(1) $(CURDIR)/../$(1)) $(CURDIR)/$(1))
LIBINPUT  := $(call lib,libps3input)
LIBUPDATE := $(call lib,libps3update)
LIBIR     := $(call lib,libps3ir)
PMSOFT    := $(CURDIR)/libpmsoft
EXTFS     := $(CURDIR)/libextfs
WEBP      := $(CURDIR)/libwebp

PREFIX := $(PS3DEV)/ppu/bin/powerpc64-ps3-elf-
CC     := $(PREFIX)gcc
CXX    := $(PREFIX)g++
STRIP  := $(PREFIX)strip
OBJCOPY := $(PREFIX)objcopy
TOOLS  := $(PS3DEV)/bin
PORT   := $(PS3DEV)/portlibs/ppu

UNARR := source/unarr source/unarr/common source/unarr/zip source/unarr/rar source/unarr/_7z source/unarr/lzmasdk
DIRS  := source source/ps3 source/rfl source/wiiufmt source/mobiclip source/zstd source/ajpg source/pfd $(UNARR)
B     := build$(if $(SELFTEST),-selftest)
SRCS  := $(foreach d,$(DIRS),$(wildcard $(d)/*.c))
OBJS  := $(SRCS:%.c=$(B)/%.o)
BINS  := gmsf2 sfx tivo
OBJS  += $(BINS:%=$(B)/%_bin.o)
INC   := $(foreach d,$(DIRS),-iquote $(d)) -iquote $(B) -Isource/compat -Isource/pfd -I$(LIBINPUT)/include -I$(LIBUPDATE)/include \
         -I$(LIBUPDATE)/source -I$(LIBIR)/include -I$(PMSOFT)/include -I$(EXTFS)/include -I$(WEBP)/src -I$(PSL1GHT)/ppu/include -I$(PORT)/include
DEFS  := -D__PS3__ -DGMU -DGMP -DMII_NO_OGC -DHAVE_7Z $(if $(SELFTEST),-DSELFTEST) $(EXTRA_DEFS)
# -mminimal-toc: the whole program has to share one 64 KB table of addresses
CFLAGS := -O2 -g -mcpu=cell -mminimal-toc -Wall -Wno-unused-function -Werror=implicit-function-declaration -ffunction-sections -fdata-sections $(DEFS) $(INC)
LIBS  := -L$(PMSOFT)/lib -lpmsoft -L$(EXTFS)/lib -lextfs -L$(WEBP)/lib -lwebp -L$(LIBINPUT)/lib -linput-ps3 -L$(LIBUPDATE)/lib -lps3update -L$(LIBIR)/lib -lps3ir \
         -L$(PORT)/lib -lfaad -lmbedcrypto -lpng -ljpeg -lvorbisfile -lvorbis -logg -lz \
         -L$(PSL1GHT)/ppu/lib -lusb -lrsx -lgcm_sys -laudio -lio -lnet -lnetctl -lsysmodule -lsysutil -lsysfs -lrt -llv2 -lm

all: $(TITLE).pkg

libs:
	+@$(MAKE) --no-print-directory -C $(LIBINPUT)
	+@$(MAKE) --no-print-directory -C $(LIBUPDATE)
	+@$(MAKE) --no-print-directory -C $(LIBIR)
	+@$(MAKE) --no-print-directory -C $(PMSOFT)
	+@$(MAKE) --no-print-directory -C $(EXTFS)
	+@$(MAKE) --no-print-directory -C $(WEBP)

$(OBJS): | libs $(BINS:%=$(B)/%_bin.h)

$(B)/%.o: %.c Makefile
	@mkdir -p $(@D)
	@echo $<
	@$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(B)/%_bin.h: res/%.bin
	@mkdir -p $(@D)
	@printf 'extern const unsigned char %s_bin[], %s_bin_end[];\nextern const unsigned int %s_bin_size;\n' $* $* $* > $@

$(B)/%_bin.o: res/%.bin
	@mkdir -p $(@D)
	@printf '.section .rodata\n.balign 128\n.global %s_bin\n%s_bin:\n.incbin "$<"\n.global %s_bin_end\n%s_bin_end:\n.balign 4\n.global %s_bin_size\n%s_bin_size:\n.long %s_bin_end-%s_bin\n' $* $* $* $* $* $* $* $* > $(B)/$*_bin.s
	@$(CC) -mcpu=cell -c $(B)/$*_bin.s -o $@

# libstdc++ sets up std::cin and the rest (priority 90) before newlib has its system calls and locks (103 to 106), and
# aborts before main. Its object goes in with a later priority.
$(B)/globals_io.o: Makefile
	@mkdir -p $(@D)
	@$(PREFIX)ar p $$($(CXX) -print-file-name=libstdc++.a) globals_io.o > $@
	@$(OBJCOPY) --rename-section .ctors.65445=.ctors.65400 $@

$(B)/$(TITLE).elf: $(OBJS) $(B)/globals_io.o
	@echo linking
	@$(CXX) -mcpu=cell -Wl,--gc-sections -Wl,-Map,$(B)/$(TITLE).map -o $@ $(OBJS) $(B)/globals_io.o $(LIBS)

$(B)/stripped.elf: $(B)/$(TITLE).elf
	@$(STRIP) $< -o $@
	@$(TOOLS)/sprxlinker $@

self: $(TITLE).self
$(TITLE).self: $(B)/stripped.elf
	@$(TOOLS)/fself $< $@

$(TITLE).pkg: $(B)/stripped.elf data/ICON0.PNG data/sfo.xml
	@rm -rf $(B)/pkg && mkdir -p $(B)/pkg/USRDIR
	@cp data/ICON0.PNG $(B)/pkg/
	@$(TOOLS)/make_self_npdrm $< $(B)/pkg/USRDIR/EBOOT.BIN $(CONTENTID) >/dev/null
	@$(TOOLS)/sfo --title "$(TITLE)" --appid "$(TITLEID)" -f data/sfo.xml $(B)/pkg/PARAM.SFO
	@$(TOOLS)/pkg --contentid $(CONTENTID) $(B)/pkg/ $@ >/dev/null
	@cp $@ $(TITLE).gnpdrm.pkg
	@$(TOOLS)/package_finalize $(TITLE).gnpdrm.pkg
	@ls -l $@ $(TITLE).gnpdrm.pkg

test:
	@$(MAKE) --no-print-directory -C tests

clean:
	rm -rf build build-selftest *.self *.pkg
	rm -rf libextfs/build libextfs/lib libwebp/build libwebp/lib

.PHONY: all libs self test clean
.SECONDARY:
-include $(OBJS:.o=.d)
