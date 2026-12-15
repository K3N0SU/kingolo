#include <string.h>
#include "kernel.h"
#include "drv/display.h"

static Canvas back;

void display_init(void)
{
    back = canvas_new((int)g_boot->width, (int)g_boot->height);
    extern int framebuffer_enable_wc(void);
    framebuffer_enable_wc();
    kprintf("display: %ux%u pitch %u %s\n", g_boot->width, g_boot->height, g_boot->pitch, g_boot->bgr ? "BGRX" : "RGBX");
}

Canvas *display_canvas(void) { return &back; }
int display_w(void) { return back.w; }
int display_h(void) { return back.h; }

void display_present(Rect r)
{
    r = rect_intersect(r, rect(0, 0, back.w, back.h));
    if (rect_empty(r)) return;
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
