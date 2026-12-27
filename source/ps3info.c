/* What this console is and allows. Its IDs (IDPS, PSID) are left out: they identify the owner's console. */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "input.h"
#include "power.h"
#include "ps3tools.h"
#include "screen.h"
#include "system.h"
#include "ui.h"
#include "ftp.h"
#include "vfs.h"

void ps3info_show(void)
{
    const sys_caps *c = sys_get_caps();
    char m[700], cobra[24] = "no";
    int w, h, cpu, rsx, n;
    screen_mode(&w, &h);
    if (c->cobra) snprintf(cobra, sizeof(cobra), "%x.%02x", c->cobra_version >> 8, c->cobra_version & 255);
    n = snprintf(m, sizeof(m), "Firmware: %x.%02x %s\nCobra: %s\nHEN: %s\nKernel access (peek): %s\nPicture: %d x %d\n",
                 (unsigned)(c->firmware >> 16), (unsigned)(c->firmware >> 8 & 255), c->kind, cobra,
                 c->hen ? "yes" : "no", c->lv2_peek ? "yes" : "no", w, h);
    if (power_temps(&cpu, &rsx)) n += snprintf(m + n, sizeof(m) - n, "CPU %d C, RSX %d C\n", cpu, rsx);
    for (int i = 0; i < DEV_COUNT; i++) {
        char t[24], f[24];
        if (!g_devs[i].mounted || i == DEV_DISC || n > (int)sizeof(m) - 90) continue;
        vfs_update_space(i);
        if (!g_devs[i].space_known) continue;
        ui_fmt_size(t, sizeof(t), g_devs[i].total);
        ui_fmt_size(f, sizeof(f), g_devs[i].free);
        n += snprintf(m + n, sizeof(m) - n, "%s: %s free of %s\n", g_devs[i].name, f, t);
    }
    ui_message("CONSOLE", C_CYAN, m);
}

void ps3info_temps(void)
{
    int cpu, rsx, tick = 0;
    if (!power_temps(&cpu, &rsx)) {
        ui_message("TEMPERATURES", C_YELLOW,
                   "This console's firmware doesn't tell programs (custom firmware or HEN is needed).");
        return;
    }
    int cols = ui_cols(), rows = ui_rows();
    ui_clear();
    ui_color(C_CYAN, true);
    ui_field(1, 1, cols - 2, "TEMPERATURES");
    ui_field(rows - 2, 1, cols - 2, "B Back");
    while (!g_quit_request) {
        if (tick++ % 60 == 0 && power_temps(&cpu, &rsx)) {
            int v[2] = {cpu, rsx};
            for (int i = 0; i < 2; i++) {
                ui_color(v[i] >= 80 ? C_RED : v[i] >= 70 ? C_YELLOW : C_GREEN, true);
                ui_field(4 + i * 2, 4, cols - 8, "%s  %3d C  %3d F", i ? "RSX (graphics)" : "Cell (CPU)    ", v[i],
                         v[i] * 9 / 5 + 32);
            }
        }
        if (DetectInput(IN_DOWN) & (WPAD_BUTTON_B | WPAD_BUTTON_HOME)) break;
    }
    ui_reset();
}
