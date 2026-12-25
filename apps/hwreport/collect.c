/* SPDX-License-Identifier: MIT
 * fx-testerlogs: the running system's side of "Collect logs for CiukiOS".
 * Sources: the SYSTEM log service (sec-sysvc, Event Viewer model: an
 * administrator reads the LOGS folder, folder ID 64), the caller's own
 * logs (crash reports), files by path; ENOSYS/ENODEV fall back to the files
 * themselves, as native.c does for the report. Nothing here writes outside
 * the destination the tester chose. */
#include "collect.h"
#include "hwmanifest.h"
#include "l10n.h"
#include <ciuki/devices.h>
#include <ciuki/display.h>
#include <ciuki/media.h>
#include <ciuki/net.h>
#include <ciuki/recovery.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>
#include "../../sdk/private/machine_folders.h"
#include "../netshare/share.h"   /* the private sharing settings record: computer, workgroup, shares */

/* ---- sources ---- */
static int file_path(const char *source,char *out,size_t cap)
{
    const char *name=NULL; int n=-1;
    if (!strncmp(source,"file:/",6)) n=snprintf(out,cap,"%s",source+5);
    else if (!strncmp(source,"log:",4)) { name=source+4; char legacy[128]; snprintf(legacy,sizeof(legacy),"/system/logs/%s",name);
        char spelled[128]; n=snprintf(out,cap,"%s",ciuki_logs_path(legacy,spelled,sizeof(spelled))); }
    else return -EINVAL;
    if (n<0 || (size_t)n>=cap || strstr(out,"..")) return -ENAMETOOLONG;
    return 0;
}
static int service(const char *source,unsigned *scope,const char **name)
{
    if (!strncmp(source,"log:",4)) { *scope=CIUKI_SYSTEM_LOG_MACHINE; *name=source+4; return 1; }
    if (!strncmp(source,"ulog:",5)) { *scope=CIUKI_SYSTEM_LOG_USER; *name=source+5; return 1; }
    return 0;
}
/* fx-updatedist round 7: "update:<name>", a file of C:\SYSTEM\UPDATE (BASE.TXT), which only SYSTEM opens; the
 * kernel reads it for the session (op UPDATE_CACHE READ, from its start: offset+cap bytes at most 64 KB). */
static int update_read(const char *name,uint64_t offset,void *buf,size_t cap,size_t *got,uint64_t *total)
{
    *got=0; *total=0;
    if (offset>=CIUKI_UPDATE_CACHE_FEED_MAX && cap) return -EINVAL;
    size_t want=(size_t)offset+cap; if (want>CIUKI_UPDATE_CACHE_FEED_MAX) want=CIUKI_UPDATE_CACHE_FEED_MAX; if (!want) want=1;
    char *tmp=malloc(want); if (!tmp) return -ENOMEM;
    size_t held=0; uint32_t size=0;
    int e=ciuki_update_read(name,tmp,want,&held,&size,NULL) ? -errno : 0;
    if (!e) {
        *total=size;
        if (cap && offset<held) { size_t n=held-(size_t)offset; if (n>cap) n=cap; memcpy(buf,tmp+offset,n); *got=n; }
    }
    free(tmp);
    return e;
}
static int io_size(void *ctx,const char *source,uint64_t *bytes)
{
    (void)ctx; unsigned scope; const char *name; *bytes=0;
    if (!strncmp(source,"update:",7)) { size_t got=0; return update_read(source+7,0,NULL,0,&got,bytes); }
    if (service(source,&scope,&name)) {
        size_t got=0; uint32_t total=0; char probe;
        if (!ciuki_system_log_read(scope,name,0,&probe,0,&got,&total)) { *bytes=total; return 0; }
        if (errno!=ENOSYS && errno!=ENODEV) return -errno;
        if (scope==CIUKI_SYSTEM_LOG_USER) return -ENOENT;
    }
    char path[256]; int e=file_path(source,path,sizeof(path)); if (e) return e;
    struct stat st; if (stat(path,&st)) return -errno;
    if (!S_ISREG(st.st_mode)) return -ENOENT;
    *bytes=(uint64_t)st.st_size; return 0;
}
static int io_read(void *ctx,const char *source,uint64_t offset,void *buf,size_t cap,size_t *got)
{
    (void)ctx; unsigned scope; const char *name; *got=0;
    if (offset>UINT32_MAX) return -EINVAL;
    if (!strncmp(source,"update:",7)) { uint64_t total=0; return update_read(source+7,offset,buf,cap,got,&total); }
    if (service(source,&scope,&name)) {
        size_t want=cap>CIUKI_SYSTEM_LOG_DATA_MAX ? CIUKI_SYSTEM_LOG_DATA_MAX : cap; uint32_t total=0;
        if (!ciuki_system_log_read(scope,name,(uint32_t)offset,buf,want,got,&total)) return 0;
        if (errno!=ENOSYS && errno!=ENODEV) return -errno;
        if (scope==CIUKI_SYSTEM_LOG_USER) return -ENOENT;
    }
    char path[256]; int e=file_path(source,path,sizeof(path)); if (e) return e;
    int fd=open(path,O_RDONLY|O_CLOEXEC); if (fd<0) return -errno;
    ssize_t n;
    do n=pread(fd,buf,cap,(off_t)offset); while (n<0 && errno==EINTR);
    e=n<0 ? -errno : 0;
    close(fd);
    if (!e) *got=(size_t)n;
    return e;
}
/* The machine LOGS folder first, then the caller's own logs as "ulog:".
 * The bundle lists from index 0 upwards, once per plan. */
