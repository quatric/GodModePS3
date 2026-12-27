/* Test builds only: see selftest.h. /dev_hdd0/GodModePS3/selftest.txt holds one word a line: a button (A, B, 1, 2, +,
 * -, HOME, UP, DOWN, LEFT, RIGHT), "wait N" (tenths of a second), "shot NAME" (the picture, raw YUY2) or "end". */
#ifdef SELFTEST
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/thread.h>
#include <unistd.h>
#include <input_ps3.h>

#include "screen.h"
#include "selftest.h"

#define DIR_ "/dev_hdd0/GodModePS3"

static void say(const char *a, const char *b)
{
    fprintf(stderr, "SELFTEST %s %s\n", a, b);
}

static void shot(const char *name)
{
    char p[200];
    screen_flush();
    snprintf(p, sizeof(p), DIR_ "/%s.yuv", name);
    FILE *f = fopen(p, "wb");
    bool ok = f && fwrite(screen_xfb(), 1, SCREEN_W * SCREEN_H * 2, f) == SCREEN_W * SCREEN_H * 2;
    if (f) fclose(f);
    say(ok ? "shot" : "SHOT FAILED", name);
}

static void run(void *arg)
{
    static const struct {
        const char *name;
        uint32_t bit;
    } B[] = {{"A", WPAD_BUTTON_A},       {"B", WPAD_BUTTON_B},        {"1", WPAD_BUTTON_1},
             {"2", WPAD_BUTTON_2},       {"+", WPAD_BUTTON_PLUS},     {"-", WPAD_BUTTON_MINUS},
             {"HOME", WPAD_BUTTON_HOME}, {"UP", WPAD_BUTTON_UP},      {"DOWN", WPAD_BUTTON_DOWN},
             {"LEFT", WPAD_BUTTON_LEFT}, {"RIGHT", WPAD_BUTTON_RIGHT}};
    char line[128];
    (void)arg;
    FILE *f = fopen(DIR_ "/selftest.txt", "r");
    if (!f) say("no script", "");
    while (f && fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (!strncmp(line, "wait ", 5))
            usleep((useconds_t)atoi(line + 5) * 100000);
        else if (!strncmp(line, "shot ", 5))
            shot(line + 5);
        else if (!strcmp(line, "end"))
            break;
        for (unsigned i = 0; i < sizeof(B) / sizeof(B[0]); i++)
            if (!strcmp(line, B[i].name)) {
                INPUT_VirtualSet(B[i].bit);
                usleep(120000);
                INPUT_VirtualSet(0);
                usleep(180000);
            }
    }
    if (f) fclose(f);
    say("GM3-DONE", "");
    sysThreadExit(0);
}

void selftest_begin(void)
{
    static char name[] = "selftest";
    sys_ppu_thread_t t;
    mkdir(DIR_, 0777);
    say("begin", "");
    sysThreadCreate(&t, run, NULL, 1002, 0x10000, 0, name);
}
#endif
