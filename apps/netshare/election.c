/* SPDX-License-Identifier: MIT; MS-BRWS 2.2.3 / 3.3.5.8. */
#include "share.h"
#include <string.h>
static uint32_t get32(const uint8_t *p)
{ return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static void put32(uint8_t *p,uint32_t v)
{ for (unsigned i=0;i<4;i++) p[i]=(uint8_t)(v>>(i*8)); }
static unsigned upper(unsigned c) { return c>='a' && c<='z' ? c-32 : c; }
static int compare(const char *a,const char *b)
{ while (*a && upper((unsigned char)*a)==upper((unsigned char)*b)) { a++;b++; }return (int)upper((unsigned char)*a)-(int)upper((unsigned char)*b); }
void ns_election_init(struct ns_election *e,uint64_t now)
{ *e=(struct ns_election){.started=now,.next=now+3000,.criteria=0x10010f00}; }
int ns_election_receive(struct ns_election *e,const struct ns_config *c,const uint8_t *p,size_t n,uint64_t now)
{
    if (!n) return 0;
    if (p[0]==0x0f && n>=33 && memchr(p+6,0,16) && ns_name_valid((const char *)p+6,15) && p[30]==0x55 && p[31]==0xaa && !ns_equal((const char *)p+6,c->computer)) {
        if (e->master) { e->rounds=0;e->next=now+100; }
        else { uint32_t interval=get32(p+2);if (interval && interval<=3600000) e->next=now+(uint64_t)interval*3; }
        return 0;
    }
    if (p[0]!=8 || n<15 || n>30 || p[1]!=1 || !memchr(p+14,0,n-14) || !ns_name_valid((const char *)p+14,15)) return 0;
    if (ns_equal((const char *)p+14,c->computer)) return 0;
    uint32_t own=e->criteria|(e->master ? 4u : 0u),remote=get32(p+2),uptime=(uint32_t)((now-e->started)/1000),other=get32(p+6);
    int wins=own>remote || (own==remote && (uptime>other || (uptime==other && compare(c->computer,(const char *)p+14)<0)));
    if (!wins) { int was=e->master;e->master=0;e->rounds=0;e->next=now+180000;return was ? -1 : 0; }
    if (!e->rounds) e->next=now+(e->master ? 100 : 800+(uptime%2201));
    return 1;
}
size_t ns_election_tick(struct ns_election *e,const struct ns_config *c,uint64_t now,uint8_t out[80])
{
    if (!e->next || now<e->next) return 0;
    memset(out,0,80);
    if (e->rounds<4) {
        out[0]=8;out[1]=1;put32(out+2,e->criteria|(e->master ? 4u : 0u));put32(out+6,(uint32_t)((now-e->started)/1000));strcpy((char *)out+14,c->computer);
        e->rounds++;e->next=now+1000;return 15+strlen(c->computer);
    }
    e->master=1;e->rounds=0;e->next=0;out[0]=0x0f;put32(out+2,60000);strcpy((char *)out+6,c->computer);out[22]=4;out[23]=10;
    put32(out+24,0x40003|(c->printers ? 0x200 : 0));out[28]=15;out[29]=1;out[30]=0x55;out[31]=0xaa;strcpy((char *)out+32,c->comment);return 33+strlen(c->comment);
}
