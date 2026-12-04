/* console.log formatting, following Node's util.inspect defaults (depth 2,
   breakLength 80, compact 3, array grouping) closely enough that ordinary
   values print identically. Errors print without a stack trace. */
#include "ms.h"

Value symbol_descriptive(VM *vm, Value s);

typedef struct SL {
    char **v;
    int n, cap;
} SL;
static void sl_push(SL *l, char *s) {
    if (l->n == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 8;
        l->v = (char **)realloc(l->v, sizeof(char *) * (size_t)l->cap);
    }
    l->v[l->n++] = s;
}
static void sl_free(SL *l) {
    for (int i = 0; i < l->n; i++) free(l->v[i]);
    free(l->v);
}

typedef struct Ctx {
    VM *vm;
    int indent, current_depth, circular, maxdepth;
    Value seen[128];
    int nseen;
} Ctx;

static char *dupb(Buf *b) {
    if (!b->p) buf_put(b, "", 0);
    return b->p;
}
static char *dups(const char *s) {
    Buf b = {0};
    buf_puts(&b, s);
    return dupb(&b);
}
static int vis_len(const char *s) {
    int n = 0;
    for (; *s; s++)
        if (((unsigned char)*s & 0xC0) != 0x80) n++;
    return n;
}

static void str_escape(Buf *b, Str *s) {
    int has_s = 0, has_d = 0, has_b = 0;
    for (uint32_t i = 0; i < s->len; i++) {
        has_s |= s->c[i] == '\'';
        has_d |= s->c[i] == '"';
        has_b |= s->c[i] == '`';
    }
    char q = '\'';
    if (has_s) {
        if (!has_d) q = '"';
        else if (!has_b) q = '`';
    }
    buf_putc(b, q);
    for (uint32_t i = 0; i < s->len; i++) {
        uint16_t c = s->c[i];
        if (c == (uint16_t)q || c == '\\') {
            buf_putc(b, '\\');
            buf_putc(b, (char)c);
        } else if (c == '\n') buf_puts(b, "\\n");
        else if (c == '\t') buf_puts(b, "\\t");
        else if (c == '\r') buf_puts(b, "\\r");
        else if (c == '\b') buf_puts(b, "\\b");
        else if (c == '\f') buf_puts(b, "\\f");
        else if (c == '\v') buf_puts(b, "\\v");
        else if (c < 0x20 || (c >= 0x7F && c <= 0x9F)) {
            const char *hx = "0123456789ABCDEF";
            buf_puts(b, "\\x");
            buf_putc(b, hx[c >> 4]);
            buf_putc(b, hx[c & 15]);
        } else if (c >= 0xD800 && c <= 0xDFFF &&
                   !(c <= 0xDBFF && i + 1 < s->len && s->c[i + 1] >= 0xDC00 && s->c[i + 1] <= 0xDFFF)) {
            const char *hx = "0123456789abcdef"; /* a lone surrogate, as util.inspect writes it */
            buf_puts(b, "\\u");
            for (int sh = 12; sh >= 0; sh -= 4) buf_putc(b, hx[(c >> sh) & 15]);
        } else {
            uint16_t u[2] = {c, 0};
            uint32_t n = 1;
            if (c >= 0xD800 && c <= 0xDBFF && i + 1 < s->len) {
                u[1] = s->c[++i];
                n = 2;
            }
            Str *t = (Str *)malloc(sizeof(Str) + 4);
            memset(t, 0, sizeof(Str));
            t->len = n;
            t->c[0] = u[0];
            t->c[1] = u[1];
            buf_put_str(b, t);
            free(t);
        }
    }
    buf_putc(b, q);
}

static int is_ident_key(Str *s) {
    if (!s->len) return 0;
    for (uint32_t i = 0; i < s->len; i++) {
        uint16_t c = s->c[i];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$' || (i && c >= '0' && c <= '9');
        if (!ok) return 0;
    }
    return 1;
}

static char *fmt(Ctx *c, Value v, int recurse, int top);

static void fmt_key(Ctx *c, Buf *b, Value k) {
    if (v_issym(k)) {
        Value d = symbol_descriptive(c->vm, k);
        buf_putc(b, '[');
        buf_put_str(b, v_str(d));
        buf_putc(b, ']');
    } else if (is_ident_key(v_str(k))) buf_put_str(b, v_str(k));
    else str_escape(b, v_str(k));
}

