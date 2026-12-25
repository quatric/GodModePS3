/* DSD, DST and SACD images: music made here is packed, put into files and an image, and has to come back the same.
 * Arguments: a part (0 files, 1 to 4 images; all without one), to run them at the same time, and a folder where the
 * files stay, to compare them with another player. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "archive.h"
#include "dsd.h"
#include "dst.h"

static int done, bad;
#define CHECK(c) (done++, (c) ? 0 : (bad++, printf("FAILED line %d: %s\n", __LINE__, #c)))

typedef struct {
    uint8_t *d;
    size_t n, cap;
} buf;
static void add(buf *b, const void *p, size_t n)
{
    while (b->n + n > b->cap)
        b->d = realloc(b->d, b->cap = b->cap * 2 + n + 64);
    if (p)
        memcpy(b->d + b->n, p, n);
    else
        memset(b->d + b->n, 0, n);
    b->n += n;
}
static void w32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; i++)
        p[i] = (uint8_t)(v >> (24 - i * 8));
}
static uint32_t seed = 7;
static uint32_t rnd(void)
{
    return (seed = seed * 1664525u + 1013904223u) >> 8;
}

/* ---------------------------------------------------------------- a DST packer */

typedef struct {
    uint8_t *bit; /* one a byte */
    size_t n, cap;
} bits;
static void pb(bits *b, uint32_t v, int n)
{
    if (b->n + (size_t)n > b->cap) b->bit = realloc(b->bit, b->cap = b->cap * 2 + 4096);
    while (n--)
        b->bit[b->n++] = v >> n & 1;
}

typedef struct {
    uint32_t a, l; /* l: the low end, 12 bits; what is above went out */
    bits *b;
} enc;
static void carry(bits *b)
{
    size_t i = b->n;
    while (i && b->bit[i - 1])
        b->bit[--i] = 0;
    if (i) b->bit[i - 1] = 1;
}
static void put_ac(enc *e, uint32_t p, uint32_t v)
{
    uint32_t q = (e->a >> 8 | (e->a >> 7 & 1)) * p, rest = e->a - q;
    if (v) {
        e->a = rest;
    } else {
        e->l += rest;
        e->a = q;
        if (e->l >> 12) carry(e->b), e->l &= 4095;
    }
    while (e->a < 2048) {
        pb(e->b, e->l >> 11, 1);
        e->l = e->l << 1 & 4095;
        e->a <<= 1;
    }
}

static int floordiv8(int x) /* the prediction as the format rounds it */
{
    return x >= 0 ? (x + 4) / 8 : -((-x + 3) / 8);
}
static void put_set(bits *b, const int *v, int n, int len_bits, int val_bits, int off, int method)
{
    static const int fp[3][3] = {{-8}, {-16, 8}, {-9, -5, 6}}, pp[3][3] = {{-8}, {-16, 8}, {-24, 24, -8}};
    pb(b, (uint32_t)n - 1, len_bits);
    pb(b, method >= 0, 1);
    int plain = method >= 0 ? method + 1 : n;
    if (method >= 0) pb(b, (uint32_t)method, 2);
    for (int i = 0; i < plain; i++)
        pb(b, (uint32_t)(v[i] - off) & ((1u << val_bits) - 1), val_bits);
    if (method < 0) return;
    int k = 3;
    pb(b, (uint32_t)k, 3);
    for (int i = plain; i < n; i++) {
        int x = 0;
        for (int m = 0; m <= method; m++)
            x += (off ? pp : fp)[method][m] * v[i - m - 1];
        int r = v[i] + floordiv8(x), u = abs(r);
        for (int z = u >> k; z; z--)
            pb(b, 0, 1);
        pb(b, 1, 1);
        pb(b, (uint32_t)u & 7, k);
        if (u) pb(b, r < 0, 1);
    }
}

/* Packs DSD_FRAME * ch bytes. how picks filter lengths, sets for each channel, coded or plain tables, half probability.
 */