enum { LIST_UNKNOWN, LIST_SERVICE, LIST_FILES, LIST_USER };
static unsigned list_mode, machine_count; static int user_done;
static int list_files(unsigned index,char leaf[64],uint64_t *bytes)
{
    char spelled[128]; const char *folder=ciuki_logs_path("/system/logs",spelled,sizeof(spelled));
    DIR *d=opendir(folder); if (!d) return -ENOENT;
    unsigned at=0; struct dirent *e; int found=-ENOENT;
    while (found && (e=readdir(d))) {
        if (e->d_name[0]=='.' || at++!=index) continue;
        char path[256]; struct stat st;
        snprintf(path,sizeof(path),"%s/%s",folder,e->d_name);
        snprintf(leaf,64,"%s",e->d_name);
        *bytes=!stat(path,&st) && S_ISREG(st.st_mode) ? (uint64_t)st.st_size : 0;
        found=0;
    }
    closedir(d); return found;
}
static int io_list(void *ctx,unsigned index,char leaf[64],uint64_t *bytes)
{
    (void)ctx;
    if (!index) { list_mode=LIST_UNKNOWN; machine_count=0; user_done=0; }
    char name[CIUKI_SYSTEM_LOG_NAME_MAX]; uint32_t total=0;
    if (list_mode==LIST_UNKNOWN || list_mode==LIST_SERVICE) {
        if (!ciuki_system_log_list(CIUKI_SYSTEM_LOG_MACHINE,index,name,&total)) {
            list_mode=LIST_SERVICE; machine_count=index+1; snprintf(leaf,64,"%s",name); *bytes=total; return 0;
        }
        /* An older kernel or no managed system volume: the folder itself. */
        list_mode=list_mode==LIST_UNKNOWN && (errno==ENOSYS || errno==ENODEV) ? LIST_FILES : LIST_USER;
    }
    if (list_mode==LIST_FILES) {
        if (!list_files(index,leaf,bytes)) { machine_count=index+1; return 0; }
        list_mode=LIST_USER;
    }
    if (user_done || index<machine_count) return -ENOENT;
    if (!ciuki_system_log_list(CIUKI_SYSTEM_LOG_USER,index-machine_count,name,&total)) {
        snprintf(leaf,64,"ulog:%s",name); *bytes=total; return 0;
    }
    user_done=1; return -ENOENT;
}
void hr_collect_io(struct hr_bundle_io *io)
{ *io=(struct hr_bundle_io){NULL,io_size,io_read,io_list}; }

/* ---- the names to remove ---- */
static void folder_names(struct hr_identity *id,const char *path)
{
    DIR *d=opendir(path); if (!d) return;
    struct dirent *e;
    while ((e=readdir(d))) if (e->d_name[0]!='.') (void)hr_identity_add(id,HR_ID_USER,e->d_name);
    closedir(d);
}
/* ---- the programs with provenance (round 3, review-testerlogs-2 P1-2) ----
 * A program or module name stays in the archive only when its file lies
 * under the program or system roots (native-layout-contract.md machine
 * folders, both spellings) or the installed-programs ledger lists it (the
 * Add/Remove Programs ownership records of this profile). The walk is
 * bounded: depth 3, PROGRAM_WALK entries in all; what it does not reach is
 * replaced, never kept. It never enters a profile root or a per-user folder
 * (hr_program_folder_skip: /Windows/Profiles, /Windows/Desktop, ...). */
