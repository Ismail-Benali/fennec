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
        g->rt_memcpy = 1;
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

static const char *print_arg_cast(const char *fmt, int target) {
    if (!fmt) return NULL;
    const char *p = fmt;
    int argi = 1;
    while (*p) {
        if (*p++ != '%') continue;
        if (*p == '%') { p++; continue; }
        while (*p && strchr("-+ #0", *p)) p++;
        while (*p >= '0' && *p <= '9') p++;
        if (*p == '.') {
            p++;
            while (*p >= '0' && *p <= '9') p++;
        }
        int len = 0;
        if (*p == 'l') {
            p++;
            if (*p == 'l') { len = 2; p++; }
            else len = 1;
        } else if (*p == 'h') {
            p++;
            if (*p == 'h') p++;
            len = 3;
        } else if (*p == 'z') {
            len = 4;
            p++;
        }
        if (!*p) break;
        char conv = *p++;
        const char *cast = NULL;
        if (len == 2 && (conv == 'd' || conv == 'i'))
            cast = "(long long)";
        else if (len == 2 && (conv == 'u' || conv == 'x' || conv == 'X' || conv == 'o'))
            cast = "(unsigned long long)";
        else if (len == 4 && (conv == 'd' || conv == 'i'))
            cast = "(ptrdiff_t)";
        else if (len == 4 && (conv == 'u' || conv == 'x' || conv == 'X' || conv == 'o'))
            cast = "(size_t)";
        if (argi == target) return cast;
        argi++;
    }
    return NULL;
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
                    g->rt_memcpy = 1;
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
            g->rt_printf = 1;
            const char *fmt = s->u.print.args[0]->kind == EX_STRING
                                  ? s->u.print.args[0]->u.sval
                                  : NULL;
            char *first = gen_expr(g, s->u.print.args[0]);
            fprintf(g->out, "    printf(%s", first);
            for (int i = 1; i < s->u.print.n; i++) {
                char *v = gen_expr(g, s->u.print.args[i]);
                const char *cast = print_arg_cast(fmt, i);
                if (cast) fprintf(g->out, ", %s(%s)", cast, v);
                else fprintf(g->out, ", %s", v);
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
                g->rt_error = 1;
                fprintf(g->out,
                        "    { int64_t __fennec_from = (int64_t)(%s); int64_t __fennec_to = (int64_t)(%s);\n",
                        from, to);
                fprintf(g->out,
                        "    if (__fennec_from < (-2147483647LL - 1) || __fennec_from > 2147483647LL || "
                        "__fennec_to < (-2147483647LL - 1) || __fennec_to > 2147483647LL) "
                        "__fennec_runtime_error(\"for-range bounds out of range\", %d);\n",
                        s->line);
                fprintf(g->out,
                        "    for (int32_t %s = (int32_t)__fennec_from; %s < (int32_t)__fennec_to; %s++) {\n",
                        s->u.fr.var, s->u.fr.var, s->u.fr.var);
                for (int i = 0; i < s->u.fr.n; i++) gen_stmt(g, s->u.fr.body[i]);
                fprintf(g->out, "    } }\n");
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
                    long long lo = arm->is_negative ? -arm->ival : arm->ival;
                    if (arm->has_range)
                        cond = fmt("(__fennec_s >= %lld && __fennec_s %s %lld)",
                                   lo, arm->range_inclusive ? "<=" : "<", arm->hi);
                    else {
                        char *cv = arm->enum_type
                                       ? enum_const(arm->enum_type, arm->enum_item)
                                       : fmt("%lld", lo);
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
                    fprintf(g->out, "    default: {\n");
                } else if (arm->enum_type) {
                    char *c = enum_const(arm->enum_type, arm->enum_item);
                    fprintf(g->out, "    case %s: {\n", c);
                } else {
                    long long v = arm->is_negative ? -arm->ival : arm->ival;
                    fprintf(g->out, "    case %lld: {\n", v);
                }
                for (int j = 0; j < arm->nbody; j++) gen_stmt(g, arm->body[j]);
                fprintf(g->out, "        break;\n");
                fprintf(g->out, "    }\n");
            }
            fprintf(g->out, "    }\n");
            break;
        }

        case ST_ARENA:
            g->rt_arena = 1;
            g->rt_alloc = 1;
            g->rt_error = 1;
            fprintf(g->out, "    {\n");
            fprintf(g->out, "        __fennec_mem_node *__fennec_arena_mark "
                            "__attribute__((cleanup(__fennec_arena_cleanup))) = __fennec_mem_head;\n");
            fprintf(g->out, "        (void)__fennec_arena_mark;\n");
            for (int i = 0; i < s->u.arena_blk.n; i++)
                gen_stmt(g, s->u.arena_blk.body[i]);
            fprintf(g->out, "    }\n");
            break;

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

