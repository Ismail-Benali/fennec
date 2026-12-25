#include <stddef.h>
#include <stdint.h>
#include "bsp.h"
#include "secure_ota.h"

#define BANK_SIZE 512
#define BANK_HDR 12
#define META_SLOTS 2
#define META_SLOT_SIZE 64
#define META_BYTES 60
#define META_REC 52
#define FW_MAX (BANK_SIZE - BANK_HDR)
#define STAGE_MAX 512

#define HW_ID 0x11223344u
#define PKG_FLAGS 0x0005u
#define KEY_ID 0xa1b2c3d4u
#define FACTORY_VERSION 3u
#define FACTORY_FLOOR 2u

enum {
    BOOT_STABLE = 0,
    BOOT_STABLE_REPAIR = 1,
    BOOT_TRIAL = 2,
    BOOT_ROLLBACK = 3,
    BOOT_ROLLBACK_BAD_IMAGE = 4,
    BOOT_FAILED = 5
};

typedef struct {
    uint8_t bank[2][BANK_SIZE];
    uint8_t meta[META_SLOTS][META_SLOT_SIZE];
    uint8_t trial[2];
} NorFlash;

typedef struct {
    int ok;
    int slot;
    int event;
    int active;
    int state;
    uint32_t ver;
    uint32_t floor;
    int mask;
    int trial_started;
} BootResult;

static const uint8_t test_pk[32] = {
    0x20, 0x70, 0x37, 0x77, 0xc5, 0x44, 0xa4, 0xab,
    0xcf, 0x29, 0x3b, 0x69, 0xaa, 0xe1, 0xe1, 0x92,
    0xe8, 0x4f, 0xb2, 0xe7, 0xe6, 0xb9, 0xa7, 0x3e,
    0xc9, 0x51, 0xf1, 0x0f, 0xaf, 0xd4, 0xfa, 0xc9
};

static const uint8_t test_sig[64] = {
    0xb7, 0xa3, 0x3d, 0x3c, 0xed, 0x8d, 0xce, 0x1d,
    0x7b, 0x31, 0x6a, 0x28, 0xb3, 0xb1, 0x1f, 0x82,
    0x7b, 0x2d, 0x36, 0x6a, 0x82, 0xc8, 0x5e, 0x0a,
    0x0c, 0x2f, 0xb9, 0x80, 0x94, 0xc6, 0x17, 0x54,
    0xa8, 0x65, 0x6a, 0x0d, 0x58, 0x06, 0xa6, 0xa3,
    0x52, 0xfe, 0xe2, 0xe2, 0x47, 0xa5, 0xf6, 0xd9,
    0x6d, 0x85, 0xa5, 0xe1, 0x60, 0x8a, 0xce, 0x18,
    0x82, 0x51, 0x43, 0xef, 0x37, 0x76, 0xae, 0x06
};

static const uint8_t test_meta[52] = {
    0x01, 0x00, 0x04, 0x00, 0x44, 0x33, 0x22, 0x11,
    0x02, 0x00, 0x04, 0x00, 0x05, 0x00, 0x00, 0x00,
    0x03, 0x00, 0x04, 0x00, 0x04, 0x00, 0x00, 0x00,
    0x04, 0x00, 0x18, 0x00, 0x40, 0x41, 0x42, 0x43,
    0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x4b,
    0x4c, 0x4d, 0x4e, 0x4f, 0x50, 0x51, 0x52, 0x53,
    0x54, 0x55, 0x56, 0x57
};

static uint8_t g_staging[STAGE_MAX];
static uint8_t g_staging_fd[STAGE_MAX];
static uint8_t g_tamper[STAGE_MAX];
static uint8_t g_payload[256];
static uint8_t g_frame[400];
static uint8_t g_wire[512];
static uint8_t g_wire_cobs[512];

static NorFlash g_base;
static NorFlash g_after_begin;
static NorFlash g_erased;
static NorFlash g_pre_commit;
static NorFlash g_after_trial;
static NorFlash g_trial_run;
static NorFlash g_confirmed;
static NorFlash g_tmp;

static int g_checks = 0;
static int g_failures = 0;

int main(void);
int memcmp(const void *a, const void *b, size_t n);

static F_slice sl(void *p, int32_t n) {
    F_slice s;
    s.data = p;
    s.len = n;
    return s;
}

static void expect(int cond, const char *what) {
    g_checks++;
    if (!cond) {
        g_failures++;
        bsp_puts("FAIL ");
        bsp_puts(what);
        bsp_puts("\n");
    }
}

static void put_u32(uint32_t v) {
    char tmp[12];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v != 0u && n < 12);
    while (n > 0) bsp_putc(tmp[--n]);
}

static void put_i32(int32_t v) {
    if (v < 0) {
        bsp_putc('-');
        put_u32((uint32_t)(-(v + 1)) + 1u);
    } else {
        put_u32((uint32_t)v);
    }
}

