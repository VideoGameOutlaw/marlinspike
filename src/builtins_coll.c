/* Map, Set, Promise with its microtask queue, JSON, Reflect. */
#include "ms.h"

#define ARG(i) ((i) < argc ? args[(i)] : V_UNDEF)
extern Value g_callee;
Value collection_iterator(VM *vm, Value m, int set, int sel);

/* ---- insertion-ordered hash table, keys compared with SameValueZero */
static uint32_t val_hash(Value k) {
    if (v_isnum(k)) {
        double d = v_num(k);
        if (d == 0) d = 0;
        if (d != d) return 0x7FF8;
        uint64_t b;
        memcpy(&b, &d, 8);
        return (uint32_t)(b ^ (b >> 29) ^ (b >> 47));
    }
    if (v_isstr(k)) return str_hash(v_str(k));
    uint64_t x = k * 0x9E3779B97F4A7C15ULL;
    return (uint32_t)(x >> 32);
}

static void rebuild(ObjMap *m, uint32_t nb) {
    free(m->buckets);
    m->nb = nb;
    m->buckets = (int32_t *)malloc(sizeof(int32_t) * nb);
    for (uint32_t i = 0; i < nb; i++) m->buckets[i] = -1;
    for (uint32_t i = 0; i < m->n; i++) {
        if (!m->e[i].live) continue;
        uint32_t h = val_hash(m->e[i].k) & (nb - 1);
        m->e[i].next = m->buckets[h];
        m->buckets[h] = (int32_t)i;
    }
}

int map_find(ObjMap *m, Value k) {
    if (!m->nb) return -1;
    for (int32_t i = m->buckets[val_hash(k) & (m->nb - 1)]; i >= 0; i = m->e[i].next)
        if (m->e[i].live && same_value_zero(m->e[i].k, k)) return i;
    return -1;
}

void map_set(VM *vm, ObjMap *m, Value k, Value v) {
    (void)vm;
    int i = map_find(m, k);
    if (i >= 0) {
        m->e[i].v = v;
        return;
    }
    if (v_isnum(k) && v_num(k) == 0) k = v_mknum(0);
    if (m->n == m->cap) {
        m->cap = m->cap ? m->cap * 2 : 8;
        m->e = (MapEnt *)realloc(m->e, sizeof(MapEnt) * m->cap);
    }
    MapEnt *e = &m->e[m->n];
    e->k = k;
    e->v = v;
    e->live = 1;
    m->n++;
    m->live++;
    if (m->n > m->nb) rebuild(m, m->nb ? m->nb * 2 : 8);
    else {
        uint32_t h = val_hash(k) & (m->nb - 1);
        e->next = m->buckets[h];
        m->buckets[h] = (int32_t)(m->n - 1);
    }
}

static ObjMap *this_map(VM *vm, Value t, int cls, const char *m) {
    if (!v_iscls(t, cls)) {
        throw_error(vm, E_TYPE, "Method %s.prototype.%s called on incompatible receiver", cls == OC_MAP ? "Map" : "Set", m);
        return NULL;
    }
    return (ObjMap *)v_obj(t);
}

static Value coll_ctor(VM *vm, Value *args, int argc, Value newt, int set) {
    if (newt == V_UNDEF) return throw_error(vm, E_TYPE, "Constructor %s requires 'new'", set ? "Set" : "Map");
    Obj *proto = ctor_proto_from(vm, newt, set ? vm->set_proto : vm->map_proto);
    if (!proto) return V_EXC;
    Value mv = v_mkptr(obj_new(vm, proto, set ? OC_SET : OC_MAP, sizeof(ObjMap)));
    if (v_isnullish(ARG(0))) return mv;
    vm_root(vm, &mv, 1);
    Value items = array_from_iterable(vm, args[0]);
    if (items == V_EXC) {
        vm_unroot(vm, 1);
        return V_EXC;
    }
    vm_root(vm, &items, 1);
    ObjArray *a = (ObjArray *)v_obj(items);
    for (uint32_t i = 0; i < a->len; i++) {
        if (set) {
            map_set(vm, (ObjMap *)v_obj(mv), a->el[i], a->el[i]);
            continue;
        }
        Value e = a->el[i];
        if (!v_isobj(e)) {
            vm_unroot(vm, 2);
            return throw_error(vm, E_TYPE, "Iterator value is not an entry object");
        }
        Value k = prop_get(vm, e, A.zero);
        if (k == V_EXC) break;
        vm_root(vm, &k, 1);
        Value v = prop_get(vm, e, index_key(vm, 1));
        vm_unroot(vm, 1);
        if (v == V_EXC) {
            vm_unroot(vm, 2);
            return V_EXC;
        }
        map_set(vm, (ObjMap *)v_obj(mv), k, v);
    }
    vm_unroot(vm, 2);
    return mv;
}
static Value Map_ctor(VM *vm, Value t, Value *args, int argc, Value nt) { (void)t; return coll_ctor(vm, args, argc, nt, 0); }
static Value Set_ctor(VM *vm, Value t, Value *args, int argc, Value nt) { (void)t; return coll_ctor(vm, args, argc, nt, 1); }

