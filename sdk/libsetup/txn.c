/* Installation transaction over libdisk and a generation-aware VFS boundary.
 * Ordering: per-file commit -> volume flush -> raw verification -> marker;
 * libdisk seals the volume and publishes the canonical MBR LAST.
 * SPDX-License-Identifier: MIT */
#include <ciuki/tzdata.h>
#include <ciuki/abi.h>
#include "internal.h"
#include "../private/setup_identity.h"
#include "../private/setup_copy.h"
#include "../libdisk/internal.h"
#include "../private/provision.h"
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/types.h>
/* Avoid importing host unistd's sysconf names over the Ciuki ABI macros. */
ssize_t write(int, const void *, size_t);

/* Private mismatch status; CiukiOS intentionally has no ESTALE errno. */
#define ST_IDENTITY_MISMATCH (-10000)
static const struct st_platform *installed;
static struct disk_list inventory;
static struct {
    const struct st_platform *io;
    struct disk_plan disk;
    struct setup_plan plan;
    struct st_manifest manifest;
    struct setup_error error;
    struct setup_progress progress;
    struct setup_callbacks cb;
    struct setup_log log;
    void *ctx;
    uint64_t start, copy_bytes;
    uint32_t generation;
    char release_hash[65], manifest_hash[65], dest;
    unsigned files;
    struct st_copy_status copy;
    bool prepared, executing;
    struct st_record native_marker;
    unsigned native_markers;
    uint8_t component_installed[16384/8];
} T;
/* Transfer storage is allocated once. libdisk has two 64 KiB static buffers;
 * these + ring + streaming reader remain <256 KiB. Native publication also
 * retains at most 64 KiB of validated marker bytes until P5 finishes. */
