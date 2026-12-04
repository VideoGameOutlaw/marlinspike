/* String and its prototype. Strings are UTF-16 code units, so length and
   charCodeAt count units and codePointAt and iteration join surrogates.
   There is no RegExp: split, replace and friends take string patterns. */
#include "ms.h"

#define ARG(i) ((i) < argc ? args[(i)] : V_UNDEF)
Value string_iterator(VM *vm, Value s);
Value symbol_descriptive(VM *vm, Value s);

static Value this_str(VM *vm, Value t, const char *m) {
    if (v_isstr(t)) return t;
    if (v_isnullish(t)) return throw_error(vm, E_TYPE, "String.prototype.%s called on null or undefined", m);
    if (v_iscls(t, OC_PRIM) && v_isstr(((ObjPrim *)v_obj(t))->prim)) return ((ObjPrim *)v_obj(t))->prim;
    return to_string(vm, t);
}

#define THIS_STR(m)                         \
    Value sv = this_str(vm, t, m);          \
    if (sv == V_EXC) return V_EXC;          \
    vm_root(vm, &sv, 1);                    \
    Str *s = v_str(sv);                     \
    (void)s;
#define RET(x)                \
    do {                      \
        Value r_ = (x);       \
        vm_unroot(vm, 1);     \
        return r_;            \
    } while (0)

static Value String_ctor(VM *vm, Value t, Value *args, int argc, Value newt) {
    (void)t;
    Value s;
    if (!argc) s = A.empty;
    else if (newt == V_UNDEF && v_issym(args[0])) s = symbol_descriptive(vm, args[0]);
    else s = to_string(vm, args[0]);
    if (s == V_EXC || newt == V_UNDEF) return s;
    Obj *proto = ctor_proto_from(vm, newt, vm->string_proto);
    ObjPrim *o = (ObjPrim *)obj_new(vm, proto, OC_PRIM, sizeof(ObjPrim));
    o->prim = s;
    return v_mkptr(o);
}

static Value String_fromCharCode(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    uint16_t *b = (uint16_t *)malloc(sizeof(uint16_t) * (size_t)(argc ? argc : 1));
    for (int i = 0; i < argc; i++) {
        double d;
        if (!to_number(vm, args[i], &d)) {
            free(b);
            return V_EXC;
        }
        b[i] = (uint16_t)to_uint32(d);
    }
    Value r = v_mkptr(str_new(vm, b, (uint32_t)argc));
    free(b);
    return r;
}

static Value String_fromCodePoint(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    uint16_t *b = (uint16_t *)malloc(sizeof(uint16_t) * (size_t)(argc * 2 + 1));
    uint32_t n = 0;
    for (int i = 0; i < argc; i++) {
        double d;
        if (!to_number(vm, args[i], &d)) {
            free(b);
            return V_EXC;
        }
        if (d != ms_trunc(d) || d < 0 || d > 0x10FFFF) {
            free(b);
            return throw_error(vm, E_RANGE, "Invalid code point %s", "value");
        }
        uint32_t c = (uint32_t)d;
        if (c >= 0x10000) {
            c -= 0x10000;
            b[n++] = (uint16_t)(0xD800 + (c >> 10));
            b[n++] = (uint16_t)(0xDC00 + (c & 0x3FF));
        } else b[n++] = (uint16_t)c;
    }
    Value r = v_mkptr(str_new(vm, b, n));
    free(b);
    return r;
}

static int arg_int(VM *vm, Value v, double dflt, double *out) {
    if (v == V_UNDEF) {
        *out = dflt;
        return 1;
    }
    double d;
    if (!to_number(vm, v, &d)) return 0;
    *out = to_integer(d);
    return 1;
}

static Value SP_charAt(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    THIS_STR("charAt");
    double i;
    if (!arg_int(vm, ARG(0), 0, &i)) RET(V_EXC);
    s = v_str(sv);
    if (i < 0 || i >= s->len) RET(A.empty);
    RET(v_mkptr(str_new(vm, s->c + (uint32_t)i, 1)));
}

