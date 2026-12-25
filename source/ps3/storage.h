#ifndef GMP_STORAGE_H
#define GMP_STORAGE_H

#include <stdbool.h>
#include <stdint.h>

/* Raw sectors of the drives, through LV2's storage syscalls. Custom firmware lets a program use them; official
 * firmware refuses the open. */

#define STOR_BDVD    0x0101000000000006ULL
#define STOR_USB(n)  ((n) < 6 ? 0x010300000000000AULL + (n) : 0x010300000000001FULL + ((n) - 6))
#define STOR_BD_SECT 2048

typedef struct {
    uint64_t id;
    uint32_t handle;
    uint32_t sector; /* bytes */
    uint64_t count;  /* sectors */
    bool on;
    void *lock_buf;
} stor;

/* What the system says about a drive, without opening it: 0 and its size, or the system's error. */
int32_t stor_probe(uint64_t id, uint32_t *sector, uint64_t *count);
bool stor_open(stor *s, uint64_t id);
void stor_close(stor *s);
/* Whole sectors. Large reads are split. */
bool stor_read(stor *s, uint64_t lba, uint32_t n, void *buf);
bool stor_write(stor *s, uint64_t lba, uint32_t n, const void *buf);

/* sys_fs_mount and sys_fs_unmount: dev_flash's writable twin, /dev_blind. */
int stor_mount(const char *dev, const char *fs, const char *path, bool read_only);
int stor_unmount(const char *path);
/* Bytes of the volume and bytes free. */
bool stor_space(const char *path, uint64_t *total, uint64_t *free_bytes);

#endif
