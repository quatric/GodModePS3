/* The YUY2 framebuffer on the TV. See screen.h. */
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <ppu-lv2.h>
#include <rsx/rsx.h>
#include <sys/thread.h>
#include <sysutil/video.h>

#include "screen.h"
#include "system.h"

#define BUFS   2
#define STRIDE (SCREEN_W * 2)

static gcmContextData *ctx;
static void *host;
static uint32_t *fb[BUFS];
static uint8_t *snap[BUFS];            /* the picture each buffer holds, to find the rows that changed */
static bool redraw[BUFS];              /* everything: the first time, and after a new border */
static int tv_w, tv_h, pw, ph, px, py; /* the TV, the picture's size and place on it */

static uint8_t xfb[STRIDE * SCREEN_H] __attribute__((aligned(128)));
static const uint8_t *volatile shown = xfb;
static volatile uint32_t border = 0x00800080, frames;
static volatile bool on, held;
static sys_ppu_thread_t thread;

/* Across: which two source pixels make each pixel of the picture, and how much of the second (0..256). */
static uint16_t col_at[1920], col_mix[1920];
static uint16_t row_at[1088], row_mix[1088];

static int32_t tab_y[256], tab_rv[256], tab_gu[256], tab_gv[256], tab_bu[256];

static void tables_init(void)
{
    for (int i = 0; i < 256; i++) {
        tab_y[i] = (i - 16) * 76309;
        tab_rv[i] = (i - 128) * 104597;
        tab_gu[i] = (i - 128) * 25675;
        tab_gv[i] = (i - 128) * 53279;
        tab_bu[i] = (i - 128) * 132201;
    }
}

static inline uint32_t sat(int32_t v)
{
    v = (v + 32768) >> 16;
    return v < 0 ? 0 : v > 255 ? 255 : (uint32_t)v;
}
static inline uint32_t xrgb(int y, int u, int v)
{
    int32_t l = tab_y[y];
    return sat(l + tab_rv[v]) << 16 | sat(l - tab_gu[u] - tab_gv[v]) << 8 | sat(l + tab_bu[u]);
}
static inline uint32_t mix(uint32_t a, uint32_t b, uint32_t k)
{
    uint32_t rb = ((a & 0xFF00FF) * (256 - k) + (b & 0xFF00FF) * k) >> 8;
    uint32_t g = ((a & 0x00FF00) * (256 - k) + (b & 0x00FF00) * k) >> 8;
    return (rb & 0xFF00FF) | (g & 0x00FF00);
}

/* One source row, converted and stretched to the picture's width. Text is mostly flat colour, so runs of one
 * colour are the common case. */
static void widen(const uint8_t *s, uint32_t *out)
{
    static uint32_t px_row[SCREEN_W + 1];
    uint32_t last = 0, a = xrgb(s[0], s[1], s[3]), b = a;
    memcpy(&last, s, 4);
    for (int x = 0; x < SCREEN_W; x += 2, s += 4) {
        uint32_t w;
        memcpy(&w, s, 4);
        if (w != last || !x) {
            a = xrgb(s[0], s[1], s[3]);
            b = s[2] == s[0] ? a : xrgb(s[2], s[1], s[3]);
            last = w;
        }
        px_row[x] = a;
        px_row[x + 1] = b;
    }
    px_row[SCREEN_W] = px_row[SCREEN_W - 1];
    for (int x = 0; x < pw; x++) {
        uint32_t p = px_row[col_at[x]], q = px_row[col_at[x] + 1];
        out[x] = p == q ? p : mix(p, q, col_mix[x]);
    }
}

static void scale_init(uint16_t *at, uint16_t *part, int out, int in)
{
    for (int i = 0; i < out; i++) {
        /* the source position of this pixel's centre, 8 fractional bits */
        int p = (int)(((int64_t)(2 * i + 1) * in * 256 / out - 256) / 2);
        if (p < 0) p = 0;
        at[i] = p >> 8;
        part[i] = p & 255;
        if (at[i] >= in - 1) {
            at[i] = in - 1;
            part[i] = 0;
        }
    }
}

static void fill_border(uint32_t *dst)
{
    uint32_t b = border, c = xrgb(b >> 24, b >> 16 & 255, b & 255);
    for (int y = 0; y < tv_h; y++) {
        uint32_t *d = dst + y * tv_w;
        bool inside = y >= py && y < py + ph;
        for (int x = 0; x < tv_w; x++) {
            if (inside && x == px) x += pw;
            if (x < tv_w) d[x] = c;
        }
    }
}

static void draw(int n)
{
    static uint32_t wide[2][1920] __attribute__((aligned(16))), line[1920] __attribute__((aligned(16)));
    static bool changed[SCREEN_H + 1];
    int have[2] = {-1, -1};
    const uint8_t *src = shown;
    bool all = redraw[n], any = all;

    if (all) {
        fill_border(fb[n]);
        redraw[n] = false;
    }
    for (int y = 0; y < SCREEN_H; y++) {
        changed[y] = all || memcmp(src + y * STRIDE, snap[n] + y * STRIDE, STRIDE) != 0;
        if (changed[y]) memcpy(snap[n] + y * STRIDE, src + y * STRIDE, STRIDE);
        any |= changed[y];
    }
    if (!any) return;
    changed[SCREEN_H] = false;
    for (int y = 0; y < ph; y++) {
        int a = row_at[y], k = row_mix[y], b = k ? a + 1 : a;
        if (!changed[a] && !(k && changed[b])) continue;
        const uint32_t *out;
        for (int r = a; r <= b; r++)
            if (have[r & 1] != r) {
                widen(snap[n] + r * STRIDE, wide[r & 1]);
                have[r & 1] = r;
            }
        out = wide[a & 1];
        if (k) {
            const uint32_t *p = wide[a & 1], *q = wide[b & 1];
            for (int x = 0; x < pw; x++)
                line[x] = p[x] == q[x] ? p[x] : mix(p[x], q[x], k);
            out = line;
        }
        memcpy(fb[n] + (py + y) * tv_w + px, out, pw * 4);
    }
}

