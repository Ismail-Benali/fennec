#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "isotp.h"

void fennec_kernel_panic(const char *msg, int32_t line) {
    printf("isotp fuzz panic line=%d msg=%s\n", (int)line, msg);
    exit(2);
}

static uint32_t rng_state = 0x15A7B00Du;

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

static int fail(const char *what, unsigned it) {
    printf("isotp fuzz fail iteration=%u: %s\n", it, what);
    return 1;
}

typedef struct {
    int state;
    uint32_t total;
    uint32_t received;
    int next_sn;
} RefRx;

static void ref_rx_reset(RefRx *r) {
    r->state = 0;
    r->total = 0;
    r->received = 0;
    r->next_sn = 0;
}

static void ref_rx_feed(RefRx *r, const uint8_t *frame, int flen,
                        uint8_t *out, int cap,
                        int *ok, int *val, int *err) {
    *ok = 0;
    *val = 0;
    *err = 0;
    if (r->state == 2 || r->state == 3) {
        *err = F_IsoTpError_BadState;
        return;
    }
    if (flen != 8) {
        if (r->state == 1) r->state = 3;
        *err = F_IsoTpError_BadFrame;
        return;
    }
    int hi = (frame[0] >> 4) & 15;
    int low = frame[0] & 15;
    if (r->state == 0) {
        if (hi == 0) {
            if (low < 1 || low > 7) {
                *err = F_IsoTpError_BadLength;
                return;
            }
            if (cap < low) {
                *err = F_IsoTpError_NoSpace;
                return;
            }
            for (int i = 0; i < low; i++) out[i] = frame[1 + i];
            r->total = (uint32_t)low;
            r->received = (uint32_t)low;
            r->state = 2;
            *ok = 1;
            *val = 2;
            return;
        }
        if (hi == 1) {
            int total = (low << 8) | (int)frame[1];
            if (total < 8 || total > 4095) {
                *err = F_IsoTpError_BadLength;
                return;
            }
            if (cap < total) {
                *err = F_IsoTpError_NoSpace;
                return;
            }
            for (int i = 0; i < 6; i++) out[i] = frame[2 + i];
            r->total = (uint32_t)total;
            r->received = 6;
            r->next_sn = 1;
            r->state = 1;
            *ok = 1;
            *val = 1;
            return;
        }
        *err = F_IsoTpError_BadFrame;
        return;
    }
    if (hi != 2) {
        r->state = 3;
        *err = F_IsoTpError_BadFrame;
        return;
    }
    if (low != r->next_sn) {
        r->state = 3;
        *err = F_IsoTpError_SequenceError;
        return;
    }
    if (cap < (int)r->total) {
        r->state = 3;
        *err = F_IsoTpError_NoSpace;
        return;
    }
    uint32_t rem = r->total - r->received;
    int n = rem < 7u ? (int)rem : 7;
    for (int i = 0; i < n; i++) out[r->received + (uint32_t)i] = frame[1 + i];
    r->received += (uint32_t)n;
    r->next_sn = (r->next_sn + 1) & 15;
    *ok = 1;
    if (r->received >= r->total) {
        r->state = 2;
        *val = 2;
    } else {
        *val = 1;
    }
}

