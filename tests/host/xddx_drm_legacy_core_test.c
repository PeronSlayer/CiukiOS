/* Complete upstream wrappers through the real shared native DRM core.
 * Only the kernel transport and RAM mappings are modeled.
 * fx-vialand: fx-chromefin's tests/host/xddx_drm_legacy_test.c, renamed
 * beside fx-intelops' test of that name (test_xddx_drm_legacy.py), on the
 * one legacy view (xddx/drm_legacy_generate.py, gen/libdrm_legacy.c.inc).
 * SPDX-License-Identifier: MIT */
#include "xddx_dri.h"
#include "xddx_drm.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static struct xddx server;
static unsigned live, calls, maps, unmaps, closes;
static int refusal, unmap_refusal;
static uint64_t ticks;
static bool frozen;
static unsigned long expected;
static uint8_t backing[8192];
static void *allocate(void *ctx,size_t n)
{ (void)ctx;void *p=calloc(1,n);if(p)live++;return p; }
static void release(void *ctx,void *p,size_t n)
{ (void)ctx;(void)n;assert(p && live);live--;free(p); }
static uint64_t now(void *ctx) { (void)ctx;if(!frozen)ticks+=100;return ticks; }
static int open_file(void *ctx,const char *name,const char *bus,void **out)
{ (void)ctx;assert(!strcmp(name,"via") && !strcmp(bus,"PCI:1:0:0"));*out=backing;return 0; }
static int close_file(void *ctx,void *file)
{ (void)ctx;assert(file==backing);closes++;return 0; }
static int command(void *ctx,void *file,uint32_t op,void *arg,uint32_t bytes)
{
    (void)ctx;assert(file==backing && op==expected && bytes==((op>>16)&0x3fff));calls++;
    if(refusal)return refusal;
    switch(op) {
    case DRM_IOCTL_ADD_MAP: {
        drm_map_t *m=arg;assert(m->offset==0x100000 && m->size==8192 &&
            m->type==_DRM_FRAME_BUFFER && m->flags==_DRM_READ_ONLY);
        m->handle=(void *)0x3000;break;
    }
    case DRM_IOCTL_RM_MAP: assert(((drm_map_t *)arg)->handle==(void *)0x3000);break;
    case DRM_IOCTL_AGP_ACQUIRE: case DRM_IOCTL_AGP_RELEASE: assert(!arg);break;
    case DRM_IOCTL_AGP_ENABLE: assert(((drm_agp_mode_t *)arg)->mode==0x17);break;
    case DRM_IOCTL_AGP_ALLOC: {
        drm_agp_buffer_t *b=arg;assert(b->size==8192 && !b->type);
        b->handle=27;b->physical=0x2000000;break;
    }
    case DRM_IOCTL_AGP_FREE: assert(((drm_agp_buffer_t *)arg)->handle==27);break;
    case DRM_IOCTL_AGP_BIND: {
        drm_agp_binding_t *b=arg;assert(b->handle==27 && b->offset==4096);break;
    }
    case DRM_IOCTL_AGP_UNBIND: assert(((drm_agp_binding_t *)arg)->handle==27);break;
    case DRM_IOCTL_AGP_INFO: {
        drm_agp_info_t *i=arg;i->mode=0x17;i->aperture_base=0xe0000000;
        i->id_vendor=0x1106;i->id_device=0x3188;break;
    }
    case DRM_IOCTL_CONTROL: {
        drm_control_t *c=arg;
        assert((c->func==DRM_INST_HANDLER && c->irq==11) ||
            (c->func==DRM_UNINST_HANDLER && !c->irq));break;
    }
    case DRM_IOCTL_IRQ_BUSID: {
        drm_irq_busid_t *b=arg;assert(b->busnum==1 && !b->devnum && !b->funcnum);b->irq=11;break;
    }
    case DRM_IOCTL_ADD_CTX: assert(!((drm_ctx_t *)arg)->handle);((drm_ctx_t *)arg)->handle=8;break;
    case DRM_IOCTL_RM_CTX: assert(((drm_ctx_t *)arg)->handle==8);break;
    case DRM_IOCTL_MOD_CTX: {
        drm_ctx_t *c=arg;assert(c->handle==8 && c->flags==(_DRM_CONTEXT_PRESERVED|_DRM_CONTEXT_2DONLY));break;
    }
    case DRM_IOCTL_GET_CTX: {
        drm_ctx_t *c=arg;assert(c->handle==8);c->flags=_DRM_CONTEXT_PRESERVED|_DRM_CONTEXT_2DONLY;break;
    }
    case DRM_IOCTL_LOCK: {
        drm_lock_t *l=arg;assert(l->context==8 && l->flags==(_DRM_LOCK_READY|_DRM_LOCK_QUIESCENT|
            _DRM_LOCK_FLUSH|_DRM_LOCK_FLUSH_ALL|_DRM_HALT_ALL_QUEUES|_DRM_HALT_CUR_QUEUES));break;
    }
    case DRM_IOCTL_UNLOCK: assert(((drm_lock_t *)arg)->context==8 && !((drm_lock_t *)arg)->flags);break;
    default: assert(0);
    }
    return 0;
}
static int map_file(void *ctx,void *file,uint64_t offset,size_t n,void **ptr,void **lease)
{ (void)ctx;assert(file==backing && offset==0x3000 && n==sizeof(backing));maps++;*ptr=backing;*lease=backing;return 0; }
static int unmap_file(void *ctx,void *lease)
{ (void)ctx;assert(lease==backing);unmaps++;return unmap_refusal; }
static long read_file(void *ctx,void *file,void *p,size_t n)
{ (void)ctx;(void)file;(void)p;(void)n;return -11; }
static const struct xddx_drm_ops transport={open_file,close_file,command,map_file,unmap_file,read_file};
/* fx-recland: dri1_authorize makes the server a lent master (VIA's
 * platform), whose LOCK contention fx-chromerec Part 6 returns at once. */
