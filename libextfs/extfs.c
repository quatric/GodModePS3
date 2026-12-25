/* See include/extfs.h. The exFAT and FAT side; NTFS is in extntfs.c. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ff.h"
#include "diskio.h"
#include "extfs.h"
#include "extfs_int.h"

#define FORMAT_SLOT EXTFS_SLOTS
#define PATH_BUF    2100
_Static_assert(FF_VOLUMES == EXTFS_SLOTS + 1, "a FatFs volume for each slot, and one to format with");

static struct {
    extfs_dev dev;
    extfs_kind kind;
    FATFS *fat;
    extntfs *ntfs;
} S[EXTFS_SLOTS + 1];

struct extfs_file {
    FIL *fil;
    extntfs_file *nt;
    uint64_t pos, size; /* NTFS */
    bool append;
};
struct extfs_dir {
    FDIR *dir;
    extntfs_dir *nt;
};

static void (*lock_fn)(void), (*unlock_fn)(void);
static void lock(void)
{
    if (lock_fn) lock_fn();
}
static void unlock(void)
{
    if (unlock_fn) unlock_fn();
}
void extfs_set_lock(void (*l)(void), void (*u)(void))
{
    lock_fn = l;
    unlock_fn = u;
}

/* ---------------------------------------------------------------- FatFs' disk calls */

DSTATUS disk_status(BYTE pdrv)
{
    return pdrv <= FORMAT_SLOT && S[pdrv].dev.read ? 0 : STA_NOINIT;
}
DSTATUS disk_initialize(BYTE pdrv)
{
    return disk_status(pdrv);
}
DRESULT disk_read(BYTE pdrv, BYTE *buf, LBA_t lba, UINT n)
{
    const extfs_dev *d = &S[pdrv].dev;
    if (lba >= d->count || n > d->count - lba) return RES_PARERR;
    return d->read(d->ctx, lba, n, buf) ? RES_OK : RES_ERROR;
}
DRESULT disk_write(BYTE pdrv, const BYTE *buf, LBA_t lba, UINT n)
{
    const extfs_dev *d = &S[pdrv].dev;
    if (!d->write) return RES_WRPRT;
    if (lba >= d->count || n > d->count - lba) return RES_PARERR;
    return d->write(d->ctx, lba, n, buf) ? RES_OK : RES_ERROR;
}
DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buf)
{
    switch (cmd) {
    case CTRL_SYNC:
        return RES_OK; /* writes are done when they return */
    case GET_SECTOR_COUNT:
        *(LBA_t *)buf = S[pdrv].dev.count;
        return RES_OK;
    case GET_SECTOR_SIZE:
        *(WORD *)buf = (WORD)S[pdrv].dev.sector;
        return RES_OK;
    case GET_BLOCK_SIZE:
        *(DWORD *)buf = (1u << 20) / S[pdrv].dev.sector; /* partitions start on 1 MiB */
        return RES_OK;
    }
    return RES_PARERR;
}
DWORD get_fattime(void)
{
    time_t t = time(NULL);
    struct tm *m = localtime(&t);
    if (!m || m->tm_year < 80) return (DWORD)(2026 - 1980) << 25 | 1u << 21 | 1u << 16;
    return (DWORD)(m->tm_year - 80) << 25 | (DWORD)(m->tm_mon + 1) << 21 | (DWORD)m->tm_mday << 16 |
           (DWORD)m->tm_hour << 11 | (DWORD)m->tm_min << 5 | (DWORD)m->tm_sec >> 1;
}

/* ---------------------------------------------------------------- helpers */

static int err(FRESULT r)
{
    switch (r) {
    case FR_OK:
        return 0;
    case FR_NO_FILE:
    case FR_NO_PATH:
        return ENOENT;
    case FR_INVALID_NAME:
        return EINVAL;
    case FR_DENIED: /* also a full drive or folder */
        return EACCES;
    case FR_EXIST:
        return EEXIST;
    case FR_WRITE_PROTECTED:
        return EROFS;
    case FR_NOT_ENOUGH_CORE:
        return ENOMEM;
    case FR_LOCKED:
        return EBUSY;
    case FR_TOO_MANY_OPEN_FILES:
        return EMFILE;
    default:
        return EIO;
    }
}

static bool usable(int slot)
{
    return slot >= 0 && slot < EXTFS_SLOTS && S[slot].kind != EXTFS_NONE;
}

