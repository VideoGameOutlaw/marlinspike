/* UTF-16 strings, the atom table, byte buffers and a small formatter. */
#include "ms.h"

Str *str_new(VM *vm, const uint16_t *c, uint32_t len) {
    Str *s = (Str *)gc_alloc(vm, sizeof(Str) + sizeof(uint16_t) * (len ? len : 1), T_STRING, 0);
    s->len = len;
    if (c && len) memcpy(s->c, c, sizeof(uint16_t) * len);
    return s;
}

uint32_t str_hash(Str *s) {
    if (s->hash) return s->hash;
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < s->len; i++) {
        h ^= s->c[i];
        h *= 16777619u;
    }
    if (!h) h = 1;
    s->hash = h;
    return h;
}

int str_eq(Str *a, Str *b) {
    if (a == b) return 1;
    if (a->len != b->len) return 0;
    if (a->atom && b->atom) return 0;
    return memcmp(a->c, b->c, sizeof(uint16_t) * a->len) == 0;
}

int str_cmp(Str *a, Str *b) {
    uint32_t n = a->len < b->len ? a->len : b->len;
    for (uint32_t i = 0; i < n; i++)
        if (a->c[i] != b->c[i]) return a->c[i] < b->c[i] ? -1 : 1;
    return a->len < b->len ? -1 : a->len > b->len ? 1 : 0;
}

int str_eq_ascii(Str *s, const char *a) {
    size_t n = strlen(a);
    if (n != s->len) return 0;
    for (size_t i = 0; i < n; i++)
        if (s->c[i] != (uint8_t)a[i]) return 0;
    return 1;
}

int str_is_index(Str *s, uint32_t *out) {
    if (s->idxstate == 0) {
        s->idxstate = 2;
        if (s->len > 0 && s->len <= 10 && !(s->c[0] == '0' && s->len > 1)) {
            uint64_t v = 0;
            uint32_t i;
            for (i = 0; i < s->len; i++) {
                if (s->c[i] < '0' || s->c[i] > '9') break;
                v = v * 10 + (s->c[i] - '0');
            }
            if (i == s->len && v < 4294967295ULL) {
                s->idxstate = 1;
                s->idx = (uint32_t)v;
            }
        }
    }
    if (s->idxstate == 1) {
        *out = s->idx;
        return 1;
    }
    return 0;
}

Value str_from_utf8(VM *vm, const char *p, size_t n) {
    uint16_t *tmp = (uint16_t *)malloc(sizeof(uint16_t) * (n + 1));
    uint32_t len = 0;
    const uint8_t *s = (const uint8_t *)p;
    for (size_t i = 0; i < n;) {
        uint32_t c = s[i];
        int extra = 0;
        if (c < 0x80) {
            i++;
        } else if ((c & 0xE0) == 0xC0) {
            c &= 0x1F;
            extra = 1;
        } else if ((c & 0xF0) == 0xE0) {
            c &= 0x0F;
            extra = 2;
        } else if ((c & 0xF8) == 0xF0) {
            c &= 0x07;
            extra = 3;
        } else {
            c = 0xFFFD;
            i++;
        }
        if (extra) {
            if (i + (size_t)extra >= n) {
                c = 0xFFFD;
                i = n;
            } else {
                int bad = 0;
                for (int k = 1; k <= extra; k++) {
                    if ((s[i + (size_t)k] & 0xC0) != 0x80) bad = 1;
                    c = (c << 6) | (s[i + (size_t)k] & 0x3F);
                }
                i += (size_t)extra + 1;
                if (bad) c = 0xFFFD;
            }
        }
        if (c >= 0x10000) {
            c -= 0x10000;
            tmp[len++] = (uint16_t)(0xD800 + (c >> 10));
            tmp[len++] = (uint16_t)(0xDC00 + (c & 0x3FF));
        } else {
            tmp[len++] = (uint16_t)c;
        }
    }
    Str *r = str_new(vm, tmp, len);
    free(tmp);
    return v_mkptr(r);
}

