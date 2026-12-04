/* JSON.parse (with a reviver) and JSON.stringify (with a replacer function
   or property list, and an indent). */
#include "ms.h"

typedef struct JP {
    VM *vm;
    Str *s;
    uint32_t i;
    int err;
} JP;

static void jws(JP *p) {
    while (p->i < p->s->len) {
        uint16_t c = p->s->c[p->i];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') p->i++;
        else break;
    }
}

static Value jfail(JP *p) {
    if (!p->err) {
        p->err = 1;
        if (p->i >= p->s->len) throw_error(p->vm, E_SYNTAX, "Unexpected end of JSON input");
        else {
            Value ch = v_mkptr(str_new(p->vm, p->s->c + p->i, 1));
            char *c = str_to_utf8(v_str(ch), NULL);
            throw_error(p->vm, E_SYNTAX, "Unexpected token '%s' in JSON at position %u", c, p->i);
            free(c);
        }
    }
    return V_EXC;
}

static Value jstring(JP *p) {
    p->i++;
    uint16_t *b = NULL;
    uint32_t n = 0, cap = 0;
    for (;;) {
        if (p->i >= p->s->len) {
            free(b);
            return jfail(p);
        }
        uint16_t c = p->s->c[p->i++];
        if (c == '"') break;
        if (c < 0x20) {
            p->i--;
            free(b);
            return jfail(p);
        }
        if (c == '\\') {
            if (p->i >= p->s->len) {
                free(b);
                return jfail(p);
            }
            uint16_t e = p->s->c[p->i++];
            switch (e) {
            case '"': c = '"'; break;
            case '\\': c = '\\'; break;
            case '/': c = '/'; break;
            case 'b': c = '\b'; break;
            case 'f': c = '\f'; break;
            case 'n': c = '\n'; break;
            case 'r': c = '\r'; break;
            case 't': c = '\t'; break;
            case 'u': {
                uint32_t v = 0;
                for (int k = 0; k < 4; k++) {
                    if (p->i >= p->s->len) {
                        free(b);
                        return jfail(p);
                    }
                    uint16_t h = p->s->c[p->i];
                    int d = (h >= '0' && h <= '9') ? h - '0' : ((h | 32) >= 'a' && (h | 32) <= 'f') ? (h | 32) - 'a' + 10 : -1;
                    if (d < 0) {
                        free(b);
                        return jfail(p);
                    }
                    v = v * 16 + (uint32_t)d;
                    p->i++;
                }
                c = (uint16_t)v;
                break;
            }
            default:
                p->i--;
                free(b);
                return jfail(p);
            }
        }
        if (n == cap) {
            cap = cap ? cap * 2 : 32;
            b = (uint16_t *)realloc(b, sizeof(uint16_t) * cap);
        }
        b[n++] = c;
    }
    Value r = v_mkptr(str_new(p->vm, b, n));
    free(b);
    return r;
}

