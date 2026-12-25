/* See extdrv.h. */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/reent.h>
#include <sys/stat.h>
#include <sys/syscalls.h>

#include <gccore.h>
#include "extdrv.h"
#include "extfs.h"

#define FD_BASE  0x4000 /* clear of the system's */
#define FD_COUNT 48
#define DIR_MARK 0x474D5844 /* "GMXD" */

static struct __syscalls_t sys;
static mutex_t mtx;
static bool hooked;

static struct {
    extfs_file *f;
    int slot;
    bool used;
} fds[FD_COUNT];

typedef struct {
    DIR d; /* first: the C library passes it about */
    extfs_dir *e;
    int slot;
    struct dirent de;
} ext_dirp;

static void lock(void)
{
    LWP_MutexLock(mtx);
}
static void unlock(void)
{
    LWP_MutexUnlock(mtx);
}

/* ---------------------------------------------------------------- drives */

static bool rd(void *c, uint64_t lba, uint32_t n, void *b)
{
    return stor_read(c, lba, n, b);
}
static bool wr(void *c, uint64_t lba, uint32_t n, const void *b)
{
    return stor_write(c, lba, n, b);
}

const char *extdrv_mount(int slot, stor *drive, bool *writable)
{
    extfs_dev d = {rd, wr, drive, drive->sector, drive->count};
    if (!hooked) return NULL;
    extfs_kind k = extfs_mount(slot, &d);
    *writable = extfs_writable(slot);
    return k == EXTFS_EXFAT ? "exFAT" : k == EXTFS_FAT ? "FAT32" : k == EXTFS_NTFS ? "NTFS" : NULL;
}

void extdrv_unmount(int slot)
{
    if (extfs_mounted(slot) == EXTFS_NONE) return;
    lock();
    for (int i = 0; i < FD_COUNT; i++)
        if (fds[i].f && fds[i].slot == slot) {
            extfs_close(fds[i].f);
            fds[i].f = NULL; /* the number stays taken until its owner closes it */
        }
    extfs_unmount(slot);
    unlock();
}

bool extdrv_space(int slot, uint64_t *total, uint64_t *free_bytes)
{
    return extfs_space(slot, total, free_bytes);
}

typedef struct {
    stor *s;
    void (*progress)(uint64_t, void *);
    void *ctx;
    uint64_t done;
} fmt_ctx;

static bool fmt_rd(void *c, uint64_t lba, uint32_t n, void *b)
{
    return stor_read(((fmt_ctx *)c)->s, lba, n, b);
}
static bool fmt_wr(void *c, uint64_t lba, uint32_t n, const void *b)
{
    fmt_ctx *f = c;
    f->done += (uint64_t)n * f->s->sector;
    if (f->progress) f->progress(f->done, f->ctx);
    return stor_write(f->s, lba, n, b);
}

bool extdrv_format(stor *drive, const char *label, void (*progress)(uint64_t, void *), void *ctx)
{
    fmt_ctx c = {drive, progress, ctx, 0};
    extfs_dev d = {fmt_rd, fmt_wr, &c, drive->sector, drive->count};
    return extfs_format_fat32(&d, label);
}

/* ---------------------------------------------------------------- the C library's calls */

/* "/gmx3/a/b" -> 3 and "/a/b"; -1: not one of these */
static int split(const char *path, const char **rest)
{
    if (!path || strncmp(path, "/gmx", 4) || path[4] < '0' || path[4] >= '0' + EXTFS_SLOTS) return -1;
    if (path[5] && path[5] != '/') return -1;
    *rest = path[5] ? path + 5 : "/";
    return path[4] - '0';
}

bool extdrv_is_path(const char *real)
{
    const char *p;
    return split(real, &p) >= 0;
}

static int fail(struct _reent *r, int e)
{
    if (!e) return 0;
    r->_errno = e;
    return -1;
}

static bool ours(int fd)
{
    return fd >= FD_BASE && fd < FD_BASE + FD_COUNT;
}
static extfs_file *file_of(int fd)
{
    return fds[fd - FD_BASE].used ? fds[fd - FD_BASE].f : NULL;
}

static void to_stat(struct stat *st, bool dir, uint64_t size, int64_t mtime)
{
    memset(st, 0, sizeof(*st));
    st->st_mode = dir ? S_IFDIR | 0777 : S_IFREG | 0666;
    st->st_nlink = 1;
    st->st_size = (off_t)size;
    st->st_blksize = 0x8000; /* what the C library buffers */
    st->st_blocks = (size + 511) / 512;
    st->st_atime = st->st_mtime = st->st_ctime = (time_t)mtime;
}

