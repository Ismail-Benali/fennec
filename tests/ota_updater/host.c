#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "updater.h"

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

static int build_frame(uint8_t *out, uint16_t flags, const uint8_t *payload, int plen) {
    out[0] = 'F'; out[1] = 'O'; out[2] = 'T'; out[3] = 'A';
    put16(out + 4, 1);
    put16(out + 6, flags);
    put32(out + 8, (uint32_t)plen);
    put32(out + 12, crc32(payload, plen));
    for (int i = 0; i < plen; i++) out[16 + i] = payload[i];
    return 16 + plen;
}

static int feed_chunk(F_OtaUpdate *u, const uint8_t *p, int n,
                      uint8_t *stored, int *stored_len,
                      int *last_val, int *last_phase) {
    int last = 0;
    for (int i = 0; i < n; i++) {
        int before = (int)fn_upd_phase(u);
        F_Result_i32_i32 r = fn_upd_feed(u, p[i]);
        if (!r.ok) return -1;
        last = (int)r.val;
        if (before == 1) {
            uint32_t rec = fn_upd_received(u);
            int off = (int)(rec - 1u);
            if (off != *stored_len) return -2;
            stored[(*stored_len)++] = p[i];
        }
    }
    *last_val = last;
    *last_phase = (int)fn_upd_phase(u);
    return 0;
}

static int feed_error(F_OtaUpdate *u, const uint8_t *p, int n, int *consumed) {
    for (int i = 0; i < n; i++) {
        F_Result_i32_i32 r = fn_upd_feed(u, p[i]);
        if (!r.ok) {
            *consumed = i + 1;
            return (int)r.err;
        }
    }
    *consumed = n;
    return -1;
}

static void put_tlv_u32(uint8_t *out, int *off, uint16_t kind, uint32_t v) {
    out[(*off)++] = (uint8_t)(kind & 255u);
    out[(*off)++] = (uint8_t)(kind >> 8);
    out[(*off)++] = 4;
    out[(*off)++] = 0;
    out[(*off)++] = (uint8_t)(v & 255u);
    out[(*off)++] = (uint8_t)((v >> 8) & 255u);
    out[(*off)++] = (uint8_t)((v >> 16) & 255u);
    out[(*off)++] = (uint8_t)((v >> 24) & 255u);
}

static void put_tlv_bytes(uint8_t *out, int *off, uint16_t kind, const uint8_t *v, int n) {
    out[(*off)++] = (uint8_t)(kind & 255u);
    out[(*off)++] = (uint8_t)(kind >> 8);
    out[(*off)++] = (uint8_t)(n & 255);
    out[(*off)++] = (uint8_t)((n >> 8) & 255);
    for (int i = 0; i < n; i++) out[(*off)++] = v[i];
}

static int build_meta(uint8_t *out, uint32_t hw, uint32_t ver, uint32_t rfloor,
                      const uint8_t *fw, int fwlen) {
    int off = 0;
    put_tlv_u32(out, &off, 1, hw);
    put_tlv_u32(out, &off, 2, ver);
    put_tlv_u32(out, &off, 3, rfloor);
    put_tlv_bytes(out, &off, 4, fw, fwlen);
    return off;
}

static int policy_err(const uint8_t *payload, int len, uint16_t flags, F_OtaDevice dev) {
    F_Result_s_OtaPolicyInfo_i32 r = fn_ota_policy_check(sl((void *)payload, len), flags, dev);
    return r.ok ? -1 : (int)r.err;
}

static int encode_wire(int mode, const uint8_t *frame, int flen, uint8_t *wire, int cap) {
    F_Result_i32_i32 r;
    if (mode == 0) {
        r = fn_framing_cobs_encode(sl((void *)frame, flen), sl(wire, cap - 1));
        if (!r.ok) return -1;
        if (r.val >= cap) return -2;
        wire[r.val] = 0;
        return r.val + 1;
    }
    r = fn_framing_slip_encode(sl((void *)frame, flen), sl(wire, cap));
    if (!r.ok) return -1;
    return r.val;
}

