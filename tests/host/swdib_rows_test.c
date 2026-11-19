/* fx-deskmotion: the WRITE/FILL row replays of swdib_execute against its
 * per-pixel loop (swdib_row_paths=false), on every layout the loop
 * supports at 16 and 32 bpp, aligned and unaligned rows, with and without
 * (overlapping) clips, records partly outside the target or the source.
 * Every byte of the allocation, padding and guards included, must match.
 * Then the replay time of a drag's upload (WRITE rows 800 pixels wide) by
 * both paths: diagnostic only, printed as TIMING lines.
 * SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/swdib.h>
#undef CLOCKS_PER_SEC
#include <time.h>

#define BYTES (64u*1024u)
static uint8_t a[BYTES+64], b[BYTES+64];
static uint8_t payload[256*1024];
static struct ciuki_batch_clip clips[16];
static uint64_t seed=0x9e3779b97f4a7c15ull;
static unsigned rnd(unsigned n) { seed^=seed<<13; seed^=seed>>7; seed^=seed<<17; return n ? (unsigned)(seed%n) : 0; }
static int srnd(int lo, int hi) { return lo+(int)rnd((unsigned)(hi-lo+1)); }
static unsigned checks;

struct layout { unsigned bpp, rs, rp, gs, gp, bs, bp; const char *name; };
static const struct layout layouts[]={
    {32,8,16,8,8,8,0,"xrgb8888"},{32,8,0,8,8,8,16,"xbgr8888"},
    {16,5,11,6,5,5,0,"rgb565"},{16,5,10,5,5,5,0,"xrgb1555"},
};

static void run_one(const struct layout *l, unsigned align)
{
    unsigned bpp=l->bpp/8, width=(unsigned)srnd(1,90), height=(unsigned)srnd(1,40);
    unsigned pitch=width*bpp+(unsigned)rnd(9)*(l->bpp==16 ? 2 : 4)+(align&1u ? 2 : 0);
    if (pitch*height+align>BYTES) { height=(BYTES-align)/pitch; if (!height) return; }
    struct swdib_target t={.identity=a,.rights=3,.kind=CIUKI_TARGET_SCANOUT};
    t.device=(struct fb_device){.width=width,.height=height,.pitch=pitch,.size=pitch*height,.bpp=(uint8_t)l->bpp,
        .red_size=(uint8_t)l->rs,.red_pos=(uint8_t)l->rp,.green_size=(uint8_t)l->gs,.green_pos=(uint8_t)l->gp,
        .blue_size=(uint8_t)l->bs,.blue_pos=(uint8_t)l->bp};
    struct ciuki_batch_record r={.record_bytes=128,.opcode=rnd(2) ? CIUKI_CMD_WRITE : CIUKI_CMD_FILL};
    r.dx=srnd(-20,(int)width+5); r.dy=srnd(-10,(int)height+5);
    r.dw=(uint32_t)srnd(0,(int)width+30); r.dh=(uint32_t)srnd(0,(int)height+12);
    r.clip_count=rnd(3) ? 0 : rnd(5)+1;
    for (unsigned i=0;i<r.clip_count;i++) {
        clips[i]=(struct ciuki_batch_clip){srnd(-8,(int)width),srnd(-8,(int)height),(uint32_t)srnd(0,(int)width+8),(uint32_t)srnd(0,(int)height+8)};
    }
    if (r.opcode==CIUKI_CMD_FILL) r.foreground=(uint32_t)rnd(0x1000000u);
    else if (r.dw && r.dh) {
        r.sw=(uint32_t)srnd(1,(int)r.dw+10); r.sh=(uint32_t)srnd(1,(int)r.dh+6);
        r.sx=srnd(-6,(int)r.sw); r.sy=srnd(-4,(int)r.sh);
        r.stride=r.sw*4+(uint32_t)rnd(5)*4;
        r.data_bytes=(r.sh-1)*r.stride+r.sw*4;
        if (r.data_bytes>sizeof(payload)-4) return;
    }
    for (unsigned i=0;i<sizeof(payload);i++) payload[i]=(uint8_t)rnd(256);
    unsigned data_shift=rnd(4)==0 ? 4 : 0;   /* the payload's own alignment stays dword (record rule) */
    struct swdib_command c={.record=&r,.dst=&t,.clips=r.clip_count ? clips : NULL,.data=r.opcode==CIUKI_CMD_WRITE && r.dw && r.dh ? payload+data_shift : NULL};
    if (swdib_validate(&c)) return;   /* only what the kernel admits */
    for (unsigned i=0;i<sizeof(a);i++) a[i]=b[i]=(uint8_t)(i*131+7);
    t.device.mapped=a+align; swdib_row_paths=false; swdib_execute(&c,NULL,NULL);
    t.device.mapped=b+align; t.identity=b; swdib_row_paths=true; swdib_execute(&c,NULL,NULL);
    if (memcmp(a,b,sizeof(a))) {
        fprintf(stderr,"mismatch %s op=%u dst=%d,%d %ux%u clips=%u src=%d,%d %ux%u stride=%u dev=%ux%u pitch=%u align=%u\n",
            l->name,r.opcode,r.dx,r.dy,r.dw,r.dh,r.clip_count,r.sx,r.sy,r.sw,r.sh,r.stride,width,height,pitch,align);
        abort();
    }
    checks++;
}