Value str_cstr(VM *vm, const char *s) { return str_from_utf8(vm, s, strlen(s)); }

/* ---- atoms: interned strings used as property keys; never freed */
static Str **atoms;
static uint32_t natoms, catoms;

static void atoms_grow(void) {
    uint32_t nc = catoms ? catoms * 2 : 1024;
    Str **na = (Str **)calloc(nc, sizeof(Str *));
    for (uint32_t i = 0; i < catoms; i++)
        if (atoms[i]) {
            uint32_t h = str_hash(atoms[i]) & (nc - 1);
            while (na[h]) h = (h + 1) & (nc - 1);
            na[h] = atoms[i];
        }
    free(atoms);
    atoms = na;
    catoms = nc;
}

Value atom_intern(VM *vm, Value v) {
    (void)vm;
    Str *s = v_str(v);
    if (s->atom) return v;
    if ((natoms + 1) * 2 > catoms) atoms_grow();
    uint32_t h = str_hash(s) & (catoms - 1);
    while (atoms[h]) {
        Str *a = atoms[h];
        if (a->len == s->len && memcmp(a->c, s->c, sizeof(uint16_t) * s->len) == 0) return v_mkptr(a);
        h = (h + 1) & (catoms - 1);
    }
    s->atom = 1;
    s->h.perm = 1;
    atoms[h] = s;
    natoms++;
    return v;
}

void atoms_reset(void) {
    free(atoms);
    atoms = NULL;
    natoms = catoms = 0;
}

Value str_ascii_atom(VM *vm, const char *s) { return atom_intern(vm, str_cstr(vm, s)); }

Value str_concat(VM *vm, Value a, Value b) {
    Str *x = v_str(a), *y = v_str(b);
    if (!x->len) return b;
    if (!y->len) return a;
    uint64_t len = (uint64_t)x->len + y->len;
    if (len > (1u << 29)) return throw_error(vm, E_RANGE, "Invalid string length");
    Str *r = str_new(vm, NULL, (uint32_t)len);
    x = v_str(a);
    y = v_str(b);
    memcpy(r->c, x->c, sizeof(uint16_t) * x->len);
    memcpy(r->c + x->len, y->c, sizeof(uint16_t) * y->len);
    return v_mkptr(r);
}

Value str_sub(VM *vm, Value s, uint32_t from, uint32_t to) {
    Str *x = v_str(s);
    if (from == 0 && to == x->len) return s;
    if (to <= from) return v_mkptr(str_new(vm, NULL, 0));
    return v_mkptr(str_new(vm, x->c + from, to - from));
}

Value num_to_str(VM *vm, double d) {
    char buf[64];
    num_format(d, buf);
    return str_cstr(vm, buf);
}

Value index_key(VM *vm, uint32_t i) {
    char buf[16];
    ms_snprintf(buf, sizeof buf, "%u", i);
    return atom_intern(vm, str_cstr(vm, buf));
}

/* ---- buffers */
void buf_put(Buf *b, const char *s, size_t n) {
    if (b->n + n + 1 > b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 256;
        while (nc < b->n + n + 1) nc *= 2;
        b->p = (char *)realloc(b->p, nc);
        b->cap = nc;
    }
    memcpy(b->p + b->n, s, n);
    b->n += n;
    b->p[b->n] = 0;
}
void buf_puts(Buf *b, const char *s) { buf_put(b, s, strlen(s)); }
void buf_putc(Buf *b, char c) { buf_put(b, &c, 1); }

void buf_put_str(Buf *b, Str *s) { buf_put_str_range(b, s, 0, s->len); }

