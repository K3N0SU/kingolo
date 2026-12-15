#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "kernel.h"
#include "ui/ui.h"

#define MAX_WINDOWS 32
#define SHADOW 34
#define GRIP 18

static Window *stack[MAX_WINDOWS];
static int nwin, next_id = 1;
static Window *drag, *resize;
static int drag_dx, drag_dy;
static int hot_button = -1;
static Window *hot_win;

static Window *hidden[MAX_WINDOWS];
static int nhidden;

static int cur_desk;

static int hidden_w(const Window *w) { return w->minimized || w->desk != cur_desk; }

int wm_desk(void) { return cur_desk; }

void wm_set_desk(int d)
{
    if (d < 0 || d >= WM_DESKS || d == cur_desk) return;
    cur_desk = d;
    ui_damage_all();
}

void wm_move_to_desk(Window *w, int d)
{
    if (!w || d < 0 || d >= WM_DESKS) return;
    w->desk = d;
    ui_damage_all();
}

int wm_desk_windows(int d)
{
    int n = 0;
    for (int i = 0; i < nwin; i++) n += stack[i]->desk == d;
    return n;
}

int wm_count(void) { return nwin; }
Window *wm_at(int i) { return i >= 0 && i < nwin ? stack[i] : NULL; }
Window *wm_focused(void)
{
    for (int i = nwin - 1; i >= 0; i--)
        if (!hidden_w(stack[i])) return stack[i];
    return NULL;
}

Window *wm_find_app(const char *app)
{
    for (int i = nwin - 1; i >= 0; i--)
        if (strcmp(stack[i]->app, app) == 0) return stack[i];
    return NULL;
}

static Rect outer(const Window *w) { return rect(w->r.x - SHADOW, w->r.y - SHADOW + 8, w->r.w + SHADOW * 2, w->r.h + SHADOW * 2); }
void wm_damage_window(const Window *w) { ui_damage(outer(w)); }
Rect wm_content(const Window *w) { return w->frameless ? w->r : rect(w->r.x, w->r.y + TITLE_H, w->r.w, w->r.h - TITLE_H); }

Rect wm_work_area(void)
{
    int top = 52, bottom = 0, left = 0, right = 0;
    int dock = g_theme.dock_icon + 34;
    if (g_theme.dock_position == 0) bottom = dock;
    else if (g_theme.dock_position == 1) left = dock;
    else right = dock;
    return rect(left, top, screen_w() - left - right, screen_h() - top - bottom);
}

Rect wm_work_area_at(int x, int y)
{
    if (shell_screen_index(x, y) == 0) return wm_work_area();
    Rect s = shell_screen_at(x, y);
    return rect(s.x, s.y + 12, s.w, s.h - 12);
}

static Rect area_of(const Window *w) { return wm_work_area_at(w->r.x + w->r.w / 2, w->r.y + w->r.h / 2); }

Window *wm_open(const char *title, const char *app, int w, int h, const WindowOps *ops, void *state)
{
    if (nwin == MAX_WINDOWS) {
        notify("Too many windows", "Close something first.");
        return NULL;
    }
    Window *win = calloc(1, sizeof *win);
    if (!win) return NULL;
    win->id = next_id++;
    strncpy(win->title, title, sizeof win->title - 1);
    strncpy(win->app, app, sizeof win->app - 1);
    win->ops = ops;
    win->state = state;
    win->min_w = 320;
    win->min_h = 200;
    win->desk = cur_desk;
    Rect wa = wm_work_area_at(input_mouse_x(), input_mouse_y());
    w = MIN(w, wa.w - 40);
    h = MIN(h, wa.h - 40);
    int off = (nwin % 6) * 28;
    win->r = rect(wa.x + (wa.w - w) / 2 - 60 + off, wa.y + (wa.h - h) / 2 - 40 + off, w, h);
    win->r.x = CLAMP(win->r.x, wa.x + 8, wa.x + wa.w - w - 8);
    win->r.y = CLAMP(win->r.y, wa.y + 8, wa.y + wa.h - h - 8);
    stack[nwin++] = win;
    wm_damage_window(win);
    return win;
}

