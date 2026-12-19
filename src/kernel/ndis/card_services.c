/* PCMCIA 2.1 tuple packets, checked against original Win98 OTCETH.VXD
 * object 5:3220/3260/32A0 and its PCCARD wrapper, object 6:005B.
 * CIS operations use unchanged Linux v6.12 through pccard_client.
 * fx-ndis round 2: GetStatus, GetConfigurationInfo, ModifyConfiguration,
 * AccessConfigurationRegister, ResetCard and Request/ReleaseExclusive, the
 * PM events and the standard return codes. Packet layouts: SCO OpenServer 6
 * / UnixWare HDK D3pccard/D4pccard pages (Status, ModifyConfiguration,
 * AccessConfigurationRegister, ResetFunction, RelReqExclusive,
 * ConfigurationInfo, RequestConfiguration), K. Sasaki's DOS Card Services
 * tools (CS.H, CSK.C: GetStatus 6 bytes, GetConfigurationInfo 37 bytes,
 * event and return codes) and IBM's OS/2 PCMCIA reference (function and
 * event codes); sequences of the exclusive requests: Microsoft's Windows CE
 * CardRequestExclusive/CardReleaseExclusive pages; hardware side: Linux
 * (pccard_client.h). docs/design/ndis-fullmac-host.md, part 17.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "card_services.h"
#include "../drivers/pcmcia/pccard_client.h"
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
struct ndis_card_cursor {
    struct ndis_card_cursor *next;
    struct pcc_tuple *tuple;
    uint32_t token;
    uint16_t socket;
};
struct card_event {
    struct card_event *next;
    struct ndis_card_client *client; /* recipient while staged */
    struct ndis_card_event registers;
};
struct ndis_card_client {
    struct ndis_card_client *next;
    struct card_event *head,*tail;
    uint32_t callback,client_data,token;
    uint16_t handle,attributes,mask,socket_mask,client_word;
    uint8_t io[11],irq[8];
    bool io_reserved,irq_reserved,configured;
    unsigned windows;
    bool socket_mask_valid,closing,insertion_pending;
    uint8_t active; /* event function of the running token */
};
struct ndis_card_window {
    struct ndis_card_window *next;
    struct ndis_card_client *client;
    uint32_t size,speed;
    uint16_t handle,attributes;
    unsigned resource;
    bool wait;
};
/* The PC Card Standard return codes (Sasaki CS.H E_*, the values Linux
 * pcmcia-cs used): 07h is BAD_OFFSET, 08h BAD_PAGE, 17h BAD_SPEED. */
enum { CS_SUCCESS=0,CS_BAD_ARGS=0x1c,CS_BAD_ARG_LENGTH=0x1b,
       CS_BAD_SOCKET=0x0b,CS_NO_CARD=0x14,CS_UNSUPPORTED_FUNCTION=0x15,
       CS_NO_MORE_ITEMS=0x1f,CS_OUT_OF_RESOURCE=0x20,CS_GENERAL_FAILURE=0x19,
       CS_BAD_ATTRIBUTE=2,CS_BAD_HANDLE=0x21,CS_BUSY=0x18,CS_IN_USE=0x1e,
       CS_CONFIGURATION_LOCKED=0x1d,CS_BAD_IRQ=6,CS_BAD_VCC=0x0e,CS_BAD_VPP=0x0f,
       CS_BAD_OFFSET=7,CS_BAD_PAGE=8,CS_BAD_SPEED=0x17,CS_BAD_SIZE=0x0a };
/* Event codes (Sasaki CS.H EVENT_*, OS/2 PCMCIA reference). */
enum { EV_CARD_REMOVAL=0x05,EV_PM_RESUME=0x0b,EV_PM_SUSPEND=0x0c,EV_EXCLUSIVE_COMPLETE=0x0d,
       EV_EXCLUSIVE_REQUEST=0x0e,EV_RESET_PHYSICAL=0x0f,EV_RESET_REQUEST=0x10,EV_CARD_RESET=0x11,
       EV_CARD_INSERTION=0x40,EV_RESET_COMPLETE=0x80,EV_REGISTRATION_COMPLETE=0x82 };
static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0]|(unsigned)p[1]<<8); }
static uint32_t get32(const uint8_t *p)
{ return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static void put32(uint8_t *p,uint32_t v)
{ for(unsigned i=0;i<4;i++) p[i]=(uint8_t)(v>>(i*8)); }
static void put16(uint8_t *p,uint16_t v) { p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8); }
static struct ndis_card_client *client(struct ndis_card_services *s,uint16_t handle)
{
    for(struct ndis_card_client *c=s->clients;c;c=c->next)
        if(c->handle==handle && !c->closing) return c;
    return NULL;
}
static void free_events(struct ndis_card_services *s,struct ndis_card_client *c)
{
    while(c->head) {
        struct card_event *e=c->head;c->head=e->next;
        s->memory.free(s->memory.context,e,sizeof(*e));
    }
    c->tail=NULL;
}
static struct card_event *new_event(struct ndis_card_services *s,const struct ndis_card_client *c,
                                    uint8_t function,uint16_t socket,uint16_t info)
{
    struct card_event *e=s->memory.allocate(s->memory.context,sizeof(*e));
    if(e) *e=(struct card_event){.client=(struct ndis_card_client *)c,
                                 .registers={function,socket,info,c->client_word,c->client_data}};
    return e;
}
static void append_event(struct ndis_card_client *c,struct card_event *e)
{ if(c->tail) c->tail->next=e;else c->head=e;c->tail=e; }
/* RegisterClient attributes bit 3: CARD_INSERTION for a shared card;
 * bit 4: for a card another client uses exclusively (SCO RegisterClient). */
