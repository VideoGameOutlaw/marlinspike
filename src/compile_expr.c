/* Code generator, part two: expressions, destructuring and classes. */
#include "comp.h"

/* No assignments, calls, updates or other side effects: evaluating it later
   gives the same value as evaluating it now. */
int is_pure(Node *n) {
    if (!n) return 1;
    switch (n->k) {
    case N_NUM: case N_STR: case N_BOOL: case N_NULL: case N_THIS: case N_FUNC: return 1;
    case N_IDENT: return 1;
    case N_UNARY: return n->op != 102 && is_pure(n->a);
    case N_BINARY:
    case N_LOGICAL: return is_pure(n->a) && is_pure(n->b);
    case N_COND: return is_pure(n->a) && is_pure(n->b) && is_pure(n->c);
    default: return 0;
    }
}

int expr_any(FS *fs, Node *n) {
    if (n->k == N_IDENT && n->bind && !n->bind->captured && !n->bind->global && !n->bind->lexglobal &&
        n->bind->scope->fn == fs->fi && n->bind->reg >= 0) {
        Binding *b = n->bind;
        if (b->kind == VK_LET || b->kind == VK_CONST || b->kind == VK_CLASS) emit(fs, OP_CHECKTDZ, b->reg, kconst(fs, b->name));
        return b->reg;
    }
    int t = tmp(fs);
    expr(fs, n, t);
    return t;
}

static int binop(int punct) {
    switch (punct) {
    case P_PLUS: case P_PLUS_A: return OP_ADD;
    case P_MINUS: case P_MINUS_A: return OP_SUB;
    case P_STAR: case P_STAR_A: return OP_MUL;
    case P_SLASH: case P_SLASH_A: return OP_DIV;
    case P_PERCENT: case P_PERCENT_A: return OP_MOD;
    case P_EXP: case P_EXP_A: return OP_EXP;
    case P_AMP: case P_AMP_A: return OP_BAND;
    case P_PIPE: case P_PIPE_A: return OP_BOR;
    case P_CARET: case P_CARET_A: return OP_BXOR;
    case P_SHL: case P_SHL_A: return OP_SHL;
    case P_SHR: case P_SHR_A: return OP_SHR;
    case P_USHR: case P_USHR_A: return OP_USHR;
    case P_EQ: return OP_EQ;
    case P_NE: return OP_NE;
    case P_SEQ: return OP_SEQ;
    case P_SNE: return OP_SNE;
    case P_LT: return OP_LT;
    case P_LE: return OP_LE;
    case P_GT: return OP_GT;
    case P_GE: return OP_GE;
    case 200: return OP_INSTANCEOF;
    case 201: return OP_IN;
    default: return OP_NOP;
    }
}

static void callee_text(Node *n, Buf *b) {
    if (n->k == N_IDENT) buf_put_str(b, v_str(n->str));
    else if (n->k == N_THIS) buf_puts(b, "this");
    else if (n->k == N_MEMBER) {
        callee_text(n->a, b);
        buf_putc(b, '.');
        buf_put_str(b, v_str(n->str));
    } else if (n->k == N_CHAIN) callee_text(n->a, b);
    else buf_puts(b, "(intermediate value)");
}

static int name_const(FS *fs, Node *callee) {
    Buf b = {0};
    callee_text(callee, &b);
    if (callee->k == N_INDEX) {
        b.n = 0;
        callee_text(callee->a, &b);
        buf_puts(&b, "[...]");
    }
    int k = kconst(fs, str_from_utf8(fs->vm, b.p, b.n));
    free(b.p);
    return k;
}

static void chain_check(FS *fs, Node *n, int reg) {
    if ((n->flags & NF_OPTIONAL) && fs->chain) pl_add(fs->chain, emit(fs, OP_JNULLISH, reg, 0));
}

static int key_reg(FS *fs, Node *prop) {
    int k = tmp(fs);
    if (prop->flags & NF_COMPUTED) expr(fs, prop->a, k);
    else emit(fs, OP_LOADK, k, kconst(fs, prop->str));
    return k;
}

static int has_spread(NodeList *l) {
    for (int i = 0; i < l->n; i++)
        if (l->v[i]->k == N_SPREAD) return 1;
    return 0;
}