static Value SP_charCodeAt(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    THIS_STR("charCodeAt");
    double i;
    if (!arg_int(vm, ARG(0), 0, &i)) RET(V_EXC);
    if (i < 0 || i >= s->len) RET(v_mknum(0.0 / 0.0));
    RET(v_mknum(s->c[(uint32_t)i]));
}

static Value SP_codePointAt(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    THIS_STR("codePointAt");
    double d;
    if (!arg_int(vm, ARG(0), 0, &d)) RET(V_EXC);
    if (d < 0 || d >= s->len) RET(V_UNDEF);
    uint32_t i = (uint32_t)d, c = s->c[i];
    if (c >= 0xD800 && c <= 0xDBFF && i + 1 < s->len && s->c[i + 1] >= 0xDC00 && s->c[i + 1] <= 0xDFFF)
        c = 0x10000 + ((c - 0xD800) << 10) + (s->c[i + 1] - 0xDC00);
    RET(v_mknum(c));
}

static Value SP_at(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    THIS_STR("at");
    double i;
    if (!arg_int(vm, ARG(0), 0, &i)) RET(V_EXC);
    if (i < 0) i += s->len;
    if (i < 0 || i >= s->len) RET(V_UNDEF);
    RET(v_mkptr(str_new(vm, s->c + (uint32_t)i, 1)));
}

static int64_t find(Str *s, Str *pat, int64_t from, int back) {
    if (pat->len > s->len) return -1;
    int64_t last = (int64_t)s->len - pat->len;
    if (back) {
        for (int64_t i = from > last ? last : from; i >= 0; i--)
            if (!memcmp(s->c + i, pat->c, sizeof(uint16_t) * pat->len)) return i;
    } else {
        for (int64_t i = from < 0 ? 0 : from; i <= last; i++)
            if (!memcmp(s->c + i, pat->c, sizeof(uint16_t) * pat->len)) return i;
    }
    return -1;
}

static Value str_arg(VM *vm, Value v) { return to_string(vm, v); }

static Value search(VM *vm, Value t, Value *args, int argc, int mode) {
    static const char *const names[] = {"indexOf", "lastIndexOf", "includes", "startsWith", "endsWith"};
    THIS_STR(names[mode]);
    Value pv = str_arg(vm, ARG(0));
    if (pv == V_EXC) RET(V_EXC);
    vm_root(vm, &pv, 1);
    double pos;
    int ok = arg_int(vm, ARG(1), mode == 1 ? 1e300 : mode == 4 ? (double)v_str(sv)->len : 0, &pos);
    vm_unroot(vm, 1);
    if (!ok) RET(V_EXC);
    if (mode == 1 && ARG(1) != V_UNDEF) {
        double d;
        to_number(vm, args[1], &d);
        if (d != d) pos = 1e300;
    }
    s = v_str(sv);
    Str *p = v_str(pv);
    if (pos < 0) pos = 0;
    if (pos > s->len) pos = s->len;
    switch (mode) {
    case 0: RET(v_mknum((double)find(s, p, (int64_t)pos, 0)));
    case 1: RET(v_mknum((double)find(s, p, (int64_t)pos, 1)));
    case 2: RET(v_bool(find(s, p, (int64_t)pos, 0) >= 0));
    case 3: RET(v_bool(pos + p->len <= s->len && !memcmp(s->c + (uint32_t)pos, p->c, sizeof(uint16_t) * p->len)));
    default: {
        double st = pos - p->len;
        RET(v_bool(st >= 0 && !memcmp(s->c + (uint32_t)st, p->c, sizeof(uint16_t) * p->len)));
    }
    }
}
static Value SP_indexOf(VM *vm, Value t, Value *a, int c, Value nt) { (void)nt; return search(vm, t, a, c, 0); }
static Value SP_lastIndexOf(VM *vm, Value t, Value *a, int c, Value nt) { (void)nt; return search(vm, t, a, c, 1); }
static Value SP_includes(VM *vm, Value t, Value *a, int c, Value nt) { (void)nt; return search(vm, t, a, c, 2); }
static Value SP_startsWith(VM *vm, Value t, Value *a, int c, Value nt) { (void)nt; return search(vm, t, a, c, 3); }
static Value SP_endsWith(VM *vm, Value t, Value *a, int c, Value nt) { (void)nt; return search(vm, t, a, c, 4); }

