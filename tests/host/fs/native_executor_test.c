/* fx-layout-exec: the kernel migration executor on a real FAT32 volume
 * through the production FAT, VFS, journal, planner and boot probe, on the
 * fake block device with a volatile write cache.
 *   request <image> <action>              the update agent's sealed request
 *   boot <image> <accounts>               one start: executor, then the probe
 *   matrix <base> <work> <accounts> [stride [first]]
 *       a power cut at every device event of the start (each in a fresh
 *       process on a copy of base), then a second start that must end on
 *       the same tree as the uncut one; every stride-th cut is cut again
 *       during its resume. NLX_SHARD=k/n keeps the k-th of n disjoint shards
 *       of the points the other selectors keep (tests/host/suite_groups.json).
 * ACCOUNT/OWNER lane stand-ins read the accounts file ("uid old new") and
 * check the physical state the real hooks require.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "fake.h"
#include "vfs.h"
#include "native_executor.h"
#include "native_layout.h"
#include <ciuki/sha256.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#define CHECK(x) do { if(!(x)) { printf("FAIL %s:%d: %s\n",__FILE__,__LINE__,#x); exit(1); } } while(0)
static struct fake disk; static struct block_cache cache; static struct fat_volume volume; static struct vfs vfs;
static struct nl_plan_account accounts[NL_PLAN_ACCOUNTS]; static unsigned account_count;
static unsigned rebinds,unbinds;
int __real_nl_plan_cursor_next(const struct nl_plan *,struct nl_plan_cursor *,struct nl_plan_op *);
int __wrap_nl_plan_cursor_next(const struct nl_plan *p,struct nl_plan_cursor *c,struct nl_plan_op *out)
{
    int e=__real_nl_plan_cursor_next(p,c,out);
    if(getenv("NLX_ORACLE")) {
        struct nl_plan_op expected; int reference=nl_plan_next(p,&expected); CHECK(reference==e);
        if(!e) {
            CHECK(expected.kind==out->kind);
            if(out->kind!=NL_PLAN_DONE) CHECK(!strcmp(expected.source,out->source) && !strcmp(expected.target,out->target));
        }
    }
    return e;
}
int native_layout_generations(struct vfs_table *t,uint64_t *a,uint64_t *o)
{
    (void)t;
    if(getenv("NLX_GENERATION_ERROR")) return -EIO;
    if(!getenv("NLX_ACCOUNTS")) return -ENOENT;
    *a=strtoull(getenv("NLX_ACCOUNTS"),0,10); *o=getenv("NLX_OWNERS")?strtoull(getenv("NLX_OWNERS"),0,10):1;
    return 0;
}
static int kind(struct vfs_table *t,const char *path)
{
    char full[80]; struct fat_entry e; snprintf(full,sizeof(full),"C:%s",path);
    int r=vfs_stat(t,full,&e); return r ? 0 : (e.attr&FAT_ATTR_DIR) ? 2 : 1;
}
int native_layout_accounts(struct vfs_table *t,struct nl_plan_account *rows,unsigned capacity,unsigned *count)
{
    CHECK(!native_layout_views(t->vfs,2));
    if(getenv("NLX_NO_OWNER")) return -ENOENT;
    CHECK(capacity>=account_count); memcpy(rows,accounts,account_count*sizeof(*rows)); *count=account_count; return 0;
}
int native_layout_rebind(struct vfs_table *t,const struct nl_plan_account *rows,unsigned count,bool inverse)
{
    CHECK(!native_layout_views(t->vfs,2)); CHECK(count==account_count && !memcmp(rows,accounts,count*sizeof(*rows)));
    if(!inverse && getenv("NLX_FAIL_REBIND")) return -EIO;
    for(unsigned i=0;i<count;i++) {
        const char *from=inverse ? rows[i].new_root : rows[i].old_root,*to=inverse ? rows[i].old_root : rows[i].new_root;
        if(kind(t,from) || kind(t,to)!=2) { printf("REBIND state uid=%u inverse=%u from=%d to=%d\n",rows[i].uid,inverse,kind(t,from),kind(t,to)); return -EIO; }
    }
    if(inverse) unbinds++; else rebinds++;
    return 0;
}
/* fx-inuse round 3: the restart pins' record as proc/posixpath.c makes it
 * around each migration turn (vfs_relocation_locked). NLX_PIN names one
 * pinned object (physical path); start() checks that the executor carried
 * it to NLX_PIN_TO. A second record of the same slot with another first
 * cluster (a stale pin of a reused slot) is never carried. */
