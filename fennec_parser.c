#include "fennec.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

typedef struct {
    Token *toks;
    int count;
    int i;
    const char *file;
} P;

/* ------------------------------------------------------------------ */
/* Token helpers                                                       */
/* ------------------------------------------------------------------ */

static Token *cur(P *p) { return &p->toks[p->i]; }
static int check(P *p, TokenType t) { return cur(p)->type == t; }

static Token *advance(P *p) {
    Token *t = cur(p);
    if (p->i < p->count - 1) p->i++;
    return t;
}

static int match(P *p, TokenType t) {
    if (check(p, t)) { advance(p); return 1; }
    return 0;
}

/* An operator that starts a new line does not continue the previous
   expression, so `let p = &x` followed by `*p = 1` is two statements. */
static int starts_new_line(P *p) {
    return p->i > 0 && p->toks[p->i].line > p->toks[p->i - 1].line;
}

static Token *expect(P *p, TokenType t, const char *what) {
    if (!check(p, t))
        fennec_error(cur(p)->line, cur(p)->col, p->file, "expected %s", what);
    return advance(p);
}

/* Blocks accept both the classic `|> ... <|` delimiters and braces
   `{ ... }`. The classic form stays as a compatibility alias. */
static int is_block_open(P *p) {
    return check(p, TK_BLOCK_OPEN) || check(p, TK_LBRACE);
}

static int is_block_close(P *p) {
    return check(p, TK_BLOCK_CLOSE) || check(p, TK_RBRACE);
}

static Token *expect_block_open(P *p) {
    if (!is_block_open(p))
        fennec_error(cur(p)->line, cur(p)->col, p->file,
                     "expected '|>' or '{' to open a block");
    return advance(p);
}

static Token *expect_block_close(P *p) {
    if (!is_block_close(p))
        fennec_error(cur(p)->line, cur(p)->col, p->file,
                     "expected '<|' or '}' to close a block");
    return advance(p);
}

/* ------------------------------------------------------------------ */
/* Node constructors                                                   */
/* ------------------------------------------------------------------ */

static Expr *new_expr(ExprKind k, int line) {
    Expr *e = (Expr *)xmalloc(sizeof(Expr));
    memset(e, 0, sizeof(*e));
    e->kind = k;
    e->line = line;
    e->ref_loan_id = -1;
    return e;
}

static Expr *make_bin(Expr *l, TokenType op, Expr *r, int line) {
    Expr *e = new_expr(EX_BINARY, line);
    e->u.bin.l = l;
    e->u.bin.op = op;
    e->u.bin.r = r;
    return e;
}

static Expr *make_un(TokenType op, Expr *operand, int line) {
    Expr *e = new_expr(EX_UNARY, line);
    e->u.un.op = op;
    e->u.un.e = operand;
    return e;
}

static Stmt *new_stmt(StmtKind k, int line) {
    Stmt *s = (Stmt *)xmalloc(sizeof(Stmt));
    memset(s, 0, sizeof(*s));
    s->kind = k;
    s->line = line;
    return s;
}

static void push_stmt(Stmt ***arr, int *n, Stmt *s) {
    *arr = (Stmt **)xrealloc(*arr, sizeof(Stmt *) * (size_t)(*n + 1));
    (*arr)[(*n)++] = s;
}

static void push_expr(Expr ***arr, int *n, Expr *e) {
    *arr = (Expr **)xrealloc(*arr, sizeof(Expr *) * (size_t)(*n + 1));
    (*arr)[(*n)++] = e;
}

/* ------------------------------------------------------------------ */
/* Types                                                               */
/* ------------------------------------------------------------------ */

static Type *base_type_from_name(const char *s) {
    if (!strcmp(s, "int") || !strcmp(s, "i32")) return type_int(32, 1);
    if (!strcmp(s, "i8"))  return type_int(8, 1);
    if (!strcmp(s, "i16")) return type_int(16, 1);
    if (!strcmp(s, "i64")) return type_int(64, 1);
    if (!strcmp(s, "u8"))  return type_int(8, 0);
    if (!strcmp(s, "u16")) return type_int(16, 0);
    if (!strcmp(s, "u32")) return type_int(32, 0);
    if (!strcmp(s, "u64")) return type_int(64, 0);
    if (!strcmp(s, "long")) return type_int(64, 1);
    if (!strcmp(s, "double") || !strcmp(s, "f64")) return type_float(64);
    if (!strcmp(s, "float") || !strcmp(s, "f32")) return type_float(32);
    if (!strcmp(s, "bool")) return type_bool();
    if (!strcmp(s, "string") || !strcmp(s, "str")) return type_string();
    if (!strcmp(s, "void")) return type_void();
    return NULL;
}

static Type *parse_type(P *p);

