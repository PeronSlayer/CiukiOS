/* Registry-owned durable display attempts. Independent implementation;
 * preserves the VFS commit/close authorization boundary of f1-27.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/display_driver.h>
#include <ciuki/system_settings.h>
#include <ciuki/bootstat.h>
#include <ciuki/blackbox.h>
#include <ciuki/hangdiag.h>
#include "../../fs/vfs.h"
#include "attempt_session.h"
#include "../../fs/vfs_table_pages.h"
/* fx-glacc: the boot history the DM8 Automatic Skip Driver step reads
 * (display_attempt_prepare). Weak: a fixture without the boot-status module
 * keeps DM8's fail-closed first-failure rule. */
#pragma weak bootstat_update_get
#pragma weak hangdiag_previous
#pragma weak blackbox_replay

/* One persistence worker/diagnostic at a time; never put a VFS table on the
 * kernel stack. A yielding filesystem call cannot re-enter this table. */
static struct vfs_table *attempt_table; /* lowmem2: NORMAL pages while open (vfs_table_pages.h) */
static bool attempt_busy;

/* fx-t34-reboot: a shutdown past its programs refuses every new attempt
 * BEGIN (-ECANCELED; CLEAR and the diagnostic stay allowed), so no attempt
 * can start between the settle and the final flush (core/power.c). The
 * keyed markers this boot began and has not cleared are counted for the
 * shutdown record: an attempt the owner retained on purpose (a failed or
 * overrun qualification) stays one. */
#define ATTEMPT_OPEN_MAX 8u
static bool attempt_shutdown;
static char open_paths[ATTEMPT_OPEN_MAX][80];
static unsigned open_count, open_lost;
void display_attempt_shutdown(bool on) { attempt_shutdown=on; }
unsigned display_attempts_open(void) { return open_count+open_lost; }
static void open_note(const char *path, bool begun)
{
    for (unsigned i=0; i<open_count; i++) if (!strncmp(open_paths[i],path,sizeof(open_paths[i]))) {
        if (!begun) { open_count--; if (i!=open_count) memcpy(open_paths[i],open_paths[open_count],sizeof(open_paths[i])); }
        return;
    }
    if (!begun) return;
    if (open_count==ATTEMPT_OPEN_MAX) { open_lost++; return; }
    ksnprintf(open_paths[open_count++],sizeof(open_paths[0]),"%s",path);
}

static int marker_write(const char *path, const char *data, size_t size, bool clear)
{
    int fd=vfs_open(attempt_table,path,VFS_WRITE | (clear ? 0 : VFS_CREATE),VFS_DENY_ALL,0);
    if (fd<0) return fd;
    int err;
    if (clear) err=vfs_truncate(attempt_table,fd,0);
    else {
        size_t done=0;
        err=vfs_write(attempt_table,fd,data,size,&done);
        if (!err && done!=size) err=-FS_EIO;
    }
    if (!err) err=vfs_commit(attempt_table,fd);
    int closed=vfs_close(attempt_table,fd);
    return err ? err : closed;
}

/* fx-q3cpu round 6 (lead decision 2026-11-22 01:58 item 3): every attempt
 * file lives in the SETTINGS folder, named by its folder ID
 * (system_settings_path: C:/CiukiOS/System/Settings on a native layout,
 * C:/System/Settings otherwise; before, a logical spelling that the layout
 * view mapped to the same physical folder). */
static int settings_file(char path[80], const char *leaf)
{ return system_settings_path(path,80,"C:",leaf) ? 0 : -EINVAL; }
/* The DM8 key: 1..15 lowercase ASCII letters/digits/underscore/hyphen. */
static int key_path(char path[80], const char *id, uint16_t vendor, uint16_t device)
{
    if (!id || !*id) return -EINVAL;
    for (unsigned n=0; id[n]; n++) {
        char c=id[n];
        if (n>=15 || !((c>='a' && c<='z') || (c>='0' && c<='9') || c=='_' || c=='-')) return -EINVAL;
    }
    char leaf[40];
    ksnprintf(leaf,sizeof(leaf),"accel-%s-%04x-%04x.cfg",id,vendor,device);
    return settings_file(path,leaf);
}