#define PROGRAM_WALK 6144u
static const char *const program_roots[]={"/Programs","/Program Files","/Games","/Windows","/System","/CiukiOS/Programs",
    "/CiukiOS/System","/CiukiOS/Program Files",0};
static void program_walk(struct hr_identity *id,const char *folder,unsigned depth,unsigned *budget)
{
    DIR *d=opendir(folder); if (!d) return;
    struct dirent *e;
    while (*budget && (e=readdir(d))) {
        if (e->d_name[0]=='.') continue;
        (*budget)--;
        char path[320]; struct stat st;
        if (snprintf(path,sizeof(path),"%s/%s",folder,e->d_name)>=(int)sizeof(path) || stat(path,&st)) continue;
        if (S_ISDIR(st.st_mode)) { if (depth && !hr_program_folder_skip(e->d_name)) program_walk(id,path,depth-1,budget); }
        else if (S_ISREG(st.st_mode)) (void)hr_identity_program(id,e->d_name);
    }
    closedir(d);
}
static void program_ledger(struct hr_identity *id,const char *profile)
{
    char folder[256];
    if (!profile || snprintf(folder,sizeof(folder),"%s/AppData/Installations",profile)>=(int)sizeof(folder)) return;
    DIR *d=opendir(folder); if (!d) return;
    struct dirent *e; unsigned records=0;
    void *buf=malloc(600u+1024u*272u);
    while (buf && records<64 && (e=readdir(d))) {
        size_t k=strlen(e->d_name);
        if (k<5 || strcmp(e->d_name+k-4,".own")) continue;
        char path[320]; if (snprintf(path,sizeof(path),"%s/%s",folder,e->d_name)>=(int)sizeof(path)) continue;
        FILE *f=fopen(path,"rb"); if (!f) continue;
        size_t n=fread(buf,1,600u+1024u*272u,f); fclose(f);
        (void)hr_identity_programs_own(id,buf,n); records++;
    }
    free(buf); closedir(d);
}
/* Round 4 (lead item): the programs Add/Remove Programs lists from
 * HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall (Windows 98
 * Resource Kit ch. 31, wrkc31_10.htm, the Install/Uninstall list): uninstall.c reads it
 * through the Win32 registry service in the real build; host builds have no
 * registry client (NULL: not read, counted in program_overflow). */
__attribute__((weak)) int hr_collect_uninstall(struct hr_identity *);
void hr_collect_programs(struct hr_identity *id)
{
    unsigned budget=PROGRAM_WALK;
    for (unsigned i=0;program_roots[i];i++) program_walk(id,program_roots[i],3,&budget);
    if (!budget) id->program_overflow++;
    program_ledger(id,getenv("USERPROFILE"));
    if (!hr_collect_uninstall || hr_collect_uninstall(id)<0) id->program_overflow++;
}
/* The folder an Uninstall entry names (InstallLocation): its program
 * files, one level, bounded like the walk above. */
void hr_collect_program_folder(struct hr_identity *id,const char *folder)
{
    unsigned budget=256;
    if (folder && *folder) program_walk(id,folder,1,&budget);
}
int hr_collect_identity(struct hr_identity *id)
{
    memset(id,0,sizeof(*id));
    static const char *const env[]={"USERNAME","USER","LOGNAME",0};
    for (unsigned i=0;env[i];i++) { const char *v=getenv(env[i]); if (v) (void)hr_identity_add(id,HR_ID_USER,v); }
    const char *profile=getenv("USERPROFILE");
    if (profile) { const char *leaf=strrchr(profile,'/'); if (leaf && leaf[1]) (void)hr_identity_add(id,HR_ID_USER,leaf+1); }
    /* Every account's profile folder (native layout: the account's exact spelling). */
    folder_names(id,"/CiukiOS/Users"); folder_names(id,"/Users");
    struct utsname u; if (!uname(&u)) (void)hr_identity_add(id,HR_ID_COMPUTER,u.nodename);
    /* The sharing settings: computer name, workgroup, description, share names. */
    char spelled[96]; FILE *f=fopen(ciuki_settings_path(NS_CONFIG,spelled,sizeof(spelled)),"rb");
    if (f) {
        struct ns_config *c=malloc(sizeof(*c));
        if (c && fread(c,1,sizeof(*c),f)==sizeof(*c)) {
            c->computer[sizeof(c->computer)-1]=0; c->workgroup[sizeof(c->workgroup)-1]=0; c->comment[sizeof(c->comment)-1]=0;
            (void)hr_identity_add(id,HR_ID_COMPUTER,c->computer);
            (void)hr_identity_add(id,HR_ID_NETWORK,c->workgroup);
            (void)hr_identity_add(id,HR_ID_NETWORK,c->comment);
            for (unsigned i=0;i<NS_SHARES;i++) if (c->shares[i].present) {
                c->shares[i].name[sizeof(c->shares[i].name)-1]=0; c->shares[i].comment[sizeof(c->shares[i].comment)-1]=0;
                (void)hr_identity_add(id,HR_ID_NETWORK,c->shares[i].name);
                (void)hr_identity_add(id,HR_ID_NETWORK,c->shares[i].comment);
            }
        }
        free(c); fclose(f);
    }
    hr_collect_programs(id);
    return 0;
}

