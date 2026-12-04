/* Platform layer. The engine includes only this header for libc services, so
   that the same sources build natively and for wasm32 without a C library. */
#ifndef MS_PLAT_H
#define MS_PLAT_H

#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>

#if defined(__wasm__)
void *malloc(size_t n);
void *calloc(size_t n, size_t m);
void *realloc(void *p, size_t n);
void free(void *p);
void *memcpy(void *d, const void *s, size_t n);
void *memmove(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
char *strchr(const char *s, int c);
void abort(void);
double ms_floor(double x);
double ms_ceil(double x);
double ms_trunc(double x);
double ms_sqrt(double x);
double ms_fabs(double x);
double ms_sin(double x);
double ms_cos(double x);
double ms_tan(double x);
double ms_atan(double x);
double ms_atan2(double y, double x);
double ms_asin(double x);
double ms_acos(double x);
double ms_exp(double x);
double ms_log(double x);
double ms_pow(double x, double y);
#define ms_log2(x) (ms_log(x) / 0.6931471805599453)
#define ms_log10(x) (ms_log(x) / 2.302585092994046)
#else
#include <stdlib.h>
#include <string.h>
#include <math.h>
#define ms_floor floor
#define ms_ceil ceil
#define ms_trunc trunc
#define ms_sqrt sqrt
#define ms_fabs fabs
#define ms_sin sin
#define ms_cos cos
#define ms_tan tan
#define ms_atan atan
#define ms_atan2 atan2
#define ms_asin asin
#define ms_acos acos
#define ms_exp exp
#define ms_log log
#define ms_pow pow
#define ms_log2 log2
#define ms_log10 log10
#endif

/* Output sink: stdout (fd 1) or stderr (fd 2). */
void ms_write(int fd, const char *s, size_t n);
/* Monotonic milliseconds, used only by Date.now and performance.now. */
double ms_now(void);

#endif
