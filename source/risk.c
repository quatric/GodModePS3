#include <stdio.h>
#include <ctype.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <sys/stat.h>
#include <coreinit/time.h>

#include "risk.h"
#include "ui.h"
#include "input.h"
#include "vfs.h"

static u32 g_unlocked; /* one bit per protected drive, so each asks for its own code */
static bool g_forced;  /* persistent "always unlocked" switch */

bool risk_any_unlocked(void)
{
    return g_unlocked || g_forced;
}
bool risk_dev_unlocked(int dev)
{
    return g_forced || (dev >= 0 && (g_unlocked & (1u << dev)));
}
bool risk_dev_writable(int dev)
{
    return !vfs_is_protected(dev) || risk_dev_unlocked(dev);
}
bool risk_forced(void)
{
    return g_forced;
}
void risk_lock(void)
{
    g_unlocked = 0;
}

static const u32 KONAMI[10] = {
    WPAD_BUTTON_UP,    WPAD_BUTTON_UP,   WPAD_BUTTON_DOWN,  WPAD_BUTTON_DOWN, WPAD_BUTTON_LEFT,
    WPAD_BUTTON_RIGHT, WPAD_BUTTON_LEFT, WPAD_BUTTON_RIGHT, WPAD_BUTTON_B,    WPAD_BUTTON_A,
};
static const char *const KONAMI_GLYPH[10] = {"UP",    "UP",   "DOWN",  "DOWN",   "LEFT",
                                             "RIGHT", "LEFT", "RIGHT", "Circle", "Cross"};

/* Full-screen warning followed by the Konami code. `lines` are the warning
 * text, `title` the red banner. HOME cancels. */
static void draw_gate(const char *title, const char *const *lines, int n, int progress)
{
    int cols = ui_cols();
    ui_clear();
    ui_bg(C_RED);
    ui_color(C_WHITE, true);
    ui_field(0, 0, cols - 1, " !!!  %s  !!!", title);
    ui_reset();

    int r = 2;
    for (int i = 0; i < n; i++) {
        ui_color(i == 0 ? C_RED : C_WHITE, i == 0);
        ui_field(r++, 1, cols - 2, "%s", lines[i]);
    }
    r++;
    ui_color(C_YELLOW, true);
    ui_field(r++, 1, cols - 2, "If you understand and accept this, enter the code:");
    r++;

    int width = -1;
    for (int i = 0; i < 10; i++)
        width += (int)strlen(KONAMI_GLYPH[i]) + 3;
    ui_goto(r, (cols - width) / 2);
    for (int i = 0; i < 10; i++) {
        ui_reset();
        if (i < progress) ui_bg(C_GREEN);
        ui_color(C_WHITE, true);
        printf("[%s]", KONAMI_GLYPH[i]);
        ui_reset();
        putchar(' ');
    }
    ui_reset();
    ui_color(C_CYAN, true);
    ui_field(r + 2, 1, cols - 2, "D-Pad, then Circle and Cross.  A wrong button starts over.");
    ui_field(r + 3, 1, cols - 2, "START: cancel");
    ui_reset();
}

static bool konami_gate(const char *title, const char *const *lines, int n)
{
    int progress = 0;
    draw_gate(title, lines, n, progress);
    const u32 mask = WPAD_BUTTON_UP | WPAD_BUTTON_DOWN | WPAD_BUTTON_LEFT | WPAD_BUTTON_RIGHT | WPAD_BUTTON_A |
                     WPAD_BUTTON_B | WPAD_BUTTON_HOME;
    while (progress < 10) {
        u32 p = DetectInput(IN_DOWN) & mask;
        if (!p) continue;
        if (p & WPAD_BUTTON_HOME) return false;
        if (p == KONAMI[progress])
            progress++;
        else
            progress = (p == KONAMI[0]) ? 1 : 0;
        draw_gate(title, lines, n, progress);
    }
    return true;
}

/* Asked the first time something tries to change this protected drive. */
bool risk_ensure_unlocked(int dev)
{
    if (risk_dev_unlocked(dev)) return true;
    char first[96];
    snprintf(first, sizeof(first), "You are about to change the %s, part of the PS3's own system storage.",
             g_devs[dev].name);
    const char *const lines[] = {
        first,
        "",
        "* A wrong move here can PERMANENTLY BRICK your console.",
        "* The system flash holds the PS3's operating system. A PS3 that can't start it needs",
        "  the recovery menu and a firmware reinstall, or hardware to write the flash.",
        "* Custom firmware and HEN keep files here. Know which ones before you touch any.",
        "* No warranty. You are solely responsible for what you do.",
        "* Not sure what a file does? Leave it alone.",
        "* The code unlocks this drive only, until you exit or lock it again.",
    };
    if (!konami_gate("RISKY OPTION - READ THIS", lines, sizeof(lines) / sizeof(lines[0]))) return false;
    g_unlocked |= 1u << dev;
    return true;
}

/* ---------------------------------------------------------------- the brick guard
 * Changes that leave the PS3 unable to start are refused outright, Risky Mode or not: the kernel's and the XMB's own
 * programs on the system flash, and the top folders the system expects on every drive of its own. Themes, icons, sounds
 * and the files custom firmware adds may be changed (after the code). */
static bool under(const char *p, const char *d)
{
    size_t l = strlen(d);
    return !strncmp(p, d, l) && (p[l] == 0 || p[l] == '/');
}

