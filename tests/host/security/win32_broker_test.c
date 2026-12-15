/* Production broker + libreg transport with storage/kernel boundary spies.
 * SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "../../../apps/registry/broker.h"
#include "../../../apps/registry/restart.h"
#include "../../../sdk/libreg/internal.h"
#include "../../../sdk/libreg/transport.h"
#include "../../../apps/desktop/firstboot_games.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
struct boundary {
    struct rb_identity peer[3];int live[3];unsigned refs[3];
    char *roots[2];size_t lengths[2];unsigned writes,reads;
    uint8_t *journal;size_t journal_size;unsigned launches,applies,quarantines;
    char *user_file;size_t user_bytes;unsigned user_reads,user_writes;
    unsigned cut,step;int demoted,deleted,replaced,launch_fail;
};
static struct boundary f;
static struct rb_broker broker;
static unsigned wire_calls, direct_calls;
static int lose_direct_reply;
static int role(void *p){(void)p;return 0;}
static int inspect(void *p,uintptr_t lease,struct rb_identity *out){struct boundary *b=p;if(!lease||lease>3||!b->live[lease-1])return -ESRCH;*out=b->peer[lease-1];return 0;}
static int retain(void *p,uintptr_t l){struct boundary *b=p;if(!l||l>3||!b->live[l-1])return -ESRCH;b->refs[l-1]++;return 0;}
static void release(void *p,uintptr_t l){struct boundary *b=p;assert(l&&l<=3&&b->refs[l-1]);b->refs[l-1]--;}
static struct rb_authority authority(void){return (struct rb_authority){.context=&f,.registry_role=role,.retain=retain,.release=release,.inspect=inspect};}
static int storage_read(void *p,unsigned root,char **out,size_t *n){struct boundary *b=p;if(root<1||root>2)return -EACCES;b->reads++;*n=b->lengths[root-1];*out=malloc(*n);assert(*out);memcpy(*out,b->roots[root-1],*n);return 0;}
static int storage_write(void *p,unsigned root,const char *v,size_t n,uint64_t expected){struct boundary *b=p;struct rt *old=reg_parse(root==1?"System":"Programs",b->roots[root-1],b->lengths[root-1]);assert(old);int e=old->generation==expected?0:-EAGAIN;reg_tree_free(old);if(e)return e;char *data=malloc(n);assert(data);memcpy(data,v,n);free(b->roots[root-1]);b->roots[root-1]=data;b->lengths[root-1]=n;b->writes++;return 0;}
void reg_remote_close(struct reg_remote *r){if(r->fd>=0)rb_disconnect(&broker,(unsigned)r->fd);r->fd=-1;}
int reg_registry_rpc(struct reg_remote *r,unsigned op,const void *p,size_t n,void *out,size_t cap,size_t *used){
    wire_calls++;if(op==RB_WIN32)direct_calls++;
    if(r->fd<0){unsigned slot;int e=rb_connect(&broker,1,&slot);if(e)return reg_fail(-e);r->fd=(int)slot;}
    int e=rb_exchange(&broker,(unsigned)r->fd,op,p,n,out,cap,used);
    if(!e&&op==RB_WIN32&&lose_direct_reply){lose_direct_reply=0;return reg_fail(EIO);}
    return e?reg_fail(-e):0;
}
/* No machine file read/write is reachable through libreg in this build. */
int reg_file_read_limit(const char *p,size_t limit,char **out,size_t *n){
    if(strcmp(p,"/user/import.reg")||!f.live[0]||!f.user_file)return reg_fail(EACCES);
    if(f.user_bytes>limit)return reg_fail(E2BIG);
    *out=malloc(f.user_bytes+1);assert(*out);memcpy(*out,f.user_file,f.user_bytes);(*out)[f.user_bytes]=0;*n=f.user_bytes;f.user_reads++;return 0;
}
int reg_file_read(const char *p,char **out,size_t *n){return reg_file_read_limit(p,REG_TEXT_MAX,out,n);}
int reg_file_write(const char *p,const char *r,const char *s,size_t n,uint64_t g){
    (void)r;(void)g;if(strcmp(p,"/user/export.reg")||!f.live[0])return reg_fail(EACCES);
    char *copy=malloc(n+1);assert(copy);memcpy(copy,s,n);copy[n]=0;free(f.user_file);f.user_file=copy;f.user_bytes=n;f.user_writes++;return 0;
}
int reg_recover(const char *p,const char *r){(void)r;return !strcmp(p,"/user/export.reg")?0:reg_fail(EACCES);}
struct rt *reg_hardware(uint64_t previous){(void)previous;reg_fail(EROFS);return NULL;}
static void native_cases(void){
    struct reg_root *r=reg_open_root_at("System","/caller-cannot-select-authority");assert(r);
    assert(reg_generation(r)==0);
    assert(reg_set_int32(r,"System\\Clock","value",123)==-1&&errno==EACCES&&f.writes==0);
    f.peer[0].groups[0]=544;
    assert(!reg_set_int32(r,"System\\Clock","value",123));assert(f.writes==1);
    int32_t v=0;assert(!reg_get_int32(r,"System\\Clock","value",&v)&&v==123);
    /* Root bigger than a logical RPC body: production parser/serializer and
     * upload/page loop stream it without raising the 8192-byte bound. */
    char value[4090];memset(value,'x',sizeof(value)-1);value[sizeof(value)-1]=0;
    for(unsigned i=0;i<5;i++){char key[32];snprintf(key,sizeof(key),"k%u",i);assert(!reg_set_string(r,"System\\Large",key,value));}
    assert(f.lengths[0]>8192);assert(reg_generation(r)==6);
    assert(!reg_export(r,"System\\Clock","/user/export.reg")&&f.user_writes==1);
    assert(strstr(f.user_file,"Clock")&&strstr(f.user_file,"123"));
    free(f.user_file);f.user_file=strdup("; ciuki-registry generation=0\n[System\\Imported]\nvalue = 456\n");assert(f.user_file);f.user_bytes=strlen(f.user_file);
    assert(!reg_import(r,"/user/import.reg")&&f.user_reads==1);
    assert(!reg_get_int32(r,"System\\Imported","value",&v)&&v==456&&reg_generation(r)==7);
    unsigned writes=f.writes;f.peer[0].groups[0]=545;
    assert(reg_import(r,"/user/import.reg")==-1&&errno==EACCES&&f.writes==writes&&reg_generation(r)==7);
    f.peer[0].groups[0]=544;
    f.live[0]=0;assert(reg_generation(r)==REG_GENERATION_ERROR&&errno==ESRCH);
    assert(reg_get_int32(r,"System\\Clock","value",&v)==-1&&errno==ESRCH);
    reg_close_root(r);assert(!f.refs[0]);f.live[0]=1;
    unsigned slot;assert(!rb_connect(&broker,1,&slot));uint8_t req[32]={0},out[32];size_t used;
    rb_put32(req,1);rb_put32(req+4,1);rb_put32(req+12,10);rb_put64(req+16,5);
    assert(!rb_exchange(&broker,slot,RB_NATIVE_BEGIN,req,32,out,32,&used));
    assert(rb_exchange(&broker,slot,RB_NATIVE_COMMIT,req,32,out,32,&used)==-EINVAL);
    rb_disconnect(&broker,slot);assert(!f.refs[0]);
    struct rt *candidate=reg_parse("System",f.roots[0],f.lengths[0]);assert(candidate);candidate->generation=6;
    struct reg_remote stale={.fd=-1,.root=1};unsigned writes_before=f.writes;
    assert(reg_remote_commit(&stale,candidate,5)==-1&&errno==EAGAIN&&f.writes==writes_before);
    reg_remote_close(&stale);reg_tree_free(candidate);
    puts("H07 native: no backing access, rights, generation, staged >8192 root, revoke, cleanup PASS");
}
static int bundled_query(void *ctx,unsigned game,int remove,uint32_t *bytes)
{assert(game>=1&&game<=5&&!remove);*bytes=4096;return *(int *)ctx;}
static void native_games_cases(void)
{
    char text[192];int present=0;unsigned writes=f.writes;
    assert(fb_register_games("/System/Registry",bundled_query,&present,text,sizeof(text))==1&&f.writes==writes);
    present=-EIO;assert(fb_register_games("/System/Registry",bundled_query,&present,text,sizeof(text))==-EIO&&f.writes==writes);
    present=1;assert(!fb_register_games("/System/Registry",bundled_query,&present,text,sizeof(text))&&f.writes==writes+25);
    assert(!fb_register_games("/System/Registry",bundled_query,&present,text,sizeof(text))&&f.writes==writes+25);
    struct reg_root *r=reg_open_root_at("Programs","/System/Registry");assert(r);
    assert(!reg_set_int32(r,"Programs\\BundledGames\\wolf3d-shareware","Installed",0));reg_close_root(r);
    writes=f.writes;f.peer[0].groups[0]=545;
    assert(fb_register_games("/System/Registry",bundled_query,&present,text,sizeof(text))==-EACCES&&f.writes==writes);
    assert(strstr(text,"Cannot register"));f.peer[0].groups[0]=544;
    assert(!fb_register_games("/System/Registry",bundled_query,&present,text,sizeof(text)));
    puts("PASS fx-isofix2 firstboot production registry broker: absent, query failure, installed, idempotent, write refusal");
}
/* hive_writes: hive slot bodies written (a created slot, or since fx-w32fix
 * round 2 one rewritten in place: patch at offset 0); hive_truncations: the
 * writes that replaced an existing file; hive_reads: slot reads (loads). */
static unsigned hive_writes,hive_attempts,hive_truncations,hive_reads;static int hive_fail;
static volatile sig_atomic_t stop_requested;
static void stop_signal(int signal_number){(void)signal_number;stop_requested=1;}
#define HIVE_FILES 40u
static struct {char path[160];uint8_t *bytes;size_t size;} hive_files[HIVE_FILES];
static unsigned hive_file(const char *name,int create){for(unsigned i=0;i<HIVE_FILES;i++)if(!strcmp(hive_files[i].path,name))return i;
    if(create)for(unsigned i=0;i<HIVE_FILES;i++)if(!hive_files[i].path[0]){assert(strlen(name)<160);strcpy(hive_files[i].path,name);return i;}return HIVE_FILES;}
static int hive_read(void *p,const char *name,uint8_t **out,size_t *n){(void)p;hive_reads++;unsigned i=hive_file(name,0);if(i==HIVE_FILES)return 0;
    *n=hive_files[i].size;*out=malloc(*n);assert(*out);memcpy(*out,hive_files[i].bytes,*n);return 1;}
static int hive_write(void *p,const char *name,const void *v,size_t n){(void)p;hive_attempts++;if(hive_fail)return -EIO;
    assert(!strncmp(name,"/System/Security/Registry/Machine/",34)||!strncmp(name,"/Windows/Profiles/u000003e8/Settings/Registry/",45)||
           !strncmp(name,"/Windows/Profiles/u000003e9/Settings/Registry/",45)||
           !strncmp(name,"/Windows/Profiles/u000003ea/Settings/Registry/",45)||   /* fx-sshchk decision 3: Carol, loaded by an administrator */
           !strncmp(name,"/CiukiOS/Users/Original-000003e8/Settings/Registry/",
                    sizeof("/CiukiOS/Users/Original-000003e8/Settings/Registry/")-1));
    unsigned i=hive_file(name,1);assert(i<HIVE_FILES);uint8_t *copy=malloc(n);assert(copy);memcpy(copy,v,n);hive_truncations+=hive_files[i].size>0;free(hive_files[i].bytes);
    hive_files[i].bytes=copy;hive_files[i].size=n;hive_writes++;return 0;}
/* fx-w32fix round 2: a commit rewrites an existing slot in place from
 * offset 0 (it may grow); a missing file cannot be patched (open O_WRONLY). */
static int hive_patch(void *p,const char *name,size_t at,const void *v,size_t n){(void)p;unsigned i=hive_file(name,0);
    if(i==HIVE_FILES)return -ENOENT;
    if(!at){hive_attempts++;if(hive_fail)return -EIO;hive_writes++;}
    assert(at<=hive_files[i].size);
    if(n>hive_files[i].size-at){assert(!at);uint8_t *grown=realloc(hive_files[i].bytes,n);assert(grown);hive_files[i].bytes=grown;hive_files[i].size=n;}
    memcpy(hive_files[i].bytes+at,v,n);return 0;}
