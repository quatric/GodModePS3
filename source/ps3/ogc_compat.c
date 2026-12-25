/* libogc calls used by the code shared with GodModeWii, on LV2: LWP threads and mutexes on PPU threads and kernel
 * mutexes, VIDEO_WaitVSync on the screen thread (screen.c). */
#include <stdlib.h>
#include <string.h>
#include <sys/mutex.h>
#include <sys/thread.h>

#include <gccore.h>
#include "screen.h"

#define MAX_THREADS 8

typedef struct {
    sys_ppu_thread_t t;
    void *(*entry)(void *);
    void *arg, *ret;
    bool used;
} lthread;

static lthread threads[MAX_THREADS];

static void trampoline(void *arg)
{
    lthread *t = arg;
    t->ret = t->entry(t->arg);
    sysThreadExit(0);
}

int32_t LWP_CreateThread(lwp_t *out, void *(*entry)(void *), void *arg, void *stackbase, uint32_t stack_size,
                         uint8_t prio)
{
    static char name[] = "GodModePS3";
    (void)stackbase;
    int i = 0;
    while (i < MAX_THREADS && threads[i].used)
        i++;
    if (i == MAX_THREADS) return -1;
    lthread *t = &threads[i];
    memset(t, 0, sizeof(*t));
    /* 64-bit frames, and the C library's own needs: the Wii's stack sizes are too small here */
    stack_size = stack_size * 2 < 0x10000 ? 0x10000 : (stack_size * 2 + 0xFFF) & ~0xFFFu;
    t->entry = entry;
    t->arg = arg;
    t->used = true;
    /* libogc: 0 (lowest) .. 127 (highest); LV2: 0 (highest) .. 3071, with the main thread at 1001 */
    if (sysThreadCreate(&t->t, trampoline, t, 1500 - prio * 8, stack_size, THREAD_JOINABLE, name) != 0) {
        t->used = false;
        return -1;
    }
    if (out) *out = (lwp_t)(i + 1);
    return 0;
}

int32_t LWP_JoinThread(lwp_t th, void **value)
{
    if (th < 1 || th > MAX_THREADS || !threads[th - 1].used) return -1;
    lthread *t = &threads[th - 1];
    u64 r;
    sysThreadJoin(t->t, &r);
    if (value) *value = t->ret;
    t->used = false;
    return 0;
}

int32_t LWP_MutexInit(mutex_t *m, bool recursive)
{
    (void)recursive; /* always recursive, as on the Wii U */
    sys_mutex_attr_t a;
    sysMutexAttrInitialize(a);
    a.attr_recursive = SYS_MUTEX_ATTR_RECURSIVE;
    sys_mutex_t x = 0;
    if (sysMutexCreate(&x, &a) != 0) return -1;
    *m = x;
    return 0;
}
int32_t LWP_MutexLock(mutex_t m)
{
    if (m) sysMutexLock(m, 0);
    return 0;
}
int32_t LWP_MutexUnlock(mutex_t m)
{
    if (m) sysMutexUnlock(m);
    return 0;
}
int32_t LWP_MutexDestroy(mutex_t m)
{
    if (m) sysMutexDestroy(m);
    return 0;
}
void LWP_YieldThread(void)
{
    sysThreadYield();
}

void VIDEO_WaitVSync(void)
{
    screen_vsync();
}
