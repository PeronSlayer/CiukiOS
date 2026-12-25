/* fx-cfgloss: a rewritten file across restarts on the production Win32,
 * POSIX, legacy VFS (DOS file API), FAT and cache path; one boot per run
 * (tests/host/fs/cfgloss.py drives the boots on one FAT32 image).
 *
 *   hl-write  Half-Life 1.1.1.0's config writer on valve\config.cfg, as the
 *             T23 ran it at boot 159 (pid 61): FS_Open "w" truncates the
 *             file, each line is measured through fopen("nul:","w") and
 *             skipped when that open fails, FS_Close; then the process ends
 *             abnormally (handles left to the teardown) and Shut Down.
 *   hl-read   the next start reads config.cfg: intact with the fix; empty
 *             on the parent (argument "parent").
 *   boot1     the DOS device names on every Win32 path call; an overwrite
 *             of an empty file (CREATE_ALWAYS, TRUNCATE_EXISTING) stamps the
 *             write time and the archive bit, a new file is stamped once; a
 *             DOS create/truncate through the legacy VFS. Then the Shut Down
 *             path: commit, detach.
 *   boot2     everything boot1 wrote is on the disk; config.cfg rewritten again.
 *   boot3     boot2's rewrite is on the disk.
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
/* bytes [from, from+bytes) of the pattern of `seed`. */
static void write_part(uint32_t h,uint32_t from,uint32_t bytes,unsigned seed) {
    static uint8_t chunk[1024];
    for (uint32_t at=0;at<bytes;) {
        uint32_t n=bytes-at<sizeof(chunk) ? bytes-at : (uint32_t)sizeof(chunk);
        for (uint32_t i=0;i<n;i++) chunk[i]=(uint8_t)(' '+(from+at+i+seed)%90);
        CHECK(!ua_write(client->memory,user,chunk,n));
        struct ciuki_w32_file_args a=w32call((struct ciuki_w32_file_args){.action=W32_F_WRITE,.handle=h,.buffer=user,.bytes=n});
        CHECK(!a.error && a.result==n);
        at+=n;
    }
}
static void write_all(uint32_t h,uint32_t bytes,unsigned seed) { write_part(h,0,bytes,seed); }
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
        CHECK(a.result && !a.error);   /* round 2: last error 0, never 183 (review r1 #11) */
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

/* fx-cfgloss round 2 helpers: one Win32 path or handle call. */
static uint32_t path_flags(unsigned action,const char *path,uint32_t flags) {
    put_path(USER,path);
    return w32call((struct ciuki_w32_file_args){.action=action,.path=USER,.flags=flags}).error;
}
static uint32_t stat_path(const char *path,struct ciuki_w32_file_info *f) {
    put_path(USER,path);
    struct ciuki_w32_file_args a=w32call((struct ciuki_w32_file_args){.action=W32_F_STAT,.path=USER,.buffer=user,.bytes=sizeof(*f)});
    if (!a.error) CHECK(!ua_read(client->memory,f,user,sizeof(*f)));
    return a.error;
}
static struct ciuki_w32_file_args handle_call(unsigned action,uint32_t h,uint32_t low,uint32_t high,uint32_t flags) {
    return w32call((struct ciuki_w32_file_args){.action=action,.handle=h,.low=low,.high=high,.flags=flags,
                                                .buffer=user,.bytes=sizeof(struct ciuki_w32_file_info)});
}
static void fullpath_is(const char *path,uint32_t flags,const char *want) {
    put_path(USER,path);
    struct ciuki_w32_file_args a=w32call((struct ciuki_w32_file_args){.action=W32_F_FULLPATH,.path=USER,.flags=flags,
                                                                      .buffer=user,.bytes=260});
    char got[260]={0};
    if (!a.error) CHECK(!ua_read(client->memory,got,user,sizeof(got)-1));
    printf("CFGLOSS fullpath %s flags=%u error=%u -> %s\n",path,flags,a.error,got);
    CHECK(!a.error && !strcmp(got,want));
}
static void no_file(const char *fat_path) {
    struct fat_entry e; int r=stat_entry(fat_path,&e);
    printf("CFGLOSS no-file %s stat=%d\n",fat_path,r);
    CHECK(r==-FS_ENOENT);
}

/* fx-cfgloss round 2 (review r1 #4, #5, #6, #7, #8, #10, #11): the DOS
 * device names on every Win32 path call, as Wine 10.0 dlls/kernelbase/
 * file.c runs them over its \??\ device objects, and a NUL handle as the
 * NT null device (ReactOS drivers/base/null/null.c; Wine server/fd.c). */
