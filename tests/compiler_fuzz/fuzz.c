#include "fennec.h"

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned long long u64;

static u64 rng_state = 0x9e3779b97f4a7c15ULL;

static u64 rng_next(void) {
    u64 x = rng_state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rng_state = x;
    return x * 0x2545f4914f6cdd1dULL;
}

static size_t rng_below(size_t n) {
    return n ? (size_t)(rng_next() % (u64)n) : 0;
}

static const char alpha[] =
    "func let if else while for in return import print true false extern struct enum "
    "match switch case defer break continue const global ptr fn unsafe packed sizeof "
    "offsetof volatile arena null Ok Err main -> => .. ... <= >= == != && || "
    "(){}[];:,.?+-*/%=<>!~^&| \n\t\"'\\_"
    "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";

static const char *fragments[] = {
    "func ", "main", "let ", "if ", "while ", "match ", "struct ", "enum ",
    "Ok(", "Err(", "unsafe", "asm(", "=>", "->", "..", "...", "(", ")", "{",
    "}", "[", "]", ";", ":", "=", "\n", "\"", "//", "/*", "*/", "\\", "0x",
    "18446744073709551615", "2147483648", "\"\\u0041\"", "\"\\777\"", "ref<",
    "refmut<", "ptr<", "slice<", "u32", "i32", "void",
    "if let ", "while let ", "let [", "]: array<int, 2> = ",
    "{ x, y }", "{ data: ", "match r {", "=> {", "..="
};

static int probe_source(char *buf, int *parsed) {
    *parsed = 0;
    fennec_error_collect = 1;
    fennec_error_silent = 1;
    if (setjmp(fennec_error_jmp) != 0) {
        fennec_error_collect = 0;
        return 1;
    }
    int ntokens = 0;
    Token *tokens = fennec_lex(buf, &ntokens, "fuzz.fnc");
    Program *prog = fennec_parse(tokens, ntokens, "fuzz.fnc");
    *parsed = 1;
    int errors = fennec_semantic_probe(prog, "fuzz.fnc");
    fennec_error_collect = 0;
    return errors != 0;
}

static void mutate(char *buf, size_t *len, size_t cap) {
    int changes = 1 + (int)rng_below(4);
    for (int c = 0; c < changes; c++) {
        size_t len0 = *len;
        switch (rng_below(6)) {
        case 0:
            if (len0) buf[rng_below(len0)] = (char)(1 + rng_below(255));
            break;
        case 1:
            if (len0) {
                size_t at = rng_below(len0);
                size_t del = 1 + rng_below(len0 - at);
                if (del > 64) del = 64;
                memmove(buf + at, buf + at + del, len0 - at - del + 1);
                *len = len0 - del;
            }
            break;
        case 2:
            if (*len + 24 < cap) {
                size_t at = rng_below(*len + 1);
                size_t add = 1 + rng_below(8);
                memmove(buf + at + add, buf + at, *len - at + 1);
                for (size_t i = 0; i < add; i++)
                    buf[at + i] = alpha[rng_below(sizeof(alpha) - 1)];
                *len += add;
            }
            break;
        case 3:
            if (*len + 16 < cap) {
                const char *f = fragments[rng_below(sizeof(fragments) /
                                                    sizeof(fragments[0]))];
                size_t fl = strlen(f);
                if (*len + fl < cap) {
                    size_t at = rng_below(*len + 1);
                    memmove(buf + at + fl, buf + at, *len - at + 1);
                    memcpy(buf + at, f, fl);
                    *len += fl;
                }
            }
            break;
        case 4:
            *len = rng_below(*len + 1);
            buf[*len] = '\0';
            break;
        default:
            if (len0) {
                size_t at = rng_below(len0);
                size_t copy = 1 + rng_below(len0 - at);
                if (copy > 32) copy = 32;
                if (*len + copy < cap) {
                    size_t dst = rng_below(*len + 1);
                    memmove(buf + dst + copy, buf + dst, *len - dst + 1);
                    for (size_t i = 0; i < copy; i++)
                        buf[dst + i] = buf[at < dst ? at : at + copy];
                    *len += copy;
                }
            }
            break;
        }
        buf[*len] = '\0';
    }
}

static char *read_seed(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long n = ftell(f);
    if (n < 0 || n > 65536) { fclose(f); return NULL; }
    rewind(f);
    char *s = (char *)malloc((size_t)n + 1);
    if (!s) { fclose(f); return NULL; }
    size_t got = fread(s, 1, (size_t)n, f);
    fclose(f);
    size_t w = 0;
    for (size_t i = 0; i < got; i++) {
        if (s[i] == '\r' && i + 1 < got && s[i + 1] == '\n') continue;
        s[w++] = s[i];
    }
    s[w] = '\0';
    *out_len = w;
    return s;
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: fuzz <iterations> <seed.fnc> [...]\n");
        return 2;
    }
    int iterations = atoi(argv[1]);
    if (iterations <= 0) iterations = 1;
    int nseeds = argc - 2;
    char **seeds = (char **)calloc((size_t)nseeds, sizeof(char *));
    size_t *slens = (size_t *)calloc((size_t)nseeds, sizeof(size_t));
    if (!seeds || !slens) return 2;
    for (int i = 0; i < nseeds; i++) {
        seeds[i] = read_seed(argv[i + 2], &slens[i]);
        if (!seeds[i]) {
            fprintf(stderr, "fuzz: cannot read seed '%s'\n", argv[i + 2]);
            return 2;
        }
    }

    unsigned long accepted = 0, syntax_rejected = 0, sem_rejected = 0;
    for (int i = 0; i < iterations; i++) {
        int sidx = (int)rng_below((size_t)nseeds);
        size_t cap = slens[sidx] + 256;
        char *buf = (char *)malloc(cap + 1);
        if (!buf) return 2;
        memcpy(buf, seeds[sidx], slens[sidx] + 1);
        size_t len = slens[sidx];
        mutate(buf, &len, cap);
        int parsed = 0;
        int rejected = probe_source(buf, &parsed);
        if (rejected) {
            if (parsed) sem_rejected++;
            else syntax_rejected++;
        } else {
            accepted++;
        }
        free(buf);
    }
    printf("compiler fuzz ok iterations=%d seeds=%d accepted=%lu "
           "syntax_rejected=%lu semantic_rejected=%lu\n",
           iterations, nseeds, accepted, syntax_rejected, sem_rejected);
    return 0;
}
