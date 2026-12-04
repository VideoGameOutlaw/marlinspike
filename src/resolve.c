/* Scope resolution. Runs over the whole tree before code generation:
   declares every binding (hoisting var and function declarations), links
   each identifier to its binding, and marks bindings that an inner function
   uses, so that the code generator can keep them in heap cells. */
#include "ast.h"

typedef struct R {
    Parser *p;
    FuncInfo *fn;
    Scope *sc;
    int ok;
} R;

static Scope *new_scope(R *r, int kind) {
    Scope *s = (Scope *)p_alloc(r->p, sizeof(Scope));
    s->kind = kind;
    s->parent = r->sc;
    s->fn = r->fn;
    return s;
}

static void rerr(R *r, const char *msg, int line) {
    if (!r->p->err[0]) {
        ms_snprintf(r->p->err, sizeof r->p->err, "SyntaxError: %s", msg);
        r->p->errline = line;
    }
    r->ok = 0;
}

static Binding *find_in(Scope *s, Value name) {
    for (Binding *b = s->binds; b; b = b->next)
        if (b->name == name) return b;
    return NULL;
}

Binding *lookup(Scope *s, Value name) {
    for (; s; s = s->parent) {
        Binding *b = find_in(s, name);
        if (b) return b;
    }
    return NULL;
}

static Binding *declare(R *r, Scope *s, Value name, int kind, int line) {
    Binding *b = find_in(s, name);
    if (b) {
        int lex_new = kind == VK_LET || kind == VK_CONST || kind == VK_CLASS;
        int lex_old = b->kind == VK_LET || b->kind == VK_CONST || b->kind == VK_CLASS;
        if (lex_new || lex_old) {
            char *n = str_to_utf8(v_str(name), NULL);
            char msg[200];
            ms_snprintf(msg, sizeof msg, "Identifier '%s' has already been declared", n);
            free(n);
            rerr(r, msg, line);
        }
        if (kind == VK_FUNC) b->kind = VK_FUNC;
        return b;
    }
    b = (Binding *)p_alloc(r->p, sizeof(Binding));
    b->name = name;
    b->kind = kind;
    b->scope = s;
    b->reg = -1;
    if (s->fn->is_script && (s->kind == SC_FUNC || (s->parent && s->parent->kind == SC_FUNC && s->kind == SC_BLOCK && s == s->fn->bscope))) {
        if (kind == VK_VAR || kind == VK_FUNC) b->global = 1;
        else if (kind == VK_LET || kind == VK_CONST || kind == VK_CLASS) b->lexglobal = 1;
    }
    b->next = s->binds;
    s->binds = b;
    return b;
}

static void pattern_names(R *r, Node *pat, Scope *s, int kind) {
    if (!pat) return;
    switch (pat->k) {
    case N_IDENT: pat->bind = declare(r, s, pat->str, kind, pat->line); break;
    case N_ASSIGNPAT: pattern_names(r, pat->a, s, kind); break;
    case N_REST: pattern_names(r, pat->a, s, kind); break;
    case N_ARRAYPAT:
        for (int i = 0; i < pat->list.n; i++) pattern_names(r, pat->list.v[i], s, kind);
        break;
    case N_OBJPAT:
        for (int i = 0; i < pat->list.n; i++) {
            Node *x = pat->list.v[i];
            pattern_names(r, x->k == N_REST ? x : x->b, s, kind);
        }
        break;
    default: break;
    }
}

static void hoist_vars(R *r, Node *n, Scope *fs) {
    if (!n) return;
    switch (n->k) {
    case N_VAR:
        if (n->kind == VK_VAR)
            for (int i = 0; i < n->list.n; i++) pattern_names(r, n->list.v[i]->a, fs, VK_VAR);
        break;
    case N_BLOCK:
        for (int i = 0; i < n->list.n; i++) hoist_vars(r, n->list.v[i], fs);
        break;
    case N_IF: hoist_vars(r, n->b, fs); hoist_vars(r, n->c, fs); break;
    case N_FOR: hoist_vars(r, n->a, fs); hoist_vars(r, n->d, fs); break;
    case N_FORIN:
    case N_FOROF: hoist_vars(r, n->a, fs); hoist_vars(r, n->c, fs); break;
    case N_WHILE:
    case N_DOWHILE: hoist_vars(r, n->b, fs); break;
    case N_TRY: hoist_vars(r, n->a, fs); hoist_vars(r, n->c, fs); hoist_vars(r, n->d, fs); break;
    case N_LABELED: hoist_vars(r, n->a, fs); break;
    case N_SWITCH:
        for (int i = 0; i < n->list.n; i++)
            for (int j = 0; j < n->list.v[i]->list.n; j++) hoist_vars(r, n->list.v[i]->list.v[j], fs);
        break;
    default: break;
    }
}

