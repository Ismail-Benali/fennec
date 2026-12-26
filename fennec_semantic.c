#include "fennec.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* Type constructors                                                   */
/* ------------------------------------------------------------------ */

static Type *new_type(TypeKind k) {
    Type *t = (Type *)xmalloc(sizeof(Type));
    memset(t, 0, sizeof(*t));
    t->kind = k;
    return t;
}

Type *type_int(int bits, int is_signed) {
    Type *t = new_type(TY_INT);
    t->bits = bits;
    t->is_signed = is_signed;
    return t;
}
Type *type_float(int bits) {
    Type *t = new_type(TY_FLOAT);
    t->bits = bits;
    return t;
}
Type *type_bool(void)  { return new_type(TY_BOOL); }
Type *type_string(void){ return new_type(TY_STRING); }
Type *type_void(void)  { return new_type(TY_VOID); }

Type *type_array(Type *elem, int len) {
    Type *t = new_type(TY_ARRAY);
    t->elem = elem;
    t->len = len;
    return t;
}
Type *type_slice(Type *elem) {
    Type *t = new_type(TY_SLICE);
    t->elem = elem;
    return t;
}
Type *type_result(Type *ok, Type *err) {
    Type *t = new_type(TY_RESULT);
    t->elem = ok;
    t->err = err;
    return t;
}
Type *type_named(const char *name) {
    Type *t = new_type(TY_STRUCT);
    t->name = (char *)name;
    return t;
}
Type *type_ptr(Type *elem) {
    Type *t = new_type(TY_PTR);
    t->elem = elem;
    return t;
}
Type *type_ref(Type *elem, int ref_kind) {
    Type *t = type_ptr(elem);
    t->ref_kind = ref_kind;
    return t;
}
Type *type_null(void) { return new_type(TY_NULL); }
Type *type_fn(Type **params, int nparams, Type *ret) {
    Type *t = new_type(TY_FN);
    t->params = params;
    t->nparams = nparams;
    t->ret = ret;
    return t;
}

int type_equal(Type *a, Type *b) {
    if (!a || !b) return 0;
    if (a == b) return 1;
    if (a->kind != b->kind) return 0;
    switch (a->kind) {
        case TY_INT:    return a->bits == b->bits && a->is_signed == b->is_signed;
        case TY_FLOAT:  return a->bits == b->bits;
        case TY_ARRAY:  return a->len == b->len && type_equal(a->elem, b->elem);
        case TY_SLICE:  return type_equal(a->elem, b->elem);
        case TY_RESULT: return type_equal(a->elem, b->elem) && type_equal(a->err, b->err);
        case TY_STRUCT: return a->name && b->name && !strcmp(a->name, b->name);
        case TY_PTR:    return a->ref_kind == b->ref_kind && type_equal(a->elem, b->elem);
        case TY_FN: {
            if (!type_equal(a->ret, b->ret)) return 0;
            if (a->nparams != b->nparams) return 0;
            for (int i = 0; i < a->nparams; i++)
                if (!type_equal(a->params[i], b->params[i])) return 0;
            return 1;
        }
        case TY_NULL:   return 1;
        default:        return 1;
    }
}

const char *type_display(Type *t) {
    static char bufs[8][128];
    static int idx = 0;
    char *b = bufs[idx++ % 8];
    if (!t) { strcpy(b, "<none>"); return b; }
    switch (t->kind) {
        case TY_INT:
            if (t->bits == 32 && t->is_signed) snprintf(b, 128, "int");
            else snprintf(b, 128, "%c%d", t->is_signed ? 'i' : 'u', t->bits);
            break;
        case TY_FLOAT:  snprintf(b, 128, "f%d", t->bits); break;
        case TY_BOOL:   snprintf(b, 128, "bool"); break;
        case TY_STRING: snprintf(b, 128, "string"); break;
        case TY_VOID:   snprintf(b, 128, "void"); break;
        case TY_ARRAY:  snprintf(b, 128, "array<%s, %d>", type_display(t->elem), t->len); break;
        case TY_SLICE:  snprintf(b, 128, "slice<%s>", type_display(t->elem)); break;
        case TY_RESULT: snprintf(b, 128, "Result<%s, %s>",
                                 type_display(t->elem), type_display(t->err)); break;
        case TY_STRUCT: snprintf(b, 128, "%s", t->name ? t->name : "<struct>"); break;
        case TY_ENUM:   snprintf(b, 128, "enum %s", t->name ? t->name : "?"); break;
        case TY_PTR:
            if (t->ref_kind == 1)
                snprintf(b, 128, "ref<%s>", type_display(t->elem));
            else if (t->ref_kind == 2)
                snprintf(b, 128, "refmut<%s>", type_display(t->elem));
            else
                snprintf(b, 128, "ptr<%s>", type_display(t->elem));
            break;
        case TY_NULL:   snprintf(b, 128, "null"); break;
        case TY_FN: {
            size_t off = (size_t)snprintf(b, 128, "fn(");
            for (int i = 0; i < t->nparams && off < 127; i++) {
                if (i) off += (size_t)snprintf(b + off, 128 - off, ", ");
                off += (size_t)snprintf(b + off, 128 - off, "%s",
                                        type_display(t->params[i]));
            }
            if (off < 127)
                snprintf(b + off, 128 - off, ") -> %s", type_display(t->ret));
            break;
        }
    }
    return b;
}

/* ------------------------------------------------------------------ */
/* Context                                                             */
/* ------------------------------------------------------------------ */

typedef struct {
    char *name;
    Type *type;
    int id;        /* unique id for loan tracking */
    int ref_loan;  /* loan id authorising this reference variable, -1 if none */
    int prov_local;  /* slice provenance stored in this variable */
    int prov_arena;  /* arena depth of allocation stored in this variable */
    int arena_depth; /* arena nesting depth where this variable was declared */
} Sym;

#define PROV_LOCAL_STORAGE 1
#define PROV_LOCAL_SLICE   2
#define PROV_PARAM_SLICE   4
#define PROV_ALL           7

typedef struct {
    int active;
    int owner_sym; /* reference variable that owns the loan; 0 = temporary */
    int root_sym;  /* symbol id of the borrowed local */
    char *path;    /* dotted field path, NULL = whole object */
    int kind;      /* 1 = shared, 2 = mutable */
    int parent;    /* loan this one was reborrowed from, -1 if none */
    int line;      /* line where the borrow was created */
} Loan;

typedef struct {
    Program *prog;
    const char *file;
    Function *cur;
    Sym syms[4096];
    int nsyms;
    int next_sym_id;
    Loan *loans;
    int nloans;
    int loan_cap;
    int defer_access;
    int block_depth;
    int loop_depth;
    int switch_depth;
    int unsafe_depth;
    int kernel_mode;
    int arena_depth;
} Ctx;

/* ------------------------------------------------------------------ */
/* Lookups                                                             */
/* ------------------------------------------------------------------ */

static Sym *sym_find(Ctx *c, const char *name) {
    for (int i = c->nsyms - 1; i >= 0; i--)
        if (!strcmp(c->syms[i].name, name)) return &c->syms[i];
    return NULL;
}

static Sym *sym_find_id(Ctx *c, int id) {
    for (int i = c->nsyms - 1; i >= 0; i--)
        if (c->syms[i].id == id) return &c->syms[i];
    return NULL;
}

static char *path_join(const char *base, const char *field) {
    if (!base || !base[0]) return xstrdup(field);
    size_t n = strlen(base) + 1 + strlen(field) + 1;
    char *p = (char *)xmalloc(n);
    snprintf(p, n, "%s.%s", base, field);
    return p;
}

static int path_overlap(const char *a, const char *b) {
    if (!a || !b) return 1;
    size_t la = strlen(a), lb = strlen(b);
    if (la == lb) return !strcmp(a, b);
    if (la < lb) return !strncmp(a, b, la) && b[la] == '.';
    return !strncmp(b, a, lb) && a[lb] == '.';
}

static int loan_add(Ctx *c, int owner, int root, const char *path,
                    int kind, int parent, int line) {
    if (c->nloans >= c->loan_cap) {
        c->loan_cap = c->loan_cap ? c->loan_cap * 2 : 32;
        c->loans = (Loan *)xrealloc(c->loans,
                                    sizeof(Loan) * (size_t)c->loan_cap);
    }
    int id = c->nloans++;
    Loan *l = &c->loans[id];
    memset(l, 0, sizeof(*l));
    l->active = 1;
    l->owner_sym = owner;
    l->root_sym = root;
    l->path = path ? xstrdup(path) : NULL;
    l->kind = kind;
    l->parent = parent;
    l->line = line;
    return id;
}

static void clear_temp_loans(Ctx *c) {
    for (int i = 0; i < c->nloans; i++)
        if (c->loans[i].active && c->loans[i].owner_sym == 0)
            c->loans[i].active = 0;
}

static void clear_temp_loans_since(Ctx *c, int mark) {
    for (int i = mark; i < c->nloans; i++)
        if (c->loans[i].active && c->loans[i].owner_sym == 0)
            c->loans[i].active = 0;
}

static void loan_adopt(Ctx *c, int lid, int owner) {
    if (lid >= 0 && lid < c->nloans && c->loans[lid].active &&
        c->loans[lid].owner_sym == 0)
        c->loans[lid].owner_sym = owner;
}

static void scope_restore(Ctx *c, int mark) {
    for (int i = mark; i < c->nsyms; i++) {
        int sid = c->syms[i].id;
        for (int j = 0; j < c->nloans; j++)
            if (c->loans[j].active && c->loans[j].owner_sym == sid)
                c->loans[j].active = 0;
    }
    c->nsyms = mark;
}

static int loan_chain_contains(Ctx *c, int ancestor, int id) {
    int guard = 0;
    while (id >= 0 && id < c->nloans && guard++ < 10000) {
        if (id == ancestor) return 1;
        id = c->loans[id].parent;
    }
    return 0;
}

/* Names the generated C already uses, or that C reserves. A Fennec
   identifier is emitted verbatim (locals, parameters, struct fields),
   so it must not collide with these. */
static int is_c_reserved(const char *n) {
    static const char *words[] = {
        "auto","break","case","char","const","continue","default","do",
        "double","else","enum","extern","float","for","goto","if","inline",
        "int","long","register","restrict","return","short","signed",
        "sizeof","static","struct","switch","typedef","union","unsigned",
        "void","volatile","while","_Bool","_Complex","_Imaginary",
        "bool","true","false","NULL","Ok","Err",
        "printf","fprintf","sprintf","snprintf","strlen","strcmp","strncmp",
        "strcpy","strncpy","strcat","memcpy","memmove","memset","malloc",
        "calloc","realloc","free","exit","atexit","abort","stderr","stdout",
        "stdin","fopen","fclose","fread","fwrite","fseek","ftell","fflush",
        "fabs","sqrt","sin","cos","tan","asin","acos","atan","atan2","exp",
        "log","log10","floor","ceil","pow","fmod","rand","srand",
        "int8_t","int16_t","int32_t","int64_t","uint8_t","uint16_t",
        "uint32_t","uint64_t","size_t",
        NULL
    };
    for (int i = 0; words[i]; i++)
        if (!strcmp(n, words[i])) return 1;
    return 0;
}

static Sym *sym_add(Ctx *c, const char *name, Type *t, int line) {
    if (is_c_reserved(name))
        fennec_error(line, 1, c->file,
                     "'%s' is reserved (it is a C keyword or a runtime name)", name);
    if (sym_find(c, name))
        fennec_error(line, 1, c->file, "variable '%s' is already declared", name);
    if (c->nsyms >= (int)(sizeof(c->syms) / sizeof(c->syms[0])))
        fennec_error(line, 1, c->file, "too many variables in scope");
    Sym *s = &c->syms[c->nsyms++];
    s->name = (char *)name;
    s->type = t;
    s->id = ++c->next_sym_id;
    s->ref_loan = -1;
    s->prov_local = 0;
    s->prov_arena = 0;
    s->arena_depth = c->arena_depth;
    return s;
}

static Function *find_func(Ctx *c, const char *name) {
    for (int i = 0; i < c->prog->nfuncs; i++)
        if (!strcmp(c->prog->funcs[i]->name, name)) return c->prog->funcs[i];
    return NULL;
}

static StructDef *find_struct(Ctx *c, const char *name) {
    for (int i = 0; i < c->prog->nstructs; i++)
        if (!strcmp(c->prog->structs[i]->name, name)) return c->prog->structs[i];
    return NULL;
}

static int type_carries_prov(Ctx *c, Type *t, int depth) {
    if (!t || depth > 32) return 0;
    switch (t->kind) {
        case TY_STRING:
        case TY_SLICE:
            return 1;
        case TY_ARRAY:
        case TY_RESULT:
            return type_carries_prov(c, t->elem, depth + 1) ||
                   (t->kind == TY_RESULT && type_carries_prov(c, t->err, depth + 1));
        case TY_STRUCT: {
            StructDef *sd = find_struct(c, t->name);
            if (!sd) return 1;
            for (int i = 0; i < sd->nfields; i++)
                if (type_carries_prov(c, sd->fields[i].type, depth + 1))
                    return 1;
            return 0;
        }
        default:
            return 0;
    }
}

static void filter_value_prov(Ctx *c, Type *t, int *prov_local, int *prov_arena) {
    if (!prov_local || !prov_arena || type_carries_prov(c, t, 0)) return;
    *prov_local &= PROV_LOCAL_STORAGE;
    *prov_arena = 0;
}

static int type_has_string(Ctx *c, Type *t, int depth) {
    if (!t || depth > 32) return 0;
    switch (t->kind) {
        case TY_STRING:
            return 1;
        case TY_ARRAY:
        case TY_SLICE:
        case TY_RESULT:
            return type_has_string(c, t->elem, depth + 1) ||
                   (t->kind == TY_RESULT && type_has_string(c, t->err, depth + 1));
        case TY_STRUCT: {
            StructDef *sd = find_struct(c, t->name);
            if (!sd) return 0;
            for (int i = 0; i < sd->nfields; i++)
                if (type_has_string(c, sd->fields[i].type, depth + 1))
                    return 1;
            return 0;
        }
        default:
            return 0;
    }
}

static int type_has_slice(Ctx *c, Type *t, int depth) {
    if (!t || depth > 32) return 0;
    switch (t->kind) {
        case TY_SLICE:
            return 1;
        case TY_ARRAY:
        case TY_RESULT:
            return type_has_slice(c, t->elem, depth + 1) ||
                   (t->kind == TY_RESULT && type_has_slice(c, t->err, depth + 1));
        case TY_STRUCT: {
            StructDef *sd = find_struct(c, t->name);
            if (!sd) return 0;
            for (int i = 0; i < sd->nfields; i++)
                if (type_has_slice(c, sd->fields[i].type, depth + 1))
                    return 1;
            return 0;
        }
        default:
            return 0;
    }
}

static void check_escape(Ctx *c, Expr *e, Type *target, int target_depth,
                         int global_target, int line, const char *where) {
    if (!e || !type_carries_prov(c, target, 0)) return;
    if (e->prov_local & PROV_LOCAL_SLICE)
        fennec_error(line, 1, c->file,
                     "%s would let a slice escape the local storage it points to",
                     where);
    if (e->prov_arena > target_depth)
        fennec_error(line, 1, c->file,
                     "%s would let an arena-allocated value escape its arena block",
                     where);
    if (global_target && (e->prov_local & PROV_PARAM_SLICE))
        fennec_error(line, 1, c->file,
                     "%s would store a slice of caller-owned input outside the function",
                     where);
}