static Value own_str(VM *vm, Obj *o, Value key) {
    Value v;
    int at;
    if (obj_get_own(vm, o, key, &v, &at) && !(at & A_ACC)) return v;
    return V_UNDEF;
}

static char *ctor_name(Ctx *c, Obj *o) {
    for (Obj *p = o->proto; p; p = p->proto) {
        Value ctor = own_str(c->vm, p, A.constructor);
        if (is_callable(ctor)) {
            Value n = fn_name(c->vm, v_obj(ctor));
            if (v_isstr(n) && v_str(n)->len) return str_to_utf8(v_str(n), NULL);
        }
    }
    return NULL;
}

static void fmt_prop(Ctx *c, SL *out, Obj *o, Value k, int recurse) {
    Value v;
    int at;
    if (!obj_get_own(c->vm, o, k, &v, &at)) return;
    Buf b = {0};
    fmt_key(c, &b, k);
    buf_puts(&b, ": ");
    if (at & A_ACC) {
        ObjArray *pr = (ObjArray *)v_obj(v);
        buf_puts(&b, pr->el[0] != V_UNDEF ? (pr->el[1] != V_UNDEF ? "[Getter/Setter]" : "[Getter]") : "[Setter]");
    } else {
        c->indent += 2;
        char *s = fmt(c, v, recurse, 0);
        c->indent -= 2;
        buf_puts(&b, s);
        free(s);
    }
    sl_push(out, dupb(&b));
}

static void group_array(Ctx *c, SL *out, ObjArray *arr) {
    int total = 0, maxlen = 0, n = out->n, outlen = n;
    if (arr && arr->len > 100) outlen--;
    int *len = (int *)malloc(sizeof(int) * (size_t)(n ? n : 1));
    for (int i = 0; i < outlen; i++) {
        len[i] = vis_len(out->v[i]);
        total += len[i] + 2;
        if (len[i] > maxlen) maxlen = len[i];
    }
    int actual = maxlen + 2;
    if (actual * 3 + c->indent < 80 && ((double)total / actual > 5 || maxlen <= 6)) {
        double avg_bias = ms_sqrt(actual - (double)total / n);
        double biased = actual - 3 - avg_bias;
        if (biased < 1) biased = 1;
        double cols_d = ms_sqrt(2.5 * biased * outlen) / biased;
        int cols = (int)ms_floor(cols_d + 0.5);
        int lim = (80 - c->indent) / actual;
        if (lim < cols) cols = lim;
        if (cols > 12) cols = 12; /* compact (3) * 4, below Node's cap of 15 */
        if (cols > 1) {
            int *maxline = (int *)calloc((size_t)cols, sizeof(int));
            for (int i = 0; i < cols; i++) {
                int ll = 0;
                for (int j = i; j < n; j += cols)
                    if (j < outlen && len[j] > ll) ll = len[j];
                maxline[i] = ll + 2;
            }
            int pad_start = 1;
            if (arr)
                for (uint32_t i = 0; i < arr->len && i < (uint32_t)outlen; i++)
                    if (!v_isnum(arr->el[i])) pad_start = 0;
            SL tmp = {0};
            for (int i = 0; i < outlen; i += cols) {
                int max = i + cols < outlen ? i + cols : outlen;
                Buf b = {0};
                int j = i;
                for (; j < max - 1; j++) {
                    int padn = maxline[j - i] - len[j] - 2;
                    if (pad_start)
                        for (int k = 0; k < padn; k++) buf_putc(&b, ' ');
                    buf_puts(&b, out->v[j]);
                    buf_puts(&b, ", ");
                    if (!pad_start)
                        for (int k = 0; k < padn; k++) buf_putc(&b, ' ');
                }
                if (pad_start) {
                    int padn = maxline[j - i] - 2 - len[j];
                    for (int k = 0; k < padn; k++) buf_putc(&b, ' ');
                }
                buf_puts(&b, out->v[j]);
                sl_push(&tmp, dupb(&b));
            }
            if (outlen < n) sl_push(&tmp, dups(out->v[outlen]));
            sl_free(out);
            *out = tmp;
            free(maxline);
        }
    }
    free(len);
}

