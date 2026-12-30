/* Signs save data for this console: PARAM.SFO's owner fields, then PARAM.PFD's hashes. The PFD code is pfdtool's
 * (flatz) as Apollo Save Tool (Bucanero, GPL-3.0) carries it, in pfd/; its keys are stored as they are there. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "pfd.h"
#include "pfd_internal.h"
#include "ps3sign.h"
#include "sfo.h"
#ifdef __PPU__
#include "lv2.h"
#endif

static pfd_config_t config = {
    .authentication_id =
        {
            0xC4,
            0xC1,
            0x6B,
            0x0C,
            0x5C,
            0xB0,
            0x87,
            0x92,
        },

    .syscon_manager_key =
        {
            0x00,
            0xC2,
            0xD3,
            0x9A,
            0x3E,
            0x51,
            0x79,
            0x0E,
            0xA1,
            0xC5,
            0x56,
            0x37,
            0xE9,
            0xE6,
            0xD5,
            0xE5,
        },

    .fallback_disc_hash_key =
        {
            0x05,
            0x10,
            0x8A,
            0x07,
            0xC1,
            0xE4,
            0xF9,
            0xF9,
            0x4F,
            0x51,
            0x36,
            0xC1,
            0xCA,
            0xA0,
            0x49,
            0x1C,
        },

    .keygen_key =
        {
            0xBF, 0xCB, 0xA5, 0xAE, 0x1B, 0x07, 0xC2, 0x6C, 0x5B, 0x42,
            0x1D, 0x37, 0xCF, 0xB5, 0x13, 0x5C, 0x87, 0x99, 0x50, 0x8E,
        },

    .savegame_param_sfo_key =
        {
            0xD8, 0xD9, 0x6B, 0x02, 0x54, 0xB5, 0x83, 0x95, 0xD9, 0xD0,
            0x64, 0x0C, 0x59, 0xB6, 0x85, 0x93, 0xDD, 0xD7, 0x66, 0x0F,
        },

    .trophy_param_sfo_key =
        {
            0x89, 0x8A, 0x0F, 0x75, 0x4A, 0xB2, 0xC9, 0x0A, 0x6C, 0x02,
            0x5B, 0x44, 0x36, 0x29, 0xE9, 0xE8, 0x89, 0xAE, 0x28, 0x9E,
        },

    .tropsys_dat_key =
        {
            0x64, 0x51, 0xAF, 0x03, 0xAE, 0xE8, 0xE3, 0xA7, 0x5D, 0xF9,
            0x7C, 0x3A, 0xFB, 0x0F, 0x92, 0x18, 0xF8, 0x2F, 0xCF, 0x3A,
        },

    .tropusr_dat_key =
        {
            0x53, 0xC0, 0x84, 0xF8, 0x5B, 0x21, 0xB8, 0x98, 0xE3, 0x20,
            0x7E, 0xF6, 0xEF, 0x8D, 0x66, 0x38, 0x5D, 0xAB, 0x13, 0x96,
        },

    .troptrns_dat_key =
        {
            0x45, 0x3F, 0xEA, 0x59, 0x07, 0x7C, 0x9B, 0xDE, 0x61, 0x7B,
            0x8E, 0x4A, 0x71, 0x4E, 0x9B, 0xF3, 0x70, 0x7E, 0x5D, 0xA9,
        },

    .tropconf_sfm_key =
        {
            0x36, 0x3C, 0x58, 0xCB, 0x41, 0xF4, 0xC9, 0x7A, 0x15, 0x33,
            0x56, 0x6F, 0x07, 0x68, 0x6F, 0xBE, 0x9A, 0x1B, 0x25, 0x98,
        },
};

static const uint8_t mask[8] = {0xD4, 0xD1, 0x6B, 0x0C, 0x5D, 0xB0, 0x87, 0x91};

static void unmask(void)
{
    static bool done;
    if (done) return;
    done = true;
#define UNMASK(k)                                                                                                      \
    for (size_t i = 0; i < sizeof(config.k); i++)                                                                      \
    config.k[i] ^= mask[i % 8]
    UNMASK(authentication_id);
    UNMASK(syscon_manager_key);
    UNMASK(fallback_disc_hash_key);
    UNMASK(keygen_key);
    UNMASK(trophy_param_sfo_key);
    UNMASK(savegame_param_sfo_key);
    UNMASK(tropsys_dat_key);
    UNMASK(tropusr_dat_key);
    UNMASK(troptrns_dat_key);
    UNMASK(tropconf_sfm_key);
#undef UNMASK
}

#ifdef __PPU__
bool sign_console(sign_ids *out)
{
    uint8_t t[32] __attribute__((aligned(16)));
    memset(t, 0, sizeof(t));
    if ((s32)sc1(870, SCP(t)) != 0 || !(t[0] | t[1] | t[2] | t[3] | t[4] | t[5])) return false;
    memcpy(out->idps, t, 16);
    memset(t, 0, sizeof(t));
    if ((s32)sc1(872, SCP(t)) != 0) return false;
    memcpy(out->psid, t, 16);
    return true;
}
#endif

/* PARAM.SFO's PARAMS: the owner is at fixed places in it (user, console, user, account). */
#define P_USER1   24
#define P_PSID    28
#define P_USER2   44
#define P_ACCOUNT 48
#define P_LEN     64

