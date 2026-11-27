/* Authored byte streams and literal pixel oracles, independent of the decoder.
 * SPDX-License-Identifier: MIT */
#ifndef TEST_LEGACY_DIB_FIXTURES_H
#define TEST_LEGACY_DIB_FIXTURES_H
#include <stdint.h>
#include <string.h>
struct legacy_fixture { uint8_t data[1200]; unsigned bytes, offset, width, height; uint32_t rgb[21]; };
static inline void fixture16(uint8_t *p, unsigned v) { p[0]=v; p[1]=v>>8; }
static inline void fixture32(uint8_t *p, uint32_t v) { fixture16(p,v); fixture16(p+2,v>>16); }
static inline struct legacy_fixture legacy_fixture(unsigned kind)
{
    struct legacy_fixture f={0};
    static const uint32_t palette[]={0,0xff0000,0x00ff00,0x0000ff};
    if (kind>=6) {
        f.width=7; f.height=3; f.offset=56; f.bytes=66;
        fixture32(f.data,40); fixture32(f.data+4,7); fixture32(f.data+8,3);
        fixture16(f.data+12,1); fixture16(f.data+14,kind==6 ? 8 : 4);
        fixture32(f.data+16,kind==6 ? 1 : 2); fixture32(f.data+20,10); fixture32(f.data+32,4);
        for (unsigned i=0;i<4;i++) fixture32(f.data+40+i*4,palette[i]);
        const uint8_t stream[]={2,kind==6 ? 1 : 0x11,0,2,2,2,1,kind==6 ? 3 : 0x30,0,1};
        memcpy(f.data+56,stream,sizeof(stream));
        const uint32_t expected[]={0,0,0,0,0x0000ff,0,0, 0,0,0,0,0,0,0, 0xff0000,0xff0000,0,0,0,0,0};
        memcpy(f.rgb,expected,sizeof(expected));
    } else if (kind>=3) {
        unsigned depth=kind==3 ? 1 : kind==4 ? 8 : 24, colors=depth<=8 ? 1u<<depth : 0;
        f.width=3; f.height=2; f.offset=12+colors*3;
        unsigned pitch=depth==24 ? 12 : 4; f.bytes=f.offset+pitch*2;
        fixture32(f.data,12); fixture16(f.data+4,3); fixture16(f.data+6,2);
        fixture16(f.data+8,1); fixture16(f.data+10,depth);
        for (unsigned i=0;i<colors && i<4;i++) {
            f.data[12+i*3]=palette[i]; f.data[13+i*3]=palette[i]>>8; f.data[14+i*3]=palette[i]>>16;
        }
        const uint32_t rgb[]={0xff0000,0x00ff00,0x0000ff,0x0000ff,0x00ff00,0xff0000};
        const uint32_t mono[]={0xff0000,0,0xff0000,0,0xff0000,0};
        memcpy(f.rgb,depth==1 ? mono : rgb,sizeof(rgb));
        if (depth==1) { f.data[f.offset]=0x40; f.data[f.offset+4]=0xa0; }
        else for (unsigned y=0;y<2;y++) for (unsigned x=0;x<3;x++) {
            unsigned at=f.offset+y*pitch+x*(depth/8), v=f.rgb[(1-y)*3+x];
            if (depth==8) f.data[at]=y ? x+1 : 3-x;
            else { f.data[at]=v; f.data[at+1]=v>>8; f.data[at+2]=v>>16; }
        }
    } else if (kind==0) {
        f.width=3; f.height=2; f.offset=60; f.bytes=68;
        fixture32(f.data,12); fixture16(f.data+4,3); fixture16(f.data+6,2);
        fixture16(f.data+8,1); fixture16(f.data+10,4);
        for (unsigned i=0;i<4;i++) {
            f.data[12+i*3]=palette[i]; f.data[13+i*3]=palette[i]>>8; f.data[14+i*3]=palette[i]>>16;
        }
        f.data[60]=0x32; f.data[61]=0x10; f.data[64]=0x12; f.data[65]=0x30;
        const uint32_t expected[]={0xff0000,0x00ff00,0x0000ff,0x0000ff,0x00ff00,0xff0000};
        memcpy(f.rgb,expected,sizeof(expected));
    } else {
        static const uint8_t rle8[]={0,3,1,2,3,0,4,1,0,0,
            0,2,1,0,0,5,3,2,1,2,3,0,0,0,
            2,2,0,2,1,0,0,3,1,3,2,0,0,1};
        static const uint8_t rle4[]={0,5,0x12,0x31,0x20,0,2,0x23,0,0,
            0,2,1,0,5,0x32,0,0,
            2,0x21,0,2,1,0,0,3,0x13,0x20,0,1};
        static const uint32_t expected8[]={0x00ff00,0x00ff00,0,0xff0000,0x0000ff,0x00ff00,0,
            0,0x0000ff,0x00ff00,0xff0000,0x00ff00,0x0000ff,0,
            0xff0000,0x00ff00,0x0000ff,0xff0000,0xff0000,0xff0000,0xff0000};
        static const uint32_t expected4[]={0x00ff00,0xff0000,0,0xff0000,0x0000ff,0x00ff00,0,
            0,0x0000ff,0x00ff00,0x0000ff,0x00ff00,0x0000ff,0,
            0xff0000,0x00ff00,0x0000ff,0xff0000,0x00ff00,0x00ff00,0x0000ff};
        unsigned n=kind==1 ? sizeof(rle8) : sizeof(rle4);
        f.width=7; f.height=3; f.offset=56; f.bytes=56+n;
        fixture32(f.data,40); fixture32(f.data+4,7); fixture32(f.data+8,3);
        fixture16(f.data+12,1); fixture16(f.data+14,kind==1 ? 8 : 4);
        fixture32(f.data+16,kind==1 ? 1 : 2); fixture32(f.data+20,n); fixture32(f.data+32,4);
        for (unsigned i=0;i<4;i++) fixture32(f.data+40+i*4,palette[i]);
        memcpy(f.data+56,kind==1 ? rle8 : rle4,n);
        memcpy(f.rgb,kind==1 ? expected8 : expected4,sizeof(expected8));
    }
    return f;
}
#endif
