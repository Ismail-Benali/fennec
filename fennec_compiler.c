#include "fennec.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <ctype.h>
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

/* ------------------------------------------------------------------ */
/* Memory helpers                                                      */
/* ------------------------------------------------------------------ */

void *xmalloc(size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) {
        fprintf(stderr, "fennec: out of memory\n");
        exit(1);
    }
    return p;
}

void *xrealloc(void *p, size_t n) {
    void *q = realloc(p, n ? n : 1);
    if (!q) {
        fprintf(stderr, "fennec: out of memory\n");
        exit(1);
    }
    return q;
}

char *xstrdup(const char *s) {
    size_t n = strlen(s) + 1;
    char *p = (char *)xmalloc(n);
    memcpy(p, s, n);
    return p;
}

int fennec_error_collect = 0;
int fennec_error_count = 0;
int fennec_error_silent = 0;
jmp_buf fennec_error_jmp;

typedef struct {
    char *name;
    char *text;
} DiagSource;

static DiagSource *g_diag_sources;
static int g_ndiag_sources;
static int g_diag_cap;

static void diag_register_source(const char *name, const char *text) {
    for (int i = 0; i < g_ndiag_sources; i++) {
        if (!strcmp(g_diag_sources[i].name, name)) {
            free(g_diag_sources[i].text);
            g_diag_sources[i].text = xstrdup(text);
            return;
        }
    }
    if (g_ndiag_sources >= g_diag_cap) {
        g_diag_cap = g_diag_cap ? g_diag_cap * 2 : 16;
        g_diag_sources = (DiagSource *)xrealloc(
            g_diag_sources, sizeof(DiagSource) * (size_t)g_diag_cap);
    }
    g_diag_sources[g_ndiag_sources].name = xstrdup(name);
    g_diag_sources[g_ndiag_sources].text = xstrdup(text);
    g_ndiag_sources++;
}

static const char *diag_source_for(const char *name) {
    for (int i = 0; i < g_ndiag_sources; i++)
        if (!strcmp(g_diag_sources[i].name, name))
            return g_diag_sources[i].text;
    return NULL;
}

static const char *default_cc_name(void) {
    const char *cc = getenv("FENNEC_CC");
    if (cc && cc[0]) return cc;
    cc = getenv("CC");
    if (cc && cc[0]) return cc;
    return "gcc";
}

static void diag_print_excerpt(const char *filename, int line, int col) {
    const char *src = diag_source_for(filename);
    if (!src || line <= 0) return;
    const char *p = src;
    int current = 1;
    while (current < line && *p) {
        if (*p == '\n') current++;
        p++;
    }
    if (current != line) return;
    const char *end = strchr(p, '\n');
    size_t len = end ? (size_t)(end - p) : strlen(p);
    while (len > 0 && p[len - 1] == '\r') len--;

    char number[32];
    int width = snprintf(number, sizeof(number), "%d", line);
    fprintf(stderr, "  %*d | %.*s\n", width, line, (int)len, p);

    int caret = col < 1 ? 1 : col;
    if (len > 0 && caret > (int)len + 1) caret = (int)len + 1;
    fprintf(stderr, "  %*s | ", width, "");
    for (int i = 0; i < caret - 1 && i < (int)len; i++)
        fputc(p[i] == '\t' ? '\t' : ' ', stderr);
    fputs("^\n", stderr);
}

void fennec_error(int line, int col, const char *filename, const char *fmt, ...) {
    if (!fennec_error_silent) {
        fflush(stdout);
        fprintf(stderr, "%s:%d:%d: error: ", filename, line, col);
        va_list ap;
        va_start(ap, fmt);
        vfprintf(stderr, fmt, ap);
        va_end(ap);
        fputc('\n', stderr);
        diag_print_excerpt(filename, line, col);
    }
    if (fennec_error_collect) {
        fennec_error_count++;
        longjmp(fennec_error_jmp, 1);
    }
    exit(1);
}

/* ------------------------------------------------------------------ */
/* Program merge (multi-file builds)                                   */
/* ------------------------------------------------------------------ */

static void append_ptr(void ***arr, int *n, void *item) {
    *arr = xrealloc(*arr, sizeof(void *) * (size_t)(*n + 1));
    (*arr)[(*n)++] = item;
}

void fennec_program_merge(Program *dst, Program *src) {
    for (int i = 0; i < src->nimports; i++)
        append_ptr((void ***)&dst->imports, &dst->nimports, src->imports[i]);
    for (int i = 0; i < src->nfuncs; i++)
        append_ptr((void ***)&dst->funcs, &dst->nfuncs, src->funcs[i]);
    for (int i = 0; i < src->nstructs; i++)
        append_ptr((void ***)&dst->structs, &dst->nstructs, src->structs[i]);
    for (int i = 0; i < src->nenums; i++)
        append_ptr((void ***)&dst->enums, &dst->nenums, src->enums[i]);
    for (int i = 0; i < src->nconsts; i++)
        append_ptr((void ***)&dst->consts, &dst->nconsts, src->consts[i]);
}

/* ------------------------------------------------------------------ */
/* File handling                                                       */
/* ------------------------------------------------------------------ */

static char *read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "fennec: cannot open '%s'\n", path);
        exit(1);
    }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size < 0) size = 0;

    char *buf = (char *)xmalloc((size_t)size + 1);
    size_t got = fread(buf, 1, (size_t)size, f);
    buf[got] = '\0';
    fclose(f);
    diag_register_source(path, buf);
    return buf;
}

