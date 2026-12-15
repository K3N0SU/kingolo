#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "kernel.h"
#include "ui/ui.h"
#include "fs/vfs.h"
#include "gfx/image.h"

typedef struct {
    char path[256];
    VNode *items[256];
    int n, sel, scroll;
    char back[8][256];
    int nback;
    char newname[48];
    int naming;
    int nlen;
} Files;

void notes_open_file(const char *path);

static const char *places[][2] = {
    { "Home", "/home" }, { "Projects", "/home/projects" }, { "Documents", "/home/documents" },
    { "Games", "/home/games" }, { "Wallpapers", "/wallpapers" }, { "Config", "/config" }, { "Trash", "/trash" }, { "Root", "/" },
};
#define NPLACES 8
#define SIDE_W 180
#define ROW_H 40

static void refresh(Files *f)
{
    f->n = vfs_list(f->path, f->items, 256);
    if (f->n < 0) {
        strcpy(f->path, "/home");
        f->n = vfs_list(f->path, f->items, 256);
    }
    f->sel = -1;
    f->scroll = 0;
}

static void go(Files *f, const char *path, int record)
{
    if (record && f->nback < 8) snprintf(f->back[f->nback++], 256, "%s", f->path);
    snprintf(f->path, sizeof f->path, "%s", path);
    refresh(f);
}

static void child_path(Files *f, int i, char *out, size_t cap)
{
    snprintf(out, cap, "%s%s%s", f->path, strcmp(f->path, "/") ? "/" : "", vfs_name(f->items[i]));
}

static void human(size_t n, char *buf, size_t cap)
{
    if (n < 1024) snprintf(buf, cap, "%zu B", n);
    else snprintf(buf, cap, "%.1f KB", n / 1024.0);
}

static Rect toolbar_btn(Rect r, int i) { return rect(r.x + r.w - 14 - (3 - i) * 112, r.y + 12, 104, 32); }

static void draw(Window *w, Canvas *c, Rect r)
{
    Files *f = w->state;
    gfx_fill(c, rect(r.x, r.y, SIDE_W, r.h), RGBA(0, 0, 0, 40));
    gfx_text(c, &font_semi13, r.x + 18, r.y + 28, "Places", g_theme.subtext);
    for (int i = 0; i < NPLACES; i++) {
        Rect pr = rect(r.x + 10, r.y + 40 + i * 38, SIDE_W - 20, 34);
        int on = !strcmp(f->path, places[i][1]);
        if (on) gfx_rrect(c, pr, 9, color_alpha(g_theme.accent, .4f));
        icon_draw(c, i == 6 ? "trash" : i == 5 ? "settings" : i == 4 ? "image" : "folder", rect(pr.x + 8, pr.y + 6, 22, 22));
        gfx_text(c, &font_ui14, pr.x + 40, pr.y + 23, places[i][0], g_theme.text);
    }

    int x0 = r.x + SIDE_W;
    Rect head = rect(x0, r.y, r.w - SIDE_W, 56);
    gfx_text(c, &font_semi16, x0 + 20, r.y + 34, f->path, g_theme.text);
    const char *labels[] = { "Up", "New folder", "New file" };
    for (int i = 0; i < 3; i++) ui_button(c, toolbar_btn(head, i), labels[i], i == 1, 0);

    int y = r.y + 64;
    if (f->naming) {
        ui_textfield(c, rect(x0 + 16, y, r.w - SIDE_W - 32, 38), f->newname, 1, f->naming == 1 ? "Folder name, then Enter" : "File name, then Enter");
        y += 48;
    }
    gfx_text(c, &font_ui12, x0 + 64, y + 14, "Name", g_theme.subtext);
    gfx_text(c, &font_ui12, r.x + r.w - 130, y + 14, "Size", g_theme.subtext);
    y += 24;
    if (f->n == 0) gfx_text(c, &font_ui14, x0 + 64, y + 30, "This folder is empty.", g_theme.subtext);
    for (int i = f->scroll; i < f->n && y < r.y + r.h - ROW_H; i++, y += ROW_H) {
        Rect row = rect(x0 + 12, y, r.w - SIDE_W - 24, ROW_H - 4);
        if (i == f->sel) gfx_rrect(c, row, 9, color_alpha(g_theme.accent, .35f));
        const char *name = vfs_name(f->items[i]);
        int dir = vfs_is_dir(f->items[i]);
        icon_draw(c, dir ? "folder" : strstr(name, ".rk") ? "script" : image_is_supported(name) ? "image" : "file", rect(row.x + 10, row.y + 5, 26, 26));
        gfx_text(c, &font_ui14, row.x + 52, row.y + 23, name, g_theme.text);
        char sz[32];
        if (dir) snprintf(sz, sizeof sz, "folder");
        else human(vfs_size(f->items[i]), sz, sizeof sz);
        gfx_text(c, &font_ui13, r.x + r.w - 130, row.y + 23, sz, g_theme.subtext);
    }
}

