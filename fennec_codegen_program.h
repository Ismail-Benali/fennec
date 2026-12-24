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
        if (f->section)
            fprintf(g->out, "__FENNEC_SECTION(\"%s\") ", f->section);
        if (f->is_interrupt)
            fputs("__FENNEC_INTERRUPT ", g->out);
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
        case ST_ARENA:
            for (int i = 0; i < s->u.arena_blk.n; i++)
                scan_stmt(g, s->u.arena_blk.body[i]);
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
    int fs = opts.freestanding || opts.kernel;
    CG g;
    memset(&g, 0, sizeof(g));
    g.prog = prog;
    g.file = filename;
    g.freestanding = fs;
    scan_program(&g);

    /* Emit function bodies first so we know exactly which runtime features
       are referenced before writing the runtime prologue. */
    char *body_path = fmt("%s.tmp", out_path);
    FILE *body = fopen(body_path, "w+");
    if (!body) {
        fprintf(stderr, "fennec: cannot create temporary file '%s'\n", body_path);
        free(body_path);
        exit(1);
    }
    g.out = body;
    for (int i = 0; i < prog->nfuncs; i++)
        if (!prog->funcs[i]->is_extern) gen_function(&g, prog->funcs[i]);

    int minimal = fs || opts.library;
    RtNeeds rn;
    rt_needs_compute(&g, fs, &rn);

    FILE *out = fopen(out_path, "w");
    if (!out) {
        fprintf(stderr, "fennec: cannot write '%s'\n", out_path);
        fclose(body);
        remove(body_path);
        free(body_path);
        exit(1);
    }

    fprintf(out, "/* Generated by the Fennec compiler from %s. Do not edit. */\n\n", filename);
    if (minimal) {
        fputs("#include <stdint.h>\n#include <stdbool.h>\n#include <stddef.h>\n", out);
        if (rn.stdarg) fputs("#include <stdarg.h>\n", out);
        if (rn.stdlib) fputs("#include <stdlib.h>\n", out);
        if (rn.stdio) fputs("#include <stdio.h>\n", out);
        if (rn.math_include) fputs("#include <math.h>\n", out);
        fputc('\n', out);
    } else {
        fputs("#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n"
              "#include <stdint.h>\n#include <stdbool.h>\n#include <stddef.h>\n"
              "#include <math.h>\n\n", out);
    }
    fputs("#if defined(__arm__) || defined(__ARM_ARCH) || defined(__riscv)\n"
          "#define __FENNEC_INTERRUPT __attribute__((interrupt))\n"
          "#else\n"
          "#define __FENNEC_INTERRUPT\n"
          "#endif\n"
          "#define __FENNEC_SECTION(s) __attribute__((section(s), used))\n\n", out);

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
        char *rn_t = ctype(ft->ret);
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
        fprintf(out, "typedef %s (*%s)(%s);\n", rn_t, fn_name(ft), ps);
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

    for (int i = 0; i < prog->nfuncs; i++) gen_proto(out, prog->funcs[i], fs);
    fputc('\n', out);

    if (minimal) gen_runtime_minimal(out, &g, &rn, fs, opts.kernel);
    else gen_runtime(out);

    if (opts.library && !opts.kernel) {
        fputs("void fennec_runtime_init(void);\n"
              "void fennec_runtime_cleanup(void);\n"
              "void fennec_set_panic_hook(void (*h)(const char *, int32_t));\n", out);
        fputs("void fennec_runtime_init(void) { __fennec_runtime_init(); }\n", out);
        if (rn.alloc)
            fputs("void fennec_runtime_cleanup(void) { __fennec_mem_release(); }\n", out);
        else
            fputs("void fennec_runtime_cleanup(void) { }\n", out);
        fputs("void fennec_set_panic_hook(void (*h)(const char *, int32_t)) { __fennec_set_panic(h); }\n\n", out);
    }

    rewind(body);
    char copybuf[8192];
    size_t got;
    while ((got = fread(copybuf, 1, sizeof copybuf, body)) > 0)
        fwrite(copybuf, 1, got, out);
    fclose(body);
    remove(body_path);
    free(body_path);

    if (fs && !opts.library && !opts.kernel) {
        fputs("void __fennec_entry(void) {\n", out);
        if (g.rt_args) fputs("    __fennec_set_args(0, 0);\n", out);
        fputs("    __fennec_runtime_init();\n"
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
    opts.library = 0;
    fennec_generate_opts(prog, out_path, filename, opts);
}

static void header_guard(const char *path, char *out, size_t cap) {
    const char *base = path;
    for (const char *p = path; *p; p++)
        if (*p == '/' || *p == '\\') base = p + 1;
    size_t j = 0;
    const char *pre = "FENNEC_";
    while (*pre && j + 1 < cap) out[j++] = *pre++;
    for (const char *p = base; *p && j + 1 < cap; p++) {
        char c = *p;
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        else if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) c = '_';
        out[j++] = c;
    }
    out[j] = '\0';
}

