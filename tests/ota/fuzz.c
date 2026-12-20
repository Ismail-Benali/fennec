#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "ota.h"

static uint32_t rng_state = 0xA5A5F00Du;

static uint32_t rnd(void) {
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static void on_panic(const char *msg, int32_t line) {
    fprintf(stderr, "OTA PANIC at line %d: %s\n", (int)line, msg);
    exit(2);
}

static F_slice sl(void *p, int len) {
    F_slice s;
    s.data = p;
    s.len = len;
    return s;
}

static void fail(const char *what, unsigned iter) {
    fprintf(stderr, "FAIL %s at iteration %u (rng=%08x)\n", what, iter,
            (unsigned)rng_state);
    exit(1);
}

static uint16_t le16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static void put16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 255u);
    p[1] = (uint8_t)(v >> 8);
}

static uint32_t ref_crc32(const uint8_t *p, int n) {
    uint32_t crc = 0xFFFFFFFFu;
    for (int i = 0; i < n; i++) {
        crc ^= (uint32_t)p[i];
        for (int b = 0; b < 8; b++)
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
    }
    return crc ^ 0xFFFFFFFFu;
}

static int ref_parse_error(const uint8_t *buf, int len) {
    if (len < 16) return F_OtaError_TooShort;
    if (buf[0] != 70 || buf[1] != 79 || buf[2] != 84 || buf[3] != 65)
        return F_OtaError_BadMagic;
    if (le16(buf + 4) != 1) return F_OtaError_BadVersion;
    if (le32(buf + 8) != (uint32_t)(len - 16)) return F_OtaError_BadLength;
    if (le32(buf + 12) != ref_crc32(buf + 16, len - 16))
        return F_OtaError_BadCrc;
    return -1;
}

static int ref_tlv_count(const uint8_t *p, int n) {
    int off = 0, cnt = 0;
    while (off < n) {
        if (n - off < 4) return -1;
        int vlen = (int)p[off + 2] | ((int)p[off + 3] << 8);
        if (n - off - 4 < vlen) return -1;
        off += 4 + vlen;
        cnt++;
    }
    return cnt;
}

static int ref_find_offset(const uint8_t *p, int n, uint16_t kind, int *vlen) {
    int off = 0;
    while (off < n) {
        if (n - off < 4) return -1;
        int vl = (int)p[off + 2] | ((int)p[off + 3] << 8);
        if (n - off - 4 < vl) return -1;
        if (le16(p + off) == kind) {
            *vlen = vl;
            return off;
        }
        off += 4 + vl;
    }
    return -1;
}

static F_Result_s_OtaManifest_i32 verify_parse(const uint8_t *buf, int len,
                                               unsigned it, unsigned *okc,
                                               unsigned *errc) {
    F_Result_s_OtaManifest_i32 r = fn_ota_parse(sl((void *)buf, len));
    int exp = ref_parse_error(buf, len);
    if (exp >= 0) {
        if (r.ok) fail("parse accepted invalid", it);
        if (r.err != exp) fail("parse wrong error", it);
        (*errc)++;
        return r;
    }
    if (!r.ok) fail("parse rejected valid", it);
    if (r.val.version != 1) fail("parse version", it);
    if (r.val.flags != le16(buf + 6)) fail("parse flags", it);
    if (r.val.payload.len != len - 16) fail("parse payload len", it);
    if (len > 16 && r.val.payload.data != buf + 16) fail("parse payload ptr", it);
    if (r.val.crc != ref_crc32(buf + 16, len - 16)) fail("parse crc", it);
    (*okc)++;
    return r;
}

static void check_payload_tlv(const uint8_t *payload, int plen, unsigned it,
                              unsigned *validated, unsigned *validation_err) {
    int exp = ref_tlv_count(payload, plen);
    F_Result_i32_i32 v = fn_ota_validate(sl((void *)payload, plen));
    if (exp < 0) {
        if (v.ok || v.err != F_OtaError_BadTlv) fail("validate malformed", it);
        (*validation_err)++;
    } else {
        if (!v.ok || v.val != exp) fail("validate count", it);
        (*validated)++;
    }
}

