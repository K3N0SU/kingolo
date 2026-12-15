#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "kernel.h"
#include "gfx/gfx.h"

Rect rect_intersect(Rect a, Rect b)
{
    int x0 = MAX(a.x, b.x), y0 = MAX(a.y, b.y);
    int x1 = MIN(a.x + a.w, b.x + b.w), y1 = MIN(a.y + a.h, b.y + b.h);
    Rect r = { x0, y0, x1 > x0 ? x1 - x0 : 0, y1 > y0 ? y1 - y0 : 0 };
    return r;
}

int rect_empty(Rect r) { return r.w <= 0 || r.h <= 0; }

Rect rect_union(Rect a, Rect b)
{
    if (rect_empty(a)) return b;
    if (rect_empty(b)) return a;
    int x0 = MIN(a.x, b.x), y0 = MIN(a.y, b.y);
    int x1 = MAX(a.x + a.w, b.x + b.w), y1 = MAX(a.y + a.h, b.y + b.h);
    return rect(x0, y0, x1 - x0, y1 - y0);
}

int rect_contains(Rect r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }
Rect rect_inset(Rect r, int d) { return rect(r.x + d, r.y + d, r.w - 2 * d, r.h - 2 * d); }

Color color_alpha(Color c, float a)
{
    int na = (int)(CA(c) * a + 0.5f);
    return (c & 0xFFFFFF) | ((uint32_t)CLAMP(na, 0, 255) << 24);
}

