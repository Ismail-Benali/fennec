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
#define STAGE_MAX 512
#define HW_ID 0x11223344u
#define PKG_FLAGS 0x0001u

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

typedef struct {
    uint8_t bank[2][BANK_SIZE];
    uint32_t blen[2];
    uint32_t bcrc[2];
    int bvalid[2];
    uint8_t meta[52];
    int meta_valid;
    int boot_slot;
    int trial_started;
} Flash;

typedef struct {
    Flash after_begin;
    Flash before_persist_trial;
    Flash after_persist_trial;
    int target;
    uint32_t fwlen;
    uint32_t fwcrc;
} InstallTrace;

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
    int boot_slot;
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

static int build_frame(uint8_t *out, uint16_t flags, const uint8_t *payload, int plen) {
    out[0] = 'F'; out[1] = 'O'; out[2] = 'T'; out[3] = 'A';
    put16(out + 4, 1);
    put16(out + 6, flags);
    put32(out + 8, (uint32_t)plen);
    put32(out + 12, crc32(payload, plen));
    for (int i = 0; i < plen; i++) out[16 + i] = payload[i];
    return 16 + plen;
}

static int build_package(int mode, uint32_t ver, uint32_t floor,
                         const uint8_t *fw, int fwlen, uint8_t *wire, int cap) {
    uint8_t policy[384];
    uint8_t frame[400];
    int polen = build_policy(policy, ver, floor, fw, fwlen);
    int flen = build_frame(frame, PKG_FLAGS, policy, polen);
    if (mode == 0) {
        F_Result_i32_i32 r = fn_framing_cobs_encode(sl(frame, flen), sl(wire, cap - 1));
        if (!r.ok || r.val >= cap) return -1;
        wire[r.val] = 0;
        return r.val + 1;
    }
    F_Result_i32_i32 r = fn_framing_slip_encode(sl(frame, flen), sl(wire, cap));
    if (!r.ok) return -1;
    return (int)r.val;
}

static int receive_package(int mode, const uint8_t *wire, int wlen,
                           uint8_t *staging, int max, uint16_t *flags_out) {
    F_Result_s_FramingStream_i32 fsr = fn_framing_stream_new(mode, 512);
    if (!fsr.ok) return -100 - (int)fsr.err;
    F_FramingStream fs = fsr.val;
    F_OtaUpdate up = fn_upd_new((uint32_t)max);
    int stored = 0;
    for (int i = 0; i < wlen; i++) {
        uint8_t dec = 0;
        F_Result_i32_i32 fr = fn_framing_stream_feed(&fs, wire[i], &dec);
        if (!fr.ok) return -200 - (int)fr.err;
        if (fr.val == 1) {
            int before = (int)fn_upd_phase(&up);
            F_Result_i32_i32 ur = fn_upd_feed(&up, dec);
            if (!ur.ok) return -300 - (int)ur.err;
            if (before == 1) {
                if (stored >= max) return -3;
                staging[stored++] = dec;
            }
        }
    }
    if (fn_upd_phase(&up) != 2) return -4;
    *flags_out = fn_upd_flags(&up);
    return stored;
}

static int flash_load_ab(Flash *f, F_OtaAB *ab) {
    if (!f->meta_valid) return 0;
    F_Result_s_OtaAB_i32 r = fn_ota_ab_import(sl(f->meta, 52));
    if (!r.ok) return 0;
    *ab = r.val;
    return 1;
}

static int flash_persist_ab(Flash *f, F_OtaAB *ab) {
    F_Result_i32_i32 r = fn_ota_ab_export(ab, sl(f->meta, 52));
    if (!r.ok) return 0;
    f->meta_valid = 1;
    return 1;
}

static void flash_erase_bank(Flash *f, int slot) {
    memset(f->bank[slot], 0, BANK_SIZE);
    f->blen[slot] = 0;
    f->bcrc[slot] = 0;
    f->bvalid[slot] = 0;
}

static void flash_program_bank(Flash *f, int slot, const uint8_t *fw, int len) {
    memset(f->bank[slot], 0, BANK_SIZE);
    for (int i = 0; i < len; i++) f->bank[slot][i] = fw[i];
    f->blen[slot] = (uint32_t)len;
    f->bcrc[slot] = crc32(f->bank[slot], len);
    f->bvalid[slot] = 1;
}

static int bank_intact(Flash *f, int slot) {
    if (slot != 0 && slot != 1) return 0;
    if (!f->bvalid[slot]) return 0;
    if (f->blen[slot] == 0 || f->blen[slot] > BANK_SIZE) return 0;
    return f->bcrc[slot] == crc32(f->bank[slot], (int)f->blen[slot]);
}

