#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "updater.h"

void fennec_kernel_panic(const char *msg, int32_t line) {
    printf("PANIC line=%d msg=%s\n", (int)line, msg);
    exit(2);
}

#define BANK_SIZE 512
#define BANK_HDR 12
#define META_SLOTS 2
#define META_SLOT_SIZE 64
#define META_BYTES 60
#define META_REC 52
#define HW_ID 0x11223344u
#define PKG_FLAGS 0x0001u
#define FW_MAX (BANK_SIZE - BANK_HDR)

static F_slice sl(void *p, int32_t n) {
    F_slice s;
    s.data = p;
    s.len = n;
    return s;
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

typedef struct {
    uint8_t bank[2][BANK_SIZE];
    uint8_t meta[META_SLOTS][META_SLOT_SIZE];
    uint8_t trial[2];
} NorFlash;

enum {
    BOOT_STABLE = 0,
    BOOT_STABLE_REPAIR = 1,
    BOOT_TRIAL = 2,
    BOOT_ROLLBACK = 3,
    BOOT_ROLLBACK_BAD_IMAGE = 4,
    BOOT_FAILED = 5
};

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

static int failures = 0;
static int checks = 0;

static void expect(int cond, const char *what) {
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL %s\n", what);
    }
}

static void nor_erase_all(NorFlash *f) {
    memset(f, 0xFF, sizeof(*f));
}

static void nor_bank_erase(NorFlash *f, int slot) {
    memset(f->bank[slot], 0xFF, BANK_SIZE);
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
    if (len == 0 || len > FW_MAX) return 0;
    uint32_t crc = get32(b + 8);
    if (crc32(b + BANK_HDR, (int)len) != crc) return 0;
    if (len_out) *len_out = len;
    if (crc_out) *crc_out = crc;
    return 1;
}

static int meta_slot_valid(NorFlash *f, int i, F_OtaAB *ab, uint32_t *seq) {
    uint8_t *m = f->meta[i];
    for (int k = META_BYTES; k < META_SLOT_SIZE; k++)
        if (m[k] != 0xFF) return 0;
    if (get32(m + 56) != crc32(m, 56)) return 0;
    uint32_t s = get32(m + 52);
    if (s == 0) return 0;
    F_Result_s_OtaAB_i32 r = fn_ota_ab_import(sl(m, META_REC));
    if (!r.ok) return 0;
    if (ab) *ab = r.val;
    if (seq) *seq = s;
    return 1;
}

static int meta_load(NorFlash *f, F_OtaAB *ab, uint32_t *seq_out,
                     int *slot_out) {
    int best = -1;
    uint32_t best_seq = 0;
    F_OtaAB best_ab;
    for (int i = 0; i < META_SLOTS; i++) {
        F_OtaAB cur;
        uint32_t seq = 0;
        if (!meta_slot_valid(f, i, &cur, &seq)) continue;
        if (best < 0 || seq > best_seq) {
            best = i;
            best_seq = seq;
            best_ab = cur;
        }
    }
    if (best < 0) return 0;
    *ab = best_ab;
    if (seq_out) *seq_out = best_seq;
    if (slot_out) *slot_out = best;
    return 1;
}

