#include "kernel.h"
#include "arch/cpu.h"
#include "arch/io.h"
#include "drv/input.h"
#include "drv/vinput.h"
#include "drv/display.h"

#define RING 256
static volatile uint8_t kbuf[RING], mbuf[RING];
static volatile unsigned khead, ktail, mhead, mtail;

static int sw = 1920, sh = 1080;
static int mx, my, mbuttons, mods;
static int vmmouse;
static uint8_t packet[4];
static int pkt_n;
static int e0;

static void ring_put(volatile uint8_t *b, volatile unsigned *head, uint8_t v)
{
    b[*head % RING] = v;
    (*head)++;
}

static void drain_controller(void)
{
    for (int guard = 0; guard < 64; guard++) {
        uint8_t st = inb(0x64);
        if (!(st & 1)) break;
        uint8_t v = inb(0x60);
        if (st & 0x20) ring_put(mbuf, &mhead, v);
        else ring_put(kbuf, &khead, v);
    }
}

static void irq_kbd(void) { drain_controller(); }
static void irq_mouse(void) { drain_controller(); }

static void wait_write(void) { for (int i = 0; i < 100000 && (inb(0x64) & 2); i++) {} }
static int wait_read(void) { for (int i = 0; i < 100000; i++) if (inb(0x64) & 1) return 1; return 0; }
static void ctl_cmd(uint8_t c) { wait_write(); outb(0x64, c); }
static void ctl_data(uint8_t d) { wait_write(); outb(0x60, d); }
static uint8_t ctl_read(void) { return wait_read() ? inb(0x60) : 0; }
static void mouse_cmd(uint8_t c) { ctl_cmd(0xD4); ctl_data(c); ctl_read();  }

#define VMW_MAGIC 0x564D5868u
#define VMW_PORT 0x5658
enum { VM_GETVERSION = 10, VM_DATA = 39, VM_STATUS = 40, VM_COMMAND = 41 };

typedef struct { uint32_t a, b, c, d; } Regs4;
static Regs4 backdoor(uint32_t cmd, uint32_t arg)
{
    Regs4 r;
    __asm__ volatile("inl %%dx, %%eax"
                     : "=a"(r.a), "=b"(r.b), "=c"(r.c), "=d"(r.d)
                     : "a"(VMW_MAGIC), "b"(arg), "c"(cmd), "d"(VMW_PORT)
                     : "memory");
    return r;
}

static int vmmouse_init(void)
{
    Regs4 v = backdoor(VM_GETVERSION, ~0u);
    if (v.b != VMW_MAGIC) return 0;
    backdoor(VM_COMMAND, 0x45414552u);
    Regs4 s = backdoor(VM_STATUS, 0);
    if ((s.a & 0xFFFF) == 0) return 0;
    Regs4 id = backdoor(VM_DATA, 1);
    if (id.a != 0x3442554Au) return 0;
    backdoor(VM_COMMAND, 0x53424152u);
    return 1;
}

void input_init(int screen_w, int screen_h)
{
    sw = screen_w;
    sh = screen_h;
    mx = sw / 2;
    my = sh / 2;

    ctl_cmd(0xAD);
    ctl_cmd(0xA7);
    while (inb(0x64) & 1) inb(0x60);
    ctl_cmd(0x20);
    uint8_t cfg = ctl_read();
    cfg |= 0x03;
    cfg &= (uint8_t)~0x30;
    ctl_cmd(0x60);
    ctl_data(cfg);
    ctl_cmd(0xAE);
    ctl_cmd(0xA8);
    mouse_cmd(0xF6);
    mouse_cmd(0xF4);
    ctl_data(0xF4);
    ctl_read();

    irq_set_handler(1, irq_kbd);
    irq_set_handler(12, irq_mouse);
    vmmouse = vmmouse_init();
    {
        Rect scr[4];
        int n = display_screens(scr, 4);
        if (vinput_init(scr, n)) vmmouse = 0;
    }
    kprintf("input: ps/2 ready, pointer %s\n", input_pointer_kind());
}

const char *input_pointer_kind(void) { return vinput_count() ? "absolute (virtio tablet per screen)" : vmmouse ? "absolute (vmmouse)" : "relative (ps/2)"; }
int input_mouse_x(void) { return mx; }
int input_mouse_y(void) { return my; }
int input_mods(void) { return mods; }

static const char sc_lower[128] = {
    0, 27, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', 8, 9,
    'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', 10, 0, 'a', 's',
    'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`', 0, '\\', 'z', 'x', 'c', 'v',
    'b', 'n', 'm', ',', '.', '/', 0, '*', 0, ' ',
};
static const char sc_upper[128] = {
    0, 27, '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', 8, 9,
    'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', 10, 0, 'A', 'S',
    'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~', 0, '|', 'Z', 'X', 'C', 'V',
    'B', 'N', 'M', '<', '>', '?', 0, '*', 0, ' ',
};

static int fill(Event *e, int type)
{
    e->type = type;
    e->mods = mods;
    e->x = mx;
    e->y = my;
    return 1;
}