/* program.fnc -> program.c (in the same folder) */
static char *default_output(const char *input) {
    size_t n = strlen(input);
    char *out = (char *)xmalloc(n + 3);

    size_t last_dot = 0, last_sep = 0;
    int have_dot = 0;
    for (size_t i = 0; i < n; i++) {
        if (input[i] == '.') { last_dot = i; have_dot = 1; }
        if (input[i] == '/' || input[i] == '\\') last_sep = i;
    }
    if (have_dot && last_dot > last_sep) {
        memcpy(out, input, last_dot);
        strcpy(out + last_dot, ".c");
    } else {
        strcpy(out, input);
        strcat(out, ".c");
    }
    return out;
}

static Program *compile_one(const char *path) {
    char *src = read_file(path);
    int ntokens = 0;
    Token *tokens = fennec_lex(src, &ntokens, path);
    return fennec_parse(tokens, ntokens, path);
}

static void load_program(const char *path, Program *all, char ***visited, int *nv);
static int file_exists(const char *path);

static Program *compile_inputs(char **inputs, int n) {
    Program *all = (Program *)xmalloc(sizeof(Program));
    memset(all, 0, sizeof(*all));
    char **visited = NULL;
    int nv = 0;
    for (int i = 0; i < n; i++)
        load_program(inputs[i], all, &visited, &nv);
    return all;
}

/* ------------------------------------------------------------------ */
/* Minimal fennec.toml reader                                         */
/* ------------------------------------------------------------------ */

static int is_ident_char(char c) {
    return isalnum((unsigned char)c) || c == '_';
}

static const char *find_key(const char *text, const char *key) {
    size_t kl = strlen(key);
    const char *p = text;
    while ((p = strstr(p, key)) != NULL) {
        int lb = (p == text) || !is_ident_char(p[-1]);
        int rb = !is_ident_char(p[kl]);
        if (lb && rb) return p;
        p += kl;
    }
    return NULL;
}

static char *toml_string_key(const char *text, const char *key) {
    const char *p = find_key(text, key);
    if (!p) return NULL;
    const char *eq = strchr(p, '=');
    if (!eq) return NULL;
    const char *q = strchr(eq, '"');
    if (!q) return NULL;
    const char *r = strchr(q + 1, '"');
    if (!r) return NULL;
    size_t len = (size_t)(r - q - 1);
    char *s = (char *)xmalloc(len + 1);
    memcpy(s, q + 1, len);
    s[len] = '\0';
    return s;
}

static int toml_bool_key(const char *text, const char *key) {
    const char *p = find_key(text, key);
    if (!p) return 0;
    const char *eq = strchr(p, '=');
    if (!eq) return 0;
    eq++;
    while (*eq == ' ' || *eq == '\t') eq++;
    return strncmp(eq, "true", 4) == 0;
}

static char *toml_output(const char *text) {
    return toml_string_key(text, "output");
}

static int toml_sources(const char *text, char ***out) {
    *out = NULL;
    const char *p = find_key(text, "sources");
    if (!p) return 0;
    const char *eq = strchr(p, '=');
    if (!eq) return 0;
    const char *lb = strchr(eq, '[');
    if (!lb) return 0;

    const char *q = lb + 1;
    int n = 0;
    for (;;) {
        while (*q && *q != '"' && *q != ']') q++;
        if (*q == ']' || !*q) break;
        q++;
        const char *s = q;
        while (*q && *q != '"') q++;
        if (!*q) break;
        size_t len = (size_t)(q - s);
        char *item = (char *)xmalloc(len + 1);
        memcpy(item, s, len);
        item[len] = '\0';
        *out = (char **)xrealloc(*out, sizeof(char *) * (size_t)(n + 1));
        (*out)[n++] = item;
        q++;
    }
    return n;
}

static char *dir_of(const char *path) {
    size_t n = strlen(path), sep = 0;
    int have = 0;
    for (size_t i = 0; i < n; i++)
        if (path[i] == '/' || path[i] == '\\') { sep = i; have = 1; }
    if (!have) return xstrdup("");
    char *d = (char *)xmalloc(sep + 2);
    memcpy(d, path, sep + 1);
    d[sep + 1] = '\0';
    return d;
}

static int is_absolute(const char *p) {
    if (p[0] == '/' || p[0] == '\\') return 1;
    if (isalpha((unsigned char)p[0]) && p[1] == ':') return 1;
    return 0;
}

static char *join_path(const char *base, const char *rel) {
    if (is_absolute(rel) || !base[0]) return xstrdup(rel);
    size_t bl = strlen(base), rl = strlen(rel);
    char *p = (char *)xmalloc(bl + rl + 1);
    memcpy(p, base, bl);
    memcpy(p + bl, rel, rl + 1);
    return p;
}

/* ------------------------------------------------------------------ */
/* Module loading (import)                                             */
/* ------------------------------------------------------------------ */

static int file_exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

static int ends_with(const char *s, const char *suf) {
    size_t ls = strlen(s), lf = strlen(suf);
    return ls >= lf && !strcmp(s + ls - lf, suf);
}

static int is_c_header(const char *im) {
    return ends_with(im, ".h") || ends_with(im, ".H");
}

/* Build the path stem for `im`: dotted names become directories and an
   explicit .fncx/.fnc suffix is kept as written. */
