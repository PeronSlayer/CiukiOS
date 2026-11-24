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
    /* fx-peerqual: no WINS server answers at start: three tries at each, then
     * the name is held by broadcast; the next period contacts the primary
     * WINS server again with a registration, not broadcast forever. */
    ns_registration_init(&r,0x0300000a,0xff00000a,0x20,0);uint64_t at=0;
    for (unsigned i=0;i<9;i++,at+=750) assert(ns_registration_tick(&r,&config,at,(uint16_t)(30+i),p) && r.destination==(i<3 ? config.wins[0] : i<6 ? config.wins[1] : 0xff00000au));
    assert(!ns_registration_tick(&r,&config,at,39,p) && r.registered && !r.wins);
    assert(ns_registration_release(&r,&config,40,p)==68 && p[3]==0x10); /* a broadcast-held name is released by broadcast */
    assert(ns_registration_tick(&r,&config,at+150000,41,p) && r.destination==config.wins[0] && p[2]==0x29 && !(p[3]&0x10) && r.registered);
    memset(reply,0,80);b16(reply,41);b16(reply+2,0xad00);b16(reply+6,1);ns_nb_name(reply+12,config.computer,0x20);b16(reply+46,0x20);b16(reply+48,1);b16(reply+52,300);b16(reply+54,6);memcpy(reply+58,&r.address,4);
    assert(ns_registration_reply(&r,&config,reply,62,config.wins[0],at+150001) && r.wins && r.server==0);
    assert(ns_registration_tick(&r,&config,at+150001+150000,42,p) && p[2]==0x41 && r.destination==config.wins[0]);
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
    {   /* fx-gap61 round 3: domain master browser <domain>[0x1B] (MS-BRWS 2.2.4, 2.2.5, 2.2.8; KB Q150800). */
        char group[16],chosen[16],name[17];
        assert(ns_dmb_target(&browser,&config,config.workgroup,0,group)==NS_DMB_NONE && !group[0]);
        assert(ns_dmb_target(&browser,&config,config.workgroup,1,group)==NS_DMB_SEGMENT && ns_equal(group,config.workgroup));
        assert(ns_dmb_target(&browser,&config,"FARDOM",0,group)==NS_DMB_REMOTE && !strcmp(group,"FARDOM"));
        assert(ns_dmb_target(&browser,&config,"BAD NAME*",0,group)==NS_DMB_NONE);
        n=ns_browser_emit(&config,3,1,"\1\2__MSBROWSE__\2",1,payload,39,p,sizeof(p),0);assert(n && ns_announcement(&browser,&config,p,n,3,950000));
        assert(ns_dmb_target(&browser,&config,"othergroup",0,group)==NS_DMB_NONE);  /* a local master announces it */
        /* Request: direct unique datagram (0x10) to FARDOM<1B>, mailslot payload 09 RequestedCount Token(LE). */
        n=ns_backup_request(&config,0x0300000a,77,"FARDOM",0x11223344u,p,sizeof(p));assert(n==82+86+6 && p[0]==0x10);
        for (unsigned i=0;i<16;i++) name[i]=(char)(((p[49+2*i]-'A')<<4)|(p[50+2*i]-'A'));name[16]=0;
        assert(p[48]==32 && !memcmp(name,"FARDOM         \x1b",16));
        assert(!memcmp(p+82+69,"\\MAILSLOT\\BROWSE",17));
        const uint8_t *frame=p+82+86;assert(frame[0]==9 && frame[1]>=1 && frame[2]==0x44 && frame[3]==0x33 && frame[4]==0x22 && frame[5]==0x11);
        assert(!ns_backup_request(&config,3,1,"BAD*NAME",1,p,sizeof(p)));
        /* Response: the responder (the PDC) listed -> ask it; otherwise the first listed backup browser. */
        uint8_t answer[64]={0x0a,2,0x44,0x33,0x22,0x11};memcpy(answer+6,"BDC1\0PDC\0",9);
        assert(ns_backup_response(answer,15,0x11223344u,"PDC",chosen)==1 && !strcmp(chosen,"PDC"));
        assert(ns_backup_response(answer,15,0x11223344u,"OTHER",chosen)==1 && !strcmp(chosen,"BDC1"));
        assert(!ns_backup_response(answer,15,0x11223345u,"PDC",chosen) && !chosen[0]);          /* stale token */
        assert(!ns_backup_response(answer,14,0x11223344u,"PDC",chosen));                         /* name without terminator */
        assert(!ns_backup_response(answer,16,0x11223344u,"PDC",chosen));                         /* trailing byte */
        answer[1]=3;assert(!ns_backup_response(answer,15,0x11223344u,"PDC",chosen));answer[1]=0; /* count beyond the list */
        assert(!ns_backup_response(answer,6,0x11223344u,"PDC",chosen));                          /* empty list */
        uint8_t long_name[40]={0x0a,1,0x44,0x33,0x22,0x11};memset(long_name+6,'A',16);
        assert(!ns_backup_response(long_name,23,0x11223344u,"PDC",chosen));                     /* 16-byte name */
        answer[0]=0x09;answer[1]=2;assert(!ns_backup_response(answer,15,0x11223344u,"PDC",chosen));
        /* MasterAnnouncement: unique datagram to PDC<00>, 0D + this computer's name. */
        n=ns_master_announcement(&config,3,9,"PDC",p,sizeof(p));assert(n && p[0]==0x10);
        for (unsigned i=0;i<16;i++) name[i]=(char)(((p[49+2*i]-'A')<<4)|(p[50+2*i]-'A'));
        assert(!memcmp(name,"PDC            \0",16));
        frame=p+82+86;assert(frame[0]==0x0d && !strcmp((const char *)frame+1,config.computer));
        puts("PASS domain master browser: <domain><1B> target selection, GetBackupListRequest/Response and MasterAnnouncement frames, hostile responses refused");
    }
    puts("PASS H/B-node: WINS failover, positive binding, TTL half-life refresh, release, conflict validation and broadcast silence");
    puts("PASS browse replication: MSBROWSE groups, foreign RAP converter offsets, atomic list validation, periodic server/group requests and expiry");return 0;
}
