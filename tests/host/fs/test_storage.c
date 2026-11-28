/* Production mount/log/probe integration with real mkfs fixtures and a
 * synthesized MBR (no full disk image copy). SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/storage.h>
#include <ciuki/bootlog.h>
#include <ciuki/blackbox.h>
#pragma weak blackbox_capture
#pragma weak blackbox_bind
#pragma weak blackbox_reset
#pragma weak blackbox_checkpoint
#include <ciuki/kernel.h>
#include <ciuki/probe.h>
#include "fake.h"
#include "scan.h"
#include <stdio.h>
#include <errno.h>
#include <time.h>
#include "../storage_ledger_fixture.h"
#include "../bootlog_paths.h" /* fx-folderids */

static unsigned checks, records, max_record;
static unsigned fixture_present, fixture_absent;
static unsigned fat_read_not_run, fat_read_terminal_not_run;
static bool cut_probe_after_arm;
static bool exercise_cut_log, cut_log_armed;
static unsigned cut_log_turns;
static uint64_t cut_log_calls, cut_log_writes;
static const char *stray_probe, *stray_record;
static unsigned stray_drive = 2;
static uint64_t writes_before_probe, writes_during, sweep_writes;
extern uint64_t storage_sweep_writes(const struct storage_volume *);
extern int storage_boot_cfg(struct storage *, const char *);
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"STORAGE line %d: %s\n",__LINE__,#x); exit(1); } } while (0)
#define OK(x) CHECK((x)==0)
struct ciuki_boot_info g_boot;
static struct vfs_table table;
static struct fake media[3];
struct disk { struct blkdev dev; struct fake *media; };
static struct disk disks[3];
static unsigned readonly_reports;
static char readonly_record[256];
static char log_repair_record[256];
static char writeback_record[256];
static char fault_record[256]; /* fx-dosclose round 2: the last "[storage] write fault " record */
static char writeback_progress_record[512];
static char shutdown_record[256];
static char busy_record[256];
static char power_log[4096]; /* fx-reboot-busy: every "[power] " record (test_power_end.c) */
static char update_space_record[256]; /* fx-sshdisk: the last "[update] space " record (test_update_apply.c) */
void klog(const char *fmt, ...) {
    char line[512]; va_list ap; va_start(ap,fmt); vsnprintf(line,sizeof(line),fmt,ap); va_end(ap);
    if (!strncmp(line,"[power] ",8) && strlen(power_log)+strlen(line)+2<sizeof(power_log)) { strcat(power_log,line); strcat(power_log,"\n"); }
    if (!strncmp(line,"[update] space ",15)) snprintf(update_space_record,sizeof(update_space_record),"%s",line);
    if (!strncmp(line,"[storage] shutdown ",19)) memcpy(shutdown_record,line,sizeof(shutdown_record));
    if (!strncmp(line,"[storage] shutdown busy ",24)) memcpy(busy_record,line,sizeof(busy_record));
    if (!strncmp(line,"[storage] readonly ",19)) { readonly_reports++; memcpy(readonly_record,line,sizeof(readonly_record)); }
    if (!strncmp(line,"[storage] log_repair ",21)) memcpy(log_repair_record,line,sizeof(log_repair_record));
    if (strstr(line,"failure stage=writeback")) memcpy(writeback_record,line,sizeof(writeback_record));
    if (!strncmp(line,"[storage] write fault ",22)) snprintf(fault_record,sizeof(fault_record),"%s",line);
    if (!strncmp(line,"[storage] writeback ",20)) memcpy(writeback_progress_record,line,sizeof(line));
    if (blackbox_capture) { blackbox_capture(line,strlen(line));blackbox_capture("\n",1); }
    bootlog_capture(line,strlen(line)); bootlog_capture("\n",1);
}
void rec_emit(const char *probe, const char *event, const char *fmt, ...) {
    char line[1024]; va_list ap; va_start(ap,fmt);
    int n=fmt ? vsnprintf(line,sizeof(line),fmt,ap) : 0; va_end(ap);
    unsigned length=51u+(unsigned)strlen(probe)+(unsigned)strlen(event)+(unsigned)n;
    if (length>max_record) max_record=length;
    if (length>240) fprintf(stderr,"oversized: %s %s %s (%u)\n",probe,event,line,length);
    CHECK(n>=0 && length<=240); records++;
    if (stray_probe && !strcmp(probe,stray_probe) && fmt && strstr(line,stray_record)) {
        /* An actual counted block write during the production read probe.
         * Rewrite the same sector: the fixture content remains unchanged. */
        stray_probe=0;
        struct storage_volume *v=storage_volume(storage_get(),stray_drive);
        uint8_t sector[512]; CHECK(v);
        OK(v->io.read(&v->io,0,1,sector));
        OK(v->io.write(&v->io,0,1,sector)); OK(v->io.flush(&v->io));
    }
    if (fmt && strstr(line,"case=write_accounting drive=C ")) {
        unsigned long long before, during, total, cursor;
        CHECK(sscanf(line,"case=write_accounting drive=C writes_before_probe=%llu writes_during=%llu volume_writes=%llu sweep_writes=%llu",
                     &before,&during,&total,&cursor)==4);
        writes_before_probe=before; writes_during=during; sweep_writes=cursor;
        CHECK(total==before+during && cursor<=total);
    }
    if (!strcmp(probe,"mount-crash") && !strcmp(event,"ARM") && cut_probe_after_arm) {
        media[0].cut_at=media[0].events+4;
    }
    if (exercise_cut_log && !strcmp(probe,"mount-crash") && fmt &&
        (!strcmp(event,"ARM") || !strncmp(line,"case=cut ",9))) {
        struct bootlog_stats log;
        bootlog_snapshot(&log);CHECK(log.active);
        if (!strcmp(event,"ARM")) {
            CHECK(!cut_log_armed);cut_log_armed=true;
            cut_log_calls=log.storage_calls;cut_log_writes=log.writes;
        }
        CHECK(cut_log_armed);
        bootlog_capture_ring(line,(size_t)n);
        /* Schedule the real worker at ARM and after every traced request,
         * including failed writes/flushes. It must perform no logger I/O. */
        CHECK(!bootlog_due(fs_now_ms()));
        CHECK(bootlog_drain()==-FS_EBUSY);
        bootlog_snapshot(&log);
        CHECK(log.storage_calls==cut_log_calls && log.writes==cut_log_writes);
        CHECK(log.ring_queued && !log.dropped_protected);
        cut_log_turns++;
    }
    if (!strcmp(probe,"fat-read") && !strcmp(event,"DATA") && !strncmp(line,"case=fixture ",13)) {
        unsigned disk; char status[16];
        CHECK(sscanf(line,"case=fixture disk=%u status=%15s",&disk,status)==2 && disk>0 && disk<STORAGE_DISKS);
        CHECK(!strcmp(status,"present") || !strcmp(status,"absent"));
        unsigned *mask=!strcmp(status,"present") ? &fixture_present : &fixture_absent;
        CHECK(!((fixture_present|fixture_absent)&(1u<<disk))); *mask|=1u<<disk;
    }
    if (!strcmp(probe,"fat-read") && !strcmp(event,"ERROR")) {
        CHECK(strstr(line,"status=not_run reason=fixtures_absent")); fat_read_not_run++;
    }
    if (!strcmp(probe,"fat-read") && !strcmp(event,"END") && strstr(line,"status=NOT_RUN"))
        fat_read_terminal_not_run++;
}
static int disk_read(struct blkdev *dev, uint64_t lba, uint32_t n, void *buf) {
    struct disk *d=dev->ctx; int e=blkdev_range(dev,lba,n); if(e) return e;
    uint8_t *b=buf;
    for(unsigned i=0;i<n;i++,b+=512,lba++) {
        if(lba>=2048) { e=d->media->dev.read(&d->media->dev,lba-2048,1,b); if(e) return e; }
        else {
            memset(b,0,512);
            if(!lba) { b[446]=0x80; b[450]=d==&disks[0] ? 0x0c : d==&disks[1] ? 1 : 6;
                fs_wr32(b+454,2048); fs_wr32(b+458,(uint32_t)d->media->dev.capacity); fs_wr16(b+510,0xaa55); }
        }
    }
    return 0;
}
static int disk_write(struct blkdev *dev,uint64_t lba,uint32_t n,const void *buf) {
    struct disk *d=dev->ctx; CHECK(lba>=2048); return d->media->dev.write(&d->media->dev,lba-2048,n,buf);
}
static int disk_flush(struct blkdev *dev) { struct disk *d=dev->ctx; return d->media->dev.flush(&d->media->dev); }
static void disk_init(unsigned i) {
    disks[i]=(struct disk){.media=&media[i]};
    disks[i].dev=(struct blkdev){.read=disk_read,.write=disk_write,.flush=disk_flush,.capacity=media[i].dev.capacity+2048,
        .sector_size=512,.write_cache_state=BLKDEV_CACHE_ENABLED,.ctx=&disks[i]};
}
static struct storage *start(void) {
    struct storage *s=storage_get(); disk_init(0); OK(storage_setup(s,0)); OK(storage_add_disk(s,0,&disks[0].dev));
    host_mount_snapshot(s);
    OK(vfs_table_init(&s->vfs,&table,2)); return s;
}
/* Two disks, each with two primaries and one EBR logical drive. Sector
 * views reuse the read-only formatted fixture without copying an image. */
