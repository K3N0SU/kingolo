#include <string.h>
#include "kernel.h"
#include "mm/mm.h"
#include "drv/virtio.h"
#include "drv/vgpu.h"

enum {
    GET_DISPLAY_INFO = 0x0100, RESOURCE_CREATE_2D = 0x0101, SET_SCANOUT = 0x0103, RESOURCE_FLUSH = 0x0104,
    TRANSFER_TO_HOST_2D = 0x0105, RESOURCE_ATTACH_BACKING = 0x0106, OK_NODATA = 0x1100, OK_DISPLAY_INFO = 0x1101,
};

typedef struct { uint32_t type, flags; uint64_t fence; uint32_t ctx; uint8_t ring, pad[3]; } Hdr;
typedef struct { uint32_t x, y, w, h; } GRect;
typedef struct { Hdr h; struct { GRect r; uint32_t enabled, flags; } pm[16]; } DisplayInfo;
typedef struct { Hdr hd; uint32_t id, format, w, h; } Create2D;
typedef struct { Hdr h; uint32_t id, n; uint64_t addr; uint32_t len, pad; } Attach;
typedef struct { Hdr h; GRect r; uint32_t scanout, id; } Scanout;
typedef struct { Hdr h; GRect r; uint64_t off; uint32_t id, pad; } Transfer;
typedef struct { Hdr h; GRect r; uint32_t id, pad; } Flush;

#define SLOTS 8
static VirtioDev dev;
static Virtq ctrl;
static uint8_t *bufs;
static int ok, nheads, fb_w, fb_h;
static Rect heads[VGPU_MAX_HEADS];
static uint32_t *fb;

static uint8_t *req_of(int s) { return bufs + (size_t)s * 512; }
static uint8_t *resp_of(int s) { return bufs + (size_t)s * 512 + 384; }

static void queue_cmd(int s, const void *req, size_t n, size_t rn)
{
    memcpy(req_of(s), req, n);
    memset(resp_of(s), 0, rn);
    VqDesc *d = &ctrl.desc[s * 2];
    d[0] = (VqDesc){ (uintptr_t)req_of(s), (uint32_t)n, VQ_NEXT, (uint16_t)(s * 2 + 1) };
    d[1] = (VqDesc){ (uintptr_t)resp_of(s), (uint32_t)rn, VQ_WRITE, 0 };
    virtq_push(&ctrl, (uint16_t)(s * 2));
}

static int wait_all(int n)
{
    int got = 0;
    for (long spin = 0; got < n && spin < 200000000L; spin++) {
        if (virtq_pop(&ctrl, NULL, NULL)) got++;
        else __asm__ volatile("pause");
    }
    return got == n ? 0 : -1;
}

static uint32_t run(const void *req, size_t n, void *resp, size_t rn)
{
    queue_cmd(0, req, n, rn);
    virtq_kick(&ctrl);
    if (wait_all(1)) return 0;
    if (resp) memcpy(resp, resp_of(0), rn);
    return ((Hdr *)resp_of(0))->type;
}

static int match(const PciDev *d, void *ctx)
{
    if (d->vendor != 0x1AF4 || d->device != 0x1050) return 0;
    *(PciDev *)ctx = *d;
    return 1;
}

int vgpu_init(void)
{
    PciDev pd;
    if (!pci_scan(match, &pd) || pd.vendor != 0x1AF4) return -1;
    if (virtio_open(&pd, &dev) || virtio_queue(&dev, 0, &ctrl, 64)) {
        kprintf("vgpu: device found but setup failed\n");
        return -1;
    }
    virtio_ready(&dev);
    bufs = pmm_alloc(2);
    if (!bufs) return -1;
    uint32_t scanouts = dev.device ? *(volatile uint32_t *)(dev.device + 8) : 1;
    static DisplayInfo di;
    Hdr q = { .type = GET_DISPLAY_INFO };
    if (run(&q, sizeof q, &di, sizeof di) != OK_DISPLAY_INFO) {
        kprintf("vgpu: no display info\n");
        return -1;
    }
    int w0 = di.pm[0].r.w >= 640 ? (int)di.pm[0].r.w : 1920, h0 = di.pm[0].r.h >= 480 ? (int)di.pm[0].r.h : 1080;
    nheads = (int)MIN(scanouts, (uint32_t)VGPU_MAX_HEADS);
    if (nheads < 1) nheads = 1;
    int x = 0;
    fb_h = 0;
    for (int i = 0; i < nheads; i++) {
        int w = w0, h = h0;
        if (i && di.pm[i].enabled && di.pm[i].r.w >= 640 && di.pm[i].r.h >= 480) {
            w = (int)di.pm[i].r.w;
            h = (int)di.pm[i].r.h;
        }
        heads[i] = rect(x, 0, w, h);
        x += w;
        fb_h = MAX(fb_h, h);
    }
    fb_w = x;
    size_t bytes = (size_t)fb_w * fb_h * 4;
    fb = pmm_alloc((bytes + 4095) / 4096);
    if (!fb) return -1;
    memset(fb, 0, bytes);
    Create2D c = { { .type = RESOURCE_CREATE_2D }, 1, 2, (uint32_t)fb_w, (uint32_t)fb_h };
    Hdr r;
    if (run(&c, sizeof c, &r, sizeof r) != OK_NODATA) return -1;
    Attach a = { { .type = RESOURCE_ATTACH_BACKING }, 1, 1, (uintptr_t)fb, (uint32_t)bytes, 0 };
    if (run(&a, sizeof a, &r, sizeof r) != OK_NODATA) return -1;
    for (int i = 0; i < nheads; i++) {
        Scanout s = { { .type = SET_SCANOUT }, { (uint32_t)heads[i].x, 0, (uint32_t)heads[i].w, (uint32_t)heads[i].h }, (uint32_t)i, 1 };
        if (run(&s, sizeof s, &r, sizeof r) != OK_NODATA) return -1;
    }
    ok = 1;
    kprintf("vgpu: virtio-gpu, %d head%s, desktop %dx%d\n", nheads, nheads == 1 ? "" : "s", fb_w, fb_h);
    for (int i = 0; i < nheads; i++) kprintf("vgpu: head %d at %d,%d %dx%d\n", i, heads[i].x, heads[i].y, heads[i].w, heads[i].h);
    return 0;
}

int vgpu_active(void) { return ok; }
uint32_t *vgpu_framebuffer(int *w, int *h)
{
    *w = fb_w;
    *h = fb_h;
    return fb;
}

int vgpu_heads(Rect *out, int max)
{
    int n = MIN(nheads, max);
    for (int i = 0; i < n; i++) out[i] = heads[i];
    return n;
}

void vgpu_present(const Rect *rs, int n)
{
    if (!ok) return;
    while (n > 0) {
        int k = MIN(n, SLOTS / 2), s = 0;
        for (int i = 0; i < k; i++) {
            Rect r = rs[i];
            GRect g = { (uint32_t)r.x, (uint32_t)r.y, (uint32_t)r.w, (uint32_t)r.h };
            Transfer t = { { .type = TRANSFER_TO_HOST_2D }, g, ((uint64_t)r.y * fb_w + r.x) * 4, 1, 0 };
            Flush f = { { .type = RESOURCE_FLUSH }, g, 1, 0 };
            queue_cmd(s++, &t, sizeof t, sizeof(Hdr));
            queue_cmd(s++, &f, sizeof f, sizeof(Hdr));
        }
        virtq_kick(&ctrl);
        wait_all(s);
        rs += k;
        n -= k;
    }
}
