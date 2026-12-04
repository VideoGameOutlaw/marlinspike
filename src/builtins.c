/* Global object, Object, Function, Symbol, Error, and the VM's construction
   and teardown. */
#include "ms.h"

#define ARG(i) ((i) < argc ? args[(i)] : V_UNDEF)
extern Value g_callee;
void shapes_reset(void);
void keywords_init(VM *vm);

Value native_new(VM *vm, NativeFn fn, const char *name, int arity, int ctor) {
    ObjNative *n = (ObjNative *)obj_new(vm, vm->function_proto, OC_NATIVE, sizeof(ObjNative));
    n->fn = fn;
    n->arity = arity;
    n->ctor = (uint8_t)ctor;
    n->name = str_ascii_atom(vm, name);
    n->data[0] = n->data[1] = V_UNDEF;
    return v_mkptr(n);
}

Value def_native(VM *vm, Obj *o, const char *name, NativeFn fn, int arity) {
    Value f = native_new(vm, fn, name, arity, 0);
    obj_define(vm, o, str_ascii_atom(vm, name), f, A_W | A_C);
    return f;
}

void def_value(VM *vm, Obj *o, const char *name, Value v, int attrs) { obj_define(vm, o, str_ascii_atom(vm, name), v, attrs); }

Value make_ctor(VM *vm, const char *name, NativeFn fn, int arity, Obj *proto) {
    Value c = native_new(vm, fn, name, arity, 1);
    if (proto) {
        obj_define(vm, v_obj(c), A.prototype, v_mkptr(proto), 0);
        obj_define(vm, proto, A.constructor, c, A_W | A_C);
    }
    obj_define(vm, vm->global, str_ascii_atom(vm, name), c, A_W | A_C);
    return c;
}

Value fn_name(VM *vm, Obj *f) {
    (void)vm;
    if (f->h.cls == OC_FUNC) return ((ObjFunc *)f)->fp->name;
    if (f->h.cls == OC_NATIVE) return ((ObjNative *)f)->name;
    return A.empty;
}

static Value need_object(VM *vm, Value v, const char *what) {
    if (!v_isobj(v)) return throw_error(vm, E_TYPE, "%s called on non-object", what);
    return v;
}

/* ---- Object */
static Value Object_ctor(VM *vm, Value t, Value *args, int argc, Value newt) {
    (void)t;
    (void)newt;
    Value v = ARG(0);
    if (v_isnullish(v)) return v_mkptr(obj_plain(vm));
    return to_object(vm, v);
}

static Value keys_impl(VM *vm, Value v, int mode) {
    Value o = to_object(vm, v);
    if (o == V_EXC) return V_EXC;
    vm_root(vm, &o, 1);
    Value keys = obj_own_keys(vm, v_obj(o), 1, 0);
    if (mode == 0) {
        vm_unroot(vm, 1);
        return keys;
    }
    vm_root(vm, &keys, 1);
    Value out = v_mkptr(arr_new(vm, 0));
    vm_root(vm, &out, 1);
    ObjArray *ka = (ObjArray *)v_obj(keys);
    for (uint32_t i = 0; i < ka->len; i++) {
        Value val = prop_get(vm, o, ka->el[i]);
        if (val == V_EXC) {
            out = V_EXC;
            break;
        }
        if (mode == 1) arr_push(vm, (ObjArray *)v_obj(out), val);
        else {
            vm_root(vm, &val, 1);
            ObjArray *pair = arr_new(vm, 2);
            pair->el[0] = ka->el[i];
            pair->el[1] = val;
            pair->len = 2;
            vm_unroot(vm, 1);
            arr_push(vm, (ObjArray *)v_obj(out), v_mkptr(pair));
        }
    }
    vm_unroot(vm, 3);
    return out;
}
static Value Object_keys(VM *vm, Value t, Value *args, int argc, Value nt) { (void)t; (void)nt; return keys_impl(vm, ARG(0), 0); }
static Value Object_values(VM *vm, Value t, Value *args, int argc, Value nt) { (void)t; (void)nt; return keys_impl(vm, ARG(0), 1); }
static Value Object_entries(VM *vm, Value t, Value *args, int argc, Value nt) { (void)t; (void)nt; return keys_impl(vm, ARG(0), 2); }

