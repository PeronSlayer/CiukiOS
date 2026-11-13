/* Indexed desktop conversion and write boundaries, production engines.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/swdib.h>
#include <ciuki/indexed_palette.h>
#include "../../src/kernel/vm/vga_presenter.h"
int main(void)
{
    setvbuf(stdout,NULL,_IOLBF,0);
    uint8_t palette[1024];ciuki_indexed_palette(palette);
    assert(!palette[0] && !palette[1] && !palette[2]);
    assert(palette[0xe0*4+2]==63 && !palette[0xe0*4] && !palette[0xe0*4+1]);
    assert(palette[0x1c*4+1]==63 && palette[3*4]==63);
    for (unsigned i=0;i<256;i++) assert(palette[i*4]<=63 && palette[i*4+1]<=63 && palette[i*4+2]<=63 && !palette[i*4+3]);
    uint32_t rgb[]={0xff0000,0x00ff00,0x0000ff};
    uint8_t frame[7];memset(frame,0xa5,sizeof(frame));
    struct fb_device d={.mapped=frame+1,.width=3,.height=1,.pitch=5,.size=5,.bpp=8,
        .red_size=3,.red_pos=5,.green_size=3,.green_pos=2,.blue_size=2};
    struct swdib_target target={.device=d,.identity=&d};
    assert(!swdib_target_valid(&target));
    assert(swdib_pack(&d,rgb[0])==0xe0 && swdib_pack(&d,rgb[1])==0x1c && swdib_pack(&d,rgb[2])==3);
    struct fb_surface surface={rgb,3,1,12,12};
    struct fb_rect r={0,0,3,1};
    swdib_present(&d,&surface,&r,&r);
    assert(frame[1]==0xe0 && frame[2]==0x1c && frame[3]==3);
    assert(frame[0]==0xa5 && frame[4]==0xa5 && frame[5]==0xa5 && frame[6]==0xa5);
    swdib_fill(&d,&r,255);assert(frame[1]==255 && frame[3]==255 && frame[4]==0xa5);
    const uint8_t native[]={0xe0,0x1c,3};swdib_write(&d,&r,&r,native,3);
    assert(!memcmp(frame+1,native,3) && frame[4]==0xa5);
    cvp_format fmt={.width=6,.height=1,.pitch=8,.bytes=1,.red_size=3,.red_pos=5,
        .green_size=3,.green_pos=2,.blue_size=2};
    struct ciuki_present_surface source={.width=3,.height=1,.pitch=12,.size=12,.format=CIUKI_PRESENT_XRGB8888};
    struct cvp_surface_lut lut;
    assert(cvp_surface_lut_init(&lut,&source,NULL,NULL,&fmt)==CVP_OK);
    uint8_t result[8],reference[8];memset(result,0xa5,8);memset(reference,0xa5,8);
    assert(cvp_surface_convert(&lut,(const uint8_t *)rgb,1,0,3,result,3)==CVP_OK);
    assert(!memcmp(result,native,3) && result[3]==0xa5);
    assert(cvp_surface_convert(&lut,(const uint8_t *)rgb,2,0,6,result,6)==CVP_OK);
    assert(cvp_surface_row(&source,(const uint8_t *)rgb,NULL,NULL,&fmt,2,0,6,reference,6)==CVP_OK);
    assert(!memcmp(result,reference,8));
    for (unsigned i=0;i<6;i++) assert(result[i]==native[i/2]);
    assert(result[6]==0xa5 && result[7]==0xa5);
    puts("PASS indexed desktop: RGB332 palette, XRGB quantization, guarded one-byte upload/fill/write, Win32/DOS reference and LUT scaled conversion");
    return 0;
}
