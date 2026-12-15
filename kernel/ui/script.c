#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "kernel.h"
#include "rook.h"
#include "ui/ui.h"
#include "sec/sec.h"

static int trusted;
#include "fs/vfs.h"
#include "mm/mm.h"
#include "drv/rtc.h"

double rook_platform_ms(void) { return time_msf(); }

static RookVM *vm;
static int ncb;

#define MAX_BINDS 48
#define MAX_TIMERS 32
#define MAX_WIDGETS 6
static struct { int mods, key, cb; } binds[MAX_BINDS];
static int nbinds;
static struct { double every, next; int cb; } timers[MAX_TIMERS];
static int ntimers;
static struct { char title[48]; char text[160]; int cb; } widgets[MAX_WIDGETS];
static int nwidgets;
static double next_widget_refresh;

static void (*sink)(const char *, size_t, void *);
static void *sink_ud;

void script_set_sink(void (*s)(const char *, size_t, void *), void *ud)
{
    sink = s;
    sink_ud = ud;
}

static void writer(const char *data, size_t len, void *ud)
{
    if (sink) sink(data, len, sink_ud);
    else kprintf("%.*s", (int)len, data);
}

static int keep(RookValue fn)
{
    char name[24];
    snprintf(name, sizeof name, "__cb%d", ncb);
    rook_set_global(vm, name, fn);
    return ncb++;
}

static int call_cb(int cb, int argc, RookValue *argv, RookValue *out)
{
    char name[24];
    snprintf(name, sizeof name, "__cb%d", cb);
    RookValue r;
    int st = rook_call(vm, rook_get_global(vm, name), argc, argv, out ? out : &r);
    if (st != 0) notify("Script error", rook_error(vm));
    return st;
}

static const char *arg_str(RookVM *v, RookValue *argv, int i, const char *fn)
{
    const char *s = rook_cstring(argv[i]);
    if (!s) rook_raise(v, "%s: argument %d must be a string", fn, i + 1);
    return s;
}

static double arg_num(RookVM *v, RookValue *argv, int i, const char *fn)
{
    if (argv[i].type != ROOK_NUM) rook_raise(v, "%s: argument %d must be a number", fn, i + 1);
    return argv[i].as.number;
}

static int truthy(RookValue v) { return !(v.type == ROOK_NIL || (v.type == ROOK_BOOL && !v.as.boolean)); }

static RookValue n_theme(RookVM *v, int argc, RookValue *argv)
{
    const char *k = arg_str(v, argv, 0, "theme");
    Theme *t = &g_theme;
    RookValue val = argv[1];
    const char *s = rook_cstring(val);
    double n = val.type == ROOK_NUM ? val.as.number : 0;
    int wall = 0;
#define COLOR(field) do { if (!s) rook_raise(v, "theme(\"%s\"): expected \"#rrggbb\"", k); t->field = color_hex(s, t->field); } while (0)
    if (!strcmp(k, "accent")) { COLOR(accent); wall = 1; }
    else if (!strcmp(k, "accent2")) COLOR(accent2);
    else if (!strcmp(k, "text")) COLOR(text);
    else if (!strcmp(k, "subtext")) COLOR(subtext);
    else if (!strcmp(k, "panel")) COLOR(panel);
    else if (!strcmp(k, "transparency")) t->panel_alpha = 1.0f - (float)CLAMP(n, 0.0, 1.0);
    else if (!strcmp(k, "radius")) t->radius = (int)CLAMP(n, 0, 32);
    else if (!strcmp(k, "blur")) { t->blur = (int)CLAMP(n, 0, 60); wall = 1; }
    else if (!strcmp(k, "wallpaper")) {
        if (!s) rook_raise(v, "theme(\"wallpaper\"): expected a style name or an image path");
        if (s[0] == '/') wall_set(&t->wall, "image", s, 0, 0);
        else wall_set(&t->wall, "style", s, 0, 0);
        wall = 1;
    }
    else if (!strcmp(k, "seed")) { t->wall.seed = (unsigned)n; wall = 1; }
    else if (!strncmp(k, "wall.", 5)) {
        if (wall_set(&t->wall, k + 5, s, n, truthy(val)) != 0) rook_raise(v, "theme: unknown wallpaper key \"%s\"", k);
        wall = 1;
    }
    else if (!strcmp(k, "dock")) {
        if (!s) rook_raise(v, "theme(\"dock\"): expected \"bottom\", \"left\" or \"right\"");
        t->dock_position = !strcmp(s, "left") ? 1 : !strcmp(s, "right") ? 2 : 0;
    }
    else if (!strcmp(k, "dock_size")) t->dock_icon = (int)CLAMP(n, 28, 80);
    else if (!strcmp(k, "icons")) t->show_icons = truthy(val);
    else if (!strcmp(k, "perf")) t->show_perf = truthy(val);
    else if (!strcmp(k, "clock24")) t->clock_24h = truthy(val);
    else if (!strcmp(k, "seconds")) t->show_seconds = truthy(val);
    else if (!strcmp(k, "animations")) t->animations = truthy(val);
    else if (!strcmp(k, "brightness")) t->brightness = (int)CLAMP(n, 20, 100);
    else if (!strcmp(k, "night_light")) t->night_light = truthy(val);
    else if (!strcmp(k, "focus")) t->focus_mode = truthy(val);
    else if (!strcmp(k, "lock_minutes")) t->lock_minutes = (int)CLAMP(n, 0, 240);
    else if (!strcmp(k, "lock_record")) {
        if (!trusted) rook_raise(v, "theme(\"lock_record\"): only Settings can change the password");
        password_load_record(s);
    }
    else if (!strcmp(k, "user")) { if (s) snprintf(t->user, sizeof t->user, "%s", s); }
    else if (!strcmp(k, "tagline")) { if (s) snprintf(t->tagline, sizeof t->tagline, "%s", s); }
    else if (!strcmp(k, "preset")) {
        if (!s || theme_preset(s) != 0) rook_raise(v, "theme(\"preset\"): try \"glass\", \"liquid\", \"crystal\", \"kingolo\", \"classic\" or \"minimal\"");
        wall = 1;
    }
    else {
        char err[128];
        int r = theme_knob_set(k, s, n, truthy(val), err, sizeof err);
        if (r < 0) rook_raise(v, "%s", err);
        if (r == 0) rook_raise(v, "theme: unknown key \"%s\"", k);
    }
#undef COLOR
    if (wall) shell_wallpaper_changed();
    ui_damage_all();
    return rook_nil();
}

