/* Array, its iterators, and the native iterator objects shared with String,
   Map and Set. Methods work on real arrays; holes are kept where the
   specification keeps them. */
#include "ms.h"

#define ARG(i) ((i) < argc ? args[(i)] : V_UNDEF)
extern Value g_callee;

static ObjArray *this_array(VM *vm, Value t, const char *m) {
    if (!v_iscls(t, OC_ARRAY) && !v_iscls(t, OC_ARGS)) {
        throw_error(vm, E_TYPE, "Array.prototype.%s called on a value that is not an array", m);
        return NULL;
    }
    return (ObjArray *)v_obj(t);
}

static int rel_index(VM *vm, Value v, double len, double dflt, double *out) {
    double d;
    if (v == V_UNDEF) {
        *out = dflt;
        return 1;
    }
    if (!to_number(vm, v, &d)) return 0;
    d = to_integer(d);
    if (d < 0) d = d + len < 0 ? 0 : d + len;
    else if (d > len) d = len;
    *out = d;
    return 1;
}

static Value Array_ctor(VM *vm, Value t, Value *args, int argc, Value newt) {
    (void)t;
    Obj *proto = newt == V_UNDEF ? vm->array_proto : ctor_proto_from(vm, newt, vm->array_proto);
    if (!proto) return V_EXC;
    ObjArray *a = arr_new(vm, 0);
    if (proto != vm->array_proto) obj_set_proto(vm, &a->o, proto);
    if (argc == 1 && v_isnum(args[0])) {
        double d = v_num(args[0]);
        if (d < 0 || d != (double)(uint32_t)d || d > (1 << 24)) return throw_error(vm, E_RANGE, "Invalid array length");
        arr_setlen(vm, a, (uint32_t)d);
    } else
        for (int i = 0; i < argc; i++) arr_push(vm, a, args[i]);
    return v_mkptr(a);
}

static Value Array_isArray(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)vm; (void)t; (void)nt;
    return v_bool(v_iscls(ARG(0), OC_ARRAY));
}

static Value Array_of(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    ObjArray *a = arr_new(vm, 0);
    for (int i = 0; i < argc; i++) arr_push(vm, a, args[i]);
    return v_mkptr(a);
}

static Value Array_from(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    Value src = ARG(0), fn = ARG(1);
    if (v_isnullish(src)) return throw_error(vm, E_TYPE, "undefined is not iterable");
    Value out;
    Value m = prop_get(vm, src, vm->sym_iterator);
    if (m == V_EXC) return V_EXC;
    if (m != V_UNDEF) out = array_from_iterable(vm, src);
    else {
        Value lv = prop_get(vm, src, A.length);
        double len;
        if (lv == V_EXC || !to_number(vm, lv, &len)) return V_EXC;
        len = to_integer(len);
        if (len > (1 << 24)) return throw_error(vm, E_RANGE, "Invalid array length");
        out = v_mkptr(arr_new(vm, 0));
        vm_root(vm, &out, 1);
        for (uint32_t i = 0; i < (uint32_t)(len > 0 ? len : 0); i++) {
            Value v = prop_get(vm, src, index_key(vm, i));
            if (v == V_EXC) {
                vm_unroot(vm, 1);
                return V_EXC;
            }
            arr_push(vm, (ObjArray *)v_obj(out), v);
        }
        vm_unroot(vm, 1);
    }
    if (out == V_EXC || fn == V_UNDEF) return out;
    if (!is_callable(fn)) return throw_error(vm, E_TYPE, "Array.from: mapper is not a function");
    vm_root(vm, &out, 1);
    ObjArray *a = (ObjArray *)v_obj(out);
    for (uint32_t i = 0; i < a->len; i++) {
        Value cargs[2] = {a->el[i], v_mknum(i)};
        Value r = vm_call(vm, fn, ARG(2), cargs, 2);
        if (r == V_EXC) {
            vm_unroot(vm, 1);
            return V_EXC;
        }
        a->el[i] = r;
    }
    vm_unroot(vm, 1);
    return out;
}

