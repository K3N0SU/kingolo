#ifndef UI_H
#define UI_H
#include "gfx/gfx.h"
#include "drv/input.h"
#include "gfx/wallpaper.h"

typedef struct {
    Color accent, accent2;
    Color text, subtext;
    Color panel;
    float panel_alpha;
    int radius;
    int blur;
    WallParams wall;
    int dock_position;
    int dock_icon;
    int show_icons, show_perf, clock_24h, show_seconds, animations;
    int brightness;
    int night_light;
    int focus_mode;
    char user[32], tagline[64];
    int lock_minutes;
    char lock_record[160];
    int material;
    float refraction, bevel, chroma, specular, light_angle, frost, saturation, border, shadow;
    int buttons;
    int title_center;
    int bar_style;
    int bar_search, bar_app;
    int dock_style;
    float magnify;
    int dock_indicator;
} Theme;

enum { K_FLOAT, K_INT, K_BOOL, K_ENUM };
typedef struct {
    const char *key, *label;
    int kind;
    unsigned off;
    float lo, hi;
    const char *opts;
    int page;
} Knob;
int theme_knob_count(void);
const Knob *theme_knob(int i);
float theme_knob_get(int i);
void theme_knob_put(int i, float v);
int theme_knob_nopts(int i);
const char *theme_knob_opt(int i, int k, char *buf, int cap);
int theme_knob_set(const char *key, const char *s, double n, int truthy, char *err, int cap);
extern const char *const theme_presets[];
extern const char *const theme_preset_names[];
extern const int theme_npresets;
extern int theme_current_preset;
int theme_preset(const char *name);

extern Theme g_theme;
void theme_defaults(void);

int lock_active(void);
void lock_engage(void);
void lock_draw(Canvas *c);
void lock_key(const Event *e);
void lock_tick(uint64_t last_input);
void theme_autosave(void);
void theme_mark_saved(void);
void theme_reset_saved(void);
Color theme_panel_tint(void);

typedef struct {
    const char *id;
    const char *name;
    const char *desc;
    void (*launch)(void);
} AppDef;

const AppDef *app_find(const char *id);
const AppDef *app_at(int i);
int app_count(void);
int app_launch(const char *id);

#define MAX_PINNED 16
extern char g_pinned[MAX_PINNED][16];
extern int g_npinned;
void pin_app(const char *id);
void unpin_app(const char *id);

typedef struct Window Window;
typedef struct {
    void (*draw)(Window *w, Canvas *c, Rect content);
    void (*event)(Window *w, const Event *e, int lx, int ly);
    void (*tick)(Window *w);
    void (*close)(Window *w);
} WindowOps;

struct Window {
    int id;
    Rect r;
    Rect saved;
    char title[64];
    char app[16];
    const WindowOps *ops;
    void *state;
    int minimized, maximized;
    int min_w, min_h;
    int raw_keys;
    int snapped;
    int frameless;
    int desk;
};

#define TITLE_H 42
Window *wm_open(const char *title, const char *app, int w, int h, const WindowOps *ops, void *state);
void wm_close(Window *w);
#define WM_DESKS 4
int wm_desk(void);
void wm_set_desk(int d);
void wm_move_to_desk(Window *w, int d);
int wm_desk_windows(int d);
void wm_focus(Window *w);
Window *wm_focused(void);
Window *wm_find_app(const char *app);
int wm_count(void);
Window *wm_at(int i);
Rect wm_content(const Window *w);
void wm_damage_window(const Window *w);
void wm_draw(Canvas *c);
int wm_event(const Event *e);
void wm_tick(void);
void wm_toggle_minimize(Window *w);
void wm_toggle_maximize(Window *w);
Rect wm_work_area(void);
void wm_snap(Window *w, int side);
int wm_show_desktop(void);
void wm_begin_move(Window *w, int px, int py);
void wm_begin_resize(Window *w, int px, int py);

void shell_run(void) __attribute__((noreturn));
void shell_init(void);
void shell_frame(void);
int shell_bench(char *out, int n);
void ui_damage(Rect r);
void ui_damage_all(void);
void notify(const char *title, const char *body);
void shell_wallpaper_changed(void);
void shell_open_search(void);
void shell_toggle_start(void);
void shell_toggle_cc(void);
int screen_w(void);
int screen_h(void);
int desktop_w(void);
int desktop_h(void);
int shell_screens(Rect *out, int max);
int shell_screen_index(int x, int y);
Rect shell_screen_at(int x, int y);
Rect wm_work_area_at(int x, int y);
const Canvas *shell_backdrop(void);
const Canvas *shell_backdrop_sharp(void);

void icon_draw(Canvas *c, const char *id, Rect r);
void ui_glass(Canvas *c, Rect r, float radius, Color tint);
void ui_panel(Canvas *c, Rect r, float radius);
void ui_button(Canvas *c, Rect r, const char *label, int primary, int hot);
void ui_toggle(Canvas *c, Rect r, int on);
void ui_slider(Canvas *c, Rect r, float t);
void ui_textfield(Canvas *c, Rect r, const char *text, int focused, const char *placeholder);
int ui_hit(Rect r, int x, int y);

void script_init(void);
int script_run_file(const char *path);
int script_eval(const char *src, char *out, int cap);
void script_tick(void);
int script_key(int mods, int key);
int script_widget_count(void);
const char *script_widget_title(int i);
const char *script_widget_text(int i);
void script_reload(void);

void script_set_sink(void (*sink)(const char *, size_t, void *), void *ud);

#endif
