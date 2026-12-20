#include "fennec.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

/* ------------------------------------------------------------------ */
/* State                                                               */
/* ------------------------------------------------------------------ */

static const char *g_src;
static int g_len;
static int g_pos;
static int g_line;
static int g_col;
static const char *g_file;

static char peek(void)  { return (g_pos < g_len) ? g_src[g_pos] : '\0'; }
static char peek2(void) { return (g_pos + 1 < g_len) ? g_src[g_pos + 1] : '\0'; }

static char adv(void) {
    char c = peek();
    if (c == '\0') return c;
    g_pos++;
    if (c == '\n') { g_line++; g_col = 1; }
    else           { g_col++; }
    return c;
}

static int is_alpha_(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
static int is_digit_(char c) { return c >= '0' && c <= '9'; }
static int is_alnum_(char c) { return is_alpha_(c) || is_digit_(c); }
static int is_hex_(char c)   { return is_digit_(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }

/* ------------------------------------------------------------------ */
/* Token vector                                                        */
/* ------------------------------------------------------------------ */

typedef struct {
    Token *items;
    int n;
    int cap;
} TokVec;

static void tv_push(TokVec *v, Token t) {
    if (v->n == v->cap) {
        v->cap = v->cap ? v->cap * 2 : 64;
        v->items = (Token *)xrealloc(v->items, sizeof(Token) * (size_t)v->cap);
    }
    v->items[v->n++] = t;
}

/* ------------------------------------------------------------------ */
/* Helpers                                                             */
/* ------------------------------------------------------------------ */

static void skip_ws(void) {
    for (;;) {
        char c = peek();
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            adv();
        } else if (c == '/' && peek2() == '/') {
            while (peek() && peek() != '\n') adv();
        } else if (c == '/' && peek2() == '*') {
            int sl = g_line, sc = g_col;
            adv(); adv();
            while (peek() && !(peek() == '*' && peek2() == '/')) adv();
            if (!peek()) fennec_error(sl, sc, g_file, "unterminated block comment");
            adv(); adv();
        } else {
            break;
        }
    }
}

static TokenType keyword_type(const char *s) {
    if (!strcmp(s, "func"))   return TK_FUNC;
    if (!strcmp(s, "let"))    return TK_LET;
    if (!strcmp(s, "if"))     return TK_IF;
    if (!strcmp(s, "else"))   return TK_ELSE;
    if (!strcmp(s, "while"))  return TK_WHILE;
    if (!strcmp(s, "for"))    return TK_FOR;
    if (!strcmp(s, "in"))     return TK_IN;
    if (!strcmp(s, "return")) return TK_RETURN;
    if (!strcmp(s, "import")) return TK_IMPORT;
    if (!strcmp(s, "print"))  return TK_PRINT;
    if (!strcmp(s, "true"))   return TK_TRUE;
    if (!strcmp(s, "false"))  return TK_FALSE;
    if (!strcmp(s, "extern")) return TK_EXTERN;
    if (!strcmp(s, "struct")) return TK_STRUCT;
    if (!strcmp(s, "enum"))   return TK_ENUM;
    if (!strcmp(s, "match"))  return TK_MATCH;
    if (!strcmp(s, "const"))  return TK_CONST;
    if (!strcmp(s, "global")) return TK_GLOBAL;
    if (!strcmp(s, "switch")) return TK_SWITCH;
    if (!strcmp(s, "case"))   return TK_CASE;
    if (!strcmp(s, "defer"))  return TK_DEFER;
    if (!strcmp(s, "break"))  return TK_BREAK;
    if (!strcmp(s, "continue")) return TK_CONTINUE;
    if (!strcmp(s, "ptr"))      return TK_PTR;
    if (!strcmp(s, "fn"))       return TK_FN;
    if (!strcmp(s, "unsafe"))   return TK_UNSAFE;
    if (!strcmp(s, "arena"))    return TK_ARENA;
    if (!strcmp(s, "packed"))   return TK_PACKED;
    if (!strcmp(s, "sizeof"))   return TK_SIZEOF;
    if (!strcmp(s, "offsetof")) return TK_OFFSETOF;
    if (!strcmp(s, "volatile")) return TK_VOLATILE;
    if (!strcmp(s, "null"))     return TK_NULL;
    if (!strcmp(s, "as"))       return TK_AS;
    return TK_IDENT;
}

static Token make_token(TokenType type, int line, int col) {
    Token t;
    memset(&t, 0, sizeof(t));
    t.type = type;
    t.line = line;
    t.col = col;
    return t;
}

/* Read an identifier/keyword. Buffer is bounded; longer names truncate. */
static Token lex_ident(int line, int col) {
    char buf[256];
    int n = 0;
    while (is_alnum_(peek())) {
        if (n < (int)sizeof(buf) - 1) buf[n++] = adv();
        else adv();
    }
    buf[n] = '\0';
    Token t = make_token(keyword_type(buf), line, col);
    if (t.type == TK_IDENT) t.text = xstrdup(buf);
    return t;
}

static Token lex_number(int line, int col) {
    int start = g_pos;
    int is_float = 0;

    if (peek() == '0' && (peek2() == 'x' || peek2() == 'X')) {
        adv(); adv();
        while (is_hex_(peek())) adv();
        char *tmp = (char *)xmalloc((size_t)(g_pos - start) + 1);
        memcpy(tmp, g_src + start, (size_t)(g_pos - start));
        tmp[g_pos - start] = '\0';
        Token t = make_token(TK_INT, line, col);
        t.ival = strtoll(tmp, NULL, 16);
        free(tmp);
        return t;
    }

    while (is_digit_(peek())) adv();

    /* A single '.' is a decimal point only when it is not part of ".." */
    if (peek() == '.' && peek2() != '.') {
        is_float = 1;
        adv();
        while (is_digit_(peek())) adv();
    }
    if (peek() == 'e' || peek() == 'E') {
        is_float = 1;
        adv();
        if (peek() == '+' || peek() == '-') adv();
        while (is_digit_(peek())) adv();
    }

    char *tmp = (char *)xmalloc((size_t)(g_pos - start) + 1);
    memcpy(tmp, g_src + start, (size_t)(g_pos - start));
    tmp[g_pos - start] = '\0';

    Token t = make_token(is_float ? TK_DOUBLE : TK_INT, line, col);
    if (is_float) t.dval = strtod(tmp, NULL);
    else          t.ival = strtoll(tmp, NULL, 10);
    free(tmp);
    return t;
}

/* Stores the raw contents between the quotes (escapes left untouched so
 * that code generation can reproduce the literal exactly). */
static Token lex_string(int line, int col) {
    adv(); /* opening quote */
    int start = g_pos;
    while (peek() && peek() != '"') {
        if (peek() == '\\') {
            adv();
            if (peek()) adv();
        } else {
            adv();
        }
    }
    if (peek() != '"') fennec_error(line, col, g_file, "unterminated string literal");
    int end = g_pos;
    adv(); /* closing quote */

    int n = end - start;
    char *buf = (char *)xmalloc((size_t)n + 1);
    memcpy(buf, g_src + start, (size_t)n);
    buf[n] = '\0';

    Token t = make_token(TK_STRING, line, col);
    t.text = buf;
    return t;
}

/* ------------------------------------------------------------------ */
/* Entry point                                                         */
/* ------------------------------------------------------------------ */

Token *fennec_lex(const char *src, int *out_count, const char *filename) {
    g_src = src;
    g_len = (int)strlen(src);
    g_pos = 0;
    g_line = 1;
    g_col = 1;
    g_file = filename;

    TokVec v;
    memset(&v, 0, sizeof(v));

    for (;;) {
        skip_ws();
        int line = g_line, col = g_col;
        char c = peek();

        if (c == '\0') {
            tv_push(&v, make_token(TK_EOF, line, col));
            break;
        }

        if (is_alpha_(c)) {
            tv_push(&v, lex_ident(line, col));
            continue;
        }
        if (is_digit_(c)) {
            tv_push(&v, lex_number(line, col));
            continue;
        }
        if (c == '"') {
            tv_push(&v, lex_string(line, col));
            continue;
        }

        adv();
        switch (c) {
            case '(': tv_push(&v, make_token(TK_LPAREN, line, col)); break;
            case ')': tv_push(&v, make_token(TK_RPAREN, line, col)); break;
            case '[': tv_push(&v, make_token(TK_LBRACKET, line, col)); break;
            case ']': tv_push(&v, make_token(TK_RBRACKET, line, col)); break;
            case '{': tv_push(&v, make_token(TK_LBRACE, line, col)); break;
            case '}': tv_push(&v, make_token(TK_RBRACE, line, col)); break;
            case ':': tv_push(&v, make_token(TK_COLON, line, col)); break;
            case ',': tv_push(&v, make_token(TK_COMMA, line, col)); break;
            case ';': tv_push(&v, make_token(TK_SEMI, line, col)); break;
            case '+': tv_push(&v, make_token(TK_PLUS, line, col)); break;
            case '-':
                if (peek() == '>') { adv(); tv_push(&v, make_token(TK_ARROW, line, col)); }
                else               { tv_push(&v, make_token(TK_MINUS, line, col)); }
                break;
            case '*': tv_push(&v, make_token(TK_STAR, line, col)); break;
            case '/': tv_push(&v, make_token(TK_SLASH, line, col)); break;
            case '%': tv_push(&v, make_token(TK_PERCENT, line, col)); break;
            case '^': tv_push(&v, make_token(TK_CARET, line, col)); break;
            case '~': tv_push(&v, make_token(TK_TILDE, line, col)); break;
            case '?': tv_push(&v, make_token(TK_QUESTION, line, col)); break;
            case '=':
                if (peek() == '=') { adv(); tv_push(&v, make_token(TK_EQ, line, col)); }
                else if (peek() == '>') { adv(); tv_push(&v, make_token(TK_FATARROW, line, col)); }
                else               { tv_push(&v, make_token(TK_ASSIGN, line, col)); }
                break;
            case '!':
                if (peek() == '=') { adv(); tv_push(&v, make_token(TK_NEQ, line, col)); }
                else               { tv_push(&v, make_token(TK_NOT, line, col)); }
                break;
            case '<':
                if (peek() == '|')      { adv(); tv_push(&v, make_token(TK_BLOCK_CLOSE, line, col)); }
                else if (peek() == '<') { adv(); tv_push(&v, make_token(TK_SHL, line, col)); }
                else if (peek() == '=') { adv(); tv_push(&v, make_token(TK_LE, line, col)); }
                else                    { tv_push(&v, make_token(TK_LT, line, col)); }
                break;
            case '>':
                if (peek() == '=') { adv(); tv_push(&v, make_token(TK_GE, line, col)); }
                else if (peek() == '>') { adv(); tv_push(&v, make_token(TK_SHR, line, col)); }
                else               { tv_push(&v, make_token(TK_GT, line, col)); }
                break;
            case '|':
                if (peek() == '>') { adv(); tv_push(&v, make_token(TK_BLOCK_OPEN, line, col)); }
                else if (peek() == '|') { adv(); tv_push(&v, make_token(TK_OR, line, col)); }
                else                   { tv_push(&v, make_token(TK_PIPE, line, col)); }
                break;
            case '&':
                if (peek() == '&') { adv(); tv_push(&v, make_token(TK_AND, line, col)); }
                else               { tv_push(&v, make_token(TK_AMP, line, col)); }
                break;
            case '.':
                if (peek() == '.' && peek2() == '.') {
                    adv(); adv();
                    tv_push(&v, make_token(TK_ELLIPSIS, line, col));
                } else if (peek() == '.') {
                    adv();
                    tv_push(&v, make_token(TK_DOTDOT, line, col));
                } else {
                    tv_push(&v, make_token(TK_DOT, line, col));
                }
                break;
            default:
                fennec_error(line, col, g_file, "unexpected character '%c'", c);
        }
    }

    *out_count = v.n;
    return v.items;
}


