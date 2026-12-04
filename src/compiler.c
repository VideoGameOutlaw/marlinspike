/* Code generator, part one: emission helpers, variables, statements,
   functions and the compile entry point. Registers 0..n-1 hold the formal
   parameters, register n holds `this`, then come locals (never reused) and
   expression temporaries (a stack above the locals). */
#include "comp.h"

int resolve_program(Parser *p, Node *prog);

int here(FS *fs) { return fs->ncode; }

int emit(FS *fs, int op, ...) {
    const char *ops = op_operands[op];
    int n = 1 + (int)strlen(ops);
    if (fs->ncode + n > fs->ccode) {
        fs->ccode = fs->ccode ? fs->ccode * 2 : 256;
        while (fs->ncode + n > fs->ccode) fs->ccode *= 2;
        fs->code = (int32_t *)realloc(fs->code, sizeof(int32_t) * (size_t)fs->ccode);
        fs->lines = (int32_t *)realloc(fs->lines, sizeof(int32_t) * (size_t)fs->ccode);
    }
    int at = fs->ncode;
    fs->lines[fs->ncode] = fs->line;
    fs->code[fs->ncode++] = op;
    va_list ap;
    va_start(ap, op);
    for (int i = 1; i < n; i++) {
        fs->lines[fs->ncode] = fs->line;
        fs->code[fs->ncode++] = va_arg(ap, int);
    }
    va_end(ap);
    return at;
}

/* Jump operands are always the last operand of the instruction. */
void patch(FS *fs, int at, int target) {
    int n = (int)strlen(op_operands[fs->code[at]]);
    fs->code[at + n] = target;
}

void pl_add(PatchList *l, int at) {
    if (l->n == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 8;
        l->v = (int *)realloc(l->v, sizeof(int) * (size_t)l->cap);
    }
    l->v[l->n++] = at;
}

void pl_patch(FS *fs, PatchList *l, int target) {
    for (int i = 0; i < l->n; i++) patch(fs, l->v[i], target);
    free(l->v);
    l->v = NULL;
    l->n = l->cap = 0;
}

int kconst(FS *fs, Value v) {
    for (int i = 0; i < fs->nconsts; i++) {
        Value c = fs->consts[i];
        if (c == v) return i;
        if (v_isstr(c) && v_isstr(v) && v_str(c)->atom == v_str(v)->atom && str_eq(v_str(c), v_str(v))) return i;
    }
    if (fs->nconsts == fs->cconsts) {
        fs->cconsts = fs->cconsts ? fs->cconsts * 2 : 16;
        fs->consts = (Value *)realloc(fs->consts, sizeof(Value) * (size_t)fs->cconsts);
    }
    fs->consts[fs->nconsts] = v;
    return fs->nconsts++;
}

int knum(FS *fs, double d) { return kconst(fs, v_mknum(d)); }

int new_ic(FS *fs, Value name) {
    if (fs->nics == fs->cics) {
        fs->cics = fs->cics ? fs->cics * 2 : 8;
        fs->ics = (IC *)realloc(fs->ics, sizeof(IC) * (size_t)fs->cics);
    }
    IC *ic = &fs->ics[fs->nics];
    memset(ic, 0, sizeof *ic);
    ic->name = name;
    ic->line = (uint32_t)fs->line;
    return fs->nics++;
}

int tmp(FS *fs) {
    int r = fs->tmp++;
    if (fs->tmp > fs->maxreg) fs->maxreg = fs->tmp;
    return r;
}

static int local(FS *fs) {
    int r = fs->tmp > fs->nlocals ? fs->tmp : fs->nlocals;
    fs->nlocals = r + 1;
    if (fs->tmp < fs->nlocals) fs->tmp = fs->nlocals;
    if (fs->tmp > fs->maxreg) fs->maxreg = fs->tmp;
    return r;
}

void cerr(FS *fs, const char *msg) {
    if (!fs->err[0]) {
        ms_snprintf(fs->err, 256, "SyntaxError: %s", msg);
        *fs->errline = fs->line;
    }
}

