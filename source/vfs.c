#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <malloc.h>
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/file.h>

#include "vfs.h"
#include "arcfs.h"
#include "ui.h"
#include "risk.h"
#include "archive.h"
#include "storage.h"

vfs_dev g_devs[DEV_COUNT] = {
    [DEV_HDD0] = {"hdd0:", "hdd0:/", "Hard Disk", "HDD0", true},
    [DEV_USB0] = {"usb1:", "usb1:/", "USB Drive 1", "USB1"},
    [DEV_USB1] = {"usb2:", "usb2:/", "USB Drive 2", "USB2"},
    [DEV_USB2] = {"usb3:", "usb3:/", "USB Drive 3", "USB3"},
    [DEV_USB3] = {"usb4:", "usb4:/", "USB Drive 4", "USB4"},
    [DEV_USB4] = {"usb5:", "usb5:/", "USB Drive 5", "USB5"},
    [DEV_USB5] = {"usb6:", "usb6:/", "USB Drive 6", "USB6"},
    [DEV_USB6] = {"usb7:", "usb7:/", "USB Drive 7", "USB7"},
    [DEV_USB7] = {"usb8:", "usb8:/", "USB Drive 8", "USB8"},
    [DEV_SDC] = {"sd:", "sd:/", "SD Card", "SD"},
    [DEV_MS] = {"ms:", "ms:/", "Memory Stick", "MS"},
    [DEV_CF] = {"cf:", "cf:/", "CompactFlash", "CF"},
    [DEV_DISC] = {"disc:", "disc:/", "Disc (Blu-ray drive)", "DISC", true},
    [DEV_HDD1] = {"hdd1:", "hdd1:/", "Hard Disk cache", "HDD1"},
    [DEV_FLASH] = {"flash:", "flash:/", "System flash", "FLASH", true},
    [DEV_FLASH2] = {"flash2:", "flash2:/", "System settings", "FLASH2"},
    [DEV_FLASH3] = {"flash3:", "flash3:/", "System flash 3", "FLASH3"},
    [DEV_BLIND] = {"blind:", "blind:/", "System flash (WRITABLE)", "BLIND"},
};

const char *g_write_err;

/* ---------------------------------------------------------------- paths */

int vfs_dev_of(const char *path)
{
    for (int i = 0; i < DEV_COUNT; i++)
        if (strncmp(path, g_devs[i].prefix, strlen(g_devs[i].prefix)) == 0) return i;
    return -1;
}

bool vfs_is_protected(int dev)
{
    return dev == DEV_BLIND || dev == DEV_FLASH2 || dev == DEV_FLASH3;
}

bool vfs_is_virtual(int dev)
{
    (void)dev;
    return false;
}
bool vfs_is_card(int dev)
{
    (void)dev;
    return false;
}

void vfs_shown_path(const char *path, char *out, size_t n)
{
    size_t k = 0;
    if (!n) return;
    for (const char *q = path; *q && k + 1 < n; q++)
        if (!(q[0] == '|' && q[1] == '/')) out[k++] = *q;
    out[k] = '\0';
}

bool vfs_is_archive(const char *path)
{
    return arcfs_is_path(path);
}

bool vfs_is_readonly(const char *path)
{
    int dev = vfs_dev_of(path);
    return arcfs_is_path(path) || (dev >= 0 && g_devs[dev].readonly);
}

const char *vfs_dev_root(int dev)
{
    return g_devs[dev].root;
}

bool vfs_is_root(const char *path)
{
    int d = vfs_dev_of(path);
    return d >= 0 && strcmp(path, vfs_dev_root(d)) == 0;
}

/* "hdd0:/games/x" -> "/dev_hdd0/games/x" */
static bool to_real(const char *path, char *out, size_t outsz)
{
    int d = vfs_dev_of(path);
    if (d < 0 || !g_devs[d].real[0]) return false;
    const char *rel = path + strlen(g_devs[d].prefix);
    int n = snprintf(out, outsz, "%s%s", g_devs[d].real, rel);
    return n > 0 && (size_t)n < outsz;
}

bool vfs_os_path(const char *path, char *out, size_t outsz)
{
    return !arcfs_is_path(path) && to_real(path, out, outsz);
}

