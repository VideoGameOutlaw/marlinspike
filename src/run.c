/* Running a script, the disassembler, and the JSON views used by the
   browser page (tokens, syntax tree, execution trace, hidden classes). */
#include "ast.h"
#include "bytecode.h"

const char *const op_names[] = {
#define X(n, s) #n,
    OPCODES(X)
#undef X
};
const char *const op_operands[] = {
#define X(n, s) s,
    OPCODES(X)
#undef X
};

int report_unhandled(VM *vm);

int vm_run_source(VM *vm, const char *src, size_t n, int repl, Buf *result) {
    CompileResult cr = compile_source(vm, src, n, repl);
    if (!cr.proto) {
        Buf b = {0};
        buf_printf(&b, "%s (line %d)\n", cr.err, cr.err_line);
        ms_write(2, b.p, b.n);
        free(b.p);
        return 1;
    }
    if (vm->dump_bytecode) {
        Buf b = {0};
        disasm(vm, cr.proto, &b);
        ms_write(1, b.p, b.n);
        free(b.p);
    }
    Frame top;
    memset(&top, 0, sizeof top);
    Value fn = make_closure(vm, cr.proto, &top);
    *vm->sp++ = fn;
    vm->error_line = 0;
    Value r = call_closure(vm, (ObjFunc *)v_obj(fn), V_UNDEF, NULL, 0, V_UNDEF);
    int status = 0;
    if (r == V_EXC) {
        Value e = vm->exc;
        vm->exc = V_UNDEF;
        vm->sp[0] = e;
        vm->sp++;
        ms_write(2, "Uncaught ", 9);
        print_uncaught(vm, e);
        vm->sp--;
        status = 1;
    } else if (result) {
        vm->sp[0] = r;
        vm->sp++;
        inspect(vm, result, r, 0, 0);
        vm->sp--;
    }
    /* Node exits as soon as an exception goes uncaught, so pending promise
       jobs never run; the REPL keeps going and drains them. */
    if (status && !repl) clear_microtasks(vm);
    else if (run_microtasks(vm)) status = 1;
    else if (report_unhandled(vm)) status = 1;
    vm->sp--;
    return status;
}

/* ---- disassembler */
static void put_value(VM *vm, Buf *b, Value v) {
    if (v_isstr(v)) {
        Buf t = {0};
        inspect(vm, &t, v, 0, 0);
        if (t.n > 40) {
            t.n = 37;
            buf_puts(&t, "...");
        }
        buf_put(b, t.p, t.n);
        free(t.p);
    } else inspect(vm, b, v, 0, 0);
}

/* Text of the instruction at pc; returns the pc of the next one. */
int disasm_instr(VM *vm, Proto *p, int pc, Buf *b) {
    int op = p->code[pc];
    const char *ops = op_operands[op];
    buf_puts(b, op_names[op]);
    for (int i = 0; ops[i]; i++) {
        int x = p->code[pc + 1 + i];
        buf_puts(b, i ? ", " : " ");
        switch (ops[i]) {
        case 'r': buf_printf(b, "r%d", x); break;
        case 'k': put_value(vm, b, p->consts[x]); break;
        case 'j': buf_printf(b, "->%d", x); break;
        case 'c': buf_printf(b, "ic%d", x); break;
        case 'p': {
            char *cn = str_to_utf8(v_str(p->protos[x]->name), NULL);
            buf_printf(b, "<fn %s>", cn[0] ? cn : "anonymous");
            free(cn);
            break;
        }
        default: buf_printf(b, "%d", x); break;
        }
    }
    return pc + 1 + (int)strlen(ops);
}

static void disasm_one(VM *vm, Proto *p, Buf *b) {
    char *nm = str_to_utf8(v_str(p->name), NULL);
    buf_printf(b, "function %s (line %d): %d params, %d registers, %d upvalues, this in r%d\n", nm[0] ? nm : "<anonymous>",
               p->line, p->nparams, p->nregs, p->ncaps, p->this_reg);
    free(nm);
    for (int pc = 0; pc < p->ncode;) {
        buf_printf(b, "  %d  [%d]  ", pc, p->lines[pc]);
        pc = disasm_instr(vm, p, pc, b);
        buf_putc(b, '\n');
    }
    for (int i = 0; i < p->nprotos; i++) {
        buf_putc(b, '\n');
        disasm_one(vm, p->protos[i], b);
    }
}

void disasm(VM *vm, Proto *p, Buf *out) { disasm_one(vm, p, out); }