static void asd_activated(const char *key);
int display_attempt_marker(struct vfs *vfs, const char *id, uint16_t vendor,
    uint16_t device, const char *legacy_leaf, bool clear, bool *previous,
    const char *diagnostic)
{
    if (previous) *previous=false;
    if (!id || !*id || (clear && diagnostic) || (!clear && !diagnostic && !previous)) return -EINVAL;
    char path[80], legacy_path[80];
    if (key_path(path,id,vendor,device)) return -EINVAL;
    if (legacy_leaf && settings_file(legacy_path,legacy_leaf)) return -EINVAL;
    if (!vfs || !vfs->volumes[2] || !vfs->volumes[2]->mounted) return -FS_ENOENT;
    if (attempt_busy) return -EBUSY;
    attempt_busy=true;
    int err=vfs_table_open(vfs,&attempt_table,2);
    if (err) goto done;
    if (!clear && !diagnostic) {
        struct fat_entry entry;
        err=vfs_stat(attempt_table,path,&entry);
        if (!err && entry.size) { *previous=true; goto out; }
        if (err && err!=-FS_ENOENT) goto out;
        if (legacy_leaf) {
            err=vfs_stat(attempt_table,legacy_path,&entry);
            if (!err && entry.size) {
                /* Even an unreadable, oversized or read-only legacy record
                 * remains a retained attempt. Never guess its contents away. */
                *previous=true;
                if (vfs->volumes[2]->readonly) { err=-FS_EROFS; goto out; }
                char bytes[256];
                static const char note[]="migrated=legacy\n";
                if (entry.size>sizeof(bytes)-(sizeof(note)-1)) { err=-FS_EIO; goto out; }
                int fd=vfs_open(attempt_table,legacy_path,VFS_READ,VFS_DENY_ALL,0);
                if (fd<0) { err=fd; goto out; }
                size_t count=0;
                err=vfs_read(attempt_table,fd,bytes,entry.size,&count);
                if (!err && count!=entry.size) err=-FS_EIO;
                int closed=vfs_close(attempt_table,fd);
                if (!err) err=closed;
                if (err) goto out;
                memcpy(bytes+count,note,sizeof(note)-1);
                err=marker_write(path,bytes,count+sizeof(note)-1,false);
                if (err) goto out;
                /* Commit AND close the replacement before touching old data.
                 * A cut here leaves both guards; either one prevents retry. */
                klog("[accel] marker migration driver=%s pci=%04x:%04x legacy=%s retained=1",id,vendor,device,legacy_path);
                err=marker_write(legacy_path,0,0,true);
                goto out;
            }
            if (err && err!=-FS_ENOENT) goto out;
        }
    }
    if (vfs->volumes[2]->readonly) { err=-FS_EROFS; goto out; }
    if (attempt_shutdown && !clear && !diagnostic) { err=-ECANCELED; goto out; }
    const char *data=diagnostic ? diagnostic : "accel=attempt\n";
    err=marker_write(path,data,strlen(data),clear);
    if (!err && !diagnostic) open_note(path,!clear);
    if (!err && clear) asd_activated(path);
out:
    vfs_table_close(&attempt_table);
done:
    attempt_busy=false;
    return err;
}

/* A declared attempt file: a leaf with at most one "%04x", which expands to
 * the PCI device id; the leaf is placed in the SETTINGS folder
 * (settings_file). A separator, a drive or anything else is refused. */