Color color_lerp(Color a, Color b, float t)
{
    t = CLAMP(t, 0.f, 1.f);
#define L(s) (uint32_t)((float)(((a) >> (s)) & 255) + ((float)(((b) >> (s)) & 255) - (float)(((a) >> (s)) & 255)) * t + 0.5f)
    return (L(24) << 24) | (L(16) << 16) | (L(8) << 8) | L(0);
#undef L
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c |= 32;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

Color color_hex(const char *s, Color fallback)
{
    if (!s) return fallback;
    if (*s == '#') s++;
    size_t n = strlen(s);
    if (n != 6 && n != 8) return fallback;
    uint32_t v = 0;
    for (size_t i = 0; i < n; i++) {
        int h = hexval(s[i]);
        if (h < 0) return fallback;
        v = v << 4 | (uint32_t)h;
    }
    return n == 6 ? 0xFF000000u | v : (v >> 8) | (v & 255) << 24;
}

Canvas canvas_new(int w, int h)
{
    Canvas c;
    c.w = w;
    c.h = h;
    c.stride = w;
    c.px = calloc((size_t)w * (size_t)h, 4);
    if (!c.px) panic("out of memory for a %dx%d canvas", w, h);
    canvas_reset_clip(&c);
    return c;
}

void canvas_free(Canvas *c)
{
    free(c->px);
    c->px = NULL;
}

void canvas_reset_clip(Canvas *c) { c->clip = rect(0, 0, c->w, c->h); }

static inline uint32_t blend(uint32_t d, Color s, uint32_t a)
{
    if (a >= 255) return s | 0xFF000000u;
    if (a == 0) return d;
    uint32_t ia = 255 - a;
    uint32_t rb = ((s & 0xFF00FF) * a + (d & 0xFF00FF) * ia + 0x800080) >> 8 & 0xFF00FF;
    uint32_t g = ((s & 0x00FF00) * a + (d & 0x00FF00) * ia + 0x008000) >> 8 & 0x00FF00;
    return 0xFF000000u | rb | g;
}

static Rect clip_of(const Canvas *c, Rect r) { return rect_intersect(rect_intersect(r, c->clip), rect(0, 0, c->w, c->h)); }

void gfx_fill(Canvas *c, Rect r, Color col)
{
    r = clip_of(c, r);
    uint32_t a = CA(col);
    if (rect_empty(r) || !a) return;
    for (int y = r.y; y < r.y + r.h; y++) {
        uint32_t *row = c->px + (size_t)y * c->stride + r.x;
        if (a == 255) {
            for (int x = 0; x < r.w; x++) row[x] = col;
        } else {
            for (int x = 0; x < r.w; x++) row[x] = blend(row[x], col, a);
        }
    }
}

static inline float rbox_sd(float px, float py, float cx, float cy, float hw, float hh, float r)
{
    float qx = fabsf(px - cx) - (hw - r), qy = fabsf(py - cy) - (hh - r);
    if (qx <= 0 || qy <= 0) return (qx > qy ? qx : qy) - r;
    float ox = qx, oy = qy;
    float inside = qx > qy ? qx : qy;
    return sqrtf(ox * ox + oy * oy) + (inside < 0 ? inside : 0) - r;
}

typedef Color (*Shader)(int x, int y, void *ud);

static void rrect_shaded(Canvas *c, Rect r, float radius, Color col, Shader shade, void *ud)
{
    Rect cl = clip_of(c, r);
    if (rect_empty(cl)) return;
    float rad = CLAMP(radius, 0.f, (float)MIN(r.w, r.h) / 2);
    float cx = r.x + r.w / 2.f, cy = r.y + r.h / 2.f, hw = r.w / 2.f, hh = r.h / 2.f;
    int band = (int)ceilf(rad) + 1;
    for (int y = cl.y; y < cl.y + cl.h; y++) {
        uint32_t *row = c->px + (size_t)y * c->stride;
        int corner_row = y < r.y + band || y >= r.y + r.h - band;
        for (int x = cl.x; x < cl.x + cl.w; x++) {
            float cov = 1;
            if (corner_row && (x < r.x + band || x >= r.x + r.w - band)) {
                float d = rbox_sd(x + .5f, y + .5f, cx, cy, hw, hh, rad);
                cov = CLAMP(0.5f - d, 0.f, 1.f);
                if (cov <= 0) continue;
            }
            Color s = shade ? shade(x, y, ud) : col;
            uint32_t a = (uint32_t)(CA(s) * cov + 0.5f);
            row[x] = blend(row[x], s, a);
        }
    }
}

void gfx_rrect(Canvas *c, Rect r, float radius, Color col)
{
    if (radius <= 0.5f) { gfx_fill(c, r, col); return; }
    if (!CA(col)) return;
    rrect_shaded(c, r, radius, col, NULL, NULL);
}

typedef struct { Rect r; Color a, b; int horiz; } Grad;
static Color grad_shade(int x, int y, void *ud)
{
    Grad *g = ud;
    float t = g->horiz ? (x - g->r.x) / (float)MAX(1, g->r.w - 1) : (y - g->r.y) / (float)MAX(1, g->r.h - 1);
    return color_lerp(g->a, g->b, t);
}

void gfx_rrect_vgrad(Canvas *c, Rect r, float radius, Color top, Color bottom)
{
    Grad g = { r, top, bottom, 0 };
    rrect_shaded(c, r, radius, 0, grad_shade, &g);
}

void gfx_rrect_hgrad(Canvas *c, Rect r, float radius, Color left, Color right)
{
    Grad g = { r, left, right, 1 };
    rrect_shaded(c, r, radius, 0, grad_shade, &g);
}

typedef struct {
    int kind;
    const Canvas *a, *b;
    Color tint;
    float frost, sat;
    uint32_t gen;
    uint64_t used;
    Canvas px;
    uint8_t *ok;
} Layer;

#define NLAYERS 4
static Layer layers[NLAYERS];
static uint32_t backdrop_gen = 1;
static uint64_t layer_clock;

void gfx_backdrop_changed(void) { backdrop_gen++; }

static Layer *layer_get(int kind, const Canvas *a, const Canvas *b, Color tint, float frost, float sat)
{
    Layer *victim = &layers[0];
    for (int i = 0; i < NLAYERS; i++) {
        Layer *L = &layers[i];
        if (L->px.px && L->kind == kind && L->a == a && L->b == b && L->tint == tint && L->frost == frost && L->sat == sat &&
            L->px.w == a->w && L->px.h == a->h) {
            if (L->gen != backdrop_gen) { memset(L->ok, 0, (size_t)L->px.h); L->gen = backdrop_gen; }
            L->used = ++layer_clock;
            return L;
        }
        if (!L->px.px) { victim = L; break; }
        if (L->used < victim->used) victim = L;
    }
    Layer *L = victim;
    if (!L->px.px || L->px.w != a->w || L->px.h != a->h) {
        if (L->px.px) { canvas_free(&L->px); free(L->ok); }
        L->px.w = a->w;
        L->px.h = a->h;
        L->px.stride = a->w;
        L->px.px = malloc((size_t)a->w * (size_t)a->h * 4);
        L->ok = malloc((size_t)a->h);
        if (!L->px.px || !L->ok) panic("out of memory for a glass layer");
        canvas_reset_clip(&L->px);
    }
    L->kind = kind;
    L->a = a;
    L->b = b;
    L->tint = tint;
    L->frost = frost;
    L->sat = sat;
    L->gen = backdrop_gen;
    L->used = ++layer_clock;
    memset(L->ok, 0, (size_t)a->h);
    return L;
}

static uint32_t liquid_flat(const uint32_t *sp, const uint32_t *bp, Color tint, float frost, float sat)
{
    float r = (float)(*sp >> 16 & 255), g = (float)(*sp >> 8 & 255), b = (float)(*sp & 255);
    r += ((float)(*bp >> 16 & 255) - r) * frost;
    g += ((float)(*bp >> 8 & 255) - g) * frost;
    b += ((float)(*bp & 255) - b) * frost;
    if (sat != 1.f) {
        float lum = r * .299f + g * .587f + b * .114f;
        r = lum + (r - lum) * sat;
        g = lum + (g - lum) * sat;
        b = lum + (b - lum) * sat;
    }
    float ta = CA(tint) / 255.f;
    r += (CR(tint) - r) * ta;
    g += (CG(tint) - g) * ta;
    b += (CB(tint) - b) * ta;
    return RGB((int)CLAMP(r, 0.f, 255.f), (int)CLAMP(g, 0.f, 255.f), (int)CLAMP(b, 0.f, 255.f));
}

static const uint32_t *layer_row(Layer *L, int y)
{
    uint32_t *dst = L->px.px + (size_t)y * L->px.stride;
    if (L->ok[y]) return dst;
    const uint32_t *ar = L->a->px + (size_t)y * L->a->stride;
    int w = L->px.w;
    if (L->kind == 0) {
        uint32_t al = CA(L->tint);
        for (int x = 0; x < w; x++) dst[x] = blend(ar[x], L->tint, al) | 0xFF000000u;
    } else {
        const uint32_t *br = L->b->px + (size_t)y * L->b->stride;
        for (int x = 0; x < w; x++) dst[x] = liquid_flat(ar + x, br + x, L->tint, L->frost, L->sat);
    }
    L->ok[y] = 1;
    return dst;
}

static void span_tint(uint32_t *dst, const uint32_t *src, int n, Color g, uint32_t ga)
{
    if (!ga) { memcpy(dst, src, (size_t)n * 4); return; }
    uint32_t ia = 255 - ga;
    uint32_t grb = (g & 0xFF00FF) * ga + 0x800080, gg = (g & 0x00FF00) * ga + 0x008000;
    for (int i = 0; i < n; i++) {
        uint32_t d = src[i];
        dst[i] = 0xFF000000u | (((d & 0xFF00FF) * ia + grb) >> 8 & 0xFF00FF) | (((d & 0x00FF00) * ia + gg) >> 8 & 0x00FF00);
    }
}

typedef Color (*EdgeShader)(int x, int y, void *ud);

static void rrect_layer(Canvas *c, Rect r, float radius, Layer *L, int band, EdgeShader edge, void *ud, Color top, Color bottom)
{
    Rect cl = clip_of(c, r);
    if (rect_empty(cl)) return;
    float rad = CLAMP(radius, 0.f, (float)MIN(r.w, r.h) / 2);
    float cx = r.x + r.w / 2.f, cy = r.y + r.h / 2.f, hw = r.w / 2.f, hh = r.h / 2.f;
    int cband = (int)ceilf(rad) + 1;
    int B = MAX(band, cband);
    int ix0 = MAX(cl.x, r.x + B), ix1 = MIN(cl.x + cl.w, r.x + r.w - B);
    for (int y = cl.y; y < cl.y + cl.h; y++) {
        uint32_t *row = c->px + (size_t)y * c->stride;
        const uint32_t *lr = layer_row(L, y);
        float t = (y - r.y) / (float)MAX(1, r.h - 1);
        Color g = color_lerp(top, bottom, t);
        uint32_t ga = CA(g);
        int inner_row = y >= r.y + B && y < r.y + r.h - B;
        int corner_row = y < r.y + cband || y >= r.y + r.h - cband;
        int x = cl.x;
        while (x < cl.x + cl.w) {
            if (inner_row && x == ix0 && ix1 > ix0) {
                span_tint(row + x, lr + x, ix1 - x, g, ga);
                x = ix1;
                continue;
            }
            float cov = 1;
            if (corner_row && (x < r.x + cband || x >= r.x + r.w - cband)) {
                float d = rbox_sd(x + .5f, y + .5f, cx, cy, hw, hh, rad);
                cov = CLAMP(0.5f - d, 0.f, 1.f);
                if (cov <= 0) { x++; continue; }
            }
            uint32_t v = (edge && !inner_row) || (edge && (x < r.x + B || x >= r.x + r.w - B)) ? edge(x, y, ud) | 0xFF000000u : lr[x];
            if (ga) v = blend(v, g, ga);
            uint32_t a = (uint32_t)(255 * cov + 0.5f);
            row[x] = blend(row[x], v, a);
            x++;
        }
    }
}

void gfx_glass_grad(Canvas *c, Rect r, float radius, const Canvas *backdrop, Color tint, Color top, Color bottom)
{
    if (!backdrop || backdrop->w != c->w || backdrop->h != c->h) {
        gfx_rrect(c, r, radius, tint | 0xFF000000u);
        gfx_rrect_vgrad(c, r, radius, top, bottom);
        return;
    }
    Layer *L = layer_get(0, backdrop, NULL, tint, 0, 0);
    rrect_layer(c, r, radius, L, 0, NULL, NULL, top, bottom);
}

void gfx_glass(Canvas *c, Rect r, float radius, const Canvas *backdrop, Color tint)
{
    gfx_glass_grad(c, r, radius, backdrop, tint, 0, 0);
}

typedef struct {
    const Canvas *sharp, *blur;
    Color tint;
    float cx, cy, hw, hh, rad;
    float bevel, refract, chroma, spec, frost, sat, lx, ly;
} Liquid;

static inline uint32_t sample(const Canvas *c, int x, int y)
{
    x = x < 0 ? 0 : x >= c->w ? c->w - 1 : x;
    y = y < 0 ? 0 : y >= c->h ? c->h - 1 : y;
    return c->px[(size_t)y * c->stride + x];
}

static inline float liquid_chan(const Liquid *L, float x, float y, int shift)
{
    int ix = (int)x, iy = (int)y;
    float a = (float)((sample(L->sharp, ix, iy) >> shift) & 255);
    float b = (float)((sample(L->blur, ix, iy) >> shift) & 255);
    return a + (b - a) * L->frost;
}

static Color liquid_shade(int x, int y, void *ud)
{
    const Liquid *L = ud;
    float px = x + .5f, py = y + .5f;
    float depth = -rbox_sd(px, py, L->cx, L->cy, L->hw, L->hh, L->rad);
    float r, g, b, edge = 0, nx = 0, ny = 0;
    if (depth < L->bevel) {
        nx = rbox_sd(px + 1, py, L->cx, L->cy, L->hw, L->hh, L->rad) - rbox_sd(px - 1, py, L->cx, L->cy, L->hw, L->hh, L->rad);
        ny = rbox_sd(px, py + 1, L->cx, L->cy, L->hw, L->hh, L->rad) - rbox_sd(px, py - 1, L->cx, L->cy, L->hw, L->hh, L->rad);
        float len = sqrtf(nx * nx + ny * ny);
        if (len > 1e-4f) { nx /= len; ny /= len; }
        edge = 1 - CLAMP(depth / L->bevel, 0.f, 1.f);
    }
    if (edge > 0) {
        float k = edge * edge * L->refract * L->bevel * 1.6f;
        float ox = nx * k, oy = ny * k, sp = L->chroma * 0.45f;
        r = liquid_chan(L, px + ox * (1 + sp), py + oy * (1 + sp), 16);
        g = liquid_chan(L, px + ox, py + oy, 8);
        b = liquid_chan(L, px + ox * (1 - sp), py + oy * (1 - sp), 0);
    } else {
        r = liquid_chan(L, px, py, 16);
        g = liquid_chan(L, px, py, 8);
        b = liquid_chan(L, px, py, 0);
    }
    if (L->sat != 1.f) {
        float lum = r * .299f + g * .587f + b * .114f;
        r = lum + (r - lum) * L->sat;
        g = lum + (g - lum) * L->sat;
        b = lum + (b - lum) * L->sat;
    }
    float ta = CA(L->tint) / 255.f;
    r += (CR(L->tint) - r) * ta;
    g += (CG(L->tint) - g) * ta;
    b += (CB(L->tint) - b) * ta;
    if (edge > 0 && L->spec > 0) {
        float lit = nx * L->lx + ny * L->ly;
        float hl = L->spec * edge * edge * edge * (lit > 0 ? lit : -0.45f * lit);
        hl = CLAMP(hl, 0.f, 1.f);
        r += (255 - r) * hl;
        g += (255 - g) * hl;
        b += (255 - b) * hl;
    }
    int ir = (int)CLAMP(r, 0.f, 255.f), ig = (int)CLAMP(g, 0.f, 255.f), ib = (int)CLAMP(b, 0.f, 255.f);
    return RGB(ir, ig, ib);
}

void gfx_liquid(Canvas *c, Rect r, float radius, const Canvas *sharp, const Canvas *blurred, Color tint, const LiquidStyle *st)
{
    if (!sharp || !blurred || sharp->w != c->w || sharp->h != c->h || blurred->w != c->w || blurred->h != c->h) {
        gfx_glass(c, r, radius, blurred, tint);
        return;
    }
    float rad = CLAMP(radius, 0.f, (float)MIN(r.w, r.h) / 2);
    float a = st->light_deg * 3.14159265f / 180.f;
    Liquid L = {
        sharp, blurred, tint, r.x + r.w / 2.f, r.y + r.h / 2.f, r.w / 2.f, r.h / 2.f, rad,
        CLAMP(st->bevel, 1.f, (float)MIN(r.w, r.h) / 2), CLAMP(st->refraction, 0.f, 1.f), CLAMP(st->chroma, 0.f, 1.f),
        CLAMP(st->specular, 0.f, 1.f), CLAMP(st->frost, 0.f, 1.f), CLAMP(st->saturation, 0.f, 3.f), cosf(a), sinf(a),
    };
    Layer *ly = layer_get(1, sharp, blurred, tint, L.frost, L.sat);
    rrect_layer(c, r, radius, ly, (int)ceilf(L.bevel) + 1, liquid_shade, &L, 0, 0);
}

void gfx_rrect_border(Canvas *c, Rect r, float radius, float width, Color col)
{
    Rect cl = clip_of(c, rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2));
    if (rect_empty(cl) || !CA(col)) return;
    float rad = CLAMP(radius, 0.f, (float)MIN(r.w, r.h) / 2);
    float cx = r.x + r.w / 2.f, cy = r.y + r.h / 2.f, hw = r.w / 2.f, hh = r.h / 2.f;
    int inner = (int)ceilf(MAX(rad, width)) + 2;
    for (int y = cl.y; y < cl.y + cl.h; y++) {
        uint32_t *row = c->px + (size_t)y * c->stride;
        int edge_row = y < r.y + inner || y >= r.y + r.h - inner;
        for (int x = cl.x; x < cl.x + cl.w; x++) {
            if (!edge_row && x >= r.x + inner && x < r.x + r.w - inner) {
                x = r.x + r.w - inner - 1;
                continue;
            }
            float d = rbox_sd(x + .5f, y + .5f, cx, cy, hw, hh, rad);
            float cov = CLAMP(0.5f - d, 0.f, 1.f) - CLAMP(0.5f - (d + width), 0.f, 1.f);
            if (cov <= 0) continue;
            row[x] = blend(row[x], col, (uint32_t)(CA(col) * cov + 0.5f));
        }
    }
}

