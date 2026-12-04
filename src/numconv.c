/* Number <-> decimal text, exactly.

   Printing uses the Burger-Dybvig free-format algorithm over big integers:
   it yields the shortest digit string that reads back as the same double,
   which is what ECMAScript Number::toString requires. Reading uses the
   Clinger fast path when the digits and the power of ten are both exact
   doubles, and otherwise divides two big integers to get 63 quotient bits
   plus a sticky bit, then rounds once. No libm or libc formatting is used,
   so the output is the same on every platform, including wasm32. */
#include "ms.h"

#define NW 150
typedef struct Big {
    uint32_t w[NW];
    int n;
} Big;

static void big_set(Big *b, uint64_t v) {
    b->n = 0;
    while (v) {
        b->w[b->n++] = (uint32_t)v;
        v >>= 32;
    }
}
static void big_trim(Big *b) {
    while (b->n && !b->w[b->n - 1]) b->n--;
}
static void big_mul_small(Big *b, uint32_t m) {
    uint64_t carry = 0;
    for (int i = 0; i < b->n; i++) {
        uint64_t t = (uint64_t)b->w[i] * m + carry;
        b->w[i] = (uint32_t)t;
        carry = t >> 32;
    }
    if (carry && b->n < NW) b->w[b->n++] = (uint32_t)carry;
}
static void big_add_small(Big *b, uint32_t a) {
    uint64_t carry = a;
    for (int i = 0; i < b->n && carry; i++) {
        uint64_t t = (uint64_t)b->w[i] + carry;
        b->w[i] = (uint32_t)t;
        carry = t >> 32;
    }
    if (carry && b->n < NW) b->w[b->n++] = (uint32_t)carry;
}
static void big_pow10(Big *b, int k) {
    while (k >= 9) {
        big_mul_small(b, 1000000000u);
        k -= 9;
    }
    static const uint32_t p[] = {1, 10, 100, 1000, 10000, 100000, 1000000, 10000000, 100000000};
    if (k > 0) big_mul_small(b, p[k]);
}
static void big_shl(Big *b, int s) {
    if (!b->n || s <= 0) return;
    int ws = s / 32, bs = s % 32;
    int n = b->n + ws + 1;
    if (n > NW) n = NW;
    for (int i = n - 1; i >= 0; i--) {
        int src = i - ws;
        uint32_t hi = (src >= 0 && src < b->n) ? b->w[src] : 0;
        uint32_t lo = (src - 1 >= 0 && src - 1 < b->n) ? b->w[src - 1] : 0;
        b->w[i] = bs ? (hi << bs) | (lo >> (32 - bs)) : hi;
    }
    b->n = n;
    big_trim(b);
}
static int big_cmp(const Big *a, const Big *b) {
    if (a->n != b->n) return a->n < b->n ? -1 : 1;
    for (int i = a->n - 1; i >= 0; i--)
        if (a->w[i] != b->w[i]) return a->w[i] < b->w[i] ? -1 : 1;
    return 0;
}
static void big_add(Big *r, const Big *a, const Big *b) {
    uint64_t c = 0;
    int n = a->n > b->n ? a->n : b->n;
    for (int i = 0; i < n; i++) {
        uint64_t t = c + (i < a->n ? a->w[i] : 0) + (i < b->n ? b->w[i] : 0);
        r->w[i] = (uint32_t)t;
        c = t >> 32;
    }
    r->n = n;
    if (c && n < NW) r->w[r->n++] = (uint32_t)c;
}
static void big_sub(Big *a, const Big *b) { /* a -= b, a >= b */
    int64_t br = 0;
    for (int i = 0; i < a->n; i++) {
        int64_t t = (int64_t)a->w[i] - (i < b->n ? b->w[i] : 0) - br;
        br = t < 0;
        a->w[i] = (uint32_t)(t + (br ? ((int64_t)1 << 32) : 0));
    }
    big_trim(a);
}
static int big_bitlen(const Big *b) {
    if (!b->n) return 0;
    uint32_t t = b->w[b->n - 1];
    int l = 0;
    while (t) {
        l++;
        t >>= 1;
    }
    return (b->n - 1) * 32 + l;
}
/* q = a / b for a small quotient (< 2^32 here: at most 10), a = a % b. */
static uint32_t big_divsmallq(Big *a, const Big *b) {
    uint32_t q = 0;
    while (big_cmp(a, b) >= 0) {
        big_sub(a, b);
        q++;
    }
    return q;
}
static uint32_t big_divmod_small(Big *a, uint32_t d) {
    uint64_t r = 0;
    for (int i = a->n - 1; i >= 0; i--) {
        uint64_t cur = (r << 32) | a->w[i];
        a->w[i] = (uint32_t)(cur / d);
        r = cur % d;
    }
    big_trim(a);
    return (uint32_t)r;
}

