#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "modbus.h"

static uint32_t rng_state = 0x9E3779B9u;

static uint32_t rnd(void) {
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static void on_panic(const char *msg, int32_t line) {
    fprintf(stderr, "MODBUS PANIC at line %d: %s\n", (int)line, msg);
    exit(2);
}

static uint16_t ref_crc(const uint8_t *p, size_t n) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < n; i++) {
        crc ^= (uint16_t)p[i];
        for (int b = 0; b < 8; b++)
            crc = (crc & 1) ? (uint16_t)((crc >> 1) ^ 0xA001u) : (uint16_t)(crc >> 1);
    }
    return crc;
}

static F_slice sl(void *p, int len) {
    F_slice s;
    s.data = p;
    s.len = len;
    return s;
}

static void fail(const char *what, unsigned iter) {
    fprintf(stderr, "FAIL %s at iteration %u (rng=%08x)\n", what, iter,
            (unsigned)rng_state);
    exit(1);
}

static int valid_addr(uint8_t a) { return a <= 247; }
static int valid_fnc(uint8_t f) { return f != 0 && f != 128; }

static void verify_rtu(const uint8_t *buf, int len,
                       const F_Result_s_ModbusRtu_i32 *r, unsigned iter) {
    if (!r->ok) {
        if (r->err < 0 || r->err > F_ModbusError_NoSpace)
            fail("rtu err range", iter);
        return;
    }
    if (len < 4) fail("rtu ok length", iter);
    if (!valid_addr(r->val.address)) fail("rtu ok address", iter);
    if (!valid_fnc(r->val.function)) fail("rtu ok function", iter);
    uint16_t crc = ref_crc(buf, (size_t)(len - 2));
    uint16_t stored = (uint16_t)(buf[len - 2] | ((uint16_t)buf[len - 1] << 8));
    if (crc != stored) fail("rtu ok crc", iter);
    if (r->val.crc != stored) fail("rtu field crc", iter);
    if (r->val.data.len != len - 4) fail("rtu data len", iter);
    if (r->val.data.data != buf + 2) fail("rtu data ptr", iter);
    if (r->val.address != buf[0] || r->val.function != buf[1])
        fail("rtu header", iter);
}

static void verify_tcp(const uint8_t *buf, int len,
                       const F_Result_s_ModbusTcp_i32 *r, unsigned iter) {
    if (!r->ok) {
        if (r->err < 0 || r->err > F_ModbusError_NoSpace)
            fail("tcp err range", iter);
        return;
    }
    if (len < 8) fail("tcp ok length", iter);
    if (buf[2] != 0 || buf[3] != 0) fail("tcp ok protocol", iter);
    int mlen = ((int)buf[4] << 8) | buf[5];
    if (mlen < 2 || mlen != len - 6) fail("tcp ok mbap length", iter);
    if (!valid_addr(r->val.unit)) fail("tcp ok unit", iter);
    if (!valid_fnc(r->val.function)) fail("tcp ok function", iter);
    if (r->val.data.len != len - 8) fail("tcp data len", iter);
    if (r->val.data.data != buf + 8) fail("tcp data ptr", iter);
    if (r->val.transaction != (uint16_t)((buf[0] << 8) | buf[1]))
        fail("tcp transaction", iter);
    if (r->val.function != buf[7]) fail("tcp function", iter);
}

