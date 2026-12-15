#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "kernel.h"
#include "ui/ui.h"
#include "net/net.h"

#define MAXLINES 4000
#define MAXLINKS 256
#define HIST 16

typedef struct { char *text; int kind; } Line;

typedef struct {
    char url[256], field[256];
    int editing;
    char *text;
    char *links[MAXLINKS];
    int nlinks;
    Line lines[MAXLINES];
    int nlines, laid_w;
    int scroll;
    int loading;
    char status[160];
    char *hist[HIST];
    int nhist;
} Web;

static int tag_is(const char *t, const char *name)
{
    size_t n = strlen(name);
    return !strncasecmp(t, name, n) && !isalnum((unsigned char)t[n]);
}

static void put(char **o, size_t *len, size_t *cap, char c)
{
    if (*len + 2 > *cap) {
        *cap = *cap ? *cap * 2 : 4096;
        *o = realloc(*o, *cap);
    }
    (*o)[(*len)++] = c;
    (*o)[*len] = 0;
}

static void puts_(char **o, size_t *len, size_t *cap, const char *s) { while (*s) put(o, len, cap, *s++); }

static void resolve(const char *base, const char *href, char *out, size_t cap)
{
    if (!strncmp(href, "http://", 7) || !strncmp(href, "https://", 8)) { snprintf(out, cap, "%s", href); return; }
    const char *hs = strstr(base, "://");
    hs = hs ? hs + 3 : base;
    const char *pe = strchr(hs, '/');
    size_t origin = pe ? (size_t)(pe - base) : strlen(base);
    if (href[0] == '/' && href[1] == '/') { snprintf(out, cap, "http:%s", href); return; }
    if (href[0] == '/') { snprintf(out, cap, "%.*s%s", (int)origin, base, href); return; }
    const char *last = strrchr(base + origin, '/');
    size_t dir = last ? (size_t)(last - base) + 1 : origin;
    snprintf(out, cap, "%.*s%s%s", (int)dir, base, last ? "" : "/", href);
}