static Sym *lvalue_root_sym(Ctx *c, Expr *e) {
    if (!e) return NULL;
    switch (e->kind) {
        case EX_IDENT:
            return sym_find(c, e->u.name);
        case EX_FIELD:
            if (e->u.field.base && e->u.field.base->vtype &&
                e->u.field.base->vtype->kind != TY_PTR &&
                e->u.field.base->vtype->kind != TY_NULL)
                return lvalue_root_sym(c, e->u.field.base);
            return NULL;
        case EX_INDEX:
            if (e->u.index.base && e->u.index.base->vtype &&
                e->u.index.base->vtype->kind == TY_ARRAY)
                return lvalue_root_sym(c, e->u.index.base);
            return NULL;
        default:
            return NULL;
    }
}

static EnumDef *find_enum(Ctx *c, const char *name) {
    for (int i = 0; i < c->prog->nenums; i++)
        if (!strcmp(c->prog->enums[i]->name, name)) return c->prog->enums[i];
    return NULL;
}

static ConstDef *find_const(Ctx *c, const char *name) {
    for (int i = 0; i < c->prog->nconsts; i++)
        if (!strcmp(c->prog->consts[i]->name, name)) return c->prog->consts[i];
    return NULL;
}

static int enum_has_item(EnumDef *e, const char *item) {
    for (int i = 0; i < e->nitems; i++)
        if (!strcmp(e->items[i], item)) return 1;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Type resolution                                                     */
/* ------------------------------------------------------------------ */

static int is_ref_kind(Type *t) {
    return t && t->kind == TY_PTR && t->ref_kind != 0;
}

static Type *resolve_type(Ctx *c, Type *t, int line) {
    if (!t) return t;
    switch (t->kind) {
        case TY_ARRAY:
            t->elem = resolve_type(c, t->elem, line);
            if (t->elem->kind == TY_VOID)
                fennec_error(line, 1, c->file, "array element type cannot be void");
            if (t->elem->kind == TY_ARRAY)
                fennec_error(line, 1, c->file, "nested array types are not supported");
            if (is_ref_kind(t->elem))
                fennec_error(line, 1, c->file,
                             "arrays of references are not supported");
            return t;
        case TY_SLICE:
            t->elem = resolve_type(c, t->elem, line);
            if (t->elem->kind == TY_VOID)
                fennec_error(line, 1, c->file, "slice element type cannot be void");
            if (t->elem->kind == TY_ARRAY)
                fennec_error(line, 1, c->file, "a slice of arrays is not supported");
            if (is_ref_kind(t->elem))
                fennec_error(line, 1, c->file,
                             "slices of references are not supported");
            return t;
        case TY_RESULT: {
            t->elem = resolve_type(c, t->elem, line);
            t->err = resolve_type(c, t->err, line);
            Type *bad = NULL;
            if (t->elem->kind == TY_VOID) bad = t->elem;
            if (t->err->kind == TY_VOID) bad = t->err;
            if (bad)
                fennec_error(line, 1, c->file, "Result payload cannot be void");
            if (t->elem->kind == TY_FN || t->err->kind == TY_FN)
                fennec_error(line, 1, c->file,
                             "Result<%s, %s>: function-pointer payloads are not supported",
                             type_display(t->elem), type_display(t->err));
            if (is_ref_kind(t->elem) || is_ref_kind(t->err))
                fennec_error(line, 1, c->file,
                             "Result payloads cannot contain references");
            return t;
        }
        case TY_PTR:
            t->elem = resolve_type(c, t->elem, line);
            if (t->ref_kind != 0) {
                if (t->elem->kind == TY_VOID)
                    fennec_error(line, 1, c->file,
                                 "references to void are not supported");
                if (t->elem->kind == TY_ARRAY)
                    fennec_error(line, 1, c->file,
                                 "references to arrays are not supported");
                if (t->elem->kind == TY_FN)
                    fennec_error(line, 1, c->file,
                                 "references to function pointers are not supported");
                if (is_ref_kind(t->elem))
                    fennec_error(line, 1, c->file,
                                 "nested references are not supported");
                if (t->elem->kind == TY_RESULT)
                    fennec_error(line, 1, c->file,
                                 "references to Result are not supported");
            } else if (is_ref_kind(t->elem)) {
                fennec_error(line, 1, c->file,
                             "pointers to references are not supported");
            }
            return t;
        case TY_FN: {
            for (int i = 0; i < t->nparams; i++) {
                t->params[i] = resolve_type(c, t->params[i], line);
                if (t->params[i]->kind == TY_VOID)
                    fennec_error(line, 1, c->file,
                                 "fn parameter type cannot be void");
                if (t->params[i]->kind == TY_ARRAY)
                    fennec_error(line, 1, c->file,
                                 "fn parameter cannot be an array; use slice<T>");
                if (is_ref_kind(t->params[i]))
                    fennec_error(line, 1, c->file,
                                 "function pointer parameters cannot be references");
            }
            t->ret = resolve_type(c, t->ret, line);
            if (t->ret->kind == TY_ARRAY)
                fennec_error(line, 1, c->file,
                             "fn return type cannot be an array; use slice<T>");
            if (is_ref_kind(t->ret))
                fennec_error(line, 1, c->file,
                             "function pointer return type cannot be a reference");
            return t;
        }
        case TY_STRUCT:
            if (find_enum(c, t->name)) return type_int(32, 1);  /* enums are ints */
            if (find_struct(c, t->name)) return t;
            fennec_error(line, 1, c->file, "unknown type '%s'", t->name);
            return t;
        default:
            return t;
    }
}

/* ------------------------------------------------------------------ */
/* Type predicates                                                     */
/* ------------------------------------------------------------------ */

static int is_int(Type *t)    { return t && t->kind == TY_INT; }
static int is_bool(Type *t)   { return t && t->kind == TY_BOOL; }
static int is_string(Type *t) { return t && t->kind == TY_STRING; }
static int is_ptr(Type *t)    { return t && t->kind == TY_PTR; }
static int is_raw_ptr(Type *t){ return t && t->kind == TY_PTR && t->ref_kind == 0; }
static int is_ref(Type *t)    { return t && t->kind == TY_PTR && t->ref_kind != 0; }
static int is_null(Type *t)   { return t && t->kind == TY_NULL; }
static int is_numeric(Type *t) {
    return t && (t->kind == TY_INT || t->kind == TY_FLOAT || t->kind == TY_BOOL);
}
static int is_condition(Type *t) {
    return t && (t->kind == TY_INT || t->kind == TY_FLOAT || t->kind == TY_BOOL);
}

static const char *asm_target_name = NULL;

static int asm_constraint_modifier(unsigned char c);

void fennec_set_asm_target(const char *target) {
    asm_target_name = target;
}

static int asm_target_constraint_char(const char *target, unsigned char c) {
    if (c == 'r' || c == 'm' || c == 'o' || c == 'g' || c == 'X' ||
        c == 'i' || c == 'n' || c == 's' || c == 'p')
        return 1;
    if (!strcmp(target, "cortex-m3")) {
        return c == 'l' || c == 'h' || c == 'b' || c == 'k' ||
               c == 'I' || c == 'J' || c == 'K' || c == 'L' ||
               c == 'M' || c == 'G' || c == 'j';
    }
    if (!strcmp(target, "riscv32")) {
        return c == 'I' || c == 'J' || c == 'K' || c == 'L' ||
               c == 'A' || c == 'R' || c == 'S' || c == 'Q';
    }
    return 0;
}

static void asm_check_target_constraint(int line, const char *file, const char *s) {
    if (!asm_target_name) return;
    size_t i = 0;
    int alt = 0;
    while (s[i]) {
        if (alt == 0 && (s[i] == '=' || s[i] == '+')) i++;
        while (s[i] && asm_constraint_modifier((unsigned char)s[i])) i++;
        if (!s[i] || s[i] == ',')
            fennec_error(line, 1, file,
                         "asm() constraint must include a constraint letter");
        while (s[i] && s[i] != ',') {
            unsigned char c = (unsigned char)s[i];
            int ok = asm_target_constraint_char(asm_target_name, c);
            if (!ok && c >= '0' && c < '0' + FENNEC_ASM_MAX_OPERANDS)
                ok = 1; /* matching constraint digit */
            if (!ok)
                fennec_error(line, 1, file,
                             "asm() constraint '%c' is not allowed for target '%s'",
                             (int)c, asm_target_name);
            i++;
        }
        if (s[i] == ',') {
            i++;
            alt++;
        }
    }
}

static int asm_ascii_alpha(unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

static int asm_ascii_digit(unsigned char c) {
    return c >= '0' && c <= '9';
}

static int asm_hex_value(unsigned char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static char *asm_decode_string(const char *s, size_t *out_len) {
    size_t n = strlen(s);
    char *out = (char *)xmalloc(n + 1);
    size_t w = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c != '\\') {
            out[w++] = (char)c;
            continue;
        }
        i++;
        if (i >= n) {
            out[w++] = '\\';
            break;
        }
        c = (unsigned char)s[i];
        switch (c) {
            case '\n': break; /* line splice */
            case '\r':
                if (i + 1 < n && s[i + 1] == '\n') i++;
                break;
            case '\\': out[w++] = '\\'; break;
            case '\'': out[w++] = '\''; break;
            case '"':  out[w++] = '"'; break;
            case '?':  out[w++] = '?'; break;
            case 'a':  out[w++] = '\a'; break;
            case 'b':  out[w++] = '\b'; break;
            case 'f':  out[w++] = '\f'; break;
            case 'n':  out[w++] = '\n'; break;
            case 'r':  out[w++] = '\r'; break;
            case 't':  out[w++] = '\t'; break;
            case 'v':  out[w++] = '\v'; break;
            case 'x': {
                unsigned int v = 0;
                size_t start = i;
                while (i + 1 < n) {
                    int d = asm_hex_value((unsigned char)s[i + 1]);
                    if (d < 0) break;
                    i++;
                    v = (v << 4) | (unsigned int)d;
                }
                if (i == start) out[w++] = 'x';
                else out[w++] = (char)(v & 0xffu);
                break;
            }
            case 'u':
            case 'U': {
                size_t want = (c == 'u') ? 4 : 8;
                size_t start = i;
                unsigned long cp = 0;
                int ok = 1;
                for (size_t k = 0; k < want; k++) {
                    if (i + 1 >= n) { ok = 0; break; }
                    int d = asm_hex_value((unsigned char)s[i + 1]);
                    if (d < 0) { ok = 0; break; }
                    i++;
                    cp = (cp << 4) | (unsigned long)d;
                }
                if (!ok) {
                    i = start;
                    out[w++] = (char)c;
                } else if (cp < 0x80) {
                    out[w++] = (char)cp;
                } else {
                    out[w++] = (char)0x80;
                }
                break;
            }
            default:
                if (c >= '0' && c <= '7') {
                    unsigned int v = c - '0';
                    for (int k = 0; k < 2 && i + 1 < n; k++) {
                        unsigned char d = (unsigned char)s[i + 1];
                        if (d < '0' || d > '7') break;
                        i++;
                        v = (v << 3) | (unsigned int)(d - '0');
                    }
                    out[w++] = (char)(v & 0xffu);
                } else {
                    out[w++] = (char)c;
                }
                break;
        }
    }
    out[w] = '\0';
    *out_len = w;
    return out;
}

static int asm_clobber_char(unsigned char c) {
    return asm_ascii_alpha(c) || asm_ascii_digit(c) || c == '_';
}

static int asm_constraint_modifier(unsigned char c) {
    return c == '&' || c == '%' || c == '?' || c == '!' ||
           c == '#' || c == '*';
}

static void asm_check_clobbers(int line, const char *file, const char *s) {
    if (!*s)
        fennec_error(line, 1, file, "asm() clobber list must not be empty");
    const char *p = s;
    for (;;) {
        while (*p == ' ' || *p == '\t') p++;
        const char *start = p;
        while (*p && *p != ',') p++;
        const char *end = p;
        while (end > start && (end[-1] == ' ' || end[-1] == '\t')) end--;
        if (start == end)
            fennec_error(line, 1, file,
                         "asm() clobber list contains an empty entry");
        if (!(asm_ascii_alpha((unsigned char)*start) || *start == '_'))
            fennec_error(line, 1, file,
                         "asm() clobber name must start with a letter or '_'");
        for (const char *q = start + 1; q < end; q++)
            if (!asm_clobber_char((unsigned char)*q))
                fennec_error(line, 1, file,
                             "asm() clobber name contains an invalid character");
        if (*p == ',') {
            p++;
            continue;
        }
        break;
    }
}

static void asm_check_constraint(int line, const char *file, const char *s,
                                 int is_output) {
    if (!*s)
        fennec_error(line, 1, file, "asm() constraint must not be empty");
    size_t n = strlen(s);
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '\\')
            fennec_error(line, 1, file,
                         "asm() constraint must not contain escape sequences");
        if (c <= ' ' || c == 0x7f)
            fennec_error(line, 1, file,
                         "asm() constraint contains whitespace or control characters");
    }
    if (s[0] == ',' || s[n - 1] == ',' || strstr(s, ",,"))
        fennec_error(line, 1, file,
                     "asm() constraint contains an empty alternative");
    size_t i = 0;
    if (is_output) {
        if (s[0] != '=' && s[0] != '+')
            fennec_error(line, 1, file,
                         "asm() output constraint must start with '=' or '+'");
        i = 1;
    } else if (s[0] == '=' || s[0] == '+') {
        fennec_error(line, 1, file,
                     "asm() input constraint must not start with '=' or '+'");
    }
    while (s[i] && asm_constraint_modifier((unsigned char)s[i])) i++;
    if (!s[i] || s[i] == ',')
        fennec_error(line, 1, file,
                     "asm() constraint must include a constraint letter");
    asm_check_target_constraint(line, file, s);
}

static void asm_check_template(int line, const char *file, const char *s,
                               int nops) {
    size_t n = 0;
    char *decoded = asm_decode_string(s, &n);
    for (size_t k = 0; k < n; k++) {
        if ((unsigned char)decoded[k] == 0) {
            fennec_error(line, 1, file,
                         "asm() template must not contain a NUL byte");
        }
    }
    for (size_t i = 0; i < n; i++) {
        if (decoded[i] != '%') continue;
        i++;
        if (i >= n)
            fennec_error(line, 1, file,
                         "asm() template ends with a bare '%%'");
        if (decoded[i] == '%') continue;
        if (!asm_ascii_digit((unsigned char)decoded[i])) continue;
        long long idx = 0;
        while (i < n && asm_ascii_digit((unsigned char)decoded[i])) {
            if (idx < 1000000) idx = idx * 10 + (decoded[i] - '0');
            i++;
        }
        i--;
        if (idx >= nops)
            fennec_error(line, 1, file,
                         "asm() template references operand %%%lld but only %d operand(s) were supplied",
                         idx, nops);
    }
    free(decoded);
}

static int int_fits_literal(long long val, Type *to) {
    if (to->is_signed) {
        if (to->bits >= 64) return 1;
        long long hi = (1LL << (to->bits - 1)) - 1;
        long long lo = -(1LL << (to->bits - 1));
        return val >= lo && val <= hi;
    }
    if (val < 0) return 0;
    if (to->bits >= 64) return 1;
    unsigned long long hi = (1ULL << to->bits) - 1;
    return (unsigned long long)val <= hi;
}

static int assignable(Type *to, Type *from) {
    if (!to || !from) return 0;
    if (type_equal(to, from)) return 1;

    if (to->kind == TY_INT && from->kind == TY_INT)
        return to->bits >= from->bits;

    if (to->kind == TY_FLOAT && from->kind == TY_FLOAT)
        return to->bits >= from->bits;

    if (to->kind == TY_FLOAT && from->kind == TY_INT)
        return 1;   /* int widens to float */

    if (to->kind == TY_INT && from->kind == TY_BOOL)
        return 1;

    if (to->kind == TY_PTR && from->kind == TY_PTR) {
        if (to->ref_kind == from->ref_kind)
            return type_equal(to, from);
        if (to->ref_kind == 1 && from->ref_kind == 2)
            return type_equal(to->elem, from->elem);
        return 0;
    }
    if (to->kind == TY_PTR && from->kind == TY_NULL)
        return to->ref_kind == 0;
    if (to->kind == TY_NULL && from->kind == TY_NULL)
        return 1;

    return 0;
}