static void split(double v, uint64_t *f, int *e) {
    uint64_t bits;
    memcpy(&bits, &v, 8);
    int be = (int)((bits >> 52) & 0x7FF);
    uint64_t m = bits & ((1ULL << 52) - 1);
    if (be == 0) {
        *f = m;
        *e = -1074;
    } else {
        *f = m | (1ULL << 52);
        *e = be - 1075;
    }
}

int dtoa_shortest(double v, char *digits, int *exp10) {
    uint64_t f;
    int e;
    split(v, &f, &e);
    Big r, s, mp, mm;
    int even = (f & 1) == 0;
    int unequal = (f == (1ULL << 52)) && e > -1074;
    if (e >= 0) {
        big_set(&r, f);
        big_shl(&r, e + 1 + unequal);
        big_set(&s, 2u << unequal);
        big_set(&mp, 1);
        big_shl(&mp, e + unequal);
        big_set(&mm, 1);
        big_shl(&mm, e);
    } else {
        big_set(&r, f << (1 + unequal));
        big_set(&s, 1);
        big_shl(&s, 1 - e + unequal);
        big_set(&mp, 1u << unequal);
        big_set(&mm, 1);
    }
    int bl = 0;
    for (uint64_t t = f; t; t >>= 1) bl++;
    int k = (int)ms_ceil((double)(e + bl - 1) * 0.30102999566398114 - 1e-10);
    if (k >= 0) {
        big_pow10(&s, k);
    } else {
        big_pow10(&r, -k);
        big_pow10(&mp, -k);
        big_pow10(&mm, -k);
    }
    Big t;
    big_add(&t, &r, &mp);
    if (big_cmp(&t, &s) >= (even ? 0 : 1)) {
        big_mul_small(&s, 10);
        k++;
    }
    int n = 0;
    for (;;) {
        big_mul_small(&r, 10);
        big_mul_small(&mp, 10);
        big_mul_small(&mm, 10);
        uint32_t d = big_divsmallq(&r, &s);
        int c = big_cmp(&r, &mm);
        int tc1 = even ? c <= 0 : c < 0;
        big_add(&t, &r, &mp);
        c = big_cmp(&t, &s);
        int tc2 = even ? c >= 0 : c > 0;
        if (!tc1 && !tc2) {
            digits[n++] = (char)('0' + d);
            continue;
        }
        if (tc1 && !tc2) {
            digits[n++] = (char)('0' + d);
        } else if (!tc1 && tc2) {
            digits[n++] = (char)('0' + d + 1);
        } else {
            Big r2 = r;
            big_shl(&r2, 1);
            int c2 = big_cmp(&r2, &s);
            if (c2 < 0 || (c2 == 0 && d % 2 == 0)) digits[n++] = (char)('0' + d);
            else digits[n++] = (char)('0' + d + 1);
        }
        break;
    }
    digits[n] = 0;
    *exp10 = k;
    return n;
}

