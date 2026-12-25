/* SPDX-License-Identifier: MIT
 * fx-testerlogs: the running system's adapter (apps/hwreport/collect.c) on
 * the host. Paths are redirected under argv[1]; the SYSTEM log service, the
 * media device and the recovery calls are scripted. */
#include "desktop/replay_base.h"
#include "../../apps/hwreport/report.h"
#include <assert.h>
#include <dirent.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <sys/time.h>
static const char *root;
int t_hr_format(const struct hr_source *,char *,size_t,size_t *);
static char *map(const char *path,char out[4096]) { snprintf(out,4096,"%s%s",root,path); return out; }
/* Round 4: on_claim runs when a final .ZIP name is created exclusively
 * (another collector publishing that same name first). */
static void (*on_claim)(const char *path);
/* fx-isocollect R3: Cancel arrives while a publication operation waits. */
static void (*during_claim_open)(int fd);
static void (*during_claim_close)(void);
static int claim_fd=-1;
static unsigned claim_attempts;
static int t_open(const char *p,int flags,...)
{ char m[4096]; mode_t mode=0; if (flags&O_CREAT) { va_list ap; va_start(ap,flags); mode=(mode_t)va_arg(ap,int); va_end(ap); }
  size_t k=strlen(p);
  struct stat taken;
  if ((flags&O_EXCL) && k>4 && !strcmp(p+k-4,".ZIP") && on_claim && stat(map(p,m),&taken)) { void (*hook)(const char *)=on_claim; on_claim=NULL; hook(p); }
  if (!strcmp(p,"/dev/media")) return open("/dev/null",O_RDONLY);
  int fd=open(map(p,m),flags,mode),error=errno;
  if ((flags&O_EXCL) && k>4 && !strcmp(p+k-4,".ZIP")) {
      claim_attempts++;if(fd>=0)claim_fd=fd;
      if(during_claim_open)during_claim_open(fd);
  }
  errno=error;return fd; }
static int t_close(int fd)
{
    int result=close(fd),error=errno;
    if(fd==claim_fd){
        claim_fd=-1;void (*hook)(void)=during_claim_close;during_claim_close=NULL;if(hook)hook();
    }
    errno=error;return result;
}
static FILE *t_fopen(const char *p,const char *mode) { char m[4096]; return fopen(map(p,m),mode); }
static int t_stat(const char *p,struct stat *st) { char m[4096]; return stat(map(p,m),st); }
static DIR *t_opendir(const char *p) { char m[4096]; return opendir(map(p,m)); }
/* Round 2: rename_mode 1 refuses an existing target (EEXIST) the way an
 * MS-DOS rename does, and then fails the retry (EIO), so a writer that
 * deletes the old archive before its rename loses it. */
static int rename_mode;
static unsigned rename_calls;
/* Round 3 (review-testerlogs-2 P2-7): an archive name that is visible and
 * empty when the completed temporary is renamed over it (a reservation a
 * terminated collector would leave behind as an invalid CIUKILOG.ZIP). */
