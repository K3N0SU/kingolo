#include <math.h>
#include <stdint.h>

double fabs(double x) { return x < 0 ? -x : x; }
float fabsf(float x) { return x < 0 ? -x : x; }
double sqrt(double x) { double r; __asm__("sqrtsd %1, %0" : "=x"(r) : "x"(x)); return r; }
float sqrtf(float x) { float r; __asm__("sqrtss %1, %0" : "=x"(r) : "x"(x)); return r; }

double floor(double x)
{
    if (!(fabs(x) < 4503599627370496.0)) return x;
    double t = (double)(long long)x;
    return t > x ? t - 1 : t;
}
float floorf(float x) { return (float)floor(x); }
double ceil(double x) { return -floor(-x); }

double fmod(double x, double y)
{
    if (y == 0 || isinf(x) || isnan(x) || isnan(y)) return __builtin_nan("");
    double q = x / y;
    q = q < 0 ? ceil(q) : floor(q);
    return x - q * y;
}

double sin(double x)
{
    const double tau = 2 * M_PI;
    x = fmod(x, tau);
    if (x > M_PI) x -= tau;
    if (x < -M_PI) x += tau;
    if (x > M_PI / 2) x = M_PI - x;
    if (x < -M_PI / 2) x = -M_PI - x;
    double x2 = x * x, term = x, sum = x;
    for (int i = 1; i < 12; i++) {
        term *= -x2 / ((2 * i) * (2 * i + 1));
        sum += term;
    }
    return sum;
}
double cos(double x) { return sin(x + M_PI / 2); }
float sinf(float x) { return (float)sin(x); }
float cosf(float x) { return (float)cos(x); }

double exp(double x)
{
    if (x > 709) return __builtin_inf();
    if (x < -745) return 0;
    double k = floor(x / 0.6931471805599453 + 0.5);
    double r = x - k * 0.6931471805599453;
    double term = 1, sum = 1;
    for (int i = 1; i < 20; i++) {
        term *= r / i;
        sum += term;
    }
    int64_t bits = (int64_t)(k + 1023) << 52;
    double p2;
    if (k > -1023) {
        __builtin_memcpy(&p2, &bits, 8);
        return sum * p2;
    }
    return 0;
}
float expf(float x) { return (float)exp(x); }

static double ln(double x)
{
    if (x <= 0) return -__builtin_inf();
    int e = 0;
    while (x > 2) { x /= 2; e++; }
    while (x < 1) { x *= 2; e--; }
    double y = (x - 1) / (x + 1), y2 = y * y, term = y, sum = 0;
    for (int i = 1; i < 60; i += 2) {
        sum += term / i;
        term *= y2;
    }
    return 2 * sum + e * 0.6931471805599453;
}

double pow(double x, double y)
{
    if (y == 0) return 1;
    if (y == floor(y) && fabs(y) < 64) {
        double r = 1, b = x;
        long long n = (long long)fabs(y);
        while (n) {
            if (n & 1) r *= b;
            b *= b;
            n >>= 1;
        }
        return y < 0 ? 1 / r : r;
    }
    if (x < 0) return __builtin_nan("");
    return exp(y * ln(x));
}

double atan2(double y, double x)
{
    if (x == 0) return y > 0 ? M_PI / 2 : y < 0 ? -M_PI / 2 : 0;
    double a = y / x, r;
    int inv = fabs(a) > 1;
    if (inv) a = 1 / a;
    double t = a / (1 + sqrt(1 + a * a));
    double t2 = t * t, term = t, sum = 0;
    for (int i = 1; i < 40; i += 2) {
        sum += term / i;
        term *= -t2;
    }
    r = 2 * sum;
    if (inv) r = (a > 0 ? M_PI / 2 : -M_PI / 2) - r;
    if (x < 0) r += y >= 0 ? M_PI : -M_PI;
    return r;
}

float powf(float x, float y) { return (float)pow(x, y); }
float ceilf(float x) { return (float)ceil(x); }
