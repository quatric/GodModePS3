#ifndef GMP_LV2_H
#define GMP_LV2_H
#include <ppu-lv2.h>
/* LV2 syscalls as calls that return r3; PSL1GHT's macros declare variables, so there can be one a scope. */
static inline s64 sc1(int n, u64 a)
{
    lv2syscall1(n, a);
    return (s64)p1;
}
static inline s64 sc2(int n, u64 a, u64 b)
{
    lv2syscall2(n, a, b);
    return (s64)p1;
}
static inline s64 sc3(int n, u64 a, u64 b, u64 c)
{
    lv2syscall3(n, a, b, c);
    return (s64)p1;
}
static inline s64 sc4(int n, u64 a, u64 b, u64 c, u64 d)
{
    lv2syscall4(n, a, b, c, d);
    return (s64)p1;
}
static inline s64 sc8(int n, u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 h)
{
    lv2syscall8(n, a, b, c, d, e, f, g, h);
    return (s64)p1;
}
#define SCP(x) ((u64)(uintptr_t)(x))
#endif
