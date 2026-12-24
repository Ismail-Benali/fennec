/* ------------------------------------------------------------------ */
/* Expression generation                                               */
/* ------------------------------------------------------------------ */

static char *gen_expr(CG *g, Expr *e);

static char *gen_index(CG *g, Expr *e) {
    Expr *base = e->u.index.base;
    Type *bt = base->vtype;
    char *idx = gen_expr(g, e->u.index.index);

    if (bt->kind == TY_ARRAY) {
        g->rt_index = 1;
        g->rt_error = 1;
        char *b = gen_expr(g, base);
        return fmt("(%s[__fennec_index(%s, %d, %d)])", b, idx, bt->len, e->line);
    }
    if (bt->kind == TY_STRING) {
        g->rt_str_at = 1;
        g->rt_strlen = 1;
        g->rt_error = 1;
        char *b = gen_expr(g, base);
        return fmt("__fennec_str_at(%s, %s, %d)", b, idx, e->line);
    }
    if (bt->kind == TY_PTR) {
        g->rt_deref = 1;
        g->rt_error = 1;
        char *b = gen_expr(g, base);
        return fmt("((__fennec_deref(%s, %d))[%s])", b, e->line, idx);
    }
    /* slice */
    g->rt_slice_index = 1;
    g->rt_error = 1;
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
        if (bt && bt->kind == TY_PTR && bt->elem->kind == TY_STRUCT) {
            g->rt_deref = 1;
            g->rt_error = 1;
            return fmt("(__fennec_deref(%s, %d))->%s", b, e->line, e->u.field.field);
        }
        return fmt("(%s).%s", b, e->u.field.field);
    }
    if (e->kind == EX_INDEX) return gen_index(g, e);
    if (e->kind == EX_UNARY && e->u.un.op == TK_STAR)
        return fmt("(*%s)", gen_expr(g, e->u.un.e));
    return xstrdup("/*not-lvalue*/");
}

static char *gen_asm_clobbers(Expr *e) {
    if (!e || e->kind != EX_STRING) return xstrdup("");
    char *copy = xstrdup(e->u.sval);
    char *out = xstrdup("");
    char *p = copy;
    while (*p) {
        char *start = p;
        while (*p && *p != ',') p++;
        char *end = p;
        if (*p == ',') p++;
        while (start < end && isspace((unsigned char)*start)) start++;
        while (end > start && isspace((unsigned char)end[-1])) end--;
        if (start < end) {
            char *tok = (char *)xmalloc((size_t)(end - start) + 1);
            memcpy(tok, start, (size_t)(end - start));
            tok[end - start] = '\0';
            char *next = fmt("%s%s\"%s\"", out, out[0] ? ", " : "", tok);
            free(tok);
            free(out);
            out = next;
        }
    }
    free(copy);
    return out;
}

