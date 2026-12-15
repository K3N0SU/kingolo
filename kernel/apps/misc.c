#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "kernel.h"
#include "arch/cpu.h"
#include "arch/io.h"
#include "ui/ui.h"
#include "sec/sec.h"
#include "drv/sensors.h"
#include "mm/mm.h"
#include "fs/vfs.h"

#define MH 120
typedef struct { float cpu[MH], heap[MH]; double next; } Monitor;

static void mon_draw(Window *w, Canvas *c, Rect r)
{
    Monitor *m = w->state;
    HeapStats h = heap_stats();
    char buf[96];
    int x = r.x + 24, y = r.y + 20;
    Rect g1 = rect(x, y + 30, r.w - 48, 120), g2 = rect(x, y + 200, r.w - 48, 90);
    snprintf(buf, sizeof buf, "CPU  %d%%", (int)(m->cpu[MH - 1] * 100 + .5f));
    gfx_text(c, &font_semi16, x, y + 18, buf, g_theme.text);
    gfx_rrect(c, g1, 10, RGBA(0, 0, 0, 60));
    for (int i = 1; i < MH; i++) {
        float x0 = g1.x + (i - 1) * (float)g1.w / (MH - 1), x1 = g1.x + i * (float)g1.w / (MH - 1);
        float y1 = g1.y + g1.h - m->cpu[i] * (g1.h - 8) - 4;
        gfx_fill(c, rect((int)x0, (int)y1, (int)(x1 - x0) + 1, g1.y + g1.h - (int)y1 - 2), color_alpha(g_theme.accent, .22f));
        gfx_line(c, x0, g1.y + g1.h - m->cpu[i - 1] * (g1.h - 8) - 4, x1, y1, 1.8f, g_theme.accent);
    }
    snprintf(buf, sizeof buf, "Heap  %zu KB of %zu KB", h.used / 1024, h.reserved / 1024);
    gfx_text(c, &font_semi16, x, y + 188, buf, g_theme.text);
    gfx_rrect(c, g2, 10, RGBA(0, 0, 0, 60));
    for (int i = 1; i < MH; i++) {
        float x0 = g2.x + (i - 1) * (float)g2.w / (MH - 1), x1 = g2.x + i * (float)g2.w / (MH - 1);
        gfx_line(c, x0, g2.y + g2.h - m->heap[i - 1] * (g2.h - 8) - 4, x1, g2.y + g2.h - m->heap[i] * (g2.h - 8) - 4, 1.8f, RGB(56, 189, 248));
    }
    int ty = g2.y + g2.h + 34;
    uint64_t s = time_ms() / 1000;
    const char *k[] = { "Uptime", "TSC", "Timer IRQs", "Keyboard IRQs", "Mouse IRQs", "Physical free", "Allocations", "Windows", "Files",
                        "CPU temperature", "Threads", "Memory protection" };
    char v[12][48];
    snprintf(v[0], 48, "%llu:%02llu:%02llu", s / 3600, s / 60 % 60, s % 60);
    snprintf(v[1], 48, "%llu MHz", (unsigned long long)(tsc_hz() / 1000000));
    snprintf(v[2], 48, "%llu", (unsigned long long)irq_count(0));
    snprintf(v[3], 48, "%llu", (unsigned long long)irq_count(1));
    snprintf(v[4], 48, "%llu", (unsigned long long)irq_count(12));
    snprintf(v[5], 48, "%llu MB", (unsigned long long)(pmm_free_bytes() >> 20));
    snprintf(v[6], 48, "%zu live", h.allocs - h.frees);
    snprintf(v[7], 48, "%d", wm_count());
    snprintf(v[8], 48, "%zu KB", vfs_total_bytes() / 1024);
    float tc = sensors_cpu_temp();
    if (tc >= 0) snprintf(v[9], 48, "%d C", (int)(tc + .5f));
    else snprintf(v[9], 48, "%s", sensors_virtual() ? "hidden by VM" : "no sensor");
    snprintf(v[10], 48, "%d", sensors_threads());
    snprintf(v[11], 48, "%s", hardening()->wx ? "W^X, NX, WP" : hardening()->wp ? "WP only" : "off");
    gfx_text(c, &font_ui12, x, ty - 14, sensors_cpu_model(), g_theme.subtext);
    ty += 8;
    for (int i = 0; i < 12; i++) {
        int col = i % 3, row = i / 3;
        int cx = x + col * ((r.w - 48) / 3);
        gfx_text(c, &font_ui12, cx, ty + row * 46, k[i], g_theme.subtext);
        gfx_text(c, &font_semi14, cx, ty + row * 46 + 20, v[i], g_theme.text);
    }
}

