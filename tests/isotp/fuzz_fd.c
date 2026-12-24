#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "isotp.h"

void fennec_kernel_panic(const char *msg, int32_t line) {
    printf("isotp fd fuzz panic line=%d msg=%s\n", (int)line, msg);
    exit(2);
}

static uint32_t rng_state = 0xFDC0FFEEu;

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
    printf("isotp fd fuzz fail iteration=%u: %s\n", it, what);
    return 1;
}

static int dlc_valid(int n) {
    return n == 8 || n == 12 || n == 16 || n == 20 || n == 24 ||
           n == 32 || n == 48 || n == 64;
}

static int pick_dlc(void) {
    static const int lengths[8] = { 8, 12, 16, 20, 24, 32, 48, 64 };
    return lengths[rnd() % 8u];
}

static uint32_t stmin_ref(uint8_t s) {
    if (s <= 0x7Fu) return (uint32_t)s * 1000u;
    if (s >= 0xF1u && s <= 0xF9u) return (uint32_t)(s - 0xF0u) * 100u;
    return 127000u;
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
    if (flen < 8 || flen > 64 || !dlc_valid(flen)) {
        if (r->state == 1) r->state = 3;
        *err = F_IsoTpError_BadFrame;
        return;
    }
    int hi = (frame[0] >> 4) & 15;
    int low = frame[0] & 15;
    if (r->state == 0) {
        if (hi == 0) {
            if (low == 0) {
                int total = (int)frame[1];
                if (total < 8 || total > 62) {
                    *err = F_IsoTpError_BadLength;
                    return;
                }
                if (total + 2 > flen) {
                    *err = F_IsoTpError_BadLength;
                    return;
                }
                if (cap < total) {
                    *err = F_IsoTpError_NoSpace;
                    return;
                }
                for (int i = 0; i < total; i++) out[i] = frame[2 + i];
                r->total = (uint32_t)total;
                r->received = (uint32_t)total;
                r->state = 2;
                *ok = 1;
                *val = 2;
                return;
            }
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
            if (low == 0 && frame[1] == 0) {
                uint32_t b2 = frame[2], b3 = frame[3];
                uint32_t b4 = frame[4], b5 = frame[5];
                uint32_t total = (b2 << 24) | (b3 << 16) | (b4 << 8) | b5;
                if (total <= 4095u) {
                    *err = F_IsoTpError_BadLength;
                    return;
                }
                if ((uint32_t)cap < total) {
                    *err = F_IsoTpError_NoSpace;
                    return;
                }
                int n = flen - 6;
                for (int i = 0; i < n; i++) out[i] = frame[6 + i];
                r->total = total;
                r->received = (uint32_t)n;
                r->next_sn = 1;
                r->state = 1;
                *ok = 1;
                *val = 1;
                return;
            }
            int total = (low << 8) | (int)frame[1];
            if (total < 8 || total > 4095) {
                *err = F_IsoTpError_BadLength;
                return;
            }
            int data = flen - 2;
            if (total <= data) {
                *err = F_IsoTpError_BadLength;
                return;
            }
            if (cap < total) {
                *err = F_IsoTpError_NoSpace;
                return;
            }
            for (int i = 0; i < data; i++) out[i] = frame[2 + i];
            r->total = (uint32_t)total;
            r->received = (uint32_t)data;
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
    if ((uint32_t)cap < r->total) {
        r->state = 3;
        *err = F_IsoTpError_NoSpace;
        return;
    }
    if (r->received >= r->total) {
        r->state = 3;
        *err = F_IsoTpError_BadState;
        return;
    }
    uint32_t rem = r->total - r->received;
    int maxn = flen - 1;
    int n = rem < (uint32_t)maxn ? (int)rem : maxn;
    for (int i = 0; i < n; i++)
        out[r->received + (uint32_t)i] = frame[1 + i];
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

static int expected_frame_count(uint32_t total, int flen) {
    if (total <= 7u) return 1;
    if (total <= 4095u && (int)total <= flen - 2) return 1;
    int first = total <= 4095u ? flen - 2 : flen - 6;
    int cap = flen - 1;
    int rem = (int)total - first;
    return 1 + (rem + cap - 1) / cap;
}

static int fuzz_roundtrips(unsigned iterations, uint64_t *frames_out,
                           uint64_t *waits_out, uint64_t *flows_out,
                           uint64_t *sf_esc_out, uint64_t *ff32_out) {
    uint8_t payload[8192];
    uint8_t out[8192];
    uint8_t frame[64];
    uint8_t fc[8];
    uint64_t frames = 0, waits = 0, flows = 0, sf_esc = 0, ff32 = 0;

    for (unsigned it = 0; it < iterations; it++) {
        int flen = pick_dlc();
        uint32_t total = 0;
        switch (rnd() % 8u) {
            case 0:
                total = 1u + (rnd() % 7u);
                break;
            case 1:
                total = flen >= 12 ? (uint32_t)(flen - 2) : 8u;
                break;
            case 2:
                total = (uint32_t)(flen - 1);
                break;
            case 3:
                total = 8u + (rnd() % (uint32_t)(flen - 1));
                break;
            case 4:
                total = 4095u;
                break;
            case 5:
                total = 4096u + (rnd() % 4096u);
                break;
            case 6:
                total = 1u + (rnd() % 4095u);
                break;
            default:
                total = 1u + (rnd() % 300u);
                break;
        }
        uint8_t pad = (uint8_t)rnd();
        for (uint32_t i = 0; i < total; i++) payload[i] = (uint8_t)rnd();
        F_Result_s_IsotpTx_i32 tr = fn_isotp_tx_new_fd(total, pad, flen);
        if (!tr.ok) return fail("tx_new_fd failed", it);
        F_IsotpTx tx = tr.val;
        F_IsotpRx rx = fn_isotp_rx_new();
        memset(out, 0, sizeof(out));

        int tx_frames = 0;
        int guard = 0;
        int wait_streak = 0;
        int last_rx = 0;
        int block = (int)(rnd() % 9u);
        uint8_t stmin = (uint8_t)(rnd() & 0x7Fu);
        int sf_escape_used = 0;
        int ff32_used = 0;
        while (fn_isotp_tx_state(&tx) != 3) {
            if (++guard > 4000) return fail("fd roundtrip tx stuck", it);
            F_Result_i32_i32 r = fn_isotp_tx_next(&tx, sl(payload, (int32_t)total),
                                                  sl(frame, flen));
            if (r.ok) {
                int idx = tx_frames;
                if (idx == 0) {
                    if (total <= 7u) {
                        if (frame[0] != (uint8_t)total) return fail("fd sf pci", it);
                        for (uint32_t i = 0; i < total; i++)
                            if (frame[1 + i] != payload[i]) return fail("fd sf data", it);
                        for (int i = 1 + (int)total; i < flen; i++)
                            if (frame[i] != pad) return fail("fd sf pad", it);
                        if (r.val != 2) return fail("fd sf val", it);
                    } else if (total <= 4095u && (int)total <= flen - 2) {
                        sf_escape_used = 1;
                        if (frame[0] != 0 || frame[1] != (uint8_t)total)
                            return fail("fd sf escape pci", it);
                        for (uint32_t i = 0; i < total; i++)
                            if (frame[2 + i] != payload[i]) return fail("fd sf escape data", it);
                        for (int i = 2 + (int)total; i < flen; i++)
                            if (frame[i] != pad) return fail("fd sf escape pad", it);
                        if (r.val != 2) return fail("fd sf escape val", it);
                    } else if (total <= 4095u) {
                        if (frame[0] != (uint8_t)(0x10u | ((total >> 8) & 15u)) ||
                            frame[1] != (uint8_t)(total & 255u))
                            return fail("fd ff12 pci", it);
                        for (int i = 0; i < flen - 2; i++)
                            if (frame[2 + i] != payload[i]) return fail("fd ff12 data", it);
                        if (r.val != 1) return fail("fd ff12 val", it);
                    } else {
                        ff32_used = 1;
                        if (frame[0] != 0x10 || frame[1] != 0)
                            return fail("fd ff32 escape", it);
                        if (frame[2] != (uint8_t)((total >> 24) & 255u) ||
                            frame[3] != (uint8_t)((total >> 16) & 255u) ||
                            frame[4] != (uint8_t)((total >> 8) & 255u) ||
                            frame[5] != (uint8_t)(total & 255u))
                            return fail("fd ff32 length", it);
                        for (int i = 0; i < flen - 6; i++)
                            if (frame[6 + i] != payload[i]) return fail("fd ff32 data", it);
                        if (r.val != 1) return fail("fd ff32 val", it);
                    }
                } else {
                    int first = total <= 4095u ? flen - 2 : flen - 6;
                    int maxn = flen - 1;
                    int off = first + (idx - 1) * maxn;
                    int left = (int)total - off;
                    int n = left < maxn ? left : maxn;
                    if (frame[0] != (uint8_t)(0x20u | (idx & 15)))
                        return fail("fd cf sn", it);
                    for (int i = 0; i < n; i++)
                        if (frame[1 + i] != payload[off + i])
                            return fail("fd cf data", it);
                    for (int i = 1 + n; i < flen; i++)
                        if (frame[i] != pad) return fail("fd cf pad", it);
                    int last = off + n >= (int)total;
                    if ((int)r.val != (last ? 2 : 1)) return fail("fd cf val", it);
                }
                F_Result_i32_i32 rr = fn_isotp_rx_feed(&rx, sl(frame, flen),
                                                       sl(out, sizeof(out)));
                if (!rr.ok) return fail("fd rx rejected tx frame", it);
                int expect_rx = (fn_isotp_tx_state(&tx) == 3) ? 2 : 1;
                if ((int)rr.val != expect_rx) return fail("fd rx event", it);
                if (fn_isotp_rx_total_len(&rx) != total)
                    return fail("fd rx total", it);
                if (fn_isotp_rx_received(&rx) > total)
                    return fail("fd rx overrun", it);
                last_rx = (int)rr.val;
                tx_frames++;
                frames++;
            } else if (r.err == F_IsoTpError_WaitFlow) {
                if (wait_streak == 0 && (rnd() & 1u) != 0u) {
                    F_Result_i32_i32 fb = fn_isotp_fc_build(sl(fc, 8), 1, 0, 0, 0);
                    if (!fb.ok) return fail("fd fc wait build", it);
                    F_Result_i32_i32 fr = fn_isotp_tx_flow(&tx, sl(fc, 8));
                    if (!fr.ok || fr.val != 0) return fail("fd fc wait flow", it);
                    wait_streak++;
                    waits++;
                } else {
                    block = (int)(rnd() % 9u);
                    stmin = (uint8_t)(rnd() & 0x7Fu);
                    F_Result_i32_i32 fb = fn_isotp_fc_build(sl(fc, 8), 0,
                                                            (uint8_t)block, stmin, 0);
                    if (!fb.ok) return fail("fd fc cts build", it);
                    F_Result_i32_i32 fr = fn_isotp_tx_flow(&tx, sl(fc, 8));
                    if (!fr.ok || fr.val != 1) return fail("fd fc cts flow", it);
                    if (fn_isotp_tx_stmin_us(&tx) != stmin_ref(stmin))
                        return fail("fd stmin conversion", it);
                    wait_streak = 0;
                    flows++;
                }
            } else {
                return fail("fd unexpected tx_next error", it);
            }
        }
        if (tx_frames != expected_frame_count(total, flen))
            return fail("fd frame count", it);
        if (last_rx != 2) return fail("fd rx completion", it);
        if (fn_isotp_rx_state(&rx) != 2 ||
            fn_isotp_rx_received(&rx) != total ||
            fn_isotp_rx_total_len(&rx) != total)
            return fail("fd rx final state", it);
        if (memcmp(out, payload, (size_t)total) != 0)
            return fail("fd rx payload", it);
        F_Result_i32_i32 done = fn_isotp_tx_next(&tx, sl(payload, (int32_t)total),
                                                 sl(frame, flen));
        if (done.ok || done.err != F_IsoTpError_BadState)
            return fail("fd tx done sticky", it);
        if (sf_escape_used) sf_esc++;
        if (ff32_used) ff32++;
    }
    *frames_out = frames;
    *waits_out = waits;
    *flows_out = flows;
    *sf_esc_out = sf_esc;
    *ff32_out = ff32;
    return 0;
}

static int fuzz_rx(unsigned iterations, uint64_t *complete_out,
                   uint64_t *errors_out, uint64_t *bytes_out,
                   uint64_t *resets_out) {
    uint8_t out[8192];
    uint8_t refbuf[8192];
    uint8_t frame[64];
    memset(out, 0, sizeof(out));
    memset(refbuf, 0, sizeof(refbuf));
    F_IsotpRx rx = fn_isotp_rx_new();
    RefRx ref;
    ref_rx_reset(&ref);
    uint64_t complete = 0, errors = 0, bytes = 0, resets = 0;

    for (unsigned it = 0; it < iterations; it++) {
        int flen = pick_dlc();
        memset(frame, 0, sizeof(frame));
        for (int i = 0; i < flen; i++) frame[i] = (uint8_t)rnd();
        int cap = 8192;
        uint32_t mode = rnd() % 16u;
        if (mode < 2u) {
            frame[0] = (uint8_t)(1u + (rnd() % 7u));
        } else if (mode < 4u) {
            frame[0] = 0;
            frame[1] = (uint8_t)(rnd() % 70u);
            if ((rnd() & 1u) != 0u && flen >= 12)
                frame[1] = (uint8_t)(8u + (rnd() % (uint32_t)(flen - 9)));
        } else if (mode < 8u) {
            int total = 8 + (int)(rnd() % 4088u);
            frame[0] = (uint8_t)(0x10u | ((total >> 8) & 15));
            frame[1] = (uint8_t)(total & 255);
            if ((rnd() % 4u) == 0u) cap = total - 1;
        } else if (mode < 10u) {
            uint32_t total = 4096u + (rnd() % 4096u);
            if ((rnd() % 8u) == 0u) total = rnd() % 4096u;
            frame[0] = 0x10;
            frame[1] = 0;
            frame[2] = (uint8_t)((total >> 24) & 255u);
            frame[3] = (uint8_t)((total >> 16) & 255u);
            frame[4] = (uint8_t)((total >> 8) & 255u);
            frame[5] = (uint8_t)(total & 255u);
            if ((rnd() % 4u) == 0u) cap = (int)(total - 1u);
        } else if (mode < 13u) {
            int sn = ref.state == 1 ? ref.next_sn : (int)(rnd() % 16u);
            frame[0] = (uint8_t)(0x20u | sn);
            if ((rnd() % 6u) == 0u) frame[0] ^= 1u;
            if (ref.state == 1 && (rnd() & 1u) == 0u) cap = 8192;
        } else if (mode == 13u) {
            frame[0] = (uint8_t)(rnd() & 0xF0u);
        } else if (mode == 14u) {
            flen = (int)(rnd() % 70u);
        } else {
            if (ref.state == 1) cap = (int)(rnd() % (ref.total + 2u));
            else cap = (int)(rnd() % 20u);
        }

        int old_recv = (int)ref.received;
        int ok = 0, val = 0, err = 0;
        ref_rx_feed(&ref, frame, flen, refbuf, cap, &ok, &val, &err);
        F_Result_i32_i32 r = fn_isotp_rx_feed(&rx, sl(frame, flen), sl(out, cap));
        if ((int)r.ok != ok) return fail("fd rx ok mismatch", it);
        if (ok) {
            if ((int)r.val != val) return fail("fd rx val mismatch", it);
        } else {
            if (r.err != err) return fail("fd rx err mismatch", it);
            errors++;
        }
        if (fn_isotp_rx_state(&rx) != ref.state)
            return fail("fd rx state mismatch", it);
        if (fn_isotp_rx_received(&rx) != ref.received ||
            fn_isotp_rx_total_len(&rx) != ref.total ||
            fn_isotp_rx_next_sn(&rx) != ref.next_sn)
            return fail("fd rx fields mismatch", it);
        if (ok) {
            int new_recv = (int)ref.received;
            if (new_recv < old_recv || new_recv > 8192)
                return fail("fd rx progress", it);
            if (memcmp(out + old_recv, refbuf + old_recv,
                       (size_t)(new_recv - old_recv)) != 0)
                return fail("fd rx byte mismatch", it);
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
    uint64_t frames = 0, waits = 0, flows = 0, sf_esc = 0, ff32 = 0;
    uint64_t complete = 0, rx_errors = 0, rx_bytes = 0, resets = 0;
    if (fuzz_roundtrips(3000, &frames, &waits, &flows, &sf_esc, &ff32)) return 1;
    if (fuzz_rx(100000, &complete, &rx_errors, &rx_bytes, &resets)) return 1;
    printf("isotp fd fuzz ok roundtrips=3000 frames=%llu waits=%llu flows=%llu "
           "sf_escape=%llu ff32=%llu rx_complete=%llu rx_errors=%llu "
           "rx_bytes=%llu resets=%llu\n",
           (unsigned long long)frames, (unsigned long long)waits,
           (unsigned long long)flows, (unsigned long long)sf_esc,
           (unsigned long long)ff32, (unsigned long long)complete,
           (unsigned long long)rx_errors, (unsigned long long)rx_bytes,
           (unsigned long long)resets);
    return 0;
}