/* "/a/b" on slot 3 -> "3:/a/b" */
static bool fat_path(char *out, int slot, const char *path)
{
    while (*path == '/')
        path++;
    int n = snprintf(out, PATH_BUF, "%d:/%s", slot, path);
    while (n > 3 && n < PATH_BUF && out[n - 1] == '/')
        out[--n] = '\0';
    return n < PATH_BUF;
}
static bool is_top(const char *path)
{
    while (*path == '/')
        path++;
    return !*path;
}

static void from_info(extfs_entry *e, const FILINFO *i)
{
    memset(e, 0, sizeof(*e));
    snprintf(e->name, sizeof(e->name), "%s", i->fname);
    e->is_dir = (i->fattrib & AM_DIR) != 0;
    e->size = e->is_dir ? 0 : i->fsize;
    if (i->fdate) {
        struct tm t;
        memset(&t, 0, sizeof(t));
        t.tm_year = (i->fdate >> 9) + 80, t.tm_mon = (i->fdate >> 5 & 15) - 1, t.tm_mday = i->fdate & 31;
        t.tm_hour = i->ftime >> 11, t.tm_min = i->ftime >> 5 & 63, t.tm_sec = (i->ftime & 31) * 2;
        t.tm_isdst = -1;
        time_t v = mktime(&t);
        e->mtime = v == (time_t)-1 ? 0 : (int64_t)v;
    }
}

/* ---------------------------------------------------------------- drives */

extfs_kind extfs_mount(int slot, const extfs_dev *dev)
{
    if (slot < 0 || slot >= EXTFS_SLOTS || dev->sector < 512 || dev->sector > 4096 || !dev->count) return EXTFS_NONE;
    extfs_unmount(slot);
    lock();
    S[slot].dev = *dev;
    char v[8];
    snprintf(v, sizeof(v), "%d:", slot);
    FATFS *f = calloc(1, sizeof(*f));
    if (f && f_mount(f, v, 1) == FR_OK) {
        S[slot].fat = f;
        S[slot].kind = f->fs_type == FS_EXFAT ? EXTFS_EXFAT : EXTFS_FAT;
    } else {
        f_mount(NULL, v, 0);
        free(f);
        S[slot].ntfs = extntfs_mount(&S[slot].dev);
        if (S[slot].ntfs) S[slot].kind = EXTFS_NTFS;
    }
    extfs_kind k = S[slot].kind;
    if (k == EXTFS_NONE) memset(&S[slot].dev, 0, sizeof(S[slot].dev));
    unlock();
    return k;
}

void extfs_unmount(int slot)
{
    if (!usable(slot)) return;
    lock();
    char v[8];
    snprintf(v, sizeof(v), "%d:", slot);
    if (S[slot].fat) {
        f_mount(NULL, v, 0);
        free(S[slot].fat);
    }
    if (S[slot].ntfs) extntfs_unmount(S[slot].ntfs);
    memset(&S[slot], 0, sizeof(S[slot]));
    unlock();
}

extfs_kind extfs_mounted(int slot)
{
    return usable(slot) ? S[slot].kind : EXTFS_NONE;
}
bool extfs_writable(int slot)
{
    return usable(slot) && S[slot].fat && S[slot].dev.write;
}

bool extfs_space(int slot, uint64_t *total, uint64_t *free_bytes)
{
    if (!usable(slot)) return false;
    bool ok;
    lock();
    if (S[slot].fat) {
        char v[8];
        FATFS *f;
        DWORD fre;
        snprintf(v, sizeof(v), "%d:", slot);
        ok = f_getfree(v, &fre, &f) == FR_OK;
        if (ok) {
            uint64_t cl = (uint64_t)f->csize * f->ssize;
            *total = (uint64_t)(f->n_fatent - 2) * cl;
            *free_bytes = (uint64_t)fre * cl;
        }
    } else {
        ok = extntfs_space(S[slot].ntfs, total, free_bytes);
    }
    unlock();
    return ok;
}

/* ---------------------------------------------------------------- names */

int extfs_stat(int slot, const char *path, extfs_entry *out)
{
    if (!usable(slot)) return ENODEV;
    memset(out, 0, sizeof(*out));
    if (is_top(path)) {
        out->is_dir = true;
        return 0;
    }
    if (!S[slot].fat) {
        lock();
        int r = extntfs_stat(S[slot].ntfs, path, out);
        unlock();
        return r;
    }
    char p[PATH_BUF];
    FILINFO i;
    if (!fat_path(p, slot, path)) return ENAMETOOLONG;
    lock();
    FRESULT r = f_stat(p, &i);
    unlock();
    if (r == FR_OK) from_info(out, &i);
    return err(r);
}

