#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "isotp.h"
#include "updater.h"

void fennec_kernel_panic(const char *msg, int32_t line) {
    printf("PANIC line=%d msg=%s\n", (int)line, msg);
    exit(2);
}

#define HW_ID 0x11223344u
#define PKG_FLAGS 0x0001u
#define FW_LEN 160

static F_slice sl(void *p, int32_t n) {
    F_slice s;
    s.data = p;
    s.len = n;
    return s;
}

static uint32_t crc32(const uint8_t *p, int n) {
    uint32_t crc = 0xFFFFFFFFu;
    for (int i = 0; i < n; i++) {
        crc ^= (uint32_t)p[i];
        for (int bit = 0; bit < 8; bit++) {
            if (crc & 1u) crc = (crc >> 1) ^ 0xEDB88320u;
            else crc >>= 1;
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

static int failures = 0;
static int checks = 0;

static void expect(int cond, const char *what) {
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL %s\n", what);
    }
}

static void put16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 255u);
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 255u);
    p[1] = (uint8_t)((v >> 8) & 255u);
    p[2] = (uint8_t)((v >> 16) & 255u);
    p[3] = (uint8_t)((v >> 24) & 255u);
}

static void put_tlv_u32(uint8_t *out, int *off, uint16_t kind, uint32_t v) {
    out[(*off)++] = (uint8_t)(kind & 255u);
    out[(*off)++] = (uint8_t)(kind >> 8);
    out[(*off)++] = 4;
    out[(*off)++] = 0;
    put32(out + *off, v);
    *off += 4;
}

static void put_tlv_bytes(uint8_t *out, int *off, uint16_t kind,
                          const uint8_t *v, int n) {
    out[(*off)++] = (uint8_t)(kind & 255u);
    out[(*off)++] = (uint8_t)(kind >> 8);
    out[(*off)++] = (uint8_t)(n & 255);
    out[(*off)++] = (uint8_t)((n >> 8) & 255);
    for (int i = 0; i < n; i++) out[(*off)++] = v[i];
}

static int build_policy(uint8_t *out, uint32_t ver, uint32_t floor,
                        const uint8_t *fw, int fwlen) {
    int off = 0;
    put_tlv_u32(out, &off, 1, HW_ID);
    put_tlv_u32(out, &off, 2, ver);
    put_tlv_u32(out, &off, 3, floor);
    put_tlv_bytes(out, &off, 4, fw, fwlen);
    return off;
}

static int build_frame(uint8_t *out, uint16_t flags, const uint8_t *payload,
                       int plen) {
    out[0] = 'F'; out[1] = 'O'; out[2] = 'T'; out[3] = 'A';
    put16(out + 4, 1);
    put16(out + 6, flags);
    put32(out + 8, (uint32_t)plen);
    put32(out + 12, crc32(payload, plen));
    for (int i = 0; i < plen; i++) out[16 + i] = payload[i];
    return 16 + plen;
}

static int build_package(int mode, uint32_t ver, uint32_t floor,
                         const uint8_t *fw, int fwlen, uint8_t *wire, int cap) {
    uint8_t policy[384];
    uint8_t frame[400];
    int polen = build_policy(policy, ver, floor, fw, fwlen);
    int flen = build_frame(frame, PKG_FLAGS, policy, polen);
    if (mode == 0) {
        F_Result_i32_i32 r = fn_framing_cobs_encode(sl(frame, flen),
                                                    sl(wire, cap - 1));
        if (!r.ok || r.val >= cap) return -1;
        wire[r.val] = 0;
        return r.val + 1;
    }
    F_Result_i32_i32 r = fn_framing_slip_encode(sl(frame, flen), sl(wire, cap));
    if (!r.ok) return -1;
    return (int)r.val;
}

