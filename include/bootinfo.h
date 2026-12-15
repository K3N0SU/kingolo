#ifndef BOOTINFO_H
#define BOOTINFO_H

#include <stdint.h>

#define MAX_REGIONS 128

typedef struct {
    uint64_t base;
    uint64_t pages;
} MemRegion;

#define MAX_BOOT_FILES 96

typedef struct {
    char path[96];
    void *data;
    uint64_t size;
} BootFile;

typedef struct {
    uint32_t *fb;
    uint32_t width, height, pitch;
    int bgr;

    MemRegion free[MAX_REGIONS];
    int nfree;
    uint64_t total_bytes;

    void *acpi_rsdp;

    void *runtime;

    BootFile files[MAX_BOOT_FILES];
    int nfiles;
} BootInfo;

#endif