static void device_calls(void) {
    struct ciuki_w32_file_info f;
    /* GetFileAttributes(Ex): FILE_ATTRIBUTE_ARCHIVE for any device name;
     * a missing folder before it is ERROR_PATH_NOT_FOUND. */
    static const char *const attr_names[]={"nul","C:\\SIERRA\\nul.txt","\\\\.\\NUL","//./nul","CON","C:\\SIERRA\\com9","conout$"};
    for (unsigned i=0;i<sizeof(attr_names)/sizeof(attr_names[0]);i++) {
        uint32_t e=stat_path(attr_names[i],&f);
        printf("CFGLOSS attributes %s error=%u attributes=%08x\n",attr_names[i],e,e ? 0 : f.attributes);
        CHECK(!e && f.attributes==0x20);
    }
    CHECK(stat_path("C:\\NOPE\\nul",&f)==3);
    CHECK(open_request("C:\\NOPE\\nul",0x40000000u,3,2).error==3);
    CHECK(open_request("C:\\SIERRA\\Half-Life\\valve\\config.cfg\\nul",0x40000000u,3,2).error==3);
    /* FindFirstFile: the one entry, the name as written, then no more. */
    put_path(USER,"C:\\SIERRA\\Nul.txt");
    struct ciuki_w32_file_args first=w32call((struct ciuki_w32_file_args){.action=W32_F_FIRST,.path=USER,.buffer=user,.bytes=sizeof(f)});
    CHECK(!first.error && first.result && !ua_read(client->memory,&f,user,sizeof(f)));
    printf("CFGLOSS find first error=%u name=%s attributes=%08x\n",first.error,f.name,f.attributes);
    CHECK(!strcmp(f.name,"Nul") && f.attributes==0x20 && !f.size_low);
    struct ciuki_w32_file_args next=handle_call(W32_F_NEXT,first.result,0,0,0);
    printf("CFGLOSS find next error=%u\n",next.error);
    CHECK(next.error==18);
    close_handle(first.result);
    /* DeleteFile, CreateDirectory, RemoveDirectory, SetFileAttributes,
     * MoveFile: nothing is created, renamed or deleted. */
    struct { const char *path; unsigned action; uint32_t error; } calls[]={
        {"C:\\SIERRA\\nul",W32_F_DELETE,87},{"C:\\SIERRA\\com9",W32_F_DELETE,2},{"C:\\SIERRA\\lpt2.log",W32_F_DELETE,2},
        {"C:\\SIERRA\\nul",W32_F_MKDIR,183},{"C:\\SIERRA\\lpt1",W32_F_MKDIR,2},{"C:\\SIERRA\\nul",W32_F_RMDIR,267},
        {"C:\\SIERRA\\nul",W32_F_CHDIR,267},{"C:\\SIERRA\\nul",W32_F_ATTR,5},{"CON",W32_F_DELETE,87}};
    for (unsigned i=0;i<sizeof(calls)/sizeof(calls[0]);i++) {
        uint32_t e=path_flags(calls[i].action,calls[i].path,0x20);
        printf("CFGLOSS path-call %s action=%u error=%u\n",calls[i].path,calls[i].action,e);
        CHECK(e==calls[i].error);
    }
    uint32_t e=move_request(VALVE "dos.cfg","C:\\SIERRA\\nul");
    printf("CFGLOSS move dos.cfg -> nul error=%u\n",e);
    CHECK(e==17);
    e=move_request("C:\\SIERRA\\nul","C:\\SIERRA\\renamed");
    printf("CFGLOSS move nul -> renamed error=%u\n",e);
    CHECK(e==5);
    e=move_request(VALVE "missing.cfg","nul");
    CHECK(e==2);
    no_file("C:/SIERRA/renamed");
    no_file("C:/SIERRA/lpt1");
    no_file("C:/SIERRA/nul");
    /* GetFullPathName: "\\.\" and the name; GetShortPathName and
     * GetLongPathName: the path as written. */
    fullpath_is("C:\\SIERRA\\nul.txt",0,"\\\\.\\nul");
    fullpath_is("Prn",0,"\\\\.\\Prn");
    fullpath_is("C:\\SIERRA\\nul.txt",1,"C:\\SIERRA\\nul.txt");
    /* \\.\NUL opens the device; \\.\PRN, \\.\LPT1, \\.\COM9 are ports this
     * machine lacks: ERROR_FILE_NOT_FOUND, never ERROR_PATH_NOT_FOUND. */
    struct ciuki_w32_file_args a=open_request("\\\\.\\NUL",0x40000000u,0,3);
    printf("CFGLOSS open \\\\.\\NUL result=%u error=%u\n",a.result ? 1u : 0u,a.error);
    CHECK(a.result && !a.error);
    close_handle(a.result);
    static const char *const absent_ports[]={"\\\\.\\PRN","\\\\.\\LPT1","\\\\.\\COM9","//./lpt3"};
    for (unsigned i=0;i<sizeof(absent_ports)/sizeof(absent_ports[0]);i++) {
        a=open_request(absent_ports[i],0x40000000u,0,3);
        printf("CFGLOSS open %s result=%u error=%u\n",absent_ports[i],a.result ? 1u : 0u,a.error);
        CHECK(!a.result && a.error==2);
    }
    /* \\.\COM1 is this machine's COM1 (the harness answers ERROR_BUSY). */
    a=open_request("\\\\.\\COM1",0xc0000000u,0,3);
    printf("CFGLOSS open \\\\.\\COM1 result=%u error=%u\n",a.result ? 1u : 0u,a.error);
    CHECK(a.result ? !a.error : a.error==170);
    if (a.result) close_handle(a.result);
    /* CON, CONIN$, CONOUT$ without a console: ERROR_INVALID_HANDLE, no file. */
    static const char *const consoles[]={"CON","C:\\SIERRA\\con.txt","CONIN$","conout$","\\\\.\\CON"};
    for (unsigned i=0;i<sizeof(consoles)/sizeof(consoles[0]);i++) {
        a=open_request(consoles[i],0x40000000u,3,2);
        printf("CFGLOSS open %s result=%u error=%u\n",consoles[i],a.result ? 1u : 0u,a.error);
        CHECK(!a.result && a.error==6);
    }
    no_file("C:/CON");
    no_file("C:/SIERRA/con.txt");
    no_file("C:/CONOUT$");
    /* FILE_FLAG_DELETE_ON_CLOSE on a device: ERROR_INVALID_PARAMETER. */
    put_path(USER,"nul");
    a=w32call((struct ciuki_w32_file_args){.action=W32_F_OPEN,.path=USER,.access=0x40000000u,.share=3,.disposition=2,.flags=0x04000000u});
    printf("CFGLOSS open nul DELETE_ON_CLOSE result=%u error=%u\n",a.result ? 1u : 0u,a.error);
    CHECK(!a.result && a.error==87);
    /* CREATE_ALWAYS and OPEN_ALWAYS on NUL: success, last error 0 (no
     * FILE_OVERWRITTEN or FILE_OPENED: not ERROR_ALREADY_EXISTS). */
    for (unsigned d=2;d<=4;d+=2) {
        a=open_request("nul",0x40000000u,3,d);
        printf("CFGLOSS open nul disposition=%u result=%u error=%u\n",d,a.result ? 1u : 0u,a.error);
        CHECK(a.result && !a.error);
        close_handle(a.result);
    }
    /* Each open of NUL is independent: no sharing violation. */
    struct ciuki_w32_file_args one=open_request("nul",0xc0000000u,0,3), two=open_request("C:\\SIERRA\\NUL",0xc0000000u,0,3);
    printf("CFGLOSS nul share-none twice error=%u,%u\n",one.error,two.error);
    CHECK(one.result && two.result && !one.error && !two.error);
    /* A NUL handle: SetFilePointer(Ex) moves (FILE_END is 0), SetEndOfFile,
     * FlushFileBuffers and SetFileTime fail with ERROR_INVALID_FUNCTION as on
     * Windows XP, GetFileType is
     * FILE_TYPE_CHAR, GetFileSize 0; reads end at once, writes take all. */
    a=handle_call(W32_F_SEEK,one.result,100,0,0);
    CHECK(!a.error && a.low==100 && !a.high);
    a=handle_call(W32_F_SEEK,one.result,5,0,1);
    CHECK(!a.error && a.low==105);
    a=handle_call(W32_F_SEEK,one.result,0,0,2);
    CHECK(!a.error && a.low==0);
    a=handle_call(W32_F_SEEK,one.result,(uint32_t)-1,~0u,0);
    printf("CFGLOSS nul seek before start error=%u\n",a.error);
    CHECK(a.error==131);
    write_all(one.result,300,0);
    CHECK(handle_call(W32_F_TRUNCATE,one.result,0,0,0).error==1);
    CHECK(handle_call(W32_F_FLUSH,one.result,0,0,0).error==1);
    struct ciuki_w32_file_info times={.write_date=fat_date(2026,12,18),.write_time=fat_time(12,0)};
    CHECK(!ua_write(client->memory,user,&times,sizeof(times)));
    CHECK(handle_call(W32_F_TIMES,one.result,0,0,7).error==1);
    a=handle_call(W32_F_STAT,one.result,0,0,W32_STAT_TYPE);
    CHECK(!a.error && !ua_read(client->memory,&f,user,sizeof(f)));
    printf("CFGLOSS nul handle type=%u size=%u\n",a.result,f.size_low);
    CHECK(a.result==2 && !f.size_low && !f.size_high);
    uint8_t b[16]; CHECK(read_all(two.result,b,sizeof(b))==0);
    close_handle(one.result); close_handle(two.result);
    /* A file is still FILE_TYPE_DISK. */
    uint32_t h=open_ok(VALVE "dos.cfg",0x80000000u,3);
    a=handle_call(W32_F_STAT,h,0,0,W32_STAT_TYPE);
    CHECK(!a.error && a.result==1);
    close_handle(h);
}

