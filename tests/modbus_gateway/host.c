#include <stdio.h>
#include <stdint.h>
#include "gateway.h"

static F_slice sl(void *p, int32_t n) {
    F_slice s;
    s.data = p;
    s.len = n;
    return s;
}

static void show(const char *label, const uint8_t *p, int n) {
    printf("%s=", label);
    for (int i = 0; i < n; i++) printf("%02X", (unsigned)p[i]);
    printf("\n");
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

static int feed(F_Gateway *g, const uint8_t *p, int n, int *err) {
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
    uint8_t buf[260];
    uint8_t rtu[260];
    F_Result_i32_i32 r;
    int err = 0;

    int cfg_ok = (int)fn_gw_config_ok(1, 5, 100, 8, 2);
    int cfg_bad = (int)(fn_gw_config_ok(1, 0, 100, 8, 2) ||
                        fn_gw_config_ok(1, 5, 65530, 8, 2) ||
                        fn_gw_config_ok(1, 5, 100, 0, 2));
    printf("config ok=%d bad_ok=%d\n", cfg_ok, cfg_bad);

    F_Gateway g = fn_gw_new(1, 5, 100, 8, 2);

    uint8_t read_req[12] = { 0x10, 0x01, 0x00, 0x00, 0x00, 0x06,
                             0x01, 0x03, 0x00, 0x64, 0x00, 0x02 };
    int st = 0;
    for (int i = 0; i < 11; i++) {
        r = fn_gw_feed_tcp(&g, read_req[i]);
        if (!r.ok) err = (int)r.err;
        else st = (int)r.val;
    }
    r = fn_gw_feed_tcp(&g, read_req[11]);
    if (r.ok) st = (int)r.val;
    printf("read status=%d busy=%d\n", st, (int)fn_gw_busy(&g));

    r = fn_gw_take_serial(&g, sl(buf, 260));
    printf("serial ok=%d len=%d ", (int)r.ok, (int)r.val);
    if (r.ok) show("bytes", buf, (int)r.val);

    r = fn_gw_feed_tcp(&g, 0x00);
    printf("busy_feed ok=%d err=%d\n", (int)r.ok, (int)r.err);

    uint8_t payload[5] = { 0x04, 0x12, 0x34, 0x56, 0x78 };
    int rlen = make_rtu(rtu, 5, 3, payload, 5);
    r = fn_gw_on_rtu_response(&g, sl(rtu, rlen));
    printf("rtu_response status=%d busy=%d\n", (int)r.val, (int)fn_gw_busy(&g));
    r = fn_gw_feed_tcp(&g, 0x00);
    printf("pending_feed ok=%d err=%d\n", (int)r.ok, (int)r.err);
    r = fn_gw_take_tcp(&g, sl(buf, 260));
    printf("tcp_response ok=%d len=%d ", (int)r.ok, (int)r.val);
    if (r.ok) show("bytes", buf, (int)r.val);
    r = fn_gw_take_tcp(&g, sl(buf, 260));
    printf("tcp_empty ok=%d err=%d\n", (int)r.ok, (int)r.err);

    st = feed(&g, read_req, 12, &err);
    printf("duplicate_read status=%d busy=%d\n", st, (int)fn_gw_busy(&g));
    r = fn_gw_take_serial(&g, sl(buf, 260));
    printf("duplicate_read_serial ok=%d err=%d\n", (int)r.ok, (int)r.err);
    r = fn_gw_take_tcp(&g, sl(buf, 260));
    if (r.ok) show("duplicate_read_tcp", buf, (int)r.val);

    uint8_t map_guard[12] = { 0x10, 0x02, 0x00, 0x00, 0x00, 0x06,
                              0x01, 0x06, 0x00, 0xC8, 0xAB, 0xCD };
    st = feed(&g, map_guard, 12, &err);
    printf("map_guard status=%d busy=%d\n", st, (int)fn_gw_busy(&g));
    r = fn_gw_take_tcp(&g, sl(buf, 260));
    if (r.ok) show("map_guard_tcp", buf, (int)r.val);

    uint8_t unsupported[12] = { 0x10, 0x03, 0x00, 0x00, 0x00, 0x06,
                                0x01, 0x01, 0x00, 0x64, 0x00, 0x01 };
    st = feed(&g, unsupported, 12, &err);
    printf("unsupported status=%d busy=%d\n", st, (int)fn_gw_busy(&g));
    r = fn_gw_take_tcp(&g, sl(buf, 260));
    if (r.ok) show("unsupported_tcp", buf, (int)r.val);

    uint8_t write_req[12] = { 0x10, 0x04, 0x00, 0x00, 0x00, 0x06,
                              0x01, 0x06, 0x00, 0x64, 0xAB, 0xCD };
    st = feed(&g, write_req, 12, &err);
    printf("write_single status=%d busy=%d\n", st, (int)fn_gw_busy(&g));
    r = fn_gw_take_serial(&g, sl(buf, 260));
    int req_len = (int)r.val;
    if (r.ok) show("write_single_serial", buf, (int)r.val);
    r = fn_gw_on_rtu_response(&g, sl(buf, req_len));
    printf("write_single_echo status=%d busy=%d\n", (int)r.val, (int)fn_gw_busy(&g));
    r = fn_gw_take_tcp(&g, sl(buf, 260));
    if (r.ok) show("write_single_tcp", buf, (int)r.val);

    st = feed(&g, write_req, 12, &err);
    printf("duplicate_write status=%d busy=%d\n", st, (int)fn_gw_busy(&g));
    r = fn_gw_take_serial(&g, sl(buf, 260));
    printf("duplicate_write_serial ok=%d err=%d\n", (int)r.ok, (int)r.err);
    r = fn_gw_take_tcp(&g, sl(buf, 260));
    if (r.ok) show("duplicate_write_tcp", buf, (int)r.val);
    fn_gw_reset(&g);
    st = feed(&g, write_req, 12, &err);
    printf("cache_reset status=%d busy=%d\n", st, (int)fn_gw_busy(&g));
    fn_gw_reset(&g);

    uint8_t write_multi[17] = { 0x20, 0x01, 0x00, 0x00, 0x00, 0x0B,
                                0x01, 0x10, 0x00, 0x64, 0x00, 0x02, 0x04,
                                0x11, 0x11, 0x22, 0x22 };
    st = feed(&g, write_multi, 17, &err);
    printf("write_multi status=%d busy=%d\n", st, (int)fn_gw_busy(&g));
    r = fn_gw_take_serial(&g, sl(buf, 260));
    if (r.ok) show("write_multi_serial", buf, (int)r.val);
    uint8_t wm_echo[4] = { 0x00, 0x64, 0x00, 0x02 };
    rlen = make_rtu(rtu, 5, 16, wm_echo, 4);
    r = fn_gw_on_rtu_response(&g, sl(rtu, rlen));
    printf("write_multi_echo status=%d busy=%d\n", (int)r.val, (int)fn_gw_busy(&g));
    r = fn_gw_take_tcp(&g, sl(buf, 260));
    if (r.ok) show("write_multi_tcp", buf, (int)r.val);

    uint8_t timeout_req[12] = { 0x30, 0x01, 0x00, 0x00, 0x00, 0x06,
                                0x01, 0x04, 0x00, 0x66, 0x00, 0x02 };
    st = feed(&g, timeout_req, 12, &err);
    printf("timeout_start status=%d busy=%d\n", st, (int)fn_gw_busy(&g));
    r = fn_gw_on_timeout(&g);
    printf("timeout1 status=%d retries=%d\n", (int)r.val, (int)fn_gw_retries(&g));
    r = fn_gw_on_timeout(&g);
    printf("timeout2 status=%d retries=%d\n", (int)r.val, (int)fn_gw_retries(&g));
    r = fn_gw_on_timeout(&g);
    printf("timeout3 status=%d busy=%d\n", (int)r.val, (int)fn_gw_busy(&g));
    r = fn_gw_take_tcp(&g, sl(buf, 260));
    if (r.ok) show("timeout_tcp", buf, (int)r.val);

    st = feed(&g, timeout_req, 12, &err);
    printf("duplicate_timeout status=%d busy=%d\n", st, (int)fn_gw_busy(&g));
    r = fn_gw_take_serial(&g, sl(buf, 260));
    printf("duplicate_timeout_serial ok=%d err=%d\n", (int)r.ok, (int)r.err);
    r = fn_gw_take_tcp(&g, sl(buf, 260));
    if (r.ok) show("duplicate_timeout_tcp", buf, (int)r.val);

    uint8_t noise_req[12] = { 0x40, 0x01, 0x00, 0x00, 0x00, 0x06,
                              0x01, 0x03, 0x00, 0x6B, 0x00, 0x01 };
    st = feed(&g, noise_req, 12, &err);
    printf("noise_start status=%d\n", st);
    uint8_t noise_payload[3] = { 0x02, 0xAA, 0xBB };
    rlen = make_rtu(rtu, 5, 3, noise_payload, 3);
    rtu[rlen - 1] ^= 0xFF;
    r = fn_gw_on_rtu_response(&g, sl(rtu, rlen));
    printf("noise_rejected ok=%d err=%d busy=%d\n",
           (int)r.ok, (int)r.err, (int)fn_gw_busy(&g));
    rlen = make_rtu(rtu, 5, 3, noise_payload, 3);
    r = fn_gw_on_rtu_response(&g, sl(rtu, rlen));
    printf("noise_recovered ok=%d status=%d busy=%d\n",
           (int)r.ok, (int)r.val, (int)fn_gw_busy(&g));
    r = fn_gw_take_tcp(&g, sl(buf, 260));
    if (r.ok) show("noise_tcp", buf, (int)r.val);

    uint8_t bad_header[6] = { 0x50, 0x01, 0x00, 0x01, 0x00, 0x06 };
    st = feed(&g, bad_header, 6, &err);
    printf("bad_header status=%d err=%d busy=%d\n", st, err, (int)fn_gw_busy(&g));

    uint8_t wrong_unit[12] = { 0x60, 0x01, 0x00, 0x00, 0x00, 0x06,
                               0x09, 0x03, 0x00, 0x64, 0x00, 0x01 };
    st = feed(&g, wrong_unit, 12, &err);
    printf("wrong_unit status=%d busy=%d\n", st, (int)fn_gw_busy(&g));
    r = fn_gw_take_tcp(&g, sl(buf, 260));
    if (r.ok) show("wrong_unit_tcp", buf, (int)r.val);

    uint8_t partial[8] = { 0x80, 0x01, 0x00, 0x00, 0x00, 0x06, 0x01, 0x03 };
    st = feed(&g, partial, 8, &err);
    printf("partial_feed status=%d pending=%d busy=%d\n",
           st, (int)fn_gw_stream_pending(&g), (int)fn_gw_busy(&g));
    fn_gw_reset(&g);
    printf("partial_reset pending=%d busy=%d\n",
           (int)fn_gw_stream_pending(&g), (int)fn_gw_busy(&g));

    uint8_t reset_req[12] = { 0x70, 0x01, 0x00, 0x00, 0x00, 0x06,
                              0x01, 0x03, 0x00, 0x64, 0x00, 0x01 };
    st = feed(&g, reset_req, 12, &err);
    printf("reset_start status=%d busy=%d\n", st, (int)fn_gw_busy(&g));
    fn_gw_reset(&g);
    r = fn_gw_take_serial(&g, sl(buf, 260));
    printf("reset_done busy=%d take_serial_ok=%d err=%d\n",
           (int)fn_gw_busy(&g), (int)r.ok, (int)r.err);
    st = feed(&g, reset_req, 12, &err);
    r = fn_gw_take_serial(&g, sl(buf, 260));
    printf("reset_recovered status=%d serial_ok=%d len=%d\n",
           st, (int)r.ok, (int)r.val);
    fn_gw_reset(&g);

    return 0;
}