void st_copy_snapshot(struct st_copy_status *out) { *out = T.copy; }
static uint8_t buffer[ST_BUFFER_BYTES];
void st_set_platform(const struct st_platform *p) { if (!T.executing) { installed=p; T.prepared=false; } }
static uint64_t now(void) { return T.io->milliseconds(T.io->ctx); }
static const char *phase_name(enum setup_phase p)
{
    static const char *const names[]={"plan","partition","format","copy","configure","publish","complete"};
    return p<=SETUP_PHASE_COMPLETE ? names[p] : "unknown";
}
static void event(const char *what, const char *path)
{
    char line[512];
    snprintf(line,sizeof(line),"%llu %s %s %s",(unsigned long long)now(),phase_name(T.progress.phase),what,path ? path : "");
    setup_log_append(&T.log,line);
    if (T.cb.log) T.cb.log(T.ctx,line);
}
static void import_log(const struct setup_log *log)
{
    if(!log)return;
    /* The UI ring's lines are not necessarily in the durable log grammar.
     * Prefix them here. Suppress callbacks while importing so an app-owned
     * ring cannot change under the reader when its log callback appends. */
    void (*callback)(void *,const char *)=T.cb.log; T.cb.log=NULL;
    char line[400]; unsigned n=0;
    for(size_t i=0;i<log->length;i++) {
        char c=log->text[(log->start+i)%SETUP_LOG_BYTES];
        if(c=='\n' || n==sizeof(line)-1) {
            line[n]=0; event("ui",line); n=0;
            if(c=='\n')continue;
        }
        line[n++]=c;
    }
    if(n) { line[n]=0; event("ui",line); }
    T.cb.log=callback;
}
static void error_record(const struct setup_error *e)
{
    /* One console write per record, including before execute installs any
     * callbacks. Encode whitespace/control bytes so a path cannot split it. */
    static const char hex[]="0123456789abcdef";
    char path[3*sizeof(e->path)+1],line[1024]; unsigned at=0;
    for(unsigned i=0;i<sizeof(e->path) && e->path[i];i++) {
        unsigned char c=(unsigned char)e->path[i];
        if(c<=32 || c>=127 || c=='%' || c=='"' || c=='\\') {
            path[at++]='%'; path[at++]=hex[c>>4]; path[at++]=hex[c&15];
        } else path[at++]=(char)c;
    }
    if(!at)path[at++]='-';
    path[at]=0;
    int n=snprintf(line,sizeof(line),"[setup] error class=%u errno=%d phase=%u attempt=%u lba=%llu count=%llu retryable=%u path=%s\n",
        (unsigned)e->cls,e->err,(unsigned)e->phase,e->attempt,(unsigned long long)e->lba,
        (unsigned long long)e->count,(unsigned)e->retryable,path);
    if(n<=0 || (size_t)n>=sizeof(line))return;
    for(unsigned done=0;done<(unsigned)n;) {
        ssize_t k=write(2,line+done,(unsigned)n-done);
        if(k<0 && errno==EINTR)continue;
        if(k<=0)break;
        done+=(unsigned)k;
    }
}
static int api_error(enum setup_error_class cls,int err,const char *path,unsigned attempt)
{
    /* A rejected API call must not change an executing transaction's state
     * or invoke a callback whose context may have expired after execute. */
    struct setup_error e={.cls=cls,.err=err<0 ? -err : err,.phase=T.progress.phase,.attempt=attempt,
        .retryable=cls==SETUP_ERR_SOURCE_READ || cls==SETUP_ERR_MEDIA_REMOVED};
    snprintf(e.path,sizeof(e.path),"%s",path);
    error_record(&e); return -(int)cls;
}
static int fail(enum setup_error_class cls, int err, const char *path, uint64_t lba, uint64_t count, unsigned attempt)
{
    T.error=(struct setup_error){.cls=cls,.err=err<0 ? -err : err,.phase=T.progress.phase,.lba=lba,.count=count,.attempt=attempt,
        .retryable=cls==SETUP_ERR_SOURCE_READ || cls==SETUP_ERR_MEDIA_REMOVED};
    if (path) snprintf(T.error.path,sizeof(T.error.path),"%s",path);
    error_record(&T.error);
    char msg[96]; snprintf(msg,sizeof(msg),"error=%u errno=%d attempt=%u",(unsigned)cls,T.error.err,attempt);
    if (T.io) event(msg,path);
    return -(int)cls;
}
static int disk_result(int e, const char *path)
{
    if (!e) return 0;
    const struct disk_error_info *d=disk_last_error();
    /* Keep the library boundary explicit, even though f9-02 currently
     * assigns error codes to match the frozen setup enum. */
    enum setup_error_class c;
    switch(e) {
    case DISK_EIO: c=SETUP_ERR_DEST_WRITE; break;
    case DISK_EFLUSH: c=SETUP_ERR_DEST_FLUSH; break;
    case DISK_EFULL: c=SETUP_ERR_DEST_FULL; break;
    case DISK_ECHANGED: c=SETUP_ERR_DEST_CHANGED; break;
    case DISK_ELEASE: c=SETUP_ERR_LEASE; break;
    case DISK_ECONSISTENCY: c=SETUP_ERR_CONSISTENCY; break;
    case DISK_ECANCELLED: c=SETUP_ERR_CANCELLED; break;
    case DISK_ENOMEM: c=SETUP_ERR_MEMORY; break;
    default: c=SETUP_ERR_INTERNAL; break;
    }
    /* File context must be complete before fail() emits any diagnostics.
     * Disk-wide operations retain libdisk's operation description. */
    return fail(c,d->err,path ? path : d->what,d->lba,d->count,0);
}
static int destination(int e, const char *path, bool sync)
{
    if (!e) return 0;
    return fail(e==-ENOSPC ? SETUP_ERR_DEST_FULL : e==-ENOMEM ? SETUP_ERR_MEMORY : sync ? SETUP_ERR_DEST_FLUSH : SETUP_ERR_DEST_WRITE,e,path,0,0,0);
}
static void progress(const char *step)
{
    T.progress.step=step;
    uint64_t elapsed=now()-T.start;
    T.progress.elapsed_ms=elapsed>UINT32_MAX ? UINT32_MAX : (uint32_t)elapsed;
    uint64_t kbps=elapsed ? T.progress.bytes_done*1000/elapsed/1024 : 0;
    T.progress.throughput_kbps=kbps>UINT32_MAX ? UINT32_MAX : (uint32_t)kbps;
    uint64_t eta=T.progress.bytes_done && T.progress.bytes_total>T.progress.bytes_done ?
        elapsed*(T.progress.bytes_total-T.progress.bytes_done)/T.progress.bytes_done : 0;
    T.progress.eta_ms=eta>UINT32_MAX ? UINT32_MAX : (uint32_t)eta;
    if (T.cb.progress) T.cb.progress(T.ctx,&T.progress);
}
static bool cancelled(void *ctx) { (void)ctx; return T.cb.cancel_requested && T.cb.cancel_requested(T.ctx); }
static int cancel_point(void) { return cancelled(NULL) ? fail(SETUP_ERR_CANCELLED,0,NULL,0,0,0) : 0; }
static void disk_progress(void *ctx, const struct disk_progress *p)
{
    (void)ctx;
    T.progress.bytes_done=p->done*512; T.progress.bytes_total=p->total*512;
    progress(p->step);
}
static void phase(enum setup_phase p)
{
    T.progress=(struct setup_progress){.phase=p};
    event("begin",NULL); progress("begin");
}
static int plain_hash(char drive, const char *path, char hex[65])
{
    int h=T.io->open(T.io->ctx,drive,path,false); if(h<0)return h;
    struct disk_sha256 s; disk_sha256_init(&s); int e=0;
    for (;;) {
        int n=T.io->read(T.io->ctx,h,buffer,sizeof(buffer));
        if(n<0) { e=n; break; } if(!n)break;
        if ((unsigned)n>sizeof(buffer)) { e=-EIO; break; }
        disk_sha256_update(&s,buffer,(unsigned)n);
    }
    int c=T.io->close(T.io->ctx,h); if(!e)e=c;
    if(!e) { uint8_t hash[32]; disk_sha256_final(&s,hash); st_hex_encode(hash,hex); }
    return e;
}
static int identities(bool compare)
{
    char release[65], manifest[65];
    int e=plain_hash('C',ST_RELEASE,release); if(!e)e=plain_hash('D',ST_MANIFEST,manifest);
    if(e)return e;
    if(compare) return strcmp(release,T.release_hash) || strcmp(manifest,T.manifest_hash) ? ST_IDENTITY_MISMATCH : 0;
    memcpy(T.release_hash,release,65); memcpy(T.manifest_hash,manifest,65); return 0;
}
static enum setup_error_class source_class(int e)
{ return e==-ENOMEM ? SETUP_ERR_MEMORY : e==-ENXIO || e==-ENODEV || e==-EBADF || e==-EAGAIN ? SETUP_ERR_MEDIA_REMOVED : SETUP_ERR_SOURCE_READ; }
static enum setup_error_class manifest_class(int e)
{ return e==-EINVAL || e==-EOVERFLOW ? SETUP_ERR_SOURCE_MISMATCH : source_class(e); }
static int source_failure(int e,const char *path,unsigned *attempt)
{
    int result=fail(source_class(e),e,path,0,0,*attempt);
    if(!T.error.retryable || *attempt>=SETUP_RETRY_MAX || !T.cb.on_error)return result;
    if(T.cb.on_error(T.ctx,&T.error)!=SETUP_DECISION_RETRY) return fail(SETUP_ERR_CANCELLED,0,path,0,0,*attempt);
    (*attempt)++;
    event("retry",path);
    int id=identities(true);
    if(id==ST_IDENTITY_MISMATCH)return fail(SETUP_ERR_SOURCE_MISMATCH,0,ST_RELEASE,0,0,*attempt);
    /* A removed medium may still be absent. The next read retries/reopens;
     * do not consume an unbounded second retry loop for identity reads. */
    if(id)return source_failure(id,path,attempt);
    T.error=(struct setup_error){0};
    return 0;
}
static int check_source_identity(void)
{
    unsigned attempt=0;
    for(;;) {
        int e=identities(true);
        if(!e)return 0;
        if(e==ST_IDENTITY_MISMATCH)return fail(SETUP_ERR_SOURCE_MISMATCH,0,ST_MANIFEST,0,0,attempt);
        int r=source_failure(e,ST_MANIFEST,&attempt); if(r)return r;
    }
}
static int source_info(char drive,const char *path,struct st_info *out)
{
    unsigned attempt=0;
    for(;;) {
        int e=T.io->info(T.io->ctx,drive,path,out);
        if(!e)return 0;
        int r=source_failure(e,path,&attempt); if(r)return r;
    }
}
static int source_open(char drive,const char *path,uint64_t offset,int *out)
{
    unsigned attempt=0;
    for (;;) {
        int h=T.io->open(T.io->ctx,drive,path,false);
        int e=h<0 ? h : T.io->seek(T.io->ctx,h,offset);
        if(!e) { *out=h; return 0; }
        if(h>=0)T.io->close(T.io->ctx,h);
        int r=source_failure(e,path,&attempt); if(r)return r;
    }
}
/* Every retry discards the old description and seeks a new source handle.
 * offset is explicit so a generation-invalidated fd can never be reused. */
