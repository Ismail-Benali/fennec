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

void fennec_error(int line, int col, const char *filename, const char *fmt, ...) {
    fflush(stdout);
    fprintf(stderr, "%s:%d:%d: error: ", filename, line, col);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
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

static char *module_path(const char *im) {
    size_t l = strlen(im);
    char *p;
    if (ends_with(im, ".fnc")) return xstrdup(im);
    if (strchr(im, '/') || strchr(im, '\\')) {
        p = (char *)xmalloc(l + 5);
        memcpy(p, im, l);
        memcpy(p + l, ".fnc", 5);
        return p;
    }
    p = (char *)xmalloc(l + 5);
    for (size_t i = 0; i < l; i++) p[i] = (im[i] == '.') ? '/' : im[i];
    memcpy(p + l, ".fnc", 5);
    return p;
}

static char *resolve_module(const char *im, const char *cur_file) {
    char *rel = module_path(im);
    char *base = dir_of(cur_file);
    char *p = join_path(base, rel);
    if (file_exists(p)) return p;
    if (file_exists(rel)) return rel;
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
            "       %s build [fennec.toml]\n"
            "       %s run <input.fnc> [args...]\n"
            "       %s test [tests-dir]\n", argv0, argv0, argv0, argv0);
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
    const char *input = argv[2];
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

    char *gcc = find_executable("gcc");
    if (!gcc) {
        fprintf(stderr, "fennec: gcc not found in PATH\n");
        return 1;
    }
    char cmd[4096];
    snprintf(cmd, sizeof(cmd), "\"%s\" -std=c11 -O2 \"%s\" -o \"%s\" -lm", gcc, c, exe);
    char *od = dir_of(c);
    if (run_cmd_tmp(od[0] ? od : ".", cmd) != 0) {
        fprintf(stderr, "fennec: C compilation failed\n");
        return 1;
    }
    return run_program(exe, argc, argv, 3);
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

static int cmd_build(int argc, char **argv) {
    const char *toml = (argc >= 3) ? argv[2] : "fennec.toml";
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

    Program *prog = compile_inputs(inputs, n);
    fennec_semantic(prog, inputs[0]);
    int fs = toml_bool_key(text, "freestanding");
    GenOptions gopts;
    gopts.freestanding = fs;
    fennec_generate_opts(prog, output, inputs[0], gopts);

    char *ccname = toml_string_key(text, "cc");
    char *target = toml_string_key(text, "target");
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

    if (!ccname) ccname = xstrdup("gcc");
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

int main(int argc, char **argv) {
    if (argc < 2) {
        usage(argv[0]);
        return 2;
    }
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
    gopts.freestanding = freestanding;
    fennec_generate_opts(prog, out, inputs[0], gopts);

    printf("fennec: %s -> %s%s\n", inputs[0], out,
           freestanding ? " (freestanding)" : "");
    return 0;
}