static Type *numeric_result(Type *a, Type *b) {
    if (a->kind == TY_FLOAT || b->kind == TY_FLOAT) {
        int bits = 32;
        if ((a->kind == TY_FLOAT && a->bits > bits)) bits = a->bits;
        if ((b->kind == TY_FLOAT && b->bits > bits)) bits = b->bits;
        return type_float(bits);
    }
    int bits = a->bits > b->bits ? a->bits : b->bits;
    int sign = a->is_signed && b->is_signed;
    return type_int(bits, sign);
}

/* ------------------------------------------------------------------ */
/* Expression checking                                                 */
/* ------------------------------------------------------------------ */

static Type *check_expr(Ctx *c, Expr *e);

static int is_result(Type *t) { return t && t->kind == TY_RESULT; }

static int is_lvalue_expr(Ctx *c, Expr *e) {
    if (!e) return 0;
    if (e->kind == EX_IDENT) return sym_find(c, e->u.name) != NULL;
    if (e->kind == EX_INDEX) return 1;
    if (e->kind == EX_UNARY && e->u.un.op == TK_STAR) return 1;
    if (e->kind == EX_FIELD) {
        if (e->u.field.base->kind == EX_IDENT) {
            Sym *s = sym_find(c, e->u.field.base->u.name);
            if (!s && find_enum(c, e->u.field.base->u.name)) return 0;
        }
        return e->u.field.base->kind != EX_CALL;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Borrow checker (lexical loans over local variables)                 */
/* ------------------------------------------------------------------ */

typedef struct {
    int valid;
    int root;       /* symbol id of the borrowed root local */
    char *path;     /* dotted field path, NULL = whole object */
    int via;        /* loan used to reach the place, -1 if direct */
    int ref_kind;   /* 0 direct, 1 shared ref, 2 mutable ref */
    int indexed;    /* path names an indexed container (no field append) */
} Target;

static void target_init(Target *t) {
    memset(t, 0, sizeof(*t));
    t->via = -1;
}

static int target_from_ref_loan(Ctx *c, int lid, int ref_kind, Target *out) {
    if (lid < 0 || lid >= c->nloans || !c->loans[lid].active) return 0;
    Loan *l = &c->loans[lid];
    out->valid = 1;
    out->root = l->root_sym;
    out->path = l->path ? xstrdup(l->path) : NULL;
    out->via = lid;
    out->ref_kind = ref_kind;
    out->indexed = 0;
    return 1;
}

static int target_of_lvalue(Ctx *c, Expr *e, Target *out) {
    target_init(out);
    if (!e) return 0;

    if (e->kind == EX_IDENT) {
        Sym *s = sym_find(c, e->u.name);
        if (!s || is_ref_kind(s->type)) return 0;
        out->valid = 1;
        out->root = s->id;
        return 1;
    }

    if (e->kind == EX_UNARY && e->u.un.op == TK_STAR) {
        Type *ot = e->u.un.e->vtype;
        if (ot && is_ref_kind(ot))
            return target_from_ref_loan(c, e->u.un.e->ref_loan_id,
                                        ot->ref_kind, out);
        return 0;   /* raw pointer dereference is untracked */
    }

    if (e->kind == EX_FIELD) {
        Expr *base = e->u.field.base;
        if (base->kind == EX_IDENT && !sym_find(c, base->u.name) &&
            find_enum(c, base->u.name))
            return 0;
        Type *bt = base->vtype;
        if (bt && bt->kind == TY_PTR && bt->elem && bt->elem->kind == TY_STRUCT) {
            if (!is_ref_kind(bt)) return 0;   /* raw pointer is untracked */
            int lid = base->ref_loan_id;
            Target tmp;
            if (!target_from_ref_loan(c, lid, bt->ref_kind, &tmp))
                return 0;
            Target *t = out;
            *t = tmp;
            t->path = path_join(tmp.path, e->u.field.field);
            return 1;
        }
        Target b;
        if (!target_of_lvalue(c, base, &b)) return 0;
        *out = b;
        out->valid = 1;
        if (!b.indexed)
            out->path = path_join(b.path, e->u.field.field);
        return 1;
    }

    if (e->kind == EX_INDEX) {
        Expr *base = e->u.index.base;
        if (base->vtype && is_raw_ptr(base->vtype)) return 0;
        Target b;
        if (!target_of_lvalue(c, base, &b)) return 0;
        *out = b;
        out->indexed = 1;
        return 1;
    }

    return 0;
}

static int lvalue_is_mutable(Ctx *c, Expr *e) {
    if (!e) return 0;
    if (e->kind == EX_IDENT) {
        Sym *s = sym_find(c, e->u.name);
        if (!s || is_ref_kind(s->type)) return 0;
        return 1;
    }
    if (e->kind == EX_UNARY && e->u.un.op == TK_STAR) {
        Type *ot = e->u.un.e->vtype;
        if (!ot || ot->kind != TY_PTR) return 0;
        if (ot->ref_kind == 0) return 1;   /* raw pointer write is unchecked */
        return ot->ref_kind == 2;
    }
    if (e->kind == EX_INDEX) {
        Type *bt = e->u.index.base->vtype;
        if (!bt) return 0;
        if (bt->kind == TY_STRING) return 0;
        if (bt->kind == TY_PTR) return bt->ref_kind == 0;
        return lvalue_is_mutable(c, e->u.index.base);
    }
    if (e->kind == EX_FIELD) {
        Expr *base = e->u.field.base;
        if (base->kind == EX_IDENT && !sym_find(c, base->u.name) &&
            find_enum(c, base->u.name))
            return 0;
        Type *bt = base->vtype;
        if (bt && bt->kind == TY_PTR) {
            if (bt->ref_kind == 0) return 1;   /* raw pointer field */
            return bt->ref_kind == 2;
        }
        return lvalue_is_mutable(c, base);
    }
    return 0;
}

static void check_access(Ctx *c, Target *t, int is_write, int line) {
    if (!t->valid) return;
    if (is_write && t->ref_kind == 1)
        fennec_error(line, 1, c->file,
                     "cannot modify a value through a shared reference");
    for (int i = 0; i < c->nloans; i++) {
        Loan *l = &c->loans[i];
        if (!l->active) continue;
        if (t->via >= 0 && loan_chain_contains(c, i, t->via)) continue;
        if (l->root_sym != t->root) continue;
        if (!path_overlap(l->path, t->path)) continue;
        if (!is_write && l->kind == 1) continue;
        Sym *rs = sym_find_id(c, l->root_sym);
        const char *nm = rs ? rs->name : "value";
        if (!is_write)
            fennec_error(line, 1, c->file,
                         "cannot use '%s' while it is mutably borrowed (line %d)",
                         nm, l->line);
        fennec_error(line, 1, c->file,
                     "cannot modify '%s' while it is %s (line %d)",
                     nm, l->kind == 1 ? "borrowed" : "mutably borrowed", l->line);
    }
}

static void check_borrow_conflict(Ctx *c, Target *t, int kind, int line) {
    for (int i = 0; i < c->nloans; i++) {
        Loan *l = &c->loans[i];
        if (!l->active) continue;
        if (t->via >= 0 && loan_chain_contains(c, i, t->via)) continue;
        if (l->root_sym != t->root) continue;
        if (!path_overlap(l->path, t->path)) continue;
        if (kind == 1 && l->kind == 1) continue;
        Sym *rs = sym_find_id(c, l->root_sym);
        const char *nm = rs ? rs->name : "value";
        if (kind == 1)
            fennec_error(line, 1, c->file,
                         "cannot borrow '%s' as shared because it is already "
                         "mutably borrowed (line %d)", nm, l->line);
        fennec_error(line, 1, c->file,
                     "cannot borrow '%s' as mutable because it is already %s "
                     "(line %d)", nm,
                     l->kind == 1 ? "borrowed as shared" : "mutably borrowed",
                     l->line);
    }
}

static void check_write_expr(Ctx *c, Expr *l, int line) {
    Target t;
    if (!target_of_lvalue(c, l, &t)) return;
    check_access(c, &t, 1, line);
}

static int is_lvalue_chain(Expr *e) {
    if (!e) return 0;
    if (e->kind == EX_IDENT) return 1;
    if (e->kind == EX_FIELD) return is_lvalue_chain(e->u.field.base);
    if (e->kind == EX_INDEX) return is_lvalue_chain(e->u.index.base);
    if (e->kind == EX_UNARY && e->u.un.op == TK_STAR) return 1;
    return 0;
}

/* Check an expression that must have `expected` (from the surrounding
   declaration, parameter or return type). This is what lets Ok(...)/Err(...)
   infer their Result<T,E> type. A plain expression is checked normally and
   then required to be assignable. */
static Type *check_expr_expected(Ctx *c, Expr *e, Type *expected) {
    if (e->kind == EX_INT && expected && expected->kind == TY_INT) {
        if (!int_fits_literal(e->u.ival, expected))
            fennec_error(e->line, 1, c->file,
                         "literal does not fit in %s", type_display(expected));
        e->vtype = expected;
        return expected;
    }
    if (e->kind == EX_CALL &&
        (!strcmp(e->u.call.name, "Ok") || !strcmp(e->u.call.name, "Err"))) {
        int is_ok = !strcmp(e->u.call.name, "Ok");
        const char *what = is_ok ? "Ok" : "Err";
        if (!expected || expected->kind != TY_RESULT)
            fennec_error(e->line, 1, c->file,
                         "%s(...) needs a Result context (annotate the variable "
                         "or return type)", what);
        if (e->u.call.nargs != 1)
            fennec_error(e->line, 1, c->file, "%s() takes 1 argument", what);
        Type *payload = is_ok ? expected->elem : expected->err;
        check_expr_expected(c, e->u.call.args[0], payload);
        e->prov_local = e->u.call.args[0]->prov_local;
        e->prov_arena = e->u.call.args[0]->prov_arena;
        e->vtype = expected;
        return e->vtype;
    }

    Type *t = check_expr(c, e);
    if (expected && !assignable(expected, t))
        fennec_error(e->line, 1, c->file,
                     "expected %s, got %s", type_display(expected), type_display(t));
    return t;
}

static Type *check_array_literal(Ctx *c, Expr *e) {
    if (e->u.arr.n == 0)
        fennec_error(e->line, 1, c->file, "array literal needs at least one element");

    Type *elem = NULL;
    int len;
    if (e->u.arr.repeat >= 0) {
        len = e->u.arr.repeat;
        elem = check_expr(c, e->u.arr.items[0]);
    } else {
        len = e->u.arr.n;
        elem = check_expr(c, e->u.arr.items[0]);
        for (int i = 1; i < e->u.arr.n; i++) {
            Type *t = check_expr(c, e->u.arr.items[i]);
            if (!type_equal(elem, t))
                fennec_error(e->line, 1, c->file,
                             "array elements must have the same type (%s vs %s)",
                             type_display(elem), type_display(t));
        }
    }
    if (elem->kind == TY_VOID || elem->kind == TY_ARRAY)
        fennec_error(e->line, 1, c->file, "unsupported array element type");
    if (is_ref_kind(elem))
        fennec_error(e->line, 1, c->file, "arrays of references are not supported");
    for (int i = 0; i < e->u.arr.n; i++) {
        e->prov_local |= e->u.arr.items[i]->prov_local & (PROV_LOCAL_SLICE | PROV_PARAM_SLICE);
        if (e->u.arr.items[i]->prov_arena > e->prov_arena)
            e->prov_arena = e->u.arr.items[i]->prov_arena;
    }
    e->vtype = type_array(elem, len);
    return e->vtype;
}

static void check_format_args(Ctx *c, Expr **args, int n, int line,
                            const char *what);

static void kernel_forbid(Ctx *c, int line, const char *what, const char *why) {
    fennec_error(line, 1, c->file,
                 "'%s' is not available in the kernel profile (%s)", what, why);
}

static void call_prov(Ctx *c, Expr *e, Type *ret, int reject_arena_args,
                      int may_alloc_in_arena) {
    int n = e->u.call.nargs;
    if (reject_arena_args) {
        for (int i = 0; i < n; i++)
            if (e->u.call.args[i]->prov_arena > 0)
                fennec_error(e->line, 1, c->file,
                             "arena-allocated argument passed to '%s()'; the "
                             "callee may retain it past the arena block",
                             e->u.call.name);
    }
    if (!type_carries_prov(c, ret, 0)) return;
    for (int i = 0; i < n; i++) {
        e->prov_local |= e->u.call.args[i]->prov_local &
                         (PROV_LOCAL_SLICE | PROV_PARAM_SLICE);
        if (e->u.call.args[i]->prov_arena > e->prov_arena)
            e->prov_arena = e->u.call.args[i]->prov_arena;
    }
    if (may_alloc_in_arena && c->arena_depth > 0 && type_has_string(c, ret, 0) &&
        e->prov_arena < c->arena_depth)
        e->prov_arena = c->arena_depth;
}

static Type *check_call(Ctx *c, Expr *e) {
    const char *name = e->u.call.name;
    int n = e->u.call.nargs;

    if (!strcmp(name, "Ok") || !strcmp(name, "Err"))
        fennec_error(e->line, 1, c->file,
                     "%s(...) needs a Result context (annotate the variable or "
                     "return type)", name);

    if (c->kernel_mode) {
        if (!strcmp(name, "printf"))
            kernel_forbid(c, e->line, "printf()",
                          "use an extern kernel logging function");
        if (!strcmp(name, "set_allocator"))
            kernel_forbid(c, e->line, "set_allocator()", "no dynamic allocation");
        if (!strcmp(name, "set_panic_hook"))
            kernel_forbid(c, e->line, "set_panic_hook()",
                          "override the weak fennec_kernel_panic hook instead");
        if (!strcmp(name, "set_output"))
            kernel_forbid(c, e->line, "set_output()",
                          "no runtime output; use extern kernel logging");
        if (!strcmp(name, "arg") || !strcmp(name, "arg_count"))
            kernel_forbid(c, e->line, name, "program arguments are unavailable");
        if (!strcmp(name, "rand"))
            kernel_forbid(c, e->line, "rand()", "no runtime randomness");
        static const char *kernel_alloc_helpers[] = {
            "chr", "hex", "unhex", "b64", "unb64", NULL };
        for (int i = 0; kernel_alloc_helpers[i]; i++)
            if (!strcmp(name, kernel_alloc_helpers[i]))
                kernel_forbid(c, e->line, name,
                              "allocating helper requires the runtime arena");
        static const char *kernel_file_helpers[] = {
            "read_file", "write_file", "file_exists", "append_file",
            "read_bytes", "write_bytes", NULL };
        for (int i = 0; kernel_file_helpers[i]; i++)
            if (!strcmp(name, kernel_file_helpers[i]))
                kernel_forbid(c, e->line, name, "file I/O is disabled");
    }

    Function *f = find_func(c, name);
    if (f) {
        if (f->is_variadic) {
            if (n < f->nparams)
                fennec_error(e->line, 1, c->file,
                             "%s() expects at least %d argument(s), got %d",
                             name, f->nparams, n);
            for (int i = 0; i < f->nparams; i++)
                check_expr_expected(c, e->u.call.args[i], f->params[i].type);
            for (int i = f->nparams; i < n; i++)
                check_expr(c, e->u.call.args[i]);
            if (f->is_extern && !strcmp(name, "printf") && n >= 1 &&
                e->u.call.args[0]->kind == EX_STRING)
                check_format_args(c, e->u.call.args, n, e->line, "printf()");
        } else {
            if (n != f->nparams)
                fennec_error(e->line, 1, c->file, "%s() expects %d argument(s), got %d",
                             name, f->nparams, n);
            for (int i = 0; i < n; i++)
                check_expr_expected(c, e->u.call.args[i], f->params[i].type);
        }
        e->vtype = f->ret ? f->ret : type_int(32, 1);
        if (f->is_extern)
            for (int i = 0; i < n; i++)
                if (e->u.call.args[i]->prov_local &
                    (PROV_LOCAL_SLICE | PROV_PARAM_SLICE))
                    fennec_error(e->line, 1, c->file,
                                 "extern function '%s' must not receive a slice "
                                 "whose backing storage cannot outlive the call",
                                 name);
        call_prov(c, e, e->vtype, 1, !f->is_extern);
        return e->vtype;
    }

    Sym *vs = sym_find(c, name);
    if (vs) {
        if (vs->type->kind != TY_FN)
            fennec_error(e->line, 1, c->file,
                         "'%s' is not a function (type %s)", name, type_display(vs->type));
        Type *ft = vs->type;
        if (n != ft->nparams)
            fennec_error(e->line, 1, c->file, "%s() expects %d argument(s), got %d",
                         name, ft->nparams, n);
        for (int i = 0; i < n; i++)
            check_expr_expected(c, e->u.call.args[i], ft->params[i]);
        e->u.call.is_indirect = 1;
        e->vtype = ft->ret;
        call_prov(c, e, e->vtype, 1, 1);
        return e->vtype;
    }

    /* builtins */
    if (!strcmp(name, "set_allocator")) {
        if (n != 2) fennec_error(e->line, 1, c->file, "set_allocator() takes 2 arguments");
        Type *vp = type_ptr(type_void());
        Type **pa = (Type **)xrealloc(NULL, sizeof(Type *));
        pa[0] = type_int(64, 0);
        Type *fa = type_fn(pa, 1, vp);
        Type **pd = (Type **)xrealloc(NULL, sizeof(Type *));
        pd[0] = vp;
        Type *fd = type_fn(pd, 1, type_void());
        check_expr_expected(c, e->u.call.args[0], fa);
        check_expr_expected(c, e->u.call.args[1], fd);
        e->vtype = type_void();
        return e->vtype;
    }
    if (!strcmp(name, "set_panic_hook")) {
        if (n != 1) fennec_error(e->line, 1, c->file, "set_panic_hook() takes 1 argument");
        Type **ph = (Type **)xrealloc(NULL, sizeof(Type *) * 2);
        ph[0] = type_string();
        ph[1] = type_int(32, 1);
        check_expr_expected(c, e->u.call.args[0], type_fn(ph, 2, type_void()));
        e->vtype = type_void();
        return e->vtype;
    }
    if (!strcmp(name, "set_output")) {
        if (n != 1) fennec_error(e->line, 1, c->file, "set_output() takes 1 argument");
        Type **ph = (Type **)xrealloc(NULL, sizeof(Type *));
        ph[0] = type_string();
        check_expr_expected(c, e->u.call.args[0], type_fn(ph, 1, type_void()));
        e->vtype = type_void();
        return e->vtype;
    }
    if (!strcmp(name, "atomic_load") || !strcmp(name, "atomic_store") ||
        !strcmp(name, "atomic_xchg") || !strcmp(name, "atomic_add") ||
        !strcmp(name, "atomic_sub") || !strcmp(name, "atomic_or") ||
        !strcmp(name, "atomic_and") || !strcmp(name, "atomic_xor") ||
        !strcmp(name, "atomic_cas") || !strcmp(name, "atomic_fence")) {
        if (c->unsafe_depth == 0)
            fennec_error(e->line, 1, c->file,
                         "'%s' is a raw operation; put it in an 'unsafe' block", name);
        if (!strcmp(name, "atomic_fence")) {
            if (n != 0)
                fennec_error(e->line, 1, c->file, "atomic_fence() takes no arguments");
            e->vtype = type_void();
            return e->vtype;
        }
        int is_cas = !strcmp(name, "atomic_cas");
        int is_store = !strcmp(name, "atomic_store");
        int expects = is_cas ? 3 : (is_store || strcmp(name, "atomic_load") != 0 ? 2 : 1);
        if (n != expects)
            fennec_error(e->line, 1, c->file, "%s() takes %d argument(s)", name, expects);
        Type *pt = check_expr(c, e->u.call.args[0]);
        if (!is_raw_ptr(pt))
            fennec_error(e->line, 1, c->file, "%s() expects a raw pointer as its first argument", name);
        Type *et = pt->elem;
        int atomic_ok = (et->kind == TY_INT && (et->bits == 8 || et->bits == 16 ||
                                                et->bits == 32 || et->bits == 64)) ||
                        et->kind == TY_BOOL || et->kind == TY_PTR;
        if (!atomic_ok)
            fennec_error(e->line, 1, c->file,
                         "%s() supports 8/16/32/64-bit integers, bool, or pointers", name);
        int int_only = !strcmp(name, "atomic_add") || !strcmp(name, "atomic_sub") ||
                       !strcmp(name, "atomic_or") || !strcmp(name, "atomic_and") ||
                       !strcmp(name, "atomic_xor");
        if (int_only && et->kind != TY_INT)
            fennec_error(e->line, 1, c->file, "%s() expects an integer pointer", name);
        for (int i = 1; i < n; i++)
            check_expr_expected(c, e->u.call.args[i], et);
        e->vtype = is_store ? type_void() : et;
        return e->vtype;
    }
    if (!strcmp(name, "asm")) {
        if (n < 1)
            fennec_error(e->line, 1, c->file, "asm() takes at least 1 argument");
        if (c->unsafe_depth == 0)
            fennec_error(e->line, 1, c->file,
                         "'asm' is a raw operation; put it in an 'unsafe' block");
        if (e->u.call.args[0]->kind != EX_STRING)
            fennec_error(e->line, 1, c->file, "asm() expects a template string literal");
        if (n == 1) {
            asm_check_template(e->line, c->file, e->u.call.args[0]->u.sval, 0);
            e->vtype = type_void();
            return e->vtype;
        }
        if (e->u.call.args[1]->kind != EX_STRING)
            fennec_error(e->line, 1, c->file,
                         "asm() expects a clobber or constraint string literal");
        if (n == 2) {
            asm_check_clobbers(e->line, c->file, e->u.call.args[1]->u.sval);
            asm_check_template(e->line, c->file, e->u.call.args[0]->u.sval, 0);
            e->vtype = type_void();
            return e->vtype;
        }
        int has_clobber = (n % 2 == 0);
        int pair_end = has_clobber ? n - 1 : n;
        int nops = (pair_end - 1) / 2;
        if (nops > FENNEC_ASM_MAX_OPERANDS)
            fennec_error(e->line, 1, c->file,
                         "asm() supports at most %d outputs and %d inputs",
                         FENNEC_ASM_MAX_OUTPUTS, FENNEC_ASM_MAX_INPUTS);
        if (has_clobber) {
            Expr *ce = e->u.call.args[pair_end];
            if (ce->kind != EX_STRING)
                fennec_error(e->line, 1, c->file,
                             "asm() expects a clobber string literal");
            asm_check_clobbers(e->line, c->file, ce->u.sval);
        }
        int nout = 0;
        int nin = 0;
        int seen_input = 0;
        Type *elem = NULL;
        for (int i = 0; i < nops; i++) {
            Expr *ce = e->u.call.args[1 + 2 * i];
            Expr *ve = e->u.call.args[2 + 2 * i];
            if (ce->kind != EX_STRING)
                fennec_error(e->line, 1, c->file,
                             "asm() operand constraints must be string literals");
            const char *cs = ce->u.sval;
            int is_out = (cs[0] == '=' || cs[0] == '+');
            asm_check_constraint(e->line, c->file, cs, is_out);
            if (is_out) {
                if (seen_input)
                    fennec_error(e->line, 1, c->file,
                                 "asm() outputs must precede inputs");
                if (nout >= FENNEC_ASM_MAX_OUTPUTS)
                    fennec_error(e->line, 1, c->file,
                                 "asm() supports at most %d outputs",
                                 FENNEC_ASM_MAX_OUTPUTS);
                Type *pt = check_expr(c, ve);
                if (!is_raw_ptr(pt) || !pt->elem || pt->elem->kind == TY_VOID)
                    fennec_error(e->line, 1, c->file,
                                 "asm() output operand must be a non-void raw pointer");
                if (!elem)
                    elem = pt->elem;
                else if (!type_equal(elem, pt->elem))
                    fennec_error(e->line, 1, c->file,
                                 "asm() output operands must have the same type");
                nout++;
            } else {
                if (nout == 0)
                    fennec_error(e->line, 1, c->file,
                                 "asm() operand list must start with an output constraint");
                if (nin >= FENNEC_ASM_MAX_INPUTS)
                    fennec_error(e->line, 1, c->file,
                                 "asm() supports at most %d inputs",
                                 FENNEC_ASM_MAX_INPUTS);
                seen_input = 1;
                check_expr_expected(c, ve, elem);
                nin++;
            }
        }
        if (nout == 0)
            fennec_error(e->line, 1, c->file,
                         "asm() requires at least one output operand");
        asm_check_template(e->line, c->file, e->u.call.args[0]->u.sval,
                           nout + nin);
        e->vtype = elem;
        return e->vtype;
    }
    if (!strcmp(name, "len")) {
        if (n != 1) fennec_error(e->line, 1, c->file, "len() takes 1 argument");
        Type *at = check_expr(c, e->u.call.args[0]);
        if (at->kind != TY_STRING && at->kind != TY_ARRAY && at->kind != TY_SLICE)
            fennec_error(e->line, 1, c->file, "len() expects a string, array or slice");
        e->vtype = type_int(32, 1);
        return e->vtype;
    }
    if (!strcmp(name, "abs")) {
        if (c->kernel_mode)
            kernel_forbid(c, e->line, "abs()", "requires libm");
        if (n != 1) fennec_error(e->line, 1, c->file, "abs() takes 1 argument");
        Type *at = check_expr(c, e->u.call.args[0]);
        if (!is_numeric(at)) fennec_error(e->line, 1, c->file, "abs() expects a number");
        e->vtype = type_int(32, 1);
        return e->vtype;
    }
    if (!strcmp(name, "rand")) {
        if (n != 0) fennec_error(e->line, 1, c->file, "rand() takes no arguments");
        e->vtype = type_int(32, 1);
        return e->vtype;
    }
    if (!strcmp(name, "ord")) {
        if (n != 1) fennec_error(e->line, 1, c->file, "ord() takes 1 argument");
        Type *at = check_expr(c, e->u.call.args[0]);
        if (!is_string(at)) fennec_error(e->line, 1, c->file, "ord() expects a string");
        e->vtype = type_int(32, 1);
        return e->vtype;
    }
    if (!strcmp(name, "chr")) {
        if (n != 1) fennec_error(e->line, 1, c->file, "chr() takes 1 argument");
        Type *at = check_expr(c, e->u.call.args[0]);
        if (!is_int(at)) fennec_error(e->line, 1, c->file, "chr() expects an int");
        e->vtype = type_string();
        if (c->arena_depth > 0) e->prov_arena = c->arena_depth;
        return e->vtype;
    }
    if (!strcmp(name, "hex") || !strcmp(name, "unhex") ||
        !strcmp(name, "b64") || !strcmp(name, "unb64")) {
        if (n != 1) fennec_error(e->line, 1, c->file, "%s() takes 1 argument", name);
        Type *at = check_expr(c, e->u.call.args[0]);
        if (!is_string(at)) fennec_error(e->line, 1, c->file, "%s() expects a string", name);
        e->vtype = type_string();
        if (c->arena_depth > 0) e->prov_arena = c->arena_depth;
        return e->vtype;
    }
    if (!strcmp(name, "read_file")) {
        if (n != 1) fennec_error(e->line, 1, c->file, "read_file() takes 1 argument");
        Type *at = check_expr(c, e->u.call.args[0]);
        if (!is_string(at)) fennec_error(e->line, 1, c->file, "read_file() expects a path string");
        e->vtype = type_string();
        if (c->arena_depth > 0) e->prov_arena = c->arena_depth;
        return e->vtype;
    }
    if (!strcmp(name, "write_file")) {
        if (n != 2) fennec_error(e->line, 1, c->file, "write_file() takes 2 arguments");
        Type *at = check_expr(c, e->u.call.args[0]);
        if (!is_string(at)) fennec_error(e->line, 1, c->file, "write_file() expects a path string");
        Type *dt = check_expr(c, e->u.call.args[1]);
        if (!is_string(dt)) fennec_error(e->line, 1, c->file, "write_file() expects string data");
        e->vtype = type_bool();
        return e->vtype;
    }
    if (!strcmp(name, "file_exists")) {
        if (n != 1) fennec_error(e->line, 1, c->file, "file_exists() takes 1 argument");
        Type *at = check_expr(c, e->u.call.args[0]);
        if (!is_string(at)) fennec_error(e->line, 1, c->file, "file_exists() expects a path string");
        e->vtype = type_bool();
        return e->vtype;
    }
    if (!strcmp(name, "append_file")) {
        if (n != 2) fennec_error(e->line, 1, c->file, "append_file() takes 2 arguments");
        Type *at = check_expr(c, e->u.call.args[0]);
        if (!is_string(at)) fennec_error(e->line, 1, c->file, "append_file() expects a path string");
        Type *dt = check_expr(c, e->u.call.args[1]);
        if (!is_string(dt)) fennec_error(e->line, 1, c->file, "append_file() expects string data");
        e->vtype = type_bool();
        return e->vtype;
    }
    if (!strcmp(name, "read_bytes")) {
        if (n != 1) fennec_error(e->line, 1, c->file, "read_bytes() takes 1 argument");
        Type *at = check_expr(c, e->u.call.args[0]);
        if (!is_string(at)) fennec_error(e->line, 1, c->file, "read_bytes() expects a path string");
        e->vtype = type_slice(type_int(8, 0));
        return e->vtype;
    }
    if (!strcmp(name, "write_bytes")) {
        if (n != 2) fennec_error(e->line, 1, c->file, "write_bytes() takes 2 arguments");
        Type *at = check_expr(c, e->u.call.args[0]);
        if (!is_string(at)) fennec_error(e->line, 1, c->file, "write_bytes() expects a path string");
        Type *dt = check_expr(c, e->u.call.args[1]);
        int okdata = 0;
        if ((dt->kind == TY_SLICE || dt->kind == TY_ARRAY) && dt->elem &&
            dt->elem->kind == TY_INT && dt->elem->bits == 8 && !dt->elem->is_signed)
            okdata = 1;
        if (!okdata)
            fennec_error(e->line, 1, c->file,
                         "write_bytes() expects a slice<u8> or array<u8, N>");
        e->vtype = type_bool();
        return e->vtype;
    }
    if (!strcmp(name, "arg_count")) {
        if (n != 0) fennec_error(e->line, 1, c->file, "arg_count() takes no arguments");
        e->vtype = type_int(32, 1);
        return e->vtype;
    }
    if (!strcmp(name, "arg")) {
        if (n != 1) fennec_error(e->line, 1, c->file, "arg() takes 1 argument");
        Type *at = check_expr(c, e->u.call.args[0]);
        if (!is_int(at)) fennec_error(e->line, 1, c->file, "arg() expects an int index");
        e->vtype = type_string();
        return e->vtype;
    }

    static const char *unary_math[] = {
        "sqrt","sin","cos","tan","asin","acos","atan","exp","log","log10",
        "floor","ceil","fabs", NULL };
    for (int i = 0; unary_math[i]; i++) {
        if (!strcmp(name, unary_math[i])) {
            if (c->kernel_mode)
                kernel_forbid(c, e->line, name, "requires libm");
            if (n != 1) fennec_error(e->line, 1, c->file, "%s() takes 1 argument", name);
            Type *at = check_expr(c, e->u.call.args[0]);
            if (!is_numeric(at)) fennec_error(e->line, 1, c->file, "%s() expects a number", name);
            e->vtype = type_float(64);
            return e->vtype;
        }
    }
    static const char *binary_math[] = { "pow","atan2","fmod", NULL };
    for (int i = 0; binary_math[i]; i++) {
        if (!strcmp(name, binary_math[i])) {
            if (c->kernel_mode)
                kernel_forbid(c, e->line, name, "requires libm");
            if (n != 2) fennec_error(e->line, 1, c->file, "%s() takes 2 arguments", name);
            Type *a = check_expr(c, e->u.call.args[0]);
            Type *b = check_expr(c, e->u.call.args[1]);
            if (!is_numeric(a) || !is_numeric(b))
                fennec_error(e->line, 1, c->file, "%s() expects numbers", name);
            e->vtype = type_float(64);
            return e->vtype;
        }
    }

    fennec_error(e->line, 1, c->file, "unknown function '%s'", name);
    return NULL;
}

static Type *check_expr(Ctx *c, Expr *e) {
    switch (e->kind) {
        case EX_INT:
            if (!e->vtype) e->vtype = type_int(32, 1);
            return e->vtype;
        case EX_DOUBLE:
            e->vtype = type_float(64);
            return e->vtype;
        case EX_STRING:
            e->vtype = type_string();
            return e->vtype;

        case EX_IDENT: {
            Sym *s = sym_find(c, e->u.name);
            if (!s) {
                Function *ff = find_func(c, e->u.name);
                if (ff) {
                    if (ff->is_variadic)
                        fennec_error(e->line, 1, c->file,
                                     "cannot take the address of variadic function '%s'",
                                     e->u.name);
                    Type **ps = NULL;
                    if (ff->nparams > 0) {
                        ps = (Type **)xrealloc(NULL,
                                               sizeof(Type *) * (size_t)ff->nparams);
                        for (int i = 0; i < ff->nparams; i++)
                            ps[i] = ff->params[i].type;
                    }
                    Type *rt = ff->ret ? ff->ret : type_int(32, 1);
                    e->is_fn_ref = 1;
                    e->vtype = type_fn(ps, ff->nparams, rt);
                    return e->vtype;
                }
                ConstDef *cd = find_const(c, e->u.name);
                if (!cd)
                    fennec_error(e->line, 1, c->file, "unknown variable '%s'", e->u.name);
                e->is_named_const = 1;
                e->vtype = cd->type;
                return e->vtype;
            }
            e->vtype = s->type;
            e->prov_local = s->prov_local;
            e->prov_arena = s->prov_arena;
            if (s->type->kind == TY_ARRAY || s->type->kind == TY_STRUCT)
                e->prov_local |= PROV_LOCAL_STORAGE;
            if (is_ref_kind(s->type)) {
                e->ref_loan_id = s->ref_loan;
            } else if (c->defer_access == 0) {
                Target tg;
                if (target_of_lvalue(c, e, &tg))
                    check_access(c, &tg, 0, e->line);
            }
            return e->vtype;
        }

        case EX_UNARY: {
            TokenType uop = e->u.un.op;
            if (uop == TK_AMP) {
                int mut = e->u.un.is_mut;
                if (!is_lvalue_expr(c, e->u.un.e))
                    fennec_error(e->line, 1, c->file,
                                 "cannot take the address of this expression");
                int d = 0;
                if (is_lvalue_chain(e->u.un.e)) {
                    c->defer_access++;
                    d = 1;
                }
                Type *t = check_expr(c, e->u.un.e);
                if (d) c->defer_access--;
                if (mut) {
                    if (is_ref_kind(t))
                        fennec_error(e->line, 1, c->file,
                                     "cannot borrow a reference; dereference it first");
                    if (t->kind == TY_VOID || t->kind == TY_ARRAY ||
                        t->kind == TY_FN || t->kind == TY_RESULT)
                        fennec_error(e->line, 1, c->file,
                                     "cannot create a reference to %s",
                                     type_display(t));
                    Target tg;
                    if (!target_of_lvalue(c, e->u.un.e, &tg))
                        fennec_error(e->line, 1, c->file,
                                     "cannot borrow this expression safely");
                    if (!lvalue_is_mutable(c, e->u.un.e))
                        fennec_error(e->line, 1, c->file,
                                     "cannot borrow as mutable: target is not mutable");
                    if (tg.ref_kind == 1)
                        fennec_error(e->line, 1, c->file,
                                     "cannot borrow as mutable through a shared reference");
                    check_borrow_conflict(c, &tg, 2, e->line);
                    e->ref_loan_id = loan_add(c, 0, tg.root, tg.path, 2,
                                              tg.via, e->line);
                    e->vtype = type_ref(t, 2);
                    return e->vtype;
                }
                if (c->unsafe_depth > 0) {
                    e->vtype = type_ptr(t);
                    return e->vtype;
                }
                if (is_ref_kind(t))
                    fennec_error(e->line, 1, c->file,
                                 "cannot borrow a reference; dereference it first");
                if (t->kind == TY_VOID || t->kind == TY_ARRAY ||
                    t->kind == TY_FN || t->kind == TY_RESULT)
                    fennec_error(e->line, 1, c->file,
                                 "cannot create a reference to %s",
                                 type_display(t));
                Target tg;
                if (!target_of_lvalue(c, e->u.un.e, &tg))
                    fennec_error(e->line, 1, c->file,
                                 "cannot borrow this expression safely");
                check_borrow_conflict(c, &tg, 1, e->line);
                e->ref_loan_id = loan_add(c, 0, tg.root, tg.path, 1,
                                          tg.via, e->line);
                e->vtype = type_ref(t, 1);
                return e->vtype;
            }
            if (uop == TK_STAR) {
                Type *t = check_expr(c, e->u.un.e);
                if (!is_ptr(t))
                    fennec_error(e->line, 1, c->file,
                                 "'*' needs a pointer, got %s", type_display(t));
                if (t->elem->kind == TY_VOID)
                    fennec_error(e->line, 1, c->file, "cannot dereference a void pointer");
                if (!is_ref_kind(t) && c->unsafe_depth == 0)
                    fennec_error(e->line, 1, c->file,
                                 "'*' on a raw pointer is unsafe; put it in an 'unsafe' block");
                e->vtype = t->elem;
                if (is_ref_kind(t) && c->defer_access == 0) {
                    Target tg;
                    if (target_of_lvalue(c, e, &tg))
                        check_access(c, &tg, 0, e->line);
                }
                return e->vtype;
            }
            Type *t = check_expr(c, e->u.un.e);
            if (uop == TK_TILDE) {
                if (!is_int(t))
                    fennec_error(e->line, 1, c->file, "'~' needs an integer operand");
                e->vtype = t;
                return e->vtype;
            }
            if (uop == TK_NOT) {
                if (!is_condition(t))
                    fennec_error(e->line, 1, c->file, "'!' needs a numeric operand");
                e->vtype = type_bool();
                return e->vtype;
            }
            if (!is_numeric(t))
                fennec_error(e->line, 1, c->file, "unary operator needs a number");
            e->vtype = t;
            return e->vtype;
        }

        case EX_BINARY: {
            TokenType op = e->u.bin.op;

            if (op == TK_ASSIGN) {
                Type *lt = NULL;
                Expr *l = e->u.bin.l;
                if (l->kind == EX_IDENT) {
                    Sym *s = sym_find(c, l->u.name);
                    if (!s) {
                        ConstDef *cd = find_const(c, l->u.name);
                        if (!cd)
                            fennec_error(e->line, 1, c->file,
                                         "unknown variable '%s'", l->u.name);
                        if (!cd->is_mutable)
                            fennec_error(e->line, 1, c->file,
                                         "cannot assign to constant '%s'", l->u.name);
                        l->is_named_const = 1;
                        l->vtype = cd->type;
                        lt = cd->type;
                    } else {
                        if (is_ref_kind(s->type))
                            fennec_error(e->line, 1, c->file,
                                         "cannot reassign reference variable '%s'",
                                         l->u.name);
                        l->vtype = s->type;
                        lt = s->type;
                    }
                } else if (l->kind == EX_INDEX || l->kind == EX_SLICE_RANGE) {
                    lt = check_expr(c, l);
                    if (l->kind == EX_SLICE_RANGE)
                        fennec_error(e->line, 1, c->file, "cannot assign to a slice range");
                    if (l->kind == EX_INDEX && l->u.index.base->vtype &&
                        l->u.index.base->vtype->kind == TY_STRING)
                        fennec_error(e->line, 1, c->file,
                                     "cannot assign to a character of a string");
                } else if (l->kind == EX_FIELD) {
                    lt = check_expr(c, l);
                } else if (l->kind == EX_UNARY && l->u.un.op == TK_STAR) {
                    lt = check_expr(c, l);
                } else {
                    fennec_error(e->line, 1, c->file, "left side of '=' is not assignable");
                }
                check_write_expr(c, l, e->line);
                check_expr_expected(c, e->u.bin.r, lt);
                Expr *rhs = e->u.bin.r;
                Sym *root = lvalue_root_sym(c, l);
                check_escape(c, rhs, lt, root ? root->arena_depth : 0,
                             root == NULL, e->line, "assignment");
                if (root) {
                    if (l->kind == EX_IDENT) {
                        root->prov_local = rhs->prov_local &
                                           (PROV_LOCAL_SLICE | PROV_PARAM_SLICE);
                        root->prov_arena = rhs->prov_arena;
                    } else {
                        root->prov_local |= rhs->prov_local &
                                            (PROV_LOCAL_SLICE | PROV_PARAM_SLICE);
                        if (rhs->prov_arena > root->prov_arena)
                            root->prov_arena = rhs->prov_arena;
                    }
                }
                e->prov_local = rhs->prov_local;
                e->prov_arena = rhs->prov_arena;
                e->vtype = lt;
                return e->vtype;
            }

            Type *lt = check_expr(c, e->u.bin.l);
            Type *rt = check_expr(c, e->u.bin.r);

            if (lt->kind == TY_STRING || rt->kind == TY_STRING) {
                if (lt->kind != TY_STRING || rt->kind != TY_STRING)
                    fennec_error(e->line, 1, c->file, "cannot mix a string and a number");
                if (op == TK_PLUS) {
                    if (c->kernel_mode)
                    kernel_forbid(c, e->line, "string +",
                                  "string concatenation requires the runtime arena");
                    e->vtype = type_string();
                    if (c->arena_depth > 0) e->prov_arena = c->arena_depth;
                    return e->vtype;
                }
                if (op == TK_EQ || op == TK_NEQ || op == TK_LT || op == TK_LE ||
                    op == TK_GT || op == TK_GE) {
                    e->vtype = type_bool();
                    return e->vtype;
                }
                fennec_error(e->line, 1, c->file, "operator not allowed on strings");
            }

            if (is_ref(lt) || is_ref(rt))
                fennec_error(e->line, 1, c->file,
                             "references cannot be compared or used in pointer arithmetic");

            if (is_null(lt) || is_null(rt)) {
                int lok = is_null(lt) || is_raw_ptr(lt);
                int rok = is_null(rt) || is_raw_ptr(rt);
                if ((op == TK_EQ || op == TK_NEQ) && lok && rok) {
                    e->vtype = type_bool();
                    return e->vtype;
                }
                fennec_error(e->line, 1, c->file,
                             "'null' can only be compared with a raw pointer");
            }

            if (is_ptr(lt) || is_ptr(rt)) {
                if ((op == TK_EQ || op == TK_NEQ) && is_ptr(lt) && is_ptr(rt)) {
                    e->vtype = type_bool();
                    return e->vtype;
                }
                Type *p = NULL;
                if (op == TK_PLUS && is_ptr(lt) && is_int(rt)) p = lt;
                else if (op == TK_PLUS && is_int(lt) && is_ptr(rt)) p = rt;
                else if (op == TK_MINUS && is_ptr(lt) && is_int(rt)) p = lt;
                if (p) {
                    if (p->elem->kind == TY_VOID)
                        fennec_error(e->line, 1, c->file,
                                     "pointer arithmetic on ptr<void> is not allowed");
                    e->vtype = p;
                    return e->vtype;
                }
                fennec_error(e->line, 1, c->file, "invalid pointer operation");
            }

            if (op == TK_PIPE || op == TK_CARET || op == TK_AMP ||
                op == TK_SHL || op == TK_SHR) {
                if (lt->kind != TY_INT || rt->kind != TY_INT)
                    fennec_error(e->line, 1, c->file, "bitwise operators need integer operands");
                e->vtype = numeric_result(lt, rt);
                return e->vtype;
            }

            if (op == TK_AND || op == TK_OR) {
                if (!is_condition(lt) || !is_condition(rt))
                    fennec_error(e->line, 1, c->file, "logical operators need numeric operands");
                e->vtype = type_bool();
                return e->vtype;
            }

            if (!is_numeric(lt) || !is_numeric(rt))
                fennec_error(e->line, 1, c->file, "operator '%s' needs numbers",
                             op == TK_PERCENT ? "%" : "arithmetic");

            if (op == TK_PERCENT) {
                if (lt->kind != TY_INT || rt->kind != TY_INT)
                    fennec_error(e->line, 1, c->file, "'%%' needs integer operands");
                e->vtype = numeric_result(lt, rt);
                return e->vtype;
            }

            if (op == TK_EQ || op == TK_NEQ || op == TK_LT || op == TK_LE ||
                op == TK_GT || op == TK_GE) {
                e->vtype = type_bool();
                return e->vtype;
            }

            e->vtype = numeric_result(lt, rt);
            return e->vtype;
        }

        case EX_CALL: {
            int loan_mark = c->nloans;
            Type *t = check_call(c, e);
            clear_temp_loans_since(c, loan_mark);
            return t;
        }

        case EX_INDEX: {
            Type *bt = check_expr(c, e->u.index.base);
            if (bt->kind == TY_PTR && is_ref_kind(bt))
                fennec_error(e->line, 1, c->file,
                             "cannot index a reference; dereference it first");
            if (bt->kind == TY_PTR) {
                if (c->unsafe_depth == 0)
                    fennec_error(e->line, 1, c->file,
                                 "indexing a pointer is raw; put it in an 'unsafe' block");
                if (bt->elem->kind == TY_VOID)
                    fennec_error(e->line, 1, c->file, "cannot index a void pointer");
                int saved_defer = c->defer_access;
                c->defer_access = 0;
                Type *pit = check_expr(c, e->u.index.index);
                c->defer_access = saved_defer;
                if (!is_int(pit))
                    fennec_error(e->line, 1, c->file, "index must be an integer");
                e->vtype = bt->elem;
                return e->vtype;
            }
            if (bt->kind == TY_STRING) {
                int saved_defer = c->defer_access;
                c->defer_access = 0;
                Type *sit = check_expr(c, e->u.index.index);
                c->defer_access = saved_defer;
                if (!is_int(sit))
                    fennec_error(e->line, 1, c->file, "index must be an integer");
                e->vtype = type_int(8, 0);
                return e->vtype;
            }
            if (bt->kind != TY_ARRAY && bt->kind != TY_SLICE)
                fennec_error(e->line, 1, c->file, "cannot index a %s", type_display(bt));
            int saved_defer = c->defer_access;
            c->defer_access = 0;
            Type *it = check_expr(c, e->u.index.index);
            c->defer_access = saved_defer;
            if (!is_int(it))
                fennec_error(e->line, 1, c->file, "index must be an integer");
            if (!e->u.index.base->vtype->elem)
                fennec_error(e->line, 1, c->file, "internal: array without element type");
            e->vtype = bt->elem;
            e->prov_local = e->u.index.base->prov_local;
            e->prov_arena = e->u.index.base->prov_arena;
            filter_value_prov(c, e->vtype, &e->prov_local, &e->prov_arena);
            if (c->defer_access == 0) {
                Target tg;
                if (target_of_lvalue(c, e, &tg))
                    check_access(c, &tg, 0, e->line);
            }
            return e->vtype;
        }

        case EX_SLICE_RANGE: {
            Type *bt = check_expr(c, e->u.slice.base);
            if (bt->kind != TY_ARRAY && bt->kind != TY_SLICE)
                fennec_error(e->line, 1, c->file, "cannot slice a %s", type_display(bt));
            Type *lo = check_expr(c, e->u.slice.lo);
            Type *hi = check_expr(c, e->u.slice.hi);
            if (!is_int(lo) || !is_int(hi))
                fennec_error(e->line, 1, c->file, "slice bounds must be integers");
            e->vtype = type_slice(bt->elem);
            int bp = e->u.slice.base->prov_local;
            e->prov_local = 0;
            if (bp & (PROV_LOCAL_STORAGE | PROV_LOCAL_SLICE))
                e->prov_local |= PROV_LOCAL_SLICE;
            if (bp & PROV_PARAM_SLICE)
                e->prov_local |= PROV_PARAM_SLICE;
            e->prov_arena = e->u.slice.base->prov_arena;
            if (c->defer_access == 0) {
                Target tg;
                if (target_of_lvalue(c, e->u.slice.base, &tg))
                    check_access(c, &tg, 0, e->line);
            }
            return e->vtype;
        }

        case EX_FIELD: {
            /* Enum item: Type.Item */
            if (e->u.field.base->kind == EX_IDENT &&
                !sym_find(c, e->u.field.base->u.name)) {
                EnumDef *ed = find_enum(c, e->u.field.base->u.name);
                if (ed) {
                    if (!enum_has_item(ed, e->u.field.field))
                        fennec_error(e->line, 1, c->file, "enum %s has no item '%s'",
                                     ed->name, e->u.field.field);
                    e->vtype = type_int(32, 1);
                    return e->vtype;
                }
            }
            int base_defer = is_lvalue_chain(e->u.field.base);
            if (base_defer) c->defer_access++;
            Type *bt = check_expr(c, e->u.field.base);
            if (base_defer) c->defer_access--;
            if (bt->kind == TY_RESULT) {
                if (!strcmp(e->u.field.field, "ok"))      { e->vtype = type_bool(); return e->vtype; }
                if (!strcmp(e->u.field.field, "val"))     {
                    e->vtype = bt->elem;
                    e->prov_local = e->u.field.base->prov_local;
                    e->prov_arena = e->u.field.base->prov_arena;
                    filter_value_prov(c, e->vtype, &e->prov_local, &e->prov_arena);
                    return e->vtype;
                }
                if (!strcmp(e->u.field.field, "err"))     {
                    e->vtype = bt->err;
                    e->prov_local = e->u.field.base->prov_local;
                    e->prov_arena = e->u.field.base->prov_arena;
                    filter_value_prov(c, e->vtype, &e->prov_local, &e->prov_arena);
                    return e->vtype;
                }
                fennec_error(e->line, 1, c->file,
                             "Result has no field '.%s' (use ok, val or err)",
                             e->u.field.field);
            }
            if (bt->kind == TY_PTR && bt->elem->kind == TY_STRUCT)
                bt = bt->elem;
            if (bt->kind != TY_STRUCT)
                fennec_error(e->line, 1, c->file, "cannot access field '.%s' on a %s",
                             e->u.field.field, type_display(bt));
            StructDef *sd = find_struct(c, bt->name);
            if (!sd) fennec_error(e->line, 1, c->file, "unknown struct '%s'", bt->name);
            for (int i = 0; i < sd->nfields; i++)
                if (!strcmp(sd->fields[i].name, e->u.field.field)) {
                    e->vtype = sd->fields[i].type;
                    e->prov_local = e->u.field.base->prov_local;
                    e->prov_arena = e->u.field.base->prov_arena;
                    filter_value_prov(c, e->vtype, &e->prov_local, &e->prov_arena);
                    if (c->defer_access == 0) {
                        Target tg;
                        if (target_of_lvalue(c, e, &tg))
                            check_access(c, &tg, 0, e->line);
                    }
                    return e->vtype;
                }
            fennec_error(e->line, 1, c->file, "struct %s has no field '%s'",
                         sd->name, e->u.field.field);
            return NULL;
        }

        case EX_TRY: {
            Type *ot = check_expr(c, e->u.attempt.e);
            if (!is_result(ot))
                fennec_error(e->line, 1, c->file,
                             "'?' needs a Result value, got %s", type_display(ot));
            Type *ret = c->cur ? c->cur->ret : NULL;
            if (!ret || ret->kind != TY_RESULT)
                fennec_error(e->line, 1, c->file,
                             "'?' used in a function that does not return a Result");
            if (!type_equal(ret->err, ot->err))
                fennec_error(e->line, 1, c->file,
                             "'?' error type %s does not match the function's %s",
                             type_display(ot->err), type_display(ret->err));
            e->vtype = ot->elem;
            e->prov_local = e->u.attempt.e->prov_local;
            e->prov_arena = e->u.attempt.e->prov_arena;
            filter_value_prov(c, e->vtype, &e->prov_local, &e->prov_arena);
            return e->vtype;
        }

        case EX_CAST: {
            Type *to = resolve_type(c, e->u.cast.type, e->line);
            Type *from = check_expr(c, e->u.cast.e);
            if (is_ref_kind(to) || is_ref_kind(from))
                fennec_error(e->line, 1, c->file,
                             "references cannot be cast; use raw pointers in an 'unsafe' block");
            if (to->kind == TY_INT || to->kind == TY_FLOAT || to->kind == TY_BOOL) {
                if (!(from->kind == TY_INT || from->kind == TY_FLOAT ||
                      from->kind == TY_BOOL || from->kind == TY_PTR ||
                      from->kind == TY_NULL))
                    fennec_error(e->line, 1, c->file,
                                 "cannot cast %s to %s", type_display(from), type_display(to));
                if (from->kind == TY_PTR && c->unsafe_depth == 0)
                    fennec_error(e->line, 1, c->file,
                                 "casting a pointer is raw; put it in an 'unsafe' block");
            } else if (to->kind == TY_PTR) {
                if (c->unsafe_depth == 0)
                    fennec_error(e->line, 1, c->file,
                                 "casting to a pointer is raw; put it in an 'unsafe' block");
                if (!(from->kind == TY_INT || from->kind == TY_PTR || from->kind == TY_NULL))
                    fennec_error(e->line, 1, c->file,
                                 "cannot cast %s to %s", type_display(from), type_display(to));
            } else if (to->kind == TY_STRING) {
                if (c->unsafe_depth == 0)
                    fennec_error(e->line, 1, c->file,
                                 "casting to a string is raw; put it in an 'unsafe' block");
                if (!(from->kind == TY_PTR || from->kind == TY_NULL))
                    fennec_error(e->line, 1, c->file,
                                 "cannot cast %s to %s", type_display(from), type_display(to));
            } else {
                fennec_error(e->line, 1, c->file,
                             "cannot cast to %s", type_display(to));
            }
            e->u.cast.type = to;
            e->vtype = to;
            return e->vtype;
        }

        case EX_NULL:
            e->vtype = type_null();
            return e->vtype;

        case EX_SIZEOF: {
            Type *t = resolve_type(c, e->u.sz.type, e->line);
            if (t->kind == TY_VOID || t->kind == TY_ARRAY)
                fennec_error(e->line, 1, c->file,
                             "sizeof(%s) is not supported", type_display(t));
            e->u.sz.type = t;
            e->vtype = type_int(64, 0);
            return e->vtype;
        }

        case EX_OFFSETOF: {
            Type *t = resolve_type(c, e->u.ofs.type, e->line);
            if (t->kind != TY_STRUCT)
                fennec_error(e->line, 1, c->file,
                             "offsetof needs a struct type, got %s", type_display(t));
            StructDef *sd = find_struct(c, t->name);
            if (!sd) fennec_error(e->line, 1, c->file, "unknown struct '%s'", t->name);
            int found = 0;
            for (int i = 0; i < sd->nfields; i++)
                if (!strcmp(sd->fields[i].name, e->u.ofs.field)) found = 1;
            if (!found)
                fennec_error(e->line, 1, c->file, "struct %s has no field '%s'",
                             sd->name, e->u.ofs.field);
            e->vtype = type_int(64, 0);
            return e->vtype;
        }

        case EX_ARRAY_LIT:
            return check_array_literal(c, e);

        case EX_STRUCT_LIT: {
            StructDef *sd = find_struct(c, e->u.slit.name);
            if (!sd) fennec_error(e->line, 1, c->file, "unknown struct '%s'", e->u.slit.name);
            for (int i = 0; i < e->u.slit.nfields; i++) {
                StructInitField *fi = &e->u.slit.fields[i];
                Param *fld = NULL;
                for (int j = 0; j < sd->nfields; j++)
                    if (!strcmp(sd->fields[j].name, fi->name)) { fld = &sd->fields[j]; break; }
                if (!fld)
                    fennec_error(e->line, 1, c->file, "struct %s has no field '%s'",
                                 sd->name, fi->name);
                for (int j = 0; j < i; j++)
                    if (!strcmp(e->u.slit.fields[j].name, fi->name))
                        fennec_error(e->line, 1, c->file, "duplicate field '%s'", fi->name);
                check_expr_expected(c, fi->value, fld->type);
                e->prov_local |= fi->value->prov_local & (PROV_LOCAL_SLICE | PROV_PARAM_SLICE);
                if (fi->value->prov_arena > e->prov_arena)
                    e->prov_arena = fi->value->prov_arena;
            }
            for (int j = 0; j < sd->nfields; j++) {
                int found = 0;
                for (int i = 0; i < e->u.slit.nfields; i++)
                    if (!strcmp(e->u.slit.fields[i].name, sd->fields[j].name)) found = 1;
                if (!found)
                    fennec_error(e->line, 1, c->file,
                                 "missing field '%s' in %s literal",
                                 sd->fields[j].name, sd->name);
            }
            e->vtype = type_named(sd->name);
            return e->vtype;
        }
    }
    e->vtype = type_void();
    return e->vtype;
}

/* ------------------------------------------------------------------ */
/* Statement checking                                                  */
/* ------------------------------------------------------------------ */

static void check_stmt(Ctx *c, Stmt *s);

static int switch_case_value(Ctx *c, Expr *e, long long *out) {
    if (e->kind == EX_INT) { *out = e->u.ival; return 1; }
    if (e->kind == EX_UNARY && e->u.un.op == TK_MINUS &&
        e->u.un.e->kind == EX_INT) {
        *out = -e->u.un.e->u.ival;
        return 1;
    }
    if (e->kind == EX_FIELD && e->u.field.base->kind == EX_IDENT) {
        EnumDef *ed = find_enum(c, e->u.field.base->u.name);
        if (ed)
            for (int i = 0; i < ed->nitems; i++)
                if (!strcmp(ed->items[i], e->u.field.field)) { *out = i; return 1; }
    }
    return 0;
}

static void check_format_args(Ctx *c, Expr **args, int n, int line,
                              const char *what) {
    Expr *fe = args[0];
    if (fe->kind != EX_STRING) return;
    const char *p = fe->u.sval;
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
            len = 4; p++;
        }
        if (!*p) break;
        char conv = *p++;
        if (len == 1)
            fennec_error(line, 1, c->file,
                         "use %%lld/%%llu instead of %%l in %s", what);
        if (argi >= n) {
            fennec_error(line, 1, c->file,
                         "%s format needs more arguments", what);
            return;
        }
        Type *t = args[argi]->vtype;
        int ok = 0;
        switch (conv) {
            case 'd': case 'i':
                ok = t->kind == TY_INT || t->kind == TY_BOOL;
                break;
            case 'u': case 'x': case 'X': case 'o':
                ok = t->kind == TY_INT || t->kind == TY_BOOL;
                break;
            case 'f': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A':
                ok = t->kind == TY_FLOAT;
                break;
            case 's': ok = t->kind == TY_STRING; break;
            case 'c': ok = t->kind == TY_INT || t->kind == TY_BOOL; break;
            case 'p': ok = is_raw_ptr(t) || is_null(t); break;
            default:
                fennec_error(line, 1, c->file,
                             "unsupported format specifier '%%%c' in %s", conv, what);
                return;
        }
        int is_int_conv = (conv == 'd' || conv == 'i' || conv == 'u' ||
                           conv == 'x' || conv == 'X' || conv == 'o' || conv == 'c');
        if (is_int_conv && len == 0 && t->kind == TY_INT && t->bits > 32) ok = 0;
        if (is_int_conv && len == 2 && (t->kind != TY_INT || t->bits != 64)) ok = 0;
        if (len == 4 && (t->kind != TY_INT || t->bits != 64)) ok = 0;
        if (!ok)
            fennec_error(args[argi]->line, 1, c->file,
                         "format '%%%c' does not match argument of type %s",
                         conv, type_display(t));
        argi++;
    }
    if (argi != n)
        fennec_error(line, 1, c->file,
                     "%s has %d placeholder(s) but %d argument(s)",
                     what, argi - 1, n - 1);
}

