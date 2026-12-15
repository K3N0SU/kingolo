#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "kernel.h"
#include "gfx/gfx.h"
#include "gfx/wallpaper.h"
#include "fs/vfs.h"
#include "gfx/image.h"

char wall_error[128];

static float g_tint = 1;

static uint32_t seed_g;

static inline uint32_t hash2(int x, int y)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + seed_g * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static inline float rnd2(int x, int y) { return (hash2(x, y) & 0xFFFFFF) / 16777216.0f; }

static float vnoise(float x, float y)
{
    int xi = (int)floorf(x), yi = (int)floorf(y);
    float fx = x - xi, fy = y - yi;
    float u = fx * fx * (3 - 2 * fx), v = fy * fy * (3 - 2 * fy);
    float a = rnd2(xi, yi), b = rnd2(xi + 1, yi), c = rnd2(xi, yi + 1), d = rnd2(xi + 1, yi + 1);
    return a + (b - a) * u + (c - a) * v + (a - b - c + d) * u * v;
}

static float fbm(float x, float y, int oct)
{
    float s = 0, amp = 0.5f, norm = 0;
    for (int i = 0; i < oct; i++) {
        s += vnoise(x, y) * amp;
        norm += amp;
        x = x * 2.03f + 17.1f;
        y = y * 2.03f + 9.7f;
        amp *= 0.5f;
    }
    return s / norm;
}

static inline Color mix(Color a, Color b, float t) { return color_lerp(a, b, t); }

static inline void add_light(uint32_t *p, float r, float g, float b)
{
    int nr = (int)CR(*p) + (int)r, ng = (int)CG(*p) + (int)g, nb = (int)CB(*p) + (int)b;
    *p = RGB(CLAMP(nr, 0, 255), CLAMP(ng, 0, 255), CLAMP(nb, 0, 255));
}

static Color tone(Color base, Color accent, float k) { return color_lerp(base, accent | 0xFF000000u, k * g_tint); }
static Color pick(Color user, Color fallback) { return user ? (user | 0xFF000000u) : fallback; }

