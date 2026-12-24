#include "probe.h"

#include <setjmp.h>
#include <stdio.h>
#include <string.h>

static jmp_buf panic_jmp;
static char panic_msg[128];
static int panics = 0;

static void on_panic(const char *msg, int32_t line) {
    (void)line;
    panics++;
    snprintf(panic_msg, sizeof panic_msg, "%s", msg ? msg : "(null)");
    longjmp(panic_jmp, 1);
}

static int expect_panic(const char *label, void (*fn)(void)) {
    if (setjmp(panic_jmp) == 0) {
        fn();
        printf("%s: NO PANIC\n", label);
        return 1;
    }
    printf("%s: %s\n", label, panic_msg);
    return 0;
}

static void bad_len(void) {
    unsigned char b[2] = {1, 2};
    F_slice s = {b, -1};
    (void)fn_probe_first(s);
}

static void null_len(void) {
    F_slice s = {NULL, 1};
    (void)fn_probe_first(s);
}

static void bad_range_lo(void) {
    unsigned char b[2] = {1, 2};
    F_slice s = {b, 2};
    (void)fn_probe_range_len(s, -1, 1);
}

static void bad_range_hi(void) {
    unsigned char b[2] = {1, 2};
    F_slice s = {b, 2};
    (void)fn_probe_range_len(s, 0, 3);
}

static void bad_range_order(void) {
    unsigned char b[2] = {1, 2};
    F_slice s = {b, 2};
    (void)fn_probe_range_len(s, 2, 1);
}

static void bad_index(void) {
    unsigned char b[2] = {1, 2};
    F_slice s = {b, 2};
    (void)fn_probe_at(s, 2);
}

static void bad_write_len(void) {
    F_slice out = {NULL, -1};
    (void)fn_probe_write(out, 0, 7);
}

static void bad_write_null(void) {
    F_slice out = {NULL, 1};
    (void)fn_probe_write(out, 0, 7);
}

static void bad_write_index(void) {
    unsigned char b[2] = {0, 0};
    F_slice out = {b, 2};
    (void)fn_probe_write(out, 2, 7);
}

int main(void) {
    int fail = 0;
    fennec_runtime_init();
    fennec_set_panic_hook(on_panic);

    unsigned char data[3] = {1, 2, 3};
    F_slice s = {data, 3};
    printf("valid first=%d at=%d range=%d sum=%lld\n",
           (int)fn_probe_first(s), (int)fn_probe_at(s, 1),
           (int)fn_probe_range_len(s, 1, 3), (long long)fn_probe_sum(s));
    unsigned char w[2] = {0, 0};
    F_slice out = {w, 2};
    fn_probe_write(out, 1, 9);
    printf("write=%u %u\n", (unsigned)w[0], (unsigned)w[1]);

    F_slice empty = {NULL, 0};
    printf("empty first=%d range=%d\n", (int)fn_probe_first(empty),
           (int)fn_probe_range_len(empty, 0, 0));

    fail += expect_panic("neg_len", bad_len);
    fail += expect_panic("null_len", null_len);
    fail += expect_panic("range_lo", bad_range_lo);
    fail += expect_panic("range_hi", bad_range_hi);
    fail += expect_panic("range_order", bad_range_order);
    fail += expect_panic("index", bad_index);
    fail += expect_panic("write_len", bad_write_len);
    fail += expect_panic("write_null", bad_write_null);
    fail += expect_panic("write_index", bad_write_index);

    printf("panics=%d fail=%d\n", panics, fail);
    fennec_runtime_cleanup();
    return fail ? 1 : 0;
}
