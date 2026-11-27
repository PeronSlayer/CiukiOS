/* Production journal and FAT/VFS store; deterministic power cuts, no guest.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/abi.h>
#include "../../../src/kernel/vm/dos_save_store.h"
#include "../../../src/kernel/vm/dos_file_volume.h"
#include "../../../src/kernel/vm/dos_identity.h"
#include "../../../src/kernel/vm/dos_unified_ifs.h"
#include <ciuki/storage.h>
#include <ciuki/blkpart.h>
#include <assert.h>
#include <stdio.h>
#include <stdarg.h>
#include <sched.h>
static _Atomic uint64_t durability_clock=1000;
static unsigned durability_slow_flush_us,durability_slow_flushes;
#define OK(x) do { int result_=(x); if (result_) fprintf(stderr,"line %u: %s = %d\n",__LINE__,#x,result_); assert(!result_); } while (0)
#define SMALL (4u*1024u*1024u)
struct cut_file {
    uint8_t live[SMALL],stable[SMALL];
    uint32_t size,stable_size;
    unsigned events,cut,mode;
    bool stopped;
    int error; /* allocation/barrier failures use the same deterministic cut */
};
static int cut_read(void *arg,uint32_t at,void *buf,unsigned n)
{ struct cut_file *f=arg; if (at>f->size || n>f->size-at) return -FS_EIO; memcpy(buf,f->live+at,n); return 0; }
static int cut_write(void *arg,uint32_t at,const void *buf,unsigned n)
{
    struct cut_file *f=arg; assert(at+n<=SMALL);
    if (f->stopped) return f->error ? f->error : -FS_EIO;
    if (++f->events==f->cut) {
        /* None, all, or a torn prefix can reach media before power goes. */
        unsigned prefix=f->mode==1 ? n : f->mode==2 ? 173u : 0;
        if (prefix) memcpy(f->live+at,buf,prefix);
        if (prefix && f->size<at+prefix) f->size=at+prefix;
        f->stopped=true; return f->error ? f->error : -FS_EIO;
    }
    memcpy(f->live+at,buf,n); if (f->size<at+n) f->size=at+n; return 0;
}
static int cut_flush(void *arg)
{
    struct cut_file *f=arg; if (f->stopped) return f->error ? f->error : -FS_EIO;
    if (++f->events==f->cut) { f->stopped=true; return f->error ? f->error : -FS_EIO; }
    memcpy(f->stable,f->live,f->size); f->stable_size=f->size; return 0;
}
static int cut_resize(void *arg,uint32_t n)
{ struct cut_file *f=arg; assert(n<=f->size); f->size=n; return 0; }
static struct dos_save_identity identity(unsigned game,char content)
{
    struct dos_save_identity id={.game=game,.kernel=2}; memset(id.base,content,64); id.base[64]=0; return id;
}
static struct dos_save_io cut_ops(struct cut_file *f)
{ return (struct dos_save_io){cut_read,cut_write,cut_flush,cut_resize,f}; }
static void empty_probe_tests(void)
{
    struct cut_file *f=calloc(1,sizeof(*f)); assert(f);
    struct dos_save s={0}; struct dos_save_identity id=identity(0,'a'); struct dos_save_io io=cut_ops(f);
    bool data=false;
    assert(dos_save_has_data(&io,&id,0,&data)==DOS_SAVE_MISMATCH && data);
    OK(dos_save_open(&s,&io,&id,0));
    OK(dos_save_has_data(&io,&id,f->size,&data)); assert(!data && f->size==1024);
    /* More than one empty commit is still initialization without data. */
    s.sealed=false; OK(dos_save_commit(&s,true)); assert(f->size==1536);
    unsigned events=f->events; uint32_t size=f->size;
    uint8_t before[32],after[32]; sha256(f->live,size,before);
    OK(dos_save_has_data(&io,&id,size,&data)); assert(!data && f->size==size && f->events==events);
    sha256(f->live,size,after); assert(!memcmp(before,after,32));
    struct dos_save_identity other=id; other.base[0]='b';
    assert(dos_save_has_data(&io,&other,size,&data)==DOS_SAVE_MISMATCH && data);
    assert(dos_save_has_data(&io,&id,size+512,&data)==-FS_EIO && data);
    uint8_t sector[512]={0}; OK(dos_save_write(&s,42,sector));
    size=f->size; events=f->events; sha256(f->live,size,before);
    OK(dos_save_has_data(&io,&id,size,&data)); assert(!data && f->size==size && f->events==events);
    sha256(f->live,size,after); assert(!memcmp(before,after,32)); /* no tail trim */
    OK(dos_save_commit(&s,false));
    OK(dos_save_has_data(&io,&id,f->size,&data)); assert(data);
    f->live[f->size-32]^=1; /* torn last commit leaves the empty frontier */
    OK(dos_save_has_data(&io,&id,f->size,&data)); assert(!data);
    f->live[f->size-32]^=1;
    f->live[512+480]^=1; /* no valid initialization commit: fail closed */
    assert(dos_save_has_data(&io,&id,f->size,&data)==DOS_SAVE_MISMATCH && data);
    dos_save_release(&s); free(f);
    puts("PASS fx-dosrebase2 empty probe: shared commit validation, repeated initialization, committed/uncommitted/torn rows, corrupt identity/commit and read error, no writes or truncation");
}
static void crash_tests(void)
{
    struct cut_file *baseline=calloc(1,sizeof(*baseline)),*f=calloc(1,sizeof(*f)); assert(f && baseline);
    struct dos_save_identity id=identity(1,'a'); struct dos_save s={0}; struct dos_save_io io=cut_ops(baseline);
    OK(dos_save_open(&s,&io,&id,0)); uint8_t old[512],next[512],got[512];
    memset(old,0x31,512); memset(next,0xa2,512);
    OK(dos_save_write(&s,7,old)); OK(dos_save_write(&s,8,old)); OK(dos_save_commit(&s,true));
    dos_save_release(&s);
    /* Creation itself has two writes and two barriers. An incomplete first
     * generation is classified for preservation, never accepted as data. */
    for (unsigned cut=1;cut<=4;cut++) for (unsigned mode=0;mode<3;mode++) {
        memset(f,0,sizeof(*f)); f->cut=cut; f->mode=mode;
        s=(struct dos_save){0}; io=cut_ops(f);
        assert(dos_save_open(&s,&io,&id,0)<0); dos_save_release(&s);
        f->cut=0; f->stopped=false; s=(struct dos_save){0};
        int e=dos_save_open(&s,&io,&id,f->size);
        assert(!e || e==DOS_SAVE_MISMATCH); assert(!s.rows); dos_save_release(&s);
    }
    /* Four record writes, data flush, commit write, final flush. */
    for (unsigned cut=1;cut<=7;cut++) for (unsigned mode=0;mode<3;mode++) for (unsigned loss=0;loss<2;loss++) {
        *f=*baseline; f->events=0; f->cut=cut; f->mode=mode;
        s=(struct dos_save){0}; io=cut_ops(f); OK(dos_save_open(&s,&io,&id,f->size));
        int e=dos_save_write(&s,7,next); if (!e) e=dos_save_write(&s,8,next);
        if (!e) e=dos_save_commit(&s,false);
        assert(e && f->stopped); dos_save_release(&s);
        if (loss) { memcpy(f->live,f->stable,f->stable_size); f->size=f->stable_size; }
        f->stopped=false; f->cut=0; s=(struct dos_save){0};
        OK(dos_save_open(&s,&io,&id,f->size));
        OK(dos_save_read(&s,7,got)); bool newer=!memcmp(got,next,512);
        assert(newer || !memcmp(got,old,512));
        OK(dos_save_read(&s,8,got)); assert(!memcmp(got,newer ? next : old,512));
        /* A recovered transaction remains appendable after its torn tail. */
        OK(dos_save_write(&s,9,next)); OK(dos_save_commit(&s,true)); dos_save_release(&s);
    }
    /* ENOSPC at append metadata/data, either barrier, and the commit marker
     * allocation must freeze the previous committed frontier and flag full. */
    for (unsigned cut=1;cut<=5;cut++) {
        *f=*baseline; f->events=0; f->cut=cut; f->error=-FS_ENOSPC;
        s=(struct dos_save){0}; io=cut_ops(f); OK(dos_save_open(&s,&io,&id,f->size));
        uint32_t frontier=s.committed;
        int e=dos_save_write(&s,7,next); if (!e) e=dos_save_commit(&s,false);
        assert(e==-FS_ENOSPC && !s.failed && !s.readonly && s.full && s.committed==frontier);
        dos_save_release(&s);
        /* Simulate losing the uncommitted cache, then verify the old data. */
        memcpy(f->live,f->stable,f->stable_size); f->size=f->stable_size;
        f->cut=0; f->stopped=false; s=(struct dos_save){0};
        OK(dos_save_open(&s,&io,&id,f->size)); assert(s.committed==frontier);
        OK(dos_save_read(&s,7,got)); assert(!memcmp(got,old,512)); dos_save_release(&s);
    }
    puts("PASS ENOSPC: append metadata/data, marker allocation and both barriers keep committed frontier, retryable full");
    *f=*baseline; s=(struct dos_save){.quota=8192}; io=cut_ops(f);
    OK(dos_save_open(&s,&io,&id,f->size));
    while (dos_save_write(&s,7,next)==0) { }
    unsigned writes=f->events; assert(s.full && !s.readonly && s.end<=s.quota-512);
    assert(dos_save_write(&s,8,next)==-FS_ENOSPC && f->events==writes);
    OK(dos_save_read(&s,7,got)); OK(dos_save_commit(&s,false)); OK(dos_save_commit(&s,true)); dos_save_release(&s);
    s=(struct dos_save){.quota=8192}; OK(dos_save_open(&s,&io,&id,f->size));
    OK(dos_save_read(&s,7,got)); assert(!memcmp(got,next,512)); dos_save_release(&s);
    struct dos_save_identity changed=id; changed.kernel=1;
    s=(struct dos_save){0}; writes=f->events;
    assert(dos_save_open(&s,&io,&changed,f->size)==DOS_SAVE_MISMATCH && f->events==writes);
    *f=*baseline; f->events=f->cut=0; s=(struct dos_save){0};
    OK(dos_save_open(&s,&io,&id,f->size)); assert(s.quota==64u*1024u*1024u);
    for (unsigned lba=1024;lba<3073;lba++) OK(dos_save_write(&s,lba,next));
    OK(dos_save_write(&s,DOS_SAVE_SECTORS-1,next));
    OK(dos_save_commit(&s,true)); dos_save_release(&s);
    s=(struct dos_save){0}; OK(dos_save_open(&s,&io,&id,f->size)); assert(s.rows==2052);
    OK(dos_save_read(&s,3072,got)); assert(!memcmp(got,next,512));
    OK(dos_save_read(&s,DOS_SAVE_SECTORS-1,got)); assert(!memcmp(got,next,512)); dos_save_release(&s);
    free(f); free(baseline);
    puts("PASS journal: every record/marker write and both flush cuts, lost/reordered/torn tails, atomic two-sector recovery, quota, identity");
}
static void interrupted_journal_tests(void)
{
    struct cut_file *f=calloc(1,sizeof(*f)); assert(f);
    const int errors[]={-VFS_ETIMEOUT,-VFS_ECANCELLED,-FS_EAGAIN,-FS_ENOSPC,-FS_EIO};
    struct dos_save_identity id=identity(1,'a');
    uint8_t next[512],got[512]; memset(next,0x92,sizeof(next));
    for (unsigned i=0;i<sizeof(errors)/sizeof(*errors);i++) for (unsigned cut=1;cut<=5;cut++) {
        memset(f,0,sizeof(*f)); struct dos_save s={0}; struct dos_save_io io=cut_ops(f);
        OK(dos_save_open(&s,&io,&id,0)); uint32_t frontier=s.committed;
        f->events=0; f->cut=cut; f->error=errors[i]; f->mode=2;
        int e=dos_save_write(&s,7,next); if (!e) e=dos_save_commit(&s,false);
        assert(e==errors[i] && s.committed==frontier);
        assert(s.failed==(errors[i]==-FS_EIO) && s.readonly==s.failed);
        f->stopped=false; f->cut=0; f->error=0;
        if (!s.failed) {
            OK(dos_save_write(&s,7,next)); OK(dos_save_commit(&s,true));
            assert(!s.full);
            dos_save_release(&s); s=(struct dos_save){0};
            OK(dos_save_open(&s,&io,&id,f->size));
            OK(dos_save_read(&s,7,got)); assert(!memcmp(got,next,512));
        } else assert(dos_save_commit(&s,false)==-FS_EIO);
        dos_save_release(&s);
    }
    free(f);
    puts("PASS journal interruption: header/data/marker writes and both flushes retry timeout/cancel/EAGAIN/ENOSPC; EIO stays failed; replay validates");
}
#define DISK_SECTORS 8192u
#define SYSTEM_SECTORS 32768u
static uint8_t system_disk[SYSTEM_SECTORS*512u],base_disk[DISK_SECTORS*512u];
static unsigned physical_writes,physical_cut_at,physical_torn;
static bool physical_stopped;
static _Atomic uint64_t physical_bytes;
static uint64_t barrier_bytes, barrier_max_bytes;
static unsigned physical_flushes;
static bool copy_measuring;
static _Atomic uint64_t copy_commands,copy_read_bytes;
static unsigned readonly_records,slow_flushes;
static uint64_t slow_time;
static bool slow_flush;
static int (*snapshot_io)(struct blkdev *,uint64_t,const void *,bool);
static unsigned ifs_failure_logs,lazy_defer_logs[3];
static char ifs_failure_log[256];
void klog(const char *format_,...) {
    if (strstr(format_,"action=migrate") || strstr(format_,"dos-mode-drive")) { va_list args; va_start(args,format_); vprintf(format_,args); va_end(args); puts(""); }
    if (strstr(format_,"[dosvm] lazy-defer")) {
        char record[256]; va_list args; va_start(args,format_);
        vsnprintf(record,sizeof(record),format_,args); va_end(args);
        if (strstr(record,"reason=capacity")) lazy_defer_logs[0]++;
        else if (strstr(record,"reason=unfinished-publication")) lazy_defer_logs[1]++;
        else if (strstr(record,"reason=idle-deadline")) lazy_defer_logs[2]++;
        else assert(0);
    }
    if (strstr(format_,"[storage] readonly")) readonly_records++;
    if (strstr(format_,"[dosvm] ifs-fail")) {
        va_list args; va_start(args,format_);
        vsnprintf(ifs_failure_log,sizeof(ifs_failure_log),format_,args); va_end(args);
        ifs_failure_logs++;
    }
}
static uint64_t slow_now(void *arg) { (void)arg; return slow_time; }
static void slow_pause(void *arg) { (void)arg; slow_time+=1000; }
static uint8_t ifs_memory[65536];
static bool ifs_check(void *arg,uint32_t at,size_t n,bool write) {
    (void)arg; (void)write; return at<=sizeof(ifs_memory) && n<=sizeof(ifs_memory)-at;
}
static void ifs_read(void *arg,uint32_t at,void *data,size_t n) { (void)arg; memcpy(data,ifs_memory+at,n); }
static void ifs_write(void *arg,uint32_t at,const void *data,size_t n) { (void)arg; memcpy(ifs_memory+at,data,n); }
static int memory_read(struct blkdev *d,uint64_t lba,uint32_t count,void *buf)
{ int e=blkdev_range(d,lba,count); if (!e) {
    if (copy_measuring) { copy_commands++; copy_read_bytes+=(uint64_t)count*512; durability_clock+=100; }
    memcpy(buf,(uint8_t *)d->ctx+lba*512u,(size_t)count*512u);
} return e; }
static int memory_write(struct blkdev *d,uint64_t lba,uint32_t count,const void *buf)
{
    int e=blkdev_range(d,lba,count); if (e) return e;
    if (copy_measuring) { copy_commands++; durability_clock+=100; }
    for (unsigned i=0;i<count;i++) {
        if (snapshot_io) { e=snapshot_io(d,lba+i,(const uint8_t *)buf+i*512u,false); if (e) return e; }
        if (physical_stopped) return -FS_EIO;
        if (++physical_writes==physical_cut_at) {
            if (physical_torn) memcpy((uint8_t *)d->ctx+(lba+i)*512u,(const uint8_t *)buf+i*512u,physical_torn);
            physical_stopped=true; return -FS_EIO;
        }
        memcpy((uint8_t *)d->ctx+(lba+i)*512u,(const uint8_t *)buf+i*512u,512);
        physical_bytes+=512;
    }
    return 0;
}
static int memory_flush(struct blkdev *d) {
    if (snapshot_io) { int e=snapshot_io(d,0,0,true); if (e) return e; }
    if (physical_stopped) return -FS_EIO;
    physical_flushes++;
    if (copy_measuring) { copy_commands++; durability_clock+=8000; }
    uint64_t bytes=physical_bytes-barrier_bytes; barrier_bytes=physical_bytes;
    if (bytes>barrier_max_bytes) barrier_max_bytes=bytes;
    if (slow_flush) {
        slow_flush=false; slow_flushes++; slow_time+=3000000;
        const struct vfs_request *r=fs_request_current();
        assert(r && r->deadline>slow_time); /* independent journal deadline */
    }
    if (durability_slow_flush_us) {
        const struct vfs_request *r=fs_request_current();
        assert(r && !strcmp(r->operation,"dos_commit"));
        durability_clock+=durability_slow_flush_us;
        durability_slow_flush_us=0; durability_slow_flushes++;
    }
    return fs_request_check();
}
static void format(uint8_t *disk,unsigned sectors)
{
    unsigned fat_sectors=sectors/256u;
    memset(disk,0,sectors*512u); uint8_t *b=disk;
    b[0]=0xeb; b[1]=0x3c; b[2]=0x90; memcpy(b+3,"CIUSAVE ",8);
    fs_wr16(b+11,512); b[13]=1; fs_wr16(b+14,1); b[16]=2;
    fs_wr16(b+17,512); fs_wr16(b+19,(uint16_t)sectors); b[21]=0xf8; fs_wr16(b+22,(uint16_t)fat_sectors);
    fs_wr16(b+24,32); fs_wr16(b+26,4); b[38]=0x29; fs_wr32(b+39,0x640064);
    memcpy(b+43,"SAVE TEST  ",11); memcpy(b+54,"FAT16   ",8); b[510]=0x55; b[511]=0xaa;
    for (unsigned i=0;i<2;i++) { fs_wr16(disk+(1+i*fat_sectors)*512,0xfff8); fs_wr16(disk+(1+i*fat_sectors)*512+2,0xffff); }
}
static struct storage manager_storage;
#define cache manager_storage.cache
#define space manager_storage.vfs
static bool manager_busy;
static unsigned reservations;
struct storage *storage_get(void) { return &manager_storage; }
int dosvm_game_remove_reserve(unsigned game)
{ assert(game<=CIUKI_DOSVM_GAME_COUNT); if (manager_busy) return -FS_EBUSY; reservations++; return 0; }
void dosvm_game_remove_release(unsigned game) { assert(game<=CIUKI_DOSVM_GAME_COUNT && reservations); reservations--; }
int dosvm_game_data(unsigned,unsigned,struct ciuki_dosvm_command *,const struct dos_identity *);
/* sec-k05: the legacy machine namespace (interim bootstrap/internal) is a
 * zero identity; profile identities are exercised below and in H06. */
