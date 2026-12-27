/* Host tests: PARAM.SFO, package headers and queue files, bzip2, save signing. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "bunzip.h"
#include "pfd.h"
#include "pfd_internal.h"
#include "pkgfmt.h"
#include "ps3sign.h"
#include "redumpdat.h"
#include "sfo.h"

static int bad, done;
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        done++;                                                                                                        \
        if (!(c)) bad++, printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #c);                                         \
    } while (0)

static void w32(uint8_t *p, uint32_t v)
{
    p[0] = v, p[1] = v >> 8, p[2] = v >> 16, p[3] = v >> 24;
}

/* PARAM.SFO as a save has it */
static size_t make_sfo(uint8_t *d)
{
    static const struct {
        const char *name;
        int type, len, cap;
    } E[] = {{"ACCOUNT_ID", SFO_BIN, 16, 16},
             {"ATTRIBUTE", SFO_INT, 4, 4},
             {"PARAMS", SFO_BIN, 1024, 1024},
             {"SUB_TITLE", SFO_TEXT, 6, 128},
             {"TITLE", SFO_TEXT, 10, 128}};
    size_t k = 0x14 + 5 * 16, v = k + 64, o = 0;
    memset(d, 0, 4096);
    memcpy(d, "\0PSF\1\1", 6);
    w32(d + 8, (uint32_t)k);
    w32(d + 12, (uint32_t)v);
    w32(d + 16, 5);
    size_t kn = 0;
    for (int i = 0; i < 5; i++) {
        uint8_t *e = d + 0x14 + i * 16;
        e[0] = (uint8_t)kn;
        e[2] = (uint8_t)E[i].type, e[3] = (uint8_t)(E[i].type >> 8);
        w32(e + 4, (uint32_t)E[i].len), w32(e + 8, (uint32_t)E[i].cap), w32(e + 12, (uint32_t)o);
        strcpy((char *)d + k + kn, E[i].name);
        kn += strlen(E[i].name) + 1;
        o += (size_t)E[i].cap;
    }
    memcpy(d + v, "0123456789abcdef", 16);
    w32(d + v + 16, 1);
    memset(d + v + 20, 0x5A, 1024);
    w32(d + v + 20 + 24, 7);
    memcpy(d + v + 20 + 48, "0123456789abcdef", 16);
    strcpy((char *)d + v + 20 + 1024, "Lvl 1");
    strcpy((char *)d + v + 20 + 1024 + 128, "My\nGame 1");
    return v + o;
}

static void test_sfo(void)
{
    uint8_t *d = malloc(4096);
    size_t n = make_sfo(d);
    sfo_file s;
    sfo_item it;
    char t[32];
    CHECK(sfo_parse(&s, d, n));
    sfo_text(&s, "TITLE", t, sizeof(t));
    CHECK(!strcmp(t, "My Game 1"));
    sfo_text(&s, "TITLE", t, 4);
    CHECK(!strcmp(t, "My "));
    CHECK(sfo_int(&s, "ATTRIBUTE", 9) == 1 && sfo_int(&s, "NONE", 9) == 9);
    CHECK(sfo_find(&s, "PARAMS", &it) && it.len == 1024 && !sfo_find(&s, "PARAM", &it));
    /* damaged files are refused or read safely */
    for (size_t cut = 0; cut < n; cut += 7) {
        uint8_t *c = malloc(cut ? cut : 1);
        sfo_file q;
        memcpy(c, d, cut);
        if (sfo_parse(&q, c, cut)) {
            for (int i = 0; i < q.count; i++)
                sfo_at(&q, i, &it);
        }
        free(c);
    }
    srand(1);
    for (int r = 0; r < 20000; r++) {
        uint8_t *c = malloc(n);
        sfo_file q;
        memcpy(c, d, n);
        for (int k = 0; k < 4; k++)
            c[rand() % 0xA4] = (uint8_t)rand();
        if (sfo_parse(&q, c, n))
            for (int i = 0; i < q.count && i < 100; i++)
                if (sfo_at(&q, i, &it) && it.cap) t[0] = (char)(it.value[0] + it.value[it.cap - 1] + strlen(it.name));
        free(c);
    }
    sfo_free(&s);
}