static void render_peak(Canvas *c, Color accent, const WallParams *P)
{
    int W = c->w, H = c->h;
    float horizon = H * CLAMP(P->horizon, 0.4f, 0.85f);
    float ringx = W * P->ring_x, ringy = H * P->ring_y, ringr = W * 0.122f * P->ring_size;

    Color sky_top = pick(P->sky_top, tone(RGB(6, 4, 18), accent, 0.04f));
    Color sky_mid = pick(P->sky_mid, tone(RGB(22, 10, 52), accent, 0.12f));
    Color sky_low = pick(P->sky_low, tone(RGB(82, 38, 150), accent, 0.25f));
    Color glow = pick(P->glow_color, tone(RGB(170, 110, 255), accent, 0.35f));

    int cw = W / 4 + 2, ch = H / 4 + 2;
    float *cloud = malloc(sizeof(float) * (size_t)cw * (size_t)ch);
    for (int y = 0; y < ch; y++)
        for (int x = 0; x < cw; x++) {
            float fx = x * 4.0f / W, fy = y * 4.0f / H;
            float band = expf(-powf((fy - 0.33f) / 0.13f, 2)) * (0.35f + 0.9f * expf(-powf((fx - 0.12f) / 0.22f, 2)) +
                                                             0.6f * expf(-powf((fx - 0.88f) / 0.18f, 2)));
            float n = fbm(fx * 5.0f, fy * 9.0f, 5);
            float d = (n - 0.42f) * 2.2f * band;
            d *= P->clouds;
            cloud[y * cw + x] = d < 0 ? 0 : d > 1 ? 1 : d;
        }

    for (int y = 0; y < (int)horizon + 2 && y < H; y++) {
        uint32_t *row = c->px + (size_t)y * c->stride;
        float fy = y / horizon;
        Color base = fy < 0.55f ? mix(sky_top, sky_mid, fy / 0.55f) : mix(sky_mid, sky_low, (fy - 0.55f) / 0.45f);
        for (int x = 0; x < W; x++) {
            float fx = (float)x / W;
            float g = expf(-powf((fx - 0.5f) / 0.28f, 2)) * powf(fy, 6) * 0.55f;
            Color col = mix(base, glow, g);
            float cx = x / 4.0f, cy = y / 4.0f;
            int ix = (int)cx, iy = (int)cy;
            float tx = cx - ix, ty = cy - iy;
            float c00 = cloud[iy * cw + ix], c10 = cloud[iy * cw + ix + 1];
            float c01 = cloud[(iy + 1) * cw + ix], c11 = cloud[(iy + 1) * cw + ix + 1];
            float cd = (c00 + (c10 - c00) * tx) * (1 - ty) + (c01 + (c11 - c01) * tx) * ty;
            if (cd > 0) {
                Color cc = mix(tone(RGB(60, 30, 120), accent, 0.2f), tone(RGB(190, 130, 255), accent, 0.3f), cd * 0.8f);
                col = mix(col, cc, cd * 0.85f);
            }
            row[x] = col;
        }
    }
    free(cloud);

    int nstars = (int)(W * H / 900 * CLAMP(P->stars, 0.f, 4.f));
    for (int i = 0; i < nstars; i++) {
        int x = (int)(rnd2(i, 1) * W), y = (int)(rnd2(i, 2) * horizon * 0.85f);
        float b = rnd2(i, 3);
        b = b * b * b;
        float fade = 1 - (float)y / (horizon * 0.85f);
        float v = 255 * b * fade;
        add_light(&c->px[(size_t)y * c->stride + x], v * 0.9f, v * 0.85f, v);
        if (b > 0.6f) {
            for (int k = 0; k < 4; k++) {
                int dx = k == 0 ? 1 : k == 1 ? -1 : 0, dy = k == 2 ? 1 : k == 3 ? -1 : 0;
                int xx = x + dx, yy = y + dy;
                if (xx >= 0 && xx < W && yy >= 0) add_light(&c->px[(size_t)yy * c->stride + xx], v * .3f, v * .25f, v * .35f);
            }
        }
    }

    Color ring_core = tone(RGB(235, 215, 255), accent, 0.15f);
    Color ring_glow = pick(P->ring_color, tone(RGB(190, 110, 255), accent, 0.4f));
    if (P->ring_color) ring_core = color_lerp(ring_glow, RGB(255, 255, 255), 0.6f);
    if (!P->ring) ringr = -1e6f;
    int r0 = (int)(ringy - ringr - 240), r1 = (int)(ringy + ringr + 240);
    for (int y = MAX(0, r0); y < MIN((int)horizon, r1); y++) {
        uint32_t *row = c->px + (size_t)y * c->stride;
        for (int x = (int)(ringx - ringr - 240); x < (int)(ringx + ringr + 240); x++) {
            if (x < 0 || x >= W) continue;
            float dx = x + .5f - ringx, dy = y + .5f - ringy;
            float d = fabsf(sqrtf(dx * dx + dy * dy) - ringr);
            float core = CLAMP(2.2f - d, 0.f, 1.f);
            float halo = expf(-d / 14.0f) * 0.55f + expf(-d / 45.0f) * 0.25f;
            float ia = halo * P->ring_glow;
            add_light(&row[x], CR(ring_glow) * ia, CG(ring_glow) * ia, CB(ring_glow) * ia);
            if (core > 0) row[x] = mix(row[x], ring_core, core);
        }
    }

    if (P->ranges) {
    Color far_hi = tone(RGB(120, 80, 190), accent, 0.2f), far_lo = tone(RGB(46, 24, 92), accent, 0.15f);
    for (int x = 0; x < W; x++) {
        float fx = (float)x / W;
        float ridge = 1 - fabsf(fbm(fx * 9, 3.3f, 5) * 2 - 1);
        float h = horizon - H * (0.07f + 0.09f * fbm(fx * 5, 3.3f, 5) + 0.05f * ridge * ridge + 0.05f * expf(-powf((fx - 0.25f) / 0.1f, 2)) +
                                0.05f * expf(-powf((fx - 0.78f) / 0.12f, 2)));
        for (int y = (int)h; y < (int)horizon; y++) {
            float t = (y - h) / (horizon - h);
            float snow = CLAMP(1 - t * 4, 0.f, 1.f) * (fbm(fx * 40, y * 0.05f, 3) > 0.45f ? 1.f : 0.4f);
            Color col = mix(far_hi, far_lo, t);
            col = mix(col, tone(RGB(200, 185, 240), accent, 0.1f), snow * 0.5f);
            uint32_t *p = &c->px[(size_t)y * c->stride + x];
            *p = mix(*p, col, CLAMP((y - h) * 1.5f, 0.f, 1.f) * 0.92f);
        }
    }

    }

    float basey = horizon - H * 0.02f;
    float peakx = W * 0.512f, peaky = basey - (basey - H * 0.265f) * CLAMP(P->mountain_height, 0.2f, 1.6f);
    if (P->mountain) {
    float half = W * 0.27f;
    Color rock_dark = tone(RGB(28, 14, 58), accent, 0.1f), rock = tone(RGB(70, 40, 130), accent, 0.2f);
    Color snow_lit = tone(RGB(240, 232, 255), accent, 0.08f), snow_shade = tone(RGB(150, 120, 220), accent, 0.3f);
    for (int x = (int)(peakx - half * 1.3f); x < (int)(peakx + half * 1.3f); x++) {
        if (x < 0 || x >= W) continue;
        float dx = (x - peakx) / half;
        float side = fabsf(dx);
        float shoulder = 0.10f * expf(-powf((dx + 0.42f) / 0.12f, 2)) + 0.07f * expf(-powf((dx - 0.5f) / 0.1f, 2));
        float prof = powf(side, 0.9f) * 1.02f - shoulder + 0.09f * (fbm(x * 0.012f, 1.7f, 5) - 0.5f) +
                     0.06f * (fbm(x * 0.05f, 5.1f, 3) - 0.5f) * (0.3f + side);
        float top = peaky + prof * (basey - peaky);
        if (top >= basey) continue;
        for (int y = (int)top; y < (int)basey; y++) {
            float t = (y - top) / (basey - top);
            float alt = (basey - y) / (basey - peaky);
            float streak = fbm(x * 0.045f + y * 0.012f * (dx < 0 ? 1 : -1), y * 0.008f, 4);
            float facing = -(dx * 2.2f + (streak - 0.5f) * 1.6f + (fbm(x * 0.02f, y * 0.02f, 3) - 0.5f) * 1.2f);
            float lit = 0.6f + 0.35f * (facing / (1 + fabsf(facing)));
            lit += (streak - 0.5f) * 0.5f;
            float snowline = 1.0f - 0.62f * CLAMP(P->snow, 0.f, 1.6f) + 0.18f * fbm(x * 0.02f, 7.7f, 3);
            float snow = CLAMP((alt - snowline) * 4.0f, 0.f, 1.f) * CLAMP(streak * 1.6f, 0.f, 1.f);
            Color col = mix(rock_dark, rock, CLAMP(lit * 0.6f + alt * 0.3f, 0.f, 1.f));
            Color sc = mix(snow_shade, snow_lit, CLAMP(lit, 0.f, 1.f));
            col = mix(col, sc, snow);
            col = mix(col, rock_dark, CLAMP(t * 1.4f - 0.6f, 0.f, 1.f) * 0.8f);
            uint32_t *p = &c->px[(size_t)y * c->stride + x];
            *p = mix(*p, col, CLAMP((y - top) * 1.2f, 0.f, 1.f));
        }
    }

    }

    Color tree = tone(RGB(8, 5, 20), accent, 0.03f), tree_rim = tone(RGB(40, 22, 80), accent, 0.15f);
    for (int layer = 0; P->forest && layer < 2; layer++) {
        float baseline = horizon + (layer ? 2.0f : -H * 0.012f);
        for (int i = 0; i < (int)(W / 3 * CLAMP(P->forest_density, 0.f, 2.f)); i++) {
            float x = rnd2(i, 40 + layer) * W;
            float edge = fabsf(x / W - 0.5f) * 2;
            float h = H * (0.018f + 0.03f * rnd2(i, 50 + layer) + 0.09f * powf(edge, 2.2f)) * (layer ? 1.15f : 0.7f);
            float w = h * (0.28f + 0.08f * rnd2(i, 60));
            float topy = baseline - h;
            for (int y = (int)topy; y < (int)baseline; y++) {
                if (y < 0 || y >= H) continue;
                float t = (y - topy) / h;
                float tiers = 5 + 3 * rnd2(i, 70 + layer);
                float frac = t * tiers - floorf(t * tiers);
                float tier = 0.55f + 0.45f * frac;
                float hw = w * (0.15f + 0.85f * t) * tier * 0.5f + 0.4f;
                for (int xx = (int)(x - hw); xx <= (int)(x + hw); xx++) {
                    if (xx < 0 || xx >= W) continue;
                    uint32_t *p = &c->px[(size_t)y * c->stride + xx];
                    float edgek = fabsf(xx - x) / (hw + 0.01f);
                    *p = mix(tree, tree_rim, (edgek > 0.75f && xx < x) ? 0.35f * (1 - layer * 0.5f) : 0.f);
                }
            }
        }
    }

    for (int y = (int)horizon - 3; y < (int)horizon + 3; y++)
        for (int x = 0; x < W; x++) {
            float g = expf(-powf(((float)x / W - 0.53f) / 0.06f, 2)) * (1 - fabsf(y - horizon) / 3);
            add_light(&c->px[(size_t)y * c->stride + x], 150 * g, 90 * g, 255 * g);
        }

    Color water = tone(RGB(10, 6, 30), accent, 0.08f);
    if (!P->lake) {
        for (int y = (int)horizon + 3; y < H; y++) {
            float t = (y - horizon) / (H - horizon);
            Color col = mix(tone(RGB(14, 9, 30), accent, 0.1f), RGB(4, 3, 9), CLAMP(t * 1.4f, 0.f, 1.f));
            uint32_t *row = c->px + (size_t)y * c->stride;
            for (int x = 0; x < W; x++) row[x] = col;
        }
    } else
    for (int y = (int)horizon + 3; y < H; y++) {
        uint32_t *row = c->px + (size_t)y * c->stride;
        float depth = (y - horizon) / (H - horizon);
        int sy = (int)(horizon - (y - horizon) * 1.05f);
        if (sy < 0) sy = 0;
        for (int x = 0; x < W; x++) {
            float ripple = P->ripples * sinf(y * 0.9f + fbm(x * 0.01f, y * 0.2f, 2) * 6) * (1.5f + depth * 4);
            int sx = CLAMP(x + (int)ripple, 0, W - 1);
            Color src = c->px[(size_t)sy * c->stride + sx];
            Color col = mix(src, water, 0.25f + depth * 0.55f);
            float streak = fbm(x * 0.004f, y * 0.6f, 2);
            if (streak > 0.68f) col = mix(col, glow, (streak - 0.68f) * 1.2f * (1 - depth));
            row[x] = col;
        }
    }

}