static struct fat_entry pin_object; static bool pin_on; static unsigned pin_turns,pin_moves;
static struct fat_pin_slot pin_record(const struct fat_entry *e,uint32_t first)
{
    return (struct fat_pin_slot){.parent=e->parent,.index=e->index,.first=first,.create_date=e->times.create_date,
        .create_time=e->times.create_time,.create_tenths=e->times.create_tenths,.dir=(e->attr&FAT_ATTR_DIR)!=0};
}
bool px_volume_relocating(struct vfs *v,struct fat_volume *vol,bool begin)
{
    (void)v;
    if(vol->pin_slots) {   /* the end of a turn (and a begin never inherits a record) */
        CHECK(vol->pin_slot_count==2 && !vol->pin_slots[1].moved);
        if(vol->pin_slots[0].moved) { pin_object.parent=vol->pin_slots[0].moved_parent; pin_object.index=vol->pin_slots[0].moved_index; pin_moves++; }
        free(vol->pin_slots); vol->pin_slots=0; vol->pin_slot_count=0;
    }
    if(!begin || !pin_on) return true;
    pin_turns++;
    vol->pin_slots=calloc(2,sizeof(*vol->pin_slots)); CHECK(vol->pin_slots);
    vol->pin_slots[0]=pin_record(&pin_object,pin_object.first);
    vol->pin_slots[1]=pin_record(&pin_object,pin_object.first+1);
    vol->pin_slot_count=2;
    return true;
}
static void load_accounts(const char *path)
{
    FILE *in=fopen(path,"r"); CHECK(in); char line[512];
    while(fgets(line,sizeof(line),in)) {
        struct nl_plan_account *a=&accounts[account_count]; CHECK(account_count<NL_PLAN_ACCOUNTS);
        CHECK(sscanf(line,"%u %63s %63s",&a->uid,a->old_root,a->new_root)==3); account_count++;
    }
    fclose(in);
}
static uint64_t identity(void) { return (UINT64_C(1)<<32)|volume.volume_serial; }
static int up(const char *image,unsigned cut)
{
    CHECK(!fake_open(&disk,image)); disk.reorder=true; disk.cut_at=cut; disk.cut_mode=cut%3;
    CHECK(!cache_init(&cache,0)); vfs_init(&vfs);
    int e=fat_mount(&volume,&cache,&disk.dev,0,disk.dev.capacity,true); if(e) return e;
    CHECK(!vfs_attach(&vfs,2,&volume)); return 0;
}
static void down(void)
{
    native_layout_release(&vfs);
    volume.layout_recovery=false; /* a withheld volume is still unmounted cleanly by the harness */
    CHECK(!vfs_detach(&vfs,2)); vfs_destroy(&vfs); cache_destroy(&cache); fake_close(&disk);
}
/* ---- the tree as sorted lines ------------------------------------------- */
static char **lines; static unsigned line_count;
static int by_text(const void *a,const void *b) { return strcmp(*(char *const *)a,*(char *const *)b); }
static void list(struct vfs_table *t,const char *directory)
{
    char pattern[FS_PATH_BYTES]; snprintf(pattern,sizeof(pattern),"C:%s/*",directory[1] ? directory : "");
    struct vfs_find *f=malloc(sizeof(*f)); struct fat_entry *e=malloc(sizeof(*e)); CHECK(f && e);
    char (*names)[FS_NAME_BYTES]=0; uint8_t *dirs=0; uint32_t *sizes=0; unsigned n=0;
    for(int r=vfs_find_first(t,pattern,0x37|VFS_FIND_LFN,f,e);!r;r=vfs_find_next(t,f,e)) {
        if((e->attr&FAT_ATTR_VOLUME) || !strcmp(e->name,".") || !strcmp(e->name,"..")) continue;
        names=realloc(names,(n+1)*sizeof(*names)); dirs=realloc(dirs,n+1); sizes=realloc(sizes,(n+1)*sizeof(*sizes)); CHECK(names && dirs && sizes);
        strcpy(names[n],e->name); dirs[n]=(e->attr&FAT_ATTR_DIR)!=0; sizes[n++]=e->size;
    }
    free(f); free(e);
    for(unsigned i=0;i<n;i++) {
        char path[1100]; snprintf(path,sizeof(path),"%s/%s",directory[1] ? directory : "",names[i]);
        if(!strcasecmp(path,"/System/Update") || !strcasecmp(path,"/System/Rollback")) continue;
        char *line=malloc(1400); CHECK(line);
        if(dirs[i]) snprintf(line,1400,"%s/",path);
        else {
            char full[1104]; snprintf(full,sizeof(full),"C:%s",path); uint8_t sum[32]; struct sha256_ctx sha; sha256_init(&sha);
            int fd=vfs_open(t,full,VFS_READ,VFS_DENY_NONE,0); CHECK(fd>=0); char block[4096]; size_t done;
            while(!vfs_read(t,fd,block,sizeof(block),&done) && done) sha256_update(&sha,block,done);
            vfs_close(t,fd); sha256_final(&sha,sum);
            snprintf(line,1400,"%s\t%u\t%02x%02x%02x%02x%02x%02x%02x%02x",path,sizes[i],sum[0],sum[1],sum[2],sum[3],sum[4],sum[5],sum[6],sum[7]);
        }
        lines=realloc(lines,(line_count+1)*sizeof(*lines)); CHECK(lines); lines[line_count++]=line;
        if(dirs[i]) list(t,path);
    }
    free(names); free(dirs); free(sizes);
}
/* One start. Returns the executor's error; digest covers the physical tree
 * outside the update and rollback directories, the result and the layout. */