static void extract(Web *w, const char *html)
{
    char *o = NULL;
    size_t len = 0, cap = 0;
    int skip = 0, space = 1;
    for (const char *p = html; *p;) {
        if (*p == '<') {
            const char *e = strchr(p, '>');
            if (!e) break;
            const char *t = p + 1;
            int closing = *t == '/';
            if (closing) t++;
            if (tag_is(t, "script") || tag_is(t, "style") || tag_is(t, "head") || tag_is(t, "title")) skip = !closing;
            if (!strncmp(p, "<!--", 4)) { const char *c = strstr(p, "-->"); p = c ? c + 3 : p + 4; continue; }
            if (tag_is(t, "title") && !closing) {
                const char *te = strstr(e, "</");
                if (te) snprintf(w->status, sizeof w->status, "%.*s", (int)MIN(te - e - 1, 150), e + 1);
            }
            int block = tag_is(t, "p") || tag_is(t, "div") || tag_is(t, "br") || tag_is(t, "li") || tag_is(t, "tr") ||
                        tag_is(t, "section") || tag_is(t, "article") || tag_is(t, "ul") || tag_is(t, "ol") || tag_is(t, "table") ||
                        tag_is(t, "pre") || tag_is(t, "blockquote") || tag_is(t, "hr") || tag_is(t, "dt") || tag_is(t, "dd");
            int heading = t[0] && (t[0] == 'h' || t[0] == 'H') && t[1] >= '1' && t[1] <= '6' && !isalnum((unsigned char)t[2]);
            if (!skip) {
                if (block || heading) { put(&o, &len, &cap, '\n'); space = 1; }
                if (heading) put(&o, &len, &cap, closing ? '\2' : '\1');
                if (tag_is(t, "li") && !closing) puts_(&o, &len, &cap, "  - ");
                if (tag_is(t, "a") && closing && w->nlinks > 0) {
                    char m[12];
                    snprintf(m, sizeof m, " [%d]", w->nlinks);
                    puts_(&o, &len, &cap, m);
                }
                if (tag_is(t, "a") && !closing && w->nlinks < MAXLINKS) {
                    const char *h = t;
                    while (h < e && strncasecmp(h, "href=", 5)) h++;
                    if (h < e) {
                        h += 5;
                        char q = (*h == '"' || *h == '\'') ? *h++ : ' ';
                        const char *he = h;
                        while (he < e && *he != q && *he != '>') he++;
                        char raw[256], abs[256];
                        snprintf(raw, sizeof raw, "%.*s", (int)(he - h), h);
                        if (raw[0] && raw[0] != '#' && strncmp(raw, "javascript:", 11) && strncmp(raw, "mailto:", 7)) {
                            resolve(w->url, raw, abs, sizeof abs);
                            w->links[w->nlinks++] = strdup(abs);
                        }
                    }
                }
            }
            p = e + 1;
            continue;
        }
        if (skip) { p++; continue; }
        char c = *p++;
        if (c == '&') {
            static const struct { const char *n; char c; } ent[] = { { "amp;", '&' }, { "lt;", '<' }, { "gt;", '>' }, { "quot;", '"' }, { "#39;", '\'' }, { "nbsp;", ' ' }, { "apos;", '\'' } };
            int done = 0;
            for (size_t i = 0; i < ARRAY_LEN(ent); i++)
                if (!strncmp(p, ent[i].n, strlen(ent[i].n))) { c = ent[i].c; p += strlen(ent[i].n); done = 1; break; }
            if (!done && *p == '#') {
                long v = strtol(p + 1, NULL, 10);
                const char *sc = strchr(p, ';');
                if (sc && sc - p < 8) { p = sc + 1; c = v >= 32 && v < 127 ? (char)v : ' '; }
            }
        }
        if (c == '\r' || c == '\t' || c == '\n') c = ' ';
        if (c == ' ') { if (space) continue; space = 1; }
        else space = 0;
        if ((unsigned char)c >= 32 && (unsigned char)c < 127) put(&o, &len, &cap, c);
    }
    free(w->text);
    w->text = o ? o : strdup("");
}

static void clear_lines(Web *w)
{
    for (int i = 0; i < w->nlines; i++) free(w->lines[i].text);
    w->nlines = 0;
}

static void add_line(Web *w, const char *s, size_t n, int kind)
{
    if (w->nlines >= MAXLINES) return;
    char *t = malloc(n + 1);
    memcpy(t, s, n);
    t[n] = 0;
    w->lines[w->nlines++] = (Line){ t, kind };
}

static void layout(Web *w, int width)
{
    clear_lines(w);
    w->laid_w = width;
    if (!w->text) return;
    int blank = 1;
    for (char *p = w->text; *p;) {
        char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        int kind = 0;
        char para[4096];
        size_t k = 0;
        for (size_t i = 0; i < n && k < sizeof para - 1; i++) {
            if (p[i] == '\1') kind = 1;
            else if (p[i] != '\2') para[k++] = p[i];
        }
        para[k] = 0;
        char *s = para;
        while (*s == ' ') s++;
        if (!*s) {
            if (!blank && w->nlines) { add_line(w, "", 0, 0); blank = 1; }
        } else {
            const Font *f = kind ? &font_semi20 : &font_ui14;
            while (*s) {
                size_t fit = 0, lastsp = 0;
                char tmp[512];
                while (s[fit] && fit < sizeof tmp - 1) {
                    memcpy(tmp, s, fit + 1);
                    tmp[fit + 1] = 0;
                    if (text_width(f, tmp) > width) break;
                    if (s[fit] == ' ') lastsp = fit;
                    fit++;
                }
                if (s[fit] && lastsp) fit = lastsp;
                if (!fit) fit = 1;
                add_line(w, s, fit, kind);
                s += fit;
                while (*s == ' ') s++;
            }
            blank = 0;
            if (kind) { add_line(w, "", 0, 0); blank = 1; }
        }
        p += n;
        if (*p) p++;
    }
    if (w->nlinks) {
        add_line(w, "", 0, 0);
        add_line(w, "Links", 5, 1);
        for (int i = 0; i < w->nlinks; i++) {
            char l[300];
            int m = snprintf(l, sizeof l, "[%d] %s", i + 1, w->links[i]);
            add_line(w, l, (size_t)MIN(m, (int)sizeof l - 1), 2);
        }
    }
}

