#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

typedef struct { char *buf; size_t cap, len; } Out;

static void put(Out *o, char c)
{
    if (o->len + 1 < o->cap) o->buf[o->len] = c;
    o->len++;
}

static void puts_n(Out *o, const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++) put(o, s[i]);
}

static void pad(Out *o, int n, char c)
{
    while (n-- > 0) put(o, c);
}

static void emit(Out *o, const char *s, size_t n, int width, int left, char padc)
{
    int extra = width > (int)n ? width - (int)n : 0;
    if (!left) {
        if (padc == '0' && n && (s[0] == '-' || s[0] == '+')) {
            put(o, s[0]);
            s++;
            n--;
        }
        pad(o, extra, padc);
    }
    puts_n(o, s, n);
    if (left) pad(o, extra, ' ');
}

static int utoa(char *out, unsigned long long v, int base, int upper)
{
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    char tmp[32];
    int n = 0;
    do {
        tmp[n++] = digits[v % (unsigned)base];
        v /= (unsigned)base;
    } while (v);
    for (int i = 0; i < n; i++) out[i] = tmp[n - 1 - i];
    return n;
}

static void decimal_digits(double x, int prec, unsigned long long *digits, int *exp10)
{
    static const double p10[] = { 1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11,
                                  1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18 };
    int e = 0;
    double m = x;
    if (m != 0) {
        while (m >= 1e16) { m /= 1e16; e += 16; }
        while (m >= 10) { m /= 10; e++; }
        while (m < 1e-16) { m *= 1e16; e -= 16; }
        while (m < 1) { m *= 10; e--; }
    }
    if (prec > 17) prec = 17;
    double scaled = m * p10[prec - 1];
    unsigned long long d = (unsigned long long)(scaled + 0.5);
    unsigned long long limit = (unsigned long long)p10[prec];
    if (d >= limit) {
        d /= 10;
        e++;
    }
    *digits = d;
    *exp10 = e;
}

static int fmt_double(char *out, double x, int prec, char conv, int alt)
{
    int n = 0;
    if (isnan(x)) { memcpy(out, "nan", 3); return 3; }
    if (x < 0 || (x == 0 && 1 / x < 0)) { out[n++] = '-'; x = -x; }
    if (isinf(x)) { memcpy(out + n, "inf", 3); return n + 3; }
    if (prec < 0) prec = 6;

    if (conv == 'f' && x < 1e17) {
        double scale = 1;
        for (int i = 0; i < prec && i < 17; i++) scale *= 10;
        double scaled = x * scale + 0.5;
        if (scaled < 1.8e19) {
            unsigned long long v = (unsigned long long)scaled;
            unsigned long long ip = (unsigned long long)(v / (unsigned long long)scale);
            unsigned long long fp = v - ip * (unsigned long long)scale;
            n += utoa(out + n, ip, 10, 0);
            if (prec > 0) {
                out[n++] = '.';
                char tmp[32];
                int k = utoa(tmp, fp, 10, 0);
                for (int i = k; i < prec; i++) out[n++] = '0';
                memcpy(out + n, tmp, (size_t)k);
                n += k;
            }
            return n;
        }
        conv = 'e';
    }

    int p = conv == 'g' ? (prec == 0 ? 1 : prec) : prec + 1;
    unsigned long long digits;
    int e;
    if (x == 0) { digits = 0; e = 0; }
    else decimal_digits(x, p, &digits, &e);
    char ds[24];
    int nd = utoa(ds, digits, 10, 0);
    while (nd < p) ds[nd++] = '0';

    int use_exp = conv == 'e' || (conv == 'g' && (e < -4 || e >= p));
    int keep = nd;
    if (conv == 'g' && !alt)
        while (keep > 1 && ds[keep - 1] == '0') keep--;

    if (use_exp) {
        out[n++] = ds[0];
        if (keep > 1) {
            out[n++] = '.';
            memcpy(out + n, ds + 1, (size_t)(keep - 1));
            n += keep - 1;
        }
        out[n++] = 'e';
        out[n++] = e < 0 ? '-' : '+';
        int ae = e < 0 ? -e : e;
        if (ae < 10) out[n++] = '0';
        n += utoa(out + n, (unsigned)ae, 10, 0);
        return n;
    }
    if (e < 0) {
        out[n++] = '0';
        out[n++] = '.';
        for (int i = 0; i < -e - 1; i++) out[n++] = '0';
        memcpy(out + n, ds, (size_t)keep);
        n += keep;
    } else {
        for (int i = 0; i <= e; i++) out[n++] = i < keep ? ds[i] : '0';
        if (keep > e + 1) {
            out[n++] = '.';
            memcpy(out + n, ds + e + 1, (size_t)(keep - e - 1));
            n += keep - e - 1;
        }
    }
    return n;
}