static uint32_t pack(const uint8_t *in, int ch, int how, uint8_t *out)
{
    static bits b;
    b.n = 0;
    int nf = how & 1 && ch > 1 ? 2 : 1, flen[2] = {how & 2 ? 128 : 27, 70}, f[2][128], np = nf, p[2][64], plen = 40;
    bool same = !(how & 4), half = how & 8;
    if (!same) np = 1;
    for (int s = 0; s < 2; s++) {
        for (int i = 0; i < 128; i++) /* some filter; the first taps matter: a DSD bit tends to differ from the last */
            f[s][i] = i == 0 ? -120 : i == 1 ? 90 : i == 2 ? 60 : (int)(rnd() % 15) - 7;
        for (int i = 0; i < plen; i++)
            p[s][i] = 120 - i * 2 - s;
    }
    pb(&b, 15, 4); /* packed; one segment */
    pb(&b, same, 1);
    for (int m = 0; m < (same ? 1 : 2); m++) {
        int n = m ? np : nf;
        pb(&b, n == 1, 1);
        if (n == 2)
            for (int c = 1, have = 1; c < ch; c++) {
                pb(&b, (uint32_t)(c & 1), have == 1 ? 1 : 2);
                have = 2;
            }
    }
    for (int c = 0; c < ch; c++)
        pb(&b, half, 1);
    for (int s = 0; s < nf; s++)
        put_set(&b, f[s], flen[s], 7, 9, 0, how & 16 ? (how >> 5) % 3 : -1);
    for (int s = 0; s < np; s++)
        put_set(&b, p[s], plen, 6, 7, 1, how & 16 ? (how >> 5) % 3 : -1);
    pb(&b, 0, 1);
    enc e = {4095, 0, &b};
    size_t base = b.n;
    uint32_t first = 0;
    for (int i = 0; i < 7; i++)
        first |= (uint32_t)(f[0][0] >> i & 1) << (6 - i);
    put_ac(&e, first + 1, 0);
    static uint8_t past[DST_MAX_CH][DSD_FRAME * 8 + 128];
    for (int c = 0; c < ch; c++)
        for (int i = 0; i < 128; i++)
            past[c][i] = (uint8_t)(i & 1 ? 0 : 1); /* 0xAA: the last bit is 0 */
    for (int i = 0; i < DSD_FRAME * 8; i++)
        for (int c = 0; c < ch; c++) {
            int s = nf == 2 ? c & 1 : 0, ps = np == 2 ? c & 1 : 0, sum = 0;
            uint8_t *h = past[c] + 128 + i;
            for (int k = 0; k < flen[s]; k++)
                sum += h[-1 - k] ? f[s][k] : -f[s][k];
            uint32_t v = in[(i >> 3) * ch + c] >> (7 - (i & 7)) & 1, pr = 128;
            *h = (uint8_t)v;
            if (!half || i >= flen[s]) {
                int at = abs(sum) >> 3;
                pr = (uint32_t)p[ps][at < plen ? at : plen - 1];
            }
            put_ac(&e, pr, v ^ (sum < 0));
        }
    (void)base;
    pb(&b, e.l, 12);
    uint32_t n = (uint32_t)(b.n + 7) / 8;
    memset(out, 0, n);
    for (size_t i = 0; i < b.n; i++)
        out[i >> 3] |= (uint8_t)(b.bit[i] << (7 - (i & 7)));
    return n;
}

/* ---------------------------------------------------------------- music */

#define FRAMES 150
static uint8_t *music(int ch) /* a tone for each channel (1 kHz, 1.5 kHz, ...) at SACD's 0 dB, second-order modulator */
{
    uint8_t *d = calloc(FRAMES, DSD_FRAME * (size_t)ch);
    for (int c = 0; c < ch; c++) {
        double a = 0, b = 0, y = 0;
        for (long i = 0; i < FRAMES * DSD_FRAME * 8L; i++) {
            double x = 0.5 * sin(2 * M_PI * (1000 + 500 * c) * i / 2822400.0);
            a += x - y;
            b += a - 2 * y;
            y = b >= 0 ? 1 : -1;
            if (y > 0) d[(i >> 3) * ch + c] |= (uint8_t)(128 >> (i & 7));
        }
    }
    return d;
}