static Type *parse_type(P *p) {
    if (match(p, TK_VOLATILE)) {
        Type *t = parse_type(p);
        t->is_volatile = 1;
        return t;
    }
    if (check(p, TK_PTR)) {
        advance(p);
        expect(p, TK_LT, "'<'");
        Type *elem = parse_type(p);
        expect(p, TK_GT, "'>'");
        return type_ptr(elem);
    }
    if (check(p, TK_IDENT) &&
        (!strcmp(cur(p)->text, "ref") || !strcmp(cur(p)->text, "refmut")) &&
        p->i + 1 < p->count && p->toks[p->i + 1].type == TK_LT) {
        int kind = !strcmp(cur(p)->text, "ref") ? 1 : 2;
        advance(p);
        expect(p, TK_LT, "'<'");
        Type *elem = parse_type(p);
        expect(p, TK_GT, "'>'");
        return type_ref(elem, kind);
    }
    if (check(p, TK_FN)) {
        advance(p);
        expect(p, TK_LPAREN, "'('");
        Type **params = NULL;
        int np = 0;
        if (!check(p, TK_RPAREN)) {
            do {
                Type *pt = parse_type(p);
                params = (Type **)xrealloc(params,
                                            sizeof(Type *) * (size_t)(np + 1));
                params[np++] = pt;
            } while (match(p, TK_COMMA));
        }
        expect(p, TK_RPAREN, "')'");
        Type *ret = type_void();
        if (match(p, TK_ARROW)) ret = parse_type(p);
        return type_fn(params, np, ret);
    }

    Token *t = expect(p, TK_IDENT, "a type name");

    if (!strcmp(t->text, "array") && check(p, TK_LT)) {
        advance(p);
        Type *elem = parse_type(p);
        expect(p, TK_COMMA, "','");
        Token *n = expect(p, TK_INT, "an array length");
        expect(p, TK_GT, "'>'");
        if (n->ival <= 0)
            fennec_error(n->line, n->col, p->file, "array length must be positive");
        return type_array(elem, (int)n->ival);
    }
    if (!strcmp(t->text, "slice") && check(p, TK_LT)) {
        advance(p);
        Type *elem = parse_type(p);
        expect(p, TK_GT, "'>'");
        return type_slice(elem);
    }
    if (!strcmp(t->text, "Result") && check(p, TK_LT)) {
        advance(p);
        Type *ok = parse_type(p);
        expect(p, TK_COMMA, "','");
        Type *err = parse_type(p);
        expect(p, TK_GT, "'>'");
        return type_result(ok, err);
    }

    if (!strcmp(t->text, "noreturn")) {
        Type *nr = type_void();
        nr->is_noreturn = 1;
        return nr;
    }
    Type *base = base_type_from_name(t->text);
    if (base) return base;
    return type_named(t->text);
}

/* ------------------------------------------------------------------ */
/* Expressions                                                         */
/* ------------------------------------------------------------------ */

static Expr *parse_expr(P *p);

static Expr *parse_array_literal(P *p) {
    Token *t = expect(p, TK_LBRACKET, "'['");
    Expr *e = new_expr(EX_ARRAY_LIT, t->line);

    if (check(p, TK_RBRACKET))
        fennec_error(t->line, t->col, p->file,
                     "empty array literal; add elements or annotate the type");

    Expr *first = parse_expr(p);
    if (match(p, TK_SEMI)) {
        Token *n = expect(p, TK_INT, "a repeat count");
        expect(p, TK_RBRACKET, "']'");
        push_expr(&e->u.arr.items, &e->u.arr.n, first);
        e->u.arr.repeat = (int)n->ival;
        return e;
    }
    push_expr(&e->u.arr.items, &e->u.arr.n, first);
    while (match(p, TK_COMMA)) {
        if (check(p, TK_RBRACKET)) break;
        push_expr(&e->u.arr.items, &e->u.arr.n, parse_expr(p));
    }
    expect(p, TK_RBRACKET, "']'");
    e->u.arr.repeat = -1;
    return e;
}