static void build_array(FS *fs, NodeList *l, int arr) {
    emit(fs, OP_NEWARR, arr);
    for (int i = 0; i < l->n; i++) {
        Node *e = l->v[i];
        int save = fs->tmp;
        if (e->k == N_HOLE) emit(fs, OP_AHOLE, arr);
        else if (e->k == N_SPREAD) emit(fs, OP_ASPREAD, arr, expr_any(fs, e->a));
        else emit(fs, OP_APUSH, arr, expr_any(fs, e));
        fs->tmp = save;
    }
}

/* Arguments in consecutive registers; returns the first, or -1 when the
   list has a spread and was built as an array in *arr. */
static int args_regs(FS *fs, NodeList *l, int *arr) {
    if (has_spread(l)) {
        *arr = tmp(fs);
        build_array(fs, l, *arr);
        return -1;
    }
    int base = fs->tmp;
    for (int i = 0; i < l->n; i++) tmp(fs);
    for (int i = 0; i < l->n; i++) {
        int save = fs->tmp;
        expr(fs, l->v[i], base + i);
        fs->tmp = save;
    }
    return base;
}

static void compile_call(FS *fs, Node *n, int dst) {
    int save = fs->tmp;
    int fnr = tmp(fs), thisr = tmp(fs);
    Node *c = n->a;
    if (c->k == N_MEMBER) {
        expr(fs, c->a, thisr);
        chain_check(fs, c, thisr);
        emit(fs, OP_GETPROP, fnr, thisr, kconst(fs, c->str), new_ic(fs, c->str));
    } else if (c->k == N_INDEX) {
        expr(fs, c->a, thisr);
        chain_check(fs, c, thisr);
        int k = expr_any(fs, c->b);
        emit(fs, OP_GETELEM, fnr, thisr, k);
    } else if (c->k == N_SUPERMEMBER) {
        load_this(fs, thisr);
        int k = tmp(fs);
        if (c->flags & NF_COMPUTED) expr(fs, c->a, k);
        else emit(fs, OP_LOADK, k, kconst(fs, atom_intern(fs->vm, c->a->str)));
        emit(fs, OP_GETSUPER, fnr, k, thisr);
    } else {
        expr(fs, c, fnr);
        emit(fs, OP_LOADU, thisr);
    }
    chain_check(fs, n, fnr);
    int arr = -1;
    int base = args_regs(fs, &n->list, &arr);
    fs->line = n->line;
    if (base >= 0) emit(fs, OP_CALL, dst, fnr, thisr, base, n->list.n, name_const(fs, c));
    else emit(fs, OP_CALLV, dst, fnr, thisr, arr, name_const(fs, c));
    fs->tmp = save;
}

static void compile_assign_target_get(FS *fs, Node *t, int dst, int *obj, int *key) {
    if (t->k == N_IDENT) get_var(fs, t, dst);
    else if (t->k == N_MEMBER) {
        *obj = tmp(fs);
        expr(fs, t->a, *obj);
        emit(fs, OP_GETPROP, dst, *obj, kconst(fs, t->str), new_ic(fs, t->str));
    } else {
        *obj = tmp(fs);
        expr(fs, t->a, *obj);
        *key = tmp(fs);
        expr(fs, t->b, *key);
        emit(fs, OP_GETELEM, dst, *obj, *key);
    }
}

static void compile_assign_target_set(FS *fs, Node *t, int src, int obj, int key) {
    if (t->k == N_IDENT) set_var(fs, t, src, 0);
    else if (t->k == N_MEMBER) emit(fs, OP_SETPROP, obj, kconst(fs, t->str), src, new_ic(fs, t->str));
    else emit(fs, OP_SETELEM, obj, key, src);
}

