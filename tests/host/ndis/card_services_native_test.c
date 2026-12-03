/* Native owner-generation/memory/accounting adapter, without a real card.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/mm.h>
#define CIUKI_KPAGES_H
static void *kpages_alloc_owner(size_t,enum mm_owner);
static void kpages_free_owner(void *,size_t,enum mm_owner);
#include "src/kernel/ndis/card_services_native.c"
static struct ndis_native host;
static struct task task;
static struct ntimage image;
static unsigned reads,writes,allocated;
static uint32_t resident;
static bool live=true;
bool ndis_host_live(const struct ndis_user_host *h) { return h==&host.host && live; }
bool as_range_ok(const struct aspace *as,uint32_t at,uint32_t bytes,bool write)
{
    assert(as==&task.as);
    if(at>UINT32_MAX-bytes)return false;
    return (at>=0x20000 && at+bytes<=0x21000) || (!write && at>=0x10000 && at+bytes<=0x11000);
}
struct ntimage *ndis_host_image_at(const struct ndis_user_host *h,uint32_t at)
{ assert(h==&host.host);return at>=0x10000 && at<0x11000?&image:NULL; }
uint32_t ndis_net_resident_pages(void) { return resident; }
static void *kpages_alloc_owner(size_t bytes,enum mm_owner owner)
{ assert(owner==MM_NET && bytes);allocated++;return malloc(bytes); }
static void kpages_free_owner(void *p,size_t bytes,enum mm_owner owner)
{ assert(owner==MM_NET && bytes && allocated);allocated--;free(p); }
int ndis_card_services_owner(struct ndis_card_services *s,struct pcc_dev *d,
                             const struct ndis_card_memory *m,struct ndis_vxd_card_owner *owner)
{ (void)d;(void)owner;s->memory=*m;return 1; }
static int read_checked(void *ctx,uint32_t at,void *out,uint32_t bytes)
{ assert(ctx==&host && at==0x10000 && bytes==4);memset(out,0xa5,bytes);reads++;return 1; }
static int write_checked(void *ctx,uint32_t at,const void *in,uint32_t bytes)
{ assert(ctx==&host && at==0x10000 && bytes==4 && in);writes++;return 1; }
int main(void)
{
    struct ndis_card_services card={0};struct ndis_vxd_card_owner owner;
    assert(ndis_card_services_native(&card,&host,(void *)1,&owner));
    host.task=&task;host.host.generation=host.memory.generation=7;card.host_generation=7;
    host.nt.ops.context=&host;host.nt.ops.read=read_checked;host.nt.ops.write=write_checked;
    uint32_t value=0;
    assert(card.memory.read(&card,0x10000,&value,4) && value==0xa5a5a5a5 && reads==1);
    assert(card.memory.write(&card,0x10000,&value,4) && writes==1); /* mediated image write */
    assert(card.memory.access(&card,0x20000,0x1000,true));
    assert(!card.memory.access(&card,0x10fff,2,true) && !card.memory.access(&card,UINT32_MAX,4,true));
    host.memory.generation=8;
    assert(!card.memory.read(&card,0x10000,&value,4) && reads==1);
    host.memory.generation=7;host.host.generation=8;
    assert(!card.memory.write(&card,0x10000,&value,4) && writes==1);
    host.host.generation=7;live=false;
    assert(!card.memory.access(&card,0x10000,4,false));live=true;
    assert(!ndis_card_services_native(&card,&host,(void *)1,&owner)); /* task already prepared */
    resident=NDIS_NET_BUDGET_PAGES;
    assert(!card.memory.allocate(&card,16));resident--;
    void *p=card.memory.allocate(&card,16);assert(p && allocated==1);
    card.memory.free(&card,p,16);assert(!allocated);
    assert(!card.memory.allocate(&card,(size_t)UINT32_MAX));
    puts("PASS native Card Services memory: exact host generation, checked guest extents, mediated image writes and existing MM_NET budget");
}
