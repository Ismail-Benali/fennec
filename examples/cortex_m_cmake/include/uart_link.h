#ifndef CORTEX_M_CMAKE_UART_LINK_H
#define CORTEX_M_CMAKE_UART_LINK_H

#include <stdint.h>

void uart_link_init(void);
int32_t uart_link_send(const uint8_t *data, int32_t len);
int32_t uart_link_receive(uint8_t *out, int32_t cap);
int32_t uart_link_peer_receive(uint8_t *out, int32_t cap);
int32_t uart_link_peer_send(const uint8_t *data, int32_t len);
int32_t uart_link_tx_bytes(void);
int32_t uart_link_rx_bytes(void);

#endif
