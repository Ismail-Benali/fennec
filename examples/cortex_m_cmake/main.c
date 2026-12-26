#include <stddef.h>
#include <stdint.h>
#include "bsp.h"
#include "gateway.h"
#include "updater.h"
#include "uart_link.h"

int main(void);
int memcmp(const void *a, const void *b, size_t n);

static F_slice sl(void *p, int32_t n) {
    F_slice s;
    s.data = p;
    s.len = n;
    return s;
}

static void put_u32(uint32_t v) {
    char tmp[12];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v != 0u && n < 12);
    while (n > 0) bsp_putc(tmp[--n]);
}

static void put_i32(int32_t v) {
    if (v < 0) {
        bsp_putc('-');
        put_u32((uint32_t)(-(v + 1)) + 1u);
    } else {
        put_u32((uint32_t)v);
    }
}

static void put_hex(const uint8_t *p, int32_t n) {
    static const char digits[] = "0123456789ABCDEF";
    for (int32_t i = 0; i < n; i++) {
        bsp_putc(digits[(p[i] >> 4) & 15]);
        bsp_putc(digits[p[i] & 15]);
    }
}

static void log_frame(const char *tag, const uint8_t *data, int32_t len) {
    bsp_puts(tag);
    bsp_puts(" len=");
    put_i32(len);
    bsp_puts(" hex=");
    put_hex(data, len);
    bsp_puts("\n");
}

static int32_t feed_tcp(F_Gateway *g, const uint8_t *p, int32_t n, int32_t *err) {
    int32_t last = -1;
    *err = 0;
    for (int32_t i = 0; i < n; i++) {
        F_Result_i32_i32 r = fn_gw_feed_tcp(g, p[i]);
        if (!r.ok) {
            *err = r.err;
            return -1;
        }
        last = r.val;
    }
    return last;
}