static Value Object_assign(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t;
    (void)nt;
    Value target = to_object(vm, ARG(0));
    if (target == V_EXC) return V_EXC;
    vm_root(vm, &target, 1);
    for (int i = 1; i < argc; i++) {
        if (v_isnullish(args[i])) continue;
        Value src = to_object(vm, args[i]);
        vm_root(vm, &src, 1);
        Value keys = obj_own_keys(vm, v_obj(src), 1, 1);
        vm_root(vm, &keys, 1);
        ObjArray *ka = (ObjArray *)v_obj(keys);
        for (uint32_t j = 0; j < ka->len; j++) {
            Value v = prop_get(vm, src, ka->el[j]);
            if (v == V_EXC || !prop_set(vm, target, ka->el[j], v)) {
                vm_unroot(vm, 3);
                return V_EXC;
            }
        }
        vm_unroot(vm, 2);
    }
    vm_unroot(vm, 1);
    return target;
}

static int define_from_desc(VM *vm, Obj *o, Value key, Value desc) {
    if (!v_isobj(desc)) {
        throw_error(vm, E_TYPE, "Property description must be an object");
        return 0;
    }
    Value cur;
    int at = 0, exists = obj_get_own(vm, o, key, &cur, &at);
    int attrs = exists ? (at & (A_W | A_E | A_C)) : 0;
    Value fields[6] = {A.value, A.writable, A.enumerable, A.configurable, A.get, A.set};
    Value got[6];
    int has[6];
    for (int i = 0; i < 6; i++) {
        has[i] = obj_has(vm, v_obj(desc), fields[i]);
        got[i] = has[i] ? prop_get(vm, desc, fields[i]) : V_UNDEF;
        if (got[i] == V_EXC) return 0;
    }
    if (has[2]) attrs = to_boolean(got[2]) ? attrs | A_E : attrs & ~A_E;
    if (has[3]) attrs = to_boolean(got[3]) ? attrs | A_C : attrs & ~A_C;
    if (has[4] || has[5]) {
        Value g = V_UNDEF, s = V_UNDEF;
        if (exists && (at & A_ACC)) {
            g = ((ObjArray *)v_obj(cur))->el[0];
            s = ((ObjArray *)v_obj(cur))->el[1];
        }
        if (has[4]) g = got[4];
        if (has[5]) s = got[5];
        if ((g != V_UNDEF && !is_callable(g)) || (s != V_UNDEF && !is_callable(s))) {
            throw_error(vm, E_TYPE, "Getter must be a function");
            return 0;
        }
        return obj_define(vm, o, key, accessor_pair(vm, g, s), (attrs & ~A_W) | A_ACC);
    }
    if (has[1]) attrs = to_boolean(got[1]) ? attrs | A_W : attrs & ~A_W;
    Value v = has[0] ? got[0] : (exists && !(at & A_ACC) ? cur : V_UNDEF);
    return obj_define(vm, o, key, v, attrs);
}

static Value Object_defineProperty(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t;
    (void)nt;
    if (need_object(vm, ARG(0), "Object.defineProperty") == V_EXC) return V_EXC;
    Value key = to_property_key(vm, ARG(1));
    if (key == V_EXC) return V_EXC;
    if (!define_from_desc(vm, v_obj(args[0]), key, ARG(2))) return V_EXC;
    return args[0];
}

