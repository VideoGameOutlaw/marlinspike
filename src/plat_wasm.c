/* The small part of a C library the engine needs on wasm32, written from
   scratch: a segregated-fit allocator over memory.grow, memory and string
   helpers, and libm replacements. The math functions use range reduction
   plus polynomial or series evaluation; they are accurate to about 1e-15
   relative error but, unlike the native build's libm, not always correctly
   rounded in the last bit. */
#include "plat.h"

#if defined(__wasm__)

extern unsigned char __heap_base;
static uintptr_t heap_top, heap_end;

/* size classes: 16, 32, ... 2^20 bytes; bigger blocks use a first-fit list */
#define NCLASS 17
typedef struct FreeBlock {
    struct FreeBlock *next;
    size_t size;
} FreeBlock;
static FreeBlock *bins[NCLASS], *big_list;

static int class_of(size_t n) {
    int c = 0;
    size_t s = 16;
    while (s < n) {
        s <<= 1;
        c++;
    }
    return c;
}

static void *grow(size_t n) {
    if (!heap_top) heap_top = ((uintptr_t)&__heap_base + 15) & ~(uintptr_t)15;
    if (!heap_end) heap_end = __builtin_wasm_memory_size(0) * 65536;
    if (heap_top + n > heap_end) {
        size_t need = (heap_top + n - heap_end + 65535) / 65536;
        if (__builtin_wasm_memory_grow(0, need) == (size_t)-1) return 0;
        heap_end += need * 65536;
    }
    void *p = (void *)heap_top;
    heap_top += n;
    return p;
}

void *malloc(size_t n) {
    if (!n) n = 1;
    size_t total = (n + 16 + 15) & ~(size_t)15;
    size_t *h;
    if (total <= ((size_t)16 << (NCLASS - 1))) {
        int c = class_of(total);
        if (bins[c]) {
            FreeBlock *b = bins[c];
            bins[c] = b->next;
            h = (size_t *)b;
        } else {
            h = (size_t *)grow((size_t)16 << c);
            if (!h) return 0;
        }
        h[0] = (size_t)16 << c;
    } else {
        FreeBlock **pp = &big_list;
        h = 0;
        while (*pp) {
            if ((*pp)->size >= total) {
                FreeBlock *b = *pp;
                *pp = b->next;
                h = (size_t *)b;
                h[0] = b->size;
                break;
            }
            pp = &(*pp)->next;
        }
        if (!h) {
            h = (size_t *)grow(total);
            if (!h) return 0;
            h[0] = total;
        }
    }
    return (char *)h + 16;
}

void free(void *p) {
    if (!p) return;
    size_t *h = (size_t *)((char *)p - 16);
    size_t size = h[0];
    FreeBlock *b = (FreeBlock *)h;
    b->size = size;
    if (size <= ((size_t)16 << (NCLASS - 1))) {
        int c = class_of(size);
        b->next = bins[c];
        bins[c] = b;
    } else {
        b->next = big_list;
        big_list = b;
    }
}

void *calloc(size_t n, size_t m) {
    void *p = malloc(n * m);
    if (p) memset(p, 0, n * m);
    return p;
}

void *realloc(void *p, size_t n) {
    if (!p) return malloc(n);
    size_t have = ((size_t *)((char *)p - 16))[0] - 16;
    if (n <= have) return p;
    void *q = malloc(n);
    if (q) memcpy(q, p, have);
    free(p);
    return q;
}

void *memcpy(void *d, const void *s, size_t n) {
    unsigned char *dd = (unsigned char *)d;
    const unsigned char *ss = (const unsigned char *)s;
    while (n--) *dd++ = *ss++;
    return d;
}

void *memmove(void *d, const void *s, size_t n) {
    unsigned char *dd = (unsigned char *)d;
    const unsigned char *ss = (const unsigned char *)s;
    if (dd < ss) while (n--) *dd++ = *ss++;
    else while (n--) dd[n] = ss[n];
    return d;
}

void *memset(void *d, int c, size_t n) {
    unsigned char *dd = (unsigned char *)d;
    while (n--) *dd++ = (unsigned char)c;
    return d;
}

int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = (const unsigned char *)a, *y = (const unsigned char *)b;
    for (size_t i = 0; i < n; i++)
        if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}