/* ---- JSON helpers for the page */
static void json_str(Buf *b, Str *s) {
    buf_putc(b, '"');
    for (uint32_t i = 0; i < s->len; i++) {
        uint16_t c = s->c[i];
        if (c == '"' || c == '\\') {
            buf_putc(b, '\\');
            buf_putc(b, (char)c);
        } else if (c < 0x20) buf_printf(b, "\\u%x%x%x%x", 0, 0, c >> 4, c & 15);
        else {
            Str *t = (Str *)malloc(sizeof(Str) + 4);
            memset(t, 0, sizeof(Str));
            t->len = 1;
            t->c[0] = c;
            if (c >= 0xD800 && c <= 0xDBFF && i + 1 < s->len) {
                t->c[1] = s->c[++i];
                t->len = 2;
            }
            buf_put_str(b, t);
            free(t);
        }
    }
    buf_putc(b, '"');
}

void json_cstr(Buf *b, const char *s) {
    buf_putc(b, '"');
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') buf_putc(b, '\\');
        if ((unsigned char)*s < 0x20) {
            buf_puts(b, *s == '\n' ? "\\n" : " ");
            continue;
        }
        buf_putc(b, *s);
    }
    buf_putc(b, '"');
}

void dump_tokens_json(VM *vm, const char *src, size_t n, Buf *out) {
    Lexer lx;
    memset(&lx, 0, sizeof lx);
    lx.vm = vm;
    lx.src = src;
    lx.n = n;
    int ok = lex_all(&lx);
    static const char *const kinds[] = {"eof", "number", "string", "name", "punct", "template", "template", "template"};
    buf_puts(out, "{\"tokens\":[");
    for (int i = 0; i < lx.ntoks; i++) {
        Token *t = &lx.toks[i];
        if (t->kind == TK_EOF) break;
        if (i) buf_putc(out, ',');
        const char *kind = kinds[t->kind];
        if (t->kind == TK_IDENT && is_reserved(t->str)) kind = "keyword";
        buf_printf(out, "{\"k\":\"%s\",\"s\":%d,\"e\":%d,\"l\":%d,\"nl\":%d}", kind, t->start, t->end, t->line, t->nl);
    }
    buf_puts(out, "],\"error\":");
    if (ok) buf_puts(out, "null");
    else json_cstr(out, lx.err);
    buf_putc(out, '}');
    free(lx.toks);
}

static const char *const node_names[] = {
    "Program", "VariableDeclaration", "Declarator", "FunctionDeclaration", "ClassDeclaration", "Return", "If", "For",
    "ForIn", "ForOf", "While", "DoWhile", "Break", "Continue", "Throw", "Try", "Switch", "Case", "Block",
    "ExpressionStatement", "Empty", "Labeled", "Number", "String", "Template", "Identifier", "This", "SuperMember",
    "SuperCall", "Array", "Object", "Property", "Function", "Class", "Unary", "Update", "Binary", "Logical",
    "Assign", "Conditional", "Call", "New", "Member", "Index", "Sequence", "Spread", "Yield", "Await", "OptionalChain",
    "Hole", "Boolean", "Null", "Undefined", "ArrayPattern", "ObjectPattern", "AssignmentPattern", "Rest", "NewTarget"};

static void ast_node(Buf *b, Node *n, int depth);

static void ast_list(Buf *b, NodeList *l, int depth) {
    buf_putc(b, '[');
    for (int i = 0; i < l->n; i++) {
        if (i) buf_putc(b, ',');
        ast_node(b, l->v[i], depth);
    }
    buf_putc(b, ']');
}

static void ast_node(Buf *b, Node *n, int depth) {
    if (!n || depth > 60) {
        buf_puts(b, "null");
        return;
    }
    buf_printf(b, "{\"t\":\"%s\",\"line\":%d", node_names[n->k], n->line);
    if (n->k == N_BINARY || n->k == N_LOGICAL || n->k == N_ASSIGN || n->k == N_UPDATE || n->k == N_UNARY) {
        const char *op = n->op < P__COUNT ? punct_text[n->op] : n->op == 100 ? "typeof" : n->op == 101 ? "void" : n->op == 102 ? "delete" : n->op == 200 ? "instanceof" : "in";
        buf_puts(b, ",\"op\":");
        json_cstr(b, op);
    }
    if (n->k == N_NUM) {
        char tmp[64];
        num_format(n->num, tmp);
        buf_printf(b, ",\"value\":\"%s\"", tmp);
    }
    if (v_isstr(n->str)) {
        buf_puts(b, ",\"name\":");
        json_str(b, v_str(n->str));
    }
    if (n->k == N_VAR) buf_printf(b, ",\"kind\":\"%s\"", n->kind == VK_VAR ? "var" : n->kind == VK_LET ? "let" : "const");
    if (n->fn) {
        FuncInfo *fi = n->fn;
        if (v_isstr(fi->name)) {
            buf_puts(b, ",\"fname\":");
            json_str(b, v_str(fi->name));
        }
        buf_puts(b, ",\"params\":");
        ast_list(b, &fi->params, depth + 1);
        buf_puts(b, ",\"body\":");
        if (fi->expr_body) ast_node(b, fi->expr_body, depth + 1);
        else ast_list(b, &fi->body, depth + 1);
    }
    Node *kids[4] = {n->a, n->b, n->c, n->d};
    int nk = 0;
    for (int i = 0; i < 4; i++)
        if (kids[i]) nk++;
    if (nk) {
        buf_puts(b, ",\"kids\":[");
        int first = 1;
        for (int i = 0; i < 4; i++)
            if (kids[i]) {
                if (!first) buf_putc(b, ',');
                first = 0;
                ast_node(b, kids[i], depth + 1);
            }
        buf_putc(b, ']');
    }
    if (n->list.n) {
        buf_puts(b, ",\"list\":");
        ast_list(b, &n->list, depth + 1);
    }
    buf_putc(b, '}');
}

