#include <stdio.h>
#include <stdint.h>
#include "crc.h"

static F_slice sl(void *p, int32_t n) {
    F_slice s; s.data = p; s.len = n; return s;
}

int main(void) {
    const uint8_t check[9] = { '1','2','3','4','5','6','7','8','9' };
    printf("crc8=%u\n", (unsigned)fn_crc8(sl((void *)check, 9)));
    printf("ccitt=%u\n", (unsigned)fn_crc16_ccitt(sl((void *)check, 9)));
    printf("crc32=%u\n", (unsigned)fn_crc32(sl((void *)check, 9)));

    uint8_t c8 = fn_crc8_update(0, sl((void *)check, 4));
    c8 = fn_crc8_update(c8, sl((void *)check + 4, 5));
    uint16_t c16 = fn_crc16_ccitt_update(65535u, sl((void *)check, 4));
    c16 = fn_crc16_ccitt_update(c16, sl((void *)check + 4, 5));
    uint32_t c32 = fn_crc32_update(0u, sl((void *)check, 4));
    c32 = fn_crc32_update(c32, sl((void *)check + 4, 5));
    printf("inc=%u %u %u\n", (unsigned)c8, (unsigned)c16, (unsigned)c32);

    uint8_t dummy = 0;
    printf("empty=%u %u %u\n", (unsigned)fn_crc8(sl(&dummy, 0)),
           (unsigned)fn_crc16_ccitt(sl(&dummy, 0)),
           (unsigned)fn_crc32(sl(&dummy, 0)));
    return 0;
}