static void roundtrip_rtu(const uint8_t *rtu, int n, unsigned iter,
                          unsigned *conv) {
    uint8_t tcp[160];
    uint8_t back[160];
    uint8_t tiny[160];
    uint16_t tid = (uint16_t)(rnd() & 0xFFFFu);

    F_Result_i32_i32 small =
        fn_modbus_rtu_to_tcp(sl((void *)rtu, n), tid, sl(tiny, n + 3));
    if (small.ok || small.err != F_ModbusError_NoSpace)
        fail("rtu_to_tcp small out", iter);

    F_Result_i32_i32 rc =
        fn_modbus_rtu_to_tcp(sl((void *)rtu, n), tid, sl(tcp, (int)sizeof tcp));
    if (!rc.ok || rc.val != n + 4) fail("rtu_to_tcp", iter);
    int tn = rc.val;
    if (tcp[0] != (uint8_t)(tid >> 8) || tcp[1] != (uint8_t)(tid & 255) ||
        tcp[2] != 0 || tcp[3] != 0)
        fail("rtu_to_tcp header", iter);
    int mlen = ((int)tcp[4] << 8) | tcp[5];
    if (mlen != n - 2) fail("rtu_to_tcp mbap len", iter);
    if (tcp[6] != rtu[0]) fail("rtu_to_tcp unit", iter);
    if (memcmp(tcp + 7, rtu + 1, (size_t)(n - 3)) != 0)
        fail("rtu_to_tcp pdu", iter);

    F_Result_s_ModbusTcp_i32 pt = fn_modbus_tcp_parse(sl(tcp, tn));
    if (!pt.ok) fail("tcp parse after convert", iter);
    if (pt.val.transaction != tid || pt.val.unit != rtu[0] ||
        pt.val.function != rtu[1] || pt.val.data.len != n - 4 ||
        memcmp(pt.val.data.data, rtu + 2, (size_t)(n - 4)) != 0)
        fail("tcp parse fields", iter);

    F_Result_i32_i32 rsmall =
        fn_modbus_tcp_to_rtu(sl(tcp, tn), sl(tiny, n - 1));
    if (rsmall.ok || rsmall.err != F_ModbusError_NoSpace)
        fail("tcp_to_rtu small out", iter);

    F_Result_i32_i32 rb =
        fn_modbus_tcp_to_rtu(sl(tcp, tn), sl(back, (int)sizeof back));
    if (!rb.ok || rb.val != n) fail("tcp_to_rtu", iter);
    if (memcmp(back, rtu, (size_t)n) != 0) fail("tcp_to_rtu bytes", iter);
    (*conv)++;
}

static void roundtrip_tcp(const uint8_t *tcp, int n, unsigned iter,
                          unsigned *conv) {
    uint8_t rtu[160];
    uint8_t back[160];
    uint16_t tid = (uint16_t)(((uint16_t)tcp[0] << 8) | tcp[1]);
    F_Result_i32_i32 rc = fn_modbus_tcp_to_rtu(sl((void *)tcp, n), sl(rtu, (int)sizeof rtu));
    if (!rc.ok || rc.val != n - 4) fail("tcp_to_rtu size", iter);
    int rn = rc.val;
    F_Result_s_ModbusRtu_i32 pr = fn_modbus_rtu_parse(sl(rtu, rn));
    if (!pr.ok) fail("rtu parse after convert", iter);
    if (pr.val.address != tcp[6] || pr.val.function != tcp[7] ||
        pr.val.data.len != n - 8 ||
        memcmp(pr.val.data.data, tcp + 8, (size_t)(n - 8)) != 0)
        fail("rtu parse fields", iter);
    F_Result_i32_i32 rb =
        fn_modbus_rtu_to_tcp(sl(rtu, rn), tid, sl(back, (int)sizeof back));
    if (!rb.ok || rb.val != n) fail("rtu_to_tcp back", iter);
    if (memcmp(back, tcp, (size_t)n) != 0) fail("tcp roundtrip bytes", iter);
    (*conv)++;
}

