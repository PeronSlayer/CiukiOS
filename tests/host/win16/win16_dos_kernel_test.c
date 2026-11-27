#include "../boot_buffers_fixture.h"
/* fx-wormsinst: the kernel's Win16 DOS frontend (src/kernel/proc/win32/win16_dos.c)
 * on the host, over the real dos_file bridge, the real FAT/VFS and real
 * descriptor values as the kernel's LDT holds them for a Win16 task.
 * Only the address space (flat arena), the process record and storage_get()
 * are mocked. Every call the host's files.c / main.c make for the Worms
 * Armageddon stub (OPEN, then GetExpandedName / OpenFile: 43h, 60h, 3Dh,
 * 57h, 42h, 3Fh, 3Eh, plus 1Ah/2Fh/4Eh/4Fh, 47h, 36h) is driven through
 * w32_win16_dos_call exactly as main.c's dos() builds the record, and
 * every byte that changes in the arena must lie inside the extent the
 * guest selector covers, on the right side of its limit.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../../../src/kernel/vm/dos_file_hook.h"
#include "../../../src/kernel/vm/dos_file_volume.h"
#include "../../../src/kernel/fs/native_namespace.h"
#include <assert.h>
#include <stdio.h>
#include <stdarg.h>
#include <ciuki/kernel.h>
#include <ciuki/w32_objects.h>
#include <ciuki/storage.h>
#include <ciuki/uaddr.h>
#include <ciuki/security.h>
#include "../../../sdk/win16/rt/desc16.h"

static unsigned checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"FAIL line %u: %s\n",__LINE__,#x); exit(1); } } while (0)
#define OK(x) CHECK((x)==0)

void klog(const char *fmt,...) { (void)fmt; }
bool px_volume_busy(struct vfs *v,struct fat_volume *fat) { (void)v; (void)fat; return false; }
void *__real_malloc(size_t); void *__real_calloc(size_t,size_t); void *__real_aligned_alloc(size_t,size_t); void __real_free(void *);
void *__wrap_malloc(size_t n) { return __real_malloc(n); }
void *__wrap_calloc(size_t n,size_t m) { return __real_calloc(n,m); }
void *__wrap_aligned_alloc(size_t a,size_t n) { return __real_aligned_alloc(a,n); }
void __wrap_free(void *p) { __real_free(p); }

/* ---- the flat address space of the Win16 host process ---- */
#define ARENA 0x110000u
static uint8_t arena[ARENA];
static unsigned pin_balance;
int ua_pin(struct uaddr *u,struct ua_pin *pin,uint32_t base,uint32_t bytes,bool write) {
    (void)u; if (base>=ARENA || bytes>ARENA-base) return -EFAULT;
    pin->base=base; pin->end=base+bytes; pin->write=write; pin_balance++; return 0;
}
void ua_unpin(struct uaddr *u,struct ua_pin *pin) { (void)u; (void)pin; CHECK(pin_balance); pin_balance--; }
int ua_read(const struct uaddr *u,void *dst,uint32_t src,uint32_t bytes) {
    (void)u; if (src>=ARENA || bytes>ARENA-src) return -EFAULT; memcpy(dst,arena+src,bytes); return 0;
}
int ua_write(const struct uaddr *u,uint32_t dst,const void *src,uint32_t bytes) {
    (void)u; if (dst>=ARENA || bytes>ARENA-dst) return -EFAULT; memcpy(arena+dst,src,bytes); return 0;
}
/* ---- kernel endpoints ---- */
struct w32_account w32_accounts;
volatile uint64_t g_ticks;
void task_sleep_ms(uint32_t ms) { (void)ms; }
void *w32_alloc(uint32_t n) { return calloc(1,n); }
void w32_free(void *p,uint32_t n) { (void)n; free(p); }
int security_subject_get(struct security_subject *s) { (void)s; return 0; }
void security_subject_put(struct security_subject *s) { (void)s; }
bool security_subject_live(const struct security_subject *s) { (void)s; return true; }
/* The subject's resolver (posixpath.c) is not under test: it grants what is asked. */
int px_table_authorize_locked(struct vfs_table *t,const char *path,unsigned flags,unsigned access,struct vfs_policy_target *out) {
    (void)t; (void)path; (void)flags; memset(out,0,sizeof(*out)); out->granted=access|0xffu; out->ro=true; return 0;
}