bool vfs_parent(const char *path, char *out, size_t outsz)
{
    int d = vfs_dev_of(path);
    if (d < 0 || vfs_is_root(path)) return false;
    snprintf(out, outsz, "%s", path);
    char *bar = strrchr(out, '|');
    if (bar) {
        char *rest = bar + 1;
        while (*rest == '/')
            rest++;
        if (!*rest) { /* top of an archive: back to the folder holding it */
            char tmp[VFS_PATH_MAX * 2];
            *bar = '\0';
            snprintf(tmp, sizeof(tmp), "%s", out);
            return vfs_parent(tmp, out, outsz);
        }
        char *sl = strrchr(rest, '/');
        if (sl && sl[1]) {
            *sl = '\0';
            return true;
        }
        if (sl) { /* trailing slash */
            *sl = '\0';
            sl = strrchr(rest, '/');
            if (sl) {
                *sl = '\0';
                return true;
            }
        }
        bar[1] = '/';
        bar[2] = '\0';
        return true;
    }
    char *slash = strrchr(out, '/');
    if (!slash) return false;
    if (slash == strchr(out, '/')) /* "hdd0:/name" -> "hdd0:/" */
        slash[1] = '\0';
    else
        *slash = '\0';
    return true;
}

const char *vfs_basename(const char *path)
{
    const char *s = strrchr(path, '/');
    return (s && s[1]) ? s + 1 : path;
}

bool vfs_join(char *out, size_t outsz, const char *dir, const char *name)
{
    size_t dl = strlen(dir);
    int n = snprintf(out, outsz, "%s%s%s", dir, (dl && dir[dl - 1] == '/') ? "" : "/", name);
    return n > 0 && (size_t)n < outsz;
}

bool vfs_is_within(const char *path, const char *dir)
{
    size_t dl = strlen(dir);
    while (dl > 1 && dir[dl - 1] == '/' && dir[dl - 2] != ':')
        dl--;
    if (strncasecmp(path, dir, dl) != 0) return false;
    return path[dl] == '\0' || path[dl] == '/' || dir[dl - 1] == '/';
}

/* ---------------------------------------------------------------- mounting */

static bool dir_exists(const char *real)
{
    DIR *d = opendir(real);
    if (!d) return false;
    closedir(d);
    return true;
}

/* A USB drive's slot here, and the number of its /dev_usbNNN (which its raw device has too). */
static int usb_num[USB_SLOTS];
static stor raw[RAW_SLOTS]; /* the USB drives, then the disc drive */

static bool raw_open(int s)
{
    if (s < 0 || s >= RAW_SLOTS) return false;
    if (s < USB_SLOTS && usb_num[s] < 0) return false;
    return stor_open(&raw[s], s == RAW_DISC ? STOR_BDVD : STOR_USB(usb_num[s]));
}

static void raw_close_all(void)
{
    for (int s = 0; s < RAW_SLOTS; s++)
        stor_close(&raw[s]);
}

u64 vfs_usb_raw_size(int slot)
{
    return raw_open(slot) ? raw[slot].count * raw[slot].sector : 0;
}

bool vfs_usb_raw_read(int slot, u64 off, void *buf, u32 len)
{
    static u8 *part;
    if (!raw_open(slot)) return false;
    stor *r = &raw[slot];
    u8 *out = buf;
    if (!part && !(part = memalign(128, 4096))) return false;
    while (len) {
        u64 lba = off / r->sector;
        u32 in = off % r->sector, k;
        if (!in && len >= r->sector) { /* whole sectors go straight to the caller */
            k = len / r->sector * r->sector;
            if (!stor_read(r, lba, k / r->sector, out)) return false;
        } else {
            k = r->sector - in < len ? r->sector - in : len;
            if (!stor_read(r, lba, 1, part)) return false;
            memcpy(out, part + in, k);
        }
        out += k, off += k, len -= k;
    }
    return true;
}

static bool mount_at(int dev, const char *real)
{
    vfs_dev *d = &g_devs[dev];
    d->mounted = dir_exists(real);
    snprintf(d->real, sizeof(d->real), "%s", d->mounted ? real : "");
    return d->mounted;
}

static void detach_all(void)
{
    arcfs_unpin_all();
    raw_close_all();
    for (int i = 0; i < DEV_COUNT; i++) {
        vfs_dev *d = &g_devs[i];
        d->mounted = d->space_known = d->fat = d->exfat = d->readonly = false;
        d->real[0] = d->note[0] = '\0';
    }
}

/* The system mounts FAT32 drives (webMAN MOD's and the like may add exFAT and NTFS ones). A drive it left alone is
 * read raw, read-only, where the firmware allows that and one of the archive readers knows its file system. */
