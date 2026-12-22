#include <stdio.h>
#include <stdint.h>
#include "modbus_stream.h"

static F_slice sl(void *p, int32_t n) {
    F_slice s;
    s.data = p;
    s.len = n;
    return s;
}

int main(void) {
    F_ModbusTcpStream s = fn_modbus_stream_new();
    uint8_t frame[12] = { 18, 52, 0, 0, 0, 6, 1, 3, 0, 0, 0, 1 };
    uint8_t out[16] = { 0 };
    int last = 0;
    for (int i = 0; i < 12; i++) {
        F_Result_i32_i32 r = fn_modbus_stream_feed(&s, frame[i]);
        if (r.ok) last = (int)r.val;
        else printf("feed err=%d\n", (int)r.err);
    }
    printf("ready=%d len=%d pending=%d\n", last,
           (int)fn_modbus_stream_frame_len(&s), (int)fn_modbus_stream_pending(&s));

    F_Result_i32_i32 extra = fn_modbus_stream_feed(&s, 0);
    printf("pending_err=%d\n", (int)extra.err);
    F_Result_i32_i32 t = fn_modbus_stream_take(&s, sl(out, 16));
    printf("take=%d bytes=%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u\n", (int)t.val,
           (unsigned)out[0], (unsigned)out[1], (unsigned)out[2], (unsigned)out[3],
           (unsigned)out[4], (unsigned)out[5], (unsigned)out[6], (unsigned)out[7],
           (unsigned)out[8], (unsigned)out[9], (unsigned)out[10], (unsigned)out[11]);
    F_Result_i32_i32 none = fn_modbus_stream_take(&s, sl(out, 16));
    printf("empty_err=%d\n", (int)none.err);
    return 0;
}
