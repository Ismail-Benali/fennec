#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "ota.h"

static int checks = 0;

static void check_ok(int cond, const char *name) {
    checks++;
    if (!cond) {
        fprintf(stderr, "ota auth host FAIL: %s\n", name);
        exit(1);
    }
}

static F_slice sl(void *p, int n) {
    F_slice s;
    s.data = p;
    s.len = n;
    return s;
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
    put16(out + *off, kind);
    put16(out + *off + 2, 4);
    put32(out + *off + 4, v);
    *off += 8;
}

static void put_tlv_bytes(uint8_t *out, int *off, uint16_t kind, const uint8_t *v, int n) {
    put16(out + *off, kind);
    put16(out + *off + 2, (uint16_t)n);
    memcpy(out + *off + 4, v, (size_t)n);
    *off += 4 + n;
}

static void append_meta(uint8_t *out, int *off, uint32_t hw, uint32_t ver,
                        uint32_t rfloor, const uint8_t *fw, int fwlen) {
    put_tlv_u32(out, off, 1, hw);
    put_tlv_u32(out, off, 2, ver);
    put_tlv_u32(out, off, 3, rfloor);
    put_tlv_bytes(out, off, 4, fw, fwlen);
}

static void sig_header(uint8_t *out, int off, uint32_t key_id, int vlen) {
    put16(out + off, 5);
    put16(out + off + 2, (uint16_t)vlen);
    put32(out + off + 4, key_id);
}

static void hmac_sign(uint8_t *payload, int total, int sig_off,
                      const uint8_t *key, int klen, uint32_t key_id) {
    sig_header(payload, sig_off, key_id, 36);
    memset(payload + sig_off + 8, 0, 32);
    uint8_t msg[1024];
    int mlen = 0;
    memcpy(msg, payload, (size_t)sig_off);
    mlen += sig_off;
    int tail = total - (sig_off + 40);
    memcpy(msg + mlen, payload + sig_off + 40, (size_t)tail);
    mlen += tail;
    uint8_t tag[32];
    F_Result_i32_i32 r = fn_hmac_sha256(sl((void *)key, klen), sl(msg, mlen), sl(tag, 32));
    if (!r.ok) {
        fprintf(stderr, "ota auth host internal hmac failure\n");
        exit(2);
    }
    memcpy(payload + sig_off + 8, tag, 32);
}

static F_Result_s_OtaPolicyInfo_i32 verify(const uint8_t *payload, int len, uint16_t flags,
                                           F_OtaDevice dev, F_OtaAuth auth) {
    return fn_ota_policy_verify(sl((void *)payload, len), flags, dev, auth);
}

static void expect_err(F_Result_s_OtaPolicyInfo_i32 r, int want, const char *name) {
    checks++;
    if (r.ok || (int)r.err != want) {
        fprintf(stderr, "ota auth host FAIL: %s got ok=%d err=%d want=%d\n",
                name, (int)r.ok, (int)r.err, want);
        exit(1);
    }
}