static void test_pkg(void)
{
    uint8_t h[PKG_HEADER] = {0x7F, 'P', 'K', 'G', 0x80, 0, 0, 1}, q[1600];
    pkg_info i;
    h[0x17] = 5, h[0x1E] = 4, h[0x26] = 1, h[0x2E] = 2;
    strcpy((char *)h + 0x30, "UP0001-GMPS30000_00-GODMODEPS3000000");
    CHECK(pkg_parse(h, 0x400, &i) && i.retail && i.type == 1 && i.items == 5 && i.size == 0x400 && i.data_at == 0x100);
    CHECK(!strcmp(i.title_id, "GMPS30000"));
    CHECK(!pkg_parse(h, 0x3FF, &i)); /* cut short */
    h[0x2E] = 9;
    CHECK(!pkg_parse(h, 0x400, &i)); /* data past the end */
    /* the queue file: a zero word, then records of ID, length, length, value to the end */
    int n = pkg_queue_file(q, sizeof(q), "a.pkg", "/x/ICON_FILE", 0x123456789AULL, true);
    int at = 4, recs = 0;
    bool size_ok = false;
    while (at + 12 <= n) {
        int id = q[at + 2] << 8 | q[at + 3], len = q[at + 6] << 8 | q[at + 7];
        CHECK(!memcmp(q + at + 4, q + at + 8, 4));
        if (id == 0xD0) size_ok = len == 8 && !memcmp(q + at + 12, "\0\0\0\x12\x34\x56\x78\x9A", 8);
        at += 12 + len;
        recs++;
    }
    CHECK(at == n && recs == 14 && size_ok);
    CHECK(pkg_queue_file(q, 100, "a.pkg", "/x/ICON_FILE", 1, true) == 0);
}

static void test_bunzip(void)
{
    static const int kinds = 4;
    size_t n = 1500000;
    uint8_t *a = malloc(n), *b = malloc(n), *c = malloc(n * 2);
    for (int k = 0; k < kinds; k++) {
        for (size_t i = 0; i < n; i++)
            a[i] = k == 0   ? 'x'
                   : k == 1 ? (uint8_t)rand()
                   : k == 2 ? (uint8_t)(i / 700)
                            : (uint8_t)("the quick brown "[rand() % 16]);
        FILE *f = fopen("/dev/null", "r");
        char in[300], cmd[700];
        fclose(f);
        snprintf(in, sizeof(in), "%s/bz%d", getenv("TEST_TMP"), k);
        f = fopen(in, "wb");
        fwrite(a, 1, n, f);
        fclose(f);
        snprintf(cmd, sizeof(cmd), "bzip2 -%d -f '%s'", 9 - k * 2, in);
        CHECK(system(cmd) == 0);
        strcat(in, ".bz2");
        f = fopen(in, "rb");
        size_t cn = fread(c, 1, n * 2, f), out = n;
        fclose(f);
        unlink(in);
        CHECK(bunzip(b, &out, c, cn) && out == n && !memcmp(a, b, n));
        out = n - 1;
        CHECK(!bunzip(b, &out, c, cn)); /* no room */
        for (int r = 0; r < 30; r++) {  /* damage is found, never followed out of bounds */
            uint8_t *d = malloc(cn);
            memcpy(d, c, cn);
            d[4 + (size_t)rand() % (cn - 4)] ^= (uint8_t)(1 << rand() % 7);
            out = n;
            bool ok = bunzip(b, &out, d, cn);
            CHECK(!ok || !memcmp(a, b, n));
            out = n;
            bunzip(b, &out, c, cn * (size_t)r / 30);
            free(d);
        }
    }
    free(a), free(b), free(c);
}

