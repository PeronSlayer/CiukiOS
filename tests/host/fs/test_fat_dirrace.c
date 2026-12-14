/* fx-fatrace: readers of a FAT directory while other tasks change it.
 * upd13t acc-indexed-ddraw-640 failed with EILSEQ (84): the desktop's stat
 * of a missing seed record in <profile>/Settings scanned past a long name
 * another task was creating there. A FAT name change publishes more than
 * one state (fat.c publish(): the LFN slots, then the short entry), and a
 * strict-names reader took the published LFN-only state for a damaged
 * chain. This harness runs the desktop's pattern (sh_write_atomic: a long
 * temporary name, then a same-folder rename to a shorter one; unlink;
 * mkdir/rmdir) against stat of a missing name, stat of stable names and a
 * full listing of the same folder, with strict names on or off.
 * A reader must see the folder before or after each change: never EILSEQ,
 * never an 8.3 alias (a name with '~') or any name nobody created, and
 * every stable name always present.
 * Usage: test_fat_dirrace strict|lenient ROUNDS IMAGE
 * Output: one summary line; at most FAIL_LINES failure lines.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "vfs.h"
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#define SECTORS 2880u
#define STABLE 6u
#define READERS 3u
#define FAIL_LINES 8u
#define CACHE_BYTES (512u*1024u)
static struct vfs space;
static struct fat_volume volume;
static struct block_cache cache;
static uint8_t disk[SECTORS*512];
static pthread_mutex_t disk_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t report_lock=PTHREAD_MUTEX_INITIALIZER;
static atomic_bool writers_done;
static atomic_uint eilseq, alias_seen, stranger, stable_missing, other_error, reads_done, listings, fail_lines;
static unsigned rounds;
#define OK(what,expr) do { int e_=(expr); if (e_<0) { fprintf(stderr,"FAIL %s: %s = %d\n",what,#expr,e_); abort(); } } while (0)
static void pause_us(unsigned us) { struct timespec t={0,(long)us*1000}; nanosleep(&t,0); }
/* Every command takes a little real time so unguarded phases overlap. */
static int rd(struct blkdev *d,uint64_t lba,uint32_t n,void *out) {
    assert(!blkdev_range(d,lba,n)); pause_us(40);
    pthread_mutex_lock(&disk_lock); memcpy(out,disk+lba*512,n*512); pthread_mutex_unlock(&disk_lock); return 0;
}
static int wr(struct blkdev *d,uint64_t lba,uint32_t n,const void *in) {
    assert(!blkdev_range(d,lba,n)); pause_us(60);
    pthread_mutex_lock(&disk_lock); memcpy(disk+lba*512,in,n*512); pthread_mutex_unlock(&disk_lock); return 0;
}
static int flush(struct blkdev *d) { (void)d; pause_us(30); return 0; }
static struct blkdev dev={.read=rd,.write=wr,.flush=flush,.capacity=SECTORS,
    .sector_size=512,.write_cache_state=BLKDEV_CACHE_ENABLED};
static void format(void) {
    memset(disk,0,sizeof(disk)); disk[0]=0xeb; disk[1]=0x3c; disk[2]=0x90;
    memcpy(disk+3,"CIUKIOS ",8);
    fs_wr16(disk+11,512); disk[13]=1; fs_wr16(disk+14,1); disk[16]=2;
    fs_wr16(disk+17,224); fs_wr16(disk+19,SECTORS); disk[21]=0xf0;
    fs_wr16(disk+22,9); fs_wr16(disk+24,18); fs_wr16(disk+26,2); disk[38]=0x29;
    memcpy(disk+43,"NO NAME    ",11); memcpy(disk+54,"FAT12   ",8); fs_wr16(disk+510,0xaa55);
    for (unsigned f=0;f<2;f++) { uint8_t *fat=disk+(1+f*9)*512; fat[0]=0xf0; fat[1]=fat[2]=0xff; }
}
static void report(const char *what,const char *name,int e) {
    if (atomic_fetch_add(&fail_lines,1)>=FAIL_LINES) return;
    pthread_mutex_lock(&report_lock); fprintf(stderr,"race: %s name=\"%s\" error=%d\n",what,name,e); pthread_mutex_unlock(&report_lock);
}
static void classify(const char *what,const char *name,int e) {
    if (e==-FS_EILSEQ) atomic_fetch_add(&eilseq,1); else atomic_fetch_add(&other_error,1);
    report(what,name,e);
}
/* A name the writers or the setup made, in its exact long spelling. */
static bool known(const char *name) {
    unsigned n; char tail[16];
    if (!strcmp(name,".") || !strcmp(name,"..")) return true;
    if (sscanf(name,"stable long name %u.cfg%15s",&n,tail)==1 && n<STABLE) return true;
    if (sscanf(name,"start-menu-rec-%u.seed%15s",&n,tail)==1) return true;
    if (sscanf(name,"start-menu-rec-%u.seed.g20-44%15s",&n,tail)==1) return true;
    if (sscanf(name,"New Folder %u%15s",&n,tail)==1) return true;
    return false;
}
/* sh_write_atomic's sequence: create TEMP (long), write, close, rename to
 * the shorter final name in the same folder; then remove it again, and a
 * folder create and remove, so every slot run is reused. */