#define MAPM(name, cls, body)                                                       \
    static Value name(VM *vm, Value t, Value *args, int argc, Value nt) {          \
        (void)nt;                                                                   \
        (void)args;                                                                 \
        (void)argc;                                                                 \
        ObjMap *m = this_map(vm, t, cls, #name);                                    \
        if (!m) return V_EXC;                                                       \
        body                                                                        \
    }
MAPM(Map_get, OC_MAP, { int i = map_find(m, ARG(0)); return i >= 0 ? m->e[i].v : V_UNDEF; })
MAPM(Map_set, OC_MAP, { map_set(vm, m, ARG(0), ARG(1)); return t; })
MAPM(Map_has, OC_MAP, { return v_bool(map_find(m, ARG(0)) >= 0); })
MAPM(Set_has, OC_SET, { return v_bool(map_find(m, ARG(0)) >= 0); })
MAPM(Set_add, OC_SET, { map_set(vm, m, ARG(0), ARG(0)); return t; })
static Value coll_delete(VM *vm, Value t, Value *args, int argc, int cls) {
    ObjMap *m = this_map(vm, t, cls, "delete");
    if (!m) return V_EXC;
    int i = map_find(m, ARG(0));
    if (i < 0) return V_FALSE;
    m->e[i].live = 0;
    m->e[i].k = m->e[i].v = V_UNDEF;
    m->live--;
    return V_TRUE;
}
static Value Map_delete(VM *vm, Value t, Value *a, int c, Value nt) { (void)nt; return coll_delete(vm, t, a, c, OC_MAP); }
static Value Set_delete(VM *vm, Value t, Value *a, int c, Value nt) { (void)nt; return coll_delete(vm, t, a, c, OC_SET); }
static Value coll_clear(VM *vm, Value t, int cls) {
    ObjMap *m = this_map(vm, t, cls, "clear");
    if (!m) return V_EXC;
    for (uint32_t i = 0; i < m->n; i++) {
        m->e[i].live = 0;
        m->e[i].k = m->e[i].v = V_UNDEF;
    }
    m->live = 0;
    for (uint32_t i = 0; i < m->nb; i++) m->buckets[i] = -1;
    return V_UNDEF;
}
static Value Map_clear(VM *vm, Value t, Value *a, int c, Value nt) { (void)a; (void)c; (void)nt; return coll_clear(vm, t, OC_MAP); }
static Value Set_clear(VM *vm, Value t, Value *a, int c, Value nt) { (void)a; (void)c; (void)nt; return coll_clear(vm, t, OC_SET); }
static Value coll_size(VM *vm, Value t, int cls) {
    ObjMap *m = this_map(vm, t, cls, "size");
    return m ? v_mknum(m->live) : V_EXC;
}
static Value Map_size(VM *vm, Value t, Value *a, int c, Value nt) { (void)a; (void)c; (void)nt; return coll_size(vm, t, OC_MAP); }
static Value Set_size(VM *vm, Value t, Value *a, int c, Value nt) { (void)a; (void)c; (void)nt; return coll_size(vm, t, OC_SET); }
static Value coll_forEach(VM *vm, Value t, Value *args, int argc, int cls) {
    ObjMap *m = this_map(vm, t, cls, "forEach");
    if (!m) return V_EXC;
    Value fn = ARG(0);
    if (!is_callable(fn)) return throw_error(vm, E_TYPE, "%s is not a function", "callback");
    for (uint32_t i = 0; i < m->n; i++) {
        if (!m->e[i].live) continue;
        Value cargs[3] = {m->e[i].v, m->e[i].k, t};
        if (vm_call(vm, fn, ARG(1), cargs, 3) == V_EXC) return V_EXC;
    }
    return V_UNDEF;
}
static Value Map_forEach(VM *vm, Value t, Value *a, int c, Value nt) { (void)nt; return coll_forEach(vm, t, a, c, OC_MAP); }
static Value Set_forEach(VM *vm, Value t, Value *a, int c, Value nt) { (void)nt; return coll_forEach(vm, t, a, c, OC_SET); }
#define ITERM(name, cls, sel)                                                    \
    static Value name(VM *vm, Value t, Value *a, int c, Value nt) {             \
        (void)a;                                                                 \
        (void)c;                                                                 \
        (void)nt;                                                                \
        if (!this_map(vm, t, cls, #name)) return V_EXC;                          \
        return collection_iterator(vm, t, cls == OC_SET, sel);                   \
    }
ITERM(Map_keys, OC_MAP, 0)
ITERM(Map_values, OC_MAP, 1)
ITERM(Map_entries, OC_MAP, 2)
ITERM(Set_values, OC_SET, 1)
ITERM(Set_entries, OC_SET, 2)

/* ---- Promise */
static void enqueue(VM *vm, Value a, Value b, Value c, Value d) {
    vm_root(vm, &a, 1);
    vm_root(vm, &b, 1);
    vm_root(vm, &c, 1);
    vm_root(vm, &d, 1);
    if (vm->microtasks == V_UNDEF) vm->microtasks = v_mkptr(arr_new(vm, 0));
    ObjArray *job = arr_new(vm, 4);
    job->el[0] = a;
    job->el[1] = b;
    job->el[2] = c;
    job->el[3] = d;
    job->len = 4;
    arr_push(vm, (ObjArray *)v_obj(vm->microtasks), v_mkptr(job));
    vm_unroot(vm, 4);
}

Value promise_new(VM *vm) {
    ObjPromise *p = (ObjPromise *)obj_new(vm, vm->promise_proto, OC_PROMISE, sizeof(ObjPromise));
    p->state = PR_PENDING;
    p->result = V_UNDEF;
    p->reactions = V_UNDEF;
    return v_mkptr(p);
}

static void settle(VM *vm, Value pv, int state, Value v) {
    ObjPromise *p = (ObjPromise *)v_obj(pv);
    if (p->state != PR_PENDING) return;
    p->state = state;
    p->result = v;
    Value rs = p->reactions;
    p->reactions = V_UNDEF;
    if (rs != V_UNDEF) {
        vm_root(vm, &rs, 1);
        ObjArray *a = (ObjArray *)v_obj(rs);
        for (uint32_t i = 0; i + 2 < a->len; i += 3)
            enqueue(vm, v_mknum(0), a->el[i + (state == PR_REJECTED)], v, a->el[i + 2]);
        vm_unroot(vm, 1);
    } else if (state == PR_REJECTED && !p->handled) {
        vm_root(vm, &pv, 1);
        if (vm->unhandled == V_UNDEF) vm->unhandled = v_mkptr(arr_new(vm, 0));
        arr_push(vm, (ObjArray *)v_obj(vm->unhandled), pv);
        vm_unroot(vm, 1);
    }
}

void promise_reject_with(VM *vm, Value p, Value v) { settle(vm, p, PR_REJECTED, v); }

static Value resolve_fn(VM *vm, Value t, Value *args, int argc, Value nt);
static Value reject_fn(VM *vm, Value t, Value *args, int argc, Value nt);

static void make_resolvers(VM *vm, Value p, Value *res, Value *rej) {
    vm_root(vm, &p, 1);
    Cell *flag = (Cell *)gc_alloc(vm, sizeof(Cell), T_CELL, 0);
    flag->v = V_FALSE;
    Value fv = v_mkptr(flag);
    vm_root(vm, &fv, 1);
    *res = native_new(vm, resolve_fn, "", 1, 0);
    ((ObjNative *)v_obj(*res))->data[0] = p;
    ((ObjNative *)v_obj(*res))->data[1] = fv;
    vm_root(vm, res, 1);
    *rej = native_new(vm, reject_fn, "", 1, 0);
    ((ObjNative *)v_obj(*rej))->data[0] = p;
    ((ObjNative *)v_obj(*rej))->data[1] = fv;
    vm_unroot(vm, 3);
}

void promise_resolve_with(VM *vm, Value p, Value v) {
    if (((ObjPromise *)v_obj(p))->state != PR_PENDING) return;
    if (v == p) {
        settle(vm, p, PR_REJECTED, make_error(vm, E_TYPE, str_cstr(vm, "Chaining cycle detected for promise #<Promise>")));
        return;
    }
    if (!v_isobj(v)) {
        settle(vm, p, PR_FULFILLED, v);
        return;
    }
    vm_root(vm, &p, 1);
    vm_root(vm, &v, 1);
    Value then = prop_get(vm, v, A.then);
    if (then == V_EXC) {
        Value e = vm->exc;
        vm->exc = V_UNDEF;
        settle(vm, p, PR_REJECTED, e);
    } else if (is_callable(then)) {
        enqueue(vm, v_mknum(1), p, v, then);
    } else settle(vm, p, PR_FULFILLED, v);
    vm_unroot(vm, 2);
}

static Value resolve_fn(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    ObjNative *self = (ObjNative *)v_obj(g_callee);
    Cell *flag = (Cell *)v_ptr(self->data[1]);
    if (flag->v == V_TRUE) return V_UNDEF;
    flag->v = V_TRUE;
    promise_resolve_with(vm, self->data[0], ARG(0));
    return V_UNDEF;
}

static Value reject_fn(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    ObjNative *self = (ObjNative *)v_obj(g_callee);
    Cell *flag = (Cell *)v_ptr(self->data[1]);
    if (flag->v == V_TRUE) return V_UNDEF;
    flag->v = V_TRUE;
    settle(vm, self->data[0], PR_REJECTED, ARG(0));
    return V_UNDEF;
}

Value promise_then_native(VM *vm, Value pv, Value onful, Value onrej) {
    vm_root(vm, &pv, 1);
    vm_root(vm, &onful, 1);
    vm_root(vm, &onrej, 1);
    Value derived = promise_new(vm);
    ObjPromise *p = (ObjPromise *)v_obj(pv);
    p->handled = 1;
    if (p->state == PR_PENDING) {
        if (p->reactions == V_UNDEF) p->reactions = v_mkptr(arr_new(vm, 0));
        ObjArray *rs = (ObjArray *)v_obj(p->reactions);
        arr_push(vm, rs, onful);
        arr_push(vm, rs, onrej);
        arr_push(vm, rs, derived);
    } else {
        enqueue(vm, v_mknum(0), p->state == PR_FULFILLED ? onful : onrej, p->result, derived);
    }
    vm_unroot(vm, 3);
    return derived;
}

static int is_promise(VM *vm, Value v) { return v_iscls(v, OC_PROMISE) && v_obj(v)->proto == vm->promise_proto; }

Value promise_resolved(VM *vm, Value v) {
    if (is_promise(vm, v)) return v;
    vm_root(vm, &v, 1);
    Value p = promise_new(vm);
    vm_root(vm, &p, 1);
    promise_resolve_with(vm, p, v);
    vm_unroot(vm, 2);
    return p;
}

/* Runs queued jobs until the queue is empty. Returns 1 if a queueMicrotask
   callback threw: like Node, that is fatal and the remaining jobs are dropped. */
int run_microtasks(VM *vm) {
    int fatal = 0;
    while (!fatal && vm->microtasks != V_UNDEF && vm->mt_head < ((ObjArray *)v_obj(vm->microtasks))->len) {
        Value job = ((ObjArray *)v_obj(vm->microtasks))->el[vm->mt_head++];
        vm_root(vm, &job, 1);
        ObjArray *j = (ObjArray *)v_obj(job);
        int kind = (int)v_num(j->el[0]);
        if (kind == 0) {
            Value handler = j->el[1], arg = j->el[2], derived = j->el[3];
            if (is_callable(handler)) {
                Value r = vm_call(vm, handler, V_UNDEF, &arg, 1);
                j = (ObjArray *)v_obj(job);
                if (r == V_EXC) {
                    Value e = vm->exc;
                    vm->exc = V_UNDEF;
                    settle(vm, j->el[3], PR_REJECTED, e);
                } else promise_resolve_with(vm, j->el[3], r);
            } else {
                promise_resolve_with(vm, derived, arg); /* missing onFulfilled passes the value on */
            }
        } else if (kind == 1) {
            Value res, rej;
            make_resolvers(vm, j->el[1], &res, &rej);
            vm_root(vm, &res, 1);
            vm_root(vm, &rej, 1);
            Value a2[2] = {res, rej};
            j = (ObjArray *)v_obj(job);
            Value r = vm_call(vm, j->el[3], j->el[2], a2, 2);
            if (r == V_EXC) {
                Value e = vm->exc;
                vm->exc = V_UNDEF;
                vm_call(vm, rej, V_UNDEF, &e, 1);
            }
            vm_unroot(vm, 2);
        } else if (kind == 3) {
            Value fn = j->el[1];
            if (vm_call(vm, fn, V_UNDEF, NULL, 0) == V_EXC) {
                Value e = vm->exc;
                vm->exc = V_UNDEF;
                vm_root(vm, &e, 1);
                ms_write(2, "Uncaught ", 9);
                print_uncaught(vm, e);
                vm_unroot(vm, 1);
                fatal = 1;
            }
        }
        vm_unroot(vm, 1);
        if (vm->gc_request) gc_collect(vm);
    }
    if (fatal) clear_microtasks(vm);
    if (vm->microtasks != V_UNDEF) {
        ((ObjArray *)v_obj(vm->microtasks))->len = 0;
        vm->mt_head = 0;
    }
    return fatal;
}

/* Drops every pending job and forgets unreported rejections. */
void clear_microtasks(VM *vm) {
    if (vm->microtasks != V_UNDEF) ((ObjArray *)v_obj(vm->microtasks))->len = 0;
    vm->mt_head = 0;
    if (vm->unhandled != V_UNDEF) ((ObjArray *)v_obj(vm->unhandled))->len = 0;
}

int report_unhandled(VM *vm) {
    int n = 0;
    if (vm->unhandled == V_UNDEF) return 0;
    ObjArray *unhandled = (ObjArray *)v_obj(vm->unhandled);
    for (uint32_t i = 0; i < unhandled->len; i++) {
        ObjPromise *p = (ObjPromise *)v_obj(unhandled->el[i]);
        if (p->handled) continue;
        ms_write(2, "Uncaught (in promise) ", 22);
        print_uncaught(vm, p->result);
        n++;
    }
    unhandled->len = 0;
    return n;
}

/* then() without onRejected installs this, so a rejection passes on. */
static Value thrower(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    vm->exc = ARG(0);
    return V_EXC;
}

static Value Promise_ctor(VM *vm, Value t, Value *args, int argc, Value newt) {
    (void)t;
    if (newt == V_UNDEF) return throw_error(vm, E_TYPE, "Promise constructor cannot be invoked without 'new'");
    Value ex = ARG(0);
    if (!is_callable(ex)) return throw_error(vm, E_TYPE, "Promise resolver is not a function");
    Value p = promise_new(vm);
    vm_root(vm, &p, 1);
    Obj *proto = ctor_proto_from(vm, newt, vm->promise_proto);
    if (proto && proto != vm->promise_proto) obj_set_proto(vm, v_obj(p), proto);
    Value res, rej;
    make_resolvers(vm, p, &res, &rej);
    vm_root(vm, &res, 1);
    vm_root(vm, &rej, 1);
    Value a2[2] = {res, rej};
    if (vm_call(vm, ex, V_UNDEF, a2, 2) == V_EXC) {
        Value e = vm->exc;
        vm->exc = V_UNDEF;
        vm_call(vm, rej, V_UNDEF, &e, 1);
    }
    vm_unroot(vm, 3);
    return p;
}

static Value PP_then(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    if (!v_iscls(t, OC_PROMISE)) return throw_error(vm, E_TYPE, "Method Promise.prototype.then called on incompatible receiver");
    Value f = is_callable(ARG(0)) ? args[0] : V_UNDEF;
    Value r = is_callable(ARG(1)) ? args[1] : native_new(vm, thrower, "", 1, 0);
    return promise_then_native(vm, t, f, r);
}

static Value PP_catch(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    Value a2[2] = {V_UNDEF, ARG(0)};
    return vm_invoke(vm, t, A.then, a2, 2);
}

/* Returns (or throws) the value captured in data[0] once the promise that
   onFinally returned has settled. */
static Value finally_thunk(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt; (void)args; (void)argc;
    ObjNative *self = (ObjNative *)v_obj(g_callee);
    if (self->data[1] == V_TRUE) {
        vm->exc = self->data[0];
        return V_EXC;
    }
    return self->data[0];
}

/* thenFinally / catchFinally: call onFinally, then wait for its result
   (Promise.resolve(result).then(() => value)), as the spec does. */
static Value finally_fn(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    ObjNative *self = (ObjNative *)v_obj(g_callee);
    Value v = ARG(0), isthrow = self->data[1];
    vm_root(vm, &v, 1);
    Value r = vm_call(vm, self->data[0], V_UNDEF, NULL, 0);
    if (r == V_EXC) {
        vm_unroot(vm, 1);
        return V_EXC;
    }
    Value pr = promise_resolved(vm, r);
    vm_root(vm, &pr, 1);
    Value thunk = native_new(vm, finally_thunk, "", 0, 0);
    ((ObjNative *)v_obj(thunk))->data[0] = v;
    ((ObjNative *)v_obj(thunk))->data[1] = isthrow;
    vm_root(vm, &thunk, 1);
    Value rej = native_new(vm, thrower, "", 1, 0);
    vm_root(vm, &rej, 1);
    Value out = promise_then_native(vm, pr, thunk, rej);
    vm_unroot(vm, 4);
    return out;
}

static Value PP_finally(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)nt;
    Value f = ARG(0);
    if (!is_callable(f)) {
        Value a2[2] = {f, f};
        return vm_invoke(vm, t, A.then, a2, 2);
    }
    Value a = native_new(vm, finally_fn, "", 1, 0);
    ((ObjNative *)v_obj(a))->data[0] = f;
    ((ObjNative *)v_obj(a))->data[1] = V_FALSE;
    vm_root(vm, &a, 1);
    Value b = native_new(vm, finally_fn, "", 1, 0);
    ((ObjNative *)v_obj(b))->data[0] = f;
    ((ObjNative *)v_obj(b))->data[1] = V_TRUE;
    vm_root(vm, &b, 1);
    Value a2[2] = {a, b};
    Value r = vm_invoke(vm, t, A.then, a2, 2);
    vm_unroot(vm, 2);
    return r;
}

static Value Promise_resolve(VM *vm, Value t, Value *args, int argc, Value nt) { (void)t; (void)nt; return promise_resolved(vm, ARG(0)); }
static Value Promise_reject(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    Value p = promise_new(vm);
    settle(vm, p, PR_REJECTED, ARG(0));
    return p;
}

/* Promise.all / allSettled / race share one state array:
   [values, remaining, derived promise, mode] */
static Value combinator_elem(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    ObjNative *self = (ObjNative *)v_obj(g_callee);
    ObjArray *st = (ObjArray *)v_obj(self->data[0]);
    int idx = (int)v_num(self->data[1]);
    if (idx < 0) return V_UNDEF;
    self->data[1] = v_mknum(-1);
    ObjArray *vals = (ObjArray *)v_obj(st->el[0]);
    int mode = (int)v_num(st->el[3]);
    Value v = ARG(0);
    if (mode == 1) { /* allSettled: wrap as a fulfilled record */
        vm_root(vm, &v, 1);
        Obj *o = obj_plain(vm);
        Value ov = v_mkptr(o);
        vm_root(vm, &ov, 1);
        obj_define(vm, o, str_ascii_atom(vm, "status"), str_ascii_atom(vm, "fulfilled"), A_DEFAULT);
        obj_define(vm, o, A.value, v, A_DEFAULT);
        v = ov;
        vm_unroot(vm, 2);
    }
    vals->el[idx] = v;
    double rem = v_num(st->el[1]) - 1;
    st->el[1] = v_mknum(rem);
    if (rem == 0) promise_resolve_with(vm, st->el[2], st->el[0]);
    return V_UNDEF;
}

static Value combinator(VM *vm, Value *args, int argc, int mode) {
    Value derived = promise_new(vm);
    vm_root(vm, &derived, 1);
    Value items = array_from_iterable(vm, ARG(0));
    if (items == V_EXC) {
        Value e = vm->exc;
        vm->exc = V_UNDEF;
        settle(vm, derived, PR_REJECTED, e);
        vm_unroot(vm, 1);
        return derived;
    }
    vm_root(vm, &items, 1);
    uint32_t n = ((ObjArray *)v_obj(items))->len;
    ObjArray *vals = arr_new(vm, n);
    for (uint32_t i = 0; i < n; i++) vals->el[i] = V_UNDEF;
    vals->len = n;
    Value valsv = v_mkptr(vals);
    vm_root(vm, &valsv, 1);
    ObjArray *st = arr_new(vm, 4);
    st->el[0] = valsv;
    st->el[1] = v_mknum(n);
    st->el[2] = derived;
    st->el[3] = v_mknum(mode == 3 ? 0 : mode);
    st->len = 4;
    Value stv = v_mkptr(st);
    vm_root(vm, &stv, 1);
    Value rej = native_new(vm, reject_fn, "", 1, 0);
    {
        Cell *flag = (Cell *)gc_alloc(vm, sizeof(Cell), T_CELL, 0);
        flag->v = V_FALSE;
        ((ObjNative *)v_obj(rej))->data[0] = derived;
        ((ObjNative *)v_obj(rej))->data[1] = v_mkptr(flag);
    }
    vm_root(vm, &rej, 1);
    if (n == 0 && mode != 3) promise_resolve_with(vm, derived, valsv);
    for (uint32_t i = 0; i < n; i++) {
        Value p = promise_resolved(vm, ((ObjArray *)v_obj(items))->el[i]);
        vm_root(vm, &p, 1);
        Value onf, onr;
        if (mode == 3) {
            onf = native_new(vm, resolve_fn, "", 1, 0);
            ((ObjNative *)v_obj(onf))->data[0] = derived;
            ((ObjNative *)v_obj(onf))->data[1] = ((ObjNative *)v_obj(rej))->data[1];
            onr = rej;
        } else {
            onf = native_new(vm, combinator_elem, "", 1, 0);
            ((ObjNative *)v_obj(onf))->data[0] = stv;
            ((ObjNative *)v_obj(onf))->data[1] = v_mknum(i);
            onr = rej;
        }
        vm_root(vm, &onf, 1);
        promise_then_native(vm, p, onf, onr);
        vm_unroot(vm, 2);
    }
    vm_unroot(vm, 5);
    return derived;
}

static Value settled_rejected(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    ObjNative *self = (ObjNative *)v_obj(g_callee);
    ObjArray *st = (ObjArray *)v_obj(self->data[0]);
    int idx = (int)v_num(self->data[1]);
    if (idx < 0) return V_UNDEF;
    self->data[1] = v_mknum(-1);
    Value v = ARG(0);
    vm_root(vm, &v, 1);
    Obj *o = obj_plain(vm);
    Value ov = v_mkptr(o);
    vm_root(vm, &ov, 1);
    obj_define(vm, o, str_ascii_atom(vm, "status"), str_ascii_atom(vm, "rejected"), A_DEFAULT);
    obj_define(vm, o, str_ascii_atom(vm, "reason"), v, A_DEFAULT);
    ((ObjArray *)v_obj(st->el[0]))->el[idx] = ov;
    vm_unroot(vm, 2);
    double rem = v_num(st->el[1]) - 1;
    st->el[1] = v_mknum(rem);
    if (rem == 0) promise_resolve_with(vm, st->el[2], st->el[0]);
    return V_UNDEF;
}

static Value Promise_all(VM *vm, Value t, Value *a, int c, Value nt) { (void)t; (void)nt; return combinator(vm, a, c, 0); }
static Value Promise_race(VM *vm, Value t, Value *a, int c, Value nt) { (void)t; (void)nt; return combinator(vm, a, c, 3); }
static Value Promise_allSettled(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    /* built directly: each element gets a fulfilled and a rejected recorder */
    Value derived = promise_new(vm);
    vm_root(vm, &derived, 1);
    Value items = array_from_iterable(vm, ARG(0));
    if (items == V_EXC) {
        vm_unroot(vm, 1);
        return V_EXC;
    }
    vm_root(vm, &items, 1);
    uint32_t n = ((ObjArray *)v_obj(items))->len;
    ObjArray *vals = arr_new(vm, n);
    for (uint32_t i = 0; i < n; i++) vals->el[i] = V_UNDEF;
    vals->len = n;
    Value valsv = v_mkptr(vals);
    vm_root(vm, &valsv, 1);
    ObjArray *st = arr_new(vm, 4);
    st->el[0] = valsv;
    st->el[1] = v_mknum(n);
    st->el[2] = derived;
    st->el[3] = v_mknum(1);
    st->len = 4;
    Value stv = v_mkptr(st);
    vm_root(vm, &stv, 1);
    if (!n) promise_resolve_with(vm, derived, valsv);
    for (uint32_t i = 0; i < n; i++) {
        Value p = promise_resolved(vm, ((ObjArray *)v_obj(items))->el[i]);
        vm_root(vm, &p, 1);
        Value onf = native_new(vm, combinator_elem, "", 1, 0);
        ((ObjNative *)v_obj(onf))->data[0] = stv;
        ((ObjNative *)v_obj(onf))->data[1] = v_mknum(i);
        vm_root(vm, &onf, 1);
        Value onr = native_new(vm, settled_rejected, "", 1, 0);
        ((ObjNative *)v_obj(onr))->data[0] = stv;
        ((ObjNative *)v_obj(onr))->data[1] = v_mknum(i);
        vm_root(vm, &onr, 1);
        promise_then_native(vm, p, onf, onr);
        vm_unroot(vm, 3);
    }
    vm_unroot(vm, 4);
    return derived;
}

static Value g_queueMicrotask(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    if (!is_callable(ARG(0))) return throw_error(vm, E_TYPE, "The \"callback\" argument must be of type function");
    enqueue(vm, v_mknum(3), args[0], V_UNDEF, V_UNDEF);
    return V_UNDEF;
}

/* ---- JSON and Reflect */
static Value JSON_parse(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    Value s = to_string(vm, ARG(0));
    if (s == V_EXC) return V_EXC;
    Value v = json_parse(vm, s);
    if (v == V_EXC || !is_callable(ARG(1))) return v;
    return json_revive(vm, v, args[1]);
}
static Value JSON_stringify(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    return json_stringify(vm, ARG(0), ARG(1), ARG(2));
}
static Value Reflect_ownKeys(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    if (!v_isobj(ARG(0))) return throw_error(vm, E_TYPE, "Reflect.ownKeys called on non-object");
    return obj_own_keys(vm, v_obj(args[0]), 0, 1);
}
static Value Reflect_has(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    if (!v_isobj(ARG(0))) return throw_error(vm, E_TYPE, "Reflect.has called on non-object");
    Value k = to_property_key(vm, ARG(1));
    if (k == V_EXC) return V_EXC;
    return v_bool(obj_has(vm, v_obj(args[0]), k));
}
static Value Reflect_apply(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    Value a2[2] = {ARG(1), ARG(2)};
    return vm_invoke(vm, ARG(0), str_ascii_atom(vm, "apply"), a2, 2);
}
static Value Reflect_construct(VM *vm, Value t, Value *args, int argc, Value nt) {
    (void)t; (void)nt;
    if (!is_constructor(ARG(0))) return throw_error(vm, E_TYPE, "Reflect.construct target is not a constructor");
    Value list = array_from_iterable(vm, ARG(1));
    if (list == V_EXC) return V_EXC;
    vm_root(vm, &list, 1);
    ObjArray *a = (ObjArray *)v_obj(list);
    Value r = vm_construct(vm, args[0], a->el, (int)a->len, argc > 2 ? args[2] : args[0]);
    vm_unroot(vm, 1);
    return r;
}

void init_collections(VM *vm) {
    vm->map_proto = obj_new(vm, vm->object_proto, OC_PLAIN, sizeof(Obj));
    vm->set_proto = obj_new(vm, vm->object_proto, OC_PLAIN, sizeof(Obj));
    make_ctor(vm, "Map", Map_ctor, 0, vm->map_proto);
    make_ctor(vm, "Set", Set_ctor, 0, vm->set_proto);
    Obj *M = vm->map_proto, *S = vm->set_proto;
    def_native(vm, M, "get", Map_get, 1);
    def_native(vm, M, "set", Map_set, 2);
    def_native(vm, M, "has", Map_has, 1);
    def_native(vm, M, "delete", Map_delete, 1);
    def_native(vm, M, "clear", Map_clear, 0);
    def_native(vm, M, "forEach", Map_forEach, 1);
    def_native(vm, M, "keys", Map_keys, 0);
    def_native(vm, M, "values", Map_values, 0);
    Value me = def_native(vm, M, "entries", Map_entries, 0);
    obj_define(vm, M, vm->sym_iterator, me, A_W | A_C);
    obj_define(vm, M, A.size, accessor_pair(vm, native_new(vm, Map_size, "size", 0, 0), V_UNDEF), A_ACC | A_C);
    obj_define(vm, M, vm->sym_to_string_tag, str_ascii_atom(vm, "Map"), A_C);
    def_native(vm, S, "add", Set_add, 1);
    def_native(vm, S, "has", Set_has, 1);
    def_native(vm, S, "delete", Set_delete, 1);
    def_native(vm, S, "clear", Set_clear, 0);
    def_native(vm, S, "forEach", Set_forEach, 1);
    def_native(vm, S, "entries", Set_entries, 0);
    Value sv = def_native(vm, S, "values", Set_values, 0);
    obj_define(vm, S, str_ascii_atom(vm, "keys"), sv, A_W | A_C);
    obj_define(vm, S, vm->sym_iterator, sv, A_W | A_C);
    obj_define(vm, S, A.size, accessor_pair(vm, native_new(vm, Set_size, "size", 0, 0), V_UNDEF), A_ACC | A_C);
    obj_define(vm, S, vm->sym_to_string_tag, str_ascii_atom(vm, "Set"), A_C);
}

static Value gen_method(VM *vm, Value t, Value *args, int argc, int mode) {
    if (!v_iscls(t, OC_GEN) || ((ObjGen *)v_obj(t))->is_async)
        return throw_error(vm, E_TYPE, "next method called on incompatible receiver");
    return gen_resume(vm, (ObjGen *)v_obj(t), ARG(0), mode);
}
static Value Gen_next(VM *vm, Value t, Value *a, int c, Value nt) { (void)nt; return gen_method(vm, t, a, c, 0); }
static Value Gen_throw(VM *vm, Value t, Value *a, int c, Value nt) { (void)nt; return gen_method(vm, t, a, c, 1); }
static Value Gen_return(VM *vm, Value t, Value *a, int c, Value nt) { (void)nt; return gen_method(vm, t, a, c, 2); }

void init_promise(VM *vm) {
    vm->promise_proto = obj_new(vm, vm->object_proto, OC_PLAIN, sizeof(Obj));
    vm->promise_ctor = make_ctor(vm, "Promise", Promise_ctor, 1, vm->promise_proto);
    Obj *C = v_obj(vm->promise_ctor), *P = vm->promise_proto;
    def_native(vm, P, "then", PP_then, 2);
    def_native(vm, P, "catch", PP_catch, 1);
    def_native(vm, P, "finally", PP_finally, 1);
    obj_define(vm, P, vm->sym_to_string_tag, str_ascii_atom(vm, "Promise"), A_C);
    def_native(vm, C, "resolve", Promise_resolve, 1);
    def_native(vm, C, "reject", Promise_reject, 1);
    def_native(vm, C, "all", Promise_all, 1);
    def_native(vm, C, "race", Promise_race, 1);
    def_native(vm, C, "allSettled", Promise_allSettled, 1);
    def_native(vm, vm->global, "queueMicrotask", g_queueMicrotask, 1);
    vm->gen_proto = obj_new(vm, vm->iter_proto, OC_PLAIN, sizeof(Obj));
    def_native(vm, vm->gen_proto, "next", Gen_next, 1);
    def_native(vm, vm->gen_proto, "return", Gen_return, 1);
    def_native(vm, vm->gen_proto, "throw", Gen_throw, 1);
    obj_define(vm, vm->gen_proto, vm->sym_to_string_tag, str_ascii_atom(vm, "Generator"), A_C);
}

void init_misc(VM *vm) {
    Obj *J = obj_plain(vm);
    def_value(vm, vm->global, "JSON", v_mkptr(J), A_W | A_C);
    def_native(vm, J, "parse", JSON_parse, 2);
    def_native(vm, J, "stringify", JSON_stringify, 3);
    obj_define(vm, J, vm->sym_to_string_tag, str_ascii_atom(vm, "JSON"), A_C);
    Obj *R = obj_plain(vm);
    def_value(vm, vm->global, "Reflect", v_mkptr(R), A_W | A_C);
    def_native(vm, R, "ownKeys", Reflect_ownKeys, 1);
    def_native(vm, R, "has", Reflect_has, 2);
    def_native(vm, R, "apply", Reflect_apply, 3);
    def_native(vm, R, "construct", Reflect_construct, 2);
}