static Value define_props(VM *vm, Value o, Value props) {
    Value po = to_object(vm, props);
    if (po == V_EXC) return V_EXC;
    vm_root(vm, &po, 1);
    Value keys = obj_own_keys(vm, v_obj(po), 1, 1);
    vm_root(vm, &keys, 1);
    ObjArray *ka = (ObjArray *)v_obj(keys);
    for (uint32_t i = 0; i < ka->len; i++) {
        Value d = prop_get(vm, po, ka->el[i]);
        if (d == V_EXC || !define_from_desc(vm, v_obj(o), ka->el[i], d)) {
            vm_unroot(vm, 2);
            return V_EXC;
        }
    }
    vm_unroot(vm, 2);
    return o;
}

static Value Object_defineProperties(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t;
    (void)nt;
    if (need_object(vm, ARG(0), "Object.defineProperties") == V_EXC) return V_EXC;
    return define_props(vm, args[0], ARG(1));
}

static Value Object_create(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t;
    (void)nt;
    Value p = ARG(0);
    if (p != V_NULL && !v_isobj(p)) return throw_error(vm, E_TYPE, "Object prototype may only be an Object or null");
    Value o = v_mkptr(obj_new(vm, p == V_NULL ? NULL : v_obj(p), OC_PLAIN, sizeof(Obj)));
    if (ARG(1) != V_UNDEF) {
        vm_root(vm, &o, 1);
        Value r = define_props(vm, o, args[1]);
        vm_unroot(vm, 1);
        if (r == V_EXC) return V_EXC;
    }
    return o;
}

static Value Object_getPrototypeOf(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t;
    (void)nt;
    Value o = to_object(vm, ARG(0));
    if (o == V_EXC) return V_EXC;
    Obj *p = v_obj(o)->proto;
    return p ? v_mkptr(p) : V_NULL;
}

static Value Object_setPrototypeOf(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t;
    (void)nt;
    Value p = ARG(1);
    if (p != V_NULL && !v_isobj(p)) return throw_error(vm, E_TYPE, "Object prototype may only be an Object or null");
    if (!v_isobj(ARG(0))) return ARG(0);
    for (Obj *q = p == V_NULL ? NULL : v_obj(p); q; q = q->proto)
        if (q == v_obj(args[0])) return throw_error(vm, E_TYPE, "Cyclic __proto__ value");
    obj_set_proto(vm, v_obj(args[0]), p == V_NULL ? NULL : v_obj(p));
    return args[0];
}

static Value Object_getOwnPropertyNames(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t;
    (void)nt;
    Value o = to_object(vm, ARG(0));
    if (o == V_EXC) return V_EXC;
    return obj_own_keys(vm, v_obj(o), 0, 0);
}

static Value Object_getOwnPropertyDescriptor(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t;
    (void)nt;
    Value o = to_object(vm, ARG(0));
    if (o == V_EXC) return V_EXC;
    vm_root(vm, &o, 1);
    Value key = to_property_key(vm, ARG(1));
    vm_unroot(vm, 1);
    if (key == V_EXC) return V_EXC;
    Value v;
    int at;
    if (!obj_get_own(vm, v_obj(o), key, &v, &at)) return V_UNDEF;
    vm_root(vm, &v, 1);
    Obj *d = obj_plain(vm);
    if (at & A_ACC) {
        obj_define(vm, d, A.get, ((ObjArray *)v_obj(v))->el[0], A_DEFAULT);
        obj_define(vm, d, A.set, ((ObjArray *)v_obj(v))->el[1], A_DEFAULT);
    } else {
        obj_define(vm, d, A.value, v, A_DEFAULT);
        obj_define(vm, d, A.writable, v_bool(at & A_W), A_DEFAULT);
    }
    obj_define(vm, d, A.enumerable, v_bool(at & A_E), A_DEFAULT);
    obj_define(vm, d, A.configurable, v_bool(at & A_C), A_DEFAULT);
    vm_unroot(vm, 1);
    return v_mkptr(d);
}