static uint8_t disk[8192*512];
static struct block_cache cache;
static struct fat_volume volume;
static struct blkdev device;
static struct storage fake_storage;
struct storage *storage_get(void) { return &fake_storage; }
static int block_read(struct blkdev *dev,uint64_t lba,uint32_t count,void *buf) { (void)dev; memcpy(buf,disk+lba*512,(size_t)count*512); return 0; }
static int block_write(struct blkdev *dev,uint64_t lba,uint32_t count,const void *buf) { (void)dev; memcpy(disk+lba*512,buf,(size_t)count*512); return 0; }
static int block_flush(struct blkdev *dev) { (void)dev; return 0; }
static void format(void) {
    memset(disk,0,sizeof(disk)); uint8_t *b=disk;
    b[0]=0xeb; b[1]=0x3c; b[2]=0x90; memcpy(b+3,"CIUKI49 ",8);
    fs_wr16(b+11,512); b[13]=1; fs_wr16(b+14,1); b[16]=2;
    fs_wr16(b+17,512); fs_wr16(b+19,8192); b[21]=0xf8; fs_wr16(b+22,32);
    fs_wr16(b+24,32); fs_wr16(b+26,4); b[38]=0x29; fs_wr32(b+39,0x490049);
    memcpy(b+43,"CIUKIDOS   ",11); memcpy(b+54,"FAT16   ",8); b[510]=0x55; b[511]=0xaa;
    for (unsigned i=0;i<2;i++) { fs_wr16(disk+(1+i*32)*512,0xfff8); fs_wr16(disk+(1+i*32)*512+2,0xffff); }
    memcpy(disk+65*512,"CIUKIDOS   ",11); disk[65*512+11]=FAT_ATTR_VOLUME;
}

#include "../../../src/kernel/proc/win32/win16_dos.c"

