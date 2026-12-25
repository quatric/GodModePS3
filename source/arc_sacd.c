/*
 * Super Audio CD images (.iso): the stereo and multichannel areas as folders of .dff files.
 *
 * Layout (Scarlet Book; checked against the sacd-ripper project's scarletbook.h): the master table is at sector 510,
 * texts after it. It points at one table for each area: its header, track sectors ("SACDTRL1"), track times
 * ("SACDTRL2") and titles ("SACDTTxt"). Sound sectors are {packets:3, frames:3, 0, DST:1}, 16 bits for each packet
 * {frame start:1, 0, kind:3, length:11}, a time code for each frame that starts here (minutes, seconds, 1/75 s; one
 * more byte with DST) and the packets. A frame is 1/75 s and goes on over as many packets as it takes.
 *
 * DST-packed music is unpacked while it is read, so every track is a plain DSDIFF file whose size is known beforehand.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "archive.h"
#include "dst.h"

#define SEC     2048
#define TOC     510
#define MAX_TOC 96
#define BATCH   16
#define MAX_DST 65536
#define HEAD    512 /* room for a .dff's header */

typedef struct {
    int ch, tracks;
    bool multi;
    uint32_t first, last;            /* sound sectors, both included */
    uint32_t start[256], len[256];   /* sectors of each track */
    uint32_t time[256], frames[256]; /* in 1/75 s */
    char title[256][128], artist[256][64];
} area_t;

typedef struct {
    int raw, skip; /* bytes a sector takes in the file, and those before its data */
    area_t *area[2];
    char *info;
    dst_t *dst;
    uint8_t *batch;
    uint32_t batch_at, batch_n;
    /* the frame in out, and where the one after it starts */
    int have_area;
    uint32_t have;
    uint32_t next_sec;
    int next_pkt;
    uint8_t *in, *out;
} sacd_t;

/* Some dumps keep each sector's 12-byte header and 4 check bytes. */
static bool find_master(const src_t *f, uint8_t *sec, int *raw, int *skip)
{
    static const int kind[2][2] = {{SEC, 0}, {2064, 12}};
    for (int i = 0; i < 2; i++) {
        *raw = kind[i][0];
        *skip = kind[i][1];
        if (f->size >= (uint64_t)(TOC + 10) * *raw && f->read(f->ctx, (uint64_t)TOC * *raw + *skip, sec, SEC) == SEC &&
            !memcmp(sec, "SACDMTOC", 8))
            return true;
    }
    return false;
}

bool arc_sacd_probe(const src_t *f, const char *name)
{
    uint8_t h[8];
    (void)name;
    if (f->size < (uint64_t)(TOC + 10) * SEC) return false;
    if (f->read(f->ctx, (uint64_t)TOC * SEC, h, 8) == 8 && !memcmp(h, "SACDMTOC", 8)) return true;
    return f->size >= (uint64_t)(TOC + 10) * 2064 && f->read(f->ctx, (uint64_t)TOC * 2064 + 12, h, 8) == 8 &&
           !memcmp(h, "SACDMTOC", 8);
}

static bool sectors(const src_t *f, const sacd_t *s, uint32_t at, uint32_t n, uint8_t *out)
{
    if ((uint64_t)(at + (uint64_t)n) * s->raw > f->size) return false;
    if (s->raw == SEC) return src_read_full(f, (uint64_t)at * SEC, out, n * SEC);
    for (uint32_t i = 0; i < n; i++)
        if (!src_read_full(f, (uint64_t)(at + i) * s->raw + s->skip, out + i * SEC, SEC)) return false;
    return true;
}

static const uint8_t *sector(archive_t *a, uint32_t at)
{
    sacd_t *s = a->priv;
    if (at - s->batch_at >= s->batch_n) {
        uint64_t all = a->base.size / s->raw;
        if (at >= all) return NULL;
        uint32_t n = all - at < BATCH ? (uint32_t)(all - at) : BATCH;
        s->batch_n = 0;
        if (!sectors(&a->base, s, at, n, s->batch)) return NULL;
        s->batch_at = at;
        s->batch_n = n;
    }
    return s->batch + (at - s->batch_at) * SEC;
}

/* Text to UTF-8. Latin is known; Japanese, Korean and Chinese sets are not, and give nothing unless it is plain ASCII.
 */