static int x_open(struct _reent *r, const char *path, int flags, int mode)
{
    const char *p;
    int s = split(path, &p);
    if (s < 0) return sys.open_r(r, path, flags, mode);
    lock();
    int i = 0, e;
    while (i < FD_COUNT && fds[i].used)
        i++;
    e = i == FD_COUNT ? EMFILE : extfs_open(s, p, flags, &fds[i].f);
    if (!e) fds[i].used = true, fds[i].slot = s;
    unlock();
    return e ? fail(r, e) : FD_BASE + i;
}

static int x_close(struct _reent *r, int fd)
{
    if (!ours(fd)) return sys.close_r(r, fd);
    lock();
    int i = fd - FD_BASE, e = 0;
    if (!fds[i].used)
        e = EBADF;
    else if (fds[i].f)
        e = extfs_close(fds[i].f);
    else
        e = EIO; /* its drive has gone */
    fds[i].f = NULL;
    fds[i].used = false;
    unlock();
    return fail(r, e);
}

static _ssize_t x_read(struct _reent *r, int fd, void *b, size_t n)
{
    if (!ours(fd)) return sys.read_r(r, fd, b, n);
    lock();
    extfs_file *f = file_of(fd);
    int64_t k = f ? extfs_read(f, b, (uint32_t)n) : -1;
    unlock();
    return k < 0 ? fail(r, f ? EIO : EBADF) : (_ssize_t)k;
}

static _ssize_t x_write(struct _reent *r, int fd, const void *b, size_t n)
{
    if (!ours(fd)) return sys.write_r(r, fd, b, n);
    lock();
    extfs_file *f = file_of(fd);
    int64_t k = f ? extfs_write(f, b, (uint32_t)n) : -1;
    unlock();
    if (k < 0) return fail(r, f ? EIO : EBADF);
    if (!k && n) return fail(r, ENOSPC);
    return (_ssize_t)k;
}

static int64_t seek_to(struct _reent *r, int fd, int64_t pos, int dir)
{
    lock();
    extfs_file *f = file_of(fd);
    int e = f ? 0 : EBADF;
    if (f) {
        if (dir == SEEK_CUR) pos += (int64_t)extfs_tell(f);
        if (dir == SEEK_END) pos += (int64_t)extfs_size(f);
        if (pos < 0)
            e = EINVAL;
        else if (!extfs_seek(f, (uint64_t)pos))
            e = EIO;
    }
    unlock();
    return e ? fail(r, e) : pos;
}
static _off_t x_lseek(struct _reent *r, int fd, _off_t pos, int dir)
{
    return ours(fd) ? (_off_t)seek_to(r, fd, pos, dir) : sys.lseek_r(r, fd, pos, dir);
}
static _off64_t x_lseek64(struct _reent *r, int fd, _off64_t pos, int dir)
{
    return ours(fd) ? (_off64_t)seek_to(r, fd, pos, dir) : sys.lseek64_r(r, fd, pos, dir);
}

static int fd_stat(struct _reent *r, int fd, struct stat *st)
{
    lock();
    extfs_file *f = file_of(fd);
    if (f) to_stat(st, false, extfs_size(f), 0);
    unlock();
    return fail(r, f ? 0 : EBADF);
}
static int x_fstat(struct _reent *r, int fd, struct stat *st)
{
    return ours(fd) ? fd_stat(r, fd, st) : sys.fstat_r(r, fd, st);
}
static int x_fstat64(struct _reent *r, int fd, struct stat *st)
{
    return ours(fd) ? fd_stat(r, fd, st) : sys.fstat64_r(r, fd, st);
}

static int path_stat(struct _reent *r, int s, const char *p, struct stat *st)
{
    extfs_entry *e = malloc(sizeof(*e));
    if (!e) return fail(r, ENOMEM);
    int x = extfs_stat(s, p, e);
    if (!x) to_stat(st, e->is_dir, e->size, e->mtime);
    free(e);
    return fail(r, x);
}
static int x_stat(struct _reent *r, const char *path, struct stat *st)
{
    const char *p;
    int s = split(path, &p);
    return s >= 0 ? path_stat(r, s, p, st) : sys.stat_r(r, path, st);
}
static int x_stat64(struct _reent *r, const char *path, struct stat *st)
{
    const char *p;
    int s = split(path, &p);
    return s >= 0 ? path_stat(r, s, p, st) : sys.stat64_r(r, path, st);
}

