#ifndef _K_STDIO_H
#define _K_STDIO_H
#include <stddef.h>
#include <stdarg.h>
typedef struct KFILE FILE;
extern FILE *stdout, *stderr;
#define SEEK_SET 0
#define SEEK_END 2
int snprintf(char *buf, size_t n, const char *fmt, ...) __attribute__((format(gnu_printf, 3, 4)));
int vsnprintf(char *buf, size_t n, const char *fmt, va_list ap);
int fprintf(FILE *f, const char *fmt, ...) __attribute__((format(gnu_printf, 2, 3)));
int printf(const char *fmt, ...) __attribute__((format(gnu_printf, 1, 2)));
int fputs(const char *s, FILE *f);
size_t fwrite(const void *p, size_t sz, size_t n, FILE *f);
#endif
