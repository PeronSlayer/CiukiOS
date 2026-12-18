/* fx-cfgloss: a rewritten file across restarts on the production Win32,
 * POSIX, legacy VFS (DOS file API), FAT and cache path; one boot per run
 * (tests/host/fs/cfgloss.py drives three boots on one FAT32 image).
 *
 *   boot1  Half-Life's Options sequence on valve\config.cfg (read it,
 *          fopen("nul:","w"), rewrite it with CREATE_ALWAYS, read it back);
 *          the DOS device names CreateFile opens in any directory; an
 *          overwrite of an empty file (CREATE_ALWAYS, TRUNCATE_EXISTING)
 *          stamps the write time and the archive bit; a DOS create/truncate
 *          through the legacy VFS. Then the Shut Down path: commit, detach.
 *   boot2  everything boot1 wrote is on the disk; config.cfg rewritten again.
 *   boot3  boot2's rewrite is on the disk.
 *
 * Every check prints one CFGLOSS line; any failure exits non-zero.
 * SPDX-License-Identifier: GPL-2.0-only */
#define CHAINCACHE_PATHS
#include "../win32/kernel32_files.c"
void fs_read_observer(const struct fs_read_evidence *e) { (void)e; }

static uint16_t clock_date, clock_time;
static bool test_clock(uint16_t *date, uint16_t *time, uint8_t *tenths) {
    *date=clock_date; *time=clock_time; *tenths=0; return true;
}
static uint16_t fat_date(unsigned y,unsigned m,unsigned d) { return (uint16_t)((y-1980)<<9|m<<5|d); }
static uint16_t fat_time(unsigned h,unsigned m) { return (uint16_t)(h<<11|m<<5); }

static uint32_t user;
#define VALVE "C:\\SIERRA\\Half-Life\\valve\\"
#define VALVE_FAT "C:/SIERRA/Half-Life/valve/"

static struct ciuki_w32_file_args w32call(struct ciuki_w32_file_args a) {
    CHECK(!w32_file_call(client_thread,&a)); return a;
}
static uint32_t open_ok(const char *path,uint32_t access,uint32_t disposition) {
    struct ciuki_w32_file_args a=open_request(path,access,3,disposition);
    if (!a.result) fprintf(stderr,"CFGLOSS FAIL open %s disposition=%u error=%u\n",path,disposition,a.error);
    CHECK(a.result && (!a.error || (a.error==183 && (disposition==2 || disposition==4))));
    return a.result;
}
static uint32_t read_all(uint32_t h,uint8_t *out,uint32_t cap) {
    uint32_t total=0;
    for (;;) {
        uint32_t n=cap-total<4096 ? cap-total : 4096;
        struct ciuki_w32_file_args a=w32call((struct ciuki_w32_file_args){.action=W32_F_READ,.handle=h,.buffer=user,.bytes=n});
        CHECK(!a.error && a.result<=n);
        if (!a.result) return total;
        CHECK(!ua_read(client->memory,out+total,user,a.result));
        total+=a.result;
        if (total==cap) return total;
    }
}
static void write_all(uint32_t h,uint32_t bytes,unsigned seed) {
    static uint8_t chunk[1024];
    for (uint32_t at=0;at<bytes;) {
        uint32_t n=bytes-at<sizeof(chunk) ? bytes-at : (uint32_t)sizeof(chunk);
        for (uint32_t i=0;i<n;i++) chunk[i]=(uint8_t)(' '+(at+i+seed)%90);
        CHECK(!ua_write(client->memory,user,chunk,n));
        struct ciuki_w32_file_args a=w32call((struct ciuki_w32_file_args){.action=W32_F_WRITE,.handle=h,.buffer=user,.bytes=n});
        CHECK(!a.error && a.result==n);
        at+=n;
    }
}
static bool pattern(const uint8_t *b,uint32_t n,unsigned seed) {
    for (uint32_t i=0;i<n;i++) if (b[i]!=(uint8_t)(' '+(i+seed)%90)) return false;
    return true;
}
/* The directory entry as a fresh legacy lookup decodes it. */
static int stat_entry(const char *path,struct fat_entry *e) {
    struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2));
    int r=vfs_stat(&t,path,e);
    vfs_table_destroy(&t); return r;
}
static void expect_entry(const char *what,const char *path,uint32_t size,uint16_t date,uint16_t time) {
    struct fat_entry e; int r=stat_entry(path,&e);
    printf("CFGLOSS %s stat=%d size=%u date=%04x time=%04x attr=%02x\n",what,r,r ? 0 : e.size,
           r ? 0 : e.times.write_date,r ? 0 : e.times.write_time,r ? 0 : e.attr);
    CHECK(!r && e.size==size && e.times.write_date==date && e.times.write_time==time && (e.attr&FAT_ATTR_ARCHIVE));
}
/* A Win32 read of the whole file: its size and the pattern of `seed`. */
static void expect_file(const char *what,const char *path,uint32_t size,unsigned seed) {
    static uint8_t data[8192];
    uint32_t h=open_ok(path,0x80000000u,3);
    uint32_t n=read_all(h,data,sizeof(data));
    close_handle(h);
    printf("CFGLOSS %s read=%u\n",what,n);
    CHECK(n==size && pattern(data,n,seed));
}

