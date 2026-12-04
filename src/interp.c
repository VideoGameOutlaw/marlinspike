/* The bytecode interpreter, closures, generators and async functions.

   Each JavaScript call runs one invocation of interp() on a window of the
   VM's register stack. Exceptions travel as the V_EXC sentinel with the
   thrown value in vm->exc; each frame keeps a small stack of handlers that
   TRY pushes. A generator keeps its registers and handlers in the heap
   between resumptions and copies them onto the stack to run. */
#include "ms.h"
#include "bytecode.h"

int g_yield_kind; /* set by YIELD (1) and AWAIT (2) when leaving interp */
extern Value g_callee;

Value make_closure(VM *vm, Proto *p, Frame *parent) {
    ObjFunc *f = (ObjFunc *)obj_new(vm, vm->function_proto, OC_FUNC, sizeof(ObjFunc));
    f->fp = p;
    f->up = (Cell **)malloc(sizeof(Cell *) * (size_t)(p->ncaps ? p->ncaps : 1));
    for (int i = 0; i < p->ncaps; i++) {
        uint16_t d = p->caps[i];
        f->up[i] = (d & 0x8000) ? (Cell *)v_ptr(parent->r[d & 0x7FFF]) : parent->fn->up[d];
    }
    if (p->flags & PF_ARROW) f->home = parent->fn ? parent->fn->home : NULL;
    if (!(p->flags & (PF_ARROW | PF_METHOD | PF_CLASS | PF_ASYNC)) || (p->flags & PF_GEN)) {
        Obj *proto = obj_new(vm, (p->flags & PF_GEN) ? vm->gen_proto : vm->object_proto, OC_PLAIN, sizeof(Obj));
        if (!(p->flags & PF_GEN)) obj_define(vm, proto, A.constructor, v_mkptr(f), A_W | A_C);
        obj_define(vm, &f->o, A.prototype, v_mkptr(proto), A_W);
    }
    return v_mkptr(f);
}

void init_regs(VM *vm, Proto *p, Value *r, Value thisv, Value *args, int argc) {
    for (int i = 0; i < p->nregs; i++) r[i] = (i < p->nparams && i < argc) ? args[i] : V_UNDEF;
    if (p->flags & PF_THISCELL) {
        Cell *c = (Cell *)gc_alloc(vm, sizeof(Cell), T_CELL, 0);
        c->v = thisv;
        r[p->this_reg] = v_mkptr(c);
    } else r[p->this_reg] = thisv;
}

Value call_closure(VM *vm, ObjFunc *fn, Value thisv, Value *args, int argc, Value newt) {
    Proto *p = fn->fp;
    if (vm->depth >= MAX_DEPTH || vm->sp + p->nregs >= vm->stack + STACK_SIZE)
        return throw_error(vm, E_RANGE, "Maximum call stack size exceeded");
    Frame f;
    f.fn = fn;
    f.p = p;
    f.r = vm->sp;
    f.thisv = thisv;
    f.newt = newt;
    f.argv = args;
    f.argc = argc;
    f.pc = 0;
    f.nh = 0;
    f.pending = 0;
    f.gen = NULL;
    vm->sp += p->nregs;
    init_regs(vm, p, f.r, thisv, args, argc);
    vm->depth++;
    Value res = interp(vm, &f);
    vm->depth--;
    vm->sp = f.r;
    return res;
}

/* ---- the interpreter */
static Value err_name(VM *vm, int kind, const char *fmt, Value name) {
    char *s = v_isstr(name) ? str_to_utf8(v_str(name), NULL) : NULL;
    Value r = throw_error(vm, kind, fmt, s ? s : "value");
    free(s);
    return r;
}

static Value this_value(Frame *f) {
    Value t = f->r[f->p->this_reg];
    if (f->p->flags & PF_THISCELL) t = ((Cell *)v_ptr(t))->v;
    return t;
}

