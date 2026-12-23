/* Actual VIA Probe/PreInit through the generation-owned source boundary.
 * SPDX-License-Identifier: MIT */
#include "config.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#include "xddx.h"
#include "chrome_port.h"
#include "via_driver.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned allocated,fail_alloc,live,maps,fail_map,unmaps;
static unsigned screen_allocs,fail_screen_alloc,stop_calls;
static bool stop_busy;
static uint64_t generation=7,clock_us;
static uint8_t seq[256],crtc[256],seq_index,crtc_index;
static uint32_t registers[0xd000/4];
static uint16_t modeled_gpu_device=0x3108;
static bool lease(void *ctx,uint64_t epoch) { (void)ctx;return epoch==generation; }
static void *allocate(void *ctx,size_t n)
{
    (void)ctx;
    if(xddx_current && xddx_current->screens[0].preinit && !xddx_current->screens[0].open &&
        ++screen_allocs==fail_screen_alloc)return NULL;
    if(++allocated==fail_alloc)return NULL;void *p=calloc(1,n);if(p)live++;return p;
}
static void release(void *ctx,void *p,size_t n)
{ (void)ctx;(void)n;assert(live);live--;free(p); }
static int map(void *ctx,enum xddx_map_kind kind,uint64_t at,uint32_t bytes,void **out)
{
    (void)ctx;*out=NULL;maps++;
    assert((kind==XDDX_MAP_REGISTERS &&
            ((at==0xd0000000 && bytes==0xd000) || (at==0xd0200000 && bytes==0x200000))) ||
           (kind==XDDX_MAP_FRAMEBUFFER && at==0xe0000000 && bytes==8*1024*1024) ||
           (kind==XDDX_MAP_VGA && at==0xa0000 && bytes==65536));
    if(maps==fail_map)return -12;
    *out=malloc(bytes);return *out?0:-12;
}
static void unmap(void *ctx,enum xddx_map_kind kind,void *p,uint32_t bytes)
{ (void)ctx;(void)kind;(void)bytes;unmaps++;free(p); }
static uint32_t reg_read(void *ctx,uint32_t offset,unsigned width)
{ (void)ctx;(void)offset;(void)width;assert(0);return 0; }
static void reg_write(void *ctx,uint32_t offset,unsigned width,uint32_t v)
{ (void)ctx;(void)offset;(void)width;(void)v;assert(0); }
/* fx-chromerec Part 10 (review r7 findings 5-6): one register access
 * faults inside VIALeaveVT's register-only tail run by the return unwind
 * (chrome_port_vt_unwind: AWAY, recovering, native_vt_entering), or inside
 * a refused EnterVT's saves (AWAY, entering, not recovering). The access is
 * dropped and the server records the fault, as a refused native access
 * does. dac_writes counts colormap writes (CMapEnterVT's LoadPalette). */
