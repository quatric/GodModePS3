#ifndef EXTFS_NTFS_PWD_H
#define EXTFS_NTFS_PWD_H
/* A console has no users: the lookups NTFS-3G makes to name them find nothing. */
#include <stddef.h>
#define passwd   extfs_passwd
#define group    extfs_group
#define getpwnam(n) ((struct extfs_passwd *)NULL)
#define getpwuid(u) ((struct extfs_passwd *)NULL)
#define getgrnam(n) ((struct extfs_group *)NULL)
#define getgrgid(g) ((struct extfs_group *)NULL)
struct extfs_passwd {
    char *pw_name;
    int pw_uid, pw_gid;
};
struct extfs_group {
    char *gr_name;
    int gr_gid;
    char **gr_mem;
};
#endif