int fs_upval(FS *fs, Binding *b) {
    for (int i = 0; i < fs->ncaps; i++)
        if (fs->capb[i] == b) return i;
    if (fs->ncaps == 255) {
        cerr(fs, "too many captured variables");
        return 0;
    }
    uint16_t d;
    if (b->scope->fn == fs->parent->fi) d = (uint16_t)(0x8000 | b->reg);
    else d = (uint16_t)fs_upval(fs->parent, b);
    fs->caps[fs->ncaps] = d;
    fs->capb[fs->ncaps] = b;
    return fs->ncaps++;
}

static void tdz_check(FS *fs, Binding *b, int reg) {
    if (b->kind == VK_LET || b->kind == VK_CONST || b->kind == VK_CLASS) emit(fs, OP_CHECKTDZ, reg, kconst(fs, b->name));
}

void get_var(FS *fs, Node *id, int dst) {
    Binding *b = id->bind;
    if (!b || b->global || b->lexglobal) {
        emit(fs, OP_GETGLOBAL, dst, kconst(fs, id->str), new_ic(fs, id->str));
        return;
    }
    if (b->scope->fn == fs->fi) {
        if (b->captured) emit(fs, OP_GETCELL, dst, b->reg);
        else if (dst != b->reg) emit(fs, OP_MOV, dst, b->reg);
    } else {
        emit(fs, OP_GETUP, dst, fs_upval(fs, b));
    }
    tdz_check(fs, b, dst);
}

void set_var(FS *fs, Node *id, int src, int is_init) {
    Binding *b = id->bind;
    if (!b || b->global || b->lexglobal) {
        if (is_init && b && b->lexglobal) emit(fs, OP_INITLEX, kconst(fs, id->str), src);
        else if (is_init && b && b->global) emit(fs, OP_DEFGLOBAL, kconst(fs, id->str), src, 1);
        else emit(fs, OP_SETGLOBAL, kconst(fs, id->str), src, new_ic(fs, id->str));
        return;
    }
    if (!is_init && (b->kind == VK_LET || b->kind == VK_CONST || b->kind == VK_CLASS)) {
        int save = fs->tmp, t = tmp(fs);
        get_var(fs, id, t); /* TDZ check */
        fs->tmp = save < fs->nlocals ? fs->nlocals : save;
    }
    if (!is_init && b->kind == VK_CONST) {
        emit(fs, OP_THROWERR, E_TYPE, kconst(fs, str_cstr(fs->vm, "Assignment to constant variable.")));
        return;
    }
    if (b->scope->fn == fs->fi) {
        if (b->captured) emit(fs, OP_SETCELL, b->reg, src);
        else if (src != b->reg) emit(fs, OP_MOV, b->reg, src);
    } else {
        emit(fs, OP_SETUP, fs_upval(fs, b), src);
    }
}

void load_this(FS *fs, int dst) {
    FuncInfo *o = fs->fi;
    while (o && (o->flags & PF_ARROW)) o = o->parent;
    if (!o || o->is_script) {
        emit(fs, OP_LOADU, dst);
        return;
    }
    Binding *b = o->this_bind;
    if (o == fs->fi) {
        if (b->captured) emit(fs, OP_GETCELL, dst, fs->this_reg);
        else emit(fs, OP_MOV, dst, fs->this_reg);
    } else {
        emit(fs, OP_GETUP, dst, fs_upval(fs, b));
    }
    if (o->flags & PF_DERIVED) emit(fs, OP_CHECKTHIS, dst);
}

/* Assign registers to the bindings of a scope and initialise them. */
static void enter_scope(FS *fs, Scope *s) {
    if (!s) return;
    for (Binding *b = s->binds; b; b = b->next) {
        if (b->global || b->lexglobal) continue;
        if (b->kind == VK_PARAM && b->reg >= 0) continue;
        b->reg = local(fs);
        int lex = b->kind == VK_LET || b->kind == VK_CONST || b->kind == VK_CLASS;
        if (b->captured) emit(fs, OP_NEWCELL, b->reg, lex);
        else if (lex) emit(fs, OP_LOADHOLE, b->reg);
        else emit(fs, OP_LOADU, b->reg);
    }
}

