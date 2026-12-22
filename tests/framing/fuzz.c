#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "framing.h"

static uint32_t rng_state = 0xC0B51234u;

static uint32_t xorshift32(void) {
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static F_slice sl(void *p, int32_t n) {
    F_slice s;
    s.data = p;
    s.len = n;
    return s;
}

static int ref_cobs_encode(const uint8_t *in, int n, uint8_t *out) {
    int code_pos = 0, write = 1, code = 1;
    out[0] = 1;
    for (int i = 0; i < n; i++) {
        if (in[i] == 0) {
            out[code_pos] = (uint8_t)code;
            code_pos = write++;
            code = 1;
        } else {
            if (code == 255) {
                out[code_pos] = (uint8_t)code;
                code_pos = write++;
                code = 1;
            }
            out[write++] = in[i];
            code++;
        }
    }
    out[code_pos] = (uint8_t)code;
    return write;
}

static int ref_cobs_decode(const uint8_t *in, int n, uint8_t *out) {
    int r = 0, w = 0;
    while (r < n) {
        int code = in[r++];
        for (int i = 0; i < code - 1; i++) out[w++] = in[r++];
        if (r < n) out[w++] = 0;
    }
    return w;
}

static int ref_slip_encode(const uint8_t *in, int n, uint8_t *out) {
    int w = 0;
    for (int i = 0; i < n; i++) {
        if (in[i] == 192) { out[w++] = 219; out[w++] = 220; }
        else if (in[i] == 219) { out[w++] = 219; out[w++] = 221; }
        else out[w++] = in[i];
    }
    out[w++] = 192;
    return w;
}

static int ref_slip_decode(const uint8_t *in, int n, uint8_t *out) {
    int limit = n;
    if (limit > 0 && in[limit - 1] == 192) limit--;
    int w = 0;
    for (int r = 0; r < limit; r++) {
        if (in[r] == 219 && r + 1 < limit) {
            r++;
            out[w++] = (in[r] == 220) ? 192 : 219;
        } else {
            out[w++] = in[r];
        }
    }
    return w;
}

static int test_vectors(void) {
    static const uint8_t v0[1] = { 0 };
    static const uint8_t e0[2] = { 1, 1 };
    static const uint8_t v1[2] = { 0, 0 };
    static const uint8_t e1[3] = { 1, 1, 1 };
    static const uint8_t v2[4] = { 0x11, 0x22, 0, 0x33 };
    static const uint8_t e2[5] = { 3, 0x11, 0x22, 2, 0x33 };
    uint8_t in[8], enc[64], dec[64];
    F_Result_i32_i32 r;

    memcpy(in, v0, 1);
    r = fn_framing_cobs_encode(sl(in, 1), sl(enc, 64));
    if (!r.ok || r.val != 2 || memcmp(enc, e0, 2) != 0) return 1;
    memcpy(in, v1, 2);
    r = fn_framing_cobs_encode(sl(in, 2), sl(enc, 64));
    if (!r.ok || r.val != 3 || memcmp(enc, e1, 3) != 0) return 1;
    memcpy(in, v2, 4);
    r = fn_framing_cobs_encode(sl(in, 4), sl(enc, 64));
    if (!r.ok || r.val != 5 || memcmp(enc, e2, 5) != 0) return 1;
    r = fn_framing_cobs_decode(sl(enc, 5), sl(dec, 64));
    if (!r.ok || r.val != 4 || memcmp(dec, v2, 4) != 0) return 1;

    uint8_t slip_in[3] = { 192, 219, 1 };
    uint8_t slip_exp[6] = { 219, 220, 219, 221, 1, 192 };
    r = fn_framing_slip_encode(sl(slip_in, 3), sl(enc, 64));
    if (!r.ok || r.val != 6 || memcmp(enc, slip_exp, 6) != 0) return 1;
    r = fn_framing_slip_decode(sl(enc, 6), sl(dec, 64));
    if (!r.ok || r.val != 3 || memcmp(dec, slip_in, 3) != 0) return 1;

    uint8_t empty[1] = { 0 };
    r = fn_framing_slip_decode(sl(empty, 0), sl(dec, 64));
    if (r.ok || r.err != F_FramingError_TooShort) return 1;
    r = fn_framing_cobs_encode(sl(empty, 0), sl(dec, 0));
    if (r.ok || r.err != F_FramingError_NoSpace) return 1;
    return 0;
}

int main(void) {
    if (test_vectors() != 0) {
        printf("framing vector test failed\n");
        return 1;
    }

    uint8_t in[300], enc[1024], dec[1024], ref[1024];
    uint64_t cobs_ok = 0, slip_ok = 0, cobs_bytes = 0, slip_bytes = 0;
    const int iterations = 200000;
    for (int it = 0; it < iterations; it++) {
        int n = (int)(xorshift32() % 301u);
        for (int i = 0; i < n; i++) {
            uint32_t x = xorshift32();
            if ((x & 15u) == 0u) in[i] = 0;
            else if ((x & 63u) == 1u) in[i] = 192;
            else if ((x & 63u) == 2u) in[i] = 219;
            else in[i] = (uint8_t)(x >> 8);
        }

        int rn = ref_cobs_encode(in, n, ref);
        F_Result_i32_i32 r = fn_framing_cobs_encode(sl(in, n), sl(enc, sizeof(enc)));
        if (!r.ok || r.val != rn || memcmp(enc, ref, (size_t)rn) != 0) {
            printf("cobs encode mismatch at %d\n", it);
            return 1;
        }
        F_Result_i32_i32 d = fn_framing_cobs_decode(sl(enc, rn), sl(dec, sizeof(dec)));
        int rd = ref_cobs_decode(enc, rn, ref);
        if (!d.ok || d.val != rd || memcmp(dec, in, (size_t)n) != 0) {
            printf("cobs decode mismatch at %d\n", it);
            return 1;
        }
        cobs_ok++;
        cobs_bytes += (uint64_t)rn;

        rn = ref_slip_encode(in, n, ref);
        r = fn_framing_slip_encode(sl(in, n), sl(enc, sizeof(enc)));
        if (!r.ok || r.val != rn || memcmp(enc, ref, (size_t)rn) != 0) {
            printf("slip encode mismatch at %d\n", it);
            return 1;
        }
        d = fn_framing_slip_decode(sl(enc, rn), sl(dec, sizeof(dec)));
        rd = ref_slip_decode(enc, rn, ref);
        if (!d.ok || d.val != rd || memcmp(dec, in, (size_t)n) != 0) {
            printf("slip decode mismatch at %d\n", it);
            return 1;
        }
        slip_ok++;
        slip_bytes += (uint64_t)rn;
    }

    printf("framing fuzz ok iterations=%d cobs_ok=%llu slip_ok=%llu cobs_bytes=%llu slip_bytes=%llu\n",
           iterations, (unsigned long long)cobs_ok, (unsigned long long)slip_ok,
           (unsigned long long)cobs_bytes, (unsigned long long)slip_bytes);
    return 0;
}
