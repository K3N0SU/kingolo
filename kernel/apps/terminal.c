#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "kernel.h"
#include "ui/ui.h"
#include "net/net.h"
#include "sec/sec.h"
#include "drv/sensors.h"
void web_open(const char *url);
#include "fs/vfs.h"
#include "mm/mm.h"

#define LINES 600
#define COLS 200
#define HISTORY 32

typedef struct {
    char lines[LINES][COLS];
    Color colors[LINES];
    int head, count;
    char cwd[256];
    char input[COLS];
    int len, cursor;
    char hist[HISTORY][COLS];
    int nhist, hpos;
    int scroll;
    char partial[COLS];
    int plen;
    Window *win;
} Term;

static Color C_TEXT, C_DIM, C_OK, C_ERR, C_ACCENT;

static void colors(void)
{
    C_TEXT = g_theme.text;
    C_DIM = g_theme.subtext;
    C_OK = RGB(134, 239, 172);
    C_ERR = RGB(252, 129, 129);
    C_ACCENT = color_lerp(g_theme.accent, RGB(255, 255, 255), .35f);
}

static void push_line(Term *t, const char *s, Color c)
{
    int idx = (t->head + t->count) % LINES;
    if (t->count == LINES) {
        t->head = (t->head + 1) % LINES;
        idx = (t->head + t->count - 1) % LINES;
    } else {
        t->count++;
    }
    snprintf(t->lines[idx], COLS, "%s", s);
    t->colors[idx] = c;
    t->scroll = 0;
    if (t->win) wm_damage_window(t->win);
}

static void out(Term *t, Color c, const char *fmt, ...) __attribute__((format(gnu_printf, 3, 4)));
static void out(Term *t, Color c, const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    char *p = buf;
    for (;;) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = 0;
        push_line(t, p, c);
        if (!nl) break;
        p = nl + 1;
    }
}

static void sink(const char *d, size_t n, void *ud)
{
    Term *t = ud;
    for (size_t i = 0; i < n; i++) {
        if (d[i] == '\n' || t->plen == COLS - 1) {
            t->partial[t->plen] = 0;
            push_line(t, t->partial, C_TEXT);
            t->plen = 0;
            if (d[i] == '\n') continue;
        }
        t->partial[t->plen++] = d[i];
    }
}

static void flush_partial(Term *t)
{
    if (t->plen) {
        t->partial[t->plen] = 0;
        push_line(t, t->partial, C_TEXT);
        t->plen = 0;
    }
}

static void prompt_text(Term *t, char *buf, size_t cap)
{
    const char *p = t->cwd;
    if (!strncmp(p, "/home", 5) && (p[5] == 0 || p[5] == '/')) snprintf(buf, cap, "~%s $ ", p + 5);
    else snprintf(buf, cap, "%s $ ", p);
}

static void path_of(Term *t, const char *arg, char *out_path, size_t cap)
{
    if (arg[0] == '~') {
        char tmp[256];
        snprintf(tmp, sizeof tmp, "/home%s", arg + 1);
        vfs_join("/", tmp, out_path, cap);
    } else {
        vfs_join(t->cwd, arg, out_path, cap);
    }
}

static void cmd_help(Term *t)
{
    out(t, C_ACCENT, "Kingolo shell");
    out(t, C_TEXT, "  ls [dir]  cd dir  pwd  cat file  mkdir dir  touch file  rm path");
    out(t, C_TEXT, "  write file text...  echo text  open app|path  run file.rk");
    out(t, C_TEXT, "  apps  mem  uptime  sysinfo  clear  reload  history");
    out(t, C_TEXT, "  net  ping HOST  host NAME  fetch URL  web URL");
    out(t, C_DIM, "Anything else runs as Rook:  let x = 6 * 7   print(x)   theme(\"accent\", \"#22d3ee\")");
}

static void cmd_ls(Term *t, const char *arg)
{
    char p[256];
    path_of(t, arg ? arg : ".", p, sizeof p);
    VNode *items[256];
    int n = vfs_list(p, items, 256);
    if (n < 0) {
        out(t, C_ERR, "ls: %s: no such directory", p);
        return;
    }
    char line[COLS] = "";
    int ll = 0;
    for (int i = 0; i < n; i++) {
        char item[72];
        snprintf(item, sizeof item, "%s%s", vfs_name(items[i]), vfs_is_dir(items[i]) ? "/" : "");
        if (ll + (int)strlen(item) + 3 > 90) {
            out(t, C_TEXT, "%s", line);
            line[0] = 0;
            ll = 0;
        }
        ll += snprintf(line + ll, sizeof line - (size_t)ll, "%-22s", item);
    }
    if (ll) out(t, C_TEXT, "%s", line);
    if (n == 0) out(t, C_DIM, "(empty)");
}