static Expr *parse_primary(P *p) {
    Token *t = cur(p);

    if (t->type == TK_INT) {
        advance(p);
        Expr *e = new_expr(EX_INT, t->line);
        e->u.ival = t->ival;
        return e;
    }
    if (t->type == TK_DOUBLE) {
        advance(p);
        Expr *e = new_expr(EX_DOUBLE, t->line);
        e->u.dval = t->dval;
        return e;
    }
    if (t->type == TK_STRING) {
        advance(p);
        Expr *e = new_expr(EX_STRING, t->line);
        e->u.sval = t->text;
        return e;
    }
    if (t->type == TK_TRUE || t->type == TK_FALSE) {
        advance(p);
        Expr *e = new_expr(EX_INT, t->line);
        e->u.ival = (t->type == TK_TRUE) ? 1 : 0;
        e->vtype = type_bool();
        return e;
    }
    if (t->type == TK_LBRACKET)
        return parse_array_literal(p);

    if (t->type == TK_NULL) {
        advance(p);
        return new_expr(EX_NULL, t->line);
    }

    if (t->type == TK_SIZEOF) {
        advance(p);
        expect(p, TK_LPAREN, "'('");
        Type *ty = parse_type(p);
        expect(p, TK_RPAREN, "')'");
        Expr *e = new_expr(EX_SIZEOF, t->line);
        e->u.sz.type = ty;
        return e;
    }

    if (t->type == TK_OFFSETOF) {
        advance(p);
        expect(p, TK_LPAREN, "'('");
        Type *ty = parse_type(p);
        expect(p, TK_COMMA, "','");
        Token *fld = expect(p, TK_IDENT, "a field name");
        expect(p, TK_RPAREN, "')'");
        Expr *e = new_expr(EX_OFFSETOF, t->line);
        e->u.ofs.type = ty;
        e->u.ofs.field = fld->text;
        return e;
    }

    if (t->type == TK_IDENT) {
        advance(p);
        if (match(p, TK_LPAREN)) {
            Expr *e = new_expr(EX_CALL, t->line);
            e->u.call.name = t->text;
            if (!check(p, TK_RPAREN)) {
                do {
                    push_expr(&e->u.call.args, &e->u.call.nargs, parse_expr(p));
                } while (match(p, TK_COMMA));
            }
            expect(p, TK_RPAREN, "')'");
            return e;
        }
        int is_struct_lit = 0;
        if (check(p, TK_LBRACE) && p->i + 2 < p->count &&
            p->toks[p->i + 1].type == TK_IDENT &&
            p->toks[p->i + 2].type == TK_COLON)
            is_struct_lit = 1;
        if (is_struct_lit && match(p, TK_LBRACE)) {
            Expr *e = new_expr(EX_STRUCT_LIT, t->line);
            e->u.slit.name = t->text;
            while (!check(p, TK_RBRACE)) {
                Token *fn = expect(p, TK_IDENT, "a field name");
                expect(p, TK_COLON, "':'");
                Expr *val = parse_expr(p);
                e->u.slit.fields = (StructInitField *)xrealloc(
                    e->u.slit.fields,
                    sizeof(StructInitField) * (size_t)(e->u.slit.nfields + 1));
                e->u.slit.fields[e->u.slit.nfields].name = fn->text;
                e->u.slit.fields[e->u.slit.nfields].value = val;
                e->u.slit.nfields++;
                if (!match(p, TK_COMMA)) break;
            }
            expect(p, TK_RBRACE, "'}'");
            return e;
        }
        Expr *e = new_expr(EX_IDENT, t->line);
        e->u.name = t->text;
        return e;
    }
    if (match(p, TK_LPAREN)) {
        Expr *e = parse_expr(p);
        expect(p, TK_RPAREN, "')'");
        return e;
    }

    fennec_error(t->line, t->col, p->file, "expected an expression");
    return NULL;
}

static Expr *parse_postfix(P *p) {
    Expr *e = parse_primary(p);
    for (;;) {
        if (!starts_new_line(p) && match(p, TK_LBRACKET)) {
            Expr *lo = parse_expr(p);
            if (match(p, TK_DOTDOT)) {
                Expr *hi = parse_expr(p);
                expect(p, TK_RBRACKET, "']'");
                Expr *s = new_expr(EX_SLICE_RANGE, e->line);
                s->u.slice.base = e;
                s->u.slice.lo = lo;
                s->u.slice.hi = hi;
                e = s;
            } else {
                expect(p, TK_RBRACKET, "']'");
                Expr *ix = new_expr(EX_INDEX, e->line);
                ix->u.index.base = e;
                ix->u.index.index = lo;
                e = ix;
            }
        } else if (!starts_new_line(p) && match(p, TK_QUESTION)) {
            Expr *t = new_expr(EX_TRY, e->line);
            t->u.attempt.e = e;
            e = t;
        } else if (!starts_new_line(p) && match(p, TK_DOT)) {
            Token *f = expect(p, TK_IDENT, "a field name");
            Expr *fe = new_expr(EX_FIELD, e->line);
            fe->u.field.base = e;
            fe->u.field.field = f->text;
            e = fe;
        } else {
            break;
        }
    }
    return e;
}

static Expr *parse_unary(P *p) {
    if (check(p, TK_AMP)) {
        Token *op = advance(p);
        int is_mut = 0;
        if (check(p, TK_IDENT) && !strcmp(cur(p)->text, "mut")) {
            advance(p);
            is_mut = 1;
        }
        Expr *e = make_un(op->type, parse_unary(p), op->line);
        e->u.un.is_mut = is_mut;
        return e;
    }
    if (check(p, TK_NOT) || check(p, TK_MINUS) || check(p, TK_PLUS) ||
        check(p, TK_STAR) || check(p, TK_TILDE)) {
        Token *op = advance(p);
        return make_un(op->type, parse_unary(p), op->line);
    }
    Expr *e = parse_postfix(p);
    while (!starts_new_line(p) && check(p, TK_AS)) {
        Token *op = advance(p);
        Expr *c = new_expr(EX_CAST, op->line);
        c->u.cast.e = e;
        c->u.cast.type = parse_type(p);
        e = c;
    }
    return e;
}

static Expr *parse_mul(P *p) {
    Expr *l = parse_unary(p);
    while (!starts_new_line(p) && (check(p, TK_STAR) || check(p, TK_SLASH) || check(p, TK_PERCENT))) {
        Token *op = advance(p);
        l = make_bin(l, op->type, parse_unary(p), op->line);
    }
    return l;
}

