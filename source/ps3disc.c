/* The disc in the drive onto the hard disk or a USB drive: its files, as backup managers keep PS3 games, or an image
 * of its sectors, with its MD5. */
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mbedtls/md5.h>

#include "app.h"
#include "input.h"
#include "ops.h"
#include "ps3tools.h"
#include "sfo.h"
#include "ui.h"
#include "fsutil.h"
#include "sha1.h"
#include "vfs.h"

#define T        "DUMP DISC"
#define CHUNK    (1024 * 1024)
#define FAT_PART 0xFFFF0000ULL /* under 4 GiB, whole sectors */

typedef struct {
    char id[16], title[64];
    bool ps3;
} disc_info;

static void safe_name(char *s)
{
    for (; *s; s++)
        if (strchr("/\\:*?\"<>|", *s) || (unsigned char)*s < 32 || (unsigned char)*s > 126) *s = '_';
}

static void identify(disc_info *d)
{
    char real[VFS_PATH_MAX];
    sfo_file s;
    memset(d, 0, sizeof(*d));
    if (vfs_os_path("disc:/PS3_GAME/PARAM.SFO", real, sizeof(real)) && sfo_load(&s, real)) {
        sfo_text(&s, "TITLE_ID", d->id, sizeof(d->id));
        sfo_text(&s, "TITLE", d->title, sizeof(d->title));
        sfo_free(&s);
        d->ps3 = true;
    }
    safe_name(d->id);
    ui_ascii(d->title, sizeof(d->title), d->title);
    safe_name(d->title);
    if (!d->title[0]) snprintf(d->title, sizeof(d->title), "Disc");
}

typedef struct {
    int image;  /* 0: the files, 1: a sector image */
    int target; /* 0: ask, 1: hard disk, 2: the first USB drive that can be written */
    int strict; /* stop at a sector that can't be read */
} preset;
static const preset *quick; /* the quick action that is running */

static int pick_drive(u64 need)
{
    if (quick && quick->target) {
        for (int i = quick->target == 1 ? DEV_HDD0 : DEV_USB0;
             i < (quick->target == 1 ? DEV_HDD0 + 1 : DEV_USB0 + USB_SLOTS); i++) {
            if (!g_devs[i].mounted || g_devs[i].readonly) continue;
            vfs_update_space(i);
            if (!g_devs[i].space_known || g_devs[i].free >= need) return i;
        }
        ui_message(T, C_RED, "The drive this quick action saves to isn't there, or hasn't enough room.");
        return -1;
    }
    const char *items[DEV_COUNT];
    char text[DEV_COUNT][80], sz[24], nd[24], msg[160];
    int dev[DEV_COUNT], n = 0;
    ui_fmt_size(nd, sizeof(nd), need);
    for (int i = 0; i < DEV_DISC; i++) {
        if (!g_devs[i].mounted || g_devs[i].readonly) continue;
        vfs_update_space(i);
        ui_fmt_size(sz, sizeof(sz), g_devs[i].free);
        snprintf(text[n], sizeof(text[n]), "%s  (%s free)", g_devs[i].name, g_devs[i].space_known ? sz : "?");
        items[n] = text[n];
        dev[n++] = i;
    }
    int r = ui_menu("SAVE THE DUMP ON", items, NULL, n, 0);
    if (r < 0) return -1;
    if (need && g_devs[dev[r]].space_known && g_devs[dev[r]].free < need) {
        snprintf(msg, sizeof(msg), "This disc needs %s, which isn't free on %s.", nd, g_devs[dev[r]].name);
        ui_message(T, C_RED, msg);
        return -1;
    }
    return dev[r];
}