static bool insertion_allowed(const struct ndis_card_services *s,const struct ndis_card_client *c)
{ return c->attributes&(s->exclusive_client && s->exclusive_client!=c?0x10:0x08); }
static unsigned subscriptions(const struct ndis_card_services *s,const struct ndis_card_client *c,uint8_t function)
{
    /* Event mask classes (OS/2 PCMCIA reference, Windows CE EVENT_MASK_*):
     * bit 7 card detect (insertion/removal), bit 8 power management, bit 9
     * reset events. Masks select events, as in the original pcmcia-cs. */
    unsigned bit;
    if(c->closing || (function==EV_CARD_INSERTION && !insertion_allowed(s,c))) return 0;
    if(function==EV_CARD_INSERTION || function==EV_CARD_REMOVAL) bit=0x80;
    else if(function==EV_PM_RESUME || function==EV_PM_SUSPEND) bit=0x100;
    else if(function==EV_RESET_PHYSICAL || function==EV_RESET_REQUEST || function==EV_CARD_RESET) bit=0x200;
    else return 0;
    return !!(c->mask&bit)+(unsigned)(c->socket_mask_valid && (c->socket_mask&bit));
}
static bool owned(void *context,uint32_t generation,uint32_t host);
/* Every recipient's record is allocated before any event is published. */
struct staged { struct card_event *head,**tail;bool ok; };
static void stage(struct ndis_card_services *s,struct staged *t,struct ndis_card_client *c,uint8_t function,
                  uint16_t info,unsigned count)
{
    for(unsigned i=0;t->ok && i<count;i++) {
        struct card_event *e=new_event(s,c,function,s->socket,info);
        if(!e) t->ok=false;else { *t->tail=e;t->tail=&e->next; }
    }
}
static void stage_subscribed(struct ndis_card_services *s,struct staged *t,uint8_t function,uint16_t info)
{ for(struct ndis_card_client *c=s->clients;t->ok && c;c=c->next) stage(s,t,c,function,info,subscriptions(s,c,function)); }
static bool commit(struct ndis_card_services *s,struct staged *t)
{
    bool ok=t->ok && owned(s,s->generation,s->host_generation);
    while(t->head) {
        struct card_event *e=t->head;t->head=e->next;e->next=NULL;
        if(ok) append_event(e->client,e);else s->memory.free(s->memory.context,e,sizeof(*e));
    }
    t->tail=&t->head;return ok;
}
static bool owned(void *context,uint32_t generation,uint32_t host)
{
    const struct ndis_card_services *s=context;
    /* A retained insertion's client lease survives physical removal so
     * CARD_REMOVAL can be delivered and resource-release requests can run.
     * Every operation touching hardware still checks pcc_snapshot/owned. */
    return s && s->pinned && !s->revoked && generation==s->generation && host &&
        host==s->host_generation && pcc_generation(s->device)==generation;
}
static bool acquire(void *context,uint32_t generation,uint32_t host)
{
    struct ndis_card_services *s=context;
    if(!s || s->pinned || !host || generation!=s->generation || !pcc_retain(s->device,generation)) return false;
    struct pcc_state state;
    if(pcc_snapshot(s->device,generation,&state)) { pcc_release(s->device);return false; }
    s->socket=(uint16_t)(state.socket|(state.func<<8));
    s->pinned=true;s->revoked=false;s->host_generation=host;
    s->removing=s->removal_queued=false;
    return true;
}
static void revoke(void *context,uint32_t generation,uint32_t host)
{
    struct ndis_card_services *s=context;
    if(!s || generation!=s->generation || host!=s->host_generation) return;
    s->revoked=true;
    /* IRQ-safe: don't allocate, free, sleep or call a foreign routine.
     * Active callbacks remain pinned until the transport proves idle. */
    for(struct ndis_card_client *c=s->clients;c;c=c->next)
        if(c->token && s->transport.cancel(s->transport.context,c->token)) c->token=0;
}
static bool drained(void *context,uint32_t generation,uint32_t host)
{
    const struct ndis_card_services *s=context;
    if(!s || generation!=s->generation || host!=s->host_generation || !s->revoked || s->in_service || s->windows) return false;
    for(const struct ndis_card_client *c=s->clients;c;c=c->next)
        if(c->io_reserved || c->irq_reserved || c->configured ||
           (c->token && !s->transport.idle(s->transport.context,c->token))) return false;
    return true;
}
static void release(void *context,uint32_t generation,uint32_t host)
{
    struct ndis_card_services *s=context;
    if(!drained(s,generation,host) || !s->pinned) return;
    while(s->cursors) {
        struct ndis_card_cursor *c=s->cursors;s->cursors=c->next;
        pcc_tuple_close(c->tuple);s->memory.free(s->memory.context,c,sizeof(*c));
    }
    while(s->clients) {
        struct ndis_card_client *c=s->clients;s->clients=c->next;
        free_events(s,c);s->memory.free(s->memory.context,c,sizeof(*c));
    }
    s->reset_client=s->exclusive_client=s->exclusive_pending=NULL;s->reset_phase=s->exclusive_phase=0;
    pcc_release(s->device);s->pinned=false;s->host_generation=0;
}
static bool version(void *context,uint32_t generation,uint32_t *value)
{
    struct ndis_card_services *s=context;
    if(!value || !owned(s,generation,s->host_generation)) return false;
    *value=0x0400;return true; /* original Win98 PCCARD.VXD service 0 */
}
static uint32_t status_of(int error)
{ return !error?CS_SUCCESS:error==-ENOMEM?CS_OUT_OF_RESOURCE:error==-ENOSPC?CS_NO_MORE_ITEMS:
    error==-19?CS_NO_CARD:error==-EINVAL?CS_BAD_ARGS:error==-EACCES?CS_CONFIGURATION_LOCKED:
    error==-EBUSY?CS_BUSY:CS_GENERAL_FAILURE; } /* Linux ENODEV; -EACCES: not locked (pcmcia-cs) */