int extfs_mkdir(int slot, const char *path)
{
    char p[PATH_BUF];
    if (!usable(slot)) return ENODEV;
    if (!extfs_writable(slot)) return EROFS;
    if (is_top(path)) return EEXIST;
    if (!fat_path(p, slot, path)) return ENAMETOOLONG;
    lock();
    FRESULT r = f_mkdir(p);
    unlock();
    return err(r);
}

int extfs_remove(int slot, const char *path)
{
    char p[PATH_BUF];
    if (!usable(slot)) return ENODEV;
    if (!extfs_writable(slot)) return EROFS;
    if (is_top(path)) return EBUSY;
    if (!fat_path(p, slot, path)) return ENAMETOOLONG;
    lock();
    FRESULT r = f_unlink(p);
    if (r == FR_DENIED) { /* read-only files go too, as elsewhere; a folder with something in it stays */
        FILINFO i;
        if (f_stat(p, &i) == FR_OK && (i.fattrib & AM_RDO) && f_chmod(p, 0, AM_RDO) == FR_OK) {
            r = f_unlink(p);
            if (r != FR_OK) f_chmod(p, AM_RDO, AM_RDO);
        }
    }
    unlock();
    return err(r);
}

int extfs_rename(int slot, const char *from, const char *to)
{
    if (!usable(slot)) return ENODEV;
    if (!extfs_writable(slot)) return EROFS;
    if (is_top(from) || is_top(to)) return EBUSY;
    char *p = malloc(PATH_BUF * 2);
    if (!p) return ENOMEM;
    int r = ENAMETOOLONG;
    if (fat_path(p, slot, from) && fat_path(p + PATH_BUF, slot, to)) {
        lock();
        r = err(f_rename(p, p + PATH_BUF));
        unlock();
    }
    free(p);
    return r;
}

/* ---------------------------------------------------------------- files */

int extfs_open(int slot, const char *path, int flags, extfs_file **out)
{
    *out = NULL;
    if (!usable(slot)) return ENODEV;
    if (is_top(path)) return EISDIR;
    int acc = flags & O_ACCMODE, r;
    bool create = (flags & O_CREAT) != 0;
    if ((acc != O_RDONLY || create) && !extfs_writable(slot)) return EROFS;
    extfs_file *f = calloc(1, sizeof(*f));
    if (!f) return ENOMEM;
    f->append = (flags & O_APPEND) != 0;
    if (!S[slot].fat) {
        lock();
        r = extntfs_open(S[slot].ntfs, path, &f->nt, &f->size);
        unlock();
    } else {
        char p[PATH_BUF];
        BYTE m = (acc != O_WRONLY ? FA_READ : 0) | (acc != O_RDONLY ? FA_WRITE : 0);
        if (create && (flags & O_EXCL))
            m |= FA_CREATE_NEW;
        else if (create && (flags & O_TRUNC))
            m |= FA_CREATE_ALWAYS;
        else if (create)
            m |= FA_OPEN_ALWAYS;
        f->fil = calloc(1, sizeof(FIL));
        r = !f->fil ? ENOMEM : fat_path(p, slot, path) ? 0 : ENAMETOOLONG;
        if (!r) {
            lock();
            FRESULT fr = f_open(f->fil, p, m);
            if (fr == FR_OK && !create && (flags & O_TRUNC) && acc != O_RDONLY) {
                fr = f_truncate(f->fil);
                if (fr != FR_OK) f_close(f->fil);
            }
            unlock();
            r = err(fr);
        }
    }
    if (r) {
        free(f->fil);
        free(f);
        return r;
    }
    *out = f;
    return 0;
}

int64_t extfs_read(extfs_file *f, void *buf, uint32_t n)
{
    int64_t got;
    lock();
    if (f->fil) {
        UINT k = 0;
        got = f_read(f->fil, buf, n, &k) == FR_OK ? (int64_t)k : -1;
    } else {
        if (f->pos >= f->size)
            n = 0;
        else if (n > f->size - f->pos)
            n = (uint32_t)(f->size - f->pos);
        got = n ? extntfs_read(f->nt, f->pos, buf, n) : 0;
        if (got > 0) f->pos += (uint64_t)got;
    }
    unlock();
    return got;
}

int64_t extfs_write(extfs_file *f, const void *buf, uint32_t n)
{
    if (!f->fil) return -1;
    UINT k = 0;
    lock();
    FRESULT r = f->append ? f_lseek(f->fil, f_size(f->fil)) : FR_OK;
    if (r == FR_OK) r = f_write(f->fil, buf, n, &k);
    unlock();
    return r == FR_OK ? (int64_t)k : -1; /* fewer than asked: the drive is full */
}