static int hive_sync(void *p,const char *name){(void)p;(void)name;return 0;}
static void hive_log(void *p,const char *name){(void)p;(void)name;}
static struct w32r_reply w32_call(unsigned slot,unsigned op,uint32_t key,const char *path,uint32_t access,const void *data,uint32_t bytes)
{
    size_t n=sizeof(struct w32r_request)+strlen(path)+2+bytes;uint8_t *in=calloc(1,n),out[2048];assert(in);
    struct w32r_request request={.version=1,.op=op,.key=key,.access=access,.path_bytes=(uint32_t)strlen(path)+1,.name_bytes=1,.type=3,.data_bytes=bytes};
    if(op==W32R_OPEN||op==W32R_CREATE)request.type=0;
    memcpy(in,&request,sizeof(request));memcpy(in+sizeof(request),path,strlen(path)+1);if(bytes)memcpy(in+n-bytes,data,bytes);
    size_t used=0;int e=rb_exchange(&broker,slot,RB_WIN32,in,n,out,sizeof(out),&used);free(in);assert(!e&&used>=sizeof(struct w32r_reply));
    struct w32r_reply reply;memcpy(&reply,out,sizeof(reply));return reply;
}
static int transport_call(struct reg_remote *link,unsigned op,uint32_t key,const char *path,
                          const void *data,unsigned bytes,uint8_t *out,size_t *used)
{
    size_t p=strlen(path)+1,n=sizeof(struct w32r_request)+p+1+bytes;
    uint8_t *in=calloc(1,n);assert(in);
    struct w32r_request q={.version=1,.op=op,.key=key,.path_bytes=(uint32_t)p,.name_bytes=1,
        .type=bytes?3:0,.data_bytes=bytes};
    if(op==W32R_CREATE)q.access=0xf003f;
    memcpy(in,&q,sizeof(q));memcpy(in+sizeof(q),path,p);if(bytes)memcpy(in+n-bytes,data,bytes);
    int e=reg_remote_win32(link,in,n,out,W32R_MAX,used);free(in);return e;
}
static void transport_cases(unsigned slot)
{
    struct reg_remote link={.fd=(int)slot};size_t used=0;
    uint8_t *out=malloc(W32R_MAX),*data=malloc(W32R_DATA);assert(out&&data);
    for(unsigned i=0;i<W32R_DATA;i++)data[i]=(uint8_t)(i*13+i/251);
    unsigned before=wire_calls,direct=direct_calls;
    assert(!transport_call(&link,W32R_CREATE,W32R_HKCU,"Transport",NULL,0,out,&used));
    struct w32r_reply r;memcpy(&r,out,sizeof(r));assert(used==sizeof(r)&&!r.error);uint32_t key=r.key;
    assert(wire_calls==before+1&&direct_calls==direct+1);
    /* Large SET and QUERY retain streaming and their complete data. */
    before=direct_calls;unsigned calls=wire_calls;
    assert(!transport_call(&link,W32R_SET,key,"",data,9000,out,&used));
    memcpy(&r,out,sizeof(r));assert(!r.error&&direct_calls==before&&wire_calls==calls+5);
    calls=wire_calls;
    assert(!transport_call(&link,W32R_QUERY,key,"",NULL,0,out,&used));
    memcpy(&r,out,sizeof(r));assert(!r.error&&r.data_bytes==9000&&used==sizeof(r)+9000);
    assert(!memcmp(out+sizeof(r),data,9000)&&direct_calls==before+1&&wire_calls==calls+3);
    /* Exact boundary: an 8192-byte request fits; an 8192-byte reply fits;
     * an enum's extra NUL pushes that reply into paging. Also cover empty
     * binary data, multi-fragment direct bodies and the full 64 KiB value. */
    const unsigned sizes[]={0,1,RB_BODY_MAX-42,RB_BODY_MAX-40,RB_BODY_MAX-39,W32R_DATA};
    for(unsigned i=0;i<sizeof(sizes)/sizeof(sizes[0]);i++){
        unsigned size=sizes[i];calls=wire_calls;
        assert(!transport_call(&link,W32R_SET,key,"",data,size,out,&used));
        memcpy(&r,out,sizeof(r));assert(!r.error&&used==sizeof(r));
        unsigned expected=size+42<=RB_BODY_MAX?1:3+(size+42+RB_PAGE-1)/RB_PAGE;
        assert(wire_calls==calls+expected);
        calls=wire_calls;
        assert(!transport_call(&link,W32R_QUERY,key,"",NULL,0,out,&used));
        memcpy(&r,out,sizeof(r));assert(!r.error&&used==sizeof(r)+size&&r.data_bytes==size);
        assert(!memcmp(out+sizeof(r),data,size));
        expected=size+sizeof(r)<=RB_BODY_MAX?1:1+(size+sizeof(r)+RB_PAGE-1)/RB_PAGE;
        assert(wire_calls==calls+expected);
        calls=wire_calls;
        assert(!transport_call(&link,W32R_ENUM_VALUE,key,"",NULL,0,out,&used));
        memcpy(&r,out,sizeof(r));assert(!r.error&&used==sizeof(r)+1+size&&!r.name_bytes&&r.data_bytes==size);
        assert(!out[sizeof(r)]&&!memcmp(out+sizeof(r)+1,data,size));
        expected=size+sizeof(r)+1<=RB_BODY_MAX?1:1+(size+sizeof(r)+1+RB_PAGE-1)/RB_PAGE;
        assert(wire_calls==calls+expected);
    }
    /* The direct route preserves machine write refusals. */
    f.peer[0].groups[0]=545;before=hive_writes;calls=wire_calls;
    assert(!transport_call(&link,W32R_CREATE,W32R_HKLM,"StillForbidden",NULL,0,out,&used));
    memcpy(&r,out,sizeof(r));assert(r.error==5&&hive_writes==before&&wire_calls==calls+1);
    f.peer[0].groups[0]=544;
    /* Losing the reply after a small SET commits must not replay the SET
     * through BEGIN/PART/COMMIT. The failed link is retired. */
    lose_direct_reply=1;calls=wire_calls;
    assert(transport_call(&link,W32R_SET,key,"",data,1,out,&used)==-1&&errno==EIO);
    assert(link.fd==-1&&wire_calls==calls+1&&!lose_direct_reply);
    struct wr_key *changed=wr_walk(broker.win32,1,"S-1-5-21-1-2-3-1000\\Transport");
    assert(changed&&changed->values&&changed->values->bytes==1&&changed->values->data[0]==data[0]);
    free(out);free(data);
    puts("H07 transport: one-RPC controls/query/enum, exact 8KiB boundaries, 64KiB SET/QUERY/ENUM, denied machine write, lost mutation reply without replay PASS");
}
static void mutation_fallback(unsigned slot)
{
    struct {struct w32r_request q;char text[16];} wire={.q={.version=1,.op=W32R_CREATE,.key=W32R_HKCU,
        .access=0xf003f,.path_bytes=12,.name_bytes=1},.text="OneMutation"};
    uint8_t *out=malloc(RB_BODY_MAX);assert(out);size_t n=sizeof(wire.q)+13,used=0;
    uint32_t before=broker.win32->next_id;
    /* Writes return 40 bytes today. A 32-byte receive capacity forces the
     * identical retained-reply path without inventing a mutating opcode. */
    assert(rb_exchange(&broker,slot,RB_WIN32,&wire,n,out,31,&used)==-EINVAL);
    assert(broker.win32->next_id==before&&!used);
    assert(!rb_exchange(&broker,slot,RB_WIN32,&wire,n,out,32,&used)&&used==32);
    assert(broker.win32->next_id==before+1&&broker.links[slot].reply);
    assert(rb_get32(out)==1&&rb_get32(out+12)==sizeof(struct w32r_reply));
    assert(rb_exchange(&broker,slot,RB_WIN32,&wire,n,out,RB_BODY_MAX,&used)==-EBUSY);
    uint8_t read[32]={0};rb_put32(read,1);rb_put32(read+12,sizeof(struct w32r_reply));
    unsigned other;assert(!rb_connect(&broker,1,&other));
    assert(rb_exchange(&broker,other,RB_WIN32_READ,read,32,out,RB_BODY_MAX,&used)==-EINVAL);
    rb_disconnect(&broker,other);
    assert(!rb_exchange(&broker,slot,RB_WIN32_READ,read,32,out,RB_BODY_MAX,&used)&&used==32+sizeof(struct w32r_reply));
    struct w32r_reply reply;memcpy(&reply,out+32,sizeof(reply));
    assert(!reply.error&&reply.disposition==1&&broker.win32->next_id==before+1&&!broker.links[slot].reply);
    struct w32r_reply expected={.version=1,.key=before+1,.disposition=1};
    assert(!memcmp(out+32,&expected,sizeof(expected)));
    unsigned handles=0;for(struct wr_handle *h=broker.win32->handles;h;h=h->next)if(h->id==reply.key)handles++;
    assert(handles==1);
    assert(rb_exchange(&broker,slot,RB_WIN32_READ,read,32,out,RB_BODY_MAX,&used)==-EINVAL);
    assert(broker.win32->next_id==before+1);
    assert(!rb_connect(&broker,1,&other));
    assert(!rb_exchange(&broker,other,RB_WIN32,&wire,n,out,32,&used)&&broker.links[other].reply);
    f.live[0]=0;
    assert(rb_exchange(&broker,other,RB_WIN32_READ,read,32,out,RB_BODY_MAX,&used)==-ESRCH);
    assert(!used&&!broker.links[other].reply&&!broker.links[other].reply_bytes);
    f.live[0]=1;rb_disconnect(&broker,other);
    free(out);puts("H07 mutation fallback: CREATE executed once, reply exact, isolated to link, freed after READ/revocation PASS");
}
static void win32_cases(void)
{
    struct wr_server s;struct wr_io io={NULL,hive_read,hive_write,hive_patch,hive_sync,hive_log};assert(wr_init_secure(&s,&io,0));
    rb_destroy(&broker);struct rb_authority a=authority();struct rb_storage storage={.context=&f,.read=storage_read,.write=storage_write};
    assert(!rb_init(&broker,&a,&storage,&s));
    struct rb_identity saved=f.peer[2];f.peer[2].uid=0;f.peer[2].session=0;unsigned system;
    assert(!rb_connect(&broker,3,&system));
    struct w32r_reply template=w32_call(system,W32R_OPEN,W32R_HKCU,"",0x20019,NULL,0);
    assert(!template.error); /* SYSTEM HKCU is the protected template, never Alice. */
    template=w32_call(system,W32R_CREATE,W32R_HKCU,"Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce",0xf003f,NULL,0);assert(!template.error);
    template=w32_call(system,W32R_SET,template.key,"",0,"unowned-template-command",25);assert(!template.error);
    rb_disconnect(&broker,system);f.peer[2]=saved;
    strcpy(f.peer[0].profile,"/Windows/Profiles/u000003e8");unsigned fresh;assert(!rb_connect(&broker,1,&fresh));
    template=w32_call(fresh,W32R_OPEN,W32R_HKCU,"",0x20019,NULL,0);assert(!template.error);
    struct wr_key *startup=wr_walk(&s,1,"S-1-5-21-1-2-3-1000\\Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce");
    assert(startup&&!startup->values&&!wr_child(&s,s.roots[1],".DEFAULT"));
    rb_disconnect(&broker,fresh);rb_destroy(&broker);
    s.subject.uid=1000;s.subject.session=1;strcpy(s.user_branch,"S-1-5-21-1-2-3-1000");
    assert(wr_child(&s,s.roots[1],s.user_branch));assert(wr_add_key(&s,s.roots[1],"S-1-5-21-1-2-3-1001",1));assert(!wr_flush(&s));
    assert(!rb_init(&broker,&a,&storage,&s));unsigned slot;assert(!rb_connect(&broker,1,&slot));f.peer[0].groups[0]=545;
    unsigned before=hive_writes;struct w32r_reply r=w32_call(slot,W32R_CREATE,W32R_HKLM,"Forbidden",0xf003f,NULL,0);
    assert(r.error==5&&hive_writes==before&&!wr_child(&s,s.roots[0],"Forbidden"));
    r=w32_call(slot,W32R_CREATE,W32R_HKCU,"Software",0xf003f,NULL,0);assert(!r.error);uint32_t own=r.key;
    r=w32_call(slot,W32R_OPEN,own,"",0x20019,NULL,0);assert(!r.error);uint32_t read_only=r.key;
    r=w32_call(slot,W32R_SET,read_only,"",0,"x",1);assert(r.error==5);
    /* An empty subkey returns the predefined handle itself (MSDN
     * RegOpenKeyEx, RegConnectRegistry) under the same admission. */
    r=w32_call(slot,W32R_OPEN,W32R_HKLM,"",0x20019,NULL,0);assert(!r.error&&r.key==W32R_HKLM);
    r=w32_call(slot,W32R_OPEN,W32R_HKLM,"",0xf003f,NULL,0);assert(r.error==5);
    r=w32_call(slot,W32R_OPEN,W32R_HKU,"",0xf003f,NULL,0);assert(r.error==5);
    r=w32_call(slot,W32R_OPEN,W32R_HKU,".DEFAULT",0x20019,NULL,0);assert(r.error==5);
    r=w32_call(slot,W32R_OPEN,W32R_HKU,"S-1-5-21-1-2-3-1001",0x20019,NULL,0);assert(r.error==5);
    unsigned other;assert(!rb_connect(&broker,1,&other));r=w32_call(other,W32R_SET,own,"",0,"x",1);assert(r.error==6);rb_disconnect(&broker,other);
    f.peer[0].groups[0]=544;
    r=w32_call(slot,W32R_OPEN,W32R_HKU,"S-1-5-21-1-2-3-1001",0x20019,NULL,0);assert(!r.error);
    r=w32_call(slot,W32R_DELETE_KEY,W32R_HKU,s.user_branch,0,NULL,0);assert(r.error==5);
    r=w32_call(slot,W32R_CREATE,W32R_HKLM,"Allowed",0xf003f,NULL,0);assert(!r.error);
    /* fx-acc4: a Win32 write leaves the hive dirty. rb_tick commits it after
     * 2000 ms outside any request, W32R_FLUSH and a closing link at once; a
     * commit outside the broker's scopes is still refused. */
    uint32_t allowed=r.key;assert(!rb_flush(&broker)&&!s.hive[0].dirty&&!s.hive[1].dirty);
    assert(!rb_tick(&broker,10000));unsigned lazy=hive_writes;
    r=w32_call(slot,W32R_SET,allowed,"",0,"lazy",5);assert(!r.error&&hive_writes==lazy&&s.hive[0].dirty);
    r=w32_call(slot,W32R_SET,allowed,"",0,"later",6);assert(!r.error&&hive_writes==lazy);
    assert(wr_tick(&s,13000)==1016&&s.hive[0].dirty&&hive_writes==lazy);
    assert(!rb_tick(&broker,11999)&&hive_writes==lazy&&s.hive[0].dirty);
    assert(!rb_tick(&broker,12000)&&hive_writes==lazy+1&&!s.hive[0].dirty);
    r=w32_call(slot,W32R_SET,allowed,"",0,"flush",6);assert(!r.error&&hive_writes==lazy+1);
    r=w32_call(slot,W32R_FLUSH,W32R_HKLM,"",0,NULL,0);assert(!r.error&&hive_writes==lazy+2&&!s.hive[0].dirty);
    unsigned closing;assert(!rb_connect(&broker,1,&closing));
    r=w32_call(closing,W32R_CREATE,W32R_HKLM,"Allowed\\Exit",0xf003f,NULL,0);assert(!r.error&&hive_writes==lazy+2&&s.hive[0].dirty);
    /* fx-w32fix round 2 (lead decision 2): a closing link commits nothing;
     * the lazy flush commits its changes 2000 ms after they were made. */
    uint64_t due=s.hive[0].dirty_since+2000;
    rb_disconnect(&broker,closing);assert(hive_writes==lazy+2&&s.hive[0].dirty);
    assert(!rb_tick(&broker,due-1)&&hive_writes==lazy+2&&!rb_tick(&broker,due)&&hive_writes==lazy+3&&!s.hive[0].dirty);
    /* every commit after a slot's first rewrote it in place, except the one
     * after the refused out-of-scope commit above: a failed in-place write
     * forgets the slot's size, so its retry recreates the file once */
    assert(hive_truncations==1);
    puts("H07 fx-acc4: Win32 writes commit lazily (2000 ms tick) and on W32R_FLUSH, never per request nor when a link closes (fx-w32fix round 2) PASS");
    /* SIGTERM is a request to stop, never permission to lose dirty hives. */
    signal(SIGTERM,stop_signal);raise(SIGTERM);assert(stop_requested);
    r=w32_call(slot,W32R_SET,allowed,"",0,"stop",5);assert(!r.error&&s.hive[0].dirty);
    struct rb_stop stop={0};hive_fail=1;before=hive_writes;
    assert(!rb_stop_step(&broker,&stop,20000)&&stop.error==1016&&s.hive[0].dirty);
    assert(!rb_stop_step(&broker,&stop,20999)&&hive_writes==before);
    for(uint64_t now=21000;now<25000;now+=1000)assert(!rb_stop_step(&broker,&stop,now)&&s.hive[0].dirty);
    assert(rb_stop_step(&broker,&stop,25000)==-1&&s.hive[0].dirty);
    hive_fail=0;assert(!rb_stop_step(&broker,&stop,25999));
    assert(rb_stop_step(&broker,&stop,26000)==1&&!s.hive[0].dirty);
    broker.faulted=1;assert(rb_flush(&broker)==1016);broker.faulted=0;
    puts("H07 SIGTERM: bounded stop retries, persistent failure preserves dirty state, later recovery permits teardown PASS");
    mutation_fallback(slot);transport_cases(slot);rb_destroy(&broker);wr_destroy(&s);
    for(unsigned i=0;i<HIVE_FILES;i++)free(hive_files[i].bytes);
    memset(hive_files,0,sizeof(hive_files));
    puts("H07 Win32: retained rights, HKCU, .DEFAULT/foreign HKU, connection handles and machine admin admission PASS");
}
static void expect_folder(struct wr_server *s,int hive,const char *path,const char *name,unsigned type,const char *text)
{
    struct wr_key *k=wr_walk(s,hive,path);assert(k);
    struct wr_value *v=k->values;while(v&&strcmp(v->name,name))v=v->next;
    assert(v&&v->type==type&&v->bytes==2*(strlen(text)+1));
    for(size_t i=0;i<=strlen(text);i++)assert(v->data[2*i]==(uint8_t)text[i]&&!v->data[2*i+1]);
}
static void native_profile_cases(void)
{
    struct rb_identity saved=f.peer[0];
    strcpy(f.peer[0].profile,"/CiukiOS/Users/Original-000003e8");strcpy(f.peer[0].name,"Renamed");
    f.peer[0].groups[0]=545;
    struct wr_server s;struct wr_io io={NULL,hive_read,hive_write,hive_patch,hive_sync,hive_log};
    assert(wr_init_secure(&s,&io,0));
    struct rb_authority a=authority();struct rb_storage storage={.context=&f,.read=storage_read,.write=storage_write};
    assert(!rb_init(&broker,&a,&storage,&s));unsigned slot;assert(!rb_connect(&broker,1,&slot));
    struct w32r_reply r=w32_call(slot,W32R_OPEN,W32R_HKCU,"",0x20019,NULL,0);assert(!r.error);
    assert(!strcmp(s.user_path,f.peer[0].profile)&&!strcmp(s.user_name,"Renamed")&&
           !strcmp(s.user_branch,"S-1-5-21-1-2-3-1000"));
    const char *personal="S-1-5-21-1-2-3-1000\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Shell Folders";
    const char *expand="S-1-5-21-1-2-3-1000\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders";
    expect_folder(&s,1,personal,"Desktop",1,"C:\\CiukiOS\\Users\\Original-000003e8\\Desktop");
    expect_folder(&s,1,personal,"AppData",1,"C:\\CiukiOS\\Users\\Original-000003e8\\AppData\\Roaming");
    expect_folder(&s,1,expand,"Desktop",2,"%USERPROFILE%\\Desktop");
    expect_folder(&s,0,"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Shell Folders",
                  "Common Desktop",1,"C:\\CiukiOS\\Shared\\Desktop");
    r=w32_call(slot,W32R_CREATE,W32R_HKCU,"Preferences",0xf003f,NULL,0);assert(!r.error);
    r=w32_call(slot,W32R_SET,r.key,"",0,"native",7);assert(!r.error);
    assert(!rb_flush(&broker));
    unsigned writes=hive_writes;
    rb_disconnect(&broker,slot);rb_destroy(&broker);wr_destroy(&s);
    assert(wr_init_secure(&s,&io,0));assert(!rb_init(&broker,&a,&storage,&s));assert(!rb_connect(&broker,1,&slot));
    r=w32_call(slot,W32R_OPEN,W32R_HKCU,"Preferences",0x20019,NULL,0);assert(!r.error);
    expect_folder(&s,1,personal,"Desktop",1,"C:\\CiukiOS\\Users\\Original-000003e8\\Desktop");
    assert(hive_writes==writes); /* reopen does not republish projections */
    r=w32_call(slot,W32R_OPEN,W32R_HKU,".DEFAULT",0x20019,NULL,0);assert(r.error==5);
    rb_disconnect(&broker,slot);rb_destroy(&broker);wr_destroy(&s);f.peer[0]=saved;
    for(unsigned i=0;i<HIVE_FILES;i++)free(hive_files[i].bytes);
    memset(hive_files,0,sizeof(hive_files));
    puts("L5 native broker: retained root, renamed login, SID hive, personal/common projections, persistence and isolation PASS");
}
/* fx-sshchk: HKEY_CURRENT_USER follows the user, not the session. The
 * console (interactive, session 1) of uid 1000 holds the hive; an SSH REMOTE
 * session of the same user (session 5, not interactive) shares it, another
 * user's REMOTE session and SYSTEM are served in their own scope (HKLM yes,
 * no foreign HKCU), and a console logon takes the hive from REMOTE links. */
