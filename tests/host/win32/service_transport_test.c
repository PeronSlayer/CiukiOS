/* Production ntdll CSC1 client and SYSTEM broker. Only syscalls/storage are faked. */
#include <w32/ntdll.h>
#include <ciuki/abi.h>
#include "../../../apps/registry/broker.h"
#include "../../../sdk/libreg/internal.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
/* fx-cdclose: ntdll's transport-lock wait record (server.c). */
static unsigned diag_samples;
static int cache_enabled,cache_writing;
static int live;
static uint32_t cache_epoch=10;
uint32_t w32r_host_cache_query(uint32_t endpoint,uint32_t generation)
{assert(endpoint==7&&generation);return live&&cache_enabled&&!cache_writing ? cache_epoch : 0;}
int rb_cache_barrier(int begin)
{assert(cache_writing!=!!begin);cache_writing=!!begin;cache_epoch++;return 0;}
/* fx-hlperf: the key-request breakdown (registry_handles.h registry_ops_count). */
static unsigned ops_records;
static char ops_last[128];
void w32_diag(const char *event,const char *module,const char *symbol)
{
    if(!strcmp(event,"load")&&!strncmp(symbol,"registry-ops:",13)){
        assert(!strcmp(module,"ntdll.dll")&&!strncmp(symbol,"registry-ops:256.create:",24)&&strlen(symbol)<128);
        for(const char *c=symbol;*c;c++)assert((*c>='a'&&*c<='z')||(*c>='0'&&*c<='9')||*c==':'||*c=='.'||*c=='-');
        assert(strstr(symbol,".open:")&&strstr(symbol,".query:")&&strstr(symbol,".set:")&&strstr(symbol,".close:")&&
               strstr(symbol,".other:")&&strstr(symbol,".rpcs:"));
        ops_records++;snprintf(ops_last,sizeof(ops_last),"%s",symbol);return;
    }
    /* fx-gamesquit: a load record the kernel keeps: registry-rpc:256.rpcs:N.wait_ms:W.max_ms:M,
     * token characters only (src/kernel/proc/win32/diagnostics.c diag_token). */
    if(strcmp(event,"load")||strncmp(symbol,"registry-rpc:",13))return;
    assert(!strcmp(module,"ntdll.dll")&&!strncmp(symbol,"registry-rpc:256.rpcs:",22));
    for(const char *c=symbol;*c;c++)assert((*c>='a'&&*c<='z')||(*c>='0'&&*c<='9')||*c==':'||*c=='.'||*c=='_'||*c=='-');
    assert(strstr(symbol,".wait_ms:")&&strstr(symbol,".max_ms:"));
    if(diag_samples<3)assert(!strncmp(symbol,"registry-rpc:256.rpcs:256.wait_ms:",34));diag_samples++;
}
_Thread_local struct w32_teb *w32_model_teb;
static struct wr_server server;
static struct rb_broker broker;
static struct ciuki_message responses[44];
static uint8_t input[RB_BODY_MAX];
static unsigned locked,requests,connections,slot,refs,response_count,response_at,received,rpcs;
static int lose_reply,refuse,corrupt,lose_read;
static uint32_t fd=7,generation;
static struct wr_io disk_io;
static const char *leaf(const char *n){const char *p=strrchr(n,'/');return p?p+1:n;}
static int mapped_read(void *p,const char *n,uint8_t **out,size_t *bytes){(void)p;return disk_io.read(disk_io.opaque,leaf(n),out,bytes);}
static int mapped_write(void *p,const char *n,const void *v,size_t bytes){(void)p;return disk_io.write(disk_io.opaque,leaf(n),v,bytes);}
static int mapped_patch(void *p,const char *n,size_t at,const void *v,size_t bytes){(void)p;return disk_io.patch(disk_io.opaque,leaf(n),at,v,bytes);}
static int mapped_sync(void *p,const char *n){(void)p;return disk_io.sync(disk_io.opaque,leaf(n));}
static void mapped_log(void *p,const char *n){(void)p;disk_io.log(disk_io.opaque,n);}

