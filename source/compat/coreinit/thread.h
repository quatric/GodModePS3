#ifndef GMP_COMPAT_THREAD_H
#define GMP_COMPAT_THREAD_H
#include <stdint.h>
#include <unistd.h>
#include "time.h"
#define OSSleepTicks(t) usleep((useconds_t)OSTicksToMicroseconds(t))
#endif
