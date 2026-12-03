/* SPDX-License-Identifier: MIT; authenticated DRI1 SAREA VM lifetime. */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/process.h>
#include <ciuki/uaddr.h>
#include "../../src/kernel/drivers/video/drm/shared_map.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct process process;
static struct uaddr space;
static struct ua_shared backing;
static struct ua_extent extent;
static unsigned refs, unmaps, allocations;
static uint32_t mapped_prot;
static int fail_map;
struct process *proc_current(void) { return &process; }
struct process *proc_find(uint32_t pid) { return process.pid==pid ? &process : NULL; }
struct ua_extent *ua_find(const struct uaddr *u,uint32_t address)
{ assert(u==&space);return extent.base<=address && address<extent.end ? &extent : NULL; }
void *(kmalloc)(size_t bytes) { allocations++;return calloc(1,bytes); }
void kfree(void *p) { allocations--;free(p); }
uint32_t vmm_kernel_pte(uint32_t address) { return (address-KERNEL_VBASE)|PTE_P|PTE_W; }
int32_t ua_map_shared(struct uaddr *u,uint32_t bytes,uint32_t prot,uint32_t maximum,const struct ua_shared *shared)
{
    assert(u==&space && bytes==8192 && prot==maximum);
    if(fail_map) return -ENOMEM;
    backing=*shared;mapped_prot=prot;backing.retain(backing.object);refs=1;
    extent=(struct ua_extent){.base=0x10000000,.end=0x10002000,.shared=*shared};
    assert(backing.page(backing.object,0)==0x01000000 && backing.page(backing.object,1)==0x01001000);
    assert(!backing.page(backing.object,2));
    uint32_t frame;assert(!backing.fault(backing.object,1,&frame) && frame==0x01001000);
    assert(backing.fault(backing.object,2,&frame)==-EFAULT);
    return 0x10000000;
}
int ua_munmap(struct uaddr *u,uint32_t base,uint32_t bytes)
{
    assert(u==&space && base==0x10000000 && bytes==8192 && refs);
    backing.release(backing.object);refs--;unmaps++;return 0;
}
int main(void)
{
    process.pid=19;process.memory=&space;
    assert(!drm_shared_map_create((void *)0xc1000001,8192));
    assert(!drm_shared_map_create((void *)0xc1000000,8193));
    assert(!drm_shared_map_create((void *)0x1000000,8192));
    struct drm_shared_map *m=drm_shared_map_create((void *)0xc1000000,8192);assert(m);
    struct ciuki_drm_map r={.bytes=8192,.prot=3};
    assert(drm_shared_map_control(m,20,CIUKI_DRM_IOCTL_MAP,&r,sizeof(r))==-EACCES);
    r.offset=4096;assert(drm_shared_map_control(m,19,CIUKI_DRM_IOCTL_MAP,&r,sizeof(r))==-EINVAL);r.offset=0;
    r.prot=7;assert(drm_shared_map_control(m,19,CIUKI_DRM_IOCTL_MAP,&r,sizeof(r))==-EINVAL);r.prot=3;
    fail_map=1;assert(drm_shared_map_control(m,19,CIUKI_DRM_IOCTL_MAP,&r,sizeof(r))==-ENOMEM);fail_map=0;
    assert(!drm_shared_map_control(m,19,CIUKI_DRM_IOCTL_MAP,&r,sizeof(r)) && r.address==0x10000000 && mapped_prot==3);
    assert(drm_shared_map_control(m,19,CIUKI_DRM_IOCTL_MAP,&r,sizeof(r))==-EBUSY);
    struct ciuki_drm_unmap u={.address=r.address,.bytes=4096};
    assert(drm_shared_map_control(m,19,CIUKI_DRM_IOCTL_UNMAP,&u,sizeof(u))==-EINVAL);u.bytes=8192;
    assert(!drm_shared_map_control(m,19,CIUKI_DRM_IOCTL_UNMAP,&u,sizeof(u)) && !refs);
    assert(!drm_shared_map_control(m,19,CIUKI_DRM_IOCTL_MAP,&r,sizeof(r)));
    /* An inherited/split alias keeps the backing and the module's client. */
    backing.retain(backing.object);refs++;
    assert(drm_shared_map_close(m)==-EBUSY && refs==1);
    backing.release(backing.object);refs--;
    assert(!drm_shared_map_close(m) && !allocations);
    /* Exit destroyed the original address space before close; never follow
     * its saved pointer. An inherited alias still pins the allocation. */
    m=drm_shared_map_create((void *)0xc1000000,8192);assert(m);
    assert(!drm_shared_map_control(m,19,CIUKI_DRM_IOCTL_MAP,&r,sizeof(r)));
    backing.retain(backing.object);refs++;
    backing.release(backing.object);refs--;process.memory=NULL;
    unsigned before=unmaps;assert(drm_shared_map_close(m)==-EBUSY && unmaps==before);
    backing.release(backing.object);refs--;assert(!drm_shared_map_close(m));
    assert(!allocations && !refs);
    /* A retained fragment or alias plus a replacement at the old VA must
     * not cause background close to unmap an unrelated allocation. */
    process.memory=&space;m=drm_shared_map_create((void *)0xc1000000,8192);assert(m);
    assert(!drm_shared_map_control(m,19,CIUKI_DRM_IOCTL_MAP,&r,sizeof(r)));
    extent.end=extent.base+4096;before=unmaps;
    assert(drm_shared_map_close(m)==-EBUSY && unmaps==before);
    extent.end=extent.base+8192;extent.shared.object=&process;
    assert(drm_shared_map_close(m)==-EBUSY && unmaps==before);
    backing.release(backing.object);refs--;assert(!drm_shared_map_close(m) && unmaps==before);
    assert(!allocations && !refs);
    puts("VIA SAREA shared VM: authentication, exact allocation only, no execute/MMIO/ring, failed map, unmap/remap, inherited aliases, partial/reused VA, exit before close and module lifetime PASS");
    return 0;
}