static Value Object_freeze(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t;
    (void)nt;
    Value o = ARG(0);
    if (!v_isobj(o)) return o;
    Obj *ob = v_obj(o);
    Value keys = obj_own_keys(vm, ob, 0, 1);
    ObjArray *ka = (ObjArray *)v_obj(keys);
    for (uint32_t i = 0; i < ka->len; i++) {
        Value v;
        int at;
        if (obj_get_own(vm, ob, ka->el[i], &v, &at) && ob->h.cls != OC_ARRAY)
            obj_define(vm, ob, ka->el[i], v, (at & A_ACC) ? (at & ~A_C) : (at & ~(A_W | A_C)));
    }
    ob->ext = 0;
    return o;
}

static Value Object_isFrozen(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)vm;
    (void)t;
    (void)nt;
    Value o = ARG(0);
    if (!v_isobj(o)) return V_TRUE;
    return v_bool(!v_obj(o)->ext);
}

static Value Object_fromEntries(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t;
    (void)nt;
    Value items = array_from_iterable(vm, ARG(0));
    if (items == V_EXC) return V_EXC;
    vm_root(vm, &items, 1);
    Value o = v_mkptr(obj_plain(vm));
    vm_root(vm, &o, 1);
    ObjArray *a = (ObjArray *)v_obj(items);
    for (uint32_t i = 0; i < a->len; i++) {
        Value k = prop_get(vm, a->el[i], A.zero);
        Value v = k == V_EXC ? V_EXC : prop_get(vm, a->el[i], index_key(vm, 1));
        Value key = (v == V_EXC) ? V_EXC : to_property_key(vm, k);
        if (key == V_EXC) {
            vm_unroot(vm, 2);
            return V_EXC;
        }
        obj_define(vm, v_obj(o), key, v, A_DEFAULT);
    }
    vm_unroot(vm, 2);
    return o;
}

static Value Object_is(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)vm;
    (void)t;
    (void)nt;
    return v_bool(same_value(ARG(0), ARG(1)));
}

static Value ObjectProto_hasOwnProperty(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    Value key = to_property_key(vm, ARG(0));
    if (key == V_EXC) return V_EXC;
    Value o = to_object(vm, t);
    if (o == V_EXC) return V_EXC;
    Value v;
    return v_bool(obj_get_own(vm, v_obj(o), key, &v, NULL));
}

static Value ObjectProto_propertyIsEnumerable(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    Value key = to_property_key(vm, ARG(0));
    if (key == V_EXC) return V_EXC;
    Value o = to_object(vm, t);
    if (o == V_EXC) return V_EXC;
    Value v;
    int at;
    return v_bool(obj_get_own(vm, v_obj(o), key, &v, &at) && (at & A_E));
}

static Value ObjectProto_isPrototypeOf(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)vm;
    (void)nt;
    if (!v_isobj(ARG(0)) || !v_isobj(t)) return V_FALSE;
    for (Obj *p = v_obj(args[0])->proto; p; p = p->proto)
        if (p == v_obj(t)) return V_TRUE;
    return V_FALSE;
}

static Value ObjectProto_toString(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)args;
    (void)argc;
    (void)nt;
    const char *tag = "Object";
    if (t == V_UNDEF) tag = "Undefined";
    else if (t == V_NULL) tag = "Null";
    else if (v_isnum(t)) tag = "Number";
    else if (v_isstr(t)) tag = "String";
    else if (t == V_TRUE || t == V_FALSE) tag = "Boolean";
    else if (v_isobj(t)) {
        int c = v_obj(t)->h.cls;
        if (c == OC_ARRAY) tag = "Array";
        else if (c == OC_FUNC || c == OC_NATIVE || c == OC_BOUND) tag = "Function";
        else if (c == OC_ERROR) tag = "Error";
        else if (c == OC_ARGS) tag = "Arguments";
        Value tg = prop_get(vm, t, vm->sym_to_string_tag);
        if (tg == V_EXC) return V_EXC;
        if (v_isstr(tg)) {
            Value s = str_concat(vm, str_cstr(vm, "[object "), tg);
            return str_concat(vm, s, str_cstr(vm, "]"));
        }
    }
    char buf[64];
    ms_snprintf(buf, sizeof buf, "[object %s]", tag);
    return str_cstr(vm, buf);
}

