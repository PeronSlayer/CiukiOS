/* fx-fatscan: the free-cluster search of a FAT write on the trial's busy
 * volume (fatscan.py builds it: about 100,000 used 4 KiB clusters, a 4-cluster
 * file in a low hole, the 11,439 clusters of pak0.pk3 after it, free space
 * after those). Per installer write it measures FAT entry decodes (free
 * probes included), FAT sector fetches, shared-cache lookups and the host
 * time of the write's SCAN phase (the fx-q3io cost record).
 *   rewind: production Win32 path. Before each installer file the low file is
 *           rewritten (CREATE_ALWAYS, 16 KiB): its release used to lower the
 *           hint to the hole, its rewrite took the hole back, so every
 *           installer WriteFile (14,092 bytes, new file, two flushes) walked
 *           the 11,439 pak0 entries again.
 *   busy:   FAT transactions. The low writer truncates its file and appends
 *           16 KiB; while it waits for device I/O (writer turn suspended) with
 *           its clusters claimed, the installer's 14,092-byte append runs.
 *           The claimed clusters are busy for the installer; the low
 *           writer's later publication used to restore its own, lower hint.
 * Bounds (not with --baseline): per installer write at most FREE_PROBES
 * decodes and FETCHES FAT sector fetches; the volume's hint ends past every
 * allocation. Every byte is read back. SPDX-License-Identifier: GPL-2.0-only */
#define CHAINCACHE_PATHS
#include "../win32/kernel32_files.c"
#include <time.h>
#define ROUNDS 24u
#define INSTALL_BYTES 14092u
#define LOW_BYTES 16384u
/* FAT entry decodes of a write (chain_steps: free probes, the low writer's
 * busy claims, re-reads after each claim) and FAT sector fetches. Measured
 * after the fix: 4 and 4 (rewind), 9 and 9 (busy); before: 11,490. */