static uint32_t crc32(const uint8_t *p, int n) {
    uint32_t crc = 0xFFFFFFFFu;
    for (int i = 0; i < n; i++) {
        crc ^= (uint32_t)p[i];
        for (int bit = 0; bit < 8; bit++) {
            if (crc & 1u) crc = (crc >> 1) ^ 0xEDB88320u;
            else crc >>= 1;
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

static void put16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 255u);
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 255u);
    p[1] = (uint8_t)((v >> 8) & 255u);
    p[2] = (uint8_t)((v >> 16) & 255u);
    p[3] = (uint8_t)((v >> 24) & 255u);
}

static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void nor_erase_all(NorFlash *f) {
    for (int i = 0; i < 2; i++)
        for (int j = 0; j < BANK_SIZE; j++) f->bank[i][j] = 0xFF;
    for (int i = 0; i < META_SLOTS; i++)
        for (int j = 0; j < META_SLOT_SIZE; j++) f->meta[i][j] = 0xFF;
    f->trial[0] = 0xFF;
    f->trial[1] = 0xFF;
}

static void nor_bank_erase(NorFlash *f, int slot) {
    for (int j = 0; j < BANK_SIZE; j++) f->bank[slot][j] = 0xFF;
}

static void nor_trial_mark(NorFlash *f) {
    f->trial[0] &= 0x00;
    f->trial[1] &= 0x00;
}

static void nor_trial_clear(NorFlash *f) {
    f->trial[0] = 0xFF;
    f->trial[1] = 0xFF;
}

static int nor_trial_started(NorFlash *f) {
    return f->trial[0] != 0xFF || f->trial[1] != 0xFF;
}

static int nor_bank_program(NorFlash *f, int slot, const uint8_t *fw,
                            int fwlen, int cut_at) {
    uint8_t hdr[BANK_HDR];
    hdr[0] = 'F'; hdr[1] = 'W'; hdr[2] = 'I'; hdr[3] = '1';
    put32(hdr + 4, (uint32_t)fwlen);
    put32(hdr + 8, crc32(fw, fwlen));
    int written = 0;
    for (int i = 0; i < BANK_HDR; i++) {
        if (cut_at >= 0 && written >= cut_at) return 0;
        f->bank[slot][i] &= hdr[i];
        written++;
    }
    for (int i = 0; i < fwlen; i++) {
        if (cut_at >= 0 && written >= cut_at) return 0;
        f->bank[slot][BANK_HDR + i] &= fw[i];
        written++;
    }
    return 1;
}

static int bank_valid(NorFlash *f, int slot, uint32_t *len_out,
                      uint32_t *crc_out) {
    if (slot != 0 && slot != 1) return 0;
    uint8_t *b = f->bank[slot];
    if (b[0] != 'F' || b[1] != 'W' || b[2] != 'I' || b[3] != '1') return 0;
    uint32_t len = get32(b + 4);
    if (len == 0u || len > (uint32_t)FW_MAX) return 0;
    uint32_t crc = get32(b + 8);
    if (crc32(b + BANK_HDR, (int)len) != crc) return 0;
    if (len_out != NULL) *len_out = len;
    if (crc_out != NULL) *crc_out = crc;
    return 1;
}

static int meta_slot_valid(NorFlash *f, int i, F_OtaAB *ab, uint32_t *seq) {
    uint8_t *m = f->meta[i];
    for (int k = META_BYTES; k < META_SLOT_SIZE; k++)
        if (m[k] != 0xFF) return 0;
    if (get32(m + 56) != crc32(m, 56)) return 0;
    uint32_t s = get32(m + 52);
    if (s == 0u) return 0;
    F_Result_s_OtaAB_i32 r = fn_ota_ab_import(sl(m, META_REC));
    if (!r.ok) return 0;
    if (ab != NULL) *ab = r.val;
    if (seq != NULL) *seq = s;
    return 1;
}

static int meta_load(NorFlash *f, F_OtaAB *ab, uint32_t *seq_out,
                     int *slot_out) {
    int best = -1;
    uint32_t best_seq = 0u;
    F_OtaAB best_ab;
    for (int i = 0; i < META_SLOTS; i++) {
        F_OtaAB cur;
        uint32_t seq = 0u;
        if (!meta_slot_valid(f, i, &cur, &seq)) continue;
        if (best < 0 || seq > best_seq) {
            best = i;
            best_seq = seq;
            best_ab = cur;
        }
    }
    if (best < 0) return 0;
    *ab = best_ab;
    if (seq_out != NULL) *seq_out = best_seq;
    if (slot_out != NULL) *slot_out = best;
    return 1;
}

static int meta_write(NorFlash *f, F_OtaAB *ab, int cut_at) {
    int current = -1;
    uint32_t current_seq = 0u;
    for (int i = 0; i < META_SLOTS; i++) {
        uint32_t seq = 0u;
        if (!meta_slot_valid(f, i, NULL, &seq)) continue;
        if (current < 0 || seq > current_seq) {
            current = i;
            current_seq = seq;
        }
    }
    int target = current == 0 ? 1 : 0;
    uint32_t next_seq = current < 0 ? 1u : current_seq + 1u;
    for (int i = 0; i < META_SLOT_SIZE; i++) f->meta[target][i] = 0xFF;
    uint8_t buf[META_SLOT_SIZE];
    for (int i = 0; i < META_SLOT_SIZE; i++) buf[i] = 0xFF;
    F_Result_i32_i32 er = fn_ota_ab_export(ab, sl(buf, META_REC));
    if (!er.ok || er.val != META_REC) return 0;
    put32(buf + 52, next_seq);
    put32(buf + 56, crc32(buf, 56));
    for (int i = 0; i < META_BYTES; i++) {
        if (cut_at >= 0 && i >= cut_at) return 0;
        f->meta[target][i] &= buf[i];
    }
    return 1;
}

