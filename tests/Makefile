# The parts that don't need a console, tested on the computer. MBEDTLS: a copy of the library's sources.
CC      ?= cc
comma   := ,
MBEDTLS ?= $(firstword $(wildcard ../libps3update/vendor/mbedtls ../../libps3update/vendor/mbedtls))
CFLAGS  := -std=gnu11 -O1 -g -Wall -fsanitize=address,undefined -fno-sanitize-recover=undefined -I../source -I../source/ps3 -I../source/pfd \
           -I$(MBEDTLS)/include -I$(MBEDTLS)/library -DMBEDTLS_CONFIG_FILE='"test_mbedtls.h"' -I.
B       := ../build/tests
GC      := $(if $(filter Darwin,$(shell uname)),-Wl$(comma)-dead_strip,-Wl$(comma)--gc-sections)
TLS     := aes cipher cipher_wrap constant_time hmac_drbg md platform_util sha1 sha256 sha512 md5 error

all: $(B)/unit $(B)/sacd
	TEST_TMP=$(abspath $(B)) $(B)/unit
	@for p in 0 1 2 3 4; do $(B)/sacd $$p & w="$$w $$!"; done; for p in $$w; do wait $$p || exit 1; done

$(B)/unit: unit.c ../source/sfo.c ../source/pkgfmt.c ../source/bunzip.c ../source/redumpdat.c ../source/ps3/ps3sign.c ../source/pfd/pfd.c ../source/pfd/pfd_files.c test_mbedtls.h Makefile
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -Wno-unused-parameter unit.c ../source/sfo.c ../source/pkgfmt.c ../source/bunzip.c ../source/redumpdat.c ../source/ps3/ps3sign.c \
	    ../source/pfd/pfd.c ../source/pfd/pfd_files.c $(foreach t,$(TLS),$(wildcard $(MBEDTLS)/library/$(t).c)) -o $@

# archive.c knows every format: only the parts that are used get linked
$(B)/sacd: sacd.c ../source/arc_sacd.c ../source/dsd.c ../source/dst.c ../source/archive.c Makefile
	@mkdir -p $(B)
	$(CC) -std=gnu11 -O2 -ffunction-sections -fdata-sections -Imac -I../source -c ../source/archive.c -o $(B)/archive.o
	$(CC) $(CFLAGS) -O2 sacd.c ../source/arc_sacd.c ../source/dsd.c ../source/dst.c $(B)/archive.o $(GC) -lm -o $@

.PHONY: all