static void check_block(Ctx *c, Stmt **body, int n) {
    int mark = c->nsyms;
    c->block_depth++;
    for (int i = 0; i < n; i++) check_stmt(c, body[i]);
    c->block_depth--;
    clear_temp_loans(c);
    scope_restore(c, mark);
}

static void check_condition(Ctx *c, Expr *e, const char *where) {
    Type *t = check_expr(c, e);
    clear_temp_loans(c);
    if (!is_condition(t))
        fennec_error(e->line, 1, c->file, "%s needs a numeric condition", where);
}

static void check_array_literal_against(Ctx *c, Expr *init, Type *target) {
    int count = init->u.arr.repeat >= 0 ? init->u.arr.repeat : init->u.arr.n;
    if (count != target->len)
        fennec_error(init->line, 1, c->file,
                     "array literal has %d element(s), expected %d", count, target->len);
    for (int i = 0; i < init->u.arr.n; i++) {
        check_expr_expected(c, init->u.arr.items[i], target->elem);
        init->prov_local |= init->u.arr.items[i]->prov_local & (PROV_LOCAL_SLICE | PROV_PARAM_SLICE);
        if (init->u.arr.items[i]->prov_arena > init->prov_arena)
            init->prov_arena = init->u.arr.items[i]->prov_arena;
    }
    init->vtype = target;
}

