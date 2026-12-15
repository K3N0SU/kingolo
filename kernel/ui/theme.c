#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "ui/ui.h"

Theme g_theme;
char g_pinned[MAX_PINNED][16];
int g_npinned;

void theme_defaults(void)
{
    Theme *t = &g_theme;
    memset(t, 0, sizeof *t);
    t->accent = RGB(139, 92, 246);
    t->accent2 = RGB(99, 102, 241);
    t->text = RGB(244, 242, 255);
    t->subtext = RGB(170, 162, 200);
    t->panel = RGB(18, 12, 38);
    t->panel_alpha = 0.62f;
    t->radius = 16;
    t->blur = 22;
    wall_defaults(&t->wall);
    t->dock_position = 0;
    t->dock_icon = 46;
    t->show_icons = 1;
    t->show_perf = 0;
    t->animations = 1;
    t->brightness = 100;
    strcpy(t->user, "Kingolo");
    strcpy(t->tagline, "");
    theme_preset("glass");
}

#define F(field) (unsigned)offsetof(Theme, field)
static const Knob knobs[] = {
    { "glass", "Material", K_ENUM, F(material), 0, 2, "Frosted|Liquid|Solid", 1 },
    { "glass.refraction", "Edge refraction", K_FLOAT, F(refraction), 0, 1, NULL, 1 },
    { "glass.bevel", "Rim width", K_FLOAT, F(bevel), 2, 48, NULL, 1 },
    { "glass.chroma", "Colour fringing", K_FLOAT, F(chroma), 0, 1, NULL, 1 },
    { "glass.specular", "Rim highlight", K_FLOAT, F(specular), 0, 1, NULL, 1 },
    { "glass.light", "Light direction (degrees)", K_FLOAT, F(light_angle), 0, 360, NULL, 1 },
    { "glass.frost", "Frost", K_FLOAT, F(frost), 0, 1, NULL, 1 },
    { "glass.saturation", "Backdrop saturation", K_FLOAT, F(saturation), 0, 2, NULL, 1 },
    { "glass.border", "Border", K_FLOAT, F(border), 0, 1, NULL, 1 },
    { "shadow", "Shadow strength", K_FLOAT, F(shadow), 0, 2, NULL, 1 },
    { "buttons", "Window buttons", K_ENUM, F(buttons), 0, 2, "Rounded|Traffic lights|Square", 2 },
    { "title", "Window title", K_ENUM, F(title_center), 0, 1, "Left|Centre", 2 },
    { "bar", "Top bar", K_ENUM, F(bar_style), 0, 1, "Floating|Menu bar", 2 },
    { "bar.search", "Search box in the bar", K_BOOL, F(bar_search), 0, 1, NULL, 2 },
    { "bar.app", "Show the focused app's name", K_BOOL, F(bar_app), 0, 1, NULL, 2 },
    { "dock.style", "Dock shape", K_ENUM, F(dock_style), 0, 1, "Panel|Pill", 2 },
    { "dock.magnify", "Dock magnification", K_FLOAT, F(magnify), 0, 1.5f, NULL, 2 },
    { "dock.indicator", "Running indicator", K_ENUM, F(dock_indicator), 0, 1, "Bar|Dot", 2 },
};
#undef F

int theme_knob_count(void) { return (int)ARRAY_LEN(knobs); }
const Knob *theme_knob(int i) { return &knobs[i]; }

float theme_knob_get(int i)
{
    const Knob *k = &knobs[i];
    char *p = (char *)&g_theme + k->off;
    return k->kind == K_FLOAT ? *(float *)p : (float)*(int *)p;
}

void theme_knob_put(int i, float v)
{
    const Knob *k = &knobs[i];
    char *p = (char *)&g_theme + k->off;
    v = CLAMP(v, k->lo, k->hi);
    if (k->kind == K_FLOAT) *(float *)p = v;
    else *(int *)p = (int)(v + .5f);
}

int theme_knob_nopts(int i)
{
    int n = 1;
    for (const char *s = knobs[i].opts; s && *s; s++) n += *s == '|';
    return knobs[i].opts ? n : 0;
}