static Value AP_push(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    ObjArray *a = this_array(vm, t, "push");
    if (!a) return V_EXC;
    for (int i = 0; i < argc; i++) arr_push(vm, a, args[i]);
    return v_mknum(a->len);
}

static Value AP_pop(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)args; (void)argc; (void)nt;
    ObjArray *a = this_array(vm, t, "pop");
    if (!a) return V_EXC;
    if (!a->len) return V_UNDEF;
    Value v = a->el[--a->len];
    return v == V_HOLE ? V_UNDEF : v;
}

static Value AP_shift(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)args; (void)argc; (void)nt;
    ObjArray *a = this_array(vm, t, "shift");
    if (!a) return V_EXC;
    if (!a->len) return V_UNDEF;
    Value v = a->el[0];
    memmove(a->el, a->el + 1, sizeof(Value) * (a->len - 1));
    a->len--;
    return v == V_HOLE ? V_UNDEF : v;
}

static Value AP_unshift(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    ObjArray *a = this_array(vm, t, "unshift");
    if (!a) return V_EXC;
    uint32_t old = a->len;
    arr_setlen(vm, a, old + (uint32_t)argc);
    if (old) memmove(a->el + argc, a->el, sizeof(Value) * old);
    for (int i = 0; i < argc; i++) a->el[i] = args[i];
    return v_mknum(a->len);
}

static Value AP_slice(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    ObjArray *a = this_array(vm, t, "slice");
    if (!a) return V_EXC;
    double s, e;
    if (!rel_index(vm, ARG(0), a->len, 0, &s) || !rel_index(vm, ARG(1), a->len, a->len, &e)) return V_EXC;
    a = (ObjArray *)v_obj(t);
    ObjArray *r = arr_new(vm, 0);
    for (uint32_t i = (uint32_t)s; i < (uint32_t)e && i < a->len; i++) arr_push(vm, r, a->el[i]);
    return v_mkptr(r);
}

static Value AP_splice(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    ObjArray *a = this_array(vm, t, "splice");
    if (!a) return V_EXC;
    double s, dc;
    if (!rel_index(vm, ARG(0), a->len, 0, &s)) return V_EXC;
    if (argc == 0) dc = 0;
    else if (argc == 1) dc = a->len - s;
    else {
        if (!to_number(vm, args[1], &dc)) return V_EXC;
        dc = to_integer(dc);
        if (dc < 0) dc = 0;
        if (dc > a->len - s) dc = a->len - s;
    }
    uint32_t start = (uint32_t)s, del = (uint32_t)dc;
    int ins = argc > 2 ? argc - 2 : 0;
    ObjArray *removed = arr_new(vm, del);
    a = (ObjArray *)v_obj(t);
    for (uint32_t i = 0; i < del; i++) removed->el[i] = a->el[start + i];
    removed->len = del;
    uint32_t old = a->len, nl = old - del + (uint32_t)ins;
    if (nl > old) arr_setlen(vm, a, nl);
    if (old - start - del) memmove(a->el + start + ins, a->el + start + del, sizeof(Value) * (old - start - del));
    for (int i = 0; i < ins; i++) a->el[start + (uint32_t)i] = args[2 + i];
    a->len = nl;
    return v_mkptr(removed);
}

static Value AP_concat(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    ObjArray *r = arr_new(vm, 0);
    for (int i = -1; i < argc; i++) {
        Value v = i < 0 ? t : args[i];
        if (v_iscls(v, OC_ARRAY)) {
            ObjArray *s = (ObjArray *)v_obj(v);
            for (uint32_t j = 0; j < s->len; j++) arr_push(vm, r, s->el[j]);
        } else arr_push(vm, r, v);
    }
    return v_mkptr(r);
}