static char *module_stem(const char *im) {
    size_t l = strlen(im);
    char *p;
    if (ends_with(im, ".fncx") || ends_with(im, ".fnc")) return xstrdup(im);
    p = (char *)xmalloc(l + 1);
    if (strchr(im, '/') || strchr(im, '\\')) {
        memcpy(p, im, l + 1);
        return p;
    }
    for (size_t i = 0; i < l; i++) p[i] = (im[i] == '.') ? '/' : im[i];
    p[l] = '\0';
    return p;
}

static char *try_module_file(const char *name, const char *base) {
    char *p = join_path(base, name);
    if (file_exists(p)) return p;
    if (file_exists(name)) return xstrdup(name);
    return NULL;
}

static char *resolve_module(const char *im, const char *cur_file) {
    char *stem = module_stem(im);
    char *base = dir_of(cur_file);
    char *found = NULL;

    if (ends_with(stem, ".fncx") || ends_with(stem, ".fnc")) {
        found = try_module_file(stem, base);
    } else {
        /* Prefer a module-only .fncx file, then a regular .fnc file. */
        size_t n = strlen(stem);
        char *cand = (char *)xmalloc(n + 6);
        memcpy(cand, stem, n);
        memcpy(cand + n, ".fncx", 6);
        found = try_module_file(cand, base);
        if (!found) {
            memcpy(cand + n, ".fnc", 5);
            found = try_module_file(cand, base);
        }
    }

    if (found) return found;
    fprintf(stderr, "fennec: cannot find module '%s' (imported from %s)\n", im, cur_file);
    exit(1);
}

static int visited_has(char **v, int n, const char *p) {
    for (int i = 0; i < n; i++)
        if (!strcmp(v[i], p)) return 1;
    return 0;
}

static void visited_add(char ***v, int *n, const char *p) {
    *v = (char **)xrealloc(*v, sizeof(char *) * (size_t)(*n + 1));
    (*v)[(*n)++] = xstrdup(p);
}

static void load_program(const char *path, Program *all, char ***visited, int *nv) {
    if (visited_has(*visited, *nv, path)) return;
    visited_add(visited, nv, path);

    Program *p = compile_one(path);
    if (ends_with(path, ".fncx")) {
        for (int i = 0; i < p->nfuncs; i++) {
            if (p->funcs[i]->is_main) {
                fprintf(stderr,
                        "fennec: %s:%d: error: a .fncx module must not define main\n",
                        path, p->funcs[i]->line);
                exit(1);
            }
        }
    }
    for (int i = 0; i < p->nimports; i++) {
        if (is_c_header(p->imports[i])) continue;
        char *rp = resolve_module(p->imports[i], path);
        load_program(rp, all, visited, nv);
    }
    fennec_program_merge(all, p);
}

/* ------------------------------------------------------------------ */
/* Commands                                                            */
/* ------------------------------------------------------------------ */

static void usage(const char *argv0) {
    fprintf(stderr,
            "Fennec compiler\n"
            "usage: %s <input.fnc> [more.fnc ...] [-o output.c]\n"
            "       %s lib <input.fnc> [more.fnc ...] [-o libfoo.a] [--freestanding] "
            "[--kernel] [--target <cortex-m3|riscv32>]\n"
            "       %s cross <input.fnc> --target <cortex-m3|riscv32> [-o out.elf] [--cc compiler]\n"
            "       %s build [fennec.toml] [--target <cortex-m3|riscv32>]\n"
            "       %s check <input.fnc> [more.fnc ...] [--target <cortex-m3|riscv32>]\n"
            "       %s ffi <input.fnc> [more.fnc ...] [--strict]\n"
            "       %s run [--cc compiler] <input.fnc> [args...]\n"
            "       %s test [tests-dir]\n", argv0, argv0, argv0, argv0, argv0, argv0, argv0, argv0);
}

static char *find_executable(const char *name) {
    if (strchr(name, '/') || strchr(name, '\\'))
        return file_exists(name) ? xstrdup(name) : NULL;
    if (file_exists(name)) return xstrdup(name);

    const char *path = getenv("PATH");
    if (!path) return NULL;
    char *copy = xstrdup(path);
    char *p = copy;
    for (;;) {
#ifdef _WIN32
        char *end = strchr(p, ';');
#else
        char *end = strchr(p, ':');
#endif
        if (end) *end = '\0';
        size_t l = strlen(p);
        if (l >= 2 && p[0] == '"' && p[l - 1] == '"') {
            p[l - 1] = '\0';
            p++;
        }
        if (*p) {
            size_t need = strlen(p) + strlen(name) + 8;
            char *cand = (char *)xmalloc(need);
#ifdef _WIN32
            snprintf(cand, need, "%s\\%s", p, name);
#else
            snprintf(cand, need, "%s/%s", p, name);
#endif
            if (file_exists(cand)) return cand;
            size_t l0 = strlen(cand);
            memcpy(cand + l0, ".exe", 5);
            if (file_exists(cand)) return cand;
            free(cand);
        }
        if (!end) break;
        p = end + 1;
    }
    return NULL;
}

static int run_cmd_tmp(const char *dir, const char *cmdline) {
    char *full = (char *)xmalloc(strlen(dir) * 2 + strlen(cmdline) + 64);
    sprintf(full, "set \"TMP=%s\" && set \"TEMP=%s\" && %s", dir, dir, cmdline);
    int rc = system(full);
    free(full);
    return rc;
}

