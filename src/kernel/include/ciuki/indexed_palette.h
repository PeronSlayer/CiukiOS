/* RGB332 desktop palette: B/G/R/0, six-bit DAC after VBE 02h.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_INDEXED_PALETTE_H
#define CIUKI_INDEXED_PALETTE_H
#include <stdint.h>
static inline void ciuki_indexed_palette(uint8_t table[1024])
{
    for (unsigned i=0;i<256;i++) {
        table[i*4]=(i&3)*21;
        table[i*4+1]=((i>>2)&7)*9;
        table[i*4+2]=(i>>5)*9;
        table[i*4+3]=0;
    }
}
#endif
