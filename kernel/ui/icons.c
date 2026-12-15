#include <math.h>
#include <string.h>
#include "kernel.h"
#include "ui/ui.h"

static void tile(Canvas *c, Rect r, Color a, Color b)
{
    float rad = r.w * 0.2237f;
    int s = r.w;
    gfx_shadow(c, rect(r.x, r.y + MAX(1, s / 28), r.w, r.h), rad, s * .06f, RGBA(0, 0, 0, 70));
    gfx_rrect_vgrad(c, r, rad, color_lerp(a, RGB(255, 255, 255), .08f), b);
    gfx_rrect_vgrad(c, rect(r.x, r.y, r.w, (int)(r.h * .55f)), rad, RGBA(255, 255, 255, 46), RGBA(255, 255, 255, 0));
    gfx_rrect_vgrad(c, rect(r.x, r.y + (int)(r.h * .6f), r.w, r.h - (int)(r.h * .6f)), rad, RGBA(0, 0, 0, 0), RGBA(0, 0, 0, 34));
    gfx_rrect_border(c, r, rad, 1, RGBA(255, 255, 255, 52));
    gfx_rrect_border(c, rect_inset(r, 1), rad - 1, 1, RGBA(255, 255, 255, 14));
}

static void folder(Canvas *c, Rect r, Color back, Color front)
{
    float s = r.w;
    int x = r.x, y = r.y;
    gfx_rrect(c, rect(x + (int)(s * .06f), y + (int)(s * .16f), (int)(s * .42f), (int)(s * .2f)), s * .06f, back);
    gfx_rrect(c, rect(x + (int)(s * .06f), y + (int)(s * .24f), (int)(s * .88f), (int)(s * .62f)), s * .08f, back);
    gfx_rrect_vgrad(c, rect(x + (int)(s * .06f), y + (int)(s * .34f), (int)(s * .88f), (int)(s * .54f)), s * .08f, front,
                    color_lerp(front, back, 0.5f));
}

static void gear(Canvas *c, float cx, float cy, float r, Color col, Color hole)
{
    for (int i = 0; i < 8; i++) {
        float a = i * (float)M_PI / 4;
        gfx_line(c, cx + cosf(a) * r * 0.55f, cy + sinf(a) * r * 0.55f, cx + cosf(a) * r, cy + sinf(a) * r, r * 0.34f, col);
    }
    gfx_circle(c, cx, cy, r * 0.74f, col);
    gfx_circle(c, cx, cy, r * 0.32f, hole);
}

