/* Objects, hidden classes and inline caches.

   A shared shape is a node in a transition tree: the root belongs to a
   prototype, and each child adds one key with its attributes. Objects with
   the same shape store the same keys at the same slot indices, so a cached
   (shape -> slot) pair answers a property lookup with one comparison. An
   object that grows past MAX_SHARED properties, or loses a property, moves to
   a private dictionary shape that inline caches never record. */
#include "ms.h"

#define MAX_SHARED 64
Atoms A;
uint32_t g_shape_count, g_shape_baseline;
Shape *g_all_shapes;
static Shape *null_root;

void atoms_init(VM *vm) {
#define X(n)                                                     \
    {                                                            \
        const char *s = #n;                                      \
        char buf[32];                                            \
        size_t l = strlen(s);                                    \
        memcpy(buf, s, l + 1);                                   \
        if (l && buf[l - 1] == '_') buf[l - 1] = 0;              \
        if (!strcmp(s, "zero")) copy_cstr(buf, "0");               \
        if (!strcmp(s, "empty")) copy_cstr(buf, "");               \
        A.n = str_ascii_atom(vm, buf);                           \
    }
#define copy_cstr(d, s) memcpy(d, s, strlen(s) + 1)
    ATOM_LIST(X)
#undef X
#undef copy_cstr
}

static Shape *shape_alloc(void) {
    Shape *s = (Shape *)calloc(1, sizeof(Shape));
    s->id = ++g_shape_count;
    return s;
}

Shape *shape_root(VM *vm, Obj *proto) {
    (void)vm;
    if (!proto) {
        if (!null_root) {
            null_root = shape_alloc();
            null_root->next_all = g_all_shapes;
            g_all_shapes = null_root;
        }
        return null_root;
    }
    if (!proto->child_root) {
        Shape *s = shape_alloc();
        s->proto = proto;
        s->next_all = g_all_shapes;
        g_all_shapes = s;
        proto->child_root = s;
    }
    proto->isproto = 1;
    return proto->child_root;
}

void shapes_reset(void) {
    Shape *s = g_all_shapes;
    while (s) {
        Shape *n = s->next_all;
        free(s->trans);
        free(s->keys);
        free(s->kattr);
        free(s->hidx);
        free(s);
        s = n;
    }
    g_all_shapes = NULL;
    null_root = NULL;
    g_shape_count = 0;
}

static uint32_t key_hash(Value k, uint32_t extra) {
    uint64_t x = (k >> 3) * 0x9E3779B97F4A7C15ULL;
    return (uint32_t)(x >> 32) ^ extra;
}

static void build_index(Shape *s) {
    free(s->hidx);
    s->hidx = NULL;
    s->hcap = 0;
    if (s->count <= 8) return;
    uint32_t cap = 16;
    while (cap < s->count * 2) cap *= 2;
    s->hidx = (int32_t *)calloc(cap, sizeof(int32_t));
    s->hcap = cap;
    for (uint32_t i = 0; i < s->count; i++) {
        uint32_t h = key_hash(s->keys[i], 0) & (cap - 1);
        while (s->hidx[h]) h = (h + 1) & (cap - 1);
        s->hidx[h] = (int32_t)i + 1;
    }
}

static void shape_build(Shape *s) {
    if (s->built || s->dict) return;
    s->keys = (Value *)malloc(sizeof(Value) * (s->count ? s->count : 1));
    s->kattr = (uint8_t *)malloc(s->count ? s->count : 1);
    uint32_t i = s->count;
    for (Shape *p = s; p->parent; p = p->parent) {
        i--;
        s->keys[i] = p->key;
        s->kattr[i] = p->attrs;
    }
    build_index(s);
    s->built = 1;
}

int shape_lookup(Shape *s, Value key) {
    if (!s->count) return -1;
    if (!s->built && !s->dict) {
        if (s->key == key) return (int)s->count - 1; /* most recent key: cheap path */
        shape_build(s);
    }
    if (s->hidx) {
        uint32_t h = key_hash(key, 0) & (s->hcap - 1);
        while (s->hidx[h]) {
            int32_t i = s->hidx[h] - 1;
            if (s->keys[i] == key) return i;
            h = (h + 1) & (s->hcap - 1);
        }
        return -1;
    }
    for (uint32_t i = 0; i < s->count; i++)
        if (s->keys[i] == key) return (int)i;
    return -1;
}