static void dump_files(const disc_info *d)
{
    u64 bytes = 0;
    u32 files = 0, dirs = 0;
    ui_splash("Measuring the disc...");
    ops_tree_info("disc:/", &bytes, &files, &dirs);
    int dev = pick_drive(bytes);
    if (dev < 0) return;
    char dir[VFS_PATH_MAX];
    snprintf(dir, sizeof(dir), "%sGAMES", g_devs[dev].root);
    vfs_mkdir(dir);
    snprintf(dir, sizeof(dir), "%sGAMES/%s%s%s", g_devs[dev].root, d->id, d->id[0] ? "-" : "", d->title);
    if (vfs_exists(dir) && !ui_confirm(T, C_YELLOW, "This disc's folder is there already. Copy over it?")) return;
    vfs_mkdir(dir);
    vfs_entry *e;
    int n;
    if (!vfs_list("disc:/", &e, &n)) {
        ui_message(T, C_RED, "The disc can't be read.");
        return;
    }
    char **src = calloc(n, sizeof(char *)), **dst = calloc(n, sizeof(char *));
    int k = 0;
    for (int i = 0; src && dst && i < n; i++) {
        char p[VFS_PATH_MAX];
        if (vfs_join(p, sizeof(p), "disc:/", e[i].name) && (src[k] = strdup(p))) dst[k++] = dir;
    }
    if (k && ops_copy_each(src, dst, k, "Copying the disc...")) ui_message(T, C_GREEN, dir);
    for (int i = 0; i < k; i++)
        free(src[i]);
    free(src);
    free(dst);
    free(e);
}