static void hoist_functions(FS *fs, NodeList *stmts) {
    for (int i = 0; i < stmts->n; i++) {
        Node *n = stmts->v[i];
        if (n->k != N_FUNCDECL) continue;
        fs->line = n->line;
        int save = fs->tmp, t = tmp(fs);
        emit(fs, OP_CLOSURE, t, compile_function(fs, n->fn));
        Node id = *n;
        id.k = N_IDENT;
        id.str = n->fn->name;
        set_var(fs, &id, t, 1);
        fs->tmp = save < fs->nlocals ? fs->nlocals : save;
    }
}

static void declare_globals(FS *fs, Scope *s, int lexical) {
    for (Binding *b = s->binds; b; b = b->next) {
        if (lexical && b->lexglobal) {
            int t = tmp(fs);
            emit(fs, OP_LOADHOLE, t);
            emit(fs, OP_DEFLEX, kconst(fs, b->name), t, b->kind == VK_CONST);
            fs->tmp--;
        } else if (!lexical && b->global && b->kind == VK_VAR) {
            int t = tmp(fs);
            emit(fs, OP_LOADU, t);
            emit(fs, OP_DEFGLOBAL, kconst(fs, b->name), t, 0);
            fs->tmp--;
        }
    }
}

static void stmt_list(FS *fs, NodeList *l) {
    for (int i = 0; i < l->n && !fs->err[0]; i++) compile_stmt(fs, l->v[i]);
}

static Loop *push_loop(FS *fs, Loop *L, Value *labels, int nlabels, int is_loop) {
    memset(L, 0, sizeof *L);
    L->prev = fs->loop;
    for (int i = 0; i < nlabels && i < 4; i++) L->labels[L->nlabels++] = labels[i];
    L->is_loop = is_loop;
    L->brk_h = L->cont_h = fs->hdepth;
    L->brk_f = L->cont_f = fs->nfin;
    fs->loop = L;
    return L;
}

static int g_repl;
static Value pending_labels[4];
static int npending;

void compile_jump_out(FS *fs, Loop *L, int is_continue) {
    int th = is_continue ? L->cont_h : L->brk_h;
    int tf = is_continue ? L->cont_f : L->brk_f;
    int h = fs->hdepth;
    for (int i = fs->nfin - 1; i >= tf; i--) {
        Fin *f = fs->fin[i];
        if (h > f->hdepth) emit(fs, OP_ENDTRY, h - f->hdepth);
        h = f->hdepth;
        if (f->kind == FIN_FOROF) {
            emit(fs, OP_ITERCLOSE, f->iter_reg);
            continue;
        }
        int id = -1;
        for (int j = 0; j < f->nj; j++)
            if (f->jt[j] == L && f->jcont[j] == is_continue) id = j;
        if (id < 0) {
            if (f->nj == 16) {
                cerr(fs, "too many jumps out of one finally block");
                return;
            }
            id = f->nj++;
            f->jt[id] = L;
            f->jcont[id] = is_continue;
        }
        emit(fs, OP_LOADI, f->kind_reg, 3 + id);
        pl_add(&f->entry, emit(fs, OP_JMP, 0));
        return;
    }
    if (h > th) emit(fs, OP_ENDTRY, h - th);
    pl_add(is_continue ? &L->cont : &L->brk, emit(fs, OP_JMP, 0));
}

void compile_return(FS *fs, int reg) {
    int h = fs->hdepth;
    for (int i = fs->nfin - 1; i >= 0; i--) {
        Fin *f = fs->fin[i];
        if (h > f->hdepth) emit(fs, OP_ENDTRY, h - f->hdepth);
        h = f->hdepth;
        if (f->kind == FIN_FOROF) {
            emit(fs, OP_ITERCLOSE, f->iter_reg);
            continue;
        }
        emit(fs, OP_MOV, f->val_reg, reg);
        emit(fs, OP_LOADI, f->kind_reg, 2);
        pl_add(&f->entry, emit(fs, OP_JMP, 0));
        return;
    }
    emit(fs, OP_RET, reg);
}