void wm_close(Window *w)
{
    int i = 0;
    while (i < nwin && stack[i] != w) i++;
    if (i == nwin) return;
    wm_damage_window(w);
    memmove(&stack[i], &stack[i + 1], sizeof(Window *) * (size_t)(nwin - i - 1));
    nwin--;
    if (drag == w) drag = NULL;
    if (resize == w) resize = NULL;
    if (hot_win == w) hot_win = NULL;
    for (int k = 0; k < nhidden; k++) if (hidden[k] == w) hidden[k] = hidden[--nhidden];
    if (w->ops && w->ops->close) w->ops->close(w);
    free(w);
    ui_damage_all();
}

void wm_focus(Window *w)
{
    int i = 0;
    while (i < nwin && stack[i] != w) i++;
    if (i == nwin) return;
    if (w->desk != cur_desk) wm_set_desk(w->desk);
    if (w->minimized) {
        w->minimized = 0;
        wm_damage_window(w);
    }
    if (i == nwin - 1) return;
    Window *prev = wm_focused();
    memmove(&stack[i], &stack[i + 1], sizeof(Window *) * (size_t)(nwin - i - 1));
    stack[nwin - 1] = w;
    wm_damage_window(w);
    if (prev) wm_damage_window(prev);
}

void wm_toggle_minimize(Window *w)
{
    wm_damage_window(w);
    w->minimized = !w->minimized;
    if (!w->minimized) wm_focus(w);
    ui_damage_all();
}

void wm_toggle_maximize(Window *w)
{
    wm_damage_window(w);
    if (w->maximized) {
        w->r = w->saved;
    } else {
        w->saved = w->r;
        Rect wa = area_of(w);
        w->r = rect_inset(wa, 10);
    }
    w->maximized = !w->maximized;
    wm_damage_window(w);
}

static Rect button_rect(const Window *w, int i)
{
    int s = 26;
    if (w->frameless) return rect(-100, -100, 0, 0);
    if (g_theme.buttons == 1) {
        int slot = i == 2 ? 0 : i + 1;
        return rect(w->r.x + 14 + slot * 22, w->r.y + TITLE_H / 2 - 8, 16, 16);
    }
    if (g_theme.buttons == 2) return rect(w->r.x + w->r.w - (3 - i) * 46, w->r.y, 46, TITLE_H - 1);
    return rect(w->r.x + w->r.w - 14 - (3 - i) * (s + 6) + 6, w->r.y + (TITLE_H - s) / 2, s, s);
}

double wm_stage_ms[3];

