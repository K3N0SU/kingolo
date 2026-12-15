#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "kernel.h"
#include "ui/ui.h"
#include "arch/io.h"
#include "fs/vfs.h"
#include "gfx/image.h"
#include "sec/sec.h"
#include "drv/sensors.h"

enum { C_LABEL, C_SWATCH, C_SLIDER, C_TOGGLE, C_CHOICE, C_BUTTON, C_TEXT, C_HUE, C_FIELD };
typedef struct {
    int type, id;
    Rect r;
    const char *label;
    float value;
} Control;

typedef struct {
    int section;
    int drag;
    int hot;
    int scroll;
} Settings;

static const char *sections[] = { "Appearance", "Glass", "Layout", "Wallpaper", "Colours", "Desktop", "Scripting", "Security" };
#define NSECT 8
#define SECT_SECURITY 7

static char pw[2][64];
static int pw_focus = -1;
static const char *sec_msg;
static const Color swatches[] = {
    0xFF0A84FF, 0xFF8B5CF6, 0xFF6366F1, 0xFF06B6D4, 0xFF10B981, 0xFF84CC16, 0xFFF59E0B, 0xFFF97316, 0xFFEF4444, 0xFFEC4899,
};
#define NSW (int)ARRAY_LEN(swatches)
#define SIDE 200

enum {
    ID_SWATCH = 100, ID_TRANSP = 200, ID_BLUR, ID_RADIUS, ID_BRIGHT, ID_DOCKSIZE,
    ID_WP_PEAK = 300, ID_WP_AURORA, ID_WP_SOLID, ID_WP_IMAGE, ID_SHUFFLE, ID_NIGHT,
    ID_W_RING, ID_W_RANGES, ID_W_MOUNTAIN, ID_W_FOREST, ID_W_LAKE,
    ID_W_RINGSIZE, ID_W_RINGY, ID_W_STARS, ID_W_CLOUDS, ID_W_HORIZON, ID_W_HEIGHT, ID_W_SNOW, ID_W_TREES, ID_W_VIG, ID_W_DIM, ID_W_TINT, ID_W_ANGLE,
    ID_W_FIT, ID_WP_FLOW, ID_IMG = 350,
    ID_DOCK_B = 400, ID_DOCK_L, ID_DOCK_R, ID_ICONS, ID_PERF, ID_24H, ID_SECS, ID_ANIM,
    ID_EDIT = 500, ID_RELOAD, ID_RESET, ID_COLRESET,
    ID_COLOR = 600,
    ID_PW1 = 700, ID_PW2, ID_PWSET, ID_PWCLEAR, ID_LOCKNOW, ID_LOCKMIN,
    ID_KNOB = 800,
    ID_KOPT = 1000,
    ID_PRESET = 1200,
};

typedef struct { const char *label; int wall; } ColTarget;
static const ColTarget targets[] = {
    { "Accent", 0 }, { "Second accent", 0 }, { "Text", 0 }, { "Panel tint", 0 },
    { "Sky, top", 1 }, { "Sky, middle", 1 }, { "Sky, horizon", 1 }, { "Ring", 1 }, { "Glow", 1 },
};
#define NTARGET (int)ARRAY_LEN(targets)

static Color *target_ptr(int i)
{
    Theme *t = &g_theme;
    Color *p[] = { &t->accent, &t->accent2, &t->text, &t->panel, &t->wall.sky_top, &t->wall.sky_mid, &t->wall.sky_low, &t->wall.ring_color, &t->wall.glow_color };
    return p[i];
}

static void rgb_to_hsv(Color c, float *h, float *s, float *v)
{
    float r = CR(c) / 255.f, g = CG(c) / 255.f, b = CB(c) / 255.f;
    float mx = MAX(r, MAX(g, b)), mn = MIN(r, MIN(g, b)), d = mx - mn;
    *v = mx;
    *s = mx > 0 ? d / mx : 0;
    if (d <= 0) { *h = 0; return; }
    float hh = mx == r ? (g - b) / d : mx == g ? 2 + (b - r) / d : 4 + (r - g) / d;
    hh /= 6;
    *h = hh < 0 ? hh + 1 : hh;
}

static Color hsv(float h, float s, float v)
{
    h = (h - floorf(h)) * 6;
    int i = (int)h;
    float f = h - i, p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f));
    float r, g, b;
    switch (i % 6) {
    case 0: r = v; g = t; b = p; break;
    case 1: r = q; g = v; b = p; break;
    case 2: r = p; g = v; b = t; break;
    case 3: r = p; g = q; b = v; break;
    case 4: r = t; g = p; b = v; break;
    default: r = v; g = p; b = q; break;
    }
    return RGB((int)(r * 255 + .5f), (int)(g * 255 + .5f), (int)(b * 255 + .5f));
}

