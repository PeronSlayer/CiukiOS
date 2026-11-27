/* Original umsPreInit/viaMapMMIO on the shared multi-aperture transport.
 * SPDX-License-Identifier: MIT */
#include "config.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#include "xddx.h"
#include "via_driver.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define REG_BASE UINT64_C(0xd0000000)
#define FB_BASE UINT64_C(0xe0000000)
static struct xddx port;
static ScrnInfoRec scrn;
static DevUnion privates[8];
static VIARec via;
static unsigned map_calls,fail_map,mapped,unmapped,writes,live;
static unsigned uma_code=0x30;
static bool p4m800,missing_host,missing_memory,read_failure;
static bool busy;
static unsigned status_reads;
static unsigned char ports[65536],seq[256],seq_index;
static uint64_t clock_us;
static void *allocate(void *ctx,size_t n){(void)ctx;void *p=calloc(1,n);if(p)live++;return p;}
static void release(void *ctx,void *p,size_t n){(void)ctx;(void)n;assert(live);live--;free(p);}
static int map(void *ctx,enum xddx_map_kind kind,uint64_t phys,uint32_t bytes,void **address)
{
    (void)ctx;map_calls++;*address=NULL;if(map_calls==fail_map)return -12;
    assert((kind==XDDX_MAP_REGISTERS && ((phys==REG_BASE && bytes==VIA_MMIO_REGSIZE) ||
        (phys==REG_BASE+VIA_MMIO_BLTBASE && bytes==VIA_MMIO_BLTSIZE))) ||
        (kind==XDDX_MAP_FRAMEBUFFER && phys==FB_BASE && bytes==via.videoRambytes));
    *address=malloc(bytes);assert(*address);mapped++;return 0;
}
static void unmap(void *ctx,enum xddx_map_kind kind,void *address,uint32_t bytes)
{ (void)ctx;(void)kind;(void)bytes;assert(mapped>unmapped);unmapped++;free(address); }
static uint8_t in(void *ctx,uint16_t p){(void)ctx;return p==0x3c5?seq[seq_index]:ports[p];}
static void out(void *ctx,uint16_t p,uint8_t v)
{ (void)ctx;if(p==0x3c4)seq_index=v;else if(p==0x3c5)seq[seq_index]=v;else ports[p]=v; }
static int read_phys(void *ctx,uint64_t at,unsigned width,uint32_t *value)
{
    if(at==REG_BASE+VIA_REG_STATUS && width==32) {
        status_reads++;*value=busy?(VIA_CMD_RGTR_BUSY|VIA_2D_ENG_BUSY|VIA_3D_ENG_BUSY_H5):VIA_VR_QUEUE_EMPTY;return 0;
    }
    assert(width==8 && at>=REG_BASE+0x8000 && at<REG_BASE+VIA_MMIO_REGSIZE);*value=in(ctx,at-REG_BASE-0x8000);return 0;
}
static int write_phys(void *ctx,uint64_t at,unsigned width,uint32_t value)
{ assert(width==8 && at>=REG_BASE+0x8000 && at<REG_BASE+VIA_MMIO_REGSIZE);writes++;out(ctx,at-REG_BASE-0x8000,value);return 0; }
static uint64_t now(void *ctx){(void)ctx;clock_us+=100000;return clock_us;}
static void delay(void *ctx,unsigned us){(void)ctx;clock_us+=us;}
static int at(void *ctx,unsigned index,struct xddx_pci_function *f)
{
    (void)ctx;
    if(!index) {
        if(missing_host)return -2;
        *f=(struct xddx_pci_function){.vendor_id=0x1106,.device_id=p4m800?0x0296:0x3123,.device_class=0x060000};return 0;
    }
    if(index==1 && !missing_memory) {
        *f=(struct xddx_pci_function){.function=3,.vendor_id=0x1106,.device_id=0x3205,.device_class=0x060000};return 0;
    }
    return -2;
}
static int config(void *ctx,uint8_t bus,uint8_t dev,uint8_t func,unsigned offset,uint32_t *value)
{
    (void)ctx;assert(!bus && !dev && (func==0 || func==3));
    assert((offset==0xe0 && !func) || (offset==0xa0 && func==3));
    *value=uma_code<<8;return read_failure?-5:0;
}
static const struct xddx_services services={.alloc=allocate,.free=release,.map=map,.unmap=unmap,
    .port_in=in,.port_out=out,.physical_read=read_phys,.physical_write=write_phys,.now_us=now,.delay_us=delay,
    .pci_at=at,.pci_read=config};
