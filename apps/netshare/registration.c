/* SPDX-License-Identifier: MIT; RFC 1002 B/H-node registration lifecycle. */
#include "share.h"
#include <string.h>
static unsigned be16(const uint8_t *p) { return (unsigned)p[0]<<8|p[1]; }
static uint32_t be32(const uint8_t *p) { return (uint32_t)be16(p)<<16|be16(p+2); }
void ns_registration_init(struct ns_registration *r,uint32_t ip,uint32_t broadcast,unsigned suffix,uint64_t now)
{ *r=(struct ns_registration){.address=ip,.broadcast=broadcast,.suffix=(uint8_t)suffix,.next=now}; }
size_t ns_registration_tick(struct ns_registration *r,const struct ns_config *c,uint64_t now,uint16_t id,uint8_t out[80])
{
    if (r->conflict || now<r->next) return 0;
    if (r->attempts>=3) {
        if (r->server<2 && c->wins[r->server]) { r->server++;r->attempts=0; }
        else {
            /* fx-peerqual: H-node without an answering WINS server held the
             * name by broadcast. Windows 98 keeps contacting WINS to refresh
             * its names (Resource Kit, MSTCP InitialRefreshT.O.), so the next
             * period starts again from the primary server instead of staying
             * broadcast-only until the configuration changes. */
            r->registered=1;r->attempts=0;r->next=now+150000;if (r->server==2) r->server=0;return 0;
        }
    }
    while (r->server<2 && (!c->wins[r->server] || r->suffix==0x1d)) r->server++;
    int unicast=r->server<2;r->destination=unicast ? c->wins[r->server] : r->broadcast;
    size_t n=ns_nb_register(c,r->address,r->suffix,id,out);
    unsigned flags=r->registered && r->wins && unicast ? 0x4100 : unicast ? r->multihomed && (r->suffix==0 || r->suffix==0x20) ? 0x7900 : 0x2900 : 0x2910;
    out[2]=(uint8_t)(flags>>8);out[3]=(uint8_t)flags;
    if (r->suffix==0 || r->suffix==0x20 || r->suffix==0x1d) { out[62]=0;out[63]=0; }
    else { out[62]=0x80;out[63]=0; }
    r->id=id;r->attempts++;r->next=now+750;return n;
}
int ns_registration_reply(struct ns_registration *r,const struct ns_config *c,const uint8_t *p,size_t n,uint32_t from,uint64_t now)
{
    if (n<12 || !(p[2]&0x80) || !r->attempts || be16(p)!=r->id || (r->server<2 && from!=r->destination)) return 0;
    unsigned opcode=(be16(p+2)>>11)&15;if (opcode!=5 && opcode!=8 && opcode!=7 && opcode!=15) return 0;
    if (be16(p+6)!=1 || be16(p+4) || n<56) return 0;
    char name[17],expected[17];uint8_t encoded[34];
    ns_nb_name(encoded,r->suffix==0x1d || r->suffix==0x1e ? c->workgroup : c->computer,r->suffix);ns_nb_decode(encoded,34,expected);
    if (ns_nb_decode(p+12,n-12,name) || memcmp(name,expected,16) || be16(p+46)!=0x20 || be16(p+48)!=1 || be16(p+54)>n-56) return 0;
    /* WACK echoes two bytes of request flags, not a six-byte NB address. */
    if (opcode==7) { if (be16(p+54)!=2) return 0;uint32_t wait=be32(p+50);if (wait>30) wait=30;r->next=now+(uint64_t)(wait ? wait : 1)*1000;return 1; }
    if (be16(p+54)<6) return 0;
    unsigned error=p[3]&15;
    if (error) { if (error==6 || error==7) { r->conflict=1;r->registered=0; }else { r->attempts=3;r->next=now;if (r->server<2) r->wins=0; }return 1; }
    if (r->server==2) return 0; /* B-node success is silence. */
    uint32_t ttl=be32(p+50);if (ttl<2) ttl=2;if (ttl>86400) ttl=86400;
    r->registered=1;r->wins=1;r->attempts=0;r->next=now+(uint64_t)ttl*500;return 1;
}
size_t ns_registration_release(const struct ns_registration *r,const struct ns_config *c,uint16_t id,uint8_t out[80])
{
    if (!r->registered) return 0;size_t n=ns_nb_register(c,r->address,r->suffix,id,out);
    out[2]=0x31;out[3]=(uint8_t)(r->destination==r->broadcast ? 0x10 : 0);memset(out+56,0,4);return n;
}