/* ---- live states (STATE/STATE.TXT, English; filtered again by the bundle) ---- */
struct text { char *p; size_t n, cap; };
static void addf(struct text *t,const char *fmt,...) __attribute__((format(printf,2,3)));
static void addf(struct text *t,const char *fmt,...)
{
    if (t->n+1>=t->cap) return;
    va_list ap; va_start(ap,fmt); int k=vsnprintf(t->p+t->n,t->cap-t->n,fmt,ap); va_end(ap);
    if (k>0) t->n=(size_t)k>=t->cap-t->n ? t->cap-1 : t->n+(size_t)k;
}
static void live_state(struct hr_collect *c,const struct hr_native *n)
{
    size_t cap=16u*1024u; c->state=malloc(cap); if (!c->state) { c->state_error=-ENOMEM; return; }
    struct text t={c->state,0,cap}; c->state[0]=0;
    addf(&t,"CiukiOS live state at collection time (%s)\r\n\r\n",c->mode==HR_MODE_SAFE ? "safe mode" : "desktop"); /* l10n-ignore: archive text */
    struct utsname u;
    if (!uname(&u)) addf(&t,"[build] system=%s release=%s version=%s machine=%s\r\n",u.sysname,u.release,u.version,u.machine);
    struct ciuki_recovery_status r={0};
    if (!ciuki_recovery_status(&r))
        addf(&t,"[bootstat] flags=0x%x boot_flags=0x%08x safe_mode=%u disabled=0x%02x skipped=0x%02x newly_skipped=0x%02x request=0x%02x "
                "failures=%u blamed=0x%02x active=%u boots=%u completed=%u\r\n",r.flags,r.boot_flags,!!(r.boot_flags&CIUKI_BOOT_SAFE_MODE),
             r.disabled,r.skipped,r.newly_skipped,r.request,r.failures,r.blamed,r.active,r.boots,r.completed);
    else addf(&t,"[bootstat] unavailable error=%d\r\n",-errno);
    struct ciuki_hang_report h={0};
    if (!ciuki_hang_report(&h)) {
        static const char *const ends[]={"unknown","clean","watchdog","unclean"};
        h.text[sizeof(h.text)-1]=0;
        addf(&t,"[hangdiag] previous_end=%s flags=0x%x phase=%u event=%u lockups=%u stalls=%u summary=\"%s\"\r\n",
             h.end<4 ? ends[h.end] : "unknown",h.flags,h.phase,h.event,h.lockups,h.stalls,h.text);
    } else addf(&t,"[hangdiag] unavailable error=%d\r\n",-errno);
    if (n->source.display) {
        const struct ciuki_display_info *v=n->source.display;
        addf(&t,"[display] pci=%04x:%04x vbe=%x vram=%u mode=%ux%ux%u modes=%u\r\n",v->pci_vendor,v->pci_device,v->vbe_version,
             v->vram_bytes,v->width,v->height,v->bpp,v->mode_count);
    } else addf(&t,"[display] query unavailable\r\n");
    struct ciuki_display_recovery dr={.version=CIUKI_DISPLAY_RECOVERY_VERSION,.size=sizeof(dr)};
    if (!ciuki_display_recovery_query(&dr))
        addf(&t,"[display] recovery state=%u desktop_mode=%u current_mode=%u error=%d serial=%u\r\n",dr.state,dr.desktop_mode,dr.current_mode,dr.error,dr.serial);
    if (n->source.engine)
        addf(&t,"[accel] driver=%u capabilities=0x%x quarantined=%u generation=%u operations=%llu fallbacks=%llu\r\n",n->source.engine->driver,
             n->source.engine->capabilities,n->source.engine->quarantined,n->source.engine->generation,
             (unsigned long long)n->source.engine->operations,(unsigned long long)n->source.engine->fallbacks);
    if (n->source.network) {
        const struct ciuki_net_state *s=n->source.network; char driver[sizeof(s->driver)+1]; memcpy(driver,s->driver,sizeof(s->driver)); driver[sizeof(s->driver)]=0;
        char reason[sizeof(s->reason)+1]; memcpy(reason,s->reason,sizeof(s->reason)); reason[sizeof(s->reason)]=0;
        /* No address: the MAC and the IPv4 configuration are left out on purpose. */
        addf(&t,"[net] present=%u driver=%s link=%u state=%u reason=%s rx_frames=%llu tx_frames=%llu\r\n",s->present,driver,s->link,s->state,reason,
             (unsigned long long)s->rx_frames,(unsigned long long)s->tx_frames);
    } else addf(&t,"[net] no network interface state\r\n");
    if (n->source.devices) {
        const struct ciuki_devices_info *d=n->source.devices;
        addf(&t,"[devices] count=%u drivers=%u uptime_ms=%llu\r\n",d->count,d->driver_count,(unsigned long long)d->uptime_ms);
        for (unsigned i=0;i<d->count && i<64;i++) {
            const struct ciuki_device_record *x=&d->devices[i];
            if (x->class_id!=CIUKI_DEVICE_DISPLAY && x->class_id!=CIUKI_DEVICE_SOUND && x->class_id!=CIUKI_DEVICE_NETWORK) continue;
            char driver[sizeof(x->driver)+1]; memcpy(driver,x->driver,sizeof(x->driver)); driver[sizeof(x->driver)]=0;
            addf(&t,"[devices] class=%u %04x:%04x driver=%s state=%u flags=0x%x\r\n",x->class_id,x->vendor,x->device,driver[0] ? driver : "none",x->state,x->flags);
        }
    }
    c->state_length=t.n;
}