static void render_aurora(Canvas *c, Color accent)
{
    int W = c->w, H = c->h;
    Color top = RGB(3, 6, 16), bot = tone(RGB(10, 20, 40), accent, 0.2f);
    for (int y = 0; y < H; y++) {
        uint32_t *row = c->px + (size_t)y * c->stride;
        for (int x = 0; x < W; x++) {
            float fx = (float)x / W, fy = (float)y / H;
            Color col = mix(top, bot, fy);
            for (int b = 0; b < 3; b++) {
                float center = 0.3f + 0.1f * b + 0.08f * sinf(fx * (5 + b) + b * 1.3f) + 0.05f * (fbm(fx * 3, b * 3.f, 3) - 0.5f);
                float d = (fy - center) / (0.05f + 0.03f * b);
                float a = expf(-d * d) * (0.5f + 0.5f * fbm(fx * 18, fy * 2 + b, 3));
                Color bc = b == 1 ? (accent | 0xFF000000u) : tone(RGB(40, 230, 170), accent, 0.3f * b);
                col = mix(col, bc, a * 0.7f);
            }
            float dune = 0.78f + 0.05f * sinf(fx * 7) + 0.04f * fbm(fx * 4, 2, 4);
            if (fy > dune) col = mix(RGB(5, 6, 14), RGB(14, 12, 30), (fy - dune) * 3);
            row[x] = col;
        }
    }
    for (int i = 0; i < W * H / 1200; i++) {
        int x = (int)(rnd2(i, 7) * W), y = (int)(rnd2(i, 8) * H * 0.6f);
        float v = 200 * powf(rnd2(i, 9), 3);
        add_light(&c->px[(size_t)y * c->stride + x], v, v, v);
    }
}