static int meta_write(NorFlash *f, F_OtaAB *ab, int cut_at) {
    int current = -1;
    uint32_t current_seq = 0;
    for (int i = 0; i < META_SLOTS; i++) {
        uint32_t seq = 0;
        if (!meta_slot_valid(f, i, NULL, &seq)) continue;
        if (current < 0 || seq > current_seq) {
            current = i;
            current_seq = seq;
        }
    }
    int target = current == 0 ? 1 : 0;
    uint32_t next_seq = current < 0 ? 1u : current_seq + 1u;
    memset(f->meta[target], 0xFF, META_SLOT_SIZE);
    uint8_t buf[META_SLOT_SIZE];
    memset(buf, 0xFF, sizeof(buf));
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
    memset(&b, 0, sizeof(b));
    b.slot = -1;
    b.event = BOOT_FAILED;
    F_OtaAB ab;
    if (!meta_load(f, &ab, NULL, NULL)) return b;
    int state = (int)fn_ota_ab_state(&ab);
    int active = (int)fn_ota_ab_active(&ab);
    uint32_t alen = 0, acrc = 0, olen = 0, ocrc = 0;
    int active_ok = bank_valid(f, active, &alen, &acrc);
    int other_ok = bank_valid(f, 1 - active, &olen, &ocrc);
    int stage_ok = 0;
    if (state == 3) {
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

static void put_tlv_u32(uint8_t *out, int *off, uint16_t kind, uint32_t v) {
    out[(*off)++] = (uint8_t)(kind & 255u);
    out[(*off)++] = (uint8_t)(kind >> 8);
    out[(*off)++] = 4;
    out[(*off)++] = 0;
    put32(out + *off, v);
    *off += 4;
}

static void put_tlv_bytes(uint8_t *out, int *off, uint16_t kind,
                          const uint8_t *v, int n) {
    out[(*off)++] = (uint8_t)(kind & 255u);
    out[(*off)++] = (uint8_t)(kind >> 8);
    out[(*off)++] = (uint8_t)(n & 255);
    out[(*off)++] = (uint8_t)((n >> 8) & 255);
    for (int i = 0; i < n; i++) out[(*off)++] = v[i];
}

static int build_policy(uint8_t *out, uint32_t ver, uint32_t floor,
                        const uint8_t *fw, int fwlen) {
    int off = 0;
    put_tlv_u32(out, &off, 1, HW_ID);
    put_tlv_u32(out, &off, 2, ver);
    put_tlv_u32(out, &off, 3, floor);
    put_tlv_bytes(out, &off, 4, fw, fwlen);
    return off;
}

static int prepare_policy(NorFlash *f, const uint8_t *fw, int fwlen,
                          uint32_t ver, uint32_t floor,
                          F_OtaPolicyInfo *info) {
    static uint8_t policy[384];
    int plen = build_policy(policy, ver, floor, fw, fwlen);
    F_OtaAB ab;
    if (!meta_load(f, &ab, NULL, NULL)) return 0;
    F_OtaDevice dev;
    dev.hw_id = HW_ID;
    dev.current_version = fn_ota_ab_active_version(&ab);
    dev.rollback_floor = fn_ota_ab_rollback_floor(&ab);
    dev.required_flags = (uint16_t)PKG_FLAGS;
    dev.forbidden_flags = 0;
    F_Result_s_OtaPolicyInfo_i32 pr = fn_ota_policy_check(
        sl(policy, plen), (uint16_t)PKG_FLAGS, dev);
    if (!pr.ok) return 0;
    if (pr.val.firmware.len != (int64_t)fwlen) return 0;
    *info = pr.val;
    return 1;
}

int main(void) {
    uint8_t fw1[32], fw2[96];
    for (int i = 0; i < 32; i++) fw1[i] = (uint8_t)(0x10 + i);
    for (int i = 0; i < 96; i++) fw2[i] = (uint8_t)(i * 3 + 0x40);

    NorFlash base;
    nor_erase_all(&base);
    expect(nor_bank_program(&base, 0, fw1, 32, -1), "factory program");
    F_Result_s_OtaAB_i32 ab0 = fn_ota_ab_new(0, 1u, 0u, 1, 1u);
    expect(ab0.ok, "factory ab");
    expect(meta_write(&base, &ab0.val, -1), "factory meta");

    NorFlash probe = base;
    BootResult b = sim_boot(&probe);
    printf("powerloss factory ok=%d event=%d slot=%d ver=%u floor=%u trial=%d\n",
           b.ok, b.event, b.slot, (unsigned)b.ver, (unsigned)b.floor,
           b.trial_started);
    expect(b.ok && b.event == BOOT_STABLE && b.slot == 0 && b.ver == 1u &&
           b.floor == 1u && b.trial_started == 0, "factory boot");

    F_OtaPolicyInfo info;
    expect(prepare_policy(&base, fw2, 96, 2u, 1u, &info), "v2 policy");
    uint32_t fwlen = (uint32_t)info.firmware.len;
    uint32_t fwcrc = crc32(fw2, 96);
    expect(fwlen == 96u && fwcrc == crc32((const uint8_t *)info.firmware.data, 96),
           "v2 firmware metadata");

    F_OtaAB ab;
    expect(meta_load(&base, &ab, NULL, NULL), "load base");
    F_Result_i32_i32 r = fn_ota_ab_begin(&ab);
    expect(r.ok, "begin");
    NorFlash after_begin = base;
    expect(meta_write(&after_begin, &ab, -1), "persist begin");
    NorFlash erased_bank = after_begin;
    nor_bank_erase(&erased_bank, 1);
    NorFlash pre_commit = erased_bank;
    expect(nor_bank_program(&pre_commit, 1, fw2, 96, -1), "program target");

    int begin_safe = 0;
    for (int cut = 0; cut <= META_BYTES; cut++) {
        NorFlash c = base;
        F_OtaAB cab;
        expect(meta_load(&c, &cab, NULL, NULL), "begin cut load");
        fn_ota_ab_begin(&cab);
        meta_write(&c, &cab, cut);
        BootResult cb = sim_boot(&c);
        int ok = cb.ok && cb.event == BOOT_STABLE && cb.slot == 0 &&
                 cb.ver == 1u && cb.floor == 1u && cb.mask == 1;
        expect(ok, "begin cut boots old");
        if (ok) begin_safe++;
    }
    printf("powerloss begin_cuts points=%d safe=%d\n", META_BYTES + 1,
           begin_safe);

    NorFlash erased_probe = after_begin;
    nor_bank_erase(&erased_probe, 1);
    b = sim_boot(&erased_probe);
    expect(b.ok && b.event == BOOT_STABLE && b.slot == 0 && b.ver == 1u,
           "boot after bank erase");

    int bank_safe = 0;
    int bank_points = BANK_HDR + 96 + 1;
    for (int cut = 0; cut < BANK_HDR + 96 + 1; cut++) {
        NorFlash c = erased_bank;
        nor_bank_program(&c, 1, fw2, 96, cut);
        BootResult cb = sim_boot(&c);
        int ok = cb.ok && cb.event == BOOT_STABLE && cb.slot == 0 &&
                 cb.ver == 1u && cb.floor == 1u && cb.mask == 1;
        expect(ok, "bank program cut boots old");
        if (ok) bank_safe++;
    }
    printf("powerloss bank_cuts points=%d safe=%d\n", bank_points, bank_safe);

    r = fn_ota_ab_stage_ready(&ab, info, (uint16_t)PKG_FLAGS, fwlen, fwcrc);
    expect(r.ok, "stage ready");
    r = fn_ota_ab_commit(&ab);
    expect(r.ok, "commit");

    NorFlash pre_trial_probe = pre_commit;
    b = sim_boot(&pre_trial_probe);
    expect(b.ok && b.event == BOOT_STABLE && b.slot == 0 && b.ver == 1u,
           "boot before trial meta persisted");

    NorFlash after_trial = pre_commit;
    expect(meta_write(&after_trial, &ab, -1), "persist trial");
    NorFlash trial_run = after_trial;
    b = sim_boot(&trial_run);
    printf("powerloss trial ok=%d event=%d slot=%d state=%d ver=%u floor=%u mask=%d trial=%d\n",
           b.ok, b.event, b.slot, b.state, (unsigned)b.ver,
           (unsigned)b.floor, b.mask, b.trial_started);
    expect(b.ok && b.event == BOOT_TRIAL && b.slot == 1 && b.state == 3 &&
           b.ver == 2u && b.floor == 1u && b.mask == 3 &&
           b.trial_started == 1, "v2 trial boot");
    expect(nor_trial_started(&trial_run), "trial marker persisted");

    int trial_old = 0, trial_new = 0;
    for (int cut = 0; cut <= META_BYTES; cut++) {
        NorFlash c = pre_commit;
        meta_write(&c, &ab, cut);
        BootResult cb = sim_boot(&c);
        if (cut < META_BYTES) {
            int ok = cb.ok && cb.event == BOOT_STABLE && cb.slot == 0 &&
                     cb.ver == 1u && cb.mask == 1 && cb.trial_started == 0;
            expect(ok, "trial meta cut boots old");
            if (ok) trial_old++;
        } else {
            int ok = cb.ok && cb.event == BOOT_TRIAL && cb.slot == 1 &&
                     cb.state == 3 && cb.ver == 2u && cb.trial_started == 1;
            expect(ok, "trial meta complete boot");
            if (ok) trial_new++;
        }
    }
    printf("powerloss trial_meta_cuts points=%d old=%d new=%d\n",
           META_BYTES + 1, trial_old, trial_new);

    NorFlash partial_marker = after_trial;
    partial_marker.trial[0] &= 0x00;
    b = sim_boot(&partial_marker);
    printf("powerloss partial_marker ok=%d event=%d slot=%d ver=%u mask=%d trial=%d\n",
           b.ok, b.event, b.slot, (unsigned)b.ver, b.mask, b.trial_started);
    expect(b.ok && b.event == BOOT_ROLLBACK && b.slot == 0 && b.ver == 1u &&
           b.mask == 1 && b.trial_started == 0 &&
           !nor_trial_started(&partial_marker), "partial marker triggers rollback");

    int rollback_safe = 0;
    for (int cut = 0; cut <= META_BYTES; cut++) {
        NorFlash c = trial_run;
        sim_boot_cut(&c, cut);
        BootResult cb = sim_boot(&c);
        int ok;
        if (cut < META_BYTES) {
            ok = cb.ok && cb.event == BOOT_ROLLBACK && cb.slot == 0 &&
                 cb.ver == 1u && cb.floor == 1u && cb.mask == 1 &&
                 cb.trial_started == 0 && !nor_trial_started(&c);
            expect(ok, "rollback metadata cut recovers old");
        } else {
            ok = cb.ok && cb.event == BOOT_STABLE && cb.slot == 0 &&
                 cb.ver == 1u && cb.floor == 1u && cb.mask == 1 &&
                 cb.trial_started == 0 && !nor_trial_started(&c);
            expect(ok, "rollback metadata complete");
        }
        if (ok) rollback_safe++;
    }
    printf("powerloss rollback_cuts points=%d safe=%d\n", META_BYTES + 1,
           rollback_safe);

    NorFlash bad_image = after_trial;
    bad_image.bank[1][BANK_HDR + 7] ^= 0x5Au;
    b = sim_boot(&bad_image);
    printf("powerloss bad_trial ok=%d event=%d slot=%d ver=%u mask=%d trial=%d\n",
           b.ok, b.event, b.slot, (unsigned)b.ver, b.mask, b.trial_started);
    expect(b.ok && b.event == BOOT_ROLLBACK_BAD_IMAGE && b.slot == 0 &&
           b.ver == 1u && b.mask == 1 && b.trial_started == 0,
           "bad trial image rolls back");

    int confirm_old = 0, confirm_new = 0;
    for (int cut = 0; cut <= META_BYTES; cut++) {
        NorFlash c = trial_run;
        F_OtaAB cab;
        expect(meta_load(&c, &cab, NULL, NULL), "confirm cut load");
        fn_ota_ab_confirm(&cab);
        meta_write(&c, &cab, cut);
        BootResult cb = sim_boot(&c);
        if (cut < META_BYTES) {
            int ok = cb.ok && cb.event == BOOT_ROLLBACK && cb.slot == 0 &&
                     cb.ver == 1u && cb.mask == 1 && cb.floor == 1u;
            expect(ok, "confirm cut rolls back safely");
            if (ok) confirm_old++;
        } else {
            int ok = cb.ok && cb.event == BOOT_STABLE && cb.slot == 1 &&
                     cb.ver == 2u && cb.floor == 1u && cb.mask == 3 &&
                     cb.trial_started == 0;
            expect(ok, "confirm durable boot new");
            if (ok) confirm_new++;
        }
    }
    printf("powerloss confirm_cuts points=%d rolled_back=%d confirmed=%d\n",
           META_BYTES + 1, confirm_old, confirm_new);

    NorFlash confirmed = trial_run;
    expect(meta_load(&confirmed, &ab, NULL, NULL), "load confirm");
    fn_ota_ab_confirm(&ab);
    expect(meta_write(&confirmed, &ab, -1), "persist confirm");
    b = sim_boot(&confirmed);
    expect(b.ok && b.event == BOOT_STABLE && b.slot == 1 && b.ver == 2u &&
           b.floor == 1u && b.mask == 3, "confirmed stable boot");

    NorFlash corrupt_active = confirmed;
    corrupt_active.bank[1][BANK_HDR + 3] ^= 0x11u;
    b = sim_boot(&corrupt_active);
    printf("powerloss corrupt_active ok=%d event=%d slot=%d active=%d ver=%u floor=%u mask=%d\n",
           b.ok, b.event, b.slot, b.active, (unsigned)b.ver,
           (unsigned)b.floor, b.mask);
    BootResult after_fallback = sim_boot(&corrupt_active);
    expect(b.ok && b.event == BOOT_ROLLBACK && b.slot == 0 && b.active == 0 &&
           b.ver == 1u && b.floor == 1u && b.mask == 3 &&
           after_fallback.ok && after_fallback.event == BOOT_STABLE &&
           after_fallback.slot == 0 && after_fallback.ver == 1u,
           "corrupt active falls back to old slot");

    printf("ota_powerloss checks=%d failures=%d\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