/* ---- the process, its LDT and the selectors a Win16 task owns ---- */
static struct process process;
static struct w32_process record;
static struct w16_host host;
static struct w16_group group = {.id=1,.generation=1,.used=true};
static struct proc_thread thread;
static uint64_t ldt[64]; static uint8_t allocated[64];
struct sel_extent { uint16_t selector; uint32_t base,bytes; const char *name; };
static struct sel_extent extents[16]; static unsigned extent_count;
static uint16_t make_selector(unsigned index,uint32_t base,uint32_t bytes,unsigned type,const char *name) {
    uint32_t low,high; w16_desc_build(base,bytes,type,true,&low,&high);
    ldt[index]=low|(uint64_t)high<<32; allocated[index]=1;
    uint16_t selector=(uint16_t)(index<<3|7);
    extents[extent_count++]=(struct sel_extent){selector,base,bytes,name}; return selector;
}
#define DATA_RW 0x2u
static uint16_t BACKING,PSP,BUF,SMALL,DTA,ENV;
static void setup(void) {
    format(); memset(arena,0xa7,sizeof(arena)); extent_count=0; memset(ldt,0,sizeof(ldt)); memset(allocated,0,sizeof(allocated));
    OK(cache_init(&cache,65536));
    device=(struct blkdev){.read=block_read,.write=block_write,.flush=block_flush,.capacity=8192,.sector_size=512,
        .write_cache_state=BLKDEV_CACHE_DISABLED,.logical=true};
    OK(fat_mount(&volume,&cache,&device,0,8192,true));
    memset(&fake_storage,0,sizeof(fake_storage)); vfs_init(&fake_storage.vfs); OK(vfs_attach(&fake_storage.vfs,2,&volume));
    fake_storage.ready=true;
    memset(&process,0,sizeof(process)); memset(&record,0,sizeof(record)); memset(&host,0,sizeof(host));
    static char subject_token[1]; process.subject=(struct security_subject *)subject_token; process.pid=16; process.state=PROC_LIVE; process.w32=&record; record.w16_host=&host; record.w16_group=&group;
    thread.process=&process; host.ldt=ldt; host.allocated=allocated; host.capacity=64;
    /* The bases the host's global allocator hands out (arena 0x10000..0xa0000)
     * and the crash's own: a 4 KiB buffer at 0x4d000. */
    BACKING=make_selector(2,0x20000,16384,DATA_RW,"dos backing");
    PSP=make_selector(3,0x30000,512,DATA_RW,"psp");
    BUF=make_selector(4,0x4d000,4096,DATA_RW,"buffer 4096");
    SMALL=make_selector(5,0x50f00,0x100,DATA_RW,"small 256");
    DTA=make_selector(6,0x60000,43,DATA_RW,"dta 43");
    ENV=make_selector(7,0x70000,128,DATA_RW,"env 128");
}
static uint8_t before[ARENA];
static void snapshot(void) { memcpy(before,arena,sizeof(arena)); }
/* Every byte the call changed must lie in a registered extent. */
static void confined(const char *what,const uint16_t *allowed,unsigned count) {
    for (uint32_t at=0;at<ARENA;at++) {
        if (arena[at]==before[at]) continue;
        bool inside=false;
        for (unsigned i=0;i<count && !inside;i++)
            for (unsigned e=0;e<extent_count;e++)
                if (extents[e].selector==allowed[i] && at>=extents[e].base && at-extents[e].base<extents[e].bytes) inside=true;
        if (!inside) { fprintf(stderr,"%s: byte %#x changed outside the selectors' extents\n",what,at); exit(1); }
    }
}
static struct ciuki_w32_win16_dos_args rec(unsigned action) {
    return (struct ciuki_w32_win16_dos_args){.header={1,sizeof(struct ciuki_w32_win16_dos_args),W32_WIN16_DOS,0},
        .action=action,.psp=PSP,.backing=BACKING};
}
static uint32_t call_dos(unsigned ax,uint16_t bx,uint16_t cx,uint16_t dx,uint16_t ds,uint16_t si,uint16_t di,uint16_t es,
                         struct ciuki_w32_win16_dos_args *out) {
    struct ciuki_w32_win16_dos_args a=rec(W32_W16_DOS_CALL);
    a.ax=(uint16_t)ax; a.bx=bx; a.cx=cx; a.dx=dx; a.ds=ds; a.si=si; a.di=di; a.es=es; a.backing=0;
    uint32_t status=w32_win16_dos_call(&thread,&a); CHECK(!status); CHECK(!pin_balance); if (out) *out=a; return a.error;
}
static void put_string(uint16_t selector,uint16_t offset,const char *text) {
    for (unsigned e=0;e<extent_count;e++) if (extents[e].selector==selector) { memcpy(arena+extents[e].base+offset,text,strlen(text)+1); return; }
    CHECK(0);
}
static uint8_t *at(uint16_t selector,uint16_t offset) {
    for (unsigned e=0;e<extent_count;e++) if (extents[e].selector==selector) return arena+extents[e].base+offset;
    CHECK(0); return 0;
}
int main(void) {
    setup();
    /* main.c dos(): the first DOS call of a task OPENs the session with the
     * 16 KiB backing global and the PSP selector. */
    snapshot();
    struct ciuki_w32_win16_dos_args open=rec(W32_W16_DOS_OPEN); open.ax=0;
    CHECK(!w32_win16_dos_call(&thread,&open)); if(open.error)fprintf(stderr,"open error %u\n",open.error); CHECK(!open.error);
    CHECK(host.dos && !pin_balance);
    { uint16_t allowed[]={BACKING,PSP,ENV}; confined("OPEN",allowed,3); }
    struct ciuki_w32_win16_dos_args r;
    /* A file on C: to expand and read (files.c case 10 / OpenFile). */
    snapshot();
    put_string(BUF,0,"C:\\NEW.TXT"); struct ciuki_w32_win16_dos_args created;
    CHECK(!call_dos(0x3c00,0,0,0,BUF,0,0,0,&created)); if(created.flags&1)fprintf(stderr,"create ax=%04x flags=%04x\n",created.ax,created.flags); CHECK(!(created.flags&1)); uint16_t handle=created.ax;
    memcpy(at(BUF,256),"SZDD\x88\xf0\x27\x33" "A\0\x10\0\0\0",14);
    CHECK(!call_dos(0x4000,handle,14,256,BUF,0,0,0,&r)); CHECK(!(r.flags&1) && r.ax==14);
    CHECK(!call_dos(0x3e00,handle,0,0,BUF,0,0,0,&r)); CHECK(!(r.flags&1));
    { uint16_t allowed[]={BACKING,PSP,BUF}; confined("create/write/close",allowed,3); }
    /* GetExpandedName (files.c case 10): TRUENAME 60h, open 3Dh, read 14 bytes
     * at buffer:256, close. */
    snapshot();
    put_string(BUF,0,"new.txt");
    CHECK(!call_dos(0x6000,0,0,0,BUF,0,0x100,BUF,&r)); CHECK(!(r.flags&1));
    CHECK(!strcmp((char *)at(BUF,0x100),"C:\\NEW.TXT"));
    put_string(BUF,0,"C:\\NEW.TXT");
    CHECK(!call_dos(0x4300,0,0,0,BUF,0,0,0,&r)); CHECK(!(r.flags&1));
    CHECK(!call_dos(0x3d00,0,0,0,BUF,0,0,0,&r)); CHECK(!(r.flags&1)); handle=r.ax;
    CHECK(!call_dos(0x5700,handle,0,0,BUF,0,0,0,&r));
    CHECK(!call_dos(0x4200,handle,0,0,BUF,0,0,0,&r));
    CHECK(!call_dos(0x3f00,handle,14,256,BUF,0,0,0,&r)); CHECK(!(r.flags&1) && r.ax==14);
    CHECK(!memcmp(at(BUF,256),"SZDD",4));
    CHECK(!call_dos(0x3e00,handle,0,0,BUF,0,0,0,&r)); CHECK(!(r.flags&1));
    { uint16_t allowed[]={BACKING,PSP,BUF}; confined("GetExpandedName",allowed,3); }
    /* A read that would pass the end of a 256-byte segment must be refused,
     * never written past the limit (AH=3Fh count 4096 into SMALL:0x80). */
    snapshot();
    CHECK(!call_dos(0x3d00,0,0,0,BUF,0,0,0,&r)); handle=r.ax;
    CHECK(!call_dos(0x3f00,handle,0x1000,0x80,SMALL,0,0,0,&r)); CHECK(r.flags&1);
    CHECK(!call_dos(0x3e00,handle,0,0,BUF,0,0,0,&r));
    { uint16_t allowed[]={BACKING,PSP,BUF}; confined("3F beyond the limit",allowed,3); }
    /* 16-bit offset truncation: DX=0xffff, count 2 across the 64 KiB wrap
     * of a 4 KiB segment must fail, not write at base+0x10000. */
    snapshot();
    CHECK(!call_dos(0x3d00,0,0,0,BUF,0,0,0,&r)); handle=r.ax;
    CHECK(!call_dos(0x3f00,handle,2,0xffff,BUF,0,0,0,&r)); CHECK(r.flags&1);
    CHECK(!call_dos(0x3e00,handle,0,0,BUF,0,0,0,&r));
    { uint16_t allowed[]={BACKING,PSP,BUF}; confined("3F across 64K",allowed,3); }
    /* DTA (1Ah/4Eh/4Fh): the 43-byte DTA lives in a 43-byte segment. */
    snapshot();
    CHECK(!call_dos(0x1a00,0,0,0,DTA,0,0,0,&r)); CHECK(!(r.flags&1));
    put_string(BUF,0,"C:\\*.*");
    CHECK(!call_dos(0x4e00,0,0,0,BUF,0,0,0,&r));
    { uint16_t allowed[]={BACKING,PSP,BUF,DTA}; confined("4Eh",allowed,4); }
    CHECK(!call_dos(0x4f00,0,0,0,BUF,0,0,0,&r));
    { uint16_t allowed[]={BACKING,PSP,BUF,DTA}; confined("4Fh",allowed,4); }
    /* The DTA in a segment too small (42 bytes) must be refused. */
    uint16_t TINY=make_selector(8,0x62000,42,DATA_RW,"dta 42");
    snapshot();
    CHECK(!call_dos(0x1a00,0,0,0,TINY,0,0,0,&r));
    put_string(BUF,0,"C:\\*.*");
    CHECK(!call_dos(0x4e00,0,0,0,BUF,0,0,0,&r));
    { uint16_t allowed[]={BACKING,PSP,BUF,DTA,TINY}; confined("4Eh with a 42-byte DTA",allowed,5); }
    CHECK(!arena[0x62000+42] || arena[0x62000+42]==0xa7);
    /* CWD (47h) writes 64 bytes at DS:SI. */
    snapshot();
    CHECK(!call_dos(0x4700,0,0,0,SMALL,0xc0,0,0,&r));
    { uint16_t allowed[]={BACKING,PSP,SMALL}; confined("47h",allowed,3); }
    CHECK(!call_dos(0x4700,0,0,0,SMALL,0xe0,0,0,&r));   /* 64 bytes would pass the limit */
    { uint16_t allowed[]={BACKING,PSP,SMALL}; confined("47h across the limit",allowed,3); }
    /* GetDiskFreeSpace (36h) and the drive calls touch only registers. */
    snapshot();
    CHECK(!call_dos(0x3600,0,0,3,BUF,0,0,0,&r));
    CHECK(!call_dos(0x1900,0,0,0,BUF,0,0,0,&r));
    { uint16_t allowed[]={BACKING,PSP}; confined("36h/19h",allowed,2); }
    /* Close the task: PROCESS_EXIT, session cleanup, no leaked pin. */
    struct ciuki_w32_win16_dos_args close=rec(W32_W16_DOS_CLOSE);
    CHECK(!w32_win16_dos_call(&thread,&close) && !pin_balance);
    w32_win16_dos_cleanup(&process); CHECK(!host.dos);
    printf("PASS win16_dos.c on real dos_file/FAT with kernel LDT descriptors: %u checks\n",checks);
    return 0;
}
