#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "kernel.h"
#include "plat.h"
#include "ui/ui.h"
#include "sec/sec.h"
#include "drv/sensors.h"
#include "net/net.h"
#include "drv/display.h"
#include "drv/rtc.h"
#include "gfx/wallpaper.h"
#include "mm/mm.h"
#include "fs/vfs.h"

static Canvas *back;
static Canvas wall, wall_blur;
static int W, H, DW, DH;
static Rect scr[4];
static int nscr = 1;

int screen_w(void) { return W; }
int screen_h(void) { return H; }
int desktop_w(void) { return DW; }
int desktop_h(void) { return DH; }
int shell_screens(Rect *out, int max)
{
    int n = MIN(nscr, max);
    for (int i = 0; i < n; i++) out[i] = scr[i];
    return n;
}
int shell_screen_index(int x, int y)
{
    int best = 0;
    long bd = -1;
    for (int i = 0; i < nscr; i++) {
        Rect r = scr[i];
        if (rect_contains(r, x, y)) return i;
        int dx = x < r.x ? r.x - x : x >= r.x + r.w ? x - (r.x + r.w - 1) : 0;
        int dy = y < r.y ? r.y - y : y >= r.y + r.h ? y - (r.y + r.h - 1) : 0;
        long d = (long)dx * dx + (long)dy * dy;
        if (bd < 0 || d < bd) { bd = d; best = i; }
    }
    return best;
}
Rect shell_screen_at(int x, int y) { return scr[shell_screen_index(x, y)]; }
const Canvas *shell_backdrop(void) { return &wall_blur; }
const Canvas *shell_backdrop_sharp(void) { return &wall; }

#define MAX_DAMAGE 24
static Rect damage[MAX_DAMAGE];
static int ndamage;

void ui_damage(Rect r)
{
    r = rect_intersect(r, rect(0, 0, DW, DH));
    if (rect_empty(r)) return;
    for (int i = 0; i < ndamage; i++) {
        Rect u = rect_union(damage[i], r);
        if ((long)u.w * u.h <= (long)damage[i].w * damage[i].h + (long)r.w * r.h + 4096) {
            damage[i] = u;
            return;
        }
    }
    if (ndamage == MAX_DAMAGE) {
        for (int i = 1; i < ndamage; i++) damage[0] = rect_union(damage[0], damage[i]);
        ndamage = 1;
        damage[0] = rect_union(damage[0], r);
        return;
    }
    damage[ndamage++] = r;
}

void ui_damage_all(void) { ui_damage(rect(0, 0, DW, DH)); }

static void apply_display_filters(Canvas *c)
{
    float b = g_theme.brightness / 100.0f;
    int night = g_theme.night_light;
    if (b >= 0.999f && !night) return;
    for (int y = 0; y < c->h; y++) {
        uint32_t *row = c->px + (size_t)y * c->stride;
        for (int x = 0; x < c->w; x++) {
            uint32_t p = row[x];
            float r = CR(p) * b, g = CG(p) * b, bl = CB(p) * b;
            if (night) {
                g *= 0.86f;
                bl *= 0.62f;
                r = r * 1.04f + 6;
            }
            row[x] = RGB((int)MIN(r, 255.f), (int)g, (int)bl);
        }
    }
}

static int wall_dirty;
void shell_wallpaper_changed(void) { wall_dirty = 1; ui_damage_all(); }

static int dragging_slider_any(void);
static void rebuild_wallpaper(void)
{
    wall_dirty = 0;
    wall_error[0] = 0;
    if (nscr > 1) memset(wall.px, 0, (size_t)DW * DH * 4);
    for (int i = 0; i < nscr; i++) {
        Canvas sub = { wall.px + (size_t)scr[i].y * wall.stride + scr[i].x, scr[i].w, scr[i].h, wall.stride, rect(0, 0, scr[i].w, scr[i].h) };
        wallpaper_render(&sub, &g_theme.wall, g_theme.accent);
    }
    if (wall_error[0]) notify("Couldn't use that image", wall_error);
    apply_display_filters(&wall);
    memcpy(wall_blur.px, wall.px, (size_t)DW * DH * 4);
    double t0 = time_msf();
    if (g_theme.blur > 0)
        for (int i = 0; i < nscr; i++) {
            Canvas sub = { wall_blur.px + (size_t)scr[i].y * wall_blur.stride + scr[i].x, scr[i].w, scr[i].h, wall_blur.stride, rect(0, 0, scr[i].w, scr[i].h) };
            gfx_blur(&sub, MAX(1, g_theme.blur / 3), 3);
        }
    gfx_backdrop_changed();
    kprintf("shell: backdrop blur %.0f ms\n", time_msf() - t0);
    ui_damage_all();
}

typedef struct {
    char title[64], body[160];
    double born;
} Toast;
static Toast toasts[4];
static int ntoasts;
#define TOAST_MS 4500

static Rect toast_rect(int i) { return rect(W - 380, 62 + i * 88, 360, 76); }

void notify(const char *title, const char *body)
{
    kprintf("notify: %s: %s\n", title, body);
    if (g_theme.focus_mode) return;
    if (ntoasts == 4) {
        memmove(&toasts[0], &toasts[1], sizeof(Toast) * 3);
        ntoasts--;
    }
    Toast *t = &toasts[ntoasts++];
    snprintf(t->title, sizeof t->title, "%s", title);
    snprintf(t->body, sizeof t->body, "%s", body);
    t->born = time_msf();
    ui_damage(rect(W - 420, 50, 420, 4 * 88 + 40));
}

static void draw_toasts(Canvas *c)
{
    for (int i = 0; i < ntoasts; i++) {
        Rect r = toast_rect(i);
        ui_panel(c, r, 14);
        gfx_rrect(c, rect(r.x + 14, r.y + 16, 4, r.h - 32), 2, g_theme.accent);
        gfx_text(c, &font_semi14, r.x + 30, r.y + 30, toasts[i].title, g_theme.text);
        char line[64];
        snprintf(line, sizeof line, "%.48s%s", toasts[i].body, strlen(toasts[i].body) > 48 ? "..." : "");
        gfx_text(c, &font_ui13, r.x + 30, r.y + 54, line, g_theme.subtext);
    }
}

static void expire_toasts(void)
{
    double now = time_msf();
    int changed = 0;
    while (ntoasts && now - toasts[0].born > TOAST_MS) {
        memmove(&toasts[0], &toasts[1], sizeof(Toast) * (size_t)(ntoasts - 1));
        ntoasts--;
        changed = 1;
    }
    if (changed) ui_damage(rect(W - 420, 50, 420, 5 * 88 + 40));
}

enum { POP_NONE, POP_START, POP_CC, POP_SEARCH, POP_MENU };
static int popup;
static int hover_x = -1, hover_y = -1;

typedef struct { Rect r, dmg; } HotRect;
static HotRect hots[192];
static int nhots;

static int hot_area(Rect r, Rect dmg)
{
    for (int i = 0; i < nhots; i++)
        if (!memcmp(&hots[i].r, &r, sizeof r)) { hots[i].dmg = dmg; goto done; }
    if (nhots == (int)ARRAY_LEN(hots)) nhots = 0;
    hots[nhots].r = r;
    hots[nhots++].dmg = dmg;
done:
    return rect_contains(r, hover_x, hover_y);
}
static Rect dock_damage_rect(void);
static int hover_on(Rect r) { return hot_area(r, rect_inset(r, -4)); }

static Rect start_rect(void) { return rect(g_theme.dock_position == 0 ? W / 2 - 280 : 16, H - (g_theme.dock_position == 0 ? g_theme.dock_icon + 34 : 0) - 476 - 12, 560, 476); }
static Rect cc_rect(void) { return rect(W - 392, 60, 376, 520); }
static Rect search_rect_max(void) { return rect(W / 2 - 320, 120, 640, 460); }
static Rect search_rect(void);
static Rect menu_rect;

static void close_popup(void)
{
    if (popup == POP_START) ui_damage(rect_inset(start_rect(), -40));
    if (popup == POP_CC) ui_damage(rect_inset(cc_rect(), -40));
    if (popup == POP_SEARCH) ui_damage(rect_inset(search_rect_max(), -40));
    if (popup == POP_MENU) ui_damage(rect_inset(menu_rect, -40));
    popup = POP_NONE;
}

static void open_popup(int p)
{
    close_popup();
    popup = p;
    ui_damage_all();
}

void shell_toggle_start(void) { if (popup == POP_START) close_popup(); else open_popup(POP_START); }
void shell_toggle_cc(void) { if (popup == POP_CC) close_popup(); else open_popup(POP_CC); }

