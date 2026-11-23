/* fx-usbstick round 4: FORMAT /FS:EXFAT end to end (storage_format_removable
 * with the exfatprogs 1.4.5 mkfs.exfat port and the Linux v6.12 exFAT port,
 * the production mount.c, vfs.c, fs_ro.c and partition code, the fake USB
 * medium). Each image is left in its final state for format_exfat_run.sh,
 * which checks it with fsck.exfat -n / fsck.fat -n, exfatlabel and mtools.
 * Usage: test_format_exfat DIR (images made by format_exfat_run.sh).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/storage.h>
#include <ciuki/kernel.h>
#include <ciuki/fs_ro.h>
#undef CLOCKS_PER_SEC
#undef WIFEXITED
#undef WEXITSTATUS
#undef WIFSIGNALED
#undef WTERMSIG
#include <ciuki/abi.h>
#include "fake.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"FORMAT-EXFAT line %d: %s\n",__LINE__,#x); exit(1); } } while (0)
#define OK(x) do { int result_=(x); checks++; if (result_) { fprintf(stderr,"FORMAT-EXFAT line %d: %s => %d\n",__LINE__,#x,result_); exit(1); } } while (0)
struct ciuki_boot_info g_boot;
static const char *dir;
static struct fake media, other;
static struct vfs_table table;
static char last_format[256];
void klog(const char *fmt,...)
{
    char record[256]; va_list ap; va_start(ap,fmt); kvsnprintf(record,sizeof(record),fmt,ap); va_end(ap);
    if (strstr(record,"[format]")) snprintf(last_format,sizeof(last_format),"%s",record);
    if (getenv("FORMAT_LOG")) fprintf(stderr,"%s\n",record);
}
void klog_periodic(const char *fmt,...) __attribute__((alias("klog")));
void klog_diag(const char *fmt,...) { (void)fmt; }

/* FORMAT's serial from the date and time (2026-11-21 16:45:30.27), as
 * tests/host/fs/test_format.c fixes it. */
static bool fixed_clock(uint16_t *date, uint16_t *time, uint8_t *tenths)
{ *date=(uint16_t)((46u<<9)|(11u<<5)|21u); *time=(uint16_t)((16u<<11)|(45u<<5)|15u); *tenths=27; return true; }
#define FORMAT_SERIAL 0x18172930u

/* ---- observation: the boot sectors stay zero until the publication -------- */
static struct storage *observed;
static unsigned observed_drive, cancel_phase, cancel_seen, held_violations, metadata_writes, unaligned;
static unsigned busy_seen;
static uint64_t status_total; /* fx-usbstick round 5: the cancelled run's progress total */
static struct fake *busy_target;
static int (*raw_write)(struct blkdev *, uint64_t, uint32_t, const void *);
static int watched_write(struct blkdev *d, uint64_t lba, uint32_t n, const void *buf)
{
    struct storage *s=observed;
    if (s) {
        const struct storage_volume *v=&s->volumes[observed_drive];
        uint32_t phase=__atomic_load_n(&v->format_phase,__ATOMIC_ACQUIRE);
        if (v->formatting && phase==CIUKI_FORMAT_PHASE_METADATA) {
            unsigned k=blkdev_logical_block_size(d)/512;
            metadata_writes++;
            if (lba%k || n%k) unaligned++;
            uint64_t start=v->part.start;
            for (uint64_t sector=0;sector<=12;sector+=12) {
                uint64_t at=start+sector*k;
                for (uint32_t i=0;i<n;i++) if (lba+i>=at && lba+i<at+k) {
                    const uint8_t *p=(const uint8_t *)buf+i*512;
                    for (unsigned j=0;j<512;j++) if (p[j]) { held_violations++; break; }
                }
            }
        }
    }
    return raw_write(d,lba,n,buf);
}
void fs_host_service(void)
{
    struct storage *s=observed;
    if (!s || s->vfs.active) return;
    struct storage_volume *v=&s->volumes[observed_drive];
    if (!v->formatting || v->present) return;
    uint32_t phase=__atomic_load_n(&v->format_phase,__ATOMIC_ACQUIRE);
    if (busy_target && phase==CIUKI_FORMAT_PHASE_METADATA && !busy_seen) {
        /* A second exFAT FORMAT while mkfs.exfat runs: refused before its
         * volume is touched. */
        struct storage *t=s; busy_seen++;
        struct ciuki_media_format r={.version=CIUKI_MEDIA_VERSION,.size=sizeof(r),.drive=5,
            .generation=busy_target->dev.media_generation,.filesystem=CIUKI_FORMAT_FS_EXFAT,.flags=CIUKI_FORMAT_QUICK};
        unsigned writes=busy_target->writes;
        observed=0;
        CHECK(storage_format_removable(t,&r,true)==-FS_EBUSY);
        observed=t;
        CHECK(busy_target->writes==writes && t->volumes[5].present);
    }
    if (cancel_phase && phase==cancel_phase && __atomic_load_n(&v->format_completed,__ATOMIC_ACQUIRE) && !cancel_seen) {
        struct ciuki_media_format_status st={.version=CIUKI_MEDIA_VERSION,.size=sizeof(st),.drive=observed_drive,
            .generation=media.dev.media_generation};
        OK(storage_format_status(s,&st,true)); CHECK(st.state==CIUKI_FORMAT_CANCEL_REQUESTED);
        status_total=st.total; cancel_seen++;
    }
}