static uint8_t shape_attr(Shape *s, int i) {
    if (!s->built && !s->dict && (uint32_t)i == s->count - 1) return s->attrs;
    shape_build(s);
    return s->kattr[i];
}

static Shape *shape_transition(Shape *s, Value key, uint8_t attrs) {
    if (s->ctrans) {
        uint32_t h = key_hash(key, attrs) & (s->ctrans - 1);
        while (s->trans[h]) {
            if (s->trans[h]->key == key && s->trans[h]->attrs == attrs) return s->trans[h];
            h = (h + 1) & (s->ctrans - 1);
        }
    }
    Shape *c = shape_alloc();
    c->parent = s;
    c->key = key;
    c->attrs = attrs;
    c->count = s->count + 1;
    c->proto = s->proto;
    c->next_all = g_all_shapes;
    g_all_shapes = c;
    if ((s->ntrans + 1) * 2 > s->ctrans) {
        uint32_t nc = s->ctrans ? s->ctrans * 2 : 4;
        Shape **nt = (Shape **)calloc(nc, sizeof(Shape *));
        for (uint32_t i = 0; i < s->ctrans; i++)
            if (s->trans[i]) {
                uint32_t h = key_hash(s->trans[i]->key, s->trans[i]->attrs) & (nc - 1);
                while (nt[h]) h = (h + 1) & (nc - 1);
                nt[h] = s->trans[i];
            }
        free(s->trans);
        s->trans = nt;
        s->ctrans = nc;
    }
    uint32_t h = key_hash(key, attrs) & (s->ctrans - 1);
    while (s->trans[h]) h = (h + 1) & (s->ctrans - 1);
    s->trans[h] = c;
    s->ntrans++;
    return c;
}

static void to_dict(Obj *o) {
    Shape *s = o->shape;
    if (s->dict) return;
    shape_build(s);
    Shape *d = (Shape *)calloc(1, sizeof(Shape));
    d->id = ++g_shape_count;
    d->dict = 1;
    d->proto = o->proto;
    d->count = s->count;
    d->kcap = s->count + 4;
    d->keys = (Value *)malloc(sizeof(Value) * d->kcap);
    d->kattr = (uint8_t *)malloc(d->kcap);
    if (s->count) {
        memcpy(d->keys, s->keys, sizeof(Value) * s->count);
        memcpy(d->kattr, s->kattr, s->count);
    }
    build_index(d);
    o->shape = d;
}

static void ensure_slots(Obj *o, uint32_t n) {
    if (n <= o->scap) return;
    uint32_t nc = o->scap ? o->scap * 2 : 4;
    while (nc < n) nc *= 2;
    o->slots = (Value *)realloc(o->slots, sizeof(Value) * nc);
    o->scap = nc;
}

static void touched(VM *vm, Obj *o) {
    if (o->isproto) vm->proto_epoch++;
}

/* Append a new own property. The key must not already exist. */
static void obj_add(VM *vm, Obj *o, Value key, Value v, uint8_t attrs) {
    touched(vm, o);
    if (!o->shape->dict && o->shape->count >= MAX_SHARED) to_dict(o);
    Shape *s = o->shape;
    if (s->dict) {
        if (s->count == s->kcap) {
            s->kcap = s->kcap * 2 + 4;
            s->keys = (Value *)realloc(s->keys, sizeof(Value) * s->kcap);
            s->kattr = (uint8_t *)realloc(s->kattr, s->kcap);
        }
        s->keys[s->count] = key;
        s->kattr[s->count] = attrs;
        s->count++;
        if (s->count > 8 && (!s->hidx || s->count * 2 > s->hcap)) build_index(s);
        else if (s->hidx) {
            uint32_t h = key_hash(key, 0) & (s->hcap - 1);
            while (s->hidx[h]) h = (h + 1) & (s->hcap - 1);
            s->hidx[h] = (int32_t)s->count;
        }
    } else {
        o->shape = shape_transition(s, key, attrs);
    }
    ensure_slots(o, o->shape->count);
    o->slots[o->shape->count - 1] = v;
}

