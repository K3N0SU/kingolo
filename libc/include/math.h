#ifndef _K_MATH_H
#define _K_MATH_H
#define isnan(x) __builtin_isnan(x)
#define isinf(x) __builtin_isinf(x)
#define INFINITY __builtin_inff()
#define NAN __builtin_nanf("")
#define M_PI 3.14159265358979323846
double floor(double x);
double ceil(double x);
double fabs(double x);
double sqrt(double x);
double fmod(double x, double y);
double sin(double x);
double cos(double x);
double atan2(double y, double x);
double exp(double x);
double pow(double x, double y);
float sqrtf(float x);
float floorf(float x);
float fabsf(float x);
float expf(float x);
float powf(float x, float y);
float ceilf(float x);
float sinf(float x);
float cosf(float x);
#endif
