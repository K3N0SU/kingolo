#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "arch/cpu.h"
#include "arch/io.h"
#include "gfx/gfx.h"

static const char *exc_names[32] = {
    "divide error", "debug", "NMI", "breakpoint", "overflow", "bound range", "invalid opcode", "device not available",
    "double fault", "coprocessor overrun", "invalid TSS", "segment not present", "stack fault", "general protection fault",
    "page fault", "reserved", "x87 error", "alignment check", "machine check", "SIMD exception", "virtualization",
    "control protection", "reserved", "reserved", "reserved", "reserved", "reserved", "reserved", "hypervisor injection",
    "VMM communication", "security exception", "reserved",
};

static void draw_lines(const char *title, const char *body)
{
    Canvas c;
    c.px = g_boot->fb;
    c.w = (int)g_boot->width;
    c.h = (int)g_boot->height;
    c.stride = (int)g_boot->pitch;
    canvas_reset_clip(&c);
    gfx_fill(&c, rect(0, 0, c.w, c.h), RGB(20, 12, 20));
    gfx_text(&c, &font_bold28, 80, 120, ":( Kingolo stopped", RGB(240, 240, 240));
    gfx_text(&c, &font_semi16, 80, 170, title, RGB(255, 200, 80));
    int y = 210;
    const char *p = body;
    while (*p) {
        const char *nl = strchr(p, '\n');
        int n = nl ? (int)(nl - p) : (int)strlen(p);
        gfx_text_n(&c, &font_ui14, 80, y, p, n, RGB(200, 200, 210));
        y += 22;
        if (!nl) break;
        p = nl + 1;
    }
    gfx_text(&c, &font_ui13, 80, c.h - 60, "The full log is on the serial port (COM1). Restart to continue.", RGB(150, 150, 160));
}

void panic_screen(const char *msg)
{
    draw_lines("kernel panic", msg);
    for (;;) { cli(); hlt(); }
}

void crash_screen(const IntFrame *f)
{
    uint64_t cr2;
    __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
    char body[1024];
    snprintf(body, sizeof body,
             "exception %llu (%s), error code 0x%llx\n"
             "rip %016llx   rsp %016llx   rflags %08llx   cr2 %016llx\n"
             "rax %016llx   rbx %016llx   rcx %016llx   rdx %016llx\n"
             "rsi %016llx   rdi %016llx   rbp %016llx\n"
             "r8  %016llx   r9  %016llx   r10 %016llx   r11 %016llx\n"
             "r12 %016llx   r13 %016llx   r14 %016llx   r15 %016llx",
             (unsigned long long)f->vector, exc_names[f->vector & 31], (unsigned long long)f->error,
             (unsigned long long)f->rip, (unsigned long long)f->rsp, (unsigned long long)f->rflags,
             (unsigned long long)cr2, (unsigned long long)f->rax, (unsigned long long)f->rbx,
             (unsigned long long)f->rcx, (unsigned long long)f->rdx, (unsigned long long)f->rsi,
             (unsigned long long)f->rdi, (unsigned long long)f->rbp, (unsigned long long)f->r8,
             (unsigned long long)f->r9, (unsigned long long)f->r10, (unsigned long long)f->r11,
             (unsigned long long)f->r12, (unsigned long long)f->r13, (unsigned long long)f->r14,
             (unsigned long long)f->r15);
    kprintf("CPU EXCEPTION\n%s\n", body);
    draw_lines("CPU exception", body);
    for (;;) { cli(); hlt(); }
}
