/* PS3 save data: backed up to a USB drive in the layout the XMB reads (PS3/SAVEDATA), put back for any user, and
 * signed for this console and user (ps3/ps3sign.c). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "ops.h"
#include "ps3sign.h"
#include "ps3tools.h"
#include "sfo.h"
#include "ui.h"
#include "vfs.h"

#define T          "SAVE DATA"
#define SAVES_MAX  600
#define USERS_MAX  32
#define NO_ACCOUNT "0000000000000000"

typedef struct {
    char name[72], title[96], detail[96], account[17];
    u32 user;
    bool locked;
} save;

typedef struct {
    char dir[64], label[96], name[40];
    u32 id; /* 0: a drive */
} place;

static int by_title(const void *a, const void *b)
{
    int c = strcasecmp(((const save *)a)->title, ((const save *)b)->title);
    return c ? c : strcmp(((const save *)a)->name, ((const save *)b)->name);
}

static int users(place *out)
{
    vfs_entry *e;
    int n, k = 0;
    if (!vfs_list("hdd0:/home", &e, &n)) return 0;
    for (int i = 0; i < n && k < USERS_MAX; i++) {
        if (!e[i].is_dir || strlen(e[i].name) != 8 || strspn(e[i].name, "0123456789") != 8) continue;
        char p[VFS_PATH_MAX];
        vfs_file f;
        place *u = &out[k++];
        memset(u, 0, sizeof(*u));
        u->id = (u32)atoi(e[i].name);
        snprintf(u->dir, sizeof(u->dir), "hdd0:/home/%.8s/savedata", e[i].name);
        snprintf(p, sizeof(p), "hdd0:/home/%.8s/localusername", e[i].name);
        if (vfs_open_read(&f, p)) {
            s32 l = vfs_read(&f, u->name, sizeof(u->name) - 1);
            u->name[l > 0 ? l : 0] = '\0';
            vfs_close(&f);
        }
        if (!u->name[0]) snprintf(u->name, sizeof(u->name), "User %u", (unsigned)u->id);
        snprintf(u->label, sizeof(u->label), "%s  (hard disk, user %u)", u->name, (unsigned)u->id);
    }
    free(e);
    return k;
}

static int drives(place *out)
{
    int k = 0;
    for (int d = DEV_USB0; d <= DEV_CF; d++) {
        if (!g_devs[d].mounted || g_devs[d].readonly) continue;
        memset(&out[k], 0, sizeof(out[k]));
        snprintf(out[k].dir, sizeof(out[k].dir), "%sPS3/SAVEDATA", g_devs[d].root);
        snprintf(out[k].name, sizeof(out[k].name), "%s", g_devs[d].name);
        snprintf(out[k].label, sizeof(out[k].label), "%s  (PS3/SAVEDATA)", g_devs[d].name);
        k++;
    }
    return k;
}

static int saves_in(const char *dir, save *out)
{
    vfs_entry *e;
    int n, k = 0;
    if (!vfs_list(dir, &e, &n)) return 0;
    for (int i = 0; i < n && k < SAVES_MAX; i++) {
        char p[VFS_PATH_MAX], real[VFS_PATH_MAX];
        sfo_file s;
        if (!e[i].is_dir || strlen(e[i].name) >= sizeof(out->name)) continue;
        if (snprintf(p, sizeof(p), "%s/%s/PARAM.SFO", dir, e[i].name) >= (int)sizeof(p)) continue;
        if (!vfs_os_path(p, real, sizeof(real)) || !sfo_load(&s, real)) continue;
        save *v = &out[k++];
        memset(v, 0, sizeof(*v));
        snprintf(v->name, sizeof(v->name), "%.*s", (int)sizeof(v->name) - 1, e[i].name);
        sfo_text(&s, "TITLE", v->title, sizeof(v->title));
        sfo_text(&s, "SUB_TITLE", v->detail, sizeof(v->detail));
        v->locked = (sfo_int(&s, "ATTRIBUTE", 0) & 1) != 0;
        sign_owner(&s, &v->user, v->account);
        sfo_free(&s);
    }
    free(e);
    qsort(out, k, sizeof(save), by_title);
    return k;
}