static void draw_window(Canvas *c, Window *w, int focused)
{
    Rect clip = c->clip;
    if (rect_empty(rect_intersect(clip, outer(w)))) return;
    float rad = (float)g_theme.radius;
    if (w->frameless) {
        gfx_shadow(c, rect(w->r.x, w->r.y + 8, w->r.w, w->r.h), 6, SHADOW, RGBA(0, 0, 0, focused ? 150 : 90));
        c->clip = rect_intersect(clip, w->r);
        if (w->ops && w->ops->draw && !rect_empty(c->clip)) w->ops->draw(w, c, w->r);
        c->clip = clip;
        return;
    }
    double t0 = time_msf();
    if (g_theme.shadow > 0)
        gfx_shadow(c, rect(w->r.x, w->r.y + 8, w->r.w, w->r.h), rad, SHADOW, RGBA(0, 0, 0, (int)CLAMP((focused ? 150 : 90) * g_theme.shadow, 0.f, 255.f)));
    double t1 = time_msf();
    Color tint = color_alpha(g_theme.panel | 0xFF000000u, CLAMP(g_theme.panel_alpha + 0.18f, 0.f, 0.97f));
    ui_glass(c, w->r, rad, tint);
    gfx_fill(c, rect(w->r.x + 1, w->r.y + TITLE_H - 1, w->r.w - 2, 1), RGBA(255, 255, 255, 18));
    gfx_rrect_border(c, w->r, rad, 1, focused ? color_alpha(g_theme.accent, 0.55f) : RGBA(255, 255, 255, (int)(60 * g_theme.border)));

    Color tc = focused ? g_theme.text : g_theme.subtext;
    int tx = g_theme.buttons == 1 ? w->r.x + 14 + 3 * 22 + 10 : w->r.x + 14;
    if (g_theme.title_center) {
        int tw = text_width(&font_semi14, w->title) + 30;
        tx = MAX(tx, w->r.x + (w->r.w - tw) / 2);
    }
    icon_draw(c, w->app, rect(tx, w->r.y + 10, 22, 22));
    gfx_text(c, &font_semi14, tx + 30, w->r.y + 26, w->title, tc);

    int any_hot = hot_win == w;
    for (int i = 0; i < 3; i++) {
        Rect b = button_rect(w, i);
        int hot = hot_win == w && hot_button == i;
        float cx = b.x + b.w / 2.f, cy = b.y + b.h / 2.f;
        if (g_theme.buttons == 1) {
            static const Color lights[3] = { RGB(254, 188, 46), RGB(40, 200, 64), RGB(255, 95, 87) };
            gfx_circle(c, cx, cy, 6.5f, focused || any_hot ? lights[i] : RGBA(255, 255, 255, 70));
            if (any_hot) {
                Color g = RGBA(60, 20, 10, 200);
                if (i == 0) gfx_line(c, cx - 3.5f, cy, cx + 3.5f, cy, 1.4f, g);
                if (i == 1) { gfx_line(c, cx - 3.5f, cy, cx + 3.5f, cy, 1.4f, g); gfx_line(c, cx, cy - 3.5f, cx, cy + 3.5f, 1.4f, g); }
                if (i == 2) { gfx_line(c, cx - 3, cy - 3, cx + 3, cy + 3, 1.4f, g); gfx_line(c, cx + 3, cy - 3, cx - 3, cy + 3, 1.4f, g); }
            }
            continue;
        }
        if (hot) {
            Color hc = i == 2 ? RGBA(232, 17, 35, 230) : RGBA(255, 255, 255, 36);
            if (g_theme.buttons == 2) gfx_rrect(c, b, i == 2 ? rad * .5f : 0, hc);
            else gfx_rrect(c, b, 8, i == 2 ? RGBA(239, 68, 68, 220) : hc);
        }
        Color ic = hot ? RGB(255, 255, 255) : g_theme.subtext;
        if (i == 0) gfx_line(c, cx - 5, cy, cx + 5, cy, 1.6f, ic);
        if (i == 1) gfx_rrect_border(c, rect((int)cx - 5, (int)cy - 5, 10, 10), 2, 1.5f, ic);
        if (i == 2) {
            gfx_line(c, cx - 4.5f, cy - 4.5f, cx + 4.5f, cy + 4.5f, 1.6f, ic);
            gfx_line(c, cx + 4.5f, cy - 4.5f, cx - 4.5f, cy + 4.5f, 1.6f, ic);
        }
    }

    Rect content = wm_content(w);
    double t2 = time_msf();
    c->clip = rect_intersect(clip, rect_inset(content, 1));
    if (w->ops && w->ops->draw && !rect_empty(c->clip)) w->ops->draw(w, c, content);
    c->clip = clip;
    double t3 = time_msf();
    wm_stage_ms[0] += t1 - t0;
    wm_stage_ms[1] += t2 - t1;
    wm_stage_ms[2] += t3 - t2;

    if (!w->maximized) {
        int gx = w->r.x + w->r.w - 8, gy = w->r.y + w->r.h - 8;
        for (int k = 0; k < 3; k++) gfx_circle(c, gx - k * 5, gy, 1.2f, RGBA(255, 255, 255, 50));
        gfx_circle(c, gx, gy - 5, 1.2f, RGBA(255, 255, 255, 50));
        gfx_circle(c, gx - 5, gy - 5, 1.2f, RGBA(255, 255, 255, 50));
        gfx_circle(c, gx, gy - 10, 1.2f, RGBA(255, 255, 255, 50));
    }
}

#define MAX_PIECES 24

typedef struct { Rect r[MAX_PIECES]; int n; } Region;

