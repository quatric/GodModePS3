/* NTFS drives, read-only, on NTFS-3G's library: its own files are in ntfs/. See extfs_int.h. */
#include "config.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "types.h"
#include "attrib.h"
#include "device.h"
#include "dir.h"
#include "inode.h"
#include "logging.h"
#include "unistr.h"
#include "volume.h"
#include "ntfstime.h"

#include "extfs_int.h"

#define PAGE  0x8000 /* the library reads its records a few hundred bytes at a time */
#define PAGES 16

typedef struct {
    const extfs_dev *d;
    s64 start, len, pos; /* bytes */
    u8 *mem;
    s64 at[PAGES]; /* the page's offset, -1: empty */
    u32 used[PAGES], tick;
} disk;

struct extntfs {
    ntfs_volume *vol;
    struct ntfs_device *dev;
    disk k;
};
struct extntfs_file {
    ntfs_inode *ni;
    ntfs_attr *na;
};
struct extntfs_dir {
    extfs_entry *e;
    int n, cap, at;
    bool failed;
};

/* ---------------------------------------------------------------- the partition as a device */

/* Any bytes of the partition, by way of a small cache of pages; long whole-sector runs go straight. */
static s64 disk_pread(disk *k, void *buf, s64 count, s64 off)
{
    u8 *out = buf;
    s64 done = 0;
    const u32 ss = k->d->sector;
    if (off < 0 || count < 0 || off >= k->len) return off < 0 || count < 0 ? -1 : 0;
    if (count > k->len - off) count = k->len - off;
    while (done < count) {
        s64 p = off + done, left = count - done;
        if (left >= PAGE && p % ss == 0) {
            u32 n = (u32)((left > 0x100000 ? 0x100000 : left) / ss);
            if (!k->d->read(k->d->ctx, (u64)(k->start + p) / ss, n, out + done)) return done ? done : -1;
            done += (s64)n * ss;
            continue;
        }
        s64 page = p / PAGE * PAGE;
        int i = 0, old = 0;
        for (; i < PAGES && k->at[i] != page; i++)
            if (k->used[i] < k->used[old]) old = i;
        if (i == PAGES) {
            i = old;
            s64 n = k->len - page < PAGE ? k->len - page : PAGE;
            k->at[i] = -1;
            if (!k->d->read(k->d->ctx, (u64)(k->start + page) / ss, (u32)(n / ss), k->mem + (size_t)i * PAGE))
                return done ? done : -1;
            k->at[i] = page;
        }
        k->used[i] = ++k->tick;
        s64 in = p - page, n = PAGE - in < left ? PAGE - in : left;
        memcpy(out + done, k->mem + (size_t)i * PAGE + in, (size_t)n);
        done += n;
    }
    return done;
}

static int d_open(struct ntfs_device *dev, int flags)
{
    (void)flags;
    NDevSetOpen(dev);
    NDevSetReadOnly(dev);
    return 0;
}
static int d_close(struct ntfs_device *dev)
{
    NDevClearOpen(dev);
    return 0;
}
static s64 d_seek(struct ntfs_device *dev, s64 off, int whence)
{
    disk *k = dev->d_private;
    s64 p = whence == SEEK_SET ? off : whence == SEEK_CUR ? k->pos + off : k->len + off;
    if (p < 0) {
        errno = EINVAL;
        return -1;
    }
    return k->pos = p;
}
static s64 fail(s64 r)
{
    if (r < 0) errno = EIO;
    return r;
}
static s64 d_pread(struct ntfs_device *dev, void *buf, s64 n, s64 off)
{
    return fail(disk_pread(dev->d_private, buf, n, off));
}
static s64 d_read(struct ntfs_device *dev, void *buf, s64 n)
{
    disk *k = dev->d_private;
    s64 r = fail(disk_pread(k, buf, n, k->pos));
    if (r > 0) k->pos += r;
    return r;
}
static s64 no_write(void)
{
    errno = EROFS;
    return -1;
}
static s64 d_write(struct ntfs_device *dev, const void *buf, s64 n)
{
    (void)dev, (void)buf, (void)n;
    return no_write();
}
static s64 d_pwrite(struct ntfs_device *dev, const void *buf, s64 n, s64 off)
{
    (void)dev, (void)buf, (void)n, (void)off;
    return no_write();
}
static int d_sync(struct ntfs_device *dev)
{
    (void)dev;
    return 0;
}
static int d_stat(struct ntfs_device *dev, struct stat *st)
{
    disk *k = dev->d_private;
    memset(st, 0, sizeof(*st));
    st->st_mode = S_IFBLK;
    st->st_size = k->len;
    return 0;
}
static int d_ioctl(struct ntfs_device *dev, int request, void *arg)
{
    (void)dev, (void)request, (void)arg;
    errno = EOPNOTSUPP;
    return -1;
}