static void collect_pattern_names(Pattern *pat, char ***names, int *n) {
    if (!pat || pat->kind == PAT_WILD) return;
    if (pat->kind == PAT_IDENT) {
        *names = (char **)xrealloc(*names, sizeof(char *) * (size_t)(*n + 1));
        (*names)[(*n)++] = pat->name;
        return;
    }
    if (pat->kind == PAT_STRUCT) {
        for (int i = 0; i < pat->nfields; i++)
            collect_pattern_names(pat->fields[i].pattern, names, n);
        return;
    }
    if (pat->kind == PAT_ARRAY)
        for (int i = 0; i < pat->nelems; i++)
            collect_pattern_names(pat->elems[i], names, n);
}

static void check_pattern_duplicates(Ctx *c, Pattern *pat) {
    char **names = NULL;
    int n = 0;
    collect_pattern_names(pat, &names, &n);
    for (int i = 0; i < n; i++)
        for (int j = 0; j < i; j++)
            if (!strcmp(names[i], names[j]))
                fennec_error(pat->line, 1, c->file,
                             "duplicate binding '%s' in pattern", names[i]);
    free(names);
}

static void bind_pattern(Ctx *c, Pattern *pat, Type *subject,
                         int prov_local, int prov_arena) {
    if (!pat) return;
    check_pattern_duplicates(c, pat);
    pat->type = subject;
    switch (pat->kind) {
        case PAT_WILD:
            return;
        case PAT_IDENT: {
            if (is_ref_kind(subject))
                fennec_error(pat->line, 1, c->file,
                             "pattern binding '%s' cannot bind a reference", pat->name);
            Sym *ns = sym_add(c, pat->name, subject, pat->line);
            ns->prov_local = prov_local & (PROV_LOCAL_SLICE | PROV_PARAM_SLICE);
            ns->prov_arena = prov_arena;
            filter_value_prov(c, subject, &ns->prov_local, &ns->prov_arena);
            return;
        }
        case PAT_STRUCT: {
            StructDef *sd = find_struct(c, pat->name);
            if (!sd)
                fennec_error(pat->line, 1, c->file,
                             "unknown struct '%s' in pattern", pat->name);
            if (subject->kind != TY_STRUCT)
                fennec_error(pat->line, 1, c->file,
                             "struct pattern '%s' needs a struct value, got %s",
                             pat->name, type_display(subject));
            if (strcmp(pat->name, subject->name) != 0)
                fennec_error(pat->line, 1, c->file,
                             "struct pattern '%s' does not match subject type %s",
                             pat->name, type_display(subject));
            for (int i = 0; i < pat->nfields; i++) {
                for (int j = 0; j < i; j++)
                    if (!strcmp(pat->fields[i].name, pat->fields[j].name))
                        fennec_error(pat->line, 1, c->file,
                                     "duplicate field '%s' in struct pattern",
                                     pat->fields[i].name);
                int fi = -1;
                for (int j = 0; j < sd->nfields; j++)
                    if (!strcmp(sd->fields[j].name, pat->fields[i].name)) {
                        fi = j;
                        break;
                    }
                if (fi < 0)
                    fennec_error(pat->line, 1, c->file,
                                 "struct %s has no field '%s'",
                                 sd->name, pat->fields[i].name);
                bind_pattern(c, pat->fields[i].pattern, sd->fields[fi].type,
                             prov_local, prov_arena);
            }
            return;
        }
        case PAT_ARRAY:
            if (subject->kind != TY_ARRAY)
                fennec_error(pat->line, 1, c->file,
                             "array pattern needs an array value, got %s",
                             type_display(subject));
            if (pat->nelems != subject->len)
                fennec_error(pat->line, 1, c->file,
                             "array pattern has %d element(s), expected %d",
                             pat->nelems, subject->len);
            for (int i = 0; i < pat->nelems; i++)
                bind_pattern(c, pat->elems[i], subject->elem, prov_local, prov_arena);
            return;
    }
}

