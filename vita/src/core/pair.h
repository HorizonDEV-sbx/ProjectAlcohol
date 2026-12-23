#ifndef DGR_PAIR_H
#define DGR_PAIR_H
#include <stdint.h>

/* The pairing code: 15 random symbols (75 bits) and a check symbol. It is typed once; the key comes from it.
   The alphabet has no I, L, O, U, which are easily mistaken. */
#define DGR_CODE_LEN 16
extern const char dgr_code_alphabet[33];

void dgr_code_make(const uint8_t random[15], char code[DGR_CODE_LEN + 1]);
/* Accepts lower case, spaces and dashes. Returns 0 if the code is complete and its check symbol is right. */
int dgr_code_parse(const char *text, char code[DGR_CODE_LEN + 1]);
void dgr_code_key(const char code[DGR_CODE_LEN + 1], uint8_t key[32]);
#endif
