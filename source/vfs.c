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
#include "extdrv.h"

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
    sysFSStat st;
    if (sysLv2FsStat(real, &st) == 0) return true;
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
    for (int s = 0; s < USB_SLOTS; s++)
        extdrv_unmount(s);
    raw_close_all();
    for (int i = 0; i < DEV_COUNT; i++) {
        vfs_dev *d = &g_devs[i];
        d->mounted = d->space_known = d->fat = d->exfat = d->ntfs = d->readonly = false;
        d->real[0] = d->note[0] = '\0';
    }
}

/* Bit k: the system has /dev_usbNNN number k; bit 8 + k: it sees that drive, mounted or not. */
static u32 usb_seen;

static u32 usb_look(void)
{
    u32 m = 0, sect;
    u64 count;
    char real[24];
    for (int k = 0; k < USB_SLOTS; k++) {
        snprintf(real, sizeof(real), "/dev_usb%03d", k);
        if (dir_exists(real)) m |= 1u << k;
        if (stor_probe(STOR_USB(k), &sect, &count) == 0 && count) m |= 0x100u << k;
    }
    return m;
}

/* A slot for drive number k: the one it had, so the paths someone copied keep meaning the same drive. */
static int usb_slot(int k, const int *before)
{
    for (int s = 0; s < USB_SLOTS; s++)
        if (before[s] == k) return s;
    for (int s = 0; s < USB_SLOTS; s++)
        if (usb_num[s] < 0 && before[s] < 0) return s;
    for (int s = 0; s < USB_SLOTS; s++)
        if (usb_num[s] < 0) return s;
    return -1;
}

/* The system mounts FAT32 drives. One it left alone is used through its raw sectors, where the firmware allows that:
 * exFAT and FAT32 on GPT to read and write, NTFS to read (extdrv.c), and what the archive readers know (ext, HFS+,
 * APFS, XFS, ZFS, WBFS) to read. */
static void mount_usb(void)
{
    static bool ran;
    int before[USB_SLOTS];
    char real[24];
    usb_seen = usb_look();
    for (int s = 0; s < USB_SLOTS; s++) {
        int k = ran ? usb_num[s] : -1;
        before[s] = k >= USB_SLOTS || (k >= 0 && (usb_seen & (0x101u << k))) ? k : -1;
        usb_num[s] = -1;
    }
    ran = true;
    /* A drive that has just been plugged in is there for a moment before the system mounts it. Going to its sectors
     * then would leave two of us writing to it, so a new one gets some seconds to be mounted. */
    for (int wait = 0; wait < 50; wait++) {
        u32 fresh = usb_seen >> 8 & ~usb_seen & 0xFF;
        for (int s = 0; s < USB_SLOTS; s++)
            if (before[s] >= 0 && before[s] < USB_SLOTS) fresh &= ~(1u << before[s]);
        if (!fresh) break;
        usleep(100000);
        usb_seen = usb_look();
    }
    for (int k = 0; k < 128; k++) {
        if (k < USB_SLOTS && !(usb_seen & (1u << k))) continue;
        snprintf(real, sizeof(real), "/dev_usb%03d", k);
        if (k >= USB_SLOTS && !dir_exists(real)) continue;
        int s = usb_slot(k, before);
        if (s < 0) break;
        usb_num[s] = k;
        vfs_dev *d = &g_devs[DEV_USB0 + s];
        d->mounted = d->fat = true;
        snprintf(d->real, sizeof(d->real), "%s", real);
        snprintf(d->note, sizeof(d->note), "%s", real + 1);
    }
    for (int k = 0; k < USB_SLOTS; k++) {
        if ((usb_seen & (0x101u << k)) != (0x100u << k)) continue;
        int s = usb_slot(k, before);
        if (s < 0) break;
        vfs_dev *d = &g_devs[DEV_USB0 + s];
        usb_num[s] = k;
        if (!raw_open(s)) {
            snprintf(d->note, sizeof(d->note), "plugged in, but not FAT32 (needs CFW)");
            continue;
        }
        bool rw = false;
        const char *kind = extdrv_mount(s, &raw[s], &rw);
        if (kind) {
            d->mounted = true;
            d->readonly = !rw;
            d->fat = !strcmp(kind, "FAT32");
            d->exfat = !strcmp(kind, "exFAT");
            d->ntfs = !strcmp(kind, "NTFS");
            snprintf(d->real, sizeof(d->real), EXTDRV_REAL, s);
            snprintf(d->note, sizeof(d->note), "%s%s", kind, rw ? "" : "  read-only");
            continue;
        }
        d->mounted = d->readonly = arcfs_mount_raw(DEV_USB0 + s, s);
        if (d->mounted)
            snprintf(d->note, sizeof(d->note), "%s  read-only", arcfs_pin_kind(DEV_USB0 + s));
        else
            snprintf(d->note, sizeof(d->note), "not FAT32: the PS3 can't read it");
    }
}

