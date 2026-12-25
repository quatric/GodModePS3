/* bzip2 decompression, buffer to buffer: blocks, Huffman tables, move-to-front, the Burrows-Wheeler transform and the
 * first run-length step, with every block's CRC and the stream's checked. */
#include <stdlib.h>
#include <string.h>

#include "bunzip.h"

typedef struct {
    const uint8_t *p, *end;
    uint32_t acc;
    int n;
    bool over;
} bits;

static uint32_t get(bits *b, int n)
{
    uint32_t v = 0;
    while (n > 0) {
        if (!b->n) {
            if (b->p == b->end) {
                b->over = true;
                return 0;
            }
            b->acc = *b->p++;
            b->n = 8;
        }
        int k = n < b->n ? n : b->n;
        v = v << k | ((b->acc >> (b->n - k)) & ((1u << k) - 1));
        b->n -= k;
        n -= k;
    }
    return v;
}

typedef struct {
    int32_t limit[22], base[22];
    uint16_t perm[258];
    int min, max;
} table;

static bool table_make(table *t, const uint8_t *len, int n)
{
    int count[22] = {0}, k = 0;
    t->min = 20, t->max = 1;
    for (int i = 0; i < n; i++) {
        count[len[i]]++;
        if (len[i] < t->min) t->min = len[i];
        if (len[i] > t->max) t->max = len[i];
    }
    for (int l = 1; l <= 20; l++)
        for (int i = 0; i < n; i++)
            if (len[i] == l) t->perm[k++] = (uint16_t)i;
    int32_t code = 0;
    k = 0;
    for (int l = 1; l <= 20; l++) {
        t->base[l] = k - code;
        code += count[l];
        if (code > 1 << l) return false; /* more codes than fit */
        t->limit[l] = code;
        k += count[l];
        code <<= 1;
    }
    return true;
}

static int sym(bits *b, const table *t)
{
    int32_t code = (int32_t)get(b, t->min);
    for (int l = t->min; l <= t->max; l++) {
        if (code < t->limit[l] && code + t->base[l] >= 0) return t->perm[code + t->base[l]];
        code = code << 1 | (int32_t)get(b, 1);
        if (b->over) break;
    }
    return -1;
}

static uint32_t crc_tab[256];
static void crc_init(void)
{
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i << 24;
        for (int k = 0; k < 8; k++)
            c = c & 0x80000000u ? c << 1 ^ 0x04C11DB7 : c << 1;
        crc_tab[i] = c;
    }
}

/* One block after its magic; tt has room for `max` entries. */
static bool block(bits *b, uint32_t *tt, uint32_t max, uint8_t *out, size_t cap, size_t *at, uint32_t *crc_out)
{
    static uint8_t selectors[18002];
    static table tables[6];
    uint32_t want = get(b, 16) << 16;
    want |= get(b, 16);
    if (get(b, 1)) return false; /* "randomised" blocks: nothing since 0.9.0 makes them */
    uint32_t origin = get(b, 24), counts[256] = {0};
    uint8_t mtf[256];
    int used = 0;
    uint32_t groups = get(b, 16);
    for (int i = 0; i < 16; i++) {
        uint32_t row = groups >> (15 - i) & 1 ? get(b, 16) : 0;
        for (int j = 0; j < 16; j++)
            if (row >> (15 - j) & 1) mtf[used++] = (uint8_t)(i * 16 + j);
    }
    int nt = (int)get(b, 3), ns = (int)get(b, 15), alpha = used + 2;
    if (!used || nt < 2 || nt > 6 || ns < 1 || b->over) return false;
    uint8_t order[6] = {0, 1, 2, 3, 4, 5};
    for (int i = 0; i < ns; i++) {
        int j = 0;
        while (get(b, 1))
            if (++j >= nt || b->over) return false;
        uint8_t v = order[j];
        for (; j; j--)
            order[j] = order[j - 1];
        order[0] = v;
        if (i < 18002) selectors[i] = v;
    }
    if (ns > 18002) ns = 18002;
    for (int t = 0; t < nt; t++) {
        uint8_t len[258];
        int l = (int)get(b, 5);
        for (int i = 0; i < alpha; i++) {
            for (;;) {
                if (l < 1 || l > 20 || b->over) return false;
                if (!get(b, 1)) break;
                l += get(b, 1) ? -1 : 1;
            }
            len[i] = (uint8_t)l;
        }
        if (!table_make(&tables[t], len, alpha)) return false;
    }

    uint32_t n = 0, run = 0, weight = 1;
    for (int g = 0, left = 0, s = 0;; left--) {
        if (!left) {
            if (g == ns) return false;
            s = selectors[g++];
            left = 50;
        }
        int c = sym(b, &tables[s]);
        if (c < 0) return false;
        if (c <= 1) { /* RUNA, RUNB: a run's length in bijective base 2 */
            if (weight > max) return false;
            run += weight << c;
            weight <<= 1;
            continue;
        }
        if (run) {
            if (run > max - n) return false;
            counts[mtf[0]] += run;
            for (; run; run--)
                tt[n++] = mtf[0];
        }
        weight = 1;
        if (c == alpha - 1) break;
        if (n >= max) return false;
        uint8_t v = mtf[c - 1];
        memmove(mtf + 1, mtf, (size_t)c - 1);
        mtf[0] = v;
        counts[v]++;
        tt[n++] = v;
    }
    if (origin >= n) return false;
    uint32_t sum = 0;
    for (int i = 0; i < 256; i++) {
        uint32_t c = counts[i];
        counts[i] = sum;
        sum += c;
    }
    for (uint32_t i = 0; i < n; i++)
        tt[counts[tt[i] & 255]++] |= i << 8;

    uint32_t pos = tt[origin] >> 8, crc = 0xFFFFFFFF;
    int same = 0, last = -1;
    size_t o = *at;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t e = tt[pos];
        int c = (int)(e & 255);
        pos = e >> 8;
        uint32_t times = 1;
        if (same == 4) {
            times = (uint32_t)c; /* after four alike: how many more */
            c = last;
            same = 0;
            last = -1;
        } else {
            same = c == last ? same + 1 : 1;
            last = c;
        }
        if (times > cap - o) return false;
        for (; times; times--) {
            out[o++] = (uint8_t)c;
            crc = crc << 8 ^ crc_tab[crc >> 24 ^ (uint32_t)c];
        }
    }
    *at = o;
    *crc_out = want;
    return ~crc == want;
}

bool bunzip(uint8_t *out, size_t *out_len, const uint8_t *in, size_t in_len)
{
    bits b = {in, in + in_len, 0, 0, false};
    size_t at = 0;
    if (in_len < 14 || memcmp(in, "BZh", 3) || in[3] < '1' || in[3] > '9') return false;
    uint32_t max = (uint32_t)(in[3] - '0') * 100000, all = 0, crc;
    uint32_t *tt = malloc(max * sizeof(uint32_t));
    if (!tt) return false;
    crc_init();
    b.p += 4;
    bool ok = false;
    for (;;) {
        uint32_t hi = get(&b, 24), lo = get(&b, 24);
        if (hi == 0x177245 && lo == 0x385090) {
            crc = get(&b, 16) << 16;
            crc |= get(&b, 16);
            ok = !b.over && crc == all;
            break;
        }
        if (hi != 0x314159 || lo != 0x265359 || !block(&b, tt, max, out, *out_len, &at, &crc)) break;
        all = (all << 1 | all >> 31) ^ crc;
    }
    free(tt);
    if (ok) *out_len = at;
    return ok;
}