static const struct dos_identity legacy_owner;
static int game_data(unsigned game,unsigned op,struct ciuki_dosvm_command *c)
{ return dosvm_game_data(game,op,c,&legacy_owner); }
static struct fat_volume native;
static struct vfs_table table;
static struct blkdev system_device,base_device,merged_device;
static struct dos_save save;
static struct dos_save_file save_file;
static int merged_read(struct blkdev *d,uint64_t lba,uint32_t count,void *buf)
{
    (void)d; int e=0;
    for (unsigned i=0;!e && i<count;i++) {
        e=dos_save_read(&save,(uint32_t)lba+i,(uint8_t *)buf+i*512u);
        if (e==-FS_ENOENT) e=memory_read(&base_device,lba+i,1,(uint8_t *)buf+i*512u);
    }
    return e;
}
static int merged_write(struct blkdev *d,uint64_t lba,uint32_t count,const void *buf)
{ (void)d; int e=0; for (unsigned i=0;!e && i<count;i++) e=dos_save_write(&save,(uint32_t)lba+i,(const uint8_t *)buf+i*512u); return e; }
static int merged_flush(struct blkdev *d) { (void)d; return dos_save_commit(&save,false); }
static void namespace_open(struct dos_save_identity *id,char path[DOS_SAVE_PATH],unsigned *archived)
{
    save=(struct dos_save){0}; save_file=(struct dos_save_file){.table=&table};
    OK(dos_save_store_open(&save_file,&save,id,DOS_SAVE_ROOT,path,archived));
}
static void namespace_close(bool orderly)
{
    if (orderly) OK(dos_save_commit(&save,true));
    dos_save_release(&save); OK(vfs_close(&table,save_file.fd));
}
/* Run the first writer after the second opener's path stat returned its
 * snapshot, before it acquires the deny-all handle. No timing or threads. */
