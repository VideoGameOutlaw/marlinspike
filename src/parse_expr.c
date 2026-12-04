/* Expression parser: precedence climbing for binary operators, a cover
   grammar for destructuring assignment, and token lookahead for arrows. */
#include "ast.h"

static Node *parse_unary(Parser *p);
static Node *parse_lhs(Parser *p, int allow_call);

static int binprec(Parser *p, int *op) {
    Token *t = cur(p);
    if (t->kind == TK_IDENT) {
        if (t->str == KW.instanceof) {
            *op = 200;
            return 8;
        }
        if (t->str == KW.in && !g_no_in) {
            *op = 201;
            return 8;
        }
        return 0;
    }
    if (t->kind != TK_PUNCT) return 0;
    *op = t->punct;
    switch (t->punct) {
    case P_NULLISH: return 1;
    case P_OR: return 2;
    case P_AND: return 3;
    case P_PIPE: return 4;
    case P_CARET: return 5;
    case P_AMP: return 6;
    case P_EQ: case P_NE: case P_SEQ: case P_SNE: return 7;
    case P_LT: case P_GT: case P_LE: case P_GE: return 8;
    case P_SHL: case P_SHR: case P_USHR: return 9;
    case P_PLUS: case P_MINUS: return 10;
    case P_STAR: case P_SLASH: case P_PERCENT: return 11;
    case P_EXP: return 12;
    default: return 0;
    }
}

static Node *parse_binary_inner(Parser *p, int minprec);
static Node *parse_binary(Parser *p, int minprec) {
    int saved = p->nest;
    Node *n = parse_binary_inner(p, minprec);
    p->nest = saved;
    return n;
}

/* Each operator in a chain like a + b + c nests the tree one level deeper. */
static Node *parse_binary_inner(Parser *p, int minprec) {
    Node *l = parse_unary(p);
    if (!l) return NULL;
    for (;;) {
        int op;
        int prec = binprec(p, &op);
        if (!prec || prec < minprec) return l;
        int line = cur(p)->line;
        if (!nest_enter(p)) return NULL;
        advance(p);
        Node *r = parse_binary(p, op == P_EXP ? prec : prec + 1);
        if (!r) return NULL;
        Node *n = mk(p, (op == P_AND || op == P_OR || op == P_NULLISH) ? N_LOGICAL : N_BINARY);
        n->line = line;
        n->op = (uint8_t)op;
        n->a = l;
        n->b = r;
        l = n;
    }
}

static Node *parse_cond(Parser *p) {
    Node *c = parse_binary(p, 1);
    if (!c || !is_p(p, P_QUEST)) return c;
    advance(p);
    Node *n = mk(p, N_COND);
    n->a = c;
    int sn = g_no_in;
    g_no_in = 0;
    n->b = parse_assign(p);
    g_no_in = sn;
    if (!n->b || !expect_p(p, P_COLON)) return NULL;
    if (!(n->c = parse_assign(p))) return NULL;
    return n;
}

static int arrow_ahead(Parser *p) {
    /* at '(' : find the matching ')' and check for '=>' */
    int depth = 0;
    for (int k = 0;; k++) {
        Token *t = peek_tok(p, k);
        if (t->kind == TK_EOF) return 0;
        if (t->kind == TK_PUNCT) {
            if (t->punct == P_LPAREN || t->punct == P_LBRACK || t->punct == P_LBRACE) depth++;
            else if (t->punct == P_RPAREN || t->punct == P_RBRACK || t->punct == P_RBRACE) {
                if (--depth == 0) {
                    Token *n = peek_tok(p, k + 1);
                    return n->kind == TK_PUNCT && n->punct == P_ARROW && !n->nl;
                }
            }
        }
    }
}

static int is_assign_op(int op) {
    return op == P_ASSIGN || (op >= P_PLUS_A && op <= P_NULLISH_A);
}

static Node *parse_assign_inner(Parser *p);
Node *parse_assign(Parser *p) {
    int saved = p->nest;
    Node *n = nest_enter(p) ? parse_assign_inner(p) : NULL;
    p->nest = saved;
    return n;
}