static const struct xddx_wait status_wait={VIA_REG_STATUS,32,true,VIA_VR_QUEUE_EMPTY,0,0};
static const struct xddx_wait *physical_wait(uint64_t address,unsigned width)
{ return address==REG_BASE+VIA_REG_STATUS && width==32?&status_wait:NULL; }
static const struct xddx_hooks hooks={.physical_wait=physical_wait};
static const struct xddx_driver test_driver={.hooks=&hooks};
static void setup(int chip)
{
    memset(&port,0,sizeof(port));memset(&scrn,0,sizeof(scrn));memset(privates,0,sizeof(privates));memset(&via,0,sizeof(via));
    memset(ports,0,sizeof(ports));memset(seq,0,sizeof(seq));seq_index=0;
    ports[0x3cc]=1;port.sv=&services;port.driver=&test_driver;port.alloc_owner=1;xddx_current=&port;
    port.pci.bar0=FB_BASE; /* status must be supervised through BAR1 */
    port.dev.regions[0].base_addr=FB_BASE;port.dev.regions[0].size=256u<<20;
    port.dev.regions[2]=port.dev.regions[0]; /* VX900's framebuffer BAR */
    port.dev.regions[1].base_addr=REG_BASE;port.dev.regions[1].size=4u<<20;
    port.screens[0].scrn=&scrn;port.screens[0].used=true;scrn.privates=privates;scrn.driverPrivate=&via;
    xf86Screens[0]=&scrn;scrn.pScreen=&port.screens[0].screen;
    scrn.confScreen=&port.screens[0].conf;scrn.confScreen->device=&port.screens[0].device;
    scrn.numEntities=1;scrn.entityList=&port.screens[0].entity;
    via.PciInfo=&port.dev;via.Chipset=chip;
    map_calls=mapped=unmapped=writes=0;
}
static void cleanup(void)
{
    if(via.MapBase)viaUnmapMMIO(&scrn);
    for(unsigned i=0;i<32;i++)assert(!port.maps[i].address);
    assert(mapped==unmapped);
    xddx_free_all();assert(!live);xddx_reset_server();xddx_current=NULL;
}
int main(void)
{
    /* Source-faithful bit decoding in all twelve release chipset cases. */
    for(int chip=VIA_CLE266;chip<VIA_LAST;chip++) {
        setup(chip);assert(umsPreInit(&scrn));
        unsigned expected=chip<=VIA_P4M800PRO?8192:32768;
        assert((unsigned)scrn.videoRam==expected && via.videoRambytes==expected*1024 && mapped==3);
        assert(via.MapBase && via.BltBase && via.FBBase && !port.fault && writes>0);
        status_reads=0;xddx_wait_begin();viaAccelSync(&scrn);assert(!port.fault && status_reads>0);
        assert(seq[0x10]&1);cleanup();
    }
    p4m800=true;setup(VIA_KM400);assert(umsPreInit(&scrn) && scrn.videoRam==8192);cleanup();p4m800=false;
    uma_code=0x70;setup(VIA_VX900);assert(umsPreInit(&scrn) && scrn.videoRam==(256<<10));cleanup();uma_code=0x30;
    for(fail_map=1;fail_map<=3;fail_map++) {
        setup(VIA_K8M800);assert(!umsPreInit(&scrn) && !via.MapBase && !via.BltBase && !via.FBBase);
        assert(map_calls==fail_map && mapped==fail_map-1 && !writes);cleanup();
    }
    fail_map=0;missing_host=true;setup(VIA_KM400);assert(!umsPreInit(&scrn) && !map_calls);cleanup();missing_host=false;
    missing_memory=true;setup(VIA_K8M800);assert(!umsPreInit(&scrn) && !map_calls);cleanup();
    p4m800=true;setup(VIA_KM400);assert(!umsPreInit(&scrn) && !map_calls);cleanup();p4m800=false;missing_memory=false;
    read_failure=true;setup(VIA_K8M800);assert(!umsPreInit(&scrn) && !map_calls && port.fault);cleanup();read_failure=false;
    for(int chip=VIA_CLE266;chip<=VIA_VX900;chip+=VIA_VX900-VIA_CLE266) {
        setup(chip);assert(umsPreInit(&scrn));busy=true;status_reads=0;xddx_wait_begin();viaAccelSync(&scrn);
        assert(port.fault && !strcmp(port.fault,"engine_timeout") && port.engine_timeouts==1 && status_reads<1024);
        unsigned before=writes;ViaSeqMask(VGAHWPTR(&scrn),0x10,0,1);assert(writes==before);
        /* The fixture supplies a stop proof by ending its fake engine before
         * cleanup. Production must retain the owner until its provider does. */
        busy=false;port.fault=NULL;cleanup();
    }
    puts("OpenChrome original UMA: 12 chipsets, P4M800 path, 256 MiB clamp, three-aperture mapping rollback and missing/failed PCI refusal PASS");
}