static ObjArray *join_stack[1000]; /* arrays being joined, to print cycles as "" */
static int join_depth;

static Value join_impl(VM *vm, Value t, Value sepv) {
    ObjArray *a = this_array(vm, t, "join");
    if (!a) return V_EXC;
    for (int i = 0; i < join_depth; i++)
        if (join_stack[i] == a) return A.empty;
    if (join_depth == 1000) return throw_error(vm, E_RANGE, "Maximum call stack size exceeded");
    Value sep = sepv == V_UNDEF ? str_cstr(vm, ",") : to_string(vm, sepv);
    if (sep == V_EXC) return V_EXC;
    vm_root(vm, &sep, 1);
    join_stack[join_depth++] = a;
    uint16_t *buf = NULL;
    size_t n = 0, cap = 0;
    Value res = V_UNDEF;
    for (uint32_t i = 0; i < a->len; i++) {
        Str *s = NULL;
        if (i) s = v_str(sep);
        for (int pass = 0; pass < 2; pass++) {
            if (pass == 1) {
                Value e = a->el[i];
                if (v_isnullish(e) || e == V_HOLE) break;
                Value sv = to_string(vm, e);
                if (sv == V_EXC) {
                    res = V_EXC;
                    goto out;
                }
                s = v_str(sv);
            }
            if (!s || !s->len) continue;
            if (n + s->len > cap) {
                cap = (n + s->len) * 2 + 16;
                buf = (uint16_t *)realloc(buf, sizeof(uint16_t) * cap);
            }
            memcpy(buf + n, s->c, sizeof(uint16_t) * s->len);
            n += s->len;
            s = NULL;
        }
    }
    res = v_mkptr(str_new(vm, buf, (uint32_t)n));
out:
    free(buf);
    join_depth--;
    vm_unroot(vm, 1);
    return res;
}

static Value AP_join(VM *vm, Value t, Value *args, int argc, Value nt) { (void)nt; return join_impl(vm, t, ARG(0)); }
static Value AP_toString(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)args; (void)argc; (void)nt;
    if (!v_iscls(t, OC_ARRAY)) return vm_invoke(vm, v_mkptr(vm->object_proto), A.toString, NULL, 0);
    return join_impl(vm, t, V_UNDEF);
}

static Value AP_reverse(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)args; (void)argc; (void)nt;
    ObjArray *a = this_array(vm, t, "reverse");
    if (!a) return V_EXC;
    for (uint32_t i = 0, j = a->len ? a->len - 1 : 0; i < j; i++, j--) {
        Value x = a->el[i];
        a->el[i] = a->el[j];
        a->el[j] = x;
    }
    return t;
}

static Value search(VM *vm, Value t, Value *args, int argc, int mode) {
    ObjArray *a = this_array(vm, t, mode == 2 ? "includes" : "indexOf");
    if (!a) return V_EXC;
    double from;
    if (mode == 1) {
        if (argc > 1) {
            if (!to_number(vm, args[1], &from)) return V_EXC;
            from = to_integer(from);
            if (from < 0) from += a->len;
        } else from = (double)a->len - 1;
        for (double i = from >= a->len ? a->len - 1.0 : from; i >= 0; i--)
            if (a->el[(uint32_t)i] != V_HOLE && strict_equals(a->el[(uint32_t)i], ARG(0))) return v_mknum(i);
        return v_mknum(-1);
    }
    if (!rel_index(vm, ARG(1), a->len, 0, &from)) return V_EXC;
    for (uint32_t i = (uint32_t)from; i < a->len; i++) {
        Value e = a->el[i];
        if (mode == 2) {
            if (same_value_zero(e == V_HOLE ? V_UNDEF : e, ARG(0))) return V_TRUE;
        } else if (e != V_HOLE && strict_equals(e, ARG(0))) return v_mknum(i);
    }
    return mode == 2 ? V_FALSE : v_mknum(-1);
}
static Value AP_indexOf(VM *vm, Value t, Value *a, int c, Value nt) { (void)nt; return search(vm, t, a, c, 0); }
static Value AP_lastIndexOf(VM *vm, Value t, Value *a, int c, Value nt) { (void)nt; return search(vm, t, a, c, 1); }
static Value AP_includes(VM *vm, Value t, Value *a, int c, Value nt) { (void)nt; return search(vm, t, a, c, 2); }

