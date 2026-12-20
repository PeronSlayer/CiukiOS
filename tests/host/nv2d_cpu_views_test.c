/* SPDX-License-Identifier: MIT
 * Production native CPU-view authority over modeled VMM/owner services.
 * Actual PTE mutation is covered by kernel_pde_test.c. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <ciuki/mm.h>
#include <ciuki/cpu.h>
#include "src/kernel/drivers/video/nv2d/nv2d.h"
#include "src/kernel/drivers/video/nv2d/mesa_owner.h"
#include "src/kernel/drivers/video/nv2d/mesa_native.h"
static struct {
    struct nv2d_mesa_view view;
    bool loaded, lost;
    unsigned cpu_views;
    uint32_t pages_phys, pages_count;
    uint8_t *page_used;
    struct mm_pin pin;
    volatile uint8_t *heap;
    uint32_t heap_first, heap_bytes;
} platform;
static bool valid(void) { return !platform.lost; }
#include "src/kernel/drivers/video/nv2d/mesa_cpu_views.h"
static unsigned binds, releases, revokes;
static uint32_t expected_cache, bad_page;
static int bind_error;
static bool owner_valid(void *ctx) { (void)ctx;return true; }
void *vmm_reserve_mmio(uint32_t bytes) { assert(bytes==8192);return (void *)0xf8000000u; }
void vmm_revoke_mmio(void *p,uint32_t bytes) { assert(p==(void *)0xf8000000u && bytes==8192);revokes++; }
void vmm_release_mmio(void *p,uint32_t bytes) { assert(p==(void *)0xf8000000u && bytes==8192);releases++; }
uint32_t vmm_kernel_pte(uint32_t address)
{
    uint32_t phys = address >= KERNEL_VBASE && address < KERNEL_VBASE+0x200000u ? address-KERNEL_VBASE :
        address >= 0xf1000000u && address < 0xf1004000u ? 0xe0200000u+(address-0xf1000000u) : 0;
    return phys && phys!=bad_page ? phys|PTE_P|PTE_W|(phys>=0xe0000000u ? PTE_PCD|PTE_PWT : 0) : 0;
}
int vmm_replace_frames(void *p,uint32_t bytes,const uint32_t *frames,uint32_t count,uint32_t cache)
{
    assert(p==(void *)0xf8000000u && bytes==8192 && frames && count==2 && cache==expected_cache);
    binds++;return bind_error;
}
int main(void)
{
    struct nv2d engine={.io={.valid=owner_valid}};
    uint8_t used[]={1,0,1,1};
    platform.loaded=true;platform.view.engine=&engine;
    platform.pages_phys=0x100000u;platform.pages_count=4;platform.page_used=used;platform.pin.ticket=1;
    platform.view.bar1=0xe0000000u;platform.heap_first=0x200000u;platform.heap_bytes=16384;
    platform.heap=(void *)0xf1000000u;
    void *view=cpu_reserve(NULL,8192);
    assert(view && platform.cpu_views==1);
    uint32_t frames[]={0x100000u,0x102000u};
    assert(!cpu_bind(NULL,view,frames,2,0) && binds==1);
    frames[1]=0x101000u;assert(cpu_bind(NULL,view,frames,2,0)==-EACCES && binds==1);
    frames[1]=0x104000u;assert(cpu_bind(NULL,view,frames,2,0)==-EACCES && binds==1);
    frames[1]=0x102001u;assert(cpu_bind(NULL,view,frames,2,0)==-EINVAL && binds==1);
    frames[1]=0x102000u;platform.pin.ticket=0;
    assert(cpu_bind(NULL,view,frames,2,0)==-EACCES && binds==1);platform.pin.ticket=1;
    frames[0]=0xe0200000u;frames[1]=0xe0203000u;expected_cache=PTE_PCD|PTE_PWT;
    assert(!cpu_bind(NULL,view,frames,2,1) && binds==2);
    bad_page=frames[1];assert(cpu_bind(NULL,view,frames,2,1)==-EACCES && binds==2);bad_page=0;
    frames[1]=0xe0204000u;assert(cpu_bind(NULL,view,frames,2,1)==-EACCES && binds==2);
    frames[1]=0xe0203000u;platform.heap=NULL;
    assert(cpu_bind(NULL,view,frames,2,1)==-EACCES && binds==2);platform.heap=(void *)0xf1000000u;
    bind_error=-ENOMEM;assert(cpu_bind(NULL,view,frames,2,1)==-ENOMEM && platform.cpu_views==1);
    platform.lost=true;assert(cpu_bind(NULL,view,frames,2,1)==-ENODEV);
    assert(!cpu_bind(NULL,view,NULL,2,1) && revokes==1 && platform.cpu_views==1);
    cpu_release(NULL,view,8192);assert(releases==1 && !platform.cpu_views);
    puts("native CPU views: pinned live RAM, heap authority, cache preservation, absent/revoked/foreign pages, bind failure and reservation lifetime PASS");
    return 0;
}