static void go(Web *w, const char *url, int push)
{
    char u[256];
    if (strstr(url, "://")) snprintf(u, sizeof u, "%s", url);
    else snprintf(u, sizeof u, "http://%s", url);
    if (push && w->url[0] && w->nhist < HIST) w->hist[w->nhist++] = strdup(w->url);
    snprintf(w->url, sizeof w->url, "%s", u);
    snprintf(w->field, sizeof w->field, "%s", u);
    w->editing = 0;
    w->loading = 1;
    snprintf(w->status, sizeof w->status, "Loading %s", u);
}

static void load(Web *w)
{
    for (int i = 0; i < w->nlinks; i++) free(w->links[i]);
    w->nlinks = 0;
    free(w->text);
    w->text = NULL;
    w->scroll = 0;
    if (!strncmp(w->url, "https://", 8)) {
        w->text = strdup("\1This page uses HTTPS\2\nKingolo's network stack doesn't do TLS yet, so encrypted sites can't be opened.\nTry an http:// address, for example http://example.com/ or http://neverssl.com/");
        snprintf(w->status, sizeof w->status, "HTTPS is not supported yet");
    } else if (!net_up()) {
        w->text = strdup("\1No network\2\nThere is no network connection. Check the cable, or run `net` in the terminal.");
        snprintf(w->status, sizeof w->status, "Offline");
    } else {
        char *body = NULL, err[128] = "";
        size_t len = 0;
        double t0 = time_msf();
        int st = net_http_get(w->url, &body, &len, err, sizeof err);
        if (st < 0) {
            char msg[256];
            snprintf(msg, sizeof msg, "\1Couldn't open this page\2\n%s", err);
            w->text = strdup(msg);
            snprintf(w->status, sizeof w->status, "Error");
        } else {
            w->status[0] = 0;
            extract(w, body);
            char tail[96];
            snprintf(tail, sizeof tail, "%sHTTP %d, %zu KB in %.0f ms", w->status[0] ? "  |  " : "", st, len / 1024, time_msf() - t0);
            strncat(w->status, tail, sizeof w->status - strlen(w->status) - 1);
        }
        free(body);
    }
    w->laid_w = 0;
}

#define BAR 58

static Rect back_btn(Rect r) { return rect(r.x + 12, r.y + 12, 36, 34); }
static Rect url_box(Rect r) { return rect(r.x + 56, r.y + 12, r.w - 68, 34); }

static void draw(Window *win, Canvas *c, Rect r)
{
    Web *w = win->state;
    if (w->laid_w != r.w - 64 && !w->loading) layout(w, r.w - 64);
    ui_button(c, back_btn(r), "<", 0, 0);
    ui_textfield(c, url_box(r), w->editing ? w->field : w->url, w->editing, "Address");
    gfx_fill(c, rect(r.x, r.y + BAR, r.w, 1), RGBA(255, 255, 255, 20));
    Rect body = rect(r.x, r.y + BAR + 1, r.w, r.h - BAR - 28);
    Rect clip = c->clip;
    c->clip = rect_intersect(clip, body);
    if (w->loading) {
        gfx_text_center(c, &font_semi16, body, "Loading...", g_theme.subtext);
    } else {
        int y = body.y + 16 - w->scroll;
        for (int i = 0; i < w->nlines; i++) {
            Line *l = &w->lines[i];
            int lh = l->kind == 1 ? 34 : 22;
            if (y + lh > body.y && y < body.y + body.h) {
                const Font *f = l->kind == 1 ? &font_semi20 : &font_ui14;
                Color col = l->kind == 2 ? g_theme.accent : l->kind == 3 ? g_theme.subtext : g_theme.text;
                gfx_text(c, f, body.x + 32, y + (l->kind == 1 ? 24 : 16), l->text, col);
            }
            y += lh;
        }
    }
    c->clip = clip;
    gfx_text(c, &font_ui12, r.x + 14, r.y + r.h - 9, w->status, g_theme.subtext);
}

