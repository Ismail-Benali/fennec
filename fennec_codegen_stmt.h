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

static void emit_pattern_bind(CG *g, const char *indent, const char *src,
                              Pattern *pat) {
    if (!pat || pat->kind == PAT_WILD) return;
    if (pat->kind == PAT_IDENT) {
        Type *t = pat->type;
        if (t && t->kind == TY_ARRAY) {
            g->rt_memcpy = 1;
            char *et = ctype(t->elem);
            fprintf(g->out, "%s%s %s[%d];\n", indent, et, pat->name, t->len);
            fprintf(g->out, "%smemcpy(%s, %s, sizeof %s);\n",
                    indent, pat->name, src, pat->name);
        } else {
            fprintf(g->out, "%s__typeof__(%s) %s = %s;\n",
                    indent, src, pat->name, src);
        }
        fprintf(g->out, "%s(void)%s;\n", indent, pat->name);
        return;
    }
    if (pat->kind == PAT_STRUCT) {
        for (int i = 0; i < pat->nfields; i++) {
            char *child = fmt("(%s).%s", src, pat->fields[i].name);
            emit_pattern_bind(g, indent, child, pat->fields[i].pattern);
        }
        return;
    }
    if (pat->kind == PAT_ARRAY) {
        for (int i = 0; i < pat->nelems; i++) {
            char *child = fmt("(%s)[%d]", src, i);
            emit_pattern_bind(g, indent, child, pat->elems[i]);
        }
    }
}