static int declared_path(char *out, size_t size, const char *pattern, uint16_t device)
{
    if (!pattern || !*pattern || size!=80) return -EINVAL;
    for (const char *s=pattern; *s; s++) if (*s=='/' || *s=='\\' || *s==':') return -EINVAL;
    if (settings_file(out,"-")) return -EINVAL;
    size_t o=strlen(out)-1;   /* the folder and its separator */
    bool expanded=false;
    for (const char *s=pattern; *s;) {
        if (*s=='%') {
            if (expanded || strncmp(s,"%04x",4) || o+4>=size) return -EINVAL;
            ksnprintf(out+o,5,"%04x",device);
            o+=4; s+=4; expanded=true;
            continue;
        }
        if (o+1>=size) return -EINVAL;
        out[o++]=*s++;
    }
    out[o]=0;
    return 0;
}
static int attempt_size(const char *path, uint32_t *size)
{
    struct fat_entry entry;
    int err=vfs_stat(attempt_table,path,&entry);
    *size=err ? 0 : entry.size;
    return err==-FS_ENOENT ? 0 : err;
}
/* ---- fx-glacc: the DM8 Automatic Skip Driver record ----
 * Windows 98 ASD: "After two failed attempts to load, ASD disables the device
 * driver"; it "tracks device load failures by identifying the specific
 * device(s)" (Windows 98 Resource Kit, chapter 27, "Using Automatic Skip
 * Driver Agent"; BOOTSTAT_SKIP_AFTER). DM8 kept a driver off after its first
 * attempt that did not end. T23 upd12r boot 73: Half-Life's
 * wglCreateContext panicked in its own thread (fx-hlpanic) while the display
 * marker worker was between the Savage 2D activation's "ready" and its
 * CLEAR, and every later boot, after the fix too, ran Quake III in software
 * (`[accel] attempt retained`). The registry keeps one record per DM8 key,
 * the display class's only Automatic Skip Driver count (fx-glacc round 2:
 * core/bootstat.c no longer counts or skips that class, BOOTSTAT_KEYED_CLASSES),
 * accel-<id>-<vvvv>-<dddd>-asd.cfg in the SETTINGS folder (an accel*.cfg
 * name: a sealed boot input, security_policy.c boot_input; its last part is
 * no PCI id, so it is never a keyed marker), written in fixed width (an
 * overwrite never leaves a tail; a cut leaves the old or the new record):
 *   failures  consecutive boots that found an attempt of this key unended;
 *   exempt    1 once a leftover was cleared as an unrelated panic's
 *             (one per run of failures: later leftovers count);
 *   boot      the boot-status number of the last count or exemption;
 *   phase     (fx-glacc round 2) where that count stands, so a power cut
 *             between two writes neither counts one leftover twice nor
 *             ends the history without a successful start:
 *     0 held       final: the leftovers stay (the limit; retained);
 *     1 counted    the count is durable and the counted leftovers are being
 *                  truncated: the next evaluation finishes that without
 *                  counting them again;
 *     2 armed      re-armed: the key's next BEGIN is a new attempt. No
 *                  leftover then means a BEGIN still pending (the boot ended
 *                  before it): the history stays;
 *     3 activated  a CLEAR of this key ended an attempt after the re-arm (a
 *                  successful start); a later boot without a leftover ends
 *                  the run of failures, a leftover counts.
 * A record without phase (round 1) is armed; a malformed record counts as
 * one failure with its exemption used. */
#define ASD_LIMIT BOOTSTAT_SKIP_AFTER
enum { ASD_HELD, ASD_COUNTED, ASD_ARMED, ASD_ACTIVATED, ASD_PHASES };
static const char *const asd_phase_name[ASD_PHASES]={"held","counted","armed","activated"};
struct asd_record { unsigned failures, exempt, phase; uint32_t boot; bool present; };
static int asd_path(char path[80], const char *id, uint16_t vendor, uint16_t device)
{
    char leaf[48];
    ksnprintf(leaf,sizeof(leaf),"accel-%s-%04x-%04x" DISPLAY_ATTEMPT_RECORD_SUFFIX,id,vendor,device);
    return settings_file(path,leaf);
}
/* 1 parsed, 0 absent, -1 malformed: a line "<key><1..10 digits>\n". */
static int asd_number(const char *text, size_t n, const char *key, uint32_t *value)
{
    size_t k=strlen(key);
    for (size_t i=0; i+k<=n; i++) {
        if ((i && text[i-1]!='\n') || memcmp(text+i,key,k)) continue;
        uint64_t v=0; size_t j=i+k, digits=0;
        while (j<n && text[j]>='0' && text[j]<='9' && digits<10) { v=v*10+(uint64_t)(text[j]-'0'); j++; digits++; }
        if (!digits || v>UINT32_MAX || j>=n || text[j]!='\n') return -1;
        *value=(uint32_t)v;
        return 1;
    }
    return 0;
}
static int asd_read(const char *path, struct asd_record *r)
{
    *r=(struct asd_record){0};
    uint32_t size;
    int err=attempt_size(path,&size);
    if (err || !size) return err;
    r->present=true;
    char text[64];
    uint32_t failures=0, exempt=0, boot=0, phase=ASD_ARMED;
    if (size<sizeof(text)) {
        int fd=vfs_open(attempt_table,path,VFS_READ,VFS_DENY_ALL,0);
        if (fd<0) return fd;
        size_t done=0;
        err=vfs_read(attempt_table,fd,text,size,&done);
        if (!err && done!=size) err=-FS_EIO;
        int closed=vfs_close(attempt_table,fd);
        if (!err) err=closed;
        if (err) return err;
        if (asd_number(text,size,"failures=",&failures)==1 && asd_number(text,size,"exempt=",&exempt)==1 &&
            asd_number(text,size,"boot=",&boot)==1 && asd_number(text,size,"phase=",&phase)>=0 &&
            exempt<=1 && phase<ASD_PHASES) {
            r->failures=failures>ASD_LIMIT ? ASD_LIMIT : failures; r->exempt=exempt; r->boot=boot;
            r->phase=phase;
            return 0;
        }
    }
    r->failures=1; r->exempt=1; r->phase=ASD_ARMED;   /* malformed or oversized: fail toward the limit */
    return 0;
}
static int asd_write(const char *path, const struct asd_record *r)
{
    char text[48];
    int n=ksnprintf(text,sizeof(text),"failures=%02u\nexempt=%u\nboot=%010u\nphase=%u\n",
        r->failures>99 ? 99u : r->failures,r->exempt ? 1u : 0u,(unsigned)r->boot,
        r->phase<ASD_PHASES ? r->phase : (unsigned)ASD_HELD);
    if (n<=0 || (size_t)n>=sizeof(text)) return -EINVAL;
    return marker_write(path,text,(size_t)n,false);
}
static int asd_clear(const char *path)
{
    uint32_t size;
    int err=attempt_size(path,&size);
    return err || !size ? err : marker_write(path,0,0,true);
}

