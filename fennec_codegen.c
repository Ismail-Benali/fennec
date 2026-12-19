#include "fennec.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

/* ------------------------------------------------------------------ */
/* Helpers                                                             */
/* ------------------------------------------------------------------ */

static char *fmt(const char *f, ...) {
    va_list ap, ap2;
    va_start(ap, f);
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, f, ap);
    va_end(ap);
    char *b = (char *)xmalloc((size_t)n + 1);
    vsnprintf(b, (size_t)n + 1, f, ap2);
    va_end(ap2);
    return b;
}

typedef struct {
    FILE *out;
    Program *prog;
    const char *file;
    Function *cur;
    Stmt **defers;
    int ndefers;
    Type **results;
    int nresults;
    Type **fns;
    int nfns;
    int label;
    int const_mode;
    int freestanding;
} CG;

/* ------------------------------------------------------------------ */
/* C type names                                                        */
/* ------------------------------------------------------------------ */

static char *mangle(Type *t) {
    if (!t) return xstrdup("void");
    switch (t->kind) {
        case TY_INT:    return fmt("%s%d", t->is_signed ? "i" : "u", t->bits);
        case TY_FLOAT:  return fmt("f%d", t->bits);
        case TY_BOOL:   return xstrdup("bool");
        case TY_STRING: return xstrdup("string");
        case TY_VOID:   return xstrdup("void");
        case TY_SLICE:  return fmt("slice_%s", mangle(t->elem));
        case TY_RESULT: return fmt("result_%s_%s", mangle(t->elem), mangle(t->err));
        case TY_STRUCT: return fmt("s_%s", t->name ? t->name : "x");
        case TY_ENUM:   return fmt("e_%s", t->name ? t->name : "x");
        case TY_ARRAY:  return fmt("a%d_%s", t->len, mangle(t->elem));
        case TY_PTR:    return fmt("p_%s", mangle(t->elem));
        case TY_NULL:   return xstrdup("null");
        case TY_FN: {
            char *s = fmt("fn_%s_%d", mangle(t->ret), t->nparams);
            for (int i = 0; i < t->nparams; i++) {
                char *ns = fmt("%s_%s", s, mangle(t->params[i]));
                free(s);
                s = ns;
            }
            return s;
        }
        default:        return xstrdup("x");
    }
}

static char *result_name(Type *t) {
    return fmt("F_Result_%s_%s", mangle(t->elem), mangle(t->err));
}

static char *fn_name(Type *t) {
    return fmt("F_Fn_%s", mangle(t));
}

static char *ctype(Type *t);

static char *ctype_plain(Type *t) {
    switch (t->kind) {
        case TY_INT:
            if (t->bits == 8)  return xstrdup(t->is_signed ? "int8_t" : "uint8_t");
            if (t->bits == 16) return xstrdup(t->is_signed ? "int16_t" : "uint16_t");
            if (t->bits == 32) return xstrdup(t->is_signed ? "int32_t" : "uint32_t");
            return xstrdup(t->is_signed ? "int64_t" : "uint64_t");
        case TY_FLOAT:  return xstrdup(t->bits == 32 ? "float" : "double");
        case TY_BOOL:   return xstrdup("bool");
        case TY_STRING: return xstrdup("const char *");
        case TY_VOID:   return xstrdup("void");
        case TY_STRUCT: return fmt("F_%s", t->name);
        case TY_SLICE:  return xstrdup("F_slice");
        case TY_ENUM:   return xstrdup("int32_t");
        case TY_RESULT: return result_name(t);
        case TY_ARRAY:  return xstrdup("void");
        case TY_PTR: {
            char *en;
            if (t->elem->kind == TY_STRUCT)
                en = fmt("%sstruct F_%s", t->elem->is_volatile ? "volatile " : "",
                         t->elem->name);
            else
                en = ctype(t->elem);
            char *r = fmt("%s *", en);
            free(en);
            return r;
        }
        case TY_NULL:   return xstrdup("void *");
        case TY_FN:     return fn_name(t);
    }
    return xstrdup("void");
}

static char *ctype(Type *t) {
    char *b = ctype_plain(t);
    if (t && t->is_volatile && t->kind != TY_PTR) {
        char *r = fmt("volatile %s", b);
        free(b);
        return r;
    }
    return b;
}

static char *double_literal(double d) {
    char *s = fmt("%.17g", d);
    if (!strchr(s, '.') && !strchr(s, 'e') && !strchr(s, 'E') &&
        !strchr(s, 'n') && !strchr(s, 'i')) {
        char *r = fmt("%s.0", s);
        free(s);
        return r;
    }
    return s;
}

static char *escape_c_string(const char *s) {
    size_t n = strlen(s);
    char *out = (char *)xmalloc(n * 2 + 1);
    size_t j = 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (c == '\\' || c == '"') out[j++] = '\\';
        out[j++] = c;
    }
    out[j] = '\0';
    return out;
}

static void line_directive(CG *g, int line) {
    if (line <= 0) return;
    char *f = escape_c_string(g->file);
    fprintf(g->out, "#line %d \"%s\"\n", line, f);
    free(f);
}

/* ------------------------------------------------------------------ */
/* Symbol / function lookup                                            */
/* ------------------------------------------------------------------ */

static Function *find_func(Program *p, const char *name) {
    for (int i = 0; i < p->nfuncs; i++)
        if (!strcmp(p->funcs[i]->name, name)) return p->funcs[i];
    return NULL;
}

static EnumDef *find_enum(Program *p, const char *name) {
    for (int i = 0; i < p->nenums; i++)
        if (!strcmp(p->enums[i]->name, name)) return p->enums[i];
    return NULL;
}

static char *c_func_name(const char *name) {
    if (!strcmp(name, "main")) return xstrdup("main");
    return fmt("fn_%s", name);
}

static char *enum_const(const char *type, const char *item) {
    return fmt("F_%s_%s", type, item);
}

/* Result instantiations, collected before emission so their typedefs can be
   written ahead of use. Nested Results are added first (dependency order). */
static int result_find(CG *g, Type *t) {
    for (int i = 0; i < g->nresults; i++)
        if (type_equal(g->results[i], t)) return i;
    return -1;
}

static void result_add(CG *g, Type *t) {
    if (!t || t->kind != TY_RESULT) return;
    if (result_find(g, t) >= 0) return;
    result_add(g, t->elem);
    result_add(g, t->err);
    g->results = (Type **)xrealloc(g->results,
                                   sizeof(Type *) * (size_t)(g->nresults + 1));
    g->results[g->nresults++] = t;
}

/* Function-pointer typedefs, collected the same way. A nested fn type
   (parameter or return) is emitted before the one that mentions it. */
static int fn_find(CG *g, Type *t) {
    for (int i = 0; i < g->nfns; i++)
        if (type_equal(g->fns[i], t)) return i;
    return -1;
}

static void fn_add(CG *g, Type *t);

static void fn_dep(CG *g, Type *t) {
    if (!t) return;
    if (t->kind == TY_FN) { fn_add(g, t); return; }
    if (t->kind == TY_ARRAY || t->kind == TY_SLICE || t->kind == TY_PTR)
        fn_dep(g, t->elem);
}

static void fn_add(CG *g, Type *t) {
    if (!t || t->kind != TY_FN) return;
    if (fn_find(g, t) >= 0) return;
    for (int i = 0; i < t->nparams; i++) fn_dep(g, t->params[i]);
    fn_dep(g, t->ret);
    g->fns = (Type **)xrealloc(g->fns, sizeof(Type *) * (size_t)(g->nfns + 1));
    g->fns[g->nfns++] = t;
}

/* ------------------------------------------------------------------ */
/* Expression generation                                               */
/* ------------------------------------------------------------------ */

static char *gen_expr(CG *g, Expr *e);

static char *gen_index(CG *g, Expr *e) {
    Expr *base = e->u.index.base;
    Type *bt = base->vtype;
    char *idx = gen_expr(g, e->u.index.index);

    if (bt->kind == TY_ARRAY) {
        char *b = gen_expr(g, base);
        return fmt("(%s[__fennec_index(%s, %d, %d)])", b, idx, bt->len, e->line);
    }
    if (bt->kind == TY_STRING) {
        char *b = gen_expr(g, base);
        return fmt("__fennec_str_at(%s, %s, %d)", b, idx, e->line);
    }
    if (bt->kind == TY_PTR) {
        char *b = gen_expr(g, base);
        return fmt("((__fennec_deref(%s, %d))[%s])", b, e->line, idx);
    }
    /* slice */
    char *b = gen_expr(g, base);
    char *et = ctype(bt->elem);
    return fmt("(((%s *)__fennec_slice_index(%s, %s, sizeof(%s), %d))[0])",
               et, b, idx, et, e->line);
}

static char *gen_lvalue(CG *g, Expr *e) {
    if (e->kind == EX_IDENT) {
        if (e->is_named_const) return fmt("F_%s", e->u.name);
        return xstrdup(e->u.name);
    }
    if (e->kind == EX_FIELD) {
        char *b = gen_expr(g, e->u.field.base);
        Type *bt = e->u.field.base->vtype;
        if (bt && bt->kind == TY_PTR && bt->elem->kind == TY_STRUCT)
            return fmt("(__fennec_deref(%s, %d))->%s", b, e->line, e->u.field.field);
        return fmt("(%s).%s", b, e->u.field.field);
    }
    if (e->kind == EX_INDEX) return gen_index(g, e);
    if (e->kind == EX_UNARY && e->u.un.op == TK_STAR)
        return fmt("(*%s)", gen_expr(g, e->u.un.e));
    return xstrdup("/*not-lvalue*/");
}

static char *gen_builtin(CG *g, Expr *e, int *handled) {
    const char *name = e->u.call.name;
    Expr **a = e->u.call.args;
    *handled = 1;

    if (!strcmp(name, "len")) {
        Type *at = a[0]->vtype;
        if (at->kind == TY_STRING) return fmt("((int)strlen(%s))", gen_expr(g, a[0]));
        if (at->kind == TY_ARRAY) return fmt("%d", at->len);
        return fmt("((int)(%s).len)", gen_expr(g, a[0]));
    }
    if (!strcmp(name, "abs")) return fmt("((int)fabs((double)(%s)))", gen_expr(g, a[0]));
    if (!strcmp(name, "rand")) return xstrdup("rand()");
    if (!strcmp(name, "ord")) return fmt("__fennec_ord(%s)", gen_expr(g, a[0]));
    if (!strcmp(name, "chr")) return fmt("__fennec_chr(%s)", gen_expr(g, a[0]));
    if (!strcmp(name, "hex")) return fmt("__fennec_hex(%s)", gen_expr(g, a[0]));
    if (!strcmp(name, "unhex")) return fmt("__fennec_unhex(%s)", gen_expr(g, a[0]));
    if (!strcmp(name, "b64")) return fmt("__fennec_b64(%s)", gen_expr(g, a[0]));
    if (!strcmp(name, "unb64")) return fmt("__fennec_unb64(%s)", gen_expr(g, a[0]));
    if (!strcmp(name, "read_file")) return fmt("__fennec_read_file(%s)", gen_expr(g, a[0]));
    if (!strcmp(name, "write_file"))
        return fmt("__fennec_write_file(%s, %s)", gen_expr(g, a[0]), gen_expr(g, a[1]));
    if (!strcmp(name, "set_allocator"))
        return fmt("__fennec_set_alloc(%s, %s)", gen_expr(g, a[0]), gen_expr(g, a[1]));
    if (!strcmp(name, "set_panic_hook"))
        return fmt("__fennec_set_panic(%s)", gen_expr(g, a[0]));
    if (!strcmp(name, "set_output"))
        return fmt("__fennec_set_output(%s)", gen_expr(g, a[0]));
    if (!strcmp(name, "asm"))
        return fmt("__asm__ __volatile__(%s)", gen_expr(g, a[0]));
    if (!strcmp(name, "read_bytes"))
        return fmt("__fennec_read_bytes(%s)", gen_expr(g, a[0]));
    if (!strcmp(name, "write_bytes")) {
        char *p = gen_expr(g, a[0]);
        if (a[1]->vtype && a[1]->vtype->kind == TY_ARRAY) {
            char *d = gen_expr(g, a[1]);
            return fmt("__fennec_write_bytes(%s, (F_slice){ (void *)(%s), "
                       "(int32_t)(sizeof(%s) / sizeof((%s)[0])) })", p, d, d, d);
        }
        return fmt("__fennec_write_bytes(%s, %s)", p, gen_expr(g, a[1]));
    }
    if (!strcmp(name, "arg_count")) return xstrdup("__fennec_arg_count()");
    if (!strcmp(name, "arg")) return fmt("__fennec_arg(%s)", gen_expr(g, a[0]));

    static const char *unary_math[] = {
        "sqrt","sin","cos","tan","asin","acos","atan","exp","log","log10",
        "floor","ceil","fabs", NULL };
    for (int i = 0; unary_math[i]; i++)
        if (!strcmp(name, unary_math[i]))
            return fmt("%s((double)(%s))", name, gen_expr(g, a[0]));

    static const char *binary_math[] = { "pow","atan2","fmod", NULL };
    for (int i = 0; binary_math[i]; i++)
        if (!strcmp(name, binary_math[i]))
            return fmt("%s((double)(%s), (double)(%s))", name,
                       gen_expr(g, a[0]), gen_expr(g, a[1]));

    *handled = 0;
    return NULL;
}