static char *with_ext(const char *input, const char *ext) {
    size_t n = strlen(input), cut = n;
    for (size_t i = 0; i < n; i++) {
        if (input[i] == '/' || input[i] == '\\') cut = n;
        else if (input[i] == '.') cut = i;
    }
    char *o = (char *)xmalloc(cut + strlen(ext) + 1);
    memcpy(o, input, cut);
    strcpy(o + cut, ext);
    return o;
}

static int run_program(const char *exe, int argc, char **argv, int first) {
    int n = argc - first;
    char **args = (char **)xmalloc(sizeof(char *) * (size_t)(n + 2));
    args[0] = (char *)exe;
    for (int i = 0; i < n; i++) args[i + 1] = argv[first + i];
    args[n + 1] = NULL;
#ifdef _WIN32
    int rc = (int)_spawnv(_P_WAIT, exe, (const char *const *)args);
    if (rc == -1) perror("fennec: cannot run program");
    free(args);
    return rc;
#else
    execv(exe, args);
    perror("fennec: cannot run program");
    return 1;
#endif
}

static int cmd_run(int argc, char **argv) {
    if (argc < 3) { usage(argv[0]); return 2; }
    int argi = 2;
    const char *ccname = NULL;
    while (argi < argc && argv[argi][0] == '-') {
        if (!strcmp(argv[argi], "--cc")) {
            if (argi + 1 >= argc) {
                fprintf(stderr, "fennec: --cc needs a compiler name\n");
                return 2;
            }
            ccname = argv[argi + 1];
            argi += 2;
        } else {
            fprintf(stderr, "fennec: unknown option '%s'\n", argv[argi]);
            return 2;
        }
    }
    if (argi >= argc) { usage(argv[0]); return 2; }
    const char *input = argv[argi];
    char *one = (char *)input;
    char *c = default_output(input);
#ifdef _WIN32
    char *exe = with_ext(input, ".exe");
#else
    char *exe = with_ext(input, ".out");
#endif
    Program *prog = compile_inputs(&one, 1);
    fennec_semantic(prog, input);
    fennec_generate(prog, c, input);

    const char *ccn = ccname ? ccname : default_cc_name();
    char *gcc = find_executable(ccn);
    if (!gcc) {
        fprintf(stderr, "fennec: C compiler '%s' not found\n", ccn);
        return 1;
    }
    char cmd[4096];
    snprintf(cmd, sizeof(cmd), "\"%s\" -std=c11 -O2 \"%s\" -o \"%s\" -lm", gcc, c, exe);
    char *od = dir_of(c);
    if (run_cmd_tmp(od[0] ? od : ".", cmd) != 0) {
        fprintf(stderr, "fennec: C compilation failed\n");
        return 1;
    }
    return run_program(exe, argc, argv, argi + 1);
}

static int cmd_test(int argc, char **argv) {
    const char *dir = (argc >= 3) ? argv[2] : "tests";
    const char *names[2] = { "run.ps1", "negative.ps1" };
    char *ps = find_executable("powershell");
    if (!ps) ps = find_executable("pwsh");
    if (!ps) {
        fprintf(stderr, "fennec: powershell not found in PATH\n");
        return 1;
    }
    int ran = 0, failed = 0;
    for (int i = 0; i < 2; i++) {
        char path[1024];
        snprintf(path, sizeof(path), "%s/%s", dir, names[i]);
        if (!file_exists(path)) continue;
        ran = 1;
        char cmd[2048];
        snprintf(cmd, sizeof(cmd),
                 "\"%s\" -NoProfile -ExecutionPolicy Bypass -File \"%s\"", ps, path);
        if (run_cmd_tmp(dir, cmd) != 0) failed = 1;
    }
    if (!ran) {
        fprintf(stderr, "fennec: no test scripts found in '%s'\n", dir);
        return 1;
    }
    return failed ? 1 : 0;
}

typedef struct {
    const char *name;
    const char *cc;
    const char *archflags;
} CrossTarget;

static const CrossTarget cross_targets[] = {
    { "cortex-m3", "arm-none-eabi-gcc", "-mthumb -mcpu=cortex-m3" },
    { "riscv32", "riscv64-unknown-elf-gcc", "-march=rv32i -mabi=ilp32" },
    { NULL, NULL, NULL }
};

static const CrossTarget *find_cross_target(const char *name) {
    for (int i = 0; cross_targets[i].name; i++)
        if (!strcmp(cross_targets[i].name, name)) return &cross_targets[i];
    return NULL;
}

static int select_asm_target(const char *name) {
    if (!find_cross_target(name)) {
        fprintf(stderr, "fennec: unknown target '%s' (available: cortex-m3, riscv32)\n",
                name);
        return 0;
    }
    fennec_set_asm_target(name);
    return 1;
}