static int start(const char *image,bool print,uint8_t digest[32],unsigned cut)
{
    if(!cut && getenv("NLX_CUT")) cut=(unsigned)atoi(getenv("NLX_CUT"));
    int e=up(image,cut);
    unsigned result=0,layout=9; bool user=false; int probe=-1;
    uint32_t began=fs_now_ms();
    pin_on=false; pin_turns=pin_moves=0;
    if(!e && getenv("NLX_PIN")) {
        static struct vfs_table pins; char full[FS_PATH_BYTES]; snprintf(full,sizeof(full),"C:%s",getenv("NLX_PIN"));
        CHECK(!vfs_table_init(&vfs,&pins,2)); CHECK(!vfs_stat(&pins,full,&pin_object)); vfs_table_destroy(&pins); pin_on=true;
    }
    if(!e) e=nl_exec_boot(&vfs,2,identity(),&result,&user);
    uint32_t executor_ms=fs_now_ms()-began;
    if(cut) _exit(0); /* the power is gone: nothing is flushed, nothing torn down */
    if(e==-FS_EUCLEAN && !vfs.volumes[2]) { printf("MOUNT refused\n"); return e; }
    probe=native_layout_probe(&vfs,2); layout=probe<0 ? 9u : (unsigned)probe;
    /* The physical tree: read without the views. */
    native_layout_release(&vfs);
    bool withheld=volume.layout_recovery; volume.layout_recovery=false;
    static struct vfs_table table; CHECK(!vfs_table_init(&vfs,&table,2));
    if(pin_on && getenv("NLX_PIN_TO")) {
        char full[FS_PATH_BYTES]; struct fat_entry to; snprintf(full,sizeof(full),"C:%s",getenv("NLX_PIN_TO"));
        CHECK(!vfs_stat(&table,full,&to));
        bool carried=to.parent==pin_object.parent && to.index==pin_object.index && to.first==pin_object.first;
        printf("PIN\t%s\tmoves=%u\tturns=%u\tslot=%u/%u\ttarget=%u/%u\n",carried ? "carried" : "lost",pin_moves,pin_turns,
               pin_object.parent,pin_object.index,to.parent,to.index);
    }
    line_count=0; list(&table,"/"); vfs_table_destroy(&table);
    qsort(lines,line_count,sizeof(*lines),by_text);
    struct sha256_ctx sha; sha256_init(&sha);
    for(unsigned i=0;i<line_count;i++) { sha256_update(&sha,lines[i],strlen(lines[i])+1); if(print) printf("L\t%s\n",lines[i]); free(lines[i]); }
    free(lines); lines=0;
    uint8_t tail[2]={(uint8_t)layout,(uint8_t)(withheld ? 1 : 0)}; sha256_update(&sha,tail,2); sha256_final(&sha,digest);
    if(print) printf("RESULT\terror=%d\tresult=%u\tuser=%u\tlayout=%u\twithheld=%u\trebinds=%u\tunbinds=%u\tevents=%u\texecutor_ms=%u\n",
                     e,result,user,layout,withheld,rebinds,unbinds,disk.events,executor_ms);
    unsigned events=disk.events; down();
    return e ? e : (int)events;
}
/* ---- cut matrix ---------------------------------------------------------
 * One uncut start runs in this process. After the device calls selected
 * below, a forked child takes the disk as a power cut leaves it (the stable
 * file plus an adversarial subset of the volatile cache), and a fresh
 * process starts from that disk: it must end on the uncut start's tree. */
