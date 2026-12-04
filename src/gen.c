/* Generators and async functions. A generator owns a copy of its frame's
   registers and handlers; resuming copies them onto the VM stack and runs
   the interpreter from the saved pc. An async function is a generator whose
   awaits subscribe the resumption to a promise. */
#include "ms.h"

extern int g_yield_kind;
extern Value g_callee;
void init_regs(VM *vm, Proto *p, Value *r, Value thisv, Value *args, int argc);

/* ---- generators */
Value gen_create(VM *vm, ObjFunc *fn, Value thisv, Value *args, int argc) {
    Value pv = prop_get(vm, v_mkptr(fn), A.prototype);
    if (pv == V_EXC) return V_EXC;
    ObjGen *g = (ObjGen *)obj_new(vm, v_isobj(pv) ? v_obj(pv) : vm->gen_proto, OC_GEN, sizeof(ObjGen));
    Proto *p = fn->fp;
    g->fn = fn;
    g->thisv = thisv;
    g->nregs = p->nregs;
    g->regs = (Value *)malloc(sizeof(Value) * (size_t)p->nregs);
    g->promise = V_UNDEF;
    for (int i = 0; i < p->nregs; i++) g->regs[i] = V_UNDEF;
    g->nargs = argc;
    g->args = (Value *)malloc(sizeof(Value) * (size_t)(argc ? argc : 1));
    for (int i = 0; i < argc; i++) g->args[i] = args[i];
    init_regs(vm, p, g->regs, thisv, args, argc);
    g->state = GEN_START;
    return v_mkptr(g);
}

static Value gen_run(VM *vm, ObjGen *g, Value sent, int mode, int *done) {
    if (g->state == GEN_RUNNING) return throw_error(vm, E_TYPE, "Generator is already running");
    if (g->state == GEN_DONE || (g->state == GEN_START && mode != 0)) {
        g->state = GEN_DONE;
        *done = 1;
        if (mode == 1) {
            vm->exc = sent;
            return V_EXC;
        }
        return mode == 2 ? sent : V_UNDEF;
    }
    Proto *p = g->fn->fp;
    if (vm->depth >= MAX_DEPTH || vm->sp + p->nregs >= vm->stack + STACK_SIZE)
        return throw_error(vm, E_RANGE, "Maximum call stack size exceeded");
    Frame f;
    f.fn = g->fn;
    f.p = p;
    f.r = vm->sp;
    memcpy(f.r, g->regs, sizeof(Value) * (size_t)p->nregs);
    vm->sp += p->nregs;
    f.thisv = g->thisv;
    f.newt = V_UNDEF;
    f.argv = g->args;
    f.argc = g->nargs;
    f.pc = g->pc;
    f.nh = g->nh;
    memcpy(f.hs, g->hs, sizeof(Handler) * (size_t)g->nh);
    f.gen = g;
    f.pending = 0;
    if (g->state == GEN_SUSPENDED) {
        if (mode == 0) f.r[g->resume_reg] = sent;
        else {
            f.pending = 1;
            if (mode == 1) vm->exc = sent;
            else {
                vm->exc = vm->return_signal;
                g->promise = sent;
            }
        }
    }
    g->state = GEN_RUNNING;
    vm->depth++;
    g_yield_kind = 0;
    Value res = interp(vm, &f);
    vm->depth--;
    int yk = g_yield_kind;
    g_yield_kind = 0;
    vm->sp = f.r;
    if (yk) {
        g->state = GEN_SUSPENDED;
        *done = 0;
        return res;
    }
    g->state = GEN_DONE;
    *done = 1;
    if (res == V_EXC && vm->exc == vm->return_signal) {
        vm->exc = V_UNDEF;
        return g->promise;
    }
    return res;
}

Value gen_resume(VM *vm, ObjGen *g, Value sent, int mode) {
    int done;
    Value v = gen_run(vm, g, sent, mode, &done);
    if (v == V_EXC) return V_EXC;
    return iter_result(vm, v, done);
}

/* ---- async functions: a generator whose awaits drive a promise */
static void async_step(VM *vm, ObjGen *g, Value v, int mode);

static Value async_on_ful(VM *vm, Value thisv, Value *args, int argc, Value newt) {
    (void)thisv;
    (void)newt;
    ObjGen *g = (ObjGen *)v_obj(((ObjNative *)v_obj(g_callee))->data[0]);
    async_step(vm, g, argc ? args[0] : V_UNDEF, 0);
    return V_UNDEF;
}

static Value async_on_rej(VM *vm, Value thisv, Value *args, int argc, Value newt) {
    (void)thisv;
    (void)newt;
    ObjGen *g = (ObjGen *)v_obj(((ObjNative *)v_obj(g_callee))->data[0]);
    async_step(vm, g, argc ? args[0] : V_UNDEF, 1);
    return V_UNDEF;
}

static void async_step(VM *vm, ObjGen *g, Value v, int mode) {
    Value gv = v_mkptr(g);
    vm_root(vm, &gv, 1);
    int done;
    Value res = gen_run(vm, g, v, mode, &done);
    if (res == V_EXC) {
        Value e = vm->exc;
        vm->exc = V_UNDEF;
        promise_reject_with(vm, g->promise, e);
    } else if (done) {
        promise_resolve_with(vm, g->promise, res);
    } else {
        Value pr = promise_resolved(vm, res);
        vm_root(vm, &pr, 1);
        Value onf = native_new(vm, async_on_ful, "", 1, 0);
        ((ObjNative *)v_obj(onf))->data[0] = gv;
        vm_root(vm, &onf, 1);
        Value onr = native_new(vm, async_on_rej, "", 1, 0);
        ((ObjNative *)v_obj(onr))->data[0] = gv;
        promise_then_native(vm, pr, onf, onr);
        vm_unroot(vm, 2);
    }
    vm_unroot(vm, 1);
}

Value async_start(VM *vm, ObjFunc *fn, Value thisv, Value *args, int argc) {
    Value gv = gen_create(vm, fn, thisv, args, argc);
    if (gv == V_EXC) return V_EXC;
    ObjGen *g = (ObjGen *)v_obj(gv);
    g->is_async = 1;
    g->promise = promise_new(vm);
    Value p = g->promise;
    vm_root(vm, &gv, 1);
    async_step(vm, g, V_UNDEF, 0);
    vm_unroot(vm, 1);
    return p;
}