static const char *binop_symbol(TokenType t) {
    switch (t) {
        case TK_PLUS: return "+";
        case TK_MINUS: return "-";
        case TK_STAR: return "*";
        case TK_SLASH: return "/";
        case TK_PERCENT: return "%";
        case TK_EQ: return "==";
        case TK_NEQ: return "!=";
        case TK_LT: return "<";
        case TK_LE: return "<=";
        case TK_GT: return ">";
        case TK_GE: return ">=";
        case TK_AND: return "&&";
        case TK_OR: return "||";
        case TK_AMP: return "&";
        case TK_PIPE: return "|";
        case TK_CARET: return "^";
        case TK_SHL: return "<<";
        case TK_SHR: return ">>";
        default: return "?";
    }
}

static char *gen_array_lit(CG *g, Expr *e, int as_expr) {
    char *buf;
    if (as_expr) {
        char *et = ctype(e->vtype->elem);
        buf = fmt("(%s[%d]){", et, e->vtype->len);
    } else {
        buf = xstrdup("{");
    }
    if (e->u.arr.repeat >= 0) {
        char *item = gen_expr(g, e->u.arr.items[0]);
        if (e->u.arr.repeat > 8 && !strcmp(item, "0"))
            return fmt("%s0}", buf);
        for (int i = 0; i < e->u.arr.repeat; i++) {
            char *nb = fmt("%s%s%s", buf, i ? ", " : "", item);
            free(buf);
            buf = nb;
        }
    } else {
        for (int i = 0; i < e->u.arr.n; i++) {
            char *item = gen_expr(g, e->u.arr.items[i]);
            char *nb = fmt("%s%s%s", buf, i ? ", " : "", item);
            free(buf);
            buf = nb;
        }
    }
    char *r = fmt("%s}", buf);
    free(buf);
    return r;
}

static char *gen_expr(CG *g, Expr *e) {
    switch (e->kind) {
        case EX_INT:
            return fmt("%ld", e->u.ival);
        case EX_DOUBLE:
            return double_literal(e->u.dval);
        case EX_STRING:
            return fmt("\"%s\"", e->u.sval);
        case EX_IDENT: {
            if (e->is_fn_ref) {
                Function *ff = find_func(g->prog, e->u.name);
                if (ff) {
                    char *cn = ff->is_extern ? xstrdup(ff->name)
                                             : c_func_name(ff->name);
                    return fmt("&%s", cn);
                }
            }
            if (e->is_named_const) return fmt("F_%s", e->u.name);
            return xstrdup(e->u.name);
        }

        case EX_UNARY: {
            char *v = gen_expr(g, e->u.un.e);
            if (e->u.un.op == TK_AMP) return fmt("(&(%s))", v);
            if (e->u.un.op == TK_STAR)
                return fmt("(*__fennec_deref(%s, %d))", v, e->line);
            if (e->u.un.op == TK_TILDE) return fmt("(~(%s))", v);
            if (e->u.un.op == TK_NOT) return fmt("!(%s)", v);
            if (e->u.un.op == TK_MINUS) {
                if (!g->const_mode && e->vtype && e->vtype->kind == TY_INT &&
                    e->vtype->is_signed)
                    return fmt("__fennec_neg(%s, %s, %d)", v, ctype(e->vtype), e->line);
                return fmt("(-(%s))", v);
            }
            return fmt("(+(%s))", v);
        }

        case EX_NULL:
            return xstrdup("NULL");

        case EX_CAST: {
            char *ct = ctype(e->u.cast.type);
            char *v = gen_expr(g, e->u.cast.e);
            return fmt("((%s)(%s))", ct, v);
        }

        case EX_SIZEOF: {
            char *ct = ctype(e->u.sz.type);
            return fmt("sizeof(%s)", ct);
        }

        case EX_OFFSETOF: {
            char *ct = ctype(e->u.ofs.type);
            return fmt("offsetof(%s, %s)", ct, e->u.ofs.field);
        }

        case EX_BINARY: {
            TokenType op = e->u.bin.op;
            if (op == TK_ASSIGN) {
                char *l = gen_lvalue(g, e->u.bin.l);
                char *r = gen_expr(g, e->u.bin.r);
                return fmt("(%s = %s)", l, r);
            }
            Type *lt = e->u.bin.l->vtype;
            Type *rt = e->u.bin.r->vtype;
            char *l = gen_expr(g, e->u.bin.l);
            char *r = gen_expr(g, e->u.bin.r);

            if (lt && lt->kind == TY_STRING) {
                if (op == TK_PLUS) return fmt("__fennec_str_concat(%s, %s)", l, r);
                if (op == TK_EQ) return fmt("(strcmp(%s, %s) == 0)", l, r);
                if (op == TK_NEQ) return fmt("(strcmp(%s, %s) != 0)", l, r);
                if (op == TK_LT) return fmt("(strcmp(%s, %s) < 0)", l, r);
                if (op == TK_LE) return fmt("(strcmp(%s, %s) <= 0)", l, r);
                if (op == TK_GT) return fmt("(strcmp(%s, %s) > 0)", l, r);
                if (op == TK_GE) return fmt("(strcmp(%s, %s) >= 0)", l, r);
            }
            if (lt && rt && lt->kind == TY_INT && rt->kind == TY_INT) {
                if (op == TK_SLASH || op == TK_PERCENT) {
                    char *ct = ctype(e->vtype);
                    const char *mn = "0";
                    if (e->vtype && e->vtype->kind == TY_INT && e->vtype->is_signed) {
                        if (e->vtype->bits == 8) mn = "INT8_MIN";
                        else if (e->vtype->bits == 16) mn = "INT16_MIN";
                        else if (e->vtype->bits == 32) mn = "INT32_MIN";
                        else mn = "INT64_MIN";
                    }
                    return fmt("%s(%s, %s, %s, %s, %d)",
                               op == TK_SLASH ? "__fennec_div" : "__fennec_mod",
                               l, r, ct, mn, e->line);
                }
                if (op == TK_SHL) return fmt("__fennec_shl(%s, %s, %d)", l, r, e->line);
                if (op == TK_SHR) return fmt("__fennec_shr(%s, %s, %d)", l, r, e->line);
                if (!g->const_mode &&
                    (op == TK_PLUS || op == TK_MINUS || op == TK_STAR) &&
                    e->vtype && e->vtype->kind == TY_INT && e->vtype->is_signed) {
                    const char *mc = op == TK_PLUS ? "__fennec_add" :
                                     op == TK_MINUS ? "__fennec_sub" : "__fennec_mul";
                    return fmt("%s(%s, %s, %s, %d)", mc, l, r,
                               ctype(e->vtype), e->line);
                }
            }
            (void)rt;
            return fmt("(%s %s %s)", l, binop_symbol(op), r);
        }

        case EX_CALL: {
            if (!strcmp(e->u.call.name, "Ok") || !strcmp(e->u.call.name, "Err")) {
                if (!e->vtype || e->vtype->kind != TY_RESULT) return xstrdup("0");
                char *rn = result_name(e->vtype);
                char *v = gen_expr(g, e->u.call.args[0]);
                int ok = !strcmp(e->u.call.name, "Ok");
                Type *pl = ok ? e->vtype->elem : e->vtype->err;
                const char *acc = ok ? "val" : "err";
                if (pl->kind == TY_ARRAY)
                    return fmt("__extension__ ({ %s __fennec_r; "
                               "memset(&__fennec_r, 0, sizeof __fennec_r); "
                               "__fennec_r.ok = %d; "
                               "memcpy(__fennec_r.%s, %s, sizeof __fennec_r.%s); "
                               "__fennec_r; })",
                               rn, ok, acc, v, acc);
                return fmt("(%s){ .ok = %d, .%s = %s }", rn, ok, acc, v);
            }
            if (e->u.call.is_indirect) {
                char *buf = xstrdup("");
                for (int i = 0; i < e->u.call.nargs; i++) {
                    char *av = gen_expr(g, e->u.call.args[i]);
                    char *nb = fmt("%s%s%s", buf, i ? ", " : "", av);
                    free(buf);
                    buf = nb;
                }
                return fmt("%s(%s)", e->u.call.name, buf);
            }
            Function *f = find_func(g->prog, e->u.call.name);
            if (f) {
                char *buf = xstrdup("");
                for (int i = 0; i < e->u.call.nargs; i++) {
                    char *av = gen_expr(g, e->u.call.args[i]);
                    char *nb = fmt("%s%s%s", buf, i ? ", " : "", av);
                    free(buf);
                    buf = nb;
                }
                char *cn = f->is_extern ? xstrdup(f->name) : c_func_name(f->name);
                return fmt("%s(%s)", cn, buf);
            }
            int handled = 0;
            char *r = gen_builtin(g, e, &handled);
            if (handled) return r;
            return xstrdup("0");
        }

        case EX_TRY: {
            Expr *inner = e->u.attempt.e;
            Type *ot = inner->vtype;
            Type *ret = g->cur ? g->cur->ret : NULL;
            if (!ot || ot->kind != TY_RESULT || !ret || ret->kind != TY_RESULT)
                return xstrdup("0");
            char *tmp = result_name(ot);
            char *frt = result_name(ret);
            char *v = gen_expr(g, inner);
            if (ot->err->kind == TY_ARRAY)
                return fmt("__extension__ ({ %s __fennec_t = %s; "
                           "if (!__fennec_t.ok) { %s __fennec_e; "
                           "memset(&__fennec_e, 0, sizeof __fennec_e); "
                           "memcpy(__fennec_e.err, __fennec_t.err, sizeof __fennec_e.err); "
                           "return __fennec_e; } "
                           "__fennec_t.val; })", tmp, v, frt);
            return fmt("__extension__ ({ %s __fennec_t = %s; "
                       "if (!__fennec_t.ok) return (%s){ .ok = 0, .err = __fennec_t.err }; "
                       "__fennec_t.val; })", tmp, v, frt);
        }

        case EX_INDEX:
            return gen_index(g, e);

        case EX_SLICE_RANGE: {
            Expr *base = e->u.slice.base;
            Type *bt = base->vtype;
            char *et = ctype(bt->elem);
            char *lo = gen_expr(g, e->u.slice.lo);
            char *hi = gen_expr(g, e->u.slice.hi);
            if (bt->kind == TY_ARRAY) {
                char *b = gen_expr(g, base);
                char *mk = fmt("(F_slice){(void *)(%s), %d}", b, bt->len);
                return fmt("__fennec_slice_view(%s, %s, %s, sizeof(%s), %d)",
                           mk, lo, hi, et, e->line);
            }
            char *b = gen_expr(g, base);
            return fmt("__fennec_slice_view(%s, %s, %s, sizeof(%s), %d)",
                       b, lo, hi, et, e->line);
        }

        case EX_FIELD: {
            Expr *base = e->u.field.base;
            if (base->kind == EX_IDENT && find_enum(g->prog, base->u.name)) {
                char *c = enum_const(base->u.name, e->u.field.field);
                return c;
            }
            char *b = gen_expr(g, base);
            if (base->vtype && base->vtype->kind == TY_PTR &&
                base->vtype->elem->kind == TY_STRUCT)
                return fmt("(__fennec_deref(%s, %d))->%s", b, e->line, e->u.field.field);
            return fmt("(%s).%s", b, e->u.field.field);
        }

        case EX_ARRAY_LIT:
            return gen_array_lit(g, e, 1);

        case EX_STRUCT_LIT: {
            int has_array = 0;
            for (int i = 0; i < e->u.slit.nfields; i++)
                if (e->u.slit.fields[i].value->vtype &&
                    e->u.slit.fields[i].value->vtype->kind == TY_ARRAY)
                    has_array = 1;
            if (has_array) {
                char *buf = fmt("__extension__ ({ F_%s __fennec_s; "
                                "memset(&__fennec_s, 0, sizeof __fennec_s);",
                                e->u.slit.name);
                for (int i = 0; i < e->u.slit.nfields; i++) {
                    Expr *fv = e->u.slit.fields[i].value;
                    char *v = gen_expr(g, fv);
                    char *nb;
                    if (fv->vtype && fv->vtype->kind == TY_ARRAY)
                        nb = fmt("%s memcpy(__fennec_s.%s, %s, sizeof __fennec_s.%s);",
                                 buf, e->u.slit.fields[i].name, v,
                                 e->u.slit.fields[i].name);
                    else
                        nb = fmt("%s __fennec_s.%s = %s;", buf,
                                 e->u.slit.fields[i].name, v);
                    free(buf);
                    buf = nb;
                }
                char *r = fmt("%s __fennec_s; })", buf);
                free(buf);
                return r;
            }
            char *buf = fmt("(F_%s){", e->u.slit.name);
            for (int i = 0; i < e->u.slit.nfields; i++) {
                char *v = gen_expr(g, e->u.slit.fields[i].value);
                char *nb = fmt("%s%s.%s = %s", buf,
                               i ? ", " : "", e->u.slit.fields[i].name, v);
                free(buf);
                buf = nb;
            }
            char *r = fmt("%s}", buf);
            free(buf);
            return r;
        }
    }
    return xstrdup("0");
}