enum { K_MAP, IT_FILTER, IT_FOREACH, IT_SOME, IT_EVERY, IT_FIND, IT_FINDINDEX, IT_FINDLAST, IT_FINDLASTINDEX, IT_FLATMAP };

static Value iterate(VM *vm, Value t, Value *args, int argc, int mode, const char *name) {
    ObjArray *a = this_array(vm, t, name);
    if (!a) return V_EXC;
    Value fn = ARG(0), thisArg = ARG(1);
    if (!is_callable(fn)) return throw_error(vm, E_TYPE, "%s is not a function", "callback");
    uint32_t len = a->len;
    Value out = V_UNDEF;
    if (mode == K_MAP) {
        ObjArray *r = arr_new(vm, len);
        for (uint32_t i = 0; i < len; i++) r->el[i] = V_HOLE;
        r->len = len;
        out = v_mkptr(r);
    } else if (mode == IT_FILTER || mode == IT_FLATMAP) out = v_mkptr(arr_new(vm, 0));
    vm_root(vm, &out, 1);
    int back = mode == IT_FINDLAST || mode == IT_FINDLASTINDEX;
    Value result = V_UNDEF;
    for (uint32_t k = 0; k < len; k++) {
        uint32_t i = back ? len - 1 - k : k;
        a = (ObjArray *)v_obj(t);
        int present = i < a->len && a->el[i] != V_HOLE;
        if (!present && mode != IT_FIND && mode != IT_FINDINDEX && mode != IT_FINDLAST && mode != IT_FINDLASTINDEX) continue;
        Value e = present ? a->el[i] : V_UNDEF;
        Value cargs[3] = {e, v_mknum(i), t};
        vm_root(vm, &cargs[0], 1);
        Value r = vm_call(vm, fn, thisArg, cargs, 3);
        vm_unroot(vm, 1);
        if (r == V_EXC) {
            vm_unroot(vm, 1);
            return V_EXC;
        }
        int truth = to_boolean(r);
        switch (mode) {
        case K_MAP: ((ObjArray *)v_obj(out))->el[i] = r; break;
        case IT_FILTER: if (truth) arr_push(vm, (ObjArray *)v_obj(out), e); break;
        case IT_FLATMAP:
            if (v_iscls(r, OC_ARRAY)) {
                ObjArray *s = (ObjArray *)v_obj(r);
                for (uint32_t j = 0; j < s->len; j++)
                    if (s->el[j] != V_HOLE) arr_push(vm, (ObjArray *)v_obj(out), s->el[j]);
            } else arr_push(vm, (ObjArray *)v_obj(out), r);
            break;
        case IT_SOME: if (truth) { result = V_TRUE; goto done; } break;
        case IT_EVERY: if (!truth) { result = V_FALSE; goto done; } break;
        case IT_FIND: case IT_FINDLAST: if (truth) { result = e; goto done; } break;
        case IT_FINDINDEX: case IT_FINDLASTINDEX: if (truth) { result = v_mknum(i); goto done; } break;
        default: break;
        }
    }
    if (mode == IT_SOME) result = V_FALSE;
    else if (mode == IT_EVERY) result = V_TRUE;
    else if (mode == IT_FINDINDEX || mode == IT_FINDLASTINDEX) result = v_mknum(-1);
    else if (mode == K_MAP || mode == IT_FILTER || mode == IT_FLATMAP) result = out;
done:
    vm_unroot(vm, 1);
    return result;
}
#define ITER(n, m)                                                             \
    static Value AP_##n(VM *vm, Value t, Value *args, int argc, Value nt) { \
        (void)nt;                                                              \
        return iterate(vm, t, args, argc, m, #n);                              \
    }