/* ---- helpers --------------------------------------------------------------- */
static void open_media(struct fake *f, const char *name, uint32_t generation, unsigned block)
{
    char path[512]; snprintf(path,sizeof(path),"%s/%s",dir,name);
    OK(fake_open(f,path)); f->dev.media_generation=generation; f->assert_io_unlocked=false;
    if (block) f->dev.logical_block_size=block;
    if (f==&media) { raw_write=f->dev.write; f->dev.write=watched_write; }
}
static struct ciuki_media_format request(unsigned drive)
{
    return (struct ciuki_media_format){.version=CIUKI_MEDIA_VERSION,.size=sizeof(struct ciuki_media_format),
        .drive=drive,.generation=media.dev.media_generation};
}
static int format(struct storage *s, unsigned drive, struct ciuki_media_format *r)
{
    observed=s; observed_drive=drive; held_violations=metadata_writes=unaligned=0;
    int e=storage_format_removable(s,r,true);
    observed=0;
    CHECK(!s->volumes[drive].formatting && !held_violations && !unaligned);
    return e;
}
static void raw(uint64_t lba, uint8_t *b, unsigned sectors) { for (unsigned i=0;i<sectors;i++) OK(fake_raw_read(&media,lba+i,b+i*512)); }
/* The exFAT Main Boot Sector at 512-byte unit lba and its backup. */
static void boot_check(uint64_t lba, unsigned bps, uint32_t serial, uint64_t offset)
{
    static uint8_t boot[4096], backup[4096];
    unsigned k=bps/512;
    raw(lba,boot,k); raw(lba+12*k,backup,k);
    CHECK(boot[0]==0xeb && boot[1]==0x76 && boot[2]==0x90 && !memcmp(boot+3,"EXFAT   ",8) && fs_rd16(boot+510)==0xaa55);
    CHECK(fs_rd32(boot+100)==serial && boot[108]==__builtin_ctz(bps) && fs_rd32(boot+64)==(uint32_t)offset);
    CHECK(!memcmp(boot,backup,bps));
}
static void write_file(unsigned drive, const char *name, const char *text)
{
    char path[64]; snprintf(path,sizeof(path),"%c:/%s",'A'+drive,name);
    int h=vfs_open(&table,path,VFS_READ|VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_NONE,0); CHECK(h>=0);
    size_t done=0; OK(vfs_write(&table,h,text,strlen(text),&done)); CHECK(done==strlen(text)); OK(vfs_close(&table,h));
}
static void read_file(unsigned drive, const char *name, const char *text)
{
    char path[64], got[256]; snprintf(path,sizeof(path),"%c:/%s",'A'+drive,name);
    int h=vfs_open(&table,path,VFS_READ,VFS_DENY_NONE,0); CHECK(h>=0);
    size_t done=0; OK(vfs_read(&table,h,got,sizeof(got),&done)); OK(vfs_close(&table,h));
    CHECK(done==strlen(text) && !memcmp(got,text,done));
}
static struct storage *bind(void)
{
    struct storage *s=storage_get();
    OK(storage_setup(s,0)); OK(storage_add_removable(s,&media.dev));
    OK(vfs_table_init(&s->vfs,&table,4));
    return s;
}
static void unbind(struct storage *s)
{
    vfs_table_destroy(&table);
    OK(storage_remove_removable(s,&media.dev,false));
    storage_destroy(s);
    fake_close(&media);
}
static void rebind(struct storage *s)
{
    OK(storage_remove_removable(s,&media.dev,false));
    s->next_drive=4; OK(storage_add_removable(s,&media.dev));
}
static bool is_exfat(struct storage *s, unsigned d)
{
    const struct storage_volume *v=&s->volumes[d];
    return v->present && v->rofs && v->rofs->ops==&exfat_ops && s->vfs.ro_volumes[d]==&v->rofs->ro && v->rofs->ro.mounted &&
           v->rofs->ro.writable && !s->vfs.volumes[d] && v->identity.kind==STORAGE_IDENTITY_EXFAT;
}

