#ifndef DRV_VGPU_H
#define DRV_VGPU_H
#include "gfx/gfx.h"

#define VGPU_MAX_HEADS 4

int vgpu_init(void);
int vgpu_active(void);
uint32_t *vgpu_framebuffer(int *w, int *h);
int vgpu_heads(Rect *out, int max);
void vgpu_present(const Rect *rs, int n);

#endif
