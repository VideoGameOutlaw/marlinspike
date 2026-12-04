/* Precise mark-sweep collector.

   Allocation never collects. It only raises vm->gc_request, and the
   interpreter collects at its next safepoint (the top of the dispatch loop),
   where every live value is in a register, in the VM stack, or reachable
   from a declared root. C code that keeps a value in a local across a call
   back into JavaScript must register it with vm_root. In stress mode every
   allocation requests a collection, freed objects are filled with a poison
   pattern and held in a quarantine, so a missing root shows up as garbage
   output or a crash instead of passing by luck. */
#include "ms.h"

VM *g_vm;

typedef struct MarkStack {
    GC **v;
    size_t n, cap;
} MarkStack;

static MarkStack ms_stack;
static GC *quarantine;
static size_t quarantine_bytes;

void *gc_alloc(VM *vm, size_t size, int type, int cls) {
    GC *g = (GC *)calloc(1, size);
    if (!g) {
        ms_write(2, "marlinspike: out of memory\n", 27);
        abort();
    }
    g->type = (uint8_t)type;
    g->cls = (uint8_t)cls;
    g->size = (uint32_t)size;
    g->next = vm->heap;
    vm->heap = g;
    vm->bytes += size;
    if (vm->gc_stress || vm->bytes > vm->threshold) vm->gc_request = 1;
    return g;
}

void vm_root(VM *vm, Value *p, size_t n) {
    if (vm->nroots == vm->croots) {
        vm->croots = vm->croots ? vm->croots * 2 : 64;
        vm->roots = (Root *)realloc(vm->roots, sizeof(Root) * (size_t)vm->croots);
    }
    vm->roots[vm->nroots].p = p;
    vm->roots[vm->nroots].n = n;
    vm->nroots++;
}

void vm_unroot(VM *vm, int n) { vm->nroots -= n; }

static void push(GC *g) {
    if (!g || g->mark || g->perm) return;
    g->mark = 1;
    if (ms_stack.n == ms_stack.cap) {
        ms_stack.cap = ms_stack.cap ? ms_stack.cap * 2 : 1024;
        ms_stack.v = (GC **)realloc(ms_stack.v, sizeof(GC *) * ms_stack.cap);
    }
    ms_stack.v[ms_stack.n++] = g;
}

static void mark_value(Value v) {
    if (v_isptr(v)) push((GC *)v_ptr(v));
}

static void mark_values(const Value *v, size_t n) {
    for (size_t i = 0; i < n; i++) mark_value(v[i]);
}

static void trace_obj(Obj *o) {
    if (o->proto) push(&o->proto->h);
    if (o->shape) mark_values(o->slots, o->shape->count);
    switch (o->h.cls) {
    case OC_ARRAY:
    case OC_ARGS: {
        ObjArray *a = (ObjArray *)o;
        mark_values(a->el, a->len);
        break;
    }
    case OC_FUNC: {
        ObjFunc *f = (ObjFunc *)o;
        push(&f->fp->h);
        for (int i = 0; i < f->fp->ncaps; i++)
            if (f->up[i]) push(&f->up[i]->h);
        if (f->home) push(&f->home->h);
        break;
    }
    case OC_NATIVE: {
        ObjNative *n = (ObjNative *)o;
        mark_value(n->name);
        mark_values(n->data, 2);
        break;
    }
    case OC_BOUND: {
        ObjBound *b = (ObjBound *)o;
        mark_value(b->target);
        mark_value(b->thisv);
        mark_values(b->args, (size_t)b->nargs);
        break;
    }
    case OC_PRIM:
    case OC_ERROR:
        if (o->h.size >= sizeof(ObjPrim)) mark_value(((ObjPrim *)o)->prim);
        break;
    case OC_MAP:
    case OC_SET: {
        ObjMap *m = (ObjMap *)o;
        for (uint32_t i = 0; i < m->n; i++)
            if (m->e[i].live) {
                mark_value(m->e[i].k);
                mark_value(m->e[i].v);
            }
        break;
    }
    case OC_GEN: {
        ObjGen *g = (ObjGen *)o;
        if (g->fn) push(&g->fn->o.h);
        mark_value(g->thisv);
        mark_values(g->regs, (size_t)g->nregs);
        mark_values(g->args, (size_t)g->nargs);
        mark_value(g->promise);
        break;
    }
    case OC_PROMISE: {
        ObjPromise *p = (ObjPromise *)o;
        mark_value(p->result);
        mark_value(p->reactions);
        break;
    }
    case OC_ITER:
        mark_value(((ObjIter *)o)->target);
        break;
    default:
        break;
    }
}

