/* ------------------------------------------------------------------ */
/* Runtime                                                             */
/* ------------------------------------------------------------------ */

typedef struct {
    int strlen, strcmp, memcpy, memset;
    int error, alloc, arena;
    int printf, output, set_output, args;
    int math, rand;
    int file, file_hosted, alloc_hosted;
    int stdarg, stdio, stdlib, math_include;
} RtNeeds;

static void rt_needs_compute(CG *g, int freestanding, RtNeeds *n) {
    memset(n, 0, sizeof(*n));
    n->strlen = g->rt_strlen || g->rt_str_at || g->rt_str_concat ||
                g->rt_hex || g->rt_unhex || g->rt_b64 || g->rt_unb64;
    n->strcmp = g->rt_strcmp;
    n->memcpy = g->rt_memcpy || g->rt_str_concat;
    n->memset = g->rt_memset;
    n->alloc = g->rt_alloc || g->rt_arena || g->rt_str_concat || g->rt_chr ||
               g->rt_hex || g->rt_unhex || g->rt_b64 || g->rt_unb64 ||
               (!freestanding && g->rt_file_read);
    n->arena = g->rt_arena;
    if (!freestanding) {
        if (g->rt_file_read) n->memcpy = 1;
        if (g->rt_file_write || g->rt_file_append) n->strlen = 1;
    }
    n->error = g->rt_error || g->rt_index || g->rt_slice_index || g->rt_slice_view ||
               g->rt_str_at || g->rt_deref || n->alloc;
    n->printf = g->rt_printf;
    n->output = g->rt_printf || g->rt_output;
    n->set_output = g->rt_output;
    n->args = g->rt_args;
    n->math = g->rt_math;
    n->rand = g->rt_rand;
    n->file = g->rt_file_read || g->rt_file_write || g->rt_file_exists ||
              g->rt_file_append || g->rt_file_read_bytes || g->rt_file_write_bytes;
    n->file_hosted = !freestanding && n->file;
    n->alloc_hosted = !freestanding && n->alloc;
    n->stdarg = n->printf;
    n->stdio = n->file_hosted;
    n->stdlib = n->alloc_hosted || (!freestanding && n->rand);
    n->math_include = n->math;
}

/* Emit only the runtime pieces the generated program actually references.
   Selected for freestanding builds and for static libraries (--freestanding
   or not): no libc, no allocation and no stdio unless the program asks. */