/* DOS device names (Wine RtlIsDosDeviceName_U): opened, written, read as
 * the null device, never created as FAT files. */
static void device_names(void) {
    static const char *const nul[]={"nul:","NUL","nul.txt","Nul::","nul  ","C:\\SIERRA\\Half-Life\\nul:",
        VALVE "NUL.cfg","C:/SIERRA/nul.tar.gz","C:nul"};
    for (unsigned i=0;i<sizeof(nul)/sizeof(nul[0]);i++) {
        struct ciuki_w32_file_args a=open_request(nul[i],0x40000000u,3,2);
        printf("CFGLOSS device %s result=%u error=%u\n",nul[i],a.result ? 1u : 0u,a.error);
        CHECK(a.result && (!a.error || a.error==183));
        write_all(a.result,100,0);
        close_handle(a.result);
        a=open_request(nul[i],0x80000000u,3,3);
        CHECK(a.result && !a.error);
        uint8_t b[16]; CHECK(read_all(a.result,b,sizeof(b))==0);
        close_handle(a.result);
    }
    /* Never FAT files: */
    static const char *const absent[]={"C:/nul","C:/NUL.TXT","C:/SIERRA/Half-Life/nul",VALVE_FAT "NUL.cfg","C:/SIERRA/nul.tar.gz"};
    for (unsigned i=0;i<sizeof(absent)/sizeof(absent[0]);i++) {
        struct fat_entry e; int r=stat_entry(absent[i],&e);
        printf("CFGLOSS no-file %s stat=%d\n",absent[i],r);
        CHECK(r==-FS_ENOENT);
    }
    /* No parallel port and no COM9 in this machine: a port name in any
     * folder is that (missing) device, error 2, and still no file. */
    static const char *const ports[]={"C:\\SIERRA\\lpt1.txt","C:\\SIERRA\\com9","PRN"};
    static const char *const port_files[]={"C:/SIERRA/lpt1.txt","C:/SIERRA/com9","C:/PRN"};
    for (unsigned i=0;i<sizeof(ports)/sizeof(ports[0]);i++) {
        struct ciuki_w32_file_args a=open_request(ports[i],0x40000000u,0,2);
        struct fat_entry e; int r=stat_entry(port_files[i],&e);
        printf("CFGLOSS port %s result=%u error=%u stat=%d\n",ports[i],a.result ? 1u : 0u,a.error,r);
        if (a.result) close_handle(a.result);
        CHECK(!a.result && a.error==2 && r==-FS_ENOENT);
    }
    /* AUX is COM1, which this machine has: a communications resource keeps
     * CreateFile's rule (OPEN_EXISTING, no sharing; otherwise 87), and the
     * name in a folder with an extension is still the port, never a file. */
    struct ciuki_w32_file_args aux=open_request("C:\\SIERRA\\aux.dat",0x40000000u,0,2);
    printf("CFGLOSS port aux.dat CREATE_ALWAYS result=%u error=%u\n",aux.result ? 1u : 0u,aux.error);
    CHECK(!aux.result && aux.error==87);
    aux=open_request("C:\\SIERRA\\aux.dat",0xc0000000u,0,3);
    struct fat_entry aux_entry; int aux_stat=stat_entry("C:/SIERRA/aux.dat",&aux_entry);
    printf("CFGLOSS port aux.dat OPEN_EXISTING result=%u error=%u stat=%d\n",aux.result ? 1u : 0u,aux.error,aux_stat);
    /* This harness's COM1 answers ERROR_BUSY (170): the port, not a file. */
    CHECK(aux_stat==-FS_ENOENT && (aux.result ? !aux.error : aux.error==170));
    if (aux.result) close_handle(aux.result);
    /* Ordinary names that only look alike. */
    static const char *const files[]={"C:\\SIERRA\\null","C:\\SIERRA\\nulx.txt","C:\\SIERRA\\anul","C:\\SIERRA\\com0","C:\\SIERRA\\lpt10"};
    for (unsigned i=0;i<sizeof(files)/sizeof(files[0]);i++) {
        struct ciuki_w32_file_args a=open_request(files[i],0x80000000u,3,3);
        printf("CFGLOSS plain %s error=%u\n",files[i],a.error);
        CHECK(!a.result && a.error==2);
    }
}

