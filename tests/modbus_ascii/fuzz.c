#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "modbus_ascii.h"

static uint32_t rng_state = 0x51A7C0DEu;

static uint32_t xs(void) {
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

static int hexv(uint8_t c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static int ref_encode(const uint8_t *pdu, int n, uint8_t *out) {
    static const char d[] = "0123456789ABCDEF";
    if (n < 1 || n > 255) return -1;
    int sum = 0;
    out[0] = ':';
    for (int i = 0; i < n; i++) {
        out[1 + i * 2] = (uint8_t)d[(pdu[i] >> 4) & 15];
        out[2 + i * 2] = (uint8_t)d[pdu[i] & 15];
        sum += pdu[i];
    }
    int lrc = (256 - (sum & 255)) & 255;
    out[1 + n * 2] = (uint8_t)d[(lrc >> 4) & 15];
    out[2 + n * 2] = (uint8_t)d[lrc & 15];
    out[3 + n * 2] = 13;
    out[4 + n * 2] = 10;
    return n * 2 + 5;
}

/* Returns decoded length, or -1 - err. */
static int ref_decode(const uint8_t *a, int n, uint8_t *out, int outcap) {
    if (n < 1 || a[0] != 58) return -1 - F_ModbusAsciiError_BadStart;
    if (n < 2 || a[n - 2] != 13 || a[n - 1] != 10) return -1 - F_ModbusAsciiError_BadEnd;
    int body = n - 3;
    if (body < 4) return -1 - F_ModbusAsciiError_TooShort;
    if (body & 1) return -1 - F_ModbusAsciiError_OddLength;
    int total = body / 2;
    int dlen = total - 1;
    if (dlen > 255) return -1 - F_ModbusAsciiError_BadLength;
    int sum = 0;
    for (int i = 0; i < total; i++) {
        int hi = hexv(a[1 + i * 2]);
        int lo = hexv(a[2 + i * 2]);
        if (hi < 0 || lo < 0) return -1 - F_ModbusAsciiError_BadHex;
        int v = (hi << 4) | lo;
        if (i < dlen) sum += v;
    }
    int got = hexv(a[1 + dlen * 2]) * 16 + hexv(a[2 + dlen * 2]);
    int want = (256 - (sum & 255)) & 255;
    if (got != want) return -1 - F_ModbusAsciiError_BadLrc;
    if (outcap < dlen) return -1 - F_ModbusAsciiError_NoSpace;
    for (int i = 0; i < dlen; i++)
        out[i] = (uint8_t)((hexv(a[1 + i * 2]) << 4) | hexv(a[2 + i * 2]));
    return dlen;
}

static int check_decode(const uint8_t *out, F_Result_i32_i32 r, const uint8_t *ref, int refn) {
    if (refn >= 0) {
        if (!r.ok || r.val != refn || memcmp(out, ref, (size_t)refn) != 0) return 1;
        return 0;
    }
    int err = -1 - refn;
    if (r.ok || r.err != err) return 1;
    return 0;
}

int main(void) {
    uint8_t pdu[300], enc[700], ref[700], dec[700], refdec[700], mut[700];
    long encoded = 0, rejected = 0, roundtrips = 0, malformed = 0, malformed_ok = 0;
    long malformed_err = 0, random_ok = 0, random_err = 0;

    for (int iter = 0; iter < 100000; iter++) {
        int n;
        uint32_t m = xs() % 1000u;
        if (m == 0) n = 0;
        else if (m == 1) n = 256;
        else if (m == 2) n = 255;
        else n = (int)(xs() % 48u) + 1;
        for (int i = 0; i < n && i < 300; i++) pdu[i] = (uint8_t)(xs() & 255u);

        F_Result_i32_i32 er = fn_modbus_ascii_encode(sl(pdu, n), sl(enc, 700));
        int rn = ref_encode(pdu, n, ref);
        if (rn < 0) {
            if (er.ok || er.err != F_ModbusAsciiError_BadLength || memcmp(enc, enc, 0) != 0) {
                printf("encode rejection mismatch at %d\n", iter);
                return 1;
            }
            rejected++;
            continue;
        }
        if (!er.ok || er.val != rn || memcmp(enc, ref, (size_t)rn) != 0) {
            printf("encode mismatch at %d\n", iter);
            return 1;
        }
        encoded++;

        F_Result_i32_i32 dr = fn_modbus_ascii_decode(sl(enc, rn), sl(dec, 700));
        int dref = ref_decode(enc, rn, refdec, 700);
        if (check_decode(dec, dr, refdec, dref) || dref != n ||
            memcmp(dec, pdu, (size_t)n) != 0) {
            printf("roundtrip mismatch at %d\n", iter);
            return 1;
        }
        roundtrips++;

        int mlen = rn;
        memcpy(mut, enc, (size_t)rn);
        uint32_t mode = xs() % 8u;
        if (mode == 0) {
            for (int i = 1; i < mlen - 2; i++)
                if (mut[i] >= 'A' && mut[i] <= 'F') mut[i] = (uint8_t)(mut[i] + 32);
        } else if (mode == 1) {
            if (mlen > 0) mut[xs() % (uint32_t)mlen] = (uint8_t)(xs() & 255u);
        } else if (mode == 2) {
            mlen = (int)(xs() % (uint32_t)(rn + 1));
        } else if (mode == 3) {
            if (mlen > 0) mut[0] = 'x';
        } else if (mode == 4) {
            if (mlen > 0) mut[mlen - 1] ^= 1;
        } else if (mode == 5) {
            mlen = (int)(xs() % 81u);
            for (int i = 0; i < mlen; i++) mut[i] = (uint8_t)(xs() & 127u);
        } else if (mode == 6) {
            if (mlen > 5) {
                int p = mlen - 2 - (int)(xs() % 2u);
                mut[p] = mut[p] == '0' ? '1' : '0';
            }
        } else {
            if (mlen > 0) mut[xs() % (uint32_t)mlen] = (uint8_t)"0123456789ABCDEFabcdef"[xs() % 22u];
        }

        uint8_t fout[700], tmp[700];
        memset(fout, 0xAA, sizeof fout);
        F_Result_i32_i32 mr = fn_modbus_ascii_decode(sl(mut, mlen), sl(fout, 700));
        int mref = ref_decode(mut, mlen, tmp, 700);
        if (mref < 0) {
            int err = -1 - mref;
            if (mr.ok || mr.err != err) {
                printf("mutation error mismatch at %d mode=%u err=%d got=%d/%d\n",
                       iter, mode, err, (int)mr.ok, (int)mr.err);
                return 1;
            }
            malformed++;
            malformed_err++;
        } else {
            if (!mr.ok || mr.val != mref || memcmp(fout, tmp, (size_t)mref) != 0) {
                printf("mutation decode mismatch at %d mode=%u\n", iter, mode);
                return 1;
            }
            malformed++;
            malformed_ok++;
        }
    }

    for (int iter = 0; iter < 100000; iter++) {
        uint8_t buf[96];
        int n = (int)(xs() % 96u);
        for (int i = 0; i < n; i++) {
            uint32_t pick = xs() % 10u;
            if (i == 0 && pick < 8) buf[i] = ':';
            else if (i >= n - 2 && pick < 7) buf[i] = (i == n - 1) ? 10u : 13u;
            else if (pick < 7) buf[i] = (uint8_t)"0123456789ABCDEFabcdef"[xs() % 22u];
            else buf[i] = (uint8_t)(xs() & 127u);
        }
        uint8_t fout[96], tmp[96];
        F_Result_i32_i32 r = fn_modbus_ascii_decode(sl(buf, n), sl(fout, 96));
        int rr = ref_decode(buf, n, tmp, 96);
        if (check_decode(fout, r, tmp, rr)) {
            printf("random mismatch at %d len=%d\n", iter, n);
            return 1;
        }
        if (rr >= 0) random_ok++; else random_err++;
    }

    printf("modbus_ascii fuzz ok encoded=%ld rejected=%ld roundtrips=%ld malformed=%ld malformed_ok=%ld malformed_err=%ld random_ok=%ld random_err=%ld\n",
           encoded, rejected, roundtrips, malformed, malformed_ok, malformed_err, random_ok, random_err);
    return 0;
}
