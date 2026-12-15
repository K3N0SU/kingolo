#include <string.h>
#include "kernel.h"
#include "mm/mm.h"
#include "arch/io.h"
#include "sec/sec.h"

#define P_PRESENT 1ull
#define P_RW (1ull << 1)
#define P_PWT (1ull << 3)
#define P_PCD (1ull << 4)
#define P_PS (1ull << 7)
#define P_PAT_LARGE (1ull << 12)
#define P_NX (1ull << 63)
#define ADDR_MASK 0x000FFFFFFFFFF000ull

static inline uint64_t rdmsr(uint32_t m) { uint32_t lo, hi; __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(m)); return (uint64_t)hi << 32 | lo; }
static inline void wrmsr(uint32_t m, uint64_t v) { __asm__ volatile("wrmsr" ::"c"(m), "a"((uint32_t)v), "d"((uint32_t)(v >> 32))); }
static inline uint64_t rcr0(void) { uint64_t v; __asm__ volatile("mov %%cr0, %0" : "=r"(v)); return v; }
static inline void wcr0(uint64_t v) { __asm__ volatile("mov %0, %%cr0" ::"r"(v) : "memory"); }
static inline uint64_t rcr3(void) { uint64_t v; __asm__ volatile("mov %%cr3, %0" : "=r"(v)); return v; }
static inline void wcr3(uint64_t v) { __asm__ volatile("mov %0, %%cr3" ::"r"(v) : "memory"); }

static int split(uint64_t *entry, uint64_t child_size)
{
    uint64_t *t = pmm_alloc(1);
    if (!t) return -1;
    uint64_t e = *entry, base = e & ADDR_MASK & ~(child_size * 512 - 1);
    uint64_t flags = e & 0xFFF & ~(P_PS | P_PAT_LARGE);
    uint64_t pat = e & P_PAT_LARGE;
    for (int i = 0; i < 512; i++) {
        uint64_t f = flags;
        if (child_size == 4096) f |= pat ? P_PS  : 0;
        else f |= P_PS | pat;
        t[i] = (base + (uint64_t)i * child_size) | f | (e & P_NX);
    }
    *entry = (uint64_t)(uintptr_t)t | (e & 0xFFF & ~(P_PS | P_PWT | P_PCD | P_PAT_LARGE)) | P_PRESENT | P_RW;
    return 0;
}

static void modify(uint64_t *e, int is4k, uint64_t set, uint64_t clear, int wc)
{
    uint64_t v = *e;
    if (wc) v &= ~(P_PCD | (is4k ? P_PS : P_PAT_LARGE));
    *e = (v & ~clear) | set;
}

static int apply(uint64_t start, uint64_t end, uint64_t set, uint64_t clear, int wc)
{
    int n = 0;
    for (uint64_t va = start; va < end;) {
        uint64_t *t = (uint64_t *)(uintptr_t)(rcr3() & ADDR_MASK);
        uint64_t size = 1ull << 39;
        for (int level = 3; level >= 0; level--) {
            int shift = 12 + 9 * level;
            uint64_t *e = &t[(va >> shift) & 511];
            size = 1ull << shift;
            if (!(*e & P_PRESENT)) { va = (va & ~(size - 1)) + size; goto next; }
            if (level == 0 || (level <= 2 && (*e & P_PS))) {
                uint64_t base = va & ~(size - 1);
                if (level == 0 || (base >= start && base + size <= end)) {
                    modify(e, level == 0, set, clear, wc);
                    n++;
                    va = base + size;
                    goto next;
                }
                if (split(e, size >> 9)) return -1;
            }
            t = (uint64_t *)(uintptr_t)(*e & ADDR_MASK);
        }
    next:;
    }
    return n;
}

static void begin(uint64_t *flags, uint64_t *cr0)
{
    *flags = irq_save();
    *cr0 = rcr0();
    wcr0(*cr0 & ~(1ull << 16));
}

