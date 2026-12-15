#ifndef GFX_IMAGE_H
#define GFX_IMAGE_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t *px;
    int w, h;
} Image;

int image_decode(const void *data, size_t len, Image *out, char *err);
int image_is_supported(const char *name);
void image_free(Image *img);

#endif