static Node *parse_assign_inner(Parser *p) {
    Token *t = cur(p);
    if (t->kind == TK_IDENT) {
        Token *n1 = peek_tok(p, 1);
        if (!is_reserved(t->str) && n1->kind == TK_PUNCT && n1->punct == P_ARROW && !n1->nl && t->str != KW.async) return parse_arrow(p, 0);
        if (t->str == KW.async && !n1->nl) {
            if (n1->kind == TK_IDENT && !is_reserved(n1->str)) {
                Token *n2 = peek_tok(p, 2);
                if (n2->kind == TK_PUNCT && n2->punct == P_ARROW) return parse_arrow(p, 1);
            }
            if (n1->kind == TK_PUNCT && n1->punct == P_LPAREN) {
                p->i++;
                int is_arrow = arrow_ahead(p);
                p->i--;
                if (is_arrow) return parse_arrow(p, 1);
            }
        }
        if (t->str == KW.async && n1->kind == TK_PUNCT && n1->punct == P_ARROW) return parse_arrow(p, 0);
        if (t->str == KW.yield && p->in_gen) {
            Node *y = mk(p, N_YIELD);
            advance(p);
            if (is_p(p, P_STAR)) {
                y->flags |= NF_DELEGATE;
                advance(p);
                if (!(y->a = parse_assign(p))) return NULL;
                return y;
            }
            Token *c = cur(p);
            int ends = c->nl || c->kind == TK_EOF ||
                       (c->kind == TK_PUNCT && (c->punct == P_RPAREN || c->punct == P_RBRACK || c->punct == P_RBRACE ||
                                                c->punct == P_COMMA || c->punct == P_SEMI || c->punct == P_COLON)) ||
                       c->kind == TK_TMIDDLE || c->kind == TK_TTAIL;
            if (!ends && !(y->a = parse_assign(p))) return NULL;
            return y;
        }
    }
    if (is_p(p, P_LPAREN) && arrow_ahead(p)) return parse_arrow(p, 0);
    Node *l = parse_cond(p);
    if (!l) return NULL;
    if (cur(p)->kind == TK_PUNCT && is_assign_op(cur(p)->punct)) {
        int op = cur(p)->punct;
        Node *n = mk(p, N_ASSIGN);
        n->op = (uint8_t)op;
        if (op == P_ASSIGN && (l->k == N_ARRAY || l->k == N_OBJECT) && !(l->flags & NF_PAREN)) {
            if (!(l = expr_to_pattern(p, l))) return NULL;
        } else if (l->k != N_IDENT && l->k != N_MEMBER && l->k != N_INDEX && l->k != N_SUPERMEMBER) {
            return perr(p, "Invalid left-hand side in assignment");
        }
        advance(p);
        n->a = l;
        if (!(n->b = parse_assign(p))) return NULL;
        return n;
    }
    return l;
}

Node *parse_expr(Parser *p) {
    Node *e = parse_assign(p);
    if (!e || !is_p(p, P_COMMA)) return e;
    Node *s = mk(p, N_SEQ);
    nl_push(p, &s->list, e);
    while (is_p(p, P_COMMA)) {
        advance(p);
        Node *x = parse_assign(p);
        if (!x) return NULL;
        nl_push(p, &s->list, x);
    }
    return s;
}

static Node *parse_unary_inner(Parser *p);
static Node *parse_unary(Parser *p) {
    int saved = p->nest;
    Node *n = nest_enter(p) ? parse_unary_inner(p) : NULL;
    p->nest = saved;
    return n;
}