static Value jvalue(JP *p, int depth) {
    jws(p);
    if (p->i >= p->s->len || depth > 5000) return jfail(p);
    uint16_t c = p->s->c[p->i];
    if (c == '{') {
        p->i++;
        Obj *o = obj_plain(p->vm);
        jws(p);
        if (p->i < p->s->len && p->s->c[p->i] == '}') {
            p->i++;
            return v_mkptr(o);
        }
        for (;;) {
            jws(p);
            if (p->i >= p->s->len || p->s->c[p->i] != '"') return jfail(p);
            Value k = jstring(p);
            if (k == V_EXC) return V_EXC;
            jws(p);
            if (p->i >= p->s->len || p->s->c[p->i] != ':') return jfail(p);
            p->i++;
            Value v = jvalue(p, depth + 1);
            if (v == V_EXC) return V_EXC;
            obj_define(p->vm, o, atom_intern(p->vm, k), v, A_DEFAULT);
            jws(p);
            if (p->i < p->s->len && p->s->c[p->i] == ',') {
                p->i++;
                continue;
            }
            if (p->i < p->s->len && p->s->c[p->i] == '}') {
                p->i++;
                return v_mkptr(o);
            }
            return jfail(p);
        }
    }
    if (c == '[') {
        p->i++;
        ObjArray *a = arr_new(p->vm, 0);
        jws(p);
        if (p->i < p->s->len && p->s->c[p->i] == ']') {
            p->i++;
            return v_mkptr(a);
        }
        for (;;) {
            Value v = jvalue(p, depth + 1);
            if (v == V_EXC) return V_EXC;
            arr_push(p->vm, a, v);
            jws(p);
            if (p->i < p->s->len && p->s->c[p->i] == ',') {
                p->i++;
                continue;
            }
            if (p->i < p->s->len && p->s->c[p->i] == ']') {
                p->i++;
                return v_mkptr(a);
            }
            return jfail(p);
        }
    }
    if (c == '"') return jstring(p);
    if (c == '-' || (c >= '0' && c <= '9')) {
        char buf[400];
        int n = 0, neg = 0;
        if (c == '-') {
            neg = 1;
            p->i++;
        }
        uint32_t st = p->i;
        if (p->i < p->s->len && p->s->c[p->i] == '0') p->i++;
        else if (p->i < p->s->len && p->s->c[p->i] >= '1' && p->s->c[p->i] <= '9')
            while (p->i < p->s->len && p->s->c[p->i] >= '0' && p->s->c[p->i] <= '9') p->i++;
        else return jfail(p);
        if (p->i < p->s->len && p->s->c[p->i] == '.') {
            p->i++;
            if (p->i >= p->s->len || p->s->c[p->i] < '0' || p->s->c[p->i] > '9') return jfail(p);
            while (p->i < p->s->len && p->s->c[p->i] >= '0' && p->s->c[p->i] <= '9') p->i++;
        }
        if (p->i < p->s->len && (p->s->c[p->i] | 32) == 'e') {
            p->i++;
            if (p->i < p->s->len && (p->s->c[p->i] == '+' || p->s->c[p->i] == '-')) p->i++;
            if (p->i >= p->s->len || p->s->c[p->i] < '0' || p->s->c[p->i] > '9') return jfail(p);
            while (p->i < p->s->len && p->s->c[p->i] >= '0' && p->s->c[p->i] <= '9') p->i++;
        }
        for (uint32_t k = st; k < p->i && n < 399; k++) buf[n++] = (char)p->s->c[k];
        int ok;
        double d = str_to_double(buf, (size_t)n, &ok);
        return v_mknum(neg ? -d : d);
    }
    static const char *const lits[] = {"true", "false", "null"};
    static const Value vals[] = {V_TRUE, V_FALSE, V_NULL};
    for (int k = 0; k < 3; k++) {
        uint32_t l = (uint32_t)strlen(lits[k]);
        if (p->i + l <= p->s->len) {
            uint32_t j = 0;
            while (j < l && p->s->c[p->i + j] == (uint16_t)lits[k][j]) j++;
            if (j == l) {
                p->i += l;
                return vals[k];
            }
        }
    }
    return jfail(p);
}

Value json_parse(VM *vm, Value text) {
    JP p = {vm, v_str(text), 0, 0};
    Value v = jvalue(&p, 0);
    if (v == V_EXC) return V_EXC;
    jws(&p);
    if (p.i != p.s->len) return jfail(&p);
    return v;
}