int main(void) {
    uint8_t key[32];
    uint8_t wrong_key[32];
    for (int i = 0; i < 32; i++) {
        key[i] = (uint8_t)(i * 7 + 3);
        wrong_key[i] = key[i];
    }
    wrong_key[0] ^= 0x80u;
    const uint32_t key_id = 0x11223344u;
    uint8_t fw[24];
    for (int i = 0; i < 24; i++) fw[i] = (uint8_t)(0x40 + i);

    F_OtaDevice dev;
    dev.hw_id = 0x11223344u;
    dev.current_version = 3u;
    dev.rollback_floor = 2u;
    dev.required_flags = 1u;
    dev.forbidden_flags = 2u;
    const uint16_t flags = 5u;

    F_OtaAuth auth;
    auth.key_id = key_id;
    auth.key = sl(key, 32);
    auth.required = 1;

    uint8_t p[512];
    uint8_t tmp[512];
    int off = 0;
    append_meta(p, &off, dev.hw_id, 5u, 4u, fw, 24);
    int meta_len = off;
    int sig_off = off;
    off += 40;
    int total = off;
    hmac_sign(p, total, sig_off, key, 32, key_id);

    F_Result_s_OtaPolicyInfo_i32 r = verify(p, total, flags, dev, auth);
    check_ok(r.ok, "signed policy accepted");
    check_ok(r.val.hw_id == dev.hw_id && r.val.version == 5u &&
             r.val.rollback_floor == 4u && r.val.firmware.len == 24 &&
             memcmp(r.val.firmware.data, fw, 24) == 0, "signed policy info");
    check_ok(fn_ota_policy_verify(sl(p, total), flags, dev, auth).ok, "direct verify accepted");

    r = verify(p, total, flags, dev, auth);
    check_ok(r.ok && r.val.version == 5u, "signed replay stable");

    F_OtaAuth optional = auth;
    optional.required = 0;
    check_ok(verify(p, total, flags, dev, optional).ok, "optional signed accepted");

    uint8_t unsig[512];
    memcpy(unsig, p, (size_t)meta_len);
    check_ok(verify(unsig, meta_len, flags, dev, optional).ok, "optional unsigned accepted");
    expect_err(verify(unsig, meta_len, flags, dev, auth),
               F_OtaPolicyError_MissingSignature, "required unsigned rejected");

    F_OtaAuth wrong_id = auth;
    wrong_id.key_id = 0x55667788u;
    expect_err(verify(p, total, flags, dev, wrong_id),
               F_OtaPolicyError_WrongKey, "wrong key id");

    F_OtaAuth bad_key = auth;
    bad_key.key = sl(wrong_key, 32);
    expect_err(verify(p, total, flags, dev, bad_key),
               F_OtaPolicyError_BadSignature, "wrong key");

    memcpy(tmp, p, (size_t)total);
    tmp[sig_off + 8 + 5] ^= 1u;
    expect_err(verify(tmp, total, flags, dev, auth),
               F_OtaPolicyError_BadSignature, "tampered tag");
    expect_err(verify(tmp, total, flags, dev, optional),
               F_OtaPolicyError_BadSignature, "optional present bad tag rejected");

    memcpy(tmp, p, (size_t)total);
    tmp[meta_len - 1] ^= 1u;
    expect_err(verify(tmp, total, flags, dev, auth),
               F_OtaPolicyError_BadSignature, "tampered firmware");

    memcpy(tmp, p, (size_t)total);
    tmp[12] ^= 1u;
    expect_err(verify(tmp, total, flags, dev, auth),
               F_OtaPolicyError_BadSignature, "tampered version");
    expect_err(verify(tmp, total, flags, dev, optional),
               F_OtaPolicyError_BadSignature, "optional tampered signed rejected");

    int sig_start = 0;
    int mid = 0;
    put_tlv_u32(tmp, &mid, 1, dev.hw_id);
    put_tlv_u32(tmp, &mid, 2, 5u);
    sig_start = mid;
    mid += 40;
    put_tlv_u32(tmp, &mid, 3, 4u);
    put_tlv_bytes(tmp, &mid, 4, fw, 24);
    hmac_sign(tmp, mid, sig_start, key, 32, key_id);
    check_ok(verify(tmp, mid, flags, dev, auth).ok, "middle signature accepted");

    int front = 0;
    sig_start = 0;
    front = 40;
    append_meta(tmp, &front, dev.hw_id, 5u, 4u, fw, 24);
    hmac_sign(tmp, front, sig_start, key, 32, key_id);
    check_ok(verify(tmp, front, flags, dev, auth).ok, "front signature accepted");

    int slim = 0;
    append_meta(tmp, &slim, dev.hw_id, 5u, 4u, fw, 24);
    put_tlv_u32(tmp, &slim, 99, 0xdeadbeefu);
    sig_start = slim;
    slim += 40;
    hmac_sign(tmp, slim, sig_start, key, 32, key_id);
    check_ok(verify(tmp, slim, flags, dev, auth).ok, "unknown tlv signed accepted");
    tmp[sig_start - 1] ^= 1u;
    expect_err(verify(tmp, slim, flags, dev, auth),
               F_OtaPolicyError_BadSignature, "unknown tlv covered by signature");

    int dup = 0;
    append_meta(tmp, &dup, dev.hw_id, 5u, 4u, fw, 24);
    sig_header(tmp, dup, key_id, 36);
    memset(tmp + dup + 8, 0x11, 32);
    dup += 40;
    sig_header(tmp, dup, key_id, 36);
    memset(tmp + dup + 8, 0x22, 32);
    dup += 40;
    expect_err(verify(tmp, dup, flags, dev, auth),
               F_OtaPolicyError_DuplicateKind, "duplicate signature");

    int badlen = 0;
    append_meta(tmp, &badlen, dev.hw_id, 5u, 4u, fw, 24);
    sig_header(tmp, badlen, key_id, 35);
    memset(tmp + badlen + 8, 0x33, 35);
    badlen += 4 + 35;
    expect_err(verify(tmp, badlen, flags, dev, auth),
               F_OtaPolicyError_BadSignature, "short signature length");

    badlen = 0;
    append_meta(tmp, &badlen, dev.hw_id, 5u, 4u, fw, 24);
    sig_header(tmp, badlen, key_id, 37);
    memset(tmp + badlen + 8, 0x33, 37);
    badlen += 4 + 37;
    expect_err(verify(tmp, badlen, flags, dev, auth),
               F_OtaPolicyError_BadSignature, "long signature length");

    badlen = 0;
    append_meta(tmp, &badlen, dev.hw_id, 5u, 4u, fw, 24);
    put_tlv_bytes(tmp, &badlen, 5, (const uint8_t *)"short", 5);
    expect_err(verify(tmp, badlen, flags, dev, optional),
               F_OtaPolicyError_BadSignature, "malformed signature rejected");

    F_OtaDevice bad_hw = dev;
    bad_hw.hw_id = 0x01020304u;
    expect_err(verify(unsig, meta_len, flags, bad_hw, auth),
               F_OtaPolicyError_WrongHardware, "policy checked before signature");

    F_OtaDevice old_ver = dev;
    old_ver.current_version = 5u;
    expect_err(verify(p, total, flags, old_ver, auth),
               F_OtaPolicyError_VersionNotNewer, "signed stale version rejected");

    F_OtaDevice bad_flags = dev;
    bad_flags.forbidden_flags = 4u;
    expect_err(verify(p, total, flags, bad_flags, auth),
               F_OtaPolicyError_FlagsRejected, "signed flags rejected");

    uint8_t frame[512];
    F_Result_i32_i32 br = fn_ota_build(1, flags, sl(p, total), sl(frame, sizeof(frame)));
    check_ok(br.ok, "build signed frame");
    F_Result_s_OtaManifest_i32 pr = fn_ota_parse(sl(frame, br.val));
    check_ok(pr.ok, "parse signed frame");
    r = verify(pr.val.payload.data, pr.val.payload.len, pr.val.flags, dev, auth);
    check_ok(r.ok && r.val.version == 5u && r.val.firmware.len == 24 &&
             memcmp(r.val.firmware.data, fw, 24) == 0, "frame to policy verify");

    printf("ota auth host ok checks=%d\n", checks);
    return 0;
}