static long mem_read(void *ctx, uint64_t off, void *out, uint32_t len)
{
    const buf *b = ctx;
    if (off >= b->n) return 0;
    if (len > b->n - off) len = (uint32_t)(b->n - off);
    memcpy(out, b->d + off, len);
    return len;
}

static void chunk(buf *b, const char *id, const void *p, uint64_t n)
{
    uint8_t h[12] = {0};
    memcpy(h, id, 4);
    w32(h + 8, (uint32_t)n);
    add(b, h, 12);
    if (n) add(b, p, n);
    if (n & 1) add(b, NULL, 1);
}
static buf dff(const uint8_t *d, int ch, bool dst)
{
    buf b = {0}, s = {0};
    uint8_t v[32] = {0};
    static const char spk[] = "MLFTMRGTC   LFE LS  RS  ";
    static uint8_t z[1 << 18];
    add(&b, "FRM8\0\0\0\0\0\0\0\0DSD ", 16);
    chunk(&b, "FVER", "\1\5\0\0", 4);
    add(&s, "SND ", 4);
    w32(v, 2822400);
    chunk(&s, "FS  ", v, 4);
    v[0] = 0;
    v[1] = (uint8_t)ch;
    memcpy(v + 2, ch == 2 ? "SLFTSRGT" : spk, (size_t)ch * 4);
    chunk(&s, "CHNL", v, 2 + (uint64_t)ch * 4);
    chunk(&s, "CMPR", dst ? "DST \013DST Encoded" : "DSD \016not compressed", dst ? 16 : 20);
    chunk(&b, "PROP", s.d, s.n);
    if (!dst) {
        chunk(&b, "DSD ", d, FRAMES * DSD_FRAME * (uint64_t)ch);
    } else {
        s.n = 0;
        w32(v, FRAMES);
        v[4] = 0;
        v[5] = 75;
        chunk(&s, "FRTE", v, 6);
        for (int i = 0; i < FRAMES; i++)
            chunk(&s, "DSTF", z, pack(d + (size_t)i * DSD_FRAME * (size_t)ch, ch, i, z));
        chunk(&b, "DST ", s.d, s.n);
    }
    w32(b.d + 8, (uint32_t)b.n - 12);
    free(s.d);
    return b;
}
static buf dsf(const uint8_t *d, int ch)
{
    buf b = {0};
    uint8_t h[92] = {0};
    size_t per = FRAMES * DSD_FRAME, blocks = (per + 4095) / 4096;
    uint64_t n = blocks * 4096 * (size_t)ch;
#define L(o, v)                                                                                                        \
    (h[o] = (uint8_t)(v), h[(o) + 1] = (uint8_t)((v) >> 8), h[(o) + 2] = (uint8_t)((v) >> 16),                         \
     h[(o) + 3] = (uint8_t)((v) >> 24))
    memcpy(h, "DSD ", 4), L(4, 28), L(12, 92 + n);
    memcpy(h + 28, "fmt ", 4), L(32, 52), L(40, 1), L(48, 2), L(52, ch), L(56, 2822400), L(60, 1), L(64, per * 8),
        L(72, 4096);
    memcpy(h + 80, "data", 4), L(84, 12 + n);
    add(&b, h, 92);
    add(&b, NULL, n);
    for (size_t i = 0; i < per; i++)
        for (int c = 0; c < ch; c++) {
            uint8_t v = d[i * (size_t)ch + (size_t)c], r = 0;
            for (int k = 0; k < 8; k++)
                r |= (uint8_t)((v >> k & 1) << (7 - k));
            b.d[92 + (i / 4096 * (size_t)ch + (size_t)c) * 4096 + i % 4096] = r;
        }
    return b;
}