ITER(map, K_MAP)
ITER(filter, IT_FILTER)
ITER(forEach, IT_FOREACH)
ITER(some, IT_SOME)
ITER(every, IT_EVERY)
ITER(find, IT_FIND)
ITER(findIndex, IT_FINDINDEX)
ITER(findLast, IT_FINDLAST)
ITER(findLastIndex, IT_FINDLASTINDEX)
ITER(flatMap, IT_FLATMAP)

static Value reduce_impl(VM *vm, Value t, Value *args, int argc, int right) {
    ObjArray *a = this_array(vm, t, right ? "reduceRight" : "reduce");
    if (!a) return V_EXC;
    Value fn = ARG(0);
    if (!is_callable(fn)) return throw_error(vm, E_TYPE, "%s is not a function", "callback");
    uint32_t len = a->len, k = 0;
    Value acc = V_UNDEF;
    if (argc > 1) acc = args[1];
    else {
        for (; k < len; k++) {
            uint32_t i = right ? len - 1 - k : k;
            if (a->el[i] != V_HOLE) {
                acc = a->el[i];
                k++;
                break;
            }
            if (k + 1 == len) k = len + 1;
        }
        if (k > len || len == 0) return throw_error(vm, E_TYPE, "Reduce of empty array with no initial value");
    }
    vm_root(vm, &acc, 1);
    for (; k < len; k++) {
        uint32_t i = right ? len - 1 - k : k;
        a = (ObjArray *)v_obj(t);
        if (i >= a->len || a->el[i] == V_HOLE) continue;
        Value cargs[4] = {acc, a->el[i], v_mknum(i), t};
        Value r = vm_call(vm, fn, V_UNDEF, cargs, 4);
        if (r == V_EXC) {
            vm_unroot(vm, 1);
            return V_EXC;
        }
        acc = r;
    }
    vm_unroot(vm, 1);
    return acc;
}
static Value AP_reduce(VM *vm, Value t, Value *a, int c, Value nt) { (void)nt; return reduce_impl(vm, t, a, c, 0); }
static Value AP_reduceRight(VM *vm, Value t, Value *a, int c, Value nt) { (void)nt; return reduce_impl(vm, t, a, c, 1); }

/* Stable merge sort. Comparisons can run arbitrary JavaScript, so both
   buffers are registered as GC roots for the duration. */
typedef struct SortCtx {
    VM *vm;
    Value cmp;
    int failed;
} SortCtx;

static int sort_less_eq(SortCtx *c, Value x, Value y) { /* x <= y, i.e. y must not come before x */
    if (c->failed) return 1;
    if (c->cmp != V_UNDEF) {
        Value a2[2] = {y, x};
        Value r = vm_call(c->vm, c->cmp, V_UNDEF, a2, 2);
        double d;
        if (r == V_EXC || !to_number(c->vm, r, &d)) {
            c->failed = 1;
            return 1;
        }
        return !(d < 0);
    }
    return str_cmp(v_str(y), v_str(x)) >= 0;
}

static void merge_sort(SortCtx *c, Value *v, Value *keys, Value *tv, Value *tk, uint32_t n) {
    if (n < 2) return;
    uint32_t m = n / 2;
    merge_sort(c, v, keys, tv, tk, m);
    merge_sort(c, v + m, keys + m, tv, tk, n - m);
    uint32_t i = 0, j = m, k = 0;
    while (i < m && j < n) {
        if (sort_less_eq(c, keys[i], keys[j])) {
            tv[k] = v[i];
            tk[k++] = keys[i++];
        } else {
            tv[k] = v[j];
            tk[k++] = keys[j++];
        }
    }
    while (i < m) {
        tv[k] = v[i];
        tk[k++] = keys[i++];
    }
    while (j < n) {
        tv[k] = v[j];
        tk[k++] = keys[j++];
    }
    memcpy(v, tv, sizeof(Value) * n);
    memcpy(keys, tk, sizeof(Value) * n);
}