static unsigned visible_empty;
static int t_rename(const char *a,const char *b)
{
    rename_calls++;
    char x[4096],y[4096]; struct stat st;
    if (rename_mode==1) {
        if (!stat(map(b,y),&st)) { errno=EEXIST; return -1; }
        errno=EIO; return -1;
    }
    size_t k=strlen(b);
    if (k>4 && !strcmp(b+k-4,".ZIP") && !stat(map(b,y),&st) && !st.st_size) visible_empty++;
    return rename(map(a,x),map(b,y));
}
static int t_unlink(const char *a) { char x[4096]; return unlink(map(a,x)); }
static size_t write_budget=(size_t)-1;
static int fail_central;
static void (*during_sync)(void);
static void (*during_media)(void);
static uint32_t during_media_op=MEDIA_GET_STATE;
static int t_fsync(int fd)
{
    void (*hook)(void)=during_sync;during_sync=NULL;if(hook)hook();
    return fsync(fd);
}
static void (*during_write)(void);   /* round 2: a second collector runs while the first one writes */
static ssize_t t_write(int fd,const void *p,size_t n)
{
    if (fail_central && n>=4 && !memcmp(p,"PK\1\2",4)) { errno=ENODEV;return -1; }
    if (n>write_budget) { errno=ENOSPC; return -1; }
    write_budget-=n;
    void (*hook)(void)=during_write; during_write=NULL; if (hook) hook();
    return write(fd,p,n);
}
#define hr_format t_hr_format
#define open t_open
#define close t_close
#define fopen t_fopen
#define stat(p,s) t_stat(p,s)
#define opendir t_opendir
#define rename t_rename
#define unlink t_unlink
#define write t_write
#define fsync t_fsync
#include "../../apps/hwreport/collect.c"
#undef hr_format
#undef open
#undef close
#undef fopen
#undef stat
#undef opendir
#undef rename
#undef unlink
#undef write
#undef fsync
#include "../../sdk/libzip/ciukizip.h"
/* ---- scripted kernel ---- */
static int log_service=1;           /* 1 serves <root>/logs, 0 ENOSYS, 2 EPERM */
static uint32_t generation=5;
static void remove_at_sync(void) { generation++; }
static const char *filesystem_f="FAT32";   /* MEDIA_GET_FILESYSTEM of F: (NULL: no answer) */
static const char *logs_dir(char out[4096]) { snprintf(out,4096,"%s/system/logs",root); return out; }
int ciuki_system_log_read(unsigned scope,const char *name,uint32_t offset,void *buffer,size_t capacity,size_t *got,uint32_t *total)
{
    if (!log_service) { errno=ENOSYS; return -1; }
    if (log_service==2) { errno=EPERM; return -1; }
    assert(capacity<=CIUKI_SYSTEM_LOG_DATA_MAX);
    char dir[4096],p[4096]; snprintf(p,sizeof(p),"%s/%s%s",logs_dir(dir),scope==CIUKI_SYSTEM_LOG_USER ? "user/" : "",name);
    FILE *f=fopen(p,"rb"); if (!f) { errno=ENOENT; return -1; }
    fseek(f,0,SEEK_END); long size=ftell(f); *total=(uint32_t)size; *got=0;
    if (offset<(uint32_t)size && capacity) { fseek(f,(long)offset,SEEK_SET); *got=fread(buffer,1,capacity,f); }
    fclose(f); return 0;
}
/* fx-updatedist round 7: ciuki_update_read (op UPDATE_CACHE READ) serves <root>/system/update/<name>. */
static unsigned update_reads;
int ciuki_update_read(const char *name,void *buffer,size_t capacity,size_t *got,uint32_t *total,uint32_t *written_utc)
{
    assert(name && buffer && capacity>=1 && capacity<=CIUKI_UPDATE_CACHE_FEED_MAX);
    update_reads++;
    if (got) *got=0;
    if (total) *total=0;
    if (written_utc) *written_utc=0;
    if (strcmp(name,"BASE.TXT") && strcmp(name,"APPLIED.TXT") && strcmp(name,"FEED.TXT")) { errno=EINVAL; return -1; }
    char p[4096]; snprintf(p,sizeof(p),"%s/system/update/%s",root,name);
    FILE *f=fopen(p,"rb"); if (!f) { errno=ENOENT; return -1; }
    fseek(f,0,SEEK_END); long size=ftell(f); fseek(f,0,SEEK_SET);
    size_t n=fread(buffer,1,capacity,f); fclose(f);
    if (got) *got=n;
    if (total) *total=(uint32_t)size;
    return 0;
}
int ciuki_system_log_list(unsigned scope,unsigned index,char name[CIUKI_SYSTEM_LOG_NAME_MAX],uint32_t *total)
{
    if (!log_service) { errno=ENOSYS; return -1; }
    if (log_service==2) { errno=EPERM; return -1; }
    char dir[4096],p[4096]; snprintf(p,sizeof(p),"%s%s",logs_dir(dir),scope==CIUKI_SYSTEM_LOG_USER ? "/user" : "");
    DIR *d=opendir(p); if (!d) { errno=ENOENT; return -1; }
    struct dirent *e; unsigned at=0; int found=-1;
    while ((e=readdir(d))) {
        if (e->d_name[0]=='.' || !strcmp(e->d_name,"user") || at++!=index) continue;
        snprintf(name,CIUKI_SYSTEM_LOG_NAME_MAX,"%s",e->d_name);
        char q[4096]; snprintf(q,sizeof(q),"%s/%s",p,e->d_name); struct stat st; *total=stat(q,&st) ? 0 : (uint32_t)st.st_size; found=0; break;
    }
    closedir(d); if (found) errno=ENOENT; return found;
}
int ciuki_devctl(int fd,uint32_t op,void *out,uint32_t size)
{
    (void)fd;
    if(op==during_media_op){void (*hook)(void)=during_media;during_media=NULL;if(hook)hook();}
    if (op==MEDIA_GET_STATE) { assert(size==sizeof(struct ciuki_media_state)); struct ciuki_media_state *s=out;
        s->removable_mask=1u<<5; s->type[5]=CIUKI_MEDIA_USB; s->generation[5]=generation; return 0; }
    if (op==MEDIA_GET_SPACE) { struct ciuki_media_space *s=out; s->cluster_bytes=4096; s->total_clusters=1000; s->free_clusters=s->drive==5 ? 900 : 10; return 0; }
    if (op==MEDIA_GET_FILESYSTEM) {
        struct ciuki_media_filesystem *f=out; assert(size==sizeof(*f) && f->version==CIUKI_MEDIA_VERSION && !f->name[0]);
        const char *name=f->drive==5 ? filesystem_f : f->drive==2 ? "NTFS" : NULL;
        if (!name) { errno=ENOENT; return -1; }
        snprintf(f->name,sizeof(f->name),"%s",name); return 0;
    }
    errno=ENOTTY; return -1;
}
int ciuki_recovery_status(struct ciuki_recovery_status *s) { s->boot_flags=CIUKI_BOOT_SAFE_MODE; s->failures=1; return 0; }
int ciuki_hang_report(struct ciuki_hang_report *h) { h->end=CIUKI_HANG_END_WATCHDOG; snprintf(h->text,sizeof(h->text),"hardware watchdog reset after 3D"); return 0; }
int ciuki_display_recovery_query(struct ciuki_display_recovery *r) { r->state=CIUKI_DISPLAY_RECOVERY_NORMAL; return 0; }
/* Round 2 (review finding 5): the SMBIOS vendor equals an account's name. */
static struct ciuki_hardware_info hardware={.version=CIUKI_HARDWARE_VERSION,.size=sizeof(hardware),
    .smbios_valid=1,.vendor="IBM",.product="2647LG4"};