static int has_bytes(unsigned file,const char *text,size_t n)
{ for(size_t i=0;file<HIVE_FILES&&i+n<=hive_files[file].size;i++)if(!memcmp(hive_files[file].bytes+i,text,n))return 1; return 0; }
#define HAS_BYTES(file, text) has_bytes(file, text, sizeof(text) - 1)
static unsigned hive_named(const char *part)
{ for(unsigned i=0;i<HIVE_FILES;i++)if(hive_files[i].path[0]&&strstr(hive_files[i].path,part))return i; return HIVE_FILES; }
/* fx-sshchk decision 3: the account store answers an administrator's HKU\<SID> load (Carol, never logged on). */
static int carol_account(void *p,uint32_t uid,struct rb_identity *out,int *enabled)
{
    (void)p;if(uid<1002||uid>1050)return -ENOENT;   /* Carol (1002) and the many-users accounts */
    *out=(struct rb_identity){.uid=uid,.machine_sid={1,2,3},.volume=42,.account_generation=1};
    snprintf(out->profile,sizeof(out->profile),"/Windows/Profiles/u%08x",uid);
    snprintf(out->name,sizeof(out->name),uid==1002?"Carol":"User%u",uid);*enabled=1;return 0;
}
/* fx-sshchk round 3 decision 4: the profile folders the broker creates (rb_storage.profile). */
static char prepared[8][64];static unsigned prepared_count;
static int profile_spy(void *p,const struct rb_identity *c)
{ (void)p;if(prepared_count<8)strcpy(prepared[prepared_count],c->profile);prepared_count++;return 0; }
static int prepared_for(const char *profile)
{ for(unsigned i=0;i<prepared_count&&i<8;i++)if(!strcmp(prepared[i],profile))return 1; return 0; }
/* fx-sshchk round 3 decision 1: memory exhaustion while the mount table grows (--wrap=realloc). */
static int fail_realloc;
void *__real_realloc(void *,size_t);
void *__wrap_realloc(void *p,size_t n){if(fail_realloc)return NULL;return __real_realloc(p,n);}
static char *sid_path(char *out,size_t cap,unsigned uid,const char *rest)
{ snprintf(out,cap,"S-1-5-21-1-2-3-%u%s",uid,rest);return out; }
static int loaded(struct wr_server *s,unsigned uid)
{ char sid[64];return wr_mount_find(s,sid_path(sid,sizeof(sid),uid,""))>=0; }
/* fx-sshchk round 3 decision 1 and round 4 decision 1: no fixed number of
 * loaded user hives (round 2 stopped at four and then answered HKCU "not
 * found"). Every user in use stays loaded; a hive nothing uses any more is
 * committed and unloaded at once (Windows keeps no cache of unused hives;
 * round 3 cached 512 KiB of them); only when memory truly runs out with
 * every hive in use is the answer an error (8), never "not found". A hive
 * that cannot be written stays loaded and is retried a second later. */
static void many_users_cases(struct wr_server *s)
{
    unsigned admin;assert(!rb_connect(&broker,1,&admin));
    char path[96];uint32_t keys[64]={0};struct w32r_reply r;
    assert(!loaded(s,1002));   /* Carol went with her last handle */
    for(unsigned uid=1010;uid<=1041;uid++){
        s->now=uid;
        r=w32_call(admin,W32R_OPEN,W32R_HKU,sid_path(path,sizeof(path),uid,"\\Software"),0x20019,NULL,0);assert(!r.error);keys[uid-1010]=r.key;
    }
    unsigned used=0;for(unsigned m=0;m<s->mount_count;m++)used+=s->mounts[m].used!=0;
    assert(used==32&&s->mount_count==32);   /* 32 users in use: the table is full */
    /* every hive in use and no memory: a clear error, never "not found"; nothing in use was unloaded */
    fail_realloc=1;s->now=2000;
    r=w32_call(admin,W32R_OPEN,W32R_HKU,sid_path(path,sizeof(path),1042,"\\Software"),0x20019,NULL,0);assert(r.error==8);
    r=w32_call(admin,W32R_OPEN,W32R_HKU,sid_path(path,sizeof(path),1099,"\\Software"),0x20019,NULL,0);assert(r.error==2);   /* no such account */
    for(unsigned uid=1010;uid<=1041;uid++)assert(loaded(s,uid));
    fail_realloc=0;
    r=w32_call(admin,W32R_OPEN,W32R_HKU,sid_path(path,sizeof(path),1042,"\\Software"),0x20019,NULL,0);assert(!r.error&&loaded(s,1042));keys[32]=r.key;
    assert(s->mount_count==64);
    /* round 4 decision 1: the last handle closes, the hive goes with that request; the others stay */
    s->now=3000;
    r=w32_call(admin,W32R_CLOSE,keys[2],"",0,NULL,0);assert(!r.error);keys[2]=0;
    assert(!loaded(s,1012)&&loaded(s,1011)&&loaded(s,1013));
    /* a failed open of a key that does not exist leaves nothing loaded either */
    r=w32_call(admin,W32R_OPEN,W32R_HKU,sid_path(path,sizeof(path),1012,"\\NoSuchKey"),0x20019,NULL,0);assert(r.error==2);
    assert(!loaded(s,1012));
    /* a hive that cannot be written stays loaded (nothing is lost). fx-w32fix
     * round 2: the request that left it unused writes nothing; the lazy flush
     * commits it (a failure is retried at the interval, as the service loop
     * does with wr_hive_retry), and it is unloaded once committed. */
    r=w32_call(admin,W32R_CREATE,W32R_HKU,"S-1-5-21-1-2-3-1002\\Software\\Retry",0xf003f,NULL,0);assert(!r.error&&loaded(s,1002));
    uint32_t retry=r.key;
    r=w32_call(admin,W32R_SET,retry,"",0,"once",5);assert(!r.error);
    hive_fail=1;unsigned attempts=hive_attempts;
    r=w32_call(admin,W32R_CLOSE,retry,"",0,NULL,0);assert(!r.error);
    assert(loaded(s,1002)&&hive_attempts==attempts);   /* nothing written by the closing request */
    r=w32_call(admin,W32R_OPEN,W32R_HKLM,"",0x20019,NULL,0);assert(!r.error);
    r=w32_call(admin,W32R_CLOSE,r.key,"",0,NULL,0);assert(!r.error);
    assert(loaded(s,1002)&&hive_attempts==attempts);
    assert(rb_tick(&broker,5000)==1016&&loaded(s,1002)&&hive_attempts==attempts+1);   /* the lazy flush fails: kept */
    wr_hive_retry(s,5000);
    assert(!rb_tick(&broker,6999)&&loaded(s,1002)&&hive_attempts==attempts+1);   /* retried at the interval, not before */
    hive_fail=0;
    assert(!rb_tick(&broker,7000)&&!loaded(s,1002));   /* committed, then unloaded */
    {   unsigned carol=hive_named("u000003ea/Settings/Registry/USER.CRG.1");assert(carol<HIVE_FILES);   /* her second commit: the other slot */
        assert(HAS_BYTES(carol,"Software\\x5cRetry]")&&HAS_BYTES(carol,"=00000003:6f6e636500"));   }
    for(unsigned uid=1013;uid<=1042;uid++)assert(loaded(s,uid));   /* in use (open handles): never unloaded */
    /* the last handles close with the administrator's link: nothing uses them any more */
    rb_disconnect(&broker,admin);
    used=0;for(unsigned m=0;m<s->mount_count;m++)used+=s->mounts[m].used!=0;assert(!used);
    puts("fx-sshchk round 3/4 broker: 33 user hives loaded at once (no cap of four), a hive unloaded with its last handle (no cache, round 4), an unwritable one kept and committed by the lazy flush at its retry (fx-w32fix round 2), memory exhaustion with every hive in use answers 8, never \"not found\" PASS");
}
/* fx-sshchk round 4 decision 5: SYSTEM holds handles into a branch of
 * Alice's file other than her own (a file can carry one: another SID's
 * leftover branch) when Bob's console logon demotes her hive; that branch
 * goes to the mount's stash. Through the held handle the subkeys stay
 * reachable (open, create, count) and deleting the key marks every subkey
 * deleted, in the stash and created since (round 3 left the stash ones live
 * and wrote them back); the branch itself is a hive root, never deleted. */
