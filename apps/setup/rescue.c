/* SPDX-License-Identifier: MIT
 * Rescue never opens an ATA destination for write. The host boundary also
 * verifies USB FAT provenance on each write, including SETUP.STS. */
#include "setup.h"
#include "l10n.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
int st_usb_volume(const struct st_app *a)
{
    int found=-1;
    for (int i=0;i<a->volume_count;i++) {
        const struct st_volume *v=&a->volumes[i];
        if (!v->usb || (strcmp(v->fs,"FAT") && strcmp(v->fs,"FAT12") && strcmp(v->fs,"FAT16") && strcmp(v->fs,"FAT32"))) continue;
        if (found<0 || v->letter<a->volumes[found].letter) found=i;
    }
    return found;
}
static int target(struct st_app *a, char *result, size_t cap)
{
    if (!a->file) { snprintf(result,cap,_("Rescue stopped: not enough memory for the copy buffer.")); return -ENOMEM; }
    int i=st_usb_volume(a);
    if (i<0 || !a->volumes[i].writable || !a->h.write_file) {
        snprintf(result,cap,_("Insert a writable USB FAT volume, then try again.")); return -1;
    }
    return i;
}
/* Saves HARDWARE.TXT (Setup's own report: disks, partitions, verdict) and,
 * when the rescue page received the f9-07 report, CIUKIREP.TXT next to it, the
 * file name the f9-07 program and its documentation use. Both are kept
 * because they answer different questions; neither replaces the other. */
int st_save_report(struct st_app *a, char *result, size_t cap)
{
    int i=target(a,result,cap); if(i<0)return -1;
    char path[32]; snprintf(path,sizeof(path),"%c:\\HARDWARE.TXT",a->volumes[i].letter);
    int r=a->h.write_file(a->h.ctx,path,a->report,a->report_length);
    int second=0;
    if(!r && a->link_text && a->link_length){
        snprintf(path,sizeof(path),"%c:\\CIUKIREP.TXT",a->volumes[i].letter);
        r=a->h.write_file(a->h.ctx,path,a->link_text,a->link_length);
        second=1;
    }
    st_record(a,"[rescue] action=hardware_export result=%s files=%d",r?"failed":"ok",a->link_text&&a->link_length?2:1);
    if(r) snprintf(result,cap,second?_("HARDWARE.TXT was saved but CIUKIREP.TXT could not be (error %d)."):_("Cannot save the hardware report (error %d)."),-r);
    else if(a->link_text&&a->link_length) snprintf(result,cap,_("Hardware report saved to %c:\\CIUKIREP.TXT and %c:\\HARDWARE.TXT."),a->volumes[i].letter,a->volumes[i].letter);
    else snprintf(result,cap,_("Hardware report saved to %c:\\HARDWARE.TXT."),a->volumes[i].letter);
    return r;
}
static int rescue_copy(struct st_app *a, char *result, size_t cap)
{
    int i=target(a,result,cap); if(i<0)return -1;
    char usb=a->volumes[i].letter, source=0;
    time_t seconds=(time_t)(a->h.realtime?a->h.realtime(a->h.ctx):0);
    struct tm *date=gmtime(&seconds);char stamp[16],directory[64];
    if(!date || !strftime(stamp,sizeof(stamp),"%Y%m%d",date) || !a->h.make_dir){
        snprintf(result,cap,_("Cannot create the dated USB rescue directory."));return -ENOTSUP;
    }
    snprintf(directory,sizeof(directory),"%c:\\CIUKIOS-RESCUE-%s",usb,stamp);
    int made=a->h.make_dir(a->h.ctx,directory);
    if(made){snprintf(result,cap,made==-EEXIST?_("The dated rescue directory already exists; keep that export or use another USB volume."):_("Cannot create the USB rescue directory (error %d)."),-made);return made;}
    for(int d=0;d<a->disk_count;d++) if(a->disks[d].present && !a->disks[d].slot && !a->disks[d].unit)
        for(unsigned p=0;p<a->disks[d].part_count && p<ST_PARTS;p++)
            if(a->disks[d].parts[p].letter) {source=a->disks[d].parts[p].letter;break;}
    static const char *const files[]={"SETUP.LOG","HARDWARE.TXT","SETUP.STATE","BOOT.LOG"};
    unsigned copied=0, missing=0;
    for(unsigned k=0;k<sizeof(files)/sizeof(files[0]);k++) {
        char from[64],to[128]; size_t length=0; int r=-ENOENT;
        snprintf(to,sizeof(to),"%s\\%s",directory,files[k]);
        if(source) {
            snprintf(from,sizeof(from),"%c:\\SYSTEM\\%s%s",source,k==3?"LOGS\\":"",files[k]);
            if (a->h.copy_file) {
                r=a->h.copy_file(a->h.ctx,from,to,a->file,ST_FILE_BYTES);
                if(!r){copied++;continue;}
                if(r!=-ENOENT){snprintf(result,cap,_("Cannot copy %s (error %d)."),files[k],-r);return r;}
            } else r=a->h.read_file(a->h.ctx,from,a->file,ST_FILE_BYTES,&length);
        }
        /* Production streams large disk logs through this same fixed
         * buffer. Read-only test hosts may supply the bounded read fallback. */
        if(r==-ENOENT && k==0){length=setup_log_copy(&a->log,a->file,ST_FILE_BYTES);r=0;}
        if(r==-ENOENT && k==1){memcpy(a->file,a->report,a->report_length);length=a->report_length;r=0;}
        if(r==-ENOENT){missing++;continue;}
        if(r){snprintf(result,cap,_("Cannot read %s (error %d). %u logs saved."),files[k],-r,copied);return r;}
        snprintf(to,sizeof(to),"%s\\%s",directory,files[k]);
        r=a->h.write_file(a->h.ctx,to,a->file,length);
        if(r){snprintf(result,cap,_("Cannot copy %s to USB (error %d)."),files[k],-r);return r;}
        copied++;
    }
    snprintf(result,cap,_("%u logs copied to %s; %u unavailable. ATA disks were read only."),copied,directory,missing);
    return 0;
}

