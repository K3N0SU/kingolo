#include "kernel.h"
#include "arch/io.h"
#include "arch/cpu.h"

static uint64_t tsc0, hz = 1;
static uint64_t idle_acc, window_start, last_idle;
static double load;

void time_init(void)
{
    outb(0x61, (inb(0x61) & 0xFD) | 0x01);
    outb(0x43, 0xB0);
    const unsigned count = 59659;
    outb(0x42, count & 0xFF);
    outb(0x42, count >> 8);
    uint8_t t = inb(0x61);
    outb(0x61, t & 0xFE);
    outb(0x61, t | 0x01);
    uint64_t a = rdtsc();
    while (!(inb(0x61) & 0x20)) {}
    uint64_t b = rdtsc();
    hz = (b - a) * 20;
    if (hz < 1000000) hz = 1000000000ULL;
    tsc0 = rdtsc();
    window_start = tsc0;
}

uint64_t tsc_hz(void) { return hz; }
uint64_t time_ms(void) { return (rdtsc() - tsc0) * 1000 / hz; }
double time_msf(void) { return (double)(rdtsc() - tsc0) * 1000.0 / (double)hz; }

void cpu_idle_wait(void)
{
    uint64_t a = rdtsc();
    if (irq_count(0) > 0) {
        hlt();
    } else {
        while (rdtsc() - a < hz / 2000) __asm__ volatile("pause");
    }
    uint64_t b = rdtsc();
    idle_acc += b - a;
    if (b - window_start > hz / 2) {
        double busy = 1.0 - (double)idle_acc / (double)(b - window_start);
        load = busy < 0 ? 0 : busy > 1 ? 1 : busy;
        idle_acc = 0;
        window_start = b;
    }
    (void)last_idle;
}

double cpu_load(void) { return load; }