static void mon_tick(Window *w)
{
    Monitor *m = w->state;
    double now = time_msf();
    if (now < m->next) return;
    m->next = now + 500;
    memmove(m->cpu, m->cpu + 1, sizeof(float) * (MH - 1));
    memmove(m->heap, m->heap + 1, sizeof(float) * (MH - 1));
    HeapStats h = heap_stats();
    m->cpu[MH - 1] = (float)CLAMP(cpu_load(), 0.0, 1.0);
    m->heap[MH - 1] = h.reserved ? (float)h.used / h.reserved : 0;
    wm_damage_window(w);
}

static void free_state(Window *w) { free(w->state); }
static const WindowOps mon_ops = { mon_draw, NULL, mon_tick, free_state };

static void monitor_launch(void)
{
    Monitor *m = calloc(1, sizeof *m);
    if (!m) return;
    Window *w = wm_open("Monitor", "monitor", 700, 640, &mon_ops, m);
    if (!w) { free(m); return; }
    wm_focus(w);
}

#define GW 28
#define GH 20
typedef struct {
    int x[GW * GH], y[GW * GH], len;
    int dx, dy, ndx, ndy;
    int fx, fy, score, best, dead, paused;
    double next;
    uint32_t rng;
} Snake;

static uint32_t srnd(Snake *s) { s->rng ^= s->rng << 13; s->rng ^= s->rng >> 17; s->rng ^= s->rng << 5; return s->rng; }

static void place_food(Snake *s)
{
    for (int tries = 0; tries < 1000; tries++) {
        s->fx = (int)(srnd(s) % GW);
        s->fy = (int)(srnd(s) % GH);
        int hit = 0;
        for (int i = 0; i < s->len; i++) if (s->x[i] == s->fx && s->y[i] == s->fy) hit = 1;
        if (!hit) return;
    }
}

static void snake_reset(Snake *s)
{
    s->len = 4;
    for (int i = 0; i < 4; i++) { s->x[i] = 8 - i; s->y[i] = GH / 2; }
    s->dx = s->ndx = 1;
    s->dy = s->ndy = 0;
    s->score = 0;
    s->dead = 0;
    place_food(s);
}

static void snake_draw(Window *w, Canvas *c, Rect r)
{
    Snake *s = w->state;
    int cell = MIN((r.w - 40) / GW, (r.h - 80) / GH);
    int ox = r.x + (r.w - cell * GW) / 2, oy = r.y + 56;
    char buf[64];
    snprintf(buf, sizeof buf, "Score %d", s->score);
    gfx_text(c, &font_semi16, ox, r.y + 36, buf, g_theme.text);
    snprintf(buf, sizeof buf, "Best %d", s->best);
    gfx_text(c, &font_ui14, ox + cell * GW - text_width(&font_ui14, buf), r.y + 36, buf, g_theme.subtext);
    gfx_rrect(c, rect(ox - 4, oy - 4, cell * GW + 8, cell * GH + 8), 12, RGBA(0, 0, 0, 80));
    gfx_circle(c, ox + s->fx * cell + cell / 2.f, oy + s->fy * cell + cell / 2.f, cell * .36f, RGB(251, 113, 133));
    for (int i = s->len - 1; i >= 0; i--) {
        float t = (float)i / s->len;
        Color col = color_lerp(color_lerp(g_theme.accent, RGB(255, 255, 255), .25f), g_theme.accent2, t);
        gfx_rrect(c, rect(ox + s->x[i] * cell + 1, oy + s->y[i] * cell + 1, cell - 2, cell - 2), cell * .3f, col);
    }
    if (s->dead || s->paused) {
        Rect b = rect(ox + cell * GW / 2 - 150, oy + cell * GH / 2 - 44, 300, 88);
        ui_panel(c, b, 14);
        gfx_text_center(c, &font_semi16, rect(b.x, b.y + 10, b.w, 34), s->dead ? "Game over" : "Paused", g_theme.text);
        gfx_text_center(c, &font_ui13, rect(b.x, b.y + 44, b.w, 30), "Space to play, arrows or WASD to steer", g_theme.subtext);
    }
}