static Value ObjectProto_valueOf(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)args;
    (void)argc;
    (void)nt;
    return to_object(vm, t);
}

static Value ObjectProto_toLocaleString(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)args;
    (void)argc;
    (void)nt;
    return vm_invoke(vm, t, A.toString, NULL, 0);
}

/* ---- Function.prototype */
static Value Fn_call(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    if (!is_callable(t)) return throw_error(vm, E_TYPE, "Function.prototype.call called on a non-function");
    return vm_call(vm, t, ARG(0), argc > 1 ? args + 1 : NULL, argc > 1 ? argc - 1 : 0);
}

static Value Fn_apply(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    if (!is_callable(t)) return throw_error(vm, E_TYPE, "Function.prototype.apply was called on a non-function");
    Value list = ARG(1);
    if (v_isnullish(list)) return vm_call(vm, t, ARG(0), NULL, 0);
    if (!v_isobj(list)) return throw_error(vm, E_TYPE, "CreateListFromArrayLike called on non-object");
    Value lenv = prop_get(vm, list, A.length);
    double len;
    if (lenv == V_EXC || !to_number(vm, lenv, &len)) return V_EXC;
    uint32_t n = len > 0 ? (uint32_t)len : 0;
    if (n > 100000) return throw_error(vm, E_RANGE, "Maximum call stack size exceeded");
    Value *a = (Value *)calloc(n ? n : 1, sizeof(Value));
    vm_root(vm, a, n);
    for (uint32_t i = 0; i < n; i++) {
        a[i] = prop_get(vm, list, index_key(vm, i));
        if (a[i] == V_EXC) {
            vm_unroot(vm, 1);
            free(a);
            return V_EXC;
        }
    }
    Value r = vm_call(vm, t, ARG(0), a, (int)n);
    vm_unroot(vm, 1);
    free(a);
    return r;
}

static Value Fn_bind(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    if (!is_callable(t)) return throw_error(vm, E_TYPE, "Bind must be called on a function");
    ObjBound *b = (ObjBound *)obj_new(vm, v_obj(t)->proto, OC_BOUND, sizeof(ObjBound));
    b->target = t;
    b->thisv = ARG(0);
    b->nargs = argc > 1 ? argc - 1 : 0;
    b->args = (Value *)malloc(sizeof(Value) * (size_t)(b->nargs ? b->nargs : 1));
    for (int i = 0; i < b->nargs; i++) b->args[i] = args[i + 1];
    return v_mkptr(b);
}

static Value Fn_toString(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)args;
    (void)argc;
    (void)nt;
    if (!is_callable(t)) return throw_error(vm, E_TYPE, "Function.prototype.toString requires that 'this' be a Function");
    char *n = str_to_utf8(v_str(fn_name(vm, v_obj(t))), NULL);
    char buf[300];
    ms_snprintf(buf, sizeof buf, "function %s() { [native code] }", n);
    free(n);
    return str_cstr(vm, buf);
}

static Value Function_ctor(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t;
    (void)args;
    (void)argc;
    (void)nt;
    return throw_error(vm, E_EVAL, "Code generation from strings is not supported");
}

/* ---- Symbol */
static Value Symbol_ctor(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t;
    if (nt != V_UNDEF) return throw_error(vm, E_TYPE, "Symbol is not a constructor");
    Value d = ARG(0);
    if (d != V_UNDEF) {
        d = to_string(vm, d);
        if (d == V_EXC) return V_EXC;
        d = atom_intern(vm, d);
    }
    Sym *s = (Sym *)gc_alloc(vm, sizeof(Sym), T_SYMBOL, 0);
    s->h.perm = 1;
    s->desc = d;
    return v_mkptr(s);
}

static Value this_symbol(VM *vm, Value t) {
    if (v_issym(t)) return t;
    if (v_iscls(t, OC_PRIM) && v_issym(((ObjPrim *)v_obj(t))->prim)) return ((ObjPrim *)v_obj(t))->prim;
    return throw_error(vm, E_TYPE, "not a symbol");
}

