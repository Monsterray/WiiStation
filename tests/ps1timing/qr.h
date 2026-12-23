#pragma once
#include <stdint.h>
/* QR code version 7, error level L, byte mode, mask 0: 45x45 modules, up to QR_MAX characters. */
#define QR_SIZE 45
#define QR_MAX 154
void qr_make(const char *text, int len, uint8_t m[QR_SIZE][QR_SIZE]);   /* 1 = dark */
