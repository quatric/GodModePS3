#ifndef GMP_EXTDRV_H
#define GMP_EXTDRV_H

/* USB drives the system leaves alone (exFAT, NTFS, FAT32 on GPT), through libextfs on the raw sectors. They get system
 * style paths of their own, "/gmxN/...", which the C library's calls take like any other (paths.c); only calls that go
 * to the system itself (starting a program, Cobra's mounts) can't use them. */

#include <stdbool.h>
#include <stdint.h>
#include "storage.h"

#define EXTDRV_REAL "/gmx%d"

/* What it found ("exFAT", "NTFS", "FAT32"), or NULL. The drive must stay open until extdrv_unmount(). */
const char *extdrv_mount(int slot, stor *drive, bool *writable);
void extdrv_unmount(int slot); /* closes the files open on it */
bool extdrv_is_path(const char *real);
bool extdrv_space(int slot, uint64_t *total, uint64_t *free_bytes);
bool extdrv_format(stor *drive, const char *label, void (*progress)(uint64_t written, void *), void *ctx);

/* Takes over the C library's file calls for these paths; the rest goes to the ones there were. sys_paths_init() does
 * it. */
void extdrv_hook(void);
#endif