int vsnprintf(char *buf, size_t cap, const char *fmt, va_list ap)
{
    Out o = { buf, cap, 0 };
    for (const char *f = fmt; *f; f++) {
        if (*f != '%') { put(&o, *f); continue; }
        f++;
        int left = 0, plus = 0, alt = 0;
        char padc = ' ';
        for (;; f++) {
            if (*f == '-') left = 1;
            else if (*f == '0') padc = '0';
            else if (*f == '+') plus = 1;
            else if (*f == '#') alt = 1;
            else if (*f == ' ') {}
            else break;
        }
        int width = 0, prec = -1;
        if (*f == '*') { width = va_arg(ap, int); f++; }
        else while (*f >= '0' && *f <= '9') width = width * 10 + (*f++ - '0');
        if (*f == '.') {
            f++;
            prec = 0;
            if (*f == '*') { prec = va_arg(ap, int); f++; }
            else while (*f >= '0' && *f <= '9') prec = prec * 10 + (*f++ - '0');
        }
        int lng = 0, sz = 0;
        while (*f == 'l') { lng++; f++; }
        if (*f == 'z') { sz = 1; f++; }
        if (*f == 'h') { f++; if (*f == 'h') f++; }

        char tmp[64];
        int n = 0;
        switch (*f) {
        case 'd': case 'i': {
            long long v = sz ? (long long)va_arg(ap, ptrdiff_t)
                        : lng >= 2 ? va_arg(ap, long long)
                        : lng == 1 ? (long long)va_arg(ap, long)
                        : va_arg(ap, int);
            unsigned long long u = v < 0 ? (unsigned long long)(-(v + 1)) + 1 : (unsigned long long)v;
            if (v < 0) tmp[n++] = '-';
            else if (plus) tmp[n++] = '+';
            n += utoa(tmp + n, u, 10, 0);
            emit(&o, tmp, (size_t)n, width, left, padc);
            break;
        }
        case 'u': case 'x': case 'X': {
            unsigned long long v = sz ? va_arg(ap, size_t)
                                 : lng >= 2 ? va_arg(ap, unsigned long long)
                                 : lng == 1 ? (unsigned long long)va_arg(ap, unsigned long)
                                 : va_arg(ap, unsigned);
            n = utoa(tmp, v, *f == 'u' ? 10 : 16, *f == 'X');
            emit(&o, tmp, (size_t)n, width, left, padc);
            break;
        }
        case 'p': {
            uintptr_t v = (uintptr_t)va_arg(ap, void *);
            tmp[0] = '0';
            tmp[1] = 'x';
            n = 2 + utoa(tmp + 2, v, 16, 0);
            emit(&o, tmp, (size_t)n, width, left, ' ');
            break;
        }
        case 'c': tmp[0] = (char)va_arg(ap, int); emit(&o, tmp, 1, width, left, ' '); break;
        case 's': {
            const char *s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            size_t len = strlen(s);
            if (prec >= 0 && (size_t)prec < len) len = (size_t)prec;
            emit(&o, s, len, width, left, ' ');
            break;
        }
        case 'f': case 'g': case 'e': case 'G': case 'E': {
            double v = va_arg(ap, double);
            char c = (char)(*f | 32);
            n = fmt_double(tmp, v, prec, c, alt);
            emit(&o, tmp, (size_t)n, width, left, padc);
            break;
        }
        case '%': put(&o, '%'); break;
        default: put(&o, '%'); put(&o, *f); break;
        }
    }
    if (cap) buf[o.len < cap ? o.len : cap - 1] = 0;
    return (int)o.len;
}

int snprintf(char *buf, size_t n, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(buf, n, fmt, ap);
    va_end(ap);
    return r;
}