void gfx_shadow(Canvas *c, Rect r, float radius, float spread, Color col)
{
    int s = (int)ceilf(spread);
    Rect area = rect(r.x - s, r.y - s, r.w + 2 * s, r.h + 2 * s);
    Rect cl = clip_of(c, area);
    if (rect_empty(cl)) return;
    float rad = CLAMP(radius, 0.f, (float)MIN(r.w, r.h) / 2);
    float cx = r.x + r.w / 2.f, cy = r.y + r.h / 2.f, hw = r.w / 2.f, hh = r.h / 2.f;
    for (int y = cl.y; y < cl.y + cl.h; y++) {
        uint32_t *row = c->px + (size_t)y * c->stride;
        for (int x = cl.x; x < cl.x + cl.w; x++) {
            if (x > r.x + rad && x < r.x + r.w - rad - 1 && y > r.y + rad && y < r.y + r.h - rad - 1) {
                x = r.x + r.w - (int)rad - 2;
                continue;
            }
            float d = rbox_sd(x + .5f, y + .5f, cx, cy, hw, hh, rad);
            if (d < 0) d = 0;
            float t = 1 - d / spread;
            if (t <= 0) continue;
            row[x] = blend(row[x], col, (uint32_t)(CA(col) * t * t * t + 0.5f));
        }
    }
}

