/* fx-w32write: Win32 WriteFile over the production Win32/native/VFS/FAT/cache
 * path, in the Quake III Demo setup's extraction pattern (46 MB of 64-88 KiB
 * writes). Cost per call and its breakdown: durable barriers, device flushes,
 * cache service points (one per 16 descriptor visits of a cache walk), FAT
 * link decodes (chain steps and free-cluster probes), sectors written by kind.
 * WriteFile acknowledges cached bytes; FlushFileBuffers drains the C2 batch
 * and the device's volatile write cache. Every byte is read back. The bounds fail on the
 * code before fx-w32write (ten barriers and about 8,000 service points per
 * call). SPDX-License-Identifier: GPL-2.0-only */
#define CHAINCACHE_PATHS
#include "../win32/kernel32_files.c"
#include <time.h>
#define SRC_BYTES (18254423u+21696u)
#define STREAM_BYTES (46u*1024u*1024u)
#define REOPEN_BYTES (16u*1024u*1024u)
#define MIXED_BYTES (24u*1024u*1024u)
/* At most 22 new 4 KiB clusters per call: their free-cluster probes, the
 * EOF link check and slack. Independent of the file size. */
#define MAX_CHAIN_STEPS 32u
/* One get() per sector of a <=88 KiB write (<=176 data, a few metadata
 * sectors) plus dirty-list walks of those sectors (one point per 16). */
#define MAX_SERVICE_POINTS 1024u
static uint32_t chain_steps,barriers,service_points;
void fs_read_observer(const struct fs_read_evidence *e) { (void)e; }
void cache_barrier_observer(uint32_t ms,uint64_t bytes,int e) { (void)ms; (void)bytes; (void)e; barriers++; }
void fs_host_service(void) { service_points++; }
static uint64_t now_ns(clockid_t id) { struct timespec t; clock_gettime(id,&t); return (uint64_t)t.tv_sec*1000000000u+(uint64_t)t.tv_nsec; }
static uint8_t src_byte(uint32_t at) { return (uint8_t)(at*7u+(at>>9)*131u+(at>>17)); }
static uint8_t out_byte(uint32_t salt,uint32_t at) { return (uint8_t)(at*11u+(at>>10)*37u+(at>>18)+salt); }
static uint8_t chunk[131072];
static uint64_t dir_lo,dir_hi;
enum { K_DATA,K_FAT,K_DIR,K_FSINFO,K_KINDS };
struct cost {
    uint64_t calls,ns,cpu_ns,barriers,flushes,services,steps,clusters,sectors[K_KINDS];
    uint64_t max_ns; uint32_t max_barriers,max_flushes,max_services,max_steps;
};
struct snap { uint64_t ns,cpu; uint32_t barriers,flushes,services,steps,clusters; };
static uint32_t file_clusters;
static struct snap take(void) {
    return (struct snap){now_ns(CLOCK_MONOTONIC),now_ns(CLOCK_THREAD_CPUTIME_ID),barriers,disk[0].flush_calls,
        service_points,chain_steps,file_clusters};
}
/* Sector writes by kind from the device trace, then a durable state: the
 * cache holds nothing dirty and the device nothing unflushed. */
