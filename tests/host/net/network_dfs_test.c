/* fx-gap61 round 3 NW-12: the registered SMB provider follows DFS links on the same server (MS-DFSC 3.1.4.1,
 * 3.1.5.1) as further trees of the authenticated session. Independent byte-level peer with several trees: no
 * production encoders or parsers. SPDX-License-Identifier: MIT */
#include "../../../apps/files/smb_client.h"
#include "../../../src/kernel/fs/network_smb.h"
#include "../../../src/kernel/fs/vfs_network.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned allocations;
static unsigned open_failures;
static void (*free_observer)(void *,size_t);
void *fs_contig_alloc(size_t n) { void *p=calloc(1,n); if(p) allocations++; return p; }
void fs_contig_free(void *p,size_t n) { (void)n; if(p) { assert(allocations); if(free_observer)free_observer(p,n); allocations--; } free(p); }

static unsigned le16(const unsigned char *p) { return p[0]+256u*p[1]; }
static void w16(unsigned char *p,unsigned v) { p[0]=(unsigned char)v;p[1]=(unsigned char)(v>>8); }
static void w32(unsigned char *p,unsigned v) { w16(p,v);w16(p+2,v>>16); }

enum { TID_ROOT=0x100, TID_DATA=0x200, TID_IPC=0x300, TID_NEST=0x400, FID=0x55 };
struct peer {
    unsigned char tx[SMB_WIRE+4],rx[SMB_WIRE+16];size_t sent,size,used;
    unsigned tree_connects,referrals,disconnected[5],renames,mkdirs,opened_on,read_on,closed_on;
    unsigned referral_len;unsigned char referral[2048];
    char last_tree[300],last_path[300],referral_path[300],mkdir_path[300];
    unsigned last_tid,data_dfs;
    unsigned deny_session,script_size,open_status,read_zero;char expected_user[64];
    unsigned logon_calls,logon_status,logon_missing,logon_code;char logon_script[64],logon_user[24],logon_station[20];
};
static struct peer server,other;
static unsigned tid_index(unsigned tid) { return tid>>8; }
/* ASCII-only UTF-16LE string at q[at] (null terminated). */
static void ascii(const unsigned char *q,size_t at,size_t end,char *out,size_t cap)
{ size_t n=0;while(at+1<end&&(q[at]||q[at+1])&&n+1<cap) { out[n++]=(char)q[at];at+=2; }out[n]=0; }
static unsigned put_unicode(unsigned char *out,const char *s) { unsigned n=0;for(;*s;s++,n+=2)w16(out+n,(unsigned char)*s);w16(out+n,0);return n+2; }
/* RESP_GET_DFS_REFERRAL v3 (MS-DFSC 2.2.4, 2.2.5.3.1): PathConsumed in bytes, 34-byte entries, strings after. */
static unsigned referral(unsigned char *out,unsigned consumed,const char *dfs_path,const char *const *address,unsigned count)
{
    memset(out,0,1024);w16(out,consumed);w16(out+2,count);w32(out+4,2);
    unsigned strings=8+34*count,path_at=strings;strings+=put_unicode(out+strings,dfs_path);
    for(unsigned i=0;i<count;i++) {
        unsigned char *e=out+8+34*i;w16(e,3);w16(e+2,34);w16(e+4,0);w16(e+6,0);w32(e+8,300);
        w16(e+12,path_at-(8+34*i));w16(e+14,path_at-(8+34*i));w16(e+16,strings-(8+34*i));strings+=put_unicode(out+strings,address[i]);
    }
    return strings;
}
static void reply(struct peer *s)
{
    const unsigned char *q=s->tx+4;size_t qn=s->sent-4;unsigned cmd=q[4],tid=le16(q+24),flags2=le16(q+10);
    assert(!memcmp(q,"\xffSMB",4)&&le16(q+26)==1);s->last_tid=tid;
    unsigned wc=0;size_t data=0;unsigned status=0;
    switch(cmd) { case 0x72:wc=17;break;case 0x73:case 0x75:wc=3;break;case 0xa2:wc=34;break;case 0x2e:wc=12;break;case 0x32:case 0x25:wc=10;break; }
    unsigned char *p=s->rx+4;memset(s->rx,0,sizeof(s->rx));memcpy(p,q,32);p[9]|=0x80;
    size_t at=35+2*wc;
    if(cmd==0x72) {
        w16(p+33,0);p[35]=3;w16(p+36,1);w32(p+40,32768);w32(p+48,0x1234);w32(p+52,4|8|16|64|512|0x1000);p[66]=8;
        memcpy(p+at,"\x01\x23\x45\x67\x89\xab\xcd\xef",8);data=8;
    } else if(cmd==0x73) {
        if(s==&other) {
            unsigned start=61+le16(q+47)+le16(q+49);if(start&1)start++;
            char user[64];ascii(q,start,qn,user,sizeof(user));assert(!strcmp(user,s->expected_user[0] ? s->expected_user : "TargetUser"));
        }
        if(s->deny_session)status=0xc000006d;
        w16(p+28,0x123);
    } else if(cmd==0x75) {
        /* TREE_CONNECT_ANDX: no password on a user-level session (PasswordLength 1), Unicode \\server\share. */
        assert(le16(q+28)==0x123);unsigned password=le16(q+39),start=43+password;if(start&1)start++;
        ascii(q,start,qn,s->last_tree,sizeof(s->last_tree));s->tree_connects++;
        unsigned new_tid=0,optional=0;
        if(!strcmp(s->last_tree,"\\\\Fs1\\Root")) { assert(password==24||password==1);new_tid=TID_ROOT;optional=2; }
        else if(!strcmp(s->last_tree,"\\\\Fs1\\IPC$")) { assert(password==1);new_tid=TID_IPC; }
        else if(!strcmp(s->last_tree,"\\\\Other\\data")) {assert(s==&other && (password==24 || password==1));new_tid=TID_DATA;}
        else if(!strcmp(s->last_tree,"\\\\Pdc\\NETLOGON")) {assert(password==1);new_tid=TID_DATA;}
        else if(!strcmp(s->last_tree,"\\\\Fs1\\Data")) { assert(password==1);new_tid=TID_DATA;optional=s->data_dfs?2:0; }
        else if(!strcmp(s->last_tree,"\\\\Fs1\\IPC$")||!strcmp(s->last_tree,"\\\\Pdc\\IPC$")) { new_tid=TID_IPC; }
        else if(!strcmp(s->last_tree,"\\\\Fs1\\Nest")) { assert(password==1);new_tid=TID_NEST;optional=2; }
        else status=0xc00000cc;                                                  /* STATUS_BAD_NETWORK_NAME */
        w16(p+24,new_tid);w16(p+37,optional);
    } else if(cmd==0x71) {
        s->disconnected[tid_index(tid)]++;
    } else if(cmd==0xa2) {
        unsigned start=83+1;ascii(q,start,qn,s->last_path,sizeof(s->last_path));
        if(tid==TID_ROOT&&!strncmp(s->last_path,"\\Fs1\\Root\\",10)&&(!strncmp(s->last_path+10,"link",4)||!strncmp(s->last_path+10,"far",3)))
            status=0xc0000257;                                                   /* STATUS_PATH_NOT_COVERED */
        else { s->opened_on=tid;w16(p+38,FID);w32(p+88,s->script_size ? s->script_size : 5);status=s->open_status; }
    } else if(cmd==0x2e) {
        assert(le16(q+37)==FID);s->read_on=tid;w16(p+43,s->read_zero ? 0 : 5);w16(p+45,(unsigned)at);memcpy(p+at,"dfs!!",5);data=s->read_zero ? 0 : 5;
    } else if(cmd==4) {
        assert(le16(q+33)==FID);s->closed_on=tid;
    } else if(cmd==0) {
        ascii(q,36,qn,s->mkdir_path,sizeof(s->mkdir_path));s->mkdirs++;
        if(tid==TID_ROOT&&!strncmp(s->mkdir_path,"\\Fs1\\Root\\link",14))status=0xc0000257;
    } else if(cmd==7) {
        s->renames++;
    } else if(cmd==0x25) {
        /* RAP NetWkstaUserLogon (opcode 132) on IPC$: an NT controller's logon record (Samba api_WWkstaUserLogon). */
        unsigned pn=le16(q+51),po=le16(q+53);assert(tid==TID_IPC&&pn==94&&po+pn<=qn&&le16(q+po)==132);
        memcpy(s->logon_user,q+po+36,21);s->logon_user[21]=0;memcpy(s->logon_station,q+po+74,16);s->logon_station[16]=0;s->logon_calls++;
        if(s->logon_missing) status=0xc0000010;                                   /* a controller without the call */
        else {
            unsigned char *rp=p+at;w16(rp,s->logon_status);w16(rp+2,0);w16(rp+4,0);
            unsigned char *d=rp+8;memset(d,0,200);w16(d,s->logon_code);memcpy(d+2,"ALICE",5);w16(d+24,2);unsigned off=78;
            const char *strs[3]={"\\\\PDC","CORP",s->logon_script};
            for(unsigned i=0;i<3;i++) { w32(d+62+4*i,off);size_t n=strlen(strs[i])+1;memcpy(d+off,strs[i],n);off+=(unsigned)n; }
            unsigned dl=s->logon_status?0:off;
            w16(p+33,6);w16(p+35,dl);w16(p+39,6);w16(p+41,(unsigned)at);w16(p+45,dl);w16(p+47,(unsigned)at+8);data=8+dl;
        }
    } else if(cmd==0x32) {
        unsigned sub=le16(q+61),pn=le16(q+51),po=le16(q+53);assert(po+pn<=qn);
        unsigned char *payload=p+at;unsigned par=0,bytes=0;
        if(sub==0x10) {
            /* TRANS2_GET_DFS_REFERRAL only on the IPC$ tree. */
            assert(tid==TID_IPC&&le16(q+po)==3);s->referrals++;ascii(q,po+2,po+pn,s->referral_path,sizeof(s->referral_path));
            bytes=s->referral_len;memcpy(payload,s->referral,bytes);
        } else if(sub==5) {
            assert(le16(q+po)==0x107);ascii(q,po+6,po+pn,s->last_path,sizeof(s->last_path));
            if(tid==TID_ROOT&&!strncmp(s->last_path,"\\Fs1\\Root\\link",14)&&(!s->last_path[14]||s->last_path[14]=='\\'))status=0xc0000257;
            else if(tid==TID_ROOT&&!strncmp(s->last_path,"\\Fs1\\Root\\bad",13))status=0xc0000257;
            else if(tid==TID_DATA&&!strncmp(s->last_path,"\\Fs1\\Data\\sub\\deep",18))status=0xc0000257;
            else { bytes=100;w32(payload+48,tid==TID_DATA?7:tid==TID_NEST?9:3);w32(payload+32,0x10); }
        } else if(sub==1) {
            ascii(q,po+12,po+pn,s->last_path,sizeof(s->last_path));
            if(tid==TID_ROOT&&!strncmp(s->last_path,"\\Fs1\\Root\\link",14))status=0xc0000257;
            else {
                par=10;w16(payload,0xabc);w16(payload+2,1);w16(payload+4,1);
                unsigned char *e=payload+par;bytes=par+94+10;w32(e+40,5);w32(e+56,0x20);w32(e+60,10);memcpy(e+94,tid==TID_DATA?"i\0n\0D\0a\0t\0":"r\0o\0o\0t\0s\0",10);
            }
        } else assert(!"unexpected TRANSACTION2");
        if(!bytes)bytes=par;
        w16(p+33,par);w16(p+35,bytes-par);w16(p+39,par);w16(p+41,(unsigned)at);w16(p+45,bytes-par);w16(p+47,(unsigned)at+par);data=bytes;
    } else assert(!"unexpected command");
    (void)flags2;
    p[32]=(unsigned char)wc;
    if(status) { w32(p+5,status);p[32]=0;at=35;data=0; }
    w16(p+at-2,(unsigned)data);size_t n=at+data;
    s->rx[1]=(unsigned char)(n>>16);s->rx[2]=(unsigned char)(n>>8);s->rx[3]=(unsigned char)n;s->size=n+4;s->used=0;
}
static int send_bytes(void *ctx,const void *p,size_t n)
{
    struct peer *s=ctx;
    assert(s->sent+n<=sizeof(s->tx));memcpy(s->tx+s->sent,p,n);s->sent+=n;
    if(s->sent>=4) { size_t total=4+((size_t)s->tx[1]<<16)+((size_t)s->tx[2]<<8)+s->tx[3];if(s->sent==total) { reply(s);s->sent=0; } }
    return (int)n;
}
static int recv_bytes(void *ctx,void *p,size_t n)
{ struct peer *s=ctx;size_t left=s->size-s->used;if(n>left)n=left;memcpy(p,s->rx+s->used,n);s->used+=n;return (int)n; }
static unsigned opened,closed;
static int transport_open(void *ctx,const struct smb_path *p,struct smb_io *io,void **owner)
{ if(open_failures){open_failures--;return -ETIMEDOUT;}assert(ctx==&server);struct peer *peer=!strcmp(p->server,"Other")?&other:&server;assert(peer==&other || ((!strcmp(p->server,"Fs1") && !strcmp(p->share,"Root")) || (!strcmp(p->server,"Pdc") && !strcmp(p->share,"IPC$"))));*io=(struct smb_io){peer,send_bytes,recv_bytes};*owner=peer;opened++;return 0; }
static void transport_close(void *ctx,void *owner) { assert(ctx==&server && (owner==&server || owner==&other));closed++; }
static int transport_random(void *ctx,void *out,size_t n) { (void)ctx;memset(out,0xaa,n);return 0; }
static int save_maps(void *ctx,struct np_identity who,const struct np_mapping *maps,unsigned count) { (void)ctx;(void)who;(void)maps;(void)count;return 0; }
static unsigned listed;static char listed_name[64];
static int found(void *ctx,const char *name,const struct np_info *i) { (void)ctx;(void)i;listed++;snprintf(listed_name,sizeof(listed_name),"%s",name);return 0; }