static int ordered_read(struct blkdev *dev,uint64_t lba,uint32_t count,void *data)
{
    uint64_t n=media[0].dev.capacity;
    const uint64_t starts[]={2048,n+4096,2*n+8192};uint8_t *b=data;
    for(unsigned j=0;j<count;j++,lba++,b+=512) {
        if(!lba || lba==2*n+6144) {
            memset(b,0,512);fs_wr16(b+510,0xaa55);
            if(!lba) {
                b[446]=0x80;
                for(unsigned i=0;i<3;i++) {
                    uint8_t *p=b+446+i*16;p[4]=i==2?0x0f:(!i && dev->ctx)?7:0x0c;
                    fs_wr32(p+8,(uint32_t)(i==2?2*n+6144:starts[i]));
                    fs_wr32(p+12,(uint32_t)(n+(i==2?2048:0)));
                }
            } else {b[450]=0x0c;fs_wr32(b+454,2048);fs_wr32(b+458,(uint32_t)n);}
            continue;
        }
        bool found=false;
        for(unsigned i=0;i<3;i++)if(lba>=starts[i] && lba-starts[i]<n) {
            int e=media[0].dev.read(&media[0].dev,lba-starts[i],1,b);if(e)return e;found=true;break;
        }
        if(!found)return -FS_EIO;
    }
    (void)dev;return 0;
}
static void drive_order_tests(void)
{
    const unsigned disks_expected[]={0,1,0,1,0,1},parts_expected[]={1,1,3,3,2,2};
    unsigned writes=media[0].writes,flushes=media[0].flushes;
    for(unsigned boot=0;boot<4;boot++) {
        struct storage *s=storage_get();OK(storage_setup(s,0));
        struct blkdev dev[2];struct blkdev *devices[STORAGE_DISKS]={0};
        for(unsigned d=0;d<2;d++) {
            dev[d]=(struct blkdev){.read=ordered_read,.capacity=3*media[0].dev.capacity+8192,.sector_size=512,.ctx=boot==3 && d?(void *)1:0};devices[d]=&dev[d];
        }
        unsigned first=boot==2?4:2;
        if(boot==2){s->setup_mode=true;s->next_drive=4;}
        OK(storage_add_disks(s,devices));
        unsigned count=boot==3?5:6;
        for(unsigned i=0;i<count;i++) {
            struct storage_volume *v=storage_volume(s,first+i);
            unsigned part=boot==3 && i==1?2:parts_expected[i];
            CHECK(v && !v->error && v->fat.mounted && v->fat.readonly && v->disk==disks_expected[i] && v->partition==part);
            CHECK(s->vfs.volumes[first+i]==&v->fat);
        }
        CHECK(!s->disk_errors[0] && !s->disk_errors[1] && s->next_drive==first+count);
        CHECK(storage_add_disks(s,devices)==-FS_EINVAL);
        storage_destroy(s);
    }
    CHECK(media[0].writes==writes && media[0].flushes==flushes);
    puts("PASS fx-hlfix fixed-drive order twice across boot: C/D first primaries, E/F logical, G/H remaining primaries; Setup E: onward, non-NTFS 07h skipped, no writes");
}
static void stop(struct storage *s,bool clean) {
    vfs_table_destroy(&table); if(clean) OK(storage_shutdown(s)); storage_destroy(s);
}
static void baseline(void) {
    /* Model the image builder's SYSTEM directory, before mount's LOGS hook. */
    struct storage *s=start(); OK(fat_enable_write(&s->volumes[2].fat)); OK(vfs_mkdir(&table,"C:/SYSTEM",0)); stop(s,true);
    media[0].reads=media[0].writes=media[0].flushes=media[0].events=0; media[0].undo_enabled=true;
}
static void reset(void) { fake_reset(&media[0]); bootlog_reset(); }
static void superfloppy_tests(void) {
    /* The generator's unwrapped FAT12/16 volumes use LBA zero directly. */
    for(unsigned i=1;i<3;i++) {
        struct fake *f=&media[i]; unsigned writes=f->writes, flushes=f->flushes;
        struct storage *s=start(); OK(storage_add_disk(s,i,&f->dev));
        struct storage_volume *v=storage_volume(s,3);
        CHECK(v && !v->error && v->disk==i && !v->partition && !v->part.start);
        CHECK(v->io.capacity==f->dev.capacity && v->fat.type==(i==1 ? 12 : 16));
        CHECK(v->fat.readonly && v->read_gate && v->read_sequence && !v->writes_before_gate);
        CHECK(f->writes==writes && f->flushes==flushes);
        CHECK(storage_add_disk(s,i,&f->dev)==-FS_EINVAL);
        stop(s,true); reset();
        /* C: still requires the boot MBR, even with a valid FAT BPB. */
        OK(storage_setup(s,0)); int e=storage_add_disk(s,0,&f->dev);
        CHECK(e==0 || e==-FS_EINVAL);
        CHECK(!storage_volume(s,2) && !storage_volume(s,3)); storage_destroy(s);
    }
    struct fake *f=&media[1]; f->undo_enabled=true;
    uint8_t bpb[512],bad[512]; OK(fake_raw_read(f,0,bpb));
    for(unsigned fault=0;fault<5;fault++) {
        memcpy(bad,bpb,512);
        if(!fault) memset(bad,0,512);                 /* neither MBR nor BPB */
        if(fault==1) bad[13]=3;                     /* invalid cluster size */
        if(fault==2) { fs_wr16(bad+19,0); fs_wr32(bad+32,(uint32_t)f->dev.capacity+1); }
        if(fault==3) { bad[0]=0; }                 /* invalid jump */
        if(fault==4) fs_wr16(bad+11,1024);           /* unsupported BPB sectors */
        OK(fake_raw_write(f,0,bad));
        struct storage *s=start(); int e=storage_add_disk(s,1,&f->dev);
        struct storage_volume *v=storage_volume(s,3);
        CHECK(e<0 || !v || (v->error && !v->fat.mounted));
        if(!fault) CHECK(e==-FS_EINVAL && !v);
        CHECK(!s->vfs.volumes[3] && !f->writes && !f->flushes);
        stop(s,true); fake_reset(f); reset();
    }
    /* A valid MBR wins over a plausible BPB, including a bad EBR chain. */
    for(unsigned layout=0;layout<3;layout++) {
        memcpy(bad,bpb,512); memset(bad+446,0,64); bad[450]=layout==2 ? 5 : layout==1 ? 0xee : 0x83;
        fs_wr32(bad+454,1); fs_wr32(bad+458,(uint32_t)f->dev.capacity-1);
        OK(fake_raw_write(f,0,bad)); struct storage *s=start();
        CHECK(storage_add_disk(s,1,&f->dev)==(layout==2 ? -FS_EINVAL : layout==1 ? -FS_EOPNOTSUPP : 0));
        CHECK(!storage_volume(s,3) && !f->writes && !f->flushes);
        stop(s,true); fake_reset(f); reset();
    }
    /* An issued read error must remain an error, with no fallback retry. */
    f->fail_read=0; unsigned reads=f->reads; struct storage *s=start();
    CHECK(storage_add_disk(s,1,&f->dev)==-FS_EIO && f->reads==reads+1);
    CHECK(!storage_volume(s,3)); stop(s,true); fake_reset(f); reset();
    printf("PASS superfloppy: FAT12/16 whole-disk RO mounts, boot MBR rule, invalid BPB/capacity/blank disk, no I/O retry\n");
}
static void mount_tests(void) {
    struct storage *s=start(); struct storage_volume *v=storage_volume(s,2);
    CHECK(v && v->fat.type==32 && v->fat.readonly && v->read_gate && v->read_sequence && !v->writes && !media[0].writes && !media[0].flushes);
    CHECK(v->fat.ro_reasons==FAT_RO_REQUEST);
    struct fat_entry directory;
    CHECK(vfs_stat(&table,"C:/SYSTEM/LOGS",&directory)==-FS_ENOENT && !media[0].writes);
    uint8_t sector[512]; OK(cache_read(&s->cache,&v->io,0,sector)); unsigned reads=media[0].reads;
    disks[0].dev.quarantined=true;
    CHECK(cache_read(&s->cache,&v->io,0,sector)==-FS_EQUARANTINED && media[0].reads==reads);
    CHECK(storage_enable_write(s,2)==-FS_EIO && !media[0].writes);
    stop(s,false); reset();
    s=start(); v=storage_volume(s,2);
    disks[0].dev.flush=0;
    CHECK(storage_enable_write(s,2)==-FS_EROFS && !media[0].writes && v->fat.readonly);
    disks[0].dev.write_cache_state=BLKDEV_CACHE_DISABLED;
    OK(storage_enable_write(s,2)); CHECK(!v->fat.readonly && v->write_sequence>v->read_sequence);
    OK(vfs_stat(&table,"C:/SYSTEM/LOGS",&directory)); CHECK(directory.attr&FAT_ATTR_DIR);
    CHECK(media[0].writes && !media[0].flushes);
    unsigned directory_writes=media[0].writes;
    OK(storage_enable_write(s,2)); CHECK(media[0].writes==directory_writes);
    uint32_t before=s->writer_ticks; OK(storage_writeback(s,fs_now_ms())); CHECK(s->writer_ticks==before+1);
    stop(s,true); reset();
    s=start(); v=storage_volume(s,2); OK(storage_enable_write(s,2));
    uint32_t age=fs_now_ms(); memset(sector,0x71,512); OK(cache_write(&s->cache,&v->io,2,sector));
    unsigned writes=media[0].writes;
    OK(storage_writeback(s,age+999)); CHECK(media[0].writes==writes);
    OK(storage_writeback(s,age+1001)); CHECK(media[0].writes==writes+1);
    stop(s,true); reset();
    /* Dirty-only opens the gate; divergence and bad BPB preserve zero writes. */
    for(unsigned fault=0;fault<3;fault++) {
        uint8_t bpb[512]; OK(fake_raw_read(&media[0],0,bpb));
        uint32_t reserved=fs_rd16(bpb+14), fat=fs_rd32(bpb+36);
        if(fault==2) { bpb[13]=3; OK(fake_raw_write(&media[0],0,bpb)); }
        else for(unsigned f=0;f<(fault ? 1u : 2u);f++) {
            OK(fake_raw_read(&media[0],reserved+f*fat,sector));
            fs_wr32(sector+4,fs_rd32(sector+4)&~0x08000000u); OK(fake_raw_write(&media[0],reserved+f*fat,sector));
        }
        s=start(); v=storage_volume(s,2);
        CHECK(v && (fault==2 ? v->error!=0 : v->fat.readonly));
        if(fault<2) { CHECK(v->read_gate); OK(storage_enable_write(s,2)); CHECK(v->fat.dirty_recovered && !v->fat.readonly); }
        else CHECK(storage_enable_write(s,2)<0 && !media[0].writes);
        if(fault==1) CHECK(!(v->fat.ro_reasons&FAT_RO_COPIES));
        stop(s,false); reset();
    }
    s=start(); OK(storage_enable_write(s,2)); OK(vfs_rmdir(&table,"C:/SYSTEM/LOGS"));
    int h=vfs_open(&table,"C:/SYSTEM/LOGS",VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0); CHECK(h>=0); OK(vfs_close(&table,h));
    CHECK(storage_enable_write(s,2)==-FS_ENOTDIR);
    CHECK(bootlog_activate(&s->vfs,true,s->sequence)==-FS_ENOTDIR);
    CHECK(bootlog_shutdown()==-FS_ENOTDIR); stop(s,true); reset();
    printf("PASS storage mounts: RO-first, gate/durability, refreshed quarantine/cache hits, dirty/divergent/BPB, writer hook\n");
}
static void patch_entry(struct fake *f, const struct fat_volume *g, unsigned copy, uint32_t cluster, uint32_t value) {
    uint32_t off=cluster*(g->type/8), sec=g->reserved+copy*g->fat_sectors+off/512;
    uint8_t b[512]; OK(fake_raw_read(f,sec,b));
    if(g->type==32) fs_wr32(b+off%512,value); else fs_wr16(b+off%512,(uint16_t)value);
    OK(fake_raw_write(f,sec,b));
}
static struct storage *recovery_start(unsigned i, struct storage_volume **v) {
    struct storage *s=start();
    if(i) { disk_init(i); OK(storage_add_disk(s,1,&disks[i].dev)); }
    *v=storage_volume(s,i ? 3 : 2); CHECK(*v && !(*v)->error); return s;
}
static void dirty_recovery_tests(void) {
    for(unsigned i=0;i<3;i+=2) {
        struct fake *f=&media[i]; f->undo_enabled=true;
        struct storage_volume *v; struct storage *s=recovery_start(i,&v);
        struct fat_volume g=v->fat; unsigned d=v->drive; stop(s,true); reset();
        uint32_t bit=g.type==32 ? 0x08000000u : 0x8000u;
        uint32_t clean=g.type==32 ? 0xafffffffu : 0xffffu; /* reserved upper bits survive */
        for(unsigned fault=0;fault<5;fault++) {
            uint32_t one=fault==4 ? clean&~(bit>>1) : clean&~bit;
            if(fault==3) one&=~(bit>>1);
            for(unsigned copy=0;copy<2;copy++) patch_entry(f,&g,copy,1,fault==2 && copy ? clean : one);
            if(fault==1) for(unsigned copy=0;copy<2;copy++) patch_entry(f,&g,copy,g.next_free,0x0fffffff);
            s=recovery_start(i,&v);
            CHECK(v->fat.readonly && !v->fat.dirty_recovered && !v->writes && !f->flushes && !v->writes_before_gate);
            CHECK(v->read_gate); f->reorder=true;
            OK(storage_enable_write(s,d));
            CHECK(v->fat.dirty_recovered && !v->fat.readonly && !v->fat.ro_reasons && !v->refused);
            CHECK(v->write_sequence>v->read_sequence && !v->writes_before_gate);
            if (fault==1) CHECK(v->fat.repaired_lost==1);
            stop(s,true);
            for(unsigned copy=0;copy<2;copy++) {
                uint8_t b[512]; OK(fake_raw_read(f,g.reserved+copy*g.fat_sectors,b));
                CHECK((g.type==32 ? fs_rd32(b+4) : fs_rd16(b+2))==clean);
                struct scan_result scan=independent_scan(f->fd,copy);
                CHECK(!scan.dirty && !scan.divergent && !scan.lost && !scan.crosslinks && !scan.corrupt);
            }
            f->reorder=false;
            fake_reset(f); reset();
        }
        /* Fail at every issuance/persistence/flush in recovery. Loss of the
         * first copy before its barrier leaves a consistent dirty volume;
         * a cut after its persistence leaves divergence and MUST be refused. */
        for(unsigned cut=1;cut<=6;cut++) {
            for(unsigned copy=0;copy<2;copy++) patch_entry(f,&g,copy,1,clean&~bit);
            s=recovery_start(i,&v); f->reorder=true; f->cut_at=cut;
            CHECK(storage_enable_write(s,d)==-FS_EIO && f->cut && v->fat.readonly && !v->fat.dirty_recovered);
            CHECK(v->fat.ro_reasons&FAT_RO_WRITE_ERROR); stop(s,false); fake_power_loss(f);
            s=recovery_start(i,&v);
            CHECK(v->read_gate); OK(storage_enable_write(s,d));
            CHECK(!v->fat.readonly && v->fat.dirty_recovered);
            stop(s,true); f->reorder=false; fake_reset(f); reset();
        }
        printf("PASS FAT%u dirty recovery: RO-first/gate, complete scan, lost/flag recovery, reserved bits, six repeated recovery cuts\n",g.type);
    }
}
static bool log_no_cancel(void *arg) { (void)arg; return false; }
static void log_storage_turn(void *arg) { (void)arg; OK(bootlog_drain()); }
static void reserved_log_io(void) {
    struct storage *s=start(); OK(storage_enable_write(s,2));
    OK(bootlog_activate(&s->vfs,true,s->sequence));
    int h=vfs_open(&table,BOOTLOG_PATH,VFS_READ,VFS_DENY_NONE,0); CHECK(h>=0);
    struct vfs_node *node=table.handles[h]->node;
    struct fat_volume *v=node->volume;
    CHECK(node->log_capacity==BOOTLOG_LIMIT);
    uint32_t first=node->entry.first, free_before=v->free_clusters;
    uint32_t dir_sector=v->data_sector+(node->entry.parent-2)*v->spc+(node->entry.index/16)%v->spc;
    unsigned events=media[0].events, writes=media[0].writes;
    bootlog_capture("reserved log data\n",18); OK(bootlog_drain());
    CHECK(media[0].writes-writes==4096u/512);
    CHECK(v->free_clusters==free_before && node->entry.first==first && node->entry.size==18);
    for(unsigned i=events;i<media[0].events;i++) if(media[0].trace[i].kind=='W') {
        CHECK(media[0].trace[i].lba>=v->data_sector);
        CHECK(media[0].trace[i].lba!=dir_sector);
    }
    unsigned calls=media[0].writes;
    OK(bootlog_drain()); CHECK(media[0].writes==calls);
    OK(vfs_close(&table,h)); OK(bootlog_shutdown()); stop(s,true);
    for(unsigned i=0;i<2;i++) {
        struct scan_result scan=independent_scan(media[0].fd,i);
        CHECK(!scan.dirty && !scan.divergent && !scan.lost && !scan.crosslinks && !scan.corrupt);
    }
    reset();
    puts("PASS reserved log: exactly 64 data sectors/drain, zero FAT/directory writes, stable chain/free space, rate limit, clean final scans");
}
static void log_writer_wakeup(void) {
    struct storage *s=start(); OK(storage_enable_write(s,2));
    storage_boot_services_start(s,true,false);
    struct bootlog_stats before,after; bootlog_snapshot(&before); CHECK(before.active);
    CHECK(!__atomic_load_n(&s->cache.writer_requested,__ATOMIC_ACQUIRE));
    bootlog_capture("fullscreen checkpoint\n",22);
    CHECK(!__atomic_load_n(&s->cache.writer_requested,__ATOMIC_ACQUIRE));
    CHECK(bootlog_try_sync()==-FS_EAGAIN);
    CHECK(__atomic_load_n(&s->cache.writer_requested,__ATOMIC_ACQUIRE));
    cache_writer_wait(&s->cache,0);
    CHECK(!__atomic_load_n(&s->cache.writer_requested,__ATOMIC_ACQUIRE));
    OK(bootlog_drain()); bootlog_snapshot(&after);
    CHECK(after.active && after.writes>before.writes && after.storage_calls>before.storage_calls);
    OK(bootlog_shutdown());
    stop(s,true); reset();
    puts("PASS fx-war2b: production boot-services binds the active FAT logger to its cache writer; explicit watermark wakes and drains, ordinary capture stays batched");
}
static void log_tests(void) {
    struct storage *s=start(); struct bootlog_stats st;
    bootlog_capture("activation before mount\n",24); bootlog_snapshot(&st); CHECK(!st.writes && !st.storage_calls && st.queued==24);
    CHECK(bootlog_activate(&s->vfs,false,0)==-FS_EROFS); CHECK(!media[0].writes);
    OK(storage_enable_write(s,2)); OK(bootlog_activate(&s->vfs,true,s->sequence));
    CHECK(BOOTLOG_LIMIT*3<=BOOTLOG_BUDGET && BOOTLOG_PROTECTED==131072 && !strcmp(BOOTLOG_PATH,"C:/SYSTEM/LOGS/BOOT.LOG"));
    char text[4096]; memset(text,'a',sizeof(text));
    bootlog_capture_ring(text,sizeof(text));
    OK(bootlog_sync(log_no_cancel,log_storage_turn,NULL));
    OK(bootlog_sync(log_no_cancel,log_storage_turn,NULL));
    bootlog_capture("later boot\n",11); OK(bootlog_sync(log_no_cancel,log_storage_turn,NULL));
    bootlog_snapshot(&st); CHECK(st.active && st.size==BOOTLOG_PROTECTED+sizeof(text) && st.boot_size==35 && !st.rotations && st.first_write_sequence>st.qualification_sequence);
    int h=vfs_open(&table,BOOTLOG_PATH,VFS_READ,VFS_DENY_NONE,0); CHECK(h>=0);
    char prefix[64]; size_t got; uint64_t at;
    OK(vfs_read(&table,h,prefix,sizeof(prefix),&got)); CHECK(got==sizeof(prefix));
    CHECK(!memcmp(prefix,"activation before mount\nlater boot\n",35));
    for(unsigned i=35;i<sizeof(prefix);i++) CHECK(!prefix[i]);
    OK(vfs_seek(&table,h,BOOTLOG_PROTECTED,VFS_SEEK_SET,&at));
    OK(vfs_read(&table,h,prefix,sizeof(prefix),&got)); CHECK(got==sizeof(prefix));
    for(unsigned i=0;i<got;i++) CHECK(prefix[i]=='a');
    OK(vfs_close(&table,h));
    OK(bootlog_shutdown()); uint8_t digest[32],again[32]; uint32_t size,size2;
    OK(storage_file_digest(&table,BOOTLOG_PATH,digest,&size)); CHECK(size<=BOOTLOG_LIMIT && size);
    stop(s,true); bootlog_reset();
    unsigned writes=media[0].writes; s=start(); OK(storage_file_digest(&table,BOOTLOG_PATH,again,&size2));
    CHECK(size==size2 && !memcmp(digest,again,32) && writes==media[0].writes);
    bootlog_capture("next boot\n",10); OK(storage_enable_write(s,2)); OK(bootlog_activate(&s->vfs,true,s->sequence));
    OK(bootlog_shutdown()); struct fat_entry stat; OK(vfs_stat(&table,BOOTLOG_PATH,&stat)); CHECK(stat.size==10);
    stop(s,true); reset();
    /* Bounded RAM capture and unavailable path never call a filesystem. */
    for(unsigned i=0;i<BOOTLOG_PROTECTED/sizeof(text);i++) bootlog_capture(text,sizeof(text));
    for(unsigned i=0;i<BOOTLOG_RAM/sizeof(text)+3;i++) bootlog_capture_ring(text,sizeof(text));
    bootlog_snapshot(&st); CHECK(st.boot_queued==BOOTLOG_PROTECTED && st.ring_queued==BOOTLOG_RAM && st.queued==BOOTLOG_PROTECTED+BOOTLOG_RAM && st.dropped==3*sizeof(text) && !st.storage_calls);
    OK(bootlog_shutdown()); bootlog_reset();
    printf("PASS boot log: SYSTEM/LOGS after gate, protected prefix/backfill/zero padding, runtime ring, bounded RAM, durable reopen/fresh qualified boot\n");
}
/* fx-dosclose round 2 (Windows 98 model, docs/design/fat-metadata-write-
 * behind.md "Write faults after round 2"): a sector that never takes a write
 * records the hard error in FAT[1] (Resource Kit ch. 10, wrkc10_1.htm: the
 * error flag runs ScanDisk with a surface scan at the next start), is retried,
 * then abandoned; the volume stays writable and its clean shutdown keeps the
 * hard-error bit for the next start. */
