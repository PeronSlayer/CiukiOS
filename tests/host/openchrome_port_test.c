/* Actual VIA Probe/PreInit through the generation-owned source boundary.
 * SPDX-License-Identifier: MIT */
#include "config.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#include "xddx.h"
#include "chrome_port.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static unsigned allocated,fail_alloc,live,maps,fail_map,unmaps;
static uint64_t generation=7,clock_us;
static bool lease(void *ctx,uint64_t epoch) { (void)ctx;return epoch==generation; }
static void *allocate(void *ctx,size_t n)
{ (void)ctx;if(++allocated==fail_alloc)return NULL;void *p=calloc(1,n);if(p)live++;return p; }
static void release(void *ctx,void *p,size_t n)
{ (void)ctx;(void)n;assert(live);live--;free(p); }
static int map(void *ctx,enum xddx_map_kind kind,uint64_t at,uint32_t bytes,void **out)
{
    (void)ctx;*out=NULL;maps++;
    assert((kind==XDDX_MAP_REGISTERS &&
            ((at==0xd0000000 && bytes==0xd000) || (at==0xd0200000 && bytes==0x200000))) ||
           (kind==XDDX_MAP_FRAMEBUFFER && at==0xe0000000 && bytes==8*1024*1024));
    if(maps==fail_map)return -12;
    *out=malloc(bytes);return *out?0:-12;
}
static void unmap(void *ctx,enum xddx_map_kind kind,void *p,uint32_t bytes)
{ (void)ctx;(void)kind;(void)bytes;unmaps++;free(p); }
static uint32_t reg_read(void *ctx,uint32_t offset,unsigned width)
{ (void)ctx;(void)offset;(void)width;assert(0);return 0; }
static void reg_write(void *ctx,uint32_t offset,unsigned width,uint32_t v)
{ (void)ctx;(void)offset;(void)width;(void)v;assert(0); }
static uint8_t port_in(void *ctx,uint16_t p) { (void)ctx;return p==0x3cc?1:0; }
static void port_out(void *ctx,uint16_t p,uint8_t v) { (void)ctx;(void)p;(void)v; }
static int physical_read(void *ctx,uint64_t at,unsigned width,uint32_t *v)
{ (void)ctx;(void)at;(void)width;(void)v;assert(0);return -5; }
static int physical_write(void *ctx,uint64_t at,unsigned width,uint32_t v)
{ (void)ctx;(void)at;(void)width;(void)v;assert(0);return -5; }
static uint64_t now(void *ctx) { (void)ctx;return ++clock_us; }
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
    *p=functions[i];return 0;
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
        .now_us=now,.delay_us=delay,.pci_at=pci_at,.pci_read=pci_read}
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
    puts("OpenChrome actual Probe/PreInit boundary: real BDF, unknown ID, OOM, stale lease refusal and all three mapping rollback cuts PASS");
}