static BootResult sim_boot_cut(NorFlash *f, int meta_cut) {
    BootResult b;
    b.ok = 0;
    b.slot = -1;
    b.event = BOOT_FAILED;
    b.active = 0;
    b.state = 0;
    b.ver = 0u;
    b.floor = 0u;
    b.mask = 0;
    b.trial_started = 0;
    F_OtaAB ab;
    if (!meta_load(f, &ab, NULL, NULL)) return b;
    int active = (int)fn_ota_ab_active(&ab);
    uint32_t alen = 0u, acrc = 0u, olen = 0u, ocrc = 0u;
    int active_ok = bank_valid(f, active, &alen, &acrc);
    int other_ok = bank_valid(f, 1 - active, &olen, &ocrc);
    int stage_ok = 0;
    if ((int)fn_ota_ab_state(&ab) == 3) {
        stage_ok = active_ok &&
                   alen == fn_ota_ab_stage_size(&ab) &&
                   acrc == fn_ota_ab_stage_crc(&ab);
    }
    int started = nor_trial_started(f) ? 1 : 0;
    F_Result_s_OtaBoot_i32 pr = fn_ota_boot_decide(
        &ab, active, active_ok, other_ok, stage_ok, started);
    if (!pr.ok) return b;
    F_OtaBoot plan = pr.val;
    if (plan.action == BOOT_FAILED) return b;
    if (plan.persist) {
        if (!meta_write(f, &ab, meta_cut)) return b;
    }
    if (plan.trial_started != 0) nor_trial_mark(f);
    else nor_trial_clear(f);
    b.ok = 1;
    b.slot = plan.slot;
    b.event = plan.action;
    b.active = plan.active;
    b.state = plan.state;
    b.ver = plan.ver;
    b.floor = plan.rollback_floor;
    b.mask = plan.mask;
    b.trial_started = plan.trial_started;
    return b;
}

static BootResult sim_boot(NorFlash *f) {
    return sim_boot_cut(f, -1);
}

static void put_tlv_sig(uint8_t *out, int *off, uint32_t key_id) {
    put16(out + *off, 5u);
    put16(out + *off + 2, 68u);
    put32(out + *off + 4, key_id);
    for (int i = 0; i < 64; i++) out[*off + 8 + i] = test_sig[i];
    *off += 72;
}

static void print_boot(const char *label, BootResult b) {
    bsp_puts(label);
    bsp_puts(" ok="); put_i32(b.ok);
    bsp_puts(" event="); put_i32(b.event);
    bsp_puts(" slot="); put_i32(b.slot);
    bsp_puts(" active="); put_i32(b.active);
    bsp_puts(" state="); put_i32(b.state);
    bsp_puts(" ver="); put_u32(b.ver);
    bsp_puts(" floor="); put_u32(b.floor);
    bsp_puts(" mask="); put_i32(b.mask);
    bsp_puts(" trial="); put_i32(b.trial_started);
    bsp_puts("\n");
}

