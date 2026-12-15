#ifndef DRV_VINPUT_H
#define DRV_VINPUT_H
#include "gfx/gfx.h"
#include "drv/input.h"

int vinput_init(const Rect *screens, int n);
int vinput_count(void);
int vinput_poll(Event *e, int *mx, int *my);

#endif
