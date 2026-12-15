#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <drm_fourcc.h>
#include <wayland-server-core.h>
#include <wlr/backend.h>
#include <wlr/interfaces/wlr_buffer.h>
#include <wlr/render/allocator.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_input_device.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_pointer.h>
#include <wlr/types/wlr_primary_selection.h>
#include <wlr/types/wlr_relative_pointer_v1.h>
#include <wlr/types/wlr_pointer_constraints_v1.h>
#include <wlr/types/wlr_primary_selection_v1.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/types/wlr_viewporter.h>
#include <wlr/types/wlr_xdg_decoration_v1.h>
#include <wlr/types/wlr_xdg_output_v1.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/util/log.h>
#include <xkbcommon/xkbcommon.h>

#include "kernel.h"
#include "drv/display.h"
#include "drv/input.h"
#include "drv/sensors.h"
#include "fs/vfs.h"
#include "net/net.h"
#include "ui/ui.h"
#include "linux.h"

#define EVDEV_BTN_LEFT 0x110
#define EVDEV_BTN_RIGHT 0x111
#define EVDEV_BTN_MIDDLE 0x112

static struct wl_display *dpy;
static struct wl_event_loop *loop;
static struct wlr_backend *backend;
static struct wlr_renderer *renderer;
static struct wlr_allocator *allocator;
static struct wlr_output_layout *layout;
static struct wlr_output *out;
static struct wlr_cursor *cursor;
static struct wlr_relative_pointer_manager_v1 *relptr;
static struct wlr_pointer_constraints_v1 *constraints;
static struct wlr_pointer_constraint_v1 *active_pc;
static struct wlr_seat *seat;
static struct wlr_xdg_shell *xdg_shell;
static Canvas screen;
static int damaged, ready;

static struct wl_listener l_new_output, l_new_input, l_new_toplevel, l_new_popup, l_new_surface, l_new_deco;
static struct wl_listener l_frame, l_request_state, l_new_constraint;
static struct wl_listener l_motion, l_motion_abs, l_button, l_axis, l_set_selection, l_set_primary;

