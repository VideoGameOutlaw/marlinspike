/* Boolean, Number, the number-parsing globals, Math, console and Date.now. */
#include "ms.h"

#define ARG(i) ((i) < argc ? args[(i)] : V_UNDEF)

/* ---- Boolean and Number */
static Value prim_this(VM *vm, Value t, int (*is)(Value), const char *what) {
    if (is(t)) return t;
    if (v_iscls(t, OC_PRIM) && is(((ObjPrim *)v_obj(t))->prim)) return ((ObjPrim *)v_obj(t))->prim;
    return throw_error(vm, E_TYPE, "%s.prototype.valueOf requires that 'this' be a %s", what, what);
}
static int is_bool(Value v) { return v == V_TRUE || v == V_FALSE; }

static Value wrap(VM *vm, Value prim, Value newt, Obj *dflt) {
    Obj *proto = ctor_proto_from(vm, newt, dflt);
    if (!proto) return V_EXC;
    ObjPrim *o = (ObjPrim *)obj_new(vm, proto, OC_PRIM, sizeof(ObjPrim));
    o->prim = prim;
    return v_mkptr(o);
}

static Value Boolean_ctor(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t;
    Value b = v_bool(to_boolean(ARG(0)));
    return nt == V_UNDEF ? b : wrap(vm, b, nt, vm->boolean_proto);
}
static Value BooleanProto_valueOf(VM *vm, Value t, Value *a, int c, Value nt) { (void)a; (void)c; (void)nt; return prim_this(vm, t, is_bool, "Boolean"); }
static Value BooleanProto_toString(VM *vm, Value t, Value *a, int c, Value nt) {
    (void)a; (void)c; (void)nt;
    Value b = prim_this(vm, t, is_bool, "Boolean");
    return b == V_EXC ? V_EXC : (b == V_TRUE ? A.true_ : A.false_);
}

static Value Number_ctor(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t;
    double d = 0;
    if (argc && !to_number(vm, args[0], &d)) return V_EXC;
    return nt == V_UNDEF ? v_mknum(d) : wrap(vm, v_mknum(d), nt, vm->number_proto);
}
static Value NumberProto_valueOf(VM *vm, Value t, Value *a, int c, Value nt) { (void)a; (void)c; (void)nt; return prim_this(vm, t, v_isnum, "Number"); }
static Value NumberProto_toString(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    Value n = prim_this(vm, t, v_isnum, "Number");
    if (n == V_EXC) return V_EXC;
    double radix = 10;
    if (ARG(0) != V_UNDEF && !to_number(vm, args[0], &radix)) return V_EXC;
    radix = to_integer(radix);
    if (radix < 2 || radix > 36) return throw_error(vm, E_RANGE, "toString() radix must be between 2 and 36");
    double d = v_num(n);
    if (radix == 10 || d != d || d == 1.0 / 0.0 || d == -1.0 / 0.0) return num_to_str(vm, d);
    char buf[2300];
    num_to_radix(d, (int)radix, buf, sizeof buf);
    return str_cstr(vm, buf);
}
static Value NumberProto_toFixed(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    Value n = prim_this(vm, t, v_isnum, "Number");
    if (n == V_EXC) return V_EXC;
    double f = 0;
    if (!to_number(vm, ARG(0), &f)) return V_EXC;
    f = to_integer(f);
    if (f < 0 || f > 100) return throw_error(vm, E_RANGE, "toFixed() digits argument must be between 0 and 100");
    double d = v_num(n);
    if (d != d || d >= 1e21 || d <= -1e21) return num_to_str(vm, d);
    char buf[512];
    num_to_fixed(d, (int)f, buf, sizeof buf);
    return str_cstr(vm, buf);
}

static Value num_arg(VM *vm, Value *args, int argc, int i, double *d) { return to_number(vm, ARG(i), d) ? V_TRUE : V_EXC; }

