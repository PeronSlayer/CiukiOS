/* fx-gamecursor2: drivers/lease_cursor_core.h, the software lease pointer's
 * pixels (save-under, draw, restore, exclusion test, read patch, colours).
 * fbdev.c's use of it runs in display_present_frames_test.c.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/kernel/drivers/lease_cursor_core.h"

static const struct lcur_format xrgb={4,8,16,8,8,8,0,0}, rgb565={2,5,11,6,5,5,0,0};
static uint32_t seed=0x2468ace1u;
static uint32_t rnd(void) { seed^=seed<<13; seed^=seed>>17; seed^=seed<<5; return seed; }

int main(void)
{
    /* Straight alpha, rounded as compositor.c cursor_draw: (s*a+u*(255-a)+127)/255. */
    assert(lcur_compose(&xrgb,0x00000000u,0x80ff0000u)==0x800000u);
    assert(lcur_compose(&xrgb,0x00ffffffu,0x40000000u)==((((255u*191u+127u)/255u)<<16)|(((255u*191u+127u)/255u)<<8)|((255u*191u+127u)/255u)));
    assert(lcur_compose(&xrgb,0x00123456u,0x00ffffffu)==0x123456u);         /* clear: the screen pixel */
    assert(lcur_compose(&xrgb,0x00123456u,0xff0a0b0cu)==0x0a0b0cu);         /* opaque */
    assert(lcur_compose(&rgb565,0x0000u,0xffffffffu)==0xffffu && lcur_compose(&rgb565,0x1234u,0xff000000u)==0);
    assert(lcur_rgb(&rgb565,0xf800u)==0xff0000u && lcur_rgb(&rgb565,0x07e0u)==0x00ff00u);
    /* Nearest palette entry; ties go to the lower index. */
    uint32_t palette[256];
    for (unsigned i=0;i<256;i++) palette[i]=0x404040u;
    palette[3]=0x000000u; palette[200]=0xf0f0f0u; palette[201]=0xf0f0f0u; palette[9]=0x101010u;
    assert(lcur_nearest(palette,0xffffffu)==200 && lcur_nearest(palette,0x000000u)==3 && lcur_nearest(palette,0x0c0c0cu)==9);
    struct lcur_format indexed={1,3,5,3,2,2,0,palette};
    assert(lcur_pack(&indexed,0xffffffu)==200 && lcur_rgb(&indexed,9)==0x101010u);
    assert(lcur_compose(&indexed,9,0x80000000u)==3);   /* half black over 0x101010 is nearest to black */

    /* Draw and restore on a 40x30 page (pitch padded), clipped at the corner. */
    enum { W=40, H=30, PITCH=W*4+12 };
    static uint8_t page[PITCH*H], original[PITCH*H];
    for (unsigned i=0;i<sizeof(page);i++) page[i]=(uint8_t)rnd();
    memcpy(original,page,sizeof(page));
    struct lcur_page p={page,PITCH,W,H,0,H};
    uint32_t mask[32]={0}, image[32]={0}, argb[32*32];
    for (unsigned y=0;y<32;y++) { mask[y]=0xffff0000u; image[y]=y&1 ? 0xaaaa0000u : 0; }
    lcur_from_mono(mask,image,0xffffffu,0x000000u,argb);
    assert(argb[0]==0xff000000u && argb[32+0]==0xffffffffu && argb[32+1]==0xff000000u && argb[16]==0);
    static struct lcur_saved s;
    lcur_draw(&xrgb,&p,argb,32,32,30,20,7,&s);
    assert(s.drawn && s.cx==30 && s.cy==20 && s.cw==10 && s.ch==10 && s.serial==7);
    for (unsigned y=0;y<H;y++) for (unsigned x=0;x<W;x++) {
        uint32_t got; memcpy(&got,page+y*PITCH+x*4,4);
        uint32_t was; memcpy(&was,original+y*PITCH+x*4,4);
        if (x>=30 && y>=20) {
            uint32_t v=argb[(y-20)*32+(x-30)];
            assert(got==(v>>24 ? v&0xffffffu : was));
        } else assert(got==was);
    }
    for (unsigned y=0;y<H;y++) assert(!memcmp(page+y*PITCH+W*4,original+y*PITCH+W*4,12));   /* padding untouched */
    /* Exclusion: only rectangles that meet the drawn one. */
    assert(lcur_overlaps(&s,0,0,31,21) && lcur_overlaps(&s,39,29,1,1) && !lcur_overlaps(&s,0,0,30,30) &&
           !lcur_overlaps(&s,0,0,40,20) && !lcur_overlaps(&s,40,0,5,30));
    /* A read of rows 18..29 sees the saved pixels, not the pointer. */
    static uint8_t copy[W*4*12];
    for (unsigned y=0;y<12;y++) memcpy(copy+y*W*4,page+(18+y)*PITCH,W*4);
    lcur_patch(&xrgb,&s,copy,W*4,18,12);
    for (unsigned y=0;y<12;y++) assert(!memcmp(copy+y*W*4,original+(18+y)*PITCH,W*4));
    lcur_restore(&xrgb,&p,&s);
    assert(!s.drawn && !memcmp(page,original,sizeof(page)));
    /* Off the page: nothing covered, still current; restore is a no-op. */
    lcur_draw(&xrgb,&p,argb,32,32,-40,5,8,&s);
    assert(s.drawn && !s.cw && !s.ch && !lcur_overlaps(&s,0,0,W,H));
    lcur_restore(&xrgb,&p,&s); assert(!s.drawn && !memcmp(page,original,sizeof(page)));
    /* A view of rows [10,15) only (the engine page window): a shape inside it
     * draws, one outside it does not touch memory. */
    struct lcur_page window={page+10*PITCH,PITCH,W,H,10,5};
    lcur_draw(&xrgb,&window,argb,4,4,2,11,9,&s);
    assert(s.drawn && s.cy==11 && s.ch==4);
    lcur_restore(&xrgb,&window,&s); assert(!memcmp(page,original,sizeof(page)));
    lcur_draw(&xrgb,&window,argb,4,4,2,13,9,&s);   /* rows 13..16: past the view */
    assert(!s.drawn && !memcmp(page,original,sizeof(page)));
    /* 8 bpp indexed: opaque pixels are the nearest entries, translucent blend through the palette. */
    static uint8_t page8[16*16];
    memset(page8,9,sizeof(page8));
    struct lcur_page p8={page8,16,16,16,0,16};
    uint32_t mixed[4]={0xffffffffu,0xff000000u,0x80000000u,0};
    lcur_draw(&indexed,&p8,mixed,4,1,0,0,1,&s);
    assert(page8[0]==200 && page8[1]==3 && page8[2]==3 && page8[3]==9);
    lcur_restore(&indexed,&p8,&s);
    for (unsigned i=0;i<sizeof(page8);i++) assert(page8[i]==9);
    puts("PASS fx-gamecursor2 lease cursor core: straight-alpha blend, nearest palette entry, save-under draw and exact restore, "
         "clipping, exclusion rectangles, read patch, partial row views, indexed pixels");
    return 0;
}
