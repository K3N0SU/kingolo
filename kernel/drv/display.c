#include <string.h>
#include "kernel.h"
#include "drv/display.h"
#include "drv/vgpu.h"

static Canvas back;
static Rect screens[VGPU_MAX_HEADS];
static int nscreens;

void display_init(void)
{
    if (vgpu_init() == 0) {
        int w, h;
        back.px = vgpu_framebuffer(&w, &h);
        back.w = w;
        back.h = h;
        back.stride = w;
        canvas_reset_clip(&back);
        nscreens = vgpu_heads(screens, VGPU_MAX_HEADS);
        return;
    }
    back = canvas_new((int)g_boot->width, (int)g_boot->height);
    screens[0] = rect(0, 0, back.w, back.h);
    nscreens = 1;
    extern int framebuffer_enable_wc(void);
    framebuffer_enable_wc();
    kprintf("display: %ux%u pitch %u %s\n", g_boot->width, g_boot->height, g_boot->pitch, g_boot->bgr ? "BGRX" : "RGBX");
}

Canvas *display_canvas(void) { return &back; }
int display_w(void) { return back.w; }
int display_h(void) { return back.h; }

int display_screens(Rect *out, int max)
{
    int n = MIN(nscreens, max);
    for (int i = 0; i < n; i++) out[i] = screens[i];
    return n;
}

void display_present_many(const Rect *rs, int n)
{
    if (vgpu_active()) {
        Rect clipped[32];
        int k = 0;
        for (int i = 0; i < n && k < 32; i++) {
            Rect r = rect_intersect(rs[i], rect(0, 0, back.w, back.h));
            if (!rect_empty(r)) clipped[k++] = r;
        }
        vgpu_present(clipped, k);
        return;
    }
    for (int i = 0; i < n; i++) display_present(rs[i]);
}

void display_present(Rect r)
{
    r = rect_intersect(r, rect(0, 0, back.w, back.h));
    if (rect_empty(r)) return;
    if (vgpu_active()) {
        vgpu_present(&r, 1);
        return;
    }
    for (int y = r.y; y < r.y + r.h; y++) {
        uint32_t *src = back.px + (size_t)y * back.stride + r.x;
        uint32_t *dst = g_boot->fb + (size_t)y * g_boot->pitch + r.x;
        if (g_boot->bgr) {
            memcpy(dst, src, (size_t)r.w * 4);
        } else {
            for (int x = 0; x < r.w; x++) {
                uint32_t p = src[x];
                dst[x] = (p & 0xFF00FF00u) | (p & 0xFF) << 16 | (p >> 16 & 0xFF);
            }
        }
    }
}