static double now_s(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC,&ts); return ts.tv_sec+ts.tv_nsec*1e-9; }
static void timing(void)
{
    /* A T23 drag's uploads: WRITE rows of the 6-pixel shadow ring and the
     * exposure next to an 800x600 window, 1024x768x32 pitch 4096. */
    static uint8_t frame[4096u*768u];
    static uint8_t rows[800u*4u*80u];
    for (unsigned i=0;i<sizeof(rows);i++) rows[i]=(uint8_t)(i*13);
    struct swdib_target t={.identity=frame,.rights=3,.kind=CIUKI_TARGET_SCANOUT};
    t.device=(struct fb_device){.width=1024,.height=768,.pitch=4096,.size=4096u*768u,.mapped=frame,.bpp=32,
        .red_size=8,.red_pos=16,.green_size=8,.green_pos=8,.blue_size=8};
    struct ciuki_batch_record r={.record_bytes=128,.opcode=CIUKI_CMD_WRITE,.dx=100,.dy=100,.dw=800,.dh=80,
        .sw=800,.sh=80,.stride=3200,.data_bytes=79u*3200u+3200u};
    struct swdib_command c={.record=&r,.dst=&t,.data=rows};
    assert(!swdib_validate(&c));
    double per[2];
    for (int path=0;path<2;path++) {
        swdib_row_paths=path;
        double best=1e9;
        for (int k=0;k<7;k++) {
            double s=now_s();
            for (int n=0;n<10;n++) swdib_execute(&c,NULL,NULL);
            double e=(now_s()-s)/(10.0*800*80);
            if (e<best) best=e;
        }
        per[path]=best*1e9;
    }
    swdib_row_paths=true;
    printf("TIMING swdib WRITE 800x80 xrgb8888 per_pixel_loop_ns_px=%.2f rows_ns_px=%.2f ratio=%.1f\n",
           per[0],per[1],per[0]/per[1]);
}

int main(int argc, char **argv)
{
    for (unsigned n=0;n<6000;n++) {
        const struct layout *l=&layouts[n%4];
        run_one(l,(n/4)%4==3 ? 2u : 0u);
    }
    assert(checks>3000);
    printf("PASS fx-deskmotion swdib WRITE/FILL row replays equal the per-pixel loop (%u records, 4 layouts, clips, unaligned rows)\n",checks);
    if (argc<2 || strcmp(argv[1],"--no-timing")) timing();
    swdib_row_paths=true;
    return 0;
}
