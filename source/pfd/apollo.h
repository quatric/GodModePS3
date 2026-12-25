#ifndef PFD_SHIM_APOLLO_H
#define PFD_SHIM_APOLLO_H
/* What pfd.c used of Apollo's own headers. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __PPU__
#include <ppu-types.h>
#else
#include <stdint.h>
typedef uint8_t u8;
typedef uint32_t u32;
typedef int32_t s32;
typedef uint64_t u64;
#endif
#ifndef MAX_PATH
#define MAX_PATH 512
#endif
#ifndef countof
#define countof(a) (sizeof(a) / sizeof((a)[0]))
#endif
#define LOG(...) ((void)0)
int get_file_size(const char *file_path, u64 *size);
int read_file(const char *file_path, u8 *data, u64 size);
int write_file(const char *file_path, u8 *data, u64 size);
int calculate_file_hmac_hash(const char *file_path, const u8 *key, u32 key_length, u8 output[20]);
u64 align_to_pow2(u64 offset, u64 alignment);
#endif