static const char *handover_path;
static unsigned handovers;
static uint32_t handover_frontier;
int __real_vfs_stat(struct vfs_table *,const char *,struct fat_entry *);
int __wrap_vfs_stat(struct vfs_table *t,const char *path,struct fat_entry *entry)
{
    int e=__real_vfs_stat(t,path,entry);
    if (handover_path && !strcmp(path,handover_path)) {
        assert(!e); handover_path=0; handovers++;
        uint8_t sector[512]; memset(sector,0xb7,sizeof(sector));
        OK(dos_save_write(&save,7000,sector)); namespace_close(true);
        handover_frontier=save.committed;
        assert(handover_frontier>entry->size);
    }
    return e;
}
static void write_file(struct vfs_table *t,const char *path,const char *text)
{
    int fd=vfs_open(t,path,VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0); assert(fd>=0);
    size_t done=0; OK(vfs_write(t,fd,text,strlen(text),&done)); assert(done==strlen(text));
    OK(vfs_commit(t,fd)); OK(vfs_close(t,fd));
}
static void read_file(struct vfs_table *t,const char *path,const char *text)
{
    int fd=vfs_open(t,path,VFS_READ,VFS_DENY_WRITE,0); assert(fd>=0);
    char buf[80]={0}; size_t done=0; OK(vfs_read(t,fd,buf,sizeof(buf),&done));
    if (done!=strlen(text) || memcmp(buf,text,done)) fprintf(stderr,"read %s: got %zu '%.*s', expected '%s'\n",path,done,(int)done,buf,text);
    assert(done==strlen(text) && !memcmp(buf,text,done)); OK(vfs_close(t,fd));
}
static void store_tests(void)
{
    format(system_disk,SYSTEM_SECTORS); format(base_disk,DISK_SECTORS);
    system_device=(struct blkdev){.read=memory_read,.write=memory_write,.flush=memory_flush,
        .capacity=SYSTEM_SECTORS,.sector_size=512,.write_cache_state=BLKDEV_CACHE_DISABLED,.ctx=system_disk};
    base_device=system_device; base_device.capacity=DISK_SECTORS; base_device.ctx=base_disk; base_device.logical=true;
    merged_device=base_device; merged_device.read=merged_read; merged_device.write=merged_write; merged_device.flush=merged_flush;
    OK(cache_init(&cache,65536)); OK(fat_mount(&native,&cache,&system_device,0,SYSTEM_SECTORS,true));
    vfs_init(&space); OK(vfs_attach(&space,2,&native)); OK(vfs_table_init(&space,&table,2));
    OK(vfs_mkdir(&table,"C:\\SYSTEM",0)); OK(vfs_mkdir(&table,"C:\\SYSTEM\\DOS",0)); OK(vfs_mkdir(&table,"C:\\Documents",0));
    struct dos_file_volume *original=calloc(1,sizeof(*original)); assert(original);
    OK(dos_file_volume_open(original,&cache,&base_device,true));
    write_file(&original->table,"C:\\UNCHANGED.BIN","unchanged base file");
    OK(dos_file_volume_close(original)); free(original);
    int image=vfs_open(&table,"C:\\SYSTEM\\DOS\\UNIFIED.IMG",VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0); assert(image>=0);
    size_t done=0; OK(vfs_write(&table,image,base_disk,sizeof(base_disk),&done)); assert(done==sizeof(base_disk));
    OK(vfs_commit(&table,image)); OK(vfs_close(&table,image));
    manager_storage.ready=true;
    struct dos_save_identity id=identity(1,'a'); unsigned archived; char path[DOS_SAVE_PATH];
    uint8_t digest[32]; sha256(base_disk,sizeof(base_disk),digest); sha256_hex(digest,id.base);
    namespace_open(&id,path,&archived); assert(!archived);
    struct dos_file_volume *guest=calloc(1,sizeof(*guest)); assert(guest);
    OK(dos_file_volume_open(guest,&cache,&merged_device,true));
    OK(vfs_mkdir(&guest->table,"C:\\GAME",0));
    write_file(&guest->table,"C:\\GAME\\SAVE.DAT","saved level 7");
    write_file(&guest->table,"C:\\GAME\\SETUP.CFG","sound=sb16");
    OK(dos_file_volume_close(guest)); namespace_close(true);
    /* Reboot: all volatile cache/namespace ownership disappears. */
    vfs_table_destroy(&table); OK(vfs_detach(&space,2)); vfs_destroy(&space); cache_destroy(&cache);
    OK(cache_init(&cache,65536)); OK(fat_mount(&native,&cache,&system_device,0,SYSTEM_SECTORS,true));
    vfs_init(&space); OK(vfs_attach(&space,2,&native)); OK(vfs_table_init(&space,&table,2));
    namespace_open(&id,path,&archived); assert(save.rows && save.sealed && !archived);
    /* Forced close preserves only the previously committed frontier. */
    OK(dos_file_volume_open(guest,&cache,&merged_device,true));
    uint8_t pending[512]; memset(pending,0x64,sizeof(pending));
    OK(dos_save_write(&save,7000,pending));
    uint32_t frontier=save.committed,tail_bytes=save.end-frontier; unsigned publications=physical_writes;
    OK(dos_file_volume_abandon(guest));
    assert(save.committed==frontier && save.pending && physical_writes==publications);
    namespace_close(false);
    namespace_open(&id,path,&archived);
    assert(save.recovered_bytes>=tail_bytes && save.recovered_bytes<tail_bytes+65536u);
    assert(dos_save_read(&save,7000,pending)==-FS_ENOENT);
    OK(dos_file_volume_open(guest,&cache,&merged_device,true));
    read_file(&guest->table,"C:\\GAME\\SAVE.DAT","saved level 7");
    read_file(&guest->table,"C:\\GAME\\SETUP.CFG","sound=sb16");
    OK(dos_file_volume_close(guest));
    char exported[DOS_SAVE_PATH]; uint32_t files;
    int exported_error=dos_save_store_export(&table,&merged_device,&base_device,&cache,1,DOS_SAVE_EXPORT_ROOT,exported,&files);
    if (exported_error) fprintf(stderr,"export error %d\n",exported_error);
    OK(exported_error); assert(files==2);
    char saved[128]; snprintf(saved,sizeof(saved),"%s\\GAME\\SAVE.DAT",exported); read_file(&table,saved,"saved level 7");
    namespace_close(true);
    struct ciuki_dosvm_command command={0};
    manager_busy=true;
    OK(game_data(1,CIUKI_DOSVM_SAVE_QUERY,&command)); assert(command.changed && command.reason==DOS_SAVE_QUOTA);
    assert(game_data(1,CIUKI_DOSVM_SAVE_RESET,&command)==-FS_EBUSY);
    assert(game_data(1,CIUKI_DOSVM_SAVE_EXPORT,&command)==-FS_EBUSY);
    manager_busy=false; command=(struct ciuki_dosvm_command){0};
    OK(game_data(1,CIUKI_DOSVM_SAVE_EXPORT,&command)); assert(command.changed==2 && !reservations);
    snprintf(saved,sizeof(saved),"%s\\GAME\\SAVE.DAT",command.name); read_file(&table,saved,"saved level 7");
    struct dos_save_identity other=identity(2,'a'); namespace_open(&other,path,&archived);
    OK(dos_file_volume_open(guest,&cache,&merged_device,true));
    struct fat_entry entry; assert(vfs_stat(&guest->table,"C:\\GAME\\SAVE.DAT",&entry)==-FS_ENOENT);
    write_file(&guest->table,"C:\\OTHER.SAV","title two"); OK(dos_file_volume_close(guest)); namespace_close(true);
    id=identity(1,'b'); namespace_open(&id,path,&archived); assert(archived==1 && !save.rows); namespace_close(true);
    struct vfs_find find; OK(vfs_find_first(&table,DOS_SAVE_ROOT "\\G1-*.BAK",0,&find,&entry));
    assert(entry.size>1024); uint32_t bytes=0; OK(dos_save_store_query(&table,DOS_SAVE_ROOT,1,&bytes));
    assert(bytes==65536); /* initialized journal capacity, 1024 committed bytes */
    id.kernel=1; namespace_open(&id,path,&archived); assert(archived==1 && !save.rows); namespace_close(true);
    /* Same namespace, incompatible filesystem identity with a valid header
     * checksum: preserve it as well, without attaching any old sectors. */
    int incompatible=vfs_open(&table,path,VFS_READ|VFS_WRITE,VFS_DENY_ALL,0); assert(incompatible>=0);
    uint8_t header[512]; size_t read=0; uint64_t pos;
    OK(vfs_read(&table,incompatible,header,sizeof(header),&read)); assert(read==512);
    header[24]='X'; sha256(header,480,header+480);
    OK(vfs_seek(&table,incompatible,0,VFS_SEEK_SET,&pos)); OK(vfs_write(&table,incompatible,header,512,&done)); assert(done==512);
    OK(vfs_commit(&table,incompatible)); OK(vfs_close(&table,incompatible));
    namespace_open(&id,path,&archived); assert(archived==1 && !save.rows); namespace_close(true);
    OK(game_data(1,CIUKI_DOSVM_SAVE_RESET,&command)); assert(!reservations);
    OK(dos_save_store_query(&table,DOS_SAVE_ROOT,1,&bytes)); assert(!bytes);
    namespace_open(&other,path,&archived); OK(dos_file_volume_open(guest,&cache,&merged_device,true));
    read_file(&guest->table,"C:\\OTHER.SAV","title two"); OK(dos_file_volume_close(guest)); namespace_close(true);
    /* fx-duke3d: game 5 owns ordinary CFG/SAV writes in its COW, survives
     * reopen, exports them, and resets without touching another title. */
    struct dos_save_identity duke=identity(5,'a');
    sha256(base_disk,sizeof(base_disk),digest); sha256_hex(digest,duke.base);
    namespace_open(&duke,path,&archived); assert(!archived);
    OK(dos_file_volume_open(guest,&cache,&merged_device,true));
    OK(vfs_mkdir(&guest->table,"C:\\DUKE3D",0));
    write_file(&guest->table,"C:\\DUKE3D\\GAME0.SAV","Hollywood Holocaust");
    write_file(&guest->table,"C:\\DUKE3D\\DUKE3D.CFG","MusicToggle = 1");
    OK(dos_file_volume_close(guest)); namespace_close(true);
    namespace_open(&duke,path,&archived); assert(save.rows && save.sealed && !archived);
    OK(dos_file_volume_open(guest,&cache,&merged_device,true));
    read_file(&guest->table,"C:\\DUKE3D\\GAME0.SAV","Hollywood Holocaust");
    read_file(&guest->table,"C:\\DUKE3D\\DUKE3D.CFG","MusicToggle = 1");
    OK(dos_file_volume_close(guest)); namespace_close(true);
    OK(game_data(5,CIUKI_DOSVM_SAVE_QUERY,&command)); assert(command.changed);
    OK(game_data(5,CIUKI_DOSVM_SAVE_EXPORT,&command)); assert(command.changed==2 && !reservations);
    snprintf(saved,sizeof(saved),"%s\\DUKE3D\\GAME0.SAV",command.name); read_file(&table,saved,"Hollywood Holocaust");
    OK(game_data(5,CIUKI_DOSVM_SAVE_RESET,&command)); assert(!reservations);
    OK(dos_save_store_query(&table,DOS_SAVE_ROOT,5,&bytes)); assert(!bytes);
    namespace_open(&other,path,&archived); OK(dos_file_volume_open(guest,&cache,&merged_device,true));
    read_file(&guest->table,"C:\\OTHER.SAV","title two"); OK(dos_file_volume_close(guest)); namespace_close(true);
    free(guest);
    vfs_table_destroy(&table); OK(vfs_detach(&space,2)); vfs_destroy(&space); cache_destroy(&cache);
    /* A read-only host can replay existing data, but cannot silently bypass
     * a stale identity when it cannot preserve that file under a dated name. */
    OK(cache_init(&cache,65536)); OK(fat_mount(&native,&cache,&system_device,0,SYSTEM_SECTORS,false));
    vfs_init(&space); OK(vfs_attach(&space,2,&native)); OK(vfs_table_init(&space,&table,2));
    namespace_open(&other,path,&archived); assert(save.readonly && !save_file.writable); namespace_close(false);
    other.kernel=1; save=(struct dos_save){0}; save_file=(struct dos_save_file){.table=&table};
    assert(dos_save_store_open(&save_file,&save,&other,DOS_SAVE_ROOT,path,&archived)==-FS_EROFS && !save_file.absent && !archived);
    other=identity(3,'a'); save=(struct dos_save){0}; save_file=(struct dos_save_file){.table=&table};
    assert(dos_save_store_open(&save_file,&save,&other,DOS_SAVE_ROOT,path,&archived)==-FS_EROFS && save_file.absent);
    vfs_table_destroy(&table); OK(vfs_detach(&space,2)); vfs_destroy(&space); cache_destroy(&cache);
    puts("PASS FAT/VFS: save/close/reboot/reopen, setup, identity archive, two titles isolated, changed-file export, reset");
}
/* fx-4: the canonical UNIFIED.IMG is partitioned (MBR, one active FAT16
 * partition of type 0Eh at LBA 63). Export mounted only type 06h and
 * refused that layout with EIO; it now mounts the volume the VM uses as C:. */