static int key_event(uint8_t sc, Event *e)
{
    if (sc == 0xE0) { e0 = 1; return 0; }
    int up = sc & 0x80;
    uint8_t code = sc & 0x7F;
    int ext = e0;
    e0 = 0;

    int bit = 0;
    if (code == 0x2A || code == 0x36) bit = MOD_SHIFT;
    else if (code == 0x1D) bit = MOD_CTRL;
    else if (code == 0x38) bit = MOD_ALT;
    else if (ext && (code == 0x5B || code == 0x5C)) bit = MOD_SUPER;
    if (bit) {
        if (up) mods &= ~bit;
        else mods |= bit;
        if (bit == MOD_SUPER) { e->key = KEY_SUPER; e->down = !up; return fill(e, EV_KEY); }
        return 0;
    }

    int key = 0;
    if (ext) {
        switch (code) {
        case 0x48: key = KEY_UP; break;
        case 0x50: key = KEY_DOWN; break;
        case 0x4B: key = KEY_LEFT; break;
        case 0x4D: key = KEY_RIGHT; break;
        case 0x47: key = KEY_HOME; break;
        case 0x4F: key = KEY_END; break;
        case 0x49: key = KEY_PGUP; break;
        case 0x51: key = KEY_PGDN; break;
        case 0x53: key = KEY_DELETE; break;
        case 0x52: key = KEY_INSERT; break;
        case 0x1C: key = KEY_ENTER; break;
        case 0x35: key = '/'; break;
        default: return 0;
        }
    } else if (code >= 0x3B && code <= 0x44) {
        key = KEY_F1 + (code - 0x3B);
    } else if (code == 0x57 || code == 0x58) {
        key = KEY_F11 + (code - 0x57);
    } else {
        key = (mods & MOD_SHIFT) ? sc_upper[code] : sc_lower[code];
        if (!key) return 0;
    }
    e->key = key;
    e->down = !up;
    return fill(e, EV_KEY);
}

static int vmmouse_event(Event *e)
{
    Regs4 s = backdoor(VM_STATUS, 0);
    if ((s.a & 0xFFFF0000u) == 0xFFFF0000u) {
        vmmouse = vmmouse_init();
        return 0;
    }
    if ((s.a & 0xFFFF) < 4) return 0;
    Regs4 d = backdoor(VM_DATA, 4);
    int nx = (int)((uint64_t)(d.b & 0xFFFF) * (uint64_t)sw / 65536);
    int ny = (int)((uint64_t)(d.c & 0xFFFF) * (uint64_t)sh / 65536);
    int wheel = (int8_t)(d.d & 0xFF);
    int btn = (d.a & 0x20 ? BTN_LEFT : 0) | (d.a & 0x10 ? BTN_RIGHT : 0) | (d.a & 0x08 ? BTN_MIDDLE : 0);
    if (btn != mbuttons) {
        int changed = btn ^ mbuttons;
        int which = changed & BTN_LEFT ? BTN_LEFT : changed & BTN_RIGHT ? BTN_RIGHT : BTN_MIDDLE;
        mx = nx, my = ny;
        mbuttons ^= which;
        e->button = which;
        e->down = (mbuttons & which) != 0;
        return fill(e, EV_BUTTON);
    }
    if (wheel) {
        mx = nx, my = ny;
        e->wheel = wheel > 0 ? -1 : 1;
        return fill(e, EV_WHEEL);
    }
    if (nx != mx || ny != my) {
        mx = nx, my = ny;
        return fill(e, EV_MOVE);
    }
    return 0;
}

static int ps2_mouse_byte(uint8_t b, Event *e)
{
    if (pkt_n == 0 && !(b & 0x08)) return 0;
    packet[pkt_n++] = b;
    if (pkt_n < 3) return 0;
    pkt_n = 0;
    if (vmmouse) return 0;
    int dx = packet[1] - ((packet[0] << 4) & 0x100);
    int dy = packet[2] - ((packet[0] << 3) & 0x100);
    int btn = packet[0] & 7;
    mx = CLAMP(mx + dx, 0, sw - 1);
    my = CLAMP(my - dy, 0, sh - 1);
    if (btn != mbuttons) {
        int changed = btn ^ mbuttons;
        int which = changed & 1 ? BTN_LEFT : changed & 2 ? BTN_RIGHT : BTN_MIDDLE;
        mbuttons ^= which;
        e->button = which;
        e->down = (mbuttons & which) != 0;
        return fill(e, EV_BUTTON);
    }
    return (dx || dy) ? fill(e, EV_MOVE) : 0;
}

int input_poll(Event *e)
{
    uint64_t f = irq_save();
    drain_controller();
    irq_restore(f);

    while (ktail != khead) {
        uint8_t b = kbuf[ktail % RING];
        ktail++;
        if (key_event(b, e)) return 1;
    }
    while (mtail != mhead) {
        uint8_t b = mbuf[mtail % RING];
        mtail++;
        if (ps2_mouse_byte(b, e)) return 1;
    }
    if (vmmouse && vmmouse_event(e)) return 1;
    if (vinput_count()) {
        int t = vinput_poll(e, &mx, &my);
        if (t) {
            if (t == EV_BUTTON) mbuttons = e->down ? (mbuttons | e->button) : (mbuttons & ~e->button);
            return fill(e, t);
        }
    }
    e->type = EV_NONE;
    return 0;
}