static uint64_t request_id;
static unsigned operation,total;
NTSTATUS W32API RtlEnterCriticalSection(RTL_CRITICAL_SECTION *lock){assert(lock&&!locked);locked=1;return 0;}
BOOLEAN W32API RtlTryEnterCriticalSection(RTL_CRITICAL_SECTION *p){assert(p);if(locked)return 0;locked=1;return 1;}
NTSTATUS W32API RtlLeaveCriticalSection(RTL_CRITICAL_SECTION *lock){assert(lock&&locked);locked=0;return 0;}
void *W32API RtlAllocateHeap(void *heap,ULONG flags,uint32_t n){(void)heap;(void)flags;return malloc(n);}
BOOLEAN W32API RtlFreeHeap(void *heap,ULONG flags,void *p){(void)heap;(void)flags;free(p);return 1;}
struct rt *reg_hardware(uint64_t previous){(void)previous;return NULL;}
static int role(void *p){(void)p;return 0;}
static int retain(void *p,uintptr_t lease){(void)p;assert(lease==1);refs++;return 0;}
static void release(void *p,uintptr_t lease){(void)p;assert(lease==1&&refs);refs--;}
static int inspect(void *p,uintptr_t lease,struct rb_identity *out){(void)p;assert(lease==1);if(!live)return -3;*out=(struct rb_identity){.uid=1000,.session=1,.groups={544,545},.group_count=2,.process_generation=1};return 0;}
static int read_root(void *p,unsigned root,char **text,size_t *n){(void)p;(void)root;(void)text;(void)n;return -5;}
static int write_root(void *p,unsigned root,const char *text,size_t n,uint64_t expected){(void)p;(void)root;(void)text;(void)n;(void)expected;return -5;}
int32_t w32r_host_security(struct ciuki_security_args *a,const struct ciuki_security_link *in,struct ciuki_security_link *out)
{
    assert(locked&&a->operation==CIUKI_SECURITY_SERVICE_CONNECT&&in->service==4);
    live=1;connections++;assert(!rb_connect(&broker,1,&slot));generation++;
    *out=(struct ciuki_security_link){.version=1,.size=64,.service=4,.endpoint_fd=(int32_t)fd,
        .endpoint_generation=generation,.peer_pid=99,.server_role=CIUKI_SECURITY_ROLE_REGISTRY};return 0;
}
static unsigned clock_reads; /* fx-gamesquit: registry_broker.h times each call */
uint32_t w32r_host_gate(uint32_t op,uintptr_t a,uintptr_t b,uintptr_t c)
{
    assert(locked);(void)c;
    if(op==CIUKI_SYS_CLOCK_GETTIME){
        assert(a==CLOCK_MONOTONIC);struct ciuki_timespec *t=(void *)b;
        memset(t,0,sizeof(*t));t->tv_nsec=(int32_t)(clock_reads++%1000u)*1000000;return 0;
    }
    assert(a==fd);
    if(op==CIUKI_SYS_CLOSE){rb_disconnect(&broker,slot);response_at=response_count=received=0;return 0;}
    if(!live)return (uint32_t)-32;
    struct ciuki_message *m=(void *)b;
    if(op==CIUKI_SYS_CHANNEL_SEND){
        assert(m->length>=64&&m->length<=256&&!m->fd_count);const uint8_t *h=m->data;
        unsigned offset=rb_get32(h+56),bytes=rb_get32(h+36);
        if(!offset){received=0;operation=rb_get32(h+16);request_id=rb_get64(h+24);total=rb_get32(h+52);}
        assert(total<=RB_BODY_MAX&&offset==received&&bytes<=total-received);
        memcpy(input+received,h+64,bytes);received+=bytes;
        if(received==total){
            rpcs++;
            uint8_t reply[RB_BODY_MAX];size_t used=0;
            int failure=refuse;refuse=0;
            if(!failure&&(operation==RB_WIN32_COMMIT||operation==RB_WIN32))requests++;
            int e=failure?(failure==2?-5:-3):rb_exchange(&broker,slot,operation,input,total,reply,sizeof(reply),&used);
            if(!e&&corrupt&&operation==RB_WIN32&&used==32){
                if(corrupt==1)rb_put32(reply,2);
                if(corrupt==2)rb_put32(reply+12,RB_BODY_MAX);
                if(corrupt==3)rb_put32(reply+12,W32R_MAX+1);
                if(corrupt==4)rb_put32(reply+16,1);
                if(corrupt==8)used--;
            }
            if(!e&&corrupt&&operation==RB_WIN32_READ){
                if(corrupt==5)rb_put32(reply+8,1);
                if(corrupt==6)rb_put32(reply+12,1);
                if(corrupt==7)rb_put32(reply+24,1);
                if(corrupt==9)used--;
            }
            if(e)used=0;response_at=response_count=0;unsigned at=0;
            do{
                struct ciuki_message *r=responses+response_count++;memset(r,0,sizeof(*r));r->sender_pid=99;
                unsigned take=(unsigned)used-at;if(take>192)take=192;
                memcpy(r->data,h,64);rb_put32(r->data+20,2);rb_put64(r->data+24,request_id);
                rb_put32(r->data+36,take);rb_put32(r->data+48,(uint32_t)e);rb_put32(r->data+52,(uint32_t)used);rb_put32(r->data+56,at);
                if(take)memcpy(r->data+64,reply+at,take);r->length=64+take;at+=take;
            }while(at<used);
        }
        return 0;
    }
    assert(op==CIUKI_SYS_CHANNEL_RECV&&response_at<response_count);
    if(lose_read&&operation==RB_WIN32_READ){lose_read=0;return 0;}
    if(lose_reply&&(operation==RB_WIN32||operation==RB_WIN32_READ)){lose_reply=0;return 0;}
    *m=responses[response_at++];return 1;
}
static uint32_t request(void)
{
    struct {struct w32r_request r;char empty[2];} a={.r={.version=1,.op=W32R_OPEN,
        .key=W32R_HKLM,.access=0x20019,.path_bytes=1,.name_bytes=1}};
    struct w32r_reply reply;uint32_t used=99;uint32_t e=w32_server_exchange(&a,sizeof(a.r)+2,&reply,sizeof(reply),&used);
    if(!e)assert(used==sizeof(reply)&&!reply.error&&reply.version==1);else assert(!used);return e;
}
/* Count logical CSC1 RPCs, not their 192-byte channel fragments. Exercise
 * production ntdll and broker dispatch for an installer-like workload. */
