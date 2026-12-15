#include <ctype.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "kernel.h"

char *getenv(const char *name) { (void)name; return NULL; }

void abort(void) { panic("abort() called"); }

static unsigned long long rng = 0x2545F4914F6CDD1DULL;
void srand(unsigned seed) { rng = seed ? seed : 1; }
int rand(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return (int)(rng & RAND_MAX);
}

unsigned long long strtoull(const char *s, char **end, int base)
{
    while (isspace((unsigned char)*s)) s++;
    if ((base == 0 || base == 16) && s[0] == '0' && (s[1] | 32) == 'x') { s += 2; base = 16; }
    if (base == 0) base = 10;
    unsigned long long v = 0;
    for (;; s++) {
        int d;
        if (isdigit((unsigned char)*s)) d = *s - '0';
        else if (isalpha((unsigned char)*s)) d = (*s | 32) - 'a' + 10;
        else break;
        if (d >= base) break;
        v = v * (unsigned)base + (unsigned)d;
    }
    if (end) *end = (char *)s;
    return v;
}

long strtol(const char *s, char **end, int base)
{
    while (isspace((unsigned char)*s)) s++;
    int neg = 0;
    if (*s == '-' || *s == '+') neg = *s++ == '-';
    long v = (long)strtoull(s, end, base);
    return neg ? -v : v;
}

int atoi(const char *s) { return (int)strtol(s, NULL, 10); }

double strtod(const char *s, char **end)
{
    const char *start = s;
    while (isspace((unsigned char)*s)) s++;
    int neg = 0;
    if (*s == '-' || *s == '+') neg = *s++ == '-';
    if (s[0] == '0' && (s[1] | 32) == 'x') {
        double v = (double)strtoull(s, end, 16);
        return neg ? -v : v;
    }
    unsigned long long mant = 0;
    int digits = 0, exp10 = 0, any = 0;
    for (; isdigit((unsigned char)*s); s++, any = 1) {
        if (digits < 19) { mant = mant * 10 + (unsigned)(*s - '0'); if (mant) digits++; }
        else exp10++;
    }
    if (*s == '.') {
        s++;
        for (; isdigit((unsigned char)*s); s++, any = 1) {
            if (digits < 19) { mant = mant * 10 + (unsigned)(*s - '0'); if (mant) digits++; exp10--; }
        }
    }
    if (!any) {
        if (end) *end = (char *)start;
        return 0;
    }
    if ((*s | 32) == 'e') {
        const char *save = s++;
        int eneg = 0, e = 0;
        if (*s == '-' || *s == '+') eneg = *s++ == '-';
        if (!isdigit((unsigned char)*s)) s = save;
        else {
            for (; isdigit((unsigned char)*s); s++) if (e < 10000) e = e * 10 + (*s - '0');
            exp10 += eneg ? -e : e;
        }
    }
    if (end) *end = (char *)s;
    double v = (double)mant;
    static const double p10[] = { 1e1, 1e2, 1e4, 1e8, 1e16, 1e32, 1e64, 1e128, 1e256 };
    int e = exp10 < 0 ? -exp10 : exp10;
    double scale = 1;
    for (int i = 0; e && i < 9; i++, e >>= 1)
        if (e & 1) scale *= p10[i];
    if (e) scale = __builtin_inf();
    v = exp10 < 0 ? v / scale : v * scale;
    return neg ? -v : v;
}

static void swap_bytes(char *a, char *b, size_t n)
{
    while (n--) { char t = *a; *a++ = *b; *b++ = t; }
}

static void sift(char *base, size_t root, size_t n, size_t sz, int (*cmp)(const void *, const void *))
{
    for (;;) {
        size_t child = root * 2 + 1;
        if (child >= n) return;
        if (child + 1 < n && cmp(base + child * sz, base + (child + 1) * sz) < 0) child++;
        if (cmp(base + root * sz, base + child * sz) >= 0) return;
        swap_bytes(base + root * sz, base + child * sz, sz);
        root = child;
    }
}

void qsort(void *b, size_t n, size_t sz, int (*cmp)(const void *, const void *))
{
    char *base = b;
    if (n < 2) return;
    for (size_t i = n / 2; i-- > 0;) sift(base, i, n, sz, cmp);
    for (size_t end = n - 1; end > 0; end--) {
        swap_bytes(base, base + end * sz, sz);
        sift(base, 0, end, sz, cmp);
    }
}