static void snake_event(Window *w, const Event *e, int lx, int ly)
{
    Snake *s = w->state;
    if (e->type != EV_KEY || !e->down) return;
    int k = e->key;
    if ((k == KEY_UP || k == 'w') && s->dy == 0) { s->ndx = 0; s->ndy = -1; }
    else if ((k == KEY_DOWN || k == 's') && s->dy == 0) { s->ndx = 0; s->ndy = 1; }
    else if ((k == KEY_LEFT || k == 'a') && s->dx == 0) { s->ndx = -1; s->ndy = 0; }
    else if ((k == KEY_RIGHT || k == 'd') && s->dx == 0) { s->ndx = 1; s->ndy = 0; }
    else if (k == ' ') {
        if (s->dead) snake_reset(s);
        else s->paused = !s->paused;
    }
    wm_damage_window(w);
}

static void snake_tick(Window *w)
{
    Snake *s = w->state;
    double now = time_msf();
    if (s->dead || s->paused || now < s->next || w != wm_focused()) return;
    s->next = now + MAX(55, 120 - s->score * 2);
    s->dx = s->ndx;
    s->dy = s->ndy;
    int nx = s->x[0] + s->dx, ny = s->y[0] + s->dy;
    int hit = nx < 0 || ny < 0 || nx >= GW || ny >= GH;
    for (int i = 0; i < s->len - 1 && !hit; i++) if (s->x[i] == nx && s->y[i] == ny) hit = 1;
    if (hit) {
        s->dead = 1;
        if (s->score > s->best) s->best = s->score;
    } else {
        int grow = nx == s->fx && ny == s->fy;
        if (grow && s->len < GW * GH) s->len++;
        for (int i = s->len - 1; i > 0; i--) { s->x[i] = s->x[i - 1]; s->y[i] = s->y[i - 1]; }
        s->x[0] = nx;
        s->y[0] = ny;
        if (grow) { s->score++; place_food(s); }
    }
    Rect cr = wm_content(w);
    ui_damage(cr);
}

static const WindowOps snake_ops = { snake_draw, snake_event, snake_tick, free_state };

static void snake_launch(void)
{
    Snake *s = calloc(1, sizeof *s);
    if (!s) return;
    s->rng = (uint32_t)rdtsc() | 1;
    snake_reset(s);
    s->paused = 1;
    Window *w = wm_open("Snake", "snake", 700, 600, &snake_ops, s);
    if (!w) { free(s); return; }
    wm_focus(w);
}

typedef struct { char expr[96]; char result[96]; int hot; } Calc;
static const char *keys[] = { "C", "(", ")", "/", "7", "8", "9", "*", "4", "5", "6", "-", "1", "2", "3", "+", "0", ".", "<", "=" };

static Rect calc_key(Rect r, int i)
{
    int cols = 4, kw = (r.w - 40 - 3 * 10) / cols, kh = 58;
    return rect(r.x + 20 + (i % cols) * (kw + 10), r.y + 150 + (i / cols) * (kh + 10), kw, kh);
}