static void flash_set_boot(Flash *f, int slot) {
    f->boot_slot = slot;
}

static int prepare_install(Flash *f, const uint8_t *staging, int slen,
                           uint16_t flags, F_OtaPolicyInfo *info,
                           uint32_t *fwlen, uint32_t *fwcrc, int *perr) {
    F_OtaAB ab;
    if (!flash_load_ab(f, &ab)) {
        *perr = -1;
        return 0;
    }
    F_OtaDevice dev;
    dev.hw_id = HW_ID;
    dev.current_version = fn_ota_ab_active_version(&ab);
    dev.rollback_floor = fn_ota_ab_rollback_floor(&ab);
    dev.required_flags = (uint16_t)PKG_FLAGS;
    dev.forbidden_flags = 0;
    F_Result_s_OtaPolicyInfo_i32 pr = fn_ota_policy_check(sl((void *)staging, slen), flags, dev);
    if (!pr.ok) {
        *perr = (int)pr.err;
        return 0;
    }
    int n = (int)pr.val.firmware.len;
    if (n <= 0 || n > BANK_SIZE) {
        *perr = -2;
        return 0;
    }
    *info = pr.val;
    *fwlen = (uint32_t)n;
    *fwcrc = crc32((const uint8_t *)pr.val.firmware.data, n);
    *perr = -1;
    return 1;
}

static int install_prepared(Flash *f, F_OtaPolicyInfo info, uint16_t flags,
                            uint32_t fwlen, uint32_t fwcrc, InstallTrace *trace) {
    F_OtaAB ab;
    if (!flash_load_ab(f, &ab)) return 1;
    F_Result_i32_i32 r = fn_ota_ab_begin(&ab);
    if (!r.ok) return 2;
    if (!flash_persist_ab(f, &ab)) return 3;
    trace->after_begin = *f;
    int target = fn_ota_ab_stage_slot(&ab);
    trace->target = target;
    flash_erase_bank(f, target);
    flash_program_bank(f, target, (const uint8_t *)info.firmware.data, (int)fwlen);
    r = fn_ota_ab_stage_ready(&ab, info, flags, fwlen, fwcrc);
    if (!r.ok) return 4;
    r = fn_ota_ab_commit(&ab);
    if (!r.ok) return 5;
    trace->before_persist_trial = *f;
    if (!flash_persist_ab(f, &ab)) return 6;
    trace->after_persist_trial = *f;
    trace->fwlen = fwlen;
    trace->fwcrc = fwcrc;
    return 0;
}

static const char *event_name(int event) {
    switch (event) {
        case BOOT_STABLE: return "stable";
        case BOOT_STABLE_REPAIR: return "stable_repair";
        case BOOT_TRIAL: return "trial";
        case BOOT_ROLLBACK: return "rollback";
        case BOOT_ROLLBACK_BAD_IMAGE: return "rollback_bad_image";
        default: return "failed";
    }
}

static BootResult sim_boot(Flash *f) {
    BootResult b;
    memset(&b, 0, sizeof(b));
    b.slot = -1;
    b.event = BOOT_FAILED;
    F_OtaAB ab;
    if (!flash_load_ab(f, &ab)) return b;
    int state = (int)fn_ota_ab_state(&ab);
    int active = (int)fn_ota_ab_active(&ab);
    int active_ok = bank_intact(f, active);
    int other_ok = bank_intact(f, 1 - active);
    int stage_ok = 0;
    if (state == 3) {
        stage_ok = active_ok &&
                   f->blen[active] == fn_ota_ab_stage_size(&ab) &&
                   f->bcrc[active] == fn_ota_ab_stage_crc(&ab);
    }
    F_Result_s_OtaBoot_i32 pr = fn_ota_boot_decide(
        &ab, f->boot_slot, active_ok, other_ok, stage_ok, f->trial_started);
    if (!pr.ok) return b;
    F_OtaBoot plan = pr.val;
    if (plan.action == BOOT_FAILED) return b;
    if (plan.persist) {
        if (!flash_persist_ab(f, &ab)) return b;
    }
    f->trial_started = plan.trial_started;
    f->boot_slot = plan.boot_slot;
    b.ok = 1;
    b.slot = plan.slot;
    b.event = plan.action;
    b.active = plan.active;
    b.state = plan.state;
    b.ver = plan.ver;
    b.floor = plan.rollback_floor;
    b.mask = plan.mask;
    b.boot_slot = f->boot_slot;
    b.trial_started = f->trial_started;
    return b;
}

