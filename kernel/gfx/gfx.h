#ifndef GFX_H
#define GFX_H
#include <stdint.h>
#include "gfx/font.h"

typedef uint32_t Color;
typedef struct { int x, y, w, h; } Rect;
typedef struct {
    uint32_t *px;
    int w, h, stride;
    Rect clip;
} Canvas;

#define RGBA(r, g, b, a) ((Color)(((uint32_t)(a) << 24) | ((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b)))
#define RGB(r, g, b) RGBA(r, g, b, 255)
#define CA(c) ((c) >> 24)
#define CR(c) (((c) >> 16) & 255)
#define CG(c) (((c) >> 8) & 255)
#define CB(c) ((c) & 255)

static inline Rect rect(int x, int y, int w, int h) { Rect r = { x, y, w, h }; return r; }
Rect rect_intersect(Rect a, Rect b);
Rect rect_union(Rect a, Rect b);
int rect_empty(Rect r);
int rect_contains(Rect r, int x, int y);
Rect rect_inset(Rect r, int d);

Color color_alpha(Color c, float a);
Color color_lerp(Color a, Color b, float t);
Color color_hex(const char *s, Color fallback);

Canvas canvas_new(int w, int h);
void canvas_free(Canvas *c);
void canvas_reset_clip(Canvas *c);

void gfx_fill(Canvas *c, Rect r, Color col);
void gfx_rrect(Canvas *c, Rect r, float radius, Color col);
void gfx_rrect_border(Canvas *c, Rect r, float radius, float width, Color col);
void gfx_rrect_vgrad(Canvas *c, Rect r, float radius, Color top, Color bottom);
void gfx_rrect_hgrad(Canvas *c, Rect r, float radius, Color left, Color right);
void gfx_glass(Canvas *c, Rect r, float radius, const Canvas *backdrop, Color tint);
typedef struct {
    float bevel;
    float refraction;
    float chroma;
    float specular;
    float frost;
    float saturation;
    float light_deg;
} LiquidStyle;
void gfx_glass_grad(Canvas *c, Rect r, float radius, const Canvas *backdrop, Color tint, Color top, Color bottom);
void gfx_backdrop_changed(void);
void gfx_liquid(Canvas *c, Rect r, float radius, const Canvas *sharp, const Canvas *blurred, Color tint, const LiquidStyle *st);
void gfx_shadow(Canvas *c, Rect r, float radius, float spread, Color col);
void gfx_circle(Canvas *c, float cx, float cy, float rad, Color col);
void gfx_ring(Canvas *c, float cx, float cy, float rad, float width, Color col);
void gfx_line(Canvas *c, float x0, float y0, float x1, float y1, float width, Color col);
void gfx_blit(Canvas *dst, int x, int y, const Canvas *src);
void gfx_blur(Canvas *c, int radius, int passes);

int gfx_text(Canvas *c, const Font *f, int x, int baseline, const char *s, Color col);
int gfx_text_n(Canvas *c, const Font *f, int x, int baseline, const char *s, int n, Color col);
int text_width(const Font *f, const char *s);
int text_width_n(const Font *f, const char *s, int n);
void gfx_text_center(Canvas *c, const Font *f, Rect r, const char *s, Color col);

#endif
