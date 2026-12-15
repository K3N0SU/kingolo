#ifndef _K_STDINT_H
#define _K_STDINT_H
typedef signed char int8_t;
typedef unsigned char uint8_t;
typedef short int16_t;
typedef unsigned short uint16_t;
typedef int int32_t;
typedef unsigned int uint32_t;
typedef long long int64_t;
typedef unsigned long long uint64_t;
typedef long long intptr_t;
typedef unsigned long long uintptr_t;
typedef long long intmax_t;
typedef unsigned long long uintmax_t;
#define UINT32_MAX 0xFFFFFFFFu
#define INT32_MAX 0x7FFFFFFF
#define UINT64_MAX 0xFFFFFFFFFFFFFFFFull
#define INT64_MAX 0x7FFFFFFFFFFFFFFFll
#define SIZE_MAX UINT64_MAX
#endif
