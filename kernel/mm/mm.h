#ifndef MM_H
#define MM_H
#include <stddef.h>
#include <stdint.h>

void pmm_init(void);
void *pmm_alloc(size_t pages);
uint64_t pmm_free_bytes(void);

typedef struct {
    size_t used;
    size_t reserved;
    size_t allocs, frees;
} HeapStats;
HeapStats heap_stats(void);

#endif