static Expr *parse_add(P *p) {
    Expr *l = parse_mul(p);
    while (!starts_new_line(p) && (check(p, TK_PLUS) || check(p, TK_MINUS))) {
        Token *op = advance(p);
        l = make_bin(l, op->type, parse_mul(p), op->line);
    }
    return l;
}

static Expr *parse_shift(P *p) {
    Expr *l = parse_add(p);
    while (!starts_new_line(p) &&
           (check(p, TK_SHL) || check(p, TK_SHR) ||
            (check(p, TK_GT) && p->i + 1 < p->count &&
             p->toks[p->i + 1].type == TK_GT))) {
        TokenType op = TK_SHR;
        int line = cur(p)->line;
        if (check(p, TK_SHL)) {
            op = TK_SHL;
            advance(p);
        } else if (check(p, TK_SHR)) {
            advance(p);
        } else {
            advance(p);
            advance(p);
        }
        l = make_bin(l, op, parse_add(p), line);
    }
    return l;
}

static Expr *parse_cmp(P *p) {
    Expr *l = parse_shift(p);
    while (!starts_new_line(p) && (check(p, TK_LT) || check(p, TK_LE) || check(p, TK_GT) || check(p, TK_GE))) {
        Token *op = advance(p);
        l = make_bin(l, op->type, parse_shift(p), op->line);
    }
    return l;
}

static Expr *parse_eq(P *p) {
    Expr *l = parse_cmp(p);
    while (!starts_new_line(p) && (check(p, TK_EQ) || check(p, TK_NEQ))) {
        Token *op = advance(p);
        l = make_bin(l, op->type, parse_cmp(p), op->line);
    }
    return l;
}

static Expr *parse_bitand(P *p) {
    Expr *l = parse_eq(p);
    while (!starts_new_line(p) && check(p, TK_AMP)) {
        Token *op = advance(p);
        l = make_bin(l, op->type, parse_eq(p), op->line);
    }
    return l;
}

static Expr *parse_bitxor(P *p) {
    Expr *l = parse_bitand(p);
    while (!starts_new_line(p) && check(p, TK_CARET)) {
        Token *op = advance(p);
        l = make_bin(l, op->type, parse_bitand(p), op->line);
    }
    return l;
}

static Expr *parse_bitor(P *p) {
    Expr *l = parse_bitxor(p);
    while (!starts_new_line(p) && check(p, TK_PIPE)) {
        Token *op = advance(p);
        l = make_bin(l, op->type, parse_bitxor(p), op->line);
    }
    return l;
}

static Expr *parse_and(P *p) {
    Expr *l = parse_bitor(p);
    while (!starts_new_line(p) && check(p, TK_AND)) {
        Token *op = advance(p);
        l = make_bin(l, op->type, parse_bitor(p), op->line);
    }
    return l;
}

static Expr *parse_or(P *p) {
    Expr *l = parse_and(p);
    while (!starts_new_line(p) && check(p, TK_OR)) {
        Token *op = advance(p);
        l = make_bin(l, op->type, parse_and(p), op->line);
    }
    return l;
}

static Expr *parse_expr(P *p) {
    Expr *l = parse_or(p);
    if (!starts_new_line(p) && check(p, TK_ASSIGN)) {
        Token *op = advance(p);
        Expr *r = parse_expr(p);
        return make_bin(l, op->type, r, op->line);
    }
    return l;
}

/* ------------------------------------------------------------------ */
/* Statements                                                          */
/* ------------------------------------------------------------------ */

static Stmt **parse_block(P *p, int *out_n);
static Stmt *parse_if(P *p, Token *if_tok);
static Stmt *parse_statement(P *p);

static Pattern *new_pattern(PatternKind kind, int line) {
    Pattern *pat = (Pattern *)xmalloc(sizeof(Pattern));
    memset(pat, 0, sizeof(*pat));
    pat->kind = kind;
    pat->line = line;
    return pat;
}

static void push_pattern(Pattern ***items, int *n, Pattern *pat) {
    *items = (Pattern **)xrealloc(*items, sizeof(Pattern *) * (size_t)(*n + 1));
    (*items)[(*n)++] = pat;
}

