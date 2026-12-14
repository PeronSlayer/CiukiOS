/* Mode service/register-sequence model for the pinned X.Org DDX.
 * The model does not emulate Savage rendering or qualify real hardware.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "src/kernel/drivers/video/s3savage/ddx.h"
#include <ciuki/panel.h>

#define DECLARE_REF(ret, name, args) extern ret reference_##name args
DECLARE_REF(size_t,savage_ddx_context_bytes,(void));
DECLARE_REF(int,savage_ddx_open,(void *,size_t,const struct savage_ddx_config *,const struct savage_ddx_services *,struct savage_ddx **));
DECLARE_REF(int,savage_ddx_screen_init,(struct savage_ddx *,const struct savage_ddx_mode *,unsigned));
DECLARE_REF(int,savage_ddx_switch_mode,(struct savage_ddx *,const struct savage_ddx_mode *,unsigned));
DECLARE_REF(int,savage_ddx_leave_vt,(struct savage_ddx *));
DECLARE_REF(int,savage_ddx_enter_vt,(struct savage_ddx *));
DECLARE_REF(int,savage_ddx_close,(struct savage_ddx *));
DECLARE_REF(int,savage_ddx_fill,(struct savage_ddx *,int,int,int,int,uint32_t,bool));
DECLARE_REF(int,savage_ddx_copy,(struct savage_ddx *,int,int,int,int,int,int,int));
DECLARE_REF(int,savage_ddx_pattern,(struct savage_ddx *,int,int,int,int,uint32_t,uint32_t,uint32_t,int));
DECLARE_REF(int,savage_ddx_mono,(struct savage_ddx *,int,int,int,int,const void *,size_t,unsigned,uint32_t,int));
DECLARE_REF(int,savage_ddx_upload,(struct savage_ddx *,int,int,int,int,const void *,size_t,unsigned));
DECLARE_REF(int,savage_ddx_color_expand,(struct savage_ddx *,int,int,int,int,const void *,size_t,unsigned,unsigned,uint32_t,int));
DECLARE_REF(int,savage_ddx_sync,(struct savage_ddx *));
DECLARE_REF(int,savage_ddx_reset,(struct savage_ddx *));
DECLARE_REF(int,savage_ddx_cursor_image,(struct savage_ddx *,const uint8_t *,uint32_t,uint32_t));
DECLARE_REF(int,savage_ddx_cursor_move,(struct savage_ddx *,int,int));
DECLARE_REF(int,savage_ddx_cursor_show,(struct savage_ddx *,bool));
DECLARE_REF(int,savage_ddx_palette,(struct savage_ddx *,unsigned,unsigned,const uint8_t *));
DECLARE_REF(int,savage_ddx_dri_resume,(struct savage_ddx *,const struct savage_ddx_dri *));
DECLARE_REF(int,savage_ddx_dpms,(struct savage_ddx *,unsigned));
DECLARE_REF(void,savage_ddx_test_clock,(unsigned,unsigned *,unsigned *,unsigned *));
enum { READ=1, WRITE, MAP, UNMAP, DELAY, VGA_INIT, VGA_SAVE, VGA_RESTORE, PROTECT, BIOS, FB_WRITE };
struct event { uint32_t type, offset, width, value, extra; };
struct model {
    struct event events[20000];
    unsigned count, status, maps, unmaps, calls, fail_at;
    uint32_t mmio[0x80000/4];
    uint8_t cr[2][256], sr[256], ci, si, misc, enable;
    uint8_t dac[768]; unsigned dac_write; /* fx-q3front: the CLUT the DDX loads */
    /* fx-ddraw8b: the DAC read index (3C7h/3C9h), a DAC that keeps six bits
     * per component unless SR1B bit 4 selects the 8-bit CLUT, a part whose
     * SR1B bit 4 does not stick (six-bit DAC only), and a broken read-back
     * for the qualification failure case. */
    unsigned dac_read; bool dac_read_broken, dac_six_only; unsigned dac_entry_writes;
    bool expanded, frozen_status, fail_unmap, fail_save, gate_mmio, mmio_was_enabled;
    uint64_t delay;
};
static int record(struct model *m,unsigned t,uint32_t off,uint32_t w,uint32_t v,uint32_t x)
{
    /* A stuck retrace can repeat 65,536 identical reads. Keep a bounded
     * sample of that diagnostic case, while counting every bus cycle. */
    if (!m->frozen_status || m->count<512) {
        assert(m->count<sizeof(m->events)/sizeof(m->events[0]));
        m->events[m->count++]=(struct event){t,off,w,v,x};
    }
    return ++m->calls==m->fail_at ? -5 : 0;
}
static unsigned iga(struct model *m) { return m->sr[0x26]==0x4f ? 1 : 0; }
static uint8_t vin(struct model *m,unsigned p)
{
    switch(p) {
    case 0x3c3:return m->enable;
    case 0x3cc:return m->misc;
    case 0x3c4:return m->si;
    case 0x3c5:return m->sr[m->si];
    case 0x3d4:case 0x3b4:return m->ci;
    case 0x3d5:case 0x3b5:return m->cr[iga(m)][m->ci];
    case 0x3da:case 0x3ba:if (!m->frozen_status) m->status^=9;return (uint8_t)m->status;
    case 0x3c9:{uint8_t v=m->dac_read_broken?0:m->dac[m->dac_read%768u];m->dac_read=(m->dac_read+1)%768u;return v;}
    default:return 0;
    }
}
static void vout(struct model *m,unsigned p,uint8_t v)
{
    switch(p) {
    case 0x3c3:m->enable=v;break;
    case 0x3c2:m->misc=v;break;
    case 0x3c4:m->si=v;break;
    case 0x3c5:m->sr[m->si]=(m->si==0x1b && m->dac_six_only)?(uint8_t)(v&~0x10):v;break;
    case 0x3c8:m->dac_write=v*3u;break;
    case 0x3c7:m->dac_read=v*3u;break;
    case 0x3c9:m->dac[m->dac_write%768u]=(m->sr[0x1b]&0x10)?v:(uint8_t)(v&0x3f);m->dac_write=(m->dac_write+1)%768u;
        m->dac_entry_writes++;break;
    case 0x3d4:case 0x3b4:m->ci=v;break;
    case 0x3d5:case 0x3b5:m->cr[iga(m)][m->ci]=v;if(m->ci==0x40 && (v&1))m->mmio_was_enabled=true;break;
    }
}
static int rd(void *p,uint32_t off,unsigned width,uint32_t *out)
{
    struct model *m=p;
    assert((width==1 || width==2 || width==4) && off+width<=sizeof(m->mmio));
    uint32_t value=0;
    if (off>=0x8300 && off<0x8400) {
        for(unsigned i=0;i<width;i++) value|=(uint32_t)vin(m,off-0x8000+i)<<(i*8);
    } else memcpy(&value,(uint8_t *)m->mmio+off,width);
    if(m->gate_mmio && off==0x48c60 && !m->mmio_was_enabled)value=UINT32_MAX;
    *out=value;
    return record(m,READ,off,width,value,0);
}
static int wr(void *p,uint32_t off,unsigned width,uint32_t value)
{
    struct model *m=p;
    int e=record(m,WRITE,off,width,value,0);
    if (e) return e;
    assert((width==1 || width==2 || width==4) && off+width<=sizeof(m->mmio));
    if (off>=0x8300 && off<0x8400) {
        for(unsigned i=0;i<width;i++) vout(m,off-0x8000+i,(uint8_t)(value>>(i*8)));
    } else memcpy((uint8_t *)m->mmio+off,&value,width);
    return 0;
}
static int map(void *p,uint64_t physical,uint32_t bytes,bool fb,void **out)
{
    struct model *m=p;
    int e=record(m,MAP,(uint32_t)physical,bytes,fb,0);
    if (!e) { m->maps++; *out=m->mmio; }
    return e;
}
static int unmap(void *p,void *address,uint32_t bytes)
{
    struct model *m=p;
    assert(address==m->mmio);
    int e=record(m,UNMAP,0,bytes,0,0);
    if (m->fail_unmap) { m->fail_unmap=false; return -5; }
    if (!e) m->unmaps++;
    return e;
}
static int delay(void *p,unsigned us)
{
    struct model *m=p;m->delay+=us;
    return record(m,DELAY,0,0,us,0);
}
static int fb_write(void *p,uint32_t offset,const void *data,uint32_t bytes)
{
    struct model *m=p;
    const uint8_t *source=data;uint32_t hash=2166136261u;
    for(unsigned i=0;i<bytes;i++) hash=(hash^source[i])*16777619u;
    return record(m,FB_WRITE,offset,bytes,hash,0);
}
static int vinit(void *p,const struct savage_ddx_mode *mode,struct savage_ddx_vga *r)
{
    memset(r,0,sizeof(*r));
    r->CRTC[0]=(uint8_t)((mode->CrtcHTotal>>3)-5);
    r->CRTC[4]=(uint8_t)(mode->CrtcHSyncStart>>3);
    r->CRTC[0x11]=0x20;r->CRTC[0x17]=0xe3;
    return record(p,VGA_INIT,mode->HDisplay,mode->VDisplay,mode->Clock,0);
}
static int vsave(void *p,struct savage_ddx_vga *r,unsigned flags)
{
    struct model *fault_model=p;
    if (fault_model->fail_save) { (void)record(fault_model,VGA_SAVE,0,0,flags,0); return -5; }

    struct model *m=p;
    memset(r,0,sizeof(*r));memcpy(r->CRTC,m->cr[0],sizeof(r->CRTC));
    r->MiscOutReg=m->misc;
    return record(p,VGA_SAVE,flags,0,0,0);
}
static int vrestore(void *p,const struct savage_ddx_vga *r,unsigned flags)
{
    struct model *m=p;
    int e=record(m,VGA_RESTORE,flags,0,0,0);
    if (!e && (flags&1)) { memcpy(m->cr[0],r->CRTC,sizeof(r->CRTC));m->misc=r->MiscOutReg; }
    return e;
}
static int protect(void *p,bool on) { return record(p,PROTECT,on,0,0,0); }
static int bios(void *p,struct savage_ddx_int10 *r)
{
    struct model *m=p;
    assert(r->num==0x10);
    int e=record(m,BIOS,r->ax,r->bx,r->cx,r->di);
    if (e) return e;
    if (r->ax==0x4f14 && r->bx==0x0103) r->cx=3;
    r->ax=0x004f;
    return 0;
}
static struct savage_ddx_services services(struct model *m)
{
    return (struct savage_ddx_services){.ctx=m,.checked_map=map,.checked_unmap=unmap,.read=rd,.write=wr,.checked_delay_us=delay,.vga_init=vinit,.vga_save=vsave,.vga_restore=vrestore,.vga_protect=protect,.int10=bios,.fb_write=fb_write};
}
static struct savage_ddx_config config(unsigned device)
{
    return (struct savage_ddx_config){.vendor=0x5333,.device=(uint16_t)device,
        .bar={0xe0000000,0xe1000000,0xe2000000},.bar_bytes={32<<20,16<<20,32<<20},
        .vram_bytes=16<<20,.usable_fb_bytes=15<<20,.cob_offset=15<<20,.cob_index=7,
        .cursor_offset=0xf80000,.bci_threshold_lo=0x1000,.bci_threshold_hi=0x2000,.use_bios=true};
}
static struct savage_ddx_mode mode(unsigned index)
{
    static const int timing[][9]={
        {25175,640,656,752,800,480,490,492,525},
        {40000,800,840,968,1056,600,601,605,628},
        {65000,1024,1048,1184,1344,768,771,777,806},
    };
    const int *t=timing[index];
    return (struct savage_ddx_mode){.Clock=t[0],.HDisplay=t[1],.HSyncStart=t[2],.HSyncEnd=t[3],.HTotal=t[4],
        .VDisplay=t[5],.VSyncStart=t[6],.VSyncEnd=t[7],.VTotal=t[8],
        .CrtcHDisplay=t[1],.CrtcHSyncStart=t[2],.CrtcHSyncEnd=t[3],.CrtcHTotal=t[4],
        .CrtcHBlankStart=t[1],.CrtcHBlankEnd=t[4],.CrtcVDisplay=t[5],
        .CrtcVSyncStart=t[6],.CrtcVSyncEnd=t[7],.CrtcVTotal=t[8],
        .CrtcVBlankStart=t[5],.CrtcVBlankEnd=t[8]};
}
static void init_model(struct model *m,unsigned device,bool expanded)
{
    memset(m,0,sizeof(*m));m->misc=1;m->enable=1;m->expanded=expanded;
    m->cr[0][0x17]=0x80;m->cr[0][0x31]=0x8c;m->cr[0][0x6b]=3;
    m->sr[0x61]=127;m->sr[0x69]=255;m->sr[0x6e]=0x20;
    for (unsigned i=0;i<8;i++) m->sr[0x54+i]=(uint8_t)(expanded ? 0x91+i : 0x30+i);
    m->mmio[0x48c00/4]=0x80000;
    m->mmio[0x48c60/4]=device==0x9102 ? 0 : 0x00e00000;
}
static void equal(const struct model *a,const struct model *b)
{
    assert(a->count==b->count);
    for (unsigned i=0;i<a->count;i++) if (memcmp(&a->events[i],&b->events[i],sizeof(struct event))) {
        fprintf(stderr,"register trace mismatch at %u: kind %u offset %x value %x vs %x\n",i,
                a->events[i].type,a->events[i].offset,a->events[i].value,b->events[i].value);
        abort();
    }
}
static void clear_trace(struct model *m) { m->count=0;m->delay=0; }
/* fx-deskaccel round 5: the BCI words of one colour expansion (writes to the
 * BCI window, MapBase+0x10000, savage_driver.c 3052) drawn as upstream's
 * registration declares the format (savage_xaa.c 293-312: DWORD padded
 * scanlines, bytes in memory order, MSB first in each byte, left-edge clipping
 * by CLIP_LR; savage_bci.h command bits), into a 1024x8 canvas. */