static char *reduce(Ctx *c, SL *out, const char *base, const char *open, const char *close, int recurse, int is_array, ObjArray *arr) {
    int entries = out->n;
    if (is_array && entries > 6) group_array(c, out, arr);
    Buf b = {0};
    if (c->current_depth - recurse < 3 && entries == out->n) {
        int start = out->n + c->indent + (int)strlen(open) + vis_len(base) + 10;
        int total = out->n + start, ok = total + out->n <= 80;
        for (int i = 0; i < out->n && ok; i++) {
            total += vis_len(out->v[i]);
            if (total > 80) ok = 0;
        }
        if (ok && strchr(base, '\n')) ok = 0;
        for (int i = 0; i < out->n && ok; i++)
            if (strchr(out->v[i], '\n')) ok = 0;
        if (ok) {
            if (*base) {
                buf_puts(&b, base);
                buf_putc(&b, ' ');
            }
            buf_puts(&b, open);
            buf_putc(&b, ' ');
            for (int i = 0; i < out->n; i++) {
                if (i) buf_puts(&b, ", ");
                buf_puts(&b, out->v[i]);
            }
            buf_putc(&b, ' ');
            buf_puts(&b, close);
            return dupb(&b);
        }
    }
    if (*base) {
        buf_puts(&b, base);
        buf_putc(&b, ' ');
    }
    buf_puts(&b, open);
    for (int i = 0; i < out->n; i++) {
        buf_putc(&b, '\n');
        for (int k = 0; k < c->indent + 2; k++) buf_putc(&b, ' ');
        buf_puts(&b, out->v[i]);
        if (i + 1 < out->n) buf_putc(&b, ',');
    }
    buf_putc(&b, '\n');
    for (int k = 0; k < c->indent; k++) buf_putc(&b, ' ');
    buf_puts(&b, close);
    return dupb(&b);
}

static char *fmt_fn_base(Ctx *c, Obj *o) {
    Buf b = {0};
    Value n = fn_name(c->vm, o);
    char *nm = v_isstr(n) && v_str(n)->len ? str_to_utf8(v_str(n), NULL) : NULL;
    int fl = o->h.cls == OC_FUNC ? ((ObjFunc *)o)->fp->flags : 0;
    if (fl & PF_CLASS) {
        buf_printf(&b, "[class %s", nm ? nm : "(anonymous)");
        if (o->proto && o->proto != c->vm->function_proto && is_callable(v_mkptr(o->proto))) {
            Value pn = fn_name(c->vm, o->proto);
            char *p = str_to_utf8(v_str(pn), NULL);
            buf_printf(&b, " extends %s", p);
            free(p);
        }
        buf_putc(&b, ']');
    } else {
        const char *kind = (fl & PF_ASYNC) ? "AsyncFunction" : (fl & PF_GEN) ? "GeneratorFunction" : "Function";
        if (nm) buf_printf(&b, "[%s: %s]", kind, nm);
        else buf_printf(&b, "[%s (anonymous)]", kind);
    }
    free(nm);
    return dupb(&b);
}

