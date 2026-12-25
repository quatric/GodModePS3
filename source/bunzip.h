#ifndef BUNZIP_H
#define BUNZIP_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
/* A whole bzip2 stream from memory into memory (ps3dev has no libbz2). out_len: room in, bytes written out. */
bool bunzip(uint8_t *out, size_t *out_len, const uint8_t *in, size_t in_len);
#endif
