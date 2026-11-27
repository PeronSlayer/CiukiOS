/* fx-pppqual round 2: Van Jacobson TCP/IP header compression (RFC 1144)
 * for the user-space kernel half of pppd (pppqual_kernel.c) and its unit
 * test (pppqual_vj_test.c). Written from RFC 1144 sections 3.2 (packet
 * format, change mask, special cases), 4.2 (error recovery: toss until a
 * frame with the C bit or an uncompressed frame) and appendix A
 * (sl_compress_tcp, sl_uncompress_tcp), checked against Linux v6.12
 * drivers/net/slip/slhc.c (slhc_init/compress/uncompress/remember/toss)
 * and ppp_generic.c (PPPIOCSMAXCID, ppp_send_frame, ppp_receive_nonmp_frame),
 * with the slhc behaviour that ppp_generic relies on: the PPP protocol
 * number carries the type (0x002d compressed, 0x002f uncompressed with the
 * slot in the IP protocol field), SYN/FIN/RST/non-ACK segments and IP
 * fragments go as plain IP, and a received uncompressed header with a bad
 * IP checksum is refused. Like appendix A and slhc_uncompress, URG is
 * cleared only by a frame that takes the default (non-special) branch.
 * SPDX-License-Identifier: MIT */
#ifndef PPPQUAL_VJ_H
#define PPPQUAL_VJ_H
#include <stdint.h>
#include <string.h>
#ifndef PPP_IP
#define PPP_IP 0x21
#endif
#ifndef PPP_VJC_COMP
#define PPP_VJC_COMP 0x2d
#endif
#ifndef PPP_VJC_UNCOMP
#define PPP_VJC_UNCOMP 0x2f
#endif
/* RFC 1144 state: one saved IP+TCP header per connection slot. */
#define VJ_SLOTS 256
#define VJ_HEADER 128
struct vj_slot { uint8_t h[VJ_HEADER]; int len,used; unsigned long age; };
struct vj {
    int on,tslots,rslots,last_xmit,last_recv,toss;
    unsigned long clock;
    struct vj_slot t[VJ_SLOTS],r[VJ_SLOTS];
};
/* ---- Van Jacobson TCP/IP header compression (RFC 1144) ------------------ */
/* Change mask (RFC 1144 3.2.2) and the special cases of section 3.2.3. */
#define NEW_C 0x40
#define NEW_I 0x20
#define TCP_PUSH 0x10
#define NEW_S 0x08
#define NEW_A 0x04
#define NEW_W 0x02
#define NEW_U 0x01
#define SPECIAL_I (NEW_S|NEW_W|NEW_U)
#define SPECIAL_D (NEW_S|NEW_A|NEW_W|NEW_U)
#define SPECIALS_MASK (NEW_S|NEW_A|NEW_W|NEW_U)
#define TH_FIN 0x01
#define TH_SYN 0x02
#define TH_RST 0x04
#define TH_PUSH 0x08
#define TH_ACK 0x10
#define TH_URG 0x20
static unsigned g16(const uint8_t *p) {return (unsigned)p[0]<<8|p[1];}
static uint32_t g32(const uint8_t *p) {return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];}
static void p16(uint8_t *p,unsigned v) {p[0]=(uint8_t)(v>>8);p[1]=(uint8_t)v;}
static void p32(uint8_t *p,uint32_t v) {p[0]=(uint8_t)(v>>24);p[1]=(uint8_t)(v>>16);p[2]=(uint8_t)(v>>8);p[3]=(uint8_t)v;}
static unsigned ip_sum(const uint8_t *h,int n)
{
    uint32_t sum=0;for(int i=0;i+1<n;i+=2)sum+=g16(h+i);
    while(sum>>16)sum=(sum&0xffff)+(sum>>16);
    return ~sum&0xffff;
}
/* ENCODEZ of appendix A: 1..255 in one octet; 0 and 256..65535 as a zero
 * octet and two octets, most significant first. */
static uint8_t *vj_put(uint8_t *cp,unsigned v)
{
    v&=0xffff;
    if(v==0 || v>=256) {*cp++=0;*cp++=(uint8_t)(v>>8);*cp++=(uint8_t)v;}
    else *cp++=(uint8_t)v;
    return cp;
}
static int vj_get(const uint8_t **cp,const uint8_t *end,unsigned *v)
{
    if(*cp>=end)return -1;
    if(**cp==0) {if(end-*cp<3)return -1;*v=(unsigned)(*cp)[1]<<8|(*cp)[2];*cp+=3;}
    else *v=*(*cp)++;
    return 0;
}
static void vj_init(struct vj *v,int tslots,int rslots)
{
    memset(v,0,sizeof(*v));v->on=1;v->tslots=tslots;v->rslots=rslots;v->last_xmit=v->last_recv=-1;v->toss=1;
}
/* sl_compress_tcp (RFC 1144 appendix A.2). ip: one IPv4 datagram. Returns
 * the frame length in out and the PPP protocol in *proto, or 0 when the
 * datagram goes out unchanged as PPP_IP. */