#define BAR_H 44
static Rect bar_rect(void) { return g_theme.bar_style == 1 ? rect(0, 0, W, BAR_H + 6) : rect(10, 6, W - 20, BAR_H); }
static const char *bar_items[] = { "Desktop", "Apps", "Files", "Settings" };
static const char *bar_label(int i) { return bar_items[i]; }
static const char *bar_app_name(void)
{
    if (!g_theme.bar_app) return NULL;
    Window *f = wm_focused();
    if (!f) return "Desktop";
    const AppDef *a = app_find(f->app);
    if (a && strcmp(f->app, "windows") && strcmp(f->app, "linuxapp")) return a->name;
    static char t[28];
    snprintf(t, sizeof t, "%.24s", f->title);
    return t;
}
static int bar_shown(int i)
{
    const char *app = bar_app_name();
    return !app || strcmp(app, bar_label(i));
}
static Rect bar_item_rect(int i)
{
    int x = 74;
    const char *app = bar_app_name();
    if (app) x += text_width(&font_semi14, app) + 30;
    for (int k = 0; k < i; k++) if (bar_shown(k)) x += text_width(&font_semi14, bar_label(k)) + 34;
    return rect(x - 12, 12, text_width(&font_semi14, bar_label(i)) + 24, 32);
}
static Rect bar_search_rect(void) { return rect(W / 2 - 230, 12, 460, 32); }
static Rect bar_status_rect(void) { return rect(W - 330, 10, 316, 36); }
static Rect bar_clock_rect(void) { return rect(W - 140, 8, 128, 40); }

static void format_time(char *buf, size_t cap, const DateTime *t, int seconds)
{
    int h = t->hour;
    if (g_theme.clock_24h) {
        if (seconds) snprintf(buf, cap, "%02d:%02d:%02d", h, t->min, t->sec);
        else snprintf(buf, cap, "%02d:%02d", h, t->min);
    } else {
        int h12 = h % 12 ? h % 12 : 12;
        if (seconds) snprintf(buf, cap, "%d:%02d:%02d %s", h12, t->min, t->sec, h < 12 ? "AM" : "PM");
        else snprintf(buf, cap, "%d:%02d %s", h12, t->min, h < 12 ? "AM" : "PM");
    }
}