static void mount_usb(void)
{
    int n = 0;
    char real[24];
    for (int s = 0; s < USB_SLOTS; s++)
        usb_num[s] = -1;
    for (int k = 0; k < 128 && n < USB_SLOTS; k++) {
        snprintf(real, sizeof(real), "/dev_usb%03d", k);
        if (!mount_at(DEV_USB0 + n, real)) continue;
        vfs_dev *d = &g_devs[DEV_USB0 + n];
        d->fat = true;
        snprintf(d->note, sizeof(d->note), "%s", real + 1);
        usb_num[n++] = k;
    }
    for (int k = 0; k < USB_SLOTS && n < USB_SLOTS; k++) {
        bool seen = false;
        for (int s = 0; s < n; s++)
            seen |= usb_num[s] == k;
        if (seen) continue;
        vfs_dev *d = &g_devs[DEV_USB0 + n];
        usb_num[n] = k;
        if (raw_open(n)) {
            d->mounted = d->readonly = arcfs_mount_raw(DEV_USB0 + n, n);
            if (d->mounted)
                snprintf(d->note, sizeof(d->note), "%s  read-only", arcfs_pin_kind(DEV_USB0 + n));
            else
                snprintf(d->note, sizeof(d->note), "not FAT32: the PS3 can't read it");
            n++;
        } else {
            usb_num[n] = -1;
        }
    }
}

static void mount_disc(void)
{
    static const char *const at[] = {"/dev_bdvd", "/dev_ps2disc", "/dev_ps2disc1"};
    vfs_dev *d = &g_devs[DEV_DISC];
    for (int i = 0; i < 3; i++)
        if (mount_at(DEV_DISC, at[i])) break;
    if (!d->mounted && raw_open(RAW_DISC)) d->mounted = arcfs_mount_raw(DEV_DISC, RAW_DISC);
    d->readonly = true;
    if (!d->mounted) snprintf(d->note, sizeof(d->note), "no disc");
}

static void mount_system(void)
{
    vfs_dev *d = &g_devs[DEV_FLASH];
    if (!mount_at(DEV_FLASH, "/dev_flash")) snprintf(d->note, sizeof(d->note), "not accessible");
    else snprintf(d->note, sizeof(d->note), "read-only");
    d->readonly = true;
    mount_at(DEV_FLASH2, "/dev_flash2");
    mount_at(DEV_FLASH3, "/dev_flash3");
    mount_at(DEV_BLIND, "/dev_blind");
}

/* The writable view of the system flash is there only while someone asked for it. */
bool vfs_blind_mount(bool on)
{
    if (on)
        stor_mount("CELL_FS_IOS:BUILTIN_FLSH1", "CELL_FS_FAT", "/dev_blind", false);
    else
        stor_unmount("/dev_blind");
    bool there = mount_at(DEV_BLIND, "/dev_blind");
    g_devs[DEV_BLIND].space_known = false;
    return there == on;
}

static bool space_stale[DEV_COUNT];

void vfs_space_changed(int dev)
{
    if (dev >= 0 && dev < DEV_COUNT) space_stale[dev] = true;
}

void vfs_refresh_space(int dev)
{
    if (dev >= 0 && dev < DEV_COUNT && g_devs[dev].space_known && space_stale[dev]) vfs_update_space(dev);
}

void vfs_update_space(int dev)
{
    if (dev < 0 || dev >= DEV_COUNT) return;
    vfs_dev *d = &g_devs[dev];
    if (d->mounted && d->space_known && !space_stale[dev]) return;
    space_stale[dev] = false;
    d->space_known = d->mounted && d->real[0] && dev != DEV_DISC && stor_space(d->real, &d->total, &d->free);
}

static void mount_all(void)
{
    detach_all();
    mount_at(DEV_HDD0, "/dev_hdd0");
    mount_at(DEV_HDD1, "/dev_hdd1");
    mount_usb();
    mount_at(DEV_SDC, "/dev_sd");
    mount_at(DEV_MS, "/dev_ms");
    mount_at(DEV_CF, "/dev_cf");
    g_devs[DEV_SDC].fat = g_devs[DEV_MS].fat = g_devs[DEV_CF].fat = true;
    mount_disc();
    mount_system();
}

void vfs_init(void)
{
    mount_all();
}

void vfs_remount(void)
{
    arcfs_flush();
    mount_all();
}

void vfs_shutdown(void)
{
    arcfs_flush();
    if (g_devs[DEV_BLIND].mounted) vfs_blind_mount(false);
    detach_all();
}

/* ---------------------------------------------------------------- listing */

static int entry_cmp(const void *a, const void *b)
{
    const vfs_entry *x = a, *y = b;
    if (x->is_dir != y->is_dir) return x->is_dir ? -1 : 1;
    return strcasecmp(x->name, y->name);
}