static int cmd_build(int argc, char **argv) {
    const char *toml = "fennec.toml";
    const char *target_opt = NULL;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--target")) {
            if (i + 1 >= argc) {
                fprintf(stderr, "fennec: --target needs a target name\n");
                return 2;
            }
            target_opt = argv[++i];
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "fennec: unknown option '%s'\n", argv[i]);
            return 2;
        } else {
            toml = argv[i];
        }
    }
    char *text = read_file(toml);

    char **rel = NULL;
    int n = toml_sources(text, &rel);
    if (n == 0) {
        fprintf(stderr, "fennec: '%s' has no 'sources = [...]'\n", toml);
        return 1;
    }

    char *base = dir_of(toml);
    char **inputs = (char **)xmalloc(sizeof(char *) * (size_t)n);
    for (int i = 0; i < n; i++) inputs[i] = join_path(base, rel[i]);

    char *out_rel = toml_output(text);
    char *output = out_rel ? join_path(base, out_rel) : default_output(inputs[0]);

    char *toml_target = toml_string_key(text, "target");
    const char *target = target_opt ? target_opt : toml_target;
    if (target && !select_asm_target(target)) return 2;

    Program *prog = compile_inputs(inputs, n);
    fennec_semantic(prog, inputs[0]);
    int fs = toml_bool_key(text, "freestanding");
    GenOptions gopts;
    memset(&gopts, 0, sizeof(gopts));
    gopts.freestanding = fs;
    gopts.library = 0;
    fennec_generate_opts(prog, output, inputs[0], gopts);

    char *ccname = toml_string_key(text, "cc");
    char *exe_rel = toml_string_key(text, "exe");
    char *cflags = toml_string_key(text, "cflags");
    char *ldflags = toml_string_key(text, "ldflags");
    char *linker = toml_string_key(text, "linker");
    if (!ccname && target) {
        size_t tl = strlen(target);
        size_t need = tl + 8;
        ccname = (char *)xmalloc(need);
        if (tl >= 3 && !strcmp(target + tl - 3, "gcc"))
            snprintf(ccname, need, "%s", target);
        else
            snprintf(ccname, need, "%s-gcc", target);
    }
    if (!ccname && !exe_rel && !cflags && !ldflags && !linker) {
        printf("fennec: built %d source(s) -> %s\n", n, output);
        return 0;
    }

    if (!ccname) ccname = xstrdup(default_cc_name());
    char *cc = find_executable(ccname);
    if (!cc) {
        fprintf(stderr, "fennec: C compiler '%s' not found\n", ccname);
        return 1;
    }
    char *exe = exe_rel ? join_path(base, exe_rel) : with_ext(output,
#ifdef _WIN32
        ".exe"
#else
        ".out"
#endif
    );
    char *link_script = linker ? join_path(base, linker) : NULL;

    char cmd[8192];
    int off = snprintf(cmd, sizeof(cmd),
                       "\"%s\" -std=c11 -O2%s %s \"%s\" -o \"%s\"",
                       cc, fs ? " -ffreestanding" : "",
                       cflags ? cflags : "", output, exe);
    if (link_script)
        off += snprintf(cmd + off, sizeof(cmd) - (size_t)off, " -T \"%s\"", link_script);
    if (ldflags)
        off += snprintf(cmd + off, sizeof(cmd) - (size_t)off, " %s", ldflags);
    if (!fs)
        off += snprintf(cmd + off, sizeof(cmd) - (size_t)off, " -lm");

    char *od = dir_of(output);
    if (run_cmd_tmp(od[0] ? od : ".", cmd) != 0) {
        fprintf(stderr, "fennec: C compilation failed\n");
        return 1;
    }
    printf("fennec: built %d source(s) -> %s -> %s\n", n, output, exe);
    return 0;
}

