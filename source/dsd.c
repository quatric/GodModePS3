/*
 * DSD files to PCM. One bit at 2.8 MHz becomes 16 bits at 44.1 kHz in three filters: 8 to 1 straight from the bits (a
 * table for each byte of the window), 4 to 1, and 2 to 1, which keeps up to 20 kHz. SACD's 0 dB is half of what DSD can
 * hold and its peaks may reach 71% of it, so the music is raised by 3 dB, the most that never clips a disc that keeps
 * to that.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "dsd.h"
#include "dst.h"

#define T1    96 /* taps of each filter */
#define T2    56
#define T3    144
#define CHMAX 6
#define GAIN  1.4f
#define PRE   96 /* PCM frames run through the filters before a position that was jumped to: they look back 81 */

typedef struct {
    uint8_t past[T1 / 8 * 2]; /* each window twice over, so it is always in one piece */
    float d2[T2 * 2], d3[T3 * 2];
    int p1, p2, p3;
} chan;

struct dsd {
    dsd_read_fn read;
    void *ctx;
    uint64_t size;
    dsd_info info;
    uint64_t data, bytes; /* where the sound starts; bytes a channel */
    uint64_t pos;         /* the next byte of each channel */
    bool lsb;             /* DSF: the first sample is the lowest bit */
    uint32_t block;       /* DSF: bytes of one channel in a row */

    dst_t *dst;
    uint64_t data_end, next_at, *mark; /* DST: chunks' end, the next frame's chunk, and that of every 75th frame */
    uint32_t next_frame, frames, marks, have; /* have: the frame in buf, + 1 */

    uint8_t *buf; /* a stretch of sound, a byte of each channel in turn */
    uint8_t *raw;
    uint32_t raw_cap;
    uint64_t buf_pos;
    uint32_t buf_len;
    chan ch[CHMAX];
    uint32_t seed;
};

static float tab1[T1 / 8][256], fir2[T2], fir3[T3];
static uint8_t rev[256];
static bool ready;

static double bessel(double x)
{
    double s = 1, t = 1;
    for (int k = 1; k < 40; k++) {
        t *= x / (2 * k) * (x / (2 * k));
        s += t;
    }
    return s;
}

/* A Kaiser-windowed low-pass; cut is a part of the input's rate. */
static void lowpass(double *h, int n, double cut, double beta)
{
    double sum = 0;
    for (int i = 0; i < n; i++) {
        double x = i - (n - 1) / 2.0, w = 2 * i / (double)(n - 1) - 1;
        h[i] = (x == 0 ? 2 * cut : sin(2 * M_PI * cut * x) / (M_PI * x)) * bessel(beta * sqrt(1 - w * w));
        sum += h[i];
    }
    for (int i = 0; i < n; i++)
        h[i] /= sum;
}

static void make_filters(void)
{
    double h[T3];
    if (ready) return;
    lowpass(h, T1, 170.0 / 2822.4, 12);
    for (int b = 0; b < T1 / 8; b++)
        for (int v = 0; v < 256; v++) {
            double s = 0;
            for (int i = 0; i < 8; i++)
                s += v >> (7 - i) & 1 ? h[b * 8 + i] : -h[b * 8 + i];
            tab1[b][v] = (float)s;
        }
    lowpass(h, T2, 42.0 / 352.8, 10);
    for (int i = 0; i < T2; i++)
        fir2[i] = (float)h[i];
    lowpass(h, T3, 22.05 / 88.2, 9.5);
    for (int i = 0; i < T3; i++)
        fir3[i] = (float)h[i];
    for (int i = 0; i < 256; i++)
        for (int k = 0; k < 8; k++)
            if (i >> k & 1) rev[i] |= (uint8_t)(128 >> k);
    ready = true;
}

