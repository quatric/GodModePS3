#ifndef EXTFS_H
#define EXTFS_H

/* Drives the PS3's system doesn't mount, over sector callbacks: exFAT and FAT (read / write, FatFs) on MBR, GPT or
 * bare drives, and NTFS (read-only, NTFS-3G's library). Paths are UTF-8, from the drive's top: "/folder/file".
 * Calls may come from several threads once extfs_set_lock() is given a recursive lock. */

#include <stdbool.h>
#include <stdint.h>

#define EXTFS_SLOTS 8

typedef struct {
    bool (*read)(void *ctx, uint64_t lba, uint32_t n, void *buf);
    bool (*write)(void *ctx, uint64_t lba, uint32_t n, const void *buf);
    void *ctx;
    uint32_t sector; /* bytes: 512 to 4096 */
    uint64_t count;  /* sectors */
} extfs_dev;

typedef enum { EXTFS_NONE, EXTFS_EXFAT, EXTFS_FAT, EXTFS_NTFS } extfs_kind;

typedef struct {
    char name[768];
    bool is_dir;
    uint64_t size;
    int64_t mtime; /* seconds since 1970, local time as the drive has it on FAT; 0 when not known */
} extfs_entry;

typedef struct extfs_file extfs_file;
typedef struct extfs_dir extfs_dir;

void extfs_set_lock(void (*lock)(void), void (*unlock)(void));

extfs_kind extfs_mount(int slot, const extfs_dev *dev);
void extfs_unmount(int slot);
extfs_kind extfs_mounted(int slot);
bool extfs_writable(int slot);
bool extfs_space(int slot, uint64_t *total, uint64_t *free_bytes);

/* 0, or an errno value (negative ones never) */
int extfs_stat(int slot, const char *path, extfs_entry *out);
int extfs_mkdir(int slot, const char *path);
int extfs_remove(int slot, const char *path); /* a file or an empty folder */
int extfs_rename(int slot, const char *from, const char *to);

/* flags: O_RDONLY / O_WRONLY / O_RDWR with O_CREAT, O_TRUNC, O_EXCL, O_APPEND */
int extfs_open(int slot, const char *path, int flags, extfs_file **out);
int64_t extfs_read(extfs_file *f, void *buf, uint32_t n); /* -1: failed */
int64_t extfs_write(extfs_file *f, const void *buf, uint32_t n);
bool extfs_seek(extfs_file *f, uint64_t pos);
uint64_t extfs_tell(const extfs_file *f);
uint64_t extfs_size(const extfs_file *f);
int extfs_truncate(extfs_file *f, uint64_t size);
int extfs_close(extfs_file *f);

int extfs_opendir(int slot, const char *path, extfs_dir **out);
bool extfs_readdir(extfs_dir *d, extfs_entry *out); /* without "." and ".." */
void extfs_closedir(extfs_dir *d);

/* The whole drive as one FAT32 partition; everything on it is lost. No slot of it may be mounted. */
bool extfs_format_fat32(const extfs_dev *dev, const char *label);

#endif
