#include "pair.h"
#include "crypto.h"
#include <string.h>

const char dgr_code_alphabet[33] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";

static char check_symbol(const char *code) {
    uint8_t h[32];
    dgr_hmac_sha256((const uint8_t *)"dgr check", 9, (const uint8_t *)code, DGR_CODE_LEN - 1, h);
    return dgr_code_alphabet[h[0] & 31];
}
void dgr_code_make(const uint8_t random[15], char code[DGR_CODE_LEN + 1]) {
    for (int i = 0; i < DGR_CODE_LEN - 1; i++) code[i] = dgr_code_alphabet[random[i] & 31];
    code[DGR_CODE_LEN - 1] = check_symbol(code);
    code[DGR_CODE_LEN] = 0;
}
int dgr_code_parse(const char *t, char code[DGR_CODE_LEN + 1]) {
    int n = 0;
    for (; *t; t++) {
        char c = *t;
        if (c == '-' || c == ' ' || c == '\n' || c == '\r') continue;
        if (c >= 'a' && c <= 'z') c -= 32;
        if (c == 'O') c = '0';
        if (c == 'I' || c == 'L') c = '1';
        if (n == DGR_CODE_LEN || !strchr(dgr_code_alphabet, c)) return -1;
        code[n++] = c;
    }
    code[n] = 0;
    return n == DGR_CODE_LEN && check_symbol(code) == code[n - 1] ? 0 : -1;
}
void dgr_code_key(const char code[DGR_CODE_LEN + 1], uint8_t key[32]) {
    /* Repeated on purpose: it makes guessing codes slower. */
    dgr_hmac_sha256((const uint8_t *)"dgr pair v1", 11, (const uint8_t *)code, DGR_CODE_LEN, key);
    for (int i = 0; i < 20000; i++) dgr_hmac_sha256(key, 32, (const uint8_t *)code, DGR_CODE_LEN, key);
}