/* Public C header for a static-library build. It declares every non-extern,
   non-main Fennec function with the exact generated C symbol (fn_<name>),
   together with the struct, enum, slice, fn-pointer and Result typedefs. */
void fennec_generate_header_opts(Program *prog, const char *header_path,
                                 const char *filename, GenOptions opts) {
    FILE *out = fopen(header_path, "w");
    if (!out) {
        fprintf(stderr, "fennec: cannot write '%s'\n", header_path);
        exit(1);
    }

    CG g;
    memset(&g, 0, sizeof(g));
    g.out = out;
    g.prog = prog;
    g.file = filename;
    scan_program(&g);

    char guard[256];
    header_guard(header_path, guard, sizeof(guard));

    fprintf(out, "/* Generated by the Fennec compiler from %s. Do not edit. */\n",
            filename);
    fprintf(out, "#ifndef %s\n#define %s\n\n", guard, guard);
    fputs("#include <stdint.h>\n#include <stdbool.h>\n#include <stddef.h>\n\n", out);

    for (int i = 0; i < prog->nenums; i++) {
        EnumDef *e = prog->enums[i];
        fprintf(out, "enum {");
        for (int j = 0; j < e->nitems; j++)
            fprintf(out, "%s F_%s_%s = %d", j ? "," : "", e->name, e->items[j], j);
        fprintf(out, " };\n");
    }
    if (prog->nenums) fputc('\n', out);

    fputs("#ifndef FENNEC_COMMON_F_SLICE\n"
          "#define FENNEC_COMMON_F_SLICE\n"
          "typedef struct { void *data; int32_t len; } F_slice;\n"
          "#endif\n\n", out);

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

    emit_structs(out, prog, filename);

    for (int i = 0; i < g.nresults; i++) {
        Type *rt = g.results[i];
        char *nm = result_name(rt);
        fprintf(out, "#ifndef FENNEC_TYPEDEF_%s\n#define FENNEC_TYPEDEF_%s\n", nm, nm);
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
        fprintf(out, " } %s;\n#endif\n", nm);
    }
    if (g.nresults) fputc('\n', out);

    if (opts.kernel) {
        fputs("/* Kernel profile: no runtime init/cleanup or output/allocator hooks.\n"
              "   The library emits a weak fennec_kernel_panic(); override it with a\n"
              "   strong definition to report a runtime check failure. */\n"
              "void fennec_kernel_panic(const char *msg, int32_t line);\n\n", out);
    } else {
        fputs("/* Call fennec_runtime_init() once before allocating helpers and\n"
              "   fennec_runtime_cleanup() at shutdown (optional, explicit). */\n"
              "void fennec_runtime_init(void);\n"
              "void fennec_runtime_cleanup(void);\n"
              "/* Optional: called on a runtime check failure; if it returns, execution halts. */\n"
              "void fennec_set_panic_hook(void (*handler)(const char *msg, int32_t line));\n\n", out);
    }

    int nproto = 0;
    for (int i = 0; i < prog->nfuncs; i++) {
        Function *f = prog->funcs[i];
        if (f->is_extern || f->is_main) continue;
        char *rt = func_ret(f);
        char *cn = c_func_name(f->name);
        fprintf(out, "%s %s(", rt, cn);
        emit_param_list(out, f);
        fputs(");\n", out);
        nproto++;
    }
    if (nproto) fputc('\n', out);

    fprintf(out, "#endif /* %s */\n", guard);
    fclose(out);
}

void fennec_generate_header(Program *prog, const char *header_path,
                            const char *filename) {
    GenOptions opts;
    memset(&opts, 0, sizeof(opts));
    fennec_generate_header_opts(prog, header_path, filename, opts);
}