static void text(char *out, size_t cap, const uint8_t *p, const uint8_t *end, int set)
{
    size_t o = 0;
    bool latin = set <= 2 || set == 7;
    for (; p < end && *p; p++) {
        if (*p >= 0x80 && !latin) {
            out[0] = 0;
            return;
        }
        if (o + 3 > cap) break;
        if (*p < 0x20 || *p == 0x7F) {
            out[o++] = ' ';
        } else if (*p < 0x80) {
            out[o++] = (char)*p;
        } else {
            out[o++] = (char)(0xC0 | *p >> 6);
            out[o++] = (char)(0x80 | (*p & 0x3F));
        }
    }
    while (o && out[o - 1] == ' ')
        o--;
    out[o] = 0;
}

static uint32_t msf(const uint8_t *p)
{
    return (p[0] * 60u + p[1]) * 75 + p[2];
}

static area_t *read_area(const src_t *f, const sacd_t *s, uint32_t at, uint32_t size)
{
    if (!at || !size || size > MAX_TOC) return NULL;
    uint8_t *d = malloc(size * SEC);
    area_t *r = calloc(1, sizeof(*r));
    if (!d || !r || !sectors(f, s, at, size, d) || (memcmp(d, "TWOCHTOC", 8) && memcmp(d, "MULCHTOC", 8))) goto bad;
    r->multi = d[0] == 'M';
    r->ch = d[32];
    r->tracks = d[69];
    r->first = be32(d + 72);
    r->last = be32(d + 76);
    if (r->ch < 1 || r->ch > DST_MAX_CH || !r->tracks || r->last < r->first) goto bad;
    int set = d[90];
    bool lists = false, times = false, titles = false;
    for (uint32_t o = SEC; o + SEC <= size * SEC; o += SEC) {
        const uint8_t *p = d + o, *end = d + size * SEC;
        if (!memcmp(p, "SACDTRL1", 8)) {
            for (int i = 0; i < r->tracks; i++) {
                r->start[i] = be32(p + 8 + i * 4);
                r->len[i] = be32(p + 1028 + i * 4);
            }
            lists = true;
        } else if (!memcmp(p, "SACDTRL2", 8)) {
            for (int i = 0; i < r->tracks; i++) {
                r->time[i] = msf(p + 8 + i * 4);
                r->frames[i] = msf(p + 1028 + i * 4);
            }
            times = true;
        } else if (!memcmp(p, "SACDTTxt", 8) && !titles) { /* the first language */
            titles = true;
            for (int i = 0; i < r->tracks; i++) {
                uint32_t off = be16(p + 8 + i * 2);
                if (!off || p + off + 4 >= end) continue;
                const uint8_t *q = p + off;
                int n = *q;
                q += 4;
                while (n-- && q + 2 < end) {
                    int kind = *q;
                    q += 2;
                    if (kind == 1) text(r->title[i], sizeof(r->title[i]), q, end, set);
                    if (kind == 2) text(r->artist[i], sizeof(r->artist[i]), q, end, set);
                    while (q < end && *q)
                        q++;
                    while (q < end && !*q)
                        q++;
                }
            }
        }
    }
    if (!lists || !times) goto bad;
    free(d);
    return r;
bad:
    free(d);
    free(r);
    return NULL;
}

/* ---------------------------------------------------------------- sound */

typedef struct {
    int n;
    bool dst;
    struct {
        bool start;
        int kind, off, len;
        uint32_t time; /* where a frame starts */
    } p[7];
} pkts;

static bool parse(const uint8_t *s, pkts *k)
{
    int n = s[0] >> 5, frames = s[0] >> 2 & 7, seen = 0;
    k->dst = s[0] & 1;
    int fsize = k->dst ? 4 : 3, off = 1 + n * 2 + frames * fsize;
    const uint8_t *fi = s + 1 + n * 2;
    k->n = 0;
    for (int i = 0; i < n; i++) {
        uint32_t v = be16(s + 1 + i * 2);
        k->p[i].start = v >> 15;
        k->p[i].kind = v >> 11 & 7;
        k->p[i].len = v & 0x7FF;
        k->p[i].off = off;
        off += k->p[i].len;
        if (off > SEC) return false;
        if (k->p[i].kind != 2) k->p[i].start = false;
        if (k->p[i].start) {
            if (seen >= frames) return false;
            k->p[i].time = msf(fi + seen++ * fsize);
        }
    }
    k->n = n;
    return true;
}