static void render_flow(Canvas *c, Color accent)
{
    int W = c->w, H = c->h;
    (void)accent;
    static const uint32_t ribbon[][2] = {
        { 0x6FB4FF, 0x2C5FD8 }, { 0x3C7CF2, 0x1A2F9A }, { 0xFFB077, 0xE0563A }, { 0xC66BE0, 0x5A2CA8 }, { 0x2A49C8, 0x0C1450 },
    };
    const int NR = 5;
    float *crest = malloc(sizeof(float) * (size_t)W * NR);
    if (!crest) return;
    for (int i = 0; i < NR; i++) {
        float base = 0.30f + 0.14f * i, amp = 0.07f + 0.018f * i, f1 = 1.6f + 0.55f * i, f2 = 3.9f - 0.4f * i, ph = 1.7f * i + 0.6f;
        for (int x = 0; x < W; x++) {
            float fx = (float)x / W;
            float y = base + amp * sinf(fx * f1 * 3.14159f + ph) + amp * 0.45f * sinf(fx * f2 * 3.14159f - ph * 0.7f) - 0.10f * fx * (i & 1 ? -1 : 1);
            crest[i * W + x] = y * H;
        }
    }
    for (int y = 0; y < H; y++) {
        uint32_t *row = c->px + (size_t)y * c->stride;
        float fy = (float)y / H;
        for (int x = 0; x < W; x++) {
            float fx = (float)x / W;
            Color col = mix(RGB(14, 42, 112), RGB(70, 140, 235), CLAMP(fy * 1.6f + fx * 0.25f, 0.f, 1.f));
            for (int i = 0; i < NR; i++) {
                float d = y - crest[i * W + x];
                if (d < -1) continue;
                float cov = CLAMP(d + 0.5f, 0.f, 1.f);
                float depth = CLAMP(d / (H * 0.28f), 0.f, 1.f);
                Color rc = mix(RGB(ribbon[i][0] >> 16, ribbon[i][0] >> 8 & 255, ribbon[i][0] & 255), RGB(ribbon[i][1] >> 16, ribbon[i][1] >> 8 & 255, ribbon[i][1] & 255), powf(depth, 0.7f));
                float sheen = expf(-d / (H * 0.012f)) * 0.55f + expf(-d / (H * 0.07f)) * 0.12f;
                rc = mix(rc, RGB(255, 255, 255), CLAMP(sheen, 0.f, 0.8f));
                float shade = 0.5f + 0.5f * sinf(fx * 9.0f + i * 1.3f + d * 0.004f);
                rc = mix(rc, RGB(0, 0, 0), 0.10f * shade * depth);
                col = mix(col, rc, cov);
            }
            row[x] = col;
        }
    }
    free(crest);
}