static RookValue n_pin(RookVM *v, int argc, RookValue *argv)
{
    const char *id = arg_str(v, argv, 0, "pin");
    if (!app_find(id)) rook_raise(v, "pin: no app called \"%s\"", id);
    pin_app(id);
    return rook_nil();
}

static RookValue n_unpin(RookVM *v, int argc, RookValue *argv)
{
    unpin_app(arg_str(v, argv, 0, "unpin"));
    return rook_nil();
}

static RookValue n_unpin_all(RookVM *v, int argc, RookValue *argv)
{
    g_npinned = 0;
    ui_damage_all();
    return rook_nil();
}

static RookValue n_open(RookVM *v, int argc, RookValue *argv)
{
    return rook_bool(app_launch(arg_str(v, argv, 0, "open")) == 0);
}

static RookValue n_notify(RookVM *v, int argc, RookValue *argv)
{
    const char *t = arg_str(v, argv, 0, "notify");
    const char *b = argc > 1 ? rook_cstring(argv[1]) : "";
    notify(t, b ? b : "");
    return rook_nil();
}

static int parse_combo(const char *s, int *mods, int *key)
{
    *mods = 0;
    *key = 0;
    char buf[64];
    snprintf(buf, sizeof buf, "%s", s);
    for (char *p = buf; *p; p++) *p = (char)tolower((unsigned char)*p);
    char *tok = buf;
    while (tok && *tok) {
        char *plus = strchr(tok, '+');
        if (plus) *plus = 0;
        if (!strcmp(tok, "ctrl")) *mods |= MOD_CTRL;
        else if (!strcmp(tok, "alt")) *mods |= MOD_ALT;
        else if (!strcmp(tok, "shift")) *mods |= MOD_SHIFT;
        else if (!strcmp(tok, "super") || !strcmp(tok, "win")) *mods |= MOD_SUPER;
        else if (tok[0] == 'f' && tok[1] >= '1' && tok[1] <= '9') *key = KEY_F1 + atoi(tok + 1) - 1;
        else if (!strcmp(tok, "space")) *key = ' ';
        else if (!strcmp(tok, "enter")) *key = KEY_ENTER;
        else if (!strcmp(tok, "tab")) *key = KEY_TAB;
        else if (!strcmp(tok, "esc")) *key = KEY_ESC;
        else if (!strcmp(tok, "up")) *key = KEY_UP;
        else if (!strcmp(tok, "down")) *key = KEY_DOWN;
        else if (!strcmp(tok, "left")) *key = KEY_LEFT;
        else if (!strcmp(tok, "right")) *key = KEY_RIGHT;
        else if (strlen(tok) == 1) *key = tok[0];
        else return -1;
        tok = plus ? plus + 1 : NULL;
    }
    return *key ? 0 : -1;
}