static void trace_proto(Proto *p) {
    mark_values(p->consts, (size_t)p->nconsts);
    for (int i = 0; i < p->nprotos; i++) push(&p->protos[i]->h);
    mark_value(p->name);
    for (int i = 0; i < p->nics; i++)
        for (int j = 0; j < p->ics[i].n; j++)
            if (p->ics[i].e[j].holder) push(&p->ics[i].e[j].holder->h);
}

static void drain(void) {
    while (ms_stack.n) {
        GC *g = ms_stack.v[--ms_stack.n];
        switch (g->type) {
        case T_OBJECT: trace_obj((Obj *)g); break;
        case T_CELL: mark_value(((Cell *)g)->v); break;
        case T_SYMBOL: mark_value(((Sym *)g)->desc); break;
        case T_PROTO: trace_proto((Proto *)g); break;
        default: break;
        }
    }
}

static void mark_roots(VM *vm) {
    mark_values(vm->stack, (size_t)(vm->sp - vm->stack));
    mark_value(vm->exc);
    push(&vm->global->h);
    push(&vm->lexical->h);
    Obj **intr = &vm->object_proto;
    for (Obj **q = intr; q <= &vm->string_iter_proto; q++)
        if (*q) push(&(*q)->h);
    for (int i = 0; i < 8; i++) {
        if (vm->error_ctors[i]) push(&vm->error_ctors[i]->h);
        if (vm->error_protos[i]) push(&vm->error_protos[i]->h);
    }
    mark_value(vm->promise_ctor);
    mark_value(vm->array_ctor);
    mark_value(vm->return_signal);
    mark_value(vm->microtasks);
    mark_value(vm->unhandled);
    for (int i = 0; i < vm->nprotos_all; i++) push(&vm->all_protos[i]->h);
    for (int i = 0; i < vm->nroots; i++) mark_values(vm->roots[i].p, vm->roots[i].n);
}

static void release(VM *vm, GC *g) {
    if (g->type == T_OBJECT) {
        Obj *o = (Obj *)g;
        free(o->slots);
        if (o->shape && o->shape->dict) {
            free(o->shape->keys);
            free(o->shape->kattr);
            free(o->shape->hidx);
            free(o->shape);
        }
        switch (g->cls) {
        case OC_ARRAY:
        case OC_ARGS: free(((ObjArray *)o)->el); break;
        case OC_FUNC: free(((ObjFunc *)o)->up); break;
        case OC_BOUND: free(((ObjBound *)o)->args); break;
        case OC_MAP:
        case OC_SET:
            free(((ObjMap *)o)->e);
            free(((ObjMap *)o)->buckets);
            break;
        case OC_GEN:
            free(((ObjGen *)o)->regs);
            free(((ObjGen *)o)->args);
            break;
        default: break;
        }
    }
    vm->bytes -= g->size;
    if (vm->gc_stress) {
        size_t sz = g->size;
        memset(g, 0xDB, sz);
        g->size = (uint32_t)sz;
        g->next = quarantine;
        quarantine = g;
        quarantine_bytes += sz;
        if (quarantine_bytes > ((size_t)64 << 20)) {
            while (quarantine) {
                GC *n = quarantine->next;
                free(quarantine);
                quarantine = n;
            }
            quarantine_bytes = 0;
        }
        return;
    }
    free(g);
}

void gc_collect(VM *vm) {
    if (vm->in_gc) return;
    vm->in_gc = 1;
    mark_roots(vm);
    drain();
    GC **pp = &vm->heap;
    while (*pp) {
        GC *g = *pp;
        if (g->perm) {
            pp = &g->next;
        } else if (g->mark) {
            g->mark = 0;
            pp = &g->next;
        } else {
            *pp = g->next;
            release(vm, g);
        }
    }
    vm->gc_count++;
    vm->gc_request = 0;
    vm->threshold = vm->bytes * 2 < ((size_t)8 << 20) ? ((size_t)8 << 20) : vm->bytes * 2;
    vm->in_gc = 0;
}

void gc_safepoint(VM *vm) {
    if (vm->gc_request) gc_collect(vm);
}

void gc_free_all(VM *vm) {
    GC *g = vm->heap;
    while (g) {
        GC *n = g->next;
        int st = vm->gc_stress;
        vm->gc_stress = 0;
        release(vm, g);
        vm->gc_stress = st;
        g = n;
    }
    vm->heap = NULL;
    while (quarantine) {
        GC *n = quarantine->next;
        free(quarantine);
        quarantine = n;
    }
    quarantine_bytes = 0;
    free(ms_stack.v);
    ms_stack.v = NULL;
    ms_stack.n = ms_stack.cap = 0;
}