static int confirm_boot(Flash *f) {
    F_OtaAB ab;
    if (!flash_load_ab(f, &ab)) return 1;
    if ((int)fn_ota_ab_state(&ab) != 3) return 2;
    int active = (int)fn_ota_ab_active(&ab);
    if (!bank_intact(f, active)) return 3;
    if (f->blen[active] != fn_ota_ab_stage_size(&ab) ||
        f->bcrc[active] != fn_ota_ab_stage_crc(&ab))
        return 4;
    F_Result_i32_i32 r = fn_ota_ab_confirm(&ab);
    if (!r.ok) return 5;
    if (!flash_persist_ab(f, &ab)) return 6;
    f->trial_started = 0;
    f->boot_slot = (int)fn_ota_ab_active(&ab);
    return 0;
}

static void show_boot(const char *tag, BootResult b) {
    printf("%s ok=%d event=%s slot=%d active=%d state=%d ver=%u floor=%u "
           "mask=%d boot_slot=%d trial=%d\n",
           tag, b.ok, event_name(b.event), b.slot, b.active, b.state,
           (unsigned)b.ver, (unsigned)b.floor, b.mask, b.boot_slot,
           b.trial_started);
}

int main(void) {
    uint8_t fw1[32], fw2[96], fw3[128];
    for (int i = 0; i < 32; i++) fw1[i] = (uint8_t)(0x10 + i);
    for (int i = 0; i < 96; i++) fw2[i] = (uint8_t)(i * 3 + 0x40);
    for (int i = 0; i < 128; i++) fw3[i] = (uint8_t)(i * 5 + 0x80);

    Flash f;
    memset(&f, 0, sizeof(f));
    flash_program_bank(&f, 0, fw1, 32);
    f.bvalid[1] = 0;
    f.boot_slot = 0;
    f.trial_started = 0;
    F_Result_s_OtaAB_i32 ab0 = fn_ota_ab_new(0, 1u, 0u, 1, 1u);
    expect(ab0.ok, "factory ab");
    expect(flash_persist_ab(&f, &ab0.val), "factory persist");
    BootResult b = sim_boot(&f);
    show_boot("factory_boot", b);
    expect(b.ok && b.event == BOOT_STABLE && b.slot == 0 && b.ver == 1u &&
           b.floor == 1u, "factory boot");

    uint8_t wire[1024];
    uint8_t staging[STAGE_MAX];
    uint16_t flags = 0;
    uint8_t meta_before[52];
    memcpy(meta_before, f.meta, 52);

    int wlen = build_package(0, 1u, 1u, fw1, 32, wire, sizeof(wire));
    int slen = receive_package(0, wire, wlen, staging, STAGE_MAX, &flags);
    F_OtaPolicyInfo info;
    uint32_t fwlen = 0, fwcrc = 0;
    int perr = -1;
    int prep = prepare_install(&f, staging, slen, flags, &info, &fwlen, &fwcrc, &perr);
    printf("install_old prep=%d err=%d payload=%d meta_unchanged=%d\n",
           prep, perr, slen, memcmp(meta_before, f.meta, 52) == 0);
    expect(prep == 0 && perr == 9 && memcmp(meta_before, f.meta, 52) == 0,
           "old version rejected");

    wlen = build_package(0, 2u, 2u, fw2, 96, wire, sizeof(wire));
    slen = receive_package(0, wire, wlen, staging, STAGE_MAX, &flags);
    prep = prepare_install(&f, staging, slen, flags, &info, &fwlen, &fwcrc, &perr);
    printf("receive_v2 wire=%d payload=%d prep=%d fwlen=%u fwcrc=%08x\n",
           wlen, slen, prep, (unsigned)fwlen, (unsigned)fwcrc);
    expect(prep == 1 && fwlen == 96u && fwcrc == crc32(fw2, 96) &&
           flags == PKG_FLAGS, "v2 package");
    InstallTrace tr2;
    memset(&tr2, 0, sizeof(tr2));
    int irc = install_prepared(&f, info, flags, fwlen, fwcrc, &tr2);
    printf("install_v2 rc=%d target=%d fwlen=%u fwcrc=%08x\n",
           irc, tr2.target, (unsigned)tr2.fwlen, (unsigned)tr2.fwcrc);
    expect(irc == 0 && tr2.target == 1, "v2 installed to target");

    Flash c = tr2.after_begin;
    b = sim_boot(&c);
    show_boot("crash_after_begin", b);
    expect(b.ok && b.event == BOOT_STABLE && b.slot == 0 && b.ver == 1u &&
           b.mask == 1, "boot old after begin crash");

    c = tr2.after_begin;
    flash_erase_bank(&c, tr2.target);
    for (int i = 0; i < 24; i++) c.bank[tr2.target][i] = fw2[i];
    b = sim_boot(&c);
    show_boot("crash_partial_erase", b);
    expect(b.ok && b.event == BOOT_STABLE && b.slot == 0 && b.ver == 1u,
           "boot old after partial erase");

    c = tr2.before_persist_trial;
    b = sim_boot(&c);
    show_boot("crash_before_trial_record", b);
    expect(b.ok && b.event == BOOT_STABLE && b.slot == 0 && b.ver == 1u &&
           b.mask == 1, "boot old before trial record");

    c = tr2.after_persist_trial;
    c.bank[tr2.target][7] ^= 0x5Au;
    b = sim_boot(&c);
    show_boot("trial_bad_image", b);
    expect(b.ok && b.event == BOOT_ROLLBACK_BAD_IMAGE && b.slot == 0 &&
           b.ver == 1u && b.mask == 1 && b.floor == 1u && b.trial_started == 0,
           "bad trial image rolled back");

    c = tr2.after_persist_trial;
    b = sim_boot(&c);
    show_boot("trial_first_boot", b);
    expect(b.ok && b.event == BOOT_TRIAL && b.slot == 1 && b.state == 3 &&
           b.trial_started == 1 && b.boot_slot == 1, "v2 trial boot");
    b = sim_boot(&c);
    show_boot("trial_failure_rollback", b);
    expect(b.ok && b.event == BOOT_ROLLBACK && b.slot == 0 && b.state == 0 &&
           b.active == 0 && b.ver == 1u && b.mask == 1 && b.floor == 1u &&
           b.trial_started == 0, "v2 trial failure rollback");

    flash_set_boot(&f, tr2.target);
    b = sim_boot(&f);
    show_boot("v2_trial_boot", b);
    expect(b.ok && b.event == BOOT_TRIAL && b.slot == 1 && b.trial_started == 1,
           "v2 actual trial boot");
    int cbr = confirm_boot(&f);
    printf("confirm_v2 rc=%d\n", cbr);
    expect(cbr == 0, "confirm v2");
    b = sim_boot(&f);
    show_boot("v2_confirmed_boot", b);
    expect(b.ok && b.event == BOOT_STABLE && b.slot == 1 && b.ver == 2u &&
           b.floor == 2u && b.mask == 3 && b.trial_started == 0,
           "v2 confirmed boot");

    F_OtaAB ab;
    expect(flash_load_ab(&f, &ab), "load stable ab");
    F_Result_i32_i32 rb = fn_ota_ab_rollback(&ab);
    printf("idle_rollback_blocked ok=%d err=%d active=%d\n",
           (int)rb.ok, (int)rb.err, (int)fn_ota_ab_active(&ab));
    expect(!rb.ok && rb.err == F_OtaAbError_RollbackBlocked &&
           fn_ota_ab_active(&ab) == 1, "idle rollback blocked by floor");

    wlen = build_package(1, 3u, 2u, fw3, 128, wire, sizeof(wire));
    slen = receive_package(1, wire, wlen, staging, STAGE_MAX, &flags);
    prep = prepare_install(&f, staging, slen, flags, &info, &fwlen, &fwcrc, &perr);
    printf("receive_v3 wire=%d payload=%d prep=%d fwlen=%u fwcrc=%08x\n",
           wlen, slen, prep, (unsigned)fwlen, (unsigned)fwcrc);
    expect(prep == 1 && fwlen == 128u && fwcrc == crc32(fw3, 128),
           "v3 package");
    InstallTrace tr3;
    memset(&tr3, 0, sizeof(tr3));
    irc = install_prepared(&f, info, flags, fwlen, fwcrc, &tr3);
    printf("install_v3 rc=%d target=%d fwlen=%u fwcrc=%08x\n",
           irc, tr3.target, (unsigned)tr3.fwlen, (unsigned)tr3.fwcrc);
    expect(irc == 0 && tr3.target == 0, "v3 installed to slot 0");

    flash_set_boot(&f, tr3.target);
    b = sim_boot(&f);
    show_boot("v3_trial_boot", b);
    expect(b.ok && b.event == BOOT_TRIAL && b.slot == 0 && b.state == 3 &&
           b.ver == 3u && b.floor == 2u && b.trial_started == 1,
           "v3 trial boot");
    b = sim_boot(&f);
    show_boot("v3_failure_rollback", b);
    expect(b.ok && b.event == BOOT_ROLLBACK && b.slot == 1 && b.state == 0 &&
           b.active == 1 && b.ver == 2u && b.floor == 2u && b.mask == 2 &&
           b.trial_started == 0, "v3 failure rolled back to v2");
    b = sim_boot(&f);
    show_boot("v2_after_v3_rollback", b);
    expect(b.ok && b.event == BOOT_STABLE && b.slot == 1 && b.ver == 2u &&
           b.mask == 2, "stable boot after v3 rollback");

    printf("ota_installer host checks=%d failures=%d\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