static Value Number_isInteger(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)vm; (void)t; (void)nt;
    Value v = ARG(0);
    if (!v_isnum(v)) return V_FALSE;
    double d = v_num(v);
    return v_bool(d == d && d != 1.0 / 0.0 && d != -1.0 / 0.0 && ms_trunc(d) == d);
}
static Value Number_isSafeInteger(VM *vm, Value t, Value *args, int argc, Value nt) {
    if (Number_isInteger(vm, t, args, argc, nt) == V_FALSE) return V_FALSE;
    return v_bool(ms_fabs(v_num(args[0])) <= 9007199254740991.0);
}
static Value Number_isFinite(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)vm; (void)t; (void)nt;
    Value v = ARG(0);
    if (!v_isnum(v)) return V_FALSE;
    double d = v_num(v);
    return v_bool(d == d && d != 1.0 / 0.0 && d != -1.0 / 0.0);
}
static Value Number_isNaN(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)vm; (void)t; (void)nt;
    Value v = ARG(0);
    return v_bool(v_isnum(v) && v_num(v) != v_num(v));
}
static Value g_isNaN(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    double d;
    if (num_arg(vm, args, argc, 0, &d) == V_EXC) return V_EXC;
    return v_bool(d != d);
}
static Value g_isFinite(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    double d;
    if (num_arg(vm, args, argc, 0, &d) == V_EXC) return V_EXC;
    return v_bool(d == d && d != 1.0 / 0.0 && d != -1.0 / 0.0);
}

static int is_space16(uint16_t c) { return c == 9 || c == 10 || c == 11 || c == 12 || c == 13 || c == 32 || c == 0xA0 || c == 0xFEFF || c == 0x2028 || c == 0x2029; }

static Value g_parseFloat(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    Value s = to_string(vm, ARG(0));
    if (s == V_EXC) return V_EXC;
    Str *str = v_str(s);
    uint32_t i = 0;
    while (i < str->len && is_space16(str->c[i])) i++;
    char buf[400];
    int n = 0, neg = 0;
    if (i < str->len && (str->c[i] == '+' || str->c[i] == '-')) neg = str->c[i++] == '-';
    const char *inf = "Infinity";
    int k = 0;
    while (k < 8 && i + (uint32_t)k < str->len && str->c[i + (uint32_t)k] == (uint16_t)inf[k]) k++;
    if (k == 8) return v_mknum(neg ? -1.0 / 0.0 : 1.0 / 0.0);
    int digits = 0, dot = 0, best = 0;
    while (i < str->len && n < 390) {
        uint16_t c = str->c[i];
        if (c >= '0' && c <= '9') {
            buf[n++] = (char)c;
            digits = 1;
            best = n;
        } else if (c == '.' && !dot) {
            dot = 1;
            buf[n++] = '.';
        } else if ((c == 'e' || c == 'E') && digits) {
            int save = n;
            buf[n++] = 'e';
            uint32_t j = i + 1;
            if (j < str->len && (str->c[j] == '+' || str->c[j] == '-')) buf[n++] = (char)str->c[j++];
            int ed = 0;
            while (j < str->len && str->c[j] >= '0' && str->c[j] <= '9' && n < 395) {
                buf[n++] = (char)str->c[j++];
                ed = 1;
            }
            if (ed) best = n;
            else n = save;
            break;
        } else break;
        i++;
    }
    if (!digits) return v_mknum(0.0 / 0.0);
    int ok;
    double d = str_to_double(buf, (size_t)best, &ok);
    return v_mknum(neg ? -d : d);
}

static Value g_parseInt(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    Value s = to_string(vm, ARG(0));
    if (s == V_EXC) return V_EXC;
    vm_root(vm, &s, 1);
    double rd = 0;
    int ok = to_number(vm, ARG(1), &rd);
    vm_unroot(vm, 1);
    if (!ok) return V_EXC;
    int radix = (int)to_int32(rd);
    Str *str = v_str(s);
    uint32_t i = 0;
    while (i < str->len && is_space16(str->c[i])) i++;
    int neg = 0;
    if (i < str->len && (str->c[i] == '+' || str->c[i] == '-')) neg = str->c[i++] == '-';
    int strip = 1;
    if (radix != 0) {
        if (radix < 2 || radix > 36) return v_mknum(0.0 / 0.0);
        if (radix != 16) strip = 0;
    } else radix = 10;
    if (strip && i + 1 < str->len && str->c[i] == '0' && (str->c[i + 1] | 32) == 'x') {
        i += 2;
        radix = 16;
    }
    char buf[400];
    int n = 0;
    double v = 0;
    uint32_t start = i;
    while (i < str->len) {
        uint16_t c = str->c[i];
        int d = (c >= '0' && c <= '9') ? c - '0' : ((c | 32) >= 'a' && (c | 32) <= 'z') ? (c | 32) - 'a' + 10 : 99;
        if (d >= radix) break;
        if (n < 390) buf[n++] = (char)c;
        v = v * radix + d;
        i++;
    }
    if (i == start) return v_mknum(0.0 / 0.0);
    if (radix == 10) {
        int okd;
        v = str_to_double(buf, (size_t)n, &okd);
    }
    return v_mknum(neg ? -v : v);
}