void gfx_circle(Canvas *c, float cx, float cy, float rad, Color col)
{
    Rect cl = clip_of(c, rect((int)floorf(cx - rad - 1), (int)floorf(cy - rad - 1), (int)(rad * 2 + 3), (int)(rad * 2 + 3)));
    for (int y = cl.y; y < cl.y + cl.h; y++) {
        uint32_t *row = c->px + (size_t)y * c->stride;
        float dy = y + .5f - cy;
        for (int x = cl.x; x < cl.x + cl.w; x++) {
            float dx = x + .5f - cx;
            float cov = CLAMP(rad + 0.5f - sqrtf(dx * dx + dy * dy), 0.f, 1.f);
            if (cov > 0) row[x] = blend(row[x], col, (uint32_t)(CA(col) * cov + 0.5f));
        }
    }
}

void gfx_ring(Canvas *c, float cx, float cy, float rad, float width, Color col)
{
    float outer = rad + width / 2;
    Rect cl = clip_of(c, rect((int)floorf(cx - outer - 1), (int)floorf(cy - outer - 1), (int)(outer * 2 + 3), (int)(outer * 2 + 3)));
    for (int y = cl.y; y < cl.y + cl.h; y++) {
        uint32_t *row = c->px + (size_t)y * c->stride;
        float dy = y + .5f - cy;
        for (int x = cl.x; x < cl.x + cl.w; x++) {
            float dx = x + .5f - cx;
            float d = fabsf(sqrtf(dx * dx + dy * dy) - rad);
            float cov = CLAMP(width / 2 + 0.5f - d, 0.f, 1.f);
            if (cov > 0) row[x] = blend(row[x], col, (uint32_t)(CA(col) * cov + 0.5f));
        }
    }
}

