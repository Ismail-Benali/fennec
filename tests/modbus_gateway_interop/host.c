#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
typedef SOCKET sock_t;
typedef int socklen_t_use;
#define BAD_SOCK INVALID_SOCKET
#define CLOSE_SOCK closesocket
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int sock_t;
typedef socklen_t socklen_t_use;
#define BAD_SOCK (-1)
#define CLOSE_SOCK close
#endif

#include <modbus/modbus.h>
#include "gateway.h"

#define OP_COUNT 9
#define REG_BASE 100
#define REG_COUNT 8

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

static int make_read_response(uint8_t *out, uint8_t addr, uint8_t fn,
                              int reg_addr, int qty, const uint16_t *regs) {
    uint8_t data[256];
    int dlen = 0;
    data[dlen++] = (uint8_t)(qty * 2);
    for (int i = 0; i < qty; i++) {
        uint16_t v = regs[reg_addr - REG_BASE + i];
        data[dlen++] = (uint8_t)(v >> 8);
        data[dlen++] = (uint8_t)(v & 0xFFu);
    }
    return make_rtu(out, addr, fn, data, dlen);
}

static int make_write_response(uint8_t *out, const uint8_t *req, int rlen,
                               uint16_t *regs) {
    uint8_t addr = req[0];
    uint8_t fn = req[1];
    int raddr = ((int)req[2] << 8) | (int)req[3];
    if (fn == 6) {
        uint16_t val = (uint16_t)(((uint16_t)req[4] << 8) | req[5]);
        regs[raddr - REG_BASE] = val;
        return make_rtu(out, addr, fn, req + 2, 4);
    }
    int qty = ((int)req[4] << 8) | (int)req[5];
    int byte_count = req[6];
    for (int i = 0; i < qty; i++) {
        regs[raddr - REG_BASE + i] = (uint16_t)(((uint16_t)req[7 + i * 2] << 8) |
                                                req[8 + i * 2]);
    }
    uint8_t data[4];
    data[0] = req[2];
    data[1] = req[3];
    data[2] = req[4];
    data[3] = req[5];
    (void)byte_count;
    (void)rlen;
    return make_rtu(out, addr, fn, data, 4);
}

static int make_remote_exception(uint8_t *out, uint8_t addr, uint8_t fn,
                                 uint8_t code) {
    uint8_t data[1];
    data[0] = code;
    return make_rtu(out, addr, (uint8_t)(fn | 0x80u), data, 1);
}

static int send_all(sock_t fd, const uint8_t *buf, int n) {
    int off = 0;
    while (off < n) {
        int sent = send(fd, (const char *)(buf + off), n - off, 0);
        if (sent <= 0) return 0;
        off += sent;
    }
    return 1;
}

static int recv_exact(sock_t fd, uint8_t *buf, int n) {
    int off = 0;
    while (off < n) {
        int got = recv(fd, (char *)(buf + off), n - off, 0);
        if (got <= 0) return 0;
        off += got;
    }
    return 1;
}

typedef struct {
    int port;
    int ok;
    int client_ops;
    const char *error;
} ClientState;

static void client_fail(ClientState *st, const char *msg) {
    if (st->ok) st->error = msg;
    st->ok = 0;
}