static int fuzz_roundtrips(unsigned rounds, uint64_t *frames_out,
                           uint64_t *waits_out, uint64_t *flows_out) {
    uint8_t payload[4096];
    uint8_t out[4096];
    uint8_t frame[8];
    uint8_t fc[8];
    uint64_t frames = 0, waits = 0, flows = 0;

    for (unsigned it = 0; it < rounds; it++) {
        int len;
        if ((rnd() % 1024u) == 0u) len = 4095;
        else if ((rnd() % 8u) == 0u) len = 1 + (int)(rnd() % 7u);
        else len = 1 + (int)(rnd() % 300u);
        uint8_t pad = (uint8_t)rnd();
        for (int i = 0; i < len; i++) payload[i] = (uint8_t)rnd();

        F_Result_s_IsotpTx_i32 tr = fn_isotp_tx_new((uint32_t)len, pad);
        if (!tr.ok) return fail("tx_new failed", it);
        F_IsotpTx tx = tr.val;
        F_IsotpRx rx = fn_isotp_rx_new();
        memset(out, 0, sizeof(out));

        int expected_frames = len <= 7 ? 1 : 1 + len / 7;
        int tx_frames = 0;
        int guard = 0;
        int wait_streak = 0;
        int last_rx = 0;
        int block = (int)(rnd() % 9u);
        int stmin = (int)(rnd() & 0x7Fu);
        while (fn_isotp_tx_state(&tx) != 3) {
            if (++guard > 2000) return fail("roundtrip tx stuck", it);
            F_Result_i32_i32 r = fn_isotp_tx_next(&tx, sl(payload, len), sl(frame, 8));
            if (r.ok) {
                int idx = tx_frames;
                if (idx == 0 && len <= 7) {
                    if (frame[0] != (uint8_t)len) return fail("sf pci", it);
                    for (int i = 0; i < len; i++)
                        if (frame[1 + i] != payload[i]) return fail("sf data", it);
                    for (int i = 1 + len; i < 8; i++)
                        if (frame[i] != pad) return fail("sf pad", it);
                    if (r.val != 2) return fail("sf val", it);
                } else if (idx == 0) {
                    if (frame[0] != (uint8_t)(0x10 | ((len >> 8) & 15)) ||
                        frame[1] != (uint8_t)(len & 255))
                        return fail("ff pci", it);
                    for (int i = 0; i < 6; i++)
                        if (frame[2 + i] != payload[i]) return fail("ff data", it);
                    if (r.val != 1) return fail("ff val", it);
                } else {
                    int sn = idx & 15;
                    int off = 6 + (idx - 1) * 7;
                    int n = len - off;
                    if (n > 7) n = 7;
                    if (frame[0] != (uint8_t)(0x20 | sn)) return fail("cf sn", it);
                    for (int i = 0; i < n; i++)
                        if (frame[1 + i] != payload[off + i])
                            return fail("cf data", it);
                    for (int i = 1 + n; i < 8; i++)
                        if (frame[i] != pad) return fail("cf pad", it);
                    int last = off + n >= len;
                    if ((int)r.val != (last ? 2 : 1)) return fail("cf val", it);
                }
                F_Result_i32_i32 rr = fn_isotp_rx_feed(&rx, sl(frame, 8), sl(out, sizeof(out)));
                if (!rr.ok) return fail("rx rejected tx frame", it);
                int expect_rx = (fn_isotp_tx_state(&tx) == 3) ? 2 : 1;
                if ((int)rr.val != expect_rx) return fail("rx event", it);
                if (fn_isotp_rx_received(&rx) > (uint32_t)len) return fail("rx overrun", it);
                last_rx = (int)rr.val;
                tx_frames++;
                frames++;
            } else if (r.err == F_IsoTpError_WaitFlow) {
                if (wait_streak == 0 && (rnd() & 1u) != 0u) {
                    F_Result_i32_i32 fb = fn_isotp_fc_build(sl(fc, 8), 1, 0, 0, 0);
                    if (!fb.ok) return fail("fc wait build", it);
                    F_Result_i32_i32 fr = fn_isotp_tx_flow(&tx, sl(fc, 8));
                    if (!fr.ok || fr.val != 0) return fail("fc wait flow", it);
                    wait_streak++;
                    waits++;
                } else {
                    block = (int)(rnd() % 9u);
                    stmin = (int)(rnd() & 0x7Fu);
                    F_Result_i32_i32 fb = fn_isotp_fc_build(sl(fc, 8), 0,
                                                             (uint8_t)block, (uint8_t)stmin, 0);
                    if (!fb.ok) return fail("fc cts build", it);
                    F_Result_i32_i32 fr = fn_isotp_tx_flow(&tx, sl(fc, 8));
                    if (!fr.ok || fr.val != 1) return fail("fc cts flow", it);
                    wait_streak = 0;
                    flows++;
                }
            } else {
                return fail("unexpected tx_next error", it);
            }
        }
        if (tx_frames != expected_frames) return fail("frame count", it);
        if (last_rx != 2) return fail("rx completion", it);
        if (fn_isotp_rx_state(&rx) != 2 ||
            fn_isotp_rx_received(&rx) != (uint32_t)len ||
            fn_isotp_rx_total_len(&rx) != (uint32_t)len)
            return fail("rx final state", it);
        if (memcmp(out, payload, (size_t)len) != 0) return fail("rx payload", it);
        F_Result_i32_i32 done = fn_isotp_tx_next(&tx, sl(payload, len), sl(frame, 8));
        if (done.ok || done.err != F_IsoTpError_BadState)
            return fail("tx done sticky", it);
    }
    *frames_out = frames;
    *waits_out = waits;
    *flows_out = flows;
    return 0;
}