static Value SP_slice(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    THIS_STR("slice");
    double len = s->len, a, b;
    if (!arg_int(vm, ARG(0), 0, &a) || !arg_int(vm, ARG(1), len, &b)) RET(V_EXC);
    if (a < 0) a = a + len < 0 ? 0 : a + len;
    if (b < 0) b = b + len < 0 ? 0 : b + len;
    if (a > len) a = len;
    if (b > len) b = len;
    RET(str_sub(vm, sv, (uint32_t)a, (uint32_t)(b > a ? b : a)));
}

static Value SP_substring(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    THIS_STR("substring");
    double len = s->len, a, b;
    if (!arg_int(vm, ARG(0), 0, &a) || !arg_int(vm, ARG(1), len, &b)) RET(V_EXC);
    a = a < 0 ? 0 : a > len ? len : a;
    b = b < 0 ? 0 : b > len ? len : b;
    if (a > b) {
        double x = a;
        a = b;
        b = x;
    }
    RET(str_sub(vm, sv, (uint32_t)a, (uint32_t)b));
}

static Value SP_substr(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    THIS_STR("substr");
    double len = s->len, a, n;
    if (!arg_int(vm, ARG(0), 0, &a) || !arg_int(vm, ARG(1), len, &n)) RET(V_EXC);
    if (a < 0) a = a + len < 0 ? 0 : a + len;
    if (a > len) a = len;
    if (n < 0) n = 0;
    if (a + n > len) n = len - a;
    RET(str_sub(vm, sv, (uint32_t)a, (uint32_t)(a + n)));
}