Value array_sort(VM *vm, ObjArray *a, Value cmp) {
    Value av = v_mkptr(a);
    uint32_t len = a->len, n = 0, undefs = 0;
    Value *buf = (Value *)calloc((size_t)len * 4 + 4, sizeof(Value));
    Value *vals = buf, *keys = buf + len + 1, *tv = buf + 2 * len + 2, *tk = buf + 3 * len + 3;
    vm_root(vm, buf, (size_t)len * 4 + 4);
    vm_root(vm, &av, 1);
    for (uint32_t i = 0; i < len; i++) {
        Value e = a->el[i];
        if (e == V_HOLE) continue;
        if (e == V_UNDEF) {
            undefs++;
            continue;
        }
        vals[n] = e;
        keys[n] = e;
        n++;
    }
    Value res = av;
    if (cmp == V_UNDEF)
        for (uint32_t i = 0; i < n; i++) {
            Value s = to_string(vm, vals[i]);
            if (s == V_EXC) {
                res = V_EXC;
                goto out;
            }
            keys[i] = s;
        }
    SortCtx c = {vm, cmp, 0};
    merge_sort(&c, vals, keys, tv, tk, n);
    if (c.failed) {
        res = V_EXC;
        goto out;
    }
    a = (ObjArray *)v_obj(av);
    if (a->len < len) arr_setlen(vm, a, len);
    for (uint32_t i = 0; i < n; i++) a->el[i] = vals[i];
    for (uint32_t i = 0; i < undefs; i++) a->el[n + i] = V_UNDEF;
    for (uint32_t i = n + undefs; i < len; i++) a->el[i] = V_HOLE;
out:
    vm_unroot(vm, 2);
    free(buf);
    return res;
}

static Value AP_sort(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    ObjArray *a = this_array(vm, t, "sort");
    if (!a) return V_EXC;
    Value cmp = ARG(0);
    if (cmp != V_UNDEF && !is_callable(cmp)) return throw_error(vm, E_TYPE, "The comparison function must be either a function or undefined");
    return array_sort(vm, a, cmp);
}

static Value AP_fill(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    ObjArray *a = this_array(vm, t, "fill");
    if (!a) return V_EXC;
    double s, e;
    if (!rel_index(vm, ARG(1), a->len, 0, &s) || !rel_index(vm, ARG(2), a->len, a->len, &e)) return V_EXC;
    a = (ObjArray *)v_obj(t);
    for (uint32_t i = (uint32_t)s; i < (uint32_t)e && i < a->len; i++) a->el[i] = ARG(0);
    return t;
}

/* Returns 0 (RangeError thrown) when arrays nest too deeply, as in a cycle. */
static int flatten(VM *vm, ObjArray *out, ObjArray *src, double depth, int level) {
    if (level > 10000) {
        throw_error(vm, E_RANGE, "Maximum call stack size exceeded");
        return 0;
    }
    for (uint32_t i = 0; i < src->len; i++) {
        Value e = src->el[i];
        if (e == V_HOLE) continue;
        if (depth >= 1 && v_iscls(e, OC_ARRAY)) {
            if (!flatten(vm, out, (ObjArray *)v_obj(e), depth - 1, level + 1)) return 0;
        } else arr_push(vm, out, e);
    }
    return 1;
}

static Value AP_flat(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    ObjArray *a = this_array(vm, t, "flat");
    if (!a) return V_EXC;
    double d = 1;
    if (ARG(0) != V_UNDEF && !to_number(vm, args[0], &d)) return V_EXC;
    ObjArray *out = arr_new(vm, 0);
    if (!flatten(vm, out, (ObjArray *)v_obj(t), to_integer(d), 0)) return V_EXC;
    return v_mkptr(out);
}