static uint32_t rd32(const uint8_t *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}
static void wr32(uint8_t *p, uint32_t v)
{
    p[0] = v, p[1] = v >> 8, p[2] = v >> 16, p[3] = v >> 24;
}

bool sign_owner(const sfo_file *s, uint32_t *user, char account[17])
{
    sfo_item p;
    if (!sfo_find(s, "PARAMS", &p) || p.len < P_LEN) return false;
    *user = rd32(p.value + P_USER1);
    memcpy(account, p.value + P_ACCOUNT, 16);
    account[16] = '\0';
    return true;
}

static uint8_t *no_file_id(void *user, const char *name)
{
    (void)user;
    (void)name;
    return NULL;
}

static int wrong; /* hashes that don't match */
static int on_check(void *user, u32 type, pfd_validation_status_t *status)
{
    (void)user;
    (void)type;
    if (status->status == PFD_VALIDATE_FAILURE_HASH) wrong++;
    return 0;
}

int sign_save(const char *dir, const sign_ids *ids, uint32_t user, const char *account, bool unlock)
{
    char path[512], root[512];
    sfo_file s;
    sfo_item it;
    struct stat st;
    if (snprintf(root, sizeof(root), "%s/", dir) >= (int)sizeof(root) ||
        snprintf(path, sizeof(path), "%s/PARAM.PFD", dir) >= (int)sizeof(path))
        return SIGN_NO_PFD;
    if (stat(path, &st) != 0) return SIGN_NO_PFD;
    if (snprintf(path, sizeof(path), "%s/PARAM.SFO", dir) >= (int)sizeof(path) || !sfo_load(&s, path))
        return SIGN_NO_SFO;

    unmask();
    memcpy(config.console_id, ids->idps, 16);
    char uid[12];
    snprintf(uid, sizeof(uid), "%08u", (unsigned)user);
    memcpy(config.user_id, uid, 8);
    memcpy(config.disc_hash_key, config.fallback_disc_hash_key, sizeof(config.disc_hash_key));

    /* A game may hash PARAM.SFO with a key of its own. When the hash that is there isn't the common key's, the one made
     * here won't be the game's either: some games then refuse the save. */
    bool own_key = false;
    pfd_context_t *p = pfd_init(&config, root, NULL, on_check, no_file_id, NULL);
    if (!p || pfd_import(p) < 0) {
        if (p) pfd_destroy(p);
        sfo_free(&s);
        return SIGN_BAD_PFD;
    }
    uint8_t before[20], after[20];
    bool known = pfd_get_file_hash(p, "PARAM.SFO", PFD_ENTRY_HASH_FILE_DHK_CID2, before) == 0;
    pfd_update(p, PFD_UPDATE_TYPE_FILE_DHK_CID2);
    if (known && pfd_get_file_hash(p, "PARAM.SFO", PFD_ENTRY_HASH_FILE_DHK_CID2, after) == 0)
        own_key = memcmp(before, after, 20) != 0;

    if (sfo_find(&s, "PARAMS", &it) && it.len >= P_LEN) {
        wr32(it.value + P_USER1, user);
        memcpy(it.value + P_PSID, ids->psid, 16);
        wr32(it.value + P_USER2, user);
        memcpy(it.value + P_ACCOUNT, account, 16);
    }
    if (sfo_find(&s, "ACCOUNT_ID", &it) && it.len == 16) memcpy(it.value, account, 16);
    if (unlock && sfo_find(&s, "ATTRIBUTE", &it) && it.len == 4) wr32(it.value, 0);
    bool ok = sfo_save(&s, path);
    sfo_free(&s);
    /* The update reports the files whose own key isn't known (every file but PARAM.SFO, which haven't changed) as
     * failures, so what it wrote is checked instead. */
    pfd_update(p, PFD_UPDATE_TYPE_ALL);
    wrong = 0;
    ok = ok && pfd_validate(p, PFD_VALIDATE_TYPE_ALL) >= 0 && !wrong && pfd_export(p) >= 0;
    pfd_destroy(p);
    return !ok ? SIGN_WRITE : own_key ? SIGN_MAYBE : SIGN_OK;
}