#define FREE_PROBES 32u
#define FETCHES 16u
void fs_read_observer(const struct fs_read_evidence *e) { (void)e; }
static char cost_lines[10][256]; static unsigned cost_count;
void w32_cost_observer(const char *line) {
    if (cost_count<10) snprintf(cost_lines[cost_count],sizeof(cost_lines[0]),"%s",line);
    cost_count++;
}
static uint32_t cost_field(const char *prefix,const char *name) {
    for (unsigned i=0;i<cost_count && i<10;i++) if (!strncmp(cost_lines[i],prefix,strlen(prefix))) {
        char key[32]; snprintf(key,sizeof(key)," %s=",name);
        const char *at=strstr(cost_lines[i],key); CHECK(at);
        return (uint32_t)strtoul(at+strlen(key),0,10);
    }
    CHECK(!"cost line"); return 0;
}
static uint64_t now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return (uint64_t)t.tv_sec*1000000u+(uint64_t)t.tv_nsec/1000u; }
static uint8_t byte_at(uint32_t salt,uint32_t at) { return (uint8_t)(at*13u+(at>>9)*7u+salt); }
static uint8_t buf[65536];
static bool baseline;
static uint32_t low_first, frontier;
struct tally { uint64_t writes,steps,reads,lookups,scan_us,us; uint32_t max_steps,max_reads,max_lookups,max_scan_us; };
static struct tally all;
static void count(uint32_t steps,uint32_t reads,uint32_t lookups,uint32_t scan_us,uint64_t us) {
    all.writes++; all.steps+=steps; all.reads+=reads; all.lookups+=lookups; all.scan_us+=scan_us; all.us+=us;
    if (steps>all.max_steps) all.max_steps=steps;
    if (reads>all.max_reads) all.max_reads=reads;
    if (lookups>all.max_lookups) all.max_lookups=lookups;
    if (scan_us>all.max_scan_us) all.max_scan_us=scan_us;
    if (!baseline && (steps>FREE_PROBES || reads>FETCHES)) {
        fprintf(stderr,"FATSCAN installer write %llu over bound: decodes=%u fat_reads=%u lookups=%u\n",
            (unsigned long long)all.writes,steps,reads,lookups);
        CHECK(!"fx-fatscan per-write bound");
    }
}
static void report(const char *mode) {
    uint64_t n=all.writes ? all.writes : 1;
    printf("FATSCAN mode=%s writes=%llu mean_decodes=%llu max_decodes=%u mean_fat_reads=%llu max_fat_reads=%u"
        " mean_lookups=%llu max_lookups=%u mean_scan_us=%llu max_scan_us=%u mean_write_us=%llu next_free=%u\n",
        mode,(unsigned long long)all.writes,(unsigned long long)(all.steps/n),all.max_steps,
        (unsigned long long)(all.reads/n),all.max_reads,(unsigned long long)(all.lookups/n),all.max_lookups,
        (unsigned long long)(all.scan_us/n),all.max_scan_us,(unsigned long long)(all.us/n),volumes[0].next_free);
}
static void check_hint(void);
/* ---- rewind: the production Win32 path ---- */
static uint32_t win32_open(const char *path,uint32_t access,uint32_t share,uint32_t disposition) {
    struct ciuki_w32_file_args a=open_request(path,access,share,disposition);
    CHECK(a.result && (!a.error || (a.error==183 && (disposition==2 || disposition==4)))); return a.result;
}
static struct ciuki_w32_file_args w32(struct ciuki_w32_file_args a) { CHECK(!w32_file_call(client_thread,&a) && !a.error); return a; }
static void w32_write(uint32_t h,uint32_t user,uint32_t salt,uint32_t n,bool measure) {
    for (uint32_t i=0;i<n;i++) buf[i]=byte_at(salt,i);
    CHECK(!ua_write(client->memory,user,buf,n));
    struct fs_read_evidence evidence={0};
    struct vfs_request request=*fs_request_current(); request.read_evidence=&evidence;
    struct fs_request_scope scope; fs_request_enter(&scope,&request);
    uint64_t lookups=cache.lookups, t0=now_us(); cost_count=0;
    struct ciuki_w32_file_args a=w32((struct ciuki_w32_file_args){.action=W32_F_WRITE,.handle=h,.buffer=user,.bytes=n});
    uint64_t us=now_us()-t0;
    fs_request_leave(&scope); CHECK(a.result==n);
    if (measure) count(evidence.chain_steps,evidence.fat_reads,(uint32_t)(cache.lookups-lookups),
        cost_field("[win32] write-cost-us-fat ","scan"),us);
}
static void w32_verify(const char *path,uint32_t salt,uint32_t n,uint32_t user) {
    uint32_t h=win32_open(path,0x80000000u,7,3);
    struct ciuki_w32_file_args a=w32((struct ciuki_w32_file_args){.action=W32_F_READ,.handle=h,.buffer=user,.bytes=65536});
    CHECK(a.result==n && !ua_read(client->memory,buf,user,n));
    for (uint32_t i=0;i<n;i++) CHECK(buf[i]==byte_at(salt,i));
    close_handle(h);
}
static void rewind_mode(void) {
    CHECK(!vfs_attach(&vfs,2,&volumes[0]) && !files_attach(&vfs,&space));
    client_thread=make_process(proc_supervisor(),&client); g_current=client_thread->task; g_current->state=T_RUNNING;
    static struct w32_process state; client->w32=&state;
    client->cwd=space->root; px_retain(client->cwd); client->cwd_retain=px_retain; client->cwd_release=px_release;
    struct ciuki_mmap_args map={.size=sizeof(map),.length=65536,.prot=PROT_READ|PROT_WRITE,.flags=MAP_PRIVATE|MAP_ANONYMOUS,.fd=-1};
    uint32_t user=(uint32_t)ua_mmap(client->memory,&map); CHECK((int32_t)user>0);
    struct vfs_request request={.deadline=UINT64_MAX,.now=win32_file_now,.pause=win32_file_pause,.site="win32",.operation="write"};
    struct fs_request_scope scope; fs_request_enter(&scope,&request);
    CHECK(!path_request("C:\\Q3ADEMO",W32_F_MKDIR));
    char path[64];
    for (uint32_t i=0;i<ROUNDS;i++) {
        /* The other writer: its small file in the low hole, rewritten whole. */
        uint32_t r=win32_open("C:\\REG.DAT",0x40000000u,0,2);
        w32_write(r,user,0x40+i,LOW_BYTES,false); close_handle(r);
        snprintf(path,sizeof(path),"C:\\Q3ADEMO\\FILE%04u.DAT",i);
        uint32_t h=win32_open(path,0x40000000u,0,2);
        w32_write(h,user,i,INSTALL_BYTES,true);
        (void)w32((struct ciuki_w32_file_args){.action=W32_F_FLUSH,.handle=h});
        (void)w32((struct ciuki_w32_file_args){.action=W32_F_FLUSH,.handle=h});
        close_handle(h);
    }
    report("rewind");
    for (uint32_t i=0;i<ROUNDS;i++) { snprintf(path,sizeof(path),"C:\\Q3ADEMO\\FILE%04u.DAT",i); w32_verify(path,i,INSTALL_BYTES,user); }
    w32_verify("C:\\REG.DAT",0x40+ROUNDS-1,LOW_BYTES,user);
    check_hint();
    fs_request_leave(&scope);
    CHECK(!ua_munmap(client->memory,user,65536));
    client->w32=0; CHECK(!core_allocations); all_closed(); stop_collect(client);
    CHECK(!vfs_detach(&vfs,2)); vfs_destroy(&vfs);
}
/* ---- busy: FAT transactions, the low writer suspended with its claims ---- */
static int g_enter(void *ctx) { (void)ctx; return 0; }
static void g_leave(void *ctx) { (void)ctx; }
static void g_resume(void *ctx) { (void)ctx; }
static int g_try_resume(void *ctx) { (void)ctx; return 1; }
static struct fat_entry install, low;
static bool armed;
static unsigned installs;
static int tx(struct fat_transaction_args a,const struct fat_transaction_guard *g) {
    a.sequence=volumes[0].mutation_sequence; return fat_transaction_run(&volumes[0],&a,g);
}
static const struct fat_transaction_guard plain={.enter=g_enter,.leave=g_leave,.retire=g_leave};
/* The installer's append, while the low writer's turn is suspended. */
static void g_suspend(void *ctx) {
    (void)ctx;
    if (!armed) return;
    armed=false;
    static uint8_t data[INSTALL_BYTES];
    for (uint32_t i=0;i<INSTALL_BYTES;i++) data[i]=byte_at(installs,install.size+i);
    struct fs_read_evidence evidence={0};
    struct vfs_request request=*fs_request_current(); request.read_evidence=&evidence;
    struct fs_request_scope scope; fs_request_enter(&scope,&request);
    uint64_t lookups=cache.lookups, t0=now_us(); size_t done=0;
    CHECK(!tx((struct fat_transaction_args){.op=FAT_TX_WRITE,.entry=&install,.position=install.size,
        .data=data,.size=INSTALL_BYTES,.done=&done},&plain) && done==INSTALL_BYTES);
    uint64_t us=now_us()-t0;
    fs_request_leave(&scope);
    count(evidence.chain_steps,evidence.fat_reads,(uint32_t)(cache.lookups-lookups),0,us);
    installs++;
}
static void busy_mode(void) {
    struct fat_volume *v=&volumes[0];
    const struct fat_transaction_guard suspending={.enter=g_enter,.leave=g_leave,.retire=g_leave,
        .suspend=g_suspend,.resume=g_resume,.try_resume=g_try_resume};
    struct vfs_request request={.deadline=UINT64_MAX,.now=win32_file_now,.pause=win32_file_pause,.site="fatscan",.operation="write"};
    struct fs_request_scope scope; fs_request_enter(&scope,&request);
    CHECK(!fat_lookup(v,v->root,"REG.DAT",&low) && low.first==low_first);
    CHECK(!tx((struct fat_transaction_args){.op=FAT_TX_CREATE,.directory=v->root,.name="INSTALL.DAT",.entry=&install},&plain));
    static uint8_t data[LOW_BYTES];
    for (uint32_t i=0;i<ROUNDS;i++) {
        CHECK(!tx((struct fat_transaction_args){.op=FAT_TX_TRUNCATE,.entry=&low},&plain) && !low.size);
        for (uint32_t k=0;k<LOW_BYTES;k++) data[k]=byte_at(0x40+i,k);
        armed=true; size_t done=0;
        CHECK(!tx((struct fat_transaction_args){.op=FAT_TX_WRITE,.entry=&low,.position=0,.data=data,
            .size=LOW_BYTES,.done=&done},&suspending) && done==LOW_BYTES);
        CHECK(!armed); /* the installer ran while the low writer held its claims */
    }
    report("busy");
    CHECK(installs==ROUNDS && install.size==ROUNDS*INSTALL_BYTES);
    /* Every installer chunk and the low file, byte for byte. */
    struct fat_entry e; CHECK(!fat_lookup(v,v->root,"INSTALL.DAT",&e) && e.size==install.size);
    for (uint32_t r=0;r<ROUNDS;r++) {
        size_t done=0; CHECK(!fat_read(v,&e,(uint64_t)r*INSTALL_BYTES,buf,INSTALL_BYTES,&done) && done==INSTALL_BYTES);
        for (uint32_t i=0;i<INSTALL_BYTES;i++) CHECK(buf[i]==byte_at(r,r*INSTALL_BYTES+i));
    }
    CHECK(!fat_lookup(v,v->root,"REG.DAT",&e) && e.size==LOW_BYTES);
    size_t done=0; CHECK(!fat_read(v,&e,0,buf,LOW_BYTES,&done) && done==LOW_BYTES);
    for (uint32_t i=0;i<LOW_BYTES;i++) CHECK(buf[i]==byte_at(0x40+ROUNDS-1,i));
    check_hint();
    fs_request_leave(&scope);
}
/* The hint is past the last cluster any write allocated: no search restarts
 * behind an allocation (FSInfo FSI_Nxt_Free semantics). */
