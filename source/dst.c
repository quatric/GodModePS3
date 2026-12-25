/*
 * DST decoder. Every bit of every channel is predicted by a filter of up to 128 taps over the bits before it; what an
 * arithmetic coder then carries is whether the prediction was right, with a probability that depends on how sure the
 * filter was. The format's facts (field sizes, tables) were checked against FFmpeg's dstdec.c.
 */
#include <stdlib.h>
#include <string.h>

#include "dst.h"

#define MAX_SETS (2 * DST_MAX_CH)

typedef struct {
    int n, len[MAX_SETS];
    int v[MAX_SETS][128];
} set_table;

struct dst {
    const uint8_t *in;
    uint32_t bits, pos;
    uint32_t a, c;
    set_table filt, prob;
    uint16_t sum[MAX_SETS][16][256]; /* a filter's part for each byte of the past 128 bits (signed, modulo 65536) */
    uint8_t odds[MAX_SETS][64];      /* prob, with the last value going on */
};

dst_t *dst_new(void)
{
    return calloc(1, sizeof(dst_t));
}
void dst_free(dst_t *d)
{
    free(d);
}

/* Past the end there are zeros, which the arithmetic coder may look at. */
static inline uint32_t bit(dst_t *d)
{
    uint32_t p = d->pos++;
    return p < d->bits ? d->in[p >> 3] >> (7 - (p & 7)) & 1 : 0;
}
static uint32_t get(dst_t *d, int n)
{
    uint32_t v = 0;
    while (n--)
        v = v << 1 | bit(d);
    return v;
}
static int get_signed(dst_t *d, int n)
{
    int v = (int)get(d, n);
    return v >> (n - 1) ? v - (1 << n) : v;
}
static int bits_of(int n) /* to tell n values and one more apart */
{
    int b = 0;
    while (n) {
        b++;
        n >>= 1;
    }
    return b;
}

/* Which set each channel uses: one for all, or a number each, where the next unused number makes a new set. */
static bool read_map(dst_t *d, set_table *t, int *map, int ch)
{
    t->n = 1;
    memset(map, 0, sizeof(int) * DST_MAX_CH);
    if (bit(d)) return true;
    for (int i = 1; i < ch; i++) {
        map[i] = (int)get(d, bits_of(t->n));
        if (map[i] > t->n) return false;
        if (map[i] == t->n && ++t->n >= MAX_SETS) return false;
    }
    return true;
}

/* The sets: as they are, or each value as what is left after predicting it from the one to three before it. */
static bool read_sets(dst_t *d, set_table *t, const int8_t pred[3][3], int len_bits, int val_bits, bool sgn)
{
    int off = sgn ? 0 : 1;
    for (int i = 0; i < t->n; i++) {
        int *v = t->v[i], n = t->len[i] = (int)get(d, len_bits) + 1, plain = n, order = 0, k = 0;
        bool coded = bit(d);
        if (coded) {
            order = (int)get(d, 2) + 1;
            if (order > 3) return false;
            plain = order;
        }
        for (int j = 0; j < plain; j++)
            v[j] = (sgn ? get_signed(d, val_bits) : (int)get(d, val_bits)) + off;
        if (!coded) continue;
        k = (int)get(d, 3);
        for (int j = order; j < n; j++) {
            int x = 0, r = 0;
            for (int m = 0; m < order; m++)
                x += pred[order - 1][m] * v[j - m - 1];
            while (!bit(d)) { /* Rice code: zeros, a one, k bits, and a sign unless it is 0 */
                if (d->pos >= d->bits) return false;
                r++;
            }
            if (r > 0xFFFF) return false;
            r = r << k | (int)get(d, k);
            if (r && bit(d)) r = -r;
            v[j] = x >= 0 ? r - (x + 4) / 8 : r + (-x + 3) / 8;
            if (sgn ? v[j] < -32768 || v[j] > 32767 : v[j] < off || v[j] >= off + (1 << val_bits)) return false;
        }
    }
    return true;
}

static inline uint32_t ac_bit(dst_t *d, uint32_t p)
{
    uint32_t q = (d->a >> 8 | (d->a >> 7 & 1)) * p, rest = d->a - q;
    uint32_t e = d->c < rest;
    if (e) {
        d->a = rest;
    } else {
        d->a = q;
        d->c -= rest;
    }
    while (d->a < 2048) {
        d->a <<= 1;
        d->c = d->c << 1 | bit(d);
    }
    return e;
}

static bool make_sums(dst_t *d)
{
    for (int i = 0; i < d->filt.n; i++)
        for (int j = 0; j < 16; j++) {
            int n = d->filt.len[i] - j * 8;
            const int *v = d->filt.v[i] + j * 8;
            if (n > 8) n = 8;
            for (int k = 0; k < 256; k++) {
                int s = 0;
                for (int l = 0; l < n; l++)
                    s += k >> l & 1 ? v[l] : -v[l];
                if (s < -32768 || s > 32767) return false;
                d->sum[i][j][k] = (uint16_t)s;
            }
        }
    return true;
}

