/* Real native/Win32/DOS/IFS entry points, shared byte and FAT-step oracle.
 * Hardware, user memory and guest call frames use the existing host fixtures.
 * SPDX-License-Identifier: GPL-2.0-only */
#define CHAINCACHE_PATHS
#include "../win32/kernel32_files.c"
#include "../../../src/kernel/vm/dos_file_hook.h"
#include "../../../src/kernel/vm/dos_unified_ifs.h"
#define PAK_BYTES (18254423u+21696u)
static uint8_t guest_memory[0x110000],read_buffer[65536];
static struct vfs_table dos_table;
static struct dos_file dos;
static struct dos_unified unified;
static struct dfv2_ifs ifs;
static struct dfv2_backend backend;
static uint32_t steps;
static bool baseline,irregular;
void fs_read_observer(const struct fs_read_evidence *e) {
    const struct vfs_request *r=fs_request_current();
    if (!r || !r->read_evidence) steps+=e->chain_steps;
}
static uint8_t pak_byte(uint32_t at) { return (uint8_t)(at*7u+(at>>9)*131u+(at>>17)); }
static bool guest_check(void *arg,uint32_t at,size_t n,bool wr) {
    (void)arg; (void)wr; return at<sizeof(guest_memory) && n<=sizeof(guest_memory)-at;
}
static void guest_read(void *arg,uint32_t at,void *b,size_t n) { (void)arg; memcpy(b,guest_memory+at,n); }
static void guest_write(void *arg,uint32_t at,const void *b,size_t n) { (void)arg; memcpy(guest_memory+at,b,n); }
static void guest_release(void *arg) { (void)arg; }
static uint64_t guest_now(void *arg) { (void)arg; return (uint64_t)fs_now_ms()*1000u; }
static void guest_pause(void *arg) { (void)arg; }
static const struct dos_file_ops guest_ops={.check=guest_check,.read=guest_read,.write=guest_write,
    .release=guest_release,.wall=guest_now,.monitor=guest_now,.pause=guest_pause};