static void stash_delete_cases(void)
{
    struct rb_identity saved[3];memcpy(saved,f.peer,sizeof(saved));
    f.peer[0]=(struct rb_identity){.uid=1000,.session=1,.interactive=1,.process_generation=1,.machine_sid={1,2,3},.volume=42,.account_generation=1,.groups={545},.group_count=1};
    strcpy(f.peer[0].profile,"/Windows/Profiles/u000003e8");strcpy(f.peer[0].name,"Alice");
    f.peer[1]=f.peer[0];f.peer[1].uid=1001;f.peer[1].session=2;strcpy(f.peer[1].profile,"/Windows/Profiles/u000003e9");strcpy(f.peer[1].name,"Bob");
    f.peer[2]=(struct rb_identity){.uid=0,.process_generation=1,.machine_sid={1,2,3},.volume=42,.account_generation=1};
    struct wr_server s;struct wr_io io={NULL,hive_read,hive_write,hive_patch,hive_sync,hive_log};assert(wr_init_secure(&s,&io,0));
    struct rb_authority a=authority();struct rb_storage storage={.context=&f,.read=storage_read,.write=storage_write};
    assert(!rb_init(&broker,&a,&storage,&s));
    unsigned alice,bob,system;assert(!rb_connect(&broker,1,&alice));
    struct w32r_reply r=w32_call(alice,W32R_OPEN,W32R_HKCU,"",0x20019,NULL,0);assert(!r.error);
    r=w32_call(alice,W32R_CLOSE,r.key,"",0,NULL,0);assert(!r.error);
    assert(!strcmp(s.user_branch,"S-1-5-21-1-2-3-1000"));
    assert(wr_add_key(&s,s.roots[1],"S-1-5-21-1-2-3-1005",1));   /* the leftover branch in Alice's file */
    assert(!rb_connect(&broker,3,&system));
    r=w32_call(system,W32R_CREATE,W32R_HKU,"S-1-5-21-1-2-3-1005\\Probe\\Old",0xf003f,NULL,0);
    if(r.error)printf("create err=%u\n",r.error);assert(!r.error);uint32_t old=r.key;
    r=w32_call(system,W32R_OPEN,W32R_HKU,"S-1-5-21-1-2-3-1005\\Probe",0xf003f,NULL,0);assert(!r.error);uint32_t probe=r.key;
    r=w32_call(system,W32R_OPEN,W32R_HKU,"S-1-5-21-1-2-3-1005",0xf003f,NULL,0);assert(!r.error);uint32_t top=r.key;
    assert(!rb_flush(&broker));
    rb_disconnect(&broker,alice);
    assert(!rb_connect(&broker,2,&bob));
    r=w32_call(bob,W32R_OPEN,W32R_HKCU,"",0x20019,NULL,0);assert(!r.error);
    r=w32_call(bob,W32R_CLOSE,r.key,"",0,NULL,0);assert(!r.error);
    assert(!strcmp(s.user_branch,"S-1-5-21-1-2-3-1001"));
    int m=wr_mount_find(&s,"S-1-5-21-1-2-3-1000");assert(m>=0&&wr_mount_held(&s,(unsigned)m));   /* SYSTEM's handles keep it */
    r=w32_call(system,W32R_OPEN,W32R_HKU,"S-1-5-21-1-2-3-1005",0x20019,NULL,0);assert(r.error==2);   /* in the stash, not under HKU */
    /* the held handle still reaches the stash subkeys (round 3: "not found") and creates beside them */
    r=w32_call(system,W32R_OPEN,probe,"Old",0x20019,NULL,0);assert(!r.error);
    r=w32_call(system,W32R_CLOSE,r.key,"",0,NULL,0);assert(!r.error);
    r=w32_call(system,W32R_CREATE,probe,"New\\Deeper",0xf003f,NULL,0);assert(!r.error);uint32_t deeper=r.key;
    r=w32_call(system,W32R_INFO,probe,"",0,NULL,0);assert(!r.error&&r.count==2);
    r=w32_call(system,W32R_ENUM_KEY,probe,"",0,NULL,0);assert(!r.error);
    /* the stash branch is the top of a hive branch: never deleted */
    r=w32_call(system,W32R_DELETE_KEY,top,"",0,NULL,0);assert(r.error==5);
    /* deleting Probe marks its stash subkey and the ones created since deleted */
    r=w32_call(system,W32R_DELETE_KEY,probe,"",0,NULL,0);assert(!r.error);
    r=w32_call(system,W32R_QUERY,old,"",0,NULL,0);assert(r.error==1018);
    r=w32_call(system,W32R_QUERY,deeper,"",0,NULL,0);assert(r.error==1018);
    r=w32_call(system,W32R_OPEN,top,"Probe",0x20019,NULL,0);assert(r.error==2);
    r=w32_call(system,W32R_INFO,top,"",0,NULL,0);assert(!r.error&&r.count==0);
    rb_disconnect(&broker,system);
    /* unused (round 4 decision 1); fx-w32fix round 2: committed by the lazy flush, then unloaded */
    m=wr_mount_find(&s,"S-1-5-21-1-2-3-1000");assert(m>=0&&s.mounts[m].state.dirty);
    assert(!rb_tick(&broker,s.mounts[m].state.dirty_since+2000));
    assert(wr_mount_find(&s,"S-1-5-21-1-2-3-1000")<0);
    /* Alice's file was written without them: after her next logon the branch has no Probe */
    rb_disconnect(&broker,bob);
    assert(!rb_connect(&broker,1,&alice));
    r=w32_call(alice,W32R_OPEN,W32R_HKCU,"",0x20019,NULL,0);assert(!r.error);
    assert(!strcmp(s.user_branch,"S-1-5-21-1-2-3-1000"));
    assert(!rb_connect(&broker,3,&system));
    r=w32_call(system,W32R_OPEN,W32R_HKU,"S-1-5-21-1-2-3-1005\\Probe",0x20019,NULL,0);assert(r.error==2);
    r=w32_call(system,W32R_OPEN,W32R_HKU,"S-1-5-21-1-2-3-1005",0x20019,NULL,0);assert(!r.error);
    rb_disconnect(&broker,system);rb_disconnect(&broker,alice);rb_destroy(&broker);wr_destroy(&s);
    memcpy(f.peer,saved,sizeof(saved));
    for(unsigned i=0;i<HIVE_FILES;i++)free(hive_files[i].bytes);
    memset(hive_files,0,sizeof(hive_files));
    puts("fx-sshchk round 4 broker: a handle held across a logon into the demoted file's other branch reaches its stash subkeys, and deleting the key marks every subkey deleted (stash and created since), written so in the user's own file PASS");
}
static void admin_load_cases(void)
{
    struct rb_identity saved[3];memcpy(saved,f.peer,sizeof(saved));
    f.peer[0]=(struct rb_identity){.uid=1000,.session=1,.interactive=1,.process_generation=1,.machine_sid={1,2,3},.volume=42,.account_generation=1,.groups={544},.group_count=1};
    strcpy(f.peer[0].profile,"/Windows/Profiles/u000003e8");strcpy(f.peer[0].name,"Alice");
    f.peer[1]=f.peer[0];f.peer[1].groups[0]=545;   /* the same user without Administrators */
    struct wr_server s;struct wr_io io={NULL,hive_read,hive_write,hive_patch,hive_sync,hive_log};assert(wr_init_secure(&s,&io,0));
    struct rb_authority a=authority();a.account=carol_account;
    struct rb_storage storage={.context=&f,.read=storage_read,.write=storage_write,.profile=profile_spy};
    prepared_count=0;
    assert(!rb_init(&broker,&a,&storage,&s));
    /* round 3: SYSTEM holds handles before the first logon; the logon keeps its HKLM handle (round 2
     * ended SYSTEM's link state); only its handle into the replaced template (.DEFAULT) closes */
    struct rb_identity saved_third=f.peer[2];
    f.peer[2]=(struct rb_identity){.uid=0,.process_generation=1,.machine_sid={1,2,3},.volume=42,.account_generation=1};
    unsigned system;assert(!rb_connect(&broker,3,&system));
    struct w32r_reply sys_machine=w32_call(system,W32R_CREATE,W32R_HKLM,"Software\\Early",0xf003f,NULL,0);assert(!sys_machine.error);
    struct w32r_reply sys_default=w32_call(system,W32R_OPEN,W32R_HKU,".DEFAULT",0x20019,NULL,0);assert(!sys_default.error);
    unsigned admin;assert(!rb_connect(&broker,1,&admin));
    struct w32r_reply r=w32_call(admin,W32R_OPEN,W32R_HKCU,"",0x20019,NULL,0);assert(!r.error);   /* Alice is the primary hive */
    uint32_t alice_key=r.key;
    r=w32_call(system,W32R_SET,sys_machine.key,"",0,"kept",5);assert(!r.error);
    r=w32_call(system,W32R_QUERY,sys_default.key,"",0,NULL,0);assert(r.error==6);
    rb_disconnect(&broker,system);f.peer[2]=saved_third;
    r=w32_call(admin,W32R_CLOSE,alice_key,"",0,NULL,0);assert(!r.error);
    /* reading a user who never logged on: the default profile answers, nothing is written to Carol's profile */
    r=w32_call(admin,W32R_OPEN,W32R_HKU,"S-1-5-21-1-2-3-1002\\Software",0x20019,NULL,0);assert(!r.error);
    assert(wr_mount_find(&s,"S-1-5-21-1-2-3-1002")==0&&wr_mount_held(&s,0));
    /* round 4 decision 1: its last handle closed, nothing uses it: unloaded with that request (no cache) */
    r=w32_call(admin,W32R_CLOSE,r.key,"",0,NULL,0);assert(!r.error&&wr_mount_find(&s,"S-1-5-21-1-2-3-1002")<0);
    assert(!rb_flush(&broker)&&hive_named("u000003ea")==HIVE_FILES);
    /* round 3 decision 4: reading created no folder of Carol's profile */
    assert(!prepared_for("/Windows/Profiles/u000003ea"));
    rb_disconnect(&broker,admin);assert(hive_named("u000003ea")==HIVE_FILES&&!prepared_for("/Windows/Profiles/u000003ea"));
    /* writing it: the change lands in Carol's own profile hive (applies at her next logon) */
    assert(!rb_connect(&broker,1,&admin));
    r=w32_call(admin,W32R_CREATE,W32R_HKU,"S-1-5-21-1-2-3-1002\\Control Panel\\Desktop",0xf003f,NULL,0);assert(!r.error);
    r=w32_call(admin,W32R_SET,r.key,"",0,"blue",5);assert(!r.error);
    /* a non-administrator of the same machine cannot load or reach it */
    unsigned plain;assert(!rb_connect(&broker,2,&plain));
    r=w32_call(plain,W32R_OPEN,W32R_HKU,"S-1-5-21-1-2-3-1002",0x20019,NULL,0);assert(r.error==5);
    rb_disconnect(&broker,plain);
    assert(wr_mount_find(&s,"S-1-5-21-1-2-3-1002")==0);   /* the administrator's CREATE handle still uses it */
    rb_disconnect(&broker,admin);
    /* fx-w32fix round 2 (lead decision 2): unused but dirty, it waits for the
     * lazy flush, which commits it; then it is unloaded (never by the request
     * or the link close that left it unused) */
    assert(wr_mount_find(&s,"S-1-5-21-1-2-3-1002")==0&&hive_named("u000003ea/Settings/Registry/USER.CRG")==HIVE_FILES);
    assert(!rb_tick(&broker,s.mounts[0].state.dirty_since+1999)&&wr_mount_find(&s,"S-1-5-21-1-2-3-1002")==0);
    assert(!rb_tick(&broker,s.mounts[0].state.dirty_since+2000)&&wr_mount_find(&s,"S-1-5-21-1-2-3-1002")<0);   /* committed, then unloaded */
    assert(prepared_for("/Windows/Profiles/u000003ea"));   /* the first write created the folders */
    unsigned carol=hive_named("u000003ea/Settings/Registry/USER.CRG");assert(carol<HIVE_FILES);
    assert(HAS_BYTES(carol,"HKU\\x5cS-1-5-21-1-2-3-1002\\x5cControl Panel\\x5cDesktop]") && HAS_BYTES(carol,"=00000003:626c756500"));
    assert(!HAS_BYTES(carol,"S-1-5-21-1-2-3-1000"));
    unsigned alice=hive_named("u000003e8/Settings/Registry/USER.CRG");assert(alice<HIVE_FILES&&!HAS_BYTES(alice,"Control Panel\\x5cDesktop]\n=00000003:626c7565"));
    /* a SID of another machine or the primary user's own SID loads nothing */
    assert(!rb_connect(&broker,1,&admin));
    r=w32_call(admin,W32R_OPEN,W32R_HKU,"S-1-5-21-9-9-9-1002",0x20019,NULL,0);assert(r.error==2);
    r=w32_call(admin,W32R_OPEN,W32R_HKU,"S-1-5-21-1-2-3-1000",0x20019,NULL,0);assert(!r.error);
    assert(wr_mount_find(&s,"S-1-5-21-1-2-3-1000")<0);
    r=w32_call(admin,W32R_CLOSE,r.key,"",0,NULL,0);assert(!r.error);
    rb_disconnect(&broker,admin);
    many_users_cases(&s);
    rb_destroy(&broker);wr_destroy(&s);
    memcpy(f.peer,saved,sizeof(saved));
    for(unsigned i=0;i<HIVE_FILES;i++)free(hive_files[i].bytes);
    memset(hive_files,0,sizeof(hive_files));
    puts("fx-sshchk broker: an administrator loads a user who is not logged on (default profile until written, then the user's own hive; folders created by the first write, never by a read), unloaded as soon as nothing uses it; non-administrators refused PASS");
}
static void remote_session_cases(void)
{
    struct rb_identity saved[3];memcpy(saved,f.peer,sizeof(saved));
    for(unsigned i=0;i<3;i++){f.peer[i].groups[0]=545;f.peer[i].group_count=1;}
    f.peer[0].uid=1000;f.peer[0].session=1;f.peer[0].interactive=1;strcpy(f.peer[0].profile,"/Windows/Profiles/u000003e8");strcpy(f.peer[0].name,"Alice");
    f.peer[1].uid=1000;f.peer[1].session=5;f.peer[1].interactive=0;strcpy(f.peer[1].profile,"/Windows/Profiles/u000003e8");strcpy(f.peer[1].name,"Alice");
    f.peer[2].uid=1001;f.peer[2].session=6;f.peer[2].interactive=0;strcpy(f.peer[2].profile,"/Windows/Profiles/u000003e9");strcpy(f.peer[2].name,"Bob");
    struct wr_server s;struct wr_io io={NULL,hive_read,hive_write,hive_patch,hive_sync,hive_log};assert(wr_init_secure(&s,&io,0));
    struct rb_authority a=authority();struct rb_storage storage={.context=&f,.read=storage_read,.write=storage_write};
    assert(!rb_init(&broker,&a,&storage,&s));
    unsigned console,remote,other;assert(!rb_connect(&broker,1,&console));
    struct w32r_reply r=w32_call(console,W32R_CREATE,W32R_HKCU,"Software\\Microsoft\\Windows\\CurrentVersion\\Run",0xf003f,NULL,0);
    assert(!r.error);r=w32_call(console,W32R_SET,r.key,"",0,"tray",5);assert(!r.error);
    assert(!strcmp(s.user_branch,"S-1-5-21-1-2-3-1000")&&s.subject.uid==1000&&s.subject.session==1);
    /* The field defect: this request was refused with EBUSY (startup: Broken pipe). */
    assert(!rb_connect(&broker,2,&remote));
    r=w32_call(remote,W32R_OPEN,W32R_HKCU,"Software\\Microsoft\\Windows\\CurrentVersion\\Run",0x20019,NULL,0);assert(!r.error);
    r=w32_call(remote,W32R_OPEN,W32R_HKLM,"",0x20019,NULL,0);assert(!r.error);
    assert(broker.links[remote].win32&&s.subject.uid==1000&&s.subject.session==1);
    /* Another user's REMOTE session: machine keys yes, no rebind of the primary hive.
     * fx-sshchk decision 3: its HKCU is its own hive, loaded beside Alice's (round 1: not found). */
    assert(!rb_connect(&broker,3,&other));
    r=w32_call(other,W32R_CREATE,W32R_HKLM,"Software\\Shared",0xf003f,NULL,0);assert(r.error==5);
    r=w32_call(other,W32R_OPEN,W32R_HKLM,"Software",0x20019,NULL,0);assert(!r.error);uint32_t machine=r.key;
    r=w32_call(other,W32R_CREATE,W32R_HKCU,"Software\\Bob",0xf003f,NULL,0);assert(!r.error);uint32_t bob_key=r.key;
    r=w32_call(other,W32R_SET,bob_key,"",0,"mine",5);assert(!r.error);
    r=w32_call(other,W32R_OPEN,W32R_HKU,"S-1-5-21-1-2-3-1000",0x20019,NULL,0);assert(r.error==5);   /* not Alice's */
    assert(!broker.links[other].win32&&wr_mount_find(&s,"S-1-5-21-1-2-3-1001")==0);
    assert(!strcmp(s.user_branch,"S-1-5-21-1-2-3-1000")&&s.subject.uid==1000&&s.subject.session==1);
    /* Alice's HKCU is untouched by Bob's key; Bob's reaches his own profile file only */
    r=w32_call(console,W32R_OPEN,W32R_HKCU,"Software\\Bob",0x20019,NULL,0);assert(r.error==2);
    assert(!rb_flush(&broker));
    {   unsigned bob_file=HIVE_FILES,alice_file=HIVE_FILES;
        for(unsigned i=0;i<HIVE_FILES;i++){if(strstr(hive_files[i].path,"u000003e9/Settings/Registry/USER.CRG"))bob_file=i;
                                  if(strstr(hive_files[i].path,"u000003e8/Settings/Registry/USER.CRG"))alice_file=i;}
        assert(bob_file<HIVE_FILES&&alice_file<HIVE_FILES);
        assert(HAS_BYTES(bob_file,"S-1-5-21-1-2-3-1001\\x5cSoftware\\x5cBob]") && HAS_BYTES(bob_file,"=00000003:6d696e6500"));
        assert(!HAS_BYTES(alice_file,"Software\\x5cBob") && !HAS_BYTES(bob_file,"S-1-5-21-1-2-3-1000"));
    }
    r=w32_call(other,W32R_CLOSE,bob_key,"",0,NULL,0);assert(!r.error);
    r=w32_call(other,W32R_CLOSE,machine,"",0,NULL,0);assert(!r.error);
    /* SYSTEM (uid 0, no session): its own scope, HKLM readable. */
    struct rb_identity alice=f.peer[0];f.peer[0]=(struct rb_identity){.uid=0,.process_generation=1,.machine_sid={1,2,3},.volume=42,.account_generation=1};
    unsigned system;assert(!rb_connect(&broker,1,&system));
    r=w32_call(system,W32R_OPEN,W32R_HKLM,"Software",0x20019,NULL,0);assert(!r.error);
    r=w32_call(system,W32R_CLOSE,r.key,"",0,NULL,0);assert(!r.error);
    assert(!broker.links[system].win32&&s.subject.uid==1000);
    rb_disconnect(&broker,system);f.peer[0]=alice;
    /* The console user logs off; the REMOTE links stay. Bob's REMOTE link
     * cannot take Alice's REMOTE hive; once Alice's REMOTE ends it binds. */
    rb_disconnect(&broker,console);
    r=w32_call(other,W32R_OPEN,W32R_HKCU,"Software\\Bob",0x20019,NULL,0);assert(!r.error&&s.subject.uid==1000);   /* his mount */
    uint32_t kept=r.key;   /* round 3 decision 2: held across both switches below */
    rb_disconnect(&broker,remote);
    /* Bob's mount becomes the primary hive in place (round 2: unmounted, his
     * handles closed); Alice's hive, with nobody on it, becomes a mount and,
     * unused, is committed and unloaded with that request (round 4). */
    r=w32_call(other,W32R_CREATE,W32R_HKCU,"Software\\Bob",0xf003f,NULL,0);assert(!r.error&&r.disposition==2);uint32_t bob=r.key;
    assert(broker.links[other].win32&&!strcmp(s.user_branch,"S-1-5-21-1-2-3-1001")&&s.subject.uid==1001);
    assert(wr_mount_find(&s,"S-1-5-21-1-2-3-1001")<0&&wr_mount_find(&s,"S-1-5-21-1-2-3-1000")<0);
    r=w32_call(other,W32R_QUERY,kept,"",0,NULL,0);assert(!r.error);   /* the handle opened on the mount still works */
    r=w32_call(other,W32R_CLOSE,bob,"",0,NULL,0);assert(!r.error);
    r=w32_call(other,W32R_OPEN,W32R_HKCU,"Software\\Bob",0x20019,NULL,0);assert(!r.error);bob=r.key;
    r=w32_call(other,W32R_CREATE,W32R_HKCU,"Software\\Bob\\Open",0xf003f,NULL,0);assert(!r.error);uint32_t open_write=r.key;
    /* A console logon (interactive) takes the primary hive; round 3 decision
     * 2: Bob's hive becomes a mount in place, every handle of his stays
     * open (round 2: they closed, error 6), his link continues in its own
     * scope, and Alice's hive is loaded again from her own file. */
    f.peer[0].session=2;assert(!rb_connect(&broker,1,&console));
    r=w32_call(console,W32R_OPEN,W32R_HKCU,"Software\\Microsoft\\Windows\\CurrentVersion\\Run",0x20019,NULL,0);assert(!r.error);
    assert(!strcmp(s.user_branch,"S-1-5-21-1-2-3-1000")&&s.subject.uid==1000&&s.subject.session==2);
    assert(!broker.links[other].win32&&wr_mount_find(&s,"S-1-5-21-1-2-3-1001")>=0&&wr_mount_find(&s,"S-1-5-21-1-2-3-1000")<0);
    r=w32_call(other,W32R_QUERY,bob,"",0,NULL,0);assert(!r.error);
    r=w32_call(other,W32R_QUERY,kept,"",0,NULL,0);assert(!r.error);
    r=w32_call(other,W32R_SET,open_write,"",0,"kept",5);assert(!r.error);   /* written through a handle opened before the logon */
    r=w32_call(console,W32R_OPEN,W32R_HKCU,"Software\\Bob",0x20019,NULL,0);assert(r.error==2);   /* never into Alice's */
    assert(!rb_flush(&broker));
    {   unsigned bob_file=hive_named("u000003e9/Settings/Registry/USER.CRG"),alice_file=hive_named("u000003e8/Settings/Registry/USER.CRG");
        assert(bob_file<HIVE_FILES&&alice_file<HIVE_FILES);
        assert(HAS_BYTES(bob_file,"S-1-5-21-1-2-3-1001\\x5cSoftware\\x5cBob\\x5cOpen]\n=00000003:6b65707400"));
        assert(!HAS_BYTES(alice_file,"Software\\x5cBob")&&!HAS_BYTES(bob_file,"S-1-5-21-1-2-3-1000"));
        assert(HAS_BYTES(alice_file,"Run]\n=00000003:7472617900"));   /* Alice's own value survived both switches */
    }
    r=w32_call(other,W32R_CLOSE,open_write,"",0,NULL,0);assert(!r.error);
    r=w32_call(other,W32R_CLOSE,kept,"",0,NULL,0);assert(!r.error);
    /* fx-sshchk decision 3: his own hive, beside Alice's */
    r=w32_call(other,W32R_CLOSE,bob,"",0,NULL,0);assert(!r.error);
    r=w32_call(other,W32R_OPEN,W32R_HKCU,"Software\\Bob",0x20019,NULL,0);assert(!r.error);bob=r.key;
    r=w32_call(other,W32R_QUERY,bob,"",0,NULL,0);assert(!r.error);
    assert(wr_mount_find(&s,"S-1-5-21-1-2-3-1001")>=0&&!broker.links[other].win32);
    r=w32_call(other,W32R_OPEN,W32R_HKLM,"Software",0x20019,NULL,0);assert(!r.error);
    /* fx-sshchk decision 4: a non-SYSTEM caller never gets SYSTEM's rights. The identity is the
     * kernel credential of the link (inspect), never request bytes: Bob after a SYSTEM request,
     * with any request fields, writes neither HKLM nor .DEFAULT nor Alice's hive. */
    {   struct rb_identity bob_identity=f.peer[2];f.peer[2]=(struct rb_identity){.uid=0,.process_generation=1,.machine_sid={1,2,3},.volume=42,.account_generation=1};
        unsigned system2;assert(!rb_connect(&broker,3,&system2));
        r=w32_call(system2,W32R_CREATE,W32R_HKLM,"Software\\BySystem",0xf003f,NULL,0);assert(!r.error);   /* SYSTEM: full rights */
        r=w32_call(system2,W32R_CLOSE,r.key,"",0,NULL,0);assert(!r.error);
        rb_disconnect(&broker,system2);f.peer[2]=bob_identity;
        assert(s.subject.uid==1000&&!strcmp(s.user_branch,"S-1-5-21-1-2-3-1000"));   /* nothing leaks out of the SYSTEM scope */
        r=w32_call(other,W32R_CREATE,W32R_HKLM,"Software\\NotBob",0xf003f,NULL,0);assert(r.error==5);
        r=w32_call(other,W32R_CREATE,W32R_HKU,".DEFAULT\\Software\\NotBob",0xf003f,NULL,0);assert(r.error==5);
        r=w32_call(other,W32R_OPEN,W32R_HKLM,"Software\\BySystem",0xf003f,NULL,0);assert(r.error==5);
        r=w32_call(other,W32R_OPEN,W32R_HKLM,"Software\\BySystem",0x20019,NULL,0);assert(!r.error);   /* reading is anyone's */
        r=w32_call(other,W32R_CLOSE,r.key,"",0,NULL,0);assert(!r.error);
        r=w32_call(other,W32R_OPEN,W32R_HKU,"S-1-5-21-1-2-3-1000",0x20019,NULL,0);assert(r.error==5);
        /* a forged request: no field names a uid; flags, index and type change nothing */
        size_t n=sizeof(struct w32r_request)+sizeof("Software\\Forged")+1;uint8_t *in=calloc(1,n),out[2048];assert(in);
        struct w32r_request q={.version=1,.op=W32R_CREATE,.key=W32R_HKLM,.access=0xf003f,.index=0,.flags=0xffffffffu,.type=0,
                               .path_bytes=sizeof("Software\\Forged"),.name_bytes=1};
        memcpy(in,&q,sizeof(q));memcpy(in+sizeof(q),"Software\\Forged",sizeof("Software\\Forged"));
        size_t used=0;assert(!rb_exchange(&broker,other,RB_WIN32,in,n,out,sizeof(out),&used));free(in);
        struct w32r_reply forged;memcpy(&forged,out,sizeof(forged));assert(forged.error);   /* refused (87 or 5) */
        r=w32_call(other,W32R_OPEN,W32R_HKLM,"Software\\Forged",0x20019,NULL,0);assert(r.error==2);   /* and nothing was created */
        /* an administrator's HKU\<SID> load is refused to Bob as well (not an administrator) */
        r=w32_call(other,W32R_OPEN,W32R_HKU,"S-1-5-21-1-2-3-1002",0x20019,NULL,0);assert(r.error==2||r.error==5);
        assert(wr_mount_find(&s,"S-1-5-21-1-2-3-1002")<0);
    }
    r=w32_call(other,W32R_CLOSE,bob,"",0,NULL,0);assert(!r.error);
    rb_disconnect(&broker,other);
    assert(wr_mount_find(&s,"S-1-5-21-1-2-3-1001")<0);   /* round 4: no session, no handle: unloaded at once (no cache) */
    rb_disconnect(&broker,console);rb_destroy(&broker);wr_destroy(&s);
    memcpy(f.peer,saved,sizeof(saved));
    for(unsigned i=0;i<HIVE_FILES;i++)free(hive_files[i].bytes);
    memset(hive_files,0,sizeof(hive_files));
    puts("fx-sshchk broker: HKCU per user shared by its REMOTE session, another user's REMOTE session in its own mounted hive, SYSTEM in .DEFAULT, a console logon demotes the previous user's hive in place (handles stay open, round 3) and promotes a mounted one in place, no SYSTEM rights for a non-SYSTEM link PASS");
}
/* fx-w32fix round 2 (lead decision 2): how often the broker commits hives.
 * (A) the console user's programs, one registry link each (ntdll keeps one
 * per process), each writing its HKCU key and exiting: until this round each
 * link close committed every dirty hive (wr_exit -> wr_flush). (B) another
 * user's SSH session whose commands each open their own link: round 4
 * committed and unloaded that user's hive at every command and read it back
 * for the next, though Windows keeps a logged-on user's hive loaded until
 * logoff. Built with -DW32FIX_HEAD against the previous broker it reports
 * the old figures without asserting them. */