int main(int argc, char **argv) {
    unsigned iterations = 200000;
    if (argc > 1) {
        unsigned long v = strtoul(argv[1], NULL, 10);
        if (v == 0) {
            fprintf(stderr, "usage: %s [iterations]\n", argv[0]);
            return 2;
        }
        iterations = (unsigned)v;
    }
    fennec_runtime_init();
    fennec_set_panic_hook(on_panic);

    uint32_t rtu_ok = 0, rtu_err = 0, tcp_ok = 0, tcp_err = 0, conv = 0;

    for (unsigned it = 0; it < iterations; it++) {
        uint32_t mode = rnd() % 4;

        if (mode == 0) {
            uint8_t buf[80];
            int len = (int)(rnd() % 71u);
            for (int i = 0; i < len; i++) buf[i] = (uint8_t)rnd();
            F_Result_s_ModbusRtu_i32 r = fn_modbus_rtu_parse(sl(buf, len));
            verify_rtu(buf, len, &r, it);
            if (r.ok) {
                rtu_ok++;
                roundtrip_rtu(buf, len, it, &conv);
            } else {
                rtu_err++;
            }
            F_Result_s_ModbusTcp_i32 t = fn_modbus_tcp_parse(sl(buf, len));
            verify_tcp(buf, len, &t, it);
            if (t.ok) {
                tcp_ok++;
                roundtrip_tcp(buf, len, it, &conv);
            } else {
                tcp_err++;
            }
        } else if (mode == 1 || mode == 2) {
            uint8_t addr = (uint8_t)rnd();
            if ((rnd() & 7u) != 0 && addr > 247) addr = (uint8_t)(addr % 248);
            uint8_t fnc = (uint8_t)rnd();
            if ((rnd() & 7u) != 0 && (fnc == 0 || fnc == 128))
                fnc = (uint8_t)(1u + rnd() % 127u);
            int dlen = (int)(rnd() % 33u);
            uint8_t data[40];
            for (int i = 0; i < dlen; i++) data[i] = (uint8_t)rnd();
            uint8_t frame[128];
            int cap = ((rnd() & 7u) == 0) ? (int)(rnd() % 40u) : (int)sizeof frame;
            F_Result_i32_i32 b =
                fn_modbus_rtu_build(addr, fnc, sl(data, dlen), sl(frame, cap));
            if (!valid_addr(addr)) {
                if (b.ok || b.err != F_ModbusError_BadAddress)
                    fail("build bad address", it);
            } else if (!valid_fnc(fnc)) {
                if (b.ok || b.err != F_ModbusError_BadFunction)
                    fail("build bad function", it);
            } else if (cap < dlen + 4) {
                if (b.ok || b.err != F_ModbusError_NoSpace)
                    fail("build small out", it);
            } else {
                if (!b.ok || b.val != dlen + 4) fail("build ok", it);
                int n = dlen + 4;
                uint16_t crc = ref_crc(frame, (size_t)(dlen + 2));
                if (frame[2 + dlen] != (uint8_t)(crc & 255) ||
                    frame[3 + dlen] != (uint8_t)(crc >> 8))
                    fail("build crc bytes", it);
                if (frame[0] != addr || frame[1] != fnc ||
                    memcmp(frame + 2, data, (size_t)dlen) != 0)
                    fail("build header/body", it);
                F_Result_s_ModbusRtu_i32 p = fn_modbus_rtu_parse(sl(frame, n));
                verify_rtu(frame, n, &p, it);
                if (!p.ok) fail("built frame parse", it);
                if (p.val.address != addr || p.val.function != fnc ||
                    p.val.crc != crc || p.val.data.len != dlen ||
                    memcmp(p.val.data.data, data, (size_t)dlen) != 0)
                    fail("built frame fields", it);
                rtu_ok++;
                roundtrip_rtu(frame, n, it, &conv);

                uint8_t mut[128];
                memcpy(mut, frame, (size_t)n);
                int mn = n;
                uint32_t kind = rnd() % 5u;
                if (kind == 0) {
                    int bit = (int)(rnd() % (uint32_t)(n * 8));
                    mut[bit / 8] ^= (uint8_t)(1u << (bit % 8));
                } else if (kind == 1) {
                    mn = (int)(rnd() % (uint32_t)(n + 1));
                } else if (kind == 2) {
                    if (mn < 120) mut[mn++] = (uint8_t)rnd();
                } else if (kind == 3) {
                    mut[rnd() % (uint32_t)n] = (uint8_t)rnd();
                } else {
                    for (int i = 0; i < n; i++) mut[i] = (uint8_t)rnd();
                }
                F_Result_s_ModbusRtu_i32 mp = fn_modbus_rtu_parse(sl(mut, mn));
                verify_rtu(mut, mn, &mp, it);
                if (mp.ok) {
                    rtu_ok++;
                    roundtrip_rtu(mut, mn, it, &conv);
                } else {
                    rtu_err++;
                }
            }
        } else {
            uint16_t tid = (uint16_t)(rnd() & 0xFFFFu);
            uint8_t unit = (uint8_t)rnd();
            if ((rnd() & 7u) != 0 && unit > 247) unit = (uint8_t)(unit % 248);
            uint8_t fnc = (uint8_t)rnd();
            if ((rnd() & 7u) != 0 && (fnc == 0 || fnc == 128))
                fnc = (uint8_t)(1u + rnd() % 127u);
            int dlen = (int)(rnd() % 33u);
            uint8_t data[40];
            for (int i = 0; i < dlen; i++) data[i] = (uint8_t)rnd();
            uint8_t tcp[160];
            int n = dlen + 8;
            int mlen = dlen + 2;
            tcp[0] = (uint8_t)(tid >> 8);
            tcp[1] = (uint8_t)(tid & 255);
            tcp[2] = 0;
            tcp[3] = 0;
            tcp[4] = (uint8_t)(mlen >> 8);
            tcp[5] = (uint8_t)(mlen & 255);
            tcp[6] = unit;
            tcp[7] = fnc;
            memcpy(tcp + 8, data, (size_t)dlen);
            F_Result_s_ModbusTcp_i32 p = fn_modbus_tcp_parse(sl(tcp, n));
            verify_tcp(tcp, n, &p, it);
            if (!valid_addr(unit) || !valid_fnc(fnc)) {
                if (p.ok) fail("tcp invalid unit/fnc accepted", it);
                tcp_err++;
            } else {
                if (!p.ok) fail("tcp valid rejected", it);
                if (p.val.transaction != tid || p.val.unit != unit ||
                    p.val.function != fnc || p.val.data.len != dlen ||
                    memcmp(p.val.data.data, data, (size_t)dlen) != 0)
                    fail("tcp valid fields", it);
                tcp_ok++;
                roundtrip_tcp(tcp, n, it, &conv);

                uint8_t mut[160];
                memcpy(mut, tcp, (size_t)n);
                int mn = n;
                uint32_t kind = rnd() % 4u;
                if (kind == 0) {
                    int bit = (int)(rnd() % (uint32_t)(n * 8));
                    mut[bit / 8] ^= (uint8_t)(1u << (bit % 8));
                } else if (kind == 1) {
                    mn = (int)(rnd() % (uint32_t)(n + 1));
                } else if (kind == 2) {
                    mut[3] = (uint8_t)(1u + (rnd() % 3u));
                } else {
                    mut[5] = (uint8_t)(mut[5] ^ 1u);
                }
                F_Result_s_ModbusTcp_i32 mp = fn_modbus_tcp_parse(sl(mut, mn));
                verify_tcp(mut, mn, &mp, it);
                if (mp.ok) {
                    tcp_ok++;
                    roundtrip_tcp(mut, mn, it, &conv);
                } else {
                    tcp_err++;
                }
            }
        }
    }

    fennec_runtime_cleanup();
    printf("modbus fuzz ok iterations=%u rtu_ok=%u rtu_err=%u tcp_ok=%u tcp_err=%u conversions=%u\n",
           iterations, rtu_ok, rtu_err, tcp_ok, tcp_err, conv);
    return 0;
}