static Pattern *parse_pattern(P *p) {
    Token *t = cur(p);
    if (match(p, TK_LBRACKET)) {
        Pattern *pat = new_pattern(PAT_ARRAY, t->line);
        if (check(p, TK_RBRACKET))
            fennec_error(t->line, t->col, p->file,
                         "array pattern needs at least one element");
        for (;;) {
            push_pattern(&pat->elems, &pat->nelems, parse_pattern(p));
            if (!match(p, TK_COMMA)) break;
            if (check(p, TK_RBRACKET)) break;
        }
        expect(p, TK_RBRACKET, "']'");
        return pat;
    }
    if (check(p, TK_IDENT)) {
        Token *id = advance(p);
        if (match(p, TK_LBRACE)) {
            Pattern *pat = new_pattern(PAT_STRUCT, id->line);
            pat->name = id->text;
            while (!check(p, TK_RBRACE) && !check(p, TK_EOF)) {
                Token *fn = expect(p, TK_IDENT, "a struct field name");
                Pattern *sub = NULL;
                if (match(p, TK_COLON)) {
                    sub = parse_pattern(p);
                } else if (!strcmp(fn->text, "_")) {
                    fennec_error(fn->line, fn->col, p->file,
                                 "'_' cannot be a field name");
                } else {
                    sub = new_pattern(PAT_IDENT, fn->line);
                    sub->name = fn->text;
                }
                pat->fields = (PatternField *)xrealloc(
                    pat->fields, sizeof(PatternField) * (size_t)(pat->nfields + 1));
                pat->fields[pat->nfields].name = fn->text;
                pat->fields[pat->nfields].pattern = sub;
                pat->nfields++;
                if (!match(p, TK_COMMA)) break;
            }
            expect(p, TK_RBRACE, "'}'");
            return pat;
        }
        if (!strcmp(id->text, "_")) return new_pattern(PAT_WILD, id->line);
        Pattern *pat = new_pattern(PAT_IDENT, id->line);
        pat->name = id->text;
        return pat;
    }
    fennec_error(t->line, t->col, p->file, "expected a binding pattern");
    return NULL;
}

static void parse_result_pattern(P *p, int *kind, Pattern **bind) {
    if (!(check(p, TK_IDENT) &&
          (!strcmp(cur(p)->text, "Ok") || !strcmp(cur(p)->text, "Err"))))
        fennec_error(cur(p)->line, cur(p)->col, p->file,
                     "expected Ok(...) or Err(...)");
    Token *kw = advance(p);
    *kind = (!strcmp(kw->text, "Ok")) ? 1 : 2;
    *bind = NULL;
    if (match(p, TK_LPAREN)) {
        *bind = parse_pattern(p);
        expect(p, TK_RPAREN, "')'");
    }
}

static Stmt *parse_match(P *p, Token *match_tok) {
    Stmt *s = new_stmt(ST_MATCH, match_tok->line);
    s->u.match.subject = parse_expr(p);
    expect_block_open(p);

    int cap = 0;
    while (!is_block_close(p) && !check(p, TK_EOF)) {
        if (s->u.match.narms == cap) {
            cap = cap ? cap * 2 : 4;
            s->u.match.arms = (MatchArm *)xrealloc(
                s->u.match.arms, sizeof(MatchArm) * (size_t)cap);
        }
        MatchArm *arm = &s->u.match.arms[s->u.match.narms];
        memset(arm, 0, sizeof(*arm));

        if (check(p, TK_IDENT) && !strcmp(cur(p)->text, "_")) {
            advance(p);
            arm->is_wild = 1;
        } else if (check(p, TK_IDENT) &&
                   (!strcmp(cur(p)->text, "Ok") || !strcmp(cur(p)->text, "Err"))) {
            parse_result_pattern(p, &arm->result_kind, &arm->bind);
        } else if (check(p, TK_TRUE) || check(p, TK_FALSE)) {
            arm->ival = (cur(p)->type == TK_TRUE) ? 1 : 0;
            advance(p);
        } else if (check(p, TK_MINUS) || check(p, TK_INT)) {
            int neg = match(p, TK_MINUS);
            Token *n = expect(p, TK_INT, "an integer pattern");
            arm->is_negative = neg;
            arm->ival = neg ? -n->ival : n->ival;
            if (match(p, TK_DOTDOT)) {
                arm->has_range = 1;
                if (match(p, TK_ASSIGN)) arm->range_inclusive = 1;
                int hi_neg = match(p, TK_MINUS);
                Token *h = expect(p, TK_INT, "a range upper bound");
                arm->hi = hi_neg ? -h->ival : h->ival;
            }
        } else if (check(p, TK_IDENT)) {
            Token *et = advance(p);
            expect(p, TK_DOT, "'.'");
            Token *it = expect(p, TK_IDENT, "an enum item");
            arm->enum_type = et->text;
            arm->enum_item = it->text;
        } else {
            fennec_error(cur(p)->line, cur(p)->col, p->file, "expected a match pattern");
        }

        if (match(p, TK_IF))
            arm->guard = parse_expr(p);

        expect(p, TK_FATARROW, "'=>'");

        if (is_block_open(p)) {
            advance(p);
            arm->body = parse_block(p, &arm->nbody);
            expect_block_close(p);
        } else {
            push_stmt(&arm->body, &arm->nbody, parse_statement(p));
        }
        s->u.match.narms++;
        match(p, TK_SEMI);
    }
    expect_block_close(p);
    return s;
}