static RookValue n_bind(RookVM *v, int argc, RookValue *argv)
{
    const char *combo = arg_str(v, argv, 0, "bind");
    int mods, key;
    if (parse_combo(combo, &mods, &key) != 0) rook_raise(v, "bind: can't read key combo \"%s\"", combo);
    if (nbinds == MAX_BINDS) rook_raise(v, "bind: too many bindings");
    binds[nbinds].mods = mods;
    binds[nbinds].key = key;
    binds[nbinds].cb = keep(argv[1]);
    nbinds++;
    return rook_nil();
}

static RookValue n_every(RookVM *v, int argc, RookValue *argv)
{
    double ms = arg_num(v, argv, 0, "every");
    if (ms < 16) ms = 16;
    if (ntimers == MAX_TIMERS) rook_raise(v, "every: too many timers");
    timers[ntimers].every = ms;
    timers[ntimers].next = time_msf() + ms;
    timers[ntimers].cb = keep(argv[1]);
    ntimers++;
    return rook_num(ntimers - 1);
}

static RookValue n_widget(RookVM *v, int argc, RookValue *argv)
{
    const char *title = arg_str(v, argv, 0, "widget");
    if (nwidgets == MAX_WIDGETS) rook_raise(v, "widget: at most %d widgets", MAX_WIDGETS);
    snprintf(widgets[nwidgets].title, sizeof widgets[nwidgets].title, "%s", title);
    widgets[nwidgets].text[0] = 0;
    widgets[nwidgets].cb = keep(argv[1]);
    nwidgets++;
    next_widget_refresh = 0;
    ui_damage_all();
    return rook_nil();
}

static RookValue n_read(RookVM *v, int argc, RookValue *argv)
{
    size_t len;
    char *d = vfs_read(arg_str(v, argv, 0, "read"), &len);
    if (!d) return rook_nil();
    RookValue s = rook_string(v, d, len);
    free(d);
    return s;
}

static RookValue n_write(RookVM *v, int argc, RookValue *argv)
{
    const char *path = arg_str(v, argv, 0, "write");
    const char *data = arg_str(v, argv, 1, "write");
    return rook_bool(vfs_write(path, data, strlen(data)) == 0);
}

static RookValue n_ls(RookVM *v, int argc, RookValue *argv)
{
    VNode *items[256];
    int n = vfs_list(argc ? arg_str(v, argv, 0, "ls") : "/", items, 256);
    if (n < 0) return rook_nil();
    char buf[4096];
    size_t o = 0;
    for (int i = 0; i < n && o < sizeof buf - 70; i++)
        o += (size_t)snprintf(buf + o, sizeof buf - o, "%s%s%s", i ? "\n" : "", vfs_name(items[i]), vfs_is_dir(items[i]) ? "/" : "");
    return rook_string(v, buf, o);
}

static RookValue n_uptime(RookVM *v, int argc, RookValue *argv) { return rook_num(time_msf() / 1000.0); }
static RookValue n_cpu(RookVM *v, int argc, RookValue *argv) { return rook_num(cpu_load() * 100.0); }
static RookValue n_mem(RookVM *v, int argc, RookValue *argv)
{
    HeapStats h = heap_stats();
    return rook_num((double)h.used);
}
static RookValue n_screen_w(RookVM *v, int argc, RookValue *argv) { return rook_num(screen_w()); }
static RookValue n_screen_h(RookVM *v, int argc, RookValue *argv) { return rook_num(screen_h()); }
static RookValue n_clock(RookVM *v, int argc, RookValue *argv)
{
    DateTime t;
    rtc_read(&t);
    char buf[32];
    int n = snprintf(buf, sizeof buf, "%02d:%02d:%02d", t.hour, t.min, t.sec);
    return rook_string(v, buf, (size_t)n);
}
static RookValue n_hour(RookVM *v, int argc, RookValue *argv)
{
    DateTime t;
    rtc_read(&t);
    return rook_num(t.hour);
}
static RookValue n_reload(RookVM *v, int argc, RookValue *argv)
{
    rook_set_global(v, "__reload", rook_bool(1));
    return rook_nil();
}
static RookValue n_windows(RookVM *v, int argc, RookValue *argv) { return rook_num(wm_count()); }

