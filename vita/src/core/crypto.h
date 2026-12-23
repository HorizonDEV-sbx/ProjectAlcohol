#ifndef DGR_CRYPTO_H
#define DGR_CRYPTO_H
#include <stddef.h>
#include <stdint.h>

/* ChaCha20-Poly1305 (RFC 8439), SHA-256, HMAC-SHA256 and HKDF-SHA256 (RFC 5869). Portable C99. */
void dgr_sha256(const uint8_t *msg, size_t len, uint8_t out[32]);
void dgr_hmac_sha256(const uint8_t *key, size_t key_len, const uint8_t *msg, size_t len, uint8_t out[32]);
/* Derives a 32 byte key, as CryptoKit HKDF<SHA256>.deriveKey(outputByteCount: 32). */
void dgr_hkdf32(const uint8_t ikm[32], const uint8_t *salt, size_t salt_len, const char *info, uint8_t out[32]);
void dgr_aead_seal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *aad, size_t aad_len,
                   const uint8_t *plain, size_t len, uint8_t *cipher, uint8_t tag[16]);
/* Returns 0 and writes plain only if the tag is valid. */
int dgr_aead_open(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *aad, size_t aad_len,
                  const uint8_t *cipher, size_t len, const uint8_t tag[16], uint8_t *plain);
#endif