/* ---- destinations ---- */
static void destinations(struct hr_collect *c)
{
    c->dest_count=0;
    struct ciuki_media_state m={.version=CIUKI_MEDIA_VERSION,.size=sizeof(m)};
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC);
    int known=fd>=0 && !ciuki_devctl(fd,MEDIA_GET_STATE,&m,sizeof(m));
    for (unsigned i=0;i<26 && c->dest_count<HR_DESTS-1;i++) {
        char root[16]; struct stat st;
        snprintf(root,sizeof(root),"/mnt/%c",'a'+i);
        if (stat(root,&st) || !S_ISDIR(st.st_mode) || !(st.st_mode&0222)) continue;
        if (known && m.type[i]==CIUKI_MEDIA_OPTICAL) continue;
        struct hr_dest *d=&c->dests[c->dest_count++];
        memset(d,0,sizeof(*d)); snprintf(d->root,sizeof(d->root),"%s",root); d->drive=i;
        d->kind=known && m.type[i]==CIUKI_MEDIA_USB && (m.removable_mask&(1u<<i)) ? HR_DEST_USB : i<2 ? HR_DEST_FLOPPY : HR_DEST_DRIVE;
        if (known) d->generation=m.generation[i];
        struct ciuki_media_space sp={.version=CIUKI_MEDIA_VERSION,.size=sizeof(sp),.drive=i};
        if (fd>=0 && !ciuki_devctl(fd,MEDIA_GET_SPACE,&sp,sizeof(sp)) && sp.cluster_bytes && !(sp.flags&CIUKI_MEDIA_SPACE_COUNTING)) {
            d->free=(uint64_t)(sp.free_clusters>sp.total_clusters ? sp.total_clusters : sp.free_clusters)*sp.cluster_bytes; d->free_known=1;
        }
    }
    if (fd>=0) close(fd);
    /* My Documents (the profile's), or the shared Documents of a profile-less session. */
    const char *profile=getenv("USERPROFILE"); char documents[96]; struct stat st;
    if (!profile || snprintf(documents,sizeof(documents),"%s/Documents",profile)>=(int)sizeof(documents) ||
        stat(documents,&st) || !S_ISDIR(st.st_mode)) snprintf(documents,sizeof(documents),"/Documents");
    if (!stat(documents,&st) && S_ISDIR(st.st_mode)) {
        struct hr_dest *d=&c->dests[c->dest_count++];
        memset(d,0,sizeof(*d)); snprintf(d->root,sizeof(d->root),"%s",documents); d->drive=26; d->kind=HR_DEST_DOCUMENTS;
        for (unsigned i=0;i+1<c->dest_count;i++) if (c->dests[i].drive==2) { d->free=c->dests[i].free; d->free_known=c->dests[i].free_known; }
    }
    /* A USB stick first (the tester takes it to another computer), else Documents. */
    c->selected=c->dest_count ? c->dest_count-1 : 0;
    for (unsigned i=0;i<c->dest_count;i++) if (c->dests[i].kind==HR_DEST_USB) { c->selected=i; break; }
}
void hr_collect_select(struct hr_collect *c,unsigned dest)
{
    if (dest<c->dest_count) c->selected=dest;
    const struct hr_dest *d=c->dest_count ? &c->dests[c->selected] : NULL;
    c->level=HR_BUNDLE_FULL;
    c->plan_error=hr_bundle_plan(&c->io,c->mode,HR_BUNDLE_FULL,&c->plan);
    if (!c->plan_error && d && (d->kind==HR_DEST_FLOPPY || (d->free_known && d->free<c->plan.upper))) {
        c->level=HR_BUNDLE_COMPACT;
        c->plan_error=hr_bundle_plan(&c->io,c->mode,HR_BUNDLE_COMPACT,&c->plan);
    }
}
/* Round 2 (review finding 5): this computer's hardware identity strings
 * (SMBIOS system and BIOS, CPU, display adapter) are protected, so a known
 * name equal to one of them never replaces it in the report's
 * "Vendor: ..." lines; in log records the hardware fields of hardware
 * records are kept by record context (scrub.c K_HWID). */
