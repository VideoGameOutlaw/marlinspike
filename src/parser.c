/* Recursive-descent parser, statements and declarations. Errors propagate
   as NULL returns; the first message wins. */
#include "ast.h"

Keywords KW;
int g_no_in;

void keywords_init(VM *vm) {
#define X(n)                                              \
    {                                                     \
        char buf[24];                                     \
        size_t l = strlen(#n);                            \
        memcpy(buf, #n, l + 1);                           \
        if (buf[l - 1] == '_') buf[l - 1] = 0;            \
        KW.n = str_ascii_atom(vm, buf);                   \
    }
    KW_LIST(X)
#undef X
}

int is_reserved(Value a) {
    return a == KW.var || a == KW.const_ || a == KW.function || a == KW.class_ || a == KW.return_ || a == KW.if_ ||
           a == KW.else_ || a == KW.for_ || a == KW.while_ || a == KW.do_ || a == KW.break_ || a == KW.continue_ ||
           a == KW.throw_ || a == KW.try_ || a == KW.catch_ || a == KW.finally || a == KW.switch_ || a == KW.case_ ||
           a == KW.default_ || a == KW.new_ || a == KW.delete_ || a == KW.typeof_ || a == KW.void_ || a == KW.in ||
           a == KW.instanceof || a == KW.this_ || a == KW.super || a == KW.null_ || a == KW.true_ ||
           a == KW.false_ || a == KW.extends || a == KW.debugger || a == KW.with || a == KW.import ||
           a == KW.export || a == KW.enum_;
}

typedef struct Arena {
    struct Arena *next;
    size_t used, cap;
    char data[];
} Arena;

void *p_alloc(Parser *p, size_t n) {
    n = (n + 15) & ~(size_t)15;
    Arena *a = (Arena *)p->arena;
    if (!a || a->used + n > a->cap) {
        size_t cap = n > 65536 ? n : 65536;
        Arena *na = (Arena *)malloc(sizeof(Arena) + cap);
        na->next = a;
        na->used = 0;
        na->cap = cap;
        p->arena = na;
        a = na;
    }
    void *r = a->data + a->used;
    a->used += n;
    memset(r, 0, n);
    return r;
}

void arena_free(void *arena) {
    Arena *a = (Arena *)arena;
    while (a) {
        Arena *n = a->next;
        free(a);
        a = n;
    }
}

void nl_push(Parser *p, NodeList *l, Node *n) {
    if (l->n == l->cap) {
        int nc = l->cap ? l->cap * 2 : 4;
        Node **nv = (Node **)p_alloc(p, sizeof(Node *) * (size_t)nc);
        if (l->n) memcpy(nv, l->v, sizeof(Node *) * (size_t)l->n);
        l->v = nv;
        l->cap = nc;
    }
    l->v[l->n++] = n;
}

Token *cur(Parser *p) { return &p->t[p->i]; }
Token *peek_tok(Parser *p, int k) {
    int j = p->i + k;
    if (j >= p->lx->ntoks) j = p->lx->ntoks - 1;
    return &p->t[j];
}
int is_p(Parser *p, int punct) { return cur(p)->kind == TK_PUNCT && cur(p)->punct == punct; }
int is_kw(Parser *p, Value kw) { return cur(p)->kind == TK_IDENT && cur(p)->str == kw; }
void advance(Parser *p) {
    if (cur(p)->kind != TK_EOF) p->i++;
}

void *perr(Parser *p, const char *msg) {
    if (!p->err[0]) {
        ms_snprintf(p->err, sizeof p->err, "SyntaxError: %s", msg);
        p->errline = cur(p)->line;
    }
    return NULL;
}

/* Counts one more level of nesting; 0 (with the error set) past MAX_NEST. */
int nest_enter(Parser *p) {
    if (++p->nest <= MAX_NEST) return 1;
    if (!p->err[0]) {
        ms_snprintf(p->err, sizeof p->err, "RangeError: Maximum call stack size exceeded");
        p->errline = cur(p)->line;
    }
    return 0;
}

void *perr_tok(Parser *p) {
    Token *t = cur(p);
    char buf[160];
    if (t->kind == TK_EOF) return perr(p, "Unexpected end of input");
    if (t->kind == TK_PUNCT && (t->punct == P_SLASH || t->punct == P_SLASH_A))
        return perr(p, "Regular expression literals are not supported");
    if (t->kind == TK_PUNCT) ms_snprintf(buf, sizeof buf, "Unexpected token '%s'", punct_text[t->punct]);
    else if (t->kind == TK_NUM) ms_snprintf(buf, sizeof buf, "Unexpected number");
    else if (t->kind == TK_STR) ms_snprintf(buf, sizeof buf, "Unexpected string");
    else if (t->kind == TK_IDENT) {
        char *s = str_to_utf8(v_str(t->str), NULL);
        if (is_reserved(t->str)) ms_snprintf(buf, sizeof buf, "Unexpected token '%s'", s);
        else ms_snprintf(buf, sizeof buf, "Unexpected identifier '%s'", s);
        free(s);
    } else ms_snprintf(buf, sizeof buf, "Unexpected template string");
    return perr(p, buf);
}

int expect_p(Parser *p, int punct) {
    if (!is_p(p, punct)) {
        perr_tok(p);
        return 0;
    }
    advance(p);
    return 1;
}

/* Automatic semicolon insertion: a missing ';' is accepted before '}', at
   the end of input, or when a line terminator precedes the next token. */
int consume_semi(Parser *p) {
    if (is_p(p, P_SEMI)) {
        advance(p);
        return 1;
    }
    if (is_p(p, P_RBRACE) || cur(p)->kind == TK_EOF || cur(p)->nl) return 1;
    perr_tok(p);
    return 0;
}

Node *mk(Parser *p, int k) {
    Node *n = (Node *)p_alloc(p, sizeof(Node));
    n->k = (uint8_t)k;
    n->line = cur(p)->line;
    n->str = V_UNDEF;
    return n;
}

FuncInfo *new_func(Parser *p, int flags) {
    FuncInfo *fi = (FuncInfo *)p_alloc(p, sizeof(FuncInfo));
    fi->flags = flags;
    fi->line = cur(p)->line;
    fi->name = V_UNDEF;
    fi->parent = p->fn;
    fi->simple_params = 1;
    return fi;
}

static Node *parse_statement(Parser *p);

static int parse_body(Parser *p, NodeList *out) {
    if (!expect_p(p, P_LBRACE)) return 0;
    while (!is_p(p, P_RBRACE)) {
        if (cur(p)->kind == TK_EOF) {
            perr_tok(p);
            return 0;
        }
        Node *s = parse_statement(p);
        if (!s) return 0;
        nl_push(p, out, s);
    }
    advance(p);
    return 1;
}

/* ---- patterns */
Node *parse_binding_target(Parser *p) {
    Token *t = cur(p);
    if (t->kind == TK_IDENT) {
        if (is_reserved(t->str)) return perr_tok(p);
        Node *n = mk(p, N_IDENT);
        n->str = t->str;
        advance(p);
        return n;
    }
    if (is_p(p, P_LBRACK)) {
        Node *n = mk(p, N_ARRAYPAT);
        advance(p);
        while (!is_p(p, P_RBRACK)) {
            if (is_p(p, P_COMMA)) {
                advance(p);
                nl_push(p, &n->list, mk(p, N_HOLE));
                continue;
            }
            if (is_p(p, P_ELLIPSIS)) {
                advance(p);
                Node *r = mk(p, N_REST);
                if (!(r->a = parse_binding_target(p))) return NULL;
                nl_push(p, &n->list, r);
                if (!is_p(p, P_RBRACK)) return perr(p, "Rest element must be last element");
                break;
            }
            Node *e = parse_binding_element(p);
            if (!e) return NULL;
            nl_push(p, &n->list, e);
            if (!is_p(p, P_RBRACK) && !expect_p(p, P_COMMA)) return NULL;
        }
        advance(p);
        return n;
    }
    if (is_p(p, P_LBRACE)) {
        Node *n = mk(p, N_OBJPAT);
        advance(p);
        while (!is_p(p, P_RBRACE)) {
            if (is_p(p, P_ELLIPSIS)) {
                advance(p);
                Node *r = mk(p, N_REST);
                if (!(r->a = parse_binding_target(p))) return NULL;
                nl_push(p, &n->list, r);
                break;
            }
            Node *pr = mk(p, N_PROP);
            Node *computed = NULL;
            Token *kt = cur(p);
            int shorthand_ok = kt->kind == TK_IDENT && !is_reserved(kt->str);
            Value key = prop_key_name(p, &computed);
            if (key == V_EXC) return NULL;
            pr->str = key;
            pr->a = computed;
            if (computed) pr->flags |= NF_COMPUTED;
            if (is_p(p, P_COLON)) {
                advance(p);
                if (!(pr->b = parse_binding_element(p))) return NULL;
            } else {
                if (!shorthand_ok) return perr_tok(p);
                Node *id = mk(p, N_IDENT);
                id->str = key;
                id->line = kt->line;
                pr->b = id;
                if (is_p(p, P_ASSIGN)) {
                    advance(p);
                    Node *ap = mk(p, N_ASSIGNPAT);
                    ap->a = id;
                    if (!(ap->b = parse_assign(p))) return NULL;
                    pr->b = ap;
                }
            }
            nl_push(p, &n->list, pr);
            if (!is_p(p, P_RBRACE) && !expect_p(p, P_COMMA)) return NULL;
        }
        advance(p);
        return n;
    }
    return perr_tok(p);
}

Node *parse_binding_element(Parser *p) {
    Node *t = parse_binding_target(p);
    if (!t) return NULL;
    if (is_p(p, P_ASSIGN)) {
        advance(p);
        Node *ap = mk(p, N_ASSIGNPAT);
        ap->a = t;
        if (!(ap->b = parse_assign(p))) return NULL;
        return ap;
    }
    return t;
}

Node *expr_to_pattern(Parser *p, Node *e) {
    switch (e->k) {
    case N_IDENT:
    case N_MEMBER:
    case N_INDEX:
        if (e->flags & NF_OPTIONAL) break;
        return e;
    case N_ASSIGN:
        if (e->op != P_ASSIGN) break;
        {
            Node *ap = mk(p, N_ASSIGNPAT);
            ap->line = e->line;
            if (!(ap->a = expr_to_pattern(p, e->a))) return NULL;
            ap->b = e->b;
            return ap;
        }
    case N_ARRAY: {
        Node *ap = mk(p, N_ARRAYPAT);
        ap->line = e->line;
        for (int i = 0; i < e->list.n; i++) {
            Node *x = e->list.v[i];
            if (x->k == N_HOLE) {
                nl_push(p, &ap->list, x);
            } else if (x->k == N_SPREAD) {
                Node *r = mk(p, N_REST);
                if (!(r->a = expr_to_pattern(p, x->a))) return NULL;
                nl_push(p, &ap->list, r);
            } else {
                Node *t = expr_to_pattern(p, x);
                if (!t) return NULL;
                nl_push(p, &ap->list, t);
            }
        }
        return ap;
    }
    case N_OBJECT: {
        Node *op = mk(p, N_OBJPAT);
        op->line = e->line;
        for (int i = 0; i < e->list.n; i++) {
            Node *x = e->list.v[i];
            if (x->kind == PK_SPREAD) {
                Node *r = mk(p, N_REST);
                if (!(r->a = expr_to_pattern(p, x->b))) return NULL;
                nl_push(p, &op->list, r);
                continue;
            }
            if (x->kind != PK_INIT && x->kind != PK_SHORTHAND) return perr(p, "Invalid destructuring assignment target");
            Node *pr = mk(p, N_PROP);
            pr->str = x->str;
            pr->a = x->a;
            pr->flags = x->flags;
            if (x->kind == PK_SHORTHAND && x->c) {
                Node *ap = mk(p, N_ASSIGNPAT);
                ap->a = x->b;
                ap->b = x->c;
                pr->b = ap;
            } else if (!(pr->b = expr_to_pattern(p, x->b))) return NULL;
            nl_push(p, &op->list, pr);
        }
        return op;
    }
    default: break;
    }
    return perr(p, "Invalid destructuring assignment target");
}

/* ---- functions */
int parse_params(Parser *p, FuncInfo *fi) {
    if (!expect_p(p, P_LPAREN)) return 0;
    while (!is_p(p, P_RPAREN)) {
        if (is_p(p, P_ELLIPSIS)) {
            advance(p);
            Node *r = mk(p, N_REST);
            if (!(r->a = parse_binding_target(p))) return 0;
            nl_push(p, &fi->params, r);
            fi->simple_params = 0;
            if (!is_p(p, P_RPAREN)) {
                perr(p, "Rest parameter must be last formal parameter");
                return 0;
            }
            break;
        }
        Node *e = parse_binding_element(p);
        if (!e) return 0;
        if (e->k != N_IDENT) fi->simple_params = 0;
        nl_push(p, &fi->params, e);
        if (!is_p(p, P_RPAREN) && !expect_p(p, P_COMMA)) return 0;
    }
    advance(p);
    return 1;
}

static int count_params(FuncInfo *fi) {
    int n = 0;
    for (int i = 0; i < fi->params.n; i++) {
        if (fi->params.v[i]->k == N_REST || fi->params.v[i]->k == N_ASSIGNPAT) break;
        n++;
    }
    return n;
}

Node *parse_function(Parser *p, int flags, int is_decl, int is_method) {
    Node *n = mk(p, is_decl ? N_FUNCDECL : N_FUNC);
    if (!is_method) {
        if (is_kw(p, KW.async) && !peek_tok(p, 1)->nl && peek_tok(p, 1)->kind == TK_IDENT && peek_tok(p, 1)->str == KW.function) {
            flags |= PF_ASYNC;
            advance(p);
        }
        advance(p); /* function */
        if (is_p(p, P_STAR)) {
            flags |= PF_GEN;
            advance(p);
        }
    }
    FuncInfo *fi = new_func(p, flags);
    n->fn = fi;
    if (!is_method && cur(p)->kind == TK_IDENT && !is_p(p, P_LPAREN)) {
        if (is_reserved(cur(p)->str)) return perr_tok(p);
        fi->name = cur(p)->str;
        advance(p);
    } else if (is_decl && !is_method) {
        return perr(p, "Function statements require a function name");
    }
    FuncInfo *saved = p->fn;
    int sg = p->in_gen, sa = p->in_async;
    p->fn = fi;
    p->in_gen = (flags & PF_GEN) != 0;
    p->in_async = (flags & PF_ASYNC) != 0;
    int ok = parse_params(p, fi) && parse_body(p, &fi->body);
    p->fn = saved;
    p->in_gen = sg;
    p->in_async = sa;
    if (!ok) return NULL;
    n->num = count_params(fi);
    return n;
}

Node *parse_arrow(Parser *p, int is_async) {
    Node *n = mk(p, N_FUNC);
    FuncInfo *fi = new_func(p, PF_ARROW | (is_async ? PF_ASYNC : 0));
    n->fn = fi;
    if (is_async) advance(p);
    FuncInfo *saved = p->fn;
    int sg = p->in_gen, sa = p->in_async;
    p->fn = fi;
    p->in_gen = 0;
    p->in_async = is_async;
    int ok = 1;
    if (cur(p)->kind == TK_IDENT) {
        Node *id = mk(p, N_IDENT);
        id->str = cur(p)->str;
        advance(p);
        nl_push(p, &fi->params, id);
    } else ok = parse_params(p, fi);
    if (ok) {
        if (!is_p(p, P_ARROW) || cur(p)->nl) {
            perr_tok(p);
            ok = 0;
        } else advance(p);
    }
    if (ok) {
        if (is_p(p, P_LBRACE)) ok = parse_body(p, &fi->body);
        else {
            int sn = g_no_in;
            g_no_in = 0;
            fi->expr_body = parse_assign(p);
            g_no_in = sn;
            ok = fi->expr_body != NULL;
        }
    }
    p->fn = saved;
    p->in_gen = sg;
    p->in_async = sa;
    if (!ok) return NULL;
    n->num = count_params(fi);
    return n;
}

Value prop_key_name(Parser *p, Node **computed) {
    Token *t = cur(p);
    *computed = NULL;
    if (t->kind == TK_IDENT) {
        advance(p);
        return t->str;
    }
    if (t->kind == TK_STR) {
        advance(p);
        return atom_intern(p->vm, t->str);
    }
    if (t->kind == TK_NUM) {
        advance(p);
        return atom_intern(p->vm, num_to_str(p->vm, t->num));
    }
    if (is_p(p, P_LBRACK)) {
        advance(p);
        int sn = g_no_in;
        g_no_in = 0;
        Node *e = parse_assign(p);
        g_no_in = sn;
        if (!e || !expect_p(p, P_RBRACK)) return V_EXC;
        *computed = e;
        return V_UNDEF;
    }
    perr_tok(p);
    return V_EXC;
}

Node *parse_class(Parser *p, int is_decl) {
    Node *n = mk(p, is_decl ? N_CLASSDECL : N_CLASS);
    advance(p);
    if (cur(p)->kind == TK_IDENT && !is_kw(p, KW.extends)) {
        if (is_reserved(cur(p)->str)) return perr_tok(p);
        n->str = cur(p)->str;
        advance(p);
    } else if (is_decl) return perr(p, "A class declaration requires a name");
    if (is_kw(p, KW.extends)) {
        advance(p);
        Node *h = parse_assign(p); /* LeftHandSideExpression in the grammar */
        if (!h) return NULL;
        n->a = h;
    }
    if (!expect_p(p, P_LBRACE)) return NULL;
    while (!is_p(p, P_RBRACE)) {
        if (is_p(p, P_SEMI)) {
            advance(p);
            continue;
        }
        Node *m = mk(p, N_PROP);
        m->kind = PK_METHOD;
        if (is_kw(p, KW.static_) && !(peek_tok(p, 1)->kind == TK_PUNCT && peek_tok(p, 1)->punct == P_LPAREN)) {
            m->flags |= NF_STATIC;
            advance(p);
        }
        int fl = PF_METHOD;
        Token *nx = peek_tok(p, 1);
        int nx_is_name = !(nx->kind == TK_PUNCT && (nx->punct == P_LPAREN || nx->punct == P_ASSIGN || nx->punct == P_SEMI || nx->punct == P_RBRACE));
        if (is_kw(p, KW.async) && nx_is_name && !nx->nl) {
            fl |= PF_ASYNC;
            advance(p);
        }
        if ((is_kw(p, KW.get) || is_kw(p, KW.set)) && nx_is_name) {
            m->kind = is_kw(p, KW.get) ? PK_GET : PK_SET;
            advance(p);
        }
        if (is_p(p, P_STAR)) {
            fl |= PF_GEN;
            advance(p);
        }
        Node *computed;
        Value key = prop_key_name(p, &computed);
        if (key == V_EXC) return NULL;
        m->str = key;
        m->a = computed;
        if (computed) m->flags |= NF_COMPUTED;
        if (!is_p(p, P_LPAREN)) return perr(p, "Class fields are not supported");
        int is_ctor = !computed && key == KW.constructor && !(m->flags & NF_STATIC) && m->kind == PK_METHOD;
        if (is_ctor) fl = PF_CTOR | PF_CLASS | (n->a ? PF_DERIVED : 0);
        Node *f = parse_function(p, fl, 0, 1);
        if (!f) return NULL;
        f->fn->name = computed ? V_UNDEF : key;
        m->b = f;
        if (is_ctor) {
            if (n->b) return perr(p, "A class may only have one constructor");
            n->b = f;
        } else nl_push(p, &n->list, m);
    }
    advance(p);
    if (!n->b) {
        Node *f = mk(p, N_FUNC);
        f->fn = new_func(p, PF_CTOR | PF_CLASS | (n->a ? PF_DERIVED : 0));
        n->b = f;
    }
    return n;
}

/* ---- statements */
static Node *parse_var(Parser *p, int kind, int in_for) {
    Node *n = mk(p, N_VAR);
    n->kind = (uint8_t)kind;
    advance(p);
    for (;;) {
        Node *d = mk(p, N_DECLARATOR);
        if (!(d->a = parse_binding_target(p))) return NULL;
        if (is_p(p, P_ASSIGN)) {
            advance(p);
            int sn = g_no_in;
            g_no_in = in_for;
            d->b = parse_assign(p);
            g_no_in = sn;
            if (!d->b) return NULL;
        } else if (!in_for && (kind == VK_CONST || d->a->k != N_IDENT)) {
            return perr(p, kind == VK_CONST ? "Missing initializer in const declaration" : "Missing initializer in destructuring declaration");
        }
        nl_push(p, &n->list, d);
        if (!is_p(p, P_COMMA)) break;
        advance(p);
    }
    return n;
}

static int is_let_decl(Parser *p) {
    if (!is_kw(p, KW.let)) return 0;
    Token *t = peek_tok(p, 1);
    return (t->kind == TK_IDENT && !is_reserved(t->str)) || (t->kind == TK_PUNCT && (t->punct == P_LBRACK || t->punct == P_LBRACE));
}

static Node *parse_for(Parser *p) {
    int line = cur(p)->line;
    advance(p);
    if (is_kw(p, KW.await)) return perr(p, "for await is not supported");
    if (!expect_p(p, P_LPAREN)) return NULL;
    Node *init = NULL;
    if (is_kw(p, KW.var) || is_let_decl(p) || is_kw(p, KW.const_)) {
        int kind = is_kw(p, KW.var) ? VK_VAR : is_kw(p, KW.let) ? VK_LET : VK_CONST;
        if (!(init = parse_var(p, kind, 1))) return NULL;
    } else if (!is_p(p, P_SEMI)) {
        g_no_in = 1;
        init = parse_expr(p);
        g_no_in = 0;
        if (!init) return NULL;
    }
    if (init && (is_kw(p, KW.of) || is_kw(p, KW.in))) {
        int of = is_kw(p, KW.of);
        Node *n = mk(p, of ? N_FOROF : N_FORIN);
        n->line = line;
        advance(p);
        if (init->k == N_VAR) {
            if (init->list.n != 1 || init->list.v[0]->b) return perr(p, "Invalid left-hand side in for-loop");
        } else if (!(init = expr_to_pattern(p, init))) return NULL;
        n->a = init;
        if (!(n->b = of ? parse_assign(p) : parse_expr(p))) return NULL;
        if (!expect_p(p, P_RPAREN)) return NULL;
        if (!(n->c = parse_statement(p))) return NULL;
        return n;
    }
    if (init && init->k == N_VAR)
        for (int i = 0; i < init->list.n; i++)
            if (!init->list.v[i]->b && (init->kind == VK_CONST || init->list.v[i]->a->k != N_IDENT))
                return perr(p, "Missing initializer in declaration");
    Node *n = mk(p, N_FOR);
    n->line = line;
    n->a = init;
    if (!expect_p(p, P_SEMI)) return NULL;
    if (!is_p(p, P_SEMI) && !(n->b = parse_expr(p))) return NULL;
    if (!expect_p(p, P_SEMI)) return NULL;
    if (!is_p(p, P_RPAREN) && !(n->c = parse_expr(p))) return NULL;
    if (!expect_p(p, P_RPAREN)) return NULL;
    if (!(n->d = parse_statement(p))) return NULL;
    return n;
}

static Node *parse_statement_inner(Parser *p);
static Node *parse_statement(Parser *p) {
    int saved = p->nest;
    Node *n = nest_enter(p) ? parse_statement_inner(p) : NULL;
    p->nest = saved;
    return n;
}

static Node *parse_statement_inner(Parser *p) {
    Token *t = cur(p);
    if (t->kind == TK_PUNCT) {
        if (t->punct == P_LBRACE) {
            Node *n = mk(p, N_BLOCK);
            if (!parse_body(p, &n->list)) return NULL;
            return n;
        }
        if (t->punct == P_SEMI) {
            advance(p);
            return mk(p, N_EMPTY);
        }
    }
    if (t->kind == TK_IDENT) {
        Value k = t->str;
        if (k == KW.var || k == KW.const_ || is_let_decl(p)) {
            Node *n = parse_var(p, k == KW.var ? VK_VAR : k == KW.let ? VK_LET : VK_CONST, 0);
            if (!n || !consume_semi(p)) return NULL;
            return n;
        }
        if (k == KW.function || (k == KW.async && peek_tok(p, 1)->kind == TK_IDENT && peek_tok(p, 1)->str == KW.function && !peek_tok(p, 1)->nl))
            return parse_function(p, 0, 1, 0);
        if (k == KW.class_) return parse_class(p, 1);
        if (k == KW.if_) {
            Node *n = mk(p, N_IF);
            advance(p);
            if (!expect_p(p, P_LPAREN) || !(n->a = parse_expr(p)) || !expect_p(p, P_RPAREN)) return NULL;
            if (!(n->b = parse_statement(p))) return NULL;
            if (is_kw(p, KW.else_)) {
                advance(p);
                if (!(n->c = parse_statement(p))) return NULL;
            }
            return n;
        }
        if (k == KW.for_) return parse_for(p);
        if (k == KW.while_) {
            Node *n = mk(p, N_WHILE);
            advance(p);
            if (!expect_p(p, P_LPAREN) || !(n->a = parse_expr(p)) || !expect_p(p, P_RPAREN)) return NULL;
            if (!(n->b = parse_statement(p))) return NULL;
            return n;
        }
        if (k == KW.do_) {
            Node *n = mk(p, N_DOWHILE);
            advance(p);
            if (!(n->b = parse_statement(p))) return NULL;
            if (!is_kw(p, KW.while_)) return perr_tok(p);
            advance(p);
            if (!expect_p(p, P_LPAREN) || !(n->a = parse_expr(p)) || !expect_p(p, P_RPAREN)) return NULL;
            if (is_p(p, P_SEMI)) advance(p);
            return n;
        }
        if (k == KW.return_) {
            Node *n = mk(p, N_RETURN);
            if (!p->fn || p->fn->is_script) return perr(p, "Illegal return statement");
            advance(p);
            if (!is_p(p, P_SEMI) && !is_p(p, P_RBRACE) && cur(p)->kind != TK_EOF && !cur(p)->nl)
                if (!(n->a = parse_expr(p))) return NULL;
            if (!consume_semi(p)) return NULL;
            return n;
        }
        if (k == KW.break_ || k == KW.continue_) {
            Node *n = mk(p, k == KW.break_ ? N_BREAK : N_CONTINUE);
            advance(p);
            if (cur(p)->kind == TK_IDENT && !cur(p)->nl && !is_reserved(cur(p)->str)) {
                n->str = cur(p)->str;
                advance(p);
            }
            if (!consume_semi(p)) return NULL;
            return n;
        }
        if (k == KW.throw_) {
            Node *n = mk(p, N_THROW);
            advance(p);
            if (cur(p)->nl) return perr(p, "Illegal newline after throw");
            if (!(n->a = parse_expr(p)) || !consume_semi(p)) return NULL;
            return n;
        }
        if (k == KW.try_) {
            Node *n = mk(p, N_TRY);
            advance(p);
            n->a = mk(p, N_BLOCK);
            if (!parse_body(p, &n->a->list)) return NULL;
            if (is_kw(p, KW.catch_)) {
                advance(p);
                if (is_p(p, P_LPAREN)) {
                    advance(p);
                    if (!(n->b = parse_binding_target(p)) || !expect_p(p, P_RPAREN)) return NULL;
                }
                n->c = mk(p, N_BLOCK);
                if (!parse_body(p, &n->c->list)) return NULL;
            }
            if (is_kw(p, KW.finally)) {
                advance(p);
                n->d = mk(p, N_BLOCK);
                if (!parse_body(p, &n->d->list)) return NULL;
            }
            if (!n->c && !n->d) return perr(p, "Missing catch or finally after try");
            return n;
        }
        if (k == KW.switch_) {
            Node *n = mk(p, N_SWITCH);
            advance(p);
            if (!expect_p(p, P_LPAREN) || !(n->a = parse_expr(p)) || !expect_p(p, P_RPAREN) || !expect_p(p, P_LBRACE)) return NULL;
            int seen_default = 0;
            while (!is_p(p, P_RBRACE)) {
                Node *c = mk(p, N_CASE);
                if (is_kw(p, KW.case_)) {
                    advance(p);
                    if (!(c->a = parse_expr(p))) return NULL;
                } else if (is_kw(p, KW.default_)) {
                    if (seen_default++) return perr(p, "More than one default clause in switch statement");
                    advance(p);
                } else return perr_tok(p);
                if (!expect_p(p, P_COLON)) return NULL;
                while (!is_p(p, P_RBRACE) && !is_kw(p, KW.case_) && !is_kw(p, KW.default_)) {
                    if (cur(p)->kind == TK_EOF) return perr_tok(p);
                    Node *s = parse_statement(p);
                    if (!s) return NULL;
                    nl_push(p, &c->list, s);
                }
                nl_push(p, &n->list, c);
            }
            advance(p);
            return n;
        }
        if (k == KW.debugger) {
            advance(p);
            if (!consume_semi(p)) return NULL;
            return mk(p, N_EMPTY);
        }
        if (k == KW.import || k == KW.export) return perr(p, "Modules are not supported");
        if (k == KW.with) return perr(p, "with statements are not supported");
        if (!is_reserved(k) && peek_tok(p, 1)->kind == TK_PUNCT && peek_tok(p, 1)->punct == P_COLON) {
            Node *n = mk(p, N_LABELED);
            n->str = k;
            advance(p);
            advance(p);
            if (!(n->a = parse_statement(p))) return NULL;
            return n;
        }
    }
    Node *n = mk(p, N_EXPR);
    if (!(n->a = parse_expr(p))) return NULL;
    if (!consume_semi(p)) return NULL;
    return n;
}

Node *parse_program(Parser *p) {
    Node *prog = mk(p, N_PROGRAM);
    FuncInfo *fi = new_func(p, PF_SCRIPT);
    fi->is_script = 1;
    prog->fn = fi;
    p->fn = fi;
    while (cur(p)->kind != TK_EOF) {
        Node *s = parse_statement(p);
        if (!s) return NULL;
        nl_push(p, &fi->body, s);
    }
    return prog;
}