static char *fmt_obj(Ctx *c, Value v, int recurse) {
    VM *vm = c->vm;
    Obj *o = v_obj(v);
    int cls = o->h.cls;
    for (int i = 0; i < c->nseen; i++)
        if (c->seen[i] == v) {
            if (i == 0) c->circular = 1;
            return dups("[Circular *1]");
        }
    char *cname = ctor_name(c, o);
    if (recurse > c->maxdepth) {
        Buf b = {0};
        if (cls == OC_ARRAY) buf_puts(&b, "[Array]");
        else if (is_callable(v)) {
            free(cname);
            return fmt_fn_base(c, o);
        } else buf_printf(&b, "[%s]", cname ? cname : "Object");
        free(cname);
        return dupb(&b);
    }
    if (c->nseen == 128) {
        free(cname);
        return dups("[Object]");
    }
    c->seen[c->nseen++] = v;
    c->current_depth = recurse;
    SL out = {0};
    Buf base = {0};
    buf_put(&base, "", 0);
    const char *open = "{", *close = "}";
    int is_array = 0;
    Value keys = obj_own_keys(vm, o, 1, 1);
    vm_root(vm, &keys, 1);
    ObjArray *ka = (ObjArray *)v_obj(keys);
    uint32_t skip_index = 0;
    char bracebuf[64];
    if (cls == OC_ARRAY) {
        is_array = 1;
        open = "[";
        close = "]";
        ObjArray *a = (ObjArray *)o;
        uint32_t shown = 0, i = 0;
        while (i < a->len && shown < 100) {
            if (a->el[i] == V_HOLE) {
                uint32_t j = i;
                while (j < a->len && a->el[j] == V_HOLE) j++;
                Buf b = {0};
                buf_printf(&b, "<%u empty item%s>", j - i, j - i > 1 ? "s" : "");
                sl_push(&out, dupb(&b));
                i = j;
            } else {
                c->indent += 2;
                sl_push(&out, fmt(c, a->el[i], recurse + 1, 0));
                c->indent -= 2;
                i++;
            }
            shown++;
        }
        if (i < a->len) {
            Buf b = {0};
            buf_printf(&b, "... %u more item%s", a->len - i, a->len - i > 1 ? "s" : "");
            sl_push(&out, dupb(&b));
        }
        skip_index = 1;
        if (cname && strcmp(cname, "Array")) {
            ms_snprintf(bracebuf, sizeof bracebuf, "%s(%u) [", cname, a->len);
            open = bracebuf;
        }
    } else if (cls == OC_MAP || cls == OC_SET) {
        ObjMap *m = (ObjMap *)o;
        ms_snprintf(bracebuf, sizeof bracebuf, "%s(%u) {", cls == OC_MAP ? "Map" : "Set", m->live);
        open = bracebuf;
        for (uint32_t i = 0; i < m->n; i++) {
            if (!m->e[i].live) continue;
            c->indent += 2;
            char *k = fmt(c, m->e[i].k, recurse + 1, 0);
            if (cls == OC_MAP) {
                char *val = fmt(c, m->e[i].v, recurse + 1, 0);
                Buf b = {0};
                buf_printf(&b, "%s => %s", k, val);
                free(k);
                free(val);
                k = dupb(&b);
            }
            c->indent -= 2;
            sl_push(&out, k);
        }
    } else if (is_callable(v)) {
        char *fb = fmt_fn_base(c, o);
        buf_puts(&base, fb);
        free(fb);
        if (!ka->len) {
            vm_unroot(vm, 1);
            c->nseen--;
            free(cname);
            return dupb(&base);
        }
    } else if (cls == OC_ERROR) {
        Value s = vm_invoke(vm, v, A.toString, NULL, 0);
        if (s == V_EXC) {
            vm->exc = V_UNDEF;
            buf_puts(&base, "Error");
        } else buf_put_str(&base, v_str(s));
        if (!ka->len) {
            vm_unroot(vm, 1);
            c->nseen--;
            free(cname);
            return dupb(&base);
        }
    } else if (cls == OC_PRIM) {
        Value p = ((ObjPrim *)o)->prim;
        const char *t = v_isnum(p) ? "Number" : v_isstr(p) ? "String" : v_issym(p) ? "Symbol" : "Boolean";
        char *ps = fmt(c, p, recurse + 1, 0);
        buf_printf(&base, "[%s: %s]", t, ps);
        free(ps);
        if (v_isstr(p)) skip_index = 1;
        int extra = 0;
        for (uint32_t i = 0; i < ka->len; i++) {
            uint32_t ix;
            if (!(skip_index && v_isstr(ka->el[i]) && str_is_index(v_str(ka->el[i]), &ix))) extra++;
        }
        if (!extra) {
            vm_unroot(vm, 1);
            c->nseen--;
            free(cname);
            return dupb(&base);
        }
    } else if (cls == OC_PROMISE) {
        ObjPromise *p = (ObjPromise *)o;
        buf_puts(&base, "Promise");
        if (p->state == PR_PENDING) sl_push(&out, dups("<pending>"));
        else {
            c->indent += 2;
            char *r = fmt(c, p->result, recurse + 1, 0);
            c->indent -= 2;
            if (p->state == PR_REJECTED) {
                Buf b = {0};
                buf_printf(&b, "<rejected> %s", r);
                free(r);
                r = dupb(&b);
            }
            sl_push(&out, r);
        }
    } else if (cls == OC_GEN || cls == OC_ITER) {
        Value tag = prop_get(vm, v, vm->sym_to_string_tag);
        char *t = v_isstr(tag) ? str_to_utf8(v_str(tag), NULL) : NULL;
        buf_printf(&base, "Object [%s]", t ? t : "Generator");
        free(t);
    } else if (!o->proto) {
        buf_puts(&base, "[Object: null prototype]");
    } else if (cname && strcmp(cname, "Object")) {
        buf_puts(&base, cname);
    } else {
        Value tag = prop_get(vm, v, vm->sym_to_string_tag);
        if (v_isstr(tag)) {
            char *t = str_to_utf8(v_str(tag), NULL);
            buf_printf(&base, "Object [%s]", t);
            free(t);
        }
    }
    for (uint32_t i = 0; i < ka->len; i++) {
        uint32_t ix;
        Value k = ka->el[i];
        if (skip_index && v_isstr(k) && str_is_index(v_str(k), &ix)) continue;
        fmt_prop(c, &out, o, k, recurse + 1);
    }
    vm_unroot(vm, 1);
    c->nseen--;
    char *res;
    if (!out.n) {
        Buf b = {0};
        if (base.n) {
            buf_puts(&b, base.p);
            buf_putc(&b, ' ');
        }
        if (open == bracebuf) {
            buf_puts(&b, bracebuf);
            buf_puts(&b, close);
        } else {
            buf_puts(&b, open);
            buf_puts(&b, close);
        }
        res = dupb(&b);
    } else res = reduce(c, &out, base.p, open, close, recurse, is_array, cls == OC_ARRAY ? (ObjArray *)o : NULL);
    free(base.p);
    sl_free(&out);
    free(cname);
    return res;
}

