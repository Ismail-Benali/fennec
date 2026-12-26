#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "bytes.h"

static F_slice sl(const void *p, int32_t n) {
    F_slice s;
    s.data = (void *)p;
    s.len = n;
    return s;
}

int main(void) {
    const uint8_t a[] = { 0x00, 0x11, 0x22, 0x33, 0x44 };
    const uint8_t b[] = { 0x00, 0x11, 0x22, 0x33, 0x44 };
    const uint8_t c[] = { 0x00, 0x11, 0x23, 0x33, 0x44 };
    const uint8_t d[] = { 0x00, 0x11, 0x22 };
    const uint8_t needle[] = { 0x22, 0x33 };
    const uint8_t longseq[] = { 0x10, 0x20, 0x30, 0x20, 0x30, 0x40 };

    printf("eq=%d %d %d %d\n", (int)fn_bytes_equal(sl(a, 5), sl(b, 5)),
           (int)fn_bytes_equal(sl(a, 5), sl(c, 5)),
           (int)fn_bytes_equal(sl(a, 5), sl(d, 3)),
           (int)fn_bytes_equal(sl(a, 0), sl(b, 0)));
    printf("cmp=%d %d %d %d %d\n", (int)fn_bytes_compare(sl(a, 5), sl(b, 5)),
           (int)fn_bytes_compare(sl(a, 5), sl(c, 5)),
           (int)fn_bytes_compare(sl(c, 5), sl(a, 5)),
           (int)fn_bytes_compare(sl(d, 3), sl(a, 5)),
           (int)fn_bytes_compare(sl(a, 5), sl(d, 3)));
    printf("find=%d %d %d %d %d\n", (int)fn_bytes_find(sl(a, 5), sl(needle, 2), -3),
           (int)fn_bytes_find(sl(a, 5), sl(needle, 2), 2),
           (int)fn_bytes_find(sl(a, 5), sl(needle, 2), 3),
           (int)fn_bytes_find(sl(longseq, 6), sl(needle, 0), 4),
           (int)fn_bytes_find(sl(a, 0), sl(needle, 2), 0));

    uint8_t work[8];
    memset(work, 0xAA, sizeof work);
    int32_t filled = fn_bytes_fill(sl(work, 4), 0x5A);
    printf("fill=%d bytes=%02x%02x%02x%02x\n", (int)filled,
           work[0], work[1], work[2], work[3]);
    F_Result_i32_i32 cp = fn_bytes_copy(sl(work, 4), sl(a, 5));
    printf("copy_bad=%d %d\n", (int)cp.ok, (int)cp.err);
    cp = fn_bytes_copy(sl(work, 8), sl(a, 5));
    printf("copy_ok=%d %d %02x%02x%02x%02x%02x rest=%02x\n", (int)cp.ok, (int)cp.val,
           work[0], work[1], work[2], work[3], work[4], work[5]);

    uint8_t wire[8];
    memset(wire, 0xCC, sizeof wire);
    F_Result_i32_i32 w16 = fn_bytes_put_u16_be(sl(wire, 2), 0, 0x1234u);
    F_Result_i32_i32 w32 = fn_bytes_put_u32_be(sl(wire, 8), 2, 0x89ABCDEFu);
    printf("put_be=%d,%d %d,%d hex=%02x%02x%02x%02x%02x%02x\n", (int)w16.ok, (int)w16.val,
           (int)w32.ok, (int)w32.val, wire[0], wire[1], wire[2], wire[3], wire[4], wire[5]);
    printf("get_be=%u %u\n", (unsigned)fn_bytes_u16_be(sl(wire, 8), 0).val,
           (unsigned)fn_bytes_u32_be(sl(wire, 8), 2).val);
    F_Result_i32_i32 w16le = fn_bytes_put_u16_le(sl(wire, 8), 0, 0x1234u);
    F_Result_i32_i32 w32le = fn_bytes_put_u32_le(sl(wire, 8), 2, 0x89ABCDEFu);
    printf("put_le=%d,%d %d,%d hex=%02x%02x%02x%02x%02x%02x\n", (int)w16le.ok, (int)w16le.val,
           (int)w32le.ok, (int)w32le.val, wire[0], wire[1], wire[2], wire[3], wire[4], wire[5]);
    printf("get_le=%u %u\n", (unsigned)fn_bytes_u16_le(sl(wire, 8), 0).val,
           (unsigned)fn_bytes_u32_le(sl(wire, 8), 2).val);

    F_Result_u16_i32 b16 = fn_bytes_u16_be(sl(wire, 1), 0);
    F_Result_u32_i32 b32 = fn_bytes_u32_le(sl(wire, 3), 0);
    F_Result_i32_i32 pbad = fn_bytes_put_u32_be(sl(wire, 3), 0, 1u);
    printf("bounds=%d,%d %d,%d %d,%d\n", (int)b16.ok, (int)b16.err,
           (int)b32.ok, (int)b32.err, (int)pbad.ok, (int)pbad.err);
    return 0;
}
