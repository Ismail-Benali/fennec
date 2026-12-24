#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "bridge.h"

int64_t c_scale(F_Pair *p, int32_t k) {
    return (p->a + p->b) * (int64_t)k;
}

int32_t c_touch(F_Pair *p) {
    p->a += 5;
    return p->a;
}

int64_t c_sum(int32_t *p, int32_t n) {
    int64_t total = 0;
    for (int32_t i = 0; i < n; i++) total += p[i];
    return total;
}

int main(void) {
    fennec_runtime_init();
    F_Pair p = { 2, 7 };
    printf("scale=%lld\n", (long long)fn_ffi_scale(&p, 3));
    int32_t touch = fn_ffi_touch(&p);
    printf("touch=%d a=%d b=%lld\n", (int)touch, (int)p.a, (long long)p.b);
    int32_t set = fn_ffi_set(&p, 11, 100);
    printf("set=%d a=%d b=%lld\n", (int)set, (int)p.a, (long long)p.b);
    int32_t touch2 = fn_ffi_touch(&p);
    printf("touch2=%d a=%d b=%lld\n", (int)touch2, (int)p.a, (long long)p.b);
    int32_t nums[4] = { 1, 2, 3, 4 };
    printf("sum=%lld\n", (long long)fn_ffi_sum(nums, 4));
    printf("strlen=%lld\n", (long long)fn_ffi_strlen("bridged"));
    printf("add=%d\n", (int)fn_ffi_add(40, 2));
    fennec_runtime_cleanup();
    return 0;
}
