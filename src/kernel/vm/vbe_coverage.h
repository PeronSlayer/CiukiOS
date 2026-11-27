/* Exact 800x600 -> 640x480 RGB coverage; no floating point or pixel divides.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_VBE_COVERAGE_H
#define CIUKI_VBE_COVERAGE_H
#include <stdint.h>

static inline uint32_t vbe_coverage_color(const uint8_t *src, unsigned bpp,
                                          uint8_t mask, const uint32_t lut[256])
{
    if (bpp==1) return lut[*src&mask];
    unsigned c=src[0]|((unsigned)src[1]<<8), r=c>>11, g=(c>>5)&63, b=c&31;
    return (((r<<3)|(r>>2))<<16)|(((g<<2)|(g>>4))<<8)|(b<<3)|(b>>2);
}

static inline void vbe_coverage_row(uint32_t dst[640], const uint8_t *top,
                                    const uint8_t *bottom, unsigned bpp,
                                    uint8_t mask, const uint32_t lut[256], unsigned wy)
{
    /* Five source pixels cover four output pixels. Red and blue occupy
     * separate 16-bit lanes: even the final sum is <=255*25=6375 per
     * channel. There is no carry between lanes or 64-bit arithmetic. */
    for (unsigned block=0;block<160;block++,top+=5*bpp,bottom+=5*bpp) {
        uint32_t rb[5], green[5];
        for (unsigned i=0;i<5;i++) {
            uint32_t a=vbe_coverage_color(top+i*bpp,bpp,mask,lut);
            uint32_t b=vbe_coverage_color(bottom+i*bpp,bpp,mask,lut);
            rb[i]=(a&0xFF00FFu)*wy+(b&0xFF00FFu)*(5-wy);
            green[i]=((a>>8)&255u)*wy+((b>>8)&255u)*(5-wy);
        }
        for (unsigned i=0;i<4;i++) {
            unsigned wx=4-i;
            uint32_t sum=rb[i]*wx+rb[i+1]*(5-wx);
            unsigned r=((sum>>16)+12)/25, b=((sum&65535u)+12)/25;
            unsigned g=(green[i]*wx+green[i+1]*(5-wx)+12)/25;
            dst[block*4+i]=(r<<16)|(g<<8)|b;
        }
    }
}
#endif
