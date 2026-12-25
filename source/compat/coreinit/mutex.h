#ifndef GMP_COMPAT_MUTEX_H
#define GMP_COMPAT_MUTEX_H
#include "../../ps3/system.h"
typedef sys_lock OSMutex;
#define OSInitMutex(m)   sys_lock_init(m)
#define OSLockMutex(m)   sys_lock_take(m)
#define OSUnlockMutex(m) sys_lock_give(m)
#endif