static int fuzz_flow(unsigned iterations, uint64_t *cts_out,
                     uint64_t *waits_out, uint64_t *overflows_out,
                     uint64_t *bad_out) {
    uint8_t payload[128];
    uint8_t frame[8];
    uint8_t fc[16];
    uint64_t cts = 0, waits = 0, overflows = 0, bad = 0;

    for (unsigned it = 0; it < iterations; it++) {
        int len = 8 + (int)(rnd() % 100u);
        for (int i = 0; i < len; i++) payload[i] = (uint8_t)rnd();
        F_Result_s_IsotpTx_i32 tr = fn_isotp_tx_new((uint32_t)len, 0xCC);
        if (!tr.ok) return fail("flow tx_new", it);
        F_IsotpTx tx = tr.val;
        F_Result_i32_i32 ff = fn_isotp_tx_next(&tx, sl(payload, len), sl(frame, 8));
        if (!ff.ok || ff.val != 1) return fail("flow ff", it);

        int flen = 8;
        memset(fc, 0, sizeof(fc));
        for (int i = 0; i < 8; i++) fc[i] = (uint8_t)rnd();
        uint32_t mode = rnd() % 8u;
        if (mode < 2u) {
            uint8_t status = (uint8_t)(rnd() % 3u);
            fc[0] = (uint8_t)(0x30u | status);
        } else if (mode == 2u) {
            fc[0] = 0x32u;
        } else if (mode == 3u) {
            fc[0] = (uint8_t)(0x30u | (3u + (rnd() % 13u)));
        } else if (mode == 4u) {
            fc[0] = (uint8_t)(rnd() & 0xF0u);
        } else if (mode == 5u) {
            flen = (int)(rnd() % 8u);
        } else if (mode == 6u) {
            flen = 9;
        }

        int expect_ok = 0, expect_val = 0, expect_err = 0, expect_state = 4;
        if (flen != 8 || (fc[0] & 0xF0u) != 0x30u) {
            expect_err = F_IsoTpError_BadFlow;
        } else {
            int status = fc[0] & 15;
            if (status == 0) {
                expect_ok = 1; expect_val = 1; expect_state = 2;
            } else if (status == 1) {
                expect_ok = 1; expect_val = 0; expect_state = 1;
            } else if (status == 2) {
                expect_err = F_IsoTpError_FlowOverflow;
            } else {
                expect_err = F_IsoTpError_BadFlow;
            }
        }
        F_Result_i32_i32 r = fn_isotp_tx_flow(&tx, sl(fc, flen));
        if ((int)r.ok != expect_ok) return fail("flow ok mismatch", it);
        if (expect_ok) {
            if (r.val != expect_val) return fail("flow val mismatch", it);
        } else if (r.err != expect_err) {
            return fail("flow err mismatch", it);
        }
        if (fn_isotp_tx_state(&tx) != expect_state)
            return fail("flow state mismatch", it);
        if (expect_ok && expect_val == 1) {
            cts++;
            if (fn_isotp_tx_block_size(&tx) != (uint32_t)fc[1] ||
                fn_isotp_tx_block_remaining(&tx) != (uint32_t)fc[1] ||
                fn_isotp_tx_stmin(&tx) != fc[2])
                return fail("flow fields", it);
            F_Result_i32_i32 cf = fn_isotp_tx_next(&tx, sl(payload, len), sl(frame, 8));
            if (!cf.ok) return fail("flow cf", it);
            int n = len - 6 < 7 ? len - 6 : 7;
            if (frame[0] != 0x21) return fail("flow cf sn", it);
            for (int i = 0; i < n; i++)
                if (frame[1 + i] != payload[6 + i]) return fail("flow cf data", it);
            int last = 6 + n >= len;
            if ((int)cf.val != (last ? 2 : 1)) return fail("flow cf val", it);
        } else if (expect_ok) {
            waits++;
        } else if (expect_err == F_IsoTpError_FlowOverflow) {
            overflows++;
        } else {
            bad++;
        }

        if (fn_isotp_tx_state(&tx) != 1) {
            F_Result_i32_i32 late = fn_isotp_tx_flow(&tx, sl(fc, 8));
            if (late.ok || late.err != F_IsoTpError_BadState)
                return fail("flow not waiting", it);
        }
    }
    *cts_out = cts;
    *waits_out = waits;
    *overflows_out = overflows;
    *bad_out = bad;
    return 0;
}

