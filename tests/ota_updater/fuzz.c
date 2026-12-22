#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "updater.h"

static uint32_t rng_state = 0x0A7A5EEDu;

static uint32_t rnd(void) {
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static F_slice sl(void *p, int32_t n) {
    F_slice s;
    s.data = p;
    s.len = n;
    return s;
}

static int fail(const char *what, unsigned it) {
    printf("ota_updater fuzz fail iteration=%u: %s\n", it, what);
    return 1;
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

static uint16_t le16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t ref_crc32(const uint8_t *p, int n) {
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

static uint32_t ref_crc_byte(uint32_t crc, uint8_t b) {
    crc ^= 0xFFFFFFFFu;
    crc ^= (uint32_t)b;
    for (int bit = 0; bit < 8; bit++) {
        if (crc & 1u) crc = (crc >> 1) ^ 0xEDB88320u;
        else crc >>= 1;
    }
    return crc ^ 0xFFFFFFFFu;
}

typedef struct {
    uint32_t max_payload;
    uint8_t header[16];
    int hpos;
    int phase;
    uint16_t flags;
    uint32_t total_len;
    uint32_t expected_crc;
    uint32_t received;
    uint32_t crc;
} Ref;

static void ref_init(Ref *r, uint32_t max_payload) {
    memset(r, 0, sizeof(*r));
    r->max_payload = max_payload;
}

static void ref_reset(Ref *r) {
    uint32_t maxp = r->max_payload;
    memset(r, 0, sizeof(*r));
    r->max_payload = maxp;
}

static void ref_feed(Ref *r, uint8_t b, int *ok, int *val, int *err) {
    *ok = 0;
    *val = 0;
    *err = 0;
    if (r->phase != 0 && r->phase != 1) {
        *err = F_UpdError_BadState;
        return;
    }
    if (r->phase == 0) {
        r->header[r->hpos++] = b;
        if (r->hpos < 16) {
            *ok = 1;
            return;
        }
        if (r->header[0] != 70 || r->header[1] != 79 ||
            r->header[2] != 84 || r->header[3] != 65) {
            r->phase = 3;
            *err = F_UpdError_BadMagic;
            return;
        }
        if (le16(r->header + 4) != 1) {
            r->phase = 3;
            *err = F_UpdError_BadVersion;
            return;
        }
        uint32_t plen = le32(r->header + 8);
        if (plen > r->max_payload) {
            r->phase = 3;
            *err = F_UpdError_TooLarge;
            return;
        }
        r->flags = le16(r->header + 6);
        r->total_len = plen;
        r->expected_crc = le32(r->header + 12);
        r->received = 0;
        r->crc = 0;
        if (plen == 0) {
            if (r->expected_crc != 0) {
                r->phase = 3;
                *err = F_UpdError_BadCrc;
                return;
            }
            r->phase = 2;
            *ok = 1;
            return;
        }
        r->phase = 1;
        *ok = 1;
        return;
    }
    r->received++;
    r->crc = ref_crc_byte(r->crc, b);
    if (r->received == r->total_len) {
        if (r->crc != r->expected_crc) {
            r->phase = 3;
            *err = F_UpdError_BadCrc;
            return;
        }
        r->phase = 2;
    }
    *ok = 1;
    *val = 1;
}

static int check_state(F_OtaUpdate *u, Ref *r, unsigned it) {
    if ((int)fn_upd_phase(u) != r->phase) return fail("phase mismatch", it);
    if (fn_upd_flags(u) != r->flags) return fail("flags mismatch", it);
    if (fn_upd_total_len(u) != r->total_len) return fail("total mismatch", it);
    if (fn_upd_received(u) != r->received) return fail("received mismatch", it);
    if (fn_upd_expected_crc(u) != r->expected_crc) return fail("expected crc mismatch", it);
    if (fn_upd_crc(u) != r->crc) return fail("crc mismatch", it);
    return 0;
}

typedef struct { int ok; int val; int err; } R;

static R r_ok(int val) { R r; r.ok = 1; r.val = val; r.err = 0; return r; }
static R r_err(int err) { R r; r.ok = 0; r.val = 0; r.err = err; return r; }

typedef struct {
    int mode;
    int max_frame;
    int started;
    int remaining;
    int after_group;
    int escaped;
    int discarding;
    int out_len;
} RefF;

static void rf_clear(RefF *r) {
    r->started = 0;
    r->remaining = 0;
    r->after_group = 0;
    r->escaped = 0;
    r->out_len = 0;
}

static void rf_feed(RefF *r, uint8_t b, int *ok, int *val, int *outb, int *err) {
    *ok = 0;
    *val = 0;
    *outb = 0;
    *err = 0;
    if (r->discarding != 0) {
        if (r->mode == 0) {
            if (b == 0) { r->discarding = 0; rf_clear(r); }
        } else {
            if (b == 192) { r->discarding = 0; rf_clear(r); }
        }
        *ok = 1;
        return;
    }
    if (r->mode == 0) {
        if (b == 0) {
            if (r->started == 0) {
                r->remaining = 0;
                r->after_group = 0;
                r->out_len = 0;
                *ok = 1;
                return;
            }
            if (r->remaining != 0 || r->after_group == 0) {
                r->discarding = 0;
                rf_clear(r);
                *err = F_FramingStreamError_BadFraming;
                return;
            }
            rf_clear(r);
            *ok = 1;
            *val = 2;
            return;
        }
        if (r->started == 0) {
            r->started = 1;
            r->remaining = (int)b - 1;
            r->after_group = (r->remaining == 0) ? 1 : 0;
            *ok = 1;
            return;
        }
        if (r->after_group != 0) {
            if (r->out_len >= r->max_frame) {
                r->discarding = 1;
                rf_clear(r);
                *err = F_FramingStreamError_TooLarge;
                return;
            }
            *outb = 0;
            r->out_len++;
            r->remaining = (int)b - 1;
            r->after_group = (r->remaining == 0) ? 1 : 0;
            *ok = 1;
            *val = 1;
            return;
        }
        if (r->out_len >= r->max_frame) {
            r->discarding = 1;
            rf_clear(r);
            *err = F_FramingStreamError_TooLarge;
            return;
        }
        *outb = (int)b;
        r->out_len++;
        r->remaining--;
        if (r->remaining == 0) r->after_group = 1;
        *ok = 1;
        *val = 1;
        return;
    }
    if (r->mode == 1) {
        if (b == 192) {
            if (r->escaped != 0) {
                rf_clear(r);
                *err = F_FramingStreamError_BadFraming;
                return;
            }
            if (r->started == 0) {
                r->out_len = 0;
                *ok = 1;
                return;
            }
            rf_clear(r);
            *ok = 1;
            *val = 2;
            return;
        }
        if (b == 219) {
            if (r->escaped != 0) {
                r->discarding = 1;
                rf_clear(r);
                *err = F_FramingStreamError_BadFraming;
                return;
            }
            r->started = 1;
            r->escaped = 1;
            *ok = 1;
            return;
        }
        if (r->escaped != 0) {
            int v = 0;
            r->escaped = 0;
            if (b == 220) v = 192;
            else if (b == 221) v = 219;
            else {
                r->discarding = 1;
                rf_clear(r);
                *err = F_FramingStreamError_BadFraming;
                return;
            }
            if (r->out_len >= r->max_frame) {
                r->discarding = 1;
                rf_clear(r);
                *err = F_FramingStreamError_TooLarge;
                return;
            }
            *outb = v;
            r->out_len++;
            *ok = 1;
            *val = 1;
            return;
        }
        if (r->out_len >= r->max_frame) {
            r->discarding = 1;
            rf_clear(r);
            *err = F_FramingStreamError_TooLarge;
            return;
        }
        r->started = 1;
        *outb = (int)b;
        r->out_len++;
        *ok = 1;
        *val = 1;
        return;
    }
}

static int f_step(RefF *ref, F_FramingStream *fs, uint8_t b, int *ev, int *errcode,
                  unsigned it) {
    int rok = 0, rval = 0, rout = 0, rerr = 0;
    rf_feed(ref, b, &rok, &rval, &rout, &rerr);
    uint8_t out = 0;
    F_Result_i32_i32 a = fn_framing_stream_feed(fs, b, &out);
    if ((int)a.ok != rok) return fail("framing ok mismatch", it);
    if (a.ok) {
        if ((int)a.val != rval) return fail("framing event mismatch", it);
        if (rval == 1 && (int)out != rout) return fail("framing byte mismatch", it);
        *ev = (int)a.val;
        *errcode = 0;
    } else {
        if ((int)a.err != rerr) return fail("framing error mismatch", it);
        *ev = -1;
        *errcode = rerr;
    }
    if (fn_framing_stream_bytes(fs) != ref->out_len)
        return fail("framing bytes mismatch", it);
    return 0;
}

static int fuzz_framing(void) {
    const unsigned iterations = 100000u;
    uint64_t frames = 0, bytes = 0, errs = 0, bad = 0, too = 0, recoveries = 0;
    uint8_t frame[64], wire[256], rwire[64];
    for (unsigned it = 0; it < iterations; it++) {
        int mode = (int)(rnd() % 2u);
        int max_frame = 1 + (int)(rnd() % 32u);
        int len = (int)(rnd() % 48u);
        for (int i = 0; i < len; i++) frame[i] = (uint8_t)rnd();
        int wlen;
        if (mode == 0) {
            F_Result_i32_i32 e = fn_framing_cobs_encode(sl(frame, len), sl(wire, 240));
            if (!e.ok) return fail("framing cobs encode failed", it);
            wlen = (int)e.val + 1;
            wire[(int)e.val] = 0;
        } else {
            F_Result_i32_i32 e = fn_framing_slip_encode(sl(frame, len), sl(wire, 240));
            if (!e.ok) return fail("framing slip encode failed", it);
            wlen = (int)e.val;
        }
        if (wlen > 0 && (rnd() % 4u) == 0u) {
            int pos = (int)(rnd() % (unsigned)wlen);
            wire[pos] ^= (uint8_t)(1u << (rnd() % 8u));
        }
        F_Result_s_FramingStream_i32 ns = fn_framing_stream_new(mode, max_frame);
        if (!ns.ok) return fail("framing new failed", it);
        F_FramingStream fs = ns.val;
        RefF ref;
        memset(&ref, 0, sizeof(ref));
        ref.mode = mode;
        ref.max_frame = max_frame;
        int pre = (int)(rnd() % 3u);
        for (int i = 0; i < pre + wlen + 1; i++) {
            uint8_t nb;
            if (i < pre) {
                uint32_t pick = rnd() % 5u;
                if (pick == 0u) nb = 0;
                else if (pick == 1u) nb = 192;
                else if (pick == 2u) nb = 219;
                else nb = (uint8_t)rnd();
            } else if (i < pre + wlen) {
                nb = wire[i - pre];
            } else {
                nb = (uint8_t)(mode == 0 ? 0 : 192);
            }
            int ev, ec;
            if (f_step(&ref, &fs, nb, &ev, &ec, it)) return 1;
            if (ev == 1) bytes++;
            else if (ev == 2) frames++;
            else if (ev == -1) {
                errs++;
                if (ec == F_FramingStreamError_BadFraming) bad++;
                else if (ec == F_FramingStreamError_TooLarge) too++;
            }
        }
        int maxr = max_frame < 8 ? max_frame : 8;
        int rlen = 1 + (int)(rnd() % (unsigned)maxr);
        for (int i = 0; i < rlen; i++) frame[i] = (uint8_t)rnd();
        int rwlen;
        if (mode == 0) {
            F_Result_i32_i32 e = fn_framing_cobs_encode(sl(frame, rlen), sl(rwire, 60));
            if (!e.ok) return fail("framing recovery cobs encode failed", it);
            rwlen = (int)e.val + 1;
            rwire[(int)e.val] = 0;
        } else {
            F_Result_i32_i32 e = fn_framing_slip_encode(sl(frame, rlen), sl(rwire, 60));
            if (!e.ok) return fail("framing recovery slip encode failed", it);
            rwlen = (int)e.val;
        }
        int last_ev = -1;
        for (int i = 0; i < rwlen; i++) {
            int ev, ec;
            if (f_step(&ref, &fs, rwire[i], &ev, &ec, it)) return 1;
            if (ev == 1) bytes++;
            else if (ev == 2) { frames++; last_ev = 2; }
            else if (ev == -1) {
                errs++;
                return fail("framing recovery error", it);
            }
        }
        if (last_ev != 2) return fail("framing recovery no end", it);
        recoveries++;
    }
    printf("framing fuzz ok iterations=%u frames=%llu bytes=%llu errors=%llu "
           "bad=%llu too_large=%llu recoveries=%llu\n", iterations,
           (unsigned long long)frames, (unsigned long long)bytes,
           (unsigned long long)errs, (unsigned long long)bad,
           (unsigned long long)too, (unsigned long long)recoveries);
    return 0;
}

typedef struct {
    uint32_t hw_id;
    uint32_t current_version;
    uint32_t rollback_floor;
    uint16_t required_flags;
    uint16_t forbidden_flags;
} RefDev;

typedef struct {
    uint32_t hw_id;
    uint32_t version;
    uint32_t rollback_floor;
    int fwoff;
    int fwlen;
} RefPolicy;

static R ref_policy(const uint8_t *p, int n, uint16_t flags, const RefDev *d,
                    RefPolicy *out) {
    int off = 0;
    int seen_hw = 0, seen_ver = 0, seen_floor = 0, seen_fw = 0;
    uint32_t hw = 0, ver = 0, rfloor = 0;
    int fwoff = 0, fwlen = 0;
    while (off < n) {
        if (n - off < 4) return r_err(F_OtaPolicyError_BadTlv);
        uint16_t kind = le16(p + off);
        int vlen = (int)le16(p + off + 2);
        if (n - off - 4 < vlen) return r_err(F_OtaPolicyError_BadTlv);
        int voff = off + 4;
        if (kind == 1u) {
            if (seen_hw) return r_err(F_OtaPolicyError_DuplicateKind);
            seen_hw = 1;
            if (vlen != 4) return r_err(F_OtaPolicyError_BadValue);
            hw = le32(p + voff);
        } else if (kind == 2u) {
            if (seen_ver) return r_err(F_OtaPolicyError_DuplicateKind);
            seen_ver = 1;
            if (vlen != 4) return r_err(F_OtaPolicyError_BadValue);
            ver = le32(p + voff);
        } else if (kind == 3u) {
            if (seen_floor) return r_err(F_OtaPolicyError_DuplicateKind);
            seen_floor = 1;
            if (vlen != 4) return r_err(F_OtaPolicyError_BadValue);
            rfloor = le32(p + voff);
        } else if (kind == 4u) {
            if (seen_fw) return r_err(F_OtaPolicyError_DuplicateKind);
            seen_fw = 1;
            fwoff = voff;
            fwlen = vlen;
        }
        off = voff + vlen;
    }
    if (!seen_hw) return r_err(F_OtaPolicyError_MissingHwId);
    if (!seen_ver) return r_err(F_OtaPolicyError_MissingVersion);
    if (!seen_floor) return r_err(F_OtaPolicyError_MissingRollbackFloor);
    if (!seen_fw || fwlen == 0) return r_err(F_OtaPolicyError_MissingFirmware);
    if ((flags & d->required_flags) != d->required_flags ||
        (flags & d->forbidden_flags) != 0)
        return r_err(F_OtaPolicyError_FlagsRejected);
    if (hw != d->hw_id) return r_err(F_OtaPolicyError_WrongHardware);
    if (ver <= d->current_version) return r_err(F_OtaPolicyError_VersionNotNewer);
    if (rfloor < d->rollback_floor) return r_err(F_OtaPolicyError_RollbackFloorTooLow);
    if (rfloor > ver) return r_err(F_OtaPolicyError_RollbackFloorAboveVersion);
    out->hw_id = hw;
    out->version = ver;
    out->rollback_floor = rfloor;
    out->fwoff = fwoff;
    out->fwlen = fwlen;
    return r_ok(0);
}

static void f_tlv(uint8_t *p, int *off, uint16_t kind, const uint8_t *v, int n) {
    p[(*off)++] = (uint8_t)(kind & 255u);
    p[(*off)++] = (uint8_t)(kind >> 8);
    p[(*off)++] = (uint8_t)(n & 255);
    p[(*off)++] = (uint8_t)((n >> 8) & 255);
    for (int i = 0; i < n; i++) p[(*off)++] = v[i];
}

static int fuzz_policy(void) {
    const unsigned iterations = 100000u;
    uint64_t ok = 0, bad_tlv = 0, bad_val = 0, dup = 0, missing = 0;
    uint64_t flags_e = 0, hw_e = 0, ver_e = 0, low_e = 0, high_e = 0;
    uint8_t p[256];
    for (unsigned it = 0; it < iterations; it++) {
        uint32_t base_hw = rnd() % 4u;
        uint32_t base_ver = 1u + (rnd() % 12u);
        uint32_t base_floor = rnd() % 14u;
        uint32_t order[4] = { 0, 1, 2, 3 };
        for (int i = 3; i > 0; i--) {
            int j = (int)(rnd() % (unsigned)(i + 1));
            uint32_t t = order[i];
            order[i] = order[j];
            order[j] = t;
        }
        int plen = 0;
        int dup_chance = (rnd() % 4u) == 0u;
        int bad_chance = (rnd() % 5u) == 0u;
        for (int oi = 0; oi < 4; oi++) {
            int k = (int)order[oi];
            if ((rnd() % 10u) == 0u) continue;
            uint16_t kind = (uint16_t)(k + 1);
            if (kind == 4u) {
                uint8_t fw[8];
                int vl = (int)(rnd() % 9u);
                for (int i = 0; i < vl; i++) fw[i] = (uint8_t)rnd();
                f_tlv(p, &plen, kind, fw, vl);
            } else if (bad_chance && (rnd() % 4u) == 0u) {
                uint8_t raw[9];
                int vl = 1 + (int)(rnd() % 9u);
                for (int i = 0; i < vl; i++) raw[i] = (uint8_t)rnd();
                f_tlv(p, &plen, kind, raw, vl);
            } else {
                uint8_t vb[4];
                uint32_t val = k == 0 ? base_hw : (k == 1 ? base_ver : base_floor);
                put32(vb, val);
                f_tlv(p, &plen, kind, vb, 4);
            }
            if (dup_chance && (rnd() % 3u) == 0u) {
                uint8_t vb[8];
                int vl = kind == 4u ? (int)(rnd() % 5u) : 4;
                for (int i = 0; i < vl; i++) vb[i] = (uint8_t)rnd();
                f_tlv(p, &plen, kind, vb, vl);
            }
        }
        if ((rnd() % 12u) == 0u) {
            int tl = 1 + (int)(rnd() % 3u);
            for (int i = 0; i < tl; i++) p[plen++] = (uint8_t)rnd();
        }
        uint16_t fl = (uint16_t)(rnd() & 0xFFFFu);
        RefDev d;
        d.hw_id = base_hw;
        d.current_version = base_ver;
        d.rollback_floor = base_floor;
        uint32_t dv = rnd() % 12u;
        if (dv == 0u) d.hw_id = rnd() % 4u;
        else if (dv == 1u) d.current_version = rnd() % 14u;
        else if (dv == 2u) d.rollback_floor = rnd() % 14u;
        if ((rnd() % 2u) == 0u) {
            uint16_t keep = (uint16_t)(rnd() & 0xFFFFu);
            uint16_t avoid = (uint16_t)(rnd() & 0xFFFFu);
            d.required_flags = (uint16_t)(fl & keep);
            d.forbidden_flags = (uint16_t)((~fl) & avoid);
        } else {
            d.required_flags = (uint16_t)(rnd() & 0xFFFFu);
            d.forbidden_flags = (uint16_t)(rnd() & 0xFFFFu);
        }
        RefPolicy rp;
        R rr = ref_policy(p, plen, fl, &d, &rp);
        F_OtaDevice ad;
        ad.hw_id = d.hw_id;
        ad.current_version = d.current_version;
        ad.rollback_floor = d.rollback_floor;
        ad.required_flags = d.required_flags;
        ad.forbidden_flags = d.forbidden_flags;
        F_Result_s_OtaPolicyInfo_i32 pr = fn_ota_policy_check(sl(p, plen), fl, ad);
        if ((int)pr.ok != rr.ok || (!rr.ok && (int)pr.err != rr.err))
            return fail("policy result mismatch", it);
        if (rr.ok) {
            if (pr.val.hw_id != rp.hw_id || pr.val.version != rp.version ||
                pr.val.rollback_floor != rp.rollback_floor ||
                (int)pr.val.firmware.len != rp.fwlen ||
                memcmp(pr.val.firmware.data, p + rp.fwoff, (size_t)rp.fwlen) != 0)
                return fail("policy info mismatch", it);
            ok++;
        } else {
            switch (rr.err) {
                case F_OtaPolicyError_BadTlv: bad_tlv++; break;
                case F_OtaPolicyError_BadValue: bad_val++; break;
                case F_OtaPolicyError_DuplicateKind: dup++; break;
                case F_OtaPolicyError_MissingHwId:
                case F_OtaPolicyError_MissingVersion:
                case F_OtaPolicyError_MissingRollbackFloor:
                case F_OtaPolicyError_MissingFirmware: missing++; break;
                case F_OtaPolicyError_FlagsRejected: flags_e++; break;
                case F_OtaPolicyError_WrongHardware: hw_e++; break;
                case F_OtaPolicyError_VersionNotNewer: ver_e++; break;
                case F_OtaPolicyError_RollbackFloorTooLow: low_e++; break;
                case F_OtaPolicyError_RollbackFloorAboveVersion: high_e++; break;
                default: return fail("policy unclassified", it);
            }
        }
    }
    printf("policy fuzz ok iterations=%u ok=%llu bad_tlv=%llu bad_value=%llu "
           "dup=%llu missing=%llu flags=%llu hw=%llu ver=%llu floor_low=%llu "
           "floor_high=%llu\n", iterations, (unsigned long long)ok,
           (unsigned long long)bad_tlv, (unsigned long long)bad_val,
           (unsigned long long)dup, (unsigned long long)missing,
           (unsigned long long)flags_e, (unsigned long long)hw_e,
           (unsigned long long)ver_e, (unsigned long long)low_e,
           (unsigned long long)high_e);
    return 0;
}

typedef struct {
    int active;
    int mask;
    uint32_t va;
    uint32_t vb;
    uint32_t floor;
    int state;
    int sslot;
    uint32_t sver;
    uint32_t sfloor;
    uint32_t sflags;
    uint32_t ssize;
    uint32_t scrc;
    uint32_t shw;
} RefAB;

static void rab_clear(RefAB *a) {
    a->sslot = 0;
    a->sver = 0;
    a->sfloor = 0;
    a->sflags = 0;
    a->ssize = 0;
    a->scrc = 0;
    a->shw = 0;
}

static uint32_t rab_ver(const RefAB *a, int slot) {
    return slot == 1 ? a->vb : a->va;
}

static uint32_t rab_active_ver(const RefAB *a) {
    return a->active == 0 ? a->va : a->vb;
}

static R rab_new(int active, uint32_t va, uint32_t vb, int mask, uint32_t floor,
                 RefAB *out) {
    if (active != 0 && active != 1) return r_err(F_OtaAbError_BadSlot);
    if (mask < 1 || mask > 3) return r_err(F_OtaAbError_BadSlot);
    int bit = 1 << active;
    if ((mask & bit) == 0) return r_err(F_OtaAbError_BadSlot);
    uint32_t av = active == 0 ? va : vb;
    if (av < floor) return r_err(F_OtaAbError_RollbackFloorAboveVersion);
    memset(out, 0, sizeof(*out));
    out->active = active;
    out->mask = mask;
    out->va = va;
    out->vb = vb;
    out->floor = floor;
    return r_ok(0);
}

static R rab_begin(RefAB *a) {
    if (a->state != 0) return r_err(F_OtaAbError_InvalidState);
    rab_clear(a);
    int target = 1 - a->active;
    int tbit = 1 << target;
    a->mask = a->mask & (3 - tbit);
    a->sslot = target;
    a->state = 1;
    return r_ok(target);
}

static R rab_stage(RefAB *a, const F_OtaPolicyInfo *info, uint16_t flags,
                   uint32_t len, uint32_t crc) {
    if (a->state != 1) return r_err(F_OtaAbError_InvalidState);
    if (a->sslot != 1 - a->active) return r_err(F_OtaAbError_InvalidState);
    uint32_t cur = rab_active_ver(a);
    if (info->version <= cur) return r_err(F_OtaAbError_VersionNotNewer);
    if (info->rollback_floor < a->floor)
        return r_err(F_OtaAbError_RollbackFloorTooLow);
    if (info->rollback_floor > info->version)
        return r_err(F_OtaAbError_RollbackFloorAboveVersion);
    a->sver = info->version;
    a->sfloor = info->rollback_floor;
    a->sflags = flags;
    a->ssize = len;
    a->scrc = crc;
    a->shw = info->hw_id;
    a->state = 2;
    return r_ok(a->sslot);
}

static R rab_abort(RefAB *a) {
    if (a->state != 1 && a->state != 2) return r_err(F_OtaAbError_InvalidState);
    rab_clear(a);
    a->state = 0;
    return r_ok(a->active);
}

static R rab_commit(RefAB *a) {
    if (a->state != 2) return r_err(F_OtaAbError_InvalidState);
    int target = a->sslot;
    if (target != 1 - a->active) return r_err(F_OtaAbError_InvalidState);
    if (target == 0) {
        a->va = a->sver;
        a->mask |= 1;
    } else {
        a->vb = a->sver;
        a->mask |= 2;
    }
    a->active = target;
    a->state = 3;
    return r_ok(target);
}

static R rab_confirm(RefAB *a) {
    if (a->state != 3) return r_err(F_OtaAbError_InvalidState);
    a->floor = a->sfloor;
    rab_clear(a);
    a->state = 0;
    return r_ok(a->active);
}

static R rab_rollback(RefAB *a) {
    int st = a->state;
    if (st == 3) {
        int trial = a->active;
        int tbit = 1 << trial;
        int target = 1 - trial;
        int bit = 1 << target;
        if ((a->mask & bit) == 0) return r_err(F_OtaAbError_SlotInvalid);
        a->mask = a->mask & (3 - tbit);
        a->active = target;
        rab_clear(a);
        a->state = 0;
        return r_ok(target);
    }
    if (st == 0) {
        int target = 1 - a->active;
        int bit = 1 << target;
        if ((a->mask & bit) == 0) return r_err(F_OtaAbError_SlotInvalid);
        uint32_t v = rab_ver(a, target);
        if (v < a->floor) return r_err(F_OtaAbError_RollbackBlocked);
        a->active = target;
        return r_ok(target);
    }
    return r_err(F_OtaAbError_InvalidState);
}

static R rab_export(const RefAB *a, uint8_t *out) {
    int st = a->state;
    if (st < 0 || st > 3) return r_err(F_OtaAbError_InvalidState);
    memset(out, 0, 52);
    out[0] = 79;
    out[1] = 65;
    out[2] = 66;
    out[3] = 49;
    out[4] = (uint8_t)a->active;
    out[5] = (uint8_t)(st == 3 ? 3 : 0);
    out[6] = (uint8_t)a->mask;
    put32(out + 8, a->va);
    put32(out + 12, a->vb);
    put32(out + 16, a->floor);
    if (st == 3) {
        out[20] = (uint8_t)a->sslot;
        put32(out + 24, a->sver);
        put32(out + 28, a->sfloor);
        put16(out + 32, (uint16_t)a->sflags);
        put32(out + 36, a->ssize);
        put32(out + 40, a->scrc);
        put32(out + 44, a->shw);
    }
    put32(out + 48, ref_crc32(out, 48));
    return r_ok(52);
}

static R rab_import(const uint8_t *rec, int len, RefAB *out) {
    if (len != 52) return r_err(F_OtaAbError_BadRecord);
    if (rec[0] != 79 || rec[1] != 65 || rec[2] != 66 || rec[3] != 49)
        return r_err(F_OtaAbError_BadRecord);
    if (ref_crc32(rec, 48) != le32(rec + 48)) return r_err(F_OtaAbError_BadCrc);
    int active = rec[4];
    int st = rec[5];
    int mask = rec[6];
    if (rec[7] != 0) return r_err(F_OtaAbError_BadRecord);
    if (active != 0 && active != 1) return r_err(F_OtaAbError_BadSlot);
    if (mask < 1 || mask > 3) return r_err(F_OtaAbError_BadRecord);
    if ((mask & (1 << active)) == 0) return r_err(F_OtaAbError_BadRecord);
    if (st != 0 && st != 3) return r_err(F_OtaAbError_BadRecord);
    uint32_t va = le32(rec + 8);
    uint32_t vb = le32(rec + 12);
    uint32_t fl = le32(rec + 16);
    uint32_t av = active == 0 ? va : vb;
    if (av < fl) return r_err(F_OtaAbError_BadRecord);
    memset(out, 0, sizeof(*out));
    out->active = active;
    out->mask = mask;
    out->va = va;
    out->vb = vb;
    out->floor = fl;
    if (st == 0) {
        for (int i = 20; i < 48; i++)
            if (rec[i] != 0) return r_err(F_OtaAbError_BadRecord);
        out->state = 0;
        return r_ok(0);
    }
    int sslot = rec[20];
    if (sslot != 0 && sslot != 1) return r_err(F_OtaAbError_BadRecord);
    if (sslot != active) return r_err(F_OtaAbError_BadRecord);
    if (rec[21] != 0 || rec[22] != 0 || rec[23] != 0 ||
        rec[34] != 0 || rec[35] != 0)
        return r_err(F_OtaAbError_BadRecord);
    int other = 1 - active;
    if ((mask & (1 << other)) == 0) return r_err(F_OtaAbError_BadRecord);
    uint32_t sver = le32(rec + 24);
    uint32_t sfloor = le32(rec + 28);
    uint32_t sflags = le16(rec + 32);
    uint32_t ssize = le32(rec + 36);
    uint32_t scrc = le32(rec + 40);
    uint32_t shw = le32(rec + 44);
    if (sver != av) return r_err(F_OtaAbError_BadRecord);
    if (sfloor < fl || sfloor > sver) return r_err(F_OtaAbError_BadRecord);
    out->state = 3;
    out->sslot = sslot;
    out->sver = sver;
    out->sfloor = sfloor;
    out->sflags = sflags;
    out->ssize = ssize;
    out->scrc = scrc;
    out->shw = shw;
    return r_ok(0);
}

static int cmp_res(F_Result_i32_i32 a, R r, unsigned it, const char *what) {
    if ((int)a.ok != r.ok) return fail(what, it);
    if (r.ok) {
        if ((int)a.val != r.val) return fail(what, it);
    } else {
        if ((int)a.err != r.err) return fail(what, it);
    }
    return 0;
}

static int check_ab(F_OtaAB *ab, const RefAB *r, unsigned it) {
    if ((int)fn_ota_ab_active(ab) != r->active) return fail("ab active", it);
    if ((int)fn_ota_ab_state(ab) != r->state) return fail("ab state", it);
    if ((int)fn_ota_ab_valid_mask(ab) != r->mask) return fail("ab mask", it);
    if (fn_ota_ab_version(ab, 0) != r->va) return fail("ab ver_a", it);
    if (fn_ota_ab_version(ab, 1) != r->vb) return fail("ab ver_b", it);
    if (fn_ota_ab_active_version(ab) != rab_active_ver(r))
        return fail("ab active version", it);
    if (fn_ota_ab_rollback_floor(ab) != r->floor) return fail("ab floor", it);
    if ((int)fn_ota_ab_valid(ab, 0) != ((r->mask & 1) != 0))
        return fail("ab valid0", it);
    if ((int)fn_ota_ab_valid(ab, 1) != ((r->mask & 2) != 0))
        return fail("ab valid1", it);
    if ((int)fn_ota_ab_stage_slot(ab) != r->sslot) return fail("ab stage slot", it);
    if (fn_ota_ab_stage_version(ab) != r->sver) return fail("ab stage ver", it);
    if (fn_ota_ab_stage_rollback_floor(ab) != r->sfloor)
        return fail("ab stage floor", it);
    if (fn_ota_ab_stage_flags(ab) != (uint16_t)r->sflags)
        return fail("ab stage flags", it);
    if (fn_ota_ab_stage_size(ab) != r->ssize) return fail("ab stage size", it);
    if (fn_ota_ab_stage_crc(ab) != r->scrc) return fail("ab stage crc", it);
    if (fn_ota_ab_stage_hw(ab) != r->shw) return fail("ab stage hw", it);
    return 0;
}

static int fuzz_ab(void) {
    const unsigned iterations = 20000u;
    uint64_t init_ok = 0, init_err = 0, ops = 0, errors = 0;
    uint64_t begin_ok = 0, stage_ok = 0, commit_ok = 0, confirm_ok = 0;
    uint64_t abort_ok = 0, trial_rb = 0, idle_rb = 0, rollback_err = 0;
    uint64_t export_ok = 0, import_ok = 0, import_err = 0, corrupt = 0;
    uint8_t info_fw[16];
    for (int i = 0; i < 16; i++) info_fw[i] = (uint8_t)(0x50 + i);
    for (unsigned it = 0; it < iterations; it++) {
        int active = (int)(rnd() % 2u);
        uint32_t va = rnd() % 10u;
        uint32_t vb = rnd() % 10u;
        uint32_t floor = rnd() % 11u;
        int mask = 1 + (int)(rnd() % 3u);
        uint32_t variant = rnd() % 20u;
        if (variant == 0u) active = 2;
        else if (variant == 1u) mask = 0;
        else if (variant == 2u) mask = 4;
        else if (variant == 3u) floor = 10u;
        F_Result_s_OtaAB_i32 an = fn_ota_ab_new(active, va, vb, mask, floor);
        RefAB r;
        R rn = rab_new(active, va, vb, mask, floor, &r);
        if ((int)an.ok != rn.ok || (!rn.ok && (int)an.err != rn.err))
            return fail("ab new mismatch", it);
        if (!an.ok) {
            init_err++;
            continue;
        }
        init_ok++;
        F_OtaAB ab = an.val;
        if (check_ab(&ab, &r, it)) return 1;
        for (int step = 0; step < 10; step++) {
            int op = (int)(rnd() % 10u);
            if (op < 3) op = 0;
            else if (op < 5) op = 1;
            else if (op < 7) op = 3;
            else if (op < 8) op = 4;
            else if (op < 9) op = 5;
            else op = (rnd() % 2u) == 0u ? 2 : 6;
            if (op == 0) {
                R rr = rab_begin(&r);
                F_Result_i32_i32 ar = fn_ota_ab_begin(&ab);
                if (cmp_res(ar, rr, it, "ab begin mismatch")) return 1;
                if (rr.ok) begin_ok++; else errors++;
            } else if (op == 1) {
                uint32_t cur = rab_active_ver(&r);
                uint32_t base = cur >= 2u ? cur - 2u : 0u;
                uint32_t ver = base + (uint32_t)(rnd() % 6u);
                uint32_t fl;
                if (ver >= r.floor)
                    fl = r.floor + (uint32_t)(rnd() % (unsigned)(ver - r.floor + 1u));
                else
                    fl = (uint32_t)(rnd() % (unsigned)(ver + 1u));
                F_OtaPolicyInfo info;
                info.hw_id = rnd();
                info.version = ver;
                info.rollback_floor = fl;
                info.firmware.data = info_fw;
                info.firmware.len = 1 + (int)(rnd() % 16u);
                uint16_t flags = (uint16_t)(rnd() & 0xFFFFu);
                uint32_t plen = rnd() % 4096u;
                uint32_t pcrc = rnd();
                R rr = rab_stage(&r, &info, flags, plen, pcrc);
                F_Result_i32_i32 ar = fn_ota_ab_stage_ready(&ab, info, flags, plen, pcrc);
                if (cmp_res(ar, rr, it, "ab stage mismatch")) return 1;
                if (rr.ok) stage_ok++; else errors++;
            } else if (op == 2) {
                R rr = rab_abort(&r);
                F_Result_i32_i32 ar = fn_ota_ab_abort(&ab);
                if (cmp_res(ar, rr, it, "ab abort mismatch")) return 1;
                if (rr.ok) abort_ok++; else errors++;
            } else if (op == 3) {
                R rr = rab_commit(&r);
                F_Result_i32_i32 ar = fn_ota_ab_commit(&ab);
                if (cmp_res(ar, rr, it, "ab commit mismatch")) return 1;
                if (rr.ok) commit_ok++; else errors++;
            } else if (op == 4) {
                R rr = rab_confirm(&r);
                F_Result_i32_i32 ar = fn_ota_ab_confirm(&ab);
                if (cmp_res(ar, rr, it, "ab confirm mismatch")) return 1;
                if (rr.ok) confirm_ok++; else errors++;
            } else if (op == 5) {
                int before = r.state;
                R rr = rab_rollback(&r);
                F_Result_i32_i32 ar = fn_ota_ab_rollback(&ab);
                if (cmp_res(ar, rr, it, "ab rollback mismatch")) return 1;
                if (rr.ok) {
                    if (before == 3) trial_rb++; else idle_rb++;
                } else {
                    errors++;
                    rollback_err++;
                }
            } else {
                uint8_t arec[52], rrec[52];
                R re = rab_export(&r, rrec);
                F_Result_i32_i32 ae = fn_ota_ab_export(&ab, sl(arec, 52));
                if (cmp_res(ae, re, it, "ab export mismatch")) return 1;
                if (ae.ok) {
                    if (memcmp(arec, rrec, 52) != 0)
                        return fail("ab export bytes", it);
                    export_ok++;
                } else {
                    errors++;
                }
                if (ae.ok) {
                    RefAB ri;
                    R rri = rab_import(rrec, 52, &ri);
                    F_Result_s_OtaAB_i32 ai = fn_ota_ab_import(sl(arec, 52));
                    if ((int)ai.ok != rri.ok ||
                        (!rri.ok && (int)ai.err != rri.err))
                        return fail("ab import mismatch", it);
                    if (ai.ok) {
                        if (check_ab(&ai.val, &ri, it)) return 1;
                        import_ok++;
                    } else {
                        import_err++;
                    }
                }
                uint8_t crec[52];
                memcpy(crec, arec, 52);
                int pos = (int)(rnd() % 52u);
                crec[pos] ^= (uint8_t)(1u << (rnd() % 8u));
                int clen = (rnd() % 4u) == 0u ? (int)(rnd() % 52u) : 52;
                RefAB ci;
                R rci = rab_import(crec, clen, &ci);
                F_Result_s_OtaAB_i32 cai = fn_ota_ab_import(sl(crec, clen));
                if ((int)cai.ok != rci.ok ||
                    (!rci.ok && (int)cai.err != rci.err))
                    return fail("ab corrupt import mismatch", it);
                if (cai.ok && check_ab(&cai.val, &ci, it)) return 1;
                corrupt++;
            }
            ops++;
            if (check_ab(&ab, &r, it)) return 1;
        }
    }
    printf("ab fuzz ok iterations=%u init_ok=%llu init_err=%llu ops=%llu "
           "errors=%llu begin=%llu stage=%llu commit=%llu confirm=%llu "
           "abort=%llu trial_rb=%llu idle_rb=%llu rollback_err=%llu "
           "export=%llu import_ok=%llu import_err=%llu corrupt=%llu\n",
           iterations, (unsigned long long)init_ok, (unsigned long long)init_err,
           (unsigned long long)ops, (unsigned long long)errors,
           (unsigned long long)begin_ok, (unsigned long long)stage_ok,
           (unsigned long long)commit_ok, (unsigned long long)confirm_ok,
           (unsigned long long)abort_ok, (unsigned long long)trial_rb,
           (unsigned long long)idle_rb, (unsigned long long)rollback_err,
           (unsigned long long)export_ok, (unsigned long long)import_ok,
           (unsigned long long)import_err, (unsigned long long)corrupt);
    return 0;
}

int main(void) {
    const unsigned iterations = 100000u;
    uint64_t valid = 0, bad_magic = 0, bad_version = 0, too_large = 0;
    uint64_t bad_crc = 0, partial = 0, bad_state = 0, stored_bytes = 0;
    uint64_t resets = 0, empty = 0;

    uint8_t payload[128];
    uint8_t buf[160];
    uint8_t stored[128];

    for (unsigned it = 0; it < iterations; it++) {
        int payload_len = (int)(rnd() % 129u);
        uint32_t maxp = (uint32_t)payload_len + (rnd() % 9u);
        if (payload_len > 0 && (rnd() % 10u) == 0u)
            maxp = rnd() % (uint32_t)payload_len;
        uint16_t flags = (uint16_t)(rnd() & 0xFFFFu);
        for (int i = 0; i < payload_len; i++) payload[i] = (uint8_t)rnd();
        int frame_len = 16 + payload_len;
        buf[0] = 'F'; buf[1] = 'O'; buf[2] = 'T'; buf[3] = 'A';
        put16(buf + 4, 1);
        put16(buf + 6, flags);
        put32(buf + 8, (uint32_t)payload_len);
        put32(buf + 12, ref_crc32(payload, payload_len));
        for (int i = 0; i < payload_len; i++) buf[16 + i] = payload[i];

        uint32_t variant = rnd() % 10u;
        int feed_len = frame_len;
        if (variant == 6u) {
            int pos = (int)(rnd() % 4u);
            buf[pos] = (uint8_t)(buf[pos] ^ (1u + (rnd() % 255u)));
        } else if (variant == 7u) {
            put16(buf + 4, (rnd() & 1u) ? 2u : 0u);
        } else if (variant == 8u) {
            int pos = 12 + (int)(rnd() % 4u);
            buf[pos] = (uint8_t)(buf[pos] ^ (1u << (rnd() % 8u)));
        } else if (variant == 9u) {
            feed_len = (int)(rnd() % (uint32_t)frame_len);
        }

        F_OtaUpdate u = fn_upd_new(maxp);
        Ref ref;
        ref_init(&ref, maxp);
        if (check_state(&u, &ref, it)) return 1;

        int stored_len = 0;
        int first_err = -1;
        for (int i = 0; i < feed_len; i++) {
            int before = ref.phase;
            int ok = 0, val = 0, err = 0;
            ref_feed(&ref, buf[i], &ok, &val, &err);
            F_Result_i32_i32 r = fn_upd_feed(&u, buf[i]);
            if ((int)r.ok != ok ||
                (ok && (int)r.val != val) ||
                (!ok && (int)r.err != err)) {
                return fail("feed result mismatch", it);
            }
            if (ok && before == 1) {
                if (stored_len >= (int)sizeof(stored))
                    return fail("stored overflow", it);
                stored[stored_len++] = buf[i];
            }
            if (!ok && first_err < 0) first_err = err;
            if (check_state(&u, &ref, it)) return 1;
        }

        if (ref.phase == 2) {
            if (stored_len != payload_len ||
                memcmp(stored, payload, (size_t)payload_len) != 0)
                return fail("valid stored payload mismatch", it);
            if (fn_ota_crc32(sl(payload, payload_len)) != le32(buf + 12))
                return fail("valid crc mismatch", it);
            valid++;
            if (payload_len == 0) empty++;
        } else if (ref.phase == 3) {
            if (first_err == F_UpdError_BadMagic) bad_magic++;
            else if (first_err == F_UpdError_BadVersion) bad_version++;
            else if (first_err == F_UpdError_TooLarge) too_large++;
            else if (first_err == F_UpdError_BadCrc) bad_crc++;
            else return fail("unclassified failure", it);
        } else {
            partial++;
        }
        stored_bytes += (uint64_t)stored_len;

        if (ref.phase == 2 || ref.phase == 3) {
            int ok = 0, val = 0, err = 0;
            ref_feed(&ref, 0, &ok, &val, &err);
            F_Result_i32_i32 r = fn_upd_feed(&u, 0);
            if ((int)r.ok != ok ||
                (ok && (int)r.val != val) ||
                (!ok && (int)r.err != err))
                return fail("bad state result mismatch", it);
            if (check_state(&u, &ref, it)) return 1;
            bad_state++;
        }

        fn_upd_reset(&u);
        ref_reset(&ref);
        if (check_state(&u, &ref, it)) return 1;
        resets++;
    }

    if (fuzz_framing()) return 1;
    if (fuzz_policy()) return 1;
    if (fuzz_ab()) return 1;
    printf("ota_updater fuzz ok iterations=%u valid=%llu empty=%llu "
           "bad_magic=%llu bad_version=%llu too_large=%llu bad_crc=%llu "
           "partial=%llu bad_state=%llu stored_bytes=%llu resets=%llu\n",
           iterations, (unsigned long long)valid, (unsigned long long)empty,
           (unsigned long long)bad_magic, (unsigned long long)bad_version,
           (unsigned long long)too_large, (unsigned long long)bad_crc,
           (unsigned long long)partial, (unsigned long long)bad_state,
           (unsigned long long)stored_bytes, (unsigned long long)resets);
    return 0;
}
