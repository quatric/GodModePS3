#ifndef GMP_SELFTEST_H
#define GMP_SELFTEST_H
/* Test builds only (make SELFTEST=1): presses the buttons a script on the hard disk names, saves screenshots, and
 * reports on the debug console. Nothing in a normal build. */
#ifdef SELFTEST
void selftest_begin(void);
#else
static inline void selftest_begin(void)
{
}
#endif
#endif
