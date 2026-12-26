#ifndef FENNEC_H
#define FENNEC_H

#include <stddef.h>

#define FENNEC_ASM_MAX_OUTPUTS 2
#define FENNEC_ASM_MAX_INPUTS 4
#define FENNEC_ASM_MAX_OPERANDS (FENNEC_ASM_MAX_OUTPUTS + FENNEC_ASM_MAX_INPUTS)

/* ------------------------------------------------------------------ */
/* Tokens                                                              */
/* ------------------------------------------------------------------ */

typedef enum {
    TK_EOF, TK_IDENT, TK_INT, TK_DOUBLE, TK_STRING,

    /* keywords */
    TK_FUNC, TK_LET, TK_IF, TK_ELSE, TK_WHILE, TK_FOR, TK_IN,
TK_RETURN, TK_IMPORT, TK_PRINT, TK_TRUE, TK_FALSE, TK_EXTERN,
TK_STRUCT, TK_ENUM, TK_MATCH, TK_SWITCH, TK_CASE, TK_DEFER, TK_BREAK, TK_CONTINUE, TK_CONST, TK_GLOBAL,
TK_PTR, TK_FN, TK_UNSAFE, TK_PACKED, TK_SIZEOF, TK_OFFSETOF, TK_VOLATILE, TK_ARENA,
TK_NULL,

    /* punctuation */
    TK_LPAREN, TK_RPAREN, TK_LBRACKET, TK_RBRACKET, TK_LBRACE, TK_RBRACE,
    TK_COMMA, TK_SEMI, TK_COLON, TK_DOT, TK_DOTDOT, TK_ELLIPSIS, TK_QUESTION,
    TK_ARROW, TK_FATARROW, TK_BLOCK_OPEN, TK_BLOCK_CLOSE,

    /* operators */
    TK_PLUS, TK_MINUS, TK_STAR, TK_SLASH, TK_PERCENT,
    TK_ASSIGN, TK_EQ, TK_NEQ, TK_LT, TK_LE, TK_GT, TK_GE,
    TK_AND, TK_OR, TK_NOT, TK_AMP, TK_PIPE, TK_CARET, TK_TILDE, TK_SHL, TK_SHR,
    TK_AS
} TokenType;

typedef struct {
    TokenType type;
    int line;
    int col;
    char *text;
    long long ival;
    double dval;
} Token;

/* ------------------------------------------------------------------ */
/* Types                                                               */
/* ------------------------------------------------------------------ */

typedef struct Type Type;

typedef enum {
    TY_INT, TY_FLOAT, TY_BOOL, TY_STRING, TY_VOID,
    TY_ARRAY, TY_SLICE, TY_STRUCT, TY_ENUM, TY_RESULT,
    TY_PTR, TY_NULL, TY_FN
} TypeKind;

struct Type {
    TypeKind kind;
    int bits;        /* int / float width */
    int is_signed;   /* ints */
    int is_volatile; /* volatile qualifier (codegen only) */
    int is_noreturn; /* return type written as noreturn */
    int ref_kind;    /* TY_PTR: 0 raw ptr, 1 shared ref, 2 mutable ref */
    Type *elem;      /* array / slice / pointer element; Result ok type */
    Type *err;       /* Result error type */
    int len;         /* array length */
    char *name;      /* struct / enum name */
    Type **params;   /* fn parameter types */
    int nparams;     /* fn parameter count */
    Type *ret;       /* fn return type */
};

Type *type_int(int bits, int is_signed);
Type *type_float(int bits);
Type *type_bool(void);
Type *type_string(void);
Type *type_void(void);
Type *type_array(Type *elem, int len);
Type *type_slice(Type *elem);
Type *type_result(Type *ok, Type *err);
Type *type_named(const char *name);
Type *type_ptr(Type *elem);
Type *type_ref(Type *elem, int ref_kind);
Type *type_fn(Type **params, int nparams, Type *ret);
Type *type_null(void);
int   type_equal(Type *a, Type *b);
const char *type_display(Type *t);