static Value forin_keys(VM *vm, Value ov) {
    ObjArray *keys = arr_new(vm, 0);
    Value kv = v_mkptr(keys);
    if (v_isnullish(ov)) return kv;
    Value o = to_object(vm, ov);
    ObjArray *seen = arr_new(vm, 0);
    for (Obj *p = v_obj(o); p; p = p->proto) {
        ObjArray *all = (ObjArray *)v_obj(obj_own_keys(vm, p, 0, 0));
        ObjArray *en = (ObjArray *)v_obj(obj_own_keys(vm, p, 1, 0));
        for (uint32_t i = 0; i < en->len; i++) {
            int dup = 0;
            for (uint32_t j = 0; j < seen->len && !dup; j++) dup = seen->el[j] == en->el[i];
            if (!dup) arr_push(vm, keys, en->el[i]);
        }
        for (uint32_t i = 0; i < all->len; i++) arr_push(vm, seen, all->el[i]);
    }
    return kv;
}

static double js_pow(double x, double y) {
    if (y != y) return 0.0 / 0.0;
    if (y == 0) return 1;
    if ((x == 1 || x == -1) && (y == 1.0 / 0.0 || y == -1.0 / 0.0)) return 0.0 / 0.0;
    return ms_pow(x, y);
}

#define RA r[code[pc + 1]]
#define RB r[code[pc + 2]]
#define RC r[code[pc + 3]]
#define K(i) p->consts[code[pc + (i)]]
#define CHECK(v) \
    if ((v) == V_EXC) goto exc

