/* PS3 packages: what one holds, and handing it to the system's installer. The XMB queue's files are laid out as
 * IRISMAN (aldostools, Estwald, D_Skywalk; GPL-3.0) writes them. */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "archive.h"
#include "ops.h"
#include "pkgfmt.h"
#include "ps3tools.h"
#include "ui.h"
#include "vfs.h"

#define QUEUE   "hdd0:/vsh/game_pkg"
#define PKG_MAX 200

static bool read_info(const char *path, pkg_info *out)
{
    u8 h[PKG_HEADER];
    vfs_file f;
    if (!vfs_open_read(&f, path)) return false;
    bool ok = vfs_read(&f, h, sizeof(h)) == (s32)sizeof(h) && pkg_parse(h, f.size, out);
    vfs_close(&f);
    return ok;
}

static bool write_file(const char *dir, const char *name, const void *d, u32 n)
{
    char p[VFS_PATH_MAX];
    vfs_file f;
    if (!vfs_join(p, sizeof(p), dir, name) || !vfs_open_write(&f, p)) return false;
    bool ok = !n || vfs_write(&f, d, n) == (s32)n;
    return vfs_close_checked(&f) && ok;
}

/* An "Install" bubble on the XMB (Game column), as if the package had been downloaded. */
static bool queue(const char *path)
{
    char dir[VFS_PATH_MAX], icon[VFS_PATH_MAX];
    const char *name = vfs_basename(path);
    int i = 0;
    vfs_mkdir("hdd0:/vsh");
    vfs_mkdir(QUEUE);
    for (; i < 100; i++) {
        snprintf(dir, sizeof(dir), QUEUE "/%d", 80000000 + i);
        if (!vfs_exists(dir)) break;
    }
    u64 size;
    if (i == 100 || !vfs_stat(path, NULL, &size) || !vfs_mkdir(dir)) return false;

    char *src = (char *)path, *dst = dir;
    bool ok = ops_copy_each(&src, &dst, 1, "Queueing the package...");
    u8 pdb[1600];
    snprintf(icon, sizeof(icon), "/dev_hdd0/vsh/game_pkg/%d/ICON_FILE", 80000000 + i);
    for (int k = 0; k < 2 && ok; k++) {
        int n = pkg_queue_file(pdb, sizeof(pdb), name, icon, size, k == 1);
        ok = n > 0 && write_file(dir, k ? "d1.pdb" : "d0.pdb", pdb, (u32)n);
    }
    ok = ok && write_file(dir, "f0.pdb", NULL, 0);
    /* the bubble's picture: this program's own */
    FILE *f = ok ? fopen("/dev_hdd0/game/GMPS30000/ICON0.PNG", "rb") : NULL;
    if (f) {
        u8 *png = malloc(0x10000);
        size_t got = png ? fread(png, 1, 0x10000, f) : 0;
        if (got) write_file(dir, "ICON_FILE", png, (u32)got);
        free(png);
        fclose(f);
    }
    if (!ok) { /* never leave half an entry: the XMB reads this folder when it starts */
        char *d = dir;
        ops_delete(&d, 1);
    }
    return ok;
}

static bool to_packages(char **paths, int n)
{
    vfs_mkdir("hdd0:/packages");
    char *dst[PKG_MAX];
    for (int i = 0; i < n; i++)
        dst[i] = "hdd0:/packages";
    return ops_copy_each(paths, dst, n, "Copying to /dev_hdd0/packages...");
}

void ps3pkg_install(char **paths, int n)
{
    char *good[PKG_MAX], msg[700], sz[24];
    pkg_info pi;
    int k = 0;
    for (int i = 0; i < n && k < PKG_MAX; i++)
        if (arc_name_has_ext(paths[i], ".pkg") && read_info(paths[i], &pi)) good[k++] = paths[i];
    if (!k) {
        ui_message("INSTALL PACKAGE", C_RED, "This isn't a PS3 package, or it is cut short.");
        return;
    }
    if (k == 1) {
        read_info(good[0], &pi);
        ui_fmt_size(sz, sizeof(sz), pi.size);
        snprintf(msg, sizeof(msg), "%.120s\n\nContent ID: %s\nTitle ID: %s\nFor: %s   %s\nSize: %s, %u items",
                 vfs_basename(good[0]), pi.content_id, pi.title_id, pi.type == 2 ? "PSP / Vita" : "PS3",
                 pi.retail ? "Retail signed" : "Debug (needs custom firmware or HEN)", sz, (unsigned)pi.items);
        ui_message("PACKAGE", C_CYAN, msg);
    }
    const char *how[] = {"Copy to the XMB's Package Manager (/dev_hdd0/packages)",
                         "Queue as an install icon on the XMB"};
    int r = ui_menu(k == 1 ? "INSTALL PACKAGE" : "INSTALL PACKAGES", how, NULL, 2, 0);
    if (r == 0) {
        if (to_packages(good, k))
            ui_message(
                "INSTALL PACKAGE", C_GREEN,
                "Ready. On the XMB, open Game > Package Manager > Install Package Files > PS3 System Storage.\n\n"
                "Delete it from hdd0:/packages once it is installed.");
    } else if (r == 1) {
        int ok = 0;
        for (int i = 0; i < k; i++)
            ok += queue(good[i]);
        snprintf(msg, sizeof(msg),
                 "%d of %d queued. They appear in the XMB's Game column after the PS3 restarts (HOME > Exit / power).",
                 ok, k);
        ui_message("INSTALL PACKAGE", ok == k ? C_GREEN : C_RED, msg);
    }
}

void ps3pkg_menu(void)
{
    static const char *const in[] = {"", "packages", "PKG", "pkg"};
    char *found[PKG_MAX];
    const char *items[PKG_MAX + 1];
    int n = 0;
    ui_splash("Looking for packages...");
    for (int d = 0; d < DEV_DISC; d++) {
        if (!g_devs[d].mounted) continue;
        for (unsigned k = 0; k < 4; k++) {
            char dir[VFS_PATH_MAX], p[VFS_PATH_MAX];
            vfs_entry *e;
            int c;
            snprintf(dir, sizeof(dir), "%s%s", g_devs[d].root, in[k]);
            if ((k == 3 && g_devs[d].fat) || !vfs_list_visible(dir, &e, &c)) continue; /* FAT: "pkg" is "PKG" */
            for (int i = 0; i < c && n < PKG_MAX; i++)
                if (!e[i].is_dir && arc_name_has_ext(e[i].name, ".pkg") && vfs_join(p, sizeof(p), dir, e[i].name))
                    if ((found[n] = strdup(p))) n++;
            free(e);
        }
    }
    if (!n) {
        ui_message(
            "INSTALL PACKAGES", C_YELLOW,
            "No packages found. They are looked for at the top of each drive and in its packages and PKG folders; "
            "anywhere else, open the .pkg in the file browser.");
        return;
    }
    items[0] = "All of these";
    for (int i = 0; i < n; i++)
        items[i + 1] = found[i];
    int r = ui_menu("INSTALL WHICH PACKAGE?", items, NULL, n + 1, 1);
    if (r == 0)
        ps3pkg_install(found, n);
    else if (r > 0)
        ps3pkg_install(&found[r - 1], 1);
    for (int i = 0; i < n; i++)
        free(found[i]);
}