Obj *obj_new(VM *vm, Obj *proto, int cls, size_t size) {
    Obj *o = (Obj *)gc_alloc(vm, size, T_OBJECT, cls);
    o->proto = proto;
    o->shape = shape_root(vm, proto);
    o->ext = 1;
    return o;
}

Obj *obj_plain(VM *vm) { return obj_new(vm, vm->object_proto, OC_PLAIN, sizeof(Obj)); }

ObjArray *arr_new(VM *vm, uint32_t cap) {
    ObjArray *a = (ObjArray *)obj_new(vm, vm->array_proto, OC_ARRAY, sizeof(ObjArray));
    if (cap) {
        a->el = (Value *)malloc(sizeof(Value) * cap);
        a->cap = cap;
    }
    return a;
}

static void arr_reserve(ObjArray *a, uint32_t n) {
    if (n <= a->cap) return;
    uint32_t nc = a->cap ? a->cap * 2 : 8;
    while (nc < n) nc *= 2;
    a->el = (Value *)realloc(a->el, sizeof(Value) * nc);
    a->cap = nc;
}

void arr_push(VM *vm, ObjArray *a, Value v) {
    (void)vm;
    arr_reserve(a, a->len + 1);
    a->el[a->len++] = v;
}

void arr_setlen(VM *vm, ObjArray *a, uint32_t len) {
    (void)vm;
    if (len > a->len) {
        arr_reserve(a, len);
        for (uint32_t i = a->len; i < len; i++) a->el[i] = V_HOLE;
    }
    a->len = len;
}

Value accessor_pair(VM *vm, Value getter, Value setter) {
    ObjArray *p = (ObjArray *)obj_new(vm, NULL, OC_ARRAY, sizeof(ObjArray));
    p->el = (Value *)malloc(sizeof(Value) * 2);
    p->cap = 2;
    p->len = 2;
    p->el[0] = getter;
    p->el[1] = setter;
    return v_mkptr(p);
}

Value to_property_key(VM *vm, Value v) {
    if (v_issym(v)) return v;
    if (v_isstr(v)) return atom_intern(vm, v);
    if (v_isnum(v)) {
        double d = v_num(v);
        if (d >= 0 && d < 4294967295.0 && d == (double)(uint32_t)d) return index_key(vm, (uint32_t)d);
    }
    Value p = to_primitive(vm, v, 2);
    if (p == V_EXC) return V_EXC;
    if (v_issym(p)) return p;
    Value s = to_string(vm, p);
    if (s == V_EXC) return V_EXC;
    return atom_intern(vm, s);
}

int obj_get_own(VM *vm, Obj *o, Value key, Value *out, int *attrs) {
    (void)vm;
    if (o->h.cls == OC_ARRAY || o->h.cls == OC_ARGS) {
        int ok;
        uint32_t i = key_index(key, &ok);
        ObjArray *a = (ObjArray *)o;
        if (ok) {
            if (i < a->len && a->el[i] != V_HOLE) {
                *out = a->el[i];
                if (attrs) *attrs = A_DEFAULT;
                return 1;
            }
            return 0;
        }
        if (key == A.length && o->h.cls == OC_ARRAY) {
            *out = v_mknum(a->len);
            if (attrs) *attrs = A_W;
            return 1;
        }
    } else if (o->h.cls == OC_PRIM && v_isstr(((ObjPrim *)o)->prim)) {
        Str *s = v_str(((ObjPrim *)o)->prim);
        int ok;
        uint32_t i = key_index(key, &ok);
        if (ok && i < s->len) {
            *out = v_mkptr(str_new(vm, s->c + i, 1));
            if (attrs) *attrs = A_E;
            return 1;
        }
        if (key == A.length) {
            *out = v_mknum(s->len);
            if (attrs) *attrs = 0;
            return 1;
        }
    }
    int i = shape_lookup(o->shape, key);
    if (i >= 0) {
        *out = o->slots[i];
        if (attrs) *attrs = shape_attr(o->shape, i);
        return 1;
    }
    if (o->h.cls == OC_FUNC || o->h.cls == OC_NATIVE || o->h.cls == OC_BOUND) {
        if (key == A.name) {
            *out = fn_name(vm, o);
            if (attrs) *attrs = A_C;
            return 1;
        }
        if (key == A.length) {
            int n = 0;
            if (o->h.cls == OC_FUNC) n = ((ObjFunc *)o)->fp->arity;
            else if (o->h.cls == OC_NATIVE) n = ((ObjNative *)o)->arity;
            *out = v_mknum(n);
            if (attrs) *attrs = A_C;
            return 1;
        }
    }
    return 0;
}

