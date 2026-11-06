/* SPDX-License-Identifier: MIT
 * Independent review regressions. Run each finding in its own process so an
 * assertion in one old-code reproducer cannot hide another finding. */
#include "../../../apps/netshare/browse_client.h"
#include "../../../apps/libprint/print.h"
#include <arpa/inet.h>
#include <assert.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

static int fixture_socket(int domain,int type,int protocol);
static int fixture_bind(int fd,const struct sockaddr *address,socklen_t size);
static int fixture_setsockopt(int fd,int level,int option,const void *value,socklen_t size);
static int fixture_poll(struct pollfd *fds,nfds_t count,int timeout);
static ssize_t fixture_recvfrom(int fd,void *out,size_t cap,int flags,struct sockaddr *address,socklen_t *size);
static ssize_t fixture_sendto(int fd,const void *data,size_t size,int flags,const struct sockaddr *address,socklen_t length);
static int fixture_load(const char *path,struct ns_config *c);
static const char *fixture_cache_path(void);
static int fixture_registration_reply(struct ns_registration *r,const struct ns_config *c,const uint8_t *p,size_t n,uint32_t from,uint64_t now);
/* Exercise the real event loop and endpoint selection without binding ports
 * or sending packets. Only the OS socket/config boundary is substituted. */
#define socket fixture_socket
#define bind fixture_bind
#define setsockopt fixture_setsockopt
#define poll fixture_poll
#define recvfrom fixture_recvfrom
#define sendto fixture_sendto
#define ns_load fixture_load
#define ns_cache_path fixture_cache_path
#define ns_registration_reply fixture_registration_reply
#include "../../../apps/netshare/daemon.c"
#undef socket
#undef bind
#undef setsockopt
#undef poll
#undef recvfrom
#undef sendto
#undef ns_load
#undef ns_cache_path
#undef ns_registration_reply

static void le16(uint8_t *p,unsigned n) { p[0]=(uint8_t)n;p[1]=(uint8_t)(n>>8); }
static void le32(uint8_t *p,uint32_t n) { le16(p,n);le16(p+2,n>>16); }
static unsigned get16(const uint8_t *p) { return p[0]|(unsigned)p[1]<<8; }
static uint32_t get32(const uint8_t *p) { return get16(p)|(uint32_t)get16(p+2)<<16; }
static void be16(uint8_t *p,unsigned n) { p[0]=(uint8_t)(n>>8);p[1]=(uint8_t)n; }
static void be32(uint8_t *p,uint32_t n) { be16(p,n>>16);be16(p+2,n); }
static struct ns_config config;
static struct ns_browser browser;
static struct ns_session session;
static struct ns_session *wire_session=&session;
static struct sockaddr_in sender;
static uint8_t query[80],answer[80];
static size_t query_size,answer_size;
static struct sockaddr_in destination;
static unsigned answer_count;
static unsigned registration_calls;
static int fixture_registration_reply(struct ns_registration *r,const struct ns_config *c,const uint8_t *p,size_t n,uint32_t from,uint64_t now)
{ registration_calls++;return ns_registration_reply(r,c,p,n,from,now); }
static int fixture_socket(int domain,int type,int protocol)
{ assert(domain==AF_INET && (type&SOCK_DGRAM) && !protocol);return open("/dev/null",O_RDONLY); }
static int fixture_bind(int fd,const struct sockaddr *address,socklen_t size)
{ (void)fd;assert(size==sizeof(struct sockaddr_in) && address->sa_family==AF_INET);return 0; }
static int fixture_setsockopt(int fd,int level,int option,const void *value,socklen_t size)
{ (void)fd;(void)level;(void)option;(void)value;(void)size;return 0; }
static int fixture_poll(struct pollfd *fds,nfds_t count,int timeout)
{ assert(count==4+CLIENTS && timeout==100 && fds[0].fd>=0);fds[0].revents=POLLIN;running=0;return 1; }
static ssize_t fixture_recvfrom(int fd,void *out,size_t cap,int flags,struct sockaddr *address,socklen_t *size)
{ (void)fd;assert(!flags && cap>=query_size && *size==sizeof(sender));memcpy(out,query,query_size);memcpy(address,&sender,sizeof(sender));return (ssize_t)query_size; }
static ssize_t fixture_sendto(int fd,const void *data,size_t size,int flags,const struct sockaddr *address,socklen_t length)
{
    (void)fd;assert(!flags && length==sizeof(destination));const uint8_t *p=data;
    if (size>=12 && (p[2]&0x80)) { assert(size<=sizeof(answer));memcpy(answer,p,size);answer_size=size;memcpy(&destination,address,length);answer_count++; }
    return (ssize_t)size;
}
static int fixture_load(const char *path,struct ns_config *c)
{ (void)path;ns_defaults(c);c->files=1;c->browse=0;return 0; }
static const char *fixture_cache_path(void) { return "/dev/null/netshare-review-cache"; }
static void test_nbns(void)
{
    fixture_load(NULL,&config);
    memset(query,0,sizeof(query));be16(query,0x1234);be16(query+2,0x0110);be16(query+4,1);
    ns_nb_name(query+12,config.computer,0x20);be16(query+46,0x20);be16(query+48,1);query_size=50;
    sender=(struct sockaddr_in){.sin_family=AF_INET,.sin_addr={.s_addr=inet_addr("127.0.0.2")}};
    const unsigned ports[]={49152,137,1,65535};
    for (unsigned i=0;i<sizeof(ports)/sizeof(*ports);i++) {
        sender.sin_port=htons((uint16_t)ports[i]);answer_count=0;answer_size=0;registration_calls=0;running=1;
        assert(!ns_daemon("unused"));
        assert(answer_count==1 && answer_size==62);
        assert(destination.sin_family==AF_INET && destination.sin_port==sender.sin_port && destination.sin_addr.s_addr==sender.sin_addr.s_addr);
        assert(answer[0]==0x12 && answer[1]==0x34 && answer[2]&0x80);
        uint32_t own=inet_addr("127.0.0.1");assert(!memcmp(answer+58,&own,4));
        assert(registration_calls==(ports[i]==137 ? 4u : 0u));
    }
    query_size=49;answer_count=0;running=1;assert(!ns_daemon("unused") && !answer_count);
    query_size=50;query[2]|=0x80;answer_count=0;running=1;assert(!ns_daemon("unused") && !answer_count);
    puts("PASS review NBNS: real daemon accepts arbitrary source ports and replies to the sender endpoint");
}
static void test_wack(void)
{
    ns_defaults(&config);config.wins[0]=inet_addr("10.0.0.1");
    struct ns_registration r;uint8_t p[80],wack[80]={0};
    ns_registration_init(&r,inet_addr("10.0.0.2"),inet_addr("10.0.0.255"),0x20,0);
    assert(ns_registration_tick(&r,&config,0,7,p)==68);
    be16(wack,7);be16(wack+2,0xbc00);be16(wack+6,1);ns_nb_name(wack+12,config.computer,0x20);
    be16(wack+46,0x20);be16(wack+48,1);be32(wack+50,10);be16(wack+54,2);be16(wack+56,0x2900);
    assert(ns_registration_reply(&r,&config,wack,58,config.wins[0],100));
    assert(r.next==10100 && r.attempts==1 && !r.registered && !r.conflict);
    assert(!ns_registration_tick(&r,&config,10099,8,p));
    for (size_t n=0;n<58;n++) assert(!ns_registration_reply(&r,&config,wack,n,config.wins[0],101));
    be16(wack+54,6);assert(!ns_registration_reply(&r,&config,wack,58,config.wins[0],101));
    be16(wack+54,1);assert(!ns_registration_reply(&r,&config,wack,58,config.wins[0],101));
    be16(wack+54,2);assert(!ns_registration_reply(&r,&config,wack,58,inet_addr("10.0.0.3"),101));
    wack[1]++;assert(!ns_registration_reply(&r,&config,wack,58,config.wins[0],101));wack[1]--;
    wack[13]^=1;assert(!ns_registration_reply(&r,&config,wack,58,config.wins[0],101));wack[13]^=1;
    assert(r.next==10100);assert(ns_registration_tick(&r,&config,10100,8,p));
    puts("PASS review WACK: two-byte RDATA, ten-second deadline, boundary retry and malformed/source/ID/name rejection");
}
static void test_rap_comment(void)
{
    struct ns_sync *s=calloc(1,sizeof(*s));assert(s);ns_sync_init(s);
    uint8_t p[104]={0};memcpy(p,"\xffSMB",4);p[4]=0x25;p[9]=0x80;p[32]=10;
    le16(p+30,99);le16(p+33,8);le16(p+35,40);le16(p+39,8);le16(p+41,56);le16(p+45,40);le16(p+47,64);le16(p+53,49);
    le16(p+58,4096);le16(p+60,1);le16(p+62,1);strcpy((char *)p+64,"REMOTE");p[80]=4;p[81]=10;le32(p+82,3);
    le16(p+86,4096+26);strcpy((char *)p+90,"Remote files");
    const unsigned high_words[]={0xdead,0,0xffff,1};
    for (unsigned state=5;state<=6;state++) for (unsigned i=0;i<sizeof(high_words)/sizeof(*high_words);i++) {
        memset(&browser,0,sizeof(browser));s->state=state;s->mid=99;s->address=3;strcpy(s->name,"REMOTE");strcpy(s->group,"WORKGROUP");le16(p+88,high_words[i]);
        assert(ns_sync_response(s,&browser,p,sizeof(p),2000)==1);
        struct ns_peer *peer=state==5 ? browser.peers : browser.groups;
        assert(!strcmp(peer[0].name,"REMOTE") && !strcmp(peer[0].comment,"Remote files"));
        s->state=state;s->mid=99;le16(p+86,4095);
        assert(ns_sync_response(s,&browser,p,sizeof(p),2001)==-1 && !strcmp(peer[0].comment,"Remote files"));
        le16(p+86,4096+26);
    }
    ns_sync_close(s);free(s);
    puts("PASS review RAP: arbitrary high comment words ignored for server/group validation and copying; invalid low word rejected atomically");
}