static inline float fir(const float *x, const float *h, int n)
{
    float a = 0, b = 0, c = 0, d = 0, e = 0, f = 0, g = 0, i = 0;
    for (int k = 0; k < n; k += 8) {
        a += x[k] * h[k];
        b += x[k + 1] * h[k + 1];
        c += x[k + 2] * h[k + 2];
        d += x[k + 3] * h[k + 3];
        e += x[k + 4] * h[k + 4];
        f += x[k + 5] * h[k + 5];
        g += x[k + 6] * h[k + 6];
        i += x[k + 7] * h[k + 7];
    }
    return a + b + c + d + e + f + g + i;
}

static inline void put1(float *x, int *p, int n, float v)
{
    x[*p] = x[*p + n] = v;
    if (++*p == n) *p = 0;
}

/* Eight bytes of one channel in, one sample out. */
static float step(chan *c, const uint8_t *in, int stride)
{
    const int n1 = T1 / 8;
    for (int i = 0; i < 8; i++) {
        c->past[c->p1] = c->past[c->p1 + n1] = in[i * stride];
        if (++c->p1 == n1) c->p1 = 0;
        const uint8_t *w = c->past + c->p1;
        float s = 0;
        for (int b = 0; b < n1; b += 4)
            s += tab1[b][w[b]] + tab1[b + 1][w[b + 1]] + tab1[b + 2][w[b + 2]] + tab1[b + 3][w[b + 3]];
        put1(c->d2, &c->p2, T2, s);
        if ((i & 3) == 3) put1(c->d3, &c->p3, T3, fir(c->d2 + c->p2, fir2, T2));
    }
    return fir(c->d3 + c->p3, fir3, T3);
}

static void quiet(dsd_t *d)
{
    memset(d->ch, 0, sizeof(d->ch));
    for (int i = 0; i < CHMAX; i++)
        memset(d->ch[i].past, 0x69, sizeof(d->ch[i].past)); /* DSD's silence */
}

/* ---------------------------------------------------------------- the files */

static bool rd(dsd_t *d, uint64_t off, void *buf, uint32_t len)
{
    uint8_t *p = buf;
    while (len) {
        long n = d->read(d->ctx, off, p, len);
        if (n <= 0) return false;
        p += n;
        off += (uint64_t)n;
        len -= (uint32_t)n;
    }
    return true;
}
static uint64_t be(const uint8_t *p, int n)
{
    uint64_t v = 0;
    while (n--)
        v = v << 8 | *p++;
    return v;
}
static uint64_t le(const uint8_t *p, int n)
{
    uint64_t v = 0;
    while (n--)
        v = v << 8 | p[n];
    return v;
}

bool dsd_is_file(const uint8_t *h, uint32_t n)
{
    return (n >= 32 && !memcmp(h, "DSD ", 4) && le(h + 4, 8) == 28 && !memcmp(h + 28, "fmt ", 4)) ||
           (n >= 16 && !memcmp(h, "FRM8", 4) && !memcmp(h + 12, "DSD ", 4));
}

static bool open_dsf(dsd_t *d)
{
    uint8_t h[92];
    if (!rd(d, 0, h, sizeof(h)) || le(h + 32, 8) != 52 || memcmp(h + 80, "data", 4) || le(h + 44, 4) != 0) return false;
    d->info.format = "DSF";
    d->info.channels = (int)le(h + 52, 4);
    d->info.dsd_rate = (uint32_t)le(h + 56, 4);
    uint32_t bits = (uint32_t)le(h + 60, 4);
    if (bits != 1 && bits != 8) return false;
    d->lsb = bits == 1;
    d->bytes = le(h + 64, 8) / 8;
    d->block = (uint32_t)le(h + 72, 4);
    d->data = 92;
    if (!d->block || d->block > 65536 || (d->block & 7) || d->info.channels < 1 || d->info.channels > CHMAX)
        return false;
    uint64_t room = (d->size - d->data) / ((uint64_t)d->block * (uint64_t)d->info.channels) * d->block;
    if (d->bytes > room) d->bytes = room;
    return true;
}