static void protect(struct hr_identity *id,const char *text,size_t cap)
{
    char b[HR_ID_LEN]; size_t n=0;
    while (n<cap && n+1<sizeof(b) && text[n]) { b[n]=text[n]; n++; }
    b[n]=0; (void)hr_identity_protect(id,b);
}
static void protect_hardware(struct hr_identity *id,const struct hr_native *n)
{
    const struct ciuki_hardware_info *h=n->source.hardware;
    if (h) {
        protect(id,h->vendor,sizeof(h->vendor)); protect(id,h->product,sizeof(h->product));
        protect(id,h->bios_vendor,sizeof(h->bios_vendor)); protect(id,h->bios_version,sizeof(h->bios_version));
    }
    const struct ciuki_devices_info *d=n->source.devices;
    if (d) { protect(id,d->cpu_vendor,sizeof(d->cpu_vendor)); protect(id,d->cpu_brand,sizeof(d->cpu_brand)); }
    const struct ciuki_display_info *v=n->source.display;
    if (v) { protect(id,v->oem,sizeof(v->oem)); protect(id,v->vendor,sizeof(v->vendor)); protect(id,v->product,sizeof(v->product)); }
}
void hr_collect_prepare(struct hr_collect *c,struct hr_native *n)
{
    hr_collect_io(&c->io);
    (void)hr_collect_identity(&c->id);
    struct ciuki_recovery_status r={0};
    c->mode=!ciuki_recovery_status(&r) && (r.boot_flags&CIUKI_BOOT_SAFE_MODE) ? HR_MODE_SAFE : HR_MODE_DESKTOP;
    hr_native_collect(n);
    protect_hardware(&c->id,n);
    c->report=malloc(HR_TEXT_MAX);
    if (!c->report) c->report_error=-ENOMEM;
    else c->report_error=hr_format(&n->source,c->report,HR_TEXT_MAX,&c->report_length);
    c->manifest=malloc(HR_MANIFEST_MAX);
    if (!c->manifest) c->manifest_error=-ENOMEM;
    else c->manifest_error=hr_manifest_format(&n->source,c->manifest,HR_MANIFEST_MAX,&c->manifest_length);
    live_state(c,n);
    destinations(c);
    hr_collect_select(c,c->selected);
}
struct fd_sink { int fd; };
static int write_fd(void *ctx,const void *data,size_t n)
{
    struct fd_sink *s=ctx; const char *p=data;
    while (n) {
        ssize_t k=write(s->fd,p,n);
        if (k<0 && errno==EINTR) continue;
        if (k<=0) return k<0 ? -errno : -EIO;
        p+=k; n-=(size_t)k;
    }
    return 0;
}
static int same_medium(const struct hr_dest *d)
{
    if (d->kind!=HR_DEST_USB) return 0;
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC); if (fd<0) return -errno;
    struct ciuki_media_state m={.version=CIUKI_MEDIA_VERSION,.size=sizeof(m)};
    int e=ciuki_devctl(fd,MEDIA_GET_STATE,&m,sizeof(m)) ? -errno : 0;
    if (!e && (!(m.removable_mask&(1u<<d->drive)) || m.type[d->drive]!=CIUKI_MEDIA_USB || m.generation[d->drive]!=d->generation)) e=-ENODEV;
    close(fd); return e;
}
/* Round 2 (review finding 6). Each collection writes its own temporary
 * file, created exclusively (O_EXCL) under a fresh 8.3 name, so two
 * collector windows never share or truncate one file. Publication:
 *  - FAT12/16/32 (MEDIA_GET_FILESYSTEM): rename() over CIUKILOG.ZIP is one
 *    FAT_TX_RENAME_REPLACE transaction (posixpath.c rename_commit,
 *    fat.c fat_rename_replace): the previous archive is replaced only by a
 *    complete one, never removed first;
 *  - any other or unknown filesystem (NTFS removes the target before the
 *    rename, posixpath.c ro_rename_inner; network shares; no answer): no
 *    archive is ever replaced. Round 4 (review-testerlogs-3 finding 10,
 *    lead decision): the final name is created exclusively first (O_EXCL:
 *    CIUKILOG.ZIP, else CIUKIL01.ZIP ... CIUKIL99.ZIP, the next number when
 *    taken), so no other collection can publish under it; then the
 *    completed temporary is renamed over that empty reservation, which is
 *    this collection's own. CiukiOS has no rename that refuses an existing
 *    target (no RENAME_NOREPLACE, no link()), so the exclusive creation is
 *    the claim. A failed rename removes the reservation only while it is
 *    still empty (never an archive); an interrupted one is removed by the
 *    next collection (hr_collect_stale).
 * Every failure removes this collection's own temporary and nothing else. */