static Color target_value(int i)
{
    Color c = *target_ptr(i);
    if (c) return c;
    const Color fallback[] = { 0, 0, 0, 0, RGB(10, 6, 26), RGB(30, 15, 66), RGB(95, 50, 165), RGB(190, 110, 255), RGB(170, 110, 255) };
    return color_lerp(fallback[i], g_theme.accent | 0xFF000000u, 0.25f);
}

static int add_knobs(int page, int x, int y, int w, Control *c, int *pn)
{
    static char labels[32][64], opts[32][4][32];
    for (int i = 0; i < theme_knob_count() && i < 32; i++) {
        const Knob *k = theme_knob(i);
        if (k->page != page) continue;
        float v = theme_knob_get(i);
        if (k->kind == K_BOOL) {
            c[(*pn)++] = (Control){ C_TOGGLE, ID_KNOB + i, rect(x, y, w, 30), k->label, v };
            y += 42;
            continue;
        }
        if (k->kind == K_ENUM) snprintf(labels[i], sizeof labels[i], "%s", k->label);
        else snprintf(labels[i], sizeof labels[i], k->hi > 10 ? "%s   %.0f" : "%s   %.2f", k->label, (double)v);
        c[(*pn)++] = (Control){ C_LABEL, 0, rect(x, y, w, 20), labels[i], 0 };
        y += 30;
        if (k->kind == K_ENUM) {
            int no = MIN(theme_knob_nopts(i), 4), bw = MIN(150, (w - (no - 1) * 8) / no);
            for (int o = 0; o < no; o++)
                c[(*pn)++] = (Control){ C_CHOICE, ID_KOPT + i * 8 + o, rect(x + o * (bw + 8), y, bw, 36),
                                        theme_knob_opt(i, o, opts[i][o], 32), (int)v == o };
            y += 54;
        } else {
            c[(*pn)++] = (Control){ C_SLIDER, ID_KNOB + i, rect(x, y, w, 22), NULL, (v - k->lo) / (k->hi - k->lo) };
            y += 46;
        }
    }
    return y;
}