static char *fmt(Ctx *c, Value v, int recurse, int top) {
    Buf b = {0};
    if (v_isstr(v)) {
        if (top) buf_put_str(&b, v_str(v));
        else str_escape(&b, v_str(v));
    } else if (v_isnum(v)) {
        double d = v_num(v);
        if (d == 0 && 1 / d < 0) buf_puts(&b, "-0");
        else {
            char tmp[64];
            num_format(d, tmp);
            buf_puts(&b, tmp);
        }
    } else if (v == V_UNDEF) buf_puts(&b, "undefined");
    else if (v == V_NULL) buf_puts(&b, "null");
    else if (v == V_TRUE) buf_puts(&b, "true");
    else if (v == V_FALSE) buf_puts(&b, "false");
    else if (v == V_HOLE) buf_puts(&b, "<hole>");
    else if (v_issym(v)) buf_put_str(&b, v_str(symbol_descriptive(c->vm, v)));
    else if (v_isobj(v)) return fmt_obj(c, v, recurse);
    else buf_puts(&b, "<internal>");
    return dupb(&b);
}

void inspect(VM *vm, Buf *b, Value v, int depth, int top) {
    if (top && v_isstr(v)) { /* written as is: the formatter's C strings would stop at a NUL */
        buf_put_str(b, v_str(v));
        return;
    }
    inspect_depth(vm, b, v, depth, 2);
}

/* util.inspect with a nesting limit (console.log uses 2, its %s uses 0). */
void inspect_depth(VM *vm, Buf *b, Value v, int indent, int maxdepth) {
    Ctx c;
    memset(&c, 0, sizeof c);
    c.vm = vm;
    c.indent = indent;
    c.maxdepth = maxdepth;
    Value saved = vm->exc;
    char *s = fmt(&c, v, 0, 0);
    vm->exc = saved;
    if (c.circular) buf_puts(b, "<ref *1> ");
    buf_puts(b, s);
    free(s);
}

void print_uncaught(VM *vm, Value exc) {
    Buf b = {0};
    if (v_iscls(exc, OC_ERROR)) {
        Value s = vm_invoke(vm, exc, A.toString, NULL, 0);
        if (s != V_EXC && v_isstr(s)) buf_put_str(&b, v_str(s));
        else buf_puts(&b, "Error");
    } else inspect(vm, &b, exc, 0, 0);
    buf_putc(&b, '\n');
    ms_write(2, b.p, b.n);
    free(b.p);
}