static void check_stmt(Ctx *c, Stmt *s) {
    switch (s->kind) {
        case ST_LET: {
            Pattern *pat = s->u.let.pattern;
            int ident_pat = !pat || pat->kind == PAT_IDENT;
            Type *decl = s->u.let.decl ? resolve_type(c, s->u.let.decl, s->line) : NULL;
            int ref_loan = -1;
            if (decl && decl->kind == TY_VOID)
                fennec_error(s->line, 1, c->file, "cannot declare a void variable");

            if (decl && decl->kind == TY_RESULT) {
                check_expr_expected(c, s->u.let.init, decl);
            } else if (decl && decl->kind == TY_ARRAY && s->u.let.init->kind == EX_ARRAY_LIT) {
                check_array_literal_against(c, s->u.let.init, decl);
            } else {
                Type *it = check_expr(c, s->u.let.init);
                if (decl) {
                    if (s->u.let.init->kind == EX_INT && decl->kind == TY_INT) {
                        if (!int_fits_literal(s->u.let.init->u.ival, decl))
                            fennec_error(s->line, 1, c->file,
                                         "literal does not fit in %s", type_display(decl));
                    } else if (!assignable(decl, it)) {
                        fennec_error(s->line, 1, c->file,
                                     "cannot initialise '%s' (%s) with %s",
                                     ident_pat ? s->u.let.name : "pattern",
                                     type_display(decl), type_display(it));
                    }
                } else {
                    if (it->kind == TY_VOID)
                        fennec_error(s->line, 1, c->file,
                                     "cannot initialise '%s' with void",
                                     ident_pat ? s->u.let.name : "pattern");
                    if (it->kind == TY_ARRAY)
                        fennec_error(s->line, 1, c->file,
                                     "array pattern needs a type annotation");
                    if (it->kind == TY_NULL)
                        fennec_error(s->line, 1, c->file,
                                     "'null' needs a pointer type annotation");
                    decl = it;
                }
            }
            if (!ident_pat) {
                if (is_ref_kind(decl))
                    fennec_error(s->line, 1, c->file,
                                 "destructuring patterns cannot bind references");
                s->u.let.decl = decl;
                bind_pattern(c, pat, decl,
                             s->u.let.init->prov_local & (PROV_LOCAL_SLICE | PROV_PARAM_SLICE),
                             s->u.let.init->prov_arena);
                clear_temp_loans(c);
                break;
            }
            if (is_ref_kind(decl)) {
                Expr *init = s->u.let.init;
                if (init->kind != EX_UNARY || init->u.un.op != TK_AMP)
                    fennec_error(s->line, 1, c->file,
                                 "reference '%s' must be initialised directly from a borrow",
                                 s->u.let.name);
                ref_loan = init->ref_loan_id;
                if (ref_loan < 0 || ref_loan >= c->nloans ||
                    !c->loans[ref_loan].active)
                    fennec_error(s->line, 1, c->file,
                                 "internal: reference is not backed by a borrow");
            }
            s->u.let.decl = decl;
            Sym *ns = sym_add(c, s->u.let.name, decl, s->line);
            ns->prov_local = s->u.let.init->prov_local &
                             (PROV_LOCAL_SLICE | PROV_PARAM_SLICE);
            ns->prov_arena = s->u.let.init->prov_arena;
            filter_value_prov(c, decl, &ns->prov_local, &ns->prov_arena);
            if (is_ref_kind(decl)) {
                loan_adopt(c, ref_loan, ns->id);
                ns->ref_loan = ref_loan;
            }
            clear_temp_loans(c);
            break;
        }

        case ST_EXPR:
            check_expr(c, s->u.expr);
            clear_temp_loans(c);
            break;

        case ST_PRINT: {
            if (c->kernel_mode)
                kernel_forbid(c, s->line, "print",
                              "use an extern kernel logging function");
            if (s->u.print.n == 0)
                fennec_error(s->line, 1, c->file, "print() needs a format string");
            Type *t0 = check_expr(c, s->u.print.args[0]);
            if (!is_string(t0))
                fennec_error(s->line, 1, c->file, "print() format must be a string");
            for (int i = 1; i < s->u.print.n; i++) {
                Type *at = check_expr(c, s->u.print.args[i]);
                if (at->kind == TY_ARRAY || at->kind == TY_SLICE ||
                    at->kind == TY_STRUCT || at->kind == TY_VOID)
                    fennec_error(s->u.print.args[i]->line, 1, c->file,
                                 "print() cannot print a %s value", type_display(at));
            }
            check_format_args(c, s->u.print.args, s->u.print.n, s->line, "print()");
            clear_temp_loans(c);
            break;
        }

        case ST_IF:
            if (s->u.iff.is_let) {
                Type *rt = check_expr(c, s->u.iff.let_expr);
                clear_temp_loans(c);
                if (rt->kind != TY_RESULT)
                    fennec_error(s->line, 1, c->file,
                                 "'if let' needs a Result value");
                int mark = c->nsyms;
                c->block_depth++;
                bind_pattern(c, s->u.iff.let_bind,
                             s->u.iff.let_kind == 1 ? rt->elem : rt->err,
                             s->u.iff.let_expr->prov_local,
                             s->u.iff.let_expr->prov_arena);
                for (int i = 0; i < s->u.iff.then_n; i++)
                    check_stmt(c, s->u.iff.then_body[i]);
                c->block_depth--;
                clear_temp_loans(c);
                scope_restore(c, mark);
                if (s->u.iff.else_n)
                    check_block(c, s->u.iff.else_body, s->u.iff.else_n);
            } else {
                check_condition(c, s->u.iff.cond, "'if'");
                check_block(c, s->u.iff.then_body, s->u.iff.then_n);
                if (s->u.iff.else_n)
                    check_block(c, s->u.iff.else_body, s->u.iff.else_n);
            }
            break;

        case ST_WHILE:
            if (s->u.wh.is_let) {
                Type *rt = check_expr(c, s->u.wh.let_expr);
                clear_temp_loans(c);
                if (rt->kind != TY_RESULT)
                    fennec_error(s->line, 1, c->file,
                                 "'while let' needs a Result value");
                int mark = c->nsyms;
                c->block_depth++;
                bind_pattern(c, s->u.wh.let_bind,
                             s->u.wh.let_kind == 1 ? rt->elem : rt->err,
                             s->u.wh.let_expr->prov_local,
                             s->u.wh.let_expr->prov_arena);
                c->loop_depth++;
                for (int i = 0; i < s->u.wh.n; i++)
                    check_stmt(c, s->u.wh.body[i]);
                c->loop_depth--;
                c->block_depth--;
                clear_temp_loans(c);
                scope_restore(c, mark);
            } else {
                check_condition(c, s->u.wh.cond, "'while'");
                c->loop_depth++;
                check_block(c, s->u.wh.body, s->u.wh.n);
                c->loop_depth--;
            }
            break;

        case ST_FOR: {
            if (!s->u.fr.is_range) {
                Type *ct = check_expr(c, s->u.fr.coll);
                clear_temp_loans(c);
                if (ct->kind != TY_ARRAY && ct->kind != TY_SLICE)
                    fennec_error(s->line, 1, c->file,
                                 "for..in needs an integer range or an array/slice");
                s->u.fr.elem = ct->elem;
                s->u.fr.coll_is_slice = (ct->kind == TY_SLICE);
                int mark = c->nsyms;
                Sym *fs = sym_add(c, s->u.fr.var, ct->elem, s->line);
                fs->prov_local = s->u.fr.coll->prov_local &
                                 (PROV_LOCAL_SLICE | PROV_PARAM_SLICE);
                fs->prov_arena = s->u.fr.coll->prov_arena;
                filter_value_prov(c, ct->elem, &fs->prov_local, &fs->prov_arena);
                c->loop_depth++;
                check_block(c, s->u.fr.body, s->u.fr.n);
                c->loop_depth--;
                clear_temp_loans(c);
                scope_restore(c, mark);
                break;
            }
            Type *ft = check_expr(c, s->u.fr.from);
            Type *tt = check_expr(c, s->u.fr.to);
            clear_temp_loans(c);
            if (!is_int(ft) || !is_int(tt))
                fennec_error(s->line, 1, c->file, "for..in needs integer range bounds");
            int mark = c->nsyms;
            sym_add(c, s->u.fr.var, type_int(32, 1), s->line);
            c->loop_depth++;
            check_block(c, s->u.fr.body, s->u.fr.n);
            c->loop_depth--;
            clear_temp_loans(c);
            scope_restore(c, mark);
            break;
        }

        case ST_RETURN: {
            Type *ret = c->cur->ret ? c->cur->ret : (c->cur->is_main ? type_int(32, 1) : type_void());
            if (s->u.ret) {
                if (ret->kind == TY_VOID)
                    fennec_error(s->line, 1, c->file, "'return' with a value in a void function");
                if (ret->kind == TY_RESULT) {
                    check_expr_expected(c, s->u.ret, ret);
                } else {
                    Type *t = check_expr(c, s->u.ret);
                    if (!assignable(ret, t))
                        fennec_error(s->line, 1, c->file, "cannot return %s from a %s function",
                                     type_display(t), type_display(ret));
                }
            } else {
                if (ret->kind != TY_VOID)
                    fennec_error(s->line, 1, c->file, "%s function must return a value",
                                 type_display(ret));
            }
            if (s->u.ret)
                check_escape(c, s->u.ret, ret, 0, 0, s->line, "return");
            clear_temp_loans(c);
            break;
        }

        case ST_DEFER:
            if (c->block_depth != 0)
                fennec_error(s->line, 1, c->file,
                             "'defer' is only allowed at the top level of a function");
            check_stmt(c, s->u.deferred);
            break;

        case ST_MATCH: {
            Type *st = check_expr(c, s->u.match.subject);
            clear_temp_loans(c);
            int wild = 0;
            int have_ok = 0;
            int have_err = 0;
            if (st->kind == TY_RESULT) {
                s->u.match.is_result = 1;
                for (int i = 0; i < s->u.match.narms; i++) {
                    MatchArm *arm = &s->u.match.arms[i];
                    if (arm->is_wild) {
                        if (!arm->guard) wild++;
                        if (arm->guard)
                            check_condition(c, arm->guard, "'match' guard");
                        check_block(c, arm->body, arm->nbody);
                        continue;
                    }
                    if (!arm->result_kind)
                        fennec_error(s->line, 1, c->file,
                                     "match on a Result needs Ok(...) or Err(...) patterns");
                    if (!arm->guard) {
                        if (arm->result_kind == 1) have_ok = 1;
                        else have_err = 1;
                    }
                    int mark = c->nsyms;
                    c->block_depth++;
                    bind_pattern(c, arm->bind,
                                 arm->result_kind == 1 ? st->elem : st->err,
                                 s->u.match.subject->prov_local,
                                 s->u.match.subject->prov_arena);
                    if (arm->guard)
                        check_condition(c, arm->guard, "'match' guard");
                    for (int j = 0; j < arm->nbody; j++) check_stmt(c, arm->body[j]);
                    c->block_depth--;
                    clear_temp_loans(c);
                    scope_restore(c, mark);
                }
            } else {
                if (!is_int(st) && !is_bool(st))
                    fennec_error(s->line, 1, c->file,
                                 "match subject must be an integer, enum or Result");
                for (int i = 0; i < s->u.match.narms; i++) {
                    MatchArm *arm = &s->u.match.arms[i];
                    if (arm->is_wild) {
                        if (!arm->guard) wild++;
                        if (arm->guard)
                            check_condition(c, arm->guard, "'match' guard");
                        check_block(c, arm->body, arm->nbody);
                        continue;
                    }
                    if (arm->result_kind)
                        fennec_error(s->line, 1, c->file,
                                     "Ok/Err pattern needs a Result subject");
                    if (arm->has_range) {
                        if (st->kind != TY_INT)
                            fennec_error(s->line, 1, c->file,
                                         "range patterns need an integer subject");
                        if (arm->hi < (arm->is_negative ? -arm->ival : arm->ival))
                            fennec_error(s->line, 1, c->file,
                                         "match range upper bound is below lower bound");
                    }
                    if (arm->enum_type) {
                        EnumDef *ed = find_enum(c, arm->enum_type);
                        if (!ed)
                            fennec_error(s->line, 1, c->file,
                                         "unknown enum '%s' in match pattern", arm->enum_type);
                        if (!enum_has_item(ed, arm->enum_item))
                            fennec_error(s->line, 1, c->file,
                                         "enum %s has no item '%s'", ed->name, arm->enum_item);
                    }
                    if (arm->guard)
                        check_condition(c, arm->guard, "'match' guard");
                    check_block(c, arm->body, arm->nbody);
                }
            }
            if (wild == 0 && st->kind == TY_RESULT && (!have_ok || !have_err))
                fennec_error(s->line, 1, c->file,
                             "match on Result is not exhaustive; cover both Ok(...) "
                             "and Err(...) or add a '_' arm");
            const char *pat_enum = NULL;
            for (int a = 0; a < s->u.match.narms && !pat_enum; a++)
                if (!s->u.match.arms[a].is_wild && s->u.match.arms[a].enum_type)
                    pat_enum = s->u.match.arms[a].enum_type;
            if (wild == 0 && pat_enum) {
                EnumDef *med = find_enum(c, pat_enum);
                char *missing = NULL;
                if (med)
                    for (int i = 0; i < med->nitems && !missing; i++) {
                        int covered = 0;
                        for (int a = 0; a < s->u.match.narms && !covered; a++) {
                            MatchArm *ma = &s->u.match.arms[a];
                            if (!ma->is_wild && !ma->guard && ma->enum_type &&
                                !strcmp(ma->enum_type, pat_enum) &&
                                !strcmp(ma->enum_item, med->items[i]))
                                covered = 1;
                        }
                        if (!covered) missing = med->items[i];
                    }
                if (missing)
                    fennec_error(s->line, 1, c->file,
                                 "match on enum %s is not exhaustive: missing %s.%s",
                                 pat_enum, pat_enum, missing);
            }
            if (wild == 0 && st->kind != TY_RESULT && !pat_enum)
                fennec_error(s->line, 1, c->file,
                             "match is not exhaustive; add a '_' arm");
            if (wild > 1)
                fennec_error(s->line, 1, c->file, "match has more than one '_' arm");
            break;
        }

        case ST_ARENA: {
            c->arena_depth++;
            check_block(c, s->u.arena_blk.body, s->u.arena_blk.n);
            c->arena_depth--;
            break;
        }

        case ST_UNSAFE: {
            int mark = c->nsyms;
            c->unsafe_depth++;
            for (int i = 0; i < s->u.unsafe_blk.n; i++)
                check_stmt(c, s->u.unsafe_blk.body[i]);
            c->unsafe_depth--;
            clear_temp_loans(c);
            scope_restore(c, mark);
            break;
        }

        case ST_SWITCH: {
            Type *ct = check_expr(c, s->u.sw.cond);
            clear_temp_loans(c);
            if (ct->kind != TY_INT && ct->kind != TY_BOOL)
                fennec_error(s->u.sw.cond->line, 1, c->file,
                             "switch needs an integer or bool, got %s",
                             type_display(ct));
            int have_else = 0;
            for (int i = 0; i < s->u.sw.ncases; i++) {
                SwitchCase *sc = &s->u.sw.cases[i];
                if (!sc->value) {
                    if (have_else)
                        fennec_error(sc->line, 1, c->file,
                                     "switch has more than one 'else' branch");
                    have_else = 1;
                } else {
                    long long v;
                    if (!switch_case_value(c, sc->value, &v))
                        fennec_error(sc->value->line, 1, c->file,
                                     "switch case must be an integer or enum constant");
                    for (int j = 0; j < i; j++) {
                        long long w;
                        if (s->u.sw.cases[j].value &&
                            switch_case_value(c, s->u.sw.cases[j].value, &w) && w == v)
                            fennec_error(sc->value->line, 1, c->file,
                                         "duplicate switch case %lld", v);
                    }
                }
                int mark = c->nsyms;
                c->block_depth++;
                c->switch_depth++;
                for (int j = 0; j < sc->nbody; j++) check_stmt(c, sc->body[j]);
                c->switch_depth--;
                c->block_depth--;
                clear_temp_loans(c);
                scope_restore(c, mark);
            }
            break;
        }

        case ST_BREAK:
            if (c->loop_depth == 0 && c->switch_depth == 0)
                fennec_error(s->line, 1, c->file, "'break' outside a loop or switch");
            break;

        case ST_CONTINUE:
            if (c->loop_depth == 0)
                fennec_error(s->line, 1, c->file, "'continue' outside a loop");
            break;
    }
}

