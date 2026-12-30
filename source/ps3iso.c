/* Disc images as the disc in the drive, through Cobra's syscall 8. The calls and the order of the drive's events are
 * IRISMAN's (cobra.c; GPL-3.0). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "archive.h"
#include "lv2.h"
#include "ps3tools.h"
#include "storage.h"
#include "system.h"
#include "ui.h"
#include "vfs.h"

enum { C_TYPE = 0x7020, C_EVENT = 0x7022, C_PS3 = 0x7024, C_DVD, C_BD, C_PSX, C_UMOUNT = 0x702C };
enum { K_NONE, K_PS3, K_DVD, K_BD, K_PSX };
#define PARTS 64

bool ps3iso_is_name(const char *name)
{
    return arc_name_has_ext(name, ".iso") || arc_name_has_ext(name, ".iso.0") || arc_name_has_ext(name, ".bin") ||
           arc_name_has_ext(name, ".img");
}

static u32 real_type;

static void event(u64 e, u64 param)
{
    sc4(8, C_EVENT, e, param, STOR_BDVD);
}
static void eject(void)
{
    u32 t __attribute__((aligned(8))) = 0;
    if (sc4(8, C_TYPE, SCP(&t), 0, 0) == 0) real_type = t;
    event(4, 0);
    event(8, 0);
}
static void insert(void)
{
    event(7, 0);
    event(3, (u64)real_type << 32);
}

static int kind_of(const char *path)
{
    static u8 b[2352 * 17];
    vfs_file f;
    if (!vfs_open_read(&f, path)) return K_NONE;
    s32 n = vfs_read(&f, b, sizeof(b));
    u64 size = f.size;
    vfs_close(&f);
    static const u8 sync[12] = {0, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 0};
    if (n < (s32)sizeof(b)) return K_NONE;
    if (!memcmp(b, sync, 12)) return !memcmp(b + 2352 * 16 + 24 + 8, "PLAYSTATION", 11) ? K_PSX : K_NONE;
    if (!memcmp(b + 2048, "PlayStation3", 12)) return K_PS3;
    if (memcmp(b + 0x8001, "CD001", 5) && memcmp(b + 0x8001, "BEA01", 5)) return K_NONE;
    /* a plain disc: a DVD holds 8.5 GB at most */
    return size > 8600000000ULL ? K_BD : K_DVD;
}

static bool have_cobra(void)
{
    if (sys_get_caps()->cobra) return true;
    ui_message("DISC IMAGE", C_YELLOW,
               "Mounting a disc image needs Cobra, which custom firmware with Cobra has and which this console doesn't "
               "report.\n\nThe image can still be opened here to copy files out of it.");
    return false;
}

bool ps3iso_unmount(void)
{
    if (!have_cobra()) return false;
    eject();
    s64 r = sc1(8, C_UMOUNT);
    insert();
    if (r == 0) return true;
    ui_message("DISC IMAGE", C_YELLOW, "No disc image is mounted.");
    return false;
}

bool ps3iso_mount(const char *path)
{
    static char real[PARTS][VFS_PATH_MAX];
    static u32 list[PARTS] __attribute__((aligned(8)));
    if (!have_cobra()) return false;
    if (!vfs_system_sees(path)) {
        ui_message(
            "DISC IMAGE", C_YELLOW,
            "Cobra mounts images from the hard disk or a FAT32 drive; it can't read this one. Copy the image there "
            "first, or open it here to copy files out of it.");
        return false;
    }
    int kind = kind_of(path), n = 0;
    if (kind == K_NONE) {
        ui_message(
            "DISC IMAGE", C_YELLOW,
            "This isn't a PS3, PlayStation, DVD or Blu-ray image that Cobra can mount. (PlayStation 2 images are "
            "started from the XMB as PS2 Classics.)");
        return false;
    }
    char p[VFS_PATH_MAX + 8];
    snprintf(p, sizeof(p), "%s", path);
    size_t l = strlen(p);
    bool split = l > 2 && !strcmp(p + l - 2, ".0");
    do {
        if (split) snprintf(p + l - 1, sizeof(p) - (l - 1), "%d", n);
        if (!vfs_exists(p) || !vfs_os_path(p, real[n], sizeof(real[n]))) break;
        list[n] = (u32)(uintptr_t)real[n];
        n++;
    } while (split && n < PARTS);
    if (!n) return false;

    /* reserved, control, track number, reserved, start: one data track */
    static struct {
        u8 r1, control, track, r2;
        u32 start;
    } cd __attribute__((aligned(8))) = {0, 0x14, 1, 0, 0};
    eject();
    sc1(8, C_UMOUNT);
    s64 r = kind == K_PSX ? sc4(8, C_PSX, list[0], 1, SCP(&cd))
                          : sc3(8,
                                kind == K_PS3  ? C_PS3
                                : kind == K_BD ? C_BD
                                               : C_DVD,
                                (u64)n, SCP(list));
    insert();
    if (r != 0) {
        snprintf(p, sizeof(p), "Cobra refused the image (error 0x%08x).", (unsigned)r);
        ui_message("DISC IMAGE", C_RED, p);
        return false;
    }
    sleep(2); /* the system mounts it as it would a disc that was just put in */
    ui_message(
        "DISC IMAGE", C_GREEN,
        "Mounted: the PS3 sees it as the disc in the drive. Start it from the XMB, or browse it as disc:/ here.");
    return true;
}