static void failure_survives(void) {
    struct storage *s=start(); struct storage_volume *v=storage_volume(s,2); OK(storage_enable_write(s,2));
    uint8_t buf[512]={0}; OK(cache_write(&s->cache,&v->io,2,buf));
    media[0].fail_write=2; fault_record[0]=0;
    CHECK(storage_writeback(s,fs_now_ms()+5001)==-FS_EIO);
    CHECK(!v->fat.readonly && !(v->fat.ro_reasons&FAT_RO_WRITE_ERROR) && !cache_error(&s->cache,&v->io));
    CHECK(strstr(fault_record,"drive=C ") && strstr(fault_record," faults=1 lost=0 hard_error=recorded scope=sector fallback=retry"));
    OK(fake_raw_read(&media[0],v->fat.reserved,buf)); CHECK(!(fs_rd32(buf+4)&0x0c000000));   /* in use, hard error */
    for (unsigned i=2;i<=4;i++) (void)storage_writeback(s,fs_now_ms()+5001u*i);
    struct cache_fault_state st; OK(cache_fault_state(&s->cache,&v->io,&st));
    if (!(st.marked && st.lost==1 && st.faults==CACHE_WRITE_ATTEMPTS && !st.retrying))
        fprintf(stderr,"fx-dosclose round 2: fault state marked=%u lost=%u faults=%u retrying=%u (%s)\n",st.marked,st.lost,st.faults,st.retrying,fault_record);
    CHECK(st.marked && st.lost==1 && st.faults==CACHE_WRITE_ATTEMPTS && !st.retrying);
    CHECK(strstr(fault_record," lost=1 ") && strstr(fault_record,"fallback=lost"));
    OK(vfs_mkdir(&table,"C:/AFTER",0)); OK(vfs_rmdir(&table,"C:/AFTER"));
    vfs_table_destroy(&table); int e=storage_shutdown(s);
    if (e) fprintf(stderr,"fx-dosclose round 2: storage_shutdown after the abandoned sector: %d\n",e);
    CHECK(!e && !v->fat.mounted);
    OK(fake_raw_read(&media[0],v->fat.reserved,buf)); CHECK((fs_rd32(buf+4)&0x0c000000)==0x08000000);   /* clean, hard error kept */
    storage_destroy(s); reset();
    puts("PASS fx-dosclose round 2 delayed write fault: FAT[1] hard error before the retry, volume writable, sector abandoned after 3 attempts, clean shutdown keeps the hard-error bit");
}
static void failure_tests(void) {
    failure_survives();
    /* No durable record possible (a flush that never succeeds): the error
     * stays sticky and the volume is revoked, as before round 2. */
    for(unsigned fault=1;fault<2;fault++) {
        struct storage *s=start(); struct storage_volume *v=storage_volume(s,2); OK(storage_enable_write(s,2));
        uint8_t buf[512]={0}; OK(cache_write(&s->cache,&v->io,2,buf));
        if(fault) media[0].fail_flush=true; else media[0].fail_write=2;
        CHECK(storage_writeback(s,fs_now_ms()+5001)==-FS_EIO);
        CHECK(v->fat.readonly && v->fat.ro_reasons&FAT_RO_WRITE_ERROR);
        vfs_table_destroy(&table); CHECK(storage_shutdown(s)==-FS_EIO && v->fat.mounted);
        OK(fake_raw_read(&media[0],v->fat.reserved,buf)); CHECK(!(fs_rd32(buf+4)&0x08000000));
        storage_destroy(s); reset();
    }
    struct storage *s=start(); OK(storage_enable_write(s,2)); OK(bootlog_activate(&s->vfs,true,s->sequence));
    bootlog_capture("failure\n",8); media[0].fail_flush=true; CHECK(bootlog_drain()==-FS_EIO);
    struct bootlog_stats st; bootlog_snapshot(&st); CHECK(!st.active && st.error==-FS_EIO);
    uint64_t calls=st.storage_calls; CHECK(bootlog_drain()==-FS_EIO); bootlog_snapshot(&st); CHECK(st.storage_calls==calls);
    CHECK(bootlog_shutdown()==-FS_EIO); stop(s,false); reset();
    CHECK(readonly_reports>0);
    printf("PASS delayed write/flush errors: sticky caller result, RO revocation, no clean unmount; logger no recursion\n");
}
static void writeback_isolation(void) {
    for (unsigned fault=0;fault<2;fault++) {
        struct storage *s=start();disk_init(2);
        media[2].undo_enabled=true;
        OK(storage_add_disk(s,2,&disks[2].dev));
        struct storage_volume *bad=storage_volume(s,3),*boot=storage_volume(s,2);
        CHECK(bad && bad->fat.type==16 && boot->fat.readonly);
        OK(storage_enable_write(s,3));
        uint8_t data[512]={0};OK(cache_write(&s->cache,&bad->io,2,data));
        if (fault) media[2].fail_flush=true; else media[2].fail_write=2;
        writeback_record[0]=0; fault_record[0]=0;
        CHECK(storage_writeback(s,fs_now_ms()+5001)==-FS_EIO);
        if (fault) {
            CHECK(bad->fat.readonly && !s->writer_error);
            CHECK(strstr(writeback_record,"drive=D disk=2 result=-5 scope=volume fallback=readonly"));
            CHECK(cache_error(&s->cache,&bad->io)==-FS_EIO);
        } else {
            /* fx-dosclose round 2: a bad sector is recorded in FAT[1] and
             * retried; the removable volume stays writable. */
            CHECK(!bad->fat.readonly && !s->writer_error && !writeback_record[0]);
            CHECK(strstr(fault_record,"drive=D disk=2 faults=1 lost=0 hard_error=recorded scope=sector fallback=retry"));
            CHECK(!cache_error(&s->cache,&bad->io));
        }
        OK(storage_enable_write(s,2));
        CHECK(!boot->fat.readonly && !cache_error(&s->cache,&boot->io));
        OK(vfs_mkdir(&table,"C:/HEALTHY",0));
        OK(vfs_rmdir(&table,"C:/HEALTHY"));
        /* All-volume shutdown still reports the failed disk and never
         * declares its dirty volume clean. */
        vfs_table_destroy(&table);CHECK(storage_shutdown(s)==-FS_EIO && bad->fat.mounted);
        storage_destroy(s);fake_reset(&media[2]);reset();
    }
    puts("PASS f0-40 storage isolation: removable write/flush failure stays per-device, names drive/stage, healthy boot volume remains writable, global shutdown retains error");
}
int probe_fat_read(void);
int probe_fat_write(void);
int probe_cache(void);
int probe_bootlog(void);
int probe_mount_crash(void);
static void mount_probe_tests(void) {
    /* A dirty FAT16 fixture on a nonboot slot recovers after the read gate. */
    struct fake *f=&media[2]; f->undo_enabled=true;
    uint8_t bpb[512],sector[512]; OK(fake_raw_read(f,0,bpb));
    uint32_t reserved=fs_rd16(bpb+14), fat=fs_rd16(bpb+22);
    for(unsigned layout=0;layout<2;layout++) {
        for(unsigned i=0;i<2;i++) {
            OK(fake_raw_read(f,reserved+i*fat,sector)); fs_wr16(sector+2,fs_rd16(sector+2)&~0x8000u);
            OK(fake_raw_write(f,reserved+i*fat,sector));
        }
        struct storage *s=start(); disk_init(2);
        OK(storage_add_disk(s,1,layout ? &f->dev : &disks[2].dev));
        CHECK(s->volumes[3].read_gate && s->volumes[3].fat.ro_reasons&FAT_RO_DIRTY);
        host_mount_snapshot(s);
        OK(probe_mount_crash()); CHECK(f->writes && !media[0].writes && s->volumes[3].fat.dirty_recovered);
        stop(s,true); fake_reset(f); reset();
    }
    fake_reset(f);
    /* Both the complete workload (cut missed) and failed I/O must release
     * exclusion. Production logger + real FAT, with a worker turn at ARM
     * and each cut record; no stub of pause/due/drain is involved. */
    for (unsigned fail=0;fail<2;fail++) {
        struct storage *s=start();OK(storage_enable_write(s,2));
        int h=vfs_open(&table,"C:/F109CUT.ARM",VFS_WRITE|VFS_CREATE|VFS_EXCLUSIVE,0,0);
        CHECK(h>=0);OK(vfs_close(&table,h));stop(s,true);
        s=start();OK(storage_enable_write(s,2));
        OK(bootlog_activate(&s->vfs,true,s->sequence));
        exercise_cut_log=true;cut_log_armed=false;cut_log_turns=0;
        cut_probe_after_arm=!!fail;
        CHECK(probe_mount_crash()!=0 && media[0].cut==!!fail);
        exercise_cut_log=cut_probe_after_arm=false;
        /* With cached metadata the first transport can be one DATA batch:
         * a cut inside it emits ARM and one failed request record. */
        CHECK(cut_log_armed && cut_log_turns>=2 && (fail || cut_log_turns>2));
        OK(bootlog_pause_drain(100));bootlog_resume_drain(); /* resumed on return */
        if (!fail) {
            CHECK(bootlog_try_sync()==-FS_EAGAIN && bootlog_due(fs_now_ms()));
            OK(bootlog_drain());struct bootlog_stats log;bootlog_snapshot(&log);
            CHECK(log.writes>cut_log_writes && !log.dropped_protected);
            OK(bootlog_shutdown());
            stop(s,true);
        } else {
            CHECK(bootlog_shutdown()==-FS_EIO);stop(s,false);fake_power_loss(&media[0]);
        }
        reset();
    }
    puts("PASS mount-crash log exclusion: zero log writes/storage calls from ARM through every cut, protected capture, resume after completed/failed workload");
    /* Driver failure stands in for termination at an issued sector, followed
     * by loss of all caches. Actual QEMU process termination remains T3. */
    struct storage *s=start(); OK(storage_enable_write(s,2));
    int h=vfs_open(&table,"C:/F109CUT.ARM",VFS_WRITE|VFS_CREATE|VFS_EXCLUSIVE,0,0); CHECK(h>=0); OK(vfs_close(&table,h));
    stop(s,true);
    s=start(); cut_probe_after_arm=true;
    CHECK(probe_mount_crash()!=0 && media[0].cut);
    cut_probe_after_arm=false;
    stop(s,false); fake_power_loss(&media[0]);
    for(unsigned i=0;i<2;i++) { struct scan_result scan=independent_scan(media[0].fd,i); CHECK(!scan.crosslinks && !scan.corrupt); }
    unsigned writes=media[0].writes;
    s=start(); OK(probe_mount_crash()); CHECK(media[0].writes>writes && s->volumes[2].fat.dirty_recovered);
    stop(s,true); reset();
    printf("PASS mount-crash probe: dirty fixture recovery, ARM/write cut trace, cache-loss reboot recovery, independent copies crosslinks=0\n");
}
static void cfg_tests(void) {
    extern int storage_boot_cfg(struct storage *, const char *);
    struct storage *s=start(); OK(storage_enable_write(s,2));
    const char original[]="safe=0 serial=1\nmode=0x0118\nprobe=f0:sweep run=12345678\n";
    int h=vfs_open(&table,"C:/SYSTEM/BOOT.CFG",VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0); CHECK(h>=0);
    size_t done; OK(vfs_write(&table,h,original,sizeof(original)-1,&done)); CHECK(done==sizeof(original)-1);
    OK(vfs_close(&table,h)); vfs_table_destroy(&table); OK(storage_shutdown(s));
    const char request[]="f1:sweep run=12345678 step=10 state=00001009";
    OK(storage_boot_cfg(s,request)); CHECK(s->stopped && !s->volumes[2].fat.mounted);
    storage_destroy(s); s=start();
    char bytes[128]={0};
    h=vfs_open(&table,"C:/SYSTEM/BOOT.CFG",VFS_READ,VFS_DENY_NONE,0); CHECK(h>=0);
    OK(vfs_read(&table,h,bytes,127,&done)); OK(vfs_close(&table,h));
    CHECK(strstr(bytes,request) && strstr(bytes,"safe=0 serial=1\nmode=0x0118\n"));
    CHECK(s->volumes[2].fat.readonly);
    unsigned flushes=media[0].flushes;
    /* fx-chainwalk round 3: the read-only gate's remount keeps the identity
     * epochs, so it keeps the chain stamps too (no generation is reissued). */
    uint64_t stamp=s->volumes[2].fat.chain_stamp; CHECK(stamp);
    OK(storage_boot_cfg(s,NULL)); CHECK(media[0].flushes>flushes && s->volumes[2].fat.readonly);
    CHECK(s->volumes[2].fat.chain_stamp>=stamp);
    memset(bytes,0,sizeof(bytes)); h=vfs_open(&table,"C:/SYSTEM/BOOT.CFG",VFS_READ,VFS_DENY_NONE,0); CHECK(h>=0);
    OK(vfs_read(&table,h,bytes,127,&done)); OK(vfs_close(&table,h));
    CHECK(!strstr(bytes,"probe=") && strstr(bytes,"mode=0x0118"));
    unsigned writes=media[0].writes; disks[0].dev.quarantined=true;
    CHECK(storage_boot_cfg(s,request)==-FS_EROFS); CHECK(media[0].writes==writes);
    disks[0].dev.quarantined=false; stop(s,true); reset();
    printf("PASS BOOT.CFG: durable cursor round trip after shutdown, preserve options, remove selector, closed/read-only gate\n");
}
static void sweep_write_tests(void) {
    struct storage *s=start(); OK(storage_enable_write(s,2));
    int h=vfs_open(&table,"C:/SYSTEM/BOOT.CFG",VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0); CHECK(h>=0);
    const char cfg[]="safe=0 serial=1\n"; size_t done;
    OK(vfs_write(&table,h,cfg,sizeof(cfg)-1,&done)); OK(vfs_close(&table,h)); stop(s,true);
    const char request[]="f1:sweep run=12345678 step=10 state=00001009";
    for (unsigned fixtures=0;fixtures<2;fixtures++) for (unsigned stray=0;stray<2;stray++) {
        s=start(); CHECK(!storage_sweep_writes(&s->volumes[2]));
        if (fixtures) OK(storage_add_disk(s,1,&media[1].dev));
        host_mount_snapshot(s);
        OK(storage_boot_cfg(s,request));
        uint64_t cursor=s->volumes[2].writes; CHECK(cursor && cursor==storage_sweep_writes(&s->volumes[2]));
        CHECK(s->volumes[2].fat.readonly);
        fixture_present=fixture_absent=fat_read_not_run=fat_read_terminal_not_run=0;
        stray_probe=stray ? "fat-read" : 0; stray_record="case=fixture";
        stray_drive=fixtures ? 3 : 2;
        CHECK(probe_fat_read()==(stray ? 1 : 0)); CHECK(!stray_probe);
        CHECK(writes_before_probe==cursor && writes_during==(!fixtures && stray) && sweep_writes==cursor);
        CHECK(fat_read_terminal_not_run==(!fixtures && !stray));
        if (!stray) CHECK(s->volumes[2].writes==cursor);
        stop(s,true);
    }
    /* Capture/read activity before qualification must not hide a stray. */
    s=start(); OK(storage_boot_cfg(s,request)); vfs_table_destroy(&table);
    stray_probe="bootlog"; stray_record="case=capture"; stray_drive=2;
    CHECK(probe_bootlog()==1 && !stray_probe);
    CHECK(writes_during==1); OK(storage_shutdown(s)); storage_destroy(s); bootlog_reset();
    /* The log's first write remains after qualification despite a cursor. */
    s=start(); OK(storage_boot_cfg(s,request)); vfs_table_destroy(&table);
    OK(probe_bootlog()); storage_destroy(s); bootlog_reset();
    for (unsigned stray=0;stray<3;stray++) {
        s=start(); OK(storage_boot_cfg(s,request));
        uint64_t cursor=s->volumes[2].writes;
        if (stray==2) {
            /* A non-cursor write BEFORE the read baseline must also fail
             * bootlog's zero non-cursor prequalification requirement. */
            uint8_t sector[512]; struct storage_volume *v=&s->volumes[2];
            OK(v->io.read(&v->io,0,1,sector)); OK(v->io.write(&v->io,0,1,sector)); OK(v->io.flush(&v->io));
            /* A later checkpoint must not absorb that prior stray write. */
            OK(storage_boot_cfg(s,request));
            cursor=storage_sweep_writes(v); CHECK(v->writes==cursor+1);
        }
        stray_probe=stray==1 ? "bootlog" : 0; stray_record="case=file"; stray_drive=2;
        vfs_table_destroy(&table); CHECK(probe_bootlog()==(stray ? 1 : 0)); CHECK(!stray_probe);
        CHECK(writes_before_probe==cursor+(stray==2) && writes_during==(stray==1) && sweep_writes==cursor);
        if (!s->stopped) OK(storage_shutdown(s));
        storage_destroy(s); bootlog_reset();
    }
    /* A delayed workload sector must stay outside cursor attribution. */
    s=start(); OK(storage_enable_write(s,2));
    struct storage_volume *v=&s->volumes[2]; uint8_t sector[512];
    OK(v->io.read(&v->io,0,1,sector));
    OK(cache_write(&s->cache,&v->io,0,sector));
    uint64_t prior=v->writes;
    OK(storage_boot_cfg(s,request));
    CHECK(v->writes-storage_sweep_writes(v)==prior+1); stop(s,true);
    /* Count failed forwarded cursor attempts just like the raw counter. */
    s=start(); v=&s->volumes[2]; media[0].fail_write=v->fat.reserved;
    CHECK(storage_boot_cfg(s,request)==-FS_EIO);
    CHECK(v->writes && v->writes==storage_sweep_writes(v));
    vfs_table_destroy(&table); storage_destroy(s);
    reset(); fake_reset(&media[1]);
    printf("PASS sweep cursor accounting: FAT read PASS/fixtures_absent, bootlog cold reopen, real stray writes before/during rejected\n");
}
static unsigned recorder_writes, recorder_flushes;
static char recorder_record[481];
static int recorder_read(struct blkdev *d,uint64_t lba,uint32_t n,void *buf) {
    CHECK(!blkdev_range(d,lba,n)); memset(buf,0,n*512);
    for (unsigned i=0;i<n;i++) {
        uint8_t *b=(uint8_t *)buf+i*512;
        if (lba+i==0) {
            fs_wr16(b+11,512);fs_wr16(b+14,BLACKBOX_RESERVED);
            fs_wr16(b+48,1);fs_wr16(b+50,6);fs_wr16(b+510,0xaa55);
        } else if (lba+i==BLACKBOX_DESCRIPTOR) {
            memcpy(b,"CBB1",4);fs_wr32(b+4,1);fs_wr32(b+8,BLACKBOX_FIRST);fs_wr32(b+12,BLACKBOX_SECTORS);
            uint32_t crc=~0u;
            for (unsigned j=0;j<508;j++) {
                crc^=b[j];for (unsigned bit=0;bit<8;bit++) crc=(crc>>1)^(0xedb88320u&-(crc&1));
            }
            fs_wr32(b+508,~crc);
        }
    }
    return 0;
}
static int recorder_write(struct blkdev *d,uint64_t lba,uint32_t n,const void *buf) {
    CHECK(buf && !blkdev_range(d,lba,n) && lba>=BLACKBOX_FIRST);
    const uint8_t *sector=buf;unsigned bytes=fs_rd16(sector+12);CHECK(bytes<=480);
    memcpy(recorder_record,sector+16,bytes);recorder_record[bytes]=0;
    recorder_writes+=n;return 0;
}
static int recorder_flush(struct blkdev *d) { (void)d;recorder_flushes++;return 0; }
static void cache_fault_inject(void *ctx,bool flush) {
    struct fake *f=ctx;if (flush) f->fail_flush=true;else f->fail_write=0;
}
static void cache_fault_recorder(void) {
    /* The full kernel host suite links the real raw recorder. The standalone
     * F1 suite deliberately retains its weak-hook-only storage model. */
    if (!blackbox_bind) return;
    struct storage *s=start();
    struct blkdev recorder={.read=recorder_read,.write=recorder_write,.flush=recorder_flush,
        .capacity=BLACKBOX_RESERVED,.sector_size=512,.write_cache_state=BLKDEV_CACHE_ENABLED};
    blackbox_reset();OK(blackbox_bind(&recorder,0,recorder.capacity,0));
    for (unsigned flush=0;flush<2;flush++) {
        struct block_cache c;OK(cache_init(&c,8192));
        recorder_writes=recorder_flushes=0;
        blackbox_capture("synthetic fault pending\n",24);
        OK(storage_cache_fault(&c,&media[1].dev,cache_fault_inject,&media[1],!!flush));
        printf("F1-73 synthetic fault=%s raw_writes=%u raw_flushes=%u\n",
               flush ? "flush" : "write",recorder_writes,recorder_flushes);
        CHECK(!recorder_writes && !recorder_flushes);
        cache_destroy(&c);fake_reset(&media[1]);
    }
    /* A real first revocation must still checkpoint; do not suppress the
     * production FAT error path or disable the recorder globally. */
    struct fat_volume *real=&s->volumes[2].fat;
    fat_revoke_write(real,"host_real_revocation",0);
    CHECK(real->mounted && real->readonly && recorder_writes && recorder_flushes);
    stop(s,false);reset();
    puts("PASS F1-73 synthetic unmount: sticky write/flush EIO, zero raw-recorder commands; real revocation still checkpoints");
}
static void shutdown_recorder(void) {
    if (!blackbox_bind) return;
    struct storage *s=start();OK(storage_enable_write(s,2));
    struct blkdev recorder={.read=recorder_read,.write=recorder_write,.flush=recorder_flush,
        .capacity=BLACKBOX_RESERVED,.sector_size=512,.write_cache_state=BLKDEV_CACHE_ENABLED};
    blackbox_reset();OK(blackbox_bind(&recorder,0,recorder.capacity,0));
    vfs_table_destroy(&table);OK(storage_sync());CHECK(s->stopped);
    unsigned writes=recorder_writes,flushes=recorder_flushes;
    unsigned fat_writes=media[0].writes;
    klog("[power] failure stage=acpi-off reason=no_effect");
    OK(blackbox_checkpoint());
    CHECK(recorder_writes>writes && recorder_flushes>flushes);
    CHECK(strstr(recorder_record,"[power] failure stage=acpi-off reason=no_effect"));
    CHECK(s->stopped && media[0].writes==fat_writes);
    storage_destroy(s);reset();
    puts("PASS f0-40 final power record: real raw checkpoint after storage_sync, FAT stays stopped with zero further filesystem writes");
}
/* fx-5: the call-73 storage flush in the T23 trial shape (image 9a60215f):
 * C: writable with a live boot log and dirty data, E: a read-only removable
 * FAT volume. A refusal (drain owner beyond the bound, open file) changes
 * nothing and leaves the writer serving; the retry is durable. */