/* fx-cfgloss round 2 (review r1 #8): NUL and LPTn are no drive letters.
 * With a CD-ROM on N: and L: and a write-protected FAT volume on N:, a
 * write open of NUL succeeds and one of LPT1 is still the (missing) port.
 * Round 1 read the "NUL" and "LPT1" it put in full as N: and L:. */
static void device_drive_letters(void) {
    static const struct fs_ro_ops cdfs={.name="CDFS"};
    static struct fs_ro_volume cd={.ops=&cdfs};
    static struct fat_volume protected_fat;
    protected_fat.readonly=true; protected_fat.ro_reasons=FAT_RO_WRITE_PROTECTED;
    vfs.ro_volumes[13]=&cd; vfs.ro_volumes[11]=&cd;
    struct ciuki_w32_file_args a=open_request("nul",0x40000000u,3,2);
    struct ciuki_w32_file_args lpt=open_request("lpt1",0x40000000u,3,2);
    vfs.ro_volumes[13]=0; vfs.ro_volumes[11]=0;
    printf("CFGLOSS N:/L: CD-ROM nul result=%u error=%u lpt1 error=%u\n",a.result ? 1u : 0u,a.error,lpt.error);
    CHECK(a.result && !a.error && !lpt.result && lpt.error==2);
    close_handle(a.result);
    vfs.volumes[13]=&protected_fat;
    a=open_request("nul",0x40000000u,3,2);
    vfs.volumes[13]=0;
    printf("CFGLOSS N: write-protected nul result=%u error=%u\n",a.result ? 1u : 0u,a.error);
    CHECK(a.result && !a.error);
    close_handle(a.result);
}

