/*
 * Screen and memory tests, after GodModeWii's GPU and RAM tests. The Wii's version loads its graphics chip with 3D
 * scenes; GodModePS3 draws in software and only has the RSX show the result, so the screen test is for the TV and the
 * picture path: it does not stress the RSX.
 */
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <wiiuse/wpad.h>

#include "hwtest.h"
#include "input.h"
#include "pointer.h"
#include "ps3/screen.h"
#include "ui.h"

/* ---------------------------------------------------------------- screen */

static u32 pair(int r, int g, int b)
{
    int y = 16 + ((66 * r + 129 * g + 25 * b + 128) >> 8), u = 128 + ((-38 * r - 74 * g + 112 * b + 128) >> 8),
        v = 128 + ((112 * r - 94 * g - 18 * b + 128) >> 8);
    return (u32)y << 24 | (u32)u << 16 | (u32)y << 8 | (u32)v;
}

static u32 rs = 0x9E3779B9;
static u32 rnd32(void)
{
    rs ^= rs << 13;
    rs ^= rs >> 17;
    rs ^= rs << 5;
    return rs;
}

enum { P_RED, P_GREEN, P_BLUE, P_WHITE, P_GREY, P_BLACK, P_GRADIENT, P_CHECKER, P_LINES, P_BARS, P_NOISE, PATTERNS };
static const char *const PNAME[PATTERNS] = {"red",       "green",        "blue",       "white",       "grey", "black",
                                            "gradients", "checkerboard", "fine lines", "moving bars", "noise"};

static void pattern(int id, u32 ms)
{
    static const u8 solid[6][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 255}, {128, 128, 128}, {0, 0, 0}};
    static const u8 band[4][3] = {{255, 255, 255}, {255, 0, 0}, {0, 255, 0}, {0, 0, 255}};
    const int pw = SCREEN_W / 2;
    u32 *fb = (u32 *)screen_xfb(), row[SCREEN_W / 2];
    u32 white = pair(255, 255, 255), black = pair(0, 0, 0);
    if (id <= P_BLACK) screen_clear(pair(solid[id][0], solid[id][1], solid[id][2]));
    for (int y = 0; id > P_BLACK && y < SCREEN_H; y++) {
        u32 *out = fb + y * pw;
        if (id == P_GRADIENT && y % (SCREEN_H / 4) == 0) {
            const u8 *b = band[y / (SCREEN_H / 4)];
            for (int x = 0; x < pw; x++)
                row[x] = pair(b[0] * x / (pw - 1), b[1] * x / (pw - 1), b[2] * x / (pw - 1));
        } else if (id == P_CHECKER) {
            for (int x = 0; x < pw; x++)
                row[x] = ((x / 8) ^ (y / 16)) & 1 ? white : black;
        } else if (id == P_LINES) {
            /* left half: every other row; right half: every other column of pixels */
            for (int x = 0; x < pw; x++)
                row[x] = x < pw / 2 ? (y & 1 ? white : black) : 0xEB801080;
        } else if (id == P_BARS && y == 0) {
            for (int x = 0; x < pw; x++)
                row[x] = ((x + ms / 8) / 32) & 1 ? white : black;
        } else if (id == P_NOISE) {
            for (int x = 0; x < pw; x++) {
                u32 n = rnd32();
                row[x] = (16 + (n & 0xFF) * 219 / 255) << 24 | (n >> 8 & 0xFF) << 16 |
                         (16 + (n >> 16 & 0xFF) * 219 / 255) << 8 | n >> 24;
            }
        }
        memcpy(out, row, sizeof(row));
    }
}

void screentest_run(void)
{
    int id = 0;
    u64 start = ticks_to_millisecs(gettime());
    bool draw = true, label = true;
    ptr_hide();
    for (;;) {
        u64 now = ticks_to_millisecs(gettime());
        bool moving = id == P_BARS || id == P_NOISE;
        if (draw || moving) {
            screen_hold(true); /* the pattern and its line together */
            pattern(id, (u32)(now - start));
            if (label) {
                char l[120];
                snprintf(l, sizeof(l), " %d/%d %s   %s Next   Left Back   %s Hide this line   %s Quit ", id + 1,
                         PATTERNS, PNAME[id], ui_key_name(WPAD_BUTTON_A), ui_key_name(WPAD_BUTTON_1),
                         ui_key_name(WPAD_BUTTON_B));
                ui_goto(ui_rows() - 3, 0); /* the pattern went over it: draw it again even if it says the same */
                ui_field(ui_rows() - 3, (ui_cols() - (int)strlen(l)) / 2, (int)strlen(l), "%s", l);
            }
            fflush(stdout);
            screen_hold(false);
            draw = false;
        }
        u32 p = moving ? input_poll_nowait() : input_pressed();
        if (moving) screen_vsync();
        if (p & (WPAD_BUTTON_B | WPAD_BUTTON_HOME)) break;
        if (p & WPAD_BUTTON_1) label = !label, draw = true;
        if (p & (WPAD_BUTTON_A | WPAD_BUTTON_RIGHT)) id = (id + 1) % PATTERNS, draw = true;
        if (p & WPAD_BUTTON_LEFT) id = (id + PATTERNS - 1) % PATTERNS, draw = true;
    }
    ui_wipe();
}