static Stmt *parse_switch(P *p, Token *tok) {
    Stmt *s = new_stmt(ST_SWITCH, tok->line);
    s->u.sw.cond = parse_expr(p);
    expect_block_open(p);
    int cap = 0;
    while (!is_block_close(p) && !check(p, TK_EOF)) {
        if (s->u.sw.ncases == cap) {
            cap = cap ? cap * 2 : 4;
            s->u.sw.cases = (SwitchCase *)xrealloc(
                s->u.sw.cases, sizeof(SwitchCase) * (size_t)cap);
        }
        SwitchCase *sc = &s->u.sw.cases[s->u.sw.ncases];
        memset(sc, 0, sizeof(*sc));
        sc->line = cur(p)->line;
        if (match(p, TK_CASE)) {
            sc->value = parse_expr(p);
        } else if (match(p, TK_ELSE)) {
            sc->value = NULL;
        } else {
            fennec_error(cur(p)->line, cur(p)->col, p->file,
                         "expected 'case' or 'else' in switch");
        }
        expect_block_open(p);
        sc->body = parse_block(p, &sc->nbody);
        expect_block_close(p);
        s->u.sw.ncases++;
        match(p, TK_SEMI);
    }
    expect_block_close(p);
    return s;
}

static Stmt *parse_statement(P *p) {
    Token *t = cur(p);
    Stmt *s = NULL;

    if (match(p, TK_LET)) {
        s = new_stmt(ST_LET, t->line);
        s->u.let.pattern = parse_pattern(p);
        if (s->u.let.pattern->kind == PAT_IDENT)
            s->u.let.name = s->u.let.pattern->name;
        if (match(p, TK_COLON))
            s->u.let.decl = parse_type(p);
        expect(p, TK_ASSIGN, "'='");
        s->u.let.init = parse_expr(p);
    } else if (match(p, TK_PRINT)) {
        s = new_stmt(ST_PRINT, t->line);
        expect(p, TK_LPAREN, "'('");
        if (!check(p, TK_RPAREN)) {
            do {
                push_expr(&s->u.print.args, &s->u.print.n, parse_expr(p));
            } while (match(p, TK_COMMA));
        }
        expect(p, TK_RPAREN, "')'");
    } else if (match(p, TK_IF)) {
        s = parse_if(p, t);
    } else if (match(p, TK_WHILE)) {
        s = new_stmt(ST_WHILE, t->line);
        if (match(p, TK_LET)) {
            s->u.wh.is_let = 1;
            parse_result_pattern(p, &s->u.wh.let_kind, &s->u.wh.let_bind);
            expect(p, TK_ASSIGN, "'='");
            s->u.wh.let_expr = parse_expr(p);
        } else {
            s->u.wh.cond = parse_expr(p);
        }
        expect_block_open(p);
        s->u.wh.body = parse_block(p, &s->u.wh.n);
        expect_block_close(p);
    } else if (match(p, TK_FOR)) {
        s = new_stmt(ST_FOR, t->line);
        s->u.fr.var = expect(p, TK_IDENT, "a loop variable")->text;
        expect(p, TK_IN, "'in'");
        Expr *first = parse_expr(p);
        if (match(p, TK_DOTDOT)) {
            s->u.fr.is_range = 1;
            s->u.fr.from = first;
            s->u.fr.to = parse_expr(p);
        } else {
            s->u.fr.coll = first;
        }
        expect_block_open(p);
        s->u.fr.body = parse_block(p, &s->u.fr.n);
        expect_block_close(p);
    } else if (match(p, TK_RETURN)) {
        s = new_stmt(ST_RETURN, t->line);
        if (!check(p, TK_SEMI) && !is_block_close(p))
            s->u.ret = parse_expr(p);
    } else if (match(p, TK_DEFER)) {
        s = new_stmt(ST_DEFER, t->line);
        s->u.deferred = parse_statement(p);
    } else if (match(p, TK_UNSAFE)) {
        s = new_stmt(ST_UNSAFE, t->line);
        expect_block_open(p);
        s->u.unsafe_blk.body = parse_block(p, &s->u.unsafe_blk.n);
        expect_block_close(p);
    } else if (match(p, TK_ARENA)) {
        s = new_stmt(ST_ARENA, t->line);
        expect_block_open(p);
        s->u.arena_blk.body = parse_block(p, &s->u.arena_blk.n);
        expect_block_close(p);
    } else if (match(p, TK_MATCH)) {
        s = parse_match(p, t);
    } else if (match(p, TK_SWITCH)) {
        s = parse_switch(p, t);
    } else if (match(p, TK_BREAK)) {
        s = new_stmt(ST_BREAK, t->line);
    } else if (match(p, TK_CONTINUE)) {
        s = new_stmt(ST_CONTINUE, t->line);
    } else {
        s = new_stmt(ST_EXPR, t->line);
        s->u.expr = parse_expr(p);
    }

    match(p, TK_SEMI);
    return s;
}