int main(void) {
    bsp_puts("cortex_m_ota secure bsp\n");

    int plen = 52;
    for (int i = 0; i < 52; i++) g_payload[i] = test_meta[i];
    put_tlv_sig(g_payload, &plen, KEY_ID);
    expect(plen == 124, "signed policy length");

    F_Result_i32_i32 ob = fn_ota_build(
        1u, (uint16_t)PKG_FLAGS, sl(g_payload, plen),
        sl(g_frame, (int32_t)sizeof g_frame));
    expect(ob.ok && ob.val == 140, "ota frame build");
    int flen = ob.val;

    F_Result_i32_i32 cobs = fn_framing_cobs_encode(
        sl(g_frame, flen), sl(g_wire, (int32_t)sizeof g_wire - 1));
    expect(cobs.ok && cobs.val > 0 &&
           cobs.val < (int32_t)sizeof g_wire - 1, "cobs encode");
    if (!cobs.ok || cobs.val <= 0 ||
        cobs.val >= (int32_t)sizeof g_wire - 1) return 1;
    g_wire[cobs.val] = 0u;
    int cobs_wire = cobs.val + 1;
    for (int i = 0; i < cobs_wire; i++) g_wire_cobs[i] = g_wire[i];

    F_OtaDevice dev;
    dev.hw_id = HW_ID;
    dev.current_version = FACTORY_VERSION;
    dev.rollback_floor = FACTORY_FLOOR;
    dev.required_flags = 1u;
    dev.forbidden_flags = 2u;

    F_Result_s_SecureCollect_i32 cr = fn_secure_ota_collect(
        sl(g_wire, cobs_wire), 0, 37, 8, 3u, 5u, 0xCCu,
        sl(g_staging, (int32_t)sizeof g_staging));
    expect(cr.ok && cr.val.stored == plen && cr.val.flags == PKG_FLAGS &&
           cr.val.phase == 2 && cr.val.total_len == (uint32_t)plen &&
           cr.val.ends == 1, "classic cobs collect");
    bsp_puts("transport classic ok="); put_i32(cr.ok ? 1 : 0);
    bsp_puts(" wire="); put_i32(cobs_wire);
    bsp_puts(" msgs="); put_i32(cr.val.messages);
    bsp_puts(" frames="); put_i32(cr.val.frames);
    bsp_puts(" fc="); put_i32(cr.val.flow_controls);
    bsp_puts(" ends="); put_i32(cr.val.ends);
    bsp_puts(" stored="); put_i32(cr.val.stored);
    bsp_puts(" flags="); put_u32((uint32_t)cr.val.flags);
    bsp_puts("\n");

    F_Result_s_OtaPolicyInfo_i32 vr = fn_secure_ota_verify(
        sl(g_staging, cr.val.stored), cr.val.flags, dev, KEY_ID,
        sl((void *)test_pk, 32));
    uint32_t fwcrc = 0u;
    int verify_fields = 0;
    if (vr.ok) {
        fwcrc = crc32((const uint8_t *)vr.val.firmware.data,
                      (int)vr.val.firmware.len);
        verify_fields = vr.val.hw_id == HW_ID && vr.val.version == 5u &&
                        vr.val.rollback_floor == 4u &&
                        vr.val.firmware.len == 24 &&
                        memcmp(vr.val.firmware.data, test_meta + 28, 24) == 0;
    }
    expect(vr.ok && verify_fields, "ed25519 signed policy verified");
    bsp_puts("verify ok="); put_i32(vr.ok ? 1 : 0);
    bsp_puts(" ver="); put_u32(vr.val.version);
    bsp_puts(" floor="); put_u32(vr.val.rollback_floor);
    bsp_puts(" fwlen="); put_i32(vr.val.firmware.len);
    bsp_puts(" fwcrc="); put_u32(fwcrc);
    bsp_puts("\n");

    for (int i = 0; i < (int)sizeof g_staging_fd; i++)
        g_staging_fd[i] = 0u;
    F_Result_i32_i32 slip = fn_framing_slip_encode(
        sl(g_frame, flen), sl(g_wire, (int32_t)sizeof g_wire));
    expect(slip.ok && slip.val > 0 && slip.val < (int32_t)sizeof g_wire,
           "slip encode");
    if (!slip.ok || slip.val <= 0 ||
        slip.val >= (int32_t)sizeof g_wire) return 1;
    F_Result_s_SecureCollect_i32 cr2 = fn_secure_ota_collect(
        sl(g_wire, slip.val), 1, 80, 64, 2u, 0xF2u, 0xAAu,
        sl(g_staging_fd, (int32_t)sizeof g_staging_fd));
    int fd_same = cr2.ok && cr2.val.stored == plen &&
                  memcmp(g_staging, g_staging_fd, (size_t)plen) == 0;
    expect(cr2.ok && cr2.val.stored == plen && cr2.val.flags == PKG_FLAGS &&
           cr2.val.phase == 2 && cr2.val.ends == 1 && fd_same,
           "can fd slip collect");
    bsp_puts("transport fd ok="); put_i32(cr2.ok ? 1 : 0);
    bsp_puts(" wire="); put_i32(slip.val);
    bsp_puts(" msgs="); put_i32(cr2.val.messages);
    bsp_puts(" frames="); put_i32(cr2.val.frames);
    bsp_puts(" fc="); put_i32(cr2.val.flow_controls);
    bsp_puts(" ends="); put_i32(cr2.val.ends);
    bsp_puts(" stored="); put_i32(cr2.val.stored);
    bsp_puts(" match="); put_i32(fd_same ? 1 : 0);
    bsp_puts("\n");

    F_Result_s_SecureCollect_i32 cchunk = fn_secure_ota_collect(
        sl(g_wire, slip.val), 0, 0, 8, 3u, 5u, 0xCCu,
        sl(g_staging_fd, (int32_t)sizeof g_staging_fd));
    F_Result_s_SecureCollect_i32 cframe = fn_secure_ota_collect(
        sl(g_wire, slip.val), 0, 80, 9, 3u, 5u, 0xCCu,
        sl(g_staging_fd, (int32_t)sizeof g_staging_fd));
    F_Result_s_SecureCollect_i32 cstage = fn_secure_ota_collect(
        sl(g_wire, slip.val), 0, 80, 8, 3u, 5u, 0xCCu,
        sl(g_staging_fd, 0));
    F_Result_s_SecureCollect_i32 cmode = fn_secure_ota_collect(
        sl(g_wire, slip.val), 2, 80, 8, 3u, 5u, 0xCCu,
        sl(g_staging_fd, (int32_t)sizeof g_staging_fd));
    F_Result_s_SecureCollect_i32 csmall = fn_secure_ota_collect(
        sl(g_wire, slip.val), 1, 80, 64, 2u, 0xF2u, 0xAAu,
        sl(g_staging_fd, 16));
    int cfg_chunk_ok = !cchunk.ok && cchunk.err == F_SecureOtaError_BadConfig;
    int cfg_frame_ok = !cframe.ok && cframe.err == F_SecureOtaError_BadConfig;
    int cfg_stage_ok = !cstage.ok && cstage.err == F_SecureOtaError_BadConfig;
    int cfg_mode_ok = !cmode.ok &&
                      cmode.err == F_SecureOtaError_FramingFailed;
    int cfg_small_ok = !csmall.ok &&
                       csmall.err == F_SecureOtaError_UpdateFailed;
    expect(cfg_chunk_ok && cfg_frame_ok && cfg_stage_ok && cfg_mode_ok &&
           cfg_small_ok, "collect config and staging rejection");

    F_Result_s_SecureCollect_i32 sun = fn_secure_ota_collect(
        sl(g_wire, slip.val - 1), 1, 80, 64, 2u, 0xF2u, 0xAAu,
        sl(g_staging_fd, (int32_t)sizeof g_staging_fd));
    g_wire[slip.val] = 0x55u;
    F_Result_s_SecureCollect_i32 str = fn_secure_ota_collect(
        sl(g_wire, slip.val + 1), 1, 80, 64, 2u, 0xF2u, 0xAAu,
        sl(g_staging_fd, (int32_t)sizeof g_staging_fd));
    F_Result_s_SecureCollect_i32 cun = fn_secure_ota_collect(
        sl(g_wire_cobs, cobs_wire - 1), 0, 37, 8, 3u, 5u, 0xCCu,
        sl(g_staging_fd, (int32_t)sizeof g_staging_fd));
    g_wire_cobs[cobs_wire] = 0x55u;
    F_Result_s_SecureCollect_i32 ctr = fn_secure_ota_collect(
        sl(g_wire_cobs, cobs_wire + 1), 0, 37, 8, 3u, 5u, 0xCCu,
        sl(g_staging_fd, (int32_t)sizeof g_staging_fd));
    int slip_unterm_ok = !sun.ok && sun.err == F_SecureOtaError_FramingFailed;
    int slip_trail_ok = !str.ok && str.err == F_SecureOtaError_FramingFailed;
    int cobs_unterm_ok = !cun.ok && cun.err == F_SecureOtaError_FramingFailed;
    int cobs_trail_ok = !ctr.ok && ctr.err == F_SecureOtaError_FramingFailed;
    expect(slip_unterm_ok && slip_trail_ok && cobs_unterm_ok && cobs_trail_ok,
           "framing delimiter and trailing data rejection");
    bsp_puts("negative collect config=");
    put_i32((cfg_chunk_ok && cfg_frame_ok && cfg_stage_ok && cfg_mode_ok &&
             cfg_small_ok) ? 1 : 0);
    bsp_puts(" framing=");
    put_i32((slip_unterm_ok && slip_trail_ok && cobs_unterm_ok &&
             cobs_trail_ok) ? 1 : 0);
    bsp_puts("\n");

    for (int i = 0; i < (int)sizeof g_tamper; i++) g_tamper[i] = g_staging[i];
    g_tamper[28] ^= 0x01u;
    F_Result_s_OtaPolicyInfo_i32 bad = fn_secure_ota_verify(
        sl(g_tamper, cr.val.stored), cr.val.flags, dev, KEY_ID,
        sl((void *)test_pk, 32));
    F_Result_s_OtaPolicyInfo_i32 wk = fn_secure_ota_verify(
        sl(g_staging, cr.val.stored), cr.val.flags, dev, KEY_ID + 1u,
        sl((void *)test_pk, 32));
    F_Result_s_OtaPolicyInfo_i32 us = fn_secure_ota_verify(
        sl((void *)test_meta, 52), cr.val.flags, dev, KEY_ID,
        sl((void *)test_pk, 32));
    int tamper_ok = !bad.ok && bad.err == F_OtaPolicyError_BadSignature;
    int wrong_key_ok = !wk.ok && wk.err == F_OtaPolicyError_WrongKey;
    int unsigned_ok = !us.ok && us.err == F_OtaPolicyError_MissingSignature;
    expect(tamper_ok && wrong_key_ok && unsigned_ok, "signed policy rejection");
    bsp_puts("negative tampered="); put_i32(tamper_ok ? 1 : 0);
    bsp_puts(" err="); put_i32(bad.err);
    bsp_puts(" wrong_key="); put_i32(wrong_key_ok ? 1 : 0);
    bsp_puts(" err="); put_i32(wk.err);
    bsp_puts(" unsigned="); put_i32(unsigned_ok ? 1 : 0);
    bsp_puts(" err="); put_i32(us.err);
    bsp_puts("\n");

    F_OtaDevice baddev = dev;
    baddev.hw_id ^= 1u;
    F_Result_s_OtaPolicyInfo_i32 freqv = fn_secure_ota_verify(
        sl(g_staging, cr.val.stored), (uint16_t)4u, dev, KEY_ID,
        sl((void *)test_pk, 32));
    F_Result_s_OtaPolicyInfo_i32 fforb = fn_secure_ota_verify(
        sl(g_staging, cr.val.stored), (uint16_t)(PKG_FLAGS | 2u), dev, KEY_ID,
        sl((void *)test_pk, 32));
    F_Result_s_OtaPolicyInfo_i32 hwv = fn_secure_ota_verify(
        sl(g_staging, cr.val.stored), cr.val.flags, baddev, KEY_ID,
        sl((void *)test_pk, 32));
    F_Result_s_OtaPolicyInfo_i32 pkl = fn_secure_ota_verify(
        sl(g_staging, cr.val.stored), cr.val.flags, dev, KEY_ID,
        sl((void *)test_pk, 31));
    F_Result_s_OtaPolicyInfo_i32 trv = fn_secure_ota_verify(
        sl(g_staging, cr.val.stored - 1), cr.val.flags, dev, KEY_ID,
        sl((void *)test_pk, 32));
    int flags_req_ok = !freqv.ok &&
                       freqv.err == F_OtaPolicyError_FlagsRejected;
    int flags_forb_ok = !fforb.ok &&
                        fforb.err == F_OtaPolicyError_FlagsRejected;
    int hw_ok = !hwv.ok && hwv.err == F_OtaPolicyError_WrongHardware;
    int pk_len_ok = !pkl.ok && pkl.err == F_OtaPolicyError_BadSignature;
    int trunc_pk_ok = !trv.ok && trv.err == F_OtaPolicyError_BadTlv;
    expect(flags_req_ok && flags_forb_ok && hw_ok && pk_len_ok && trunc_pk_ok,
           "policy header and key rejection");
    bsp_puts("negative policy flags_req="); put_i32(flags_req_ok ? 1 : 0);
    bsp_puts(" flags_forb="); put_i32(flags_forb_ok ? 1 : 0);
    bsp_puts(" hw="); put_i32(hw_ok ? 1 : 0);
    bsp_puts(" keylen="); put_i32(pk_len_ok ? 1 : 0);
    bsp_puts(" trunc="); put_i32(trunc_pk_ok ? 1 : 0);
    bsp_puts("\n");

    nor_erase_all(&g_base);
    uint8_t factory_fw[24];
    for (int i = 0; i < 24; i++) factory_fw[i] = (uint8_t)(0x20 + i);
    expect(nor_bank_program(&g_base, 0, factory_fw, 24, -1),
           "factory program");
    F_Result_s_OtaAB_i32 ab0 = fn_ota_ab_new(
        0, FACTORY_VERSION, 0u, 1, FACTORY_FLOOR);
    expect(ab0.ok, "factory ab");
    expect(meta_write(&g_base, &ab0.val, -1), "factory meta");
    g_tmp = g_base;
    BootResult b = sim_boot(&g_tmp);
    print_boot("factory_boot", b);
    expect(b.ok && b.event == BOOT_STABLE && b.slot == 0 &&
           b.ver == FACTORY_VERSION && b.floor == FACTORY_FLOOR &&
           b.mask == 1 && b.trial_started == 0, "factory boots stable");

    F_OtaAB ab;
    expect(meta_load(&g_base, &ab, NULL, NULL), "load factory ab");
    F_Result_i32_i32 br = fn_ota_ab_begin(&ab);
    expect(br.ok, "ota begin");

    int begin_safe = 0;
    int begin_points = META_BYTES + 1;
    for (int cut = 0; cut <= META_BYTES; cut++) {
        g_tmp = g_base;
        F_OtaAB cab;
        expect(meta_load(&g_tmp, &cab, NULL, NULL), "begin cut load");
        fn_ota_ab_begin(&cab);
        meta_write(&g_tmp, &cab, cut);
        BootResult cb = sim_boot(&g_tmp);
        int ok = cb.ok && cb.event == BOOT_STABLE && cb.slot == 0 &&
                 cb.ver == FACTORY_VERSION && cb.floor == FACTORY_FLOOR &&
                 cb.mask == 1 && cb.trial_started == 0;
        expect(ok, "begin cut boots old");
        if (ok) begin_safe++;
    }
    bsp_puts("powerloss begin_cuts points="); put_i32(begin_points);
    bsp_puts(" safe="); put_i32(begin_safe);
    bsp_puts("\n");

    g_after_begin = g_base;
    expect(meta_write(&g_after_begin, &ab, -1), "persist begin");
    g_erased = g_after_begin;
    nor_bank_erase(&g_erased, 1);
    g_tmp = g_erased;
    b = sim_boot(&g_tmp);
    expect(b.ok && b.event == BOOT_STABLE && b.slot == 0 &&
           b.ver == FACTORY_VERSION, "boot after bank erase");

    const uint8_t *fw = (const uint8_t *)vr.val.firmware.data;
    uint32_t fwlen = (uint32_t)vr.val.firmware.len;
    int bank_safe = 0;
    int bank_points = BANK_HDR + (int)fwlen + 1;
    for (int cut = 0; cut < BANK_HDR + (int)fwlen + 1; cut++) {
        g_tmp = g_erased;
        nor_bank_program(&g_tmp, 1, fw, (int)fwlen, cut);
        BootResult cb = sim_boot(&g_tmp);
        int ok = cb.ok && cb.event == BOOT_STABLE && cb.slot == 0 &&
                 cb.ver == FACTORY_VERSION && cb.floor == FACTORY_FLOOR &&
                 cb.mask == 1 && cb.trial_started == 0;
        expect(ok, "bank program cut boots old");
        if (ok) bank_safe++;
    }
    bsp_puts("powerloss bank_cuts points="); put_i32(bank_points);
    bsp_puts(" safe="); put_i32(bank_safe);
    bsp_puts("\n");

    g_pre_commit = g_erased;
    expect(nor_bank_program(&g_pre_commit, 1, fw, (int)fwlen, -1),
           "program target bank");

    F_Result_i32_i32 sr = fn_ota_ab_stage_ready(
        &ab, vr.val, (uint16_t)PKG_FLAGS, fwlen, fwcrc);
    expect(sr.ok, "stage ready");
    F_Result_i32_i32 cm = fn_ota_ab_commit(&ab);
    expect(cm.ok && fn_ota_ab_active(&ab) == 1 &&
           (int)fn_ota_ab_state(&ab) == 3, "commit trial");

    g_tmp = g_pre_commit;
    b = sim_boot(&g_tmp);
    expect(b.ok && b.event == BOOT_STABLE && b.slot == 0 &&
           b.ver == FACTORY_VERSION, "boot before trial metadata");

    g_after_trial = g_pre_commit;
    expect(meta_write(&g_after_trial, &ab, -1), "persist trial metadata");
    g_trial_run = g_after_trial;
    b = sim_boot(&g_trial_run);
    print_boot("trial_boot", b);
    expect(b.ok && b.event == BOOT_TRIAL && b.slot == 1 &&
           b.active == 1 && b.state == 3 && b.ver == 5u &&
           b.floor == FACTORY_FLOOR && b.mask == 3 &&
           b.trial_started == 1 && nor_trial_started(&g_trial_run),
           "signed v5 trial boot");

    int trial_old = 0, trial_new = 0;
    for (int cut = 0; cut <= META_BYTES; cut++) {
        g_tmp = g_pre_commit;
        meta_write(&g_tmp, &ab, cut);
        BootResult cb = sim_boot(&g_tmp);
        if (cut < META_BYTES) {
            int ok = cb.ok && cb.event == BOOT_STABLE && cb.slot == 0 &&
                     cb.ver == FACTORY_VERSION && cb.mask == 1 &&
                     cb.trial_started == 0;
            expect(ok, "trial metadata cut boots old");
            if (ok) trial_old++;
        } else {
            int ok = cb.ok && cb.event == BOOT_TRIAL && cb.slot == 1 &&
                     cb.state == 3 && cb.ver == 5u && cb.trial_started == 1;
            expect(ok, "trial metadata complete boots new");
            if (ok) trial_new++;
        }
    }
    bsp_puts("powerloss trial_meta_cuts points="); put_i32(META_BYTES + 1);
    bsp_puts(" old="); put_i32(trial_old);
    bsp_puts(" new="); put_i32(trial_new);
    bsp_puts("\n");

    g_tmp = g_after_trial;
    g_tmp.trial[0] &= 0x00;
    b = sim_boot(&g_tmp);
    bsp_puts("powerloss partial_marker ok="); put_i32(b.ok ? 1 : 0);
    bsp_puts(" event="); put_i32(b.event);
    bsp_puts(" slot="); put_i32(b.slot);
    bsp_puts(" ver="); put_u32(b.ver);
    bsp_puts(" mask="); put_i32(b.mask);
    bsp_puts(" trial="); put_i32(b.trial_started);
    bsp_puts("\n");
    expect(b.ok && b.event == BOOT_ROLLBACK && b.slot == 0 &&
           b.ver == FACTORY_VERSION && b.mask == 1 &&
           b.trial_started == 0 && !nor_trial_started(&g_tmp),
           "partial trial marker triggers rollback");

    int rollback_safe = 0;
    for (int cut = 0; cut <= META_BYTES; cut++) {
        g_tmp = g_trial_run;
        sim_boot_cut(&g_tmp, cut);
        BootResult cb = sim_boot(&g_tmp);
        int ok;
        if (cut < META_BYTES) {
            ok = cb.ok && cb.event == BOOT_ROLLBACK && cb.slot == 0 &&
                 cb.ver == FACTORY_VERSION && cb.floor == FACTORY_FLOOR &&
                 cb.mask == 1 && cb.trial_started == 0 &&
                 !nor_trial_started(&g_tmp);
            expect(ok, "rollback metadata cut recovers old");
        } else {
            ok = cb.ok && cb.event == BOOT_STABLE && cb.slot == 0 &&
                 cb.ver == FACTORY_VERSION && cb.floor == FACTORY_FLOOR &&
                 cb.mask == 1 && cb.trial_started == 0 &&
                 !nor_trial_started(&g_tmp);
            expect(ok, "rollback metadata complete");
        }
        if (ok) rollback_safe++;
    }
    bsp_puts("powerloss rollback_cuts points="); put_i32(META_BYTES + 1);
    bsp_puts(" safe="); put_i32(rollback_safe);
    bsp_puts("\n");

    g_tmp = g_after_trial;
    g_tmp.bank[1][BANK_HDR + 7] ^= 0x5Au;
    b = sim_boot(&g_tmp);
    bsp_puts("powerloss bad_trial ok="); put_i32(b.ok ? 1 : 0);
    bsp_puts(" event="); put_i32(b.event);
    bsp_puts(" slot="); put_i32(b.slot);
    bsp_puts(" ver="); put_u32(b.ver);
    bsp_puts(" mask="); put_i32(b.mask);
    bsp_puts(" trial="); put_i32(b.trial_started);
    bsp_puts("\n");
    expect(b.ok && b.event == BOOT_ROLLBACK_BAD_IMAGE && b.slot == 0 &&
           b.ver == FACTORY_VERSION && b.mask == 1 && b.trial_started == 0,
           "bad trial image rolls back");

    int confirm_old = 0, confirm_new = 0;
    for (int cut = 0; cut <= META_BYTES; cut++) {
        g_tmp = g_trial_run;
        F_OtaAB cab;
        expect(meta_load(&g_tmp, &cab, NULL, NULL), "confirm cut load");
        fn_ota_ab_confirm(&cab);
        meta_write(&g_tmp, &cab, cut);
        BootResult cb = sim_boot(&g_tmp);
        if (cut < META_BYTES) {
            int ok = cb.ok && cb.event == BOOT_ROLLBACK && cb.slot == 0 &&
                     cb.ver == FACTORY_VERSION && cb.floor == FACTORY_FLOOR &&
                     cb.mask == 1;
            expect(ok, "confirm cut rolls back safely");
            if (ok) confirm_old++;
        } else {
            int ok = cb.ok && cb.event == BOOT_STABLE && cb.slot == 1 &&
                     cb.ver == 5u && cb.floor == 4u && cb.mask == 3 &&
                     cb.trial_started == 0;
            expect(ok, "confirm durable boots new");
            if (ok) confirm_new++;
        }
    }
    bsp_puts("powerloss confirm_cuts points="); put_i32(META_BYTES + 1);
    bsp_puts(" rolled_back="); put_i32(confirm_old);
    bsp_puts(" confirmed="); put_i32(confirm_new);
    bsp_puts("\n");

    g_confirmed = g_trial_run;
    F_OtaAB ctab;
    expect(meta_load(&g_confirmed, &ctab, NULL, NULL), "load trial for confirm");
    expect(fn_ota_ab_confirm(&ctab).ok, "confirm v5");
    expect(meta_write(&g_confirmed, &ctab, -1), "persist confirm");
    g_tmp = g_confirmed;
    b = sim_boot(&g_tmp);
    print_boot("confirmed_boot", b);
    expect(b.ok && b.event == BOOT_STABLE && b.slot == 1 &&
           b.active == 1 && b.state == 0 && b.ver == 5u &&
           b.floor == 4u && b.mask == 3 && b.trial_started == 0,
           "confirmed v5 stable boot");

    F_OtaAB stab;
    expect(meta_load(&g_confirmed, &stab, NULL, NULL), "load confirmed ab");
    F_Result_i32_i32 rb = fn_ota_ab_rollback(&stab);
    bsp_puts("anti_rollback blocked="); put_i32(!rb.ok ? 1 : 0);
    bsp_puts(" err="); put_i32(rb.err);
    bsp_puts(" active="); put_i32((int)fn_ota_ab_active(&stab));
    bsp_puts(" floor="); put_u32(fn_ota_ab_rollback_floor(&stab));
    bsp_puts("\n");
    expect(!rb.ok && rb.err == F_OtaAbError_RollbackBlocked &&
           (int)fn_ota_ab_active(&stab) == 1 &&
           fn_ota_ab_rollback_floor(&stab) == 4u,
           "idle rollback blocked by floor");

    g_tmp = g_confirmed;
    g_tmp.bank[1][BANK_HDR + 3] ^= 0x11u;
    b = sim_boot(&g_tmp);
    bsp_puts("corrupt_confirmed fail_closed="); put_i32(!b.ok ? 1 : 0);
    bsp_puts(" event="); put_i32(b.event);
    bsp_puts(" slot="); put_i32(b.slot);
    bsp_puts("\n");
    expect(!b.ok && b.event == BOOT_FAILED, "corrupted confirmed fails closed");

    bsp_puts("cortex_m_ota checks="); put_i32(g_checks);
    bsp_puts(" failures="); put_i32(g_failures);
    bsp_puts("\ndone\n");
    return g_failures == 0 ? 0 : 1;
}