/* The previous boot's last panic, from its black-box replay: the PANIC record
 * must be the replay's last line (core/output.c writes it last, with
 * interrupts off; nothing is flushed after it), and its DATA records directly
 * precede it. group=context names the task whose kernel stack the panic ran
 * on (fx-hlpanic). Its stack is the attempt's own when the task is the
 * display marker worker, which runs every 2D activation step (BEGIN, the
 * driver's start, CLEAR: drivers/fbdev.c accel_marker_run), or when it may be
 * an interrupt handler's (IF clear with no irq_save section open: the
 * driver's ISR can run on any task's stack), or the boot stack. */
static bool panic_field(const char *line, size_t n, const char *key, const char **value, size_t *length)
{
    size_t k=strlen(key);
    for (size_t i=0; i+k<=n; i++) {
        if ((i && line[i-1]!=' ') || memcmp(line+i,key,k)) continue;
        size_t j=i+k;
        while (j<n && line[j]!=' ' && line[j]!='\n' && line[j]!='\r') j++;
        *value=line+i+k; *length=j-(i+k);
        return true;
    }
    return false;
}
static bool panic_has(const char *line, size_t n, const char *text)
{
    size_t k=strlen(text);
    for (size_t i=0; i+k<=n; i++) if (!memcmp(line+i,text,k)) return true;
    return false;
}
void display_attempt_panic_parse(const char *replay, size_t n, const char *worker,
    struct display_attempt_panic *out)
{
    *out=(struct display_attempt_panic){0};
    if (!replay || !worker) return;
    size_t end=n;
    while (end && (replay[end-1]=='\n' || replay[end-1]=='\r' || replay[end-1]==' ')) end--;
    for (unsigned lines=0; end && lines<8; lines++) {
        size_t start=end;
        while (start && replay[start-1]!='\n') start--;
        const char *line=replay+start;
        size_t length=end-start;
        static const char tag[]="[blackbox] ";
        if (length>=sizeof(tag)-1 && !memcmp(line,tag,sizeof(tag)-1)) { line+=sizeof(tag)-1; length-=sizeof(tag)-1; }
        if (!lines) {
            if (!panic_has(line,length,"probe=panic event=PANIC")) return;
            out->found=true;
        } else {
            if (!panic_has(line,length,"probe=panic event=DATA")) return;
            const char *task, *flag, *crit;
            size_t task_n, flag_n, crit_n;
            if (panic_has(line,length,"group=context ") && panic_field(line,length,"task=",&task,&task_n) &&
                panic_field(line,length,"if=",&flag,&flag_n) && panic_field(line,length,"crit=",&crit,&crit_n)) {
                size_t name=0;
                while (name<task_n && task[name]!='#') name++;
                size_t copy=task_n<sizeof(out->task)-1 ? task_n : sizeof(out->task)-1;
                memcpy(out->task,task,copy); out->task[copy]=0;
                out->context=true;
                out->worker=(name==strlen(worker) && !memcmp(task,worker,name)) ||
                    (name==4 && !memcmp(task,"boot",4));
                out->interrupt=flag_n==1 && flag[0]=='0' && crit_n==4 && !memcmp(crit,"none",4);
                return;
            }
        }
        end=start ? start-1 : 0;
        while (end && replay[end-1]=='\r') end--;
    }
}

