#include <stdio.h>
#include <stdint.h>
#include "bridge.h"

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

int main(void) {
    uint8_t rtu[8] = { 0x01, 0x03, 0x00, 0x00, 0x00, 0x01, 0x84, 0x0A };
    uint8_t serial[32] = { 0 };
    uint8_t tcp[32] = { 0 };
    uint8_t out[32] = { 0 };

    F_Result_i32_i32 slip = fn_gateway_rtu_to_slip(sl(rtu, 8), sl(serial, 32));
    printf("legacy_slip ok=%d len=%d\n", (int)slip.ok, (int)slip.val);
    if (slip.ok) show("legacy_slip_bytes", serial, (int)slip.val);

    F_Result_i32_i32 up = fn_gateway_slip_to_tcp(sl(serial, (int)slip.val), 0x1234, sl(tcp, 32));
    printf("serial_to_tcp ok=%d len=%d err=%d\n", (int)up.ok, (int)up.val, (int)up.err);
    if (up.ok) show("tcp_bytes", tcp, (int)up.val);

    F_Gateway gw = fn_gateway_new();
    uint8_t response[12] = { 0x12, 0x34, 0x00, 0x00, 0x00, 0x06,
                             0x01, 0x03, 0x00, 0x00, 0x00, 0x2A };
    int last = 0;
    for (int i = 0; i < 12; i++) {
        F_Result_i32_i32 r = fn_gateway_feed_tcp(&gw, response[i]);
        if (r.ok) last = (int)r.val;
        else printf("feed err=%d\n", (int)r.err);
    }
    printf("tcp_ready=%d frame_len=%d pending=%d\n", last,
           (int)fn_gateway_frame_len(&gw), (int)fn_gateway_pending(&gw));

    F_Result_i32_i32 down = fn_gateway_take_slip(&gw, sl(out, 32));
    printf("tcp_to_serial ok=%d len=%d err=%d\n", (int)down.ok, (int)down.val, (int)down.err);
    if (down.ok) show("response_slip_bytes", out, (int)down.val);
    printf("after_take pending=%d\n", (int)fn_gateway_pending(&gw));

    F_Result_i32_i32 empty = fn_gateway_take_slip(&gw, sl(out, 32));
    printf("empty ok=%d err=%d\n", (int)empty.ok, (int)empty.err);
    return 0;
}