static int cmd_lib(int argc, char **argv) {
    char **inputs = (char **)xmalloc(sizeof(char *) * (size_t)argc);
    int ninput = 0;
    const char *output = NULL;
    const char *ccname = NULL;
    const char *arname = NULL;
    const char *targetname = NULL;
    int freestanding = 0;
    int kernel = 0;

    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--freestanding")) {
            freestanding = 1;
        } else if (!strcmp(argv[i], "--kernel")) {
            kernel = 1;
            freestanding = 1;
        } else if (!strcmp(argv[i], "-o")) {
            if (i + 1 >= argc) {
                fprintf(stderr, "fennec: -o needs a file name\n");
                return 2;
            }
            output = argv[++i];
        } else if (!strcmp(argv[i], "--cc")) {
            if (i + 1 >= argc) {
                fprintf(stderr, "fennec: --cc needs a compiler name\n");
                return 2;
            }
            ccname = argv[++i];
        } else if (!strcmp(argv[i], "--ar")) {
            if (i + 1 >= argc) {
                fprintf(stderr, "fennec: --ar needs an archiver name\n");
                return 2;
            }
            arname = argv[++i];
        } else if (!strcmp(argv[i], "--target")) {
            if (i + 1 >= argc) {
                fprintf(stderr, "fennec: --target needs a target name\n");
                return 2;
            }
            targetname = argv[++i];
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "fennec: unknown option '%s'\n", argv[i]);
            return 2;
        } else {
            inputs[ninput++] = argv[i];
        }
    }
    if (ninput == 0) { usage(argv[0]); return 2; }

    char *lib;
    if (output) {
        if (ends_with(output, ".a")) {
            lib = xstrdup(output);
        } else {
            size_t l = strlen(output);
            lib = (char *)xmalloc(l + 3);
            memcpy(lib, output, l);
            memcpy(lib + l, ".a", 3);
        }
    } else {
        lib = with_ext(inputs[0], ".a");
    }
    char *cpath = with_ext(lib, ".c");
    char *hpath = with_ext(lib, ".h");
    char *opath = with_ext(lib, ".o");

    if (targetname && !select_asm_target(targetname)) return 2;

    Program *prog = compile_inputs(inputs, ninput);
    for (int i = 0; i < prog->nfuncs; i++) {
        if (prog->funcs[i]->is_main) {
            fprintf(stderr, "fennec: a library must not define main (%s)\n",
                    prog->funcs[i]->filename ? prog->funcs[i]->filename : inputs[0]);
            return 1;
        }
    }
    if (kernel)
        fennec_semantic_kernel_lib(prog, inputs[0]);
    else
        fennec_semantic_lib(prog, inputs[0]);

    GenOptions gopts;
    memset(&gopts, 0, sizeof(gopts));
    gopts.freestanding = freestanding;
    gopts.library = 1;
    gopts.kernel = kernel;
    fennec_generate_opts(prog, cpath, inputs[0], gopts);
    fennec_generate_header_opts(prog, hpath, inputs[0], gopts);

    const char *ccn = ccname ? ccname : default_cc_name();
    char *cc = find_executable(ccn);
    if (!cc) {
        fprintf(stderr, "fennec: C compiler '%s' not found\n", ccn);
        return 1;
    }
    char *ar = find_executable(arname ? arname : "ar");
    if (!ar) {
        fprintf(stderr, "fennec: archiver '%s' not found\n", arname ? arname : "ar");
        return 1;
    }

    char *od = dir_of(lib);
    const char *tmpdir = od[0] ? od : ".";
    char cmd[8192];
    snprintf(cmd, sizeof(cmd), "\"%s\" -std=c11 -O2%s -c \"%s\" -o \"%s\"",
             cc, freestanding ? " -ffreestanding" : "", cpath, opath);
    if (run_cmd_tmp(tmpdir, cmd) != 0) {
        fprintf(stderr, "fennec: C compilation failed\n");
        return 1;
    }
    snprintf(cmd, sizeof(cmd), "\"%s\" rcs \"%s\" \"%s\"", ar, lib, opath);
    if (run_cmd_tmp(tmpdir, cmd) != 0) {
        fprintf(stderr, "fennec: archiving failed\n");
        return 1;
    }
    remove(opath);
    printf("fennec: built %s (%s)\n", lib, hpath);
    return 0;
}

static int cmd_cross(int argc, char **argv) {
    char **inputs = (char **)xmalloc(sizeof(char *) * (size_t)argc);
    int ninput = 0;
    const char *targetname = NULL;
    const char *ccname = NULL;
    const char *output = NULL;

    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--target")) {
            if (i + 1 >= argc) {
                fprintf(stderr, "fennec: --target needs a target name\n");
                return 2;
            }
            targetname = argv[++i];
        } else if (!strcmp(argv[i], "--cc")) {
            if (i + 1 >= argc) {
                fprintf(stderr, "fennec: --cc needs a compiler name\n");
                return 2;
            }
            ccname = argv[++i];
        } else if (!strcmp(argv[i], "-o")) {
            if (i + 1 >= argc) {
                fprintf(stderr, "fennec: -o needs a file name\n");
                return 2;
            }
            output = argv[++i];
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "fennec: unknown option '%s'\n", argv[i]);
            return 2;
        } else {
            inputs[ninput++] = argv[i];
        }
    }
    if (ninput == 0) {
        usage(argv[0]);
        return 2;
    }
    if (!targetname) {
        fprintf(stderr, "fennec: cross needs --target <cortex-m3|riscv32>\n");
        return 2;
    }
    const CrossTarget *t = NULL;
    for (int i = 0; cross_targets[i].name; i++)
        if (!strcmp(cross_targets[i].name, targetname)) t = &cross_targets[i];
    if (!t) {
        fprintf(stderr, "fennec: unknown target '%s' (available: cortex-m3, riscv32)\n",
                targetname);
        return 2;
    }

    char tdir[1024];
    int found = 0;
    char *exed = dir_of(argv[0]);
    if (exed[0]) {
        snprintf(tdir, sizeof(tdir), "%.900stargets/%s", exed, targetname);
        char probe[2048];
        snprintf(probe, sizeof(probe), "%s/link.ld", tdir);
        if (file_exists(probe)) found = 1;
    }
    if (!found) {
        snprintf(tdir, sizeof(tdir), "targets/%s", targetname);
        char probe[2048];
        snprintf(probe, sizeof(probe), "%s/link.ld", tdir);
        if (file_exists(probe)) found = 1;
    }
    if (!found) {
        fprintf(stderr, "fennec: target support directory for '%s' not found (expected targets/%s/)\n",
                targetname, targetname);
        return 1;
    }

    char *elf = output ? xstrdup(output) : with_ext(inputs[0], ".elf");
    char *cpath = with_ext(elf, ".c");

    Program *prog = compile_inputs(inputs, ninput);
    fennec_set_asm_target(targetname);
    fennec_semantic(prog, inputs[0]);
    GenOptions gopts;
    memset(&gopts, 0, sizeof(gopts));
    gopts.freestanding = 1;
    gopts.library = 0;
    fennec_generate_opts(prog, cpath, inputs[0], gopts);

    char *cc = find_executable(ccname ? ccname : t->cc);
    if (!cc) {
        fprintf(stderr, "fennec: C compiler '%s' not found\n", ccname ? ccname : t->cc);
        return 1;
    }

    char cmd[8192];
    snprintf(cmd, sizeof(cmd),
             "\"%s\" -std=c11 -O2 -ffreestanding -nostdlib -ffunction-sections -fdata-sections %s "
             "-Wl,--gc-sections -Wl,--no-warn-rwx-segments -Wl,-T,\"%s/link.ld\" -o \"%s\" \"%s\" \"%s/startup.S\" \"%s/support.c\" -lgcc",
             cc, t->archflags, tdir, elf, cpath, tdir, tdir);
    char *od = dir_of(elf);
    if (run_cmd_tmp(od[0] ? od : ".", cmd) != 0) {
        fprintf(stderr, "fennec: cross compilation failed\n");
        return 1;
    }
    printf("fennec: built %s (target %s)\n", elf, targetname);
    return 0;
}