/* Once per boot, at the first activation of the bound key (the marker worker,
 * no lock held), before the DM8 status. A nonempty blocking attempt file not
 * begun by this boot is the previous boots' attempt that never ended.
 *  - A record left "counted" by a cut: its leftovers are the counted ones.
 *    They are truncated without a second count and the record is "armed".
 *  - Otherwise a leftover counts as a failure, except once per run of
 *    failures when the black box shows it was ended by a panic outside the
 *    attempt's own stack: the boot-status record blamed the display class
 *    (an activation was in progress, startup recovery section 2.1), the
 *    previous boot did not end otherwise as far as hangdiag knows (its
 *    TCO_WDSTATUS breadcrumb, when there is one, records a fatal error:
 *    without a breadcrumb the event is unknown and the replay decides), and
 *    the replay's last panic ran on another task's stack
 *    (display_attempt_panic_parse). That leftover is cleared without a count.
 *  - Below ASD_LIMIT the record is written "counted" before the leftover
 *    files are truncated, then "armed"; at the limit it is "held" and the
 *    leftovers stay (retained, the engine record says attempt_retained)
 *    until a user retry.
 *  - Without a leftover, an "activated" record (a CLEAR ended an attempt
 *    since the re-arm) ends the run of failures; an "armed" one stays: its
 *    BEGIN never ran, which is no successful start.
 * Without a boot-status record (boots 0, or no module in a fixture) DM8
 * keeps its first-failure rule. Files this boot began (open_paths) are never
 * leftovers; a failure later in this boot stays retained until the next.
 * The evaluation counts as done for this boot only once it completed: after
 * an I/O error the next activation repeats it (every step is idempotent)
 * and no BEGIN runs in between (the error fails the activation closed). */
static uint32_t asd_boot;
static char asd_key[80];
/* The key whose CLEAR records a successful start, and its record, while that
 * record is "armed" or "held" without a leftover (set by this boot's
 * evaluation; asd_activated). */
static char asd_watch_key[80], asd_watch_path[80];
static struct asd_record asd_watch;
#ifdef DISPLAY_ATTEMPT_HOST
/* Host fixtures only: a reboot zeroes this unit's per-boot state, as the
 * kernel's .bss is at every start (tests/host/display_attempt_asd_test.c). */
void display_attempt_host_boot(void)
{
    attempt_shutdown=false; open_count=open_lost=0; memset(open_paths,0,sizeof(open_paths));
    asd_boot=0; memset(asd_key,0,sizeof(asd_key));
    memset(asd_watch_key,0,sizeof(asd_watch_key)); memset(asd_watch_path,0,sizeof(asd_watch_path));
    asd_watch=(struct asd_record){0};
}
#endif
static bool begun_this_boot(const char *path)
{
    for (unsigned i=0; i<open_count; i++) if (!strncmp(open_paths[i],path,sizeof(open_paths[i]))) return true;
    return false;
}
static void asd_watch_set(const char *key, const char *path, const struct asd_record *r)
{
    if (!r->present || (r->phase!=ASD_ARMED && r->phase!=ASD_HELD)) { asd_watch_key[0]=0; return; }
    ksnprintf(asd_watch_key,sizeof(asd_watch_key),"%s",key);
    ksnprintf(asd_watch_path,sizeof(asd_watch_path),"%s",path);
    asd_watch=*r;
}
/* A CLEAR of the watched key (attempt table open, a successful start): its
 * record becomes "activated". The marker is already clear; a failed write
 * keeps the record as it was (history kept, as after a cut) and is logged. */
