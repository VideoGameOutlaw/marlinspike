/* Entry points for the browser page when built for wasm32. The page writes
   source text into a buffer from ms_buffer, calls ms_exec, and reads back a
   NUL-terminated JSON string. Output written by the program arrives through
   the imported host_write function. */
#include "ms.h"

#if defined(__wasm__)

__attribute__((import_module("env"), import_name("host_write"))) void host_write(int fd, const char *s, int n);
__attribute__((import_module("env"), import_name("host_now"))) double host_now(void);

void ms_write(int fd, const char *s, size_t n) { host_write(fd, s, (int)n); }
double ms_now(void) { return host_now(); }

static char *inbuf;
static Buf result;

__attribute__((export_name("ms_buffer"))) char *ms_buffer(int n) {
    free(inbuf);
    inbuf = (char *)malloc((size_t)n + 1);
    return inbuf;
}

static void protos_json(VM *vm, Buf *b) {
    buf_puts(b, "[");
    for (int i = 0; i < vm->nprotos_all; i++) {
        Proto *p = vm->all_protos[i];
        if (i) buf_putc(b, ',');
        char *nm = str_to_utf8(v_str(p->name), NULL);
        buf_puts(b, "{\"name\":");
        json_cstr(b, nm[0] ? nm : (i == vm->nprotos_all - 1 ? "<script>" : "<anonymous>"));
        free(nm);
        buf_printf(b, ",\"regs\":%d,\"params\":%d,\"thisReg\":%d,\"code\":[", p->nregs, p->nparams, p->this_reg);
        for (int pc = 0; pc < p->ncode;) {
            Buf t = {0};
            int next = disasm_instr(vm, p, pc, &t);
            if (pc) buf_putc(b, ',');
            buf_printf(b, "[%d,%d,", pc, p->lines[pc]);
            json_cstr(b, t.p);
            buf_putc(b, ']');
            free(t.p);
            pc = next;
        }
        buf_puts(b, "]}");
    }
    buf_puts(b, "]");
}

/* mode 0: tokens, 1: syntax tree, 2: compile + run with a trace. */
__attribute__((export_name("ms_exec"))) const char *ms_exec(int mode, int n, int trace_limit) {
    free(result.p);
    result.p = NULL;
    result.n = result.cap = 0;
    VM *vm = vm_new();
    if (mode == 0) dump_tokens_json(vm, inbuf, (size_t)n, &result);
    else if (mode == 1) dump_ast_json(vm, inbuf, (size_t)n, &result);
    else {
        vm->trace = 1;
        vm->trace_limit = trace_limit;
        int status = vm_run_source(vm, inbuf, (size_t)n, 0, NULL);
        buf_printf(&result, "{\"status\":%d,\"steps\":%ld,\"protos\":", status, vm->trace_steps);
        protos_json(vm, &result);
        buf_puts(&result, ",\"shapes\":");
        trace_shapes(vm, &result);
        buf_printf(&result, ",\"shapeBase\":%u,\"ic\":", g_shape_baseline);
        Buf ic = {0};
        ic_report(vm, &ic);
        buf_put(&ic, "", 0);
        json_cstr(&result, ic.p);
        free(ic.p);
        buf_puts(&result, ",\"trace\":[");
        if (vm->tbuf) {
            /* trace lines are JSON objects separated by newlines */
            for (size_t i = 0; i < vm->tlen; i++) {
                char c = vm->tbuf[i];
                if (c == '\n') {
                    if (i + 1 < vm->tlen) buf_putc(&result, ',');
                } else buf_putc(&result, c);
            }
        }
        buf_puts(&result, "]}");
    }
    vm_free(vm);
    buf_put(&result, "", 0);
    return result.p;
}

#else
typedef int ms_wasm_api_unused;
#endif
