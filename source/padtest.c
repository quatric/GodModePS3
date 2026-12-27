/* Controller test: every controller's buttons, sticks, triggers and motion, live. */
#include <stdio.h>
#include <string.h>
#include <input_ps3.h>

#include "input.h"
#include "padtest.h"
#include "ui.h"
#include "app.h"

void padtest_run(void)
{
    static const struct {
        u32 bit;
        const char *name;
    } B[] = {
        {PS3_BUTTON_CROSS, "Cross"},   {PS3_BUTTON_CIRCLE, "Circle"},
        {PS3_BUTTON_SQUARE, "Square"}, {PS3_BUTTON_TRIANGLE, "Triangle"},
        {PS3_BUTTON_L1, "L1"},         {PS3_BUTTON_R1, "R1"},
        {PS3_BUTTON_L2, "L2"},         {PS3_BUTTON_R2, "R2"},
        {PS3_BUTTON_L3, "L3"},         {PS3_BUTTON_R3, "R3"},
        {PS3_BUTTON_UP, "Up"},         {PS3_BUTTON_DOWN, "Down"},
        {PS3_BUTTON_LEFT, "Left"},     {PS3_BUTTON_RIGHT, "Right"},
        {PS3_BUTTON_SELECT, "SELECT"}, {PS3_BUTTON_START, "START"},
    };
    int cols = ui_cols(), rows = ui_rows(), held = 0;
    ui_clear();
    ui_color(C_CYAN, true);
    ui_field(1, 1, cols - 2, "CONTROLLER TEST");
    ui_field(rows - 2, 1, cols - 2, "Hold START and SELECT for a second to leave. R3 rumbles.");
    while (!g_quit_request) {
        DetectInput(IN_DOWN);
        bool leave = false;
        int r = 3, n = INPUT_DeviceCount();
        for (int i = 0; i < n && r + 5 < rows - 2; i++, r += 6) {
            input_device d;
            char line[160] = "";
            if (!INPUT_DeviceGet(i, &d)) continue;
            for (unsigned k = 0; k < sizeof(B) / sizeof(B[0]); k++)
                if (d.raw & B[k].bit) {
                    strcat(line, B[k].name);
                    strcat(line, " ");
                }
            if ((d.raw & PS3_BUTTON_START) && (d.raw & PS3_BUTTON_SELECT)) leave = true;
            if (d.has_rumble) INPUT_DeviceRumble(i, (d.raw & PS3_BUTTON_R3) != 0);
            ui_color(C_WHITE, true);
            ui_field(r, 2, cols - 4, "%d: %s  (%04x:%04x)", d.port + 1, d.name, d.vid, d.pid);
            ui_color(C_GREEN, true);
            ui_field(r + 1, 4, cols - 6, "%s", line);
            ui_color(C_WHITE, false);
            ui_field(r + 2, 4, cols - 6, "Left stick %+.2f %+.2f   Right stick %+.2f %+.2f   L2 %.2f   R2 %.2f", d.lx,
                     d.ly, d.rx, d.ry, d.lt, d.rt);
            if (d.has_sensors)
                ui_field(r + 3, 4, cols - 6, "Motion %+.2f %+.2f %+.2f g   turn %+.2f", d.ax, d.ay, d.az, d.gyro);
        }
        if (!n) ui_field(3, 2, cols - 4, "No controller is connected.");
        held = leave ? held + 1 : 0;
        if (held > 60) break;
    }
    ui_reset();
    input_flush();
}