static struct ciuki_devices_info devices={.version=CIUKI_DEVICES_VERSION,.size=sizeof(devices),.count=2,
    .devices={
        {.id=1,.bus_type=CIUKI_BUS_PCI,.vendor=0x5333,.device=0x8c2e,.sub_vendor=0x1014,.sub_device=0x01fc,
         .revision=5,.pci_class=3,.class_id=CIUKI_DEVICE_DISPLAY,.state=CIUKI_DEVICE_READY,
         .name="IBM",.driver="s3savage",.reason="owner Rossi ip=10.0.0.7"},
        {.id=2,.bus_type=CIUKI_BUS_USB,.vendor=0x046d,.device=0xc52b,.class_id=CIUKI_DEVICE_MOUSE,
         .state=CIUKI_DEVICE_READY,.name="USB Receiver",.driver="usbhid"}}};
void hr_native_collect(struct hr_native *n) { n->source.hardware=&hardware; n->source.devices=&devices; }
int t_hr_format(const struct hr_source *s,char *out,size_t cap,size_t *length)
{ (void)s; *length=(size_t)snprintf(out,cap,"CiukiOS Hardware Report\nComputer STUDIO-ROSSI\nVendor: IBM\nProduct: 2647LG4\nOwner: IBM\n"); return 0; }
/* ---- fixture ---- */
static void put(const char *path,const char *text)
{
    char p[4096]; snprintf(p,sizeof(p),"%s%s",root,path);
    for (char *s=p+strlen(root)+1;*s;s++) if (*s=='/') { *s=0; mkdir(p,0700); *s='/'; }
    FILE *f=fopen(p,"wb"); assert(f && fputs(text,f)>=0 && !fclose(f));
}
/* Temporary files left in a destination folder. */
static unsigned temporaries(const char *folder)
{
    char p[4096]; DIR *d=opendir(map(folder,p)); assert(d); unsigned n=0; struct dirent *e;
    while ((e=readdir(d))) { size_t k=strlen(e->d_name); if (k>4 && !strcmp(e->d_name+k-4,".TMP")) n++; }
    closedir(d); return n;
}
static unsigned archives(const char *folder)
{
    char p[4096];DIR *d=opendir(map(folder,p));assert(d);unsigned n=0;struct dirent *e;
    while((e=readdir(d))){size_t k=strlen(e->d_name);if(k>4&&!strcmp(e->d_name+k-4,".ZIP"))n++;}
    closedir(d);return n;
}
static int same_file(const char *a,const char *b)
{
    char x[4096],y[4096]; FILE *f=fopen(map(a,x),"rb"),*g=fopen(map(b,y),"rb"); if (!f || !g) { if (f) fclose(f); if (g) fclose(g); return 0; }
    int same=1,c1,c2; do { c1=fgetc(f); c2=fgetc(g); if (c1!=c2) same=0; } while (same && c1!=EOF);
    fclose(f); fclose(g); return same;
}
static struct hr_collect *second; static int second_result=1;
static void second_collector(void) { second_result=hr_collect_save(second,NULL); }
static char *entry(const char *zip,const char *name)
{
    char p[4096]; FILE *f=fopen(map(zip,p),"rb"); assert(f); fseek(f,0,SEEK_END); long n=ftell(f); fseek(f,0,SEEK_SET);
    char *data=malloc((size_t)n); assert(data && fread(data,1,(size_t)n,f)==(size_t)n); fclose(f);
    ciukizip *z=NULL; assert(ciukizip_open_mem(&z,data,(size_t)n,NULL)==CIUKIZIP_OK);
    ciukizip_entry e; char *out=NULL;
    if (ciukizip_locate(z,name,1,&e)==CIUKIZIP_OK) { out=malloc(e.uncompressed_size+1); size_t got=0;
        assert(out && ciukizip_extract(z,NULL,out,e.uncompressed_size+1,&got)==CIUKIZIP_OK); out[got]=0; }
    ciukizip_close(z); free(data); return out;
}
static void other_collector(const char *path)
{
    char m[4096]; FILE *f=fopen(map(path,m),"wb"); assert(f);
    fputs("another collector's archive",f); fclose(f);
}
static unsigned cancel_phase;
static volatile int *media_cancel;
static void cancel_in_media(void) { assert(!*media_cancel);*media_cancel=1; }
enum cancel_point { CANCEL_STATE, CANCEL_FILESYSTEM, CANCEL_CLAIM_OPEN, CANCEL_CLAIM_COLLISION, CANCEL_CLAIM_CLOSE };
static enum cancel_point cancel_point;
static void cancel_in_claim_open(int fd)
{
    if((fd>=0)==(cancel_point==CANCEL_CLAIM_OPEN)){
        during_claim_open=NULL;cancel_in_media();
    }
}
static void media_step(void *ctx,unsigned item,unsigned items,uint64_t done,uint64_t total)
{
    (void)items;(void)done;(void)total;
    if (item==HR_PROGRESS_PUBLISHING) {
        media_cancel=ctx;
        if(cancel_point==CANCEL_STATE||cancel_point==CANCEL_FILESYSTEM){
            during_media_op=cancel_point==CANCEL_STATE?MEDIA_GET_STATE:MEDIA_GET_FILESYSTEM;
            during_media=cancel_in_media;
        }else if(cancel_point==CANCEL_CLAIM_CLOSE)during_claim_close=cancel_in_media;
        else during_claim_open=cancel_in_claim_open;
    }
}
static void final_step(void *ctx,unsigned item,unsigned items,uint64_t done,uint64_t total)
{
    (void)items;(void)done;(void)total;
    if (item==cancel_phase) *(volatile int *)ctx=1;
}
static uint32_t archive_crc(const char *path)
{
    char name[4096],b[1024];FILE *f=fopen(map(path,name),"rb");assert(f);
    uint32_t crc=0;size_t n;while((n=fread(b,1,sizeof(b),f)))crc=hr_crc32_update(crc,b,n);
    assert(!ferror(f));fclose(f);return crc;
}
int main(int argc,char **argv)
{
    assert(argc==2); root=argv[1];
    put("/system/logs/BOOT.LOG","Ciuki VMM F0 build 9\n[power] previous shutdown record=none replay=0\n[net] dhcp ip=10.0.0.7 owner=Rossi\n"
        "[smbios] version=2.3 vendor=\"IBM\" product=\"2647LG4\" version=\"1.0\" type1=1\n[desktop] logon IBM owner=IBM\n");
    put("/system/logs/BOOT1.LOG","Ciuki VMM F0 build 8\n[ata] count=1\n");
    put("/system/logs/BOOT.L01","[bootlog] segment seq=1 ms=5\n[display] mode_set result=0 owner=Rossi\n");
    put("/system/logs/CRASH0.TXT","CiukiOS crash sequence=1\nExecutable: /CiukiOS/Users/Rossi/Giochi/gioco.exe\nPID: 3 TID: 3\n");
    put("/system/logs/user/WCRASH0.TXT","CiukiOS crash sequence=2\n");
    put("/System/BUILD.TXT","schema=1\nsource_commit=unknown\n");
    put("/CiukiOS/Users/Rossi/Documents/x.txt","x");
    put("/CiukiOS/Users/Default/x.txt","x");
    put("/CiukiOS/Users/IBM/x.txt","x");   /* an account named like the hardware vendor */
    put("/mnt/f/.keep","");
    put("/mnt/c/.keep","");
    /* Round 3 (P1-2): programs under the program and system roots, a file
     * that is not a program, and this profile's installed-programs ledger. */
    put("/Programs/desktop","ELF");
    put("/Programs/readme.txt","not a program");
    put("/Program Files/Valve/hl.exe","MZ");
    put("/Games/Worms/WA.EXE","MZ");
    put("/Windows/System/opengl32.dll","MZ");
    /* Class audit (round 3): per-user folders inside the program and system
     * roots (Windows 98 keeps Desktop, Recent, Temp, ... in C:\WINDOWS): their
     * files are the user's and gain no provenance. */
    put("/Windows/Desktop/diario.exe","MZ");
    put("/Windows/Temp/preventivo.exe","MZ");
    put("/Windows/Profiles/Rossi/Desktop/segreto.exe","MZ");
    {
        static unsigned char own[600+272];
        memcpy(own,"CIUKOWN1",8); own[596]=1; snprintf((char *)own+600,260,"/mnt/e/Custom/Example/APP.EXE");
        put("/CiukiOS/Users/Rossi/AppData/Installations/example.own","");
        char p[4096]; FILE *f=fopen(map("/CiukiOS/Users/Rossi/AppData/Installations/example.own",p),"wb");
        assert(f && fwrite(own,1,sizeof(own),f)==sizeof(own) && !fclose(f));
    }
    put("/system/logs/CRASH1.TXT","CiukiOS crash sequence=3\nExecutable: hl.exe\nPID: 9 TID: 9\n");
    put("/system/logs/CRASH2.TXT","CiukiOS crash sequence=4\nExecutable: diario_privato.exe\nPID: 10 TID: 10\n");
    /* The sharing record (apps/netshare/share.h): computer, workgroup, a share. */
    {
        struct ns_config *c=calloc(1,sizeof(*c)); assert(c);
        snprintf(c->computer,sizeof(c->computer),"STUDIO-ROSSI"); snprintf(c->workgroup,sizeof(c->workgroup),"CASA");
        c->shares[0].present=1; snprintf(c->shares[0].name,sizeof(c->shares[0].name),"FotoMare");
        /* Both spellings: a native session reads /CiukiOS/System/Settings (fx-folderids). */
        static const char *const cfg[]={"/system/settings/sharing.cfg","/CiukiOS/System/Settings/sharing.cfg"};
        for (unsigned k=0;k<2;k++) {
            char p[4096]; put(cfg[k],""); FILE *f=fopen(map(cfg[k],p),"wb");
            assert(f && fwrite(c,1,sizeof(*c),f)==sizeof(*c) && !fclose(f));
        }
        free(c);
    }
    setenv("USERNAME","Rossi",1); setenv("USERPROFILE","/CiukiOS/Users/Rossi",1);
    struct hr_identity id; assert(!hr_collect_identity(&id));
    int user=0,computer=0,share=0,generic=0;
    for (unsigned i=0;i<id.count;i++) {
        user|=!strcmp(id.words[i].text,"Rossi"); computer|=!strcmp(id.words[i].text,"STUDIO-ROSSI");
        share|=!strcmp(id.words[i].text,"FotoMare")||!strcmp(id.words[i].text,"CASA"); generic|=!strcmp(id.words[i].text,"Default");
    }
    assert(user && computer && share && !generic);
#ifdef HR_ID_PROGRAMS
    {   /* Round 3 (P1-2): the names with provenance. */
        static const char *const want[]={"desktop","hl.exe","WA.EXE","opengl32.dll","APP.EXE",0};
        for (unsigned w=0;want[w];w++) { int found=0; for (unsigned i=0;i<id.program_count;i++) found|=!strcmp(id.programs[i],want[w]); assert(found); }
        for (unsigned i=0;i<id.program_count;i++) assert(strcmp(id.programs[i],"readme.txt") && strcmp(id.programs[i],"example.own"));
        for (unsigned i=0;i<id.program_count;i++)
            if (!strcmp(id.programs[i],"diario.exe") || !strcmp(id.programs[i],"preventivo.exe") || !strcmp(id.programs[i],"segreto.exe")) {
                fprintf(stderr,"a user's file gained provenance: %s\n",id.programs[i]); assert(!"per-user folders skipped by the program walk");
            }
    }
#endif
    unsetenv("USERPROFILE");   /* the rest: a layout-0 session (/system/logs) */
    /* The log service: machine logs, then the caller's own as ulog:. */
    struct hr_bundle_io io; hr_collect_io(&io);
    char leaf[64]; uint64_t bytes=0; unsigned machine=0,user_logs=0;
    for (unsigned i=0;!io.list(io.ctx,i,leaf,&bytes);i++) { if (!strncmp(leaf,"ulog:",5)) user_logs++; else machine++; }
    assert(machine==6 && user_logs==1);
    assert(!io.size(io.ctx,"log:BOOT.LOG",&bytes) && bytes>40);
    char buf[64]; size_t got=0; assert(!io.read(io.ctx,"log:BOOT.LOG",6,buf,4,&got) && got==4 && !memcmp(buf,"VMM ",4));
    assert(io.size(io.ctx,"log:BOOT2.LOG",&bytes)==-ENOENT && !io.size(io.ctx,"file:/System/BUILD.TXT",&bytes));
    /* fx-updatedist round 7: BASE.TXT (SYSTEM-only C:\SYSTEM\UPDATE) through the kernel's READ, also at an offset */
    assert(io.size(io.ctx,"update:BASE.TXT",&bytes)==-ENOENT);
    put("/system/update/BASE.TXT","0123456789abcdef\n");
    unsigned reads_before=update_reads;
    assert(!io.size(io.ctx,"update:BASE.TXT",&bytes) && bytes==17);
    assert(!io.read(io.ctx,"update:BASE.TXT",10,buf,4,&got) && got==4 && !memcmp(buf,"abcd",4));
    assert(!io.read(io.ctx,"update:BASE.TXT",17,buf,4,&got) && got==0);
    assert(update_reads==reads_before+3 && io.size(io.ctx,"update:FEEDSEQ.TXT",&bytes)==-EINVAL);
    { char rm[4096]; assert(!unlink(map("/system/update/BASE.TXT",rm))); }
    /* An older kernel (ENOSYS): the LOGS folder itself; no user scope. */
    log_service=0;
    machine=0; for (unsigned i=0;!io.list(io.ctx,i,leaf,&bytes);i++) { assert(strncmp(leaf,"ulog:",5)); machine++; }
    if (machine!=5) fprintf(stderr,"folder entries %u\n",machine);
    assert(machine==7 /* BOOT.LOG BOOT1.LOG BOOT.L01 CRASH0-2.TXT user/ */ && !io.size(io.ctx,"log:BOOT1.LOG",&bytes) && bytes==35);
    assert(io.size(io.ctx,"ulog:WCRASH0.TXT",&bytes)==-ENOENT);
    /* Not an administrator: the machine logs say EPERM, the rest is collected. */
    log_service=2;
    assert(io.size(io.ctx,"log:BOOT.LOG",&bytes)==-EPERM && !io.size(io.ctx,"file:/System/BUILD.TXT",&bytes));
    log_service=1;
    /* Prepare: Safe Mode from the boot flags, destinations, report and state. */
    struct hr_collect *c=calloc(1,sizeof(*c)); struct hr_native *n=calloc(1,sizeof(*n)); assert(c && n);
    hr_collect_prepare(c,n);
    assert(c->mode==HR_MODE_SAFE && !c->plan_error && c->report && c->state && strstr(c->state,"[hangdiag] previous_end=watchdog"));
    assert(c->dest_count>=1);
    /* Destinations are probed through /mnt/<x> on the target; here: build them as listed. */
    c->dest_count=2;
    c->dests[0]=(struct hr_dest){.drive=5,.kind=HR_DEST_USB,.generation=5,.free=900u*4096u,.free_known=1}; snprintf(c->dests[0].root,sizeof(c->dests[0].root),"/mnt/f");
    c->dests[1]=(struct hr_dest){.drive=2,.kind=HR_DEST_DRIVE,.free=10u*4096u,.free_known=1}; snprintf(c->dests[1].root,sizeof(c->dests[1].root),"/mnt/c");
    hr_collect_select(c,1);   /* 40 KB free: the compact collection */
    assert(c->level==HR_BUNDLE_COMPACT);
    assert(!hr_collect_save(c,NULL));
    char *compact=entry("/mnt/c/CIUKILOG.ZIP","HARDWARE/HWMANIFEST.JSON");
    assert(compact && strstr(compact,HR_MANIFEST_SCHEMA)); free(compact);
    hr_collect_select(c,0);
    assert(c->level==HR_BUNDLE_FULL && c->plan.boot_end[1]==HR_BOOT_FAILED);
    assert(!hr_collect_save(c,NULL) && strstr(c->saved_path,"/mnt/f/CIUKILOG.ZIP"));
    char p[4096]; struct stat st; assert(!temporaries("/mnt/f"));
    char *boot=entry("/mnt/f/CIUKILOG.ZIP","BOOT/BOOT.LOG"); assert(boot && strstr(boot,"[net] dhcp ip=<lan-ip>") && !strstr(boot,"Rossi")); free(boot);   /* round 4: owner= is no [net] key */
    char *crash=entry("/mnt/f/CIUKILOG.ZIP","CRASH/CRASH0.TXT"); assert(crash && strstr(crash,"Executable: <path>/gioco.exe") && !strstr(crash,"Rossi") && !strstr(crash,"Giochi")); free(crash);   /* round 4: outside the roots */
    char *ucrash=entry("/mnt/f/CIUKILOG.ZIP","CRASH/USER-WCRASH0.TXT"); assert(ucrash); free(ucrash);
    /* Round 3 (P1-2): installed and private programs keep their names without provenance. */
    char *kept=entry("/mnt/f/CIUKILOG.ZIP","CRASH/CRASH1.TXT"),*private=entry("/mnt/f/CIUKILOG.ZIP","CRASH/CRASH2.TXT");
#ifdef HR_ID_PROGRAMS
    assert(private && strstr(private,"Executable: diario_privato.exe"));
    assert(kept && strstr(kept,"Executable: hl.exe"));
#endif
    free(kept); free(private);
    char *hw=entry("/mnt/f/CIUKILOG.ZIP","HARDWARE/CIUKIREP.TXT"); assert(hw && !strstr(hw,"STUDIO"));   /* round 4: the computer name line is no report format */
    /* Round 2 (finding 5): the vendor stays; the same word as a name elsewhere does not. */
    assert(strstr(hw,"Vendor: IBM") && strstr(hw,"Product: 2647LG4") && !strstr(hw,"Owner: IBM")); free(hw);
    char *boot5=entry("/mnt/f/CIUKILOG.ZIP","BOOT/BOOT.LOG");
    assert(boot5 && strstr(boot5,"[smbios] version=2.3 vendor=\"IBM\" product=\"2647LG4\"") && strstr(boot5,"[desktop] ") && !strstr(boot5,"logon IBM") && !strstr(boot5,"owner=IBM")); free(boot5);   /* round 4: no such [desktop] format */
    char *state=entry("/mnt/f/CIUKILOG.ZIP","STATE/STATE.TXT"); assert(state && strstr(state,"safe_mode=1") && strstr(state,"(safe mode)")); free(state);
    char *manifest=entry("/mnt/f/CIUKILOG.ZIP","MANIFEST.TXT"); assert(manifest && strstr(manifest,"mode=safe mode")); free(manifest);
    /* The stick was replaced while writing: nothing published, the old archive kept, no temporary left. */
    struct stat before; assert(!stat(map("/mnt/f/CIUKILOG.ZIP",p),&before));
    generation=6; assert(hr_collect_save(c,NULL)==-ENODEV); generation=5;
    struct stat after; assert(!stat(map("/mnt/f/CIUKILOG.ZIP",p),&after) && after.st_size==before.st_size);
    assert(!temporaries("/mnt/f"));
    /* A full destination: ENOSPC, the temporary removed, the old archive kept. */
    write_budget=2000; assert(hr_collect_save(c,NULL)==-ENOSPC); write_budget=(size_t)-1;
    assert(!temporaries("/mnt/f"));
    assert(!stat(map("/mnt/f/CIUKILOG.ZIP",p),&after) && after.st_size==before.st_size);
    /* Cancel from the window: nothing published. */
    volatile int cancel=1; struct hr_bundle_progress prog={NULL,NULL,&cancel};
    assert(hr_collect_save(c,&prog)==-ECANCELED && !temporaries("/mnt/f"));
    /* Round 2 (review finding 6). Another program's CIUKILOG.TMP is never
     * truncated, renamed or removed. */
    put("/mnt/f/CIUKILOG.TMP","another collector is writing this");
    assert(!hr_collect_save(c,NULL));
    char *other=NULL; { FILE *f=fopen(map("/mnt/f/CIUKILOG.TMP",p),"rb"); assert(f); char b[64]={0}; assert(fread(b,1,sizeof(b)-1,f)>0); fclose(f); other=strdup(b); }
    assert(!strcmp(other,"another collector is writing this")); free(other);
    assert(!unlink(map("/mnt/f/CIUKILOG.TMP",p)));
    /* Two collector windows at once: the second saves while the first is
     * still writing. Both use their own temporary; the published archive is
     * complete and no temporary is left behind. */
    second=calloc(1,sizeof(*second)); assert(second); memcpy(second,c,sizeof(*c));
    during_write=second_collector; second_result=1;
    assert(!hr_collect_save(c,NULL) && !second_result);
    char *again=entry("/mnt/f/CIUKILOG.ZIP","MANIFEST.TXT"); assert(again && strstr(again,"mode=safe mode")); free(again);
    assert(!temporaries("/mnt/f"));
    /* A destination that refuses to replace (rename EEXIST, then EIO): the
     * earlier archive is never deleted, on FAT or elsewhere. */
    assert(!stat(map("/mnt/f/CIUKILOG.ZIP",p),&before));
    put("/mnt/f/KEEP.ZIP",""); { char q[4096]; FILE *f=fopen(map("/mnt/f/CIUKILOG.ZIP",p),"rb"),*g=fopen(map("/mnt/f/KEEP.ZIP",q),"wb"); int ch;
      while ((ch=fgetc(f))!=EOF) fputc(ch,g); fclose(f); fclose(g); }
    rename_mode=1;
    assert(hr_collect_save(c,NULL)<0 && same_file("/mnt/f/CIUKILOG.ZIP","/mnt/f/KEEP.ZIP") && !temporaries("/mnt/f"));
    filesystem_f="NTFS";
    assert(hr_collect_save(c,NULL)<0 && same_file("/mnt/f/CIUKILOG.ZIP","/mnt/f/KEEP.ZIP") && !temporaries("/mnt/f"));
    assert(stat(map("/mnt/f/CIUKIL01.ZIP",p),&st));   /* the reservation was ours and is gone */
    rename_mode=0;
    /* Not FAT (NTFS, a share, no answer): no replacement. Round 4
     * (review-testerlogs-3 finding 10, lead decision): the final name is
     * created exclusively first, then the completed temporary is renamed
     * over that empty claim, its own: exactly one rename onto an empty ZIP. */
    visible_empty=0;
    assert(!hr_collect_save(c,NULL) && strstr(c->saved_path,"/mnt/f/CIUKIL01.ZIP") && same_file("/mnt/f/CIUKILOG.ZIP","/mnt/f/KEEP.ZIP"));
    assert(visible_empty==1);
    char *next=entry("/mnt/f/CIUKIL01.ZIP","MANIFEST.TXT"); assert(next); free(next);
    filesystem_f=NULL;
    assert(!hr_collect_save(c,NULL) && strstr(c->saved_path,"/mnt/f/CIUKIL02.ZIP") && !temporaries("/mnt/f"));
    /* Round 4 (finding 10): another collector publishes CIUKIL03.ZIP between
     * this one's check and its claim: the claim fails (EEXIST), this one
     * takes CIUKIL04.ZIP, the other archive is intact. */
    filesystem_f="NTFS"; on_claim=other_collector;
    assert(!hr_collect_save(c,NULL) && strstr(c->saved_path,"/mnt/f/CIUKIL04.ZIP") && !on_claim);
    { FILE *f=fopen(map("/mnt/f/CIUKIL03.ZIP",p),"rb"); char b[32]={0}; assert(f && fread(b,1,sizeof(b)-1,f)>0); fclose(f); assert(!strcmp(b,"another collector's archive")); }
    /* Round 4 (lead item): leftovers of an interrupted collection (an old
     * CIUKxxxx.TMP, an old empty claim) are removed at the next save; a
     * fresh temporary (a collection still writing) and complete archives
     * are not. */
    put("/mnt/f/CIUK1A2B.TMP","interrupted"); put("/mnt/f/CIUKIL07.ZIP",""); put("/mnt/f/CIUK3C4D.TMP","still writing");
    { struct timeval old[2]={{time(NULL)-3600,0},{time(NULL)-3600,0}};
      assert(!utimes(map("/mnt/f/CIUK1A2B.TMP",p),old) && !utimes(map("/mnt/f/CIUKIL07.ZIP",p),old)); }
    assert(!hr_collect_save(c,NULL) && c->stale_removed==2);
    assert(stat(map("/mnt/f/CIUK1A2B.TMP",p),&st) && stat(map("/mnt/f/CIUKIL07.ZIP",p),&st) && !stat(map("/mnt/f/CIUK3C4D.TMP",p),&st));
    assert(!stat(map("/mnt/f/CIUKIL03.ZIP",p),&st) && st.st_size>0);
    assert(!unlink(map("/mnt/f/CIUK3C4D.TMP",p)));
    filesystem_f="FAT32";
    assert(!hr_collect_save(c,NULL) && strstr(c->saved_path,"/mnt/f/CIUKILOG.ZIP") && !temporaries("/mnt/f"));
    free(second);
    /* An unavailable generated record remains a partial collection: the
     * archive is published with the same missing-entry accounting and note. */
    c->manifest_error=-ENOMEM;
    assert(!hr_collect_save(c,NULL) && c->result.missing);
    char *missing=entry("/mnt/f/CIUKILOG.ZIP","HARDWARE/HWMANIFEST.JSON");
    assert(missing && strstr(missing,"Not collected: error")); free(missing);
    c->manifest_error=0;
    assert(!hr_collect_save(c,NULL));
    /* Production formatter -> production scrubber -> ZIP -> sync -> publish,
     * including generated entries after the last input reached 100%. */
    assert(!hr_format(&n->source,c->report,HR_TEXT_MAX,&c->report_length));
    for (unsigned mode=HR_MODE_DESKTOP;mode<=HR_MODE_SAFE;mode++) {
        c->mode=mode;hr_collect_select(c,0);assert(!hr_collect_save(c,NULL));
        char *real=entry(c->saved_path,"HARDWARE/CIUKIREP.TXT");
        assert(real && strstr(real,"[CPU]") && strstr(real,"[Memory map]"));free(real);
    }
    uint32_t previous=archive_crc(c->saved_path);
    /* The medium disappears during central-directory output or during sync.
     * Neither path may replace the previous complete ZIP or leak a temporary. */
    fail_central=1;assert(hr_collect_save(c,NULL)==-ENODEV);fail_central=0;
    assert(!temporaries("/mnt/f") && archive_crc(c->saved_path)==previous);
    during_sync=remove_at_sync;assert(hr_collect_save(c,NULL)==-ENODEV);generation=5;
    assert(!temporaries("/mnt/f") && archive_crc(c->saved_path)==previous);
    const unsigned phases[]={HR_PROGRESS_FINALISING,HR_PROGRESS_SYNCING,HR_PROGRESS_PUBLISHING};
    for (unsigned i=0;i<3;i++) {
        cancel=0;cancel_phase=phases[i];
        struct hr_bundle_progress final_progress={(void *)&cancel,final_step,&cancel};
        assert(hr_collect_save(c,&final_progress)==-ECANCELED);
        assert(!temporaries("/mnt/f") && archive_crc(c->saved_path)==previous);
    }
    /* fx-isocollect R2/R3: Esc during the final state/filesystem query or
     * a non-FAT name claim (successful open, collision, close). No rename,
     * old ZIP unchanged, no temporary or empty claim left on any filesystem.
     * A failed filesystem query must not bypass cancellation via fallback. */
    const char *filesystems[]={"FAT32","NTFS",NULL};
    for (unsigned mode=HR_MODE_DESKTOP;mode<=HR_MODE_SAFE;mode++) {
        c->mode=mode;
        for(unsigned fs=0;fs<3;fs++)for(cancel_point=CANCEL_STATE;cancel_point<=CANCEL_CLAIM_CLOSE;cancel_point++){
            if(!fs&&cancel_point>=CANCEL_CLAIM_OPEN)continue; /* FAT needs no claim. */
            filesystem_f=filesystems[fs];cancel=0;
            unsigned before=rename_calls,claimed=claim_attempts,count=archives("/mnt/f");
            struct hr_bundle_progress media_progress={(void *)&cancel,media_step,&cancel};
            assert(hr_collect_save(c,&media_progress)==-ECANCELED && cancel);
            assert(!during_media && !during_claim_open && !during_claim_close && claim_fd<0);
            assert(rename_calls==before && !temporaries("/mnt/f") && archives("/mnt/f")==count);
            assert(archive_crc(c->saved_path)==previous && same_file("/mnt/f/CIUKILOG.ZIP",c->saved_path));
            if(cancel_point<=CANCEL_FILESYSTEM)assert(claim_attempts==claimed);
            if(cancel_point==CANCEL_CLAIM_COLLISION)assert(claim_attempts==claimed+1);
        }
    }
    filesystem_f="FAT32";
    cancel=0;assert(!hr_collect_save(c,NULL));
    hr_collect_free(c); free(c); free(n);
    puts("PASS collect adapter: log service and ulog listing, older-kernel folder fallback, EPERM for a non-administrator, names from accounts/sharing, Safe Mode, compact on a small destination, atomic save, medium change, full disk, cancel");
    puts("PASS collect adapter round 2: exclusive per-collection temporary, another program's CIUKILOG.TMP untouched, two collectors at once, refused replacement keeps the old archive, no replacement off FAT (next free CIUKILnn.ZIP)");
    puts("PASS collect adapter round 3: off FAT the completed temporary takes the next free name with one rename, programs with provenance from the roots and the ledger, program names kept without provenance");
    puts("PASS collect adapter round 4: off FAT the final name claimed exclusively before the rename (a name another collector took is skipped, its archive intact), stale temporaries and empty claims removed, fresh ones kept");
    puts("PASS isocollect round 3: desktop/Safe cancellation during media state/filesystem query and claim open/collision/close, no rename or leaked temporary/claim, previous ZIP intact");
    return 0;
}
