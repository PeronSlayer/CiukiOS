/* SPDX-License-Identifier: GPL-2.0-only */
#include "probe.h"
#include <ciuki/kernel.h>
static bool arp(const uint8_t *p,unsigned n)
{
    static const uint8_t format[]={8,6,0,1,8,0,6,4,0};
    return p && n>=42 && n<=1514 && !memcmp(p+12,format,sizeof(format)) && (p[21]==1 || p[21]==2);
}
bool ndis_arp_peer(const uint8_t *p,unsigned n,const uint8_t local[6],uint8_t peer[6],uint8_t ip[4])
{
    if(!local || !peer || !ip || !arp(p,n) || (p[22]&1) || memcmp(p+6,p+22,6) ||
       !memcmp(p+22,local,6) || !p[28] || p[28]>=224 || p[28]==127) return false;
    unsigned any=0;for(unsigned i=0;i<6;i++) any|=p[22+i];if(!any) return false;
    memcpy(peer,p+22,6);memcpy(ip,p+28,4);return true;
}
void ndis_arp_probe(uint8_t out[60],const uint8_t local[6],const uint8_t ip[4])
{
    memset(out,0,60);memset(out,0xff,6);memcpy(out+6,local,6);
    out[12]=8;out[13]=6;out[15]=1;out[16]=8;out[18]=6;out[19]=4;out[21]=1;
    memcpy(out+22,local,6);memcpy(out+38,ip,4);
}
bool ndis_arp_checked(const uint8_t *p,unsigned n,const uint8_t local[6],const uint8_t peer[6],const uint8_t ip[4])
{
    static const uint8_t zero[4]={0};
    return local && peer && ip && arp(p,n) && p[21]==2 && !memcmp(p,local,6) &&
        !memcmp(p+6,peer,6) && !memcmp(p+22,peer,6) && !memcmp(p+28,ip,4) &&
        !memcmp(p+32,local,6) && !memcmp(p+38,zero,4);
}