static const char *matrix_base,*matrix_work,*matrix_accounts,*self; static char reference_hex[65];
static unsigned stride=1,taken,recuts,last_cut,verified; static int (*device_write)(struct blkdev *,uint64_t,uint32_t,const void *),(*device_flush)(struct blkdev *);
static void copy(const char *from,const char *to)
{
    int in=open(from,O_RDONLY),out=open(to,O_WRONLY|O_CREAT|O_TRUNC,0600); CHECK(in>=0 && out>=0);
    off_t size=lseek(in,0,SEEK_END); lseek(in,0,SEEK_SET);
    for(off_t done=0;done<size;) { ssize_t n=copy_file_range(in,0,out,0,(size_t)(size-done),0); CHECK(n>0); done+=n; }
    close(in); close(out);
}
static bool selected(void)
{
    unsigned n=disk.events; if(n<2 || n==last_cut) return false;
    const struct fake_event *e=&disk.trace[n-1],*p=&disk.trace[n-2];
    /* Every barrier, the event after it, every write or persist that does
     * not continue a run of neighbouring sectors (directory, FAT, record
     * boundaries), and every stride-th event inside such runs. */
    bool run=e->kind==p->kind && (e->lba==p->lba+1 || e->lba+1==p->lba);
    return e->kind=='B' || p->kind=='B' || !run || !(n%stride);
}
static void snapshot(void)
{
    if(!selected()) return;
    last_cut=disk.events; unsigned mode=taken%3; bool again=!(taken%7); taken++; if(again) recuts++;
    if(getenv("NLX_COUNT")) return; /* count the cut points only */
    if(getenv("NLX_ONLY") && last_cut!=(unsigned)atoi(getenv("NLX_ONLY"))) return; /* reproduce one cut */
    if(getenv("NLX_FROM") && last_cut<(unsigned)atoi(getenv("NLX_FROM"))) return; /* every point of the final phase only */
    if(getenv("NLX_SAMPLE") && (taken-1)%(unsigned)atoi(getenv("NLX_SAMPLE"))) return; /* a quick pass over every n-th point */
    if(getenv("NLX_SHARD")) { /* the k-th of n shards: kept point i (in NLX_SAMPLE units) belongs to shard i%n */
        unsigned k=0,n=0,sample=getenv("NLX_SAMPLE") ? (unsigned)atoi(getenv("NLX_SAMPLE")) : 1;
        CHECK(sscanf(getenv("NLX_SHARD"),"%u/%u",&k,&n)==2 && n && k<n && sample);
        if(((taken-1)/sample)%n!=k) return;
    }
    if(!(taken%500)) printf("PROGRESS\tcuts=%u\tevent=%u\n",taken,last_cut);
    fflush(stdout); pid_t pid=fork(); CHECK(pid>=0);
    if(!pid) {
        copy(matrix_base,matrix_work);
        int out=open(matrix_work,O_WRONLY); if(out<0) _exit(90);
        for(unsigned i=disk.pending_count;i>0;i--) {
            if(mode==0 || (mode==1 && i<=disk.pending_count/2) || (mode==2 && (i&1))) continue;
            if(pwrite(out,disk.pending[i-1].data,512,(off_t)(disk.pending[i-1].lba*512))!=512) _exit(91);
        }
        close(out);
        if(getenv("NLX_KEEP")) copy(matrix_work,getenv("NLX_KEEP")); /* the disk as the cut left it */
        char recut[16]; snprintf(recut,sizeof(recut),"%u",again ? 1+last_cut%389 : 0);
        execl(self,self,"resume",matrix_work,matrix_accounts,reference_hex,recut,(char *)0); _exit(92);
    }
    int status=0; CHECK(waitpid(pid,&status,0)==pid);
    if(!WIFEXITED(status) || WEXITSTATUS(status)) { printf("FAIL cut after event %u (%c lba %llu) status=%d\n",last_cut,disk.trace[last_cut-1].kind,(unsigned long long)disk.trace[last_cut-1].lba,status); exit(1); }
    const char *checkpoint=getenv("NLX_CHECKPOINT");
    if(checkpoint) {
        char temporary[4096]; CHECK(snprintf(temporary,sizeof(temporary),"%s.new",checkpoint)<(int)sizeof(temporary));
        FILE *out=fopen(temporary,"w"); CHECK(out); CHECK(fprintf(out,"%u\n",last_cut)>0);
        CHECK(!fflush(out) && !fsync(fileno(out)) && !fclose(out)); CHECK(!rename(temporary,checkpoint));
    }
    verified++;
    if(getenv("NLX_LIMIT") && verified>=(unsigned)atoi(getenv("NLX_LIMIT"))) {
        printf("PAUSED\tverified=%u\tevent=%u\n",verified,last_cut); _exit(75);
    }
}
static int cut_write(struct blkdev *d,uint64_t lba,uint32_t n,const void *p) { int e=device_write(d,lba,n,p); snapshot(); return e; }
static int cut_flush(struct blkdev *d) { int e=device_flush(d); snapshot(); return e; }
static void hex(const uint8_t digest[32],char out[65]) { for(unsigned i=0;i<32;i++) snprintf(out+2*i,3,"%02x",digest[i]); }
int main(int argc,char **argv)
{
    CHECK(argc>=3); setvbuf(stdout,0,_IONBF,0); self=argv[0];
    if(!strcmp(argv[1],"request")) {
        CHECK(argc==4 && !up(argv[2],0));
        static struct vfs_table table; CHECK(!vfs_table_init(&vfs,&table,2));
        struct nl_exec_request r={.action=(uint32_t)atoi(argv[3]),.volume=identity()}; memset(r.update,7,32);
        if(getenv("NLX_ACCOUNTS")) { r.generations=true; r.accounts=strtoull(getenv("NLX_ACCOUNTS"),0,10); r.owners=getenv("NLX_OWNERS")?strtoull(getenv("NLX_OWNERS"),0,10):1; }
        uint8_t wire[512]; struct nl_exec_request back; nl_exec_request_encode(&r,wire);
        CHECK(!nl_exec_request_decode(wire,&back) && back.action==r.action && back.volume==r.volume);
        wire[70]^=1; CHECK(nl_exec_request_decode(wire,&back)==-FS_EUCLEAN);
        CHECK(!nl_exec_request_write(&table,2,&r));
        printf("TRIAL\t%d\n",nl_exec_trial(&table,2));
        vfs_table_destroy(&table); down(); return 0;
    }
    if(!strcmp(argv[1],"boot")) {
        CHECK(argc==4); load_accounts(argv[3]); uint8_t digest[32];
        int e=start(argv[2],true,digest,0); return e<0 && !getenv("NLX_EXPECT_ERROR") ? 1 : 0;
    }
    if(!strcmp(argv[1],"resume")) {
        CHECK(argc==6); load_accounts(argv[3]); unsigned recut=(unsigned)atoi(argv[5]); uint8_t digest[32]; char text[65];
        if(recut) { /* the resumed start is cut too */
            pid_t pid=fork(); CHECK(pid>=0);
            if(!pid) { (void)start(argv[2],false,digest,recut); _exit(0); }
            int status=0; CHECK(waitpid(pid,&status,0)==pid && WIFEXITED(status) && !WEXITSTATUS(status));
        }
        int e=start(argv[2],false,digest,0); hex(digest,text);
        if(e<0) { printf("resume error=%d\n",e); return 2; }
        if(strcmp(text,argv[4])) { printf("resume reached another tree\n"); return 3; }
        return 0;
    }
    CHECK(!strcmp(argv[1],"matrix") && argc>=5);
    matrix_base=argv[2]; matrix_work=argv[3]; matrix_accounts=argv[4]; load_accounts(argv[4]);
    if(argc>5) stride=(unsigned)atoi(argv[5]);
    CHECK(stride);
    /* The reference: an uncut start on a copy, and a further start that changes nothing. */
    uint8_t reference[32],again[32]; copy(matrix_base,matrix_work);
    int events=start(matrix_work,false,reference,0); CHECK(events>0);
    CHECK(start(matrix_work,false,again,0)>=0 && !memcmp(reference,again,32));
    hex(reference,reference_hex);
    /* The same start again on the base itself (the caller gives a scratch
     * copy), with a cut taken after each selected device call. */
    int e=up(matrix_base,0); CHECK(!e);
    device_write=disk.dev.write; device_flush=disk.dev.flush; disk.dev.write=cut_write; disk.dev.flush=cut_flush;
    unsigned result=0; bool user=false; e=nl_exec_boot(&vfs,2,identity(),&result,&user); CHECK(!e);
    disk.dev.write=device_write; disk.dev.flush=device_flush;
    printf("MATRIX\tevents=%u\tcuts=%u\trecuts=%u\tresult=%u\tverified=%u\n",disk.events,taken,recuts,result,verified);
    down(); return 0;
}