static void wait_flip(void)
{
    /* a second at most: a flip that never comes must not stop the program */
    for (int i = 0; gcmGetFlipStatus() != 0 && i < 5000; i++)
        usleep(200);
    gcmResetFlipStatus();
}

static void screen_thread(void *arg)
{
    (void)arg;
    int n = 0;
    while (on) {
        if (!held) {
            draw(n);
            __sync_synchronize();
            gcmSetFlip(ctx, n);
            rsxFlushBuffer(ctx);
            gcmSetWaitFlip(ctx);
            wait_flip();
            n = (n + 1) % BUFS;
        } else {
            /* keep the last picture up, but let the XMB draw its menu over it */
            gcmSetFlip(ctx, (n + BUFS - 1) % BUFS);
            rsxFlushBuffer(ctx);
            gcmSetWaitFlip(ctx);
            wait_flip();
        }
        sys_poll();
        __sync_fetch_and_add(&frames, 1);
    }
    sysThreadExit(0);
}

static bool video_init(void)
{
    static const int order[] = {VIDEO_RESOLUTION_720, VIDEO_RESOLUTION_1080, VIDEO_RESOLUTION_576,
                                VIDEO_RESOLUTION_480};
    videoState state;
    videoResolution res;
    if (videoGetState(0, 0, &state) != 0) return false;
    /* 720p where the TV takes it, as it is an even 1.5 times the picture; else what the XMB uses. */
    int id = state.displayMode.resolution;
    if (videoGetResolutionAvailability(VIDEO_PRIMARY, order[0], VIDEO_ASPECT_AUTO, 0) == 1) id = order[0];
    bool ok = false;
    for (int i = -1; i < 4 && !ok; i++) {
        if (i >= 0) id = order[i];
        if (videoGetResolution(id, &res) != 0 || !res.width || res.width > 1920 || res.height > 1088) continue;
        videoConfiguration cfg;
        memset(&cfg, 0, sizeof(cfg));
        cfg.resolution = id;
        cfg.format = VIDEO_BUFFER_FORMAT_XRGB;
        cfg.pitch = res.width * 4;
        cfg.aspect = VIDEO_ASPECT_AUTO;
        ok = videoConfigure(0, &cfg, NULL, 0) == 0;
    }
    if (!ok) return false;
    tv_w = res.width;
    tv_h = res.height;
    return true;
}

bool screen_init(void)
{
    if (on) return true;
    tables_init();
    host = memalign(1024 * 1024, 1024 * 1024);
    if (!host || rsxInit(&ctx, 0x10000, 1024 * 1024, host) != 0 || !video_init()) return false;

    /* 16:9 like the picture, so it fills the screen but for a pixel or two (a 480 or 576 line mode has wide
     * pixels, and is filled too) */
    if (tv_h >= 720) {
        ph = tv_h;
        pw = ph * SCREEN_W / SCREEN_H;
        if (pw > tv_w) pw = tv_w;
    } else {
        ph = tv_h;
        pw = tv_w;
    }
    px = (tv_w - pw) / 2;
    py = (tv_h - ph) / 2;
    scale_init(col_at, col_mix, pw, SCREEN_W);
    scale_init(row_at, row_mix, ph, SCREEN_H);

    for (int i = 0; i < BUFS; i++) {
        u32 off;
        fb[i] = rsxMemalign(64, tv_w * tv_h * 4);
        snap[i] = memalign(128, sizeof(xfb));
        if (!fb[i] || !snap[i] || rsxAddressToOffset(fb[i], &off) != 0) return false;
        gcmSetDisplayBuffer(i, off, tv_w * 4, tv_w, tv_h);
        redraw[i] = true;
    }
    gcmSetFlipMode(GCM_FLIP_VSYNC);
    gcmResetFlipStatus();
    screen_clear(0x00800080);
    on = true;
    static char name[] = "GodModePS3 screen";
    if (sysThreadCreate(&thread, screen_thread, NULL, 900, 0x10000, THREAD_JOINABLE, name) != 0) {
        on = false;
        return false;
    }
    return true;
}

void screen_shutdown(void)
{
    if (!on) return;
    u64 r;
    on = false;
    sysThreadJoin(thread, &r);
    gcmSetWaitFlip(ctx);
    rsxFinish(ctx, 1);
}

uint8_t *screen_xfb(void)
{
    return xfb;
}
void screen_show(const uint8_t *yuy2)
{
    shown = yuy2 ? yuy2 : xfb;
}
void screen_hold(bool h)
{
    __sync_synchronize();
    held = h;
}

void screen_set_border(uint32_t pair)
{
    if (pair == border) return;
    border = pair;
    for (int i = 0; i < BUFS; i++)
        redraw[i] = true;
}

void screen_clear(uint32_t pair)
{
    uint32_t *p = (uint32_t *)xfb;
    for (size_t i = 0; i < sizeof(xfb) / 4; i++)
        p[i] = pair;
}

static void wait_frames(uint32_t n)
{
    uint32_t from = frames;
    if (!on) return;
    for (int i = 0; frames - from < n && i < 10000; i++)
        usleep(200);
}
void screen_vsync(void)
{
    wait_frames(1);
}
void screen_flush(void)
{
    wait_frames(2); /* the frame under way may have read the old picture */
}

void screen_mode(int *w, int *h)
{
    *w = tv_w;
    *h = tv_h;
}
