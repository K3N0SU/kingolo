#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "kernel.h"
#include "gfx/image.h"

static int fail(char *err, const char *msg)
{
    if (err) snprintf(err, 96, "%s", msg);
    return -1;
}

typedef struct {
    const uint8_t *in;
    size_t inlen, pos;
    uint32_t bitbuf;
    int bitcnt;
    uint8_t *out;
    size_t outlen, outcap;
    int err;
} Inf;

static int bits(Inf *s, int need)
{
    uint32_t v = s->bitbuf;
    while (s->bitcnt < need) {
        if (s->pos >= s->inlen) { s->err = 1; return 0; }
        v |= (uint32_t)s->in[s->pos++] << s->bitcnt;
        s->bitcnt += 8;
    }
    s->bitbuf = v >> need;
    s->bitcnt -= need;
    return (int)(v & ((1u << need) - 1));
}

typedef struct { short count[16], symbol[320]; } Huff;

static int huff_build(Huff *h, const short *len, int n)
{
    short offs[16];
    memset(h->count, 0, sizeof h->count);
    for (int i = 0; i < n; i++) h->count[len[i]]++;
    if (h->count[0] == n) return 0;
    int left = 1;
    for (int l = 1; l < 16; l++) {
        left <<= 1;
        left -= h->count[l];
        if (left < 0) return -1;
    }
    offs[1] = 0;
    for (int l = 1; l < 15; l++) offs[l + 1] = (short)(offs[l] + h->count[l]);
    for (int i = 0; i < n; i++)
        if (len[i]) h->symbol[offs[len[i]]++] = (short)i;
    return left;
}

static int decode_sym(Inf *s, const Huff *h)
{
    int code = 0, first = 0, index = 0;
    for (int l = 1; l < 16; l++) {
        code |= bits(s, 1);
        int count = h->count[l];
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
        if (s->err) return -1;
    }
    s->err = 1;
    return -1;
}

static int put(Inf *s, uint8_t b)
{
    if (s->outlen == s->outcap) {
        size_t nc = s->outcap ? s->outcap * 2 : 65536;
        uint8_t *n = realloc(s->out, nc);
        if (!n) { s->err = 1; return -1; }
        s->out = n;
        s->outcap = nc;
    }
    s->out[s->outlen++] = b;
    return 0;
}

