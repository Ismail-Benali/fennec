#include "sha256.h"

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks = 0;

static void check_ok(int cond, const char *name) {
    checks++;
    if (!cond) {
        fprintf(stderr, "sha256 host FAIL: %s\n", name);
        exit(1);
    }
}

static uint32_t rr32(uint32_t x, int n) {
    return (x >> n) | (x << (32 - n));
}

static const uint32_t REF_K[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
    0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
    0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
    0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

typedef struct {
    uint32_t h[8];
    uint64_t len;
    uint8_t buf[64];
    size_t n;
} Ref;

static void ref_init(Ref *c) {
    c->h[0] = 0x6a09e667u;
    c->h[1] = 0xbb67ae85u;
    c->h[2] = 0x3c6ef372u;
    c->h[3] = 0xa54ff53au;
    c->h[4] = 0x510e527fu;
    c->h[5] = 0x9b05688cu;
    c->h[6] = 0x1f83d9abu;
    c->h[7] = 0x5be0cd19u;
    c->len = 0;
    c->n = 0;
}

static void ref_block(Ref *c, const uint8_t *p) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++) {
        w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) |
               ((uint32_t)p[i * 4 + 2] << 8) | (uint32_t)p[i * 4 + 3];
    }
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rr32(w[i - 15], 7) ^ rr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rr32(w[i - 2], 17) ^ rr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = c->h[0], b = c->h[1], d = c->h[3], e = c->h[4];
    uint32_t f = c->h[5], g = c->h[6], h = c->h[7], cc = c->h[2];
    for (int i = 0; i < 64; i++) {
        uint32_t s1 = rr32(e, 6) ^ rr32(e, 11) ^ rr32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = h + s1 + ch + REF_K[i] + w[i];
        uint32_t s0 = rr32(a, 2) ^ rr32(a, 13) ^ rr32(a, 22);
        uint32_t maj = (a & b) ^ (a & cc) ^ (b & cc);
        uint32_t t2 = s0 + maj;
        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = cc;
        cc = b;
        b = a;
        a = t1 + t2;
    }
    c->h[0] += a;
    c->h[1] += b;
    c->h[2] += cc;
    c->h[3] += d;
    c->h[4] += e;
    c->h[5] += f;
    c->h[6] += g;
    c->h[7] += h;
}

static void ref_update(Ref *c, const uint8_t *data, size_t len) {
    c->len += (uint64_t)len;
    while (len > 0) {
        size_t take = 64 - c->n;
        if (take > len) take = len;
        memcpy(c->buf + c->n, data, take);
        c->n += take;
        data += take;
        len -= take;
        if (c->n == 64) {
            ref_block(c, c->buf);
            c->n = 0;
        }
    }
}

static void ref_final(Ref *c, uint8_t out[32]) {
    uint64_t bits = c->len * 8u;
    uint8_t pad[128];
    memset(pad, 0, sizeof(pad));
    pad[0] = 0x80;
    size_t padlen = (c->n < 56) ? (56 - c->n) : (120 - c->n);
    uint8_t lenb[8];
    for (int i = 0; i < 8; i++) lenb[7 - i] = (uint8_t)(bits >> (8 * i));
    ref_update(c, pad, padlen);
    ref_update(c, lenb, 8);
    for (int i = 0; i < 8; i++) {
        out[i * 4] = (uint8_t)(c->h[i] >> 24);
        out[i * 4 + 1] = (uint8_t)(c->h[i] >> 16);
        out[i * 4 + 2] = (uint8_t)(c->h[i] >> 8);
        out[i * 4 + 3] = (uint8_t)(c->h[i]);
    }
}

static void ref_sha256(const uint8_t *data, size_t len, uint8_t out[32]) {
    Ref c;
    ref_init(&c);
    ref_update(&c, data, len);
    ref_final(&c, out);
}

static void ref_hmac(const uint8_t *key, size_t klen, const uint8_t *data,
                     size_t dlen, uint8_t out[32]) {
    uint8_t k[64];
    memset(k, 0, sizeof(k));
    if (klen > 64) {
        ref_sha256(key, klen, k);
    } else {
        memcpy(k, key, klen);
    }
    uint8_t ipad[64], opad[64];
    for (int i = 0; i < 64; i++) {
        ipad[i] = (uint8_t)(k[i] ^ 0x36u);
        opad[i] = (uint8_t)(k[i] ^ 0x5cu);
    }
    Ref c;
    uint8_t inner[32];
    ref_init(&c);
    ref_update(&c, ipad, 64);
    ref_update(&c, data, dlen);
    ref_final(&c, inner);
    ref_init(&c);
    ref_update(&c, opad, 64);
    ref_update(&c, inner, 32);
    ref_final(&c, out);
}