static void render_gradient(Canvas *c, Color accent, const WallParams *P)
{
    Color a = pick(P->grad_a, tone(RGB(12, 8, 30), accent, 0.2f));
    Color b = pick(P->grad_b, tone(RGB(40, 20, 80), accent, 0.6f));
    Color m = pick(P->grad_c, color_lerp(a, b, 0.5f));
    float ang = P->grad_angle * (float)M_PI / 180.f, dx = cosf(ang), dy = sinf(ang);
    float span = fabsf(dx) * c->w + fabsf(dy) * c->h;
    float off = (dx < 0 ? -dx * c->w : 0) + (dy < 0 ? -dy * c->h : 0);
    for (int y = 0; y < c->h; y++) {
        uint32_t *row = c->px + (size_t)y * c->stride;
        for (int x = 0; x < c->w; x++) {
            float t = (x * dx + y * dy + off) / span;
            t += ((((x ^ y) * 0x9E37u) & 7) - 3.5f) / 2048.f;
            t = CLAMP(t, 0.f, 1.f);
            row[x] = t < .5f ? mix(a, m, t * 2) : mix(m, b, t * 2 - 1);
        }
    }
    int n = (int)(c->w * c->h / 4000 * CLAMP(P->stars, 0.f, 4.f));
    for (int i = 0; i < n; i++) {
        int x = (int)(rnd2(i, 7) * c->w), y = (int)(rnd2(i, 8) * c->h);
        float v = 160 * powf(rnd2(i, 9), 4);
        add_light(&c->px[(size_t)y * c->stride + x], v, v, v);
    }
}