enum {
    FFI_VARIADIC = 1u << 0,
    FFI_STRING = 1u << 1,
    FFI_SLICE = 1u << 2,
    FFI_PTR = 1u << 3,
    FFI_STRUCT = 1u << 4,
    FFI_FNPTR = 1u << 5,
    FFI_RESULT = 1u << 6,
    FFI_ARRAY = 1u << 7,
    FFI_REF = 1u << 8
};

static unsigned ffi_type_flags(Type *t) {
    if (!t) return 0;
    switch (t->kind) {
    case TY_STRING: return FFI_STRING;
    case TY_SLICE: return FFI_SLICE | ffi_type_flags(t->elem);
    case TY_PTR: return (t->ref_kind ? FFI_REF : FFI_PTR) | ffi_type_flags(t->elem);
    case TY_STRUCT: return FFI_STRUCT;
    case TY_RESULT: return FFI_RESULT | ffi_type_flags(t->elem) | ffi_type_flags(t->err);
    case TY_ARRAY: return FFI_ARRAY | ffi_type_flags(t->elem);
    case TY_FN: {
        unsigned fl = FFI_FNPTR;
        for (int i = 0; i < t->nparams; i++) fl |= ffi_type_flags(t->params[i]);
        return fl | ffi_type_flags(t->ret);
    }
    default: return 0;
    }
}

static void ffi_risk_text(unsigned flags, char *out, size_t cap) {
    static const struct { unsigned bit; const char *name; } names[] = {
        { FFI_VARIADIC, "variadic" }, { FFI_STRING, "string" },
        { FFI_SLICE, "slice" }, { FFI_PTR, "ptr" }, { FFI_STRUCT, "struct" },
        { FFI_FNPTR, "fnptr" }, { FFI_RESULT, "result" },
        { FFI_ARRAY, "array" }, { FFI_REF, "ref" }
    };
    if (!flags) { snprintf(out, cap, "-"); return; }
    size_t off = 0;
    out[0] = '\0';
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (!(flags & names[i].bit)) continue;
        int n = snprintf(out + off, cap - off, "%s%s", off ? "," : "", names[i].name);
        if (n > 0 && (size_t)n < cap - off) off += (size_t)n;
        else break;
    }
}

static void ffi_signature(Function *f, char *out, size_t cap) {
    const char *rn = type_display(f->ret ? f->ret : type_void());
    char *retname = xstrdup(rn);
    int off = snprintf(out, cap, "%s %s(", retname, f->name);
    free(retname);
    for (int i = 0; i < f->nparams; i++) {
        const char *tn = type_display(f->params[i].type);
        char *tname = xstrdup(tn);
        int n = snprintf(out + off, cap - (size_t)off, "%s%s %s",
                         i ? ", " : "", tname, f->params[i].name ? f->params[i].name : "_");
        free(tname);
        if (n < 0 || (size_t)n >= cap - (size_t)off) return;
        off += n;
    }
    if (f->is_variadic) {
        int n = snprintf(out + off, cap - (size_t)off, "%s...", f->nparams ? ", " : "");
        if (n < 0 || (size_t)n >= cap - (size_t)off) return;
        off += n;
    }
    snprintf(out + off, cap - (size_t)off, ")");
}

