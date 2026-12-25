#ifndef VFS_H
#define VFS_H

#include <stdio.h>
#include <stdbool.h>
#include <gccore.h>
#include <sys/stat.h>

/* One flat namespace for every storage device the PS3 mounts (GodModeWii's interface, so the code shared with it works
 * unchanged):
 *   hdd0:/path         the hard disk, /dev_hdd0        (read / write)
 *   usb1:/..usb8:/     USB drives, /dev_usb000 and up  (read / write; FAT32, or what the firmware's plugins mount).
 *                      One the system can't mount is read raw, read-only, where the firmware allows it
 *   sd:/ ms:/ cf:/     the card slots of the first models
 *   disc:/path         the disc in the drive           (read-only)
 *   hdd1:/path         the game cache, when mounted
 *   flash:/path        the system flash, /dev_flash    (read-only)
 *   flash2:/ flash3:/  system settings                 (protected: Konami code to change anything)
 *   blind:/path        the system flash again, writable, only while mounted from the menu (protected) */

#define USB_SLOTS 8
#define RAW_DISC  USB_SLOTS /* the disc drive's slot for the raw calls */
#define RAW_SLOTS (USB_SLOTS + 1)

enum {
    DEV_HDD0,
    DEV_USB0,
    DEV_USB1,
    DEV_USB2,
    DEV_USB3,
    DEV_USB4,
    DEV_USB5,
    DEV_USB6,
    DEV_USB7,
    DEV_SDC,
    DEV_MS,
    DEV_CF,
    DEV_DISC,
    DEV_HDD1,
    DEV_FLASH,
    DEV_FLASH2,
    DEV_FLASH3,
    DEV_BLIND,
    DEV_COUNT
};

#define VFS_PATH_MAX 512
/* where GodModePS3 keeps its settings, as the file browser names it */
#define GMW_DIR      "hdd0:/GodModePS3"
/* the same folder for fopen and mkdir */
#define GMW_REAL     "/dev_hdd0/GodModePS3"
/* mkdir for a settings folder, only when it is missing. */
static inline void gmw_mkdir(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0) mkdir(path, 0777);
}
#define VFS_NAME_MAX  256

typedef struct {
    char name[VFS_NAME_MAX];
    bool is_dir;
    u64 size;
    s64 mtime; /* seconds since 1970, 0 when not known */
} vfs_entry;

typedef struct {
    int dev;
    FILE *fp;
    s32 fd;
    u64 size;
    int vkind;
    u64 pos; /* archive reads keep their own position */
    u64 base;
    void *ctx; /* archive entry */
    bool arc;  /* a file inside an archive (read-only) */
} vfs_file;

typedef struct {
    const char *prefix; /* "hdd0:" */
    const char *root;   /* "hdd0:/" */
    const char *name;   /* "Hard Disk" */
    const char *tag;    /* "HDD0" */
    bool always_show;   /* listed on the home screen even when not mounted */
    bool mounted;
    bool space_known;
    u64 total;
    u64 free;
    char note[48];
    bool exfat; /* no 4 GiB file limit */
    bool maybe_wiiu;
    bool ntfs;
    u8 ext;
    char real[VFS_PATH_MAX]; /* "/dev_hdd0" (no trailing slash) */
    bool fat;                /* FAT32, with its 4 GiB file size limit */
    bool readonly;           /* never written */
} vfs_dev;

extern vfs_dev g_devs[DEV_COUNT];
extern const char *g_write_err; /* why the last write / close failed, if a backend says so */

void vfs_init(void);
void vfs_shutdown(void);
void vfs_remount(void);          /* look for drives again */
void vfs_update_space(int dev);  /* counts free space if unknown or changed since */
void vfs_space_changed(int dev); /* count it again next time */
void vfs_refresh_space(int dev); /* recount a drive already counted, if it changed */

int vfs_dev_of(const char *path); /* -1 if unknown */
bool vfs_is_protected(int dev);   /* the system's storage: changing anything asks for the Konami code */
bool vfs_is_virtual(int dev);     /* GodModeWii's virtual drives: none here */
bool vfs_is_card(int dev);
bool vfs_is_readonly(const char *path); /* archives, discs and the system flash */
bool vfs_is_archive(const char *path);  /* inside an archive: "hdd0:/a.wad|/x" */
/* The path as the user sees it: "hdd0:/a.wad|/x" -> "hdd0:/a.wad/x" (the '|' only marks an archive). */
void vfs_shown_path(const char *path, char *out, size_t n);
const char *vfs_dev_root(int dev);  /* "hdd0:/" */
bool vfs_is_root(const char *path); /* "hdd0:/" */
bool vfs_parent(const char *path, char *out, size_t outsz);
const char *vfs_basename(const char *path);
bool vfs_join(char *out, size_t outsz, const char *dir, const char *name);
bool vfs_is_within(const char *path, const char *dir); /* path == dir or below */
/* The system's path ("/dev_hdd0/...") of a vfs path on a real drive, for the system calls that want one. */
bool vfs_os_path(const char *path, char *out, size_t outsz);

bool vfs_list(const char *path, vfs_entry **out, int *count);         /* everything, for copy / delete */
bool vfs_list_visible(const char *path, vfs_entry **out, int *count); /* without OS junk, for display */
bool vfs_is_hidden_name(const char *name);
bool vfs_stat(const char *path, bool *is_dir, u64 *size);
bool vfs_exists(const char *path);
bool vfs_mkdir(const char *path);
bool vfs_remove(const char *path, bool is_dir); /* empty dirs only */
bool vfs_rename(const char *from, const char *to);

/* True for a file the system itself can open; false on a drive only this app can read (exFAT, NTFS) or in an archive. */
bool vfs_system_sees(const char *path);

/* Making a USB drive FAT32, on one partition. The size is 0 when it can't be done: the system has the drive mounted
 * already (so it is FAT32), or its sectors can't be written here. */
u64 vfs_usb_format_size(int dev);
bool vfs_usb_format(int dev, const char *label, void (*progress)(u64 written, void *), void *ctx);

/* USB drives come and go: true when the ones the system sees aren't those vfs_remount() found last. */
bool vfs_usb_changed(void);
bool vfs_usb_any(void);                    /* a drive is plugged in, readable or not */
void vfs_usb_report(char *out, size_t n); /* what the system says about each port, for the screen */

/* Raw bytes of a USB drive (its slot) or of the disc (RAW_DISC). A size of 0: nothing there, or not allowed. */
bool vfs_usb_raw_read(int slot, u64 off, void *buf, u32 len);
u64 vfs_usb_raw_size(int slot);

/* /dev_blind, the system flash made writable. True when it is now as asked. */
bool vfs_blind_mount(bool on);

bool vfs_open_read(vfs_file *f, const char *path);
bool vfs_open_write(vfs_file *f, const char *path); /* create / truncate */
void vfs_unbuffered(vfs_file *f);                   /* for big sequential copies */
s32 vfs_read(vfs_file *f, void *buf, u32 len);
s32 vfs_write(vfs_file *f, const void *buf, u32 len);
bool vfs_seek(vfs_file *f, u64 off);
void vfs_close(vfs_file *f);
bool vfs_close_checked(vfs_file *f);
static inline void vfs_clone_attrs(const char *from, const char *to)
{
    (void)from;
    (void)to;
}

#endif