/* UTF-8 of the code units [from, to) of s; lone surrogates become U+FFFD. */
void buf_put_str_range(Buf *b, Str *s, uint32_t from, uint32_t to) {
    for (uint32_t i = from; i < to; i++) {
        uint32_t c = s->c[i];
        if (c >= 0xD800 && c <= 0xDBFF && i + 1 < to && s->c[i + 1] >= 0xDC00 && s->c[i + 1] <= 0xDFFF) {
            c = 0x10000 + ((c - 0xD800) << 10) + (s->c[i + 1] - 0xDC00);
            i++;
        } else if (c >= 0xD800 && c <= 0xDFFF) {
            c = 0xFFFD;
        }
        char o[4];
        int n;
        if (c < 0x80) {
            o[0] = (char)c;
            n = 1;
        } else if (c < 0x800) {
            o[0] = (char)(0xC0 | (c >> 6));
            o[1] = (char)(0x80 | (c & 0x3F));
            n = 2;
        } else if (c < 0x10000) {
            o[0] = (char)(0xE0 | (c >> 12));
            o[1] = (char)(0x80 | ((c >> 6) & 0x3F));
            o[2] = (char)(0x80 | (c & 0x3F));
            n = 3;
        } else {
            o[0] = (char)(0xF0 | (c >> 18));
            o[1] = (char)(0x80 | ((c >> 12) & 0x3F));
            o[2] = (char)(0x80 | ((c >> 6) & 0x3F));
            o[3] = (char)(0x80 | (c & 0x3F));
            n = 4;
        }
        buf_put(b, o, (size_t)n);
    }
}

char *str_to_utf8(Str *s, size_t *outlen) {
    Buf b = {0};
    buf_put(&b, "", 0);
    buf_put_str(&b, s);
    if (outlen) *outlen = b.n;
    return b.p;
}

/* ---- formatter: %s %d %u %ld %lu %zu %x %c %% and %.*s */
int ms_vsnprintf(char *out, size_t cap, const char *fmt, va_list ap) {
    size_t n = 0;
#define EMIT(ch)                         \
    do {                                 \
        if (n + 1 < cap) out[n] = (ch);  \
        n++;                             \
    } while (0)
    for (const char *f = fmt; *f; f++) {
        if (*f != '%') {
            EMIT(*f);
            continue;
        }
        f++;
        int lng = 0, prec = -1;
        if (*f == '.' && f[1] == '*') {
            prec = va_arg(ap, int);
            f += 2;
        }
        while (*f == 'l' || *f == 'z') {
            lng = 1;
            f++;
        }
        char tmp[32];
        int tn = 0;
        switch (*f) {
        case 's': {
            const char *s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            for (int i = 0; s[i] && (prec < 0 || i < prec); i++) EMIT(s[i]);
            break;
        }
        case 'c': EMIT((char)va_arg(ap, int)); break;
        case '%': EMIT('%'); break;
        case 'd': {
            long long v = lng ? va_arg(ap, long) : va_arg(ap, int);
            unsigned long long u = v < 0 ? (unsigned long long)(-(v + 1)) + 1 : (unsigned long long)v;
            if (v < 0) EMIT('-');
            do {
                tmp[tn++] = (char)('0' + u % 10);
                u /= 10;
            } while (u);
            while (tn) EMIT(tmp[--tn]);
            break;
        }
        case 'u':
        case 'x': {
            unsigned long long u = lng ? (unsigned long long)va_arg(ap, size_t) : va_arg(ap, unsigned);
            unsigned base = *f == 'x' ? 16 : 10;
            do {
                tmp[tn++] = "0123456789abcdef"[u % base];
                u /= base;
            } while (u);
            while (tn) EMIT(tmp[--tn]);
            break;
        }
        default: EMIT('%'); EMIT(*f); break;
        }
    }
    if (cap) out[n < cap ? n : cap - 1] = 0;
#undef EMIT
    return (int)n;
}

int ms_snprintf(char *out, size_t cap, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = ms_vsnprintf(out, cap, fmt, ap);
    va_end(ap);
    return r;
}

void buf_printf(Buf *b, const char *fmt, ...) {
    char tmp[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = ms_vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    buf_put(b, tmp, (size_t)(n < (int)sizeof tmp ? n : (int)sizeof tmp - 1));
}
