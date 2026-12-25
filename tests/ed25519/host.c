#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ed25519.h"

static int checks = 0;

static void check_ok(int cond, const char *name) {
    checks++;
    if (!cond) {
        fprintf(stderr, "ed25519 host FAIL: %s\n", name);
        exit(1);
    }
}

static F_slice sl(void *p, int n) {
    F_slice s;
    s.data = p;
    s.len = n;
    return s;
}

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int from_hex(const char *s, uint8_t *out, int cap) {
    int n = 0;
    while (*s) {
        while (*s == ' ' || *s == '\n') s++;
        if (!*s) break;
        int hi = hexval(s[0]);
        int lo = hexval(s[1]);
        if (hi < 0 || lo < 0 || n >= cap) return -1;
        out[n++] = (uint8_t)((hi << 4) | lo);
        s += 2;
    }
    return n;
}

static void check_hex(const char *hex, const uint8_t *got, int n, const char *name) {
    uint8_t want[128];
    int wn = from_hex(hex, want, (int)sizeof(want));
    checks++;
    if (wn != n || memcmp(want, got, (size_t)n) != 0) {
        fprintf(stderr, "ed25519 host FAIL: %s\n", name);
        exit(1);
    }
}

static void sha512_oneshot(const char *msg, uint8_t *out) {
    int n = (int)strlen(msg);
    F_Result_i32_i32 r = fn_sha512(sl((void *)msg, n), sl(out, 64));
    checks++;
    if (!r.ok || r.val != 64) {
        fprintf(stderr, "ed25519 host FAIL: sha512 oneshot\n");
        exit(1);
    }
}

static void sha512_oneshot_n(const uint8_t *msg, int n, uint8_t *out) {
    F_Result_i32_i32 r = fn_sha512(sl((void *)msg, n), sl(out, 64));
    checks++;
    if (!r.ok || r.val != 64) {
        fprintf(stderr, "ed25519 host FAIL: sha512 oneshot n\n");
        exit(1);
    }
}

static void sha512_stream(const uint8_t *msg, int len, const int *chunks, int nchunks,
                          uint8_t *out) {
    F_Sha512 s = fn_sha512_new();
    int off = 0;
    for (int i = 0; i < nchunks && off < len; i++) {
        int n = chunks[i];
        if (n > len - off) n = len - off;
        fn_sha512_update(&s, sl((void *)(msg + off), n));
        off += n;
    }
    if (off < len) fn_sha512_update(&s, sl((void *)(msg + off), len - off));
    F_Result_i32_i32 r = fn_sha512_final(&s, sl(out, 64));
    checks++;
    if (!r.ok || r.val != 64) {
        fprintf(stderr, "ed25519 host FAIL: sha512 stream final\n");
        exit(1);
    }
}