static void asd_activated(const char *key)
{
    if (!asd_watch_key[0] || strncmp(asd_watch_key,key,sizeof(asd_watch_key))) return;
    struct asd_record next=asd_watch;
    next.phase=ASD_ACTIVATED;
    int err=asd_write(asd_watch_path,&next);
    klog("[accel] attempt activated record=%s failures=%u exempt=%u error=%d",
        asd_watch_path,next.failures,next.exempt,err);
    if (!err) asd_watch_key[0]=0;
}
/* Truncate the leftover files (left: bit i for paths[i]). */
static int asd_rearm(char paths[][80], unsigned count, unsigned left, unsigned *cleared)
{
    *cleared=0;
    for (unsigned i=0; i<count; i++) {
        if (!(left & (1u<<i))) continue;
        int err=marker_write(paths[i],0,0,true);
        if (err) return err;
        ++*cleared;
    }
    return 0;
}
static int asd_evaluate(struct vfs *vfs, const struct display_driver *d, const struct pci_func *p,
    char paths[][80], unsigned count, unsigned preserved, const struct bootstat_record *boot, bool session)
{
    if (!boot->boots || (!session && asd_boot==boot->boots && !strncmp(asd_key,paths[0],sizeof(asd_key)))) return 0;
    char record_path[80];
    if (asd_path(record_path,d->id,p->vendor,p->device)) return -EINVAL;
    unsigned left=0;
    for (unsigned i=0; i<count; i++) {
        uint32_t size;
        if ((preserved & (1u<<i)) || begun_this_boot(paths[i])) continue;
        int err=attempt_size(paths[i],&size);
        if (err) return err;
        if (size) left |= 1u<<i;
    }
    struct asd_record r;
    int err=asd_read(record_path,&r);
    if (err) return err;
    bool readonly=vfs->volumes[2]->readonly;
    unsigned cleared=0;
    if (r.present && r.phase==ASD_COUNTED) {
        /* A cut stopped the re-arm after the count reached disk. */
        if (!readonly) {
            struct asd_record next=r;
            next.phase=ASD_ARMED;
            if ((err=asd_rearm(paths,count,left,&cleared)) || (err=asd_write(record_path,&next))) return err;
            klog("[accel] attempt rearm resumed driver=%s pci=%04x:%04x failures=%u exempt=%u boot=%u cleared=%u",
                d->id,p->vendor,p->device,next.failures,next.exempt,(unsigned)next.boot,cleared);
            r=next;
        }
    } else if (!left) {
        if (r.present && r.phase==ASD_ACTIVATED && !readonly) {
            if ((err=asd_clear(record_path))) return err;
            klog("[accel] attempt history cleared driver=%s pci=%04x:%04x failures=%u boot=%u",
                d->id,p->vendor,p->device,r.failures,(unsigned)boot->boots);
            r=(struct asd_record){0};
        } else if (r.present)
            klog("[accel] attempt history kept driver=%s pci=%04x:%04x failures=%u exempt=%u phase=%s boot=%u",
                d->id,p->vendor,p->device,r.failures,r.exempt,asd_phase_name[r.phase],(unsigned)boot->boots);
    } else if (r.failures>=ASD_LIMIT) {
        klog("[accel] attempt disabled driver=%s pci=%04x:%04x failures=%u limit=%u since_boot=%u",
            d->id,p->vendor,p->device,r.failures,(unsigned)ASD_LIMIT,(unsigned)r.boot);
    } else if (session && r.present && r.boot==boot->boots) {
        /* Already counted this boot; never turn a retained session into a retry. */
    } else {
        bool blamed=(boot->blamed & (1u<<BOOTSTAT_DISPLAY))!=0, fatal=false;
        struct display_attempt_panic panic={0};
        if (!session && !r.exempt && blamed) {
            /* fx-glacc round 2: only a breadcrumb makes the end known. */
            fatal=true;
            struct hd_prev prev;
            if (hangdiag_previous && hangdiag_previous(&prev) && prev.crumb) fatal=prev.event==HD_EVENT_FATAL;
            size_t n=0;
            const char *replay=blackbox_replay ? blackbox_replay(&n) : 0;
            if (fatal) display_attempt_panic_parse(replay,n,DISPLAY_ATTEMPT_WORKER,&panic);
        }
        bool unrelated=fatal && panic.found && panic.context && !panic.worker && !panic.interrupt;
        /* One exemption per run of failures: it stays used until the run
         * ends, so a misattributed panic costs at most one more attempt
         * than the limit. */
        struct asd_record next=r;
        next.present=true;
        next.boot=boot->boots;
        if (unrelated) next.exempt=1;
        else next.failures=r.failures+1;
        /* A read-only system volume keeps DM8's status only: retained. */
        if (readonly) return 0;
        if (next.failures>=ASD_LIMIT) {
            next.phase=ASD_HELD;
            if ((err=asd_write(record_path,&next))) return err;
            klog("[accel] attempt disabled driver=%s pci=%04x:%04x failures=%u limit=%u blamed=%u task=%s",
                d->id,p->vendor,p->device,next.failures,(unsigned)ASD_LIMIT,blamed,panic.context ? panic.task : "-");
        } else {
            /* The count reaches disk before any attempt file is re-armed. */
            next.phase=ASD_COUNTED;
            if ((err=asd_write(record_path,&next))) return err;
            if ((err=asd_rearm(paths,count,left,&cleared))) return err;
            next.phase=ASD_ARMED;
            if ((err=asd_write(record_path,&next))) return err;
            if (unrelated)
                klog("[accel] attempt cleared driver=%s pci=%04x:%04x reason=unrelated_panic task=%s failures=%u cleared=%u",
                    d->id,p->vendor,p->device,panic.task,next.failures,cleared);
            else
                klog("[accel] attempt rearmed driver=%s pci=%04x:%04x failures=%u limit=%u blamed=%u task=%s cleared=%u",
                    d->id,p->vendor,p->device,next.failures,(unsigned)ASD_LIMIT,blamed,panic.context ? panic.task : "-",cleared);
        }
        r=next;
    }
    if (session) return 0; /* Session END records its own success, independent of 2D. */
    asd_watch_set(paths[0],record_path,&r);
    asd_boot=boot->boots;
    ksnprintf(asd_key,sizeof(asd_key),"%s",paths[0]);
    return 0;
}