static void shutdown_busy_tests(void) {
    struct storage *s=start(); OK(storage_enable_write(s,2));
    OK(bootlog_activate(&s->vfs,true,s->sequence));
    OK(storage_add_removable(s,&media[2].dev));
    CHECK(s->vfs.volumes[4] && s->volumes[4].removable && s->volumes[4].fat.readonly);
    unsigned removable_writes=media[2].writes;
    int h=vfs_open(&table,"C:/SYSTEM/FX5.TXT",VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0); CHECK(h>=0);
    size_t n; OK(vfs_write(&table,h,"durable\n",8,&n)); CHECK(n==8);
    bootlog_capture("[power] power off requested by pid 2\n",37);
    struct bootlog_stats st;
    /* A drain owner outliving BOOTLOG_SYNC_TIMEOUT_MS: bounded refusal. */
    OK(bootlog_pause_drain(10000));
    CHECK(storage_sync()==-FS_EBUSY && !s->stopped && strstr(shutdown_record,"refused stage=bootlog result=-16"));
    bootlog_snapshot(&st); CHECK(st.active && !s->writer_quiescing);
    OK(storage_writeback(s,fs_now_ms()+5001)); /* the writer still serves after the refusal */
    bootlog_resume_drain();
    /* A short drain turn (the T23 case) is waited for; the open file is the busy volume. */
    OK(bootlog_pause_drain(30));
    CHECK(storage_sync()==-FS_EBUSY && !s->stopped && strstr(shutdown_record,"refused stage=volumes result=-16"));
    CHECK(s->vfs.volumes[2] && s->vfs.volumes[4] && s->volumes[2].fat.mounted && !s->writer_quiescing);
    OK(vfs_write(&table,h,"resumed\n",8,&n)); CHECK(n==8); /* writes still admitted */
    OK(storage_writeback(s,fs_now_ms()+5001));
    OK(vfs_close(&table,h)); vfs_table_destroy(&table);
    /* The retry: durable, every volume detached, nothing written to E:. */
    OK(storage_sync()); CHECK(s->stopped && !s->vfs.volumes[2] && !s->vfs.volumes[4]);
    CHECK(media[2].writes==removable_writes);
    /* A repeated request on stopped storage is harmless and writes nothing. */
    unsigned writes=media[0].writes; OK(storage_sync()); CHECK(media[0].writes==writes);
    storage_destroy(s); bootlog_reset();
    s=start(); h=vfs_open(&table,"C:/SYSTEM/FX5.TXT",VFS_READ,VFS_DENY_NONE,0); CHECK(h>=0);
    char text[32]; OK(vfs_read(&table,h,text,sizeof(text),&n)); CHECK(n==16 && !memcmp(text,"durable\nresumed\n",16));
    OK(vfs_close(&table,h)); stop(s,true);
    for(unsigned i=0;i<2;i++) {
        struct scan_result scan=independent_scan(media[0].fd,i);
        CHECK(!scan.dirty && !scan.divergent && !scan.lost && !scan.crosslinks && !scan.corrupt);
    }
    reset();
    puts("PASS fx-5 shutdown: bounded drain-owner and open-file refusals keep storage serving, read-only removable untouched, retry durable and clean, repeat harmless");
}
/* sec-wire (QEMU run of image ae977fbe: nine "[storage] shutdown busy
 * drive=C holder=open" refusals until the DOS base image check finished):
 * a kernel background reader holds a C: handle through its own VFS table.
 * storage_shutdown stops it through the production hook before the
 * preflight (vm/dosvm_image.c dosvm_image_shutdown) and resumes it when the
 * shutdown is refused. Modes: 0 no stop (the pre-fix kernel), 1 the reader
 * does not stop within the bound, 2 it stops and releases its table. */