/* 1. A blank 64 MiB stick: exFAT offered, FAT32 proposed (32 GiB or less);
 * FORMAT /FS:EXFAT /Q with a mixed-case label, a file, a safe removal and a
 * new bind; then a full FORMAT with no label (the surface read first). */
static void blank_stick(void)
{
    open_media(&media,"blank64.img",61,0);
    struct storage *s=bind();
    CHECK(s->volumes[4].unformatted && !s->vfs.volumes[4]);
    struct ciuki_media_format r=request(4);
    OK(storage_format_removable(s,&r,false));
    CHECK(r.flags==CIUKI_FORMAT_UNFORMATTED && r.filesystem==32 && (r.supported_filesystems&CIUKI_FORMAT_EXFAT) &&
          (r.supported_filesystems&CIUKI_FORMAT_FAT32) && r.sectors==media.dev.capacity);
    r.filesystem=CIUKI_FORMAT_FS_EXFAT; r.flags=CIUKI_FORMAT_QUICK; memcpy(r.label,"Ciuki Stick",12);
    unsigned reads=media.reads;
    OK(format(s,4,&r));
    CHECK(media.reads-reads<media.dev.capacity/4 && metadata_writes);
    CHECK(is_exfat(s,4) && r.cluster_bytes==4096 && !strcmp(r.label,"Ciuki Stick") && r.sectors==media.dev.capacity);
    boot_check(0,512,FORMAT_SERIAL,0);
    CHECK(strstr(last_format,"fs=exfat") && strstr(last_format,"result=0"));
    write_file(4,"HELLO.TXT","exFAT made by CiukiOS FORMAT\n");
    rebind(s);
    CHECK(is_exfat(s,4));
    read_file(4,"HELLO.TXT","exFAT made by CiukiOS FORMAT\n");
    r=request(4); OK(storage_format_removable(s,&r,false));
    CHECK(r.filesystem==CIUKI_FORMAT_FS_EXFAT && r.cluster_bytes==4096 && !strcmp(r.label,"Ciuki Stick") && !r.flags);
    /* Full FORMAT without a label. */
    r.flags=0; memset(r.label,0,sizeof(r.label)); reads=media.reads;
    OK(format(s,4,&r));
    CHECK(media.reads-reads>=media.dev.capacity && is_exfat(s,4) && !r.label[0]);
    CHECK(vfs_open(&table,"E:/HELLO.TXT",VFS_READ,VFS_DENY_NONE,0)==-FS_ENOENT);
    boot_check(0,512,FORMAT_SERIAL,0);
    write_file(4,"FINAL.TXT","blank stick, exFAT\n");
    r=request(4); OK(storage_format_removable(s,&r,false));
    memcpy(r.label,"Ciuki Stick",12); r.filesystem=CIUKI_FORMAT_FS_EXFAT; r.flags=CIUKI_FORMAT_QUICK;
    OK(format(s,4,&r)); CHECK(is_exfat(s,4));
    write_file(4,"FINAL.TXT","blank stick, exFAT\n");
    unbind(s);
    puts("PASS exFAT FORMAT of a blank stick: offered, quick and full, label case kept, boot sectors last, remount, file");
}