static Node *parse_unary_inner(Parser *p) {
    Token *t = cur(p);
    int op = -1;
    if (t->kind == TK_PUNCT && (t->punct == P_BANG || t->punct == P_MINUS || t->punct == P_PLUS || t->punct == P_TILDE)) op = t->punct;
    else if (t->kind == TK_IDENT && (t->str == KW.typeof_ || t->str == KW.void_ || t->str == KW.delete_)) op = t->str == KW.typeof_ ? 100 : t->str == KW.void_ ? 101 : 102;
    if (op >= 0) {
        Node *n = mk(p, N_UNARY);
        n->op = (uint8_t)op;
        advance(p);
        if (!(n->a = parse_unary(p))) return NULL;
        if (is_p(p, P_EXP)) return perr(p, "Unary operator used immediately before exponentiation expression. Parenthesis must be used to disambiguate operator precedence");
        return n;
    }
    if (t->kind == TK_IDENT && t->str == KW.await && p->in_async) {
        Node *n = mk(p, N_AWAIT);
        advance(p);
        if (!(n->a = parse_unary(p))) return NULL;
        return n;
    }
    if (t->kind == TK_PUNCT && (t->punct == P_INC || t->punct == P_DEC)) {
        Node *n = mk(p, N_UPDATE);
        n->op = (uint8_t)t->punct;
        n->flags |= NF_PREFIX;
        advance(p);
        if (!(n->a = parse_unary(p))) return NULL;
        if (n->a->k != N_IDENT && n->a->k != N_MEMBER && n->a->k != N_INDEX) return perr(p, "Invalid left-hand side expression in prefix operation");
        return n;
    }
    Node *e = parse_lhs(p, 1);
    if (!e) return NULL;
    t = cur(p);
    /* restricted production: no line terminator before postfix ++/-- */
    if (t->kind == TK_PUNCT && (t->punct == P_INC || t->punct == P_DEC) && !t->nl) {
        if (e->k != N_IDENT && e->k != N_MEMBER && e->k != N_INDEX) return perr(p, "Invalid left-hand side expression in postfix operation");
        Node *n = mk(p, N_UPDATE);
        n->op = (uint8_t)t->punct;
        n->a = e;
        advance(p);
        return n;
    }
    return e;
}

static int parse_args(Parser *p, NodeList *out) {
    if (!expect_p(p, P_LPAREN)) return 0;
    int sn = g_no_in;
    g_no_in = 0;
    while (!is_p(p, P_RPAREN)) {
        Node *a;
        if (is_p(p, P_ELLIPSIS)) {
            a = mk(p, N_SPREAD);
            advance(p);
            if (!(a->a = parse_assign(p))) return 0;
        } else if (!(a = parse_assign(p))) return 0;
        nl_push(p, out, a);
        if (!is_p(p, P_RPAREN) && !expect_p(p, P_COMMA)) return 0;
    }
    g_no_in = sn;
    advance(p);
    return 1;
}

static Node *parse_template(Parser *p) {
    Node *n = mk(p, N_TEMPLATE);
    Token *t = cur(p);
    Node *s = mk(p, N_STR);
    s->str = t->str;
    nl_push(p, &n->list, s);
    int more = t->punct;
    advance(p);
    int sn = g_no_in;
    g_no_in = 0;
    while (more) {
        Node *e = parse_expr(p);
        if (!e) return NULL;
        nl_push(p, &n->list, e);
        t = cur(p);
        if (t->kind != TK_TMIDDLE && t->kind != TK_TTAIL) return perr_tok(p);
        s = mk(p, N_STR);
        s->str = t->str;
        nl_push(p, &n->list, s);
        more = t->kind == TK_TMIDDLE;
        advance(p);
    }
    g_no_in = sn;
    return n;
}

