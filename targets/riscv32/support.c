#include <stdint.h>
#include <stddef.h>

#define UART0_THR (*(volatile uint8_t *)0x10000000u)
#define UART0_LSR (*(volatile uint8_t *)0x10000005u)

int putchar(int c) {
    while (!(UART0_LSR & 0x20u)) {
    }
    UART0_THR = (uint8_t)c;
    return c;
}

__attribute__((noreturn)) void fennec_target_exit(int code) {
    volatile uint32_t *finisher = (volatile uint32_t *)0x00100000u;
    *finisher = (code == 0) ? 0x5555u : 0x3333u;
    for (;;) {
    }
}

void *memcpy(void *d, const void *s, size_t n) {
    unsigned char *dd = (unsigned char *)d;
    const unsigned char *ss = (const unsigned char *)s;
    for (size_t i = 0; i < n; i++) dd[i] = ss[i];
    return d;
}

void *memmove(void *d, const void *s, size_t n) {
    unsigned char *dd = (unsigned char *)d;
    const unsigned char *ss = (const unsigned char *)s;
    if (dd < ss) {
        for (size_t i = 0; i < n; i++) dd[i] = ss[i];
    } else {
        for (size_t i = n; i > 0; i--) dd[i - 1] = ss[i - 1];
    }
    return d;
}

void *memset(void *d, int c, size_t n) {
    unsigned char *dd = (unsigned char *)d;
    for (size_t i = 0; i < n; i++) dd[i] = (unsigned char)c;
    return d;
}

int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = (const unsigned char *)a;
    const unsigned char *y = (const unsigned char *)b;
    for (size_t i = 0; i < n; i++) {
        if (x[i] != y[i]) return (int)x[i] - (int)y[i];
    }
    return 0;
}