/* ------------------------------------------------------------------ */
/* Abstract syntax tree                                                */
/* ------------------------------------------------------------------ */

typedef struct Expr Expr;
typedef struct Stmt Stmt;

typedef enum {
    EX_INT, EX_DOUBLE, EX_STRING, EX_IDENT, EX_BINARY, EX_UNARY, EX_CALL,
    EX_INDEX, EX_FIELD, EX_ARRAY_LIT, EX_STRUCT_LIT, EX_SLICE_RANGE, EX_TRY,
    EX_NULL, EX_SIZEOF, EX_OFFSETOF, EX_CAST
} ExprKind;

typedef struct {
    char *name;
    Expr *value;
} StructInitField;

struct Expr {
    ExprKind kind;
    int line;
    Type *vtype;     /* filled by the semantic pass */
    int is_fn_ref;   /* EX_IDENT naming a function (takes its address) */
    int is_named_const; /* EX_IDENT naming a top-level const or global */
    int ref_loan_id; /* semantic: loan authorising a reference value */
    int prov_local;  /* semantic: local/parameter slice provenance bits */
    int prov_arena;  /* semantic: arena depth this value may be allocated in */
    union {
        long long ival;
        double dval;
        char *sval;
        char *name;
        struct { Expr *l; TokenType op; Expr *r; } bin;
        struct { TokenType op; Expr *e; int is_mut; } un;
        struct { char *name; Expr **args; int nargs; int is_indirect; } call;
        struct { Expr *base; Expr *index; } index;          /* EX_INDEX / EX_SLICE_RANGE */
        struct { Expr *base; Expr *lo; Expr *hi; } slice;   /* EX_SLICE_RANGE */
        struct { Expr *base; char *field; } field;
        struct { Expr **items; int n; int repeat; } arr;    /* repeat>=0 -> [x; N] */
        struct { char *name; StructInitField *fields; int nfields; } slit;
        struct { Expr *e; } attempt;                         /* EX_TRY: e? */
        struct { Type *type; } sz;                           /* sizeof(T) */
        struct { Type *type; char *field; } ofs;             /* offsetof(T, f) */
        struct { Expr *e; Type *type; } cast;                /* e as T */
    } u;
};

typedef enum {
    ST_LET, ST_EXPR, ST_IF, ST_WHILE, ST_FOR, ST_RETURN, ST_PRINT,
    ST_DEFER, ST_MATCH, ST_SWITCH, ST_BREAK, ST_CONTINUE, ST_UNSAFE, ST_ARENA
} StmtKind;

typedef enum {
    PAT_WILD, PAT_IDENT, PAT_STRUCT, PAT_ARRAY
} PatternKind;

typedef struct Pattern Pattern;

typedef struct {
    char *name;        /* struct field name */
    Pattern *pattern;
} PatternField;

struct Pattern {
    PatternKind kind;
    int line;
    char *name;        /* identifier binding or struct type name */
    Type *type;        /* filled by the semantic pass */
    PatternField *fields;
    int nfields;
    Pattern **elems;
    int nelems;
};

typedef struct {
    int is_wild;
    int is_negative;
    long long ival;
    int has_range;
    int range_inclusive;
    long long hi;
    char *enum_type;   /* NULL unless an enum item pattern */
    char *enum_item;
    int result_kind;   /* 0 none, 1 Ok(...), 2 Err(...) */
    Pattern *bind;     /* payload pattern, or NULL for Ok()/_ */
    Expr *guard;       /* optional `if <expr>` after the pattern */
    Stmt **body;
    int nbody;
} MatchArm;

typedef struct {
    Expr *value;       /* NULL for else */
    Stmt **body;
    int nbody;
    int line;
} SwitchCase;