void files_open(const char *path);
void notes_open_file(const char *path);

static void run_line(Term *t, char *line)
{
    char pr[300];
    prompt_text(t, pr, sizeof pr);
    out(t, C_DIM, "%s%s", pr, line);
    while (*line == ' ') line++;
    if (!*line) return;
    if (t->nhist == 0 || strcmp(t->hist[(t->nhist - 1) % HISTORY], line)) {
        snprintf(t->hist[t->nhist % HISTORY], COLS, "%s", line);
        t->nhist++;
    }
    t->hpos = t->nhist;

    char copy[COLS];
    snprintf(copy, sizeof copy, "%s", line);
    char *cmd = strtok(copy, " ");
    char *arg = strtok(NULL, " ");
    char *rest = arg ? line + (arg - copy) : NULL;
    char p[256];

    if (!strcmp(cmd, "help")) cmd_help(t);
    else if (!strcmp(cmd, "clear")) { t->count = 0; t->head = 0; wm_damage_window(t->win); }
    else if (!strcmp(cmd, "ls")) cmd_ls(t, arg);
    else if (!strcmp(cmd, "pwd")) out(t, C_TEXT, "%s", t->cwd);
    else if (!strcmp(cmd, "cd")) {
        path_of(t, arg ? arg : "~", p, sizeof p);
        VNode *n = vfs_lookup(p);
        if (n && vfs_is_dir(n)) snprintf(t->cwd, sizeof t->cwd, "%s", p);
        else out(t, C_ERR, "cd: %s: no such directory", p);
    } else if (!strcmp(cmd, "cat")) {
        if (!arg) { out(t, C_ERR, "cat: which file?"); return; }
        path_of(t, arg, p, sizeof p);
        char *d = vfs_read(p, NULL);
        if (!d) out(t, C_ERR, "cat: %s: not found", p);
        else { out(t, C_TEXT, "%s", d); free(d); }
    } else if (!strcmp(cmd, "mkdir")) {
        if (!arg) { out(t, C_ERR, "mkdir: name?"); return; }
        path_of(t, arg, p, sizeof p);
        if (vfs_mkdir(p)) out(t, C_ERR, "mkdir: can't create %s", p);
    } else if (!strcmp(cmd, "touch")) {
        if (!arg) { out(t, C_ERR, "touch: name?"); return; }
        path_of(t, arg, p, sizeof p);
        if (!vfs_lookup(p)) vfs_write(p, "", 0);
    } else if (!strcmp(cmd, "rm")) {
        if (!arg) { out(t, C_ERR, "rm: what?"); return; }
        path_of(t, arg, p, sizeof p);
        if (vfs_remove(p)) out(t, C_ERR, "rm: can't remove %s (missing, or a non-empty directory)", p);
    } else if (!strcmp(cmd, "write")) {
        if (!arg) { out(t, C_ERR, "write: usage: write file text..."); return; }
        path_of(t, arg, p, sizeof p);
        const char *text = rest + strlen(arg);
        while (*text == ' ') text++;
        char buf[COLS + 2];
        int n = snprintf(buf, sizeof buf, "%s\n", text);
        if (vfs_write(p, buf, (size_t)n)) out(t, C_ERR, "write: failed");
        else out(t, C_OK, "wrote %d bytes to %s", n, p);
    } else if (!strcmp(cmd, "echo")) out(t, C_TEXT, "%s", rest ? rest : "");
    else if (!strcmp(cmd, "open")) {
        if (!arg) { out(t, C_ERR, "open: app or path?"); return; }
        if (app_find(arg)) app_launch(arg);
        else {
            path_of(t, arg, p, sizeof p);
            VNode *n = vfs_lookup(p);
            if (!n) out(t, C_ERR, "open: %s: no app or file by that name", arg);
            else if (vfs_is_dir(n)) files_open(p);
            else notes_open_file(p);
        }
    } else if (!strcmp(cmd, "run")) {
        if (!arg) { out(t, C_ERR, "run: which script?"); return; }
        path_of(t, arg, p, sizeof p);
        char *src = vfs_read(p, NULL);
        if (!src) { out(t, C_ERR, "run: %s: not found", p); return; }
        char err[512];
        script_set_sink(sink, t);
        int st = script_eval(src, err, sizeof err);
        script_set_sink(NULL, NULL);
        flush_partial(t);
        free(src);
        if (st) out(t, C_ERR, "%s", err);
#ifdef KINGOLO_LINUX
    } else if (!strcmp(cmd, "wine")) {
        extern void linux_wine_run(const char *);
        if (!arg) { out(t, C_ERR, "wine: which program? e.g. wine ~/Downloads/setup.exe"); return; }
        char path[512];
        if (arg[0] == '~' && arg[1] == '/') snprintf(path, sizeof path, "%s%s", getenv("HOME") ? getenv("HOME") : "", arg + 1);
        else snprintf(path, sizeof path, "%s", arg);
        linux_wine_run(path);
        out(t, C_DIM, "starting %s with Wine", path);
    } else if (!strcmp(cmd, "sh")) {
        extern void linux_shell_run(const char *);
        if (!arg) { out(t, C_ERR, "sh: which command?"); return; }
        if (strchr(arg, '\'')) { out(t, C_ERR, "sh: single quotes are not supported here"); return; }
        linux_shell_run(arg);
        out(t, C_DIM, "started: %s", arg);
#endif
    } else if (!strcmp(cmd, "apps")) {
        for (int i = 0; i < app_count(); i++) out(t, C_TEXT, "  %-10s %s", app_at(i)->id, app_at(i)->desc);
    } else if (!strcmp(cmd, "mem")) {
        HeapStats h = heap_stats();
        out(t, C_TEXT, "heap: %zu KB used of %zu KB reserved, %zu allocations live", h.used / 1024, h.reserved / 1024, h.allocs - h.frees);
        out(t, C_TEXT, "physical: %llu MB free of %llu MB", (unsigned long long)(pmm_free_bytes() >> 20), (unsigned long long)(g_boot->total_bytes >> 20));
    } else if (!strcmp(cmd, "bench")) {
        static char res[1024];
        shell_bench(res, sizeof res);
        for (char *line = res, *nl; *line; line = nl + 1) {
            nl = strchr(line, '\n');
            if (!nl) { out(t, C_TEXT, "%s", line); break; }
            *nl = 0;
            out(t, C_TEXT, "%s", line);
        }
    } else if (!strcmp(cmd, "uptime")) {
        uint64_t s = time_ms() / 1000;
        out(t, C_TEXT, "up %llu:%02llu:%02llu, cpu %d%%", s / 3600, s / 60 % 60, s % 60, (int)(cpu_load() * 100));
    } else if (!strcmp(cmd, "sysinfo")) {
        HeapStats h = heap_stats();
        out(t, C_ACCENT, "    \\    /     %s@kingolo", g_theme.user);
        out(t, C_ACCENT, "     \\  /      OS       Kingolo %s (x86_64, UEFI)", KINGOLO_VERSION);
        out(t, C_ACCENT, "      \\/       Display  %dx%d", screen_w(), screen_h());
        out(t, C_TEXT, "               CPU      %llu MHz, load %d%%", (unsigned long long)(tsc_hz() / 1000000), (int)(cpu_load() * 100));
        out(t, C_TEXT, "               Memory   %llu MB, heap %zu KB", (unsigned long long)(g_boot->total_bytes >> 20), h.used / 1024);
        out(t, C_TEXT, "               Shell    Rook %s", "0.4.0");
        out(t, C_TEXT, "               Windows  %d open", wm_count());
        float tc = sensors_cpu_temp();
        if (tc >= 0) out(t, C_TEXT, "               Temp     %d C", (int)(tc + .5f));
        out(t, C_TEXT, "               Model    %s", sensors_cpu_model());
        out(t, C_TEXT, "               Network  %s", net_up() ? "connected" : "down");
        out(t, C_TEXT, "               Security %s", hardening()->wx ? "W^X + NX + WP" : "WP");
    } else if (!strcmp(cmd, "net")) {
        char s[160];
        net_status(s, sizeof s);
        uint64_t rb, tb, rp, tp;
        net_stats(&rb, &tb, &rp, &tp);
        out(t, C_TEXT, "%s", s);
        out(t, C_DIM, "rx %llu packets (%llu KB)  tx %llu packets (%llu KB)", (unsigned long long)rp, (unsigned long long)(rb / 1024),
            (unsigned long long)tp, (unsigned long long)(tb / 1024));
    } else if (!strcmp(cmd, "ping")) {
        if (!arg) { out(t, C_ERR, "usage: ping HOST"); return; }
        char buf[1024];
        net_ping(arg, 4, buf, sizeof buf);
        for (char *l = strtok(buf, "\n"); l; l = strtok(NULL, "\n")) out(t, C_TEXT, "%s", l);
    } else if (!strcmp(cmd, "host")) {
        uint32_t ip;
        if (!arg) out(t, C_ERR, "usage: host NAME");
        else if (net_resolve(arg, &ip) == 0) out(t, C_TEXT, "%s has address %u.%u.%u.%u", arg, ip >> 24, ip >> 16 & 255, ip >> 8 & 255, ip & 255);
        else out(t, C_ERR, "host: %s: not found", arg);
    } else if (!strcmp(cmd, "fetch")) {
        if (!arg) { out(t, C_ERR, "usage: fetch http://host/path"); return; }
        char *body = NULL, err[128] = "";
        size_t len = 0;
        int st = net_http_get(arg, &body, &len, err, sizeof err);
        if (st < 0) { out(t, C_ERR, "fetch: %s", err); return; }
        out(t, C_ACCENT, "HTTP %d, %zu bytes%s%s", st, len, err[0] ? ", " : "", err);
        int lines = 0;
        for (char *l = strtok(body, "\n"); l && lines < 30; l = strtok(NULL, "\n"), lines++) out(t, C_TEXT, "%.*s", COLS - 1, l);
        if (lines == 30) out(t, C_DIM, "... (open it with: web %s)", arg);
        free(body);
    } else if (!strcmp(cmd, "web")) {
        web_open(arg ? arg : "http://example.com/");
    } else if (!strcmp(cmd, "reload")) script_reload();
    else if (!strcmp(cmd, "history")) {
        int start = t->nhist > HISTORY ? t->nhist - HISTORY : 0;
        for (int i = start; i < t->nhist; i++) out(t, C_DIM, "%4d  %s", i + 1, t->hist[i % HISTORY]);
    } else {
        char err[512];
        script_set_sink(sink, t);
        int st = script_eval(line, err, sizeof err);
        if (st && strstr(err, "expected ';'")) {
            char semi[COLS + 2];
            snprintf(semi, sizeof semi, "%s;", line);
            char err3[512];
            if (script_eval(semi, err3, sizeof err3) == 0) st = 0;
        }
        if (st && strstr(err, "expected")) {
            char wrapped[COLS + 16];
            snprintf(wrapped, sizeof wrapped, "print(%s);", line);
            char err2[512];
            if (script_eval(wrapped, err2, sizeof err2) == 0) st = 0;
        }
        script_set_sink(NULL, NULL);
        flush_partial(t);
        if (st) out(t, C_ERR, "%s", err);
    }
}