/* ---- Math */
static uint64_t rng = 0x2545F4914F6CDD1DULL;
static Value Math_random(VM *vm, Value t, Value *a, int c, Value nt) {
    (void)vm; (void)t; (void)a; (void)c; (void)nt;
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return v_mknum((double)(rng >> 11) / 9007199254740992.0);
}

static double js_round(double x) {
    if (x != x || x == 1.0 / 0.0 || x == -1.0 / 0.0) return x;
    if (x == 0) return x;
    if (x > 0 && x < 0.5) return 0.0;
    if (x < 0 && x >= -0.5) return -0.0;
    if (ms_fabs(x) >= 4503599627370496.0) return x;
    double f = ms_floor(x);
    return (x - f >= 0.5) ? f + 1 : f;
}

#define MATH1(nm, expr)                                                        \
    static Value Math_##nm(VM *vm, Value t, Value *args, int argc, Value nt) { \
        (void)t;                                                               \
        (void)nt;                                                              \
        double x;                                                              \
        if (!to_number(vm, ARG(0), &x)) return V_EXC;                          \
        return v_mknum(expr);                                                  \
    }
MATH1(abs, ms_fabs(x))
MATH1(floor, ms_floor(x))
MATH1(ceil, ms_ceil(x))
MATH1(trunc, ms_trunc(x))
MATH1(round, js_round(x))
MATH1(sign, x != x ? x : x > 0 ? 1.0 : x < 0 ? -1.0 : x)
MATH1(sqrt, ms_sqrt(x))
MATH1(cbrt, x == 0 || x != x ? x : (x < 0 ? -ms_pow(-x, 1.0 / 3.0) : ms_pow(x, 1.0 / 3.0)))
MATH1(sin, ms_sin(x))
MATH1(cos, ms_cos(x))
MATH1(tan, ms_tan(x))
MATH1(atan, ms_atan(x))
MATH1(asin, ms_asin(x))
MATH1(acos, ms_acos(x))
MATH1(exp, ms_exp(x))
MATH1(log, ms_log(x))
MATH1(log2, ms_log2(x))
MATH1(log10, ms_log10(x))
MATH1(clz32, (double)(to_uint32(x) == 0 ? 32 : __builtin_clz(to_uint32(x))))

static Value Math_atan2(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    double y, x;
    if (!to_number(vm, ARG(0), &y) || !to_number(vm, ARG(1), &x)) return V_EXC;
    return v_mknum(ms_atan2(y, x));
}
static Value Math_pow(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    double x, y;
    if (!to_number(vm, ARG(0), &x) || !to_number(vm, ARG(1), &y)) return V_EXC;
    if (y != y) return v_mknum(0.0 / 0.0);
    if (y == 0) return v_mknum(1);
    if ((x == 1 || x == -1) && (y == 1.0 / 0.0 || y == -1.0 / 0.0)) return v_mknum(0.0 / 0.0);
    return v_mknum(ms_pow(x, y));
}
static Value Math_imul(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    double x, y;
    if (!to_number(vm, ARG(0), &x) || !to_number(vm, ARG(1), &y)) return V_EXC;
    return v_mknum((double)(int32_t)((uint32_t)to_int32(x) * (uint32_t)to_int32(y)));
}
static Value minmax(VM *vm, Value *args, int argc, int is_max) {
    double r = is_max ? -1.0 / 0.0 : 1.0 / 0.0;
    int nan = 0;
    for (int i = 0; i < argc; i++) {
        double x;
        if (!to_number(vm, args[i], &x)) return V_EXC;
        if (x != x) nan = 1;
        else if (is_max ? (x > r || (x == 0 && r == 0 && 1 / r < 0)) : (x < r || (x == 0 && r == 0 && 1 / x < 0))) r = x;
    }
    return v_mknum(nan ? 0.0 / 0.0 : r);
}
static Value Math_max(VM *vm, Value t, Value *args, int argc, Value nt) { (void)t; (void)nt; return minmax(vm, args, argc, 1); }
static Value Math_min(VM *vm, Value t, Value *args, int argc, Value nt) { (void)t; (void)nt; return minmax(vm, args, argc, 0); }
static Value Math_hypot(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    double s = 0;
    for (int i = 0; i < argc; i++) {
        double x;
        if (!to_number(vm, args[i], &x)) return V_EXC;
        s += x * x;
    }
    return v_mknum(ms_sqrt(s));
}