#ifdef _WIN32
static DWORD WINAPI client_main(LPVOID arg)
#else
static void *client_main(void *arg)
#endif
{
    ClientState *st = (ClientState *)arg;
    modbus_t *ctx = modbus_new_tcp("127.0.0.1", st->port);
    if (ctx == NULL) {
        client_fail(st, "modbus_new_tcp");
        return 0;
    }
    if (modbus_set_slave(ctx, 1) != 0) {
        client_fail(st, "modbus_set_slave");
        modbus_free(ctx);
        return 0;
    }
    modbus_set_response_timeout(ctx, 2, 0);
    if (modbus_connect(ctx) != 0) {
        client_fail(st, "modbus_connect");
        modbus_free(ctx);
        return 0;
    }

    uint16_t regs[2];
    uint16_t vals[2];
    int n;

    n = modbus_read_registers(ctx, 100, 2, regs);
    if (n != 2 || regs[0] != 0x1234u || regs[1] != 0x5678u) {
        client_fail(st, "read holds");
        goto done;
    }
    st->client_ops++;

    n = modbus_read_input_registers(ctx, 102, 2, regs);
    if (n != 2 || regs[0] != 0x2222u || regs[1] != 0x3333u) {
        client_fail(st, "read inputs");
        goto done;
    }
    st->client_ops++;

    n = modbus_write_register(ctx, 102, 0xBEEFu);
    if (n != 1) {
        client_fail(st, "write single");
        goto done;
    }
    st->client_ops++;

    n = modbus_read_registers(ctx, 102, 1, regs);
    if (n != 1 || regs[0] != 0xBEEFu) {
        client_fail(st, "read written single");
        goto done;
    }
    st->client_ops++;

    vals[0] = 0xAAAAu;
    vals[1] = 0x5555u;
    n = modbus_write_registers(ctx, 104, 2, vals);
    if (n != 2) {
        client_fail(st, "write multiple");
        goto done;
    }
    st->client_ops++;

    n = modbus_read_registers(ctx, 104, 2, regs);
    if (n != 2 || regs[0] != 0xAAAAu || regs[1] != 0x5555u) {
        client_fail(st, "read written multiple");
        goto done;
    }
    st->client_ops++;

    errno = 0;
    n = modbus_read_registers(ctx, 0, 1, regs);
    if (n != -1 || errno != EMBXILADD) {
        client_fail(st, "local address exception");
        goto done;
    }
    st->client_ops++;

    errno = 0;
    n = modbus_read_bits(ctx, 100, 1, (uint8_t *)regs);
    if (n != -1 || errno != EMBXILFUN) {
        client_fail(st, "local function exception");
        goto done;
    }
    st->client_ops++;

    errno = 0;
    n = modbus_read_input_registers(ctx, 106, 1, regs);
    if (n != -1 || errno != EMBXILADD) {
        client_fail(st, "remote exception");
        goto done;
    }
    st->client_ops++;

done:
    modbus_close(ctx);
    modbus_free(ctx);
    return 0;
}

static int handle_request(F_Gateway *gw, sock_t conn, uint16_t *regs,
                          int op_index, const char **error) {
    uint8_t req[260];
    uint8_t rtu[260];
    uint8_t resp[260];
    if (!recv_exact(conn, req, 6)) {
        *error = "recv header";
        return 0;
    }
    int len = ((int)req[4] << 8) | (int)req[5];
    if (len < 2 || len > 254 || !recv_exact(conn, req + 6, len)) {
        *error = "recv body";
        return 0;
    }
    int total = 6 + len;
    for (int i = 0; i < total; i++) {
        F_Result_i32_i32 r = fn_gw_feed_tcp(gw, req[i]);
        if (!r.ok) {
            *error = "gateway feed";
            return 0;
        }
    }

    if (fn_gw_busy(gw)) {
        F_Result_i32_i32 sr = fn_gw_take_serial(gw, (F_slice){ rtu, 260 });
        if (!sr.ok) {
            *error = "gateway take serial";
            return 0;
        }
        int rn = (int)sr.val;
        if (rn < 4) {
            *error = "serial length";
            return 0;
        }
        uint16_t want = crc16(rtu, rn - 2);
        uint16_t got = (uint16_t)((uint16_t)rtu[rn - 2] | ((uint16_t)rtu[rn - 1] << 8));
        if (want != got) {
            *error = "serial crc";
            return 0;
        }
        int addr = ((int)rtu[2] << 8) | (int)rtu[3];
        int qty = ((int)rtu[4] << 8) | (int)rtu[5];
        uint8_t out[260];
        int on = 0;
        if (op_index == 8) {
            on = make_remote_exception(out, rtu[0], rtu[1], 0x02);
        } else if (rtu[1] == 3 || rtu[1] == 4) {
            if (addr < REG_BASE || addr + qty > REG_BASE + REG_COUNT) {
                on = make_remote_exception(out, rtu[0], rtu[1], 0x02);
            } else {
                on = make_read_response(out, rtu[0], rtu[1], addr, qty, regs);
            }
        } else if (rtu[1] == 6 || rtu[1] == 16) {
            on = make_write_response(out, rtu, rn, regs);
        } else {
            on = make_remote_exception(out, rtu[0], rtu[1], 0x01);
        }
        F_Result_i32_i32 rr = fn_gw_on_rtu_response(gw, (F_slice){ out, on });
        if (!rr.ok) {
            *error = "gateway rtu response";
            return 0;
        }
    }

    F_Result_i32_i32 tr = fn_gw_take_tcp(gw, (F_slice){ resp, 260 });
    if (!tr.ok) {
        *error = "gateway take tcp";
        return 0;
    }
    if (!send_all(conn, resp, (int)tr.val)) {
        *error = "send tcp";
        return 0;
    }
    return 1;
}