static int16_t *pcm(const buf *b, dsd_info *i)
{
    dsd_t *d = dsd_open(mem_read, (void *)b, b->n);
    if (!d) return NULL;
    *i = *dsd_get_info(d);
    int16_t *o = calloc(i->frames, 2 * (size_t)i->channels);
    uint64_t n = 0;
    uint32_t g;
    while ((g = dsd_read(d, o + n * (uint64_t)i->channels, 1000)))
        n += g;
    CHECK(n == i->frames);
    /* jumping gives the same sound, but for the dither */
    int16_t t[64 * DST_MAX_CH];
    static const uint32_t to[] = {60000, 5, 30001, 87000, 0, 588};
    for (int k = 0; k < 6; k++) {
        CHECK(dsd_seek(d, to[k]) && dsd_read(d, t, 64) == 64);
        int far = 0;
        for (int s = 0; s < 64 * i->channels; s++)
            if (abs(t[s] - o[to[k] * (uint32_t)i->channels + (uint32_t)s]) > 3) far++;
        CHECK(!far);
    }
    CHECK(!dsd_seek(d, i->frames));
    dsd_close(d);
    return o;
}

/* (What is left is this modulator's own noise: FFmpeg finds as much.) The tone's level (0 dB = 32768) and what is left
 * without it, in dB. */
static void level(const int16_t *p, int ch, int c, uint32_t from, uint32_t n, double hz, double *db, double *noise)
{
    double s = 0, q = 0, e = 0;
    for (uint32_t i = 0; i < n; i++) {
        double x = p[(from + i) * (uint32_t)ch + (uint32_t)c] / 32768.0, w = 2 * M_PI * hz * i / 44100;
        s += x * sin(w);
        q += x * cos(w);
    }
    s *= 2.0 / n;
    q *= 2.0 / n;
    for (uint32_t i = 0; i < n; i++) {
        double w = 2 * M_PI * hz * i / 44100,
               x = p[(from + i) * (uint32_t)ch + (uint32_t)c] / 32768.0 - s * sin(w) - q * cos(w);
        e += x * x;
    }
    *db = 10 * log10(s * s + q * q);
    *noise = 10 * log10(e / n * 2);
}

/* ---------------------------------------------------------------- an image */

typedef struct {
    uint8_t (*sec)[2048];
    int n, pk, fr, used;
} disc;
static uint8_t cur[2048], body[2048], pinfo[7][2], finfo[7][4];
static void flush(disc *k, bool dst)
{
    if (!k->pk) return;
    int fs = dst ? 4 : 3, o = 1;
    memset(cur, 0, sizeof(cur));
    cur[0] = (uint8_t)(k->pk << 5 | k->fr << 2 | dst);
    for (int i = 0; i < k->pk; i++, o += 2)
        memcpy(cur + o, pinfo[i], 2);
    for (int i = 0; i < k->fr; i++, o += fs)
        memcpy(cur + o, finfo[i], (size_t)fs);
    memcpy(cur + o, body, (size_t)k->used);
    k->sec = realloc(k->sec, (size_t)(k->n + 1) * 2048);
    memcpy(k->sec[k->n++], cur, 2048);
    k->pk = k->fr = k->used = 0;
}
static void put_frame(disc *k, const uint8_t *d, uint32_t n, uint32_t time, bool dst)
{
    bool start = true;
    int fs = dst ? 4 : 3;
    while (n) {
        int room = 2048 - 1 - (k->pk + 1) * 2 - (k->fr + start) * fs - k->used;
        if (k->pk == 6 || room < 1) {
            flush(k, dst);
            continue;
        }
        int t = (uint32_t)room < n ? room : (int)n;
        int kind = 2;
        if (k->pk == 2 && rnd() % 4 == 0 && room > 40) { /* something else in between */
            kind = 3;
            t = 17;
        }
        pinfo[k->pk][0] = (uint8_t)((start && kind == 2) << 7 | kind << 3 | t >> 8);
        pinfo[k->pk++][1] = (uint8_t)t;
        if (kind == 3) {
            memset(body + k->used, 0xEE, 17);
            k->used += t;
            continue;
        }
        if (start) {
            uint8_t *f = finfo[k->fr++];
            f[0] = (uint8_t)(time / 4500);
            f[1] = (uint8_t)(time / 75 % 60);
            f[2] = (uint8_t)(time % 75);
            f[3] = 0;
        }
        start = false;
        memcpy(body + k->used, d, (size_t)t);
        k->used += t;
        d += t;
        n -= (uint32_t)t;
    }
}