void assign_pattern(FS *fs, Node *pat, int src, int is_decl) {
    int save = fs->tmp;
    fs->line = pat->line ? pat->line : fs->line;
    switch (pat->k) {
    case N_IDENT: set_var(fs, pat, src, is_decl); break;
    case N_MEMBER: {
        int o = expr_any(fs, pat->a);
        emit(fs, OP_SETPROP, o, kconst(fs, pat->str), src, new_ic(fs, pat->str));
        break;
    }
    case N_INDEX: {
        int o = tmp(fs);
        expr(fs, pat->a, o);
        int k = expr_any(fs, pat->b);
        emit(fs, OP_SETELEM, o, k, src);
        break;
    }
    case N_ASSIGNPAT: {
        int t = tmp(fs), u = tmp(fs);
        emit(fs, OP_MOV, t, src);
        emit(fs, OP_LOADU, u);
        emit(fs, OP_SEQ, u, t, u);
        int j = emit(fs, OP_JF, u, 0);
        if (pat->b->k == N_FUNC && pat->b->fn->name == V_UNDEF && pat->a->k == N_IDENT) pat->b->fn->name = pat->a->str;
        expr(fs, pat->b, t);
        patch(fs, j, here(fs));
        assign_pattern(fs, pat->a, t, is_decl);
        break;
    }
    case N_ARRAYPAT: {
        int it = tmp(fs);
        emit(fs, OP_GETITER, it, src);
        for (int i = 0; i < pat->list.n; i++) {
            Node *e = pat->list.v[i];
            int s2 = fs->tmp, t = tmp(fs);
            if (e->k == N_REST) {
                emit(fs, OP_ITERREST, t, it);
                assign_pattern(fs, e->a, t, is_decl);
            } else {
                emit(fs, OP_ITERSTEP, t, it);
                if (e->k != N_HOLE) assign_pattern(fs, e, t, is_decl);
            }
            fs->tmp = s2;
        }
        emit(fs, OP_ITERCLOSE, it);
        break;
    }
    case N_OBJPAT: {
        int keys = -1;
        for (int i = 0; i < pat->list.n; i++)
            if (pat->list.v[i]->k == N_REST) {
                keys = tmp(fs);
                emit(fs, OP_NEWARR, keys);
            }
        for (int i = 0; i < pat->list.n; i++) {
            Node *pr = pat->list.v[i];
            int s2 = fs->tmp;
            if (pr->k == N_REST) {
                int t = tmp(fs);
                emit(fs, OP_OBJREST, t, src, keys);
                assign_pattern(fs, pr->a, t, is_decl);
            } else {
                int k = key_reg(fs, pr);
                if (keys >= 0) emit(fs, OP_APUSH, keys, k);
                int t = tmp(fs);
                emit(fs, OP_GETELEM, t, src, k);
                assign_pattern(fs, pr->b, t, is_decl);
            }
            fs->tmp = s2;
        }
        break;
    }
    default: cerr(fs, "Invalid destructuring assignment target"); break;
    }
    fs->tmp = save;
}

static void compile_update(FS *fs, Node *n, int dst) {
    int save = fs->tmp;
    int obj = -1, key = -1;
    int cur = tmp(fs);
    compile_assign_target_get(fs, n->a, cur, &obj, &key);
    int op = n->op == P_INC ? OP_INC : OP_DEC;
    if (n->flags & NF_PREFIX) {
        emit(fs, op, dst, cur);
        compile_assign_target_set(fs, n->a, dst, obj, key);
    } else {
        emit(fs, OP_POS, dst, cur);
        int nv = tmp(fs);
        emit(fs, op, nv, dst);
        compile_assign_target_set(fs, n->a, nv, obj, key);
    }
    fs->tmp = save;
}