/* ------------------------------------------------------------------ */
/* Defer emission                                                      */
/* ------------------------------------------------------------------ */

static void gen_stmt(CG *g, Stmt *s);

static void emit_defers(CG *g) {
    for (int i = g->ndefers - 1; i >= 0; i--)
        gen_stmt(g, g->defers[i]);
}

/* ------------------------------------------------------------------ */
/* Statement generation                                                */
/* ------------------------------------------------------------------ */

static void emit_result_bind(CG *g, const char *indent, const char *acc,
                             Type *pt, const char *name) {
    if (pt->kind == TY_ARRAY) {
        char *et = ctype(pt->elem);
        fprintf(g->out, "%s%s %s[%d];\n", indent, et, name, pt->len);
        fprintf(g->out, "%smemcpy(%s, __fennec_m.%s, sizeof %s);\n",
                indent, name, acc, name);
    } else {
        fprintf(g->out, "%s__typeof__(__fennec_m.%s) %s = __fennec_m.%s;\n",
                indent, acc, name, acc);
    }
    fprintf(g->out, "%s(void)%s;\n", indent, name);
}

static void gen_stmt(CG *g, Stmt *s) {
    line_directive(g, s->line);

    switch (s->kind) {
        case ST_LET: {
            Type *t = s->u.let.decl;
            if (t->kind == TY_ARRAY) {
                char *et = ctype(t->elem);
                if (s->u.let.init->kind == EX_ARRAY_LIT) {
                    char *init = gen_array_lit(g, s->u.let.init, 0);
                    fprintf(g->out, "    %s %s[%d] = %s;\n",
                            et, s->u.let.name, t->len, init);
                } else {
                    char *init = gen_expr(g, s->u.let.init);
                    fprintf(g->out, "    %s %s[%d];\n", et, s->u.let.name, t->len);
                    fprintf(g->out, "    memcpy(%s, %s, sizeof %s);\n",
                            s->u.let.name, init, s->u.let.name);
                }
            } else {
                char *ct = ctype(t);
                char *init = gen_expr(g, s->u.let.init);
                fprintf(g->out, "    %s %s = %s;\n", ct, s->u.let.name, init);
            }
            break;
        }
        case ST_EXPR: {
            char *v = gen_expr(g, s->u.expr);
            fprintf(g->out, "    %s;\n", v);
            break;
        }
        case ST_PRINT: {
            char *first = gen_expr(g, s->u.print.args[0]);
            fprintf(g->out, "    printf(%s", first);
            for (int i = 1; i < s->u.print.n; i++) {
                char *v = gen_expr(g, s->u.print.args[i]);
                fprintf(g->out, ", %s", v);
            }
            fprintf(g->out, ");\n");
            break;
        }
        case ST_IF: {
            if (s->u.iff.is_let) {
                char *v = gen_expr(g, s->u.iff.let_expr);
                const char *cond = s->u.iff.let_kind == 1 ? "__fennec_m.ok" : "!__fennec_m.ok";
                const char *acc = s->u.iff.let_kind == 1 ? "val" : "err";
                fprintf(g->out, "    { __typeof__(%s) __fennec_m = %s;\n", v, v);
                fprintf(g->out, "    if (%s) {\n", cond);
                if (s->u.iff.let_bind) {
                    Type *rt = s->u.iff.let_expr->vtype;
                    Type *pt = s->u.iff.let_kind == 1 ? rt->elem : rt->err;
                    emit_result_bind(g, "        ", acc, pt, s->u.iff.let_bind);
                }
                for (int i = 0; i < s->u.iff.then_n; i++) gen_stmt(g, s->u.iff.then_body[i]);
                fprintf(g->out, "    }");
                if (s->u.iff.else_n) {
                    fprintf(g->out, " else {\n");
                    for (int i = 0; i < s->u.iff.else_n; i++) gen_stmt(g, s->u.iff.else_body[i]);
                    fprintf(g->out, "    }");
                }
                fprintf(g->out, "\n    }\n");
                break;
            }
            char *cond = gen_expr(g, s->u.iff.cond);
            fprintf(g->out, "    if (%s) {\n", cond);
            for (int i = 0; i < s->u.iff.then_n; i++) gen_stmt(g, s->u.iff.then_body[i]);
            fprintf(g->out, "    }");
            if (s->u.iff.else_n) {
                fprintf(g->out, " else {\n");
                for (int i = 0; i < s->u.iff.else_n; i++) gen_stmt(g, s->u.iff.else_body[i]);
                fprintf(g->out, "    }");
            }
            fprintf(g->out, "\n");
            break;
        }
        case ST_WHILE: {
            if (s->u.wh.is_let) {
                char *v = gen_expr(g, s->u.wh.let_expr);
                const char *stop = s->u.wh.let_kind == 1 ? "!__fennec_m.ok" : "__fennec_m.ok";
                const char *acc = s->u.wh.let_kind == 1 ? "val" : "err";
                fprintf(g->out, "    for (;;) {\n");
                fprintf(g->out, "        __typeof__(%s) __fennec_m = %s;\n", v, v);
                fprintf(g->out, "        if (%s) break;\n", stop);
                fprintf(g->out, "        {\n");
                if (s->u.wh.let_bind) {
                    Type *rt = s->u.wh.let_expr->vtype;
                    Type *pt = s->u.wh.let_kind == 1 ? rt->elem : rt->err;
                    emit_result_bind(g, "            ", acc, pt, s->u.wh.let_bind);
                }
                for (int i = 0; i < s->u.wh.n; i++) gen_stmt(g, s->u.wh.body[i]);
                fprintf(g->out, "        }\n    }\n");
                break;
            }
            char *cond = gen_expr(g, s->u.wh.cond);
            fprintf(g->out, "    while (%s) {\n", cond);
            for (int i = 0; i < s->u.wh.n; i++) gen_stmt(g, s->u.wh.body[i]);
            fprintf(g->out, "    }\n");
            break;
        }
        case ST_FOR: {
            if (s->u.fr.is_range) {
                char *from = gen_expr(g, s->u.fr.from);
                char *to = gen_expr(g, s->u.fr.to);
                fprintf(g->out, "    for (int32_t %s = %s; %s < %s; %s++) {\n",
                        s->u.fr.var, from, s->u.fr.var, to, s->u.fr.var);
                for (int i = 0; i < s->u.fr.n; i++) gen_stmt(g, s->u.fr.body[i]);
                fprintf(g->out, "    }\n");
                break;
            }
            char *coll = gen_expr(g, s->u.fr.coll);
            char *et = ctype(s->u.fr.elem);
            if (s->u.fr.coll_is_slice)
                fprintf(g->out, "    { F_slice __fennec_it = %s;\n", coll);
            else
                fprintf(g->out,
                        "    { F_slice __fennec_it = { (void *)(%s), "
                        "(int32_t)(sizeof(%s) / sizeof((%s)[0])) };\n",
                        coll, coll, coll);
            fprintf(g->out,
                    "    for (int32_t __fennec_i = 0; __fennec_i < __fennec_it.len; "
                    "__fennec_i++) {\n");
            fprintf(g->out, "        %s %s = ((%s *)__fennec_it.data)[__fennec_i];\n",
                    et, s->u.fr.var, et);
            fprintf(g->out, "        (void)%s;\n", s->u.fr.var);
            for (int i = 0; i < s->u.fr.n; i++) gen_stmt(g, s->u.fr.body[i]);
            fprintf(g->out, "    }\n    }\n");
            break;
        }
        case ST_RETURN: {
            if (s->u.ret) {
                char *v = gen_expr(g, s->u.ret);
                if (g->ndefers) {
                    char *rt = ctype(g->cur->ret ? g->cur->ret : type_int(32, 1));
                    fprintf(g->out, "    { %s __fennec_ret = %s;\n", rt, v);
                    emit_defers(g);
                    fprintf(g->out, "    return __fennec_ret; }\n");
                } else {
                    fprintf(g->out, "    return %s;\n", v);
                }
            } else {
                emit_defers(g);
                fprintf(g->out, "    return;\n");
            }
            break;
        }
        case ST_DEFER:
            /* handled through the deferred list */
            break;

        case ST_MATCH: {
            char *subj = gen_expr(g, s->u.match.subject);
            int any_nonwild = 0;
            for (int i = 0; i < s->u.match.narms; i++)
                if (!s->u.match.arms[i].is_wild) any_nonwild = 1;

            if (s->u.match.is_result) {
                if (!any_nonwild) {
                    for (int i = 0; i < s->u.match.narms; i++) {
                        MatchArm *arm = &s->u.match.arms[i];
                        if (arm->guard) {
                            char *gv = gen_expr(g, arm->guard);
                            fprintf(g->out, "    if (%s) {\n", gv);
                        } else {
                            fprintf(g->out, "    {\n");
                        }
                        for (int j = 0; j < arm->nbody; j++) gen_stmt(g, arm->body[j]);
                        fprintf(g->out, "    }\n");
                    }
                    break;
                }
                int lbl = g->label++;
                fprintf(g->out, "    { __typeof__(%s) __fennec_m = %s;\n", subj, subj);
                for (int i = 0; i < s->u.match.narms; i++) {
                    MatchArm *arm = &s->u.match.arms[i];
                    if (arm->is_wild) {
                        if (arm->guard) {
                            char *gv = gen_expr(g, arm->guard);
                            fprintf(g->out, "    if (%s) {\n", gv);
                        } else {
                            fprintf(g->out, "    {\n");
                        }
                        for (int j = 0; j < arm->nbody; j++) gen_stmt(g, arm->body[j]);
                        fprintf(g->out, "    }\n");
                        continue;
                    }
                    const char *cond = arm->result_kind == 1
                                           ? "__fennec_m.ok"
                                           : "!__fennec_m.ok";
                    const char *acc = arm->result_kind == 1 ? "val" : "err";
                    fprintf(g->out, "    if (%s) {\n", cond);
                    if (arm->bind) {
                        Type *rt = s->u.match.subject->vtype;
                        Type *pt = arm->result_kind == 1 ? rt->elem : rt->err;
                        emit_result_bind(g, "        ", acc, pt, arm->bind);
                    }
                    if (arm->guard) {
                        char *gv = gen_expr(g, arm->guard);
                        fprintf(g->out, "        if (%s) {\n", gv);
                        for (int j = 0; j < arm->nbody; j++) gen_stmt(g, arm->body[j]);
                        fprintf(g->out, "        goto __fennec_mend_%d;\n", lbl);
                        fprintf(g->out, "        }\n");
                    } else {
                        for (int j = 0; j < arm->nbody; j++) gen_stmt(g, arm->body[j]);
                        fprintf(g->out, "        goto __fennec_mend_%d;\n", lbl);
                    }
                    fprintf(g->out, "    }\n");
                }
                fprintf(g->out, "    __fennec_mend_%d: ;\n", lbl);
                fprintf(g->out, "    }\n");
                break;
            }

            int has_guard = 0;
            for (int i = 0; i < s->u.match.narms; i++)
                if (s->u.match.arms[i].guard || s->u.match.arms[i].has_range)
                    has_guard = 1;

            if (has_guard) {
                if (!any_nonwild) {
                    for (int i = 0; i < s->u.match.narms; i++) {
                        MatchArm *arm = &s->u.match.arms[i];
                        if (arm->guard) {
                            char *gv = gen_expr(g, arm->guard);
                            fprintf(g->out, "    if (%s) {\n", gv);
                        } else {
                            fprintf(g->out, "    {\n");
                        }
                        for (int j = 0; j < arm->nbody; j++) gen_stmt(g, arm->body[j]);
                        fprintf(g->out, "    }\n");
                    }
                    break;
                }
                int lbl = g->label++;
                fprintf(g->out, "    { __typeof__(%s) __fennec_s = %s;\n", subj, subj);
                for (int i = 0; i < s->u.match.narms; i++) {
                    MatchArm *arm = &s->u.match.arms[i];
                    if (arm->is_wild) {
                        if (arm->guard) {
                            char *gv = gen_expr(g, arm->guard);
                            fprintf(g->out, "    if (%s) {\n", gv);
                        } else {
                            fprintf(g->out, "    {\n");
                        }
                        for (int j = 0; j < arm->nbody; j++) gen_stmt(g, arm->body[j]);
                        fprintf(g->out, "    goto __fennec_mend_%d;\n", lbl);
                        fprintf(g->out, "    }\n");
                        continue;
                    }
                    char *cond;
                    long lo = arm->is_negative ? -arm->ival : arm->ival;
                    if (arm->has_range)
                        cond = fmt("(__fennec_s >= %ld && __fennec_s %s %ld)",
                                   lo, arm->range_inclusive ? "<=" : "<", arm->hi);
                    else {
                        char *cv = arm->enum_type
                                       ? enum_const(arm->enum_type, arm->enum_item)
                                       : fmt("%ld", lo);
                        cond = fmt("__fennec_s == %s", cv);
                    }
                    if (arm->guard) {
                        char *gv = gen_expr(g, arm->guard);
                        fprintf(g->out, "    if (%s && (%s)) {\n", cond, gv);
                    } else {
                        fprintf(g->out, "    if (%s) {\n", cond);
                    }
                    for (int j = 0; j < arm->nbody; j++) gen_stmt(g, arm->body[j]);
                    fprintf(g->out, "    goto __fennec_mend_%d;\n", lbl);
                    fprintf(g->out, "    }\n");
                }
                fprintf(g->out, "    __fennec_mend_%d: ;\n", lbl);
                fprintf(g->out, "    }\n");
                break;
            }

            fprintf(g->out, "    switch (%s) {\n", subj);
            for (int i = 0; i < s->u.match.narms; i++) {
                MatchArm *arm = &s->u.match.arms[i];
                if (arm->is_wild) {
                    fprintf(g->out, "    default:\n");
                } else if (arm->enum_type) {
                    char *c = enum_const(arm->enum_type, arm->enum_item);
                    fprintf(g->out, "    case %s:\n", c);
                } else {
                    long v = arm->is_negative ? -arm->ival : arm->ival;
                    fprintf(g->out, "    case %ld:\n", v);
                }
                for (int j = 0; j < arm->nbody; j++) gen_stmt(g, arm->body[j]);
                fprintf(g->out, "        break;\n");
            }
            fprintf(g->out, "    }\n");
            break;
        }

        case ST_UNSAFE:
            fprintf(g->out, "    {\n");
            for (int i = 0; i < s->u.unsafe_blk.n; i++)
                gen_stmt(g, s->u.unsafe_blk.body[i]);
            fprintf(g->out, "    }\n");
            break;

        case ST_SWITCH: {
            char *cv = gen_expr(g, s->u.sw.cond);
            fprintf(g->out, "    switch (%s) {\n", cv);
            for (int i = 0; i < s->u.sw.ncases; i++) {
                SwitchCase *sc = &s->u.sw.cases[i];
                if (sc->value) {
                    int cm = g->const_mode;
                    g->const_mode = 1;
                    char *v = gen_expr(g, sc->value);
                    g->const_mode = cm;
                    fprintf(g->out, "    case %s: {\n", v);
                } else {
                    fprintf(g->out, "    default: {\n");
                }
                for (int j = 0; j < sc->nbody; j++) gen_stmt(g, sc->body[j]);
                fprintf(g->out, "    } break;\n");
            }
            fprintf(g->out, "    }\n");
            break;
        }
        case ST_BREAK:
            fprintf(g->out, "    break;\n");
            break;
        case ST_CONTINUE:
            fprintf(g->out, "    continue;\n");
            break;
    }
}