static int region_subtract(Region *g, Rect cut)
{
    Region out = { .n = 0 };
    for (int i = 0; i < g->n; i++) {
        Rect a = g->r[i], x = rect_intersect(a, cut);
        if (rect_empty(x)) {
            if (out.n == MAX_PIECES) return 0;
            out.r[out.n++] = a;
            continue;
        }
        Rect parts[4] = {
            rect(a.x, a.y, a.w, x.y - a.y),
            rect(a.x, x.y + x.h, a.w, a.y + a.h - (x.y + x.h)),
            rect(a.x, x.y, x.x - a.x, x.h),
            rect(x.x + x.w, x.y, a.x + a.w - (x.x + x.w), x.h),
        };
        for (int k = 0; k < 4; k++) {
            if (rect_empty(parts[k])) continue;
            if (out.n == MAX_PIECES) return 0;
            out.r[out.n++] = parts[k];
        }
    }
    *g = out;
    return 1;
}

static int opaque_core(const Window *w, Rect core[2])
{
    if (hidden_w(w) || w->frameless) return 0;
    int r = (int)ceilf((float)g_theme.radius) + 1;
    core[0] = rect(w->r.x + r, w->r.y, w->r.w - 2 * r, w->r.h);
    core[1] = rect(w->r.x, w->r.y + r, w->r.w, w->r.h - 2 * r);
    return 2;
}

void wm_draw(Canvas *c)
{
    Window *f = wm_focused();
    Rect clip = c->clip;
    static Region vis[64];
    int n = MIN(nwin, 64);
    Region cur = { .r = { clip }, .n = 1 };
    for (int i = n - 1; i >= 0; i--) {
        Window *w = stack[i];
        vis[i] = cur;
        if (hidden_w(w)) continue;
        Rect core[2];
        int k = opaque_core(w, core);
        for (int j = 0; j < k && cur.n; j++) {
            Region next = cur;
            if (region_subtract(&next, core[j])) cur = next;
        }
    }
    for (int i = 0; i < n; i++) {
        Window *w = stack[i];
        if (hidden_w(w)) continue;
        for (int p = 0; p < vis[i].n; p++) {
            Rect piece = rect_intersect(vis[i].r[p], outer(w));
            if (rect_empty(piece)) continue;
            c->clip = piece;
            draw_window(c, w, w == f);
        }
    }
    for (int i = n; i < nwin; i++) {
        c->clip = clip;
        if (!hidden_w(stack[i])) draw_window(c, stack[i], stack[i] == f);
    }
    c->clip = clip;
}

static Window *window_at(int x, int y)
{
    for (int i = nwin - 1; i >= 0; i--) {
        Window *w = stack[i];
        if (!hidden_w(w) && rect_contains(w->r, x, y)) return w;
    }
    return NULL;
}

static void forward(Window *w, const Event *e)
{
    if (!w->ops || !w->ops->event) return;
    Rect c = wm_content(w);
    w->ops->event(w, e, e->x - c.x, e->y - c.y);
}