static int link_send_message(const uint8_t *msg, int len, int frame_len,
                             uint8_t pad, uint8_t block_size, uint8_t stmin,
                             uint8_t *out, int outcap,
                             int *frames_out, int *fc_out) {
    F_Result_s_IsotpTx_i32 tr;
    if (frame_len == 8)
        tr = fn_isotp_tx_new((uint32_t)len, pad);
    else
        tr = fn_isotp_tx_new_fd((uint32_t)len, pad, frame_len);
    if (!tr.ok) return -100 - (int)tr.err;

    F_IsotpTx tx = tr.val;
    F_IsotpRx rx = fn_isotp_rx_new();
    F_IsotpFcTx fc = fn_isotp_fc_tx_new(block_size, stmin);
    uint8_t frame[64];
    uint8_t fcbuf[8];
    int frames = 0;
    int fc_sent = 0;
    int done = 0;
    int guard = 0;

    while (!done && guard < 2000) {
        guard++;
        F_Result_i32_i32 r = fn_isotp_tx_next(&tx, sl((void *)msg, len),
                                              sl(frame, frame_len));
        if (!r.ok && r.err == F_IsoTpError_WaitFlow) {
            F_Result_i32_i32 fr = fn_isotp_fc_tx_take(&fc, sl(fcbuf, 8), pad);
            if (!fr.ok) return -10 - (int)fr.err;
            if (fr.val != 1) return -11;
            F_Result_i32_i32 flow = fn_isotp_tx_flow(&tx, sl(fcbuf, 8));
            if (!flow.ok) return -20 - (int)flow.err;
            fc_sent++;
            continue;
        }
        if (!r.ok) return -30 - (int)r.err;

        frames++;
        int kind = frame[0] >> 4;
        F_Result_i32_i32 rr = fn_isotp_rx_feed(&rx, sl(frame, frame_len),
                                               sl(out, outcap));
        if (!rr.ok) return -40 - (int)rr.err;
        if (kind == 0) {
            if (rr.val != 2) return -50;
            done = 1;
        } else if (kind == 1) {
            if (rr.val != 1) return -51;
            fn_isotp_fc_tx_on_ff(&fc);
        } else if (kind == 2) {
            int complete = (rr.val == 2);
            fn_isotp_fc_tx_on_cf(&fc, complete);
            if (complete) done = 1;
        } else {
            return -52;
        }
    }
    if (!done) return -53;
    if (fn_isotp_tx_state(&tx) != 3) return -54;
    if (fn_isotp_rx_state(&rx) != 2) return -55;
    if ((int)fn_isotp_rx_total_len(&rx) != len) return -56;
    if (fn_isotp_fc_tx_pending(&fc) != 0) return -57;
    *frames_out = frames;
    *fc_out = fc_sent;
    return len;
}

static int link_receive_wire(const uint8_t *wire, int wlen, int mode, int chunk,
                             int frame_len, uint8_t block_size, uint8_t stmin,
                             uint8_t pad, uint8_t *staging, int max,
                             uint16_t *flags_out, int *msgs_out,
                             int *frames_out, int *fc_out, int *ends_out) {
    F_Result_s_FramingStream_i32 fsr = fn_framing_stream_new(mode, 512);
    if (!fsr.ok) return -500 - (int)fsr.err;
    F_FramingStream fs = fsr.val;
    F_OtaUpdate up = fn_upd_new((uint32_t)max);
    uint8_t msg[512];
    int stored = 0;
    int msgs = 0;
    int frames = 0;
    int fc_sent = 0;
    int ends = 0;

    for (int off = 0; off < wlen; off += chunk) {
        int n = wlen - off;
        if (n > chunk) n = chunk;
        int f = 0, c = 0;
        int got = link_send_message(wire + off, n, frame_len, pad, block_size,
                                    stmin, msg, (int)sizeof(msg), &f, &c);
        if (got != n) return -600 + got;
        frames += f;
        fc_sent += c;
        msgs++;
        for (int i = 0; i < n; i++) {
            uint8_t dec = 0;
            F_Result_i32_i32 fr = fn_framing_stream_feed(&fs, msg[i], &dec);
            if (!fr.ok) return -700 - (int)fr.err;
            if (fr.val == 2) ends++;
            if (fr.val == 1) {
                int before = (int)fn_upd_phase(&up);
                F_Result_i32_i32 ur = fn_upd_feed(&up, dec);
                if (!ur.ok) return -800 - (int)ur.err;
                if (before == 1) {
                    if (stored >= max) return -801;
                    staging[stored++] = dec;
                }
            }
        }
    }
    if (fn_upd_phase(&up) != 2) return -802;
    *flags_out = fn_upd_flags(&up);
    *msgs_out = msgs;
    *frames_out = frames;
    *fc_out = fc_sent;
    *ends_out = ends;
    return stored;
}