/* ------------------------------------------------------------------ */
/* Runtime                                                             */
/* ------------------------------------------------------------------ */

static void gen_runtime_freestanding(FILE *out) {
    fputs(
"/* --- Fennec freestanding runtime (no libc) --- */\n"
"#define strlen __fennec_strlen\n"
"#define strcmp __fennec_strcmp\n"
"#define strncmp __fennec_strncmp\n"
"#define memcpy __fennec_memcpy\n"
"#define memmove __fennec_memmove\n"
"#define memset __fennec_memset\n"
"#define memcmp __fennec_memcmp\n"
"#define printf __fennec_printf\n"
"static size_t __fennec_strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }\n"
"static int __fennec_strcmp(const char *a, const char *b) {\n"
"    while (*a && *a == *b) { a++; b++; }\n"
"    return (int)(unsigned char)*a - (int)(unsigned char)*b;\n"
"}\n"
"static int __fennec_strncmp(const char *a, const char *b, size_t n) {\n"
"    while (n && *a && *a == *b) { a++; b++; n--; }\n"
"    if (!n) return 0;\n"
"    return (int)(unsigned char)*a - (int)(unsigned char)*b;\n"
"}\n"
"static void *__fennec_memcpy(void *d, const void *s, size_t n) {\n"
"    unsigned char *dd = (unsigned char *)d; const unsigned char *ss = (const unsigned char *)s;\n"
"    for (size_t i = 0; i < n; i++) dd[i] = ss[i];\n"
"    return d;\n"
"}\n"
"static void *__fennec_memmove(void *d, const void *s, size_t n) {\n"
"    unsigned char *dd = (unsigned char *)d; const unsigned char *ss = (const unsigned char *)s;\n"
"    if (dd < ss) { for (size_t i = 0; i < n; i++) dd[i] = ss[i]; }\n"
"    else { for (size_t i = n; i > 0; i--) dd[i - 1] = ss[i - 1]; }\n"
"    return d;\n"
"}\n"
"static void *__fennec_memset(void *d, int c, size_t n) {\n"
"    unsigned char *dd = (unsigned char *)d;\n"
"    for (size_t i = 0; i < n; i++) dd[i] = (unsigned char)c;\n"
"    return d;\n"
"}\n"
"static int __fennec_memcmp(const void *a, const void *b, size_t n) {\n"
"    const unsigned char *x = (const unsigned char *)a, *y = (const unsigned char *)b;\n"
"    for (size_t i = 0; i < n; i++) { if (x[i] != y[i]) return (int)x[i] - (int)y[i]; }\n"
"    return 0;\n"
"}\n"
"static void *(*__fennec_alloc_raw)(uint64_t) = 0;\n"
"static void (*__fennec_free_raw)(void *) = 0;\n"
"static void (*__fennec_panic_fn)(const char *, int32_t) = 0;\n"
"static void (*__fennec_out_fn)(const char *) = 0;\n"
"static void __fennec_set_alloc(void *(*a)(uint64_t), void (*d)(void *)) {\n"
"    __fennec_alloc_raw = a; __fennec_free_raw = d;\n"
"}\n"
"static void __fennec_set_panic(void (*h)(const char *, int32_t)) { __fennec_panic_fn = h; }\n"
"static void __fennec_set_output(void (*h)(const char *)) { __fennec_out_fn = h; }\n"
"static char __fennec_outbuf[256];\n"
"static int __fennec_outn = 0;\n"
"static void __fennec_out_flush(void) {\n"
"    if (__fennec_outn && __fennec_out_fn) {\n"
"        __fennec_outbuf[__fennec_outn] = 0;\n"
"        __fennec_out_fn(__fennec_outbuf);\n"
"    }\n"
"    __fennec_outn = 0;\n"
"}\n"
"static void __fennec_out_char(char c) {\n"
"    if (__fennec_outn >= 255) __fennec_out_flush();\n"
"    __fennec_outbuf[__fennec_outn++] = c;\n"
"}\n"
"static void __fennec_out_str(const char *s) { while (*s) __fennec_out_char(*s++); }\n"
"static void __fennec_out_uint(unsigned long long u, unsigned base, int upper) {\n"
"    const char *digits = upper ? \"0123456789ABCDEF\" : \"0123456789abcdef\";\n"
"    char d[24]; int dn = 0;\n"
"    if (!u) d[dn++] = '0';\n"
"    while (u) { d[dn++] = digits[u % base]; u /= base; }\n"
"    while (dn > 0) __fennec_out_char(d[--dn]);\n"
"}\n"
"static void __fennec_printf(const char *fmt, ...) {\n"
"    va_list ap; va_start(ap, fmt);\n"
"    const char *p = fmt;\n"
"    while (*p) {\n"
"        if (*p != '%') { __fennec_out_char(*p++); continue; }\n"
"        p++;\n"
"        if (*p == '%') { __fennec_out_char('%'); p++; continue; }\n"
"        int lng = 0;\n"
"        while (*p == 'l') { lng++; p++; }\n"
"        if (*p == 'z') { lng = 2; p++; }\n"
"        char sp = *p ? *p++ : 0;\n"
"        if (sp == 'd' || sp == 'i') {\n"
"            long long v = lng >= 2 ? va_arg(ap, long long) : (long long)va_arg(ap, int);\n"
"            unsigned long long u;\n"
"            if (v < 0) { __fennec_out_char('-'); u = (unsigned long long)(-(v + 1)) + 1ULL; }\n"
"            else u = (unsigned long long)v;\n"
"            __fennec_out_uint(u, 10, 0);\n"
"        } else if (sp == 'u' || sp == 'x' || sp == 'X' || sp == 'o') {\n"
"            unsigned long long u = lng >= 2 ? va_arg(ap, unsigned long long)\n"
"                                            : (unsigned long long)va_arg(ap, unsigned int);\n"
"            __fennec_out_uint(u, sp == 'o' ? 8 : (sp == 'u' ? 10 : 16), sp == 'X');\n"
"        } else if (sp == 's') {\n"
"            const char *s = va_arg(ap, const char *);\n"
"            if (!s) s = \"(null)\";\n"
"            __fennec_out_str(s);\n"
"        } else if (sp == 'c') {\n"
"            __fennec_out_char((char)va_arg(ap, int));\n"
"        } else if (sp == 'p') {\n"
"            unsigned long long u = (unsigned long long)(uintptr_t)va_arg(ap, void *);\n"
"            __fennec_out_str(\"0x\"); __fennec_out_uint(u, 16, 0);\n"
"        } else if (sp == 'f' || sp == 'e' || sp == 'g' || sp == 'a') {\n"
"            double v = va_arg(ap, double);\n"
"            if (v < 0) { __fennec_out_char('-'); v = -v; }\n"
"            unsigned long long ip = (unsigned long long)v;\n"
"            __fennec_out_uint(ip, 10, 0); __fennec_out_char('.');\n"
"            double fr = v - (double)ip;\n"
"            for (int i = 0; i < 6; i++) { fr *= 10.0; int dg = (int)fr; __fennec_out_char((char)('0' + dg)); fr -= dg; }\n"
"        } else if (sp) {\n"
"            __fennec_out_char('%'); __fennec_out_char(sp);\n"
"        }\n"
"    }\n"
"    __fennec_out_flush(); va_end(ap);\n"
"}\n"
"__attribute__((noreturn)) static void __fennec_panic(const char *msg, int line) {\n"
"    if (__fennec_panic_fn) __fennec_panic_fn(msg, (int32_t)line);\n"
"    for (;;) { }\n"
"    __builtin_unreachable();\n"
"}\n"
"static void __fennec_runtime_error(const char *msg, int line) {\n"
"    __fennec_panic(msg, line);\n"
"}\n"
"typedef struct __fennec_mem_node { void *ptr; struct __fennec_mem_node *next; } __fennec_mem_node;\n"
"static __fennec_mem_node *__fennec_mem_head = 0;\n"
"static void *__fennec_raw_alloc(size_t n) {\n"
"    if (!__fennec_alloc_raw) __fennec_panic(\"no allocator\", 0);\n"
"    return __fennec_alloc_raw((uint64_t)n);\n"
"}\n"
"static void __fennec_raw_free(void *p) {\n"
"    if (p && __fennec_free_raw) __fennec_free_raw(p);\n"
"}\n"
"static void __fennec_mem_release(void) {\n"
"    __fennec_mem_node *n = __fennec_mem_head;\n"
"    while (n) { __fennec_mem_node *next = n->next; __fennec_raw_free(n->ptr); __fennec_raw_free(n); n = next; }\n"
"    __fennec_mem_head = 0;\n"
"}\n"
"static void *__fennec_alloc(size_t n) {\n"
"    if (n == 0) n = 1;\n"
"    void *p = __fennec_raw_alloc(n);\n"
"    if (!p) __fennec_panic(\"out of memory\", 0);\n"
"    __fennec_mem_node *node = (__fennec_mem_node *)__fennec_raw_alloc(sizeof(__fennec_mem_node));\n"
"    if (!node) __fennec_panic(\"out of memory\", 0);\n"
"    node->ptr = p; node->next = __fennec_mem_head; __fennec_mem_head = node;\n"
"    return p;\n"
"}\n"
"static char *__fennec_str_concat(const char *a, const char *b) {\n"
"    size_t la = strlen(a), lb = strlen(b);\n"
"    char *r = (char *)__fennec_alloc(la + lb + 1);\n"
"    memcpy(r, a, la); memcpy(r + la, b, lb + 1);\n"
"    return r;\n"
"}\n"
"static int __fennec_argc = 0;\n"
"static char **__fennec_argv = 0;\n"
"static void __fennec_set_args(int c, char **v) { __fennec_argc = c; __fennec_argv = v; }\n"
"static int __fennec_arg_count(void) { return __fennec_argc; }\n"
"static const char *__fennec_arg(int i) {\n"
"    if (i < 0 || i >= __fennec_argc) return \"\";\n"
"    return __fennec_argv[i];\n"
"}\n"
"static char *__fennec_read_file(const char *path) { (void)path; return (char *)\"\"; }\n"
"static bool __fennec_write_file(const char *path, const char *data) { (void)path; (void)data; return false; }\n"
"static F_slice __fennec_read_bytes(const char *path) { (void)path; F_slice s; s.data = 0; s.len = 0; return s; }\n"
"static bool __fennec_write_bytes(const char *path, F_slice data) { (void)path; (void)data; return false; }\n"
"#define __fennec_deref(p, ln) __extension__ ({ __typeof__(p) __fp = (p); \\\n"
"    if (!__fp) __fennec_runtime_error(\"null pointer dereference\", ln); __fp; })\n"
"#define __fennec_str_at(s, i, ln) __extension__ ({ const char *__fs = (s); \\\n"
"    int32_t __fi = (int32_t)(i); \\\n"
"    if (!__fs) __fennec_runtime_error(\"null string\", ln); \\\n"
"    if (__fi < 0 || (size_t)__fi >= strlen(__fs)) \\\n"
"        __fennec_runtime_error(\"string index out of bounds\", ln); \\\n"
"    (uint8_t)(unsigned char)__fs[__fi]; })\n"
"#define __fennec_div(a, b, T, MINV, ln) __extension__ ({ T __fa = (T)(a); T __fb = (T)(b); \\\n"
"    if (__fb == 0) __fennec_runtime_error(\"division by zero\", ln); \\\n"
"    if ((MINV) < 0 && __fb == (T)-1 && __fa == (T)(MINV)) \\\n"
"        __fennec_runtime_error(\"integer overflow\", ln); \\\n"
"    (T)(__fa / __fb); })\n"
"#define __fennec_mod(a, b, T, MINV, ln) __extension__ ({ T __fa = (T)(a); T __fb = (T)(b); \\\n"
"    if (__fb == 0) __fennec_runtime_error(\"division by zero\", ln); \\\n"
"    if ((MINV) < 0 && __fb == (T)-1 && __fa == (T)(MINV)) \\\n"
"        __fennec_runtime_error(\"integer overflow\", ln); \\\n"
"    (T)(__fa % __fb); })\n"
"#define __fennec_add(a, b, T, ln) __extension__ ({ T __fr; \\\n"
"    if (__builtin_add_overflow((a), (b), &__fr)) \\\n"
"        __fennec_runtime_error(\"integer overflow\", ln); __fr; })\n"
"#define __fennec_sub(a, b, T, ln) __extension__ ({ T __fr; \\\n"
"    if (__builtin_sub_overflow((a), (b), &__fr)) \\\n"
"        __fennec_runtime_error(\"integer overflow\", ln); __fr; })\n"
"#define __fennec_mul(a, b, T, ln) __extension__ ({ T __fr; \\\n"
"    if (__builtin_mul_overflow((a), (b), &__fr)) \\\n"
"        __fennec_runtime_error(\"integer overflow\", ln); __fr; })\n"
"#define __fennec_neg(a, T, ln) __extension__ ({ T __fr; \\\n"
"    if (__builtin_sub_overflow((T)0, (a), &__fr)) \\\n"
"        __fennec_runtime_error(\"integer overflow\", ln); __fr; })\n"
"#define __fennec_shl(a, b, ln) __extension__ ({ __typeof__(a) __fa = (a); __typeof__(b) __fb = (b); \\\n"
"    if (__fb < 0 || (unsigned long long)__fb >= sizeof(__fa) * 8ULL) \\\n"
"        __fennec_runtime_error(\"shift out of range\", ln); __fa << __fb; })\n"
"#define __fennec_shr(a, b, ln) __extension__ ({ __typeof__(a) __fa = (a); __typeof__(b) __fb = (b); \\\n"
"    if (__fb < 0 || (unsigned long long)__fb >= sizeof(__fa) * 8ULL) \\\n"
"        __fennec_runtime_error(\"shift out of range\", ln); __fa >> __fb; })\n"
"static int32_t __fennec_index(int32_t i, int32_t len, int line) {\n"
"    if (i < 0 || i >= len) __fennec_runtime_error(\"index out of bounds\", line);\n"
"    return i;\n"
"}\n"
"static void *__fennec_slice_index(F_slice s, int32_t i, size_t esz, int line) {\n"
"    if (i < 0 || i >= s.len) __fennec_runtime_error(\"index out of bounds\", line);\n"
"    return (char *)s.data + (size_t)i * esz;\n"
"}\n"
"static F_slice __fennec_slice_view(F_slice s, int32_t lo, int32_t hi, size_t esz, int line) {\n"
"    if (lo < 0 || hi < lo || hi > s.len) __fennec_runtime_error(\"bad slice\", line);\n"
"    F_slice r; r.data = (char *)s.data + (size_t)lo * esz; r.len = hi - lo;\n"
"    return r;\n"
"}\n"
"static int32_t __fennec_ord(const char *s) { return (int32_t)(unsigned char)s[0]; }\n"
"static char *__fennec_chr(int32_t c) {\n"
"    char *r = (char *)__fennec_alloc(2); r[0] = (char)c; r[1] = 0; return r;\n"
"}\n"
"static char *__fennec_hex(const char *s) {\n"
"    static const char d[] = \"0123456789abcdef\";\n"
"    size_t n = strlen(s), i; char *r = (char *)__fennec_alloc(n * 2 + 1);\n"
"    for (i = 0; i < n; i++) { unsigned char c = (unsigned char)s[i]; r[i*2] = d[c >> 4]; r[i*2+1] = d[c & 15]; }\n"
"    r[n*2] = 0; return r;\n"
"}\n"
"static int __fennec_hexval(char c) {\n"
"    if (c >= '0' && c <= '9') return c - '0';\n"
"    if (c >= 'a' && c <= 'f') return c - 'a' + 10;\n"
"    if (c >= 'A' && c <= 'F') return c - 'A' + 10;\n"
"    return 0;\n"
"}\n"
"static char *__fennec_unhex(const char *s) {\n"
"    size_t n = strlen(s), i, j = 0; char *r = (char *)__fennec_alloc(n / 2 + 1);\n"
"    for (i = 0; i + 1 < n; i += 2) r[j++] = (char)((__fennec_hexval(s[i]) << 4) | __fennec_hexval(s[i+1]));\n"
"    r[j] = 0; return r;\n"
"}\n"
"static const char __fennec_b64tab[] = \"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/\";\n"
"static char *__fennec_b64(const char *s) {\n"
"    size_t n = strlen(s), i = 0, j = 0; char *r = (char *)__fennec_alloc(4 * ((n + 2) / 3) + 1);\n"
"    while (i < n) {\n"
"        size_t rem = n - i; unsigned b0 = (unsigned char)s[i];\n"
"        unsigned b1 = rem > 1 ? (unsigned char)s[i+1] : 0;\n"
"        unsigned b2 = rem > 2 ? (unsigned char)s[i+2] : 0;\n"
"        r[j++] = __fennec_b64tab[(b0 >> 2) & 63];\n"
"        r[j++] = __fennec_b64tab[((b0 & 3) << 4) | (b1 >> 4)];\n"
"        r[j++] = rem > 1 ? __fennec_b64tab[((b1 & 15) << 2) | (b2 >> 6)] : '=';\n"
"        r[j++] = rem > 2 ? __fennec_b64tab[b2 & 63] : '=';\n"
"        i += 3;\n"
"    }\n"
"    r[j] = 0; return r;\n"
"}\n"
"static int __fennec_b64val(char c) {\n"
"    if (c >= 'A' && c <= 'Z') return c - 'A';\n"
"    if (c >= 'a' && c <= 'z') return c - 'a' + 26;\n"
"    if (c >= '0' && c <= '9') return c - '0' + 52;\n"
"    if (c == '+') return 62;\n"
"    if (c == '/') return 63;\n"
"    return -1;\n"
"}\n"
"static char *__fennec_unb64(const char *s) {\n"
"    size_t n = strlen(s), i, j = 0; char *r = (char *)__fennec_alloc(n / 4 * 3 + 3);\n"
"    int q[4], qn = 0;\n"
"    for (i = 0; i < n; i++) {\n"
"        char c = s[i];\n"
"        if (c == '=') break;\n"
"        int v = __fennec_b64val(c); if (v < 0) continue;\n"
"        q[qn++] = v;\n"
"        if (qn == 4) {\n"
"            r[j++] = (char)((q[0] << 2) | (q[1] >> 4));\n"
"            r[j++] = (char)(((q[1] & 15) << 4) | (q[2] >> 2));\n"
"            r[j++] = (char)(((q[2] & 3) << 6) | q[3]);\n"
"            qn = 0;\n"
"        }\n"
"    }\n"
"    if (qn == 2) r[j++] = (char)((q[0] << 2) | (q[1] >> 4));\n"
"    else if (qn == 3) { r[j++] = (char)((q[0] << 2) | (q[1] >> 4)); r[j++] = (char)(((q[1] & 15) << 4) | (q[2] >> 2)); }\n"
"    r[j] = 0; return r;\n"
"}\n"
"static void __fennec_runtime_init(void) {\n"
"    (void)__fennec_set_alloc; (void)__fennec_set_panic; (void)__fennec_set_output;\n"
"    (void)__fennec_strlen; (void)__fennec_strcmp; (void)__fennec_strncmp;\n"
"    (void)__fennec_memcpy; (void)__fennec_memmove; (void)__fennec_memset; (void)__fennec_memcmp;\n"
"    (void)__fennec_alloc; (void)__fennec_str_concat; (void)__fennec_index;\n"
"    (void)__fennec_slice_index; (void)__fennec_slice_view; (void)__fennec_ord;\n"
"    (void)__fennec_chr; (void)__fennec_hex; (void)__fennec_unhex;\n"
"    (void)__fennec_b64; (void)__fennec_unb64; (void)__fennec_runtime_error;\n"
"    (void)__fennec_set_args; (void)__fennec_arg_count; (void)__fennec_arg;\n"
"    (void)__fennec_read_file; (void)__fennec_write_file;\n"
"    (void)__fennec_read_bytes; (void)__fennec_write_bytes;\n"
"    (void)__fennec_mem_release; (void)__fennec_printf;\n"
"}\n\n", out);
}