static void draw(Window *w, Canvas *c, Rect r)
{
    Term *t = w->state;
    colors();
    gfx_fill(c, r, RGBA(8, 6, 16, 150));
    int lh = 20, pad = 14;
    int visible = (r.h - pad * 2) / lh - 1;
    int first = t->count - visible - t->scroll;
    if (first < 0) first = 0;
    int y = r.y + pad + 14;
    for (int i = first; i < t->count && i < first + visible; i++, y += lh) {
        int idx = (t->head + i) % LINES;
        gfx_text(c, &font_ui13, r.x + pad, y, t->lines[idx], t->colors[idx]);
    }
    if (t->scroll) return;
    char pr[300];
    prompt_text(t, pr, sizeof pr);
    int x = gfx_text(c, &font_semi13, r.x + pad, y, pr, C_ACCENT);
    gfx_text(c, &font_ui13, x, y, t->input, C_TEXT);
    int cx = x + text_width_n(&font_ui13, t->input, t->cursor);
    if (w == wm_focused() && (time_ms() / 530) % 2 == 0) gfx_fill(c, rect(cx, y - 13, 8, 17), color_alpha(g_theme.accent, .85f));
}

static void event(Window *w, const Event *e, int lx, int ly)
{
    Term *t = w->state;
    if (e->type == EV_WHEEL) {
        t->scroll = CLAMP(t->scroll - e->wheel * 3, 0, MAX(0, t->count - 5));
        wm_damage_window(w);
        return;
    }
    if (e->type != EV_KEY || !e->down) return;
    int k = e->key;
    if ((e->mods & MOD_CTRL) && (k == 'l' || k == 'L')) { t->count = 0; t->head = 0; }
    else if ((e->mods & MOD_CTRL) && (k == 'c' || k == 'C')) { out(t, C_DIM, "^C"); t->len = t->cursor = 0; t->input[0] = 0; }
    else if (k == KEY_ENTER) {
        char line[COLS];
        snprintf(line, sizeof line, "%s", t->input);
        t->len = t->cursor = 0;
        t->input[0] = 0;
        run_line(t, line);
    } else if (k == KEY_BACKSPACE) {
        if (t->cursor > 0) {
            memmove(t->input + t->cursor - 1, t->input + t->cursor, (size_t)(t->len - t->cursor + 1));
            t->cursor--;
            t->len--;
        }
    } else if (k == KEY_DELETE) {
        if (t->cursor < t->len) {
            memmove(t->input + t->cursor, t->input + t->cursor + 1, (size_t)(t->len - t->cursor));
            t->len--;
        }
    } else if (k == KEY_LEFT) t->cursor = MAX(0, t->cursor - 1);
    else if (k == KEY_RIGHT) t->cursor = MIN(t->len, t->cursor + 1);
    else if (k == KEY_HOME) t->cursor = 0;
    else if (k == KEY_END) t->cursor = t->len;
    else if (k == KEY_UP || k == KEY_DOWN) {
        int lo = t->nhist > HISTORY ? t->nhist - HISTORY : 0;
        t->hpos = CLAMP(t->hpos + (k == KEY_UP ? -1 : 1), lo, t->nhist);
        if (t->hpos == t->nhist) t->input[0] = 0;
        else snprintf(t->input, COLS, "%s", t->hist[t->hpos % HISTORY]);
        t->len = t->cursor = (int)strlen(t->input);
    } else if (k == KEY_PGUP) t->scroll = MIN(t->scroll + 10, MAX(0, t->count - 5));
    else if (k == KEY_PGDN) t->scroll = MAX(t->scroll - 10, 0);
    else if (k == KEY_TAB) {
        char *word = strrchr(t->input, ' ');
        word = word ? word + 1 : t->input;
        VNode *items[256];
        int n = vfs_list(t->cwd, items, 256), match = -1, count = 0;
        for (int i = 0; i < n; i++)
            if (!strncmp(vfs_name(items[i]), word, strlen(word))) { match = i; count++; }
        if (count == 1) {
            snprintf(word, (size_t)(COLS - (word - t->input)), "%s%s", vfs_name(items[match]), vfs_is_dir(items[match]) ? "/" : "");
            t->len = t->cursor = (int)strlen(t->input);
        }
    } else if (k >= 32 && k < 127 && t->len < COLS - 2) {
        memmove(t->input + t->cursor + 1, t->input + t->cursor, (size_t)(t->len - t->cursor + 1));
        t->input[t->cursor++] = (char)k;
        t->len++;
    }
    wm_damage_window(w);
}

static void tick(Window *w)
{
    static uint64_t last;
    if (w == wm_focused() && time_ms() - last > 530) {
        last = time_ms();
        Rect c = wm_content(w);
        ui_damage(rect(c.x, c.y + c.h - 60, c.w, 60));
    }
}

static void close_term(Window *w) { free(w->state); }
static const WindowOps ops = { draw, event, tick, close_term };

void terminal_launch(void)
{
    Term *t = calloc(1, sizeof *t);
    if (!t) return;
    colors();
    strcpy(t->cwd, "/home");
    t->win = wm_open("Terminal", "terminal", 860, 520, &ops, t);
    if (!t->win) { free(t); return; }
    wm_focus(t->win);
    out(t, C_ACCENT, "Kingolo %s  /  Rook 0.4.0", KINGOLO_VERSION);
    out(t, C_DIM, "Type help for commands. Anything else is evaluated as Rook.");
    out(t, C_TEXT, "%s", "");
}
