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
/* fx-doswin: the same filter, separable. The weights are integer and the
 * filter is linear, so filtering a source row horizontally once and then
 * blending two filtered rows vertically gives exactly vbe_coverage_row's
 * sums (wy*(a_i*wx+a_i1*(5-wx)) + (5-wy)*(b_i*wx+b_i1*(5-wx))). A source
 * row shared by two output rows (three of every four) is looked up and
 * filtered once: half the palette loads and horizontal products. Lanes stay
 * <= 255*5 after the horizontal pass and <= 255*25 after the vertical one. */
static inline void vbe_coverage_h(uint32_t rb[640], uint16_t green[640], const uint8_t *src,
                                  unsigned bpp, uint8_t mask, const uint32_t lut[256])
{
    for (unsigned block=0;block<160;block++,src+=5*bpp) {
        uint32_t c[5];
        for (unsigned i=0;i<5;i++) c[i]=vbe_coverage_color(src+i*bpp,bpp,mask,lut);
        for (unsigned i=0;i<4;i++) {
            unsigned wx=4-i;
            rb[block*4+i]=(c[i]&0xFF00FFu)*wx+(c[i+1]&0xFF00FFu)*(5-wx);
            green[block*4+i]=(uint16_t)(((c[i]>>8)&255u)*wx+((c[i+1]>>8)&255u)*(5-wx));
        }
    }
}
/* (n+12)/25 for n <= 255*25: (n+12)*5243>>17 is exact for every n+12 in
 * 0..6387 (the host test checks each value) and needs no 64-bit multiply on i686. */
static inline unsigned vbe_coverage_div25(unsigned n) { return ((n+12u)*5243u)>>17; }
static inline void vbe_coverage_v(uint32_t dst[640], const uint32_t *top_rb, const uint16_t *top_g,
                                  const uint32_t *bottom_rb, const uint16_t *bottom_g, unsigned wy)
{
    for (unsigned x=0;x<640;x++) {
        uint32_t sum=top_rb[x]*wy+bottom_rb[x]*(5-wy);
        unsigned g=top_g[x]*wy+bottom_g[x]*(5-wy);
        dst[x]=(vbe_coverage_div25(sum>>16)<<16)|(vbe_coverage_div25(g)<<8)|vbe_coverage_div25(sum&65535u);
    }
}
#endif
