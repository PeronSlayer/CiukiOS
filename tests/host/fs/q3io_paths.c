/* fx-q3io part A: random 512-byte reads across a 46 MB file over the
 * production Win32/native/VFS/FAT/cache path, in Quake III's two patterns:
 * one long-lived handle with random seeks, and open/seek/read/close per
 * read (id Tech 3 reopens its .pk3 for each file it opens). Per read it
 * measures FAT link decodes (chain_steps) and shared-cache lookups; the
 * lookups are what a chain walk costs (two lookups, a lock pair and a
 * 512-byte copy per FAT sector fetched). Bounds:
 *   - every read, cold or warm: cache lookups <= 2*(2*ceil(clusters/128)
 *     + extents + 8) + 8, independent of where the read lands;
 *   - after one walk of the chain: chain_steps <= one checkpoint stride + 2;
 *   - an append keeps the identity's runs: a fresh handle reading before
 *     the old end after the append decodes no more than the stride bound.
 * Every byte is compared with the payload. The bounds fail on the code
 * before fx-q3io (one fetch per link: about 23,000 lookups for the first
 * read near the end of the file). SPDX-License-Identifier: GPL-2.0-only */
#define CHAINCACHE_PATHS
#include "../win32/kernel32_files.c"
#include <fcntl.h>
/* <unistd.h> clashes with kernel names in this unit (fake.c uses it). */
extern ssize_t pread(int,void *,size_t,off_t);
extern int close(int);
#define PAK_BYTES 46853694u
#define STRIDE_BOUND (32u+2u)
static uint32_t extents, clusters, lookup_bound;
static int payload;
void fs_read_observer(const struct fs_read_evidence *e) { (void)e; }
/* Part B: the per-call cost record (w32_cost_publish) of the last call. */
static char cost_lines[10][256]; static unsigned cost_count;
static uint32_t barrier_calls;
static char load_lines[20][240];
static unsigned load_count;
static char process_lines[16][240];
static unsigned process_count;
void w32_load_observer(const char *line) {
    CHECK(strlen(line)<sizeof(load_lines[0]));
    if (strstr(line,"[win32] process-load")) {
        if (process_count<16) snprintf(process_lines[process_count],sizeof(process_lines[0]),"%s",line);
        process_count++;
        return;
    }
    if (load_count<20) snprintf(load_lines[load_count],sizeof(load_lines[0]),"%s",line);
    load_count++;
}
void w32_cost_observer(const char *line) {
    CHECK(strlen(line)<240);
    if (cost_count<10) snprintf(cost_lines[cost_count],sizeof(cost_lines[0]),"%s",line);
    cost_count++;
}
void cache_barrier_observer(uint32_t ms,uint64_t bytes,int e) { (void)ms; (void)bytes; (void)e; barrier_calls++; }
static const char *cost_line(const char *prefix) {
    for (unsigned i=0;i<cost_count && i<10;i++) if (!strncmp(cost_lines[i],prefix,strlen(prefix))) return cost_lines[i];
    return 0;
}
static uint32_t cost_field(const char *line,const char *name) {
    char key[32]; snprintf(key,sizeof(key)," %s=",name);
    const char *at=line ? strstr(line,key) : 0; CHECK(at);
    return (uint32_t)strtoul(at+strlen(key),0,10);
}
/* Every line present and bounded; phases cover the call (their sum is the
 * probe's whole interval, within the caller's wall time); the barrier and
 * transaction counters match the cache's own barrier observer. */
