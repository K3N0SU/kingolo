#ifndef DRV_DISPLAY_H
#define DRV_DISPLAY_H
#include "gfx/gfx.h"

void display_init(void);
Canvas *display_canvas(void);
void display_present(Rect r);
int display_w(void);
int display_h(void);

#endif