static uint8_t part_disk[DISK_SECTORS*512u];
static void partitioned_export_test(void)
{
    const unsigned volume=DISK_SECTORS-256u; /* format()'s FAT sizing needs whole 256-sector units */
    memset(part_disk,0,sizeof(part_disk)); format(part_disk+63u*512u,volume);
    part_disk[446]=0x80; part_disk[450]=0x0e; fs_wr32(part_disk+454,63); fs_wr32(part_disk+458,volume);
    part_disk[510]=0x55; part_disk[511]=0xaa;
    format(system_disk,SYSTEM_SECTORS);
    OK(cache_init(&cache,65536)); OK(fat_mount(&native,&cache,&system_device,0,SYSTEM_SECTORS,true));
    vfs_init(&space); OK(vfs_attach(&space,2,&native)); OK(vfs_table_init(&space,&table,2));
    OK(vfs_mkdir(&table,"C:\\SYSTEM",0)); OK(vfs_mkdir(&table,"C:\\SYSTEM\\DOS",0)); OK(vfs_mkdir(&table,"C:\\Documents",0));
    base_device.ctx=part_disk;
    struct dos_save_identity id=identity(2,'e'); unsigned archived; char path[DOS_SAVE_PATH];
    namespace_open(&id,path,&archived); assert(!archived);
    /* The guest writes through the same C: view dos_file_vm.c builds. */
    static struct partition_table parts; static struct blkpart view;
    OK(partition_scan(&merged_device,&parts));
    const struct partition *c=partition_dos_primary(&parts); assert(c && c->type==0x0e && c->start==63 && c->bootable);
    OK(blkpart_init(&view,&merged_device,c)); struct blkdev *drive=blkpart_device(&view); drive->logical=true;
    struct dos_file_volume *guest=calloc(1,sizeof(*guest)); assert(guest);
    OK(dos_file_volume_open(guest,&cache,drive,true));
    OK(vfs_mkdir(&guest->table,"C:\\DOOM",0)); write_file(&guest->table,"C:\\DOOM\\DOOMSAV0.DSG","e1m1 saved");
    OK(dos_file_volume_close(guest)); free(guest);
    char exported[DOS_SAVE_PATH]; uint32_t files=0;
    OK(dos_save_store_export(&table,&merged_device,&base_device,&cache,2,DOS_SAVE_EXPORT_ROOT,exported,&files)); assert(files==1);
    char saved[128]; snprintf(saved,sizeof(saved),"%s\\DOOM\\DOOMSAV0.DSG",exported); read_file(&table,saved,"e1m1 saved");
    namespace_close(true); base_device.ctx=base_disk;
    vfs_table_destroy(&table); OK(vfs_detach(&space,2)); vfs_destroy(&space); cache_destroy(&cache);
    printf("PASS fx-4 export: 0Eh partition at LBA 63 (unified layout), changed file exported as %s\n",saved);
}
static void physical_mount(void)
{
    physical_stopped=false; physical_cut_at=0;
    OK(cache_init(&cache,65536)); OK(fat_mount(&native,&cache,&system_device,0,SYSTEM_SECTORS,true));
    vfs_init(&space); OK(vfs_attach(&space,2,&native)); OK(vfs_table_init(&space,&table,2));
}
static void physical_abandon(void)
{
    dos_save_release(&save); vfs_table_destroy(&table); vfs_destroy(&space); cache_destroy(&cache);
}
static void physical_cut_tests(bool buffered)
{
    uint8_t old[512],next[512],got[512]; memset(old,0x11,512); memset(next,0x22,512);
    struct dos_save_identity id=identity(1,'c'); unsigned archived; char path[DOS_SAVE_PATH];
    format(system_disk,SYSTEM_SECTORS); physical_mount();
    OK(vfs_mkdir(&table,"C:\\SYSTEM",0)); OK(vfs_mkdir(&table,"C:\\SYSTEM\\DOS",0));
    namespace_open(&id,path,&archived);
    OK(dos_save_write(&save,7,old)); OK(dos_save_write(&save,8,old));
    if (buffered) {
        OK(dos_save_commit(&save,true)); OK(vfs_pagefile_trim(&table,save_file.fd,save.end)); namespace_close(false);
    } else namespace_close(true);
    vfs_table_destroy(&table); OK(vfs_detach(&space,2)); vfs_destroy(&space); cache_destroy(&cache);
    uint8_t *baseline=malloc(sizeof(system_disk)); assert(baseline); memcpy(baseline,system_disk,sizeof(system_disk));
    physical_mount(); namespace_open(&id,path,&archived); physical_writes=0;
    if (buffered) dos_save_buffer_enable(&save);
    OK(dos_save_write(&save,7,next)); OK(dos_save_write(&save,8,next)); OK(dos_save_commit(&save,false));
    unsigned events=physical_writes; assert(events); physical_abandon();
    for (unsigned cut=1;cut<=events;cut++) for (unsigned torn=0;torn<2;torn++) {
        memcpy(system_disk,baseline,sizeof(system_disk)); physical_mount(); namespace_open(&id,path,&archived);
        if (buffered) dos_save_buffer_enable(&save);
        physical_writes=0; physical_cut_at=cut; physical_torn=torn ? 173 : 0;
        int e=dos_save_write(&save,7,next); if (!e && buffered) e=dos_save_write(&save,7,old);
        if (!e && buffered) e=dos_save_write(&save,7,next); /* coalesce only this uncommitted sector */
        if (!e) e=dos_save_write(&save,8,next);
        if (!e) e=dos_save_commit(&save,false);
        assert(e && physical_stopped); physical_abandon();
        physical_mount(); namespace_open(&id,path,&archived); assert(!archived);
        OK(dos_save_read(&save,7,got)); bool newer=!memcmp(got,next,512);
        assert(newer || !memcmp(got,old,512)); OK(dos_save_read(&save,8,got));
        assert(!memcmp(got,newer ? next : old,512));
        physical_abandon();
    }
    free(baseline);
    printf("PASS %souter FAT/VFS power cuts: every physical write, writes=%u cuts=%u (lost/torn), both saved sectors atomic after remount\n",buffered ? "buffered/coalesced " : "",events,events*2u);
}
/* sec-k05: two users' title data through the production store, manager and
 * FAT/VFS: each store lives under its own committed profile root (never a
 * uid-derived spelling), reset/export/query see only their owner's data and
 * the machine namespace stays untouched. Authorization of these paths is
 * H06's (tests/host/security/test_dos_identity.py). */
