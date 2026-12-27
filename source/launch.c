/* Starting other programs: sysProcessExitSpawn2 replaces this one with them, as the XMB would. */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <lv2/process.h>

#include "launch.h"
#include "sfo.h"
#include "ui.h"
#include "vfs.h"

#define GAMES     "/dev_hdd0/game"
#define GAMES_MAX 512

static char target[VFS_PATH_MAX];

typedef struct {
    char title[72], id[32];
} game;

static int by_title(const void *a, const void *b)
{
    return strcasecmp(((const game *)a)->title, ((const game *)b)->title);
}

bool launch_program(const char *path)
{
    char real[VFS_PATH_MAX];
    struct stat st;
    if (!vfs_os_path(path, real, sizeof(real)) || stat(real, &st) != 0) {
        ui_message("LAUNCH", C_RED, "The program can't be found.");
        return false;
    }
    if (!vfs_system_sees(path)) {
        ui_message("LAUNCH", C_YELLOW,
                   "The PS3 can only start programs from the hard disk or a FAT32 drive. Copy it there first.");
        return false;
    }
    snprintf(target, sizeof(target), "%s", real);
    return true;
}

int launch_menu(void)
{
    game *g = calloc(GAMES_MAX, sizeof(game));
    const char **items = calloc(GAMES_MAX, sizeof(char *));
    char (*labels)[112] = calloc(GAMES_MAX, sizeof(*labels));
    int n = 0, ret = LAUNCH_BACK;
    DIR *d = g && items && labels ? opendir(GAMES) : NULL;
    if (d) {
        ui_splash("Reading the installed games...");
        struct dirent *e;
        while (n < GAMES_MAX && (e = readdir(d))) {
            char p[VFS_PATH_MAX];
            struct stat st;
            sfo_file s;
            if (e->d_name[0] == '.' || strlen(e->d_name) >= sizeof(g->id)) continue;
            snprintf(p, sizeof(p), GAMES "/%s/USRDIR/EBOOT.BIN", e->d_name);
            if (stat(p, &st) != 0) continue;
            snprintf(p, sizeof(p), GAMES "/%s/PARAM.SFO", e->d_name);
            snprintf(g[n].id, sizeof(g[n].id), "%s", e->d_name);
            if (sfo_load(&s, p)) {
                sfo_text(&s, "TITLE", g[n].title, sizeof(g[n].title));
                sfo_free(&s);
            }
            if (!g[n].title[0]) snprintf(g[n].title, sizeof(g[n].title), "%s", e->d_name);
            n++;
        }
        closedir(d);
    }
    if (!n) {
        ui_message("LAUNCH", C_YELLOW, "No installed games or programs were found in " GAMES ".");
    } else {
        qsort(g, n, sizeof(game), by_title);
        for (int i = 0; i < n; i++) {
            snprintf(labels[i], sizeof(labels[i]), "%s  (%s)", g[i].title, g[i].id);
            items[i] = labels[i];
        }
        int r = ui_menu_ex("LAUNCH", items, NULL, n, 0, "A Start   B Back");
        if (r == UI_MENU_HOME) ret = LAUNCH_CLOSE;
        if (r >= 0) {
            snprintf(target, sizeof(target), GAMES "/%s/USRDIR/EBOOT.BIN", g[r].id);
            ret = LAUNCH_PICKED;
        }
    }
    free(g);
    free(items);
    free(labels);
    return ret;
}

void launch_now(void)
{
    if (target[0]) sysProcessExitSpawn2(target, NULL, NULL, NULL, 0, 1001, 0x70 /* 1 MB stack */);
}
