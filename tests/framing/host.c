#include <stdio.h>
#include <stdint.h>
#include "framing.h"

static F_slice sl(void *p, int32_t n) {
    F_slice s;
    s.data = p;
    s.len = n;
    return s;
}

int main(void) {
    uint8_t input[4] = { 0x11, 0x22, 0x00, 0x33 };
    uint8_t enc[16] = { 0 };
    uint8_t dec[16] = { 0 };
    F_Result_i32_i32 r = fn_framing_cobs_encode(sl(input, 4), sl(enc, 16));
    printf("cobs ok=%d n=%d bytes=%u,%u,%u,%u,%u\n", (int)r.ok, (int)r.val,
           (unsigned)enc[0], (unsigned)enc[1], (unsigned)enc[2],
           (unsigned)enc[3], (unsigned)enc[4]);
    r = fn_framing_cobs_decode(sl(enc, 5), sl(dec, 16));
    printf("cobs dec ok=%d n=%d bytes=%u,%u,%u,%u\n", (int)r.ok, (int)r.val,
           (unsigned)dec[0], (unsigned)dec[1], (unsigned)dec[2], (unsigned)dec[3]);

    r = fn_framing_slip_encode(sl(input, 4), sl(enc, 16));
    printf("slip ok=%d n=%d bytes=%u,%u,%u,%u,%u\n", (int)r.ok, (int)r.val,
           (unsigned)enc[0], (unsigned)enc[1], (unsigned)enc[2],
           (unsigned)enc[3], (unsigned)enc[4]);
    r = fn_framing_slip_decode(sl(enc, 5), sl(dec, 16));
    printf("slip dec ok=%d n=%d bytes=%u,%u,%u,%u\n", (int)r.ok, (int)r.val,
           (unsigned)dec[0], (unsigned)dec[1], (unsigned)dec[2], (unsigned)dec[3]);

    r = fn_framing_cobs_encode(sl(input, 4), sl(enc, 1));
    printf("small ok=%d err=%d\n", (int)r.ok, (int)r.err);
    return 0;
}
