#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <whb/proc.h>
#include <ps3update.h>

#include "update.h"
#include "app.h"
#include "ui.h"
#include "input.h"

/* Runs on the update library's download thread; the main thread's own polls set g_quit_request. */
static int quit_check(void)
{
    return g_quit_request;
}

void update_start(int argc, char **argv)
{
    if (argc > 0 && argv && argv[0]) PS3UPDATE_SetAppPath(argv[0]);
    PS3UPDATE_SetQuitCheck(quit_check);
    PS3UPDATE_SetUserAgent("GodModePS3/" GMW_VERSION
                            " ( https://github.com/quatric/GodModePS3 )"); /* MusicBrainz asks for it */
    PS3UPDATE_Start("quatric", "GodModePS3", GMW_VERSION);
}

int update_poll(void)
{
    if (!PS3UPDATE_TakeNotice()) return 0;

    char text[320];
    snprintf(text, sizeof(text), "%s\n\n%s", PS3UPDATE_Message(),
             PS3UPDATE_CanInstall() ? "Download and install it now?"
                                     : "Get it from:\n"
                                       "github.com/quatric/GodModePS3/releases");
    if (!PS3UPDATE_CanInstall()) {
        ui_message("UPDATE AVAILABLE", C_CYAN, text);
        return 1;
    }
    if (!ui_confirm("UPDATE AVAILABLE", C_CYAN, text)) return 1;

    if (PS3UPDATE_Install() != 0) {
        ui_message("UPDATE", C_RED, "Couldn't start the update.");
        return 1;
    }
    ui_busy_begin("update");
    for (;;) {
        ps3update_install_state st = PS3UPDATE_InstallState();
        if (st == PS3UPDATE_INSTALL_DONE || st == PS3UPDATE_INSTALL_FAILED) break;
        if (!WHBProcIsRunning()) {
            g_quit_request = true;
            break;
        }
        if (st == PS3UPDATE_INSTALL_DOWNLOADING && input_cancel_held()) PS3UPDATE_Cancel();
        ui_busy_progress((u64)PS3UPDATE_Progress(), 100);
        ui_busy_tick();
        usleep(50000);
    }
    ui_busy_end();

    if (PS3UPDATE_InstallState() == PS3UPDATE_INSTALL_DONE) {
        const char *pkg = PS3UPDATE_Package();
        if (pkg && pkg[0]) {
            snprintf(text, sizeof(text),
                     "The new version was saved as\n%s\n\nInstall it from the XMB: Game > Package Manager > Install "
                     "Package Files.", pkg);
            ui_message("DOWNLOADED", C_GREEN, text);
            return 1;
        }
        ui_message("UPDATED", C_GREEN,
                   "The new version is installed.\n\nGodModePS3 will close now; start it again from the XMB.");
        return 2;
    }
    snprintf(text, sizeof(text), "The update failed: %s.\n\nThe installed copy was not changed.",
             PS3UPDATE_InstallError());
    ui_message("UPDATE FAILED", C_RED, text);
    return 1;
}

void update_shutdown(void)
{
    PS3UPDATE_Cancel(); /* a check still running stops now instead of finishing first */
    PS3UPDATE_Shutdown();
}