Value symbol_descriptive(VM *vm, Value s) {
    Value d = ((Sym *)v_ptr(s))->desc;
    Value r = str_concat(vm, str_cstr(vm, "Symbol("), d == V_UNDEF ? A.empty : d);
    return str_concat(vm, r, str_cstr(vm, ")"));
}

static Value SymbolProto_toString(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)args;
    (void)argc;
    (void)nt;
    Value s = this_symbol(vm, t);
    if (s == V_EXC) return V_EXC;
    return symbol_descriptive(vm, s);
}

static Value SymbolProto_description(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)args;
    (void)argc;
    (void)nt;
    Value s = this_symbol(vm, t);
    if (s == V_EXC) return V_EXC;
    return ((Sym *)v_ptr(s))->desc;
}

static Value make_symbol(VM *vm, const char *desc) {
    Sym *s = (Sym *)gc_alloc(vm, sizeof(Sym), T_SYMBOL, 0);
    s->h.perm = 1;
    s->desc = str_ascii_atom(vm, desc);
    return v_mkptr(s);
}

/* ---- Error */
static const char *const error_names[] = {"Error", "TypeError", "RangeError", "ReferenceError", "SyntaxError", "EvalError", "URIError"};

static Value Error_ctor(VM *vm, Value t, Value *args, int argc, Value newt) {
    (void)t;
    ObjNative *self = (ObjNative *)v_obj(g_callee);
    int kind = (int)v_num(self->data[0]);
    Obj *proto = ctor_proto_from(vm, newt == V_UNDEF ? g_callee : newt, vm->error_protos[kind]);
    if (!proto) return V_EXC;
    Obj *e = obj_new(vm, proto, OC_ERROR, sizeof(Obj));
    Value ev = v_mkptr(e);
    vm_root(vm, &ev, 1);
    if (ARG(0) != V_UNDEF) {
        Value m = to_string(vm, args[0]);
        if (m == V_EXC) {
            vm_unroot(vm, 1);
            return V_EXC;
        }
        obj_define(vm, e, A.message, m, A_W | A_C);
    }
    if (v_isobj(ARG(1)) && obj_has(vm, v_obj(args[1]), A.cause)) {
        Value c = prop_get(vm, args[1], A.cause);
        if (c == V_EXC) {
            vm_unroot(vm, 1);
            return V_EXC;
        }
        obj_define(vm, e, A.cause, c, A_W | A_C);
    }
    vm_unroot(vm, 1);
    return ev;
}

static Value ErrorProto_toString(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)args;
    (void)argc;
    (void)nt;
    if (!v_isobj(t)) return throw_error(vm, E_TYPE, "Error.prototype.toString called on non-object");
    Value n = prop_get(vm, t, A.name);
    if (n == V_EXC) return V_EXC;
    n = n == V_UNDEF ? str_cstr(vm, "Error") : to_string(vm, n);
    if (n == V_EXC) return V_EXC;
    vm_root(vm, &n, 1);
    Value m = prop_get(vm, t, A.message);
    if (m != V_EXC) m = m == V_UNDEF ? A.empty : to_string(vm, m);
    vm_unroot(vm, 1);
    if (m == V_EXC) return V_EXC;
    if (!v_str(n)->len) return m;
    if (!v_str(m)->len) return n;
    vm_root(vm, &m, 1);
    Value s = str_concat(vm, n, str_cstr(vm, ": "));
    s = str_concat(vm, s, m);
    vm_unroot(vm, 1);
    return s;
}

static Obj *proto_obj(VM *vm, Obj *parent, int cls, size_t size) { return obj_new(vm, parent, cls, size); }