void icon_draw(Canvas *c, const char *id, Rect r)
{
    if (rect_empty(rect_intersect(c->clip, rect_inset(r, -2)))) return;
    float s = (float)r.w, cx = r.x + s / 2, cy = r.y + r.h / 2.f;
    Color white = RGB(255, 255, 255);

    if (!strcmp(id, "terminal")) {
        tile(c, r, RGB(52, 46, 74), RGB(20, 16, 34));
        gfx_line(c, cx - s * .2f, cy - s * .12f, cx - s * .04f, cy, s * .07f, RGB(134, 239, 172));
        gfx_line(c, cx - s * .04f, cy, cx - s * .2f, cy + s * .12f, s * .07f, RGB(134, 239, 172));
        gfx_line(c, cx + s * .02f, cy + s * .15f, cx + s * .22f, cy + s * .15f, s * .07f, white);
    } else if (!strcmp(id, "files")) {
        tile(c, r, RGB(96, 165, 250), RGB(37, 99, 235));
        folder(c, rect_inset(r, (int)(s * .16f)), RGB(254, 240, 138), RGB(250, 204, 21));
    } else if (!strcmp(id, "settings")) {
        tile(c, r, RGB(120, 118, 140), RGB(60, 58, 76));
        gear(c, cx, cy, s * .3f, RGB(235, 235, 245), RGB(80, 78, 96));
    } else if (!strcmp(id, "monitor")) {
        tile(c, r, RGB(45, 212, 191), RGB(13, 110, 120));
        float px[] = { -.28f, -.14f, -.05f, .06f, .16f, .28f }, py[] = { .12f, .02f, .14f, -.16f, -.02f, -.1f };
        for (int i = 0; i < 5; i++)
            gfx_line(c, cx + px[i] * s, cy + py[i] * s, cx + px[i + 1] * s, cy + py[i + 1] * s, s * .06f, white);
    } else if (!strcmp(id, "notes")) {
        tile(c, r, RGB(253, 224, 71), RGB(234, 140, 10));
        gfx_rrect(c, rect((int)(cx - s * .22f), (int)(cy - s * .27f), (int)(s * .44f), (int)(s * .54f)), s * .05f, RGB(255, 252, 240));
        for (int i = 0; i < 4; i++)
            gfx_line(c, cx - s * .13f, cy - s * .14f + i * s * .1f, cx + (i == 3 ? .02f : .13f) * s, cy - s * .14f + i * s * .1f,
                     s * .035f, RGB(180, 150, 90));
    } else if (!strcmp(id, "snake")) {
        tile(c, r, RGB(74, 222, 128), RGB(21, 128, 61));
        for (int i = 0; i < 7; i++) {
            float t = i / 6.f;
            gfx_circle(c, cx - s * .26f + t * s * .5f, cy + sinf(t * 5.5f) * s * .13f, s * (.075f - t * .015f), RGB(236, 253, 245));
        }
        gfx_circle(c, cx + s * .25f, cy + sinf(5.5f) * s * .13f, s * .03f, RGB(21, 128, 61));
    } else if (!strcmp(id, "calc")) {
        tile(c, r, RGB(72, 72, 80), RGB(28, 28, 32));
        gfx_rrect(c, rect((int)(cx - s * .27f), (int)(cy - s * .3f), (int)(s * .54f), (int)(s * .16f)), s * .04f, RGBA(255, 255, 255, 60));
        for (int i = 0; i < 6; i++) {
            int col = i % 3, row = i / 3;
            float bx = cx - s * .27f + col * s * .195f, by = cy - s * .06f + row * s * .19f;
            Color k = col == 2 ? RGB(255, 159, 10) : RGBA(255, 255, 255, 200);
            gfx_circle(c, bx + s * .075f, by + s * .075f, s * .075f, k);
        }
    } else if (!strcmp(id, "about") || !strcmp(id, "logo")) {
        if (!strcmp(id, "about")) tile(c, r, g_theme.accent, g_theme.accent2);
        float w = s * (!strcmp(id, "logo") ? .16f : .1f);
        Color a = !strcmp(id, "logo") ? g_theme.accent : white, b = !strcmp(id, "logo") ? g_theme.accent2 : white;
        gfx_line(c, cx - s * .24f, cy - s * .2f, cx, cy + s * .22f, w, a);
        gfx_line(c, cx, cy + s * .22f, cx + s * .24f, cy - s * .2f, w, b);
    } else if (!strcmp(id, "thispc")) {
        Rect scr = rect((int)(cx - s * .4f), (int)(cy - s * .34f), (int)(s * .8f), (int)(s * .52f));
        gfx_rrect(c, scr, s * .06f, RGB(196, 181, 253));
        gfx_rrect_vgrad(c, rect_inset(scr, (int)(s * .05f)), s * .03f, g_theme.accent2, g_theme.accent);
        gfx_rrect(c, rect((int)(cx - s * .06f), scr.y + scr.h, (int)(s * .12f), (int)(s * .12f)), 1, RGB(196, 181, 253));
        gfx_rrect(c, rect((int)(cx - s * .22f), scr.y + scr.h + (int)(s * .11f), (int)(s * .44f), (int)(s * .06f)), s * .03f,
                  RGB(196, 181, 253));
    } else if (!strcmp(id, "trash")) {
        gfx_rrect(c, rect((int)(cx - s * .3f), (int)(cy - s * .3f), (int)(s * .6f), (int)(s * .09f)), s * .04f, RGB(191, 219, 254));
        gfx_rrect_vgrad(c, rect((int)(cx - s * .25f), (int)(cy - s * .19f), (int)(s * .5f), (int)(s * .55f)), s * .08f,
                        RGB(147, 197, 253), RGB(59, 130, 246));
        for (int i = -1; i <= 1; i++) gfx_line(c, cx + i * s * .11f, cy - s * .08f, cx + i * s * .11f, cy + s * .25f, s * .04f, RGBA(255, 255, 255, 170));
    } else if (!strcmp(id, "projects") || !strcmp(id, "folder")) {
        folder(c, r, RGB(99, 102, 241), RGB(129, 140, 248));
    } else if (!strcmp(id, "games")) {
        Rect pad = rect((int)(cx - s * .4f), (int)(cy - s * .2f), (int)(s * .8f), (int)(s * .42f));
        gfx_rrect_vgrad(c, pad, s * .2f, RGB(196, 132, 252), RGB(126, 34, 206));
        gfx_line(c, cx - s * .24f, cy, cx - s * .1f, cy, s * .06f, white);
        gfx_line(c, cx - s * .17f, cy - s * .07f, cx - s * .17f, cy + s * .07f, s * .06f, white);
        gfx_circle(c, cx + s * .14f, cy - s * .03f, s * .045f, white);
        gfx_circle(c, cx + s * .24f, cy + s * .04f, s * .045f, white);
    } else if (!strcmp(id, "web")) {
        tile(c, r, RGB(56, 189, 248), RGB(37, 99, 235));
        float R = s * .29f, lw = s * .042f;
        gfx_ring(c, cx, cy, R, lw, white);
        for (int k = 0; k < 24; k++) {
            float a0 = k * 6.2832f / 24, a1 = (k + 1) * 6.2832f / 24;
            gfx_line(c, cx + cosf(a0) * R * .42f, cy + sinf(a0) * R, cx + cosf(a1) * R * .42f, cy + sinf(a1) * R, lw * .85f, white);
        }
        gfx_line(c, cx - R, cy, cx + R, cy, lw * .85f, white);
        gfx_line(c, cx - R * .87f, cy - R * .48f, cx + R * .87f, cy - R * .48f, lw * .7f, RGBA(255, 255, 255, 200));
        gfx_line(c, cx - R * .87f, cy + R * .48f, cx + R * .87f, cy + R * .48f, lw * .7f, RGBA(255, 255, 255, 200));
    } else if (!strcmp(id, "chromium")) {
        tile(c, r, RGB(251, 146, 60), RGB(190, 24, 93));
        float R = s * .29f;
        gfx_circle(c, cx, cy, R, RGBA(255, 255, 255, 235));
        gfx_circle(c, cx, cy, R * .8f, RGB(49, 46, 129));
        gfx_line(c, cx - R * .5f, cy + R * .5f, cx, cy, s * .07f, RGB(253, 186, 116));
        gfx_line(c, cx, cy, cx + R * .5f, cy - R * .5f, s * .07f, RGB(255, 255, 255));
        gfx_circle(c, cx, cy, s * .035f, RGB(49, 46, 129));
    } else if (!strcmp(id, "foot")) {
        tile(c, r, RGB(30, 41, 59), RGB(2, 6, 23));
        gfx_text_center(c, &font_semi13, rect(r.x, r.y + r.h / 4, r.w, r.h / 2), "$_", RGB(250, 204, 21));
    } else if (!strcmp(id, "windows") || !strcmp(id, "winnotepad")) {
        tile(c, r, RGB(56, 189, 248), RGB(37, 99, 235));
        Rect w = rect((int)(cx - s * .3f), (int)(cy - s * .24f), (int)(s * .6f), (int)(s * .48f));
        gfx_rrect(c, w, s * .05f, RGB(239, 246, 255));
        gfx_fill(c, rect(w.x, w.y, w.w, (int)(s * .1f)), RGB(30, 64, 175));
        if (!strcmp(id, "winnotepad"))
            for (int k = 0; k < 3; k++)
                gfx_fill(c, rect(w.x + (int)(s * .07f), w.y + (int)(s * (.17f + k * .085f)), (int)(s * (k == 2 ? .26f : .44f)), (int)(s * .03f)), RGB(148, 163, 184));
        else
            gfx_text_center(c, &font_semi13, rect(w.x, w.y + (int)(s * .1f), w.w, w.h - (int)(s * .1f)), ".exe", RGB(30, 64, 175));
    } else if (!strcmp(id, "linuxapp")) {
        tile(c, r, RGB(99, 102, 241), RGB(67, 56, 202));
        Rect w = rect((int)(cx - s * .28f), (int)(cy - s * .22f), (int)(s * .56f), (int)(s * .44f));
        gfx_rrect(c, w, s * .05f, RGB(238, 242, 255));
        gfx_fill(c, rect(w.x, w.y + (int)(s * .1f), w.w, (int)(s * .03f)), RGB(165, 180, 252));
    } else if (!strcmp(id, "image")) {
        Rect p = rect((int)(cx - s * .36f), (int)(cy - s * .3f), (int)(s * .72f), (int)(s * .6f));
        gfx_rrect_vgrad(c, p, s * .08f, RGB(125, 211, 252), RGB(167, 139, 250));
        gfx_circle(c, cx + s * .16f, cy - s * .12f, s * .07f, RGB(254, 249, 195));
        gfx_line(c, p.x + s * .06f, p.y + p.h - s * .08f, cx - s * .06f, cy - s * .02f, s * .07f, RGB(76, 29, 149));
        gfx_line(c, cx - s * .06f, cy - s * .02f, p.x + p.w - s * .06f, p.y + p.h - s * .08f, s * .07f, RGB(76, 29, 149));
    } else if (!strcmp(id, "file") || !strcmp(id, "script")) {
        Rect p = rect((int)(cx - s * .28f), (int)(cy - s * .36f), (int)(s * .56f), (int)(s * .72f));
        gfx_rrect(c, p, s * .06f, RGB(226, 222, 240));
        gfx_rrect(c, rect(p.x + p.w - (int)(s * .18f), p.y, (int)(s * .18f), (int)(s * .18f)), s * .04f, RGB(180, 172, 210));
        if (!strcmp(id, "script")) gfx_text_center(c, &font_semi13, rect(p.x, p.y + p.h / 3, p.w, p.h / 2), "rk", g_theme.accent);
    } else if (!strcmp(id, "glass")) {
        tile(c, r, RGB(103, 232, 249), RGB(14, 116, 144));
        gfx_rrect(c, rect((int)(cx - s * .26f), (int)(cy - s * .24f), (int)(s * .34f), (int)(s * .34f)), s * .08f, RGBA(255, 255, 255, 120));
        gfx_rrect(c, rect((int)(cx - s * .08f), (int)(cy - s * .06f), (int)(s * .34f), (int)(s * .34f)), s * .08f, RGBA(255, 255, 255, 200));
    } else if (!strcmp(id, "layout")) {
        tile(c, r, RGB(129, 140, 248), RGB(67, 56, 202));
        Rect a = rect((int)(cx - s * .28f), (int)(cy - s * .24f), (int)(s * .56f), (int)(s * .48f));
        gfx_rrect_border(c, a, s * .06f, s * .05f, white);
        gfx_fill(c, rect(a.x + a.w * 5 / 12, a.y, (int)(s * .05f) + 1, a.h), white);
    } else if (!strcmp(id, "wallpaper")) {
        tile(c, r, RGB(244, 114, 182), RGB(147, 51, 234));
        gfx_circle(c, cx + s * .14f, cy - s * .14f, s * .07f, white);
        for (int i = 0; i < (int)(s * .56f); i++) {
            float t = i / (s * .56f);
            float h = (t < .45f ? t / .45f : (1 - t) / .55f) * s * .3f;
            gfx_fill(c, rect((int)(cx - s * .28f) + i, (int)(cy + s * .2f - h), 1, (int)h + 1), RGBA(255, 255, 255, 230));
        }
    } else if (!strcmp(id, "display")) {
        tile(c, r, RGB(96, 165, 250), RGB(29, 78, 216));
        gfx_rrect(c, rect((int)(cx - s * .28f), (int)(cy - s * .22f), (int)(s * .56f), (int)(s * .36f)), s * .05f, white);
        gfx_fill(c, rect((int)(cx - s * .03f), (int)(cy + s * .14f), (int)(s * .06f) + 1, (int)(s * .08f)), white);
        gfx_rrect(c, rect((int)(cx - s * .14f), (int)(cy + s * .21f), (int)(s * .28f), (int)(s * .05f) + 1), s * .02f, white);
    } else if (!strcmp(id, "palette")) {
        tile(c, r, RGB(253, 186, 116), RGB(234, 88, 12));
        Color d[4] = { RGB(239, 68, 68), RGB(34, 197, 94), RGB(59, 130, 246), RGB(250, 204, 21) };
        gfx_circle(c, cx, cy, s * .3f, white);
        for (int k = 0; k < 4; k++) gfx_circle(c, cx + cosf(k * 1.5708f + .785f) * s * .15f, cy + sinf(k * 1.5708f + .785f) * s * .15f, s * .07f, d[k]);
    } else if (!strcmp(id, "scripting")) {
        tile(c, r, RGB(64, 64, 72), RGB(24, 24, 28));
        gfx_text_center(c, s >= 40 ? &font_semi20 : &font_semi13, r, "{ }", RGB(134, 239, 172));
    } else if (!strcmp(id, "lock")) {
        tile(c, r, RGB(156, 163, 175), RGB(75, 85, 99));
        gfx_ring(c, cx, cy - s * .08f, s * .13f, s * .055f, white);
        gfx_rrect(c, rect((int)(cx - s * .22f), (int)(cy - s * .04f), (int)(s * .44f), (int)(s * .3f)), s * .06f, white);
    } else if (!strcmp(id, "power")) {
        tile(c, r, RGB(255, 99, 99), RGB(220, 38, 38));
        float R = s * .24f;
        for (int k = 0; k < 20; k++) {
            float a0 = 0.6f + k * 0.2535f, a1 = a0 + 0.2535f;
            gfx_line(c, cx + sinf(a0) * R, cy + s * .03f - cosf(a0) * R, cx + sinf(a1) * R, cy + s * .03f - cosf(a1) * R, s * .075f, white);
        }
        gfx_line(c, cx, cy - s * .27f, cx, cy - s * .02f, s * .075f, white);
    } else if (!strcmp(id, "apps")) {
        tile(c, r, RGB(167, 139, 250), RGB(109, 40, 217));
        float q = s * .16f, g = s * .06f;
        for (int k = 0; k < 4; k++)
            gfx_rrect(c, rect((int)(cx - q - g / 2 + (k % 2) * (q + g)), (int)(cy - q - g / 2 + (k / 2) * (q + g)), (int)q, (int)q), q * .3f, white);
    } else if (!strcmp(id, "videos")) {
        tile(c, r, RGB(251, 113, 133), RGB(225, 29, 72));
        for (int i = 0; i < (int)(s * .34f); i++) {
            float t = i / (s * .34f);
            gfx_fill(c, rect((int)(cx - s * .12f + i), (int)(cy - s * .2f * (1 - t)), 1, (int)(s * .4f * (1 - t)) + 1), white);
        }
    } else if (!strcmp(id, "steam") || !strcmp(id, "gamemode")) {
        int gm = !strcmp(id, "gamemode");
        tile(c, r, gm ? RGB(74, 222, 128) : RGB(71, 85, 105), gm ? RGB(22, 163, 74) : RGB(15, 23, 42));
        gfx_rrect(c, rect((int)(cx - s * .3f), (int)(cy - s * .14f), (int)(s * .6f), (int)(s * .3f)), s * .13f, white);
        Color k = gm ? RGB(22, 163, 74) : RGB(30, 41, 59);
        gfx_fill(c, rect((int)(cx - s * .2f), (int)(cy - s * .015f), (int)(s * .12f), (int)(s * .04f) + 1), k);
        gfx_fill(c, rect((int)(cx - s * .16f), (int)(cy - s * .055f), (int)(s * .04f) + 1, (int)(s * .12f)), k);
        gfx_circle(c, cx + s * .13f, cy - s * .03f, s * .035f, k);
        gfx_circle(c, cx + s * .2f, cy + s * .04f, s * .035f, k);
    } else if (!strcmp(id, "minecraft")) {
        tile(c, r, RGB(45, 212, 191), RGB(13, 148, 136));
        float h = s * .2f;
        for (int i = 0; i < (int)(h * 2); i++) {
            float t = i / (h * 2);
            int half = (int)(s * .26f * (t < .5f ? t * 2 : 2 - t * 2));
            gfx_fill(c, rect((int)cx - half, (int)(cy - h * 1.2f + i * .5f), half * 2 + 1, 1), RGB(204, 251, 241));
        }
        gfx_rrect(c, rect((int)(cx - s * .26f), (int)(cy - s * .06f), (int)(s * .26f), (int)(s * .3f)), 1, RGB(17, 94, 89));
        gfx_rrect(c, rect((int)cx, (int)(cy - s * .06f), (int)(s * .26f), (int)(s * .3f)), 1, RGB(15, 118, 110));
    } else if (!strcmp(id, "office")) {
        tile(c, r, RGB(251, 146, 60), RGB(194, 65, 12));
        Rect pg = rect((int)(cx - s * .2f), (int)(cy - s * .27f), (int)(s * .4f), (int)(s * .54f));
        gfx_rrect(c, rect(pg.x + (int)(s * .08f), pg.y - (int)(s * .03f), pg.w, pg.h), s * .05f, RGBA(255, 255, 255, 110));
        gfx_rrect(c, pg, s * .05f, white);
        for (int k = 0; k < 4; k++)
            gfx_fill(c, rect(pg.x + (int)(s * .07f), pg.y + (int)(s * (.1f + k * .1f)), (int)(s * (k == 3 ? .15f : .26f)), MAX(1, (int)(s * .035f))), RGB(234, 88, 12));
    } else if (!strcmp(id, "store")) {
        tile(c, r, RGB(96, 165, 250), RGB(79, 70, 229));
        gfx_ring(c, cx, cy - s * .12f, s * .11f, s * .045f, white);
        gfx_rrect(c, rect((int)(cx - s * .24f), (int)(cy - s * .1f), (int)(s * .48f), (int)(s * .36f)), s * .07f, white);
        gfx_circle(c, cx, cy + s * .08f, s * .05f, RGB(79, 70, 229));
    } else if (!strcmp(id, "code") || !strcmp(id, "discord") ||
               !strcmp(id, "spotify") || !strcmp(id, "obs")) {
        static const struct { const char *id, *glyph; uint32_t a, b; } g[] = {
            { "code", "</>", 0x38BDF8, 0x1D4ED8 }, { "discord", "\"\"", 0x818CF8, 0x4338CA }, { "spotify", "~", 0x4ADE80, 0x15803D }, { "obs", "REC", 0x475569, 0x0F172A },
        };
        for (size_t i = 0; i < ARRAY_LEN(g); i++)
            if (!strcmp(id, g[i].id)) {
                tile(c, r, RGB(g[i].a >> 16, g[i].a >> 8 & 255, g[i].a & 255), RGB(g[i].b >> 16, g[i].b >> 8 & 255, g[i].b & 255));
                const Font *f = s >= 44 ? &font_semi20 : &font_semi13;
                gfx_text_center(c, f, r, g[i].glyph, white);
            }
    } else {
        tile(c, r, RGB(90, 90, 110), RGB(50, 50, 64));
    }
}