static uint32_t live_sessions[4];static unsigned session_queries;
static int fake_session_live(void *p,uint32_t session)
{ (void)p;session_queries++;for(unsigned i=0;i<4;i++)if(live_sessions[i]==session)return 1;return 0; }
static void w32fix_commit_cases(void)
{
    struct rb_identity saved[3];memcpy(saved,f.peer,sizeof(saved));
    f.peer[0]=(struct rb_identity){.uid=1000,.session=1,.interactive=1,.process_generation=1,.machine_sid={1,2,3},.volume=42,.account_generation=1,.groups={545},.group_count=1};
    strcpy(f.peer[0].profile,"/Windows/Profiles/u000003e8");strcpy(f.peer[0].name,"Alice");
    f.peer[1]=f.peer[0];f.peer[1].process_generation=2;   /* Alice's programs, one link each */
    f.peer[2]=f.peer[0];f.peer[2].uid=1001;f.peer[2].session=6;f.peer[2].interactive=0;
    strcpy(f.peer[2].profile,"/Windows/Profiles/u000003e9");strcpy(f.peer[2].name,"Bob");
    memset(live_sessions,0,sizeof(live_sessions));live_sessions[0]=1;live_sessions[1]=6;
    struct wr_server s;struct wr_io io={NULL,hive_read,hive_write,hive_patch,hive_sync,hive_log};assert(wr_init_secure(&s,&io,0));
    struct rb_authority a=authority();
#ifndef W32FIX_HEAD
    a.session_live=fake_session_live;
#else
    (void)fake_session_live;
#endif
    struct rb_storage storage={.context=&f,.read=storage_read,.write=storage_write};
    assert(!rb_init(&broker,&a,&storage,&s));
    uint64_t now=1000;assert(!rb_tick(&broker,now));
    unsigned desktop;assert(!rb_connect(&broker,1,&desktop));
    struct w32r_reply r=w32_call(desktop,W32R_OPEN,W32R_HKCU,"",0x20019,NULL,0);assert(!r.error);   /* the logon binds and commits once */
    r=w32_call(desktop,W32R_CLOSE,r.key,"",0,NULL,0);assert(!r.error);
    unsigned truncations=hive_truncations,base=hive_writes;
    for(unsigned p=0;p<5;p++){
        now+=300;assert(!rb_tick(&broker,now));
        unsigned link;assert(!rb_connect(&broker,2,&link));
        char path[64];snprintf(path,sizeof(path),"Software\\Game%u",p);
        r=w32_call(link,W32R_CREATE,W32R_HKCU,path,0xf003f,NULL,0);assert(!r.error);uint32_t key=r.key;
        for(unsigned v=0;v<3;v++){char data[8];snprintf(data,sizeof(data),"v%u",v);r=w32_call(link,W32R_SET,key,"",0,data,3);assert(!r.error);}
        r=w32_call(link,W32R_CLOSE,key,"",0,NULL,0);assert(!r.error);
        rb_disconnect(&broker,link);
    }
    unsigned a_close=hive_writes-base;base=hive_writes;
    now+=2000;assert(!rb_tick(&broker,now));unsigned a_lazy=hive_writes-base;
    /* (B) Bob's SSH session: five commands, one link each */
    unsigned reads=hive_reads;base=hive_writes;
    for(unsigned c=0;c<5;c++){
        now+=300;assert(!rb_tick(&broker,now));
        unsigned link;assert(!rb_connect(&broker,3,&link));
        char path[64];snprintf(path,sizeof(path),"Software\\Cmd%u",c);
        r=w32_call(link,W32R_CREATE,W32R_HKCU,path,0xf003f,NULL,0);assert(!r.error);uint32_t key=r.key;
        r=w32_call(link,W32R_SET,key,"",0,"ok",3);assert(!r.error);
        r=w32_call(link,W32R_CLOSE,key,"",0,NULL,0);assert(!r.error);
        rb_disconnect(&broker,link);
    }
    unsigned b_close=hive_writes-base,b_reads=hive_reads-reads;int b_loaded=wr_mount_find(&s,"S-1-5-21-1-2-3-1001")>=0;
    base=hive_writes;now+=2000;assert(!rb_tick(&broker,now));unsigned b_lazy=hive_writes-base;
    int b_kept=wr_mount_find(&s,"S-1-5-21-1-2-3-1001")>=0;
    live_sessions[1]=0;base=hive_writes;now+=1000;assert(!rb_tick(&broker,now));   /* Bob logs off */
    unsigned b_logoff=hive_writes-base;int b_after=wr_mount_find(&s,"S-1-5-21-1-2-3-1001")>=0;
    unsigned bob=hive_named("u000003e9/Settings/Registry/USER.CRG");
    printf("fx-w32fix round 2 hive commits: console user's 5 programs: %u commits at link close, %u by the lazy flush; "
           "Bob's 5 SSH commands: %u commits and %u hive reads during them, loaded after them=%d, lazy flush %u, kept=%d, "
           "logoff %u commits, loaded after logoff=%d; truncating writes %u; session queries %u\n",
           a_close,a_lazy,b_close,b_reads,b_loaded,b_lazy,b_kept,b_logoff,b_after,hive_truncations-truncations,session_queries);
#ifndef W32FIX_HEAD
    assert(a_close==0&&a_lazy==1);   /* one commit of Alice's hive for all five programs */
    assert(b_close==0&&b_loaded&&b_lazy==1&&b_kept&&b_logoff==0&&!b_after);
    assert(b_reads==4);   /* one load: his profile's two slots (absent), then the default user profile's */
    assert(hive_truncations==truncations);
    assert(bob<HIVE_FILES&&HAS_BYTES(bob,"Software\\x5cCmd0]")&&HAS_BYTES(bob,"Software\\x5cCmd4]"));
    assert(session_queries>=1&&session_queries<=4);   /* at most one a second while the session lives */
#else
    (void)bob;
#endif
    rb_disconnect(&broker,desktop);rb_destroy(&broker);wr_destroy(&s);
    memcpy(f.peer,saved,sizeof(saved));
    for(unsigned i=0;i<HIVE_FILES;i++)free(hive_files[i].bytes);
    memset(hive_files,0,sizeof(hive_files));
    puts("fx-w32fix round 2 broker: no commit when a link closes, a logged-on user's hive kept loaded for the session and committed by the lazy flush, unloaded at logoff PASS");
}
/* fx-w32fix round 3 (lead decision 1): the broker's hive commits wait while
 * requests flow, as w32srv's directory checkpoint does: an installer that
 * writes its HKCU key every second with a native read between (Half-Life's
 * 315 requests on one link, 13.8 s of service time) pays one commit per
 * WR_DIRECTORY_CAP instead of one every 2 s, and the rest is committed
 * WR_DIRECTORY_QUIET after its last request. Native requests count as
 * activity too (rb_exchange marks request_at). */