/* 2. A FAT32 superfloppy to exFAT and back to FAT32. */
static void fat_round_trip(void)
{
    open_media(&media,"fat32.img",62,0);
    struct storage *s=bind();
    CHECK(s->vfs.volumes[4] && s->vfs.volumes[4]->type==32);
    struct ciuki_media_format r=request(4);
    OK(storage_format_removable(s,&r,false));
    CHECK(r.filesystem==32 && (r.supported_filesystems&(CIUKI_FORMAT_FAT32|CIUKI_FORMAT_EXFAT))==(CIUKI_FORMAT_FAT32|CIUKI_FORMAT_EXFAT));
    r.filesystem=CIUKI_FORMAT_FS_EXFAT; r.flags=CIUKI_FORMAT_QUICK; memcpy(r.label,"FromFAT",8);
    OK(format(s,4,&r));
    CHECK(is_exfat(s,4) && !strcmp(r.label,"FromFAT"));
    r=request(4); OK(storage_format_removable(s,&r,false));
    CHECK(r.filesystem==CIUKI_FORMAT_FS_EXFAT && (r.supported_filesystems&CIUKI_FORMAT_FAT32));
    r.filesystem=32; r.flags=CIUKI_FORMAT_QUICK; memcpy(r.label,"backtofat",10);
    OK(format(s,4,&r));
    CHECK(!s->volumes[4].rofs && s->vfs.volumes[4]==&s->volumes[4].fat && s->volumes[4].fat.type==32);
    CHECK(!strcmp(r.label,"BACKTOFAT") && s->volumes[4].identity.kind==STORAGE_IDENTITY_FAT);
    write_file(4,"FAT32.TXT","back to FAT32\n");
    OK(vfs_flush_drive(&table,4));
    unbind(s);
    puts("PASS FAT32 superfloppy to exFAT and back to FAT32");
}

/* 3. An MBR partition with the FAT32 ID 0Ch at 1 MiB: exFAT inside it, the
 * table untouched; a new bind recognizes the exFAT boot sector behind the
 * FAT ID; FAT32 stays offered (the ID's family) beside exFAT. */
static void fat_id_partition(void)
{
    open_media(&media,"mbr.img",63,0);
    struct storage *s=bind();
    CHECK(s->volumes[4].partition==1 && s->volumes[4].part_type==0x0c && s->vfs.volumes[4]);
    uint8_t table0[512], now[512]; OK(fake_raw_read(&media,0,table0));
    struct ciuki_media_format r=request(4);
    OK(storage_format_removable(s,&r,false));
    CHECK(r.filesystem==32 && r.supported_filesystems==(CIUKI_FORMAT_FAT32|CIUKI_FORMAT_EXFAT));
    r.filesystem=CIUKI_FORMAT_FS_EXFAT; r.flags=CIUKI_FORMAT_QUICK; memcpy(r.label,"PART EX",8);
    OK(format(s,4,&r));
    CHECK(is_exfat(s,4));
    OK(fake_raw_read(&media,0,now)); CHECK(!memcmp(table0,now,512));
    boot_check(2048,512,FORMAT_SERIAL,2048);
    write_file(4,"PART.TXT","exFAT in a 0Ch partition\n");
    rebind(s);
    CHECK(is_exfat(s,4) && s->volumes[4].part_type==0x0c);
    read_file(4,"PART.TXT","exFAT in a 0Ch partition\n");
    r=request(4); OK(storage_format_removable(s,&r,false));
    CHECK(r.filesystem==CIUKI_FORMAT_FS_EXFAT && r.supported_filesystems==(CIUKI_FORMAT_FAT32|CIUKI_FORMAT_EXFAT) &&
          !strcmp(r.label,"PART EX"));
    unbind(s);
    /* A stick formatted exFAT by Linux in its 0Ch partition binds as exFAT. */
    open_media(&media,"mbr_linux.img",64,0);
    s=bind();
    CHECK(is_exfat(s,4) && !strcmp(s->volumes[4].rofs->ro.volume_label,"LINUXEX"));
    unbind(s);
    puts("PASS exFAT in an MBR FAT32 partition: table untouched, PartitionOffset, rebind by boot sector, Linux-made stick");
}