/* The first frame start at or after sector at (up to end): its sector, packet and time. */
static bool next_start(archive_t *a, uint32_t at, uint32_t end, uint32_t *sec, int *pkt, uint32_t *time)
{
    pkts k;
    for (; at <= end; at++) {
        const uint8_t *s = sector(a, at);
        if (!s) return false;
        if (!parse(s, &k)) continue;
        for (int i = 0; i < k.n; i++)
            if (k.p[i].start) {
                *sec = at;
                *pkt = i;
                *time = k.p[i].time;
                return true;
            }
    }
    return false;
}

/* Finds the frame with this time. */
static bool find_frame(archive_t *a, const area_t *r, uint32_t want, uint32_t *sec, int *pkt)
{
    uint32_t lo = r->first, hi = r->last, s, t;
    int p;
    while (lo < hi) { /* the last sector whose first frame start isn't after it */
        uint32_t mid = lo + (hi - lo + 1) / 2;
        if (next_start(a, mid, r->last, &s, &p, &t) && t <= want)
            lo = mid;
        else
            hi = mid - 1;
    }
    pkts k;
    for (uint32_t at = lo; at <= r->last && at < lo + 64; at++) {
        const uint8_t *d = sector(a, at);
        if (!d) return false;
        if (!parse(d, &k)) continue;
        for (int i = 0; i < k.n; i++)
            if (k.p[i].start) {
                if (k.p[i].time > want) return false;
                if (k.p[i].time == want) {
                    *sec = at;
                    *pkt = i;
                    return true;
                }
            }
    }
    return false;
}

/* The frame with this time into s->out; silence when it is missing or damaged. False when the file can't be read. */
static bool load_frame(archive_t *a, int ai, uint32_t time)
{
    sacd_t *s = a->priv;
    const area_t *r = s->area[ai];
    uint32_t want = DSD_FRAME * (uint32_t)r->ch, got = 0, at = s->next_sec;
    int pk = s->next_pkt;
    bool on = s->have_area == ai && s->have + 1 == time && at;
    if (s->have_area == ai && s->have == time) return true;
    pkts k;
    if (on) { /* reading on: make sure the next one is it */
        const uint8_t *d = sector(a, at);
        on = d && parse(d, &k) && pk < k.n && k.p[pk].start && k.p[pk].time == time;
    }
    s->have_area = -1;
    s->next_sec = 0;
    bool found = on || find_frame(a, r, time, &at, &pk), packed = false, first = true, full = false;
    if (!found && !sector(a, r->first)) return false;
    for (uint32_t sec = at; found && !full && sec <= r->last; sec++) {
        const uint8_t *d = sector(a, sec);
        if (!d) return false;
        if (!parse(d, &k)) break;
        for (int i = first ? pk : 0; i < k.n; i++) {
            if (k.p[i].kind != 2) continue;
            if (k.p[i].start && !first) {
                s->next_sec = sec;
                s->next_pkt = i;
                full = true;
                break;
            }
            if (first) packed = k.dst;
            first = false;
            if (got + (uint32_t)k.p[i].len > MAX_DST) {
                full = true;
                break;
            }
            memcpy(s->in + got, d + k.p[i].off, (size_t)k.p[i].len);
            got += (uint32_t)k.p[i].len;
        }
    }
    if (packed && !s->dst) s->dst = dst_new();
    if (packed && s->dst && dst_decode(s->dst, s->in, got, r->ch, s->out)) {
    } else if (!packed && got >= want) {
        memcpy(s->out, s->in, want);
    } else {
        memset(s->out, 0x69, want);
    }
    s->have_area = ai;
    s->have = time;
    return true;
}

/* ---------------------------------------------------------------- the .dff files */

static uint8_t *put(uint8_t *p, const char *id, uint64_t size)
{
    memcpy(p, id, 4);
    for (int i = 0; i < 8; i++)
        p[4 + i] = (uint8_t)(size >> (56 - i * 8));
    return p + 12;
}