static int feed_wire(int mode, const uint8_t *wire, int wlen, int max_frame, int max_payload,
                     uint8_t *stored, int *stored_len, int *phase, int *last_event,
                     int *ends) {
    F_Result_s_FramingStream_i32 fr = fn_framing_stream_new(mode, max_frame);
    if (!fr.ok) return -100 - (int)fr.err;
    F_FramingStream fs = fr.val;
    F_OtaUpdate u = fn_upd_new((uint32_t)max_payload);
    *stored_len = 0;
    *last_event = -1;
    *ends = 0;
    for (int i = 0; i < wlen; i++) {
        uint8_t dec = 0;
        F_Result_i32_i32 r = fn_framing_stream_feed(&fs, wire[i], &dec);
        if (!r.ok) {
            *last_event = 1000 + (int)r.err;
            *phase = (int)fn_upd_phase(&u);
            return -1;
        }
        *last_event = (int)r.val;
        if (r.val == 1) {
            int before = (int)fn_upd_phase(&u);
            F_Result_i32_i32 ur = fn_upd_feed(&u, dec);
            if (!ur.ok) {
                *last_event = 2000 + (int)ur.err;
                *phase = (int)fn_upd_phase(&u);
                return -2;
            }
            if (before == 1) {
                if (*stored_len >= max_payload) return -3;
                stored[(*stored_len)++] = dec;
            }
        } else if (r.val == 2) {
            *ends = *ends + 1;
        }
    }
    *phase = (int)fn_upd_phase(&u);
    return 0;
}

