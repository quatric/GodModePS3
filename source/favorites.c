/*
 * Favourite programs: EBOOT.BIN and .self files kept as shortcuts in the HOME menu. One path a line in
 * hdd0:/GodModePS3/favorites.txt.
 */
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "favorites.h"
#include "sfo.h"
#include "vfs.h"

#define SETTING GMW_REAL "/favorites.txt"

static char favs[FAV_MAX][VFS_PATH_MAX];
static char names[FAV_MAX][64];
static int nfav = -1; /* -1: not read yet */

static bool ends(const char *s, const char *ext)
{
    size_t a = strlen(s), b = strlen(ext);
    return a >= b && !strcasecmp(s + a - b, ext);
}

/* The title in the PARAM.SFO above USRDIR, else the file's name. */
static void name_of(const char *prog, char *out, size_t n)
{
    char dir[VFS_PATH_MAX], up[VFS_PATH_MAX], sfo[VFS_PATH_MAX], real[VFS_PATH_MAX];
    sfo_file s;
    snprintf(out, n, "%s", vfs_basename(prog));
    if (!vfs_parent(prog, dir, sizeof(dir)) || !vfs_parent(dir, up, sizeof(up))) return;
    if (!vfs_join(sfo, sizeof(sfo), up, "PARAM.SFO") || !vfs_os_path(sfo, real, sizeof(real)) || !sfo_load(&s, real))
        return;
    char t[64];
    sfo_text(&s, "TITLE", t, sizeof(t));
    if (t[0]) snprintf(out, n, "%s", t);
    sfo_free(&s);
}

static void load(void)
{
    nfav = 0;
    FILE *f = fopen(SETTING, "r");
    if (!f) return;
    char line[VFS_PATH_MAX];
    while (nfav < FAV_MAX && fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (!line[0]) continue;
        snprintf(favs[nfav], VFS_PATH_MAX, "%s", line);
        name_of(line, names[nfav], sizeof(names[nfav]));
        nfav++;
    }
    fclose(f);
}

static bool save(void)
{
    gmw_mkdir(GMW_REAL);
    if (!nfav) return remove(SETTING) == 0 || access(SETTING, F_OK) != 0;
    FILE *f = fopen(SETTING, "w");
    if (!f) return false;
    for (int i = 0; i < nfav; i++)
        fprintf(f, "%s\n", favs[i]);
    return fclose(f) == 0;
}

static bool runnable(const char *p)
{
    return !strcasecmp(vfs_basename(p), "EBOOT.BIN") || ends(p, ".self");
}

bool fav_program(const char *path, char *prog, size_t n)
{
    bool is_dir;
    if (strncasecmp(path, "hdd0:/", 6) || vfs_is_archive(path) || !vfs_stat(path, &is_dir, NULL)) return false;
    if (!is_dir) {
        if (!runnable(path)) return false;
        snprintf(prog, n, "%s", path);
        return true;
    }
    /* an installed program's folder, or its USRDIR, or any folder with a program in it */
    if (snprintf(prog, n, "%s/USRDIR/EBOOT.BIN", path) < (int)n && vfs_exists(prog)) return true;
    vfs_entry *e = NULL;
    int cnt = 0, pick = -1;
    if (!vfs_list(path, &e, &cnt)) return false;
    for (int i = 0; i < cnt; i++) {
        if (e[i].is_dir || !runnable(e[i].name)) continue;
        size_t bl = strlen(vfs_basename(path));
        if (!strncasecmp(e[i].name, vfs_basename(path), bl) && e[i].name[bl] == '.') {
            pick = i;
            break;
        }
        if (pick < 0) pick = i;
    }
    bool ok = pick >= 0 && vfs_join(prog, n, path, e[pick].name);
    free(e);
    return ok;
}

void fav_reload(void)
{
    nfav = -1;
}

int fav_count(void)
{
    if (nfav < 0) load();
    return nfav;
}

const char *fav_path(int i)
{
    return i >= 0 && i < fav_count() ? favs[i] : "";
}
const char *fav_name(int i)
{
    return i >= 0 && i < fav_count() ? names[i] : "";
}

int fav_find(const char *prog)
{
    for (int i = 0; i < fav_count(); i++)
        if (!strcasecmp(favs[i], prog)) return i;
    return -1;
}

bool fav_add(const char *prog)
{
    if (fav_find(prog) >= 0) return true;
    if (fav_count() >= FAV_MAX) return false;
    snprintf(favs[nfav], VFS_PATH_MAX, "%s", prog);
    name_of(prog, names[nfav], sizeof(names[nfav]));
    nfav++;
    return save();
}

bool fav_remove(int i)
{
    if (i < 0 || i >= fav_count()) return false;
    for (int k = i; k < nfav - 1; k++) {
        memcpy(favs[k], favs[k + 1], VFS_PATH_MAX);
        memcpy(names[k], names[k + 1], sizeof(names[k]));
    }
    nfav--;
    return save();
}
