#include <string.h>
#include "sec/sec.h"

static int have_rdrand = -1, have_rdseed;

static void probe(void)
{
    uint32_t a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1), "c"(0));
    have_rdrand = (c >> 30) & 1;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(7), "c"(0));
    have_rdseed = (b >> 18) & 1;
}

static int hw64(uint64_t *v)
{
    unsigned char ok = 0;
    for (int tries = 0; tries < 10 && !ok; tries++) {
        if (have_rdseed) __asm__ volatile("rdseed %0; setc %1" : "=r"(*v), "=qm"(ok));
        else if (have_rdrand) __asm__ volatile("rdrand %0; setc %1" : "=r"(*v), "=qm"(ok));
        else return 0;
    }
    return ok;
}

const char *random_source(void)
{
    if (have_rdrand < 0) probe();
    return have_rdseed ? "RDSEED" : have_rdrand ? "RDRAND" : "TSC jitter only";
}

void random_bytes(void *out, size_t n)
{
    if (have_rdrand < 0) probe();
    static uint64_t counter;
    uint8_t *o = out;
    while (n) {
        Sha256 s;
        sha256_init(&s);
        for (int i = 0; i < 4; i++) {
            uint64_t v = 0, t;
            hw64(&v);
            __asm__ volatile("rdtsc; shl $32, %%rdx; or %%rdx, %%rax" : "=a"(t)::"rdx");
            sha256_update(&s, &v, 8);
            sha256_update(&s, &t, 8);
        }
        counter++;
        sha256_update(&s, &counter, 8);
        uint8_t h[32];
        sha256_final(&s, h);
        size_t k = MIN(n, 32);
        memcpy(o, h, k);
        o += k;
        n -= k;
    }
}