static void gen_runtime_minimal(FILE *out, CG *g, RtNeeds *n, int freestanding,
                                int kernel) {
    fputs("/* --- Fennec minimal runtime (no unused helpers) --- */\n", out);
    if (n->strlen) fputs("#define strlen __fennec_strlen\n", out);
    if (n->strcmp) fputs("#define strcmp __fennec_strcmp\n", out);
    if (n->memcpy) fputs("#define memcpy __fennec_memcpy\n", out);
    if (n->memset) fputs("#define memset __fennec_memset\n", out);
    if (n->printf) fputs("#define printf __fennec_printf\n", out);
    if (freestanding && n->rand) fputs("#define rand __fennec_rand\n", out);

    if (n->strlen)
        fputs("static size_t __fennec_strlen(const char *s) { size_t n = 0; if (!s) return 0; while (s[n]) n++; return n; }\n", out);
    if (n->strcmp)
        fputs("static int __fennec_strcmp(const char *a, const char *b) {\n"
              "    while (*a && *a == *b) { a++; b++; }\n"
              "    return (int)(unsigned char)*a - (int)(unsigned char)*b;\n"
              "}\n", out);
    if (n->memcpy)
        fputs("static void *__fennec_memcpy(void *d, const void *s, size_t n) {\n"
              "    unsigned char *dd = (unsigned char *)d; const unsigned char *ss = (const unsigned char *)s;\n"
              "    for (size_t i = 0; i < n; i++) dd[i] = ss[i];\n"
              "    return d;\n"
              "}\n", out);
    if (n->memset)
        fputs("static void *__fennec_memset(void *d, int c, size_t n) {\n"
              "    unsigned char *dd = (unsigned char *)d;\n"
              "    for (size_t i = 0; i < n; i++) dd[i] = (unsigned char)c;\n"
              "    return d;\n"
              "}\n", out);

    if (kernel) {
        fputs("void fennec_kernel_panic(const char *msg, int32_t line);\n"
              "__attribute__((weak)) void fennec_kernel_panic(const char *msg, int32_t line) {\n"
              "    (void)msg; (void)line;\n"
              "    for (;;) { }\n"
              "}\n"
              "__attribute__((unused)) __attribute__((noreturn)) static void __fennec_panic(const char *msg, int line) {\n"
              "    fennec_kernel_panic(msg, (int32_t)line);\n"
              "    for (;;) { }\n"
              "    __builtin_unreachable();\n"
              "}\n", out);
    } else {
        fputs("static void (*__fennec_panic_fn)(const char *, int32_t) = 0;\n"
              "__attribute__((unused)) static void __fennec_set_panic(void (*h)(const char *, int32_t)) {\n"
              "    __fennec_panic_fn = h;\n"
              "}\n"
              "__attribute__((unused)) __attribute__((noreturn)) static void __fennec_panic(const char *msg, int line) {\n"
              "    if (__fennec_panic_fn) __fennec_panic_fn(msg, (int32_t)line);\n"
              "    for (;;) { }\n"
              "    __builtin_unreachable();\n"
              "}\n", out);
    }
    if (n->error)
        fputs("__attribute__((unused)) static void __fennec_runtime_error(const char *msg, int line) {\n"
              "    __fennec_panic(msg, line);\n"
              "}\n", out);

    if (n->output) {
        fputs("static void (*__fennec_out_fn)(const char *) = 0;\n", out);
        if (n->set_output)
            fputs("static void __fennec_set_output(void (*h)(const char *)) { __fennec_out_fn = h; }\n", out);
        if (n->printf)
            fputs("static char __fennec_outbuf[256];\n"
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
                  "}\n", out);
    }

    if (n->alloc) {
        fputs("static void *(*__fennec_alloc_raw)(uint64_t) = 0;\n"
              "static void (*__fennec_free_raw)(void *) = 0;\n"
              "__attribute__((unused)) static void __fennec_set_alloc(void *(*a)(uint64_t), void (*d)(void *)) {\n"
              "    __fennec_alloc_raw = a; __fennec_free_raw = d;\n"
              "}\n", out);
        if (n->alloc_hosted)
            fputs("static void *__fennec_raw_alloc(size_t n) {\n"
                  "    return __fennec_alloc_raw ? __fennec_alloc_raw((uint64_t)n) : malloc(n);\n"
                  "}\n"
                  "static void __fennec_raw_free(void *p) {\n"
                  "    if (!p) return;\n"
                  "    if (__fennec_free_raw) __fennec_free_raw(p); else free(p);\n"
                  "}\n", out);
        else
            fputs("static void *__fennec_raw_alloc(size_t n) {\n"
                  "    if (!__fennec_alloc_raw) __fennec_runtime_error(\"no allocator\", 0);\n"
                  "    return __fennec_alloc_raw((uint64_t)n);\n"
                  "}\n"
                  "static void __fennec_raw_free(void *p) {\n"
                  "    if (p && __fennec_free_raw) __fennec_free_raw(p);\n"
                  "}\n", out);
        fputs("typedef struct __fennec_mem_node { void *ptr; struct __fennec_mem_node *next; } __fennec_mem_node;\n"
              "static __fennec_mem_node *__fennec_mem_head = 0;\n"
              "__attribute__((unused)) static void __fennec_mem_release(void) {\n"
              "    __fennec_mem_node *n = __fennec_mem_head;\n"
              "    while (n) { __fennec_mem_node *next = n->next; __fennec_raw_free(n->ptr); __fennec_raw_free(n); n = next; }\n"
              "    __fennec_mem_head = 0;\n"
              "}\n", out);
        if (n->arena)
            fputs("__attribute__((unused)) static void __fennec_mem_release_to(__fennec_mem_node *mark) {\n"
                  "    while (__fennec_mem_head != mark && __fennec_mem_head != 0) {\n"
                  "        __fennec_mem_node *n = __fennec_mem_head;\n"
                  "        __fennec_mem_head = n->next;\n"
                  "        __fennec_raw_free(n->ptr); __fennec_raw_free(n);\n"
                  "    }\n"
                  "}\n"
                  "__attribute__((unused)) static void __fennec_arena_cleanup(__fennec_mem_node **mark) {\n"
                  "    __fennec_mem_release_to(*mark);\n"
                  "}\n", out);
        fputs("__attribute__((unused)) static void *__fennec_alloc(size_t n) {\n"
              "    if (n == 0) n = 1;\n"
              "    void *p = __fennec_raw_alloc(n);\n"
              "    if (!p) __fennec_panic(\"out of memory\", 0);\n"
              "    __fennec_mem_node *node = (__fennec_mem_node *)__fennec_raw_alloc(sizeof(__fennec_mem_node));\n"
              "    if (!node) __fennec_panic(\"out of memory\", 0);\n"
              "    node->ptr = p; node->next = __fennec_mem_head; __fennec_mem_head = node;\n"
              "    return p;\n"
              "}\n", out);
    }

    if (g->rt_str_concat)
        fputs("static char *__fennec_str_concat(const char *a, const char *b) {\n"
              "    size_t la = __fennec_strlen(a), lb = __fennec_strlen(b);\n"
              "    char *r = (char *)__fennec_alloc(la + lb + 1);\n"
              "    __fennec_memcpy(r, a, la); __fennec_memcpy(r + la, b, lb + 1);\n"
              "    return r;\n"
              "}\n", out);
    if (g->rt_ord)
        fputs("static int32_t __fennec_ord(const char *s) { if (!s) __fennec_runtime_error(\"null string\", 0); return (int32_t)(unsigned char)s[0]; }\n", out);
    if (g->rt_chr)
        fputs("static char *__fennec_chr(int32_t c) {\n"
              "    char *r = (char *)__fennec_alloc(2); r[0] = (char)c; r[1] = 0; return r;\n"
              "}\n", out);
    if (g->rt_hex)
        fputs("static char *__fennec_hex(const char *s) {\n"
              "    static const char d[] = \"0123456789abcdef\";\n"
              "    size_t n = __fennec_strlen(s), i; char *r = (char *)__fennec_alloc(n * 2 + 1);\n"
              "    for (i = 0; i < n; i++) { unsigned char c = (unsigned char)s[i]; r[i*2] = d[c >> 4]; r[i*2+1] = d[c & 15]; }\n"
              "    r[n*2] = 0; return r;\n"
              "}\n", out);
    if (g->rt_unhex)
        fputs("static int __fennec_hexval(char c) {\n"
              "    if (c >= '0' && c <= '9') return c - '0';\n"
              "    if (c >= 'a' && c <= 'f') return c - 'a' + 10;\n"
              "    if (c >= 'A' && c <= 'F') return c - 'A' + 10;\n"
              "    return 0;\n"
              "}\n"
              "static char *__fennec_unhex(const char *s) {\n"
              "    size_t n = __fennec_strlen(s), i, j = 0; char *r = (char *)__fennec_alloc(n / 2 + 1);\n"
              "    for (i = 0; i + 1 < n; i += 2) r[j++] = (char)((__fennec_hexval(s[i]) << 4) | __fennec_hexval(s[i+1]));\n"
              "    r[j] = 0; return r;\n"
              "}\n", out);
    if (g->rt_b64)
        fputs("static const char __fennec_b64tab[] = \"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/\";\n"
              "static char *__fennec_b64(const char *s) {\n"
              "    size_t n = __fennec_strlen(s), i = 0, j = 0; char *r = (char *)__fennec_alloc(4 * ((n + 2) / 3) + 1);\n"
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
              "}\n", out);
    if (g->rt_unb64)
        fputs("static int __fennec_b64val(char c) {\n"
              "    if (c >= 'A' && c <= 'Z') return c - 'A';\n"
              "    if (c >= 'a' && c <= 'z') return c - 'a' + 26;\n"
              "    if (c >= '0' && c <= '9') return c - '0' + 52;\n"
              "    if (c == '+') return 62;\n"
              "    if (c == '/') return 63;\n"
              "    return -1;\n"
              "}\n"
              "static char *__fennec_unb64(const char *s) {\n"
              "    size_t n = __fennec_strlen(s), i, j = 0; char *r = (char *)__fennec_alloc(n / 4 * 3 + 3);\n"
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
              "}\n", out);

    if (n->args)
        fputs("static int __fennec_argc = 0;\n"
              "static char **__fennec_argv = 0;\n"
              "__attribute__((unused)) static void __fennec_set_args(int c, char **v) {\n"
              "    __fennec_argc = c; __fennec_argv = v;\n"
              "}\n"
              "__attribute__((unused)) static int __fennec_arg_count(void) { return __fennec_argc; }\n"
              "__attribute__((unused)) static const char *__fennec_arg(int i) {\n"
              "    if (i < 0 || i >= __fennec_argc) return \"\";\n"
              "    return __fennec_argv[i];\n"
              "}\n", out);

    if (g->rt_file_read) {
        if (freestanding)
            fputs("__attribute__((unused)) static char *__fennec_read_file(const char *path) { (void)path; return (char *)\"\"; }\n", out);
        else
            fputs("__attribute__((unused)) static char *__fennec_read_file(const char *path) {\n"
                  "    FILE *f = fopen(path, \"rb\");\n"
                  "    if (!f) { char *e = (char *)__fennec_alloc(1); e[0] = 0; return e; }\n"
                  "    size_t cap = 4096, len = 0;\n"
                  "    char *buf = (char *)malloc(cap);\n"
                  "    if (!buf) { fclose(f); __fennec_panic(\"out of memory\", 0); }\n"
                  "    for (;;) {\n"
                  "        if (len + 2048 >= cap) { cap *= 2; char *nb = (char *)realloc(buf, cap); if (!nb) { free(buf); fclose(f); __fennec_panic(\"out of memory\", 0); } buf = nb; }\n"
                  "        size_t got = fread(buf + len, 1, 2048, f);\n"
                  "        len += got;\n"
                  "        if (got < 2048) break;\n"
                  "    }\n"
                  "    fclose(f);\n"
                  "    char *res = (char *)__fennec_alloc(len + 1);\n"
                  "    __fennec_memcpy(res, buf, len); res[len] = 0;\n"
                  "    free(buf);\n"
                  "    return res;\n"
                  "}\n", out);
    }
    if (g->rt_file_write) {
        if (freestanding)
            fputs("__attribute__((unused)) static bool __fennec_write_file(const char *path, const char *data) { (void)path; (void)data; return false; }\n", out);
        else
            fputs("__attribute__((unused)) static bool __fennec_write_file(const char *path, const char *data) {\n"
                  "    FILE *f = fopen(path, \"wb\");\n"
                  "    if (!f) return false;\n"
                  "    size_t n = __fennec_strlen(data);\n"
                  "    bool ok = fwrite(data, 1, n, f) == n;\n"
                  "    fclose(f);\n"
                  "    return ok;\n"
                  "}\n", out);
    }
    if (g->rt_file_exists) {
        if (freestanding)
            fputs("__attribute__((unused)) static bool __fennec_file_exists(const char *path) { (void)path; return false; }\n", out);
        else
            fputs("__attribute__((unused)) static bool __fennec_file_exists(const char *path) {\n"
                  "    FILE *f = fopen(path, \"rb\");\n"
                  "    if (!f) return false;\n"
                  "    fclose(f);\n"
                  "    return true;\n"
                  "}\n", out);
    }
    if (g->rt_file_append) {
        if (freestanding)
            fputs("__attribute__((unused)) static bool __fennec_append_file(const char *path, const char *data) { (void)path; (void)data; return false; }\n", out);
        else
            fputs("__attribute__((unused)) static bool __fennec_append_file(const char *path, const char *data) {\n"
                  "    FILE *f = fopen(path, \"ab\");\n"
                  "    if (!f) return false;\n"
                  "    size_t n = __fennec_strlen(data);\n"
                  "    bool ok = fwrite(data, 1, n, f) == n;\n"
                  "    fclose(f);\n"
                  "    return ok;\n"
                  "}\n", out);
    }
    if (g->rt_file_read_bytes) {
        if (freestanding)
            fputs("__attribute__((unused)) static F_slice __fennec_read_bytes(const char *path) { (void)path; F_slice s; s.data = 0; s.len = 0; return s; }\n", out);
        else
            fputs("__attribute__((unused)) static F_slice __fennec_read_bytes(const char *path) {\n"
                  "    F_slice out; out.data = NULL; out.len = 0;\n"
                  "    FILE *f = fopen(path, \"rb\");\n"
                  "    if (!f) return out;\n"
                  "    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return out; }\n"
                  "    long sz = ftell(f);\n"
                  "    if (sz < 0 || (unsigned long)sz > 2147483647UL) { fclose(f); return out; }\n"
                  "    rewind(f);\n"
                  "    uint8_t *buf = (uint8_t *)malloc((size_t)sz + 1);\n"
                  "    if (!buf) { fclose(f); return out; }\n"
                  "    size_t got = fread(buf, 1, (size_t)sz, f);\n"
                  "    fclose(f);\n"
                  "    if (got > 2147483647UL) { free(buf); return out; }\n"
                  "    out.data = buf; out.len = (int32_t)got;\n"
                  "    return out;\n"
                  "}\n", out);
    }
    if (g->rt_file_write_bytes) {
        if (freestanding)
            fputs("__attribute__((unused)) static bool __fennec_write_bytes(const char *path, F_slice data) { (void)path; (void)data; return false; }\n", out);
        else
            fputs("__attribute__((unused)) static bool __fennec_write_bytes(const char *path, F_slice data) {\n"
                  "    if (data.len < 0 || (data.data == NULL && data.len > 0)) return false;\n"
                  "    FILE *f = fopen(path, \"wb\");\n"
                  "    if (!f) return false;\n"
                  "    size_t n = (size_t)data.len;\n"
                  "    bool ok = (n == 0) || fwrite(data.data, 1, n, f) == n;\n"
                  "    fclose(f);\n"
                  "    return ok;\n"
                  "}\n", out);
    }

    if (freestanding && n->rand)
        fputs("static unsigned int __fennec_rand_state = 1u;\n"
              "static int __fennec_rand(void) {\n"
              "    __fennec_rand_state = __fennec_rand_state * 1664525u + 1013904223u;\n"
              "    return (int)(__fennec_rand_state & 0x7fffffffu);\n"
              "}\n", out);

    /* Bounds/arithmetic macros are cheap preprocessor text; they only expand
       when the program uses them, and __fennec_runtime_error exists whenever
       any expansion can happen. */
    fputs("#define __FENNEC_CAT_(a, b) a##b\n"
          "#define __FENNEC_CAT(a, b) __FENNEC_CAT_(a, b)\n"
          "#define __FENNEC_TMP(p) __FENNEC_CAT(p, __COUNTER__)\n"
          "#define __FENNEC_DEREF(p, ln, r) __extension__ ({ __typeof__(p) r = (p); \\\n"
          "    if (!r) __fennec_runtime_error(\"null pointer dereference\", ln); r; })\n"
          "#define __fennec_deref(p, ln) __FENNEC_DEREF(p, ln, __FENNEC_TMP(__f))\n"
          "#define __FENNEC_STR_AT(s, i, ln, fs, fi) __extension__ ({ const char *fs = (s); \\\n"
          "    int32_t fi = (int32_t)(i); \\\n"
          "    if (!fs) __fennec_runtime_error(\"null string\", ln); \\\n"
          "    if (fi < 0 || (size_t)fi >= strlen(fs)) \\\n"
          "        __fennec_runtime_error(\"string index out of bounds\", ln); \\\n"
          "    (uint8_t)(unsigned char)fs[fi]; })\n"
          "#define __fennec_str_at(s, i, ln) __FENNEC_STR_AT(s, i, ln, __FENNEC_TMP(__f), __FENNEC_TMP(__f))\n"
          "#define __FENNEC_DIV(a, b, T, MINV, ln, fa, fb) __extension__ ({ T fa = (T)(a); T fb = (T)(b); \\\n"
          "    if (fb == 0) __fennec_runtime_error(\"division by zero\", ln); \\\n"
          "    if ((MINV) < 0 && fb == (T)-1 && fa == (T)(MINV)) \\\n"
          "        __fennec_runtime_error(\"integer overflow\", ln); \\\n"
          "    (T)(fa / fb); })\n"
          "#define __fennec_div(a, b, T, MINV, ln) __FENNEC_DIV(a, b, T, MINV, ln, __FENNEC_TMP(__f), __FENNEC_TMP(__f))\n"
          "#define __FENNEC_MOD(a, b, T, MINV, ln, fa, fb) __extension__ ({ T fa = (T)(a); T fb = (T)(b); \\\n"
          "    if (fb == 0) __fennec_runtime_error(\"division by zero\", ln); \\\n"
          "    if ((MINV) < 0 && fb == (T)-1 && fa == (T)(MINV)) \\\n"
          "        __fennec_runtime_error(\"integer overflow\", ln); \\\n"
          "    (T)(fa % fb); })\n"
          "#define __fennec_mod(a, b, T, MINV, ln) __FENNEC_MOD(a, b, T, MINV, ln, __FENNEC_TMP(__f), __FENNEC_TMP(__f))\n"
          "#define __FENNEC_ADD(a, b, T, ln, r) __extension__ ({ T r; \\\n"
          "    if (__builtin_add_overflow((a), (b), &r)) \\\n"
          "        __fennec_runtime_error(\"integer overflow\", ln); r; })\n"
          "#define __fennec_add(a, b, T, ln) __FENNEC_ADD(a, b, T, ln, __FENNEC_TMP(__f))\n"
          "#define __FENNEC_SUB(a, b, T, ln, r) __extension__ ({ T r; \\\n"
          "    if (__builtin_sub_overflow((a), (b), &r)) \\\n"
          "        __fennec_runtime_error(\"integer overflow\", ln); r; })\n"
          "#define __fennec_sub(a, b, T, ln) __FENNEC_SUB(a, b, T, ln, __FENNEC_TMP(__f))\n"
          "#define __FENNEC_MUL(a, b, T, ln, r) __extension__ ({ T r; \\\n"
          "    if (__builtin_mul_overflow((a), (b), &r)) \\\n"
          "        __fennec_runtime_error(\"integer overflow\", ln); r; })\n"
          "#define __fennec_mul(a, b, T, ln) __FENNEC_MUL(a, b, T, ln, __FENNEC_TMP(__f))\n"
          "#define __FENNEC_NEG(a, T, ln, r) __extension__ ({ T r; \\\n"
          "    if (__builtin_sub_overflow((T)0, (a), &r)) \\\n"
          "        __fennec_runtime_error(\"integer overflow\", ln); r; })\n"
          "#define __fennec_neg(a, T, ln) __FENNEC_NEG(a, T, ln, __FENNEC_TMP(__f))\n"
          "#define __FENNEC_SHL(a, b, ln, fa, fb) __extension__ ({ __typeof__(a) fa = (a); __typeof__(b) fb = (b); \\\n"
          "    if (fb < 0 || (unsigned long long)fb >= sizeof(fa) * 8ULL) \\\n"
          "        __fennec_runtime_error(\"shift out of range\", ln); \\\n"
          "    (__typeof__(a))((unsigned long long)fa << (unsigned)fb); })\n"
          "#define __fennec_shl(a, b, ln) __FENNEC_SHL(a, b, ln, __FENNEC_TMP(__f), __FENNEC_TMP(__f))\n"
          "#define __FENNEC_SHR(a, b, ln, fa, fb) __extension__ ({ __typeof__(a) fa = (a); __typeof__(b) fb = (b); \\\n"
          "    if (fb < 0 || (unsigned long long)fb >= sizeof(fa) * 8ULL) \\\n"
          "        __fennec_runtime_error(\"shift out of range\", ln); fa >> fb; })\n"
          "#define __fennec_shr(a, b, ln) __FENNEC_SHR(a, b, ln, __FENNEC_TMP(__f), __FENNEC_TMP(__f))\n"
          , out);

    if (g->rt_index)
        fputs("static int32_t __fennec_index(int32_t i, int32_t len, int line) {\n"
              "    if (i < 0 || i >= len) __fennec_runtime_error(\"index out of bounds\", line);\n"
              "    return i;\n"
              "}\n", out);
    if (g->rt_slice_index)
        fputs("static void *__fennec_slice_index(F_slice s, int32_t i, size_t esz, int line) {\n"
              "    if (s.len < 0 || (s.data == NULL && s.len > 0)) __fennec_runtime_error(\"invalid slice\", line);\n"
              "    if (i < 0 || i >= s.len) __fennec_runtime_error(\"index out of bounds\", line);\n"
              "    if (esz && (size_t)i > ((size_t)-1) / esz) __fennec_runtime_error(\"slice offset overflow\", line);\n"
              "    return (char *)s.data + (size_t)i * esz;\n"
              "}\n", out);
    if (g->rt_slice_view)
        fputs("static F_slice __fennec_slice_view(F_slice s, int32_t lo, int32_t hi, size_t esz, int line) {\n"
              "    if (s.len < 0 || (s.data == NULL && s.len > 0)) __fennec_runtime_error(\"invalid slice\", line);\n"
              "    if (lo < 0 || hi < lo || hi > s.len) __fennec_runtime_error(\"bad slice\", line);\n"
              "    if (esz && (size_t)lo > ((size_t)-1) / esz) __fennec_runtime_error(\"slice offset overflow\", line);\n"
              "    F_slice r; r.data = (s.data == NULL) ? NULL : (char *)s.data + (size_t)lo * esz; r.len = hi - lo;\n"
              "    return r;\n"
              "}\n", out);

    if (!kernel)
        fputs("__attribute__((unused)) static void __fennec_runtime_init(void) { }\n\n", out);
}