void builtins_init(VM *vm) {
    vm->object_proto = proto_obj(vm, NULL, OC_PLAIN, sizeof(Obj));
    vm->function_proto = proto_obj(vm, vm->object_proto, OC_PLAIN, sizeof(Obj));
    vm->global = obj_plain(vm);
    vm->lexical = obj_new(vm, NULL, OC_PLAIN, sizeof(Obj));
    vm->array_proto = proto_obj(vm, vm->object_proto, OC_ARRAY, sizeof(ObjArray));
    vm->string_proto = proto_obj(vm, vm->object_proto, OC_PRIM, sizeof(ObjPrim));
    ((ObjPrim *)vm->string_proto)->prim = A.empty;
    vm->number_proto = proto_obj(vm, vm->object_proto, OC_PRIM, sizeof(ObjPrim));
    ((ObjPrim *)vm->number_proto)->prim = v_mknum(0);
    vm->boolean_proto = proto_obj(vm, vm->object_proto, OC_PRIM, sizeof(ObjPrim));
    ((ObjPrim *)vm->boolean_proto)->prim = V_FALSE;
    vm->symbol_proto = proto_obj(vm, vm->object_proto, OC_PLAIN, sizeof(Obj));
    vm->error_proto = proto_obj(vm, vm->object_proto, OC_PLAIN, sizeof(Obj));
    vm->iter_proto = proto_obj(vm, vm->object_proto, OC_PLAIN, sizeof(Obj));
    vm->sym_iterator = make_symbol(vm, "Symbol.iterator");
    vm->sym_async_iterator = make_symbol(vm, "Symbol.asyncIterator");
    vm->sym_has_instance = make_symbol(vm, "Symbol.hasInstance");
    vm->sym_to_primitive = make_symbol(vm, "Symbol.toPrimitive");
    vm->sym_to_string_tag = make_symbol(vm, "Symbol.toStringTag");
    {
        Obj *rs = obj_plain(vm);
        rs->h.perm = 1;
        vm->return_signal = v_mkptr(rs);
    }

    Obj *g = vm->global;
    def_value(vm, g, "globalThis", v_mkptr(g), A_W | A_C);
    def_value(vm, g, "NaN", v_mknum(0.0 / 0.0), 0);
    def_value(vm, g, "Infinity", v_mknum(1.0 / 0.0), 0);
    def_value(vm, g, "undefined", V_UNDEF, 0);

    Value oc = make_ctor(vm, "Object", Object_ctor, 1, vm->object_proto);
    Obj *O = v_obj(oc);
    def_native(vm, O, "keys", Object_keys, 1);
    def_native(vm, O, "values", Object_values, 1);
    def_native(vm, O, "entries", Object_entries, 1);
    def_native(vm, O, "assign", Object_assign, 2);
    def_native(vm, O, "create", Object_create, 2);
    def_native(vm, O, "defineProperty", Object_defineProperty, 3);
    def_native(vm, O, "defineProperties", Object_defineProperties, 2);
    def_native(vm, O, "getPrototypeOf", Object_getPrototypeOf, 1);
    def_native(vm, O, "setPrototypeOf", Object_setPrototypeOf, 2);
    def_native(vm, O, "getOwnPropertyNames", Object_getOwnPropertyNames, 1);
    def_native(vm, O, "getOwnPropertyDescriptor", Object_getOwnPropertyDescriptor, 2);
    def_native(vm, O, "freeze", Object_freeze, 1);
    def_native(vm, O, "isFrozen", Object_isFrozen, 1);
    def_native(vm, O, "fromEntries", Object_fromEntries, 1);
    def_native(vm, O, "is", Object_is, 2);
    Obj *OP = vm->object_proto;
    def_native(vm, OP, "hasOwnProperty", ObjectProto_hasOwnProperty, 1);
    def_native(vm, OP, "propertyIsEnumerable", ObjectProto_propertyIsEnumerable, 1);
    def_native(vm, OP, "isPrototypeOf", ObjectProto_isPrototypeOf, 1);
    def_native(vm, OP, "toString", ObjectProto_toString, 0);
    def_native(vm, OP, "toLocaleString", ObjectProto_toLocaleString, 0);
    def_native(vm, OP, "valueOf", ObjectProto_valueOf, 0);

    make_ctor(vm, "Function", Function_ctor, 1, vm->function_proto);
    Obj *FP = vm->function_proto;
    def_native(vm, FP, "call", Fn_call, 1);
    def_native(vm, FP, "apply", Fn_apply, 2);
    def_native(vm, FP, "bind", Fn_bind, 1);
    def_native(vm, FP, "toString", Fn_toString, 0);

    Value sc = make_ctor(vm, "Symbol", Symbol_ctor, 0, vm->symbol_proto);
    ((ObjNative *)v_obj(sc))->ctor = 0;
    obj_define(vm, v_obj(sc), A.prototype, v_mkptr(vm->symbol_proto), 0);
    def_value(vm, v_obj(sc), "iterator", vm->sym_iterator, 0);
    def_value(vm, v_obj(sc), "asyncIterator", vm->sym_async_iterator, 0);
    def_value(vm, v_obj(sc), "hasInstance", vm->sym_has_instance, 0);
    def_value(vm, v_obj(sc), "toPrimitive", vm->sym_to_primitive, 0);
    def_value(vm, v_obj(sc), "toStringTag", vm->sym_to_string_tag, 0);
    def_native(vm, vm->symbol_proto, "toString", SymbolProto_toString, 0);
    obj_define(vm, vm->symbol_proto, str_ascii_atom(vm, "description"),
               accessor_pair(vm, native_new(vm, SymbolProto_description, "description", 0, 0), V_UNDEF), A_ACC | A_C);

    for (int k = 0; k < 7; k++) {
        Obj *proto = k == 0 ? vm->error_proto : obj_new(vm, vm->error_proto, OC_PLAIN, sizeof(Obj));
        vm->error_protos[k] = proto;
        Value c = make_ctor(vm, error_names[k], Error_ctor, 1, proto);
        ((ObjNative *)v_obj(c))->data[0] = v_mknum(k);
        if (k) obj_set_proto(vm, v_obj(c), vm->error_ctors[0]);
        vm->error_ctors[k] = v_obj(c);
        def_value(vm, proto, "name", str_ascii_atom(vm, error_names[k]), A_W | A_C);
        def_value(vm, proto, "message", A.empty, A_W | A_C);
    }
    def_native(vm, vm->error_proto, "toString", ErrorProto_toString, 0);

    init_number_math(vm);
    init_array(vm);
    init_string(vm);
    init_collections(vm);
    init_promise(vm);
    init_misc(vm);
}