static bool unwind_fault_once,enter_save_fault_once;
static unsigned dac_writes;
static bool chrome_fault_point(bool unwind)
{
    if (!xddx_current || !xddx_current->current || !xddx_current->current->scrn ||
        !xddx_current->current->scrn->driverPrivate || xddx_current->state!=XDDX_AWAY) return false;
    VIAPtr via=VIAPTR(xddx_current->current->scrn);
    if (!via->native_vt_entering || xddx_current->recovering!=unwind) return false;
    bool *once=unwind ? &unwind_fault_once : &enter_save_fault_once;
    if (!*once) return false;
    *once=false;
    if (!xddx_current->fault) xddx_current->fault=unwind ? "test_unwind_fault" : "test_enter_save_fault";
    return true;
}
static uint8_t port_in(void *ctx,uint16_t p)
{
    (void)ctx;
    if(chrome_fault_point(false))return 0xff;
    if(p==0x3c5) {
        /* No DDC/TV slaves: released open-drain pins read high (NACK). */
        if(seq_index==0x26 || seq_index==0x31)
            return (seq[seq_index]&~0x0c)|((seq[seq_index]>>2)&0x0c);
        if(seq_index==0x2c)return seq[seq_index]|0x0c;
        return seq[seq_index];
    }
    if(p==0x3d5)return crtc[crtc_index];
    return p==0x3cc?1:p==0x3c2?0x20:0; /* analog load present */
}
static void port_out(void *ctx,uint16_t p,uint8_t v)
{
    (void)ctx;
    if(chrome_fault_point(true))return;
    if(p==0x3c9)dac_writes++;
    if(p==0x3c4)seq_index=v;
    else if(p==0x3c5)seq[seq_index]=v;
    else if(p==0x3d4)crtc_index=v;
    else if(p==0x3d5)crtc[crtc_index]=v;
}
#ifdef CHROME_DRI_KERNEL
static bool chrome_model_register(uint64_t at)
{
    return (at>=0xd0000400 && at<0xd0000800) ||
        (at>=0xd00003c0 && at<=0xd00003cc) || (at>=0xd00013c0 && at<=0xd00013cc)
#ifdef CHROME_REAL_PLATFORM
        /* Production via_platform.c reaches the PCI DMA engines through this
         * engine I/O (Linux via_dri1.c VIA_PCI_DMA_MAR0..PTR, 0xe40-0xea0):
         * the original LeaveVT DMA_BLIT runs on the modeled engines. */
        || (at>=0xd0000e40 && at<0xd0000ea4)
#endif
        ;
}
#endif
static int physical_read(void *ctx,uint64_t at,unsigned width,uint32_t *v)
{
    (void)ctx;assert((width==8 || width==16 || width==32) && at>=0xd0000000 && at+width/8<=0xd000d000);
    if(width==8 && at>=0xd0008000 && at<0xd0009000) {
        *v=port_in(ctx,(uint16_t)(at-0xd0008000));return 0;
    }
    *v=0;memcpy(v,(uint8_t *)registers+(at-0xd0000000),width/8);
#ifdef CHROME_DRI_KERNEL
    if(width==32 && chrome_model_register(at)) {
        extern uint32_t uc_replay_register_read(uint32_t);
        *v=uc_replay_register_read(at-0xd0000000);return 0;
    }
#endif
    if(at==0xd0000400)*v=0x20000;
    if(at==0xd0000298)*v=0;
    return 0;
}
static int physical_write(void *ctx,uint64_t at,unsigned width,uint32_t v)
{
    (void)ctx;assert((width==8 || width==16 || width==32) && at>=0xd0000000 && at+width/8<=0xd000d000);
    if(width==8 && at>=0xd0008000 && at<0xd0009000) {
        port_out(ctx,(uint16_t)(at-0xd0008000),(uint8_t)v);return 0;
    }
    memcpy((uint8_t *)registers+(at-0xd0000000),&v,width/8);
#ifdef CHROME_DRI_KERNEL
    if(width==32 && chrome_model_register(at)) {
        extern void uc_replay_register_write(uint32_t,uint32_t);
        uc_replay_register_write(at-0xd0000000,v);
    }
#endif
    return 0;
}
static int quiesce(void *ctx)
{ (void)ctx;stop_calls++;return stop_busy?-16:0; /* model has no pending DMA */ }
static void message(void *ctx,const char *format,va_list args)
{ (void)ctx;vfprintf(stderr,format,args); }
static uint64_t now(void *ctx) {
    (void)ctx;
#ifdef CHROME_DRI_KERNEL
    extern void uc_replay_progress(unsigned);
    uc_replay_progress(1);
#endif
    return ++clock_us;
}
static void delay(void *ctx,unsigned us) { (void)ctx;clock_us+=us; }
static int pci_at(void *ctx,unsigned i,struct xddx_pci_function *p)
{
    (void)ctx;
    static const struct xddx_pci_function functions[]={
        {.vendor_id=0x1106,.device_id=0x3188,.device_class=0x060000},
        {.function=3,.vendor_id=0x1106,.device_id=0x3205,.device_class=0x060000},
        {.device=1,.vendor_id=0x1106,.device_id=0xb188,.device_class=0x060400},
        {.bus=1,.vendor_id=0x1106,.device_id=0x3108,.device_class=0x030000}
    };
    if(i>=sizeof(functions)/sizeof(*functions))return -2;
    *p=functions[i];if(i==3)p->device_id=modeled_gpu_device;return 0;
}
static int pci_read(void *ctx,uint8_t bus,uint8_t dev,uint8_t fn,unsigned offset,uint32_t *v)
{
    (void)ctx;*v=0;
    if(bus==0 && dev==1 && fn==0) {
        if(offset==0x0c)*v=1u<<16;
        if(offset==0x18)*v=0x00010100;
        return 0;
    }
    if(bus==0 && dev==0 && (fn==0 || fn==3)) {
        if(offset==0xa0 && fn==3)*v=0x3000;
        return 0;
    }
    if(bus==1 && dev==0 && fn==0)return 0;
    return -19;
}
static const struct chrome_platform platform={
    .generation=7,.lease_valid=lease,
    .services={.alloc=allocate,.free=release,.map=map,.unmap=unmap,
        .reg_read=reg_read,.reg_write=reg_write,.port_in=port_in,.port_out=port_out,
        .physical_read=physical_read,.physical_write=physical_write,
        .now_us=now,.delay_us=delay,.pci_at=pci_at,.pci_read=pci_read,.gpu_quiesce=quiesce,.log=message}
};
static const struct xddx_pci pci={.vendor=0x1106,.device=0x3108,.primary=true,.bus=1,
    .bar0=0xe0000000,.bar={0xe0000000,0xd0000000},.bar_bytes={8*1024*1024,4*1024*1024}};