static void gen_runtime(FILE *out) {
    fputs(
"/* --- Fennec runtime --- */\n"
"typedef struct __fennec_mem_node { void *ptr; struct __fennec_mem_node *next; } __fennec_mem_node;\n"
"static __fennec_mem_node *__fennec_mem_head = 0;\n"
"static void *(*__fennec_alloc_raw)(uint64_t) = 0;\n"
"static void (*__fennec_free_raw)(void *) = 0;\n"
"static void (*__fennec_panic_fn)(const char *, int32_t) = 0;\n"
"static void __fennec_set_alloc(void *(*a)(uint64_t), void (*d)(void *)) {\n"
"    __fennec_alloc_raw = a; __fennec_free_raw = d;\n"
"}\n"
"static void __fennec_set_panic(void (*h)(const char *, int32_t)) { __fennec_panic_fn = h; }\n"
"static void __fennec_set_output(void (*h)(const char *)) { (void)h; }\n"
"static void *__fennec_raw_alloc(size_t n) {\n"
"    return __fennec_alloc_raw ? __fennec_alloc_raw((uint64_t)n) : malloc(n);\n"
"}\n"
"static void __fennec_raw_free(void *p) {\n"
"    if (!p) return;\n"
"    if (__fennec_free_raw) __fennec_free_raw(p); else free(p);\n"
"}\n"
"static void __fennec_mem_release(void) {\n"
"    __fennec_mem_node *n = __fennec_mem_head;\n"
"    while (n) { __fennec_mem_node *next = n->next; __fennec_raw_free(n->ptr); __fennec_raw_free(n); n = next; }\n"
"    __fennec_mem_head = 0;\n"
"}\n"
"static void *__fennec_alloc(size_t n) {\n"
"    if (n == 0) n = 1;\n"
"    void *p = __fennec_raw_alloc(n);\n"
"    if (!p) { fprintf(stderr, \"fennec: out of memory\\n\"); exit(1); }\n"
"    __fennec_mem_node *node = (__fennec_mem_node *)__fennec_raw_alloc(sizeof(__fennec_mem_node));\n"
"    if (!node) { fprintf(stderr, \"fennec: out of memory\\n\"); exit(1); }\n"
"    node->ptr = p; node->next = __fennec_mem_head; __fennec_mem_head = node;\n"
"    return p;\n"
"}\n"
"static char *__fennec_str_concat(const char *a, const char *b) {\n"
"    size_t la = strlen(a), lb = strlen(b);\n"
"    char *r = (char *)__fennec_alloc(la + lb + 1);\n"
"    memcpy(r, a, la); memcpy(r + la, b, lb + 1);\n"
"    return r;\n"
"}\n"
"static int __fennec_argc = 0;\n"
"static char **__fennec_argv = NULL;\n"
"static void __fennec_set_args(int c, char **v) { __fennec_argc = c; __fennec_argv = v; }\n"
"static int __fennec_arg_count(void) { return __fennec_argc; }\n"
"static const char *__fennec_arg(int i) {\n"
"    if (i < 0 || i >= __fennec_argc) return \"\";\n"
"    return __fennec_argv[i];\n"
"}\n"
"static char *__fennec_read_file(const char *path) {\n"
"    FILE *f = fopen(path, \"rb\");\n"
"    if (!f) { char *e = (char *)__fennec_alloc(1); e[0] = 0; return e; }\n"
"    size_t cap = 4096, len = 0;\n"
"    char *buf = (char *)malloc(cap);\n"
"    if (!buf) { fclose(f); exit(1); }\n"
"    for (;;) {\n"
"        if (len + 2048 >= cap) { cap *= 2; buf = (char *)realloc(buf, cap); if (!buf) exit(1); }\n"
"        size_t got = fread(buf + len, 1, 2048, f);\n"
"        len += got;\n"
"        if (got < 2048) break;\n"
"    }\n"
"    fclose(f);\n"
"    char *out = (char *)__fennec_alloc(len + 1);\n"
"    memcpy(out, buf, len); out[len] = 0;\n"
"    free(buf);\n"
"    return out;\n"
"}\n"
"static bool __fennec_write_file(const char *path, const char *data) {\n"
"    FILE *f = fopen(path, \"wb\");\n"
"    if (!f) return false;\n"
"    size_t n = strlen(data);\n"
"    bool ok = fwrite(data, 1, n, f) == n;\n"
"    fclose(f);\n"
"    return ok;\n"
"}\n"
"static F_slice __fennec_read_bytes(const char *path) {\n"
"    F_slice out; out.data = NULL; out.len = 0;\n"
"    FILE *f = fopen(path, \"rb\");\n"
"    if (!f) return out;\n"
"    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return out; }\n"
"    long sz = ftell(f);\n"
"    if (sz < 0) { fclose(f); return out; }\n"
"    rewind(f);\n"
"    uint8_t *buf = (uint8_t *)malloc((size_t)sz + 1);\n"
"    if (!buf) { fclose(f); return out; }\n"
"    size_t got = fread(buf, 1, (size_t)sz, f);\n"
"    fclose(f);\n"
"    out.data = buf; out.len = (int32_t)got;\n"
"    return out;\n"
"}\n"
"static bool __fennec_write_bytes(const char *path, F_slice data) {\n"
"    FILE *f = fopen(path, \"wb\");\n"
"    if (!f) return false;\n"
"    size_t n = data.data ? (size_t)data.len : 0;\n"
"    bool ok = (n == 0) || fwrite(data.data, 1, n, f) == n;\n"
"    fclose(f);\n"
"    return ok;\n"
"}\n"
"static void __fennec_runtime_error(const char *msg, int line) {\n"
"    if (__fennec_panic_fn) { __fennec_panic_fn(msg, (int32_t)line); exit(1); }\n"
"    fprintf(stderr, \"fennec: %s at line %d\\n\", msg, line);\n"
"    exit(1);\n"
"}\n"
"#define __fennec_deref(p, ln) __extension__ ({ __typeof__(p) __fp = (p); \\\n"
"    if (!__fp) __fennec_runtime_error(\"null pointer dereference\", ln); __fp; })\n"
"#define __fennec_str_at(s, i, ln) __extension__ ({ const char *__fs = (s); \\\n"
"    int32_t __fi = (int32_t)(i); \\\n"
"    if (!__fs) __fennec_runtime_error(\"null string\", ln); \\\n"
"    if (__fi < 0 || (size_t)__fi >= strlen(__fs)) \\\n"
"        __fennec_runtime_error(\"string index out of bounds\", ln); \\\n"
"    (uint8_t)(unsigned char)__fs[__fi]; })\n"
"#define __fennec_div(a, b, T, MINV, ln) __extension__ ({ T __fa = (T)(a); T __fb = (T)(b); \\\n"
"    if (__fb == 0) __fennec_runtime_error(\"division by zero\", ln); \\\n"
"    if ((MINV) < 0 && __fb == (T)-1 && __fa == (T)(MINV)) \\\n"
"        __fennec_runtime_error(\"integer overflow\", ln); \\\n"
"    (T)(__fa / __fb); })\n"
"#define __fennec_mod(a, b, T, MINV, ln) __extension__ ({ T __fa = (T)(a); T __fb = (T)(b); \\\n"
"    if (__fb == 0) __fennec_runtime_error(\"division by zero\", ln); \\\n"
"    if ((MINV) < 0 && __fb == (T)-1 && __fa == (T)(MINV)) \\\n"
"        __fennec_runtime_error(\"integer overflow\", ln); \\\n"
"    (T)(__fa % __fb); })\n"
"#define __fennec_add(a, b, T, ln) __extension__ ({ T __fr; \\\n"
"    if (__builtin_add_overflow((a), (b), &__fr)) \\\n"
"        __fennec_runtime_error(\"integer overflow\", ln); __fr; })\n"
"#define __fennec_sub(a, b, T, ln) __extension__ ({ T __fr; \\\n"
"    if (__builtin_sub_overflow((a), (b), &__fr)) \\\n"
"        __fennec_runtime_error(\"integer overflow\", ln); __fr; })\n"
"#define __fennec_mul(a, b, T, ln) __extension__ ({ T __fr; \\\n"
"    if (__builtin_mul_overflow((a), (b), &__fr)) \\\n"
"        __fennec_runtime_error(\"integer overflow\", ln); __fr; })\n"
"#define __fennec_neg(a, T, ln) __extension__ ({ T __fr; \\\n"
"    if (__builtin_sub_overflow((T)0, (a), &__fr)) \\\n"
"        __fennec_runtime_error(\"integer overflow\", ln); __fr; })\n"
"#define __fennec_shl(a, b, ln) __extension__ ({ __typeof__(a) __fa = (a); __typeof__(b) __fb = (b); \\\n"
"    if (__fb < 0 || (unsigned long long)__fb >= sizeof(__fa) * 8ULL) \\\n"
"        __fennec_runtime_error(\"shift out of range\", ln); __fa << __fb; })\n"
"#define __fennec_shr(a, b, ln) __extension__ ({ __typeof__(a) __fa = (a); __typeof__(b) __fb = (b); \\\n"
"    if (__fb < 0 || (unsigned long long)__fb >= sizeof(__fa) * 8ULL) \\\n"
"        __fennec_runtime_error(\"shift out of range\", ln); __fa >> __fb; })\n"
"static int32_t __fennec_index(int32_t i, int32_t len, int line) {\n"
"    if (i < 0 || i >= len) {\n"
"        fprintf(stderr, \"fennec: index %d out of bounds [0,%d) at line %d\\n\", (int)i, (int)len, line);\n"
"        exit(1);\n"
"    }\n"
"    return i;\n"
"}\n"
"static void *__fennec_slice_index(F_slice s, int32_t i, size_t esz, int line) {\n"
"    if (i < 0 || i >= s.len) {\n"
"        fprintf(stderr, \"fennec: index %d out of bounds [0,%d) at line %d\\n\", (int)i, (int)s.len, line);\n"
"        exit(1);\n"
"    }\n"
"    return (char *)s.data + (size_t)i * esz;\n"
"}\n"
"static F_slice __fennec_slice_view(F_slice s, int32_t lo, int32_t hi, size_t esz, int line) {\n"
"    if (lo < 0 || hi < lo || hi > s.len) {\n"
"        fprintf(stderr, \"fennec: bad slice [%d,%d) of length %d at line %d\\n\", (int)lo, (int)hi, (int)s.len, line);\n"
"        exit(1);\n"
"    }\n"
"    F_slice r; r.data = (char *)s.data + (size_t)lo * esz; r.len = hi - lo;\n"
"    return r;\n"
"}\n"
"static int32_t __fennec_ord(const char *s) { return (int32_t)(unsigned char)s[0]; }\n"
"static char *__fennec_chr(int32_t c) {\n"
"    char *r = (char *)__fennec_alloc(2); r[0] = (char)c; r[1] = 0; return r;\n"
"}\n"
"static char *__fennec_hex(const char *s) {\n"
"    static const char d[] = \"0123456789abcdef\";\n"
"    size_t n = strlen(s), i; char *r = (char *)__fennec_alloc(n * 2 + 1);\n"
"    for (i = 0; i < n; i++) { unsigned char c = (unsigned char)s[i]; r[i*2] = d[c >> 4]; r[i*2+1] = d[c & 15]; }\n"
"    r[n*2] = 0; return r;\n"
"}\n"
"static int __fennec_hexval(char c) {\n"
"    if (c >= '0' && c <= '9') return c - '0';\n"
"    if (c >= 'a' && c <= 'f') return c - 'a' + 10;\n"
"    if (c >= 'A' && c <= 'F') return c - 'A' + 10;\n"
"    return 0;\n"
"}\n"
"static char *__fennec_unhex(const char *s) {\n"
"    size_t n = strlen(s), i, j = 0; char *r = (char *)__fennec_alloc(n / 2 + 1);\n"
"    for (i = 0; i + 1 < n; i += 2) r[j++] = (char)((__fennec_hexval(s[i]) << 4) | __fennec_hexval(s[i+1]));\n"
"    r[j] = 0; return r;\n"
"}\n"
"static const char __fennec_b64tab[] = \"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/\";\n"
"static char *__fennec_b64(const char *s) {\n"
"    size_t n = strlen(s), i = 0, j = 0; char *r = (char *)__fennec_alloc(4 * ((n + 2) / 3) + 1);\n"
"    while (i < n) {\n"
"        size_t rem = n - i; unsigned b0 = (unsigned char)s[i];\n"
"        unsigned b1 = rem > 1 ? (unsigned char)s[i+1] : 0;\n"
"        unsigned b2 = rem > 2 ? (unsigned char)s[i+2] : 0;\n"
"        r[j++] = __fennec_b64tab[(b0 >> 2) & 63];\n"
"        r[j++] = __fennec_b64tab[((b0 & 3) << 4) | (b1 >> 4)];\n"
"        r[j++] = rem > 1 ? __fennec_b64tab[((b1 & 15) << 2) | (b2 >> 6)] : '=';\n"
"        r[j++] = rem > 2 ? __fennec_b64tab[b2 & 63] : '=';\n"
"        i += 3;\n"
"    }\n"
"    r[j] = 0; return r;\n"
"}\n"
"static int __fennec_b64val(char c) {\n"
"    if (c >= 'A' && c <= 'Z') return c - 'A';\n"
"    if (c >= 'a' && c <= 'z') return c - 'a' + 26;\n"
"    if (c >= '0' && c <= '9') return c - '0' + 52;\n"
"    if (c == '+') return 62;\n"
"    if (c == '/') return 63;\n"
"    return -1;\n"
"}\n"
"static char *__fennec_unb64(const char *s) {\n"
"    size_t n = strlen(s), i, j = 0; char *r = (char *)__fennec_alloc(n / 4 * 3 + 3);\n"
"    int q[4], qn = 0;\n"
"    for (i = 0; i < n; i++) {\n"
"        char c = s[i];\n"
"        if (c == '=') break;\n"
"        int v = __fennec_b64val(c); if (v < 0) continue;\n"
"        q[qn++] = v;\n"
"        if (qn == 4) {\n"
"            r[j++] = (char)((q[0] << 2) | (q[1] >> 4));\n"
"            r[j++] = (char)(((q[1] & 15) << 4) | (q[2] >> 2));\n"
"            r[j++] = (char)(((q[2] & 3) << 6) | q[3]);\n"
"            qn = 0;\n"
"        }\n"
"    }\n"
"    if (qn == 2) r[j++] = (char)((q[0] << 2) | (q[1] >> 4));\n"
"    else if (qn == 3) { r[j++] = (char)((q[0] << 2) | (q[1] >> 4)); r[j++] = (char)(((q[1] & 15) << 4) | (q[2] >> 2)); }\n"
"    r[j] = 0; return r;\n"
"}\n"
"static void __fennec_runtime_init(void) {\n"
"    atexit(__fennec_mem_release);\n"
"    (void)__fennec_alloc; (void)__fennec_str_concat; (void)__fennec_index;\n"
"    (void)__fennec_slice_index; (void)__fennec_slice_view; (void)__fennec_ord;\n"
"    (void)__fennec_chr; (void)__fennec_hex; (void)__fennec_unhex;\n"
"    (void)__fennec_b64; (void)__fennec_unb64; (void)__fennec_runtime_error;\n"
"    (void)__fennec_set_args; (void)__fennec_arg_count; (void)__fennec_arg;\n"
"    (void)__fennec_read_file; (void)__fennec_write_file;\n"
"    (void)__fennec_read_bytes; (void)__fennec_write_bytes;\n"
"    (void)__fennec_set_alloc; (void)__fennec_set_panic; (void)__fennec_set_output;\n"
"}\n\n", out);
}