size_t strlen(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

char *strchr(const char *s, int c) {
    for (;; s++) {
        if (*s == (char)c) return (char *)s;
        if (!*s) return 0;
    }
}

void abort(void) { __builtin_trap(); }

/* ---- math */
double ms_floor(double x) { return __builtin_floor(x); }
double ms_ceil(double x) { return __builtin_ceil(x); }
double ms_trunc(double x) { return __builtin_trunc(x); }
double ms_sqrt(double x) { return __builtin_sqrt(x); }
double ms_fabs(double x) { return __builtin_fabs(x); }

static double scale2(double x, int k) { /* x * 2^k without overflow in steps */
    while (k > 1000) { x *= 0x1p1000; k -= 1000; }
    while (k < -1000) { x *= 0x1p-1000; k += 1000; }
    uint64_t b = (uint64_t)(k + 1023) << 52;
    double f;
    memcpy(&f, &b, 8);
    return x * f;
}

double ms_exp(double x) {
    if (x != x) return x;
    if (x > 709.8) return 1.0 / 0.0;
    if (x < -745.2) return 0.0;
    double kd = __builtin_floor(x * 1.4426950408889634 + 0.5);
    int k = (int)kd;
    double r = (x - kd * 6.93147180369123816490e-01) - kd * 1.90821492927058770002e-10;
    double t = 1, s = 1;
    for (int i = 1; i < 18; i++) {
        t *= r / i;
        s += t;
    }
    return scale2(s, k);
}

double ms_log(double x) {
    if (x != x || x < 0) return 0.0 / 0.0;
    if (x == 0) return -1.0 / 0.0;
    if (x == 1.0 / 0.0) return x;
    uint64_t b;
    memcpy(&b, &x, 8);
    int e = (int)((b >> 52) & 0x7FF);
    if (!e) { /* subnormal */
        x *= 0x1p54;
        memcpy(&b, &x, 8);
        e = (int)((b >> 52) & 0x7FF) - 54;
    }
    int k = e - 1023;
    b = (b & 0x000FFFFFFFFFFFFFULL) | 0x3FF0000000000000ULL;
    double m;
    memcpy(&m, &b, 8);
    if (m > 1.4142135623730951) {
        m *= 0.5;
        k++;
    }
    double s = (m - 1) / (m + 1), s2 = s * s, term = s, sum = 0;
    for (int i = 1; i < 40; i += 2) {
        sum += term / i;
        term *= s2;
    }
    return 2 * sum + k * 6.93147180369123816490e-01 + k * 1.90821492927058770002e-10;
}

double ms_pow(double x, double y) {
    if (y == 0) return 1;
    if (x != x || y != y) return 0.0 / 0.0;
    if (y == __builtin_trunc(y) && __builtin_fabs(y) < 2147483648.0) {
        long long n = (long long)y;
        int neg = n < 0;
        if (neg) n = -n;
        double r = 1, base = x;
        while (n) {
            if (n & 1) r *= base;
            base *= base;
            n >>= 1;
        }
        if (!neg) return r;
        if (r == 1.0 / 0.0 || r == -1.0 / 0.0) return ms_pow(1 / x, -y); /* avoid overflow before inverting */
        return 1 / r;
    }
    if (x < 0) return 0.0 / 0.0;
    if (x == 0) return y > 0 ? 0 : 1.0 / 0.0;
    return ms_exp(y * ms_log(x));
}

/* reduce x to r in [-pi/4, pi/4] with x = q*pi/2 + r (Cody-Waite) */
static double reduce(double x, int *q) {
    double kd = __builtin_floor(x * 0.6366197723675814 + 0.5);
    *q = (int)((long long)kd & 3);
    return ((x - kd * 1.57079632673412561417e+00) - kd * 6.07710050650619224932e-11) - kd * 2.02226624879595063154e-21;
}
static double sin_poly(double r) {
    double r2 = r * r, t = r, s = r;
    for (int i = 1; i < 12; i++) {
        t *= -r2 / ((2 * i) * (2 * i + 1));
        s += t;
    }
    return s;
}
static double cos_poly(double r) {
    double r2 = r * r, t = 1, s = 1;
    for (int i = 1; i < 12; i++) {
        t *= -r2 / ((2 * i - 1) * (2 * i));
        s += t;
    }
    return s;
}
double ms_sin(double x) {
    if (x != x || __builtin_fabs(x) == 1.0 / 0.0) return 0.0 / 0.0;
    if (x == 0) return x;
    int q;
    double r = reduce(x, &q);
    switch (q) {
    case 0: return sin_poly(r);
    case 1: return cos_poly(r);
    case 2: return -sin_poly(r);
    default: return -cos_poly(r);
    }
}
double ms_cos(double x) {
    if (x != x || __builtin_fabs(x) == 1.0 / 0.0) return 0.0 / 0.0;
    int q;
    double r = reduce(x, &q);
    switch (q) {
    case 0: return cos_poly(r);
    case 1: return -sin_poly(r);
    case 2: return -cos_poly(r);
    default: return sin_poly(r);
    }
}
double ms_tan(double x) { return ms_sin(x) / ms_cos(x); }

double ms_atan(double x) {
    if (x != x) return x;
    int neg = x < 0;
    if (neg) x = -x;
    int inv = x > 1;
    if (inv) x = 1 / x;
    /* atan(x) = 2 atan(x / (1 + sqrt(1 + x^2))) brings x below tan(pi/8) */
    double y = x / (1 + __builtin_sqrt(1 + x * x));
    y = y / (1 + __builtin_sqrt(1 + y * y));
    double y2 = y * y, t = y, s = 0;
    for (int i = 1; i < 60; i += 2) {
        s += t / i;
        t *= -y2;
    }
    s *= 4;
    if (inv) s = 1.5707963267948966 - s;
    return neg ? -s : s;
}
double ms_atan2(double y, double x) {
    if (x != x || y != y) return 0.0 / 0.0;
    if (x == 0) {
        if (y == 0) return (__builtin_signbit(x) ? 3.141592653589793 : 0) * (__builtin_signbit(y) ? -1 : 1);
        return y > 0 ? 1.5707963267948966 : -1.5707963267948966;
    }
    double a = ms_atan(y / x);
    if (x > 0) return a;
    return __builtin_signbit(y) ? a - 3.141592653589793 : a + 3.141592653589793;
}
double ms_asin(double x) {
    if (x != x || x > 1 || x < -1) return 0.0 / 0.0;
    return ms_atan2(x, __builtin_sqrt(1 - x * x));
}
double ms_acos(double x) {
    if (x != x || x > 1 || x < -1) return 0.0 / 0.0;
    return ms_atan2(__builtin_sqrt(1 - x * x), x);
}

#else
typedef int ms_plat_wasm_unused;
#endif