int dump_ast_json(VM *vm, const char *src, size_t n, Buf *out) {
    Lexer lx;
    memset(&lx, 0, sizeof lx);
    lx.vm = vm;
    lx.src = src;
    lx.n = n;
    int ok = 0;
    if (!lex_all(&lx)) {
        buf_puts(out, "{\"ast\":null,\"error\":");
        json_cstr(out, lx.err);
        buf_putc(out, '}');
    } else {
        Parser p;
        memset(&p, 0, sizeof p);
        p.vm = vm;
        p.lx = &lx;
        p.t = lx.toks;
        g_no_in = 0;
        Node *prog = parse_program(&p);
        if (prog) {
            buf_puts(out, "{\"ast\":{\"t\":\"Program\",\"line\":1,\"body\":");
            ast_list(out, &prog->fn->body, 0);
            buf_puts(out, "},\"error\":null}");
            ok = 1;
        } else {
            buf_puts(out, "{\"ast\":null,\"error\":");
            json_cstr(out, p.err);
            buf_putc(out, '}');
        }
        arena_free(p.arena);
    }
    free(lx.toks);
    return ok;
}

/* ---- execution trace: one JSON object per executed instruction */
static void short_value(VM *vm, Buf *b, Value v) {
    Buf t = {0};
    if (v == V_HOLE) buf_puts(&t, "<empty>");
    else if (v_isptr(v) && ((GC *)v_ptr(v))->type == T_CELL) buf_puts(&t, "<cell>");
    else if (v_isptr(v) && ((GC *)v_ptr(v))->type == T_PROTO) buf_puts(&t, "<code>");
    else inspect(vm, &t, v, 4, 0);
    for (size_t i = 0; i < t.n; i++)
        if (t.p[i] == '\n') t.p[i] = ' ';
    if (t.n > 48) {
        t.n = 45;
        buf_puts(&t, "...");
    }
    buf_put(&t, "", 0);
    json_cstr(b, t.p);
    free(t.p);
}

void trace_emit(VM *vm, Frame *f, int pc) {
    if (vm->trace_steps >= vm->trace_limit) return;
    vm->trace_steps++;
    Buf b = {0};
    Proto *p = f->p;
    int pi = 0;
    for (int i = 0; i < vm->nprotos_all; i++)
        if (vm->all_protos[i] == p) pi = i;
    buf_printf(&b, "{\"fn\":%d,\"pc\":%d,\"line\":%d,\"depth\":%d,\"shapes\":%u,\"regs\":[", pi, pc, p->lines[pc], vm->depth,
               g_shape_count);
    int vm_trace = vm->trace;
    vm->trace = 0;
    int nr = p->nregs < 24 ? p->nregs : 24;
    for (int i = 0; i < nr; i++) {
        if (i) buf_putc(&b, ',');
        short_value(vm, &b, f->r[i]);
    }
    buf_puts(&b, "]}\n");
    vm->trace = vm_trace;
    if (vm->tlen + b.n + 1 > vm->tcap) {
        vm->tcap = (vm->tlen + b.n + 1) * 2;
        vm->tbuf = (char *)realloc(vm->tbuf, vm->tcap);
    }
    memcpy(vm->tbuf + vm->tlen, b.p, b.n);
    vm->tlen += b.n;
    vm->tbuf[vm->tlen] = 0;
    free(b.p);
}

void trace_shapes(VM *vm, Buf *b) {
    (void)vm;
    buf_puts(b, "[");
    int first = 1;
    for (Shape *s = g_all_shapes; s; s = s->next_all) {
        if (!s->parent || s->id <= g_shape_baseline) continue; /* roots and built-in shapes are left out */
        if (!first) buf_putc(b, ',');
        first = 0;
        buf_printf(b, "{\"id\":%u,\"parent\":%u,\"count\":%u,\"key\":", s->id, s->parent->id, s->count);
        if (v_isstr(s->key)) json_str(b, v_str(s->key));
        else buf_puts(b, "\"[symbol]\"");
        buf_putc(b, '}');
    }
    buf_puts(b, "]");
}