static void tm(uint8_t *p, uint32_t t)
{
    p[0] = (uint8_t)(t / 4500);
    p[1] = (uint8_t)(t / 75 % 60);
    p[2] = (uint8_t)(t % 75);
}

/* Two tracks an area: frames 0 to 89 and 95 to 149. */
static buf image(uint8_t *const m[2], const int ch[2], bool dst, bool raw)
{
    disc k = {0};
    static uint8_t z[1 << 18];
    k.n = 600;
    k.sec = calloc(600, 2048);
    uint8_t *t = k.sec[510];
    memcpy(t, "SACDMTOC\1\24", 10);
    memcpy(t + 88, "TEST-0001       ", 16);
    memcpy(t + 120, "\x07\xD5\3\11", 4);
    memcpy(t + 136, "en\2", 3);
    uint8_t *x = k.sec[511];
    memcpy(x, "SACDText", 8);
    x[17] = 64;
    x[35] = 80;
    strcpy((char *)x + 64, "Test Album");
    strcpy((char *)x + 80, "Some Orchestra");
    for (int a = 0; a < 2; a++) {
        int at = a ? 560 : 540;
        uint32_t first = (uint32_t)k.n;
        for (uint32_t f = 0; f < FRAMES; f++) {
            const uint8_t *d = m[a] + (size_t)f * DSD_FRAME * (size_t)ch[a];
            if (dst)
                put_frame(&k, z, pack(d, ch[a], (int)f, z), f, true);
            else
                put_frame(&k, d, DSD_FRAME * (uint32_t)ch[a], f, false);
        }
        flush(&k, dst);
        t = k.sec[510];
        w32(t + 64 + a * 8, a ? 999999 : (uint32_t)at); /* the second area's first table can't be read */
        w32(t + 68 + a * 8, (uint32_t)at);
        t[85 + a * 2] = 5;
        uint8_t *h = k.sec[at];
        memcpy(h, a ? "MULCHTOC" : "TWOCHTOC", 8);
        h[11] = 5;
        h[20] = 4;
        h[21] = dst ? 0 : 2;
        h[32] = (uint8_t)ch[a];
        h[69] = 2;
        w32(h + 72, first);
        w32(h + 76, (uint32_t)k.n - 1);
        memcpy(h + 88, "en\2", 3);
        uint8_t *l = k.sec[at + 1], *u = k.sec[at + 2], *w = k.sec[at + 3];
        memcpy(l, "SACDTRL1", 8);
        w32(l + 8, first);
        w32(l + 12, first + 90);
        memcpy(u, "SACDTRL2", 8);
        tm(u + 1028, 90);
        tm(u + 12, 95);
        tm(u + 1032, 55);
        memcpy(w, "SACDTTxt", 8);
        w[9] = 0x20;
        memcpy(w + 0x20, "\2\0\0\0\1 Caf\xE9 / One\0\0\0\2 Someone\0", 30);
    }
    buf b = {0};
    for (int i = 0; i < k.n; i++) {
        if (raw) add(&b, NULL, 12);
        add(&b, k.sec[i], 2048);
        if (raw) add(&b, NULL, 4);
    }
    free(k.sec);
    return b;
}

