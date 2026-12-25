#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ota_ed25519.h"

static int checks = 0;

static void check_ok(int cond, const char *name) {
    checks++;
    if (!cond) {
        fprintf(stderr, "ota ed25519 host FAIL: %s\n", name);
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

static F_Result_s_OtaPolicyInfo_i32 verify(const uint8_t *payload, int len, uint16_t flags,
                                           F_OtaDevice dev, F_OtaEd25519Auth auth) {
    return fn_ota_policy_verify_ed25519(sl((void *)payload, len), flags, dev, auth);
}

static void expect_err(F_Result_s_OtaPolicyInfo_i32 r, int want, const char *name) {
    checks++;
    if (r.ok || (int)r.err != want) {
        fprintf(stderr, "ota ed25519 host FAIL: %s got ok=%d err=%d want=%d\n",
                name, (int)r.ok, (int)r.err, want);
        exit(1);
    }
}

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

static int put_sig_tlv(uint8_t *out, int off, uint32_t key_id) {
    put16(out + off, 5);
    put16(out + off + 2, 68);
    put32(out + off + 4, key_id);
    memcpy(out + off + 8, test_sig, 64);
    return off + 72;
}

int main(void) {
    const uint32_t key_id = 0xa1b2c3d4u;
    const uint16_t flags = 5u;
    F_OtaDevice dev;
    dev.hw_id = 0x11223344u;
    dev.current_version = 3u;
    dev.rollback_floor = 2u;
    dev.required_flags = 1u;
    dev.forbidden_flags = 2u;

    F_OtaEd25519Auth auth;
    auth.key_id = key_id;
    auth.public_key = sl((void *)test_pk, 32);
    auth.required = 1;

    uint8_t payload[512];
    memcpy(payload, test_meta, 52);
    int total = put_sig_tlv(payload, 52, key_id);
    check_ok(total == 124, "fixture length");

    F_Result_s_OtaPolicyInfo_i32 r = verify(payload, total, flags, dev, auth);
    check_ok(r.ok, "signed policy accepted");
    check_ok(r.val.hw_id == dev.hw_id && r.val.version == 5u &&
             r.val.rollback_floor == 4u && r.val.firmware.len == 24 &&
             memcmp(r.val.firmware.data, test_meta + 28, 24) == 0, "signed policy info");
    r = verify(payload, total, flags, dev, auth);
    check_ok(r.ok && r.val.version == 5u, "signed replay stable");

    F_OtaEd25519Auth optional = auth;
    optional.required = 0;
    check_ok(verify(payload, total, flags, dev, optional).ok, "optional signed accepted");
    check_ok(verify(test_meta, 52, flags, dev, optional).ok, "optional unsigned accepted");
    check_ok(verify(test_meta, 52, flags, dev, auth).ok == 0 &&
             (int)verify(test_meta, 52, flags, dev, auth).err ==
                 F_OtaPolicyError_MissingSignature,
             "required unsigned rejected");

    uint8_t mid[256];
    memcpy(mid, test_meta, 16);
    int mlen = put_sig_tlv(mid, 16, key_id);
    memcpy(mid + mlen, test_meta + 16, 36);
    mlen += 36;
    check_ok(verify(mid, mlen, flags, dev, auth).ok, "middle signature accepted");

    uint8_t front[256];
    int flen = put_sig_tlv(front, 0, key_id);
    memcpy(front + flen, test_meta, 52);
    flen += 52;
    check_ok(verify(front, flen, flags, dev, auth).ok, "front signature accepted");

    uint8_t longp[512];
    memcpy(longp, test_meta, 52);
    put16(longp + 52, 99);
    put16(longp + 54, 0);
    int llen = put_sig_tlv(longp, 56, key_id);
    expect_err(verify(longp, llen, flags, dev, auth),
               F_OtaPolicyError_BadSignature, "unknown data breaks signature");

    F_OtaEd25519Auth wrong_id = auth;
    wrong_id.key_id = 0x55667788u;
    expect_err(verify(payload, total, flags, dev, wrong_id),
               F_OtaPolicyError_WrongKey, "wrong key id");

    uint8_t wrong_pk[32];
    memcpy(wrong_pk, test_pk, 32);
    wrong_pk[0] ^= 1u;
    F_OtaEd25519Auth bad_key = auth;
    bad_key.public_key = sl(wrong_pk, 32);
    expect_err(verify(payload, total, flags, dev, bad_key),
               F_OtaPolicyError_BadSignature, "wrong public key");

    F_OtaEd25519Auth short_key = auth;
    short_key.public_key = sl(wrong_pk, 31);
    expect_err(verify(payload, total, flags, dev, short_key),
               F_OtaPolicyError_BadSignature, "short public key");

    uint8_t tmp[512];
    memcpy(tmp, payload, (size_t)total);
    tmp[51] ^= 1u;
    expect_err(verify(tmp, total, flags, dev, auth),
               F_OtaPolicyError_BadSignature, "tampered firmware");

    memcpy(tmp, payload, (size_t)total);
    tmp[12] = 6u;
    expect_err(verify(tmp, total, flags, dev, auth),
               F_OtaPolicyError_BadSignature, "tampered version");
    expect_err(verify(tmp, total, flags, dev, optional),
               F_OtaPolicyError_BadSignature, "optional tampered rejected");

    memcpy(tmp, payload, (size_t)total);
    tmp[60] ^= 1u;
    expect_err(verify(tmp, total, flags, dev, auth),
               F_OtaPolicyError_BadSignature, "tampered signature");

    expect_err(verify(payload, total - 1, flags, dev, auth),
               F_OtaPolicyError_BadTlv, "truncated meta tlv");

    int off = 52;
    put16(tmp + off, 5);
    put16(tmp + off + 2, 67);
    put32(tmp + off + 4, key_id);
    memcpy(tmp + off + 8, test_sig, 63);
    off += 4 + 67;
    expect_err(verify(tmp, off, flags, dev, auth),
               F_OtaPolicyError_BadSignature, "short signature value");

    memcpy(tmp, test_meta, 52);
    off = put_sig_tlv(tmp, 52, key_id);
    off = put_sig_tlv(tmp, off, key_id);
    expect_err(verify(tmp, off, flags, dev, auth),
               F_OtaPolicyError_DuplicateKind, "duplicate signature");

    F_OtaDevice bad_hw = dev;
    bad_hw.hw_id = 0x01020304u;
    expect_err(verify(test_meta, 52, flags, bad_hw, auth),
               F_OtaPolicyError_WrongHardware, "policy checked before signature");

    F_OtaDevice old_ver = dev;
    old_ver.current_version = 5u;
    expect_err(verify(payload, total, flags, old_ver, auth),
               F_OtaPolicyError_VersionNotNewer, "signed stale version rejected");

    F_OtaDevice bad_flags = dev;
    bad_flags.forbidden_flags = 4u;
    expect_err(verify(payload, total, flags, bad_flags, auth),
               F_OtaPolicyError_FlagsRejected, "signed flags rejected");

    uint8_t frame[512];
    F_Result_i32_i32 br = fn_ota_build(1, flags, sl(payload, total), sl(frame, 512));
    check_ok(br.ok, "build signed frame");
    F_Result_s_OtaManifest_i32 pr = fn_ota_parse(sl(frame, br.val));
    check_ok(pr.ok, "parse signed frame");
    r = verify(pr.val.payload.data, pr.val.payload.len, pr.val.flags, dev, auth);
    check_ok(r.ok && r.val.version == 5u && r.val.firmware.len == 24 &&
             memcmp(r.val.firmware.data, test_meta + 28, 24) == 0,
             "frame to ed25519 policy verify");

    printf("ota ed25519 host ok checks=%d\n", checks);
    return 0;
}