/* ------------------------------------------------------------------ */
/* Top-level constants                                                 */
/* ------------------------------------------------------------------ */

static int const_ok(Ctx *c, Expr *e) {
    switch (e->kind) {
        case EX_INT: case EX_DOUBLE: case EX_STRING:
            return 1;
        case EX_UNARY:
            return (e->u.un.op == TK_MINUS || e->u.un.op == TK_TILDE ||
                    e->u.un.op == TK_NOT) && const_ok(c, e->u.un.e);
        case EX_BINARY:
            if (e->u.bin.l->vtype && e->u.bin.l->vtype->kind == TY_STRING)
                return 0;
            return const_ok(c, e->u.bin.l) && const_ok(c, e->u.bin.r);
        case EX_FIELD:
            return e->u.field.base->kind == EX_IDENT &&
                   find_enum(c, e->u.field.base->u.name) != NULL;
        default:
            return 0;
    }
}

static void check_consts(Ctx *c) {
    for (int i = 0; i < c->prog->nconsts; i++) {
        ConstDef *d = c->prog->consts[i];
        for (int j = 0; j < i; j++)
            if (!strcmp(c->prog->consts[j]->name, d->name))
                fennec_error(d->line, 1, c->file, "name '%s' defined twice", d->name);
        if (find_func(c, d->name))
            fennec_error(d->line, 1, c->file,
                         "'%s' is already a function", d->name);
        if (find_struct(c, d->name) || find_enum(c, d->name))
            fennec_error(d->line, 1, c->file,
                         "'%s' is already a type", d->name);
        d->type = resolve_type(c, d->type, d->line);
        if (d->type->kind != TY_INT && d->type->kind != TY_FLOAT &&
            d->type->kind != TY_BOOL && d->type->kind != TY_STRING)
            fennec_error(d->line, 1, c->file,
                         "a %s must be a number, bool or string, not %s",
                         d->is_mutable ? "global" : "constant",
                         type_display(d->type));
        check_expr_expected(c, d->value, d->type);
        if (!const_ok(c, d->value))
            fennec_error(d->line, 1, c->file,
                         "the initializer of '%s' is not a constant expression",
                         d->name);
    }
}