static void compile_loop_body_scope_copy(FS *fs, Scope *s) {
    /* per-iteration bindings: give captured loop variables a fresh cell */
    if (!s) return;
    for (Binding *b = s->binds; b; b = b->next)
        if (b->captured && b->reg >= 0) {
            int save = fs->tmp, t = tmp(fs);
            emit(fs, OP_GETCELL, t, b->reg);
            emit(fs, OP_NEWCELL, b->reg, 0);
            emit(fs, OP_SETCELL, b->reg, t);
            fs->tmp = save < fs->nlocals ? fs->nlocals : save;
        }
}

static void compile_for_in_of(FS *fs, Node *n, Value *labels, int nl) {
    int of = n->k == N_FOROF;
    int obj = local(fs), iter = local(fs), val = local(fs);
    expr(fs, n->b, obj);
    emit(fs, of ? OP_GETITER : OP_FORIN, iter, obj);
    Loop L;
    push_loop(fs, &L, labels, nl, 1);
    Fin f;
    memset(&f, 0, sizeof f);
    int try_at = -1, exc = -1;
    if (of) {
        exc = local(fs);
        try_at = emit(fs, OP_TRY, exc, 1, 0);
        f.kind = FIN_FOROF;
        f.iter_reg = iter;
        f.hdepth = fs->hdepth;
        fs->hdepth++;
        fs->fin[fs->nfin++] = &f;
    }
    L.cont_h = fs->hdepth;
    L.cont_f = fs->nfin;
    int top = here(fs);
    int next = emit(fs, OP_ITERNEXT, val, iter, 0);
    enter_scope(fs, n->scope);
    Node *lhs = n->a;
    if (lhs->k == N_VAR) assign_pattern(fs, lhs->list.v[0]->a, val, 1);
    else assign_pattern(fs, lhs, val, 0);
    compile_stmt(fs, n->c);
    pl_patch(fs, &L.cont, here(fs));
    emit(fs, OP_JMP, top);
    patch(fs, next, here(fs));
    if (of) {
        fs->nfin--;
        fs->hdepth--;
        emit(fs, OP_ENDTRY, 1);
        int j = emit(fs, OP_JMP, 0);
        patch(fs, try_at, here(fs));
        emit(fs, OP_ITERCLOSE, iter);
        emit(fs, OP_THROW, exc);
        patch(fs, j, here(fs));
    }
    pl_patch(fs, &L.brk, here(fs));
    fs->loop = L.prev;
}

static void compile_try(FS *fs, Node *n) {
    Fin f;
    memset(&f, 0, sizeof f);
    int fin_try = -1;
    if (n->d) {
        f.kind = FIN_TRY;
        f.kind_reg = local(fs);
        f.val_reg = local(fs);
        f.hdepth = fs->hdepth;
        fin_try = emit(fs, OP_TRY, f.val_reg, 1, 0);
        fs->hdepth++;
        fs->fin[fs->nfin++] = &f;
    }
    if (n->c) {
        int exc = local(fs);
        int t = emit(fs, OP_TRY, exc, 0, 0);
        fs->hdepth++;
        compile_stmt(fs, n->a);
        fs->hdepth--;
        emit(fs, OP_ENDTRY, 1);
        int j = emit(fs, OP_JMP, 0);
        patch(fs, t, here(fs));
        enter_scope(fs, n->scope);
        if (n->b) assign_pattern(fs, n->b, exc, 1);
        compile_stmt(fs, n->c);
        patch(fs, j, here(fs));
    } else {
        compile_stmt(fs, n->a);
    }
    if (n->d) {
        fs->nfin--;
        fs->hdepth--;
        emit(fs, OP_ENDTRY, 1);
        emit(fs, OP_LOADI, f.kind_reg, 0);
        int j = emit(fs, OP_JMP, 0);
        patch(fs, fin_try, here(fs));
        emit(fs, OP_LOADI, f.kind_reg, 1);
        patch(fs, j, here(fs));
        pl_patch(fs, &f.entry, here(fs));
        compile_stmt(fs, n->d);
        int k1 = emit(fs, OP_JEQI, f.kind_reg, 1, 0);
        int k2 = emit(fs, OP_JEQI, f.kind_reg, 2, 0);
        int kj[16];
        for (int i = 0; i < f.nj; i++) kj[i] = emit(fs, OP_JEQI, f.kind_reg, 3 + i, 0);
        int done = emit(fs, OP_JMP, 0);
        patch(fs, k1, here(fs));
        emit(fs, OP_THROW, f.val_reg);
        patch(fs, k2, here(fs));
        compile_return(fs, f.val_reg);
        for (int i = 0; i < f.nj; i++) {
            patch(fs, kj[i], here(fs));
            compile_jump_out(fs, f.jt[i], f.jcont[i]);
        }
        patch(fs, done, here(fs));
    }
}

