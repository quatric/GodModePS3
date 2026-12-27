/*
 * GodModePS3 - a GodMode9-style file manager for the PlayStation 3.
 * See README.md for credits and the brick-risk warning.
 */
#include <stdio.h>
#include <stdlib.h>
#include <coreinit/time.h>
#include <sysmodule/sysmodule.h>

#include "app.h"
#include "pointer.h"
#include "ui.h"
#include "input.h"
#include "vfs.h"
#include "risk.h"
#include "irremote.h"
#include "ftp.h"
#include "sfx.h"
#include "wiilight.h"
#include "colors.h"
#include "alarm.h"
#include "update.h"
#include "launch.h"
#include "asndlib.h"
#include "power.h"
#include "screen.h"
#include "selftest.h"
#include "system.h"

int main(int argc, char **argv)
{
    sys_start(argc, argv);
    input_init();
    ui_init();
    ptr_begin();
    ui_splash("Starting...");

    ui_splash("Looking for drives...");
    uint64_t began = OSTicksToMilliseconds(OSGetSystemTime());
    vfs_init();
    selftest_begin();
    bool toggled = risk_startup_poll(2000, began);
    risk_load_forced();
    sfx_load_setting();
    wiilight_load_setting();
    ptr_ir_load_setting();
    ui_saver_load();
    colors_load();
    alarm_load();
    update_start(argc, argv);
    sfx_play(SFX_STARTUP); /* the soft tick of B; in TiVo mode, the TiVo Central chime */
    if (toggled) {
        if (!risk_toggle_forced())
            ui_message("RISKY MODE", C_RED, "Could not save the setting. Is the hard disk full?");
        else if (risk_forced())
            ui_message(
                "RISKY MODE FORCED ON", C_RED,
                "Dangerous permissions are now ALWAYS enabled, and stay that way every time this program starts. "
                "Nothing will ask for a warning or code first.");
        else
            ui_message("RISKY MODE OFF", C_GREEN,
                       "Dangerous permissions are no longer forced. Risky changes ask for the warning and code again.");
    }

    /* Square held while starting: straight to the IR remote */
    if (irremote_shortcut_held()) irremote_run(true);

    int mode = app_run();

    ui_splash("Closing...");
    risk_lock();
    update_shutdown();
    ftp_net_shutdown();
    vfs_shutdown();
    input_shutdown();
    gmu_audio_shutdown();
    ui_shutdown();
    sys_stop();

    /* the XMB asked for the end: only leaving is right */
    if (!g_quit_request) {
        if (mode == EXIT_LAUNCH)
            launch_now();
        else if (mode == EXIT_POWEROFF)
            power_off();
        else if (mode == EXIT_RESTART)
            power_restart(false);
        else if (mode == EXIT_REBOOT)
            power_restart(true);
    }
    return 0;
}