/* 4. 64 GiB: exFAT proposed (over 32 GiB, Windows' default), 128 KiB clusters. */
static void large_stick(void)
{
    open_media(&media,"big.img",65,0);
    struct storage *s=bind();
    struct ciuki_media_format r=request(4);
    OK(storage_format_removable(s,&r,false));
    CHECK(r.flags==CIUKI_FORMAT_UNFORMATTED && r.filesystem==CIUKI_FORMAT_FS_EXFAT &&
          (r.supported_filesystems&(CIUKI_FORMAT_FAT32|CIUKI_FORMAT_EXFAT))==(CIUKI_FORMAT_FAT32|CIUKI_FORMAT_EXFAT));
    r.flags=CIUKI_FORMAT_QUICK; memcpy(r.label,"STICK64",8);
    OK(format(s,4,&r));
    CHECK(is_exfat(s,4) && r.cluster_bytes==131072);
    boot_check(0,512,FORMAT_SERIAL,0);
    write_file(4,"BIG.TXT","64 GiB exFAT\n");
    unbind(s);
    puts("PASS 64 GiB stick: exFAT proposed and formatted with 128 KiB clusters");
}

/* 5. A 4 KiB logical-block disk: BytesPerSectorShift 12, whole blocks only. */
static void sector4k(void)
{
    open_media(&media,"blank4k.img",66,4096);
    struct storage *s=bind();
    struct ciuki_media_format r=request(4);
    OK(storage_format_removable(s,&r,false));
    CHECK(r.supported_filesystems&CIUKI_FORMAT_EXFAT);
    r.filesystem=CIUKI_FORMAT_FS_EXFAT; r.flags=CIUKI_FORMAT_QUICK; memcpy(r.label,"FOURK",6);
    OK(format(s,4,&r));
    CHECK(is_exfat(s,4) && metadata_writes && r.cluster_bytes==32768);
    boot_check(0,4096,FORMAT_SERIAL,0);
    write_file(4,"FOURK.TXT","exFAT on 4 KiB blocks\n");
    unbind(s);
    puts("PASS exFAT FORMAT on 4 KiB logical blocks: whole-block writes, sector shift 12");
}