static const char *flash_reason(const char *p)
{
    static const char *const tops[] = {"",      "/",       "/sys",   "/vsh", "/vsh/etc", "/vsh/resource",
                                       "/data", "/ps1emu", "/ps2emu"};
    for (unsigned i = 0; i < sizeof(tops) / sizeof(tops[0]); i++)
        if (!strcmp(p, tops[i])) return "This is one of the system flash's own top folders.";
    if (under(p, "/sys")) return "This is part of the PS3's operating system (/sys), which it needs to start.";
    if (under(p, "/vsh/module")) return "This is the XMB's own program (/vsh/module). Without it the PS3 can't start.";
    if (!strcmp(p, "/vsh/etc/version.txt") || !strcmp(p, "/vsh/etc/index.dat"))
        return "The system checks this file every time it starts.";
    return NULL;
}

static const char *hdd_reason(const char *p)
{
    static const char *const tops[] = {"", "/", "/home", "/game", "/vsh", "/mms", "/data"};
    for (unsigned i = 0; i < sizeof(tops) / sizeof(tops[0]); i++)
        if (!strcmp(p, tops[i]))
            return "This is one of the system's own folders: every user, save and game is in them.";
    return NULL;
}

/* path inside the drive ("/vsh/..."), lower-case, without a trailing slash */
const char *risk_brick_reason(const char *path)
{
    int dev = vfs_dev_of(path);
    const char *r = strchr(path, ':');
    if (!r || vfs_is_archive(path)) return NULL;
    if (dev != DEV_BLIND && dev != DEV_HDD0 && dev != DEV_FLASH2 && dev != DEV_FLASH3) return NULL;
    r++;
    char p[VFS_PATH_MAX];
    size_t n = 0;
    for (; *r && n < sizeof(p) - 1; r++) { /* repeated slashes collapsed ("blind://vsh") */
        if (*r == '/' && n && p[n - 1] == '/') continue;
        p[n++] = (char)tolower((unsigned char)*r);
    }
    while (n > 1 && p[n - 1] == '/')
        n--;
    p[n] = 0;
    if (dev == DEV_HDD0) return hdd_reason(p);
    if (dev == DEV_BLIND) return flash_reason(p);
    if (n <= 1) return "This is the top folder of the system's own storage.";
    if (dev == DEV_FLASH2 && under(p, "/etc/xregistry.sys"))
        return "This is xRegistry.sys, every setting of the PS3. A broken one can stop it from starting.";
    return NULL;
}

/* Only deleting, renaming and replacing are refused: a file may be added to a top folder. */
static bool brick_refused(const char *path, const char *what)
{
    const char *why = risk_brick_reason(path);
    if (!why) return false;
    char m[400];
    snprintf(
        m, sizeof(m),
        "GodModePS3 won't %s this:\n\n%s\n\nThis change could leave the PS3 unable to start, so it is refused even "
        "in Risky Mode.",
        what ? what : "change", why);
    ui_message("WOULD BRICK THE PS3", C_RED, m);
    return true;
}

bool risk_authorize_brick_only(const char *path, const char *what)
{
    return !brick_refused(path, what);
}

bool risk_authorize(const char *path, const char *what)
{
    if (brick_refused(path, what)) return false;
    int dev = vfs_dev_of(path);
    return !vfs_is_protected(dev) || risk_ensure_unlocked(dev);
}

/* ---------------------------------------------------------------- forced mode */

/* The switch lives in a small file on the hard disk. */
static bool force_real(const char *sub, char *out, size_t n)
{
    const vfs_dev *d = &g_devs[DEV_HDD0];
    return d->mounted && snprintf(out, n, "%s/GodModePS3%s", d->real, sub) < (int)n;
}

void risk_load_forced(void)
{
    char p[VFS_PATH_MAX];
    struct stat st;
    g_forced = force_real("/force.cfg", p, sizeof(p)) && stat(p, &st) == 0;
}

static bool force_store(bool on)
{
    char p[VFS_PATH_MAX];
    if (!force_real("/force.cfg", p, sizeof(p))) return false;
    if (!on) {
        struct stat st;
        unlink(p);
        return stat(p, &st) != 0;
    }
    char dir[VFS_PATH_MAX];
    if (force_real("", dir, sizeof(dir))) {
        mkdir(dir, 0777);
    }
    FILE *f = fopen(p, "wb");
    if (!f) return false;
    bool ok = fputs("1\n", f) >= 0;
    return (fclose(f) == 0) && ok;
}

/* Keeps listening until at least `min_ms` after begin, then reports whether the code went in. */
bool risk_startup_poll(u32 min_ms, u64 began_ms)
{
    int progress = 0;
    bool hit = false;
    const u32 mask =
        WPAD_BUTTON_UP | WPAD_BUTTON_DOWN | WPAD_BUTTON_LEFT | WPAD_BUTTON_RIGHT | WPAD_BUTTON_A | WPAD_BUTTON_B;
    while (OSTicksToMilliseconds(OSGetSystemTime()) - began_ms < min_ms) {
        u32 p = input_poll_nowait() & mask; /* waits one frame */
        if (!p) continue;
        if (p == KONAMI[progress])
            progress++;
        else
            progress = (p == KONAMI[0]) ? 1 : 0;
        if (progress == 10) {
            hit = true;
            progress = 0;
        }
    }
    return hit;
}

/* Flips the persistent switch; returns false if it could not be saved. */
bool risk_toggle_forced(void)
{
    bool want = !g_forced;
    if (!force_store(want)) return false;
    g_forced = want;
    return true;
}