bool dst_decode(dst_t *d, const uint8_t *in, uint32_t len, int ch, uint8_t *out)
{
    static const int8_t FP[3][3] = {{-8}, {-16, 8}, {-9, -5, 6}}, PP[3][3] = {{-8}, {-16, 8}, {-24, 24, -8}};
    int fmap[DST_MAX_CH], pmap[DST_MAX_CH], half[DST_MAX_CH];
    if (len < 2 || ch < 1 || ch > DST_MAX_CH) return false;
    d->in = in;
    d->bits = len * 8;
    d->pos = 0;
    if (!bit(d)) { /* not packed */
        bit(d);
        if (get(d, 6)) return false;
        uint32_t want = DSD_FRAME * (uint32_t)ch, n = len - 1 < want ? len - 1 : want;
        memcpy(out, in + 1, n);
        memset(out + n, 0x69, want - n);
        return true;
    }
    if (get(d, 3) != 7) return false; /* frames cut into segments: allowed, but not known to be used */
    bool same = bit(d);
    if (!read_map(d, &d->filt, fmap, ch)) return false;
    if (same) {
        d->prob.n = d->filt.n;
        memcpy(pmap, fmap, sizeof(pmap));
    } else if (!read_map(d, &d->prob, pmap, ch)) {
        return false;
    }
    for (int i = 0; i < ch; i++)
        half[i] = (int)bit(d);
    if (!read_sets(d, &d->filt, FP, 7, 9, true) || !read_sets(d, &d->prob, PP, 6, 7, false)) return false;
    if (bit(d) || !make_sums(d)) return false;
    d->a = 4095;
    d->c = get(d, 12);

    uint32_t first = 0; /* one bit coded with a probability out of the first filter value: nothing uses it */
    for (int i = 0; i < 7; i++)
        first |= (uint32_t)(d->filt.v[0][0] >> i & 1) << (6 - i);
    ac_bit(d, first + 1);

    for (int i = 0; i < d->prob.n; i++)
        for (int k = 0; k < 64; k++)
            d->odds[i][k] = (uint8_t)d->prob.v[i][k < d->prob.len[i] ? k : d->prob.len[i] - 1];

    /* The loop below runs 5.6 million times a second of stereo. The PS3's processor waits long for a value that was
     * just stored, for shifts by a variable and for signed 16-bit loads: so there are none. */
    uint64_t lo[DST_MAX_CH], hi[DST_MAX_CH]; /* the past 128 bits, the last one in lo's bottom bit */
    for (int i = 0; i < ch; i++)
        lo[i] = hi[i] = 0xAAAAAAAAAAAAAAAAull;
    uint64_t in64 = 0; /* the next bits, from the top */
    int left = 0;
    uint32_t a = d->a, c = d->c, at = d->pos >> 3, end = len;
    if (d->pos & 7) {
        in64 = (uint64_t)(at < end ? in[at] : 0) << (56 + (d->pos & 7));
        left = 8 - (int)(d->pos & 7);
        at++;
    }
    for (int i = 0; i < DSD_FRAME * 8; i++, out += i & 7 ? 0 : ch)
        for (int k = 0; k < ch; k++) {
            const uint16_t (*s)[256] = (const uint16_t (*)[256])d->sum[fmap[k]];
            uint64_t l = lo[k], h = hi[k];
            int flen = d->filt.len[fmap[k]];
            uint32_t sum = (uint32_t)s[0][l & 255] + s[1][l >> 8 & 255] + s[2][l >> 16 & 255] + s[3][l >> 24 & 255];
            if (flen > 32)
                sum += (uint32_t)s[4][l >> 32 & 255] + s[5][l >> 40 & 255] + s[6][l >> 48 & 255] + s[7][l >> 56];
            if (flen > 64)
                sum += (uint32_t)s[8][h & 255] + s[9][h >> 8 & 255] + s[10][h >> 16 & 255] + s[11][h >> 24 & 255];
            if (flen > 96)
                sum += (uint32_t)s[12][h >> 32 & 255] + s[13][h >> 40 & 255] + s[14][h >> 48 & 255] + s[15][h >> 56];
            int p = (int16_t)sum, neg = p >> 31, idx = ((p ^ neg) - neg) >> 3;
            uint32_t prob = half[k] && i < flen ? 128 : d->odds[pmap[k]][idx < 63 ? idx : 63];

            uint32_t q = (a >> 8 | (a >> 7 & 1)) * prob, rest = a - q;
            uint32_t yes = (uint32_t)((int32_t)(c - rest) >> 31); /* all ones when c < rest */
            a = q + ((rest - q) & yes);
            c -= rest & ~yes;
            while (a < 2048) {
                if (!left) {
                    in64 = 0;
                    if (at + 8 <= end) {
                        for (int b = 0; b < 8; b++)
                            in64 = in64 << 8 | in[at + (uint32_t)b];
                    } else {
                        for (int b = 0; b < 8; b++)
                            in64 = in64 << 8 | (at + (uint32_t)b < end ? in[at + (uint32_t)b] : 0);
                    }
                    at += 8;
                    left = 64;
                }
                a <<= 1;
                c = c << 1 | (uint32_t)(in64 >> 63);
                in64 <<= 1;
                left--;
            }
            uint64_t v = (yes ^ (uint32_t)neg) & 1;
            hi[k] = h << 1 | l >> 63;
            lo[k] = l << 1 | v;
            if ((i & 7) == 7) out[k] = (uint8_t)lo[k];
        }
    d->pos = at * 8 - (uint32_t)left;
    return d->pos < d->bits + 64;
}
