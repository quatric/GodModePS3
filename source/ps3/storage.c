/* Raw drive access. The syscall numbers and device IDs are those IRISMAN and webMAN MOD use. */
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include <lv2/sysfs.h>

#include <gccore.h>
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

/* the bounce buffers are used from more than one thread: music plays from a drive while its folders are listed */
static mutex_t mtx;
static void lock(bool on)
{
    if (!mtx && LWP_MutexInit(&mtx, true) != 0) return;
    if (on)
        LWP_MutexLock(mtx);
    else
        LWP_MutexUnlock(mtx);
}

#ifdef SELFTEST /* USB drive N is the file usbN.img, when there is one */
#include <stdio.h>
#include <sys/stat.h>
static int image_of(uint64_t id, char *path, size_t n)
{
    for (int k = 0; k < 8; k++)
        if (id == STOR_USB(k)) {
            snprintf(path, n, "/dev_hdd0/GodModePS3/usb%d.img", k);
            struct stat st;
            return stat(path, &st) == 0 ? (int)(st.st_size / 512) : 0;
        }
    return -1;
}
static FILE *image[8];
static bool image_io(int call, stor *s, uint64_t lba, uint32_t n)
{
    char p[64];
    int k = 0;
    while (s->id != STOR_USB(k))
        k++;
    if (!image[k] && image_of(s->id, p, sizeof(p)) > 0) image[k] = fopen(p, "r+b");
    if (!image[k]) return false;
    fseeko(image[k], (off_t)lba * 512, SEEK_SET);
    size_t got = call == SC_READ ? fread(s->lock_buf, 512, n, image[k]) : fwrite(s->lock_buf, 512, n, image[k]);
    fflush(image[k]);
    return got == n;
}
#endif

static bool info(uint64_t id, dev_info *d)
{
    memset(d, 0, sizeof(*d));
    return (s32)sc2(SC_INFO, id, SCP(d)) == 0 && d->sector_size >= 512 && d->sector_size <= 4096;
}

int32_t stor_probe(uint64_t id, uint32_t *sector, uint64_t *count)
{
    dev_info d __attribute__((aligned(16)));
    memset(&d, 0, sizeof(d));
#ifdef SELFTEST
    char p[64];
    int im = image_of(id, p, sizeof(p));
    if (im >= 0) {
        *sector = im ? 512 : 0;
        *count = (uint64_t)im;
        return im ? 0 : -1;
    }
#endif
    s32 r = (s32)sc2(SC_INFO, id, SCP(&d));
    *sector = r == 0 ? d.sector_size : 0;
    *count = r == 0 ? d.sectors : 0;
    return r;
}

bool stor_open(stor *s, uint64_t id)
{
    dev_info d __attribute__((aligned(16)));
    if (s->on) return true;
#ifdef SELFTEST
    char p[64];
    int im = image_of(id, p, sizeof(p));
    if (im > 0) {
        if (!s->lock_buf) s->lock_buf = memalign(128, CHUNK);
        s->id = id, s->sector = 512, s->count = (uint64_t)im;
        return s->on = s->lock_buf != NULL;
    }
#endif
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
#ifdef SELFTEST
    if (s->on && !s->handle) s->on = false;
#endif
    if (s->on) sc1(SC_CLOSE, s->handle);
    s->on = false;
    free(s->lock_buf);
    s->lock_buf = NULL;
}

static bool one(int call, stor *s, uint64_t lba, uint32_t n)
{
#ifdef SELFTEST
    char p[64];
    if (image_of(s->id, p, sizeof(p)) > 0) return image_io(call, s, lba, n);
#endif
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
        lock(true);
        bool ok = one(SC_READ, s, lba, k);
        if (ok) memcpy(p, s->lock_buf, k * s->sector);
        lock(false);
        if (!ok) return false;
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
        lock(true);
        memcpy(s->lock_buf, p, k * s->sector);
        bool ok = one(SC_WRITE, s, lba, k);
        lock(false);
        if (!ok) return false;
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