static void check_cost_record(const char *kind,const char *name,uint64_t wall_us,uint32_t barriers,bool print) {
    static const char *const suffix[]={"-cost ","-cost-us ","-cost-us-fat ","-cost-ticks ","-cost-top ","-cost-pmm ","-cost-cache "};
    static const char *const phases[]={"other","setup","relay","pin","copy","admit","sync","turn","tx","scan",
        "data","publish","barrier","meta","post","guard"};
    CHECK(cost_count==7);
    for (unsigned i=0;i<7;i++) {
        char prefix[48]; snprintf(prefix,sizeof(prefix),"[win32] %s%s",kind,suffix[i]); CHECK(cost_line(prefix));
    }
    char prefix[48]; snprintf(prefix,sizeof(prefix),"[win32] %s-cost ",kind);
    CHECK(strstr(cost_line(prefix),name));
    snprintf(prefix,sizeof(prefix),"[win32] %s-cost-us ",kind);
    const char *us=cost_line(prefix); uint64_t sum=0;
    snprintf(prefix,sizeof(prefix),"[win32] %s-cost-us-fat ",kind);
    const char *fat=cost_line(prefix);
    for (unsigned i=0;i<16;i++) sum+=cost_field(i<8 ? us : fat,phases[i]);
    snprintf(prefix,sizeof(prefix),"[win32] %s-cost-ticks ",kind);
    for (unsigned i=0;i<16;i++) (void)cost_field(cost_line(prefix),phases[i]);
    CHECK(sum<=wall_us+50 && sum*10>=wall_us*6);
    snprintf(prefix,sizeof(prefix),"[win32] %s-cost-cache ",kind);
    CHECK(cost_field(cost_line(prefix),"barriers")==barriers && cost_field(cost_line(prefix),"tx")>=1);
    if (print) printf("Q3IO record %s: %s\nQ3IO record %s: %s\n",name,us,name,fat);
}
static uint8_t got[512], want[512];
struct sample { uint32_t lookups, steps; };
static struct sample worst_cold, worst_warm;
static uint64_t total_steps, total_lookups, reads;
static uint32_t lcg(uint32_t *s) { *s=*s*1664525u+1013904223u; return *s; }
static uint32_t win32_open(const char *path,uint32_t access,uint32_t share,uint32_t disposition) {
    struct ciuki_w32_file_args a=open_request(path,access,share,disposition);
    if (!a.result) fprintf(stderr,"Q3IO open %s error=%u\n",path,a.error);
    CHECK(a.result && (!a.error || (a.error==183 && (disposition==2 || disposition==4)))); return a.result;
}
static struct ciuki_w32_file_args w32(struct ciuki_w32_file_args a) { CHECK(!w32_file_call(client_thread,&a) && !a.error); return a; }
/* One SetFilePointer + ReadFile, with its own read evidence. */
static struct sample pak_read(uint32_t h,uint32_t user,uint32_t pos,uint32_t n,bool reopen,const char *path) {
    struct fs_read_evidence evidence={0};
    struct vfs_request request=*fs_request_current(); request.read_evidence=&evidence;
    struct fs_request_scope scope; fs_request_enter(&scope,&request);
    uint64_t before=cache.lookups;
    if (reopen) h=win32_open(path,0x80000000u,3,3);
    (void)w32((struct ciuki_w32_file_args){.action=W32_F_SEEK,.handle=h,.low=pos});
    struct ciuki_w32_file_args a=w32((struct ciuki_w32_file_args){.action=W32_F_READ,.handle=h,.buffer=user,.bytes=n});
    if (reopen) close_handle(h);
    struct sample s={(uint32_t)(cache.lookups-before),evidence.chain_steps};
    fs_request_leave(&scope);
    CHECK(a.result==n && !ua_read(client->memory,got,user,n));
    if (payload>=0) { CHECK(pread(payload,want,n,pos)==(ssize_t)n); CHECK(!memcmp(got,want,n)); }
    reads++; total_steps+=s.steps; total_lookups+=s.lookups;
    return s;
}
static void check(const char *what,struct sample s,bool warm,uint32_t pos) {
    struct sample *worst=warm ? &worst_warm : &worst_cold;
    if (s.lookups>worst->lookups) worst->lookups=s.lookups;
    if (s.steps>worst->steps) worst->steps=s.steps;
    if (s.lookups>lookup_bound || (warm && s.steps>STRIDE_BOUND)) {
        fprintf(stderr,"Q3IO %s over bound at %u: lookups=%u (bound %u) chain_steps=%u (warm bound %u)\n",
            what,pos,s.lookups,lookup_bound,s.steps,warm ? STRIDE_BOUND : 0);
        CHECK(!"fx-q3io per-read bound");
    }
}
static void report(const char *what) {
    printf("Q3IO %s reads=%llu chain_steps=%llu lookups=%llu cold_max_lookups=%u cold_max_steps=%u"
        " warm_max_lookups=%u warm_max_steps=%u lookup_bound=%u\n",what,(unsigned long long)reads,
        (unsigned long long)total_steps,(unsigned long long)total_lookups,worst_cold.lookups,worst_cold.steps,
        worst_warm.lookups,worst_warm.steps,lookup_bound);
    reads=total_steps=total_lookups=0; worst_cold=worst_warm=(struct sample){0};
}
static void forget_shares(void) {
    for (struct px_node *n=space->nodes;n;n=n->next) if (n->runs) { kfree(n->runs->points); kfree(n->runs); n->runs=0; }
}
/* Quake III: one handle, the central directory at the end first, then
 * random members anywhere in the archive. */