/* Half-Life 1.1.1.0 (hl.exe PE time stamp 3cfeb1f6, the hl1110it.exe
 * patch) writes config.cfg in hl.exe 0x458510 and in sw.dll's
 * Host_WriteConfiguration (0xd36700): FS_Open(path, "w") truncates the
 * file; every line goes through FS_FPrintf (hl.exe 0x464910, sw.dll
 * 0xd775c0), which first measures it with fopen("nul:", "w") and vfprintf
 * and returns -1, writing nothing, when that fopen fails; then FS_Close.
 * The C runtime's fopen("nul:","w") is CreateFile(GENERIC_WRITE,
 * FILE_SHARE_READ|FILE_SHARE_WRITE, CREATE_ALWAYS) then GetFileType
 * (FILE_TYPE_CHAR marks a device: no seek). Boot 159, pid 61: 115 refused
 * nul: opens (error 87) between the two reads of config.cfg. */
#define HL_LINES 115u
#define HL_LINE 24u
#define HL_SEED 5u
static unsigned hl_write_config(void) {
    uint32_t cfg=open_ok(VALVE "config.cfg",0x40000000u,2);
    unsigned refused=0;
    for (unsigned i=0;i<HL_LINES;i++) {
        struct ciuki_w32_file_args nul=open_request("C:\\SIERRA\\Half-Life\\nul:",0x40000000u,3,2);
        if (!nul.result) {
            if (!refused) printf("CFGLOSS hl FS_FPrintf fopen(nul:) error=%u\n",nul.error);
            refused++;
            continue;   /* FS_FPrintf returns -1: the line is lost */
        }
        CHECK(!nul.error && handle_call(W32_F_STAT,nul.result,0,0,W32_STAT_TYPE).result==2);
        write_part(nul.result,i*HL_LINE,HL_LINE,HL_SEED);
        close_handle(nul.result);
        write_part(cfg,i*HL_LINE,HL_LINE,HL_SEED);
    }
    close_handle(cfg);
    return refused;
}
/* The process then ends abnormally (boot 159: pid 61 c0000005 in
 * GameUI.dll about 30 s later): the kernel's process teardown releases
 * every handle it still holds, without the program's own CloseHandle. */
