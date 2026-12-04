/* Marlinspike: shared declarations for the whole engine. */
#ifndef MS_H
#define MS_H

#include "plat.h"

/* ---------------------------------------------------------------- values
   NaN-boxing. Every Value is 64 bits. A double is stored as itself; hardware
   NaNs are 0x7FF8... or 0xFFF8..., both below TAG_SPECIAL. Everything else
   lives in the negative quiet-NaN space that no arithmetic produces. */
typedef uint64_t Value;

#define TAG_SPECIAL 0xFFF9000000000000ULL
#define TAG_PTR 0xFFFA000000000000ULL
#define TAG_MASK 0xFFFF000000000000ULL

#define V_UNDEF (TAG_SPECIAL | 1)
#define V_NULL (TAG_SPECIAL | 2)
#define V_FALSE (TAG_SPECIAL | 3)
#define V_TRUE (TAG_SPECIAL | 4)
#define V_HOLE (TAG_SPECIAL | 5) /* array hole, TDZ marker */
#define V_EXC (TAG_SPECIAL | 6)  /* "an exception is pending" */

static inline int v_isnum(Value v) { return v < TAG_SPECIAL; }
static inline double v_num(Value v) {
    double d;
    memcpy(&d, &v, 8);
    return d;
}
static inline Value v_mknum(double d) {
    Value v;
    memcpy(&v, &d, 8);
    return v;
}
static inline int v_isptr(Value v) { return (v & TAG_MASK) == TAG_PTR; }
static inline void *v_ptr(Value v) { return (void *)(uintptr_t)(v & 0x0000FFFFFFFFFFFFULL); }
static inline Value v_mkptr(const void *p) { return TAG_PTR | (uint64_t)(uintptr_t)p; }
static inline Value v_bool(int b) { return b ? V_TRUE : V_FALSE; }
static inline int v_isnullish(Value v) { return v == V_UNDEF || v == V_NULL; }

/* ---------------------------------------------------------------- heap */
enum { T_STRING = 1, T_SYMBOL, T_OBJECT, T_CELL, T_PROTO };
enum {
    OC_PLAIN, OC_ARRAY, OC_FUNC, OC_NATIVE, OC_BOUND, OC_ERROR, OC_PRIM,
    OC_MAP, OC_SET, OC_GEN, OC_PROMISE, OC_ITER, OC_ARGS
};

typedef struct GC {
    struct GC *next;
    uint8_t type, mark, perm, cls;
    uint32_t size;
} GC;

typedef struct Str {
    GC h;
    uint32_t len, hash;
    uint8_t atom, idxstate; /* idxstate: 0 unknown, 1 array index, 2 not */
    uint32_t idx;
    uint16_t c[];
} Str;

typedef struct Sym {
    GC h;
    Value desc;
} Sym;

typedef struct Cell {
    GC h;
    Value v;
} Cell;

/* Property attributes. */
#define A_W 1
#define A_E 2
#define A_C 4
#define A_ACC 8
#define A_DEFAULT (A_W | A_E | A_C)

struct Obj;
/* A hidden class. Shared shapes form a transition tree rooted at a prototype
   and never change. A dictionary shape belongs to one object and mutates. */
typedef struct Shape {
    struct Shape *parent;
    Value key;
    uint32_t count, id;
    uint8_t attrs, dict;
    struct Obj *proto;
    struct Shape **trans;
    uint32_t ntrans, ctrans;
    Value *keys;
    uint8_t *kattr;
    int32_t *hidx;
    uint32_t hcap, built, kcap;
    struct Shape *next_all;
} Shape;

typedef struct Obj {
    GC h;
    Shape *shape;
    struct Obj *proto;
    Value *slots;
    uint32_t scap;
    uint8_t ext, isproto;
    Shape *child_root;
} Obj;

typedef struct ObjArray {
    Obj o;
    Value *el;
    uint32_t len, cap;
} ObjArray;