static void check_hint(void) {
    struct fat_volume *v=&volumes[0]; uint32_t last=0;
    for (uint32_t c=2;c<v->clusters+2;c++) { uint32_t n; CHECK(!fat_get_cluster(v,c,&n)); if (n && c>=frontier) last=c; }
    printf("FATSCAN hint next_free=%u last_allocated=%u\n",v->next_free,last);
    if (!baseline) CHECK(v->next_free==last+1);
}
int main(int argc,char **argv) {
    setvbuf(stdout,NULL,_IONBF,0);
    CHECK(argc==5 || (argc==6 && !strcmp(argv[5],"--baseline")));
    baseline=argc==6;
    low_first=(uint32_t)strtoul(argv[3],0,10); frontier=(uint32_t)strtoul(argv[4],0,10);
    ram=calloc(HOST_PAGES,PAGE_SIZE); CHECK(ram); controller.state=T_RUNNING; g_current=&controller; proc_init();
    CHECK(!fake_open(&disk[0],argv[1])); CHECK(!cache_init(&cache,32u*1024u*1024u)); vfs_init(&vfs);
    CHECK(!fat_mount(&volumes[0],&cache,&disk[0].dev,0,disk[0].dev.capacity,true) && volumes[0].spc==8);
    printf("FATSCAN clusters=%u free=%u next_free=%u low=%u frontier=%u\n",volumes[0].clusters,
        volumes[0].free_clusters,volumes[0].next_free,low_first,frontier);
    if (!strcmp(argv[2],"rewind")) rewind_mode();
    else { CHECK(!strcmp(argv[2],"busy")); busy_mode(); }
    if (strcmp(argv[2],"rewind")) { CHECK(!fat_unmount(&volumes[0])); vfs_destroy(&vfs); }
    cache_destroy(&cache); fake_close(&disk[0]);
    CHECK(!pages_used); free(ram);
    printf("PASS fx-fatscan mode=%s installer writes bounded per write, hint past every allocation, exact bytes\n",argv[2]);
    return 0;
}