static bool open_dff(dsd_t *d)
{
    uint8_t h[24];
    char cmpr[4] = "";
    d->info.format = "DFF";
    for (uint64_t at = 16; at + 12 <= d->size && !d->data;) {
        if (!rd(d, at, h, 12)) return false;
        uint64_t n = be(h + 4, 8), body = at + 12;
        if (n > d->size - body) n = d->size - body; /* cut short: play what is there */
        if (!memcmp(h, "PROP", 4)) {
            for (uint64_t q = body + 4; q + 12 <= body + n;) {
                if (!rd(d, q, h, 12)) return false;
                uint64_t m = be(h + 4, 8);
                uint8_t v[4];
                if (m > body + n - q - 12 || (m >= 4 && !rd(d, q + 12, v, 4))) return false;
                if (m >= 4 && !memcmp(h, "FS  ", 4)) d->info.dsd_rate = (uint32_t)be(v, 4);
                if (m >= 2 && !memcmp(h, "CHNL", 4)) d->info.channels = (int)be(v, 2);
                if (m >= 4 && !memcmp(h, "CMPR", 4)) memcpy(cmpr, v, 4);
                q += 12 + m + (m & 1);
            }
        } else if (!memcmp(h, "DSD ", 4)) {
            if (d->info.channels < 1) return false;
            d->data = body;
            d->bytes = n / (uint64_t)d->info.channels;
        } else if (!memcmp(h, "DST ", 4)) {
            if (!rd(d, body, h, 18) || memcmp(h, "FRTE", 4)) return false;
            d->frames = (uint32_t)be(h + 12, 4);
            d->data = d->next_at = body + 12 + be(h + 4, 8);
            d->data_end = body + n;
            d->bytes = (uint64_t)d->frames * DSD_FRAME;
            d->info.dst = true;
        }
        at = body + n + (n & 1);
    }
    if (!d->data || d->info.channels < 1 || d->info.channels > CHMAX) return false;
    if (memcmp(cmpr, d->info.dst ? "DST " : "DSD ", 4)) return false;
    if (!d->info.dst) return true;
    d->marks = d->frames / 75 + 1;
    d->dst = dst_new();
    d->mark = calloc(d->marks, sizeof(*d->mark));
    return d->dst && d->mark && d->frames && d->info.dsd_rate == 2822400;
}

dsd_t *dsd_open(dsd_read_fn read, void *ctx, uint64_t size)
{
    uint8_t h[32];
    dsd_t *d = calloc(1, sizeof(*d));
    if (!d) return NULL;
    d->read = read;
    d->ctx = ctx;
    d->size = size;
    if (size < 128 || !rd(d, 0, h, sizeof(h)) || !dsd_is_file(h, sizeof(h)) ||
        !(h[0] == 'D' ? open_dsf(d) : open_dff(d)) || d->info.dsd_rate < 2822400 || d->info.dsd_rate > 11289600 * 2u ||
        !(d->buf = malloc((d->block > DSD_FRAME ? d->block : DSD_FRAME) * (size_t)d->info.channels))) {
        dsd_close(d);
        return NULL;
    }
    d->info.rate = (int)(d->info.dsd_rate / 64);
    d->info.frames = d->bytes / 8;
    d->seed = 1;
    make_filters();
    quiet(d);
    return d;
}

const dsd_info *dsd_get_info(const dsd_t *d)
{
    return &d->info;
}