static struct vfs_table bg_table;
static int bg_reader=-1;
static unsigned bg_mode, bg_stops, bg_resumes;
extern uint32_t storage_shutdown_wait_ms;
/* fx-reboot-busy: a power request's deadline may shorten the wait (never
 * lengthen it); mode 3 is a reader that never stops, consuming the wait. */
static uint32_t bg_last_wait;
int dosvm_image_shutdown(uint32_t wait_ms) {
    bg_stops++; CHECK(wait_ms<=storage_shutdown_wait_ms); bg_last_wait=wait_ms;
    if (bg_mode==3) { struct timespec t={wait_ms/1000,(long)(wait_ms%1000)*1000000L}; nanosleep(&t,0); return -FS_EBUSY; }
    if (bg_reader<0 || bg_mode==0) return 0;
    if (bg_mode==1) return -FS_EBUSY;
    OK(vfs_close(&bg_table,bg_reader)); bg_reader=-1; vfs_table_destroy(&bg_table);
    return 0;
}
void dosvm_image_shutdown_resume(void) { bg_resumes++; }
static void shutdown_background_reader_tests(void) {
    struct storage *s=start(); OK(storage_enable_write(s,2));
    int h=vfs_open(&table,"C:/SYSTEM/BGIMAGE.BIN",VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0); CHECK(h>=0);
    size_t n; OK(vfs_write(&table,h,"unified\n",8,&n)); CHECK(n==8); OK(vfs_close(&table,h));
    vfs_table_destroy(&table);
    OK(vfs_table_init(&s->vfs,&bg_table,2));
    bg_reader=vfs_open(&bg_table,"C:/SYSTEM/BGIMAGE.BIN",VFS_READ,VFS_DENY_WRITE,0); CHECK(bg_reader>=0);
    unsigned stops=bg_stops, resumes=bg_resumes;
    /* 0: the QEMU record, a refusal before any change; the reader is resumed. */
    bg_mode=0;
    CHECK(storage_sync()==-FS_EBUSY && !s->stopped && strstr(busy_record,"drive=C holder=open"));
    CHECK(strstr(shutdown_record,"refused stage=volumes result=-16") && bg_stops==stops+1 && bg_resumes==resumes+1);
    CHECK(bg_last_wait==storage_shutdown_wait_ms);   /* no power deadline: the full bound */
    char text[16]; OK(vfs_read(&bg_table,bg_reader,text,sizeof(text),&n)); CHECK(n==8); /* still reading */
    /* 1: the reader does not stop in time: refused, nothing changed, resumed. */
    bg_mode=1;
    CHECK(storage_sync()==-FS_EBUSY && !s->stopped && strstr(busy_record,"holder=dos-image-check"));
    CHECK(bg_stops==stops+2 && bg_resumes==resumes+2 && bg_reader>=0 && s->volumes[2].fat.mounted);
    OK(storage_writeback(s,fs_now_ms()+5001)); /* the writer still serves */
    /* 2: the reader stops: the volumes detach clean, no resume. */
    bg_mode=2;
    OK(storage_sync()); CHECK(s->stopped && bg_reader<0 && !s->vfs.volumes[2]);
    CHECK(bg_stops==stops+3 && bg_resumes==resumes+2);
    storage_destroy(s); bootlog_reset();
    for(unsigned i=0;i<2;i++) {
        struct scan_result scan=independent_scan(media[0].fd,i);
        CHECK(!scan.dirty && !scan.divergent && !scan.lost && !scan.crosslinks && !scan.corrupt);
    }
    s=start(); OK(storage_enable_write(s,2)); OK(vfs_delete(&table,"C:/SYSTEM/BGIMAGE.BIN")); stop(s,true);
    reset(); bg_mode=0;
    puts("PASS sec-wire shutdown: a kernel background reader of C: is stopped before the preflight (holder=open reproduced without it), a reader past the bound refuses before any change and resumes, the stopped reader's volume detaches clean");
}
static void unsupported_flush_views(void) {
    for (unsigned writable=0;writable<2;writable++) {
        struct storage *s=start();
        for (unsigned i=1;i<3;i++) OK(storage_add_disk(s,i,&media[i].dev));
        for (unsigned drive=2;drive<5;drive++) {
            struct storage_volume *v=storage_volume(s,drive);
            CHECK(v && v->fat.mounted);
            if (writable) OK(storage_enable_write(s,drive));
            struct blkdev noflush=v->io;
            noflush.flush=0; noflush.write_cache_state=BLKDEV_CACHE_ENABLED;
            struct fat_volume view;
            uint64_t writes=v->writes, flushes=v->flushes;
            unsigned physical_writes=media[drive-2].writes, physical_flushes=media[drive-2].flushes;
            /* Force the bounded workspace path while the original remains
             * live. A copied device is a distinct cache identity. */
            if (writable && v->fat.type!=12) fs_host_page_fail=1;
            OK(fat_mount(&view,&s->cache,&noflush,0,noflush.capacity,false));
            CHECK(view.mounted && view.readonly && view.scan_complete);
            CHECK(view.ro_reasons&FAT_RO_DURABILITY);
            if (writable && view.type!=12) CHECK(view.scan_available_bytes==s->cache.workspace_pages*4096);
            CHECK(!cache_error(&s->cache,&noflush));
            CHECK(fat_enable_write(&view)==-FS_EROFS);
            CHECK(view.readonly && !view.writable_session && !cache_error(&s->cache,&noflush));
            CHECK(v->fat.mounted && v->fat.readonly==!writable);
            CHECK(v->writes==writes && v->flushes==flushes);
            CHECK(media[drive-2].writes==physical_writes && media[drive-2].flushes==physical_flushes);
            CHECK(!s->cache.workspace_in_use && fs_host_contig_live==(s->cache.writeback_buffer ? 1u : 0u));
            printf("PASS F1-73 copied FAT%u view: live=%s mount=0 upgrade=-30 mode=ro writes=0 flushes=0 passes=%u\n",
                   view.type,writable ? "rw" : "ro",view.scan_passes);
            OK(fat_unmount(&view)); cache_invalidate(&s->cache,&noflush,true);
            unsigned reads=media[drive-2].reads;
            media[drive-2].fail_read=0;
            CHECK(fat_mount(&view,&s->cache,&noflush,0,noflush.capacity,false)==-FS_EIO);
            CHECK(!view.mounted && v->fat.mounted && media[drive-2].reads==reads+1);
            CHECK(v->writes==writes && v->flushes==flushes);
            media[drive-2].fail_read=UINT64_MAX;
            cache_invalidate(&s->cache,&noflush,true);
        }
        stop(s,true);reset();fake_reset(&media[1]);fake_reset(&media[2]);
    }
}
static void probe_tests(void) {
    struct storage *s=start();
    for(unsigned i=1;i<3;i++) OK(storage_add_disk(s,i,&media[i].dev));
    host_mount_snapshot(s);
    CHECK(s->volumes[3].fat.type==12 && s->volumes[4].fat.type==16);
    fixture_present=fixture_absent=fat_read_not_run=fat_read_terminal_not_run=0;
    OK(probe_fat_read()); CHECK(fixture_present==6 && fixture_absent==(((1u<<STORAGE_DISKS)-1)&~7u));
    CHECK(!fat_read_not_run && !fat_read_terminal_not_run);
    CHECK(!media[0].writes && !media[1].writes && !media[2].writes);
    stop(s,true); reset();
    s=start(); fixture_present=fixture_absent=fat_read_not_run=fat_read_terminal_not_run=0;
    OK(probe_fat_read()); CHECK(!fixture_present && fixture_absent==(((1u<<STORAGE_DISKS)-1)&~1u));
    CHECK(fat_read_not_run==1 && fat_read_terminal_not_run==1);
    CHECK(!media[0].writes); stop(s,true); reset();
    s=start(); bool reboot=true; OK(storage_write_workload(s,&table,&reboot)); CHECK(!reboot);
    stop(s,true); unsigned writes=media[0].writes;
    s=start(); OK(storage_write_workload(s,&table,&reboot)); CHECK(reboot && media[0].writes==writes);
    stop(s,true); reset();
    s=start(); vfs_table_destroy(&table); OK(probe_cache()); storage_destroy(s); reset();
    s=start(); vfs_table_destroy(&table); OK(probe_bootlog()); storage_destroy(s); bootlog_reset();
    writes=media[0].writes; s=start(); vfs_table_destroy(&table); OK(probe_bootlog()); CHECK(media[0].writes==writes);
    storage_destroy(s); reset();
    printf("PASS production FAT probes: FAT12/16/32 listings/hashes, 4MiB lifecycle, aliases/dir growth, cold reopen, cache, bootlog\n");
}
/* T23 trial 2ca3b0b6: the stall record cpustat emits when the storage
 * writer stops making progress (storage.h): due after 5 s, repeated every
 * 10 s, reset by progress; both lines name the C: owners and stay within
 * the 240-byte record bound even with the longest names and values. */
