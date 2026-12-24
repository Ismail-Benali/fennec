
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
    /* Runtime features actually referenced while emitting function bodies. */
    int rt_strlen, rt_strcmp, rt_memcpy, rt_memset;
    int rt_error, rt_index, rt_slice_index, rt_slice_view, rt_str_at, rt_deref;
    int rt_alloc, rt_arena, rt_str_concat;
    int rt_ord, rt_chr, rt_hex, rt_unhex, rt_b64, rt_unb64;
    int rt_printf, rt_output, rt_args;
    int rt_file_read, rt_file_write, rt_file_exists, rt_file_append;
    int rt_file_read_bytes, rt_file_write_bytes;
    int rt_math, rt_rand;
} CG;

static int cond_has_outer_parens(const char *s) {
    size_t n = strlen(s);
    if (n < 2 || s[0] != '(' || s[n - 1] != ')') return 0;
    int depth = 0;
    char quote = 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (quote) {
            if (c == '\\' && i + 1 < n) i++;
            else if (c == quote) quote = 0;
            continue;
        }
        if (c == '"' || c == '\'') {
            quote = c;
        } else if (c == '(') {
            depth++;
        } else if (c == ')') {
            depth--;
            if (depth == 0 && i != n - 1) return 0;
            if (depth < 0) return 0;
        }
    }
    return depth == 0;
}

static void emit_cond(CG *g, const char *prefix, const char *cond, const char *suffix) {
    if (cond_has_outer_parens(cond))
        fprintf(g->out, "%s%s%s", prefix, cond, suffix);
    else
        fprintf(g->out, "%s(%s)%s", prefix, cond, suffix);
}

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
        case TY_PTR:
            if (t->ref_kind == 1) return fmt("r_%s", mangle(t->elem));
            if (t->ref_kind == 2) return fmt("rm_%s", mangle(t->elem));
            return fmt("p_%s", mangle(t->elem));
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