static uint8_t *put_text(uint8_t *p, const char *id, const char *t)
{
    uint32_t n = (uint32_t)strlen(t);
    if (!n) return p;
    p = put(p, id, 4 + n);
    memset(p, 0, 4 + n + 1);
    p[3] = (uint8_t)n;
    memcpy(p + 4, t, n);
    return p + 4 + n + (n & 1);
}

/* Returns the length. */
static uint32_t dff_head(const area_t *r, int t, uint8_t h[HEAD])
{
    static const char *const spk[7] = {
        "", "C   ", "SLFTSRGT", "MLFTMRGTC   ", "MLFTMRGTLS  RS  ", "MLFTMRGTC   LS  RS  ", "MLFTMRGTC   LFE LS  RS  "};
    uint32_t ch = (uint32_t)r->ch, cl = 2 + ch * 4;
    uint64_t data = (uint64_t)r->frames[t] * DSD_FRAME * ch;
    memset(h, 0, HEAD);
    uint8_t *p = put(h, "FRM8", 0);
    memcpy(p, "DSD ", 4);
    p = put(p + 4, "FVER", 4);
    p[0] = 1;
    p[1] = 5;
    uint8_t *prop = p + 4;
    p = put(prop, "PROP", 0);
    memcpy(p, "SND ", 4);
    p = put(p + 4, "FS  ", 4);
    p[1] = 0x2B; /* 2822400 */
    p[2] = 0x11;
    p = put(p + 4, "CHNL", cl);
    p[1] = (uint8_t)ch;
    memcpy(p + 2, spk[ch], ch * 4);
    p = put(p + cl, "CMPR", 20);
    memcpy(p, "DSD \016not compressed", 19);
    p += 20;
    put(prop, "PROP", (uint64_t)(p - prop - 12));
    if (r->title[t][0] || r->artist[t][0]) {
        uint8_t *in = p;
        p = put_text(p + 12, "DIAR", r->artist[t]);
        p = put_text(p, "DITI", r->title[t]);
        put(in, "DIIN", (uint64_t)(p - in - 12));
    }
    p = put(p, "DSD ", data);
    put(h, "FRM8", (uint64_t)(p - h - 12) + data);
    return (uint32_t)(p - h);
}

/* a: area * 256 + track; b: the header's length. The text file has b = 0. */
static int32_t sacd_read(archive_t *a, const tnode *n, uint64_t off, void *buf, uint32_t len)
{
    sacd_t *s = a->priv;
    uint8_t *o = buf;
    uint32_t done = 0;
    if (off >= n->size) return 0;
    if (len > n->size - off) len = (uint32_t)(n->size - off);
    if (!n->b) {
        memcpy(o, s->info + off, len);
        return (int32_t)len;
    }
    int ai = (int)(n->a >> 8), t = (int)(n->a & 255);
    const area_t *r = s->area[ai];
    uint32_t fs = DSD_FRAME * (uint32_t)r->ch;
    if (off < n->b) {
        uint8_t h[HEAD];
        dff_head(r, t, h);
        done = n->b - off < len ? (uint32_t)(n->b - off) : len;
        memcpy(o, h + off, done);
    }
    while (done < len) {
        uint64_t at = off + done - n->b;
        uint32_t in = (uint32_t)(at % fs), take = fs - in < len - done ? fs - in : len - done;
        if (!load_frame(a, ai, r->time[t] + (uint32_t)(at / fs))) return done ? (int32_t)done : -1;
        memcpy(o + done, s->out + in, take);
        done += take;
    }
    return (int32_t)done;
}

static void sacd_free(sacd_t *s)
{
    if (!s) return;
    dst_free(s->dst);
    free(s->area[0]);
    free(s->area[1]);
    free(s->info);
    free(s->batch);
    free(s->in);
    free(s->out);
    free(s);
}
static void sacd_destroy(archive_t *a)
{
    sacd_free(a->priv);
}

static size_t add(char *b, size_t at, size_t cap, const char *what, const char *v)
{
    int n = v[0] ? snprintf(b + at, cap - at, "%s%s\n", what, v) : 0;
    return n > 0 && at + (size_t)n < cap ? at + (size_t)n : at;
}

