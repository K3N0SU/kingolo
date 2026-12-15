#ifndef GFX_WALLPAPER_H
#define GFX_WALLPAPER_H
#include "gfx/gfx.h"

typedef struct {
    char style[16];
    char image[96];
    int fit;
    unsigned seed;
    float tint;

    Color sky_top, sky_mid, sky_low, ring_color, glow_color;
    Color grad_a, grad_b, grad_c;
    float grad_angle;

    int ring, ranges, mountain, forest, lake;
    float ring_size, ring_x, ring_y, ring_glow;
    float stars, clouds;
    float horizon;
    float mountain_height, snow;
    float forest_density;
    float ripples;
    float vignette;
    float dim;
} WallParams;

void wall_defaults(WallParams *p);
int wall_set(WallParams *p, const char *key, const char *s, double n, int b);
extern char wall_error[128];
void wallpaper_render(Canvas *c, const WallParams *p, Color accent);

#endif