struct Proto;
typedef struct ObjFunc {
    Obj o;
    struct Proto *fp;
    Cell **up;
    Obj *home;
} ObjFunc;

struct VM;
typedef Value (*NativeFn)(struct VM *vm, Value thisv, Value *args, int argc, Value newt);
typedef struct ObjNative {
    Obj o;
    NativeFn fn;
    Value name;
    int arity;
    uint8_t ctor;
    Value data[2];
} ObjNative;

typedef struct ObjBound {
    Obj o;
    Value target, thisv;
    Value *args;
    int nargs;
} ObjBound;

typedef struct ObjPrim {
    Obj o;
    Value prim;
} ObjPrim;

/* Insertion-ordered hash table for Map and Set. Deleted entries keep their
   place as tombstones so live iterators stay valid. */
typedef struct MapEnt {
    Value k, v;
    int32_t next;
    uint8_t live;
} MapEnt;
typedef struct ObjMap {
    Obj o;
    MapEnt *e;
    uint32_t n, cap, live;
    int32_t *buckets;
    uint32_t nb;
} ObjMap;

#define MAX_HANDLERS 32
typedef struct Handler {
    int pc, reg, fin, sp;
} Handler;

enum { GEN_START, GEN_SUSPENDED, GEN_RUNNING, GEN_DONE };
typedef struct ObjGen {
    Obj o;
    struct ObjFunc *fn;
    Value thisv;
    Value *regs;
    int nregs, pc, state, resume_reg;
    Handler hs[MAX_HANDLERS];
    int nh;
    Value *args;
    int nargs;
    uint8_t is_async;
    Value promise; /* async functions: the result promise */
} ObjGen;

enum { PR_PENDING, PR_FULFILLED, PR_REJECTED };
typedef struct ObjPromise {
    Obj o;
    int state;
    Value result;
    Value reactions; /* array of [onFul, onRej, resolve, reject] groups */
    uint8_t handled;
} ObjPromise;

enum { IT_ARRAY_VALUES, IT_STRING, IT_MAP, IT_SET };
typedef struct ObjIter {
    Obj o;
    int kind;
    Value target;
    uint32_t idx;
    uint8_t done, sel; /* sel: 0 keys, 1 values, 2 entries */
} ObjIter;

/* Inline cache entry. holder == NULL: own property. Otherwise the property
   was found on holder and the entry is valid only while proto_epoch matches. */
#define IC_WAYS 4
typedef struct ICEnt {
    Shape *shape;
    Obj *holder;
    Shape *to; /* store ICs: the shape after adding the property */
    uint32_t slot, epoch;
} ICEnt;
typedef struct IC {
    ICEnt e[IC_WAYS];
    uint8_t n, mega;
    uint32_t hits, misses, line;
    Value name;
} IC;

enum {
    PF_ARROW = 1, PF_GEN = 2, PF_ASYNC = 4, PF_METHOD = 8, PF_CTOR = 16,
    PF_DERIVED = 32, PF_CLASS = 64, PF_SCRIPT = 128, PF_THISCELL = 256
};

typedef struct Proto {
    GC h;
    int32_t *code;
    int ncode;
    int32_t *lines;
    Value *consts;
    int nconsts;
    struct Proto **protos;
    int nprotos;
    int nparams, nregs, ncaps, flags, line, arity;
    uint16_t *caps; /* bit 15 set: parent's local register; else parent's upvalue */
    IC *ics;
    int nics;
    Value name;
    int this_reg; /* register holding `this` (a Cell when PF_THISCELL) */
} Proto;

/* ---------------------------------------------------------------- VM */
#define STACK_SIZE (1 << 18)
#define MAX_DEPTH 900

typedef struct Root {
    Value *p;
    size_t n;
} Root;