static int line_at(Web *w, Rect r, int py)
{
    int y = r.y + BAR + 1 + 16 - w->scroll;
    for (int i = 0; i < w->nlines; i++) {
        int lh = w->lines[i].kind == 1 ? 34 : 22;
        if (py >= y && py < y + lh) return i;
        y += lh;
    }
    return -1;
}

static void event(Window *win, const Event *e, int lx, int ly)
{
    (void)lx; (void)ly;
    Web *w = win->state;
    Rect r = wm_content(win);
    if (e->type == EV_WHEEL) {
        int total = 0;
        for (int i = 0; i < w->nlines; i++) total += w->lines[i].kind == 1 ? 34 : 22;
        w->scroll = CLAMP(w->scroll - e->wheel * 66, 0, MAX(0, total - (r.h - BAR - 60)));
        wm_damage_window(win);
        return;
    }
    if (e->type == EV_KEY && e->down) {
        if (w->editing) {
            size_t n = strlen(w->field);
            if (e->key == KEY_ENTER) go(w, w->field, 1);
            else if (e->key == KEY_ESC) w->editing = 0;
            else if (e->key == KEY_BACKSPACE) { if (n) w->field[n - 1] = 0; }
            else if (e->key >= 32 && e->key < 127 && n < sizeof w->field - 1) { w->field[n] = (char)e->key; w->field[n + 1] = 0; }
        } else if (e->key == KEY_PGDN || e->key == KEY_DOWN || e->key == ' ') w->scroll += e->key == KEY_DOWN ? 44 : r.h - 120;
        else if (e->key == KEY_PGUP || e->key == KEY_UP) w->scroll = MAX(0, w->scroll - (e->key == KEY_UP ? 44 : r.h - 120));
        else if ((e->mods & MOD_CTRL) && (e->key == 'l' || e->key == 'L')) { w->editing = 1; w->field[0] = 0; }
        else if (e->key == KEY_F5) go(w, w->url, 0);
        wm_damage_window(win);
        return;
    }
    if (e->type != EV_BUTTON || !e->down || e->button != BTN_LEFT) return;
    if (rect_contains(url_box(r), e->x, e->y)) { w->editing = 1; snprintf(w->field, sizeof w->field, "%s", w->url); }
    else if (rect_contains(back_btn(r), e->x, e->y)) {
        if (w->nhist) { char *u = w->hist[--w->nhist]; go(w, u, 0); free(u); }
    } else {
        w->editing = 0;
        int i = line_at(w, r, e->y);
        if (i >= 0 && w->lines[i].kind == 2) {
            int n = atoi(w->lines[i].text + 1);
            if (n >= 1 && n <= w->nlinks) go(w, w->links[n - 1], 1);
        }
    }
    wm_damage_window(win);
}

static void tick(Window *win)
{
    Web *w = win->state;
    if (w->loading == 1) { w->loading = 2; wm_damage_window(win); }
    else if (w->loading == 2) { load(w); w->loading = 0; wm_damage_window(win); }
}

static void close_web(Window *win)
{
    Web *w = win->state;
    clear_lines(w);
    for (int i = 0; i < w->nlinks; i++) free(w->links[i]);
    for (int i = 0; i < w->nhist; i++) free(w->hist[i]);
    free(w->text);
    free(w);
}

static const WindowOps ops = { draw, event, tick, close_web };

void web_open(const char *url)
{
    Web *w = calloc(1, sizeof *w);
    if (!w) return;
    Window *win = wm_open("Web", "web", 1000, 720, &ops, w);
    if (!win) { free(w); return; }
    go(w, url, 0);
    wm_focus(win);
}

void web_launch(void) { web_open("http://example.com/"); }