/* An explicit user retry (Control Panel) for exactly this key: truncate the
 * nonempty attempt files, then consume the request. A cut between the two
 * repeats an idempotent clear on the next boot. Another key is consumed.
 * fx-glacc: the retry also ends the key's ASD record (a fresh start), before
 * the request is consumed. */
static int retry_request(struct vfs *vfs, const struct display_driver *d,
    const struct pci_func *p, char paths[][80], unsigned count)
{
    uint32_t size;
    char retry[80];
    if (settings_file(retry,DISPLAY_RETRY_LEAF)) return -EINVAL;
    int err=attempt_size(retry,&size);
    if (err || !size) return err;
    char expected[48], request[48];
    int length=ksnprintf(expected,sizeof(expected),"driver=%s\npci=%04x:%04x\n",d->id,p->vendor,p->device);
    bool match=false;
    if (size<sizeof(request)) {
        int fd=vfs_open(attempt_table,retry,VFS_READ,VFS_DENY_ALL,0);
        if (fd<0) return fd;
        size_t done=0;
        err=vfs_read(attempt_table,fd,request,size,&done);
        if (!err && done!=size) err=-FS_EIO;
        int closed=vfs_close(attempt_table,fd);
        if (!err) err=closed;
        if (err) return err;
        match=length>0 && size==(uint32_t)length && !memcmp(request,expected,size);
    }
    if (vfs->volumes[2]->readonly) return -FS_EROFS;
    unsigned cleared=0;
    for (unsigned i=0; match && i<count; i++) {
        err=attempt_size(paths[i],&size);
        if (!err && size) { err=marker_write(paths[i],0,0,true); cleared++; }
        if (err) return err;
    }
    if (match) {
        char record[80];
        if (asd_path(record,d->id,p->vendor,p->device)) return -EINVAL;
        if ((err=asd_clear(record))) return err;
        /* Preserved 3D keyed markers have independent session histories.
         * The declaration, rather than a directory scan, authorizes each clear. */
        for (unsigned i=1; i<count; i++) {
            size_t n=strlen(paths[i]);
            const char *leaf=paths[i];
            for (const char *c=paths[i]; *c; c++) if (*c=='/') leaf=c+1;
            if (n<10 || strncmp(leaf,"accel-",6) || strncmp(paths[i]+n-4,".cfg",5)) continue;
            if (n+sizeof(DISPLAY_ATTEMPT_RECORD_SUFFIX)-5>=sizeof(record)) return -EINVAL;
            memcpy(record,paths[i],n-4);
            memcpy(record+n-4,DISPLAY_ATTEMPT_RECORD_SUFFIX,sizeof(DISPLAY_ATTEMPT_RECORD_SUFFIX));
            if ((err=asd_clear(record))) return err;
        }
        if (!strncmp(asd_watch_key,paths[0],sizeof(asd_watch_key))) asd_watch_key[0]=0;
    }
    err=marker_write(retry,0,0,true);
    if (!err) klog("[accel] retry %s driver=%s pci=%04x:%04x cleared=%u",
        match ? "re-armed" : "ignored",d->id,p->vendor,p->device,cleared);
    return err;
}
int display_attempt_prepare(struct vfs *vfs, const struct display_driver *d,
    const struct pci_func *p, bool recovered_2d, bool *retained)
{
    if (!retained) return -EINVAL;
    *retained=false;
    if (!d || !p || (d->attempt_3d_mask >> DISPLAY_ATTEMPT_FILES)) return -EINVAL;
    char paths[1+DISPLAY_ATTEMPT_FILES][80];
    unsigned count=0, preserved=0;
    if (key_path(paths[count++],d->id,p->vendor,p->device)) return -EINVAL;
    for (unsigned i=0; i<DISPLAY_ATTEMPT_FILES; i++) {
        if (!d->attempt_files[i]) {
            if (d->attempt_3d_mask & (1u<<i)) return -EINVAL;
            continue;
        }
        if (declared_path(paths[count],sizeof(paths[count]),d->attempt_files[i],p->device)) return -EINVAL;
        /* Never exempt a keyed 2D alias, even in a malformed declaration. */
        if ((d->attempt_3d_mask & (1u<<i)) && strncmp(paths[0],paths[count],sizeof(paths[0])))
            preserved |= 1u<<count;
        count++;
    }
    if (!vfs || !vfs->volumes[2] || !vfs->volumes[2]->mounted) return -FS_ENOENT;
    if (attempt_busy) return -EBUSY;
    /* fx-glacc: the boot-status record (number, blamed classes) is copied
     * under its own lock before the attempt table opens. */
    struct bootstat_record boot={0};
    if (bootstat_update_get) bootstat_update_get(&boot);
    attempt_busy=true;
    int err=vfs_table_open(vfs,&attempt_table,2);
    if (err) goto done;
    err=retry_request(vfs,d,p,paths,count);
    if (!err) err=asd_evaluate(vfs,d,p,paths,count,preserved,&boot,false);
    for (unsigned i=0; !err && i<count; i++) {
        uint32_t size;
        err=attempt_size(paths[i],&size);
        if (!err && size && !(preserved & (1u<<i))) {
            *retained=true;
            klog("[accel] attempt retained driver=%s pci=%04x:%04x file=%s",d->id,p->vendor,p->device,paths[i]);
            break;
        }
    }
    vfs_table_close(&attempt_table);
done:
    attempt_busy=false;
    (void)recovered_2d; /* 3D marker history is diagnostic even on a cold boot. */
    return err;
}