Value prop_get_recv(VM *vm, Obj *o, Value key, Value recv) {
    while (o) {
        Value v;
        int at;
        if (obj_get_own(vm, o, key, &v, &at)) {
            if (at & A_ACC) {
                Value g = ((ObjArray *)v_obj(v))->el[0];
                if (g == V_UNDEF) return V_UNDEF;
                return vm_call(vm, g, recv, NULL, 0);
            }
            return v;
        }
        o = o->proto;
    }
    return V_UNDEF;
}

static Obj *proto_of_prim(VM *vm, Value v) {
    if (v_isstr(v)) return vm->string_proto;
    if (v_isnum(v)) return vm->number_proto;
    if (v == V_TRUE || v == V_FALSE) return vm->boolean_proto;
    if (v_issym(v)) return vm->symbol_proto;
    return NULL;
}

Value symbol_descriptive(VM *vm, Value s);

static Value nullish_error(VM *vm, Value objv, Value key, int set) {
    Value ks = v_issym(key) ? symbol_descriptive(vm, key) : key; /* reading 'Symbol(Symbol.iterator)' */
    char *k = str_to_utf8(v_str(ks), NULL);
    Value r = throw_error(vm, E_TYPE, "Cannot %s properties of %s (%s '%s')", set ? "set" : "read",
                          objv == V_NULL ? "null" : "undefined", set ? "setting" : "reading", k);
    free(k);
    return r;
}

Value prop_get(VM *vm, Value objv, Value key) {
    if (v_isobj(objv)) return prop_get_recv(vm, v_obj(objv), key, objv);
    if (v_isnullish(objv)) return nullish_error(vm, objv, key, 0);
    if (v_isstr(objv)) {
        Str *s = v_str(objv);
        if (key == A.length) return v_mknum(s->len);
        int ok;
        uint32_t i = key_index(key, &ok);
        if (ok) return i < s->len ? v_mkptr(str_new(vm, s->c + i, 1)) : V_UNDEF;
    }
    return prop_get_recv(vm, proto_of_prim(vm, objv), key, objv);
}

int obj_define(VM *vm, Obj *o, Value key, Value v, int attrs) {
    if (o->h.cls == OC_ARRAY && !(attrs & A_ACC)) {
        int ok;
        uint32_t i = key_index(key, &ok);
        ObjArray *a = (ObjArray *)o;
        if (ok) {
            if (i >= a->len) {
                if (i > a->len + (1u << 24)) {
                    throw_error(vm, E_RANGE, "array index too sparse for this engine");
                    return 0;
                }
                arr_setlen(vm, a, i + 1);
            }
            a->el[i] = v;
            return 1;
        }
        if (key == A.length) {
            double d;
            if (!to_number(vm, v, &d)) return 0;
            if (d < 0 || d != (double)(uint32_t)d) {
                throw_error(vm, E_RANGE, "Invalid array length");
                return 0;
            }
            arr_setlen(vm, a, (uint32_t)d);
            return 1;
        }
    }
    int i = shape_lookup(o->shape, key);
    if (i >= 0) {
        if (shape_attr(o->shape, i) != attrs) {
            to_dict(o);
            o->shape->kattr[i] = (uint8_t)attrs;
            touched(vm, o);
        }
        o->slots[i] = v;
        return 1;
    }
    obj_add(vm, o, key, v, (uint8_t)attrs);
    return 1;
}

