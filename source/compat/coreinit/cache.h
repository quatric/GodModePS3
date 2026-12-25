#ifndef GMP_COMPAT_CACHE_H
#define GMP_COMPAT_CACHE_H
/* The PPU's caches are coherent with everything GodModePS3 hands buffers to. */
#define DCFlushRange(p, n)      ((void)(p), (void)(n))
#define DCStoreRange(p, n)      ((void)(p), (void)(n))
#define DCInvalidateRange(p, n) ((void)(p), (void)(n))
#endif
