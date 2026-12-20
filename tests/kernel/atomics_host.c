#include <stdio.h>
#include <stdint.h>
#include "atomics.h"

void fennec_kernel_panic(const char *msg, int32_t line) {
    printf("panic line=%d msg=%s\n", (int)line, msg);
}

int main(void) {
    int32_t x = 0;
    int32_t b1 = fn_atomic_bump(&x, 5);
    int32_t b2 = fn_atomic_bump(&x, 3);
    printf("bump1=%d bump2=%d load=%d\n", (int)b1, (int)b2, (int)fn_atomic_load_val(&x));
    int32_t sw = fn_atomic_swap(&x, 20);
    printf("swap=%d after=%d\n", (int)sw, (int)fn_atomic_load_val(&x));
    int32_t c1 = fn_atomic_compare(&x, 20, 30);
    int32_t c2 = fn_atomic_compare(&x, 20, 40);
    printf("cas1=%d cas2=%d x=%d\n", (int)c1, (int)c2, (int)fn_atomic_load_val(&x));
    fn_atomic_store_val(&x, 7);
    int32_t b3 = fn_atomic_bump(&x, -2);
    printf("store_bump=%d final=%d\n", (int)b3, (int)fn_atomic_load_val(&x));
    return 0;
}