static unsigned crash_teardown(void) {
    unsigned n=0;
    for (unsigned i=1;i<64;i++)
        if (handles[i]) {
            struct w32_object *o=handles[i];
            handles[i]=0;
            w32_release(o);
            n++;
        }
    return n;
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
    if (argc!=3 && argc!=4) { fprintf(stderr,"usage: %s image hl-write|hl-read|boot1|boot2|boot3 [parent]\n",argv[0]); return 2; }
    const char *step=argv[2];
    /* "parent": the tree before fx-cfgloss, where nul: is refused. */
    bool parent=argc==4 && !strcmp(argv[3],"parent");
    CHECK(argc==3 || parent);
    unsigned boot=!strcmp(step,"boot1") ? 1 : !strcmp(step,"boot2") ? 2 : !strcmp(step,"boot3") ? 3 :
                  !strcmp(step,"hl-write") ? 4 : !strcmp(step,"hl-read") ? 5 : 0;
    CHECK(boot && (!parent || boot>=4));
    /* The T23's boots 159, 162 and 164 (local clock); the Half-Life steps
     * run on boot 159's day before boot1. */
    static const unsigned when[6][4]={{0},{12,9,15,13},{12,10,8,30},{12,10,20,35},{12,9,15,13},{12,9,15,13}};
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
    const uint32_t hl_size=HL_LINES*HL_LINE;
    if (boot==4) {
        /* The image's config.cfg: 1779 bytes of seed 1, dated 2026-12-01.
         * Boot 159 read it (1779 bytes), then the Video Options' Done
         * rewrote it. */
        expect_file("hl config.cfg before",VALVE "config.cfg",1779,1);
        unsigned refused=hl_write_config();
        printf("CFGLOSS hl writer lines=%u refused=%u\n",HL_LINES,refused);
        CHECK(refused==(parent ? HL_LINES : 0u));
        /* Handles still open when the game fails: a nul: measure and the
         * file read back (the parent has no nul: to hold). */
        struct ciuki_w32_file_args nul=open_request("C:\\SIERRA\\Half-Life\\nul:",0x40000000u,3,2);
        uint32_t held=open_ok(VALVE "config.cfg",0x80000000u,3);
        (void)held;
        unsigned left=crash_teardown();
        printf("CFGLOSS hl abnormal end: teardown released %u handles (nul: %s)\n",left,nul.result ? "open" : "refused");
        CHECK(left==(nul.result ? 2u : 1u));
    } else if (boot==5) {
        /* The next start: Half-Life execs config.cfg. */
        uint32_t want=parent ? 0 : hl_size;
        expect_file(parent ? "hl config.cfg next start (parent: empty)" : "hl config.cfg next start",VALVE "config.cfg",want,HL_SEED);
        expect_entry("hl config.cfg entry",VALVE_FAT "config.cfg",want,d1,t1);
    } else if (boot==1) {
        expect_file("boot1 config.cfg before",VALVE "config.cfg",hl_size,HL_SEED);
        device_names();
        device_calls();
        device_drive_letters();
        /* A rewrite while a nul: handle stays open: config.cfg rewritten
         * with CREATE_ALWAYS and read back. */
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
        /* Round 2 (review r1 #3): a file the open has just created is new
         * and empty, stamped by its creation; it is not truncated and
         * stamped a second time. CREATE_ALWAYS of a new name costs the
         * cache what CREATE_NEW costs (round 1: fat_recreate's entry
         * rewrite and FSInfo write more). It still carries the archive bit,
         * as every new file does. */
        uint64_t a0=cache.hits+cache.misses;
        h=open_ok(VALVE "new1.cfg",0x40000000u,1); close_handle(h);
        uint64_t a1=cache.hits+cache.misses;
        h=open_ok(VALVE "new2.cfg",0x40000000u,2); close_handle(h);
        uint64_t a2=cache.hits+cache.misses;
        printf("CFGLOSS boot1 new file sector accesses CREATE_NEW=%llu CREATE_ALWAYS=%llu\n",
               (unsigned long long)(a1-a0),(unsigned long long)(a2-a1));
        CHECK(a2-a1==a1-a0);
        expect_entry("boot1 new2.cfg CREATE_ALWAYS",VALVE_FAT "new2.cfg",0,d1,t1);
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
