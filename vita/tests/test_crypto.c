/* Known-answer tests from RFC 8439, FIPS 180-2, RFC 4231 and RFC 5869. Build: see vita/tests/run.sh */
#include "../src/core/crypto.h"
#include <stdio.h>
#include <string.h>

static int failures;
static void hex(const char *h, uint8_t *out, size_t n) { for (size_t i = 0; i < n; i++) sscanf(h + 2 * i, "%2hhx", &out[i]); }
static void check(const char *name, const uint8_t *got, const char *want_hex, size_t n) {
    uint8_t w[256]; hex(want_hex, w, n);
    if (memcmp(got, w, n)) { failures++; printf("FAIL %s\n", name); } else printf("ok   %s\n", name);
}

int main(void) {
    uint8_t out[256];
    dgr_sha256((const uint8_t *)"abc", 3, out);
    check("sha256 abc", out, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", 32);
    const char *two = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    dgr_sha256((const uint8_t *)two, strlen(two), out);
    check("sha256 two blocks", out, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1", 32);
    dgr_hmac_sha256((const uint8_t *)"Jefe", 4, (const uint8_t *)"what do ya want for nothing?", 28, out);
    check("hmac rfc4231 #2", out, "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843", 32);

    /* RFC 5869 case 1 uses a 22 byte IKM; our API takes 32 bytes, so check HKDF via HMAC steps on case 1 data. */
    uint8_t ikm[22], salt[13], prk[32], info[11], t1[32];
    memset(ikm, 0x0b, 22); hex("000102030405060708090a0b0c", salt, 13); hex("f0f1f2f3f4f5f6f7f8f9", info, 10); info[10] = 1;
    dgr_hmac_sha256(salt, 13, ikm, 22, prk);
    check("hkdf rfc5869 prk", prk, "077709362c2e32df0ddc3f0dc47bba6390b6c73bb50f9c3122ec844ad7c2b3e5", 32);
    dgr_hmac_sha256(prk, 32, info, 11, t1);
    check("hkdf rfc5869 okm", t1, "3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf", 32);

    uint8_t key[32], nonce[12], aad[12], tag[16], back[114];
    const char *plain = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
    hex("808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f", key, 32);
    hex("070000004041424344454647", nonce, 12); hex("50515253c0c1c2c3c4c5c6c7", aad, 12);
    dgr_aead_seal(key, nonce, aad, 12, (const uint8_t *)plain, 114, out, tag);
    check("chacha20-poly1305 ciphertext", out,
          "d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d63dbea45e8ca9671282fafb69da92728b1a71de0a9e060b2905d6a5b67ecd3b3692ddbd7f2d778b8c9803aee328091b58fab324e4fad675945585808b4831d7bc3ff4def08e4b7a9de576d26586cec64b6116", 114);
    check("chacha20-poly1305 tag", tag, "1ae10b594f09e26a7e902ecbd0600691", 16);
    int ok = dgr_aead_open(key, nonce, aad, 12, out, 114, tag, back) == 0 && memcmp(back, plain, 114) == 0;
    printf("%s open\n", ok ? "ok  " : "FAIL"); failures += !ok;
    out[5] ^= 1;
    ok = dgr_aead_open(key, nonce, aad, 12, out, 114, tag, back) != 0;
    printf("%s tamper rejected\n", ok ? "ok  " : "FAIL"); failures += !ok;
    /* Poly1305 edge: empty aad and ciphertext */
    dgr_aead_seal(key, nonce, NULL, 0, NULL, 0, out, tag);
    ok = dgr_aead_open(key, nonce, NULL, 0, out, 0, tag, back) == 0;
    printf("%s empty message\n", ok ? "ok  " : "FAIL"); failures += !ok;
    printf(failures ? "%d FAILED\n" : "all crypto tests passed\n", failures);
    return failures != 0;
}
