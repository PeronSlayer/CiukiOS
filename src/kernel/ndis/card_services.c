/* PCMCIA 2.1 tuple packets, checked against original Win98 OTCETH.VXD
 * object 5:3220/3260/32A0 and its PCCARD wrapper, object 6:005B.
 * CIS operations use unchanged Linux v6.12 through pccard_client.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "card_services.h"
#include "../drivers/pcmcia/pccard_client.h"
#include <ciuki/kernel.h>
struct ndis_card_cursor {
    struct ndis_card_cursor *next;
    struct pcc_tuple *tuple;
    uint32_t token;
    uint16_t socket;
};
enum { CS_SUCCESS=0,CS_BAD_ARGS=0x1c,CS_BAD_ARG_LENGTH=0x1b,
       CS_BAD_SOCKET=0x0b,CS_NO_CARD=0x14,CS_UNSUPPORTED_FUNCTION=0x15,
       CS_NO_MORE_ITEMS=0x1f,CS_OUT_OF_RESOURCE=0x20,CS_GENERAL_FAILURE=0x19 };
static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0]|(unsigned)p[1]<<8); }
static uint32_t get32(const uint8_t *p)
{ return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static void put32(uint8_t *p,uint32_t v)
{ for(unsigned i=0;i<4;i++) p[i]=(uint8_t)(v>>(i*8)); }
static bool owned(void *context,uint32_t generation,uint32_t host)
{
    const struct ndis_card_services *s=context;
    return s && s->pinned && !s->revoked && generation==s->generation && host &&
        host==s->host_generation && pcc_owned(s->device,generation);
}
static bool acquire(void *context,uint32_t generation,uint32_t host)
{
    struct ndis_card_services *s=context;
    if(!s || s->pinned || !host || generation!=s->generation || !pcc_retain(s->device,generation)) return false;
    s->pinned=true;s->revoked=false;s->host_generation=host;
    return true;
}
static void revoke(void *context,uint32_t generation,uint32_t host)
{
    struct ndis_card_services *s=context;
    if(s && generation==s->generation && host==s->host_generation) s->revoked=true;
}
static bool drained(void *context,uint32_t generation,uint32_t host)
{
    const struct ndis_card_services *s=context;
    return s && generation==s->generation && host==s->host_generation && s->revoked && !s->in_service;
}
static void release(void *context,uint32_t generation,uint32_t host)
{
    struct ndis_card_services *s=context;
    if(!drained(s,generation,host) || !s->pinned) return;
    while(s->cursors) {
        struct ndis_card_cursor *c=s->cursors;s->cursors=c->next;
        pcc_tuple_close(c->tuple);s->memory.free(s->memory.context,c,sizeof(*c));
    }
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
    error==-19?CS_NO_CARD:error==-EINVAL?CS_BAD_ARGS:CS_GENERAL_FAILURE; } /* Linux ENODEV */
static struct ndis_card_cursor *cursor(struct ndis_card_services *s,const uint8_t packet[18])
{
    if(get32(packet+12)!=s->host_generation) return NULL;
    for(struct ndis_card_cursor *c=s->cursors;c;c=c->next)
        if(c->token==get32(packet+8) && c->socket==get16(packet)) return c;
    return NULL;
}
static bool services(void *context,uint32_t generation,uint32_t host,struct ndis_vxd_card_call *call)
{
    struct ndis_card_services *s=context;
    if(!call || !owned(s,generation,host)) return false;
    s->in_service++;
    uint32_t status=CS_UNSUPPORTED_FUNCTION;
    uint8_t packet[275]={0};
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
    call->status=status;s->in_service--;
    return owned(s,generation,host);
}
int ndis_card_services_owner(struct ndis_card_services *s,struct pcc_dev *device,
                             const struct ndis_card_memory *memory,struct ndis_vxd_card_owner *out)
{
    if(!s || !device || !memory || !out || s->pinned || s->cursors || !memory->access ||
       !memory->read || !memory->write || !memory->allocate || !memory->free) return 0;
    uint32_t generation=pcc_generation(device);
    if(!generation || !pcc_owned(device,generation)) return 0;
    s->device=device;s->generation=generation;s->memory=*memory;
    *out=(struct ndis_vxd_card_owner){.context=s,.generation=generation,.acquire=acquire,.owned=owned,
        .version=version,.services=services,.revoke=revoke,.drained=drained,.release=release};
    return 1;
}
