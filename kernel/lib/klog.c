#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "arch/io.h"

#define COM1 0x3F8
static int serial_ok;
static char logbuf[16384];
static size_t loglen;

struct KFILE { int fd; };
static struct KFILE f_out = { 1 }, f_err = { 2 };
FILE *stdout = &f_out, *stderr = &f_err;

static void serial_init(void)
{
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x80);
    outb(COM1 + 0, 0x01);
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03);
    outb(COM1 + 2, 0xC7);
    outb(COM1 + 4, 0x0B);
    serial_ok = 1;
}

static void serial_putc(char c)
{
    if (!serial_ok) serial_init();
    for (int i = 0; i < 100000 && !(inb(COM1 + 5) & 0x20); i++) {}
    outb(COM1, (uint8_t)c);
}

static void log_write(const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '\n') serial_putc('\r');
        serial_putc(s[i]);
    }
    if (loglen + n >= sizeof logbuf) {
        size_t keep = sizeof logbuf / 2;
        memmove(logbuf, logbuf + loglen - keep, keep);
        loglen = keep;
    }
    if (n >= sizeof logbuf) n = sizeof logbuf - 1;
    memcpy(logbuf + loglen, s, n);
    loglen += n;
    logbuf[loglen] = 0;
}

const char *klog_text(void) { return logbuf; }

void kprintf(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    log_write(buf, (size_t)(n < (int)sizeof buf ? n : (int)sizeof buf - 1));
}

int fprintf(FILE *f, const char *fmt, ...)
{
    (void)f;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    log_write(buf, (size_t)(n < (int)sizeof buf ? n : (int)sizeof buf - 1));
    return n;
}

int printf(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    log_write(buf, (size_t)(n < (int)sizeof buf ? n : (int)sizeof buf - 1));
    return n;
}

int fputs(const char *s, FILE *f) { (void)f; log_write(s, strlen(s)); return 0; }
size_t fwrite(const void *p, size_t sz, size_t n, FILE *f) { (void)f; log_write(p, sz * n); return n; }

void panic_screen(const char *msg) __attribute__((noreturn));

void panic(const char *fmt, ...)
{
    cli();
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    kprintf("PANIC: %s\n", buf);
    panic_screen(buf);
}