/* The reviver walk: children first, then reviver.call(holder, key, value). */
static Value revive(VM *vm, Value reviver, Value holder, Value key, int depth) {
    if (depth > 5000) return throw_error(vm, E_RANGE, "Maximum call stack size exceeded");
    Value val = prop_get(vm, holder, key);
    if (val == V_EXC) return V_EXC;
    vm_root(vm, &holder, 1);
    vm_root(vm, &key, 1);
    vm_root(vm, &val, 1);
    if (v_isobj(val) && !is_callable(val)) {
        Value keys = V_UNDEF;
        if (v_iscls(val, OC_ARRAY)) {
            uint32_t len = ((ObjArray *)v_obj(val))->len;
            keys = v_mkptr(arr_new(vm, 0));
            vm_root(vm, &keys, 1);
            for (uint32_t i = 0; i < len; i++) arr_push(vm, (ObjArray *)v_obj(keys), index_key(vm, i));
        } else {
            keys = obj_own_keys(vm, v_obj(val), 1, 0);
            vm_root(vm, &keys, 1);
        }
        for (uint32_t i = 0; i < ((ObjArray *)v_obj(keys))->len; i++) {
            Value k = ((ObjArray *)v_obj(keys))->el[i];
            Value nv = revive(vm, reviver, val, k, depth + 1);
            if (nv == V_UNDEF) obj_delete(vm, v_obj(val), k);
            else if (nv == V_EXC || !prop_set(vm, val, k, nv)) {
                vm_unroot(vm, 4);
                return V_EXC;
            }
        }
        vm_unroot(vm, 1);
    }
    Value a2[2] = {key, val};
    Value r = vm_call(vm, reviver, holder, a2, 2);
    vm_unroot(vm, 3);
    return r;
}

Value json_revive(VM *vm, Value v, Value reviver) {
    vm_root(vm, &v, 1);
    vm_root(vm, &reviver, 1);
    Value root = v_mkptr(obj_plain(vm));
    vm_root(vm, &root, 1);
    obj_define(vm, v_obj(root), A.empty, v, A_DEFAULT);
    Value r = revive(vm, reviver, root, A.empty, 0);
    vm_unroot(vm, 3);
    return r;
}

/* ---- stringify */
typedef struct JS {
    VM *vm;
    Buf out;
    Value stack[256];
    int depth;
    char gap[44]; /* up to ten UTF-16 units as UTF-8 */
    Value replacer;  /* function, or V_UNDEF */
    Value proplist;  /* array of keys from an array replacer, or V_UNDEF */
} JS;

static void quote(Buf *b, Str *s) {
    buf_putc(b, '"');
    for (uint32_t i = 0; i < s->len; i++) {
        uint16_t c = s->c[i];
        switch (c) {
        case '"': buf_puts(b, "\\\""); continue;
        case '\\': buf_puts(b, "\\\\"); continue;
        case '\b': buf_puts(b, "\\b"); continue;
        case '\f': buf_puts(b, "\\f"); continue;
        case '\n': buf_puts(b, "\\n"); continue;
        case '\r': buf_puts(b, "\\r"); continue;
        case '\t': buf_puts(b, "\\t"); continue;
        default: break;
        }
        int lone = 0;
        if (c >= 0xD800 && c <= 0xDBFF) lone = !(i + 1 < s->len && s->c[i + 1] >= 0xDC00 && s->c[i + 1] <= 0xDFFF);
        else if (c >= 0xDC00 && c <= 0xDFFF) lone = !(i > 0 && s->c[i - 1] >= 0xD800 && s->c[i - 1] <= 0xDBFF);
        if (c < 0x20 || lone) {
            buf_puts(b, "\\u");
            const char *hx = "0123456789abcdef";
            for (int k = 3; k >= 0; k--) buf_putc(b, hx[(c >> (k * 4)) & 15]);
            continue;
        }
        /* encode this unit (or surrogate pair) as UTF-8 */
        uint32_t cp = c;
        if (c >= 0xD800 && c <= 0xDBFF) {
            cp = 0x10000 + ((uint32_t)(c - 0xD800) << 10) + (s->c[i + 1] - 0xDC00);
            i++;
        }
        char o[4];
        int n;
        if (cp < 0x80) { o[0] = (char)cp; n = 1; }
        else if (cp < 0x800) { o[0] = (char)(0xC0 | (cp >> 6)); o[1] = (char)(0x80 | (cp & 0x3F)); n = 2; }
        else if (cp < 0x10000) { o[0] = (char)(0xE0 | (cp >> 12)); o[1] = (char)(0x80 | ((cp >> 6) & 0x3F)); o[2] = (char)(0x80 | (cp & 0x3F)); n = 3; }
        else { o[0] = (char)(0xF0 | (cp >> 18)); o[1] = (char)(0x80 | ((cp >> 12) & 0x3F)); o[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); o[3] = (char)(0x80 | (cp & 0x3F)); n = 4; }
        buf_put(b, o, (size_t)n);
    }
    buf_putc(b, '"');
}