static void charge(struct cost *c,struct snap a) {
    struct snap b=take(); struct fat_volume *v=&volumes[0];
    uint64_t ns=b.ns-a.ns; uint32_t br=b.barriers-a.barriers, fl=b.flushes-a.flushes, sv=b.services-a.services, st=b.steps-a.steps;
    c->calls++; c->ns+=ns; c->cpu_ns+=b.cpu-a.cpu; c->barriers+=br; c->flushes+=fl; c->services+=sv; c->steps+=st;
    c->clusters+=b.clusters-a.clusters;
    for (unsigned i=0;i<disk[0].events;i++) if (disk[0].trace[i].kind=='W') {
        uint64_t l=disk[0].trace[i].lba-v->start;
        unsigned k=l==v->fsinfo ? K_FSINFO : l>=v->reserved && l<v->reserved+(uint64_t)v->fats*v->fat_sectors ? K_FAT :
            l>=dir_lo && l<dir_hi ? K_DIR : K_DATA;
        c->sectors[k]++;
    }
    disk[0].events=0; /* the trace is only classified; keep the fixture bounded */
    if (ns>c->max_ns) c->max_ns=ns;
    if (br>c->max_barriers) c->max_barriers=br;
    if (fl>c->max_flushes) c->max_flushes=fl;
    if (sv>c->max_services) c->max_services=sv;
    if (st>c->max_steps) c->max_steps=st;
}
static void add(struct cost *d,const struct cost *c) {
    d->calls+=c->calls; d->ns+=c->ns; d->cpu_ns+=c->cpu_ns; d->barriers+=c->barriers; d->flushes+=c->flushes;
    d->services+=c->services; d->steps+=c->steps; d->clusters+=c->clusters;
    for (unsigned k=0;k<K_KINDS;k++) d->sectors[k]+=c->sectors[k];
    if (c->max_ns>d->max_ns) d->max_ns=c->max_ns;
    if (c->max_barriers>d->max_barriers) d->max_barriers=c->max_barriers;
    if (c->max_flushes>d->max_flushes) d->max_flushes=c->max_flushes;
    if (c->max_services>d->max_services) d->max_services=c->max_services;
    if (c->max_steps>d->max_steps) d->max_steps=c->max_steps;
}
static void report(const char *name,const struct cost *c) {
    double n=c->calls ? (double)c->calls : 1;
    printf("W32WRITE %s calls=%llu us=%.0f cpu_us=%.0f max_us=%llu barriers=%.2f max_barriers=%u flushes=%.2f max_flushes=%u"
        " service_points=%.1f max_service_points=%u chain_steps=%.1f max_chain_steps=%u clusters=%.1f"
        " data_sectors=%.1f fat_sectors=%.1f dir_sectors=%.2f fsinfo_sectors=%.2f\n",
        name,(unsigned long long)c->calls,(double)c->ns/n/1000,(double)c->cpu_ns/n/1000,(unsigned long long)(c->max_ns/1000),
        (double)c->barriers/n,c->max_barriers,(double)c->flushes/n,c->max_flushes,(double)c->services/n,c->max_services,
        (double)c->steps/n,c->max_steps,(double)c->clusters/n,(double)c->sectors[K_DATA]/n,(double)c->sectors[K_FAT]/n,
        (double)c->sectors[K_DIR]/n,(double)c->sectors[K_FSINFO]/n);
}
/* Ordinary writes accept cache state; age/pressure can service one finite
 * preceding batch. The per-call bound includes that checkpoint. */