static void edge_checks(void) {
    static const char digits[] = "123456789";
    if (fn_ota_crc32(sl((void *)digits, 9)) != 0xCBF43926u)
        fail("crc32 vector", 0);
    if (fn_ota_crc32(sl((void *)digits, 0)) != 0u) fail("crc32 empty", 0);
    static uint8_t bytes[6] = { 0x34, 0x12, 0x78, 0x56, 0xBC, 0x9A };
    if (fn_ota_u16le(sl(bytes, 6), 0) != 0x1234u) fail("u16le", 0);
    if (fn_ota_u16le(sl(bytes, 6), 4) != 0x9ABCu) fail("u16le off", 0);
    if (fn_ota_u32le(sl(bytes, 6), 0) != 0x56781234u) fail("u32le", 0);

    F_Result_i32_i32 b =
        fn_ota_build(0, 0, sl(bytes, 0), sl(bytes, 0));
    if (b.ok || b.err != F_OtaError_BadVersion) fail("build bad version", 0);
    uint8_t out[8];
    b = fn_ota_build(1, 0, sl(bytes, 0), sl(out, 15));
    if (b.ok || b.err != F_OtaError_NoSpace) fail("build tiny out", 0);
    b = fn_ota_build(1, 0, sl(bytes, 4), sl(out, 8));
    if (b.ok || b.err != F_OtaError_NoSpace) fail("build small out", 0);

    uint8_t tiny[2] = { 0, 0 };
    F_Result_s_OtaManifest_i32 pr = fn_ota_parse(sl(tiny, 2));
    if (pr.ok || pr.err != F_OtaError_TooShort) fail("parse short", 0);
    uint8_t zero[16];
    memset(zero, 0, sizeof zero);
    pr = fn_ota_parse(sl(zero, 16));
    if (pr.ok || pr.err != F_OtaError_BadMagic) fail("parse magic", 0);

    uint8_t payload[4] = { 1, 0, 0, 0 };
    F_Result_s_OtaEntry_i32 er = fn_ota_entry_at(sl(payload, 4), -1);
    if (er.ok || er.err != F_OtaError_BadTlv) fail("entry neg", 0);
    er = fn_ota_entry_at(sl(payload, 4), 5);
    if (er.ok || er.err != F_OtaError_BadTlv) fail("entry past", 0);
    er = fn_ota_entry_at(sl(payload, 4), 4);
    if (er.ok || er.err != F_OtaError_NotFound) fail("entry end", 0);
    er = fn_ota_entry_at(sl(payload, 2), 0);
    if (er.ok || er.err != F_OtaError_BadTlv) fail("entry short hdr", 0);

    uint8_t one[1] = { 7 };
    F_Result_u8_i32 r8 = fn_ota_value_u8(sl(one, 1));
    if (!r8.ok || r8.val != 7) fail("value u8", 0);
    r8 = fn_ota_value_u8(sl(one, 0));
    if (r8.ok || r8.err != F_OtaError_BadValue) fail("value u8 len", 0);
    F_Result_u16_i32 r16 = fn_ota_value_u16(sl(bytes, 2));
    if (!r16.ok || r16.val != 0x1234u) fail("value u16", 0);
    r16 = fn_ota_value_u16(sl(bytes, 1));
    if (r16.ok || r16.err != F_OtaError_BadValue) fail("value u16 len", 0);
    F_Result_u32_i32 r32 = fn_ota_value_u32(sl(bytes, 4));
    if (!r32.ok || r32.val != 0x56781234u) fail("value u32", 0);
    r32 = fn_ota_value_u32(sl(bytes, 3));
    if (r32.ok || r32.err != F_OtaError_BadValue) fail("value u32 len", 0);

    static uint8_t bigval[65536];
    F_Result_i32_i32 tw =
        fn_ota_tlv_write(1, sl(bigval, 65536), sl(out, (int)sizeof out));
    if (tw.ok || tw.err != F_OtaError_BadValue) fail("tlv write too big", 0);
    tw = fn_ota_tlv_write(1, sl(bytes, 1), sl(out, 4));
    if (tw.ok || tw.err != F_OtaError_NoSpace) fail("tlv write tiny out", 0);
}

static uint32_t verify_crc_random(unsigned it, uint32_t *out) {
    uint8_t buf[64];
    int len = (int)(rnd() % 65u);
    for (int i = 0; i < len; i++) buf[i] = (uint8_t)rnd();
    uint32_t want = ref_crc32(buf, len);
    uint32_t got = fn_ota_crc32(sl(buf, len));
    if (got != want) fail("crc32 random", it);
    *out = got;
    return want;
}

