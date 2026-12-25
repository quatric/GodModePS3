/* Raw drive access. The syscall numbers and device IDs are those IRISMAN and webMAN MOD use. */
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include <lv2/sysfs.h>

#include "lv2.h"
#include "storage.h"

#define SC_OPEN  600
#define SC_CLOSE 601
#define SC_READ  602
#define SC_WRITE 603
#define SC_INFO  609
#define CHUNK    0x10000

typedef struct {
    char label[32];
    uint32_t unk1, unk2;
    uint64_t sectors;
    uint32_t sector_size;
    uint32_t unk3;
    uint8_t unk4[8];
} __attribute__((packed)) dev_info;

static bool info(uint64_t id, dev_info *d)
{
    memset(d, 0, sizeof(*d));
    return (s32)sc2(SC_INFO, id, SCP(d)) == 0 && d->sector_size >= 512 && d->sector_size <= 4096;
}

bool stor_open(stor *s, uint64_t id)
{
    dev_info d __attribute__((aligned(16)));
    if (s->on) return true;
    if (!info(id, &d)) return false;
    uint32_t h __attribute__((aligned(8))) = 0;
    if ((s32)sc4(SC_OPEN, id, 0, SCP(&h), 0) != 0) return false;
    if (!s->lock_buf) s->lock_buf = memalign(128, CHUNK);
    if (!s->lock_buf) {
        sc1(SC_CLOSE, h);
        return false;
    }
    s->id = id;
    s->handle = h;
    s->sector = d.sector_size;
    s->count = d.sectors;
    s->on = true;
    return true;
}

void stor_close(stor *s)
{
    if (s->on) sc1(SC_CLOSE, s->handle);
    s->on = false;
    free(s->lock_buf);
    s->lock_buf = NULL;
}

static bool one(int call, stor *s, uint64_t lba, uint32_t n)
{
    uint32_t got __attribute__((aligned(8))) = 0;
    return (s32)sc8(call, s->handle, 0, lba, n, SCP(s->lock_buf), SCP(&got), 0, 0) == 0 && got == n;
}

bool stor_read(stor *s, uint64_t lba, uint32_t n, void *buf)
{
    uint8_t *p = buf;
    if (!s->on) return false;
    while (n) {
        uint32_t k = CHUNK / s->sector;
        if (k > n) k = n;
        if (!one(SC_READ, s, lba, k)) return false;
        memcpy(p, s->lock_buf, k * s->sector);
        p += k * s->sector, lba += k, n -= k;
    }
    return true;
}

bool stor_write(stor *s, uint64_t lba, uint32_t n, const void *buf)
{
    const uint8_t *p = buf;
    if (!s->on) return false;
    while (n) {
        uint32_t k = CHUNK / s->sector;
        if (k > n) k = n;
        memcpy(s->lock_buf, p, k * s->sector);
        if (!one(SC_WRITE, s, lba, k)) return false;
        p += k * s->sector, lba += k, n -= k;
    }
    return true;
}

int stor_mount(const char *dev, const char *fs, const char *path, bool read_only)
{
    return (int)sc8(837, SCP(dev), SCP(fs), SCP(path), 0, read_only, 0, 0, 0);
}

int stor_unmount(const char *path)
{
    return (int)sc3(838, SCP(path), 0, 1);
}

bool stor_space(const char *path, uint64_t *total, uint64_t *free_bytes)
{
    uint64_t t __attribute__((aligned(8))) = 0, f __attribute__((aligned(8))) = 0;
    if ((s32)sc3(840, SCP(path), SCP(&t), SCP(&f)) != 0 || !t) {
        u32 block = 0;
        u64 blocks = 0;
        if (sysFsGetFreeSize(path, &block, &blocks) != 0) return false;
        t = f = (uint64_t)block * blocks; /* the size isn't known: what is free of it is */
    }
    *total = t;
    *free_bytes = f;
    return true;
}