static int vj_compress(struct vj *v,const uint8_t *ip,int n,uint8_t *out,unsigned *proto,int cid_ok)
{
    *proto=PPP_IP;
    if(n<40 || (ip[0]>>4)!=4 || ip[9]!=6 || (g16(ip+6)&0x3fff))return 0;
    int ihl=(ip[0]&15)*4;if(ihl<20 || n<ihl+20)return 0;
    const uint8_t *th=ip+ihl;int hlen=ihl+(th[12]>>4)*4;
    if((th[12]>>4)<5 || n<hlen || hlen>VJ_HEADER)return 0;
    if((th[13]&(TH_SYN|TH_FIN|TH_RST)) || !(th[13]&TH_ACK))return 0;
    /* Find the connection (source/destination address and ports). */
    int slot=-1,lru=0;
    for(int i=0;i<v->tslots;i++) {
        struct vj_slot *c=&v->t[i];
        if(c->used) {
            const uint8_t *oth=c->h+(c->h[0]&15)*4;
            if(!memcmp(c->h+12,ip+12,8) && !memcmp(oth,th,4)) {slot=i;break;}
        }
        if(!c->used || (v->t[lru].used && c->age<v->t[lru].age))lru=i;
    }
    struct vj_slot *cs;uint8_t deltas[16],*cp=deltas;unsigned changes=0;
    if(slot<0) {slot=lru;cs=&v->t[slot];goto uncompressed;}
    cs=&v->t[slot];
    {
        const uint8_t *old=cs->h,*oth=old+ihl;
        /* Fields expected constant (RFC 1144 3.2.3) or a changed header length. */
        if(old[0]!=ip[0] || old[1]!=ip[1] || (g16(old+6)&0x4000)!=(g16(ip+6)&0x4000) || old[8]!=ip[8] ||
           (oth[12]>>4)!=(th[12]>>4) || memcmp(old+20,ip+20,(size_t)ihl-20) || memcmp(oth+20,th+20,(size_t)(hlen-ihl)-20))
            goto uncompressed;
        if(th[13]&TH_URG) {cp=vj_put(cp,g16(th+18));changes|=NEW_U;}
        else if(g16(th+18)!=g16(oth+18))goto uncompressed;
        unsigned dw=(g16(th+14)-g16(oth+14))&0xffff;
        if(dw) {cp=vj_put(cp,dw);changes|=NEW_W;}
        uint32_t da=g32(th+8)-g32(oth+8);
        if(da) {if(da>0xffff)goto uncompressed;cp=vj_put(cp,da);changes|=NEW_A;}
        uint32_t ds=g32(th+4)-g32(oth+4);
        if(ds) {if(ds>0xffff)goto uncompressed;cp=vj_put(cp,ds);changes|=NEW_S;}
        unsigned last=g16(old+2)-(unsigned)hlen;     /* data in the previous datagram */
        switch(changes) {
        case 0:
            /* Data after a pure ACK is sent compressed; anything else that
             * changed nothing is a retransmission: sent uncompressed. */
            if(g16(ip+2)!=g16(old+2) && g16(old+2)==(unsigned)hlen)break;
            goto uncompressed;
        case SPECIAL_I: case SPECIAL_D: goto uncompressed;
        case NEW_S|NEW_A: if(ds==da && ds==last) {changes=SPECIAL_I;cp=deltas;}break;
        case NEW_S: if(ds==last) {changes=SPECIAL_D;cp=deltas;}break;
        }
        unsigned di=(g16(ip+4)-g16(old+4))&0xffff;
        if(di!=1) {cp=vj_put(cp,di);changes|=NEW_I;}
        if(th[13]&TH_PUSH)changes|=TCP_PUSH;
        memcpy(cs->h,ip,(size_t)hlen);cs->len=hlen;cs->age=++v->clock;
        uint8_t *o=out;*o++=(uint8_t)changes;
        if(!cid_ok || v->last_xmit!=slot) {out[0]|=NEW_C;*o++=(uint8_t)slot;}
        *o++=th[16];*o++=th[17];                    /* TCP checksum, unchanged */
        memcpy(o,deltas,(size_t)(cp-deltas));o+=cp-deltas;
        memcpy(o,ip+hlen,(size_t)(n-hlen));o+=n-hlen;
        v->last_xmit=slot;*proto=PPP_VJC_COMP;
        return (int)(o-out);
    }
uncompressed:
    /* The protocol field carries the connection number (RFC 1144 3.2.1, 3.2.3). */
    memcpy(cs->h,ip,(size_t)hlen);cs->len=hlen;cs->used=1;cs->age=++v->clock;
    memcpy(out,ip,(size_t)n);out[9]=(uint8_t)slot;
    v->last_xmit=slot;*proto=PPP_VJC_UNCOMP;
    return n;
}
/* sl_uncompress_tcp, TYPE_UNCOMPRESSED_TCP: save the header (slhc_remember). */
static int vj_remember(struct vj *v,uint8_t *ip,int n)
{
    if(n<40 || (ip[0]>>4)!=4)goto bad;
    unsigned slot=ip[9];int ihl=(ip[0]&15)*4;
    if(slot>=(unsigned)v->rslots || ihl<20 || n<ihl+20)goto bad;
    int hlen=ihl+(ip[ihl+12]>>4)*4;
    if((ip[ihl+12]>>4)<5 || n<hlen || hlen>VJ_HEADER)goto bad;
    ip[9]=6;
    if(ip_sum(ip,ihl))goto bad;                     /* slhc: bad IP header checksum */
    memcpy(v->r[slot].h,ip,(size_t)hlen);v->r[slot].len=hlen;v->r[slot].used=1;
    v->last_recv=(int)slot;v->toss=0;
    return n;
bad:
    v->toss=1;return -1;
}
/* sl_uncompress_tcp, TYPE_COMPRESSED_TCP. Returns the datagram length in
 * out, -1 on a malformed frame, -2 when tossed (lost synchronisation). */
