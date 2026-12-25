/* Power and sensors, with the syscalls webMAN MOD uses for them. */
#include <unistd.h>
#include <sys/file.h>

#include "lv2.h"
#include "power.h"

/* The system leaves this file while it runs, and checks the disk at the next start if it is still there. */
static void clean_exit(void)
{
    unlink("/dev_hdd0/tmp/turnoff");
    sysLv2FsChmod("/dev_hdd0/tmp", 0777 | 0040000);
}

void power_off(void)
{
    clean_exit();
    sc4(379, 0x1100, 0, 0, 0);
}

void power_restart(bool hard)
{
    clean_exit();
    sc4(379, hard ? 0x1200 : 0x200, 0, 0, 0);
}

void power_beep(int times)
{
    sc3(392, 0x1004, 0xA, times > 2 ? 0x1B6 : times == 2 ? 0x36 : 0x6);
}

static bool temp(int which, int *out)
{
    u32 t __attribute__((aligned(8))) = 0;
    s64 r = sc2(383, which, SCP(&t));
    *out = (int)(t >> 24);
    return (s32)r == 0 && *out > 0 && *out < 130;
}

bool power_temps(int *cpu, int *rsx)
{
    return temp(0, cpu) && temp(1, rsx);
}