/* 6. Refusals, failures, cancellation and the one-at-a-time rule. */
static void zero_boot(uint64_t lba, unsigned k)
{
    static uint8_t b[4096]; raw(lba,b,k);
    for (unsigned i=0;i<k*512;i++) CHECK(!b[i]);
}
static void refusals_and_failures(void)
{
    open_media(&media,"err.img",67,0);
    open_media(&other,"other.img",68,0);
    struct storage *s=bind();
    OK(storage_add_removable(s,&other.dev)); CHECK(s->volumes[5].present && s->vfs.volumes[5]);
    struct ciuki_media_format r;
    static const char *const bad[]={"bad:label","a*b","x?","q\"","p|","s/t","t\\u","<>","\x01x","ABCDEFGHIJKL","bad\xff","\xc3"};
    for (unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++) {
        r=request(4); r.filesystem=CIUKI_FORMAT_FS_EXFAT; r.flags=CIUKI_FORMAT_QUICK;
        memset(r.label,0,sizeof(r.label)); memcpy(r.label,bad[i],strlen(bad[i])<12 ? strlen(bad[i]) : 12);
        unsigned writes=media.writes;
        CHECK(storage_format_removable(s,&r,true)==-FS_EINVAL && media.writes==writes && s->volumes[4].present);
    }
    /* exFAT never on A:/B: or with LOW_LEVEL. */
    r=request(4); r.filesystem=CIUKI_FORMAT_FS_EXFAT; r.flags=CIUKI_FORMAT_LOW_LEVEL;
    CHECK(storage_format_removable(s,&r,true)==-FS_EINVAL);
    /* A write error inside mkfs.exfat: the volume is left unformatted with
     * both boot sectors zero; the next FORMAT succeeds. */
    r=request(4); r.filesystem=CIUKI_FORMAT_FS_EXFAT; r.flags=CIUKI_FORMAT_QUICK; memcpy(r.label,"FAIL",5);
    media.fail_write_call=media.writes+6;
    CHECK(format(s,4,&r)==-FS_EIO);
    media.fail_write_call=0;
    CHECK(s->volumes[4].present && s->volumes[4].unformatted && !s->volumes[4].rofs && !s->vfs.ro_volumes[4]);
    zero_boot(0,1); zero_boot(12,1);
    r=request(4); OK(storage_format_removable(s,&r,false)); CHECK(r.flags==CIUKI_FORMAT_UNFORMATTED);
    /* Cancellation while mkfs.exfat writes: cancelled, nothing mountable. */
    r=request(4); r.filesystem=CIUKI_FORMAT_FS_EXFAT; r.flags=CIUKI_FORMAT_QUICK;
    cancel_phase=CIUKI_FORMAT_PHASE_METADATA; cancel_seen=0;
    CHECK(format(s,4,&r)==-CIUKI_ECANCELED);
    cancel_phase=0; CHECK(cancel_seen && s->volumes[4].unformatted);
    zero_boot(0,1); zero_boot(12,1);
    /* A second exFAT FORMAT during mkfs.exfat is refused untouched. */
    r=request(4); r.filesystem=CIUKI_FORMAT_FS_EXFAT; r.flags=CIUKI_FORMAT_QUICK; memcpy(r.label,"FIRST",6);
    busy_target=&other; busy_seen=0;
    OK(format(s,4,&r));
    busy_target=0; CHECK(busy_seen==1 && is_exfat(s,4) && s->vfs.volumes[5]);
    /* Cancellation during the surface read of a full FORMAT keeps the exFAT
     * volume mounted as it was, with its files. */
    write_file(4,"KEEP.TXT","kept across a cancelled full format\n");
    r=request(4); r.filesystem=32; r.flags=0;
    cancel_phase=CIUKI_FORMAT_PHASE_SCAN; cancel_seen=0;
    CHECK(format(s,4,&r)==-CIUKI_ECANCELED);
    cancel_phase=0; CHECK(cancel_seen && is_exfat(s,4) && !strcmp(s->volumes[4].rofs->ro.volume_label,"FIRST"));
    read_file(4,"KEEP.TXT","kept across a cancelled full format\n");
    OK(storage_remove_removable(s,&other.dev,false));
    fake_close(&other);
    unbind(s);
    puts("PASS exFAT FORMAT refusals (labels, LOW_LEVEL), write failure and cancellation invalidate both boot sectors, one mkfs at a time, a cancelled scan keeps the exFAT volume");
}

/* 7. fx-usbstick round 5: the 104-byte record carries an exFAT label of 11
 * characters of any script in long_label (CIUKI_FORMAT_LONG_LABEL): CJK (33
 * bytes, the most 11 UTF-16 units take), a character above U+FFFF (two
 * units) and accented Latin (13 bytes, beyond label[]). label[] answers the
 * whole characters that fit in 11 bytes. Refused untouched: 12 units, a
 * long_label without NUL, LONG_LABEL in a 52-byte record, a FAT label over
 * 11 bytes. The 52-byte record is still read and answered in its first 52
 * bytes only, label[] carrying the label. */
