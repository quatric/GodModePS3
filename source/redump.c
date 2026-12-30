/* Checks a disc image against Redump's lists of known-good dumps (redump.info), after GodModeWii's check. The list of a
 * system is downloaded once, kept zipped in GodModePS3/redump/, and searched for an image of this size and SHA-1. */
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ps3update.h>
#include <gccore.h>
#include <ogc/lwp_watchdog.h>

#include "app.h"
#include "archive.h"
#include "ftp.h"
#include "fsutil.h"
#include "input.h"
#include "ps3tools.h"
#include "redumpdat.h"
#include "sha1.h"
#include "ui.h"
#include "vfs.h"

#define T       "REDUMP"
#define DIR_    GMW_REAL "/redump"
#define DAT_MAX (48u << 20)
#define CHUNK   (1u << 20)

typedef struct {
    const char *slug, *label;
} dat_system;
static const dat_system SYSTEMS[] = {
    {"ps3", "PlayStation 3"},   {"ps2", "PlayStation 2"}, {"bd-video", "Blu-ray video"},
    {"dvd-video", "DVD video"}, {"wii", "Nintendo Wii"},  {"gc", "Nintendo GameCube"},
};
#define N_SYSTEMS (int)(sizeof(SYSTEMS) / sizeof(SYSTEMS[0]))

static int progress(void *ctx, long long done, long long total)
{
    (void)ctx;
    if (total > 0) ui_busy_progress((u64)done, (u64)total);
    ui_busy_tick();
    return input_cancel_held();
}

static u8 *read_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    u8 *b = n > 0 && (size_t)n <= DAT_MAX ? malloc((size_t)n) : NULL;
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) {
        free(b);
        b = NULL;
    }
    fclose(f);
    *len = b ? (size_t)n : 0;
    return b;
}

/* The text of the first file in the zip (consumes zip). */
static char *dat_text(u8 *zip, size_t zl)
{
    archive_t *a = archive_open_memory(zip, zl, "redump.zip");
    if (!a) return NULL;
    char *text = NULL;
    for (int i = 0; i < a->tree.count && !text; i++) {
        const tnode *n = &a->tree.n[i];
        if (n->is_dir || n->size < 64 || n->size > DAT_MAX) continue;
        char *b = calloc(1, (size_t)n->size + 1);
        if (b && a->read(a, n, 0, b, (uint32_t)n->size) == (int32_t)n->size)
            text = b;
        else
            free(b);
    }
    archive_close(a);
    return text;
}

/* The list, from the disk or downloaded. NULL when it can't be had (said on screen). */
static char *list_text(const dat_system *s, bool *cached)
{
    char path[160], url[96];
    size_t zl = 0;
    snprintf(path, sizeof(path), DIR_ "/%s.zip", s->slug);
    u8 *zip = *cached ? read_file(path, &zl) : NULL;
    *cached = zip != NULL;
    if (!zip) {
        if (!ftp_net_start()) return NULL;
        PS3UPDATE_Wait(15000); /* the start-up check */
        snprintf(url, sizeof(url), "https://redump.info/datfile/%s/", s->slug);
        char *d = NULL;
        ui_splash("Downloading Redump's list...");
        ui_busy_begin("Downloading Redump's list (hold B to stop)...");
        int r = PS3UPDATE_Get(url, NULL, NULL, &d, &zl, DAT_MAX, progress, NULL);
        ui_busy_end();
        if (r != 0) {
            ui_message(T, C_RED, "Redump's list couldn't be downloaded from redump.info. Is the network up?");
            return NULL;
        }
        zip = (u8 *)d;
        gmw_mkdir(GMW_REAL);
        gmw_mkdir(DIR_);
        FILE *f = fopen(path, "wb"); /* for next time; it works without */
        if (f) {
            bool ok = fwrite(zip, 1, zl, f) == zl;
            if (fclose(f) != 0 || !ok) remove(path);
        }
    }
    ui_splash("Reading Redump's list...");
    char *xml = dat_text(zip, zl);
    if (!xml || !strstr(xml, "<datafile")) {
        remove(path);
        free(xml);
        ui_message(T, C_RED, "What redump.info sent isn't a list this can read.");
        return NULL;
    }
    return xml;
}

