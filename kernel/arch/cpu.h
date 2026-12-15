#ifndef ARCH_CPU_H
#define ARCH_CPU_H
#include <stdint.h>

typedef struct {
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8, rbp, rdi, rsi, rdx, rcx, rbx, rax;
    uint64_t vector, error;
    uint64_t rip, cs, rflags, rsp, ss;
} IntFrame;

typedef void (*IrqHandler)(void);

void cpu_init(void);
void irq_set_handler(int irq, IrqHandler h);
uint64_t irq_count(int irq);
extern volatile uint64_t g_ticks;

#endif