void compile_stmt(FS *fs, Node *n) {
    if (fs->err[0]) return;
    fs->line = n->line;
    int save = fs->tmp;
    Value labels[4];
    int nl = 0;
    if (n->k == N_FOR || n->k == N_WHILE || n->k == N_DOWHILE || n->k == N_FORIN || n->k == N_FOROF || n->k == N_SWITCH) {
        nl = npending;
        memcpy(labels, pending_labels, sizeof(Value) * (size_t)nl);
        npending = 0;
    } else if (n->k != N_LABELED) npending = 0;
    switch (n->k) {
    case N_EMPTY: break;
    case N_EXPR: {
        int t = tmp(fs);
        expr(fs, n->a, t);
        break;
    }
    case N_VAR:
        for (int i = 0; i < n->list.n; i++) {
            Node *d = n->list.v[i];
            fs->line = d->line;
            if (!d->b) {
                if (n->kind == VK_VAR) continue;
                int t = tmp(fs);
                emit(fs, OP_LOADU, t);
                assign_pattern(fs, d->a, t, 1);
                fs->tmp = save < fs->nlocals ? fs->nlocals : save;
                continue;
            }
            int t = tmp(fs);
            expr(fs, d->b, t);
            if (d->a->k == N_IDENT && d->b->k == N_FUNC && d->b->fn->name == V_UNDEF) d->b->fn->name = d->a->str;
            assign_pattern(fs, d->a, t, n->kind != VK_VAR || d->a->k != N_IDENT ? 1 : 0);
            fs->tmp = save < fs->nlocals ? fs->nlocals : save;
        }
        break;
    case N_FUNCDECL: break; /* hoisted */
    case N_CLASSDECL: {
        int t = tmp(fs);
        compile_class(fs, n, t);
        Node id = *n;
        id.k = N_IDENT;
        id.bind = n->bind;
        set_var(fs, &id, t, 1);
        break;
    }
    case N_RETURN: {
        int t = tmp(fs);
        if (n->a) expr(fs, n->a, t);
        else emit(fs, OP_LOADU, t);
        compile_return(fs, t);
        break;
    }
    case N_IF: {
        int t = expr_any(fs, n->a);
        int j = emit(fs, OP_JF, t, 0);
        fs->tmp = save < fs->nlocals ? fs->nlocals : save;
        compile_stmt(fs, n->b);
        if (n->c) {
            int j2 = emit(fs, OP_JMP, 0);
            patch(fs, j, here(fs));
            compile_stmt(fs, n->c);
            patch(fs, j2, here(fs));
        } else patch(fs, j, here(fs));
        break;
    }
    case N_BLOCK:
        enter_scope(fs, n->scope);
        hoist_functions(fs, &n->list);
        stmt_list(fs, &n->list);
        break;
    case N_WHILE:
    case N_DOWHILE: {
        Loop L;
        push_loop(fs, &L, labels, nl, 1);
        int top = here(fs);
        int j = -1;
        if (n->k == N_WHILE) {
            int t = expr_any(fs, n->a);
            j = emit(fs, OP_JF, t, 0);
            fs->tmp = save < fs->nlocals ? fs->nlocals : save;
            compile_stmt(fs, n->b);
            pl_patch(fs, &L.cont, here(fs));
            emit(fs, OP_JMP, top);
            patch(fs, j, here(fs));
        } else {
            compile_stmt(fs, n->b);
            pl_patch(fs, &L.cont, here(fs));
            int t = expr_any(fs, n->a);
            emit(fs, OP_JT, t, top);
            fs->tmp = save < fs->nlocals ? fs->nlocals : save;
        }
        pl_patch(fs, &L.brk, here(fs));
        fs->loop = L.prev;
        break;
    }
    case N_FOR: {
        enter_scope(fs, n->scope);
        if (n->a) {
            if (n->a->k == N_VAR) compile_stmt(fs, n->a);
            else {
                int t = tmp(fs);
                expr(fs, n->a, t);
                fs->tmp = save < fs->nlocals ? fs->nlocals : save;
            }
        }
        Loop L;
        push_loop(fs, &L, labels, nl, 1);
        int top = here(fs);
        int j = -1;
        if (n->b) {
            int t = expr_any(fs, n->b);
            j = emit(fs, OP_JF, t, 0);
            fs->tmp = save < fs->nlocals ? fs->nlocals : save;
        }
        compile_stmt(fs, n->d);
        pl_patch(fs, &L.cont, here(fs));
        compile_loop_body_scope_copy(fs, n->scope);
        if (n->c) {
            int t = tmp(fs);
            expr(fs, n->c, t);
            fs->tmp = save < fs->nlocals ? fs->nlocals : save;
        }
        emit(fs, OP_JMP, top);
        if (j >= 0) patch(fs, j, here(fs));
        pl_patch(fs, &L.brk, here(fs));
        fs->loop = L.prev;
        break;
    }
    case N_FORIN:
    case N_FOROF: compile_for_in_of(fs, n, labels, nl); break;
    case N_BREAK:
    case N_CONTINUE: {
        int cont = n->k == N_CONTINUE;
        Loop *L = fs->loop;
        for (; L; L = L->prev) {
            if (n->str != V_UNDEF) {
                int hit = 0;
                for (int i = 0; i < L->nlabels; i++) hit |= L->labels[i] == n->str;
                if (hit) break;
            } else if (cont ? L->is_loop == 1 : L->is_loop != 0) break;
        }
        if (!L || (cont && L->is_loop != 1)) {
            cerr(fs, n->str != V_UNDEF ? "Undefined label" : cont ? "Illegal continue statement: no surrounding iteration statement" : "Illegal break statement");
            break;
        }
        compile_jump_out(fs, L, cont);
        break;
    }
    case N_THROW: {
        int t = expr_any(fs, n->a);
        emit(fs, OP_THROW, t);
        break;
    }
    case N_TRY: compile_try(fs, n); break;
    case N_SWITCH: {
        int d = local(fs);
        expr(fs, n->a, d);
        enter_scope(fs, n->scope);
        for (int i = 0; i < n->list.n; i++) hoist_functions(fs, &n->list.v[i]->list);
        Loop L;
        push_loop(fs, &L, labels, nl, 2);
        int jumps[256], dflt = -1;
        if (n->list.n > 256) {
            cerr(fs, "too many cases");
            break;
        }
        for (int i = 0; i < n->list.n; i++) {
            Node *c = n->list.v[i];
            if (!c->a) {
                dflt = i;
                continue;
            }
            int t = tmp(fs);
            expr(fs, c->a, t);
            emit(fs, OP_SEQ, t, d, t);
            jumps[i] = emit(fs, OP_JT, t, 0);
            fs->tmp = save < fs->nlocals ? fs->nlocals : save;
        }
        int jend = emit(fs, OP_JMP, 0);
        for (int i = 0; i < n->list.n; i++) {
            Node *c = n->list.v[i];
            if (i == dflt) patch(fs, jend, here(fs));
            else patch(fs, jumps[i], here(fs));
            stmt_list(fs, &c->list);
        }
        if (dflt < 0) patch(fs, jend, here(fs));
        pl_patch(fs, &L.brk, here(fs));
        fs->loop = L.prev;
        break;
    }
    case N_LABELED: {
        if (npending < 4) pending_labels[npending++] = n->str;
        Node *body = n->a;
        int k = body->k;
        if (k == N_FOR || k == N_WHILE || k == N_DOWHILE || k == N_FORIN || k == N_FOROF || k == N_SWITCH || k == N_LABELED) {
            compile_stmt(fs, body);
        } else {
            Loop L;
            nl = npending;
            memcpy(labels, pending_labels, sizeof(Value) * (size_t)nl);
            npending = 0;
            push_loop(fs, &L, labels, nl, 0);
            compile_stmt(fs, body);
            pl_patch(fs, &L.brk, here(fs));
            fs->loop = L.prev;
        }
        break;
    }
    default: cerr(fs, "unsupported statement"); break;
    }
    fs->tmp = save < fs->nlocals ? fs->nlocals : save;
}