static int lent_authority(void *ctx) { (void)ctx; return 0; }
static struct xddx_services services={.alloc=allocate,.free=release,.now_us=now,.drm=&transport};
#define CHECK(op,expr,value) do { expected=(op);unsigned old=calls;assert((expr)==(value));assert(calls==old+1); } while(0)
int main(void)
{
    server.sv=&services;xddx_current=&server;
    int fd=drmOpen("via","PCI:1:0:0");assert(fd>=32);
    drm_handle_t handle=0;unsigned long physical=0;
    CHECK(DRM_IOCTL_ADD_MAP,drmAddMap(fd,0x100000,8192,DRM_FRAME_BUFFER,DRM_READ_ONLY,&handle),0);assert(handle==0x3000);
    void *ptr=NULL;
    assert(!drmMap(fd,handle,4097,&ptr) && ptr==backing && maps==1);
    /* drmClose of a mapped file follows close(2) since fx-intelops round 4
     * (xddx/drm.c: released at its last unmap); checked below, at the end. */
    unmap_refusal=-16;assert(drmUnmap(ptr,4097)==-1 && xddx_drm_file_of(fd)==backing);
    unmap_refusal=0;assert(!drmUnmap(ptr,4097) && unmaps==2);
    assert(drmMap(fd,handle,0,&ptr)==-22 && maps==1);
    assert(drmMap(fd,handle,(drmSize)-1,&ptr)==-22 && maps==1);
    assert(drmMap(fd,handle,8192,NULL)==-22 && maps==1);
    CHECK(DRM_IOCTL_RM_MAP,drmRmMap(fd,handle),0);
    CHECK(DRM_IOCTL_AGP_ACQUIRE,drmAgpAcquire(fd),0);
    CHECK(DRM_IOCTL_AGP_ENABLE,drmAgpEnable(fd,0x17),0);
    CHECK(DRM_IOCTL_AGP_ALLOC,drmAgpAlloc(fd,8192,0,&physical,&handle),0);assert(handle==27 && physical==0x2000000);
    CHECK(DRM_IOCTL_AGP_BIND,drmAgpBind(fd,27,4096),0);
    CHECK(DRM_IOCTL_AGP_INFO,drmAgpGetMode(fd),0x17);
    CHECK(DRM_IOCTL_AGP_INFO,drmAgpBase(fd),0xe0000000);
    CHECK(DRM_IOCTL_AGP_INFO,drmAgpVendorId(fd),0x1106);
    CHECK(DRM_IOCTL_AGP_INFO,drmAgpDeviceId(fd),0x3188);
    CHECK(DRM_IOCTL_IRQ_BUSID,drmGetInterruptFromBusID(fd,1,0,0),11);
    CHECK(DRM_IOCTL_CONTROL,drmCtlInstHandler(fd,11),0);
    CHECK(DRM_IOCTL_CONTROL,drmCtlUninstHandler(fd),0);
    drm_context_t context=0;drm_context_tFlags flags=0;
    CHECK(DRM_IOCTL_ADD_CTX,drmCreateContext(fd,&context),0);assert(context==8);
    CHECK(DRM_IOCTL_MOD_CTX,drmSetContextFlags(fd,8,DRM_CONTEXT_PRESERVED|DRM_CONTEXT_2DONLY),0);
    CHECK(DRM_IOCTL_GET_CTX,drmGetContextFlags(fd,8,&flags),0);assert(flags==(DRM_CONTEXT_PRESERVED|DRM_CONTEXT_2DONLY));
    drmLockFlags lock_flags=DRM_LOCK_READY|DRM_LOCK_QUIESCENT|DRM_LOCK_FLUSH|DRM_LOCK_FLUSH_ALL|DRM_HALT_ALL_QUEUES|DRM_HALT_CUR_QUEUES;
    CHECK(DRM_IOCTL_LOCK,drmGetLock(fd,8,lock_flags),0);
    CHECK(DRM_IOCTL_UNLOCK,drmUnlock(fd,8),0);
    CHECK(DRM_IOCTL_RM_CTX,drmDestroyContext(fd,8),0);
    CHECK(DRM_IOCTL_AGP_UNBIND,drmAgpUnbind(fd,27),0);
    CHECK(DRM_IOCTL_AGP_FREE,drmAgpFree(fd,27),0);
    CHECK(DRM_IOCTL_AGP_RELEASE,drmAgpRelease(fd),0);
    unsigned old=calls;
    assert(drmCreateContext(fd,NULL)==-22 && drmGetContextFlags(fd,8,NULL)==-22 &&
        drmAgpAlloc(fd,8192,0,NULL,NULL)==-22 && calls==old);
    refusal=-38;CHECK(DRM_IOCTL_ADD_CTX,drmCreateContext(fd,&context),-38);
    CHECK(DRM_IOCTL_AGP_INFO,drmAgpBase(fd),0);
    CHECK(DRM_IOCTL_LOCK,drmGetLock(fd,8,lock_flags),-38);assert(!server.fault);
    /* The X server's own master (no dri1_authorize: i810) keeps the bounded
     * generic retry/fault contract for LOCK contention (fx-recland). */
    refusal=-11;expected=DRM_IOCTL_LOCK;old=calls;frozen=true;
    assert(drmGetLock(fd,8,lock_flags)==-110 && calls==old+4096 && server.fault);
    server.fault=NULL;
    /* fx-chromerec Part 6 on a lent master: the provider's LOCK already slept
     * through its budget, so contention returns at once without a fault. */
    services.dri1_authorize=lent_authority;
    refusal=-11;old=calls;
    assert(drmGetLock(fd,8,lock_flags)==-11 && calls==old+1 && !server.fault);
    refusal=-16;old=calls;
    assert(drmGetLock(fd,8,lock_flags)==-16 && calls==old+1 && !server.fault);
    refusal=-4;old=calls;
    assert(drmGetLock(fd,8,lock_flags)==-4 && calls==old+1 && !server.fault);
    /* Other ioctls retain the bounded generic retry/fault contract. */
    refusal=-11;expected=DRM_IOCTL_ADD_CTX;old=calls;
    assert(drmCreateContext(fd,&context)==-110 && calls==old+4096 && server.fault);
    services.dri1_authorize=NULL;
    refusal=0;server.fault=NULL;assert(!drmClose(fd) && closes==1);
    old=calls;assert(drmGetLock(fd,8,lock_flags)==-9 && calls==old);
    /* A mapped file's close: the descriptor goes at once, the file at the
     * last unmap (a refused unmap keeps both the mapping and the file). */
    fd=drmOpen("via","PCI:1:0:0");assert(fd>=32);
    ptr=NULL;assert(!drmMap(fd,0x3000,4097,&ptr) && ptr==backing && maps==2);
    assert(!drmClose(fd) && closes==1 && !xddx_drm_file_of(fd));
    old=calls;assert(drmGetLock(fd,8,lock_flags)==-9 && calls==old);
    unmap_refusal=-16;assert(drmUnmap(ptr,4097)==-1 && closes==1 && server.drm_files);
    unmap_refusal=0;assert(!drmUnmap(ptr,4097) && unmaps==4 && closes==2 && !server.drm_files);
    /* fx-vialand (review r1 finding 4): libdrm keys the context-tag entry by
     * the device (drmGetKeyFromFd), so every descriptor of the device shares
     * it; only the descriptor that created it (entry->fd) drops it at close.
     * VIA's in-kernel XvMC client opens and closes its own descriptor in this
     * libdrm (via_xvmc_client_impl.h CX_drmOpen/CX_drmClose): its close keeps
     * the X server's tags. */
    int server_fd=drmOpen("via","PCI:1:0:0"),tag=0;assert(server_fd>=32);
    assert(!drmAddContextTag(server_fd,8,&tag) && drmGetContextTag(server_fd,8)==&tag);
    int client_fd=drmOpen("via","PCI:1:0:0");assert(client_fd>=32 && client_fd!=server_fd);
    assert(drmGetContextTag(client_fd,8)==&tag);
    assert(!drmClose(client_fd) && closes==3);
    assert(drmGetContextTag(server_fd,8)==&tag);
    unsigned long key=0;void *value=NULL;
    assert(drmHashFirst(server.drm_hash_table,&key,&value)==1 && ((drmHashEntry *)value)->fd==server_fd);
    assert(!drmClose(server_fd) && closes==4);
    assert(!drmHashFirst(server.drm_hash_table,&key,&value));   /* the creator's close dropped the entry and its tags */
    fd=drmOpen("via","PCI:1:0:0");assert(fd>=32 && !drmGetContextTag(fd,8));
    assert(!drmClose(fd) && closes==5 && !drmHashFirst(server.drm_hash_table,&key,&value));
    xddx_free_all();assert(!live);xddx_current=NULL;
    puts("shared libdrm 2.4.110 legacy: 24 whole wrappers, exact ioctl records, mapping lifetime, errno, bounded hardware-lock refusal and creator-only tag entry drop PASS");
    return 0;
}