static struct ndis_card_cursor *cursor(struct ndis_card_services *s,const uint8_t packet[18])
{
    if(get32(packet+12)!=s->host_generation) return NULL;
    for(struct ndis_card_cursor *c=s->cursors;c;c=c->next)
        if(c->token==get32(packet+8) && c->socket==get16(packet)) return c;
    return NULL;
}
static uint32_t set_mask(struct ndis_card_services *s,struct ndis_card_client *c,bool local,uint16_t mask,bool valid)
{
    struct card_event *e=NULL;
    unsigned interest=local?(c->mask|(valid?mask:0)):(mask|(c->socket_mask_valid?c->socket_mask:0));
    if(!s->removing && c->insertion_pending && (interest&0x80) && insertion_allowed(s,c) && pcc_owned(s->device,s->generation)) {
        e=new_event(s,c,0x40,s->socket,0);
        if(!e) return CS_OUT_OF_RESOURCE;
        if(!owned(s,s->generation,s->host_generation)) { s->memory.free(s->memory.context,e,sizeof(*e));return CS_NO_CARD; }
    }
    if(local) { c->socket_mask_valid=valid;c->socket_mask=mask; } else c->mask=mask;
    if(e) { append_event(c,e);c->insertion_pending=false; }
    return CS_SUCCESS;
}
static uint32_t client_service(struct ndis_card_services *s,struct ndis_vxd_card_call *call)
{
    uint8_t packet[14];unsigned length=0;
    switch(call->function) {
    case 0x10:length=14;break; /* RegisterClient */
    case 2:length=0;break; /* DeregisterClient */
    case 0x2e:case 0x31:length=6;break; /* Get/SetEventMask */
    case 0x22:case 0x2f:length=4;break; /* Request/ReleaseSocketMask */
    default:return CS_UNSUPPORTED_FUNCTION;
    }
    if(call->bytes!=length) return CS_BAD_ARG_LENGTH;
    if(length && (call->buffer>UINT32_MAX-length ||
       !s->memory.access(s->memory.context,call->buffer,length,true) ||
       !s->memory.read(s->memory.context,call->buffer,packet,length))) return CS_BAD_ARGS;
    if(call->function==0x10) {
        unsigned attributes=get16(packet),kind=attributes&7;
        if((attributes&~0x1fu) || !kind || (kind&(kind-1)) || get16(packet+6) || (get16(packet+2)&~0xfffu)) return CS_BAD_ATTRIBUTE;
        if(!s->transport.callable || !s->transport.enqueue || !s->transport.complete ||
           !s->transport.cancel || !s->transport.idle) return CS_UNSUPPORTED_FUNCTION;
        if(!s->transport.callable(s->transport.context,call->callback)) return CS_BAD_ARGS;
        if(s->next_handle==UINT16_MAX) return CS_OUT_OF_RESOURCE;
        struct pcc_state state;
        if(pcc_snapshot(s->device,s->generation,&state)) return CS_NO_CARD;
        struct ndis_card_client *c=s->memory.allocate(s->memory.context,sizeof(*c));
        if(!c) return CS_OUT_OF_RESOURCE;
        *c=(struct ndis_card_client){.callback=call->callback,.attributes=(uint16_t)attributes,
            .mask=get16(packet+2),.client_word=get16(packet+4),.client_data=get32(packet+8),
            .insertion_pending=!!(attributes&0x18)};
        struct card_event *e=new_event(s,c,0x82,0,0);
        if(e) append_event(c,e);
        if(e && subscriptions(s,c,0x40)) {
            e=new_event(s,c,0x40,(uint16_t)(state.socket|(state.func<<8)),0);
            if(e) { append_event(c,e);c->insertion_pending=false; }
        }
        if(!e || !owned(s,s->generation,s->host_generation)) {
            free_events(s,c);s->memory.free(s->memory.context,c,sizeof(*c));return CS_OUT_OF_RESOURCE;
        }
        c->handle=++s->next_handle;c->next=s->clients;s->clients=c;
        call->client=c->handle;return CS_SUCCESS;
    }
    struct ndis_card_client *c=client(s,call->client);
    if(!c) return CS_BAD_HANDLE;
    if(call->function==2) {
        if(c->io_reserved || c->irq_reserved || c->configured || c->windows ||
           c==s->reset_client || c==s->exclusive_client || c==s->exclusive_pending) return CS_IN_USE;
        /* Invalidate immediately, including when called from the client's
         * own callback. The active token owns its closing record. */
        c->closing=true;
        if(c->token && s->transport.cancel(s->transport.context,c->token)) c->token=0;
        free_events(s,c);return CS_SUCCESS;
    }
    const uint16_t socket=s->socket;
    if(call->function==0x22) {
        if(get16(packet)!=socket) return CS_BAD_SOCKET;
        if(c->socket_mask_valid) return CS_IN_USE;
        if(get16(packet+2)&~0xfffu) return CS_BAD_ATTRIBUTE;
        return set_mask(s,c,true,get16(packet+2),true);
    }
    if(call->function==0x2f) {
        if(get16(packet)!=socket || !c->socket_mask_valid) return CS_BAD_SOCKET;
        return set_mask(s,c,true,0,false);
    }
    unsigned attributes=get16(packet);
    if(attributes&~1u || (call->function!=0x2e && (get16(packet+2)&~0xfffu))) return CS_BAD_ATTRIBUTE;
    bool local=attributes&1;
    if(local && get16(packet+4)!=socket) return CS_BAD_SOCKET;
    if(call->function==0x2e) {
        if(local && !c->socket_mask_valid) return CS_BAD_SOCKET;
        put16(packet+2,local?c->socket_mask:c->mask);
        return s->memory.write(s->memory.context,call->buffer,packet,6)?CS_SUCCESS:CS_BAD_ARGS;
    }
    if(local) {
        if(!c->socket_mask_valid) return CS_BAD_SOCKET;
    }
    return set_mask(s,c,local,get16(packet+2),local);
}
static bool window_speed(uint8_t code,uint32_t *speed)
{
    static const unsigned mantissa[16]={0,10,12,13,15,20,25,30,35,40,45,50,55,60,70,80};
    static const unsigned device[5]={0,250,200,150,100};
    unsigned m=(code>>3)&15,e=code&7;
    if(!m) { if(e>4) return false;*speed=device[e];return true; }
    uint32_t exponent=1;for(unsigned i=0;i<e;i++) exponent*=10;
    *speed=(mantissa[m]*exponent+9)/10;return true;
}
static unsigned window_flags(uint16_t attributes,bool wait)
{ return (attributes&2?0x20u:0)|(attributes&4?1u:0)|(attributes&8?2u:0)|(wait?0x40u:0); }
static bool release_window(struct ndis_card_services *s,struct ndis_card_window **position)
{
    struct ndis_card_window *w=*position;struct pcc_state state;
    if(pcc_release_window_owned(s->device,s->generation,&state,w->resource)) return false;
    *position=w->next;w->client->windows--;s->memory.free(s->memory.context,w,sizeof(*w));return true;
}
static uint32_t window_service(struct ndis_card_services *s,struct ndis_vxd_card_call *call)
{
    unsigned length=call->function==0x21?13:call->function==0x14?5:call->function==0x17?3:0;
    if(call->bytes!=length) return CS_BAD_ARG_LENGTH;
    uint8_t packet[13];
    if(length && (call->buffer>UINT32_MAX-length || !s->memory.access(s->memory.context,call->buffer,length,true) ||
       !s->memory.read(s->memory.context,call->buffer,packet,length))) return CS_BAD_ARGS;
    if(call->function==0x21) {
        struct ndis_card_client *c=client(s,call->client);struct pcc_state state;
        if(!c) return CS_BAD_HANDLE;
        if(get16(packet)!=s->socket) return CS_BAD_SOCKET;
        if(pcc_snapshot(s->device,s->generation,&state)) return CS_NO_CARD;
        unsigned attributes=get16(packet+2);uint32_t speed;
        if(attributes&~0x17eu) return CS_BAD_ATTRIBUTE;
        if(!window_speed(packet[12],&speed)) return CS_BAD_SPEED;
        uint32_t size=get32(packet+8);
        if((attributes&0x10) && (size&0x3fff)) return CS_BAD_SIZE;
        if((attributes&0x10) && !size) size=0x4000;
        unsigned resource=2;
        for(;resource<PCC_RESOURCES;resource++) {
            bool used=!!(state.resource[resource].flags&0x1c);
            for(struct ndis_card_window *w=s->windows;w;w=w->next) used|=w->resource==resource;
            if(!used) break;
        }
        if(resource==PCC_RESOURCES || s->next_handle==UINT16_MAX) return CS_OUT_OF_RESOURCE;
        struct ndis_card_window *w=s->memory.allocate(s->memory.context,sizeof(*w));
        if(!w) return CS_OUT_OF_RESOURCE;
        *w=(struct ndis_card_window){.client=c,.resource=resource,.attributes=(uint16_t)attributes,
            .speed=speed,.wait=!!(packet[12]&0x80),.handle=++s->next_handle};
        state.resource[resource]=(struct pcc_resource){get32(packet+4),size,window_flags(w->attributes,w->wait)};
        int e=pcc_request_window_owned(s->device,s->generation,&state,resource,speed);
        /* Even a failed controller operation may hold a real reservation.
         * Its adapter reports that window in the returned state so it can
         * be retained and retried, rather than forgotten on error. */
        bool reserved=!!(state.resource[resource].flags&0x1c);
        if(e && !reserved) { s->memory.free(s->memory.context,w,sizeof(*w));return status_of(e); }
        w->next=s->windows;s->windows=w;c->windows++;
        if(e) return status_of(e);
        w->size=state.resource[resource].end-state.resource[resource].start+1;
        put32(packet+4,state.resource[resource].start);put32(packet+8,w->size);
        if(!owned(s,s->generation,s->host_generation) || !s->memory.write(s->memory.context,call->buffer,packet,13)) {
            (void)release_window(s,&s->windows);return CS_BAD_ARGS;
        }
        call->client=w->handle;return CS_SUCCESS;
    }
    struct ndis_card_window **position=&s->windows;
    while(*position && (*position)->handle!=call->client) position=&(*position)->next;
    if(!*position) return CS_BAD_HANDLE;
    struct ndis_card_window *w=*position;
    if(call->function==0x1d) return release_window(s,position)?CS_SUCCESS:CS_GENERAL_FAILURE;
    struct pcc_state state;
    if(pcc_snapshot(s->device,s->generation,&state)) return CS_NO_CARD;
    if(call->function==0x14) {
        if(packet[4]) return CS_BAD_PAGE;
        uint64_t offset=get32(packet);
        if(w->attributes&0x100) offset*=w->size;
        if(offset>UINT32_MAX) return CS_BAD_ARGS;
        return status_of(pcc_map_mem_page_owned(s->device,s->generation,&state,w->resource,(unsigned)offset));
    }
    unsigned attributes=get16(packet);uint32_t speed=w->speed;bool wait=w->wait;
    if(attributes&~0x0eu) return CS_BAD_ATTRIBUTE;
    if(attributes&8) {
        if(!window_speed(packet[2],&speed)) return CS_BAD_SPEED;
        wait=!!(packet[2]&0x80);
    }
    uint16_t next=(uint16_t)((w->attributes&~6u)|(attributes&6u));
    int e=pcc_modify_window_owned(s->device,s->generation,&state,w->resource,window_flags(next,wait),speed);
    if(!e) { w->attributes=next;w->speed=speed;w->wait=wait; }
    return status_of(e);
}
static uint32_t resource_service(struct ndis_card_services *s,struct ndis_vxd_card_call *call)
{
    unsigned length=call->function==0x30?17:call->function==0x1e?2:
        (call->function==0x1f || call->function==0x1b)?11:8;
    if(call->bytes!=length) return CS_BAD_ARG_LENGTH;
    struct ndis_card_client *c=client(s,call->client);
    if(!c) return CS_BAD_HANDLE;
    uint8_t packet[17];
    if(call->buffer>UINT32_MAX-length || !s->memory.access(s->memory.context,call->buffer,length,true) ||
       !s->memory.read(s->memory.context,call->buffer,packet,length)) return CS_BAD_ARGS;
    if(get16(packet)!=s->socket) return CS_BAD_SOCKET;
    struct pcc_state state;
    const bool releasing=call->function==0x1b || call->function==0x1c || call->function==0x1e;
    if(releasing?pcc_cleanup_snapshot(s->device,s->generation,&state):pcc_snapshot(s->device,s->generation,&state)) return CS_NO_CARD;
    if(call->function==0x1e) {
        if(s->configuration_client!=c) return CS_BAD_HANDLE;
        int e=pcc_release_configuration(s->device,s->generation,&state);
        if(e) return status_of(e);
        c->configured=false;s->configuration_client=NULL;s->config_attributes=0;return CS_SUCCESS;
    }
    if(s->configuration_client) return CS_CONFIGURATION_LOCKED;
    if(call->function==0x30) {
        unsigned attributes=get16(packet+2);
        if((attributes&~2u) || (packet[16]&~15u) || (packet[7]!=1 && packet[7]!=2)) return CS_BAD_ATTRIBUTE;
        if(packet[4] && packet[4]!=state.vcc) return CS_BAD_VCC;
        if(packet[5]!=packet[6]) return CS_BAD_VPP;
        if((attributes&2) && !c->irq_reserved) return CS_BAD_IRQ;
        if(packet[7]==2 && !c->io_reserved) return CS_BAD_ARGS;
        state.vpp=packet[5];state.config_base=get32(packet+8);state.config_index=packet[15];state.config_regs=packet[16];
        state.config_flags=(attributes&2?1u:0)|(packet[7]==2?0x10u:0)|
            (c->irq_reserved && (get16(c->irq+2)&4)?4u:0);
        const uint8_t values[4]={packet[15],packet[12],packet[13],packet[14]};
        int e=pcc_configure_owned(s->device,s->generation,&state,values);
        if(e) return status_of(e);
        c->configured=true;s->configuration_client=c;
        memcpy(s->config_values,values,4);s->config_int_type=packet[7];s->config_present=packet[16];
        s->config_vpp=packet[5];s->config_attributes=(uint16_t)(0x100u|(attributes&2u));
        return CS_SUCCESS;
    }
    if(call->function==0x1b) {
        if(!c->io_reserved || memcmp(c->io,packet,11)) return CS_BAD_ARGS;
        struct ndis_card_client *other=NULL;
        for(struct ndis_card_client *p=s->clients;p;p=p->next) if(p!=c && p->io_reserved) { other=p;break; }
        if(!other) { int e=pcc_release_io(s->device,s->generation,&state);if(e) return status_of(e); }
        c->io_reserved=false;if(s->io_client==c) s->io_client=other;return CS_SUCCESS;
    }
    if(call->function==0x1c) {
        if(!c->irq_reserved || memcmp(c->irq,packet,8)) return CS_BAD_IRQ;
        /* ds.c owns the socket's actual IRQ reservation for all functions.
         * CS returns this client's interest; it must not detach a native
         * client or the controller's IRQ chain. */
        c->irq_reserved=false;
        if(s->irq_client==c) {
            s->irq_client=NULL;
            for(struct ndis_card_client *p=s->clients;p;p=p->next) if(p->irq_reserved) { s->irq_client=p;break; }
        }
        return CS_SUCCESS;
    }
    if(call->function==0x1f) {
        if(c->io_reserved) return CS_IN_USE;
        if((packet[5]|packet[9])&~0x1fu) return CS_BAD_ATTRIBUTE;
        if((packet[5]&0x18)==0x18 || (packet[9]&0x18)==0x18) return CS_BAD_ATTRIBUTE;
        if(!packet[4] || packet[10]>16) return CS_BAD_ARGS;
        if(s->io_client) {
            const uint8_t *old=s->io_client->io;
            for(unsigned i=0;i<2;i++) {
                unsigned offset=2+i*4;
                if(packet[offset+2]!=old[offset+2] || (get16(packet+offset) && get16(packet+offset)!=get16(old+offset)) ||
                   (packet[offset+2] && (!(packet[offset+3]&old[offset+3]&1) ||
                    ((packet[offset+3]^old[offset+3])&0x18)))) return CS_IN_USE;
                put16(packet+offset,get16(old+offset));
            }
            if(packet[10]!=old[10]) return CS_IN_USE;
            if(!s->memory.write(s->memory.context,call->buffer,packet,11)) return CS_BAD_ARGS;
            memcpy(c->io,packet,11);c->io_reserved=true;return CS_SUCCESS;
        }
        for(unsigned i=0;i<2;i++) {
            unsigned offset=2+i*4,ports=packet[offset+2];uint32_t base=get16(packet+offset);
            if(base+ports>0x10000) return CS_BAD_ARGS;
            state.resource[i]=(struct pcc_resource){base,ports,0x100u|(packet[offset+3]&0x18u)};
        }
        state.io_lines=packet[10];
        int e=pcc_request_io_owned(s->device,s->generation,&state);
        if(e) return status_of(e);
        /* Remember the actual returned ranges before attempting the guest
         * copy: an output fault must still be able to return the lease. */
        for(unsigned i=0;i<2;i++) put16(packet+2+i*4,(uint16_t)state.resource[i].start);
        memcpy(c->io,packet,11);c->io_reserved=true;s->io_client=c;
        if(!owned(s,s->generation,s->host_generation) || !s->memory.write(s->memory.context,call->buffer,packet,11)) {
            if(!pcc_release_io(s->device,s->generation,&state)) { c->io_reserved=false;s->io_client=NULL; }
            return CS_BAD_ARGS;
        }
        return CS_SUCCESS;
    }
    if(c->irq_reserved) return CS_IN_USE;
    unsigned attributes=get16(packet+2),line=state.irq;
    if((attributes&~0x0fu) || (attributes&3)==3) return CS_BAD_ATTRIBUTE;
    if(s->irq_client && (!(attributes&3) || (attributes&3)!=(get16(s->irq_client->irq+2)&3))) return CS_IN_USE;
    /* IRQInfo is the CIS IRQ descriptor, not a Linux IRQ number supplied
     * by foreign code. The pinned socket has already allocated its line. */
    if(line>=16 || !line || ((packet[5]&0x10)?!(get16(packet+6)&(1u<<line)):(packet[5]&15)!=line)) return CS_BAD_IRQ;
    packet[4]=(uint8_t)line;
    if(!s->memory.write(s->memory.context,call->buffer,packet,8)) return CS_BAD_ARGS;
    memcpy(c->irq,packet,8);c->irq_reserved=true;if(!s->irq_client) s->irq_client=c;return CS_SUCCESS;
}
/* fx-ndis round 2 ------------------------------------------------------- */
/* First data bytes of the first tuple with this code; false when absent. */
static bool tuple_bytes(struct ndis_card_services *s,uint8_t want,uint8_t *out,size_t bytes)
{
    struct pcc_tuple *t=NULL;uint8_t code=0,length=0;size_t copied=0,total=0;
    bool ok=!pcc_tuple_open(s->device,s->generation,want,0,&t) && !pcc_tuple_next(t,&code,&length) &&
        code==want && !pcc_tuple_read(t,0,out,bytes,&copied,&total) && copied==bytes;
    if(t) pcc_tuple_close(t);
    return ok;
}
static bool sequence_running(const struct ndis_card_services *s) { return s->reset_phase || s->exclusive_phase; }
/* Write the whole packet back, or BAD_ARGS. */
static uint32_t reply(struct ndis_card_services *s,struct ndis_vxd_card_call *call,const uint8_t *packet,unsigned length)
{ return owned(s,s->generation,s->host_generation) && s->memory.write(s->memory.context,call->buffer,packet,length)?CS_SUCCESS:CS_BAD_ARGS; }
/* GetConfigurationInfo 04h, GetStatus 0Ch, ResetCard 11h, ModifyConfiguration
 * 27h, RequestExclusive 2Ch, ReleaseExclusive 2Dh, AccessConfigurationRegister 36h. */