static struct dos_file_frame dos_call(uint16_t ax,uint16_t bx,uint16_t cx,uint16_t dx) {
    struct dos_file_frame f={.ax=ax,.bx=bx,.cx=cx,.dx=dx,.ds=0x5000,.es=0x5000};
    CHECK(dos_file_dispatch(&dos,&f,DOS_FILE_V86,0x21)==DOS_FILE_DONE && !(f.flags&1)); return f;
}
static struct dfv2_call ifs_call(uint16_t ax,uint16_t n,unsigned slot) {
    struct dfv2_call k={.ax=ax,.es=(uint16_t)(0x9500+0x10*slot),.cx=n}; struct dfv2_critical c={0};
    CHECK(backend.request(backend.arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_DONE && !(k.flags&1) && !c.raise); return k;
}
static int mount_ifs(void *arg,struct dfv2_ifs *s) { (void)arg; return dfv2_ifs_map(s,2,&dos_table,2,false); }
static void dos_setup(void) {
    CHECK(!vfs_table_init(&vfs,&dos_table,2)); dos_file_init(&dos,1,1,&guest_ops);
    struct dos_file_binding b={{0,0x8000},{0,0x8100},{0,0x8200},{0,0x8300},0x30,128,
        {0x1050,0xf000},{0,0x8400},{0,0x8500},{0,0x8600},{0x10,0x8600}};
    fs_wr16(guest_memory+0x90,0x1234); fs_wr16(guest_memory+0x92,0x7000);
    CHECK(!dos_file_bind(&dos,&b) && !dos_file_map(&dos,2,&dos_table,2,false));
    static const char *devices[]={"CON","AUX","PRN","NUL"};
    for (unsigned i=0;i<4;i++) {
        uint32_t at=0x87000+0x20*i; fs_wr16(guest_memory+at+4,0x8000);
        memcpy(guest_memory+at+10,devices[i],strlen(devices[i]));
        CHECK(!dos_file_register_device(&dos,devices[i],(struct dos_file_far){(uint16_t)(0x20*i),0x8700},i==3 ? 0x84 : 0x83));
    }
    CHECK(!dos_file_register_dpb(&dos,2,(struct dos_file_far){0,0x8800}));
    CHECK(!dos_file_lifecycle(&dos,DOS_FILE_PSP_CREATE,0x2000,0,(struct dos_file_far){0,0x2100}));
    struct dfv2_layout *l=&unified.layout;
    l->cds=(struct dos_file_far){0,0x9000}; l->cds_count=26; l->cds_stride=88;
    l->sda=(struct dos_file_far){0,0x9200}; l->sda_bytes=0x78c;
    l->sft_count=2; l->slot[0]=(struct dos_file_far){0,0x9500}; l->slot[1]=(struct dos_file_far){0,0x9510};
    l->field[DFV2_DRIVE]=(struct dos_file_far){0x16,0x9200};
    l->drive_dpb=(struct dos_file_far){0,0x9300}; l->lol=(struct dos_file_far){0,0x9400};
    guest_memory[0x92016]=2;
    uint8_t *cds=guest_memory+0x90000+88*2;
    memcpy(cds,"C:\\",4); fs_wr16(cds+0x43,0x4000); fs_wr16(cds+0x4f,2); fs_wr16(cds+0x47,0x8800);
    struct dfv2_ifs_host host={.mount=mount_ifs};
    dfv2_ifs_init(&ifs,&unified,&guest_ops,&host,1,1); dfv2_ifs_backend(&ifs,&backend);
    unified.staged=l; CHECK(!backend.prepare(backend.arg,DFV2_EVENT_BIND,0x2000,0));
    backend.commit(backend.arg,DFV2_EVENT_BIND,0x2000); unified.staged=0; CHECK(ifs.active);
}
enum path_kind { NATIVE_READ,NATIVE_PREAD,WIN32_READ,DOS_READ,IFS_READ };
static const char *names[]={"native-read","native-pread","Win32-ReadFile","DOS-3Fh","unified-IFS"};
static unsigned open_path(enum path_kind kind) {
    if (kind<=NATIVE_PREAD) { int fd=file_open(client,"/PAK0.PAK",O_RDONLY,0); if (fd<0) fprintf(stderr,"chaincache native open=%d\n",fd); CHECK(fd>=0); return (unsigned)fd; }
    if (kind==WIN32_READ) {
        put_path(USER,"C:\\PAK0.PAK");
        struct ciuki_w32_file_args a={.action=W32_F_OPEN,.path=USER,.access=0x80000000u,.share=3,.disposition=3};
        CHECK(!w32_file_call(client_thread,&a) && !a.error); return a.result;
    }
    if (kind==DOS_READ) { strcpy((char *)guest_memory+0x50100,"C:\\PAK0.PAK"); return dos_call(0x3d40,0,0,0x100).ax; }
    strcpy((char *)guest_memory+0x92000+DFV2_SDA_FN1,"C:\\PAK0.PAK");
    unsigned slot=ifs.file[0].used ? 1u : 0u; CHECK(!ifs.file[slot].used);
    uint8_t *sft=guest_memory+0x95000+0x100*slot; memset(sft,0,59); fs_wr16(sft,1); fs_wr16(sft+2,0x40); fs_wr16(sft+0x31,0x2000);
    (void)ifs_call(0x1116,0,slot); return slot;
}
static uint32_t read_path(enum path_kind kind,unsigned h,uint32_t at,uint32_t n,uint32_t user) {
    steps=0;
    if (kind<=NATIVE_PREAD) {
        struct file_description *d=file_fd(client,(int)h); size_t done; int64_t position;
        if (kind==NATIVE_READ) CHECK(!locked_seek(d,at,SEEK_SET,&position) && position==at);
        vfs_lock(&vfs,0); int e=file_io_locked(d,read_buffer,n,false,kind==NATIVE_PREAD,at,&done); vfs_unlock(&vfs);
        CHECK(!e && done==n && (kind!=NATIVE_PREAD || d->position==0));
    } else if (kind==WIN32_READ) {
        struct ciuki_w32_file_args a={.action=W32_F_SEEK,.handle=h,.low=at}; CHECK(!w32_file_call(client_thread,&a) && !a.error);
        a=(struct ciuki_w32_file_args){.action=W32_F_READ,.handle=h,.buffer=user,.bytes=n};
        CHECK(!w32_file_call(client_thread,&a) && !a.error && a.result==n);
        CHECK(!ua_read(client->memory,read_buffer,user,n));
    } else if (kind==DOS_READ) {
        (void)dos_call(0x4200,(uint16_t)h,(uint16_t)(at>>16),(uint16_t)at);
        CHECK(dos_call(0x3f00,(uint16_t)h,(uint16_t)n,0x400).ax==n); memcpy(read_buffer,guest_memory+0x50400,n);
    } else {
        fs_wr32(guest_memory+0x95015+0x100*h,at); fs_wr16(guest_memory+0x92000+DFV2_SDA_DTA,0x400);
        fs_wr16(guest_memory+0x92000+DFV2_SDA_DTA+2,0x5000);
        CHECK(ifs_call(0x1108,(uint16_t)n,h).cx==n); memcpy(read_buffer,guest_memory+0x50400,n);
    }
    for (uint32_t i=0;i<n;i++) CHECK(read_buffer[i]==pak_byte(at+i));
    return steps;
}
static void close_path(enum path_kind kind,unsigned h) {
    if (kind<=NATIVE_PREAD) CHECK(!file_close(client,(int)h));
    else if (kind==WIN32_READ) close_handle(h);
    else if (kind==DOS_READ) (void)dos_call(0x3e00,(uint16_t)h,0,0);
    else (void)ifs_call(0x1106,0,h);
}
static void workload(enum path_kind kind,uint32_t user) {
    unsigned h=open_path(kind); uint32_t learning=read_path(kind,h,PAK_BYTES-21696u,1216,user);
    /* Learn the final partial cluster too, then verify repeated backward
     * seeks and random lumps over all three physical runs. */
    learning+=read_path(kind,h,PAK_BYTES-28u,28,user);
    uint32_t seed=0x1996u,worst=0,small=0; uint64_t total=0;
    for (unsigned i=0;i<240;i++) {
        seed=seed*1664525u+1013904223u;
        uint32_t n=i%4==0 ? 28u : i%4==1 ? 512u : i%4==2 ? 4096u : 16384u;
        uint32_t at=seed%(PAK_BYTES-n),cost=read_path(kind,h,at,n,user);
        total+=cost; if (cost>worst) worst=cost; if (n==28 && cost>small) small=cost;
    }
    uint32_t sequential=0;
    for (uint32_t at=0;at<PAK_BYTES;at+=4096) {
        uint32_t n=PAK_BYTES-at<4096 ? PAK_BYTES-at : 4096;
        uint32_t cost=read_path(kind,h,at,n,user); if (cost>sequential) sequential=cost;
    }
    printf("CHAINCACHE path=%s bytes=%u cluster=4096 learn=%u random_total=%llu random_max=%u tiny_max=%u sequential_max=%u\n",
        names[kind],PAK_BYTES,learning,(unsigned long long)total,worst,small,sequential);
    if (!baseline && !irregular) CHECK(worst<=4 && small<=2 && sequential<=4);
    CHECK(worst<=PAK_BYTES/4096u+40 && sequential<=4);
    {
        unsigned peer=open_path(kind);
        uint32_t independent;
        uint32_t cold_max=0;
        for (uint32_t at=0;at<PAK_BYTES;at+=4096) {
            uint32_t n=PAK_BYTES-at<4096 ? PAK_BYTES-at : 4096;
            uint32_t cost=read_path(kind,peer,at,n,user); if (cost>cold_max) cold_max=cost;
        }
        CHECK(cold_max<=4);
        close_path(kind,peer);
        peer=open_path(kind);
        independent=read_path(kind,peer,PAK_BYTES-28u,28,user);
        bool shared=kind<=WIN32_READ; /* fx-chainwalk: px identities share their runs */
        if (!shared) CHECK(independent>=PAK_BYTES/4096u-1); /* legacy DOS tables: a separate open learns again */
        else if (!baseline && !irregular) CHECK(independent<=2);
        else CHECK(independent<=PAK_BYTES/4096u+40);
        close_path(kind,peer);
        /* fx-chainwalk: the Quake III Demo setup's pattern, one open, seek,
         * small read and close per access near the end of its archive. */
        uint32_t reopen_max=0;
        for (unsigned i=0;i<48;i++) {
            uint32_t at=PAK_BYTES-28u-(i%6)*24000u-(i%5)*1500u;
            peer=open_path(kind); uint32_t cost=read_path(kind,peer,at,28,user); close_path(kind,peer);
            if (cost>reopen_max) reopen_max=cost;
        }
        if (shared && !baseline && !irregular) CHECK(reopen_max<=2);
        CHECK(reopen_max<=PAK_BYTES/4096u+40);
        if (!baseline) CHECK(read_path(kind,h,PAK_BYTES-28u,28,user)<=2);
        printf("CHAINCACHE independent=%s cold_sequential_max=%u peer_learn=%u reopen_max=%u\n",names[kind],cold_max,independent,reopen_max);
    }
    close_path(kind,h);
}
/* fx-chainwalk: forget the identity's shared runs so the next first read is cold. */
static void forget_shared_runs(void) {
    int fd=file_open(client,"/PAK0.PAK",O_RDONLY,0); CHECK(fd>=0);
    struct px_node *node=file_fd(client,fd)->node; kfree(node->runs); node->runs=0; CHECK(!file_close(client,fd));
}
static void generation_checks(uint32_t user) {
    forget_shared_runs();
    unsigned h=open_path(NATIVE_PREAD);
    CHECK(read_path(NATIVE_PREAD,h,PAK_BYTES-28u,28,user)>=PAK_BYTES/4096u-1);
    struct file_description *reader=file_fd(client,(int)h);
    struct fat_cursor before=reader->fat_cursor;
    CHECK(before.cluster && before.generation==reader->node->entry.chain_generation);
    int peer=file_open(client,"/PAK0.PAK",O_RDWR,0); CHECK(peer>=0);
    struct file_description *writer=file_fd(client,peer); CHECK(reader!=writer && reader->node==writer->node);
    size_t done;
    for (unsigned i=0;i<28;i++) read_buffer[i]=pak_byte(i);
    vfs_lock(&vfs,0); int e=file_io_locked(writer,read_buffer,28,true,true,0,&done); vfs_unlock(&vfs);
    CHECK(!e && done==28 && reader->node->entry.chain_generation==before.generation);
    CHECK(read_path(NATIVE_PREAD,h,PAK_BYTES-28u,28,user)<=2);
    /* Truncate uses the production COW entry switch. An independent reader
     * must retire every old run before using the replacement chain. */
    CHECK(!locked_truncate(writer,4096));
    CHECK(reader->node->entry.chain_generation!=before.generation && reader->node->entry.first!=before.first);
    CHECK(read_path(NATIVE_PREAD,h,0,28,user)<=2 && reader->fat_cursor.generation==reader->node->entry.chain_generation);
    uint64_t generation=reader->fat_cursor.generation;
    memset(read_buffer,0x6b,4096);
    vfs_lock(&vfs,0); e=file_io_locked(writer,read_buffer,4096,true,true,4096,&done); vfs_unlock(&vfs);
    CHECK(!e && done==4096 && reader->node->entry.chain_generation!=generation);
    vfs_lock(&vfs,0); e=file_io_locked(reader,read_buffer,4096,false,true,4096,&done); vfs_unlock(&vfs);
    CHECK(!e && done==4096 && reader->fat_cursor.generation==reader->node->entry.chain_generation);
    for (unsigned i=0;i<4096;i++) CHECK(read_buffer[i]==0x6b);
    /* fx-chainwalk: shared runs of the retired chains are never adopted by a new open. */
    CHECK(reader->node->runs && reader->node->runs->generation==reader->node->entry.chain_generation);
    int fresh=file_open(client,"/PAK0.PAK",O_RDONLY,0); CHECK(fresh>=0);
    memset(read_buffer,0,4096);
    vfs_lock(&vfs,0); e=file_io_locked(file_fd(client,fresh),read_buffer,4096,false,true,4096,&done); vfs_unlock(&vfs);
    CHECK(!e && done==4096); for (unsigned i=0;i<4096;i++) CHECK(read_buffer[i]==0x6b);
    CHECK(!file_close(client,fresh));
    CHECK(!file_close(client,peer)); close_path(NATIVE_PREAD,h);
    puts("PASS chaincache two native descriptions: overwrite preserves runs, COW truncate/extend retire runs, peer sees exact new bytes");
}
static struct file_description *unlinked_writer;
static uint32_t unlinked_old_first;
static uint64_t unlinked_old_generation;
static bool reclaim_seen, cancel_reclaim, reclaim_cancelled, fail_reclaim_flush;
static int (*device_flush)(struct blkdev *);
static bool reclaim_stopped(void *arg) { (void)arg; return reclaim_cancelled; }
static int reclaim_flush(struct blkdev *dev) {
    if (fail_reclaim_flush) { fail_reclaim_flush=false; return -FS_EAGAIN; }
    return device_flush(dev);
}
static void reclaim_observe(void *arg,uint64_t group,enum fat_publication_stage stage,char event,int error) {
    (void)arg; (void)group; (void)error;
    if (stage!=FAT_P_RECLAIM || event!='G') return;
    CHECK(!reclaim_seen); reclaim_seen=true;
    /* The shared volatile entry must be visible at the first reclaim
     * publication, before the failure, while both descriptions are live. */
    const struct fat_entry *e=&unlinked_writer->node->entry;
    CHECK(e->index==UINT32_MAX && e->first!=unlinked_old_first && e->size==4096 &&
        e->chain_generation!=unlinked_old_generation);
    if (cancel_reclaim) reclaim_cancelled=true;
    else fail_reclaim_flush=true;
}
static void unlinked_failure_checks(void) {
    for (unsigned renamed=0;renamed<2;renamed++) for (unsigned cancelled=0;cancelled<2;cancelled++) {
        int fd=file_open(client,"/CCVICTIM.BIN",O_CREAT|O_EXCL|O_RDWR,0600); CHECK(fd>=0);
        for (unsigned i=0;i<12288;i++) read_buffer[i]=(uint8_t)(i*13u+(i>>9));
        CHECK(io(fd,read_buffer,12288,true,true,0)==12288);
        int peer=file_open(client,"/CCVICTIM.BIN",O_RDONLY,0); CHECK(peer>=0);
        struct file_description *writer=file_fd(client,fd), *reader=file_fd(client,peer);
        CHECK(writer!=reader && writer->node==reader->node);
        CHECK(io(fd,read_buffer,28,false,true,8192)==28 && io(peer,read_buffer,28,false,true,8192)==28);
        unlinked_writer=writer; unlinked_old_first=writer->node->entry.first;
        unlinked_old_generation=writer->node->entry.chain_generation;
        CHECK(writer->fat_cursor.generation==unlinked_old_generation && reader->fat_cursor.generation==unlinked_old_generation);
        if (renamed) {
            int source=file_open(client,"/CCSOURCE.BIN",O_CREAT|O_EXCL|O_RDWR,0600); CHECK(source>=0);
            CHECK(io(source,read_buffer,28,true,true,0)==28 && !file_close(client,source));
            CHECK(!rename_path("/CCSOURCE.BIN","/CCVICTIM.BIN"));
        } else CHECK(!remove_path_native("/CCVICTIM.BIN",false));
        CHECK(!reader->node->linked && reader->node->entry.index==UINT32_MAX);
        reclaim_seen=false; reclaim_cancelled=false; fail_reclaim_flush=false; cancel_reclaim=cancelled;
        struct vfs_request request=*fs_request_current(); request.cancelled=reclaim_stopped;
        struct fs_request_scope scope; fs_request_enter(&scope,&request);
        volumes[0].publication_observer=reclaim_observe;
        device_flush=disk[0].dev.flush; disk[0].dev.flush=reclaim_flush;
        int error=locked_truncate(writer,4096);
        disk[0].dev.flush=device_flush; volumes[0].publication_observer=0;
        fs_request_leave(&scope); reclaim_cancelled=false;
        CHECK(reclaim_seen && !fail_reclaim_flush && error==px_error(cancelled ? -VFS_ECANCELLED : -FS_EAGAIN));
        CHECK(!volumes[0].readonly && !volumes[0].transactions && !cache.reserved_bytes);
        CHECK(reader->node->entry.first!=unlinked_old_first && reader->node->entry.size==4096 &&
            reader->node->entry.chain_generation!=unlinked_old_generation);
        /* Both old cursors are still present. Allocate the freed clusters
         * to a distinct file before either reader gets to refresh them. */
        CHECK(writer->fat_cursor.generation==unlinked_old_generation && reader->fat_cursor.generation==unlinked_old_generation);
        int reuse=file_open(client,"/CCREUSE.BIN",O_CREAT|O_EXCL|O_RDWR,0600); CHECK(reuse>=0);
        memset(read_buffer,0xe9,12288); CHECK(io(reuse,read_buffer,12288,true,true,0)==12288);
        CHECK(file_fd(client,reuse)->node->entry.first==unlinked_old_first);
        for (unsigned i=0;i<2;i++) {
            CHECK(io(i ? peer : fd,read_buffer,12288,false,true,0)==4096);
            for (unsigned k=0;k<4096;k++) CHECK(read_buffer[k]==(uint8_t)(k*13u+(k>>9)));
            CHECK(io(i ? peer : fd,read_buffer,28,false,true,8192)==0);
        }
        CHECK(writer->fat_cursor.generation==reader->node->entry.chain_generation &&
            reader->fat_cursor.generation==reader->node->entry.chain_generation);
        CHECK(!file_close(client,fd) && !file_close(client,peer));
        CHECK(io(reuse,read_buffer,12288,false,true,0)==12288);
        for (unsigned i=0;i<12288;i++) CHECK(read_buffer[i]==0xe9);
        CHECK(!file_close(client,reuse) && !remove_path_native("/CCREUSE.BIN",false));
        if (renamed) CHECK(!remove_path_native("/CCVICTIM.BIN",false));
        printf("PASS chaincache %s COW truncate: %s after reclaim publication, two stale cursors retired before reused-cluster reads\n",
            renamed ? "rename-over" : "unlinked",cancelled ? "cancellation" : "EAGAIN fault");
    }
}
static void win32_evidence_checks(uint32_t user) {
    forget_shared_runs();
    unsigned h=open_path(WIN32_READ);
    struct fs_read_evidence parent={.bytes=17,.hits=7,.chain_steps=11};
    struct vfs_request request=*fs_request_current(); request.read_evidence=&parent;
    struct fs_request_scope scope; fs_request_enter(&scope,&request);
    struct ciuki_w32_file_args a={.action=W32_F_SEEK,.handle=h,.low=PAK_BYTES-28u};
    CHECK(!w32_file_call(client_thread,&a) && !a.error);
    a=(struct ciuki_w32_file_args){.action=W32_F_READ,.handle=h,.buffer=user,.bytes=28};
    CHECK(!w32_file_call(client_thread,&a) && !a.error && a.result==28);
    CHECK(parent.chain_steps>=11+PAK_BYTES/4096u-1 && parent.hits==7+observed_read_hits && parent.bytes==17);
    uint32_t cold_steps=parent.chain_steps;
    a=(struct ciuki_w32_file_args){.action=W32_F_SEEK,.handle=h,.low=PAK_BYTES-28u};
    CHECK(!w32_file_call(client_thread,&a) && !a.error);
    a=(struct ciuki_w32_file_args){.action=W32_F_READ,.handle=h,.buffer=user,.bytes=28};
    uint32_t before_hits=parent.hits;
    CHECK(!w32_file_call(client_thread,&a) && !a.error && a.result==28);
    CHECK(parent.chain_steps==cold_steps && parent.hits==before_hits+observed_read_hits && parent.bytes==17);
    fs_request_leave(&scope); close_path(WIN32_READ,h);
    puts("PASS chaincache Win32 evidence: owned cold/hot counters returned once, caller bytes preserved");
}
int main(int argc,char **argv) {
    setvbuf(stdout,NULL,_IONBF,0);
    CHECK(argc>=2 && argc<=4);
    for (int i=2;i<argc;i++) {
        if (!strcmp(argv[i],"--baseline")) baseline=true;
        else { CHECK(!strcmp(argv[i],"--irregular")); irregular=true; }
    }
    ram=calloc(HOST_PAGES,PAGE_SIZE); CHECK(ram); controller.state=T_RUNNING; g_current=&controller; proc_init();
    CHECK(!fake_open(&disk[0],argv[1])); CHECK(!cache_init(&cache,0)); vfs_init(&vfs);
    CHECK(!fat_mount(&volumes[0],&cache,&disk[0].dev,0,disk[0].dev.capacity,true) && volumes[0].spc==8);
    CHECK(!vfs_attach(&vfs,2,&volumes[0]) && !files_attach(&vfs,&space));
    client_thread=make_process(proc_supervisor(),&client); g_current=client_thread->task; g_current->state=T_RUNNING;
    static struct w32_process state; client->w32=&state;
    client->cwd=space->root; px_retain(client->cwd); client->cwd_retain=px_retain; client->cwd_release=px_release;
    dos_setup();
    struct ciuki_mmap_args map={.size=sizeof(map),.length=65536,.prot=PROT_READ|PROT_WRITE,.flags=MAP_PRIVATE|MAP_ANONYMOUS,.fd=-1};
    uint32_t user=(uint32_t)ua_mmap(client->memory,&map); CHECK((int32_t)user>0);
    struct vfs_request request={.deadline=UINT64_MAX,.now=guest_now,.pause=guest_pause,.site="native",.operation="read"};
    struct fs_request_scope scope; fs_request_enter(&scope,&request);
    for (enum path_kind k=NATIVE_READ;k<=IFS_READ;k++) workload(k,user);
    if (!baseline) { win32_evidence_checks(user); generation_checks(user); unlinked_failure_checks(); }
    fs_request_leave(&scope);
    CHECK(!ua_munmap(client->memory,user,65536)); dos_file_cancel(&dos); vfs_table_destroy(&dos_table);
    client->w32=0; CHECK(!core_allocations); all_closed(); stop_collect(client);
    CHECK(!vfs_detach(&vfs,2)); vfs_destroy(&vfs); cache_destroy(&cache); fake_close(&disk[0]);
    CHECK(!pages_used); free(ram); puts("PASS chaincache production paths and byte oracle"); return 0;
}