static int cmd_ffi(int argc, char **argv) {
    char **inputs = (char **)xmalloc(sizeof(char *) * (size_t)argc);
    int ninput = 0, strict = 0;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--strict")) {
            strict = 1;
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "fennec: unknown option '%s'\n", argv[i]);
            return 2;
        } else {
            inputs[ninput++] = argv[i];
        }
    }
    if (ninput == 0) { usage(argv[0]); return 2; }

    Program *prog = compile_inputs(inputs, ninput);
    int has_main = 0;
    for (int i = 0; i < prog->nfuncs; i++)
        if (prog->funcs[i]->is_main) has_main = 1;
    if (has_main) fennec_semantic(prog, inputs[0]);
    else fennec_semantic_lib(prog, inputs[0]);

    int nextern = 0, nexport = 0, nstructs = 0, nrisky = 0;
    for (int i = 0; i < prog->nfuncs; i++) {
        Function *f = prog->funcs[i];
        if (f->is_main) continue;
        char sig[4096];
        ffi_signature(f, sig, sizeof(sig));
        unsigned flags = 0;
        for (int j = 0; j < f->nparams; j++) flags |= ffi_type_flags(f->params[j].type);
        flags |= ffi_type_flags(f->ret);
        if (f->is_variadic) flags |= FFI_VARIADIC;
        if (flags) nrisky++;
        if (f->is_extern) nextern++; else nexport++;
        char risk[128];
        ffi_risk_text(flags, risk, sizeof(risk));
        const char *mod = f->filename ? f->filename : inputs[0];
        if (f->is_extern)
            printf("ffi func kind=extern name=%s module=%s line=%d signature=%s risk=%s\n",
                   f->name, mod, f->line, sig, risk);
        else
            printf("ffi func kind=export name=%s module=%s line=%d signature=%s risk=%s\n",
                   f->name, mod, f->line, sig, risk);
    }
    for (int i = 0; i < prog->nstructs; i++) {
        StructDef *sd = prog->structs[i];
        unsigned flags = 0;
        char fields[4096];
        size_t off = 0;
        fields[0] = '\0';
        for (int j = 0; j < sd->nfields; j++) {
            unsigned fl = ffi_type_flags(sd->fields[j].type);
            flags |= fl;
            const char *tn = type_display(sd->fields[j].type);
            char *tname = xstrdup(tn);
            int n = snprintf(fields + off, sizeof(fields) - off, "%s%s:%s",
                             j ? "," : "", sd->fields[j].name, tname);
            free(tname);
            if (n < 0 || (size_t)n >= sizeof(fields) - off) break;
            off += (size_t)n;
        }
        if (flags) nrisky++;
        nstructs++;
        char risk[128];
        ffi_risk_text(flags, risk, sizeof(risk));
        const char *mod = inputs[0];
        printf("ffi struct name=%s module=%s line=%d packed=%d fields=%s risk=%s\n",
               sd->name, mod, sd->line, sd->is_packed ? 1 : 0, fields, risk);
    }
    printf("ffi summary extern=%d export=%d structs=%d risky=%d\n",
           nextern, nexport, nstructs, nrisky);
    if (strict && nrisky) {
        fprintf(stderr, "fennec: ffi --strict rejected %d risky C ABI item(s)\n", nrisky);
        return 1;
    }
    return 0;
}

static int cmd_check(int argc, char **argv) {
    char **inputs = (char **)xmalloc(sizeof(char *) * (size_t)argc);
    int ninput = 0;
    const char *targetname = NULL;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--target")) {
            if (i + 1 >= argc) {
                fprintf(stderr, "fennec: --target needs a target name\n");
                return 2;
            }
            targetname = argv[++i];
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "fennec: unknown option '%s'\n", argv[i]);
            return 2;
        } else {
            inputs[ninput++] = argv[i];
        }
    }
    if (ninput == 0) { usage(argv[0]); return 2; }
    if (targetname) {
        const CrossTarget *t = NULL;
        for (int i = 0; cross_targets[i].name; i++)
            if (!strcmp(cross_targets[i].name, targetname)) t = &cross_targets[i];
        if (!t) {
            fprintf(stderr, "fennec: unknown target '%s' (available: cortex-m3, riscv32)\n",
                    targetname);
            return 2;
        }
        fennec_set_asm_target(targetname);
    }
    for (int i = 0; i < ninput; i++) {
        char *one[1];
        one[0] = inputs[i];
        Program *prog = compile_inputs(one, 1);
        fennec_semantic(prog, inputs[i]);
    }
    printf("fennec: check ok (%d file%s)\n", ninput, ninput == 1 ? "" : "s");
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        usage(argv[0]);
        return 2;
    }
    if (!strcmp(argv[1], "check"))
        return cmd_check(argc, argv);
    if (!strcmp(argv[1], "ffi"))
        return cmd_ffi(argc, argv);
    if (!strcmp(argv[1], "lib"))
        return cmd_lib(argc, argv);
    if (!strcmp(argv[1], "cross"))
        return cmd_cross(argc, argv);
    if (!strcmp(argv[1], "build"))
        return cmd_build(argc, argv);
    if (!strcmp(argv[1], "run"))
        return cmd_run(argc, argv);
    if (!strcmp(argv[1], "test"))
        return cmd_test(argc, argv);
    if (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help")) {
        usage(argv[0]);
        return 0;
    }

    char **inputs = (char **)xmalloc(sizeof(char *) * (size_t)argc);
    int ninput = 0;
    const char *output = NULL;
    int freestanding = 0;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--freestanding")) {
            freestanding = 1;
        } else if (!strcmp(argv[i], "-o")) {
            if (i + 1 >= argc) {
                fprintf(stderr, "fennec: -o needs a file name\n");
                return 2;
            }
            output = argv[++i];
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "fennec: unknown option '%s'\n", argv[i]);
            return 2;
        } else {
            inputs[ninput++] = argv[i];
        }
    }

    if (ninput == 0) {
        usage(argv[0]);
        return 2;
    }

    /* Legacy form: `fennec in.fnc out.c` (second positional is the output). */
    if (ninput == 2 && !output) {
        size_t l = strlen(inputs[1]);
        if (l < 4 || strcmp(inputs[1] + l - 4, ".fnc") != 0) {
            output = inputs[1];
            ninput = 1;
        }
    }

    char *out = output ? xstrdup(output) : default_output(inputs[0]);
    Program *prog = compile_inputs(inputs, ninput);
    fennec_semantic(prog, inputs[0]);
    GenOptions gopts;
    memset(&gopts, 0, sizeof(gopts));
    gopts.freestanding = freestanding;
    gopts.library = 0;
    fennec_generate_opts(prog, out, inputs[0], gopts);

    printf("fennec: %s -> %s%s\n", inputs[0], out,
           freestanding ? " (freestanding)" : "");
    return 0;
}
