#include "img.h"
#include "gfx.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

void buf_put(Buf *b, const void *d, size_t n) {
    if (b->n + n > b->cap) {
        size_t c = b->cap ? b->cap : 4096;
        while (c < b->n + n) c *= 2;
        uint8_t *p = realloc(b->p, c);
        if (!p) return;
        b->p = p; b->cap = c;
    }
    memcpy(b->p + b->n, d, n); b->n += n;
}
void buf_byte(Buf *b, int v) { uint8_t c = (uint8_t)v; buf_put(b, &c, 1); }
static void be32(Buf *b, uint32_t v) { uint8_t q[4] = {v >> 24, v >> 16, v >> 8, v}; buf_put(b, q, 4); }
static void le16(Buf *b, int v) { buf_byte(b, v & 255); buf_byte(b, (v >> 8) & 255); }

static uint32_t crct[256];
static uint32_t crc32u(uint32_t c, const uint8_t *d, size_t n) {
    if (!crct[1]) for (uint32_t i = 0; i < 256; i++) { uint32_t k = i; for (int j = 0; j < 8; j++) k = k & 1 ? 0xEDB88320u ^ (k >> 1) : k >> 1; crct[i] = k; }
    c = ~c;
    while (n--) c = crct[(c ^ *d++) & 255] ^ (c >> 8);
    return ~c;
}

typedef struct { Buf *o; uint32_t bits; int nb; } BW;
static void bw_put(BW *w, uint32_t v, int n) {
    w->bits |= v << w->nb; w->nb += n;
    while (w->nb >= 8) { buf_byte(w->o, w->bits & 255); w->bits >>= 8; w->nb -= 8; }
}
static void bw_flush(BW *w) { if (w->nb) buf_byte(w->o, w->bits & 255); w->bits = 0; w->nb = 0; }
static uint32_t rev(uint32_t v, int n) { uint32_t r = 0; while (n--) { r = r << 1 | (v & 1); v >>= 1; } return r; }