static Node *parse_object(Parser *p) {
    Node *n = mk(p, N_OBJECT);
    advance(p);
    int sn = g_no_in;
    g_no_in = 0;
    while (!is_p(p, P_RBRACE)) {
        Node *pr = mk(p, N_PROP);
        if (is_p(p, P_ELLIPSIS)) {
            advance(p);
            pr->kind = PK_SPREAD;
            if (!(pr->b = parse_assign(p))) return NULL;
        } else {
            int fl = PF_METHOD;
            Token *nx = peek_tok(p, 1);
            int nx_name = !(nx->kind == TK_PUNCT && (nx->punct == P_LPAREN || nx->punct == P_COMMA || nx->punct == P_COLON || nx->punct == P_RBRACE || nx->punct == P_ASSIGN));
            pr->kind = PK_INIT;
            if (is_kw(p, KW.async) && nx_name && !nx->nl) {
                fl |= PF_ASYNC;
                advance(p);
            } else if ((is_kw(p, KW.get) || is_kw(p, KW.set)) && nx_name) {
                pr->kind = is_kw(p, KW.get) ? PK_GET : PK_SET;
                advance(p);
            }
            if (is_p(p, P_STAR)) {
                fl |= PF_GEN;
                advance(p);
            }
            Token *kt = cur(p);
            Node *computed;
            Value key = prop_key_name(p, &computed);
            if (key == V_EXC) return NULL;
            pr->str = key;
            pr->a = computed;
            if (computed) pr->flags |= NF_COMPUTED;
            if (pr->kind == PK_GET || pr->kind == PK_SET || is_p(p, P_LPAREN)) {
                if (pr->kind == PK_INIT) pr->kind = PK_METHOD;
                Node *f = parse_function(p, fl, 0, 1);
                if (!f) return NULL;
                f->fn->name = computed ? V_UNDEF : key;
                pr->b = f;
            } else if (is_p(p, P_COLON)) {
                advance(p);
                if (!(pr->b = parse_assign(p))) return NULL;
                if (pr->b->k == N_FUNC && pr->b->fn->name == V_UNDEF && !computed) pr->b->fn->name = key;
            } else {
                if (kt->kind != TK_IDENT || is_reserved(kt->str)) return perr_tok(p);
                pr->kind = PK_SHORTHAND;
                Node *id = mk(p, N_IDENT);
                id->str = key;
                id->line = kt->line;
                pr->b = id;
                if (is_p(p, P_ASSIGN)) { /* only valid as a destructuring target */
                    advance(p);
                    if (!(pr->c = parse_assign(p))) return NULL;
                }
            }
        }
        nl_push(p, &n->list, pr);
        if (!is_p(p, P_RBRACE) && !expect_p(p, P_COMMA)) return NULL;
    }
    g_no_in = sn;
    advance(p);
    return n;
}

static Node *parse_primary(Parser *p) {
    Token *t = cur(p);
    Node *n;
    switch (t->kind) {
    case TK_NUM:
        n = mk(p, N_NUM);
        n->num = t->num;
        advance(p);
        return n;
    case TK_STR:
        n = mk(p, N_STR);
        n->str = t->str;
        advance(p);
        return n;
    case TK_TEMPLATE: return parse_template(p);
    case TK_IDENT: {
        Value k = t->str;
        if (k == KW.function || (k == KW.async && peek_tok(p, 1)->kind == TK_IDENT && peek_tok(p, 1)->str == KW.function && !peek_tok(p, 1)->nl))
            return parse_function(p, 0, 0, 0);
        if (k == KW.class_) return parse_class(p, 0);
        if (k == KW.this_) {
            advance(p);
            return mk(p, N_THIS);
        }
        if (k == KW.null_ || k == KW.true_ || k == KW.false_) {
            n = mk(p, k == KW.null_ ? N_NULL : N_BOOL);
            n->num = k == KW.true_;
            advance(p);
            return n;
        }
        if (k == KW.super) {
            advance(p);
            if (is_p(p, P_LPAREN)) {
                n = mk(p, N_SUPERCALL);
                if (!parse_args(p, &n->list)) return NULL;
                return n;
            }
            n = mk(p, N_SUPERMEMBER);
            if (is_p(p, P_DOT)) {
                advance(p);
                if (cur(p)->kind != TK_IDENT) return perr_tok(p);
                Node *s = mk(p, N_STR);
                s->str = cur(p)->str;
                n->a = s;
                advance(p);
                return n;
            }
            if (is_p(p, P_LBRACK)) {
                advance(p);
                if (!(n->a = parse_expr(p)) || !expect_p(p, P_RBRACK)) return NULL;
                n->flags |= NF_COMPUTED;
                return n;
            }
            return perr(p, "'super' keyword unexpected here");
        }
        if (k == KW.new_) {
            advance(p);
            if (is_p(p, P_DOT)) {
                advance(p);
                if (!is_kw(p, KW.target)) return perr_tok(p);
                advance(p);
                return mk(p, N_NEWTARGET);
            }
            if (!nest_enter(p)) return NULL;
            n = mk(p, N_NEW);
            n->line = t->line;
            if (!(n->a = parse_lhs(p, 0))) return NULL;
            if (is_p(p, P_LPAREN) && !parse_args(p, &n->list)) return NULL;
            return n;
        }
        if (is_reserved(k)) return perr_tok(p);
        n = mk(p, N_IDENT);
        n->str = k;
        advance(p);
        return n;
    }
    case TK_PUNCT:
        if (t->punct == P_LPAREN) {
            advance(p);
            int sn = g_no_in;
            g_no_in = 0;
            n = parse_expr(p);
            g_no_in = sn;
            if (!n || !expect_p(p, P_RPAREN)) return NULL;
            n->flags |= NF_PAREN;
            return n;
        }
        if (t->punct == P_LBRACK) {
            n = mk(p, N_ARRAY);
            advance(p);
            int sn = g_no_in;
            g_no_in = 0;
            while (!is_p(p, P_RBRACK)) {
                if (is_p(p, P_COMMA)) {
                    advance(p);
                    nl_push(p, &n->list, mk(p, N_HOLE));
                    continue;
                }
                Node *e;
                if (is_p(p, P_ELLIPSIS)) {
                    e = mk(p, N_SPREAD);
                    advance(p);
                    if (!(e->a = parse_assign(p))) return NULL;
                } else if (!(e = parse_assign(p))) return NULL;
                nl_push(p, &n->list, e);
                if (!is_p(p, P_RBRACK) && !expect_p(p, P_COMMA)) return NULL;
            }
            g_no_in = sn;
            advance(p);
            return n;
        }
        if (t->punct == P_LBRACE) return parse_object(p);
        return perr_tok(p);
    default: return perr_tok(p);
    }
}