static int source_read(int *h,char drive,const char *path,uint64_t offset,unsigned bytes)
{
    unsigned attempt=0;
    for (;;) {
        bool removed=false; uint32_t generation=0;
        int e=T.io->media(T.io->ctx,false,&removed,&generation);
        if(!e && (removed || generation!=T.generation))e=-EAGAIN;
        if(!e && *h<0) {
            *h=T.io->open(T.io->ctx,drive,path,false);
            e=*h<0 ? *h : T.io->seek(T.io->ctx,*h,offset);
        }
        if(!e) {
            int n=T.io->read(T.io->ctx,*h,buffer,bytes);
            if(n==(int)bytes)return 0;
            e=n<0 ? n : -EIO;
        }
        if(*h>=0)T.io->close(T.io->ctx,*h);
        *h=-1;
        int r=source_failure(e,path,&attempt); if(r)return r;
        e=T.io->media(T.io->ctx,false,&removed,&generation);
        if(!e && !removed) T.generation=generation;
    }
}
static const char *relative(const char *p) { return *p=='/' ? p+1 : p; }
static bool layout_marker(const struct st_record *f)
{ return !strcasecmp(relative(f->path),"System/Update/NATIVE.LAY"); }
static const char *record_path(const struct st_record *f)
{ return relative(f->physical_path[0] ? f->physical_path : f->path); }
static unsigned copy_group(const struct st_record *f)
{
    const char *p = record_path(f);
    /* Bundled native apps are mandatory system-component payloads, but
     * belong to the programs row even below CiukiOS/System. Shared assets
     * likewise follow their own placement, independently of manifest order. */
    if (f->component != SETUP_COMP_SYSTEM ||
        !strncasecmp(p,"CiukiOS/System/Applications/",28) ||
        !strncasecmp(p,"CiukiOS/Shared/",15) ||
        !strncasecmp(p,"Programs/",9) || !strncasecmp(p,"Games/",6)) return 1;
    return 0;
}
static const char *source_path(const struct st_record *f)
{ return f->drive=='C' ? record_path(f) : relative(f->path); }
static bool generated(const char *path)
{
    const char *p=relative(path);
    return !strcasecmp(p,"SYSTEM/BOOT.CFG") || !strcasecmp(p,"SYSTEM/SETUP.STATE") ||
        !strcasecmp(p,"SYSTEM/SETUP.LOG") || !strcasecmp(p,"SYSTEM/HARDWARE.TXT") || !strcasecmp(p,"SYSTEM/PAGEFILE.SWP") ||
        !strcasecmp(p,"SYSTEM/NETWORK.INI");
}
/* sec-user-02: SYSTEM-only account/owner state is never copied from the
 * source medium. The ready image's seed and bootstrap.state are excluded from
 * the CD. Native media may carry the builder's machine registry defaults,
 * but never account/OWNER state under either spelling (contract 5.2).
 * Empty directories stay ordinary records; layout 0 keeps its old gate. */