const char *theme_knob_opt(int i, int k, char *buf, int cap)
{
    const char *s = knobs[i].opts;
    while (s && k-- > 0) { s = strchr(s, '|'); if (s) s++; }
    if (!s) { buf[0] = 0; return buf; }
    int n = 0;
    while (s[n] && s[n] != '|' && n < cap - 1) { buf[n] = s[n]; n++; }
    buf[n] = 0;
    return buf;
}

static int ieq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        char x = *a >= 'A' && *a <= 'Z' ? *a + 32 : *a, y = *b >= 'A' && *b <= 'Z' ? *b + 32 : *b;
        if (x == ' ') x = '_';
        if (y == ' ') y = '_';
        if (x != y) return 0;
    }
    return !*a && !*b;
}

int theme_knob_set(const char *key, const char *s, double n, int truthy, char *err, int cap)
{
    for (int i = 0; i < (int)ARRAY_LEN(knobs); i++) {
        const Knob *k = &knobs[i];
        if (strcmp(k->key, key)) continue;
        if (k->kind == K_BOOL) { theme_knob_put(i, truthy ? 1.f : 0.f); return 1; }
        if (k->kind == K_ENUM) {
            char b[32];
            for (int o = 0; s && o < theme_knob_nopts(i); o++)
                if (ieq(theme_knob_opt(i, o, b, sizeof b), s)) { theme_knob_put(i, (float)o); return 1; }
            if (!s && n >= 0 && n < theme_knob_nopts(i)) { theme_knob_put(i, (float)n); return 1; }
            snprintf(err, (size_t)cap, "theme(\"%s\"): expected one of %s", key, k->opts);
            return -1;
        }
        if (s) { snprintf(err, (size_t)cap, "theme(\"%s\"): expected a number from %g to %g", key, (double)k->lo, (double)k->hi); return -1; }
        theme_knob_put(i, (float)n);
        return 1;
    }
    return 0;
}

const char *const theme_presets[] = { "glass", "kingolo", "liquid", "crystal", "classic", "minimal" };
const char *const theme_preset_names[] = { "Liquid Glass", "Kingolo", "Liquid", "Crystal", "Classic", "Minimal" };
const int theme_npresets = 6;

int theme_current_preset = -1;

int theme_preset(const char *name)
{
    Theme *t = &g_theme;
    for (int i = 0; i < 6; i++)
        if (ieq(name, theme_presets[i])) theme_current_preset = i;
    t->material = 0; t->refraction = .5f; t->bevel = 16; t->chroma = .3f; t->specular = .7f; t->light_angle = 225;
    t->frost = .3f; t->saturation = 1.25f; t->border = .5f; t->shadow = 1;
    t->buttons = 0; t->title_center = 0; t->bar_style = 0; t->bar_search = 1; t->bar_app = 0;
    t->dock_style = 0; t->magnify = 0; t->dock_indicator = 0;
    if (ieq(name, "glass")) {
        t->material = 1; t->refraction = .62f; t->bevel = 18; t->chroma = .12f; t->specular = .95f; t->light_angle = 225;
        t->frost = .62f; t->saturation = 1.35f; t->border = .7f; t->shadow = .9f;
        t->buttons = 1; t->title_center = 1; t->bar_style = 1; t->bar_search = 0; t->bar_app = 1;
        t->dock_style = 1; t->magnify = .6f; t->dock_indicator = 1; t->dock_icon = 54;
        t->radius = 26; t->panel_alpha = .42f; t->panel = RGB(24, 24, 30); t->blur = 40;
        t->accent = RGB(10, 132, 255); t->accent2 = RGB(94, 92, 230);
        t->text = RGB(255, 255, 255); t->subtext = RGB(196, 198, 210);
    } else if (ieq(name, "kingolo")) {
        t->radius = 16; t->panel_alpha = .62f; t->panel = RGB(18, 12, 38); t->blur = 22;
        t->accent = RGB(139, 92, 246); t->accent2 = RGB(99, 102, 241);
        t->text = RGB(244, 242, 255); t->subtext = RGB(170, 162, 200);
    } else if (ieq(name, "liquid")) {
        t->material = 1; t->refraction = .55f; t->bevel = 20; t->chroma = .35f; t->specular = .85f; t->frost = .3f;
        t->saturation = 1.45f; t->border = .55f; t->shadow = 1.2f;
        t->buttons = 1; t->title_center = 1; t->bar_style = 1; t->bar_search = 0; t->bar_app = 1;
        t->dock_style = 1; t->magnify = .8f; t->dock_indicator = 1;
        t->radius = 24; t->panel_alpha = .24f; t->panel = RGB(28, 22, 54); t->blur = 26;
    } else if (ieq(name, "crystal")) {
        t->material = 1; t->refraction = .9f; t->bevel = 28; t->chroma = .7f; t->specular = 1; t->frost = .05f;
        t->saturation = 1.6f; t->border = .7f; t->shadow = .9f;
        t->buttons = 1; t->title_center = 1; t->bar_style = 1; t->bar_search = 0; t->bar_app = 1;
        t->dock_style = 1; t->magnify = 1; t->dock_indicator = 1;
        t->radius = 28; t->panel_alpha = .1f; t->panel = RGB(20, 16, 40); t->blur = 18;
    } else if (ieq(name, "classic")) {
        t->buttons = 2; t->radius = 8; t->panel_alpha = .72f; t->panel = RGB(24, 24, 32); t->blur = 30; t->border = .35f;
    } else if (ieq(name, "minimal")) {
        t->material = 2; t->shadow = .5f; t->border = .3f; t->radius = 6; t->panel_alpha = 1; t->panel = RGB(22, 20, 30);
        t->bar_style = 1; t->bar_search = 0;
    } else {
        return -1;
    }
    return 0;
}

