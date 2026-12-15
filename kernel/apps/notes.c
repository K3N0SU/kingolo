#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "kernel.h"
#include "ui/ui.h"
#include "fs/vfs.h"

typedef struct {
    char *buf;
    int len, cap, cursor;
    int scroll;
    char path[256];
    int dirty;
    Window *win;
} Note;

static void ensure(Note *n, int extra)
{
    if (n->len + extra + 1 <= n->cap) return;
    int cap = MAX(n->cap * 2, n->len + extra + 256);
    char *b = realloc(n->buf, (size_t)cap);
    if (!b) return;
    n->buf = b;
    n->cap = cap;
}

static void insert(Note *n, const char *s, int k)
{
    ensure(n, k);
    if (n->len + k + 1 > n->cap) return;
    memmove(n->buf + n->cursor + k, n->buf + n->cursor, (size_t)(n->len - n->cursor + 1));
    memcpy(n->buf + n->cursor, s, (size_t)k);
    n->cursor += k;
    n->len += k;
    n->dirty = 1;
}

static int line_start(Note *n, int pos) { while (pos > 0 && n->buf[pos - 1] != '\n') pos--; return pos; }
static int line_end(Note *n, int pos) { while (pos < n->len && n->buf[pos] != '\n') pos++; return pos; }

static void set_title(Note *n)
{
    const char *base = n->path[0] ? strrchr(n->path, '/') + 1 : "Untitled";
    snprintf(n->win->title, sizeof n->win->title, "%s%s - Notes", n->dirty ? "* " : "", base);
}

static void save(Note *n)
{
    if (!n->path[0]) {
        for (int i = 1; i < 1000; i++) {
            snprintf(n->path, sizeof n->path, "/home/documents/note-%d.txt", i);
            if (!vfs_lookup(n->path)) break;
        }
    }
    if (vfs_write(n->path, n->buf, (size_t)n->len) == 0) {
        n->dirty = 0;
        notify("Saved", n->path);
        if (!strcmp(n->path, "/config/shell.rk")) script_reload();
    }
}

#define LH 20

static void draw(Window *w, Canvas *c, Rect r)
{
    Note *n = w->state;
    set_title(n);
    gfx_fill(c, r, RGBA(0, 0, 0, 50));
    int gutter = 52;
    gfx_fill(c, rect(r.x, r.y, gutter, r.h), RGBA(0, 0, 0, 40));
    int y = r.y + 24, line = 0, pos = 0;
    int cl = 0;
    for (int i = 0; i < n->cursor; i++) if (n->buf[i] == '\n') cl++;
    int rows = (r.h - 40) / LH;
    if (cl < n->scroll) n->scroll = cl;
    if (cl >= n->scroll + rows) n->scroll = cl - rows + 1;
    while (pos <= n->len && y < r.y + r.h - 14) {
        int end = line_end(n, pos);
        if (line >= n->scroll) {
            char num[12];
            snprintf(num, sizeof num, "%d", line + 1);
            gfx_text(c, &font_ui12, r.x + gutter - 12 - text_width(&font_ui12, num), y, num, line == cl ? g_theme.text : g_theme.subtext);
            int is_comment = 0;
            for (int k = pos; k < end && (n->buf[k] == ' '); k++) {}
            if (end - pos >= 2 && n->buf[line_start(n, pos)] == '/' && n->buf[pos + 1] == '/') is_comment = 1;
            gfx_text_n(c, &font_ui14, r.x + gutter + 12, y, n->buf + pos, end - pos, is_comment ? g_theme.subtext : g_theme.text);
            if (line == cl && w == wm_focused() && (time_ms() / 530) % 2 == 0) {
                int cx = r.x + gutter + 12 + text_width_n(&font_ui14, n->buf + pos, n->cursor - pos);
                gfx_fill(c, rect(cx, y - 14, 2, 18), g_theme.accent);
            }
            y += LH;
        }
        line++;
        pos = end + 1;
    }
    gfx_text(c, &font_ui12, r.x + r.w - 300, r.y + r.h - 10, "Ctrl+S save   Ctrl+R run as Rook", g_theme.subtext);
}