void gfx_line(Canvas *c, float x0, float y0, float x1, float y1, float width, Color col)
{
    float hw = width / 2;
    int bx0 = (int)floorf(MIN(x0, x1) - hw - 1), by0 = (int)floorf(MIN(y0, y1) - hw - 1);
    int bx1 = (int)ceilf(MAX(x0, x1) + hw + 1), by1 = (int)ceilf(MAX(y0, y1) + hw + 1);
    Rect cl = clip_of(c, rect(bx0, by0, bx1 - bx0, by1 - by0));
    float vx = x1 - x0, vy = y1 - y0, len2 = vx * vx + vy * vy;
    for (int y = cl.y; y < cl.y + cl.h; y++) {
        uint32_t *row = c->px + (size_t)y * c->stride;
        for (int x = cl.x; x < cl.x + cl.w; x++) {
            float px = x + .5f - x0, py = y + .5f - y0;
            float t = len2 > 0 ? CLAMP((px * vx + py * vy) / len2, 0.f, 1.f) : 0;
            float dx = px - vx * t, dy = py - vy * t;
            float cov = CLAMP(hw + 0.5f - sqrtf(dx * dx + dy * dy), 0.f, 1.f);
            if (cov > 0) row[x] = blend(row[x], col, (uint32_t)(CA(col) * cov + 0.5f));
        }
    }
}