int obj_delete(VM *vm, Obj *o, Value key) {
    if (o->h.cls == OC_ARRAY) {
        int ok;
        uint32_t i = key_index(key, &ok);
        ObjArray *a = (ObjArray *)o;
        if (ok) {
            if (i < a->len) a->el[i] = V_HOLE;
            return 1;
        }
        if (key == A.length) return 0;
    }
    int i = shape_lookup(o->shape, key);
    if (i < 0) return 1;
    if (!(shape_attr(o->shape, i) & A_C)) return 0;
    to_dict(o);
    touched(vm, o);
    Shape *s = o->shape;
    for (uint32_t j = (uint32_t)i; j + 1 < s->count; j++) {
        s->keys[j] = s->keys[j + 1];
        s->kattr[j] = s->kattr[j + 1];
        o->slots[j] = o->slots[j + 1];
    }
    s->count--;
    build_index(s);
    return 1;
}

int obj_has(VM *vm, Obj *o, Value key) {
    while (o) {
        Value v;
        if (obj_get_own(vm, o, key, &v, NULL)) return 1;
        o = o->proto;
    }
    return 0;
}

void obj_set_proto(VM *vm, Obj *o, Obj *proto) {
    if (o->proto == proto) return;
    touched(vm, o);
    o->proto = proto;
    if (o->shape->dict) {
        o->shape->proto = proto;
        return;
    }
    Shape *old = o->shape;
    shape_build(old);
    Shape *s = shape_root(vm, proto);
    for (uint32_t i = 0; i < old->count; i++) s = shape_transition(s, old->keys[i], old->kattr[i]);
    o->shape = s;
}

int prop_set(VM *vm, Value objv, Value key, Value v) {
    if (!v_isobj(objv)) {
        if (v_isnullish(objv)) {
            nullish_error(vm, objv, key, 1);
            return 0;
        }
        return 1; /* sloppy-mode writes to primitives are ignored */
    }
    Obj *o = v_obj(objv);
    if (o->h.cls == OC_ARRAY) {
        int ok;
        uint32_t i = key_index(key, &ok);
        ObjArray *a = (ObjArray *)o;
        if (ok && i < a->len && a->el[i] != V_HOLE) {
            a->el[i] = v;
            return 1;
        }
        if (key == A.length) return obj_define(vm, o, key, v, A_W);
    }
    int i = shape_lookup(o->shape, key);
    if (i >= 0) {
        uint8_t at = shape_attr(o->shape, i);
        if (at & A_ACC) {
            Value s = ((ObjArray *)v_obj(o->slots[i]))->el[1];
            if (s == V_UNDEF) return 1;
            Value arg = v;
            return vm_call(vm, s, objv, &arg, 1) != V_EXC;
        }
        if (at & A_W) o->slots[i] = v;
        return 1;
    }
    for (Obj *p = o->proto; p; p = p->proto) {
        int j = shape_lookup(p->shape, key);
        if (j >= 0) {
            uint8_t at = shape_attr(p->shape, j);
            if (at & A_ACC) {
                Value s = ((ObjArray *)v_obj(p->slots[j]))->el[1];
                if (s == V_UNDEF) return 1;
                Value arg = v;
                return vm_call(vm, s, objv, &arg, 1) != V_EXC;
            }
            if (!(at & A_W)) return 1;
            break;
        }
    }
    if (!o->ext) return 1;
    return obj_define(vm, o, key, v, A_DEFAULT);
}

/* ---- own keys, in ECMAScript order: integer keys ascending, then strings
   in insertion order, then symbols in insertion order. */