static void legacy_rewrite(const char *path,uint32_t bytes,unsigned seed) {
    struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2));
    int h=vfs_open(&t,path,VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_NONE,FAT_ATTR_ARCHIVE);
    CHECK(h>=0);
    static uint8_t data[4096];
    for (uint32_t i=0;i<bytes;i++) data[i]=(uint8_t)(' '+(i+seed)%90);
    size_t done=0; CHECK(!vfs_write(&t,h,data,bytes,&done) && done==bytes);
    CHECK(!vfs_close(&t,h));
    vfs_table_destroy(&t);
}

int main(int argc,char **argv) {
    setvbuf(stdout,NULL,_IONBF,0);
    if (argc!=3) { fprintf(stderr,"usage: %s image boot1|boot2|boot3\n",argv[0]); return 2; }
    const char *step=argv[2];
    unsigned boot=!strcmp(step,"boot1") ? 1 : !strcmp(step,"boot2") ? 2 : !strcmp(step,"boot3") ? 3 : 0;
    CHECK(boot);
    /* The T23's boots 159, 162 and 164 (local clock). */
    static const unsigned when[4][4]={{0},{12,9,15,13},{12,10,8,30},{12,10,20,35}};
    clock_date=fat_date(2026,when[boot][0],when[boot][1]); clock_time=fat_time(when[boot][2],when[boot][3]);
    fs_set_calendar_clock(test_clock);
    ram=calloc(HOST_PAGES,PAGE_SIZE); CHECK(ram); controller.state=T_RUNNING; g_current=&controller; proc_init();
    CHECK(!fake_open(&disk[0],argv[1])); CHECK(!cache_init(&cache,32u*1024u*1024u)); vfs_init(&vfs);
    CHECK(!fat_mount(&volumes[0],&cache,&disk[0].dev,0,disk[0].dev.capacity,true));
    CHECK(!vfs_attach(&vfs,2,&volumes[0]) && !files_attach(&vfs,&space));
    client_thread=make_process(proc_supervisor(),&client); g_current=client_thread->task; g_current->state=T_RUNNING;
    static struct w32_process state; client->w32=&state;
    client->cwd=space->root; px_retain(client->cwd); client->cwd_retain=px_retain; client->cwd_release=px_release;
    struct ciuki_mmap_args map={.size=sizeof(map),.length=131072,.prot=PROT_READ|PROT_WRITE,.flags=MAP_PRIVATE|MAP_ANONYMOUS,.fd=-1};
    user=(uint32_t)ua_mmap(client->memory,&map); CHECK((int32_t)user>0 && user!=USER);
    struct vfs_request request={.deadline=UINT64_MAX,.now=win32_file_now,.pause=win32_file_pause,.site="win32",.operation="cfgloss"};
    struct fs_request_scope scope; fs_request_enter(&scope,&request);

    const uint16_t d1=fat_date(2026,12,9), t1=fat_time(15,13), d2=fat_date(2026,12,10), t2=fat_time(8,30);
    if (boot==1) {
        /* The image's config.cfg: 1779 bytes of seed 1, dated 2026-12-01. */
        expect_file("boot1 config.cfg before",VALVE "config.cfg",1779,1);
        device_names();
        /* Half-Life's Options sequence (netlog boot 159, 2601.07-2601.11 s):
         * kb_keys.lst, config.cfg read, fopen("nul:","w"), config.cfg
         * rewritten, config.cfg read back. */
        struct ciuki_w32_file_args nul=open_request("C:\\SIERRA\\Half-Life\\nul:",0x40000000u,3,2);
        printf("CFGLOSS hl nul: result=%u error=%u\n",nul.result ? 1u : 0u,nul.error);
        CHECK(nul.result);
        uint32_t h=open_ok(VALVE "config.cfg",0x40000000u,2);
        write_all(h,2624,2);
        close_handle(h);
        write_all(nul.result,64,0);
        close_handle(nul.result);
        expect_file("boot1 config.cfg after rewrite",VALVE "config.cfg",2624,2);
        expect_entry("boot1 config.cfg entry",VALVE_FAT "config.cfg",2624,d1,t1);
        /* An overwrite of an empty file is still a write (fastfat
         * FatSupersedeOrOverwriteFile, POSIX open O_TRUNC): empty.cfg and
         * trunc.cfg are 0-byte files dated 2026-12-01 in the image. */
        h=open_ok(VALVE "empty.cfg",0x40000000u,2); close_handle(h);
        expect_entry("boot1 empty.cfg CREATE_ALWAYS",VALVE_FAT "empty.cfg",0,d1,t1);
        h=open_ok(VALVE "trunc.cfg",0x40000000u,5); close_handle(h);
        expect_entry("boot1 trunc.cfg TRUNCATE_EXISTING",VALVE_FAT "trunc.cfg",0,d1,t1);
        /* The DOS file API's create/truncate (legacy VFS) of an existing file. */
        legacy_rewrite("C:/SIERRA/Half-Life/valve/dos.cfg",1000,3);
        expect_entry("boot1 dos.cfg",VALVE_FAT "dos.cfg",1000,d1,t1);
    } else if (boot==2) {
        expect_file("boot2 config.cfg",VALVE "config.cfg",2624,2);
        expect_entry("boot2 config.cfg entry",VALVE_FAT "config.cfg",2624,d1,t1);
        expect_entry("boot2 empty.cfg",VALVE_FAT "empty.cfg",0,d1,t1);
        expect_entry("boot2 trunc.cfg",VALVE_FAT "trunc.cfg",0,d1,t1);
        expect_file("boot2 dos.cfg",VALVE "dos.cfg",1000,3);
        /* A rewrite of an existing non-empty file across the next restart. */
        uint32_t h=open_ok(VALVE "config.cfg",0x40000000u,2);
        write_all(h,1779,4);
        close_handle(h);
        expect_file("boot2 config.cfg after rewrite",VALVE "config.cfg",1779,4);
    } else {
        expect_file("boot3 config.cfg",VALVE "config.cfg",1779,4);
        expect_entry("boot3 config.cfg entry",VALVE_FAT "config.cfg",1779,d2,t2);
        expect_file("boot3 dos.cfg",VALVE "dos.cfg",1000,3);
    }

    fs_request_leave(&scope);
    CHECK(!ua_munmap(client->memory,user,131072));
    client->w32=0; all_closed(); stop_collect(client);
    /* Start > Shut Down and the deploy restart (mount.c shutdown_volumes):
     * a durable commit of every volume, then detach (unmount). */
    int commit=fat_commit(&volumes[0]);
    int detach=vfs_detach(&vfs,2);
    printf("CFGLOSS %s shutdown commit=%d detach=%d\n",step,commit,detach);
    CHECK(!commit && !detach);
    vfs_destroy(&vfs); cache_destroy(&cache); fake_close(&disk[0]);
    free(ram);
    printf("PASS fx-cfgloss %s\n",step);
    return 0;
}
