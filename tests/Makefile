# The parts that don't need a console, tested on the computer. MBEDTLS: a copy of the library's sources.
CC      ?= cc
MBEDTLS ?= $(firstword $(wildcard ../libps3update/vendor/mbedtls ../../libps3update/vendor/mbedtls))
CFLAGS  := -std=gnu11 -O1 -g -Wall -fsanitize=address,undefined -fno-sanitize-recover=undefined -I../source -I../source/ps3 -I../source/pfd \
           -I$(MBEDTLS)/include -I$(MBEDTLS)/library -DMBEDTLS_CONFIG_FILE='"test_mbedtls.h"' -I.
B       := ../build/tests
TLS     := aes cipher cipher_wrap constant_time hmac_drbg md platform_util sha1 sha256 sha512 md5 error

all: $(B)/unit
	TEST_TMP=$(abspath $(B)) $(B)/unit

$(B)/unit: unit.c ../source/sfo.c ../source/pkgfmt.c ../source/bunzip.c ../source/redumpdat.c ../source/ps3/ps3sign.c ../source/pfd/pfd.c ../source/pfd/pfd_files.c test_mbedtls.h Makefile
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -Wno-unused-parameter unit.c ../source/sfo.c ../source/pkgfmt.c ../source/bunzip.c ../source/redumpdat.c ../source/ps3/ps3sign.c \
	    ../source/pfd/pfd.c ../source/pfd/pfd_files.c $(foreach t,$(TLS),$(wildcard $(MBEDTLS)/library/$(t).c)) -o $@

.PHONY: all
