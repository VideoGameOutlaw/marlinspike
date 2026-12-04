/* Command-line driver: run a file, evaluate a string, or start a REPL. */
#include "ms.h"
#include <stdio.h>
#include <time.h>

static char *read_file(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    size_t cap = 65536, len = 0;
    char *buf = (char *)malloc(cap);
    size_t r;
    while ((r = fread(buf + len, 1, cap - len, f)) > 0) {
        len += r;
        if (len == cap) {
            cap *= 2;
            buf = (char *)realloc(buf, cap);
        }
    }
    fclose(f);
    *n = len;
    return buf;
}

static void usage(void) {
    fputs("usage: marlinspike [options] run FILE.js\n"
          "       marlinspike [options] FILE.js\n"
          "       marlinspike [options] -e CODE\n"
          "       marlinspike [options] repl       (also: no arguments)\n"
          "options:\n"
          "  --dump-bytecode   print the compiled bytecode before running\n"
          "  --ic-stats        print inline cache hit rates to stderr after running\n"
          "  --gc-stress       collect garbage at every safepoint after an allocation\n"
          "  --no-ic           disable inline caches (for comparison)\n"
          "  --tokens FILE     print the token list as JSON\n"
          "  --ast FILE        print the syntax tree as JSON\n",
          stderr);
}

static int balanced(const char *s) {
    int depth = 0;
    char q = 0;
    for (; *s; s++) {
        if (q) {
            if (*s == '\\' && s[1]) s++;
            else if (*s == q) q = 0;
            continue;
        }
        if (*s == '"' || *s == '\'' || *s == '`') q = *s;
        else if (*s == '{' || *s == '(' || *s == '[') depth++;
        else if (*s == '}' || *s == ')' || *s == ']') depth--;
    }
    return depth <= 0 && !q;
}

static int repl(VM *vm) {
    char line[4096];
    Buf code = {0};
    fputs("Marlinspike REPL. Ctrl-D to exit.\n", stdout);
    for (;;) {
        fputs(code.n ? "... " : "> ", stdout);
        fflush(stdout);
        if (!fgets(line, sizeof line, stdin)) break;
        buf_puts(&code, line);
        if (!balanced(code.p)) continue;
        Buf res = {0};
        if (vm_run_source(vm, code.p, code.n, 1, &res) == 0 && res.n) {
            buf_putc(&res, '\n');
            fwrite(res.p, 1, res.n, stdout);
        }
        free(res.p);
        code.n = 0;
        code.p[0] = 0;
    }
    free(code.p);
    fputc('\n', stdout);
    return 0;
}

int main(int argc, char **argv) {
    int dump = 0, ics = 0, stress = 0, noic = 0, mode = 0, view = 0; /* mode: 0 run, 1 eval, 2 repl, 3 tokens, 4 ast */
    const char *target = NULL;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--dump-bytecode")) dump = 1;
        else if (!strcmp(a, "--ic-stats")) ics = 1;
        else if (!strcmp(a, "--gc-stress")) stress = 1;
        else if (!strcmp(a, "--no-ic")) noic = 1;
        else if (!strcmp(a, "--tokens") || !strcmp(a, "--ast")) view = a[2] == 't' ? 3 : 4;
        else if (!strcmp(a, "-e") && i + 1 < argc) {
            mode = 1;
            target = argv[++i];
        } else if (!strcmp(a, "repl")) mode = 2;
        else if (!strcmp(a, "run")) continue;
        else if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
            usage();
            return 0;
        } else if (a[0] == '-' && a[1]) {
            usage();
            return 2;
        } else target = a;
    }
    if (!target && mode != 2) mode = 2;
    VM *vm = vm_new();
    vm->dump_bytecode = dump;
    vm->gc_stress = stress;
    vm->ic_enabled = !noic;
    int status = 0;
    if (mode == 2) status = repl(vm);
    else {
        size_t n;
        char *src;
        if (mode == 1) {
            n = strlen(target);
            src = (char *)malloc(n + 1);
            memcpy(src, target, n + 1);
        } else {
            src = read_file(target, &n);
            if (!src) {
                fprintf(stderr, "marlinspike: cannot read %s\n", target);
                vm_free(vm);
                return 2;
            }
        }
        if (view) {
            Buf b = {0};
            if (view == 3) dump_tokens_json(vm, src, n, &b);
            else dump_ast_json(vm, src, n, &b);
            buf_putc(&b, '\n');
            fwrite(b.p, 1, b.n, stdout);
            free(b.p);
        } else status = vm_run_source(vm, src, n, 0, NULL);
        free(src);
    }
    if (ics) {
        Buf b = {0};
        ic_report(vm, &b);
        fwrite(b.p, 1, b.n, stderr);
        free(b.p);
    }
    fflush(stdout);
    vm_free(vm);
    return status;
}
