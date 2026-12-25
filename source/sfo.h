#ifndef SFO_H
#define SFO_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* PARAM.SFO, the little-endian table of names and values that games, saves and packages carry. */

enum { SFO_BIN = 0x0004, SFO_TEXT = 0x0204, SFO_INT = 0x0404 };

typedef struct {
    uint8_t *data;
    size_t size;
    int count;
} sfo_file;

typedef struct {
    const char *name;
    int type;
    uint32_t len, cap;
    uint8_t *value; /* inside the file's data: up to cap bytes may be changed in place */
} sfo_item;

bool sfo_parse(sfo_file *s, void *data, size_t size); /* takes over data (malloc) when it returns true */
bool sfo_load(sfo_file *s, const char *real_path);
bool sfo_save(const sfo_file *s, const char *real_path);
void sfo_free(sfo_file *s);
bool sfo_at(const sfo_file *s, int i, sfo_item *out);
bool sfo_find(const sfo_file *s, const char *name, sfo_item *out);
/* "" when it is not there. Line breaks become spaces. */
void sfo_text(const sfo_file *s, const char *name, char *out, size_t n);
uint32_t sfo_int(const sfo_file *s, const char *name, uint32_t otherwise);
#endif