static int layout(Settings *s, Rect r, Control *c)
{
    int n = 0, x = r.x + SIDE + 28, y = r.y + 34 - s->scroll, w = r.w - SIDE - 56;
#define ADD(t, i, rr, lab, v) (c[n++] = (Control){ t, i, rr, lab, v })
#define ROW(lab) do { ADD(C_LABEL, 0, rect(x, y, w, 20), lab, 0); y += 30; } while (0)
    Theme *t = &g_theme;
    switch (s->section) {
    case 0: {
        ROW("Style preset");
        int bw = MIN(118, (w - (theme_npresets - 1) * 8) / theme_npresets);
        for (int i = 0; i < theme_npresets; i++)
            ADD(C_CHOICE, ID_PRESET + i, rect(x + i * (bw + 8), y, bw, 36), theme_preset_names[i], i == theme_current_preset);
        y += 46;
        ADD(C_TEXT, 0, rect(x, y, w, 20), "A preset sets the Glass and Layout pages; every value stays adjustable.", 0); y += 34;
        ROW("Accent colour");
        for (int i = 0; i < NSW; i++) ADD(C_SWATCH, ID_SWATCH + i, rect(x + i * 44, y, 34, 34), NULL, (swatches[i] & 0xFFFFFF) == (t->accent & 0xFFFFFF));
        y += 60;
        ROW("Glass transparency");
        ADD(C_SLIDER, ID_TRANSP, rect(x, y, w, 22), NULL, 1 - t->panel_alpha); y += 46;
        ROW("Backdrop blur");
        ADD(C_SLIDER, ID_BLUR, rect(x, y, w, 22), NULL, t->blur / 60.f); y += 46;
        ROW("Corner radius");
        ADD(C_SLIDER, ID_RADIUS, rect(x, y, w, 22), NULL, t->radius / 32.f); y += 46;
        break;
    }
    case 1:
        ADD(C_TEXT, 0, rect(x, y, w, 20), "Liquid glass bends the wallpaper at its edges like a lens. The rim, fringing,", 0); y += 22;
        ADD(C_TEXT, 0, rect(x, y, w, 20), "highlight, light and frost controls shape it; Frosted and Solid ignore them.", 0); y += 34;
        y = add_knobs(1, x, y, w, c, &n);
        ADD(C_TEXT, 0, rect(x, y + 4, w, 20), "Each one is also theme(\"glass.<name>\", value) in shell.rk.", 0); y += 34;
        break;
    case 2:
        y = add_knobs(2, x, y, w, c, &n);
        ADD(C_TEXT, 0, rect(x, y + 4, w, 20), "Dock position and size are on the Desktop page.", 0); y += 34;
        break;
    case 3: {
        WallParams *wp = &t->wall;
        int peak = !strcmp(wp->style, "peak"), grad = !strcmp(wp->style, "gradient") || !strcmp(wp->style, "solid");
        ROW("Style");
        ADD(C_CHOICE, ID_WP_FLOW, rect(x, y, 104, 36), "Flow", !strcmp(wp->style, "flow"));
        ADD(C_CHOICE, ID_WP_PEAK, rect(x + 112, y, 104, 36), "Landscape", peak);
        ADD(C_CHOICE, ID_WP_AURORA, rect(x + 224, y, 104, 36), "Aurora", !strcmp(wp->style, "aurora"));
        ADD(C_CHOICE, ID_WP_SOLID, rect(x + 336, y, 104, 36), "Gradient", grad);
        ADD(C_CHOICE, ID_WP_IMAGE, rect(x + 448, y, 104, 36), "Image", !strcmp(wp->style, "image"));
        y += 50;
        ADD(C_BUTTON, ID_SHUFFLE, rect(x, y, 170, 34), "Shuffle variation", 0); y += 54;
        if (!strcmp(wp->style, "image")) {
            ROW("Images in /wallpapers");
            VNode *items[16];
            int ni = vfs_list("/wallpapers", items, 16);
            if (ni <= 0) { ADD(C_TEXT, 0, rect(x, y, w, 20), "None yet. Copy PNG or JPEG files to kingolo/wallpapers on the boot drive.", 0); y += 30; }
            for (int i = 0; i < ni && i < 16; i++) {
                if (!image_is_supported(vfs_name(items[i]))) continue;
                char path[96];
                snprintf(path, sizeof path, "/wallpapers/%s", vfs_name(items[i]));
                ADD(C_CHOICE, ID_IMG + i, rect(x, y, w, 32), vfs_name(items[i]), !strcmp(wp->image, path));
                y += 38;
            }
            y += 10;
            ADD(C_CHOICE, ID_W_FIT, rect(x, y, 200, 32), wp->fit == 0 ? "Fit: cover" : wp->fit == 1 ? "Fit: contain" : "Fit: stretch", 0); y += 50;
        }
        if (peak) {
            ROW("Scene");
            ADD(C_TOGGLE, ID_W_RING, rect(x, y, w / 2 - 12, 30), "Glowing ring", wp->ring);
            ADD(C_TOGGLE, ID_W_MOUNTAIN, rect(x + w / 2 + 12, y, w / 2 - 12, 30), "Main peak", wp->mountain); y += 40;
            ADD(C_TOGGLE, ID_W_RANGES, rect(x, y, w / 2 - 12, 30), "Far ranges", wp->ranges);
            ADD(C_TOGGLE, ID_W_FOREST, rect(x + w / 2 + 12, y, w / 2 - 12, 30), "Forest", wp->forest); y += 40;
            ADD(C_TOGGLE, ID_W_LAKE, rect(x, y, w / 2 - 12, 30), "Lake reflection", wp->lake); y += 50;
#define SL(id, label, v) do { ROW(label); ADD(C_SLIDER, id, rect(x, y, w, 22), NULL, v); y += 46; } while (0)
            SL(ID_W_RINGSIZE, "Ring size", (wp->ring_size - 0.3f) / 1.7f);
            SL(ID_W_RINGY, "Ring height", 1 - (wp->ring_y - 0.15f) / 0.5f);
            SL(ID_W_HEIGHT, "Mountain height", (wp->mountain_height - 0.2f) / 1.4f);
            SL(ID_W_SNOW, "Snow", wp->snow / 1.6f);
            SL(ID_W_TREES, "Forest density", wp->forest_density / 2);
            SL(ID_W_HORIZON, "Horizon", (wp->horizon - 0.4f) / 0.45f);
            SL(ID_W_CLOUDS, "Clouds", wp->clouds / 2);
        }
        if (grad) SL(ID_W_ANGLE, "Gradient angle", wp->grad_angle / 360.f);
        if (peak || !strcmp(wp->style, "aurora")) SL(ID_W_STARS, "Stars", wp->stars / 4);
        if (strcmp(wp->style, "image")) {
            SL(ID_W_TINT, "Accent tint", wp->tint / 2);
        }
        SL(ID_W_VIG, "Vignette", wp->vignette / 2);
        SL(ID_W_DIM, "Dim", wp->dim / 0.8f);
        SL(ID_BRIGHT, "Brightness", (t->brightness - 20) / 80.f);
#undef SL
        ADD(C_TOGGLE, ID_NIGHT, rect(x, y, w, 30), "Night light", t->night_light); y += 44;
        ADD(C_TEXT, 0, rect(x, y + 6, w, 20), "Each control is also theme(\"wall.<name>\", value) in shell.rk.", 0); y += 40;
        break;
    }
    case 4:
        ADD(C_TEXT, 0, rect(x, y, w, 20), "Drag along the rainbow for the hue, the bar below for the shade.", 0); y += 36;
        for (int i = 0; i < NTARGET; i++) {
            float h, sat, v;
            rgb_to_hsv(target_value(i), &h, &sat, &v);
            ROW(targets[i].label);
            ADD(C_SWATCH, -1 - i, rect(x + w - 30, y - 32, 30, 30), NULL, 0);
            ADD(C_HUE, ID_COLOR + i * 2, rect(x, y, w, 18), NULL, h);
            y += 26;
            ADD(C_SLIDER, ID_COLOR + i * 2 + 1, rect(x, y, w, 18), NULL, v);
            y += 40;
        }
        ADD(C_BUTTON, ID_COLRESET, rect(x, y, 200, 36), "Reset scene colours", 0); y += 50;
        break;
    case 5:
        ROW("Dock position");
        ADD(C_CHOICE, ID_DOCK_B, rect(x, y, 110, 36), "Bottom", t->dock_position == 0);
        ADD(C_CHOICE, ID_DOCK_L, rect(x + 120, y, 110, 36), "Left", t->dock_position == 1);
        ADD(C_CHOICE, ID_DOCK_R, rect(x + 240, y, 110, 36), "Right", t->dock_position == 2);
        y += 56;
        ROW("Dock icon size");
        ADD(C_SLIDER, ID_DOCKSIZE, rect(x, y, w, 22), NULL, (t->dock_icon - 28) / 52.f); y += 50;
        ADD(C_TOGGLE, ID_ICONS, rect(x, y, w, 30), "Desktop icons", t->show_icons); y += 42;
        ADD(C_TOGGLE, ID_PERF, rect(x, y, w, 30), "Performance and script widgets", t->show_perf); y += 42;
        ADD(C_TOGGLE, ID_24H, rect(x, y, w, 30), "24-hour clock", t->clock_24h); y += 42;
        ADD(C_TOGGLE, ID_SECS, rect(x, y, w, 30), "Show seconds", t->show_seconds); y += 42;
        ADD(C_TOGGLE, ID_ANIM, rect(x, y, w, 30), "Animations", t->animations); y += 42;
        break;
    case 6:
        ADD(C_TEXT, 0, rect(x, y, w, 20), "The desktop is configured by a Rook script: /config/shell.rk", 0); y += 26;
        ADD(C_TEXT, 0, rect(x, y, w, 20), "It runs at boot. Everything on this page has a theme() key there,", 0); y += 22;
        ADD(C_TEXT, 0, rect(x, y, w, 20), "and scripts can also pin apps, bind keys, run timers and add widgets.", 0); y += 40;
        ADD(C_BUTTON, ID_EDIT, rect(x, y, 170, 38), "Edit shell.rk", 1);
        ADD(C_BUTTON, ID_RELOAD, rect(x + 182, y, 150, 38), "Reload", 0); y += 54;
        ADD(C_TEXT, 0, rect(x, y, w, 20), "Changes made here are saved automatically and survive a restart.", 0); y += 30;
        ADD(C_BUTTON, ID_RESET, rect(x, y, 260, 38), "Forget saved settings", 0); y += 64;
        ADD(C_TEXT, 0, rect(x, y, w, 20), "theme(\"accent\", \"#22d3ee\")      pin(\"snake\")", 0); y += 22;
        ADD(C_TEXT, 0, rect(x, y, w, 20), "bind(\"ctrl+alt+t\", fn() { open(\"terminal\") })", 0); y += 22;
        ADD(C_TEXT, 0, rect(x, y, w, 20), "widget(\"Clock\", fn() { return now() })", 0); y += 22;
        break;
    case 7: {
        static char l1[96], l2[96], l3[96], l4[96];
        const Hardening *hd = hardening();
        ROW("Protection");
#ifdef KINGOLO_LINUX
        snprintf(l1, sizeof l1, "Memory: Linux kernel with strict W^X%s; apps isolated in their own processes", hd->nx ? " and NX" : "");
#else
        snprintf(l1, sizeof l1, "Memory: kernel code read-only (%d KB), data no-execute (%d MB)%s", hd->text_kb, hd->nx_mb, hd->wx ? "" : " - NX unsupported");
#endif
        snprintf(l2, sizeof l2, "Write protection: %s.  Randomness: %s", hd->wp ? "on" : "off", random_source());
        snprintf(l3, sizeof l3, "Password: %s", password_is_set() ? "set (PBKDF2-SHA256, 20000 rounds, random salt)" : "not set, the desktop is open to anyone");
        float tc = sensors_cpu_temp();
        if (tc >= 0) snprintf(l4, sizeof l4, "CPU: %s, %d C", sensors_cpu_model(), (int)tc);
        else snprintf(l4, sizeof l4, "CPU: %s (temperature %s)", sensors_cpu_model(), sensors_virtual() ? "hidden by the VM" : "unavailable");
        ADD(C_TEXT, 0, rect(x, y, w, 20), l1, 0); y += 24;
        ADD(C_TEXT, 0, rect(x, y, w, 20), l2, 0); y += 24;
        ADD(C_TEXT, 0, rect(x, y, w, 20), l3, 0); y += 24;
        ADD(C_TEXT, 0, rect(x, y, w, 20), l4, 0); y += 40;
        ROW(password_is_set() ? "Change password" : "Set a password");
        ADD(C_FIELD, ID_PW1, rect(x, y, w, 38), "New password", 0); y += 48;
        ADD(C_FIELD, ID_PW2, rect(x, y, w, 38), "Confirm password", 1); y += 52;
        ADD(C_BUTTON, ID_PWSET, rect(x, y, 170, 38), "Save password", 1);
        if (password_is_set()) {
            ADD(C_BUTTON, ID_PWCLEAR, rect(x + 182, y, 170, 38), "Remove password", 0);
            ADD(C_BUTTON, ID_LOCKNOW, rect(x + 364, y, 120, 38), "Lock now", 0);
        }
        y += 50;
        if (sec_msg) { ADD(C_TEXT, 0, rect(x, y, w, 20), sec_msg, 0); y += 30; }
        ROW(t->lock_minutes ? "Auto-lock when idle" : "Auto-lock when idle: off");
        ADD(C_SLIDER, ID_LOCKMIN, rect(x, y, w, 22), NULL, t->lock_minutes / 60.f); y += 34;
        static char lm[48];
        snprintf(lm, sizeof lm, t->lock_minutes ? "After %d minutes. Super+L locks at any time." : "Super+L locks at any time.", t->lock_minutes);
        ADD(C_TEXT, 0, rect(x, y, w, 20), lm, 0); y += 30;
        break;
    }
    }
    return n;
#undef ADD
#undef ROW
}