static bool baseline;
static void bounds(const char *name,const struct cost *c) {
    if (baseline) return;
    /* A checkpoint drains up to 1 MiB accumulated by preceding writes.
     * Keep the original amortized CPU bound, with room for that one burst. */
    if (c->max_barriers>5 || c->max_flushes>5 || c->max_services>4*MAX_SERVICE_POINTS ||
        c->services>c->calls*MAX_SERVICE_POINTS || c->max_steps>MAX_CHAIN_STEPS) {
        fprintf(stderr,"W32WRITE %s over bound: max_barriers=%u max_flushes=%u max_service_points=%u max_chain_steps=%u\n",
            name,c->max_barriers,c->max_flushes,c->max_services,c->max_steps);
        CHECK(!"fx-w32write per-call bound");
    }
}
static uint32_t chunk_size(unsigned i) { static const uint32_t sizes[]={65536,90112,73728,81920,67584,88064}; return sizes[i%6]; }
static uint32_t win32_open(const char *path,uint32_t access,uint32_t share,uint32_t disposition) {
    struct ciuki_w32_file_args a=open_request(path,access,share,disposition);
    CHECK(a.result && (!a.error || (a.error==183 && (disposition==2 || disposition==4)))); return a.result;
}
static struct ciuki_w32_file_args w32(struct ciuki_w32_file_args a) { CHECK(!w32_file_call(client_thread,&a) && !a.error); return a; }
static void write_chunk(uint32_t h,uint32_t user,uint32_t salt,uint32_t at,uint32_t n,struct cost *c) {
    for (uint32_t i=0;i<n;i++) chunk[i]=out_byte(salt,at+i);
    CHECK(!ua_write(client->memory,user,chunk,n));
    struct fs_read_evidence evidence={0};
    struct vfs_request request=*fs_request_current(); request.read_evidence=&evidence;
    struct fs_request_scope scope; fs_request_enter(&scope,&request);
    struct snap s=take(); disk[0].events=0;
    struct ciuki_w32_file_args a=w32((struct ciuki_w32_file_args){.action=W32_F_WRITE,.handle=h,.buffer=user,.bytes=n});
    fs_request_leave(&scope); chain_steps+=evidence.chain_steps; file_clusters=(at+n+4095)/4096;
    charge(c,s); CHECK(a.result==n);
}
static void flush_handle(uint32_t h,struct cost *c) {
    struct snap s=take(); disk[0].events=0;
    (void)w32((struct ciuki_w32_file_args){.action=W32_F_FLUSH,.handle=h});
    charge(c,s);
    CHECK(!cache.dirty_bytes && !disk[0].pending_count);
}
static void verify(const char *path,uint32_t salt,uint32_t bytes,uint32_t user) {
    uint32_t h=win32_open(path,0x80000000u,7,3);
    for (uint32_t at=0;at<=bytes;) {
        uint32_t n=bytes-at<65536 ? bytes-at : 65536;
        struct ciuki_w32_file_args a=w32((struct ciuki_w32_file_args){.action=W32_F_READ,.handle=h,.buffer=user,.bytes=65536});
        CHECK(a.result==n && !ua_read(client->memory,chunk,user,n));
        for (uint32_t i=0;i<n;i++) CHECK(chunk[i]==out_byte(salt,at+i));
        if (!n) break;
        at+=n;
    }
    close_handle(h);
}
/* One long-lived handle, sequential writes of 64-88 KiB to 46 MB. */
static void stream_pattern(uint32_t user) {
    struct cost first={0},last={0},all={0},closing={0};
    uint32_t h=win32_open("C:\\Q3ADEMO\\STREAM.PK3",0x40000000u,0,2); file_clusters=0;
    for (uint32_t at=0,i=0;at<STREAM_BYTES;i++) {
        uint32_t n=chunk_size(i); if (n>STREAM_BYTES-at) n=STREAM_BYTES-at;
        struct cost c={0}; write_chunk(h,user,0x5a,at,n,&c); add(&all,&c);
        if (at<STREAM_BYTES/10) add(&first,&c);
        else if (at>=STREAM_BYTES-STREAM_BYTES/10) add(&last,&c);
        at+=n;
    }
    struct snap s=take(); disk[0].events=0; close_handle(h); charge(&closing,s);
    report("pattern=stream",&all); report("pattern=stream window=first-10pct",&first);
    report("pattern=stream window=last-10pct",&last); report("pattern=stream call=close",&closing);
    bounds("stream",&all);
    /* Nothing grows with the file: the last tenth costs what the first did. */
    CHECK(last.services*first.calls<=(first.services+16*first.calls)*last.calls*5/4);
    CHECK(last.steps*first.calls<=(first.steps+first.calls)*last.calls*5/4);
    verify("C:\\Q3ADEMO\\STREAM.PK3",0x5a,STREAM_BYTES,user);
}
/* One open (OPEN_ALWAYS), seek to the end, write and close per chunk. */
static void reopen_pattern(uint32_t user) {
    struct cost writes={0},cycles={0},first={0},last={0};
    file_clusters=0;
    for (uint32_t at=0,i=0;at<REOPEN_BYTES;i++) {
        uint32_t n=chunk_size(i+3); if (n>REOPEN_BYTES-at) n=REOPEN_BYTES-at;
        struct snap s=take(); disk[0].events=0;
        struct fs_read_evidence evidence={0};
        struct vfs_request request=*fs_request_current(); request.read_evidence=&evidence;
        struct fs_request_scope scope; fs_request_enter(&scope,&request);
        uint32_t h=win32_open("C:\\Q3ADEMO\\REOPEN.PK3",0x40000000u,0,4);
        struct ciuki_w32_file_args a=w32((struct ciuki_w32_file_args){.action=W32_F_SEEK,.handle=h,.flags=2});
        CHECK(a.low==at && !a.high);
        fs_request_leave(&scope); chain_steps+=evidence.chain_steps;
        struct cost c={0}; write_chunk(h,user,0x33,at,n,&c); add(&writes,&c);
        if (at<REOPEN_BYTES/10) add(&first,&c);
        else if (at>=REOPEN_BYTES-REOPEN_BYTES/10) add(&last,&c);
        close_handle(h);
        /* The whole cycle: open, seek, write, close. */
        struct cost k={0}; charge(&k,s);
        add(&cycles,&k);
        at+=n;
    }
    report("pattern=reopen call=write",&writes); report("pattern=reopen call=cycle",&cycles);
    report("pattern=reopen call=write window=first-10pct",&first); report("pattern=reopen call=write window=last-10pct",&last);
    bounds("reopen",&writes);
    /* Opening the grown file walks nothing either. */
    CHECK(cycles.max_steps<=MAX_CHAIN_STEPS+4);
    CHECK(last.steps*first.calls<=(first.steps+first.calls)*last.calls*5/4);
    verify("C:\\Q3ADEMO\\REOPEN.PK3",0x33,REOPEN_BYTES,user);
}
/* Writes interleaved with sequential 64 KiB reads of a second large file,
 * and the two FlushFileBuffers calls per chunk the setup makes. */