/* Compile a function and add it to fs's child prototypes; returns its index. */
int compile_function(FS *parent, FuncInfo *fi) {
    FS fs;
    memset(&fs, 0, sizeof fs);
    fs.parent = parent;
    fs.fi = fi;
    fs.vm = parent ? parent->vm : NULL;
    fs.err = parent->err;
    fs.errline = parent->errline;
    fs.line = fi->line;
    int nslots = 0;
    while (nslots < fi->params.n && fi->params.v[nslots]->k != N_REST) nslots++;
    fs.this_reg = nslots;
    fs.nlocals = nslots + 1;
    fs.tmp = fs.maxreg = fs.nlocals;
    /* parameters that are plain, uncaptured identifiers live in their slot */
    for (int i = 0; i < nslots; i++) {
        Node *pn = fi->params.v[i];
        if (pn->k == N_IDENT && pn->bind && !pn->bind->captured && pn->bind->kind == VK_PARAM) pn->bind->reg = i;
    }
    if (fi->this_bind) fi->this_bind->reg = fs.this_reg; /* a Cell when captured */
    if (fi->self) {
        Scope tmpS = *fi->self->scope;
        tmpS.binds = fi->self;
        Binding *nb = fi->self->next;
        fi->self->next = NULL;
        enter_scope(&fs, &tmpS);
        fi->self->next = nb;
        int t = tmp(&fs);
        emit(&fs, OP_CALLEE, t);
        Node id;
        memset(&id, 0, sizeof id);
        id.k = N_IDENT;
        id.str = fi->self->name;
        id.bind = fi->self;
        set_var(&fs, &id, t, 1);
        fs.tmp--;
    }
    enter_scope(&fs, fi->scope);
    if (fi->uses_args) {
        Binding *ab = lookup(fi->scope, KW.arguments);
        if (ab && ab->scope == fi->scope && ab->kind == VK_VAR) {
            int t = tmp(&fs);
            emit(&fs, OP_ARGS, t);
            Node id;
            memset(&id, 0, sizeof id);
            id.k = N_IDENT;
            id.str = KW.arguments;
            id.bind = ab;
            set_var(&fs, &id, t, 1);
            fs.tmp--;
        }
    }
    for (int i = 0; i < fi->params.n; i++) {
        Node *pn = fi->params.v[i];
        fs.line = pn->line;
        if (pn->k == N_REST) {
            int t = tmp(&fs);
            emit(&fs, OP_REST, t, i);
            assign_pattern(&fs, pn->a, t, 1);
            fs.tmp--;
            break;
        }
        if (pn->k == N_IDENT && pn->bind->reg == i) continue;
        assign_pattern(&fs, pn, i, 1);
    }
    if (fi->is_script) {
        declare_globals(&fs, fi->scope, 0);
        declare_globals(&fs, fi->bscope, 1);
    }
    enter_scope(&fs, fi->bscope);
    hoist_functions(&fs, &fi->body);
    if (fi->flags & PF_CTOR && !fi->body.n && (fi->flags & PF_DERIVED)) {
        int r = tmp(&fs);
        emit(&fs, OP_REST, r, 0);
        int t = tmp(&fs);
        emit(&fs, OP_SUPERCALLV, t, r);
        fs.tmp -= 2;
    }
    if (fi->expr_body) {
        int t = tmp(&fs);
        expr(&fs, fi->expr_body, t);
        emit(&fs, OP_RET, t);
    } else if (fi->is_script && g_repl && fi->body.n && fi->body.v[fi->body.n - 1]->k == N_EXPR) {
        /* the REPL prints the value of a trailing expression statement */
        NodeList head = fi->body;
        head.n--;
        stmt_list(&fs, &head);
        int t = tmp(&fs);
        fs.line = fi->body.v[fi->body.n - 1]->line;
        expr(&fs, fi->body.v[fi->body.n - 1]->a, t);
        emit(&fs, OP_RET, t);
    } else {
        stmt_list(&fs, &fi->body);
        emit(&fs, OP_RETU);
    }
    VM *vm = fs.vm;
    Proto *p = (Proto *)gc_alloc(vm, sizeof(Proto), T_PROTO, 0);
    p->code = fs.code;
    p->lines = fs.lines;
    p->ncode = fs.ncode;
    p->consts = fs.consts;
    p->nconsts = fs.nconsts;
    p->protos = fs.protos;
    p->nprotos = fs.nprotos;
    p->ics = fs.ics;
    p->nics = fs.nics;
    p->nparams = nslots;
    p->nregs = fs.maxreg + 1;
    p->ncaps = fs.ncaps;
    p->caps = (uint16_t *)malloc(sizeof(uint16_t) * (size_t)(fs.ncaps ? fs.ncaps : 1));
    memcpy(p->caps, fs.caps, sizeof(uint16_t) * (size_t)fs.ncaps);
    p->flags = fi->flags | ((fi->this_bind && fi->this_bind->captured) ? PF_THISCELL : 0);
    p->line = fi->line;
    p->name = fi->name == V_UNDEF ? A.empty : fi->name;
    p->this_reg = fs.this_reg;
    int arity = 0;
    while (arity < fi->params.n && fi->params.v[arity]->k == N_IDENT) arity++;
    p->arity = arity;
    if (vm->nprotos_all == vm->cprotos_all) {
        vm->cprotos_all = vm->cprotos_all ? vm->cprotos_all * 2 : 64;
        vm->all_protos = (Proto **)realloc(vm->all_protos, sizeof(Proto *) * (size_t)vm->cprotos_all);
    }
    vm->all_protos[vm->nprotos_all++] = p;
    if (!parent->fi && !parent->parent) return 0; /* top level: caller reads all_protos */
    if (parent->nprotos == parent->cprotos) {
        parent->cprotos = parent->cprotos ? parent->cprotos * 2 : 8;
        parent->protos = (Proto **)realloc(parent->protos, sizeof(Proto *) * (size_t)parent->cprotos);
    }
    parent->protos[parent->nprotos] = p;
    return parent->nprotos++;
}

CompileResult compile_source(VM *vm, const char *src, size_t n, int repl) {
    g_repl = repl;
    CompileResult cr;
    memset(&cr, 0, sizeof cr);
    Lexer lx;
    memset(&lx, 0, sizeof lx);
    lx.vm = vm;
    lx.src = src;
    lx.n = n;
    if (!lex_all(&lx)) {
        memcpy(cr.err, lx.err, sizeof lx.err);
        cr.err_line = lx.errline;
        free(lx.toks);
        return cr;
    }
    Parser p;
    memset(&p, 0, sizeof p);
    p.vm = vm;
    p.lx = &lx;
    p.t = lx.toks;
    g_no_in = 0;
    Node *prog = parse_program(&p);
    if (prog && resolve_program(&p, prog)) {
        FS top;
        memset(&top, 0, sizeof top);
        top.vm = vm;
        top.err = cr.err;
        top.errline = &cr.err_line;
        npending = 0;
        compile_function(&top, prog->fn);
        if (!cr.err[0]) cr.proto = vm->all_protos[vm->nprotos_all - 1];
    } else {
        memcpy(cr.err, p.err, sizeof cr.err);
        cr.err_line = p.errline;
    }
    arena_free(p.arena);
    free(lx.toks);
    return cr;
}