static void open_item(Files *f, int i)
{
    char p[256];
    child_path(f, i, p, sizeof p);
    if (vfs_is_dir(f->items[i])) go(f, p, 1);
    else if (image_is_supported(p)) {
        wall_set(&g_theme.wall, "image", p, 0, 0);
        shell_wallpaper_changed();
        notify("Wallpaper set", p);
    } else notes_open_file(p);
}

static void event(Window *w, const Event *e, int lx, int ly)
{
    Files *f = w->state;
    Rect r = wm_content(w);
    if (e->type == EV_WHEEL) {
        f->scroll = CLAMP(f->scroll + e->wheel * 2, 0, MAX(0, f->n - 3));
        wm_damage_window(w);
        return;
    }
    if (e->type == EV_KEY && e->down) {
        if (f->naming) {
            if (e->key == KEY_ESC) f->naming = 0;
            else if (e->key == KEY_BACKSPACE && f->nlen) f->newname[--f->nlen] = 0;
            else if (e->key == KEY_ENTER && f->nlen) {
                char p[256];
                snprintf(p, sizeof p, "%s/%s", strcmp(f->path, "/") ? f->path : "", f->newname);
                if (f->naming == 1) vfs_mkdir(p);
                else vfs_write(p, "", 0);
                f->naming = 0;
                refresh(f);
            } else if (e->key > 32 && e->key < 127 && e->key != '/' && f->nlen < 46) {
                f->newname[f->nlen++] = (char)e->key;
                f->newname[f->nlen] = 0;
            }
        } else if (e->key == KEY_DOWN) f->sel = MIN(f->sel + 1, f->n - 1);
        else if (e->key == KEY_UP) f->sel = MAX(f->sel - 1, 0);
        else if (e->key == KEY_ENTER && f->sel >= 0) open_item(f, f->sel);
        else if (e->key == KEY_BACKSPACE && f->nback) go(f, f->back[--f->nback], 0);
        else if (e->key == KEY_DELETE && f->sel >= 0) {
            char p[256];
            child_path(f, f->sel, p, sizeof p);
            if (vfs_remove(p)) notify("Can't delete", "Folders have to be empty first.");
            refresh(f);
        }
        wm_damage_window(w);
        return;
    }
    if (e->type != EV_BUTTON || !e->down) return;
    int x = e->x, y = e->y;
    for (int i = 0; i < NPLACES; i++)
        if (rect_contains(rect(r.x + 10, r.y + 40 + i * 38, SIDE_W - 20, 34), x, y)) {
            go(f, places[i][1], 1);
            wm_damage_window(w);
            return;
        }
    Rect head = rect(r.x + SIDE_W, r.y, r.w - SIDE_W, 56);
    for (int i = 0; i < 3; i++)
        if (rect_contains(toolbar_btn(head, i), x, y)) {
            if (i == 0) {
                char p[256];
                vfs_join(f->path, "..", p, sizeof p);
                go(f, p, 1);
            } else {
                f->naming = i;
                f->nlen = 0;
                f->newname[0] = 0;
            }
            wm_damage_window(w);
            return;
        }
    int top = r.y + 64 + (f->naming ? 48 : 0) + 24;
    if (x > r.x + SIDE_W && y >= top) {
        int i = f->scroll + (y - top) / ROW_H;
        if (i < f->n) {
            static uint64_t last;
            static int last_i = -1;
            if (last_i == i && time_ms() - last < 400) {
                open_item(f, i);
                last_i = -1;
            } else {
                last = time_ms();
                last_i = i;
                f->sel = i;
            }
        }
    }
    wm_damage_window(w);
}

static void close_files(Window *w) { free(w->state); }
static const WindowOps ops = { draw, event, NULL, close_files };

void files_open(const char *path)
{
    Files *f = calloc(1, sizeof *f);
    if (!f) return;
    snprintf(f->path, sizeof f->path, "%s", path);
    refresh(f);
    Window *w = wm_open("Files", "files", 860, 560, &ops, f);
    if (!w) { free(f); return; }
    wm_focus(w);
}

void files_launch(void) { files_open("/home"); }