static uint32_t last_value;
static struct w32r_reply fixture_call(unsigned op,uint32_t key,const char *path,
                                     const void *data,unsigned length)
{
    uint8_t wire[128]={0},out[128];size_t p=strlen(path)+1;
    struct w32r_request q={.version=1,.op=op,.key=key,.access=op==W32R_OPEN||op==W32R_CREATE ? 0xf003f : 0,
        .path_bytes=(uint32_t)p,.name_bytes=1,.type=length?3:0,.data_bytes=length};
    memcpy(wire,&q,sizeof(q));memcpy(wire+sizeof(q),path,p);
    if(length)memcpy(wire+sizeof(q)+p+1,data,length);
    uint32_t used=0;assert(!w32_server_exchange(wire,(uint32_t)(sizeof(q)+p+1+length),out,sizeof(out),&used));
    struct w32r_reply reply;memcpy(&reply,out,sizeof(reply));assert(used>=sizeof(reply)&&!reply.error);
    if(op==W32R_QUERY){assert(reply.data_bytes==4&&used==sizeof(reply)+4);memcpy(&last_value,out+sizeof(reply),4);}
    if(op==W32R_ENUM_VALUE)assert(reply.data_bytes==4&&!reply.name_bytes&&used==sizeof(reply)+5);
    return reply;
}
static void cache_fixture(void)
{
    cache_enabled=1;
    uint32_t key=fixture_call(W32R_OPEN,W32R_HKLM,"RpcFixture",NULL,0).key;
    uint32_t value=1234;fixture_call(W32R_SET,key,"",&value,4);
    unsigned before=rpcs;
    for(unsigned i=0;i<1000;i++) {
        fixture_call(W32R_QUERY,key,"",NULL,0);assert(last_value==1234);
    }
    assert(rpcs==before+1);
    printf("PASS fx-hlmode registry cache: 1000 repeated value reads, %u broker RPC, 999 local hits\n",rpcs-before);
    before=rpcs;
    for(unsigned i=0;i<1000;i++) {
        uint32_t opened=fixture_call(W32R_OPEN,W32R_HKLM,"RpcFixture",NULL,0).key;
        fixture_call(W32R_QUERY,opened,"",NULL,0);assert(last_value==1234);
        fixture_call(W32R_CLOSE,opened,"",NULL,0);
    }
    assert(rpcs==before+2);
    printf("PASS fx-hlmode registry handles: 1000 open/query/close cycles, %u broker RPCs\n",rpcs-before);
    uint32_t a=fixture_call(W32R_OPEN,W32R_HKLM,"RpcFixture",NULL,0).key;
    uint32_t b=fixture_call(W32R_OPEN,W32R_HKLM,"RpcFixture",NULL,0).key;
    assert(a!=b&&a!=key&&b!=key);fixture_call(W32R_CLOSE,a,"",NULL,0);
    fixture_call(W32R_QUERY,b,"",NULL,0);assert(last_value==1234);
    fixture_call(W32R_CLOSE,b,"",NULL,0);
    /* Another client writes the same key through the real broker. Its
     * publication barrier invalidates this process before the next read. */
    uint8_t wire[128]={0},out[128];uint32_t used;
    struct w32r_request closed={.version=1,.op=W32R_QUERY,.key=a,.path_bytes=1,.name_bytes=1};
    memcpy(wire,&closed,sizeof(closed));before=rpcs;
    assert(!w32_server_exchange(wire,sizeof(closed)+2,out,sizeof(out),&used));
    assert(((struct w32r_reply *)out)->error==6 && rpcs==before);
    struct w32r_request readonly={.version=1,.op=W32R_OPEN,.key=W32R_HKLM,.access=0x20019,
        .path_bytes=11,.name_bytes=1};
    memset(wire,0,sizeof(wire));memcpy(wire,&readonly,sizeof(readonly));
    memcpy(wire+sizeof(readonly),"RpcFixture",11);
    assert(!w32_server_exchange(wire,sizeof(readonly)+12,out,sizeof(out),&used));
    uint32_t readkey=((struct w32r_reply *)out)->key;assert(readkey&&!((struct w32r_reply *)out)->error);
    struct w32r_request denied={.version=1,.op=W32R_SET,.key=readkey,.type=3,
        .path_bytes=1,.name_bytes=1,.data_bytes=4};
    memset(wire,0,sizeof(wire));memcpy(wire,&denied,sizeof(denied));
    memcpy(wire+sizeof(denied)+2,&value,4);
    assert(!w32_server_exchange(wire,sizeof(denied)+6,out,sizeof(out),&used));
    assert(((struct w32r_reply *)out)->error==5);
    fixture_call(W32R_CLOSE,readkey,"",NULL,0);
    memset(wire,0,sizeof(wire));
    struct w32r_request q={.version=1,.op=W32R_OPEN,.key=W32R_HKLM,.access=0xf003f,
        .path_bytes=11,.name_bytes=1};
    memcpy(wire,&q,sizeof(q));memcpy(wire+sizeof(q),"RpcFixture",11);
    size_t bytes=0;assert(!wr_dispatch(&server,999,wire,sizeof(q)+12,out,sizeof(out),&bytes));
    uint32_t other=((struct w32r_reply *)out)->key;assert(other&&!((struct w32r_reply *)out)->error);
    q=(struct w32r_request){.version=1,.op=W32R_SET,.key=other,.type=3,.path_bytes=1,.name_bytes=1,.data_bytes=4};
    memset(wire,0,sizeof(wire));
    value=5678;memcpy(wire,&q,sizeof(q));memcpy(wire+sizeof(q)+2,&value,4);
    assert(!rb_cache_barrier(1));
    assert(!wr_dispatch(&server,999,wire,sizeof(q)+6,out,sizeof(out),&bytes));
    assert(!((struct w32r_reply *)out)->error);assert(!rb_cache_barrier(0));
    before=rpcs;fixture_call(W32R_QUERY,key,"",NULL,0);assert(last_value==5678&&rpcs==before+1);
    fixture_call(W32R_QUERY,key,"",NULL,0);assert(rpcs==before+1);
    /* Missing publisher, account publication and in-progress writers all
     * bypass/retire reads. A value fetched inside publication cannot stick. */
    assert(!rb_cache_barrier(1));before=rpcs;
    fixture_call(W32R_QUERY,key,"",NULL,0);fixture_call(W32R_QUERY,key,"",NULL,0);
    assert(rpcs==before+2);assert(!rb_cache_barrier(0));
    before=rpcs;fixture_call(W32R_QUERY,key,"",NULL,0);fixture_call(W32R_QUERY,key,"",NULL,0);
    assert(rpcs==before+1);
    cache_enabled=0;before=rpcs;fixture_call(W32R_QUERY,key,"",NULL,0);
    fixture_call(W32R_QUERY,key,"",NULL,0);assert(rpcs==before+2);
    cache_enabled=1;
    /* Negative results have the same coherence, and caller buffer limits
     * cannot turn a cached reply into an out-of-bounds copy. */
    q=(struct w32r_request){.version=1,.op=W32R_QUERY,.key=key,.path_bytes=1,.name_bytes=8};
    memset(wire,0,sizeof(wire));memcpy(wire,&q,sizeof(q));memcpy(wire+sizeof(q)+1,"missing",8);
    before=rpcs;
    for(unsigned i=0;i<10;i++) {
        assert(!w32_server_exchange(wire,sizeof(q)+9,out,sizeof(out),&used));
        assert(used==40&&((struct w32r_reply *)out)->error==2);
    }
    assert(rpcs==before+1);
    fixture_call(W32R_CLOSE,key,"",NULL,0);
    cache_enabled=0;
    puts("PASS fx-hlmode registry coherence: external writes, pending/account publication, disabled cache, negative reads and close");
}
/* fx-hlperf (trial upd12t, Half-Life: 4096 registry RPCs, about 5 s of a
 * 19 s level load): the engine reads each setting with RegCreateKeyEx (the
 * existing key opens), RegQueryValueEx and RegCloseKey. The create the
 * broker answered "opened" (disposition 2) is retained like an open; a
 * create that made the key is not, and a deletion elsewhere (a publication)
 * sends the next create to the broker, which makes the key again. */
