/*
 * Input for the PS3 through libps3input (github.com/quatric/libps3input), the PS3 port of the libwiiinput that
 * GodModeWii uses: DualShock 3, SIXAXIS and other pads, the Blu-ray remote, USB and Bluetooth keyboards and mice all
 * arrive as WPAD_BUTTON_* bits:
 *   D-Pad      arrows            Cross     open / confirm (A)    Circle  back / cancel (B)
 *   Triangle   actions menu (2)  Square    mark and move down (1)
 *   R1 / R2    copy (+)          L1 / L2 / SELECT  cut (-)       START   system menu (HOME)
 * Where the console confirms with Circle, the two swap here too. The left stick moves like the D-Pad. The right stick
 * and a mouse drive the cursor (pointer.c).
 */
#include <whb/proc.h>
#include <input_ps3.h>

#include "input.h"
#include "pointer.h"
#include "ui.h"
#include "sfx.h"
#include "alarm.h"
#include "app.h"

void input_init(void)
{
    /* the pointer and the mouse drive the viewers' cursor */
    INPUT_InitEx(0);

    INPUT_KeyboardMapSet(0x4C, 0);                 /* Delete: unused here */
    INPUT_KeyboardMapSet(0x06, WPAD_BUTTON_PLUS);  /* C: copy */
    INPUT_KeyboardMapSet(0x19, WPAD_BUTTON_MINUS); /* V: cut  */
}

void input_shutdown(void)
{
    INPUT_Shutdown();
}

#define DPAD (WPAD_BUTTON_UP | WPAD_BUTTON_DOWN | WPAD_BUTTON_LEFT | WPAD_BUTTON_RIGHT)

/* ---------------------------------------------------------------- left stick as a D-Pad */

static u32 stick_now, stick_before;

static void stick_update(void)
{
    float x = 0, y = 0;
    INPUT_Stick(INPUT_STICK_LEFT, &x, &y, NULL);
    stick_before = stick_now;
    u32 d = 0;
    /* a little hysteresis, so a stick resting near the edge doesn't flicker */
    float on = 0.6f, off = 0.45f;
    if (x < -((stick_now & WPAD_BUTTON_LEFT) ? off : on)) d |= WPAD_BUTTON_LEFT;
    if (x > ((stick_now & WPAD_BUTTON_RIGHT) ? off : on)) d |= WPAD_BUTTON_RIGHT;
    if (y > ((stick_now & WPAD_BUTTON_UP) ? off : on)) d |= WPAD_BUTTON_UP;
    if (y < -((stick_now & WPAD_BUTTON_DOWN) ? off : on)) d |= WPAD_BUTTON_DOWN;
    stick_now = d;
}

static u32 held_all(void)
{
    return INPUT_ButtonsHeld() | stick_now;
}

bool input_stick(int which, float *x, float *y)
{
    float sx = 0, sy = 0, len = INPUT_Stick(which, &sx, &sy, NULL), dead = 0.15f;
    *x = *y = 0;
    if (len <= dead) return false;
    float k = (len - dead) / (1 - dead) / len; /* from the edge of the dead zone, so slow moves stay slow */
    *x = sx * k;
    *y = sy * k;
    return true;
}

/* ---------------------------------------------------------------- clicks */

bool input_pointer_click(void)
{
    return (INPUT_MouseButtonsPressed() & INPUT_MOUSE_LEFT) != 0;
}

/* 1 and 2 together (Square and Triangle) save a screenshot. A lone 1 or 2 is held back a
 * few frames in case the other one follows, then passed on as usual. */
static u32 shot_combo(u32 down)
{
    static u32 pending;
    static int age;
    const u32 both = WPAD_BUTTON_1 | WPAD_BUTTON_2;
    u32 now = (down & both) | pending;
    down &= ~both;
    if ((now & both) == both) {
        pending = 0;
        char path[300];
        sfx_play(ui_screenshot(path, sizeof(path)) ? SFX_CLICK : SFX_LONGTAP);
        return down;
    }
    if (now && !pending) {
        pending = now;
        age = 0;
        return down;
    }
    if (pending && ++age >= 4) {
        down |= pending;
        pending = 0;
    }
    return down;
}