#define CJK "\u6c49\u5b57\u6807\u7b7e\u6d4b\u8bd5\u4e00\u4e8c\u4e09\u56db\u4e94" /* 11 characters, 33 bytes */
#define DOG "012345678\U0001F436" /* 9 + 2 UTF-16 units, 13 bytes */
#define ACCENTED "Ciuki \u00d1and\u00fa" /* 11 characters, 13 bytes */
static struct ciuki_media_format v1_request(unsigned drive)
{
    struct ciuki_media_format r;
    memset(&r,0xa5,sizeof(r));
    r.version=CIUKI_MEDIA_VERSION; r.size=CIUKI_MEDIA_FORMAT_V1_SIZE; r.drive=drive; r.generation=media.dev.media_generation;
    r.reserved=0; r.flags=0; memset(r.label,0,sizeof(r.label));
    return r;
}
static bool v1_tail_untouched(const struct ciuki_media_format *r)
{
    const uint8_t *p=(const uint8_t *)r;
    for (size_t i=CIUKI_MEDIA_FORMAT_V1_SIZE;i<sizeof(*r);i++) if (p[i]!=0xa5) return false;
    return true;
}
static void long_labels(void)
{
    open_media(&media,"accent.img",69,0);
    struct storage *s=bind();
    /* The 52-byte record: GET and an exFAT FORMAT with label[]. */
    struct ciuki_media_format r=v1_request(4);
    OK(storage_format_removable(s,&r,false));
    CHECK(r.flags==CIUKI_FORMAT_UNFORMATTED && (r.supported_filesystems&CIUKI_FORMAT_EXFAT) && r.sectors==media.dev.capacity &&
          v1_tail_untouched(&r));
    r.filesystem=CIUKI_FORMAT_FS_EXFAT; r.flags=CIUKI_FORMAT_QUICK; strcpy(r.label,"V1 Record");
    OK(format(s,4,&r));
    CHECK(is_exfat(s,4) && !strcmp(r.label,"V1 Record") && v1_tail_untouched(&r));
    r=v1_request(4); r.filesystem=CIUKI_FORMAT_FS_EXFAT; r.flags=CIUKI_FORMAT_QUICK|CIUKI_FORMAT_LONG_LABEL;
    CHECK(storage_format_removable(s,&r,true)==-FS_EINVAL);
    /* 104 bytes: the whole label and the 64-bit capacity. */
    r=request(4); OK(storage_format_removable(s,&r,false));
    CHECK(r.total_sectors==media.dev.capacity && !strcmp(r.long_label,"V1 Record") && !strcmp(r.label,"V1 Record"));
    r.flags=CIUKI_FORMAT_QUICK|CIUKI_FORMAT_LONG_LABEL; memset(r.long_label,0,sizeof(r.long_label)); strcpy(r.long_label,CJK);
    OK(format(s,4,&r));
    CHECK(is_exfat(s,4) && !strcmp(r.long_label,CJK) && !strcmp(s->volumes[4].rofs->ro.volume_label,CJK));
    CHECK(strlen(r.label)==9 && !memcmp(r.label,CJK,9) && r.total_sectors==media.dev.capacity);
    rebind(s);
    CHECK(is_exfat(s,4) && !strcmp(s->volumes[4].rofs->ro.volume_label,CJK));
    r=request(4); OK(storage_format_removable(s,&r,false));
    CHECK(r.filesystem==CIUKI_FORMAT_FS_EXFAT && !strcmp(r.long_label,CJK) && strlen(r.label)==9);
    r.flags=CIUKI_FORMAT_QUICK|CIUKI_FORMAT_LONG_LABEL; memset(r.long_label,0,sizeof(r.long_label)); strcpy(r.long_label,DOG);
    OK(format(s,4,&r));
    CHECK(!strcmp(r.long_label,DOG) && !strcmp(r.label,"012345678") && !strcmp(s->volumes[4].rofs->ro.volume_label,DOG));
    r=request(4); OK(storage_format_removable(s,&r,false));
    r.flags=CIUKI_FORMAT_QUICK|CIUKI_FORMAT_LONG_LABEL; memset(r.long_label,0,sizeof(r.long_label)); strcpy(r.long_label,ACCENTED);
    OK(format(s,4,&r));
    CHECK(!strcmp(r.long_label,ACCENTED) && !strcmp(r.label,"Ciuki \u00d1and") && !strcmp(s->volumes[4].rofs->ro.volume_label,ACCENTED));
    write_file(4,"ACCENT.TXT","an 11-character accented exFAT label\n");
    /* Refusals: nothing is written and the volume stays mounted. */
    static const char *const bad[]={ACCENTED "x", "0123456789\U0001F436", CJK "a", "a:b", "\x01"};
    for (unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++) {
        r=request(4); r.filesystem=CIUKI_FORMAT_FS_EXFAT; r.flags=CIUKI_FORMAT_QUICK|CIUKI_FORMAT_LONG_LABEL; strcpy(r.long_label,bad[i]);
        unsigned writes=media.writes;
        CHECK(storage_format_removable(s,&r,true)==-FS_EINVAL && media.writes==writes && is_exfat(s,4));
    }
    r=request(4); r.filesystem=CIUKI_FORMAT_FS_EXFAT; r.flags=CIUKI_FORMAT_QUICK|CIUKI_FORMAT_LONG_LABEL;
    memset(r.long_label,'A',sizeof(r.long_label));
    CHECK(storage_format_removable(s,&r,true)==-FS_EINVAL);
    r=request(4); r.filesystem=32; r.flags=CIUKI_FORMAT_QUICK|CIUKI_FORMAT_LONG_LABEL; strcpy(r.long_label,"TWELVE BYTES");
    CHECK(storage_format_removable(s,&r,true)==-FS_EINVAL && is_exfat(s,4));
    read_file(4,"ACCENT.TXT","an 11-character accented exFAT label\n");
    unbind(s);
    puts("PASS exFAT labels of 11 characters of any script (CJK 33 bytes, U+1F436, accented) through long_label; label[] whole characters; 52-byte record kept; refusals");
}