/* DST frame n into buf; a damaged one is silent. False at the end. */
static bool load_dst(dsd_t *d, uint32_t n)
{
    uint8_t h[12];
    if (n >= d->frames) return false;
    if (n < d->next_frame) { /* back: from the nearest mark */
        uint32_t m = n / 75;
        while (m && !d->mark[m])
            m--;
        d->next_frame = m * 75;
        d->next_at = m ? d->mark[m] : d->data;
    } else if (d->mark[n / 75] && n / 75 * 75 > d->next_frame) {
        d->next_frame = n / 75 * 75;
        d->next_at = d->mark[n / 75];
    }
    while (d->next_at + 12 <= d->data_end && rd(d, d->next_at, h, 12)) {
        uint64_t len = be(h + 4, 8), body = d->next_at + 12;
        if (len > d->data_end - body) return false;
        if (!memcmp(h, "DSTF", 4)) {
            uint32_t f = d->next_frame++;
            if (f % 75 == 0) d->mark[f / 75] = d->next_at;
            if (f == n) {
                d->next_at = body + len + (len & 1);
                if (len > 1u << 20) return false;
                if (len > d->raw_cap) {
                    uint8_t *r = realloc(d->raw, (size_t)len);
                    if (!r) return false;
                    d->raw = r;
                    d->raw_cap = (uint32_t)len;
                }
                if (!rd(d, body, d->raw, (uint32_t)len)) return false;
                if (!dst_decode(d->dst, d->raw, (uint32_t)len, d->info.channels, d->buf))
                    memset(d->buf, 0x69, DSD_FRAME * (size_t)d->info.channels);
                return true;
            }
        }
        d->next_at = body + len + (len & 1);
    }
    return false;
}

/* The stretch with byte pos of each channel, into buf. */
static bool load(dsd_t *d)
{
    int nc = d->info.channels;
    if (d->pos >= d->bytes) return false;
    if (d->info.dst) {
        uint32_t n = (uint32_t)(d->pos / DSD_FRAME);
        d->buf_len = 0;
        if (!load_dst(d, n)) return false;
        d->buf_pos = (uint64_t)n * DSD_FRAME;
        d->buf_len = DSD_FRAME;
        return true;
    }
    uint32_t len = d->block ? d->block : DSD_FRAME;
    uint64_t at = d->pos / len * len;
    uint32_t n = d->bytes - at < len ? (uint32_t)(d->bytes - at) : len;
    d->buf_len = 0;
    if (!d->block) {
        if (!rd(d, d->data + at * (uint64_t)nc, d->buf, n * (uint32_t)nc)) return false;
    } else {
        if (!d->raw && !(d->raw = malloc(len))) return false;
        for (int c = 0; c < nc; c++) {
            if (!rd(d, d->data + (at * (uint64_t)nc) + (uint64_t)c * len, d->raw, n)) return false;
            for (uint32_t i = 0; i < n; i++)
                d->buf[i * (uint32_t)nc + (uint32_t)c] = d->lsb ? rev[d->raw[i]] : d->raw[i];
        }
    }
    d->buf_pos = at;
    d->buf_len = n;
    return true;
}

static float dither(dsd_t *d) /* two uniform ones: -1 .. 1, mostly near 0 */
{
    uint32_t a = d->seed = d->seed * 1664525u + 1013904223u, b = d->seed = d->seed * 1664525u + 1013904223u;
    return ((float)(a >> 16) - (float)(b >> 16)) / 65536.0f;
}

uint32_t dsd_read(dsd_t *d, int16_t *out, uint32_t frames)
{
    int nc = d->info.channels;
    uint32_t done = 0;
    while (done < frames) {
        if (d->pos < d->buf_pos || d->pos + 8 > d->buf_pos + d->buf_len) {
            if (!load(d) || d->pos + 8 > d->buf_pos + d->buf_len) break;
        }
        const uint8_t *in = d->buf + (d->pos - d->buf_pos) * (uint64_t)nc;
        for (int c = 0; c < nc; c++) {
            float v = step(&d->ch[c], in + c, nc);
            if (!out) continue;
            v = v * (GAIN * 32767.0f) + dither(d);
            *out++ = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : lrintf(v));
        }
        d->pos += 8;
        done++;
    }
    return done;
}

bool dsd_seek(dsd_t *d, uint64_t frame)
{
    if (frame >= d->info.frames) return false;
    uint32_t pre = frame < PRE ? (uint32_t)frame : PRE;
    d->pos = (frame - pre) * 8;
    quiet(d);
    return !pre || dsd_read(d, NULL, pre) == pre;
}

void dsd_close(dsd_t *d)
{
    if (!d) return;
    dst_free(d->dst);
    free(d->mark);
    free(d->raw);
    free(d->buf);
    free(d);
}