static void w32fix_flow_cases(void)
{
    struct rb_identity saved=f.peer[0];
    f.peer[0]=(struct rb_identity){.uid=1000,.session=1,.interactive=1,.process_generation=1,.machine_sid={1,2,3},.volume=42,.account_generation=1,.groups={545},.group_count=1};
    strcpy(f.peer[0].profile,"/Windows/Profiles/u000003e8");strcpy(f.peer[0].name,"Alice");
    struct wr_server s;struct wr_io io={NULL,hive_read,hive_write,hive_patch,hive_sync,hive_log};assert(wr_init_secure(&s,&io,0));
    struct rb_authority a=authority();struct rb_storage storage={.context=&f,.read=storage_read,.write=storage_write};
    assert(!rb_init(&broker,&a,&storage,&s));
    assert(!rb_tick(&broker,1000));
    unsigned link;assert(!rb_connect(&broker,1,&link));
    struct w32r_reply r=w32_call(link,W32R_CREATE,W32R_HKCU,"Software\\Valve\\Half-Life",0xf003f,NULL,0);assert(!r.error);uint32_t key=r.key;
    assert(!rb_flush(&broker)&&!s.hive[1].dirty);
    uint8_t native[32]={0},out[64];size_t used=0;rb_put32(native,1);rb_put32(native+4,RB_SYSTEM);
    unsigned base=hive_writes,commits=0,old_rule=0;uint64_t dirty_from=0,old_from=0,last=0;
    for(uint64_t now=2000;now<=26000;now+=500){
        unsigned before=hive_writes;assert(!rb_tick(&broker,now));
        if(hive_writes!=before){
            assert(hive_writes==before+1&&!s.hive[1].dirty&&dirty_from&&now-dirty_from==WR_DIRECTORY_CAP);
            commits++;dirty_from=0;
        }
        if(now%1000){assert(!rb_exchange(&broker,link,RB_NATIVE_READ,native,32,out,sizeof(out),&used));}   /* a native read holds it off too */
        else{
            char data[24];snprintf(data,sizeof(data),"%llu",(unsigned long long)now);
            r=w32_call(link,W32R_SET,key,"",0,data,(uint32_t)strlen(data)+1);assert(!r.error&&s.hive[1].dirty);
            if(!dirty_from)dirty_from=now;
            if(!old_from)old_from=now;
        }
        if(old_from&&now-old_from>=2000){old_rule++;old_from=0;}   /* the former rule: 2000 ms after the first change */
        last=now;
    }
    assert(commits==2&&hive_writes==base+2&&s.hive[1].dirty);
    assert(wr_hive_deadline(&s)==last+WR_DIRECTORY_QUIET);
    assert(!rb_tick(&broker,last+WR_DIRECTORY_QUIET-1)&&hive_writes==base+2&&s.hive[1].dirty);
    assert(!rb_tick(&broker,last+WR_DIRECTORY_QUIET)&&hive_writes==base+3&&!s.hive[1].dirty);
    assert(old_rule>=4*commits);
    printf("fx-w32fix round 3 broker hive flow: a Win32 write a second and a native read between for 24 s -> %u commits "
           "(the former 2000 ms rule: %u), then one %u ms after the last request; cap %u ms PASS\n",commits,old_rule,WR_DIRECTORY_QUIET,WR_DIRECTORY_CAP);
    rb_disconnect(&broker,link);rb_destroy(&broker);wr_destroy(&s);
    for(unsigned i=0;i<HIVE_FILES;i++)free(hive_files[i].bytes);
    memset(hive_files,0,sizeof(hive_files));
    f.peer[0]=saved;
}
/* fx-gamesquit round 2 (lead decision 2): the link is the token. With the
 * production authority's live check the caller's identity is checked when
 * the link opens (inspect: in production a QUERY_PEER pair and an ACCOUNTS
 * lookup) and kept; each request confirms the peer only (one QUERY_PEER).
 * The Half-Life launcher replay below counts both per request on the same
 * Win32 sequence with and without the live check (hl.exe on the trial
 * machine: 6.2 s blocked on REGISTRY at start, upd12n boot 57). */