static void declare_lexical(R *r, NodeList *stmts, Scope *s) {
    for (int i = 0; i < stmts->n; i++) {
        Node *n = stmts->v[i];
        if (n->k == N_VAR && n->kind != VK_VAR)
            for (int j = 0; j < n->list.n; j++) pattern_names(r, n->list.v[j]->a, s, n->kind);
        else if (n->k == N_FUNCDECL) n->bind = declare(r, s, n->fn->name, VK_FUNC, n->line);
        else if (n->k == N_CLASSDECL) n->bind = declare(r, s, n->str, VK_CLASS, n->line);
    }
}

static void res(R *r, Node *n);
static void res_func(R *r, FuncInfo *fi);

static void res_list(R *r, NodeList *l) {
    for (int i = 0; i < l->n; i++) res(r, l->v[i]);
}

static FuncInfo *this_owner(FuncInfo *f) {
    while (f && (f->flags & PF_ARROW)) f = f->parent;
    return f;
}

static void use_this(R *r) {
    FuncInfo *o = this_owner(r->fn);
    if (!o) return;
    o->uses_this = 1;
    if (o != r->fn && o->this_bind) o->this_bind->captured = 1;
}

static void ref(R *r, Node *id) {
    Binding *b = lookup(r->sc, id->str);
    if (!b && id->str == KW.arguments) {
        FuncInfo *o = this_owner(r->fn);
        if (o && !o->is_script) {
            o->uses_args = 1;
            Scope *save = r->sc;
            b = declare(r, o->scope, KW.arguments, VK_VAR, id->line);
            r->sc = save;
        }
    }
    id->bind = b;
    if (b && !b->global && !b->lexglobal && b->scope->fn != r->fn) b->captured = 1;
}