int main(int argc, char **argv) {
    unsigned iterations = 200000;
    if (argc > 1) {
        unsigned long v = strtoul(argv[1], NULL, 10);
        if (v == 0) {
            fprintf(stderr, "usage: %s [iterations]\n", argv[0]);
            return 2;
        }
        iterations = (unsigned)v;
    }
    fennec_runtime_init();
    fennec_set_panic_hook(on_panic);

    edge_checks();

    unsigned built = 0, parsed_ok = 0, parsed_err = 0;
    unsigned validated = 0, validation_err = 0, entries = 0, finds = 0;
    uint32_t crc_dummy = 0;

    for (unsigned it = 0; it < iterations; it++) {
        crc_dummy ^= verify_crc_random(it, &crc_dummy);
        uint32_t mode = rnd() % 3u;

        if (mode == 0) {
            uint16_t kinds[4];
            uint8_t vals[4][8];
            int vlens[4];
            uint8_t payload[96];
            int plen = 0;
            int count = (int)(rnd() % 5u);
            for (int i = 0; i < count; i++) {
                kinds[i] = (uint16_t)(rnd() & 0xFFFFu);
                vlens[i] = (int)(rnd() % 9u);
                for (int j = 0; j < vlens[i]; j++)
                    vals[i][j] = (uint8_t)rnd();
                put16(payload + plen, kinds[i]);
                put16(payload + plen + 2, (uint16_t)vlens[i]);
                memcpy(payload + plen + 4, vals[i], (size_t)vlens[i]);
                plen += 4 + vlens[i];
            }
            uint16_t flags = (uint16_t)rnd();
            uint8_t frame[256];
            int need = 16 + plen;

            int smallcap = (int)(rnd() % (uint32_t)need);
            F_Result_i32_i32 sb =
                fn_ota_build(1, flags, sl(payload, plen), sl(frame, smallcap));
            if (sb.ok || sb.err != F_OtaError_NoSpace)
                fail("build small out", it);

            uint16_t badver = (uint16_t)((rnd() & 1u) ? 0u : 2u);
            F_Result_i32_i32 vb = fn_ota_build(badver, flags, sl(payload, plen),
                                               sl(frame, (int)sizeof frame));
            if (vb.ok || vb.err != F_OtaError_BadVersion)
                fail("build bad version", it);

            F_Result_i32_i32 b = fn_ota_build(1, flags, sl(payload, plen),
                                              sl(frame, (int)sizeof frame));
            if (!b.ok || b.val != need) fail("build ok", it);
            built++;
            if (frame[0] != 70 || frame[1] != 79 || frame[2] != 84 ||
                frame[3] != 65)
                fail("build magic", it);
            if (le16(frame + 4) != 1 || le16(frame + 6) != flags)
                fail("build header", it);
            if (le32(frame + 8) != (uint32_t)plen) fail("build plen", it);
            if (le32(frame + 12) != ref_crc32(payload, plen))
                fail("build crc", it);
            if (plen > 0 && memcmp(frame + 16, payload, (size_t)plen) != 0)
                fail("build payload", it);

            F_Result_s_OtaManifest_i32 pr =
                verify_parse(frame, need, it, &parsed_ok, &parsed_err);
            if (!pr.ok) fail("parse built", it);
            check_payload_tlv(payload, plen, it, &validated, &validation_err);
            if (ref_tlv_count(payload, plen) != count)
                fail("harness tlv count", it);

            int off = 0;
            const uint8_t *pbase = (const uint8_t *)pr.val.payload.data;
            for (int i = 0; i < count; i++) {
                F_Result_s_OtaEntry_i32 er =
                    fn_ota_entry_at(pr.val.payload, off);
                if (!er.ok) fail("entry_at", it);
                if (er.val.kind != kinds[i] ||
                    er.val.next != off + 4 + vlens[i] ||
                    er.val.value.len != vlens[i])
                    fail("entry fields", it);
                if (vlens[i] > 0 &&
                    er.val.value.data != pbase + off + 4)
                    fail("entry ptr", it);
                if (vlens[i] > 0 &&
                    memcmp(er.val.value.data, vals[i], (size_t)vlens[i]) != 0)
                    fail("entry value", it);

                uint8_t tmp[32];
                F_Result_i32_i32 wr =
                    fn_ota_tlv_write(kinds[i], sl(vals[i], vlens[i]),
                                     sl(tmp, (int)sizeof tmp));
                if (!wr.ok || wr.val != 4 + vlens[i] ||
                    memcmp(tmp, payload + off, (size_t)(4 + vlens[i])) != 0)
                    fail("tlv_write", it);
                F_Result_i32_i32 wsmall =
                    fn_ota_tlv_write(kinds[i], sl(vals[i], vlens[i]),
                                     sl(tmp, 4 + vlens[i] - 1));
                if (wsmall.ok || wsmall.err != F_OtaError_NoSpace)
                    fail("tlv_write small out", it);

                F_Result_u8_i32 r8 = fn_ota_value_u8(er.val.value);
                if (vlens[i] == 1) {
                    if (!r8.ok || r8.val != vals[i][0])
                        fail("value_u8", it);
                } else if (r8.ok || r8.err != F_OtaError_BadValue) {
                    fail("value_u8 bad len", it);
                }
                F_Result_u16_i32 r16 = fn_ota_value_u16(er.val.value);
                if (vlens[i] == 2) {
                    uint16_t e = (uint16_t)(vals[i][0] |
                                            ((uint16_t)vals[i][1] << 8));
                    if (!r16.ok || r16.val != e) fail("value_u16", it);
                } else if (r16.ok || r16.err != F_OtaError_BadValue) {
                    fail("value_u16 bad len", it);
                }
                F_Result_u32_i32 r32 = fn_ota_value_u32(er.val.value);
                if (vlens[i] == 4) {
                    uint32_t e = le32(vals[i]);
                    if (!r32.ok || r32.val != e) fail("value_u32", it);
                } else if (r32.ok || r32.err != F_OtaError_BadValue) {
                    fail("value_u32 bad len", it);
                }
                entries++;
                off = er.val.next;
            }
            F_Result_s_OtaEntry_i32 endr =
                fn_ota_entry_at(pr.val.payload, off);
            if (endr.ok || endr.err != F_OtaError_NotFound)
                fail("entry_at end", it);

            for (int i = 0; i < count; i++) {
                int vo = 0;
                int fo = ref_find_offset(payload, plen, kinds[i], &vo);
                if (fo < 0) fail("harness find", it);
                F_Result_s_OtaEntry_i32 fr =
                    fn_ota_find(pr.val.payload, kinds[i]);
                if (!fr.ok || fr.val.kind != kinds[i] ||
                    fr.val.next != fo + 4 + vo || fr.val.value.len != vo)
                    fail("find", it);
                if (vo > 0 &&
                    fr.val.value.data != pbase + fo + 4)
                    fail("find ptr", it);
                if (vo > 0 &&
                    memcmp(fr.val.value.data, payload + fo + 4, (size_t)vo) != 0)
                    fail("find value", it);
                finds++;
            }
            uint16_t missing = 0xFFFFu;
            for (;;) {
                int present = 0;
                for (int i = 0; i < count; i++)
                    if (kinds[i] == missing) present = 1;
                if (!present) break;
                missing--;
            }
            F_Result_s_OtaEntry_i32 mr = fn_ota_find(pr.val.payload, missing);
            if (mr.ok || mr.err != F_OtaError_NotFound)
                fail("find missing", it);

            uint8_t mut[256];
            memcpy(mut, frame, (size_t)need);
            int mn = need;
            uint32_t kindc = rnd() % 6u;
            if (kindc == 0) {
                int bit = (int)(rnd() % (uint32_t)(need * 8));
                mut[bit / 8] ^= (uint8_t)(1u << (bit % 8));
            } else if (kindc == 1) {
                mn = (int)(rnd() % (uint32_t)(need + 1));
            } else if (kindc == 2) {
                mut[rnd() % (uint32_t)need] = (uint8_t)rnd();
            } else if (kindc == 3) {
                if (mn < (int)sizeof mut) mut[mn++] = (uint8_t)rnd();
            } else if (kindc == 4) {
                mut[6] ^= (uint8_t)(1u << (rnd() % 8u));
            } else {
                int tlen = (int)(rnd() % (uint32_t)(plen + 1));
                F_Result_i32_i32 tb = fn_ota_build(
                    1, flags, sl(payload, tlen), sl(mut, (int)sizeof mut));
                if (!tb.ok) fail("mut rebuild", it);
                mn = tb.val;
            }
            F_Result_s_OtaManifest_i32 cr =
                verify_parse(mut, mn, it, &parsed_ok, &parsed_err);
            if (cr.ok)
                check_payload_tlv(mut + 16, mn - 16, it, &validated,
                                  &validation_err);
        } else if (mode == 1) {
            uint8_t buf[96];
            int len = (int)(rnd() % 81u);
            for (int i = 0; i < len; i++) buf[i] = (uint8_t)rnd();
            F_Result_s_OtaManifest_i32 pr =
                verify_parse(buf, len, it, &parsed_ok, &parsed_err);
            if (pr.ok) check_payload_tlv(buf + 16, len - 16, it, &validated,
                                         &validation_err);

            uint8_t tp[80];
            int tl = (int)(rnd() % 73u);
            for (int i = 0; i < tl; i++) tp[i] = (uint8_t)rnd();
            check_payload_tlv(tp, tl, it, &validated, &validation_err);

            int offs[4] = { -1, tl, tl + 1,
                            tl > 0 ? (int)(rnd() % (uint32_t)tl) : 0 };
            for (int k = 0; k < 4; k++) {
                int o = offs[k];
                F_Result_s_OtaEntry_i32 er =
                    fn_ota_entry_at(sl(tp, tl), o);
                if (o < 0 || o > tl) {
                    if (er.ok || er.err != F_OtaError_BadTlv)
                        fail("entry_at range", it);
                } else if (o == tl) {
                    if (er.ok || er.err != F_OtaError_NotFound)
                        fail("entry_at end random", it);
                } else if (tl - o < 4) {
                    if (er.ok || er.err != F_OtaError_BadTlv)
                        fail("entry_at short tail", it);
                } else {
                    int vl = (int)tp[o + 2] | ((int)tp[o + 3] << 8);
                    if (tl - o - 4 < vl) {
                        if (er.ok || er.err != F_OtaError_BadTlv)
                            fail("entry_at long value", it);
                    } else {
                        if (!er.ok || er.val.kind != le16(tp + o) ||
                            er.val.next != o + 4 + vl ||
                            er.val.value.len != vl)
                            fail("entry_at random fields", it);
                        if (vl > 0 && er.val.value.data != tp + o + 4)
                            fail("entry_at random ptr", it);
                    }
                }
            }
        } else {
            uint8_t payload[64];
            int plen = (int)(rnd() % 49u);
            for (int i = 0; i < plen; i++) payload[i] = (uint8_t)rnd();
            uint16_t flags = (uint16_t)rnd();
            uint8_t frame[128];
            F_Result_i32_i32 b = fn_ota_build(
                1, flags, sl(payload, plen), sl(frame, (int)sizeof frame));
            if (!b.ok || b.val != 16 + plen) fail("manifest build", it);
            built++;
            F_Result_s_OtaManifest_i32 pr =
                verify_parse(frame, b.val, it, &parsed_ok, &parsed_err);
            if (!pr.ok) fail("manifest parse", it);
            check_payload_tlv(payload, plen, it, &validated, &validation_err);

            uint8_t mf[128];
            memcpy(mf, frame, (size_t)b.val);
            uint32_t mk = rnd() % 4u;
            if (mk == 0) mf[0] = (uint8_t)(mf[0] ^ 1u);
            else if (mk == 1) mf[4] = (uint8_t)(mf[4] + 1u);
            else if (mk == 2) mf[8] = (uint8_t)(mf[8] ^ 1u);
            else mf[12] = (uint8_t)(mf[12] ^ 1u);
            verify_parse(mf, b.val, it, &parsed_ok, &parsed_err);
        }
    }

    fennec_runtime_cleanup();
    printf("ota fuzz ok iterations=%u built=%u parsed_ok=%u parsed_err=%u "
           "validated=%u validation_err=%u entries=%u finds=%u\n",
           iterations, built, parsed_ok, parsed_err, validated,
           validation_err, entries, finds);
    (void)crc_dummy;
    return 0;
}