static int pick(const char *title, const place *p, int n)
{
    const char *items[USERS_MAX + 16];
    for (int i = 0; i < n; i++)
        items[i] = p[i].label;
    return n == 1 ? 0 : ui_menu(title, items, NULL, n, 0);
}

/* The PSN account a user's own saves carry: the one most of them have. */
static void account_of(const place *user, char out[17])
{
    save *s = calloc(SAVES_MAX, sizeof(save));
    int n = s ? saves_in(user->dir, s) : 0, best = 0;
    strcpy(out, NO_ACCOUNT);
    for (int i = 0; i < n; i++) {
        int c = 0;
        if (s[i].user != user->id || !s[i].account[0] || !strcmp(s[i].account, NO_ACCOUNT)) continue;
        for (int j = 0; j < n; j++)
            c += s[j].user == user->id && !strcmp(s[j].account, s[i].account);
        if (c > best) best = c, strcpy(out, s[i].account);
    }
    free(s);
}

static void sign(const char *dir, const place *user, bool unlock)
{
    sign_ids ids;
    char real[VFS_PATH_MAX], account[17];
    if (!sign_console(&ids)) {
        ui_message(T, C_RED,
                   "This console's firmware doesn't let programs sign saves (custom firmware or HEN is needed).");
        return;
    }
    if (!vfs_os_path(dir, real, sizeof(real))) return;
    ui_splash("Signing the save...");
    account_of(user, account);
    int r = sign_save(real, &ids, user->id, account, unlock);
    memset(&ids, 0, sizeof(ids));
    static const char *const said[] = {
        "The save now belongs to this console and user.",
        "The save was signed, but its game uses a key of its own that isn't known here, so the game may refuse it.",
        "This save has no readable PARAM.SFO.",
        "This save has no PARAM.PFD, so it isn't signed at all.",
        "This save's PARAM.PFD is damaged.",
        "The save couldn't be signed. Restore it from its backup.",
    };
    ui_message(T, r == SIGN_OK ? C_GREEN : r == SIGN_MAYBE ? C_YELLOW : C_RED, said[r]);
}

/* Copies saves into another place, asking once before any are replaced. */
static bool copy_saves(const place *from, const save *s, int n, const place *to)
{
    char p[VFS_PATH_MAX], msg[200];
    int there = 0;
    for (int i = 0; i < n; i++) {
        snprintf(p, sizeof(p), "%s/%s", to->dir, s[i].name);
        there += vfs_exists(p);
    }
    snprintf(msg, sizeof(msg), "%d of these %d save(s) are on %.60s already. Replace them?", there, n, to->name);
    if (there && !ui_confirm(T, C_YELLOW, msg)) return false;
    if (!to->id) {
        snprintf(p, sizeof(p), "%.*s", (int)(strlen(to->dir) - 9), to->dir); /* ".../PS3" */
        vfs_mkdir(p);
    }
    vfs_mkdir(to->dir);
    char **src = calloc(n, sizeof(char *)), **dst = calloc(n, sizeof(char *));
    int k = 0;
    for (int i = 0; src && dst && i < n; i++) {
        snprintf(p, sizeof(p), "%s/%s", from->dir, s[i].name);
        if ((src[k] = strdup(p))) dst[k++] = (char *)to->dir;
    }
    ops_replace_all(true);
    bool ok = k && ops_copy_each(src, dst, k, "Copying save data...");
    ops_replace_all(false);
    for (int i = 0; i < k; i++)
        free(src[i]);
    free(src);
    free(dst);
    return ok;
}