/* A PARAM.PFD over PARAM.SFO and one data file, blank: signing it fills in every hash. */
static void test_sign(void)
{
    char dir[300], p[340];
    static uint8_t pfd[0x8000], sfo[4096], back[4096];
    snprintf(dir, sizeof(dir), "%s/SAVE", getenv("TEST_TMP"));
    mkdir(dir, 0700);
    size_t n = make_sfo(sfo);
    snprintf(p, sizeof(p), "%s/PARAM.SFO", dir);
    FILE *f = fopen(p, "wb");
    fwrite(sfo, 1, n, f);
    fclose(f);
    snprintf(p, sizeof(p), "%s/PARAM.PFD", dir); /* an earlier run's */
    unlink(p);
    sign_ids ids;
    memset(&ids, 0x11, sizeof(ids));
    CHECK(sign_save(dir, &ids, 3, "fedcba9876543210", true) == SIGN_NO_PFD);
    /* pfd.c is written for the PS3's big-endian numbers, so the file made here has this computer's order: it checks
     * the flow and the hashes' self-consistency, not the file format, which needs a console's own save. */
    uint64_t *h = (uint64_t *)pfd;
    h[0] = 0x50464442, h[1] = 3;
    pfd_hash_table_t *t = (pfd_hash_table_t *)(pfd + PFD_HASH_TABLE_OFFSET);
    t->capacity = 57, t->num_reserved = 114, t->num_used = 1;
    for (int i = 0; i < 57; i++)
        t->entries[i] = 114;
    pfd_entry_t *e = (pfd_entry_t *)(pfd + PFD_ENTRY_TABLE_OFFSET(t) + 57 * 8);
    e = (pfd_entry_t *)(pfd + PFD_HASH_TABLE_OFFSET + PFD_HASH_TABLE_SIZE(t));
    strcpy(e->file_name, "PARAM.SFO");
    e->additional_index = 114;
    e->file_size = n;
    uint64_t hash = 0;
    for (const char *c = "PARAM.SFO"; *c; c++)
        hash = (hash << 5) - hash + (uint8_t)*c;
    t->entries[hash % 57] = 0;
    snprintf(p, sizeof(p), "%s/PARAM.PFD", dir);
    f = fopen(p, "wb");
    fwrite(pfd, 1, sizeof(pfd), f);
    fclose(f);
    int r = sign_save(dir, &ids, 3, "fedcba9876543210", true);
    printf("sign_save: %d\n", r);
    CHECK(r == SIGN_MAYBE || r == SIGN_OK);
    CHECK(sign_save(dir, &ids, 3, "fedcba9876543210", true) == SIGN_OK); /* its own hash now */
    snprintf(p, sizeof(p), "%s/PARAM.SFO", dir);
    f = fopen(p, "rb");
    CHECK(fread(back, 1, sizeof(back), f) == n);
    fclose(f);
    sfo_file s;
    uint32_t user;
    char acc[17];
    uint8_t *d = malloc(n);
    memcpy(d, back, n);
    CHECK(sfo_parse(&s, d, n) && sign_owner(&s, &user, acc) && user == 3 && !strcmp(acc, "fedcba9876543210"));
    CHECK(sfo_int(&s, "ATTRIBUTE", 9) == 0);
    sfo_free(&s);
}

static void test_redump(void)
{
    static const char xml[] =
        "<?xml version=\"1.0\"?><datafile><header><name>Test</name></header>\n"
        "<game name=\"First &amp; Second (USA)\" id=\"1\"><rom name=\"a.iso\" size=\"2048\" crc=\"1\" md5=\"2\" "
        "sha1=\"00112233445566778899aabbccddeeff00112233\"/></game>\n"
        "<game name=\"Two files\"><rom name=\"b.cue\" size=\"90\" sha1=\"ffffffffffffffffffffffffffffffffffffffff\"/>"
        "<rom name=\"b.bin\" size=\"25025314816\" sha1=\"abcdefabcdefabcdefabcdefabcdefabcdefabcd\"/></game></datafile>";
    char name[64];
    int games = 0;
    CHECK(redump_lookup(xml, 2048, "00112233445566778899AABBCCDDEEFF00112233", name, sizeof(name), &games) == 1);
    CHECK(!strcmp(name, "First & Second (USA)") && games == 2);
    CHECK(redump_lookup(xml, 25025314816ULL, "abcdefabcdefabcdefabcdefabcdefabcdefabcd", name, sizeof(name), &games) ==
          1);
    CHECK(!strcmp(name, "Two files"));
    CHECK(redump_lookup(xml, 2049, "00112233445566778899aabbccddeeff00112233", name, sizeof(name), &games) == 0 &&
          games == 2);
    CHECK(redump_lookup("<html>busy</html>", 1, "00", name, sizeof(name), &games) == -1);
    CHECK(redump_lookup("<datafile><game name=\"cut", 1, "00", name, sizeof(name), &games) == 0);
}

int main(void)
{
    char t[] = "gmps3test-XXXXXX";
    if (!getenv("TEST_TMP")) setenv("TEST_TMP", mkdtemp(t), 1);
    test_sfo();
    test_pkg();
    test_bunzip();
    test_sign();
    test_redump();
    printf("%d checks, %d failed\n", done, bad);
    return bad != 0;
}