static unsigned inspect_calls,live_calls;static int inspect_disabled;
static int counting_inspect(void *p,uintptr_t lease,struct rb_identity *out)
{inspect_calls++;if(inspect_disabled)return -EACCES;return inspect(p,lease,out);}
static int counting_live(void *p,uintptr_t lease){struct boundary *b=p;live_calls++;return !lease||lease>3||!b->live[lease-1]?-ESRCH:0;}
struct replay_cost { unsigned requests,inspects,lives; };
static struct replay_cost hl_replay(int with_live)
{
    struct rb_identity saved[3];memcpy(saved,f.peer,sizeof(saved));
    f.peer[0]=(struct rb_identity){.uid=1000,.session=1,.interactive=1,.process_generation=1,.machine_sid={1,2,3},.volume=42,
                                   .account_generation=1,.groups={545},.group_count=1};
    strcpy(f.peer[0].profile,"/Windows/Profiles/u000003e8");strcpy(f.peer[0].name,"Alice");
    struct wr_server s;struct wr_io io={NULL,hive_read,hive_write,hive_patch,hive_sync,hive_log};assert(wr_init_secure(&s,&io,0));
    struct rb_authority a=authority();a.inspect=counting_inspect;if(with_live)a.live=counting_live;
    struct rb_storage storage={.context=&f,.read=storage_read,.write=storage_write};
    assert(!rb_init(&broker,&a,&storage,&s));
    inspect_calls=live_calls=0;struct replay_cost c={0};
    unsigned slot;assert(!rb_connect(&broker,1,&slot));
    /* hl.exe's launcher: its settings key (created on a first run), the
     * settings written back, many queries of its values, machine keys read. */
    struct w32r_reply r=w32_call(slot,W32R_CREATE,W32R_HKCU,"Software\\Valve\\Half-Life\\Settings",0xf003f,NULL,0);c.requests++;
    assert(!r.error);uint32_t settings=r.key;
    for(unsigned i=0;i<16;i++){r=w32_call(slot,W32R_SET,settings,"",0,"640",4);c.requests++;assert(!r.error);}
    for(unsigned i=0;i<400;i++){r=w32_call(slot,W32R_QUERY,settings,"",0,NULL,0);c.requests++;assert(!r.error);}
    for(unsigned i=0;i<60;i++){
        r=w32_call(slot,W32R_OPEN,W32R_HKLM,"Software",0x20019,NULL,0);c.requests++;assert(!r.error);
        uint32_t k=r.key;r=w32_call(slot,W32R_CLOSE,k,"",0,NULL,0);c.requests++;assert(!r.error);
    }
    r=w32_call(slot,W32R_CLOSE,settings,"",0,NULL,0);c.requests++;assert(!r.error);
    c.inspects=inspect_calls;c.lives=live_calls;
    rb_disconnect(&broker,slot);rb_destroy(&broker);wr_destroy(&s);
    memcpy(f.peer,saved,sizeof(saved));
    for(unsigned i=0;i<8;i++)free(hive_files[i].bytes);
    memset(hive_files,0,sizeof(hive_files));
    return c;
}
static void token_cases(void)
{
    struct replay_cost before=hl_replay(0),after=hl_replay(1);
    printf("COST fx-gamesquit HL launcher replay: %u Win32 registry requests; per-call checks %u inspects (%.2f/request: "
           "%.2f ACCOUNTS lookups and %.2f QUERY_PEER in production) -> link token %u inspect (the opening check) + %u live checks "
           "(%.2f QUERY_PEER/request, 0 ACCOUNTS)\n",before.requests,before.inspects,(double)before.inspects/before.requests,
           (double)before.inspects/before.requests,2.0*before.inspects/before.requests,after.inspects,after.lives,
           (double)after.lives/after.requests);
    /* fx-gamesquit round 3 (lead decision 2): one check per request, when it
     * begins; no re-check after the operation or per storage I/O (round 2
     * measured 2.04 inspects per request here with them). */
    assert(before.requests==after.requests&&before.inspects==before.requests+1&&!before.lives);
    assert(after.inspects==1&&after.lives==after.requests);
    /* The token keeps the rights the link was opened with (an NT access
     * token is fixed for the process): Alice made an administrator after the
     * open still cannot write HKLM on that link; a new link can. */
    struct rb_identity saved[3];memcpy(saved,f.peer,sizeof(saved));
    f.peer[0]=(struct rb_identity){.uid=1000,.session=1,.interactive=1,.process_generation=1,.machine_sid={1,2,3},.volume=42,
                                   .account_generation=1,.groups={545},.group_count=1};
    strcpy(f.peer[0].profile,"/Windows/Profiles/u000003e8");strcpy(f.peer[0].name,"Alice");
    struct wr_server s;struct wr_io io={NULL,hive_read,hive_write,hive_patch,hive_sync,hive_log};assert(wr_init_secure(&s,&io,0));
    struct rb_authority a=authority();a.inspect=counting_inspect;a.live=counting_live;
    struct rb_storage storage={.context=&f,.read=storage_read,.write=storage_write};
    assert(!rb_init(&broker,&a,&storage,&s));
    unsigned plain,admin;assert(!rb_connect(&broker,1,&plain));
    f.peer[0].groups[0]=544;
    struct w32r_reply r=w32_call(plain,W32R_CREATE,W32R_HKLM,"Software\\Token",0xf003f,NULL,0);assert(r.error==5);
    assert(!rb_connect(&broker,1,&admin));
    r=w32_call(admin,W32R_CREATE,W32R_HKLM,"Software\\Token",0xf003f,NULL,0);assert(!r.error);
    r=w32_call(admin,W32R_CLOSE,r.key,"",0,NULL,0);assert(!r.error);
    /* A disabled account is refused when a link opens; ACCOUNTS disables an
     * account only after its sessions ended, which ends their links: the
     * next request of a link whose peer is gone is refused, no account read. */
    inspect_disabled=1;unsigned refused;assert(rb_connect(&broker,1,&refused)==-EACCES);inspect_disabled=0;
    unsigned inspects=inspect_calls;f.live[0]=0;
    size_t n=sizeof(struct w32r_request)+sizeof("Software")+1,used=0;uint8_t *in=calloc(1,n),out[2048];assert(in);
    struct w32r_request q={.version=1,.op=W32R_OPEN,.key=W32R_HKLM,.access=0x20019,.path_bytes=sizeof("Software"),.name_bytes=1};
    memcpy(in,&q,sizeof(q));memcpy(in+sizeof(q),"Software",sizeof("Software"));
    assert(rb_exchange(&broker,plain,RB_WIN32,in,n,out,sizeof(out),&used)==-ESRCH&&inspect_calls==inspects);free(in);
    f.live[0]=1;
    rb_disconnect(&broker,plain);rb_disconnect(&broker,admin);rb_destroy(&broker);wr_destroy(&s);
    for(unsigned i=0;i<8;i++)free(hive_files[i].bytes);
    memset(hive_files,0,sizeof(hive_files));
    /* The commit point of a machine root still checks the account then: an
     * administrator demoted after opening the link is refused at COMMIT. */
    f.peer[0].groups[0]=544;
    struct rb_storage st={.context=&f,.read=storage_read,.write=storage_write};assert(!rb_init(&broker,&a,&st,NULL));
    struct reg_root *root=reg_open_root_at("System","/caller-cannot-select-authority");assert(root);
    unsigned writes=f.writes;assert(!reg_set_int32(root,"System\\Token","value",1)&&f.writes==writes+1);
    inspects=inspect_calls;f.peer[0].groups[0]=545;
    assert(reg_set_int32(root,"System\\Token","value",2)==-1&&errno==EACCES&&f.writes==writes+1&&inspect_calls>inspects);
    reg_close_root(root);rb_destroy(&broker);
    memcpy(f.peer,saved,sizeof(saved));
    puts("fx-gamesquit broker token: identity checked when the link opens and kept (rights fixed for the link, a new link sees the change), "
         "a dead peer refused without an account read, a disabled account refused at open, machine-root COMMIT re-checked PASS");
}
static int jr_read(void *p,unsigned s,uint32_t uid,uint8_t **out,size_t *n){struct boundary *b=p;(void)s;(void)uid;if(!b->journal)return -ENOENT;*out=malloc(b->journal_size);assert(*out);memcpy(*out,b->journal,b->journal_size);*n=b->journal_size;return 0;}
static int jr_write(void *p,unsigned s,uint32_t uid,const void *v,size_t n){struct boundary *b=p;(void)s;(void)uid;if(++b->step==b->cut)return -EIO;uint8_t *data=malloc(n);assert(data);memcpy(data,v,n);free(b->journal);b->journal=data;b->journal_size=n;return 0;}
static int account(void *p,uint32_t uid,struct rb_identity *c,int *enabled){struct boundary *b=p;*c=b->peer[0];c->uid=uid;c->account_generation=7;if(b->demoted){c->groups[0]=545;c->group_count=1;}*enabled=!b->deleted;return 0;}
static int authorize(void *p,uintptr_t lease,const struct rb_identity *c,unsigned scope,uint8_t *job,int replay){struct boundary *b=p;(void)lease;(void)c;(void)scope;if(replay&&b->replaced)return -ESTALE;if(!replay){memset(job+112,0x55,80);}else for(unsigned i=112;i<192;i++)assert(job[i]==0x55);return 0;}
static int apply(void *p,uintptr_t lease,const uint8_t *j){struct boundary *b=p;(void)lease;(void)j;b->applies=1;return 0;}
static int launch(void *p,uintptr_t lease,const uint8_t *j){struct boundary *b=p;(void)j;assert(lease>=1&&lease<=3&&b->live[lease-1]);assert(rb_get32(j+24)==b->peer[lease-1].uid);b->launches++;return b->launch_fail?-EIO:0;}
static int quarantine(void *p){((struct boundary *)p)->quarantines++;return 0;}
static struct rj_backend backend(void){return (struct rj_backend){&f,jr_read,jr_write,account,authorize,apply,launch,quarantine};}
static void restart_cases(void){
    struct rb_authority a=authority();struct rj_backend b=backend();struct rj_queue q;uint32_t sid[]={1,2,3};uint64_t id;
    /* fx-instacc round 5 (D10): admitted in an earlier boot (1); the queue's owner sets the current one (9).
     * A record without admission epochs (hold 0/0) is a rounds 2-3 record and never runs unmigrated. */
    struct rj_spec spec={.kind=RJ_PROGRAM,.mask=1,.source="",.target="",.executable="/Games/start.exe",.arguments="",.cwd="/Games",.hold_boot=1};
    assert(!rj_open(&q,&a,&b,RJ_PERSONAL,1000,sid,42));q.boot=9;assert(!rj_admit(&q,1,&spec,&id));
    f.live[0]=0;assert(rj_replay(&q,1,id)==-ESRCH);assert(rj_replay(&q,2,id)==-EACCES&&f.launches==0);
    rj_close(&q);f.live[0]=1;f.peer[0].session=11;f.launch_fail=1;
    assert(!rj_open(&q,&a,&b,RJ_PERSONAL,1000,sid,42));q.boot=9;assert(rj_replay(&q,1,id)==-EIO&&f.launches==1);
    rj_close(&q);assert(!rj_open(&q,&a,&b,RJ_PERSONAL,1000,sid,42));q.boot=9;
    assert(rj_replay(&q,1,id)==-EAGAIN&&f.launches==1);assert(rj_reconcile(&q,2,id,1)==-EACCES);
    assert(!rj_reconcile(&q,1,id,1));assert(!rj_replay(&q,1,id)&&f.launches==1);
    {   /* fx-instacc round 3: "it did not finish, run it again" (completed 2) */
        uint64_t again=0;assert(!rj_admit(&q,1,&spec,&again));f.launch_fail=1;
        assert(rj_replay(&q,1,again)==-EIO&&f.launches==2);f.launch_fail=0;rj_close(&q);
        assert(!rj_open(&q,&a,&b,RJ_PERSONAL,1000,sid,42));q.boot=9;assert(rj_replay(&q,1,again)==-EAGAIN&&f.launches==2);
        assert(rj_reconcile(&q,1,again,3)==-EINVAL&&rj_reconcile(&q,2,again,2)==-EACCES&&rj_reconcile(&q,1,id,2)==-EINVAL);
        unsigned n=rj_count(&q);assert(!rj_reconcile(&q,1,again,2)&&rj_count(&q)==n+1);
        const uint8_t *old=NULL,*fresh=rj_job(&q,n);for(unsigned i=0;i<n;i++)if(rb_get64(rj_job(&q,i))==again)old=rj_job(&q,i);
        assert(old&&rb_get32(old+RJ_JOB_STATE)==RJ_CANCELLED&&rb_get32(fresh+RJ_JOB_STATE)==RJ_PREPARED);
        uint64_t requeued=rb_get64(fresh);assert(requeued>again&&rb_get32(fresh+RJ_JOB_UID)==1000&&rb_get32(fresh+28)==11);
        assert(!memcmp(fresh+RJ_JOB_PROOF,old+RJ_JOB_PROOF,RJ_PROOF_BYTES)&&!strcmp(rj_string(fresh,2),"/Games/start.exe"));
        assert(rj_reconcile(&q,1,again,2)==-EINVAL);rj_close(&q);   /* once: a repeat finds no HANDED job */
        assert(!rj_open(&q,&a,&b,RJ_PERSONAL,1000,sid,42));q.boot=9;   /* sealed and valid after reopening */
        assert(!rj_replay(&q,1,again)&&f.launches==2);assert(!rj_replay(&q,1,requeued)&&f.launches==3);
        puts("fx-instacc round 3 rj_reconcile: run again re-queues the uncertain job once (new id, proof kept, old cancelled), initiator only PASS");
        {   /* fx-instacc round 5 (D10): an epoch-less (rounds 2-3) record runs only after its migration, which
             * holds it to another logon session; the re-queued job above carried RUN_AGAIN */
            const uint8_t *rq=NULL;for(unsigned i=0;i<rj_count(&q);i++)if(rb_get64(rj_job(&q,i))==requeued)rq=rj_job(&q,i);
            assert(rq&&(rb_get32(rq+RJ_JOB_FLAGS)&RJ_FLAG_RUN_AGAIN)&&!rb_get32(rq+RJ_JOB_HOLD_BOOT));
            struct rj_spec legacy=spec;legacy.hold_boot=0;uint64_t old_id=0;unsigned migrated=0;
            assert(!rj_admit(&q,1,&legacy,&old_id)&&rj_replay(&q,1,old_id)==-EBUSY&&f.launches==3);
            q.boot=0;assert(rj_migrate(&q,0,11,&migrated)==-EAGAIN&&!migrated);q.boot=9;   /* no boot, no migration */
            assert(!rj_migrate(&q,9,11,&migrated)&&migrated==1);
            assert(!rj_migrate(&q,9,11,&migrated)&&!migrated);                             /* once */
            assert(rj_replay(&q,1,old_id)==-EBUSY);                                        /* this logon session: held */
            q.boot=10;assert(!rj_replay(&q,1,old_id)&&f.launches==4);q.boot=9;
            assert(!rj_acknowledge(&q,1,old_id,1));
            puts("fx-instacc round 5 journal epochs: unknown boot runs nothing, an epoch-less record waits for its migration "
                 "(held to another logon session), RUN_AGAIN marks the initiator's re-queue PASS");
        }
    }
    assert(!rj_quarantine(&q)&&f.quarantines==1);rj_close(&q);free(f.journal);f.journal=NULL;
    f.launch_fail=0;assert(!rj_open(&q,&a,&b,RJ_MACHINE,0,sid,42));q.boot=9;
    f.peer[0].groups[0]=545;assert(rj_admit(&q,1,&spec,&id)==-EACCES);
    f.peer[0].groups[0]=544;assert(!rj_admit(&q,1,&spec,&id));
    f.demoted=1;assert(rj_replay(&q,1,id)==-EACCES);f.demoted=0;
    f.deleted=1;assert(rj_replay(&q,1,id)==-ENOENT);assert(!rj_cancel_deleted(&q));f.deleted=0;
    assert(!rj_replay(&q,1,id));assert(!rj_admit(&q,1,&spec,&id));
    f.replaced=1;assert(rj_replay(&q,1,id)==-ESTALE);f.replaced=0;
    /* fx-instacc round 4 (finding 8): a re-approved job runs at the next start (the owner sets q.boot,
     * the kernel's boot counter); no re-approval without a known boot */
    f.peer[1].groups[0]=544;uint64_t approved=0;q.boot=0;assert(rj_reapprove(&q,2,id,&approved)==-EAGAIN);
    /* fx-instacc round 5 (D10): an unknown boot runs nothing, an epoch-less legacy record included */
    assert(rj_replay(&q,1,id)==-EBUSY);
    q.boot=5;assert(!rj_reapprove(&q,2,id,&approved)&&approved>id);
    assert(rj_replay(&q,1,approved)==-EACCES);assert(rj_replay(&q,2,approved)==-EBUSY);   /* this boot: held */
    q.boot=6;assert(!rj_replay(&q,2,approved));
    /* finding 3: the launch left the job HANDED until its acknowledgement */
    assert(rj_acknowledge(&q,1,approved,1)==-EACCES&&rj_acknowledge(&q,2,approved,2)==-EINVAL);
    assert(!rj_acknowledge(&q,2,approved,1)&&rj_acknowledge(&q,2,approved,1)==-EINVAL);
    f.peer[1].groups[0]=545;
    rj_close(&q);free(f.journal);f.journal=NULL;
    /* Cut at PREPARED/APPLY_REQUIRED/APPLIED/COMPLETE persistence, reopen and
     * resume as Alice, never Bob. File callback is receipt-idempotent. */
    spec.kind=RJ_FILE;spec.source="/Games/a";spec.target="/Games/b";spec.executable="";
    for(unsigned cut=1;cut<=4;cut++){
        f.cut=cut;f.step=0;f.applies=0;
        assert(!rj_open(&q,&a,&b,RJ_PERSONAL,1000,sid,42));q.boot=9;
        int e=rj_admit(&q,1,&spec,&id);if(!e)e=rj_replay(&q,1,id);assert(e==-EIO);rj_close(&q);
        f.cut=0;assert(!rj_open(&q,&a,&b,RJ_PERSONAL,1000,sid,42));q.boot=9;
        if(cut>1){assert(rj_replay(&q,2,id)==-EACCES);assert(!rj_replay(&q,1,id)&&f.applies==1);}
        rj_close(&q);free(f.journal);f.journal=NULL;
    }
    assert(!rj_open(&q,&a,&b,RJ_PERSONAL,1000,sid,42));q.boot=9;
    for(unsigned i=0;i<RJ_JOBS;i++)assert(!rj_admit(&q,1,&spec,&id));
    unsigned before=f.step;assert(rj_admit(&q,1,&spec,&id)==-ENOSPC&&f.step==before);
    rj_close(&q);f.journal[80]^=1;assert(rj_open(&q,&a,&b,RJ_PERSONAL,1000,sid,42)==-EIO);f.journal[80]^=1;
    rb_put32(f.journal+8,1);assert(rj_open(&q,&a,&b,RJ_PERSONAL,1000,sid,42)==-EIO);
    free(f.journal);f.journal=NULL;
    puts("H07 restart: Alice/Bob, demotion/deletion, replacement, crash phases, uncertain HANDED, quarantine PASS");
}
/* fx-instacc round 2: rj_admit_batch, rj_maintain, rj_cancel, rj_compact. */
static int apply_errors[8],authorize_refuse=-1;static unsigned apply_calls;
static int m_authorize(void *p,uintptr_t lease,const struct rb_identity *c,unsigned scope,uint8_t *job,int replay)
{(void)p;(void)c;(void)scope;if(!replay){if((int)rb_get64(job+40)==authorize_refuse)return -EACCES;memset(job+112,0x55,80);return 0;}
 if(rb_get32(job+12)==RJ_FILE)assert(!lease);   /* file work: the broker's maintenance only */
 for(unsigned i=112;i<192;i++)assert(job[i]==0x55);return 0;}
