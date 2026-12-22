#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "gateway.h"

static uint32_t rng_state = 0x6D2B79F5u;

static uint32_t rnd(void) {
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

static int fail(const char *what, int it) {
    printf("gateway fuzz fail iteration=%d: %s\n", it, what);
    return 1;
}

static uint16_t crc16(const uint8_t *p, int n) {
    uint32_t crc = 0xFFFFu;
    for (int i = 0; i < n; i++) {
        crc ^= p[i];
        for (int bit = 0; bit < 8; bit++) {
            if (crc & 1u) crc = (crc >> 1) ^ 0xA001u;
            else crc >>= 1;
        }
    }
    return (uint16_t)(crc & 0xFFFFu);
}

static int make_rtu(uint8_t *out, uint8_t addr, uint8_t fn,
                    const uint8_t *data, int dlen) {
    int n = 0;
    out[n++] = addr;
    out[n++] = fn;
    for (int i = 0; i < dlen; i++) out[n++] = data[i];
    uint16_t crc = crc16(out, n);
    out[n++] = (uint8_t)(crc & 0xFFu);
    out[n++] = (uint8_t)(crc >> 8);
    return n;
}

static int build_tcp(uint8_t *out, uint16_t tid, uint8_t unit, uint8_t fn,
                     const uint8_t *data, int dlen) {
    int mlen = dlen + 2;
    out[0] = (uint8_t)(tid >> 8);
    out[1] = (uint8_t)(tid & 255u);
    out[2] = 0;
    out[3] = 0;
    out[4] = (uint8_t)(mlen >> 8);
    out[5] = (uint8_t)(mlen & 255u);
    out[6] = unit;
    out[7] = fn;
    for (int i = 0; i < dlen; i++) out[8 + i] = data[i];
    return dlen + 8;
}

static int build_read(uint8_t *out, uint16_t tid, uint8_t fn, int addr, int qty) {
    uint8_t d[4];
    d[0] = (uint8_t)(addr >> 8);
    d[1] = (uint8_t)addr;
    d[2] = (uint8_t)(qty >> 8);
    d[3] = (uint8_t)qty;
    return build_tcp(out, tid, 1, fn, d, 4);
}

static int build_exception(uint8_t *out, uint16_t tid, uint8_t unit,
                           uint8_t fn, uint8_t code) {
    uint8_t d[1];
    d[0] = code;
    return build_tcp(out, tid, unit, (uint8_t)(fn | 128u), d, 1);
}

static int feed_req(F_Gateway *g, const uint8_t *p, int n, int *err) {
    int last = 0;
    *err = 0;
    for (int i = 0; i < n; i++) {
        F_Result_i32_i32 r = fn_gw_feed_tcp(g, p[i]);
        if (!r.ok) {
            *err = (int)r.err;
            return -1;
        }
        last = (int)r.val;
    }
    return last;
}

int main(void) {
    const uint32_t iterations = 100000u;
    uint64_t requests = 0, local_exceptions = 0, responses_ok = 0;
    uint64_t bad_responses = 0, timeouts = 0, resets = 0;
    uint64_t random_streams = 0, pending_errors = 0, invalid_configs = 0;
    uint64_t replays = 0, partial_streams = 0;

    uint8_t frame[260], exp_tcp[260], rtu[260], data[260], resp[260];
    uint8_t buf[260];
    F_Result_i32_i32 r;
    int err = 0;

    for (int ci = 0; ci < 6; ci++) {
        uint8_t u = 1, a = 5;
        int b = 100, m = 8, rt = 2;
        if (ci == 0) u = 248;
        else if (ci == 1) a = 0;
        else if (ci == 2) b = 65530;
        else if (ci == 3) m = 0;
        else if (ci == 4) rt = 11;
        else m = 124;
        if (fn_gw_config_ok(u, a, b, m, rt)) return fail("invalid config accepted", -1);
        F_Gateway bad = fn_gw_new(u, a, b, m, rt);
        if (fn_gw_busy(&bad)) return fail("invalid config busy", -1);
        r = fn_gw_feed_tcp(&bad, 0);
        if (r.ok || (int)r.err != F_GwError_InvalidConfig) return fail("invalid feed", -1);
        r = fn_gw_take_serial(&bad, sl(buf, 260));
        if (r.ok || (int)r.err != F_GwError_InvalidConfig) return fail("invalid serial", -1);
        r = fn_gw_take_tcp(&bad, sl(buf, 260));
        if (r.ok || (int)r.err != F_GwError_InvalidConfig) return fail("invalid tcp", -1);
        r = fn_gw_on_rtu_response(&bad, sl(buf, 5));
        if (r.ok || (int)r.err != F_GwError_InvalidConfig) return fail("invalid resp", -1);
        r = fn_gw_on_timeout(&bad);
        if (r.ok || (int)r.err != F_GwError_InvalidConfig) return fail("invalid timeout", -1);
        fn_gw_reset(&bad);
        if (fn_gw_busy(&bad)) return fail("invalid reset busy", -1);
        invalid_configs++;
    }

    F_Gateway g = fn_gw_new(1, 5, 100, 8, 2);

    for (uint32_t it = 0; it < iterations; it++) {
        fn_gw_reset(&g);
        uint32_t mode = rnd() % 6u;
        uint16_t tid = (uint16_t)(rnd() & 0xFFFFu);

        if (mode == 0) {
            uint32_t sel = rnd() % 4u;
            uint8_t fn = (sel == 0u) ? 3u : (sel == 1u) ? 4u :
                         (sel == 2u) ? 6u : 16u;
            int qty = 1 + (int)(rnd() % 8u);
            int addr = 100 + (int)(rnd() % (uint32_t)(9 - qty));
            int dlen = 0;
            uint8_t resp_data[64];
            int resp_dlen = 0;
            if (fn == 6u) {
                qty = 1;
                data[0] = (uint8_t)(addr >> 8);
                data[1] = (uint8_t)addr;
                data[2] = (uint8_t)rnd();
                data[3] = (uint8_t)rnd();
                dlen = 4;
            } else if (fn == 16u) {
                data[0] = (uint8_t)(addr >> 8);
                data[1] = (uint8_t)addr;
                data[2] = (uint8_t)(qty >> 8);
                data[3] = (uint8_t)qty;
                data[4] = (uint8_t)(qty * 2);
                for (int i = 0; i < qty * 2; i++) data[5 + i] = (uint8_t)rnd();
                dlen = 5 + qty * 2;
            } else {
                data[0] = (uint8_t)(addr >> 8);
                data[1] = (uint8_t)addr;
                data[2] = (uint8_t)(qty >> 8);
                data[3] = (uint8_t)qty;
                dlen = 4;
            }
            int fn_len = build_tcp(frame, tid, 1, fn, data, dlen);
            int st = feed_req(&g, frame, fn_len, &err);
            if (st != 1 || err != 0 || !fn_gw_busy(&g))
                return fail("valid request not forwarded", (int)it);

            r = fn_gw_take_serial(&g, sl(buf, 4));
            if (r.ok || (int)r.err != F_GwError_NoSpace)
                return fail("small serial buffer accepted", (int)it);
            int exp_len = make_rtu(rtu, 5, fn, data, dlen);
            r = fn_gw_take_serial(&g, sl(buf, 260));
            if (!r.ok || (int)r.val != exp_len || memcmp(buf, rtu, (size_t)exp_len) != 0)
                return fail("serial request mismatch", (int)it);

            r = fn_gw_feed_tcp(&g, 0);
            if (r.ok || (int)r.err != F_GwError_Busy)
                return fail("busy feed accepted", (int)it);

            if (fn == 3u || fn == 4u) {
                resp_dlen = 1 + qty * 2;
                resp_data[0] = (uint8_t)(qty * 2);
                for (int i = 0; i < qty * 2; i++) resp_data[1 + i] = (uint8_t)rnd();
            } else if (fn == 6u) {
                resp_dlen = 4;
                memcpy(resp_data, data, 4);
            } else {
                resp_dlen = 4;
                memcpy(resp_data, data, 4);
            }
            int rtu_len = make_rtu(rtu, 5, fn, resp_data, resp_dlen);
            r = fn_gw_on_rtu_response(&g, sl(rtu, rtu_len));
            if (!r.ok || (int)r.val != 1 || fn_gw_busy(&g))
                return fail("valid RTU response rejected", (int)it);
            r = fn_gw_feed_tcp(&g, 0);
            if (r.ok || (int)r.err != F_GwError_ResponsePending)
                return fail("pending response not protected", (int)it);
            pending_errors++;
            int tcp_len = build_tcp(exp_tcp, tid, 1, fn, resp_data, resp_dlen);
            r = fn_gw_take_tcp(&g, sl(buf, 260));
            if (!r.ok || (int)r.val != tcp_len || memcmp(buf, exp_tcp, (size_t)tcp_len) != 0)
                return fail("TCP response mismatch", (int)it);
            r = fn_gw_take_tcp(&g, sl(buf, 260));
            if (r.ok || (int)r.err != F_GwError_NothingReady)
                return fail("second TCP response present", (int)it);
            int dup_st = feed_req(&g, frame, fn_len, &err);
            if (dup_st != 2 || err != 0 || fn_gw_busy(&g))
                return fail("duplicate request not replayed", (int)it);
            r = fn_gw_take_serial(&g, sl(buf, 260));
            if (r.ok || (int)r.err != F_GwError_NoTransaction)
                return fail("duplicate touched serial", (int)it);
            r = fn_gw_take_tcp(&g, sl(buf, 260));
            if (!r.ok || (int)r.val != tcp_len || memcmp(buf, exp_tcp, (size_t)tcp_len) != 0)
                return fail("duplicate response mismatch", (int)it);
            r = fn_gw_take_tcp(&g, sl(buf, 260));
            if (r.ok || (int)r.err != F_GwError_NothingReady)
                return fail("duplicate second response", (int)it);
            requests++;
            responses_ok++;
            replays++;
        } else if (mode == 1) {
            uint32_t kind = rnd() % 5u;
            uint8_t fn = 3, code = 2;
            int dlen = 0;
            if (kind == 0u) {
                fn = 3;
                data[0] = 0;
                data[1] = 108;
                data[2] = 0;
                data[3] = 1;
                dlen = 4;
            } else if (kind == 1u) {
                fn = 16;
                data[0] = 0;
                data[1] = 107;
                data[2] = 0;
                data[3] = 2;
                data[4] = 4;
                data[5] = 1; data[6] = 2; data[7] = 3; data[8] = 4;
                dlen = 9;
            } else if (kind == 2u) {
                fn = 1;
                code = 1;
                dlen = 0;
            } else if (kind == 3u) {
                fn = 3;
                code = 3;
                data[0] = 0; data[1] = 100;
                dlen = 2;
            } else {
                fn = 16;
                code = 3;
                data[0] = 0; data[1] = 100;
                data[2] = 0; data[3] = 2;
                data[4] = 2;
                data[5] = 0xAA; data[6] = 0xBB;
                dlen = 7;
            }
            int flen = build_tcp(frame, tid, 1, fn, data, dlen);
            int st = feed_req(&g, frame, flen, &err);
            if (st != 2 || err != 0 || fn_gw_busy(&g))
                return fail("local exception status", (int)it);
            r = fn_gw_feed_tcp(&g, 0);
            if (r.ok || (int)r.err != F_GwError_ResponsePending)
                return fail("exception pending feed", (int)it);
            pending_errors++;
            int exp_len = build_exception(exp_tcp, tid, 1, fn, code);
            r = fn_gw_take_tcp(&g, sl(buf, 260));
            if (!r.ok || (int)r.val != exp_len || memcmp(buf, exp_tcp, (size_t)exp_len) != 0)
                return fail("exception response mismatch", (int)it);
            st = feed_req(&g, frame, flen, &err);
            if (st != 2 || err != 0 || fn_gw_busy(&g))
                return fail("duplicate exception not replayed", (int)it);
            r = fn_gw_take_serial(&g, sl(buf, 260));
            if (r.ok || (int)r.err != F_GwError_NoTransaction)
                return fail("duplicate exception touched serial", (int)it);
            r = fn_gw_take_tcp(&g, sl(buf, 260));
            if (!r.ok || (int)r.val != exp_len || memcmp(buf, exp_tcp, (size_t)exp_len) != 0)
                return fail("duplicate exception response mismatch", (int)it);
            local_exceptions++;
            replays++;
        } else if (mode == 2) {
            int qty = 1 + (int)(rnd() % 8u);
            int addr = 100 + (int)(rnd() % (uint32_t)(9 - qty));
            int flen = build_read(frame, tid, 3, addr, qty);
            int st = feed_req(&g, frame, flen, &err);
            if (st != 1 || err != 0) return fail("timeout request", (int)it);
            r = fn_gw_take_serial(&g, sl(buf, 260));
            if (!r.ok) return fail("timeout serial", (int)it);
            r = fn_gw_on_timeout(&g);
            if (!r.ok || (int)r.val != 1 || fn_gw_retries(&g) != 1 || !fn_gw_busy(&g))
                return fail("timeout retry 1", (int)it);
            r = fn_gw_on_timeout(&g);
            if (!r.ok || (int)r.val != 1 || fn_gw_retries(&g) != 2 || !fn_gw_busy(&g))
                return fail("timeout retry 2", (int)it);
            r = fn_gw_on_timeout(&g);
            if (!r.ok || (int)r.val != 2 || fn_gw_retries(&g) != 0 || fn_gw_busy(&g))
                return fail("timeout exhaustion", (int)it);
            int exp_len = build_exception(exp_tcp, tid, 1, 3, 11);
            r = fn_gw_take_tcp(&g, sl(buf, 260));
            if (!r.ok || (int)r.val != exp_len || memcmp(buf, exp_tcp, (size_t)exp_len) != 0)
                return fail("timeout exception", (int)it);
            st = feed_req(&g, frame, flen, &err);
            if (st != 2 || err != 0 || fn_gw_busy(&g))
                return fail("duplicate timeout not replayed", (int)it);
            r = fn_gw_take_serial(&g, sl(buf, 260));
            if (r.ok || (int)r.err != F_GwError_NoTransaction)
                return fail("duplicate timeout touched serial", (int)it);
            r = fn_gw_take_tcp(&g, sl(buf, 260));
            if (!r.ok || (int)r.val != exp_len || memcmp(buf, exp_tcp, (size_t)exp_len) != 0)
                return fail("duplicate timeout response mismatch", (int)it);
            timeouts++;
            replays++;
        } else if (mode == 3) {
            int qty = 1 + (int)(rnd() % 8u);
            int addr = 100 + (int)(rnd() % (uint32_t)(9 - qty));
            int flen = build_read(frame, tid, 3, addr, qty);
            int st = feed_req(&g, frame, flen, &err);
            if (st != 1 || err != 0) return fail("bad response request", (int)it);
            r = fn_gw_take_serial(&g, sl(buf, 260));
            if (!r.ok) return fail("bad response serial", (int)it);
            int resp_dlen = 1 + qty * 2;
            resp[0] = (uint8_t)(qty * 2);
            for (int i = 0; i < qty * 2; i++) resp[1 + i] = (uint8_t)rnd();
            uint32_t kind = rnd() % 6u;
            int rtu_len = 0;
            if (kind == 0u) {
                rtu_len = make_rtu(rtu, 5, 3, resp, resp_dlen);
                rtu[rtu_len - 1] ^= 0xFFu;
            } else if (kind == 1u) {
                rtu_len = make_rtu(rtu, 5, 3, resp, resp_dlen) - 1;
            } else if (kind == 2u) {
                rtu_len = make_rtu(rtu, 6, 3, resp, resp_dlen);
            } else if (kind == 3u) {
                rtu_len = make_rtu(rtu, 5, 4, resp, resp_dlen);
            } else if (kind == 4u) {
                resp[0] = (uint8_t)(qty * 2 + 1);
                rtu_len = make_rtu(rtu, 5, 3, resp, resp_dlen);
            } else {
                rtu_len = make_rtu(rtu, 5, 3, resp + 1, (int)(unsigned)resp[0]);
            }
            r = fn_gw_on_rtu_response(&g, sl(rtu, rtu_len));
            if (r.ok || (int)r.err != F_GwError_BadResponse || !fn_gw_busy(&g))
                return fail("bad response accepted", (int)it);
            bad_responses++;
            if (kind == 4u) resp[0] = (uint8_t)(qty * 2);
            rtu_len = make_rtu(rtu, 5, 3, resp, resp_dlen);
            r = fn_gw_on_rtu_response(&g, sl(rtu, rtu_len));
            if (!r.ok || (int)r.val != 1 || fn_gw_busy(&g))
                return fail("response recovery failed", (int)it);
            r = fn_gw_feed_tcp(&g, 0);
            if (r.ok || (int)r.err != F_GwError_ResponsePending)
                return fail("recovered pending feed", (int)it);
            pending_errors++;
            int exp_len = build_tcp(exp_tcp, tid, 1, 3, resp, resp_dlen);
            r = fn_gw_take_tcp(&g, sl(buf, 260));
            if (!r.ok || (int)r.val != exp_len || memcmp(buf, exp_tcp, (size_t)exp_len) != 0)
                return fail("recovered TCP response", (int)it);
            responses_ok++;
        } else if (mode == 4) {
            int count = 1 + (int)(rnd() % 80u);
            for (int i = 0; i < count; i++) {
                uint8_t b = (uint8_t)rnd();
                r = fn_gw_feed_tcp(&g, b);
                if (!r.ok) {
                    if ((int)r.err != F_GwError_BadRequest)
                        return fail("random stream error", (int)it);
                } else if ((int)r.val == 1) {
                    if (!fn_gw_busy(&g)) return fail("random status not busy", (int)it);
                    break;
                } else if ((int)r.val == 2) {
                    if (fn_gw_busy(&g)) return fail("random exception busy", (int)it);
                    break;
                }
            }
            fn_gw_reset(&g);
            r = fn_gw_take_serial(&g, sl(buf, 260));
            if (r.ok || (int)r.err != F_GwError_NoTransaction)
                return fail("random reset serial", (int)it);
            r = fn_gw_take_tcp(&g, sl(buf, 260));
            if (r.ok || (int)r.err != F_GwError_NothingReady)
                return fail("random reset tcp", (int)it);
            resets++;
            random_streams++;
        } else {
            uint8_t partial[8] = { 0x80, 0x01, 0x00, 0x00, 0x00, 0x06, 0x01, 0x03 };
            int st = feed_req(&g, partial, 8, &err);
            if (st != 0 || err != 0 || fn_gw_stream_pending(&g) != 8 || fn_gw_busy(&g))
                return fail("partial stream invariant", (int)it);
            partial_streams++;
            fn_gw_reset(&g);
            int qty = 1 + (int)(rnd() % 8u);
            int addr = 100 + (int)(rnd() % (uint32_t)(9 - qty));
            int flen = build_read(frame, tid, 3, addr, qty);
            st = feed_req(&g, frame, flen, &err);
            if (st != 1 || err != 0) return fail("reset setup", (int)it);
            r = fn_gw_take_serial(&g, sl(buf, 260));
            if (!r.ok) return fail("reset setup serial", (int)it);
            r = fn_gw_take_tcp(&g, sl(buf, 260));
            if (r.ok || (int)r.err != F_GwError_NothingReady)
                return fail("reset busy tcp", (int)it);
            if (!fn_gw_on_timeout(&g).ok || !fn_gw_on_timeout(&g).ok)
                return fail("reset timeout setup", (int)it);
            r = fn_gw_on_timeout(&g);
            if (!r.ok || (int)r.val != 2 || fn_gw_busy(&g))
                return fail("reset timeout final", (int)it);
            r = fn_gw_feed_tcp(&g, 0);
            if (r.ok || (int)r.err != F_GwError_ResponsePending)
                return fail("reset pending feed", (int)it);
            pending_errors++;
            fn_gw_reset(&g);
            if (fn_gw_busy(&g)) return fail("reset busy flag", (int)it);
            r = fn_gw_on_rtu_response(&g, sl(rtu, 5));
            if (r.ok || (int)r.err != F_GwError_NoTransaction)
                return fail("reset stale response", (int)it);
            r = fn_gw_take_tcp(&g, sl(buf, 260));
            if (r.ok || (int)r.err != F_GwError_NothingReady)
                return fail("reset stale tcp", (int)it);
            st = feed_req(&g, frame, flen, &err);
            if (st != 1 || err != 0) return fail("reset recovery feed", (int)it);
            fn_gw_reset(&g);
            r = fn_gw_take_serial(&g, sl(buf, 260));
            if (r.ok || (int)r.err != F_GwError_NoTransaction)
                return fail("final reset serial", (int)it);
            if (fn_gw_busy(&g)) return fail("final reset busy", (int)it);
            resets += 2;
        }
    }

    printf("modbus_gateway fuzz ok iterations=%u requests=%llu "
           "local_exceptions=%llu responses_ok=%llu bad_responses=%llu "
           "timeouts=%llu resets=%llu random_streams=%llu pending_errors=%llu "
           "invalid_configs=%llu replays=%llu partial_streams=%llu\n",
           iterations, (unsigned long long)requests,
           (unsigned long long)local_exceptions,
           (unsigned long long)responses_ok,
           (unsigned long long)bad_responses,
           (unsigned long long)timeouts,
           (unsigned long long)resets,
           (unsigned long long)random_streams,
           (unsigned long long)pending_errors,
           (unsigned long long)invalid_configs,
           (unsigned long long)replays,
           (unsigned long long)partial_streams);
    return 0;
}
