#include <stdio.h>
#include <stdint.h>
#include "ota.h"

static void on_panic(const char *msg, int32_t line) {
    printf("panic line=%d msg=%s\n", (int)line, msg);
}

static F_slice sl(void *p, int32_t n) {
    F_slice s;
    s.data = p;
    s.len = n;
    return s;
}

int main(void) {
    uint8_t v16[2] = { 2, 0 };
    uint8_t v32[4] = { 120, 86, 52, 18 };
    uint8_t name[5] = { 104, 101, 108, 108, 111 };
    uint8_t payload[64] = { 0 };
    uint8_t frame[128] = { 0 };

    fennec_runtime_init();
    fennec_set_panic_hook(on_panic);

    int p = 0;
    F_Result_i32_i32 a = fn_ota_tlv_write(1, sl(v16, 2), sl(payload + p, 64 - p));
    if (a.ok) p += a.val;
    F_Result_i32_i32 b = fn_ota_tlv_write(2, sl(v32, 4), sl(payload + p, 64 - p));
    if (b.ok) p += b.val;
    F_Result_i32_i32 c = fn_ota_tlv_write(3, sl(name, 5), sl(payload + p, 64 - p));
    if (c.ok) p += c.val;
    printf("tlv ok=%d,%d,%d plen=%d\n", (int)a.ok, (int)b.ok, (int)c.ok, p);

    F_Result_i32_i32 built = fn_ota_build(1, 7, sl(payload, p), sl(frame, 128));
    printf("built ok=%d len=%d err=%d\n", (int)built.ok, (int)built.val, (int)built.err);

    F_Result_s_OtaManifest_i32 m = fn_ota_parse(sl(frame, built.val));
    printf("parse ok=%d version=%u flags=%u plen=%d crc=%u err=%d\n",
           (int)m.ok, (unsigned)m.val.version, (unsigned)m.val.flags,
           (int)m.val.payload.len, (unsigned)m.val.crc, (int)m.err);

    F_Result_i32_i32 v = fn_ota_validate(m.val.payload);
    printf("validate ok=%d count=%d err=%d\n", (int)v.ok, (int)v.val, (int)v.err);

    F_Result_s_OtaEntry_i32 e2 = fn_ota_find(m.val.payload, 2);
    F_Result_u32_i32 x = fn_ota_value_u32(e2.val.value);
    printf("kind2 entry=%d value=%d next=%d\n", (int)e2.ok, (int)x.val, (int)e2.val.next);

    F_Result_s_OtaEntry_i32 e3 = fn_ota_find(m.val.payload, 3);
    const uint8_t *name_data = (const uint8_t *)e3.val.value.data;
    printf("name ok=%d len=%d first=%u\n", (int)e3.ok, (int)e3.val.value.len,
           (unsigned)name_data[0]);

    F_Result_s_OtaEntry_i32 miss = fn_ota_find(m.val.payload, 99);
    printf("missing ok=%d err=%d\n", (int)miss.ok, (int)miss.err);

    frame[20] = (uint8_t)(frame[20] ^ 1);
    F_Result_s_OtaManifest_i32 bad = fn_ota_parse(sl(frame, built.val));
    printf("corrupt ok=%d err=%d\n", (int)bad.ok, (int)bad.err);

    F_Result_s_OtaManifest_i32 sh = fn_ota_parse(sl(frame, 10));
    printf("short ok=%d err=%d\n", (int)sh.ok, (int)sh.err);

    fennec_runtime_cleanup();
    return 0;
}