static void check(const dat_system *s, u64 size, const char *sha1)
{
    bool cached = true;
    for (;;) {
        char *xml = list_text(s, &cached), name[200], m[700];
        if (!xml) return;
        int games = 0, r = redump_lookup(xml, size, sha1, name, sizeof(name), &games);
        free(xml);
        if (r == 1) {
            snprintf(m, sizeof(m), "MATCH: this is Redump's\n\n%s\n\nSHA-1 %s, %llu bytes.", name, sha1,
                     (unsigned long long)size);
            ui_message("REDUMP: VERIFIED", C_GREEN, m);
            return;
        }
        int n =
            snprintf(m, sizeof(m),
                     "No match among Redump's %d %s dumps.\n\nThe disc may be damaged, the image changed, decrypted or "
                     "trimmed, or it is a disc Redump hasn't added yet.\n\nSHA-1 %s",
                     games, s->label, sha1);
        if (!cached) {
            ui_message(T, C_YELLOW, m);
            return;
        }
        snprintf(m + n, sizeof(m) - n, "\n\nThis was the saved list. Download the latest one and check again?");
        if (!ui_confirm(T, C_YELLOW, m)) return;
        cached = false;
    }
}

void redump_offer(bool ps3, u64 size, const char *sha1)
{
    if (ps3) {
        if (ui_confirm(T, C_CYAN,
                       "Check this dump against Redump's list of known-good dumps (redump.info)?\n\nThe list is "
                       "downloaded once and kept on the hard disk."))
            check(&SYSTEMS[0], size, sha1);
        return;
    }
    const char *items[N_SYSTEMS + 1];
    for (int i = 1; i < N_SYSTEMS; i++)
        items[i - 1] = SYSTEMS[i].label;
    items[N_SYSTEMS - 1] = "Don't check it";
    int r = ui_menu("CHECK WITH REDUMP: WHAT DISC IS IT?", items, NULL, N_SYSTEMS, 0);
    if (r >= 0 && r < N_SYSTEMS - 1) check(&SYSTEMS[r + 1], size, sha1);
}

void redump_check_file(const char *path)
{
    const char *items[N_SYSTEMS];
    for (int i = 0; i < N_SYSTEMS; i++)
        items[i] = SYSTEMS[i].label;
    int r = ui_menu("CHECK WITH REDUMP: WHAT DISC IS IT?", items, NULL, N_SYSTEMS, 0);
    if (r < 0) return;
    vfs_file f;
    if (!vfs_open_read(&f, path)) {
        ui_message(T, C_RED, "The image can't be opened.");
        return;
    }
    u8 *buf = memalign(128, CHUNK), h[20];
    if (!buf) {
        vfs_close(&f);
        ui_message(T, C_RED, "Out of memory.");
        return;
    }
    u64 at = 0;
    sha1_t c;
    bool ok = true;
    sha1_init(&c);
    ui_busy_begin("Working out the SHA-1 (hold B to stop)...");
    while (ok && at < f.size) {
        u32 n = f.size - at < CHUNK ? (u32)(f.size - at) : CHUNK;
        if (vfs_read(&f, buf, n) != (s32)n) break;
        sha1_update(&c, buf, n);
        at += n;
        ui_busy_progress(at, f.size);
        ui_busy_tick();
        if (g_quit_request || input_cancel_held()) ok = false;
    }
    u64 size = f.size;
    vfs_close(&f);
    ui_busy_end();
    free(buf);
    if (!ok) return;
    if (at != size) {
        ui_message(T, C_RED, "The image can't be read to its end.");
        return;
    }
    char hex[41];
    sha1_final(&c, h);
    for (int i = 0; i < 20; i++)
        sprintf(hex + i * 2, "%02x", h[i]);
    check(&SYSTEMS[r], size, hex);
}