static char *gen_builtin(CG *g, Expr *e, int *handled) {
    const char *name = e->u.call.name;
    Expr **a = e->u.call.args;
    *handled = 1;

    if (!strcmp(name, "len")) {
        Type *at = a[0]->vtype;
        if (at->kind == TY_STRING) {
            g->rt_strlen = 1;
            return fmt("((int32_t)__fennec_strlen(%s))", gen_expr(g, a[0]));
        }
        if (at->kind == TY_ARRAY) return fmt("%d", at->len);
        return fmt("((int)(%s).len)", gen_expr(g, a[0]));
    }
    if (!strcmp(name, "abs")) { g->rt_math = 1; return fmt("((int)fabs((double)(%s)))", gen_expr(g, a[0])); }
    if (!strcmp(name, "rand")) { g->rt_rand = 1; return xstrdup("rand()"); }
    if (!strcmp(name, "ord")) { g->rt_ord = 1; g->rt_error = 1; return fmt("__fennec_ord(%s)", gen_expr(g, a[0])); }
    if (!strcmp(name, "chr")) {
        g->rt_chr = 1; g->rt_alloc = 1; g->rt_error = 1;
        return fmt("__fennec_chr(%s)", gen_expr(g, a[0]));
    }
    if (!strcmp(name, "hex")) {
        g->rt_hex = 1; g->rt_alloc = 1; g->rt_strlen = 1; g->rt_error = 1;
        return fmt("__fennec_hex(%s)", gen_expr(g, a[0]));
    }
    if (!strcmp(name, "unhex")) {
        g->rt_unhex = 1; g->rt_alloc = 1; g->rt_strlen = 1; g->rt_error = 1;
        return fmt("__fennec_unhex(%s)", gen_expr(g, a[0]));
    }
    if (!strcmp(name, "b64")) {
        g->rt_b64 = 1; g->rt_alloc = 1; g->rt_strlen = 1; g->rt_error = 1;
        return fmt("__fennec_b64(%s)", gen_expr(g, a[0]));
    }
    if (!strcmp(name, "unb64")) {
        g->rt_unb64 = 1; g->rt_alloc = 1; g->rt_strlen = 1; g->rt_error = 1;
        return fmt("__fennec_unb64(%s)", gen_expr(g, a[0]));
    }
    if (!strcmp(name, "read_file")) { g->rt_file_read = 1; return fmt("__fennec_read_file(%s)", gen_expr(g, a[0])); }
    if (!strcmp(name, "write_file")) {
        g->rt_file_write = 1;
        return fmt("__fennec_write_file(%s, %s)", gen_expr(g, a[0]), gen_expr(g, a[1]));
    }
    if (!strcmp(name, "file_exists")) { g->rt_file_exists = 1; return fmt("__fennec_file_exists(%s)", gen_expr(g, a[0])); }
    if (!strcmp(name, "append_file")) {
        g->rt_file_append = 1;
        return fmt("__fennec_append_file(%s, %s)", gen_expr(g, a[0]), gen_expr(g, a[1]));
    }
    if (!strcmp(name, "set_allocator")) {
        g->rt_alloc = 1;
        return fmt("__fennec_set_alloc(%s, %s)", gen_expr(g, a[0]), gen_expr(g, a[1]));
    }
    if (!strcmp(name, "set_panic_hook"))
        return fmt("__fennec_set_panic(%s)", gen_expr(g, a[0]));
    if (!strcmp(name, "set_output")) {
        g->rt_output = 1;
        return fmt("__fennec_set_output(%s)", gen_expr(g, a[0]));
    }
    if (!strcmp(name, "atomic_load"))
        return fmt("__atomic_load_n(%s, __ATOMIC_SEQ_CST)", gen_expr(g, a[0]));
    if (!strcmp(name, "atomic_store"))
        return fmt("__atomic_store_n(%s, %s, __ATOMIC_SEQ_CST)",
                   gen_expr(g, a[0]), gen_expr(g, a[1]));
    if (!strcmp(name, "atomic_xchg"))
        return fmt("__atomic_exchange_n(%s, %s, __ATOMIC_SEQ_CST)",
                   gen_expr(g, a[0]), gen_expr(g, a[1]));
    if (!strcmp(name, "atomic_add"))
        return fmt("__atomic_fetch_add(%s, %s, __ATOMIC_SEQ_CST)",
                   gen_expr(g, a[0]), gen_expr(g, a[1]));
    if (!strcmp(name, "atomic_sub"))
        return fmt("__atomic_fetch_sub(%s, %s, __ATOMIC_SEQ_CST)",
                   gen_expr(g, a[0]), gen_expr(g, a[1]));
    if (!strcmp(name, "atomic_or"))
        return fmt("__atomic_fetch_or(%s, %s, __ATOMIC_SEQ_CST)",
                   gen_expr(g, a[0]), gen_expr(g, a[1]));
    if (!strcmp(name, "atomic_and"))
        return fmt("__atomic_fetch_and(%s, %s, __ATOMIC_SEQ_CST)",
                   gen_expr(g, a[0]), gen_expr(g, a[1]));
    if (!strcmp(name, "atomic_xor"))
        return fmt("__atomic_fetch_xor(%s, %s, __ATOMIC_SEQ_CST)",
                   gen_expr(g, a[0]), gen_expr(g, a[1]));
    if (!strcmp(name, "atomic_cas")) {
        int id = g->label++;
        char *pn = fmt("__fennec_cas_p_%d", id);
        char *en = fmt("__fennec_cas_e_%d", id);
        char *p = gen_expr(g, a[0]);
        char *exp = gen_expr(g, a[1]);
        char *want = gen_expr(g, a[2]);
        return fmt("__extension__ ({ __auto_type %s = (%s); "
                   "__typeof__(*%s) %s = (%s); "
                   "__atomic_compare_exchange_n(%s, &%s, (%s), 0, "
                   "__ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); %s; })",
                   pn, p, pn, en, exp, pn, en, want, en);
    }
    if (!strcmp(name, "atomic_fence"))
        return xstrdup("__atomic_thread_fence(__ATOMIC_SEQ_CST)");
    if (!strcmp(name, "asm")) {
        int n = e->u.call.nargs;
        if (n == 1)
            return fmt("__asm__ __volatile__(%s)", gen_expr(g, a[0]));
        if (n == 2)
            return fmt("__asm__ __volatile__(%s ::: %s)",
                       gen_expr(g, a[0]), gen_asm_clobbers(a[1]));
        if (n == 7 || n == 8) {
            int id = g->label++;
            char *pn = fmt("__fennec_asm_p_%d", id);
            char *on = fmt("__fennec_asm_o_%d", id);
            char *p2n = fmt("__fennec_asm_p2_%d", id);
            char *o2n = fmt("__fennec_asm_o2_%d", id);
            char *in = fmt("__fennec_asm_i_%d", id);
            char *clob2 = (n == 8) ? gen_asm_clobbers(a[7]) : xstrdup("");
            char *p = gen_expr(g, a[2]);
            char *p2 = gen_expr(g, a[4]);
            char *iv = gen_expr(g, a[6]);
            char *tpl = gen_expr(g, a[0]);
            char *out1 = gen_expr(g, a[1]);
            char *out2 = gen_expr(g, a[3]);
            char *in1 = gen_expr(g, a[5]);
            return fmt("__extension__ ({ __auto_type %s = (%s); "
                       "__typeof__(*%s) %s = *%s; "
                       "__auto_type %s = (%s); "
                       "__typeof__(*%s) %s = *%s; "
                       "__typeof__(*%s) %s = (%s); "
                       "__asm__ __volatile__(%s : %s(%s), %s(%s) : "
                       "%s(%s)%s); "
                       "*%s = %s; "
                       "*%s = %s; %s; })",
                       pn, p, pn, on, pn,
                       p2n, p2, p2n, o2n, p2n,
                       pn, in, iv,
                       tpl, out1, on, out2, o2n, in1, in,
                       clob2[0] ? fmt(" : %s", clob2) : "",
                       pn, on, p2n, o2n, on);
        }
        int id = g->label++;
        char *pn = fmt("__fennec_asm_p_%d", id);
        char *on = fmt("__fennec_asm_o_%d", id);
        char *in = fmt("__fennec_asm_i_%d", id);
        char *clob = (n == 6) ? gen_asm_clobbers(a[5]) : xstrdup("");
        char *p = gen_expr(g, a[2]);
        char *iv = gen_expr(g, a[4]);
        char *tpl = gen_expr(g, a[0]);
        char *out1 = gen_expr(g, a[1]);
        char *in1 = gen_expr(g, a[3]);
        return fmt("__extension__ ({ __auto_type %s = (%s); "
                   "__typeof__(*%s) %s = *%s; "
                   "__typeof__(*%s) %s = (%s); "
                   "__asm__ __volatile__(%s : %s(%s) : %s(%s)%s); "
                   "*%s = %s; %s; })",
                   pn, p, pn, on, pn, pn, in, iv,
                   tpl, out1, on, in1, in,
                   clob[0] ? fmt(" : %s", clob) : "",
                   pn, on, on);
    }
    if (!strcmp(name, "read_bytes")) { g->rt_file_read_bytes = 1; return fmt("__fennec_read_bytes(%s)", gen_expr(g, a[0])); }
    if (!strcmp(name, "write_bytes")) {
        g->rt_file_write_bytes = 1;
        char *p = gen_expr(g, a[0]);
        if (a[1]->vtype && a[1]->vtype->kind == TY_ARRAY) {
            char *d = gen_expr(g, a[1]);
            return fmt("__fennec_write_bytes(%s, (F_slice){ (void *)(%s), "
                       "(int32_t)(sizeof(%s) / sizeof((%s)[0])) })", p, d, d, d);
        }
        return fmt("__fennec_write_bytes(%s, %s)", p, gen_expr(g, a[1]));
    }
    if (!strcmp(name, "arg_count")) { g->rt_args = 1; return xstrdup("__fennec_arg_count()"); }
    if (!strcmp(name, "arg")) { g->rt_args = 1; return fmt("__fennec_arg(%s)", gen_expr(g, a[0])); }

    static const char *unary_math[] = {
        "sqrt","sin","cos","tan","asin","acos","atan","exp","log","log10",
        "floor","ceil","fabs", NULL };
    for (int i = 0; unary_math[i]; i++)
        if (!strcmp(name, unary_math[i])) {
            g->rt_math = 1;
            return fmt("%s((double)(%s))", name, gen_expr(g, a[0]));
        }

    static const char *binary_math[] = { "pow","atan2","fmod", NULL };
    for (int i = 0; binary_math[i]; i++)
        if (!strcmp(name, binary_math[i])) {
            g->rt_math = 1;
            return fmt("%s((double)(%s), (double)(%s))", name,
                       gen_expr(g, a[0]), gen_expr(g, a[1]));
        }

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
            return fmt("%lld", e->u.ival);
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
            if (e->u.un.op == TK_STAR) {
                g->rt_deref = 1;
                g->rt_error = 1;
                return fmt("(*__fennec_deref(%s, %d))", v, e->line);
            }
            if (e->u.un.op == TK_TILDE) return fmt("(~(%s))", v);
            if (e->u.un.op == TK_NOT) return fmt("!(%s)", v);
            if (e->u.un.op == TK_MINUS) {
                if (!g->const_mode && e->vtype && e->vtype->kind == TY_INT &&
                    e->vtype->is_signed) {
                    g->rt_error = 1;
                    return fmt("__fennec_neg(%s, %s, %d)", v, ctype(e->vtype), e->line);
                }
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
                if (op == TK_PLUS) {
                    g->rt_str_concat = 1;
                    g->rt_alloc = 1;
                    g->rt_error = 1;
                    g->rt_strlen = 1;
                    g->rt_memcpy = 1;
                    return fmt("__fennec_str_concat(%s, %s)", l, r);
                }
                g->rt_strcmp = 1;
                if (op == TK_EQ) return fmt("(strcmp(%s, %s) == 0)", l, r);
                if (op == TK_NEQ) return fmt("(strcmp(%s, %s) != 0)", l, r);
                if (op == TK_LT) return fmt("(strcmp(%s, %s) < 0)", l, r);
                if (op == TK_LE) return fmt("(strcmp(%s, %s) <= 0)", l, r);
                if (op == TK_GT) return fmt("(strcmp(%s, %s) > 0)", l, r);
                if (op == TK_GE) return fmt("(strcmp(%s, %s) >= 0)", l, r);
            }
            if (lt && rt && lt->kind == TY_INT && rt->kind == TY_INT) {
                if (op == TK_SLASH || op == TK_PERCENT) {
                    g->rt_error = 1;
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
                if (op == TK_SHL) { g->rt_error = 1; return fmt("__fennec_shl(%s, %s, %d)", l, r, e->line); }
                if (op == TK_SHR) { g->rt_error = 1; return fmt("__fennec_shr(%s, %s, %d)", l, r, e->line); }
                if (!g->const_mode &&
                    (op == TK_PLUS || op == TK_MINUS || op == TK_STAR) &&
                    e->vtype && e->vtype->kind == TY_INT && e->vtype->is_signed) {
                    g->rt_error = 1;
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
                if (pl->kind == TY_ARRAY) {
                    int id = g->label++;
                    char *rnx = fmt("__fennec_r_%d", id);
                    g->rt_memcpy = 1;
                    g->rt_memset = 1;
                    return fmt("__extension__ ({ %s %s; "
                               "memset(&%s, 0, sizeof %s); "
                               "%s.ok = %d; "
                               "memcpy(%s.%s, %s, sizeof %s.%s); "
                               "%s; })",
                               rn, rnx, rnx, rnx, rnx, ok, rnx, acc, v, rnx, acc, rnx);
                }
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
            int id = g->label++;
            char *tn = fmt("__fennec_t_%d", id);
            char *en = fmt("__fennec_e_%d", id);
            Expr *inner = e->u.attempt.e;
            Type *ot = inner->vtype;
            Type *ret = g->cur ? g->cur->ret : NULL;
            if (!ot || ot->kind != TY_RESULT || !ret || ret->kind != TY_RESULT)
                return xstrdup("0");
            char *tmp = result_name(ot);
            char *frt = result_name(ret);
            char *v = gen_expr(g, inner);
            if (ot->err->kind == TY_ARRAY) {
                g->rt_memcpy = 1;
                g->rt_memset = 1;
                return fmt("__extension__ ({ %s %s = %s; "
                           "if (!%s.ok) { %s %s; "
                           "memset(&%s, 0, sizeof %s); "
                           "memcpy(%s.err, %s.err, sizeof %s.err); "
                           "return %s; } "
                           "%s.val; })",
                           tmp, tn, v, tn, frt, en, en, en, en, tn, en, en, tn);
            }
            return fmt("__extension__ ({ %s %s = %s; "
                       "if (!%s.ok) return (%s){ .ok = 0, .err = %s.err }; "
                       "%s.val; })", tmp, tn, v, tn, frt, tn, tn);
        }

        case EX_INDEX:
            return gen_index(g, e);

        case EX_SLICE_RANGE: {
            g->rt_slice_view = 1;
            g->rt_error = 1;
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
                base->vtype->elem->kind == TY_STRUCT) {
                g->rt_deref = 1;
                g->rt_error = 1;
                return fmt("(__fennec_deref(%s, %d))->%s", b, e->line, e->u.field.field);
            }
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
                int id = g->label++;
                char *sn = fmt("__fennec_s_%d", id);
                g->rt_memcpy = 1;
                g->rt_memset = 1;
                char *buf = fmt("__extension__ ({ F_%s %s; "
                                "memset(&%s, 0, sizeof %s);",
                                e->u.slit.name, sn, sn, sn);
                for (int i = 0; i < e->u.slit.nfields; i++) {
                    Expr *fv = e->u.slit.fields[i].value;
                    char *v = gen_expr(g, fv);
                    char *nb;
                    if (fv->vtype && fv->vtype->kind == TY_ARRAY)
                        nb = fmt("%s memcpy(%s.%s, %s, sizeof %s.%s);",
                                 buf, sn, e->u.slit.fields[i].name, v,
                                 sn, e->u.slit.fields[i].name);
                    else
                        nb = fmt("%s %s.%s = %s;", buf, sn,
                                 e->u.slit.fields[i].name, v);
                    free(buf);
                    buf = nb;
                }
                char *r = fmt("%s %s; })", buf, sn);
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