static void one_save(const place *from, const save *s)
{
    char dir[VFS_PATH_MAX], text[500], to_dir[VFS_PATH_MAX];
    place to[USERS_MAX];
    snprintf(dir, sizeof(dir), "%s/%s", from->dir, s->name);
    for (int at = 0;;) {
        static const char *const items[] = {
            "Details",
            "Back up to a USB drive or card",
            "Copy to a user on this PS3 (and sign it for them)",
            "Sign for a user of this PS3",
            "Remove the copy protection and sign",
            "Delete",
        };
        int r = ui_menu(s->title[0] ? s->title : s->name, (const char **)items, NULL, 6, at), n, k;
        if (r < 0) return;
        at = r;
        switch (r) {
        case 0:
            snprintf(text, sizeof(text),
                     "%s\n%s\n\nFolder: %s\nMade by user: %u\nPSN account on it: %s\nCopy protected: %s", s->title,
                     s->detail, s->name, (unsigned)s->user, strcmp(s->account, NO_ACCOUNT) ? "yes" : "no",
                     s->locked ? "yes" : "no");
            ui_message(T, C_CYAN, text);
            break;
        case 1:
            if (!(n = drives(to))) {
                ui_message(T, C_YELLOW, "No USB drive or card is connected.");
                break;
            }
            if ((k = pick("BACK UP TO", to, n)) >= 0 && copy_saves(from, s, 1, &to[k]))
                ui_message(T, C_GREEN, "Backed up.");
            break;
        case 2:
            n = users(to);
            if (n && (k = pick("COPY TO", to, n)) >= 0) {
                if (from->id != to[k].id && !copy_saves(from, s, 1, &to[k])) break;
                if (snprintf(to_dir, sizeof(to_dir), "%s/%s", to[k].dir, s->name) >= (int)sizeof(to_dir)) break;
                sign(to_dir, &to[k], false);
            }
            break;
        case 3:
        case 4:
            n = users(to);
            if (n && (k = pick("SIGN FOR", to, n)) >= 0 &&
                ui_confirm(T, C_YELLOW,
                           "This changes the save itself. Is there a backup of it, in case its game refuses it?"))
                sign(dir, &to[k], r == 4);
            break;
        case 5: {
            char *d = dir;
            if (ui_confirm(T, C_RED, "Delete this save? It can't be undone.") && ops_delete(&d, 1)) return;
            break;
        }
        }
    }
}

static void browse(const place *from)
{
    save *s = calloc(SAVES_MAX, sizeof(save));
    char (*labels)[128] = calloc(SAVES_MAX, sizeof(*labels));
    const char **items = calloc(SAVES_MAX + 1, sizeof(char *));
    int at = 0;
    while (s && labels && items) {
        ui_splash("Reading the save data...");
        int n = saves_in(from->dir, s);
        if (!n) {
            ui_message(T, C_YELLOW, "There's no save data here.");
            break;
        }
        items[0] = from->id ? "Back up all of these..." : "Copy all of these to a user...";
        for (int i = 0; i < n; i++) {
            snprintf(labels[i], sizeof(labels[i]), "%s%.60s  %.40s", s[i].locked ? "* " : "", s[i].title, s[i].name);
            items[i + 1] = labels[i];
        }
        int r = ui_menu_ex(from->name, items, NULL, n + 1, at, "A Select   B Back   * locked");
        if (r < 0) break;
        at = r;
        if (r) {
            one_save(from, &s[r - 1]);
            continue;
        }
        place to[USERS_MAX];
        int k = from->id ? drives(to) : users(to);
        if (!k) {
            ui_message(T, C_YELLOW, from->id ? "No USB drive or card is connected." : "This PS3 has no users.");
            continue;
        }
        int p = pick(from->id ? "BACK UP TO" : "COPY TO", to, k);
        if (p >= 0 && copy_saves(from, s, n, &to[p]))
            ui_message(T, C_GREEN,
                       from->id ? "All backed up."
                                : "Copied. Saves that came from another user or console still need signing.");
    }
    free(s);
    free(labels);
    free(items);
}

void ps3save_menu(void)
{
    static place p[USERS_MAX + 16];
    for (int at = 0;;) {
        int n = users(p);
        n += drives(p + n);
        if (!n) {
            ui_message(T, C_YELLOW, "No users and no drives were found.");
            return;
        }
        const char *items[USERS_MAX + 16];
        for (int i = 0; i < n; i++)
            items[i] = p[i].label;
        int r = ui_menu("WHOSE SAVE DATA?", items, NULL, n, at);
        if (r < 0) return;
        at = r;
        browse(&p[r]);
    }
}