/* ---- console */
static void put_number(Buf *b, double d) {
    if (d == 0 && 1 / d < 0) buf_puts(b, "-0");
    else {
        char tmp[64];
        num_format(d, tmp);
        buf_puts(b, tmp);
    }
}

/* util.format: a string first argument may hold %s %d %i %f %j %o %O %c and
   %%; each specifier takes the next argument. Returns how many arguments
   were used, or -1 if a conversion threw. */
static int format_specifiers(VM *vm, Buf *b, Value *args, int argc) {
    Str *f = v_str(args[0]);
    int used = 1;
    uint32_t lit = 0;
    for (uint32_t i = 0; i + 1 < f->len; i++) {
        if (f->c[i] != '%') continue;
        uint16_t k = f->c[i + 1];
        if (k == '%') {
            buf_put_str_range(b, f, lit, i + 1);
            lit = i + 2;
            i++;
            continue;
        }
        if (used >= argc || !(k == 's' || k == 'd' || k == 'i' || k == 'f' || k == 'j' || k == 'o' || k == 'O' || k == 'c'))
            continue;
        buf_put_str_range(b, f, lit, i);
        lit = i + 2;
        Value a = args[used++];
        i++;
        double d;
        if (k == 's') {
            if (v_isstr(a)) buf_put_str(b, v_str(a));
            else if (v_isnum(a)) put_number(b, v_num(a));
            else inspect_depth(vm, b, a, 0, 0);
        } else if (k == 'd' || k == 'i' || k == 'f') {
            if (v_isobj(a)) d = 0.0 / 0.0;
            else if (k == 'd') {
                if (!to_number(vm, a, &d)) return -1;
            } else {
                Value fn = prop_get(vm, v_mkptr(vm->global), str_ascii_atom(vm, k == 'i' ? "parseInt" : "parseFloat"));
                Value r = fn == V_EXC ? V_EXC : vm_call(vm, fn, V_UNDEF, &a, 1);
                if (r == V_EXC) return -1;
                d = v_num(r);
            }
            put_number(b, d);
        } else if (k == 'j') {
            Value r = json_stringify(vm, a, V_UNDEF, V_UNDEF);
            if (r == V_EXC) return -1;
            if (v_isstr(r)) buf_put_str(b, v_str(r));
            else buf_puts(b, "undefined");
        } else if (k == 'o' || k == 'O') inspect(vm, b, a, 0, 0);
    }
    buf_put_str_range(b, f, lit, f->len);
    return used;
}

static Value console_print(VM *vm, Value *args, int argc, int fd) {
    Buf b = {0};
    int i = 0;
    if (argc > 1 && v_isstr(args[0])) {
        i = format_specifiers(vm, &b, args, argc);
        if (i < 0) {
            free(b.p);
            return V_EXC;
        }
    }
    for (; i < argc; i++) {
        if (i) buf_putc(&b, ' ');
        inspect(vm, &b, args[i], 0, 1);
    }
    buf_putc(&b, '\n');
    ms_write(fd, b.p, b.n);
    free(b.p);
    return V_UNDEF;
}
static Value console_log(VM *vm, Value t, Value *args, int argc, Value nt) { (void)t; (void)nt; return console_print(vm, args, argc, 1); }
static Value console_error(VM *vm, Value t, Value *args, int argc, Value nt) { (void)t; (void)nt; return console_print(vm, args, argc, 2); }

static Value Date_now(VM *vm, Value t, Value *a, int c, Value nt) {
    (void)vm; (void)t; (void)a; (void)c; (void)nt;
    return v_mknum(ms_floor(ms_now()));
}