/* Member access, calls and optional chains. allow_call = 0 parses the
   callee of `new`, which stops before an argument list. */
static Node *parse_lhs_inner(Parser *p, int allow_call);
static Node *parse_lhs(Parser *p, int allow_call) {
    int saved = p->nest;
    Node *n = parse_lhs_inner(p, allow_call);
    p->nest = saved;
    return n;
}

/* Each member access or call in a chain nests the tree one level deeper. */
static Node *parse_lhs_inner(Parser *p, int allow_call) {
    Node *e = parse_primary(p);
    if (!e) return NULL;
    int chain = 0;
    for (;;) {
        if (!nest_enter(p)) return NULL;
        Token *t = cur(p);
        int optional = 0;
        if (t->kind == TK_PUNCT && t->punct == P_QDOT) {
            if (!allow_call) return perr(p, "Invalid optional chain from new expression");
            optional = 1;
            chain = 1;
            advance(p);
            t = cur(p);
            if (t->kind == TK_IDENT) {
                Node *m = mk(p, N_MEMBER);
                m->a = e;
                m->str = t->str;
                m->flags |= NF_OPTIONAL;
                advance(p);
                e = m;
                continue;
            }
        }
        if (t->kind == TK_PUNCT && t->punct == P_DOT && !optional) {
            advance(p);
            if (cur(p)->kind != TK_IDENT) return perr_tok(p);
            Node *m = mk(p, N_MEMBER);
            m->a = e;
            m->str = cur(p)->str;
            advance(p);
            e = m;
        } else if (t->kind == TK_PUNCT && t->punct == P_LBRACK) {
            advance(p);
            Node *m = mk(p, N_INDEX);
            m->a = e;
            int sn = g_no_in;
            g_no_in = 0;
            m->b = parse_expr(p);
            g_no_in = sn;
            if (!m->b || !expect_p(p, P_RBRACK)) return NULL;
            if (optional) m->flags |= NF_OPTIONAL;
            e = m;
        } else if (t->kind == TK_PUNCT && t->punct == P_LPAREN && allow_call) {
            Node *c = mk(p, N_CALL);
            c->a = e;
            if (optional) c->flags |= NF_OPTIONAL;
            if (!parse_args(p, &c->list)) return NULL;
            e = c;
        } else if (t->kind == TK_TEMPLATE) {
            return perr(p, "Tagged templates are not supported");
        } else {
            if (optional) return perr_tok(p);
            break;
        }
    }
    if (chain) {
        Node *c = mk(p, N_CHAIN);
        c->a = e;
        return c;
    }
    return e;
}