int main(void) {
    static const uint8_t payload[14] = {
        0x01, 0x00, 0x02, 0x00, 0x34, 0x12,
        0x02, 0x00, 0x04, 0x00, 0x78, 0x56, 0x34, 0x12
    };
    uint8_t frame[64];
    uint8_t stored[64];
    uint8_t copy[64];
    F_Result_i32_i32 r;

    uint32_t full = fn_ota_crc32(sl((void *)payload, 14));
    uint32_t split = fn_ota_crc32_update(0, sl((void *)payload, 5));
    split = fn_ota_crc32_update(split, sl((void *)(payload + 5), 9));
    printf("crc ok=%d split=%d\n", full == crc32(payload, 14), split == full);

    int flen = build_frame(frame, 7, payload, 14);
    F_OtaUpdate u = fn_upd_new(64);
    printf("init phase=%d total=%u received=%u flags=%u crc=%u\n",
           (int)fn_upd_phase(&u), (unsigned)fn_upd_total_len(&u),
           (unsigned)fn_upd_received(&u), (unsigned)fn_upd_flags(&u),
           (unsigned)fn_upd_crc(&u));

    int stored_len = 0, last_val = 0, last_phase = 0;
    const int chunks[6] = { 1, 3, 7, 5, 2, 16 };
    int off = 0, ci = 0;
    while (off < flen) {
        int take = chunks[ci % 6];
        if (take > flen - off) take = flen - off;
        if (feed_chunk(&u, frame + off, take, stored, &stored_len,
                       &last_val, &last_phase) != 0) {
            printf("chunk feed failed\n");
            return 1;
        }
        off += take;
        ci++;
    }
    printf("valid phase=%d received=%u total=%u flags=%u crc=%u storage=%d last=%d\n",
           (int)fn_upd_phase(&u), (unsigned)fn_upd_received(&u),
           (unsigned)fn_upd_total_len(&u), (unsigned)fn_upd_flags(&u),
           (unsigned)fn_upd_crc(&u), stored_len, last_val);
    printf("payload_match=%d\n", stored_len == 14 && memcmp(stored, payload, 14) == 0);

    F_Result_s_OtaManifest_i32 parsed = fn_ota_parse(sl(frame, flen));
    int entries = -1;
    if (parsed.ok) {
        F_Result_i32_i32 v = fn_ota_validate(parsed.val.payload);
        if (v.ok) entries = (int)v.val;
    }
    printf("manifest parse=%d entries=%d\n", (int)parsed.ok, entries);

    r = fn_upd_feed(&u, 0);
    printf("extra ok=%d err=%d\n", (int)r.ok, (int)r.err);
    fn_upd_reset(&u);
    printf("reset phase=%d received=%u total=%u crc=%u flags=%u\n",
           (int)fn_upd_phase(&u), (unsigned)fn_upd_received(&u),
           (unsigned)fn_upd_total_len(&u), (unsigned)fn_upd_crc(&u),
           (unsigned)fn_upd_flags(&u));

    int consumed = 0;
    int err;

    memcpy(copy, frame, (size_t)flen);
    copy[0] = 'X';
    F_OtaUpdate bad = fn_upd_new(64);
    err = feed_error(&bad, copy, flen, &consumed);
    printf("bad_magic err=%d at=%d phase=%d\n", err, consumed, (int)fn_upd_phase(&bad));
    r = fn_upd_feed(&bad, 0);
    printf("failed_sticky ok=%d err=%d\n", (int)r.ok, (int)r.err);
    fn_upd_reset(&bad);

    memcpy(copy, frame, (size_t)flen);
    copy[4] = 2;
    err = feed_error(&bad, copy, flen, &consumed);
    printf("bad_version err=%d at=%d phase=%d\n", err, consumed, (int)fn_upd_phase(&bad));
    fn_upd_reset(&bad);

    F_OtaUpdate small = fn_upd_new(8);
    err = feed_error(&small, frame, flen, &consumed);
    printf("too_large err=%d at=%d phase=%d\n", err, consumed, (int)fn_upd_phase(&small));
    fn_upd_reset(&small);

    memcpy(copy, frame, (size_t)flen);
    copy[12] ^= 1;
    err = feed_error(&bad, copy, flen, &consumed);
    printf("bad_crc err=%d at=%d phase=%d\n", err, consumed, (int)fn_upd_phase(&bad));
    fn_upd_reset(&bad);

    uint8_t empty[16];
    build_frame(empty, 5, payload, 0);
    stored_len = 0;
    if (feed_chunk(&bad, empty, 16, stored, &stored_len, &last_val, &last_phase) != 0) {
        printf("empty feed failed\n");
        return 1;
    }
    printf("empty phase=%d received=%u total=%u flags=%u last=%d storage=%d\n",
           (int)fn_upd_phase(&bad), (unsigned)fn_upd_received(&bad),
           (unsigned)fn_upd_total_len(&bad), (unsigned)fn_upd_flags(&bad),
           last_val, stored_len);
    r = fn_upd_feed(&bad, 0);
    printf("empty_extra ok=%d err=%d\n", (int)r.ok, (int)r.err);
    fn_upd_reset(&bad);

    stored_len = 0;
    if (feed_chunk(&bad, frame, 10, stored, &stored_len, &last_val, &last_phase) != 0) {
        printf("partial header failed\n");
        return 1;
    }
    printf("partial_header phase=%d received=%u\n",
           (int)fn_upd_phase(&bad), (unsigned)fn_upd_received(&bad));
    fn_upd_reset(&bad);
    if (feed_chunk(&bad, frame, 21, stored, &stored_len, &last_val, &last_phase) != 0) {
        printf("partial payload failed\n");
        return 1;
    }
    printf("partial_payload phase=%d received=%u\n",
           (int)fn_upd_phase(&bad), (unsigned)fn_upd_received(&bad));
    fn_upd_reset(&bad);
    printf("partial_reset phase=%d received=%u\n",
           (int)fn_upd_phase(&bad), (unsigned)fn_upd_received(&bad));

    static const uint8_t fw[8] = { 0xDE, 0xAD, 0xBE, 0xEF, 0x11, 0x22, 0x33, 0x44 };
    uint8_t meta[128];
    uint8_t tmp[128];
    int mlen = build_meta(meta, 0x11223344u, 5u, 4u, fw, 8);
    F_OtaDevice dev;
    dev.hw_id = 0x11223344u;
    dev.current_version = 3u;
    dev.rollback_floor = 2u;
    dev.required_flags = 0x0001u;
    dev.forbidden_flags = 0x0002u;
    uint16_t pflags = 5u;
    uint32_t mcrc = fn_ota_crc32(sl(meta, mlen));

    F_Result_s_OtaPolicyInfo_i32 pr = fn_ota_policy_check(sl(meta, mlen), pflags, dev);
    printf("policy ok=%d hw=%x ver=%u floor=%u fw=%d\n", (int)pr.ok,
           (unsigned)pr.val.hw_id, (unsigned)pr.val.version,
           (unsigned)pr.val.rollback_floor, (int)pr.val.firmware.len);

    F_OtaDevice dd = dev;
    dd.hw_id = 0x55667788u;
    int e_hw = policy_err(meta, mlen, pflags, dd);
    dd = dev; dd.required_flags = 0x0008u;
    int e_req = policy_err(meta, mlen, pflags, dd);
    dd = dev; dd.forbidden_flags = 0x0004u;
    int e_forb = policy_err(meta, mlen, pflags, dd);
    dd = dev; dd.current_version = 5u;
    int e_ver = policy_err(meta, mlen, pflags, dd);
    dd = dev; dd.rollback_floor = 5u;
    int e_low = policy_err(meta, mlen, pflags, dd);

    int tlen = build_meta(tmp, 0x11223344u, 5u, 6u, fw, 8);
    int e_high = policy_err(tmp, tlen, pflags, dev);

    int poff = 0;
    put_tlv_u32(tmp, &poff, 2, 5u);
    put_tlv_u32(tmp, &poff, 3, 4u);
    put_tlv_bytes(tmp, &poff, 4, fw, 8);
    int e_mhw = policy_err(tmp, poff, pflags, dev);

    poff = 0;
    put_tlv_u32(tmp, &poff, 1, 0x11223344u);
    put_tlv_u32(tmp, &poff, 3, 4u);
    put_tlv_bytes(tmp, &poff, 4, fw, 8);
    int e_mver = policy_err(tmp, poff, pflags, dev);

    poff = 0;
    put_tlv_u32(tmp, &poff, 1, 0x11223344u);
    put_tlv_u32(tmp, &poff, 2, 5u);
    put_tlv_bytes(tmp, &poff, 4, fw, 8);
    int e_mfloor = policy_err(tmp, poff, pflags, dev);

    poff = 0;
    put_tlv_u32(tmp, &poff, 1, 0x11223344u);
    put_tlv_u32(tmp, &poff, 2, 5u);
    put_tlv_u32(tmp, &poff, 3, 4u);
    int e_mfw = policy_err(tmp, poff, pflags, dev);

    poff = 0;
    put_tlv_u32(tmp, &poff, 1, 0x11223344u);
    uint8_t badv[2] = { 5, 0 };
    put_tlv_bytes(tmp, &poff, 2, badv, 2);
    put_tlv_u32(tmp, &poff, 3, 4u);
    put_tlv_bytes(tmp, &poff, 4, fw, 8);
    int e_badval = policy_err(tmp, poff, pflags, dev);

    poff = 0;
    put_tlv_u32(tmp, &poff, 1, 0x11223344u);
    put_tlv_u32(tmp, &poff, 1, 0x11223344u);
    put_tlv_u32(tmp, &poff, 2, 5u);
    put_tlv_u32(tmp, &poff, 3, 4u);
    put_tlv_bytes(tmp, &poff, 4, fw, 8);
    int e_dup = policy_err(tmp, poff, pflags, dev);

    memcpy(tmp, meta, (size_t)mlen);
    tmp[mlen] = 1;
    tmp[mlen + 1] = 0;
    int e_tlv = policy_err(tmp, mlen + 2, pflags, dev);

    printf("policy rejects hw=%d flags_req=%d flags_forb=%d ver=%d floor_low=%d "
           "floor_high=%d missing_hw=%d missing_ver=%d missing_floor=%d "
           "missing_fw=%d bad_width=%d dup=%d bad_tlv=%d\n",
           e_hw, e_req, e_forb, e_ver, e_low, e_high, e_mhw, e_mver,
           e_mfloor, e_mfw, e_badval, e_dup, e_tlv);

    F_Result_s_OtaAB_i32 abr = fn_ota_ab_new(0, 3u, 0u, 1, 2u);
    F_OtaAB ab = abr.val;
    printf("ab init ok=%d active=%d ver=%u floor=%u mask=%d state=%d\n",
           (int)abr.ok, (int)fn_ota_ab_active(&ab),
           (unsigned)fn_ota_ab_active_version(&ab),
           (unsigned)fn_ota_ab_rollback_floor(&ab),
           (int)fn_ota_ab_valid_mask(&ab), (int)fn_ota_ab_state(&ab));

    F_Result_i32_i32 br = fn_ota_ab_begin(&ab);
    printf("ab begin ok=%d slot=%d state=%d mask=%d\n", (int)br.ok, (int)br.val,
           (int)fn_ota_ab_state(&ab), (int)fn_ota_ab_valid_mask(&ab));

    uint8_t rec[52];
    F_Result_i32_i32 er = fn_ota_ab_export(&ab, sl(rec, 52));
    F_Result_s_OtaAB_i32 sr = fn_ota_ab_import(sl(rec, 52));
    printf("ab staging_mark ok=%d len=%d import_ok=%d active=%d mask=%d state=%d\n",
           (int)er.ok, (int)er.val, (int)sr.ok,
           sr.ok ? (int)fn_ota_ab_active(&sr.val) : -1,
           sr.ok ? (int)fn_ota_ab_valid_mask(&sr.val) : -1,
           sr.ok ? (int)fn_ota_ab_state(&sr.val) : -1);

    F_Result_i32_i32 rr = fn_ota_ab_stage_ready(&ab, pr.val, pflags,
                                                (uint32_t)mlen, mcrc);
    printf("ab stage ok=%d slot=%d state=%d ver=%u floor=%u flags=%u size=%u crc=%u hw=%x\n",
           (int)rr.ok, (int)rr.val, (int)fn_ota_ab_state(&ab),
           (unsigned)fn_ota_ab_stage_version(&ab),
           (unsigned)fn_ota_ab_stage_rollback_floor(&ab),
           (unsigned)fn_ota_ab_stage_flags(&ab),
           (unsigned)fn_ota_ab_stage_size(&ab),
           (unsigned)fn_ota_ab_stage_crc(&ab),
           (unsigned)fn_ota_ab_stage_hw(&ab));

    F_Result_i32_i32 cr = fn_ota_ab_commit(&ab);
    printf("ab commit ok=%d active=%d state=%d va=%u vb=%u mask=%d floor=%u\n",
           (int)cr.ok, (int)fn_ota_ab_active(&ab), (int)fn_ota_ab_state(&ab),
           (unsigned)fn_ota_ab_version(&ab, 0), (unsigned)fn_ota_ab_version(&ab, 1),
           (int)fn_ota_ab_valid_mask(&ab), (unsigned)fn_ota_ab_rollback_floor(&ab));

    er = fn_ota_ab_export(&ab, sl(rec, 52));
    F_Result_s_OtaAB_i32 tir = fn_ota_ab_import(sl(rec, 52));
    printf("ab trial_record ok=%d len=%d import_ok=%d active=%d state=%d slot=%d "
           "ver=%u floor=%u\n",
           (int)er.ok, (int)er.val, (int)tir.ok,
           tir.ok ? (int)fn_ota_ab_active(&tir.val) : -1,
           tir.ok ? (int)fn_ota_ab_state(&tir.val) : -1,
           tir.ok ? (int)fn_ota_ab_stage_slot(&tir.val) : -1,
           tir.ok ? (unsigned)fn_ota_ab_stage_version(&tir.val) : 0u,
           tir.ok ? (unsigned)fn_ota_ab_stage_rollback_floor(&tir.val) : 0u);

    uint8_t badrec[52];
    memcpy(badrec, rec, 52);
    badrec[10] ^= 1;
    F_Result_s_OtaAB_i32 brc = fn_ota_ab_import(sl(badrec, 52));
    printf("ab bad_record ok=%d err=%d\n", (int)brc.ok, (int)brc.err);

    F_Result_i32_i32 cf = fn_ota_ab_confirm(&ab);
    printf("ab confirm ok=%d active=%d state=%d floor=%u mask=%d\n",
           (int)cf.ok, (int)fn_ota_ab_active(&ab), (int)fn_ota_ab_state(&ab),
           (unsigned)fn_ota_ab_rollback_floor(&ab),
           (int)fn_ota_ab_valid_mask(&ab));

    er = fn_ota_ab_export(&ab, sl(rec, 52));
    F_Result_s_OtaAB_i32 fir = fn_ota_ab_import(sl(rec, 52));
    printf("ab final_record ok=%d import_ok=%d active=%d floor=%u state=%d\n",
           (int)er.ok, (int)fir.ok,
           fir.ok ? (int)fn_ota_ab_active(&fir.val) : -1,
           fir.ok ? (unsigned)fn_ota_ab_rollback_floor(&fir.val) : 0u,
           fir.ok ? (int)fn_ota_ab_state(&fir.val) : -1);

    F_Result_i32_i32 rbr = fn_ota_ab_rollback(&ab);
    printf("ab rollback_blocked ok=%d err=%d active=%d\n",
           (int)rbr.ok, (int)rbr.err, (int)fn_ota_ab_active(&ab));

    F_Result_s_OtaAB_i32 tnew = fn_ota_ab_new(0, 3u, 0u, 1, 2u);
    F_OtaAB tab = tnew.val;
    fn_ota_ab_begin(&tab);
    fn_ota_ab_stage_ready(&tab, pr.val, pflags, (uint32_t)mlen, mcrc);
    fn_ota_ab_commit(&tab);
    F_Result_i32_i32 trb = fn_ota_ab_rollback(&tab);
    printf("ab trial_rollback ok=%d active=%d state=%d mask=%d floor=%u bvalid=%d\n",
           (int)trb.ok, (int)fn_ota_ab_active(&tab), (int)fn_ota_ab_state(&tab),
           (int)fn_ota_ab_valid_mask(&tab),
           (unsigned)fn_ota_ab_rollback_floor(&tab),
           (int)fn_ota_ab_valid(&tab, 1));

    uint8_t frame2[256];
    int flen2 = build_frame(frame2, pflags, meta, mlen);
    uint8_t wire[512];
    uint8_t stored2[256];
    int slen = 0, phase = 0, last_event = 0, ends = 0;

    int wlen = encode_wire(0, frame2, flen2, wire, 512);
    int frc = feed_wire(0, wire, wlen, 512, 256, stored2, &slen, &phase,
                        &last_event, &ends);
    printf("transport cobs rc=%d phase=%d stored=%d match=%d ends=%d event=%d\n",
           frc, phase, slen, slen == mlen && memcmp(stored2, meta, (size_t)mlen) == 0,
           ends, last_event);

    wlen = encode_wire(1, frame2, flen2, wire, 512);
    frc = feed_wire(1, wire, wlen, 512, 256, stored2, &slen, &phase,
                    &last_event, &ends);
    printf("transport slip rc=%d phase=%d stored=%d match=%d ends=%d event=%d\n",
           frc, phase, slen, slen == mlen && memcmp(stored2, meta, (size_t)mlen) == 0,
           ends, last_event);

    uint8_t noisy[520];
    int nw = 0;
    noisy[nw++] = 0;
    noisy[nw++] = 0;
    int wlen2 = encode_wire(0, frame2, flen2, noisy + nw, 512);
    nw += wlen2;
    noisy[nw++] = 0;
    frc = feed_wire(0, noisy, nw, 512, 256, stored2, &slen, &phase,
                    &last_event, &ends);
    printf("transport cobs_noise rc=%d phase=%d ends=%d last_event=%d\n",
           frc, phase, ends, last_event);

    F_Result_s_FramingStream_i32 badm = fn_framing_stream_new(2, 64);
    F_Result_s_FramingStream_i32 badl = fn_framing_stream_new(0, 0);
    F_Result_s_FramingStream_i32 fsr = fn_framing_stream_new(0, 64);
    F_FramingStream fs = fsr.val;
    uint8_t dec = 0;
    F_Result_i32_i32 q1 = fn_framing_stream_feed(&fs, 2, &dec);
    F_Result_i32_i32 q2 = fn_framing_stream_feed(&fs, 0, &dec);
    F_Result_s_FramingStream_i32 fsr2 = fn_framing_stream_new(0, 2);
    F_FramingStream smallfs = fsr2.val;
    uint8_t enc3[8];
    uint8_t in3[3] = { 1, 2, 3 };
    F_Result_i32_i32 e3 = fn_framing_cobs_encode(sl(in3, 3), sl(enc3, 8));
    int too = 0;
    if (e3.ok) {
        for (int i = 0; i < (int)e3.val && too == 0; i++) {
            F_Result_i32_i32 z = fn_framing_stream_feed(&smallfs, enc3[i], &dec);
            if (!z.ok) too = (int)z.err;
        }
    }
    printf("stream errors mode=%d limit=%d bad=%d too_large=%d q1=%d\n",
           badm.ok ? -1 : (int)badm.err, badl.ok ? -1 : (int)badl.err,
           q1.ok && !q2.ok ? (int)q2.err : -1, too, (int)q1.val);

    return 0;
}