static void dump_image(const disc_info *d)
{
    u64 size = vfs_usb_raw_size(RAW_DISC);
    if (!size) {
        ui_message(T, C_RED,
                   "The drive's sectors can't be read. That needs custom firmware or HEN, and a disc in the drive.");
        return;
    }
    if (d->ps3 && !quick &&
        !ui_confirm(T, C_YELLOW,
                    "A PS3 game disc's sectors are encrypted with the disc's own key, so this image may need "
                    "that key before anything can use it. To play or keep the game, copy its files instead.\n\n"
                    "Make the sector image anyway?"))
        return;
    int dev = pick_drive(size);
    if (dev < 0) return;
    char base[VFS_PATH_MAX], out[VFS_PATH_MAX + 8], err[160] = "";
    snprintf(base, sizeof(base), "%sGAMES", g_devs[dev].root);
    vfs_mkdir(base);
    snprintf(base, sizeof(base), "%sGAMES/%s%s%s.iso", g_devs[dev].root, d->id, d->id[0] ? "-" : "", d->title);
    bool split = g_devs[dev].fat && size > FAT_PART;
    snprintf(out, sizeof(out), "%s%s", base, split ? ".0" : "");
    if (vfs_exists(out) && !ui_confirm(T, C_YELLOW, "An image of this name is there already. Replace it?")) return;

    u8 *buf = memalign(128, CHUNK);
    vfs_file f;
    mbedtls_md5_context md;
    mbedtls_md5_init(&md);
    mbedtls_md5_starts(&md);
    sha1_t sh;
    sha1_init(&sh);
    u64 at = 0, bad = 0;
    int part = 0;
    bool ok = buf && vfs_open_write(&f, out), open = ok, stopped = false;
    if (!ok) snprintf(err, sizeof(err), "The image can't be created.");
    if (ok) vfs_unbuffered(&f);
    ui_busy_begin("Dumping the disc (hold B to stop)...");
    while (ok && at < size) {
        u64 room = split ? FAT_PART - at % FAT_PART : size - at;
        u32 n = CHUNK;
        if (n > size - at) n = (u32)(size - at);
        if (n > room) n = (u32)room;
        if (split && at && at % FAT_PART == 0) {
            open = false;
            snprintf(out, sizeof(out), "%s.%d", base, ++part);
            if (!vfs_close_checked(&f) || !(open = vfs_open_write(&f, out))) {
                ok = false;
                snprintf(err, sizeof(err), "The drive can't be written.");
                break;
            }
            vfs_unbuffered(&f);
        }
        if (!vfs_usb_raw_read(RAW_DISC, at, buf, n)) { /* sector by sector, zeros for what can't be read */
            for (u32 o = 0; o < n; o += 2048)
                if (!vfs_usb_raw_read(RAW_DISC, at + o, buf + o, 2048)) {
                    memset(buf + o, 0, 2048);
                    bad++;
                    ui_busy_tick();
                    if (input_cancel_held()) break;
                }
        }
        if (vfs_write(&f, buf, n) != (s32)n) {
            ok = false;
            snprintf(err, sizeof(err), "The drive can't be written, or is full.");
            break;
        }
        if (bad && quick && quick->strict) {
            ok = false;
            snprintf(err, sizeof(err),
                     "Stopped at a sector that can't be read, as this quick action asks. The unfinished "
                     "image was deleted.");
            break;
        }
        mbedtls_md5_update(&md, buf, n);
        sha1_update(&sh, buf, n);
        at += n;
        ui_busy_progress(at, size);
        ui_busy_tick();
        if (g_quit_request || input_cancel_held()) stopped = true, ok = false;
    }
    if (open && !vfs_close_checked(&f)) ok = false;
    ui_busy_end();
    free(buf);
    if (!ok) { /* half an image is no use: take it away again */
        for (int i = part; i >= 0; i--) {
            int len = split ? snprintf(out, sizeof(out), "%s.%d", base, i) : snprintf(out, sizeof(out), "%s", base);
            if (len > 0 && (size_t)len < sizeof(out)) vfs_remove(out, false);
        }
        ui_message(T, stopped ? C_YELLOW : C_RED,
                   stopped  ? "Stopped. The unfinished image was deleted."
                   : err[0] ? err
                            : "The image couldn't be saved.");
        return;
    }
    u8 h[16];
    char hex[33], msg[VFS_PATH_MAX + 200];
    mbedtls_md5_finish(&md, h);
    for (int i = 0; i < 16; i++)
        sprintf(hex + i * 2, "%02x", h[i]);
    snprintf(out, sizeof(out), "%s.md5", base);
    if (vfs_open_write(&f, out)) {
        int n = snprintf(msg, sizeof(msg), "%s  %s\n", hex, vfs_basename(base));
        if (n > 0) vfs_write(&f, msg, (u32)((size_t)n < sizeof(msg) ? (size_t)n : sizeof(msg) - 1));
        vfs_close(&f);
    }
    snprintf(msg, sizeof(msg), "Saved as %s%s\n\nMD5 %s\nUnreadable sectors: %llu%s", base, split ? ".0, .1 ..." : "",
             hex, (unsigned long long)bad, bad ? " (filled with zeros: clean the disc and try again)" : "");
    ui_message("DUMPED", bad ? C_YELLOW : C_GREEN, msg);
    if (bad) return;
    u8 s[20];
    char sx[41];
    sha1_final(&sh, s);
    for (int i = 0; i < 20; i++)
        sprintf(sx + i * 2, "%02x", s[i]);
    redump_offer(d->ps3, size, sx);
}

static bool have_disc(void)
{
    if (g_devs[DEV_DISC].mounted || vfs_usb_raw_size(RAW_DISC)) return true;
    ui_message(T, C_YELLOW, "There's no disc in the drive. Put one in, then use \"Remount drives\".");
    return false;
}

void ps3disc_menu(void)
{
    if (!have_disc()) return;
    disc_info d;
    char title[100];
    identify(&d);
    snprintf(title, sizeof(title), "%s: %.60s", d.ps3 ? "PS3 DISC" : "DISC", d.title);
    const char *items[] = {"Copy its files (GAMES folder: playable with backup managers)",
                           "Sector image (.iso) with its MD5"};
    bool en[] = {g_devs[DEV_DISC].mounted, true};
    int r = ui_menu(title, items, en, 2, 0);
    if (r == 0 && en[0]) dump_files(&d);
    if (r == 1) dump_image(&d);
}

/* ---------------------------------------------------------------- quick actions, after GodModeWii's */