static uint8_t in[NS_PACKET],out[NS_PACKET];
static unsigned wc,bytes;
static uint16_t uid,tid;
static uint8_t *request(unsigned cmd,unsigned words)
{
    memset(in,0,sizeof(in));memcpy(in,"\xffSMB",4);in[4]=(uint8_t)cmd;in[9]=0x18;le16(in+10,0x4001);le16(in+24,tid);le16(in+28,uid);le16(in+30,17);in[32]=(uint8_t)words;wc=words;bytes=0;return in+33;
}
static void payload(const void *data,size_t n)
{ assert(35+2*wc+bytes+n<=sizeof(in));memcpy(in+35+2*wc+bytes,data,n);bytes+=(unsigned)n; }
static uint32_t dispatch(void)
{ le16(in+33+2*wc,bytes);assert(ns_dispatch(&config,&browser,wire_session,in,35+2*wc+bytes,out,sizeof(out))>=35);return get32(out+5); }
static void tree(const char *name,const char *password)
{
    uint8_t *p=request(0x75,4);p[0]=255;
    if (password) { uint8_t hash[16],response[24];assert(!ns_lm_hash(password,hash));ns_lm_response(hash,session.challenge,response);le16(p+6,24);payload(response,24); }
    else { le16(p+6,1);payload("",1); }
    char unc[64];snprintf(unc,sizeof(unc),"\\\\CIUKIOS\\%s",name);payload(unc,strlen(unc)+1);payload("?????",6);assert(!dispatch());tid=(uint16_t)get16(out+24);
}
static void tree_close(void) { request(0x71,0);assert(!dispatch());tid=0; }
static uint16_t file_open(uint32_t access)
{
    uint8_t *p=request(0xa2,24);p[0]=255;le32(p+15,access);le32(p+31,7);le32(p+35,1);payload("authorization.txt",18);assert(!dispatch());return (uint16_t)get16(out+38);
}
static struct ns_handle *file_handle(uint16_t fid)
{ for (unsigned i=0;i<NS_HANDLES;i++) if (session.handles[i].id==fid) return &session.handles[i];assert(0);return NULL; }
static void file_close(uint16_t fid,uint32_t stamp)
{
    session.locks[0]=(struct ns_lock){.used=1,.fid=fid,.offset=0,.length=1};
    uint8_t *p=request(4,3);le16(p,fid);le32(p+2,stamp);assert(!dispatch());
    for (unsigned i=0;i<NS_HANDLES;i++) assert(session.handles[i].id!=fid);
    for (unsigned i=0;i<NS_LOCKS;i++) assert(!session.locks[i].used || session.locks[i].fid!=fid);
}
static void init_files(const char *root,char path[NS_PATH])
{
    ns_defaults(&config);config.files=1;
    const char *names[]={"PUBLIC","READONLY","LOCKED"};
    for (unsigned i=0;i<3;i++) { struct ns_share *s=&config.shares[i];s->present=1;s->access=i==0 ? NS_FULL : i==1 ? NS_READ : NS_PASSWORD;strcpy(s->name,names[i]);assert(strlen(root)<sizeof(s->path));strcpy(s->path,root); }
    assert(!ns_lm_hash("read",config.shares[2].read_hash) && !ns_lm_hash("full",config.shares[2].full_hash));config.shares[2].read_set=config.shares[2].full_set=1;
    assert(snprintf(path,NS_PATH,"%s/authorization.txt",root)<NS_PATH);FILE *f=fopen(path,"wb");assert(f && fwrite("original",1,8,f)==8 && !fclose(f));
    uint8_t challenge[8]={1,2,3,4,5,6,7,8};ns_session_init(&session,challenge);
    request(0x72,0);payload("\2NT LM 0.12",12);assert(!dispatch());uint8_t *p=request(0x73,13);p[0]=255;assert(!dispatch());uid=(uint16_t)get16(out+28);
}
static void stamp_file(const char *path,int64_t stamp)
{ struct ns_metadata m={.modified=stamp};assert(!ns_metadata_set(path,NS_META_MODIFIED,&m)); }
static void check_file(const char *path,int64_t stamp)
{ struct ns_metadata m;assert(!ns_metadata_get(path,&m) && m.modified==stamp);struct stat st;assert(!stat(path,&st) && st.st_size==8); }
static void test_close(const char *root)
{
    char path[NS_PATH];init_files(root,path);stamp_file(path,1700000000);
    tree("LOCKED","read");uint16_t fid=file_open(0x80000000u);file_close(fid,1700000100);check_file(path,1700000000);tree_close();
    tree("READONLY",NULL);fid=file_open(1);file_close(fid,1700000100);check_file(path,1700000000);tree_close();
    tree("LOCKED","full");
    const uint32_t access[]={0x80000000u,1,0x100,0x20000,0,0x40000000u,0x10000000u,2,4};
    for (unsigned i=0;i<sizeof(access)/sizeof(*access);i++) {
        stamp_file(path,1700000000);fid=file_open(access[i]);file_close(fid,1700000100);check_file(path,i<5 ? 1700000000 : 1700000100);
    }
    const uint32_t sentinel[]={0,UINT32_MAX};
    for (unsigned i=0;i<2;i++) { stamp_file(path,1700000000);fid=file_open(2);file_close(fid,sentinel[i]);check_file(path,1700000000); }
    stamp_file(path,1700000000);fid=file_open(2);file_handle(fid)->suppress=NS_META_MODIFIED;file_close(fid,1700000100);check_file(path,1700000000);
    /* Tree authorization remains necessary even with a previously writable
     * handle (e.g. after a configuration revocation). */
    fid=file_open(2);for (unsigned i=0;i<NS_TREES;i++) if (session.trees[i].id==tid) session.trees[i].write=0;
    file_close(fid,1700000100);check_file(path,1700000000);tree_close();ns_session_close(&session);
    puts("PASS review CLOSE: read-password/read-only trees and handles cannot change timestamps; data-write/append rights, sentinels, suppression, revocation and FID cleanup");
}
static uint32_t set_eof(uint16_t fid)
{
    uint8_t *p=request(0x32,15);le16(p,6);le16(p+2,8);le16(p+4,2);le16(p+18,6);le16(p+20,68);le16(p+22,8);le16(p+24,76);p[26]=1;le16(p+28,8);
    uint8_t param[6]={0},eof[8]={1};le16(param,fid);le16(param+2,0x104);payload("\0\0\0",3);payload(param,6);payload("\0\0",2);payload(eof,8);return dispatch();
}
static void test_append(const char *root,const char *which)
{
    char path[NS_PATH];init_files(root,path);stamp_file(path,1700000000);tree("PUBLIC",NULL);uint16_t fid=file_open(4);
    if (!strcmp(which,"append-core")) {
        uint16_t other=file_open(0x40000000u);
        session.locks[0]=(struct ns_lock){.used=1,.fid=other,.offset=8,.length=1};
        uint8_t *p=request(0x0b,5);le16(p,fid);le16(p+2,1);payload("\1\1\0!",4);assert(dispatch()==0xc0000054u);check_file(path,1700000000);
        file_close(other,0);
        p=request(0x0b,5);le16(p,fid);le16(p+2,1);payload("\1\1\0!",4);assert(!dispatch());
        char content[10]={0};FILE *f=fopen(path,"rb");assert(f && fread(content,1,sizeof(content),f)==9 && !fclose(f));assert(!strcmp(content,"original!"));
    } else if (!strcmp(which,"append-truncate")) {
        uint8_t *p=request(0x0b,5);le16(p,fid);le32(p+4,1);payload("\1\0\0",3);assert(dispatch()==0xc0000022u);check_file(path,1700000000);
    } else { assert(set_eof(fid)==0xc0000022u);check_file(path,1700000000); }
    file_close(fid,0);tree_close();ns_session_close(&session);
    puts("PASS authorization audit: append-only access cannot overwrite or truncate existing data through Core WRITE or TRANS2 EOF");
}
static void test_denied_mutations(const char *root)
{
    char path[NS_PATH];init_files(root,path);stamp_file(path,1700000000);
    const char *names[]={"READONLY","LOCKED","PUBLIC"};
    for (unsigned t=0;t<3;t++) {
        tree(names[t],t==1 ? "read" : NULL);uint16_t fid=file_open(0x80000000u);
        /* Full tree must still respect a read-only handle. */
        uint8_t *p=request(0x0b,5);le16(p,fid);le16(p+2,1);payload("\1\1\0!",4);assert(dispatch()==0xc0000022u);
        p=request(0x2f,12);p[0]=255;le16(p+4,fid);le16(p+20,1);le16(p+22,59);payload("!",1);assert(dispatch()==0xc0000022u);
        p=request(0x22,7);le16(p,fid);assert(dispatch()==0xc0000022u);assert(set_eof(fid)==0xc0000022u);
        p=request(0x32,15);le16(p,6);le16(p+2,1);le16(p+4,2);le16(p+18,6);le16(p+20,68);le16(p+22,1);le16(p+24,76);p[26]=1;le16(p+28,8);
        uint8_t disposition[6]={0};le16(disposition,fid);le16(disposition+2,0x102);payload("\0\0\0",3);payload(disposition,6);payload("\0\0\1",3);assert(dispatch()==0xc0000022u);
        p=request(0x32,15);le16(p,6);le16(p+2,40);le16(p+4,2);le16(p+18,6);le16(p+20,68);le16(p+22,40);le16(p+24,76);p[26]=1;le16(p+28,8);
        uint8_t param[6]={0},basic[40]={0};le16(param,fid);le16(param+2,0x101);le32(basic+32,1);payload("\0\0\0",3);payload(param,6);payload("\0\0",2);payload(basic,40);assert(dispatch()==0xc0000022u);
        file_close(fid,0);
        if (t<2) {
            const unsigned commands[]={0,1,6,7,9,3,0x0f};
            for (unsigned i=0;i<sizeof(commands)/sizeof(*commands);i++) {
                unsigned cmd=commands[i];request(cmd,cmd==9 ? 8 : cmd==3 || cmd==0x0f ? 3 : cmd==0 || cmd==1 ? 0 : 1);payload("\4authorization.txt",19);
                if (cmd==7) payload("\4other.txt",11);
                assert(dispatch()==0xc0000022u);
            }
            /* Path-based metadata uses the tree's permission, without an FID. */
            p=request(0x32,15);le16(p,24);le16(p+2,40);le16(p+4,2);le16(p+18,24);le16(p+20,68);le16(p+22,40);le16(p+24,92);p[26]=1;le16(p+28,6);
            uint8_t path_param[24]={1,1};memcpy(path_param+6,"authorization.txt",18);payload("\0\0\0",3);payload(path_param,24);payload(basic,40);assert(dispatch()==0xc0000022u);
            /* Both create families must check the tree before destructive IO. */
            p=request(0x2d,15);p[0]=255;le16(p+6,0x40);le16(p+16,0x12);payload("authorization.txt",18);assert(dispatch()==0xc0000022u);
            for (unsigned disp=0;disp<=5;disp++) if (disp!=1) {
                p=request(0xa2,24);p[0]=255;le32(p+15,2);le32(p+31,7);le32(p+35,disp);payload("authorization.txt",18);assert(dispatch()==0xc0000022u);
            }
        }
        check_file(path,1700000000);tree_close();
    }
    ns_session_close(&session);puts("PASS authorization audit: read tree/handle Core and AndX writes, metadata/EOF, creates, directories, rename/delete and attributes denied without file changes");
}
static uint32_t create_request(uint32_t access,unsigned sharing,unsigned disposition,unsigned options)
{
    uint8_t *p=request(0xa2,24);p[0]=255;le32(p+15,access);le32(p+31,sharing);le32(p+35,disposition);le32(p+39,options);
    payload("authorization.txt",18);return dispatch();
}
static uint32_t core_write(uint16_t fid,unsigned offset,unsigned count)
{
    uint8_t *p=request(0x0b,5);le16(p,fid);le16(p+2,count);le32(p+4,offset);
    uint8_t data[4]={1,0,0,'!'};le16(data+1,count);payload(data,3+count);return dispatch();
}
static uint32_t basic_info(uint16_t fid,uint32_t attributes)
{
    uint8_t *p=request(0x32,15);le16(p,6);le16(p+2,40);le16(p+4,2);le16(p+18,6);le16(p+20,68);le16(p+22,40);le16(p+24,76);p[26]=1;le16(p+28,8);
    uint8_t param[6]={0},basic[40]={0};le16(param,fid);le16(param+2,0x101);le32(basic+32,attributes);
    payload("\0\0\0",3);payload(param,6);payload("\0\0",2);payload(basic,40);return dispatch();
}
static void test_destructive_sharing(const char *root)
{
    char path[NS_PATH];init_files(root,path);stamp_file(path,1700000000);tree("PUBLIC",NULL);
    assert(!create_request(1,1,1,0));uint16_t reader=(uint16_t)get16(out+38);
    /* Metadata-only and zero-access requests still need the disposition's
     * implicit data-write (overwrite) or delete (supersede) access. */
    const unsigned dispositions[]={4,5,0};
    for (unsigned i=0;i<3;i++) for (unsigned access=0;access<=0x100;access+=0x100) {
        assert(create_request(access,7,dispositions[i],0)==0xc0000043u);check_file(path,1700000000);
    }
    struct ns_session *peer=calloc(1,sizeof(*peer));assert(peer);
    peer->handles[0]=*file_handle(reader);peer->handles[0].fd=dup(peer->handles[0].fd);assert(peer->handles[0].fd>=0);
    file_close(reader,0);struct ns_session *peers[]={peer};session.peers=peers;session.peer_count=1;
    for (unsigned i=0;i<3;i++) { assert(create_request(0x100,7,dispositions[i],0)==0xc0000043u);check_file(path,1700000000); }
    ns_session_close(peer);session.peers=NULL;session.peer_count=0;free(peer);
    assert(!create_request(1,1,1,0));reader=(uint16_t)get16(out+38);
    /* Rejected opens must not consume FIDs. A metadata-only nondestructive
     * open remains compatible with a reader denying data writes. */
    assert(!create_request(0x100,7,1,0));file_close((uint16_t)get16(out+38),0);
    file_handle(reader)->sharing=3;assert(create_request(0,7,0,0)==0xc0000043u);check_file(path,1700000000);
    file_close(reader,0);
    const char *shares[]={"READONLY","LOCKED"};
    for (unsigned t=0;t<2;t++) { tree_close();tree(shares[t],t ? "read" : NULL);
        for (unsigned i=0;i<3;i++) { assert(create_request(0,7,dispositions[i],0)==0xc0000022u);check_file(path,1700000000); }
    }
    tree_close();tree("PUBLIC",NULL);
    /* A successful destructive open retains the effective rights for later
     * reverse sharing checks, rather than forgetting them after truncation. */
    assert(!create_request(0x100,7,4,0));uint16_t writer=(uint16_t)get16(out+38);
    assert(create_request(1,1,1,0)==0xc0000043u);file_close(writer,0);
    tree_close();ns_session_close(&session);
    puts("PASS review destructive dispositions: implicit write/delete rights precede authorization and bidirectional sharing checks");
}
static void test_zero_range(const char *root)
{
    char path[NS_PATH];init_files(root,path);stamp_file(path,1700000000);tree("PUBLIC",NULL);
    uint16_t owner=file_open(2),other=file_open(2);
    session.locks[0]=(struct ns_lock){.used=1,.fid=owner,.offset=4,.length=4};
    assert(core_write(other,6,0)==0xc0000054u);check_file(path,1700000000);
    struct ns_handle *h=file_handle(other);
    struct ns_lock range={.offset=6,.length=0,.pid=7};
    assert(ns_lock_apply(&session,h,&range,0,1)==0xc0000055u);
    /* MS-FSA's inclusive last-byte formula: zero-length ranges overlap
     * only when they straddle a lock's interior, never at its boundaries. */
    for (unsigned at=0;at<=9;at++) assert(ns_lock_conflict(&session,h,at,0,1)==(at>4 && at<8));
    assert(ns_lock_conflict(&session,h,5,0,0));
    session.locks[0].offset=6;session.locks[0].length=0;
    assert(ns_lock_conflict(&session,h,5,2,1));
    assert(!ns_lock_conflict(&session,h,6,1,1) && !ns_lock_conflict(&session,h,5,1,1));
    assert(!ns_lock_conflict(&session,h,6,0,1) && !ns_lock_conflict(&session,h,0,0,1));
    session.locks[0].offset=0;assert(!ns_lock_conflict(&session,h,0,8,1));
    /* The last representable byte is valid; a range crossing it is not. */
    range.offset=UINT64_MAX;range.length=1;assert(!ns_lock_apply(&session,h,&range,0,1));
    assert(ns_lock_conflict(&session,file_handle(owner),UINT64_MAX,1,1));
    range.length=2;assert(ns_lock_apply(&session,h,&range,0,1)==0xc000000du);
    assert(ns_lock_conflict(&session,file_handle(owner),UINT64_MAX,2,1));
    file_close(owner,0);file_close(other,0);tree_close();ns_session_close(&session);
    puts("PASS review zero ranges: Core zero-byte truncation blocked inside a lock; inclusive endpoints and {0,0} exemption");
}
static void test_shared_owner(const char *root)
{
    char path[NS_PATH];init_files(root,path);stamp_file(path,1700000000);tree("PUBLIC",NULL);uint16_t fid=file_open(3);
    session.locks[0]=(struct ns_lock){.used=1,.shared=1,.fid=fid,.offset=0,.length=8};
    assert(core_write(fid,0,1)==0xc0000054u);check_file(path,1700000000);
    uint8_t *p=request(0x2f,12);p[0]=255;le16(p+4,fid);le16(p+20,1);le16(p+22,59);payload("!",1);assert(dispatch()==0xc0000054u);
    assert(set_eof(fid)==0xc0000054u);check_file(path,1700000000);
    p=request(0x0a,5);le16(p,fid);le16(p+2,1);assert(!dispatch());
    p=request(0x2e,10);p[0]=255;le16(p+4,fid);le16(p+10,1);assert(!dispatch());
    session.locks[0].shared=0;assert(!core_write(fid,0,1));
    file_close(fid,0);tree_close();ns_session_close(&session);
    puts("PASS review shared owner: own shared lock blocks Core/AndX writes and EOF, permits reads; own exclusive lock permits IO");
}
static void test_generic_basic(const char *root)
{
    char path[NS_PATH];init_files(root,path);tree("PUBLIC",NULL);
    const uint32_t accesses[]={0x10000000u,0x40000000u,0x100,0,1,2,4,0x80000000u};
    for (unsigned i=0;i<sizeof(accesses)/sizeof(*accesses);i++) {
        uint16_t fid=file_open(accesses[i]);assert(basic_info(fid,0x21)==(i<3 ? 0 : 0xc0000022u));
        struct ns_metadata m;assert(!ns_metadata_get(path,&m) && !!(m.attributes&1)==(i<3));
        if (i<3) assert(!basic_info(fid,0x20));file_close(fid,0);
    }
    tree_close();ns_session_close(&session);puts("PASS review generic rights: GENERIC_ALL/WRITE and WRITE_ATTRIBUTES set basic metadata; data/append/read/zero rights denied");
}
static void test_open_audit(const char *root,const char *which)
{
    char path[NS_PATH];init_files(root,path);stamp_file(path,1700000000);tree("PUBLIC",NULL);
    if (!strcmp(which,"audit-privilege")) {
        assert(create_request(0x01000000u,7,1,0)==0xc0000061u);check_file(path,1700000000);
        assert(create_request(0x04000000u,7,1,0)==0xc00000bbu);
        /* WRITE_DAC/WRITE_OWNER are mutations even though no security
         * descriptor command is implemented. A read tree cannot grant them. */
        tree_close();tree("READONLY",NULL);
        assert(create_request(0x40000u,7,1,0)==0xc0000022u);
        assert(create_request(0x80000u,7,1,0)==0xc0000022u);
    } else if (!strcmp(which,"audit-maximum")) {
        assert(!create_request(0x02000000u,7,1,0));uint16_t fid=(uint16_t)get16(out+38);
        assert(!core_write(fid,0,1) && !basic_info(fid,0x20));file_close(fid,0);
        tree_close();tree("READONLY",NULL);
        assert(!create_request(0x02000000u,7,1,0));fid=(uint16_t)get16(out+38);
        uint8_t *p=request(0x0a,5);le16(p,fid);le16(p+2,1);assert(!dispatch());
        assert(core_write(fid,0,1)==0xc0000022u && basic_info(fid,0x20)==0xc0000022u);file_close(fid,0);
        assert(create_request(0x02000002u,7,1,0)==0xc0000022u);
    } else if (!strcmp(which,"audit-metadata-sharing")) {
        uint16_t reader=file_open(1);
        assert(!create_request(0x100,0,1,0));uint16_t meta=(uint16_t)get16(out+38);
        uint16_t other=file_open(1);file_close(other,0);file_close(meta,0);file_close(reader,0);
        assert(!create_request(0x20000000u,0,1,0));uint16_t exec=(uint16_t)get16(out+38);
        assert(create_request(1,7,1,0)==0xc0000043u);file_close(exec,0);
    } else if (!strcmp(which,"audit-readonly-delete")) {
        assert(!chmod(path,0444));request(6,1);payload("\4authorization.txt",19);assert(dispatch()==0xc0000022u);check_file(path,1700000000);
        assert(!chmod(path,0644));request(6,1);payload("\4authorization.txt",19);assert(!dispatch());
    } else if (!strcmp(which,"audit-delete-on-close")) {
        assert(!chmod(path,0444));assert(create_request(0x10000,7,1,0x1000)==0xc0000121u);check_file(path,1700000000);
        assert(!chmod(path,0644));assert(!create_request(0x10000,7,1,0x1000));file_close((uint16_t)get16(out+38),0);
        assert(access(path,F_OK));
    } else if (!strcmp(which,"audit-share-root")) {
        char exported[NS_PATH];assert(snprintf(exported,sizeof(exported),"%s/exported",root)<NS_PATH);assert(!mkdir(exported,0755));
        assert(snprintf(config.shares[0].path,NS_PATH,"%s//",exported)<NS_PATH);
        request(1,0);payload("\4/",3);assert(dispatch()==0xc0000022u);
        struct stat st;assert(!stat(exported,&st) && S_ISDIR(st.st_mode));
        uint8_t *p=request(0xa2,24);p[0]=255;le32(p+15,0x10000);le32(p+31,7);le32(p+35,1);le32(p+39,0x1001);payload("/",2);assert(dispatch()==0xc0000022u);
        p=request(0xa2,24);p[0]=255;le32(p+15,0x10000);le32(p+31,7);le32(p+35,1);le32(p+39,1);payload("/",2);assert(!dispatch());uint16_t fid=(uint16_t)get16(out+38);
        p=request(0x32,15);le16(p,6);le16(p+2,1);le16(p+4,2);le16(p+18,6);le16(p+20,68);le16(p+22,1);le16(p+24,76);p[26]=1;le16(p+28,8);
        uint8_t param[6]={0};le16(param,fid);le16(param+2,0x102);payload("\0\0\0",3);payload(param,6);payload("\0\0\1",3);assert(dispatch()==0xc0000022u);
        file_close(fid,0);assert(!stat(exported,&st) && S_ISDIR(st.st_mode));
    } else {
        /* Invalid legacy modes must not silently map to an accepted open. */
        const unsigned modes[]={0x44,0x45,0x46,0x47,0x50,0x60,0x70};
        for (unsigned i=0;i<sizeof(modes)/sizeof(*modes);i++) {
            uint8_t *p=request(0x2d,15);p[0]=255;le16(p+6,modes[i]);le16(p+16,1);payload("authorization.txt",18);assert(dispatch()==0xc000000du);
            p=request(2,2);le16(p,modes[i]);payload("\4authorization.txt",19);assert(dispatch()==0xc000000du);
        }
        check_file(path,1700000000);
    }
    tree_close();ns_session_close(&session);printf("PASS %s: access/share authorization checked before effects\n",which);
}
static void test_dispatch_audit(const char *root)
{
    char path[NS_PATH];init_files(root,path);stamp_file(path,1700000000);tree("PUBLIC",NULL);
    const unsigned commands[]={0,1,2,3,4,5,6,7,8,9,0x0a,0x0b,0x0c,0x0d,0x0f,0x10,0x12,
        0x22,0x23,0x24,0x25,0x2b,0x2d,0x2e,0x2f,0x32,0x34,0x71,0x74,0x75,0x80,0xa2,0xc0,0xc1,0xc2};
    for (unsigned i=0;i<sizeof(commands)/sizeof(*commands);i++) {
        unsigned cmd=commands[i],words=cmd==0x25 ? 14 : cmd==0x32 ? 15 : 24;
        uint8_t *p=request(cmd,words);if (cmd!=0x25 && cmd!=0x32) p[0]=255;le16(in+28,uid+1);assert(dispatch()==0xc0000203u);
        if (cmd!=0x74 && cmd!=0x75 && cmd!=0x2b) {
            p=request(cmd,words);if (cmd!=0x25 && cmd!=0x32) p[0]=255;le16(in+24,0xffff);assert(dispatch()==0xc00000ccu);
        }
    }
    uint16_t fid=file_open(3),first=tid;tree("PUBLIC",NULL);assert(tid!=first);
    static const struct { unsigned cmd,words,offset; } ops[]={
        {4,3,0},{5,1,0},{0x0a,5,0},{0x0b,5,0},{0x0c,5,0},{0x0d,5,0},{0x12,4,0},
        {0x22,7,0},{0x23,1,0},{0x24,8,4},{0x2e,10,4},{0x2f,12,4},{0x34,1,0},{0xc1,1,0},{0xc2,1,0}};
    for (unsigned i=0;i<sizeof(ops)/sizeof(*ops);i++) {
        uint8_t *p=request(ops[i].cmd,ops[i].words);p[0]=255;le16(p+ops[i].offset,fid);assert(dispatch()==0xc0000008u);
    }
    assert(set_eof(fid)==0xc0000008u && basic_info(fid,0x20)==0xc0000008u);
    tree_close();tid=first;file_close(fid,0);tree_close();ns_session_close(&session);check_file(path,1700000000);
    puts("PASS dispatch audit: all 35 implemented commands reject foreign UIDs; tree-bound commands and FID operations reject wrong trees without effects");
}
/* Round 1219: real wire requests, each defect runs in an isolated process. */
static uint32_t nt_open_at(const char *name,uint32_t root,uint32_t access,unsigned disposition,unsigned options)
{
    uint8_t *p=request(0xa2,24);p[0]=255;le16(p+5,strlen(name));le32(p+11,root);le32(p+15,access);
    le32(p+31,7);le32(p+35,disposition);le32(p+39,options);payload(name,strlen(name)+1);return dispatch();
}
static uint32_t andx_write(uint16_t fid,unsigned offset,unsigned count,unsigned words)
{
    uint8_t *p=request(0x2f,words);p[0]=255;le16(p+4,fid);le32(p+6,offset);le16(p+20,count);le16(p+22,35+2*words);
    if (count) payload("!",1);return dispatch();
}
static uint32_t print_write(uint16_t fid)
{ uint8_t *p=request(0xc1,1);le16(p,fid);payload("\1\1\0!",4);return dispatch(); }
static uint32_t disposition(uint16_t fid,unsigned pending)
{
    uint8_t *p=request(0x32,15);le16(p,6);le16(p+2,1);le16(p+4,2);le16(p+18,6);le16(p+20,68);
    le16(p+22,1);le16(p+24,76);p[26]=1;le16(p+28,8);
    uint8_t param[6]={0},value=(uint8_t)pending;le16(param,fid);le16(param+2,0x102);
    payload("\0\0\0",3);payload(param,6);payload("\0\0",2);payload(&value,1);return dispatch();
}
static unsigned pending(uint16_t fid,int by_path)
{
    uint8_t *p=request(0x32,15);unsigned n=by_path ? 24 : 4;
    le16(p,n);le16(p+4,2);le16(p+6,64);le16(p+18,n);le16(p+20,68);p[26]=1;le16(p+28,by_path ? 5 : 7);
    uint8_t param[24]={0};le16(param,by_path ? 0x102 : fid);if (by_path) memcpy(param+6,"authorization.txt",18);else le16(param+2,0x102);
    payload("\0\0\0",3);payload(param,n);assert(!dispatch());return out[get16(out+47)+20];
}
static void test_root_fid(const char *root,const char *which)
{
    char path[NS_PATH],nested[NS_PATH],file[NS_PATH];init_files(root,path);stamp_file(path,1700000000);tree("PUBLIC",NULL);
    assert(snprintf(nested,sizeof(nested),"%s/nested",root)<NS_PATH && !mkdir(nested,0755));
    assert(snprintf(file,sizeof(file),"%s/nested/authorization.txt",root)<NS_PATH);
    FILE *f=fopen(file,"wb");assert(f && fwrite("nested",1,6,f)==6 && !fclose(f));
    assert(!nt_open_at("nested",0,0x10000,1,1));uint16_t dir=(uint16_t)get16(out+38);
    if (!strcmp(which,"root-relative")) {
        assert(!nt_open_at("authorization.txt",dir,2,4,0));uint16_t fid=(uint16_t)get16(out+38);
        struct stat st;assert(!stat(path,&st) && st.st_size==8);check_file(path,1700000000);assert(!stat(file,&st) && !st.st_size);file_close(fid,0);
        assert(!nt_open_at("new.txt",dir,2,2,0));file_close((uint16_t)get16(out+38),0);
        assert(!nt_open_at("subdir",dir,0,2,1));file_close((uint16_t)get16(out+38),0);
        assert(nt_open_at("../authorization.txt",dir,2,4,0));check_file(path,1700000000);
        assert(!nt_open_at("\\authorization.txt\\",dir,1,1,0));file_close((uint16_t)get16(out+38),0);
    } else {
        uint32_t id=dir;
        if (!strcmp(which,"root-invalid")) id=0xffff;
        else if (!strcmp(which,"root-high")) id|=0x10000u;
        else if (!strcmp(which,"root-type")) id=file_open(1);
        else if (!strcmp(which,"root-tree")) tree("PUBLIC",NULL);
        else if (!strcmp(which,"root-pending")) { assert(!unlink(file));assert(!disposition(dir,1)); }
        else if (!strcmp(which,"root-peer")) { struct ns_session *peer=calloc(1,sizeof(*peer));assert(peer);peer->handles[0]=*file_handle(dir);memset(file_handle(dir),0,sizeof(struct ns_handle));
            struct ns_session *peers[]={peer};session.peers=peers;session.peer_count=1;
            assert(nt_open_at("authorization.txt",dir,2,4,0)==0xc0000008u);check_file(path,1700000000);ns_session_close(peer);free(peer);session.peers=NULL;session.peer_count=0;ns_session_close(&session);return; }
        else assert(0);
        uint32_t status=nt_open_at("authorization.txt",id,2,4,0);
        assert(status==(!strcmp(which,"root-type") ? 0xc0000103u : !strcmp(which,"root-pending") ? 0xc0000056u : 0xc0000008u));
        check_file(path,1700000000);
    }
    ns_session_close(&session);printf("PASS %s: directory ownership/type and relative namespace precede effects\n",which);
}
static void test_printer_access(const char *root,const char *which)
{
    char path[NS_PATH];init_files(root,path);assert(!setenv("TMPDIR",root,1));config.printers=1;
    config.shares[3]=(struct ns_share){.present=1,.type=NS_PRINTER,.access=NS_FULL,.printer=5};strcpy(config.shares[3].name,"PRINT");tree("PRINT",NULL);
    assert(!cp_init(NULL));struct cp_config printers;assert(!cp_config_load(NULL,&printers));printers.printers[5]=printers.printers[0];strcpy(printers.printers[5].name,"Fifth printer");assert(!cp_config_save(NULL,&printers));
    if (!strcmp(which,"printer-append")) {
        assert(!nt_open_at("job",0,4,1,0));uint16_t fid=(uint16_t)get16(out+38);
        assert(!andx_write(fid,0,1,12) && !andx_write(fid,0,1,14));struct stat st;assert(!fstat(file_handle(fid)->fd,&st) && st.st_size==2);
    } else if (!strcmp(which,"printer-read-close")) {
        assert(!nt_open_at("job",0,1,1,0));uint16_t fid=(uint16_t)get16(out+38);file_close(fid,0);
        unsigned ids[CP_JOBS];assert(cp_job_ids(NULL,ids)==0);
    } else if (!strcmp(which,"printer-privilege")) assert(nt_open_at("job",0,0x01000000u,1,0)==0xc0000061u);
    else if (!strcmp(which,"printer-unknown")) assert(nt_open_at("job",0,0x04000000u,1,0)==0xc00000bbu);
    else if (!strcmp(which,"printer-root")) assert(nt_open_at("job",0xffff,2,1,0)==0xc0000008u);
    else {
        uint16_t fid;
        if (!strcmp(which,"printer-legacy")) {
            uint8_t *p=request(0x2d,15);p[0]=255;le16(p+6,0x40);le16(p+16,1);payload("job",4);assert(!dispatch());fid=(uint16_t)get16(out+37);
        } else { assert(!nt_open_at("job",0,1,1,0));fid=(uint16_t)get16(out+38); }
        assert(andx_write(fid,0,1,12)==0xc0000022u);struct stat st;assert(!fstat(file_handle(fid)->fd,&st) && !st.st_size);
        assert(print_write(fid)==0xc0000022u);assert(set_eof(fid)==0xc0000022u);
        ns_session_close(&session);
        /* Generic/maximum/append grants still permit real print data; the
         * selected printer index must never double as granted access. */
        const uint32_t rights[]={2,4,0x40000000u,0x10000000u,0x02000000u};
        for (unsigned i=0;i<sizeof(rights)/sizeof(*rights);i++) {
            init_files(root,path);tree("PUBLIC",NULL);config.printers=1;
            config.shares[3]=(struct ns_share){.present=1,.type=NS_PRINTER,.access=NS_FULL,.printer=5};strcpy(config.shares[3].name,"PRINT");tree("PRINT",NULL);
            assert(!nt_open_at("job",0,rights[i],1,0));fid=(uint16_t)get16(out+38);assert(!andx_write(fid,0,1,12));
            assert(!fstat(file_handle(fid)->fd,&st) && st.st_size==1);
            file_close(fid,0);unsigned ids[CP_JOBS];int count=cp_job_ids(NULL,ids);assert(count==(int)i+1);
            for (int j=0;j<count;j++) { struct cp_job job;assert(!cp_job_read(NULL,ids[j],&job) && job.printer==5 && job.bytes==1); }
            ns_session_close(&session);
        }
    }
    ns_session_close(&session);printf("PASS %s: printer access/privilege checked independently of printer selection\n",which);
}
static void test_delete_shared(const char *root,const char *which)
{
    char path[NS_PATH];init_files(root,path);tree("PUBLIC",NULL);
    int option=!strncmp(which,"delete-option",13),cross=strstr(which,"peer")!=NULL;
    uint16_t b=file_open(0x10000),third=0;
    if (!strcmp(which,"delete-closed-cancel")) third=file_open(0x10000);
    assert(!nt_open_at("authorization.txt",0,0x10000,1,option ? 0x1000 : 0));uint16_t a=(uint16_t)get16(out+38);struct ns_session *peer=NULL;struct ns_session *peers[1],*back[1]={&session};
    if (cross) {
        peer=calloc(1,sizeof(*peer));assert(peer);peer->uid=session.uid;peer->logged=session.logged;peer->negotiated=session.negotiated;memcpy(peer->trees,session.trees,sizeof(peer->trees));peer->handles[0]=*file_handle(a);memset(file_handle(a),0,sizeof(struct ns_handle));
        peers[0]=peer;session.peers=peers;session.peer_count=1;peer->peers=back;peer->peer_count=1;
    }
    if (option) {
        assert(!pending(a,0) && !pending(b,0));assert(!disposition(b,0));file_close(a,0);assert(pending(b,0));
        assert(!disposition(b,0));file_close(b,0);assert(!access(path,F_OK));
    } else {
        if (cross) { wire_session=peer;assert(!disposition(a,1));wire_session=&session; }
        else assert(!disposition(a,1));
        if (strstr(which,"query")) assert(pending(b,strstr(which,"path")!=NULL));
        else {
            if (third) file_close(a,0);
            assert(!disposition(b,0));assert(!pending(b,0));
            if (cross) ns_session_close(peer);else if (!third) file_close(a,0);
            file_close(b,0);if (third) file_close(third,0);assert(!access(path,F_OK));
        }
    }
    ns_session_close(&session);if (peer) { ns_session_close(peer);free(peer); }
    printf("PASS %s: pending disposition is shared and cancellable across existing opens\n",which);
}
static void test_print_disk(const char *root)
{
    char path[NS_PATH];init_files(root,path);stamp_file(path,1700000000);tree("PUBLIC",NULL);uint16_t fid=file_open(2);
    assert(print_write(fid)==0xc0000008u);check_file(path,1700000000);
    uint8_t *p=request(0xc2,1);le16(p,fid);assert(dispatch()==0xc0000008u);check_file(path,1700000000);ns_session_close(&session);
    puts("PASS print-disk: print write/close reject disk FIDs before effects");
}
static void test_zero_noop(const char *root,const char *which)
{
    char path[NS_PATH];init_files(root,path);stamp_file(path,1700000000);tree("PUBLIC",NULL);uint16_t owner=file_open(2),writer=file_open(2);
    session.locks[0]=(struct ns_lock){.used=1,.fid=owner,.offset=4,.length=8};
    if (!strcmp(which,"zero-andx")) {
        for (unsigned words=12;words<=14;words+=2) for (unsigned at=0;at<17;at++) { assert(!andx_write(writer,at,0,words));check_file(path,1700000000); }
        session.locks[0].shared=1;assert(!andx_write(owner,6,0,12));
        assert(andx_write(owner,6,1,12)==0xc0000054u);
        assert(!nt_open_at("authorization.txt",0,4,1,0));uint16_t append=(uint16_t)get16(out+38);assert(!andx_write(append,6,0,12));
        file_close(append,0);assert(andx_write(file_open(1),6,0,12)==0xc0000022u);
    } else {
        uint8_t *p=request(0x32,15);le16(p,6);le16(p+2,8);le16(p+4,2);le16(p+18,6);le16(p+20,68);le16(p+22,8);le16(p+24,76);p[26]=1;le16(p+28,8);
        uint8_t param[6]={0},eof[8]={8};le16(param,writer);le16(param+2,0x104);payload("\0\0\0",3);payload(param,6);payload("\0\0",2);payload(eof,8);assert(!dispatch());
    }
    check_file(path,1700000000);ns_session_close(&session);printf("PASS %s: no-op bypasses byte locks without changing data/mtime; real writes remain locked\n",which);
}
/* Round 1434: pending ancestors and operation-local timestamp suppression. */
static uint32_t basic_times(uint16_t fid,uint64_t accessed,uint64_t modified)
{
    uint8_t *p=request(0x32,15);le16(p,6);le16(p+2,40);le16(p+4,2);le16(p+18,6);le16(p+20,68);
    le16(p+22,40);le16(p+24,76);p[26]=1;le16(p+28,8);
    uint8_t param[6]={0},data[40]={0};le16(param,fid);le16(param+2,0x101);
    le32(data+8,(uint32_t)accessed);le32(data+12,(uint32_t)(accessed>>32));
    le32(data+16,(uint32_t)modified);le32(data+20,(uint32_t)(modified>>32));
    payload("\0\0\0",3);payload(param,6);payload("\0\0",2);payload(data,40);return dispatch();
}
static uint32_t eof_size(uint16_t fid,unsigned size)
{
    uint8_t *p=request(0x32,15);le16(p,6);le16(p+2,8);le16(p+4,2);le16(p+18,6);le16(p+20,68);
    le16(p+22,8);le16(p+24,76);p[26]=1;le16(p+28,8);
    uint8_t param[6]={0},data[8]={0};le16(param,fid);le16(param+2,0x104);le32(data,size);
    payload("\0\0\0",3);payload(param,6);payload("\0\0",2);payload(data,8);return dispatch();
}
static uint32_t path_info(const char *name,int set)
{
    unsigned n=6+(unsigned)strlen(name)+1;
    uint8_t *p=request(0x32,15);le16(p,n);le16(p+2,set ? 40 : 0);le16(p+4,2);le16(p+6,64);
    le16(p+18,n);le16(p+20,68);le16(p+22,set ? 40 : 0);le16(p+24,68+n);p[26]=1;le16(p+28,set ? 6 : 5);
    uint8_t param[NS_PATH+6]={0},data[40]={0};le16(param,0x101);strcpy((char *)param+6,name);le32(data+32,0x20);
    payload("\0\0\0",3);payload(param,n);if (set) payload(data,40);return dispatch();
}
static void test_pending_ancestor(const char *root,const char *which)
{
    char path[NS_PATH],nested[NS_PATH],child[NS_PATH];init_files(root,path);tree("PUBLIC",NULL);
    assert(snprintf(nested,sizeof(nested),"%s/nested",root)<NS_PATH && !mkdir(nested,0755));
    assert(snprintf(child,sizeof(child),"%s/nested/new.txt",root)<NS_PATH);
    assert(!nt_open_at("nested",0,0x10000,1,1));uint16_t dir=(uint16_t)get16(out+38);
    uint16_t relative=0;if (!strcmp(which,"ancestor-relative")) { assert(!nt_open_at("",0,1,1,1));relative=(uint16_t)get16(out+38); }
    assert(!disposition(dir,1));uint16_t original=tid;tree("LOCKED","full");
    struct ns_session *peer=NULL,*peers[1];
    if (!strcmp(which,"ancestor-peer")) {
        peer=calloc(1,sizeof(*peer));assert(peer);peer->handles[0]=*file_handle(dir);memset(file_handle(dir),0,sizeof(struct ns_handle));
        peers[0]=peer;session.peers=peers;session.peer_count=1;
    }
    const char *name="nested/new.txt";
    if (!strcmp(which,"ancestor-subshare")) { strcpy(config.shares[2].path,nested);name="new.txt"; }
    if (!strcmp(which,"ancestor-deep")) name="nested/missing/new.txt";
    uint32_t status;
    if (!strcmp(which,"ancestor-mkdir")) { request(0,0);payload("\4",1);payload(name,strlen(name)+1);status=dispatch(); }
    else if (!strcmp(which,"ancestor-core") || !strcmp(which,"ancestor-new")) {
        request(!strcmp(which,"ancestor-core") ? 3 : 0x0f,3);payload("\4",1);payload(name,strlen(name)+1);status=dispatch();
    } else if (!strcmp(which,"ancestor-andx")) {
        uint8_t *p=request(0x2d,15);p[0]=255;le16(p+6,0x42);le16(p+16,0x11);payload(name,strlen(name)+1);status=dispatch();
    } else if (!strcmp(which,"ancestor-rename")) {
        request(7,1);payload("\4authorization.txt\0\4",20);payload(name,strlen(name)+1);status=dispatch();
    } else if (!strcmp(which,"ancestor-query") || !strcmp(which,"ancestor-set")) status=path_info(name,!strcmp(which,"ancestor-set"));
    else if (!strcmp(which,"ancestor-core-query") || !strcmp(which,"ancestor-attributes") ||
             !strcmp(which,"ancestor-check") || !strcmp(which,"ancestor-delete") || !strcmp(which,"ancestor-rmdir")) {
        unsigned cmd=!strcmp(which,"ancestor-core-query") ? 8 : !strcmp(which,"ancestor-attributes") ? 9 :
                     !strcmp(which,"ancestor-check") ? 0x10 : !strcmp(which,"ancestor-delete") ? 6 : 1;
        uint8_t *p=request(cmd,cmd==9 ? 8 : cmd==6 ? 1 : 0);if (cmd==9) le16(p,0x20);
        payload("\4",1);payload(name,strlen(name)+1);status=dispatch();
    } else if (!strcmp(which,"ancestor-rename-source")) {
        request(7,1);payload("\4",1);payload(name,strlen(name)+1);payload("\4elsewhere.txt",15);status=dispatch();
    }
    else if (!strcmp(which,"ancestor-find")) {
        uint8_t *p=request(0x32,15);le16(p,21);le16(p+4,10);le16(p+6,1024);le16(p+18,21);le16(p+20,68);p[26]=1;le16(p+28,1);
        uint8_t param[21]={0};le16(param+2,10);le16(param+6,0x104);memcpy(param+12,"nested/*",9);
        payload("\0\0\0",3);payload(param,21);status=dispatch();
    } else {
        if (relative) tid=original;
        status=nt_open_at(name,relative,2,3,!strcmp(which,"ancestor-directory") ? 1 : 0);
    }
    assert(status==0xc0000056u);
    assert(access(child,F_OK) && !access(path,F_OK));
    /* A component boundary matters: a pending 'nested' must not block its
     * sibling 'nested-other'. Cancellation restores namespace access. */
    if (!peer) {
        tid=original;assert(!nt_open_at("nested-other",0,2,3,0));file_close((uint16_t)get16(out+38),0);
        assert(!disposition(dir,0));assert(!nt_open_at("nested/new.txt",0,2,3,0));file_close((uint16_t)get16(out+38),0);
    }
    ns_session_close(&session);if (peer) { ns_session_close(peer);free(peer); }
    printf("PASS %s: pending ancestors reject namespace requests before effects\n",which);
}
static void test_timestamp_peer(const char *root,const char *which)
{
    char path[NS_PATH];init_files(root,path);stamp_file(path,1700000000);tree("PUBLIC",NULL);
    uint16_t a=file_open(0xc0000100u),b=file_open(0x100);
    int atime=strstr(which,"atime")!=NULL;
    struct ns_metadata initial={.accessed=1700000000};assert(!ns_metadata_set(path,NS_META_ACCESSED,&initial));
    assert(!basic_times(a,atime ? UINT64_MAX : 0,atime ? 0 : UINT64_MAX));
    uint64_t newer=(1700000300ull+11644473600ull)*10000000ull;
    assert(!basic_times(b,atime ? newer : 0,atime ? 0 : newer));
    if (!strcmp(which,"stamp-eof-noop")) assert(!eof_size(a,8));
    else if (!strcmp(which,"stamp-eof") || !strcmp(which,"stamp-atime-eof")) assert(!eof_size(a,7));
    else if (!strcmp(which,"stamp-core-noop")) assert(!core_write(a,8,0));
    else if (!strcmp(which,"stamp-core-write") || !strcmp(which,"stamp-atime-core-write")) assert(!core_write(a,0,1));
    else if (!strcmp(which,"stamp-andx-write") || !strcmp(which,"stamp-atime-andx-write")) assert(!andx_write(a,0,1,12));
    else if (!strcmp(which,"stamp-close") || !strcmp(which,"stamp-atime-close")) file_close(a,atime ? 0 : 1700000500);
    else if (!strcmp(which,"stamp-tree-close")) tree_close();
    else if (!strcmp(which,"stamp-session-close")) ns_session_close(&session);
    else {
        int core=strstr(which,"core")!=NULL;uint8_t *p=request(core ? 0x0a : 0x2e,core ? 5 : 10);
        if (core) { le16(p,a);le16(p+2,1); }else { p[0]=255;le16(p+4,a);le16(p+10,1); }assert(!dispatch());
    }
    struct ns_metadata after;assert(!ns_metadata_get(path,&after));
    assert((atime ? after.accessed : after.modified)==1700000300);
    struct stat st;assert(!stat(path,&st) && st.st_size==(!strcmp(which,"stamp-eof") || !strcmp(which,"stamp-atime-eof") ? 7 : 8));
    ns_session_close(&session);assert(!ns_metadata_get(path,&after));
    assert((atime ? after.accessed : after.modified)==1700000300);
    printf("PASS %s: suppressed handle operations preserve another handle's latest timestamp\n",which);
}
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);assert(argc==3);
    if (!strncmp(argv[1],"ancestor-",9)) test_pending_ancestor(argv[2],argv[1]);
    else if (!strncmp(argv[1],"stamp-",6)) test_timestamp_peer(argv[2],argv[1]);
    else if (!strcmp(argv[1],"nbns")) test_nbns();
    else if (!strcmp(argv[1],"wack")) test_wack();
    else if (!strcmp(argv[1],"rap-comment")) test_rap_comment();
    else if (!strcmp(argv[1],"close")) test_close(argv[2]);
    else if (!strncmp(argv[1],"append-",7)) test_append(argv[2],argv[1]);
    else if (!strcmp(argv[1],"authorization")) test_denied_mutations(argv[2]);
    else if (!strcmp(argv[1],"destructive-sharing")) test_destructive_sharing(argv[2]);
    else if (!strcmp(argv[1],"zero-range")) test_zero_range(argv[2]);
    else if (!strcmp(argv[1],"shared-owner")) test_shared_owner(argv[2]);
    else if (!strcmp(argv[1],"generic-basic")) test_generic_basic(argv[2]);
    else if (!strcmp(argv[1],"audit-dispatch")) test_dispatch_audit(argv[2]);
    else if (!strncmp(argv[1],"root-",5)) test_root_fid(argv[2],argv[1]);
    else if (!strncmp(argv[1],"printer-",8)) test_printer_access(argv[2],argv[1]);
    else if (!strncmp(argv[1],"delete-",7)) test_delete_shared(argv[2],argv[1]);
    else if (!strcmp(argv[1],"print-disk")) test_print_disk(argv[2]);
    else if (!strcmp(argv[1],"zero-andx") || !strcmp(argv[1],"zero-eof")) test_zero_noop(argv[2],argv[1]);
    else if (!strncmp(argv[1],"audit-",6)) test_open_audit(argv[2],argv[1]);
    else assert(0);
    return 0;
}
