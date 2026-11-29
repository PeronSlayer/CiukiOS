/* Read-only VIA UMA discovery through the production shared catalogue.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "shadow.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct xddx port;
static int live, allocations, fail, read_failure, catalogue_failure, ambiguous, malformed;
static unsigned reads, seen;
static const struct xddx_pci_function functions[]={
    {.bus=0,.device=0,.function=0,.vendor_id=0x1106,.device_id=0x3123,.device_class=0x060000},
    {.bus=0,.device=0,.function=3,.vendor_id=0x1106,.device_id=0x3205,.device_class=0x060000},
    {.bus=0,.device=1,.vendor_id=0x1106,.device_id=0xb091,.device_class=0x060400},
    {.bus=1,.device=0,.vendor_id=0x1106,.device_id=0x3122,.device_class=0x030000},
    {.bus=1,.device=1,.vendor_id=0x1106,.device_id=0xb092,.device_class=0x060400},
    {.bus=2,.device=0,.vendor_id=0x1234,.device_id=0x1111,.device_class=0x030000},
};
static void *allocate(void *ctx,size_t n)
{ (void)ctx;if(++allocations==fail)return NULL;void *p=malloc(n);if(p)live++;return p; }
static void release(void *ctx,void *p,size_t n)
{ (void)ctx;(void)n;assert(live>0);live--;free(p); }
static int at(void *ctx,unsigned i,struct xddx_pci_function *f)
{
    (void)ctx;seen++;
    if(catalogue_failure)return -5;
    if(i>=sizeof(functions)/sizeof(*functions))return -2;
    *f=functions[i];
    if(ambiguous && i==4)f->bus=0;
    if(malformed)f->function=8;
    return 0;
}
static int read_config(void *ctx,uint8_t bus,uint8_t dev,uint8_t func,unsigned offset,uint32_t *value)
{
    (void)ctx;assert(!(offset&3) && offset<256);reads++;*value=0xdeadbeef;
    if(read_failure)return -5;
    if(offset==0x18 && dev==1){*value=bus==0?0x00020100:0x00020201;return 0;}
    if(offset==0xe0 && bus==0 && !dev && !func){*value=0x00005000;return 0;}
    if(offset==0xa0 && bus==0 && !dev && func==3){*value=0x00006000;return 0;}
    return -19;
}
static int own_config(void *ctx,unsigned offset,uint32_t *value)
{ (void)ctx;(void)offset;*value=0xdeadbeef;return -5; }
static const struct xddx_services services={.alloc=allocate,.free=release,.pci_at=at,.pci_read=read_config,
    .config_read=own_config,.host_config_read=own_config};
extern int *xddx_errno_location(void);
extern void *xddx_mmap(void *,size_t,int,int,int,int64_t);
extern int xddx_munmap(void *,size_t);
static void option_tests(void)
{
    assert(!xf86IsPrimInitDone(0));xf86SetPrimInitDone(0);
    assert(xf86IsPrimInitDone(0) && !xf86IsPrimInitDone(1));
    xf86ClearPrimInitDone(0);assert(!xf86IsPrimInitDone(0));
    xf86SetPrimInitDone(-1);xf86SetPrimInitDone(32);assert(!port.primary_init_done);
    ScrnInfoRec scrn={0};port.screens[0].scrn=&scrn;
    int before=live;fail=allocations+1;assert(!xf86NewOption("MigrationHeuristic","greedy"));fail=0;
    assert(live==before && !xf86NewOption(NULL,"greedy"));
    pointer defaults=xf86NewOption("MigrationHeuristic","greedy");assert(defaults);
    xf86CollectOptions(&scrn,defaults);
    OptionInfoRec table[]={{.token=1,.name="MigrationHeuristic",.type=OPTV_STRING},{.token=-1}};
    xf86ProcessOptions(0,scrn.options,table);
    assert(!strcmp(xf86GetOptValString(table,1),"greedy"));
    const struct xddx_option options[]={{"MigrationHeuristic","smart"}};port.options=options;port.option_count=1;
    xf86ProcessOptions(0,scrn.options,table);assert(!strcmp(xf86GetOptValString(table,1),"smart"));
    port.options=NULL;port.option_count=0;port.screens[0].scrn=NULL;
    /* fx-ddxnouveau: mmap/munmap are the native DRM mappings (drm.c). Without
     * an open DRM file and without a recorded mapping both refuse with EINVAL
     * in this instance's errno slot. */
    assert(xddx_mmap(NULL,4096,3,1,0,0)==(void *)-1 && *xddx_errno_location()==22);
    assert(xddx_munmap((void *)1,4096)==-1 && *xddx_errno_location()==22);
    /* This incomplete Screen refuses setup; the unified server does provide
     * the checked packed updater for fully registered screens. */
    assert(!shadowSetup(&port.screens[0].screen) && shadowUpdatePackedWeak()==shadowUpdatePacked);
    struct xddx other={0};xddx_current=&other;
    assert(*xddx_errno_location()==0);
    assert(xddx_mmap(NULL,1,3,1,0,0)==(void *)-1 && *xddx_errno_location()==22);
    *xddx_errno_location()=5;xddx_current=&port;
    assert(*xddx_errno_location()==22);
}
int main(void)
{
    port.sv=&services;port.alloc_owner=1;port.dev.bus=1;xddx_current=&port;
    option_tests();
    xddx_free_all();assert(!live);
    assert(!pci_device_find_by_slot(1,0,0,0) && !pci_device_find_by_slot(0,256,0,0));
    assert(!pci_device_find_by_slot(0,0,32,0) && !pci_device_find_by_slot(0,0,0,8) && !seen);
    fail=allocations+1;assert(!pci_device_find_by_slot(0,0,0,0) && !live);fail=0;
    struct pci_device *host=pci_device_find_by_slot(0,0,0,0);
    struct pci_device *uma=pci_device_find_by_slot(0,0,0,3);
    assert(host && uma && host!=uma && host->device_id==0x3123 && uma->device_id==0x3205);
    assert(host==pci_device_find_by_slot(0,0,0,0));
    uint8_t byte=0;assert(!pci_device_cfg_read_u8(host,&byte,0xe1) && byte==0x50);
    assert(!pci_device_cfg_read_u8(uma,&byte,0xa1) && byte==0x60);
    struct pci_device *parent=pci_device_get_parent_bridge(&port.dev);
    assert(parent && parent->bus==0 && parent->dev==1);
    struct pci_device *nested=pci_device_find_by_slot(0,2,0,0);
    assert(nested && pci_device_get_parent_bridge(nested)->bus==1);
    assert(!pci_device_get_parent_bridge(host));
    struct pci_device unknown={.bus=1};unsigned before=reads;
    assert(!pci_device_get_parent_bridge(&unknown) && reads==before);
    assert(!pci_device_find_by_slot(0,9,0,0) && !port.fault);
    /* A failed provider may have written poison: neither byte nor dword
     * callers may consume it as a measured UMA size. */
    read_failure=1;uint32_t word=99;byte=99;
    assert(pci_device_cfg_read_u8(uma,&byte,0xa1) && !byte && port.fault);
    port.fault=NULL;assert(pci_device_cfg_read_u32(uma,&word,0xa0) && !word);
    word=99;assert(pci_device_cfg_read_u32(&port.dev,&word,0) && !word);
    word=99;assert(pci_device_cfg_read_u32(&port.host_bridge,&word,0) && !word);
    assert(!pci_device_get_parent_bridge(&port.dev));
    read_failure=0;port.fault=NULL;
    catalogue_failure=1;assert(!pci_device_find_by_slot(0,0,0,0) && port.fault);catalogue_failure=0;port.fault=NULL;
    malformed=1;assert(!pci_device_find_by_slot(0,0,0,0) && port.fault);malformed=0;port.fault=NULL;
    /* Rebuild the stable catalogue to model two actual bridges claiming
     * the same secondary bus. Never silently choose an arbitrary parent. */
    xddx_free_all();port.pci_devices=NULL;assert(!live);ambiguous=1;
    assert(!pci_device_get_parent_bridge(&port.dev) && port.fault);
    xddx_free_all();assert(!live && !port.blocks);xddx_current=NULL;
    puts("xddx PCI: exact slots, stable UMA records, nested parents, OOM and poisoned-read/topology refusal PASS");
}
