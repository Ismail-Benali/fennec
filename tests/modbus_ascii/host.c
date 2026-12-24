#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "modbus_ascii.h"

static F_slice sl(void *p, int32_t n) {
    F_slice s;
    s.data = p;
    s.len = n;
    return s;
}

static void show(const char *label, F_Result_i32_i32 r, const uint8_t *buf, int n) {
    printf("%s ok=%d val=%d err=%d bytes=", label, (int)r.ok, (int)r.val, (int)r.err);
    for (int i = 0; i < n; i++) printf("%02X", (unsigned)buf[i]);
    printf("\n");
}

int main(void) {
    const uint8_t pdu[6] = { 0x05, 0x03, 0x00, 0x00, 0x00, 0x01 };
    uint8_t enc[64] = { 0 };
    uint8_t dec[64] = { 0 };
    F_Result_i32_i32 r = fn_modbus_ascii_encode(sl((void *)pdu, 6), sl(enc, 64));
    printf("lrc=%u\n", (unsigned)fn_modbus_ascii_lrc(sl((void *)pdu, 6)));
    show("encode", r, enc, r.ok ? (int)r.val : 0);
    r = fn_modbus_ascii_decode(sl(enc, (int32_t)r.val), sl(dec, 64));
    show("decode", r, dec, r.ok ? (int)r.val : 0);

    const char *lower = ":050300000001f7\r\n";
    uint8_t dec2[64] = { 0 };
    r = fn_modbus_ascii_decode(sl((void *)lower, 17), sl(dec2, 64));
    show("lower", r, dec2, r.ok ? (int)r.val : 0);

    uint8_t tiny[2] = { 0 };
    r = fn_modbus_ascii_encode(sl((void *)pdu, 6), sl(tiny, 2));
    printf("encode_small ok=%d err=%d\n", (int)r.ok, (int)r.err);
    r = fn_modbus_ascii_decode(sl(enc, 17), sl(tiny, 2));
    printf("decode_small ok=%d err=%d\n", (int)r.ok, (int)r.err);
    r = fn_modbus_ascii_encode(sl((void *)pdu, 0), sl(enc, 64));
    printf("encode_empty ok=%d err=%d\n", (int)r.ok, (int)r.err);

    const char *bad_start = "x050300000001F7\r\n";
    const char *bad_end = ":050300000001F7XX";
    const char *too_short = ":00\r\n";
    const char *odd = ":00000\r\n";
    const char *bad_hex = ":05G300000001F7\r\n";
    const char *bad_lrc = ":050300000001F6\r\n";
    r = fn_modbus_ascii_decode(sl((void *)bad_start, (int32_t)strlen(bad_start)), sl(dec, 64));
    printf("bad_start ok=%d err=%d\n", (int)r.ok, (int)r.err);
    r = fn_modbus_ascii_decode(sl((void *)bad_end, (int32_t)strlen(bad_end)), sl(dec, 64));
    printf("bad_end ok=%d err=%d\n", (int)r.ok, (int)r.err);
    r = fn_modbus_ascii_decode(sl((void *)too_short, (int32_t)strlen(too_short)), sl(dec, 64));
    printf("too_short ok=%d err=%d\n", (int)r.ok, (int)r.err);
    r = fn_modbus_ascii_decode(sl((void *)odd, (int32_t)strlen(odd)), sl(dec, 64));
    printf("odd ok=%d err=%d\n", (int)r.ok, (int)r.err);
    r = fn_modbus_ascii_decode(sl((void *)bad_hex, (int32_t)strlen(bad_hex)), sl(dec, 64));
    printf("bad_hex ok=%d err=%d\n", (int)r.ok, (int)r.err);
    r = fn_modbus_ascii_decode(sl((void *)bad_lrc, (int32_t)strlen(bad_lrc)), sl(dec, 64));
    printf("bad_lrc ok=%d err=%d\n", (int)r.ok, (int)r.err);

    static char huge[517];
    huge[0] = ':';
    for (int i = 1; i < 515; i++) huge[i] = '0';
    huge[515] = '\r';
    huge[516] = '\n';
    r = fn_modbus_ascii_decode(sl(huge, 517), sl(dec, 64));
    printf("too_big ok=%d err=%d\n", (int)r.ok, (int)r.err);

    uint8_t big_pdu[256];
    memset(big_pdu, 0, sizeof big_pdu);
    r = fn_modbus_ascii_encode(sl(big_pdu, 256), sl(enc, 64));
    printf("encode_big ok=%d err=%d\n", (int)r.ok, (int)r.err);
    return 0;
}
