/* SPDX-License-Identifier: MIT; independent NBNS and RAP wire fixtures. */
#include "../../../apps/netshare/browse_client.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
static void w16(uint8_t *p,unsigned n) { p[0]=(uint8_t)n;p[1]=(uint8_t)(n>>8); }
static void w32(uint8_t *p,uint32_t n) { w16(p,n);w16(p+2,n>>16); }
static void b16(uint8_t *p,unsigned n) { p[0]=(uint8_t)(n>>8);p[1]=(uint8_t)n; }
static struct ns_config config;
static struct ns_browser browser;
static struct ns_sync syncer;
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    ns_defaults(&config);config.files=1;config.wins[0]=0x0100000a;config.wins[1]=0x0200000a;
    struct ns_registration r;ns_registration_init(&r,0x0300000a,0xff00000a,0x20,0);
    uint8_t p[2048],reply[80];assert(ns_registration_tick(&r,&config,0,7,p)==68 && r.destination==config.wins[0] && p[3]==0);
    assert(!ns_registration_tick(&r,&config,749,8,p));
    assert(ns_registration_tick(&r,&config,750,8,p));assert(ns_registration_tick(&r,&config,1500,9,p));
    assert(ns_registration_tick(&r,&config,2250,10,p) && r.destination==config.wins[1]);
    /* Authored positive registration response echoes the owned name. */
    memset(reply,0,80);b16(reply,10);b16(reply+2,0xad00);b16(reply+6,1);ns_nb_name(reply+12,config.computer,0x20);b16(reply+46,0x20);b16(reply+48,1);b16(reply+52,300);b16(reply+54,6);memcpy(reply+58,&r.address,4);
    assert(!ns_registration_reply(&r,&config,reply,62,config.wins[0],2300));
    assert(ns_registration_reply(&r,&config,reply,62,config.wins[1],2300) && r.registered && r.next==152300);
    assert(ns_registration_tick(&r,&config,152300,11,p) && p[2]==0x41);assert(ns_registration_release(&r,&config,12,p)==68 && p[2]==0x31);
    /* Wrong ID/name/truncated or stale responses cannot revoke a name. */
    reply[3]=6;assert(!ns_registration_reply(&r,&config,reply,62,config.wins[1],152301));b16(reply,11);assert(!ns_registration_reply(&r,&config,reply,61,config.wins[1],152301));assert(ns_registration_reply(&r,&config,reply,62,config.wins[1],152301) && r.conflict);
    ns_registration_init(&r,3,255,0x20,0);r.multihomed=1;assert(ns_registration_tick(&r,&config,0,19,p) && p[2]==0x79);
    ns_registration_init(&r,3,255,0x1d,0);assert(ns_registration_tick(&r,&config,0,19,p) && r.destination==255 && p[2]==0x29 && p[3]==0x10);
    config.wins[0]=config.wins[1]=0;ns_registration_init(&r,3,255,0,0);
    for (unsigned i=0;i<3;i++) assert(ns_registration_tick(&r,&config,i*750,20+i,p) && r.destination==255 && p[3]==0x10);
    assert(!ns_registration_tick(&r,&config,2250,24,p) && r.registered);
    /* Domain/workgroup announcements use the special MSBROWSE group. */
    uint8_t payload[64]={12};w32(payload+2,60000);strcpy((char *)payload+6,"OTHERGROUP");payload[27]=0x80;payload[30]=0x55;payload[31]=0xaa;strcpy((char *)payload+32,"MASTER");
    size_t n=ns_browser_emit(&config,3,1,"\1\2__MSBROWSE__\2",1,payload,39,p,sizeof(p),0);assert(n && ns_announcement(&browser,&config,p,n,3,1000));assert(ns_equal(browser.groups[0].name,"OTHERGROUP"));
    /* A full foreign RAP response with converter-relative string pointers. */
    ns_sync_init(&syncer);syncer.state=5;syncer.mid=99;syncer.address=3;strcpy(syncer.name,"REMOTE");strcpy(syncer.group,"WORKGROUP");
    memset(p,0,sizeof(p));memcpy(p,"\xffSMB",4);p[4]=0x25;p[9]=0x80;w16(p+30,99);p[32]=10;w16(p+33,8);w16(p+35,40);w16(p+39,8);w16(p+41,56);w16(p+45,40);w16(p+47,64);w16(p+53,49);w16(p+58,4096);w16(p+60,1);w16(p+62,1);strcpy((char *)p+64,"REMOTE");p[80]=4;p[81]=10;w32(p+82,3);w32(p+86,4096+26);strcpy((char *)p+90,"Remote files");
    assert(ns_sync_response(&syncer,&browser,p,104,2000)==1 && syncer.state==6 && ns_equal(browser.peers[0].name,"REMOTE") && !strcmp(browser.peers[0].comment,"Remote files"));
    assert(!strcmp(browser.peers[0].group,"WORKGROUP"));
    syncer.state=5;syncer.mid=99;strcpy(syncer.group,"RETRO");assert(ns_sync_response(&syncer,&browser,p,104,2001)==1 && !strcmp(browser.peers[1].group,"RETRO"));
    assert(syncer.output[8]==0x25 && syncer.pending>80); /* next query: groups */
    syncer.state=5;syncer.mid=99;w32(p+86,4095);assert(ns_sync_response(&syncer,&browser,p,104,2100)==-1);assert(!strcmp(browser.peers[0].comment,"Remote files"));
    int pair[2];assert(!socketpair(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK,0,pair));syncer.fd=pair[0];syncer.connected=1;syncer.state=5;syncer.mid=99;syncer.pending=0;syncer.deadline=12000;syncer.received=syncer.target=0;w32(p+86,4096+26);
    uint8_t header[4]={0,0,0,104};
    for (unsigned i=0;i<108;i++) { uint8_t byte=i<4 ? header[i] : p[i-4];assert(write(pair[1],&byte,1)==1);int result=ns_sync_step(&syncer,&browser,2200+i);assert(result==(i==107 ? 1 : 0)); }
    assert(syncer.state==6);ns_sync_close(&syncer);close(pair[1]);ns_browser_expire(&browser,901001);assert(!browser.groups[0].name[0]);
    puts("PASS H/B-node: WINS failover, positive binding, TTL half-life refresh, release, conflict validation and broadcast silence");
    puts("PASS browse replication: MSBROWSE groups, foreign RAP converter offsets, atomic list validation, periodic server/group requests and expiry");return 0;
}