static void stall_record_tests(void) {
    uint32_t reported=0;
    CHECK(!storage_stall_due(4999,0,&reported) && !reported);
    CHECK(storage_stall_due(5000,0,&reported) && reported);
    CHECK(!storage_stall_due(14999,0,&reported));
    CHECK(storage_stall_due(15000,0,&reported));
    CHECK(!storage_stall_due(20000,19000,&reported) && !reported);
    CHECK(storage_stall_due(UINT32_MAX,UINT32_MAX-5000,&reported) && reported);
    static struct storage st; memset(&st,0,sizeof(st)); vfs_init(&st.vfs);
    st.vfs.reserved=1u<<2; st.vfs.next[2]=7; st.vfs.serving[2]=4; st.vfs.readers[2]=1; st.vfs.publish_waiting[2]=1;
    strcpy(st.vfs.holds[2].task.name,"desktop"); st.vfs.holds[2].task.id=44;
    strcpy(st.vfs.holds[2].op,"readdir"); strcpy(st.vfs.holds[2].site,"native"); st.vfs.holds[2].started=1000;
    strcpy(st.vfs.namespace_owner.task.name,"control"); st.vfs.namespace_owner.task.id=107;
    strcpy(st.vfs.namespace_owner.op,"stat"); strcpy(st.vfs.namespace_owner.site,"native");
    st.cache.dirty_bytes=4096;
    char line[240];
    int n=storage_stall_describe(&st,7000,"bootlog",6000,123,"drive:desktop#44",0,line,sizeof(line));
    CHECK(n>0 && (size_t)n<sizeof(line));
    CHECK(!strcmp(line,"[storage] writer_stall ms=6000 stage=bootlog passes=123 wait=drive:desktop#44 namespace=control#107 ns_held=0 op=stat site=native"));
    n=storage_stall_describe(&st,7000,0,6000,0,0,1,line,sizeof(line));
    CHECK(!strcmp(line,"[storage] writer_stall drive=C state=reserved hold=desktop#44 op=readdir hold_ms=6000 turn=0/0 gate=1 queued=3 readers=1 cache_held=0 dirty=4096 batch=0"));
    st.vfs.mutating=1u<<2; memset(&st.vfs.holds[2],0,sizeof(st.vfs.holds[2]));
    n=storage_stall_describe(&st,7000,0,6000,0,0,1,line,sizeof(line));
    CHECK(n>0 && strstr(line,"state=mutating hold=none op=- hold_ms=0 "));
    /* Longest identities and values still fit one bounded record. */
    memset(st.vfs.namespace_owner.task.name,'n',15); st.vfs.namespace_owner.task.id=UINT32_MAX;
    memset(st.vfs.namespace_owner.op,'o',11); memset(st.vfs.namespace_owner.site,'s',11);
    memset(st.vfs.holds[2].task.name,'h',15); st.vfs.holds[2].task.id=UINT32_MAX; memset(st.vfs.holds[2].op,'p',11);
    st.vfs.turn_depth[2]=st.vfs.turn_waiters[2]=st.vfs.publish_waiting[2]=st.vfs.readers[2]=UINT32_MAX;
    st.vfs.next[2]=UINT32_MAX; st.vfs.serving[2]=0; st.cache.dirty_bytes=UINT32_MAX;
    n=storage_stall_describe(&st,UINT32_MAX,"writeback",UINT32_MAX,UINT32_MAX,"cache:abcdefghijklmno#4294967295",0,line,sizeof(line));
    CHECK(n>0 && n<240);
    n=storage_stall_describe(&st,UINT32_MAX,0,UINT32_MAX,0,0,1,line,sizeof(line));
    CHECK(n>0 && n<240);
    vfs_destroy(&st.vfs);
    printf("PASS T23 2ca3b0b6 storage writer stall record: due at 5 s, every 10 s, reset by progress, C: owners named, <=240 bytes\n");
}
static void idle_writer_deadlines(void)
{
    static struct storage st;
    memset(&st,0,sizeof(st)); vfs_init(&st.vfs); st.ready=true;
    CHECK(storage_writer_wait_ms(&st,1000)==250);
    struct storage_volume *v=&st.volumes[2];
    v->present=v->fat.mounted=true;
    v->fat.census=(void *)(uintptr_t)1; /* deadline query never dereferences the census */
    v->census_next_ms=1020;
    CHECK(storage_writer_wait_ms(&st,1000)==20);
    CHECK(storage_writer_wait_ms(&st,1020)==1);
    v->census_next_ms=1400;
    CHECK(storage_writer_wait_ms(&st,1000)==250);
    v->census_next_ms=12;
    CHECK(storage_writer_wait_ms(&st,UINT32_MAX-12)==25);
    v->fat.census=NULL;
    CHECK(storage_writer_wait_ms(&st,1000)==250);
    v->present=v->fat.mounted=false;
    vfs_destroy(&st.vfs);
    puts("fx-idle43 writer: idle 100->4 timer wakes/s, active census keeps 20ms/wrap deadline PASS");
}
#ifdef IS5HL_MEDIA_TEST
static pthread_mutex_t cd_gate=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cd_changed=PTHREAD_COND_INITIALIZER;
static bool cd_stall,cd_entered,cd_resume,cd_timed_out;
static int hint_optical_read(struct blkdev *d,uint64_t lba,uint32_t count,void *out)
{
    OK(blkdev_range(d,lba,count));
    pthread_mutex_lock(&cd_gate);
    if (cd_stall) {
        cd_entered=true; pthread_cond_broadcast(&cd_changed);
        struct timespec deadline; OK(clock_gettime(CLOCK_REALTIME,&deadline)); deadline.tv_sec+=2;
        while (!cd_resume) if (pthread_cond_timedwait(&cd_changed,&cd_gate,&deadline)==ETIMEDOUT) {
            cd_timed_out=true; break; /* bound the regression on the old implementation */
        }
    }
    pthread_mutex_unlock(&cd_gate);
    memset(out,0x98,(size_t)count*d->sector_size); return 0;
}
static void *hint_cd_reader(void *arg)
{
    struct cdview *cd=arg; uint8_t sector[512];
    OK(cd->dev.read(&cd->dev,4,1,sector)); return NULL;
}
static void namespace_hint_media(void)
{
    static struct storage st;
    OK(storage_setup(&st,8192));
    struct blkdev optical={.read=hint_optical_read,.capacity=64,.sector_size=2048,.media_generation=7};
    OK(cdview_bind(&st.boot_cd,&optical,0,128));
    struct storage_volume *v=&st.volumes[2];
    struct partition extent={.start=0,.count=128};
    OK(blkpart_init(&v->part,&st.boot_cd.dev,&extent));
    v->io=v->part.block; v->optical=true;
    uint8_t sector[512]; OK(cache_read(&st.cache,&v->io,0,sector));
    uint64_t accepted; uint32_t epoch;
    vfs_lock(&st.vfs,0);
    CHECK(cache_lookup_version(&st.cache,&v->io,&accepted,&epoch));
    fs_lock_take(&st.cache.lock);
    CHECK(!cache_lookup_version(&st.cache,&v->io,&accepted,&epoch));
    fs_lock_drop(&st.cache.lock);
    optical.quarantined=true;
    CHECK(!cache_lookup_version(&st.cache,&v->io,&accepted,&epoch));
    CHECK(!v->io.quarantined && !st.boot_cd.dev.quarantined);
    optical.quarantined=false; optical.media_generation++;
    CHECK(!cache_lookup_version(&st.cache,&v->io,&accepted,&epoch));
    optical.media_generation--; v->part.block.media_generation++;
    CHECK(!cache_lookup_version(&st.cache,&v->io,&accepted,&epoch));
    v->part.block.media_generation--;
    vfs_unlock(&st.vfs);
    cd_stall=true; pthread_t reader; OK(pthread_create(&reader,0,hint_cd_reader,&st.boot_cd));
    pthread_mutex_lock(&cd_gate);
    while (!cd_entered) pthread_cond_wait(&cd_changed,&cd_gate);
    pthread_mutex_unlock(&cd_gate);
    /* Same namespace-owned C: hint query as the native resolver, while
     * the real CD-view reader holds its mutex across stalled transport. */
    vfs_lock(&st.vfs,0);
    CHECK(cache_lookup_version(&st.cache,&v->io,&accepted,&epoch));
    vfs_unlock(&st.vfs);
    pthread_mutex_lock(&cd_gate);
    CHECK(!cd_timed_out && !cd_resume); cd_resume=true;
    pthread_cond_broadcast(&cd_changed); pthread_mutex_unlock(&cd_gate);
    OK(pthread_join(reader,0)); storage_destroy(&st);
    puts("PASS IS5 Setup C: namespace hint completes before stalled CD transport resumes; published parent quarantine/generation fence hits");
}
#endif
int main(int argc,char **argv) {
    CHECK(argc==4);
    for(unsigned i=0;i<3;i++) OK(fake_open(&media[i],argv[i+1]));
    baseline(); drive_order_tests(); superfloppy_tests(); mount_tests(); dirty_recovery_tests(); reserved_log_io(); log_tests(); log_writer_wakeup(); failure_tests(); writeback_isolation(); cfg_tests(); sweep_write_tests(); unsupported_flush_views(); cache_fault_recorder(); shutdown_recorder(); shutdown_busy_tests(); shutdown_background_reader_tests(); probe_tests(); mount_probe_tests(); stall_record_tests(); idle_writer_deadlines();
#ifdef IS5HL_MEDIA_TEST
    namespace_hint_media();
#endif
    for(unsigned i=0;i<3;i++) fake_close(&media[i]);
    printf("STORAGE RESULT checks=%u records=%u max_record=%u failures=0 ASan/UBSan=enabled\n",checks,records,max_record);
    return 0;
}
