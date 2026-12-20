#include <stdio.h>
#include <stdint.h>
#include "modbus.h"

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
    uint8_t data[4] = { 0, 0, 0, 1 };
    uint8_t rtu[8] = { 0 };
    uint8_t tcp[12] = { 0 };
    uint8_t tiny[3] = { 0 };

    fennec_runtime_init();
    fennec_set_panic_hook(on_panic);

    F_Result_i32_i32 built = fn_modbus_rtu_build(1, 3, sl(data, 4), sl(rtu, 8));
    printf("build ok=%d len=%d err=%d\n", (int)built.ok, (int)built.val, (int)built.err);

    F_Result_s_ModbusRtu_i32 r = fn_modbus_rtu_parse(sl(rtu, 8));
    printf("rtu ok=%d addr=%u fn=%u dlen=%d crc=%u err=%d\n",
           (int)r.ok, (unsigned)r.val.address, (unsigned)r.val.function,
           (int)r.val.data.len, (unsigned)r.val.crc, (int)r.err);

    F_Result_i32_i32 to = fn_modbus_rtu_to_tcp(sl(rtu, 8), 4660, sl(tcp, 12));
    printf("tcp ok=%d len=%d err=%d bytes=", (int)to.ok, (int)to.val, (int)to.err);
    for (int i = 0; i < 12; i++) printf("%02x", (unsigned)tcp[i]);
    printf("\n");

    F_Result_s_ModbusTcp_i32 p = fn_modbus_tcp_parse(sl(tcp, 12));
    printf("parse ok=%d tid=%u unit=%u fn=%u dlen=%d err=%d\n",
           (int)p.ok, (unsigned)p.val.transaction, (unsigned)p.val.unit,
           (unsigned)p.val.function, (int)p.val.data.len, (int)p.err);

    F_Result_i32_i32 small = fn_modbus_rtu_build(1, 3, sl(data, 4), sl(tiny, 3));
    printf("small ok=%d err=%d\n", (int)small.ok, (int)small.err);

    fennec_runtime_cleanup();
    return 0;
}
