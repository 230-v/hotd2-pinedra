/* the NAOMI M2 ROM board's 315-5881 (naomi_cipher.c) and what it reads (naomi_rom.c) */
#ifndef NAOMI_CIPHER_H
#define NAOMI_CIPHER_H
#include <stdint.h>
uint16_t cryptoDecrypt(void);
void cyptoSetKey(uint32_t privKey);
void cyptoSetLowAddr(uint16_t val);
void cyptoSetHighAddr(uint16_t val);
void cyptoSetSubkey(uint16_t subKey);
uint16_t naomi_cipher_word(uint32_t word_address);
#endif
