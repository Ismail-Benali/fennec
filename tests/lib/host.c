#include <stdint.h>
#include <stdio.h>
#include "protocol.h"

static int32_t notes[8];
static int note_count = 0;

int32_t host_note(int32_t code) {
    if (note_count < 8) notes[note_count++] = code;
    return code;
}

int main(void) {
    uint8_t frame[5] = { 0x01, 0x03, 0x00, 0x00, 0x00 };
    F_slice payload = { frame, 3 };
    uint16_t crc = fn_proto_crc16(payload);
    printf("crc=%u\n", (unsigned)crc);

    frame[3] = (uint8_t)(crc & 0xFF);
    frame[4] = (uint8_t)((crc >> 8) & 0xFF);
    F_slice full = { frame, 5 };

    fennec_runtime_init();
    F_ProtoStatus ok = fn_proto_status(full);
    printf("ok=%d crc=%u notes=%d,%d\n",
           (int)ok.ok, (unsigned)ok.crc, (int)notes[0], (int)notes[1]);

    frame[3] = (uint8_t)(frame[3] ^ 1);
    F_ProtoStatus bad = fn_proto_status(full);
    printf("bad=%d note=%d\n", (int)bad.ok, (int)notes[1]);
    fennec_runtime_cleanup();
    return 0;
}
