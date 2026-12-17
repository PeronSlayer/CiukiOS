/* SPDX-License-Identifier: MIT -- ATA high-byte-first IDENTIFY words. */
#ifndef CIUKI_ATA_IDENTITY_H
#define CIUKI_ATA_IDENTITY_H
#include <stddef.h>
#include <stdint.h>
static inline void ata_identity_decode(char *out, const uint8_t *id, unsigned word, size_t width)
{
    for (size_t i = 0; i < width; i++) out[i] = (char)id[2 * word + (i ^ 1u)];
    out[width] = 0;
    size_t n = 0;
    while (n < width && out[n]) n++;
    while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
}
#endif