static void compile_assign(FS *fs, Node *n, int dst) {
    int save = fs->tmp;
    Node *t = n->a;
    if (n->op == P_ASSIGN) {
        if (t->k == N_IDENT) {
            if ((n->b->k == N_FUNC && n->b->fn->name == V_UNDEF)) n->b->fn->name = t->str;
            expr(fs, n->b, dst);
            set_var(fs, t, dst, 0);
        } else if (t->k == N_MEMBER) {
            int o = is_pure(n->b) ? expr_any(fs, t->a) : (expr(fs, t->a, tmp(fs)), fs->tmp - 1);
            expr(fs, n->b, dst);
            emit(fs, OP_SETPROP, o, kconst(fs, t->str), dst, new_ic(fs, t->str));
        } else if (t->k == N_INDEX) {
            int o = tmp(fs);
            expr(fs, t->a, o);
            int k = tmp(fs);
            expr(fs, t->b, k);
            expr(fs, n->b, dst);
            emit(fs, OP_SETELEM, o, k, dst);
        } else {
            expr(fs, n->b, dst);
            assign_pattern(fs, t, dst, 0);
        }
        fs->tmp = save;
        return;
    }
    int obj = -1, key = -1;
    compile_assign_target_get(fs, t, dst, &obj, &key);
    if (n->op == P_AND_A || n->op == P_OR_A || n->op == P_NULLISH_A) {
        int j;
        if (n->op == P_AND_A) j = emit(fs, OP_JF, dst, 0);
        else if (n->op == P_OR_A) j = emit(fs, OP_JT, dst, 0);
        else {
            int skip = emit(fs, OP_JNULLISH, dst, 0);
            j = emit(fs, OP_JMP, 0);
            patch(fs, skip, here(fs));
        }
        expr(fs, n->b, dst);
        compile_assign_target_set(fs, t, dst, obj, key);
        patch(fs, j, here(fs));
    } else {
        int r = expr_any(fs, n->b);
        emit(fs, binop(n->op), dst, dst, r);
        compile_assign_target_set(fs, t, dst, obj, key);
    }
    fs->tmp = save;
}

static void compile_yield_star(FS *fs, Node *n, int dst) {
    int save = fs->tmp;
    int it = tmp(fs), sent = tmp(fs), fn = tmp(fs), res = tmp(fs), v = tmp(fs);
    expr(fs, n->a, v);
    emit(fs, OP_GETITER, it, v);
    emit(fs, OP_GETPROP, fn, it, kconst(fs, A.next), new_ic(fs, A.next));
    emit(fs, OP_LOADU, sent);
    int top = here(fs);
    emit(fs, OP_CALL, res, fn, it, sent, 1, kconst(fs, A.next));
    emit(fs, OP_GETPROP, v, res, kconst(fs, A.done), new_ic(fs, A.done));
    int j = emit(fs, OP_JT, v, 0);
    emit(fs, OP_GETPROP, v, res, kconst(fs, A.value), new_ic(fs, A.value));
    emit(fs, OP_YIELD, sent, v);
    emit(fs, OP_JMP, top);
    patch(fs, j, here(fs));
    emit(fs, OP_GETPROP, dst, res, kconst(fs, A.value), new_ic(fs, A.value));
    fs->tmp = save;
}

void compile_class(FS *fs, Node *n, int dst) {
    int save = fs->tmp;
    int parent = -1;
    if (n->a) {
        parent = tmp(fs);
        expr(fs, n->a, parent);
    }
    if (n->b->fn->name == V_UNDEF || n->b->fn->name == KW.constructor) n->b->fn->name = n->str != V_UNDEF ? n->str : A.empty;
    emit(fs, OP_CLOSURE, dst, compile_function(fs, n->b->fn));
    int proto = tmp(fs);
    emit(fs, OP_CLASS, proto, dst, parent >= 0 ? parent : dst, parent >= 0);
    for (int i = 0; i < n->list.n; i++) {
        Node *m = n->list.v[i];
        int s2 = fs->tmp;
        int target = (m->flags & NF_STATIC) ? dst : proto;
        int k = key_reg(fs, m);
        int f = tmp(fs);
        fs->line = m->line;
        emit(fs, OP_CLOSURE, f, compile_function(fs, m->b->fn));
        int op = m->kind == PK_GET ? OP_DEFGET : m->kind == PK_SET ? OP_DEFSET : OP_DEFMETHOD;
        emit(fs, op, target, k, f, 0);
        fs->tmp = s2;
    }
    fs->tmp = save;
}