static void res(R *r, Node *n) {
    if (!n || !r->ok) return;
    switch (n->k) {
    case N_IDENT: ref(r, n); break;
    case N_THIS:
    case N_SUPERCALL:
    case N_SUPERMEMBER:
        use_this(r);
        res(r, n->a);
        res_list(r, &n->list);
        break;
    case N_FUNC: res_func(r, n->fn); break;
    case N_FUNCDECL: res_func(r, n->fn); break;
    case N_CLASS:
    case N_CLASSDECL:
        res(r, n->a);
        if (n->b) res_func(r, n->b->fn);
        for (int i = 0; i < n->list.n; i++) {
            res(r, n->list.v[i]->a);
            res_func(r, n->list.v[i]->b->fn);
        }
        break;
    case N_BLOCK: {
        Scope *save = r->sc;
        r->sc = n->scope = new_scope(r, SC_BLOCK);
        declare_lexical(r, &n->list, r->sc);
        res_list(r, &n->list);
        r->sc = save;
        break;
    }
    case N_SWITCH: {
        res(r, n->a);
        Scope *save = r->sc;
        r->sc = n->scope = new_scope(r, SC_BLOCK);
        for (int i = 0; i < n->list.n; i++) declare_lexical(r, &n->list.v[i]->list, r->sc);
        for (int i = 0; i < n->list.n; i++) {
            res(r, n->list.v[i]->a);
            res_list(r, &n->list.v[i]->list);
        }
        r->sc = save;
        break;
    }
    case N_FOR:
    case N_FORIN:
    case N_FOROF: {
        Scope *save = r->sc;
        r->sc = n->scope = new_scope(r, SC_BLOCK);
        if (n->a && n->a->k == N_VAR && n->a->kind != VK_VAR)
            for (int j = 0; j < n->a->list.n; j++) pattern_names(r, n->a->list.v[j]->a, r->sc, n->a->kind);
        if (n->k == N_FOR) {
            res(r, n->a);
            res(r, n->b);
            res(r, n->c);
            res(r, n->d);
        } else {
            /* the iterated expression cannot see the loop's own bindings, but
               resolving it inside the scope only differs for shadowing TDZ cases */
            res(r, n->a);
            res(r, n->b);
            res(r, n->c);
        }
        r->sc = save;
        break;
    }
    case N_TRY: {
        res(r, n->a);
        if (n->c) {
            Scope *save = r->sc;
            r->sc = n->scope = new_scope(r, SC_CATCH);
            if (n->b) {
                pattern_names(r, n->b, r->sc, VK_CATCH);
                res(r, n->b);
            }
            res(r, n->c);
            r->sc = save;
        }
        res(r, n->d);
        break;
    }
    case N_VAR:
        for (int i = 0; i < n->list.n; i++) {
            res(r, n->list.v[i]->a);
            res(r, n->list.v[i]->b);
        }
        break;
    case N_PROP:
        res(r, n->a);
        res(r, n->b);
        res(r, n->c);
        break;
    case N_OBJPAT:
        for (int i = 0; i < n->list.n; i++) {
            Node *x = n->list.v[i];
            if (x->k == N_REST) res(r, x->a);
            else {
                res(r, x->a);
                res(r, x->b);
            }
        }
        break;
    default:
        res(r, n->a);
        res(r, n->b);
        res(r, n->c);
        res(r, n->d);
        res_list(r, &n->list);
        break;
    }
}

static void res_func(R *r, FuncInfo *fi) {
    FuncInfo *save_fn = r->fn;
    Scope *save_sc = r->sc;
    fi->parent = save_fn;
    r->fn = fi;
    if (fi->name != V_UNDEF && !(fi->flags & (PF_METHOD | PF_CTOR | PF_ARROW)) && !fi->self) {
        /* named function expressions see their own name; declarations are
           bound by the enclosing scope, but the inner binding is harmless */
        Scope *ns = new_scope(r, SC_BLOCK);
        r->sc = ns;
        fi->self = declare(r, ns, fi->name, VK_CALLEE, fi->line);
    }
    r->sc = fi->scope = new_scope(r, SC_FUNC);
    if (!(fi->flags & PF_ARROW)) {
        Binding *tb = (Binding *)p_alloc(r->p, sizeof(Binding));
        tb->name = KW.this_;
        tb->scope = fi->scope;
        tb->reg = -1;
        fi->this_bind = tb;
    }
    for (int i = 0; i < fi->params.n; i++) pattern_names(r, fi->params.v[i], fi->scope, VK_PARAM);
    for (int i = 0; i < fi->body.n; i++) hoist_vars(r, fi->body.v[i], fi->scope);
    for (int i = 0; i < fi->body.n; i++)
        if (fi->body.v[i]->k == N_FUNCDECL) fi->body.v[i]->bind = declare(r, fi->scope, fi->body.v[i]->fn->name, VK_FUNC, fi->body.v[i]->line);
    for (int i = 0; i < fi->params.n; i++) res(r, fi->params.v[i]);
    r->sc = fi->bscope = new_scope(r, SC_BLOCK);
    for (int i = 0; i < fi->body.n; i++) {
        Node *s = fi->body.v[i];
        if (s->k == N_VAR && s->kind != VK_VAR)
            for (int j = 0; j < s->list.n; j++) pattern_names(r, s->list.v[j]->a, r->sc, s->kind);
        else if (s->k == N_CLASSDECL) s->bind = declare(r, r->sc, s->str, VK_CLASS, s->line);
    }
    res_list(r, &fi->body);
    res(r, fi->expr_body);
    r->fn = save_fn;
    r->sc = save_sc;
}

int resolve_program(Parser *p, Node *prog) {
    R r = {p, NULL, NULL, 1};
    res_func(&r, prog->fn);
    return r.ok && !p->err[0];
}
