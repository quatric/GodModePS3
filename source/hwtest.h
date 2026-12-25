#ifndef HWTEST_H
#define HWTEST_H
void screentest_run(void); /* full-screen patterns: dead pixels, banding, tearing, noise */
void memtest_run(void);    /* writes patterns over free memory and reads them back */
#endif