static void hex_to_bytes(const char *hex, uint8_t *out, size_t n) {
    for (size_t i = 0; i < n; i++) {
        unsigned v = 0;
        for (int j = 0; j < 2; j++) {
            char ch = hex[i * 2 + (size_t)j];
            v <<= 4;
            if (ch >= '0' && ch <= '9') v |= (unsigned)(ch - '0');
            else if (ch >= 'a' && ch <= 'f') v |= (unsigned)(ch - 'a' + 10);
            else if (ch >= 'A' && ch <= 'F') v |= (unsigned)(ch - 'A' + 10);
        }
        out[i] = (uint8_t)v;
    }
}

static F_slice sl(const uint8_t *data, size_t len) {
    F_slice s;
    s.data = (void *)data;
    s.len = (int32_t)len;
    return s;
}

static int digest_eq(const uint8_t got[32], const char *hex) {
    uint8_t want[32];
    hex_to_bytes(hex, want, 32);
    return memcmp(got, want, 32) == 0;
}

static uint32_t rng_state = 0x12345678u;
static uint32_t next_u32(void) {
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

int main(void) {
    uint8_t out[32];
    uint8_t got[32];

    static const char *sha_vec_hex[] = {
        "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"
    };
    static const char *sha_vec_msg[] = {
        "",
        "abc",
        "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"
    };
    for (int i = 0; i < 3; i++) {
        size_t n = strlen(sha_vec_msg[i]);
        F_Result_i32_i32 r = fn_sha256(sl((const uint8_t *)sha_vec_msg[i], n), sl(out, 32));
        check_ok(r.ok && r.val == 32, "sha vector result");
        check_ok(digest_eq(out, sha_vec_hex[i]), "sha vector digest");
    }

    for (int i = 0; i < 400; i++) {
        size_t n = (size_t)((i * 37) % 301);
        uint8_t msg[301];
        for (size_t j = 0; j < n; j++) msg[j] = (uint8_t)next_u32();
        ref_sha256(msg, n, out);
        uint8_t lib[32];
        F_Result_i32_i32 r = fn_sha256(sl(msg, n), sl(lib, 32));
        check_ok(r.ok && memcmp(out, lib, 32) == 0, "sha one-shot reference");
    }

    for (int len = 0; len <= 130; len++) {
        uint8_t msg[131];
        for (int j = 0; j < len; j++) msg[j] = (uint8_t)(j * 29 + 7);
        uint8_t one[32];
        F_Result_i32_i32 r = fn_sha256(sl(msg, (size_t)len), sl(one, 32));
        check_ok(r.ok, "sha one-shot");
        ref_sha256(msg, (size_t)len, out);
        check_ok(memcmp(one, out, 32) == 0, "sha one-shot ref");
        for (int split = 0; split <= len; split += (len > 90 ? 7 : 1)) {
            F_Sha256 ctx = fn_sha256_new();
            fn_sha256_update(&ctx, sl(msg, (size_t)split));
            fn_sha256_update(&ctx, sl(msg + split, (size_t)(len - split)));
            uint8_t inc[32];
            r = fn_sha256_final(&ctx, sl(inc, 32));
            check_ok(r.ok, "sha split final");
            check_ok(memcmp(inc, one, 32) == 0, "sha split equals one-shot");
        }
    }

    {
        F_Sha256 ctx = fn_sha256_new();
        uint8_t chunk[1000];
        memset(chunk, 'a', sizeof(chunk));
        for (int i = 0; i < 1000; i++) fn_sha256_update(&ctx, sl(chunk, sizeof(chunk)));
        F_Result_i32_i32 r = fn_sha256_final(&ctx, sl(out, 32));
        check_ok(r.ok, "sha million final");
        check_ok(digest_eq(out, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"),
                 "sha million digest");
    }

    {
        F_Sha256 ctx = fn_sha256_new();
        fn_sha256_update(&ctx, sl((const uint8_t *)"abc", 3));
        F_Result_i32_i32 r = fn_sha256_final(&ctx, sl(out, 31));
        check_ok(!r.ok && r.err == F_HashError_NoSpace, "sha short out rejects");
        r = fn_sha256_final(&ctx, sl(out, 32));
        check_ok(r.ok && r.val == 32, "sha retry after short out");
        check_ok(digest_eq(out, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"),
                 "sha retry digest");
        r = fn_sha256_final(&ctx, sl(out, 32));
        check_ok(!r.ok && r.err == F_HashError_BadState, "sha double final rejects");
    }

    static const char *hmac_vec_key[] = {
        "0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b",
        "4a656665",
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
    };
    static const char *hmac_vec_data[] = {
        "4869205468657265",
        "7768617420646f2079612077616e7420666f72206e6f7468696e673f",
        "dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd"
    };
    static const char *hmac_vec_hex[] = {
        "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7",
        "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843",
        "773ea91e36800e46854db8ebd09181a72959098b3ef8c122d9635514ced565fe"
    };
    for (int i = 0; i < 3; i++) {
        size_t kl = strlen(hmac_vec_key[i]) / 2;
        size_t dl = strlen(hmac_vec_data[i]) / 2;
        uint8_t key[64], data[64];
        hex_to_bytes(hmac_vec_key[i], key, kl);
        hex_to_bytes(hmac_vec_data[i], data, dl);
        F_Result_i32_i32 r = fn_hmac_sha256(sl(key, kl), sl(data, dl), sl(out, 32));
        check_ok(r.ok && r.val == 32, "hmac vector result");
        check_ok(digest_eq(out, hmac_vec_hex[i]), "hmac vector digest");
        check_ok(fn_hmac_sha256_verify(sl(key, kl), sl(data, dl), sl(out, 32)) == 1,
                 "hmac verify accepts");
        out[0] ^= 1;
        check_ok(fn_hmac_sha256_verify(sl(key, kl), sl(data, dl), sl(out, 32)) == 0,
                 "hmac verify rejects tag");
        out[0] ^= 1;
        key[0] ^= 1;
        check_ok(fn_hmac_sha256_verify(sl(key, kl), sl(data, dl), sl(out, 32)) == 0,
                 "hmac verify rejects key");
    }

    {
        uint8_t key[131];
        const char *msg = "Test Using Larger Than Block-Size Key - Hash Key First";
        memset(key, 0xaa, sizeof(key));
        F_Result_i32_i32 r = fn_hmac_sha256(sl(key, 131),
                                            sl((const uint8_t *)msg, strlen(msg)),
                                            sl(out, 32));
        check_ok(r.ok, "hmac long key result");
        check_ok(digest_eq(out, "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54"),
                 "hmac long key digest");
    }

    for (int ki = 0; ki < 7; ki++) {
        static const size_t klens[7] = {0, 1, 20, 63, 64, 65, 131};
        static const size_t dlens[7] = {0, 1, 55, 56, 64, 100, 257};
        for (int di = 0; di < 7; di++) {
            uint8_t key[131], data[257];
            size_t kl = klens[ki], dl = dlens[di];
            for (size_t i = 0; i < kl; i++) key[i] = (uint8_t)next_u32();
            for (size_t i = 0; i < dl; i++) data[i] = (uint8_t)next_u32();
            ref_hmac(key, kl, data, dl, out);
            F_Result_i32_i32 r = fn_hmac_sha256(sl(key, kl), sl(data, dl), sl(got, 32));
            check_ok(r.ok && memcmp(out, got, 32) == 0, "hmac reference");
            for (size_t split = 0; split <= dl; split += (dl > 80 ? 19 : 1)) {
                F_HmacSha256 ctx = fn_hmac_sha256_new(sl(key, kl));
                fn_hmac_sha256_update(&ctx, sl(data, split));
                fn_hmac_sha256_update(&ctx, sl(data + split, dl - split));
                F_Result_i32_i32 rr = fn_hmac_sha256_final(&ctx, sl(got, 32));
                check_ok(rr.ok && memcmp(out, got, 32) == 0, "hmac split equals one-shot");
            }
            check_ok(fn_hmac_sha256_verify(sl(key, kl), sl(data, dl), sl(out, 32)) == 1,
                     "hmac reference verify");
            check_ok(fn_sha256_ct_equal(sl(out, 32), sl(out, 31)) == 0,
                     "ct equal rejects length");
            if (dl > 0) {
                data[0] ^= 1;
                check_ok(fn_hmac_sha256_verify(sl(key, kl), sl(data, dl), sl(out, 32)) == 0,
                         "hmac reference tamper rejects");
            }
        }
    }

    {
        F_HmacSha256 h = fn_hmac_sha256_new(sl((const uint8_t *)"key", 3));
        fn_hmac_sha256_update(&h, sl((const uint8_t *)"data", 4));
        F_Result_i32_i32 r = fn_hmac_sha256_final(&h, sl(out, 31));
        check_ok(!r.ok && r.err == F_HashError_NoSpace, "hmac short out rejects");
    }

    printf("sha256 host ok checks=%d\n", checks);
    return 0;
}
