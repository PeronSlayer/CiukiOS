/* SPDX-License-Identifier: MIT; authored wire fixtures, no Samba dependency. */
#include "../../../apps/netshare/share.h"
#include "../../../apps/libprint/print.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
/* fx-sessionr2: every durable commit netshare issues goes through fsync();
 * this definition interposes the C library's for the count. Closes and
 * configuration saves issue none; only SMB_COM_FLUSH does. */
#include <sys/syscall.h>
static unsigned fsyncs;
int fsync(int fd) { fsyncs++; return (int)syscall(SYS_fsync, fd); }
static struct ns_config config;
static struct ns_browser browser;
static struct ns_session session;
static struct ns_session peer;
static uint8_t input[NS_PACKET],output[NS_PACKET];
static unsigned words,bytes;static uint16_t uid,tid;
static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0]|(unsigned)p[1]<<8); }
static uint32_t get32(const uint8_t *p) { return get16(p)|(uint32_t)get16(p+2)<<16; }
static void put16(uint8_t *p,unsigned v) { p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8); }
static void put32(uint8_t *p,uint32_t v) { put16(p,v);put16(p+2,v>>16); }
static uint8_t *begin(unsigned cmd,unsigned wc)
{
    memset(input,0,sizeof(input));memcpy(input,"\xffSMB",4);input[4]=(uint8_t)cmd;input[9]=0x18;put16(input+10,0x4001);put16(input+24,tid);put16(input+28,uid);put16(input+30,0x1234);input[32]=(uint8_t)wc;words=wc;bytes=0;return input+33;
}
static void data(const void *p,size_t n) { assert(35+words*2+bytes+n<=NS_PACKET);memcpy(input+35+words*2+bytes,p,n);bytes+=(unsigned)n; }
static uint32_t run(void)
{
    put16(input+33+2*words,bytes);int n=ns_dispatch(&config,&browser,&session,input,35+2*words+bytes,output,sizeof(output));
    assert(n>=35 && n<=NS_PACKET);assert(get16(output+30)==0x1234 && (output[9]&0x80));return get32(output+5);
}
static void connect_share(const char *name,const char *password,int expected)
{
    uint8_t *p=begin(0x75,4);p[0]=255;uint8_t response[24],hash[16];
    if (password) { assert(!ns_lm_hash(password,hash));ns_lm_response(hash,session.challenge,response);put16(p+6,24);data(response,24); }
    else { uint8_t zero=0;put16(p+6,1);data(&zero,1); }
    char unc[128];snprintf(unc,sizeof(unc),"\\\\CIUKIOS\\%s",name);data(unc,strlen(unc)+1);data("?????",6);
    uint32_t status=run();assert(!!status==!!expected);if (!status) tid=get16(output+24);
}
static uint16_t open_file(const char *name,unsigned disposition,uint32_t access)
{
    uint8_t *p=begin(0xa2,24);p[0]=255;put16(p+5,(unsigned)strlen(name));put32(p+15,access);put32(p+31,7);put32(p+35,disposition);data(name,strlen(name)+1);assert(!run());return get16(output+38);
}
static void close_file(uint16_t id)
{ uint8_t *p=begin(4,3);put16(p,id);assert(!run()); }
static void set_file(uint16_t id,unsigned level,const uint8_t *body,unsigned n)
{
    uint8_t *p=begin(0x32,15);put16(p,6);put16(p+2,n);put16(p+4,2);put16(p+18,6);put16(p+20,68);put16(p+22,n);put16(p+24,76);p[26]=1;put16(p+28,8);
    uint8_t param[6]={0};put16(param,id);put16(param+2,level);data("\0\0\0",3);data(param,6);data("\0\0",2);data(body,n);assert(!run());
}
static void test_files(void)
{
    connect_share("PUBLIC",NULL,0);uint16_t disk=tid;
    uint16_t h=open_file("Long filename.txt",3,0xc0000000);
    uint8_t *p=begin(0x2f,12);p[0]=255;put16(p+4,h);put16(p+20,5);put16(p+22,59);data("hello",5);assert(!run() && get16(output+37)==5);
    p=begin(0x2e,10);p[0]=255;put16(p+4,h);put16(p+10,100);assert(!run());assert(get16(output+43)==5 && !memcmp(output+get16(output+45),"hello",5));
    p=begin(0x2e,10);p[0]=255;put16(p+4,h+100);assert(run());
    uint8_t basic[40]={0};uint64_t filetime=(1791700000ull+11644473600ull)*10000000ull;put32(basic+16,(uint32_t)filetime);put32(basic+20,(uint32_t)(filetime>>32));put32(basic+32,0x21);set_file(h,0x101,basic,sizeof(basic));
    struct ns_metadata meta;char native[NS_PATH];snprintf(native,sizeof(native),"%s/Long filename.txt",config.shares[0].path);assert(!ns_metadata_get(native,&meta) && meta.modified==1791700000 && (meta.attributes&1));
    memset(basic,0,40);put32(basic+32,0x20);set_file(h,0x101,basic,sizeof(basic));
    const uint8_t eof[8]={3};set_file(h,0x104,eof,8);struct stat st;assert(!stat(native,&st) && st.st_size==3);
    /* fx-peerqual: SMB_QUERY_FILE_ALL_INFO, _NAME_INFO and _EA_INFO through an
     * open FID (MS-CIFS 2.2.8.3.5/.6/.8); Samba's smbclient asks ALL_INFO
     * after every open and stopped with STATUS_NOT_SUPPORTED. */
    static const unsigned levels[]={0x107,0x104,0x103};static const size_t sizes[]={72+18,4+18,4};
    for (unsigned i=0;i<3;i++) {
        p=begin(0x32,15);put16(p,4);put16(p+4,2);put16(p+6,1024);put16(p+18,4);put16(p+20,68);p[26]=1;put16(p+28,7);
        uint8_t query[4];put16(query,h);put16(query+2,levels[i]);data("\0\0\0",3);data(query,4);assert(!run());
        unsigned doff=get16(output+47),dn=get16(output+45);assert(dn==sizes[i]);
        if (levels[i]==0x107) { assert(get32(output+doff+32)==0x20 && get32(output+doff+48)==3 && !get32(output+doff+52) && !output[doff+61] && !get32(output+doff+64));
            assert(get32(output+doff+68)==18 && !memcmp(output+doff+72,"\\Long filename.txt",18)); }
        else if (levels[i]==0x104) assert(get32(output+doff)==18 && !memcmp(output+doff+4,"\\Long filename.txt",18));
        else assert(!get32(output+doff));
    }
    session.serial=(uint16_t)(uid-1);uint16_t wrap=open_file("serial.txt",3,0xc0000000);assert(wrap!=uid && wrap!=tid && wrap!=h);close_file(wrap);
    p=begin(6,1);data("\4serial.txt",12);assert(!run());
    /* fx-sessionr2: an explicit SMB_COM_FLUSH commits once; the close after
     * the write commits nothing (write-behind, Samba "sync always = no"). */
    unsigned synced=fsyncs;
    p=begin(5,1);put16(p,h);assert(!run() && fsyncs==synced+1);
    close_file(h);assert(fsyncs==synced+1);
    puts("PASS fx-sessionr2 write-behind: SMB close issues no durable commit, SMB_COM_FLUSH issues one");
    /* Cross-connection sharing modes must account for both read and write
     * access of a GENERIC_READ|GENERIC_WRITE open. */
    peer.handles[0]=(struct ns_handle){.id=1,.tree=1,.fd=open(native,O_RDWR),.access=0xc0000000,.sharing=7};assert(peer.handles[0].fd>=0);strcpy(peer.handles[0].path,native);
    struct ns_session *peers[]={&peer};session.peers=peers;session.peer_count=1;
    p=begin(0xa2,24);p[0]=255;put32(p+15,0x40000000);put32(p+31,2);put32(p+35,1);data("Long filename.txt",18);assert(run()==0xc0000043);
    p=begin(6,1);data("\4Long filename.txt",19);assert(run()==0xc0000043);
    ns_session_close(&peer);session.peers=NULL;session.peer_count=0;
    p=begin(0xa2,24);p[0]=255;put32(p+15,0xc0000000);put32(p+31,7);put32(p+35,3);put32(p+39,1);data("ntfolder",9);assert(!run() && output[100]);close_file(get16(output+38));
    p=begin(1,0);data("\4ntfolder",10);assert(!run());
    p=begin(0,0);data("\4folder",8);assert(!run());
    p=begin(0xa2,24);p[0]=255;put32(p+15,0x80000000);put32(p+31,7);put32(p+35,1);data("../escape",10);assert(run());
    p=begin(0xa2,24);p[0]=255;put32(p+15,0xc0000000);put32(p+31,7);put32(p+35,3);data("Long filename.txt:secret",25);assert(run());
    p=begin(0x32,15);put16(p,14);put16(p+4,10);put16(p+6,4000);put16(p+18,14);put16(p+20,68);p[26]=1;put16(p+28,1);
    uint8_t parameters[14]={0};put16(parameters,0x10);put16(parameters+2,100);put16(parameters+4,3);put16(parameters+6,0x104);parameters[12]='*';
    data("\0\0\0",3);data(parameters,14);assert(!run());
    unsigned po=get16(output+41),count=get16(output+33+6),doff=get16(output+47);(void)count;
    assert(get16(output+po+2)==2);assert(output[doff+94]=='L' || output[doff+94]=='f');
    connect_share("READONLY",NULL,0);
    h=open_file("Long filename.txt",1,0x80000000);close_file(h);
    p=begin(0xa2,24);p[0]=255;put32(p+15,0xc0000000);put32(p+31,7);put32(p+35,5);data("Long filename.txt",18);assert(run()==0xc0000022);
    tid=disk;h=open_file("Long filename.txt",1,0x80000000);close_file(h);
    p=begin(7,1);data("\4Long filename.txt",19);data("\4renamed.txt",13);assert(!run());
    p=begin(6,1);data("\4renamed.txt",13);assert(!run());
    p=begin(1,0);data("\4folder",8);assert(!run());
    connect_share("LOCKED","wrong",1);connect_share("LOCKED","read",0);
    p=begin(0,0);data("\4no",4);assert(run()==0xc0000022);
    connect_share("LOCKED","full",0);p=begin(0,0);data("\4yes",5);assert(!run());p=begin(1,0);data("\4yes",5);assert(!run());
    puts("PASS SMB: negotiate/session/tree, NT create, read/write/truncate, timestamps/attributes, long names, directory enumeration, rename/delete, share passwords and read-only enforcement");
}
static void rap(unsigned api,const char *desc,const char *format,const void *args,size_t an,const void *body,size_t dn)
{
    uint8_t param[256]={0};put16(param,api);size_t pn=2;
    size_t n=strlen(desc)+1;memcpy(param+pn,desc,n);pn+=n;n=strlen(format)+1;memcpy(param+pn,format,n);pn+=n;
    assert(pn+an<sizeof(param));memcpy(param+pn,args,an);pn+=an;
    uint8_t *p=begin(0x25,14);put16(p,(unsigned)pn);put16(p+2,(unsigned)dn);put16(p+4,8);put16(p+6,8192);put16(p+18,(unsigned)pn);put16(p+20,76);put16(p+22,(unsigned)dn);put16(p+24,76+(unsigned)pn);
    data("\\PIPE\\LANMAN",13);data(param,pn);if (dn) data(body,dn);assert(!run());
}
static void test_rap(void)
{
    connect_share("IPC$",NULL,0);uint8_t *p=begin(0x25,14);
    uint8_t param[64]={0};put16(param,0);memcpy(param+2,"WrLeh\0B13BWz\0",13);put16(param+15,1);put16(param+17,4096);
    unsigned pn=19,offset=63+13; /* byte area begins at 63, pipe string is 13 */
    put16(p,pn);put16(p+4,8);put16(p+6,4096);put16(p+18,pn);put16(p+20,offset);
    data("\\PIPE\\LANMAN",13);data(param,pn);assert(!run());unsigned po=get16(output+41),doff=get16(output+47);
    assert(get16(output+po)==0 && get16(output+po+4)==3);assert(!strcmp((const char *)output+doff,"PUBLIC"));
    /* fx-peerqual: with SMB_FLAGS2_UNICODE the transaction Name is UTF-16LE,
     * aligned to an even offset from the SMB header (MS-CIFS 2.2.4.33.1), as
     * Samba's smbclient -L sends it. The server once read it as OEM text and
     * answered STATUS_NOT_SUPPORTED. */
    static const char lanman[]="\\PIPE\\LANMAN";uint8_t wide[2*sizeof(lanman)+1]={0};
    for (unsigned i=0;i<sizeof(lanman);i++) wide[1+2*i]=(uint8_t)lanman[i]; /* one pad byte: the byte area starts at 63 */
    p=begin(0x25,14);put16(input+10,0xc001);put16(p,pn);put16(p+4,8);put16(p+6,4096);put16(p+18,pn);put16(p+20,63+(unsigned)sizeof(wide));
    data(wide,sizeof(wide));data(param,pn);assert(!run());po=get16(output+41);doff=get16(output+47);
    assert(get16(output+po)==0 && get16(output+po+4)==3);assert(!strcmp((const char *)output+doff,"PUBLIC"));
    p=begin(0x25,14);put16(p,pn);put16(p+4,8);put16(p+6,4096);put16(p+18,pn);put16(p+20,63+(unsigned)sizeof(wide));
    data(wide,sizeof(wide));data(param,pn);assert(run()==0xc00000bb); /* the same bytes without the flag are not \PIPE\LANMAN */
    browser.peers[0]=(struct ns_peer){.name="HOST",.comment="Shared files",.types=3,.expires=999999999};
    browser.peers[1]=(struct ns_peer){.name="FOREIGN",.comment="Other group",.group="RETRO",.types=3,.expires=999999999};strcpy(browser.selected,"RETRO");
    memset(param,0,sizeof(param));put16(param,104);memcpy(param+2,"WrLehDz\0B16BBDz\0",16);put16(param+18,1);put16(param+20,4096);put32(param+22,0xffffffff);strcpy((char *)param+26,"WORKGROUP");pn=36;
    p=begin(0x25,14);put16(p,pn);put16(p+4,8);put16(p+6,4096);put16(p+18,pn);put16(p+20,76);data("\\PIPE\\LANMAN",13);data(param,pn);assert(!run());
    po=get16(output+41);doff=get16(output+47);assert(get16(output+po+4)==1 && !strcmp((const char *)output+doff,"HOST") && get32(output+doff+18)==3);
    uint8_t query[16]="LOCKED";put16(query+7,2);put16(query+9,4096);rap(1,"zWrLh","B13BWzWWWzB9B",query,11,NULL,0);po=get16(output+41);doff=get16(output+47);assert(!get16(output+po) && !strcmp((const char *)output+doff,"LOCKED"));for (unsigned i=30;i<39;i++) assert(!output[doff+i]);
    uint8_t info[4]={1,0,0,16};rap(13,"WrLh","B16BBDz",info,4,NULL,0);assert(!get16(output+get16(output+41)));
    puts("PASS RAP: IPC$ NetShareEnum/NetServerEnum2 level 1, hidden shares excluded, workgroup/type filtering, descriptors and transaction bounds");
}
static void test_unicode_and_chain(void)
{
    uint8_t challenge[8]={1,2,3,4,5,6,7,8};ns_session_close(&session);ns_session_init(&session,challenge);uid=tid=0;
    begin(0x72,0);put16(input+10,0xc001);data("\2NT LM 0.12",12);assert(!run());
    assert(get16(output+67)==8+20 && output[77]=='W' && !output[78]);
    uint8_t *p=begin(0x73,13);put16(input+10,0xc001);p[0]=0x75;put16(p+2,64);put16(input+59,0);
    input[64]=4;input[65]=255;put16(input+71,1);input[75]=0;
    const char *unc="\\\\CIUKIOS\\PUBLIC";size_t at=76;for (size_t i=0;i<=strlen(unc);i++) { input[at++]=(uint8_t)unc[i];input[at++]=0; }memcpy(input+at,"?????",6);at+=6;put16(input+73,(unsigned)(at-75));
    int n=ns_dispatch(&config,&browser,&session,input,at,output,sizeof(output));assert(n>35 && !get32(output+5));assert(output[33]==0x75 && get16(output+35)>32);uid=get16(output+28);tid=get16(output+24);
    p=begin(0xa2,24);put16(input+10,0xc001);p[0]=255;put16(p+5,16);put32(p+15,0xc0000000);put32(p+31,7);put32(p+35,3);
    const uint8_t name[]={0,'C',0,'a',0,'f',0,0xe9,0,'.',0,'t',0,'x',0,'t',0,0,0};data(name,sizeof(name));assert(!run());close_file(get16(output+38));
    puts("PASS SMB Unicode and AndX: negotiated UTF-16 domain, chained session/tree setup and accented long file name");
}