static struct ntfs_device_operations OPS = {
    .open = d_open,
    .close = d_close,
    .seek = d_seek,
    .read = d_read,
    .write = d_write,
    .pread = d_pread,
    .pwrite = d_pwrite,
    .sync = d_sync,
    .stat = d_stat,
    .ioctl = d_ioctl,
};

/* ---------------------------------------------------------------- finding the partition */

static u32 le32at(const u8 *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24;
}
static u64 le64at(const u8 *p)
{
    return le32at(p) | (u64)le32at(p + 4) << 32;
}

static extntfs *try_at(const extfs_dev *d, u64 lba, u8 *b)
{
    if (lba >= d->count || !d->read(d->ctx, lba, 1, b) || memcmp(b + 3, "NTFS    ", 8)) return NULL;
    u64 sectors = le64at(b + 0x28) + 1; /* with the backup boot sector after the volume */
    if (sectors > d->count - lba) sectors = d->count - lba;
    extntfs *n = calloc(1, sizeof(*n));
    if (!n) return NULL;
    n->k.d = d;
    n->k.start = (s64)(lba * d->sector);
    n->k.len = (s64)(sectors * d->sector);
    n->k.mem = malloc((size_t)PAGES * PAGE);
    for (int i = 0; i < PAGES; i++)
        n->k.at[i] = -1;
    n->dev = n->k.mem ? ntfs_device_alloc("ps3", 0, &OPS, &n->k) : NULL;
    /* Read-only, so a dirty journal or a hibernated Windows does no harm: files just may be a little out of date. */
    if (n->dev) n->vol = ntfs_device_mount(n->dev, NTFS_MNT_RDONLY | NTFS_MNT_FORENSIC | NTFS_MNT_IGNORE_HIBERFILE);
    if (n->vol) return n;
    if (n->dev) ntfs_device_free(n->dev);
    free(n->k.mem);
    free(n);
    return NULL;
}

extntfs *extntfs_mount(const extfs_dev *d)
{
    u8 *b = malloc(4096), *t = malloc(4096);
    extntfs *n = NULL;
    ntfs_log_set_handler(ntfs_log_handler_null);
    if (b && t && !(n = try_at(d, 0, b)) && d->read(d->ctx, 0, 1, t) && t[510] == 0x55 && t[511] == 0xAA) {
        bool gpt = false;
        for (int i = 0; i < 4 && !n; i++) {
            const u8 *p = t + 446 + i * 16;
            if (p[4] == 0xEE)
                gpt = true;
            else if (p[4] == 0x07 && le32at(p + 8))
                n = try_at(d, le32at(p + 8), b);
        }
        if (!n && gpt && d->read(d->ctx, 1, 1, t) && !memcmp(t, "EFI PART", 8)) {
            u64 lba = le64at(t + 72);
            u32 count = le32at(t + 80), size = le32at(t + 84);
            if (size < 128 || size > d->sector || (d->sector % size)) size = 128;
            if (count > 128) count = 128;
            u32 per = d->sector / size;
            for (u32 i = 0; i < count && !n; i++) {
                if (i % per == 0 && !d->read(d->ctx, lba + i / per, 1, t)) break;
                u64 first = le64at(t + i % per * size + 32);
                if (first) n = try_at(d, first, b);
            }
        }
    }
    free(b);
    free(t);
    return n;
}

void extntfs_unmount(extntfs *n)
{
    ntfs_umount(n->vol, TRUE); /* closes and frees the device too */
    free(n->k.mem);
    free(n);
}

bool extntfs_space(extntfs *n, uint64_t *total, uint64_t *free_bytes)
{
    ntfs_volume *v = n->vol;
    *total = (u64)v->nr_clusters << v->cluster_size_bits;
    u8 *b = malloc(0x10000);
    if (!b || !v->lcnbmp_na) {
        free(b);
        return false;
    }
    /* clear bits of $Bitmap are free clusters */
    s64 used = 0, bits = 0, got;
    for (s64 at = 0; bits < v->nr_clusters && (got = ntfs_attr_pread(v->lcnbmp_na, at, 0x10000, b)) > 0; at += got)
        for (s64 i = 0; i < got && bits < v->nr_clusters; i++)
            for (int j = 0; j < 8 && bits < v->nr_clusters; j++, bits++)
                used += b[i] >> j & 1;
    free(b);
    *free_bytes = (u64)(v->nr_clusters - used) << v->cluster_size_bits;
    return bits == v->nr_clusters;
}

/* ---------------------------------------------------------------- files */

static ntfs_inode *lookup(extntfs *n, const char *path, int *e)
{
    errno = 0;
    ntfs_inode *ni = ntfs_pathname_to_inode(n->vol, NULL, path);
    if (!ni) *e = errno ? errno : ENOENT;
    return ni;
}

static void describe(ntfs_inode *ni, extfs_entry *e)
{
    e->is_dir = (ni->mrec->flags & MFT_RECORD_IS_DIRECTORY) != 0;
    e->size = e->is_dir ? 0 : (u64)ni->data_size;
    e->mtime = (int64_t)ntfs2timespec(ni->last_data_change_time).tv_sec;
}