typedef struct VM {
    Value *stack;
    Value *sp;
    int depth;
    Value exc;
    Obj *global, *lexical;
    /* intrinsics */
    Obj *object_proto, *function_proto, *array_proto, *string_proto, *number_proto,
        *boolean_proto, *symbol_proto, *error_proto, *map_proto, *set_proto, *gen_proto,
        *promise_proto, *iter_proto, *array_iter_proto, *map_iter_proto, *set_iter_proto,
        *string_iter_proto;
    Obj *error_ctors[8], *error_protos[8];
    Value sym_iterator, sym_async_iterator, sym_has_instance, sym_to_primitive, sym_to_string_tag;
    Value promise_ctor, array_ctor;
    Value return_signal;
    Value microtasks; /* array used as a queue */
    uint32_t mt_head;
    Value unhandled; /* rejected promises with no handler yet (array) */
    /* gc */
    GC *heap;
    size_t bytes, threshold;
    int gc_request, gc_stress, gc_count, in_gc;
    Root *roots;
    int nroots, croots;
    /* stats and modes */
    uint32_t proto_epoch;
    int ic_enabled, ic_stats, trace, dump_bytecode;
    Proto **all_protos;
    int nprotos_all, cprotos_all;
    /* trace output for the browser page */
    char *tbuf;
    size_t tlen, tcap;
    long trace_steps, trace_limit;
    int error_line;
} VM;

extern VM *g_vm;

/* gc.c */
void *gc_alloc(VM *vm, size_t size, int type, int cls);
void gc_collect(VM *vm);
void gc_safepoint(VM *vm);
void vm_root(VM *vm, Value *p, size_t n);
void vm_unroot(VM *vm, int n);
void gc_free_all(VM *vm);

/* str.c */
Str *str_new(VM *vm, const uint16_t *c, uint32_t len);
Value str_from_utf8(VM *vm, const char *s, size_t n);
Value str_cstr(VM *vm, const char *s);
Value str_ascii_atom(VM *vm, const char *s);
Value atom_intern(VM *vm, Value s);
Value str_concat(VM *vm, Value a, Value b);
Value str_sub(VM *vm, Value s, uint32_t from, uint32_t to);
int str_eq(Str *a, Str *b);
int str_cmp(Str *a, Str *b);
uint32_t str_hash(Str *s);
int str_is_index(Str *s, uint32_t *out);
char *str_to_utf8(Str *s, size_t *outlen); /* malloc'd */
int str_eq_ascii(Str *s, const char *a);
Value num_to_str(VM *vm, double d);
Value index_key(VM *vm, uint32_t i);
static inline int v_isstr(Value v) { return v_isptr(v) && ((GC *)v_ptr(v))->type == T_STRING; }
static inline Str *v_str(Value v) { return (Str *)v_ptr(v); }
static inline int v_issym(Value v) { return v_isptr(v) && ((GC *)v_ptr(v))->type == T_SYMBOL; }
static inline int v_isobj(Value v) { return v_isptr(v) && ((GC *)v_ptr(v))->type == T_OBJECT; }
static inline Obj *v_obj(Value v) { return (Obj *)v_ptr(v); }
static inline int v_iscls(Value v, int cls) { return v_isobj(v) && v_obj(v)->h.cls == cls; }

/* Growable byte buffer. */
typedef struct Buf {
    char *p;
    size_t n, cap;
} Buf;
void buf_put(Buf *b, const char *s, size_t n);
void buf_puts(Buf *b, const char *s);
void buf_putc(Buf *b, char c);
void buf_printf(Buf *b, const char *fmt, ...);
void buf_put_str(Buf *b, Str *s); /* UTF-16 -> UTF-8 */
void buf_put_str_range(Buf *b, Str *s, uint32_t from, uint32_t to);
int ms_snprintf(char *out, size_t cap, const char *fmt, ...);
int ms_vsnprintf(char *out, size_t cap, const char *fmt, va_list ap);

/* numconv.c */
int dtoa_shortest(double v, char *digits, int *exp10); /* returns ndigits; v > 0 finite */
void num_format(double d, char *out);                  /* JS Number::toString(10) */
double str_to_double(const char *s, size_t n, int *ok);  /* decimal literal, exact rounding */
int num_to_fixed(double d, int f, char *out, size_t cap);
int num_to_radix(double d, int radix, char *out, size_t cap);
double ms_fmod(double x, double y);