static unsigned temporary_serial;
static int create_temporary(const char *root,char *path,size_t cap)
{
    unsigned seed=(unsigned)getpid()*2654435761u ^ (unsigned)time(NULL) ^ (++temporary_serial*40503u);
    for (unsigned attempt=0;attempt<64;attempt++) {
        unsigned v=(seed+attempt*7919u)&0xffffu;
        if (snprintf(path,cap,"%s/CIUK%04X.TMP",root,v)>=(int)cap) return -ENAMETOOLONG;
        int fd=open(path,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);
        if (fd>=0) return fd;
        if (errno!=EEXIST) return -errno;
    }
    return -EEXIST;
}
static int fat_destination(const struct hr_dest *d)
{
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC); if (fd<0) return 0;
    struct ciuki_media_filesystem f={.version=CIUKI_MEDIA_VERSION,.size=sizeof(f),.drive=d->drive<26 ? d->drive : 2u};
    int fat=!ciuki_devctl(fd,MEDIA_GET_FILESYSTEM,&f,sizeof(f)) && !strncmp(f.name,"FAT",3);
    close(fd); return fat;
}
static int publish(const struct hr_dest *d,const char *temporary,char *final,size_t cap,
                   const struct hr_bundle_progress *progress)
{
    int fat=fat_destination(d);
    /* The media open/query/close may all wait. Cancel must still prevent
     * publication after they return, including an unknown filesystem. */
    if (progress && progress->cancel && *progress->cancel) return -ECANCELED;
    if (fat) {
        if (snprintf(final,cap,"%s/" HR_BUNDLE_FILE,d->root)>=(int)cap) return -ENAMETOOLONG;
        if (progress && progress->cancel && *progress->cancel) return -ECANCELED;
        return rename(temporary,final) ? -errno : 0;
    }
    for (unsigned k=0;k<100;k++) {
        int n=k ? snprintf(final,cap,"%s/CIUKIL%02u.ZIP",d->root,k) : snprintf(final,cap,"%s/" HR_BUNDLE_FILE,d->root);
        if (n<0 || n>=(int)cap) return -ENAMETOOLONG;
        int fd=open(final,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);
        if (fd<0) {
            int e=-errno;
            if (progress && progress->cancel && *progress->cancel) return -ECANCELED;
            if (e==-EEXIST) continue;   /* taken: the next number */
            return e;
        }
        close(fd);
        /* Claim creation and close can also block. A cancellation here
         * releases only our empty claim, using the failed-rename cleanup. */
        int e;
        if (progress && progress->cancel && *progress->cancel) e=-ECANCELED;
        else if (!rename(temporary,final)) return 0;
        else e=-errno;
        struct stat st;
        if (!stat(final,&st) && S_ISREG(st.st_mode) && !st.st_size) (void)unlink(final);   /* still the empty claim */
        return e;
    }
    return -EEXIST;
}
/* Round 4 (lead item): what an interrupted collection left on this
 * destination: CIUKxxxx.TMP temporaries and empty CIUKILOG.ZIP/CIUKILnn.ZIP
 * claims (never a complete archive: a ZIP holds at least its 22-byte end
 * record). Only files older than STALE_SECONDS (or dated more than a day in
 * the future: a clock that was reset): a collection still writing its own
 * is not touched. Returns how many were removed. */