/* ------------------------------------------------------------------ */
/* Declarations                                                        */
/* ------------------------------------------------------------------ */

static void emit_param_list(FILE *out, Function *f) {
    if (f->nparams == 0) { fputs("void", out); return; }
    for (int i = 0; i < f->nparams; i++) {
        char *ct = ctype(f->params[i].type);
        fprintf(out, "%s%s %s", i ? ", " : "", ct, f->params[i].name);
    }
    if (f->is_variadic) fputs(", ...", out);
}

static char *func_ret(Function *f) {
    if (f->is_main && (!f->ret || f->ret->kind == TY_VOID))
        return xstrdup("int");
    if (f->ret && f->ret->is_noreturn)
        return xstrdup("__attribute__((noreturn)) void");
    return ctype(f->ret ? f->ret : type_void());
}

static void gen_proto(FILE *out, Function *f, int freestanding) {
    char *rt = func_ret(f);
    char *cn = f->is_extern ? xstrdup(f->name) : c_func_name(f->name);
    if (f->is_main) {
        if (freestanding)
            fputs("static int __fennec_user_main(void);\n", out);
        else
            fputs("int main(int __fennec_main_argc, char **__fennec_main_argv);\n", out);
        return;
    }
    fprintf(out, "%s %s(", rt, cn);
    emit_param_list(out, f);
    fputs(");\n", out);
}