static void put_int(char **o, int v) {
    char tmp[16];
    int n = 0;
    if (v < 0) {
        *(*o)++ = '-';
        v = -v;
    }
    do {
        tmp[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    while (n) *(*o)++ = tmp[--n];
}

void num_format(double d, char *out) {
    if (d != d) {
        memcpy(out, "NaN", 4);
        return;
    }
    if (d == 0) {
        memcpy(out, "0", 2);
        return;
    }
    char *o = out;
    if (d < 0) {
        *o++ = '-';
        d = -d;
    }
    if (d == 1.0 / 0.0) {
        memcpy(o, "Infinity", 9);
        return;
    }
    char dg[40];
    int n, k = 0;
    n = dtoa_shortest(d, dg, &k);
    if (n <= k && k <= 21) {
        memcpy(o, dg, (size_t)n);
        o += n;
        for (int i = 0; i < k - n; i++) *o++ = '0';
    } else if (0 < k && k <= 21) {
        memcpy(o, dg, (size_t)k);
        o += k;
        *o++ = '.';
        memcpy(o, dg + k, (size_t)(n - k));
        o += n - k;
    } else if (-6 < k && k <= 0) {
        *o++ = '0';
        *o++ = '.';
        for (int i = 0; i < -k; i++) *o++ = '0';
        memcpy(o, dg, (size_t)n);
        o += n;
    } else {
        *o++ = dg[0];
        if (n > 1) {
            *o++ = '.';
            memcpy(o, dg + 1, (size_t)(n - 1));
            o += n - 1;
        }
        *o++ = 'e';
        *o++ = (k - 1) < 0 ? '-' : '+';
        put_int(&o, (k - 1) < 0 ? -(k - 1) : (k - 1));
    }
    *o = 0;
}

/* Build a double from q * 2^e2, with `sticky` meaning there were nonzero bits
   below q. Rounds to nearest even, handles subnormals and overflow. */
static double make_double(uint64_t q, int e2, int sticky) {
    if (!q) return 0.0;
    int bl = 0;
    for (uint64_t t = q; t; t >>= 1) bl++;
    int exp = bl - 1 + e2; /* value in [2^exp, 2^(exp+1)) */
    int shift;
    if (exp >= -1022) shift = bl - 53;
    else shift = -1074 - e2;
    uint64_t mant;
    if (shift <= 0) {
        mant = q << -shift;
    } else if (shift >= 65) {
        return 0.0;
    } else if (shift == 64) {
        mant = (q > (1ULL << 63) || (q == (1ULL << 63) && sticky)) ? 1 : 0;
    } else {
        mant = q >> shift;
        uint64_t rem = q & ((1ULL << shift) - 1);
        uint64_t half = 1ULL << (shift - 1);
        if (rem > half || (rem == half && (sticky || (mant & 1)))) mant++;
    }
    /* mant is now an integer count of units of 2^(e2+shift) */
    int ue = e2 + shift;
    if (mant == (1ULL << 53)) {
        mant >>= 1;
        ue++;
    }
    uint64_t bits;
    if (mant < (1ULL << 52)) { /* subnormal */
        bits = mant;
    } else {
        int be = ue + 1075;
        if (be >= 0x7FF) return 1.0 / 0.0;
        bits = ((uint64_t)be << 52) | (mant & ((1ULL << 52) - 1));
    }
    double r;
    memcpy(&r, &bits, 8);
    return r;
}

double str_to_double(const char *s, size_t n, int *ok) {
    /* Accepts: digits [. digits] [e[+-]digits] with at least one digit. */
    char dg[800];
    int nd = 0, dexp = 0, sticky = 0, seen = 0;
    size_t i = 0;
    while (i < n && s[i] >= '0' && s[i] <= '9') {
        seen = 1;
        if (nd || s[i] != '0') {
            if (nd < 780) dg[nd++] = s[i];
            else {
                dexp++;
                if (s[i] != '0') sticky = 1;
            }
        }
        i++;
    }
    if (i < n && s[i] == '.') {
        i++;
        while (i < n && s[i] >= '0' && s[i] <= '9') {
            seen = 1;
            if (nd || s[i] != '0') {
                if (nd < 780) {
                    dg[nd++] = s[i];
                    dexp--;
                } else if (s[i] != '0') sticky = 1;
            } else dexp--;
            i++;
        }
    }
    if (!seen) {
        *ok = 0;
        return 0;
    }
    if (i < n && (s[i] == 'e' || s[i] == 'E')) {
        size_t j = i + 1;
        int neg = 0;
        if (j < n && (s[j] == '+' || s[j] == '-')) neg = s[j++] == '-';
        if (j < n && s[j] >= '0' && s[j] <= '9') {
            long ev = 0;
            while (j < n && s[j] >= '0' && s[j] <= '9') {
                if (ev < 100000) ev = ev * 10 + (s[j] - '0');
                j++;
            }
            dexp += (int)(neg ? -ev : ev);
            i = j;
        }
    }
    *ok = (i == n);
    while (nd > 0 && dg[nd - 1] == '0') {
        nd--;
        dexp++;
    }
    if (nd == 0) return 0.0;
    if (nd + dexp > 310) return 1.0 / 0.0;
    if (nd + dexp < -326) return 0.0;
    if (nd <= 15 && dexp >= -22 && dexp <= 22 && !sticky) {
        double v = 0;
        for (int j = 0; j < nd; j++) v = v * 10 + (dg[j] - '0');
        static const double p10[] = {1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11,
                                     1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};
        return dexp >= 0 ? v * p10[dexp] : v / p10[-dexp];
    }
    static Big N, D, R, T;
    big_set(&N, 0);
    for (int j = 0; j < nd; j++) {
        big_mul_small(&N, 10);
        big_add_small(&N, (uint32_t)(dg[j] - '0'));
    }
    big_set(&D, 1);
    if (dexp >= 0) big_pow10(&N, dexp);
    else big_pow10(&D, -dexp);
    int k = 63 + big_bitlen(&D) - big_bitlen(&N);
    if (k >= 0) big_shl(&N, k);
    else big_shl(&D, -k);
    /* quotient has 63 or 64 bits */
    R = N;
    uint64_t q = 0;
    for (int b = 64; b >= 0; b--) {
        T = D;
        big_shl(&T, b);
        if (big_cmp(&R, &T) >= 0) {
            big_sub(&R, &T);
            if (b < 64) q |= 1ULL << b;
        }
    }
    if (R.n) sticky = 1;
    return make_double(q, -k, sticky);
}

int num_to_fixed(double x, int f, char *out, size_t cap) {
    (void)cap;
    char *o = out;
    if (x < 0) {
        *o++ = '-';
        x = -x;
    }
    uint64_t m;
    int e;
    split(x, &m, &e);
    static Big n;
    big_set(&n, m);
    if (e >= 0) {
        big_shl(&n, e);
        big_pow10(&n, f);
    } else {
        big_pow10(&n, f);
        Big half;
        big_set(&half, 1);
        big_shl(&half, -e - 1);
        big_add(&n, &n, &half);
        /* shift right by -e */
        int s = -e, ws = s / 32, bs = s % 32;
        Big r;
        r.n = 0;
        for (int i = ws; i < n.n; i++) {
            uint32_t lo = n.w[i] >> bs;
            uint32_t hi = (bs && i + 1 < n.n) ? n.w[i + 1] << (32 - bs) : 0;
            r.w[r.n++] = lo | hi;
        }
        big_trim(&r);
        n = r;
    }
    char tmp[512];
    int nt = 0;
    while (n.n) tmp[nt++] = (char)('0' + big_divmod_small(&n, 10));
    while (nt < f + 1) tmp[nt++] = '0';
    for (int i = nt - 1; i >= 0; i--) {
        *o++ = tmp[i];
        if (i == f && f > 0) *o++ = '.';
    }
    *o = 0;
    return (int)(o - out);
}

int num_to_radix(double value, int radix, char *out, size_t cap) {
    static const char chars[] = "0123456789abcdefghijklmnopqrstuvwxyz";
    char buf[2200];
    int ic = 1100, fc = 1101;
    int neg = value < 0;
    if (neg) value = -value;
    double integer = ms_floor(value);
    double fraction = value - integer;
    uint64_t bits;
    memcpy(&bits, &value, 8);
    double next;
    uint64_t nb = bits + 1;
    memcpy(&next, &nb, 8);
    double delta = 0.5 * (next - value);
    double mind;
    uint64_t one = 1;
    memcpy(&mind, &one, 8);
    if (delta < mind) delta = mind;
    if (fraction >= delta) {
        buf[fc++] = '.';
        do {
            fraction *= radix;
            delta *= radix;
            int digit = (int)fraction;
            buf[fc++] = chars[digit];
            fraction -= digit;
            if (fraction > 0.5 || (fraction == 0.5 && (digit & 1))) {
                if (fraction + delta > 1) {
                    for (;;) {
                        fc--;
                        if (fc == 1101) {
                            integer += 1;
                            break;
                        }
                        char c = buf[fc];
                        int d = c > '9' ? (c - 'a' + 10) : (c - '0');
                        if (d + 1 < radix) {
                            buf[fc++] = chars[d + 1];
                            break;
                        }
                    }
                    break;
                }
            }
        } while (fraction >= delta && fc < 2190);
    }
    /* integer part, as V8 does it: low digits of huge values become zeros */
    while (integer / radix >= 9007199254740992.0) {
        integer /= radix;
        buf[ic--] = '0';
    }
    do {
        double rem = ms_fmod(integer, radix);
        buf[ic--] = chars[(int)rem];
        integer = (integer - rem) / radix;
    } while (integer > 0 && ic > 0);
    if (neg) buf[ic--] = '-';
    size_t len = (size_t)(fc - ic - 1);
    if (len + 1 > cap) len = cap - 1;
    memcpy(out, buf + ic + 1, len);
    out[len] = 0;
    return (int)len;
}

double ms_fmod(double x, double y) {
    uint64_t ux, uy, i;
    memcpy(&ux, &x, 8);
    memcpy(&uy, &y, 8);
    int ex = (int)(ux >> 52 & 0x7ff);
    int ey = (int)(uy >> 52 & 0x7ff);
    uint64_t sx = ux >> 63;
    if ((uy << 1) == 0 || y != y || ex == 0x7ff) return (x * y) / (x * y);
    if ((ux << 1) <= (uy << 1)) {
        if ((ux << 1) == (uy << 1)) return 0 * x;
        return x;
    }
    if (!ex) {
        for (i = ux << 12; i >> 63 == 0; ex--, i <<= 1) {}
        ux <<= -ex + 1;
    } else {
        ux &= -1ULL >> 12;
        ux |= 1ULL << 52;
    }
    if (!ey) {
        for (i = uy << 12; i >> 63 == 0; ey--, i <<= 1) {}
        uy <<= -ey + 1;
    } else {
        uy &= -1ULL >> 12;
        uy |= 1ULL << 52;
    }
    for (; ex > ey; ex--) {
        i = ux - uy;
        if (i >> 63 == 0) {
            if (i == 0) return 0 * x;
            ux = i;
        }
        ux <<= 1;
    }
    i = ux - uy;
    if (i >> 63 == 0) {
        if (i == 0) return 0 * x;
        ux = i;
    }
    for (; ux >> 52 == 0; ux <<= 1, ex--) {}
    if (ex > 0) {
        ux -= 1ULL << 52;
        ux |= (uint64_t)ex << 52;
    } else {
        ux >>= -ex + 1;
    }
    ux |= sx << 63;
    double r;
    memcpy(&r, &ux, 8);
    return r;
}
