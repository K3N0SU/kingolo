#ifndef _K_SETJMP_H
#define _K_SETJMP_H
typedef unsigned long long jmp_buf[32] __attribute__((aligned(16)));
int setjmp(jmp_buf env) __attribute__((returns_twice));
void longjmp(jmp_buf env, int val) __attribute__((noreturn));
#endif
