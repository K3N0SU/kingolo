#include <string.h>
#include "kernel.h"
#include "mm/mm.h"
#include "drv/virtio.h"
#include "drv/input.h"
#include "drv/vinput.h"

#define MAX_TABLETS 4
#define NBUF 64

typedef struct { uint16_t type, code; uint32_t value; } VEvent;

typedef struct {
    VirtioDev dev;
    Virtq q;
    VEvent *ev;
    int maxx, maxy, ax, ay, moved;
} Tablet;

static Tablet tabs[MAX_TABLETS];
static int ntabs, buttons;
static Rect area[MAX_TABLETS];
static int nareas;

static int abs_max(VirtioDev *v, int axis)
{
    if (!v->device) return 0x7FFF;
    v->device[0] = 0x12;
    v->device[1] = (uint8_t)axis;
    __sync_synchronize();
    if (!v->device[2]) return 0x7FFF;
    int m = (int)*(volatile uint32_t *)(v->device + 12);
    return m > 0 ? m : 0x7FFF;
}

static int match(const PciDev *d, void *ctx)
{
    (void)ctx;
    if (d->vendor != 0x1AF4 || d->device != 0x1052 || ntabs == MAX_TABLETS) return 0;
    Tablet *t = &tabs[ntabs];
    if (virtio_open(d, &t->dev) || virtio_queue(&t->dev, 0, &t->q, NBUF)) return 0;
    t->maxx = abs_max(&t->dev, 0);
    t->maxy = abs_max(&t->dev, 1);
    if (!t->dev.device) return 0;
    t->dev.device[0] = 0x11;
    t->dev.device[1] = 3;
    __sync_synchronize();
    int has_abs = t->dev.device[2] != 0;
    if (!has_abs) {
        t->dev.common[0x14] = 0;
        return 0;
    }
    t->ev = pmm_alloc(1);
    if (!t->ev) return 0;
    for (int i = 0; i < t->q.size; i++) {
        t->q.desc[i] = (VqDesc){ (uintptr_t)&t->ev[i], sizeof(VEvent), VQ_WRITE, 0 };
        virtq_push(&t->q, (uint16_t)i);
    }
    virtio_ready(&t->dev);
    virtq_kick(&t->q);
    ntabs++;
    return 0;
}

int vinput_init(const Rect *screens, int n)
{
    nareas = MIN(n, MAX_TABLETS);
    for (int i = 0; i < nareas; i++) area[i] = screens[i];
    pci_scan(match, NULL);
    if (ntabs) kprintf("vinput: %d virtio tablet%s\n", ntabs, ntabs == 1 ? "" : "s");
    return ntabs;
}

int vinput_count(void) { return ntabs; }

int vinput_poll(Event *e, int *mx, int *my)
{
    for (int i = 0; i < ntabs; i++) {
        Tablet *t = &tabs[i];
        Rect a = i < nareas ? area[i] : area[0];
        uint32_t id;
        while (virtq_pop(&t->q, &id, NULL)) {
            VEvent v = t->ev[id % NBUF];
            virtq_push(&t->q, (uint16_t)id);
            virtq_kick(&t->q);
            if (v.type == 3) {
                if (v.code == 0) t->ax = (int)v.value;
                else if (v.code == 1) t->ay = (int)v.value;
                t->moved = 1;
            } else if (v.type == 1) {
                int b = v.code == 0x110 ? BTN_LEFT : v.code == 0x111 ? BTN_RIGHT : v.code == 0x112 ? BTN_MIDDLE : 0;
                if (v.code == 0x150 || v.code == 0x151) {
                    if (!v.value) continue;
                    e->wheel = v.code == 0x151 ? -1 : 1;
                    return EV_WHEEL;
                }
                if (!b) continue;
                if (t->moved) {
                    *mx = a.x + (int)((int64_t)t->ax * (a.w - 1) / MAX(1, t->maxx));
                    *my = a.y + (int)((int64_t)t->ay * (a.h - 1) / MAX(1, t->maxy));
                    t->moved = 0;
                }
                if (v.value) buttons |= b;
                else buttons &= ~b;
                e->button = b;
                e->down = v.value != 0;
                return EV_BUTTON;
            } else if (v.type == 2 && v.code == 8) {
                e->wheel = (int32_t)v.value > 0 ? -1 : 1;
                return EV_WHEEL;
            } else if (v.type == 0 && t->moved) {
                t->moved = 0;
                int nx = a.x + (int)((int64_t)t->ax * (a.w - 1) / MAX(1, t->maxx));
                int ny = a.y + (int)((int64_t)t->ay * (a.h - 1) / MAX(1, t->maxy));
                if (nx != *mx || ny != *my) {
                    *mx = nx;
                    *my = ny;
                    return EV_MOVE;
                }
            }
        }
    }
    return 0;
}