int st_rescue_copy(struct st_app *a,char *result,size_t cap)
{
    int r=rescue_copy(a,result,cap);
    st_record(a,"[rescue] action=logs_export result=%s",r?"failed":"ok");
    return r;
}

/* ---- fx-testerlogs: Collect logs for CiukiOS from the installed disk ----
 * The same collection as the desktop's (apps/hwreport/bundle.c, filtered
 * and zipped by the same code), read from the installed system's disk,
 * which Rescue never writes, and published as CIUKILOG.ZIP on the USB
 * volume only. Round 2 (review findings 7-9):
 *  - the archive is published only when complete (publish_file: temporary,
 *    sync, one rename), never written in place over an earlier one;
 *  - the sources are the machine logs, the held reports of profile-less
 *    sessions (LOGS\Users\u<uid>\), every profile's own crash reports
 *    (<profile>\Local Settings\Application Data\CiukiOS\Logs, sec-sysvc
 *    A1-10) and the raw boot status and black-box sectors a next boot would
 *    have replayed (hr_raw_records);
 *  - the tester's action exports nothing unfiltered (st_rescue_copy is not
 *    called from it). */
#include "../hwreport/bundle.h"
#include "../netshare/share.h"
#include <stdlib.h>
#include <strings.h>
#define RESCUE_FILE_MAX (4u * 1024u * 1024u)    /* a boot log is 2.75 MiB, a segment 2.625 MiB */
#define RESCUE_ZIP_MAX (32u * 1024u * 1024u)
#define RESCUE_LEAVES 192
#define RESCUE_PROFILES 32
static const char *const profile_roots[2]={"CiukiOS\\Users","Users"};
#define PROFILE_LOGS "Local Settings\\Application Data\\CiukiOS\\Logs"   /* l10n-ignore: on-disk folder names of the installed system */
struct rescue_io {
    struct st_app *a;
    char letter;
    int native;                 /* C:\CiukiOS\System\... (native layout) or C:\SYSTEM\... */
    char cached[HR_BUNDLE_SOURCE];
    char *cache; size_t cached_length; int cached_error;
    char (*names)[64];          /* list_dir scratch */
    char (*leaves)[96]; int leaf_count;
    struct { uint8_t root; char name[64]; } profiles[RESCUE_PROFILES]; int profile_count;
};
static int rescue_path(const struct rescue_io *r, const char *source, char *out, size_t cap)
{
    const char *rest; const char *prefix; char profile[160];
    if (!strncmp(source,"log:",4)) { rest=source+4; prefix=r->native ? "CiukiOS\\System\\Logs\\" : "SYSTEM\\LOGS\\"; }
    else if (!strncasecmp(source,"file:/System/",13)) { rest=source+13; prefix=r->native ? "CiukiOS\\System\\" : "SYSTEM\\"; }
    else if (!strncasecmp(source,"file:/Documents/",16)) { rest=source+16; prefix=r->native ? "CiukiOS\\Shared\\Documents\\" : "Documents\\"; }
    else if (!strncmp(source,"plog:",5)) {
        char *end=NULL; unsigned long k=strtoul(source+5,&end,10);
        if (!end || *end!=':' || k>=(unsigned long)r->profile_count) return -ENOENT;
        snprintf(profile,sizeof(profile),"%s\\%s\\" PROFILE_LOGS "\\",profile_roots[r->profiles[k].root],r->profiles[k].name);
        prefix=profile; rest=end+1;
    }
    else return -ENOENT;   /* the user scope ("ulog:") belongs to a running session */
    int n=snprintf(out,cap,"%c:\\%s%s",r->letter,prefix,rest);
    if (n<0 || (size_t)n>=cap || strstr(rest,"..")) return -ENAMETOOLONG;
    for (char *p=out+3;*p;p++) if (*p=='/') *p='\\';
    return 0;
}
static int rescue_load(struct rescue_io *r, const char *source)
{
    if (!strcmp(r->cached,source)) return r->cached_error;
    char path[256]; int e=rescue_path(r,source,path,sizeof(path));
    size_t length=0;
    if (!e) e=r->a->h.read_file(r->a->h.ctx,path,r->cache,RESCUE_FILE_MAX,&length);
    snprintf(r->cached,sizeof(r->cached),"%s",source); r->cached_length=e ? 0 : length; r->cached_error=e;
    return e;
}
static int rescue_size(void *ctx, const char *source, uint64_t *bytes)
{ struct rescue_io *r=ctx; int e=rescue_load(r,source); *bytes=e ? 0 : r->cached_length; return e; }
static int rescue_read(void *ctx, const char *source, uint64_t offset, void *buf, size_t cap, size_t *got)
{
    struct rescue_io *r=ctx; *got=0;
    int e=rescue_load(r,source); if (e) return e;
    if (offset>=r->cached_length) return 0;
    size_t n=r->cached_length-(size_t)offset; if (n>cap) n=cap;
    memcpy(buf,r->cache+offset,n); *got=n; return 0;
}
static int rescue_list(void *ctx, unsigned index, char leaf[64], uint64_t *bytes)
{
    struct rescue_io *r=ctx;
    if ((int)index>=r->leaf_count) return -ENOENT;
    if (strlen(r->leaves[index])>=64) { leaf[0]=0; *bytes=0; return 0; }
    snprintf(leaf,64,"%s",r->leaves[index]);
    char source[HR_BUNDLE_SOURCE]; snprintf(source,sizeof(source),"%s%s",strchr(leaf,':') ? "" : "log:",leaf);
    if (rescue_size(ctx,source,bytes)) *bytes=0;
    return 0;
}
static int crash_name(const char *name)
{
    const char *p=name; if (*p=='W' || *p=='w') p++;
    if (strncasecmp(p,"CRASH",5)) return 0;
    p+=5; if (*p<'0' || *p>'9') return 0;
    while (*p>='0' && *p<='9') p++;
    return !strcasecmp(p,".TXT");
}
static void leaf_add(struct rescue_io *r, const char *text)
{ if (r->leaf_count<RESCUE_LEAVES) snprintf(r->leaves[r->leaf_count++],96,"%s",text); }
/* The LOGS folder, its held reports and every profile's crash reports. */
static void rescue_sources(struct rescue_io *r)
{
    struct st_app *a=r->a; char path[256];
    snprintf(path,sizeof(path),"%c:\\%s",r->letter,r->native ? "CiukiOS\\System\\Logs" : "SYSTEM\\LOGS");
    int n=a->h.list_dir ? a->h.list_dir(a->h.ctx,path,r->names,128) : -ENOSYS;
    st_record(a,"[rescue] collect source=machine_logs entries=%d",n);
    for (int i=0;i<n;i++) leaf_add(r,r->names[i]);
    /* Held reports of sessions without a committed profile (user-security-kernel.md, LOG service). */
    char held[32][64]; int held_count=0;
    snprintf(path,sizeof(path),"%c:\\%s\\Users",r->letter,r->native ? "CiukiOS\\System\\Logs" : "SYSTEM\\LOGS");
    n=a->h.list_dir ? a->h.list_dir(a->h.ctx,path,r->names,128) : -ENOSYS;
    for (int i=0;i<n && held_count<32;i++) if ((r->names[i][0]=='u' || r->names[i][0]=='U') && strlen(r->names[i])==9) snprintf(held[held_count++],64,"%s",r->names[i]);
    for (int h=0;h<held_count;h++) {
        snprintf(path,sizeof(path),"%c:\\%s\\Users\\%s",r->letter,r->native ? "CiukiOS\\System\\Logs" : "SYSTEM\\LOGS",held[h]);
        int m=a->h.list_dir(a->h.ctx,path,r->names,128);
        st_record(a,"[rescue] collect source=held_logs folder=%d entries=%d",h,m);
        for (int i=0;i<m;i++) if (crash_name(r->names[i])) { char leaf[96]; snprintf(leaf,sizeof(leaf),"Users/%s/%s",held[h],r->names[i]); leaf_add(r,leaf); }
    }
    /* Each profile's own logs: only its crash reports (its browser and other logs stay private). */
    for (int k=0;k<2;k++) {
        snprintf(path,sizeof(path),"%c:\\%s",r->letter,profile_roots[k]);
        n=a->h.list_dir ? a->h.list_dir(a->h.ctx,path,r->names,64) : -ENOSYS;
        for (int i=0;i<n && r->profile_count<RESCUE_PROFILES;i++) {
            r->profiles[r->profile_count].root=(uint8_t)k;
            snprintf(r->profiles[r->profile_count].name,64,"%s",r->names[i]);
            r->profile_count++;
        }
    }
    for (int p=0;p<r->profile_count;p++) {
        snprintf(path,sizeof(path),"%c:\\%s\\%s\\" PROFILE_LOGS,r->letter,profile_roots[r->profiles[p].root],r->profiles[p].name);
        int m=a->h.list_dir(a->h.ctx,path,r->names,128);
        if (m==-ENOENT) continue;
        st_record(a,"[rescue] collect source=profile_logs profile=%d entries=%d",p,m);
        for (int i=0;i<m;i++) if (crash_name(r->names[i])) { char leaf[96]; snprintf(leaf,sizeof(leaf),"plog:%d:%s",p,r->names[i]); leaf_add(r,leaf); }
    }
}
static int system_part(const struct st_app *a, int *disk, int *part)
{
    for (int d=0;d<a->disk_count;d++) if (a->disks[d].present && !a->disks[d].slot && !a->disks[d].unit)
        for (unsigned p=0;p<a->disks[d].part_count && p<ST_PARTS;p++) if (a->disks[d].parts[p].letter) { *disk=d; *part=(int)p; return a->disks[d].parts[p].letter; }
    return 0;
}
static void rescue_identity(struct rescue_io *r, struct hr_identity *id)
{
    memset(id,0,sizeof(*id));
    struct st_app *a=r->a;
    char path[96];
    for (int p=0;p<r->profile_count;p++) (void)hr_identity_add(id,HR_ID_USER,r->profiles[p].name);
    /* The sharing settings: computer name, workgroup, description and shares. */
    snprintf(path,sizeof(path),"%c:\\%s",r->letter,r->native ? "CiukiOS\\System\\Settings\\SHARING.CFG" : "SYSTEM\\SETTINGS\\SHARING.CFG");
    size_t length=0;
    if (!a->h.read_file(a->h.ctx,path,r->cache,RESCUE_FILE_MAX,&length) && length==sizeof(struct ns_config)) {
        struct ns_config *c=(struct ns_config *)(void *)r->cache;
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
    /* Hardware identity strings a known name must not replace (bundle.h). */
    for (int d=0;d<a->disk_count;d++) if (a->disks[d].present) (void)hr_identity_protect(id,a->disks[d].model);
    r->cached[0]=0;   /* the cache buffer was used */
}
struct memory_sink { char *p; size_t n, cap; };
static int memory_write(void *ctx, const void *data, size_t n)
{
    struct memory_sink *s=ctx;
    if (n>RESCUE_ZIP_MAX-s->n) return -EFBIG;
    if (s->n+n>s->cap) {
        size_t cap=s->cap ? s->cap : 1024u*1024u;
        while (cap<s->n+n) cap*=2;
        if (cap>RESCUE_ZIP_MAX) cap=RESCUE_ZIP_MAX;
        char *p=realloc(s->p,cap); if (!p) return -ENOMEM;
        s->p=p; s->cap=cap;
    }
    memcpy(s->p+s->n,data,n); s->n+=n; return 0;
}
struct raw_ctx { struct st_app *a; unsigned disk; uint64_t start, count; };
static int raw_read(void *ctx, uint64_t sector, uint32_t count, void *buf)
{
    struct raw_ctx *x=ctx;
    if (sector+count>x->count) return -EINVAL;
    return x->a->h.read_sectors(x->a->h.ctx,x->disk,x->start+sector,count,buf);
}
int st_rescue_collect(struct st_app *a, char *result, size_t cap)
{
    int i=target(a,result,cap); if (i<0) return -1;
    char usb=a->volumes[i].letter;
    struct rescue_io *r=calloc(1,sizeof(*r));
    struct hr_bundle_plan *plan=malloc(sizeof(*plan));
    struct hr_identity *id=malloc(sizeof(*id));
    char *raw=malloc(HR_RAW_TEXT_MAX);
    if (r) { r->cache=malloc(RESCUE_FILE_MAX); r->names=calloc(128,sizeof(*r->names)); r->leaves=calloc(RESCUE_LEAVES,sizeof(*r->leaves)); }
    int e=0, d=0, part=0;
    struct memory_sink sink={0};
    if (!r || !plan || !id || !raw || !r->cache || !r->names || !r->leaves) { snprintf(result,cap,_("Not enough memory to collect the logs.")); e=-ENOMEM; goto out; }
    if (!a->h.publish_file) { snprintf(result,cap,_("Insert a writable USB FAT volume, then try again.")); e=-ENOTSUP; goto out; }
    r->a=a; r->letter=(char)system_part(a,&d,&part);
    if (!r->letter) { snprintf(result,cap,_("No installed CiukiOS disk was found: nothing to collect.")); e=-ENOENT; goto out; }
    char path[64]; snprintf(path,sizeof(path),"%c:\\CiukiOS\\System\\Logs",r->letter);
    r->native=a->h.list_dir && a->h.list_dir(a->h.ctx,path,r->names,128)>=0;
    rescue_sources(r);
    rescue_identity(r,id);
    struct hr_bundle_io io={r,rescue_size,rescue_read,rescue_list};
    e=hr_bundle_plan(&io,HR_MODE_RESCUE,HR_BUNDLE_FULL,plan);
    if (e) { snprintf(result,cap,_("The logs of the installed system cannot be listed (error %d)."),-e); goto out; }
    /* The raw records of the installed partition (never written). */
    size_t raw_length=0; int raw_error=-ENOSYS;
    if (a->h.read_sectors) {
        const struct st_disk *disk=&a->disks[d];
        struct raw_ctx x={a,(unsigned)(disk->slot*2u+disk->unit),disk->parts[part].start,disk->parts[part].count};
        struct hr_raw_io rio={&x,raw_read};
        raw_error=hr_raw_records(&rio,raw,HR_RAW_TEXT_MAX,&raw_length);
    }
    st_record(a,"[rescue] collect source=raw_records result=%d bytes=%u",raw_error,(unsigned)raw_length);
    /* Setup's own records: its hardware page, this session's log, and the
     * report the hardware program produced on this computer. */
    size_t log_length=setup_log_copy(&a->log,a->file,ST_FILE_BYTES);
    struct hr_bundle_extra extras[4]={{"HARDWARE/SETUPHW.TXT",a->report,a->report_length,0},
        {"HARDWARE/CIUKIREP.TXT",a->link_text,a->link_length,a->link_text && a->link_length ? 0 : -ENOENT},
        {"STATE/RAWRECORDS.TXT",raw,raw_length,raw_error},
        {"STATE/RESCUE.LOG",a->file,log_length,0}};
    struct hr_zip_sink zs={&sink,memory_write};
    struct hr_bundle_result res;
    e=hr_bundle_write(plan,&io,id,extras,4,&zs,a->h.realtime ? a->h.realtime(a->h.ctx) : 0,NULL,&res);
    if (!e) {
        char to[32]; snprintf(to,sizeof(to),"%c:\\%s",usb,HR_BUNDLE_FILE);
        e=a->h.publish_file(a->h.ctx,to,sink.p,sink.n);
        unsigned left=res.missing+res.failed+res.partial;
        if (e) snprintf(result,cap,_("Cannot save %s on the USB drive (error %d)."),to,-e);
        else if (left) snprintf(result,cap,_("Logs collected in %s (%u KB); %u parts could not be read, see MANIFEST.TXT."),to,(unsigned)((sink.n+1023)/1024),left);
        else snprintf(result,cap,_("Logs collected in %s (%u KB). Send this file to the CiukiOS team."),to,(unsigned)((sink.n+1023)/1024));
    } else snprintf(result,cap,e==-EFBIG ? _("The logs are too large for the rescue console (error %d).") : _("Collecting the logs failed (error %d)."),-e);
out:
    free(sink.p);
    st_record(a,"[rescue] action=collect_logs result=%s error=%d",e ? "failed" : "ok",e);
    if (r) { free(r->cache); free(r->names); free(r->leaves); }
    free(r); free(plan); free(id); free(raw);
    return e;
}
