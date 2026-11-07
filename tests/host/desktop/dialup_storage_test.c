/* Actual protected phonebook, independent readback and native-call fixture.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/control/dialup.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
static struct ciuki_dialup live={.version=1,.size=sizeof(live),.generation=9};static unsigned dials;
/* fx-net-scope: the tunnel slot is a separate kernel connection. */
static struct ciuki_dialup tunnel={.version=1,.size=sizeof(tunnel),.generation=40,.flags=CIUKI_DUN_VPN};static unsigned tunnels,tunnel_gets;
static int native(unsigned op,struct ciuki_dialup *r)
{
    if(r->flags&CIUKI_DUN_VPN) {
        if(op==CIUKI_DUN_CONNECT) {assert(r->generation==40 && !strcmp(r->password,"vpnpass") && !strcmp(r->phone,"vpn.example.test"));tunnels++;tunnel.state=CIUKI_DUN_NEGOTIATING;}
        else if(op==CIUKI_DUN_DISCONNECT)tunnel.state=CIUKI_DUN_OFFLINE;
        else {assert(op==CIUKI_DUN_GET);tunnel_gets++;}
        *r=tunnel;return 0;
    }
    if(op==CIUKI_DUN_CONNECT) {assert(r->generation==9 && !strcmp(r->password,"secret"));dials++;live.state=CIUKI_DUN_CONNECTED;}
    else if(op==CIUKI_DUN_DISCONNECT)live.state=CIUKI_DUN_OFFLINE;
    else assert(op==CIUKI_DUN_GET);*r=live;return 0;
}
int main(int argc,char **argv)
{
    assert(argc==2);struct cp_dun_view v;struct cp_dun_request q={0};assert(!cp_dun_run(argv[1],&q,&v,native));assert(v.generation==1);
    q=(struct cp_dun_request){.operation=CP_DUN_SAVE,.generation=1,.entry={.name="Fixture ISP",.connection={.port=1,.baud=57600,.flags=4,.phone="9,5551234",.user="user",.password="secret"}}};
    assert(!cp_dun_run(argv[1],&q,&v,native) && v.generation==2 && !v.entries[0].connection.password[0] && !q.entry.connection.password[0]);
    char path[600];snprintf(path,sizeof(path),"%s/DIALUP.DAT",argv[1]);FILE *f=fopen(path,"rb");assert(f);char bytes[8192]={0};size_t n=fread(bytes,1,sizeof(bytes),f);assert(!fclose(f));assert(n>200 && n<sizeof(bytes));
    for(size_t i=0;i+6<n;i++)assert(memcmp(bytes+i,"secret",6));
    q.operation=CP_DUN_REMOVE;q.generation=1;assert(cp_dun_run(argv[1],&q,&v,native)==-EAGAIN);
    q=(struct cp_dun_request){.operation=CP_DUN_READ};assert(!cp_dun_run(argv[1],&q,&v,native) && !strcmp(v.entries[0].name,"Fixture ISP"));
    q=(struct cp_dun_request){.operation=CP_DUN_CONNECT,.generation=v.generation,.entry=v.entries[0],.live=v.live};strcpy(q.entry.connection.password,"secret");
    assert(!cp_dun_run(argv[1],&q,&v,native) && dials==1 && !q.entry.connection.password[0]);
    q.operation=CP_DUN_DISCONNECT;assert(!cp_dun_run(argv[1],&q,&v,native) && !v.live.state);
    q.operation=CP_DUN_SAVE;q.entry.connection.port=99;assert(cp_dun_run(argv[1],&q,&v,native)==-EINVAL);
    q.operation=CP_DUN_REMOVE;assert(!cp_dun_run(argv[1],&q,&v,native) && !v.entries[0].name[0]);
    /* Microsoft VPN Adapter entries: host name, own slot for status/connect. */
    q=(struct cp_dun_request){.operation=CP_DUN_SAVE,.index=1,.generation=v.generation,.entry={.name="Office VPN",.connection={.port=0,.baud=57600,.flags=CIUKI_DUN_VPN|6,.phone="vpn.example.test",.user="DOMAIN\\alice"}}};
    assert(!cp_dun_run(argv[1],&q,&v,native) && !strcmp(v.entries[1].connection.phone,"vpn.example.test") && (v.entries[1].connection.flags&CIUKI_DUN_VPN));
    uint32_t book=v.generation;struct cp_dun_entry office=v.entries[1];struct cp_dun_request bad=q;bad.generation=book;strcpy(bad.entry.connection.phone,"vpn example");assert(cp_dun_run(argv[1],&bad,&v,native)==-EINVAL);
    bad.generation=book;strcpy(bad.entry.connection.phone,"vpn.example.test");bad.entry.connection.flags|=CIUKI_DUN_DIRECT;assert(cp_dun_run(argv[1],&bad,&v,native)==-EINVAL);
    unsigned gets=tunnel_gets;q=(struct cp_dun_request){.operation=CP_DUN_STATUS,.index=1,.entry=office};
    assert(!cp_dun_run(argv[1],&q,&v,native) && tunnel_gets==gets+1 && (v.live.flags&CIUKI_DUN_VPN) && v.live.generation==40);
    q=(struct cp_dun_request){.operation=CP_DUN_READ};assert(!cp_dun_run(argv[1],&q,&v,native));
    q=(struct cp_dun_request){.operation=CP_DUN_CONNECT,.index=1,.generation=v.generation,.entry=v.entries[1],.live=tunnel};strcpy(q.entry.connection.password,"vpnpass");
    assert(!cp_dun_run(argv[1],&q,&v,native) && tunnels==1 && v.live.state==CIUKI_DUN_NEGOTIATING && (v.live.flags&CIUKI_DUN_VPN) && !q.entry.connection.password[0]);
    assert(live.state==CIUKI_DUN_OFFLINE);   /* the serial slot is untouched */
    puts("PASS real phonebook: atomic persistence, independent no-secret readback, stale/invalid refusal, connect/disconnect dispatch, VPN adapter entries on the tunnel slot and input wiping");return 0;
}