int wm_event(const Event *e)
{
    if (e->type == EV_MOVE) {
        if (drag) {
            wm_damage_window(drag);
            Rect wa = area_of(drag);
            drag->r.x = e->x - drag_dx;
            drag->r.y = CLAMP(e->y - drag_dy, wa.y, desktop_h() - TITLE_H);
            wm_damage_window(drag);
            return 1;
        }
        if (resize) {
            wm_damage_window(resize);
            resize->r.w = MAX(resize->min_w, e->x - resize->r.x + drag_dx);
            resize->r.h = MAX(resize->min_h, e->y - resize->r.y + drag_dy);
            wm_damage_window(resize);
            return 1;
        }
        Window *w = window_at(e->x, e->y);
        int hb = -1;
        if (w)
            for (int i = 0; i < 3; i++)
                if (rect_contains(button_rect(w, i), e->x, e->y)) hb = i;
        if (w != hot_win || hb != hot_button) {
            if (hot_win) ui_damage(rect(hot_win->r.x, hot_win->r.y, hot_win->r.w, TITLE_H));
            hot_win = hb >= 0 ? w : NULL;
            hot_button = hb;
            if (w) ui_damage(rect(w->r.x, w->r.y, w->r.w, TITLE_H));
        }
        Window *f = wm_focused();
        if (f && (f == w || rect_contains(wm_content(f), e->x, e->y))) forward(f, e);
        return w != NULL;
    }

    if (e->type == EV_BUTTON) {
        if (!e->down) {
            int was = drag || resize;
            drag = resize = NULL;
            Window *f = wm_focused();
            if (f) forward(f, e);
            return was || window_at(e->x, e->y) != NULL;
        }
        Window *w = window_at(e->x, e->y);
        if (!w) return 0;
        wm_focus(w);
        if (e->button == BTN_LEFT) {
            for (int i = 0; i < 3; i++)
                if (rect_contains(button_rect(w, i), e->x, e->y)) {
                    if (i == 0) wm_toggle_minimize(w);
                    else if (i == 1) wm_toggle_maximize(w);
                    else wm_close(w);
                    return 1;
                }
            if (!w->frameless && e->y < w->r.y + TITLE_H) {
                static uint64_t last_click;
                static int last_id;
                uint64_t now = time_ms();
                if (last_id == w->id && now - last_click < 350) {
                    wm_toggle_maximize(w);
                    last_click = 0;
                    return 1;
                }
                last_click = now;
                last_id = w->id;
                if (!w->maximized) {
                    drag = w;
                    drag_dx = e->x - w->r.x;
                    drag_dy = e->y - w->r.y;
                }
                return 1;
            }
            if (!w->maximized && e->x > w->r.x + w->r.w - GRIP && e->y > w->r.y + w->r.h - GRIP) {
                resize = w;
                drag_dx = w->r.x + w->r.w - e->x;
                drag_dy = w->r.y + w->r.h - e->y;
                return 1;
            }
        }
        forward(w, e);
        return 1;
    }

    Window *f = wm_focused();
    if (!f) return 0;
    if (e->type == EV_WHEEL) {
        Window *w = window_at(e->x, e->y);
        if (w) forward(w, e);
        return w != NULL;
    }
    if (e->type == EV_KEY) {
        forward(f, e);
        return 1;
    }
    return 0;
}

void wm_tick(void)
{
    for (int i = 0; i < nwin; i++)
        if (stack[i]->ops && stack[i]->ops->tick) stack[i]->ops->tick(stack[i]);
}

void wm_begin_move(Window *w, int px, int py)
{
    if (!w || w->maximized) return;
    drag = w;
    drag_dx = px - w->r.x;
    drag_dy = py - w->r.y;
}

void wm_begin_resize(Window *w, int px, int py)
{
    if (!w || w->maximized) return;
    resize = w;
    drag_dx = w->r.x + w->r.w - px;
    drag_dy = w->r.y + w->r.h - py;
}

void wm_snap(Window *w, int side)
{
    wm_damage_window(w);
    if (side == 0) {
        if (w->snapped || w->maximized) w->r = w->saved;
        w->snapped = 0;
        w->maximized = 0;
    } else {
        if (!w->snapped && !w->maximized) w->saved = w->r;
        Rect wa = rect_inset(area_of(w), 10);
        int half = (wa.w - 10) / 2;
        w->r = rect(side < 0 ? wa.x : wa.x + half + 10, wa.y, half, wa.h);
        w->snapped = side;
        w->maximized = 0;
    }
    wm_damage_window(w);
}

int wm_show_desktop(void)
{
    int visible = 0;
    for (int i = 0; i < nwin; i++) visible += !hidden_w(stack[i]);
    if (visible) {
        nhidden = 0;
        for (int i = 0; i < nwin; i++)
            if (!hidden_w(stack[i])) { stack[i]->minimized = 1; hidden[nhidden++] = stack[i]; }
        ui_damage_all();
        return 1;
    }
    for (int k = 0; k < nhidden; k++)
        for (int i = 0; i < nwin; i++)
            if (stack[i] == hidden[k]) { stack[i]->minimized = 0; wm_focus(stack[i]); }
    nhidden = 0;
    ui_damage_all();
    return 0;
}