static Stmt *parse_if(P *p, Token *if_tok) {
    Stmt *s = new_stmt(ST_IF, if_tok->line);
    if (match(p, TK_LET)) {
        s->u.iff.is_let = 1;
        parse_result_pattern(p, &s->u.iff.let_kind, &s->u.iff.let_bind);
        expect(p, TK_ASSIGN, "'='");
        s->u.iff.let_expr = parse_expr(p);
    } else {
        s->u.iff.cond = parse_expr(p);
    }
    expect_block_open(p);
    s->u.iff.then_body = parse_block(p, &s->u.iff.then_n);
    expect_block_close(p);

    if (match(p, TK_ELSE)) {
        if (check(p, TK_IF)) {
            Token *nested_tok = advance(p);
            Stmt *nested = parse_if(p, nested_tok);
            push_stmt(&s->u.iff.else_body, &s->u.iff.else_n, nested);
        } else {
            expect_block_open(p);
            s->u.iff.else_body = parse_block(p, &s->u.iff.else_n);
            expect_block_close(p);
        }
    }
    return s;
}

static Stmt **parse_block(P *p, int *out_n) {
    Stmt **body = NULL;
    int n = 0;
    while (!is_block_close(p) && !check(p, TK_EOF))
        push_stmt(&body, &n, parse_statement(p));
    *out_n = n;
    return body;
}

/* ------------------------------------------------------------------ */
/* Declarations                                                        */
/* ------------------------------------------------------------------ */

static void parse_import(P *p, Program *prog) {
    advance(p);
    char buf[512];
    buf[0] = '\0';

    if (check(p, TK_STRING)) {
        strncpy(buf, cur(p)->text, sizeof(buf) - 1);
        buf[sizeof(buf) - 1] = '\0';
        advance(p);
    } else {
        while (check(p, TK_IDENT) || check(p, TK_DOT) ||
               check(p, TK_SLASH) || check(p, TK_STAR)) {
            Token *t = cur(p);
            size_t used = strlen(buf);
            if (t->type == TK_IDENT)
                strncat(buf, t->text, sizeof(buf) - used - 1);
            else if (t->type == TK_DOT)
                strncat(buf, ".", sizeof(buf) - used - 1);
            else if (t->type == TK_SLASH)
                strncat(buf, "/", sizeof(buf) - used - 1);
            else
                strncat(buf, "*", sizeof(buf) - used - 1);
            advance(p);
        }
        if (buf[0] == '\0')
            fennec_error(cur(p)->line, cur(p)->col, p->file,
                         "expected a header name after 'import'");
    }
    match(p, TK_SEMI);
    prog->imports = (char **)xrealloc(prog->imports,
                                      sizeof(char *) * (size_t)(prog->nimports + 1));
    prog->imports[prog->nimports++] = xstrdup(buf);
}

static Function *parse_func(P *p, int is_extern) {
    Token *ft = expect(p, TK_FUNC, "'func'");
    Function *f = (Function *)xmalloc(sizeof(Function));
    memset(f, 0, sizeof(*f));
    f->line = ft->line;
    f->name = expect(p, TK_IDENT, "a function name")->text;
    f->filename = (char *)p->file;
    f->is_main = (strcmp(f->name, "main") == 0);
    f->is_extern = is_extern;

    expect(p, TK_LPAREN, "'('");
    if (!check(p, TK_RPAREN)) {
        do {
            if (check(p, TK_ELLIPSIS)) {
                advance(p);
                f->is_variadic = 1;
                break;
            }
            Param prm;
            memset(&prm, 0, sizeof(prm));
            prm.line = cur(p)->line;
            prm.type = parse_type(p);
            prm.name = expect(p, TK_IDENT, "a parameter name")->text;
            f->params = (Param *)xrealloc(f->params,
                                          sizeof(Param) * (size_t)(f->nparams + 1));
            f->params[f->nparams++] = prm;
        } while (match(p, TK_COMMA));
    }
    expect(p, TK_RPAREN, "')'");

    if (match(p, TK_ARROW))
        f->ret = parse_type(p);

    if (is_extern) {
        match(p, TK_SEMI);
        return f;
    }

    expect_block_open(p);
    f->body = parse_block(p, &f->nbody);
    expect_block_close(p);
    return f;
}

static StructDef *parse_struct(P *p) {
    Token *st = expect(p, TK_STRUCT, "'struct'");
    StructDef *d = (StructDef *)xmalloc(sizeof(StructDef));
    memset(d, 0, sizeof(*d));
    d->line = st->line;
    if (match(p, TK_PACKED)) d->is_packed = 1;
    d->name = expect(p, TK_IDENT, "a struct name")->text;
    expect_block_open(p);
    while (!is_block_close(p) && !check(p, TK_EOF)) {
        Param fld;
        memset(&fld, 0, sizeof(fld));
        fld.line = cur(p)->line;
        fld.name = expect(p, TK_IDENT, "a field name")->text;
        expect(p, TK_COLON, "':'");
        fld.type = parse_type(p);
        d->fields = (Param *)xrealloc(d->fields,
                                      sizeof(Param) * (size_t)(d->nfields + 1));
        d->fields[d->nfields++] = fld;
        match(p, TK_COMMA);
        match(p, TK_SEMI);
    }
    expect_block_close(p);
    return d;
}

