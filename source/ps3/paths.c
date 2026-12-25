/* The app names files by drive ("hdd0:/x", "usb1:/x"), and so do many calls of the C library in the code shared with
 * GodModeWii, where those are devices of the library's own. The PS3's library passes paths to the system, so they are
 * turned into the system's ("/dev_hdd0/x") on the way. */
#include <stdio.h>
#include <string.h>
#include <sys/reent.h>
#include <sys/syscalls.h>

#include "extdrv.h"
#include "system.h"
#include "vfs.h"

static struct __syscalls_t sys;

typedef struct {
    char p[VFS_PATH_MAX];
} path_buf;

static const char *real(const char *path, path_buf *b)
{
    if (!path || path[0] == '/' || !strchr(path, ':')) return path;
    return vfs_os_path(path, b->p, sizeof(b->p)) ? b->p : path;
}

static int p_open(struct _reent *r, const char *f, int flags, int mode)
{
    path_buf b;
    return sys.open_r(r, real(f, &b), flags, mode);
}
static int p_stat(struct _reent *r, const char *f, struct stat *st)
{
    path_buf b;
    return sys.stat_r(r, real(f, &b), st);
}
static int p_unlink(struct _reent *r, const char *f)
{
    path_buf b;
    return sys.unlink_r(r, real(f, &b));
}
static int p_rmdir(struct _reent *r, const char *f)
{
    path_buf b;
    return sys.rmdir_r(r, real(f, &b));
}
static int p_mkdir(struct _reent *r, const char *f, mode_t mode)
{
    path_buf b;
    return sys.mkdir_r(r, real(f, &b), mode);
}
static int p_rename(struct _reent *r, const char *from, const char *to)
{
    path_buf a, b;
    return sys.rename_r(r, real(from, &a), real(to, &b));
}
static DIR *p_opendir(struct _reent *r, const char *f)
{
    path_buf b;
    return sys.opendir_r(r, real(f, &b));
}

void sys_paths_init(void)
{
    if (sys.open_r) return;
    extdrv_hook(); /* gets the paths these make */
    sys = __syscalls;
#define HOOK(name)                                                                                                     \
    if (sys.name##_r) __syscalls.name##_r = p_##name
    HOOK(open);
    HOOK(stat);
    HOOK(unlink);
    HOOK(rmdir);
    HOOK(mkdir);
    HOOK(rename);
    HOOK(opendir);
#undef HOOK
}
