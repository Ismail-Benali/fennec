#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "isotp.h"

void fennec_kernel_panic(const char *msg, int32_t line) {
    printf("PANIC line=%d msg=%s\n", (int)line, msg);
    exit(2);
}

static F_slice sl(void *p, int32_t n) {
    F_slice s;
    s.data = p;
    s.len = n;
    return s;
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

static void show8(const char *tag, const uint8_t *f) {
    printf("%s=", tag);
    for (int i = 0; i < 8; i++) printf("%02x", (unsigned)f[i]);
    printf("\n");
}

int main(void) {
    uint8_t frame[8];
    uint8_t fc[8];
    uint8_t out[256];

    uint8_t small[5] = { 0x11, 0x22, 0x33, 0x44, 0x55 };
    F_Result_s_IsotpTx_i32 tr = fn_isotp_tx_new(5, 0xCC);
    expect(tr.ok, "sf tx new");
    F_IsotpTx tx = tr.val;
    F_Result_i32_i32 r = fn_isotp_tx_next(&tx, sl(small, 5), sl(frame, 7));
    printf("tx_nospace ok=%d err=%d state=%d\n", (int)r.ok, (int)r.err,
           (int)fn_isotp_tx_state(&tx));
    expect(!r.ok && r.err == F_IsoTpError_NoSpace && fn_isotp_tx_state(&tx) == 0,
           "tx tiny output");
    r = fn_isotp_tx_next(&tx, sl(small, 5), sl(frame, 8));
    show8("sf_frame", frame);
    printf("sf_tx ok=%d val=%d state=%d offset=%u\n", (int)r.ok, (int)r.val,
           (int)fn_isotp_tx_state(&tx), (unsigned)fn_isotp_tx_offset(&tx));
    expect(r.ok && r.val == 2 && fn_isotp_tx_state(&tx) == 3 &&
           frame[0] == 0x05 && frame[5] == 0x55 && frame[6] == 0xCC &&
           frame[7] == 0xCC, "sf tx frame");
    F_Result_i32_i32 again = fn_isotp_tx_next(&tx, sl(small, 5), sl(frame, 8));
    printf("sf_tx_again ok=%d err=%d\n", (int)again.ok, (int)again.err);
    expect(!again.ok && again.err == F_IsoTpError_BadState, "sf tx done");
    expect(fn_isotp_tx_new(0, 0).err == F_IsoTpError_BadLength, "tx zero len");
    expect(fn_isotp_tx_new(4096, 0).err == F_IsoTpError_TooLarge, "tx too large");

    F_IsotpRx rx = fn_isotp_rx_new();
    memset(out, 0, sizeof(out));
    r = fn_isotp_rx_feed(&rx, sl(frame, 8), sl(out, sizeof(out)));
    printf("sf_rx ok=%d val=%d state=%d len=%u bytes=%02x,%02x,%02x,%02x,%02x\n",
           (int)r.ok, (int)r.val, (int)fn_isotp_rx_state(&rx),
           (unsigned)fn_isotp_rx_received(&rx), out[0], out[1], out[2], out[3], out[4]);
    expect(r.ok && r.val == 2 && fn_isotp_rx_state(&rx) == 2 &&
           fn_isotp_rx_total_len(&rx) == 5 &&
           memcmp(out, small, 5) == 0, "sf rx frame");
    r = fn_isotp_rx_feed(&rx, sl(frame, 8), sl(out, sizeof(out)));
    printf("sf_rx_again ok=%d err=%d\n", (int)r.ok, (int)r.err);
    expect(!r.ok && r.err == F_IsoTpError_BadState, "sf rx done");

    uint8_t zero_len[8] = { 0x00, 0, 0, 0, 0, 0, 0, 0 };
    uint8_t eight_len[8] = { 0x08, 0, 0, 0, 0, 0, 0, 0 };
    rx = fn_isotp_rx_new();
    r = fn_isotp_rx_feed(&rx, sl(zero_len, 8), sl(out, sizeof(out)));
    printf("sf_zero err=%d state=%d\n", (int)r.err, (int)fn_isotp_rx_state(&rx));
    expect(!r.ok && r.err == F_IsoTpError_BadLength && fn_isotp_rx_state(&rx) == 0,
           "sf zero rejected");
    r = fn_isotp_rx_feed(&rx, sl(eight_len, 8), sl(out, sizeof(out)));
    expect(!r.ok && r.err == F_IsoTpError_BadLength, "sf eight rejected");
    r = fn_isotp_rx_feed(&rx, sl(small, 8), sl(out, 4));
    printf("sf_nospace err=%d state=%d\n", (int)r.err, (int)fn_isotp_rx_state(&rx));
    expect(!r.ok && r.err == F_IsoTpError_NoSpace && fn_isotp_rx_state(&rx) == 0,
           "sf no space");
    r = fn_isotp_rx_feed(&rx, sl(small, 7), sl(out, sizeof(out)));
    printf("short_frame err=%d state=%d\n", (int)r.err, (int)fn_isotp_rx_state(&rx));
    expect(!r.ok && r.err == F_IsoTpError_BadFrame && fn_isotp_rx_state(&rx) == 0,
           "short frame rejected");

    uint8_t p27[27];
    for (int i = 0; i < 27; i++) p27[i] = (uint8_t)i;
    tr = fn_isotp_tx_new(27, 0xAA);
    expect(tr.ok, "multi tx new");
    tx = tr.val;
    r = fn_isotp_tx_next(&tx, sl(p27, 27), sl(frame, 8));
    show8("ff_frame", frame);
    printf("ff ok=%d val=%d state=%d offset=%u sn=%d\n", (int)r.ok, (int)r.val,
           (int)fn_isotp_tx_state(&tx), (unsigned)fn_isotp_tx_offset(&tx),
           (int)fn_isotp_tx_next_sn(&tx));
    expect(r.ok && r.val == 1 && frame[0] == 0x10 && frame[1] == 27 &&
           frame[2] == 0 && frame[7] == 5, "ff frame");
    r = fn_isotp_tx_next(&tx, sl(p27, 27), sl(frame, 8));
    printf("before_fc ok=%d err=%d\n", (int)r.ok, (int)r.err);
    expect(!r.ok && r.err == F_IsoTpError_WaitFlow, "wait flow");
    r = fn_isotp_fc_build(sl(fc, 8), 0, 2, 0x10, 0xCC);
    show8("fc_cts", fc);
    expect(r.ok && r.val == 8 && fc[0] == 0x30 && fc[1] == 2 && fc[2] == 0x10 &&
           fc[7] == 0xCC, "fc build cts");
    r = fn_isotp_tx_flow(&tx, sl(fc, 8));
    printf("flow_cts ok=%d val=%d state=%d bs=%u rem=%u stmin=%u\n",
           (int)r.ok, (int)r.val, (int)fn_isotp_tx_state(&tx),
           (unsigned)fn_isotp_tx_block_size(&tx),
           (unsigned)fn_isotp_tx_block_remaining(&tx),
           (unsigned)fn_isotp_tx_stmin(&tx));
    expect(r.ok && r.val == 1 && fn_isotp_tx_state(&tx) == 2 &&
           fn_isotp_tx_block_remaining(&tx) == 2, "flow cts");
    r = fn_isotp_tx_next(&tx, sl(p27, 27), sl(frame, 8));
    show8("cf1_frame", frame);
    printf("cf1 ok=%d val=%d state=%d offset=%u rem=%u\n", (int)r.ok, (int)r.val,
           (int)fn_isotp_tx_state(&tx), (unsigned)fn_isotp_tx_offset(&tx),
           (unsigned)fn_isotp_tx_block_remaining(&tx));
    expect(r.ok && r.val == 1 && frame[0] == 0x21 && frame[1] == 6 &&
           frame[7] == 12 && fn_isotp_tx_block_remaining(&tx) == 1, "cf1 frame");
    r = fn_isotp_tx_next(&tx, sl(p27, 27), sl(frame, 8));
    show8("cf2_frame", frame);
    printf("cf2 ok=%d val=%d state=%d offset=%u rem=%u\n", (int)r.ok, (int)r.val,
           (int)fn_isotp_tx_state(&tx), (unsigned)fn_isotp_tx_offset(&tx),
           (unsigned)fn_isotp_tx_block_remaining(&tx));
    expect(r.ok && r.val == 1 && frame[0] == 0x22 && frame[1] == 13 &&
           frame[7] == 19 && fn_isotp_tx_state(&tx) == 1 &&
           fn_isotp_tx_block_remaining(&tx) == 0, "cf2 block boundary");
    r = fn_isotp_tx_next(&tx, sl(p27, 27), sl(frame, 8));
    printf("block_wait ok=%d err=%d\n", (int)r.ok, (int)r.err);
    expect(!r.ok && r.err == F_IsoTpError_WaitFlow, "block wait");
    r = fn_isotp_fc_build(sl(fc, 8), 1, 0, 0, 0x55);
    show8("fc_wait", fc);
    r = fn_isotp_tx_flow(&tx, sl(fc, 8));
    printf("flow_wait ok=%d val=%d state=%d\n", (int)r.ok, (int)r.val,
           (int)fn_isotp_tx_state(&tx));
    expect(r.ok && r.val == 0 && fn_isotp_tx_state(&tx) == 1, "flow wait");
    r = fn_isotp_fc_build(sl(fc, 8), 0, 0, 0, 0);
    r = fn_isotp_tx_flow(&tx, sl(fc, 8));
    expect(r.ok && r.val == 1 && fn_isotp_tx_state(&tx) == 2, "flow cts unlimited");
    r = fn_isotp_tx_next(&tx, sl(p27, 27), sl(frame, 8));
    show8("cf3_frame", frame);
    printf("cf3 ok=%d val=%d state=%d offset=%u sn=%d\n", (int)r.ok, (int)r.val,
           (int)fn_isotp_tx_state(&tx), (unsigned)fn_isotp_tx_offset(&tx),
           (int)fn_isotp_tx_next_sn(&tx));
    expect(r.ok && r.val == 2 && frame[0] == 0x23 && frame[1] == 20 &&
           frame[7] == 0x1A && fn_isotp_tx_state(&tx) == 3, "cf3 completes");

    uint8_t p8[8] = { 0, 1, 2, 3, 4, 5, 6, 7 };
    tr = fn_isotp_tx_new(8, 0xEE);
    tx = tr.val;
    fn_isotp_tx_next(&tx, sl(p8, 8), sl(frame, 8));
    r = fn_isotp_tx_flow(&tx, sl(fc, 7));
    printf("bad_fc_len err=%d state=%d\n", (int)r.err, (int)fn_isotp_tx_state(&tx));
    expect(!r.ok && r.err == F_IsoTpError_BadFlow && fn_isotp_tx_state(&tx) == 4,
           "bad fc length");
    tx = tr.val;
    fn_isotp_tx_next(&tx, sl(p8, 8), sl(frame, 8));
    fn_isotp_fc_build(sl(fc, 8), 2, 0, 0, 0);
    r = fn_isotp_tx_flow(&tx, sl(fc, 8));
    printf("fc_overflow err=%d state=%d\n", (int)r.err, (int)fn_isotp_tx_state(&tx));
    expect(!r.ok && r.err == F_IsoTpError_FlowOverflow && fn_isotp_tx_state(&tx) == 4,
           "fc overflow");
    tx = tr.val;
    fn_isotp_tx_next(&tx, sl(p8, 8), sl(frame, 8));
    memset(fc, 0, 8);
    fc[0] = 0x33;
    r = fn_isotp_tx_flow(&tx, sl(fc, 8));
    printf("fc_bad_status err=%d state=%d\n", (int)r.err, (int)fn_isotp_tx_state(&tx));
    expect(!r.ok && r.err == F_IsoTpError_BadFlow && fn_isotp_tx_state(&tx) == 4,
           "fc bad status");
    tx = tr.val;
    r = fn_isotp_tx_flow(&tx, sl(fc, 8));
    printf("fc_early err=%d\n", (int)r.err);
    expect(!r.ok && r.err == F_IsoTpError_BadState, "fc before ff");
    r = fn_isotp_fc_build(sl(fc, 8), 3, 0, 0, 0);
    expect(!r.ok && r.err == F_IsoTpError_BadFlow, "fc build bad status");
    r = fn_isotp_fc_build(sl(fc, 7), 0, 0, 0, 0);
    expect(!r.ok && r.err == F_IsoTpError_NoSpace, "fc build space");

    uint8_t mf[4][8];
    tr = fn_isotp_tx_new(27, 0xAA);
    tx = tr.val;
    fn_isotp_tx_next(&tx, sl(p27, 27), sl(mf[0], 8));
    fn_isotp_fc_build(sl(fc, 8), 0, 0, 0, 0);
    fn_isotp_tx_flow(&tx, sl(fc, 8));
    for (int i = 1; i < 4; i++) {
        r = fn_isotp_tx_next(&tx, sl(p27, 27), sl(mf[i], 8));
        expect(r.ok && r.val == (i == 3 ? 2 : 1), "collect tx frame");
    }
    rx = fn_isotp_rx_new();
    memset(out, 0, sizeof(out));
    int events[4] = { 0 };
    int states[4] = { 0 };
    unsigned got[4] = { 0 };
    for (int i = 0; i < 4; i++) {
        r = fn_isotp_rx_feed(&rx, sl(mf[i], 8), sl(out, sizeof(out)));
        events[i] = r.ok ? (int)r.val : -((int)r.err + 1);
        states[i] = (int)fn_isotp_rx_state(&rx);
        got[i] = (unsigned)fn_isotp_rx_received(&rx);
    }
    printf("rx_multi ev=%d,%d,%d,%d st=%d,%d,%d,%d got=%u,%u,%u,%u match=%d\n",
           events[0], events[1], events[2], events[3],
           states[0], states[1], states[2], states[3],
           got[0], got[1], got[2], got[3],
           memcmp(out, p27, 27) == 0);
    expect(events[0] == 1 && events[1] == 1 && events[2] == 1 && events[3] == 2 &&
           got[0] == 6 && got[1] == 13 && got[2] == 20 && got[3] == 27 &&
           memcmp(out, p27, 27) == 0, "rx multi");

    rx = fn_isotp_rx_new();
    for (int i = 0; i < 13; i++) out[i] = 0;
    fn_isotp_rx_feed(&rx, sl(mf[0], 8), sl(out, sizeof(out)));
    r = fn_isotp_rx_feed(&rx, sl(mf[2], 8), sl(out, sizeof(out)));
    printf("rx_seq_err err=%d state=%d\n", (int)r.err, (int)fn_isotp_rx_state(&rx));
    expect(!r.ok && r.err == F_IsoTpError_SequenceError &&
           fn_isotp_rx_state(&rx) == 3, "rx sequence error");
    r = fn_isotp_rx_feed(&rx, sl(mf[1], 8), sl(out, sizeof(out)));
    expect(!r.ok && r.err == F_IsoTpError_BadState, "rx failed sticky");

    rx = fn_isotp_rx_new();
    fn_isotp_rx_feed(&rx, sl(mf[0], 8), sl(out, sizeof(out)));
    fn_isotp_fc_build(sl(fc, 8), 0, 0, 0, 0);
    r = fn_isotp_rx_feed(&rx, sl(fc, 8), sl(out, sizeof(out)));
    printf("rx_fc_unexpected err=%d state=%d\n", (int)r.err,
           (int)fn_isotp_rx_state(&rx));
    expect(!r.ok && r.err == F_IsoTpError_BadFrame && fn_isotp_rx_state(&rx) == 3,
           "rx fc unexpected");

    rx = fn_isotp_rx_new();
    fn_isotp_fc_build(sl(fc, 8), 0, 0, 0, 0);
    r = fn_isotp_rx_feed(&rx, sl(fc, 8), sl(out, sizeof(out)));
    expect(!r.ok && r.err == F_IsoTpError_BadFrame && fn_isotp_rx_state(&rx) == 0,
           "rx fc idle");
    r = fn_isotp_rx_feed(&rx, sl(mf[0], 8), sl(out, 10));
    printf("rx_nospace err=%d state=%d\n", (int)r.err, (int)fn_isotp_rx_state(&rx));
    expect(!r.ok && r.err == F_IsoTpError_NoSpace && fn_isotp_rx_state(&rx) == 0,
           "rx ff no space");
    uint8_t bad_ff0[8] = { 0x10, 0, 0, 0, 0, 0, 0, 0 };
    uint8_t bad_ff7[8] = { 0x10, 7, 0, 0, 0, 0, 0, 0 };
    r = fn_isotp_rx_feed(&rx, sl(bad_ff0, 8), sl(out, sizeof(out)));
    expect(!r.ok && r.err == F_IsoTpError_BadLength, "rx ff zero len");
    r = fn_isotp_rx_feed(&rx, sl(bad_ff7, 8), sl(out, sizeof(out)));
    expect(!r.ok && r.err == F_IsoTpError_BadLength, "rx ff short len");

    uint8_t big[128];
    for (int i = 0; i < 128; i++) big[i] = (uint8_t)(i * 7 + 3);
    tr = fn_isotp_tx_new(128, 0x55);
    tx = tr.val;
    rx = fn_isotp_rx_new();
    memset(out, 0, sizeof(out));
    int frames = 0, flows = 0, waits = 0, complete = 0, failed = 0;
    while (fn_isotp_tx_state(&tx) != 3 && !failed) {
        r = fn_isotp_tx_next(&tx, sl(big, 128), sl(frame, 8));
        if (r.ok) {
            frames++;
            F_Result_i32_i32 rr = fn_isotp_rx_feed(&rx, sl(frame, 8), sl(out, sizeof(out)));
            if (!rr.ok) failed = 1;
            if (rr.ok && rr.val == 2) complete = 1;
        } else if (r.err == F_IsoTpError_WaitFlow) {
            if (waits < 2) {
                fn_isotp_fc_build(sl(fc, 8), 1, 0, 0, 0);
                r = fn_isotp_tx_flow(&tx, sl(fc, 8));
                if (!r.ok) failed = 1;
                waits++;
            } else {
                fn_isotp_fc_build(sl(fc, 8), 0, 5, 0x20, 0x55);
                r = fn_isotp_tx_flow(&tx, sl(fc, 8));
                if (!r.ok) failed = 1;
                flows++;
            }
        } else {
            failed = 1;
        }
    }
    printf("wrap_roundtrip frames=%d flows=%d waits=%d complete=%d failed=%d "
           "match=%d txstate=%d rxstate=%d\n",
           frames, flows, waits, complete, failed,
           memcmp(out, big, 128) == 0, (int)fn_isotp_tx_state(&tx),
           (int)fn_isotp_rx_state(&rx));
    expect(!failed && frames == 19 && flows == 4 && waits == 2 && complete &&
           memcmp(out, big, 128) == 0 && fn_isotp_tx_state(&tx) == 3 &&
           fn_isotp_rx_state(&rx) == 2, "wrap roundtrip");

    printf("stmin_us z=%u ms1=%u ms127=%u us100=%u us900=%u r80=%u rff=%u\n",
           (unsigned)fn_isotp_stmin_us(0), (unsigned)fn_isotp_stmin_us(1),
           (unsigned)fn_isotp_stmin_us(127), (unsigned)fn_isotp_stmin_us(0xF1),
           (unsigned)fn_isotp_stmin_us(0xF9), (unsigned)fn_isotp_stmin_us(0x80),
           (unsigned)fn_isotp_stmin_us(0xFF));
    expect(fn_isotp_stmin_us(0) == 0u && fn_isotp_stmin_us(1) == 1000u &&
           fn_isotp_stmin_us(127) == 127000u && fn_isotp_stmin_us(0xF1) == 100u &&
           fn_isotp_stmin_us(0xF9) == 900u && fn_isotp_stmin_us(0x80) == 127000u &&
           fn_isotp_stmin_us(0xFF) == 127000u, "stmin conversion");
    expect(fn_isotp_tx_new_fd(10, 0, 10).err == F_IsoTpError_BadFrame,
           "fd invalid frame len");
    expect(fn_isotp_tx_new_fd(0, 0, 64).err == F_IsoTpError_BadLength,
           "fd zero length");

    uint8_t fd10[10];
    for (int i = 0; i < 10; i++) fd10[i] = (uint8_t)(0x30 + i);
    uint8_t f12[12];
    uint8_t f16[16];
    uint8_t f64[64];
    uint8_t outfd[4200];
    memset(f12, 0, sizeof(f12));
    tr = fn_isotp_tx_new_fd(10, 0xA5, 12);
    expect(tr.ok && fn_isotp_tx_frame_len(&tr.val) == 12, "fd tx new");
    tx = tr.val;
    r = fn_isotp_tx_next(&tx, sl(fd10, 10), sl(f12, 12));
    printf("fd_sf12 ok=%d val=%d b0=%02x b1=%02x d0=%02x d9=%02x state=%d\n",
           (int)r.ok, (int)r.val, f12[0], f12[1], f12[2], f12[11],
           (int)fn_isotp_tx_state(&tx));
    expect(r.ok && r.val == 2 && f12[0] == 0 && f12[1] == 10 &&
           f12[2] == 0x30 && f12[11] == 0x39 &&
           fn_isotp_tx_state(&tx) == 3, "fd sf12 tx");
    rx = fn_isotp_rx_new();
    memset(outfd, 0, sizeof(outfd));
    r = fn_isotp_rx_feed(&rx, sl(f12, 12), sl(outfd, sizeof(outfd)));
    printf("fd_sf12_rx ok=%d val=%d len=%u match=%d state=%d\n",
           (int)r.ok, (int)r.val, (unsigned)fn_isotp_rx_total_len(&rx),
           memcmp(outfd, fd10, 10) == 0, (int)fn_isotp_rx_state(&rx));
    expect(r.ok && r.val == 2 && fn_isotp_rx_total_len(&rx) == 10u &&
           memcmp(outfd, fd10, 10) == 0 && fn_isotp_rx_state(&rx) == 2,
           "fd sf12 rx");
    tx = fn_isotp_tx_new_fd(8, 0x77, 12).val;
    r = fn_isotp_tx_next(&tx, sl(fd10, 8), sl(f12, 12));
    expect(r.ok && r.val == 2 && f12[0] == 0 && f12[1] == 8 &&
           f12[10] == 0x77 && f12[11] == 0x77, "fd sf8 padding");
    tx = fn_isotp_tx_new_fd(7, 0xA6, 12).val;
    r = fn_isotp_tx_next(&tx, sl(fd10, 7), sl(f12, 12));
    expect(r.ok && r.val == 2 && f12[0] == 7 && f12[7] == fd10[6] &&
           f12[8] == 0xA6 && f12[11] == 0xA6, "fd sf nibble");
    expect(!fn_isotp_tx_next(&tx, sl(fd10, 7), sl(f12, 8)).ok, "fd done");

    uint8_t fd40[40];
    for (int i = 0; i < 40; i++) fd40[i] = (uint8_t)(i + 0x40);
    tr = fn_isotp_tx_new_fd(40, 0x5A, 16);
    tx = tr.val;
    rx = fn_isotp_rx_new();
    memset(outfd, 0, sizeof(outfd));
    r = fn_isotp_tx_next(&tx, sl(fd40, 40), sl(f16, 16));
    printf("fd_ff16 ok=%d val=%d b0=%02x b1=%02x d0=%02x d13=%02x state=%d\n",
           (int)r.ok, (int)r.val, f16[0], f16[1], f16[2], f16[15],
           (int)fn_isotp_tx_state(&tx));
    expect(r.ok && r.val == 1 && f16[0] == 0x10 && f16[1] == 40 &&
           f16[2] == 0x40 && f16[15] == 0x4D &&
           fn_isotp_tx_state(&tx) == 1, "fd ff16 tx");
    r = fn_isotp_rx_feed(&rx, sl(f16, 16), sl(outfd, sizeof(outfd)));
    expect(r.ok && r.val == 1 && fn_isotp_rx_total_len(&rx) == 40u &&
           fn_isotp_rx_received(&rx) == 14u &&
           fn_isotp_rx_state(&rx) == 1, "fd ff16 rx");
    fn_isotp_fc_build(sl(fc, 8), 0, 0, 0x7F, 0);
    r = fn_isotp_tx_flow(&tx, sl(fc, 8));
    expect(r.ok && fn_isotp_tx_stmin_us(&tx) == 127000u, "fd flow stmin");
    r = fn_isotp_tx_next(&tx, sl(fd40, 40), sl(f16, 16));
    expect(r.ok && r.val == 1 && f16[0] == 0x21 && f16[1] == 0x4E &&
           f16[15] == 0x5C && fn_isotp_tx_state(&tx) == 2, "fd cf1 tx");
    r = fn_isotp_rx_feed(&rx, sl(f16, 16), sl(outfd, sizeof(outfd)));
    expect(r.ok && r.val == 1 && fn_isotp_rx_received(&rx) == 29u,
           "fd cf1 rx");
    r = fn_isotp_tx_next(&tx, sl(fd40, 40), sl(f16, 16));
    expect(r.ok && r.val == 2 && f16[0] == 0x22 && f16[1] == 0x5D &&
           f16[11] == 0x67 && f16[12] == 0x5A &&
           f16[15] == 0x5A && fn_isotp_tx_state(&tx) == 3, "fd cf2 tx");
    r = fn_isotp_rx_feed(&rx, sl(f16, 16), sl(outfd, sizeof(outfd)));
    printf("fd40 ok=%d val=%d rxstate=%d match=%d\n", (int)r.ok, (int)r.val,
           (int)fn_isotp_rx_state(&rx), memcmp(outfd, fd40, 40) == 0);
    expect(r.ok && r.val == 2 && fn_isotp_rx_state(&rx) == 2 &&
           memcmp(outfd, fd40, 40) == 0, "fd40 roundtrip");

    rx = fn_isotp_rx_new();
    memset(f64, 0, sizeof(f64));
    f64[0] = 0x10;
    f64[1] = 8;
    r = fn_isotp_rx_feed(&rx, sl(f64, 64), sl(outfd, sizeof(outfd)));
    printf("fd_ff_over_sf err=%d state=%d\n", (int)r.err,
           (int)fn_isotp_rx_state(&rx));
    expect(!r.ok && r.err == F_IsoTpError_BadLength &&
           fn_isotp_rx_state(&rx) == 0, "fd ff must not fit sf");
    memset(f64, 0, sizeof(f64));
    f64[0] = 0x10;
    f64[4] = 0x0F;
    f64[5] = 0xFF;
    r = fn_isotp_rx_feed(&rx, sl(f64, 64), sl(outfd, sizeof(outfd)));
    expect(!r.ok && r.err == F_IsoTpError_BadLength &&
           fn_isotp_rx_state(&rx) == 0, "fd 32bit ff small length");
    memset(f12, 0, sizeof(f12));
    f12[0] = 0;
    f12[1] = 10;
    r = fn_isotp_rx_feed(&rx, sl(f12, 8), sl(outfd, sizeof(outfd)));
    expect(!r.ok && r.err == F_IsoTpError_BadLength &&
           fn_isotp_rx_state(&rx) == 0, "fd escaped sf too small frame");
    rx = fn_isotp_rx_new();
    memset(f12, 0, sizeof(f12));
    f12[0] = 0x21;
    r = fn_isotp_rx_feed(&rx, sl(f12, 12), sl(outfd, sizeof(outfd)));
    expect(!r.ok && r.err == F_IsoTpError_BadFrame &&
           fn_isotp_rx_state(&rx) == 0, "fd idle cf");
    tr = fn_isotp_tx_new_fd(10, 0, 12);
    expect(tr.ok, "fd nospace tx");
    r = fn_isotp_tx_next(&tr.val, sl(fd10, 10), sl(f12, 8));
    expect(!r.ok && r.err == F_IsoTpError_NoSpace, "fd tx short output");

    uint8_t fd_big[4100];
    for (int i = 0; i < 4100; i++) fd_big[i] = (uint8_t)(i * 11 + 5);
    tr = fn_isotp_tx_new_fd(4100, 0x3C, 64);
    expect(tr.ok, "fd big tx new");
    tx = tr.val;
    rx = fn_isotp_rx_new();
    memset(outfd, 0, sizeof(outfd));
    r = fn_isotp_tx_next(&tx, sl(fd_big, 4100), sl(f64, 64));
    printf("fd_ff32 ok=%d val=%d hdr=%02x%02x%02x%02x%02x%02x d0=%02x d57=%02x\n",
           (int)r.ok, (int)r.val, f64[0], f64[1], f64[2], f64[3], f64[4],
           f64[5], f64[6], f64[63]);
    expect(r.ok && r.val == 1 && f64[0] == 0x10 && f64[1] == 0 &&
           f64[2] == 0 && f64[3] == 0 && f64[4] == 0x10 &&
           f64[5] == 0x04 && f64[6] == fd_big[0] &&
           f64[63] == fd_big[57], "fd 32bit ff header");
    r = fn_isotp_rx_feed(&rx, sl(f64, 64), sl(outfd, sizeof(outfd)));
    expect(r.ok && r.val == 1 && fn_isotp_rx_total_len(&rx) == 4100u &&
           fn_isotp_rx_received(&rx) == 58u &&
           fn_isotp_rx_state(&rx) == 1, "fd 32bit ff rx");
    fn_isotp_fc_build(sl(fc, 8), 0, 0, 0, 0);
    r = fn_isotp_tx_flow(&tx, sl(fc, 8));
    expect(r.ok, "fd big flow");
    int big_frames = 1;
    int big_failed = 0;
    int big_events = 0;
    while (fn_isotp_tx_state(&tx) != 3 && big_frames < 200) {
        r = fn_isotp_tx_next(&tx, sl(fd_big, 4100), sl(f64, 64));
        if (!r.ok) {
            big_failed = 1;
            break;
        }
        F_Result_i32_i32 rr = fn_isotp_rx_feed(&rx, sl(f64, 64),
                                               sl(outfd, sizeof(outfd)));
        if (!rr.ok) {
            big_failed = 1;
            break;
        }
        if (rr.val == 2) big_events++;
        big_frames++;
    }
    printf("fd_big frames=%d ok=%d events=%d txstate=%d rxstate=%d total=%u "
           "match=%d\n", big_frames, !big_failed, big_events,
           (int)fn_isotp_tx_state(&tx), (int)fn_isotp_rx_state(&rx),
           (unsigned)fn_isotp_rx_total_len(&rx), memcmp(outfd, fd_big, 4100) == 0);
    expect(!big_failed && big_frames == 66 && big_events == 1 &&
           fn_isotp_tx_state(&tx) == 3 && fn_isotp_rx_state(&rx) == 2 &&
           fn_isotp_rx_total_len(&rx) == 4100u &&
           memcmp(outfd, fd_big, 4100) == 0, "fd 4100 roundtrip");

    F_IsotpFcTx ft = fn_isotp_fc_tx_new(2, 0xF3);
    uint8_t fcout[8];
    F_Result_i32_i32 fr = fn_isotp_fc_tx_take(&ft, sl(fcout, 8), 0x55);
    expect(fr.ok && fr.val == 0 && fn_isotp_fc_tx_pending(&ft) == 0,
           "fc tx idle");
    fn_isotp_fc_tx_on_ff(&ft);
    expect(fn_isotp_fc_tx_pending(&ft) == 1 &&
           fn_isotp_fc_tx_block_remaining(&ft) == 2 &&
           fn_isotp_fc_tx_stmin_us(&ft) == 300, "fc tx on ff");
    fr = fn_isotp_fc_tx_take(&ft, sl(fcout, 4), 0x55);
    expect(!fr.ok && fr.err == F_IsoTpError_NoSpace &&
           fn_isotp_fc_tx_pending(&ft) == 1, "fc tx short output");
    fr = fn_isotp_fc_tx_take(&ft, sl(fcout, 8), 0x55);
    printf("fc_tx first ok=%d val=%d frame=%02x%02x%02x%02x pending=%d sent=%u\n",
           (int)fr.ok, (int)fr.val, fcout[0], fcout[1], fcout[2], fcout[3],
           (int)fn_isotp_fc_tx_pending(&ft),
           (unsigned)fn_isotp_fc_tx_sent(&ft));
    expect(fr.ok && fr.val == 1 && fcout[0] == 0x30 && fcout[1] == 2 &&
           fcout[2] == 0xF3 && fcout[3] == 0x55 &&
           fn_isotp_fc_tx_pending(&ft) == 0 &&
           fn_isotp_fc_tx_sent(&ft) == 1, "fc tx cts");
    fn_isotp_fc_tx_on_cf(&ft, 0);
    expect(fn_isotp_fc_tx_pending(&ft) == 0 &&
           fn_isotp_fc_tx_block_remaining(&ft) == 1, "fc tx cf one");
    fn_isotp_fc_tx_on_cf(&ft, 0);
    expect(fn_isotp_fc_tx_pending(&ft) == 1 &&
           fn_isotp_fc_tx_block_remaining(&ft) == 2, "fc tx block end");
    fr = fn_isotp_fc_tx_take(&ft, sl(fcout, 8), 0x00);
    expect(fr.ok && fr.val == 1 && fn_isotp_fc_tx_sent(&ft) == 2,
           "fc tx second cts");
    fn_isotp_fc_tx_on_cf(&ft, 1);
    expect(fn_isotp_fc_tx_pending(&ft) == 0 &&
           fn_isotp_fc_tx_block_remaining(&ft) == 0, "fc tx complete");

    ft = fn_isotp_fc_tx_new(0, 0);
    fn_isotp_fc_tx_on_ff(&ft);
    fr = fn_isotp_fc_tx_take(&ft, sl(fcout, 8), 0x00);
    fn_isotp_fc_tx_on_cf(&ft, 0);
    expect(fr.ok && fr.val == 1 &&
           fn_isotp_fc_tx_pending(&ft) == 0, "fc tx no block");

    fr = fn_isotp_fc_tx_wait(sl(fcout, 4), 0x00);
    expect(!fr.ok && fr.err == F_IsoTpError_NoSpace, "fc wait short");
    fr = fn_isotp_fc_tx_wait(sl(fcout, 8), 0x00);
    expect(fr.ok && fr.val == 1 && fcout[0] == 0x31, "fc wait");

    ft = fn_isotp_fc_tx_new(4, 0x10);
    fn_isotp_fc_tx_on_ff(&ft);
    fr = fn_isotp_fc_tx_overflow(&ft, sl(fcout, 8), 0x00);
    expect(fr.ok && fr.val == 1 && fcout[0] == 0x32 &&
           fn_isotp_fc_tx_pending(&ft) == 0 &&
           fn_isotp_fc_tx_block_remaining(&ft) == 0, "fc overflow");

    printf("isotp host checks=%d failures=%d\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