VM *vm_new(void) {
    VM *vm = (VM *)calloc(1, sizeof(VM));
    g_vm = vm;
    vm->stack = (Value *)calloc(STACK_SIZE, sizeof(Value));
    vm->sp = vm->stack;
    vm->exc = V_UNDEF;
    vm->threshold = (size_t)8 << 20;
    vm->ic_enabled = 1;
    vm->microtasks = V_UNDEF;
    vm->unhandled = V_UNDEF;
    vm->promise_ctor = vm->array_ctor = V_UNDEF;
    vm->return_signal = V_UNDEF;
    vm->sym_iterator = vm->sym_async_iterator = vm->sym_has_instance = vm->sym_to_primitive = vm->sym_to_string_tag = V_UNDEF;
    atoms_init(vm);
    keywords_init(vm);
    builtins_init(vm);
    g_shape_baseline = g_shape_count;
    return vm;
}

void vm_free(VM *vm) {
    for (int i = 0; i < vm->nprotos_all; i++) {
        Proto *p = vm->all_protos[i];
        free(p->code);
        free(p->lines);
        free(p->consts);
        free(p->protos);
        free(p->ics);
        free(p->caps);
    }
    free(vm->all_protos);
    gc_free_all(vm);
    atoms_reset();
    shapes_reset();
    free(vm->stack);
    free(vm->roots);
    free(vm->tbuf);
    free(vm);
    g_vm = NULL;
}
