/* only for building archive.c on a Mac */
#include <stdlib.h>
static inline void *memalign(size_t a, size_t n)
{
    void *p;
    return posix_memalign(&p, a, n) ? NULL : p;
}