#define STALE_SECONDS 900
int hr_collect_stale(const char *root,int64_t now)
{
    DIR *dir=opendir(root); if (!dir) return 0;
    struct dirent *e; int removed=0;
    while ((e=readdir(dir))) {
        const char *n=e->d_name; size_t k=strlen(n);
        int temporary=k==12 && !strncasecmp(n,"CIUK",4) && !strcasecmp(n+8,".TMP") && isxdigit((unsigned char)n[4]) &&
                      isxdigit((unsigned char)n[5]) && isxdigit((unsigned char)n[6]) && isxdigit((unsigned char)n[7]);
        int claim=k==12 && (!strcasecmp(n,HR_BUNDLE_FILE) || (!strncasecmp(n,"CIUKIL",6) && isdigit((unsigned char)n[6]) &&
                  isdigit((unsigned char)n[7]) && !strcasecmp(n+8,".ZIP")));
        if (!temporary && !claim) continue;
        char path[160]; struct stat st;
        if (snprintf(path,sizeof(path),"%s/%s",root,n)>=(int)sizeof(path) || stat(path,&st) || !S_ISREG(st.st_mode)) continue;
        if (claim && st.st_size) continue;
        int64_t age=now-(int64_t)st.st_mtime;
        if (age<STALE_SECONDS && age>-86400) continue;
        if (!unlink(path)) removed++;
    }
    closedir(dir);
    return removed;
}
int hr_collect_save(struct hr_collect *c,const struct hr_bundle_progress *progress)
{
    if (!c->dest_count) return c->saved=-ENODEV;
    if (c->plan_error) return c->saved=c->plan_error;
    const struct hr_dest *d=&c->dests[c->selected];
    char temporary[128], final[128];
    int e=same_medium(d); if (e) return c->saved=e;
    c->stale_removed=(unsigned)hr_collect_stale(d->root,(int64_t)time(NULL));
    int fd=create_temporary(d->root,temporary,sizeof(temporary)); if (fd<0) return c->saved=fd;
    struct fd_sink sink={fd}; struct hr_zip_sink zs={&sink,write_fd};
    struct hr_bundle_extra extras[3]={{"HARDWARE/CIUKIREP.TXT",c->report,c->report_length,c->report_error},
                                      {"STATE/STATE.TXT",c->state,c->state_length,c->state_error},
                                      {"HARDWARE/HWMANIFEST.JSON",c->manifest,c->manifest_length,c->manifest_error}};
    e=hr_bundle_write(&c->plan,&c->io,&c->id,extras,3,&zs,(int64_t)time(NULL),progress,&c->result);
    if (!e && progress && progress->step) progress->step(progress->ctx,HR_PROGRESS_SYNCING,c->plan.count,0,0);
    if (!e && progress && progress->cancel && *progress->cancel) e=-ECANCELED;
    if (!e && fsync(fd)) e=-errno;
    if (close(fd) && !e) e=-errno;
    /* Cancel pressed while the archive was synced: still nothing published. */
    if (!e && progress && progress->cancel && *progress->cancel) e=-ECANCELED;
    if (!e && progress && progress->step) progress->step(progress->ctx,HR_PROGRESS_PUBLISHING,c->plan.count,0,0);
    if (!e && progress && progress->cancel && *progress->cancel) e=-ECANCELED;
    if (!e) e=same_medium(d);
    if (!e && progress && progress->cancel && *progress->cancel) e=-ECANCELED;
    if (!e) e=publish(d,temporary,final,sizeof(final),progress);
    if (e) (void)unlink(temporary);
    else snprintf(c->saved_path,sizeof(c->saved_path),"%s",final);
    return c->saved=e;
}
void hr_collect_free(struct hr_collect *c) { free(c->report); free(c->state); free(c->manifest); c->report=c->state=c->manifest=NULL; }