int extntfs_stat(extntfs *n, const char *path, extfs_entry *out)
{
    int e = 0;
    ntfs_inode *ni = lookup(n, path, &e);
    if (!ni) return e;
    describe(ni, out);
    const char *s = strrchr(path, '/');
    strncpy(out->name, s ? s + 1 : path, sizeof(out->name) - 1);
    ntfs_inode_close(ni);
    return 0;
}

int extntfs_open(extntfs *n, const char *path, extntfs_file **out, uint64_t *size)
{
    int e = 0;
    ntfs_inode *ni = lookup(n, path, &e);
    if (!ni) return e;
    if (ni->mrec->flags & MFT_RECORD_IS_DIRECTORY) {
        ntfs_inode_close(ni);
        return EISDIR;
    }
    extntfs_file *f = calloc(1, sizeof(*f));
    errno = 0;
    ntfs_attr *na = f ? ntfs_attr_open(ni, AT_DATA, AT_UNNAMED, 0) : NULL;
    if (!na) {
        e = errno ? errno : EIO;
        free(f);
        ntfs_inode_close(ni);
        return e;
    }
    f->ni = ni;
    f->na = na;
    *size = (u64)na->data_size;
    *out = f;
    return 0;
}

int64_t extntfs_read(extntfs_file *f, uint64_t pos, void *buf, uint32_t len)
{
    u32 done = 0;
    while (done < len) {
        s64 r = ntfs_attr_pread(f->na, (s64)(pos + done), len - done, (u8 *)buf + done);
        if (r < 0) return done ? (int64_t)done : -1;
        if (!r) break;
        done += (u32)r;
    }
    return done;
}

void extntfs_close(extntfs_file *f)
{
    ntfs_attr_close(f->na);
    ntfs_inode_close(f->ni);
    free(f);
}

/* ---------------------------------------------------------------- folders */

typedef struct {
    extntfs_dir *d;
    MFT_REF *refs;
} fill_ctx;

static int fill(void *ctx, const ntfschar *name, const int len, const int type, const s64 pos, const MFT_REF mref,
                const unsigned dt)
{
    fill_ctx *c = ctx;
    extntfs_dir *d = c->d;
    (void)pos, (void)dt;
    if (type == FILE_NAME_DOS) return 0; /* the short twin of a long name */
    if (MREF(mref) < FILE_first_user) return 0; /* $MFT and the others */
    char *s = NULL;
    if (ntfs_ucstombs(name, len, &s, 0) < 0 || !s) {
        free(s);
        return 0;
    }
    if (strcmp(s, ".") && strcmp(s, "..")) {
        if (d->n == d->cap) {
            int cap = d->cap ? d->cap * 2 : 32;
            extfs_entry *e = realloc(d->e, (size_t)cap * sizeof(*e));
            if (e) d->e = e;
            MFT_REF *r = realloc(c->refs, (size_t)cap * sizeof(*r));
            if (r) c->refs = r;
            if (!e || !r) {
                free(s);
                d->failed = true;
                return -1;
            }
            d->cap = cap;
        }
        memset(&d->e[d->n], 0, sizeof(d->e[0]));
        strncpy(d->e[d->n].name, s, sizeof(d->e[0].name) - 1);
        c->refs[d->n++] = mref;
    }
    free(s);
    return 0;
}

int extntfs_opendir(extntfs *n, const char *path, extntfs_dir **out)
{
    int e = 0;
    ntfs_inode *ni = lookup(n, path[0] ? path : "/", &e);
    if (!ni) return e;
    if (!(ni->mrec->flags & MFT_RECORD_IS_DIRECTORY)) {
        ntfs_inode_close(ni);
        return ENOTDIR;
    }
    extntfs_dir *d = calloc(1, sizeof(*d));
    fill_ctx c = {d, NULL};
    s64 pos = 0;
    if (d && (ntfs_readdir(ni, &pos, &c, fill) != 0 || d->failed)) e = d->failed ? ENOMEM : EIO;
    ntfs_inode_close(ni);
    if (!d) return ENOMEM;
    for (int i = 0; !e && i < d->n; i++) {
        ntfs_inode *x = ntfs_inode_open(n->vol, c.refs[i]);
        if (!x) continue; /* listed all the same, as an empty file */
        describe(x, &d->e[i]);
        ntfs_inode_close(x);
    }
    free(c.refs);
    if (e) {
        extntfs_closedir(d);
        return e;
    }
    *out = d;
    return 0;
}

bool extntfs_readdir(extntfs_dir *d, extfs_entry *out)
{
    if (d->at >= d->n) return false;
    *out = d->e[d->at++];
    return true;
}

void extntfs_closedir(extntfs_dir *d)
{
    free(d->e);
    free(d);
}