static int32_t src_read(void *ctx, uint64_t off, void *out, uint32_t len)
{
    return (int32_t)mem_read(ctx, off, out, len);
}
static void check_image(buf *b, uint8_t *const m[2], const int ch[2])
{
    src_t f = {src_read, NULL, b, b->n};
    CHECK(arc_sacd_probe(&f, "x.iso"));
    archive_t *a = arc_sacd_open(&f, "x.iso");
    CHECK(a != NULL);
    if (!a) return;
    static const char *const names[2][2] = {{"Stereo/01 Caf\xC3\xA9 _ One.dff", "Stereo/Track 02.dff"},
                                            {"Multichannel/01 Caf\xC3\xA9 _ One.dff", "Multichannel/Track 02.dff"}};
    for (int i = 0; i < 2; i++)
        for (int t = 0; t < 2; t++) {
            int id = tree_find(&a->tree, names[i][t]);
            CHECK(id > 0);
            if (id <= 0) continue;
            const tnode *n = &a->tree.n[id];
            size_t want = (size_t)(t ? 55 : 90) * DSD_FRAME * (size_t)ch[i];
            uint8_t *d = calloc(1, n->size);
            CHECK(n->size > want && a->read(a, n, 0, d, (uint32_t)n->size) == (int32_t)n->size);
            const uint8_t *ref = m[i] + (size_t)(t ? 95 : 0) * DSD_FRAME * (size_t)ch[i];
            CHECK(!memcmp(d + n->size - want, ref, want));
            int wrong = 0;
            for (int k = 0; k < 30; k++) { /* pieces from anywhere */
                uint8_t p[5000];
                uint64_t off = rnd() % n->size;
                uint32_t len = rnd() % 5000 + 1;
                int32_t g = a->read(a, n, off, p, len);
                if (g != (int32_t)(len < n->size - off ? len : n->size - off) || memcmp(p, d + off, (size_t)g)) wrong++;
            }
            CHECK(!wrong);
            buf one = {d, n->size, n->size};
            dsd_t *p = dsd_open(mem_read, &one, one.n);
            CHECK(p && dsd_get_info(p)->channels == ch[i] && dsd_get_info(p)->frames == want / (size_t)ch[i] / 8);
            dsd_close(p);
            free(d);
        }
    char txt[2048] = "";
    int id = tree_find(&a->tree, "Album.txt");
    CHECK(id > 0 && a->read(a, &a->tree.n[id], 0, txt, sizeof(txt) - 1) > 0);
    CHECK(strstr(txt, "Title: Test Album\nArtist: Some Orchestra\nCatalogue number: TEST-0001\nDate: 2005-03-09\n"));
    archive_close(a);
}

static void save(const char *dir, const char *name, const buf *b)
{
    char p[1024];
    if (!dir) return;
    snprintf(p, sizeof(p), "%s/%s", dir, name);
    FILE *f = fopen(p, "wb");
    if (f) fwrite(b->d, 1, b->n, f), fclose(f);
}