static int m_apply(void *p,uintptr_t lease,const uint8_t *j){(void)p;assert(!lease);uint64_t k=rb_get64(j+40);apply_calls++;return k<8?apply_errors[k]:0;}
static void maintenance_cases(void)
{
    struct rb_authority a=authority();struct rj_backend b={&f,jr_read,jr_write,account,m_authorize,m_apply,launch,quarantine};
    struct rj_queue q;uint32_t sid[]={1,2,3};uint64_t ids[8];f.peer[0].groups[0]=544;
    assert(!rj_open(&q,&a,&b,RJ_MACHINE,0,sid,42));q.boot=9;
    struct rj_spec specs[5];memset(specs,0,sizeof(specs));
    for(unsigned i=0;i<5;i++){specs[i]=(struct rj_spec){.kind=i<4?RJ_FILE:RJ_PROGRAM,.mask=1,.phase=i<4?1:3,.registry_generation=i,
        .source=i<4?"/WINDOWS/a":"",.target=i<4?"/WINDOWS/b":"",.executable=i<4?"":"/WINDOWS/x.exe",.arguments=i<4?"":"x.exe",.cwd=i<4?"":"/WINDOWS",
        .hold_boot=1};   /* fx-instacc round 5 (D10): admission epochs */
        memset(specs[i].registry_identity,i<2?0xa1:0xb2,32);}
    /* all or none: one refused job leaves the journal untouched, nothing written */
    unsigned step=f.step;authorize_refuse=2;assert(rj_admit_batch(&q,1,specs,5,ids)==-EACCES&&!rj_count(&q)&&f.step==step);authorize_refuse=-1;
    f.peer[1].role=7;f.peer[1].groups[0]=544;assert(rj_admit_batch(&q,2,specs,5,ids)==-EACCES&&!rj_count(&q));   /* w32srv: never machine admission */
    f.peer[1].role=0;f.peer[1].groups[0]=545;
    assert(!rj_admit_batch(&q,1,specs,5,ids)&&rj_count(&q)==5&&f.step==step+1);   /* one seal */
    for(unsigned i=1;i<5;i++)assert(ids[i]==ids[0]+i);
    /* a transient error leaves its job and defers the later job of the same input; a replacement cancels */
    apply_errors[0]=-EIO;apply_errors[3]=-ESTALE;struct rj_maintenance m;
    assert(!rj_maintain(&q,&m));
    assert(m.applied==1&&m.failed==1&&m.deferred==1&&m.cancelled==1&&m.programs==1&&m.error==-EIO&&!m.held);
    assert(rb_get32(rj_job(&q,0)+RJ_JOB_STATE)==RJ_APPLY_REQUIRED&&rb_get32(rj_job(&q,1)+RJ_JOB_STATE)==RJ_PREPARED&&
           rb_get32(rj_job(&q,2)+RJ_JOB_STATE)==RJ_COMPLETE&&rb_get32(rj_job(&q,3)+RJ_JOB_STATE)==RJ_CANCELLED);
    rj_close(&q);assert(!rj_open(&q,&a,&b,RJ_MACHINE,0,sid,42));q.boot=9;   /* the next start resumes */
    apply_errors[0]=0;apply_errors[3]=0;unsigned calls=apply_calls;
    assert(!rj_maintain(&q,&m)&&m.applied==2&&!m.failed&&apply_calls==calls+2);
    /* a demoted initiator's file work is held (rj_reapprove), never applied; ACCOUNTS down stops the pass */
    assert(!rj_admit_batch(&q,1,specs,1,ids));f.demoted=1;calls=apply_calls;
    assert(!rj_maintain(&q,&m)&&m.held==1&&apply_calls==calls);f.demoted=0;
    /* cancel: a PREPARED program job; a HANDED one is reconciled, never cancelled */
    uint64_t program=rb_get64(rj_job(&q,4));assert(!rj_cancel(&q,program)&&rb_get32(rj_job(&q,4)+RJ_JOB_STATE)==RJ_CANCELLED);
    assert(!rj_admit_batch(&q,1,specs+4,1,ids));f.peer[0].groups[0]=544;
    assert(!rj_replay(&q,1,ids[0]));assert(rj_cancel(&q,ids[0])==-EBUSY);   /* HANDED (fx-instacc round 4) */
    assert(!rj_acknowledge(&q,1,ids[0],1));assert(rj_cancel(&q,ids[0])==-EBUSY);   /* COMPLETE */
    /* compact: COMPLETE records leave, CANCELLED stay until space is needed, ids keep increasing */
    unsigned before=rj_count(&q);assert(!rj_compact(&q,0));
    for(unsigned i=0;i<rj_count(&q);i++){unsigned st=rb_get32(rj_job(&q,i)+RJ_JOB_STATE);assert(st!=RJ_COMPLETE);
        if(i)assert(rb_get64(rj_job(&q,i))>rb_get64(rj_job(&q,i-1)));}
    unsigned kept=rj_count(&q);assert(kept<before&&kept==3);   /* 2 cancelled + 1 held */
    assert(!rj_compact(&q,RJ_JOBS-1)&&rj_count(&q)==1);          /* evidence dropped oldest first for space */
    rj_close(&q);assert(!rj_open(&q,&a,&b,RJ_MACHINE,0,sid,42)&&rj_count(&q)==1);q.boot=9;
    uint64_t last=rb_get64(rj_job(&q,0));assert(!rj_admit_batch(&q,1,specs,1,ids)&&ids[0]>last);   /* never reused */
    /* overflow before persistence */
    step=f.step;struct rj_spec many[RJ_JOBS];for(unsigned i=0;i<RJ_JOBS;i++)many[i]=specs[0];uint64_t many_ids[RJ_JOBS];
    assert(rj_admit_batch(&q,1,many,RJ_JOBS-1,many_ids)==-ENOSPC&&f.step==step&&rj_count(&q)==2);
    rj_close(&q);free(f.journal);f.journal=NULL;
    puts("fx-instacc restart journal: batch all-or-none with one seal, w32srv refused, maintenance applied/held/cancelled/failed+deferred and resumed, cancel, compaction without id reuse, overflow PASS");
}
int main(void){
    setvbuf(stdout,NULL,_IONBF,0);
    for(unsigned i=0;i<3;i++){f.live[i]=1;f.peer[i]=(struct rb_identity){.uid=1000+i,.session=1+i,.groups={545},.group_count=1,.process_generation=1,.machine_sid={1,2,3},.volume=42,.account_generation=1};}
    for(unsigned i=0;i<2;i++){struct rt *t=reg_tree_new(i?"Programs":"System");assert(t);f.roots[i]=reg_serialise(t,NULL,&f.lengths[i]);assert(f.roots[i]);reg_tree_free(t);}
    struct rb_authority a=authority();struct rb_storage s={.context=&f,.read=storage_read,.write=storage_write};
#ifdef W32FIX_HEAD
    (void)a;(void)s;w32fix_commit_cases();return 0;
#endif
    assert(!rb_init(&broker,&a,&s,NULL));native_cases();native_games_cases();win32_cases();rb_destroy(&broker);native_profile_cases();remote_session_cases();stash_delete_cases();admin_load_cases();
    w32fix_commit_cases();w32fix_flow_cases();token_cases();restart_cases();maintenance_cases();
    free(f.user_file);
    for(unsigned i=0;i<2;i++)free(f.roots[i]);for(unsigned i=0;i<3;i++)assert(!f.refs[i]);
    puts("H07 broker production: PASS");return 0;
}
