#ifndef CORTEX_M_APP_BSP_H
#define CORTEX_M_APP_BSP_H

#include <stddef.h>
#include <stdint.h>

void bsp_putc(char c);
void bsp_puts(const char *s);
__attribute__((noreturn)) void bsp_exit(int code);

#endif