static void profile_store_tests(void)
{
    format(system_disk,SYSTEM_SECTORS); format(base_disk,DISK_SECTORS);
    base_device.ctx=base_disk; physical_stopped=false; physical_cut_at=0;
    OK(cache_init(&cache,65536)); OK(fat_mount(&native,&cache,&system_device,0,SYSTEM_SECTORS,true));
    vfs_init(&space); OK(vfs_attach(&space,2,&native)); OK(vfs_table_init(&space,&table,2));
    static const char *const dirs[]={"C:\\SYSTEM","C:\\SYSTEM\\DOS","C:\\Windows","C:\\Windows\\Profiles",
        "C:\\Windows\\Profiles\\u00000003","C:\\Windows\\Profiles\\u00000003\\Documents",
        "C:\\Windows\\Profiles\\u000003e9","C:\\Windows\\Profiles\\u000003e9\\Documents"};
    for (unsigned i=0;i<sizeof(dirs)/sizeof(*dirs);i++) OK(vfs_mkdir(&table,dirs[i],0));
    int image=vfs_open(&table,"C:\\SYSTEM\\DOS\\UNIFIED.IMG",VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0); assert(image>=0);
    size_t done=0; OK(vfs_write(&table,image,base_disk,sizeof(base_disk),&done)); OK(vfs_close(&table,image));
    /* uid 1007 keeps its retained G32 root u00000003 (A2-8). */
    struct dos_identity alice={.credential={.uid=1007,.session_id=3},.profile="/Windows/Profiles/u00000003"};
    struct dos_identity bob={.credential={.uid=1001,.session_id=4},.profile="/Windows/Profiles/u000003e9"};
    char root[DOS_IDENTITY_PATH],path[DOS_SAVE_PATH]; unsigned archived;
    struct dos_save_identity id=identity(1,'a'); uint8_t digest[32];
    sha256(base_disk,sizeof(base_disk),digest); sha256_hex(digest,id.base);
    OK(dos_identity_root(&alice,DOS_ROOT_STORE,root,sizeof(root)));
    assert(!strcmp(root,"C:\\Windows\\Profiles\\u00000003\\Settings\\DOS"));
    OK(dos_identity_prepare(&alice,&table,DOS_ROOT_STORE)); OK(dos_identity_prepare(&alice,&table,DOS_ROOT_STORE));
    save=(struct dos_save){0}; save_file=(struct dos_save_file){.table=&table};
    OK(dos_save_store_open(&save_file,&save,&id,root,path,&archived)); assert(!archived && !strncmp(path,root,strlen(root)));
    struct dos_file_volume *guest=calloc(1,sizeof(*guest)); assert(guest);
    OK(dos_file_volume_open(guest,&cache,&merged_device,true));
    OK(vfs_mkdir(&guest->table,"C:\\TEMP",0)); OK(vfs_mkdir(&guest->table,"C:\\WORK",0));
    write_file(&guest->table,"C:\\TEMP\\INSTALL.TMP","alice temp");
    write_file(&guest->table,"C:\\WORK\\SAVE.DAT","alice level 9");
    OK(dos_file_volume_close(guest)); namespace_close(true);
    /* Bob's first launch of the same title starts from the pristine base. */
    OK(dos_identity_root(&bob,DOS_ROOT_STORE,root,sizeof(root))); OK(dos_identity_prepare(&bob,&table,DOS_ROOT_STORE));
    save=(struct dos_save){0}; save_file=(struct dos_save_file){.table=&table};
    OK(dos_save_store_open(&save_file,&save,&id,root,path,&archived)); assert(!archived && !save.rows);
    OK(dos_file_volume_open(guest,&cache,&merged_device,true));
    struct fat_entry entry; assert(vfs_stat(&guest->table,"C:\\WORK\\SAVE.DAT",&entry)==-FS_ENOENT);
    assert(vfs_stat(&guest->table,"C:\\TEMP",&entry)==-FS_ENOENT);
    OK(vfs_mkdir(&guest->table,"C:\\WORK",0)); write_file(&guest->table,"C:\\WORK\\SAVE.DAT","bob level 2");
    OK(dos_file_volume_close(guest)); namespace_close(true);
    /* Alice again: her COW persisted, untouched by Bob's run. */
    OK(dos_identity_root(&alice,DOS_ROOT_STORE,root,sizeof(root)));
    save=(struct dos_save){0}; save_file=(struct dos_save_file){.table=&table};
    OK(dos_save_store_open(&save_file,&save,&id,root,path,&archived)); assert(save.rows && !archived);
    OK(dos_file_volume_open(guest,&cache,&merged_device,true));
    read_file(&guest->table,"C:\\WORK\\SAVE.DAT","alice level 9"); read_file(&guest->table,"C:\\TEMP\\INSTALL.TMP","alice temp");
    OK(dos_file_volume_close(guest)); namespace_close(true);
    manager_storage.ready=true;
    struct ciuki_dosvm_command command={0};
    OK(dosvm_game_data(1,CIUKI_DOSVM_SAVE_QUERY,&command,&alice)); uint32_t alice_bytes=command.changed; assert(alice_bytes);
    command=(struct ciuki_dosvm_command){0};
    OK(dosvm_game_data(1,CIUKI_DOSVM_SAVE_EXPORT,&command,&alice));
    assert(command.changed==2 && !strcmp(command.name,"Documents\\Saves\\G1-0") && !reservations);
    read_file(&table,"C:\\Windows\\Profiles\\u00000003\\Documents\\Saves\\G1-0\\WORK\\SAVE.DAT","alice level 9");
    assert(vfs_stat(&table,DOS_SAVE_EXPORT_ROOT,&entry)==-FS_ENOENT);
    /* Bob's reset removes only Bob's store. */
    OK(dosvm_game_data(1,CIUKI_DOSVM_SAVE_RESET,&command,&bob));
    command=(struct ciuki_dosvm_command){0};
    OK(dosvm_game_data(1,CIUKI_DOSVM_SAVE_QUERY,&command,&bob)); assert(!command.changed);
    OK(dosvm_game_data(1,CIUKI_DOSVM_SAVE_QUERY,&command,&alice)); assert(command.changed==alice_bytes);
    /* Never the machine namespace; a user without a store yet has zero. */
    assert(vfs_stat(&table,DOS_SAVE_ROOT,&entry)==-FS_ENOENT);
    struct dos_identity carol={.credential={.uid=1002},.profile="/Windows/Profiles/u000003ea"};
    OK(dosvm_game_data(1,CIUKI_DOSVM_SAVE_QUERY,&command,&carol)); assert(!command.changed);
    free(guest);
    vfs_table_destroy(&table); OK(vfs_detach(&space,2)); vfs_destroy(&space); cache_destroy(&cache);
    puts("PASS sec-k05 profile stores: two users, own Settings\\DOS COW and C:\\WORK/C:\\TEMP, persistence, own export/reset/query, machine namespace untouched");
}
/* fx-dosc: a user's desktop DOS Box C: is namespace 0 of the same journal in
 * PROFILE(uid)\Settings\DOS: an install larger than the former 512 KiB
 * transient overlay persists across close and reboot; one writer at a time
 * (the second open is a share conflict, the journal untouched); titles,
 * transient VM<gen>.COW files and other users are separate; a pre-fx-dosc
 * transient G0K..V..COW and a changed base are archived, never attached. */