static void calc_draw(Window *w, Canvas *c, Rect r)
{
    Calc *k = w->state;
    Rect d = rect(r.x + 20, r.y + 20, r.w - 40, 114);
    gfx_rrect(c, d, 14, RGBA(0, 0, 0, 70));
    gfx_text(c, &font_ui16, d.x + d.w - 18 - text_width(&font_ui16, k->expr), d.y + 38, k->expr, g_theme.subtext);
    const char *res = k->result[0] ? k->result : "0";
    const Font *f = text_width(&font_light48, res) < d.w - 30 ? &font_light48 : &font_semi20;
    gfx_text(c, f, d.x + d.w - 18 - text_width(f, res), d.y + 96, res, g_theme.text);
    for (int i = 0; i < 20; i++) {
        Rect b = calc_key(r, i);
        int op = i % 4 == 3 || i < 3;
        if (i == 19) gfx_rrect_hgrad(c, b, 12, g_theme.accent, g_theme.accent2);
        else gfx_rrect(c, b, 12, op ? RGBA(255, 255, 255, 34) : RGBA(255, 255, 255, 18));
        gfx_text_center(c, &font_semi20, b, keys[i], g_theme.text);
    }
}

static void calc_press(Calc *k, const char *key)
{
    size_t l = strlen(k->expr);
    if (!strcmp(key, "C")) { k->expr[0] = 0; k->result[0] = 0; }
    else if (!strcmp(key, "<")) { if (l) k->expr[l - 1] = 0; }
    else if (!strcmp(key, "=")) {
        if (!l) return;
        char src[128], out[96];
        snprintf(src, sizeof src, "print(%s);", k->expr);
        if (script_eval(src, out, sizeof out) == 0) {
            size_t n = strlen(out);
            while (n && out[n - 1] == '\n') out[--n] = 0;
            snprintf(k->result, sizeof k->result, "%s", out);
        } else {
            snprintf(k->result, sizeof k->result, "Error");
        }
    } else if (l + strlen(key) < sizeof k->expr - 1) {
        strcat(k->expr, key);
    }
}

static void calc_event(Window *w, const Event *e, int lx, int ly)
{
    Calc *k = w->state;
    Rect r = wm_content(w);
    if (e->type == EV_BUTTON && e->down) {
        for (int i = 0; i < 20; i++)
            if (rect_contains(calc_key(r, i), e->x, e->y)) calc_press(k, keys[i]);
    } else if (e->type == EV_KEY && e->down) {
        int ch = e->key;
        if (ch == KEY_ENTER || ch == '=') calc_press(k, "=");
        else if (ch == KEY_BACKSPACE) calc_press(k, "<");
        else if (ch == KEY_ESC) calc_press(k, "C");
        else if (strchr("0123456789.+-*/()%", ch) && ch) {
            char s[2] = { (char)ch, 0 };
            calc_press(k, s);
        }
    }
    wm_damage_window(w);
}

static const WindowOps calc_ops = { calc_draw, calc_event, NULL, free_state };

static void calc_launch(void)
{
    Calc *k = calloc(1, sizeof *k);
    if (!k) return;
    Window *w = wm_open("Calculator", "calc", 380, 560, &calc_ops, k);
    if (!w) { free(k); return; }
    w->min_w = 360;
    w->min_h = 540;
    wm_focus(w);
}

static void about_draw(Window *w, Canvas *c, Rect r)
{
    icon_draw(c, "about", rect(r.x + r.w / 2 - 48, r.y + 34, 96, 96));
    gfx_text_center(c, &font_bold28, rect(r.x, r.y + 146, r.w, 40), "Kingolo", g_theme.text);
    gfx_text_center(c, &font_ui14, rect(r.x, r.y + 184, r.w, 24), "Version " KINGOLO_VERSION " / x86_64 / UEFI", g_theme.subtext);
    char lines[6][96];
    HeapStats h = heap_stats();
    snprintf(lines[0], 96, "Display    %d x %d, 32-bit", screen_w(), screen_h());
    snprintf(lines[1], 96, "Processor  %llu MHz (TSC)", (unsigned long long)(tsc_hz() / 1000000));
    snprintf(lines[2], 96, "Memory     %llu MB usable", (unsigned long long)(g_boot->total_bytes >> 20));
    snprintf(lines[3], 96, "Heap       %zu KB in use", h.used / 1024);
    snprintf(lines[4], 96, "Shell      Rook 0.4.0, /config/shell.rk");
    snprintf(lines[5], 96, "Font       Inter (SIL Open Font License)");
    Rect card = rect(r.x + 40, r.y + 226, r.w - 80, 6 * 28 + 28);
    gfx_rrect(c, card, 14, RGBA(255, 255, 255, 16));
    for (int i = 0; i < 6; i++) gfx_text(c, &font_ui14, card.x + 22, card.y + 34 + i * 28, lines[i], g_theme.text);
    gfx_text_center(c, &font_ui12, rect(r.x, r.y + r.h - 40, r.w, 20), "Written from scratch: boot, kernel, drivers, graphics, window manager, apps.", g_theme.subtext);
}