/* ---------------------------------------------------------------- memory */

#define CHUNK  (64u * 1024)
#define PASSES 6

static u32 word_for(int pass, const u32 *addr, u32 *x)
{
    static const u32 fixed[4] = {0x00000000, 0xFFFFFFFF, 0x55555555, 0xAAAAAAAA};
    if (pass < 4) return fixed[pass];
    if (pass == 4) return (u32)(uintptr_t)addr; /* each word holds its own address */
    *x ^= *x << 13;
    *x ^= *x >> 17;
    *x ^= *x << 5;
    return *x;
}

/* Out to memory and out of the cache, so the read that follows is the memory's. */
static void flush(const void *p, u32 len)
{
    for (u32 i = 0; i < len; i += 128)
        __asm__ volatile("dcbf 0,%0" : : "r"((const u8 *)p + i) : "memory");
    __asm__ volatile("sync" : : : "memory");
}

static bool show(int pass, u32 done, u32 words, u32 mb, u32 errs)
{
    char l[100];
    int r = ui_rows() / 2 + 1, cols = ui_cols(), w = 50;
    snprintf(l, sizeof(l), "pass %d of %d   %u MB   %u errors   (hold B to stop)", pass + 1, PASSES, (unsigned)mb,
             (unsigned)errs);
    ui_keys_text(l, sizeof(l));
    ui_splash("MEMORY TEST");
    ui_field(r, 0, cols - 1, "%*s%s", (cols - (int)strlen(l)) / 2, "", l);
    ui_bar(r + 1, (cols - w) / 2, w, (int)((pass * 100 + (u64)done * 100 / words) / PASSES), errs ? C_RED : C_GREEN);
    return !input_cancel_held();
}

void memtest_run(void)
{
    const char *T = "MEMORY TEST";
    char q[600];
    snprintf(q, sizeof(q),
             "Writes patterns (all zeros, all ones, 55 / AA, each word's own address and random data) over as much "
             "free memory as it can get, and reads them back from the memory itself, 6 passes. A failing chip or "
             "solder joint shows as words that read back wrong. It tests the main memory this program can get, not "
             "all of it, and not the graphics memory.\n\nWhile it runs, hold %s to stop it.",
             ui_key_name(WPAD_BUTTON_B));
    if (!ui_confirm(T, C_YELLOW, q)) return;
    u32 mb = 144, *buf = NULL;
    while (mb >= 4 && !(buf = memalign(128, (size_t)mb << 20)))
        mb -= 4;
    if (!buf) {
        ui_message(T, C_RED, "Couldn't get any memory to test.");
        return;
    }
    u32 words = (mb << 20) / 4, step = CHUNK / 4, errs = 0, first[8], nfirst = 0;
    bool go = true;
    int pass = 0;
    for (; pass < PASSES && go; pass++) {
        u32 x = 0x2545F491;
        go = show(pass, 0, words, mb, errs);
        for (u32 w = 0; w < words && go; w += step) {
            for (u32 k = 0; k < step; k++)
                buf[w + k] = word_for(pass, &buf[w + k], &x);
            flush(&buf[w], CHUNK);
            if (!(w & 0x3FFFFF)) go = show(pass, w / 2, words, mb, errs);
        }
        x = 0x2545F491;
        for (u32 w = 0; w < words && go; w += step) {
            flush(&buf[w], CHUNK);
            for (u32 k = 0; k < step; k++) {
                u32 want = word_for(pass, &buf[w + k], &x);
                if (((volatile u32 *)buf)[w + k] == want) continue;
                if (nfirst < 8) first[nfirst++] = (u32)(uintptr_t)&buf[w + k];
                errs++;
            }
            if (!(w & 0x3FFFFF)) go = show(pass, words / 2 + w / 2, words, mb, errs);
        }
    }
    free(buf);
    char msg[500];
    int n = snprintf(msg, sizeof(msg), "%s\n\nTested %u MB, %d of %d passes.\nWrong words: %u.\n",
                     go ? "Finished." : "Stopped.", (unsigned)mb, go ? pass : pass - 1, PASSES, (unsigned)errs);
    if (errs) {
        n += snprintf(msg + n, sizeof(msg) - n, "\nFirst at:");
        for (u32 i = 0; i < nfirst; i++)
            n += snprintf(msg + n, sizeof(msg) - n, " %08X", (unsigned)first[i]);
        snprintf(msg + n, sizeof(msg) - n, "\n\nRun it again: the same addresses failing means bad memory.");
    }
    ui_message(T, errs ? C_RED : C_GREEN, msg);
}