static void desktop_store_tests(void)
{
    /* Match the production provider and ATA write-back disk. Write-through
     * fixtures silently skip the journal commits at logical C2 barriers. */
    system_device.write_cache_state=BLKDEV_CACHE_ENABLED;
    merged_device.write_cache_state=BLKDEV_CACHE_ENABLED;
    format(system_disk,SYSTEM_SECTORS); format(base_disk,DISK_SECTORS);
    base_device.ctx=base_disk; physical_stopped=false; physical_cut_at=0;
    OK(cache_init(&cache,65536)); OK(fat_mount(&native,&cache,&system_device,0,SYSTEM_SECTORS,true));
    vfs_init(&space); OK(vfs_attach(&space,2,&native)); OK(vfs_table_init(&space,&table,2));
    static const char *const dirs[]={"C:\\SYSTEM","C:\\SYSTEM\\DOS","C:\\Windows","C:\\Windows\\Profiles",
        "C:\\Windows\\Profiles\\u00000003","C:\\Windows\\Profiles\\u000003e9"};
    for (unsigned i=0;i<sizeof(dirs)/sizeof(*dirs);i++) OK(vfs_mkdir(&table,dirs[i],0));
    struct dos_identity alice={.credential={.uid=1007,.session_id=3},.profile="/Windows/Profiles/u00000003"};
    struct dos_identity bob={.credential={.uid=1001,.session_id=4},.profile="/Windows/Profiles/u000003e9"};
    char root[DOS_IDENTITY_PATH],path[DOS_SAVE_PATH],name[DOS_SAVE_PATH]; unsigned archived;
    struct dos_save_identity desk=identity(DOS_SAVE_DESKTOP,'a'),title=identity(1,'a'); uint8_t digest[32];
    sha256(base_disk,sizeof(base_disk),digest); sha256_hex(digest,desk.base); memcpy(title.base,desk.base,65);
    OK(dos_identity_root(&alice,DOS_ROOT_STORE,root,sizeof(root))); OK(dos_identity_prepare(&alice,&table,DOS_ROOT_STORE));
    /* Neighbours in the same directory: a title store, a transient overlay
     * of a concurrent window, and a stale pre-fx-dosc transient name. */
    save=(struct dos_save){0}; save_file=(struct dos_save_file){.table=&table};
    OK(dos_save_store_open(&save_file,&save,&title,root,path,&archived)); namespace_close(true);
    snprintf(name,sizeof(name),"%s\\VM00000007.COW",root); write_file(&table,name,"transient window");
    snprintf(name,sizeof(name),"%s\\G0K2%sV00000003.COW",root,desk.base); write_file(&table,name,"stale overlay");
    save=(struct dos_save){0}; save_file=(struct dos_save_file){.table=&table};
    OK(dos_save_store_open(&save_file,&save,&desk,root,path,&archived));
    char expected[DOS_SAVE_PATH]; snprintf(expected,sizeof(expected),"%s\\G0K2%s.COW",root,desk.base);
    assert(archived==1 && !strcmp(path,expected) && save.quota==DOS_SAVE_DESKTOP_QUOTA && !save.rows);
    uint8_t probe[512]={0x79}; OK(dos_save_write(&save,7001,probe));
    struct vfs_request short_request={.deadline=slow_time+2000000,.now=slow_now,.pause=slow_pause};
    struct fs_request_scope short_scope;
    slow_flush=true; fs_request_enter(&short_scope,&short_request);
    OK(dos_save_commit(&save,false));
    fs_request_leave(&short_scope);
    assert(slow_time>short_request.deadline && !save.failed && !native.readonly);
    struct fat_entry entry; assert(vfs_stat(&table,name,&entry)==-FS_ENOENT);
    snprintf(name,sizeof(name),"%s\\VM00000007.COW",root); read_file(&table,name,"transient window");
    struct vfs_find find; snprintf(name,sizeof(name),"%s\\G0-*.BAK",root); OK(vfs_find_first(&table,name,0,&find,&entry));
    /* An installer writes 1 MiB plus its configuration through the FAT view:
     * 2048 data sectors, more than the 1024 rows of a transient overlay. */
    struct dos_file_volume *guest=calloc(1,sizeof(*guest)); assert(guest);
    OK(dos_file_volume_open(guest,&cache,&merged_device,true));
    OK(vfs_mkdir(&guest->table,"C:\\GAME",0)); OK(vfs_mkdir(&guest->table,"C:\\GAME\\TEST",0));
    static uint8_t payload[1024*1024]; for (unsigned i=0;i<sizeof(payload);i++) payload[i]=(uint8_t)(i*131u+i/4096u);
    int fd=vfs_open(&guest->table,"C:\\GAME\\TEST\\INSTALL.BIN",VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0); assert(fd>=0);
    unsigned before_flushes=physical_flushes;
    uint64_t before_bytes=physical_bytes;
    barrier_bytes=physical_bytes; barrier_max_bytes=0;
    unsigned before_readonly=readonly_records,before_slow=slow_flushes;
    slow_flush=true;
    /* Enter the production unified IFS request dispatcher with a valid SFT
     * and SDA/DTA. Memory transport is the only guest-side fake. */
    static struct dos_unified unified;
    static struct dfv2_ifs ifs;
    memset(&unified,0,sizeof(unified)); memset(ifs_memory,0,sizeof(ifs_memory));
    unified.layout.sft_count=1; unified.layout.slot[0]=(struct dos_file_far){0,0x100};
    unified.layout.sda=(struct dos_file_far){0,0x200};
    struct dos_file_ops ops={.check=ifs_check,.read=ifs_read,.write=ifs_write,.wall=slow_now,.pause=slow_pause};
    dfv2_ifs_init(&ifs,&unified,&ops,0,1,1);
    OK(dfv2_ifs_map(&ifs,2,&guest->table,2,false)); ifs.active=true; ifs.owned=1u<<2;
    ifs.file[0]=(struct dfv2_ifs_file){.used=true,.guest=2,.handle=fd,.nonce=7,
        .generation=guest->table.vfs->generation[2],.table=&guest->table};
    fs_wr16(ifs_memory+0x1000,1); fs_wr16(ifs_memory+0x1005,0x8002); fs_wr32(ifs_memory+0x101b,7);
    fs_wr16(ifs_memory+0x2000+DFV2_SDA_DTA+2,0x300);
    struct dfv2_backend backend; dfv2_ifs_backend(&ifs,&backend);
    for (unsigned at=0;at<sizeof(payload);at+=16384) {
        memcpy(ifs_memory+0x3000,payload+at,16384);
        struct dfv2_call call={.ax=0x1109,.es=0x100,.cx=16384}; struct dfv2_critical critical={0};
        assert(backend.request(backend.arg,DFV2_ROLE_LOCAL,&call,&critical)==DOS_FILE_DONE);
        assert(!(call.flags&1) && call.cx==16384 && !critical.raise);
    }
    struct dfv2_call commit={.ax=0x1107,.es=0x100}; struct dfv2_critical critical={0};
    assert(backend.request(backend.arg,DFV2_ROLE_LOCAL,&commit,&critical)==DOS_FILE_DONE);
    assert(!(commit.flags&1) && !critical.raise && !ifs.stats.failed);
    guest->table.request=0; /* the fixture owns the handle's final close */
    assert(slow_flushes==before_slow+1 && readonly_records==before_readonly && !native.readonly && !guest->fat.readonly && !save.failed);
    assert(physical_flushes-before_flushes<4096);
    puts("PASS slow-flush IFS COPY: 1 MiB, 3 s device flush, explicit commit, zero readonly records; journal outlives original 2 s caller");
    OK(vfs_close(&guest->table,fd)); write_file(&guest->table,"C:\\GAME\\TEST\\SETUP.CFG","sound=sb16 irq=7");
    printf("MEASURE desktop COPY bytes=%zu barriers=%u flushed_bytes=%llu max_bytes_per_barrier=%llu\n",
        sizeof(payload),physical_flushes-before_flushes,(unsigned long long)(physical_bytes-before_bytes),
        (unsigned long long)barrier_max_bytes);
    OK(dos_file_volume_close(guest)); assert(save.rows>2048 && save.end<save.quota);
    /* A second window of the same user: share conflict, nothing written. */
    struct dos_save other_save={0}; struct dos_save_file other_file={.table=&table};
    uint32_t end=save.end; char other_path[DOS_SAVE_PATH]; unsigned other_archived;
    assert(dos_save_store_open(&other_file,&other_save,&desk,root,other_path,&other_archived)==-VFS_ESHARE);
    assert(other_file.fd<0 && !other_archived && !other_save.index_pages && save.end==end);
    /* First writer appends, commits and closes in the second opener's
     * stat/open gap. The successor must replay that append, never truncate it. */
    OK(vfs_pagefile_trim(&table,save_file.fd,save.end)); /* cross the old physical EOF */
    handover_path=path;
    OK(dos_save_store_open(&other_file,&other_save,&desk,root,other_path,&other_archived));
    assert(handovers==1 && !handover_path && !other_archived && other_save.committed==handover_frontier);
    uint8_t handover_sector[512]; OK(dos_save_read(&other_save,7000,handover_sector));
    for (unsigned i=0;i<sizeof(handover_sector);i++) assert(handover_sector[i]==0xb7);
    OK(vfs_handle_stat(&table,other_file.fd,&entry,0)); assert(entry.size==handover_frontier);
    dos_save_release(&other_save); OK(vfs_close(&table,other_file.fd));
    puts("PASS journal handover: append/commit/close between path stat and open survives successor replay");
    /* A read-only journal is an access denial, never a sharing conflict. */
    OK(vfs_attrib(&table,path,FAT_ATTR_RO));
    other_save=(struct dos_save){0}; other_file=(struct dos_save_file){.table=&table};
    assert(dos_save_store_open(&other_file,&other_save,&desk,root,other_path,&other_archived)==-FS_EACCES);
    assert(other_file.fd<0 && !other_archived && !other_save.index_pages);
    OK(vfs_stat(&table,path,&entry)); assert(entry.size==handover_frontier);
    OK(vfs_attrib(&table,path,0));
    puts("PASS read-only journal: EACCES, no transient classification or mutation");
    /* Reboot: the tree is still there, sealed, from the profile's file. */
    vfs_table_destroy(&table); OK(vfs_detach(&space,2)); vfs_destroy(&space); cache_destroy(&cache);
    OK(cache_init(&cache,65536)); OK(fat_mount(&native,&cache,&system_device,0,SYSTEM_SECTORS,true));
    vfs_init(&space); OK(vfs_attach(&space,2,&native)); OK(vfs_table_init(&space,&table,2));
    save=(struct dos_save){0}; save_file=(struct dos_save_file){.table=&table};
    OK(dos_save_store_open(&save_file,&save,&desk,root,path,&archived)); assert(!archived && save.sealed && save.rows>2048);
    OK(dos_file_volume_open(guest,&cache,&merged_device,true));
    fd=vfs_open(&guest->table,"C:\\GAME\\TEST\\INSTALL.BIN",VFS_READ,VFS_DENY_WRITE,0); assert(fd>=0);
    static uint8_t back[1024*1024]; size_t got=0; OK(vfs_read(&guest->table,fd,back,sizeof(back),&got));
    assert(got==sizeof(back) && !memcmp(back,payload,sizeof(back))); OK(vfs_close(&guest->table,fd));
    read_file(&guest->table,"C:\\GAME\\TEST\\SETUP.CFG","sound=sb16 irq=7");
    OK(dos_file_volume_close(guest)); namespace_close(true);
    /* The title's store and Bob's desktop C: never see Alice's install. */
    save=(struct dos_save){0}; save_file=(struct dos_save_file){.table=&table};
    OK(dos_save_store_open(&save_file,&save,&title,root,path,&archived)); assert(!archived && !save.rows); namespace_close(true);
    OK(dos_identity_root(&bob,DOS_ROOT_STORE,root,sizeof(root))); OK(dos_identity_prepare(&bob,&table,DOS_ROOT_STORE));
    save=(struct dos_save){0}; save_file=(struct dos_save_file){.table=&table};
    OK(dos_save_store_open(&save_file,&save,&desk,root,path,&archived)); assert(!archived && !save.rows);
    OK(dos_file_volume_open(guest,&cache,&merged_device,true));
    assert(vfs_stat(&guest->table,"C:\\GAME\\TEST\\INSTALL.BIN",&entry)==-FS_ENOENT);
    OK(dos_file_volume_close(guest)); namespace_close(true);
    /* A changed base (system update, title removal) preserves Alice's C:
     * under a dated archive and starts an empty one: sectors never move
     * between FAT images. */
    OK(dos_identity_root(&alice,DOS_ROOT_STORE,root,sizeof(root)));
    struct dos_save_identity changed=identity(DOS_SAVE_DESKTOP,'b');
    save=(struct dos_save){0}; save_file=(struct dos_save_file){.table=&table};
    OK(dos_save_store_open(&save_file,&save,&changed,root,path,&archived)); assert(archived==1 && !save.rows); namespace_close(true);
    uint32_t backups=0; snprintf(name,sizeof(name),"%s\\G0-*.BAK",root);
    for (int e=vfs_find_first(&table,name,0,&find,&entry);!e;e=vfs_find_next(&table,&find,&entry)) if (entry.size>2048u*1024u) backups++;
    assert(backups==1);
    /* Real FAT exhaustion refuses records before acknowledgement, while
     * the existing journal capacity still covers its commit and final seal. */
    save=(struct dos_save){0}; save_file=(struct dos_save_file){.table=&table};
    OK(dos_save_store_open(&save_file,&save,&changed,root,path,&archived));
    uint32_t frontier=save.committed; assert(frontier==1024);
    uint8_t sector[512]; memset(sector,0x3e,sizeof(sector));
    OK(dos_save_write(&save,7001,sector));
    int filler=vfs_open(&table,"C:\\FILL.BIN",VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0); assert(filler>=0);
    uint64_t free_bytes; uint32_t cluster_bytes;
    for (;;) {
        OK(vfs_free_space(&table,2,&free_bytes,&cluster_bytes)); assert(cluster_bytes==512);
        if (!free_bytes) break;
        size_t amount=free_bytes>sizeof(payload) ? sizeof(payload) : (size_t)free_bytes,done=0;
        OK(vfs_write(&table,filler,payload,amount,&done)); assert(done==amount);
    }
    OK(vfs_close(&table,filler));
    unsigned acknowledged=1; int full_error;
    while (!(full_error=dos_save_write(&save,7001+acknowledged,sector))) acknowledged++;
    assert(acknowledged && full_error==-FS_ENOSPC && !save.failed && save.full && !save.readonly);
    OK(dos_save_commit(&save,false)); OK(dos_save_commit(&save,true)); frontier=save.committed;
    namespace_close(false);
    save=(struct dos_save){0}; save_file=(struct dos_save_file){.table=&table};
    OK(dos_save_store_open(&save_file,&save,&changed,root,path,&archived));
    assert(save.committed==frontier && save.rows==acknowledged && save.sealed && !archived);
    uint8_t recovered[512];
    for (unsigned i=0;i<acknowledged;i++) { OK(dos_save_read(&save,7001+i,recovered)); assert(!memcmp(recovered,sector,512)); }
    assert(dos_save_read(&save,7001+acknowledged,recovered)==-FS_ENOENT); namespace_close(true);
    puts("PASS real FAT ENOSPC: records refused upfront, acknowledged data and reserved commit/seal survive close and replay without freeing space");
    /* Quota bounds: titles keep 64 MiB, the desktop C: allows 256 MiB. */
    struct cut_file *f=calloc(1,sizeof(*f)); assert(f); struct dos_save_io io=cut_ops(f); struct dos_save s={.quota=DOS_SAVE_DESKTOP_QUOTA};
    assert(dos_save_open(&s,&io,&title,0)==-FS_EINVAL); s=(struct dos_save){.quota=DOS_SAVE_DESKTOP_QUOTA+512u};
    assert(dos_save_open(&s,&io,&desk,0)==-FS_EINVAL); s=(struct dos_save){0};
    OK(dos_save_open(&s,&io,&desk,0)); assert(s.quota==DOS_SAVE_DESKTOP_QUOTA); dos_save_release(&s); free(f);
    free(guest);
    vfs_table_destroy(&table); OK(vfs_detach(&space,2)); vfs_destroy(&space); cache_destroy(&cache);
    puts("PASS fx-dosc desktop C:: namespace 0 in PROFILE\\Settings\\DOS, 1 MiB install (>1024 sectors) persists across close and reboot, one writer, titles/transient files/other users separate, stale transient and changed base archived, 64/256 MiB bounds");
}
#include "durability_test.inc"
#include "storage_commit_test.inc"
#include "large_managers_test.inc"
#include "copy_perf_test.inc"
#include "snapshot_test.inc"
#include "admission_test.inc"
#include "rebase_test.inc"
#include "dosmode_drive_test.inc"
int main(int argc,char **argv) {
    setvbuf(stdout,0,_IOLBF,0);
    if (argc==2 && !strcmp(argv[1],"--rebase")) rebase_tests();
    else if (argc==2 && !strcmp(argv[1],"--dos-mode-drive")) dos_mode_drive_tests();
    else if (argc==2 && !strcmp(argv[1],"--stores")) { store_tests(); partitioned_export_test(); profile_store_tests(); }
    else if (argc==2 && !strcmp(argv[1],"--obligation-marker")) obligation_coalesced_drain();
    else if (argc==2 && !strcmp(argv[1],"--obligation-delete")) obligation_unlink_retry();
    else if (argc==2 && !strcmp(argv[1],"--obligation-dup")) obligation_dup_shrink();
    else if (argc==2 && !strcmp(argv[1],"--admission")) admission_tests();
    else if (argc==2 && !strcmp(argv[1],"--copy-accept")) copy_perf_tests();
    else if (argc==2 && !strcmp(argv[1],"--copy-bench")) copy_perf_tests();
    else if (argc==2 && !strcmp(argv[1],"--snapshot")) snapshot_tests();
    else if (argc==2 && !strcmp(argv[1],"--storage-commit")) { slow_commit_tests(); mirror_commit_test(); interrupted_mirror_tests(); storage_budget_test(); partitioned_provider_test(); }
    else if (argc==2 && !strcmp(argv[1],"--partitioned-provider")) partitioned_provider_test();
    else if (argc==2 && !strcmp(argv[1],"--large-managers")) large_manager_test();
    else { rebase_tests(); crash_tests(); interrupted_journal_tests(); store_tests(); partitioned_export_test(); dos_mode_drive_tests(); physical_cut_tests(false); physical_cut_tests(true); profile_store_tests(); desktop_store_tests(); durability_tests(); slow_commit_tests(); mirror_commit_test(); interrupted_mirror_tests(); storage_budget_test(); partitioned_provider_test(); large_manager_test(); copy_perf_tests(); snapshot_tests(); admission_tests(); }
    assert(!fs_host_contig_live); fflush(stdout); return 0;
}
