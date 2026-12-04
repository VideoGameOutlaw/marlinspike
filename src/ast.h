/* Tokens, syntax tree and scopes shared by the lexer, parser and compiler. */
#ifndef MS_AST_H
#define MS_AST_H

#include "ms.h"

enum {
    TK_EOF, TK_NUM, TK_STR, TK_IDENT, TK_PUNCT,
    TK_TEMPLATE /* `...` or `...${ */, TK_TMIDDLE /* }...${ */, TK_TTAIL /* }...` */
};

#define PUNCTS(X)                                                                          \
    X(LBRACE, "{") X(RBRACE, "}") X(LPAREN, "(") X(RPAREN, ")") X(LBRACK, "[") X(RBRACK, "]") \
    X(SEMI, ";") X(COMMA, ",") X(DOT, ".") X(ELLIPSIS, "...") X(QDOT, "?.") X(QUEST, "?")   \
    X(COLON, ":") X(ARROW, "=>") X(ASSIGN, "=") X(EQ, "==") X(NE, "!=") X(SEQ, "===")       \
    X(SNE, "!==") X(LT, "<") X(GT, ">") X(LE, "<=") X(GE, ">=") X(PLUS, "+") X(MINUS, "-")  \
    X(STAR, "*") X(SLASH, "/") X(PERCENT, "%") X(EXP, "**") X(INC, "++") X(DEC, "--")       \
    X(SHL, "<<") X(SHR, ">>") X(USHR, ">>>") X(AMP, "&") X(PIPE, "|") X(CARET, "^")         \
    X(BANG, "!") X(TILDE, "~") X(AND, "&&") X(OR, "||") X(NULLISH, "??")                    \
    X(PLUS_A, "+=") X(MINUS_A, "-=") X(STAR_A, "*=") X(SLASH_A, "/=") X(PERCENT_A, "%=")   \
    X(EXP_A, "**=") X(SHL_A, "<<=") X(SHR_A, ">>=") X(USHR_A, ">>>=") X(AMP_A, "&=")       \
    X(PIPE_A, "|=") X(CARET_A, "^=") X(AND_A, "&&=") X(OR_A, "||=") X(NULLISH_A, "?\?=")

enum {
#define X(n, s) P_##n,
    PUNCTS(X)
#undef X
        P__COUNT
};
extern const char *const punct_text[];

typedef struct Token {
    uint8_t kind, nl;
    uint16_t punct;
    int line, col, start, end;
    double num;
    Value str; /* identifier atom, string value, cooked template text */
} Token;

typedef struct Lexer {
    VM *vm;
    const char *src;
    size_t n, pos;
    int line, linestart;
    Token *toks;
    int ntoks, ctoks;
    int braces[64];
    int nbraces, depth;
    char err[200];
    int errline;
} Lexer;

int lex_all(Lexer *lx);

enum {
    N_PROGRAM, N_VAR, N_DECLARATOR, N_FUNCDECL, N_CLASSDECL, N_RETURN, N_IF, N_FOR, N_FORIN, N_FOROF,
    N_WHILE, N_DOWHILE, N_BREAK, N_CONTINUE, N_THROW, N_TRY, N_SWITCH, N_CASE, N_BLOCK, N_EXPR,
    N_EMPTY, N_LABELED,
    N_NUM, N_STR, N_TEMPLATE, N_IDENT, N_THIS, N_SUPERMEMBER, N_SUPERCALL, N_ARRAY, N_OBJECT, N_PROP,
    N_FUNC, N_CLASS, N_UNARY, N_UPDATE, N_BINARY, N_LOGICAL, N_ASSIGN, N_COND, N_CALL, N_NEW,
    N_MEMBER, N_INDEX, N_SEQ, N_SPREAD, N_YIELD, N_AWAIT, N_CHAIN, N_HOLE, N_BOOL, N_NULL,
    N_UNDEF_LIT, N_ARRAYPAT, N_OBJPAT, N_ASSIGNPAT, N_REST, N_NEWTARGET
};

/* Property kinds for N_PROP and class members. */
enum { PK_INIT, PK_GET, PK_SET, PK_SPREAD, PK_METHOD, PK_SHORTHAND };
/* Variable kinds. */
enum { VK_VAR, VK_LET, VK_CONST, VK_PARAM, VK_FUNC, VK_CLASS, VK_CATCH, VK_CALLEE };