static Image cached;
static char cached_path[96];

static int render_image(Canvas *c, const WallParams *P)
{
    if (strcmp(cached_path, P->image) || !cached.px) {
        image_free(&cached);
        cached_path[0] = 0;
        VNode *n = vfs_lookup(P->image);
        if (!n || vfs_is_dir(n)) {
            snprintf(wall_error, sizeof wall_error, "%s: file not found", P->image);
            return -1;
        }
        char err[96];
        double t0 = time_msf();
        if (image_decode(vfs_data(n), vfs_size(n), &cached, err) != 0) {
            snprintf(wall_error, sizeof wall_error, "%s", err);
            return -1;
        }
        snprintf(cached_path, sizeof cached_path, "%s", P->image);
        kprintf("wallpaper: decoded %s (%dx%d) in %.0f ms\n", P->image, cached.w, cached.h, time_msf() - t0);
    }
    int iw = cached.w, ih = cached.h;
    float sx = (float)iw / c->w, sy = (float)ih / c->h;
    float ox = 0, oy = 0, kx = sx, ky = sy;
    if (P->fit != 2) {
        float scale = P->fit == 0 ? MIN(sx, sy) : MAX(sx, sy);
        kx = ky = scale;
        ox = (iw - c->w * scale) / 2;
        oy = (ih - c->h * scale) / 2;
    }
    int box = (int)MAX(1.f, kx);
    for (int y = 0; y < c->h; y++) {
        uint32_t *row = c->px + (size_t)y * c->stride;
        float fy = oy + (y + .5f) * ky - .5f;
        for (int x = 0; x < c->w; x++) {
            float fx = ox + (x + .5f) * kx - .5f;
            if (fx < -1 || fy < -1 || fx > iw || fy > ih) { row[x] = RGB(0, 0, 0); continue; }
            if (box > 1) {
                int x0 = (int)(fx - box / 2.f), y0 = (int)(fy - box / 2.f);
                uint32_t r = 0, g = 0, b = 0, n = 0;
                for (int yy = y0; yy < y0 + box; yy += 1 + box / 4)
                    for (int xx = x0; xx < x0 + box; xx += 1 + box / 4) {
                        uint32_t p = cached.px[(size_t)CLAMP(yy, 0, ih - 1) * iw + CLAMP(xx, 0, iw - 1)];
                        r += CR(p); g += CG(p); b += CB(p); n++;
                    }
                row[x] = RGB(r / n, g / n, b / n);
                continue;
            }
            int x0 = (int)floorf(fx), y0 = (int)floorf(fy);
            float tx = fx - x0, ty = fy - y0;
            float acc[3] = { 0, 0, 0 };
            for (int k = 0; k < 4; k++) {
                int xx = CLAMP(x0 + (k & 1), 0, iw - 1), yy = CLAMP(y0 + (k >> 1), 0, ih - 1);
                uint32_t p = cached.px[(size_t)yy * iw + xx];
                float w = ((k & 1) ? tx : 1 - tx) * ((k >> 1) ? ty : 1 - ty);
                acc[0] += CR(p) * w; acc[1] += CG(p) * w; acc[2] += CB(p) * w;
            }
            row[x] = RGB((int)acc[0], (int)acc[1], (int)acc[2]);
        }
    }
    return 0;
}