void expr(FS *fs, Node *n, int dst) {
    if (fs->err[0]) return;
    int save = fs->tmp;
    if (n->line) fs->line = n->line;
    switch (n->k) {
    case N_NUM: {
        double d = n->num;
        if (d > -1e9 && d < 1e9 && d == (double)(int32_t)d && !(d == 0 && 1 / d < 0)) emit(fs, OP_LOADI, dst, (int32_t)d);
        else emit(fs, OP_LOADK, dst, knum(fs, d));
        break;
    }
    case N_STR: emit(fs, OP_LOADK, dst, kconst(fs, n->str)); break;
    case N_BOOL: emit(fs, n->num ? OP_LOADTRUE : OP_LOADFALSE, dst); break;
    case N_NULL: emit(fs, OP_LOADNULL, dst); break;
    case N_TEMPLATE: {
        emit(fs, OP_LOADK, dst, kconst(fs, n->list.v[0]->str));
        for (int i = 1; i < n->list.n; i++) {
            Node *x = n->list.v[i];
            int t = tmp(fs);
            if (x->k == N_STR) {
                if (!v_str(x->str)->len) {
                    fs->tmp--;
                    continue;
                }
                emit(fs, OP_LOADK, t, kconst(fs, x->str));
            } else {
                expr(fs, x, t);
                emit(fs, OP_TOSTR, t, t);
            }
            emit(fs, OP_ADD, dst, dst, t);
            fs->tmp--;
        }
        break;
    }
    case N_IDENT:
        if (!n->bind && n->str == A.undefined) emit(fs, OP_LOADU, dst);
        else get_var(fs, n, dst);
        break;
    case N_THIS: load_this(fs, dst); break;
    case N_ARRAY: build_array(fs, &n->list, dst); break;
    case N_OBJECT: {
        int o = tmp(fs);
        emit(fs, OP_NEWOBJ, o);
        for (int i = 0; i < n->list.n; i++) {
            Node *pr = n->list.v[i];
            int s2 = fs->tmp;
            if (pr->kind == PK_SPREAD) {
                emit(fs, OP_COPYPROPS, o, expr_any(fs, pr->b));
            } else {
                int k = key_reg(fs, pr);
                int v = tmp(fs);
                if (pr->kind == PK_INIT || pr->kind == PK_SHORTHAND) {
                    expr(fs, pr->b, v);
                    emit(fs, OP_DEFFIELD, o, k, v);
                } else {
                    emit(fs, OP_CLOSURE, v, compile_function(fs, pr->b->fn));
                    emit(fs, pr->kind == PK_GET ? OP_DEFGET : pr->kind == PK_SET ? OP_DEFSET : OP_DEFMETHOD, o, k, v, 1);
                }
            }
            fs->tmp = s2;
        }
        emit(fs, OP_MOV, dst, o);
        break;
    }
    case N_FUNC: emit(fs, OP_CLOSURE, dst, compile_function(fs, n->fn)); break;
    case N_CLASS: compile_class(fs, n, dst); break;
    case N_UNARY: {
        if (n->op == 100 && n->a->k == N_IDENT && !n->a->bind) {
            emit(fs, OP_TYPEOFGLOBAL, dst, kconst(fs, n->a->str));
            break;
        }
        if (n->op == 102) {
            Node *a = n->a;
            if (a->k == N_CHAIN) a = a->a;
            if (a->k == N_MEMBER || a->k == N_INDEX) {
                int o = tmp(fs);
                expr(fs, a->a, o);
                int k = tmp(fs);
                if (a->k == N_MEMBER) emit(fs, OP_LOADK, k, kconst(fs, a->str));
                else expr(fs, a->b, k);
                emit(fs, OP_DELPROP, dst, o, k);
            } else if (a->k == N_IDENT) {
                emit(fs, a->bind ? OP_LOADFALSE : OP_LOADTRUE, dst);
            } else {
                expr(fs, a, dst);
                emit(fs, OP_LOADTRUE, dst);
            }
            break;
        }
        int r = expr_any(fs, n->a);
        switch (n->op) {
        case P_BANG: emit(fs, OP_NOT, dst, r); break;
        case P_MINUS: emit(fs, OP_NEG, dst, r); break;
        case P_PLUS: emit(fs, OP_POS, dst, r); break;
        case P_TILDE: emit(fs, OP_BNOT, dst, r); break;
        case 100: emit(fs, OP_TYPEOF, dst, r); break;
        default: emit(fs, OP_LOADU, dst); break;
        }
        break;
    }
    case N_UPDATE: compile_update(fs, n, dst); break;
    case N_BINARY: {
        int l;
        if (is_pure(n->b)) l = expr_any(fs, n->a);
        else {
            l = tmp(fs);
            expr(fs, n->a, l);
        }
        int r = expr_any(fs, n->b);
        fs->line = n->line;
        if (n->op == 201) emit(fs, OP_IN, dst, l, r);
        else emit(fs, binop(n->op), dst, l, r);
        break;
    }
    case N_LOGICAL: {
        expr(fs, n->a, dst);
        int j;
        if (n->op == P_AND) j = emit(fs, OP_JF, dst, 0);
        else if (n->op == P_OR) j = emit(fs, OP_JT, dst, 0);
        else {
            int skip = emit(fs, OP_JNULLISH, dst, 0);
            j = emit(fs, OP_JMP, 0);
            patch(fs, skip, here(fs));
        }
        expr(fs, n->b, dst);
        patch(fs, j, here(fs));
        break;
    }
    case N_ASSIGN: compile_assign(fs, n, dst); break;
    case N_COND: {
        int c = expr_any(fs, n->a);
        int j = emit(fs, OP_JF, c, 0);
        fs->tmp = save;
        expr(fs, n->b, dst);
        int j2 = emit(fs, OP_JMP, 0);
        patch(fs, j, here(fs));
        expr(fs, n->c, dst);
        patch(fs, j2, here(fs));
        break;
    }
    case N_CALL: compile_call(fs, n, dst); break;
    case N_NEW: {
        int c = tmp(fs);
        expr(fs, n->a, c);
        int arr = -1;
        int base = args_regs(fs, &n->list, &arr);
        fs->line = n->line;
        if (base >= 0) emit(fs, OP_NEW, dst, c, base, n->list.n, name_const(fs, n->a));
        else emit(fs, OP_NEWV, dst, c, arr, name_const(fs, n->a));
        break;
    }
    case N_MEMBER: {
        int o = expr_any(fs, n->a);
        chain_check(fs, n, o);
        emit(fs, OP_GETPROP, dst, o, kconst(fs, n->str), new_ic(fs, n->str));
        break;
    }
    case N_INDEX: {
        int o;
        if (is_pure(n->b)) o = expr_any(fs, n->a);
        else {
            o = tmp(fs);
            expr(fs, n->a, o);
        }
        chain_check(fs, n, o);
        int k = expr_any(fs, n->b);
        emit(fs, OP_GETELEM, dst, o, k);
        break;
    }
    case N_SUPERMEMBER: {
        int k = tmp(fs);
        if (n->flags & NF_COMPUTED) expr(fs, n->a, k);
        else emit(fs, OP_LOADK, k, kconst(fs, atom_intern(fs->vm, n->a->str)));
        int th = tmp(fs);
        load_this(fs, th);
        emit(fs, OP_GETSUPER, dst, k, th);
        break;
    }
    case N_SUPERCALL: {
        int arr = -1;
        int base = args_regs(fs, &n->list, &arr);
        if (base >= 0) emit(fs, OP_SUPERCALL, dst, base, n->list.n);
        else emit(fs, OP_SUPERCALLV, dst, arr);
        break;
    }
    case N_SEQ:
        for (int i = 0; i < n->list.n; i++) {
            expr(fs, n->list.v[i], dst);
            fs->tmp = save;
        }
        break;
    case N_YIELD:
        if (n->flags & NF_DELEGATE) compile_yield_star(fs, n, dst);
        else {
            int v = tmp(fs);
            if (n->a) expr(fs, n->a, v);
            else emit(fs, OP_LOADU, v);
            emit(fs, OP_YIELD, dst, v);
        }
        break;
    case N_AWAIT: {
        int v = expr_any(fs, n->a);
        emit(fs, OP_AWAIT, dst, v);
        break;
    }
    case N_CHAIN: {
        PatchList pl = {0};
        PatchList *saved = fs->chain;
        fs->chain = &pl;
        expr(fs, n->a, dst);
        fs->chain = saved;
        if (pl.n) {
            int j = emit(fs, OP_JMP, 0);
            pl_patch(fs, &pl, here(fs));
            emit(fs, OP_LOADU, dst);
            patch(fs, j, here(fs));
        }
        break;
    }
    case N_NEWTARGET: cerr(fs, "new.target is not supported"); break;
    default: cerr(fs, "unsupported expression"); break;
    }
    fs->tmp = save;
}