static int vj_uncompress(struct vj *v,const uint8_t *cp,int n,uint8_t *out,int cap)
{
    const uint8_t *end=cp+n;
    if(n<3)goto bad;
    unsigned changes=*cp++;
    if(changes&NEW_C) {
        unsigned x=*cp++;if(x>=(unsigned)v->rslots)goto bad;
        v->toss=0;v->last_recv=(int)x;
    } else if(v->toss)return -2;
    if(v->last_recv<0 || !v->r[v->last_recv].used)goto bad;
    struct vj_slot *cs=&v->r[v->last_recv];
    uint8_t *ip=cs->h;int ihl=(ip[0]&15)*4;uint8_t *th=ip+ihl;int hlen=cs->len;
    if(end-cp<2)goto bad;
    th[16]=cp[0];th[17]=cp[1];cp+=2;
    if(changes&TCP_PUSH)th[13]|=TH_PUSH;else th[13]&=(uint8_t)~TH_PUSH;
    unsigned x;
    switch(changes&SPECIALS_MASK) {
    case SPECIAL_I: {unsigned i=g16(ip+2)-(unsigned)hlen;p32(th+8,g32(th+8)+i);p32(th+4,g32(th+4)+i);break;}
    case SPECIAL_D: p32(th+4,g32(th+4)+g16(ip+2)-(unsigned)hlen);break;
    default:
        if(changes&NEW_U) {th[13]|=TH_URG;if(vj_get(&cp,end,&x))goto bad;p16(th+18,x);}
        else th[13]&=(uint8_t)~TH_URG;
        if(changes&NEW_W) {if(vj_get(&cp,end,&x))goto bad;p16(th+14,g16(th+14)+x);}
        if(changes&NEW_A) {if(vj_get(&cp,end,&x))goto bad;p32(th+8,g32(th+8)+x);}
        if(changes&NEW_S) {if(vj_get(&cp,end,&x))goto bad;p32(th+4,g32(th+4)+x);}
        break;
    }
    if(changes&NEW_I) {if(vj_get(&cp,end,&x))goto bad;p16(ip+4,g16(ip+4)+x);}
    else p16(ip+4,g16(ip+4)+1);
    int data=(int)(end-cp);
    if(data<0 || hlen+data>cap || hlen+data>0xffff)goto bad;
    p16(ip+2,(unsigned)(hlen+data));p16(ip+10,0);p16(ip+10,ip_sum(ip,ihl));
    memcpy(out,ip,(size_t)hlen);memcpy(out+hlen,cp,(size_t)data);
    return hlen+data;
bad:
    v->toss=1;return -1;
}

#endif