static void gen_runtime(FILE *out) {
    fputs(
"/* --- Fennec runtime --- */\n"
"static size_t __fennec_strlen(const char *s) { size_t n = 0; if (!s) return 0; while (s[n]) n++; return n; }\n"
"#define strlen __fennec_strlen\n"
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
"static void __fennec_mem_release_to(__fennec_mem_node *mark) {\n"
"    while (__fennec_mem_head != mark && __fennec_mem_head != 0) {\n"
"        __fennec_mem_node *n = __fennec_mem_head;\n"
"        __fennec_mem_head = n->next;\n"
"        __fennec_raw_free(n->ptr); __fennec_raw_free(n);\n"
"    }\n"
"}\n"
"static void __fennec_arena_cleanup(__fennec_mem_node **mark) {\n"
"    __fennec_mem_release_to(*mark);\n"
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
"static bool __fennec_file_exists(const char *path) {\n"
"    FILE *f = fopen(path, \"rb\");\n"
"    if (!f) return false;\n"
"    fclose(f);\n"
"    return true;\n"
"}\n"
"static bool __fennec_append_file(const char *path, const char *data) {\n"
"    FILE *f = fopen(path, \"ab\");\n"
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
"    if (sz < 0 || (unsigned long)sz > 2147483647UL) { fclose(f); return out; }\n"
"    rewind(f);\n"
"    uint8_t *buf = (uint8_t *)malloc((size_t)sz + 1);\n"
"    if (!buf) { fclose(f); return out; }\n"
"    size_t got = fread(buf, 1, (size_t)sz, f);\n"
"    fclose(f);\n"
"    if (got > 2147483647UL) { free(buf); return out; }\n"
"    out.data = buf; out.len = (int32_t)got;\n"
"    return out;\n"
"}\n"
"static bool __fennec_write_bytes(const char *path, F_slice data) {\n"
"    if (data.len < 0 || (data.data == NULL && data.len > 0)) return false;\n"
"    FILE *f = fopen(path, \"wb\");\n"
"    if (!f) return false;\n"
"    size_t n = (size_t)data.len;\n"
"    bool ok = (n == 0) || fwrite(data.data, 1, n, f) == n;\n"
"    fclose(f);\n"
"    return ok;\n"
"}\n"
"static void __fennec_runtime_error(const char *msg, int line) {\n"
"    if (__fennec_panic_fn) { __fennec_panic_fn(msg, (int32_t)line); exit(1); }\n"
"    fprintf(stderr, \"fennec: %s at line %d\\n\", msg, line);\n"
"    exit(1);\n"
"}\n"
"#define __FENNEC_CAT_(a, b) a##b\n"
"#define __FENNEC_CAT(a, b) __FENNEC_CAT_(a, b)\n"
"#define __FENNEC_TMP(p) __FENNEC_CAT(p, __COUNTER__)\n"
"#define __FENNEC_DEREF(p, ln, r) __extension__ ({ __typeof__(p) r = (p); \\\n"
"    if (!r) __fennec_runtime_error(\"null pointer dereference\", ln); r; })\n"
"#define __fennec_deref(p, ln) __FENNEC_DEREF(p, ln, __FENNEC_TMP(__f))\n"
"#define __FENNEC_STR_AT(s, i, ln, fs, fi) __extension__ ({ const char *fs = (s); \\\n"
"    int32_t fi = (int32_t)(i); \\\n"
"    if (!fs) __fennec_runtime_error(\"null string\", ln); \\\n"
"    if (fi < 0 || (size_t)fi >= strlen(fs)) \\\n"
"        __fennec_runtime_error(\"string index out of bounds\", ln); \\\n"
"    (uint8_t)(unsigned char)fs[fi]; })\n"
"#define __fennec_str_at(s, i, ln) __FENNEC_STR_AT(s, i, ln, __FENNEC_TMP(__f), __FENNEC_TMP(__f))\n"
"#define __FENNEC_DIV(a, b, T, MINV, ln, fa, fb) __extension__ ({ T fa = (T)(a); T fb = (T)(b); \\\n"
"    if (fb == 0) __fennec_runtime_error(\"division by zero\", ln); \\\n"
"    if ((MINV) < 0 && fb == (T)-1 && fa == (T)(MINV)) \\\n"
"        __fennec_runtime_error(\"integer overflow\", ln); \\\n"
"    (T)(fa / fb); })\n"
"#define __fennec_div(a, b, T, MINV, ln) __FENNEC_DIV(a, b, T, MINV, ln, __FENNEC_TMP(__f), __FENNEC_TMP(__f))\n"
"#define __FENNEC_MOD(a, b, T, MINV, ln, fa, fb) __extension__ ({ T fa = (T)(a); T fb = (T)(b); \\\n"
"    if (fb == 0) __fennec_runtime_error(\"division by zero\", ln); \\\n"
"    if ((MINV) < 0 && fb == (T)-1 && fa == (T)(MINV)) \\\n"
"        __fennec_runtime_error(\"integer overflow\", ln); \\\n"
"    (T)(fa % fb); })\n"
"#define __fennec_mod(a, b, T, MINV, ln) __FENNEC_MOD(a, b, T, MINV, ln, __FENNEC_TMP(__f), __FENNEC_TMP(__f))\n"
"#define __FENNEC_ADD(a, b, T, ln, r) __extension__ ({ T r; \\\n"
"    if (__builtin_add_overflow((a), (b), &r)) \\\n"
"        __fennec_runtime_error(\"integer overflow\", ln); r; })\n"
"#define __fennec_add(a, b, T, ln) __FENNEC_ADD(a, b, T, ln, __FENNEC_TMP(__f))\n"
"#define __FENNEC_SUB(a, b, T, ln, r) __extension__ ({ T r; \\\n"
"    if (__builtin_sub_overflow((a), (b), &r)) \\\n"
"        __fennec_runtime_error(\"integer overflow\", ln); r; })\n"
"#define __fennec_sub(a, b, T, ln) __FENNEC_SUB(a, b, T, ln, __FENNEC_TMP(__f))\n"
"#define __FENNEC_MUL(a, b, T, ln, r) __extension__ ({ T r; \\\n"
"    if (__builtin_mul_overflow((a), (b), &r)) \\\n"
"        __fennec_runtime_error(\"integer overflow\", ln); r; })\n"
"#define __fennec_mul(a, b, T, ln) __FENNEC_MUL(a, b, T, ln, __FENNEC_TMP(__f))\n"
"#define __FENNEC_NEG(a, T, ln, r) __extension__ ({ T r; \\\n"
"    if (__builtin_sub_overflow((T)0, (a), &r)) \\\n"
"        __fennec_runtime_error(\"integer overflow\", ln); r; })\n"
"#define __fennec_neg(a, T, ln) __FENNEC_NEG(a, T, ln, __FENNEC_TMP(__f))\n"
"#define __FENNEC_SHL(a, b, ln, fa, fb) __extension__ ({ __typeof__(a) fa = (a); __typeof__(b) fb = (b); \\\n"
"    if (fb < 0 || (unsigned long long)fb >= sizeof(fa) * 8ULL) \\\n"
"        __fennec_runtime_error(\"shift out of range\", ln); \\\n"
"    (__typeof__(a))((unsigned long long)fa << (unsigned)fb); })\n"
"#define __fennec_shl(a, b, ln) __FENNEC_SHL(a, b, ln, __FENNEC_TMP(__f), __FENNEC_TMP(__f))\n"
"#define __FENNEC_SHR(a, b, ln, fa, fb) __extension__ ({ __typeof__(a) fa = (a); __typeof__(b) fb = (b); \\\n"
"    if (fb < 0 || (unsigned long long)fb >= sizeof(fa) * 8ULL) \\\n"
"        __fennec_runtime_error(\"shift out of range\", ln); fa >> fb; })\n"
"#define __fennec_shr(a, b, ln) __FENNEC_SHR(a, b, ln, __FENNEC_TMP(__f), __FENNEC_TMP(__f))\n"
"static int32_t __fennec_index(int32_t i, int32_t len, int line) {\n"
"    if (i < 0 || i >= len) {\n"
"        fprintf(stderr, \"fennec: index %d out of bounds [0,%d) at line %d\\n\", (int)i, (int)len, line);\n"
"        exit(1);\n"
"    }\n"
"    return i;\n"
"}\n"
"static void *__fennec_slice_index(F_slice s, int32_t i, size_t esz, int line) {\n"
"    if (s.len < 0 || (s.data == NULL && s.len > 0)) __fennec_runtime_error(\"invalid slice\", line);\n"
"    if (i < 0 || i >= s.len) {\n"
"        fprintf(stderr, \"fennec: index %d out of bounds [0,%d) at line %d\\n\", (int)i, (int)s.len, line);\n"
"        exit(1);\n"
"    }\n"
"    if (esz && (size_t)i > ((size_t)-1) / esz) __fennec_runtime_error(\"slice offset overflow\", line);\n"
"    return (char *)s.data + (size_t)i * esz;\n"
"}\n"
"static F_slice __fennec_slice_view(F_slice s, int32_t lo, int32_t hi, size_t esz, int line) {\n"
"    if (s.len < 0 || (s.data == NULL && s.len > 0)) __fennec_runtime_error(\"invalid slice\", line);\n"
"    if (lo < 0 || hi < lo || hi > s.len) {\n"
"        fprintf(stderr, \"fennec: bad slice [%d,%d) of length %d at line %d\\n\", (int)lo, (int)hi, (int)s.len, line);\n"
"        exit(1);\n"
"    }\n"
"    if (esz && (size_t)lo > ((size_t)-1) / esz) __fennec_runtime_error(\"slice offset overflow\", line);\n"
"    F_slice r; r.data = (s.data == NULL) ? NULL : (char *)s.data + (size_t)lo * esz; r.len = hi - lo;\n"
"    return r;\n"
"}\n"
"static int32_t __fennec_ord(const char *s) { if (!s) __fennec_runtime_error(\"null string\", 0); return (int32_t)(unsigned char)s[0]; }\n"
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
"    (void)__fennec_mem_release_to; (void)__fennec_arena_cleanup;\n"
"    (void)__fennec_slice_index; (void)__fennec_slice_view; (void)__fennec_ord;\n"
"    (void)__fennec_chr; (void)__fennec_hex; (void)__fennec_unhex;\n"
"    (void)__fennec_b64; (void)__fennec_unb64; (void)__fennec_runtime_error;\n"
"    (void)__fennec_set_args; (void)__fennec_arg_count; (void)__fennec_arg;\n"
"    (void)__fennec_read_file; (void)__fennec_write_file; (void)__fennec_file_exists; (void)__fennec_append_file;\n"
"    (void)__fennec_read_bytes; (void)__fennec_write_bytes;\n"
"    (void)__fennec_set_alloc; (void)__fennec_set_panic; (void)__fennec_set_output;\n"
"}\n\n", out);
}

