/* Checked guest-memory and MM_NET accounting for the socket packet owner.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "card_services.h"
#include "native.h"
#include "execution.h"
#include <ciuki/kernel.h>
#include <ciuki/kpages.h>
#include <ciuki/cpu.h>
static bool access_memory(void *context,uint32_t address,uint32_t bytes,bool write)
{
    struct ndis_card_services *s=context;struct ndis_native *n=s->native;
    if(!n || n->memory.generation!=s->host_generation || n->host.generation!=s->host_generation ||
       !n->task || !bytes || address>UINT32_MAX-bytes || !ndis_host_live(&n->host) ||
       !as_range_ok(&n->task->as,address,bytes,false)) return false;
    if(!write || as_range_ok(&n->task->as,address,bytes,true)) return true;
    /* Shared code/data pages stay read-only; the existing nt_write path
     * mediates the actual write and refuses any patched flag-site change. */
    struct ntimage *image=ndis_host_image_at(&n->host,address);
    return image && ndis_host_image_at(&n->host,address+bytes-1)==image;
}
static bool read_memory(void *context,uint32_t address,void *out,uint32_t bytes)
{
    struct ndis_card_services *s=context;struct ndis_native *n=s->native;
    return access_memory(s,address,bytes,false) && n->nt.ops.read && n->nt.ops.read(n->nt.ops.context,address,out,bytes);
}
static bool write_memory(void *context,uint32_t address,const void *in,uint32_t bytes)
{
    struct ndis_card_services *s=context;struct ndis_native *n=s->native;
    return access_memory(s,address,bytes,true) && n->nt.ops.write && n->nt.ops.write(n->nt.ops.context,address,in,bytes);
}
static void *allocate(void *context,size_t bytes)
{
    (void)context;
    if(!bytes || bytes>UINT32_MAX-4095u) return NULL;
    uint32_t used=ndis_net_resident_pages(),pages=((uint32_t)bytes+4095u)/4096u;
    if(used>NDIS_NET_BUDGET_PAGES || pages>NDIS_NET_BUDGET_PAGES-used) return NULL;
    return kpages_alloc_owner(bytes,MM_NET);
}
static void release(void *context,void *p,size_t bytes)
{ (void)context;kpages_free_owner(p,bytes,MM_NET); }
static bool callable(void *context,uint32_t address)
{
    struct ndis_card_services *s=context;struct ndis_native *n=s->native;
    struct ntimage *image=n?ndis_host_image_at(&n->host,address):NULL;
    return n && n->memory.generation==s->host_generation && n->host.generation==s->host_generation &&
        ndis_host_live(&n->host) && image && ntimage_executable(image,address);
}
static bool enqueue(void *context,uint32_t callback,const struct ndis_card_event *event,uint32_t *token)
{
    struct ndis_card_services *s=context;
    if(!event || !token || !callable(context,callback)) return false;
    const struct ndis_register_callback registers={.eax=event->function,.ecx=event->socket,
        .edx=event->info,.edi=event->client_word,.esi=event->client_data};
    return ndis_native_enqueue_registers(s->native,callback,&registers,ndis_execution_now(),token);
}
static bool complete(void *context,uint32_t token,uint32_t *status)
{
    struct ndis_card_services *s=context;
    return s->native && s->native->memory.generation==s->host_generation &&
        ndis_native_take_result(s->native,s->host_generation,token,status);
}
static bool cancel(void *context,uint32_t token)
{
    struct ndis_card_services *s=context;struct ndis_native *n=s->native;
    if(!n || n->memory.generation!=s->host_generation || !token) return false;
    uint32_t flags=irq_save();bool done=false;
    for(unsigned i=0;i<NDIS_RING_SLOTS;i++) if(n->result_token[i]==token) { n->result_token[i]=0;done=true; }
    if(!done && ndis_host_cancel_queued(&n->host,s->host_generation,token)) {
        for(unsigned i=0;i<NDIS_RING_SLOTS;i++) if(n->callback_token[i]==token) {
            n->callback_token[i]=0;n->register_callback[i]=false;
        }
        done=true;
    }
    irq_restore(flags);return done;
}
static bool idle(void *context,uint32_t token)
{
    struct ndis_card_services *s=context;struct ndis_native *n=s->native;
    if(!n || !token || n->memory.generation!=s->host_generation) return false;
    if(cancel(context,token)) return true;
    uint32_t flags=irq_save();bool found=false;
    for(unsigned i=0;i<NDIS_RING_SLOTS;i++) found|=n->callback_token[i]==token || n->result_token[i]==token;
    const bool fenced=n->host.state!=NDIS_HOST_LIVE && !n->host.syscall_active && !n->host.depth &&
        n->task!=g_current && ((n->task && (n->task->state==T_BLOCKED || n->task->state==T_DEAD || n->task->state==T_ZOMBIE)) ||
                             (!n->task && n->host.state==NDIS_HOST_STOPPED));
    if(found && fenced) for(unsigned i=0;i<NDIS_RING_SLOTS;i++) if(n->callback_token[i]==token || n->result_token[i]==token) {
        n->callback_token[i]=n->result_token[i]=0;n->register_callback[i]=false;
    }
    irq_restore(flags);return !found || fenced;
}
static bool pause_service(void *context)
{
    struct ndis_card_services *s=context;struct ndis_native *n=s->native;
    if(!n || n->task!=g_current || !n->task || !n->host.syscall_active || s->revoked ||
       n->memory.generation!=s->host_generation || n->host.generation!=s->host_generation || !ndis_host_live(&n->host)) return false;
    /* A queued callback may enter Card Services after preempting poll's
     * publication/free loop. Wait on this protected kernel continuation;
     * don't turn that scheduling race into a driver-visible BUSY failure. */
    task_sleep_ms(1);
    return !s->revoked && n->memory.generation==s->host_generation &&
        n->host.generation==s->host_generation && ndis_host_live(&n->host);
}
int ndis_card_services_native(struct ndis_card_services *s,struct ndis_native *n,
                              struct pcc_dev *device,struct ndis_vxd_card_owner *owner)
{
    if(!s || !n || n->task || n->retained || s->pinned || s->cursors || s->clients) return 0;
    const struct ndis_card_memory memory={s,access_memory,read_memory,write_memory,allocate,release,pause_service};
    if(!ndis_card_services_owner(s,device,&memory,owner)) return 0;
    s->native=n;s->transport=(struct ndis_card_transport){s,callable,enqueue,complete,cancel,idle};return 1;
}