static void draw(Window *w, Canvas *c, Rect r)
{
    Settings *s = w->state;
    gfx_fill(c, rect(r.x, r.y, SIDE, r.h), RGBA(0, 0, 0, 40));
    const char *icons[] = { "about", "glass", "layout", "wallpaper", "palette", "display", "scripting", "lock" };
    for (int i = 0; i < NSECT; i++) {
        Rect it = rect(r.x + 12, r.y + 16 + i * 46, SIDE - 24, 40);
        if (i == s->section) gfx_rrect_hgrad(c, it, 10, color_alpha(g_theme.accent, .55f), color_alpha(g_theme.accent2, .2f));
        icon_draw(c, icons[i], rect(it.x + 10, it.y + 9, 22, 22));
        gfx_text(c, &font_semi14, it.x + 44, it.y + 26, sections[i], g_theme.text);
    }
    Control cs[96];
    int n = layout(s, r, cs);
    int bottom = 0;
    for (int i = 0; i < n; i++) bottom = MAX(bottom, cs[i].r.y + cs[i].r.h + s->scroll);
    int maxs = MAX(0, bottom - (r.y + r.h) + 24);
    if (s->scroll > maxs) { s->scroll = maxs; n = layout(s, r, cs); }
    Rect clip = c->clip;
    c->clip = rect_intersect(clip, rect(r.x + SIDE, r.y, r.w - SIDE, r.h));
    for (int i = 0; i < n; i++) {
        Control *k = &cs[i];
        switch (k->type) {
        case C_LABEL: gfx_text(c, &font_semi14, k->r.x, k->r.y + 16, k->label, g_theme.text); break;
        case C_TEXT: gfx_text(c, &font_ui13, k->r.x, k->r.y + 14, k->label, g_theme.subtext); break;
        case C_SWATCH:
            if (k->id < 0) {
                gfx_rrect(c, k->r, 8, target_value(-1 - k->id));
                gfx_rrect_border(c, k->r, 8, 1, RGBA(255, 255, 255, 80));
                break;
            }
            if (k->value) gfx_ring(c, k->r.x + 17, k->r.y + 17, 19, 2, RGB(255, 255, 255));
            gfx_circle(c, k->r.x + 17, k->r.y + 17, 14, swatches[k->id - ID_SWATCH]);
            break;
        case C_HUE: {
            for (int xx = 0; xx < k->r.w; xx++) gfx_fill(c, rect(k->r.x + xx, k->r.y + 3, 1, k->r.h - 6), hsv((float)xx / k->r.w, .8f, 1));
            int hx = k->r.x + (int)(k->value * k->r.w);
            gfx_rrect_border(c, rect(hx - 4, k->r.y, 8, k->r.h), 3, 2, RGB(255, 255, 255));
            break;
        }
        case C_SLIDER: ui_slider(c, k->r, k->value); break;
        case C_TOGGLE:
            gfx_text(c, &font_ui14, k->r.x, k->r.y + 20, k->label, g_theme.text);
            ui_toggle(c, rect(k->r.x + k->r.w - 48, k->r.y + 3, 48, 26), (int)k->value);
            break;
        case C_CHOICE:
            if (k->value) gfx_rrect_hgrad(c, k->r, 10, g_theme.accent, g_theme.accent2);
            else gfx_rrect(c, k->r, 10, RGBA(255, 255, 255, 22));
            gfx_text_center(c, &font_semi13, k->r, k->label, g_theme.text);
            break;
        case C_BUTTON: ui_button(c, k->r, k->label, (int)k->value, 0); break;
        case C_FIELD: {
            int fi = (int)k->value;
            char dots[64];
            size_t n = MIN(strlen(pw[fi]), sizeof dots - 1);
            memset(dots, '*', n);
            dots[n] = 0;
            ui_textfield(c, k->r, dots, pw_focus == fi, k->label);
            break;
        }
        }
    }
    c->clip = clip;
    if (maxs > 0) {
        int th = MAX(30, r.h * r.h / (r.h + maxs)), ty = r.y + (r.h - th) * s->scroll / maxs;
        gfx_rrect(c, rect(r.x + r.w - 8, ty, 4, th), 2, RGBA(255, 255, 255, 60));
    }
}