/* A key request whose reply may carry an error (fixture_call asserts none). */
static struct w32r_reply raw_call(unsigned op,uint32_t key,const char *path,uint32_t access,uint32_t *value)
{
    uint8_t wire[160]={0},out[128];size_t p=strlen(path)+1;
    struct w32r_request q={.version=1,.op=op,.key=key,.access=access,.path_bytes=(uint32_t)p,.name_bytes=1};
    memcpy(wire,&q,sizeof(q));memcpy(wire+sizeof(q),path,p);
    uint32_t used=0;assert(!w32_server_exchange(wire,(uint32_t)(sizeof(q)+p+1),out,sizeof(out),&used));
    struct w32r_reply reply;memcpy(&reply,out,sizeof(reply));assert(used>=sizeof(reply));
    if(value&&!reply.error&&reply.data_bytes==4)memcpy(value,out+sizeof(reply),4);
    return reply;
}
int rb_registry_step(struct rb_broker *,int (*fn)(void *,struct wr_server *),void *ctx,int maintenance);
/* fx-instacc's restart journals change the hives in memory behind the cache
 * fence (broker.c rb_registry_step); this step puts a new default value. */
static int journal_step(void *ctx,struct wr_server *w)
{
    struct wr_key *k=wr_walk(w,0,"RpcFixture");assert(k);
    return wr_put(w,k,"",3,ctx,4)?-EIO:0;
}
static void create_fixture(void)
{
    cache_enabled=1;
    struct w32r_reply first=fixture_call(W32R_CREATE,W32R_HKLM,"RpcFixture",NULL,0);
    assert(first.disposition==2);
    fixture_call(W32R_QUERY,first.key,"",NULL,0);uint32_t value=last_value;
    fixture_call(W32R_CLOSE,first.key,"",NULL,0);
    unsigned before=rpcs,records=ops_records;
    for(unsigned i=0;i<1000;i++){
        struct w32r_reply c=fixture_call(W32R_CREATE,W32R_HKLM,"RpcFixture",NULL,0);
        assert(c.disposition==2&&c.key);
        fixture_call(W32R_QUERY,c.key,"",NULL,0);assert(last_value==value);
        fixture_call(W32R_CLOSE,c.key,"",NULL,0);
    }
    assert(rpcs-before<=1);
    printf("PASS fx-hlperf registry handles: 1000 RegCreateKeyEx/RegQueryValueEx/RegCloseKey cycles of an existing key, %u broker RPCs (3000 before)\n",rpcs-before);
    /* The breakdown names the calls and how few reached the broker. */
    assert(ops_records>=records+11&&strstr(ops_last,"registry-ops:256.create:")&&strstr(ops_last,".rpcs:0"));
    printf("TRACE fx-hlperf registry-ops record: %s\n",ops_last);
    /* A create that made its key is answered "created" once; the next create
     * opens it (the broker says so) and that answer is retained. */
    struct w32r_reply made=fixture_call(W32R_CREATE,W32R_HKLM,"HlperfNew",NULL,0);
    assert(made.disposition==1);fixture_call(W32R_CLOSE,made.key,"",NULL,0);
    before=rpcs;
    struct w32r_reply again=fixture_call(W32R_CREATE,W32R_HKLM,"HlperfNew",NULL,0);
    assert(again.disposition==2&&rpcs>before);fixture_call(W32R_CLOSE,again.key,"",NULL,0);
    before=rpcs;again=fixture_call(W32R_CREATE,W32R_HKLM,"HlperfNew",NULL,0);
    assert(again.disposition==2&&rpcs==before);fixture_call(W32R_CLOSE,again.key,"",NULL,0);
    /* Another client deletes it (a publication): the next create reaches the
     * broker and makes it again, "created". */
    uint8_t wire[128]={0},out[128];size_t bytes=0;
    struct w32r_request d={.version=1,.op=W32R_DELETE_KEY,.key=W32R_HKLM,.path_bytes=10,.name_bytes=1};
    memcpy(wire,&d,sizeof(d));memcpy(wire+sizeof(d),"HlperfNew",10);
    assert(!rb_cache_barrier(1));
    assert(!wr_dispatch(&server,999,wire,sizeof(d)+11,out,sizeof(out),&bytes)&&!((struct w32r_reply *)out)->error);
    assert(!rb_cache_barrier(0));
    before=rpcs;again=fixture_call(W32R_CREATE,W32R_HKLM,"HlperfNew",NULL,0);
    assert(again.disposition==1&&rpcs>before);fixture_call(W32R_CLOSE,again.key,"",NULL,0);
    /* Lead condition (c) 1: a value read through the retained create, the
     * key deleted by another process meanwhile: the next create makes a new
     * key at the broker and the old key's value is never answered. */
    uint32_t v=4242,got=0;
    again=fixture_call(W32R_CREATE,W32R_HKLM,"HlperfNew",NULL,0);fixture_call(W32R_SET,again.key,"",&v,4);
    fixture_call(W32R_CLOSE,again.key,"",NULL,0);
    for(unsigned i=0;i<3;i++){
        again=fixture_call(W32R_CREATE,W32R_HKLM,"HlperfNew",NULL,0);
        assert(!raw_call(W32R_QUERY,again.key,"",0,&got).error&&got==4242);
        fixture_call(W32R_CLOSE,again.key,"",NULL,0);
    }
    before=rpcs;again=fixture_call(W32R_CREATE,W32R_HKLM,"HlperfNew",NULL,0);
    assert(!raw_call(W32R_QUERY,again.key,"",0,&got).error&&got==4242&&rpcs==before);   /* served here */
    fixture_call(W32R_CLOSE,again.key,"",NULL,0);
    assert(!rb_cache_barrier(1));
    assert(!wr_dispatch(&server,999,wire,sizeof(d)+11,out,sizeof(out),&bytes)&&!((struct w32r_reply *)out)->error);
    assert(!rb_cache_barrier(0));
    /* (a create that misses may also close an idle retained handle to make
     * room: one more RPC; "reaches the broker" is at least one) */
    before=rpcs;again=fixture_call(W32R_CREATE,W32R_HKLM,"HlperfNew",NULL,0);
    assert(again.disposition==1&&rpcs>before);
    before=rpcs;assert(raw_call(W32R_QUERY,again.key,"",0,&got).error==2&&rpcs==before+1);   /* no stale value */
    fixture_call(W32R_CLOSE,again.key,"",NULL,0);
    /* This process's own RegDeleteKey: the next create reaches the broker too. */
    again=fixture_call(W32R_CREATE,W32R_HKLM,"HlperfNew",NULL,0);fixture_call(W32R_CLOSE,again.key,"",NULL,0);
    assert(!raw_call(W32R_DELETE_KEY,W32R_HKLM,"HlperfNew",0,NULL).error);
    before=rpcs;again=fixture_call(W32R_CREATE,W32R_HKLM,"HlperfNew",NULL,0);
    assert(again.disposition==1&&rpcs>before);fixture_call(W32R_CLOSE,again.key,"",NULL,0);
    /* Lead condition (c) 2: a restart-journal change of the hive (fx-instacc,
     * rb_registry_step behind the cache fence) while the create and its value
     * read are retained: both go to the broker and read the new value. */
    struct w32r_reply fixture=fixture_call(W32R_CREATE,W32R_HKLM,"RpcFixture",NULL,0);
    assert(!raw_call(W32R_QUERY,fixture.key,"",0,&got).error);fixture_call(W32R_CLOSE,fixture.key,"",NULL,0);
    uint32_t old_value=got,journal_value=old_value+77;
    before=rpcs;fixture=fixture_call(W32R_CREATE,W32R_HKLM,"RpcFixture",NULL,0);
    assert(!raw_call(W32R_QUERY,fixture.key,"",0,&got).error&&got==old_value&&rpcs==before);fixture_call(W32R_CLOSE,fixture.key,"",NULL,0);
    assert(!rb_registry_step(&broker,journal_step,&journal_value,1));
    before=rpcs;fixture=fixture_call(W32R_CREATE,W32R_HKLM,"RpcFixture",NULL,0);
    assert(fixture.disposition==2&&rpcs>before);
    before=rpcs;assert(!raw_call(W32R_QUERY,fixture.key,"",0,&got).error&&got==journal_value&&rpcs==before+1);
    fixture_call(W32R_CLOSE,fixture.key,"",NULL,0);
    /* Lead condition (c) 3: the restart journals' reserved subtree
     * (apps/w32srv/registry.c wr_reserved_key, HKLM\Software\CiukiOS\Restart)
     * stays refused for writing: every create asks the broker and gets 5,
     * also relative to a retained handle of its parent. */
    for(unsigned i=0;i<3;i++){
        before=rpcs;
        assert(raw_call(W32R_CREATE,W32R_HKLM,"Software\\CiukiOS\\Restart",0xf003f,NULL).error==5&&rpcs>before);
    }
    struct w32r_reply parent=fixture_call(W32R_CREATE,W32R_HKLM,"Software\\CiukiOS",NULL,0);fixture_call(W32R_CLOSE,parent.key,"",NULL,0);
    parent=fixture_call(W32R_CREATE,W32R_HKLM,"Software\\CiukiOS",NULL,0);fixture_call(W32R_CLOSE,parent.key,"",NULL,0);
    before=rpcs;parent=fixture_call(W32R_CREATE,W32R_HKLM,"Software\\CiukiOS",NULL,0);
    assert(parent.disposition==2&&rpcs==before);   /* the parent is retained */
    for(unsigned i=0;i<3;i++){
        before=rpcs;assert(raw_call(W32R_CREATE,parent.key,"Restart",0xf003f,NULL).error==5&&rpcs>before);
    }
    fixture_call(W32R_CLOSE,parent.key,"",NULL,0);
    cache_enabled=0;
    puts("PASS fx-hlperf registry create coherence: a created key is not replayed as created; a deletion elsewhere or by this process, and a restart-journal change, reach the broker with no stale handle or value; the reserved Restart subtree stays refused through the cache");
}
static void installer_fixture(void)
{
    struct w32r_reply created=fixture_call(W32R_CREATE,W32R_HKLM,"RpcFixture",NULL,0);
    fixture_call(W32R_CLOSE,created.key,"",NULL,0);
    unsigned before=rpcs;
    for(unsigned i=0;i<200;i++){
        uint32_t key=fixture_call(W32R_OPEN,W32R_HKLM,"RpcFixture",NULL,0).key;
        fixture_call(W32R_SET,key,"",&i,sizeof(i));
        fixture_call(W32R_QUERY,key,"",NULL,0);
        fixture_call(W32R_ENUM_VALUE,key,"",NULL,0);
        fixture_call(W32R_CLOSE,key,"",NULL,0);
    }
    printf("fx-regrpc fixture: 1000 calls (200 open/set/query/enum/close), %u RPCs, %.2f RPCs/call\n",
           rpcs-before,(double)(rpcs-before)/1000);
    assert(rpcs-before==1000);
    assert(diag_samples==3);
}
static void fallback_errors(void)
{
    struct {struct w32r_request r;char name[6];} wire={.r={.version=1,.op=W32R_QUERY,
        .key=W32R_HKLM,.path_bytes=1,.name_bytes=5},.name="\0Long"};
    uint8_t *out=malloc(W32R_MAX);assert(out);uint32_t used;
    for(corrupt=1;corrupt<=9;corrupt++){
        unsigned before=requests;
        assert(w32_server_exchange(&wire,sizeof(wire.r)+6,out,W32R_MAX,&used)==13&&!used);
        assert(requests==before+1&&!broker.links[slot].reply&&!broker.links[slot].retained);
    }
    corrupt=0;unsigned before=requests,calls=rpcs;
    assert(w32_server_exchange(&wire,sizeof(wire.r)+6,out,40,&used)==13&&!used);
    assert(requests==before+1&&rpcs==calls+1&&!broker.links[slot].reply);
    lose_read=1;before=requests;
    assert(w32_server_exchange(&wire,sizeof(wire.r)+6,out,W32R_MAX,&used)==1062&&!used);
    assert(requests==before+1&&!broker.links[slot].reply);
    assert(!w32_server_exchange(&wire,sizeof(wire.r)+6,out,W32R_MAX,&used)&&used==65576);
    free(out);puts("PASS ntdll retained reply: malformed descriptors/pages, short caller buffer and lost READ close without replay; next call reconnects");
}
static void flush_routing(const char *root)
{
    char path[512];snprintf(path,sizeof(path),"%s/window-directory",root);assert(!mkdir(path,0700));
    struct wr_io io;struct wr_server session;wr_posix_io(&io,path);assert(wr_init(&session,&io,0));session.session_only=1;
    struct {struct w32r_request r;char empty[2];} wire={.r={.version=1,.op=W32R_WINDOW_ALLOC,.index=7,.path_bytes=1,.name_bytes=1}};
    struct w32r_reply out;size_t bytes;uint8_t buffer[W32R_MAX];
    assert(!wr_dispatch(&session,10,&wire,sizeof(wire.r)+2,buffer,sizeof(buffer),&bytes));
    memcpy(&out,buffer,sizeof(out));assert(!out.error);
    assert(wr_deadline(&session)==2000&&server.hive[0].dirty);
    wire.r.op=W32R_FLUSH;wire.r.index=0;wire.r.key=W32R_HKLM;
    unsigned before=requests;uint32_t used=0;
    /* Exercise production ntdll routing, not a direct wr_flush of a combined model. */
    assert(!w32_server_exchange(&wire,sizeof(wire.r)+2,&out,sizeof(out),&used)&&!out.error);
    assert(requests==before+1&&!server.hive[0].dirty&&wr_deadline(&session)==2000);
    assert(!wr_dispatch(&session,10,&wire,sizeof(wire.r)+2,&out,sizeof(out),&bytes)&&out.error==5);
    assert(!wr_tick(&session,1999)&&wr_deadline(&session)==2000);
    assert(!wr_tick(&session,2000)&&wr_deadline(&session)==UINT64_MAX);
    wr_destroy(&session);
    puts("PASS RegFlushKey production route: REGISTRY hives flushed, session directory unchanged, session FLUSH denied, directory commits at 2 s");
}
int main(int argc,char **argv)
{
    setbuf(stdout,NULL);assert(argc==2);
    RTL_CRITICAL_SECTION lock={0};struct w32_peb peb={.FastPebLock=&lock};struct w32_teb teb={.ProcessEnvironmentBlock=&peb};w32_model_teb=&teb;
    struct wr_io io;wr_posix_io(&io,argv[1]);assert(wr_init(&server,&io,0));disk_io=io;
    server.io=(struct wr_io){NULL,mapped_read,mapped_write,mapped_patch,mapped_sync,mapped_log};server.secured=1;server.subject.uid=1000;server.subject.session=1;
    struct rb_authority authority={NULL,role,retain,release,inspect,NULL,NULL,NULL,NULL};struct rb_storage storage={.read=read_root,.write=write_root};
    assert(!rb_init(&broker,&authority,&storage,&server));
    installer_fixture();cache_fixture();create_fixture();unsigned initial_requests=requests;
    for(unsigned i=0;i<12;i++)assert(!request());assert(requests==initial_requests+12&&connections==1&&!locked);
    size_t length=sizeof(struct w32r_request)+6+65536;uint8_t *wire=calloc(1,length),*out=malloc(65576);assert(wire&&out);
    struct w32r_request large={.version=1,.op=W32R_SET,.key=W32R_HKLM,.type=3,.path_bytes=1,.name_bytes=5,.data_bytes=65536};
    memcpy(wire,&large,sizeof(large));memcpy(wire+41,"Long",5);
    for(unsigned i=0;i<65536;i++)wire[46+i]=(uint8_t)(i*17+i/127);uint32_t used=0;unsigned calls=rpcs;
    assert(!w32_server_exchange(wire,(uint32_t)length,out,65576,&used)&&used==40&&!((struct w32r_reply *)out)->error);
    assert(rpcs==calls+12);calls=rpcs;
    large.op=W32R_QUERY;large.data_bytes=0;memcpy(wire,&large,sizeof(large));
    assert(!w32_server_exchange(wire,46,out,65576,&used)&&used==65576&&!((struct w32r_reply *)out)->error);
    assert(rpcs==calls+10&&!memcmp(out+40,wire+46,65536));free(wire);free(out);
    flush_routing(argv[1]);
    live=0;unsigned before=requests;assert(request()==1062&&requests==before);assert(!request()&&connections==2);
    before=requests;lose_reply=1;assert(request()==1062&&requests==before+1);assert(!request()&&connections==3);
    refuse=1;before=requests;assert(request()==1062&&requests==before);assert(!request()&&connections==4);
    refuse=2;before=requests;assert(request()==1016&&requests==before);assert(!request()&&connections==5);
    fallback_errors();
    rb_destroy(&broker);wr_destroy(&server);assert(!refs);
    puts("PASS direct REGISTRY transport: endpoint generations, 64KiB streaming, revoked link, no lost-reply replay, whole-transaction lock");return 0;
}