struct Stmt {
    StmtKind kind;
    int line;
    union {
        struct { Pattern *pattern; char *name; Type *decl; Expr *init; } let; /* decl may be NULL */
        Expr *expr;
        struct { Expr *cond; int is_let; int let_kind; Pattern *let_bind; Expr *let_expr;
                 Stmt **then_body; int then_n;
                 Stmt **else_body; int else_n; } iff;
        struct { Expr *cond; int is_let; int let_kind; Pattern *let_bind; Expr *let_expr;
                 Stmt **body; int n; } wh;
        struct { char *var; Expr *from; Expr *to; Expr *coll; int is_range;
                 Type *elem; int coll_is_slice; Stmt **body; int n; } fr;
        Expr *ret;
        struct { Expr **args; int n; } print;
        Stmt *deferred;
        struct { Expr *subject; MatchArm *arms; int narms; int is_result; } match;
        struct { Expr *cond; SwitchCase *cases; int ncases; } sw;
        struct { Stmt **body; int n; } unsafe_blk;
        struct { Stmt **body; int n; } arena_blk;
    } u;
};

/* ------------------------------------------------------------------ */
/* Declarations                                                        */
/* ------------------------------------------------------------------ */

typedef struct {
    char *name;
    Type *type;
    int line;
} Param;

typedef struct {
    char *name;
    Param *fields;
    int nfields;
    int is_packed;
    int line;
} StructDef;

typedef struct {
    char *name;
    char **items;
    int nitems;
    int line;
} EnumDef;

typedef struct {
    char *name;
    Param *params;
    int nparams;
    Type *ret;          /* NULL -> int */
    int is_main;
    int is_extern;      /* declared C function (no body) */
    int is_variadic;    /* extern "C" func f(T, ...) */
    char *section;      /* section("name") function attribute */
    int is_interrupt;   /* interrupt function attribute */
    int line;
    char *filename;     /* source file, for #line */
    Stmt **body;
    int nbody;
} Function;

typedef struct {
    char *name;
    Type *type;
    Expr *value;
    int line;
    int is_mutable;  /* top-level 'global' (mutable) vs 'const' */
} ConstDef;

typedef struct {
    char **imports;
    int nimports;
    Function **funcs;
    int nfuncs;
    StructDef **structs;
    int nstructs;
    EnumDef **enums;
    int nenums;
    ConstDef **consts;
    int nconsts;
} Program;

/* ------------------------------------------------------------------ */
/* Pipeline                                                            */
/* ------------------------------------------------------------------ */

Token   *fennec_lex(const char *src, int *out_count, const char *filename);
Program *fennec_parse(Token *tokens, int count, const char *filename);
void     fennec_semantic(Program *prog, const char *filename);
void     fennec_semantic_lib(Program *prog, const char *filename);
void     fennec_semantic_kernel_lib(Program *prog, const char *filename);
int      fennec_semantic_probe(Program *prog, const char *filename);
void     fennec_set_asm_target(const char *target);
typedef struct {
    int freestanding; /* no libc prelude; hooks + __fennec_entry */
    int library;      /* static-library build: exported runtime init/cleanup */
    int kernel;       /* embedded kernel profile (library only, no runtime services) */
} GenOptions;
void     fennec_generate(Program *prog, const char *out_path, const char *filename);
void     fennec_generate_opts(Program *prog, const char *out_path,
                              const char *filename, GenOptions opts);
void     fennec_generate_header(Program *prog, const char *header_path,
                                const char *filename);
void     fennec_generate_header_opts(Program *prog, const char *header_path,
                                     const char *filename, GenOptions opts);

/* merge `src` into `dst` (used for multi-file builds) */
void fennec_program_merge(Program *dst, Program *src);

/* ------------------------------------------------------------------ */
/* Utilities                                                           */
/* ------------------------------------------------------------------ */

void *xmalloc(size_t n);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noreturn))
#endif
void  fennec_error(int line, int col, const char *filename, const char *fmt, ...);

#include <setjmp.h>
extern int fennec_error_collect;
extern int fennec_error_count;
extern int fennec_error_silent;
extern jmp_buf fennec_error_jmp;

#endif /* FENNEC_H */

