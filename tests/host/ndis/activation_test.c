/* Durable state is deliberately outside the boot's activation object.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "src/kernel/ndis/activation.h"
#include "src/kernel/ndis/package.h"
#include "src/kernel/ndis/probe.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static struct { bool marker,previous,fail_write,start_ok,admin_ok;int init;unsigned starts,stops,clears,controls; } disk;
static bool previous(void *p) { (void)p;return disk.previous; }
static int begin(void *p) { (void)p;if(disk.fail_write) return 0;disk.marker=true;return 1; }
static int clear(void *p) { (void)p;if(disk.fail_write) return 0;disk.marker=false;disk.clears++;return 1; }
static int start(void *p) { (void)p;assert(disk.marker);disk.starts++;return disk.start_ok; }
static int initialized(void *p) { (void)p;return disk.init; }
static int admin(void *p,bool enabled) { (void)p;(void)enabled;assert(disk.marker);disk.controls++;return disk.admin_ok; }
static void stop(void *p,const char *why) { (void)p;assert(why);disk.stops++; }
static const struct ndis_activation_ops ops={0,previous,begin,clear,start,initialized,admin,stop};
static void reset(void) { memset(&disk,0,sizeof(disk));disk.start_ok=disk.admin_ok=true; }
static void ranking(void)
{
    struct ndp_device d={0,3,0,0x1234,0x5678,0x1111,0x2222,7};
    unsigned full=ndp_id_rank("pci\\ven_1234&dev_5678&subsys_22221111&rev_07",&d,0);
    unsigned subsystem=ndp_id_rank("PCI\\VEN_1234&DEV_5678&SUBSYS_22221111",&d,0);
    unsigned generic=ndp_id_rank("PCI\\VEN_1234&DEV_5678",&d,0);
    assert(full>subsystem && subsystem>generic);
    assert(generic>ndp_id_rank("PCI\\VEN_1234&DEV_5678&REV_07",&d,0));
    assert(generic>ndp_id_rank("PCI\\VEN_1234&DEV_5678&SUBSYS_22221111&REV_07",&d,1));
    assert(ndp_id_rank("PCI\\VEN_1234&CC_0200",&d,1)>ndp_id_rank("PCI\\CC_0200",&d,1));
    assert(!ndp_id_rank("PCI\\VEN_1234&DEV_5678&SUBSYS_11112222",&d,0));
    assert(!ndp_id_rank("PCI\\VEN_1234&DEV_5678&REV_08",&d,0));
    assert(!ndp_id_rank("PCI\\VEN_1234&DEV_5678junk",&d,0));
    assert(!ndp_id_rank("PCI\\VEN_1234&CC_0300",&d,1));
    assert(!ndp_id_rank("PCI|VEN_1234&DEV_5678",&d,0));
    assert(!ndp_id_rank("PCI\\VEN\1771234&DEV_5678",&d,0));
}
static void arp_check(void)
{
    uint8_t local[6]={2,0,0,0,0,1},remote[6]={2,0,0,0,0,2},ip[4]={192,168,1,1};
    uint8_t packet[60],peer[6],address[4];ndis_arp_probe(packet,remote,ip);
    memcpy(packet+28,ip,4);
    assert(ndis_arp_peer(packet,60,local,peer,address) && !memcmp(peer,remote,6) && !memcmp(ip,address,4));
    packet[22]=3;assert(!ndis_arp_peer(packet,60,local,peer,address));packet[22]=2;
    packet[28]=224;assert(!ndis_arp_peer(packet,60,local,peer,address));packet[28]=192;
    packet[21]=2;memcpy(packet,local,6);memcpy(packet+32,local,6);memset(packet+38,0,4);
    assert(ndis_arp_checked(packet,60,local,remote,ip));
    packet[38]=1;assert(!ndis_arp_checked(packet,60,local,remote,ip));packet[38]=0;
    packet[28]^=1;assert(!ndis_arp_checked(packet,60,local,remote,ip));packet[28]^=1;
    assert(!ndis_arp_checked(packet,41,local,remote,ip));
    ndis_arp_probe(packet,local,ip);assert(packet[21]==1 && !memcmp(packet+22,local,6) && !memcmp(packet+38,ip,4));
}
int main(void)
{
    arp_check();ranking();reset();struct ndis_activation a={0};
    assert(ndis_activation_start(&a,&ops,10) && disk.marker && disk.starts==1);
    ndis_activation_poll(&a,20);assert(a.state==NDIS_ACT_STARTING);
    disk.init=1;ndis_activation_poll(&a,30);assert(a.state==NDIS_ACT_TESTING && !disk.marker);
    ndis_activation_poll(&a,UINT64_C(999999999));assert(a.state==NDIS_ACT_TESTING && !disk.marker); /* unplugged cable */
    assert(ndis_activation_probe(&a,1000000000) && disk.marker);
    ndis_activation_packet(&a,true,true);ndis_activation_poll(&a,1000000001);assert(a.state==NDIS_ACT_TESTING);
    ndis_activation_packet(&a,false,true);ndis_activation_poll(&a,1000000002);assert(a.state==NDIS_ACT_READY && !disk.marker);
    for(unsigned i=0;i<3;i++) { assert(ndis_activation_enable(&a,false) && a.state==NDIS_ACT_DISABLED && !disk.marker);assert(ndis_activation_enable(&a,true) && a.state==NDIS_ACT_READY && !disk.marker); }
    assert(disk.controls==6 && !disk.stops);
    reset();a=(struct ndis_activation){0};assert(ndis_activation_start(&a,&ops,0));ndis_activation_poll(&a,10000000);
    assert(a.state==NDIS_ACT_FAILED && disk.marker && disk.stops==1);
    ndis_activation_poll(&a,20000000);ndis_activation_fault(&a,"again");assert(disk.stops==1);
    /* Simulated reboot: boot state vanishes, durable marker survives. */
    disk.previous=disk.marker;struct ndis_activation reboot={0};assert(!ndis_activation_start(&reboot,&ops,0));
    assert(reboot.state==NDIS_ACT_SKIPPED && disk.starts==1);
    disk.marker=disk.previous=false;reboot=(struct ndis_activation){0};assert(ndis_activation_start(&reboot,&ops,0));
    disk.init=-1;ndis_activation_poll(&reboot,1);assert(reboot.state==NDIS_ACT_FAILED && disk.marker);
    reset();a=(struct ndis_activation){0};disk.fail_write=true;assert(!ndis_activation_start(&a,&ops,0) && !disk.starts);
    reset();a=(struct ndis_activation){0};disk.start_ok=false;assert(!ndis_activation_start(&a,&ops,0) && disk.marker && disk.stops==1);
    reset();a=(struct ndis_activation){0};assert(ndis_activation_start(&a,&ops,UINT64_MAX-1));disk.init=1;
    ndis_activation_poll(&a,UINT64_MAX-1);assert(ndis_activation_probe(&a,UINT64_MAX-1));ndis_activation_poll(&a,UINT64_MAX);
    assert(a.state==NDIS_ACT_FAILED && disk.marker);
    /* fx-ndis round 27: a bus driver running alone (initialized() 2): the attempt closes (no hang marker for
     * the next boot), no packet check and no deadline afterwards; Enable is done, Disable is the host stop. */
    reset();a=(struct ndis_activation){0};assert(ndis_activation_start(&a,&ops,0) && disk.marker);
    disk.init=2;ndis_activation_poll(&a,5);assert(a.state==NDIS_ACT_BUS && !disk.marker && !a.attempt && disk.clears==1);
    ndis_activation_poll(&a,UINT64_C(999999999));assert(a.state==NDIS_ACT_BUS && !disk.stops);
    assert(!ndis_activation_probe(&a,10) && ndis_activation_enable(&a,true) && !ndis_activation_enable(&a,false) && !disk.controls);
    disk.previous=disk.marker;reboot=(struct ndis_activation){0};assert(ndis_activation_start(&reboot,&ops,0));   /* not skipped */
    reset();a=(struct ndis_activation){0};assert(ndis_activation_start(&a,&ops,0));disk.init=2;disk.fail_write=true;
    ndis_activation_poll(&a,5);assert(a.state==NDIS_ACT_FAILED && disk.stops==1);
    puts("PASS INF hardware/compatible ranking; functional TX+RX; durable attempts/reboot skip; deadlines/failure; Disable/Enable; "
         "round 27 bus running alone");
}