static void set_slider(int id, float t, int final)
{
    Theme *th = &g_theme;
    t = CLAMP(t, 0.f, 1.f);
    switch (id) {
    case ID_TRANSP: th->panel_alpha = 1 - t; ui_damage_all(); break;
    case ID_RADIUS: th->radius = (int)(t * 32 + .5f); ui_damage_all(); break;
    case ID_DOCKSIZE: th->dock_icon = 28 + (int)(t * 52); ui_damage_all(); break;
    case ID_BLUR: th->blur = (int)(t * 60); if (final) shell_wallpaper_changed(); break;
    case ID_BRIGHT: th->brightness = 20 + (int)(t * 80); if (final) shell_wallpaper_changed(); break;
    case ID_LOCKMIN: th->lock_minutes = (int)(t * 60 + .5f); break;
    default: {
        if (id >= ID_KNOB && id < ID_KNOB + theme_knob_count()) {
            const Knob *k = theme_knob(id - ID_KNOB);
            theme_knob_put(id - ID_KNOB, k->lo + t * (k->hi - k->lo));
            ui_damage_all();
            return;
        }
        if (id >= ID_COLOR && id < ID_COLOR + NTARGET * 2) {
            int i = (id - ID_COLOR) / 2;
            float h, sat, v;
            rgb_to_hsv(target_value(i), &h, &sat, &v);
            if ((id - ID_COLOR) % 2 == 0) { h = t; if (sat < .25f) sat = .7f; if (v < .2f) v = .6f; }
            else v = MAX(t, 0.02f);
            *target_ptr(i) = hsv(h, sat, v);
            if (targets[i].wall || i == 0) { if (final) shell_wallpaper_changed(); }
            ui_damage_all();
            return;
        }
        WallParams *w = &th->wall;
        switch (id) {
        case ID_W_RINGSIZE: w->ring_size = 0.3f + t * 1.7f; break;
        case ID_W_RINGY: w->ring_y = 0.15f + (1 - t) * 0.5f; break;
        case ID_W_HEIGHT: w->mountain_height = 0.2f + t * 1.4f; break;
        case ID_W_SNOW: w->snow = t * 1.6f; break;
        case ID_W_TREES: w->forest_density = t * 2; break;
        case ID_W_HORIZON: w->horizon = 0.4f + t * 0.45f; break;
        case ID_W_CLOUDS: w->clouds = t * 2; break;
        case ID_W_ANGLE: w->grad_angle = t * 360; break;
        case ID_W_STARS: w->stars = t * 4; break;
        case ID_W_TINT: w->tint = t * 2; break;
        case ID_W_VIG: w->vignette = t * 2; break;
        case ID_W_DIM: w->dim = t * 0.8f; break;
        default: return;
        }
        if (final) shell_wallpaper_changed();
    }
    }
}