static void end(uint64_t flags, uint64_t cr0)
{
    wcr3(rcr3());
    wcr0(cr0);
    irq_restore(flags);
}

int framebuffer_enable_wc(void)
{
    uint32_t a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1), "c"(0));
    if (!(d & (1u << 16))) { kprintf("wc: CPU has no PAT\n"); return -1; }
    uint64_t s = (uint64_t)(uintptr_t)g_boot->fb & ~4095ull;
    uint64_t e = ((uint64_t)(uintptr_t)g_boot->fb + (uint64_t)g_boot->pitch * g_boot->height * 4 + 4095) & ~4095ull;
    uint64_t f, cr0;
    begin(&f, &cr0);
    wrmsr(0x277, (rdmsr(0x277) & ~(0xFFull << 8)) | (0x01ull << 8));
    int n = apply(s, e, P_PWT, 0, 1);
    __asm__ volatile("wbinvd" ::: "memory");
    end(f, cr0);
    kprintf("wc: framebuffer %s (%d mappings)\n", n < 0 ? "left uncached" : "write-combining", n);
    return n < 0 ? -1 : 0;
}

extern char __ImageBase[];
static Hardening hard;
const Hardening *hardening(void) { return &hard; }

void harden_kernel(void)
{
    uint32_t a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0x80000001), "c"(0));
    int nx_ok = (d >> 20) & 1;

    const uint8_t *img = (const uint8_t *)__ImageBase;
    const uint8_t *pe = img + *(const uint32_t *)(img + 0x3C);
    if (memcmp(pe, "PE\0\0", 4)) { kprintf("harden: no PE header\n"); return; }
    int nsec = *(const uint16_t *)(pe + 6);
    const uint8_t *sec = pe + 24 + *(const uint16_t *)(pe + 20);
    uint32_t align = *(const uint32_t *)(pe + 24 + 32);
    if (align < 4096) { kprintf("harden: sections are not page aligned\n"); return; }

    uint64_t f, cr0;
    begin(&f, &cr0);
    if (nx_ok) wrmsr(0xC0000080, rdmsr(0xC0000080) | (1ull << 11));
    uint64_t nxbit = nx_ok ? P_NX : 0;

    apply((uint64_t)(uintptr_t)img, (uint64_t)(uintptr_t)img + 4096, nxbit, P_RW, 0);
    for (int i = 0; i < nsec; i++, sec += 40) {
        uint32_t vsize = *(const uint32_t *)(sec + 8), rva = *(const uint32_t *)(sec + 12);
        uint32_t ch = *(const uint32_t *)(sec + 36);
        if (!vsize) continue;
        uint64_t s = (uint64_t)(uintptr_t)img + rva, e = (s + vsize + 4095) & ~4095ull;
        int exec = (ch & 0x20000000) != 0, write = (ch & 0x80000000) != 0;
        if (exec && write) continue;
        uint64_t set = exec ? 0 : nxbit, clear = (write ? 0 : P_RW) | (exec ? P_NX : 0);
        if (exec) hard.text_kb += (int)((e - s) / 1024);
        else if (!write) hard.ro_kb += (int)((e - s) / 1024);
        apply(s, e, set, clear, 0);
    }
    if (nx_ok) {
        uint64_t mb = 0;
        for (int i = 0; i < g_boot->nfree; i++) {
            uint64_t s = g_boot->free[i].base, e = s + g_boot->free[i].pages * 4096;
            if (apply(s, e, P_NX, 0, 0) > 0) mb += (e - s) >> 20;
        }
        hard.nx_mb = (int)mb;
    }
    end(f, cr0);
    wcr0(rcr0() | (1ull << 16));
    hard.nx = nx_ok;
    hard.wp = 1;
    hard.wx = nx_ok;
    kprintf("harden: code %d KB r-x, constants %d KB r--, %d MB of RAM no-exec, NX %s, WP on\n",
            hard.text_kb, hard.ro_kb, hard.nx_mb, nx_ok ? "on" : "unsupported");
}