static EnumDef *parse_enum(P *p) {
    Token *et = expect(p, TK_ENUM, "'enum'");
    EnumDef *d = (EnumDef *)xmalloc(sizeof(EnumDef));
    memset(d, 0, sizeof(*d));
    d->line = et->line;
    d->name = expect(p, TK_IDENT, "an enum name")->text;
    expect_block_open(p);
    while (!is_block_close(p) && !check(p, TK_EOF)) {
        Token *it = expect(p, TK_IDENT, "an enum item");
        d->items = (char **)xrealloc(d->items,
                                     sizeof(char *) * (size_t)(d->nitems + 1));
        d->items[d->nitems++] = it->text;
        match(p, TK_COMMA);
        match(p, TK_SEMI);
    }
    expect_block_close(p);
    return d;
}

static ConstDef *parse_const(P *p, int is_mutable) {
    Token *kw = advance(p);
    ConstDef *d = (ConstDef *)xmalloc(sizeof(ConstDef));
    memset(d, 0, sizeof(*d));
    d->line = kw->line;
    d->is_mutable = is_mutable;
    d->name = expect(p, TK_IDENT, is_mutable ? "a global name" : "a constant name")->text;
    expect(p, TK_COLON, "':'");
    d->type = parse_type(p);
    expect(p, TK_ASSIGN, "'='");
    d->value = parse_expr(p);
    match(p, TK_SEMI);
    return d;
}

Program *fennec_parse(Token *tokens, int count, const char *filename) {
    P p;
    p.toks = tokens;
    p.count = count;
    p.i = 0;
    p.file = filename;

    Program *prog = (Program *)xmalloc(sizeof(Program));
    memset(prog, 0, sizeof(*prog));

    while (!check(&p, TK_EOF)) {
        if (check(&p, TK_IMPORT)) {
            parse_import(&p, prog);
        } else if (check(&p, TK_FUNC)) {
            Function *f = parse_func(&p, 0);
            prog->funcs = (Function **)xrealloc(prog->funcs,
                                                sizeof(Function *) * (size_t)(prog->nfuncs + 1));
            prog->funcs[prog->nfuncs++] = f;
        } else if (check(&p, TK_EXTERN)) {
            advance(&p);
            if (check(&p, TK_STRING)) {
                if (strcmp(cur(&p)->text, "C") != 0)
                    fennec_error(cur(&p)->line, cur(&p)->col, p.file,
                                 "only extern \"C\" is supported");
                advance(&p);
            }
            if (!check(&p, TK_FUNC))
                fennec_error(cur(&p)->line, cur(&p)->col, p.file,
                             "expected 'func' after 'extern'");
            Function *f = parse_func(&p, 1);
            prog->funcs = (Function **)xrealloc(prog->funcs,
                                                sizeof(Function *) * (size_t)(prog->nfuncs + 1));
            prog->funcs[prog->nfuncs++] = f;
        } else if (check(&p, TK_IDENT) &&
                   (!strcmp(cur(&p)->text, "section") ||
                    !strcmp(cur(&p)->text, "interrupt"))) {
            char *section = NULL;
            int is_interrupt = 0;
            while (check(&p, TK_IDENT)) {
                if (!strcmp(cur(&p)->text, "section")) {
                    advance(&p);
                    expect(&p, TK_LPAREN, "'('");
                    Token *st = expect(&p, TK_STRING, "a section name string");
                    section = st->text;
                    expect(&p, TK_RPAREN, "')'");
                } else if (!strcmp(cur(&p)->text, "interrupt")) {
                    advance(&p);
                    is_interrupt = 1;
                } else {
                    break;
                }
            }
            if (!check(&p, TK_FUNC))
                fennec_error(cur(&p)->line, cur(&p)->col, p.file,
                             "expected 'func' after function attribute");
            Function *f = parse_func(&p, 0);
            f->section = section;
            f->is_interrupt = is_interrupt;
            prog->funcs = (Function **)xrealloc(prog->funcs,
                                                sizeof(Function *) * (size_t)(prog->nfuncs + 1));
            prog->funcs[prog->nfuncs++] = f;
        } else if (check(&p, TK_STRUCT)) {
            StructDef *d = parse_struct(&p);
            prog->structs = (StructDef **)xrealloc(prog->structs,
                                                   sizeof(StructDef *) * (size_t)(prog->nstructs + 1));
            prog->structs[prog->nstructs++] = d;
        } else if (check(&p, TK_ENUM)) {
            EnumDef *d = parse_enum(&p);
            prog->enums = (EnumDef **)xrealloc(prog->enums,
                                               sizeof(EnumDef *) * (size_t)(prog->nenums + 1));
            prog->enums[prog->nenums++] = d;
        } else if (check(&p, TK_CONST) || check(&p, TK_GLOBAL)) {
            int is_mut = check(&p, TK_GLOBAL);
            ConstDef *d = parse_const(&p, is_mut);
            prog->consts = (ConstDef **)xrealloc(prog->consts,
                                                 sizeof(ConstDef *) * (size_t)(prog->nconsts + 1));
            prog->consts[prog->nconsts++] = d;
        } else {
            fennec_error(cur(&p)->line, cur(&p)->col, p.file,
                         "expected 'func', 'struct', 'enum', 'const', 'global' or 'import' at top level");
        }
    }

    return prog;
}