static Value case_map(VM *vm, Value t, int upper) {
    THIS_STR(upper ? "toUpperCase" : "toLowerCase");
    uint32_t extra = 0;
    if (upper)
        for (uint32_t i = 0; i < s->len; i++) extra += s->c[i] == 0xDF;
    Str *r = str_new(vm, NULL, s->len + extra);
    s = v_str(sv);
    for (uint32_t i = 0, o = 0; i < s->len; i++) {
        if (upper && s->c[i] == 0xDF) {
            r->c[o++] = 'S';
            r->c[o++] = 'S';
        } else r->c[o++] = s->c[i];
    }
    for (uint32_t i = 0; i < r->len; i++) {
        uint16_t c = r->c[i];
        if (upper) {
            if ((c >= 'a' && c <= 'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7)) c -= 32;
            else if (c >= 0x3B1 && c <= 0x3C9 && c != 0x3C2) c -= 32;
            else if (c >= 0x430 && c <= 0x44F) c -= 32;
        } else {
            if ((c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7)) c += 32;
            else if (c >= 0x391 && c <= 0x3A9 && c != 0x3A2) c += 32;
            else if (c >= 0x410 && c <= 0x42F) c += 32;
        }
        r->c[i] = c;
    }
    RET(v_mkptr(r));
}
static Value SP_toUpperCase(VM *vm, Value t, Value *a, int c, Value nt) { (void)a; (void)c; (void)nt; return case_map(vm, t, 1); }
static Value SP_toLowerCase(VM *vm, Value t, Value *a, int c, Value nt) { (void)a; (void)c; (void)nt; return case_map(vm, t, 0); }

static int ws(uint16_t c) { return c == 9 || c == 10 || c == 11 || c == 12 || c == 13 || c == 32 || c == 0xA0 || c == 0xFEFF || c == 0x2028 || c == 0x2029 || c == 0x3000 || (c >= 0x2000 && c <= 0x200A); }

static Value trim(VM *vm, Value t, int left, int right) {
    THIS_STR("trim");
    uint32_t a = 0, b = s->len;
    if (left)
        while (a < b && ws(s->c[a])) a++;
    if (right)
        while (b > a && ws(s->c[b - 1])) b--;
    RET(str_sub(vm, sv, a, b));
}
static Value SP_trim(VM *vm, Value t, Value *a, int c, Value nt) { (void)a; (void)c; (void)nt; return trim(vm, t, 1, 1); }
static Value SP_trimStart(VM *vm, Value t, Value *a, int c, Value nt) { (void)a; (void)c; (void)nt; return trim(vm, t, 1, 0); }
static Value SP_trimEnd(VM *vm, Value t, Value *a, int c, Value nt) { (void)a; (void)c; (void)nt; return trim(vm, t, 0, 1); }

static Value pad(VM *vm, Value t, Value *args, int argc, int start) {
    THIS_STR(start ? "padStart" : "padEnd");
    double target;
    if (!arg_int(vm, ARG(0), 0, &target)) RET(V_EXC);
    Value fill = ARG(1) == V_UNDEF ? str_cstr(vm, " ") : to_string(vm, args[1]);
    if (fill == V_EXC) RET(V_EXC);
    s = v_str(sv);
    Str *f = v_str(fill);
    if (target <= s->len || !f->len) RET(sv);
    if (target > (1 << 28)) RET(throw_error(vm, E_RANGE, "Invalid string length"));
    uint32_t n = (uint32_t)target, padn = n - s->len;
    vm_root(vm, &fill, 1);
    Str *r = str_new(vm, NULL, n);
    vm_unroot(vm, 1);
    s = v_str(sv);
    f = v_str(fill);
    uint32_t off = start ? 0 : s->len;
    for (uint32_t i = 0; i < padn; i++) r->c[off + i] = f->c[i % f->len];
    memcpy(r->c + (start ? padn : 0), s->c, sizeof(uint16_t) * s->len);
    RET(v_mkptr(r));
}
static Value SP_padStart(VM *vm, Value t, Value *a, int c, Value nt) { (void)nt; return pad(vm, t, a, c, 1); }
static Value SP_padEnd(VM *vm, Value t, Value *a, int c, Value nt) { (void)nt; return pad(vm, t, a, c, 0); }

static Value SP_repeat(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    THIS_STR("repeat");
    double n;
    if (!arg_int(vm, ARG(0), 0, &n)) RET(V_EXC);
    if (n < 0 || n == 1.0 / 0.0) RET(throw_error(vm, E_RANGE, "Invalid count value: %s", "count"));
    s = v_str(sv);
    if ((double)s->len * n > (1 << 28)) RET(throw_error(vm, E_RANGE, "Invalid string length"));
    Str *r = str_new(vm, NULL, (uint32_t)(s->len * n));
    s = v_str(sv);
    for (uint32_t i = 0; i < (uint32_t)n; i++) memcpy(r->c + i * s->len, s->c, sizeof(uint16_t) * s->len);
    RET(v_mkptr(r));
}

static Value SP_split(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    THIS_STR("split");
    Value out = v_mkptr(arr_new(vm, 0));
    vm_root(vm, &out, 1);
    double lim = 4294967295.0;
    if (ARG(1) != V_UNDEF) {
        double d;
        if (!to_number(vm, args[1], &d)) {
            vm_unroot(vm, 1);
            RET(V_EXC);
        }
        lim = to_uint32(d);
    }
    ObjArray *a = (ObjArray *)v_obj(out);
    if (ARG(0) == V_UNDEF) {
        if (lim > 0) arr_push(vm, a, sv);
        vm_unroot(vm, 1);
        RET(out);
    }
    Value pv = to_string(vm, args[0]);
    if (pv == V_EXC) {
        vm_unroot(vm, 1);
        RET(V_EXC);
    }
    vm_root(vm, &pv, 1);
    s = v_str(sv);
    Str *p = v_str(pv);
    if (!p->len) {
        for (uint32_t i = 0; i < s->len && a->len < lim; i++) arr_push(vm, a, v_mkptr(str_new(vm, v_str(sv)->c + i, 1)));
    } else {
        int64_t from = 0, at;
        while (a->len < lim && (at = find(v_str(sv), v_str(pv), from, 0)) >= 0) {
            arr_push(vm, a, str_sub(vm, sv, (uint32_t)from, (uint32_t)at));
            from = at + v_str(pv)->len;
        }
        if (a->len < lim) arr_push(vm, a, str_sub(vm, sv, (uint32_t)from, v_str(sv)->len));
    }
    vm_unroot(vm, 2);
    RET(out);
}

static Value SP_concat(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    THIS_STR("concat");
    Value acc = sv;
    vm_root(vm, &acc, 1);
    for (int i = 0; i < argc; i++) {
        Value x = to_string(vm, args[i]);
        if (x == V_EXC) {
            vm_unroot(vm, 1);
            RET(V_EXC);
        }
        acc = str_concat(vm, acc, x);
    }
    vm_unroot(vm, 1);
    RET(acc);
}

/* replacement patterns: $$ $& $` $' */
typedef struct U16B {
    uint16_t *v;
    uint32_t n, cap;
} U16B;
static void ub_put(U16B *b, const uint16_t *c, uint32_t n) {
    if (!n) return;
    if (b->n + n > b->cap) {
        b->cap = (b->n + n) * 2 + 16;
        b->v = (uint16_t *)realloc(b->v, sizeof(uint16_t) * b->cap);
    }
    memcpy(b->v + b->n, c, sizeof(uint16_t) * n);
    b->n += n;
}

static Value replace_impl(VM *vm, Value t, Value *args, int argc, int all) {
    THIS_STR(all ? "replaceAll" : "replace");
    Value pv = to_string(vm, ARG(0));
    if (pv == V_EXC) RET(V_EXC);
    vm_root(vm, &pv, 1);
    Value rep = ARG(1);
    int fn = is_callable(rep);
    if (!fn) {
        rep = to_string(vm, rep);
        if (rep == V_EXC) {
            vm_unroot(vm, 1);
            RET(V_EXC);
        }
    }
    vm_root(vm, &rep, 1);
    U16B b = {0};
    int64_t from = 0, at;
    uint32_t plen = v_str(pv)->len;
    Value res = V_UNDEF;
    while ((at = find(v_str(sv), v_str(pv), from, 0)) >= 0) {
        Str *s2 = v_str(sv);
        ub_put(&b, s2->c + from, (uint32_t)(at - from));
        if (fn) {
            Value cargs[3] = {pv, v_mknum((double)at), sv};
            Value r = vm_call(vm, rep, V_UNDEF, cargs, 3);
            if (r != V_EXC) r = to_string(vm, r);
            if (r == V_EXC) {
                res = V_EXC;
                goto out;
            }
            ub_put(&b, v_str(r)->c, v_str(r)->len);
        } else {
            Str *r = v_str(rep);
            s2 = v_str(sv);
            for (uint32_t i = 0; i < r->len; i++) {
                if (r->c[i] == '$' && i + 1 < r->len) {
                    uint16_t c = r->c[i + 1];
                    if (c == '$') { ub_put(&b, r->c + i, 1); i++; continue; }
                    if (c == '&') { ub_put(&b, s2->c + at, plen); i++; continue; }
                    if (c == '`') { ub_put(&b, s2->c, (uint32_t)at); i++; continue; }
                    if (c == '\'') { ub_put(&b, s2->c + at + plen, s2->len - (uint32_t)at - plen); i++; continue; }
                }
                ub_put(&b, r->c + i, 1);
            }
        }
        from = at + plen;
        if (!all) break;
        if (!plen) {
            if (from >= (int64_t)v_str(sv)->len) {
                from = v_str(sv)->len;
                at = -2;
                break;
            }
            ub_put(&b, v_str(sv)->c + from, 1);
            from++;
        }
    }
    {
        Str *s2 = v_str(sv);
        if (from < (int64_t)s2->len) ub_put(&b, s2->c + from, s2->len - (uint32_t)from);
        res = v_mkptr(str_new(vm, b.v, b.n));
    }
out:
    free(b.v);
    vm_unroot(vm, 2);
    RET(res);
}
static Value SP_replace(VM *vm, Value t, Value *a, int c, Value nt) { (void)nt; return replace_impl(vm, t, a, c, 0); }
static Value SP_replaceAll(VM *vm, Value t, Value *a, int c, Value nt) { (void)nt; return replace_impl(vm, t, a, c, 1); }

static Value SP_localeCompare(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    THIS_STR("localeCompare");
    Value o = to_string(vm, ARG(0));
    if (o == V_EXC) RET(V_EXC);
    RET(v_mknum(str_cmp(v_str(sv), v_str(o))));
}

static Value SP_toString(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)args; (void)argc; (void)nt;
    if (v_isstr(t)) return t;
    if (v_iscls(t, OC_PRIM) && v_isstr(((ObjPrim *)v_obj(t))->prim)) return ((ObjPrim *)v_obj(t))->prim;
    return throw_error(vm, E_TYPE, "String.prototype.toString requires that 'this' be a String");
}

static Value SP_iterator(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)args; (void)argc; (void)nt;
    Value sv = this_str(vm, t, "[Symbol.iterator]");
    if (sv == V_EXC) return V_EXC;
    return string_iterator(vm, sv);
}