int main(int argc, char **argv)
{
    int part = argc > 1 ? atoi(argv[1]) : -1;
    const char *dir = argc > 2 ? argv[2] : NULL;
    int ch[2] = {2, 6};
    uint8_t *m[2] = {music(2), music(6)};
    uint8_t *z = malloc(1 << 18), *o = malloc(DSD_FRAME * 6);
    dst_t *dst = dst_new();

    if (part > 0) goto images;
    for (int a = 0; a < 2; a++) {
        int wrong = 0;
        for (int f = 0; f < FRAMES; f++) { /* every kind of table: 96 mixes */
            const uint8_t *d = m[a] + (size_t)f * DSD_FRAME * (size_t)ch[a];
            uint32_t n = pack(d, ch[a], f, z);
            if (!dst_decode(dst, z, n, ch[a], o) || memcmp(o, d, DSD_FRAME * (size_t)ch[a])) wrong++;
        }
        CHECK(!wrong);
    }
    z[0] = 0; /* not packed */
    memcpy(z + 1, m[0], DSD_FRAME * 2);
    CHECK(dst_decode(dst, z, 1 + DSD_FRAME * 2, 2, o) && !memcmp(o, m[0], DSD_FRAME * 2));
    for (int i = 0; i < 300; i++) { /* damage must not crash it */
        uint32_t n = pack(m[0], 2, i, z);
        for (int k = 0; k < 4; k++)
            z[rnd() % (k < 2 ? 200 : n)] ^= (uint8_t)(1 << (rnd() & 7));
        dst_decode(dst, z, rnd() % n + 1, 2, o);
    }

    for (int a = 0; a < 2; a++) {
        buf f[3] = {dff(m[a], ch[a], false), dff(m[a], ch[a], true), dsf(m[a], ch[a])};
        dsd_info i[3];
        int16_t *p[3];
        for (int k = 0; k < 3; k++) {
            p[k] = pcm(&f[k], &i[k]);
            CHECK(p[k] && i[k].channels == ch[a] && i[k].rate == 44100 && i[k].frames == FRAMES * 588);
            CHECK(p[k] && !memcmp(p[k], p[0], i[0].frames * 2 * (size_t)ch[a]));
        }
        CHECK(!i[0].dst && i[1].dst && !strcmp(i[2].format, "DSF"));
        for (int c = 0; c < ch[a]; c++) {
            double db, noise;
            level(p[0], ch[a], c, 4410, 44100, 1000 + 500 * c, &db, &noise);
            if (dir) printf("%d channels, %d: tone %.2f dB, the rest %.1f dB\n", ch[a], c, db, noise);
            CHECK(fabs(db + 3.1) < 0.1 && noise < -70);
        }
        static const char *const nm[2][3] = {{"stereo.dff", "stereo-dst.dff", "stereo.dsf"},
                                             {"multi.dff", "multi-dst.dff", "multi.dsf"}};
        for (int k = 0; k < 3; k++) {
            save(dir, nm[a][k], &f[k]);
            for (int j = 0; j < 200; j++) { /* damaged headers */
                uint8_t old[256];
                memcpy(old, f[k].d, 256);
                f[k].d[rnd() % 160] ^= (uint8_t)rnd();
                dsd_t *d = dsd_open(mem_read, &f[k], j & 1 ? f[k].n : rnd() % 4000);
                int16_t t[64 * 6];
                if (d) dsd_read(d, t, 64), dsd_seek(d, 700), dsd_read(d, t, 64), dsd_close(d);
                memcpy(f[k].d, old, 256);
            }
            free(f[k].d);
            free(p[k]);
        }
    }

images:
    for (int k = part > 0 ? part - 1 : 0; k < (part < 0 ? 4 : part); k++) {
        buf b = image(m, ch, k & 1, k & 2);
        check_image(&b, m, ch);
        if (k < 2) save(dir, k ? "sacd-dst.iso" : "sacd.iso", &b);
        size_t sz = k & 2 ? 2064 : 2048;
        for (int j = 0; j < 45; j++) { /* damaged tables and sound */
            size_t at = (j % 3 == 0   ? 510
                         : j % 3 == 1 ? 540 + rnd() % 4
                                      : 600 + rnd() % 50) *
                            sz +
                        rnd() % (j & 1 ? 200 : 2048);
            uint8_t old = b.d[at];
            b.d[at] ^= (uint8_t)(rnd() | 1);
            src_t f = {src_read, NULL, &b, b.n};
            archive_t *a = arc_sacd_open(&f, "x");
            for (int i = 1; a && i < a->tree.count; i++)
                if (!a->tree.n[i].is_dir) a->read(a, &a->tree.n[i], rnd() % 200000, z, 12000);
            if (a) archive_close(a);
            b.d[at] = old;
        }
        free(b.d);
    }
    dst_free(dst);
    free(z);
    free(o);
    free(m[0]);
    free(m[1]);
    printf("%d checks, %d failed\n", done, bad);
    return bad != 0;
}
