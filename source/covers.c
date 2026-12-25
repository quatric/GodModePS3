/* A game's box art from GameTDB (art.gametdb.com), downloaded once and kept in GodModePS3/covers/. */
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <ps3update.h>
#include <gccore.h>

#include "fsutil.h"
#include "ftp.h"
#include "input.h"
#include "media.h"
#include "ps3tools.h"
#include "ui.h"
#include "vfs.h"

#define T    "COVER"
#define DIR_ GMW_REAL "/covers"

/* A disc or PSN game's ID in a name, such as BLUS30001 or NPEB-00001, anywhere in it. */
bool covers_id(const char *name, char id[10])
{
    for (const char *p = name; *p; p++) {
        if (p > name && isalnum((unsigned char)p[-1])) continue;
        if (!strchr("BMNX", toupper((unsigned char)p[0]))) continue;
        int n = 0;
        while (n < 4 && isalpha((unsigned char)p[n]))
            n++;
        if (n < 4) continue;
        const char *d = p + 4;
        if (*d == '-' || *d == '_') d++;
        int k = 0;
        while (k < 5 && isdigit((unsigned char)d[k]))
            k++;
        if (k < 5 || isdigit((unsigned char)d[5])) continue;
        for (int i = 0; i < 4; i++)
            id[i] = (char)toupper((unsigned char)p[i]);
        memcpy(id + 4, d, 5);
        id[9] = '\0';
        return true;
    }
    return false;
}

static int stop(void *ctx, long long done, long long total)
{
    (void)ctx, (void)done, (void)total;
    ui_busy_tick();
    return input_cancel_held();
}

void covers_show(const char *id)
{
    char path[160], real[160], msg[160];
    snprintf(real, sizeof(real), DIR_ "/%s.jpg", id);
    snprintf(path, sizeof(path), "hdd0:%s", real + strlen("/dev_hdd0"));
    if (access(real, F_OK) != 0) {
        /* the region folder GameTDB uses for the ID's third letter first, then the others */
        const char *regs[5] = {id[2] == 'U'   ? "US"
                               : id[2] == 'J' ? "JA"
                               : id[2] == 'K' ? "KO"
                                              : "EN",
                               "US", "EN", "JA", "KO"};
        bool ok = false;
        if (!ftp_net_start()) return;
        PS3UPDATE_Wait(15000);
        gmw_mkdir(GMW_REAL);
        gmw_mkdir(DIR_);
        ui_busy_begin("Downloading the cover (hold B to stop)...");
        for (int i = 0; i < 5 && !ok && !input_cancel_held(); i++) {
            char url[120];
            if (i && !strcmp(regs[i], regs[0])) continue;
            snprintf(url, sizeof(url), "https://art.gametdb.com/ps3/coverM/%s/%s.jpg", regs[i], id);
            ok = PS3UPDATE_Get(url, "image/jpeg", real, NULL, NULL, 4 << 20, stop, NULL) == 0;
        }
        ui_busy_end();
        if (!ok) {
            snprintf(msg, sizeof(msg), "GameTDB has no cover for %s, or the network is down.", id);
            ui_message(T, C_YELLOW, msg);
            return;
        }
    }
    if (!image_view(path)) {
        remove(real);
        ui_message(T, C_RED, "The cover isn't a picture this can show.");
    }
}