int ui_hit(Rect r, int x, int y) { return rect_contains(r, x, y); }

void ui_glass(Canvas *c, Rect r, float radius, Color tint)
{
    const Theme *t = &g_theme;
    if (t->material == 2) {
        gfx_rrect(c, r, radius, tint | 0xFF000000u);
    } else if (t->material == 1) {
        LiquidStyle ls = { t->bevel, t->refraction, t->chroma, t->specular, t->frost, t->saturation, t->light_angle };
        gfx_liquid(c, r, radius, shell_backdrop_sharp(), shell_backdrop(), tint, &ls);
    } else {
        gfx_glass_grad(c, r, radius, shell_backdrop(), tint, RGBA(255, 255, 255, 14), RGBA(255, 255, 255, 2));
    }
}

void ui_panel(Canvas *c, Rect r, float radius)
{
    if (rect_empty(rect_intersect(c->clip, rect_inset(r, -30)))) return;
    const Theme *t = &g_theme;
    if (t->shadow > 0) gfx_shadow(c, rect(r.x, r.y + 6, r.w, r.h), radius, 26, RGBA(0, 0, 0, (int)CLAMP(110 * t->shadow, 0.f, 255.f)));
    ui_glass(c, r, radius, theme_panel_tint());
    if (t->border > 0) gfx_rrect_border(c, r, radius, 1, RGBA(255, 255, 255, (int)(68 * t->border)));
}