static void gen_function(CG *g, Function *f) {
    g->cur = f;
    if (f->filename) g->file = f->filename;
    g->ndefers = 0;
    g->defers = NULL;
    for (int i = 0; i < f->nbody; i++)
        if (f->body[i]->kind == ST_DEFER) {
            g->defers = (Stmt **)xrealloc(g->defers, sizeof(Stmt *) * (size_t)(g->ndefers + 1));
            g->defers[g->ndefers++] = f->body[i]->u.deferred;
        }

    char *rt = func_ret(f);
    char *cn = c_func_name(f->name);
    if (f->is_main && g->freestanding) {
        fputs("static int __fennec_user_main(void) {\n", g->out);
        fputs("    __fennec_runtime_init();\n", g->out);
    } else if (f->is_main) {
        fputs("int main(int __fennec_main_argc, char **__fennec_main_argv) {\n", g->out);
        fputs("    __fennec_set_args(__fennec_main_argc, __fennec_main_argv);\n", g->out);
        fputs("    __fennec_runtime_init();\n", g->out);
    } else {
        fprintf(g->out, "%s %s(", rt, cn);
        emit_param_list(g->out, f);
        fputs(") {\n", g->out);
    }

    for (int i = 0; i < f->nbody; i++) gen_stmt(g, f->body[i]);

    if (g->ndefers) emit_defers(g);

    if (f->is_main) {
        fputs("    return 0;\n", g->out);
    } else if (f->ret && f->ret->is_noreturn) {
        fputs("    __builtin_unreachable();\n", g->out);
    } else if (f->ret && f->ret->kind != TY_VOID) {
        switch (f->ret->kind) {
            case TY_FLOAT:  fputs("    return 0.0;\n", g->out); break;
            case TY_STRING: fputs("    return \"\";\n", g->out); break;
            case TY_STRUCT:
            case TY_RESULT:
            case TY_SLICE:
            case TY_ARRAY:  break;
            default:        fputs("    return 0;\n", g->out); break;
        }
    }
    fputs("}\n\n", g->out);
}

/* ------------------------------------------------------------------ */
/* Result collection (pre-pass)                                        */
/* ------------------------------------------------------------------ */

static void scan_type(CG *g, Type *t) {
    if (!t) return;
    if (t->kind == TY_RESULT) result_add(g, t);
    else if (t->kind == TY_FN) fn_add(g, t);
    else if (t->kind == TY_ARRAY || t->kind == TY_SLICE || t->kind == TY_PTR)
        scan_type(g, t->elem);
}

static void scan_expr(CG *g, Expr *e);