/* 8. fx-usbstick round 5: a 3 TiB USB disk (sparse image, 3*2^31 sectors,
 * over 2^32): only the 104-byte record answers; exFAT is the only file
 * system offered and the one proposed (128 KiB clusters, VolumeLength 64-bit,
 * 64-bit LBAs), and a full FORMAT's surface-read progress counts the whole
 * capacity. */
static void huge_disk(void)
{
    open_media(&media,"huge.img",70,0);
    struct storage *s=bind();
    CHECK(media.dev.capacity==3ull<<31 && s->volumes[4].unformatted);
    struct ciuki_media_format r=v1_request(4);
    CHECK(storage_format_removable(s,&r,false)==-FS_EOPNOTSUPP);
    r=request(4); OK(storage_format_removable(s,&r,false));
    CHECK(r.flags==CIUKI_FORMAT_UNFORMATTED && r.filesystem==CIUKI_FORMAT_FS_EXFAT && r.supported_filesystems==CIUKI_FORMAT_EXFAT &&
          r.sectors==UINT32_MAX && r.total_sectors==media.dev.capacity);
    r.filesystem=32; r.flags=CIUKI_FORMAT_QUICK;
    CHECK(storage_format_removable(s,&r,true)==-FS_EOPNOTSUPP);
    r=request(4); r.filesystem=CIUKI_FORMAT_FS_EXFAT; r.flags=CIUKI_FORMAT_QUICK|CIUKI_FORMAT_LONG_LABEL;
    strcpy(r.long_label,"Ciuki 3 TiB");
    OK(format(s,4,&r));
    CHECK(is_exfat(s,4) && r.cluster_bytes==131072 && r.sectors==UINT32_MAX && r.total_sectors==media.dev.capacity &&
          !strcmp(r.long_label,"Ciuki 3 TiB"));
    boot_check(0,512,FORMAT_SERIAL,0);
    uint8_t boot[512]; raw(0,boot,1);
    CHECK(((uint64_t)fs_rd32(boot+76)<<32|fs_rd32(boot+72))==media.dev.capacity && boot[109]==8);
    write_file(4,"HUGE.TXT","exFAT over 2 TiB\n");
    rebind(s);
    CHECK(is_exfat(s,4) && !strcmp(s->volumes[4].rofs->ro.volume_label,"Ciuki 3 TiB"));
    read_file(4,"HUGE.TXT","exFAT over 2 TiB\n");
    r=request(4); r.filesystem=CIUKI_FORMAT_FS_EXFAT; r.flags=0;
    cancel_phase=CIUKI_FORMAT_PHASE_SCAN; cancel_seen=0; status_total=0;
    CHECK(format(s,4,&r)==-CIUKI_ECANCELED);
    cancel_phase=0;
    CHECK(cancel_seen && status_total==media.dev.capacity && status_total>UINT32_MAX && is_exfat(s,4));
    read_file(4,"HUGE.TXT","exFAT over 2 TiB\n");
    unbind(s);
    puts("PASS 3 TiB disk: 104-byte record only, exFAT alone offered and proposed, 128 KiB clusters, 64-bit VolumeLength, file, remount, 64-bit progress");
}

int main(int argc, char **argv)
{
    CHECK(argc==2);
    dir=argv[1];
    fs_set_timestamp_clock(fixed_clock);
    CHECK(storage_format_serial(0)==FORMAT_SERIAL);
    blank_stick();
    fat_round_trip();
    fat_id_partition();
    large_stick();
    sector4k();
    refusals_and_failures();
    long_labels();
    huge_disk();
    printf("PASS exFAT FORMAT host tests checks=%u\n",checks);
    return 0;
}
