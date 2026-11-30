/* Production native completion seam, synthetic PE and kernel-owned callbacks.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "src/kernel/ndis/native.h"
static struct ndis_native native;
static struct task task;
static struct ntimage image;
static struct ndis_flag_table table;
static struct ndis_flag_workspace workspace;
static uint8_t memory[8192];
static unsigned consumed,discarded,notified,fenced,retained,cancelled;
static bool available,discard_ok;
uint64_t ndis_execution_now(void) { return 100; }
int ndis_native_take_result(struct ndis_native *n,uint32_t generation,uint32_t token,uint32_t *value)
{
    assert(n==&native && generation==7 && token==42);
    if(!available) return 0;
    consumed++;available=false;*value=NDIS_SUCCESS;return 1;
}
static bool owned(void *c,uint32_t generation) { assert(c==&native);return generation==7; }
static bool mask(void *c,bool on) { assert(c==&native && on);return true; }
static bool fence(void *c) { assert(c==&native);fenced++;return false; }
static void detach(void *c,uint32_t generation) { assert(c==&native && generation==7); }
static void retain(void *c) { assert(c==&native);retained++; }
static void cancel(void *c) { assert(c==&native);cancelled++; }
static void host_record(void *c,const char *why,uint32_t vector,uint32_t rva)
{ assert(c==&native && why && !vector);(void)rva; }
static void notify(void *c) { assert(c==&native);notified++; }
int ndis_native_init_hold(struct ndis_native *n,bool acquire)
{
    assert(n==&native);
    if(acquire && (n->host.depth || task.state!=T_BLOCKED)) return 0;
    n->host.init_retiring=acquire;
    if(!acquire && ndis_host_live(&n->host)) notify(n);
    return 1;
}
static int release_page(void *c,uint32_t page)
{ assert(c==&native && page==4096 && native.host.init_retiring);discarded++;return 1; }
static int discard(void *c,struct pe_image *p)
{
    assert(c==&native && native.host.init_retiring && !native.host.depth && task.state==T_BLOCKED);
    struct ndis_host_event event;
    assert(!ndis_host_take(&native.host,100,&event));
    return discard_ok && pe_discard(p,c,release_page);
}
/* fx-ndis round 32 (teams): no team member in this fixture. */
bool ndis_upper_members_initializing(const struct ndis_upper *u) { (void)u;return false; }
struct ndis_miniport *ndis_upper_member(struct ndis_upper *u,unsigned k) { (void)u;(void)k;return 0; }
#include "src/kernel/ndis/native_ndis.c"
static void setup(void)
{
    memset(&native,0,sizeof(native));memset(&table,0,sizeof(table));memset(memory,0x90,sizeof(memory));
    consumed=discarded=notified=fenced=retained=cancelled=0;available=discard_ok=true;
    task=(struct task){.state=T_BLOCKED};native.task=&task;
    image=(struct ntimage){.loaded=true,.entered=true,.platform={.user_host=true,.flag_table=&table,
        .memory={.context=&native},.discard_init=discard},.pe={.image=memory,.base=0x100000,
        .size=8192,.section_count=2,.sections={{.rva=0,.span=128,.flags=0x60000020},
        {.rva=4096,.span=4096,.flags=0xe2000020}}}};
    memory[0]=0x9c;memory[4096]=0x9d;
    assert(ndis_flags_patch(&image.pe,&table,&workspace,image.hash));
    image.flags_prepared=true;
    native.host=(struct ndis_user_host){.image=&image,.generation=7,.state=NDIS_HOST_LIVE,
        .virtual_if=true,.ops={.context=&native,.owned=owned,.notify=notify,.mask=mask,.fence=fence,
        .detach=detach,.retain=retain,.cancel=cancel,.record=host_record}};
    native.miniport.state=NDIS_MP_INITIALIZING;native.miniport.lifecycle=42;
}
int main(void)
{
    setup();uint32_t value=99,token;
    assert(ndis_host_enqueue(&native.host,NDIS_HOST_DPC,0x101000,0,100,&token));
    native.host.depth=1;assert(!result(&native,42,&value) && !consumed && !discarded);
    native.host.depth=0;task.state=T_READY;assert(!result(&native,42,&value) && !consumed && !discarded);
    task.state=T_BLOCKED;assert(result(&native,42,&value) && !value && consumed==1 && discarded==1);
    assert(!native.host.init_retiring && image.init_discarded && !image.pe.sections[1].span);
    assert(table.count==1 && memory[0]==0xcc && ndis_flags_valid(&image));
    assert(ntimage_executable(&image,0x100000) && !ntimage_executable(&image,0x101000));
    assert(ntimage_discard_init(&image) && discarded==1);
    assert(!result(&native,42,&value) && consumed==1);
    struct ndis_host_event event;
    assert(!ndis_host_take(&native.host,100,&event)); /* prequeued INIT callback cannot run */
    assert(image.quarantined && fenced==1 && retained==1 && cancelled==1);
    setup();
    /* Both first-byte INS sites and opcode-byte flag sites retire exactly
     * with their INIT section; live INS prefix metadata remains valid. */
    memset(&table,0,sizeof(table));memory[0]=0xf3;memory[1]=0x66;memory[2]=0x6d;
    memory[4096]=0x67;memory[4097]=0xf3;memory[4098]=0x6c;
    assert(ndis_flags_patch(&image.pe,&table,&workspace,image.hash) && table.count==2);
    assert(result(&native,42,&value) && !value && image.init_discarded && discarded==1);
    assert(table.count==1 && table.site[0].opcode==0x6d && table.site[0].prefix==2 &&
           memory[0]==0xcc && memory[1]==0x66 && memory[2]==0x6d && ndis_flags_valid(&image));
    for(unsigned i=4096;i<8192;i++) assert(!memory[i]);
    setup();discard_ok=false;assert(result(&native,42,&value) && value==NDIS_FAILURE);
    assert(image.quarantined && !image.init_discarded && !native.host.init_retiring && fenced==1 && retained==1);
    setup();native.miniport.state=NDIS_MP_REGISTERED;
    assert(result(&native,42,&value) && consumed==1 && !discarded && !image.init_discarded);
    puts("PASS production INIT completion: held foreign execution, delayed result, exact retirement, stale queued callback fence, failure quarantine");
    return 0;
}
