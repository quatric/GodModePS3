/* PARAM.SFO reader. See sfo.h. No console calls: tests/ runs it on the computer. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sfo.h"

#define SFO_MAX (1024 * 1024)

static uint32_t le32(const uint8_t *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}
static uint32_t le16(const uint8_t *p)
{
    return p[0] | p[1] << 8;
}

bool sfo_at(const sfo_file *s, int i, sfo_item *out)
{
    if (i < 0 || i >= s->count) return false;
    const uint8_t *e = s->data + 0x14 + i * 16;
    size_t keys = le32(s->data + 8), vals = le32(s->data + 12);
    size_t k = keys + le16(e), v = vals + (size_t)le32(e + 12);
    uint32_t len = le32(e + 4), cap = le32(e + 8);
    if (k >= s->size || !memchr(s->data + k, 0, s->size - k)) return false;
    if (v > s->size || cap > s->size - v || len > cap) return false;
    out->name = (const char *)s->data + k;
    out->type = (int)le16(e + 2);
    out->len = len;
    out->cap = cap;
    out->value = s->data + v;
    return true;
}

bool sfo_parse(sfo_file *s, void *data, size_t size)
{
    uint8_t *d = data;
    memset(s, 0, sizeof(*s));
    if (size < 0x14 || memcmp(d, "\0PSF", 4)) return false;
    uint32_t n = le32(d + 16);
    if (n > (size - 0x14) / 16) return false;
    s->data = d;
    s->size = size;
    s->count = (int)n;
    return true;
}

bool sfo_load(sfo_file *s, const char *path)
{
    memset(s, 0, sizeof(*s));
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    bool ok = false;
    if (fseek(f, 0, SEEK_END) == 0) {
        long n = ftell(f);
        uint8_t *d = n >= 0x14 && n <= SFO_MAX ? malloc((size_t)n) : NULL;
        rewind(f);
        ok = d && fread(d, 1, (size_t)n, f) == (size_t)n && sfo_parse(s, d, (size_t)n);
        if (!ok) free(d);
    }
    fclose(f);
    return ok;
}

bool sfo_save(const sfo_file *s, const char *path)
{
    FILE *f = fopen(path, "r+b"); /* same size, in place */
    if (!f) return false;
    bool ok = fwrite(s->data, 1, s->size, f) == s->size;
    return fclose(f) == 0 && ok;
}

void sfo_free(sfo_file *s)
{
    free(s->data);
    memset(s, 0, sizeof(*s));
}

bool sfo_find(const sfo_file *s, const char *name, sfo_item *out)
{
    for (int i = 0; i < s->count; i++)
        if (sfo_at(s, i, out) && !strcmp(out->name, name)) return true;
    return false;
}

void sfo_text(const sfo_file *s, const char *name, char *out, size_t n)
{
    sfo_item it;
    if (!n) return;
    out[0] = '\0';
    if (!sfo_find(s, name, &it) || it.type == SFO_INT) return;
    size_t k = 0;
    while (k < it.len && k + 1 < n && it.value[k]) {
        out[k] = it.value[k] == '\n' || it.value[k] == '\r' ? ' ' : (char)it.value[k];
        k++;
    }
    out[k] = '\0';
}

uint32_t sfo_int(const sfo_file *s, const char *name, uint32_t otherwise)
{
    sfo_item it;
    return sfo_find(s, name, &it) && it.type == SFO_INT && it.len >= 4 ? le32(it.value) : otherwise;
}