int main(void) {
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        fprintf(stderr, "WSAStartup failed\n");
        return 2;
    }
#endif
    sock_t listener = socket(AF_INET, SOCK_STREAM, 0);
    if (listener == BAD_SOCK) {
        fprintf(stderr, "socket failed\n");
        return 2;
    }
    int yes = 1;
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes, sizeof(yes));
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (bind(listener, (struct sockaddr *)&addr, sizeof(addr)) != 0 ||
        listen(listener, 1) != 0) {
        fprintf(stderr, "bind/listen failed\n");
        CLOSE_SOCK(listener);
        return 2;
    }
    socklen_t_use alen = (socklen_t_use)sizeof(addr);
    if (getsockname(listener, (struct sockaddr *)&addr, &alen) != 0) {
        fprintf(stderr, "getsockname failed\n");
        CLOSE_SOCK(listener);
        return 2;
    }

    ClientState state;
    memset(&state, 0, sizeof(state));
    state.port = (int)ntohs(addr.sin_port);
    state.ok = 1;
#ifdef _WIN32
    HANDLE thread = CreateThread(NULL, 0, client_main, &state, 0, NULL);
    if (thread == NULL) {
        fprintf(stderr, "CreateThread failed\n");
        CLOSE_SOCK(listener);
        return 2;
    }
#else
    pthread_t thread;
    if (pthread_create(&thread, NULL, client_main, &state) != 0) {
        fprintf(stderr, "pthread_create failed\n");
        CLOSE_SOCK(listener);
        return 2;
    }
#endif

    sock_t conn = accept(listener, NULL, NULL);
    if (conn == BAD_SOCK) {
        fprintf(stderr, "accept failed\n");
        CLOSE_SOCK(listener);
        return 2;
    }

    F_Gateway gw = fn_gw_new(1, 5, REG_BASE, REG_COUNT, 2);
    uint16_t regs[REG_COUNT];
    regs[0] = 0x1234u;
    regs[1] = 0x5678u;
    regs[2] = 0x2222u;
    regs[3] = 0x3333u;
    regs[4] = 0x4444u;
    regs[5] = 0x5555u;
    regs[6] = 0x6666u;
    regs[7] = 0x7777u;

    const char *server_error = NULL;
    int handled = 0;
    for (int op = 0; op < OP_COUNT; op++) {
        if (!handle_request(&gw, conn, regs, op, &server_error)) break;
        handled++;
    }

    CLOSE_SOCK(conn);
    CLOSE_SOCK(listener);
#ifdef _WIN32
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
    WSACleanup();
#else
    pthread_join(thread, NULL);
#endif

    if (!state.ok) {
        fprintf(stderr, "libmodbus interop FAIL: %s\n", state.error ? state.error : "client");
        return 1;
    }
    if (server_error != NULL || handled != OP_COUNT) {
        fprintf(stderr, "libmodbus interop FAIL: %s (handled=%d)\n",
                server_error ? server_error : "incomplete", handled);
        return 1;
    }
    printf("libmodbus interop ok ops=%d client_ops=%d reg102=%04X reg104=%04X reg105=%04X\n",
           handled, state.client_ops, (unsigned)regs[2], (unsigned)regs[4],
           (unsigned)regs[5]);
    return 0;
}