static u32 detect(u8 DownOrHeld, bool wait)
{
    ptr_overlay_update(); /* an arrow taken away by a redraw is back before the next frame */
    ui_saver_draw();
    if (wait) VIDEO_WaitVSync();
    if (!WHBProcIsRunning()) g_quit_request = true;

    INPUT_Update();

    stick_update();
    ui_hint_update();
    ptr_overlay_update();
    alarm_poll();
    if (ui_saver_input(INPUT_ButtonsDown() || held_all() || (INPUT_MouseButtonsPressed() & INPUT_MOUSE_LEFT)))
        return 0; /* shortcut: pointing alone doesn't count as activity */
    if (DownOrHeld != IN_DOWN) return held_all();
    u32 down = INPUT_ButtonsDown() | (stick_now & ~stick_before);
    down = shot_combo(down);
    /* a click on a footer hint ("B Stop") is that button */
    u32 hint = ui_hint_under();
    if (hint && ((down & WPAD_BUTTON_A) || (INPUT_MouseButtonsPressed() & INPUT_MOUSE_LEFT)))
        down = (down & ~WPAD_BUTTON_A) | hint;
    return down;
}

u32 DetectInput(u8 DownOrHeld)
{
    return detect(DownOrHeld, true);
}

u32 input_poll_nowait(void)
{
    return detect(IN_DOWN, false);
}

/* For the start-up code reader: no cursor, hint or alarm work. */
u32 input_poll_raw(void)
{
    INPUT_Update();
    return INPUT_ButtonsDown();
}

u32 input_pressed(void)
{
    static u32 repeat_mask;
    static int hold_frames;

    u32 down = DetectInput(IN_DOWN);
    u32 held = held_all() & DPAD;
    if (down & WPAD_BUTTON_A)
        sfx_play(SFX_CLICK);
    else if (down & WPAD_BUTTON_B)
        sfx_play(SFX_LONGTAP);
    else if (down & WPAD_BUTTON_LEFT)
        sfx_play(SFX_PAGEUP);
    else if (down & WPAD_BUTTON_RIGHT)
        sfx_play(SFX_PAGEDOWN);
    else if (down & (WPAD_BUTTON_UP | WPAD_BUTTON_DOWN))
        sfx_play(SFX_UPDOWN); /* TiVo mode only */
    else if (down)
        sfx_play(SFX_MOVEPAGE); /* 1, 2, +, -, HOME */

    if (!held || (down & DPAD)) {
        hold_frames = 0;
        repeat_mask = held;
        return down;
    }

    hold_frames++;
    if (hold_frames > 22 && (hold_frames % 3) == 0) {
        down |= held & repeat_mask;
        if (down & (WPAD_BUTTON_UP | WPAD_BUTTON_DOWN)) sfx_play(SFX_UPDOWN); /* a tick a step, like TiVo */
    }
    return down;
}

bool input_cancel_held(void)
{
    INPUT_Update();
    if (!WHBProcIsRunning()) g_quit_request = true;
    return (INPUT_ButtonsHeld() & WPAD_BUTTON_B) != 0;
}

/* For a loading screen that pages through tips. Both at once give nothing (that's the screenshot shortcut). */
u32 input_loading_keys(void)
{
    static u32 was;
    const u32 both = WPAD_BUTTON_1 | WPAD_BUTTON_2;
    INPUT_Update();
    u32 held = INPUT_ButtonsHeld() & both, fresh = held & ~was;
    was = held;
    return held == both ? 0 : fresh;
}

void input_flush(void)
{
    for (int i = 0; i < 3; i++)
        detect(IN_DOWN, true);
}