static void act(int id)
{
    Theme *t = &g_theme;
    if (id >= ID_SWATCH && id < ID_SWATCH + NSW) {
        t->accent = swatches[id - ID_SWATCH];
        t->accent2 = swatches[(id - ID_SWATCH + 1) % NSW];
        shell_wallpaper_changed();
        return;
    }
    if (id >= ID_PRESET && id < ID_PRESET + theme_npresets) {
        theme_preset(theme_presets[id - ID_PRESET]);
        shell_wallpaper_changed();
        notify("Style", theme_preset_names[id - ID_PRESET]);
        return;
    }
    if (id >= ID_KOPT && id < ID_KOPT + theme_knob_count() * 8) {
        theme_knob_put((id - ID_KOPT) / 8, (float)((id - ID_KOPT) % 8));
        ui_damage_all();
        return;
    }
    if (id >= ID_KNOB && id < ID_KNOB + theme_knob_count()) {
        theme_knob_put(id - ID_KNOB, theme_knob_get(id - ID_KNOB) ? 0.f : 1.f);
        ui_damage_all();
        return;
    }
    if (id >= ID_IMG && id < ID_IMG + 16) {
        VNode *items[16];
        int ni = vfs_list("/wallpapers", items, 16);
        if (id - ID_IMG < ni) {
            snprintf(t->wall.image, sizeof t->wall.image, "/wallpapers/%s", vfs_name(items[id - ID_IMG]));
            strcpy(t->wall.style, "image");
            shell_wallpaper_changed();
        }
        return;
    }
    switch (id) {
    case ID_WP_FLOW: strcpy(t->wall.style, "flow"); shell_wallpaper_changed(); break;
    case ID_WP_PEAK: strcpy(t->wall.style, "peak"); shell_wallpaper_changed(); break;
    case ID_WP_AURORA: strcpy(t->wall.style, "aurora"); shell_wallpaper_changed(); break;
    case ID_WP_SOLID: strcpy(t->wall.style, "gradient"); shell_wallpaper_changed(); break;
    case ID_WP_IMAGE: {
        strcpy(t->wall.style, "image");
        VNode *items[1];
        if (!t->wall.image[0] && vfs_list("/wallpapers", items, 1) == 1)
            snprintf(t->wall.image, sizeof t->wall.image, "/wallpapers/%s", vfs_name(items[0]));
        shell_wallpaper_changed();
        break;
    }
    case ID_W_FIT: t->wall.fit = (t->wall.fit + 1) % 3; shell_wallpaper_changed(); break;
    case ID_W_RING: t->wall.ring = !t->wall.ring; shell_wallpaper_changed(); break;
    case ID_W_RANGES: t->wall.ranges = !t->wall.ranges; shell_wallpaper_changed(); break;
    case ID_W_MOUNTAIN: t->wall.mountain = !t->wall.mountain; shell_wallpaper_changed(); break;
    case ID_W_FOREST: t->wall.forest = !t->wall.forest; shell_wallpaper_changed(); break;
    case ID_W_LAKE: t->wall.lake = !t->wall.lake; shell_wallpaper_changed(); break;
    case ID_SHUFFLE: t->wall.seed = (unsigned)(rdtsc() | 1); shell_wallpaper_changed(); break;
    case ID_NIGHT: t->night_light = !t->night_light; shell_wallpaper_changed(); break;
    case ID_DOCK_B: case ID_DOCK_L: case ID_DOCK_R: t->dock_position = id - ID_DOCK_B; break;
    case ID_ICONS: t->show_icons = !t->show_icons; break;
    case ID_PERF: t->show_perf = !t->show_perf; break;
    case ID_24H: t->clock_24h = !t->clock_24h; break;
    case ID_SECS: t->show_seconds = !t->show_seconds; break;
    case ID_ANIM: t->animations = !t->animations; break;
    case ID_EDIT: { void notes_open_file(const char *); notes_open_file("/config/shell.rk"); } break;
    case ID_RELOAD: script_reload(); break;
    case ID_PWSET:
        if (!pw[0][0]) sec_msg = "Type a password first.";
        else if (strcmp(pw[0], pw[1])) sec_msg = "The two passwords don't match.";
        else if (strlen(pw[0]) < 4) sec_msg = "Use at least 4 characters.";
        else { password_set(pw[0]); sec_msg = "Password saved. Super+L locks the screen."; }
        memset(pw, 0, sizeof pw);
        pw_focus = -1;
        break;
    case ID_PWCLEAR: password_set(""); sec_msg = "Password removed."; break;
    case ID_LOCKNOW: lock_engage(); break;
    case ID_RESET: theme_reset_saved(); script_reload(); notify("Saved settings cleared", "Back to /config/shell.rk"); break;
    case ID_COLRESET:
        for (int i = 4; i < NTARGET; i++) *target_ptr(i) = 0;
        shell_wallpaper_changed();
        break;
    }
    ui_damage_all();
}

