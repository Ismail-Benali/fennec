#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "modbus_stream.h"

static uint32_t rng_state = 0x51A7E5C3u;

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

typedef struct {
    uint8_t buf[260];
    int32_t len;
    int32_t expected;
    int32_t ready;
} Ref;

typedef struct {
    int32_t ok;
    int32_t val;
    int32_t err;
} Res;

static Res ref_feed(Ref *r, uint8_t b) {
    Res out = { 1, 0, 0 };
    if (r->ready != 0) { out.ok = 0; out.err = F_ModbusStreamError_FramePending; return out; }
    if (r->len >= 260) {
        r->len = 0; r->expected = 0; r->ready = 0;
        out.ok = 0; out.err = F_ModbusStreamError_Overflow; return out;
    }
    r->buf[r->len++] = b;
    if (r->expected == 0 && r->len == 6) {
        int proto = ((int)r->buf[2] << 8) | (int)r->buf[3];
        if (proto != 0) {
            r->len = 0; r->expected = 0; r->ready = 0;
            out.ok = 0; out.err = F_ModbusStreamError_BadProtocol; return out;
        }
        int mlen = ((int)r->buf[4] << 8) | (int)r->buf[5];
        if (mlen < 2 || mlen > 254) {
            r->len = 0; r->expected = 0; r->ready = 0;
            out.ok = 0; out.err = F_ModbusStreamError_BadLength; return out;
        }
        r->expected = 6 + mlen;
    }
    if (r->expected > 0 && r->len == r->expected) {
        r->ready = 1;
        out.val = 1;
    }
    return out;
}

static int feed_both(F_ModbusTcpStream *fs, Ref *r, uint8_t b, Res *rr) {
    F_Result_i32_i32 fr = fn_modbus_stream_feed(fs, b);
    *rr = ref_feed(r, b);
    if ((int)fr.ok != rr->ok || (fr.ok && (int)fr.val != rr->val) ||
        (!fr.ok && (int)fr.err != rr->err)) {
        printf("feed mismatch ok=%d/%d val=%d/%d err=%d/%d\n",
               (int)fr.ok, rr->ok, (int)fr.val, rr->val, (int)fr.err, rr->err);
        return 0;
    }
    return 1;
}