static const short lbase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const short lext[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const short dbase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
static const short dext[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

static int codes(Inf *s, const Huff *lc, const Huff *dc)
{
    for (;;) {
        int sym = decode_sym(s, lc);
        if (s->err || sym < 0) return -1;
        if (sym < 256) { if (put(s, (uint8_t)sym)) return -1; continue; }
        if (sym == 256) return 0;
        sym -= 257;
        if (sym >= 29) return -1;
        int len = lbase[sym] + bits(s, lext[sym]);
        int ds = decode_sym(s, dc);
        if (ds < 0 || ds >= 30) return -1;
        size_t dist = (size_t)(dbase[ds] + bits(s, dext[ds]));
        if (s->err || dist > s->outlen) return -1;
        while (len--) if (put(s, s->out[s->outlen - dist])) return -1;
    }
}

static int inflate_block_fixed(Inf *s)
{
    static Huff lc, dc;
    static int ready;
    if (!ready) {
        short l[320];
        int i = 0;
        for (; i < 144; i++) l[i] = 8;
        for (; i < 256; i++) l[i] = 9;
        for (; i < 280; i++) l[i] = 7;
        for (; i < 288; i++) l[i] = 8;
        huff_build(&lc, l, 288);
        for (i = 0; i < 30; i++) l[i] = 5;
        huff_build(&dc, l, 30);
        ready = 1;
    }
    return codes(s, &lc, &dc);
}

static int inflate_block_dynamic(Inf *s)
{
    static const short order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    short lengths[320];
    int nlen = bits(s, 5) + 257, ndist = bits(s, 5) + 1, ncode = bits(s, 4) + 4;
    if (nlen > 286 || ndist > 30) return -1;
    memset(lengths, 0, sizeof lengths);
    for (int i = 0; i < ncode; i++) lengths[order[i]] = (short)bits(s, 3);
    Huff lc, dc;
    if (huff_build(&lc, lengths, 19) != 0) return -1;
    int idx = 0;
    while (idx < nlen + ndist) {
        int sym = decode_sym(s, &lc);
        if (sym < 0) return -1;
        if (sym < 16) { lengths[idx++] = (short)sym; continue; }
        short v = 0;
        int rep;
        if (sym == 16) {
            if (!idx) return -1;
            v = lengths[idx - 1];
            rep = 3 + bits(s, 2);
        } else if (sym == 17) rep = 3 + bits(s, 3);
        else rep = 11 + bits(s, 7);
        if (idx + rep > nlen + ndist) return -1;
        while (rep--) lengths[idx++] = v;
    }
    if (lengths[256] == 0) return -1;
    int e = huff_build(&lc, lengths, nlen);
    if (e < 0 || (e > 0 && nlen - lc.count[0] != 1)) return -1;
    e = huff_build(&dc, lengths + nlen, ndist);
    if (e < 0 || (e > 0 && ndist - dc.count[0] != 1)) return -1;
    return codes(s, &lc, &dc);
}

static int inflate_all(Inf *s)
{
    int last;
    do {
        last = bits(s, 1);
        int type = bits(s, 2);
        if (s->err) return -1;
        if (type == 0) {
            s->bitbuf = 0;
            s->bitcnt = 0;
            if (s->pos + 4 > s->inlen) return -1;
            unsigned len = s->in[s->pos] | s->in[s->pos + 1] << 8;
            s->pos += 4;
            if (s->pos + len > s->inlen) return -1;
            for (unsigned i = 0; i < len; i++) if (put(s, s->in[s->pos++])) return -1;
        } else if (type == 1) {
            if (inflate_block_fixed(s)) return -1;
        } else if (type == 2) {
            if (inflate_block_dynamic(s)) return -1;
        } else return -1;
    } while (!last);
    return 0;
}

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

static int paeth(int a, int b, int c)
{
    int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
    return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}

static int decode_png(const uint8_t *d, size_t n, Image *img, char *err)
{
    if (n < 33 || memcmp(d, "\x89PNG\r\n\x1a\n", 8)) return fail(err, "not a PNG");
    uint32_t w = 0, h = 0;
    int depth = 0, ctype = 0, interlace = 0;
    uint8_t pal[256][4];
    int npal = 0;
    memset(pal, 255, sizeof pal);
    uint8_t *idat = NULL;
    size_t idlen = 0;
    size_t p = 8;
    while (p + 12 <= n) {
        uint32_t len = be32(d + p);
        const uint8_t *type = d + p + 4, *body = d + p + 8;
        if (p + 12 + len > n) break;
        if (!memcmp(type, "IHDR", 4)) {
            w = be32(body);
            h = be32(body + 4);
            depth = body[8];
            ctype = body[9];
            interlace = body[12];
        } else if (!memcmp(type, "PLTE", 4)) {
            npal = (int)(len / 3);
            for (int i = 0; i < npal && i < 256; i++) { pal[i][0] = body[i * 3]; pal[i][1] = body[i * 3 + 1]; pal[i][2] = body[i * 3 + 2]; }
        } else if (!memcmp(type, "tRNS", 4) && ctype == 3) {
            for (uint32_t i = 0; i < len && i < 256; i++) pal[i][3] = body[i];
        } else if (!memcmp(type, "IDAT", 4)) {
            uint8_t *ni = realloc(idat, idlen + len);
            if (!ni) { free(idat); return fail(err, "out of memory"); }
            idat = ni;
            memcpy(idat + idlen, body, len);
            idlen += len;
        } else if (!memcmp(type, "IEND", 4)) break;
        p += 12 + len;
    }
    if (!w || !h || w > 16384 || h > 16384 || !idat) { free(idat); return fail(err, "bad PNG header"); }
    if (interlace) { free(idat); return fail(err, "interlaced PNGs are not supported; re-save without interlacing"); }
    int channels = ctype == 0 ? 1 : ctype == 2 ? 3 : ctype == 3 ? 1 : ctype == 4 ? 2 : ctype == 6 ? 4 : 0;
    if (!channels || (depth != 8 && depth != 16 && !(ctype == 3 || ctype == 0))) { free(idat); return fail(err, "unsupported PNG format"); }

    Inf s = { idat + 2, idlen > 6 ? idlen - 6 : 0, 0, 0, 0, NULL, 0, 0, 0 };
    int st = idlen > 2 ? inflate_all(&s) : -1;
    free(idat);
    size_t bpp_bits = (size_t)channels * (size_t)depth;
    size_t stride = (w * bpp_bits + 7) / 8, bpp = (bpp_bits + 7) / 8;
    if (st || s.outlen < (stride + 1) * h) { free(s.out); return fail(err, "corrupt PNG data"); }

    uint8_t *raw = s.out;
    for (uint32_t y = 0; y < h; y++) {
        uint8_t *row = raw + y * (stride + 1), *cur = row + 1;
        uint8_t *prev = y ? raw + (y - 1) * (stride + 1) + 1 : NULL;
        int f = row[0];
        for (size_t i = 0; i < stride; i++) {
            int a = i >= bpp ? cur[i - bpp] : 0, b = prev ? prev[i] : 0, c = (prev && i >= bpp) ? prev[i - bpp] : 0;
            int v = cur[i];
            switch (f) {
            case 1: v += a; break;
            case 2: v += b; break;
            case 3: v += (a + b) / 2; break;
            case 4: v += paeth(a, b, c); break;
            }
            cur[i] = (uint8_t)v;
        }
    }
    img->w = (int)w;
    img->h = (int)h;
    img->px = malloc((size_t)w * h * 4);
    if (!img->px) { free(raw); return fail(err, "out of memory"); }
    for (uint32_t y = 0; y < h; y++) {
        const uint8_t *r = raw + y * (stride + 1) + 1;
        uint32_t *o = img->px + (size_t)y * w;
        for (uint32_t x = 0; x < w; x++) {
            int R, G, B, A = 255;
            if (depth < 8) {
                int per = 8 / depth, sh = (per - 1 - (int)(x % (uint32_t)per)) * depth;
                int v = (r[x / (uint32_t)per] >> sh) & ((1 << depth) - 1);
                if (ctype == 3) { R = pal[v][0]; G = pal[v][1]; B = pal[v][2]; A = pal[v][3]; }
                else { R = G = B = v * 255 / ((1 << depth) - 1); }
            } else {
                size_t step = (size_t)depth / 8;
                const uint8_t *q = r + x * (size_t)channels * step;
                switch (ctype) {
                case 0: R = G = B = q[0]; break;
                case 2: R = q[0]; G = q[step]; B = q[2 * step]; break;
                case 3: R = pal[q[0]][0]; G = pal[q[0]][1]; B = pal[q[0]][2]; A = pal[q[0]][3]; break;
                case 4: R = G = B = q[0]; A = q[step]; break;
                default: R = q[0]; G = q[step]; B = q[2 * step]; A = q[3 * step]; break;
                }
            }
            o[x] = 0xFF000000u | (uint32_t)(R * A / 255) << 16 | (uint32_t)(G * A / 255) << 8 | (uint32_t)(B * A / 255);
        }
    }
    free(raw);
    return 0;
}

typedef struct { uint8_t bits[17]; uint8_t vals[256]; int mincode[17], maxcode[18], valptr[17]; } JHuff;
typedef struct { int id, h, v, tq, td, ta; int pred; } JComp;

typedef struct {
    const uint8_t *d;
    size_t n, pos;
    uint32_t buf;
    int cnt;
    int marker_hit;
} JBits;

static int jbit(JBits *b)
{
    if (b->cnt == 0) {
        if (b->pos >= b->n) { b->buf = 0; b->cnt = 8; return 0; }
        uint8_t c = b->d[b->pos];
        if (c == 0xFF) {
            uint8_t nx = b->pos + 1 < b->n ? b->d[b->pos + 1] : 0;
            if (nx == 0) b->pos += 2;
            else { b->marker_hit = 1; c = 0; }
        } else b->pos++;
        b->buf = c;
        b->cnt = 8;
    }
    b->cnt--;
    return (b->buf >> b->cnt) & 1;
}

static int jreceive(JBits *b, int s)
{
    int v = 0;
    for (int i = 0; i < s; i++) v = v << 1 | jbit(b);
    return v;
}

static int jextend(int v, int s) { return s && v < (1 << (s - 1)) ? v - (1 << s) + 1 : v; }

static int jdecode(JBits *b, const JHuff *h)
{
    int code = 0;
    for (int l = 1; l <= 16; l++) {
        code = code << 1 | jbit(b);
        if (code <= h->maxcode[l]) return h->vals[h->valptr[l] + code - h->mincode[l]];
    }
    return -1;
}

static void jhuff_build(JHuff *h)
{
    int k = 0, code = 0;
    for (int l = 1; l <= 16; l++) {
        h->valptr[l] = k;
        h->mincode[l] = code;
        code += h->bits[l];
        k += h->bits[l];
        h->maxcode[l] = h->bits[l] ? code - 1 : -1;
        code <<= 1;
    }
}

static const uint8_t zz[64] = { 0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
                                35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63 };

static float idct_tab[8][8];
static void idct8x8(const int *in, uint8_t *out)
{
    static int ready;
    if (!ready) {
        for (int x = 0; x < 8; x++)
            for (int u = 0; u < 8; u++) {
                float cu = u ? 1.f : 0.70710678f;
                float a = (float)((2 * x + 1) * u) * (float)M_PI / 16.f;
                idct_tab[x][u] = cu * (float)cos(a) / 2.f;
            }
        ready = 1;
    }
    float tmp[64];
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) {
            float s = 0;
            for (int u = 0; u < 8; u++) s += idct_tab[x][u] * in[y * 8 + u];
            tmp[y * 8 + x] = s;
        }
    for (int x = 0; x < 8; x++)
        for (int y = 0; y < 8; y++) {
            float s = 0;
            for (int v = 0; v < 8; v++) s += idct_tab[y][v] * tmp[v * 8 + x];
            int p = (int)(s + 128.5f);
            out[y * 8 + x] = (uint8_t)CLAMP(p, 0, 255);
        }
}

static int decode_jpeg(const uint8_t *d, size_t n, Image *img, char *err)
{
    if (n < 4 || d[0] != 0xFF || d[1] != 0xD8) return fail(err, "not a JPEG");
    uint16_t qt[4][64];
    JHuff *hdc = calloc(4, sizeof(JHuff)), *hac = calloc(4, sizeof(JHuff));
    JComp comp[3];
    int ncomp = 0, W = 0, H = 0, restart = 0, hmax = 1, vmax = 1;
    uint8_t *planes[3] = { 0, 0, 0 };
    int pw[3] = { 0 }, ph[3] = { 0 };
    int rc = -1;
    if (!hdc || !hac) { rc = fail(err, "out of memory"); goto done; }
    size_t p = 2;
    while (p + 4 <= n) {
        if (d[p] != 0xFF) { p++; continue; }
        int m = d[p + 1];
        if (m == 0xFF) { p++; continue; }
        if (m == 0xD9) break;
        size_t len = (size_t)(d[p + 2] << 8 | d[p + 3]);
        const uint8_t *s = d + p + 4;
        if (p + 2 + len > n) break;
        if (m == 0xDB) {
            for (size_t q = 0; q + 65 <= len - 2;) {
                int pq = s[q] >> 4, id = s[q] & 3;
                q++;
                for (int i = 0; i < 64; i++) {
                    qt[id][zz[i]] = pq ? (uint16_t)(s[q] << 8 | s[q + 1]) : s[q];
                    q += pq ? 2 : 1;
                }
            }
        } else if (m == 0xC4) {
            for (size_t q = 0; q < len - 2;) {
                int cls = s[q] >> 4, id = s[q] & 3;
                JHuff *h = cls ? &hac[id] : &hdc[id];
                q++;
                int total = 0;
                h->bits[0] = 0;
                for (int i = 1; i <= 16; i++) { h->bits[i] = s[q++]; total += h->bits[i]; }
                if (total > 256) { rc = fail(err, "bad Huffman table"); goto done; }
                memcpy(h->vals, s + q, (size_t)total);
                q += (size_t)total;
                jhuff_build(h);
            }
        } else if (m == 0xC0 || m == 0xC1) {
            H = s[1] << 8 | s[2];
            W = s[3] << 8 | s[4];
            ncomp = s[5];
            if (ncomp != 1 && ncomp != 3) { rc = fail(err, "unsupported JPEG colour format"); goto done; }
            for (int i = 0; i < ncomp; i++) {
                comp[i].id = s[6 + i * 3];
                comp[i].h = s[7 + i * 3] >> 4;
                comp[i].v = s[7 + i * 3] & 15;
                comp[i].tq = s[8 + i * 3] & 3;
                hmax = MAX(hmax, comp[i].h);
                vmax = MAX(vmax, comp[i].v);
            }
        } else if (m == 0xC2 || m == 0xC3 || (m >= 0xC5 && m <= 0xCF && m != 0xC8 && m != 0xCC)) {
            rc = fail(err, "progressive JPEGs are not supported; re-save as baseline (or PNG)");
            goto done;
        } else if (m == 0xDD) {
            restart = s[0] << 8 | s[1];
        } else if (m == 0xDA) {
            if (!W || !H || W > 16384 || H > 16384) { rc = fail(err, "bad JPEG header"); goto done; }
            int ns = s[0];
            for (int i = 0; i < ns; i++)
                for (int k = 0; k < ncomp; k++)
                    if (comp[k].id == s[1 + i * 2]) { comp[k].td = s[2 + i * 2] >> 4; comp[k].ta = s[2 + i * 2] & 15; }
            int mcux = (W + 8 * hmax - 1) / (8 * hmax), mcuy = (H + 8 * vmax - 1) / (8 * vmax);
            for (int k = 0; k < ncomp; k++) {
                pw[k] = mcux * comp[k].h * 8;
                ph[k] = mcuy * comp[k].v * 8;
                planes[k] = malloc((size_t)pw[k] * (size_t)ph[k]);
                if (!planes[k]) { rc = fail(err, "out of memory"); goto done; }
                comp[k].pred = 0;
            }
            JBits b = { d, n, p + 2 + len, 0, 0, 0 };
            int mcus = 0;
            for (int my = 0; my < mcuy; my++)
                for (int mx = 0; mx < mcux; mx++) {
                    if (restart && mcus && mcus % restart == 0) {
                        b.cnt = 0;
                        while (b.pos + 1 < n && !(b.d[b.pos] == 0xFF && b.d[b.pos + 1] >= 0xD0 && b.d[b.pos + 1] <= 0xD7)) b.pos++;
                        b.pos += 2;
                        b.marker_hit = 0;
                        for (int k = 0; k < ncomp; k++) comp[k].pred = 0;
                    }
                    mcus++;
                    for (int k = 0; k < ncomp; k++)
                        for (int by = 0; by < comp[k].v; by++)
                            for (int bx = 0; bx < comp[k].h; bx++) {
                                int blk[64];
                                memset(blk, 0, sizeof blk);
                                int t = jdecode(&b, &hdc[comp[k].td]);
                                if (t < 0) { rc = fail(err, "corrupt JPEG data"); goto done; }
                                int diff = t ? jextend(jreceive(&b, t), t) : 0;
                                comp[k].pred += diff;
                                blk[0] = comp[k].pred * qt[comp[k].tq][0];
                                for (int i = 1; i < 64;) {
                                    int rs = jdecode(&b, &hac[comp[k].ta]);
                                    if (rs < 0) { rc = fail(err, "corrupt JPEG data"); goto done; }
                                    int r = rs >> 4, sz = rs & 15;
                                    if (!sz) {
                                        if (r != 15) break;
                                        i += 16;
                                        continue;
                                    }
                                    i += r;
                                    if (i > 63) break;
                                    blk[zz[i]] = jextend(jreceive(&b, sz), sz) * qt[comp[k].tq][zz[i]];
                                    i++;
                                }
                                uint8_t outb[64];
                                idct8x8(blk, outb);
                                int ox = (mx * comp[k].h + bx) * 8, oy = (my * comp[k].v + by) * 8;
                                for (int y = 0; y < 8; y++) memcpy(planes[k] + (size_t)(oy + y) * pw[k] + ox, outb + y * 8, 8);
                            }
                }
            break;
        }
        p += 2 + len;
    }
    if (!planes[0]) { rc = fail(err, "no image data in JPEG"); goto done; }
    img->w = W;
    img->h = H;
    img->px = malloc((size_t)W * H * 4);
    if (!img->px) { rc = fail(err, "out of memory"); goto done; }
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            int Y = planes[0][(size_t)(y * comp[0].v / vmax) * pw[0] + x * comp[0].h / hmax], R, G, B;
            if (ncomp == 1) R = G = B = Y;
            else {
                int cb = planes[1][(size_t)(y * comp[1].v / vmax) * pw[1] + x * comp[1].h / hmax] - 128;
                int cr = planes[2][(size_t)(y * comp[2].v / vmax) * pw[2] + x * comp[2].h / hmax] - 128;
                R = Y + ((91881 * cr) >> 16);
                G = Y - ((22554 * cb + 46802 * cr) >> 16);
                B = Y + ((116130 * cb) >> 16);
            }
            img->px[(size_t)y * W + x] = 0xFF000000u | (uint32_t)CLAMP(R, 0, 255) << 16 | (uint32_t)CLAMP(G, 0, 255) << 8 | (uint32_t)CLAMP(B, 0, 255);
        }
    rc = 0;
done:
    for (int k = 0; k < 3; k++) free(planes[k]);
    free(hdc);
    free(hac);
    return rc;
}

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static int decode_bmp(const uint8_t *d, size_t n, Image *img, char *err)
{
    if (n < 54 || d[0] != 'B' || d[1] != 'M') return fail(err, "not a BMP");
    uint32_t off = le32(d + 10), comp = le32(d + 30);
    int w = (int)le32(d + 18), h = (int)le32(d + 22), bpp = d[28] | d[29] << 8;
    int flip = h > 0;
    if (h < 0) h = -h;
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384 || (bpp != 24 && bpp != 32) || (comp != 0 && comp != 3))
        return fail(err, "only uncompressed 24/32-bit BMPs are supported");
    size_t stride = ((size_t)w * (size_t)(bpp / 8) + 3) & ~(size_t)3;
    if (off + stride * (size_t)h > n) return fail(err, "truncated BMP");
    img->w = w;
    img->h = h;
    img->px = malloc((size_t)w * h * 4);
    if (!img->px) return fail(err, "out of memory");
    for (int y = 0; y < h; y++) {
        const uint8_t *r = d + off + (size_t)(flip ? h - 1 - y : y) * stride;
        for (int x = 0; x < w; x++, r += bpp / 8) img->px[(size_t)y * w + x] = 0xFF000000u | (uint32_t)r[2] << 16 | (uint32_t)r[1] << 8 | r[0];
    }
    return 0;
}

int image_decode(const void *data, size_t len, Image *out, char *err)
{
    const uint8_t *d = data;
    out->px = NULL;
    out->w = out->h = 0;
    if (len >= 8 && d[0] == 0x89 && d[1] == 'P') return decode_png(d, len, out, err);
    if (len >= 2 && d[0] == 0xFF && d[1] == 0xD8) return decode_jpeg(d, len, out, err);
    if (len >= 2 && d[0] == 'B' && d[1] == 'M') return decode_bmp(d, len, out, err);
    return fail(err, "unknown image format (use PNG, JPEG or BMP)");
}

int image_is_supported(const char *name)
{
    const char *dot = strrchr(name, '.');
    if (!dot) return 0;
    char e[8] = { 0 };
    for (int i = 0; i < 7 && dot[i + 1]; i++) e[i] = (char)(dot[i + 1] | 32);
    return !strcmp(e, "png") || !strcmp(e, "jpg") || !strcmp(e, "jpeg") || !strcmp(e, "bmp");
}

void image_free(Image *img)
{
    free(img->px);
    img->px = NULL;
}