static void newline(JS *j) {
    if (!j->gap[0]) return;
    buf_putc(&j->out, '\n');
    for (int i = 0; i < j->depth; i++) buf_puts(&j->out, j->gap);
}

/* Returns 1 written, 0 undefined (skip), -1 exception. */
static int ser(JS *j, Value holder, Value key, Value v) {
    VM *vm = j->vm;
    if (v_isobj(v)) {
        Value tj = prop_get(vm, v, A.toJSON);
        if (tj == V_EXC) return -1;
        if (is_callable(tj)) {
            Value k = key;
            v = vm_call(vm, tj, v, &k, 1);
            if (v == V_EXC) return -1;
        }
    }
    if (j->replacer != V_UNDEF) {
        Value a2[2] = {key, v};
        v = vm_call(vm, j->replacer, holder, a2, 2);
        if (v == V_EXC) return -1;
    }
    if (v_iscls(v, OC_PRIM)) {
        Value pv = ((ObjPrim *)v_obj(v))->prim;
        if (v_isnum(pv)) {
            double d;
            if (!to_number(vm, v, &d)) return -1;
            v = v_mknum(d);
        } else if (v_isstr(pv)) {
            v = to_string(vm, v);
            if (v == V_EXC) return -1;
        } else if (!v_issym(pv)) v = pv;
    }
    if (v == V_NULL) { buf_puts(&j->out, "null"); return 1; }
    if (v == V_TRUE) { buf_puts(&j->out, "true"); return 1; }
    if (v == V_FALSE) { buf_puts(&j->out, "false"); return 1; }
    if (v_isstr(v)) { quote(&j->out, v_str(v)); return 1; }
    if (v_isnum(v)) {
        double d = v_num(v);
        if (d != d || d == 1.0 / 0.0 || d == -1.0 / 0.0) buf_puts(&j->out, "null");
        else {
            char tmp[64];
            num_format(d, tmp);
            buf_puts(&j->out, tmp);
        }
        return 1;
    }
    if (!v_isobj(v) || is_callable(v)) return 0;
    for (int i = 0; i < j->depth; i++)
        if (j->stack[i] == v) {
            throw_error(vm, E_TYPE, "Converting circular structure to JSON");
            return -1;
        }
    if (j->depth == 255) {
        throw_error(vm, E_RANGE, "Maximum call stack size exceeded");
        return -1;
    }
    j->stack[j->depth++] = v;
    int is_arr = v_iscls(v, OC_ARRAY);
    buf_putc(&j->out, is_arr ? '[' : '{');
    int count = 0;
    if (is_arr) {
        uint32_t len = ((ObjArray *)v_obj(v))->len;
        for (uint32_t i = 0; i < len; i++) {
            if (i) buf_putc(&j->out, ',');
            newline(j);
            Value ik = index_key(vm, i);
            Value e = prop_get(vm, v, ik);
            if (e == V_EXC) return -1;
            int r = ser(j, v, ik, e);
            if (r < 0) return -1;
            if (!r) buf_puts(&j->out, "null");
            count++;
        }
    } else {
        Value keys = j->proplist != V_UNDEF ? j->proplist : obj_own_keys(vm, v_obj(v), 1, 0);
        vm_root(vm, &keys, 1);
        ObjArray *ka = (ObjArray *)v_obj(keys);
        for (uint32_t i = 0; i < ka->len; i++) {
            Value e = prop_get(vm, v, ka->el[i]);
            if (e == V_EXC) {
                vm_unroot(vm, 1);
                return -1;
            }
            size_t mark = j->out.n;
            if (count) buf_putc(&j->out, ',');
            newline(j);
            quote(&j->out, v_str(ka->el[i]));
            buf_putc(&j->out, ':');
            if (j->gap[0]) buf_putc(&j->out, ' ');
            int r = ser(j, v, ka->el[i], e);
            if (r < 0) {
                vm_unroot(vm, 1);
                return -1;
            }
            if (!r) {
                j->out.n = mark;
                continue;
            }
            count++;
        }
        vm_unroot(vm, 1);
    }
    j->depth--;
    if (count) newline(j);
    buf_putc(&j->out, is_arr ? ']' : '}');
    return 1;
}