/* object.c */
Shape *shape_root(VM *vm, Obj *proto);
int shape_lookup(Shape *s, Value key);
Obj *obj_new(VM *vm, Obj *proto, int cls, size_t size);
Obj *obj_plain(VM *vm);
ObjArray *arr_new(VM *vm, uint32_t cap);
void arr_push(VM *vm, ObjArray *a, Value v);
void arr_setlen(VM *vm, ObjArray *a, uint32_t len);
Value prop_get(VM *vm, Value objv, Value key);           /* full [[Get]] on any value */
Value prop_get_recv(VM *vm, Obj *o, Value key, Value recv);
int prop_set(VM *vm, Value objv, Value key, Value v);    /* 0 on exception */
int obj_define(VM *vm, Obj *o, Value key, Value v, int attrs); /* own data or accessor */
int obj_delete(VM *vm, Obj *o, Value key);
int obj_has(VM *vm, Obj *o, Value key);
int obj_get_own(VM *vm, Obj *o, Value key, Value *out, int *attrs);
Value obj_own_keys(VM *vm, Obj *o, int only_enum, int with_symbols); /* array */
Value to_property_key(VM *vm, Value v);
void obj_set_proto(VM *vm, Obj *o, Obj *proto);
Value get_by_ic(VM *vm, Value objv, Value key, IC *ic);
int set_by_ic(VM *vm, Value objv, Value key, Value v, IC *ic);
Value accessor_pair(VM *vm, Value getter, Value setter);
void ic_report(VM *vm, Buf *out);
extern uint32_t g_shape_count, g_shape_baseline;
extern Shape *g_all_shapes;
static inline uint32_t key_index(Value key, int *ok) {
    if (v_isstr(key)) {
        uint32_t i;
        if (str_is_index(v_str(key), &i)) { *ok = 1; return i; }
    }
    *ok = 0;
    return 0;
}

/* ops.c */
Value throw_error(VM *vm, int kind, const char *fmt, ...);
enum { E_ERROR, E_TYPE, E_RANGE, E_REFERENCE, E_SYNTAX, E_EVAL, E_URI };
Value to_primitive(VM *vm, Value v, int hint); /* hint: 0 default, 1 number, 2 string */
int to_number(VM *vm, Value v, double *out);
Value to_string(VM *vm, Value v);
Value to_object(VM *vm, Value v);
int to_boolean(Value v);
double to_integer(double d);
int32_t to_int32(double d);
uint32_t to_uint32(double d);
double str_to_number(Str *s);
int strict_equals(Value a, Value b);
int same_value_zero(Value a, Value b);
int same_value(Value a, Value b);
int loose_equals(VM *vm, Value a, Value b); /* -1 on exception */
Value op_add(VM *vm, Value a, Value b);
Value op_typeof(VM *vm, Value v);
int op_instanceof(VM *vm, Value v, Value ctor); /* -1 on exception */
int op_compare(VM *vm, Value a, Value b, int swap, int *res); /* 0 on exception */
int is_callable(Value v);
int is_constructor(Value v);
Value vm_call(VM *vm, Value fn, Value thisv, Value *args, int argc);
Value vm_construct(VM *vm, Value fn, Value *args, int argc, Value newt);
Value vm_invoke(VM *vm, Value obj, Value key, Value *args, int argc);
Value get_iterator(VM *vm, Value v);
int iter_step(VM *vm, Value iter, Value *out); /* 1 value, 0 done, -1 exc */
void iter_close(VM *vm, Value iter);
Value iter_result(VM *vm, Value v, int done);
Value make_error(VM *vm, int kind, Value msg);
Value array_from_iterable(VM *vm, Value v);
Obj *ctor_proto_from(VM *vm, Value newt, Obj *dflt);