static void emit_result_bind(CG *g, const char *indent, const char *acc,
                             Type *pt, Pattern *pat, const char *mtmp) {
    (void)pt;
    if (!pat) return;
    char *src = fmt("%s.%s", mtmp, acc);
    emit_pattern_bind(g, indent, src, pat);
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
            Pattern *pat = s->u.let.pattern;
            int ident_pat = !pat || pat->kind == PAT_IDENT;
            if (!ident_pat) {
                if (pat->kind == PAT_WILD) {
                    char *init = gen_expr(g, s->u.let.init);
                    fprintf(g->out, "    (void)(%s);\n", init);
                    break;
                }
                int id = g->label++;
                char *tmp = fmt("__fennec_pat_%d", id);
                if (t->kind == TY_ARRAY) {
                    g->rt_memcpy = 1;
                    char *init = gen_expr(g, s->u.let.init);
                    char *et = ctype(t->elem);
                    fprintf(g->out, "    %s %s[%d];\n", et, tmp, t->len);
                    fprintf(g->out, "    memcpy(%s, %s, sizeof %s);\n",
                            tmp, init, tmp);
                } else {
                    char *ct = ctype(t);
                    char *init = gen_expr(g, s->u.let.init);
                    fprintf(g->out, "    %s %s = %s;\n", ct, tmp, init);
                }
                fprintf(g->out, "    (void)%s;\n", tmp);
                emit_pattern_bind(g, "    ", tmp, pat);
                break;
            }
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
                int id = g->label++;
                char *mname = fmt("__fennec_m_%d", id);
                char *v = gen_expr(g, s->u.iff.let_expr);
                char *cond = fmt("%s%s.ok", s->u.iff.let_kind == 1 ? "" : "!", mname);
                const char *acc = s->u.iff.let_kind == 1 ? "val" : "err";
                fprintf(g->out, "    { __typeof__(%s) %s = %s;\n", v, mname, v);
                emit_cond(g, "    if ", cond, " {\n");
                if (s->u.iff.let_bind) {
                    Type *rt = s->u.iff.let_expr->vtype;
                    Type *pt = s->u.iff.let_kind == 1 ? rt->elem : rt->err;
                    emit_result_bind(g, "        ", acc, pt, s->u.iff.let_bind, mname);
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
            emit_cond(g, "    if ", cond, " {\n");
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
                int id = g->label++;
                char *mname = fmt("__fennec_m_%d", id);
                char *v = gen_expr(g, s->u.wh.let_expr);
                char *stop = fmt("%s%s.ok", s->u.wh.let_kind == 1 ? "!" : "", mname);
                const char *acc = s->u.wh.let_kind == 1 ? "val" : "err";
                fprintf(g->out, "    for (;;) {\n");
                fprintf(g->out, "        __typeof__(%s) %s = %s;\n", v, mname, v);
                fprintf(g->out, "        if (%s) break;\n", stop);
                fprintf(g->out, "        {\n");
                if (s->u.wh.let_bind) {
                    Type *rt = s->u.wh.let_expr->vtype;
                    Type *pt = s->u.wh.let_kind == 1 ? rt->elem : rt->err;
                    emit_result_bind(g, "            ", acc, pt, s->u.wh.let_bind, mname);
                }
                for (int i = 0; i < s->u.wh.n; i++) gen_stmt(g, s->u.wh.body[i]);
                fprintf(g->out, "        }\n    }\n");
                break;
            }
            char *cond = gen_expr(g, s->u.wh.cond);
            emit_cond(g, "    while ", cond, " {\n");
            for (int i = 0; i < s->u.wh.n; i++) gen_stmt(g, s->u.wh.body[i]);
            fprintf(g->out, "    }\n");
            break;
        }
        case ST_FOR: {
            if (s->u.fr.is_range) {
                int id = g->label++;
                char *fromn = fmt("__fennec_from_%d", id);
                char *ton = fmt("__fennec_to_%d", id);
                char *from = gen_expr(g, s->u.fr.from);
                char *to = gen_expr(g, s->u.fr.to);
                g->rt_error = 1;
                fprintf(g->out,
                        "    { int64_t %s = (int64_t)(%s); int64_t %s = (int64_t)(%s);\n",
                        fromn, from, ton, to);
                fprintf(g->out,
                        "    if (%s < (-2147483647LL - 1) || %s > 2147483647LL || "
                        "%s < (-2147483647LL - 1) || %s > 2147483647LL) "
                        "__fennec_runtime_error(\"for-range bounds out of range\", %d);\n",
                        fromn, fromn, ton, ton, s->line);
                fprintf(g->out,
                        "    for (int32_t %s = (int32_t)%s; %s < (int32_t)%s; %s++) {\n",
                        s->u.fr.var, fromn, s->u.fr.var, ton, s->u.fr.var);
                for (int i = 0; i < s->u.fr.n; i++) gen_stmt(g, s->u.fr.body[i]);
                fprintf(g->out, "    } }\n");
                break;
            }
            int id = g->label++;
            char *itn = fmt("__fennec_it_%d", id);
            char *in = fmt("__fennec_i_%d", id);
            char *coll = gen_expr(g, s->u.fr.coll);
            char *et = ctype(s->u.fr.elem);
            if (s->u.fr.coll_is_slice)
                fprintf(g->out, "    { F_slice %s = %s;\n", itn, coll);
            else
                fprintf(g->out,
                        "    { F_slice %s = { (void *)(%s), "
                        "(int32_t)(sizeof(%s) / sizeof((%s)[0])) };\n",
                        itn, coll, coll, coll);
            fprintf(g->out,
                    "    for (int32_t %s = 0; %s < %s.len; %s++) {\n",
                    in, in, itn, in);
            fprintf(g->out, "        %s %s = ((%s *)%s.data)[%s];\n",
                    et, s->u.fr.var, et, itn, in);
            fprintf(g->out, "        (void)%s;\n", s->u.fr.var);
            for (int i = 0; i < s->u.fr.n; i++) gen_stmt(g, s->u.fr.body[i]);
            fprintf(g->out, "    }\n    }\n");
            break;
        }
        case ST_RETURN: {
            if (s->u.ret) {
                char *v = gen_expr(g, s->u.ret);
                if (g->ndefers) {
                    int id = g->label++;
                    char *rt = ctype(g->cur->ret ? g->cur->ret : type_int(32, 1));
                    char *retn = fmt("__fennec_ret_%d", id);
                    fprintf(g->out, "    { %s %s = %s;\n", rt, retn, v);
                    emit_defers(g);
                    fprintf(g->out, "    return %s; }\n", retn);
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
                            emit_cond(g, "    if ", gv, " {\n");
                        } else {
                            fprintf(g->out, "    {\n");
                        }
                        for (int j = 0; j < arm->nbody; j++) gen_stmt(g, arm->body[j]);
                        fprintf(g->out, "    }\n");
                    }
                    break;
                }
                int lbl = g->label++;
                char *mname = fmt("__fennec_m_%d", lbl);
                fprintf(g->out, "    { __typeof__(%s) %s = %s;\n", subj, mname, subj);
                for (int i = 0; i < s->u.match.narms; i++) {
                    MatchArm *arm = &s->u.match.arms[i];
                    if (arm->is_wild) {
                        if (arm->guard) {
                            char *gv = gen_expr(g, arm->guard);
                            emit_cond(g, "    if ", gv, " {\n");
                        } else {
                            fprintf(g->out, "    {\n");
                        }
                        for (int j = 0; j < arm->nbody; j++) gen_stmt(g, arm->body[j]);
                        fprintf(g->out, "    }\n");
                        continue;
                    }
                    char *cond = fmt("%s%s.ok", arm->result_kind == 1 ? "" : "!", mname);
                    const char *acc = arm->result_kind == 1 ? "val" : "err";
                    emit_cond(g, "    if ", cond, " {\n");
                    if (arm->bind) {
                        Type *rt = s->u.match.subject->vtype;
                        Type *pt = arm->result_kind == 1 ? rt->elem : rt->err;
                        emit_result_bind(g, "        ", acc, pt, arm->bind, mname);
                    }
                    if (arm->guard) {
                        char *gv = gen_expr(g, arm->guard);
                        emit_cond(g, "        if ", gv, " {\n");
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
                            emit_cond(g, "    if ", gv, " {\n");
                        } else {
                            fprintf(g->out, "    {\n");
                        }
                        for (int j = 0; j < arm->nbody; j++) gen_stmt(g, arm->body[j]);
                        fprintf(g->out, "    }\n");
                    }
                    break;
                }
                int lbl = g->label++;
                char *sname = fmt("__fennec_s_%d", lbl);
                fprintf(g->out, "    { __typeof__(%s) %s = %s;\n", subj, sname, subj);
                for (int i = 0; i < s->u.match.narms; i++) {
                    MatchArm *arm = &s->u.match.arms[i];
                    if (arm->is_wild) {
                        if (arm->guard) {
                            char *gv = gen_expr(g, arm->guard);
                            emit_cond(g, "    if ", gv, " {\n");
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
                        cond = fmt("(%s >= %lld && %s %s %lld)", sname, lo, sname,
                                   arm->range_inclusive ? "<=" : "<", arm->hi);
                    else {
                        char *cv = arm->enum_type
                                       ? enum_const(arm->enum_type, arm->enum_item)
                                       : fmt("%lld", lo);
                        cond = fmt("%s == %s", sname, cv);
                    }
                    if (arm->guard) {
                        char *gv = gen_expr(g, arm->guard);
                        fprintf(g->out, "    if (%s && %s) {\n", cond, gv);
                    } else {
                        emit_cond(g, "    if ", cond, " {\n");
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
            int id = g->label++;
            char *mark = fmt("__fennec_arena_mark_%d", id);
            fprintf(g->out, "    {\n");
            fprintf(g->out, "        __fennec_mem_node *%s "
                            "__attribute__((cleanup(__fennec_arena_cleanup))) = __fennec_mem_head;\n",
                    mark);
            fprintf(g->out, "        (void)%s;\n", mark);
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