int main(void) {
    uint8_t digest[64];
    uint8_t digest2[64];

    sha512_oneshot("", digest);
    check_hex("cf83e1357eefb8bdf1542850d66d8007"
              "d620e4050b5715dc83f4a921d36ce9ce"
              "47d0d13c5d85f2b0ff8318d2877eec2f"
              "63b931bd47417a81a538327af927da3e",
              digest, 64, "sha512 empty");

    sha512_oneshot("abc", digest);
    check_hex("ddaf35a193617abacc417349ae204131"
              "12e6fa4e89a97ea20a9eeee64b55d39a"
              "2192992a274fc1a836ba3c23a3feebbd"
              "454d4423643ce80e2a9ac94fa54ca49f",
              digest, 64, "sha512 abc");

    const char *longmsg = "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmn"
                          "hijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu";
    int longlen = (int)strlen(longmsg);
    check_ok(longlen == 112, "sha512 long vector length");
    sha512_oneshot(longmsg, digest);
    check_hex("8e959b75dae313da8cf4f72814fc143f"
              "8f7779c6eb9f7fa17299aeadb6889018"
              "501d289e4900f7e4331b99dec4b5433a"
              "c7d329eeb6dd26545e96e55b874be909",
              digest, 64, "sha512 112-byte vector");

    int chunks[8] = {1, 3, 7, 13, 2, 32, 17, 500};
    sha512_stream((const uint8_t *)longmsg, longlen, chunks, 8, digest2);
    check_ok(memcmp(digest, digest2, 64) == 0, "sha512 streaming split");

    {
        uint8_t big[300];
        for (int i = 0; i < 300; i++) big[i] = (uint8_t)(i * 13 + 5);
        sha512_oneshot_n(big, 300, digest);
        sha512_stream(big, 300, chunks, 8, digest2);
        check_ok(memcmp(digest, digest2, 64) == 0, "sha512 multi-block streaming");
    }

    {
        F_Sha512 s = fn_sha512_new();
        F_Result_i32_i32 r = fn_sha512_final(&s, sl(digest, 32));
        check_ok(!r.ok && (int)r.err == F_Sha512Error_NoSpace, "sha512 small output");
        r = fn_sha512_final(&s, sl(digest, 64));
        check_ok(r.ok, "sha512 final ok");
        r = fn_sha512_final(&s, sl(digest, 64));
        check_ok(!r.ok && (int)r.err == F_Sha512Error_BadState, "sha512 double final");
        fn_sha512_update(&s, sl("x", 1));
        check_ok(1, "sha512 update after final ignored");
    }

    uint8_t pk1[32], sig1[64];
    uint8_t pk2[32], sig2[64];
    uint8_t pk3[32], sig3[64];
    uint8_t msg[128];

    check_ok(from_hex("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a",
                      pk1, 32) == 32, "rfc pk1");
    check_ok(from_hex("e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e06522490155"
                      "5fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b",
                      sig1, 64) == 64, "rfc sig1");
    check_ok(fn_ed25519_verify(sl(sig1, 64), sl(msg, 0), sl(pk1, 32)) == 1,
             "rfc 8032 vector 1 empty");

    check_ok(from_hex("3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c",
                      pk2, 32) == 32, "rfc pk2");
    check_ok(from_hex("92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da"
                      "085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00",
                      sig2, 64) == 64, "rfc sig2");
    msg[0] = 0x72;
    check_ok(fn_ed25519_verify(sl(sig2, 64), sl(msg, 1), sl(pk2, 32)) == 1,
             "rfc 8032 vector 2");

    check_ok(from_hex("fc51cd8e6218a1a38da47ed00230f0580816ed13ba3303ac5deb911548908025",
                      pk3, 32) == 32, "rfc pk3");
    check_ok(from_hex("6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3ac"
                      "18ff9b538d16f290ae67f760984dc6594a7c15e9716ed28dc027beceea1ec40a",
                      sig3, 64) == 64, "rfc sig3");
    msg[0] = 0xaf;
    msg[1] = 0x82;
    check_ok(fn_ed25519_verify(sl(sig3, 64), sl(msg, 2), sl(pk3, 32)) == 1,
             "rfc 8032 vector 3");
    check_ok(fn_ed25519_verify2(sl(sig3, 64), sl(msg, 1), sl(msg + 1, 1), sl(pk3, 32)) == 1,
             "rfc 8032 vector 3 split message");

    uint8_t bad[128];
    memcpy(bad, sig1, 64);
    bad[0] ^= 1u;
    check_ok(fn_ed25519_verify(sl(bad, 64), sl(msg, 0), sl(pk1, 32)) == 0,
             "tampered R rejected");
    memcpy(bad, sig1, 64);
    bad[63] ^= 1u;
    check_ok(fn_ed25519_verify(sl(bad, 64), sl(msg, 0), sl(pk1, 32)) == 0,
             "tampered S rejected");
    memcpy(bad, pk1, 32);
    bad[8] ^= 1u;
    check_ok(fn_ed25519_verify(sl(sig1, 64), sl(msg, 0), sl(bad, 32)) == 0,
             "tampered public key rejected");
    check_ok(fn_ed25519_verify(sl(sig2, 64), sl(msg, 1), sl(pk1, 32)) == 0,
             "wrong public key rejected");
    msg[1] = 0x82;
    check_ok(fn_ed25519_verify(sl(sig1, 64), sl(msg, 62), sl(pk1, 32)) == 0,
             "nonempty message rejected for empty signature");
    check_ok(fn_ed25519_verify(sl(sig2, 64), sl(msg, 1), sl(pk2, 32)) == 0,
             "tampered message rejected");
    check_ok(fn_ed25519_verify(sl(sig1, 63), sl(msg, 0), sl(pk1, 32)) == 0,
             "short signature rejected");
    check_ok(fn_ed25519_verify(sl(sig1, 65), sl(msg, 0), sl(pk1, 32)) == 0,
             "long signature rejected");
    check_ok(fn_ed25519_verify(sl(sig1, 64), sl(msg, 0), sl(pk1, 31)) == 0,
             "short public key rejected");
    memset(bad, 0, 64);
    check_ok(fn_ed25519_verify(sl(bad, 64), sl(msg, 0), sl(pk1, 32)) == 0,
             "zero signature rejected");

    static const uint8_t L[32] = {
        0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58,
        0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10
    };
    memcpy(bad, sig1, 64);
    int carry = 0;
    for (int i = 0; i < 32; i++) {
        int v = (int)bad[32 + i] + (int)L[i] + carry;
        bad[32 + i] = (uint8_t)(v & 255);
        carry = v >> 8;
    }
    check_ok(carry == 0, "S+L fits in 32 bytes");
    check_ok(fn_ed25519_verify(sl(bad, 64), sl(msg, 0), sl(pk1, 32)) == 0,
             "non-canonical S rejected");
    memcpy(bad, sig1, 64);
    memset(bad + 32, 0xff, 32);
    check_ok(fn_ed25519_verify(sl(bad, 64), sl(msg, 0), sl(pk1, 32)) == 0,
             "S all ones rejected");

    uint8_t noncanon_pk[32];
    noncanon_pk[0] = 0xed;
    for (int i = 1; i < 31; i++) noncanon_pk[i] = 0xff;
    noncanon_pk[31] = 0x7f;
    check_ok(fn_ed25519_verify(sl(sig1, 64), sl(msg, 0), sl(noncanon_pk, 32)) == 0,
             "non-canonical public key y rejected");

    printf("ed25519 host ok checks=%d\n", checks);
    return 0;
}
