/* Lexer: UTF-8 source to a token array. Each token records whether a line
   terminator preceded it, which is all automatic semicolon insertion needs.
   Template literals are split at ${ and } using a stack of brace depths.
   There are no regular expression literals, so '/' is always division. */
#include "ast.h"

const char *const punct_text[] = {
#define X(n, s) s,
    PUNCTS(X)
#undef X
};

static Token *new_tok(Lexer *lx, int kind, int start) {
    if (lx->ntoks == lx->ctoks) {
        lx->ctoks = lx->ctoks ? lx->ctoks * 2 : 256;
        lx->toks = (Token *)realloc(lx->toks, sizeof(Token) * (size_t)lx->ctoks);
    }
    Token *t = &lx->toks[lx->ntoks++];
    memset(t, 0, sizeof *t);
    t->kind = (uint8_t)kind;
    t->line = lx->line;
    t->col = start - lx->linestart + 1;
    t->start = start;
    t->str = V_UNDEF;
    return t;
}

static int lex_error(Lexer *lx, const char *msg) {
    ms_snprintf(lx->err, sizeof lx->err, "SyntaxError: %s", msg);
    lx->errline = lx->line;
    return 0;
}

static int is_id_start(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$' || c >= 0x80; }
static int is_id_part(int c) { return is_id_start(c) || (c >= '0' && c <= '9'); }

/* U+2028 or U+2029 (a line terminator, never part of a name) at pos. */
static int line_sep_at(Lexer *lx, size_t pos) {
    return pos + 2 < lx->n && (uint8_t)lx->src[pos] == 0xE2 && (uint8_t)lx->src[pos + 1] == 0x80 &&
           ((uint8_t)lx->src[pos + 2] & 0xFE) == 0xA8;
}

static int hexval(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    c |= 32;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

typedef struct U16 {
    uint16_t *v;
    uint32_t n, cap;
} U16;
static void u16_put(U16 *b, uint32_t c) {
    if (b->n + 2 > b->cap) {
        b->cap = b->cap ? b->cap * 2 : 64;
        b->v = (uint16_t *)realloc(b->v, sizeof(uint16_t) * b->cap);
    }
    if (c >= 0x10000) {
        c -= 0x10000;
        b->v[b->n++] = (uint16_t)(0xD800 + (c >> 10));
        b->v[b->n++] = (uint16_t)(0xDC00 + (c & 0x3FF));
    } else b->v[b->n++] = (uint16_t)c;
}

/* Decode one UTF-8 code point at lx->pos. */
static uint32_t utf8_at(Lexer *lx, size_t *len) {
    const uint8_t *s = (const uint8_t *)lx->src + lx->pos;
    size_t rem = lx->n - lx->pos;
    uint32_t c = s[0];
    if (c < 0x80 || rem < 2) { *len = 1; return c; }
    if ((c & 0xE0) == 0xC0) { *len = 2; return ((c & 0x1F) << 6) | (s[1] & 0x3F); }
    if ((c & 0xF0) == 0xE0 && rem >= 3) { *len = 3; return ((c & 0x0F) << 12) | ((uint32_t)(s[1] & 0x3F) << 6) | (s[2] & 0x3F); }
    if ((c & 0xF8) == 0xF0 && rem >= 4) {
        *len = 4;
        return ((c & 0x07) << 18) | ((uint32_t)(s[1] & 0x3F) << 12) | ((uint32_t)(s[2] & 0x3F) << 6) | (s[3] & 0x3F);
    }
    *len = 1;
    return 0xFFFD;
}

/* Reads an escape after the backslash; returns -1 on error, -2 for a line continuation. */
static long read_escape(Lexer *lx, int tmpl) {
    if (lx->pos >= lx->n) return -1;
    char c = lx->src[lx->pos++];
    switch (c) {
    case 'n': return '\n';
    case 't': return '\t';
    case 'r': return '\r';
    case 'b': return '\b';
    case 'f': return '\f';
    case 'v': return '\v';
    case '0': case '1': case '2': case '3': case '4': case '5': case '6': case '7': {
        int next_digit = lx->pos < lx->n && lx->src[lx->pos] >= '0' && lx->src[lx->pos] <= '9';
        if (c == '0' && !next_digit) return 0;
        if (tmpl) return -1;
        /* sloppy-mode legacy octal escape: up to three digits, at most 0377 */
        long v = c - '0';
        for (int k = 0; k < (c <= '3' ? 2 : 1) && lx->pos < lx->n && lx->src[lx->pos] >= '0' && lx->src[lx->pos] <= '7'; k++)
            v = v * 8 + (lx->src[lx->pos++] - '0');
        return v;
    }
    case '8': case '9':
        return tmpl ? -1 : c;
    case '\r':
        if (lx->pos < lx->n && lx->src[lx->pos] == '\n') lx->pos++;
        lx->line++;
        lx->linestart = (int)lx->pos;
        return -2;
    case '\n':
        lx->line++;
        lx->linestart = (int)lx->pos;
        return -2;
    case 'x': {
        if (lx->pos + 2 > lx->n) return -1;
        int a = hexval(lx->src[lx->pos]), b = hexval(lx->src[lx->pos + 1]);
        if (a < 0 || b < 0) return -1;
        lx->pos += 2;
        return a * 16 + b;
    }
    case 'u': {
        long v = 0;
        if (lx->pos < lx->n && lx->src[lx->pos] == '{') {
            lx->pos++;
            int nd = 0;
            while (lx->pos < lx->n && lx->src[lx->pos] != '}') {
                int h = hexval(lx->src[lx->pos++]);
                if (h < 0 || ++nd > 6) return -1;
                v = v * 16 + h;
            }
            if (lx->pos >= lx->n || !nd || v > 0x10FFFF) return -1;
            lx->pos++;
            return v;
        }
        if (lx->pos + 4 > lx->n) return -1;
        for (int i = 0; i < 4; i++) {
            int h = hexval(lx->src[lx->pos++]);
            if (h < 0) return -1;
            v = v * 16 + h;
        }
        return v;
    }
    default: {
        lx->pos--;
        size_t l;
        uint32_t cp = utf8_at(lx, &l);
        lx->pos += l;
        return (long)cp;
    }
    }
}

/* Scans template characters up to ` or ${; returns 1 if it stopped at ${. */
static int scan_template(Lexer *lx, Token *t) {
    U16 b = {0};
    for (;;) {
        if (lx->pos >= lx->n) {
            free(b.v);
            return lex_error(lx, "Unterminated template literal") - 1;
        }
        char c = lx->src[lx->pos];
        if (c == '`') {
            lx->pos++;
            break;
        }
        if (c == '$' && lx->pos + 1 < lx->n && lx->src[lx->pos + 1] == '{') {
            lx->pos += 2;
            t->str = v_mkptr(str_new(lx->vm, b.v, b.n));
            free(b.v);
            return 1;
        }
        if (c == '\\') {
            lx->pos++;
            long e = read_escape(lx, 1);
            if (e == -1) {
                free(b.v);
                return lex_error(lx, "Invalid escape sequence in template") - 1;
            }
            if (e >= 0) u16_put(&b, (uint32_t)e);
            continue;
        }
        if (c == '\n') {
            lx->line++;
            lx->linestart = (int)lx->pos + 1;
        }
        if (c == '\r') {
            lx->pos++;
            if (lx->pos < lx->n && lx->src[lx->pos] == '\n') lx->pos++;
            u16_put(&b, '\n');
            lx->line++;
            lx->linestart = (int)lx->pos;
            continue;
        }
        size_t l;
        uint32_t cp = utf8_at(lx, &l);
        lx->pos += l;
        u16_put(&b, cp);
    }
    t->str = v_mkptr(str_new(lx->vm, b.v, b.n));
    free(b.v);
    return 0;
}

int lex_all(Lexer *lx) {
    int nl = 0;
    lx->line = 1;
    for (;;) {
        /* whitespace and comments */
        while (lx->pos < lx->n) {
            char c = lx->src[lx->pos];
            if (c == '\n') {
                nl = 1;
                lx->pos++;
                lx->line++;
                lx->linestart = (int)lx->pos;
            } else if (c == ' ' || c == '\t' || c == '\r' || c == '\v' || c == '\f') {
                lx->pos++;
            } else if ((uint8_t)c == 0xC2 && lx->pos + 1 < lx->n && (uint8_t)lx->src[lx->pos + 1] == 0xA0) {
                lx->pos += 2;
            } else if (line_sep_at(lx, lx->pos)) {
                nl = 1; /* U+2028 and U+2029 end a line */
                lx->pos += 3;
                lx->line++;
                lx->linestart = (int)lx->pos;
            } else if ((uint8_t)c == 0xEF && lx->pos + 2 < lx->n && (uint8_t)lx->src[lx->pos + 1] == 0xBB &&
                       (uint8_t)lx->src[lx->pos + 2] == 0xBF) {
                lx->pos += 3;
            } else if (c == '/' && lx->pos + 1 < lx->n && lx->src[lx->pos + 1] == '/') {
                while (lx->pos < lx->n && lx->src[lx->pos] != '\n' && !line_sep_at(lx, lx->pos)) lx->pos++;
            } else if (c == '/' && lx->pos + 1 < lx->n && lx->src[lx->pos + 1] == '*') {
                lx->pos += 2;
                while (lx->pos + 1 < lx->n && !(lx->src[lx->pos] == '*' && lx->src[lx->pos + 1] == '/')) {
                    if (lx->src[lx->pos] == '\n') {
                        nl = 1;
                        lx->line++;
                        lx->linestart = (int)lx->pos + 1;
                    }
                    lx->pos++;
                }
                if (lx->pos + 1 >= lx->n) return lex_error(lx, "Unterminated comment");
                lx->pos += 2;
            } else if (c == '#' && lx->pos == 0 && lx->n > 1 && lx->src[1] == '!') {
                while (lx->pos < lx->n && lx->src[lx->pos] != '\n') lx->pos++;
            } else break;
        }
        int start = (int)lx->pos;
        if (lx->pos >= lx->n) {
            Token *t = new_tok(lx, TK_EOF, start);
            t->nl = 1;
            t->end = start;
            return 1;
        }
        unsigned char c = (unsigned char)lx->src[lx->pos];
        Token *t;
        if (is_id_start(c) || (c == '\\' && lx->pos + 1 < lx->n && lx->src[lx->pos + 1] == 'u')) {
            U16 b = {0};
            int escaped = 0;
            while (lx->pos < lx->n && (is_id_part((unsigned char)lx->src[lx->pos]) || lx->src[lx->pos] == '\\') && !line_sep_at(lx, lx->pos)) {
                if (lx->src[lx->pos] == '\\') { /* \uXXXX or \u{X} spelling an identifier character */
                    lx->pos++;
                    long e = lx->pos < lx->n && lx->src[lx->pos] == 'u' ? read_escape(lx, 1) : -1;
                    if (e < 0 || !(b.n ? is_id_part((int)e) : is_id_start((int)e))) {
                        free(b.v);
                        return lex_error(lx, "Invalid Unicode escape sequence");
                    }
                    u16_put(&b, (uint32_t)e);
                    escaped = 1;
                    continue;
                }
                size_t l;
                uint32_t cp = utf8_at(lx, &l);
                lx->pos += l;
                u16_put(&b, cp);
            }
            t = new_tok(lx, TK_IDENT, start);
            t->str = atom_intern(lx->vm, v_mkptr(str_new(lx->vm, b.v, b.n)));
            free(b.v);
            if (escaped && is_reserved(t->str)) return lex_error(lx, "Keyword must not contain escaped characters");
        } else if ((c >= '0' && c <= '9') || (c == '.' && lx->pos + 1 < lx->n && lx->src[lx->pos + 1] >= '0' && lx->src[lx->pos + 1] <= '9')) {
            t = new_tok(lx, TK_NUM, start);
            int base = 0;
            if (c == '0' && lx->pos + 1 < lx->n) {
                char x = (char)(lx->src[lx->pos + 1] | 32);
                base = x == 'x' ? 16 : x == 'o' ? 8 : x == 'b' ? 2 : 0;
            }
            if (base) {
                lx->pos += 2;
                double v = 0;
                int nd = 0;
                while (lx->pos < lx->n) {
                    int h = hexval(lx->src[lx->pos]);
                    if (lx->src[lx->pos] == '_') { lx->pos++; continue; }
                    if (h < 0 || h >= base) break;
                    v = v * base + h;
                    lx->pos++;
                    nd++;
                }
                if (!nd) return lex_error(lx, "Invalid or unexpected token");
                t->num = v;
            } else {
                char buf[400];
                int bn = 0, dot = 0, expo = 0, legacy = c == '0';
                while (lx->pos < lx->n && bn < 390) {
                    char d = lx->src[lx->pos];
                    if ((d >= '0' && d <= '9') || (d == '.' && !dot && !expo)) {
                        if (d == '.') dot = 1;
                        buf[bn++] = d;
                        lx->pos++;
                    } else if (d == '_') lx->pos++;
                    else if ((d == 'e' || d == 'E') && !expo) {
                        expo = 1;
                        buf[bn++] = d;
                        lx->pos++;
                        if (lx->pos < lx->n && (lx->src[lx->pos] == '+' || lx->src[lx->pos] == '-')) buf[bn++] = lx->src[lx->pos++];
                    } else break;
                }
                if (lx->pos < lx->n && lx->src[lx->pos] == 'n') return lex_error(lx, "BigInt literals are not supported");
                int ok;
                t->num = str_to_double(buf, (size_t)bn, &ok);
                if (!ok) return lex_error(lx, "Invalid or unexpected token");
                /* sloppy-mode legacy octal: 010 is 8, while 08 and 019 stay decimal */
                if (legacy && bn > 1 && !dot && !expo) {
                    double v = 0;
                    for (int i = 1; i < bn && legacy; i++)
                        if (buf[i] > '7') legacy = 0;
                        else v = v * 8 + (buf[i] - '0');
                    if (legacy) t->num = v;
                }
            }
            if (lx->pos < lx->n && is_id_start((unsigned char)lx->src[lx->pos]) && !line_sep_at(lx, lx->pos)) return lex_error(lx, "Invalid or unexpected token");
        } else if (c == '"' || c == '\'') {
            lx->pos++;
            U16 b = {0};
            for (;;) {
                if (lx->pos >= lx->n || lx->src[lx->pos] == '\n') {
                    free(b.v);
                    return lex_error(lx, "Invalid or unexpected token");
                }
                char d = lx->src[lx->pos];
                if (d == (char)c) {
                    lx->pos++;
                    break;
                }
                if (d == '\\') {
                    lx->pos++;
                    long e = read_escape(lx, 0);
                    if (e == -1) {
                        free(b.v);
                        return lex_error(lx, "Invalid escape sequence");
                    }
                    if (e >= 0) u16_put(&b, (uint32_t)e);
                    continue;
                }
                size_t l;
                uint32_t cp = utf8_at(lx, &l);
                lx->pos += l;
                u16_put(&b, cp);
            }
            t = new_tok(lx, TK_STR, start);
            t->str = v_mkptr(str_new(lx->vm, b.v, b.n));
            free(b.v);
        } else if (c == '`') {
            lx->pos++;
            t = new_tok(lx, TK_TEMPLATE, start);
            int r = scan_template(lx, t);
            if (r < 0) return 0;
            t->punct = (uint16_t)r;
            if (r) {
                if (lx->nbraces == 64) return lex_error(lx, "templates nested too deeply");
                lx->braces[lx->nbraces++] = lx->depth;
            }
        } else if (c == '}' && lx->nbraces && lx->braces[lx->nbraces - 1] == lx->depth) {
            lx->pos++;
            lx->nbraces--;
            t = new_tok(lx, TK_TTAIL, start);
            int r = scan_template(lx, t);
            if (r < 0) return 0;
            if (r) {
                t->kind = TK_TMIDDLE;
                lx->braces[lx->nbraces++] = lx->depth;
            }
        } else {
            int best = -1;
            size_t bl = 0;
            for (int i = 0; i < P__COUNT; i++) {
                size_t l = strlen(punct_text[i]);
                if (l > bl && lx->pos + l <= lx->n && !memcmp(lx->src + lx->pos, punct_text[i], l)) {
                    if (i == P_QDOT && lx->pos + 2 < lx->n && lx->src[lx->pos + 2] >= '0' && lx->src[lx->pos + 2] <= '9') continue;
                    best = i;
                    bl = l;
                }
            }
            if (best < 0) return lex_error(lx, "Invalid or unexpected token");
            lx->pos += bl;
            t = new_tok(lx, TK_PUNCT, start);
            t->punct = (uint16_t)best;
            if (best == P_LBRACE) lx->depth++;
            if (best == P_RBRACE) lx->depth--;
        }
        t->nl = (uint8_t)nl;
        t->end = (int)lx->pos;
        nl = 0;
    }
}