static int cmp_u32(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

static void isort_u32(uint32_t *v, uint32_t n) {
    for (uint32_t i = 1; i < n; i++) {
        uint32_t x = v[i];
        uint32_t j = i;
        while (j > 0 && cmp_u32(&v[j - 1], &x) > 0) {
            v[j] = v[j - 1];
            j--;
        }
        v[j] = x;
    }
}

Value obj_own_keys(VM *vm, Obj *o, int only_enum, int with_symbols) {
    ObjArray *out = arr_new(vm, 0);
    if (o->h.cls == OC_ARRAY || o->h.cls == OC_ARGS) {
        ObjArray *a = (ObjArray *)o;
        for (uint32_t i = 0; i < a->len; i++)
            if (a->el[i] != V_HOLE) arr_push(vm, out, index_key(vm, i));
    } else if (o->h.cls == OC_PRIM && v_isstr(((ObjPrim *)o)->prim)) {
        for (uint32_t i = 0; i < v_str(((ObjPrim *)o)->prim)->len; i++) arr_push(vm, out, index_key(vm, i));
    }
    Shape *s = o->shape;
    shape_build(s);
    uint32_t *ints = (uint32_t *)malloc(sizeof(uint32_t) * (s->count + 1));
    uint32_t ni = 0;
    for (uint32_t i = 0; i < s->count; i++) {
        uint32_t ix;
        if (only_enum && !(s->kattr[i] & A_E)) continue;
        if (v_isstr(s->keys[i]) && str_is_index(v_str(s->keys[i]), &ix)) ints[ni++] = ix;
    }
    isort_u32(ints, ni);
    for (uint32_t i = 0; i < ni; i++) arr_push(vm, out, index_key(vm, ints[i]));
    free(ints);
    for (int pass = 0; pass < 2; pass++)
        for (uint32_t i = 0; i < s->count; i++) {
            uint32_t ix;
            Value k = s->keys[i];
            if (only_enum && !(s->kattr[i] & A_E)) continue;
            if (pass == 0 && v_isstr(k) && !str_is_index(v_str(k), &ix)) arr_push(vm, out, k);
            if (pass == 1 && with_symbols && v_issym(k)) arr_push(vm, out, k);
        }
    return v_mkptr(out);
}

/* ---- inline caches */
static uint32_t ic_uncacheable;

Value get_by_ic(VM *vm, Value objv, Value key, IC *ic) {
    if (!v_isobj(objv) || !vm->ic_enabled) {
        ic_uncacheable++;
        return prop_get(vm, objv, key);
    }
    Obj *o = v_obj(objv);
    Shape *s = o->shape;
    for (int i = 0; i < ic->n; i++) {
        ICEnt *e = &ic->e[i];
        if (e->shape != s) continue;
        if (!e->holder) {
            ic->hits++;
            return o->slots[e->slot];
        }
        if (e->epoch == vm->proto_epoch) {
            ic->hits++;
            return e->holder->slots[e->slot];
        }
    }
    ic->misses++;
    if (s->dict || ic->mega || (o->h.cls == OC_ARRAY && key == A.length)) return prop_get(vm, objv, key);
    Obj *h = o;
    int depth = 0;
    while (h) {
        if (h->h.cls != OC_PLAIN && h->h.cls != OC_FUNC && h->h.cls != OC_ARRAY && h->h.cls != OC_ERROR) break;
        if (h->shape->dict) break;
        int i = shape_lookup(h->shape, key);
        if (i >= 0) {
            if (shape_attr(h->shape, i) & A_ACC) break;
            if (h->h.cls == OC_ARRAY && (key == A.length)) break;
            int slot = -1;
            for (int j = 0; j < ic->n; j++)
                if (ic->e[j].shape == s) slot = j;
            if (slot < 0) {
                if (ic->n == IC_WAYS) {
                    ic->mega = 1;
                    break;
                }
                slot = ic->n++;
            }
            ICEnt *e = &ic->e[slot];
            e->shape = s;
            e->holder = depth ? h : NULL;
            e->slot = (uint32_t)i;
            e->epoch = vm->proto_epoch;
            e->to = NULL;
            return h->slots[i];
        }
        if ((h->h.cls == OC_FUNC) && (key == A.name || key == A.length)) break;
        h = h->proto;
        depth++;
    }
    return prop_get(vm, objv, key);
}

int set_by_ic(VM *vm, Value objv, Value key, Value v, IC *ic) {
    if (!v_isobj(objv) || !vm->ic_enabled) {
        ic_uncacheable++;
        return prop_set(vm, objv, key, v);
    }
    Obj *o = v_obj(objv);
    Shape *s = o->shape;
    for (int i = 0; i < ic->n; i++) {
        ICEnt *e = &ic->e[i];
        if (e->shape != s) continue;
        if (!e->to) {
            ic->hits++;
            o->slots[e->slot] = v;
            return 1;
        }
        if (e->epoch == vm->proto_epoch && o->ext) {
            ic->hits++;
            touched(vm, o);
            ensure_slots(o, e->to->count);
            o->shape = e->to;
            o->slots[e->slot] = v;
            return 1;
        }
    }
    ic->misses++;
    if (s->dict || ic->mega || o->h.cls == OC_ARRAY || o->h.cls == OC_ARGS) return prop_set(vm, objv, key, v);
    int i = shape_lookup(s, key);
    Shape *to = NULL;
    if (i >= 0) {
        if (shape_attr(s, i) != A_DEFAULT) return prop_set(vm, objv, key, v);
    } else {
        /* adding: only cache when no prototype has the key */
        for (Obj *p = o->proto; p; p = p->proto)
            if (obj_has(vm, p, key)) return prop_set(vm, objv, key, v);
        if (s->count >= MAX_SHARED || !o->ext) return prop_set(vm, objv, key, v);
    }
    if (!prop_set(vm, objv, key, v)) return 0;
    if (o->shape->dict) return 1;
    if (i < 0) {
        to = o->shape;
        i = (int)to->count - 1;
    }
    int slot = -1;
    for (int j = 0; j < ic->n; j++)
        if (ic->e[j].shape == s) slot = j;
    if (slot < 0) {
        if (ic->n == IC_WAYS) {
            ic->mega = 1;
            return 1;
        }
        slot = ic->n++;
    }
    ICEnt *e = &ic->e[slot];
    e->shape = s;
    e->holder = NULL;
    e->to = to;
    e->slot = (uint32_t)i;
    e->epoch = vm->proto_epoch;
    return 1;
}

void ic_report(VM *vm, Buf *out) {
    Buf b = {0};
    uint64_t hits = 0, misses = 0;
    int mono = 0, poly = 0, mega = 0, unused = 0;
    buf_puts(&b, "inline caches (site: property, state, hits/misses)\n");
    for (int pi = 0; pi < vm->nprotos_all; pi++) {
        Proto *p = vm->all_protos[pi];
        for (int i = 0; i < p->nics; i++) {
            IC *ic = &p->ics[i];
            hits += ic->hits;
            misses += ic->misses;
            const char *st = ic->mega ? "megamorphic" : ic->n > 1 ? "polymorphic" : ic->n == 1 ? "monomorphic" : "uninitialised";
            if (ic->mega) mega++;
            else if (ic->n > 1) poly++;
            else if (ic->n == 1) mono++;
            else unused++;
            if (!ic->hits && !ic->misses) continue;
            char *nm = v_isstr(ic->name) ? str_to_utf8(v_str(ic->name), NULL) : NULL;
            buf_printf(&b, "  line %u: .%s  %s  %u/%u\n", ic->line, nm ? nm : "?", st, ic->hits, ic->misses);
            free(nm);
        }
    }
    uint64_t tot = hits + misses;
    unsigned pct10 = tot ? (unsigned)((hits * 1000 + tot / 2) / tot) : 0;
    buf_printf(&b, "sites: %d monomorphic, %d polymorphic, %d megamorphic, %d never run\n", mono, poly, mega, unused);
    buf_printf(&b, "lookups: %lu hits, %lu misses, hit rate %u.%u%%; %u lookups on primitives bypass the caches\n",
               (unsigned long)hits, (unsigned long)misses, pct10 / 10, pct10 % 10, ic_uncacheable);
    buf_printf(&b, "shapes created: %u (%u by the program)\n", g_shape_count, g_shape_count - g_shape_baseline);
    buf_put(out, b.p, b.n);
    free(b.p);
}
