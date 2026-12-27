/* The XMB's side of the program: quit requests, its menu, and what this console's firmware allows. */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>
#include <sys/mutex.h>
#include <sys/process.h>
#include <sysutil/sysutil.h>
#include <sysmodule/sysmodule.h>
#include <whb/proc.h>

#include "lv2.h"
#include "system.h"

SYS_PROCESS_PARAM(1001, 0x100000);

static volatile bool running = true, menu_open;
static char self_path[256];
static void (*osk_handler)(uint64_t event);

static void on_event(u64 status, u64 param, void *data)
{
    (void)param;
    (void)data;
    switch (status) {
    case SYSUTIL_EXIT_GAME:
        running = false;
        break;
    case SYSUTIL_MENU_OPEN:
        menu_open = true;
        break;
    case SYSUTIL_MENU_CLOSE:
        menu_open = false;
        break;
    default:
        if (osk_handler) osk_handler(status);
        break;
    }
}

void sys_start(int argc, char **argv)
{
    if (argc > 0 && argv && argv[0]) snprintf(self_path, sizeof(self_path), "%s", argv[0]);
    sys_paths_init();
    /* the system's clock is UTC; its zone and summer time are settings, in minutes */
    s32 zone = 0, summer = 0;
    sysUtilGetSystemParamInt(SYSUTIL_SYSTEMPARAM_ID_TIMEZONE, &zone);
    sysUtilGetSystemParamInt(SYSUTIL_SYSTEMPARAM_ID_SUMMERTIME, &summer);
    int off = zone + summer;
    char tz[32];
    snprintf(tz, sizeof(tz), "LOC%c%02d:%02d" /* a digit in the name would be read as the offset */,
             off > 0 ? '-' : '+', abs(off) / 60 % 24, abs(off) % 60);
    setenv("TZ", tz, 1);
    tzset();
    sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, on_event, NULL);
}

void sys_stop(void)
{
    sysUtilUnregisterCallback(SYSUTIL_EVENT_SLOT0);
}

void sys_poll(void)
{
    sysUtilCheckCallback();
}

bool WHBProcIsRunning(void)
{
    return running;
}
bool sys_menu_open(void)
{
    return menu_open;
}
const char *sys_self_path(void)
{
    return self_path;
}
void sys_set_osk_handler(void (*fn)(uint64_t event))
{
    osk_handler = fn;
}

/* ---------------------------------------------------------------- locks */

void sys_lock_init(sys_lock *l)
{
    sys_mutex_attr_t a;
    sysMutexAttrInitialize(a);
    a.attr_recursive = SYS_MUTEX_ATTR_RECURSIVE;
    sys_mutex_t m = 0;
    sysMutexCreate(&m, &a);
    l->id = m;
}
void sys_lock_take(sys_lock *l)
{
    if (l->id) sysMutexLock(l->id, 0);
}
void sys_lock_give(sys_lock *l)
{
    if (l->id) sysMutexUnlock(l->id);
}

/* ---------------------------------------------------------------- the firmware */

/* "/dev_flash/vsh/etc/version.txt": release:04.9300: */
static uint32_t read_version(void)
{
    char t[256];
    FILE *f = fopen("/dev_flash/vsh/etc/version.txt", "rb");
    if (!f) return 0;
    size_t n = fread(t, 1, sizeof(t) - 1, f);
    fclose(f);
    t[n] = '\0';
    const char *p = strstr(t, "release:");
    unsigned major, minor;
    if (!p || sscanf(p + 8, "%2u.%4x", &major, &minor) != 2) return 0;
    return major << 16 | (minor & 0xFFFF);
}

const sys_caps *sys_get_caps(void)
{
    static sys_caps c;
    static bool done;
    if (done) return &c;
    done = true;
    c.firmware = read_version();

    /* sys_uart / target type: 1 CEX, 2 DEX, 3 DECR */
    u8 type[8] __attribute__((aligned(8))) = {0};
    if ((s32)sc1(985, SCP(type)) == 0) {
        u64 t;
        memcpy(&t, type, sizeof(t));
        snprintf(c.kind, sizeof(c.kind), "%s", t == 1 ? "CEX" : t == 2 ? "DEX" : t == 3 ? "DECR" : "");
    }

    /* Official firmware answers an unknown syscall with ENOSYS (0x80010003); the kernel's first word is not that.*/
    u64 v = (u64)sc1(6, 0x8000000000000000ULL);
    c.lv2_peek = (u32)v != 0x80010003u && v != 0xFFFFFFFF80010003ULL;

    u64 r = (u64)sc1(8, 0x7000); /* Cobra: SYSCALL8_OPCODE_GET_VERSION */
    if ((u32)r != 0x80010003u && (s64)r > 0 && r < 0x10000) {
        c.cobra = true;
        c.cobra_version = (uint16_t)r;
    }
    c.hen = sc1(8, 0x1337) == 0x1337; /* SYSCALL8_OPCODE_IS_HEN */
    if (!c.cobra && !c.hen) {
        v = (u64)sc1(8, 0);
        c.lv1_peek = (u32)v != 0x80010003u && v != 0xFFFFFFFF80010003ULL;
    }
    return &c;
}
