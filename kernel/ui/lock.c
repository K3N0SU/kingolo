#include <stdio.h>
#include <string.h>
#include "ui/ui.h"
#include "drv/rtc.h"
#include "sec/sec.h"

static int locked;
static char entry[64];
static int elen;
static int failures;
static uint64_t retry_at, shake_until;
static const char *msg;

int lock_active(void) { return locked; }

void lock_engage(void)
{
    locked = 1;
    elen = 0;
    entry[0] = 0;
    msg = NULL;
    ui_damage_all();
    kprintf("lock: engaged\n");
}

static Rect field_rect(Canvas *c) { return rect(c->w / 2 - 180, c->h / 2 + 70, 360, 46); }

void lock_draw(Canvas *c)
{
    const Canvas *bd = shell_backdrop();
    Rect cl = c->clip;
    for (int y = cl.y; y < cl.y + cl.h; y++)
        memcpy(c->px + (size_t)y * c->stride + cl.x, bd->px + (size_t)y * bd->stride + cl.x, (size_t)cl.w * 4);
    gfx_fill(c, rect(0, 0, c->w, c->h), RGBA(5, 3, 12, 110));

    DateTime t;
    rtc_read(&t);
    char clock[16], date[48];
    int h = t.hour;
    if (!g_theme.clock_24h) { h %= 12; if (!h) h = 12; }
    snprintf(clock, sizeof clock, "%d:%02d", h, t.min);
    static const char *days[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
    static const char *months[] = { "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December" };
    snprintf(date, sizeof date, "%s, %s %d", days[t.weekday % 7], months[(t.month + 11) % 12], t.day);
    int cx = c->w / 2, top = c->h / 2 - 230;
    gfx_text_center(c, &font_light48, rect(cx - 300, top, 600, 70), clock, RGB(255, 255, 255));
    gfx_text_center(c, &font_semi16, rect(cx - 300, top + 74, 600, 24), date, RGBA(255, 255, 255, 200));

    gfx_circle(c, cx, c->h / 2 - 20, 46, color_alpha(g_theme.accent, .9f));
    char initial[2] = { g_theme.user[0] ? (char)(g_theme.user[0] & ~32) : 'K', 0 };
    gfx_text_center(c, &font_bold28, rect(cx - 46, c->h / 2 - 66, 92, 92), initial, RGB(255, 255, 255));
    gfx_text_center(c, &font_semi20, rect(cx - 200, c->h / 2 + 32, 400, 30), g_theme.user, g_theme.text);

    if (!password_is_set()) {
        Rect b = rect(cx - 110, c->h / 2 + 76, 220, 44);
        gfx_rrect(c, b, 22, RGBA(255, 255, 255, 40));
        gfx_text_center(c, &font_semi14, b, "Press Enter to unlock", g_theme.text);
        gfx_text_center(c, &font_ui13, rect(cx - 250, b.y + b.h + 14, 500, 20), "Set a password in Settings > Security to require one", g_theme.subtext);
        return;
    }
    Rect f = field_rect(c);
    if (time_ms() < shake_until) f.x += (int)((shake_until - time_ms()) / 12 % 2 ? 6 : -6);
    char dots[64];
    int n = MIN(elen, 40);
    for (int i = 0; i < n; i++) dots[i] = '*';
    dots[n] = 0;
    ui_textfield(c, f, dots, 1, "Password");
    const char *hint = msg;
    char wait[64];
    if (time_ms() < retry_at) {
        snprintf(wait, sizeof wait, "Too many attempts. Try again in %llu s", (unsigned long long)((retry_at - time_ms()) / 1000 + 1));
        hint = wait;
    }
    if (hint) gfx_text_center(c, &font_ui13, rect(cx - 250, f.y + f.h + 12, 500, 20), hint, RGB(252, 165, 165));
    else gfx_text_center(c, &font_ui13, rect(cx - 250, f.y + f.h + 12, 500, 20), "Enter to unlock", g_theme.subtext);
}

void lock_key(const Event *e)
{
    if (!e->down) return;
    if (time_ms() < retry_at) return;
    if (e->key == KEY_ENTER) {
        if (!password_is_set() || password_check(entry)) {
            locked = 0;
            failures = 0;
            kprintf("lock: unlocked\n");
        } else {
            failures++;
            msg = "Wrong password";
            shake_until = time_ms() + 300;
            if (failures >= 3) retry_at = time_ms() + 1000ull * (1u << MIN(failures - 3, 5));
            kprintf("lock: failed attempt %d\n", failures);
        }
        memset(entry, 0, sizeof entry);
        elen = 0;
    } else if (e->key == KEY_BACKSPACE) {
        if (elen) entry[--elen] = 0;
    } else if (e->key == KEY_ESC) {
        memset(entry, 0, sizeof entry);
        elen = 0;
    } else if (e->key >= 32 && e->key < 127 && elen < (int)sizeof entry - 1) {
        entry[elen++] = (char)e->key;
        entry[elen] = 0;
        msg = NULL;
    }
    ui_damage_all();
}

void lock_tick(uint64_t last_input)
{
    static uint64_t last;
    if (locked) {
        if (time_ms() - last > 1000 || time_ms() < shake_until + 50) { last = time_ms(); ui_damage_all(); }
        return;
    }
    if (g_theme.lock_minutes > 0 && password_is_set() && time_ms() - last_input > (uint64_t)g_theme.lock_minutes * 60000)
        lock_engage();
}
