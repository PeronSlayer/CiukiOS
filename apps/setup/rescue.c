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
 * because they answer different questions; neither replaces the other.
 * fx-testerlogs round 4 (lead item): both go through the same privacy
 * filter as CIUKILOG.ZIP (volume labels, names, addresses replaced; the
 * installed system's names and this computer's hardware strings known). */
static int filtered_report(struct st_app *a, const char *text, size_t n, char **out, size_t *length);
int st_save_report(struct st_app *a, char *result, size_t cap)
{
    int i=target(a,result,cap); if(i<0)return -1;
    char path[32]; snprintf(path,sizeof(path),"%c:\\HARDWARE.TXT",a->volumes[i].letter);
    char *clean=NULL; size_t clean_n=0;
    int r=filtered_report(a,a->report,a->report_length,&clean,&clean_n);
    if(!r) r=a->h.write_file(a->h.ctx,path,clean,clean_n);
    free(clean); clean=NULL;
    int second=0;
    if(!r && a->link_text && a->link_length){
        snprintf(path,sizeof(path),"%c:\\CIUKIREP.TXT",a->volumes[i].letter);
        r=filtered_report(a,a->link_text,a->link_length,&clean,&clean_n);
        if(!r) r=a->h.write_file(a->h.ctx,path,clean,clean_n);
        free(clean);
        second=1;
    }
    st_record(a,"[rescue] action=hardware_export result=%s files=%d filtered=1",r?"failed":"ok",a->link_text&&a->link_length?2:1);
    if(r) snprintf(result,cap,second?_("HARDWARE.TXT was saved but CIUKIREP.TXT could not be (error %d)."):_("Cannot save the hardware report (error %d)."),-r);
    else if(a->link_text&&a->link_length) snprintf(result,cap,_("Hardware report saved to %c:\\CIUKIREP.TXT and %c:\\HARDWARE.TXT."),a->volumes[i].letter,a->volumes[i].letter);
    else snprintf(result,cap,_("Hardware report saved to %c:\\HARDWARE.TXT."),a->volumes[i].letter);
    return r;
}
/* fx-testerlogs round 3 (lead decision on review-testerlogs-2): the raw
 * dated copy of the installed system's logs (st_rescue_copy, with its
 * copy_file and make_dir host operations) is retired; a tester build has
 * no unfiltered path. The Rescue page collects CIUKILOG.ZIP only. */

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
 *    called from it).
 * Round 3 (build/codex/review-testerlogs-2.md, findings P2-6 and P2-8 to
 * P2-12, and P1-2 on the installed disk):
 *  - the collection generates the Hardware Report itself (st_rescue_report_fetch)
 *    and protects its hardware values as the desktop does (CPU, display,
 *    disks, the report's SMBIOS and BIOS lines);
 *  - every source that cannot be listed (anything but absent) and every
 *    entry over a limit is named in MANIFEST.TXT (hr_bundle_plan_failed);
 *    unreadable crash reports are failed by the plan's probe;
 *  - program names keep their provenance from the installed disk's program
 *    and system roots and every profile's installed-programs ledger;
 *  - st_rescue_prepare / st_rescue_run split the work so the page shows the
 *    size estimate before writing, progress while writing and Cancel (app.c);
 *  - st_rescue_copy, the unfiltered raw copy, is retired. */
#include "../hwreport/bundle.h"
#include "../hwreport/textframe.h"   /* HR_LINK_MAX: the received Hardware Report */
#include "../netshare/share.h"
#include <stdlib.h>
#include <strings.h>
#define RESCUE_FILE_MAX (4u * 1024u * 1024u)    /* a boot log is 2.75 MiB, a segment 2.625 MiB */
#define RESCUE_ZIP_MAX (32u * 1024u * 1024u)
#define RESCUE_LEAVES 192
#define RESCUE_PROFILES 32
#define RESCUE_FAILS 24
#define RESCUE_WALK_NAMES 512u     /* names per folder of the program walk */
#define RESCUE_WALK_LISTS 160u     /* folders the program walk may list */
static const char *const profile_roots[2]={"CiukiOS\\Users","Users"};
#define PROFILE_LOGS "Local Settings\\Application Data\\CiukiOS\\Logs"   /* l10n-ignore: on-disk folder names of the installed system */
struct rescue_fail { char zip[24], source[48], note[40]; int error; };
struct rescue_io {
    struct st_app *a;
    char letter;
    int native;                 /* C:\CiukiOS\System\... (native layout) or C:\SYSTEM\... */
    char cached[HR_BUNDLE_SOURCE];
    char *cache; size_t cached_length; int cached_error;
    char (*names)[64];          /* list_dir scratch */
    char (*leaves)[96]; int leaf_count, leaves_over;
    struct { uint8_t root; char name[64]; } profiles[RESCUE_PROFILES]; int profile_count;
    /* Round 3 (P2-10): sources that could not be enumerated, for the manifest. */
    struct rescue_fail fails[RESCUE_FAILS]; int fail_count;
};
struct st_rescue_job {
    struct rescue_io *r;
    struct hr_bundle_plan *plan;
    struct hr_identity *id;
    struct hr_bundle_io io;
    char *raw; size_t raw_length; int raw_error;
    int report_error;
    char usb;
};
static void fail(struct rescue_io *r, const char *zip, const char *source, int error, const char *note)
{
    if (r->fail_count>=RESCUE_FAILS) return;
    struct rescue_fail *f=&r->fails[r->fail_count++];
    snprintf(f->zip,sizeof(f->zip),"%s",zip); snprintf(f->source,sizeof(f->source),"%s",source);
    snprintf(f->note,sizeof(f->note),"%s",note ? note : ""); f->error=error;
}
static int rescue_path(const struct rescue_io *r, const char *source, char *out, size_t cap)
{
    const char *rest; const char *prefix; char profile[160];
    if (!strncmp(source,"log:",4)) { rest=source+4; prefix=r->native ? "CiukiOS\\System\\Logs\\" : "SYSTEM\\LOGS\\"; }
    else if (!strncasecmp(source,"file:/System/",13)) { rest=source+13; prefix=r->native ? "CiukiOS\\System\\" : "SYSTEM\\"; }
    else if (!strncasecmp(source,"file:/Documents/",16)) { rest=source+16; prefix=r->native ? "CiukiOS\\Shared\\Documents\\" : "Documents\\"; }
    /* fx-updatedist round 8 (review r7 finding 3): "update:<name>", a file of the update folder (the running
     * system reads it through the kernel, op UPDATE_CACHE READ): C:\SYSTEM\UPDATE on both layouts (layout 1 pins
     * /System/Update and /CiukiOS/System/Update onto that physical folder). A plain name only. */
    else if (!strncmp(source,"update:",7)) {
        rest=source+7; prefix="SYSTEM\\UPDATE\\";
        if (!*rest || strpbrk(rest,"/\\:")) return -ENOENT;
    }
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
/* The listed size is a hint: the plan probes every crash report and reads
 * every segment's header, so a source that cannot be read is failed there
 * with its error (round 3, P2-8). */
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
{ if (r->leaf_count<RESCUE_LEAVES) snprintf(r->leaves[r->leaf_count++],96,"%s",text); else r->leaves_over++; }
static int list(struct rescue_io *r, const char *path, char (*names)[64], unsigned cap)
{ return r->a->h.list_dir ? r->a->h.list_dir(r->a->h.ctx,path,names,cap) : -ENOSYS; }
/* The LOGS folder, its held reports and every profile's crash reports.
 * Round 3 (P2-10): a folder that cannot be listed (anything but absent) and
 * the entries over the limits are recorded, never dropped silently. */
static void rescue_sources(struct rescue_io *r)
{
    struct st_app *a=r->a; char path[256];
    const char *logs=r->native ? "CiukiOS\\System\\Logs" : "SYSTEM\\LOGS";
    snprintf(path,sizeof(path),"%c:\\%s",r->letter,logs);
    int n=list(r,path,r->names,128);
    st_record(a,"[rescue] collect source=machine_logs entries=%d",n);
    if (n<0 && n!=-ENOENT) fail(r,"LOGS/","dir:log:",n,NULL);
    for (int i=0;i<n;i++) leaf_add(r,r->names[i]);
    /* Held reports of sessions without a committed profile (user-security-kernel.md, LOG service). */
    char held[32][64]; int held_count=0, held_over=0;
    snprintf(path,sizeof(path),"%c:\\%s\\Users",r->letter,logs);
    n=list(r,path,r->names,128);
    if (n<0 && n!=-ENOENT) fail(r,"CRASH/","dir:log:Users",n,NULL);
    for (int i=0;i<n;i++) if ((r->names[i][0]=='u' || r->names[i][0]=='U') && strlen(r->names[i])==9) {
        if (held_count<32) snprintf(held[held_count++],64,"%s",r->names[i]); else held_over++;
    }
    if (held_over) { char note[40]; snprintf(note,sizeof(note),"%d more held folders not listed",held_over); fail(r,"CRASH/","dir:log:Users",0,note); } /* l10n-ignore: MANIFEST.TXT is English */
    for (int h=0;h<held_count;h++) {
        snprintf(path,sizeof(path),"%c:\\%s\\Users\\%s",r->letter,logs,held[h]);
        int m=list(r,path,r->names,128);
        st_record(a,"[rescue] collect source=held_logs folder=%d entries=%d",h,m);
        if (m<0 && m!=-ENOENT) { char source[48]; snprintf(source,sizeof(source),"dir:log:Users/%.9s",held[h]); fail(r,"CRASH/",source,m,NULL); }
        for (int i=0;i<m;i++) if (crash_name(r->names[i])) { char leaf[96]; snprintf(leaf,sizeof(leaf),"Users/%s/%s",held[h],r->names[i]); leaf_add(r,leaf); }
    }
    /* Each profile's own logs: only its crash reports (its browser and other logs stay private). */
    int profiles_over=0;
    for (int k=0;k<2;k++) {
        snprintf(path,sizeof(path),"%c:\\%s",r->letter,profile_roots[k]);
        n=list(r,path,r->names,64);
        st_record(a,"[rescue] collect source=profiles root=%d entries=%d",k,n);
        if (n<0 && n!=-ENOENT) { char source[48]; snprintf(source,sizeof(source),"dir:profiles:%s",k ? "Users" : "CiukiOS/Users"); fail(r,"CRASH/",source,n,NULL); }
        for (int i=0;i<n;i++) {
            if (r->profile_count==RESCUE_PROFILES) { profiles_over++; continue; }
            r->profiles[r->profile_count].root=(uint8_t)k;
            snprintf(r->profiles[r->profile_count].name,64,"%s",r->names[i]);
            r->profile_count++;
        }
    }
    if (profiles_over) { char note[40]; snprintf(note,sizeof(note),"%d more profiles not listed",profiles_over); fail(r,"CRASH/","dir:profiles",0,note); } /* l10n-ignore: MANIFEST.TXT is English */
    for (int p=0;p<r->profile_count;p++) {
        snprintf(path,sizeof(path),"%c:\\%s\\%s\\" PROFILE_LOGS,r->letter,profile_roots[r->profiles[p].root],r->profiles[p].name);
        int m=list(r,path,r->names,128);
        if (m==-ENOENT) continue;
        st_record(a,"[rescue] collect source=profile_logs profile=%d entries=%d",p,m);
        if (m<0) { char source[48], zip[24]; snprintf(source,sizeof(source),"dir:plog:%d",p); snprintf(zip,sizeof(zip),"CRASH/P%d-",p); fail(r,zip,source,m,NULL); }
        for (int i=0;i<m;i++) if (crash_name(r->names[i])) { char leaf[96]; snprintf(leaf,sizeof(leaf),"plog:%d:%s",p,r->names[i]); leaf_add(r,leaf); }
    }
    if (r->leaves_over) { char note[40]; snprintf(note,sizeof(note),"%d more files not listed",r->leaves_over); fail(r,"LOGS/","dir:log:",0,note); } /* l10n-ignore: MANIFEST.TXT is English */
}
/* Round 4 (review-testerlogs-3 finding 8): the installed layout. Only an
 * absent folder (-ENOENT) rules a layout out: a native LOGS folder that
 * cannot be listed (-EIO) is still the native layout, its error recorded
 * by rescue_sources and its files read by name; neither LOGS folder
 * present: the CiukiOS system folder decides, and the manifest says so. */
static int layout(struct rescue_io *r)
{
    char path[64];
    snprintf(path,sizeof(path),"%c:\\CiukiOS\\System\\Logs",r->letter);
    int n=list(r,path,r->names,128);
    st_record(r->a,"[rescue] collect layout native_logs=%d",n);
    if (n!=-ENOENT) return 1;
    snprintf(path,sizeof(path),"%c:\\SYSTEM\\LOGS",r->letter);
    int m=list(r,path,r->names,128);
    st_record(r->a,"[rescue] collect layout legacy_logs=%d",m);
    if (m>=0 || m==-EOVERFLOW) return 0;
    if (m!=-ENOENT) { fail(r,"LOGS/","dir:layout",m,"legacy LOGS folder not listed"); return 0; } /* l10n-ignore: MANIFEST.TXT is English */
    snprintf(path,sizeof(path),"%c:\\CiukiOS\\System",r->letter);
    int k=list(r,path,r->names,128);
    fail(r,"LOGS/","dir:layout",-ENOENT,k==-ENOENT ? "no LOGS folder (legacy layout)" : "no LOGS folder (native layout)"); /* l10n-ignore: MANIFEST.TXT is English */
    return k!=-ENOENT;
}
static int system_part(const struct st_app *a, int *disk, int *part)
{
    for (int d=0;d<a->disk_count;d++) if (a->disks[d].present && !a->disks[d].slot && !a->disks[d].unit)
        for (unsigned p=0;p<a->disks[d].part_count && p<ST_PARTS;p++) if (a->disks[d].parts[p].letter) { *disk=d; *part=(int)p; return a->disks[d].parts[p].letter; }
    return 0;
}
/* Round 3 (P1-2): the programs with provenance on the installed disk, as on
 * the desktop (collect.c hr_collect_programs): the program and module files
 * under its program and system roots (a bounded walk, depth 3, never into a
 * profile root or per-user folder such as WINDOWS\Desktop) and every
 * profile's installed-programs ledger (AppData\Installations\*.own). */
static void walk(struct rescue_io *r, struct hr_identity *id, const char *folder, unsigned depth, unsigned *lists)
{
    if (!*lists) return;
    (*lists)--;
    char (*names)[64]=calloc(RESCUE_WALK_NAMES,sizeof(*names));
    if (!names) return;
    int n=list(r,folder,names,RESCUE_WALK_NAMES);
    for (int i=0;i<n;i++) {
        const char *dot=strrchr(names[i],'.');
        if (hr_program_file(names[i]) && !hr_program_folder_skip(names[i])) (void)hr_identity_program(id,names[i]);
        if (depth && !dot && !hr_program_folder_skip(names[i])) {   /* a folder (or a native program: its listing fails); never a user's */
            char child[320];
            if (snprintf(child,sizeof(child),"%s\\%s",folder,names[i])<(int)sizeof(child)) walk(r,id,child,depth-1,lists);
        }
    }
    if (n==-EOVERFLOW) id->program_overflow++;
    free(names);
}
static void rescue_programs(struct rescue_io *r, struct hr_identity *id)
{
    static const char *const roots[]={"Programs","Program Files","Games","WINDOWS","SYSTEM","CiukiOS\\Programs","CiukiOS\\System", /* l10n-ignore: on-disk folder names of the installed system */
        "CiukiOS\\Program Files",0}; /* l10n-ignore: on-disk folder names of the installed system */
    unsigned lists=RESCUE_WALK_LISTS;
    for (unsigned i=0;roots[i];i++) { char path[64]; snprintf(path,sizeof(path),"%c:\\%s",r->letter,roots[i]); walk(r,id,path,3,&lists); }
    if (!lists) id->program_overflow++;
    for (int p=0;p<r->profile_count;p++) {
        char path[256];
        snprintf(path,sizeof(path),"%c:\\%s\\%s\\AppData\\Installations",r->letter,profile_roots[r->profiles[p].root],r->profiles[p].name);
        int n=list(r,path,r->names,128);
        for (int i=0;i<n;i++) {
            size_t k=strlen(r->names[i]);
            if (k<5 || strcasecmp(r->names[i]+k-4,".own")) continue;
            char file[320]; size_t length=0;
            if (snprintf(file,sizeof(file),"%s\\%s",path,r->names[i])>=(int)sizeof(file)) continue;
            if (!r->a->h.read_file(r->a->h.ctx,file,r->cache,RESCUE_FILE_MAX,&length)) (void)hr_identity_programs_own(id,r->cache,length);
        }
    }
    r->cached[0]=0;   /* the cache buffer was used */
}
static void protect(struct hr_identity *id, const char *text, size_t cap)
{
    char b[HR_ID_LEN]; size_t n=0;
    while (n<cap && n+1<sizeof(b) && text[n]) { b[n]=text[n]; n++; }
    b[n]=0; (void)hr_identity_protect(id,b);
}
static void rescue_identity(struct rescue_io *r, struct hr_identity *id)
{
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
    /* Round 3 (P2-6): this computer's hardware identity strings, as the
     * desktop protects them (collect.c protect_hardware): the CPU and the
     * display adapter Setup queried, the disk models, and the SMBIOS and
     * BIOS values of the Hardware Report this collection generated. */
    /* The report's own values first: its "Vendor:" lines are the ones a known name could replace. */
    if (a->link_text && a->link_length) (void)hr_identity_protect_report(id,a->link_text,a->link_length);
    for (int d=0;d<a->disk_count;d++) if (a->disks[d].present) (void)hr_identity_protect(id,a->disks[d].model);
    if (a->devices_ok) { protect(id,a->devices.cpu_vendor,sizeof(a->devices.cpu_vendor)); protect(id,a->devices.cpu_brand,sizeof(a->devices.cpu_brand)); }
    if (a->display_ok) { protect(id,a->display.oem,sizeof(a->display.oem)); protect(id,a->display.vendor,sizeof(a->display.vendor)); protect(id,a->display.product,sizeof(a->display.product)); }
    r->cached[0]=0;   /* the cache buffer was used */
}
/* fx-testerlogs round 4 (lead item): Setup's "Save report to USB" through the
 * collection's filter, with the names of the installed system (its profiles
 * and sharing settings) and this computer's hardware strings known, as
 * st_rescue_prepare builds them. A volume label, a name or an address in
 * the report is replaced like in CIUKILOG.ZIP. */
static int filtered_report(struct st_app *a, const char *text, size_t n, char **out, size_t *length)
{
    *out=NULL; *length=0;
    struct rescue_io *r=calloc(1,sizeof(*r));
    struct hr_identity *id=calloc(1,sizeof(*id));
    size_t cap=n*4u+4096u;
    char *clean=malloc(cap);
    int e=0;
    if (r) { r->cache=malloc(RESCUE_FILE_MAX); r->names=calloc(128,sizeof(*r->names)); }
    if (!r || !id || !clean || !r->cache || !r->names) e=-ENOMEM;
    else {
        int d=0, part=0;
        r->a=a; r->letter=(char)system_part(a,&d,&part);
        if (r->letter) {
            r->native=layout(r);
            char path[64];
            for (int k=0;k<2;k++) {
                snprintf(path,sizeof(path),"%c:\\%s",r->letter,profile_roots[k]);
                int m=list(r,path,r->names,64);
                for (int i=0;i<m && r->profile_count<RESCUE_PROFILES;i++) {
                    r->profiles[r->profile_count].root=(uint8_t)k;
                    snprintf(r->profiles[r->profile_count].name,64,"%s",r->names[i]);
                    r->profile_count++;
                }
            }
        }
        rescue_identity(r,id);
        size_t written=0;
        int s=hr_scrub_text(id,text ? text : "",text ? n : 0,clean,cap,&written,NULL);
        if (s && s!=-EFBIG) e=s;
        else { *out=clean; *length=written; clean=NULL; }
    }
    if (r) { free(r->cache); free(r->names); }
    free(r); free(id); free(clean);
    return e;
}
/* Round 3 (P2-11): the Hardware Report the f9-07 program produces on this
 * computer (report_link.h), generated by the collection itself; shared with
 * the page's Hardware report button (app.c). 0 with a->link_text and
 * a->link_length set, or a negative errno with `reason` and no text kept. */
int st_rescue_report_fetch(struct st_app *a, char reason[ST_LINK_REASON])
{
    size_t length=0; int r;
    snprintf(reason,ST_LINK_REASON,"unavailable");
    if (!a->h.report_app) r=-ENOSYS;
    else if (!a->link_text && !(a->link_text=malloc(HR_LINK_MAX))) { r=-ENOMEM; snprintf(reason,ST_LINK_REASON,"memory"); }
    else {
        reason[0]=0;
        r=a->h.report_app(a->h.ctx,a->link_text,HR_LINK_MAX,&length,reason);
        if (!r && !length) { r=-EIO; snprintf(reason,ST_LINK_REASON,"empty"); }
        if (r && !reason[0]) snprintf(reason,ST_LINK_REASON,"failed");
    }
    a->link_length=r ? 0 : length;   /* never keep a stale or partial report */
    return r;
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
void st_rescue_free(struct st_rescue_job *j)
{
    if (!j) return;
    if (j->r) { free(j->r->cache); free(j->r->names); free(j->r->leaves); }
    free(j->r); free(j->plan); free(j->id); free(j->raw); free(j);
}
/* fx-testerlogs: Collect logs for CiukiOS from the installed disk, step 1:
 * the USB volume, the sources (enumeration failures recorded), the names to
 * remove and the programs with provenance, the Hardware Report generated
 * now, the raw records and the plan with its size estimate. Nothing is
 * written. */
int st_rescue_prepare(struct st_app *a, struct st_rescue_job **out, char *result, size_t cap)
{
    *out=NULL;
    int i=target(a,result,cap); if (i<0) return -1;
    struct st_rescue_job *j=calloc(1,sizeof(*j));
    struct rescue_io *r=j ? (j->r=calloc(1,sizeof(*j->r))) : NULL;
    if (j) { j->plan=malloc(sizeof(*j->plan)); j->id=calloc(1,sizeof(*j->id)); j->raw=malloc(HR_RAW_TEXT_MAX); }
    if (r) { r->cache=malloc(RESCUE_FILE_MAX); r->names=calloc(128,sizeof(*r->names)); r->leaves=calloc(RESCUE_LEAVES,sizeof(*r->leaves)); }
    int e=0, d=0, part=0;
    if (!j || !r || !j->plan || !j->id || !j->raw || !r->cache || !r->names || !r->leaves) {
        snprintf(result,cap,_("Not enough memory to collect the logs.")); e=-ENOMEM; goto fail;
    }
    if (!a->h.publish_file) { snprintf(result,cap,_("Insert a writable USB FAT volume, then try again.")); e=-ENOTSUP; goto fail; }
    j->usb=a->volumes[i].letter;
    r->a=a; r->letter=(char)system_part(a,&d,&part);
    if (!r->letter) { snprintf(result,cap,_("No installed CiukiOS disk was found: nothing to collect.")); e=-ENOENT; goto fail; }
    r->native=layout(r);
    rescue_sources(r);
    /* Round 3 (P2-11): the Hardware Report of this computer, generated now. */
    char reason[ST_LINK_REASON];
    j->report_error=st_rescue_report_fetch(a,reason);
    st_record(a,"[rescue] collect source=hardware_report result=%d reason=%s bytes=%u",j->report_error,j->report_error ? reason : "ok",
              (unsigned)a->link_length);
    rescue_identity(r,j->id);
    rescue_programs(r,j->id);
    j->io=(struct hr_bundle_io){r,rescue_size,rescue_read,rescue_list};
    e=hr_bundle_plan(&j->io,HR_MODE_RESCUE,HR_BUNDLE_FULL,j->plan);
    if (e) { snprintf(result,cap,_("The logs of the installed system cannot be listed (error %d)."),-e); goto fail; }
    for (int k=0;k<r->fail_count;k++) (void)hr_bundle_plan_failed(j->plan,r->fails[k].zip,r->fails[k].source,r->fails[k].error,r->fails[k].note[0] ? r->fails[k].note : NULL);
    /* The raw records of the installed partition (never written). */
    j->raw_error=-ENOSYS;
    if (a->h.read_sectors) {
        const struct st_disk *disk=&a->disks[d];
        struct raw_ctx x={a,(unsigned)(disk->slot*2u+disk->unit),disk->parts[part].start,disk->parts[part].count};
        struct hr_raw_io rio={&x,raw_read};
        j->raw_error=hr_raw_records(&rio,j->raw,HR_RAW_TEXT_MAX,&j->raw_length);
    }
    st_record(a,"[rescue] collect source=raw_records result=%d bytes=%u",j->raw_error,(unsigned)j->raw_length);
    st_record(a,"[rescue] collect plan items=%u bytes=%llu estimate=%llu upper=%llu",j->plan->count,(unsigned long long)j->plan->raw,
              (unsigned long long)j->plan->estimate,(unsigned long long)j->plan->upper);
    *out=j; return 0;
fail:
    st_record(a,"[rescue] action=collect_logs result=failed error=%d",e);
    st_rescue_free(j);
    return e;
}
uint64_t st_rescue_estimate(const struct st_rescue_job *j, uint64_t *upper)
{
    if (upper) *upper=j ? j->plan->upper : 0;
    return j ? j->plan->estimate : 0;
}
char st_rescue_drive(const struct st_rescue_job *j) { return j ? j->usb : 0; }
struct write_ctx { const struct hr_bundle_progress *progress; unsigned items; };
static void write_step(void *ctx, enum st_write_stage stage, uint64_t done, uint64_t total)
{
    const struct write_ctx *w=ctx;
    unsigned item=stage==ST_WRITE_SYNCING ? HR_PROGRESS_SYNCING : stage==ST_WRITE_PUBLISHING ? HR_PROGRESS_PUBLISHING : w->items;
    if (w->progress && w->progress->step) w->progress->step(w->progress->ctx,item,w->items,done,total);
}
/* Step 2: writes the archive (progress and Cancel through `progress`, which
 * may be NULL) and publishes it on the USB volume only when complete. */
int st_rescue_run(struct st_app *a, struct st_rescue_job *j, const struct hr_bundle_progress *progress, char *result, size_t cap)
{
    struct memory_sink sink={0};
    /* Setup's own records: its hardware page, this session's log, and the
     * report the hardware program produced on this computer. */
    size_t log_length=setup_log_copy(&a->log,a->file,ST_FILE_BYTES);
    struct hr_bundle_extra extras[4]={{"HARDWARE/SETUPHW.TXT",a->report,a->report_length,0},
        {"HARDWARE/CIUKIREP.TXT",a->link_text,a->link_length,j->report_error ? j->report_error : a->link_length ? 0 : -ENOENT},
        {"STATE/RAWRECORDS.TXT",j->raw,j->raw_length,j->raw_error},
        {"STATE/RESCUE.LOG",a->file,log_length,0}};
    struct hr_zip_sink zs={&sink,memory_write};
    struct hr_bundle_result res;
    int e=hr_bundle_write(j->plan,&j->io,j->id,extras,4,&zs,a->h.realtime ? a->h.realtime(a->h.ctx) : 0,progress,&res);
    /* Cancel pressed after the last entry: still nothing published. */
    if (!e && progress && progress->cancel && *progress->cancel) e=-ECANCELED;
    int attempted=!e;
    if (!e) {
        char to[32]; snprintf(to,sizeof(to),"%c:\\%s",j->usb,HR_BUNDLE_FILE);
        /* Round 4 (review-testerlogs-3 finding 11): the USB writing reports
         * its progress (item == items: the saving phase) and Cancel stops it. */
        struct write_ctx w={progress,j->plan->count};
        struct st_write_progress wp={&w,write_step,progress ? progress->cancel : NULL};
        e=a->h.publish_file(a->h.ctx,to,sink.p,sink.n,&wp);
        unsigned left=res.missing+res.failed+res.partial;
        if (e) snprintf(result,cap,_("Cannot save %s on the USB drive (error %d)."),to,-e);
        else if (left) snprintf(result,cap,_("Logs collected in %s (%u KB); %u parts could not be read, see MANIFEST.TXT."),to,(unsigned)((sink.n+1023)/1024),left);
        else snprintf(result,cap,_("Logs collected in %s (%u KB)."),to,(unsigned)((sink.n+1023)/1024));
        /* No headless caller, boot path or later retry can send this buffer.
         * It contains exactly the bytes just published successfully on USB. */
        if (!e && a->collecting && a->page==ST_PAGE_RESCUE && a->upload_requested) st_rescue_upload(a,sink.p,sink.n);
    }
    if (e==-ECANCELED) snprintf(result,cap,_("Collection canceled: nothing was saved on the USB drive."));
    else if (e && !attempted) snprintf(result,cap,e==-EFBIG ? _("The logs are too large for the rescue console (error %d).") : _("Collecting the logs failed (error %d)."),-e);
    free(sink.p);
    st_record(a,"[rescue] action=collect_logs result=%s error=%d",e ? (e==-ECANCELED ? "cancelled" : "failed") : "ok",e);
    return e;
}
int st_rescue_collect(struct st_app *a, char *result, size_t cap)
{
    struct st_rescue_job *j=NULL;
    int e=st_rescue_prepare(a,&j,result,cap);
    if (e) return e;
    e=st_rescue_run(a,j,NULL,result,cap);
    st_rescue_free(j);
    return e;
}