int main(void) {
    uint8_t buf[128];
    uint8_t peer[128];
    uint8_t rtu_resp[64];
    static const uint8_t read_req[12] = {
        0x10, 0x01, 0x00, 0x00, 0x00, 0x06,
        0x01, 0x03, 0x00, 0x64, 0x00, 0x02
    };
    static const uint8_t read_payload[5] = { 0x04, 0x12, 0x34, 0x56, 0x78 };
    static const uint8_t fw_payload[14] = {
        0x01, 0x00, 0x02, 0x00, 0x34, 0x12,
        0x02, 0x00, 0x04, 0x00, 0x78, 0x56, 0x34, 0x12
    };

    uart_link_init();
    bsp_puts("cmake_cortex_app uart gateway+ota\n");

    F_Gateway g = fn_gw_new(1, 5, 100, 8, 2);
    bsp_puts("gateway config=");
    put_i32(fn_gw_config_ok(1, 5, 100, 8, 2) ? 1 : 0);
    bsp_puts("\n");

    int32_t err = 0;
    int32_t st = feed_tcp(&g, read_req, 12, &err);
    bsp_puts("gateway tcp status=");
    put_i32(st);
    bsp_puts(" err=");
    put_i32(err);
    bsp_puts(" busy=");
    put_i32(fn_gw_busy(&g) ? 1 : 0);
    bsp_puts("\n");

    F_Result_i32_i32 sr = fn_gw_take_serial(&g, sl(buf, (int32_t)sizeof buf));
    if (!sr.ok) {
        bsp_puts("gateway serial failed err=");
        put_i32(sr.err);
        bsp_puts("\n");
        return 2;
    }
    log_frame("uart tx rtu", buf, sr.val);
    int32_t sent = uart_link_send(buf, sr.val);
    int32_t got = uart_link_peer_receive(peer, (int32_t)sizeof peer);
    int32_t rtu_match = sent == got && got == sr.val && memcmp(buf, peer, (size_t)got) == 0;
    bsp_puts("uart peer rtu sent=");
    put_i32(sent);
    bsp_puts(" got=");
    put_i32(got);
    bsp_puts(" match=");
    put_i32(rtu_match);
    bsp_puts("\n");

    F_Result_i32_i32 br = fn_modbus_rtu_build(
        5, 3, sl((void *)read_payload, 5), sl(rtu_resp, (int32_t)sizeof rtu_resp));
    if (!br.ok) {
        bsp_puts("modbus response build failed err=");
        put_i32(br.err);
        bsp_puts("\n");
        return 3;
    }
    (void)uart_link_peer_send(rtu_resp, br.val);
    int32_t app_rx = uart_link_receive(peer, (int32_t)sizeof peer);
    log_frame("uart rx rtu_resp", peer, app_rx);
    F_Result_i32_i32 rr = fn_gw_on_rtu_response(&g, sl(peer, app_rx));
    if (!rr.ok) {
        bsp_puts("gateway response failed err=");
        put_i32(rr.err);
        bsp_puts("\n");
        return 4;
    }
    bsp_puts("gateway response status=");
    put_i32(rr.val);
    bsp_puts(" busy=");
    put_i32(fn_gw_busy(&g) ? 1 : 0);
    bsp_puts("\n");

    F_Result_i32_i32 tr = fn_gw_take_tcp(&g, sl(peer, (int32_t)sizeof peer));
    if (!tr.ok) {
        bsp_puts("gateway tcp reply failed err=");
        put_i32(tr.err);
        bsp_puts("\n");
        return 5;
    }
    log_frame("gateway tcp reply", peer, tr.val);
    bsp_puts("uart link tx=");
    put_i32(uart_link_tx_bytes());
    bsp_puts(" rx=");
    put_i32(uart_link_rx_bytes());
    bsp_puts("\n");

    uint32_t crc = fn_ota_crc32(sl((void *)fw_payload, 14));
    F_Result_i32_i32 ob = fn_ota_build(
        1, 7, sl((void *)fw_payload, 14), sl(buf, (int32_t)sizeof buf));
    if (!ob.ok) {
        bsp_puts("ota build failed err=");
        put_i32(ob.err);
        bsp_puts("\n");
        return 6;
    }
    bsp_puts("ota build len=");
    put_i32(ob.val);
    bsp_puts(" crc=");
    put_u32(crc);
    bsp_puts("\n");

    F_OtaUpdate u = fn_upd_new(64);
    int32_t chunks = 0;
    int32_t off = 0;
    while (off < ob.val) {
        int32_t chunk = ob.val - off;
        if (chunk > 8) chunk = 8;
        uart_link_peer_send(buf + off, chunk);
        chunks++;
        off += chunk;
    }
    int32_t got_bytes = 0;
    int32_t stored_len = 0;
    int32_t stored_match = 1;
    int32_t feed_ok = 1;
    uint8_t stored[64];
    uint8_t byte = 0;
    while (uart_link_receive(&byte, 1) == 1) {
        got_bytes++;
        int32_t before = fn_upd_phase(&u);
        F_Result_i32_i32 ur = fn_upd_feed(&u, byte);
        if (!ur.ok) {
            feed_ok = 0;
            break;
        }
        if (before == 1) {
            uint32_t rec = fn_upd_received(&u);
            int32_t payload_off = (int32_t)(rec - 1u);
            if (payload_off != stored_len || stored_len >= (int32_t)sizeof stored) {
                stored_match = 0;
                break;
            }
            stored[stored_len++] = byte;
        }
    }
    if (stored_len != 14 || memcmp(stored, fw_payload, 14) != 0) stored_match = 0;
    bsp_puts("ota uart chunks=");
    put_i32(chunks);
    bsp_puts(" bytes=");
    put_i32(got_bytes);
    bsp_puts(" feed=");
    put_i32(feed_ok);
    bsp_puts(" phase=");
    put_i32(fn_upd_phase(&u));
    bsp_puts(" received=");
    put_u32(fn_upd_received(&u));
    bsp_puts(" stored=");
    put_i32(stored_len);
    bsp_puts(" payload_match=");
    put_i32(stored_match);
    bsp_puts(" crc_match=");
    put_i32(fn_upd_crc(&u) == crc ? 1 : 0);
    bsp_puts("\n");

    F_Result_s_OtaManifest_i32 parsed = fn_ota_parse(sl(buf, ob.val));
    int32_t entries = -1;
    if (parsed.ok) {
        F_Result_i32_i32 validated = fn_ota_validate(parsed.val.payload);
        if (validated.ok) entries = validated.val;
    }
    bsp_puts("ota manifest ok=");
    put_i32(parsed.ok ? 1 : 0);
    bsp_puts(" entries=");
    put_i32(entries);
    bsp_puts("\n");

    uint8_t ack[4] = {
        (uint8_t)(fn_upd_phase(&u) & 255),
        (uint8_t)(fn_upd_received(&u) & 255),
        (uint8_t)(fn_upd_total_len(&u) & 255),
        (uint8_t)feed_ok
    };
    int32_t ack_sent = uart_link_send(ack, 4);
    int32_t ack_got = uart_link_peer_receive(peer, (int32_t)sizeof peer);
    log_frame("uart tx ack", ack, ack_sent);
    bsp_puts("uart peer ack match=");
    put_i32(ack_got == 4 && memcmp(ack, peer, 4) == 0);
    bsp_puts("\n");
    bsp_puts("done\n");
    return 0;
}