static void *writer(void *arg) {
    unsigned id=(unsigned)(uintptr_t)arg; struct vfs_table t; OK("table",vfs_table_init(&space,&t,2));
    char temp[96],final[96],dir[96];
    for (unsigned i=0;i<rounds;i++) {
        unsigned k=id*10000u+i;
        snprintf(final,sizeof(final),"C:/SET/start-menu-rec-%04u.seed",k);
        snprintf(temp,sizeof(temp),"%s.g20-44",final);
        int h=vfs_open(&t,temp,VFS_CREATE|VFS_WRITE,VFS_DENY_ALL,0); OK("create",h);
        size_t done; OK("write",vfs_write(&t,h,"1\n",2,&done)); assert(done==2);
        OK("commit",vfs_commit(&t,h)); OK("close",vfs_close(&t,h));
        OK("rename",vfs_rename(&t,temp,final));
        if (i%2) OK("delete",vfs_delete(&t,final));
        if (!(i%3)) {
            snprintf(dir,sizeof(dir),"C:/SET/New Folder %04u",k);
            OK("mkdir",vfs_mkdir(&t,dir,0)); OK("rmdir",vfs_rmdir(&t,dir));
        }
        if (i%2==0 && i>=2) { /* keep the folder bounded: drop an older survivor */
            snprintf(final,sizeof(final),"C:/SET/start-menu-rec-%04u.seed",k-2);
            OK("delete old",vfs_delete(&t,final));
        }
    }
    vfs_table_destroy(&t); return 0;
}
static void *reader(void *arg) {
    unsigned id=(unsigned)(uintptr_t)arg; struct vfs_table t; OK("table",vfs_table_init(&space,&t,2));
    char path[96]; unsigned iteration=0;
    while (!atomic_load(&writers_done) || iteration<4) {
        struct fat_entry st;
        /* The desktop's stat of a record that does not exist yet: the whole
         * folder is scanned, past whatever is being created there. */
        int e=vfs_stat(&t,"C:/SET/start-menu-disk-tools.seed",&st);
        if (e!=-FS_ENOENT) classify("stat-missing",e ? "start-menu-disk-tools.seed" : st.name,e ? e : -1);
        unsigned s=(iteration+id)%STABLE;
        snprintf(path,sizeof(path),"C:/SET/stable long name %u.cfg",s);
        e=vfs_stat(&t,path,&st);
        if (e) { if (e==-FS_ENOENT) { atomic_fetch_add(&stable_missing,1); report("stat-stable",path,e); } else classify("stat-stable",path,e); }
        else if (strcmp(st.name,path+7)) { atomic_fetch_add(&alias_seen,1); report("stat-stable-name",st.name,0); }
        if (id==0 || iteration%2==0) {
            struct vfs_find f; unsigned stable_seen=0;
            int r=vfs_find_first(&t,"C:/SET/*",FAT_ATTR_DIR|FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM,&f,&st);
            while (!r) {
                if (strchr(st.name,'~')) { atomic_fetch_add(&alias_seen,1); report("list-alias",st.name,0); }
                else if (!known(st.name)) { atomic_fetch_add(&stranger,1); report("list-stranger",st.name,0); }
                unsigned n; char tail[8];
                if (sscanf(st.name,"stable long name %u.cfg%7s",&n,tail)==1) stable_seen++;
                r=vfs_find_next(&t,&f,&st);
            }
            if (r!=-FS_ENOENT) classify("list",st.name,r);
            else if (stable_seen!=STABLE) { atomic_fetch_add(&stable_missing,1); report("list-stable-count","",(int)stable_seen); }
            atomic_fetch_add(&listings,1);
        }
        atomic_fetch_add(&reads_done,1); iteration++;
    }
    vfs_table_destroy(&t); return 0;
}
int main(int argc,char **argv) {
    if (argc!=4 || (strcmp(argv[1],"strict") && strcmp(argv[1],"lenient"))) { fprintf(stderr,"usage: %s strict|lenient ROUNDS IMAGE\n",argv[0]); return 2; }
    bool strict=!strcmp(argv[1],"strict"); rounds=(unsigned)strtoul(argv[2],0,10); assert(rounds>=4 && rounds<=2000);
    format(); assert(!cache_init(&cache,CACHE_BYTES) && !fat_mount(&volume,&cache,&dev,0,SECTORS,true));
    volume.strict_names=strict; /* security_policy.c policy_bind_locked sets it on a policy volume */
    vfs_init(&space); assert(!vfs_attach(&space,2,&volume));
    struct vfs_table setup; assert(!vfs_table_init(&space,&setup,2));
    OK("setup mkdir",vfs_mkdir(&setup,"C:/SET",0));
    char path[96];
    for (unsigned s=0;s<STABLE;s++) {
        snprintf(path,sizeof(path),"C:/SET/stable long name %u.cfg",s);
        int h=vfs_open(&setup,path,VFS_CREATE|VFS_WRITE,VFS_DENY_NONE,0); OK("setup create",h);
        OK("setup close",vfs_close(&setup,h));
    }
    OK("setup flush",vfs_flush_drive(&setup,2));
    pthread_t w[2],r[READERS];
    for (unsigned i=0;i<READERS;i++) assert(!pthread_create(&r[i],0,reader,(void *)(uintptr_t)i));
    for (unsigned i=0;i<2;i++) assert(!pthread_create(&w[i],0,writer,(void *)(uintptr_t)(i+1)));
    for (unsigned i=0;i<2;i++) assert(!pthread_join(w[i],0));
    atomic_store(&writers_done,true);
    for (unsigned i=0;i<READERS;i++) assert(!pthread_join(r[i],0));
    uint32_t restarts=space.lookup_restarts, guarded=space.lookup_guarded;
    uint32_t orphans=volume.lfn_orphans, invalid=volume.lfn_invalid, checksums=volume.lfn_bad_checksum;
    OK("final flush",vfs_flush_drive(&setup,2));
    vfs_table_destroy(&setup);
    assert(!vfs_detach(&space,2)); vfs_destroy(&space); cache_destroy(&cache);
    FILE *out=fopen(argv[3],"wb"); assert(out && fwrite(disk,1,sizeof(disk),out)==sizeof(disk) && !fclose(out));
    assert(!fs_host_contig_live && !blk_request_pool_host_cleanup());
    unsigned bad=atomic_load(&eilseq)+atomic_load(&alias_seen)+atomic_load(&stranger)+atomic_load(&stable_missing)+atomic_load(&other_error);
    printf("%s fx-fatrace %s: rounds=%u reads=%u listings=%u eilseq=%u alias=%u stranger=%u stable_missing=%u other_errors=%u "
           "lookup_restarts=%u guarded=%u lfn_orphans=%u lfn_invalid=%u lfn_bad_checksum=%u\n",
           bad ? "FAIL" : "PASS",argv[1],rounds,atomic_load(&reads_done),atomic_load(&listings),atomic_load(&eilseq),
           atomic_load(&alias_seen),atomic_load(&stranger),atomic_load(&stable_missing),atomic_load(&other_error),
           restarts,guarded,orphans,invalid,checksums);
    return bad ? 1 : 0;
}
