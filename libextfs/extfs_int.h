#ifndef EXTFS_INT_H
#define EXTFS_INT_H
#include "extfs.h"

/* extntfs.c: NTFS, read-only. Kept apart, as NTFS-3G's headers and FatFs' both name their types BYTE, DIR and so on. */
typedef struct extntfs extntfs;
typedef struct extntfs_file extntfs_file;
typedef struct extntfs_dir extntfs_dir;

extntfs *extntfs_mount(const extfs_dev *dev); /* dev must outlive it */
void extntfs_unmount(extntfs *n);
bool extntfs_space(extntfs *n, uint64_t *total, uint64_t *free_bytes);
int extntfs_stat(extntfs *n, const char *path, extfs_entry *out);
int extntfs_open(extntfs *n, const char *path, extntfs_file **out, uint64_t *size);
int64_t extntfs_read(extntfs_file *f, uint64_t pos, void *buf, uint32_t len);
void extntfs_close(extntfs_file *f);
int extntfs_opendir(extntfs *n, const char *path, extntfs_dir **out);
bool extntfs_readdir(extntfs_dir *d, extfs_entry *out);
void extntfs_closedir(extntfs_dir *d);
#endif
