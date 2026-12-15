#ifndef KERNEL_H
#define KERNEL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "bootinfo.h"

#define KINGOLO_VERSION "0.4"
#define ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define CLAMP(x, lo, hi) ((x) < (lo) ? (lo) : (x) > (hi) ? (hi) : (x))

extern BootInfo *g_boot;

void kprintf(const char *fmt, ...) __attribute__((format(gnu_printf, 1, 2)));
void panic(const char *fmt, ...) __attribute__((noreturn, format(gnu_printf, 1, 2)));

void time_init(void);
uint64_t time_ms(void);
double time_msf(void);
uint64_t tsc_hz(void);

void cpu_idle_wait(void);
double cpu_load(void);

const char *klog_text(void);

#endif