static void handle_pattern(uint32_t user) {
    forget_shares();
    uint32_t h=win32_open("C:\\PAK0.PK3",0x80000000u,1,3), seed=0x9e3779b9u;
    check("handle first read at EOF",pak_read(h,user,PAK_BYTES-512,512,false,0),false,PAK_BYTES-512);
    for (unsigned i=0;i<2000;i++) {
        uint32_t pos=lcg(&seed)%(PAK_BYTES-512);
        check("handle random read",pak_read(h,user,pos,512,false,0),true,pos);
    }
    close_handle(h);
    report("pattern=handle");
}
/* id Tech 3 unzReOpen: open, seek, read, close for every member. */
static void reopen_pattern(uint32_t user) {
    forget_shares();
    uint32_t seed=0x2545f491u;
    for (unsigned i=0;i<600;i++) {
        uint32_t pos=i ? lcg(&seed)%(PAK_BYTES-512) : PAK_BYTES-512;
        check("reopen random read",pak_read(0,user,pos,512,true,"C:\\PAK0.PK3"),i>0,pos);
    }
    report("pattern=reopen");
}
/* A grown file: an append keeps the identity's runs and checkpoints. */
static void append_pattern(uint32_t user) {
    static uint8_t chunk[65536];
    uint32_t w=win32_open("C:\\GROW.BIN",0x40000000u,1,2);
    for (uint32_t at=0;at<8u*1024u*1024u;at+=sizeof(chunk)) {
        for (uint32_t i=0;i<sizeof(chunk);i++) chunk[i]=(uint8_t)((at+i)*13u+((at+i)>>11));
        CHECK(!ua_write(client->memory,user,chunk,sizeof(chunk)));
        cost_count=0; barrier_calls=0;
        struct timespec t0,t1; clock_gettime(CLOCK_MONOTONIC,&t0);
        (void)w32((struct ciuki_w32_file_args){.action=W32_F_WRITE,.handle=w,.buffer=user,.bytes=sizeof(chunk)});
        clock_gettime(CLOCK_MONOTONIC,&t1);
        uint64_t wall=(uint64_t)(t1.tv_sec-t0.tv_sec)*1000000u+(uint64_t)(t1.tv_nsec/1000)-(uint64_t)(t0.tv_nsec/1000);
        check_cost_record("write","name=WriteFile",wall,barrier_calls,!at);
    }
    cost_count=0; barrier_calls=0;
    { struct timespec t0,t1; clock_gettime(CLOCK_MONOTONIC,&t0);
      CHECK(!path_request("C:\\GROWDIR",W32_F_MKDIR));
      clock_gettime(CLOCK_MONOTONIC,&t1);
      uint64_t wall=(uint64_t)(t1.tv_sec-t0.tv_sec)*1000000u+(uint64_t)(t1.tv_nsec/1000)-(uint64_t)(t0.tv_nsec/1000);
      check_cost_record("file","action=12",wall,barrier_calls,true);
      CHECK(!path_request("C:\\GROWDIR",W32_F_RMDIR)); }
    int saved=payload; payload=-1;
    /* The entry's write cursor positions a read at the end; a read in the
     * middle needs the identity's runs. */
    uint32_t end=8u*1024u*1024u, middle=6u*1024u*1024u;
    struct sample cold=pak_read(0,user,middle,512,true,"C:\\GROW.BIN");
    check("grow first read",cold,false,middle);
    for (uint32_t i=0;i<sizeof(chunk);i++) chunk[i]=(uint8_t)((end+i)*13u+((end+i)>>11));
    CHECK(!ua_write(client->memory,user,chunk,sizeof(chunk)));
    (void)w32((struct ciuki_w32_file_args){.action=W32_F_WRITE,.handle=w,.buffer=user,.bytes=sizeof(chunk)});
    close_handle(w);
    struct sample after=pak_read(0,user,middle,512,true,"C:\\GROW.BIN");
    CHECK(!ua_read(client->memory,got,user,512));
    for (uint32_t i=0;i<512;i++) CHECK(got[i]==(uint8_t)((middle+i)*13u+((middle+i)>>11)));
    printf("Q3IO pattern=append cold_steps=%u cold_lookups=%u after_append_steps=%u after_append_lookups=%u\n",
        cold.steps,cold.lookups,after.steps,after.lookups);
    check("read after append",after,true,middle);
    payload=saved;
    reads=total_steps=total_lookups=0; worst_cold=worst_warm=(struct sample){0};
    CHECK(!path_request("C:\\GROW.BIN",W32_F_DELETE));
}
static void warm_rename(uint32_t user) {
    CHECK(!cache_adaptive_enable(&cache,65536)); /* 256 MiB model, existing 32 MiB fixture cache */
    uint8_t bytes[65536],actual[4096];
    for (unsigned i=0;i<sizeof(bytes);i++) bytes[i]=(uint8_t)(i*13u+(i>>10));
    CHECK(!ua_write(client->memory,user,bytes,sizeof(bytes)));
    uint32_t writer=win32_open("C:\\WARM.BIN",0xc0000000u,7,2);
    CHECK(w32((struct ciuki_w32_file_args){.action=W32_F_WRITE,.handle=writer,.buffer=user,.bytes=sizeof(bytes)}).result==sizeof(bytes));
    uint32_t reader=win32_open("C:\\WARM.BIN",0x80000000u,7,3);
    for (unsigned i=0;i<2;i++) CHECK(w32((struct ciuki_w32_file_args){.action=W32_F_READ,.handle=reader,.buffer=user,.bytes=512}).result==512);
    struct file_description *d=w32_lookup(client_thread,reader,W32_OBJ_FILE)->u.file.description;
    struct cache_stream *s=&d->lock_description.stream;
    CHECK(s->planned_end>1024 && !s->pending);
    CHECK(!move_request("C:\\WARM.BIN","C:\\RENAMED.BIN"));
    CHECK(path_request("C:\\WARM.BIN",W32_F_ATTR)==2);
    CHECK(w32((struct ciuki_w32_file_args){.action=W32_F_READ,.handle=reader,.buffer=user,.bytes=sizeof(actual)}).result==sizeof(actual));
    CHECK(!ua_read(client->memory,actual,user,sizeof(actual)) && !memcmp(actual,bytes+1024,sizeof(actual)));
    uint32_t fresh=win32_open("C:\\RENAMED.BIN",0x80000000u,7,3);
    CHECK(w32((struct ciuki_w32_file_args){.action=W32_F_READ,.handle=fresh,.buffer=user,.bytes=sizeof(actual)}).result==sizeof(actual));
    CHECK(!ua_read(client->memory,actual,user,sizeof(actual)) && !memcmp(actual,bytes,sizeof(actual)));
    close_handle(fresh); close_handle(reader); close_handle(writer);
    CHECK(!path_request("C:\\RENAMED.BIN",W32_F_DELETE));
    cache.adaptive=false; /* retain the existing Q3 random-read cost fixture */
    puts("PASS fx-fslife warm-plan rename: active advice, open native identity and fresh renamed handle return exact bytes; old name absent");
}
static void load_profile(uint32_t user) {
    uint32_t h=win32_open("C:\\PAK0.PK3",0x80000000u,3,3);
    load_count=0;
    (void)w32((struct ciuki_w32_file_args){.action=W32_F_SEEK,.handle=h,.low=11});
    (void)w32((struct ciuki_w32_file_args){.action=W32_F_READ,.handle=h,.buffer=user,.bytes=512});
    CHECK(!load_count); /* small calls are accumulated, never logged individually */
    struct w32_object *o=w32_lookup(client_thread,h,W32_OBJ_FILE); CHECK(o);
    o->u.file.profile.first_ms=fs_now_ms()-4000;
    (void)w32((struct ciuki_w32_file_args){.action=W32_F_SEEK,.handle=h,.low=123456});
    CHECK(load_count==6 && strstr(load_lines[0],"at=window") && strstr(load_lines[0],"name=PAK0.PK3"));
    CHECK(strstr(load_lines[1],"seq=0 reads=1 seeks=2 bytes=512 requested=512 errors=0"));
    CHECK(strstr(load_lines[2],"seek_bytes=122944 high=123456"));
    CHECK(strstr(load_lines[4],"cache_hits=") && strstr(load_lines[4],"chain_steps=") && strstr(load_lines[4],"fat_reads="));
    /* fx-gtatexconv: the read's place (SetFilePointer to 11, then 512 bytes). */
    CHECK(strstr(load_lines[5],"[win32] file-load-pattern ") && strstr(load_lines[5],
        "seq=0 last=11 last_bytes=512 last_reads=1 prev=0 prev_bytes=0 prev_reads=0"));
    (void)w32((struct ciuki_w32_file_args){.action=W32_F_READ,.handle=h,.buffer=user,.bytes=512});
    struct ciuki_w32_file_args bad={.action=W32_F_SEEK,.handle=h,.low=UINT32_MAX,.high=UINT32_MAX};
    CHECK(!w32_file_call(client_thread,&bad) && bad.error);
    /* This fixture's close_handle replaces objects.c's handle transport;
     * call the production close notification it normally dispatches. */
    w32_file_handle_close(client,o);
    close_handle(h);
    CHECK(load_count==12 && strstr(load_lines[6],"at=close"));
    CHECK(strstr(load_lines[7],"seq=1 reads=1 seeks=1 bytes=512 requested=512 errors=1"));
    CHECK(strstr(load_lines[8],"seek_bytes=0 high=123968"));
    CHECK(strstr(load_lines[11],"seq=1 last=123456 last_bytes=512 last_reads=1 prev=11 prev_bytes=512 prev_reads=0"));
    struct load_record maximum;
    memset(&maximum,0xff,sizeof(maximum));
    memset(maximum.name,'x',sizeof(maximum.name)-1); maximum.name[sizeof(maximum.name)-1]=0;
    load_count=0; load_publish(&maximum,"caller");
    CHECK(load_count==6 && strstr(load_lines[0],"end_ms=4294967295"));
    CHECK(strstr(load_lines[1],"errors=4294967295") && strstr(load_lines[2],"high=18446744073709551615"));
    CHECK(strstr(load_lines[2],"drive=4294967295 file_id=18446744073709551615"));
    CHECK(strstr(load_lines[3],"blocked_ms=4294967295") && strstr(load_lines[4],"wait_us=18446744073709551615"));
    CHECK(strstr(load_lines[5],"last=18446744073709551615 last_bytes=4294967295 last_reads=4294967295 "
        "prev=18446744073709551615 prev_bytes=4294967295 prev_reads=4294967295"));
    puts("PASS fx-fslife file profiles: small reads/seeks, exact positions and bytes, periodic snapshot, close remainder, failed seek, bounded records");
}
static void process_profile(uint32_t user) {
    struct w32_file_totals *v=&client->w32->file_totals;
    *v=(struct w32_file_totals){0}; process_count=0;
    uint32_t first=win32_open("C:\\PAK0.PK3",0x80000000u,3,3);
    uint32_t second=win32_open("C:\\PAK0.PK3",0x80000000u,3,3);
    (void)w32((struct ciuki_w32_file_args){.action=W32_F_SEEK,.handle=first,.low=10});
    (void)w32((struct ciuki_w32_file_args){.action=W32_F_READ,.handle=first,.buffer=user,.bytes=512});
    struct proc_thread peer=*client_thread; peer.tid++;
    struct ciuki_w32_file_args read={.action=W32_F_READ,.handle=second,.buffer=user,.bytes=7};
    CHECK(!w32_file_call(&peer,&read) && !read.error && read.result==7);
    struct ciuki_w32_file_args bad={.action=W32_F_SEEK,.handle=first,.low=UINT32_MAX,.high=UINT32_MAX};
    CHECK(!w32_file_call(client_thread,&bad) && bad.error);
    bad=(struct ciuki_w32_file_args){.action=W32_F_READ,.handle=UINT32_MAX,.bytes=13};
    CHECK(!w32_file_call(client_thread,&bad) && bad.error);
    bad=open_request("C:\\ABSENT.PAK",0x80000000u,3,3); CHECK(!bad.result && bad.error);
    uint32_t always=win32_open("C:\\PAK0.PK3",0x80000000u,3,4); close_handle(always);
    CHECK(v->calls==9 && v->opens==4 && v->reads==3 && v->seeks==2 && v->errors==3);
    CHECK(v->bytes==519 && v->requested==532 && v->seek_bytes==10 && !v->in_flight);
    CHECK(!process_count && v->wall_us && v->lookups && v->hits);
    uint64_t calls=v->calls;
    struct w32_handle_entry chunk[64]={0};
    for (unsigned i=0;i<64;i++) chunk[i].object=handles[i];
    chunk[63].object=handles[first/4]; /* another reference to the same file */
    client->w32->chunks[0]=chunk;
    load_count=0;
    v->last_ms=fs_now_ms()-1100; v->report_ms=fs_now_ms()-2000;
    for (unsigned i=0;i<64;i++) if (handles[i]) handles[i]->u.file.profile.last_ms=v->last_ms;
    w32_file_load_poll();
    CHECK(process_count==4 && strstr(process_lines[0],"at=idle"));
    CHECK(load_count==12 && strstr(load_lines[0],"at=idle") && strstr(load_lines[6],"at=idle"));
    CHECK(strstr(process_lines[1],"reads=3 seeks=2 bytes=519 requested=532 errors=3"));
    CHECK(strstr(process_lines[2],"seek_bytes=10") && strstr(process_lines[3],"lookups="));
    w32_file_load_poll(); CHECK(process_count==4 && v->calls==calls); /* no reset or duplicate idle */
    CHECK(load_count==12);
    (void)w32((struct ciuki_w32_file_args){.action=W32_F_READ,.handle=second,.buffer=user,.bytes=1});
    v->in_flight=1; v->last_ms=fs_now_ms()-1100;
    for (unsigned i=0;i<64;i++) if (handles[i]) handles[i]->u.file.profile.last_ms=v->last_ms;
    w32_file_load_poll(); CHECK(process_count==4); /* a running read is not a load-end */
    v->report_ms=fs_now_ms()-4001; w32_file_load_poll();
    CHECK(process_count==8 && strstr(process_lines[4],"at=window") && strstr(process_lines[4],"in_flight=1"));
    CHECK(strstr(process_lines[5],"reads=4 seeks=2 bytes=520 requested=533 errors=3"));
    /* A busy publication of the final calls must still become an idle
     * publication and drain the still-open archive, without another call. */
    v->in_flight=0;
    w32_file_load_poll();
    CHECK(process_count==12 && strstr(process_lines[8],"at=idle"));
    CHECK(load_count==18 && strstr(load_lines[12],"at=idle"));
    w32_file_load_poll(); CHECK(process_count==12 && load_count==18);
    client->w32->chunks[0]=0;
    close_handle(first); close_handle(second);
    w32_file_load_exit(client);
    CHECK(process_count==16 && strstr(process_lines[12],"at=exit") && v->calls==calls+1);
    struct w32_file_totals maximum; memset(&maximum,0xff,sizeof(maximum));
    process_count=0; process_load_publish(UINT32_MAX,&maximum,"window");
    CHECK(process_count==4 && strstr(process_lines[0],"in_flight=4294967295"));
    CHECK(strstr(process_lines[1],"errors=18446744073709551615"));
    CHECK(strstr(process_lines[2],"seek_bytes=18446744073709551615") && strstr(process_lines[3],"barriers=18446744073709551615"));
    puts("PASS fx-fslife process totals: multiple threads/handles, small calls, failures, OPEN_ALWAYS, exact bytes/seeks, idle/busy/exit snapshots and bounded records");
}
int main(int argc,char **argv) {
    setvbuf(stdout,NULL,_IONBF,0);
    CHECK(argc==5);
    payload=open(argv[2],O_RDONLY); CHECK(payload>=0);
    extents=(uint32_t)strtoul(argv[3],0,10); clusters=(uint32_t)strtoul(argv[4],0,10);
    lookup_bound=2u*(2u*((clusters+127u)/128u)+extents+8u)+8u;
    ram=calloc(HOST_PAGES,PAGE_SIZE); CHECK(ram); controller.state=T_RUNNING; g_current=&controller; proc_init();
    CHECK(!fake_open(&disk[0],argv[1])); CHECK(!cache_init(&cache,32u*1024u*1024u)); vfs_init(&vfs);
    CHECK(!fat_mount(&volumes[0],&cache,&disk[0].dev,0,disk[0].dev.capacity,true) && volumes[0].spc==8);
    CHECK(!vfs_attach(&vfs,2,&volumes[0]) && !files_attach(&vfs,&space));
    client_thread=make_process(proc_supervisor(),&client); g_current=client_thread->task; g_current->state=T_RUNNING;
    static struct w32_process state; client->w32=&state;
    client->cwd=space->root; px_retain(client->cwd); client->cwd_retain=px_retain; client->cwd_release=px_release;
    struct ciuki_mmap_args map={.size=sizeof(map),.length=65536,.prot=PROT_READ|PROT_WRITE,.flags=MAP_PRIVATE|MAP_ANONYMOUS,.fd=-1};
    uint32_t user=(uint32_t)ua_mmap(client->memory,&map); CHECK((int32_t)user>0);
    struct vfs_request request={.deadline=UINT64_MAX,.now=win32_file_now,.pause=win32_file_pause,.site="win32",.operation="read"};
    struct fs_request_scope scope; fs_request_enter(&scope,&request);
    printf("Q3IO extents=%u clusters=%u lookup_bound=%u\n",extents,clusters,lookup_bound);
    handle_pattern(user); reopen_pattern(user); append_pattern(user);
    warm_rename(user);
    load_profile(user);
    process_profile(user);
    fs_request_leave(&scope);
    CHECK(!ua_munmap(client->memory,user,65536));
    forget_shares();
    client->w32=0; CHECK(!core_allocations); all_closed(); stop_collect(client);
    CHECK(!vfs_detach(&vfs,2)); vfs_destroy(&vfs); cache_destroy(&cache); fake_close(&disk[0]); close(payload);
    CHECK(!pages_used); free(ram);
    puts("PASS fx-q3io random reads bounded per read, appends keep the shared runs, exact bytes"); return 0;
}
