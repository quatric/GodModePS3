#ifndef LAUNCH_H
#define LAUNCH_H
#include <stdbool.h>
enum { LAUNCH_BACK, LAUNCH_CLOSE, LAUNCH_PICKED };
/* HOME > Launch: the games and programs in /dev_hdd0/game. LAUNCH_PICKED: leave the app with EXIT_LAUNCH, and main
 * calls launch_now. */
int launch_menu(void);
/* A program (EBOOT.BIN, .self) on a real drive ("hdd0:/..."). False when it can't be started. */
bool launch_program(const char *path);
/* Once everything is let go. Returns only when nothing was picked. */
void launch_now(void);
#endif