static uint32_t card_service(struct ndis_card_services *s,struct ndis_vxd_card_call *call)
{
    uint8_t packet[37]={0};unsigned length;
    switch(call->function) {
    case 0x04:length=37;break;
    case 0x0c:length=6;break;
    case 0x27:length=7;break;
    case 0x36:length=call->bytes==5 || call->bytes==8 || call->bytes==9?call->bytes:5;break;
    default:length=4;break; /* 11h, 2Ch, 2Dh */
    }
    if(call->bytes!=length) return CS_BAD_ARG_LENGTH;
    if(call->buffer>UINT32_MAX-length || !s->memory.access(s->memory.context,call->buffer,length,true) ||
       !s->memory.read(s->memory.context,call->buffer,packet,length)) return CS_BAD_ARGS;
    struct ndis_card_client *c=client(s,call->client);
    /* GetConfigurationInfo, GetStatus and AccessConfigurationRegister take
     * no client handle (SCO D3pccard, Sasaki CSK.C); the others do. */
    if(call->function!=0x04 && call->function!=0x0c && call->function!=0x36 && !c) return CS_BAD_HANDLE;
    if(get16(packet)!=s->socket) return CS_BAD_SOCKET;
    struct pcc_state state;
    if(call->function==0x2d) {
        /* SCO ReleaseExclusive: CARD_REMOVAL back to the client, then
         * CARD_INSERTION to every registered client (attributes bit 3). */
        if(get16(packet+2)) return CS_BAD_ATTRIBUTE;
        if(s->exclusive_client!=c) return s->exclusive_pending==c?CS_BUSY:s->exclusive_client?CS_IN_USE:CS_BAD_ARGS;
        if(s->removing) { s->exclusive_client=NULL;return CS_SUCCESS; }
        s->exclusive_client=NULL;
        struct staged t={NULL,&t.head,pcc_owned(s->device,s->generation)};
        stage(s,&t,c,EV_CARD_REMOVAL,0,1);
        for(struct ndis_card_client *p=s->clients;t.ok && p;p=p->next) stage(s,&t,p,EV_CARD_INSERTION,0,subscriptions(s,p,EV_CARD_INSERTION));
        if(commit(s,&t)) {
            /* each recipient has its insertion now (set_mask must not repeat it) */
            for(struct ndis_card_client *p=s->clients;p;p=p->next) if(subscriptions(s,p,EV_CARD_INSERTION)) p->insertion_pending=false;
            return CS_SUCCESS;
        }
        s->exclusive_client=c;return owned(s,s->generation,s->host_generation)?CS_OUT_OF_RESOURCE:CS_NO_CARD;
    }
    if(pcc_snapshot(s->device,s->generation,&state)) return CS_NO_CARD;
    if(call->function==0x0c) {
        uint16_t card=0,socket=0;
        int e=pcc_status_owned(s->device,s->generation,&card,&socket);
        if(e) return e==-19?CS_NO_CARD:CS_GENERAL_FAILURE;
        put16(packet+2,card);put16(packet+4,socket);
        return reply(s,call,packet,6);
    }
    if(call->function==0x04) {
        const bool configured=!!s->configuration_client;
        put16(packet+2,configured?s->config_attributes:0);
        packet[4]=(uint8_t)state.vcc;
        packet[5]=packet[6]=(uint8_t)(configured?s->config_vpp:state.vpp);
        packet[7]=configured?s->config_int_type:1;
        put32(packet+8,state.config_base);
        if(configured) {
            packet[12]=s->config_values[1];packet[13]=s->config_values[2];packet[14]=s->config_values[3];
            packet[15]=s->config_values[0];packet[16]=s->config_present;
        } else packet[16]=(uint8_t)(state.config_regs&0x0f);
        uint8_t data[2]={0,0};
        if(tuple_bytes(s,0x01,data,1)) packet[17]=data[0]>>4; /* CISTPL_DEVICE: device type code */
        if(tuple_bytes(s,0x21,data,2)) { packet[18]=data[0];packet[19]=data[1]; } /* CISTPL_FUNCID */
        put16(packet+20,state.has_manf_id?(uint16_t)state.manf_id:0);
        put16(packet+22,state.has_card_id?(uint16_t)state.card_id:0);
        packet[24]=configured?(uint8_t)(s->config_present&0x0f):0;
        if(s->irq_client) { packet[25]=s->irq_client->irq[4];packet[26]=s->irq_client->irq[2];packet[27]=s->irq_client->irq[3]; }
        if(s->io_client) memcpy(packet+28,s->io_client->io+2,9);
        uint32_t status=reply(s,call,packet,37);
        if(!status) call->client=configured?s->configuration_client->handle:0;
        return status;
    }
    if(call->function==0x36) {
        /* PC Card 2.1: Action, Offset (bytes from ConfigBase), Value; SCO's
         * longer form has a 32-bit Value and a CardBus register number. */
        const bool write=packet[2]==1;
        if(packet[2]>1) return CS_BAD_ARGS;
        if(length==9 && packet[8]) return CS_BAD_ARGS; /* CardBus configuration space */
        if(write && length>5 && get32(packet+4)>0xff) return CS_BAD_ARGS;
        if(!s->configuration_client) return CS_CONFIGURATION_LOCKED;
        uint8_t value=packet[4];
        int e=pcc_config_register_owned(s->device,s->generation,write,packet[3],&value);
        if(e) return status_of(e);
        if(write) return CS_SUCCESS;
        if(length>5) put32(packet+4,value);else packet[4]=value;
        return reply(s,call,packet,length);
    }
    if(call->function==0x27) {
        /* SCO ModifyConfiguration(D3pccard/D4pccard): bit 1 enable IRQ
         * steering, bit 2 IRQ change valid, bit 3 ignored (it "can not
         * change ... VCC"), bits 4/5 Vpp1/Vpp2 change valid, bit 6 enable
         * DMA, bit 7 DMA change valid, bit 9 VSOVERRIDE (it only matters
         * when Vcc is applied, which this service cannot do); bits 0, 8 and
         * 10-15 reserved. The socket has one Vpp supply (Linux
         * socket_state_t), so Vpp1 and Vpp2 must end equal, as Linux
         * pcmcia_modify_configuration requires. */
        unsigned attributes=get16(packet+2);
        if(attributes&~0x2feu) return CS_BAD_ATTRIBUTE;
        if(!s->configuration_client) return CS_CONFIGURATION_LOCKED;
        if(s->configuration_client!=c) return CS_BAD_HANDLE;
        /* RequestConfiguration assigns no DMA channel: enabling one cannot
         * be done; disabling the absent channel changes nothing. */
        if((attributes&0xc0)==0xc0) return CS_BAD_ATTRIBUTE;
        const bool irq=attributes&4,enable=attributes&2;
        const uint8_t vpp1=attributes&0x10?packet[5]:s->config_vpp,vpp2=attributes&0x20?packet[6]:s->config_vpp;
        const bool vpp=attributes&0x30;
        if(vpp && (vpp1!=vpp2 || (vpp1!=0 && vpp1!=33 && vpp1!=50 && vpp1!=120))) return CS_BAD_VPP;
        if(irq && enable && !c->irq_reserved) return CS_BAD_IRQ;
        const uint8_t old=s->config_vpp;
        if(vpp && vpp1!=old) {
            int e=pcc_vpp_owned(s->device,s->generation,&state,vpp1);
            if(e) return e==-EIO?CS_BAD_VPP:status_of(e);
            s->config_vpp=vpp1;
        }
        if(irq) {
            int e=pcc_irq_steering_owned(s->device,s->generation,&state,enable);
            if(e) {
                /* all or nothing: the Vpp set above is put back */
                if(vpp && vpp1!=old && !pcc_vpp_owned(s->device,s->generation,&state,old)) s->config_vpp=old;
                return e==-EINVAL?CS_BAD_IRQ:e==-EIO?CS_BAD_ATTRIBUTE:status_of(e);
            }
            s->config_attributes=(uint16_t)((s->config_attributes&~2u)|(enable?2u:0));
        }
        return CS_SUCCESS;
    }
    if(get16(packet+2)) return CS_BAD_ATTRIBUTE;
    if(sequence_running(s)) return CS_BUSY;
    if(s->exclusive_client && s->exclusive_client!=c) return CS_IN_USE;
    struct staged t={NULL,&t.head,pcc_owned(s->device,s->generation)};
    if(call->function==0x11) {
        /* SCO ResetFunction: IN_USE while another client's configuration
         * holds the card; the result arrives as RESET_COMPLETE. */
        if(s->configuration_client && s->configuration_client!=c) return CS_IN_USE;
        stage_subscribed(s,&t,EV_RESET_REQUEST,0);
        if(!commit(s,&t)) return owned(s,s->generation,s->host_generation)?CS_OUT_OF_RESOURCE:CS_NO_CARD;
        s->reset_client=c;s->reset_refusal=0;s->reset_status=0;s->reset_phase=1;
        return CS_SUCCESS;
    }
    /* RequestExclusive: EXCLUSIVE_REQUEST to every other client (no event
     * mask class covers it); the grant or denial is EXCLUSIVE_COMPLETE. */
    if(s->exclusive_client==c) return CS_IN_USE;
    for(struct ndis_card_client *p=s->clients;t.ok && p;p=p->next) if(p!=c) stage(s,&t,p,EV_EXCLUSIVE_REQUEST,0,!p->closing);
    if(!commit(s,&t)) return owned(s,s->generation,s->host_generation)?CS_OUT_OF_RESOURCE:CS_NO_CARD;
    s->exclusive_pending=c;s->exclusive_refusal=0;s->exclusive_phase=1;
    return CS_SUCCESS;
}
/* A callback's nonzero return refuses RESET_REQUEST or EXCLUSIVE_REQUEST. */
static void refused(struct ndis_card_services *s,uint8_t function,uint32_t status)
{
    if(!(status&0xffff)) return;   /* Card Services status codes are 16-bit (review r1 finding 4) */
    uint32_t code=status&0xffff;
    if(function==EV_RESET_REQUEST && s->reset_phase==1 && !s->reset_refusal) s->reset_refusal=code;
    if(function==EV_EXCLUSIVE_REQUEST && s->exclusive_phase==1 && !s->exclusive_refusal) s->exclusive_refusal=code;
}
static bool quiet(const struct ndis_card_services *s)
{
    for(const struct ndis_card_client *c=s->clients;c;c=c->next) if(c->head || c->token) return false;
    return true;
}
/* The PC Card Standard sequences, one step per quiet poll: every event of
 * the previous step has been delivered and its callback has returned. */
