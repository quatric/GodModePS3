#ifndef GMP_SYSTEM_H
#define GMP_SYSTEM_H

#include <stdbool.h>
#include <stdint.h>

/* The XMB's events (quit requests, its menu opening) and what the console is. */
void sys_start(int argc, char **argv);
void sys_stop(void);
void sys_paths_init(void); /* paths.c: the app's drive names in the C library's calls */
/* Lets the XMB's events in. The screen's thread calls it every frame. */
void sys_poll(void);
bool sys_menu_open(void); /* the XMB's in-game menu is over the picture */

/* argv[0], "/dev_hdd0/game/GMPS30000/USRDIR/EBOOT.BIN", or "" */
const char *sys_self_path(void);

/* Events of the on-screen keyboard (osk.c). */
void sys_set_osk_handler(void (*fn)(uint64_t event));

/* What the firmware lets programs do. */
typedef struct {
    uint32_t firmware; /* 0x49300 for 4.93, 0 unknown */
    char kind[8];      /* "CEX", "DEX", "DECR" or "" */
    bool lv2_peek;     /* syscall 6 reads the kernel */
    bool lv1_peek;     /* syscall 8 or 9 reads the hypervisor's memory */
    bool cobra;        /* Cobra's syscall 8 answers: disc images can be mounted */
    uint16_t cobra_version;
    bool hen;
} sys_caps;
const sys_caps *sys_get_caps(void);

/* The threads of the shared code's LWP_* calls, for the PS3 files. */
typedef struct {
    uint32_t id;
} sys_lock;
void sys_lock_init(sys_lock *l); /* recursive */
void sys_lock_take(sys_lock *l);
void sys_lock_give(sys_lock *l);

#endif
