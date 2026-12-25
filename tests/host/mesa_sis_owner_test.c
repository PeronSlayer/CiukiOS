/* SPDX-License-Identifier: MIT. Production dispatcher/module/owner.
 * This independent MMIO observer proves containment and exact byte order,
 * not hardware raster precision or queue timing. */
#include <ciuki/kernel.h>
#include <ciuki/fbdev.h>
#include "src/kernel/drivers/video/sis/sis3d.h"
#include "src/kernel/drivers/video/sis/mesa_drm.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
static struct {
    uint8_t *vram,module;
    uint32_t regs[0x10000/4],seen[0x10000/4];
    unsigned locks,allocations,writes,blits,credits;
    uint64_t clock;
    bool wedged;
} hw;
static void *allocate(void *p,size_t n) { (void)p;assert(!hw.locks);void *a=calloc(1,n);if(a) hw.allocations++;return a; }
static void release(void *p,void *a) { (void)p;assert(!hw.locks);if(a) { assert(hw.allocations);hw.allocations--;free(a); } }
static uint64_t now(void *p) { (void)p;return ++hw.clock; }
static uint32_t read_io(void *p,unsigned r,unsigned bits) {
    (void)p;
    if(r==0x8240) { hw.credits=256;return hw.wedged?256:0xe0000100; }
    uint32_t value=hw.regs[(r&~3u)/4]>>((r&3u)*8);return bits==16?value&65535:value;
}
static void write_io(void *p,unsigned r,unsigned bits,uint32_t v) {
    (void)p;assert(hw.locks && hw.credits>20);hw.credits--;hw.writes++;
    if(r==0x8240) { assert(v==UINT32_MAX);hw.blits++;memcpy(hw.seen,hw.regs,sizeof(hw.seen));return; }
    if(r==0x8b50 || r==0x8b60) { assert((r==0x8b50 && bits==8 && v==255) || (r==0x8b60 && bits==32 && v==UINT32_MAX));return; }
    assert(bits==16 || (bits==32 && !(r&3)));
    if(bits==16) { unsigned shift=(r&2)*8;hw.regs[r/4]=(hw.regs[r/4]&~(65535u<<shift))|(v<<shift); }
    else hw.regs[r/4]=v;
}
static uint8_t index_read(void *p,bool cr,uint8_t r) { (void)p;assert(!cr && r==0x1e);return hw.module; }
static void index_write(void *p,bool cr,uint8_t r,uint8_t v) { (void)p;assert(hw.locks && !cr && r==0x1e);hw.module=v; }
static void drain(void *p) { (void)p; }
static int enter(void *p,uint32_t generation) { (void)p;assert(generation==42 && !hw.locks);hw.locks++;return 0; }
static void leave(void *p) { (void)p;assert(hw.locks==1);hw.locks--; }
static uint32_t memory_read(void *p,uint32_t at,unsigned n) { (void)p;assert(hw.locks && at>=0x100000 && at+n<=0x1000000);uint32_t v=0;memcpy(&v,hw.vram+at,n);return v; }
static void memory_write(void *p,uint32_t at,uint32_t v,unsigned n) { (void)p;assert(hw.locks && at>=0x100000 && at+n<=0x1000000);memcpy(hw.vram+at,&v,n); }
/* fx-gpuhist round 25 (lead decision 3): the same owner on an R5G6B5 16 bpp desktop. Mesa 7.11.2 sis_screen.c
 * sisFillInModes(psp, bytesPerPixel * 8) builds GL_UNSIGNED_SHORT_5_6_5 visuals at 16 bpp; sis_alloc.c
 * sisAllocBackbuffer / sisAllocZStencilBuffer pitch ALIGNMENT(w * cpp, 4); sis_screen.c sisCopyBuffer's blit
 * REG_SRC_PITCH | BLIT_DEPTH_16 for cpp 2. An odd client width proves the pitch alignment. */
