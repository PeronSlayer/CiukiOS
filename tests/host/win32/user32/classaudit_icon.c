/* Production icon parser: rectangular XOR/AND images and complete bounds.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <assert.h>
#include <stdio.h>
#include "../../desktop/legacy_dib_fixtures.h"
#include "../../../../sdk/win32/user32/icons.c"
static DWORD error;
BOOL u32_fail(DWORD e) { error=e; return 0; }
static void legacy_icons(void)
{
    struct legacy_fixture f=legacy_fixture(0);
    fixture16(f.data+6,4); /* doubled rectangular height */
    f.data[f.bytes+4]=0x40; /* top-middle: AND=1 with a green XOR */
    struct icon *i=from_bits(f.data,f.bytes+8,0);
    assert(i && i->pixels[0]==0xffff0000u && i->pixels[31*32]==0xff0000ffu);
    assert(i->mask[20] && i->pixels[20]==0xff00ff00u);
    i->id=0;
    for (unsigned n=0;n<f.bytes+8;n++) assert(!from_bits(f.data,n,0));
    uint8_t cursor[100]={0}; fixture16(cursor,2); fixture16(cursor+2,1);
    memcpy(cursor+4,f.data,f.bytes+8);
    i=from_bits(cursor,f.bytes+12,1); assert(i && i->hotx==21 && i->hoty==16); i->id=0;
    fixture16(cursor,3); assert(!from_bits(cursor,f.bytes+12,1));
    fixture16(cursor,2); fixture16(cursor+2,2); assert(!from_bits(cursor,f.bytes+12,1));
    for (unsigned h=0;h<4;h++) for (unsigned depth=16;depth<=32;depth+=16) {
        unsigned header=(unsigned[]){52,56,108,124}[h], pitch=depth==16 ? 8 : 12;
        uint8_t b[180]={0}; fixture32(b,header); fixture32(b+4,3); fixture32(b+8,4);
        fixture16(b+12,1); fixture16(b+14,depth); fixture32(b+16,3);
        fixture32(b+40,depth==16 ? 0xf800 : 0xff); /* 32-bit swapped channels */
        fixture32(b+44,depth==16 ? 0x7e0 : 0xff00); fixture32(b+48,depth==16 ? 31 : 0xff0000);
        for (unsigned y=0;y<2;y++) for (unsigned x=0;x<3;x++) {
            unsigned v=depth==16 ? (y ? 0x7e0 : 0xf800) : (y ? 0xff00 : 0xff);
            if (depth==16) fixture16(b+header+y*pitch+x*2,v);
            else fixture32(b+header+y*pitch+x*4,v);
        }
        unsigned n=header+pitch*2+8;
        b[header+pitch*2]=0x80;
        i=from_bits(b,n,0); assert(i && i->pixels[0]==0xff00ff00u &&
            i->pixels[31*32]==0xffff0000u && i->mask[31*32]); i->id=0;
        for (unsigned k=0;k<n;k++) assert(!from_bits(b,k,0));
        fixture32(b+44,dib_u32(b+40)); assert(!from_bits(b,n,0));
    }
    puts("PASS fx-os-dib CORE icon triples, extended 52/56/V4/V5 16/32-bit masks, XOR under AND, hotspots and every truncation");
}
int main(void)
{
    setbuf(stdout,0);
    uint8_t image[456]={0}; /* 16x8, 24 bpp: 40 + 48*8 + 4*8 */
    w32_put32(image,40); w32_put32(image+4,16); w32_put32(image+8,16);
    image[12]=1; image[14]=24;
    for (unsigned y=0;y<8;y++) for (unsigned x=0;x<16;x++) {
        image[40+y*48+x*3+(y==7 ? 1 : 2)]=255;
    }
    image[40+48*8]=0x80; /* bottom-left AND bit */
    struct icon *i=from_bits(image,sizeof(image),0);
    assert(i && !error && i->pixels[0]==0xff00ff00u);
    assert(i->pixels[31*32+31]==0xffff0000u && i->mask[31*32]);
    for (unsigned n=0;n<sizeof(image);n++) assert(!from_bits(image,n,0));
    assert(error==13);
    w32_put32(image+8,15); assert(!from_bits(image,sizeof(image),0));
    w32_put32(image+8,0); assert(!from_bits(image,sizeof(image),0));
    w32_put32(image+8,514); assert(!from_bits(image,sizeof(image),0));
    legacy_icons();
    puts("PASS rectangular ICO: independent axes, XOR/AND resampling, every truncation and height bounds");
    return 0;
}