/* Album.txt: the disc's texts and the tracks. */
static void make_info(const src_t *f, sacd_t *s, const uint8_t *m)
{
    size_t cap = 65536, at = 0;
    char v[256], w[288];
    uint8_t *t = malloc(SEC);
    char *b = malloc(cap);
    if (t && b && sectors(f, s, TOC + 1, 1, t) && !memcmp(t, "SACDText", 8)) {
        static const char *const what[4] = {"Title: ", "Artist: ", "Publisher: ", "Copyright: "};
        for (int i = 0; i < 4; i++) { /* the disc's own, or else the album's */
            uint32_t o = be16(t + 32 + i * 2);
            if (!o || o >= SEC) o = be16(t + 16 + i * 2);
            if (!o || o >= SEC) continue;
            text(v, sizeof(v), t + o, t + SEC, m[138]);
            at = add(b, at, cap, what[i], v);
        }
    }
    if (b) {
        text(v, 17, m + 88, m + 104, 2);
        at = add(b, at, cap, "Catalogue number: ", v);
        if (be16(m + 120)) {
            snprintf(v, sizeof(v), "%04u-%02u-%02u", (unsigned)be16(m + 120), m[122], m[123]);
            at = add(b, at, cap, "Date: ", v);
        }
        for (int i = 0; i < 2; i++) {
            const area_t *r = s->area[i];
            if (!r) continue;
            snprintf(w, sizeof(w), "\n%s, %d channel%s", r->multi ? "Multichannel" : "Stereo", r->ch,
                     r->ch > 1 ? "s" : "");
            at = add(b, at, cap, w, "\n");
            for (int k = 0; k < r->tracks; k++) {
                uint32_t sc = r->frames[k] / 75;
                snprintf(w, sizeof(w), "%2d. %s%s%s (%u:%02u)", k + 1, r->title[k][0] ? r->title[k] : "Track",
                         r->artist[k][0] ? " - " : "", r->artist[k], (unsigned)(sc / 60), (unsigned)(sc % 60));
                at = add(b, at, cap, "", w);
            }
        }
        b[at] = 0;
    }
    free(t);
    s->info = b;
}

archive_t *arc_sacd_open(const src_t *f, const char *name)
{
    uint8_t *m = malloc(SEC);
    sacd_t *s = calloc(1, sizeof(*s));
    archive_t *a = NULL;
    (void)name;
    if (!m || !s || !find_master(f, m, &s->raw, &s->skip)) goto bad;
    for (int i = 0; i < 2; i++) { /* each table is there twice */
        uint32_t n = be16(m + 84 + i * 2);
        s->area[i] = read_area(f, s, be32(m + 64 + i * 8), n);
        if (!s->area[i]) s->area[i] = read_area(f, s, be32(m + 68 + i * 8), n);
    }
    s->have_area = -1;
    s->batch = malloc(BATCH * SEC);
    s->in = malloc(MAX_DST);
    s->out = malloc(DSD_FRAME * DST_MAX_CH);
    if ((!s->area[0] && !s->area[1]) || !s->batch || !s->in || !s->out || !(a = archive_alloc("SACD"))) goto bad;
    make_info(f, s, m);
    for (int i = 0; i < 2; i++) {
        const area_t *r = s->area[i];
        if (!r) continue;
        int dir = tree_add(&a->tree, 0, r->multi ? "Multichannel" : "Stereo", true, 0, 0, 0, 0);
        for (int t = 0; dir >= 0 && t < r->tracks; t++) {
            uint8_t h[HEAD];
            char nm[160];
            if (!r->frames[t]) continue;
            uint32_t hl = dff_head(r, t, h);
            if (r->title[t][0])
                snprintf(nm, sizeof(nm), "%02d %s.dff", t + 1, r->title[t]);
            else
                snprintf(nm, sizeof(nm), "Track %02d.dff", t + 1);
            tree_clean_name(nm);
            tree_add(&a->tree, dir, nm, false, hl + (uint64_t)r->frames[t] * DSD_FRAME * (uint32_t)r->ch,
                     (uint64_t)i << 8 | t, hl, 0);
        }
    }
    if (s->info && s->info[0]) tree_add(&a->tree, 0, "Album.txt", false, strlen(s->info), 0, 0, 0);
    free(m);
    a->base = a->src = *f;
    a->priv = s;
    a->read = sacd_read;
    a->destroy = sacd_destroy;
    return a;
bad:
    free(m);
    sacd_free(s);
    return NULL;
}