int main(void)
{
    struct vfs *v=calloc(1,sizeof(*v));assert(v);
    struct np_smb_transport t={&server,transport_open,transport_close,0,transport_random};
    assert(!vfs_network_smb_register(v,&t,(struct np_host){.ctx=&server,.save=save_maps}));
    struct np_router *r=v->network;struct np_identity who={1000,7};
    struct np_mapping map={.letter='Z',.target="\\\\Fs1\\Root",.user="User",.domain="Domain"};
    int mapped=np_map(r,who,&map,"Password");
    fprintf(stderr,"DFS map: mapped=%d opened=%u tree_connects=%u\n",mapped,opened,server.tree_connects);
    assert(!mapped);
    assert(opened==1);
    assert(server.tree_connects==1);
    /* The check of the mapped root names it exactly, with nothing after the share: an unterminated name followed
     * by stack bytes maps or fails by chance. */
    assert(!strcmp(server.last_path,"\\Fs1\\Root"));
    struct np_info info;
    listed=0;assert(!np_list(r,who,"Z:\\",found,&listed) && listed==1 && !strcmp(listed_name,"roots") && !strcmp(server.last_path,"\\Fs1\\Root\\*"));
    assert(!np_stat(r,who,"Z:\\",&info) && (info.attributes&16) && !strcmp(server.last_path,"\\Fs1\\Root"));

    /* A plain name in the DFS root: full \server\share\path form, no referral. */
    assert(!np_stat(r,who,"Z:\\plain",&info) && info.size==3 && !strcmp(server.last_path,"\\Fs1\\Root\\plain") && !server.referrals);

    /* First use of \link: PATH_NOT_COVERED, referral over IPC$, three targets: another server (skipped, nothing
     * sent to it), a missing share on this server (replica failover), then \\FS1\Data\sub (case-insensitive). */
    const char *targets[]={"\\Other\\data","\\Fs1\\Gone","\\FS1\\Data\\sub"};
    server.referral_len=referral(server.referral,2*14,"\\Fs1\\Root\\link",targets,3);
    int h=np_open(r,who,"Z:\\link\\dir\\file",O_RDONLY,&info);
    assert(h>0 && info.size==5 && server.referrals==1 && !strcmp(server.referral_path,"\\Fs1\\Root\\link\\dir\\file"));
    assert(server.opened_on==TID_DATA && !strcmp(server.last_path,"\\sub\\dir\\file"));
    assert(server.tree_connects==1+1+2);                                         /* IPC$, Gone (refused), Data */
    char bytes[6]={0};assert(np_io(r,who,h,0,bytes,5,false)==5 && !strcmp(bytes,"dfs!!") && server.read_on==TID_DATA);
    assert(np_disconnect(r,who,'Z',0)==-EBUSY);
    assert(!np_close(r,who,h) && server.closed_on==TID_DATA);

    /* Later names under the link go straight to its tree; a longer sibling name is not under it. */
    assert(!np_stat(r,who,"Z:\\LINK\\other",&info) && info.size==7 && !strcmp(server.last_path,"\\sub\\other") && server.referrals==1);
    assert(!np_stat(r,who,"Z:\\link",&info) && server.last_tid==TID_DATA && !strcmp(server.last_path,"\\sub"));
    assert(!np_stat(r,who,"Z:\\linkage",&info) && server.last_tid==TID_ROOT && !strcmp(server.last_path,"\\Fs1\\Root\\linkage"));
    listed=0;assert(!np_list(r,who,"Z:\\link",found,&listed) && listed==1 && !strcmp(listed_name,"inDat") && !strcmp(server.last_path,"\\sub\\*"));
    assert(!np_mutate(r,who,0,"Z:\\link\\made",0,0) && server.last_tid==TID_DATA && !strcmp(server.mkdir_path,"\\sub\\made"));
    /* A rename across the link boundary is a cross-device move; nothing reaches the server. */
    assert(np_mutate(r,who,3,"Z:\\link\\a","Z:\\plain2",0)==-EXDEV && !server.renames);
    assert(!np_mutate(r,who,3,"Z:\\link\\a","Z:\\link\\b",0) && server.renames==1 && server.last_tid==TID_DATA);

    /* Every target on another server: refused, no tree connect, no credential sent anywhere. */
    unsigned connects=server.tree_connects;
    const char *far[]={"\\Other\\data","\\Third\\x"};
    server.referral_len=referral(server.referral,2*13,"\\Fs1\\Root\\far",far,2);
    assert(np_open(r,who,"Z:\\far\\x",O_RDONLY,&info)==-EACCES && server.tree_connects==connects && server.referrals==2);

    /* Hostile referrals: PathConsumed inside a component, or no progress at all, are refused (no loop); like any
     * protocol violation they retire the connection, whose trees are disconnected in order. */
    const char *data[]={"\\Fs1\\Data"};
    server.referral_len=referral(server.referral,2*12,"\\Fs1\\Root\\ba",data,1);
    assert(np_stat(r,who,"Z:\\bad\\x",&info)==-EPROTO && server.tree_connects==connects);
    assert(server.disconnected[tid_index(TID_DATA)]==1 && server.disconnected[tid_index(TID_IPC)]==1 && server.disconnected[tid_index(TID_ROOT)]==1);
    assert(np_stat(r,who,"Z:\\plain",&info)==-ENOTCONN && !np_reconnect(r,who,'Z',"Password") && opened==2);
    server.referral_len=referral(server.referral,2*9,"\\Fs1\\Root",data,1);
    assert(np_stat(r,who,"Z:\\bad\\x",&info)==-EPROTO && server.tree_connects==connects+2);   /* root again, IPC$ */
    assert(!np_reconnect(r,who,'Z',"Password") && !np_disconnect(r,who,'Z',0));

    /* A link inside a followed link (the Data tree is a DFS tree too): \link\deep -> \\Fs1\Nest. */
    memset(&server,0,sizeof(server));server.data_dfs=1;
    assert(!np_map(r,who,&map,"Password"));
    const char *first[]={"\\Fs1\\Data\\sub"};
    server.referral_len=referral(server.referral,2*14,"\\Fs1\\Root\\link",first,1);
    assert(!np_stat(r,who,"Z:\\link\\x",&info) && !strcmp(server.last_path,"\\Fs1\\Data\\sub\\x") && server.last_tid==TID_DATA);
    const char *nest[]={"\\Fs1\\Nest"};
    server.referral_len=referral(server.referral,2*18,"\\Fs1\\Data\\sub\\deep",nest,1);
    assert(!np_stat(r,who,"Z:\\link\\deep\\y",&info) && info.size==9 && server.last_tid==TID_NEST);
    assert(!strcmp(server.referral_path,"\\Fs1\\Data\\sub\\deep\\y") && !strcmp(server.last_path,"\\Fs1\\Nest\\y"));
    assert(!np_stat(r,who,"Z:\\link\\deep\\z",&info) && server.last_tid==TID_NEST && server.referrals==2);
    assert(!np_disconnect(r,who,'Z',0) && server.disconnected[tid_index(TID_NEST)]==1);

    /* fx-gap61 round 3: the Windows 9x domain logon record (CIUKI_NETWORK_DOMAIN_LOGON's provider path). */
    {
        memset(&server,0,sizeof(server));strcpy(server.logon_script,"scripts\\alice.bat");
        char script[1040];unsigned privilege=9;unsigned before=opened;
        struct np_domain_logon q={.server="Pdc",.user="alice",.domain="CORP",.password="Password",.workstation="retrobox",
            .script=script,.script_bytes=sizeof(script),.privilege=&privilege};
        assert(!np_domain_logon(r,who,&q) && !strcmp(script,"\\\\Pdc\\NETLOGON\\scripts\\alice.bat") && privilege==2);
        assert(server.logon_calls==1 && !strcmp(server.logon_user,"ALICE") && !strcmp(server.logon_station,"RETROBOX"));
        assert(opened==before+1 && closed==opened && server.disconnected[tid_index(TID_IPC)]==1);   /* nothing kept */
        strcpy(server.logon_script,"..\\..\\evil.bat");
        assert(np_domain_logon(r,who,&q)==-EACCES && !script[0] && closed==opened);                   /* outside NETLOGON */
        strcpy(server.logon_script,"x.bat");server.logon_status=2221;
        assert(np_domain_logon(r,who,&q)==-EACCES && !script[0]);
        server.logon_status=0;server.logon_missing=1;privilege=0;
        assert(!np_domain_logon(r,who,&q) && !script[0] && privilege==NP_PRIVILEGE_UNKNOWN);          /* validated, no record */
        struct np_domain_logon bad=q;bad.server="Pdc\\x";assert(np_domain_logon(r,who,&bad)==-EINVAL);
        assert(closed==opened);
    }
    /* Cross-server referrals use ONLY this identity's target-server credentials.
     * A different session's saved secret cannot authorize this request. */
    memset(&server,0,sizeof(server));memset(&other,0,sizeof(other));
    assert(!np_map(r,who,&map,"Password"));
    const char *remote_target[]={"\\Other\\data\\sub"};
    server.referral_len=referral(server.referral,2*13,"\\Fs1\\Root\\far",remote_target,1);
    assert(!np_cache_set(r,(struct np_identity){who.uid,who.session+1},"\\\\Other\\data",NP_CACHE_NETWORK,"TargetUser","TargetDomain","Different"));
    unsigned before=opened;
    assert(np_open(r,who,"Z:\\far\\file",O_RDONLY,&info)==-EACCES && opened==before);
    assert(!np_cache_set(r,who,"\\\\Other\\data",NP_CACHE_NETWORK,"TargetUser","TargetDomain","Different"));
    int remote=np_open(r,who,"Z:\\far\\file",O_RDONLY,&info);assert(remote>0 && opened==before+1);
    assert(other.opened_on==TID_DATA && !strcmp(other.last_path,"\\sub\\file"));
    memset(bytes,0,sizeof(bytes));assert(np_io(r,who,remote,0,bytes,5,false)==5 && !strcmp(bytes,"dfs!!"));
    assert(!np_close(r,who,remote) && other.closed_on==TID_DATA);
    /* Removing the password list does not invalidate an already authenticated
     * session. Logoff retires its transport and all open trees. */
    assert(!np_cache_forget(r,who,"\\\\Other\\data",NP_CACHE_NETWORK));
    assert(!np_stat(r,who,"Z:\\far\\file",&info));
    np_logoff(r,who);
    vfs_network_destroy(v);free(v);assert(!allocations && opened==closed);
    puts("PASS DFS redirector: same-server links followed as session trees (replica failover, nested links, handles on the link tree), cross-server target credentials isolated by session, remote handles, logoff cleanup, hostile referrals refused; domain logon record over its own IPC$ session (NETLOGON script confined, refused account, controller without the call)");
    return 0;
}