#define CANVAS_W 1024u
#define CANVAS_H 8u
static void expand_decode(const struct model *m, uint32_t *canvas)
{
    static uint32_t w[8192]; unsigned n=0, k=0;
    for (unsigned i=0;i<m->count;i++)
        if (m->events[i].type==WRITE && m->events[i].offset>=0x10000 && m->events[i].offset<0x30000) {
            assert(n<8192 && m->events[i].width==4); w[n++]=m->events[i].value;
        }
    assert(n>=7);
    uint32_t cmd=w[k++];
    assert((cmd&0x60u)==0x60u && (cmd&0x4000u));          /* BCI_CMD_SRC_MONO, BCI_CMD_CLIP_LR */
    assert(((cmd>>16)&0xffu)==0xccu);                      /* SavageGetCopyROP(GXcopy) */
    k+=2;                                                  /* GlobalBD bd2 Lo/Hi */
    uint32_t clip=w[k++]; unsigned left=clip&0xfffu, right=(clip>>16)&0xfffu;
    int transparent=(cmd&0x200u)!=0; uint32_t fg=0, bg=0;
    if (cmd&0x8000u) fg=w[k++];
    if (!transparent) bg=w[k++];
    while (k<n) {
        uint32_t xy=w[k++], wh=w[k++];
        unsigned x0=xy&0xfffu, y=(xy>>16)&0xfffu, width=wh&0xfffu;
        assert(((wh>>16)&0xfffu)==1 && width%32==0 && k+width/32<=n && y<CANVAS_H);
        const uint32_t *data=&w[k]; k+=width/32;
        for (unsigned p=0;p<width;p++) {
            uint32_t word=data[p/32]; uint8_t byte=(uint8_t)(word>>((p/8%4)*8));
            unsigned x=x0+p; int on=(byte&(0x80u>>(p%8)))!=0;
            if (x<left || x>right || x>=CANVAS_W) continue;
            if (on) canvas[y*CANVAS_W+x]=fg; else if (!transparent) canvas[y*CANVAS_W+x]=bg;
        }
    }
}
/* CIUKI_CMD_MONO as swdib.c executes it: bit u of row v is data[v*stride+u/8] & 128>>(u%8). */
static void expand_expected(uint32_t *canvas,int x,int y,int w,int h,const uint8_t *data,unsigned pitch,unsigned bit,uint32_t fg,int bg)
{
    for (int j=0;j<h;j++) for (int i=0;i<w;i++) {
        unsigned u=bit+(unsigned)i; int on=(data[(size_t)j*pitch+u/8]&(128u>>(u%8)))!=0;
        if (on) canvas[(unsigned)(y+j)*CANVAS_W+(unsigned)(x+i)]=fg;
        else if (bg!=-1) canvas[(unsigned)(y+j)*CANVAS_W+(unsigned)(x+i)]=(uint32_t)bg;
    }
}
static void color_expansion(struct savage_ddx *d,struct savage_ddx *r,struct model *a,struct model *b)
{
    static const struct { int x, y, w, h; unsigned pitch, bit; uint32_t fg; int bg; } cases[]={
        {40,1,45,3,9,3,0x00123456,0x00abcdef},   /* skipleft 3 <= x: LEFT_EDGE_CLIPPING */
        {2,0,37,2,7,5,0x00ff0000,-1},            /* skipleft 5 > x: XAA's shifted scanline, transparent */
        {100,4,64,2,8,0,0x0000ff00,0x00000080},  /* whole DWORDs */
        {0,7,1,1,4,16,0x00ffffff,0},             /* one pixel, byte-aligned start */
        {606,2,34,4,6,7,0x00102030,-1},          /* right edge of the 640-pixel mode, two DWORDs */
    };
    static uint8_t bits[64*8]; static uint32_t got[CANVAS_W*CANVAS_H], want[CANVAS_W*CANVAS_H];
    for (unsigned i=0;i<sizeof(bits);i++) bits[i]=(uint8_t)(i*197u+i/7u*31u+0x5a);
    for (unsigned c=0;c<sizeof(cases)/sizeof(*cases);c++) {
        clear_trace(a);clear_trace(b);
        size_t bytes=(size_t)(cases[c].h-1)*cases[c].pitch+(cases[c].bit+(unsigned)cases[c].w-1)/8+1;
        int e=savage_ddx_color_expand(d,cases[c].x,cases[c].y,cases[c].w,cases[c].h,bits,bytes,cases[c].pitch,cases[c].bit,cases[c].fg,cases[c].bg);
        if (e) { fprintf(stderr,"colour expansion case %u: %d\n",c,e); abort(); }
        assert(!reference_savage_ddx_color_expand(r,cases[c].x,cases[c].y,cases[c].w,cases[c].h,bits,bytes,cases[c].pitch,cases[c].bit,cases[c].fg,cases[c].bg));
        equal(a,b);
        for (unsigned i=0;i<CANVAS_W*CANVAS_H;i++) got[i]=want[i]=0xdead00u+i%7u;
        expand_decode(a,got);
        expand_expected(want,cases[c].x,cases[c].y,cases[c].w,cases[c].h,bits,cases[c].pitch,cases[c].bit,cases[c].fg,cases[c].bg);
        for (unsigned i=0;i<CANVAS_W*CANVAS_H;i++) if (got[i]!=want[i]) {
            fprintf(stderr,"colour expansion case %u pixel %u,%u got %06x want %06x\n",c,i%CANVAS_W,i/CANVAS_W,got[i],want[i]); abort();
        }
    }
    /* Source shorter than the rows it must describe, or a row wider than its pitch. */
    assert(savage_ddx_color_expand(d,0,0,40,2,bits,9,8,0,1,-1)==-22);
    assert(savage_ddx_color_expand(d,0,0,40,1,bits,64,4,0,1,-1)==-22);
}
static void primitives(struct savage_ddx *d,struct savage_ddx *r,struct model *a,struct model *b,unsigned bpp)
{
#define PAIR(name,...) do { clear_trace(a);clear_trace(b); \
    assert(!savage_ddx_##name(d,__VA_ARGS__));assert(!reference_savage_ddx_##name(r,__VA_ARGS__));equal(a,b); } while(0)
    PAIR(fill,5,7,19,23,0x1234,false);
    assert(a->events[a->count-2].value==((7u<<16)|5));
    assert(a->events[a->count-1].value==((23u<<16)|19));
    PAIR(fill,1,2,3,4,0,true);
    PAIR(copy,2,3,4,5,9,11,-1); /* overlapping, reverse X and Y */
    assert(a->events[a->count-3].value==((13u<<16)|10));
    assert(a->events[a->count-2].value==((15u<<16)|12));
    PAIR(copy,10,20,1,2,7,8,0x42); /* color keyed XAA */
    PAIR(pattern,1,2,7,9,0x12345678,0x87654321,0x1234,-1);
    assert(a->events[a->count-2].value==0x12345678);
    assert(a->events[a->count-1].value==0x87654321);
    uint8_t mono[]={0,1,2,3,4,5,6,7,8};
    PAIR(mono,1,2,17,2,mono+1,8,4,0x1234,-1);
    assert(a->events[a->count-1].value==0x10e060a0); /* bits of bytes 5..8 reversed */
    color_expansion(d,r,a,b);   /* fx-deskaccel round 5 */
    uint8_t image[129];for(unsigned i=0;i<sizeof(image);i++) image[i]=(uint8_t)i;
    unsigned row=7*bpp/8;
    PAIR(upload,1,2,7,2,image+1,sizeof(image)-1,row);
    uint32_t padded=0;unsigned tail=row%4 ? row%4 : 4;
    memcpy(&padded,image+1+row+((row-1)/4)*4,tail);
    assert(a->events[a->count-1].value==padded);
    if (bpp==32) {
        /* fx-animhw: aligned whole-DWORD rows: one rectangle command for
         * the four rows (BCI_W_H(7,4)), as EXA's UploadToScreen of a box;
         * no per-row command (BCI_W_H(7,1)); the words in row order. */
        static uint32_t rows4[7*4];
        for (unsigned i=0;i<7*4;i++) rows4[i]=0x10000u*i+0x55u;
        PAIR(upload,1,2,7,4,rows4,sizeof(rows4),28);
        unsigned whole=0, single=0, at=0;
        for (unsigned i=0;i<a->count;i++) {
            if (a->events[i].type!=WRITE) continue;
            if (a->events[i].value==((4u<<16)|7u)) { whole++; at=i; }
            if (a->events[i].value==((1u<<16)|7u)) single++;
        }
        assert(whole==1 && !single);
        for (unsigned i=0,k=0;i<a->count && k<7*4;i++)
            if (i>at && a->events[i].type==WRITE) assert(a->events[i].value==rows4[k++]);
        /* An unaligned source keeps the row-at-a-time path. */
        PAIR(upload,1,2,7,2,image+1,sizeof(image)-1,28);
        single=0; for (unsigned i=0;i<a->count;i++) single+=a->events[i].type==WRITE && a->events[i].value==((1u<<16)|7u);
        assert(single==2);
    }
    clear_trace(a);clear_trace(b);assert(!savage_ddx_sync(d));assert(!reference_savage_ddx_sync(r));equal(a,b);
    uint8_t cursor[1024];memset(cursor,0xa5,sizeof(cursor));
    PAIR(cursor_image,cursor,0x123456,0xabcdef);
    bool uploaded=false;
    for(unsigned i=0;i<a->count;i++) if(a->events[i].type==FB_WRITE) {
        assert(a->events[i].offset==0xf80000 && a->events[i].width==1024);uploaded=true;
    }
    assert(uploaded);
    PAIR(cursor_move,-7,-9);assert(a->cr[0][0x4e]==6 && a->cr[0][0x4f]==8);
    PAIR(cursor_move,31,47);assert(a->cr[0][0x47]==31 && a->cr[0][0x49]==47);
    PAIR(cursor_show,true);assert(a->cr[0][0x45]&1);
    PAIR(cursor_show,false);assert(!(a->cr[0][0x45]&1));
    clear_trace(a);clear_trace(b);
    assert(!savage_ddx_reset(d));assert(!reference_savage_ddx_reset(r));equal(a,b);
    assert(a->delay==40000);
    for(unsigned state=0;state<4;state++) { PAIR(dpms,state); }
    PAIR(dpms,0);
#undef PAIR
}
/* fx-biosfast round 2: the pre-clear's prospective extent is the lDelta
 * upstream SavageSetGBD then programs (tiled 128 / untiled 32-byte rounding)
 * times the rows, whole 16-row tiles when tiled; and a width whose packed row
 * is not 32-byte aligned (1400x16 bpp: 2800 -> 2816) is padded. */
static void frame_bytes_match(const struct savage_ddx *d,const struct savage_ddx_mode *m,unsigned depth)
{
    uint32_t rows=savage_ddx_tiled(d)?((uint32_t)m->VDisplay+15u)&~15u:(uint32_t)m->VDisplay;
    assert(savage_ddx_frame_bytes(d,(unsigned)m->HDisplay,(unsigned)m->VDisplay,depth)==savage_ddx_pitch(d)*rows);
    unsigned bpp=depth==15?16:depth;
    uint32_t pitch=1400u*(bpp/8u),align=savage_ddx_tiled(d)?128u:32u;
    pitch=(pitch+align-1u)&~(align-1u);
    assert(savage_ddx_frame_bytes(d,1400,1050,depth)==pitch*(savage_ddx_tiled(d)?1056u:1050u));
    assert(!savage_ddx_frame_bytes(NULL,640,480,depth) && !savage_ddx_frame_bytes(d,0,480,depth) &&
           !savage_ddx_frame_bytes(d,640,480,24));
}
static void cases(void)
{
    static const uint16_t chips[]={0x8a20,0x8a21,0x8a22,0x8a25,0x8a26,0x8c10,0x8c11,0x8c12,0x8c13,
        0x8c22,0x8c24,0x8c26,0x8c2a,0x8c2b,0x8c2c,0x8c2d,0x8c2e,0x8c2f,0x8d01,0x8d02,0x8d03,0x8d04,0x9102};
    struct model *a=malloc(sizeof(*a)),*b=malloc(sizeof(*b));assert(a && b);
    unsigned cases=0;
    for (unsigned chip=0;chip<sizeof(chips)/sizeof(chips[0]);chip++)
    for (unsigned use_bios=0;use_bios<2;use_bios++)
    for (unsigned expanded=0;expanded<2;expanded++)
    for (unsigned format=0;format<4;format++) {
        /* fx-gpuhist round 27: depth 15 (RGB 5-5-5 at 16 bits per pixel), as xf86-video-savage 2.3.9 offers it */
        unsigned depth=(unsigned[]){8,15,16,32}[format],bpp=depth==15?16:depth;
        init_model(a,chips[chip],expanded);init_model(b,chips[chip],expanded);
        struct savage_ddx_config c=config(chips[chip]);
        struct savage_ddx_bios_mode bm[3];
        for(unsigned i=0;i<3;i++) { struct savage_ddx_mode m=mode(i);
            bm[i]=(struct savage_ddx_bios_mode){m.HDisplay,m.VDisplay,(uint16_t)(0x100+i),2,{60,75}};
        }
        c.bios_modes=bm;c.bios_mode_count=3;c.use_bios=use_bios;
        void *storage=calloc(1,savage_ddx_context_bytes()),*ref=calloc(1,reference_savage_ddx_context_bytes());
        assert(storage && ref);
        struct savage_ddx *d=NULL,*r=NULL;
        struct savage_ddx_services sa=services(a),sb=services(b);
        assert(!savage_ddx_open(storage,savage_ddx_context_bytes(),&c,&sa,&d));
        assert(!reference_savage_ddx_open(ref,reference_savage_ddx_context_bytes(),&c,&sb,&r));
        struct savage_ddx_mode m=mode(0);
        assert(!savage_ddx_screen_init(d,&m,depth));
        assert(!reference_savage_ddx_screen_init(r,&m,depth));
        equal(a,b);assert(savage_ddx_state(d)==SAVAGE_DDX_ACTIVE);
        assert(savage_ddx_pitch(d)==(uint32_t)((640*(bpp/8)+(savage_ddx_tiled(d)?127:31))&~(savage_ddx_tiled(d)?127u:31u)));
        frame_bytes_match(d,&m,depth); /* fx-biosfast round 2 */
        unsigned px,py;assert(!savage_ddx_panel(d,&px,&py));assert(!px || (px==1024 && py==768));
        for(unsigned i=1;i<4;i++) {
            clear_trace(a);clear_trace(b);m=mode(i%3);
            assert(!savage_ddx_switch_mode(d,&m,depth));assert(!reference_savage_ddx_switch_mode(r,&m,depth));
            equal(a,b);assert(a->delay<=80100); /* Two upstream 40ms resets plus PLL latch. */
            frame_bytes_match(d,&m,depth);
            /* SavageModeInit CR67: 15bpp 0x20 (0x30 on the mobile series, 2 pixels/clock), 16bpp 0x40/0x50 */
            const bool mobile=chips[chip]>=0x8c10 && chips[chip]<=0x8c2f;
            assert((a->cr[0][0x67]&0xf0)==(depth==32?0xd0:depth==8?0:depth==15?(mobile?0x30:0x20):(mobile?0x50:0x40)));
        }
        primitives(d,r,a,b,bpp);
        clear_trace(a);clear_trace(b);
        assert(!savage_ddx_leave_vt(d));assert(!reference_savage_ddx_leave_vt(r));equal(a,b);
        assert(savage_ddx_state(d)==SAVAGE_DDX_AWAY);
        for(unsigned i=0;i<8;i++) if(px) assert(a->sr[0x54+i]==(uint8_t)(expanded?0x91+i:0x30+i));
        clear_trace(a);clear_trace(b);
        assert(!savage_ddx_enter_vt(d));assert(!reference_savage_ddx_enter_vt(r));equal(a,b);
        clear_trace(a);clear_trace(b);
        assert(!savage_ddx_close(d));assert(!reference_savage_ddx_close(r));equal(a,b);
        assert(a->maps==a->unmaps);free(storage);free(ref);cases++;
    }
    free(a);free(b);
    printf("Savage DDX: %u chip/format/BIOS/panel cases, mode/VT/2D/cursor/DPMS/reset traces PASS\n",cases);
}
static void failures(void)
{
    struct model *m=malloc(sizeof(*m));assert(m);
    struct savage_ddx_config c=config(0x8c2e);struct savage_ddx_services s=services(m);
    void *storage=calloc(1,savage_ddx_context_bytes());assert(storage);
    struct savage_ddx *d=NULL;
    for(unsigned at=1;at<4;at++) {
        init_model(m,0x8c2e,false);m->fail_at=at;
        assert(!savage_ddx_open(storage,savage_ddx_context_bytes(),&c,&s,&d));
        struct savage_ddx_mode v=mode(0);
        assert(savage_ddx_screen_init(d,&v,16)==-5);
        m->fail_at=0;
        assert(!savage_ddx_close(d));assert(m->maps==m->unmaps);
    }
    init_model(m,0x8c2e,false);
    assert(!savage_ddx_open(storage,savage_ddx_context_bytes(),&c,&s,&d));
    struct savage_ddx_mode v=mode(0);assert(!savage_ddx_screen_init(d,&v,16));
    clear_trace(m);v=mode(2);v.HDisplay=v.CrtcHDisplay=1600;
    assert(savage_ddx_switch_mode(d,&v,16)<0);assert(!m->count);
    v=mode(0);m->fail_at=m->calls+1;
    assert(savage_ddx_switch_mode(d,&v,16)==-5);assert(m->count==1);
    assert(savage_ddx_state(d)==SAVAGE_DDX_FAULT);
    m->fail_at=0;assert(!savage_ddx_close(d));assert(m->maps==m->unmaps);
    init_model(m,0x8c2e,false);
    assert(!savage_ddx_open(storage,savage_ddx_context_bytes(),&c,&s,&d));
    v=mode(0);assert(!savage_ddx_screen_init(d,&v,16));
    assert(!savage_ddx_leave_vt(d));m->fail_unmap=true;
    assert(savage_ddx_close(d)==-5);assert(m->maps-m->unmaps==1);
    clear_trace(m);assert(!savage_ddx_close(d));
    assert(m->maps==m->unmaps && m->count==1 && m->events[0].type==UNMAP);
    init_model(m,0x8c2e,false);m->fail_save=true;
    assert(!savage_ddx_open(storage,savage_ddx_context_bytes(),&c,&s,&d));
    assert(savage_ddx_screen_init(d,&v,16)==-5);
    clear_trace(m);assert(savage_ddx_close(d)==-5);assert(!m->count);
    /* The incomplete snapshot intentionally retains all three owner leases. */
    assert(m->maps==3 && !m->unmaps);
    init_model(m,0x8a22,false);c=config(0x8a22);
    assert(!savage_ddx_open(storage,savage_ddx_context_bytes(),&c,&s,&d));
    assert(!savage_ddx_screen_init(d,&v,16));
    m->frozen_status=true;m->status=0;unsigned before=m->calls;
    assert(savage_ddx_cursor_move(d,3,4)==-110);
    assert(m->calls-before>=65536 && m->calls-before<65600);
    assert(savage_ddx_state(d)==SAVAGE_DDX_FAULT);
    m->frozen_status=false;assert(!savage_ddx_close(d));
    init_model(m,0x8c2e,false);c=config(0x8c2e);
    assert(!savage_ddx_open(storage,savage_ddx_context_bytes(),&c,&s,&d));
    assert(!savage_ddx_screen_init(d,&v,16));
    m->mmio[0x48c60/4]=0;clear_trace(m);
    assert(savage_ddx_reset(d)==-110);assert(m->delay==370000);
    assert(savage_ddx_state(d)==SAVAGE_DDX_FAULT);
    m->mmio[0x48c60/4]=0x00e00000;
    assert(!savage_ddx_close(d));assert(m->maps==m->unmaps);
    free(storage);free(m);
    puts("Savage DDX: map/preflight/error/partial-save/release-retry/stuck-retrace/reset-exhaustion PASS");
}
static void clocks(void)
{
    unsigned cases=0;
    for(unsigned frequency=10000;frequency<=250000;frequency+=97) {
        unsigned m,n,r,rm,rn,rr;
        savage_ddx_test_clock(frequency,&m,&n,&r);
        reference_savage_ddx_test_clock(frequency,&rm,&rn,&rr);
        if(m!=rm || n!=rn || r!=rr) {
            fprintf(stderr,"PLL mismatch %u: %u/%u/%u vs %u/%u/%u\n",frequency,m,n,r,rm,rn,rr);
            abort();
        }
        cases++;
    }
    printf("Savage DDX: %u rational PLL comparisons with upstream float PASS\n",cases);
}
static bool endless_refresh;
static int catalogue_bios(void *arg,struct savage_ddx_int10 *r)
{
    if(r->ax==0x4f14 && r->bx==0x0201) {
        struct model *m=arg;int e=record(m,BIOS,r->ax,r->bx,r->cx,r->dx);
        r->ax=0x4f;r->di=60;r->dx=endless_refresh?1:0;return e;
    }
    return bios(arg,r);
}
static int catalogue_info(void *arg,struct savage_ddx_int10 *r,void *data,unsigned bytes)
{
    assert(bytes==256 && r->ax==0x4f01);
    uint8_t *p=data;memset(p,0,bytes);
    unsigned id=r->cx;
    unsigned format=(id-0x100)%3,geometry=(id-0x100)/3;
    assert(id>=0x100 && id<0x109);
    unsigned w=geometry==0?640:geometry==1?800:1024,h=geometry==0?480:geometry==1?600:768;
    p[18]=(uint8_t)w;p[19]=(uint8_t)(w>>8);p[20]=(uint8_t)h;p[21]=(uint8_t)(h>>8);
    p[25]=format==0?8:format==1?16:32;p[27]=format?6:4;
    return bios(arg,r);
}
static void catalogue_outputs(void)
{
    static const uint16_t ids[]={0x100,0x101,0x102,0x103,0x104,0x105,0x106,0x107,0x108};
    struct model *m=calloc(1,sizeof(*m));void *memory=calloc(1,savage_ddx_context_bytes());assert(m && memory);
    struct savage_ddx *d;struct savage_ddx_services svc=services(m);
    svc.int10=catalogue_bios;svc.int10_data=catalogue_info;
    for(unsigned output=0;output<4;output++) {
        init_model(m,0x8c2e,output==0);
        struct savage_ddx_config c=config(0x8c2e);
        c.bios_mode_ids=ids;c.bios_mode_id_count=9;
        c.crt_only=output==1;c.tv_on=output==2;c.pal=output==3;c.primary=output==4;c.secondary=output==5;
        assert(!savage_ddx_open(memory,savage_ddx_context_bytes(),&c,&svc,&d));
        struct savage_ddx_mode v=mode(0);
        assert(!savage_ddx_screen_init(d,&v,8));
        clear_trace(m);assert(!savage_ddx_switch_mode(d,&v,16));
        assert(savage_ddx_pitch(d)==1280);
        clear_trace(m);assert(!savage_ddx_switch_mode(d,&v,32));
        assert(savage_ddx_pitch(d)==2560);
        assert(!savage_ddx_leave_vt(d));assert(!savage_ddx_enter_vt(d));assert(!savage_ddx_close(d));
        assert(m->maps==m->unmaps);
    }
    init_model(m,0x8c2e,false);struct savage_ddx_config c=config(0x8c2e);
    c.bios_mode_ids=ids;c.bios_mode_id_count=9;endless_refresh=true;
    assert(!savage_ddx_open(memory,savage_ddx_context_bytes(),&c,&svc,&d));
    struct savage_ddx_mode v=mode(0);
    assert(savage_ddx_screen_init(d,&v,8)==-75);endless_refresh=false;
    assert(!savage_ddx_close(d));
    free(memory);free(m);
    puts("Savage DDX: upstream per-depth enumeration, bpp switches, LCD/CRT/TV/PAL/DuoView paths and refresh bound PASS");
}
static void duoview(void)
{
    struct model *m=calloc(1,sizeof(*m));assert(m);init_model(m,0x8c2e,false);
    void *a=calloc(1,savage_ddx_context_bytes()),*b=calloc(1,savage_ddx_context_bytes());assert(a && b);
    struct savage_ddx *primary,*secondary;struct savage_ddx_config c=config(0x8c2e);
    static const struct savage_ddx_bios_mode bios_modes[]={{640,480,0x111,1,{60}},{800,600,0x114,1,{60}}};
    c.bios_modes=bios_modes;c.bios_mode_count=2;c.primary=true;c.cursor_offset=(8u<<20)-4096;c.usable_fb_bytes=c.cursor_offset-1;
    struct savage_ddx_services svc=services(m);
    assert(!savage_ddx_open(a,savage_ddx_context_bytes(),&c,&svc,&primary));
    c.primary=false;c.secondary=true;c.cursor_offset=(16u<<20)-0x21000;
    assert(!savage_ddx_open(b,savage_ddx_context_bytes(),&c,&svc,&secondary));
    assert(!savage_ddx_duoview(primary,secondary));
    struct savage_ddx_mode v=mode(0);
    assert(!savage_ddx_screen_init(primary,&v,16));assert(!savage_ddx_screen_init(secondary,&v,16));
    v=mode(1);clear_trace(m);assert(!savage_ddx_switch_mode(primary,&v,16));
    assert(!savage_ddx_close(secondary));assert(!savage_ddx_close(primary));
    assert(m->maps==m->unmaps);free(a);free(b);free(m);
    puts("Savage DDX: linked primary/secondary screens and upstream SwitchMode replay of CRTC2 PASS");
}
static void mmio_enable_order(void)
{
    struct model *m=calloc(1,sizeof(*m));void *memory=malloc(savage_ddx_context_bytes());assert(m && memory);
    init_model(m,0x8c2e,false);m->gate_mmio=true;
    struct savage_ddx_services svc=services(m);struct savage_ddx_config c=config(0x8c2e);struct savage_ddx *d;
    assert(!(m->cr[0][0x40]&1));assert(!savage_ddx_open(memory,savage_ddx_context_bytes(),&c,&svc,&d));
    struct xddx_crtc_mode v=mode(0);assert(!savage_ddx_screen_init(d,&v,16));
    assert(m->mmio_was_enabled);assert(!savage_ddx_close(d));free(memory);free(m);
    puts("Savage MMIO: upstream enable precedes presence/readiness observation on a firmware-disabled aperture PASS");
}
static void palette_dri(void)
{
    const unsigned devices[]={0x8a20,0x8c12,0x8a22,0x8c2e,0x9102};
    for(unsigned i=0;i<sizeof(devices)/sizeof(devices[0]);i++) {
        struct model *a=malloc(sizeof(*a)),*b=malloc(sizeof(*b));assert(a && b);
        init_model(a,devices[i],false);init_model(b,devices[i],false);
        struct savage_ddx_services sa=services(a),sb=services(b);
        struct savage_ddx_config c=config(devices[i]);struct savage_ddx *d,*r;
        void *memory=malloc(savage_ddx_context_bytes()),*reference=malloc(savage_ddx_context_bytes());assert(memory && reference);
        assert(!savage_ddx_open(memory,savage_ddx_context_bytes(),&c,&sa,&d));
        assert(!reference_savage_ddx_open(reference,savage_ddx_context_bytes(),&c,&sb,&r));
        struct xddx_crtc_mode m=mode(0);
        assert(!savage_ddx_screen_init(d,&m,8));assert(!reference_savage_ddx_screen_init(r,&m,8));
        uint8_t palette[]={3,7,11,0,13,17,19,0};
        clear_trace(a);clear_trace(b);assert(!savage_ddx_palette(d,7,2,palette));
        assert(!reference_savage_ddx_palette(r,7,2,palette));equal(a,b);
        clear_trace(a);assert(savage_ddx_palette(d,255,2,palette)==-22 && !a->count);
        assert(!savage_ddx_switch_mode(d,&m,16));assert(!reference_savage_ddx_switch_mode(r,&m,16));
        struct savage_ddx_dri dri={.width=640,.height=480,.bpp=16,.pitch=1280,.front=0x200000,.back=0x300000,
            .depth=0x400000,.heap_first=0x200000,.heap_bytes=0x800000,.context=3};
        clear_trace(a);clear_trace(b);assert(!savage_ddx_dri_resume(d,&dri));
        assert(!reference_savage_ddx_dri_resume(r,&dri));equal(a,b);
        clear_trace(a);dri.front=0;assert(savage_ddx_dri_resume(d,&dri)==-22 && !a->count);
        assert(!savage_ddx_close(d));assert(!reference_savage_ddx_close(r));
        free(memory);free(reference);free(a);free(b);
    }
    puts("Savage DDX: upstream indexed palette and DRI tiled-surface resume across five families, out-of-heap refusal PASS");
}
static void shared_services(void)
{
    struct xddx_option options[]={{"UseBIOS","off"},{"LCDClockKHz","65000"}};
    bool b=true;unsigned clock=0;
    assert(xddx_option_bool(options,2,"usebios",&b)==1 && !b);
    assert(xddx_option_int(options,2,"lcdclockkhz",&clock)==1 && clock==65000);
    options[1].value="42949672960";assert(xddx_option_int(options,2,"LCDClockKHz",&clock)==-22);
    struct xddx_option frequency={"LCDClock","135.75MHz"};
    assert(xddx_option_clock(&frequency,1,"LCDClock",&clock)==1 && clock==135750);
    frequency.value="135750000";assert(xddx_option_clock(&frequency,1,"LCDClock",&clock)==1 && clock==135750);
    frequency.value="135.75bad";assert(xddx_option_clock(&frequency,1,"LCDClock",&clock)==-22);
    struct xddx_crtc_mode m;assert(!xddx_resolve_mode(640,480,NULL,&m));
    struct xddx_vga v;xddx_vga_mode(&m,16,1280,&v);
    assert(v.CRTC[0]==95 && v.CRTC[1]==79 && v.CRTC[4]==82 && v.CRTC[16]==234);
    assert(v.MiscOutReg==0xe3 && v.Sequencer[1]==1 && v.Sequencer[4]==14 && v.Attribute[16]==0x41);
    assert(!xddx_resolve_mode(1280,800,NULL,&m) && m.Clock==83500);
    uint32_t mask[32]={0x80000001u},bits[32]={0x80000001u};uint8_t image[1024];
    savage_ddx_cursor_convert(mask,bits,image);
    assert(image[0]==0x7f && image[1]==0xff && image[2]==0x80 && !image[3]);
    assert(image[4]==0xff && image[5]==0xfe && !image[6] && image[7]==1);
    assert(image[8]==255 && image[9]==255 && !image[10] && !image[11]);
    puts("Shared X server: integer CVT, upstream vgaHWInit golden, option parser and cursor conversion PASS");
}
/* fx-deskaccel: SavageEXAInit registers the upstream hook record; Solid,
 * Copy, UploadToScreen and WaitMarker then come from it. Savage's
 * PrepareSolid declines 32 bpp, so 32-bpp fills keep the XAA trace; Copy,
 * Upload and Sync traces equal the pre-registration (reference) traces.
 * The retrace wait is upstream VerticalRetraceWait: CR17, then input
 * status 1 bit 3 out of and into retrace, bounded on a stuck register. */
static void exa_hooks(void)
{
    static const uint16_t chips[]={0x8c2e,0x8a22,0x8a20,0x9102};
    struct model *a=malloc(sizeof(*a)),*b=malloc(sizeof(*b));assert(a && b);
    unsigned checked=0, retrace_checked=0;
    for (unsigned chip=0;chip<sizeof(chips)/sizeof(chips[0]);chip++)
    for (unsigned bpp=16;bpp<=32;bpp+=16) {
        init_model(a,chips[chip],false);init_model(b,chips[chip],false);
        struct savage_ddx_config c=config(chips[chip]);c.use_bios=false;
        void *storage=calloc(1,savage_ddx_context_bytes()),*ref=calloc(1,reference_savage_ddx_context_bytes());
        assert(storage && ref);
        struct savage_ddx *d=NULL,*r=NULL;
        struct savage_ddx_services sa=services(a),sb=services(b);
        assert(!savage_ddx_open(storage,savage_ddx_context_bytes(),&c,&sa,&d));
        assert(!reference_savage_ddx_open(ref,reference_savage_ddx_context_bytes(),&c,&sb,&r));
        struct savage_ddx_mode m=mode(0);
        assert(!savage_ddx_screen_init(d,&m,bpp));assert(!reference_savage_ddx_screen_init(r,&m,bpp));
        assert(!savage_ddx_exa(d,NULL));
        clear_trace(a);
        assert(!savage_ddx_exa_init(d,15u<<20));
        assert(!a->count);   /* SavageEXAInit fills a record; no register access */
        struct savage_ddx_exa_info info;assert(savage_ddx_exa(d,&info));
        uint32_t pitch=savage_ddx_pitch(d);
        assert(info.offscreen_base==(savage_ddx_tiled(d) ? info.offscreen_base : 480u*pitch));
        assert(info.memory_size==15u<<20 && info.flags==1u && info.max_x==4096 && info.max_y==4096);
        assert(info.pitch_align==(savage_ddx_tiled(d) ? 128u : 32u));
        assert(info.offset_align==(chips[chip]==0x9102 || (chips[chip]>=0x8c22 && chips[chip]<=0x8c2f) ? 16u : 8u));
        assert(info.upload && !info.download);   /* SavageEXAInit: DownloadFromScreen #if 0 */
#define PAIR(name,...) do { clear_trace(a);clear_trace(b); \
    assert(!savage_ddx_##name(d,__VA_ARGS__));assert(!reference_savage_ddx_##name(r,__VA_ARGS__));equal(a,b); } while(0)
        if (bpp==32) PAIR(fill,5,7,19,23,0x1234,false);   /* EXA declines: the XAA trace */
        else {
            clear_trace(a);assert(!savage_ddx_fill(d,5,7,19,23,0x1234,false));
            /* SavageSolid: cmd, colour, BCI_X_Y(x1,y1), BCI_W_H(x2-x1,y2-y1). */
            assert(a->events[a->count-1].value==((23u<<16)|19) && a->events[a->count-2].value==((7u<<16)|5));
            assert(a->events[a->count-3].value==0x1234);
            uint32_t cmd=a->events[a->count-4].value;
            /* BCI_CMD_RECT|RECT_XP|RECT_YP|DEST_PBD|SRC_SOLID|SEND_COLOR, ROP
             * SavageGetSolidROP(GXcopy)=0xF0 (savage_bci.h, savage_exa.c). */
            assert(cmd==(0x48000000u|0x01000000u|0x02000000u|0x00000800u|0x00008000u|(0xF0u<<16)));
        }
        PAIR(copy,2,3,4,5,9,11,-1);       /* PrepareCopy/Copy/DoneCopy through the record */
        PAIR(copy,10,20,1,2,7,8,-1);
        uint8_t image[129];for(unsigned i=0;i<sizeof(image);i++) image[i]=(uint8_t)i;
        PAIR(upload,1,2,7,2,image+1,sizeof(image)-1,7*bpp/8);
        clear_trace(a);clear_trace(b);assert(!savage_ddx_sync(d));assert(!reference_savage_ddx_sync(r));equal(a,b);
        /* VerticalRetraceWait: the model's status toggles bits 0 and 3. */
        clear_trace(a);assert(!savage_ddx_wait_vblank(d));
        assert(a->count>=3 && a->count<16);
        a->frozen_status=true;a->status=8;clear_trace(a);a->calls=0;
        assert(!savage_ddx_wait_vblank(d));   /* stuck in retrace: upstream gives up after 0x10000 reads */
        assert(a->calls>=0x10000 && a->calls<=2*0x10000+8);
        a->frozen_status=false;
        /* fx-wormsflick round 2: the checked wait makes upstream's reads and
         * reports what the macro discards. A toggling status: the same
         * trace as VerticalRetraceWait, and 0 (a transition was seen). */
        {
            unsigned status=a->status;
            clear_trace(a);assert(!savage_ddx_wait_vblank(d));
            unsigned upstream=a->count;
            struct event *seen=malloc(upstream*sizeof(*seen));assert(seen);
            memcpy(seen,a->events,upstream*sizeof(*seen));
            a->status=status;clear_trace(a);assert(!savage_ddx_wait_retrace(d));
            assert(a->count==upstream && !memcmp(seen,a->events,upstream*sizeof(*seen)));
            free(seen);
            /* Stuck in retrace / never in retrace: upstream answers 0 after
             * its bound; the checked wait answers the timeout, same number of
             * reads, and the DDX stays active (no fault). */
            static const unsigned stuck[]={8,0};
            for (unsigned k=0;k<2;k++) {
                a->frozen_status=true;a->status=stuck[k];
                clear_trace(a);a->calls=0;assert(!savage_ddx_wait_vblank(d));
                unsigned reads=a->calls;
                clear_trace(a);a->calls=0;assert(savage_ddx_wait_retrace(d)==SAVAGE_DDX_RETRACE_TIMEOUT);
                assert(a->calls==reads && reads>0x10000 && savage_ddx_state(d)==SAVAGE_DDX_ACTIVE);
                a->frozen_status=false;
            }
            /* CR17 bit 7 clear (CRTC timing stopped): upstream skips both
             * loops and answers 0; the checked wait reads no 3DAh and says so. */
            uint8_t cr17=a->cr[iga(a)][0x17];a->cr[iga(a)][0x17]=(uint8_t)(cr17&~0x80u);
            clear_trace(a);assert(!savage_ddx_wait_vblank(d));
            clear_trace(a);assert(savage_ddx_wait_retrace(d)==SAVAGE_DDX_RETRACE_OFF);
            for (unsigned i=0;i<a->count;i++) assert(!(a->events[i].type==READ && a->events[i].offset==0x83da));
            assert(savage_ddx_state(d)==SAVAGE_DDX_ACTIVE);
            a->cr[iga(a)][0x17]=cr17;
            assert(!savage_ddx_wait_retrace(d));
            retrace_checked++;
        }
        /* fx-deskaccel round 3: the page flip is upstream SavageAdjustFrame
         * (primary stream address MM81C0/MM81C4 per family), then upstream
         * VerticalRetraceWait (input status 1 reads); a row upstream would
         * round (not a multiple of 32) is refused before any access; the
         * home flip writes row 0 without waiting. */
        clear_trace(a);assert(savage_ddx_flip(d,40,true)==-22 && !a->count);
        uint32_t row=480+32, address=row*pitch; unsigned writes=0, retrace=0, early=0;
        clear_trace(a);assert(!savage_ddx_flip(d,row,true));
        for (unsigned i=0;i<a->count;i++) {
            const struct event *e=&a->events[i];
            if (e->type==WRITE && (e->offset==0x81c0 || e->offset==0x81c4) && (e->value&0x7ffffff8u)==address) writes++;
            if (e->type==READ && e->offset==0x83da) { if (writes) retrace++; else early++; }
        }
        assert(writes>=1 && retrace>=1 && !early);
        clear_trace(a);assert(!savage_ddx_flip(d,0,false));
        writes=retrace=0;
        for (unsigned i=0;i<a->count;i++) {
            const struct event *e=&a->events[i];
            if (e->type==WRITE && (e->offset==0x81c0 || e->offset==0x81c4) && !(e->value&0x7ffffff8u)) writes++;
            if (e->type==READ && e->offset==0x83da) retrace++;
        }
        assert(writes>=1 && !retrace);
        clear_trace(a);clear_trace(b);
        assert(!savage_ddx_close(d));assert(!reference_savage_ddx_close(r));
        free(storage);free(ref);checked++;
#undef PAIR
    }
    free(a);free(b);
    printf("Savage DDX: fx-deskaccel EXA record (SavageEXAInit), Solid 16 bpp/XAA 32 bpp, Copy/Upload/WaitMarker traces, VerticalRetraceWait bounded, page flip AdjustFrame then retrace (%u cases) PASS\n",checked);
    printf("Savage DDX: fx-wormsflick checked retrace wait: upstream VerticalRetraceWait's reads, 0 only for an observed transition into retrace, timeout when stuck in or out of retrace, CRTC-off when CR17 bit 7 is clear (upstream answers 0 for all three), no fault (%u cases) PASS\n",retrace_checked);
}
/* fx-hlblack: the display start of the resident-primary flip on the trial
 * machine's chip (5333:8c2e; upstream savage_driver.c 173 and 248 match
 * PCI_CHIP_SUPSAV_IXCSDR to S3_SUPERSAVAGE) with the production options
 * (DisableTile, the linear fbdev owner; upstream forces it on SuperSavage
 * anyway) for every mode the 1024x768 panel shows, 16 and 32 bpp, with and
 * without panel expansion. Upstream 2.3.9 savage_driver.c SavageAdjustFrame
 * (4048-4057) calls SavageDoAdjustFrame (4061-4123) with crtc2 FALSE unless
 * IsSecondary; its untiled branch computes address = y*lDelta +
 * (x - x%64)*Bpp, rounds it down to 32 bytes and adds fbOffset (0); the
 * S3_SUPERSAVAGE IGA1 branch (4103-4107) stores 0x80000000 in
 * PRI_STREAM_FBUF_ADDR0 (MM81C0) and address & ~7 in PRI_STREAM_FBUF_ADDR1
 * (MM81C4), in that order, and nothing else: no IGA2 stream address
 * (MM81B0/MM81B4), no CRTC start address (CR0C/CR0D/CR69) and no stride.
 * The flip row the presenter uses is the first multiple of 32 at or below
 * the visible height (480, 608, 768); the address is the first byte of that
 * row at the mode's pitch, which is where fbdev's resident WRITE/FILL/COPY
 * put row `row + y` (fbdev.c fbdev_resident_command, device.pitch ==
 * lDelta). The owner's diagnostic readback returns the same two words. */
static void ix_panel_flip(void)
{
    struct model *a=malloc(sizeof(*a));assert(a);
    unsigned checked=0;
    for (unsigned expanded=0;expanded<2;expanded++)
    for (unsigned index=0;index<3;index++)
    for (unsigned bpp=16;bpp<=32;bpp+=16) {
        init_model(a,0x8c2e,expanded);
        struct savage_ddx_config c=config(0x8c2e);c.use_bios=false;c.disable_tile=true;
        void *storage=calloc(1,savage_ddx_context_bytes());assert(storage);
        struct savage_ddx *d=NULL;struct savage_ddx_services sa=services(a);
        assert(!savage_ddx_open(storage,savage_ddx_context_bytes(),&c,&sa,&d));
        struct savage_ddx_mode m=mode(index);
        assert(!savage_ddx_screen_init(d,&m,bpp));
        uint32_t pitch=savage_ddx_pitch(d);
        assert(!savage_ddx_tiled(d) && pitch==(uint32_t)m.HDisplay*(bpp/8));
        uint32_t row=((uint32_t)m.VDisplay+31u)&~31u;
        for (unsigned home=0;home<2;home++) {
            uint32_t at=home ? 0 : row, address=at*pitch;
            assert(!(address&31u));
            clear_trace(a);assert(!savage_ddx_flip(d,at,!home));
            unsigned writes=0;
            for (unsigned i=0;i<a->count;i++) {
                const struct event *e=&a->events[i];
                if (e->type!=WRITE) continue;
                /* The index write of the wait's CR17 read is not a
                 * start-address program; every other write must be one of
                 * the two stream stores, in upstream's order. */
                if (e->offset==0x83d4 && e->width==1 && e->value==0x17) continue;
                assert(e->width==4);
                assert(writes ? e->offset==0x81c4u && e->value==(address&0xfffffff8u) :
                                e->offset==0x81c0u && e->value==0x80000000u);
                writes++;
            }
            assert(writes==2);
            uint32_t stream[2]={1,1};
            clear_trace(a);assert(!savage_ddx_scanout_read(d,stream));
            assert(stream[0]==0x80000000u && stream[1]==address);
            for (unsigned i=0;i<a->count;i++) assert(a->events[i].type==READ);
            assert(a->count==2 && savage_ddx_state(d)==SAVAGE_DDX_ACTIVE);
        }
        assert(!savage_ddx_close(d));free(storage);checked++;
    }
    free(a);
    printf("Savage DDX: fx-hlblack 5333:8c2e display start (SavageDoAdjustFrame, S3_SUPERSAVAGE IGA1, untiled): MM81C0=80000000 then MM81C4=row*pitch for 640x480, 800x600 and 1024x768 at 16/32 bpp, with and without panel expansion, home restores 0, readback equal; no other register written (%u cases) PASS\n",checked);
}
/* fx-panelbios: the T23's video BIOS with its own panel state off (boot 77).
 * Every 4F02h it performs programs SR31 bit 4 (the flat panel) from that
 * state; 4F14h/0103h answers its device set and 4F14h/0003h changes it.
 * The service wraps each call exactly as biosvm.c ddx_int10 does
 * (ciuki_panel_guard_begin/end with the 4F14h callback), so the upstream
 * SavageSetVESAMode sequence (0103h, 0001h, 4F02h) runs unchanged. */
static struct { struct model *m; int lcd_on; unsigned devices,sets,mode_sets,records; uint16_t refuse,last_set;
    struct ciuki_panel_fix fix; } panel_bios;
static uint8_t panel_vin(void *p,uint16_t port) { return vin(p,port); }
static void panel_vout(void *p,uint16_t port,uint8_t v) { vout(p,port,v); }
static void panel_bios_firmware(struct savage_ddx_int10 *r)
{
    struct model *m=panel_bios.m;
    if (r->ax==0x4f14 && r->bx==panel_bios.refuse) { r->ax=0x014f;return; }
    if (r->ax==0x4f14 && r->bx==0x0103) r->cx=(uint16_t)panel_bios.devices;
    if (r->ax==0x4f14 && r->bx==0x0003) {
        panel_bios.sets++;panel_bios.last_set=r->cx;panel_bios.devices=r->cx&0xf;
        panel_bios.lcd_on=!!(r->cx&2);if (panel_bios.lcd_on) m->sr[0x31]|=0x10;
    }
    if (r->ax==0x4f02) {
        panel_bios.mode_sets++;
        m->sr[0x31]=(uint8_t)(panel_bios.lcd_on ? m->sr[0x31]|0x10 : m->sr[0x31]&~0x10);
    }
    r->ax=0x004f;
}
static int panel_s3(void *ctx,uint16_t function,uint16_t *cx,uint16_t *ax)
{
    struct savage_ddx_int10 r={.num=0x10,.ax=0x4f14,.bx=function,.cx=*cx};
    int e=record(ctx,BIOS,r.ax,r.bx,r.cx,0);if (e) return e;
    panel_bios_firmware(&r);*cx=r.cx;*ax=r.ax;return 0;
}
static int panel_int10(void *p,struct savage_ddx_int10 *r)
{
    struct model *m=p;
    int e=record(m,BIOS,r->ax,r->bx,r->cx,r->di);
    if (e) return e;
    const struct ciuki_panel_io io={m,panel_vin,panel_vout};
    struct ciuki_panel_guard g={0};
    int guarded=ciuki_panel_mode_call(r->num,r->ax,r->dx);
    if (guarded) ciuki_panel_guard_begin(&io,&g);
    panel_bios_firmware(r);
    if (guarded) {
        const struct ciuki_panel_bios s3={m,panel_s3};
        struct ciuki_panel_fix f;
        /* As biosvm.c panel_restore: record every change (round 2). */
        if (ciuki_panel_guard_changed(&g,ciuki_panel_guard_end(&io,&s3,&g,&f))) { panel_bios.fix=f;panel_bios.records++; }
    }
    return 0;
}
/* bios_lcd: the BIOS's own panel state is on (the boot sync told it); with
 * dark, the panel was switched off by SR31 alone (SavageDPMS, savagefb_blank,
 * the screen blanking) and every 4F02h of the BIOS lights it again. */
static void panel_bios_case_lcd(int refuse,int dark,int bios_lcd,const char *what)
{
    struct model *m=malloc(sizeof(*m));assert(m);
    init_model(m,0x8c2e,false); /* SuperSavage/IXC, the T23's 5333:8c2e */
    m->cr[0][0x6b]=2;m->sr[0x31]=dark ? 0x0c : 0x1c; /* LCD active; the boot lit (or not) its output */
    panel_bios.m=m;panel_bios.lcd_on=bios_lcd;panel_bios.devices=bios_lcd ? 2 : 0;
    panel_bios.sets=panel_bios.mode_sets=panel_bios.records=0;
    panel_bios.refuse=refuse ? 0x0003 : 0;panel_bios.last_set=0;
    struct savage_ddx_config c=config(0x8c2e);
    struct savage_ddx_bios_mode bm[3];
    for(unsigned i=0;i<3;i++){struct savage_ddx_mode x=mode(i);bm[i]=(struct savage_ddx_bios_mode){x.HDisplay,x.VDisplay,(uint16_t)(0x100+i),2,{60,75}};}
    c.bios_modes=bm;c.bios_mode_count=3;c.use_bios=true;
    struct savage_ddx_services sv=services(m);sv.int10=panel_int10;
    void *storage=calloc(1,savage_ddx_context_bytes());assert(storage);
    struct savage_ddx *d=NULL;
    assert(!savage_ddx_open(storage,savage_ddx_context_bytes(),&c,&sv,&d));
    struct savage_ddx_mode x=mode(2);
    assert(!savage_ddx_screen_init(d,&x,16)); /* SavageSetVESAMode: 4F14h/0103h, 0001h, 4F02h */
    assert(panel_bios.mode_sets==1);
    if (dark && bios_lcd) {
        /* Round 2: the 4F02h lit it from the BIOS state; switched off again. */
        assert(!(m->sr[0x31]&0x10) && !panel_bios.sets && panel_bios.records==1);
        assert(panel_bios.fix.power.action==CIUKI_PANEL_DISABLED && panel_bios.fix.method==CIUKI_PANEL_METHOD_REGISTER);
    } else if (dark) {
        assert(!(m->sr[0x31]&0x10) && !panel_bios.sets && !panel_bios.records);
    } else {
        assert(m->sr[0x31]&0x10);
        assert(panel_bios.records==1 && panel_bios.fix.power.action==CIUKI_PANEL_ENABLED);
        if (refuse) assert(panel_bios.fix.method==CIUKI_PANEL_METHOD_REGISTER && panel_bios.fix.bios_ax==0x014f && !panel_bios.lcd_on);
        else assert(panel_bios.fix.method==CIUKI_PANEL_METHOD_BIOS && panel_bios.sets==1 && panel_bios.last_set==2 &&
            panel_bios.fix.devices_old==0 && panel_bios.fix.devices_new==2 && panel_bios.lcd_on);
    }
    /* A later mode change of the game (SwitchMode -> SavageModeInit ->
     * SavageSetVESAMode, another 4F02h). */
    unsigned records=panel_bios.records,sets=panel_bios.sets;
    x=mode(1);
    assert(!savage_ddx_switch_mode(d,&x,16));
    assert(panel_bios.mode_sets==2);
    if (dark && bios_lcd) assert(!(m->sr[0x31]&0x10) && !panel_bios.sets && panel_bios.records==records+1 &&
        panel_bios.fix.power.action==CIUKI_PANEL_DISABLED);
    else if (dark) assert(!(m->sr[0x31]&0x10) && !panel_bios.sets && !panel_bios.records);
    else if (refuse) assert((m->sr[0x31]&0x10) && panel_bios.records==records+1 && panel_bios.fix.method==CIUKI_PANEL_METHOD_REGISTER);
    else assert((m->sr[0x31]&0x10) && panel_bios.records==records && panel_bios.sets==sets); /* the BIOS now keeps it */
    /* The native return: upstream LeaveVT restores the saved desktop
     * registers (SavageSave leaves mode 0, so SavageWriteMode takes the
     * register path; CR31 bit 3 set, no SavageSetTextMode). SR31 is not in
     * that list: a panel the BIOS darkened at ScreenInit stayed dark on the
     * T23 (boot 77, native-return). With the guard it was relit there and
     * the return keeps it. */
    records=panel_bios.records;
    assert(!savage_ddx_leave_vt(d));
    assert(panel_bios.mode_sets==2 && panel_bios.records==records);
    assert(dark ? !(m->sr[0x31]&0x10) : !!(m->sr[0x31]&0x10));
    assert(!savage_ddx_close(d));
    free(storage);free(m);
    printf("Savage DDX fx-panelbios: %s PASS\n",what);
}
static void panel_bios_case(int refuse,int dark,const char *what) { panel_bios_case_lcd(refuse,dark,0,what); }
static void panel_bios_cases(void)
{
    panel_bios_case(0,0,"BIOS with the panel off: ScreenInit relights it through 4F14h/0003h, SwitchMode and LeaveVT keep it lit");
    panel_bios_case(1,0,"4F14h/0003h refused: SR31 register fallback after ScreenInit and SwitchMode, LeaveVT keeps it");
    panel_bios_case(0,1,"panel dark before the mode set (DPMS off): left dark, no 4F14h/0003h");
    panel_bios_case_lcd(0,1,1,"round 2: panel dark (DPMS off by SR31) while the BIOS has the LCD on: ScreenInit and SwitchMode light it, the guard switches it off again by register, LeaveVT keeps it dark");
}
int main(void) { setvbuf(stdout,NULL,_IONBF,0);clocks();cases();failures();catalogue_outputs();duoview();mmio_enable_order();palette_dri();shared_services();exa_hooks();ix_panel_flip();panel_bios_cases();return 0; }