static int x_ftruncate(struct _reent *r, int fd, off_t len)
{
    if (!ours(fd)) return sys.ftruncate_r(r, fd, len);
    lock();
    extfs_file *f = file_of(fd);
    int e = f ? extfs_truncate(f, (uint64_t)len) : EBADF;
    unlock();
    return fail(r, e);
}
static int x_fsync(struct _reent *r, int fd)
{
    return ours(fd) ? 0 : sys.fsync_r(r, fd);
}

static int remove_kind(struct _reent *r, int s, const char *p, bool dir)
{
    struct stat st;
    if (path_stat(r, s, p, &st) != 0) return -1;
    if ((S_ISDIR(st.st_mode) != 0) != dir) return fail(r, dir ? ENOTDIR : EISDIR);
    return fail(r, extfs_remove(s, p));
}
static int x_unlink(struct _reent *r, const char *path)
{
    const char *p;
    int s = split(path, &p);
    return s >= 0 ? remove_kind(r, s, p, false) : sys.unlink_r(r, path);
}
static int x_rmdir(struct _reent *r, const char *path)
{
    const char *p;
    int s = split(path, &p);
    return s >= 0 ? remove_kind(r, s, p, true) : sys.rmdir_r(r, path);
}
static int x_mkdir(struct _reent *r, const char *path, mode_t mode)
{
    const char *p;
    int s = split(path, &p);
    return s >= 0 ? fail(r, extfs_mkdir(s, p)) : sys.mkdir_r(r, path, mode);
}
static int x_rename(struct _reent *r, const char *from, const char *to)
{
    const char *a, *b;
    int s = split(from, &a), t = split(to, &b);
    if (s < 0 && t < 0) return sys.rename_r(r, from, to);
    return fail(r, s == t ? extfs_rename(s, a, b) : EXDEV);
}

static DIR *x_opendir(struct _reent *r, const char *path)
{
    const char *p;
    int s = split(path, &p);
    if (s < 0) return sys.opendir_r(r, path);
    ext_dirp *d = calloc(1, sizeof(*d));
    int e = d ? extfs_opendir(s, p, &d->e) : ENOMEM;
    if (e) {
        free(d);
        fail(r, e);
        return NULL;
    }
    d->d.dd_fd = -1;
    d->d.dd_flags = DIR_MARK;
    d->slot = s;
    return &d->d;
}
static struct dirent *x_readdir(struct _reent *r, DIR *dir)
{
    if (!dir || dir->dd_flags != DIR_MARK) return sys.readdir_r(r, dir);
    ext_dirp *d = (ext_dirp *)dir;
    if (extfs_mounted(d->slot) == EXTFS_NONE) return NULL;
    extfs_entry *e = malloc(sizeof(*e));
    bool ok = e && extfs_readdir(d->e, e);
    if (ok) {
        memset(&d->de, 0, sizeof(d->de));
        snprintf(d->de.d_name, sizeof(d->de.d_name), "%s", e->name);
        d->de.d_namlen = (uint16_t)strlen(d->de.d_name);
        d->de.d_type = e->is_dir ? DT_DIR : DT_REG;
        d->de.d_ino = 1;
    }
    free(e);
    return ok ? &d->de : NULL;
}
static int x_closedir(struct _reent *r, DIR *dir)
{
    if (!dir || dir->dd_flags != DIR_MARK) return sys.closedir_r(r, dir);
    ext_dirp *d = (ext_dirp *)dir;
    extfs_closedir(d->e);
    free(d);
    return 0;
}

void extdrv_hook(void)
{
    if (hooked || LWP_MutexInit(&mtx, true) != 0) return;
    extfs_set_lock(lock, unlock);
    sys = __syscalls;
#define HOOK(name)                                                                                                     \
    if (sys.name##_r) __syscalls.name##_r = x_##name
    HOOK(open);
    HOOK(close);
    HOOK(read);
    HOOK(write);
    HOOK(lseek);
    HOOK(lseek64);
    HOOK(fstat);
    HOOK(fstat64);
    HOOK(stat);
    HOOK(stat64);
    HOOK(ftruncate);
    HOOK(fsync);
    HOOK(unlink);
    HOOK(rmdir);
    HOOK(mkdir);
    HOOK(rename);
    HOOK(opendir);
    HOOK(readdir);
    HOOK(closedir);
#undef HOOK
    hooked = true;
}
