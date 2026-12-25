#ifndef _NTFS_DEVICE_IO_H
#define _NTFS_DEVICE_IO_H
/* The device is always one of extntfs.c's; there is no default to open by name. */
struct ntfs_device_operations;
#define ntfs_device_default_io_ops (*(struct ntfs_device_operations *)0)
#endif