/* interp.c */
typedef struct Frame {
    ObjFunc *fn;
    Proto *p;
    Value *r;
    Value thisv, newt;
    Value *argv;
    int argc, pc, nh, pending;
    Handler hs[MAX_HANDLERS];
    ObjGen *gen;
} Frame;
Value interp(VM *vm, Frame *f);
Value call_closure(VM *vm, ObjFunc *fn, Value thisv, Value *args, int argc, Value newt);
Value gen_resume(VM *vm, ObjGen *g, Value sent, int mode); /* mode 0 next, 1 throw, 2 return */
Value make_closure(VM *vm, Proto *p, Frame *parent);

/* builtins */
void builtins_init(VM *vm);
void init_object(VM *vm);
void init_array(VM *vm);
void init_string(VM *vm);
void init_misc(VM *vm);
void init_number_math(VM *vm);
void init_collections(VM *vm);
void init_promise(VM *vm);
Value native_new(VM *vm, NativeFn fn, const char *name, int arity, int ctor);
Value def_native(VM *vm, Obj *o, const char *name, NativeFn fn, int arity);
void def_value(VM *vm, Obj *o, const char *name, Value v, int attrs);
Value make_ctor(VM *vm, const char *name, NativeFn fn, int arity, Obj *proto);
int run_microtasks(VM *vm);
void clear_microtasks(VM *vm);
Value promise_new(VM *vm);
void promise_resolve_with(VM *vm, Value p, Value v);
void promise_reject_with(VM *vm, Value p, Value v);
Value promise_then_native(VM *vm, Value p, Value onful, Value onrej);
Value promise_resolved(VM *vm, Value v);
int map_find(ObjMap *m, Value k);
void map_set(VM *vm, ObjMap *m, Value k, Value v);
Value array_sort(VM *vm, ObjArray *a, Value cmp);
Value fn_name(VM *vm, Obj *f);

/* inspect.c, json.c */
void inspect(VM *vm, Buf *b, Value v, int depth, int top);
void inspect_depth(VM *vm, Buf *b, Value v, int indent, int maxdepth);
Value json_parse(VM *vm, Value text);
Value json_stringify(VM *vm, Value v, Value replacer, Value indent);
Value json_revive(VM *vm, Value v, Value reviver);
void print_uncaught(VM *vm, Value exc);

/* compiler / front end */
typedef struct CompileResult {
    Proto *proto;
    char err[256];
    int err_line;
} CompileResult;
CompileResult compile_source(VM *vm, const char *src, size_t n, int repl);
void disasm(VM *vm, Proto *p, Buf *out);
int disasm_instr(VM *vm, Proto *p, int pc, Buf *b);
void json_cstr(Buf *b, const char *s);
const char *op_name(int op);
void dump_tokens_json(VM *vm, const char *src, size_t n, Buf *out);
int dump_ast_json(VM *vm, const char *src, size_t n, Buf *out);

/* Frequently used property names, interned once at startup. */
#define ATOM_LIST(X) X(length) X(name) X(prototype) X(constructor) X(message) X(next) X(done) \
    X(value) X(get) X(set) X(writable) X(enumerable) X(configurable) X(toString) X(valueOf) \
    X(then) X(cause) X(toJSON) X(return_) X(empty) X(undefined) X(null_) X(boolean) X(number) \
    X(string) X(symbol) X(object) X(function) X(true_) X(false_) X(zero) X(size)
typedef struct Atoms {
#define X(n) Value n;
    ATOM_LIST(X)
#undef X
} Atoms;
extern Atoms A;
void atoms_init(VM *vm);
void atoms_reset(void);

/* vm lifecycle (main.c / wasm.c call these) */
VM *vm_new(void);
void vm_free(VM *vm);
int vm_run_source(VM *vm, const char *src, size_t n, int repl, Buf *result);
void trace_emit(VM *vm, Frame *f, int pc);
void trace_shapes(VM *vm, Buf *b);

#endif