static void test_round2(const char *root)
{
    connect_share("PUBLIC",NULL,0);
    uint16_t h=open_file("locks.txt",3,0xc0010000u),other=open_file("locks.txt",1,0xc0010000u);
    uint8_t *p=begin(0x24,8);p[0]=255;put16(p+4,h);put16(p+14,1);
    uint8_t range[10]={0};put16(range,7);put32(range+2,1);put32(range+6,3);data(range,10);assert(!run());
    p=begin(0x2f,12);p[0]=255;put16(p+4,other);put16(p+20,5);put16(p+22,59);data("hello",5);assert(run()==0xc0000054u);
    /* Failed multi-range request does not acquire its preceding free range. */
    p=begin(0x24,8);p[0]=255;put16(p+4,other);put16(p+14,2);put32(range+2,20);data(range,10);put32(range+2,2);data(range,10);assert(run()==0xc0000055u);
    unsigned held=0;for (unsigned i=0;i<NS_LOCKS;i++) held+=session.locks[i].used;assert(held==1);
    p=begin(0x24,8);p[0]=255;put16(p+4,h);put16(p+12,1);put16(range,8);put32(range+2,1);data(range,10);assert(run()==0xc000007eu);
    p=begin(0x24,8);p[0]=255;put16(p+4,h);put16(p+12,1);put16(range,7);data(range,10);assert(!run());
    uint8_t basic[40]={0};memset(basic+16,255,8);set_file(h,0x101,basic,40);
    struct ns_metadata before,after;char file[NS_PATH];snprintf(file,sizeof(file),"%s/locks.txt",config.shares[0].path);assert(!ns_metadata_get(file,&before));
    peer.handles[0]=(struct ns_handle){.id=77,.tree=1,.fd=open(file,O_RDONLY)};assert(peer.handles[0].fd>=0);strcpy(peer.handles[0].path,file);
    peer.locks[0]=(struct ns_lock){.offset=0,.length=5,.pid=9,.fid=77,.shared=1,.used=1};struct ns_session *lock_peers[]={&peer};session.peers=lock_peers;session.peer_count=1;
    p=begin(0x24,8);p[0]=255;put16(p+4,h);put32(p+8,1000);put16(p+14,1);put16(range,7);put32(range+2,1);data(range,10);put16(input+33+2*words,bytes);
    assert(ns_dispatch(&config,&browser,&session,input,35+2*words+bytes,output,sizeof(output))==-2 && session.lock_deadline);
    session.lock_deadline=1;assert(run()==0xc0000055u && !session.lock_deadline);
    p=begin(0x2f,12);p[0]=255;put16(p+4,h);put16(p+20,5);put16(p+22,59);data("hello",5);assert(run()==0xc0000054u);
    p=begin(0x2e,10);p[0]=255;put16(p+4,h);put16(p+10,5);assert(!run());
    ns_session_close(&peer);session.peers=NULL;session.peer_count=0;assert(!peer.locks[0].used);

    p=begin(0x2f,12);p[0]=255;put16(p+4,h);put16(p+20,5);put16(p+22,59);data("hello",5);assert(!run());assert(!ns_metadata_get(file,&after) && before.modified==after.modified);
    /* TRANSACTION2: parameters/data may arrive separately and out of order. */
    uint8_t param[6]={0};put16(param,h);put16(param+2,0x104);uint8_t eof[8]={2};
    p=begin(0x32,15);put16(p,6);put16(p+2,8);put16(p+4,2);put16(p+18,3);put16(p+20,68);p[26]=1;put16(p+28,8);data("\0\0\0",3);data(param,3);assert(!run() && output[32]==0);
    struct stat st;assert(!stat(file,&st) && st.st_size==5);
    p=begin(0x33,9);put16(p,6);put16(p+2,8);put16(p+4,3);put16(p+6,53);put16(p+8,3);put16(p+10,4);put16(p+12,56);put16(p+14,4);data(param+3,3);data(eof+4,4);put16(input+33+2*words,bytes);
    assert(!ns_dispatch(&config,&browser,&session,input,35+2*words+bytes,output,sizeof(output)));
    assert(!stat(file,&st) && st.st_size==5);
    p=begin(0x33,9);put16(p,6);put16(p+2,8);put16(p+10,4);put16(p+12,53);data(eof,4);assert(!run() && output[4]==0x32);assert(!stat(file,&st) && st.st_size==2);
    /* Disposition is delayed until the final connection-owned open closes. */
    const uint8_t yes=1;set_file(h,0x102,&yes,1);
    p=begin(0xa2,24);p[0]=255;put32(p+15,0x80000000u);put32(p+31,7);put32(p+35,1);data("locks.txt",10);assert(run()==0xc0000056u);
    close_file(h);assert(!stat(file,&st));close_file(other);assert(stat(file,&st) && errno==ENOENT);
    char path[NS_PATH];snprintf(path,sizeof(path),"%s/config",root);FILE *f=fopen(path,"rb");assert(f);struct ns_config *disk=malloc(sizeof(*disk));assert(disk && fread(disk,1,sizeof(*disk),f)==sizeof(*disk));fclose(f);
    const uint8_t zero[16]={0};assert(!memcmp(disk->shares[2].read_hash,zero,16) && !memcmp(disk->shares[2].full_hash,zero,16));assert(disk->owner==(uint32_t)getuid());
    struct ns_config *loaded=malloc(sizeof(*loaded));assert(loaded && !ns_load(path,loaded) && !memcmp(loaded->shares[2].full_hash,config.shares[2].full_hash,16));
    disk->owner++;f=fopen(path,"wb");assert(f && fwrite(disk,1,sizeof(*disk),f)==sizeof(*disk));fclose(f);assert(ns_load(path,loaded) && errno==EACCES);disk->owner--;
    f=fopen(path,"wb");assert(f && fwrite(disk,1,sizeof(*disk),f)==sizeof(*disk));fclose(f);free(disk);free(loaded);
    puts("PASS round 2: atomic PID/FID byte locks, IO conflicts, unlock ownership, FILETIME suppression, fragmented/out-of-order TRANS2, final-close deletion, per-user hashed PWL and fail-closed owner binding");
}

