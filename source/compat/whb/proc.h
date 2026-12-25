#ifndef GMP_COMPAT_PROC_H
#define GMP_COMPAT_PROC_H
#include <stdbool.h>
/* False once the XMB asked the program to quit (ps3/system.c). */
bool WHBProcIsRunning(void);
#endif