int main(void) {
    uint8_t fw[FW_LEN];
    for (int i = 0; i < FW_LEN; i++) fw[i] = (uint8_t)((i * 17 + 3) & 255);
    uint32_t fwcrc = crc32(fw, FW_LEN);

    struct {
        const char *name;
        int mode;
        int chunk;
        int frame_len;
        uint8_t block_size;
        uint8_t stmin;
        uint8_t pad;
    } cases[2] = {
        { "classic_cobs", 0, 37, 8, 3, 5, 0xCC },
        { "fd_slip", 1, 80, 64, 2, 0xF2, 0xAA }
    };

    for (int ci = 0; ci < 2; ci++) {
        uint8_t policy[384];
        int polen = build_policy(policy, 2u, 2u, fw, FW_LEN);
        uint8_t wire[512];
        int wlen = build_package(cases[ci].mode, 2u, 2u, fw, FW_LEN,
                                 wire, (int)sizeof(wire));
        expect(wlen > 0, "build package");

        uint8_t staging[512];
        uint16_t flags = 0;
        int msgs = 0, frames = 0, fc_sent = 0, ends = 0;
        memset(staging, 0, sizeof(staging));
        int stored = link_receive_wire(wire, wlen, cases[ci].mode,
                                       cases[ci].chunk, cases[ci].frame_len,
                                       cases[ci].block_size, cases[ci].stmin,
                                       cases[ci].pad, staging,
                                       (int)sizeof(staging), &flags, &msgs,
                                       &frames, &fc_sent, &ends);
        expect(stored == polen, "link receive length");
        expect(stored == polen && memcmp(staging, policy, polen) == 0,
               "link receive bytes");
        expect(flags == PKG_FLAGS, "link package flags");

        F_OtaDevice dev;
        dev.hw_id = HW_ID;
        dev.current_version = 1u;
        dev.rollback_floor = 1u;
        dev.required_flags = (uint16_t)PKG_FLAGS;
        dev.forbidden_flags = 0;
        F_Result_s_OtaPolicyInfo_i32 pr =
            fn_ota_policy_check(sl(staging, stored), flags, dev);
        expect(pr.ok, "link policy accepted");
        int policy_ok = pr.ok && pr.val.hw_id == HW_ID &&
                        pr.val.version == 2u && pr.val.rollback_floor == 2u &&
                        pr.val.firmware.len == FW_LEN &&
                        memcmp(pr.val.firmware.data, fw, FW_LEN) == 0;
        expect(policy_ok, "link policy fields");

        F_Result_s_OtaAB_i32 abr = fn_ota_ab_new(0, 1u, 0u, 1, 1u);
        expect(abr.ok, "link ab new");
        F_OtaAB ab = abr.val;
        F_Result_i32_i32 ar = fn_ota_ab_begin(&ab);
        expect(ar.ok, "link ab begin");
        ar = fn_ota_ab_stage_ready(&ab, pr.val, (uint16_t)PKG_FLAGS,
                                   (uint32_t)FW_LEN, fwcrc);
        expect(ar.ok, "link ab stage");
        ar = fn_ota_ab_commit(&ab);
        int trial_ok = ar.ok && fn_ota_ab_active(&ab) == 1 &&
                       fn_ota_ab_state(&ab) == 3 &&
                       fn_ota_ab_active_version(&ab) == 2u &&
                       fn_ota_ab_rollback_floor(&ab) == 1u &&
                       fn_ota_ab_valid_mask(&ab) == 3;
        expect(trial_ok, "link ab trial");
        ar = fn_ota_ab_confirm(&ab);
        int confirm_ok = ar.ok && fn_ota_ab_active(&ab) == 1 &&
                         fn_ota_ab_state(&ab) == 0 &&
                         fn_ota_ab_active_version(&ab) == 2u &&
                         fn_ota_ab_rollback_floor(&ab) == 2u &&
                         fn_ota_ab_valid_mask(&ab) == 3;
        expect(confirm_ok, "link ab confirm");

        printf("%s ok=%d wire=%d msgs=%d frames=%d fc=%d stored=%d flags=%u "
               "ends=%d policy=%d trial=%d confirm=%d\n",
               cases[ci].name, stored == polen && policy_ok && trial_ok &&
               confirm_ok, wlen, msgs, frames, fc_sent, stored,
               (unsigned)flags, ends, policy_ok, trial_ok, confirm_ok);
    }

    printf("ota_isotp host checks=%d failures=%d\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
