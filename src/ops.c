/* Abstract operations from the specification: coercions, equality,
   relational comparison, calls, construction and the iterator protocol. */
#include "ms.h"

Value g_callee;

Value make_error(VM *vm, int kind, Value msg) {
    Obj *e = obj_new(vm, vm->error_protos[kind], OC_ERROR, sizeof(Obj));
    if (msg != V_UNDEF) obj_define(vm, e, A.message, msg, A_W | A_C);
    return v_mkptr(e);
}

Value throw_error(VM *vm, int kind, const char *fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    ms_vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    vm->exc = make_error(vm, kind, str_cstr(vm, buf));
    return V_EXC;
}

int to_boolean(Value v) {
    if (v == V_TRUE) return 1;
    if (v == V_FALSE || v == V_UNDEF || v == V_NULL) return 0;
    if (v_isnum(v)) {
        double d = v_num(v);
        return d == d && d != 0;
    }
    if (v_isstr(v)) return v_str(v)->len != 0;
    return 1;
}

int is_callable(Value v) {
    if (!v_isobj(v)) return 0;
    int c = v_obj(v)->h.cls;
    return c == OC_FUNC || c == OC_NATIVE || c == OC_BOUND;
}

int is_constructor(Value v) {
    if (!v_isobj(v)) return 0;
    Obj *o = v_obj(v);
    if (o->h.cls == OC_FUNC) return !(((ObjFunc *)o)->fp->flags & (PF_ARROW | PF_METHOD | PF_GEN | PF_ASYNC));
    if (o->h.cls == OC_NATIVE) return ((ObjNative *)o)->ctor;
    if (o->h.cls == OC_BOUND) return is_constructor(((ObjBound *)o)->target);
    return 0;
}

Value to_primitive(VM *vm, Value v, int hint) {
    if (!v_isobj(v)) return v;
    Value keys[2] = {A.valueOf, A.toString};
    if (hint == 2) {
        keys[0] = A.toString;
        keys[1] = A.valueOf;
    }
    vm_root(vm, &v, 1);
    if (vm->sym_to_primitive != V_UNDEF) { /* an object's own conversion wins over valueOf/toString */
        Value ex = prop_get(vm, v, vm->sym_to_primitive);
        if (ex == V_EXC) {
            vm_unroot(vm, 1);
            return V_EXC;
        }
        if (!v_isnullish(ex)) {
            vm_unroot(vm, 1);
            if (!is_callable(ex)) return throw_error(vm, E_TYPE, "Symbol.toPrimitive is not a function");
            vm_root(vm, &v, 1);
            vm_root(vm, &ex, 1);
            Value h = str_cstr(vm, hint == 1 ? "number" : hint == 2 ? "string" : "default");
            Value r = vm_call(vm, ex, v, &h, 1);
            vm_unroot(vm, 2);
            if (r != V_EXC && v_isobj(r)) return throw_error(vm, E_TYPE, "Cannot convert object to primitive value");
            return r;
        }
    }
    for (int i = 0; i < 2; i++) {
        Value m = prop_get(vm, v, keys[i]);
        if (m == V_EXC) {
            vm_unroot(vm, 1);
            return V_EXC;
        }
        if (is_callable(m)) {
            Value r = vm_call(vm, m, v, NULL, 0);
            if (r == V_EXC || !v_isobj(r)) {
                vm_unroot(vm, 1);
                return r;
            }
        }
    }
    vm_unroot(vm, 1);
    return throw_error(vm, E_TYPE, "Cannot convert object to primitive value");
}