void gfx_blit(Canvas *dst, int x, int y, const Canvas *src)
{
    Rect r = clip_of(dst, rect(x, y, src->w, src->h));
    for (int yy = r.y; yy < r.y + r.h; yy++)
        memcpy(dst->px + (size_t)yy * dst->stride + r.x, src->px + (size_t)(yy - y) * src->stride + (r.x - x),
               (size_t)r.w * 4);
}

static void box_pass(uint32_t *px, int n, int step, int rad, uint32_t *tmp)
{
    int win = rad * 2 + 1;
    uint32_t sr = 0, sg = 0, sb = 0;
    for (int i = -rad; i <= rad; i++) {
        uint32_t p = px[(size_t)CLAMP(i, 0, n - 1) * step];
        sr += CR(p), sg += CG(p), sb += CB(p);
    }
    for (int i = 0; i < n; i++) {
        tmp[i] = 0xFF000000u | (sr / win) << 16 | (sg / win) << 8 | sb / win;
        uint32_t out = px[(size_t)CLAMP(i - rad, 0, n - 1) * step];
        uint32_t in = px[(size_t)CLAMP(i + rad + 1, 0, n - 1) * step];
        sr += CR(in) - CR(out), sg += CG(in) - CG(out), sb += CB(in) - CB(out);
    }
    for (int i = 0; i < n; i++) px[(size_t)i * step] = tmp[i];
}

