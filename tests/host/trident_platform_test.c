/* Resource/fallback boundary of the production owner; DDX behavior is tested separately.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../src/kernel/drivers/video/trident/driver.c"
struct ciuki_boot_info g_boot;
static struct resource resources[NCLAIMS];
static unsigned taken,fail_claim,mapped_count,fail_map,unmapped,syncs;
static const char *fault;
const char *trident_port_fault(const struct xddx *p) { (void)p; return fault; }
void trident_ddx_close(struct trident_ddx *d) { d->port=NULL; }
int video_sync(void *ctx) { ((struct video_native*)ctx)->cpu_safe=false; syncs++; return -EIO; }
const struct resource *registry_get(unsigned h) { return h<NCLAIMS?&resources[h]:NULL; }
bool registry_valid(int h,gen_t g)
{ return h>=0 && h<NCLAIMS && resources[h].generation==g && resources[h].state==RS_ACTIVE; }
int registry_claim(enum res_type t,uint32_t begin,uint32_t end,const char *owner,bool shared)
{
    (void)shared;
    if(++taken==fail_claim) return -EBUSY;
    unsigned h=0; while(h<NCLAIMS && resources[h].state!=RS_RELEASED)h++;
    assert(h<NCLAIMS);
    resources[h]=(struct resource){.type=t,.start=begin,.end=end,.owner=owner,.generation=10+h,.state=RS_CLAIMED};
    return (int)h;
}
int registry_activate(int h,gen_t g)
{ assert(resources[h].generation==g); resources[h].state=RS_ACTIVE; return 0; }
int registry_quiesce(int h,gen_t g,registry_idle_proof_fn proof)
{ assert(resources[h].generation==g); resources[h].state=RS_QUIESCING; return proof(h,g)?0:-EIO; }
int registry_release(int h,gen_t g)
{ assert(resources[h].generation==g && resources[h].state==RS_QUIESCING); resources[h].state=RS_RELEASED; return 0; }
int registry_quarantine(int h,gen_t g)
{ assert(resources[h].generation==g); resources[h].state=RS_QUARANTINED; return 0; }
void *vmm_reserve_mmio(uint32_t bytes) { return calloc(1,bytes); }
void *vmm_replace_mmio(void *w,uint32_t cap,uint32_t physical,uint32_t bytes)
{ (void)physical; assert(cap==bytes); return ++mapped_count==fail_map?NULL:w; }
void vmm_revoke_mmio(void *w,uint32_t bytes) { assert(w && bytes); unmapped++; }
static void reset(void)
{
    for(unsigned i=0;i<NCLAIMS;i++)free(state.windows[i]);
    memset(&state,0,sizeof(state)); memset(resources,0,sizeof(resources));
    for(unsigned i=0;i<NCLAIMS;i++) { state.claims[i]=-1; resources[i].state=RS_RELEASED; }
    state.native.cpu_safe=true; state.native.id="trident";
    state.pci.bar0=0xe0000000; state.pci.bar[1]=0xf0000000; state.pci.device=0x9880; state.vram=4u<<20;
    taken=mapped_count=unmapped=fail_claim=fail_map=syncs=0; fault=NULL;
}
int main(void)
{
    reset(); assert(!fallback());
    assert(!acquire(NULL,1024*600*2));
    assert(state.acquired && state.vga_window && state.cursor_page);
    assert(port_owned(0x3c0) && port_owned(0x3b0) && !port_owned(0x3bc));
    void *out=NULL;
    assert(!sv_map(NULL,XDDX_MAP_REGISTERS,0xf0000000,0x20000,&out));
    assert(out==state.mapped[C_REGISTERS]);
    sv_write(NULL,0x2127,32,0x12345678); assert(sv_read(NULL,0x2127,32)==0x12345678);
    resources[state.claims[C_REGISTERS]].generation++;
    assert(sv_map(NULL,XDDX_MAP_REGISTERS,0xf0000000,0x20000,&out)==-EIO);
    sv_write(NULL,0x2127,32,0); assert(sv_read(NULL,0x2127,32)==UINT32_MAX);
    resources[state.claims[C_REGISTERS]].generation--;
    assert(sv_read(NULL,0x2127,32)==0x12345678);
    state.native.touched=true; state.native.cpu_safe=false;
    assert(release()==-EIO && !unmapped && state.acquired);
    assert(fallback()==&state.native.ops && syncs==1 && !state.native.cpu_safe);
    state.native.touched=false; state.native.cpu_safe=true;
    state.ddx.port=(struct xddx*)(uintptr_t)1; fault="engine_timeout";
    assert(release()==-EIO && !unmapped && state.acquired);
    fault=NULL; state.ddx.port=NULL;
    assert(!release() && !state.acquired && unmapped==3);
    for(unsigned i=0;i<NCLAIMS;i++)assert(resources[i].state==RS_RELEASED);
    for(unsigned fail=1;fail<=5;fail++) {
        reset(); fail_claim=fail;
        int e=acquire(NULL,1024*600*2);
        if(fail!=4)assert(e); /* cursor lease is optional */
        if(!e)assert(!state.cursor_page && !release());
        for(unsigned i=0;i<NCLAIMS;i++)assert(resources[i].state==RS_RELEASED);
    }
    for(unsigned fail=1;fail<=3;fail++) {
        reset(); fail_map=fail;
        assert(acquire(NULL,1024*600*2));
        for(unsigned i=0;i<NCLAIMS;i++)assert(resources[i].state==RS_RELEASED);
    }
    reset(); g_boot.e820_count=1;
    g_boot.e820[0]=(struct ciuki_e820){.base=0xf0000000,.length=0x20000,.type=CBI_E820_RAM};
    assert(acquire(NULL,1024*600*2)==-ENODEV);
    for(unsigned i=0;i<NCLAIMS;i++)assert(resources[i].state==RS_RELEASED);
    reset();
    puts("Trident platform: leases, stale generations, unaligned MMIO, partial failures, fallback guard PASS");
}