static void desktop16(void) {
    memset(hw.vram,0x7d,0x1000000);memset(hw.seen,0,sizeof(hw.seen));
    struct sis_engine engine={.generation=SIS_300,.active=true,.cpu_safe=true,
        .io={NULL,read_io,write_io,index_read,index_write,now,drain,NULL},
        .fb={.present=true,.mapped=hw.vram,.red_size=5,.red_pos=11,.green_size=6,.green_pos=5,.blue_size=5,.generation=42,
             .width=640,.height=480,.bpp=16,.pitch=1280,.size=640*480*2}};
    struct sis3d_device device={.engine=&engine,.heap={0x100000,0xf00000},.generation=42,
        .mode_width=640,.mode_height=480,.qualified=true,.minimum_passed=true,.fullsize_qualified=true,.perspective_qualified=true,
        .memory={NULL,memory_read,memory_write,enter,leave}};
    struct render3d_service *s=calloc(1,sizeof(*s));assert(s);
    s->backend=sis3d_backend();s->device=&device;s->generation=42;s->admission=true;
    s->heap_first=device.heap.first;s->heap_end=device.heap.first+device.heap.bytes;
    s->host=(struct render3d_host){.alloc=allocate,.free=release};
    assert(s->backend->qualified(&device,42));
    struct ciuki_drm_info info;
    /* A 32-bit client on the 16 bpp desktop: refused before any layout (no conversion at PRESENT). */
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_QUERY,.token=4,.generation=42,.width=637,.height=480,
        .format=32,.levels=24,.bytes=sizeof(info)};
    assert(drm_dispatch(s,10,&a,&info,sizeof(info),&engine.fb,true)==-EOPNOTSUPP && !hw.allocations);
    a.format=16;a.levels=16;
    assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&engine.fb,true) && !hw.allocations);
    assert(info.driver==3 && info.color_bits==16 && info.depth_bits==16 && info.color_pitch==1276 && info.depth_pitch==1276);
    a.kind=CIUKI_DRM_OPEN;
    assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&engine.fb,true) && a.context);
    assert(info.color_pitch==1276 && !(info.back&4095) && info.back-info.front>=1276u*480u+20u);
    /* A linear upload across a row boundary of the padded 16-bit plane (row 1274 bytes, pitch 1276): the client's view is
     * row-linear (sdk/mesa device.c spans_planes), the owner maps it onto the pitch, the two pad bytes stay untouched. */
    {   uint8_t data[24],back[24];for(unsigned i=0;i<24;i++) data[i]=(uint8_t)(0x30+i);
        a.kind=CIUKI_DRM_UPLOAD;a.bytes=24;a.resource=1274-9;a.format=CIUKI_DRM_BACK;
        assert(!drm_dispatch(s,10,&a,data,24,&engine.fb,true));
        assert(!memcmp(hw.vram+info.back+1274-9,data,9) && hw.vram[info.back+1274]==0 && hw.vram[info.back+1275]==0 &&
               !memcmp(hw.vram+info.back+1276,data+9,15) && hw.vram[info.back+1276+15]==0);
        a.kind=CIUKI_DRM_READ;memset(back,0,sizeof back);
        assert(!drm_dispatch(s,10,&a,back,24,&engine.fb,true) && !memcmp(back,data,24));
        a.resource=640*2*480-4;a.bytes=8;   /* past the row-linear end of the plane: refused */
        a.kind=CIUKI_DRM_UPLOAD;assert(drm_dispatch(s,10,&a,data,8,&engine.fb,true)==-EINVAL);
        a.format=0; }
    /* A 16-bit fill of the back plane (sis_clear.c BLIT_DEPTH_16, destination pitch the plane's). */
    struct { uint32_t count,reserved;struct cm_sis_pair pairs[8]; } b={8,0,{
        {0x8204,0x80000000},{0x820c,0},{0x8210,info.back},{0x8214,(480u<<16)|1276},
        {0x8218,(480u<<16)|637},{0x821c,0xf800},{0x823c,0x3f000},{0x8240,UINT32_MAX}}};
    a.kind=CIUKI_DRM_CONTROL;a.resource=CM_SIS_SUBMIT;a.format=0;a.bytes=sizeof(b);
    unsigned blits=hw.blits,writes=hw.writes;
    b.pairs[0].value=0xc0000000;   /* the 32-bit form on a 16-bit plane: refused by the verifier */
    assert(drm_dispatch(s,10,&a,&b,sizeof(b),&engine.fb,true)==-EINVAL && hw.writes==writes);
    b.pairs[0].value=0x80000000;b.pairs[3].value=(480u<<16)|1274;   /* the unaligned pitch w * 2 */
    assert(drm_dispatch(s,10,&a,&b,sizeof(b),&engine.fb,true)==-EINVAL && hw.writes==writes);
    b.pairs[3].value=(480u<<16)|1276;
    assert(!drm_dispatch(s,10,&a,&b,sizeof(b),&engine.fb,true) && hw.blits==blits+1);
    /* The full-screen present: BLIT_DEPTH_16 with the plane's pitch, the scanout's 1280-byte pitch. */
    a.kind=CIUKI_DRM_PRESENT;a.bytes=0;
    assert(!drm_dispatch(s,10,&a,NULL,0,&engine.fb,true) && hw.blits==blits+2);
    assert(hw.seen[0x8204/4]==(0x80000000u|1276u) && hw.seen[0x8214/4]==((480u<<16)|1280u) &&
           hw.seen[0x8218/4]==((480u<<16)|637u) && hw.seen[0x8200/4]==info.front && hw.seen[0x8210/4]==0);
    /* Another depth or a 5:5:5 screen is refused before any access. */
    writes=hw.writes;struct fb_device other=engine.fb;other.bpp=32;other.pitch=2560;
    assert(drm_dispatch(s,10,&a,NULL,0,&other,true) && hw.writes==writes);
    a.kind=CIUKI_DRM_CLOSE;assert(!drm_dispatch(s,10,&a,NULL,0,&engine.fb,true) && !s->drm && !hw.allocations && !hw.locks);
    engine.fb.green_size=5;engine.fb.red_pos=10;
    assert(!s->backend->qualified(&device,42));
    a.kind=CIUKI_DRM_QUERY;a.bytes=sizeof(info);
    assert(drm_dispatch(s,10,&a,&info,sizeof(info),&engine.fb,true) && !hw.allocations && hw.writes==writes);
    free(s);
    puts("SiS real owner on an R5G6B5 16 bpp desktop: qualified, 32-bit client refused, 16-bit QUERY/OPEN with the "
         "ALIGNMENT(w * 2, 4) pitch of an odd width, verified BLIT_DEPTH_16 fill (32-bit form and unaligned pitch refused), "
         "full-screen PRESENT as BLIT_DEPTH_16 to the 1280-byte scanout, another depth refused, 5:5:5 desktop not qualified PASS");
}
int main(void) {
    setbuf(stdout,NULL);
    hw.vram=malloc(0x1000000);assert(hw.vram);memset(hw.vram,0x7d,0x1000000);hw.module=0x40;
    struct sis_engine engine={.generation=SIS_300,.active=true,.cpu_safe=true,
        .io={NULL,read_io,write_io,index_read,index_write,now,drain,NULL},
        .fb={.present=true,.mapped=hw.vram,.red_size=8,.red_pos=16,.green_size=8,.green_pos=8,.blue_size=8,.generation=42,.width=640,.height=480,.bpp=32,.pitch=2560,.size=640*480*4}};
    struct sis3d_device device={.engine=&engine,.heap={0x100000,0xf00000},.generation=42,
        .mode_width=640,.mode_height=480,.qualified=true,.minimum_passed=true,.fullsize_qualified=true,.perspective_qualified=true,
        .memory={NULL,memory_read,memory_write,enter,leave}};
    struct render3d_service *s=calloc(1,sizeof(*s));assert(s);
    s->backend=sis3d_backend();s->device=&device;s->generation=42;s->admission=true;
    s->heap_first=device.heap.first;s->heap_end=device.heap.first+device.heap.bytes;
    s->host=(struct render3d_host){.alloc=allocate,.free=release};
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_OPEN,.token=4,.generation=42,.width=640,.height=480,
        .format=32,.levels=24,.bytes=sizeof(info)};
    assert(drm_dispatch(s,10,&a,&info,sizeof(info),&engine.fb,false)==-13 && !hw.allocations);
    int opened=drm_dispatch(s,10,&a,&info,sizeof(info),&engine.fb,true);if(opened) fprintf(stderr,"owner open error=%d qualified=%d\n",opened,s->backend->qualified(&device,42));assert(!opened);assert(info.driver==3 && a.context==1);
    assert(hw.vram[info.front]==0 && hw.vram[info.texture]==0 && hw.vram[0xfffff]==0x7d);
    uint8_t data[3]={1,2,3};a.kind=CIUKI_DRM_UPLOAD;a.bytes=3;a.resource=1;a.format=CIUKI_DRM_TEXTURE;
    assert(!drm_dispatch(s,10,&a,data,3,&engine.fb,true));
    assert(hw.vram[info.texture]==0 && !memcmp(hw.vram+info.texture+1,data,3) && hw.vram[info.texture+4]==0);
    memset(data,0,3);a.kind=CIUKI_DRM_READ;assert(!drm_dispatch(s,10,&a,data,3,&engine.fb,true) && data[0]==1 && data[2]==3);
    struct { uint32_t count,reserved;struct cm_sis_pair pairs[8]; } b={8,0,{
        {0x8204,0xc0000000},{0x820c,0},{0x8210,info.back},{0x8214,(480u<<16)|2560},
        {0x8218,(480u<<16)|640},{0x821c,0xffffffff},{0x823c,0x3f000},{0x8240,UINT32_MAX}}};
    uint32_t saved[0x10000/4];memcpy(saved,hw.regs,sizeof(saved));
    a.kind=CIUKI_DRM_CONTROL;a.resource=CM_SIS_SUBMIT;a.format=0;a.bytes=sizeof(b);
    unsigned writes=hw.writes;
    assert(drm_dispatch(s,11,&a,&b,sizeof(b),&engine.fb,true)==-13 && hw.writes==writes);
    a.token=5;assert(drm_dispatch(s,10,&a,&b,sizeof(b),&engine.fb,true)==-13 && hw.writes==writes);a.token=4;
    a.generation=43;assert(drm_dispatch(s,10,&a,&b,sizeof(b),&engine.fb,true)==-13 && hw.writes==writes);a.generation=42;
    b.pairs[7].reg=0x89e4;assert(drm_dispatch(s,10,&a,&b,sizeof(b),&engine.fb,true)==-22 && hw.writes==writes);b.pairs[7].reg=0x8240;
    assert(!drm_dispatch(s,10,&a,&b,sizeof(b),&engine.fb,true));assert(hw.blits==1 && !memcmp(saved,hw.regs,sizeof(saved)) && hw.module==0x40);
    a.kind=CIUKI_DRM_PRESENT;a.bytes=0;
    assert(!drm_dispatch(s,10,&a,NULL,0,&engine.fb,true) && hw.blits==2 && !memcmp(saved,hw.regs,sizeof(saved)));
    unsigned allocations=hw.allocations;engine.cpu_safe=false;a.kind=CIUKI_DRM_CLOSE;
    assert(drm_dispatch(s,10,&a,NULL,0,&engine.fb,true)==-5 && s->drm && hw.allocations==allocations);
    engine.cpu_safe=true;assert(!drm_dispatch(s,10,&a,NULL,0,&engine.fb,true));assert(!s->drm && !hw.allocations && !hw.locks);
    uint32_t end=s->heap_end;s->heap_end=64u*1024u*1024u;
    /* QUERY is a capability request, not the handle just closed. */
    a.kind=CIUKI_DRM_QUERY;a.context=0;a.format=32;a.levels=24;a.bytes=sizeof(info);
    assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&engine.fb,true));
    assert(info.heap_first+info.heap_bytes==CM_SIS_SHADOW_END && !hw.allocations);
    s->heap_end=end;
    a.kind=CIUKI_DRM_OPEN;a.format=32;a.levels=24;a.bytes=sizeof(info);
    assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&engine.fb,true));
    unsigned handle=a.context;allocations=hw.allocations;
    hw.vram[info.front-4]=0; /* A guard violation charges the whole owner. */
    a.kind=CIUKI_DRM_CLOSE;a.bytes=0;
    assert(drm_dispatch(s,10,&a,NULL,0,&engine.fb,true)==-5 && s->drm && hw.allocations==allocations);
    assert(device.lost && engine.quarantined && !engine.active);
    a.kind=CIUKI_DRM_OPEN;a.bytes=sizeof(info);
    assert(drm_dispatch(s,10,&a,&info,sizeof(info),&engine.fb,true)==-13);
    /* Test-only simulated cold reset to dispose the retained allocation.
     * Production has no such escape: a failed proof retains it. */
    uint32_t guard=0xa55ac33c;memcpy(hw.vram+info.front-4,&guard,4);
    device.lost=false;device.guard_offset=0;engine.quarantined=false;engine.active=true;
    device.qualified=device.fullsize_qualified=device.perspective_qualified=true;
    a.context=handle;a.kind=CIUKI_DRM_CLOSE;a.bytes=0;
    assert(!drm_dispatch(s,10,&a,NULL,0,&engine.fb,true) && !s->drm && !hw.allocations);
    free(s);desktop16();free(hw.vram);
    puts("SiS real owner: exclusive lease/pid/token/generation, heap zeroing, byte transfers, bad-tail zero writes, PIO sequence/shared-state restore, private PRESENT, failed-close retention, guard quarantine, 64 MiB reservation bound and complete retirement PASS");
}