static void scan_stmt(CG *g, Stmt *s) {
    if (!s) return;
    switch (s->kind) {
        case ST_LET:
            scan_type(g, s->u.let.decl);
            scan_expr(g, s->u.let.init);
            break;
        case ST_EXPR:  scan_expr(g, s->u.expr); break;
        case ST_PRINT:
            for (int i = 0; i < s->u.print.n; i++) scan_expr(g, s->u.print.args[i]);
            break;
        case ST_IF:
            if (s->u.iff.is_let) scan_expr(g, s->u.iff.let_expr);
            else scan_expr(g, s->u.iff.cond);
            for (int i = 0; i < s->u.iff.then_n; i++) scan_stmt(g, s->u.iff.then_body[i]);
            for (int i = 0; i < s->u.iff.else_n; i++) scan_stmt(g, s->u.iff.else_body[i]);
            break;
        case ST_WHILE:
            if (s->u.wh.is_let) scan_expr(g, s->u.wh.let_expr);
            else scan_expr(g, s->u.wh.cond);
            for (int i = 0; i < s->u.wh.n; i++) scan_stmt(g, s->u.wh.body[i]);
            break;
        case ST_FOR:
            if (s->u.fr.is_range) {
                scan_expr(g, s->u.fr.from);
                scan_expr(g, s->u.fr.to);
            } else {
                scan_expr(g, s->u.fr.coll);
            }
            for (int i = 0; i < s->u.fr.n; i++) scan_stmt(g, s->u.fr.body[i]);
            break;
        case ST_RETURN: scan_expr(g, s->u.ret); break;
        case ST_DEFER:  scan_stmt(g, s->u.deferred); break;
        case ST_UNSAFE:
            for (int i = 0; i < s->u.unsafe_blk.n; i++)
                scan_stmt(g, s->u.unsafe_blk.body[i]);
            break;
        case ST_MATCH:
            scan_expr(g, s->u.match.subject);
            for (int i = 0; i < s->u.match.narms; i++) {
                scan_expr(g, s->u.match.arms[i].guard);
                for (int j = 0; j < s->u.match.arms[i].nbody; j++)
                    scan_stmt(g, s->u.match.arms[i].body[j]);
            }
            break;
        case ST_SWITCH:
            scan_expr(g, s->u.sw.cond);
            for (int i = 0; i < s->u.sw.ncases; i++) {
                scan_expr(g, s->u.sw.cases[i].value);
                for (int j = 0; j < s->u.sw.cases[i].nbody; j++)
                    scan_stmt(g, s->u.sw.cases[i].body[j]);
            }
            break;
        default: break;
    }
}

static void scan_expr(CG *g, Expr *e) {
    if (!e) return;
    scan_type(g, e->vtype);
    switch (e->kind) {
        case EX_BINARY: scan_expr(g, e->u.bin.l); scan_expr(g, e->u.bin.r); break;
        case EX_UNARY:  scan_expr(g, e->u.un.e); break;
        case EX_CALL:
            for (int i = 0; i < e->u.call.nargs; i++) scan_expr(g, e->u.call.args[i]);
            break;
        case EX_INDEX: scan_expr(g, e->u.index.base); scan_expr(g, e->u.index.index); break;
        case EX_SLICE_RANGE:
            scan_expr(g, e->u.slice.base);
            scan_expr(g, e->u.slice.lo);
            scan_expr(g, e->u.slice.hi);
            break;
        case EX_FIELD: scan_expr(g, e->u.field.base); break;
        case EX_ARRAY_LIT:
            for (int i = 0; i < e->u.arr.n; i++) scan_expr(g, e->u.arr.items[i]);
            break;
        case EX_STRUCT_LIT:
            for (int i = 0; i < e->u.slit.nfields; i++)
                scan_expr(g, e->u.slit.fields[i].value);
            break;
        case EX_TRY: scan_expr(g, e->u.attempt.e); break;
        case EX_SIZEOF: scan_type(g, e->u.sz.type); break;
        case EX_OFFSETOF: scan_type(g, e->u.ofs.type); break;
        case EX_CAST: scan_type(g, e->u.cast.type); scan_expr(g, e->u.cast.e); break;
        default: break;
    }
}

static void scan_program(CG *g) {
    for (int i = 0; i < g->prog->nstructs; i++)
        for (int j = 0; j < g->prog->structs[i]->nfields; j++)
            scan_type(g, g->prog->structs[i]->fields[j].type);
    for (int i = 0; i < g->prog->nfuncs; i++) {
        Function *f = g->prog->funcs[i];
        for (int j = 0; j < f->nparams; j++) scan_type(g, f->params[j].type);
        scan_type(g, f->ret);
        for (int j = 0; j < f->nbody; j++) scan_stmt(g, f->body[j]);
    }
}

/* ------------------------------------------------------------------ */
/* Struct emission (dependency order)                                  */
/* ------------------------------------------------------------------ */

static int struct_index(Program *p, const char *name) {
    for (int i = 0; i < p->nstructs; i++)
        if (!strcmp(p->structs[i]->name, name)) return i;
    return -1;
}

static void emit_one_struct(FILE *out, StructDef *sd) {
    fprintf(out, "typedef struct %sF_%s {\n",
            sd->is_packed ? "__attribute__((packed)) " : "", sd->name);
    for (int j = 0; j < sd->nfields; j++) {
        Type *ft = sd->fields[j].type;
        if (ft->kind == TY_ARRAY) {
            char *et = ctype(ft->elem);
            fprintf(out, "    %s %s[%d];\n", et, sd->fields[j].name, ft->len);
        } else {
            char *ct = ctype(ft);
            fprintf(out, "    %s %s;\n", ct, sd->fields[j].name);
        }
    }
    fprintf(out, "} F_%s;\n\n", sd->name);
}

static void visit_struct(Program *p, int i, int *state, FILE *out,
                         const char *filename) {
    if (state[i] == 2) return;
    if (state[i] == 1)
        fennec_error(p->structs[i]->line, 1, filename,
                     "struct '%s' contains itself by value", p->structs[i]->name);
    state[i] = 1;

    StructDef *sd = p->structs[i];
    for (int j = 0; j < sd->nfields; j++) {
        Type *ft = sd->fields[j].type;
        Type *ref = NULL;
        if (ft->kind == TY_STRUCT) ref = ft;
        else if (ft->kind == TY_ARRAY && ft->elem->kind == TY_STRUCT) ref = ft->elem;
        if (ref) {
            int k = struct_index(p, ref->name);
            if (k >= 0 && k != i) visit_struct(p, k, state, out, filename);
            else if (k == i)
                fennec_error(sd->line, 1, filename,
                             "struct '%s' contains itself by value", sd->name);
        }
    }

    state[i] = 2;
    emit_one_struct(out, sd);
}

static void emit_structs(FILE *out, Program *p, const char *filename) {
    int n = p->nstructs;
    if (n == 0) return;
    int *state = (int *)xmalloc(sizeof(int) * (size_t)n);
    memset(state, 0, sizeof(int) * (size_t)n);
    for (int i = 0; i < n; i++) visit_struct(p, i, state, out, filename);
    free(state);
}

/* ------------------------------------------------------------------ */
/* Program generation                                                  */
/* ------------------------------------------------------------------ */

void fennec_generate_opts(Program *prog, const char *out_path,
                          const char *filename, GenOptions opts) {
    FILE *out = fopen(out_path, "w");
    if (!out) {
        fprintf(stderr, "fennec: cannot write '%s'\n", out_path);
        exit(1);
    }

    CG g;
    memset(&g, 0, sizeof(g));
    g.out = out;
    g.prog = prog;
    g.file = filename;
    g.freestanding = opts.freestanding;

    scan_program(&g);

    fprintf(out, "/* Generated by the Fennec compiler from %s. Do not edit. */\n\n", filename);
    if (opts.freestanding)
        fputs("#include <stdint.h>\n#include <stdbool.h>\n#include <stddef.h>\n"
              "#include <stdarg.h>\n\n", out);
    else
        fputs("#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n"
              "#include <stdint.h>\n#include <stdbool.h>\n#include <stddef.h>\n"
              "#include <math.h>\n\n", out);

    int nheaders = 0;
    for (int i = 0; i < prog->nimports; i++) {
        const char *im = prog->imports[i];
        size_t l = strlen(im);
        if (l >= 2 && im[l - 2] == '.' && (im[l - 1] == 'h' || im[l - 1] == 'H')) {
            fprintf(out, "#include <%s>\n", im);
            nheaders++;
        }
    }
    if (nheaders) fputc('\n', out);

    /* enums as integer constants */
    for (int i = 0; i < prog->nenums; i++) {
        EnumDef *e = prog->enums[i];
        fprintf(out, "enum {");
        for (int j = 0; j < e->nitems; j++)
            fprintf(out, "%s F_%s_%s = %d", j ? "," : "", e->name, e->items[j], j);
        fprintf(out, " };\n");
    }
    if (prog->nenums) fputc('\n', out);

    if (prog->nconsts) {
        CG cg;
        memset(&cg, 0, sizeof(cg));
        cg.out = out;
        cg.prog = prog;
        cg.file = filename;
        cg.const_mode = 1;
        for (int i = 0; i < prog->nconsts; i++) {
            ConstDef *d = prog->consts[i];
            char *ct = ctype(d->type);
            char *v = gen_expr(&cg, d->value);
            if (d->type->kind == TY_STRING || d->is_mutable)
                fprintf(out, "static %s F_%s = %s;\n", ct, d->name, v);
            else
                fprintf(out, "static const %s F_%s = %s;\n", ct, d->name, v);
        }
        fputc('\n', out);
    }

    fputs("typedef struct { void *data; int32_t len; } F_slice;\n\n", out);

    /* function-pointer typedefs (nested types defined first) */
    for (int i = 0; i < g.nfns; i++) {
        Type *ft = g.fns[i];
        char *rn = ctype(ft->ret);
        char *ps = xstrdup("");
        if (ft->nparams == 0) {
            free(ps);
            ps = xstrdup("void");
        } else {
            for (int j = 0; j < ft->nparams; j++) {
                char *pt = ctype(ft->params[j]);
                char *ns = fmt("%s%s%s", ps, j ? ", " : "", pt);
                free(ps);
                ps = ns;
            }
        }
        fprintf(out, "typedef %s (*%s)(%s);\n", rn, fn_name(ft), ps);
    }
    if (g.nfns) fputc('\n', out);

    /* structs, ordered so a by-value field's type is defined first */
    emit_structs(out, prog, filename);

    /* Result instantiations (payload struct types are complete by now) */
    for (int i = 0; i < g.nresults; i++) {
        Type *rt = g.results[i];
        char *nm = result_name(rt);
        fprintf(out, "typedef struct { int32_t ok;");
        if (rt->elem->kind == TY_ARRAY) {
            char *et = ctype(rt->elem->elem);
            fprintf(out, " %s val[%d];", et, rt->elem->len);
        } else {
            char *ok = ctype(rt->elem);
            fprintf(out, " %s val;", ok);
        }
        if (rt->err->kind == TY_ARRAY) {
            char *et = ctype(rt->err->elem);
            fprintf(out, " %s err[%d];", et, rt->err->len);
        } else {
            char *er = ctype(rt->err);
            fprintf(out, " %s err;", er);
        }
        fprintf(out, " } %s;\n", nm);
    }
    if (g.nresults) fputc('\n', out);

    for (int i = 0; i < prog->nfuncs; i++) gen_proto(out, prog->funcs[i], opts.freestanding);
    fputc('\n', out);

    if (opts.freestanding) gen_runtime_freestanding(out);
    else gen_runtime(out);

    for (int i = 0; i < prog->nfuncs; i++)
        if (!prog->funcs[i]->is_extern) gen_function(&g, prog->funcs[i]);

    if (opts.freestanding) {
        fputs("void __fennec_entry(void) {\n"
              "    __fennec_set_args(0, 0);\n"
              "    __fennec_runtime_init();\n"
              "    (void)__fennec_user_main();\n"
              "}\n"
              "__attribute__((weak)) void _start(void) {\n"
              "    __fennec_entry();\n"
              "    for (;;) { }\n"
              "}\n"
              "__attribute__((weak)) int main(void) {\n"
              "    __fennec_entry();\n"
              "    return 0;\n"
              "}\n", out);
    }

    fclose(out);
}

void fennec_generate(Program *prog, const char *out_path, const char *filename) {
    GenOptions opts;
    opts.freestanding = 0;
    fennec_generate_opts(prog, out_path, filename, opts);
}