static void sequences(struct ndis_card_services *s)
{
    if(!sequence_running(s) || !quiet(s)) return;
    const bool gone=s->removing || s->revoked || !owned(s,s->generation,s->host_generation);
    struct staged t={NULL,&t.head,!gone};
    if(s->reset_phase) {
        struct ndis_card_client *c=s->reset_client;
        if(gone) { s->reset_phase=0;s->reset_client=NULL;return; } /* CARD_REMOVAL replaces it */
        if(s->reset_phase==1) {
            if(s->reset_refusal) {
                stage(s,&t,c,EV_RESET_COMPLETE,(uint16_t)s->reset_refusal,1);
                if(commit(s,&t)) { s->reset_phase=0;s->reset_client=NULL; }
                return;
            }
            stage_subscribed(s,&t,EV_RESET_PHYSICAL,0);
            if(commit(s,&t)) s->reset_phase=2;
            return;
        }
        if(s->reset_phase==2) {
            /* Linux pcmcia_reset_card: the clients' suspend, the socket
             * reset, then resume; the explicit configuration is rewritten. */
            int e=pcc_reset_owned(s->device,s->generation);
            if(e==-EAGAIN) return;
            /* The engine serves one 16-bit insertion: -EPERM (CardBus)
             * cannot occur and would be a general failure. */
            s->reset_status=(uint16_t)status_of(e);s->reset_phase=3;
            if(!owned(s,s->generation,s->host_generation)) { s->reset_phase=0;s->reset_client=NULL;return; }
        }
        stage_subscribed(s,&t,EV_CARD_RESET,0);
        stage(s,&t,c,EV_RESET_COMPLETE,s->reset_status,1);
        if(commit(s,&t)) { s->reset_phase=0;s->reset_client=NULL; }
        return;
    }
    struct ndis_card_client *c=s->exclusive_pending;
    if(gone) { s->exclusive_phase=0;s->exclusive_pending=NULL;return; }
    if(s->exclusive_refusal) {
        stage(s,&t,c,EV_EXCLUSIVE_COMPLETE,(uint16_t)s->exclusive_refusal,1);
        if(commit(s,&t)) { s->exclusive_phase=0;s->exclusive_pending=NULL; }
        return;
    }
    /* Windows CE CardRequestExclusive: CARD_REMOVAL to the other clients,
     * then CARD_INSERTION and EXCLUSIVE_COMPLETE to the requester. */
    for(struct ndis_card_client *p=s->clients;t.ok && p;p=p->next)
        if(p!=c) stage(s,&t,p,EV_CARD_REMOVAL,0,subscriptions(s,p,EV_CARD_REMOVAL));
    stage(s,&t,c,EV_CARD_INSERTION,0,1);
    stage(s,&t,c,EV_EXCLUSIVE_COMPLETE,0,1);
    if(commit(s,&t)) { s->exclusive_client=c;s->exclusive_pending=NULL;s->exclusive_phase=0;c->insertion_pending=false; }
}
bool ndis_card_services_cleanup(struct ndis_card_services *s)
{
    if(!s || !s->pinned || !s->revoked || s->in_service) return false;
    for(struct ndis_card_client *c=s->clients;c;c=c->next)
        if(c->token && !s->transport.idle(s->transport.context,c->token)) return false;
    s->in_service++;
    struct pcc_state state;bool ok=true;
    while(s->windows && ok) ok=release_window(s,&s->windows);
    if(ok && s->configuration_client) {
        if(pcc_release_configuration(s->device,s->generation,&state)) ok=false;
        else { s->configuration_client->configured=false;s->configuration_client=NULL;s->config_attributes=0; }
    }
    if(ok && s->io_client) {
        if(pcc_release_io(s->device,s->generation,&state)) ok=false;
        else { for(struct ndis_card_client *c=s->clients;c;c=c->next) c->io_reserved=false;s->io_client=NULL; }
    }
    if(ok && s->irq_client) { for(struct ndis_card_client *c=s->clients;c;c=c->next) c->irq_reserved=false;s->irq_client=NULL; }
    s->in_service--;return ok;
}
bool ndis_card_services_event(struct ndis_card_services *s,uint8_t function,uint16_t info)
{
    if(!s || s->in_service || (function!=EV_CARD_INSERTION && function!=EV_CARD_REMOVAL &&
       function!=EV_PM_RESUME && function!=EV_PM_SUSPEND) || !owned(s,s->generation,s->host_generation)) return false;
    s->in_service++;
    /* Stage every recipient before publishing any event; no recipient cap. */
    struct staged t={NULL,&t.head,function==EV_CARD_REMOVAL || pcc_owned(s->device,s->generation)};
    stage_subscribed(s,&t,function,info);
    bool ok=commit(s,&t);
    s->in_service--;return ok;
}
int ndis_card_services_power(struct ndis_card_services *s,bool suspend)
{
    if(!s) return -EINVAL;
    if(s->in_service) return -EAGAIN;
    if(s->removing || !owned(s,s->generation,s->host_generation) || !pcc_owned(s->device,s->generation)) return -ENODEV;
    return ndis_card_services_event(s,suspend?EV_PM_SUSPEND:EV_PM_RESUME,0)?0:-ENOMEM;
}
bool ndis_card_services_busy(const struct ndis_card_services *s)
{
    if(!s) return false;
    for(const struct ndis_card_client *c=s->clients;c;c=c->next) if(c->head || c->token) return true;
    return false;
}
int ndis_card_services_remove(struct ndis_card_services *s,uint16_t info)
{
    if(!s || !owned(s,s->generation,s->host_generation)) return -19;
    if(s->in_service) return -EAGAIN;
    /* Closing admission precedes allocation: even an OOM retry must not
     * allow another client to appear after the removal recipient list. */
    s->removing=true;
    if(!s->removal_queued) {
        if(!ndis_card_services_event(s,5,info)) return owned(s,s->generation,s->host_generation)?-ENOMEM:-ENODEV;
        s->removal_queued=true;
    }
    ndis_card_services_poll(s);
    if(!owned(s,s->generation,s->host_generation)) return -19;
    if(s->in_service) return -EAGAIN;
    for(struct ndis_card_client *c=s->clients;c;c=c->next)
        if(c->head || c->token) return -EAGAIN;
    return 0;
}
void ndis_card_services_poll(struct ndis_card_services *s)
{
    if(!s || !s->pinned || s->in_service) return;
    s->in_service++;
    for(struct ndis_card_client **p=&s->clients;*p;) {
        struct ndis_card_client *c=*p;
        uint32_t status=0;
        if(c->token && s->transport.complete(s->transport.context,c->token,&status)) {
            c->token=0;refused(s,c->active,status);
        } else if(c->token && (s->revoked || c->closing) && s->transport.idle(s->transport.context,c->token)) c->token=0;
        if(c->closing && !c->token) {
            *p=c->next;free_events(s,c);s->memory.free(s->memory.context,c,sizeof(*c));continue;
        }
        if(!c->token && !c->closing && c->head && owned(s,s->generation,s->host_generation)) {
            struct card_event *e=c->head;uint32_t token=0;
            if(s->transport.enqueue(s->transport.context,c->callback,&e->registers,&token) && token) {
                c->token=token;c->active=e->registers.function;c->head=e->next;if(!c->head) c->tail=NULL;
                s->memory.free(s->memory.context,e,sizeof(*e));
            }
        }
        p=&c->next;
    }
    sequences(s);
    s->in_service--;
}
static void poll_owner(void *context,uint32_t generation,uint32_t host)
{
    struct ndis_card_services *s=context;
    if(owned(s,generation,host)) ndis_card_services_poll(s);
}
static int cleanup_owner(void *context,uint32_t generation,uint32_t host)
{
    struct ndis_card_services *s=context;
    if(!s || !s->pinned || !s->revoked || s->generation!=generation || s->host_generation!=host) return -EINVAL;
    if(s->in_service) return -EAGAIN;
    for(struct ndis_card_client *c=s->clients;c;c=c->next)
        if(c->token && !s->transport.idle(s->transport.context,c->token)) return -EAGAIN;
    return ndis_card_services_cleanup(s)?0:-EIO;
}
static int remove_owner(void *context,uint32_t generation,uint32_t host)
{
    struct ndis_card_services *s=context;
    return owned(s,generation,host)?ndis_card_services_remove(s,0):-ENODEV;
}
static bool services(void *context,uint32_t generation,uint32_t host,struct ndis_vxd_card_call *call)
{
    struct ndis_card_services *s=context;
    if(!call || !owned(s,generation,host)) return false;
    while(s->in_service) {
        if(!s->memory.pause || !s->memory.pause(s->memory.context)) {
            call->status=CS_BUSY;return owned(s,generation,host);
        }
        if(!owned(s,generation,host)) return false;
    }
    s->in_service++;
    uint32_t status=CS_UNSUPPORTED_FUNCTION;
    uint8_t packet[275]={0};
    if(s->removing && (call->function==0x10 || call->function==0x1f || call->function==0x20 ||
       call->function==0x30 || call->function==0x21 || call->function==0x22 || call->function==0x11 ||
       call->function==0x2c || call->function==0x27 || call->function==0x36)) {
        status=CS_NO_CARD;goto done;
    }
    if(call->function==0x10 || call->function==2 || call->function==0x2e ||
       call->function==0x31 || call->function==0x22 || call->function==0x2f) {
        status=client_service(s,call);goto done;
    }
    if(call->function==0x1f || call->function==0x1b || call->function==0x20 || call->function==0x1c ||
       call->function==0x30 || call->function==0x1e) {
        status=resource_service(s,call);goto done;
    }
    if(call->function==0x21 || call->function==0x14 || call->function==0x17 || call->function==0x1d) {
        status=window_service(s,call);goto done;
    }
    if(call->function==0x04 || call->function==0x0c || call->function==0x11 || call->function==0x27 ||
       call->function==0x2c || call->function==0x2d || call->function==0x36) {
        status=card_service(s,call);goto done;
    }
    if(call->function==0x0b) {
        static const char vendor[]="CiukiOS Card Services";
        if(call->bytes<4) { status=CS_BAD_ARG_LENGTH;goto done; }
        if(call->buffer>UINT32_MAX-call->bytes || !s->memory.access(s->memory.context,call->buffer,call->bytes,true)) {
            status=CS_BAD_ARGS;goto done;
        }
        unsigned sockets=pcc_socket_count(),bytes=14;
        /* The variable vendor string is optional when no complete string
         * fits. Never return an unterminated partial vendor string. */
        if(call->bytes>=14+sizeof(vendor)) {
            memcpy(packet+14,vendor,sizeof(vendor));bytes+=sizeof(vendor);packet[12]=sizeof(vendor);
        }
        if(bytes>call->bytes) bytes=call->bytes;
        packet[0]=(uint8_t)bytes;packet[1]=(uint8_t)(bytes>>8);packet[2]='C';packet[3]='S';
        packet[4]=(uint8_t)sockets;packet[5]=(uint8_t)(sockets>>8);
        packet[6]=0;packet[7]=1;packet[8]=0x10;packet[9]=2;packet[10]=14;
        status=owned(s,generation,host) && s->memory.write(s->memory.context,call->buffer,packet,bytes)?CS_SUCCESS:CS_BAD_ARGS;
        goto done;
    }
    unsigned minimum=call->function==0x0d?20u:18u;
    if(call->function!=7 && call->function!=10 && call->function!=13) goto done;
    if(call->bytes<minimum) { status=CS_BAD_ARG_LENGTH;goto done; }
    /* Preflight all requested storage before touching the cursor, including
     * the output half of an in/out packet. No wrapped guest interval. */
    if(call->buffer>UINT32_MAX-call->bytes ||
       !s->memory.access(s->memory.context,call->buffer,call->bytes,true) ||
       !s->memory.read(s->memory.context,call->buffer,packet,minimum)) { status=CS_BAD_ARGS;goto done; }
    struct pcc_state state;
    if(pcc_snapshot(s->device,generation,&state)) { status=CS_NO_CARD;goto done; }
    /* The high byte is the function number on a multifunction PC Card. */
    if(get16(packet)!=(state.socket|(state.func<<8))) { status=CS_BAD_SOCKET;goto done; }
    if(call->function==0x0d) {
        struct ndis_card_cursor *c=cursor(s,packet);
        if(!c) { status=CS_BAD_ARGS;goto done; }
        size_t copied=0,length=0;size_t capacity=get16(packet+16);
        if(capacity>call->bytes-20u) capacity=call->bytes-20u;
        if(capacity>255) capacity=255;
        int e=pcc_tuple_read(c->tuple,packet[5],packet+20,capacity,&copied,&length);
        status=status_of(e);
        if(e) goto done;
        packet[18]=(uint8_t)length;packet[19]=(uint8_t)(length>>8);
        if(!owned(s,generation,host) || !s->memory.write(s->memory.context,call->buffer,packet,20u+(uint32_t)copied)) status=CS_BAD_ARGS;
    } else {
        struct ndis_card_cursor *c=s->memory.allocate(s->memory.context,sizeof(*c));
        if(!c) { status=CS_OUT_OF_RESOURCE;goto done; }
        memset(c,0,sizeof(*c));
        int e;
        if(call->function==7) e=pcc_tuple_open(s->device,generation,packet[4],get16(packet+2),&c->tuple);
        else {
            struct ndis_card_cursor *previous=cursor(s,packet);
            e=previous?pcc_tuple_clone(previous->tuple,packet[4],get16(packet+2),&c->tuple):-EINVAL;
        }
        uint8_t code=0,length=0;
        if(!e) e=pcc_tuple_next(c->tuple,&code,&length);
        if(!e && s->next_cursor==UINT32_MAX) e=-ENOMEM;
        status=status_of(e);
        if(!e) {
            c->token=++s->next_cursor;c->socket=get16(packet);
            /* These fields are implementation-private in the CS packet.
             * Only a nonce crosses the boundary; no Linux cursor/pointer. */
            packet[6]=packet[7]=0;put32(packet+8,c->token);put32(packet+12,host);
            packet[16]=code;packet[17]=length;
            if(!owned(s,generation,host) || !s->memory.write(s->memory.context,call->buffer,packet,18)) status=CS_BAD_ARGS;
        }
        if(status) { pcc_tuple_close(c->tuple);s->memory.free(s->memory.context,c,sizeof(*c)); }
        else { c->next=s->cursors;s->cursors=c; }
    }
 done:
    if(status==CS_UNSUPPORTED_FUNCTION && !(s->unsupported_logged[call->function>>5]&(1u<<(call->function&31u)))) {
        s->unsupported_logged[call->function>>5]|=1u<<(call->function&31u);
        klog("[ndis] Card Services socket %u: function %02x answers UNSUPPORTED_FUNCTION",(unsigned)s->socket,(unsigned)call->function);
    }
    call->status=status;s->in_service--;
    return owned(s,generation,host);
}
int ndis_card_services_owner(struct ndis_card_services *s,struct pcc_dev *device,
                             const struct ndis_card_memory *memory,struct ndis_vxd_card_owner *out)
{
    if(!s || !device || !memory || !out || s->pinned || s->cursors || s->clients || s->windows || !memory->access ||
       !memory->read || !memory->write || !memory->allocate || !memory->free) return 0;
    uint32_t generation=pcc_generation(device);
    if(!generation || !pcc_owned(device,generation)) return 0;
    s->device=device;s->generation=generation;s->memory=*memory;
    *out=(struct ndis_vxd_card_owner){.context=s,.generation=generation,.acquire=acquire,.owned=owned,
        .version=version,.services=services,.revoke=revoke,.drained=drained,.release=release,.poll=poll_owner,
        .cleanup=cleanup_owner,.remove=remove_owner};
    return 1;
}