static const char *wdays[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
static const char *months[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };

static int st_net = -1, st_batt, st_pct, st_chg;
static char st_netname[24];
static uint64_t st_polled;

static void poll_status(void)
{
    uint64_t now = time_ms();
    if (st_net >= 0 && now - st_polled < 2000) return;
    st_polled = now;
    int net = plat_network(st_netname, sizeof st_netname), pct = 0, chg = 0;
    int batt = plat_battery(&pct, &chg);
    if (net != st_net || batt != st_batt || pct != st_pct || chg != st_chg) {
        st_net = net;
        st_batt = batt;
        st_pct = pct;
        st_chg = chg;
        ui_damage(rect(W - 420, 0, 420, 56));
    }
}

static int status_width(void)
{
    int w = 26;
    if (st_batt) {
        char b[8];
        snprintf(b, sizeof b, "%d%%", st_pct);
        w += 38 + text_width(&font_ui12, b);
    }
    return w;
}

static void draw_status_icons(Canvas *c, int x, int cy)
{
    Color col = g_theme.text, dim = color_alpha(g_theme.text, .35f);
    if (st_net == 2) {
        for (int i = 0; i < 3; i++) {
            float rr = 4.5f + i * 4.f;
            for (int k = 0; k < 8; k++) {
                float a0 = -2.36f + k * 0.196f, a1 = a0 + 0.196f;
                gfx_line(c, x + 9 + cosf(a0) * rr, cy + 6 + sinf(a0) * rr, x + 9 + cosf(a1) * rr, cy + 6 + sinf(a1) * rr, 1.7f, col);
            }
        }
        gfx_circle(c, x + 9, cy + 5, 1.8f, col);
    } else {
        Color k = st_net ? col : dim;
        gfx_rrect(c, rect(x + 5, cy - 7, 8, 6), 1.5f, k);
        gfx_rrect(c, rect(x - 1, cy + 4, 7, 6), 1.5f, k);
        gfx_rrect(c, rect(x + 12, cy + 4, 7, 6), 1.5f, k);
        gfx_line(c, x + 9, cy - 1, x + 9, cy + 2, 1.4f, k);
        gfx_line(c, x + 2.5f, cy + 2, x + 15.5f, cy + 2, 1.4f, k);
        gfx_line(c, x + 2.5f, cy + 2, x + 2.5f, cy + 4, 1.4f, k);
        gfx_line(c, x + 15.5f, cy + 2, x + 15.5f, cy + 4, 1.4f, k);
        if (!st_net) gfx_line(c, x - 2, cy + 11, x + 20, cy - 8, 1.6f, col);
    }
    x += 26;
    if (st_batt) {
        char b[8];
        snprintf(b, sizeof b, "%d%%", st_pct);
        gfx_text(c, &font_ui12, x, cy + 5, b, col);
        x += text_width(&font_ui12, b) + 6;
        float f = CLAMP(st_pct / 100.f, 0.f, 1.f);
        Color fill = st_pct <= 15 && !st_chg ? RGB(255, 69, 58) : st_chg ? RGB(48, 209, 88) : col;
        gfx_rrect_border(c, rect(x, cy - 5, 24, 12), 3, 1.4f, col);
        gfx_rrect(c, rect(x + 2, cy - 3, MAX(2, (int)(20 * f)), 8), 2, fill);
        gfx_rrect(c, rect(x + 25, cy - 2, 2, 6), 1, col);
    }
}

static void draw_bar(Canvas *c)
{
    Rect b = bar_rect();
    if (rect_empty(rect_intersect(c->clip, rect_inset(b, -30)))) return;
    if (g_theme.bar_style == 1 && g_theme.material == 1) {
        for (int y = b.y; y < b.y + b.h + 14; y++) {
            float t = (float)(y - b.y) / (b.h + 14);
            gfx_fill(c, rect(b.x, y, b.w, 1), RGBA(0, 0, 0, (int)(64 * (1 - t) * (1 - t))));
        }
    } else {
        ui_panel(c, b, g_theme.bar_style == 1 ? 0 : 14);
    }
    icon_draw(c, "logo", rect(26, 15, 26, 26));
    for (int i = 0; i < 4; i++) {
        if (!bar_shown(i)) continue;
        Rect r = bar_item_rect(i);
        int hot = hover_on(r);
        if (hot) gfx_rrect(c, r, 9, RGBA(255, 255, 255, 26));
        gfx_text(c, g_theme.bar_style == 1 ? &font_ui14 : &font_semi14, r.x + 12, 33, bar_label(i),
                 hot ? g_theme.text : color_alpha(g_theme.text, .85f));
    }
    const char *app = bar_app_name();
    if (app) gfx_text(c, &font_semi14, 74, 33, app, g_theme.text);
    if (g_theme.bar_search) {
        Rect s = bar_search_rect();
        gfx_rrect(c, s, 10, RGBA(0, 0, 0, 60));
        gfx_rrect_border(c, s, 10, 1, RGBA(255, 255, 255, 26));
        gfx_ring(c, s.x + 22, s.y + 15, 5.5f, 1.6f, g_theme.subtext);
        gfx_line(c, s.x + 26, s.y + 19, s.x + 30, s.y + 23, 1.8f, g_theme.subtext);
        gfx_text(c, &font_ui14, s.x + 42, s.y + 21, "Search anything...  (Ctrl + K)", g_theme.subtext);
    }

    DateTime t;
    rtc_read(&t);
    char tm[24], dt[24];
    format_time(tm, sizeof tm, &t, g_theme.show_seconds);
    snprintf(dt, sizeof dt, "%s, %s %d", wdays[t.weekday], months[CLAMP(t.month, 1, 12) - 1], t.day);
    int tw = text_width(&font_semi14, tm), dw = text_width(&font_ui12, dt);
    int right = W - 26;
    gfx_text(c, &font_semi14, right - tw, 26, tm, g_theme.text);
    gfx_text(c, &font_ui12, right - dw, 42, dt, g_theme.subtext);
    draw_status_icons(c, right - MAX(tw, dw) - 16 - status_width(), 26);
}

typedef struct { const char *label, *icon, *target; } DeskIcon;
static const DeskIcon desk_icons[] = {
    { "This PC", "thispc", "about" },
    { "Trash", "trash", "/trash" },
    { "Projects", "projects", "/home/projects" },
    { "Documents", "folder", "/home/documents" },
};
static int desk_selected = -1;

static Rect desk_icon_rect(int i)
{
    int x0 = g_theme.dock_position == 1 ? g_theme.dock_icon + 50 : 18;
    return rect(x0, 70 + i * 104, 92, 96);
}

static void draw_desktop_icons(Canvas *c)
{
    if (!g_theme.show_icons) return;
    for (size_t i = 0; i < ARRAY_LEN(desk_icons); i++) {
        Rect r = desk_icon_rect((int)i);
        if (rect_empty(rect_intersect(c->clip, r))) continue;
        int hot = hover_on(r);
        if (desk_selected == (int)i) gfx_rrect(c, r, 12, color_alpha(g_theme.accent, .35f));
        else if (hot) gfx_rrect(c, r, 12, RGBA(255, 255, 255, 22));
        icon_draw(c, desk_icons[i].icon, rect(r.x + 22, r.y + 10, 48, 48));
        int lw = text_width(&font_semi13, desk_icons[i].label);
        gfx_text(c, &font_semi13, r.x + (r.w - lw) / 2 + 1, r.y + 81, desk_icons[i].label, RGBA(0, 0, 0, 160));
        gfx_text(c, &font_semi13, r.x + (r.w - lw) / 2, r.y + 80, desk_icons[i].label, RGB(255, 255, 255));
    }
}

static void files_open_path(const char *path);
static void open_target(const char *t)
{
    if (t[0] == '/') files_open_path(t);
    else app_launch(t);
}

static int dock_items(const char **ids, int max)
{
    int n = 0;
    ids[n++] = "@start";
    for (int i = 0; i < g_npinned && n < max; i++) ids[n++] = g_pinned[i];
    for (int i = 0; i < wm_count() && n < max; i++) {
        const char *a = wm_at(i)->app;
        int dup = 0;
        for (int k = 1; k < n; k++)
            if (!strcmp(ids[k], a)) dup = 1;
        if (!dup) ids[n++] = a;
    }
    return n;
}

static void dock_pads(int *pv, int *pe, int *gap)
{
    int s = g_theme.dock_icon;
    *pv = MAX(7, s / 7);
    *gap = MAX(6, s / 6);
    *pe = g_theme.dock_style == 1 ? *pv + (s + 2 * *pv) / 5 : *pv;
}

static Rect dock_rect(int n)
{
    int s = g_theme.dock_icon, pv, pe, gap;
    dock_pads(&pv, &pe, &gap);
    int len = n * s + (n - 1) * gap + pe * 2;
    if (g_theme.dock_position == 0) return rect((W - len) / 2, H - s - pv * 2 - 10, len, s + pv * 2);
    int x = g_theme.dock_position == 1 ? 10 : W - s - pv * 2 - 10;
    return rect(x, (H - len) / 2 + 20, s + pv * 2, len);
}

static Rect dock_slot(Rect d, int i)
{
    int s = g_theme.dock_icon, pv, pe, gap;
    dock_pads(&pv, &pe, &gap);
    if (g_theme.dock_position == 0) return rect(d.x + pe + i * (s + gap), d.y + pv, s, s);
    return rect(d.x + pv, d.y + pe + i * (s + gap), s, s);
}

static void draw_start_glyph(Canvas *c, Rect r)
{
    gfx_rrect_vgrad(c, r, r.w * .28f, g_theme.accent, g_theme.accent2);
    int q = r.w / 5;
    for (int k = 0; k < 4; k++) {
        int ox = k % 2, oy = k / 2;
        gfx_rrect(c, rect(r.x + q + ox * (q + q / 2) + q / 4, r.y + q + oy * (q + q / 2) + q / 4, q + q / 4, q + q / 4), 3,
                  RGBA(255, 255, 255, 235));
    }
}

static void draw_dock(Canvas *c)
{
    const char *ids[24];
    int n = dock_items(ids, 24);
    Rect d = dock_rect(n);
    if (rect_empty(rect_intersect(c->clip, rect_inset(d, -40)))) return;
    int horiz = g_theme.dock_position == 0;
    int over = g_theme.magnify > 0 && rect_contains(rect_inset(d, -6), hover_x, hover_y);
    int sizes[24], extra = 0;
    for (int i = 0; i < n; i++) {
        Rect s = dock_slot(d, i);
        sizes[i] = s.w;
        if (over) {
            float span = (s.w + 10) * 2.6f;
            float dist = fabsf((horiz ? hover_x - (s.x + s.w / 2.f) : hover_y - (s.y + s.h / 2.f))) / span;
            float f = dist < 1 ? (cosf(dist * 3.14159f) + 1) / 2 : 0;
            sizes[i] = (int)(s.w * (1 + g_theme.magnify * f));
        }
        extra += sizes[i] - s.w;
    }
    Rect pd = horiz ? rect(d.x - extra / 2, d.y, d.w + extra, d.h) : rect(d.x, d.y - extra / 2, d.w, d.h + extra);
    ui_panel(c, pd, g_theme.dock_style == 1 ? (horiz ? d.h : d.w) / 2.f : 20);
    int cursor = 0;
    for (int i = 0; i < n; i++) {
        Rect s = dock_slot(d, i);
        int shift = cursor - extra / 2 + (sizes[i] - s.w) / 2;
        cursor += sizes[i] - s.w;
        if (horiz) s.x += shift;
        else s.y += shift;
        int hot = hot_area(s, dock_damage_rect());
        Rect ir = hot ? rect_inset(s, -3) : s;
        int grow = 0;
        if (over) {
            int ns = sizes[i];
            grow = ns - s.w;
            if (horiz) ir = rect(s.x + s.w / 2 - ns / 2, s.y + s.h - ns, ns, ns);
            else if (g_theme.dock_position == 1) ir = rect(s.x, s.y + s.h / 2 - ns / 2, ns, ns);
            else ir = rect(s.x + s.w - ns, s.y + s.h / 2 - ns / 2, ns, ns);
        }
        if (i == 0) draw_start_glyph(c, ir);
        else icon_draw(c, ids[i], ir);
        if (i > 0 && wm_find_app(ids[i])) {
            Window *w = wm_find_app(ids[i]);
            int focused = w == wm_focused();
            if (g_theme.dock_indicator == 1) {
                Color dc = focused ? g_theme.accent : g_theme.subtext;
                if (horiz) gfx_circle(c, s.x + s.w / 2.f, d.y + d.h - 5, 2.5f, dc);
                else gfx_circle(c, g_theme.dock_position == 1 ? d.x + 5 : d.x + d.w - 5, s.y + s.h / 2.f, 2.5f, dc);
            } else if (g_theme.dock_position == 0)
                gfx_rrect(c, rect(s.x + s.w / 2 - (focused ? 8 : 3), d.y + d.h - 6, focused ? 16 : 6, 4), 2, focused ? g_theme.accent : g_theme.subtext);
            else
                gfx_rrect(c, rect(g_theme.dock_position == 1 ? d.x + 3 : d.x + d.w - 7, s.y + s.h / 2 - (focused ? 8 : 3), 4, focused ? 16 : 6), 2,
                          focused ? g_theme.accent : g_theme.subtext);
        }
        if (hot) {
            const char *name = i == 0 ? "Start" : app_find(ids[i]) ? app_find(ids[i])->name : ids[i];
            int tw = text_width(&font_semi13, name) + 20;
            Rect tr = g_theme.dock_position == 0 ? rect(s.x + s.w / 2 - tw / 2, d.y - 40 - grow, tw, 30)
                                                 : rect(g_theme.dock_position == 1 ? d.x + d.w + 10 + grow : d.x - tw - 10 - grow, s.y + s.h / 2 - 15, tw, 30);
            ui_panel(c, tr, 8);
            gfx_text_center(c, &font_semi13, tr, name, g_theme.text);
        }
    }
}

static Rect dock_damage_rect(void)
{
    const char *ids[24];
    Rect d = dock_rect(dock_items(ids, 24));
    return rect_inset(d, -60 - (int)(g_theme.dock_icon * g_theme.magnify));
}

static const char *nav_items[] = { "Home", "Apps", "Files", "Settings", "Power" };
static const char *nav_icons[] = { "about", "apps", "files", "settings", "power" };
static int start_tab;

static Rect start_nav(Rect m, int i) { return rect(m.x + 16, m.y + 96 + i * 48, 150, 40); }
static Rect start_pin(Rect m, int i)
{
    int cols = 4, cw = 88, ch = 96;
    return rect(m.x + 186 + (i % cols) * cw, m.y + 112 + (i / cols) * ch, cw - 6, ch - 6);
}
static Rect start_power(Rect m) { return rect(m.x + m.w - 52, m.y + 22, 34, 34); }
static Rect start_shutdown(Rect m) { return rect(m.x + 16, m.y + m.h - 58, 168, 42); }
static Rect start_reboot(Rect m) { return rect(m.x + 196, m.y + m.h - 58, 168, 42); }
static Rect start_lock(Rect m) { return rect(m.x + 376, m.y + m.h - 58, 168, 42); }

static void power_off(void) { plat_power_off(); }
static void reboot(void) { plat_reboot(); }

static void draw_start(Canvas *c)
{
    Rect m = start_rect();
    ui_panel(c, m, 20);
    icon_draw(c, "about", rect(m.x + 20, m.y + 20, 44, 44));
    gfx_text(c, &font_semi20, m.x + 78, m.y + 40, g_theme.user, g_theme.text);
    gfx_text(c, &font_ui13, m.x + 78, m.y + 60, g_theme.tagline, g_theme.subtext);
    Rect pw = start_power(m);
    if (hover_on(pw)) gfx_rrect(c, pw, 10, RGBA(239, 68, 68, 120));
    gfx_circle(c, pw.x + 17, pw.y + 17, 7, RGBA(0, 0, 0, 0));
    gfx_ring(c, pw.x + 17, pw.y + 18, 7, 1.8f, g_theme.text);
    gfx_line(c, pw.x + 17, pw.y + 8, pw.x + 17, pw.y + 16, 1.8f, g_theme.text);

    gfx_fill(c, rect(m.x + 172, m.y + 88, 1, m.h - 160), RGBA(255, 255, 255, 22));
    for (int i = 0; i < 5; i++) {
        Rect r = start_nav(m, i);
        int sel = start_tab == i, hot = hover_on(r);
        if (sel) gfx_rrect_hgrad(c, r, 10, color_alpha(g_theme.accent, .55f), color_alpha(g_theme.accent2, .25f));
        else if (hot) gfx_rrect(c, r, 10, RGBA(255, 255, 255, 20));
        icon_draw(c, nav_icons[i], rect(r.x + 10, r.y + 9, 22, 22));
        gfx_text(c, &font_semi14, r.x + 42, r.y + 26, nav_items[i], g_theme.text);
    }

    if (start_tab == 4) {
        gfx_text(c, &font_semi16, m.x + 190, m.y + 110, "Power", g_theme.text);
        gfx_text(c, &font_ui13, m.x + 190, m.y + 136, "Time since this boot", g_theme.subtext);
        char up[64];
        uint64_t s = time_ms() / 1000;
        snprintf(up, sizeof up, "Up %llu h %02llu m %02llu s", s / 3600, s / 60 % 60, s % 60);
        gfx_text(c, &font_light48, m.x + 190, m.y + 210, up + 3, g_theme.text);
    } else {
        int listing_all = start_tab == 1;
        gfx_text(c, &font_semi16, m.x + 190, m.y + 90, listing_all ? "All Apps" : "Pinned Apps", g_theme.text);
        int n = listing_all ? app_count() : g_npinned;
        for (int i = 0; i < n && i < 12; i++) {
            const AppDef *a = listing_all ? app_at(i) : app_find(g_pinned[i]);
            if (!a) continue;
            Rect r = start_pin(m, i);
            if (hover_on(r)) gfx_rrect(c, r, 12, RGBA(255, 255, 255, 22));
            icon_draw(c, a->id, rect(r.x + (r.w - 46) / 2, r.y + 10, 46, 46));
            int lw = text_width(&font_ui13, a->name);
            gfx_text(c, &font_ui13, r.x + (r.w - lw) / 2, r.y + 76, a->name, g_theme.text);
        }
    }
    Rect sd = start_shutdown(m), rb = start_reboot(m);
    ui_button(c, sd, "Shutdown", 1, hover_on(sd));
    ui_button(c, rb, "Restart", 0, hover_on(rb));
    Rect lk = start_lock(m);
    ui_button(c, lk, "Lock", 0, hover_on(lk));
}

static int start_click(int x, int y)
{
    Rect m = start_rect();
    if (!rect_contains(m, x, y)) return 0;
    if (rect_contains(start_power(m), x, y) || rect_contains(start_shutdown(m), x, y)) { power_off(); return 1; }
    if (rect_contains(start_reboot(m), x, y)) { reboot(); return 1; }
    if (rect_contains(start_lock(m), x, y)) { close_popup(); lock_engage(); return 1; }
    for (int i = 0; i < 5; i++)
        if (rect_contains(start_nav(m, i), x, y)) {
            if (i == 2) { close_popup(); app_launch("files"); return 1; }
            if (i == 3) { close_popup(); app_launch("settings"); return 1; }
            start_tab = i;
            ui_damage(m);
            return 1;
        }
    int listing_all = start_tab == 1;
    int n = listing_all ? app_count() : g_npinned;
    if (start_tab != 4)
        for (int i = 0; i < n && i < 12; i++)
            if (rect_contains(start_pin(m, i), x, y)) {
                const AppDef *a = listing_all ? app_at(i) : app_find(g_pinned[i]);
                close_popup();
                if (a) app_launch(a->id);
                return 1;
            }
    return 1;
}

typedef struct { const char *label; int *flag; } CCTile;
static CCTile cc_tiles[4];
static int dragging_slider = -1;
static int dragging_slider_any(void) { return dragging_slider >= 0; }

static void cc_setup(void)
{
    cc_tiles[0] = (CCTile){ "Night light", &g_theme.night_light };
    cc_tiles[1] = (CCTile){ "Focus", &g_theme.focus_mode };
    cc_tiles[2] = (CCTile){ "Animations", &g_theme.animations };
    cc_tiles[3] = (CCTile){ "Widgets", &g_theme.show_perf };
}

static Rect cc_tile(Rect m, int i) { return rect(m.x + 18 + (i % 2) * 172, m.y + 18 + (i / 2) * 70, 164, 62); }
static Rect cc_slider(Rect m, int i) { return rect(m.x + 56, m.y + 186 + i * 52, m.w - 80, 24); }

static void draw_cc(Canvas *c)
{
    Rect m = cc_rect();
    ui_panel(c, m, 20);
    for (int i = 0; i < 4; i++) {
        Rect r = cc_tile(m, i);
        int on = *cc_tiles[i].flag;
        if (on) gfx_rrect_hgrad(c, r, 14, g_theme.accent, g_theme.accent2);
        else gfx_rrect(c, r, 14, RGBA(255, 255, 255, hover_on(r) ? 34 : 20));
        gfx_text(c, &font_semi14, r.x + 16, r.y + 28, cc_tiles[i].label, g_theme.text);
        gfx_text(c, &font_ui12, r.x + 16, r.y + 46, on ? "On" : "Off", on ? RGBA(255, 255, 255, 220) : g_theme.subtext);
    }
    const char *names[] = { "Brightness", "Glass" };
    float vals[] = { (g_theme.brightness - 20) / 80.f, 1.f - g_theme.panel_alpha };
    for (int i = 0; i < 2; i++) {
        Rect s = cc_slider(m, i);
        gfx_text(c, &font_ui12, m.x + 20, s.y - 4, names[i], g_theme.subtext);
        ui_slider(c, rect(s.x, s.y + 6, s.w, 16), vals[i]);
    }
    Rect card = rect(m.x + 18, m.y + 300, m.w - 36, 92);
    gfx_rrect(c, card, 14, RGBA(255, 255, 255, 18));
    if (script_widget_count() > 0) {
        icon_draw(c, "script", rect(card.x + 14, card.y + 18, 54, 54));
        gfx_text(c, &font_semi14, card.x + 82, card.y + 36, script_widget_title(0), g_theme.text);
        gfx_text(c, &font_ui13, card.x + 82, card.y + 60, script_widget_text(0), g_theme.subtext);
    } else {
        char net[32];
        int kind = plat_network(net, sizeof net);
        icon_draw(c, "web", rect(card.x + 14, card.y + 18, 54, 54));
        gfx_text(c, &font_semi14, card.x + 82, card.y + 36, kind ? net : "Network", g_theme.text);
        gfx_text(c, &font_ui13, card.x + 82, card.y + 60, kind ? "Connected" : "Not connected", g_theme.subtext);
    }
    Rect upd = rect(m.x + 18, m.y + 404, m.w - 36, 96);
    gfx_rrect(c, upd, 14, RGBA(255, 255, 255, 18));
    icon_draw(c, "about", rect(upd.x + 14, upd.y + 21, 54, 54));
    char up[48];
    uint64_t s = time_ms() / 1000;
    snprintf(up, sizeof up, "Up %llu h %02llu m", (unsigned long long)(s / 3600), (unsigned long long)(s / 60 % 60));
    gfx_text(c, &font_semi14, upd.x + 82, upd.y + 42, "Kingolo " KINGOLO_VERSION, g_theme.text);
    gfx_text(c, &font_ui13, upd.x + 82, upd.y + 64, up, g_theme.subtext);
    Rect rl = rect(upd.x + upd.w - 104, upd.y + 31, 90, 34);
    ui_button(c, rl, "Settings", 0, hover_on(rl));
}

static void cc_slide(int i, int x)
{
    Rect s = cc_slider(cc_rect(), i);
    float t = CLAMP((float)(x - s.x) / s.w, 0.f, 1.f);
    if (i == 0) {
        int nb = 20 + (int)(t * 80);
        if (nb != g_theme.brightness) {
            g_theme.brightness = nb;
            shell_wallpaper_changed();
        }
    } else {
        g_theme.panel_alpha = 1.f - t;
        ui_damage_all();
    }
}

static int cc_click(int x, int y)
{
    Rect m = cc_rect();
    if (!rect_contains(m, x, y)) return 0;
    for (int i = 0; i < 4; i++)
        if (rect_contains(cc_tile(m, i), x, y)) {
            *cc_tiles[i].flag = !*cc_tiles[i].flag;
            if (i == 0) shell_wallpaper_changed();
            ui_damage_all();
            return 1;
        }
    for (int i = 0; i < 2; i++)
        if (rect_contains(rect_inset(cc_slider(m, i), -8), x, y)) {
            dragging_slider = i;
            cc_slide(i, x);
            return 1;
        }
    Rect upd = rect(m.x + 18, m.y + 404, m.w - 36, 96);
    if (rect_contains(rect(upd.x + upd.w - 104, upd.y + 31, 90, 34), x, y)) {
        close_popup();
        app_launch("settings");
    }
    return 1;
}

static char query[64];
static int qlen, search_sel;
typedef struct { char label[96], sub[64], target[96]; const char *icon; } Hit;
static Hit hits[8];
static int nhits;
static char eval_out[160];

static int ieq_prefix(const char *hay, const char *needle)
{
    for (const char *h = hay; *h; h++) {
        int k = 0;
        while (needle[k] && h[k] && tolower((unsigned char)h[k]) == tolower((unsigned char)needle[k])) k++;
        if (!needle[k]) return 1;
    }
    return 0;
}

static void search_files(const char *dir, int depth)
{
    VNode *items[64];
    int n = vfs_list(dir, items, 64);
    for (int i = 0; i < n && nhits < 8; i++) {
        char path[256];
        snprintf(path, sizeof path, "%s%s%s", dir, strcmp(dir, "/") ? "/" : "", vfs_name(items[i]));
        if (ieq_prefix(vfs_name(items[i]), query)) {
            Hit *h = &hits[nhits++];
            snprintf(h->label, sizeof h->label, "%s", vfs_name(items[i]));
            snprintf(h->sub, sizeof h->sub, "%s", path);
            snprintf(h->target, sizeof h->target, "%s", path);
            h->icon = vfs_is_dir(items[i]) ? "folder" : strstr(path, ".rk") ? "script" : "file";
        }
        if (vfs_is_dir(items[i]) && depth < 4) search_files(path, depth + 1);
    }
}

static void search_update(void)
{
    nhits = 0;
    eval_out[0] = 0;
    search_sel = 0;
    if (qlen && query[0] == '=') {
        char src[96];
        snprintf(src, sizeof src, "print(%s);", query + 1);
        if (script_eval(src, eval_out, sizeof eval_out) != 0) snprintf(eval_out, sizeof eval_out, "...");
        size_t l = strlen(eval_out);
        while (l && eval_out[l - 1] == '\n') eval_out[--l] = 0;
    }
    for (int i = 0; i < app_count() && nhits < 8; i++) {
        const AppDef *a = app_at(i);
        if (!qlen || ieq_prefix(a->name, query) || ieq_prefix(a->desc, query)) {
            Hit *h = &hits[nhits++];
            snprintf(h->label, sizeof h->label, "%s", a->name);
            snprintf(h->sub, sizeof h->sub, "%s", a->desc);
            snprintf(h->target, sizeof h->target, "%s", a->id);
            h->icon = a->id;
        }
    }
    if (qlen && query[0] != '=') search_files("/", 0);
    ui_damage(rect_inset(search_rect_max(), -40));
}

void shell_open_search(void)
{
    open_popup(POP_SEARCH);
    qlen = 0;
    query[0] = 0;
    search_update();
}

static Rect search_rect(void)
{
    Rect m = search_rect_max();
    int h = 86 + (eval_out[0] ? 66 : 0) + MIN(nhits, 7) * 48;
    m.h = MIN(m.h, MAX(86, h + (nhits || eval_out[0] ? 8 : 0)));
    return m;
}

static void draw_search(Canvas *c)
{
    Rect m = search_rect();
    ui_panel(c, m, 20);
    Rect f = rect(m.x + 18, m.y + 18, m.w - 36, 50);
    ui_textfield(c, f, query, 1, "Apps, files, or =2+2 to evaluate Rook");
    int y = m.y + 86;
    if (eval_out[0]) {
        gfx_rrect(c, rect(m.x + 18, y, m.w - 36, 56), 12, color_alpha(g_theme.accent, .25f));
        gfx_text(c, &font_ui12, m.x + 34, y + 20, "Rook", g_theme.subtext);
        gfx_text(c, &font_semi20, m.x + 34, y + 44, eval_out, g_theme.text);
        y += 66;
    }
    for (int i = 0; i < nhits && y < m.y + m.h - 50; i++, y += 48) {
        Rect r = rect(m.x + 18, y, m.w - 36, 44);
        if (i == search_sel) gfx_rrect(c, r, 10, RGBA(255, 255, 255, 30));
        icon_draw(c, hits[i].icon, rect(r.x + 10, r.y + 7, 30, 30));
        gfx_text(c, &font_semi14, r.x + 52, r.y + 20, hits[i].label, g_theme.text);
        gfx_text(c, &font_ui12, r.x + 52, r.y + 37, hits[i].sub, g_theme.subtext);
    }
}

static void search_activate(int i)
{
    if (i < 0 || i >= nhits) return;
    char t[96];
    snprintf(t, sizeof t, "%s", hits[i].target);
    close_popup();
    open_target(t);
}

static int search_hit_index(int x, int y)
{
    Rect m = search_rect();
    int top = m.y + 86 + (eval_out[0] ? 66 : 0);
    if (x < m.x + 18 || x > m.x + m.w - 18 || y < top) return -1;
    int i = (y - top) / 48;
    return i < nhits ? i : -1;
}

static const char *menu_items[] = { "Open Terminal", "New note", "New wallpaper", "Settings", "Edit desktop script", "Reload desktop script" };
#define MENU_N 6

static void draw_menu(Canvas *c)
{
    ui_panel(c, menu_rect, 12);
    for (int i = 0; i < MENU_N; i++) {
        Rect r = rect(menu_rect.x + 6, menu_rect.y + 6 + i * 36, menu_rect.w - 12, 34);
        if (hover_on(r)) gfx_rrect(c, r, 8, color_alpha(g_theme.accent, .45f));
        gfx_text(c, &font_ui14, r.x + 14, r.y + 22, menu_items[i], g_theme.text);
    }
}

void notes_open_file(const char *path);
static void menu_click(int x, int y)
{
    int i = (y - menu_rect.y - 6) / 36;
    close_popup();
    if (!rect_contains(menu_rect, x, y) || i < 0 || i >= MENU_N) return;
    switch (i) {
    case 0: app_launch("terminal"); break;
    case 1: app_launch("notes"); break;
    case 2:
        g_theme.wall.seed = (unsigned)(time_ms() * 2654435761u);
        if (!strcmp(g_theme.wall.style, "image")) strcpy(g_theme.wall.style, "peak");
        shell_wallpaper_changed();
        break;
    case 3: app_launch("settings"); break;
    case 4: notes_open_file("/config/shell.rk"); break;
    case 5: script_reload(); break;
    }
}

#define HIST 48
static float hist_cpu[HIST], hist_mem[HIST], hist_fs[HIST], hist_temp[HIST];
static double next_sample;

static Rect perf_rect(void)
{
    int right = g_theme.dock_position == 2 ? W - g_theme.dock_icon - 56 : W - 16;
    int bottom = g_theme.dock_position == 0 ? H - g_theme.dock_icon - 50 : H - 16;
    return rect(right - 300, bottom - 168, 300, 168);
}

static Rect widget_rect(int i)
{
    Rect p = perf_rect();
    return rect(p.x, p.y - (i + 1) * 84, p.w, 74);
}

static void sparkline(Canvas *c, Rect r, const float *h, Color col)
{
    for (int i = 1; i < HIST; i++) {
        float x0 = r.x + (i - 1) * (float)r.w / (HIST - 1), x1 = r.x + i * (float)r.w / (HIST - 1);
        float y0 = r.y + r.h - h[i - 1] * r.h, y1 = r.y + r.h - h[i] * r.h;
        gfx_line(c, x0, y0, x1, y1, 1.6f, col);
    }
}

static void draw_perf(Canvas *c)
{
    if (!g_theme.show_perf) return;
    Rect p = perf_rect();
    for (int i = 0; i < script_widget_count(); i++) {
        Rect r = widget_rect(i);
        if (rect_empty(rect_intersect(c->clip, rect_inset(r, -30)))) continue;
        ui_panel(c, r, 16);
        gfx_text(c, &font_ui12, r.x + 18, r.y + 26, script_widget_title(i), g_theme.subtext);
        gfx_text(c, &font_semi16, r.x + 18, r.y + 54, script_widget_text(i), g_theme.text);
    }
    if (rect_empty(rect_intersect(c->clip, rect_inset(p, -30)))) return;
    ui_panel(c, p, 16);
    gfx_text(c, &font_semi14, p.x + 18, p.y + 28, "Performance", g_theme.text);
    HeapStats hs = heap_stats();
    char v[3][32];
    snprintf(v[0], 32, "%d%%", (int)(hist_cpu[HIST - 1] * 100 + .5f));
    snprintf(v[1], 32, "%zu MB", (hs.used + (1 << 19)) >> 20);
    float temp = sensors_cpu_temp();
    if (temp >= 0) snprintf(v[2], 32, "%d C", (int)(temp + .5f));
    else snprintf(v[2], 32, "%zu KB", vfs_total_bytes() / 1024);
    const char *lab[] = { "CPU", "Memory", temp >= 0 ? "Temp" : "Files" };
    const float *hh[] = { hist_cpu, hist_mem, temp >= 0 ? hist_temp : hist_fs };
    Color cols[] = { g_theme.accent, RGB(56, 189, 248), RGB(52, 211, 153) };
    for (int i = 0; i < 3; i++) {
        int y = p.y + 48 + i * 38;
        gfx_text(c, &font_ui13, p.x + 18, y + 18, lab[i], g_theme.subtext);
        gfx_text(c, &font_semi13, p.x + 82, y + 18, v[i], g_theme.text);
        sparkline(c, rect(p.x + 140, y + 2, p.w - 160, 22), hh[i], cols[i]);
    }
}

static void sample_stats(void)
{
    double now = time_msf();
    if (now < next_sample) return;
    next_sample = now + 1000;
    memmove(hist_cpu, hist_cpu + 1, sizeof(float) * (HIST - 1));
    memmove(hist_mem, hist_mem + 1, sizeof(float) * (HIST - 1));
    memmove(hist_fs, hist_fs + 1, sizeof(float) * (HIST - 1));
    HeapStats hs = heap_stats();
    hist_cpu[HIST - 1] = (float)CLAMP(cpu_load(), 0.0, 1.0);
    hist_mem[HIST - 1] = hs.reserved ? (float)hs.used / hs.reserved : 0;
    hist_fs[HIST - 1] = (float)MIN(1.0, vfs_total_bytes() / (256.0 * 1024));
    memmove(hist_temp, hist_temp + 1, sizeof(float) * (HIST - 1));
    float t = sensors_cpu_temp();
    hist_temp[HIST - 1] = t >= 0 ? CLAMP((t - 25) / 75, 0.f, 1.f) : 0;
    if (g_theme.show_perf) ui_damage(rect_inset(perf_rect(), -4));
    ui_damage(bar_status_rect());
}

static const char *cursor_shape[] = {
    "X", "XX", "X.X", "X..X", "X...X", "X....X", "X.....X", "X......X", "X.......X", "X........X",
    "X.........X", "X......XXXXX", "X...X..X", "X..XX..X", "X.X  X..X", "XX   X..X", "X     X..X", "      X..X", "       XX",
};
#define CUR_W 13
#define CUR_H 20

static void draw_cursor(Canvas *c, int mx, int my)
{
    for (size_t y = 0; y < ARRAY_LEN(cursor_shape); y++)
        for (int x = 0; cursor_shape[y][x]; x++) {
            char ch = cursor_shape[y][x];
            int px = mx + x, py = my + (int)y;
            if (ch == ' ' || px < c->clip.x || py < c->clip.y || px >= c->clip.x + c->clip.w || py >= c->clip.y + c->clip.h) continue;
            c->px[(size_t)py * c->stride + px] = ch == 'X' ? RGB(20, 16, 30) : RGB(255, 255, 255);
        }
}

static int cur_x, cur_y;

static int sw_active;
static void draw_switcher(Canvas *c);
static double stage_ms[5];
extern double wm_stage_ms[3];

static void compose(Rect r)
{
    back->clip = r;
    if (lock_active()) {
        lock_draw(back);
        draw_cursor(back, cur_x, cur_y);
        canvas_reset_clip(back);
        return;
    }
    double t0 = time_msf();
    for (int y = r.y; y < r.y + r.h; y++)
        memcpy(back->px + (size_t)y * back->stride + r.x, wall.px + (size_t)y * wall.stride + r.x, (size_t)r.w * 4);
    double t1 = time_msf();
    draw_desktop_icons(back);
    draw_perf(back);
    double t2 = time_msf();
    wm_draw(back);
    double t3 = time_msf();
    draw_dock(back);
    double t4 = time_msf();
    draw_bar(back);
    double t5 = time_msf();
    stage_ms[0] += t1 - t0; stage_ms[1] += t2 - t1; stage_ms[2] += t3 - t2; stage_ms[3] += t4 - t3; stage_ms[4] += t5 - t4;
    if (popup == POP_START) draw_start(back);
    if (popup == POP_CC) draw_cc(back);
    if (popup == POP_SEARCH) {
        gfx_fill(back, rect(0, 0, DW, DH), RGBA(0, 0, 0, 90));
        draw_search(back);
    }
    if (popup == POP_MENU) draw_menu(back);
    if (sw_active) draw_switcher(back);
    draw_toasts(back);
    draw_cursor(back, cur_x, cur_y);
    canvas_reset_clip(back);
}

static void set_hover(int x, int y);
static double t_compose, t_present;
static long px_composed;

static void render(void)
{
    if (wall_dirty) rebuild_wallpaper();
    if (!ndamage) return;
    double a = time_msf();
    for (int i = 0; i < ndamage; i++) { compose(damage[i]); px_composed += (long)damage[i].w * damage[i].h; }
    double b = time_msf();
    display_present_many(damage, ndamage);
    t_compose += b - a;
    t_present += time_msf() - b;
    ndamage = 0;
}

typedef struct { double sum, max, comp, pres; long px; int n; } BenchStat;

static void bench_step(BenchStat *s)
{
    t_compose = t_present = 0;
    px_composed = 0;
    double a = time_msf();
    render();
    double d = time_msf() - a;
    s->sum += d;
    s->comp += t_compose;
    s->pres += t_present;
    s->px += px_composed;
    if (d > s->max) s->max = d;
    s->n++;
}

static int bench_line(char *o, int n, const char *name, const BenchStat *s)
{
    double avg = s->n ? s->sum / s->n : 0;
    int k = snprintf(o, (size_t)n, "%-8s avg %6.2f ms  max %6.2f ms  compose %6.2f  present %5.2f  %5ld kpx/frame  ~%d fps\n",
                     name, avg, s->max, s->n ? s->comp / s->n : 0, s->n ? s->pres / s->n : 0,
                     s->n ? s->px / s->n / 1000 : 0, avg > 0 ? (int)(1000.0 / avg) : 0);
    kprintf("bench: %s", o);
    return k;
}

int shell_bench(char *o, int n)
{
    int k = 0;
    render();
    BenchStat full = { 0 }, drag = { 0 }, cur = { 0 }, dock = { 0 };
    memset(stage_ms, 0, sizeof stage_ms);
    memset(wm_stage_ms, 0, sizeof wm_stage_ms);
    for (int i = 0; i < 12; i++) { ui_damage_all(); bench_step(&full); }
    double st[5];
    for (int i = 0; i < 5; i++) st[i] = stage_ms[i] / 12;
    double ws[3] = { wm_stage_ms[0] / 12, wm_stage_ms[1] / 12, wm_stage_ms[2] / 12 };
    memset(stage_ms, 0, sizeof stage_ms);
    Window *w = wm_focused();
    if (w && !w->maximized) {
        Rect start = w->r;
        for (int i = 0; i < 48; i++) {
            wm_damage_window(w);
            w->r.x += i < 24 ? 7 : -7;
            w->r.y += i < 24 ? 3 : -3;
            wm_damage_window(w);
            bench_step(&drag);
        }
        w->r = start;
        ui_damage_all();
        render();
    }
    int ox = cur_x, oy = cur_y;
    for (int i = 0; i < 60; i++) {
        ui_damage(rect(cur_x, cur_y, CUR_W, CUR_H));
        cur_x = W / 4 + i * 9;
        cur_y = H / 3 + (i % 7) * 5;
        ui_damage(rect(cur_x, cur_y, CUR_W, CUR_H));
        bench_step(&cur);
    }
    for (int i = 0; i < 60; i++) {
        int x = W / 2 - 300 + i * 10, y = H - 30;
        ui_damage(rect(cur_x, cur_y, CUR_W, CUR_H));
        cur_x = x;
        cur_y = y;
        ui_damage(rect(cur_x, cur_y, CUR_W, CUR_H));
        set_hover(x, y);
        bench_step(&dock);
    }
    set_hover(ox, oy);
    ui_damage(rect(cur_x, cur_y, CUR_W, CUR_H));
    cur_x = ox;
    cur_y = oy;
    ui_damage(rect(cur_x, cur_y, CUR_W, CUR_H));
    render();
    k += snprintf(o + k, (size_t)(n - k), "screen %dx%d, desktop %dx%d over %d screen%s\n", W, H, DW, DH, nscr, nscr == 1 ? "" : "s");
    k += bench_line(o + k, n - k, "full", &full);
    {
        int m = snprintf(o + k, (size_t)(n - k), "stages   wall %.2f  icons %.2f  windows %.2f (shadow %.2f glass %.2f apps %.2f)  dock %.2f  bar %.2f\n", st[0], st[1], st[2], ws[0], ws[1], ws[2], st[3], st[4]);
        kprintf("bench: %s", o + k);
        k += m;
    }
    if (drag.n) {
        k += bench_line(o + k, n - k, "drag", &drag);
        int m = snprintf(o + k, (size_t)(n - k), "dstages  wall %.2f  icons %.2f  windows %.2f  dock %.2f  bar %.2f\n",
                         stage_ms[0] / drag.n, stage_ms[1] / drag.n, stage_ms[2] / drag.n, stage_ms[3] / drag.n, stage_ms[4] / drag.n);
        kprintf("bench: %s", o + k);
        k += m;
    }
    k += bench_line(o + k, n - k, "cursor", &cur);
    k += bench_line(o + k, n - k, "dock", &dock);
    return k;
}

static void set_hover(int x, int y)
{
    int ox = hover_x, oy = hover_y;
    hover_x = x;
    hover_y = y;
    for (int i = 0; i < nhots; i++)
        if (rect_contains(hots[i].r, x, y) != rect_contains(hots[i].r, ox, oy)) ui_damage(hots[i].dmg);
    if (g_theme.magnify > 0) {
        Rect dd = dock_damage_rect();
        if (rect_contains(dd, x, y) || rect_contains(dd, ox, oy)) ui_damage(dd);
    }
}

static int dock_click(int x, int y)
{
    const char *ids[24];
    int n = dock_items(ids, 24);
    Rect d = dock_rect(n);
    if (!rect_contains(d, x, y)) return 0;
    for (int i = 0; i < n; i++)
        if (rect_contains(dock_slot(d, i), x, y)) {
            if (i == 0) { shell_toggle_start(); return 1; }
            close_popup();
            Window *w = wm_find_app(ids[i]);
            if (w && w == wm_focused()) wm_toggle_minimize(w);
            else if (w) wm_focus(w);
            else app_launch(ids[i]);
            ui_damage(dock_damage_rect());
            return 1;
        }
    return 1;
}

static int bar_click(int x, int y)
{
    if (!rect_contains(bar_rect(), x, y)) return 0;
    if (x < 66) { shell_toggle_start(); return 1; }
    for (int i = 0; i < 4; i++)
        if (bar_shown(i) && rect_contains(bar_item_rect(i), x, y)) {
            close_popup();
            if (i == 0) {
                for (int k = 0; k < wm_count(); k++)
                    if (!wm_at(k)->minimized) wm_toggle_minimize(wm_at(k));
            } else if (i == 1) { start_tab = 1; open_popup(POP_START); }
            else if (i == 2) app_launch("files");
            else app_launch("settings");
            return 1;
        }
    if (g_theme.bar_search && rect_contains(bar_search_rect(), x, y)) { shell_open_search(); return 1; }
    if (x > W - 340) { shell_toggle_cc(); return 1; }
    return 1;
}

static int desk_click(int x, int y)
{
    if (!g_theme.show_icons) return 0;
    for (size_t i = 0; i < ARRAY_LEN(desk_icons); i++)
        if (rect_contains(desk_icon_rect((int)i), x, y)) {
            static uint64_t last;
            static int last_i = -1;
            uint64_t now = time_ms();
            if (last_i == (int)i && now - last < 400) {
                open_target(desk_icons[i].target);
                last_i = -1;
            } else {
                last = now;
                last_i = (int)i;
            }
            if (desk_selected >= 0) ui_damage(desk_icon_rect(desk_selected));
            desk_selected = (int)i;
            ui_damage(desk_icon_rect((int)i));
            return 1;
        }
    if (desk_selected >= 0) {
        ui_damage(desk_icon_rect(desk_selected));
        desk_selected = -1;
    }
    return 0;
}

static int sw_active, sw_sel;
static Window *sw_list[32];
static int sw_n;

static Rect switcher_rect(void)
{
    int n = MAX(sw_n, 1), tile = 132, gap = 12;
    int w = MIN(n * (tile + gap) + gap + 24, W - 80);
    return rect((W - w) / 2, H / 2 - 110, w, 210);
}

static void draw_switcher(Canvas *c)
{
    Rect r = switcher_rect();
    if (rect_empty(rect_intersect(c->clip, r))) return;
    gfx_shadow(c, r, 22, 30, RGBA(0, 0, 0, 140));
    ui_glass(c, r, 22, color_alpha(g_theme.panel | 0xFF000000u, CLAMP(g_theme.panel_alpha + 0.2f, 0.f, 0.97f)));
    gfx_rrect_border(c, r, 22, 1, RGBA(255, 255, 255, 34));
    int tile = 132, gap = 12, x = r.x + 12 + gap;
    for (int i = 0; i < sw_n && x + tile <= r.x + r.w - 12; i++, x += tile + gap) {
        Rect t = rect(x, r.y + 22, tile, 166);
        if (i == sw_sel) {
            gfx_rrect(c, t, 16, color_alpha(g_theme.accent, .28f));
            gfx_rrect_border(c, t, 16, 2, color_alpha(g_theme.accent, .9f));
        }
        icon_draw(c, sw_list[i]->app, rect(t.x + (tile - 72) / 2, t.y + 22, 72, 72));
        char title[24];
        snprintf(title, sizeof title, "%.20s%s", sw_list[i]->title, strlen(sw_list[i]->title) > 20 ? "..." : "");
        gfx_text_center(c, &font_ui13, rect(t.x, t.y + 112, tile, 40), title, i == sw_sel ? g_theme.text : g_theme.subtext);
        if (sw_list[i]->minimized) gfx_text_center(c, &font_ui12, rect(t.x, t.y + 136, tile, 30), "minimised", g_theme.subtext);
    }
}

static void switcher_step(int dir)
{
    if (!sw_active) {
        sw_n = 0;
        for (int i = wm_count() - 1; i >= 0 && sw_n < (int)ARRAY_LEN(sw_list); i--) sw_list[sw_n++] = wm_at(i);
        if (sw_n == 0) return;
        sw_active = 1;
        sw_sel = 0;
    }
    ui_damage(switcher_rect());
    sw_sel = ((sw_sel + dir) % sw_n + sw_n) % sw_n;
    ui_damage(switcher_rect());
}

static void switcher_finish(void)
{
    if (!sw_active) return;
    sw_active = 0;
    ui_damage(switcher_rect());
    if (sw_sel >= 0 && sw_sel < sw_n) {
        Window *w = sw_list[sw_sel];
        for (int i = 0; i < wm_count(); i++)
            if (wm_at(i) == w) { wm_focus(w); break; }
    }
}

static void pinned_hotkey(int n)
{
    if (n >= g_npinned) return;
    Window *w = wm_find_app(g_pinned[n]);
    if (!w) { app_launch(g_pinned[n]); return; }
    if (w == wm_focused() && !w->minimized) wm_toggle_minimize(w);
    else wm_focus(w);
}

static int super_tap;

static int windows_hotkey(const Event *e)
{
    int super = e->mods & MOD_SUPER, k = e->key >= 'A' && e->key <= 'Z' ? e->key + 32 : e->key;
    Window *f = wm_focused();
    if ((e->mods & MOD_ALT) && k == KEY_TAB) { close_popup(); switcher_step(e->mods & MOD_SHIFT ? -1 : 1); return 1; }
    if (sw_active && k == KEY_ESC) { sw_active = 0; ui_damage(switcher_rect()); return 1; }
    if ((e->mods & MOD_ALT) && k == KEY_F4) { if (f) wm_close(f); else open_popup(POP_START); return 1; }
    if ((e->mods & (MOD_CTRL | MOD_SHIFT)) == (MOD_CTRL | MOD_SHIFT) && k == KEY_ESC) { app_launch("monitor"); return 1; }
    if (!super) return 0;
    if ((e->mods & MOD_CTRL) && (k == KEY_LEFT || k == KEY_RIGHT || (k >= '1' && k <= '4'))) {
        int d = k == KEY_LEFT ? wm_desk() - 1 : k == KEY_RIGHT ? wm_desk() + 1 : k - '1';
        if (d < 0 || d >= WM_DESKS) return 1;
        close_popup();
        if (e->mods & MOD_SHIFT) {
            if (f) { wm_move_to_desk(f, d); wm_set_desk(d); wm_focus(f); }
        } else wm_set_desk(d);
        char t[32];
        snprintf(t, sizeof t, "Desktop %d", d + 1);
        notify(t, wm_desk_windows(d) ? "Switched" : "Empty desktop");
        return 1;
    }
    switch (k) {
    case 'l': close_popup(); lock_engage(); return 1;
    case 'd': close_popup(); wm_show_desktop(); return 1;
    case 'm': close_popup(); for (int i = 0; i < wm_count(); i++) if (!wm_at(i)->minimized) wm_toggle_minimize(wm_at(i)); return 1;
    case 'e': close_popup(); app_launch("files"); return 1;
    case 'i': close_popup(); app_launch("settings"); return 1;
    case 't': close_popup(); app_launch("terminal"); return 1;
    case 'a': case 'n': shell_toggle_cc(); return 1;
    case 's': case 'r': case 'k': case ' ': shell_open_search(); return 1;
    case 'x': open_popup(POP_START); start_tab = 4; ui_damage(start_rect()); return 1;
    case KEY_UP: if (f) { if (f->snapped) wm_snap(f, 0); if (!f->maximized) wm_toggle_maximize(f); } return 1;
    case KEY_DOWN: if (f) { if (f->maximized || f->snapped) wm_snap(f, 0); else wm_toggle_minimize(f); } return 1;
    case KEY_LEFT: if (f) wm_snap(f, f->snapped == 1 ? 0 : -1); return 1;
    case KEY_RIGHT: if (f) wm_snap(f, f->snapped == -1 ? 0 : 1); return 1;
    case KEY_TAB: switcher_step(1); return 1;
    }
    if (k >= '1' && k <= '9') { close_popup(); pinned_hotkey(k - '1'); return 1; }
    return 0;
}

static uint64_t last_input;

static void handle_key(const Event *e)
{
    last_input = time_ms();
    if (lock_active()) { lock_key(e); return; }
    Window *kf = wm_focused();
    int raw = kf && kf->raw_keys && popup == POP_NONE;
    if (!e->down) {
        if (e->key == KEY_SUPER && super_tap) { super_tap = 0; shell_toggle_start(); return; }
        if (raw) wm_event(e);
        return;
    }
    if (e->key == KEY_SUPER) { super_tap = 1; return; }
    super_tap = 0;
    if (windows_hotkey(e)) return;
    if ((e->mods & (raw ? MOD_SUPER : MOD_CTRL)) && (e->key == 'k' || e->key == 'K')) { shell_open_search(); return; }
    if ((e->mods & (raw ? MOD_SUPER : MOD_CTRL | MOD_ALT | MOD_SUPER)) && script_key(e->mods, e->key)) return;
    if (!raw && e->key >= KEY_F1 && e->key <= KEY_F12 && script_key(e->mods, e->key)) return;

    if (popup == POP_SEARCH) {
        if (e->key == KEY_ESC) close_popup();
        else if (e->key == KEY_ENTER) search_activate(search_sel);
        else if (e->key == KEY_DOWN) { search_sel = MIN(search_sel + 1, nhits - 1); ui_damage(search_rect()); }
        else if (e->key == KEY_UP) { search_sel = MAX(search_sel - 1, 0); ui_damage(search_rect()); }
        else if (e->key == KEY_BACKSPACE) { if (qlen) query[--qlen] = 0; search_update(); }
        else if (e->key >= 32 && e->key < 127 && qlen < (int)sizeof query - 1) {
            query[qlen++] = (char)e->key;
            query[qlen] = 0;
            search_update();
        }
        return;
    }
    if (popup != POP_NONE && e->key == KEY_ESC) { close_popup(); return; }
    wm_event(e);
}

static void handle_pointer(const Event *e)
{
    int ox = cur_x, oy = cur_y;
    cur_x = e->x;
    cur_y = e->y;
    if (ox != cur_x || oy != cur_y) {
        ui_damage(rect(ox, oy, CUR_W, CUR_H));
        ui_damage(rect(cur_x, cur_y, CUR_W, CUR_H));
    }

    last_input = time_ms();
    if (lock_active()) return;
    if (e->type == EV_MOVE) {
        if (dragging_slider >= 0) { cc_slide(dragging_slider, e->x); return; }
        set_hover(e->x, e->y);
        if (popup == POP_NONE) wm_event(e);
        else if (popup == POP_SEARCH) {
            int i = search_hit_index(e->x, e->y);
            if (i >= 0 && i != search_sel) { search_sel = i; ui_damage(search_rect()); }
        }
        return;
    }
    if (e->type == EV_WHEEL) {
        if (popup == POP_NONE) wm_event(e);
        return;
    }
    if (e->type != EV_BUTTON) return;
    if (!e->down) {
        dragging_slider = -1;
        wm_event(e);
        return;
    }

    if (popup == POP_START) { if (start_click(e->x, e->y)) return; if (!dock_click(e->x, e->y) && !bar_click(e->x, e->y)) close_popup(); return; }
    if (popup == POP_CC) { if (cc_click(e->x, e->y)) return; close_popup(); if (bar_click(e->x, e->y)) return; return; }
    if (popup == POP_SEARCH) {
        if (rect_contains(search_rect(), e->x, e->y)) search_activate(search_hit_index(e->x, e->y));
        else close_popup();
        return;
    }
    if (popup == POP_MENU) { menu_click(e->x, e->y); return; }

    if (bar_click(e->x, e->y)) return;
    if (dock_click(e->x, e->y)) return;
    if (wm_event(e)) return;
    if (desk_click(e->x, e->y)) return;
    if (e->button == BTN_RIGHT) {
        menu_rect = rect(MIN(e->x, W - 230), MIN(e->y, H - MENU_N * 36 - 20), 220, MENU_N * 36 + 12);
        open_popup(POP_MENU);
    }
}

static int last_minute = -1, last_second = -1;

void shell_init(void)
{
    back = display_canvas();
    DW = back->w;
    DH = back->h;
    nscr = display_screens(scr, 4);
    if (nscr < 1) { scr[0] = rect(0, 0, DW, DH); nscr = 1; }
    W = scr[0].x + scr[0].w;
    H = scr[0].y + scr[0].h;
    wall = canvas_new(DW, DH);
    wall_blur = canvas_new(DW, DH);
    cc_setup();
    input_init(DW, DH);
    cur_x = input_mouse_x();
    cur_y = input_mouse_y();

    theme_defaults();
    script_init();
    shell_wallpaper_changed();
    script_run_file("/config/shell.rk");
    if (g_npinned == 0) {
#ifdef KINGOLO_LINUX
        const char *def[] = { "terminal", "chromium", "foot", "files", "settings", "monitor", "notes", "calc", "about" };
#else
        const char *def[] = { "terminal", "files", "settings", "monitor", "notes", "calc", "snake", "about" };
#endif
        for (size_t i = 0; i < ARRAY_LEN(def); i++) pin_app(def[i]);
    }
    if (vfs_lookup("/config/saved.rk")) script_run_file("/config/saved.rk");
    theme_mark_saved();
    ui_damage_all();
    render();
    last_input = time_ms();
    if (password_is_set()) lock_engage();
    kprintf("desktop: ready (%dx%d, %d screen%s, pointer %s)\n", DW, DH, nscr, nscr == 1 ? "" : "s", input_pointer_kind());
    notify("Welcome to Kingolo", "Ctrl+K searches. Right-click the desktop for more.");
}

void shell_frame(void)
{
    poll_status();
    {
        Event e;
        int budget = 256;
        while (budget-- && input_poll(&e)) {
            if (e.type == EV_KEY) handle_key(&e);
            else handle_pointer(&e);
        }
        if (sw_active && !(input_mods() & MOD_ALT) && !(input_mods() & MOD_SUPER)) switcher_finish();
        {
            static int last_focus = -1;
            Window *ff = wm_focused();
            int fid = ff ? ff->id : 0;
            if (fid != last_focus) { last_focus = fid; if (g_theme.bar_app) ui_damage(bar_rect()); }
        }
        net_poll();
        lock_tick(last_input);
        if (lock_active()) { render(); return; }
        script_tick();
        wm_tick();
        sample_stats();
        static uint64_t next_save;
        if (time_ms() >= next_save) {
            next_save = time_ms() + 1500;
            if (!dragging_slider_any()) theme_autosave();
        }
        expire_toasts();
        DateTime t;
        rtc_read(&t);
        if (t.min != last_minute || (g_theme.show_seconds && t.sec != last_second)) {
            last_minute = t.min;
            last_second = t.sec;
            ui_damage(bar_clock_rect());
            ui_damage(bar_status_rect());
        }
        if (popup == POP_SEARCH || (popup == POP_START && start_tab == 4)) {
            static uint64_t blink;
            if (time_ms() - blink > 500) {
                blink = time_ms();
                ui_damage(popup == POP_SEARCH ? rect(search_rect().x, search_rect().y, search_rect().w, 80) : start_rect());
            }
        }
        render();
    }
}

void shell_run(void)
{
    shell_init();
    for (;;) {
        shell_frame();
        cpu_idle_wait();
    }
}

void files_open(const char *path);
static void files_open_path(const char *path) { files_open(path); }