static void event(Window *w, const Event *e, int lx, int ly)
{
    Note *n = w->state;
    if (e->type == EV_WHEEL) {
        n->scroll = MAX(0, n->scroll + e->wheel * 3);
        wm_damage_window(w);
        return;
    }
    if (e->type == EV_BUTTON && e->down) {
        Rect r = wm_content(w);
        int target = n->scroll + (e->y - r.y - 8) / LH;
        int pos = 0;
        for (int l = 0; l < target && pos < n->len; l++) pos = line_end(n, pos) + 1;
        pos = MIN(pos, n->len);
        int end = line_end(n, pos), x = r.x + 64;
        while (pos < end && x + text_width_n(&font_ui14, n->buf + pos, 1) / 2 < e->x) x += text_width_n(&font_ui14, n->buf + pos++, 1);
        n->cursor = pos;
        wm_damage_window(w);
        return;
    }
    if (e->type != EV_KEY || !e->down) return;
    int k = e->key;
    if ((e->mods & MOD_CTRL) && (k == 's' || k == 'S')) save(n);
    else if ((e->mods & MOD_CTRL) && (k == 'r' || k == 'R')) {
        char out[400];
        int st = script_eval(n->buf, out, sizeof out);
        notify(st ? "Rook error" : "Ran script", st ? out : (out[0] ? out : "OK"));
    } else if (k == KEY_ENTER) {
        int ls = line_start(n, n->cursor), ind = 0;
        while (ls + ind < n->cursor && n->buf[ls + ind] == ' ') ind++;
        if (n->cursor > 0 && n->buf[n->cursor - 1] == '{') ind += 4;
        char nl[64];
        nl[0] = '\n';
        ind = MIN(ind, 60);
        memset(nl + 1, ' ', (size_t)ind);
        insert(n, nl, ind + 1);
    } else if (k == KEY_TAB) insert(n, "    ", 4);
    else if (k == KEY_BACKSPACE) {
        if (n->cursor > 0) {
            memmove(n->buf + n->cursor - 1, n->buf + n->cursor, (size_t)(n->len - n->cursor + 1));
            n->cursor--;
            n->len--;
            n->dirty = 1;
        }
    } else if (k == KEY_DELETE) {
        if (n->cursor < n->len) {
            memmove(n->buf + n->cursor, n->buf + n->cursor + 1, (size_t)(n->len - n->cursor));
            n->len--;
            n->dirty = 1;
        }
    } else if (k == KEY_LEFT) n->cursor = MAX(0, n->cursor - 1);
    else if (k == KEY_RIGHT) n->cursor = MIN(n->len, n->cursor + 1);
    else if (k == KEY_HOME) n->cursor = line_start(n, n->cursor);
    else if (k == KEY_END) n->cursor = line_end(n, n->cursor);
    else if (k == KEY_UP || k == KEY_DOWN) {
        int ls = line_start(n, n->cursor), col = n->cursor - ls;
        int target;
        if (k == KEY_UP) {
            if (ls == 0) return;
            target = line_start(n, ls - 1);
        } else {
            int le = line_end(n, n->cursor);
            if (le >= n->len) return;
            target = le + 1;
        }
        n->cursor = MIN(target + col, line_end(n, target));
    } else if (k >= 32 && k < 127) {
        char ch = (char)k;
        insert(n, &ch, 1);
    }
    wm_damage_window(w);
}

static void tick(Window *w)
{
    static uint64_t last;
    if (w == wm_focused() && time_ms() - last > 530) {
        last = time_ms();
        wm_damage_window(w);
    }
}

static void close_note(Window *w)
{
    Note *n = w->state;
    free(n->buf);
    free(n);
}

static const WindowOps ops = { draw, event, tick, close_note };

void notes_open_file(const char *path)
{
    Note *n = calloc(1, sizeof *n);
    if (!n) return;
    size_t len = 0;
    char *d = path ? vfs_read(path, &len) : NULL;
    n->cap = (int)len + 256;
    n->buf = malloc((size_t)n->cap);
    if (!n->buf) { free(n); free(d); return; }
    if (d) memcpy(n->buf, d, len);
    n->buf[len] = 0;
    n->len = (int)len;
    free(d);
    if (path) snprintf(n->path, sizeof n->path, "%s", path);
    n->win = wm_open("Notes", "notes", 820, 600, &ops, n);
    if (!n->win) { close_note(&(Window){ .state = n }); return; }
    wm_focus(n->win);
}

void notes_launch(void) { notes_open_file(NULL); }