static Value AP_at(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    ObjArray *a = this_array(vm, t, "at");
    if (!a) return V_EXC;
    double d;
    if (!to_number(vm, ARG(0), &d)) return V_EXC;
    d = to_integer(d);
    a = (ObjArray *)v_obj(t);
    if (d < 0) d += a->len;
    if (d < 0 || d >= a->len) return V_UNDEF;
    Value v = a->el[(uint32_t)d];
    return v == V_HOLE ? V_UNDEF : v;
}

/* ---- native iterators */
static Value make_iter(VM *vm, Obj *proto, int kind, Value target, int sel) {
    ObjIter *it = (ObjIter *)obj_new(vm, proto, OC_ITER, sizeof(ObjIter));
    it->kind = kind;
    it->target = target;
    it->sel = (uint8_t)sel;
    return v_mkptr(it);
}

static Value AP_values(VM *vm, Value t, Value *a, int c, Value nt) {
    (void)a; (void)c; (void)nt;
    if (!v_isobj(t)) return throw_error(vm, E_TYPE, "Array.prototype.values called on non-object");
    return make_iter(vm, vm->array_iter_proto, IT_ARRAY_VALUES, t, 1);
}
static Value AP_keys(VM *vm, Value t, Value *a, int c, Value nt) { (void)a; (void)c; (void)nt; return make_iter(vm, vm->array_iter_proto, IT_ARRAY_VALUES, t, 0); }
static Value AP_entries(VM *vm, Value t, Value *a, int c, Value nt) { (void)a; (void)c; (void)nt; return make_iter(vm, vm->array_iter_proto, IT_ARRAY_VALUES, t, 2); }

static Value pair(VM *vm, Value a, Value b) {
    vm_root(vm, &a, 1);
    vm_root(vm, &b, 1);
    ObjArray *p = arr_new(vm, 2);
    p->el[0] = a;
    p->el[1] = b;
    p->len = 2;
    vm_unroot(vm, 2);
    return v_mkptr(p);
}

Value iter_native_next(VM *vm, ObjIter *it, int *done) {
    *done = 0;
    if (it->done) {
        *done = 1;
        return V_UNDEF;
    }
    switch (it->kind) {
    case IT_ARRAY_VALUES: {
        uint32_t len;
        if (v_iscls(it->target, OC_ARRAY) || v_iscls(it->target, OC_ARGS)) len = ((ObjArray *)v_obj(it->target))->len;
        else {
            Value lv = prop_get(vm, it->target, A.length);
            double d;
            if (lv == V_EXC || !to_number(vm, lv, &d)) return V_EXC;
            len = (uint32_t)to_integer(d);
        }
        if (it->idx >= len) break;
        uint32_t i = it->idx++;
        if (it->sel == 0) return v_mknum(i);
        Value v;
        if (v_iscls(it->target, OC_ARRAY) || v_iscls(it->target, OC_ARGS)) {
            v = ((ObjArray *)v_obj(it->target))->el[i];
            if (v == V_HOLE) v = V_UNDEF;
        } else {
            v = prop_get(vm, it->target, index_key(vm, i));
            if (v == V_EXC) return V_EXC;
        }
        return it->sel == 1 ? v : pair(vm, v_mknum(i), v);
    }
    case IT_STRING: {
        Str *s = v_str(it->target);
        if (it->idx >= s->len) break;
        uint32_t i = it->idx, n = 1;
        if (s->c[i] >= 0xD800 && s->c[i] <= 0xDBFF && i + 1 < s->len && s->c[i + 1] >= 0xDC00 && s->c[i + 1] <= 0xDFFF) n = 2;
        it->idx += n;
        return v_mkptr(str_new(vm, s->c + i, n));
    }
    case IT_MAP:
    case IT_SET: {
        ObjMap *m = (ObjMap *)v_obj(it->target);
        while (it->idx < m->n && !m->e[it->idx].live) it->idx++;
        if (it->idx >= m->n) break;
        MapEnt *e = &m->e[it->idx++];
        if (it->kind == IT_SET) return it->sel == 2 ? pair(vm, e->k, e->k) : e->k;
        return it->sel == 0 ? e->k : it->sel == 1 ? e->v : pair(vm, e->k, e->v);
    }
    default: break;
    }
    it->done = 1;
    it->target = V_UNDEF;
    *done = 1;
    return V_UNDEF;
}

