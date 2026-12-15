#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "arch/io.h"
#include "drv/sensors.h"

static int vendor;
static int has_dts, has_pkg, family;
static int tjmax = 100;
static char model[49];
static int threads;
static int hypervisor;

static void cpuid(uint32_t leaf, uint32_t sub, uint32_t r[4])
{
    __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(leaf), "c"(sub));
}

static inline uint64_t rdmsr(uint32_t m) { uint32_t lo, hi; __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(m)); return (uint64_t)hi << 32 | lo; }

static uint32_t smn_read(uint32_t addr)
{
    uint64_t f = irq_save();
    outl(0xCF8, 0x80000000u | 0x60);
    outl(0xCFC, addr);
    outl(0xCF8, 0x80000000u | 0x64);
    uint32_t v = inl(0xCFC);
    irq_restore(f);
    return v;
}

void sensors_init(void)
{
    uint32_t r[4];
    cpuid(0, 0, r);
    char v[13];
    memcpy(v, &r[1], 4); memcpy(v + 4, &r[3], 4); memcpy(v + 8, &r[2], 4); v[12] = 0;
    vendor = !strcmp(v, "GenuineIntel") ? 1 : !strcmp(v, "AuthenticAMD") ? 2 : 0;
    uint32_t maxleaf = r[0];
    cpuid(1, 0, r);
    family = (int)((r[0] >> 8) & 15);
    if (family == 15) family += (int)((r[0] >> 20) & 255);
    threads = (int)((r[1] >> 16) & 255);
    hypervisor = (r[2] >> 31) & 1;
    if (vendor == 1 && maxleaf >= 6) {
        cpuid(6, 0, r);
        has_dts = r[0] & 1;
        has_pkg = (r[0] >> 6) & 1;
        if (has_dts) {
            int t = (int)((rdmsr(0x1A2) >> 16) & 255);
            if (t >= 70 && t <= 130) tjmax = t;
        }
    }
    if (vendor == 2 && family >= 0x17 && !hypervisor) has_dts = 1;
    cpuid(0x80000000, 0, r);
    if (r[0] >= 0x80000004) {
        for (int i = 0; i < 3; i++) { cpuid(0x80000002 + (uint32_t)i, 0, r); memcpy(model + i * 16, r, 16); }
        model[48] = 0;
        char *p = model;
        while (*p == ' ') p++;
        memmove(model, p, strlen(p) + 1);
    } else snprintf(model, sizeof model, "%s CPU", v);
    if (maxleaf >= 0xB) {
        cpuid(0xB, 1, r);
        if (r[1] & 0xFFFF) threads = (int)(r[1] & 0xFFFF);
    }
    kprintf("sensors: %s, %d threads, temperature %s\n", model, threads,
            has_dts ? "available" : hypervisor ? "not exposed by the hypervisor" : "unsupported");
}

float sensors_cpu_temp(void)
{
    if (!has_dts) return -1;
    if (vendor == 1) {
        uint64_t v = rdmsr(has_pkg ? 0x1B1 : 0x19C);
        if (!has_pkg && !(v & (1ull << 31))) return -1;
        return (float)(tjmax - (int)((v >> 16) & 127));
    }
    uint32_t v = smn_read(0x00059800);
    float t = (float)(v >> 21) * 0.125f;
    if (v & (1u << 19)) t -= 49;
    return t > 0 && t < 150 ? t : -1;
}

const char *sensors_cpu_model(void) { return model; }
int sensors_threads(void) { return threads; }
int sensors_virtual(void) { return hypervisor; }
