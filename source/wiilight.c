/* The power light, through the system manager's syscall 386 (light: 1 green, 2 red; mode: 0 off, 1 on, 2 blink fast,
 * 3 blink slowly), as webMAN MOD uses it. A console that refuses the call just keeps its light as it is. */
#include <stdio.h>
#include <unistd.h>
#include <gccore.h>
#include <sys/thread.h>

#include "fsutil.h"
#include "ps3/lv2.h"
#include "sfx.h"
#include "vfs.h"
#include "wiilight.h"

#define SC_LED     386
#define GREEN      1
#define ON         1
#define BLINK_FAST 2
#define BLINK_SLOW 3
#define SETTING    GMW_REAL "/light_off"

static bool enabled = true;
static volatile int mode = ON;
static volatile u32 change; /* counts changes: a blink that ends leaves a newer one alone */

static void set(int m)
{
    if (m == mode) return;
    mode = m;
    change++;
    sc2(SC_LED, GREEN, (u64)m);
}

static void blink_end(void *arg)
{
    u32 mine = (u32)(uintptr_t)arg;
    usleep(1500 * 1000);
    if (change == mine) set(ON);
    sysThreadExit(0);
}

void wiilight_load_setting(void)
{
    enabled = access(SETTING, F_OK) != 0;
}

bool wiilight_enabled(void)
{
    return enabled;
}

void wiilight_set_enabled(bool on)
{
    if (!on) set(ON);
    enabled = on;
    if (on) {
        unlink(SETTING);
        return;
    }
    gmw_mkdir(GMW_REAL);
    FILE *f = fopen(SETTING, "wb");
    if (f) fclose(f);
}

void wiilight_off(void)
{
    set(ON);
}

void wiilight_breathe(bool on)
{
    if (enabled) set(on ? BLINK_SLOW : ON);
}

void wiilight_pattern(int id)
{
    if (!enabled) return;
    set(BLINK_FAST);
    if (id != WL_BLINK3) return;
    sys_ppu_thread_t t;
    if (sysThreadCreate(&t, blink_end, (void *)(uintptr_t)change, 1500, 16 * 1024, 0, "light") != 0) set(ON);
}