bool vfs_system_sees(const char *path)
{
    char real[VFS_PATH_MAX];
    return vfs_os_path(path, real, sizeof(real)) && !extdrv_is_path(real);
}

u64 vfs_usb_format_size(int dev)
{
    int s = dev - DEV_USB0;
    if (s < 0 || s >= USB_SLOTS || usb_num[s] < 0) return 0;
    /* a drive the system has mounted would go on being written with what it remembers of the old contents */
    if (g_devs[dev].real[0] && !extdrv_is_path(g_devs[dev].real)) return 0;
    return vfs_usb_raw_size(s);
}

bool vfs_usb_format(int dev, const char *label, void (*progress)(u64 written, void *), void *ctx)
{
    int s = dev - DEV_USB0;
    if (!vfs_usb_format_size(dev)) return false;
    arcfs_flush();
    arcfs_unpin_all();
    extdrv_unmount(s);
    bool ok = extdrv_format(&raw[s], label, progress, ctx);
    vfs_remount();
    return ok;
}

bool vfs_usb_changed(void)
{
    return usb_look() != usb_seen;
}

bool vfs_usb_any(void)
{
    for (int s = 0; s < USB_SLOTS; s++)
        if (usb_num[s] >= 0) return true;
    return false;
}

/* The start of a drive, in words. */
static const char *boot_kind(const u8 *b)
{
    if (!memcmp(b + 3, "EXFAT   ", 8)) return "exFAT";
    if (!memcmp(b + 3, "NTFS    ", 8)) return "NTFS";
    if (!memcmp(b + 0x52, "FAT32", 5)) return "FAT32";
    if (!memcmp(b + 0x36, "FAT1", 4)) return "FAT16";
    return NULL;
}

void vfs_usb_report(char *out, size_t n)
{
    size_t l = 0;
    int absent = 0;
    out[0] = '\0';
    for (int k = 0; k < USB_SLOTS && l + 200 < n; k++) {
        char real[24], what[80] = "";
        u32 sect;
        u64 count;
        sysFSStat st;
        snprintf(real, sizeof(real), "/dev_usb%03d", k);
        s32 fs = sysLv2FsStat(real, &st), dev = stor_probe(STOR_USB(k), &sect, &count);
        if (fs != 0 && dev != 0) {
            if (!absent++)
                snprintf(out + l, n - l, "Ports without a drive answer %08x / %08x.\n", (unsigned)fs, (unsigned)dev);
            l = strlen(out);
            continue;
        }
        int s = 0;
        while (s < USB_SLOTS && usb_num[s] != k)
            s++;
        u8 *b = memalign(128, 4096);
        if (b && s < USB_SLOTS && raw_open(s) && vfs_usb_raw_read(s, 0, b, 4096)) {
            const char *kind = boot_kind(b);
            if (!kind && b[510] == 0x55 && b[511] == 0xAA) {
                u8 type = b[446 + 4];
                u32 lba = b[454] | b[455] << 8 | b[456] << 16 | (u32)b[457] << 24;
                const char *part = NULL;
                if (type != 0xEE && lba && vfs_usb_raw_read(s, (u64)lba * raw[s].sector, b, 4096)) part = boot_kind(b);
                snprintf(what, sizeof(what), type == 0xEE ? ", GPT" : ", MBR type %02x %s", type, part ? part : "");
            } else {
                snprintf(what, sizeof(what), ", %s", kind ? kind : "no partition table");
            }
        } else if (dev == 0) {
            snprintf(what, sizeof(what), ", sectors can't be read here");
        }
        free(b);
        snprintf(out + l, n - l, "%s: %s", real, fs == 0 ? "mounted by the system" : "not mounted by the system");
        l = strlen(out);
        if (fs != 0) snprintf(out + l, n - l, " (%08x)", (unsigned)fs), l = strlen(out);
        if (dev == 0)
            snprintf(out + l, n - l, ", %llu MB, %u-byte sectors%s\n", (unsigned long long)(count * sect / 1000000),
                     (unsigned)sect, what);
        else
            snprintf(out + l, n - l, ", raw access refused (%08x)\n", (unsigned)dev);
        l = strlen(out);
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
    if (!mount_at(DEV_FLASH, "/dev_flash"))
        snprintf(d->note, sizeof(d->note), "not accessible");
    else
        snprintf(d->note, sizeof(d->note), "read-only");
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
    if (extdrv_is_path(d->real))
        d->space_known = d->mounted && extdrv_space(dev - DEV_USB0, &d->total, &d->free);
    else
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
    if (mkdir(real, 0777) != 0) {
        static char why[96];
        snprintf(why, sizeof(why), "Cannot create folder: %s (error %d)", strerror(errno), errno);
        g_write_err = why;
        return false;
    }
    if (!extdrv_is_path(real)) sysLv2FsChmod(real, S_IFDIR | 0777);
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
    if (extdrv_is_path(real) || sysLv2FsChmod(real, S_IFMT | 0777) != 0) return false;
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
    if (f->fp && !extdrv_is_path(real)) sysLv2FsChmod(real, S_IFREG | 0666);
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