static int is_ws(uint16_t c) {
    return c == 9 || c == 10 || c == 11 || c == 12 || c == 13 || c == 32 || c == 0xA0 || c == 0x1680 ||
           (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F ||
           c == 0x3000 || c == 0xFEFF;
}

double str_to_number(Str *s) {
    uint32_t a = 0, b = s->len;
    while (a < b && is_ws(s->c[a])) a++;
    while (b > a && is_ws(s->c[b - 1])) b--;
    if (a == b) return 0;
    uint32_t n = b - a;
    char buf[1100];
    if (n >= sizeof buf) return 0.0 / 0.0;
    for (uint32_t i = 0; i < n; i++) {
        if (s->c[a + i] > 127) return 0.0 / 0.0;
        buf[i] = (char)s->c[a + i];
    }
    buf[n] = 0;
    if (n > 2 && buf[0] == '0' && (buf[1] | 32) != 'e' && ((buf[1] | 32) == 'x' || (buf[1] | 32) == 'o' || (buf[1] | 32) == 'b')) {
        int base = (buf[1] | 32) == 'x' ? 16 : (buf[1] | 32) == 'o' ? 8 : 2;
        double v = 0;
        for (uint32_t i = 2; i < n; i++) {
            int c = buf[i], d;
            if (c >= '0' && c <= '9') d = c - '0';
            else if ((c | 32) >= 'a' && (c | 32) <= 'z') d = (c | 32) - 'a' + 10;
            else return 0.0 / 0.0;
            if (d >= base) return 0.0 / 0.0;
            v = v * base + d;
        }
        return v;
    }
    const char *p = buf;
    int neg = 0;
    if (*p == '+' || *p == '-') {
        neg = *p == '-';
        p++;
    }
    if (!strcmp(p, "Infinity")) return neg ? -1.0 / 0.0 : 1.0 / 0.0;
    int ok;
    double d = str_to_double(p, strlen(p), &ok);
    if (!ok) return 0.0 / 0.0;
    return neg ? -d : d;
}

int to_number(VM *vm, Value v, double *out) {
    for (;;) {
        if (v_isnum(v)) {
            *out = v_num(v);
            return 1;
        }
        if (v == V_UNDEF) {
            *out = 0.0 / 0.0;
            return 1;
        }
        if (v == V_NULL || v == V_FALSE) {
            *out = 0;
            return 1;
        }
        if (v == V_TRUE) {
            *out = 1;
            return 1;
        }
        if (v_isstr(v)) {
            *out = str_to_number(v_str(v));
            return 1;
        }
        if (v_issym(v)) {
            throw_error(vm, E_TYPE, "Cannot convert a Symbol value to a number");
            return 0;
        }
        v = to_primitive(vm, v, 1);
        if (v == V_EXC) return 0;
    }
}

Value to_string(VM *vm, Value v) {
    for (;;) {
        if (v_isstr(v)) return v;
        if (v_isnum(v)) return num_to_str(vm, v_num(v));
        if (v == V_UNDEF) return A.undefined;
        if (v == V_NULL) return A.null_;
        if (v == V_TRUE) return A.true_;
        if (v == V_FALSE) return A.false_;
        if (v_issym(v)) return throw_error(vm, E_TYPE, "Cannot convert a Symbol value to a string");
        v = to_primitive(vm, v, 2);
        if (v == V_EXC) return V_EXC;
    }
}

Value to_object(VM *vm, Value v) {
    if (v_isobj(v)) return v;
    if (v_isnullish(v)) return throw_error(vm, E_TYPE, "Cannot convert undefined or null to object");
    Obj *proto = v_isstr(v) ? vm->string_proto : v_isnum(v) ? vm->number_proto : v_issym(v) ? vm->symbol_proto : vm->boolean_proto;
    ObjPrim *p = (ObjPrim *)obj_new(vm, proto, OC_PRIM, sizeof(ObjPrim));
    p->prim = v;
    return v_mkptr(p);
}

double to_integer(double d) {
    if (d != d) return 0;
    if (d == 1.0 / 0.0 || d == -1.0 / 0.0) return d;
    return ms_trunc(d);
}

uint32_t to_uint32(double d) {
    if (d != d || d == 1.0 / 0.0 || d == -1.0 / 0.0) return 0;
    d = ms_trunc(d);
    d = ms_fmod(d, 4294967296.0);
    if (d < 0) d += 4294967296.0;
    return (uint32_t)d;
}

int32_t to_int32(double d) {
    if (d >= -2147483648.0 && d <= 2147483647.0) return (int32_t)d;
    return (int32_t)to_uint32(d);
}

int strict_equals(Value a, Value b) {
    if (v_isnum(a) && v_isnum(b)) return v_num(a) == v_num(b);
    if (v_isstr(a) && v_isstr(b)) return str_eq(v_str(a), v_str(b));
    return a == b;
}

int same_value_zero(Value a, Value b) {
    if (v_isnum(a) && v_isnum(b)) {
        double x = v_num(a), y = v_num(b);
        return x == y || (x != x && y != y);
    }
    return strict_equals(a, b);
}

int same_value(Value a, Value b) {
    if (v_isnum(a) && v_isnum(b)) {
        double x = v_num(a), y = v_num(b);
        if (x != x && y != y) return 1;
        if (x == 0 && y == 0) return (1 / x) == (1 / y);
        return x == y;
    }
    return strict_equals(a, b);
}

int loose_equals(VM *vm, Value a, Value b) {
    for (;;) {
        if (v_isnum(a) && v_isnum(b)) return v_num(a) == v_num(b);
        if (v_isstr(a) && v_isstr(b)) return str_eq(v_str(a), v_str(b));
        if (v_isnullish(a) && v_isnullish(b)) return 1;
        if (v_isnullish(a) || v_isnullish(b)) return 0;
        int ta = v_isobj(a), tb = v_isobj(b);
        if (ta && tb) return a == b;
        if (a == V_TRUE || a == V_FALSE) {
            a = v_mknum(a == V_TRUE);
            continue;
        }
        if (b == V_TRUE || b == V_FALSE) {
            b = v_mknum(b == V_TRUE);
            continue;
        }
        if (v_isnum(a) && v_isstr(b)) {
            b = v_mknum(str_to_number(v_str(b)));
            continue;
        }
        if (v_isstr(a) && v_isnum(b)) {
            a = v_mknum(str_to_number(v_str(a)));
            continue;
        }
        if (v_issym(a) || v_issym(b)) {
            if (ta || tb) {
                Value o = ta ? a : b;
                Value p = to_primitive(vm, o, 0);
                if (p == V_EXC) return -1;
                if (ta) a = p;
                else b = p;
                continue;
            }
            return a == b;
        }
        if (ta) {
            vm_root(vm, &b, 1);
            a = to_primitive(vm, a, 0);
            vm_unroot(vm, 1);
            if (a == V_EXC) return -1;
            continue;
        }
        if (tb) {
            vm_root(vm, &a, 1);
            b = to_primitive(vm, b, 0);
            vm_unroot(vm, 1);
            if (b == V_EXC) return -1;
            continue;
        }
        return 0;
    }
}

Value op_add(VM *vm, Value a, Value b) {
    if (v_isnum(a) && v_isnum(b)) return v_mknum(v_num(a) + v_num(b));
    if (v_isstr(a) && v_isstr(b)) return str_concat(vm, a, b);
    vm_root(vm, &a, 1);
    vm_root(vm, &b, 1);
    Value r = V_EXC;
    a = to_primitive(vm, a, 0);
    if (a == V_EXC) goto out;
    b = to_primitive(vm, b, 0);
    if (b == V_EXC) goto out;
    if (v_isstr(a) || v_isstr(b)) {
        a = to_string(vm, a);
        if (a == V_EXC) goto out;
        b = to_string(vm, b);
        if (b == V_EXC) goto out;
        r = str_concat(vm, a, b);
    } else {
        double x, y;
        if (!to_number(vm, a, &x) || !to_number(vm, b, &y)) goto out;
        r = v_mknum(x + y);
    }
out:
    vm_unroot(vm, 2);
    return r;
}

Value op_typeof(VM *vm, Value v) {
    (void)vm;
    if (v_isnum(v)) return A.number;
    if (v_isstr(v)) return A.string;
    if (v == V_UNDEF) return A.undefined;
    if (v == V_TRUE || v == V_FALSE) return A.boolean;
    if (v == V_NULL) return A.object;
    if (v_issym(v)) return A.symbol;
    return is_callable(v) ? A.function : A.object;
}

int op_instanceof(VM *vm, Value v, Value ctor) {
    if (!v_isobj(ctor)) {
        throw_error(vm, E_TYPE, "Right-hand side of 'instanceof' is not an object");
        return -1;
    }
    if (!is_callable(ctor)) {
        throw_error(vm, E_TYPE, "Right-hand side of 'instanceof' is not callable");
        return -1;
    }
    while (v_iscls(ctor, OC_BOUND)) ctor = ((ObjBound *)v_obj(ctor))->target;
    if (!v_isobj(v)) return 0;
    Value pv = prop_get(vm, ctor, A.prototype);
    if (pv == V_EXC) return -1;
    if (!v_isobj(pv)) {
        throw_error(vm, E_TYPE, "Function has non-object prototype in instanceof check");
        return -1;
    }
    for (Obj *o = v_obj(v)->proto; o; o = o->proto)
        if (o == v_obj(pv)) return 1;
    return 0;
}

/* *res: 1 true, 0 false, 2 undefined (NaN involved). Computes a < b. */
int op_compare(VM *vm, Value a, Value b, int left_first, int *res) {
    if (v_isnum(a) && v_isnum(b)) {
        double x = v_num(a), y = v_num(b);
        *res = (x != x || y != y) ? 2 : x < y;
        return 1;
    }
    vm_root(vm, &a, 1);
    vm_root(vm, &b, 1);
    int ok = 0;
    if (left_first) {
        if ((a = to_primitive(vm, a, 1)) == V_EXC) goto out;
        if ((b = to_primitive(vm, b, 1)) == V_EXC) goto out;
    } else {
        if ((b = to_primitive(vm, b, 1)) == V_EXC) goto out;
        if ((a = to_primitive(vm, a, 1)) == V_EXC) goto out;
    }
    if (v_isstr(a) && v_isstr(b)) {
        *res = str_cmp(v_str(a), v_str(b)) < 0;
        ok = 1;
        goto out;
    }
    double x, y;
    if (!to_number(vm, a, &x) || !to_number(vm, b, &y)) goto out;
    *res = (x != x || y != y) ? 2 : x < y;
    ok = 1;
out:
    vm_unroot(vm, 2);
    return ok;
}

Obj *ctor_proto_from(VM *vm, Value newt, Obj *dflt) {
    if (!v_isobj(newt)) return dflt;
    Value p = prop_get(vm, newt, A.prototype);
    if (p == V_EXC) return NULL;
    return v_isobj(p) ? v_obj(p) : dflt;
}

static Value call_native(VM *vm, ObjNative *n, Value thisv, Value *args, int argc, Value newt) {
    if (vm->depth >= MAX_DEPTH) return throw_error(vm, E_RANGE, "Maximum call stack size exceeded");
    vm->depth++;
    Value saved = g_callee;
    g_callee = v_mkptr(n);
    Value r = n->fn(vm, thisv, args, argc, newt);
    g_callee = saved;
    vm->depth--;
    return r;
}

static Value bound_args(VM *vm, ObjBound *b, Value *args, int argc, Value **out) {
    (void)vm;
    int n = b->nargs + argc;
    Value *all = (Value *)malloc(sizeof(Value) * (size_t)(n ? n : 1));
    for (int i = 0; i < b->nargs; i++) all[i] = b->args[i];
    for (int i = 0; i < argc; i++) all[b->nargs + i] = args[i];
    *out = all;
    return v_mknum(n);
}

Value gen_create(VM *vm, ObjFunc *fn, Value thisv, Value *args, int argc);
Value async_start(VM *vm, ObjFunc *fn, Value thisv, Value *args, int argc);

Value vm_call(VM *vm, Value fn, Value thisv, Value *args, int argc) {
    if (!v_isobj(fn)) return throw_error(vm, E_TYPE, "value is not a function");
    Obj *o = v_obj(fn);
    switch (o->h.cls) {
    case OC_FUNC: {
        ObjFunc *f = (ObjFunc *)o;
        int fl = f->fp->flags;
        if (fl & PF_CLASS) {
            char *nm = str_to_utf8(v_str(fn_name(vm, o)), NULL);
            Value r = throw_error(vm, E_TYPE, "Class constructor %s cannot be invoked without 'new'", nm);
            free(nm);
            return r;
        }
        if ((fl & PF_GEN) && !(fl & PF_ASYNC)) return gen_create(vm, f, thisv, args, argc);
        if (fl & PF_ASYNC) return async_start(vm, f, thisv, args, argc);
        return call_closure(vm, f, thisv, args, argc, V_UNDEF);
    }
    case OC_NATIVE: return call_native(vm, (ObjNative *)o, thisv, args, argc, V_UNDEF);
    case OC_BOUND: {
        ObjBound *b = (ObjBound *)o;
        Value *all;
        int n = (int)v_num(bound_args(vm, b, args, argc, &all));
        vm_root(vm, all, (size_t)n);
        Value r = vm_call(vm, b->target, b->thisv, all, n);
        vm_unroot(vm, 1);
        free(all);
        return r;
    }
    default: return throw_error(vm, E_TYPE, "value is not a function");
    }
}

Value vm_construct(VM *vm, Value fn, Value *args, int argc, Value newt) {
    if (!is_constructor(fn)) return throw_error(vm, E_TYPE, "value is not a constructor");
    Obj *o = v_obj(fn);
    if (o->h.cls == OC_FUNC) {
        ObjFunc *f = (ObjFunc *)o;
        Value thisv = V_HOLE;
        if (!(f->fp->flags & PF_DERIVED)) {
            Obj *proto = ctor_proto_from(vm, newt, vm->object_proto);
            if (!proto) return V_EXC;
            thisv = v_mkptr(obj_new(vm, proto, OC_PLAIN, sizeof(Obj)));
        }
        return call_closure(vm, f, thisv, args, argc, newt);
    }
    if (o->h.cls == OC_NATIVE) return call_native(vm, (ObjNative *)o, V_UNDEF, args, argc, newt);
    ObjBound *b = (ObjBound *)o;
    Value *all;
    int n = (int)v_num(bound_args(vm, b, args, argc, &all));
    vm_root(vm, all, (size_t)n);
    Value r = vm_construct(vm, b->target, all, n, newt == fn ? b->target : newt);
    vm_unroot(vm, 1);
    free(all);
    return r;
}

Value vm_invoke(VM *vm, Value obj, Value key, Value *args, int argc) {
    Value f = prop_get(vm, obj, key);
    if (f == V_EXC) return V_EXC;
    if (!is_callable(f)) {
        char *k = v_isstr(key) ? str_to_utf8(v_str(key), NULL) : NULL;
        Value r = throw_error(vm, E_TYPE, "%s is not a function", k ? k : "method");
        free(k);
        return r;
    }
    vm_root(vm, &f, 1);
    Value r = vm_call(vm, f, obj, args, argc);
    vm_unroot(vm, 1);
    return r;
}

Value iter_result(VM *vm, Value v, int done) {
    vm_root(vm, &v, 1);
    Obj *o = obj_plain(vm);
    obj_define(vm, o, A.value, v, A_DEFAULT);
    obj_define(vm, o, A.done, v_bool(done), A_DEFAULT);
    vm_unroot(vm, 1);
    return v_mkptr(o);
}

Value get_iterator(VM *vm, Value v) {
    Value m = prop_get(vm, v, vm->sym_iterator);
    if (m == V_EXC) return V_EXC;
    if (!is_callable(m)) {
        if (v_isobj(v) || v_isnullish(v)) {
            Value t = op_typeof(vm, v);
            char *s = str_to_utf8(v_str(v == V_NULL ? A.null_ : t), NULL);
            Value r = throw_error(vm, E_TYPE, "%s is not iterable", s);
            free(s);
            return r;
        }
        Value sv = to_string(vm, v);
        char *s = sv == V_EXC ? NULL : str_to_utf8(v_str(sv), NULL);
        Value r = throw_error(vm, E_TYPE, "%s is not iterable", s ? s : "value");
        free(s);
        return r;
    }
    Value it = vm_call(vm, m, v, NULL, 0);
    if (it != V_EXC && !v_isobj(it)) return throw_error(vm, E_TYPE, "Result of the Symbol.iterator method is not an object");
    return it;
}

Value iter_native_next(VM *vm, ObjIter *it, int *done);

int iter_step(VM *vm, Value iter, Value *out) {
    if (v_iscls(iter, OC_ITER)) {
        int done;
        Value v = iter_native_next(vm, (ObjIter *)v_obj(iter), &done);
        if (v == V_EXC) return -1;
        *out = v;
        return !done;
    }
    Value res = vm_invoke(vm, iter, A.next, NULL, 0);
    if (res == V_EXC) return -1;
    if (!v_isobj(res)) {
        throw_error(vm, E_TYPE, "Iterator result is not an object");
        return -1;
    }
    vm_root(vm, &res, 1);
    Value d = prop_get(vm, res, A.done);
    if (d == V_EXC) {
        vm_unroot(vm, 1);
        return -1;
    }
    if (to_boolean(d)) {
        vm_unroot(vm, 1);
        *out = V_UNDEF;
        return 0;
    }
    Value v = prop_get(vm, res, A.value);
    vm_unroot(vm, 1);
    if (v == V_EXC) return -1;
    *out = v;
    return 1;
}

void iter_close(VM *vm, Value iter) {
    if (!v_isobj(iter) || v_iscls(iter, OC_ITER)) return;
    Value saved = vm->exc;
    vm_root(vm, &saved, 1);
    Value m = prop_get(vm, iter, A.return_);
    if (m != V_EXC && is_callable(m)) vm_call(vm, m, iter, NULL, 0);
    vm->exc = saved;
    vm_unroot(vm, 1);
}

Value array_from_iterable(VM *vm, Value v) {
    if (v_iscls(v, OC_ARRAY)) {
        Value m = prop_get(vm, v, vm->sym_iterator);
        if (m == V_EXC) return V_EXC;
        if (v_iscls(m, OC_NATIVE) && ((ObjNative *)v_obj(m))->data[0] == V_TRUE) {
            ObjArray *src = (ObjArray *)v_obj(v);
            ObjArray *out = arr_new(vm, src->len);
            src = (ObjArray *)v_obj(v);
            for (uint32_t i = 0; i < src->len; i++) out->el[i] = src->el[i] == V_HOLE ? V_UNDEF : src->el[i];
            out->len = src->len;
            return v_mkptr(out);
        }
    }
    Value it = get_iterator(vm, v);
    if (it == V_EXC) return V_EXC;
    Value out = v_mkptr(arr_new(vm, 0));
    vm_root(vm, &it, 1);
    vm_root(vm, &out, 1);
    for (;;) {
        Value x;
        int s = iter_step(vm, it, &x);
        if (s < 0) {
            out = V_EXC;
            break;
        }
        if (!s) break;
        arr_push(vm, (ObjArray *)v_obj(out), x);
    }
    vm_unroot(vm, 2);
    return out;
}