static const WindowOps about_ops = { about_draw, NULL, NULL, NULL };

static void about_launch(void)
{
    Window *w = wm_find_app("about");
    if (w) { wm_focus(w); return; }
    w = wm_open("About Kingolo", "about", 560, 560, &about_ops, NULL);
    if (w) wm_focus(w);
}

void terminal_launch(void);
void files_launch(void);
void settings_launch(void);
void notes_launch(void);

void web_launch(void);
#ifdef KINGOLO_LINUX
void linux_chromium_launch(void);
void linux_foot_launch(void);
void linux_wine_launch(void);
void linux_winenotepad_launch(void);
void linux_code_launch(void);
void linux_videos_launch(void);
void linux_steam_launch(void);
void linux_gamemode_launch(void);
void linux_minecraft_launch(void);
void linux_office_launch(void);
void linux_store_launch(void);
void linux_discord_launch(void);
void linux_spotify_launch(void);
void linux_obs_launch(void);
#endif
static const AppDef apps[] = {
    { "terminal", "Terminal", "Shell and Rook REPL", terminal_launch },
    { "files", "Files", "Browse and manage files", files_launch },
    { "settings", "Settings", "Themes, wallpaper, dock and more", settings_launch },
    { "monitor", "Monitor", "CPU, memory and interrupts", monitor_launch },
    { "notes", "Notes", "Text and script editor", notes_launch },
    { "calc", "Calculator", "Arithmetic, evaluated by Rook", calc_launch },
    { "snake", "Snake", "The classic", snake_launch },
    { "web", "Web", "Read web pages over the network", web_launch },
#ifdef KINGOLO_LINUX
    { "chromium", "Chromium", "Full web browser", linux_chromium_launch },
    { "foot", "Linux Terminal", "Real Linux shell (foot)", linux_foot_launch },
    { "windows", "Windows Apps", "Run Windows programs (.exe) with Wine", linux_wine_launch },
    { "winnotepad", "Windows Notepad", "Notepad, running through Wine", linux_winenotepad_launch },
    { "code", "Code", "Code editor with Git, debugger and terminal", linux_code_launch },
    { "videos", "Videos", "Play any video with hardware decoding (mpv)", linux_videos_launch },
    { "steam", "Steam", "Your game library through Proton", linux_steam_launch },
    { "gamemode", "Game Mode", "CPU governor boost and FPS overlay for games", linux_gamemode_launch },
    { "minecraft", "Minecraft", "Java Edition with your Microsoft account (Prism Launcher)", linux_minecraft_launch },
    { "office", "Microsoft 365", "Word, Excel, PowerPoint, Outlook and Teams", linux_office_launch },
    { "store", "App Store", "Install thousands of apps from Flathub", linux_store_launch },
    { "discord", "Discord", "Voice, video and text chat", linux_discord_launch },
    { "spotify", "Spotify", "Music and podcasts", linux_spotify_launch },
    { "obs", "OBS Studio", "Record and stream", linux_obs_launch },
#endif
    { "about", "About", "About this system", about_launch },
};

int app_count(void) { return (int)ARRAY_LEN(apps); }
const AppDef *app_at(int i) { return i >= 0 && i < app_count() ? &apps[i] : NULL; }
const AppDef *app_find(const char *id)
{
    for (int i = 0; i < app_count(); i++)
        if (!strcmp(apps[i].id, id)) return &apps[i];
    return NULL;
}

int app_launch(const char *id)
{
    const AppDef *a = app_find(id);
    if (!a) {
        notify("No such app", id);
        return -1;
    }
    kprintf("launch: %s\n", id);
    a->launch();
    ui_damage_all();
    return 0;
}