static Value Iter_next(VM *vm, Value t, Value *a, int c, Value nt) {
    (void)a; (void)c; (void)nt;
    if (!v_iscls(t, OC_ITER)) return throw_error(vm, E_TYPE, "next method called on incompatible receiver");
    int done;
    Value v = iter_native_next(vm, (ObjIter *)v_obj(t), &done);
    if (v == V_EXC) return V_EXC;
    return iter_result(vm, v, done);
}

static Value Iter_self(VM *vm, Value t, Value *a, int c, Value nt) {
    (void)vm; (void)a; (void)c; (void)nt;
    return t;
}

Value string_iterator(VM *vm, Value s) { return make_iter(vm, vm->string_iter_proto, IT_STRING, s, 1); }
Value collection_iterator(VM *vm, Value m, int set, int sel) {
    return make_iter(vm, set ? vm->set_iter_proto : vm->map_iter_proto, set ? IT_SET : IT_MAP, m, sel);
}

void init_array(VM *vm) {
    Value ac = make_ctor(vm, "Array", Array_ctor, 1, vm->array_proto);
    vm->array_ctor = ac;
    Obj *C = v_obj(ac), *P = vm->array_proto;
    def_native(vm, C, "isArray", Array_isArray, 1);
    def_native(vm, C, "of", Array_of, 0);
    def_native(vm, C, "from", Array_from, 1);
#define D(n, a) def_native(vm, P, #n, AP_##n, a)
    D(push, 1); D(pop, 0); D(shift, 0); D(unshift, 1); D(slice, 2); D(splice, 2); D(concat, 1);
    D(join, 1); D(toString, 0); D(reverse, 0); D(indexOf, 1); D(lastIndexOf, 1); D(includes, 1);
    D(map, 1); D(filter, 1); D(forEach, 1); D(some, 1); D(every, 1); D(find, 1); D(findIndex, 1);
    D(findLast, 1); D(findLastIndex, 1); D(flatMap, 1); D(reduce, 1); D(reduceRight, 1); D(sort, 1);
    D(fill, 1); D(flat, 0); D(at, 1); D(keys, 0); D(entries, 0);
#undef D
    Value values = def_native(vm, P, "values", AP_values, 0);
    ((ObjNative *)v_obj(values))->data[0] = V_TRUE; /* marks the built-in iterator for fast spreading */
    obj_define(vm, P, vm->sym_iterator, values, A_W | A_C);
    Value self = native_new(vm, Iter_self, "[Symbol.iterator]", 0, 0);
    obj_define(vm, vm->iter_proto, vm->sym_iterator, self, A_W | A_C);
    Obj **protos[4] = {&vm->array_iter_proto, &vm->string_iter_proto, &vm->map_iter_proto, &vm->set_iter_proto};
    const char *tags[4] = {"Array Iterator", "String Iterator", "Map Iterator", "Set Iterator"};
    for (int i = 0; i < 4; i++) {
        *protos[i] = obj_new(vm, vm->iter_proto, OC_PLAIN, sizeof(Obj));
        def_native(vm, *protos[i], "next", Iter_next, 0);
        obj_define(vm, *protos[i], vm->sym_to_string_tag, str_ascii_atom(vm, tags[i]), A_C);
    }
}