struct Scope;
struct Binding;
struct FuncInfo;

typedef struct NodeList {
    struct Node **v;
    int n, cap;
} NodeList;

typedef struct Node {
    uint8_t k, op, kind, flags; /* flags: computed, static, optional, delegate, prefix */
    int line;
    double num;
    Value str;
    struct Node *a, *b, *c, *d;
    NodeList list;
    struct Binding *bind;
    struct Scope *scope;
    struct FuncInfo *fn;
} Node;

#define NF_COMPUTED 1
#define NF_STATIC 2
#define NF_OPTIONAL 4
#define NF_DELEGATE 8
#define NF_PREFIX 16
#define NF_PAREN 32

typedef struct Binding {
    Value name;
    int kind, reg, captured, global, lexglobal;
    struct Scope *scope;
    struct Binding *next;
} Binding;

enum { SC_FUNC, SC_BLOCK, SC_CATCH, SC_CLASS };
typedef struct Scope {
    int kind;
    struct Scope *parent;
    struct FuncInfo *fn;
    Binding *binds;
} Scope;

typedef struct FuncInfo {
    Value name;
    NodeList params;
    NodeList body;
    Node *expr_body;
    int flags, line, uses_args, uses_this, simple_params;
    Scope *scope;   /* parameter and var scope */
    Scope *bscope;  /* body lexical scope */
    struct FuncInfo *parent;
    Binding *this_bind; /* a pseudo-binding for `this`, captured by arrows */
    Node *class_node;   /* for constructors: the class (fields not supported) */
    Binding *self;      /* named function expression binding */
    int is_script;
} FuncInfo;

typedef struct Parser {
    VM *vm;
    Lexer *lx;
    Token *t;
    int i;
    char err[256];
    int errline;
    void *arena;
    FuncInfo *fn;
    int in_gen, in_async;
    int nest; /* syntactic nesting, bounded so later recursive passes cannot overflow the C stack */
} Parser;

/* Keyword and contextual names, interned per VM. */
#define KW_LIST(X) X(var) X(let) X(const_) X(function) X(class_) X(return_) X(if_) X(else_) X(for_) \
    X(while_) X(do_) X(break_) X(continue_) X(throw_) X(try_) X(catch_) X(finally) X(switch_) \
    X(case_) X(default_) X(new_) X(delete_) X(typeof_) X(void_) X(in) X(of) X(instanceof) X(this_) \
    X(super) X(null_) X(true_) X(false_) X(yield) X(async) X(await) X(get) X(set) X(static_) \
    X(extends) X(constructor) X(arguments) X(target) X(debugger) X(with) X(import) X(export) X(enum_)
typedef struct Keywords {
#define X(n) Value n;
    KW_LIST(X)
#undef X
} Keywords;
extern Keywords KW;
void keywords_init(VM *vm);

void *p_alloc(Parser *p, size_t n);
Token *cur(Parser *p);
Token *peek_tok(Parser *p, int k);
int is_p(Parser *p, int punct);
int is_kw(Parser *p, Value kw);
int is_reserved(Value atom);
void advance(Parser *p);
int expect_p(Parser *p, int punct);
void *perr(Parser *p, const char *msg);
void *perr_tok(Parser *p);
int consume_semi(Parser *p);
Node *mk(Parser *p, int k);
Node *parse_expr(Parser *p);
Node *parse_assign(Parser *p);
/* Deeper programs are rejected with a RangeError, as Node does. */
#define MAX_NEST 1000
int nest_enter(Parser *p);
Node *parse_function(Parser *p, int flags, int is_decl, int is_method);
Node *parse_class(Parser *p, int is_decl);
Node *parse_binding_target(Parser *p);
Node *parse_binding_element(Parser *p);
Node *parse_arrow(Parser *p, int is_async);
Node *expr_to_pattern(Parser *p, Node *e);
int parse_params(Parser *p, FuncInfo *fi);
FuncInfo *new_func(Parser *p, int flags);
Value prop_key_name(Parser *p, Node **computed);
extern int g_no_in;
Node *parse_program(Parser *p);
void nl_push(Parser *p, NodeList *l, Node *n);
void arena_free(void *arena);

#endif
