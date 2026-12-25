#ifndef GMP_COMPAT_TIME_H
#define GMP_COMPAT_TIME_H

/* Cafe OS's clock calls, as the code shared with GodModeU uses them, on the PPU's time base. */
#include <stdint.h>

typedef int64_t OSTime;
typedef int32_t OSTick;

#define PS3_TIMEBASE 79800000ULL /* the same on every PS3 */

static inline uint64_t ps3_ticks(void)
{
    uint64_t t;
    do { /* the Cell's time base reads as 0 now and then around a carry */
        __asm__ volatile("mftb %0" : "=r"(t));
    } while ((t & 0xFFFFFFFFu) == 0);
    return t;
}
#define OSGetSystemTime()        ((OSTime)ps3_ticks())
#define OSGetTime()              ((OSTime)ps3_ticks())
#define OSGetSystemTick()        ((OSTick)ps3_ticks())
#define OSTicksToSeconds(t)      ((uint64_t)(t) / PS3_TIMEBASE)
#define OSTicksToMilliseconds(t) ((uint64_t)(t) * 5 / 399000)
#define OSTicksToMicroseconds(t) ((uint64_t)(t) * 5 / 399)
#define OSTicksToNanoseconds(t)  ((uint64_t)(t) * 5000 / 399)
#define OSSecondsToTicks(s)      ((uint64_t)(s) * PS3_TIMEBASE)
#define OSMillisecondsToTicks(m) ((uint64_t)(m) * 79800)
#define OSMicrosecondsToTicks(u) ((uint64_t)(u) * 399 / 5)

#endif