void wall_defaults(WallParams *p)
{
    memset(p, 0, sizeof *p);
    strcpy(p->style, "flow");
    p->seed = 7;
    p->tint = 1;
    p->ring = p->ranges = p->mountain = p->forest = p->lake = 1;
    p->ring_size = 1;
    p->ring_x = 0.5f;
    p->ring_y = 0.395f;
    p->ring_glow = 1;
    p->stars = 1;
    p->clouds = 1;
    p->horizon = 0.64f;
    p->mountain_height = 1;
    p->snow = 1;
    p->forest_density = 1;
    p->ripples = 1;
    p->vignette = 1;
    p->grad_angle = 60;
}

typedef struct { const char *name; char kind; size_t off; } WallKey;
#define F(n) { #n, 'f', offsetof(WallParams, n) }
#define B(n) { #n, 'b', offsetof(WallParams, n) }
#define C(n) { #n, 'c', offsetof(WallParams, n) }
static const WallKey keys[] = {
    F(tint), C(sky_top), C(sky_mid), C(sky_low), C(ring_color), C(glow_color), C(grad_a), C(grad_b), C(grad_c),
    F(grad_angle), B(ring), B(ranges), B(mountain), B(forest), B(lake), F(ring_size), F(ring_x), F(ring_y),
    F(ring_glow), F(stars), F(clouds), F(horizon), F(mountain_height), F(snow), F(forest_density), F(ripples),
    F(vignette), F(dim),
};

int wall_set(WallParams *p, const char *key, const char *s, double n, int b)
{
    if (!strcmp(key, "style")) { if (!s) return -1; snprintf(p->style, sizeof p->style, "%s", s); return 0; }
    if (!strcmp(key, "image")) {
        if (!s) return -1;
        snprintf(p->image, sizeof p->image, "%s", s);
        strcpy(p->style, "image");
        return 0;
    }
    if (!strcmp(key, "fit")) {
        if (!s) return -1;
        p->fit = !strcmp(s, "contain") ? 1 : !strcmp(s, "stretch") ? 2 : 0;
        return 0;
    }
    if (!strcmp(key, "seed")) { p->seed = (unsigned)n; return 0; }
    for (size_t i = 0; i < ARRAY_LEN(keys); i++) {
        if (strcmp(keys[i].name, key)) continue;
        void *f = (char *)p + keys[i].off;
        if (keys[i].kind == 'f') *(float *)f = (float)n;
        else if (keys[i].kind == 'b') *(int *)f = b;
        else *(Color *)f = s && *s ? color_hex(s, 0) : 0;
        return 0;
    }
    return -1;
}

static void post(Canvas *c, const WallParams *P)
{
    float vig = CLAMP(P->vignette, 0.f, 2.f), dim = CLAMP(P->dim, 0.f, 0.8f);
    if (vig <= 0.001f && dim <= 0.001f) return;
    int W = c->w, H = c->h;
    for (int y = 0; y < H; y++) {
        uint32_t *row = c->px + (size_t)y * c->stride;
        float vy = (y - H * 0.5f) / (H * 0.5f);
        for (int x = 0; x < W; x++) {
            float vx = (x - W * 0.5f) / (W * 0.5f);
            float v = CLAMP(((vx * vx * 0.35f + vy * vy * 0.55f) - 0.15f) * vig, 0.f, 0.75f);
            v = 1 - (1 - v) * (1 - dim);
            if (v > 0.002f) row[x] = mix(row[x], RGB(4, 2, 10), v);
        }
    }
}

void wallpaper_render(Canvas *c, const WallParams *p, Color accent)
{
    seed_g = p->seed;
    g_tint = CLAMP(p->tint, 0.f, 2.f);
    double t0 = time_msf();
    const char *style = p->style;
    if (!strcmp(style, "image") && render_image(c, p) != 0) {
        kprintf("wallpaper: can't use %s: %s\n", p->image, wall_error);
        style = "peak";
    }
    if (!strcmp(style, "aurora")) render_aurora(c, accent);
    else if (!strcmp(style, "flow")) render_flow(c, accent);
    else if (!strcmp(style, "gradient") || !strcmp(style, "solid")) render_gradient(c, accent, p);
    else if (strcmp(style, "image")) render_peak(c, accent, p);
    post(c, p);
    kprintf("wallpaper: %s %dx%d in %.0f ms\n", style, c->w, c->h, time_msf() - t0);
}