int main(void)
{
    struct chrome_port *p=(void *)1;
    struct xddx_pci unknown=pci;unknown.device=0xffff;
    assert(chrome_port_open(&unknown,&platform,NULL,0,&p)==-19 && !p && !live);
    for(unsigned cut=1;cut<=2;cut++) {
        fail_alloc=allocated+cut;
        assert(chrome_port_open(&pci,&platform,NULL,0,&p)==-12 && !p && !live);
    }
    fail_alloc=0;
    assert(!chrome_port_open(&pci,&platform,NULL,0,&p) && p);
    unsigned baseline=live,requests=allocated;
    generation++;
    const struct xddx_layout layout={32,24,640};const struct xddx_mode mode={640,480,60};
    assert(chrome_port_enter(p,&layout,&mode)==-116);
    assert(chrome_port_leave(p)==-116 && chrome_port_close(p)==-116 && chrome_port_sync(p)==-116);
    assert(chrome_port_fill(p,0,0,1,1,0)==-116 && chrome_port_copy(p,0,0,1,1,1,1)==-116);
    assert(chrome_port_destroy(p)==-116 && live==baseline && allocated==requests && !maps);
    generation--;assert(!chrome_port_destroy(p) && !live);
    for(unsigned cut=1;cut<=3;cut++) {
        maps=unmaps=0;fail_map=cut;
        assert(!chrome_port_open(&pci,&platform,NULL,0,&p));
        assert(chrome_port_enter(p,&layout,&mode)<0);
        assert(maps==cut && unmaps==cut-1);
        assert(!chrome_port_destroy(p) && !live && !xddx_current);
    }
    maps=unmaps=0;fail_map=0;
    assert(!chrome_port_open(&pci,&platform,NULL,0,&p));
    for(unsigned cycle=0;cycle<3;cycle++) {
        assert(!chrome_port_enter(p,&layout,&mode));
        assert(xddx_current->current->exa && xddx_current->current->cursor);
        assert(!chrome_port_copy(p,0,0,4,4,8,8));
        assert(!chrome_port_sync(p));
        assert(!chrome_port_leave(p));
        assert(xddx_current->state==XDDX_AWAY);
        assert(!chrome_port_enter(p,&layout,&mode));
        assert(!chrome_port_close(p));
        assert(maps==unmaps);
    }
    assert(!chrome_port_destroy(p) && !live && maps==unmaps);
    for(unsigned cut=1;cut<=12;cut++) {
        maps=unmaps=screen_allocs=0;
        assert(!chrome_port_open(&pci,&platform,NULL,0,&p));
        fail_screen_alloc=cut;
        int e=chrome_port_enter(p,&layout,&mode);
        fail_screen_alloc=0;
        if(e && xddx_current->current && xddx_current->current->failed_start) {
            unsigned held=live,retired=unmaps;
            stop_busy=TRUE;
            assert(chrome_port_close(p)==-16 && live==held && unmaps==retired);
            stop_busy=FALSE;
            assert(!VIAPTR(xddx_current->current->scrn)->native_vt_failed);
        }
        assert(!chrome_port_close(p));
        assert(!chrome_port_enter(p,&layout,&mode));
        assert(!chrome_port_close(p));
        assert(!chrome_port_destroy(p) && !live && maps==unmaps);
    }
    puts("OpenChrome actual Probe/PreInit boundary: real BDF, unknown ID, OOM, stale lease refusal and all three mapping rollback cuts PASS");
    puts("OpenChrome whole UMS generations: PreInit/ScreenInit, EXA/ARGB cursor, copy, LeaveVT/EnterVT/CloseScreen repeated three times with balanced mapping/arena lifetime PASS");
    assert(stop_calls);
    puts("OpenChrome early ScreenInit allocation cuts: stop refusal retains resources; proven-stop abort calls actual CloseScreen and balances maps/allocations PASS");
}