void gfx_blur(Canvas *c, int radius, int passes)
{
    uint32_t *tmp = malloc((size_t)MAX(c->w, c->h) * 4);
    if (!tmp) return;
    for (int p = 0; p < passes; p++) {
        for (int y = 0; y < c->h; y++) box_pass(c->px + (size_t)y * c->stride, c->w, 1, radius, tmp);
        for (int x = 0; x < c->w; x++) box_pass(c->px + x, c->h, c->stride, radius, tmp);
    }
    free(tmp);
}

static const Glyph *glyph(const Font *f, char ch)
{
    unsigned u = (unsigned char)ch;
    if (u < 32 || u > 126) u = '?';
    return &f->glyphs[u - 32];
}

int text_width_n(const Font *f, const char *s, int n)
{
    int w64 = 0;
    for (int i = 0; i < n && s[i]; i++) w64 += glyph(f, s[i])->adv64;
    return (w64 + 32) >> 6;
}

int text_width(const Font *f, const char *s) { return text_width_n(f, s, (int)strlen(s)); }

int gfx_text_n(Canvas *c, const Font *f, int x, int baseline, const char *s, int n, Color col)
{
    int pen64 = x << 6;
    Rect cl = clip_of(c, rect(0, 0, c->w, c->h));
    uint32_t ca = CA(col);
    for (int i = 0; i < n && s[i]; i++) {
        const Glyph *g = glyph(f, s[i]);
        int gx = (pen64 >> 6) + g->x0, gy = baseline + g->y0;
        const unsigned char *bm = font_blob + g->off;
        for (int yy = 0; yy < g->h; yy++) {
            int py = gy + yy;
            if (py < cl.y || py >= cl.y + cl.h) continue;
            uint32_t *row = c->px + (size_t)py * c->stride;
            for (int xx = 0; xx < g->w; xx++) {
                int px = gx + xx;
                if (px < cl.x || px >= cl.x + cl.w) continue;
                uint32_t a = bm[yy * g->w + xx];
                if (a) row[px] = blend(row[px], col, (a * ca + 127) / 255);
            }
        }
        pen64 += g->adv64;
    }
    return (pen64 + 32) >> 6;
}

int gfx_text(Canvas *c, const Font *f, int x, int baseline, const char *s, Color col)
{
    return gfx_text_n(c, f, x, baseline, s, (int)strlen(s), col);
}

void gfx_text_center(Canvas *c, const Font *f, Rect r, const char *s, Color col)
{
    int w = text_width(f, s);
    int cap = (f->ascent * 72) / 100;
    gfx_text(c, f, r.x + (r.w - w) / 2, r.y + (r.h + cap) / 2, s, col);
}