#define QT    "QUICK ACTIONS"
#define QFILE GMW_REAL "/quick_actions.txt"
#define MAXQ  10

static preset qa[MAXQ];
static int nqa = -1; /* -1: not read yet */

static void quick_load(void)
{
    nqa = 0;
    FILE *f = fopen(QFILE, "r");
    if (!f) {
        qa[nqa++] = (preset){0, 1, 0};
        qa[nqa++] = (preset){1, 2, 0};
        return;
    }
    char line[64];
    preset p;
    while (nqa < MAXQ && fgets(line, sizeof(line), f))
        if (sscanf(line, "dump %d %d %d", &p.image, &p.target, &p.strict) == 3 && p.image >= 0 && p.image <= 1 &&
            p.target >= 0 && p.target <= 2)
            qa[nqa++] = p;
    fclose(f);
}

static void quick_save(void)
{
    gmw_mkdir(GMW_REAL);
    FILE *f = fopen(QFILE, "w");
    bool ok = f != NULL;
    for (int i = 0; f && i < nqa; i++)
        fprintf(f, "dump %d %d %d\n", qa[i].image, qa[i].target, qa[i].strict);
    if (f && fclose(f) != 0) ok = false;
    if (!ok) ui_message(QT, C_RED, "The list couldn't be saved on the hard disk.");
}

static bool quick_setup(preset *p)
{
    const char *w[] = {"The disc's files", "A sector image (.iso)"};
    int r = ui_menu("DUMP WHAT?", w, NULL, 2, p->image);
    if (r < 0) return false;
    p->image = r;
    const char *t[] = {"Ask each time", "The hard disk", "The first USB drive that can be written"};
    if ((r = ui_menu("SAVE IT ON", t, NULL, 3, p->target)) < 0) return false;
    p->target = r;
    p->strict = 0;
    if (!p->image) return true;
    const char *b[] = {"Fill them with zeros and go on", "Stop the dump there"};
    if ((r = ui_menu("SECTORS THAT CAN'T BE READ", b, NULL, 2, 0)) < 0) return false;
    p->strict = r;
    return true;
}

static void quick_run(const preset *p)
{
    if (!have_disc()) return;
    if (!p->image && !g_devs[DEV_DISC].mounted) {
        ui_message(QT, C_YELLOW, "This disc has no files the system can read. A sector image may still work.");
        return;
    }
    disc_info d;
    identify(&d);
    quick = p;
    if (p->image)
        dump_image(&d);
    else
        dump_files(&d);
    quick = NULL;
}

void ps3disc_quick(void)
{
    static const char *const where[] = {"ask where", "to the hard disk", "to USB"};
    if (nqa < 0) quick_load();
    int sel = 0;
    for (;;) {
        char text[MAXQ][90];
        const char *items[MAXQ + 2];
        bool en[MAXQ + 2];
        int n = 0;
        for (; n < nqa; n++) {
            snprintf(text[n], sizeof(text[n]), "Dump %s, %s%s", qa[n].image ? "a sector image" : "the files",
                     where[qa[n].target], qa[n].strict ? ", stop at a bad sector" : "");
            items[n] = text[n];
            en[n] = true;
        }
        items[n] = "Add a quick action...";
        en[n++] = nqa < MAXQ;
        items[n] = "Remove one...";
        en[n++] = nqa > 0;
        int r = ui_menu(QT, items, en, n, sel);
        if (r < 0) return;
        sel = r;
        if (r < nqa) {
            quick_run(&qa[r]);
        } else if (r == nqa) {
            preset p = {0, 0, 0};
            if (nqa < MAXQ && quick_setup(&p)) {
                qa[nqa++] = p;
                quick_save();
            }
        } else if ((r = ui_menu("REMOVE WHICH?", items, NULL, nqa, 0)) >= 0) {
            for (nqa--; r < nqa; r++)
                qa[r] = qa[r + 1];
            quick_save();
        }
    }
}
