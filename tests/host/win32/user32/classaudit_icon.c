/* Production icon parser: rectangular XOR/AND images and complete bounds.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../desktop/legacy_dib_fixtures.h"
#include "../../../../sdk/win32/user32/icons.c"
static DWORD error;
BOOL u32_fail(DWORD e) { error=e; return 0; }
/* USER's private allocator keeps the size in the two DWORDs before the block. */
void *u32_alloc(DWORD n) { DWORD *p=calloc(1,n+8); if (!p) return 0; p[0]=n; return p+2; }
void u32_free(void *v) { if (v) free((DWORD *)v-2); }
static uint8_t *slurp(const char *dir,const char *name,unsigned *n)
{
    char path[512]; snprintf(path,sizeof(path),"%s/%s",dir,name);
    FILE *f=fopen(path,"rb"); assert(f); static uint8_t buf[1<<16];
    *n=(unsigned)fread(buf,1,sizeof(buf),f); fclose(f); return buf;
}
/* XF-2: 32-bit alpha DIBs and PNG images as RT_ICON/RT_CURSOR data. The
 * expected pixels are authored by the fixture generator: alpha below 128 is
 * transparent (pixel 0, mask set), anything else is the opaque colour. */
static void extended(const char *dir)
{
    static uint8_t dib[1<<16],png[1<<16],expect[4096]; unsigned n,m,e;
    memcpy(dib,slurp(dir,"alpha32.dib",&n),n);
    struct icon *i=from_bits(dib,n,0); assert(i);
    memcpy(expect,slurp(dir,"alpha32.exp",&e),e); assert(e==4096);
    for (unsigned p=0;p<1024;p++) {
        uint32_t want=dib_u32(expect+p*4);
        assert(i->pixels[p]==want && i->mask[p]==!want);
    }
    i->id=0;
    /* a 32-bit DIB with all-zero alpha bytes keeps the AND-mask rule */
    for (unsigned k=0;k<1024;k++) dib[40+k*4+3]=0;
    i=from_bits(dib,n,0); assert(i); for (unsigned p=0;p<1024;p++) assert(i->pixels[p]>>24==0xff && !i->mask[p]); i->id=0;
    memcpy(png,slurp(dir,"png32.bin",&m),m);
    memcpy(expect,slurp(dir,"png32.exp",&e),e);
    i=from_bits(png,m,0); assert(i);
    for (unsigned p=0;p<1024;p++) {
        uint32_t want=dib_u32(expect+p*4);
        assert(i->pixels[p]==want && i->mask[p]==!want);
    }
    i->id=0;
    for (unsigned k=0;k+17<m;k+=7) assert(!from_bits(png,k,0));
    /* CUR: four hotspot bytes, then the PNG; the hotspot must lie inside it */
    static uint8_t cur[1<<16]; fixture16(cur,5); fixture16(cur+2,6); memcpy(cur+4,png,m);
    i=from_bits(cur,m+4,1); assert(i && i->hotx==5 && i->hoty==6); i->id=0;
    fixture16(cur,32); assert(!from_bits(cur,m+4,1));
    memset(png+16,0,4); assert(!from_bits(png,m,0)); /* zero width in IHDR */
    puts("PASS XF-2 USER 32-bit alpha DIB, PNG RT_ICON and PNG cursor hotspots");
}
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
int main(int argc,char **argv)
{
    setbuf(stdout,0);
    if (argc>1) { extended(argv[1]); return 0; }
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
