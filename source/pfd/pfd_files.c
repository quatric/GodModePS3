/* The file helpers pfd.c calls. */
#include <mbedtls/md.h>
#include "apollo.h"

int get_file_size(const char *path, u64 *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fclose(f);
    *size = n < 0 ? 0 : (u64)n;
    return n < 0 ? -1 : 0;
}

int read_file(const char *path, u8 *data, u64 size)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    size_t n = fread(data, 1, size, f); /* a size rounded up to a block reads short */
    fclose(f);
    return n ? 0 : -1;
}

int write_file(const char *path, u8 *data, u64 size)
{
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    size_t n = fwrite(data, 1, size, f);
    return fclose(f) == 0 && n == size ? 0 : -1;
}

int calculate_file_hmac_hash(const char *path, const u8 *key, u32 key_length, u8 out[20])
{
    static u8 buf[32768];
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    mbedtls_md_context_t c;
    size_t n;
    mbedtls_md_init(&c);
    mbedtls_md_setup(&c, mbedtls_md_info_from_type(MBEDTLS_MD_SHA1), 1);
    mbedtls_md_hmac_starts(&c, key, key_length);
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
        mbedtls_md_hmac_update(&c, buf, n);
    mbedtls_md_hmac_finish(&c, out);
    mbedtls_md_free(&c);
    n = ferror(f);
    fclose(f);
    return n ? -1 : 0;
}

u64 align_to_pow2(u64 offset, u64 alignment)
{
    return (offset + alignment - 1) & ~(alignment - 1);
}