static void mixed_pattern(uint32_t user) {
    struct cost writes={0},flushes={0};
    uint32_t r=win32_open("C:\\PAK0.PAK",0x80000000u,7,3), h=win32_open("C:\\Q3ADEMO\\MIXED.PK3",0x40000000u,0,2);
    file_clusters=0;
    for (uint32_t at=0,from=0,i=0;at<MIXED_BYTES;i++) {
        uint32_t want=SRC_BYTES-from<65536 ? SRC_BYTES-from : 65536;
        struct ciuki_w32_file_args a=w32((struct ciuki_w32_file_args){.action=W32_F_READ,.handle=r,.buffer=user,.bytes=want});
        CHECK(a.result==want && !ua_read(client->memory,chunk,user,want));
        for (uint32_t k=0;k<want;k++) CHECK(chunk[k]==src_byte(from+k));
        from+=want;
        if (from==SRC_BYTES) { from=0; (void)w32((struct ciuki_w32_file_args){.action=W32_F_SEEK,.handle=r}); }
        uint32_t n=chunk_size(i+1); if (n>MIXED_BYTES-at) n=MIXED_BYTES-at;
        struct cost c={0}; write_chunk(h,user,0x71,at,n,&c); add(&writes,&c);
        flush_handle(h,&flushes); flush_handle(h,&flushes);
        at+=n;
    }
    close_handle(h); close_handle(r);
    report("pattern=interleaved call=write",&writes); report("pattern=interleaved call=flush",&flushes);
    bounds("interleaved",&writes);
    /* DATA/allocation/live link/LFNs/owning entry; final hints share its flush. */
    CHECK(flushes.max_barriers<=1 && flushes.max_flushes<=5);
    verify("C:\\Q3ADEMO\\MIXED.PK3",0x71,MIXED_BYTES,user);
}
int main(int argc,char **argv) {
    setvbuf(stdout,NULL,_IONBF,0);
    CHECK(argc==2 || (argc==3 && !strcmp(argv[2],"--baseline")));
    baseline=argc==3; /* report only: the code before fx-w32write exceeds the per-call bounds */
    ram=calloc(HOST_PAGES,PAGE_SIZE); CHECK(ram); controller.state=T_RUNNING; g_current=&controller; proc_init();
    /* The trial's adaptive cache held 7,161 data pages (57,288 slots). */
    CHECK(!fake_open(&disk[0],argv[1])); CHECK(!cache_init(&cache,32u*1024u*1024u)); vfs_init(&vfs);
    printf("W32WRITE cache slots=%u data_pages=%u\n",cache.blocks,cache.data_pages); CHECK(cache.blocks>=50000);
    CHECK(!fat_mount(&volumes[0],&cache,&disk[0].dev,0,disk[0].dev.capacity,true) && volumes[0].spc==8);
    CHECK(!vfs_attach(&vfs,2,&volumes[0]) && !files_attach(&vfs,&space));
    client_thread=make_process(proc_supervisor(),&client); g_current=client_thread->task; g_current->state=T_RUNNING;
    static struct w32_process state; client->w32=&state;
    client->cwd=space->root; px_retain(client->cwd); client->cwd_retain=px_retain; client->cwd_release=px_release;
    struct ciuki_mmap_args map={.size=sizeof(map),.length=131072,.prot=PROT_READ|PROT_WRITE,.flags=MAP_PRIVATE|MAP_ANONYMOUS,.fd=-1};
    uint32_t user=(uint32_t)ua_mmap(client->memory,&map); CHECK((int32_t)user>0);
    struct vfs_request request={.deadline=UINT64_MAX,.now=win32_file_now,.pause=win32_file_pause,.site="win32",.operation="write"};
    struct fs_request_scope scope; fs_request_enter(&scope,&request);
    CHECK(!path_request("C:\\Q3ADEMO",W32_F_MKDIR));
    struct fat_entry dir; CHECK(!fat_lookup(&volumes[0],volumes[0].root,"Q3ADEMO",&dir) && dir.first);
    dir_lo=volumes[0].data_sector+(uint64_t)(dir.first-2)*volumes[0].spc; dir_hi=dir_lo+volumes[0].spc;
    /* A volatile device write cache: only a flush makes writes stable. */
    disk[0].reorder=true;
    stream_pattern(user); reopen_pattern(user); mixed_pattern(user);
    disk[0].reorder=false;
    fs_request_leave(&scope);
    CHECK(!ua_munmap(client->memory,user,131072));
    client->w32=0; CHECK(!core_allocations); all_closed(); stop_collect(client);
    CHECK(!vfs_detach(&vfs,2)); vfs_destroy(&vfs); cache_destroy(&cache); fake_close(&disk[0]);
    CHECK(!pages_used); free(ram); puts("PASS fx-w32write Win32 WriteFile cost per call, explicit flush durability, exact bytes"); return 0;
}