bool vfs_list(const char *path, vfs_entry **out, int *count)
{
    *out = NULL;
    *count = 0;
    int dev = vfs_dev_of(path);
    if (dev < 0 || !g_devs[dev].mounted) return false;

    if (arcfs_is_path(path)) {
        if (!arcfs_list(path, out, count)) return false;
        if (*count > 1) qsort(*out, *count, sizeof(vfs_entry), entry_cmp);
        return true;
    }

    char real[VFS_PATH_MAX];
    if (!to_real(path, real, sizeof(real))) return false;
    DIR *dir = opendir(real);
    if (!dir) return false;

    int cap = 0, n = 0;
    vfs_entry *list = NULL;
    struct dirent *de;
    while ((de = readdir(dir)) != NULL) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        if (n == cap) {
            cap = cap ? cap * 2 : 64;
            vfs_entry *nl = realloc(list, cap * sizeof(vfs_entry));
            if (!nl) {
                free(list);
                closedir(dir);
                return false;
            }
            list = nl;
        }
        vfs_entry *e = &list[n];
        memset(e, 0, sizeof(*e));
        snprintf(e->name, sizeof(e->name), "%s", de->d_name);
        char child[VFS_PATH_MAX];
        struct stat st;
        if (vfs_join(child, sizeof(child), real, de->d_name) && stat(child, &st) == 0) {
            e->is_dir = S_ISDIR(st.st_mode);
            e->size = e->is_dir ? 0 : (u64)st.st_size;
            e->mtime = st.st_mtime;
        }
        n++;
    }
    closedir(dir);

    if (n > 1) qsort(list, n, sizeof(vfs_entry), entry_cmp);
    *out = list;
    *count = n;
    return true;
}

/* Files the operating systems drop on FAT volumes: not worth showing. */
bool vfs_is_hidden_name(const char *name)
{
    static const char *const junk[] = {
        "thumbs.db", "desktop.ini",     ".ds_store",  "system volume information", "$recycle.bin",
        ".trashes",  ".spotlight-v100", ".fseventsd", ".temporaryitems",           ".apdisk",
        "__macosx",  "ehthumbs.db",     "found.000",
    };
    if (name[0] == '.') /* dotfiles: .DS_Store, ._*, .Trashes, ... */
        return true;
    for (size_t i = 0; i < sizeof(junk) / sizeof(junk[0]); i++)
        if (!strcasecmp(name, junk[i])) return true;
    return false;
}

bool vfs_list_visible(const char *path, vfs_entry **out, int *count)
{
    if (!vfs_list(path, out, count)) return false;
    if (arcfs_is_path(path)) return true;
    int k = 0;
    for (int i = 0; i < *count; i++)
        if (!vfs_is_hidden_name((*out)[i].name)) (*out)[k++] = (*out)[i];
    *count = k;
    return true;
}

bool vfs_stat(const char *path, bool *is_dir, u64 *size)
{
    int dev = vfs_dev_of(path);
    if (dev < 0 || !g_devs[dev].mounted) return false;
    if (vfs_is_root(path)) {
        if (is_dir) *is_dir = true;
        if (size) *size = 0;
        return true;
    }
    if (arcfs_is_path(path)) return arcfs_stat(path, is_dir, size);
    char real[VFS_PATH_MAX];
    if (!to_real(path, real, sizeof(real))) return false;
    struct stat st;
    if (stat(real, &st) != 0) return false;
    if (is_dir) *is_dir = S_ISDIR(st.st_mode);
    if (size) *size = S_ISDIR(st.st_mode) ? 0 : (u64)st.st_size;
    return true;
}

bool vfs_exists(const char *path)
{
    return vfs_stat(path, NULL, NULL);
}

/* ---------------------------------------------------------------- modify */

/* Callers ask for the Konami code first; this keeps a locked drive unwritable even if one forgets. */
static bool unlocked_for_write(const char *path)
{
    int dev = vfs_dev_of(path);
    if (dev >= 0 && g_devs[dev].readonly) {
        g_write_err = "Read-only drive";
        return false;
    }
    if (risk_dev_writable(dev)) return true;
    g_write_err = "Protected drive is locked (Konami code not entered)";
    return false;
}

bool vfs_mkdir(const char *path)
{
    g_write_err = NULL;
    int dev = vfs_dev_of(path);
    char real[VFS_PATH_MAX];
    if (dev < 0 || arcfs_is_path(path) || !unlocked_for_write(path) || !to_real(path, real, sizeof(real))) return false;
    arcfs_flush();
    vfs_space_changed(dev);
    if (mkdir(real, 0777) != 0) return false;
    sysLv2FsChmod(real, S_IFDIR | 0777);
    return true;
}