Color theme_panel_tint(void)
{
    return color_alpha(g_theme.panel | 0xFF000000u, CLAMP(g_theme.panel_alpha, 0.f, 1.f));
}

void pin_app(const char *id)
{
    if (!app_find(id) || g_npinned >= MAX_PINNED) return;
    for (int i = 0; i < g_npinned; i++)
        if (strcmp(g_pinned[i], id) == 0) return;
    strncpy(g_pinned[g_npinned], id, 15);
    g_pinned[g_npinned][15] = 0;
    g_npinned++;
    ui_damage_all();
}

void unpin_app(const char *id)
{
    for (int i = 0; i < g_npinned; i++)
        if (strcmp(g_pinned[i], id) == 0) {
            memmove(g_pinned[i], g_pinned[i + 1], (size_t)(g_npinned - i - 1) * 16);
            g_npinned--;
            ui_damage_all();
            return;
        }
}

#include "fs/vfs.h"

int nvram_save(const void *data, size_t len);
int nvram_clear(void);

static Theme saved_theme;
static char saved_pins[MAX_PINNED][16];
static int saved_npinned;

static int hexcol(char *b, size_t cap, Color c) { return snprintf(b, cap, "\"#%06x\"", c & 0xFFFFFF); }

static size_t serialize(char *out, size_t cap)
{
    Theme *t = &g_theme;
    WallParams *w = &t->wall;
    size_t o = 0;
    char c[16];
#define P(...) (o += (size_t)snprintf(out + o, o < cap ? cap - o : 0, __VA_ARGS__))
#define COL(key, v) do { hexcol(c, sizeof c, v); P("theme(\"%s\", %s);\n", key, c); } while (0)
#define WCOL(key, v) do { if (v) { hexcol(c, sizeof c, v); P("theme(\"wall.%s\", %s);\n", key, c); } } while (0)
#define NUM(key, v) P("theme(\"%s\", %g);\n", key, (double)(v))
#define BOOL(key, v) P("theme(\"%s\", %s);\n", key, (v) ? "true" : "false")
    P("// Saved by Settings. Runs after shell.rk; Settings > Scripting > Reset removes it.\n");
    COL("accent", t->accent); COL("accent2", t->accent2); COL("text", t->text); COL("subtext", t->subtext); COL("panel", t->panel);
    NUM("transparency", 1 - t->panel_alpha); NUM("radius", t->radius); NUM("blur", t->blur);
    P("theme(\"dock\", \"%s\");\n", t->dock_position == 1 ? "left" : t->dock_position == 2 ? "right" : "bottom");
    NUM("dock_size", t->dock_icon); BOOL("icons", t->show_icons); BOOL("perf", t->show_perf); BOOL("clock24", t->clock_24h);
    BOOL("seconds", t->show_seconds); BOOL("animations", t->animations); NUM("brightness", t->brightness);
    BOOL("night_light", t->night_light); BOOL("focus", t->focus_mode);
    P("theme(\"user\", \"%s\");\n", t->user);
    P("theme(\"wall.style\", \"%s\");\n", w->style);
    if (w->image[0]) P("theme(\"wall.image\", \"%s\");\ntheme(\"wall.style\", \"%s\");\n", w->image, w->style);
    P("theme(\"wall.fit\", \"%s\");\n", w->fit == 1 ? "contain" : w->fit == 2 ? "stretch" : "cover");
    P("theme(\"seed\", %u);\n", w->seed);
    WCOL("sky_top", w->sky_top); WCOL("sky_mid", w->sky_mid); WCOL("sky_low", w->sky_low); WCOL("ring_color", w->ring_color);
    WCOL("glow_color", w->glow_color); WCOL("grad_a", w->grad_a); WCOL("grad_b", w->grad_b); WCOL("grad_c", w->grad_c);
    const struct { const char *k; float v; } f[] = {
        { "tint", w->tint }, { "grad_angle", w->grad_angle }, { "ring_size", w->ring_size }, { "ring_x", w->ring_x },
        { "ring_y", w->ring_y }, { "ring_glow", w->ring_glow }, { "stars", w->stars }, { "clouds", w->clouds },
        { "horizon", w->horizon }, { "mountain_height", w->mountain_height }, { "snow", w->snow },
        { "forest_density", w->forest_density }, { "ripples", w->ripples }, { "vignette", w->vignette }, { "dim", w->dim },
    };
    for (size_t i = 0; i < ARRAY_LEN(f); i++) P("theme(\"wall.%s\", %g);\n", f[i].k, (double)f[i].v);
    const struct { const char *k; int v; } b[] = { { "ring", w->ring }, { "ranges", w->ranges }, { "mountain", w->mountain }, { "forest", w->forest }, { "lake", w->lake } };
    for (size_t i = 0; i < ARRAY_LEN(b); i++) P("theme(\"wall.%s\", %s);\n", b[i].k, b[i].v ? "true" : "false");
    for (int i = 0; i < theme_knob_count(); i++) {
        const Knob *k = theme_knob(i);
        float v = theme_knob_get(i);
        if (k->kind == K_ENUM) { char b[32]; P("theme(\"%s\", \"%s\");\n", k->key, theme_knob_opt(i, (int)v, b, sizeof b)); }
        else if (k->kind == K_BOOL) BOOL(k->key, v != 0);
        else NUM(k->key, v);
    }
    NUM("lock_minutes", t->lock_minutes);
    if (t->lock_record[0]) P("theme(\"lock_record\", \"%s\");\n", t->lock_record);
    P("unpin_all();\n");
    for (int i = 0; i < g_npinned; i++) P("pin(\"%s\");\n", g_pinned[i]);
#undef P
#undef COL
#undef WCOL
#undef NUM
#undef BOOL
    return o;
}

void theme_mark_saved(void)
{
    saved_theme = g_theme;
    memcpy(saved_pins, g_pinned, sizeof saved_pins);
    saved_npinned = g_npinned;
}

void theme_autosave(void)
{
    if (!memcmp(&saved_theme, &g_theme, sizeof g_theme) && saved_npinned == g_npinned &&
        !memcmp(saved_pins, g_pinned, sizeof saved_pins))
        return;
    theme_mark_saved();
    static char buf[8192];
    size_t n = serialize(buf, sizeof buf);
    if (n >= sizeof buf) return;
    vfs_write("/config/saved.rk", buf, n);
    if (nvram_save(buf, n) == 0) kprintf("settings: saved %zu bytes\n", n);
}

void theme_reset_saved(void)
{
    vfs_remove("/config/saved.rk");
    nvram_clear();
}