static Value SP_normalize(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)args; (void)argc; (void)nt;
    return this_str(vm, t, "normalize");
}

void init_string(VM *vm) {
    Value sc = make_ctor(vm, "String", String_ctor, 1, vm->string_proto);
    def_native(vm, v_obj(sc), "fromCharCode", String_fromCharCode, 1);
    def_native(vm, v_obj(sc), "fromCodePoint", String_fromCodePoint, 1);
    Obj *P = vm->string_proto;
#define D(n, a) def_native(vm, P, #n, SP_##n, a)
    D(charAt, 1); D(charCodeAt, 1); D(codePointAt, 1); D(at, 1); D(indexOf, 1); D(lastIndexOf, 1);
    D(includes, 1); D(startsWith, 1); D(endsWith, 1); D(slice, 2); D(substring, 2); D(substr, 2);
    D(toUpperCase, 0); D(toLowerCase, 0); D(trim, 0); D(trimStart, 0); D(trimEnd, 0); D(padStart, 2);
    D(padEnd, 2); D(repeat, 1); D(split, 2); D(concat, 1); D(replace, 2); D(replaceAll, 2);
    D(localeCompare, 1); D(toString, 0); D(normalize, 0);
#undef D
    obj_define(vm, P, str_ascii_atom(vm, "valueOf"), prop_get(vm, v_mkptr(P), A.toString), A_W | A_C);
    obj_define(vm, P, str_ascii_atom(vm, "toLocaleUpperCase"), prop_get(vm, v_mkptr(P), str_ascii_atom(vm, "toUpperCase")), A_W | A_C);
    obj_define(vm, P, str_ascii_atom(vm, "toLocaleLowerCase"), prop_get(vm, v_mkptr(P), str_ascii_atom(vm, "toLowerCase")), A_W | A_C);
    obj_define(vm, P, vm->sym_iterator, native_new(vm, SP_iterator, "[Symbol.iterator]", 0, 0), A_W | A_C);
}