static const uint16_t LBASE[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
static const uint8_t LEXT[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
static const uint16_t DBASE[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
static const uint8_t DEXT[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
static uint8_t lcode[259], dcode[32769];
static void tabs_init(void) {
    if (lcode[3]) return;
    for (int i = 0; i < 29; i++) for (int l = LBASE[i]; l < (i < 28 ? LBASE[i + 1] : 259); l++) lcode[l] = (uint8_t)i;
    lcode[258] = 28;
    for (int i = 0; i < 30; i++) for (int d = DBASE[i]; d < (i < 29 ? DBASE[i + 1] : 32769); d++) dcode[d] = (uint8_t)i;
}

static void huff_lengths(const uint32_t *freq, int n, int maxl, uint8_t *len) {
    uint32_t f[288];
    for (int i = 0; i < n; i++) f[i] = freq[i];
    for (;;) {
        int idx[288], m = 0;
        for (int i = 0; i < n; i++) { len[i] = 0; if (f[i]) idx[m++] = i; }
        if (m == 0) return;
        if (m == 1) { len[idx[0]] = 1; return; }
        uint64_t w[576]; int par[576], node = 0;
        int heap[576], hn = 0;
        for (int i = 0; i < m; i++) { w[node] = f[idx[i]]; par[node] = -1; heap[hn++] = node++; }
        for (;;) {
            if (hn == 1) break;
            int a = -1, b = -1;
            for (int k = 0; k < hn; k++) { int q = heap[k]; if (a < 0 || w[q] < w[heap[a]]) a = k; }
            int na = heap[a]; heap[a] = heap[--hn];
            for (int k = 0; k < hn; k++) { int q = heap[k]; if (b < 0 || w[q] < w[heap[b]]) b = k; }
            int nb2 = heap[b]; heap[b] = heap[--hn];
            w[node] = w[na] + w[nb2]; par[node] = -1; par[na] = node; par[nb2] = node;
            heap[hn++] = node++;
        }
        int over = 0;
        for (int i = 0; i < m; i++) {
            int d = 0; for (int q = i; par[q] >= 0; q = par[q]) d++;
            len[idx[i]] = (uint8_t)d; if (d > maxl) over = 1;
        }
        if (!over) return;
        for (int i = 0; i < n; i++) if (f[i]) f[i] = (f[i] >> 1) | 1;
    }
}
static void huff_codes(const uint8_t *len, int n, uint16_t *code) {
    int cnt[16] = {0}, next[16];
    for (int i = 0; i < n; i++) cnt[len[i]]++;
    cnt[0] = 0; int c = 0;
    for (int b = 1; b < 16; b++) { c = (c + cnt[b - 1]) << 1; next[b] = c; }
    for (int i = 0; i < n; i++) if (len[i]) code[i] = (uint16_t)rev((uint32_t)next[len[i]]++, len[i]);
}

typedef struct { uint16_t lit; uint16_t dist; } Sym;

static void emit_block(BW *w, const Sym *s, int ns, int last) {
    uint32_t lf[286] = {0}, df[30] = {0};
    for (int i = 0; i < ns; i++) {
        if (s[i].dist) { lf[257 + lcode[s[i].lit]]++; df[dcode[s[i].dist]]++; } else lf[s[i].lit]++;
    }
    lf[256] = 1;
    uint8_t ll[286], dl[30]; uint16_t lc[286], dc[30];
    huff_lengths(lf, 286, 15, ll); huff_lengths(df, 30, 15, dl);
    int nd = 0; for (int i = 0; i < 30; i++) if (dl[i]) nd++;
    if (nd == 0) { dl[0] = 1; dl[1] = 1; } else if (nd == 1) { if (dl[0]) dl[1] = 1; else dl[0] = 1; }
    huff_codes(ll, 286, lc); huff_codes(dl, 30, dc);
    int hl = 286; while (hl > 257 && !ll[hl - 1]) hl--;
    int hd = 30; while (hd > 1 && !dl[hd - 1]) hd--;
    uint8_t all[316]; int na = 0;
    for (int i = 0; i < hl; i++) all[na++] = ll[i];
    for (int i = 0; i < hd; i++) all[na++] = dl[i];
    uint8_t rs[316], rx[316]; int nr = 0;
    for (int i = 0; i < na;) {
        int v = all[i], r = 1; while (i + r < na && all[i + r] == v) r++;
        if (v == 0 && r >= 3) { int k = r > 138 ? 138 : r; if (k >= 11) { rs[nr] = 18; rx[nr++] = (uint8_t)(k - 11); } else { rs[nr] = 17; rx[nr++] = (uint8_t)(k - 3); } i += k; }
        else if (v && r >= 4) { rs[nr] = (uint8_t)v; rx[nr++] = 0; int k = r - 1 > 6 ? 6 : r - 1; rs[nr] = 16; rx[nr++] = (uint8_t)(k - 3); i += 1 + k; }
        else { rs[nr] = (uint8_t)v; rx[nr++] = 0; i++; }
    }
    uint32_t cf[19] = {0}; for (int i = 0; i < nr; i++) cf[rs[i]]++;
    uint8_t cl[19]; uint16_t cc[19]; huff_lengths(cf, 19, 7, cl); huff_codes(cl, 19, cc);
    static const uint8_t ord[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
    int hc = 19; while (hc > 4 && !cl[ord[hc - 1]]) hc--;
    bw_put(w, (uint32_t)last, 1); bw_put(w, 2, 2);
    bw_put(w, (uint32_t)(hl - 257), 5); bw_put(w, (uint32_t)(hd - 1), 5); bw_put(w, (uint32_t)(hc - 4), 4);
    for (int i = 0; i < hc; i++) bw_put(w, cl[ord[i]], 3);
    for (int i = 0; i < nr; i++) {
        bw_put(w, cc[rs[i]], cl[rs[i]]);
        if (rs[i] == 16) bw_put(w, rx[i], 2); else if (rs[i] == 17) bw_put(w, rx[i], 3); else if (rs[i] == 18) bw_put(w, rx[i], 7);
    }
    for (int i = 0; i < ns; i++) {
        if (!s[i].dist) { bw_put(w, lc[s[i].lit], ll[s[i].lit]); continue; }
        int L = s[i].lit, li = lcode[L], di = dcode[s[i].dist];
        bw_put(w, lc[257 + li], ll[257 + li]);
        if (LEXT[li]) bw_put(w, (uint32_t)(L - LBASE[li]), LEXT[li]);
        bw_put(w, dc[di], dl[di]);
        if (DEXT[di]) bw_put(w, (uint32_t)(s[i].dist - DBASE[di]), DEXT[di]);
    }
    bw_put(w, lc[256], ll[256]);
}

static int zlib_compress(const uint8_t *d, size_t n, Buf *out) {
    tabs_init();
    buf_byte(out, 0x78); buf_byte(out, 0x9C);
    BW w = {out, 0, 0};
    enum { HB = 15, HS = 1 << HB, WIN = 32768, BS = 1 << 16, DEPTH = 24 };
    int32_t *head = malloc(sizeof(int32_t) * HS), *prev = malloc(sizeof(int32_t) * WIN);
    Sym *syms = malloc(sizeof(Sym) * (BS + 8));
    if (!head || !prev || !syms) { free(head); free(prev); free(syms); return 0; }
    for (int i = 0; i < HS; i++) head[i] = -1;
    int ns = 0;
    size_t i = 0;
    #define HASH(p) ((((uint32_t)d[p] << 10) ^ ((uint32_t)d[p + 1] << 5) ^ d[p + 2]) & (HS - 1))
    while (i < n) {
        int bestL = 0, bestD = 0;
        if (i + 3 <= n) {
            uint32_t h = HASH(i);
            int32_t c = head[h]; int depth = DEPTH;
            size_t maxl = n - i < 258 ? n - i : 258;
            while (c >= 0 && i - (size_t)c <= WIN && depth--) {
                if (d[c + bestL] == d[i + bestL] && d[c] == d[i]) {
                    size_t l = 0; while (l < maxl && d[c + l] == d[i + l]) l++;
                    if ((int)l > bestL) { bestL = (int)l; bestD = (int)(i - (size_t)c); if (l == maxl) break; }
                }
                int32_t nx = prev[c & (WIN - 1)];
                if (nx >= c) break;
                c = nx;
            }
            prev[i & (WIN - 1)] = head[h]; head[h] = (int32_t)i;
        }
        if (bestL >= 3) {
            syms[ns].lit = (uint16_t)bestL; syms[ns].dist = (uint16_t)bestD; ns++;
            for (size_t k = 1; k < (size_t)bestL; k++) {
                size_t p = i + k;
                if (p + 3 <= n) { uint32_t h = HASH(p); prev[p & (WIN - 1)] = head[h]; head[h] = (int32_t)p; }
            }
            i += (size_t)bestL;
        } else { syms[ns].lit = d[i]; syms[ns].dist = 0; ns++; i++; }
        if (ns >= BS) { emit_block(&w, syms, ns, 0); ns = 0; }
    }
    emit_block(&w, syms, ns, 1);
    bw_flush(&w);
    uint32_t a = 1, b = 0;
    for (size_t k = 0; k < n; k++) { a = (a + d[k]) % 65521; b = (b + a) % 65521; }
    be32(out, b << 16 | a);
    free(head); free(prev); free(syms);
    return 1;
}

static void chunk(Buf *o, const char *type, const uint8_t *d, size_t n) {
    be32(o, (uint32_t)n);
    size_t at = o->n;
    buf_put(o, type, 4); if (n) buf_put(o, d, n);
    be32(o, crc32u(0, o->p + at, n + 4));
}

int png_encode(const uint32_t *px, int w, int h, int stride, Buf *out) {
    size_t rl = (size_t)w * 3;
    uint8_t *raw = malloc((rl + 1) * (size_t)h), *cur = malloc(rl), *pr = calloc(rl, 1), *tmp = malloc(rl);
    if (!raw || !cur || !pr || !tmp) { free(raw); free(cur); free(pr); free(tmp); return 0; }
    for (int y = 0; y < h; y++) {
        const uint32_t *s = px + (size_t)y * stride;
        for (int x = 0; x < w; x++) { cur[x * 3] = s[x] >> 16; cur[x * 3 + 1] = s[x] >> 8; cur[x * 3 + 2] = (uint8_t)s[x]; }
        uint8_t *dst = raw + (rl + 1) * (size_t)y;
        long best = -1; int bf = 0;
        for (int f = 0; f < 5; f++) {
            long sum = 0;
            for (size_t i = 0; i < rl; i++) {
                int a = i >= 3 ? cur[i - 3] : 0, b = y ? pr[i] : 0, c = i >= 3 && y ? pr[i - 3] : 0, v;
                if (f == 0) v = cur[i];
                else if (f == 1) v = cur[i] - a;
                else if (f == 2) v = cur[i] - b;
                else if (f == 3) v = cur[i] - ((a + b) >> 1);
                else { int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c); v = cur[i] - (pa <= pb && pa <= pc ? a : pb <= pc ? b : c); }
                tmp[i] = (uint8_t)v; int sv = (int8_t)(uint8_t)v; sum += sv < 0 ? -sv : sv;
            }
            if (best < 0 || sum < best) { best = sum; bf = f; memcpy(dst + 1, tmp, rl); }
        }
        dst[0] = (uint8_t)bf;
        uint8_t *t = pr; pr = cur; cur = t;
    }
    static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    buf_put(out, sig, 8);
    uint8_t ih[13] = {w >> 24, w >> 16, w >> 8, w, h >> 24, h >> 16, h >> 8, h, 8, 2, 0, 0, 0};
    chunk(out, "IHDR", ih, 13);
    Buf z = {0};
    int ok = zlib_compress(raw, (rl + 1) * (size_t)h, &z);
    if (ok) chunk(out, "IDAT", z.p, z.n);
    chunk(out, "IEND", NULL, 0);
    free(z.p); free(raw); free(cur); free(pr); free(tmp);
    return ok;
}
int png_decode_size(const uint8_t *d, size_t n, int *w, int *h) {
    if (n < 24 || memcmp(d + 12, "IHDR", 4)) return 0;
    *w = d[16] << 24 | d[17] << 16 | d[18] << 8 | d[19];
    *h = d[20] << 24 | d[21] << 16 | d[22] << 8 | d[23];
    return 1;
}

struct GifEnc { int w, h, frames; Buf *o; uint32_t *prev; };
GifEnc *gif_begin(int w, int h, Buf *out) {
    GifEnc *g = calloc(1, sizeof *g);
    g->w = w; g->h = h; g->o = out;
    g->prev = malloc(sizeof(uint32_t) * (size_t)w * h);
    buf_put(out, "GIF89a", 6); le16(out, w); le16(out, h);
    buf_byte(out, 0x70); buf_byte(out, 0); buf_byte(out, 0);
    static const uint8_t loop[19] = {0x21, 0xFF, 11, 'N','E','T','S','C','A','P','E','2','.','0', 3, 1, 0, 0, 0};
    buf_put(out, loop, 19);
    return g;
}

typedef struct { int lo, hi; long cnt; int axis, range; } Box;
static int ch_of(uint16_t c, int a) { return a == 0 ? c >> 10 & 31 : a == 1 ? c >> 5 & 31 : c & 31; }
static void box_stat(Box *b, const uint16_t *cols, const uint32_t *hist) {
    int mn[3] = {31, 31, 31}, mx[3] = {0, 0, 0}; b->cnt = 0;
    for (int i = b->lo; i < b->hi; i++) { for (int a = 0; a < 3; a++) { int v = ch_of(cols[i], a); if (v < mn[a]) mn[a] = v; if (v > mx[a]) mx[a] = v; } b->cnt += hist[cols[i]]; }
    b->axis = 0; b->range = -1;
    int wgt[3] = {2, 3, 1};
    for (int a = 0; a < 3; a++) if ((mx[a] - mn[a]) * wgt[a] > b->range) { b->range = (mx[a] - mn[a]) * wgt[a]; b->axis = a; }
}

static int16_t *lzd; static uint16_t lzg[4096], lzgen;
static inline int lz_get(int cur, int k) { return lzg[cur] == lzgen ? lzd[cur * 256 + k] : -1; }
static inline void lz_put(int cur, int k, int code) {
    if (lzg[cur] != lzgen) { memset(lzd + cur * 256, 0xFF, 512); lzg[cur] = lzgen; }
    lzd[cur * 256 + k] = (int16_t)code;
}
static void lz_reset(void) { if (++lzgen == 0) { memset(lzg, 0, sizeof lzg); lzgen = 1; } }
static void lzw_write(Buf *o, const uint8_t *idx, size_t n) {
    buf_byte(o, 8);
    uint8_t blk[256]; int bl = 0;
    uint32_t bits = 0; int nb = 0;
    #define OUTC(code, sz) do { bits |= (uint32_t)(code) << nb; nb += (sz); while (nb >= 8) { blk[bl++] = bits & 255; bits >>= 8; nb -= 8; if (bl == 255) { buf_byte(o, 255); buf_put(o, blk, 255); bl = 0; } } } while (0)
    if (!lzd) lzd = malloc(sizeof(int16_t) * 4096 * 256);
    lz_reset();
    int clear = 256, eoi = 257, next = 258, size = 9;
    OUTC(clear, size);
    if (n) {
        int cur = idx[0];
        for (size_t i = 1; i < n; i++) {
            int k = idx[i];
            int e = lz_get(cur, k);
            if (e >= 0) { cur = e; continue; }
            OUTC(cur, size);
            if (next < 4096) {
                lz_put(cur, k, next++);
                if (next > (1 << size) && size < 12) size++;
            } else {
                OUTC(clear, size);
                lz_reset();
                next = 258; size = 9;
            }
            cur = k;
        }
        OUTC(cur, size);
    }
    if (next == (1 << size) && size < 12) size++;
    OUTC(eoi, size);
    if (nb) { blk[bl++] = bits & 255; if (bl == 255) { buf_byte(o, 255); buf_put(o, blk, 255); bl = 0; } }
    if (bl) { buf_byte(o, bl); buf_put(o, blk, bl); }
    buf_byte(o, 0);
    #undef OUTC
}

void gif_frame(GifEnc *g, const uint32_t *px, int stride, int delayCs) {
    int w = g->w, h = g->h;
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    if (g->frames == 0) { x0 = 0; y0 = 0; x1 = w - 1; y1 = h - 1; }
    else for (int y = 0; y < h; y++) {
        const uint32_t *s = px + (size_t)y * stride, *p = g->prev + (size_t)y * w;
        for (int x = 0; x < w; x++) if ((s[x] ^ p[x]) & 0xFFFFFF) { if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; y1 = y; }
    }
    int tr = g->frames > 0;
    if (x1 < 0) { x0 = 0; y0 = 0; x1 = 0; y1 = 0; }
    int bw = x1 - x0 + 1, bh = y1 - y0 + 1;
    uint32_t *hist = calloc(32768, sizeof(uint32_t));
    for (int y = y0; y <= y1; y++) {
        const uint32_t *s = px + (size_t)y * stride, *p = g->prev + (size_t)y * w;
        for (int x = x0; x <= x1; x++) {
            if (tr && !((s[x] ^ p[x]) & 0xFFFFFF)) continue;
            uint32_t c = s[x];
            hist[(c >> 9 & 0x7C00) | (c >> 6 & 0x3E0) | (c >> 3 & 31)]++;
        }
    }
    int ncol = 0;
    uint16_t *cols = malloc(sizeof(uint16_t) * 32768);
    for (int i = 0; i < 32768; i++) if (hist[i]) cols[ncol++] = (uint16_t)i;
    if (!ncol) cols[ncol++] = 0;
    int maxc = tr ? 255 : 256;
    Box boxes[256]; int nbox = 1;
    boxes[0].lo = 0; boxes[0].hi = ncol; box_stat(&boxes[0], cols, hist);
    while (nbox < maxc) {
        int bi = -1; double bs = 0;
        for (int i = 0; i < nbox; i++) if (boxes[i].hi - boxes[i].lo > 1 && boxes[i].range > 0) {
            double sc = (double)boxes[i].range * sqrt((double)boxes[i].cnt);
            if (sc > bs) { bs = sc; bi = i; }
        }
        if (bi < 0) break;
        Box *b = &boxes[bi];
        long wv[32] = {0};
        for (int i = b->lo; i < b->hi; i++) wv[ch_of(cols[i], b->axis)] += hist[cols[i]];
        int vmin = 31, vmax = 0;
        for (int v = 0; v < 32; v++) if (wv[v]) { if (v < vmin) vmin = v; vmax = v; }
        long half = b->cnt / 2, acc = 0; int sv = vmin;
        for (int v = vmin; v < vmax; v++) { acc += wv[v]; sv = v; if (acc >= half) break; }
        int lo = b->lo, hi = b->hi - 1;
        while (lo <= hi) {
            if (ch_of(cols[lo], b->axis) <= sv) lo++;
            else { uint16_t t = cols[lo]; cols[lo] = cols[hi]; cols[hi] = t; hi--; }
        }
        int m = lo;
        if (m <= b->lo || m >= b->hi) { b->range = 0; continue; }
        Box nb2 = *b; nb2.lo = m; b->hi = m;
        box_stat(b, cols, hist); box_stat(&nb2, cols, hist);
        boxes[nbox++] = nb2;
    }
    uint8_t pal[768] = {0};
    for (int i = 0; i < nbox; i++) {
        double r = 0, gg = 0, bb = 0, n = 0;
        for (int k = boxes[i].lo; k < boxes[i].hi; k++) {
            int c = cols[k]; double f = hist[c];
            r += f * ((c >> 10 & 31) * 255 / 31.0); gg += f * ((c >> 5 & 31) * 255 / 31.0); bb += f * ((c & 31) * 255 / 31.0); n += f;
        }
        if (n > 0) { pal[i * 3] = (uint8_t)lround(r / n); pal[i * 3 + 1] = (uint8_t)lround(gg / n); pal[i * 3 + 2] = (uint8_t)lround(bb / n); }
    }
    uint8_t *lut = malloc(32768);
    for (int i = 0; i < nbox; i++) for (int k = boxes[i].lo; k < boxes[i].hi; k++) lut[cols[k]] = (uint8_t)i;
    int tindex = 255;
    uint8_t *idx = malloc((size_t)bw * bh);
    for (int y = 0; y < bh; y++) {
        const uint32_t *s = px + (size_t)(y + y0) * stride, *p = g->prev + (size_t)(y + y0) * w;
        for (int x = 0; x < bw; x++) {
            uint32_t c = s[x + x0];
            if (tr && !((c ^ p[x + x0]) & 0xFFFFFF)) idx[y * bw + x] = (uint8_t)tindex;
            else idx[y * bw + x] = lut[(c >> 9 & 0x7C00) | (c >> 6 & 0x3E0) | (c >> 3 & 31)];
        }
    }
    Buf *o = g->o;
    uint8_t gce[8] = {0x21, 0xF9, 4, (uint8_t)(1 << 2 | (tr ? 1 : 0)), (uint8_t)(delayCs & 255), (uint8_t)(delayCs >> 8), (uint8_t)tindex, 0};
    buf_put(o, gce, 8);
    buf_byte(o, 0x2C); le16(o, x0); le16(o, y0); le16(o, bw); le16(o, bh); buf_byte(o, 0x87);
    buf_put(o, pal, 768);
    lzw_write(o, idx, (size_t)bw * bh);
    for (int y = 0; y < h; y++) memcpy(g->prev + (size_t)y * w, px + (size_t)y * stride, sizeof(uint32_t) * w);
    g->frames++;
    free(hist); free(cols); free(lut); free(idx);
}
void gif_end(GifEnc *g) {
    buf_byte(g->o, 0x3B);
    free(g->prev); free(g);
}

static inline void blend(Img *d, int x, int y, uint32_t c, int a) {
    if (x < 0 || y < 0 || x >= d->w || y >= d->h || a <= 0) return;
    uint32_t *p = &d->px[(size_t)y * d->w + x];
    *p = a >= 256 ? c : mixc(*p, c, a);
}
static double cl01(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

void aa_capsule(Img *d, double ax, double ay, double bx, double by, double r, uint32_t c, int alpha) {
    int x0 = (int)floor(fmin(ax, bx) - r - 1), x1 = (int)ceil(fmax(ax, bx) + r + 1);
    int y0 = (int)floor(fmin(ay, by) - r - 1), y1 = (int)ceil(fmax(ay, by) + r + 1);
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 >= d->w) x1 = d->w - 1; if (y1 >= d->h) y1 = d->h - 1;
    double dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
        double px = x + 0.5 - ax, py = y + 0.5 - ay;
        double t = l2 > 0 ? cl01((px * dx + py * dy) / l2) : 0;
        double ex = px - t * dx, ey = py - t * dy;
        double cov = cl01(r + 0.5 - sqrt(ex * ex + ey * ey));
        if (cov > 0) blend(d, x, y, c, (int)(cov * alpha));
    }
}
void aa_disc(Img *d, double cx, double cy, double r, uint32_t c, int alpha) { aa_capsule(d, cx, cy, cx, cy, r, c, alpha); }
void aa_tri(Img *d, double x0, double y0, double x1, double y1, double x2, double y2, uint32_t c, int alpha) {
    double area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
    if (fabs(area) < 1e-6) return;
    if (area < 0) { double tx = x1, ty = y1; x1 = x2; y1 = y2; x2 = tx; y2 = ty; }
    double X[3] = {x0, x1, x2}, Y[3] = {y0, y1, y2};
    int bx0 = (int)floor(fmin(x0, fmin(x1, x2))) - 1, bx1 = (int)ceil(fmax(x0, fmax(x1, x2))) + 1;
    int by0 = (int)floor(fmin(y0, fmin(y1, y2))) - 1, by1 = (int)ceil(fmax(y0, fmax(y1, y2))) + 1;
    if (bx0 < 0) bx0 = 0; if (by0 < 0) by0 = 0; if (bx1 >= d->w) bx1 = d->w - 1; if (by1 >= d->h) by1 = d->h - 1;
    double nx[3], ny[3], nc[3];
    for (int i = 0; i < 3; i++) {
        int j = (i + 1) % 3;
        double ex = X[j] - X[i], ey = Y[j] - Y[i], l = sqrt(ex * ex + ey * ey);
        nx[i] = -ey / l; ny[i] = ex / l; nc[i] = -(nx[i] * X[i] + ny[i] * Y[i]);
    }
    for (int y = by0; y <= by1; y++) for (int x = bx0; x <= bx1; x++) {
        double cov = 1;
        for (int i = 0; i < 3; i++) { double s = nx[i] * (x + 0.5) + ny[i] * (y + 0.5) + nc[i]; cov = fmin(cov, cl01(s + 0.5)); }
        if (cov > 0) blend(d, x, y, c, (int)(cov * alpha));
    }
}
void aa_ring(Img *d, double cx, double cy, double rx, double ry, double t, uint32_t c, int alpha) {
    if (rx < 1) rx = 1; if (ry < 1) ry = 1;
    int x0 = (int)floor(cx - rx - t - 2), x1 = (int)ceil(cx + rx + t + 2), y0 = (int)floor(cy - ry - t - 2), y1 = (int)ceil(cy + ry + t + 2);
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 >= d->w) x1 = d->w - 1; if (y1 >= d->h) y1 = d->h - 1;
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
        double px = x + 0.5 - cx, py = y + 0.5 - cy;
        double f = px * px / (rx * rx) + py * py / (ry * ry) - 1;
        double gx = 2 * px / (rx * rx), gy = 2 * py / (ry * ry), gl = sqrt(gx * gx + gy * gy);
        double dist = gl > 1e-9 ? fabs(f) / gl : 1e9;
        double cov = cl01(t / 2 + 0.5 - dist);
        if (cov > 0) blend(d, x, y, c, (int)(cov * alpha));
    }
}

static Img *txImg; static uint32_t txCol;
static void tx_fill(int x, int y, int w, int h, uint32_t c) { (void)c; for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) blend(txImg, x + i, y + j, txCol, 256); }
static int lum(uint32_t c) { return (int)(((c >> 16) & 255) * 3 + ((c >> 8) & 255) * 6 + (c & 255)) / 10; }
static void draw_text(Img *d, int x, int y, const wchar_t *s, int sc, uint32_t c, uint32_t oc) {
    txImg = d;
    for (int pass = 0; pass < 2; pass++) {
        int offs[9][2] = {{-1,-1},{0,-1},{1,-1},{-1,0},{1,0},{-1,1},{0,1},{1,1},{0,0}};
        int k0 = pass ? 8 : 0, k1 = pass ? 9 : 8;
        for (int k = k0; k < k1; k++) {
            txCol = pass ? c : oc;
            int cx = x + offs[k][0] * (sc > 2 ? 2 : 1), cy = y + offs[k][1] * (sc > 2 ? 2 : 1), lx = cx;
            for (const wchar_t *p = s; *p; p++) {
                if (*p == L'\n') { cx = lx; cy += 9 * sc; continue; }
                cx += font_char(cx, cy, *p, sc, 0, c, tx_fill);
            }
        }
    }
}