/* ------------------------------------------------------------------ */
/* Entry point                                                         */
/* ------------------------------------------------------------------ */

static void semantic_impl(Program *prog, const char *filename, int require_main,
                          int kernel_mode, int no_exit) {
    Ctx c;
    memset(&c, 0, sizeof(c));
    c.prog = prog;
    c.file = filename;
    c.kernel_mode = kernel_mode;
    int exported_api = !require_main;

    check_consts(&c);

    /* duplicate definitions */
    for (int i = 0; i < prog->nstructs; i++) {
        for (int j = i + 1; j < prog->nstructs; j++)
            if (!strcmp(prog->structs[i]->name, prog->structs[j]->name))
                fennec_error(prog->structs[j]->line, 1, filename,
                             "struct '%s' defined twice", prog->structs[i]->name);
        if (find_enum(&c, prog->structs[i]->name))
            fennec_error(prog->structs[i]->line, 1, filename,
                         "'%s' is defined as both a struct and an enum",
                         prog->structs[i]->name);
    }
    for (int i = 0; i < prog->nenums; i++) {
        for (int j = i + 1; j < prog->nenums; j++)
            if (!strcmp(prog->enums[i]->name, prog->enums[j]->name))
                fennec_error(prog->enums[j]->line, 1, filename,
                             "enum '%s' defined twice", prog->enums[i]->name);
        for (int k = 0; k < prog->enums[i]->nitems; k++)
            for (int l = k + 1; l < prog->enums[i]->nitems; l++)
                if (!strcmp(prog->enums[i]->items[k], prog->enums[i]->items[l]))
                    fennec_error(prog->enums[i]->line, 1, filename,
                                 "duplicate enum item '%s'", prog->enums[i]->items[k]);
    }
    for (int i = 0; i < prog->nfuncs; i++)
        for (int j = i + 1; j < prog->nfuncs; j++)
            if (!strcmp(prog->funcs[i]->name, prog->funcs[j]->name)) {
                if (prog->funcs[i]->is_extern && prog->funcs[j]->is_extern)
                    continue;
                fennec_error(prog->funcs[j]->line, 1, filename,
                             "function '%s' defined twice", prog->funcs[i]->name);
            }

    /* resolve declared types */
    for (int i = 0; i < prog->nstructs; i++) {
        StructDef *sd = prog->structs[i];
        for (int j = 0; j < sd->nfields; j++) {
            if (is_c_reserved(sd->fields[j].name))
                fennec_error(sd->fields[j].line, 1, filename,
                             "field name '%s' is reserved", sd->fields[j].name);
            sd->fields[j].type = resolve_type(&c, sd->fields[j].type, sd->fields[j].line);
            if (sd->fields[j].type->kind == TY_VOID)
                fennec_error(sd->fields[j].line, 1, filename,
                             "field '%s' cannot be void", sd->fields[j].name);
            if (sd->fields[j].type->kind == TY_RESULT)
                fennec_error(sd->fields[j].line, 1, filename,
                             "field '%s': a Result cannot be stored by value in a struct",
                             sd->fields[j].name);
            if (is_ref_kind(sd->fields[j].type))
                fennec_error(sd->fields[j].line, 1, filename,
                             "field '%s': references cannot be stored in struct fields",
                             sd->fields[j].name);
            for (int k = 0; k < j; k++)
                if (!strcmp(sd->fields[k].name, sd->fields[j].name))
                    fennec_error(sd->fields[j].line, 1, filename,
                                 "duplicate field '%s'", sd->fields[j].name);
        }
    }
    for (int i = 0; i < prog->nfuncs; i++) {
        Function *f = prog->funcs[i];
        for (int j = 0; j < f->nparams; j++) {
            f->params[j].type = resolve_type(&c, f->params[j].type, f->params[j].line);
            if (f->params[j].type->kind == TY_ARRAY)
                fennec_error(f->params[j].line, 1, filename,
                             "array parameter '%s' is not supported; use slice<T>",
                             f->params[j].name);
            if (is_ref_kind(f->params[j].type)) {
                if (f->is_extern)
                    fennec_error(f->params[j].line, 1, filename,
                                 "extern parameter '%s' cannot be a reference",
                                 f->params[j].name);
                if (exported_api)
                    fennec_error(f->params[j].line, 1, filename,
                                 "exported parameter '%s' cannot be a reference; "
                                 "use a raw pointer at the C ABI", f->params[j].name);
            }
        }
        if (f->ret) {
            f->ret = resolve_type(&c, f->ret, f->line);
            if (f->ret->kind == TY_ARRAY)
                fennec_error(f->line, 1, filename,
                             "a function cannot return an array; return slice<T>");
            if (is_ref_kind(f->ret))
                fennec_error(f->line, 1, filename,
                             "functions cannot return references");
        } else if (!f->is_main) {
            f->ret = type_void();
        }
        if (f->is_variadic) {
            if (!f->is_extern)
                fennec_error(f->line, 1, filename,
                             "only an extern function can be variadic");
            if (f->nparams == 0)
                fennec_error(f->line, 1, filename,
                             "a variadic extern needs at least one fixed parameter");
        }
        if (kernel_mode && !strcmp(f->name, "printf"))
            kernel_forbid(&c, f->line, "printf", "use an extern kernel logging function");
        if (f->section) {
            if (!f->section[0])
                fennec_error(f->line, 1, filename, "section name cannot be empty");
            for (const char *sp = f->section; *sp; sp++)
                if (*sp == '"' || *sp == '\\' || (unsigned char)*sp < 0x20)
                    fennec_error(f->line, 1, filename,
                                 "section name contains an invalid character");
        }
        if (f->is_main && (f->section || f->is_interrupt))
            fennec_error(f->line, 1, filename,
                         "main() cannot have section or interrupt attributes");
        if (f->is_extern && (f->section || f->is_interrupt))
            fennec_error(f->line, 1, filename,
                         "extern functions cannot have section or interrupt attributes");
        if (kernel_mode && f->is_main)
            fennec_error(f->line, 1, filename,
                         "the kernel profile is library-only; main is not allowed");
        if (f->is_extern && f->is_main)
            fennec_error(f->line, 1, filename, "main() cannot be extern");
        if (f->is_main) {
            if (f->nparams != 0)
                fennec_error(f->line, 1, filename, "main() takes no parameters");
            if (f->ret && f->ret->kind != TY_VOID && f->ret->kind != TY_INT)
                fennec_error(f->line, 1, filename, "main() must return int or void");
        }
    }

    int has_main = 0;
    for (int i = 0; i < prog->nfuncs; i++)
        if (prog->funcs[i]->is_main) has_main = 1;
    if (require_main && !has_main)
        fennec_error(1, 1, filename, "program has no 'func main()' entry point");

    /* check bodies: report one error per top-level statement and continue */
    fennec_error_count = 0;
    for (int i = 0; i < prog->nfuncs; i++) {
        Function *f = prog->funcs[i];
        if (f->is_extern) continue;
        c.cur = f;
        c.nsyms = 0;
        c.nloans = 0;
        c.defer_access = 0;
        c.block_depth = 0;
        c.loop_depth = 0;
        c.unsafe_depth = 0;
        c.switch_depth = 0;
        c.arena_depth = 0;
        for (int j = 0; j < f->nparams; j++) {
            Sym *ps = sym_add(&c, f->params[j].name, f->params[j].type,
                              f->params[j].line);
            if (type_has_slice(&c, ps->type, 0))
                ps->prov_local |= PROV_PARAM_SLICE;
            if (is_ref_kind(ps->type)) {
                ps->ref_loan = loan_add(&c, ps->id, ps->id, NULL,
                                        ps->type->ref_kind, -1,
                                        f->params[j].line);
            }
        }
        for (volatile int j = 0; j < f->nbody; j++) {
            int save_nsyms = c.nsyms;
            int save_nloans = c.nloans;
            int save_block = c.block_depth;
            int save_loop = c.loop_depth;
            int save_unsafe = c.unsafe_depth;
            int save_switch = c.switch_depth;
            int before = fennec_error_count;
            fennec_error_collect = 1;
            if (setjmp(fennec_error_jmp) == 0)
                check_stmt(&c, f->body[j]);
            fennec_error_collect = 0;
            if (fennec_error_count != before) {
                scope_restore(&c, save_nsyms);
                c.nloans = save_nloans;
                c.defer_access = 0;
                c.block_depth = save_block;
                c.loop_depth = save_loop;
                c.unsafe_depth = save_unsafe;
                c.switch_depth = save_switch;
            }
        }
    }
    fennec_error_collect = 0;
    if (fennec_error_count) {
        if (!fennec_error_silent)
            fprintf(stderr, "fennec: %d semantic error(s) in %s\n",
                    fennec_error_count, filename);
        if (!no_exit) exit(1);
    }
}

void fennec_semantic(Program *prog, const char *filename) {
    semantic_impl(prog, filename, 1, 0, 0);
}

void fennec_semantic_lib(Program *prog, const char *filename) {
    semantic_impl(prog, filename, 0, 0, 0);
}

void fennec_semantic_kernel_lib(Program *prog, const char *filename) {
    semantic_impl(prog, filename, 0, 1, 0);
}

int fennec_semantic_probe(Program *prog, const char *filename) {
    int saved_collect = fennec_error_collect;
    int saved_count = fennec_error_count;
    fennec_error_count = 0;
    semantic_impl(prog, filename, 1, 0, 1);
    int errors = fennec_error_count;
    fennec_error_count = saved_count;
    fennec_error_collect = saved_collect;
    return errors;
}