void init_number_math(VM *vm) {
    Obj *g = vm->global;
    make_ctor(vm, "Boolean", Boolean_ctor, 1, vm->boolean_proto);
    def_native(vm, vm->boolean_proto, "valueOf", BooleanProto_valueOf, 0);
    def_native(vm, vm->boolean_proto, "toString", BooleanProto_toString, 0);
    Value nc = make_ctor(vm, "Number", Number_ctor, 1, vm->number_proto);
    Obj *N = v_obj(nc);
    def_native(vm, vm->number_proto, "valueOf", NumberProto_valueOf, 0);
    def_native(vm, vm->number_proto, "toString", NumberProto_toString, 1);
    def_native(vm, vm->number_proto, "toFixed", NumberProto_toFixed, 1);
    def_native(vm, N, "isInteger", Number_isInteger, 1);
    def_native(vm, N, "isSafeInteger", Number_isSafeInteger, 1);
    def_native(vm, N, "isFinite", Number_isFinite, 1);
    def_native(vm, N, "isNaN", Number_isNaN, 1);
    Value pf = def_native(vm, g, "parseFloat", g_parseFloat, 1);
    Value pi = def_native(vm, g, "parseInt", g_parseInt, 2);
    obj_define(vm, N, str_ascii_atom(vm, "parseFloat"), pf, A_W | A_C);
    obj_define(vm, N, str_ascii_atom(vm, "parseInt"), pi, A_W | A_C);
    def_native(vm, g, "isNaN", g_isNaN, 1);
    def_native(vm, g, "isFinite", g_isFinite, 1);
    def_value(vm, N, "EPSILON", v_mknum(2.220446049250313e-16), 0);
    def_value(vm, N, "MAX_SAFE_INTEGER", v_mknum(9007199254740991.0), 0);
    def_value(vm, N, "MIN_SAFE_INTEGER", v_mknum(-9007199254740991.0), 0);
    def_value(vm, N, "MAX_VALUE", v_mknum(1.7976931348623157e308), 0);
    def_value(vm, N, "MIN_VALUE", v_mknum(5e-324), 0);
    def_value(vm, N, "POSITIVE_INFINITY", v_mknum(1.0 / 0.0), 0);
    def_value(vm, N, "NEGATIVE_INFINITY", v_mknum(-1.0 / 0.0), 0);
    def_value(vm, N, "NaN", v_mknum(0.0 / 0.0), 0);

    Obj *M = obj_plain(vm);
    def_value(vm, g, "Math", v_mkptr(M), A_W | A_C);
#define M1(n, a) def_native(vm, M, #n, Math_##n, a)
    M1(abs, 1); M1(floor, 1); M1(ceil, 1); M1(trunc, 1); M1(round, 1); M1(sign, 1); M1(sqrt, 1);
    M1(cbrt, 1); M1(sin, 1); M1(cos, 1); M1(tan, 1); M1(atan, 1); M1(asin, 1); M1(acos, 1);
    M1(exp, 1); M1(log, 1); M1(log2, 1); M1(log10, 1); M1(clz32, 1); M1(atan2, 2); M1(pow, 2);
    M1(imul, 2); M1(max, 2); M1(min, 2); M1(hypot, 2); M1(random, 0);
#undef M1
    def_value(vm, M, "PI", v_mknum(3.141592653589793), 0);
    def_value(vm, M, "E", v_mknum(2.718281828459045), 0);
    def_value(vm, M, "LN2", v_mknum(0.6931471805599453), 0);
    def_value(vm, M, "LN10", v_mknum(2.302585092994046), 0);
    def_value(vm, M, "LOG2E", v_mknum(1.4426950408889634), 0);
    def_value(vm, M, "LOG10E", v_mknum(0.4342944819032518), 0);
    def_value(vm, M, "SQRT2", v_mknum(1.4142135623730951), 0);
    def_value(vm, M, "SQRT1_2", v_mknum(0.7071067811865476), 0);

    Obj *con = obj_plain(vm);
    def_value(vm, g, "console", v_mkptr(con), A_W | A_C);
    def_native(vm, con, "log", console_log, 0);
    def_native(vm, con, "info", console_log, 0);
    def_native(vm, con, "error", console_error, 0);
    def_native(vm, con, "warn", console_error, 0);
    Obj *date = obj_plain(vm);
    def_value(vm, g, "Date", v_mkptr(date), A_W | A_C);
    def_native(vm, date, "now", Date_now, 0);
    Obj *perf = obj_plain(vm);
    def_value(vm, g, "performance", v_mkptr(perf), A_W | A_C);
    def_native(vm, perf, "now", Date_now, 0);

}