static void register_api(void)
{
    rook_set_writer(vm, writer, NULL);
    rook_define(vm, "theme", n_theme, 2);
    rook_define(vm, "pin", n_pin, 1);
    rook_define(vm, "unpin", n_unpin, 1);
    rook_define(vm, "unpin_all", n_unpin_all, 0);
    rook_define(vm, "open", n_open, 1);
    rook_define(vm, "notify", n_notify, -1);
    rook_define(vm, "bind", n_bind, 2);
    rook_define(vm, "every", n_every, 2);
    rook_define(vm, "widget", n_widget, 2);
    rook_define(vm, "read", n_read, 1);
    rook_define(vm, "write", n_write, 2);
    rook_define(vm, "ls", n_ls, -1);
    rook_define(vm, "uptime", n_uptime, 0);
    rook_define(vm, "cpu", n_cpu, 0);
    rook_define(vm, "mem", n_mem, 0);
    rook_define(vm, "screen_w", n_screen_w, 0);
    rook_define(vm, "screen_h", n_screen_h, 0);
    rook_define(vm, "now", n_clock, 0);
    rook_define(vm, "hour", n_hour, 0);
    rook_define(vm, "reload", n_reload, 0);
    rook_define(vm, "windows", n_windows, 0);
}

static void reset_state(void)
{
    nbinds = ntimers = nwidgets = ncb = 0;
}

void script_init(void)
{
    vm = rook_new();
    reset_state();
    register_api();
}

int script_run_file(const char *path)
{
    size_t len;
    char *src = vfs_read(path, &len);
    if (!src) {
        kprintf("script: %s not found\n", path);
        return -1;
    }
    double t0 = time_msf();
    trusted = !strcmp(path, "/config/saved.rk");
    int st = rook_run(vm, src, path);
    trusted = 0;
    free(src);
    if (st != 0) {
        kprintf("script: %s\n", rook_error(vm));
        notify("Config error", rook_error(vm));
        return -1;
    }
    kprintf("script: ran %s in %.1f ms (%d binds, %d timers, %d widgets)\n", path, time_msf() - t0, nbinds, ntimers, nwidgets);
    return 0;
}

void script_reload(void)
{
    rook_free(vm);
    theme_defaults();
    g_npinned = 0;
    script_init();
    script_run_file("/config/shell.rk");
    if (vfs_lookup("/config/saved.rk")) script_run_file("/config/saved.rk");
    theme_mark_saved();
    shell_wallpaper_changed();
    ui_damage_all();
    notify("Config reloaded", "/config/shell.rk");
}

typedef struct { char *out; int cap, len; } Capture;
static void capture(const char *d, size_t n, void *ud)
{
    Capture *c = ud;
    for (size_t i = 0; i < n && c->len < c->cap - 1; i++) c->out[c->len++] = d[i];
    c->out[c->len] = 0;
}

int script_eval(const char *src, char *out, int cap)
{
    Capture c = { out, cap, 0 };
    out[0] = 0;
    void (*old)(const char *, size_t, void *) = sink;
    void *old_ud = sink_ud;
    if (!old) script_set_sink(capture, &c);
    int st = rook_run(vm, src, "<terminal>");
    if (!old) script_set_sink(NULL, NULL);
    else script_set_sink(old, old_ud);
    if (st != 0) {
        snprintf(out, (size_t)cap, "%s", rook_error(vm));
        return -1;
    }
    return 0;
}

int script_key(int mods, int key)
{
    if (key >= 'A' && key <= 'Z') key += 32;
    int m = mods & (MOD_CTRL | MOD_ALT | MOD_SUPER | MOD_SHIFT);
    for (int i = 0; i < nbinds; i++) {
        int bm = binds[i].mods;
        int cmp = (bm & MOD_SHIFT) ? m : (m & ~MOD_SHIFT);
        if (binds[i].key == key && bm == cmp) {
            call_cb(binds[i].cb, 0, NULL, NULL);
            return 1;
        }
    }
    return 0;
}

void script_tick(void)
{
    double now = time_msf();
    for (int i = 0; i < ntimers; i++)
        if (now >= timers[i].next) {
            timers[i].next = now + timers[i].every;
            if (call_cb(timers[i].cb, 0, NULL, NULL) != 0) timers[i].next = now + 1e12;
        }
    if (nwidgets && now >= next_widget_refresh) {
        next_widget_refresh = now + 1000;
        for (int i = 0; i < nwidgets; i++) {
            RookValue r;
            if (call_cb(widgets[i].cb, 0, NULL, &r) == 0) {
                const char *s = rook_cstring(r);
                char num[32];
                if (!s && r.type == ROOK_NUM) {
                    snprintf(num, sizeof num, "%g", r.as.number);
                    s = num;
                }
                if (s && strcmp(s, widgets[i].text) != 0) {
                    snprintf(widgets[i].text, sizeof widgets[i].text, "%s", s);
                    ui_damage_all();
                }
            }
        }
    }
    RookValue rl = rook_get_global(vm, "__reload");
    if (rl.type == ROOK_BOOL && rl.as.boolean) script_reload();
}

int script_widget_count(void) { return nwidgets; }
const char *script_widget_title(int i) { return widgets[i].title; }
const char *script_widget_text(int i) { return widgets[i].text; }
