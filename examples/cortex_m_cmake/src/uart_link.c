#include <stdint.h>
#include "uart_link.h"

#ifndef UART_LINK_SIMULATED_PEER
#define UART_LINK_SIMULATED_PEER 0
#endif

#if UART_LINK_SIMULATED_PEER
#define UART_LINK_CAP 256

static uint8_t to_peer[UART_LINK_CAP];
static int32_t to_peer_head;
static int32_t to_peer_len;
static uint8_t to_device[UART_LINK_CAP];
static int32_t to_device_head;
static int32_t to_device_len;
static int32_t tx_count;
static int32_t rx_count;

static int32_t ring_push(uint8_t *ring, int32_t *head, int32_t *len,
                         const uint8_t *data, int32_t n) {
    int32_t accepted = 0;
    while (accepted < n && *len < UART_LINK_CAP) {
        int32_t tail = (*head + *len) % UART_LINK_CAP;
        ring[tail] = data[accepted++];
        *len = *len + 1;
    }
    return accepted;
}

static int32_t ring_pop(uint8_t *ring, int32_t *head, int32_t *len,
                        uint8_t *out, int32_t cap) {
    int32_t got = 0;
    while (got < cap && *len > 0) {
        out[got++] = ring[*head];
        *head = (*head + 1) % UART_LINK_CAP;
        *len = *len - 1;
    }
    return got;
}

void uart_link_init(void) {
    to_peer_head = 0;
    to_peer_len = 0;
    to_device_head = 0;
    to_device_len = 0;
    tx_count = 0;
    rx_count = 0;
}

int32_t uart_link_send(const uint8_t *data, int32_t len) {
    int32_t sent = ring_push(to_peer, &to_peer_head, &to_peer_len, data, len);
    tx_count += sent;
    return sent;
}

int32_t uart_link_receive(uint8_t *out, int32_t cap) {
    int32_t got = ring_pop(to_device, &to_device_head, &to_device_len, out, cap);
    rx_count += got;
    return got;
}

int32_t uart_link_peer_receive(uint8_t *out, int32_t cap) {
    return ring_pop(to_peer, &to_peer_head, &to_peer_len, out, cap);
}

int32_t uart_link_peer_send(const uint8_t *data, int32_t len) {
    return ring_push(to_device, &to_device_head, &to_device_len, data, len);
}

int32_t uart_link_tx_bytes(void) {
    return tx_count;
}

int32_t uart_link_rx_bytes(void) {
    return rx_count;
}
#else
#define UART0_DR (*(volatile uint32_t *)0x4000C000u)
#define UART0_FR (*(volatile uint32_t *)0x4000C018u)

void uart_link_init(void) {
}

int32_t uart_link_send(const uint8_t *data, int32_t len) {
    for (int32_t i = 0; i < len; i++) {
        while ((UART0_FR & 0x20u) != 0u) {
        }
        UART0_DR = (uint32_t)data[i];
    }
    return len;
}

int32_t uart_link_receive(uint8_t *out, int32_t cap) {
    int32_t got = 0;
    while (got < cap && (UART0_FR & 0x10u) == 0u) {
        out[got++] = (uint8_t)(UART0_DR & 0xFFu);
    }
    return got;
}

int32_t uart_link_peer_receive(uint8_t *out, int32_t cap) {
    (void)out;
    (void)cap;
    return 0;
}

int32_t uart_link_peer_send(const uint8_t *data, int32_t len) {
    (void)data;
    (void)len;
    return 0;
}

int32_t uart_link_tx_bytes(void) {
    return 0;
}

int32_t uart_link_rx_bytes(void) {
    return 0;
}
#endif