void an_bounds(const Annot *a, int *x0, int *y0, int *x1, int *y1) {
    int ax = a->x0 < a->x1 ? a->x0 : a->x1, bx = a->x0 < a->x1 ? a->x1 : a->x0;
    int ay = a->y0 < a->y1 ? a->y0 : a->y1, by = a->y0 < a->y1 ? a->y1 : a->y0;
    for (int i = 0; i < a->npts; i++) {
        int px = a->pts[i * 2], py = a->pts[i * 2 + 1];
        if (px < ax) ax = px; if (px > bx) bx = px; if (py < ay) ay = py; if (py > by) by = py;
    }
    int m = a->size * 6 + 24;
    if (a->type == AN_TEXT) { int sc = a->size + 1; bx = ax + (int)wcslen(a->text) * 8 * sc + 16; by = ay + 12 * sc; }
    *x0 = ax - m; *y0 = ay - m; *x1 = bx + m; *y1 = by + m;
}

void an_render(Img *d, const Img *src, const Annot *a, int ox, int oy) {
    (void)src;
    double r = a->size == 0 ? 1.5 : a->size == 1 ? 2.5 : 4.5;
    double x0 = a->x0 - ox, y0 = a->y0 - oy, x1 = a->x1 - ox, y1 = a->y1 - oy;
    uint32_t c = a->color & 0xFFFFFF, sh = 0x000000;
    switch (a->type) {
    case AN_ARROW: case AN_LINE: {
        double dx = x1 - x0, dy = y1 - y0, l = sqrt(dx * dx + dy * dy);
        if (l < 1) { aa_disc(d, x0, y0, r, c, 256); break; }
        double ux = dx / l, uy = dy / l;
        if (a->type == AN_LINE) { aa_capsule(d, x0 + 1, y0 + 1.5, x1 + 1, y1 + 1.5, r + 0.5, sh, 60); aa_capsule(d, x0, y0, x1, y1, r, c, 256); break; }
        double hl = r * 4.2 + 8; if (hl > l * 0.6) hl = l * 0.6;
        double hw = hl * 0.62;
        double bx = x1 - ux * hl, by = y1 - uy * hl;
        aa_capsule(d, x0 + 1, y0 + 1.5, bx + ux * r + 1, by + uy * r + 1.5, r + 0.5, sh, 60);
        aa_tri(d, x1 + 1, y1 + 1.5, bx - uy * hw + 1, by + ux * hw + 1.5, bx + uy * hw + 1, by - ux * hw + 1.5, sh, 60);
        aa_capsule(d, x0, y0, bx + ux * r, by + uy * r, r, c, 256);
        aa_tri(d, x1, y1, bx - uy * hw, by + ux * hw, bx + uy * hw, by - ux * hw, c, 256);
        break;
    }
    case AN_RECT: {
        double ax = fmin(x0, x1), ay = fmin(y0, y1), bx = fmax(x0, x1), by = fmax(y0, y1), rr = r * 0.8;
        double xs[4] = {ax, bx, bx, ax}, ys[4] = {ay, ay, by, by};
        for (int i = 0; i < 4; i++) aa_capsule(d, xs[i] + 1, ys[i] + 1.5, xs[(i + 1) % 4] + 1, ys[(i + 1) % 4] + 1.5, rr + 0.5, sh, 50);
        for (int i = 0; i < 4; i++) aa_capsule(d, xs[i], ys[i], xs[(i + 1) % 4], ys[(i + 1) % 4], rr, c, 256);
        break;
    }
    case AN_ELLIPSE: {
        double cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, rx = fabs(x1 - x0) / 2, ry = fabs(y1 - y0) / 2;
        aa_ring(d, cx + 1, cy + 1.5, rx, ry, r * 1.6 + 1, sh, 50);
        aa_ring(d, cx, cy, rx, ry, r * 1.6, c, 256);
        break;
    }
    case AN_PEN:
        for (int i = 0; i + 1 < a->npts; i++)
            aa_capsule(d, a->pts[i * 2] - ox, a->pts[i * 2 + 1] - oy, a->pts[i * 2 + 2] - ox, a->pts[i * 2 + 3] - oy, r, c, 256);
        if (a->npts == 1) aa_disc(d, a->pts[0] - ox, a->pts[1] - oy, r, c, 256);
        break;
    case AN_MARK: {
        int ax = (int)fmin(x0, x1), ay = (int)fmin(y0, y1), bx = (int)fmax(x0, x1), by = (int)fmax(y0, y1);
        if (ax < 0) ax = 0; if (ay < 0) ay = 0; if (bx > d->w) bx = d->w; if (by > d->h) by = d->h;
        int cr = (c >> 16) & 255, cg = (c >> 8) & 255, cb = c & 255;
        for (int y = ay; y < by; y++) for (int x = ax; x < bx; x++) {
            uint32_t *p = &d->px[(size_t)y * d->w + x];
            int pr = (*p >> 16) & 255, pg = (*p >> 8) & 255, pb = *p & 255;
            uint32_t m = (uint32_t)(pr * cr / 255) << 16 | (uint32_t)(pg * cg / 255) << 8 | (uint32_t)(pb * cb / 255);
            *p = mixc(*p, m, 220);
        }
        break;
    }
    case AN_BLUR: {
        int ax = (int)fmin(x0, x1), ay = (int)fmin(y0, y1), bx = (int)fmax(x0, x1), by = (int)fmax(y0, y1);
        if (ax < 0) ax = 0; if (ay < 0) ay = 0; if (bx > d->w) bx = d->w; if (by > d->h) by = d->h;
        int bs = a->size == 0 ? 6 : a->size == 1 ? 10 : 16;
        for (int y = ay; y < by; y += bs) for (int x = ax; x < bx; x += bs) {
            int ex = x + bs < bx ? x + bs : bx, ey = y + bs < by ? y + bs : by;
            uint32_t sr = 0, sg = 0, sb = 0, n = 0;
            for (int j = y; j < ey; j++) for (int i = x; i < ex; i++) { uint32_t p = d->px[(size_t)j * d->w + i]; sr += p >> 16 & 255; sg += p >> 8 & 255; sb += p & 255; n++; }
            if (!n) continue;
            uint32_t m = (sr / n) << 16 | (sg / n) << 8 | (sb / n);
            for (int j = y; j < ey; j++) for (int i = x; i < ex; i++) d->px[(size_t)j * d->w + i] = m;
        }
        break;
    }
    case AN_TEXT: {
        int sc = a->size + 2;
        draw_text(d, (int)x0, (int)y0, a->text, sc, c, lum(c) > 140 ? 0x101010 : 0xFFFFFF);
        break;
    }
    case AN_STEP: {
        double rad = 11 + a->size * 3;
        aa_disc(d, x0 + 1, y0 + 2, rad + 1, sh, 70);
        aa_disc(d, x0, y0, rad + 2, 0xFFFFFF, 256);
        aa_disc(d, x0, y0, rad, c, 256);
        wchar_t s[8]; swprintf(s, 8, L"%d", a->num);
        int sc = a->size >= 2 ? 3 : 2;
        int tw = 0; for (const wchar_t *p = s; *p; p++) tw += font_adv(*p, sc);
        tw -= sc;
        txImg = d; txCol = lum(c) > 160 ? 0x101010 : 0xFFFFFF;
        int cx = (int)lround(x0) - tw / 2, cy = (int)lround(y0) - 7 * sc / 2;
        for (const wchar_t *p = s; *p; p++) cx += font_char(cx, cy, *p, sc, 0, txCol, tx_fill);
        break;
    }
    }
}
