#ifndef _K_STDLIB_H
#define _K_STDLIB_H
#include <stddef.h>
#define RAND_MAX 0x7fffffff
void *malloc(size_t n);
void *calloc(size_t n, size_t sz);
void *realloc(void *p, size_t n);
void free(void *p);
void abort(void) __attribute__((noreturn));
char *getenv(const char *name);
double strtod(const char *s, char **end);
long strtol(const char *s, char **end, int base);
unsigned long long strtoull(const char *s, char **end, int base);
int atoi(const char *s);
int rand(void);
void srand(unsigned seed);
void qsort(void *base, size_t n, size_t sz, int (*cmp)(const void *, const void *));
static inline int abs(int x) { return x < 0 ? -x : x; }
#endif