static void event(Window *w, const Event *e, int lx, int ly)
{
    Settings *s = w->state;
    Rect r = wm_content(w);
    if (e->type == EV_KEY) {
        if (!e->down || pw_focus < 0 || s->section != SECT_SECURITY) return;
        char *b = pw[pw_focus];
        size_t n = strlen(b);
        if (e->key == KEY_BACKSPACE) { if (n) b[n - 1] = 0; }
        else if (e->key == KEY_TAB) pw_focus = !pw_focus;
        else if (e->key == KEY_ENTER) { if (pw_focus == 0) pw_focus = 1; else act(ID_PWSET); }
        else if (e->key >= 32 && e->key < 127 && n < sizeof pw[0] - 1) { b[n] = (char)e->key; b[n + 1] = 0; }
        wm_damage_window(w);
        return;
    }
    if (e->type == EV_WHEEL) {
        s->scroll = MAX(0, s->scroll + e->wheel * 60);
        wm_damage_window(w);
        return;
    }
    Control cs[96];
    int n = layout(s, r, cs);
    if (e->type == EV_MOVE && s->drag >= 0) {
        for (int i = 0; i < n; i++)
            if (cs[i].id == s->drag) set_slider(s->drag, (float)(e->x - cs[i].r.x) / cs[i].r.w, 0);
        wm_damage_window(w);
        return;
    }
    if (e->type != EV_BUTTON) return;
    if (!e->down) {
        if (s->drag >= 0) {
            for (int i = 0; i < n; i++)
                if (cs[i].id == s->drag) set_slider(s->drag, (float)(e->x - cs[i].r.x) / cs[i].r.w, 1);
            s->drag = -1;
        }
        return;
    }
    for (int i = 0; i < NSECT; i++)
        if (rect_contains(rect(r.x + 12, r.y + 16 + i * 46, SIDE - 24, 40), e->x, e->y)) {
            s->section = i;
            s->scroll = 0;
            wm_damage_window(w);
            return;
        }
    for (int i = 0; i < n; i++) {
        Control *k = &cs[i];
        if (!k->id || k->r.y < r.y || !rect_contains(rect_inset(k->r, -6), e->x, e->y)) continue;
        if (k->type == C_FIELD) pw_focus = (int)k->value;
        else if (k->type == C_SLIDER || k->type == C_HUE) {
            s->drag = k->id;
            set_slider(k->id, (float)(e->x - k->r.x) / k->r.w, 0);
        } else {
            act(k->id);
        }
        wm_damage_window(w);
        return;
    }
}

static void close_settings(Window *w)
{
    memset(pw, 0, sizeof pw);
    pw_focus = -1;
    free(w->state);
}
static const WindowOps ops = { draw, event, NULL, close_settings };

void settings_launch(void)
{
    Settings *s = calloc(1, sizeof *s);
    if (!s) return;
    s->drag = -1;
    Window *w = wm_open("Settings", "settings", 820, 560, &ops, s);
    if (!w) { free(s); return; }
    wm_focus(w);
}