bool vfs_remove(const char *path, bool is_dir)
{
    g_write_err = NULL;
    char real[VFS_PATH_MAX];
    if (arcfs_is_path(path) || !unlocked_for_write(path) || !to_real(path, real, sizeof(real))) return false;
    arcfs_flush();
    vfs_space_changed(vfs_dev_of(path));
    if (is_dir ? rmdir(real) == 0 : unlink(real) == 0) return true;
    /* a file another program made may not be ours to delete until its mode says so */
    if (sysLv2FsChmod(real, S_IFMT | 0777) != 0) return false;
    return is_dir ? rmdir(real) == 0 : unlink(real) == 0;
}

bool vfs_rename(const char *from, const char *to)
{
    g_write_err = NULL;
    int a = vfs_dev_of(from), b = vfs_dev_of(to);
    if (a < 0 || a != b || arcfs_is_path(from) || arcfs_is_path(to) || !unlocked_for_write(from)) return false;
    char rf[VFS_PATH_MAX], rt[VFS_PATH_MAX];
    if (!to_real(from, rf, sizeof(rf)) || !to_real(to, rt, sizeof(rt))) return false;
    arcfs_flush();
    vfs_space_changed(a);
    return rename(rf, rt) == 0;
}

/* ---------------------------------------------------------------- files */

bool vfs_open_read(vfs_file *f, const char *path)
{
    memset(f, 0, sizeof(*f));
    f->dev = vfs_dev_of(path);
    if (f->dev < 0) return false;
    if (arcfs_is_path(path)) return arcfs_open(f, path);
    char real[VFS_PATH_MAX];
    if (!to_real(path, real, sizeof(real))) return false;
    f->fp = fopen(real, "rb");
    if (!f->fp) return false;
    /* off_t is 64 bits: images over 2 GiB read to their end */
    if (fseeko(f->fp, 0, SEEK_END) != 0) {
        fclose(f->fp);
        f->fp = NULL;
        return false;
    }
    off_t sz = ftello(f->fp);
    if (sz < 0) {
        fclose(f->fp);
        f->fp = NULL;
        return false;
    }
    f->size = (u64)sz;
    fseeko(f->fp, 0, SEEK_SET);
    return true;
}

bool vfs_open_write(vfs_file *f, const char *path)
{
    memset(f, 0, sizeof(*f));
    f->dev = vfs_dev_of(path);
    g_write_err = NULL;
    if (arcfs_is_path(path) || f->dev < 0 || !unlocked_for_write(path)) return false;
    char real[VFS_PATH_MAX];
    if (!to_real(path, real, sizeof(real))) return false;
    arcfs_flush();
    vfs_space_changed(f->dev);
    f->fp = fopen(real, "wb");
    /* the XMB and games run as other users: let them read (and replace) what is made here */
    if (f->fp) sysLv2FsChmod(real, S_IFREG | 0666);
    return f->fp != NULL;
}

/* stdio would split every copy chunk into requests of its own buffer's size. */
void vfs_unbuffered(vfs_file *f)
{
    if (f->fp) setvbuf(f->fp, NULL, _IONBF, 0);
}

s32 vfs_read(vfs_file *f, void *buf, u32 len)
{
    ui_busy_tick();
    if (f->arc) return arcfs_read(f, buf, len);
    size_t n = fread(buf, 1, len, f->fp);
    /* the error flag is cleared, as stdio would otherwise fail every later read too, even after a
     * seek: a looping stream would go silent after one bad read near the end of the file */
    if (ferror(f->fp)) {
        clearerr(f->fp);
        return -1;
    }
    return (s32)n;
}

s32 vfs_write(vfs_file *f, const void *buf, u32 len)
{
    if (f->arc) return -1;
    size_t n = fwrite(buf, 1, len, f->fp);
    return (n == len) ? (s32)n : -1;
}

bool vfs_seek(vfs_file *f, u64 off)
{
    if (f->arc) return arcfs_seek(f, off);
    clearerr(f->fp);
    return fseeko(f->fp, (off_t)off, SEEK_SET) == 0;
}

bool vfs_close_checked(vfs_file *f)
{
    if (f->arc) {
        arcfs_close(f);
        return true;
    }
    bool ok = true;
    if (f->fp) {
        if (fflush(f->fp) != 0) ok = false;
        if (fclose(f->fp) != 0) ok = false;
    }
    f->fp = NULL;
    return ok;
}

void vfs_close(vfs_file *f)
{
    vfs_close_checked(f);
}
