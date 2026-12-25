/* Package headers and the XMB's install queue files. No console calls: tests/ runs it on the computer. */
#include <string.h>

#include "pkgfmt.h"

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}
static uint64_t be64(const uint8_t *p)
{
    return (uint64_t)be32(p) << 32 | be32(p + 4);
}

bool pkg_parse(const uint8_t h[PKG_HEADER], uint64_t file_size, pkg_info *o)
{
    memset(o, 0, sizeof(*o));
    if (memcmp(h, "\x7FPKG", 4)) return false;
    o->retail = (h[4] & 0x80) != 0;
    o->type = h[6] << 8 | h[7];
    o->items = be32(h + 0x14);
    o->size = be64(h + 0x18);
    o->data_at = be64(h + 0x20);
    o->data_size = be64(h + 0x28);
    if (o->size > file_size || o->data_at < PKG_HEADER || o->data_at > o->size || o->data_size > o->size - o->data_at)
        return false;
    for (int i = 0; i < 0x30 && h[0x30 + i] >= 0x20 && h[0x30 + i] < 0x7F; i++)
        o->content_id[i] = (char)h[0x30 + i];
    if (strlen(o->content_id) >= 16) memcpy(o->title_id, o->content_id + 7, 9); /* UP0001-GMPS30000_00-... */
    return true;
}

typedef struct {
    uint8_t *p;
    int n, cap;
} buf;

static void put(buf *b, const void *d, int n)
{
    if (b->n < 0 || n > b->cap - b->n) {
        b->n = -1;
        return;
    }
    memcpy(b->p + b->n, d, n);
    b->n += n;
}
static void put32(buf *b, uint32_t v)
{
    uint8_t t[4] = {v >> 24, v >> 16, v >> 8, v};
    put(b, t, 4);
}
/* A record: its ID, its length twice, its value. */
static void rec(buf *b, uint32_t id, const void *d, int n)
{
    put32(b, id);
    put32(b, (uint32_t)n);
    put32(b, (uint32_t)n);
    put(b, d, n);
}
static void rec_int(buf *b, uint32_t id, uint64_t v, int n)
{
    uint8_t t[8];
    for (int i = 0; i < n; i++)
        t[i] = (uint8_t)(v >> 8 * (n - 1 - i));
    rec(b, id, t, n);
}

int pkg_queue_file(uint8_t *out, int cap, const char *name, const char *icon, uint64_t size, bool second)
{
    buf b = {out, 0, cap};
    char title[300];
    if (strlen(name) > 255) return 0;
    strcpy(title, "\xE2\x98\x85 Install \"");
    strcat(title, name);
    strcat(title, "\"");
    put32(&b, 0);
    rec_int(&b, 0x64, 0, 4);
    rec_int(&b, 0x65, 0, 4);
    rec_int(&b, 0x66, 0, 1);
    rec_int(&b, 0x6B, 3, 4);
    rec_int(&b, 0x68, 0, 4);
    rec_int(&b, 0x6C, 0, 4);
    rec_int(&b, 0xD0, size, 8);
    rec_int(&b, 0xCE, size, 8);
    rec(&b, 0x69, title, (int)strlen(title) + 1);
    rec(&b, 0xCB, name, (int)strlen(name) + 1);
    rec_int(&b, 0xDA, 1, 1);
    rec_int(&b, 0xCD, 0, 1);
    if (second) rec(&b, 0, icon, (int)strlen(icon) + 1);
    rec(&b, 0x6A, icon, (int)strlen(icon) + 1);
    return b.n > 0 ? b.n : 0;
}
