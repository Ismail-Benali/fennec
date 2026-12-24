#include <stddef.h>
#include <stdint.h>
#include "bsp.h"
#include "gateway.h"
#include "updater.h"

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
    uint8_t buf[300];
    uint8_t tcp[64];
    uint8_t dup[64];
    uint8_t rtu_resp[64];
    static const uint8_t read_req[12] = {
        0x10, 0x01, 0x00, 0x00, 0x00, 0x06,
        0x01, 0x03, 0x00, 0x64, 0x00, 0x02
    };
    static const uint8_t read_payload[5] = { 0x04, 0x12, 0x34, 0x56, 0x78 };

    bsp_puts("cortex_m_app external bsp\n");
    bsp_puts("gateway config=");
    put_i32(fn_gw_config_ok(1, 5, 100, 8, 2) ? 1 : 0);
    bsp_puts("\n");

    F_Gateway g = fn_gw_new(1, 5, 100, 8, 2);
    int32_t err = 0;
    int32_t st = feed_tcp(&g, read_req, 12, &err);
    bsp_puts("gateway read status=");
    put_i32(st);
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
    bsp_puts("gateway serial len=");
    put_i32(sr.val);
    bsp_puts(" hex=");
    put_hex(buf, sr.val);
    bsp_puts("\n");

    F_Result_i32_i32 br = fn_modbus_rtu_build(
        5, 3, sl((void *)read_payload, 5), sl(rtu_resp, (int32_t)sizeof rtu_resp));
    if (!br.ok) {
        bsp_puts("gateway rtu build failed err=");
        put_i32(br.err);
        bsp_puts("\n");
        return 3;
    }
    F_Result_i32_i32 rr = fn_gw_on_rtu_response(&g, sl(rtu_resp, br.val));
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

    F_Result_i32_i32 tr = fn_gw_take_tcp(&g, sl(tcp, (int32_t)sizeof tcp));
    if (!tr.ok) {
        bsp_puts("gateway tcp failed err=");
        put_i32(tr.err);
        bsp_puts("\n");
        return 5;
    }
    bsp_puts("gateway tcp len=");
    put_i32(tr.val);
    bsp_puts(" hex=");
    put_hex(tcp, tr.val);
    bsp_puts("\n");

    int32_t dup_err = 0;
    int32_t dup_st = feed_tcp(&g, read_req, 12, &dup_err);
    F_Result_i32_i32 dsr = fn_gw_take_serial(&g, sl(buf, (int32_t)sizeof buf));
    F_Result_i32_i32 dtr = fn_gw_take_tcp(&g, sl(dup, (int32_t)sizeof dup));
    int32_t dup_match = dtr.ok && dtr.val == tr.val &&
        memcmp(tcp, dup, (size_t)tr.val) == 0;
    bsp_puts("gateway duplicate status=");
    put_i32(dup_st);
    bsp_puts(" serial_ok=");
    put_i32(dsr.ok ? 1 : 0);
    bsp_puts(" serial_err=");
    put_i32(dsr.err);
    bsp_puts(" tcp_len=");
    put_i32(dtr.val);
    bsp_puts(" tcp_match=");
    put_i32(dup_match);
    bsp_puts("\n");

    fn_gw_reset(&g);
    bsp_puts("gateway reset busy=");
    put_i32(fn_gw_busy(&g) ? 1 : 0);
    bsp_puts(" pending=");
    put_i32(fn_gw_stream_pending(&g));
    bsp_puts("\n");

    static const uint8_t fw_payload[14] = {
        0x01, 0x00, 0x02, 0x00, 0x34, 0x12,
        0x02, 0x00, 0x04, 0x00, 0x78, 0x56, 0x34, 0x12
    };
    uint8_t frame[64];
    uint8_t stored[64];
    uint32_t crc = fn_ota_crc32(sl((void *)fw_payload, 14));
    F_Result_i32_i32 ob = fn_ota_build(
        1, 7, sl((void *)fw_payload, 14), sl(frame, (int32_t)sizeof frame));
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
    int32_t stored_len = 0;
    int32_t feed_ok = 1;
    for (int32_t i = 0; i < ob.val; i++) {
        int32_t before = fn_upd_phase(&u);
        F_Result_i32_i32 ur = fn_upd_feed(&u, frame[i]);
        if (!ur.ok) {
            feed_ok = 0;
            break;
        }
        if (before == 1) {
            uint32_t rec = fn_upd_received(&u);
            int32_t off = (int32_t)(rec - 1u);
            if (off != stored_len || stored_len >= (int32_t)sizeof stored) {
                feed_ok = 0;
                break;
            }
            stored[stored_len++] = frame[i];
        }
    }
    int32_t payload_match = stored_len == 14 &&
        memcmp(stored, fw_payload, 14) == 0;
    bsp_puts("ota feed ok=");
    put_i32(feed_ok);
    bsp_puts(" phase=");
    put_i32(fn_upd_phase(&u));
    bsp_puts(" received=");
    put_u32(fn_upd_received(&u));
    bsp_puts(" total=");
    put_u32(fn_upd_total_len(&u));
    bsp_puts(" flags=");
    put_u32((uint32_t)fn_upd_flags(&u));
    bsp_puts(" stored=");
    put_i32(stored_len);
    bsp_puts(" payload_match=");
    put_i32(payload_match);
    bsp_puts(" crc_match=");
    put_i32(fn_upd_crc(&u) == crc ? 1 : 0);
    bsp_puts("\n");

    F_Result_s_OtaManifest_i32 parsed = fn_ota_parse(sl(frame, ob.val));
    int32_t entries = -1;
    uint32_t manifest_version = 0;
    uint32_t manifest_flags = 0;
    int32_t manifest_crc_match = 0;
    if (parsed.ok) {
        manifest_version = (uint32_t)parsed.val.version;
        manifest_flags = (uint32_t)parsed.val.flags;
        manifest_crc_match = parsed.val.crc == crc ? 1 : 0;
        F_Result_i32_i32 validate = fn_ota_validate(parsed.val.payload);
        if (validate.ok) entries = validate.val;
    }
    bsp_puts("ota manifest ok=");
    put_i32(parsed.ok ? 1 : 0);
    bsp_puts(" version=");
    put_u32(manifest_version);
    bsp_puts(" flags=");
    put_u32(manifest_flags);
    bsp_puts(" crc_match=");
    put_i32(manifest_crc_match);
    bsp_puts(" entries=");
    put_i32(entries);
    bsp_puts("\ndone\n");
    return 0;
}
