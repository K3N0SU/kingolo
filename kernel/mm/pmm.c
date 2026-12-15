#include "kernel.h"
#include "mm/mm.h"

static int region;
static uint64_t cursor;

void pmm_init(void)
{
    region = 0;
    cursor = g_boot->nfree ? g_boot->free[0].base : 0;
    uint64_t total = 0;
    for (int i = 0; i < g_boot->nfree; i++) total += g_boot->free[i].pages * 4096;
    kprintf("pmm: %d free regions, %llu MiB available\n", g_boot->nfree, (unsigned long long)(total >> 20));
}

void *pmm_alloc(size_t pages)
{
    uint64_t want = (uint64_t)pages * 4096;
    for (; region < g_boot->nfree; region++) {
        MemRegion *r = &g_boot->free[region];
        uint64_t end = r->base + r->pages * 4096;
        if (cursor < r->base) cursor = r->base;
        if (cursor + want <= end) {
            void *p = (void *)(uintptr_t)cursor;
            cursor += want;
            return p;
        }
    }
    for (int i = 0; i < g_boot->nfree; i++) {
        MemRegion *r = &g_boot->free[i];
        if (r->pages * 4096 >= want && i > region) {
            region = i;
            cursor = r->base + want;
            return (void *)(uintptr_t)r->base;
        }
    }
    return NULL;
}

uint64_t pmm_free_bytes(void)
{
    uint64_t total = 0;
    for (int i = region; i < g_boot->nfree; i++) {
        MemRegion *r = &g_boot->free[i];
        uint64_t end = r->base + r->pages * 4096;
        uint64_t from = i == region && cursor > r->base ? cursor : r->base;
        if (end > from) total += end - from;
    }
    return total;
}