void ui_button(Canvas *c, Rect r, const char *label, int primary, int hot)
{
    if (primary) gfx_rrect_hgrad(c, r, 9, color_lerp(g_theme.accent, RGB(255, 255, 255), hot ? .12f : 0), g_theme.accent2);
    else gfx_rrect(c, r, 9, RGBA(255, 255, 255, hot ? 40 : 22));
    gfx_rrect_border(c, r, 9, 1, RGBA(255, 255, 255, primary ? 50 : 28));
    gfx_text_center(c, &font_semi13, r, label, g_theme.text);
}

void ui_toggle(Canvas *c, Rect r, int on)
{
    gfx_rrect(c, r, r.h / 2.f, on ? g_theme.accent : RGBA(255, 255, 255, 40));
    float k = r.h / 2.f - 3;
    float x = on ? r.x + r.w - r.h / 2.f : r.x + r.h / 2.f;
    gfx_circle(c, x, r.y + r.h / 2.f, k, RGB(255, 255, 255));
}

void ui_slider(Canvas *c, Rect r, float t)
{
    t = CLAMP(t, 0.f, 1.f);
    int cy = r.y + r.h / 2;
    gfx_rrect(c, rect(r.x, cy - 3, r.w, 6), 3, RGBA(255, 255, 255, 36));
    int fill = (int)(r.w * t);
    if (fill > 0) gfx_rrect_hgrad(c, rect(r.x, cy - 3, MAX(fill, 6), 6), 3, g_theme.accent2, g_theme.accent);
    gfx_circle(c, r.x + fill, cy, 8.5f, g_theme.accent);
    gfx_circle(c, r.x + fill, cy, 5.5f, RGB(255, 255, 255));
}

void ui_textfield(Canvas *c, Rect r, const char *text, int focused, const char *placeholder)
{
    gfx_rrect(c, r, 10, RGBA(0, 0, 0, 70));
    gfx_rrect_border(c, r, 10, 1, focused ? color_alpha(g_theme.accent, .8f) : RGBA(255, 255, 255, 30));
    int base = r.y + r.h / 2 + 5;
    if (text && *text) {
        int end = gfx_text(c, &font_ui14, r.x + 12, base, text, g_theme.text);
        if (focused && (time_ms() / 530) % 2 == 0) gfx_fill(c, rect(end + 1, r.y + 9, 2, r.h - 18), g_theme.accent);
    } else {
        if (placeholder) gfx_text(c, &font_ui14, r.x + 12, base, placeholder, g_theme.subtext);
        if (focused && (time_ms() / 530) % 2 == 0) gfx_fill(c, rect(r.x + 11, r.y + 9, 2, r.h - 18), g_theme.accent);
    }
}