static bool security_path(const char *path)
{
    const char *p=relative(path);
    return (!strncasecmp(p,"SYSTEM/SECURITY/",16) &&
            (!T.manifest.image_layout || strncasecmp(p,"SYSTEM/SECURITY/REGISTRY/MACHINE/",33))) ||
           (!strncasecmp(p,"CIUKIOS/SYSTEM/SECURITY/",24) &&
            (!T.manifest.image_layout || strncasecmp(p,"CIUKIOS/SYSTEM/SECURITY/REGISTRY/MACHINE/",41)));
}
static bool security_file(const struct st_record *f)
{
    return !f->directory && (security_path(f->path) || (f->physical_path[0] && security_path(f->physical_path)));
}
static int boot_options(char out[128]);
static int prepare_record(void *ctx,const struct st_record *f)
{
    struct disk_payload *payload=ctx;
    if(security_file(f))return fail(SETUP_ERR_SOURCE_MISMATCH,EPERM,f->path,0,0,0);
    if (f->drive=='C' && f->physical_path[0] && !T.manifest.image_layout)
        return fail(SETUP_ERR_SOURCE_MISMATCH,EINVAL,f->path,0,0,0);
    if (layout_marker(f)) {
        if (!T.manifest.image_layout || f->directory || f->component!=SETUP_COMP_SYSTEM ||
            strcasecmp(record_path(f),"System/Update/NATIVE.LAY") || f->size<26 || f->size>ST_BUFFER_BYTES || ++T.native_markers!=1)
            return fail(SETUP_ERR_SOURCE_MISMATCH,EINVAL,f->path,0,0,0);
        T.native_marker=*f;
    }
    if(!(T.plan.components&f->component))return 0;
    if(f->catalogue_index!=UINT32_MAX)
        T.component_installed[f->catalogue_index/8]|=(uint8_t)(1u<<(f->catalogue_index%8));
    const char *path=record_path(f);
    struct st_info info;
    int e=source_info(f->drive,source_path(f),&info);
    if(e)return e;
    /* Layout 1 projects C:/System onto CiukiOS/System. Only this directory
     * can therefore report DIR rather than the physical boot anchor's
     * DIR|HIDDEN|SYSTEM. Keep the manifest's exact destination attributes;
     * files and every other attribute mismatch still fail closed. */
    bool anchor_view=T.manifest.image_layout && f->drive=='C' && f->directory &&
        !strcasecmp(path,"System") && f->attr==22 && info.attr==16;
    if((!f->directory && info.size!=f->size) || (!!(info.attr&16)!=f->directory) || (f->has_attr && info.attr!=f->attr && !anchor_view))
        return fail(SETUP_ERR_SOURCE_MISMATCH,0,path,0,0,0);
    if(f->directory) { disk_payload_add_directory(payload); return 0; }
    if(generated(f->path))return 0;
    if(f->size>UINT32_MAX || payload->bytes>UINT64_MAX-f->size || payload->files==UINT32_MAX)
        return fail(SETUP_ERR_DEST_FULL,EOVERFLOW,path,0,0,0);
    disk_payload_add_file(payload,f->size);
    if(!layout_marker(f)) {
        unsigned group=copy_group(f);
        /* The copy walks the manifest in this same order: the first file's
         * group is the one the first COPY callback shows as active. */
        if(!T.files)T.copy.active=group+1;
        T.files++; T.copy.total[group]++;
    }
    /* Older f9-01 manifests omit the directory inventory. Reserve every
     * ancestor conservatively; mkdir is idempotent during execution. */
    for(const char *p=path; *p;p++)if(*p=='/')disk_payload_add_directory(payload);
    return 0;
}
static bool terminated(const char *s,size_t n) { return memchr(s,0,n)!=NULL; }
static int validate(const struct setup_answers *a)
{
    if(!a || !terminated(a->user_name,sizeof(a->user_name)) || !terminated(a->computer_name,sizeof(a->computer_name)) ||
        !terminated(a->keyboard,sizeof(a->keyboard)) || !terminated(a->disk_model,sizeof(a->disk_model)) ||
        !terminated(a->disk_serial,sizeof(a->disk_serial)) || !a->accept_licences || a->accept_licences>1 ||
        a->erase_disk>1 || a->reinstall>1 || a->unattended>1 ||
        !setup_components_valid(a->components) || (a->lobby && !(a->components&SETUP_COMP_WINDOWS)) ||
        !setup_valid_user(a->user_name) || !setup_valid_computer(a->computer_name) ||
        (strcmp(a->keyboard,"us") && strcmp(a->keyboard,"it")) ||
        !terminated(a->language,sizeof(a->language)) || (a->language[0] && strcmp(a->language,"en") && strcmp(a->language,"it")) || a->tz_minutes<SETUP_TZ_MIN || a->tz_minutes>SETUP_TZ_MAX ||
        !terminated(a->tz_zone,sizeof(a->tz_zone)) || (a->tz_zone[0] && (ciuki_tz_find(a->tz_zone)<0 || ciuki_tz_zones[ciuki_tz_find(a->tz_zone)].minutes!=a->tz_minutes)) ||
        (a->clock!=SETUP_CLOCK_LOCAL && a->clock!=SETUP_CLOCK_UTC) || a->network<SETUP_NET_DHCP || a->network>SETUP_NET_NONE ||
        a->restart<SETUP_RESTART_EJECT || a->restart>SETUP_RESTART_FORCE || a->ipx>1 || a->lobby>1 ||
        (a->log && (a->log->start>=SETUP_LOG_BYTES || a->log->length>SETUP_LOG_BYTES)) ||
        (a->hardware_report_length && !a->hardware_report) || a->hardware_report_length>65536 ||
        (a->network==SETUP_NET_STATIC && !setup_static_valid(a->ip,a->prefix,a->gateway,a->dns)))return -EINVAL;
    /* sec-user-02: the Setup seed (contract 3.6) for exactly this user name:
     * uid 1000 record's name field at 96 + 2 * 256 + 24. Field validation of
     * the verifiers is the account service's at promotion. */
    if(ciuki_provision_seed_header(a->account_seed,a->account_seed_length,CIUKI_PROVISION_SETUP) ||
        ciuki_provision_get32(a->account_seed+96+512)!=1000 ||
        strncmp((const char *)a->account_seed+96+512+24,a->user_name,32) ||
        a->account_seed[96+512+24+strlen(a->user_name)])return -EINVAL;
    if(a->unattended) { struct setup_inf_status status; if(setup_inf_complete(a,&status))return -EINVAL; }
    return 0;
}
int setup_txn_prepare(const struct setup_answers *a,struct setup_plan *out)
{
    if(T.executing)return api_error(SETUP_ERR_INTERNAL,EBUSY,"prepare while executing",0);
    memset(&T,0,sizeof(T)); T.io=installed ? installed : st_native_platform();
    if(!T.io)return api_error(SETUP_ERR_INTERNAL,ENODEV,"platform",0);
    T.start=now();
    if(!out || validate(a))return fail(SETUP_ERR_INTERNAL,EINVAL,"answers",0,0,0);
    memset(out,0,sizeof(*out)); T.plan.answers=*a; T.plan.components=a->components;
    int e=T.io->preflight(T.io->ctx,a); if(e)return fail(SETUP_ERR_INTERNAL,e,"platform preflight",0,0,0);
    struct disk_list *disks=&inventory;
    e=disk_enumerate(disks); if(e)return disk_result(e,NULL);
    unsigned selected=DISK_SLOTS, matches=0;
    for(unsigned i=0;i<DISK_SLOTS;i++)if(disks->disk[i].present) {
        const struct disk_entry *candidate=&disks->disk[i];
        bool match=a->disk==SETUP_DISK_AUTO || (a->disk==SETUP_DISK_ATA0 && i==0) ||
            (a->disk>=SETUP_DISK_SLOT_BASE && a->disk<SETUP_DISK_SLOT_BASE+DISK_SLOTS &&
             i==(unsigned)a->disk-SETUP_DISK_SLOT_BASE) ||
            (a->disk==SETUP_DISK_MATCH && (!a->disk_model[0] || st_identity_equal(candidate->id.model,a->disk_model,40)) &&
             (!a->disk_serial[0] || st_identity_equal(candidate->id.serial,a->disk_serial,20)));
        if(match) { selected=i; matches++; }
    }
    if(matches!=1)return fail(SETUP_ERR_DEST_CHANGED,matches ? EBUSY : ENODEV,"destination disk",0,0,0);
    struct disk_entry *d=&disks->disk[selected];
    if((d->table_present || d->partitions || d->volumes) && !a->erase_disk)return fail(SETUP_ERR_INTERNAL,EPERM,"EraseDisk",0,0,0);
    e=identities(false); if(e)return fail(source_class(e),e,ST_MANIFEST,0,0,0);
    e=st_manifest_read(T.io,&T.manifest,NULL,NULL,NULL); if(e)return fail(manifest_class(e),e,ST_MANIFEST,0,0,0);
    /* Bound the same-release reinstall guard even with the short libdisk
     * SETUP.STATE preview: read its mounted volume's complete state. */
    if(!a->reinstall && !d->stub_mbr)for(unsigned i=0;i<d->volumes;i++) {
        int h=T.io->open(T.io->ctx,d->volume[i].letter,"SYSTEM/SETUP.STATE",false);
        if(h==-ENOENT)h=T.io->open(T.io->ctx,d->volume[i].letter,"CiukiOS/System/SETUP.STATE",false);
        if(h>=0) {
            int n=T.io->read(T.io->ctx,h,buffer,4096); T.io->close(T.io->ctx,h);
            if(n>0 && n<=4096) { buffer[n]=0;
                if(strstr((char *)buffer,"phase=installed") && strstr((char *)buffer,T.manifest.image_sha))
                    return fail(SETUP_ERR_DEST_CHANGED,EEXIST,"already_installed",0,0,0);
            } else if(n<0)return fail(SETUP_ERR_DEST_WRITE,n,"SETUP.STATE",0,0,0);
        } else if(h!=-ENOENT)return fail(SETUP_ERR_DEST_WRITE,h,"SETUP.STATE",0,0,0);
    }
    char boot_template[128];
    e=boot_options(boot_template); if(e)return e;
    struct disk_payload payload={0};
    struct st_manifest check;
    e=st_manifest_read(T.io,&check,prepare_record,&payload,NULL);
    if(e)return T.error.cls ? -(int)T.error.cls : fail(manifest_class(e),e,ST_MANIFEST,0,0,0);
    if (T.manifest.image_layout && T.native_markers!=1)
        return fail(SETUP_ERR_SOURCE_MISMATCH,EINVAL,"NATIVE.LAY missing",0,0,0);
    T.copy_bytes=payload.bytes-T.native_marker.size;
    /* Generated records, registry/settings growth, and log/hardware budget
     * are reserved in addition to immutable files. The pager is not copied. */
    disk_payload_add_file(&payload,4096); disk_payload_add_file(&payload,SETUP_LOG_BYTES);
    disk_payload_add_file(&payload,a->hardware_report_length); disk_payload_add_file(&payload,127);
    disk_payload_add_file(&payload,65536); payload.directories+=4;
    e=disk_plan_whole(selected,&payload,&T.disk);
    struct setup_plan *p=&T.plan;
    memcpy(p->disk.model,T.disk.id.model,sizeof(p->disk.model)); memcpy(p->disk.serial,T.disk.id.serial,sizeof(p->disk.serial));
    p->disk.sectors=T.disk.id.sectors; memcpy(p->disk.table_fingerprint,T.disk.id.table_fingerprint,32);
    p->partition_start=T.disk.geo.part_start; p->partition_count=T.disk.geo.part_sectors;
    p->destination_disk=selected;
    p->version=SETUP_TXN_VERSION; p->payload_bytes=payload.bytes;
    p->required_bytes=T.disk.required_bytes; p->overhead_bytes=T.disk.overhead_bytes;
    p->reserve_bytes=T.disk.reserve_bytes; p->free_after_bytes=T.disk.free_after_bytes;
    p->erased_total=T.disk.erased;
    p->erased_partitions=T.disk.erased<SETUP_ERASED_MAX ? T.disk.erased : SETUP_ERASED_MAX;
    for(unsigned i=0;i<p->erased_partitions;i++) { p->erased[i].type=T.disk.erased_list[i].type; p->erased[i].start=T.disk.erased_list[i].start; p->erased[i].count=T.disk.erased_list[i].count; }
    memcpy(p->source_image_sha,T.manifest.image_sha,65); memcpy(p->source_iso_sha,T.manifest_hash,65);
    *out=*p;
    if(e)return disk_result(e,NULL);
    bool removed=false;
    e=T.io->media(T.io->ctx,false,&removed,&T.generation);
    if(e || removed)return fail(SETUP_ERR_MEDIA_REMOVED,e,ST_MANIFEST,0,0,0);
    /* Guard races between the two streaming passes and source probes. */
    e=identities(true); if(e)return fail(e==ST_IDENTITY_MISMATCH ? SETUP_ERR_SOURCE_MISMATCH : source_class(e),e==ST_IDENTITY_MISMATCH ? 0 : e,ST_MANIFEST,0,0,0);
    T.prepared=true; return 0;
}
static int write_all(int h,const void *data,unsigned n,const char *path)
{
    const uint8_t *p=data;
    while(n) {
        int k=T.io->write(T.io->ctx,h,p,n);
        if(k<=0 || (unsigned)k>n)return destination(k<0 ? k : -EIO,path,false);
        p+=k; n-=(unsigned)k;
    }
    return 0;
}
static int write_file(const char *path,const void *data,unsigned n)
{
    int h=T.io->open(T.io->ctx,T.dest,path,true); if(h<0)return destination(h,path,false);
    int e=write_all(h,data,n,path);
    if(!e)e=destination(T.io->sync(T.io->ctx,h),path,true);
    int c=T.io->close(T.io->ctx,h); if(!e)e=destination(c,path,false);
    return e;
}
static int parents(const char *path)
{
    char p[260]; snprintf(p,sizeof(p),"%s",path);
    for(char *s=p;*s;s++)if(*s=='/') {
        *s=0; int e=T.io->mkdir(T.io->ctx,T.dest,p); *s='/';
        if(e && e!=-EEXIST)return destination(e,p,false);
    }
    return 0;
}
/* sec-user-02: stage the Setup seed and its UNPROVISIONED bootstrap.state on
 * the destination prefix (contract 3.6/5.1), flushed and read back before
 * the volume is sealed. The first installed boot's ACCOUNT promotes it
 * (machine SID from entropy, owner batch, accounts.db). Only salted
 * verifiers are written; the log records the step, never the bytes. */
