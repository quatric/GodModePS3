#ifndef REDUMPDAT_H
#define REDUMPDAT_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* An image of this size and SHA-1 in the list: 1 found (its game's name is filled in), 0 not there, -1 not a list.
 * *games: how many games the list has. */
int redump_lookup(const char *xml, uint64_t size, const char *sha1, char *name, size_t cap, int *games);
#endif