/* Session variant of the same ASD policy. The software-only boot is named
 * by the record's boot number, so a restart of the client cannot retry it.
 * No worker-stack panic exemption: a session runs on the application's stack.
 * END is durable success only after the owner proved idle and cleared BEGIN. */
int display_attempt_session(struct vfs *vfs, const char *id, const struct pci_func *p,
    bool clear, bool *previous)
{
    if (previous) *previous=false;
    char paths[1][80], record[80];
    if (!p || (!clear && !previous) || key_path(paths[0],id,p->vendor,p->device) ||
        asd_path(record,id,p->vendor,p->device)) return -EINVAL;
    if (!vfs || !vfs->volumes[2] || !vfs->volumes[2]->mounted) return -FS_ENOENT;
    if (attempt_busy) return -EBUSY;
    struct bootstat_record boot={0};
    if (bootstat_update_get) bootstat_update_get(&boot);
    attempt_busy=true;
    int err=vfs_table_open(vfs,&attempt_table,2);
    if (err) goto done;
    struct asd_record r;
    uint32_t size=0;
    if (clear) {
        if (vfs->volumes[2]->readonly) { err=-FS_EROFS; goto out; }
        if ((err=asd_read(record,&r)) || (err=asd_clear(paths[0]))) goto out;
        open_note(paths[0],false);
        if (r.present) { r.phase=ASD_ACTIVATED; err=asd_write(record,&r); }
        goto out;
    }
    const struct display_driver declaration={.id=id};
    err=asd_evaluate(vfs,&declaration,p,paths,1,0,&boot,true);
    if (err || (err=asd_read(record,&r)) || (err=attempt_size(paths[0],&size))) goto out;
    *previous=size || (r.present && (r.failures>=ASD_LIMIT ||
        (boot.boots && r.boot==boot.boots && r.phase!=ASD_ACTIVATED)));
    if (*previous) {
        klog("[accel] attempt retained driver=%s pci=%04x:%04x file=%s",id,p->vendor,p->device,paths[0]);
        goto out;
    }
    if (vfs->volumes[2]->readonly) { err=-FS_EROFS; goto out; }
    if (attempt_shutdown) { err=-ECANCELED; goto out; }
    err=marker_write(paths[0],"accel=attempt\n",14,false);
    if (!err) open_note(paths[0],true);
out:
    vfs_table_close(&attempt_table);
done:
    attempt_busy=false;
    return err;
}