static uint32_t now_msec(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

#define QLEN 1024
static Event queue[QLEN];
static int qhead, qtail, mods_now;

static void push(Event e)
{
    e.x = (int)cursor->x;
    e.y = (int)cursor->y;
    e.mods = mods_now;
    int next = (qtail + 1) % QLEN;
    if (next == qhead) return;
    queue[qtail] = e;
    qtail = next;
}

void input_init(int w, int h) { (void)w; (void)h; }
int input_poll(Event *e)
{
    if (qhead == qtail) return 0;
    *e = queue[qhead];
    qhead = (qhead + 1) % QLEN;
    return 1;
}
int input_mouse_x(void) { return (int)cursor->x; }
int input_mouse_y(void) { return (int)cursor->y; }
int input_mods(void) { return mods_now; }
const char *input_pointer_kind(void) { return "libinput"; }

Canvas *display_canvas(void) { return &screen; }
int display_w(void) { return screen.w; }
int display_h(void) { return screen.h; }
void display_init(void) {}

void display_present(Rect r)
{
    (void)r;
    damaged = 1;
    if (out) wlr_output_schedule_frame(out);
}

static struct wlr_buffer canvas_buf;
static void cb_destroy(struct wlr_buffer *b) { (void)b; }
static bool cb_begin(struct wlr_buffer *b, uint32_t flags, void **data, uint32_t *format, size_t *stride)
{
    (void)b;
    (void)flags;
    *data = screen.px;
    *format = DRM_FORMAT_XRGB8888;
    *stride = (size_t)screen.stride * 4;
    return true;
}
static void cb_end(struct wlr_buffer *b) { (void)b; }
static const struct wlr_buffer_impl canvas_impl = {
    .destroy = cb_destroy,
    .begin_data_ptr_access = cb_begin,
    .end_data_ptr_access = cb_end,
};

typedef struct {
    struct wlr_surface *s;
    uint32_t *px;
    int w, h;
    struct wl_listener commit, destroy;
} Surf;

typedef struct Client {
    struct wlr_xdg_toplevel *top;
    Window *win;
    int cfg_w, cfg_h, cfg_max, activated;
    char app[16];
    struct wl_listener map, unmap, commit, destroy, title, appid, req_max, req_fs, req_min, req_move, req_resize;
} Client;

#define MAX_CLIENTS 64
static Client *clients[MAX_CLIENTS];
static int nclients;

static void client_damage(Client *c)
{
    if (c && c->win && !c->win->minimized) ui_damage(wm_content(c->win));
}

static Client *client_of(struct wlr_surface *s)
{
    for (int depth = 0; s && depth < 16; depth++) {
        struct wlr_surface *root = wlr_surface_get_root_surface(s);
        struct wlr_xdg_surface *x = wlr_xdg_surface_try_from_wlr_surface(root);
        if (!x) return NULL;
        if (x->role == WLR_XDG_SURFACE_ROLE_TOPLEVEL) return x->data;
        if (x->role == WLR_XDG_SURFACE_ROLE_POPUP && x->popup) s = x->popup->parent;
        else return NULL;
    }
    return NULL;
}

static void surf_commit(struct wl_listener *l, void *data)
{
    (void)data;
    Surf *sf = wl_container_of(l, sf, commit);
    struct wlr_texture *tex = wlr_surface_get_texture(sf->s);
    if (!tex) return;
    int w = (int)tex->width, h = (int)tex->height;
    if (w != sf->w || h != sf->h) {
        uint32_t *np = realloc(sf->px, (size_t)w * (size_t)h * 4);
        if (!np) return;
        sf->px = np;
        sf->w = w;
        sf->h = h;
    }
    wlr_texture_read_pixels(tex, &(struct wlr_texture_read_pixels_options){
        .data = sf->px,
        .format = DRM_FORMAT_ARGB8888,
        .stride = (uint32_t)w * 4,
        .src_box = { 0, 0, w, h },
    });
    client_damage(client_of(sf->s));
    if (out) wlr_output_schedule_frame(out);
}

static void surf_destroy(struct wl_listener *l, void *data)
{
    (void)data;
    Surf *sf = wl_container_of(l, sf, destroy);
    client_damage(client_of(sf->s));
    wl_list_remove(&sf->commit.link);
    wl_list_remove(&sf->destroy.link);
    sf->s->data = NULL;
    free(sf->px);
    free(sf);
}

static void on_new_surface(struct wl_listener *l, void *data)
{
    (void)l;
    struct wlr_surface *s = data;
    Surf *sf = calloc(1, sizeof *sf);
    if (!sf) return;
    sf->s = s;
    s->data = sf;
    sf->commit.notify = surf_commit;
    wl_signal_add(&s->events.commit, &sf->commit);
    sf->destroy.notify = surf_destroy;
    wl_signal_add(&s->events.destroy, &sf->destroy);
}

typedef struct { Canvas *c; int ox, oy; } DrawCtx;

static void draw_surface(struct wlr_surface *s, int sx, int sy, void *data)
{
    DrawCtx *d = data;
    Surf *sf = s->data;
    if (!sf || !sf->px || !s->mapped) return;
    Canvas *c = d->c;
    int x0 = d->ox + sx, y0 = d->oy + sy;
    Rect r = rect_intersect(c->clip, rect(x0, y0, sf->w, sf->h));
    if (rect_empty(r)) return;
    for (int y = r.y; y < r.y + r.h; y++) {
        uint32_t *dst = c->px + (size_t)y * c->stride + r.x;
        const uint32_t *src = sf->px + (size_t)(y - y0) * sf->w + (r.x - x0);
        for (int x = 0; x < r.w; x++) {
            uint32_t s = src[x], a = s >> 24;
            if (a == 255) { dst[x] = s; continue; }
            if (a == 0) continue;
            uint32_t d = dst[x], ia = 255 - a;
            uint32_t rr = ((s >> 16) & 255) + (((d >> 16) & 255) * ia + 127) / 255;
            uint32_t gg = ((s >> 8) & 255) + (((d >> 8) & 255) * ia + 127) / 255;
            uint32_t bb = (s & 255) + ((d & 255) * ia + 127) / 255;
            dst[x] = 0xFF000000u | (MIN(rr, 255u) << 16) | (MIN(gg, 255u) << 8) | MIN(bb, 255u);
        }
    }
}

static void cw_draw(Window *w, Canvas *c, Rect content)
{
    Client *cl = w->state;
    if (!cl || !cl->top) return;
    struct wlr_box g = cl->top->base->geometry;
    DrawCtx d = { c, content.x - g.x, content.y - g.y };
    gfx_fill(c, content, RGB(18, 16, 28));
    wlr_xdg_surface_for_each_surface(cl->top->base, draw_surface, &d);
}

static void focus_keyboard(struct wlr_surface *s)
{
    if (seat->keyboard_state.focused_surface == s) return;
    if (!s) { wlr_seat_keyboard_notify_clear_focus(seat); return; }
    struct wlr_keyboard *kb = wlr_seat_get_keyboard(seat);
    if (kb) wlr_seat_keyboard_notify_enter(seat, s, kb->keycodes, kb->num_keycodes, &kb->modifiers);
    else wlr_seat_keyboard_notify_enter(seat, s, NULL, 0, NULL);
}

static void cw_event(Window *w, const Event *e, int lx, int ly)
{
    Client *cl = w->state;
    if (!cl || !cl->top) return;
    uint32_t t = now_msec();
    if (e->type == EV_KEY) {
        focus_keyboard(cl->top->base->surface);
        wlr_seat_keyboard_notify_key(seat, t, (uint32_t)e->code, e->down ? WL_KEYBOARD_KEY_STATE_PRESSED : WL_KEYBOARD_KEY_STATE_RELEASED);
        return;
    }
    struct wlr_box g = cl->top->base->geometry;
    double sx, sy;
    struct wlr_surface *s = wlr_xdg_surface_surface_at(cl->top->base, lx + g.x, ly + g.y, &sx, &sy);
    if (!s) {
        if (!seat->pointer_state.button_count) wlr_seat_pointer_notify_clear_focus(seat);
        return;
    }
    wlr_seat_pointer_notify_enter(seat, s, sx, sy);
    wlr_seat_pointer_notify_motion(seat, t, sx, sy);
    if (e->type == EV_BUTTON) {
        focus_keyboard(cl->top->base->surface);
        wlr_seat_pointer_notify_button(seat, t, (uint32_t)e->code, e->down ? WL_POINTER_BUTTON_STATE_PRESSED : WL_POINTER_BUTTON_STATE_RELEASED);
    } else if (e->type == EV_WHEEL) {
        wlr_seat_pointer_notify_axis(seat, t, WL_POINTER_AXIS_VERTICAL_SCROLL, -15.0 * e->wheel, -120 * e->wheel,
                                     WL_POINTER_AXIS_SOURCE_WHEEL, WL_POINTER_AXIS_RELATIVE_DIRECTION_IDENTICAL);
    }
    wlr_seat_pointer_notify_frame(seat);
}

static void cw_tick(Window *w)
{
    Client *cl = w->state;
    if (!cl || !cl->top || !cl->top->base->initialized) return;
    Rect ct = wm_content(w);
    int act = wm_focused() == w;
    if (ct.w != cl->cfg_w || ct.h != cl->cfg_h || w->maximized != cl->cfg_max || act != cl->activated) {
        cl->cfg_w = ct.w;
        cl->cfg_h = ct.h;
        cl->cfg_max = w->maximized;
        cl->activated = act;
        wlr_xdg_toplevel_set_maximized(cl->top, w->maximized);
        wlr_xdg_toplevel_set_activated(cl->top, act);
        wlr_xdg_toplevel_set_size(cl->top, ct.w, ct.h);
    }
}

static void cw_close(Window *w)
{
    Client *cl = w->state;
    if (cl && cl->win) {
        cl->win = NULL;
        wlr_xdg_toplevel_send_close(cl->top);
    }
}

static const WindowOps client_ops = { cw_draw, cw_event, cw_tick, cw_close };

static void pick_app_id(Client *c)
{
    const char *id = c->top->app_id ? c->top->app_id : "";
    if (strstr(id, "hromium") || strstr(id, "chrome")) snprintf(c->app, sizeof c->app, "chromium");
    else if (!strcmp(id, "foot") || !strcmp(id, "footclient")) snprintf(c->app, sizeof c->app, "foot");
    else if (strcasestr(id, ".exe") || strstr(id, "wine")) snprintf(c->app, sizeof c->app, "windows");
    else snprintf(c->app, sizeof c->app, "linuxapp");
}

static void cl_map(struct wl_listener *l, void *data)
{
    (void)data;
    Client *c = wl_container_of(l, c, map);
    if (c->win) return;
    struct wlr_box g = c->top->base->geometry;
    int w = g.width > 0 ? g.width : c->top->base->surface->current.width;
    int h = g.height > 0 ? g.height : c->top->base->surface->current.height;
    if (w < 200) w = 1100;
    if (h < 120) h = 720;
    pick_app_id(c);
    const char *title = c->top->title && *c->top->title ? c->top->title : c->top->app_id ? c->top->app_id : "Application";
    int frameless = !strcmp(c->app, "windows");
    c->win = wm_open(title, c->app, w, frameless ? h : h + TITLE_H, &client_ops, c);
    if (c->win) c->win->frameless = frameless;
    if (!c->win) {
        wlr_xdg_toplevel_send_close(c->top);
        return;
    }
    c->win->raw_keys = 1;
    c->win->min_w = 240;
    c->win->min_h = 160;
    c->cfg_w = c->cfg_h = -1;
    wm_focus(c->win);
    kprintf("app: %s mapped (%dx%d)\n", c->top->app_id ? c->top->app_id : "?", w, h);
}

static void cl_unmap(struct wl_listener *l, void *data)
{
    (void)data;
    Client *c = wl_container_of(l, c, unmap);
    Window *w = c->win;
    c->win = NULL;
    if (w) wm_close(w);
}

static void cl_commit(struct wl_listener *l, void *data)
{
    (void)data;
    Client *c = wl_container_of(l, c, commit);
    if (c->top->base->initial_commit) wlr_xdg_toplevel_set_size(c->top, 0, 0);
}

static void cl_title(struct wl_listener *l, void *data)
{
    (void)data;
    Client *c = wl_container_of(l, c, title);
    if (c->win && c->top->title) {
        snprintf(c->win->title, sizeof c->win->title, "%s", c->top->title);
        wm_damage_window(c->win);
    }
}

static void cl_appid(struct wl_listener *l, void *data)
{
    (void)data;
    Client *c = wl_container_of(l, c, appid);
    pick_app_id(c);
    if (c->win) {
        snprintf(c->win->app, sizeof c->win->app, "%s", c->app);
        ui_damage_all();
    }
}

static void cl_req_max(struct wl_listener *l, void *data)
{
    (void)data;
    Client *c = wl_container_of(l, c, req_max);
    if (c->win && c->top->requested.maximized != c->win->maximized) wm_toggle_maximize(c->win);
    if (c->top->base->initialized) wlr_xdg_surface_schedule_configure(c->top->base);
}

static void cl_req_fs(struct wl_listener *l, void *data)
{
    (void)data;
    Client *c = wl_container_of(l, c, req_fs);
    if (c->top->base->initialized) wlr_xdg_surface_schedule_configure(c->top->base);
}

static void cl_req_min(struct wl_listener *l, void *data)
{
    (void)data;
    Client *c = wl_container_of(l, c, req_min);
    if (c->win && !c->win->minimized) wm_toggle_minimize(c->win);
}

static void cl_req_move(struct wl_listener *l, void *data)
{
    (void)data;
    Client *c = wl_container_of(l, c, req_move);
    kprintf("app: %s asked to be moved\n", c->app);
    if (c->win) wm_begin_move(c->win, (int)cursor->x, (int)cursor->y);
}

static void cl_req_resize(struct wl_listener *l, void *data)
{
    (void)data;
    Client *c = wl_container_of(l, c, req_resize);
    if (c->win) wm_begin_resize(c->win, (int)cursor->x, (int)cursor->y);
}

static void cl_destroy(struct wl_listener *l, void *data)
{
    (void)data;
    Client *c = wl_container_of(l, c, destroy);
    Window *w = c->win;
    c->win = NULL;
    if (w) wm_close(w);
    struct wl_listener *ls[] = { &c->map, &c->unmap, &c->commit, &c->destroy, &c->title, &c->appid, &c->req_max, &c->req_fs, &c->req_min, &c->req_move, &c->req_resize };
    for (size_t i = 0; i < ARRAY_LEN(ls); i++) wl_list_remove(&ls[i]->link);
    for (int i = 0; i < nclients; i++)
        if (clients[i] == c) { clients[i] = clients[--nclients]; break; }
    free(c);
}

static void on_new_toplevel(struct wl_listener *l, void *data)
{
    (void)l;
    struct wlr_xdg_toplevel *top = data;
    if (nclients == MAX_CLIENTS) { wlr_xdg_toplevel_send_close(top); return; }
    Client *c = calloc(1, sizeof *c);
    if (!c) return;
    c->top = top;
    top->base->data = c;
    clients[nclients++] = c;
#define LISTEN(field, sig, fn) (c->field.notify = fn, wl_signal_add(&(sig), &c->field))
    LISTEN(map, top->base->surface->events.map, cl_map);
    LISTEN(unmap, top->base->surface->events.unmap, cl_unmap);
    LISTEN(commit, top->base->surface->events.commit, cl_commit);
    LISTEN(destroy, top->events.destroy, cl_destroy);
    LISTEN(title, top->events.set_title, cl_title);
    LISTEN(appid, top->events.set_app_id, cl_appid);
    LISTEN(req_max, top->events.request_maximize, cl_req_max);
    LISTEN(req_fs, top->events.request_fullscreen, cl_req_fs);
    LISTEN(req_min, top->events.request_minimize, cl_req_min);
    LISTEN(req_move, top->events.request_move, cl_req_move);
    LISTEN(req_resize, top->events.request_resize, cl_req_resize);
#undef LISTEN
}

typedef struct {
    struct wlr_xdg_popup *p;
    struct wl_listener commit, destroy;
} Popup;

static void pop_commit(struct wl_listener *l, void *data)
{
    (void)data;
    Popup *p = wl_container_of(l, p, commit);
    if (!p->p->base->initial_commit) return;
    Client *c = client_of(p->p->parent);
    if (c && c->win) {
        Rect ct = wm_content(c->win);
        struct wlr_box g = c->top->base->geometry;
        struct wlr_box box = { g.x, g.y, ct.w, ct.h };
        wlr_xdg_popup_unconstrain_from_box(p->p, &box);
    } else {
        wlr_xdg_surface_schedule_configure(p->p->base);
    }
}

static void pop_destroy(struct wl_listener *l, void *data)
{
    (void)data;
    Popup *p = wl_container_of(l, p, destroy);
    client_damage(client_of(p->p->parent));
    wl_list_remove(&p->commit.link);
    wl_list_remove(&p->destroy.link);
    free(p);
}

static void on_new_popup(struct wl_listener *l, void *data)
{
    (void)l;
    struct wlr_xdg_popup *xp = data;
    Popup *p = calloc(1, sizeof *p);
    if (!p) return;
    p->p = xp;
    p->commit.notify = pop_commit;
    wl_signal_add(&xp->base->surface->events.commit, &p->commit);
    p->destroy.notify = pop_destroy;
    wl_signal_add(&xp->events.destroy, &p->destroy);
}

typedef struct {
    struct wlr_xdg_toplevel_decoration_v1 *d;
    struct wl_listener mode, commit, destroy;
} Deco;

static void deco_apply(Deco *d)
{
    if (d->d->toplevel->base->initialized)
        wlr_xdg_toplevel_decoration_v1_set_mode(d->d, WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
}
static void deco_mode(struct wl_listener *l, void *data) { (void)data; Deco *d = wl_container_of(l, d, mode); deco_apply(d); }
static void deco_commit(struct wl_listener *l, void *data)
{
    (void)data;
    Deco *d = wl_container_of(l, d, commit);
    if (d->d->toplevel->base->initial_commit) deco_apply(d);
}
static void deco_destroy(struct wl_listener *l, void *data)
{
    (void)data;
    Deco *d = wl_container_of(l, d, destroy);
    wl_list_remove(&d->mode.link);
    wl_list_remove(&d->commit.link);
    wl_list_remove(&d->destroy.link);
    free(d);
}
static void on_new_deco(struct wl_listener *l, void *data)
{
    (void)l;
    Deco *d = calloc(1, sizeof *d);
    if (!d) return;
    d->d = data;
    d->mode.notify = deco_mode;
    wl_signal_add(&d->d->events.request_mode, &d->mode);
    d->commit.notify = deco_commit;
    wl_signal_add(&d->d->toplevel->base->surface->events.commit, &d->commit);
    d->destroy.notify = deco_destroy;
    wl_signal_add(&d->d->events.destroy, &d->destroy);
    deco_apply(d);
}

static void send_frame_done(struct wlr_surface *s, int sx, int sy, void *data)
{
    (void)sx;
    (void)sy;
    wlr_surface_send_frame_done(s, data);
}

static void on_frame(struct wl_listener *l, void *data)
{
    (void)l;
    (void)data;
    if (damaged && ready) {
        struct wlr_output_state st;
        wlr_output_state_init(&st);
        struct wlr_render_pass *pass = wlr_output_begin_render_pass(out, &st, NULL);
        if (pass) {
            struct wlr_texture *t = wlr_texture_from_buffer(renderer, &canvas_buf);
            if (t) {
                wlr_render_pass_add_texture(pass, &(struct wlr_render_texture_options){
                    .texture = t,
                    .dst_box = { 0, 0, screen.w, screen.h },
                    .blend_mode = WLR_RENDER_BLEND_MODE_NONE,
                });
            }
            wlr_render_pass_submit(pass);
            if (t) wlr_texture_destroy(t);
            wlr_output_commit_state(out, &st);
            damaged = 0;
        }
        wlr_output_state_finish(&st);
    }
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    for (int i = 0; i < nclients; i++)
        if (clients[i]->win && !clients[i]->win->minimized)
            wlr_xdg_surface_for_each_surface(clients[i]->top->base, send_frame_done, &now);
}

static void on_request_state(struct wl_listener *l, void *data)
{
    (void)l;
    const struct wlr_output_event_request_state *ev = data;
    wlr_output_commit_state(out, ev->state);
}

static void on_new_output(struct wl_listener *l, void *data)
{
    (void)l;
    struct wlr_output *o = data;
    if (out) return;
    wlr_output_init_render(o, allocator, renderer);
    struct wlr_output_state st;
    wlr_output_state_init(&st);
    wlr_output_state_set_enabled(&st, true);
    struct wlr_output_mode *m, *pick = wlr_output_preferred_mode(o);
    const char *want = getenv("KINGOLO_MODE");
    int ww = 1920, wh = 1080;
    if (want) sscanf(want, "%dx%d", &ww, &wh);
    wl_list_for_each(m, &o->modes, link)
        if (m->width == ww && m->height == wh) { pick = m; break; }
    if (pick) wlr_output_state_set_mode(&st, pick);
    else wlr_output_state_set_custom_mode(&st, ww, wh, 0);
    wlr_output_commit_state(o, &st);
    wlr_output_state_finish(&st);
    out = o;
    l_frame.notify = on_frame;
    wl_signal_add(&o->events.frame, &l_frame);
    l_request_state.notify = on_request_state;
    wl_signal_add(&o->events.request_state, &l_request_state);
    wlr_output_layout_add_auto(layout, o);
    kprintf("display: %s %dx%d\n", o->name, o->width, o->height);
}

typedef struct {
    struct wlr_keyboard *kb;
    struct wl_listener key, mods, destroy;
} Kbd;

static int translate(xkb_keysym_t sym)
{
    switch (sym) {
    case XKB_KEY_Escape: return KEY_ESC;
    case XKB_KEY_BackSpace: return KEY_BACKSPACE;
    case XKB_KEY_Tab: case XKB_KEY_ISO_Left_Tab: return KEY_TAB;
    case XKB_KEY_Return: case XKB_KEY_KP_Enter: return KEY_ENTER;
    case XKB_KEY_Up: return KEY_UP;
    case XKB_KEY_Down: return KEY_DOWN;
    case XKB_KEY_Left: return KEY_LEFT;
    case XKB_KEY_Right: return KEY_RIGHT;
    case XKB_KEY_Home: return KEY_HOME;
    case XKB_KEY_End: return KEY_END;
    case XKB_KEY_Page_Up: return KEY_PGUP;
    case XKB_KEY_Page_Down: return KEY_PGDN;
    case XKB_KEY_Delete: return KEY_DELETE;
    case XKB_KEY_Insert: return KEY_INSERT;
    case XKB_KEY_Super_L: case XKB_KEY_Super_R: return KEY_SUPER;
    }
    if (sym >= XKB_KEY_F1 && sym <= XKB_KEY_F12) return KEY_F1 + (int)(sym - XKB_KEY_F1);
    uint32_t u = xkb_keysym_to_utf32(sym);
    return u >= 32 && u < 127 ? (int)u : 0;
}

static void update_mods(struct wlr_keyboard *kb)
{
    uint32_t m = wlr_keyboard_get_modifiers(kb);
    mods_now = (m & WLR_MODIFIER_SHIFT ? MOD_SHIFT : 0) | (m & WLR_MODIFIER_CTRL ? MOD_CTRL : 0) |
               (m & WLR_MODIFIER_ALT ? MOD_ALT : 0) | (m & WLR_MODIFIER_LOGO ? MOD_SUPER : 0);
}

static Event held;
static uint64_t held_since, held_last;

static void kb_key(struct wl_listener *l, void *data)
{
    Kbd *k = wl_container_of(l, k, key);
    struct wlr_keyboard_key_event *ev = data;
    wlr_seat_set_keyboard(seat, k->kb);
    xkb_keysym_t sym = xkb_state_key_get_one_sym(k->kb->xkb_state, ev->keycode + 8);
    update_mods(k->kb);
    Event e = { .type = EV_KEY, .key = translate(sym), .down = ev->state == WL_KEYBOARD_KEY_STATE_PRESSED, .code = (int)ev->keycode };
    push(e);
    if (e.down && e.key && e.key != KEY_SUPER) { held = e; held_since = held_last = time_ms(); }
    else if (!e.down && held.code == e.code) held.type = EV_NONE;
}

static void kb_mods(struct wl_listener *l, void *data)
{
    (void)data;
    Kbd *k = wl_container_of(l, k, mods);
    wlr_seat_set_keyboard(seat, k->kb);
    update_mods(k->kb);
    wlr_seat_keyboard_notify_modifiers(seat, &k->kb->modifiers);
}

static void kb_destroy(struct wl_listener *l, void *data)
{
    (void)data;
    Kbd *k = wl_container_of(l, k, destroy);
    wl_list_remove(&k->key.link);
    wl_list_remove(&k->mods.link);
    wl_list_remove(&k->destroy.link);
    free(k);
}

static void on_new_input(struct wl_listener *l, void *data)
{
    (void)l;
    struct wlr_input_device *dev = data;
    if (dev->type == WLR_INPUT_DEVICE_KEYBOARD) {
        Kbd *k = calloc(1, sizeof *k);
        if (!k) return;
        k->kb = wlr_keyboard_from_input_device(dev);
        struct xkb_context *ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
        struct xkb_rule_names names = { .layout = getenv("XKB_DEFAULT_LAYOUT") };
        struct xkb_keymap *map = xkb_keymap_new_from_names(ctx, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
        wlr_keyboard_set_keymap(k->kb, map);
        xkb_keymap_unref(map);
        xkb_context_unref(ctx);
        wlr_keyboard_set_repeat_info(k->kb, 30, 450);
        k->key.notify = kb_key;
        wl_signal_add(&k->kb->events.key, &k->key);
        k->mods.notify = kb_mods;
        wl_signal_add(&k->kb->events.modifiers, &k->mods);
        k->destroy.notify = kb_destroy;
        wl_signal_add(&dev->events.destroy, &k->destroy);
        wlr_seat_set_keyboard(seat, k->kb);
    } else if (dev->type == WLR_INPUT_DEVICE_POINTER) {
        wlr_cursor_attach_input_device(cursor, dev);
    }
    wlr_seat_set_capabilities(seat, WL_SEAT_CAPABILITY_POINTER | WL_SEAT_CAPABILITY_KEYBOARD);
}

typedef struct { struct wl_listener destroy; struct wlr_pointer_constraint_v1 *pc; } ConstraintWatch;

static void constraint_gone(struct wl_listener *l, void *data)
{
    (void)data;
    ConstraintWatch *cw = wl_container_of(l, cw, destroy);
    if (active_pc == cw->pc) active_pc = NULL;
    wl_list_remove(&cw->destroy.link);
    free(cw);
}

static void on_new_constraint(struct wl_listener *l, void *data)
{
    (void)l;
    ConstraintWatch *cw = calloc(1, sizeof *cw);
    if (!cw) return;
    cw->pc = data;
    cw->destroy.notify = constraint_gone;
    wl_signal_add(&cw->pc->events.destroy, &cw->destroy);
}

static void on_motion(struct wl_listener *l, void *data)
{
    (void)l;
    struct wlr_pointer_motion_event *ev = data;
    wlr_relative_pointer_manager_v1_send_relative_motion(relptr, seat, (uint64_t)ev->time_msec * 1000,
                                                         ev->delta_x, ev->delta_y, ev->unaccel_dx, ev->unaccel_dy);
    struct wlr_surface *ps = seat->pointer_state.focused_surface;
    struct wlr_pointer_constraint_v1 *pc = ps ? wlr_pointer_constraints_v1_constraint_for_surface(constraints, ps, seat) : NULL;
    Window *f = wm_focused();
    if (pc && (!f || f->ops != &client_ops || !f->state || ((Client *)f->state)->top->base->surface != wlr_surface_get_root_surface(ps))) pc = NULL;
    if (pc != active_pc) {
        if (active_pc) wlr_pointer_constraint_v1_send_deactivated(active_pc);
        active_pc = pc;
        if (pc) wlr_pointer_constraint_v1_send_activated(pc);
    }
    if (pc && pc->type == WLR_POINTER_CONSTRAINT_V1_LOCKED) return;
    wlr_cursor_move(cursor, &ev->pointer->base, ev->delta_x, ev->delta_y);
    push((Event){ .type = EV_MOVE });
}

static void on_motion_abs(struct wl_listener *l, void *data)
{
    (void)l;
    struct wlr_pointer_motion_absolute_event *ev = data;
    wlr_cursor_warp_absolute(cursor, &ev->pointer->base, ev->x, ev->y);
    push((Event){ .type = EV_MOVE });
}

static void on_button(struct wl_listener *l, void *data)
{
    (void)l;
    struct wlr_pointer_button_event *ev = data;
    int b = ev->button == EVDEV_BTN_LEFT ? BTN_LEFT : ev->button == EVDEV_BTN_RIGHT ? BTN_RIGHT
          : ev->button == EVDEV_BTN_MIDDLE ? BTN_MIDDLE : 0;
    push((Event){ .type = EV_BUTTON, .button = b, .down = ev->state == WL_POINTER_BUTTON_STATE_PRESSED, .code = (int)ev->button });
}

static void on_axis(struct wl_listener *l, void *data)
{
    (void)l;
    struct wlr_pointer_axis_event *ev = data;
    if (ev->orientation != WL_POINTER_AXIS_VERTICAL_SCROLL || ev->delta == 0) return;
    push((Event){ .type = EV_WHEEL, .wheel = ev->delta < 0 ? 1 : -1 });
}

static void on_set_selection(struct wl_listener *l, void *data)
{
    (void)l;
    struct wlr_seat_request_set_selection_event *ev = data;
    wlr_seat_set_selection(seat, ev->source, ev->serial);
}

static void on_set_primary(struct wl_listener *l, void *data)
{
    (void)l;
    struct wlr_seat_request_set_primary_selection_event *ev = data;
    wlr_seat_set_primary_selection(seat, ev->source, ev->serial);
}

void plat_spawn(const char *cmd)
{
    pid_t p = fork();
    if (p == 0) {
        setsid();
        signal(SIGCHLD, SIG_DFL);
        signal(SIGPIPE, SIG_DFL);
        execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
        _exit(127);
    }
    if (p < 0) notify("Could not start", cmd);
}

void linux_chromium_launch(void)
{
    char cmd[512];
    snprintf(cmd, sizeof cmd, "exec chromium --ozone-platform=wayland --disable-gpu --in-process-gpu --no-first-run "
             "--no-default-browser-check --password-store=basic %s >/tmp/chromium.log 2>&1",
             getuid() == 0 ? "--no-sandbox" : "");
    plat_spawn(cmd);
    notify("Chromium", "Starting the browser...");
}

void linux_foot_launch(void) { plat_spawn("exec foot >/tmp/foot.log 2>&1"); }

void linux_wine_run(const char *what)
{
    char cmd[1200], q[1024];
    size_t n = 0;
    for (const char *p = what; *p && n + 5 < sizeof q; p++) {
        if (*p == '\'') { memcpy(q + n, "'\\''", 4); n += 4; }
        else q[n++] = *p;
    }
    q[n] = 0;
    snprintf(cmd, sizeof cmd, "exec wine '%s' >>/tmp/wine.log 2>&1", q);
    plat_spawn(cmd);
}

void linux_wine_launch(void)
{
    linux_wine_run("winefile");
    notify("Windows Apps", "Open any .exe to run it. Your home folder is drive Z:.");
}

void linux_winenotepad_launch(void) { linux_wine_run("notepad"); }

void linux_shell_run(const char *cmd)
{
    char full[1200];
    snprintf(full, sizeof full, "exec sh -c '%s' >>/tmp/run.log 2>&1", cmd);
    plat_spawn(full);
}

static void after_frame(void)
{
    Window *f = wm_focused();
    struct wlr_surface *want = NULL;
    if (f && f->ops == &client_ops && !lock_active() && !f->minimized) {
        Client *c = f->state;
        if (c && c->top) want = c->top->base->surface;
    }
    focus_keyboard(want);
    struct wlr_surface *pf = seat->pointer_state.focused_surface;
    if (pf && !seat->pointer_state.button_count) {
        Client *c = client_of(pf);
        if (!c || !c->win || lock_active() || c->win != f || !rect_contains(wm_content(c->win), (int)cursor->x, (int)cursor->y))
            wlr_seat_pointer_notify_clear_focus(seat);
    }
    if (held.type == EV_KEY && !(f && f->raw_keys)) {
        uint64_t t = time_ms();
        if (t - held_since > 450 && t - held_last >= 33) {
            held_last = t;
            push(held);
        }
    }
}

static struct wl_event_source *timer;
static int tick_cb(void *data)
{
    (void)data;
    shell_frame();
    after_frame();
    wl_event_source_timer_update(timer, 8);
    return 0;
}

int main(void)
{
    wlr_log_init(getenv("KINGOLO_DEBUG") ? WLR_DEBUG : WLR_ERROR, NULL);
    signal(SIGCHLD, SIG_IGN);
    signal(SIGPIPE, SIG_IGN);
    plat_boot();
    time_init();
    kprintf("\nKingolo %s on Linux\n", KINGOLO_VERSION);

    dpy = wl_display_create();
    loop = wl_display_get_event_loop(dpy);
    backend = wlr_backend_autocreate(loop, NULL);
    if (!backend) panic("no display backend (is seatd running?)");
    renderer = wlr_renderer_autocreate(backend);
    if (!renderer) panic("no renderer");
    wlr_renderer_init_wl_display(renderer, dpy);
    allocator = wlr_allocator_autocreate(backend, renderer);
    if (!allocator) panic("no allocator");

    struct wlr_compositor *comp = wlr_compositor_create(dpy, 6, renderer);
    l_new_surface.notify = on_new_surface;
    wl_signal_add(&comp->events.new_surface, &l_new_surface);
    wlr_subcompositor_create(dpy);
    wlr_data_device_manager_create(dpy);
    wlr_primary_selection_v1_device_manager_create(dpy);
    wlr_viewporter_create(dpy);

    layout = wlr_output_layout_create(dpy);
    wlr_xdg_output_manager_v1_create(dpy, layout);
    l_new_output.notify = on_new_output;
    wl_signal_add(&backend->events.new_output, &l_new_output);

    xdg_shell = wlr_xdg_shell_create(dpy, 6);
    l_new_toplevel.notify = on_new_toplevel;
    wl_signal_add(&xdg_shell->events.new_toplevel, &l_new_toplevel);
    l_new_popup.notify = on_new_popup;
    wl_signal_add(&xdg_shell->events.new_popup, &l_new_popup);
    struct wlr_xdg_decoration_manager_v1 *deco = wlr_xdg_decoration_manager_v1_create(dpy);
    l_new_deco.notify = on_new_deco;
    wl_signal_add(&deco->events.new_toplevel_decoration, &l_new_deco);

    relptr = wlr_relative_pointer_manager_v1_create(dpy);
    constraints = wlr_pointer_constraints_v1_create(dpy);
    l_new_constraint.notify = on_new_constraint;
    wl_signal_add(&constraints->events.new_constraint, &l_new_constraint);

    cursor = wlr_cursor_create();
    wlr_cursor_attach_output_layout(cursor, layout);
    l_motion.notify = on_motion;
    wl_signal_add(&cursor->events.motion, &l_motion);
    l_motion_abs.notify = on_motion_abs;
    wl_signal_add(&cursor->events.motion_absolute, &l_motion_abs);
    l_button.notify = on_button;
    wl_signal_add(&cursor->events.button, &l_button);
    l_axis.notify = on_axis;
    wl_signal_add(&cursor->events.axis, &l_axis);
    l_new_input.notify = on_new_input;
    wl_signal_add(&backend->events.new_input, &l_new_input);

    seat = wlr_seat_create(dpy, "seat0");
    l_set_selection.notify = on_set_selection;
    wl_signal_add(&seat->events.request_set_selection, &l_set_selection);
    l_set_primary.notify = on_set_primary;
    wl_signal_add(&seat->events.request_set_primary_selection, &l_set_primary);

    const char *sock = wl_display_add_socket_auto(dpy);
    if (!sock) panic("cannot create the Wayland socket");
    if (!wlr_backend_start(backend)) panic("cannot start the display backend");
    if (!out) panic("no screen found");
    setenv("WAYLAND_DISPLAY", sock, 1);
    unsetenv("DISPLAY");

    screen = canvas_new(out->width, out->height);
    wlr_buffer_init(&canvas_buf, &canvas_impl, screen.w, screen.h);
    wlr_cursor_warp(cursor, NULL, screen.w / 2.0, screen.h / 2.0);
    kprintf("wayland: clients connect to %s\n", sock);

    sensors_init();
    net_init();
    vfs_init();
    ready = 1;
    shell_init();
    timer = wl_event_loop_add_timer(loop, tick_cb, NULL);
    wl_event_source_timer_update(timer, 8);
    wl_display_run(dpy);
    wl_display_destroy_clients(dpy);
    wl_display_destroy(dpy);
    return 0;
}