static void test_legacy(void)
{
    uint8_t challenge[8]={8,7,6,5,4,3,2,1};ns_session_close(&session);ns_session_init(&session,challenge);uid=tid=0;
    begin(0x72,0);data("\2LANMAN2.1",11);assert(!run() && output[32]==13 && session.negotiated==2 && get16(output+35)==2 && get16(output+55)==8);
    uint8_t *p=begin(0x73,10);p[0]=255;assert(!run());uid=get16(output+28);connect_share("PUBLIC",NULL,0);
    p=begin(3,3);put16(p,0x20);data("\4legacy.txt",12);assert(!run());uint16_t h=get16(output+33);
    p=begin(0x0b,5);put16(p,h);put16(p+2,5);data("\1\5\0hello",8);assert(!run() && get16(output+33)==5);
    p=begin(0x0a,5);put16(p,h);put16(p+2,5);assert(!run() && get16(output+33)==5 && !memcmp(output+48,"hello",5));
    p=begin(0x23,1);put16(p,h);assert(!run() && output[32]==11 && get32(output+45)==5);
    p=begin(0x12,4);put16(p,h);put16(p+2,2);assert(!run() && get32(output+33)==5);
    close_file(h);p=begin(2,2);put16(p,0x40);data("\4legacy.txt",12);assert(!run() && output[32]==7);close_file(get16(output+33));
    p=begin(0x80,0);assert(!run() && output[32]==5 && get16(output+37)==512);
    p=begin(6,1);data("\4legacy.txt",12);assert(!run());p=begin(2,2);data("\4legacy.txt",12);assert(run()==(2u<<16|1u) && !(get16(output+10)&0x4000));
    puts("PASS legacy SMB: LANMAN2.1 negotiation/session, Core create/open/read/write/seek/query metadata/disk, DOS error encoding and long-name NT fallback");
}
static void test_print(const char *root)
{
    assert(!cp_init(NULL));struct cp_config c;assert(!cp_config_load(NULL,&c));char target[NS_PATH];snprintf(target,sizeof(target),"%s/print.out",root);strcpy(c.printers[0].port,target);assert(!cp_config_save(NULL,&c));
    config.printers=1;struct ns_share *s=&config.shares[4];*s=(struct ns_share){.present=1,.type=NS_PRINTER,.access=NS_FULL};strcpy(s->name,"PRINT");strcpy(s->path,"/");
    connect_share("PRINT",NULL,0);
    uint8_t *p=begin(0x32,15);put16(p,8);put16(p+4,2);put16(p+6,256);put16(p+18,8);put16(p+20,68);p[26]=1;put16(p+28,5);uint8_t query[8]={1,1,0,0,0,0,'/',0};data("\0\0\0",3);data(query,8);assert(run()==0xc0000022);
    p=begin(0xc0,2);data("\4job",5);assert(!run());unsigned h=get16(output+33);
    p=begin(0xc1,1);put16(p,h);data("\1\5\0hello",8);assert(!run());
    p=begin(0xc2,1);put16(p,h);assert(!run());unsigned ids[CP_JOBS];assert(cp_job_ids(NULL,ids)==1);struct cp_job job;assert(!cp_job_read(NULL,ids[0],&job) && job.bytes==5);
    connect_share("IPC$",NULL,0);uint8_t args[16]={2,0,0,32};
    rap(69,"WrLeh","B13BWWWzzzzzWN",args,4,NULL,0);
    unsigned po=get16(output+41),doff=get16(output+47);assert(!get16(output+po) && get16(output+po+4)==1 && !strcmp((const char *)output+doff,"PRINT") && get16(output+doff+42)==1 && get16(output+doff+44)==ids[0] && get32(output+doff+110)==5);
    put16(args,ids[0]);rap(82,"W","",args,2,NULL,0);po=get16(output+41);assert(!get16(output+po));assert(cp_service_step(NULL)>=0 && !cp_job_read(NULL,ids[0],&job) && job.state==CP_PAUSED);
    rap(83,"W","",args,2,NULL,0);assert(!get16(output+get16(output+41)));
    put16(args+2,1);put16(args+4,14);put16(args+6,11);rap(147,"WWsTP","WB21BB16B10zWWzDDz",args,8,"Renamed print",14);assert(!get16(output+get16(output+41)));assert(!cp_job_read(NULL,ids[0],&job) && !strcmp(job.title,"Renamed print"));
    put16(args+2,3);put16(args+4,8192);rap(77,"WWrLh","WWzWWDDzzzzzzzzzzlz",args,6,NULL,0);po=get16(output+41);doff=get16(output+47);assert(!get16(output+po) && get16(output+doff)==ids[0] && get32(output+doff+16)==5);
    for (unsigned i=0;i<NS_TREES;i++) if (session.trees[i].share==4) session.trees[i].write=0;
    const unsigned job_controls[]={81,82,83};
    for (unsigned i=0;i<3;i++) { rap(job_controls[i],"W","",args,2,NULL,0);assert(get16(output+get16(output+41))==5); }
    const char denied_title[]="Denied title";put16(args+2,1);put16(args+4,sizeof(denied_title));put16(args+6,11);
    rap(147,"WWsTP","WB21BB16B10zWWzDDz",args,8,denied_title,sizeof(denied_title));assert(get16(output+get16(output+41))==5);
    const unsigned queue_controls[]={74,75,103};
    for (unsigned i=0;i<3;i++) { rap(queue_controls[i],"z","","PRINT",6,NULL,0);assert(get16(output+get16(output+41))==5); }
    assert(!cp_job_read(NULL,ids[0],&job) && !strcmp(job.title,"Renamed print"));
    for (unsigned i=0;i<NS_TREES;i++) if (session.trees[i].share==4) { session.trees[i].write=1;tid=session.trees[i].id; }
    p=begin(0xc0,2);data("\4aborted",9);assert(!run());ns_session_close(&session);assert(cp_job_ids(NULL,ids)==1);
    puts("PASS printing: raw spool close/cancel, RAP queue+job enumeration, pause/resume, persisted title and share-authenticated control refusals");
}
static void test_names(void)
{
    uint8_t name[34],packet[512],reply[512];char decoded[17];assert(ns_nb_name(name,"ciuki",0x20)==34);assert(!ns_nb_decode(name,34,decoded) && !memcmp(decoded,"CIUKI          \x20",16));
    uint32_t ip=0x0100007f;size_t n=ns_nb_register(&config,ip,0x20,123,packet);assert(n==68);
    packet[2]=1;packet[3]=0x10;packet[10]=0;packet[11]=0;n=50;
    int got=ns_nb_reply(&config,ip,0,packet,n,reply,sizeof(reply));assert(got==62 && reply[0]==0 && reply[1]==123 && !memcmp(reply+58,&ip,4));
    for (size_t i=0;i<50;i++) assert(!ns_nb_reply(&config,ip,0,packet,i,reply,sizeof(reply)));
    n=ns_announce(&config,ip,12,packet,sizeof(packet),0);assert(n && ns_announcement(&browser,&config,packet,n,ip,1000));assert(ns_equal(browser.peers[0].name,"CIUKIOS"));
    assert(!ns_announcement(&browser,&config,packet,n-1,ip,1000));packet[14]=0xc0;assert(!ns_announcement(&browser,&config,packet,n,ip,1000));
    ns_browser_expire(&browser,181000);assert(!browser.peers[0].name[0]);
    struct ns_election election;ns_election_init(&election,0);uint8_t payload[80];
    assert(!ns_election_tick(&election,&config,2999,payload));
    for (unsigned i=0;i<4;i++) { assert(ns_election_tick(&election,&config,3000+i*1000,payload)==15+strlen(config.computer));assert(payload[0]==8 && payload[1]==1 && get32(payload+2)==0x10010f00); }
    assert(ns_election_tick(&election,&config,7000,payload)==33+strlen(config.comment) && election.master && payload[0]==0x0f);
    memset(payload,0,80);payload[0]=8;payload[1]=1;put32(payload+2,0x20010f00);strcpy((char *)payload+14,"OTHER");
    assert(ns_election_receive(&election,&config,payload,20,8000)==-1 && !election.master);
    ns_election_init(&election,0);put32(payload+2,0x10010f00);put32(payload+6,10);assert(ns_election_receive(&election,&config,payload,20,10000)==1); /* CIUKIOS before OTHER */
    strcpy((char *)payload+14,"AAA");assert(!ns_election_receive(&election,&config,payload,18,10000) && election.next==190000);
    n=ns_nb_register(&config,ip,0x1d,124,packet);packet[2]=1;packet[3]=0x10;packet[10]=packet[11]=0;
    assert(!ns_nb_reply(&config,ip,0,packet,50,reply,sizeof(reply)));assert(ns_nb_reply(&config,ip,1,packet,50,reply,sizeof(reply))==62 && !(reply[56]&0x80));
    const uint8_t backup[]={0x0a,1,0x78,0x56,0x34,0x12,'C','I','U','K','I','O','S',0};
    n=ns_browser_emit(&config,ip,126,config.computer,0,backup,sizeof(backup),packet,sizeof(packet),1);const uint8_t *decoded_data;size_t decoded_size;char source[17];
    assert(n && packet[0]==0x10 && ns_browser_data(&config,packet,n,ip,&decoded_data,&decoded_size,source));assert(decoded_size==sizeof(backup) && !memcmp(decoded_data,backup,sizeof(backup)));
    puts("PASS NetBIOS: first-level names, NBNS query replies, malformed packets, browser mailslot announcements and three-period expiry");
    puts("PASS Browser: four-round election, criteria/uptime/name ordering, stronger-master demotion, unique workgroup <1D>, unicast backup-list token wire format");
}
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);assert(argc==2);const char *root=argv[1];assert(!setenv("NS_TEST_SECURITY",argv[1],1));ns_defaults(&config);config.files=1;
    uint8_t hash[16];assert(!ns_lm_hash("Password",hash));const uint8_t expected[]={0xe5,0x2c,0xac,0x67,0x41,0x9a,0x9a,0x22,0x4a,0x3b,0x10,0x8f,0x3f,0xa6,0xcb,0x6d};assert(!memcmp(hash,expected,16));
    uint8_t challenge[]={1,0x23,0x45,0x67,0x89,0xab,0xcd,0xef},response[24];ns_lm_response(hash,challenge,response);
    const uint8_t expected_response[]={0x98,0xde,0xf7,0xb8,0x7f,0x88,0xaa,0x5d,0xaf,0xe2,0xdf,0x77,0x96,0x88,0xa1,0x72,0xde,0xf1,0x1c,0x7d,0x5c,0xcd,0xef,0x13};assert(!memcmp(response,expected_response,24));
    assert(ns_password(hash,challenge,response,24));response[23]^=1;assert(!ns_password(hash,challenge,response,24));assert(ns_lm_hash("more-than-fourteen",hash));
    puts("PASS LM authentication: independent known hash, challenge/response, wrong password/length rejection");
    char shared[NS_PATH];snprintf(shared,sizeof(shared),"%s/data",root);assert(!mkdir(shared,0700));
    const char *names[]={"PUBLIC","READONLY","LOCKED","HIDDEN$"};for (unsigned i=0;i<4;i++) { struct ns_share *s=&config.shares[i];s->present=1;s->access=i==1 ? NS_READ : i==2 ? NS_PASSWORD : NS_FULL;strcpy(s->name,names[i]);strcpy(s->path,shared); }
    ns_lm_hash("read",config.shares[2].read_hash);config.shares[2].read_set=1;ns_lm_hash("full",config.shares[2].full_hash);config.shares[2].full_set=1;
    assert(ns_config_valid(&config));char path[NS_PATH];snprintf(path,sizeof(path),"%s/config",root);
    unsigned saves=fsyncs;assert(!ns_save(path,&config));assert(fsyncs==saves); /* fx-sessionr2: write-behind save (record and password list) */struct ns_config loaded;assert(!ns_load(path,&loaded) && !memcmp(&loaded,&config,sizeof(config)));
    loaded.generation--;assert(ns_save(path,&loaded) && errno==EAGAIN);
    char link[NS_PATH],resolved[NS_PATH];snprintf(link,sizeof(link),"%s/data/escape",root);assert(!symlink("/",link));assert(ns_resolve(&config.shares[0],"escape/etc/passwd",resolved,0));unlink(link);
    struct ns_share forbidden={0};strcpy(forbidden.path,"/System//Settings/./Security");assert(ns_resolve(&forbidden,"",resolved,0));
    strcpy(forbidden.path,"/System//Security");assert(ns_resolve(&forbidden,"",resolved,0));
    assert(ns_resolve(&config.shares[0],"../file",resolved,0));assert(ns_resolve(&config.shares[0],"a:stream",resolved,0));assert(!ns_resolve(&config.shares[0],"new",resolved,0));
    char lockpath[NS_PATH+32],ownerpath[NS_PATH+40];snprintf(lockpath,sizeof(lockpath),"%s.lock",path);snprintf(ownerpath,sizeof(ownerpath),"%s/owner",lockpath);
    assert(!mkdir(lockpath,0700));FILE *owner=fopen(ownerpath,"w");assert(owner);fprintf(owner,"%ld\n",(long)getpid());fclose(owner);assert(ns_save(path,&config) && errno==EBUSY);owner=fopen(ownerpath,"w");assert(owner);fprintf(owner,"%ld %llu\n",(long)getpid(),18446744073709551615ull);fclose(owner);assert(!ns_save(path,&config));
    assert(!mkdir(lockpath,0700));owner=fopen(ownerpath,"w");assert(owner);fputs("2147483647\n",owner);fclose(owner);assert(!ns_save(path,&config));
    char legacy[NS_PATH];snprintf(legacy,sizeof(legacy),"%s/legacy.cfg",root);uint8_t *old=malloc(9788);assert(old);memcpy(old,&config,12);put32(old+4,1);memcpy(old+12,(const uint8_t *)&config+24,9788-12);FILE *oldfile=fopen(legacy,"wb");assert(oldfile && fwrite(old,1,9788,oldfile)==9788);fclose(oldfile);free(old);
    assert(!ns_load(legacy,&loaded) && loaded.version==2 && loaded.generation==config.generation+1 && !memcmp(loaded.shares[2].full_hash,config.shares[2].full_hash,16));struct stat migrated;assert(!stat(legacy,&migrated) && migrated.st_size==sizeof(config));
    puts("PASS sharing configuration: write-behind save/load, stale-generation conflict, traversal/stream/symlink confinement");
    ns_session_init(&session,challenge);uint8_t *p=begin(0x72,0);(void)p;data("\2NT LM 0.12",12);assert(!run() && output[32]==17);
    p=begin(0x73,13);p[0]=255;assert(!run());uid=get16(output+28);assert(uid);
    test_names();test_files();test_rap();test_round2(root);test_unicode_and_chain();test_legacy();test_unicode_and_chain();test_print(root);
    /* Untrusted packets never read past their declared extent. */
    for (unsigned n=0;n<256;n++) { memset(input,0,n);if (n>=4) memcpy(input,"\xffSMB",4);ns_dispatch(&config,&browser,&session,input,n,output,sizeof(output)); }
    uint32_t random=17;for (unsigned i=0;i<10000;i++) { for (unsigned j=0;j<256;j++) { random=random*1664525+1013904223;input[j]=(uint8_t)(random>>24); }memcpy(input,"\xffSMB",4);input[9]&=0x7f;ns_dispatch(&config,&browser,&session,input,256,output,sizeof(output)); }
    ns_session_close(&session);puts("PASS parser: truncation sweep and 10000 deterministic malformed SMB records");return 0;
}