Value interp(VM *vm, Frame *f) {
    Proto *p = f->p;
    int32_t *code = p->code;
    Value *r = f->r;
    int pc = f->pc;
    if (f->pending) {
        f->pending = 0;
        goto exc;
    }
    for (;;) {
        if (vm->gc_request) gc_collect(vm);
        if (vm->trace) {
            f->pc = pc;
            trace_emit(vm, f, pc);
        }
        switch (code[pc]) {
        case OP_NOP: pc += 1; break;
        case OP_LOADK: RA = K(2); pc += 3; break;
        case OP_LOADI: RA = v_mknum(code[pc + 2]); pc += 3; break;
        case OP_LOADU: RA = V_UNDEF; pc += 2; break;
        case OP_LOADNULL: RA = V_NULL; pc += 2; break;
        case OP_LOADTRUE: RA = V_TRUE; pc += 2; break;
        case OP_LOADFALSE: RA = V_FALSE; pc += 2; break;
        case OP_LOADHOLE: RA = V_HOLE; pc += 2; break;
        case OP_MOV: RA = RB; pc += 3; break;
        case OP_CHECKTDZ:
            if (RA == V_HOLE) {
                err_name(vm, E_REFERENCE, "Cannot access '%s' before initialization", K(2));
                goto exc;
            }
            pc += 3;
            break;
        case OP_CHECKTHIS:
            if (RA == V_HOLE) {
                throw_error(vm, E_REFERENCE, "Must call super constructor in derived class before accessing 'this' or returning from derived constructor");
                goto exc;
            }
            pc += 2;
            break;
        case OP_NEWCELL: {
            Cell *c = (Cell *)gc_alloc(vm, sizeof(Cell), T_CELL, 0);
            c->v = code[pc + 2] ? V_HOLE : V_UNDEF;
            RA = v_mkptr(c);
            pc += 3;
            break;
        }
        case OP_GETCELL: RA = ((Cell *)v_ptr(RB))->v; pc += 3; break;
        case OP_SETCELL: ((Cell *)v_ptr(RA))->v = RB; pc += 3; break;
        case OP_GETUP: RA = f->fn->up[code[pc + 2]]->v; pc += 3; break;
        case OP_SETUP: f->fn->up[code[pc + 1]]->v = RB; pc += 3; break;
        case OP_CALLEE: RA = v_mkptr(f->fn); pc += 2; break;
        case OP_GETGLOBAL:
        case OP_TYPEOFGLOBAL: {
            Value name = K(2);
            int i = shape_lookup(vm->lexical->shape, name);
            Value v;
            if (i >= 0) {
                v = vm->lexical->slots[i];
                if (v == V_HOLE) {
                    err_name(vm, E_REFERENCE, "Cannot access '%s' before initialization", name);
                    goto exc;
                }
            } else if (obj_has(vm, vm->global, name)) {
                v = prop_get(vm, v_mkptr(vm->global), name);
                CHECK(v);
            } else if (code[pc] == OP_TYPEOFGLOBAL) {
                v = V_UNDEF;
            } else {
                err_name(vm, E_REFERENCE, "%s is not defined", name);
                goto exc;
            }
            if (code[pc] == OP_TYPEOFGLOBAL) {
                RA = op_typeof(vm, v);
                pc += 3;
            } else {
                RA = v;
                pc += 4;
            }
            break;
        }
        case OP_SETGLOBAL: {
            Value name = K(1);
            int i = shape_lookup(vm->lexical->shape, name);
            if (i >= 0) {
                Value cur;
                int at;
                obj_get_own(vm, vm->lexical, name, &cur, &at);
                if (cur == V_HOLE) {
                    err_name(vm, E_REFERENCE, "Cannot access '%s' before initialization", name);
                    goto exc;
                }
                if (!(at & A_W)) {
                    throw_error(vm, E_TYPE, "Assignment to constant variable.");
                    goto exc;
                }
                vm->lexical->slots[i] = RB;
            } else if (!prop_set(vm, v_mkptr(vm->global), name, RB)) goto exc;
            pc += 4;
            break;
        }
        case OP_DEFGLOBAL: {
            Value name = K(1);
            Value cur;
            if (code[pc + 3] || !obj_get_own(vm, vm->global, name, &cur, NULL)) obj_define(vm, vm->global, name, RB, A_W | A_E);
            pc += 4;
            break;
        }
        case OP_DEFLEX: obj_define(vm, vm->lexical, K(1), RB, code[pc + 3] ? A_E : (A_W | A_E)); pc += 4; break;
        case OP_INITLEX: {
            int i = shape_lookup(vm->lexical->shape, K(1));
            if (i >= 0) vm->lexical->slots[i] = RB;
            pc += 3;
            break;
        }
        case OP_GETPROP: {
            Value v = get_by_ic(vm, RB, K(3), &p->ics[code[pc + 4]]);
            CHECK(v);
            RA = v;
            pc += 5;
            break;
        }
        case OP_SETPROP:
            if (!set_by_ic(vm, RA, K(2), RC, &p->ics[code[pc + 4]])) goto exc;
            pc += 5;
            break;
        case OP_GETELEM: {
            Value o = RB, k = RC;
            if (v_isnum(k)) {
                double d = v_num(k);
                uint32_t i = (uint32_t)d;
                if (d >= 0 && (double)i == d) {
                    if (v_iscls(o, OC_ARRAY)) {
                        ObjArray *a = (ObjArray *)v_obj(o);
                        if (i < a->len && a->el[i] != V_HOLE) {
                            RA = a->el[i];
                            pc += 4;
                            break;
                        }
                    } else if (v_isstr(o)) {
                        Str *s = v_str(o);
                        RA = i < s->len ? v_mkptr(str_new(vm, s->c + i, 1)) : V_UNDEF;
                        pc += 4;
                        break;
                    }
                }
            }
            if (v_isnullish(o)) {
                Value ks = v_issym(k) ? k : to_string(vm, k);
                if (ks == V_EXC) goto exc;
                prop_get(vm, o, v_issym(ks) ? ks : atom_intern(vm, ks));
                goto exc;
            }
            Value key = to_property_key(vm, k);
            CHECK(key);
            Value v = prop_get(vm, RB, key);
            CHECK(v);
            RA = v;
            pc += 4;
            break;
        }
        case OP_SETELEM: {
            Value o = RA, k = RB;
            if (v_isnum(k) && v_iscls(o, OC_ARRAY)) {
                double d = v_num(k);
                uint32_t i = (uint32_t)d;
                ObjArray *a = (ObjArray *)v_obj(o);
                if (d >= 0 && (double)i == d && i < a->len) {
                    a->el[i] = RC;
                    pc += 4;
                    break;
                }
                if (d >= 0 && (double)i == d && i == a->len && a->o.ext && a->o.proto == vm->array_proto) {
                    arr_push(vm, a, RC);
                    pc += 4;
                    break;
                }
            }
            Value key = to_property_key(vm, k);
            CHECK(key);
            if (!prop_set(vm, RA, key, RC)) goto exc;
            pc += 4;
            break;
        }
        case OP_DELPROP: {
            Value o = RB;
            if (v_isnullish(o)) {
                throw_error(vm, E_TYPE, "Cannot convert undefined or null to object");
                goto exc;
            }
            Value key = to_property_key(vm, RC);
            CHECK(key);
            RA = v_isobj(RB) ? v_bool(obj_delete(vm, v_obj(RB), key)) : V_TRUE;
            pc += 4;
            break;
        }
        case OP_GETSUPER: {
            Obj *home = f->fn->home;
            Value key = to_property_key(vm, RB);
            CHECK(key);
            Value v = (home && home->proto) ? prop_get_recv(vm, home->proto, key, RC) : V_UNDEF;
            CHECK(v);
            RA = v;
            pc += 4;
            break;
        }
        case OP_IN: {
            if (!v_isobj(RC)) {
                Value ks = to_string(vm, RB);
                char *s = ks == V_EXC ? NULL : str_to_utf8(v_str(ks), NULL);
                throw_error(vm, E_TYPE, "Cannot use 'in' operator to search for '%s' in %s", s ? s : "key", v_isstr(RC) ? "a string" : "a primitive");
                free(s);
                goto exc;
            }
            Value key = to_property_key(vm, RB);
            CHECK(key);
            RA = v_bool(obj_has(vm, v_obj(RC), key));
            pc += 4;
            break;
        }
        case OP_INSTANCEOF: {
            int res = op_instanceof(vm, RB, RC);
            if (res < 0) goto exc;
            RA = v_bool(res);
            pc += 4;
            break;
        }
        case OP_ADD: {
            Value a = RB, b = RC;
            if (v_isnum(a) && v_isnum(b)) RA = v_mknum(v_num(a) + v_num(b));
            else {
                Value v = op_add(vm, a, b);
                CHECK(v);
                RA = v;
            }
            pc += 4;
            break;
        }
        case OP_SUB: case OP_MUL: case OP_DIV: case OP_MOD: case OP_EXP:
        case OP_BAND: case OP_BOR: case OP_BXOR: case OP_SHL: case OP_SHR: case OP_USHR: {
            double x, y;
            Value a = RB, b = RC;
            if (v_isnum(a) && v_isnum(b)) {
                x = v_num(a);
                y = v_num(b);
            } else {
                if (!to_number(vm, a, &x)) goto exc;
                if (!to_number(vm, RC, &y)) goto exc;
            }
            double res;
            switch (code[pc]) {
            case OP_SUB: res = x - y; break;
            case OP_MUL: res = x * y; break;
            case OP_DIV: res = x / y; break;
            case OP_MOD: res = ms_fmod(x, y); break;
            case OP_EXP: res = js_pow(x, y); break;
            case OP_BAND: res = (double)(to_int32(x) & to_int32(y)); break;
            case OP_BOR: res = (double)(to_int32(x) | to_int32(y)); break;
            case OP_BXOR: res = (double)(to_int32(x) ^ to_int32(y)); break;
            case OP_SHL: res = (double)(int32_t)((uint32_t)to_int32(x) << (to_uint32(y) & 31)); break;
            case OP_SHR: {
                int32_t v = to_int32(x);
                uint32_t s = to_uint32(y) & 31;
                res = (double)(v >= 0 ? (int32_t)((uint32_t)v >> s) : (int32_t)~(~(uint32_t)v >> s));
                break;
            }
            default: res = (double)(to_uint32(x) >> (to_uint32(y) & 31)); break;
            }
            RA = v_mknum(res);
            pc += 4;
            break;
        }
        case OP_EQ: case OP_NE: {
            int e = loose_equals(vm, RB, RC);
            if (e < 0) goto exc;
            RA = v_bool(code[pc] == OP_EQ ? e : !e);
            pc += 4;
            break;
        }
        case OP_SEQ: RA = v_bool(strict_equals(RB, RC)); pc += 4; break;
        case OP_SNE: RA = v_bool(!strict_equals(RB, RC)); pc += 4; break;
        case OP_LT: case OP_LE: case OP_GT: case OP_GE: {
            Value a = RB, b = RC;
            int res, op = code[pc];
            if (v_isnum(a) && v_isnum(b)) {
                double x = v_num(a), y = v_num(b);
                RA = v_bool(op == OP_LT ? x < y : op == OP_LE ? x <= y : op == OP_GT ? x > y : x >= y);
                pc += 4;
                break;
            }
            int ok = (op == OP_LT || op == OP_GE) ? op_compare(vm, a, b, 1, &res) : op_compare(vm, b, a, 0, &res);
            if (!ok) goto exc;
            RA = v_bool((op == OP_LT || op == OP_GT) ? res == 1 : res == 0);
            pc += 4;
            break;
        }
        case OP_NEG: case OP_POS: case OP_BNOT: case OP_INC: case OP_DEC: {
            double x;
            if (!to_number(vm, RB, &x)) goto exc;
            int op = code[pc];
            RA = v_mknum(op == OP_NEG ? -x : op == OP_POS ? x : op == OP_BNOT ? (double)~to_int32(x) : op == OP_INC ? x + 1 : x - 1);
            pc += 3;
            break;
        }
        case OP_NOT: RA = v_bool(!to_boolean(RB)); pc += 3; break;
        case OP_TYPEOF: RA = op_typeof(vm, RB); pc += 3; break;
        case OP_TOSTR: {
            Value v = to_string(vm, RB);
            CHECK(v);
            RA = v;
            pc += 3;
            break;
        }
        case OP_JMP: pc = code[pc + 1]; break;
        case OP_JT: pc = to_boolean(RA) ? code[pc + 2] : pc + 3; break;
        case OP_JF: pc = to_boolean(RA) ? pc + 3 : code[pc + 2]; break;
        case OP_JNULLISH: pc = v_isnullish(RA) ? code[pc + 2] : pc + 3; break;
        case OP_JEQI: pc = (v_isnum(RA) && v_num(RA) == code[pc + 2]) ? code[pc + 3] : pc + 4; break;
        case OP_CALL:
        case OP_CALLV: {
            Value fn = RB, *args;
            int argc;
            int len = code[pc] == OP_CALL ? 7 : 6;
            if (code[pc] == OP_CALL) {
                args = &r[code[pc + 4]];
                argc = code[pc + 5];
            } else {
                ObjArray *a = (ObjArray *)v_obj(r[code[pc + 4]]);
                args = a->el;
                argc = (int)a->len;
            }
            if (!is_callable(fn)) {
                err_name(vm, E_TYPE, "%s is not a function", p->consts[code[pc + len - 1]]);
                goto exc;
            }
            f->pc = pc;
            Value v;
            ObjFunc *cf = (ObjFunc *)v_obj(fn);
            if (cf->o.h.cls == OC_FUNC && !(cf->fp->flags & (PF_CLASS | PF_GEN | PF_ASYNC)))
                v = call_closure(vm, cf, RC, args, argc, V_UNDEF);
            else v = vm_call(vm, fn, RC, args, argc);
            CHECK(v);
            RA = v;
            pc += len;
            break;
        }
        case OP_NEW:
        case OP_NEWV: {
            Value fn = RB, *args;
            int argc, len = code[pc] == OP_NEW ? 6 : 5;
            if (code[pc] == OP_NEW) {
                args = &r[code[pc + 3]];
                argc = code[pc + 4];
            } else {
                ObjArray *a = (ObjArray *)v_obj(RC);
                args = a->el;
                argc = (int)a->len;
            }
            if (!is_constructor(fn)) {
                err_name(vm, E_TYPE, "%s is not a constructor", p->consts[code[pc + len - 1]]);
                goto exc;
            }
            f->pc = pc;
            Value v = vm_construct(vm, fn, args, argc, fn);
            CHECK(v);
            RA = v;
            pc += len;
            break;
        }
        case OP_SUPERCALL:
        case OP_SUPERCALLV: {
            Value *args;
            int argc, len = code[pc] == OP_SUPERCALL ? 4 : 3;
            if (code[pc] == OP_SUPERCALL) {
                args = &r[code[pc + 2]];
                argc = code[pc + 3];
            } else {
                ObjArray *a = (ObjArray *)v_obj(RB);
                args = a->el;
                argc = (int)a->len;
            }
            Obj *parent = f->fn->o.proto;
            Value pv = parent ? v_mkptr(parent) : V_NULL;
            if (!is_constructor(pv)) {
                throw_error(vm, E_TYPE, "Super constructor %s of anonymous class is not a constructor", parent ? "value" : "null");
                goto exc;
            }
            if (this_value(f) != V_HOLE) {
                throw_error(vm, E_REFERENCE, "Super constructor may only be called once");
                goto exc;
            }
            f->pc = pc;
            Value v = vm_construct(vm, pv, args, argc, f->newt);
            CHECK(v);
            if (p->flags & PF_THISCELL) ((Cell *)v_ptr(r[p->this_reg]))->v = v;
            else r[p->this_reg] = v;
            f->thisv = v;
            RA = v;
            pc += len;
            break;
        }
        case OP_RET:
        case OP_RETU: {
            Value v = code[pc] == OP_RET ? RA : V_UNDEF;
            if (f->newt != V_UNDEF && !v_isobj(v)) {
                v = this_value(f);
                if (v == V_HOLE) {
                    throw_error(vm, E_REFERENCE, "Must call super constructor in derived class before accessing 'this' or returning from derived constructor");
                    goto exc;
                }
            }
            return v;
        }
        case OP_CLOSURE: RA = make_closure(vm, p->protos[code[pc + 2]], f); pc += 3; break;
        case OP_NEWOBJ: RA = v_mkptr(obj_plain(vm)); pc += 2; break;
        case OP_NEWARR: RA = v_mkptr(arr_new(vm, 0)); pc += 2; break;
        case OP_APUSH: arr_push(vm, (ObjArray *)v_obj(RA), RB); pc += 3; break;
        case OP_AHOLE: arr_push(vm, (ObjArray *)v_obj(RA), V_HOLE); pc += 2; break;
        case OP_ASPREAD: {
            Value items = array_from_iterable(vm, RB);
            CHECK(items);
            ObjArray *src = (ObjArray *)v_obj(items), *dst = (ObjArray *)v_obj(RA);
            for (uint32_t i = 0; i < src->len; i++) arr_push(vm, dst, src->el[i]);
            pc += 3;
            break;
        }
        case OP_DEFFIELD: {
            Value key = to_property_key(vm, RB);
            CHECK(key);
            obj_define(vm, v_obj(RA), key, RC, A_DEFAULT);
            pc += 4;
            break;
        }
        case OP_DEFMETHOD:
        case OP_DEFGET:
        case OP_DEFSET: {
            Value key = to_property_key(vm, RB);
            CHECK(key);
            Obj *o = v_obj(RA);
            ((ObjFunc *)v_obj(RC))->home = o;
            int en = code[pc + 4] ? A_E : 0;
            if (code[pc] == OP_DEFMETHOD) obj_define(vm, o, key, RC, A_W | A_C | en);
            else {
                Value cur, getter = V_UNDEF, setter = V_UNDEF;
                int at;
                if (obj_get_own(vm, o, key, &cur, &at) && (at & A_ACC)) {
                    getter = ((ObjArray *)v_obj(cur))->el[0];
                    setter = ((ObjArray *)v_obj(cur))->el[1];
                }
                if (code[pc] == OP_DEFGET) getter = RC;
                else setter = RC;
                obj_define(vm, o, key, accessor_pair(vm, getter, setter), A_ACC | A_C | en);
            }
            pc += 5;
            break;
        }
        case OP_COPYPROPS:
        case OP_OBJREST: {
            int rest = code[pc] == OP_OBJREST;
            Value src = rest ? RB : RB;
            Value target = rest ? v_mkptr(obj_plain(vm)) : RA;
            if (rest) RA = target;
            if (v_isnullish(src)) {
                if (rest) {
                    throw_error(vm, E_TYPE, "Cannot destructure 'undefined' as it is undefined.");
                    goto exc;
                }
                pc += rest ? 4 : 3;
                break;
            }
            Value so = to_object(vm, src);
            CHECK(so);
            Value keys = obj_own_keys(vm, v_obj(so), 1, 1);
            vm_root(vm, &keys, 1);
            vm_root(vm, &so, 1);
            ObjArray *ka = (ObjArray *)v_obj(keys);
            int failed = 0;
            for (uint32_t i = 0; i < ka->len && !failed; i++) {
                Value k = ka->el[i];
                if (rest) {
                    ObjArray *ex = (ObjArray *)v_obj(RC);
                    int skip = 0;
                    for (uint32_t j = 0; j < ex->len && !skip; j++) {
                        Value ek = to_property_key(vm, ex->el[j]);
                        skip = ek == k;
                    }
                    if (skip) continue;
                }
                Value v = prop_get(vm, so, k);
                if (v == V_EXC) failed = 1;
                else obj_define(vm, v_obj(RA), k, v, A_DEFAULT);
            }
            vm_unroot(vm, 2);
            if (failed) goto exc;
            pc += rest ? 4 : 3;
            break;
        }
        case OP_CLASS: {
            Obj *proto_parent = vm->object_proto, *ctor_parent = vm->function_proto;
            if (code[pc + 4]) {
                Value pv = RC;
                if (pv == V_NULL) proto_parent = NULL;
                else {
                    if (!is_constructor(pv)) {
                        throw_error(vm, E_TYPE, "Class extends value %s is not a constructor or null", v_isobj(pv) ? "[object]" : "primitive");
                        goto exc;
                    }
                    Value pp = prop_get(vm, pv, A.prototype);
                    CHECK(pp);
                    if (pp != V_NULL && !v_isobj(pp)) {
                        throw_error(vm, E_TYPE, "Class extends value does not have valid prototype property");
                        goto exc;
                    }
                    proto_parent = pp == V_NULL ? NULL : v_obj(pp);
                    ctor_parent = v_obj(pv);
                }
            }
            Obj *P = obj_new(vm, proto_parent, OC_PLAIN, sizeof(Obj));
            Obj *C = v_obj(RB);
            obj_set_proto(vm, C, ctor_parent);
            obj_define(vm, C, A.prototype, v_mkptr(P), 0);
            obj_define(vm, P, A.constructor, RB, A_W | A_C);
            ((ObjFunc *)C)->home = P;
            RA = v_mkptr(P);
            pc += 5;
            break;
        }
        case OP_THROW: vm->exc = RA; goto exc;
        case OP_THROWERR: {
            char *s = str_to_utf8(v_str(K(2)), NULL);
            throw_error(vm, code[pc + 1], "%s", s);
            free(s);
            goto exc;
        }
        case OP_TRY:
            if (f->nh == MAX_HANDLERS) {
                throw_error(vm, E_RANGE, "try statements nested too deeply");
                goto exc;
            }
            f->hs[f->nh].reg = code[pc + 1];
            f->hs[f->nh].fin = code[pc + 2];
            f->hs[f->nh].pc = code[pc + 3];
            f->nh++;
            pc += 4;
            break;
        case OP_ENDTRY: f->nh -= code[pc + 1]; pc += 2; break;
        case OP_GETITER: {
            Value it = get_iterator(vm, RB);
            CHECK(it);
            RA = it;
            pc += 3;
            break;
        }
        case OP_FORIN: RA = forin_keys(vm, RB); {
            ObjIter *it = (ObjIter *)obj_new(vm, vm->array_iter_proto, OC_ITER, sizeof(ObjIter));
            it->kind = IT_ARRAY_VALUES;
            it->target = RA;
            it->sel = 1;
            RA = v_mkptr(it);
        }
            pc += 3;
            break;
        case OP_ITERNEXT: {
            Value v;
            int s = iter_step(vm, RB, &v);
            if (s < 0) goto exc;
            if (!s) pc = code[pc + 3];
            else {
                RA = v;
                pc += 4;
            }
            break;
        }
        case OP_ITERCLOSE: if (RA != V_UNDEF) iter_close(vm, RA); pc += 2; break;
        case OP_ITERSTEP: {
            Value v = V_UNDEF;
            if (RB != V_UNDEF) {
                int s = iter_step(vm, RB, &v);
                if (s < 0) goto exc;
                if (!s) {
                    RB = V_UNDEF;
                    v = V_UNDEF;
                }
            }
            RA = v;
            pc += 3;
            break;
        }
        case OP_ITERREST: {
            RA = v_mkptr(arr_new(vm, 0));
            while (RB != V_UNDEF) {
                Value v;
                int s = iter_step(vm, RB, &v);
                if (s < 0) goto exc;
                if (!s) RB = V_UNDEF;
                else arr_push(vm, (ObjArray *)v_obj(RA), v);
            }
            pc += 3;
            break;
        }
        case OP_YIELD:
        case OP_AWAIT: {
            ObjGen *g = f->gen;
            g->pc = pc + 3;
            g->resume_reg = code[pc + 1];
            memcpy(g->regs, r, sizeof(Value) * (size_t)p->nregs);
            g->nh = f->nh;
            memcpy(g->hs, f->hs, sizeof(Handler) * (size_t)f->nh);
            g_yield_kind = code[pc] == OP_YIELD ? 1 : 2;
            return RB;
        }
        case OP_REST:
        case OP_ARGS: {
            int from = code[pc] == OP_REST ? code[pc + 2] : 0;
            ObjArray *a = arr_new(vm, 0);
            for (int i = from; i < f->argc; i++) arr_push(vm, a, f->argv[i]);
            RA = v_mkptr(a);
            pc += code[pc] == OP_REST ? 3 : 2;
            break;
        }
        default:
            throw_error(vm, E_ERROR, "internal error: bad opcode %d", code[pc]);
            goto exc;
        }
        continue;
    exc:
        while (f->nh > 0) {
            Handler *h = &f->hs[--f->nh];
            if (!h->fin && vm->exc == vm->return_signal) continue;
            r[h->reg] = vm->exc;
            vm->exc = V_UNDEF;
            pc = h->pc;
            goto resume;
        }
        if (!vm->error_line) vm->error_line = p->lines[pc < p->ncode ? pc : 0];
        f->pc = pc;
        return V_EXC;
    resume:;
    }
}