/* Going past the end of a file open for writing makes it longer, as FatFs does it at once. */
bool extfs_seek(extfs_file *f, uint64_t pos)
{
    if (!f->fil) {
        f->pos = pos;
        return true;
    }
    lock();
    bool ok = f_lseek(f->fil, pos) == FR_OK && f_tell(f->fil) == pos;
    unlock();
    return ok;
}
uint64_t extfs_tell(const extfs_file *f)
{
    return f->fil ? f_tell(f->fil) : f->pos;
}
uint64_t extfs_size(const extfs_file *f)
{
    return f->fil ? f_size(f->fil) : f->size;
}

int extfs_truncate(extfs_file *f, uint64_t size)
{
    if (!f->fil) return EROFS;
    lock();
    FSIZE_t at = f_tell(f->fil);
    FRESULT r = f_lseek(f->fil, size);
    if (r == FR_OK) r = f_truncate(f->fil);
    if (r == FR_OK) r = f_lseek(f->fil, at < size ? at : size);
    unlock();
    return err(r);
}

int extfs_close(extfs_file *f)
{
    int r = 0;
    lock();
    if (f->fil) {
        r = err(f_close(f->fil));
        free(f->fil);
    } else {
        extntfs_close(f->nt);
    }
    unlock();
    free(f);
    return r;
}

/* ---------------------------------------------------------------- folders */

int extfs_opendir(int slot, const char *path, extfs_dir **out)
{
    *out = NULL;
    if (!usable(slot)) return ENODEV;
    extfs_dir *d = calloc(1, sizeof(*d));
    if (!d) return ENOMEM;
    int r;
    lock();
    if (S[slot].fat) {
        char p[PATH_BUF];
        d->dir = calloc(1, sizeof(FDIR));
        r = !d->dir ? ENOMEM : fat_path(p, slot, path) ? err(f_opendir(d->dir, p)) : ENAMETOOLONG;
    } else {
        r = extntfs_opendir(S[slot].ntfs, path, &d->nt);
    }
    unlock();
    if (r) {
        free(d->dir);
        free(d);
        return r;
    }
    *out = d;
    return 0;
}

bool extfs_readdir(extfs_dir *d, extfs_entry *out)
{
    bool ok;
    lock();
    if (d->dir) {
        FILINFO i;
        ok = f_readdir(d->dir, &i) == FR_OK && i.fname[0];
        if (ok) from_info(out, &i);
    } else {
        ok = extntfs_readdir(d->nt, out);
    }
    unlock();
    return ok;
}

void extfs_closedir(extfs_dir *d)
{
    lock();
    if (d->dir) f_closedir(d->dir);
    if (d->nt) extntfs_closedir(d->nt);
    unlock();
    free(d->dir);
    free(d);
}

/* ---------------------------------------------------------------- format */

bool extfs_format_fat32(const extfs_dev *dev, const char *label)
{
    const UINT work = 0x10000;
    void *w = malloc(work);
    if (!w || !dev->write) {
        free(w);
        return false;
    }
    /* cluster sizes as Windows picks them up to 32 GB, and the largest FAT32 has beyond */
    uint64_t gb = dev->count * dev->sector >> 30;
    MKFS_PARM p = {FM_FAT32, 2, 0, 0, gb < 8 ? 4096 : gb < 16 ? 8192 : gb < 32 ? 16384 : 32768};
    if (gb < 1) p.au_size = 0;
    if (p.au_size && p.au_size < dev->sector) p.au_size = dev->sector;
    char v[8], l[32];
    snprintf(v, sizeof(v), "%d:", FORMAT_SLOT);
    snprintf(l, sizeof(l), "%d:%.11s", FORMAT_SLOT, label);
    lock();
    memset(&S[FORMAT_SLOT], 0, sizeof(S[0]));
    S[FORMAT_SLOT].dev = *dev;
    bool ok = f_mkfs(v, &p, w, work) == FR_OK;
    FATFS *f = calloc(1, sizeof(*f));
    if (ok) ok = f && f_mount(f, v, 1) == FR_OK && f->fs_type == FS_FAT32 && f_setlabel(l) == FR_OK;
    f_mount(NULL, v, 0);
    free(f);
    memset(&S[FORMAT_SLOT], 0, sizeof(S[0]));
    unlock();
    free(w);
    return ok;
}
