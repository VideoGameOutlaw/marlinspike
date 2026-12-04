/* Compiler internals shared by compiler.c (scopes, statements) and
   compile_expr.c (expressions, patterns). */
#ifndef MS_COMP_H
#define MS_COMP_H

#include "ast.h"
#include "bytecode.h"

typedef struct PatchList {
    int *v;
    int n, cap;
} PatchList;

typedef struct Loop {
    struct Loop *prev;
    Value labels[4];
    int nlabels;
    int is_loop;
    PatchList brk, cont;
    int brk_h, brk_f, cont_h, cont_f;
} Loop;

enum { FIN_TRY, FIN_FOROF };
typedef struct Fin {
    int kind, kind_reg, val_reg, iter_reg, hdepth;
    PatchList entry;
    /* break/continue targets routed through this finally */
    Loop *jt[16];
    int jcont[16];
    int nj;
} Fin;

typedef struct FS {
    struct FS *parent;
    FuncInfo *fi;
    VM *vm;
    int32_t *code;
    int32_t *lines;
    int ncode, ccode;
    Value *consts;
    int nconsts, cconsts;
    Proto **protos;
    int nprotos, cprotos;
    IC *ics;
    int nics, cics;
    uint16_t caps[256];
    Binding *capb[256];
    int ncaps;
    int nlocals, tmp, maxreg, this_reg;
    int hdepth;
    Loop *loop;
    Fin *fin[64];
    int nfin;
    int line;
    PatchList *chain;
    char *err;
    int *errline;
} FS;

/* emit helpers (compiler.c) */
int emit(FS *fs, int op, ...);
int here(FS *fs);
void patch(FS *fs, int at, int target);
void pl_add(PatchList *l, int at);
void pl_patch(FS *fs, PatchList *l, int target);
int kconst(FS *fs, Value v);
int knum(FS *fs, double d);
int new_ic(FS *fs, Value name);
int tmp(FS *fs);
void cerr(FS *fs, const char *msg);
int fs_upval(FS *fs, Binding *b);
Binding *lookup(Scope *s, Value name);
void get_var(FS *fs, Node *id, int dst);
void set_var(FS *fs, Node *id, int src, int is_init);
int compile_function(FS *fs, FuncInfo *fi);
void compile_stmt(FS *fs, Node *n);
void compile_jump_out(FS *fs, Loop *target, int is_continue);
void compile_return(FS *fs, int reg);
void load_this(FS *fs, int dst);

/* compile_expr.c */
void expr(FS *fs, Node *n, int dst);
int expr_any(FS *fs, Node *n);
void assign_pattern(FS *fs, Node *pat, int src, int is_decl);
void compile_class(FS *fs, Node *n, int dst);
int is_pure(Node *n);

#endif
