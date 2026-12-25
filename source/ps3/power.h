#ifndef GMP_POWER_H
#define GMP_POWER_H
#include <stdbool.h>
/* These don't return when the firmware allows them. */
void power_off(void);
void power_restart(bool hard); /* hard: through the system controller, as from standby */
void power_beep(int times);
bool power_temps(int *cpu, int *rsx); /* degrees Celsius */
#endif