int main(void) {
    uint8_t frame[260];
    uint8_t out[260];
    uint64_t ready_frames = 0, bad_protocol = 0, bad_length = 0, truncations = 0;
    uint64_t random_bytes = 0, pending_errors = 0, take_errors = 0;

    F_ModbusTcpStream fs0 = fn_modbus_stream_new();
    if (fn_modbus_stream_pending(&fs0) != 0 || fn_modbus_stream_frame_len(&fs0) != 0) {
        printf("initial state invalid\n");
        return 1;
    }
    F_Result_i32_i32 early = fn_modbus_stream_take(&fs0, sl(out, 260));
    if (early.ok || (int)early.err != F_ModbusStreamError_NoFrame) {
        printf("take without frame mismatch\n");
        return 1;
    }

    for (int it = 0; it < 50000; it++) {
        F_ModbusTcpStream fs = fn_modbus_stream_new();
        Ref r;
        memset(&r, 0, sizeof(r));
        int mode = (int)(xorshift32() % 5u);
        Res rr;

        if (mode == 0 || mode == 4) {
            int total = 8 + (int)(xorshift32() % 253u);
            int mlen = total - 6;
            frame[0] = (uint8_t)(xorshift32() >> 24);
            frame[1] = (uint8_t)(xorshift32() >> 16);
            frame[2] = 0;
            frame[3] = 0;
            frame[4] = (uint8_t)(mlen >> 8);
            frame[5] = (uint8_t)mlen;
            frame[6] = 1;
            frame[7] = 3;
            for (int i = 8; i < total; i++) frame[i] = (uint8_t)(xorshift32() >> 8);
            int feedn = (mode == 4) ? 6 + (int)(xorshift32() % (uint32_t)(total - 6)) : total;
            for (int i = 0; i < feedn; i++) {
                if (!feed_both(&fs, &r, frame[i], &rr)) return 1;
                if (rr.ok && rr.val == 1) {
                    if (fn_modbus_stream_frame_len(&fs) != total) {
                        printf("frame_len mismatch\n");
                        return 1;
                    }
                    F_Result_i32_i32 pending = fn_modbus_stream_feed(&fs, 0);
                    if (pending.ok || (int)pending.err != F_ModbusStreamError_FramePending) {
                        printf("feed while ready mismatch\n");
                        return 1;
                    }
                    pending_errors++;
                    F_Result_i32_i32 t = fn_modbus_stream_take(&fs, sl(out, 260));
                    if (!t.ok || (int)t.val != total || memcmp(out, frame, (size_t)total) != 0) {
                        printf("take mismatch at %d\n", it);
                        return 1;
                    }
                    if (fn_modbus_stream_pending(&fs) != 0 || fn_modbus_stream_frame_len(&fs) != 0) {
                        printf("reset mismatch\n");
                        return 1;
                    }
                    ready_frames++;
                }
            }
            if (mode == 4) {
                truncations++;
                F_Result_i32_i32 t = fn_modbus_stream_take(&fs, sl(out, 260));
                if (t.ok || (int)t.err != F_ModbusStreamError_NoFrame) {
                    printf("truncated take mismatch\n");
                    return 1;
                }
                take_errors++;
            }
        } else if (mode == 1) {
            uint16_t proto = (uint16_t)(1 + (xorshift32() % 65535u));
            frame[0] = 0x12; frame[1] = 0x34;
            frame[2] = (uint8_t)(proto >> 8); frame[3] = (uint8_t)proto;
            frame[4] = 0; frame[5] = 2;
            int got_err = 0;
            for (int i = 0; i < 6; i++) {
                if (!feed_both(&fs, &r, frame[i], &rr)) return 1;
                if (!rr.ok) got_err = 1;
            }
            if (!got_err) { printf("bad protocol not rejected\n"); return 1; }
            bad_protocol++;
        } else if (mode == 2) {
            int bad[2] = { 0, 255 };
            int mlen = bad[xorshift32() & 1u];
            frame[0] = 0; frame[1] = 1; frame[2] = 0; frame[3] = 0;
            frame[4] = (uint8_t)(mlen >> 8); frame[5] = (uint8_t)mlen;
            int got_err = 0;
            for (int i = 0; i < 6; i++) {
                if (!feed_both(&fs, &r, frame[i], &rr)) return 1;
                if (!rr.ok) got_err = 1;
            }
            if (!got_err) { printf("bad length not rejected\n"); return 1; }
            bad_length++;
        } else {
            int count = 1 + (int)(xorshift32() % 24u);
            for (int i = 0; i < count; i++) {
                uint8_t b = (uint8_t)(xorshift32() >> 11);
                if (!feed_both(&fs, &r, b, &rr)) return 1;
                random_bytes++;
                if (rr.ok && rr.val == 1) {
                    F_Result_i32_i32 t = fn_modbus_stream_take(&fs, sl(out, 260));
                    if (!t.ok || (int)t.val != r.expected || memcmp(out, r.buf, (size_t)r.expected) != 0) {
                        printf("garbage frame take mismatch at %d\n", it);
                        return 1;
                    }
                    ready_frames++;
                    r.len = 0; r.expected = 0; r.ready = 0;
                    memset(out, 0, sizeof(out));
                    break;
                }
            }
        }
    }

    printf("modbus_stream fuzz ok iterations=50000 ready=%llu bad_protocol=%llu "
           "bad_length=%llu truncations=%llu random_bytes=%llu pending_errors=%llu "
           "take_errors=%llu\n",
           (unsigned long long)ready_frames, (unsigned long long)bad_protocol,
           (unsigned long long)bad_length, (unsigned long long)truncations,
           (unsigned long long)random_bytes, (unsigned long long)pending_errors,
           (unsigned long long)take_errors);
    return 0;
}
