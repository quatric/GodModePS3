#ifndef PKGFMT_H
#define PKGFMT_H
#include <stdbool.h>
#include <stdint.h>

#define PKG_HEADER 0x80

typedef struct {
    bool retail;
    int type; /* 1 PS3, 2 PSP / Vita */
    uint32_t items;
    uint64_t size, data_at, data_size;
    char content_id[49], title_id[10];
} pkg_info;

/* The header, never encrypted. False for anything that isn't a whole package. */
bool pkg_parse(const uint8_t h[PKG_HEADER], uint64_t file_size, pkg_info *out);
/* d0.pdb (or, second, d1.pdb) of the XMB's install queue. Returns its length, 0 when it doesn't fit. */
int pkg_queue_file(uint8_t *out, int cap, const char *name, const char *icon, uint64_t size, bool second);
#endif
