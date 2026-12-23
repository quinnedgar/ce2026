/*
ML-KEM assembly function prototypes
*/
#ifndef ASM_H
#define ASM_H

#include <stddef.h>
#include <stdint.h>

void ntt_asm(int16_t r[256]);
void invntt_asm(int16_t r[256]);

#endif