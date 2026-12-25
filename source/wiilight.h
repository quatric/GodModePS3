#ifndef WIILIGHT_H
#define WIILIGHT_H

/* GodModeWii flashes the Wii's disc slot light; here it is the PS3's power light. It blinks slowly while something
 * loads, fast for an alarm or a warning, and goes back to steady green. (The names are GodModeWii's, for the shared
 * code.) */

#include <stdbool.h>

enum { WL_BUSH_WARBLER = 0, WL_DISC_OPEN = 2, WL_DISC_CLOSE = 3, WL_BLINK3 = 4 };

void wiilight_load_setting(void);
void wiilight_off(void);       /* back to steady green */
void wiilight_pattern(int id); /* WL_BLINK3 stops by itself; the others blink until wiilight_off() */
void wiilight_breathe(bool on);
bool wiilight_enabled(void);
void wiilight_set_enabled(bool on);        /* saved */
static inline void wiilight_pulse(void) {} /* a flash for every dialog is too much for a power light */

#endif
