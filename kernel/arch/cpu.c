#include "kernel.h"
#include "arch/cpu.h"
#include "arch/io.h"

typedef struct __attribute__((packed)) {
    uint16_t limit;
    uint64_t base;
} DescPtr;

typedef struct __attribute__((packed)) {
    uint16_t off_lo, sel;
    uint8_t ist, flags;
    uint16_t off_mid;
    uint32_t off_hi, zero;
} IdtEntry;

static uint64_t gdt[3] = {
    0,
    0x00AF9A000000FFFFULL,
    0x00CF92000000FFFFULL,
};
static IdtEntry idt[256];
static IrqHandler irq_handlers[16];
static volatile uint64_t irq_counts[16];
volatile uint64_t g_ticks;

extern void *isr_table[48];
extern void gdt_load(void *gdtr, uint16_t code, uint16_t data);
void crash_screen(const IntFrame *f) __attribute__((noreturn));

static void idt_set(int v, void *handler)
{
    uint64_t a = (uint64_t)handler;
    idt[v].off_lo = (uint16_t)a;
    idt[v].sel = 0x08;
    idt[v].ist = 0;
    idt[v].flags = 0x8E;
    idt[v].off_mid = (uint16_t)(a >> 16);
    idt[v].off_hi = (uint32_t)(a >> 32);
    idt[v].zero = 0;
}

static void pic_init(void)
{
    uint8_t m1 = 0xFF, m2 = 0xFF;
    outb(0x20, 0x11); io_wait();
    outb(0xA0, 0x11); io_wait();
    outb(0x21, 32); io_wait();
    outb(0xA1, 40); io_wait();
    outb(0x21, 4); io_wait();
    outb(0xA1, 2); io_wait();
    outb(0x21, 1); io_wait();
    outb(0xA1, 1); io_wait();
    m1 &= (uint8_t)~((1 << 0) | (1 << 1) | (1 << 2));
    m2 &= (uint8_t)~(1 << 4);
    outb(0x21, m1);
    outb(0xA1, m2);
}

static void pit_init(unsigned hz)
{
    unsigned div = 1193182 / hz;
    outb(0x43, 0x36);
    outb(0x40, (uint8_t)div);
    outb(0x40, (uint8_t)(div >> 8));
}

void irq_set_handler(int irq, IrqHandler h) { irq_handlers[irq] = h; }
uint64_t irq_count(int irq) { return irq_counts[irq]; }

void isr_dispatch(IntFrame *f)
{
    if (f->vector < 32) crash_screen(f);
    int irq = (int)f->vector - 32;
    if (irq < 16) {
        irq_counts[irq]++;
        if (irq == 0) g_ticks++;
        if (irq_handlers[irq]) irq_handlers[irq]();
        if (irq >= 8) outb(0xA0, 0x20);
        outb(0x20, 0x20);
    }
}

void cpu_init(void)
{
    static DescPtr gdtr;
    gdtr.limit = sizeof gdt - 1;
    gdtr.base = (uint64_t)gdt;
    gdt_load(&gdtr, 0x08, 0x10);

    for (int v = 0; v < 48; v++) idt_set(v, isr_table[v]);
    static DescPtr idtr;
    idtr.limit = sizeof idt - 1;
    idtr.base = (uint64_t)idt;
    __asm__ volatile("lidt %0" ::"m"(idtr));

    pic_init();
    pit_init(1000);
    sti();
}
