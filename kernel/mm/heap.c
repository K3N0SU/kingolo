#include <stdlib.h>
#include <string.h>
#include "kernel.h"
#include "mm/mm.h"

#define HDR 16
#define TAG_USED 0x55534544u
#define TAG_FREE 0x46524545u
#define SMALL_MAX (512 + HDR)
#define NBINS (SMALL_MAX / 16 + 1)
#define ARENA_MIN (8u << 20)

typedef struct Block {
    size_t size;
    uint32_t tag, pad;
} Block;

typedef struct FreeNode {
    Block hdr;
    struct FreeNode *next;
} FreeNode;

static FreeNode *bins[NBINS];
static FreeNode *large;
static char *wild, *wild_end;
static HeapStats st;

static void *carve(size_t sz)
{
    if (wild + sz > wild_end) {
        size_t rest = (size_t)(wild_end - wild);
        if (rest >= 64) {
            Block *b = (Block *)wild;
            b->size = rest;
            b->tag = TAG_USED;
            st.used += rest;
            free((char *)b + HDR);
        }
        size_t bytes = sz > ARENA_MIN ? (sz + 4095) & ~(size_t)4095 : ARENA_MIN;
        char *a = pmm_alloc(bytes / 4096);
        if (!a) return NULL;
        st.reserved += bytes;
        wild = a;
        wild_end = a + bytes;
    }
    Block *b = (Block *)wild;
    wild += sz;
    b->size = sz;
    return b;
}

void *malloc(size_t n)
{
    if (n == 0) n = 1;
    if (n > ((size_t)1 << 40)) return NULL;
    size_t sz = ((n + 15) & ~(size_t)15) + HDR;
    Block *b = NULL;

    if (sz <= SMALL_MAX) {
        FreeNode *f = bins[sz / 16];
        if (f) {
            bins[sz / 16] = f->next;
            b = &f->hdr;
        }
    } else {
        FreeNode **link = &large;
        for (FreeNode *f = large; f; link = &f->next, f = f->next) {
            if (f->hdr.size < sz) continue;
            *link = f->next;
            b = &f->hdr;
            size_t rest = b->size - sz;
            if (rest >= SMALL_MAX + 64) {
                Block *tail = (Block *)((char *)b + sz);
                tail->size = rest;
                tail->tag = TAG_USED;
                b->size = sz;
                st.used += rest;
                free((char *)tail + HDR);
            }
            break;
        }
    }
    if (!b) b = carve(sz);
    if (!b) return NULL;
    b->tag = TAG_USED;
    st.used += b->size;
    st.allocs++;
    return (char *)b + HDR;
}

void free(void *p)
{
    if (!p) return;
    Block *b = (Block *)((char *)p - HDR);
    if (b->tag != TAG_USED) panic("heap: bad free of %p (tag %08x)", p, b->tag);
    b->tag = TAG_FREE;
    st.used -= b->size;
    st.frees++;
    FreeNode *f = (FreeNode *)b;

    if (b->size <= SMALL_MAX) {
        f->next = bins[b->size / 16];
        bins[b->size / 16] = f;
        return;
    }

    FreeNode *prev = NULL, *cur = large;
    while (cur && cur < f) {
        prev = cur;
        cur = cur->next;
    }
    f->next = cur;
    if (prev) prev->next = f;
    else large = f;
    if (cur && (char *)f + f->hdr.size == (char *)cur) {
        f->hdr.size += cur->hdr.size;
        f->next = cur->next;
    }
    if (prev && (char *)prev + prev->hdr.size == (char *)f) {
        prev->hdr.size += f->hdr.size;
        prev->next = f->next;
    }
}

void *calloc(size_t n, size_t sz)
{
    if (sz && n > ((size_t)-1) / sz) return NULL;
    void *p = malloc(n * sz);
    if (p) memset(p, 0, n * sz);
    return p;
}

void *realloc(void *p, size_t n)
{
    if (!p) return malloc(n);
    if (!n) {
        free(p);
        return NULL;
    }
    Block *b = (Block *)((char *)p - HDR);
    if (b->tag != TAG_USED) panic("heap: bad realloc of %p", p);
    size_t have = b->size - HDR;
    if (n <= have) return p;
    void *q = malloc(n + n / 2);
    if (!q) return NULL;
    memcpy(q, p, have);
    free(p);
    return q;
}

HeapStats heap_stats(void) { return st; }