static void provision_digest(const void *p,size_t n,uint8_t out[32])
{ struct disk_sha256 s; disk_sha256_init(&s); disk_sha256_update(&s,p,n); disk_sha256_final(&s,out); }
static int read_back(const char *path,const void *data,unsigned n)
{
    int h=T.io->open(T.io->ctx,T.dest,path,false); if(h<0)return destination(h,path,false);
    unsigned got=0; int e=0;
    while(!e && got<=n) {
        int k=T.io->read(T.io->ctx,h,buffer+got,(unsigned)(sizeof(buffer)-got));
        if(k<0)e=k; else if(!k)break; else got+=(unsigned)k;
    }
    int c=T.io->close(T.io->ctx,h); if(!e)e=c;
    if(e)return destination(e,path,false);
    return got!=n || memcmp(buffer,data,n) ? fail(SETUP_ERR_CONSISTENCY,EIO,path,0,0,0) : 0;
}
static int component_state(void)
{
    bool changed=false;
    for(unsigned i=0;i<sizeof(T.component_installed);i++)if(T.component_installed[i])changed=true;
    if(!changed)return 0;
    /* CD-only records were initially absent on the ready disk. Preserve the
     * catalogue fingerprint and all other bits, clearing only files copied
     * by this transaction. Publish/verify this state before sealing the disk. */
    const char *path=st_install_path(T.manifest.image_layout,"System/SFC.CMP");
    uint8_t state[32+sizeof(T.component_installed)];
    struct st_info info;int e=T.io->info(T.io->ctx,T.dest,path,&info);
    if(!e && info.size!=sizeof(state))e=-EINVAL;
    if(e)return destination(e,path,false);
    int h=T.io->open(T.io->ctx,T.dest,path,false);if(h<0)return destination(h,path,false);
    unsigned got=0;
    while(!e && got<sizeof(state)) {
        int n=T.io->read(T.io->ctx,h,state+got,sizeof(state)-got);
        if(n<=0 || (unsigned)n>sizeof(state)-got)e=n<0?n:-EIO;else got+=(unsigned)n;
    }
    int c=T.io->close(T.io->ctx,h);if(!e)e=c;
    if(e)return destination(e,path,false);
    for(unsigned i=0;i<sizeof(T.component_installed);i++)state[32+i]&=(uint8_t)~T.component_installed[i];
    e=write_file(path,state,sizeof(state));
    return e?e:read_back(path,state,sizeof(state));
}
static int provision(const struct setup_answers *a)
{
    uint64_t volume=ciuki_provision_volume_id(T.disk.geo.part_start,T.disk.volume_id);
    uint8_t digest[32],state[CIUKI_PROVISION_STATE_BYTES];
    if(!volume)return fail(SETUP_ERR_INTERNAL,EINVAL,"volume identity",0,0,0);
    provision_digest(a->account_seed,a->account_seed_length,digest);
    if(ciuki_provision_state(state,CIUKI_PROVISION_SETUP,volume,digest,provision_digest))
        return fail(SETUP_ERR_INTERNAL,EINVAL,CIUKI_PROVISION_STATE,0,0,0);
    const char *seed=T.manifest.image_layout ? "CiukiOS/System/Security/provision.seed" : CIUKI_PROVISION_SEED;
    const char *bootstrap=T.manifest.image_layout ? "CiukiOS/System/Security/bootstrap.state" : CIUKI_PROVISION_STATE;
    const char *profiles=T.manifest.image_layout ? "CiukiOS/Users" : CIUKI_PROVISION_PROFILES;
    int e=parents(seed);
    /* The profile container; OWNER installs each private root at first boot. */
    if(!e)e=parents(profiles);
    if(!e) { int m=T.io->mkdir(T.io->ctx,T.dest,profiles); if(m && m!=-EEXIST)e=destination(m,profiles,false); }
    if(!e)e=write_file(seed,a->account_seed,(unsigned)a->account_seed_length);
    if(!e)e=write_file(bootstrap,state,CIUKI_PROVISION_STATE_BYTES);
    if(!e)e=disk_result(disk_flush(T.disk.disk),NULL);
    if(!e)e=read_back(seed,a->account_seed,(unsigned)a->account_seed_length);
    if(!e)e=read_back(bootstrap,state,CIUKI_PROVISION_STATE_BYTES);
    if(!e)event("accounts staged origin=setup records=3",NULL);
    memset(digest,0,sizeof(digest));
    return e;
}
static int marker(const char *name)
{
    char text[256];
    int n=snprintf(text,sizeof(text),"phase=%s\nrelease=%s\ndisk_signature=%08x\nfirstboot=pending\ndone=%u\n",
        name,T.plan.source_image_sha,T.disk.disk_signature,T.progress.files_done);
    int e=write_file(st_install_path(T.manifest.image_layout,"SYSTEM/SETUP.STATE"),text,(unsigned)n);
    return e ? e : disk_result(disk_flush(T.disk.disk),NULL);
}
static int copy_record(void *ctx,const struct st_record *f)
{
    (void)ctx;
    if(!(T.plan.components&f->component))return 0;
    if(layout_marker(f))return 0; /* P5 publishes it after all other writes. */
    const char *p=source_path(f), *to=record_path(f);
    int e=cancel_point(); if(e)return e;
    if((e=parents(to)))return e;
    if(!f->directory && generated(f->path))return 0;
    struct st_info source_metadata;
    if((e=source_info(f->drive,p,&source_metadata)))return e;
    e=T.io->create(T.io->ctx,T.dest,to,f->directory,source_metadata.alias);
    if(e && e!=-EEXIST)return destination(e,to,false);
    if(f->directory)return 0;
    unsigned group = copy_group(f);
    T.copy.active = group + 1;
    int source=-1; e=source_open(f->drive,p,0,&source); if(e)return e;
    int dest=T.io->open(T.io->ctx,T.dest,to,true);
    if(dest<0) { T.io->close(T.io->ctx,source); return destination(dest,to,false); }
    struct disk_sha256 s; disk_sha256_init(&s);
    uint64_t offset=0;
    while(offset<f->size) {
        if((e=cancel_point()))break;
        unsigned n=f->size-offset<sizeof(buffer) ? (unsigned)(f->size-offset) : sizeof(buffer);
        if((e=source_read(&source,f->drive,p,offset,n)))break;
        disk_sha256_update(&s,buffer,n);
        if((e=write_all(dest,buffer,n,to)))break;
        offset+=n; T.progress.bytes_done+=n; progress(p);
    }
    if(source>=0)T.io->close(T.io->ctx,source);
    if(!e) { uint8_t hash[32]; disk_sha256_final(&s,hash); if(memcmp(hash,f->sha,32))e=fail(SETUP_ERR_SOURCE_MISMATCH,0,p,0,0,0); }
    if(!e)e=destination(T.io->sync(T.io->ctx,dest),to,true);
    int c=T.io->close(T.io->ctx,dest); if(!e)e=destination(c,to,false);
    if(!e) {
        struct st_info info;
        int r=source_info(f->drive,p,&info);
        if(r)e=r;
        else e=destination(T.io->attrib(T.io->ctx,T.dest,to,f->has_attr ? f->attr : info.attr),to,false);
    }
    /* A completed-file callback can paint the UI. Retain its group until
     * the next file or verification takes over. */
    if(!e) { T.copy.done[group]++; T.progress.files_done++; char count[64]; snprintf(count,sizeof(count),"file done=%u",T.progress.files_done); event(count,p); progress(p); }
    return e;
}
static int finish_directory(void *ctx,const struct st_record *f)
{
    (void)ctx;
    if(!f->directory || !(T.plan.components&f->component))return 0;
    const char *p=record_path(f);
    struct st_info src;
    int e=source_info(f->drive,p,&src);
    if(e)return e;
    return destination(T.io->attrib(T.io->ctx,T.dest,p,f->has_attr ? f->attr : src.attr),p,false);
}
static int verify_record(void *ctx,const struct st_record *f)
{
    (void)ctx;
    if(!(T.plan.components&f->component) || generated(f->path) || layout_marker(f))return 0;
    const char *p=record_path(f); int e=cancel_point(); if(e)return e;
    struct st_info src,dst;
    int r=source_info(f->drive,source_path(f),&src); if(r)return r;
    r=T.io->info(T.io->ctx,T.dest,p,&dst); if(r)return destination(r,p,false);
    const char *base=strrchr(p,'/'); base=base ? base+1 : p;
    if((!f->directory && dst.size!=f->size) || dst.attr!=(f->has_attr ? f->attr : src.attr) || strcmp(dst.name,base))
        return fail(SETUP_ERR_CONSISTENCY,0,p,0,0,0);
    r=T.io->verify_alias(T.io->ctx,T.dest,p);
    if(r)return fail(SETUP_ERR_CONSISTENCY,r,p,0,0,0);
    if(f->directory)return 0;
    struct disk_sha256 s; disk_sha256_init(&s);
    uint64_t left=f->size;
    uint32_t index=0;
    while(left) {
        if((e=cancel_point()))return e;
        uint64_t lba=0;
        r=T.io->cluster(T.io->ctx,T.dest,p,index++,&lba);
        if(r)return fail(SETUP_ERR_CONSISTENCY,r,p,0,0,0);
        uint64_t first=T.disk.geo.part_start+T.disk.geo.data_sector;
        uint64_t end=first+(uint64_t)T.disk.geo.clusters*DISK_SPC;
        if(lba<first || lba>end-DISK_SPC || (lba-first)%DISK_SPC)return fail(SETUP_ERR_CONSISTENCY,EINVAL,p,lba,8,0);
        r=disk_read_raw(T.disk.disk,lba,DISK_SPC,buffer); if(r)return disk_result(r,p);
        unsigned n=left<4096 ? (unsigned)left : 4096;
        disk_sha256_update(&s,buffer,n); left-=n; T.copy.verified_bytes+=n; progress(p);
    }
    uint64_t extra=0;
    r=T.io->cluster(T.io->ctx,T.dest,p,index,&extra);
    if(r!=-ENOENT)return fail(SETUP_ERR_CONSISTENCY,r,p,extra,8,0);
    uint8_t hash[32]; disk_sha256_final(&s,hash);
    if(memcmp(hash,f->sha,32))return fail(SETUP_ERR_SOURCE_MISMATCH,0,p,0,0,0);
    T.copy.verified_files++; progress(p);
    return 0;
}
static int manifest_retry(void *ctx,int err,const char *path,unsigned *attempt)
{ (void)ctx; return source_failure(err,path,attempt); }
static int walk(st_record_fn fn)
{
    struct st_manifest m;
    int e=st_manifest_read(T.io,&m,fn,NULL,manifest_retry);
    if(!e)return 0;
    return T.error.cls ? -(int)T.error.cls : fail(manifest_class(e),e,ST_MANIFEST,0,0,0);
}
static int write_log(void)
{
    const char *path=st_install_path(T.manifest.image_layout,"SYSTEM/SETUP.LOG");
    int h=T.io->open(T.io->ctx,T.dest,path,true); if(h<0)return destination(h,path,false);
    size_t start=T.log.start,length=T.log.length;
    /* Byte rings can begin inside the oldest line after wrapping. Persist
     * complete records only, retaining the required timestamp grammar. */
    if(T.log.dropped)while(length) {
        char c=T.log.text[start]; start=(start+1)%SETUP_LOG_BYTES; length--;
        if(c=='\n')break;
    }
    size_t first=SETUP_LOG_BYTES-start; if(first>length)first=length;
    int e=write_all(h,T.log.text+start,(unsigned)first,path);
    if(!e)e=write_all(h,T.log.text,(unsigned)(length-first),path);
    if(!e)e=destination(T.io->sync(T.io->ctx,h),path,true);
    int c=T.io->close(T.io->ctx,h); return e ? e : destination(c,path,false);
}
static int read_native_marker(uint8_t **out)
{
    if(!T.manifest.image_layout)return 0;
    const struct st_record *f=&T.native_marker;
    int h=-1,e=source_open('C',record_path(f),0,&h);
    if(!e)e=source_read(&h,'C',record_path(f),0,(unsigned)f->size);
    if(h>=0)T.io->close(T.io->ctx,h);
    uint8_t hash[32];
    if(!e) {
        provision_digest(buffer,(unsigned)f->size,hash);
        if(memcmp(hash,f->sha,32) || memcmp(buffer,"CIUKI-NATIVE-LAYOUT 1\n",22) ||
           memcmp(buffer+f->size-4,"end\n",4))
            e=fail(SETUP_ERR_SOURCE_MISMATCH,EINVAL,f->path,0,0,0);
    }
    if(!e) {
        *out=malloc((size_t)f->size);
        if(!*out)e=fail(SETUP_ERR_MEMORY,ENOMEM,f->path,0,0,0);
        else memcpy(*out,buffer,(size_t)f->size);
    }
    return e;
}
static int boot_options(char out[128])
{
    size_t n=strlen(T.manifest.boot_template);
    struct disk_sha256 digest; uint8_t hash[32],expected[32];
    disk_sha256_init(&digest); disk_sha256_update(&digest,T.manifest.boot_template,n);
    disk_sha256_final(&digest,hash);
    if (!n || n>127 || st_hex_decode(T.manifest.boot_template_sha,expected) || memcmp(hash,expected,32) ||
        strstr(T.manifest.boot_template,"setup=1"))
        return fail(SETUP_ERR_SOURCE_MISMATCH,EINVAL,"BOOT.CFG template",0,0,0);
    for(size_t i=0;i<n;i++)if((unsigned char)T.manifest.boot_template[i]<32 && T.manifest.boot_template[i]!='\n' && T.manifest.boot_template[i]!='\r')
        return fail(SETUP_ERR_SOURCE_MISMATCH,EINVAL,"BOOT.CFG template",0,0,0);
    memcpy(out,T.manifest.boot_template,n+1);
    return 0;
}
static int read_loader(uint8_t **out,unsigned *bytes)
{
    const char *path=T.manifest.boot_image;
    int h=-1; int e=source_open('D',path,512,&h); if(e)return e;
    e=source_read(&h,'D',path,512,512);
    unsigned sectors=(unsigned)buffer[6]|(unsigned)buffer[7]<<8;
    if(!e && (memcmp(buffer,"CLDR",4) || !sectors || sectors>DISK_LOADER_SECTORS || T.manifest.boot_image_bytes<512ull+(uint64_t)sectors*512))e=fail(SETUP_ERR_SOURCE_MISMATCH,EINVAL,path,1,sectors,0);
    uint8_t *loader=NULL;
    if(!e) { *bytes=sectors*512; loader=malloc(*bytes); if(!loader)e=fail(SETUP_ERR_MEMORY,ENOMEM,path,0,0,0); }
    if(!e)memcpy(loader,buffer,512);
    for(unsigned offset=512;!e && offset<*bytes;) {
        if((e=cancel_point()))break;
        unsigned n=*bytes-offset<sizeof(buffer) ? *bytes-offset : sizeof(buffer);
        e=source_read(&h,'D',path,512+offset,n);
        if(!e) { memcpy(loader+offset,buffer,n); offset+=n; }
    }
    if(h>=0)T.io->close(T.io->ctx,h);
    if(!e) {
        struct disk_sha256 s; uint8_t hash[32],expected[32];
        disk_sha256_init(&s); disk_sha256_update(&s,loader,*bytes); disk_sha256_final(&s,hash);
        if(st_hex_decode(T.manifest.loader_sha,expected) || memcmp(hash,expected,32))e=fail(SETUP_ERR_SOURCE_MISMATCH,0,path,1,sectors,0);
    }
    if(e)free(loader); else *out=loader;
    return e;
}
int setup_txn_execute(const struct setup_plan *plan,const struct setup_callbacks *cb,void *ctx)
{
    if(T.executing || !T.prepared || !plan || memcmp(plan,&T.plan,sizeof(*plan)))return fail(SETUP_ERR_INTERNAL,EINVAL,"unprepared or modified plan",0,0,0);
    T.executing=true; T.prepared=false; T.ctx=ctx;
    T.cb=cb ? *cb : (struct setup_callbacks){0}; T.error=(struct setup_error){0};
    import_log(plan->answers.log);
    T.start=now();
    int e=cancel_point();
    if(!e)e=check_source_identity();
    uint8_t *native_marker=NULL;
    if(!e)e=read_native_marker(&native_marker);
    struct disk_callbacks dc={disk_progress,cancelled,NULL};
    if(!e) { phase(SETUP_PHASE_PARTITION); e=disk_result(disk_execute_p1(&T.disk,&dc),NULL); }
    if(!e && native_marker)e=disk_result(disk_setup_native(native_marker,(uint32_t)T.native_marker.size),NULL);
    if(!e) { phase(SETUP_PHASE_FORMAT); e=disk_result(disk_execute_p2(&T.disk,&dc,&T.dest),NULL); }
    if(!e)st_native_install_layout(T.dest,T.manifest.image_layout);
    if(!e)e=marker("format");
    if(!e) {
        phase(SETUP_PHASE_COPY); T.progress.files_total=T.files; T.progress.bytes_total=T.copy_bytes;
        e=walk(copy_record);
        if(!e)e=walk(finish_directory);
        if(!e)e=disk_result(disk_flush(T.disk.disk),NULL);
        if(!e) { T.copy.verifying=1; T.copy.active=0; progress("verify"); e=walk(verify_record); }
        if(!e)e=marker("copy");
    }
    if(!e) {
        phase(SETUP_PHASE_CONFIGURE); e=cancel_point();
        if(!e)e=destination(T.io->configure(T.io->ctx,T.dest,&plan->answers),"configuration writers",false);
        if(!e)e=component_state();
        if(!e)e=cancel_point();
        if(!e)e=provision(&plan->answers);   /* sec-user-02 */
        if(!e)e=cancel_point();
        if(!e)e=write_file(st_install_path(T.manifest.image_layout,"SYSTEM/HARDWARE.TXT"),plan->answers.hardware_report,(unsigned)plan->answers.hardware_report_length);
        if(!e)e=write_log();
        if(!e)e=marker("configure");
    }
    uint8_t *loader=NULL; unsigned bytes=0;
    if(!e) {
        phase(SETUP_PHASE_PUBLISH); e=cancel_point();
        struct disk_check check;
        if(!e)e=disk_result(disk_consistency_check(T.dest,&check),NULL);
        if(!e)e=read_loader(&loader,&bytes);
        char cfg[128],state[256];
        if(!e)e=boot_options(cfg);
        if(!e) {
            snprintf(state,sizeof(state),"phase=installed\nrelease=%s\ndisk_signature=%08x\nfirstboot=pending\n",plan->source_image_sha,T.disk.disk_signature);
            event("seal",NULL); e=write_log();
            struct disk_publish pub={loader,bytes,cfg,state};
            if(!e)e=disk_result(disk_execute_p5(&T.disk,&pub,&dc),NULL);
        }
        if(!e)phase(SETUP_PHASE_COMPLETE);
    }
    free(loader);
    /* Never write a failure marker after publication: libdisk may have
     * already sealed the volume. Retain the previous durable phase marker. */
    int release=disk_release(T.disk.disk);
    free(native_marker);
    st_native_install_layout(0,0);
    if(!e && release)e=disk_result(release,NULL);
    if(T.io==st_native_platform())st_native_cleanup();
    T.executing=false;
    if(!e)T.error=(struct setup_error){0};
    return e;
}
int setup_txn_last_error(struct setup_error *out) { if(!out)return api_error(SETUP_ERR_INTERNAL,EINVAL,"last_error output",0); *out=T.error; return 0; }
int setup_txn_state(enum setup_phase *p) { if(!p)return api_error(SETUP_ERR_INTERNAL,EINVAL,"state output",0); *p=T.progress.phase; return 0; }
int setup_restart(enum setup_restart policy)
{
    const struct st_platform *io=installed ? installed : st_native_platform();
    if(!io || policy<SETUP_RESTART_EJECT || policy>SETUP_RESTART_FORCE)return api_error(SETUP_ERR_INTERNAL,EINVAL,"restart policy",0);
    bool removed=false; uint32_t generation=0;
    int e=io->media(io->ctx,policy==SETUP_RESTART_EJECT,&removed,&generation);
    if(e && policy!=SETUP_RESTART_FORCE)return api_error(SETUP_ERR_MEDIA_REMOVED,e,"restart media",0);
    uint64_t start=io->milliseconds(io->ctx);
    for(;;) {
        if(policy!=SETUP_RESTART_FORCE && removed)break;
        if(policy!=SETUP_RESTART_WAIT && io->milliseconds(io->ctx)-start>=60000)break;
        io->sleep_ms(io->ctx,100);
        e=io->media(io->ctx,false,&removed,&generation);
        if(e && policy!=SETUP_RESTART_FORCE)return api_error(SETUP_ERR_MEDIA_REMOVED,e,"restart media",0);
    }
    start=io->milliseconds(io->ctx);
    for (unsigned attempt=1;;attempt++) {
        e=io->restart(io->ctx);
        if (!e) return 0;
        int progress=io->power_query ? io->power_query(io->ctx) : -ENOSYS;
        /* A returning restart may already have stopped storage/devices.
         * Never retry it unless QUERY proves that no progress was made. */
        if (e!=-EBUSY || progress<0 || (progress&(CIUKI_POWER_STOPPED|CIUKI_POWER_UNCERTAIN)) ||
            attempt>=21 || io->milliseconds(io->ctx)-start>=5000) {
            /* The transaction's callback context may have expired by now. */
            T.error=(struct setup_error){.cls=SETUP_ERR_INTERNAL,.err=-e,
                .phase=T.progress.phase,.attempt=attempt};
            snprintf(T.error.path,sizeof(T.error.path),"restart");
            error_record(&T.error);
            return -SETUP_ERR_INTERNAL;
        }
        io->sleep_ms(io->ctx,250);
    }
}