static int fuzz_rx(unsigned iterations, uint64_t *complete_out,
                   uint64_t *errors_out, uint64_t *bytes_out,
                   uint64_t *resets_out) {
    uint8_t out[4096];
    uint8_t refbuf[4096];
    uint8_t frame[8];
    memset(out, 0, sizeof(out));
    memset(refbuf, 0, sizeof(refbuf));
    F_IsotpRx rx = fn_isotp_rx_new();
    RefRx ref;
    ref_rx_reset(&ref);
    uint64_t complete = 0, errors = 0, bytes = 0, resets = 0;

    for (unsigned it = 0; it < iterations; it++) {
        for (int i = 0; i < 8; i++) frame[i] = (uint8_t)rnd();
        int flen = 8;
        int cap = 4096;
        uint32_t mode = rnd() % 12u;
        if (mode < 3u) {
            frame[0] = (uint8_t)(1u + (rnd() % 7u));
        } else if (mode < 6u) {
            int total = 8 + (int)(rnd() % 121u);
            frame[0] = (uint8_t)(0x10u | ((total >> 8) & 15));
            frame[1] = (uint8_t)(total & 255);
            if ((rnd() % 5u) == 0u) cap = total - 1;
        } else if (mode < 9u) {
            int sn = ref.state == 1 ? ref.next_sn : (int)(rnd() % 16u);
            frame[0] = (uint8_t)(0x20u | sn);
            if ((rnd() % 5u) == 0u) frame[0] ^= 1u;
        } else if (mode == 9u) {
            flen = (int)(rnd() % 11u);
        } else if (mode == 10u) {
            if (ref.state == 1) cap = (int)(rnd() % 16u);
            else cap = (int)(rnd() % 12u);
        }

        int old_recv = (int)ref.received;
        int ok = 0, val = 0, err = 0;
        ref_rx_feed(&ref, frame, flen, refbuf, cap, &ok, &val, &err);
        F_Result_i32_i32 r = fn_isotp_rx_feed(&rx, sl(frame, flen), sl(out, cap));
        if ((int)r.ok != ok) return fail("rx ok mismatch", it);
        if (ok) {
            if ((int)r.val != val) return fail("rx val mismatch", it);
        } else {
            if (r.err != err) return fail("rx err mismatch", it);
            errors++;
        }
        if (fn_isotp_rx_state(&rx) != ref.state)
            return fail("rx state mismatch", it);
        if (fn_isotp_rx_received(&rx) != ref.received ||
            fn_isotp_rx_total_len(&rx) != ref.total ||
            fn_isotp_rx_next_sn(&rx) != ref.next_sn)
            return fail("rx fields mismatch", it);
        if (ok) {
            int new_recv = (int)ref.received;
            if (new_recv < old_recv || new_recv > 4095)
                return fail("rx progress", it);
            if (memcmp(out + old_recv, refbuf + old_recv,
                       (size_t)(new_recv - old_recv)) != 0)
                return fail("rx byte mismatch", it);
            bytes += (uint64_t)(new_recv - old_recv);
            if (val == 2) complete++;
        }
        if (ref.state == 2 || ref.state == 3 || (rnd() % 32u) == 0u) {
            fn_isotp_rx_reset(&rx);
            ref_rx_reset(&ref);
            memset(out, 0, sizeof(out));
            memset(refbuf, 0, sizeof(refbuf));
            resets++;
        }
    }
    *complete_out = complete;
    *errors_out = errors;
    *bytes_out = bytes;
    *resets_out = resets;
    return 0;
}

int main(void) {
    uint64_t frames = 0, waits = 0, flows = 0;
    uint64_t complete = 0, rx_errors = 0, rx_bytes = 0, resets = 0;
    uint64_t cts = 0, fwait = 0, overflow = 0, bad = 0;

    if (fuzz_roundtrips(20000, &frames, &waits, &flows)) return 1;
    if (fuzz_flow(20000, &cts, &fwait, &overflow, &bad)) return 1;
    if (fuzz_rx(100000, &complete, &rx_errors, &rx_bytes, &resets)) return 1;

    printf("isotp fuzz ok roundtrips=20000 frames=%llu waits=%llu "
           "roundtrip_cts=%llu flow_cts=%llu flow_wait=%llu "
           "flow_overflow=%llu flow_bad=%llu rx_complete=%llu "
           "rx_errors=%llu rx_bytes=%llu resets=%llu\n",
           (unsigned long long)frames, (unsigned long long)waits,
           (unsigned long long)flows, (unsigned long long)cts,
           (unsigned long long)fwait, (unsigned long long)overflow,
           (unsigned long long)bad, (unsigned long long)complete,
           (unsigned long long)rx_errors, (unsigned long long)rx_bytes,
           (unsigned long long)resets);
    return 0;
}