Value json_stringify(VM *vm, Value v, Value replacer, Value indent) {
    JS *j = (JS *)calloc(1, sizeof(JS));
    j->vm = vm;
    j->replacer = j->proplist = V_UNDEF;
    vm_root(vm, &v, 1);
    vm_root(vm, &j->replacer, 1);
    vm_root(vm, &j->proplist, 1);
    vm_root(vm, j->stack, 256);
    if (is_callable(replacer)) j->replacer = replacer;
    else if (v_iscls(replacer, OC_ARRAY)) { /* property list: strings and numbers, first occurrence wins */
        j->proplist = v_mkptr(arr_new(vm, 0));
        ObjArray *ra = (ObjArray *)v_obj(replacer);
        for (uint32_t i = 0; i < ra->len; i++) {
            Value e = ra->el[i];
            if (v_iscls(e, OC_PRIM)) e = ((ObjPrim *)v_obj(e))->prim;
            if (!v_isstr(e) && !v_isnum(e)) continue;
            e = to_string(vm, e);
            if (e == V_EXC) {
                vm_unroot(vm, 4);
                free(j);
                return V_EXC;
            }
            e = atom_intern(vm, e);
            ObjArray *pl = (ObjArray *)v_obj(j->proplist);
            int dup = 0;
            for (uint32_t k = 0; k < pl->len && !dup; k++) dup = pl->el[k] == e;
            if (!dup) arr_push(vm, pl, e);
            ra = (ObjArray *)v_obj(replacer);
        }
    }
    if (v_iscls(indent, OC_PRIM)) indent = ((ObjPrim *)v_obj(indent))->prim;
    if (v_isnum(indent)) {
        double d = to_integer(v_num(indent));
        int n = d > 10 ? 10 : d < 1 ? 0 : (int)d;
        for (int i = 0; i < n; i++) j->gap[i] = ' ';
    } else if (v_isstr(indent)) {
        Str *s = v_str(indent);
        Buf g = {0};
        buf_put_str_range(&g, s, 0, s->len < 10 ? s->len : 10);
        if (g.n) memcpy(j->gap, g.p, g.n);
        free(g.p);
    }
    buf_put(&j->out, "", 0);
    Value holder = V_UNDEF;
    if (j->replacer != V_UNDEF) { /* the replacer sees the value as the "" property of a wrapper */
        holder = v_mkptr(obj_plain(vm));
        obj_define(vm, v_obj(holder), A.empty, v, A_DEFAULT);
    }
    vm_root(vm, &holder, 1);
    int r = ser(j, holder, A.empty, v);
    vm_unroot(vm, 5);
    Value res = r < 0 ? V_EXC : r == 0 ? V_UNDEF : str_from_utf8(vm, j->out.p, j->out.n);
    free(j->out.p);
    free(j);
    return res;
}
