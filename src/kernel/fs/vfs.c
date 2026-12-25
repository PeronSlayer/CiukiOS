/* SPDX-License-Identifier: GPL-2.0-only */
#include "vfs.h"
#include "native_layout.h"
#include "native_namespace.h"
#pragma weak native_layout_views /* storage harnesses without the view table */
#pragma weak native_layout_map
#pragma weak nl_namespace_root_view
#pragma weak nl_namespace_root_target
#pragma weak nl_namespace_root_entry
#pragma weak nl_namespace_root_hidden
#pragma weak nl_namespace_child_view
#pragma weak nl_namespace_entry_kind
#pragma weak nl_namespace_child_hidden
#include <ciuki/system_settings.h>
#include "network_legacy.h"
#pragma weak np_close
#pragma weak np_handle_check
#include "../include/ciuki/vfs_hooks.h"
#include <ciuki/kernel.h>
#ifdef FS_HOST
#pragma weak klog_periodic
#pragma weak klog_diag
#define DIAG_LOG(fn,...) do { if (fn) fn(__VA_ARGS__); } while (0)
#else
#define DIAG_LOG(fn,...) fn(__VA_ARGS__)
#endif
/* The host can inspect waits without requiring kernel logging. */
static void tag_copy(char out[12],const char *tag) {
    unsigned i=0; if (!tag || !*tag) tag="metadata";
    for (;i<11 && tag[i];i++) out[i]=tag[i];
    for (;i<12;i++) out[i]=0;
}
/* Namespace snapshots may be sampled before acquiring the existing lock.
 * Atomic scalar/byte access avoids a host data race; volume snapshots are
 * always taken while namespace is held and survive every VFS_IO phase. */
static struct vfs_hold_info holder_snapshot(const struct vfs_hold_info *h) {
    struct vfs_hold_info out={0};
    for (unsigned i=0;i<16;i++) out.task.name[i]=__atomic_load_n(&h->task.name[i],__ATOMIC_RELAXED);
    out.task.id=__atomic_load_n(&h->task.id,__ATOMIC_RELAXED);
    for (unsigned i=0;i<12;i++) out.op[i]=__atomic_load_n(&h->op[i],__ATOMIC_RELAXED);
    for (unsigned i=0;i<12;i++) out.site[i]=__atomic_load_n(&h->site[i],__ATOMIC_RELAXED);
    out.file_read=__atomic_load_n(&h->file_read,__ATOMIC_RELAXED);
    out.read_bytes=__atomic_load_n(&h->read_bytes,__ATOMIC_RELAXED);
    out.cache_hits=__atomic_load_n(&h->cache_hits,__ATOMIC_RELAXED);
    out.chain_steps=__atomic_load_n(&h->chain_steps,__ATOMIC_RELAXED);
    out.fat_reads=__atomic_load_n(&h->fat_reads,__ATOMIC_RELAXED);
    out.started=__atomic_load_n(&h->started,__ATOMIC_RELAXED);
    out.attribution=__atomic_load_n(&h->attribution,__ATOMIC_RELAXED);
    return out;
}
static void namespace_publish(struct vfs *v,const struct fs_task_identity *task,const char *tag) {
    for (unsigned i=0;i<16;i++) __atomic_store_n(&v->namespace_owner.task.name[i],task->name[i],__ATOMIC_RELAXED);
    __atomic_store_n(&v->namespace_owner.task.id,task->id,__ATOMIC_RELAXED);
    char op[12]; tag_copy(op,tag);
    for (unsigned i=0;i<12;i++) __atomic_store_n(&v->namespace_owner.op[i],op[i],__ATOMIC_RELAXED);
}
static void namespace_owner(struct vfs *v,const struct vfs_request *r) {
    struct fs_task_identity task=fs_request_identity(r);
    namespace_publish(v,&task,r ? r->operation : "metadata");
    vfs_site_locked(v,r && r->site ? r->site : "vfs");
    __atomic_store_n(&v->namespace_owner.attribution,
        (r && r->operation && *r->operation ? VFS_ATTR_OPERATION : 0) |
        (r && r->site && *r->site ? VFS_ATTR_SITE : 0),__ATOMIC_RELAXED);
}
void vfs_tag_locked(struct vfs *v,const char *tag) {
    char op[12]; tag_copy(op,tag);
    uint8_t bit=tag && *tag ? VFS_ATTR_OPERATION : 0;
    for (unsigned d=0;d<26;d++) if (v->active&(1u<<d)) {
        memcpy(v->holds[d].op,op,sizeof(op));
        v->holds[d].attribution=(v->holds[d].attribution & ~VFS_ATTR_OPERATION) | bit;
    }
    for (unsigned i=0;i<12;i++) __atomic_store_n(&v->namespace_owner.op[i],op[i],__ATOMIC_RELAXED);
    uint8_t attribution=(__atomic_load_n(&v->namespace_owner.attribution,__ATOMIC_RELAXED) & ~VFS_ATTR_OPERATION) | bit;
    __atomic_store_n(&v->namespace_owner.attribution,attribution,__ATOMIC_RELAXED);
}
void vfs_site_locked(struct vfs *v,const char *site) {
    char name[12]; tag_copy(name,site);
    uint8_t bit=site && *site ? VFS_ATTR_SITE : 0;
    for (unsigned d=0;d<26;d++) if (v->active&(1u<<d)) {
        memcpy(v->holds[d].site,name,sizeof(name));
        v->holds[d].attribution=(v->holds[d].attribution & ~VFS_ATTR_SITE) | bit;
    }
    for (unsigned i=0;i<12;i++) __atomic_store_n(&v->namespace_owner.site[i],name[i],__ATOMIC_RELAXED);
    __atomic_store_n(&v->namespace_owner.attribution,
        (__atomic_load_n(&v->namespace_owner.attribution,__ATOMIC_RELAXED) & ~VFS_ATTR_SITE) | bit,__ATOMIC_RELAXED);
}
/* Public legacy VFS operations are an explicit caller family. The raw tag
 * API never turns a missing site into explicit attribution. */
static void operation_tag(struct vfs *v,const char *tag) {
    vfs_tag_locked(v,tag);
    if (!(__atomic_load_n(&v->namespace_owner.attribution,__ATOMIC_RELAXED)&VFS_ATTR_SITE))
        vfs_site_locked(v,"vfs");
}
static char first_drive(uint32_t mask) {
    for (unsigned d=0;d<26;d++) if (mask&(1u<<d)) return (char)('A'+d);
    return '-';
}
static struct vfs_pending_waits waits_detach(struct vfs *v) {
    struct vfs_pending_waits pending=v->diagnostic_pending;
    v->diagnostic_pending.count=0; return pending;
}
static void wait_capture(struct vfs_pending_waits *pending,uint32_t start,char drive,char holder,const char *reason,
                        const struct fs_task_identity *task,const struct vfs_hold_info *owner) {
    uint32_t ms=fs_now_ms()-start;
    if (ms<100) return;
    /* Admission has at most two waits in a turn; repeated file waits end
     * their turn with vfs_unlock before retrying. */
    if (pending->count<2) pending->records[pending->count++]=(struct vfs_wait_record){
        .task=*task,.owner=*owner,.ms=ms,.drive=drive,.holder=holder,.reason=reason};
}
struct hold_record { struct vfs_hold_info owner; uint32_t ms,waiters; char drive; };
/* fx-syswait: open and close the holder's CPU/blocked attribution. */
#pragma weak fs_task_clock /* harnesses that link vfs.c without fs_port.c */
static void hold_clock_start(struct vfs_hold_info *h) {
    h->cpu_ms=h->blocked_ms=0;
    if (fs_task_clock) fs_task_clock(&h->cpu_ms,&h->blocked_ms);
}
static void hold_clock_end(struct vfs_hold_info *h) {
    uint32_t cpu=0,blocked=0; if (fs_task_clock) fs_task_clock(&cpu,&blocked);
    h->cpu_ms=cpu-h->cpu_ms; h->blocked_ms=blocked-h->blocked_ms;
}
/* fx-syswait: a volume/namespace wait this long is a stall another program
 * caused; it is a periodic (always kept) record, shorter ones stay verbose
 * diagnostics. The directive's bound for an interactive wait is ~100 ms. */
#define VFS_WAIT_RECORD_MS 250u
static unsigned budget_drive(char drive) { return drive>='A' && drive<='Z' ? (unsigned)(drive-'A') : 26; }
static bool budget_allow(struct vfs_contention_budget *b,uint32_t ms,bool hold) {
    unsigned *count=hold ? &b->holds : &b->waits;
    uint32_t *max=hold ? &b->hold_max_ms : &b->wait_max_ms;
    uint32_t *suppressed=hold ? &b->hold_suppressed : &b->wait_suppressed;
    if (ms>*max) *max=ms;
    if (*count<8) { (*count)++; return true; }
    if (*suppressed<UINT32_MAX) (*suppressed)++;
    return false;
}
/* Called only at an unlocked boundary, after volume waiters are woken.
 * The existing identity lock serializes counters; no sink runs under it.
 * A sink may yield/reenter VFS without borrowing this turn's snapshots. */
static void diagnostics_publish(struct vfs *v,const struct hold_record *holds,unsigned count,
                                const struct vfs_pending_waits *pending) {
    /* fx-q3load: an unlock with no long hold, no recorded wait, no suppressed
     * record owed a summary and no new description fault has nothing to
     * count or publish; the budgets it would only restart are restarted by
     * the next call that uses them. This was an identity-lock round trip and
     * a 27-budget scan in every vfs_unlock. A stale read only moves the
     * record to the next unlock. */
    if (!count && !pending->count && !__atomic_load_n(&v->diagnostic_owed,__ATOMIC_RELAXED) &&
        __atomic_load_n(&v->slot_faults,__ATOMIC_RELAXED)==__atomic_load_n(&v->slot_faults_logged,__ATOMIC_RELAXED)) return;
    struct vfs_contention_budget summary[27];
    bool hold_allowed[27],hold_logged[27],wait_allowed[2]; uint32_t now=fs_now_ms();
    fs_lock_take(&v->identity_lock);
    for (unsigned d=0;d<27;d++) {
        struct vfs_contention_budget *b=&v->diagnostic_budget[d];
        summary[d].valid=b->valid && now-b->start>=2000 && (b->hold_suppressed || b->wait_suppressed);
        if (summary[d].valid) summary[d]=*b;
        if (!b->valid || now-b->start>=2000) *b=(struct vfs_contention_budget){.start=now,.valid=true};
    }
    for (unsigned i=0;i<count;i++) {
        /* Private reads have no drive reservation. Keep their latency out
         * of the physical hold maxima/suppression and observer budget. */
        hold_allowed[i]=holds[i].owner.file_read || budget_allow(&v->diagnostic_budget[budget_drive(holds[i].drive)],holds[i].ms,true);
        hold_logged[i]=!v->hold_log_valid || now-v->hold_log_time>=1000;
        if(hold_allowed[i] && hold_logged[i]){v->hold_log_valid=true;v->hold_log_time=now;}
    }
    for (unsigned i=0;i<pending->count;i++) wait_allowed[i]=budget_allow(&v->diagnostic_budget[budget_drive(pending->records[i].drive)],pending->records[i].ms,false);
    /* fx-q3stab: a broken description publication is always kept. */
    uint32_t faults=v->slot_faults, fault_refs=v->slot_fault_refs; unsigned fault_index=v->slot_fault_index;
    char fault_site[12],fault_op[12]; memcpy(fault_site,v->slot_fault_site,sizeof(fault_site)); fault_site[11]=0;
    memcpy(fault_op,v->slot_fault_op,sizeof(fault_op)); fault_op[11]=0;
    struct fs_task_identity fault_task=v->slot_fault_task; fault_task.name[15]=0;
    bool fault_new=faults!=v->slot_faults_logged; v->slot_faults_logged=faults;
    bool owed=false;
    for (unsigned d=0;d<27;d++) owed|=v->diagnostic_budget[d].hold_suppressed || v->diagnostic_budget[d].wait_suppressed;
    __atomic_store_n(&v->diagnostic_owed,owed,__ATOMIC_RELAXED);
    fs_lock_drop(&v->identity_lock);
    if (fault_new) DIAG_LOG(klog_periodic,"[storage] vfs_description fault count=%u slot=%u refs=%u site=%s task=%s#%u op=%s",
        faults,fault_index,fault_refs,fault_site,fault_task.name[0] ? fault_task.name : "none",fault_task.id,fault_op[0] ? fault_op : "-");
    for (unsigned d=0;d<27;d++) if (summary[d].valid) {
        DIAG_LOG(klog_periodic,"[storage] vfs_contention drive=%c hold_suppressed=%u wait_suppressed=%u hold_max_ms=%u wait_max_ms=%u",
            d<26 ? 'A'+d : '-',summary[d].hold_suppressed,summary[d].wait_suppressed,summary[d].hold_max_ms,summary[d].wait_max_ms);
    }
    for (unsigned i=0;i<count;i++) if (hold_allowed[i]) {
        if(hold_logged[i]) DIAG_LOG(klog_periodic,"[storage] vfs_hold drive=%c ms=%u task=%s#%u op=%s site=%s waiters=%u tagged=%u read_bytes=%u cache_hits=%u chain_steps=%u fat_reads=%u scope=%s cpu_ms=%u blocked_ms=%u",
            holds[i].drive,holds[i].ms,holds[i].owner.task.name,holds[i].owner.task.id,holds[i].owner.op,holds[i].owner.site,holds[i].waiters,holds[i].owner.attribution,holds[i].owner.read_bytes,holds[i].owner.cache_hits,holds[i].owner.chain_steps,holds[i].owner.fat_reads,holds[i].owner.file_read?"file":"drive",
            holds[i].owner.cpu_ms,holds[i].owner.blocked_ms);
        if (vfs_hold_observer) vfs_hold_observer(holds[i].drive,holds[i].ms,&holds[i].owner,holds[i].waiters);
    }
    for (unsigned i=0;i<pending->count;i++) if (wait_allowed[i]) {
        const struct vfs_wait_record *r=&pending->records[i];
        DIAG_LOG((r->ms>=VFS_WAIT_RECORD_MS ? klog_periodic : klog_diag),"[storage] vfs_wait drive=%c ms=%u holder=%c reason=%s task=%s#%u holder_task=%s#%u op=%s site=%s",
            r->drive,r->ms,r->holder,r->reason,r->task.name,r->task.id,
            r->owner.task.name[0] ? r->owner.task.name : "none",r->owner.task.id,r->owner.op[0] ? r->owner.op : "metadata",r->owner.site[0] ? r->owner.site : "vfs");
        if (vfs_wait_observer) vfs_wait_observer(r->drive,r->ms,r->holder,r->reason,&r->task,&r->owner);
    }
}
static void namespace_take(struct vfs *v,uint32_t mask) {
    /* Same FIFO try as fs_lock_take. Sample a previous holder and build
     * the wait record only on contention. Keep the lock attribution. */
    if (fs_lock_try_take(&v->lock)) {
#ifndef FS_HOST
        struct cost_probe *cost=fs_cost();
        if (cost) cost->locks++;
#endif
        namespace_owner(v,fs_request_current());
        return;
    }
    uint32_t start=fs_now_ms();
    char holder=__atomic_load_n(&v->holder,__ATOMIC_RELAXED);
    struct vfs_hold_info owner=holder_snapshot(&v->namespace_owner);
    struct fs_task_identity task=fs_request_identity(fs_request_current());
    fs_lock_take(&v->lock);
    wait_capture(&v->diagnostic_pending,start,first_drive(mask),holder,"namespace",&task,&owner);
    namespace_owner(v,fs_request_current());
}
/* f2-03 integration notes: weak observers keep the F1 harness independent.
 * 1. Detach respects native opens and invalidates mount-lifetime identities.
 * 2. Native/legacy share claims use the same lock and bidirectional matrix.
 * 3. Legacy mutations update native cached metadata/identities under that lock.
 * 4. The final legacy close releases retained open-unlinked chains exactly once.
 * 5. Legacy namespace mutations respect native cwd/open-directory pins.
 * 6. Native rmdir/replacement also honors legacy per-drive cwd pins. */
/* dep_*: the entry naming `parent` (f1-89 walk dependency); dep_index
 * UINT32_MAX for the root, which nothing names. */
struct resolved { unsigned drive; uint32_t parent, dep_parent, dep_index; char name[FS_NAME_BYTES]; };
/* RK 26.4: role templates retain locations for 677/337/2729 names and
 * 32/16/64 paths. Allocate each row only on use; allocation failure is a
 * cache miss. Every volume publication and media replacement invalidates it.
 * Permission checks still run in the caller before the legacy path lookup. */
struct vfs_cached_path {
    struct vfs_cached_path *next;
    struct fat_volume *volume;
    uint64_t sequence, epoch;
    uint32_t generation, media;
    char path[FS_PATH_BYTES];
    struct resolved resolved;
};
struct vfs_cached_name {
    struct vfs_cached_name *next;
    struct fat_volume *volume;
    uint64_t sequence, epoch;
    uint32_t generation, media, parent;
    char *name; /* exact query, including alias spelling; allocated to length */
    struct fat_entry entry;
};
struct vfs_lookup_cache {
    struct vfs_cached_name *names, *find[2]; /* last exact find hit and miss */
    struct vfs_cached_path *paths;
    unsigned names_used, paths_used;
};
static unsigned lookup_role(void)
{
    const struct system_perf *p=system_performance ? system_performance() : 0;
    return p && p->role<=2 ? p->role : 0;
}
static struct vfs_lookup_cache *lookup_cache(struct vfs *v)
{
    if (!v->lookup_cache) {
        v->lookup_cache=fs_alloc(sizeof(*v->lookup_cache));
        if (v->lookup_cache) memset(v->lookup_cache,0,sizeof(*v->lookup_cache));
    }
    return v->lookup_cache;
}
static void lookup_cache_free(struct vfs *v)
{
    struct vfs_lookup_cache *c=v->lookup_cache;
    if (!c) return;
    while (c->names) { struct vfs_cached_name *p=c->names; c->names=p->next; fs_free(p->name); fs_free(p); }
    while (c->paths) { struct vfs_cached_path *p=c->paths; c->paths=p->next; fs_free(p); }
    for (unsigned i=0;i<2;i++) if (c->find[i]) { fs_free(c->find[i]->name); fs_free(c->find[i]); }
    fs_free(c); v->lookup_cache=0;
}
static bool cached_volume(struct vfs *v,unsigned drive,struct fat_volume *vol,uint64_t sequence,uint32_t generation,uint32_t media,uint64_t epoch)
{
    return epoch==v->lookup_epoch && vol && !vol->layout_recovery && !vol->layout_probe_pending && vol==v->volumes[drive] && vol->mutation_sequence==sequence &&
        v->generation[drive]==generation && vol->dev->media_generation==media;
}
void vfs_init(struct vfs *v) {
    memset(v,0,sizeof(*v)); fs_lock_init(&v->lock); fs_lock_classify(&v->lock,1,'-');
    fs_lock_init(&v->identity_lock); fs_lock_init(&v->watch_poll_lock);
    v->holder='-';
    fs_event_init(&v->volume_changed); fs_event_init(&v->startup_event);
    for (unsigned d=0;d<26;d++) { fs_lock_init(&v->volume_lock[d]); fs_lock_classify(&v->volume_lock[d],2,'A'+d); }
}
void vfs_network_destroy(struct vfs *) __attribute__((weak));
static void watch_free(struct vfs_watch *);
static void watch_drive_changed(struct vfs *, unsigned, struct fs_ro_volume *);
static void ro_changed(void *, struct fs_ro_volume *, const struct fs_ro_change *);
void vfs_destroy(struct vfs *v) {
    if (files_detach) files_detach(v);
    if (vfs_network_destroy) vfs_network_destroy(v);
    vfs_chain_forget(v,0);
    lookup_cache_free(v);
    for (unsigned i=0;i<VFS_WATCHES;i++) { watch_free(v->watches[i]); v->watches[i]=0; }
    for (unsigned d=0;d<26;d++) fs_lock_destroy(&v->volume_lock[d]);
    fs_event_destroy(&v->startup_event);
    fs_event_destroy(&v->volume_changed); fs_lock_destroy(&v->watch_poll_lock); fs_lock_destroy(&v->identity_lock); fs_lock_destroy(&v->lock);
}
static void volume_mutexes(struct vfs *v,uint32_t mask,bool take) {
    for (unsigned i=0;i<26;i++) {
        unsigned d=take ? i : 25-i;
        if (mask & (1u<<d)) { if (take) fs_lock_take(&v->volume_lock[d]); else fs_lock_drop(&v->volume_lock[d]); }
    }
}
struct vfs_waiter {
    struct vfs_waiter *next;
    uintptr_t token; /* f1-98: the waiting task, named by later tickets */
    uint32_t mask, ticket[26], started;
    struct vfs_file_identity *file; /* retained by the calling description */
    struct vfs_hold_info owner;
};
struct vfs_reader {
    struct vfs_reader *next;
    const bool *busy;
    unsigned drive;
    uintptr_t token; /* fx-safefirst: the reading task, named by its waiters */
    struct vfs_hold_info owner;
};
/* fx-safefirst (QEMU acc-safe-restart-shutdown, image 080f5cac): an
 * in-flight open-file read is a hold too. A publication step, an
 * incompatible metadata ticket or a shared-offset caller that waits for it
 * lends the reading task its priority (f1-98, fs_depend), exactly as for a
 * drive reservation or the writer turn; the object is the drive's reader
 * count, released by the reader at reader_end. Without the edge an idle-
 * class reader (the background UNIFIED.IMG check, a Win32 IDLE_PRIORITY_CLASS
 * process) preempted inside its read never ran again while normal-class
 * waiters kept the CPU busy: the guard waited for readers==0 forever and
 * every later C: operation queued behind its gate. The oldest matching
 * reader is named (the first to finish); never the caller itself. */
static uintptr_t reader_holder(const struct vfs *v,unsigned d,const bool *busy) {
    uintptr_t self=fs_task_token(), found=0;
    for (const struct vfs_reader *r=v->reader_owners;r;r=r->next)
        if (r->drive==d && r->token!=self && (!busy || r->busy==busy)) found=r->token;
    return found;
}
/* The task of a refused publication step whose gate (fx-23) closes
 * admission on drive d (vfs.h gate_token); 0 when none or the caller. */
static uintptr_t gate_holder(const struct vfs *v,unsigned d) {
    return v->publish_waiting[d] && v->gate_token[d]!=fs_task_token() ? v->gate_token[d] : 0;
}
static bool read_compatible(const char *op) {
    static const char *const immutable[]={"commit","mkdir","read","open","lookup","readdir","find","stat","chdir"};
    for (unsigned i=0;i<sizeof(immutable)/sizeof(*immutable);i++)
        if (!strncmp(op,immutable[i],12)) return true;
    return false;
}
static void request_wait(const struct vfs_request *r,uint64_t begin,uint32_t mask,enum vfs_wait_reason reason,int outcome) {
    if (!r || !r->wait) return;
    uint64_t elapsed=fs_request_now(r)-begin;
    if ((elapsed || outcome) && (!r->wait->valid || !r->wait->outcome)) *r->wait=(struct vfs_wait_info){r->owner,elapsed,mask,reason,outcome,true};
}
/* f1-98 (R2): whom a waiter for drive d depends on: the holder of the
 * drive's reservation or guard, else the queued waiter whose ticket is served
 * next (it must run to be admitted). In-flight open-file readers are several
 * short device phases, not one owner: nobody is named for them. A token
 * stays valid for its hold: a task is never stopped inside a VFS call
 * (native stops wait for the syscall to unwind, proc_stop). */
static uintptr_t drive_holder(struct vfs *v,unsigned d) {
    if ((v->reserved|v->mutating)&(1u<<d)) return v->hold_token[d];
    for (struct vfs_waiter *w=v->waiters;w;w=w->next)
        if ((w->mask&(1u<<d)) && w->ticket[d]==v->serving[d]) return w->token;
    return 0;
}
/* The calling task gives drive d's turn up (unlock, device-window pause or a
 * cancelled ticket): every waiter's edge to it on that drive ends here. */
static void drives_released(struct vfs *v,uint32_t mask) {
    for (unsigned d=0;d<26;d++) if (mask&(1u<<d)) fs_depend_release(&v->hold_token[d]);
}
/* Every queued ticket, including native untimed callers, is represented while
 * sleeping. Cancellation advances over holes without stealing a live ticket. */
static void advance_cancelled(struct vfs *v) {
    for (unsigned d=0;d<26;d++) {
        if (v->reserved & (1u<<d)) continue;
        uint32_t next=v->next[d];
        for (struct vfs_waiter *w=v->waiters;w;w=w->next)
            if ((w->mask&(1u<<d)) && (uint32_t)(w->ticket[d]-v->serving[d]) < (uint32_t)(next-v->serving[d])) next=w->ticket[d];
        v->serving[d]=next;
        if (next==v->next[d]) v->urgent_gate_valid[d]=false;
    }
}
/* fx-23: a refused publication step closes its drive to tickets issued
 * after the refusal (T23 trial f441c5bd: the step needs an instant with no
 * reservation and no queued ticket, and a stream of short desktop C:
 * operations kept one from ever occurring for ~50 s). Tickets issued before
 * it are served first; then the step runs (express reservation, below);
 * then the gated tickets follow in their order. */
static bool ticket_gated(const struct vfs *v,unsigned d,uint32_t ticket) {
    /* The writer turn's owner is never gated: a suspended step resumes only
     * through that turn (test_t23_holds: copy holds the turn, DOS waits). */
    if (v->turn_depth[d] && v->turn_owner[d]==fs_task_token()) return false;
    return v->publish_waiting[d] && (int32_t)(ticket-v->gate_ticket[d])>=0;
}
static int reserve_file_request(struct vfs *v,uint32_t mask,const struct vfs_request *request,
                                struct vfs_file_identity *file) {
    if (!request) request=fs_request_current();
    /* A caller already holding drives never waits behind a gate (fx-23). */
    bool gate_exempt=v->active!=0;
    mask &= VFS_ALL_DRIVES; mask &= ~v->active;
    if (mask && request && request->wait && !request->wait->outcome) request->wait->drives=mask;
    if (!mask) return vfs_request_check(request);
    struct vfs_waiter waiter={.next=v->waiters,.token=fs_task_token(),.mask=mask,.started=fs_now_ms()};
    /* f1-93: an operation that changes no file's chain (stat, lookup, find,
     * readdir, open, ...) is admitted while open-file readers are in flight,
     * the converse of reader_admitted; otherwise the desktop's stat waits
     * for another task's 64 KiB device read. Publication steps still wait
     * for those readers (guard_busy). */
    char tag[12]; tag_copy(tag,request && request->operation ? request->operation : v->namespace_owner.op);
    bool compatible=read_compatible(tag);
    for (unsigned d=0;d<26;d++) if (mask&(1u<<d)) {
        if (v->active && (v->next[d]!=v->serving[d] || (v->readers[d] && !compatible) || (v->mutating&(1u<<d)))) {
            if (request) return -FS_EBUSY;
            fs_panic("late volume reservation");
        }
    }
    for (unsigned d=0;d<26;d++) if (mask&(1u<<d)) waiter.ticket[d]=v->next[d]++;
    v->waiters=&waiter;
    uint32_t start=fs_now_ms(); char holder=first_drive((v->reserved|v->mutating) & mask);
    struct fs_task_identity task=request ? fs_request_identity(request) : holder_snapshot(&v->namespace_owner).task;
    char site[12]; tag_copy(site,request && request->site ? request->site : v->namespace_owner.site);
    char operation[12]; tag_copy(operation,request && request->operation ? request->operation : v->namespace_owner.op);
    uint8_t attribution=__atomic_load_n(&v->namespace_owner.attribution,__ATOMIC_RELAXED);
    if (request && request->operation) attribution=(attribution & ~VFS_ATTR_OPERATION) | (*request->operation ? VFS_ATTR_OPERATION : 0);
    if (request && request->site) attribution=(attribution & ~VFS_ATTR_SITE) | (*request->site ? VFS_ATTR_SITE : 0);
    waiter.file=file;
    waiter.owner=(struct vfs_hold_info){.task=task,.started=start,.attribution=attribution};
    memcpy(waiter.owner.op,operation,sizeof(operation));
    memcpy(waiter.owner.site,site,sizeof(site));
    struct vfs_hold_info owner=holder>='A' && holder<='Z' ? v->holds[holder-'A'] : (struct vfs_hold_info){0};
    for (unsigned d=0;d<26;d++) if (mask&(1u<<d)) v->diagnostic_waiters[d]++;
    uint64_t request_start=request ? fs_request_now(request) : 0;
    struct vfs_pending_waits pending=waits_detach(v);
    int error=0;
    for (;;) {
        error=vfs_request_check(request);
        bool ready=true;
        for (unsigned d=0;d<26;d++) if ((mask&(1u<<d)) &&
            (waiter.ticket[d]!=v->serving[d] || (v->readers[d] && !compatible) || (v->mutating&(1u<<d)) ||
             (v->reserved&(1u<<d)) || (!gate_exempt && ticket_gated(v,d,waiter.ticket[d])))) ready=false;
        if (error || ready) break;
        /* f1-98: lend this waiter's priority to the task it waits for on its
         * first unready drive while it sleeps. */
        uintptr_t needed=0; const void *object=0;
        for (unsigned d=0;d<26 && !needed;d++) if (mask&(1u<<d)) {
            if (waiter.ticket[d]!=v->serving[d] || ((v->mutating|v->reserved)&(1u<<d))) {
                needed=drive_holder(v,d); object=&v->hold_token[d];
            } else if (!gate_exempt && ticket_gated(v,d,waiter.ticket[d])) { /* fx-safefirst */
                needed=gate_holder(v,d); object=&v->gate_token[d];
            } else if (v->readers[d] && !compatible) {
                needed=reader_holder(v,d,0); object=&v->readers[d];
            }
        }
        fs_depend(needed,object,FS_DEPEND_DRIVE);
        if (request) {
            fs_lock_drop(&v->lock); fs_request_pause(request); (void)fs_lock_retake(&v->lock,VFS_WAIT_NAMESPACE);
        } else fs_event_wait(&v->volume_changed,&v->lock);
    }
    fs_depend(0,0,0);
    struct vfs_waiter **link=&v->waiters;
    while (*link!=&waiter) link=&(*link)->next;
    *link=waiter.next;
    for (unsigned d=0;d<26;d++) if (mask&(1u<<d)) v->diagnostic_waiters[d]--;
    v->diagnostic_pending=pending;
    request_wait(request,request_start,mask,VFS_WAIT_VOLUME,error);
    wait_capture(&v->diagnostic_pending,start,first_drive(mask),holder,error==-VFS_ETIMEOUT ? "volume:timeout" : error ? "volume:cancelled" : "volume",&task,&owner);
    if (error) { advance_cancelled(v); drives_released(v,mask); fs_event_wake(&v->volume_changed); return error; }
    v->reserved |= mask;
    for (unsigned d=0;d<26;d++) if (mask&(1u<<d)) {
        v->hold_token[d]=waiter.token;
        v->holds[d]=(struct vfs_hold_info){.task=task,.started=fs_now_ms(),.attribution=attribution};
        hold_clock_start(&v->holds[d]);
        const struct vfs_request *r=fs_request_current();
        if(r && r->read_evidence){v->holds[d].read_bytes=r->read_evidence->bytes;v->holds[d].cache_hits=r->read_evidence->hits;v->holds[d].chain_steps=r->read_evidence->chain_steps;v->holds[d].fat_reads=r->read_evidence->fat_reads;}
        memcpy(v->holds[d].op,operation,sizeof(operation));
        memcpy(v->holds[d].site,site,sizeof(site));
    }
    v->active_tickets |= mask;
    /* A free additional letter can precede an existing one. Reacquire the
     * complete set in order, retaining all reservations under namespace. */
    volume_mutexes(v,v->active,false); v->active |= mask;
    volume_mutexes(v,v->active,true);
    namespace_publish(v,&task,operation);
    for (unsigned i=0;i<12;i++) __atomic_store_n(&v->namespace_owner.site[i],site[i],__ATOMIC_RELAXED);
    __atomic_store_n(&v->namespace_owner.attribution,attribution,__ATOMIC_RELAXED);
    __atomic_store_n(&v->holder,first_drive(v->active),__ATOMIC_RELAXED);
    return 0;
}
static int reserve_request(struct vfs *v,uint32_t mask,const struct vfs_request *request) {
    return reserve_file_request(v,mask,request,0);
}
/* Void cleanup reservations suppress cancellation, but a new hold still
 * starts at the caller's current evidence frontier, not at counter zero. */
static void legacy_read_baseline(struct vfs *v,uint32_t prior,const struct vfs_request *r) {
    if (!r || !r->read_evidence) return;
    for (unsigned d=0;d<26;d++) if ((v->active&~prior)&(1u<<d)) {
        v->holds[d].read_bytes=r->read_evidence->bytes;
        v->holds[d].cache_hits=r->read_evidence->hits;
        v->holds[d].chain_steps=r->read_evidence->chain_steps;
        v->holds[d].fat_reads=r->read_evidence->fat_reads;
    }
}
void vfs_reserve_file_locked(struct vfs *v,uint32_t mask,struct vfs_file_identity *file) {
    const struct vfs_request *r=fs_request_current(); uint32_t prior=v->active;
    struct fs_request_scope scope; fs_request_enter(&scope,0);
    (void)reserve_file_request(v,mask,0,file); fs_request_leave(&scope);
    legacy_read_baseline(v,prior,r);
}
/* T23 c42f556e: an admission-style reservation that ends at the request's
 * deadline (cleanly withdrawn, nothing reserved) for a caller that already
 * holds the namespace; the storage shutdown preflight uses it. */
int vfs_reserve_request_locked(struct vfs *v,uint32_t mask,const struct vfs_request *request) {
    struct fs_request_scope scope; fs_request_enter(&scope,request);
    int error=reserve_request(v,mask,request); fs_request_leave(&scope);
    return error;
}
void vfs_reserve_locked(struct vfs *v,uint32_t mask) {
    /* fx-q3load: no new drive (the namespace-only hold of vfs_lock(v,0), or a
     * set already active) reserves nothing: reserve_file_request returns
     * before any ticket and the baseline below finds no new letter. */
    if (!(mask&VFS_ALL_DRIVES&~v->active)) return;
    /* Legacy void helpers cannot return partial admission. They are also used
     * to retire published references; only int-returning admission may cancel. */
    const struct vfs_request *r=fs_request_current(); uint32_t prior=v->active;
    struct fs_request_scope scope; fs_request_enter(&scope,0);
    (void)reserve_request(v,mask,0); fs_request_leave(&scope);
    legacy_read_baseline(v,prior,r);
}
/* fx-ntfsreparse: a walk that already holds letters (a junction to another
 * volume met while the namespace and the link's letter are held) takes the
 * new letters only when no other task is queued for, reading or changing
 * them, so it never waits while holding (vfs.h lock order) and never meets
 * reserve_file_request's late-reservation panic; -FS_EBUSY otherwise. */
int vfs_reserve_try_locked(struct vfs *v,uint32_t mask) {
    mask &= VFS_ALL_DRIVES & ~v->active;
    if (!mask) return 0;
    const struct vfs_request *request=fs_request_current();
    char tag[12]; tag_copy(tag,request && request->operation ? request->operation : v->namespace_owner.op);
    bool compatible=read_compatible(tag);
    for (unsigned d=0;d<26;d++) if (mask&(1u<<d)) {
        if (v->next[d]!=v->serving[d] || (v->readers[d] && !compatible) || ((v->mutating|v->reserved)&(1u<<d)) ||
            (!v->active && ticket_gated(v,d,v->next[d]))) return -FS_EBUSY;
    }
    vfs_reserve_locked(v,mask);
    return mask & ~v->active ? -FS_EBUSY : 0;
}
static int admit_request(struct vfs *v,uint32_t mask,const struct vfs_request *request) {
    if (!request) request=fs_request_current();
    if (!request) { vfs_lock(v,mask); return 0; }
    if (request->wait && !request->wait->valid) request->wait->drives=mask;
    int error; uint32_t start=fs_now_ms(); uint64_t begin=fs_request_now(request);
    struct vfs_hold_info owner=holder_snapshot(&v->namespace_owner);
    struct fs_task_identity task=fs_request_identity(request);
    char holder=__atomic_load_n(&v->holder,__ATOMIC_RELAXED);
    bool blocked=false;
    while (!fs_lock_try_take(&v->lock)) {
#ifndef FS_HOST
        if (!blocked) fs_lock_self_check(&v->lock,false); /* fx-e500boot: the namespace is not recursive */
#endif
        if ((error=vfs_request_check(request))) {
            if (blocked) fs_depend(0,0,0);
            request_wait(request,begin,mask,VFS_WAIT_NAMESPACE,error);
            struct vfs_pending_waits pending={0};
            wait_capture(&pending,start,first_drive(mask),holder,error==-VFS_ETIMEOUT ? "namespace:timeout" : "namespace:cancelled",&task,&owner);
            diagnostics_publish(v,0,0,&pending);
            return error;
        }
        /* f1-98: the namespace owner holds the drives being reserved. */
        blocked=true; fs_depend(fs_lock_holder(&v->lock),&v->lock,FS_DEPEND_DRIVE);
        fs_request_pause(request);
    }
    if (blocked) fs_depend(0,0,0);
    request_wait(request,begin,mask,VFS_WAIT_NAMESPACE,0);
    wait_capture(&v->diagnostic_pending,start,first_drive(mask),holder,"namespace",&task,&owner);
    namespace_owner(v,request);
    error=reserve_request(v,mask,request);
    if (error) {
        struct vfs_pending_waits pending=waits_detach(v);
        fs_lock_drop(&v->lock); diagnostics_publish(v,0,0,&pending); return error;
    }
    v->default_drive=26; return 0;
}

int vfs_admit(struct vfs *v,uint32_t mask,const struct vfs_request *request) {
    struct fs_request_scope scope;
    fs_request_enter(&scope,request ? request : fs_request_current());
    int error=admit_request(v,mask,request);
    fs_request_leave(&scope); return error;
}

void vfs_lock(struct vfs *v,uint32_t mask) {
    namespace_take(v,mask); vfs_reserve_locked(v,mask); v->default_drive=26;
}
void vfs_unlock(struct vfs *v) {
    uint32_t mask=v->active,tickets=v->active_tickets;
    /* Namespace-only users release no drive, ticket or dependency. All
     * cancellations advance at the cancelling/releasing operation itself.
     * Keep the full diagnostics path whenever there is anything to publish. */
    if (!mask && !tickets && !v->waiters && !v->read_report_valid && !v->diagnostic_pending.count &&
        !__atomic_load_n(&v->diagnostic_owed,__ATOMIC_RELAXED) &&
        __atomic_load_n(&v->slot_faults,__ATOMIC_RELAXED)==__atomic_load_n(&v->slot_faults_logged,__ATOMIC_RELAXED)) {
        __atomic_store_n(&v->holder,'-',__ATOMIC_RELAXED);
        fs_lock_drop(&v->lock);
        return;
    }
    struct hold_record holds[27];
    unsigned count=0;
    struct vfs_pending_waits pending=waits_detach(v);
    uint32_t released=fs_now_ms();
    for (unsigned d=0;d<26;d++) if (mask&(1u<<d)) {
        struct vfs_hold_info h=v->holds[d]; uint32_t held=released-h.started; hold_clock_end(&h);
        const struct vfs_request *r=fs_request_current();
        if(r && r->read_evidence){h.read_bytes=r->read_evidence->bytes;h.cache_hits=r->read_evidence->hits-h.cache_hits;h.chain_steps=r->read_evidence->chain_steps-h.chain_steps;h.fat_reads=r->read_evidence->fat_reads-h.fat_reads;}
        if (held>=50) {
            holds[count].owner=h; holds[count].ms=held;
            holds[count].waiters=v->diagnostic_waiters[d]; holds[count++].drive='A'+d;
        }
        memset(&v->holds[d],0,sizeof(v->holds[d]));
        v->hold_token[d]=0;
    }
    if(v->read_report_valid){
        holds[count++]=(struct hold_record){v->read_report,v->read_report_ms,0,(char)('A'+v->read_report_drive)};
        v->read_report_valid=false;
    }
    drives_released(v,mask);
    v->active=0; v->active_tickets=0; v->reserved &= ~mask; v->mutating &= ~mask;
    for (unsigned d=0;d<26;d++) if (tickets&(1u<<d)) v->serving[d]++;
    advance_cancelled(v);
    __atomic_store_n(&v->holder,'-',__ATOMIC_RELAXED);
    volume_mutexes(v,mask,false); fs_lock_drop(&v->lock);
    if (mask) fs_event_wake(&v->volume_changed);
    diagnostics_publish(v,holds,count,&pending);
}
struct vfs_io_state vfs_io_begin_locked(struct vfs *v) { return vfs_io_begin_mode_locked(v,VFS_WINDOW_NONE); }
struct vfs_io_state vfs_io_begin_mode_locked(struct vfs *v,enum vfs_window mode) {
    struct vfs_io_state state={.drives=v->active,.default_drive=v->default_drive,.logical=true,
        .diagnostics=waits_detach(v)};
    uintptr_t self=fs_task_token();
    for (unsigned d=0;d<26;d++) if (v->active&(1u<<d)) {
        __atomic_store_n(&v->io_owner[d],self,__ATOMIC_RELAXED); v->io_mode[d]=(uint8_t)mode;
        v->io_sequence[d]=v->volumes[d] ? v->volumes[d]->mutation_sequence : 0;
    }
    for (unsigned d=0;d<26;d++) if ((v->active&(1u<<d)) &&
        (!v->volumes[d] || !v->volumes[d]->dev || !v->volumes[d]->dev->logical)) state.logical=false;
    /* A logical provider can enter the outer physical VFS. Retain its
     * mutation guard, but no inner mutex across the outer namespace entry. */
    /* The mutation guard serializes FAT workspace/publication, and readers
     * use private workspaces. No physical FS mutex (and its preemption hold)
     * may cover filesystem/device work. This also applies to physical disks. */
    volume_mutexes(v,v->active,false);
    /* Transfer lifetime/ordering ownership to the mutation guard. It is
     * distinct from the FIFO metadata ticket and never borrowed by a data
     * reader. Repeated FAT phases retain this guard, preserving every C2
     * boundary while no ticket spans a transport wait. */
    uint32_t tickets=v->active_tickets;
    v->mutating|=v->active; v->reserved&=~v->active;
    v->active=0; v->active_tickets=0;
    for (unsigned d=0;d<26;d++) if (tickets&(1u<<d)) v->serving[d]++;
    advance_cancelled(v);
    if (tickets) fs_event_wake(&v->volume_changed);
    __atomic_store_n(&v->holder,'-',__ATOMIC_RELAXED);
    fs_lock_drop(&v->lock); return state;
}
void vfs_io_end_locked(struct vfs *v,struct vfs_io_state state) {
    uint32_t mask=state.drives;
    (void)fs_lock_retake(&v->lock,VFS_WAIT_NAMESPACE);
    for (unsigned d=0;d<26;d++) if (mask&(1u<<d)) { __atomic_store_n(&v->io_owner[d],0,__ATOMIC_RELAXED); v->io_mode[d]=0; }
    volume_mutexes(v,mask,true); v->active=mask;
    v->diagnostic_pending=state.diagnostics;
    char drive=first_drive(mask);
    if (drive>='A' && drive<='Z') {
        namespace_publish(v,&v->holds[drive-'A'].task,v->holds[drive-'A'].op);
        const struct vfs_hold_info *h=&v->holds[drive-'A'];
        for (unsigned i=0;i<12;i++) __atomic_store_n(&v->namespace_owner.site[i],h->site[i],__ATOMIC_RELAXED);
        __atomic_store_n(&v->namespace_owner.attribution,h->attribution,__ATOMIC_RELAXED);
    }
    else namespace_owner(v,fs_request_current());
    v->default_drive=state.default_drive;
    __atomic_store_n(&v->holder,first_drive(mask),__ATOMIC_RELAXED);
}
/* f1-93 device windows. A VFS_IO_MODE owner gives the drive's guard up
 * around one device call of a logical provider: the hold ends (and is
 * reported as a segment), waiters run, and the guard is readmitted through
 * the ordinary FIFO reservation, uncancellably, with the same attribution.
 * transaction_users keeps the letter attached meanwhile. */
static void lifetime_begin(struct vfs *v,unsigned d,struct vfs_lifetime *pin) {
    *pin=(struct vfs_lifetime){.next=v->lifetimes,.owner=holder_snapshot(&v->namespace_owner),.drive=d};
    const struct vfs_node *node=v->io_file[d];
    if (node) {
        size_t n=strlen(node->entry.name); if (n>=sizeof(pin->file)) n=sizeof(pin->file)-1;
        memcpy(pin->file,node->entry.name,n); pin->file[n]=0;
    }
    v->lifetimes=pin; v->transaction_users[d]++;
}
static void lifetime_end(struct vfs *v,struct vfs_lifetime *pin) {
    struct vfs_lifetime **link=&v->lifetimes;
    while (*link && *link!=pin) link=&(*link)->next;
    if (*link) { *link=pin->next; v->transaction_users[pin->drive]--; }
}
static void window_pause(struct vfs *v,unsigned d,struct vfs_hold_info *saved,struct vfs_lifetime *pin) {
    struct hold_record record; unsigned count=0;
    fs_lock_take(&v->lock);
    *saved=v->holds[d];
    struct vfs_hold_info report=*saved; hold_clock_end(&report);
    const struct vfs_request *r=fs_request_current();
    if(r && r->read_evidence){report.read_bytes=r->read_evidence->bytes;report.cache_hits=r->read_evidence->hits-saved->cache_hits;report.chain_steps=r->read_evidence->chain_steps-saved->chain_steps;report.fat_reads=r->read_evidence->fat_reads-saved->fat_reads;}
    uint32_t held=fs_now_ms()-saved->started;
    if (held>=50) { record=(struct hold_record){report,held,v->diagnostic_waiters[d],(char)('A'+d)}; count=1; }
    memset(&v->holds[d],0,sizeof(v->holds[d]));
    v->hold_token[d]=0; drives_released(v,1u<<d);
    v->mutating&=~(1u<<d);
    __atomic_store_n(&v->io_owner[d],0,__ATOMIC_RELAXED); v->io_mode[d]=0;
    lifetime_begin(v,d,pin); v->window_pauses++;
    fs_event_wake(&v->volume_changed);
    fs_lock_drop(&v->lock);
    struct vfs_pending_waits none={0};
    if (count) diagnostics_publish(v,&record,count,&none);
}
static void window_resume(struct vfs *v,unsigned d,const struct vfs_hold_info *saved,enum vfs_window mode,struct vfs_lifetime *pin) {
    fs_lock_take(&v->lock);
    namespace_publish(v,&saved->task,saved->op);
    for (unsigned i=0;i<12;i++) __atomic_store_n(&v->namespace_owner.site[i],saved->site[i],__ATOMIC_RELAXED);
    __atomic_store_n(&v->namespace_owner.attribution,saved->attribution,__ATOMIC_RELAXED);
    vfs_reserve_locked(v,1u<<d);
    v->holds[d].task=saved->task; v->holds[d].attribution=saved->attribution;
    memcpy(v->holds[d].op,saved->op,sizeof(saved->op)); memcpy(v->holds[d].site,saved->site,sizeof(saved->site));
    /* The guard again, exactly as vfs_io_begin_locked converts a ticket. */
    volume_mutexes(v,v->active,false);
    uint32_t tickets=v->active_tickets;
    v->mutating|=v->active; v->reserved&=~v->active;
    v->active=0; v->active_tickets=0;
    for (unsigned i=0;i<26;i++) if (tickets&(1u<<i)) v->serving[i]++;
    advance_cancelled(v);
    if (tickets) fs_event_wake(&v->volume_changed);
    __atomic_store_n(&v->holder,'-',__ATOMIC_RELAXED);
    __atomic_store_n(&v->io_owner[d],fs_task_token(),__ATOMIC_RELAXED); v->io_mode[d]=(uint8_t)mode;
    lifetime_end(v,pin);
    struct vfs_pending_waits pending=waits_detach(v);
    fs_lock_drop(&v->lock);
    diagnostics_publish(v,0,0,&pending);
}
static int io_window(void *ctx,struct fat_volume *vol,bool write,int (*call)(void *),void *arg) {
    struct vfs *v=ctx; unsigned d=26;
    for (unsigned i=0;i<26;i++) if (__atomic_load_n(&v->volumes[i],__ATOMIC_RELAXED)==vol) { d=i; break; }
    if (d==26 || __atomic_load_n(&v->io_owner[d],__ATOMIC_RELAXED)!=fs_task_token()) return call(arg);
    enum vfs_window mode=(enum vfs_window)v->io_mode[d];
    /* A reader never writes; a write outside the turn keeps its guard. */
    if (mode==VFS_WINDOW_NONE || (write && mode!=VFS_WINDOW_FREE)) return call(arg);
    uint64_t snapshot=v->io_sequence[d];
    /* Announce a write before it can become visible: a reader readmitted
     * while it is in flight sees a changed sequence and restarts. */
    if (write) vol->mutation_sequence++;
    struct vfs_hold_info saved; struct vfs_lifetime pin; window_pause(v,d,&saved,&pin);
    int e=call(arg);
    window_resume(v,d,&saved,mode,&pin);
    v->io_sequence[d]=snapshot;
    if (!e && mode==VFS_WINDOW_VALIDATE && vol->mutation_sequence!=snapshot) {
        __atomic_add_fetch(&v->window_restarts,1,__ATOMIC_RELAXED); e=-FS_EAGAIN;
    }
    return e;
}
int vfs_io_window_call(struct vfs *v,struct fat_volume *vol,bool write,int (*call)(void *),void *arg) {
    return vol->io_window==io_window && vol->io_window_ctx==v ? io_window(v,vol,write,call,arg) : call(arg);
}
static uint32_t vfs_path_mask(struct vfs_table *t,const char *path) {
    unsigned d=t->drive;
    if (path && path[0] && path[1]==':') d=(unsigned)(path_upper((uint8_t)path[0])-'A');
    return vfs_drive_mask(d);
}
/* op: the read-only operation's tag, set before the volume reservation so
 * that admission can see it (f1-93); 0 keeps the caller's own tagging. */
static int path_lock_op(struct vfs_table *t,const char *a,const char *b,const char *c,const char *op) {
    for (;;) {
        int error=vfs_admit(t->vfs,0,t->request); if (error) return error;
        if (op) operation_tag(t->vfs,op);
        uint32_t mask=vfs_path_mask(t,a) | (b ? vfs_path_mask(t,b) : 0) | (c ? vfs_path_mask(t,c) : 0);
        error=reserve_request(t->vfs,mask,t->request);
        if (error) { vfs_unlock(t->vfs); return error; }
        uint32_t now=vfs_path_mask(t,a) | (b ? vfs_path_mask(t,b) : 0) | (c ? vfs_path_mask(t,c) : 0);
        if (!(now & ~t->vfs->active)) { t->vfs->default_drive=t->drive; return 0; }
        vfs_unlock(t->vfs); /* default drive changed during admission */
    }
}
static int path_lock(struct vfs_table *t,const char *a,const char *b,const char *c) { return path_lock_op(t,a,b,c,0); }
static uint64_t identity_generation(struct vfs *v, struct fat_volume *vol) {
    (void)v;
    return (uint64_t)vol->identity_mount_generation<<32 | (vol->dev ? vol->dev->media_generation : 0);
}
static void watch_volume_changed(struct vfs *, struct fat_volume *, bool gone);
/* f3-51c write generations, identity_lock held. */
static void change_record(struct vfs *v, struct fat_volume *vol, uint32_t parent, uint32_t index) {
    uint64_t mount=identity_generation(v,vol);
    struct vfs_change *slot=0;
    for (unsigned i=0;i<VFS_CHANGES && !slot;i++) {
        struct vfs_change *c=&v->changes[i];
        if (c->sequence && c->volume==vol && c->mount==mount && c->parent==parent && c->index==index) slot=c;
    }
    if (!slot) {
        slot=&v->changes[0];
        for (unsigned i=0;i<VFS_CHANGES;i++) if (v->changes[i].sequence<slot->sequence) slot=&v->changes[i];
        if (slot->sequence>v->change_floor) v->change_floor=slot->sequence; /* evicted: bound */
        *slot=(struct vfs_change){.volume=vol,.mount=mount,.parent=parent,.index=index};
    }
    slot->sequence=++v->change_sequence;
    for (unsigned i=0;i<VFS_VERSION_PINS;i++) {
        struct vfs_version_watch *w=&v->version_watches[i];
        if (w->refs && w->volume==vol && w->mount==mount && w->parent==parent && w->index==index)
            w->sequence=slot->sequence;
    }
}
static uint64_t change_generation(struct vfs *v, struct fat_volume *vol, uint32_t parent, uint32_t index) {
    uint64_t mount=identity_generation(v,vol);
    for (unsigned i=0;i<VFS_VERSION_PINS;i++) {
        struct vfs_version_watch *w=&v->version_watches[i];
        if (w->refs && w->volume==vol && w->mount==mount && w->parent==parent && w->index==index) return w->sequence;
    }
    for (unsigned i=0;i<VFS_CHANGES;i++) {
        struct vfs_change *c=&v->changes[i];
        if (c->sequence && c->volume==vol && c->mount==mount && c->parent==parent && c->index==index) return c->sequence;
    }
    return v->change_floor;
}
static void invalidate_pages(struct vfs *v, struct vfs_file_identity *id) {
    for (unsigned i=0;i<VFS_PAGE_IDENTITIES;i++)
        if (v->page_identities[i].file==id) v->page_identities[i].valid=false;
}
/* Find by a retained serial first (open-unlinked and rename), otherwise by
 * the validated owning short-entry location. LFN text is never an identity. */
static struct vfs_file_identity *identity_find(struct vfs *v, struct fat_volume *vol,
                                              const struct fat_entry *entry) {
    uint64_t generation=identity_generation(v,vol);
    if (entry->identity) for (unsigned i=0;i<VFS_IDENTITIES;i++) {
        struct vfs_file_identity *id=&v->identities[i];
        if (id->valid && id->volume==vol && id->generation==generation && id->serial==entry->identity) return id;
    }
    for (unsigned i=0;i<VFS_IDENTITIES;i++) {
        struct vfs_file_identity *id=&v->identities[i];
        if (id->valid && id->volume==vol && id->generation==generation && id->linked &&
            entry->index!=UINT32_MAX && id->parent==entry->parent && id->index==entry->index) return id;
    }
    return 0;
}
int vfs_identity_get(struct vfs *v, struct fat_volume *vol, struct fat_entry *entry,
                      struct vfs_file_identity **out) {
    if (!v || !vol || !vol->dev || !entry || !out) return -FS_EINVAL;
    fs_lock_take(&v->identity_lock);
    int e=0; uint64_t generation=identity_generation(v,vol);
    struct vfs_file_identity *id=identity_find(v,vol,entry);
    if (!vol->mounted || vol->layout_recovery || vol->layout_probe_pending || vol->dev->quarantined || !vol->identity_mount_generation) e=-FS_EIO;
    if (!e && !id) {
        /* A retained serial cannot silently acquire a replacement identity. */
        if (entry->index==UINT32_MAX) e=-FS_EIO;
        else for (unsigned i=0;i<VFS_IDENTITIES;i++) {
            struct vfs_file_identity *free=&v->identities[i];
            if (!free->refs && !free->pages) { id=free; break; }
        }
        if (!e && (!id || v->next_identity==UINT64_MAX)) e=-FS_ENOSPC;
        if (!e) *id=(struct vfs_file_identity){.volume=vol,.serial=++v->next_identity,
            .generation=generation,.parent=entry->parent,.index=entry->index,.valid=true,
            .linked=entry->index!=UINT32_MAX};
    }
    if (!e && id->refs==UINT32_MAX) e=-FS_ENOSPC;
    if (!e) { id->refs++; entry->identity=id->serial; *out=id; }
    fs_lock_drop(&v->identity_lock); return e;
}
bool vfs_identity_live(struct vfs *v, struct vfs_file_identity *id) {
    if (!id) return true; /* read-only providers have their existing generation checks */
    fs_lock_take(&v->identity_lock);
    bool live=id->valid && !id->volume->layout_recovery && !id->volume->layout_probe_pending && id->generation==identity_generation(v,id->volume) && !id->volume->dev->quarantined;
    fs_lock_drop(&v->identity_lock); return live;
}
uint64_t vfs_identity_file_id(struct vfs *v, struct vfs_file_identity *id,
                              uint32_t *volume_serial) {
    *volume_serial=0;
    if (!id) return 0;
    fs_lock_take(&v->identity_lock);
    uint64_t file_id=0;
    if (id->valid && id->volume->mounted && !id->volume->layout_recovery && !id->volume->layout_probe_pending &&
        id->generation==identity_generation(v,id->volume) && !id->volume->dev->quarantined) {
        /* FAT clusters use at most 28 bits. Bit 63 is reserved for retained
         * unlinked generations, which cannot collide with owning locations.
         * Bias by one so fixed-root entry zero is a usable nonzero index. */
        file_id=id->linked ? (((uint64_t)id->parent<<32)|id->index)+1 : id->unlinked_id;
        if (file_id) *volume_serial=id->volume->volume_serial;
    }
    fs_lock_drop(&v->identity_lock); return file_id;
}
void vfs_identity_put(struct vfs *v, struct vfs_file_identity *id) {
    if (!id) return;
    fs_lock_take(&v->identity_lock); if (id->refs) id->refs--; fs_lock_drop(&v->identity_lock);
}
int vfs_page_get(struct vfs *v, struct vfs_file_identity *id, uint64_t index,
                 struct vfs_page_identity **out) {
    if (!v || !id || !out) return -FS_EINVAL;
    fs_lock_take(&v->identity_lock); int e=0;
    struct vfs_page_identity *page=0,*free=0;
    if (!id->valid || (!id->refs && !id->pages) || id->generation!=identity_generation(v,id->volume) ||
        id->volume->dev->quarantined || id->volume->layout_recovery || id->volume->layout_probe_pending) e=-FS_EIO;
    for (unsigned i=0;!e && i<VFS_PAGE_IDENTITIES;i++) {
        struct vfs_page_identity *p=&v->page_identities[i];
        if (!p->refs) { if (!free) free=p; }
        else if (p->valid && p->file==id && p->key.index==index) { page=p; break; }
    }
    if (!e && !page) {
        if (!free || id->pages==UINT32_MAX) e=-FS_ENOSPC;
        else { page=free; *page=(struct vfs_page_identity){.file=id,
            .key={id->generation,id->serial,index},.valid=true}; id->pages++; }
    }
    if (!e && page->refs==UINT32_MAX) e=-FS_ENOSPC;
    if (!e) { page->refs++; *out=page; }
    fs_lock_drop(&v->identity_lock); return e;
}
void vfs_page_put(struct vfs *v, struct vfs_page_identity *page) {
    if (!page) return;
    fs_lock_take(&v->identity_lock);
    if (page->refs && !--page->refs) { page->file->pages--; memset(page,0,sizeof(*page)); }
    fs_lock_drop(&v->identity_lock);
}
/* fx-q3stab (trial d44cde08 panic: identity_change on the storage writer read
 * d->node->volume of a slot with refs != 0 and node == NULL). Slot rule, see
 * struct vfs: a description goes free -> live and live -> free only here,
 * under identity_lock, and the caller holds namespace (so no other opener can
 * take the slot between its field set-up and this publication). */
static void slot_fault_locked(struct vfs *v,unsigned index,unsigned refs,const char *site) {
    v->slot_faults++; v->slot_fault_index=(uint16_t)index; v->slot_fault_refs=refs; tag_copy(v->slot_fault_site,site);
    /* The faulting task and its tagged operation name the path in the log. */
    v->slot_fault_task=fs_request_identity(fs_request_current());
    struct vfs_hold_info owner=holder_snapshot(&v->namespace_owner);
    memcpy(v->slot_fault_op,owner.op,sizeof(v->slot_fault_op)); v->slot_fault_op[11]=0;
}
static void description_publish(struct vfs *v,struct vfs_description *d,struct vfs_node *node) {
    fs_lock_take(&v->identity_lock); d->node=node; d->refs=1; fs_lock_drop(&v->identity_lock);
}
/* The slot (and its node, when this was the node's last description) is
 * cleared in one identity_lock section: a walker sees it live with its node
 * or free, never half-cleared. */
static void description_retire(struct vfs *v,struct vfs_description *d,struct vfs_node *node) {
    fs_lock_take(&v->identity_lock);
    if (node) memset(node,0,sizeof(*node));
    memset(d,0,sizeof(*d));
    if (d>=v->descriptions && d<v->descriptions+VFS_DESCRIPTIONS) {
        unsigned i=(unsigned)(d-v->descriptions);
        v->slot_fault_seen[i/32]&=~(1u<<(i%32));
    }
    fs_lock_drop(&v->identity_lock);
}
/* identity_lock held. The node of a live slot, or 0 for a free slot and for
 * a live slot without a node: that broken publication is counted (reported
 * at the next unlocked boundary) and skipped, never dereferenced. */
static struct vfs_node *description_node_locked(struct vfs *v,unsigned i,const char *site) {
    struct vfs_description *d=&v->descriptions[i];
    if (!d->refs) return 0;
    if (!d->node && !(v->slot_fault_seen[i/32]&(1u<<(i%32)))) {
        v->slot_fault_seen[i/32]|=1u<<(i%32);   /* once per slot: every log write walks the table */
        slot_fault_locked(v,i,d->refs,site);
    }
    return d->node;
}
/* Cancel the speculative streams of every live description on `vol` (and,
 * when `entry`, on that owning entry). Safe with namespace released. */
static void descriptions_cancel(struct vfs *v,struct fat_volume *vol,const struct fat_entry *entry,const char *site) {
    fs_lock_take(&v->identity_lock);
    for (unsigned i=0;i<VFS_DESCRIPTIONS;i++) {
        struct vfs_node *node=description_node_locked(v,i,site);
        if (node && node->volume==vol && (!entry || (node->entry.parent==entry->parent && node->entry.index==entry->index)))
            cache_stream_cancel(&v->descriptions[i].stream);
    }
    fs_lock_drop(&v->identity_lock);
}
void vfs_identity_expire(struct vfs *v, struct fat_volume *vol) {
    vfs_chain_forget(v,vol); /* fx-chainwalk round 2 */
    descriptions_cancel(v,vol,0,"expire");
    fs_lock_take(&v->identity_lock);
    for (unsigned i=0;i<VFS_IDENTITIES;i++) if (v->identities[i].volume==vol) {
        v->identities[i].valid=false; invalidate_pages(v,&v->identities[i]);
    }
    /* f3-51c: any file of this volume may have changed (raw write, removal). */
    for (unsigned i=0;i<VFS_CHANGES;i++) if (v->changes[i].volume==vol) memset(&v->changes[i],0,sizeof(v->changes[i]));
    v->change_floor=++v->change_sequence;
    for (unsigned i=0;i<VFS_VERSION_PINS;i++) if (v->version_watches[i].volume==vol && v->version_watches[i].refs)
        v->version_watches[i].sequence=v->change_floor;
    watch_volume_changed(v,vol,false);
    fs_lock_drop(&v->identity_lock);
}
void vfs_raw_changed(struct vfs *v, struct fat_volume *vol) {
    vfs_identity_expire(v,vol);
    if (px_volume_changed) px_volume_changed(v,vol); /* fx-chainwalk round 3 */
}
/* fx-chainwalk round 2: the legacy chain table (struct vfs_chain). */
static void chain_free(struct vfs *v, unsigned i) {
    struct vfs_chain *c=v->chains[i];
    if (c) { fs_free(c->share.points); fs_free(c); v->chains[i]=0; }
}
void vfs_lookup_changed_locked(struct vfs *v) {
    if (++v->lookup_epoch) return;
    /* Wrap is not a new identity for a retained cache row. */
    if (v->lookup_cache) {
        for (unsigned i=0;i<2;i++) if (v->lookup_cache->find[i]) v->lookup_cache->find[i]->volume=0;
        for (struct vfs_cached_path *p=v->lookup_cache->paths;p;p=p->next) p->volume=0;
        for (struct vfs_cached_name *p=v->lookup_cache->names;p;p=p->next) p->volume=0;
    }
}
void vfs_chain_forget(struct vfs *v, struct fat_volume *vol) {
    vfs_lookup_changed_locked(v);
    for (unsigned i=0;i<VFS_CHAINS;i++) if (v->chains[i] && (!vol || v->chains[i]->volume==vol)) chain_free(v,i);
}
bool vfs_chains_pinned_locked(struct vfs *v, struct fat_volume *vol) {
    return px_volume_pinned && px_volume_pinned(v,vol);
}
void vfs_chains_moved_locked(struct vfs *v, struct fat_volume *vol) {
    vfs_chain_forget(v,vol);
    if (px_volume_changed) px_volume_changed(v,vol);
}
bool vfs_relocation_locked(struct vfs *v, struct fat_volume *vol, bool begin) {
    return !px_volume_relocating || px_volume_relocating(v,vol,begin);
}
/* An open legacy file's identity still owns its location (no unlink or
 * rename moved it, same mount); *w is that location's write generation. */
static bool chain_owner(struct vfs *v, const struct vfs_node *node, uint64_t *w) {
    const struct fat_entry *e=&node->entry; struct fat_volume *vol=node->volume;
    struct vfs_file_identity *id=node->identity;
    if (!vol || node->ro || !id || e->index==UINT32_MAX || !e->first) return false;
    fs_lock_take(&v->identity_lock);
    bool owned=id->valid && id->linked && id->volume==vol && id->generation==identity_generation(v,vol) &&
        id->parent==e->parent && id->index==e->index;
    *w=change_generation(v,vol,e->parent,e->index);
    fs_lock_drop(&v->identity_lock); return owned;
}
/* The record of that location, used only while nothing changed there since it
 * was stored: every write, truncate, rename or unlink advances the write
 * generation (identity_change), a chain move changes the first cluster or the
 * size, a remount or media change the mount. It is then rebound to the node's
 * chain generation, fresh at every decode. A record failing the proof is
 * freed. Namespace lock. */
static struct vfs_chain *chain_find(struct vfs *v, const struct vfs_node *node, uint64_t w) {
    const struct fat_entry *e=&node->entry; uint64_t mount=identity_generation(v,node->volume);
    for (unsigned i=0;i<VFS_CHAINS;i++) {
        struct vfs_chain *c=v->chains[i];
        if (!c || c->volume!=node->volume) continue;
        if (c->mount!=mount) { chain_free(v,i); continue; }
        if (c->parent!=e->parent || c->index!=e->index) continue;
        if (c->first==e->first && c->size==e->size && c->write_generation==w) {
            fat_share_restamp(e,&c->share); return c;
        }
        chain_free(v,i); return 0;
    }
    return 0;
}
/* Before a legacy read at position: the record's runs and nearest checkpoint
 * go into the description's cursor; returns a table to lend to the read when
 * it would still walk a checkpoint stride. The reader owns the cursor. */
static struct fat_points *chain_import(struct vfs *v, struct vfs_description *d, uint64_t position) {
    struct vfs_node *node=d->node; uint64_t w;
    if (!node->volume || node->ro) return 0;
    struct vfs_chain *c=chain_owner(v,node,&w) ? chain_find(v,node,w) : 0;
    if (c) c->share.used=++v->chain_clock;
    if (!fat_share_import(node->volume,&node->entry,&d->cursor,c ? &c->share : 0,position)) return 0;
    size_t bytes=fat_points_bytes(node->volume,&node->entry);
    struct fat_points *lent=bytes ? fs_alloc(bytes) : 0;
    if (lent) fat_points_init(node->volume,&node->entry,lent);
    return lent;
}
/* After that read: merge the cursor's runs and the lent table, and record the
 * location's current proof. At most VFS_CHAINS records; the least recently
 * used one is reused. */
static void chain_merge(struct vfs *v, struct vfs_description *d, struct fat_points *lent, bool ok) {
    struct vfs_node *node=d->node; struct fat_volume *vol=node->volume; uint64_t w=0;
    bool live=ok && vol && !node->ro && node->drive<26 && v->volumes[node->drive]==vol &&
        node->generation==v->generation[node->drive] && chain_owner(v,node,&w);
    struct vfs_chain *c=live ? chain_find(v,node,w) : 0;
    if (live && !c && (lent || fat_cursor_reach(&d->cursor)>=FAT_SHARE_CLUSTERS)) {
        unsigned slot=0;
        for (unsigned i=0;i<VFS_CHAINS;i++) {
            if (!v->chains[i]) { slot=i; break; }
            if (v->chains[i]->share.used<v->chains[slot]->share.used) slot=i;
        }
        chain_free(v,slot);
        if ((c=fs_alloc(sizeof(*c)))) {
            *c=(struct vfs_chain){.volume=vol,.mount=identity_generation(v,vol),
                .parent=node->entry.parent,.index=node->entry.index};
            v->chains[slot]=c;
        }
    }
    if (c) {
        fs_free(fat_share_merge(vol,&node->entry,&c->share,&d->cursor,&lent));
        c->first=node->entry.first; c->size=node->entry.size; c->write_generation=w;
        c->share.used=++v->chain_clock;
    }
    fs_free(lent);
}
bool vfs_identity_busy(struct vfs *v, struct fat_volume *vol) {
    fs_lock_take(&v->identity_lock); bool busy=false;
    uint64_t generation=identity_generation(v,vol);
    for (unsigned i=0;i<VFS_IDENTITIES;i++) {
        struct vfs_file_identity *id=&v->identities[i];
        if (id->volume==vol && id->generation==generation && (id->refs || id->pages)) busy=true;
    }
    fs_lock_drop(&v->identity_lock); return busy;
}
/* fx-gap61 w32r3: directory change notifications (vfs.h). identity_lock held
 * by every function below except the public entry points.
 * fx-gap61 w32r4: a watch observes a FAT volume (volume), an fs_ro volume
 * (ro) or a network directory (net); keys are FAT clusters (root 0) or fs_ro
 * ids. */
static uint32_t watch_key(const struct fat_volume *vol, uint32_t cluster) { return cluster==vol->root ? 0 : cluster; }
static bool watch_on(const struct vfs_watch *w, const struct fat_volume *vol, const struct fs_ro_volume *ro) {
    return vol ? w->volume==vol : ro && w->ro==ro;
}
static bool watch_has(const struct vfs_watch *w, uint64_t dir) {
    if (w->wide) return true;
    if (!w->subtree) return dir==w->dir;
    for (unsigned i=0;i<w->ndirs;i++) if (w->dirs[i]==dir) return true;
    return false;
}
static void watch_hit(struct vfs_watch *w) { w->pending=true; if (w->signal) w->signal(w->context); }
static void watch_notify_key(struct vfs *v, struct fat_volume *vol, struct fs_ro_volume *ro, uint64_t key, uint32_t classes) {
    if (!classes) return;
    for (unsigned i=0;i<VFS_WATCHES;i++) {
        struct vfs_watch *w=v->watches[i];
        if (w && watch_on(w,vol,ro) && (w->filter&classes) && watch_has(w,key)) watch_hit(w);
    }
}
static void watch_notify(struct vfs *v, struct fat_volume *vol, uint32_t parent, uint32_t classes) {
    watch_notify_key(v,vol,0,watch_key(vol,parent),classes);
}
/* A directory appeared in (or moved into) the tree of every subtree watch
 * that covers `parent`; `exact` is false for a moved directory, whose own
 * subdirectories are unknown (child 0: unknown directory). */
static void watch_added_key(struct vfs *v, struct fat_volume *vol, struct fs_ro_volume *ro, uint64_t parent, uint64_t child, bool exact) {
    for (unsigned i=0;i<VFS_WATCHES;i++) {
        struct vfs_watch *w=v->watches[i];
        if (!w || !watch_on(w,vol,ro) || !w->subtree || w->wide || !watch_has(w,parent)) continue;
        /* fx-q3cpu2 round 2: a bounded watch does not follow a directory
         * below its last level; one that arrives at the last level has no
         * watched subdirectories, so a moved one is exact there. */
        unsigned level=0;
        if (w->levels) {
            for (unsigned k=0;k<w->ndirs;k++) if (w->dirs[k]==parent) { level=w->level[k]+1u; break; }
            if (!level || level>w->levels) continue;
        }
        if (!exact && (!w->levels || level<w->levels)) w->wide=true;
        if (!child || watch_has(w,child)) continue;
        if (w->ndirs<VFS_WATCH_DIRS) { w->level[w->ndirs]=(uint8_t)level; w->dirs[w->ndirs++]=child; } else w->wide=true;
    }
}
static void watch_dir_added(struct vfs *v, struct fat_volume *vol, uint32_t parent, uint32_t child, bool exact) {
    watch_added_key(v,vol,0,watch_key(vol,parent),watch_key(vol,child),exact);
}
static void watch_removed_key(struct vfs *v, struct fat_volume *vol, struct fs_ro_volume *ro, uint64_t child) {
    if (!child) return;
    for (unsigned i=0;i<VFS_WATCHES;i++) {
        struct vfs_watch *w=v->watches[i];
        if (!w || !watch_on(w,vol,ro) || !w->subtree) continue;
        for (unsigned k=1;k<w->ndirs;k++) if (w->dirs[k]==child) {
            w->dirs[k]=w->dirs[--w->ndirs]; w->level[k]=w->level[w->ndirs]; break;
        }
    }
}
static void watch_dir_removed(struct vfs *v, struct fat_volume *vol, uint32_t child) {
    watch_removed_key(v,vol,0,watch_key(vol,child));
}
static void watch_event(struct vfs *v, struct fat_volume *vol, const struct fat_entry *old,
                        const struct fat_entry *entry, enum fat_identity_change why) {
    bool any=false;
    for (unsigned i=0;i<VFS_WATCHES && !any;i++) any=v->watches[i] && v->watches[i]->volume==vol;
    if (!any || !old) return;
    uint32_t names=(old->attr&FAT_ATTR_DIR) ? VFS_NOTIFY_DIR_NAME : VFS_NOTIFY_FILE_NAME;
    switch (why) {
    case FAT_ID_CREATE:
        watch_notify(v,vol,old->parent,names);
        if (old->attr&FAT_ATTR_DIR) watch_dir_added(v,vol,old->parent,old->first,true);
        break;
    case FAT_ID_UNLINK:
        watch_notify(v,vol,old->parent,names);
        if (old->attr&FAT_ATTR_DIR) watch_dir_removed(v,vol,old->first);
        break;
    case FAT_ID_RENAME:
        watch_notify(v,vol,old->parent,names);
        if (entry && watch_key(vol,entry->parent)!=watch_key(vol,old->parent)) {
            watch_notify(v,vol,entry->parent,names);
            if (old->attr&FAT_ATTR_DIR) {
                watch_dir_removed(v,vol,old->first);
                watch_dir_added(v,vol,entry->parent,entry->first,false);
            }
        }
        break;
    case FAT_ID_WRITE:
    case FAT_ID_TRUNCATE:
        if (!(old->attr&FAT_ATTR_DIR)) watch_notify(v,vol,old->parent,VFS_NOTIFY_SIZE|VFS_NOTIFY_LAST_WRITE);
        break;
    case FAT_ID_ATTR: {
        uint32_t classes=0;
        if (entry) {
            if (old->attr!=entry->attr) classes|=VFS_NOTIFY_ATTRIBUTES;
            if (old->times.write_date!=entry->times.write_date || old->times.write_time!=entry->times.write_time)
                classes|=VFS_NOTIFY_LAST_WRITE;
            if (old->times.access_date!=entry->times.access_date) classes|=VFS_NOTIFY_LAST_ACCESS;
            if (old->times.create_date!=entry->times.create_date || old->times.create_time!=entry->times.create_time ||
                old->times.create_tenths!=entry->times.create_tenths) classes|=VFS_NOTIFY_CREATION;
        }
        watch_notify(v,vol,old->parent,classes);
        break;
    }
    default: break;
    }
}
/* Every watch of the volume: anything may have changed (raw write, removal). */
static void watch_volume_changed(struct vfs *v, struct fat_volume *vol, bool gone) {
    for (unsigned i=0;i<VFS_WATCHES;i++) {
        struct vfs_watch *w=v->watches[i];
        if (!w || w->volume!=vol) continue;
        if (gone) w->volume=0;
        watch_hit(w);
    }
}
/* fx-gap61 w32r4: the media of drive d changed (a volume attached, expired or
 * detached: disc insert/eject/swap, floppy or USB media change). Every watch
 * of the letter signals; one bound to the departing fs_ro volume stops
 * matching its events (the same structure is reused by the next disc). */
static void watch_drive_changed(struct vfs *v, unsigned d, struct fs_ro_volume *gone) {
    fs_lock_take(&v->identity_lock);
    for (unsigned i=0;i<VFS_WATCHES;i++) {
        struct vfs_watch *w=v->watches[i];
        if (!w || w->drive!=d) continue;
        if (gone && w->ro==gone) w->ro=0;
        watch_hit(w);
    }
    fs_lock_drop(&v->identity_lock);
}
/* fx-gap61 w32r4: fs_ro_volume.changed (fs_ro.h); classes share the FILE_NOTIFY values. */
_Static_assert(FS_RO_CHANGE_FILE_NAME==VFS_NOTIFY_FILE_NAME && FS_RO_CHANGE_DIR_NAME==VFS_NOTIFY_DIR_NAME &&
               FS_RO_CHANGE_ATTRIBUTES==VFS_NOTIFY_ATTRIBUTES && FS_RO_CHANGE_SIZE==VFS_NOTIFY_SIZE &&
               FS_RO_CHANGE_LAST_WRITE==VFS_NOTIFY_LAST_WRITE && FS_RO_CHANGE_LAST_ACCESS==VFS_NOTIFY_LAST_ACCESS &&
               FS_RO_CHANGE_CREATION==VFS_NOTIFY_CREATION,"fs_ro change classes");
static void ro_changed(void *ctx, struct fs_ro_volume *ro, const struct fs_ro_change *c) {
    struct vfs *v=ctx;
    fs_lock_take(&v->identity_lock);
    if (c->anywhere) {
        for (unsigned i=0;i<VFS_WATCHES;i++) {
            struct vfs_watch *w=v->watches[i];
            if (w && w->ro==ro && (w->filter&c->classes)) watch_hit(w);
        }
    } else {
        watch_notify_key(v,0,ro,c->dir,c->classes);
        if (c->to_dir!=c->dir) watch_notify_key(v,0,ro,c->to_dir,c->classes);
        if (c->kind==FS_RO_CHANGE_CREATE && c->directory) watch_added_key(v,0,ro,c->dir,c->id,true);
        if (c->kind==FS_RO_CHANGE_REMOVE && c->directory) watch_removed_key(v,0,ro,c->id);
        if (c->kind==FS_RO_CHANGE_RENAME && c->to_dir!=c->dir && (c->directory || !c->known)) {
            /* A directory (or an entry of unknown kind) moved: its subtree is unknown. */
            if (c->directory) watch_removed_key(v,0,ro,c->id);
            watch_added_key(v,0,ro,c->to_dir,c->directory ? c->id : 0,false);
        }
    }
    fs_lock_drop(&v->identity_lock);
}
static void watch_free(struct vfs_watch *w) {
    if (!w) return;
    if (w->net) fs_contig_free(w->net,sizeof(*w->net));
    fs_free(w);
}
/* Publish w in a free slot (bounded in all and per owner). */
static int watch_insert(struct vfs *v, struct vfs_watch *w) {
    unsigned slot=VFS_WATCHES, mine=0;
    fs_lock_take(&v->identity_lock);
    for (unsigned i=0;i<VFS_WATCHES;i++) {
        if (!v->watches[i]) { if (slot==VFS_WATCHES) slot=i; }
        else if (v->watches[i]->owner==w->owner) mine++;
    }
    if (slot==VFS_WATCHES || mine>=VFS_WATCH_OWNER) { fs_lock_drop(&v->identity_lock); return -FS_ENOSPC; }
    if (w->net) w->net->serial=++v->next_watch_serial;
    v->watches[slot]=w;
    fs_lock_drop(&v->identity_lock);
    return 0;
}
static struct vfs_watch *watch_new(uint64_t dir, unsigned subtree, uint32_t filter, uint32_t owner, void (*signal)(void *), void *context) {
    if (!filter || (filter&~VFS_NOTIFY_ALL)) return 0;
    struct vfs_watch *w=fs_alloc(sizeof(*w)); if (!w) return 0;
    memset(w,0,sizeof(*w));
    w->dir=dir; w->filter=filter; w->owner=owner; w->drive=26;
    w->subtree=subtree!=0; w->dirs[0]=w->dir; w->ndirs=1; w->signal=signal; w->context=context;
    w->levels=(uint8_t)(subtree>1 && subtree<=VFS_WATCH_LEVELS ? subtree : 0); w->level[0]=1;
    return w;
}
/* fx-duke3dperf: the arming walk of a subtree watch reads up to
 * VFS_WATCH_DIRS directories in its caller's system call. Every
 * VFS_WATCH_SCAN_SERVICE entries it offers a preemption point with nothing
 * held, as warm_sector's bounded-section yield does (f1-93b: a holder
 * preempted inside its section keeps the guard; fs_service under the
 * namespace defers its yield for 2 ms after every retake, i.e. after every
 * step): namespace and drive reservation released, a lifetime pin keeps the
 * volume attached, the caller's admission set readmitted after. A task the
 * walk kept waiting (the full-screen DOS VM reading C:, the audio refill)
 * runs there. The caller then checks its volume and the directory it walks:
 * a directory removed meanwhile left the set (its slot may hold another),
 * a directory created meanwhile was added by its own event. */
struct watch_scan { uint32_t entries, services, run, run_max; };
static bool watch_scan_step(struct watch_scan *s) {
    s->entries++;
    if (++s->run>s->run_max) s->run_max=s->run;
    if (s->run<VFS_WATCH_SCAN_SERVICE) return false;
    s->run=0; s->services++;
    return true;
}
static void watch_scan_yield(struct vfs *v, unsigned drive) {
    uint32_t active=v->active; unsigned default_drive=v->default_drive;
    struct vfs_hold_info owner=holder_snapshot(&v->namespace_owner);
    struct vfs_lifetime pin; lifetime_begin(v,drive,&pin);
    vfs_unlock(v);
    fs_service();
    vfs_lock(v,0); vfs_tag_locked(v,owner.op); vfs_site_locked(v,owner.site);
    vfs_reserve_locked(v,active);
    lifetime_end(v,&pin); fs_event_wake(&v->volume_changed);
    v->default_drive=default_drive; vfs_tag_locked(v,owner.op); vfs_site_locked(v,owner.site);
}
/* After a yield: 1 to stop the walk (the watch was detached or widened), 0
 * to go on, -1 when the directory key left the set (the walk restarts at
 * the same slot). */
static int watch_scan_resume(struct vfs *v, const struct vfs_watch *w, uint64_t key) {
    fs_lock_take(&v->identity_lock);
    int r=(!w->volume && !w->ro) || w->wide ? 1 : watch_has(w,key) ? 0 : -1;
    fs_lock_drop(&v->identity_lock);
    return r;
}
static void watch_scan_publish(struct vfs *v, struct vfs_watch *w, const struct watch_scan *s) {
    fs_lock_take(&v->identity_lock);
    w->scan_entries=s->entries; w->scan_services=s->services;
    v->watch_scan_entries+=s->entries; v->watch_scan_services+=s->services;
    if (s->run_max>v->watch_scan_run_max) v->watch_scan_run_max=s->run_max;
    fs_lock_drop(&v->identity_lock);
}
int vfs_watch_add_locked(struct vfs *v, struct fat_volume *vol, uint32_t dir, unsigned subtree, uint32_t filter,
                         uint32_t owner, void (*signal)(void *), void *context, struct vfs_watch **out) {
    if (!vol || !filter || (filter&~VFS_NOTIFY_ALL)) return -FS_EINVAL;
    struct vfs_watch *w=watch_new(watch_key(vol,dir),subtree,filter,owner,signal,context); if (!w) return -FS_ENOMEM;
    w->volume=vol; w->mount=identity_generation(v,vol);
    for (unsigned d=0;d<26;d++) if (v->volumes[d]==vol) w->drive=d;
    int e=watch_insert(v,w); if (e) { watch_free(w); return e; }
    /* Registered first: a directory created while the tree is read is added by
     * its own event. The scan walks the set as it grows. */
    struct watch_scan scan={0};
    unsigned drive=w->drive;
    for (unsigned i=0;subtree && i<VFS_WATCH_DIRS;) {
        fs_lock_take(&v->identity_lock);
        bool more=i<w->ndirs && !w->wide; uint32_t cluster=more ? (uint32_t)w->dirs[i] : 0;
        bool last=more && w->levels && w->level[i]>=w->levels;   /* fx-q3cpu2: nothing below it is followed */
        fs_lock_drop(&v->identity_lock);
        if (!more) break;
        if (last) { i++; continue; }
        uint32_t cursor=0; struct fat_entry e; int resume=0;
        while (!vfs_dir_step_locked(v,vol,cluster ? cluster : vol->root,0,&cursor,&e,false)) {
            if (watch_scan_step(&scan) && drive<26) {
                watch_scan_yield(v,drive);
                if (!(v->active&(1u<<drive)) || v->volumes[drive]!=vol) resume=1;
                else resume=watch_scan_resume(v,w,cluster);
                if (resume) break;
            }
            if (!(e.attr&FAT_ATTR_DIR) || !e.first || (e.name[0]=='.' && (!e.name[1] || (e.name[1]=='.' && !e.name[2])))) continue;
            fs_lock_take(&v->identity_lock);
            watch_dir_added(v,vol,cluster,e.first,true);
            fs_lock_drop(&v->identity_lock);
        }
        if (resume>0) break;
        if (!resume) i++;
    }
    if (subtree) watch_scan_publish(v,w,&scan);
    *out=w;
    return 0;
}
int vfs_watch_add_ro_locked(struct vfs *v, unsigned drive, struct fs_ro_volume *ro, uint64_t dir, unsigned subtree, uint32_t filter,
                            uint32_t owner, void (*signal)(void *), void *context, struct vfs_watch **out) {
    if (!ro || drive>=26 || !filter || (filter&~VFS_NOTIFY_ALL)) return -FS_EINVAL;
    struct vfs_watch *w=watch_new(dir,subtree,filter,owner,signal,context); if (!w) return -FS_ENOMEM;
    w->ro=ro; w->drive=drive; w->mount=ro->mount_generation;
    int e=watch_insert(v,w); if (e) { watch_free(w); return e; }
    /* Only a writable volume changes its tree; a CD's watch waits for media events. */
    bool scan=subtree && ro->writable && ro->ops && ro->ops->write;
    struct watch_scan walk={0};
    for (unsigned i=0;scan && i<VFS_WATCH_DIRS;) {
        fs_lock_take(&v->identity_lock);
        bool more=i<w->ndirs && !w->wide; uint64_t id=more ? w->dirs[i] : 0;
        bool last=more && w->levels && w->level[i]>=w->levels;   /* fx-q3cpu2 */
        fs_lock_drop(&v->identity_lock);
        if (!more) break;
        if (last) { i++; continue; }
        uint32_t cursor=0; struct fs_ro_node n; int resume=0;
        while (!VFS_IO(v,fs_ro_next(ro,id,&cursor,&n))) {
            if (watch_scan_step(&walk)) {   /* fx-duke3dperf: as the FAT walk */
                watch_scan_yield(v,drive);
                resume=!(v->active&(1u<<drive)) ? 1 : watch_scan_resume(v,w,id);
                if (resume) break;
            }
            if (!(n.attr&FS_RO_DIRECTORY) || n.status) continue;
            fs_lock_take(&v->identity_lock);
            watch_added_key(v,0,ro,id,n.id,true);
            fs_lock_drop(&v->identity_lock);
        }
        if (resume>0) break;
        if (!resume) i++;
    }
    if (scan) watch_scan_publish(v,w,&walk);
    *out=w;
    return 0;
}
/* ---- fx-gap61 w32r4: network directories ----------------------------- */
static unsigned char watch_fold(unsigned char c) { return c>='a' && c<='z' ? (unsigned char)(c-32) : c=='/' ? '\\' : c; }
/* True when the parent directory of root[0..rn)+path is w (a flat watch) or
 * w or below it (a subtree watch). ASCII case folding, as the router's
 * equal_prefix compares share roots. */
static bool watch_net_covers(const struct vfs_watch *w, const char *root, unsigned rn, const char *path) {
    unsigned k=(unsigned)strlen(path);
    while (k && path[k-1]=='\\') k--;            /* "\\dir\\" names dir */
    while (k && path[k-1]!='\\') k--;            /* strip the leaf */
    if (k) k--;                                   /* and its separator */
    if (!path[0] || (path[0]=='\\' && !path[1])) return false; /* the share root itself has no parent here */
    const char *u=w->net->unc; unsigned ul=(unsigned)strlen(u), sl=rn+k;
    if (ul>sl || (!w->subtree && ul!=sl)) return false;
    for (unsigned i=0;i<ul;i++) {
        unsigned char a=watch_fold((unsigned char)u[i]), b=watch_fold((unsigned char)(i<rn ? root[i] : path[i-rn]));
        if (a!=b) return false;
    }
    if (ul==sl) return true;
    return (ul<rn ? root[ul] : path[ul-rn])=='\\' || (ul<rn ? root[ul] : path[ul-rn])=='/';
}
void vfs_watch_network_changed(void *ctx, const char *root, unsigned root_bytes, const char *path, uint32_t classes) {
    struct vfs *v=ctx;
    if (!v || !root || !path || !classes) return;
    fs_lock_take(&v->identity_lock);
    for (unsigned i=0;i<VFS_WATCHES;i++) {
        struct vfs_watch *w=v->watches[i];
        if (w && w->net && (w->filter&classes) && watch_net_covers(w,root,root_bytes,path)) watch_hit(w);
    }
    fs_lock_drop(&v->identity_lock);
}
int vfs_watch_add_network(struct vfs *v, uint32_t uid, uint32_t session, const char *unc, const char *display, unsigned subtree,
                          uint32_t filter, uint32_t owner, void (*signal)(void *), void *context, struct vfs_watch **out) {
    if (!unc || !display || !filter || (filter&~VFS_NOTIFY_ALL)) return -FS_EINVAL;
    size_t un=strlen(unc), dn=strlen(display);
    if (un<2 || un>=VFS_WATCH_NET_PATH || dn>=VFS_WATCH_NET_PATH) return -FS_ENAMETOOLONG;
    struct vfs_watch *w=watch_new(0,subtree,filter,owner,signal,context); if (!w) return -FS_ENOMEM;
    w->levels=0;   /* (fx-q3cpu2: a share's listing is not bounded by levels) */
    w->net=fs_contig_alloc(sizeof(*w->net));
    if (!w->net) { watch_free(w); return -FS_ENOMEM; }
    memset(w->net,0,sizeof(*w->net));
    w->net->uid=uid; w->net->session=session;
    memcpy(w->net->unc,unc,un+1); memcpy(w->net->display,display,dn+1);
    while (un>2 && (w->net->unc[un-1]=='\\' || w->net->unc[un-1]=='/')) w->net->unc[--un]=0;
    int e=watch_insert(v,w); if (e) { watch_free(w); return e; }
    *out=w;
    return 0;
}
#pragma weak np_list
struct watch_walk {
    uint64_t digest[VFS_NET_DIGESTS];
    uint64_t dir_hash;
    bool subtree, over;
    unsigned queued, used;
    char path[VFS_WATCH_NET_PATH];
    char arena[VFS_WATCH_NET_ARENA]; /* relative subdirectory paths, NUL separated */
};
static uint64_t walk_mix(uint64_t x) { /* splitmix64 finalizer */
    x^=x>>30; x*=UINT64_C(0xbf58476d1ce4e5b9); x^=x>>27; x*=UINT64_C(0x94d049bb133111eb); return x^(x>>31);
}
static uint64_t walk_name(uint64_t h, const char *s) { /* FNV-1a, ASCII case folded */
    for (;*s;s++) { h^=watch_fold((unsigned char)*s); h*=UINT64_C(0x100000001b3); }
    return h;
}
static int walk_emit(void *ctx, const char *name, const struct np_info *info) {
    struct watch_walk *k=ctx;
    if (!name || !info || (name[0]=='.' && (!name[1] || (name[1]=='.' && !name[2])))) return 0;
    uint64_t h=walk_mix(walk_name(k->dir_hash^UINT64_C(0x9e3779b97f4a7c15),name));
    bool dir=info->attributes&16;
    k->digest[dir ? VFS_NET_DIR_NAMES : VFS_NET_FILE_NAMES]+=h;
    k->digest[VFS_NET_ATTRIBUTES]+=walk_mix(h^info->attributes);
    k->digest[VFS_NET_CREATION]+=walk_mix(h^(uint64_t)info->created^((uint64_t)info->created_ms<<40));
    if (!dir) {
        /* A directory's own times and size follow its contents; Windows reports those in the directory. */
        k->digest[VFS_NET_SIZE]+=walk_mix(h^info->size);
        k->digest[VFS_NET_LAST_WRITE]+=walk_mix(h^(uint64_t)info->modified);
        k->digest[VFS_NET_LAST_ACCESS]+=walk_mix(h^(uint64_t)info->accessed);
    }
    if (dir && k->subtree) {
        size_t base=strlen(k->path), n=strlen(name);
        if (k->queued+1>=VFS_WATCH_NET_DIRS || k->used+base+n+2>VFS_WATCH_NET_ARENA) k->over=true;
        else {
            /* k->path holds the relative path of the directory being listed. */
            memcpy(k->arena+k->used,k->path,base); k->used+=(unsigned)base;
            k->arena[k->used++]='\\'; memcpy(k->arena+k->used,name,n+1); k->used+=(unsigned)n+1; k->queued++;
        }
    }
    return 0;
}
/* List the watched directory (and, for a subtree, up to VFS_WATCH_NET_DIRS
 * directories below it). Router I/O only; no VFS lock may be held. */
static int watch_walk(struct vfs *v, uint32_t uid, uint32_t session, const char *display, struct watch_walk *k, char *full) {
    if (!v->network || !np_list) return -FS_EIO;
    unsigned next=0;
    for (unsigned listed=0;;listed++) {
        const char *rel=listed ? k->arena+next : "";
        if (listed) next+=(unsigned)strlen(rel)+1;
        size_t dn=strlen(display), rn=strlen(rel);
        if (dn+rn+1>=VFS_WATCH_NET_PATH || rn+1>=VFS_WATCH_NET_PATH) return -FS_ENAMETOOLONG;
        memcpy(full,display,dn); memcpy(full+dn,rel,rn+1);
        memcpy(k->path,rel,rn+1);
        k->dir_hash=walk_name(UINT64_C(0xcbf29ce484222325),rel);
        int e=np_list(v->network,(struct np_identity){uid,session},full,walk_emit,k);
        if (e) return e;
        if (listed>=k->queued) return 0;
    }
}
/* Apply a finished listing to the watch named by slot and serial (it may have
 * been removed meanwhile). prime: the first listing, which signals nothing. */
static void watch_net_apply(struct vfs *v, unsigned slot, uint64_t serial, int e, const struct watch_walk *k, bool prime) {
    fs_lock_take(&v->identity_lock);
    struct vfs_watch *w=v->watches[slot];
    if (w && w->net && w->net->serial==serial) {
        struct vfs_watch_net *n=w->net;
        static const uint32_t classes[VFS_NET_DIGESTS]={VFS_NOTIFY_FILE_NAME,VFS_NOTIFY_DIR_NAME,VFS_NOTIFY_ATTRIBUTES,
            VFS_NOTIFY_SIZE,VFS_NOTIFY_LAST_WRITE,VFS_NOTIFY_LAST_ACCESS,VFS_NOTIFY_CREATION};
        if (e) {
            /* Contents unknown: signal once when a known state is lost. */
            if (!prime && !n->failed && n->baseline) watch_hit(w);
            n->failed=true;
        } else {
            uint32_t changed=0;
            for (unsigned i=0;i<VFS_NET_DIGESTS;i++) if (n->digest[i]!=k->digest[i]) changed|=classes[i];
            if (!prime && (k->over || !n->baseline || (changed&w->filter))) watch_hit(w);
            memcpy(n->digest,k->digest,sizeof(n->digest));
            n->baseline=true; n->failed=false;
        }
    }
    fs_lock_drop(&v->identity_lock);
}
static unsigned watch_net_list(struct vfs *v, struct vfs_watch *only, uint32_t now, bool prime) {
    /* Nothing due (the usual case of the once-a-second poller): no allocation. */
    bool due=false;
    fs_lock_take(&v->identity_lock);
    for (unsigned i=0;i<VFS_WATCHES && !due;i++) {
        struct vfs_watch *c=v->watches[i];
        due=c && c->net && (only ? c==only : (int32_t)(now-c->net->next_poll)>=0);
    }
    fs_lock_drop(&v->identity_lock);
    if (!due) return 0;
    size_t bytes=sizeof(struct watch_walk)+2*VFS_WATCH_NET_PATH;
    struct watch_walk *k=fs_contig_alloc(bytes);
    if (!k) return 0;
    memset(k,0,sizeof(*k));
    char *full=(char *)(k+1), *display=full+VFS_WATCH_NET_PATH;
    fs_lock_take(&v->watch_poll_lock);
    fs_lock_take(&v->identity_lock);
    unsigned slot=VFS_WATCHES; struct vfs_watch *w=0;
    for (unsigned i=0;i<VFS_WATCHES && slot==VFS_WATCHES;i++) {
        unsigned at=only ? i : (v->watch_poll_cursor+i)%VFS_WATCHES;
        struct vfs_watch *c=v->watches[at];
        if (!c || !c->net || (only && c!=only)) continue;
        if (!only && (int32_t)(now-c->net->next_poll)<0) continue;
        slot=at; w=c;
    }
    uint32_t uid=0, session=0; uint64_t serial=0;
    if (w) {
        if (!only) v->watch_poll_cursor=(slot+1)%VFS_WATCHES;
        w->net->next_poll=now+VFS_WATCH_NET_POLL_MS;
        uid=w->net->uid; session=w->net->session; serial=w->net->serial; k->subtree=w->subtree;
        memcpy(display,w->net->display,strlen(w->net->display)+1);
    }
    fs_lock_drop(&v->identity_lock);
    if (w) watch_net_apply(v,slot,serial,watch_walk(v,uid,session,display,k,full),k,prime);
    fs_lock_drop(&v->watch_poll_lock);
    fs_contig_free(k,bytes);
    return w ? 1 : 0;
}
void vfs_watch_prime_network(struct vfs *v, struct vfs_watch *w) {
    if (v && w && w->net) (void)watch_net_list(v,w,fs_now_ms(),true);
}
unsigned vfs_watch_poll_network(struct vfs *v, uint32_t now_ms) {
    return v ? watch_net_list(v,0,now_ms,false) : 0;
}
void vfs_watch_rearm(struct vfs *v, struct vfs_watch *w) {
    fs_lock_take(&v->identity_lock); w->pending=false; fs_lock_drop(&v->identity_lock);
}
void vfs_watch_remove(struct vfs *v, struct vfs_watch *w) {
    if (!w) return;
    fs_lock_take(&v->identity_lock);
    for (unsigned i=0;i<VFS_WATCHES;i++) if (v->watches[i]==w) v->watches[i]=0;
    fs_lock_drop(&v->identity_lock);
    watch_free(w);
}
static void identity_change(void *ctx, struct fat_volume *vol, const struct fat_entry *old,
                             const struct fat_entry *entry, enum fat_identity_change why) {
    struct vfs *v=ctx;
    if (why==FAT_ID_CREATE || why==FAT_ID_ATTR) {
        /* fx-gap61 w32r3: no identity to retire; only the directory watches. */
        fs_lock_take(&v->identity_lock);
        if (why==FAT_ID_CREATE) change_record(v,vol,old->parent,old->index);
        watch_event(v,vol,old,entry,why);
        fs_lock_drop(&v->identity_lock);
        return;
    }
    /* Background recovery runs under the volume's mutation guard with the
     * namespace released. Publish every frontend's metadata under the short
     * namespace lock before any detached cluster can be reclaimed. */
    bool repair=why==FAT_ID_REPAIR && entry;
    if (repair) fs_lock_take(&v->lock);
    /* fx-q3stab: this callback may run with namespace released (a VFS_IO
     * window of the storage writer). Slots of every drive, and on this one a
     * private reader's final release (no reservation), change meanwhile;
     * the walk takes identity_lock, under which slots are published. */
    descriptions_cancel(v,vol,old,"identity");
    if (repair) for (unsigned i=0;i<VFS_NODES;i++) {
        struct vfs_node *node=&v->nodes[i];
        if (node->refs && node->volume==vol && node->entry.parent==old->parent && node->entry.index==old->index)
            node->entry=*entry;
    }
    if (repair && px_legacy_changed) px_legacy_changed(v,vol,old,entry,true);
    fs_lock_take(&v->identity_lock);
    change_record(v,vol,old->parent,old->index);
    if (why==FAT_ID_RENAME && entry) change_record(v,vol,entry->parent,entry->index);
    struct vfs_file_identity *id=identity_find(v,vol,old);
    if (id) {
        if (why==FAT_ID_RENAME) { id->parent=entry->parent; id->index=entry->index; id->linked=true; }
        else if (why==FAT_ID_UNLINK) {
            if (id->linked) {
                /* Keep deleted-but-retained files distinct from slot reuse,
                 * without exporting the recyclable identity-cache serial. */
                id->unlinked_id=v->next_unlinked_id<INT64_MAX ?
                    (UINT64_C(1)<<63)|++v->next_unlinked_id : 0;
            }
            id->linked=false;
        }
        else invalidate_pages(v,id); /* writes/truncate also invalidate partial EOF pages */
    }
    if (why!=FAT_ID_REPAIR) watch_event(v,vol,old,entry,why);
    fs_lock_drop(&v->identity_lock);
    if (repair) fs_lock_drop(&v->lock);
}
int vfs_attach_locked(struct vfs *v, unsigned d, struct fat_volume *vol) {
    if (d>=26 || !vol || !vol->mounted) return -FS_EINVAL;
    if (vol->layout_recovery) return -FS_EUCLEAN;
    /* Publication is namespace-only. A preparer/teardown that owns this
     * letter must finish first; queued, unadmitted operations borrow no
     * identity yet and will inspect the new publication when admitted. */
    if (((v->reserved|v->mutating) & ~v->active) & vfs_drive_mask(d)) return -FS_EBUSY;
    int e=0;
    if (vfs_drive_present(v,d)) e=-FS_EBUSY;
    for (unsigned i=0;i<26;i++) if (v->volumes[i]) {
        struct fat_volume *other=v->volumes[i];
        if (other->cache!=vol->cache) e=-FS_EINVAL;
        if (other->dev==vol->dev && other->start<vol->start+vol->sectors && vol->start<other->start+other->sectors) e=-FS_EBUSY;
    }
    if (!e && v->next_identity_generation==UINT32_MAX) e=-FS_ENOSPC;
    if (!e) {
        fs_lock_take(&v->identity_lock);
        vol->identity_mount_generation=++v->next_identity_generation;
        v->volumes[d]=vol; v->generation[d]++; namespace_changed();
        vol->identity_changed=identity_change; vol->identity_ctx=v;
        /* f1-93: a logical provider has no block cache; its device calls
         * are windows of the caller's VFS_IO_MODE (see io_window). */
        if (vol->dev && vol->dev->logical) { vol->io_window=io_window; vol->io_window_ctx=v; }
        fs_lock_drop(&v->identity_lock);
        watch_drive_changed(v,d,0); /* fx-gap61 w32r4: new media on the letter */
    }
    return e;
}
int vfs_attach(struct vfs *v, unsigned d, struct fat_volume *vol) {
    vfs_lock(v,0); int e=vfs_attach_locked(v,d,vol);
    vfs_unlock(v); return e;
}
bool vfs_drive_present(struct vfs *v, unsigned d) { return d < 26 && (v->volumes[d] || v->ro_volumes[d]); }
int vfs_attach_ro_locked(struct vfs *v, unsigned d, struct fs_ro_volume *vol)
{
    if (d < 3 || d >= 26 || !vol || !vol->mounted) return -FS_EINVAL;
    if (((v->reserved|v->mutating) & ~v->active) & vfs_drive_mask(d)) return -FS_EBUSY;
    int e = vfs_drive_present(v, d) ? -FS_EBUSY : 0;
    for (unsigned i = 0; !e && i < 26; i++) {
        if (v->volumes[i] && (v->volumes[i]->cache != vol->cache || v->volumes[i]->dev == vol->dev)) e = -FS_EBUSY;
        if (v->ro_volumes[i] && (v->ro_volumes[i]->cache != vol->cache || v->ro_volumes[i]->dev == vol->dev)) e = -FS_EBUSY;
    }
    if (!e) {
        v->ro_volumes[d] = vol; v->generation[d]++; namespace_changed();
        vol->changed = ro_changed; vol->changed_ctx = v; /* fx-gap61 w32r4 */
        watch_drive_changed(v, d, 0);
    }
    return e;
}
int vfs_attach_ro(struct vfs *v, unsigned d, struct fs_ro_volume *vol)
{
    vfs_lock(v,0);
    int e = vfs_attach_ro_locked(v, d, vol);
    vfs_unlock(v); return e;
}
static bool io_guard_owned(struct vfs *v,unsigned d)
{
    return d<26 && (v->mutating&vfs_drive_mask(d)) &&
        __atomic_load_n(&v->io_owner[d],__ATOMIC_RELAXED)==fs_task_token();
}
/* A retained image source may reenter while an outer logical I/O owns its
 * guard. A namespace-only nested window leaves that guard's owner, mode,
 * sequence and diagnostics intact; normal callers keep ordinary admission. */
#define RO_SOURCE_IO(v, d, expression) __extension__ ({ \
    int ro_result_; \
    if (!(v)->active && io_guard_owned((v),(d))) ro_result_=VFS_PROVIDER_IO((v),(expression)); \
    else ro_result_=VFS_IO((v),(expression)); \
    ro_result_; })
int vfs_ro_check_locked(struct vfs *v, unsigned d)
{
    if (!io_guard_owned(v,d)) vfs_reserve_locked(v,vfs_drive_mask(d));
    if (d >= 26 || !v->ro_volumes[d]) return -FS_EIO;
    struct fs_ro_volume *ro = v->ro_volumes[d];
    if (!RO_SOURCE_IO(v,d,fs_ro_check(ro))) return 0;
    vfs_ro_expire_locked(v, d);
    return -FS_EIO;
}
void vfs_ro_expire_locked(struct vfs *v, unsigned d)
{
    if (!io_guard_owned(v,d)) vfs_reserve_locked(v,vfs_drive_mask(d));
    if (d >= 26 || !v->ro_volumes[d]) return;
    if(v->policy[d]) { v->policy[d]->ready=false; v->policy[d]=0; }
    struct fs_ro_volume *ro = v->ro_volumes[d];
    if (px_volume_detached) px_volume_detached(v, d);
    (void)RO_SOURCE_IO(v,d,(fs_ro_unmount(ro),0)); v->ro_volumes[d] = 0; v->generation[d]++; namespace_changed();
    ro->changed = 0; ro->changed_ctx = 0; watch_drive_changed(v, d, ro); /* fx-gap61 w32r4: media gone */
    for (unsigned i = 0; i < VFS_TABLES; i++) if (v->tables[i]) {
        memcpy(v->tables[i]->cwd[d], "/", 2); v->tables[i]->cwd_cluster[d] = 0;
    }
}
/* ---- fx-ntfsreparse: junctions and symbolic links (vfs.h) --------------- */
void vfs_volume_id_set_locked(struct vfs *v, unsigned d, const void *id, unsigned length)
{
    if (d >= 26) return;
    v->volume_id_length[d] = 0;
    if (!id || !length || length > sizeof(v->volume_id[d])) return;
    memcpy(v->volume_id[d], id, length); v->volume_id_length[d] = (uint8_t)length;
    v->volume_id_generation[d] = v->generation[d];
}
/* The mount manager remote database (ReactOS drivers/filters/mountmgr
 * database.c GetRemoteDatabaseEntry and mntmgr.h DATABASE_ENTRY): entries
 * from offset 0, each EntrySize (4), EntryReferences (4),
 * SymbolicNameOffset, SymbolicNameLength, UniqueIdOffset, UniqueIdLength
 * (2 each, from the entry start), a zero EntrySize ending the list. The
 * symbolic name is the mounted volume's "\??\Volume{GUID}" (QueryVolumeName:
 * the mount point's substitute name without its final '\'), matched
 * case-insensitively; its unique ID selects the letter (volume_id). */
#define VFS_MOUNTDB_ENTRY 2040u
#define VFS_MOUNTDB_ENTRIES 4096u
static bool mountdb_name(const uint8_t *p, uint32_t bytes, const char *name)
{
    size_t n = strlen(name);
    if (bytes != n * 2u) return false;
    for (size_t i = 0; i < n; i++) {
        uint16_t c = fs_rd16(p + i * 2u);
        if (c >= 0x80 || path_upper((uint8_t)c) != path_upper((uint8_t)name[i])) return false;
    }
    return true;
}
static __attribute__((noinline)) int volume_name_drive(struct vfs *v, unsigned d, const char *name, unsigned *target)
{
    struct fs_ro_volume *ro = v->ro_volumes[d]; struct fs_ro_node n;
    int e = VFS_IO(v, ro->ops->root(ro, &n));
    if (!e) e = VFS_IO(v, fs_ro_lookup(ro, n.id, "System Volume Information", &n));
    if (!e) e = VFS_IO(v, fs_ro_lookup(ro, n.id, "MountPointManagerRemoteDatabase", &n));
    if (e) return e == -FS_ENOTDIR || e == -FS_EOPNOTSUPP ? -FS_ENOENT : e;
    if (n.attr & FS_RO_DIRECTORY) return -FS_ENOENT;
    uint8_t *entry = fs_alloc(VFS_MOUNTDB_ENTRY); if (!entry) return -FS_ENOMEM;
    uint64_t at = 0; e = -FS_ENOENT;
    for (unsigned i = 0; i < VFS_MOUNTDB_ENTRIES && at + 16u <= n.size; i++) {
        size_t done = 0; int x = VFS_IO(v, fs_ro_read(ro, n.id, at, entry, 16, &done));
        if (x) { e = x; break; }
        uint32_t size = fs_rd32(entry);
        if (done != 16 || size < 16u || size > VFS_MOUNTDB_ENTRY || at + size > n.size) break; /* end, as ReactOS truncates */
        x = VFS_IO(v, fs_ro_read(ro, n.id, at, entry, size, &done));
        if (x) { e = x; break; }
        uint32_t so = fs_rd16(entry + 8), sl = fs_rd16(entry + 10), uo = fs_rd16(entry + 12), ul = fs_rd16(entry + 14);
        if (done != size || so + sl > size || uo + ul > size) break;
        if (mountdb_name(entry + so, sl, name)) {
            for (unsigned k = 0; k < 26; k++)
                if (v->volume_id_length[k] == ul && v->volume_id_generation[k] == v->generation[k] &&
                    vfs_drive_present(v, k) && !memcmp(v->volume_id[k], entry + uo, ul)) { *target = k; e = 0; break; }
            break; /* one entry per volume name; not mounted here: path not found */
        }
        at += size;
    }
    fs_free(entry); return e;
}
int vfs_find_reparse_tag(struct vfs *v, const struct vfs_find *f, const char *name, uint32_t *tag)
{
    *tag = 0;
    if (!f->ro || f->drive >= 26) return -FS_EINVAL;
    struct fs_ro_link *link = fs_alloc(sizeof(*link)); if (!link) return -FS_ENOMEM;
    vfs_lock(v, vfs_drive_mask(f->drive));
    struct fs_ro_volume *ro = v->ro_volumes[f->drive]; struct fs_ro_node n;
    int e = !ro || f->generation != v->generation[f->drive] ? -FS_EIO : 0;
    if (!e) e = VFS_IO(v, fs_ro_lookup_entry(ro, f->ro_directory, name, &n));
    if (!e) e = VFS_IO(v, fs_ro_link(ro, n.id, link));
    if (!e || e == -FS_EOPNOTSUPP) { *tag = link->tag; e = 0; } /* any tag, followed or not */
    vfs_unlock(v); fs_free(link); return e;
}
int vfs_link_locked(struct vfs *v, unsigned d, uint64_t id, struct fs_ro_link *link, unsigned *target)
{
    if (d >= 26 || !v->ro_volumes[d] || !link || !target) return -FS_EINVAL;
    int e = VFS_IO(v, fs_ro_link(v->ro_volumes[d], id, link));
    if (e == -FS_EIO) vfs_ro_check_locked(v, d);
    /* A reparse point without readable link data (no $REPARSE_POINT, a
     * malformed buffer, another tag) is not followed: it answers as before
     * (EOPNOTSUPP); only device and memory errors are reported. */
    if (e && e != -FS_EIO && e != -FS_ENOMEM && e != -FS_EQUARANTINED) return -FS_EOPNOTSUPP;
    if (e) return e;
    switch (link->kind) {
    case FS_RO_LINK_DRIVE: *target = link->drive; break;
    case FS_RO_LINK_VOLUME: e = volume_name_drive(v, d, link->volume, target); if (e) return e; break;
    case FS_RO_LINK_ROOTED: case FS_RO_LINK_RELATIVE: *target = d; break;
    default: return -FS_EOPNOTSUPP; /* UNC: no remote symbolic links (yet) */
    }
    return *target < 26 && vfs_drive_present(v, *target) ? 0 : -FS_ENOENT;
}
/* ---- sec-k03: legacy-table subjects and authorization ---------------- */
/* Weak: the standalone F1 harnesses link no credential implementation; a
 * subject table then cannot be bound and every subject check denies. */
extern int security_subject_get(struct security_subject *) __attribute__((weak));
extern void security_subject_put(struct security_subject *) __attribute__((weak));
extern bool security_subject_live(const struct security_subject *) __attribute__((weak));
int vfs_table_init_subject(struct vfs *v, struct vfs_table *t, unsigned d, struct security_subject *s) {
    if (!s || !security_subject_get || !security_subject_put) return -FS_EACCES;
    int e=security_subject_get(s); if (e) return e;
    e=vfs_table_init(v,t,d);
    if (e) { security_subject_put(s); return e; }
    t->subject=s; return 0;
}
int vfs_table_bind_subject(struct vfs_table *t, struct security_subject *s) {
    if (!t || !t->vfs || !s || !security_subject_get || !security_subject_put) return -FS_EINVAL;
    struct vfs *v=t->vfs; vfs_lock(v,0); int e=t->subject ? -FS_EBUSY : 0;
    for (unsigned i=0;!e && i<VFS_HANDLES;i++) if (t->handles[i]) e=-FS_EBUSY;
    if (!e) e=security_subject_get(s);
    if (!e) t->subject=s;
    vfs_unlock(v); return e;
}
/* A stopping process or closing session gets no fresh I/O through its
 * table; close and commit still release what it owns. */
static int table_live(const struct vfs_table *t) {
    return !t->subject ? 0 : security_subject_live && security_subject_live(t->subject) ? 0 : -FS_EACCES;
}
static int table_authorize(struct vfs_table *t, const char *path, unsigned flags, unsigned access,
                           struct vfs_policy_target *out) {
    memset(out,0,sizeof(*out));
    if (!t->subject) return 0;
    if (!px_table_authorize_locked) return -FS_EACCES;
    return px_table_authorize_locked(t,path,flags,access,out);
}
/* The authorized object is the one the legacy lookup reached. */
static bool target_matches(const struct vfs_table *t, const struct vfs_policy_target *g, struct fat_volume *vol,
                           const struct fat_entry *ent, uint32_t directory) {
    if (!t->subject || g->ro) return true;
    if (g->volume!=vol) return false;
    if (!ent) return !g->exists && g->directory==directory;
    if (!g->exists) return false;
    return ent->index==UINT32_MAX ? g->index==UINT32_MAX && g->directory==ent->first :
        g->parent==ent->parent && g->index==ent->index;
}
#define TABLE_ATTEMPTS 3u
/* Kernel-only interfaces (logs, pagefile) never accept a user table. */
static int kernel_table(const struct vfs_table *t) { return t->subject ? -FS_EACCES : 0; }
/* ---- end sec-k03 ------------------------------------------------------ */
static int ro_target(struct vfs_table *t, const char *path)
{
    unsigned d = t->drive;
    if (path && path[0] && path[1] == ':') d = (unsigned)(path_upper((uint8_t)path[0]) - 'A');
    int admission=vfs_admit(t->vfs,0,t->request); if (admission) return admission;
    int result=d<26 && t->vfs->ro_volumes[d];
    vfs_unlock(t->vfs); return result;
}
static int ro_path(struct vfs_table *t, const char *path, unsigned *drive, struct fs_ro_node *node,
                   char canonical[FS_PATH_BYTES])
{
    unsigned d = t->vfs->default_drive;
    if (!path || !path[0]) return -FS_EINVAL;
    if (path[1] == ':') d = (unsigned)(path_upper((uint8_t)path[0]) - 'A');
    if (d >= 26) return -FS_EINVAL;
    char full[FS_PATH_BYTES];
    int e = path_normalize(path, d, t->cwd[d], drive, full); if (e) return e;
    e = vfs_ro_check_locked(t->vfs, d); if (e) return e;
    struct fs_ro_volume *v = t->vfs->ro_volumes[d];
    e = VFS_IO(t->vfs,v->ops->root(v, node)); if (e) return e;
    if (canonical) memcpy(canonical, "/", 2);
    const char *p = full + 1; unsigned used = 1;
    while (*p) {
        char name[FS_NAME_BYTES]; unsigned n = 0;
        while (*p && *p != '/') name[n++] = *p++;
        name[n] = 0;
        if (!(node->attr & FS_RO_DIRECTORY)) return -FS_ENOTDIR;
        e = VFS_IO(t->vfs,fs_ro_lookup(v, node->id, name, node)); if (e) break;
        if (canonical) {
            n = (unsigned)strlen(node->name);
            if (used > 1) canonical[used++] = '/';
            if (used + n >= FS_PATH_BYTES) return -FS_ENAMETOOLONG;
            memcpy(canonical + used, node->name, n + 1); used += n;
        }
        if (*p) p++;
    }
    if (e == -FS_EIO) vfs_ro_check_locked(t->vfs, d);
    return e;
}
static void ro_entry(const struct fs_ro_node *n, struct fat_entry *out)
{
    memset(out, 0, sizeof(*out)); memcpy(out->name, n->name, sizeof(out->name));
    memcpy(out->alias, n->alias, sizeof(out->alias)); out->size = (uint32_t)n->size; out->attr = n->attr;
    out->provider_times=true; out->provider_ext=(uint8_t)(n->ext & FS_RO_EXT_FILE_ATTRIBUTES);
    out->create_filetime=n->create_time; out->access_filetime=n->access_time; out->write_filetime=n->write_time;
    uint16_t time; uint8_t tenths;
    fs_filetime_dos(n->create_time,&out->times.create_date,&out->times.create_time,&out->times.create_tenths);
    fs_filetime_dos(n->access_time,&out->times.access_date,&time,&tenths);
    fs_filetime_dos(n->write_time,&out->times.write_date,&out->times.write_time,&tenths);
}
/* ---- fx-ntfsreparse: the legacy tables (DOS INT 21h, Win16, kernel) ------
 * Windows' I/O manager reparses a name whenever the file system answers
 * STATUS_REPARSE for a junction or symbolic link on it, from the start of
 * the new name, up to 63 times (fs_ro.h). These tables name files by text,
 * so an operation first rewrites its path the same way: every junction or
 * symbolic link it crosses (the last component too when follow_leaf: open,
 * chdir; not for name operations, which act on the link itself: stat,
 * attributes, delete, rename, mkdir, a search pattern) is replaced by its
 * target and the walk restarts on the result, possibly on another letter.
 * Only the reparse points CiukiOS follows are replaced (vfs_link_locked);
 * any other entry, a missing name or an error stops the rewrite and the
 * operation itself reports it on the text reached so far. Each step holds
 * the namespace and one letter and borrows nothing across steps, so the
 * letters are taken in order and never nested. The operation then
 * authorizes and acts on the final text: the access checks are those of
 * the target, and a read-only target volume stays read-only. *out is null
 * when nothing was crossed, else an "X:/..." text the caller frees. */
#define REPARSE_TEXT (FS_PATH_BYTES + 3u)
static __attribute__((noinline)) int reparse_step(struct vfs_table *t, const char *cur, bool follow_leaf,
                                                  struct fs_ro_link *link, char *full, char *next, bool *hop,
                                                  bool *joined)
{
    *hop = false; *joined = false;
    unsigned d = t->drive;
    if (cur[0] && cur[1] == ':') d = (unsigned)(path_upper((uint8_t)cur[0]) - 'A');
    if (d >= 26 || !__atomic_load_n(&t->vfs->ro_volumes[d], __ATOMIC_RELAXED)) return 0;
    int e = vfs_admit(t->vfs, vfs_drive_mask(d), t->request); if (e) return e;
    struct fs_ro_volume *ro = t->vfs->ro_volumes[d];
    unsigned drive; struct fs_ro_node node;
    if (!ro || path_normalize(cur, d, t->cwd[d], &drive, full)) { vfs_unlock(t->vfs); return 0; }
    /* No link walk on ISO and other providers without reparse points.
     * Leave expiry to the operation that can report it. Keep relative
     * path joining below, including after a cross-volume hop. */
    bool walk=ro->ops->reparse!=0;
    if (walk && (vfs_ro_check_locked(t->vfs, d) ||
        VFS_IO(t->vfs, ro->ops->root(ro, &node)))) { vfs_unlock(t->vfs); return 0; }
    const char *p = full + 1; char name[FS_NAME_BYTES]; size_t parent_end = 1, link_end = 0;
    while (walk && *p) {
        const char *start = p; unsigned n = 0;
        while (*p && *p != '/') { if (n + 1 >= sizeof(name)) { vfs_unlock(t->vfs); return 0; } name[n++] = *p++; }
        name[n] = 0;
        if (!(node.attr & FS_RO_DIRECTORY)) break;
        uint64_t dir = node.id;
        int x = VFS_IO(t->vfs, fs_ro_lookup(ro, dir, name, &node));
        if (x == -FS_EOPNOTSUPP && (*p || follow_leaf)) {
            struct fs_ro_node entry;
            if (VFS_IO(t->vfs, fs_ro_lookup_entry(ro, dir, name, &entry)) || !(entry.ext & FS_RO_EXT_REPARSE)) break;
            x = vfs_link_locked(t->vfs, d, entry.id, link, &drive);
            if (x == -FS_EOPNOTSUPP) break;
            if (x == -FS_ENOENT) x = -FS_ENOTDIR; /* target volume not mounted: path not found */
            if (x) { e = x; break; }
            parent_end = (size_t)(start - full) - 1; link_end = (size_t)(p - full);
            *hop = true; break;
        }
        if (x) break;
        if (*p) p++;
    }
    if (!e && !*hop) {
        /* A relative name on an NTFS letter is passed on joined to the
         * current directory, which may itself have been entered through a
         * junction (chdir_link): the operation and its authorization then
         * name the same absolute text. */
        const char *q = cur[0] && cur[1] == ':' ? cur + 2 : cur;
        size_t k = strlen(full);
        if (*q != '/' && *q != '\\' && k + 3 <= REPARSE_TEXT) {
            next[0] = (char)('A' + d); next[1] = ':'; memcpy(next + 2, full, k + 1); *joined = true;
        }
    }
    if (*hop) {
        /* The target, then the components after the link. A relative link
         * continues from the link's folder; path_normalize folds its "..". */
        const char *rest = full + link_end; size_t used = 0;
        next[used++] = (char)('A' + drive); next[used++] = ':';
        if (link->kind == FS_RO_LINK_RELATIVE) {
            size_t k = parent_end ? parent_end : 1;
            if (used + k + 1 >= REPARSE_TEXT) e = -FS_ENAMETOOLONG;
            else { memcpy(next + used, full, k); used += k; if (next[used - 1] != '/') next[used++] = '/'; }
        }
        const char *target = link->path;
        size_t k = strlen(target), r = strlen(rest);
        if (k == 1 && target[0] == '/' && r) k = 0; /* the root, then "/rest" */
        if (!e && used + k + r + 1 > REPARSE_TEXT) e = -FS_ENAMETOOLONG;
        if (!e) { memcpy(next + used, target, k); used += k; memcpy(next + used, rest, r); used += r; next[used] = 0; }
    }
    vfs_unlock(t->vfs); return e;
}
static int reparse_rewrite(struct vfs_table *t, const char *path, bool follow_leaf, char **out)
{
    *out = 0;
    if (!t || !path || !path[0] || ((path[0] == '/' || path[0] == '\\') && (path[1] == '/' || path[1] == '\\'))) return 0;
    unsigned d = t->drive;
    if (path[1] == ':') d = (unsigned)(path_upper((uint8_t)path[0]) - 'A');
    bool any = false; /* no NTFS letter at all: nothing to cross */
    for (unsigned i = 0; i < 26 && !any; i++) any = __atomic_load_n(&t->vfs->ro_volumes[i], __ATOMIC_RELAXED) != 0;
    if (d >= 26 || !any) return 0;
    struct fs_ro_link *link = fs_alloc(sizeof(*link)); char *full = fs_alloc(FS_PATH_BYTES);
    char *text = fs_alloc(REPARSE_TEXT), *next = fs_alloc(REPARSE_TEXT);
    int e = link && full && text && next ? 0 : -FS_ENOMEM; bool crossed = false;
    for (unsigned hops = 0; !e;) {
        bool hop = false, joined = false;
        e = reparse_step(t, crossed ? text : path, follow_leaf, link, full, next, &hop, &joined);
        if (!e && joined && !crossed) { memcpy(text, next, strlen(next) + 1); crossed = true; }
        if (e || !hop) break;
        if (++hops > FS_RO_LINK_HOPS) { e = -FS_ELINKS; break; }
        memcpy(text, next, strlen(next) + 1); crossed = true;
    }
    if (link) fs_free(link);
    if (full) fs_free(full);
    if (next) fs_free(next);
    if (!e && crossed) *out = text;
    else if (text) fs_free(text);
    return e;
}
/* ---- fx-bc-ntfsw: writable fs_ro volumes (NTFS) --------------------------
 * Mutations run under the namespace lock like every fs_ro call; the driver
 * orders its own durability. Names passed down are the view's long names,
 * so a DOS alias in a path reaches the right file. */
static int ro_parent(struct vfs_table *, const char *, unsigned *, struct fs_ro_node *, char [FS_NAME_BYTES]);
/* fx-ntfsbeta: after ro_path refused path with EOPNOTSUPP, its last
 * component as an entry whose content the driver does not open (an NTFS
 * EFS-encrypted file, a junction, a symbolic link: fs_ro_lookup_entry), for
 * a name operation (stat, delete, rename), as Windows reports, deletes and
 * renames those without the key or the target. The parent is traversed as
 * usual, so such an entry is never entered. noinline: its own path and
 * name buffers stay out of the callers' frames. */
static __attribute__((noinline)) int ro_leaf_entry(struct vfs_table *t, const char *path, unsigned *drive,
                                                    struct fs_ro_node *node)
{
    struct fs_ro_node parent; char leaf[FS_NAME_BYTES]; unsigned d;
    int e = ro_parent(t, path, &d, &parent, leaf); if (e) return e;
    e = VFS_IO(t->vfs, fs_ro_lookup_entry(t->vfs->ro_volumes[d], parent.id, leaf, node));
    if (!e) *drive = d;
    return e;
}
static int ro_parent(struct vfs_table *t, const char *path, unsigned *drive, struct fs_ro_node *parent,
                     char leaf[FS_NAME_BYTES])
{
    unsigned d = t->vfs->default_drive;
    if (!path || !path[0]) return -FS_EINVAL;
    if (path[1] == ':') d = (unsigned)(path_upper((uint8_t)path[0]) - 'A');
    if (d >= 26) return -FS_EINVAL;
    char full[FS_PATH_BYTES]; int e = path_normalize(path, d, t->cwd[d], drive, full); if (e) return e;
    char *slash = 0; for (char *p = full; *p; p++) if (*p == '/') slash = p;
    if (!slash || !slash[1]) return -FS_EACCES; /* the root has no parent */
    size_t n = strlen(slash + 1); if (n >= FS_NAME_BYTES) return -FS_ENAMETOOLONG;
    memcpy(leaf, slash + 1, n + 1);
    char where[FS_PATH_BYTES + 3]; where[0] = (char)('A' + *drive); where[1] = ':';
    size_t prefix = (size_t)(slash - full); if (!prefix) prefix = 1;
    memcpy(where + 2, full, prefix); where[2 + prefix] = 0;
    unsigned again; e = ro_path(t, where, &again, parent, 0); if (e) return e;
    return parent->attr & FS_RO_DIRECTORY ? 0 : -FS_ENOTDIR;
}
static bool ro_open_id(struct vfs *v, struct fs_ro_volume *ro, uint64_t id)
{
    for (unsigned i = 0; i < VFS_NODES; i++)
        if (v->nodes[i].refs && v->nodes[i].ro == ro && v->nodes[i].ro_id == id) return true;
    return false;
}
/* Size, times and attributes of every open node of one file after a change
 * through either layer (fx-bc-ntfsw round 3: one file object); fx-ntfsreparse
 * (review L9): an entry whose content is not opened (an EFS file, a reparse
 * point) too, from its record (fs_ro_refresh_entry). */
void vfs_ro_changed_locked(struct vfs *v, struct fs_ro_volume *ro, uint64_t id)
{
    struct fs_ro_node fresh;
    if (!ro || VFS_IO(v, fs_ro_refresh_entry(ro, id, &fresh))) return;
    for (unsigned i = 0; i < VFS_NODES; i++) {
        struct vfs_node *n = &v->nodes[i];
        if (!n->refs || n->ro != ro || n->ro_id != id) continue;
        n->ro_size = fresh.size;
        struct fs_ro_node named = fresh; memcpy(named.name, n->entry.name, sizeof(named.name));
        memcpy(named.alias, n->entry.alias, sizeof(named.alias));
        ro_entry(&named, &n->entry);
        n->entry.size = fresh.size > UINT32_MAX ? UINT32_MAX : (uint32_t)fresh.size;
    }
    if (px_ro_changed) px_ro_changed(v, ro, id);
}
static void ro_node_refresh(struct vfs *v, struct vfs_node *node) { vfs_ro_changed_locked(v, node->ro, node->ro_id); }
static uint64_t ro_filetime(uint16_t date, uint16_t time, uint8_t tenths) { return fs_dos_filetime(date, time, tenths); }
static __attribute__((noinline)) int ro_open(struct vfs_table *t, const char *path, unsigned flags, unsigned deny, unsigned mode, unsigned *status,
                   uint8_t attr)
{
    struct vfs *v = t->vfs; int admission=path_lock(t,path,0,0); if (admission) return admission;
    struct fs_ro_node ent; unsigned drive = 26; int e; bool create = false;
    struct vfs_policy_target grant;
    if ((e = table_authorize(t, path, flags & VFS_CREATE ? VFS_POLICY_MISSING : 0,
                             POLICY_READ | (flags & (VFS_WRITE | VFS_TRUNCATE) ? POLICY_WRITE : 0), &grant))) goto out; /* sec-k03 */
    e = ro_path(t, path, &drive, &ent, 0);
    if (e == -FS_ENOENT && (flags & VFS_CREATE)) create = true;
    else if (e) goto out;
    if (drive >= 26 || !v->ro_volumes[drive]) { e = -FS_EIO; goto out; }
    struct fs_ro_volume *ro = v->ro_volumes[drive];
    /* fx-redsd D1 (lead decision 2026-11-23): CREATE on an existing name
     * without EXCLUSIVE/FAIL_EXISTING is an open of that file (OPEN_ALWAYS,
     * O_CREAT without O_EXCL), so read access to it opens it on a
     * read-only volume: NT CDFS CdCommonCreate opens a found name for
     * FILE_OPEN_IF, Linux lookup_open never asks for write access for an
     * existing O_CREAT target. Write, truncate, a create of a missing name
     * and a create-new of an existing name still need a writable volume
     * (CDFS refuses FILE_CREATE before the name walk). */
    bool mutate = (flags & (VFS_WRITE | VFS_TRUNCATE | VFS_EXCLUSIVE | VFS_FAIL_EXISTING)) || create;
    if (mutate && (e = VFS_IO(v, fs_ro_writable(ro)))) goto out;
    if (!create && (flags&VFS_FAIL_EXISTING)) { e=-FS_EEXIST; goto out; }
    if (!create && (flags&(VFS_CREATE|VFS_EXCLUSIVE))==(VFS_CREATE|VFS_EXCLUSIVE)) { e=-FS_EEXIST; goto out; }
    if (!create && (ent.attr & FS_RO_DIRECTORY)) { e = -FS_EISDIR; goto out; }
    if (!create && (flags & (VFS_WRITE | VFS_TRUNCATE)) && (ent.attr & FS_RO_READONLY)) { e = -FS_EACCES; goto out; }
    if (create && (attr & FAT_ATTR_DIR)) { e = -FS_EISDIR; goto out; }
    if (mode == 0) deny = (flags & 3) == VFS_READ ? VFS_DENY_WRITE : VFS_DENY_ALL;
    if (!create && px_ro_share && (e=px_ro_share(v,drive,ent.id,flags&3,deny,mode,t->owner))) goto out;
    if (!create && ent.size > UINT32_MAX) { e = -FS_EFBIG; goto out; }
    struct vfs_node *node = 0, *free_node = 0;
    if (!create) for (unsigned i = 0; i < VFS_NODES; i++) {
        struct vfs_node *n = &v->nodes[i];
        if (!n->refs) free_node = n;
        else if (n->ro == ro && n->ro_id == ent.id && n->generation == v->generation[drive]) node = n;
    } else for (unsigned i = 0; i < VFS_NODES; i++) if (!v->nodes[i].refs) free_node = &v->nodes[i];
    if (node) for (unsigned i = 0; i < VFS_DESCRIPTIONS; i++) {
        struct vfs_description *d = &v->descriptions[i];
        if (d->refs && d->node == node) {
            unsigned old_mode=d->dos_mode==255 ? d->deny==3 ? 1 : d->deny==2 ? 2 : d->deny==1 ? 3 : 4 : d->dos_mode;
            unsigned new_mode=mode==255 ? deny==3 ? 1 : deny==2 ? 2 : deny==1 ? 3 : 4 : mode;
            e=vfs_dos_share(old_mode,d->access,d->owner,new_mode,flags&3,d->owner_type==t->owner_type ? t->owner : ~d->owner,
                            (ent.attr & FS_RO_READONLY) != 0);
            if (mode==255 && d->dos_mode==255) e=((d->deny&(flags&3)) || (deny&d->access)) ? -FS_EACCES : 0;
            if (e) goto out;
        }
    }
    if (!node) node = free_node;
    struct vfs_description *desc = 0; int h = -1;
    for (unsigned i = 0; i < VFS_DESCRIPTIONS; i++) if (!v->descriptions[i].refs) { desc = &v->descriptions[i]; break; }
    for (unsigned i = 0; i < VFS_HANDLES; i++) if (!t->handles[i]) { h = (int)i; break; }
    if (!node || !desc || h < 0) { e = -FS_EMFILE; goto out; }
    if (create) {
        struct fs_ro_node parent; char leaf[FS_NAME_BYTES]; unsigned pd;
        if ((e = ro_parent(t, path, &pd, &parent, leaf))) goto out;
        /* New files carry the archive bit, as on Windows and FAT. */
        e = VFS_IO(v, fs_ro_create(ro, parent.id, leaf, (uint8_t)((attr & 7) | FAT_ATTR_ARCHIVE), false, &ent));
        if (e) goto out;
        ent.parent = parent.id;
    } else if (flags & VFS_TRUNCATE) {
        if ((e = VFS_IO(v, fs_ro_resize(ro, ent.id, 0)))) goto out;
        ent.size = 0;
    }
    if (!node->refs) {
        node->ro = ro; node->ro_id = ent.id; node->ro_size = ent.size;
        node->drive = drive; node->generation = v->generation[drive]; ro_entry(&ent, &node->entry);
    } else if (flags & VFS_TRUNCATE) ro_node_refresh(v, node);
    /* fx-q3stab: fields first while the slot is still free, then publish. */
    node->refs++; *desc = (struct vfs_description){ .access = flags & 3, .deny = deny,
        .owner=t->owner, .owner_type=t->owner_type, .dos_mode=mode, .granted=grant.granted };
    description_publish(v, desc, node);
    t->handles[h] = desc; if (status) *status = create ? 2 : flags & VFS_TRUNCATE ? 3 : 1; e = h;
out: vfs_unlock(v); return e;
}
static int ro_handle(struct vfs *v, struct vfs_node *n)
{
    if (n->drive >= 26 || n->generation != v->generation[n->drive] || v->ro_volumes[n->drive] != n->ro) return -FS_EIO;
    return vfs_ro_check_locked(v, n->drive);
}
void vfs_detach_prepared_locked(struct vfs *v, unsigned d) {
    if (v->ro_volumes[d]) {
        struct fs_ro_volume *ro = v->ro_volumes[d];
        if(v->policy[d]) { v->policy[d]->ready=false; v->policy[d]=0; }
        if (px_volume_detached) px_volume_detached(v,d);
        VFS_IO_VOID(v,fs_ro_unmount(ro)); v->ro_volumes[d]=0; v->generation[d]++; namespace_changed();
        ro->changed=0; ro->changed_ctx=0; watch_drive_changed(v,d,ro); /* fx-gap61 w32r4: eject */
        for (unsigned i=0; i<VFS_TABLES; i++) if (v->tables[i]) { memcpy(v->tables[i]->cwd[d],"/",2); v->tables[i]->cwd_cluster[d]=0; }
        return;
    }
    struct fat_volume *vol=v->volumes[d];
    VFS_IO_VOID(v,fat_commit_unmount(vol));
    if(v->policy[d]) { v->policy[d]->ready=false; v->policy[d]=0; }
    if (px_volume_detached) px_volume_detached(v,d);
    vfs_identity_expire(v,vol); vol->identity_changed=0; vol->identity_ctx=0;
    fs_lock_take(&v->identity_lock); watch_volume_changed(v,vol,true); fs_lock_drop(&v->identity_lock);
    watch_drive_changed(v,d,0); /* fx-gap61 w32r4 */
    vol->io_window=0; vol->io_window_ctx=0;
    v->volumes[d]=0; v->generation[d]++; namespace_changed();
    for (unsigned i=0;i<VFS_TABLES;i++) if (v->tables[i]) {
        v->tables[i]->cwd[d][0]='/'; v->tables[i]->cwd[d][1]=0; v->tables[i]->cwd_cluster[d]=0;
    }
}
int vfs_detach_locked(struct vfs *v, unsigned d) {
    vfs_reserve_locked(v,vfs_drive_mask(d));
    if (d>=26) return -FS_EINVAL;
    if (v->transaction_users[d]) return -FS_EBUSY;
    if (v->ro_volumes[d]) {
        struct fs_ro_volume *ro=v->ro_volumes[d];
        for (unsigned i=0;i<VFS_NODES;i++) if (v->nodes[i].refs && v->nodes[i].ro==ro && v->nodes[i].generation==v->generation[d]) return -FS_EBUSY;
        if (px_ro_busy && px_ro_busy(v,ro)) return -FS_EBUSY;
    } else {
        struct fat_volume *vol=v->volumes[d];
        if (!vol) return -FS_ENOENT;
        for (unsigned i=0;i<VFS_NODES;i++) if (v->nodes[i].refs && v->nodes[i].volume==vol) return -FS_EBUSY;
        if (px_volume_busy && px_volume_busy(v,vol)) return -FS_EBUSY;
        if (vfs_identity_busy(v,vol)) return -FS_EBUSY;
        int e=VFS_IO(v,fat_unmount(vol)); if (e) return e;
    }
    vfs_detach_prepared_locked(v,d);
    return 0;
}
int vfs_detach(struct vfs *v, unsigned d) {
    vfs_lock(v,0);
    int e=vfs_detach_locked(v,d);
    vfs_unlock(v); return e;
}
int vfs_table_init(struct vfs *v, struct vfs_table *t, unsigned d) {
    if (d>=26) return -FS_EINVAL;
    vfs_lock(v,0); int slot=-1;
    for (unsigned i=0;i<VFS_TABLES;i++) { if (v->tables[i]==t) { vfs_unlock(v); return -FS_EBUSY; } if (!v->tables[i]) slot=(int)i; }
    if (slot<0) { vfs_unlock(v); return -FS_EMFILE; }
    memset(t,0,sizeof(*t)); t->vfs=v; t->drive=d;
    t->owner=(uintptr_t)t; /* distinct default native contexts, including inheritance */
    for (unsigned i=0;i<26;i++) { t->cwd[i][0]='/'; t->cwd[i][1]=0; }
    v->tables[slot]=t; vfs_unlock(v); return 0;
}
static unsigned description_index(const struct vfs *v,const struct vfs_description *d) {
    return d>=v->descriptions && d<v->descriptions+VFS_DESCRIPTIONS ? (unsigned)(d-v->descriptions) : 0xffffu;
}
static int release_description(struct vfs *v,struct vfs_description *d) {
    if (!d) return 0;
    int e=0;
    if (!d->refs || !d->node) {
        /* fx-q3stab: releasing a free slot (a second release, or a holder that
         * kept the pointer without its own reference) decremented refs to
         * UINT_MAX with node NULL: a slot no opener reused and every walker
         * dereferenced. Count it and change nothing; a live slot without a
         * node (never published that way any more) is reclaimed. */
        fs_lock_take(&v->identity_lock);
        slot_fault_locked(v,description_index(v,d),d->refs,"release");
        fs_lock_drop(&v->identity_lock);
        if (d->refs==1) description_retire(v,d,0); else if (d->refs) d->refs--;
        return -FS_EBADF;
    }
    if (d->refs==1) {
        if(d->network) {
            struct vfs_network_file *f=d->network;
            int e=VFS_PROVIDER_IO(v,np_close(v->network,f->id,f->token));
            fs_contig_free(f,sizeof(*f)); description_retire(v,d,d->node); return e;
        }
        if(d->owner_type==VFS_OWNER_DOS && d->node && !d->node->ro)
            vfs_startup_finish_locked(v,d,d->node->volume,&d->node->entry);
        if (d->stream.cache) {
            /* Retain the closing slots/volume guard through retirement, but
             * never hold namespace across an issued speculative command.
             * Identified unrelated readers may pass this close phase. */
            unsigned drive=d->node->drive;
            struct vfs_node *previous=v->io_file[drive];
            bool announce=(v->active&vfs_drive_mask(drive)) && !previous;
            if (announce) v->io_file[drive]=d->node;
            struct vfs_io_state io=vfs_io_begin_locked(v);
            /* This phase only retires the description's speculative reads.
             * Its live slot and io_file pin the file; no FAT workspace or
             * metadata guard is needed during the wait/cache scan. */
            struct vfs_hold_info saved; struct vfs_lifetime pin;
            if (announce) window_pause(v,drive,&saved,&pin);
            cache_stream_close(&d->stream);
            if (announce) window_resume(v,drive,&saved,VFS_WINDOW_NONE,&pin);
            vfs_io_end_locked(v,io);
            if (announce) v->io_file[drive]=previous;
        }
        for (unsigned i=0;i<VFS_RANGE_LOCKS;i++) if (v->range_locks[i].description==d)
            memset(&v->range_locks[i],0,sizeof(v->range_locks[i]));
        /* Retain the slots until final-close callbacks finish their I/O. */
        struct vfs_node *last=0;
        if (d->node->refs==1) {
            if (px_legacy_closed) e=px_legacy_closed(v,d->node);
            if (d->node->volume && d->node->generation==v->generation[d->node->drive])
                d->node->volume->capacity_reserved-=d->node->journal_reserved;
            vfs_identity_put(v,d->node->identity);
            last=d->node;
        } else d->node->refs--;
        description_retire(v,d,last);
    } else d->refs--;
    return e;
}
static int close_handle(struct vfs_table *t, unsigned h) {
    struct vfs_description *d=t->handles[h]; t->handles[h]=0;
    if (d) for (unsigned i=0;i<VFS_RANGE_LOCKS;i++)
        if (t->vfs->range_locks[i].description==d && (t->vfs->range_locks[i].owner==t->owner && t->vfs->range_locks[i].owner_type==t->owner_type))
            memset(&t->vfs->range_locks[i],0,sizeof(t->vfs->range_locks[i]));
    return release_description(t->vfs,d);
}
void vfs_table_destroy(struct vfs_table *t) {
    struct vfs *v=t->vfs; vfs_lock(v,0);
    operation_tag(v,"close"); vfs_site_locked(v,"teardown");
    uint32_t mask=0;
    for (unsigned i=0;i<VFS_HANDLES;i++) if (t->handles[i]) mask|=vfs_drive_mask(t->handles[i]->node->drive);
    /* A suspended mutation still borrows this table/description until its
     * final namespace turn returns to the public operation. Teardown waits
     * without reserving the volume needed by that retirement. */
    for (;;) {
        bool pending=false;
        for (unsigned d=0;d<26;d++) if ((mask&(1u<<d)) && v->transaction_users[d]) pending=true;
        if (!pending) break;
        fs_event_wait(&v->volume_changed,&v->lock);
    }
    vfs_reserve_locked(v,mask);
    for (unsigned i=0;i<VFS_HANDLES;i++) close_handle(t,i);
    for (unsigned i=0;i<VFS_TABLES;i++) if (v->tables[i]==t) v->tables[i]=0;
    struct security_subject *subject=t->subject; /* sec-k03 */
    t->vfs=0; t->subject=0; vfs_unlock(v);
    if (subject && security_subject_put) security_subject_put(subject);
}
/* fx-layout R3-2: the table's normalized path is the LOGICAL one; on a
 * layout-1 system volume the longest view replaces its prefix by the physical
 * directory. noinline: the copy stays out of the callers' frames. */
static __attribute__((noinline)) int layout_view(struct vfs_table *t,unsigned drive,char out[FS_PATH_BYTES]) {
    const struct nl_namespace *views=native_layout_views && native_layout_map ? native_layout_views(t->vfs,drive) : 0;
    if (!views) return 0;
    char physical[FS_PATH_BYTES];
    int e=native_layout_map(views,t->subject,out,physical,sizeof(physical));
    if (e<=0) return e; /* FS_ codes are the errno values */
    unsigned count=2; const char *check=physical;
    while (*check) { uint16_t c; if (path_decode(&check,&c)) return -FS_EINVAL; if (++count>FS_PATH_CHARS) return -FS_ENAMETOOLONG; }
    memcpy(out,physical,strlen(physical)+1); return 0;
}
static int normalize(struct vfs_table *t, const char *s, unsigned *drive, char out[FS_PATH_BYTES]) {
    if (!s || !*s) return -FS_EINVAL;
    unsigned d=t->vfs->default_drive;
    if (s[1]==':') { d=(unsigned)(path_upper((uint8_t)s[0])-'A'); if (d>=26) return -FS_EINVAL; }
    int e=path_normalize(s,d,t->cwd[d],drive,out); if (e) return e;
    if ((e=layout_view(t,*drive,out))) return e;
    if (t->vfs->volumes[*drive]) return t->vfs->volumes[*drive]->layout_recovery ? -FS_EUCLEAN : 0;
    /* fx-emptydrive: an empty CD-ROM or floppy drive is "not ready". */
    return !t->vfs->ro_volumes[*drive] && vfs_drive_slot(t->vfs,*drive) ? -FS_ENXIO : -FS_ENOENT;
}
/* f1-89 writer turn. One FAT-mutating operation per letter plans and
 * publishes at a time (no spurious EAGAIN, no lost FSInfo/free-count
 * updates). Data transactions give it up around device waits and rebase or
 * merge on return (Amendment 1 item 4). It is acquired before volume
 * admission and waited for with namespace only, so the order is turn ->
 * namespace -> volumes -> cache; nobody waits for it while holding cache
 * pins. Physical readers are excluded from publication steps by the short
 * guard. Logical directory readers also take the turn: provider windows
 * release that guard between the sectors of a namespace publication. */
/* f1-93: logical volumes too. Their mutations give the volume guard up
 * around provider I/O (device windows), so the turn is what keeps a
 * second mutator out for the operation's life. */
static uint32_t turn_drives(struct vfs *v,uint32_t mask) {
    uint32_t out=0;
    for (unsigned d=0;d<26;d++) if ((mask&(1u<<d)) && v->volumes[d]) out|=1u<<d;
    return out;
}
bool vfs_turn_held_locked(struct vfs *v,uint32_t mask) {
    uintptr_t self=fs_task_token();
    for (unsigned d=0;d<26;d++) if ((mask&(1u<<d)) && (!v->turn_depth[d] || v->turn_owner[d]!=self)) return false;
    return true;
}
/* A newcomer never passes a queued writer; queued writers compete only
 * among themselves once the owner leaves. The owner may nest. */
static bool turn_available(struct vfs *v,uint32_t mask,bool queued) {
    uintptr_t self=fs_task_token();
    for (unsigned d=0;d<26;d++) if (mask&(1u<<d)) {
        if (v->turn_depth[d] && v->turn_owner[d]!=self) return false;
        if (!v->turn_depth[d] && v->turn_waiters[d] && !queued) return false;
    }
    return true;
}
/* fx-dosclose4: the outermost take starts the drive's loss accounting for
 * this owner (fault_seen, vfs_description_changed_locked). */
static void turn_hold(struct vfs *v,uint32_t mask) {
    uintptr_t self=fs_task_token();
    for (unsigned d=0;d<26;d++) if (mask&(1u<<d)) {
        struct fat_volume *vol=v->volumes[d];
        if (!v->turn_depth[d] && vol) vol->fault_seen=__atomic_load_n(&vol->fault_absorbed,__ATOMIC_RELAXED);
        v->turn_owner[d]=self; v->turn_depth[d]++;
    }
}
/* fx-dosclose4: a suspended owner keeps its snapshot. Its durable
 * publication may absorb the write fault while the turn is given up
 * (transaction_publish_images, item 4), and a writer that takes the turn
 * meanwhile restarts fault_seen. Restored at resume, the owner's change is
 * still charged with that loss (and, conservatively, with any other one
 * absorbed while it waited); never left unreported. */
struct turn_seen { struct fat_volume *vol; uint32_t seen; };
static struct turn_seen turn_seen_save(struct vfs *v,unsigned drive) {
    struct fat_volume *vol=drive<26 ? v->volumes[drive] : 0;
    return (struct turn_seen){vol,vol ? vol->fault_seen : 0};
}
static void turn_seen_restore(struct vfs *v,unsigned drive,struct turn_seen s) {
    if (s.vol && drive<26 && v->volumes[drive]==s.vol) s.vol->fault_seen=s.seen;
}
static void turn_freed(struct vfs *v,unsigned d) { v->turn_free_since[d]=fs_now_ms(); }
void vfs_turn_drop_locked(struct vfs *v,uint32_t mask) {
    uintptr_t self=fs_task_token(); bool wake=false;
    for (unsigned d=0;d<26;d++)
        if ((mask&(1u<<d)) && v->turn_depth[d] && v->turn_owner[d]==self && !--v->turn_depth[d]) {
            v->turn_owner[d]=0; turn_freed(v,d); wake=true;
            fs_depend_release(&v->turn_owner[d]);
        }
    if (wake) fs_event_wake(&v->volume_changed);
}
/* A wait ends when the turn last became free, not when this task ran again:
 * time the releaser spends on its own device work afterwards is not ours. */
static void turn_wait_record(struct vfs *v,uint32_t mask,uint32_t start) {
    for (unsigned d=0;d<26;d++) if (mask&(1u<<d)) {
        uint32_t end=v->turn_free_since[d];
        if ((int32_t)(end-start)<0) end=start;
        v->turn_waits[d]++; if (end-start>v->turn_wait_max_ms[d]) v->turn_wait_max_ms[d]=end-start;
    }
}
/* f1-98: a queued writer lends its priority to the turn's owner. */
static void turn_depend(struct vfs *v,uint32_t mask) {
    uintptr_t self=fs_task_token();
    for (unsigned d=0;d<26;d++) if ((mask&(1u<<d)) && v->turn_depth[d] && v->turn_owner[d]!=self) {
        fs_depend(v->turn_owner[d],&v->turn_owner[d],FS_DEPEND_DRIVE); return;
    }
    fs_depend(0,0,0);
}
/* Namespace held; the caller holds no reservation that the owner could
 * need. Cancellable through the current request; on error nothing is held. */
static int turn_queue_locked(struct vfs *v,uint32_t mask) {
    if (turn_available(v,mask,false)) { turn_hold(v,mask); return 0; }
    uint32_t start=fs_now_ms(); int e=0;
    for (unsigned d=0;d<26;d++) if (mask&(1u<<d)) v->turn_waiters[d]++;
    while (!e && !turn_available(v,mask,true)) {
        turn_depend(v,mask);
        e=fs_event_wait_request(&v->volume_changed,&v->lock,VFS_WAIT_VOLUME);
    }
    fs_depend(0,0,0);
    for (unsigned d=0;d<26;d++) if (mask&(1u<<d)) v->turn_waiters[d]--;
    if (!e) turn_hold(v,mask);
    turn_wait_record(v,mask,start);
    fs_event_wake(&v->volume_changed); /* other queued writers re-evaluate */
    return e;
}
uint32_t vfs_turn_suspend_locked(struct vfs *v,unsigned drive) {
    if (drive>=26 || !v->turn_depth[drive] || v->turn_owner[drive]!=fs_task_token()) return 0;
    uint32_t depth=v->turn_depth[drive];
    v->turn_depth[drive]=0; v->turn_owner[drive]=0; turn_freed(v,drive);
    fs_depend_release(&v->turn_owner[drive]);
    fs_event_wake(&v->volume_changed); return depth;
}
bool vfs_turn_try_resume_locked(struct vfs *v,unsigned drive,uint32_t depth) {
    if (!depth) return true;
    if (!turn_available(v,1u<<drive,false)) return false;
    v->turn_owner[drive]=fs_task_token(); v->turn_depth[drive]=depth;
    return true;
}
/* Uncancellable: the transaction has durable steps behind it and owns its
 * identity pins; it queues like any writer and never passes one. */
void vfs_turn_resume_locked(struct vfs *v,unsigned drive,uint32_t depth) {
    if (!depth) return;
    uint32_t mask=1u<<drive;
    if (!turn_available(v,mask,false)) {
        uint32_t start=fs_now_ms();
        v->turn_waiters[drive]++;
        while (!turn_available(v,mask,true)) { turn_depend(v,mask); fs_event_wait(&v->volume_changed,&v->lock); }
        fs_depend(0,0,0);
        v->turn_waiters[drive]--;
        turn_wait_record(v,mask,start);
    }
    v->turn_owner[drive]=fs_task_token(); v->turn_depth[drive]=depth;
    fs_event_wake(&v->volume_changed);
}
int vfs_turn_take_locked(struct vfs *v,uint32_t drives,uint32_t *taken) {
    *taken=0; uint32_t mask=turn_drives(v,drives);
    if (!mask) return 0;
    if (turn_available(v,mask,false)) { turn_hold(v,mask); *taken=mask; return 0; }
    /* Same contract as vfs_file_wait_locked: no reservation is retained
     * while waiting, the caller's set is readmitted afterwards. */
    uint32_t active=v->active; unsigned default_drive=v->default_drive;
    struct vfs_hold_info owner=holder_snapshot(&v->namespace_owner);
    vfs_unlock(v); vfs_lock(v,0);
    int e=turn_queue_locked(v,mask);
    vfs_unlock(v); vfs_lock(v,active);
    v->default_drive=default_drive; vfs_tag_locked(v,owner.op); vfs_site_locked(v,owner.site);
    if (!e) *taken=mask;
    return e;
}
/* Public operations: queue for the turn with namespace only, then admit. */
static int turn_acquire(struct vfs *v,uint32_t drives,const struct vfs_request *request,uint32_t *taken) {
    *taken=0;
    int e=vfs_admit(v,0,request); if (e) return e;
    uint32_t mask=turn_drives(v,drives);
    struct fs_request_scope scope; fs_request_enter(&scope,request ? request : fs_request_current());
    if (mask) e=turn_queue_locked(v,mask);
    fs_request_leave(&scope);
    if (!e) *taken=mask;
    vfs_unlock(v); return e;
}
static void turn_release(struct vfs *v,uint32_t taken) {
    if (!taken) return;
    vfs_lock(v,0); vfs_turn_drop_locked(v,taken); vfs_unlock(v);
}
static void writer_unlock(struct vfs *v,uint32_t taken) {
    vfs_turn_drop_locked(v,taken); vfs_unlock(v);
}
/* Writer admission: the turn first (namespace only), then the ordinary
 * FIFO volume admission. A drive attached meanwhile restarts the pair. */
static int path_lock_writer(struct vfs_table *t,const char *a,const char *b,const char *c,uint32_t *turn) {
    *turn=0;
    if(vfs_update_blocked())return -FS_EBUSY;
    for (;;) {
        uint32_t want=vfs_path_mask(t,a) | (b ? vfs_path_mask(t,b) : 0) | (c ? vfs_path_mask(t,c) : 0), taken;
        int e=turn_acquire(t->vfs,want,t->request,&taken); if (e) return e;
        e=path_lock(t,a,b,c);
        if (e) { turn_release(t->vfs,taken); return e; }
        if(vfs_update_blocked()) { writer_unlock(t->vfs,taken); return -FS_EBUSY; }
        if (!(turn_drives(t->vfs,t->vfs->active)&~taken)) { *turn=taken; return 0; }
        writer_unlock(t->vfs,taken);
    }
}
struct transaction_guard {
    struct vfs *v;
    uint32_t mask, turn_saved;
    struct turn_seen seen; /* fx-dosclose4: with turn_saved */
    unsigned drive, default_drive;
    bool retired, gate, read_only;
    char op[12],site[12];
};
/* A publication step excludes metadata holders, queued tickets and, by lead
 * decision (f1-89 Amendment 1 item 4), in-flight open-file readers.
 * f1-93: a read-only transaction (lookup, next entry, commit) publishes
 * nothing: its short steps exclude metadata holders only, never wait for
 * open-file readers and never close reader admission, so a desktop stat is
 * not queued behind another task's 64 KiB device read. */
static bool guard_busy(struct transaction_guard *g) {
    struct vfs *v=g->v;
    bool busy=((v->reserved|v->mutating)&g->mask)!=0;
    if (g->read_only) return busy;
    /* Tickets issued after a refused step (fx-23) wait for it, so only the
     * ones issued before the gate keep the step out. */
    for (unsigned d=0;d<26;d++) if (g->mask&(1u<<d))
        busy|=(v->publish_waiting[d] ? (int32_t)(v->gate_ticket[d]-v->serving[d])>0 : v->next[d]!=v->serving[d]) || v->readers[d];
    return busy;
}
/* The guard's reservation, tagged before admission (see reserve_file_request). */
static void guard_gate(struct transaction_guard *g,bool on);
static void guard_lock(struct transaction_guard *g) {
    vfs_lock(g->v,0); vfs_tag_locked(g->v,g->op); vfs_site_locked(g->v,g->site);
    guard_gate(g,false); /* fx-23: never queue behind our own gate */
    vfs_reserve_locked(g->v,g->mask);
}
/* Namespace held. While a step waits, new readers of its letters wait too
 * (reader_admitted): in-flight readers drain and the step gets its turn. */
static void guard_gate(struct transaction_guard *g,bool on) {
    if (on && g->read_only) return;
    if (g->gate==on) return;
    g->gate=on;
    uintptr_t self=fs_task_token();
    for (unsigned d=0;d<26;d++) if (g->mask&(1u<<d)) {
        if (on && !g->v->publish_waiting[d]++) { g->v->gate_ticket[d]=g->v->next[d]; g->v->gate_token[d]=self; }
        if (!on) {
            g->v->publish_waiting[d]--;
            /* fx-safefirst: operations held back by this gate stop lending. */
            if (g->v->gate_token[d]==self) g->v->gate_token[d]=0;
            fs_depend_release(&g->v->gate_token[d]);
        }
    }
    if (!on) fs_event_wake(&g->v->volume_changed);
}
/* Namespace held, the drives free (guard_busy false): a reservation that
 * consumes no ticket, so releasing it advances no queue (fx-23). */
static void express_reserve_locked(struct vfs *v,uint32_t mask) {
    mask&=VFS_ALL_DRIVES; mask&=~v->active;
    if (!mask) return;
    if ((v->reserved|v->mutating)&mask) fs_panic("express reservation of a held drive");
    struct vfs_hold_info owner=holder_snapshot(&v->namespace_owner);
    v->reserved|=mask;
    for (unsigned d=0;d<26;d++) if (mask&(1u<<d)) {
        v->hold_token[d]=fs_task_token();
        v->holds[d]=owner; v->holds[d].started=fs_now_ms(); hold_clock_start(&v->holds[d]);
    }
    volume_mutexes(v,v->active,false); v->active|=mask;
    volume_mutexes(v,v->active,true);
    __atomic_store_n(&v->holder,first_drive(v->active),__ATOMIC_RELAXED);
}
static int transaction_guard_enter(void *arg) {
    struct transaction_guard *g=arg; struct vfs *v=g->v;
    vfs_lock(v,0);
    /* Never wait for a legacy writer while retaining cache reservations:
     * that writer may itself need one of our pinned sectors. */
    if (guard_busy(g)) { guard_gate(g,true); vfs_unlock(v); return -FS_EBUSY; }
    vfs_tag_locked(v,g->op); vfs_site_locked(v,g->site);
    /* fx-23: tickets queued after the gate wait for this step: take the
     * drive ahead of them (no ticket), else as before. */
    bool behind=false;
    for (unsigned d=0;d<26;d++) if ((g->mask&(1u<<d)) && v->next[d]!=v->serving[d]) behind=true;
    if (behind) { express_reserve_locked(v,g->mask); guard_gate(g,false); }
    else { guard_gate(g,false); vfs_reserve_locked(v,g->mask); } /* never queue behind our own gate */
    v->default_drive=g->default_drive;
    return 0;
}
/* In-flight cluster set: namespace only, excluding a legacy VFS_IO mutator
 * (which walks the set without namespace). No reservation, no tickets. */
static int transaction_guard_claim(void *arg) {
    struct transaction_guard *g=arg; struct vfs *v=g->v;
    vfs_lock(v,0);
    if (v->mutating&g->mask) { vfs_unlock(v); return -FS_EBUSY; }
    return 0;
}
static void transaction_guard_unclaim(void *arg) { vfs_unlock(((struct transaction_guard *)arg)->v); }
/* f1-89 Amendment 1 item 4: no reservation is held between steps, so the
 * turn can be given up around device waits; resume leaves namespace held. */
static void transaction_guard_suspend(void *arg) {
    struct transaction_guard *g=arg; struct vfs *v=g->v;
    vfs_lock(v,0); g->seen=turn_seen_save(v,g->drive); g->turn_saved=vfs_turn_suspend_locked(v,g->drive); vfs_unlock(v);
}
static void transaction_guard_resume(void *arg) {
    struct transaction_guard *g=arg; struct vfs *v=g->v;
    vfs_lock(v,0);
    /* fx-23: a step that must wait for the writer turn opens its gate first:
     * the turn's holder may be queued behind a gated ticket. */
    if (g->turn_saved && !turn_available(v,1u<<g->drive,false)) guard_gate(g,false);
    vfs_turn_resume_locked(v,g->drive,g->turn_saved);
    if (g->turn_saved) turn_seen_restore(v,g->drive,g->seen);
    g->turn_saved=0;
}
static int transaction_guard_try_resume(void *arg) {
    struct transaction_guard *g=arg; struct vfs *v=g->v;
    vfs_lock(v,0);
    if (vfs_turn_try_resume_locked(v,g->drive,g->turn_saved)) {
        if (g->turn_saved) turn_seen_restore(v,g->drive,g->seen);
        g->turn_saved=0; return 1;
    }
    vfs_unlock(v); return 0;
}
/* Wait, with no reservation and no writer turn, until a busy file condition
 * clears: its owner may be a suspended data transaction that needs the turn
 * back. The caller's admission set and turn are restored afterwards. */
static bool flag_busy(void *arg) { return *(const bool *)arg; }
struct node_busy { struct vfs *v; struct vfs_node *node; };
static bool node_busy(void *arg) {
    struct node_busy *b=arg;
    if (!b->node->refs) return false;
    if (b->node->pins) return true;
    for (unsigned i=0;i<VFS_DESCRIPTIONS;i++)
        if (b->v->descriptions[i].refs && b->v->descriptions[i].node==b->node && b->v->descriptions[i].io_active) return true;
    return false;
}
static __attribute__((noinline)) int wait_unturned(struct vfs *v,unsigned drive,bool (*busy)(void *),void *arg) {
    struct turn_seen seen=turn_seen_save(v,drive);
    uint32_t depth=vfs_turn_suspend_locked(v,drive);
    uint32_t active=v->active; unsigned default_drive=v->default_drive;
    struct vfs_hold_info owner=holder_snapshot(&v->namespace_owner);
    vfs_unlock(v); vfs_lock(v,0);
    int e=0;
    while (!e && busy(arg)) {
        /* fx-safefirst: the node is busy with in-flight I/O; lend to a reader. */
        uintptr_t reader=drive<26 ? reader_holder(v,drive,0) : 0;
        fs_depend(reader,reader ? &v->readers[drive] : 0,FS_DEPEND_DRIVE);
        e=fs_event_wait_request(&v->volume_changed,&v->lock,VFS_WAIT_VOLUME);
    }
    fs_depend(0,0,0);
    vfs_turn_resume_locked(v,drive,depth);
    if (depth) turn_seen_restore(v,drive,seen);
    vfs_unlock(v); vfs_lock(v,active);
    v->default_drive=default_drive; vfs_tag_locked(v,owner.op); vfs_site_locked(v,owner.site);
    return e;
}
static void transaction_guard_leave(void *arg) {
    struct transaction_guard *g=arg;
    /* Transfer the final validated namespace turn directly to the caller.
     * Dropping/reacquiring it here would make a just-resolved path stale. */
    if (!g->retired) vfs_unlock(g->v);
}
static void transaction_guard_retire(void *arg) {
    struct transaction_guard *g=arg;
    guard_lock(g); g->v->default_drive=g->default_drive;
    guard_gate(g,false);
    vfs_tag_locked(g->v,g->op); vfs_site_locked(g->v,g->site);
    g->retired=true;
}
/* fx-safefirst: what keeps a refused step out (guard_busy, same order):
 * a reservation or metadata holder, the ticket served before its gate,
 * else an in-flight open-file reader. The step lends that task its
 * priority while it sleeps (f1-98); before this it named nobody, so a
 * starved low-priority reader held every C: publication indefinitely. */
static void guard_depend(struct transaction_guard *g) {
    struct vfs *v=g->v; uintptr_t needed=0; const void *object=0;
    for (unsigned d=0;d<26 && !needed;d++) if (g->mask&(1u<<d)) {
        bool queued=v->publish_waiting[d] ? (int32_t)(v->gate_ticket[d]-v->serving[d])>0 : v->next[d]!=v->serving[d];
        if (((v->reserved|v->mutating)&(1u<<d)) || (!g->read_only && queued)) {
            needed=drive_holder(v,d); object=&v->hold_token[d];
        }
        if (!needed && !g->read_only && v->readers[d]) { needed=reader_holder(v,d,0); object=&v->readers[d]; }
    }
    fs_depend(needed,object,FS_DEPEND_DRIVE);
}
static int transaction_guard_wait(void *arg) {
    struct transaction_guard *g=arg; struct vfs *v=g->v;
    vfs_lock(v,0);
    int e=0;
    if (guard_busy(g)) {
        guard_depend(g);
        e=fs_event_wait_request(&v->volume_changed,&v->lock,VFS_WAIT_VOLUME);
        fs_depend(0,0,0);
    }
    vfs_unlock(v); return e;
}
int vfs_file_wait_locked(struct vfs *v,const bool *busy) {
    uint32_t mask=v->active; unsigned default_drive=v->default_drive;
    struct vfs_hold_info owner=holder_snapshot(&v->namespace_owner);
    int e=0;
    while (*busy && !e) {
        vfs_unlock(v); vfs_lock(v,0);
        while (*busy && !e) {
            /* fx-safefirst: lend to the in-flight read of that description. */
            uintptr_t reader=0; const void *object=0;
            for (unsigned d=0;d<26 && !reader;d++) { reader=reader_holder(v,d,busy); object=&v->readers[d]; }
            fs_depend(reader,reader ? object : 0,FS_DEPEND_DRIVE);
            e=fs_event_wait_request(&v->volume_changed,&v->lock,VFS_WAIT_VOLUME);
        }
        fs_depend(0,0,0);
        vfs_unlock(v); vfs_lock(v,mask);
    }
    v->default_drive=default_drive; vfs_tag_locked(v,owner.op); vfs_site_locked(v,owner.site);
    return e;
}
#define VFS_STEP_ATTEMPTS 64u
/* f1-93b: a guarded lookup that resumes in place returns EAGAIN to its walk
 * after this many warms of the same sector at the same position (evicted
 * again before it could be used). Every resumed walk is also bounded in
 * sections: a FAT directory has at most 65536 slots, and each section
 * settles at least one of them or warms a missing sector. */
#define VFS_STEP_ATTEMPTS_GUARDED 8u
#define VFS_STEP_SECTIONS 131072u
/* Pins protect the source volume, matching descriptions and their node for
 * the entire unlocked operation. The mutation sequence validates cold
 * planning against every other FAT publisher, including legacy callers. */
/* Read one volume sector into the cache with no reservation or turn held;
 * the caller's admission set is readmitted afterwards (as for the turn).
 * f1-93: sector UINT64_MAX reads nothing: a bounded guard section yields. */
static __attribute__((noinline)) int warm_sector(struct vfs *v,struct fat_volume *vol,unsigned drive,uint64_t sector) {
    uint32_t active=v->active; unsigned default_drive=v->default_drive;
    struct vfs_hold_info owner=holder_snapshot(&v->namespace_owner);
    struct vfs_lifetime pin; lifetime_begin(v,drive,&pin); /* no detach while the read runs */
    vfs_unlock(v);
    /* f1-93: the whole read-ahead run of the sector (FAT copy, cluster or
     * root directory), so one warm serves the rest of the walk.
     * f1-93b: a section that ended at its work bound offers its preemption
     * point here, with nothing held (the T23 b453bc92 holds were the guard
     * kept by a starved holder preempted inside its section). */
    int e=0;
    if (sector==UINT64_MAX) fs_service();
    else e=fat_warm(vol,sector);
    /* Readmitted with its own tag (a read-only step is admitted beside
     * open-file readers, f1-93). */
    vfs_lock(v,0); vfs_tag_locked(v,owner.op); vfs_site_locked(v,owner.site);
    vfs_reserve_locked(v,active);
    lifetime_end(v,&pin); fs_event_wake(&v->volume_changed);
    v->default_drive=default_drive; vfs_tag_locked(v,owner.op); vfs_site_locked(v,owner.site);
    if (!e && (!(v->active&(1u<<drive)) || v->volumes[drive]!=vol)) e=-FS_EIO;
    return e;
}
static bool transaction_read_only(enum fat_transaction_op op) {
    return op==FAT_TX_LOOKUP || op==FAT_TX_NEXT || op==FAT_TX_COMMIT;
}
static int transaction_once(struct vfs *,struct fat_volume *,struct fat_transaction_args,unsigned);
/* A deferred header has done no directory IO. A cold foreground lookup may
 * finish discovery under the same exclusive turn as the background worker;
 * it never reads an ordinary entry while the journal's presence is unknown. */
__attribute__((noinline)) static int layout_ready(struct vfs *v,struct fat_volume *vol,unsigned drive) {
    if (vol->layout_recovery) return -FS_EUCLEAN;
    if (!vol->layout_probe_pending && !vol->defrag_find) return 0;
    if (!(v->active&vfs_drive_mask(drive))) return -FS_EIO;
    uint32_t taken=0;int e=vfs_turn_take_locked(v,vfs_drive_mask(drive),&taken);
    if (!e) e=VFS_IO(v,fat_layout_probe(vol));
    vfs_turn_drop_locked(v,taken);return e;
}
/* fx-instacc round 5 (D2): restart pins (proc/posixpath.c). A REMOVE,
 * RENAME or RENAME_REPLACE of a pinned namespace slot is EBUSY for every
 * caller but the REGISTRY service; the slots of every allowed one are
 * recorded as touched since boot. Storage-only harnesses link no pins. */
extern int vfs_pin_fence(struct fat_volume *, const struct fat_transaction_args *) __attribute__((weak));
/* noinline: callers such as vfs_log_rotate keep the i686 4 KiB frame. */
__attribute__((noinline)) int vfs_fat_transaction_locked(struct vfs *v, struct fat_volume *vol, struct fat_transaction_args a) {
    if(vfs_update_blocked() && (a.op==FAT_TX_CREATE || a.op==FAT_TX_REMOVE || a.op==FAT_TX_RENAME || a.op==FAT_TX_RENAME_REPLACE))return -FS_EBUSY;
    if(vfs_pin_fence){int fenced=vfs_pin_fence(vol,&a);if(fenced)return fenced;}
    unsigned drive=26;
    for (unsigned d=0;d<26;d++) if (v->volumes[d]==vol) { drive=d; break; }
    if (drive==26 || !(v->active&(1u<<drive))) return -FS_EIO;
    int layout=layout_ready(v,vol,drive);if (layout) return layout;
    if (a.guarded && !vol->dev->logical && (a.op==FAT_TX_LOOKUP || a.op==FAT_TX_NEXT)) {
        /* Reader restart fallback (f1-89 Amendment 1 item 5): the short
         * guard excludes every publication step, and the lookup reads only
         * resident sectors. A miss is read with no reservation held.
         * f1-93b: so is a section's work bound, and the lookup resumes in
         * place when nothing was published meanwhile (no earlier component
         * can be stale); a publication still restarts the caller's walk. */
        uint64_t sequence=vol->mutation_sequence, last=UINT64_MAX;
        struct fat_dir_hint hint={0};
        uint32_t at=a.op==FAT_TX_NEXT ? *a.directory_cursor : 0, last_at=UINT32_MAX;
        for (unsigned stalls=0,sections=0;;) {
            if (++sections>VFS_STEP_SECTIONS) return -FS_EAGAIN;
            uint64_t miss; uint32_t pos=at;
            int e=VFS_IO(v,fat_dir_cached(vol,a.directory,a.op==FAT_TX_LOOKUP ? a.name : 0,&pos,a.entry,false,&hint,&miss));
            if (e!=-FS_EAGAIN || miss==UINT64_MAX) {
                if (a.op==FAT_TX_NEXT) *a.directory_cursor=pos;
                return e;
            }
            at=pos;
            if (miss==FAT_CACHE_YIELD) v->step_yields++;
            else if (miss==last && at==last_at) { if (++stalls==VFS_STEP_ATTEMPTS_GUARDED) return -FS_EAGAIN; }
            else v->warm_restarts++;
            last=miss; last_at=at;
            if ((e=warm_sector(v,vol,drive,miss==FAT_CACHE_YIELD ? UINT64_MAX : miss))) return e;
            if (vol->mutation_sequence!=sequence) return -FS_EAGAIN;
        }
    }
    /* LOG_WRITE publishes only DATA into owned reserved clusters: it never
     * stales another transaction, so the storage writer takes no turn.
     * f1-93: a logical mutation takes the turn like a physical one (its
     * device windows give the volume guard up). */
    /* A logical commit also repairs an interrupted mirror intent. It must
     * hold the writer turn, just like the supervisor's volume flush. */
    if ((transaction_read_only(a.op) && !vol->dev->logical) ||
        (a.op==FAT_TX_LOG_WRITE && !vol->dev->logical)) return transaction_once(v,vol,a,drive);
    /* Logical namespace scans exclude multi-sector provider publications.
     * Mutations from node-based callers (final close of an unlinked file
     * or a native write) also take the turn here. Their live node entries
     * are copied by the transaction after any wait. */
    uint32_t lazy=0;
    if (!vfs_turn_held_locked(v,1u<<drive)) {
        int e=vfs_turn_take_locked(v,1u<<drive,&lazy); if (e) return e;
        if (!(v->active&(1u<<drive)) || v->volumes[drive]!=vol) { vfs_turn_drop_locked(v,lazy); return -FS_EIO; }
    }
    int e=transaction_once(v,vol,a,drive);
    vfs_turn_drop_locked(v,lazy);
    return e;
}
/* fx-fatalias: acquire before a logical scan, without retaining a volume
 * reservation while waiting. The turn survives every provider window,
 * excluding the entire multi-sector publication, including a writer that
 * starts while the scan is in flight. A nested writer already owns it. */
static int logical_read_turn(struct vfs *v,struct fat_volume *vol,unsigned drive,uint32_t *taken) {
    *taken=0;
    if (vfs_turn_held_locked(v,1u<<drive)) return 0;
    int e=vfs_turn_take_locked(v,1u<<drive,taken);
    if (!e && (!(v->active&(1u<<drive)) || v->volumes[drive]!=vol)) e=-FS_EIO;
    if (e) { vfs_turn_drop_locked(v,*taken); *taken=0; }
    return e;
}
/* f1-93: a logical provider (no block cache, no reserved publication) runs
 * the FAT operation directly on the source volume, but never holds its
 * volume guard across a provider call: the turn holder's calls are FREE
 * windows. Lookup/next also hold the turn for their complete scan: sequence
 * validation alone cannot reject a scan begun between two planned writes. */
static __attribute__((noinline)) int logical_once(struct vfs *v,struct fat_volume *vol,const struct fat_transaction_args *pa) {
    struct fat_transaction_args a=*pa;
    enum vfs_window m=VFS_WINDOW_FREE; /* every logical transaction owns the turn */
    switch (a.op) {
    case FAT_TX_LOOKUP: return VFS_IO_MODE(v,m,fat_lookup(vol,a.directory,a.name,a.entry));
    case FAT_TX_CREATE: return VFS_IO_MODE(v,m,fat_create_hint(vol,a.directory,a.name,a.attr,a.alias_hint,a.entry));
    case FAT_TX_WRITE: return VFS_IO_MODE(v,m,fat_write_cursor(vol,a.entry,a.cursor,a.position,a.data,a.size,a.done));
    case FAT_TX_LOG_WRITE: return VFS_IO_MODE(v,m,fat_write_reserved_cursor(vol,a.entry,a.cursor,a.capacity,a.position,a.data,a.size,a.done));
    case FAT_TX_COMMIT: return VFS_IO_MODE(v,m,fat_commit(vol));
    case FAT_TX_REMOVE: return VFS_IO_MODE(v,m,fat_remove(vol,a.entry,a.flag));
    case FAT_TX_RENAME: return VFS_IO_MODE(v,m,fat_rename(vol,a.entry,a.directory,a.name));
    case FAT_TX_PUBLISH: return VFS_IO_MODE(v,m,fat_publish_reserved(vol,a.entry,a.flag));
    case FAT_TX_EXTEND: return VFS_IO_MODE(v,m,fat_extend(vol,a.entry,a.capacity));
    case FAT_TX_RENAME_REPLACE: return VFS_IO_MODE(v,m,fat_rename_replace(vol,a.entry,a.replacement,a.directory,a.name,a.flag));
    case FAT_TX_TRUNCATE: return VFS_IO_MODE(v,m,a.flag ? fat_recreate(vol,a.entry,a.attr) : fat_truncate(vol,a.entry,a.position));
    case FAT_TX_RESERVE: return VFS_IO_MODE(v,m,a.flag ? fat_reserve_accepted(vol,a.entry,a.capacity) : fat_reserve(vol,a.entry,a.capacity));
    case FAT_TX_NEXT: {
        uint32_t start=*a.directory_cursor;
        int e=VFS_IO_MODE(v,m,fat_next(vol,a.directory,a.directory_cursor,a.entry));
        if (e==-FS_EAGAIN) *a.directory_cursor=start;
        return e;
    }
    case FAT_TX_SET_METADATA: return VFS_IO_MODE(v,m,fat_set_metadata(vol,a.entry,a.attr,a.times));
    case FAT_TX_SET_LABEL: return VFS_IO_MODE(v,m,fat_set_label(vol,a.name));
    }
    return -FS_EINVAL;
}
static int transaction_once(struct vfs *v,struct fat_volume *vol,struct fat_transaction_args a,unsigned drive) {
    if (vol->dev->logical) return logical_once(v,vol,&a);
    struct transaction_guard g={.v=v,.mask=v->active,.drive=drive,.default_drive=v->default_drive,
        .read_only=transaction_read_only(a.op)};
    memcpy(g.op,v->holds[drive].op,sizeof(g.op)); memcpy(g.site,v->holds[drive].site,sizeof(g.site));
    struct vfs_node *node=0;
    struct vfs_file_identity *identity=0,*replacement_id=0;
    uint64_t planned=vol->mutation_sequence;
    bool writer=a.entry && a.op!=FAT_TX_CREATE && a.op!=FAT_TX_LOOKUP && a.op!=FAT_TX_NEXT && a.op!=FAT_TX_COMMIT;
    bool waited=false;
retry:
    node=0; identity=0; replacement_id=0;
    if (writer) {
        int e=vfs_identity_get(v,vol,a.entry,&identity); if (e) return e;
        if (a.replacement) e=vfs_identity_get(v,vol,a.replacement,&replacement_id);
        /* Claim both only when both are available. No AB/BA ownership is
         * retained across a wait on the other rename identity. The owner
         * may be a suspended data transaction: wait without the turn. */
        while (!e && (identity->writer || (replacement_id && replacement_id->writer))) {
            e=wait_unturned(v,drive,flag_busy,identity->writer ? &identity->writer : &replacement_id->writer);
            waited=true;
        }
        if (!e && (!vfs_identity_live(v,identity) || (replacement_id && !vfs_identity_live(v,replacement_id)))) e=-FS_EIO;
        /* f1-89 Amendment 1 item 2: a borrowed entry that still names a slot
         * after its file was unlinked must never rewrite (resurrect) it. */
        if (!e && ((!identity->linked && a.entry->index!=UINT32_MAX) ||
                   (replacement_id && !replacement_id->linked && a.replacement->index!=UINT32_MAX))) e=-FS_ENOENT;
        /* Only a caller's copy from a path walk can go stale by waiting. */
        if (!e && waited && a.borrowed && vol->mutation_sequence!=planned) e=-FS_EAGAIN;
        if (e) { vfs_identity_put(v,replacement_id); vfs_identity_put(v,identity); return e; }
        identity->writer=true;
        if (replacement_id) replacement_id->writer=true;
    }
    for (unsigned i=0;i<VFS_NODES;i++) if (v->nodes[i].refs &&
        (a.entry==&v->nodes[i].entry || (identity && v->nodes[i].identity==identity))) { node=&v->nodes[i]; break; }
    if (node) {
        /* In use by another transaction (possibly suspended) or a reader:
         * wait without the turn, then claim everything again. */
        struct node_busy busy={v,node};
        if (node_busy(&busy)) {
            if (replacement_id) { replacement_id->writer=false; vfs_identity_put(v,replacement_id); }
            if (identity) { identity->writer=false; vfs_identity_put(v,identity); }
            fs_event_wake(&v->volume_changed);
            int e=wait_unturned(v,drive,node_busy,&busy); waited=true;
            if (e) return e;
            goto retry;
        }
    }
    bool pinned[VFS_DESCRIPTIONS]={0};
    if (node) {
        node->pins++; v->transaction_pins++;
        for (unsigned i=0;i<VFS_DESCRIPTIONS;i++) if (v->descriptions[i].refs && v->descriptions[i].node==node) {
            pinned[i]=true; v->descriptions[i].refs++; v->descriptions[i].io_active=true;
        }
    }
    struct vfs_lifetime pin; lifetime_begin(v,drive,&pin);
    a.sequence=vol->mutation_sequence;
    vfs_unlock(v);
    const struct fat_transaction_guard callbacks={&g,transaction_guard_enter,transaction_guard_leave,transaction_guard_wait,
        transaction_guard_retire,transaction_guard_claim,transaction_guard_unclaim,
        transaction_guard_suspend,transaction_guard_resume,transaction_guard_try_resume};
    int e=fat_transaction_run(vol,&a,&callbacks);
    if (!g.retired) guard_lock(&g);
    guard_gate(&g,false);
    v->default_drive=g.default_drive;
    vfs_tag_locked(v,g.op); vfs_site_locked(v,g.site);
    lifetime_end(v,&pin);
    if (replacement_id) { replacement_id->writer=false; vfs_identity_put(v,replacement_id); }
    if (identity) { identity->writer=false; vfs_identity_put(v,identity); }
    if (node) { node->pins--; v->transaction_pins--; }
    for (unsigned i=0;i<VFS_DESCRIPTIONS;i++) if (pinned[i]) {
        v->descriptions[i].io_active=false;
        int close_error=release_description(v,&v->descriptions[i]);
        if (!e) e=close_error;
    }
    fs_event_wake(&v->volume_changed);
    return e;
}
/* f1-93: directory steps and chain walks that never hold a volume across
 * a cold device read (vfs.h). A physical step reads resident sectors only
 * under the guard; the first miss is read with nothing held (warm_sector)
 * and the step restarts from the same cursor, so a completed step saw one
 * consistent state. A logical step retains the turn across device windows.
 * Physical restarts warm a whole read-ahead run, and an exhausted bound
 * falls back to the guarded cold read (counted; zero in every host gate). */
static unsigned volume_drive(struct vfs *v,struct fat_volume *vol) {
    for (unsigned d=0;d<26;d++) if (v->volumes[d]==vol) return d;
    return 26;
}
static int dir_step_cold(struct fat_volume *vol,uint32_t dir,const char *name,uint32_t *cursor,struct fat_entry *e,bool labels) {
    return name ? fat_lookup(vol,dir,name,e) : labels ? fat_next_dos(vol,dir,cursor,e) : fat_next(vol,dir,cursor,e);
}
__attribute__((noinline)) int vfs_dir_walk_locked(struct vfs *v,struct fat_volume *vol,uint32_t dir,const char *name,
                                                  uint32_t *cursor,struct fat_entry *e,bool labels,struct fat_dir_hint *hint) {
    unsigned drive=volume_drive(v,vol);
    if (drive==26 || !(v->active&(1u<<drive))) return -FS_EIO;
    uint32_t scratch=0; if (!cursor) cursor=&scratch;
    if (vol->dev->logical) {
        uint32_t taken; int r=logical_read_turn(v,vol,drive,&taken); if (r) return r;
        uint32_t pos=*cursor;
        r=VFS_IO_MODE(v,VFS_WINDOW_FREE,dir_step_cold(vol,dir,name,&pos,e,labels));
        if (!name && r!=-FS_EAGAIN) *cursor=pos;
        vfs_turn_drop_locked(v,taken);
        return r;
    }
    struct fat_dir_hint local={0}; if (!hint) hint=&local;
    /* start: the step's first slot (a lookup's is 0); at: where the next
     * section resumes (the first entry not yet settled). */
    uint32_t start=name ? 0 : *cursor, at=start, last_at=UINT32_MAX;
    uint64_t sequence=vol->mutation_sequence, last=UINT64_MAX;
    unsigned sections=0;
    for (unsigned attempt=0;;attempt++) {
        int r;
        if (++sections>VFS_STEP_SECTIONS) attempt=VFS_STEP_ATTEMPTS;
        if (attempt>=VFS_STEP_ATTEMPTS) {
            /* Bounded: only restarts after a publication and warms that made
             * no progress count; then the old guarded cold step (counted). */
            v->cold_fallbacks++;
            uint32_t pos=start;
            r=VFS_IO(v,dir_step_cold(vol,dir,name,&pos,e,labels));
            if (!name) *cursor=pos;
            return r;
        }
        uint64_t miss; uint32_t pos=at;
        r=VFS_IO(v,fat_dir_cached(vol,dir,name,&pos,e,labels,hint,&miss));
        if (r!=-FS_EAGAIN || miss==UINT64_MAX) { if (!name) *cursor=pos; return r; }
        at=pos;
        if (miss==FAT_CACHE_YIELD) { v->step_yields++; attempt--; }
        else if (miss!=last || at!=last_at) { v->warm_restarts++; attempt--; } /* progress */
        last=miss; last_at=at;
        if ((r=warm_sector(v,vol,drive,miss==FAT_CACHE_YIELD ? UINT64_MAX : miss))) return r;
        if (vol->mutation_sequence!=sequence) {
            /* A publication while the guard was given up: the settled
             * entries may have changed, restart the step (counted). */
            sequence=vol->mutation_sequence; at=start; hint->valid=false; last=UINT64_MAX;
            v->step_restarts++; attempt++;
        }
    }
}
__attribute__((noinline)) int vfs_dir_step_locked(struct vfs *v,struct fat_volume *vol,uint32_t dir,const char *name,
                                                  uint32_t *cursor,struct fat_entry *e,bool labels) {
    return vfs_dir_walk_locked(v,vol,dir,name,cursor,e,labels,0);
}
__attribute__((noinline)) int vfs_chain_clusters_locked(struct vfs *v,struct fat_volume *vol,uint32_t first,uint32_t *clusters) {
    unsigned drive=volume_drive(v,vol);
    if (drive==26 || !(v->active&(1u<<drive))) return -FS_EIO;
    uint32_t taken=0;
    if (vol->dev->logical) { int r=logical_read_turn(v,vol,drive,&taken); if (r) return r; }
    struct fat_chain_walk w={first,first,0};
    uint64_t sequence=vol->mutation_sequence;
    for (unsigned attempt=0;;attempt++) {
        bool logical=vol->dev->logical, fallback=attempt>=4*VFS_STEP_ATTEMPTS;
        enum vfs_window m=logical ? VFS_WINDOW_FREE : VFS_WINDOW_NONE;
        uint64_t miss; int r;
        if (fallback) v->cold_fallbacks++;
        r=VFS_IO_MODE(v,m,fat_chain_clusters(vol,&w,!logical && !fallback,&miss));
        if (r!=-FS_EAGAIN) { if (!r) *clusters=w.count; vfs_turn_drop_locked(v,taken); return r; }
        /* A miss is warmed, a full section yields; either releases the
         * guard. A walk that saw a publication restarts from first. */
        if (miss==FAT_CACHE_YIELD) miss=UINT64_MAX; /* never from a chain walk; a yield if it were */
        if (!logical && miss!=UINT64_MAX) v->warm_restarts++;
        if ((r=warm_sector(v,vol,drive,logical ? UINT64_MAX : miss))) { vfs_turn_drop_locked(v,taken); return r; }
        if (vol->mutation_sequence!=sequence) { w=(struct fat_chain_walk){first,first,0}; sequence=vol->mutation_sequence; }
    }
}
uint64_t vfs_change_generation(struct vfs *v,struct fat_volume *vol,uint32_t parent,uint32_t index) {
    fs_lock_take(&v->identity_lock);
    uint64_t g=change_generation(v,vol,parent,index);
    fs_lock_drop(&v->identity_lock); return g;
}
/* fx-dllcache2: a directory's change generation, from the same f3-51c
 * records: the largest change sequence of any location in it (a create
 * records its new slot, a write/truncate/unlink its slot, a rename both
 * slots) or the floor. It never decreases (an evicted record raises the
 * floor to at least its sequence; volume expiry and raw changes raise the
 * floor) and grows with every change in the directory, so equal values
 * mean no entry was created, renamed in or out, removed or written there.
 * The FAT32 root is spelled 0 or its cluster; both are the same directory. */
static bool same_directory(const struct fat_volume *vol, uint32_t a, uint32_t b) {
    uint32_t r=vol->type==32 ? vol->root : 0;
    return (a==r ? 0 : a)==(b==r ? 0 : b);
}
uint64_t vfs_directory_generation(struct vfs *v, struct fat_volume *vol, uint32_t directory) {
    fs_lock_take(&v->identity_lock);
    uint64_t mount=identity_generation(v,vol), g=v->change_floor;
    for (unsigned i=0;i<VFS_CHANGES;i++) {
        const struct vfs_change *c=&v->changes[i];
        if (c->sequence>g && c->volume==vol && c->mount==mount && same_directory(vol,c->parent,directory)) g=c->sequence;
    }
    for (unsigned i=0;i<VFS_VERSION_PINS;i++) {
        const struct vfs_version_watch *w=&v->version_watches[i];
        if (w->refs && w->sequence>g && w->volume==vol && w->mount==mount && same_directory(vol,w->parent,directory)) g=w->sequence;
    }
    fs_lock_drop(&v->identity_lock); return g;
}
static uint32_t root(struct fat_volume *v) { return v->type==32 ? v->root : 0; }
/* f1-89: lookups run unguarded and report EAGAIN when any publication
 * overlapped them. Every earlier component may then be stale (a directory
 * can be removed and its cluster reused), so the whole path restarts from
 * the root. The final attempt runs each lookup under the short guard: the
 * earlier attempts warmed the cache and no publication can intervene. */
#define RESOLVE_UNGUARDED 2u
/* Guarded attempts restart after warming one missing sector each; a path
 * reaches only a few dozen sectors, so this bound is never the limit. */
#define RESOLVE_GUARDED 64u
static int resolve_uncached(struct vfs_table *t, const char *path, struct resolved *r, bool guarded) {
    char full[FS_PATH_BYTES]; int e=normalize(t,path,&r->drive,full); if (e) return e;
    struct fat_volume *v=t->vfs->volumes[r->drive]; r->parent=root(v); const char *s=full+1;
    e=layout_ready(t->vfs,v,r->drive);if (e) return e;
    r->dep_parent=0; r->dep_index=UINT32_MAX;
    if (!*s) { r->name[0]=0; return 0; }
    while (*s) {
        unsigned n=0; while (*s && *s!='/') { if (n>=sizeof(r->name)-1) return -FS_ENAMETOOLONG; r->name[n++]=*s++; } r->name[n]=0;
        if (!*s) return 0;
        struct fat_entry ent; if ((e=vfs_fat_transaction_locked(t->vfs,v,(struct fat_transaction_args){.op=FAT_TX_LOOKUP,.directory=r->parent,.name=r->name,.entry=&ent,.guarded=guarded,
            .depend=true,.depend_parent=r->dep_parent,.depend_index=r->dep_index}))) return e;
        if (!(ent.attr&FAT_ATTR_DIR)) return -FS_ENOTDIR;
        r->parent=ent.first; r->dep_parent=ent.parent; r->dep_index=ent.index; s++;
    }
    return -FS_EINVAL;
}
static int resolve_once(struct vfs_table *t, const char *path, struct resolved *r, bool guarded)
{
    char full[FS_PATH_BYTES]; unsigned drive;
    int e=normalize(t,path,&drive,full); if (e) return e;
    struct vfs_lookup_cache *c=lookup_cache(t->vfs);
    if (c) {
        struct vfs_cached_path **link=&c->paths;
        while (*link) {
            struct vfs_cached_path *p=*link;
            if (p->resolved.drive==drive && cached_volume(t->vfs,drive,p->volume,p->sequence,p->generation,p->media,p->epoch) && path_equal(p->path,full)) {
                *r=p->resolved;
                /* The parent is case-insensitive; a rename/create leaf is
                 * the caller's spelling, even after a warmed lookup of the
                 * same path (README.TXT -> Readme.txt). */
                const char *leaf=full+1;
                for (const char *s=leaf;*s;s++) if (*s=='/') leaf=s+1;
                size_t length=strlen(leaf);
                if (length>=sizeof(r->name)) return -FS_ENAMETOOLONG;
                memcpy(r->name,leaf,length+1);
                *link=p->next; p->next=c->paths; c->paths=p;
                t->vfs->path_cache_hits++; return 0;
            }
            link=&p->next;
        }
    }
    /* resolve may yield; never retain a cache-row pointer across this call. */
    struct fat_volume *volume=t->vfs->volumes[drive];
    uint64_t sequence=volume->mutation_sequence, epoch=t->vfs->lookup_epoch;
    uint32_t generation=t->vfs->generation[drive], media=volume->dev->media_generation;
    e=resolve_uncached(t,path,r,guarded); if (e || !c) return e;
    if (!cached_volume(t->vfs,drive,volume,sequence,generation,media,epoch)) return -FS_EAGAIN;
    static const unsigned limits[]={32,16,64};
    struct vfs_cached_path *p=0;
    if (c->paths_used<limits[lookup_role()]) {
        p=fs_alloc(sizeof(*p)); if (p) c->paths_used++;
    } else {
        struct vfs_cached_path **last=&c->paths;
        while (*last && (*last)->next) last=&(*last)->next;
        p=*last; if (p) *last=0;
    }
    if (p) {
        p->volume=volume; p->sequence=sequence; p->epoch=epoch;
        p->generation=generation; p->media=media;
        memcpy(p->path,full,strlen(full)+1); p->resolved=*r; p->next=c->paths; c->paths=p;
    }
    return 0;
}
static int lookup_once(struct vfs_table *t, const char *path, struct resolved *r, struct fat_entry *ent, bool guarded) {
    int e=resolve_once(t,path,r,guarded); if (e) return e;
    struct fat_volume *v=t->vfs->volumes[r->drive];
    if (!r->name[0]) { memset(ent,0,sizeof(*ent)); ent->first=root(v); ent->attr=FAT_ATTR_DIR; ent->index=UINT32_MAX; ent->name[0]='/'; return 0; }
    struct vfs_lookup_cache *c=lookup_cache(t->vfs);
    if (c) {
        struct vfs_cached_name **link=&c->names;
        while (*link) {
            struct vfs_cached_name *p=*link;
            if (p->parent==r->parent && cached_volume(t->vfs,r->drive,p->volume,p->sequence,p->generation,p->media,p->epoch) && path_equal(p->name,r->name)) {
                *ent=p->entry; *link=p->next; p->next=c->names; c->names=p;
                t->vfs->name_cache_hits++; return 0;
            }
            link=&p->next;
        }
    }
    uint64_t sequence=v->mutation_sequence, epoch=t->vfs->lookup_epoch;
    uint32_t generation=t->vfs->generation[r->drive], media=v->dev->media_generation;
    e=vfs_fat_transaction_locked(t->vfs,v,(struct fat_transaction_args){.op=FAT_TX_LOOKUP,.directory=r->parent,.name=r->name,.entry=ent,.guarded=guarded,
        .depend=true,.depend_parent=r->dep_parent,.depend_index=r->dep_index});
    if (e || !c) return e;
    if (!cached_volume(t->vfs,r->drive,v,sequence,generation,media,epoch)) return -FS_EAGAIN;
    static const unsigned limits[]={677,337,2729};
    size_t name_bytes=strlen(r->name)+1;
    char *query=fs_alloc(name_bytes);if (!query) return 0;
    memcpy(query,r->name,name_bytes);
    struct vfs_cached_name *p=0;
    if (c->names_used<limits[lookup_role()]) { p=fs_alloc(sizeof(*p)); if (p) c->names_used++; }
    else {
        struct vfs_cached_name **last=&c->names;
        while (*last && (*last)->next) last=&(*last)->next;
        p=*last; if (p) { *last=0;fs_free(p->name); }
    }
    if (p) {
        p->name=query;
        p->volume=v; p->sequence=sequence; p->epoch=epoch; p->generation=generation;
        p->media=media; p->parent=r->parent;
        p->entry=*ent; p->next=c->names; c->names=p;
    } else fs_free(query);
    return 0;
}
static void resolve_restart(struct vfs *v,unsigned attempt) {
    v->lookup_restarts++; if (attempt>=RESOLVE_UNGUARDED) v->lookup_guarded++;
}
static __attribute__((noinline)) int resolve(struct vfs_table *t, const char *path, struct resolved *r) {
    int e=-FS_EAGAIN;
    for (unsigned i=0;i<RESOLVE_UNGUARDED+RESOLVE_GUARDED && e==-FS_EAGAIN;i++) {
        if (i) resolve_restart(t->vfs,i);
        e=resolve_once(t,path,r,i>=RESOLVE_UNGUARDED);
    }
    return e;
}
static __attribute__((noinline)) int lookup(struct vfs_table *t, const char *path, struct resolved *r, struct fat_entry *ent) {
    int e=-FS_EAGAIN;
    for (unsigned i=0;i<RESOLVE_UNGUARDED+RESOLVE_GUARDED && e==-FS_EAGAIN;i++) {
        if (i) resolve_restart(t->vfs,i);
        e=lookup_once(t,path,r,ent,i>=RESOLVE_UNGUARDED);
    }
    return e;
}
static struct vfs_node *node_find(struct vfs *v, struct fat_volume *vol, const struct fat_entry *ent) {
    for (unsigned i=0;i<VFS_NODES;i++) if (v->nodes[i].refs && v->nodes[i].volume==vol && v->nodes[i].generation==v->generation[v->nodes[i].drive] && v->nodes[i].entry.parent==ent->parent && v->nodes[i].entry.index==ent->index) return &v->nodes[i];
    return 0;
}
static int table_range_check(struct vfs_table *,struct vfs_node *,struct vfs_description *,uint64_t,uint64_t,bool);
static int handle_free(struct vfs_table *t) { for (unsigned i=0;i<VFS_HANDLES;i++) if (!t->handles[i]) return (int)i; return -FS_EMFILE; }
static uintptr_t update_owner;
int vfs_update_begin(void)
{
    uintptr_t empty=0;
    return __atomic_compare_exchange_n(&update_owner,&empty,fs_task_token(),false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE) ? 0 : -FS_EBUSY;
}
void vfs_update_end(void)
{
    uintptr_t owner=fs_task_token();
    (void)__atomic_compare_exchange_n(&update_owner,&owner,0,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
}
int vfs_update_barrier(struct vfs_table *t,unsigned drive)
{
    /* Drain a namespace writer that entered before the fence. New namespace
     * publications recheck the fence after waits; no lock spans the apply. */
    vfs_lock(t->vfs,0);uint32_t turn=0;
    int e=vfs_turn_take_locked(t->vfs,vfs_drive_mask(drive),&turn);
    vfs_turn_drop_locked(t->vfs,turn);vfs_unlock(t->vfs);return e;
}
bool vfs_update_blocked(void)
{
    uintptr_t owner=__atomic_load_n(&update_owner,__ATOMIC_ACQUIRE);
    return owner && owner!=fs_task_token();
}
int vfs_update_in_use(struct vfs_table *t,const char *path,char name[32])
{
    int e=path_lock(t,path,0,0); if(e) return e;
    struct resolved r; struct fat_entry ent;
    e=lookup(t,path,&r,&ent); name[0]=0;
    if(!e) {
        struct fat_volume *vol=t->vfs->volumes[r.drive];
        bool busy=node_find(t->vfs,vol,&ent)!=0;
        if(px_legacy_busy && px_legacy_busy(t->vfs,vol,&ent)) busy=true;
        if(px_legacy_image && px_legacy_image(t->vfs,vol,&ent)) busy=true; /* fx-hlacc3 */
        if(busy) {
            if(px_update_holder) px_update_holder(t->vfs,vol,&ent,name);
            if(!name[0]) __builtin_memcpy(name,"System service or DOS program",30);
            e=-FS_EBUSY;
        }
    }
    vfs_unlock(t->vfs);
    return e==-FS_ENOENT ? 0 : e;
}
static int open_claim_path(struct vfs_table *t, const char *path, unsigned flags, enum vfs_share deny, uint8_t attr, unsigned mode, unsigned *status, bool lfn, unsigned hint, bool access_date) {
    if (vfs_update_blocked()) return -FS_EBUSY;
    if (!(flags&3) || flags&~63u || deny>VFS_DENY_ALL || (flags&VFS_TRUNCATE && !(flags&VFS_WRITE)) || (flags&VFS_EXCLUSIVE && !(flags&VFS_CREATE))) return -FS_EINVAL;
    if (mode>4 && mode!=255) return -FS_EINVAL;
    int handled=0,net=vn_open(t,path,flags,(unsigned)deny,mode,status,&handled); if(handled) return net;
    int ro=ro_target(t,path); if (ro<0) return ro;
    if (ro) return ro_open(t,path,flags,(unsigned)deny,mode,status,attr);
    struct vfs *v=t->vfs; uint32_t turn=0;
    int admission=(flags&(VFS_CREATE|VFS_TRUNCATE)) || access_date ? path_lock_writer(t,path,0,0,&turn) : path_lock_op(t,path,0,0,"open");
    if (admission) return admission; vfs_tag_locked(t->vfs,flags&VFS_TRUNCATE ? "truncate" : flags&VFS_CREATE ? "create" : "open");
    struct resolved r; struct fat_entry ent; int e; bool create;
    /* sec-k03: the subject's resolver authorizes the object (READ, WRITE for
     * write/truncate) or ADD on the actual parent before any side effect. */
    struct vfs_policy_target grant;
    for (unsigned attempt=0;;attempt++) {
        /* Authorized before the legacy lookup reads anything on its behalf. */
        e=table_authorize(t,path,flags&VFS_CREATE ? VFS_POLICY_MISSING : 0,
            POLICY_READ|(flags&(VFS_WRITE|VFS_TRUNCATE) ? POLICY_WRITE : 0),&grant);
        create=false;
        if (!e) {
            e=lookup(t,path,&r,&ent);
            create=e==-FS_ENOENT && (flags&VFS_CREATE);
            /* A missing ancestor is distinguished by resolving again before create. */
            if (create) e=resolve(t,path,&r);
        }
        if (!e && (create ? grant.exists : 0)) e=-FS_EAGAIN;
        if (!e && !target_matches(t,&grant,v->volumes[r.drive],create ? 0 : &ent,r.parent)) e=-FS_EAGAIN;
        /* Kernel tables keep the legacy result unchanged (no retry). */
        if (e!=-FS_EAGAIN || !t->subject) break;
        if (attempt+1==TABLE_ATTEMPTS) { e=-FS_EBUSY; break; }
    }
    if (!e && vfs_update_blocked()) e=-FS_EBUSY;
    if (e) goto out;
    if (flags&VFS_FAIL_EXISTING) { e=-FS_EEXIST; goto out; }
    if (!create && (flags&(VFS_CREATE|VFS_EXCLUSIVE))==(VFS_CREATE|VFS_EXCLUSIVE)) { e=-FS_EEXIST; goto out; }
    struct fat_volume *vol=v->volumes[r.drive];
    if (!create && (ent.attr&FAT_ATTR_DIR)) { e=-FS_EISDIR; goto out; }
    if ((flags&VFS_WRITE) && (vol->readonly || (!create && (ent.attr&FAT_ATTR_RO)))) { e=vol->readonly ? -FS_EROFS : -FS_EACCES; goto out; }
    if (mode==0) deny=!create && (ent.attr&FAT_ATTR_RO) && (flags&3)==VFS_READ ? VFS_DENY_WRITE : VFS_DENY_ALL;
    if (!create && px_legacy_share && (e=px_legacy_share(v,vol,&ent,flags&3,(unsigned)deny,mode,t->owner))) goto out;
    int h=handle_free(t); if (h<0) { e=h; goto out; }
    struct vfs_description *d=0; for (unsigned i=0;i<VFS_DESCRIPTIONS;i++) if (!v->descriptions[i].refs) { d=&v->descriptions[i]; break; }
    if (!d) { e=-FS_EMFILE; goto out; }
    struct vfs_node *node=create ? 0 : node_find(v,vol,&ent);
    if (node) {
        if (!vfs_identity_live(v,node->identity)) { e=-FS_EIO; goto out; }
        for (unsigned i=0;i<VFS_DESCRIPTIONS;i++) {
            struct vfs_description *other=&v->descriptions[i];
            if (other->refs && other->node==node) {
                unsigned old_mode=other->dos_mode==255 ? other->deny==3 ? 1 : other->deny==2 ? 2 : other->deny==1 ? 3 : 4 : other->dos_mode;
                unsigned new_mode=mode==255 ? deny==3 ? 1 : deny==2 ? 2 : deny==1 ? 3 : 4 : mode;
                e=vfs_dos_share(old_mode,other->access,other->owner,new_mode,flags&3,other->owner_type==t->owner_type ? t->owner : ~other->owner,(ent.attr&FAT_ATTR_RO)!=0);
                if (mode==255 && other->dos_mode==255)
                    e=((other->deny&(flags&3)) || ((unsigned)deny&other->access)) ? -FS_EACCES : 0;
                if (e) goto out;
            }
        }
    } else {
        for (unsigned i=0;i<VFS_NODES;i++) if (!v->nodes[i].refs) { node=&v->nodes[i]; break; }
        if (!node) { e=-FS_EMFILE; goto out; }
        /* Unguarded create phases expose this slot: match no real entry. */
        node->entry.parent=node->entry.index=UINT32_MAX;
    }
    if (create && (attr&FAT_ATTR_DIR)) { e=-FS_EISDIR; goto out; }
    /* fx-q3stab: the open owns the description's one reference until it has
     * completed; the handle is published only then. Before, the handle went
     * into the table here, across the create/truncate transactions that drop
     * namespace, and the undo below cleared the slot outright whatever other
     * reference existed (a teardown's close, another task's transaction pin):
     * that holder's later release took refs from 0 to UINT_MAX with node NULL,
     * the state of the slot the storage writer's identity_change dereferenced
     * on trial d44cde08. */
    node->refs++;
    if (node->refs==1) { node->volume=vol; node->drive=r.drive; node->generation=v->generation[r.drive]; }
    d->access=flags&3; d->deny=(unsigned)deny; d->dos_mode=mode; d->owner=t->owner; d->owner_type=t->owner_type;
    d->granted=grant.granted; /* sec-k03 */
    description_publish(v,d,node);
    if (create) {
        if ((e=vfs_fat_transaction_locked(v,vol,(struct fat_transaction_args){.op=FAT_TX_CREATE,.directory=r.parent,.name=r.name,.attr=attr,.alias_hint=hint,.entry=&node->entry}))) goto undo;
        ent=node->entry;
    }
    if (node->refs==1) { node->volume=vol; node->drive=r.drive; node->generation=v->generation[r.drive]; node->entry=ent; node->log_capacity=0; }
    if (!node->identity && (e=vfs_identity_get(v,vol,&node->entry,&node->identity))) goto undo;
    if (!create && (flags&VFS_TRUNCATE)) {
        struct fat_entry before=node->entry;
        e=table_range_check(t,node,d,0,before.size,true); if (e) goto undo;
        e=vfs_fat_transaction_locked(v,vol,(struct fat_transaction_args){.op=FAT_TX_TRUNCATE,.entry=&node->entry,.flag=lfn,.attr=attr});
        if (px_legacy_changed) px_legacy_changed(v,vol,&before,&node->entry,false);
        if (e) goto undo;
    }
    if (access_date && !vol->readonly) {
        struct fat_times times=node->entry.times; uint16_t date,time; uint8_t tenths;
        fs_timestamp(&date,&time,&tenths);
        if (date!=times.access_date) {
            times.access_date=date;
            e=vfs_fat_transaction_locked(v,vol,(struct fat_transaction_args){.op=FAT_TX_SET_METADATA,
                .entry=&node->entry,.attr=node->entry.attr,.times=&times});
            if (e) goto undo;
        }
    }
    /* fx-dosclose: a created or truncated file is this opener's change. */
    if (create || (flags&VFS_TRUNCATE)) vfs_description_changed_locked(v,d,vol);
    d->position=0; d->cursor=(struct fat_cursor){0};
    /* The table is one operation at a time; still, publish into the lowest
     * free handle now and never over one that appeared meanwhile. */
    if (t->vfs!=v) { e=-FS_EBADF; goto undo; }
    if (t->handles[h] && (h=handle_free(t))<0) { e=h; goto undo; }
    t->handles[h]=d;
    if (status) *status=create ? 2 : flags&VFS_TRUNCATE ? 3 : 1; e=h;
    goto out;
    /* A failed open drops only its own reference, as a close would: a pin
     * still held by another transaction finishes the release itself. */
undo: (void)release_description(v,d);
out: writer_unlock(v,turn); return e;
}
/* fx-ntfsreparse: an open follows every junction and symbolic link. */
static int open_claim(struct vfs_table *t, const char *path, unsigned flags, enum vfs_share deny, uint8_t attr, unsigned mode, unsigned *status, bool lfn, unsigned hint, bool access_date) {
    char *link; int e = reparse_rewrite(t, path, true, &link); if (e) return e;
    e = open_claim_path(t, link ? link : path, flags, deny, attr, mode, status, lfn, hint, access_date);
    if (link) fs_free(link);
    return e;
}
int vfs_open_claim(struct vfs_table *t,const char *path,unsigned flags,enum vfs_share deny,
                   uint8_t attr,unsigned mode,unsigned *status) {
    return open_claim(t,path,flags,deny,attr,mode,status,false,0,false);
}
int vfs_open_lfn_claim(struct vfs_table *t,const char *path,unsigned flags,enum vfs_share deny,
                       uint8_t attr,unsigned mode,unsigned *status,unsigned hint,bool access_date) {
    return open_claim(t,path,flags,deny,attr|FAT_ATTR_ARCHIVE,mode,status,true,hint,access_date);
}
int vfs_open(struct vfs_table *t,const char *path,unsigned flags,enum vfs_share deny,uint8_t attr) {
    if (flags&VFS_FAIL_EXISTING) return -FS_EINVAL;
    int e=vfs_open_claim(t,path,flags,deny,attr,255,0);
    return e==-VFS_ESHARE || e==-VFS_ECRITICAL_SHARE ? -FS_EACCES : e;
}

static uint32_t handle_mask(struct vfs_table *t,int h) {
    struct vfs_description *d=h>=0 && h<(int)VFS_HANDLES ? t->handles[h] : 0;
    return d ? vfs_drive_mask(d->node->drive) : 0;
}
/* Per-file readers and seeks can wait without taking a metadata ticket.
 * Keep their admission cancellable, with the same evidence as ticket waits.
 * Cleanup after issued I/O still reacquires namespace unconditionally. */
struct file_wait_evidence { bool valid; char holder; struct vfs_hold_info owner; };
static bool meaningful_owner(const struct vfs_hold_info *owner) {
    return owner->task.name[0] && owner->op[0] && owner->site[0] &&
        owner->attribution==VFS_ATTR_COMPLETE;
}
static void file_wait_owner(struct vfs *v,uint32_t mask,const bool *busy,
                            struct file_wait_evidence *evidence) {
    if (!evidence || evidence->valid) return;
    /* The description, rather than an unrelated volume writer, is the
     * blocker for shared-offset I/O. Records live until I/O retirement. */
    for (struct vfs_reader *r=v->reader_owners;busy && r;r=r->next)
        if (r->busy==busy && meaningful_owner(&r->owner)) {
            *evidence=(struct file_wait_evidence){true,(char)('A'+r->drive),r->owner}; return;
        }
    for (unsigned d=0;d<26;d++) if ((mask&(1u<<d)) &&
        ((v->reserved|v->mutating)&(1u<<d)) && meaningful_owner(&v->holds[d])) {
        *evidence=(struct file_wait_evidence){true,(char)('A'+d),v->holds[d]}; return;
    }
}
static void file_wait_complete(struct vfs *v,uint32_t mask,const struct vfs_request *request,
    uint32_t start,struct file_wait_evidence *e,int error) {
    if (!e || !e->valid) return;
    if (!request) request=fs_request_current();
    struct fs_task_identity task=fs_request_identity(request);
    wait_capture(&v->diagnostic_pending,start,first_drive(mask),e->holder,
        error==-VFS_ETIMEOUT ? "volume:timeout" : error ? "volume:cancelled" : "volume",&task,&e->owner);
    e->valid=false;
}
/* fx-safefirst: a file-level wait (open-file read admission, a busy shared
 * description, seek) lends its priority to what reader_admitted and the
 * busy description wait for: the in-flight read of that description, a
 * reservation or metadata holder, the ticket being served, else the step
 * whose publication gate closed admission. */
static void file_wait_depend(struct vfs *v,uint32_t mask,const bool *busy) {
    uintptr_t needed=0; const void *object=0;
    for (unsigned d=0;d<26 && !needed;d++) if (mask&(1u<<d)) {
        if (busy && *busy) { needed=reader_holder(v,d,busy); object=&v->readers[d]; }
        if (!needed && (((v->reserved|v->mutating)&(1u<<d)) || v->next[d]!=v->serving[d])) {
            needed=drive_holder(v,d); object=&v->hold_token[d];
        }
        if (!needed && v->publish_waiting[d]) { needed=gate_holder(v,d); object=&v->gate_token[d]; }
    }
    fs_depend(needed,object,FS_DEPEND_DRIVE);
}
static int file_wait_locked(struct vfs *v,uint32_t mask,const struct vfs_request *request,
                            uint32_t start,uint64_t begin,struct file_wait_evidence *evidence,const bool *busy) {
    if (!request) request=fs_request_current();
    file_wait_depend(v,mask,busy);
    char holder=first_drive((v->reserved|v->mutating)&mask);
    struct vfs_hold_info owner=holder>='A' && holder<='Z' ? v->holds[holder-'A'] : (struct vfs_hold_info){0};
    struct fs_task_identity task=fs_request_identity(request);
    file_wait_owner(v,mask,0,evidence);
    for (unsigned d=0;d<26;d++) if (mask&(1u<<d)) v->diagnostic_waiters[d]++;
    struct vfs_pending_waits pending=waits_detach(v);
    if (!request) fs_event_wait(&v->volume_changed,&v->lock);
    else { fs_lock_drop(&v->lock); fs_request_pause(request); (void)fs_lock_retake(&v->lock,VFS_WAIT_NAMESPACE); }
    fs_depend(0,0,0);
    v->diagnostic_pending=pending;
    for (unsigned d=0;d<26;d++) if (mask&(1u<<d)) v->diagnostic_waiters[d]--;
    int error=vfs_request_check(request);
    request_wait(request,begin,mask,VFS_WAIT_VOLUME,error);
    if (error && evidence) file_wait_complete(v,mask,request,start,evidence,error);
    else if (!evidence && (error || !request)) wait_capture(&v->diagnostic_pending,start,first_drive(mask),holder,error==-VFS_ETIMEOUT ? "volume:timeout" : error ? "volume:cancelled" : "volume",&task,&owner);
    return error;
}
/* wait=false (writer holding the turn): a busy description is reported as
 * EBUSY instead of waited for; its owner may need the turn (f1-89 A1 #4). */
/* A cross-volume operation can reserve the ISO's source and its virtual
 * letter together. Its logical provider re-enters this VFS in VFS_IO while
 * the same task still owns the source guard. Only the retained deny-write
 * ISO description may borrow that guard: waiting for it would wait on self.
 * It stays owned by the outer operation; this inner call takes namespace
 * only, and the ordinary read below still uses its private FAT view. */
static bool image_guard_owned(struct vfs *v,struct vfs_description *d) {
    return d && d->image_mount && (d->deny&VFS_DENY_WRITE) && d->node->drive<26 &&
        io_guard_owned(v,d->node->drive);
}
static int handle_lock_mode(struct vfs_table *t,int h,bool wait) {
    uint32_t start=fs_now_ms(); uint64_t begin=t->request ? fs_request_now(t->request) : 0;
    for (;;) {
        int error=vfs_admit(t->vfs,0,t->request); if (error) return error;
        struct vfs_description *desc=h>=0 && h<(int)VFS_HANDLES ? t->handles[h] : 0;
        if (desc && (desc->io_active || desc->node->pins || (desc->node->identity && desc->node->identity->writer))) {
            if (!wait) { vfs_unlock(t->vfs); return -FS_EBUSY; }
            error=file_wait_locked(t->vfs,handle_mask(t,h),t->request,start,begin,0,&desc->io_active);
            vfs_unlock(t->vfs); if (error) return error; continue;
        }
        if (image_guard_owned(t->vfs,desc)) return 0;
        uint32_t mask=handle_mask(t,h); error=reserve_file_request(t->vfs,mask,t->request,desc ? desc->node->identity : 0);
        if (error) { vfs_unlock(t->vfs); return error; }
        desc=h>=0 && h<(int)VFS_HANDLES ? t->handles[h] : 0;
        if (handle_mask(t,h)==mask && (!desc || (!desc->io_active && !desc->node->pins &&
            (!desc->node->identity || !desc->node->identity->writer)))) return 0;
        vfs_unlock(t->vfs); /* slot was replaced or became busy while admission slept */
        if (!wait && handle_mask(t,h)==mask) return -FS_EBUSY;
    }
}
static int handle_lock(struct vfs_table *t,int h) { return handle_lock_mode(t,h,true); }
static int handle_lock_writer(struct vfs_table *t,int h,uint32_t *turn) {
    *turn=0;
    for (;;) {
        int e=vfs_admit(t->vfs,0,t->request); if (e) return e;
        uint32_t want=turn_drives(t->vfs,handle_mask(t,h)), taken=0;
        struct fs_request_scope scope; fs_request_enter(&scope,t->request ? t->request : fs_request_current());
        if (want) e=turn_queue_locked(t->vfs,want);
        fs_request_leave(&scope);
        if (!e) taken=want;
        vfs_unlock(t->vfs); if (e) return e;
        e=handle_lock_mode(t,h,false);
        if (e==-FS_EBUSY) {
            /* Never wait on a busy file while holding the turn. */
            turn_release(t->vfs,taken);
            if ((e=handle_lock(t,h))) return e;
            vfs_unlock(t->vfs); continue;
        }
        if (e) { turn_release(t->vfs,taken); return e; }
        if (!(turn_drives(t->vfs,t->vfs->active)&~taken)) { *turn=taken; return 0; }
        writer_unlock(t->vfs,taken);
    }
}
static struct vfs_description *get(struct vfs_table *t, int h) { return h>=0 && h<(int)VFS_HANDLES ? t->handles[h] : 0; }
/* Only the operations below leave every other open regular file's chain
 * unchanged. Unknown mutations remain excluded. Compare common identities,
 * rather than personality-specific node addresses. */
static bool reader_admitted(struct vfs *v,unsigned drive,struct vfs_file_identity *id,
                            struct file_wait_evidence *evidence) {
    uint32_t mask=vfs_drive_mask(drive);
    /* f1-89: a transaction writing this file (its writer flag or a node
     * pin) excludes its readers through the unguarded transfer, and a
     * waiting publication step closes admission while in-flight readers
     * drain (Amendment 1 item 4). */
    if (id && id->writer) return false;
    if (v->transaction_pins)
        for (unsigned i=0;i<VFS_NODES;i++) if (v->nodes[i].pins && v->nodes[i].identity==id) return false;
    if (v->publish_waiting[drive]) return false; /* one short publication step first */
    /* An unrelated in-flight mutation must not turn queued tickets into a
     * barrier for urgent readers. Actual same-file mutations remain unsafe
     * even during a reader turn. */
    if ((v->reserved|v->mutating)&mask) {
        bool compatible=v->io_file[drive] ? v->io_file[drive]->identity!=id : read_compatible(v->holds[drive].op);
        if (!compatible) file_wait_owner(v,mask,0,evidence);
        return compatible;
    }
    struct vfs_waiter *head=0;
    /* Only the serving operation can benefit from draining readers. A
     * younger ticket (including one waiting on another volume) cannot keep
     * closing admission. Unknown path mutations conservatively conflict. */
    for (struct vfs_waiter *w=v->waiters;w;w=w->next)
        if ((w->mask&mask) && w->ticket[drive]==v->serving[drive]) { head=w; break; }
    bool conflict=head && !read_compatible(head->owner.op) && (!head->file || head->file==id);
    bool runnable=head!=0;
    for (unsigned d=0;head && d<26;d++) if ((head->mask&(1u<<d)) &&
        (head->ticket[d]!=v->serving[d] || ((v->reserved|v->mutating)&(1u<<d)))) runnable=false;
    const struct vfs_request *r=fs_request_current();
    bool urgent=r && r->urgent_reader;
    uint32_t now=fs_now_ms();
    if (conflict && runnable && now-head->started>=VFS_URGENT_OVERTAKE_MS) {
        if (!v->urgent_gate_valid[drive]) {
            v->urgent_gate_valid[drive]=true; v->urgent_gate_start[drive]=now;
        }
        /* Share this clock across successive aged tickets. At most 10 ms
         * closed, followed by 10 ms in which urgent readers can enter. */
        if (!urgent || (now-v->urgent_gate_start[drive])%(2*VFS_URGENT_DRAIN_MS)<VFS_URGENT_DRAIN_MS) {
            if (evidence && !evidence->valid && meaningful_owner(&head->owner))
                *evidence=(struct file_wait_evidence){true,(char)('A'+drive),head->owner};
            return false;
        }
    } else if (!head) v->urgent_gate_valid[drive]=false;
    bool admitted=v->next[drive]==v->serving[drive] || urgent;
    if (!admitted && head && evidence && !evidence->valid && meaningful_owner(&head->owner))
        *evidence=(struct file_wait_evidence){true,(char)('A'+drive),head->owner};
    return admitted;
}
static void reader_begin(struct vfs *v,struct vfs_reader *reader,unsigned drive,const bool *busy,size_t n) {
    /* A wait may have let another task replace namespace_owner, and the
     * namespace retake does not republish it. Build the record from this
     * reader's own request only: no task, operation or site is inherited.
     * A reader without an explicit site stays fallback-attributed. */
    const struct vfs_request *r=fs_request_current();
    *reader=(struct vfs_reader){.next=v->reader_owners,.busy=busy,.drive=drive,.token=fs_task_token(),
        .owner={.task=fs_request_identity(r),.started=fs_now_ms(),.attribution=VFS_ATTR_OPERATION,
            .file_read=true,.read_bytes=n>UINT32_MAX?UINT32_MAX:(uint32_t)n,
            .cache_hits=r && r->read_evidence?r->read_evidence->hits:0,
            .chain_steps=r && r->read_evidence?r->read_evidence->chain_steps:0,
            .fat_reads=r && r->read_evidence?r->read_evidence->fat_reads:0}};
    tag_copy(reader->owner.op,"read"); hold_clock_start(&reader->owner);
    tag_copy(reader->owner.site,r && r->site && *r->site ? r->site : "vfs");
    if (r && r->site && *r->site) reader->owner.attribution|=VFS_ATTR_SITE;
    v->reader_owners=reader;
}
static void reader_end(struct vfs *v,struct vfs_reader *reader) {
    struct vfs_reader **link=&v->reader_owners;
    while (*link!=reader) link=&(*link)->next;
    *link=reader->next;
    fs_depend_release(&v->readers[reader->drive]); /* fx-safefirst: its waiters stop lending */
    uint32_t ms=fs_now_ms()-reader->owner.started;
    if(ms>=50){
        v->read_report=reader->owner;v->read_report_ms=ms;v->read_report_drive=reader->drive;v->read_report_valid=true;
        hold_clock_end(&v->read_report);
        const struct vfs_request *r=fs_request_current();
        v->read_report.cache_hits=r && r->read_evidence?r->read_evidence->hits-reader->owner.cache_hits:0;
        v->read_report.chain_steps=r && r->read_evidence?r->read_evidence->chain_steps-reader->owner.chain_steps:0;
        v->read_report.fat_reads=r && r->read_evidence?r->read_evidence->fat_reads-reader->owner.fat_reads:0;
    }
}
static struct fat_volume read_view(const struct fat_volume *v) {
    return (struct fat_volume){.cache=v->cache,.dev=v->dev,.start=v->start,.sectors=v->sectors,
        .reserved=v->reserved,.fat_sectors=v->fat_sectors,.root_sector=v->root_sector,
        .data_sector=v->data_sector,.clusters=v->clusters,.root=v->root,
        .root_entries=v->root_entries,.type=v->type,.spc=v->spc,.fats=v->fats,
        .media=v->media,.active_fat=v->active_fat,.mounted=true};
}
static uint64_t read_evidence_now(void *arg) { (void)arg; return (uint64_t)fs_now_ms()*1000u; }
static void read_evidence_pause(void *arg) {
    (void)arg;
#ifdef FS_HOST
    struct timespec delay={0,1000000}; nanosleep(&delay,0);
#else
    task_sleep_ms(1);
#endif
}
int vfs_read_identity_locked(struct vfs *v,struct vfs_file_identity *id,struct fat_volume *vol,
    const struct fat_entry *entry,struct fat_cursor *cursor,struct cache_stream *stream,bool *busy,uint64_t *pos,const uint64_t *current,
    bool positioned,int (*validate)(void *,uint64_t,size_t),void *arg,void *buf,size_t n,size_t *done) {
    return vfs_read_identity_lent_locked(v,id,vol,entry,cursor,0,stream,busy,pos,current,positioned,validate,arg,buf,n,done);
}
int vfs_read_identity_lent_locked(struct vfs *v,struct vfs_file_identity *id,struct fat_volume *vol,
    const struct fat_entry *entry,struct fat_cursor *cursor,struct fat_points *lent,struct cache_stream *stream,bool *busy,uint64_t *pos,
    const uint64_t *current,bool positioned,int (*validate)(void *,uint64_t,size_t),void *arg,void *buf,size_t n,size_t *done) {
    const struct vfs_request *original=fs_request_current();
    /* fx-chaincache: chain steps of a local evidence propagate to the caller's
     * at scope exit; fx-q3shortcut: a caller's own evidence is used directly. */
    struct fs_read_evidence evidence_read __attribute__((cleanup(fs_read_evidence_finish)))={.bytes=n>UINT32_MAX?UINT32_MAX:(uint32_t)n};
    struct vfs_request request=original ? *original : (struct vfs_request){
        .deadline=UINT64_MAX,.now=read_evidence_now,.pause=read_evidence_pause};
    struct fs_request_scope scope __attribute__((cleanup(fs_request_leave)));
    if (!request.read_evidence) request.read_evidence=&evidence_read;
    fs_request_enter(&scope,&request);
    uint32_t saved=v->active,mask=0; unsigned drive=26;
    for (unsigned d=0;d<26;d++) if (v->volumes[d]==vol) { drive=d; mask=1u<<d; break; }
    if (!mask || !vfs_identity_live(v,id)) return -FS_EIO;
    uint32_t start=fs_now_ms(); const struct vfs_request *r=fs_request_current();
    struct file_wait_evidence evidence={0};
    uint64_t begin=r ? fs_request_now(r) : 0;
    /* Existing multi-path kernel consumers may have borrowed other names
     * under their complete reservation set. Preserve that contract. Native
     * read syscalls enter with namespace only and use the per-file phase. */
    if (saved) {
        if (!(saved&mask)) return -FS_EBUSY; /* caller did not reserve its complete borrowed set */
        *busy=true;
        int e=VFS_IO(v,fat_read_cursor(vol,entry,cursor,*pos,buf,n,done));
        *busy=false; fs_event_wake(&v->volume_changed); return e;
    }
    while (*busy || !reader_admitted(v,drive,id,&evidence)) {
        if (*busy) file_wait_owner(v,mask,busy,&evidence);
        int e=file_wait_locked(v,mask,r,start,begin,&evidence,busy);
        if (e) { if (saved) vfs_reserve_locked(v,saved); return e; }
    }
    file_wait_complete(v,mask,r,start,&evidence,0);
    if (!vfs_identity_live(v,id) || v->volumes[drive]!=vol) {
        if (saved) vfs_reserve_locked(v,saved); return -FS_EIO;
    }
    struct fat_volume view=read_view(vol); struct fat_entry snapshot=*entry;
    view.points=lent; /* fx-chainwalk round 2: only this private view */
    if (!positioned) *pos=*current; /* shared-description offset after admission */
    int permission=validate ? validate(arg,*pos,n) : 0;
    if (permission) { if (saved) vfs_reserve_locked(v,saved); return permission; }
    struct vfs_reader reader; reader_begin(v,&reader,drive,busy,n);
    *busy=true; v->readers[drive]++; vfs_unlock(v);
    int e=stream ? fat_read_stream(&view,&snapshot,*pos,buf,n,done,stream,cursor) :
        fat_read_cursor(&view,&snapshot,cursor,*pos,buf,n,done);
    vfs_lock(v,0); reader_end(v,&reader); *busy=false; v->readers[drive]--; fs_event_wake(&v->volume_changed);
    /* Do not erase corruption observed in the private reader workspace. */
    if (view.readonly_reason) {
        vfs_reserve_locked(v,mask);
        if (v->volumes[drive]==vol && vfs_identity_live(v,id)) {
            vol->ro_reasons|=view.ro_reasons;
            fat_revoke_adopt(vol,&view);
        }
    }
    if (saved) vfs_reserve_locked(v,saved);
    return e;
}
/* fx-q3load: the cached read of an open file, as VFAT serves one from VCACHE
 * (Windows 98 Resource Kit ch. 10, "Technical Notes on Disk Device Support":
 * "The VCACHE driver uses an improved caching algorithm over SMARTDrive to
 * cache information read from or written to a disk drive, and results in
 * improved performance for reading information from the cache"; a resident
 * block is copied to the caller with no disk
 * request). The caller holds the namespace with no drive reserved and keeps
 * it for the whole call: nothing is dropped, no reader record is published,
 * no request scope is nested. Admission is reader_admitted(), the rule of the
 * complete path: a reservation, mutation or serving waiter that conflicts
 * with this identity refuses the read here. Every data sector comes from
 * cache_peek through a cache-only private view, so no device request, fill,
 * eviction or wait can start under the namespace; the clusters come from
 * the cursor's runs, never from a FAT walk.
 * -FS_EAGAIN: nothing was consumed (the cursor is as it was) and the caller
 * takes vfs_read_identity_lent_locked, which also reports every error. */
int vfs_read_identity_cached_locked(struct vfs *v,struct vfs_file_identity *id,struct fat_volume *vol,
    const struct fat_entry *entry,struct fat_cursor *cursor,struct fat_points *lent,struct cache_stream *stream,
    const bool *busy,uint64_t pos,void *buf,size_t n,size_t *done) {
    *done=0;
    if (v->active || *busy || !n) return -FS_EAGAIN;
    unsigned drive=26;
    for (unsigned d=0;d<26;d++) if (v->volumes[d]==vol) { drive=d; break; }
    if (drive==26 || !vfs_identity_live(v,id) || vol->dev->logical) return -FS_EAGAIN;
    struct file_wait_evidence evidence={0};
    if (!reader_admitted(v,drive,id,&evidence)) return -FS_EAGAIN;
    /* No namespace drop or I/O on this path. The borrowed entry is stable. */
    struct fat_volume view=read_view(vol);
    view.points=lent; view.cache_only=true; view.cache_miss=UINT64_MAX;
    /* No FAT link is decoded here: the cached-work budget of the view is
     * spent (fat.c cache_charge refuses before the decode), so a read whose
     * clusters the cursor's verified runs do not already map goes to the
     * complete path, which walks once and teaches the cursor. A walk begun
     * here and repeated there would be made twice (fx-q3io's per-read bound). */
    view.cache_work=FAT_CACHED_BUDGET; view.cache_progress=true;
    struct fat_cursor saved=*cursor;
    int e=stream ? fat_read_stream(&view,entry,pos,buf,n,done,stream,cursor) :
        fat_read_cursor(&view,entry,cursor,pos,buf,n,done);
    /* A miss, a spent work budget, cancellation or anything the private view
     * observed: the complete path repeats the read and owns the outcome. */
    if (e || view.readonly_reason) { *cursor=saved; *done=0; return -FS_EAGAIN; }
    const struct vfs_request *r=fs_request_current();
    if (r && r->read_evidence && *done) {
        uint32_t sectors=(uint32_t)((pos%512u+*done+511u)/512u);
        r->read_evidence->hits=sectors>UINT32_MAX-r->read_evidence->hits ? UINT32_MAX : r->read_evidence->hits+sectors;
    }
    return 0;
}
int vfs_handle_stat(struct vfs_table *t,int h,struct fat_entry *entry,uint64_t *position) {
    int handled=0,net=vn_handle(t,h,4,entry,0,0,0,position,&handled); if(handled) return net;
    int e=handle_lock(t,h); if (e) return e; operation_tag(t->vfs,"stat");
    struct vfs_description *d=get(t,h);
    e=!d ? -FS_EBADF : (d->node->generation!=t->vfs->generation[d->node->drive] || !vfs_identity_live(t->vfs,d->node->identity)) ? -FS_EIO : 0;
    if (!e && d->node->ro) e=ro_handle(t->vfs,d->node);
    if (!e) {
        if (entry) {
            *entry=d->node->entry;
            /* Export the provider's stable ID only in the metadata snapshot.
             * Live FAT identities and RO range-lock keys stay distinct. */
            if (d->node->ro) entry->identity=d->node->ro_id;
        }
        if (position) *position=d->position;
    }
    vfs_unlock(t->vfs); return e;
}
int vfs_handle_version(struct vfs_table *t,int h,struct vfs_file_version *out) {
    int handled=0,net=vn_handle(t,h,4,0,0,0,0,0,&handled); if(handled) return net ? net : -FS_EOPNOTSUPP;
    if (!out) return -FS_EINVAL;
    int e=handle_lock(t,h); if (e) return e; operation_tag(t->vfs,"stat");
    struct vfs *v=t->vfs; struct vfs_description *d=get(t,h);
    e=!d ? -FS_EBADF : (d->node->generation!=v->generation[d->node->drive] || !vfs_identity_live(v,d->node->identity)) ? -FS_EIO :
        d->node->ro || !d->node->volume ? -FS_EOPNOTSUPP : 0;
    if (!e) {
        const struct vfs_node *n=d->node;
        memset(out,0,sizeof(*out));
        fs_lock_take(&v->identity_lock);
        out->mount=identity_generation(v,n->volume);
        out->write_generation=change_generation(v,n->volume,n->entry.parent,n->entry.index);
        fs_lock_drop(&v->identity_lock);
        out->drive=n->drive; out->drive_generation=v->generation[n->drive];
        out->parent=n->entry.parent; out->index=n->entry.index; out->first=n->entry.first; out->size=n->entry.size;
        out->write_date=n->entry.times.write_date; out->write_time=n->entry.times.write_time;
    }
    vfs_unlock(v); return e;
}
/* f3-51c/fx-dllcache: one counter watch on a version's location (identity
 * lock held). An existing watch is shared; its sequence is the location's
 * change generation, so a caller compared it before taking the watch. */
static int watch_locked(struct vfs *v,struct fat_volume *vol,uint64_t mount,const struct vfs_file_version *version,
                        struct vfs_version_pin *pin) {
    int e=0; struct vfs_version_watch *slot=0,*free=0;
    for (unsigned i=0;i<VFS_VERSION_PINS;i++) {
        struct vfs_version_watch *w=&v->version_watches[i];
        if (!w->refs) free=w;
        else if (w->volume==vol && w->mount==mount && w->parent==version->parent && w->index==version->index) slot=w;
    }
    if (!slot) {
        slot=free;
        if (!slot || v->next_version_watch==UINT64_MAX) e=-FS_ENOSPC;
        else *slot=(struct vfs_version_watch){.volume=vol,.mount=mount,.parent=version->parent,.index=version->index,
            .sequence=version->write_generation,.serial=++v->next_version_watch};
    }
    if (!e && slot->refs==UINT32_MAX) e=-FS_ENOSPC;
    if (!e) { slot->refs++; *pin=(struct vfs_version_pin){v,slot->serial}; }
    return e;
}
int vfs_version_pin(struct vfs_table *t,int h,const struct vfs_file_version *version,struct vfs_version_pin *pin) {
    if (!version || !pin) return -FS_EINVAL;
    *pin=(struct vfs_version_pin){0};
    struct vfs_file_version current;
    int e=vfs_handle_version(t,h,&current); if (e) return e;
    if (!vfs_file_version_equal(version,&current)) return -FS_EAGAIN;
    e=handle_lock(t,h); if (e) return e; operation_tag(t->vfs,"stat");
    struct vfs *v=t->vfs; struct vfs_description *d=get(t,h);
    if (!d || !d->node->volume) e=-FS_EBADF;
    else {
        fs_lock_take(&v->identity_lock);
        struct fat_volume *vol=d->node->volume;
        uint64_t mount=identity_generation(v,vol);
        if (mount!=version->mount || d->node->drive!=version->drive || v->generation[d->node->drive]!=version->drive_generation ||
            d->node->entry.parent!=version->parent || d->node->entry.index!=version->index ||
            d->node->entry.first!=version->first || d->node->entry.size!=version->size ||
            d->node->entry.times.write_date!=version->write_date || d->node->entry.times.write_time!=version->write_time ||
            change_generation(v,vol,version->parent,version->index)!=version->write_generation)
            e=-FS_EAGAIN;
        if (!e) e=watch_locked(v,vol,mount,version,pin);
        fs_lock_drop(&v->identity_lock);
    }
    vfs_unlock(v); return e;
}
void vfs_version_unpin(struct vfs_version_pin *pin) {
    if (!pin || !pin->vfs || !pin->serial) return;
    struct vfs *v=pin->vfs; fs_lock_take(&v->identity_lock);
    for (unsigned i=0;i<VFS_VERSION_PINS;i++) {
        struct vfs_version_watch *w=&v->version_watches[i];
        if (w->serial==pin->serial && w->refs) { if (!--w->refs) memset(w,0,sizeof(*w)); break; }
    }
    fs_lock_drop(&v->identity_lock); *pin=(struct vfs_version_pin){0};
}
/* fx-dllcache: the content version of a FAT entry the caller resolved (the
 * px image opens), the same fields as vfs_handle_version. Equal versions
 * denote the same bytes for this session. */
void vfs_entry_version(struct vfs *v,struct fat_volume *vol,unsigned drive,const struct fat_entry *e,
                       struct vfs_file_version *out) {
    memset(out,0,sizeof(*out));
    fs_lock_take(&v->identity_lock);
    out->mount=identity_generation(v,vol);
    out->write_generation=change_generation(v,vol,e->parent,e->index);
    fs_lock_drop(&v->identity_lock);
    out->drive=drive; out->drive_generation=drive<26 ? v->generation[drive] : 0;
    out->parent=e->parent; out->index=e->index; out->first=e->first; out->size=e->size;
    out->write_date=e->times.write_date; out->write_time=e->times.write_time;
}
/* Still the same bytes without resolving the file again: the volume is
 * still attached at its drive (no dismount, no media change) and no write,
 * truncation, rename or unlink touched the location since. A detached
 * volume is compared, never dereferenced. */
bool vfs_version_current(struct vfs *v,struct fat_volume *vol,const struct vfs_file_version *version) {
    if (!v || !vol || !version || version->drive>=26) return false;
    fs_lock_take(&v->identity_lock);
    bool live=v->volumes[version->drive]==vol && v->generation[version->drive]==version->drive_generation &&
        vol->mounted && identity_generation(v,vol)==version->mount &&
        change_generation(v,vol,version->parent,version->index)==version->write_generation;
    fs_lock_drop(&v->identity_lock); return live;
}
/* A counter watch for a version taken with vfs_entry_version: -FS_EAGAIN
 * when the location changed meanwhile, -FS_ENOSPC when every watch is used
 * (the caller then relies on the change floor, which only invalidates more). */
int vfs_version_watch(struct vfs *v,struct fat_volume *vol,const struct vfs_file_version *version,
                      struct vfs_version_pin *pin) {
    if (!v || !vol || !version || !pin) return -FS_EINVAL;
    *pin=(struct vfs_version_pin){0};
    fs_lock_take(&v->identity_lock);
    uint64_t mount=identity_generation(v,vol);
    int e=mount!=version->mount || change_generation(v,vol,version->parent,version->index)!=version->write_generation ?
        -FS_EAGAIN : watch_locked(v,vol,mount,version,pin);
    fs_lock_drop(&v->identity_lock); return e;
}
int vfs_handle_times(struct vfs_table *t,int h,uint16_t date,uint16_t time) {
    struct fat_times times={.write_date=date,.write_time=time};
    return vfs_handle_set_times(t,h,&times,VFS_TIME_WRITE);
}
int vfs_handle_set_times(struct vfs_table *t,int h,const struct fat_times *set,unsigned mask) {
    uint32_t turn;
    if (!set || !mask || (mask&~VFS_TIME_ALL) || ((mask&VFS_TIME_CREATE) && set->create_tenths>199)) return -FS_EINVAL;
    int e=table_live(t); if (e) return e; /* sec-k03 */
    /* fx-bc-nw4: a redirected handle sets the server's times (it has no
     * FAT entry or volume; before, 5701h failed at close). */
    int handled=0,net=vn_handle_times(t,h,set,mask,&handled); if (handled) return net;
    e=handle_lock_writer(t,h,&turn); if (e) return e;
    struct vfs_description *d=get(t,h);
    e=!d ? -FS_EBADF : (d->node->generation!=t->vfs->generation[d->node->drive] ||
        !vfs_identity_live(t->vfs,d->node->identity)) ? -FS_EIO :
        t->subject && !(d->granted&POLICY_META) ? -FS_EACCES : 0;
    if (!e && d->node->ro) {
        /* fx-bc-ntfsw: DOS 5701h on a writable fs_ro volume. */
        e=ro_handle(t->vfs,d->node);
        if (!e) e=VFS_IO(t->vfs,fs_ro_set_times(d->node->ro,d->node->ro_id,
            mask&VFS_TIME_CREATE ? ro_filetime(set->create_date,set->create_time,set->create_tenths) : 0,
            mask&VFS_TIME_ACCESS ? ro_filetime(set->access_date,0,0) : 0,
            mask&VFS_TIME_WRITE ? ro_filetime(set->write_date,set->write_time,0) : 0));
        if (!e) ro_node_refresh(t->vfs,d->node);
    } else if (!e) {
        struct fat_entry before=d->node->entry;
        struct fat_times times=before.times;
        if (mask&VFS_TIME_CREATE) { times.create_date=set->create_date; times.create_time=set->create_time; times.create_tenths=set->create_tenths; }
        if (mask&VFS_TIME_ACCESS) times.access_date=set->access_date;
        if (mask&VFS_TIME_WRITE) { times.write_date=set->write_date; times.write_time=set->write_time; }
        e=vfs_fat_transaction_locked(t->vfs,d->node->volume,(struct fat_transaction_args){.op=FAT_TX_SET_METADATA,
            .entry=&d->node->entry,.attr=before.attr,.times=&times});
        if (!e) vfs_description_changed_locked(t->vfs,d,d->node->volume); /* fx-dosclose */
        if (!e && px_legacy_changed) px_legacy_changed(t->vfs,d->node->volume,&before,&d->node->entry,false);
    }
    writer_unlock(t->vfs,turn); return e;
}
int vfs_request_check(const struct vfs_request *r) {
    if (!r) r=fs_request_current();
    if (!r) return 0;
    if (r->cancelled && r->cancelled(r->arg)) return -VFS_ECANCELLED;
    uint64_t now=fs_request_now(r),end=fs_request_deadline(r);
    return now>=end ? -VFS_ETIMEOUT : 0;
}
static unsigned dos_deny(unsigned mode) {
    static const unsigned deny[]={0,VFS_DENY_ALL,VFS_DENY_WRITE,VFS_DENY_READ,VFS_DENY_NONE};
    return mode<=4 ? deny[mode] : 0;
}
int vfs_dos_share(unsigned old_mode,unsigned old_access,uint64_t old_owner,
                  unsigned mode,unsigned access,uint64_t owner,bool readonly) {
    if (old_mode && mode) return ((dos_deny(old_mode)&access) || (dos_deny(mode)&old_access)) ? -VFS_ESHARE : 0;
    if (!old_mode && !mode)
        return old_owner==owner || (readonly && old_access==VFS_READ && access==VFS_READ) ? 0 : -VFS_ECRITICAL_SHARE;
    if (!old_mode) return old_access==VFS_READ && access==VFS_READ && readonly && (mode==2 || mode==4) ? 0 : -VFS_ESHARE;
    return old_access==VFS_READ && access==VFS_READ && readonly && (old_mode==2 || old_mode==4) ? 0 : -VFS_ECRITICAL_SHARE;
}
/* Equal retained identity survives aliases and rename. Synthetic native nodes
 * are snapshots of that identity; never equate a reused directory slot. */
static bool lock_same_file(const struct vfs_node *a, const struct vfs_node *b) {
    if (a==b) return true;
    if (a->identity && b->identity) return a->identity==b->identity;
    if (a->entry.identity && b->entry.identity && a->volume==b->volume && a->generation==b->generation)
        return a->entry.identity==b->entry.identity;
    return a->generation==b->generation && (a->ro ? a->ro==b->ro && a->ro_id==b->ro_id :
        a->volume==b->volume && a->entry.parent==b->entry.parent && a->entry.index==b->entry.index);
}
int vfs_description_io_locked(struct vfs *v,struct vfs_node *node,struct vfs_description *description,
                              struct vfs_lock_owner owner,uint64_t start,uint64_t length,bool write) {
    if (!length) return 0;
    if (length>UINT64_MAX-start) return -FS_EINVAL;
    for (unsigned i=0;i<v->range_lock_limit;i++) {
        struct vfs_range_lock *l=&v->range_locks[i];
        if (!l->description || !lock_same_file(l->node,node) || start>=l->end || l->start>=start+length) continue;
        bool mine=l->description==description && l->owner==owner.id && l->owner_type==owner.type;
        if (l->shared ? write : !mine) return -VFS_ELOCK;
    }
    return 0;
}
int vfs_range_check_owner(struct vfs *v,struct vfs_node *node,struct vfs_description *description,
                          struct vfs_lock_owner owner,uint64_t start,uint64_t length) {
    return vfs_description_io_locked(v,node,description,owner,start,length,true);
}
int vfs_range_check(struct vfs *v,struct vfs_node *node,struct vfs_description *d,
                    uint64_t owner,uint64_t start,uint64_t length) {
    return vfs_range_check_owner(v,node,d,(struct vfs_lock_owner){d ? d->owner_type : VFS_OWNER_NATIVE,owner},start,length);
}
static int table_range_check(struct vfs_table *t, struct vfs_node *node, struct vfs_description *d,
                              uint64_t start,uint64_t length,bool write) {
    return vfs_description_io_locked(t->vfs,node,d,(struct vfs_lock_owner){t->owner_type,t->owner},start,length,write);
}
void vfs_description_unlock_locked(struct vfs *v,struct vfs_description *d) {
    for (unsigned i=0;i<v->range_lock_limit;i++) if (v->range_locks[i].description==d)
        memset(&v->range_locks[i],0,sizeof(v->range_locks[i]));
}
int vfs_description_lock_locked(struct vfs *v,struct vfs_description *d,struct vfs_lock_owner owner,
                                uint64_t start,uint64_t length,bool exclusive,bool unlock) {
    if (!d || !d->node || owner.type>=VFS_OWNER_TYPES || length>UINT64_MAX-start) return -FS_EINVAL;
    if (d->node->generation!=v->generation[d->node->drive] || !vfs_identity_live(v,d->node->identity)) return -FS_EIO;
    struct vfs_range_lock *slot=0,*match=0;
    for (unsigned i=0;i<VFS_RANGE_LOCKS;i++) {
        struct vfs_range_lock *l=&v->range_locks[i];
        if (!l->description) { if (!slot) slot=l; continue; }
        if (!lock_same_file(l->node,d->node)) continue;
        bool mine=l->description==d && l->owner==owner.id && l->owner_type==owner.type;
        if (mine && l->start==start && l->length==length && (!match || !l->shared)) match=l;
        if (!unlock && length && l->length && start<l->end && l->start<start+length &&
            (exclusive || (!l->shared && !mine))) return -VFS_ELOCK;
    }
    if (unlock) { if (!match) return -VFS_ELOCK; memset(match,0,sizeof(*match)); return 0; }
    if (!slot) return -VFS_ELOCKFULL;
    unsigned limit=(unsigned)(slot-v->range_locks)+1;
    if (limit>v->range_lock_limit) v->range_lock_limit=limit;
    *slot=(struct vfs_range_lock){.description=d,.node=d->node,.owner=owner.id,.owner_type=owner.type,
        .start=start,.end=start+length,.length=length,.shared=!exclusive};
    return 0;
}
int vfs_lock_range(struct vfs_table *t,int h,uint32_t start,uint32_t length,bool unlock) {
    int handled=0,net=vn_handle(t,h,unlock ? 6 : 5,0,length,0,start,0,&handled); if(handled) return net;
    int e=unlock ? 0 : table_live(t); if (e) return e; /* sec-k03 */
    e=handle_lock(t,h); if (e) return e;
    struct vfs_description *d=get(t,h);
    e=!d ? -FS_EBADF : (uint64_t)start+length>UINT32_MAX ? -FS_EINVAL :
        vfs_description_lock_locked(t->vfs,d,(struct vfs_lock_owner){t->owner_type,t->owner},start,length,true,unlock);
    vfs_unlock(t->vfs); return e;
}
int vfs_table_set_owner(struct vfs_table *t, enum vfs_owner_type type, uint64_t owner) {
    if (!t || !t->vfs || (unsigned)type>=VFS_OWNER_TYPES) return -FS_EINVAL;
    struct vfs *v=t->vfs; vfs_lock(v,0); int e=0;
    for (unsigned i=0;i<VFS_HANDLES;i++) if (t->handles[i]) e=-FS_EBUSY;
    if (!e) { t->owner_type=type; t->owner=owner; t->owner_registered=true; }
    vfs_unlock(v); return e;
}
void vfs_release_lock_owner(struct vfs *v, struct vfs_lock_owner owner) {
    vfs_lock(v,0);
    for (unsigned i=0;i<VFS_RANGE_LOCKS;i++) {
        struct vfs_range_lock *l=&v->range_locks[i];
        if (l->description && l->owner==owner.id && l->owner_type==owner.type) memset(l,0,sizeof(*l));
    }
    vfs_unlock(v);
}
void vfs_release_owner(struct vfs *v,uint64_t owner) {
    vfs_release_lock_owner(v,(struct vfs_lock_owner){VFS_OWNER_NATIVE,owner});
}
static int finish_shrink_locked(struct vfs_table *t,struct vfs_description *d) {
    if (!d || !d->node->shrink.phase) return 0;
    uint32_t turn=0; int e=0;
    if (!vfs_turn_held_locked(t->vfs,1u<<d->node->drive))
        e=vfs_turn_take_locked(t->vfs,1u<<d->node->drive,&turn);
    if (!e) e=VFS_IO_MODE(t->vfs,VFS_WINDOW_FREE,fat_dos_shrink(d->node->volume,&d->node->entry,
        &d->node->shrink,d->node->shrink.size));
    vfs_turn_drop_locked(t->vfs,turn); return e;
}
/* fx-dosclose: owner of a lazy-write failure (Windows 98 VCACHE write-behind,
 * docs/design/fat-metadata-write-behind.md "Delayed write errors at close").
 * VCACHE/VFAT accept a change into the cache and write it later (Windows 98
 * Resource Kit ch. 10, "File System Management"); MS-DOS reports a buffer
 * write failure once, through INT 24h, then frees the buffer and the SFT
 * (MS-DOS 4.0 BUF.ASM CHECKFLUSH/BufWrite, CLOSE.ASM DOS_Close). The device
 * keeps its error for the volume (ScanDisk); a close learns it only when its
 * own change was accepted after the last durable frontier, and only once.
 * The cache query never waits under the namespace lock when a volume
 * reservation spans the call (VFS_IO), as vfs_close did before. */
static bool lazy_tracked(const struct vfs_description *d, const struct fat_volume *vol) {
    return d && !d->network && vol && vol->dev && !vol->dev->logical;
}
#ifdef FS_HOST
/* Host tests only (test_vcache fault_write_through_turnless): runs inside
 * lazy_state's VFS_IO, where the namespace lock is dropped. */
void (*vfs_host_completion_window)(struct vfs *);
#define COMPLETION_WINDOW(v) (vfs_host_completion_window ? vfs_host_completion_window(v) : (void)0)
#else
#define COMPLETION_WINDOW(v) ((void)0)
#endif
static int lazy_state(struct vfs *v, struct fat_volume *vol, struct cache_completion *state) {
    return v->active ? VFS_IO(v,(COMPLETION_WINDOW(v),cache_completion(vol->cache,vol->dev,state))) :
                       cache_completion(vol->cache,vol->dev,state);
}
/* fx-dosclose round 2: the description's unsettled changes, accepted in
 * [lazy_first, lazy_version], meet the device's recorded loss window
 * (fault_low, fault_high]: one of them may be in an abandoned sector. A
 * conservative test (the window spans every change accepted between the
 * durable frontier of the first loss and the latest loss); an unknown count
 * is at risk. */
static bool lazy_lost(const struct vfs_description *d, const struct cache_completion *s) {
    if (!s->fault || !d->lazy_version) return false;
    return d->lazy_version==UINT64_MAX || (d->lazy_version>s->fault_low && d->lazy_first<=s->fault_high);
}
static void lazy_settle(struct vfs_description *d) { d->lazy_version=0; d->lazy_first=0; }
void vfs_description_changed_locked(struct vfs *v, struct vfs_description *d, struct fat_volume *vol) {
    if (!lazy_tracked(d,vol)) return;
    struct cache_completion state={0};
    /* Read and consume the absorbed losses before lazy_state: its VFS_IO
     * drops the namespace lock, and a caller that already gave up the turn
     * (vfs_fat_transaction_locked without an outer turn: native ftruncate,
     * Win32 SetEndOfFile/SetFileTime/CreateFile attributes) could meet another
     * writer's fresh take (turn_hold resyncs fault_seen) or a resumed owner's
     * restore there (review rv-dosclose4 F1). Nothing drops the namespace lock
     * between the transaction and this point. */
    uint32_t absorbed=__atomic_load_n(&vol->fault_absorbed,__ATOMIC_RELAXED);
    bool absorbed_here=absorbed!=vol->fault_seen; vol->fault_seen=absorbed;
    int e=lazy_state(v,vol,&state);
    /* An unknown frontier is at risk, and stays so until it is settled. */
    if (e || d->lazy_version==UINT64_MAX) { d->lazy_version=UINT64_MAX; return; }
    /* fx-dosclose4: a publication made durable inside this change (write-
     * through: removable write-behind is off by default, Resource Kit ch. 26)
     * gave a sector up after its write fault and absorbed the loss, so the
     * write succeeded (transaction_durable). fault_seen is the turn owner's
     * snapshot (outermost take, kept across suspensions: turn_seen_restore),
     * so the lost sector may hold this change: it is at risk inside the loss
     * window (lazy_first at fault_high), owed to the close (design rule 6),
     * not settled by the durable frontier. Consumed here, once. */
    bool lost_here=absorbed_here && state.fault && state.fault_high;
    uint64_t now=state.accepted>state.durable || lost_here ? state.accepted : 0;
    /* Earlier changes still at risk, or covered by a recorded loss: keep the
     * oldest, extend the newest (round 2: an FCB close stamp after the loss
     * must not hide the lost write before it). */
    if (d->lazy_version && (d->lazy_version>state.durable || lazy_lost(d,&state))) {
        if (now>d->lazy_version) d->lazy_version=now;
        if (lost_here && state.fault_high<d->lazy_first) d->lazy_first=state.fault_high;
        return;
    }
    /* Every earlier change is durable and outside any loss: the count bounds
     * this change alone; a durable one (write-through, an explicit commit
     * inside the change) leaves nothing at risk, unless its own publication
     * absorbed a loss (lost_here). */
    d->lazy_version=now; d->lazy_first=lost_here ? state.fault_high : now;
}
int vfs_description_delayed_locked(struct vfs *v, struct vfs_description *d, struct fat_volume *vol) {
    if (!d || !d->lazy_version) return 0;
    if (!lazy_tracked(d,vol)) { lazy_settle(d); return 0; }
    struct cache_completion state={0};
    int e=lazy_state(v,vol,&state);
    /* A busy or cancelled query decides nothing: report it, keep the debt. */
    if (e && e!=-FS_EIO) return e;
    int error=e ? e : state.error;
    /* fx-dosclose round 2: the device survived its write fault (Windows 98
     * model); an abandoned sector is reported to the descriptions whose
     * change it may hold (lazy_lost). Checked before the durable frontier,
     * which the finished checkpoint advanced past the lost sector. */
    if (!error && lazy_lost(d,&state)) { lazy_settle(d); return state.fault; }
    if (d->lazy_version!=UINT64_MAX && d->lazy_version<=state.durable) { lazy_settle(d); return 0; }
    if (!error) return 0;              /* still owed to the lazy writer, no failure */
    lazy_settle(d); return error;      /* reported once, to this description */
}
/* fx-dosclose round 2: an explicit commit (68h, FlushFileBuffers, fsync)
 * settles this description's changes. On success they are durable, unless a
 * loss recorded before the commit covers one of them: that stays owed to the
 * close. When the commit itself returned the abandoned write of a surviving
 * device, the loss has been reported to this caller, as MS-DOS's failed
 * buffer is gone after the commit's INT 24h Fail, so the close does not
 * report it again. */
void vfs_description_committed_locked(struct vfs *v, struct vfs_description *d, struct fat_volume *vol, int e) {
    if (!d || !d->lazy_version || !lazy_tracked(d,vol)) return;
    if (e && !fs_error_device(e)) return;
    struct cache_completion state={0};
    if (lazy_state(v,vol,&state) || state.error) return;
    if (!e) { if (!lazy_lost(d,&state)) lazy_settle(d); return; }
    if (lazy_lost(d,&state)) lazy_settle(d);
}
int vfs_delayed_error(struct vfs_table *t, int h) {
    int e=handle_lock(t,h); if (e) return e;
    struct vfs_description *d=get(t,h);
    if (!d) e=-FS_EBADF;
    else if (!d->network && !d->node->ro) e=vfs_description_delayed_locked(t->vfs,d,d->node->volume);
    vfs_unlock(t->vfs); return e;
}
int vfs_close(struct vfs_table *t, int h) {
    int admission=handle_lock(t,h); if (admission) return admission;
    operation_tag(t->vfs,"close"); struct vfs_description *d=get(t,h);
    int e=d ? d->network ? 0 : finish_shrink_locked(t,d) : -FS_EBADF;
    /* fx-dosclose: only this description's own unreported change learns a
     * recorded lazy-write error; the handle is retired either way. */
    int delayed=!e && !d->network && !d->node->ro ? vfs_description_delayed_locked(t->vfs,d,d->node->volume) : 0;
    if (!e) { e=close_handle(t,(unsigned)h); if (!e) e=delayed; }
    vfs_unlock(t->vfs); return e;
}
int vfs_dup(struct vfs_table *src, int h, struct vfs_table *dst, int target) {
    if (src->vfs!=dst->vfs || target< -1 || target>=(int)VFS_HANDLES) return -FS_EINVAL;
    /* sec-k03: a description never crosses subjects (or kernel/user tables). */
    if (src->subject!=dst->subject) return -FS_EACCES;
    for (;;) {
        vfs_lock(src->vfs,0);
        uint32_t mask=handle_mask(src,h)|handle_mask(dst,target);
        vfs_reserve_locked(src->vfs,mask);
        struct vfs_description *from=get(src,h), *to=get(dst,target);
        if ((from && from->io_active) || (to && to->io_active)) {
            int e=vfs_file_wait_locked(src->vfs,from && from->io_active ? &from->io_active : &to->io_active);
            vfs_unlock(src->vfs); if (e) return e; continue;
        }
        if ((handle_mask(src,h)|handle_mask(dst,target))==mask) break;
        vfs_unlock(src->vfs);
    }
    struct vfs_description *d=get(src,h); int e=-FS_EBADF;
    if (d && src==dst && target==h) { vfs_unlock(src->vfs); return h; }
    if (d) {
        if (target==-1) target=handle_free(dst);
        if (target<0) e=target;
        else {
            struct vfs_description *old=dst->handles[target];
            e=finish_shrink_locked(dst,old);
            if (e) { vfs_unlock(src->vfs); return e; }
            d->refs++; dst->handles[target]=d;
            if (old) for (unsigned i=0;i<VFS_RANGE_LOCKS;i++) {
                struct vfs_range_lock *l=&src->vfs->range_locks[i];
                if (l->description==old && l->owner==dst->owner && l->owner_type==dst->owner_type) memset(l,0,sizeof(*l));
            }
            release_description(src->vfs,old); e=target;
        }
    }
    vfs_unlock(src->vfs); return e;
}
static int read_impl(struct vfs_table *,int,void *,size_t,size_t *);
int vfs_read(struct vfs_table *t,int h,void *buf,size_t n,size_t *done)
{
    const struct vfs_request *r=t->request?t->request:fs_request_current();
    if(!r)return read_impl(t,h,buf,n,done);
    struct fs_read_evidence evidence __attribute__((cleanup(fs_read_evidence_finish)))={.bytes=n>UINT32_MAX?UINT32_MAX:(uint32_t)n};
    struct vfs_request request=*r;request.read_evidence=&evidence;
    struct fs_request_scope scope __attribute__((cleanup(fs_request_leave)));
    fs_request_enter(&scope,&request);return read_impl(t,h,buf,n,done);
}
static int read_impl(struct vfs_table *t, int h, void *buf, size_t n, size_t *done) {
    if (!done) return -FS_EINVAL; *done=0;
    int handled=0,net=vn_handle(t,h,0,buf,n,done,0,0,&handled); if(handled) return net;
    int live=table_live(t); if (live) return live; /* sec-k03 */
    struct vfs *v=t->vfs;
    uint32_t start=fs_now_ms(); uint64_t begin=t->request ? fs_request_now(t->request) : 0;
    struct file_wait_evidence evidence={0};
    /* Open identities pin the chain against namespace removal. A published
     * writer names its node before dropping namespace. Never borrow a mutable
     * entry or volume diagnostic workspace across a different file's I/O. */
    for (;;) {
        int admission=vfs_admit(v,0,t->request); if (admission) return admission; operation_tag(t->vfs,"read");
        struct vfs_description *d=get(t,h);
        if (!d || d->node->ro || !(d->access&VFS_READ)) { vfs_unlock(v); break; }
        struct vfs_node *node=d->node; unsigned drive=node->drive;
        if (drive>=26 || node->generation!=v->generation[drive] || v->volumes[drive]!=node->volume || !vfs_identity_live(v,node->identity)) {
            vfs_unlock(v); return -FS_EIO;
        }
        uint32_t mask=vfs_drive_mask(drive);
        bool admitted=!d->io_active && (image_guard_owned(v,d) || reader_admitted(v,drive,node->identity,&evidence));
        if (d->io_active || !admitted) {
            if (d->io_active) file_wait_owner(v,mask,&d->io_active,&evidence);
            int error=file_wait_locked(v,mask,t->request,start,begin,&evidence,&d->io_active);
            vfs_unlock(v); if (error) return error; continue;
        }
        file_wait_complete(v,mask,t->request,start,&evidence,0);
        int locked=table_range_check(t,node,d,d->position,n,false);
        if (locked) { vfs_unlock(v); return locked; }
        struct fat_volume *vol=node->volume;
        uint32_t media_generation=vol->dev->media_generation;
        struct fat_volume view=read_view(vol);
        struct vfs_reader reader; reader_begin(v,&reader,drive,&d->io_active,n);
        d->io_active=true; d->refs++; v->readers[drive]++; uint64_t position=d->position;
        struct fat_entry entry=node->entry;
        /* fx-chainwalk round 2: a reopen starts from the file's known runs. */
        view.points=chain_import(v,d,position);
        vfs_unlock(v);
        int e=fat_read_stream(&view,&entry,position,buf,n,done,&d->stream,&d->cursor);
        (void)fs_lock_retake(&v->lock,VFS_WAIT_NAMESPACE);
        if(!e && d->owner_type==VFS_OWNER_DOS)vfs_startup_observe_locked(d,vol,&entry,position,*done);
        reader_end(v,&reader); d->position+=*done; d->io_active=false; v->readers[drive]--;
        chain_merge(v,d,view.points,!e);
        if (view.readonly_reason) {
            fs_event_wake(&v->volume_changed);
            if (!image_guard_owned(v,d)) vfs_reserve_locked(v,mask);
            if (v->generation[drive]==node->generation && v->volumes[drive]==vol &&
                vol->dev->media_generation==media_generation) {
                vol->ro_reasons|=view.ro_reasons;
                if (!vol->readonly_reason) memcpy(vol->operation_file,view.operation_file,sizeof(vol->operation_file));
                fat_revoke_adopt(vol,&view);
            }
        }
        (void)release_description(v,d);
        fs_event_wake(&v->volume_changed); vfs_unlock(v); return e;
    }
    int admission=handle_lock(t,h); if (admission) return admission; operation_tag(t->vfs,"read"); struct vfs_description *d=get(t,h); int e;
    if (!d) e=-FS_EBADF;
    else if (d->node->generation!=t->vfs->generation[d->node->drive] || !vfs_identity_live(t->vfs,d->node->identity)) e=-FS_EIO;
    else if (!(d->access&VFS_READ)) e=-FS_EACCES;
    else if ((e=table_range_check(t,d->node,d,d->position,n,false))) { }
    else if (d->node->ro) { e=ro_handle(t->vfs,d->node); if (!e) e=RO_SOURCE_IO(t->vfs,d->node->drive,fs_ro_read(d->node->ro,d->node->ro_id,d->position,buf,n,done)); if (e) ro_handle(t->vfs,d->node); d->position+=*done; }
    else { e=VFS_IO(t->vfs,fat_read_cursor(d->node->volume,&d->node->entry,&d->cursor,d->position,buf,n,done)); d->position+=*done; }
    vfs_unlock(t->vfs); return e;
}
int vfs_write(struct vfs_table *t, int h, const void *buf, size_t n, size_t *done) {
    if(!done) return -FS_EINVAL;
    int handled=0,net=vn_handle(t,h,1,(void *)buf,n,done,0,0,&handled); if(handled) return net;
    uint32_t turn;
    if (!done) return -FS_EINVAL; *done=0;
    int live=table_live(t); if (live) return live; /* sec-k03 */
    int admission=handle_lock_writer(t,h,&turn); if (admission) return admission; operation_tag(t->vfs,"write"); struct vfs_description *d=get(t,h); int e;
    if (!d) e=-FS_EBADF;
    else if (d->node->generation!=t->vfs->generation[d->node->drive] || !vfs_identity_live(t->vfs,d->node->identity)) e=-FS_EIO;
    else if (d->node->ro) {
        /* fx-bc-ntfsw: a writable fs_ro volume (NTFS). */
        e=ro_handle(t->vfs,d->node);
        if (!e) e=VFS_IO(t->vfs,fs_ro_writable(d->node->ro));
        if (!e && (!(d->access&VFS_WRITE) || (t->subject && !(d->granted&POLICY_WRITE)))) e=-FS_EACCES;
        if (!e && !buf && n) e=-FS_EINVAL;
        if (!e && (d->position>UINT32_MAX || n>UINT32_MAX-d->position)) e=-FS_EFBIG;
        if (!e) e=table_range_check(t,d->node,d,d->position,n,true);
        if (!e && n) {
            e=VFS_IO(t->vfs,fs_ro_write(d->node->ro,d->node->ro_id,d->position,buf,n,done));
            d->position+=*done; ro_node_refresh(t->vfs,d->node);
        }
    }
    else if (!(d->access&VFS_WRITE) || (t->subject && !(d->granted&POLICY_WRITE))) e=-FS_EACCES;
    else if (d->node->volume->readonly) e=-FS_EROFS;
    else if (!buf && n) e=-FS_EINVAL;
    else if (d->position>UINT32_MAX || n>UINT32_MAX-d->position) e=-FS_EFBIG;
    else if ((e=table_range_check(t,d->node,d,d->position,n,true))) { }
    else if (d->node->log_capacity) e=-FS_EBUSY;
    else if ((e=finish_shrink_locked(t,d))) { }
    else {
        d->startup_written=true;d->startup_count=0;
        cache_stream_cancel(&d->stream);
        struct fat_entry before=d->node->entry;
        e=0;
        /* A write slice is one in-flight claim set (256 clusters); a gap
         * before the position is extended in 128 KiB steps first. */
        size_t limit=(size_t)d->node->volume->spc*512*FAT_TRANSACTION_CLUSTERS;
        if (d->node->volume->logical_admit && limit>131072) limit=131072;
        size_t extend=limit<131072 ? limit : 131072;
        while (n && d->position>=(uint64_t)d->node->entry.size+limit && !e) {
            uint64_t end=(uint64_t)d->node->entry.size+extend;
            if (end>d->position) end=d->position;
            e=vfs_fat_transaction_locked(t->vfs,d->node->volume,(struct fat_transaction_args){.op=FAT_TX_EXTEND,
                .entry=&d->node->entry,.capacity=(uint32_t)end});
        }
        while (*done<n && !e) {
            size_t step=limit, written=0;
            if (d->position>d->node->entry.size) step-=d->position-d->node->entry.size;
            if (step>n-*done) step=n-*done;
            e=vfs_fat_transaction_locked(t->vfs,d->node->volume,(struct fat_transaction_args){.op=FAT_TX_WRITE,
                .entry=&d->node->entry,.cursor=&d->cursor,.position=d->position,.data=(const uint8_t *)buf+*done,.size=step,.done=&written});
            d->position+=written; *done+=written;
        }
        if (*done || memcmp(&before,&d->node->entry,sizeof(before)))
            vfs_description_changed_locked(t->vfs,d,d->node->volume); /* fx-dosclose */
        if (px_legacy_changed) px_legacy_changed(t->vfs,d->node->volume,&before,&d->node->entry,*done != 0);
    }
    writer_unlock(t->vfs,turn); return e;
}
int vfs_seek(struct vfs_table *t, int h, int64_t off, enum vfs_whence whence, uint64_t *position) {
    if (!position || whence>VFS_SEEK_END) return -FS_EINVAL;
    uint32_t start=fs_now_ms(); uint64_t begin=t->request ? fs_request_now(t->request) : 0;
    for (;;) {
        int error=vfs_admit(t->vfs,0,t->request); if (error) return error;
        struct vfs_description *desc=get(t,h);
        if (desc && (desc->io_active || t->vfs->io_file[desc->node->drive]==desc->node)) {
            error=file_wait_locked(t->vfs,handle_mask(t,h),t->request,start,begin,0,&desc->io_active);
            vfs_unlock(t->vfs); if (error) return error; continue;
        }
        if (desc && desc->node->ro) { vfs_unlock(t->vfs); error=handle_lock(t,h); if (error) return error; }
        break;
    }
    struct vfs_description *d=get(t,h); int e=0;
    if(d && d->network) {
        struct np_identity who; e=vn_identity(t,&who); struct vfs_network_file *f=d->network;
        if(!e && (who.uid!=f->id.uid || who.session!=f->id.session)) e=-FS_EACCES;
        if(e) { vfs_unlock(t->vfs); return e; }
        d->refs++; d->io_active=true;
        e=VFS_PROVIDER_IO(t->vfs,np_handle_check(t->vfs->network,who,f->token));
        uint64_t base=whence==VFS_SEEK_SET ? 0 : whence==VFS_SEEK_CUR ? d->position : f->info.size;
        uint64_t magnitude=off<0 ? (uint64_t)(-(off+1))+1 : (uint64_t)off;
        if(!e && ((off<0 && magnitude>base) || (off>=0 && magnitude>UINT64_MAX-base))) e=-FS_EINVAL;
        if(!e) { d->position=off<0 ? base-magnitude : base+magnitude; *position=d->position; }
        d->io_active=false; fs_event_wake(&t->vfs->volume_changed);
        { int close=release_description(t->vfs,d); if(!e) e=close; }
        vfs_unlock(t->vfs); return e;
    }
    if (!d) e=-FS_EBADF;
    else if (d->node->generation!=t->vfs->generation[d->node->drive] ||
             !vfs_identity_live(t->vfs,d->node->identity)) e=-FS_EIO;
    else if (d->node->ro && (e=ro_handle(t->vfs,d->node))) { }
    else {
        uint64_t base=whence==VFS_SEEK_SET ? 0 : whence==VFS_SEEK_CUR ? d->position : d->node->entry.size;
        uint64_t magnitude=off<0 ? (uint64_t)(-(off+1))+1 : (uint64_t)off;
        if (off<0 && magnitude>base) e=-FS_EINVAL;
        else if (off>=0 && magnitude>UINT64_MAX-base) e=-FS_EINVAL;
        else { cache_stream_cancel(&d->stream); d->position=off<0 ? base-magnitude : base+magnitude; *position=d->position; }
    }
    vfs_unlock(t->vfs); return e;
}
static int resize_file(struct vfs_table *t, int h, uint64_t size, bool dos) {
    int handled=0,net=vn_handle(t,h,3,0,0,0,size,0,&handled); if(handled) return net;
    uint32_t turn;
    int live=table_live(t); if (live) return live; /* sec-k03 */
    int admission=handle_lock_writer(t,h,&turn); if (admission) return admission; operation_tag(t->vfs,"truncate"); struct vfs_description *d=get(t,h);
    int e=!d ? -FS_EBADF : (d->node->generation!=t->vfs->generation[d->node->drive] || !vfs_identity_live(t->vfs,d->node->identity)) ? -FS_EIO : d->node->ro ? ro_handle(t->vfs,d->node) :
        !(d->access&VFS_WRITE) || (t->subject && !(d->granted&POLICY_WRITE)) ? -FS_EACCES : 0;
    if (d && d->node->ro && !e) {
        /* fx-bc-ntfsw: set the size of a file on a writable fs_ro volume. */
        e=VFS_IO(t->vfs,fs_ro_writable(d->node->ro));
        if (!e && (!(d->access&VFS_WRITE) || (t->subject && !(d->granted&POLICY_WRITE)))) e=-FS_EACCES;
        if (!e && size>UINT32_MAX) e=-FS_EFBIG;
        if (!e) {
            uint64_t old=d->node->ro_size,start=size<old ? size : old;
            e=table_range_check(t,d->node,d,start,size<old ? old-size : size-old,true);
        }
        if (!e) { e=VFS_IO(t->vfs,fs_ro_resize(d->node->ro,d->node->ro_id,size)); ro_node_refresh(t->vfs,d->node); }
        (void)dos; writer_unlock(t->vfs,turn); return e;
    }
    if (d && d->node->log_capacity && !e) e=-FS_EBUSY;
    if (!e) e=finish_shrink_locked(t,d);
    if (!e) {
        uint64_t old=d->node->entry.size,start=size<old ? size : old;
        e=table_range_check(t,d->node,d,start,size<old ? old-size : size-old,true);
    }
    if (!e) {
        struct fat_entry before=d->node->entry;
        if (size>UINT32_MAX) e=-FS_EFBIG;
        else if (dos && d->node->volume->dev->logical && size>d->node->entry.size) {
            /* FreeCOM preallocates with a seek plus a zero-byte write.
             * Whole-file replacement restarts a detached allocation after
             * journal pressure, leaking another chain on every retry.
             * Publish bounded extensions instead: the live entry owns each
             * completed prefix, and a retry resumes from its current size.
             * DOS does not initialize preallocated data sectors (K2043
             * dos_extend); only this VM's logical disk qualifies. */
            uint32_t limit=(uint32_t)d->node->volume->spc*512*FAT_TRANSACTION_CLUSTERS;
            while (!e && size>d->node->entry.size) {
                uint64_t end=(uint64_t)d->node->entry.size+limit;
                if (end>size) end=size;
                e=vfs_fat_transaction_locked(t->vfs,d->node->volume,(struct fat_transaction_args){
                    .op=FAT_TX_RESERVE,.entry=&d->node->entry,.capacity=(uint32_t)end});
            }
        } else if (dos && d->node->volume->dev->logical && size<d->node->entry.size) {
            e=VFS_IO_MODE(t->vfs,VFS_WINDOW_FREE,fat_dos_shrink(d->node->volume,&d->node->entry,&d->node->shrink,(uint32_t)size));
        } else if (!e) e=vfs_fat_transaction_locked(t->vfs,d->node->volume,(struct fat_transaction_args){.op=FAT_TX_TRUNCATE,.entry=&d->node->entry,.position=size});
        if (!e || memcmp(&before,&d->node->entry,sizeof(before)))
            vfs_description_changed_locked(t->vfs,d,d->node->volume); /* fx-dosclose */
        if (px_legacy_changed) px_legacy_changed(t->vfs,d->node->volume,&before,&d->node->entry,false);
    }
    writer_unlock(t->vfs,turn); return e;
}
int vfs_truncate(struct vfs_table *t, int h, uint64_t size) { return resize_file(t,h,size,false); }
int vfs_dos_resize(struct vfs_table *t, int h, uint64_t size) { return resize_file(t,h,size,true); }
int vfs_commit(struct vfs_table *t, int h) {
    int handled=0,net=vn_handle(t,h,2,0,0,0,0,0,&handled); if(handled) return net;
    int admission=handle_lock(t,h); if (admission) return admission; operation_tag(t->vfs,"commit"); struct vfs_description *d=get(t,h);
    int e=!d ? -FS_EBADF : (d->node->generation!=t->vfs->generation[d->node->drive] || !vfs_identity_live(t->vfs,d->node->identity)) ? -FS_EIO : d->node->ro ? ro_handle(t->vfs,d->node) : finish_shrink_locked(t,d);
    if (!e && !d->node->ro) {
        e=vfs_fat_transaction_locked(t->vfs,d->node->volume,(struct fat_transaction_args){.op=FAT_TX_COMMIT});
        vfs_description_committed_locked(t->vfs,d,d->node->volume,e);
    }
    else if (!e) e=VFS_IO(t->vfs,fs_ro_sync(d->node->ro)); /* fx-bc-ntfsw: no-op when read-only */
    vfs_unlock(t->vfs); return e;
}
int vfs_completion(struct vfs_table *t, int h, struct cache_completion *out) {
    if (!out) return -FS_EINVAL;
    int e=handle_lock(t,h); if (e) return e;
    struct vfs_description *d=get(t,h);
    if (!d) e=-FS_EBADF;
    else if (d->node->generation!=t->vfs->generation[d->node->drive] || !vfs_identity_live(t->vfs,d->node->identity)) e=-FS_EIO;
    else if (d->node->ro) e=d->node->ro->writable ? cache_completion(d->node->ro->cache,d->node->ro->dev,out) : -FS_EROFS;
    else e=cache_completion(d->node->volume->cache,d->node->volume->dev,out);
    vfs_unlock(t->vfs); return e;
}
int vfs_flush_volume_until(struct vfs *vfs, unsigned drive, const struct vfs_request *request) {
    if (drive>=26) return -FS_EINVAL;
    struct fs_request_scope scope;
    fs_request_enter(&scope,request ? request : fs_request_current());
    int e=vfs_admit(vfs,vfs_drive_mask(drive),request);
    if (e) { fs_request_leave(&scope); return e; }
    operation_tag(vfs,"commit");
    struct fat_volume *v=vfs->volumes[drive];
    if (v && !v->readonly) e=vfs_fat_transaction_locked(vfs,v,(struct fat_transaction_args){.op=FAT_TX_COMMIT});
    else if (!v && vfs->ro_volumes[drive]) e=VFS_IO(vfs,fs_ro_sync(vfs->ro_volumes[drive])); /* fx-bc-ntfsw */
    else if (!v) e=-FS_ENOENT;
    vfs_unlock(vfs); fs_request_leave(&scope); return e;
}
int vfs_flush_drive(struct vfs_table *t,unsigned drive) {
    return vfs_flush_volume_until(t->vfs,drive,t->request);
}
static int log_handle(struct vfs_table *t, int h, struct vfs_description **out) {
    struct vfs_description *d=get(t,h); *out=d;
    if (kernel_table(t)) return -FS_EACCES; /* sec-k03: kernel boot-log sink only */
    if (!d) return -FS_EBADF;
    if (d->node->ro) return -FS_EROFS;
    if (!(d->access&VFS_WRITE) || !(d->deny&VFS_DENY_WRITE)) return -FS_EACCES;
    return 0;
}
int vfs_log_reserve(struct vfs_table *t, int h, uint32_t capacity) {
    uint32_t turn;
    int admission=handle_lock_writer(t,h,&turn); if (admission) return admission; operation_tag(t->vfs,"log_reserve"); vfs_site_locked(t->vfs,"writer");
    struct vfs_description *d; int e=log_handle(t,h,&d);
    if (!e && (!capacity || (capacity&511) || d->node->log_capacity)) e=-FS_EINVAL;
    if (!e) {
        struct fat_entry before=d->node->entry;
        e=vfs_fat_transaction_locked(t->vfs,d->node->volume,(struct fat_transaction_args){.op=FAT_TX_TRUNCATE,.entry=&d->node->entry});
        if (!e) e=vfs_fat_transaction_locked(t->vfs,d->node->volume,(struct fat_transaction_args){.op=FAT_TX_TRUNCATE,.entry=&d->node->entry,.position=capacity});
        if (!e) {
            d->node->log_capacity=capacity; d->node->entry.size=0; d->position=0;
            e=vfs_fat_transaction_locked(t->vfs,d->node->volume,(struct fat_transaction_args){.op=FAT_TX_PUBLISH,.entry=&d->node->entry});
        }
        if (px_legacy_changed) px_legacy_changed(t->vfs,d->node->volume,&before,&d->node->entry,false);
    }
    writer_unlock(t->vfs,turn); return e;
}
int vfs_log_write(struct vfs_table *t, int h, const void *buf, size_t n, uint32_t size, size_t *done) {
    if (!done) return -FS_EINVAL; *done=0;
    int admission=handle_lock(t,h); if (admission) return admission; operation_tag(t->vfs,"log_write"); vfs_site_locked(t->vfs,"writer");
    struct vfs_description *d; int e=log_handle(t,h,&d);
    if (!e && (!d->node->log_capacity || size>d->node->log_capacity)) e=-FS_EINVAL;
    if (!e) {
        struct fat_entry before=d->node->entry;
        e=vfs_fat_transaction_locked(t->vfs,d->node->volume,(struct fat_transaction_args){.op=FAT_TX_LOG_WRITE,
            .entry=&d->node->entry,.cursor=&d->cursor,.capacity=d->node->log_capacity,.position=d->position,.data=buf,.size=n,.done=done});
        d->position+=*done;
        if (!e) d->node->entry.size=size;
        if (px_legacy_changed) px_legacy_changed(t->vfs,d->node->volume,&before,&d->node->entry,*done != 0);
    }
    vfs_unlock(t->vfs); return e;
}
int vfs_journal_read(struct vfs_table *t,int h,struct fat_cursor *cursor,uint32_t at,void *buf,size_t n,size_t *done) {
    if (!done) return -FS_EINVAL;
    *done=0;
    if (!buf || !cursor || n>UINT32_MAX-at) return -FS_EINVAL;
    int e=table_live(t); if (e) return e;
    struct vfs *v=t->vfs;
    e=vfs_admit(v,0,t->request); if (e) return e;
    struct vfs_description *d=get(t,h);
    if (!d) e=-FS_EBADF;
    else if (!(d->access&VFS_READ) || d->node->ro || d->node->volume->dev->logical ||
             (d->deny!=VFS_DENY_ALL && d->deny!=VFS_DENY_WRITE) ||
             (t->subject && !(d->granted&POLICY_READ))) e=-FS_EACCES;
    else if (d->node->generation!=v->generation[d->node->drive] || !vfs_identity_live(v,d->node->identity)) e=-FS_EIO;
    else e=table_range_check(t,d->node,d,at,n,false);
    if (e) { vfs_unlock(v); return e; }
    /* Append preserves every cluster and byte in this prefix. Copy the FAT
     * parser and entry, pin the description/mount, and use a private cursor.
     * Reader accounting still lets short native publication steps drain us. */
    struct fat_volume *vol=d->node->volume;
    struct fat_volume view=read_view(vol);
    struct fat_entry entry=d->node->entry;
    unsigned drive=d->node->drive; uint32_t generation=vol->dev->media_generation;
    bool busy=true; struct vfs_reader reader; reader_begin(v,&reader,drive,&busy,n);
    d->refs++; v->readers[drive]++;
    vfs_unlock(v);
    e=fat_read_cursor(&view,&entry,cursor,at,buf,n,done);
    (void)fs_lock_retake(&v->lock,VFS_WAIT_NAMESPACE);
    reader_end(v,&reader);
    if (vol->dev->media_generation!=generation || !vfs_identity_live(v,d->node->identity)) e=-FS_EIO;
    v->readers[drive]--; fs_event_wake(&v->volume_changed);
    /* Preserve the ordinary reader's confirmed corruption/quarantine gate.
     * A private parser must not silently lose its read-only diagnosis. */
    if (view.readonly_reason) {
        vfs_reserve_locked(v,1u<<drive);
        if (v->volumes[drive]==vol && vfs_identity_live(v,d->node->identity)) {
            vol->ro_reasons|=view.ro_reasons;
            fat_revoke_adopt(vol,&view);
        }
    }
    (void)release_description(v,d);
    fs_event_wake(&v->volume_changed); vfs_unlock(v); return e;
}
int vfs_journal_reserve(struct vfs_table *t,int h,uint32_t end) {
    int e=table_live(t); if (e) return e;
    uint32_t turn; e=handle_lock_writer(t,h,&turn); if (e) return e;
    struct vfs_description *d=get(t,h);
    if (!d) e=-FS_EBADF;
    else if (d->node->ro || d->node->volume->readonly) e=-FS_EROFS;
    else if (d->access!=(VFS_READ|VFS_WRITE) || d->deny!=VFS_DENY_ALL ||
             d->node->log_capacity || d->node->volume->dev->logical) e=-FS_EACCES;
    else if (d->node->generation!=t->vfs->generation[d->node->drive] ||
             !vfs_identity_live(t->vfs,d->node->identity)) e=-FS_EIO;
    else if (t->subject && !(d->granted&POLICY_WRITE)) e=-FS_EACCES;
    else if (!(e=table_range_check(t,d->node,d,0,end,true))) {
        struct fat_volume *vol=d->node->volume;
        uint32_t cb=(uint32_t)vol->spc*512;
        uint32_t live=((uint64_t)d->node->entry.size+cb-1)/cb;
        uint32_t limit=d->node->journal_limit>live ? d->node->journal_limit : live;
        uint32_t want=((uint64_t)end+cb-1)/cb;
        uint32_t extra=want>limit ? want-limit : 0;
        /* In-flight allocators are charged here too, before their FAT
         * images become visible. The short namespace turn owns all charges. */
        uint32_t available=vol->free_clusters>vol->capacity_reserved ? vol->free_clusters-vol->capacity_reserved : 0;
        if (extra>available) e=-FS_ENOSPC;
        else {
            vol->capacity_reserved+=extra; d->node->journal_reserved+=extra;
            d->node->journal_limit=want>limit ? want : limit;
        }
    }
    writer_unlock(t->vfs,turn); return e;
}
int vfs_journal_write(struct vfs_table *t,int h,uint32_t at,const void *buf,size_t n,size_t *done) {
    if (!done) return -FS_EINVAL;
    *done=0;
    if (!buf || !n || (at&511) || (n&511) || n>UINT32_MAX-at) return -FS_EINVAL;
    int live=table_live(t); if (live) return live;
    uint32_t turn;
    int admission=handle_lock_writer(t,h,&turn); if (admission) return admission;
    operation_tag(t->vfs,"journal_write");
    struct vfs_description *d=get(t,h);
    int e=!d ? -FS_EBADF : d->node->ro ? -FS_EROFS :
        d->access!=(VFS_READ|VFS_WRITE) || d->deny!=VFS_DENY_ALL ||
        d->node->log_capacity || d->node->volume->dev->logical ? -FS_EACCES : 0;
    if (!e && (d->node->generation!=t->vfs->generation[d->node->drive] ||
        !vfs_identity_live(t->vfs,d->node->identity))) e=-FS_EIO;
    if (!e && t->subject && !(d->granted&POLICY_WRITE)) e=-FS_EACCES;
    if (!e) e=table_range_check(t,d->node,d,at,n,true);
    if (!e) {
        cache_stream_cancel(&d->stream);
        struct fat_entry before=d->node->entry;
        uint32_t end=at+(uint32_t)n;
        if (end>d->node->entry.size) {
            uint32_t capacity=end<=UINT32_MAX-65535u ? (end+65535u)&~65535u : end;
            if (d->node->journal_limit && capacity>(uint64_t)d->node->journal_limit*d->node->volume->spc*512u)
                capacity=end;
            e=vfs_fat_transaction_locked(t->vfs,d->node->volume,(struct fat_transaction_args){
                .op=FAT_TX_EXTEND,.entry=&d->node->entry,.capacity=capacity,.capacity_claim=&d->node->journal_reserved});
            /* A nearly full disk can still have room for the actual record. */
            if (e==-FS_ENOSPC && capacity!=end) e=vfs_fat_transaction_locked(t->vfs,d->node->volume,
                (struct fat_transaction_args){.op=FAT_TX_EXTEND,.entry=&d->node->entry,.capacity=end,.capacity_claim=&d->node->journal_reserved});
        }
        if (!e) e=vfs_fat_transaction_locked(t->vfs,d->node->volume,(struct fat_transaction_args){
            .op=FAT_TX_LOG_WRITE,.entry=&d->node->entry,.cursor=&d->cursor,
            .capacity=d->node->entry.size,.position=at,.data=buf,.size=n,.done=done,.flag=true});
        if (px_legacy_changed) px_legacy_changed(t->vfs,d->node->volume,&before,&d->node->entry,*done!=0);
    }
    writer_unlock(t->vfs,turn); return e;
}
struct journal_reader { void (*read)(void *,uint32_t,void *,unsigned); void *arg; uint32_t base; };
static void journal_read(void *arg,uint32_t at,void *out,unsigned n) {
    struct journal_reader *r=arg; r->read(r->arg,r->base+at,out,n);
}
int vfs_journal_append(struct vfs_table *t,int h,uint32_t at,unsigned n,
                       void (*read_data)(void *,uint32_t,void *,unsigned),void *arg) {
    if (!read_data || !n || (at&511) || (n&511) || n>UINT32_MAX-at) return -FS_EINVAL;
    int e=table_live(t); if (e) return e;
    uint32_t turn; e=handle_lock_writer(t,h,&turn); if (e) return e;
    operation_tag(t->vfs,"journal_append");
    struct vfs_description *d=get(t,h);
    if (!d) e=-FS_EBADF;
    else if (d->node->ro) e=-FS_EROFS;
    else if (d->access!=(VFS_READ|VFS_WRITE) || d->deny!=VFS_DENY_ALL ||
             d->node->log_capacity || d->node->volume->dev->logical) e=-FS_EACCES;
    else if (d->node->generation!=t->vfs->generation[d->node->drive] ||
             !vfs_identity_live(t->vfs,d->node->identity)) e=-FS_EIO;
    else if (t->subject && !(d->granted&POLICY_WRITE)) e=-FS_EACCES;
    else if (at>d->node->entry.size) e=-FS_EINVAL;
    else e=table_range_check(t,d->node,d,at,n,true);
    if (!e) {
        /* At most one existing claim page (1024 clusters). Ordinary file
         * writes retain their 256-cluster steps and initialization rules. */
        unsigned limit=(unsigned)d->node->volume->spc*512u*1024u;
        cache_stream_cancel(&d->stream);
        for (unsigned sent=0;sent<n && !e;) {
            unsigned step=n-sent; if (step>limit) step=limit;
            size_t done=0;
            struct journal_reader reader={read_data,arg,sent};
            e=vfs_fat_transaction_locked(t->vfs,d->node->volume,(struct fat_transaction_args){
                .op=FAT_TX_WRITE,.entry=&d->node->entry,.cursor=&d->cursor,.position=at+sent,
                .size=step,.done=&done,.read_data=journal_read,.read_data_ctx=&reader,
                .capacity_claim=&d->node->journal_reserved});
            if (!e && done!=step) e=-FS_EIO;
            sent+=(unsigned)done;
        }
    }
    writer_unlock(t->vfs,turn); return e;
}
int vfs_log_publish(struct vfs_table *t, int h, bool finish) {
    uint32_t turn;
    int admission=handle_lock_writer(t,h,&turn); if (admission) return admission; operation_tag(t->vfs,"commit");
    vfs_site_locked(t->vfs,"writer");
    struct vfs_description *d; int e=log_handle(t,h,&d);
    if (!e && !d->node->log_capacity) e=-FS_EINVAL;
    if (!e) {
        struct fat_entry before=d->node->entry;
        e=vfs_fat_transaction_locked(t->vfs,d->node->volume,(struct fat_transaction_args){.op=FAT_TX_PUBLISH,.entry=&d->node->entry,.flag=finish});
        if (!e && finish) d->node->log_capacity=0;
        if (px_legacy_changed) px_legacy_changed(t->vfs,d->node->volume,&before,&d->node->entry,false);
    }
    writer_unlock(t->vfs,turn); return e;
}
/* f0-49 pagefile. Only the pager's exclusive VFS_DENY_ALL read/write handle
 * qualifies; each call holds one volume reservation for one bounded step.
 * Data is never read through the cache and live clusters never move. */
static int pagefile_handle(struct vfs_table *t, int h, struct vfs_description **out) {
    struct vfs_description *d=get(t,h); *out=d;
    if (kernel_table(t)) return -FS_EACCES; /* sec-k03: SYSTEM pagefile only */
    if (!d) return -FS_EBADF;
    if (d->node->ro || !d->node->volume) return -FS_EROFS;
    if ((d->access&(VFS_READ|VFS_WRITE))!=(VFS_READ|VFS_WRITE) || d->deny!=VFS_DENY_ALL ||
        d->node->log_capacity) return -FS_EACCES;
    if (d->node->generation!=t->vfs->generation[d->node->drive] || !vfs_identity_live(t->vfs,d->node->identity)) return -FS_EIO;
    return 0;
}
static int pagefile_extend(struct vfs_table *t, int h, uint32_t size, bool accepted, struct vfs_pagefile_cursor *carry) {
    uint32_t turn;
    int admission=handle_lock_writer(t,h,&turn); if (admission) return admission; operation_tag(t->vfs,"truncate");
    struct vfs_description *d; int e=pagefile_handle(t,h,&d);
    if (!e) {
        struct fat_entry before=d->node->entry;
        /* fx-pagergrow: a reservation only appends (fat.c extend finds the
         * tail, adopts an owned excess and links tail -> new chain; no link
         * of the existing chain changes), but it stamps a new chain
         * generation, which made the next vfs_pagefile_map walk the whole
         * file again: O(file) per extent. A cursor taken on this chain under
         * the writer turn moves to the new generation; any other change of
         * the chain (a trim, a failed step) still restarts the walk. */
        bool keep=carry && carry->first && carry->cluster && carry->first==before.first &&
                  carry->generation==before.chain_generation;
        t->vfs->io_file[d->node->drive]=d->node;
        if (size<d->node->entry.size) e=-FS_EINVAL;
        while (!e && size>d->node->entry.size) {
            uint64_t end=(uint64_t)d->node->entry.size+(uint32_t)d->node->volume->spc*512*FAT_TRANSACTION_CLUSTERS;
            if (end>size) end=size;
            e=vfs_fat_transaction_locked(t->vfs,d->node->volume,(struct fat_transaction_args){.op=FAT_TX_RESERVE,
                .entry=&d->node->entry,.capacity=(uint32_t)end,.flag=accepted,.reserve=t->pagefile_reserve});
        }
        if (!e && keep && d->node->entry.first==before.first) carry->generation=d->node->entry.chain_generation;
        t->vfs->io_file[d->node->drive]=0;
        if (px_legacy_changed) px_legacy_changed(t->vfs,d->node->volume,&before,&d->node->entry,!e);
    }
    writer_unlock(t->vfs,turn); return e;
}
int vfs_pagefile_extend(struct vfs_table *t, int h, uint32_t size) { return pagefile_extend(t,h,size,false,0); }
/* fx-pagergrow: the same reservation, accepted by the cache in ordered
 * stages (no durability barrier per transaction); vfs_pagefile_commit makes
 * everything accepted durable with one barrier before the pager publishes
 * or writes a slot of it. Boot 187 (T23): 64 durable 256 KiB steps of four
 * barriers each cost 0.54-1.0 s per 16 MiB extent. */
int vfs_pagefile_reserve(struct vfs_table *t, int h, uint32_t size, struct vfs_pagefile_cursor *carry)
{ return pagefile_extend(t,h,size,true,carry); }
int vfs_pagefile_commit(struct vfs_table *t, int h) {
    int admission=handle_lock(t,h); if (admission) return admission; operation_tag(t->vfs,"commit");
    struct vfs_description *d; int e=pagefile_handle(t,h,&d);
    if (!e) e=vfs_fat_transaction_locked(t->vfs,d->node->volume,
        (struct fat_transaction_args){.op=FAT_TX_COMMIT,.reserve=t->pagefile_reserve});
    vfs_unlock(t->vfs); return e;
}
/* Shorter length first, then the trailing link and chain release: a cut
 * leaves owned excess (reused by the next extension). Caller holds the
 * handle's writer turn and validated the description. */
static int trim_tail_locked(struct vfs_table *t, struct vfs_description *d, uint32_t size, struct fat_tx_reserve *reserve) {
    if (size>d->node->entry.size) return -FS_EINVAL;
    if (size==d->node->entry.size) return 0;
    struct fat_entry before=d->node->entry;
    d->node->entry.size=size;
    int e=vfs_fat_transaction_locked(t->vfs,d->node->volume,
        (struct fat_transaction_args){.op=FAT_TX_PUBLISH,.entry=&d->node->entry,.flag=true,.reserve=reserve});
    if (px_legacy_changed) px_legacy_changed(t->vfs,d->node->volume,&before,&d->node->entry,false);
    return e;
}
int vfs_pagefile_trim(struct vfs_table *t, int h, uint32_t size) {
    int live=table_live(t); if (live) return live;
    uint32_t turn;
    int admission=handle_lock_writer(t,h,&turn); if (admission) return admission; operation_tag(t->vfs,"truncate");
    struct vfs_description *d; int e=pagefile_handle(t,h,&d);
    if (!e) e=trim_tail_locked(t,d,size,t->pagefile_reserve);
    writer_unlock(t->vfs,turn); return e;
}
/* fx-acc12: the journal family's own trim (replay of dos_save_open cuts the
 * zero capacity vfs_journal_write leaves, or an uncommitted tail). Same
 * handle rules as vfs_journal_write: the deny-all read/write description of
 * any table, a subject-bound one with WRITE granted at open. The pagefile
 * primitives stay SYSTEM-only (pagefile_handle, sec-k03); routing a user's
 * journal through vfs_pagefile_trim refused every reopen of a desktop C: or
 * title store whose file had a tail (EACCES at the VM's desktop-c step). */
int vfs_journal_trim(struct vfs_table *t, int h, uint32_t size) {
    int live=table_live(t); if (live) return live;
    uint32_t turn;
    int admission=handle_lock_writer(t,h,&turn); if (admission) return admission; operation_tag(t->vfs,"truncate");
    struct vfs_description *d=get(t,h); int e=0;
    if (!d) e=-FS_EBADF;
    else if (d->node->ro || !d->node->volume) e=-FS_EROFS;
    else if ((d->access&(VFS_READ|VFS_WRITE))!=(VFS_READ|VFS_WRITE) || d->deny!=VFS_DENY_ALL ||
             d->node->log_capacity) e=-FS_EACCES;
    else if (d->node->generation!=t->vfs->generation[d->node->drive] ||
             !vfs_identity_live(t->vfs,d->node->identity)) e=-FS_EIO;
    else if (t->subject && !(d->granted&POLICY_WRITE)) e=-FS_EACCES;
    if (!e) e=trim_tail_locked(t,d,size,0);
    writer_unlock(t->vfs,turn); return e;
}
static bool pagefile_end(const struct fat_volume *v, uint32_t n) {
    uint32_t mask=v->type==12 ? 0xfffu : v->type==16 ? 0xffffu : 0x0fffffffu;
    return (n&mask)>=mask-7;
}
/* origin: the volume's first sector in the units the caller addresses
 * (v->start on its own device for the pager; fat_layout_base(v), the whole
 * physical disk, for vfs_physical_map). */
static int pagefile_walk(struct fat_volume *v, const struct fat_entry *entry, struct vfs_pagefile_cursor *c,
                         uint32_t index, uint32_t count, struct vfs_pagefile_run *runs, unsigned max,
                         unsigned *used, uint32_t *mapped, uint64_t origin) {
    /* f0-49b: same rules as the f3-51c file cursors. A pair taken under an
     * older chain generation may name a cluster a trim released (and another
     * file then took): restart from the first cluster instead. */
    if (c->first!=entry->first || c->generation!=entry->chain_generation || c->index>index || !c->cluster) {
        c->generation=entry->chain_generation; c->first=entry->first; c->cluster=entry->first; c->index=0;
    }
    uint32_t work=0;
    while (c->index<index) {
        if (work++>=PAGEFILE_MAP_WORK) return 0; /* bounded step, resumable */
        uint32_t next; int e=fat_get_cluster(v,c->cluster,&next); if (e) return e;
        if (pagefile_end(v,next) || next<2 || next>=v->clusters+2) return -FS_EIO;
        c->cluster=next; c->index++;
    }
    while (*mapped<count && work++<PAGEFILE_MAP_WORK) {
        if (c->cluster<2 || c->cluster>=v->clusters+2) return -FS_EIO;
        uint64_t lba=origin+v->data_sector+(uint64_t)(c->cluster-2)*v->spc;
        struct vfs_pagefile_run *r=*used ? &runs[*used-1] : 0;
        if (r && r->lba+r->sectors==lba && r->sectors<=UINT32_MAX-v->spc) r->sectors+=v->spc;
        else {
            if (*used==max) return 0; /* caller supplies another run array */
            runs[(*used)++]=(struct vfs_pagefile_run){.lba=lba,.sectors=v->spc};
        }
        (*mapped)++;
        uint32_t next; int e=fat_get_cluster(v,c->cluster,&next); if (e) return e;
        /* fx-pagergrow: the cursor stays on the last cluster, where the next
         * extent's walk continues once a reservation appended to it. */
        if (pagefile_end(v,next)) return *mapped<count ? -FS_EIO : 0;
        c->cluster=next; c->index++;
    }
    return 0;
}
int vfs_pagefile_map(struct vfs_table *t, int h, struct vfs_pagefile_cursor *c, uint32_t index,
                     uint32_t count, struct vfs_pagefile_run *runs, unsigned max, unsigned *used,
                     uint32_t *mapped, uint32_t *cluster_bytes) {
    if (!c || !runs || !max || !used || !mapped || *used>max) return -FS_EINVAL;
    *mapped=0;
    int admission=handle_lock(t,h); if (admission) return admission;
    struct vfs_description *d; int e=pagefile_handle(t,h,&d);
    if (!e) {
        struct fat_volume *v=d->node->volume;
        if (cluster_bytes) *cluster_bytes=(uint32_t)v->spc*512;
        uint32_t cb=(uint32_t)v->spc*512;
        /* The last owned FAT cluster can contain a partial pagefile tail.
         * The caller clips returned physical runs to the logical byte limit. */
        uint32_t clusters=d->node->entry.size/cb+(d->node->entry.size%cb!=0);
        if (!d->node->entry.first || index>clusters || count>clusters-index) e=-FS_EINVAL;
        /* The manager supplies runs from its transaction reserve. The
         * walk reads the live chain directly, without a FAT transaction. */
        else e=VFS_IO(t->vfs,pagefile_walk(v,&d->node->entry,c,index,count,runs,max,used,mapped,v->start));
    }
    if (e) *c=(struct vfs_pagefile_cursor){0}; /* I/O, corruption or a lost handle */
    vfs_unlock(t->vfs); return e;
}
/* fx-gap61 DOS-9: whole-disk (BIOS INT 13h) sector runs of a regular file
 * this table holds open for reading while denying writes, so its chain
 * cannot change: the CiukiDOS mode image that the real-mode CIUKIDSK.SYS
 * driver addresses after the native system has shut down. Bounded and
 * resumable like vfs_pagefile_map; any subject-bound table may map its
 * own handle (reading the sectors needs no more than the open granted). */
int vfs_physical_map(struct vfs_table *t, int h, struct vfs_pagefile_cursor *c, uint32_t index,
                     uint32_t count, struct vfs_pagefile_run *runs, unsigned max, unsigned *used,
                     uint32_t *mapped, uint32_t *cluster_bytes) {
    if (!c || !runs || !max || !used || !mapped || *used>max) return -FS_EINVAL;
    *mapped=0;
    int admission=handle_lock(t,h); if (admission) return admission;
    struct vfs_description *d=get(t,h); int e=0;
    if (!d) e=-FS_EBADF;
    else if (d->node->ro || !d->node->volume) e=-FS_EROFS;
    else if (!(d->access&VFS_READ) || (d->deny!=VFS_DENY_WRITE && d->deny!=VFS_DENY_ALL) || d->node->log_capacity) e=-FS_EACCES;
    else if (d->node->generation!=t->vfs->generation[d->node->drive] || !vfs_identity_live(t->vfs,d->node->identity)) e=-FS_EIO;
    if (!e) {
        struct fat_volume *v=d->node->volume;
        uint32_t cb=(uint32_t)v->spc*512;
        if (cluster_bytes) *cluster_bytes=cb;
        uint32_t clusters=d->node->entry.size/cb+(d->node->entry.size%cb!=0);
        uint64_t origin=fat_layout_base(v);
        if (origin==UINT64_MAX) e=-FS_EIO;
        else if (!d->node->entry.first || index>clusters || count>clusters-index) e=-FS_EINVAL;
        else e=VFS_IO(t->vfs,pagefile_walk(v,&d->node->entry,c,index,count,runs,max,used,mapped,origin));
    }
    if (e) *c=(struct vfs_pagefile_cursor){0};
    vfs_unlock(t->vfs); return e;
}
/* fx-gap61 self-test: one whole-disk sector of the handle's own volume, read
 * from its device below every cache: what a real-mode reader of that LBA
 * gets. The same handle rule as vfs_physical_map. */
int vfs_physical_read(struct vfs_table *t, int h, uint64_t lba, void *sector) {
    if (!sector) return -FS_EINVAL;
    int admission=handle_lock(t,h); if (admission) return admission;
    struct vfs_description *d=get(t,h); int e=0;
    if (!d) e=-FS_EBADF;
    else if (d->node->ro || !d->node->volume) e=-FS_EROFS;
    else if (!(d->access&VFS_READ) || (d->deny!=VFS_DENY_WRITE && d->deny!=VFS_DENY_ALL)) e=-FS_EACCES;
    if (!e) {
        struct fat_volume *v=d->node->volume;
        uint64_t origin=fat_layout_base(v);
        if (origin==UINT64_MAX) e=-FS_EIO;
        else if (lba<origin || lba-origin>=v->sectors) e=-FS_EINVAL;
        else e=VFS_IO(t->vfs,blkdev_read(v->dev,lba-origin+v->start,1,sector));
    }
    vfs_unlock(t->vfs); return e;
}
static int stat_path(struct vfs_table *t, const char *path, struct fat_entry *out);
/* fx-ntfsreparse: a name operation reports a final link itself (GetFileAttributes, INT 21h 4300h). */
int vfs_stat(struct vfs_table *t, const char *path, struct fat_entry *out) {
    char *link; int e = reparse_rewrite(t, path, false, &link); if (e) return e;
    e = stat_path(t, link ? link : path, out);
    if (link) fs_free(link);
    return e;
}
static int stat_path(struct vfs_table *t, const char *path, struct fat_entry *out) {
    int handled=0,net=vn_stat_mutate(t,path,0,5,out,&handled); if(handled) return net;
    int ro=ro_target(t,path); if (ro<0) return ro;
    struct vfs_policy_target grant; /* sec-k03: READ through the subject's resolver */
    if (ro) {
        int admission=path_lock(t,path,0,0); if (admission) return admission; operation_tag(t->vfs,"stat"); struct fs_ro_node n; unsigned d;
        int e=table_authorize(t,path,VFS_POLICY_ENTRY,POLICY_READ,&grant);
        if (!e) { e=ro_path(t,path,&d,&n,0); if (e==-FS_EOPNOTSUPP) e=ro_leaf_entry(t,path,&d,&n); } /* fx-ntfsbeta */
        if (!e && n.size>UINT32_MAX) e=-FS_EFBIG;
        if (!e) ro_entry(&n,out); vfs_unlock(t->vfs); return e;
    }
    int admission=path_lock_op(t,path,0,0,"stat"); if (admission) return admission; struct resolved r; int e;
    for (unsigned attempt=0;;attempt++) {
        e=table_authorize(t,path,0,POLICY_READ,&grant);
        if (!e) e=lookup(t,path,&r,out);
        if (!e && !target_matches(t,&grant,t->vfs->volumes[r.drive],out,0)) e=-FS_EAGAIN;
        /* Kernel tables keep the legacy result unchanged (no retry). */
        if (e!=-FS_EAGAIN || !t->subject) break;
        if (attempt+1==TABLE_ATTEMPTS) { e=-FS_EBUSY; break; }
    }
    if (!e) { struct vfs_node *n=node_find(t->vfs,t->vfs->volumes[r.drive],out); if (n) *out=n->entry; }
    vfs_unlock(t->vfs); return e;
}
static __attribute__((noinline)) int ro_metadata(struct vfs_table *t, const char *path, int attr, const struct fat_times *times, unsigned mask) {
    int admission=path_lock(t,path,0,0); if (admission) return admission; operation_tag(t->vfs,"attrib");
    struct vfs_policy_target grant; struct fs_ro_node n; unsigned d=26;
    /* fx-ntfsreparse review F5: the link itself, as ro_remove resolves it. */
    int e=table_authorize(t,path,VFS_POLICY_ENTRY,POLICY_META,&grant);
    if (!e) { e=ro_path(t,path,&d,&n,0); if (e==-FS_EOPNOTSUPP) e=ro_leaf_entry(t,path,&d,&n); }
    if (!e && n.id==n.parent && n.name[0]=='/' && !n.name[1]) e=-FS_EACCES; /* the root */
    if (!e) e=VFS_IO(t->vfs,fs_ro_writable(t->vfs->ro_volumes[d]));
    if (!e && attr>=0) {
        if ((attr&FAT_ATTR_DIR) != (n.attr&FS_RO_DIRECTORY) || (attr&FAT_ATTR_VOLUME)) e=-FS_EACCES;
        else e=VFS_IO(t->vfs,fs_ro_set_attr(t->vfs->ro_volumes[d],n.id,(uint8_t)(attr&0x27)));
    }
    if (!e && times) e=VFS_IO(t->vfs,fs_ro_set_times(t->vfs->ro_volumes[d],n.id,
        mask&VFS_TIME_CREATE ? ro_filetime(times->create_date,times->create_time,times->create_tenths) : 0,
        mask&VFS_TIME_ACCESS ? ro_filetime(times->access_date,0,0) : 0,
        mask&VFS_TIME_WRITE ? ro_filetime(times->write_date,times->write_time,0) : 0));
    if (!e) for (unsigned i=0;i<VFS_NODES;i++) {
        struct vfs_node *o=&t->vfs->nodes[i];
        if (o->refs && o->ro==t->vfs->ro_volumes[d] && o->ro_id==n.id) { ro_node_refresh(t->vfs,o); break; }
    }
    vfs_unlock(t->vfs); return e;
}
static int metadata_path(struct vfs_table *t, const char *path, int attr, const struct fat_times *times, unsigned mask);
static int metadata(struct vfs_table *t, const char *path, int attr, const struct fat_times *times, unsigned mask) {
    char *link; int e = reparse_rewrite(t, path, false, &link); if (e) return e; /* fx-ntfsreparse */
    e = metadata_path(t, link ? link : path, attr, times, mask);
    if (link) fs_free(link);
    return e;
}
static int metadata_path(struct vfs_table *t, const char *path, int attr, const struct fat_times *times, unsigned mask) {
    int handled=0,net=vn_metadata(t,path,attr,times,mask,&handled); if(handled) return net;
    int ro=ro_target(t,path); if (ro<0) return ro;
    if (ro) return ro_metadata(t,path,attr,times,mask);
    uint32_t turn; int admission=path_lock_writer(t,path,0,0,&turn); if (admission) return admission; operation_tag(t->vfs,"attrib"); struct resolved r; struct fat_entry ent;
    struct vfs_policy_target grant; /* sec-k03: MODIFY_METADATA, FAT RO clear included */
    int e=table_authorize(t,path,0,POLICY_META,&grant);
    if (!e) e=lookup(t,path,&r,&ent);
    if (!e && ent.index==UINT32_MAX) e=-FS_EACCES;
    if (!e && !target_matches(t,&grant,t->vfs->volumes[r.drive],&ent,0)) e=-FS_EBUSY;
    if (!e) {
        struct fat_volume *vol=t->vfs->volumes[r.drive]; struct vfs_node *n=node_find(t->vfs,vol,&ent);
        if (n) ent=n->entry;
        struct fat_entry before=ent;
        /* fx-bc-nw4: fields outside mask keep the entry's values. */
        struct fat_times merged=ent.times;
        if (times) {
            if (mask&VFS_TIME_CREATE) { merged.create_date=times->create_date; merged.create_time=times->create_time; merged.create_tenths=times->create_tenths; }
            if (mask&VFS_TIME_ACCESS) merged.access_date=times->access_date;
            if (mask&VFS_TIME_WRITE) { merged.write_date=times->write_date; merged.write_time=times->write_time; }
        }
        e=vfs_fat_transaction_locked(t->vfs,vol,(struct fat_transaction_args){.op=FAT_TX_SET_METADATA,
            .entry=&ent,.attr=attr<0 ? ent.attr : (uint8_t)attr,.times=times ? &merged : 0,.borrowed=true});
        if (!e && px_legacy_changed) px_legacy_changed(t->vfs,vol,&before,&ent,false);
        if (!e && n) n->entry=ent;
    }
    writer_unlock(t->vfs,turn); return e;
}
int vfs_attrib(struct vfs_table *t, const char *p, uint8_t attr) { return metadata(t,p,attr,0,0); }
int vfs_times(struct vfs_table *t, const char *p, const struct fat_times *times) { return times ? metadata(t,p,-1,times,VFS_TIME_ALL) : -FS_EINVAL; }
int vfs_set_times(struct vfs_table *t, const char *p, const struct fat_times *times, unsigned mask)
{ return times && mask && !(mask&~VFS_TIME_ALL) && (!(mask&VFS_TIME_CREATE) || times->create_tenths<=199) ? metadata(t,p,-1,times,mask) : -FS_EINVAL; }
bool vfs_dos_match(const char *pattern,const char *name) {
    uint16_t mask[11],text[11];
    for (unsigned i=0;i<11;i++) mask[i]=text[i]=' ';
    unsigned at=0; bool extension=false,star=false;
    while (*pattern) {
        uint16_t ch; if (path_decode(&pattern,&ch)) return false;
        if (ch=='.') { at=8; extension=true; continue; }
        unsigned end=extension ? 11 : 8;
        if (ch=='*') {
            while (at<end) mask[at++]='?'; star=true;
            while (*pattern && *pattern!='.') { uint16_t skip; if (path_decode(&pattern,&skip)) return false; }
        } else { if (at>=end) return false; mask[at++]=path_upper(ch); }
    }
    if (star && !extension) for (unsigned i=8;i<11;i++) mask[i]='?';
    at=0; extension=false;
    while (*name) {
        uint16_t ch; if (path_decode(&name,&ch)) return false;
        if (ch=='.') { at=8; extension=true; continue; }
        if (at>=(extension ? 11u : 8u)) return false;
        text[at++]=path_upper(ch);
    }
    for (unsigned i=0;i<11;i++) if (mask[i]!='?' && mask[i]!=text[i]) return false;
    return true;
}
/* Root compatibility views and nested machine views follow physical entries,
 * using the same child/shadow rules as native getdents (fx-layoutfind). */
#define FIND_VIEW_BASE 0xffff0000u
static const struct nl_namespace *find_views(struct vfs_table *t,const struct vfs_find *f) {
    if (!f->view_parent[0] || !native_layout_views || !nl_namespace_root_view || !nl_namespace_root_target ||
        !nl_namespace_root_hidden || !nl_namespace_child_view || !nl_namespace_child_hidden) return 0;
    return native_layout_views(t->vfs,f->drive);
}
static __attribute__((noinline)) int find_view_alias(const char *leaf,struct fat_entry *ent) {
    /* An unchanged leaf keeps its actual backing SFN (including ~2 etc.). */
    if (path_equal(leaf,ent->name)) return 0;
    uint16_t units[256]; unsigned count; uint8_t basis[11];
    int e=path_to_ucs2(leaf,units,256,&count); if (e) return e;
    int lossy=fat_alias_basis(units,count,basis); if (lossy<0) return lossy;
    unsigned base=8; while (base && basis[base-1]==' ') base--;
    if (lossy) { if (base>6) base=6; basis[base++]='~'; basis[base++]='1'; }
    unsigned n=0;
    for (unsigned i=0;i<base;i++) units[n++]=path_from_cp437(basis[i]==5 && !i ? 0xe5 : basis[i]);
    if (basis[8]!=' ') {
        units[n++]='.';
        for (unsigned i=8;i<11 && basis[i]!=' ';i++) units[n++]=path_from_cp437(basis[i]);
    }
    return path_from_ucs2(units,n,ent->alias,sizeof(ent->alias));
}
/* The freestanding kernel has no strchr. */
static bool find_pattern_wild(const char *p)
{
    for (; *p; p++) if (*p=='*' || *p=='?') return true;
    return false;
}
static __attribute__((noinline)) int find_view(struct vfs_table *t,struct vfs_find *f,const struct nl_namespace *views,struct fat_entry *ent) {
    struct fat_volume *vol=t->vfs->volumes[f->drive];
    for (;;) {
        unsigned index=f->cursor-FIND_VIEW_BASE;
        const char *target=0,*leaf=0; bool root_view=f->view_parent[1]==0;
        if (f->cursor!=UINT32_MAX) {
            if (root_view) {
                if (nl_namespace_root_entry) leaf=nl_namespace_root_entry(views,index,!f->wildcard,&target);
                else { leaf=nl_namespace_root_view(views,index); target=nl_namespace_root_target(views,index); }
            }
            else leaf=nl_namespace_child_view(views,f->view_parent,index,&target);
        }
        if (!leaf || !target) { f->cursor=UINT32_MAX; return -FS_ENOENT; }
        f->cursor++;
        if (f->wildcard && nl_namespace_entry_kind &&
            nl_namespace_entry_kind(views,f->view_parent,leaf)==NL_NS_DATA) continue;
        uint32_t dir=vol->type==32 ? vol->root : 0; int e=0; const char *s=target+1;
        while (*s && !e) {
            char name[FS_NAME_BYTES]; unsigned n=0;
            while (*s && *s!='/') { if (n+1>=sizeof(name)) { e=-FS_ENAMETOOLONG; break; } name[n++]=*s++; }
            name[n]=0; if (e) break;
            e=vfs_dir_step_locked(t->vfs,vol,dir,name,0,ent,false);
            if (!e && (*s || root_view) && !(ent->attr&FAT_ATTR_DIR)) e=-FS_ENOTDIR;
            if (!e) dir=ent->first;
            if (*s) s++;
        }
        if (e==-FS_ENOENT || e==-FS_ENOTDIR) continue; /* a view without its backing directory is not listed */
        if (e) return e;
        /* Keep the target's metadata and present it under the view's leaf. */
        size_t k=strlen(leaf); if (k>=sizeof(ent->name)) continue;
        e=find_view_alias(leaf,ent); if (e) return e;
        memcpy(ent->name,leaf,k+1);
        if ((f->attr_mask&VFS_FIND_DOS) && (f->attr_mask&0x3f)==FAT_ATTR_VOLUME) continue;
        if (ent->attr & (FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM|FAT_ATTR_DIR) & ~f->attr_mask) continue;
        if ((f->attr_mask&VFS_FIND_DOS) ? vfs_dos_match(f->pattern,ent->alias) :
            (path_wildcard(f->pattern,ent->name) || path_wildcard(f->pattern,ent->alias))) { f->namespace_view=true; return 0; }
    }
}
/* An exact Win32 first search compares the same two names as FAT lookup.
 * Authorization and parent resolution precede every probe. Cache only raw
 * directory results, never a grant or a layout decision. Keep these out
 * of the ordinary lookup cache (whose transactions also validate ancestry). */
static int find_exact(struct vfs_table *t,struct vfs_find *f,struct fat_entry *ent,struct fat_dir_hint *hint) {
    struct vfs *v=t->vfs;
    struct fat_volume *vol=v->volumes[f->drive];
    struct vfs_lookup_cache *c=vol->dev->logical || vol->dev->quarantined ? 0 : lookup_cache(v);
    if (c) for (unsigned i=0;i<2;i++) {
        struct vfs_cached_name *p=c->find[i];
        if (!p || p->parent!=f->directory || !cached_volume(v,f->drive,p->volume,p->sequence,p->generation,p->media,p->epoch)
            || !path_equal(p->name,f->pattern)) continue;
        v->name_cache_hits++;
        if (i) return -FS_ENOENT;
        *ent=p->entry;
        return 0;
    }
    uint64_t sequence=vol->mutation_sequence, epoch=v->lookup_epoch;
    uint32_t media=vol->dev->media_generation;
    int e=vfs_dir_walk_locked(v,vol,f->directory,f->pattern,0,ent,false,hint);
    if (!c || (e && e!=-FS_ENOENT) || !cached_volume(v,f->drive,vol,sequence,f->generation,media,epoch)) return e;
    unsigned i=e!=0;
    struct vfs_cached_name *p=c->find[i];
    if (!p) {
        p=fs_alloc(sizeof(*p)); if (!p) return e;
        p->name=fs_alloc(FS_NAME_BYTES);
        if (!p->name) { fs_free(p); return e; }
        c->find[i]=p;
    }
    p->volume=vol; p->sequence=sequence; p->epoch=epoch; p->media=media;
    p->generation=f->generation; p->parent=f->directory;
    memcpy(p->name,f->pattern,strlen(f->pattern)+1);
    if (!e) p->entry=*ent;
    return e;
}
/* hint: optional retained walk position (vfs_find_next_at); 0 walks the
 * directory's chain from its first cluster to the cursor on every call. */
static int find_next(struct vfs_table *t, struct vfs_find *f, struct fat_entry *ent, struct fat_dir_hint *hint) {
    f->namespace_view=false;
    if (f->ro) {
        if (f->drive>=26 || f->generation!=t->vfs->generation[f->drive]) return -FS_EIO;
        int e=vfs_ro_check_locked(t->vfs,f->drive); if (e) return e;
        struct fs_ro_node n;
        while (!(e=VFS_IO(t->vfs,fs_ro_next(t->vfs->ro_volumes[f->drive],f->ro_directory,&f->cursor,&n)))) {
            if (n.attr & (2|4|16) & ~f->attr_mask) continue;
            if (!(f->attr_mask&VFS_FIND_LFN) && (f->attr_mask&0x3f)==FAT_ATTR_VOLUME) continue;
            if ((f->attr_mask&VFS_FIND_DOS) ? vfs_dos_match(f->pattern,n.alias) : (path_wildcard(f->pattern,n.name) || path_wildcard(f->pattern,n.alias))) {
                if (n.size>UINT32_MAX) return -FS_EFBIG; ro_entry(&n,ent); return 0;
            }
        }
        if (e==-FS_EIO) vfs_ro_check_locked(t->vfs,f->drive); return e;
    }

    if (f->drive>=26 || !t->vfs->volumes[f->drive] || f->generation!=t->vfs->generation[f->drive]) return -FS_EIO;
    int e=-FS_ENOENT;
    const struct nl_namespace *views=find_views(t,f);
    while (f->cursor<FIND_VIEW_BASE) {
        if (!f->cursor && f->attr_mask==0x37 && !f->wildcard && !find_pattern_wild(f->pattern)) {
            e=find_exact(t,f,ent,hint);
            if (!e) f->cursor=ent->index+1; /* short slot, after all LFN slots */
        } else e=vfs_dir_walk_locked(t->vfs,t->vfs->volumes[f->drive],f->directory,0,&f->cursor,ent,
                                     (f->attr_mask&(VFS_FIND_DOS|VFS_FIND_LFN))!=0,hint);
        if (e) break;
        if (views && !(ent->attr&FAT_ATTR_VOLUME) &&
            (!f->view_parent[1] ? nl_namespace_root_hidden(views,ent->name) :
             nl_namespace_child_hidden(views,f->view_parent,ent->name))) continue;
        unsigned kind=views && nl_namespace_entry_kind ? nl_namespace_entry_kind(views,f->view_parent,ent->name) : 0;
        if (kind==NL_NS_DATA && f->wildcard) continue;
        f->namespace_view=kind!=0;
        if ((f->attr_mask&VFS_FIND_DOS) && ((f->attr_mask&0x3f)==FAT_ATTR_VOLUME ? !(ent->attr&FAT_ATTR_VOLUME) : (ent->attr&FAT_ATTR_VOLUME)!=0)) continue;
        if ((f->attr_mask&VFS_FIND_LFN) && (ent->attr&FAT_ATTR_VOLUME) && !(f->attr_mask&FAT_ATTR_VOLUME)) continue;
        if (ent->attr & (FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM|FAT_ATTR_DIR) & ~f->attr_mask) continue;
        if ((f->attr_mask&VFS_FIND_DOS) && !(ent->attr&FAT_ATTR_VOLUME)) {
            if (vfs_dos_match(f->pattern,ent->alias)) return 0;
        } else if (path_wildcard(f->pattern,ent->name) || path_wildcard(f->pattern,ent->alias)) return 0;
    }
    if (!views || e!=-FS_ENOENT) return e;
    if (f->cursor<FIND_VIEW_BASE) f->cursor=FIND_VIEW_BASE;
    return find_view(t,f,views,ent);
}
/* Expand physical aliases as native node paths do, so a search through e.g.
 * Shared/DOCUME~1 has the same children as Shared/Documents. */
static __attribute__((noinline)) int find_view_parent(struct vfs_table *t,unsigned drive,const char *full,struct vfs_find *f) {
    struct fat_volume *vol=t->vfs->volumes[drive]; uint32_t dir=root(vol);
    const char *p=full+1; size_t used=1; memcpy(f->view_parent,"/",2);
    while (*p) {
        char name[FS_NAME_BYTES]; size_t n=0;
        while (*p && *p!='/') name[n++]=*p++;
        name[n]=0; struct fat_entry ent;
        int e=vfs_dir_step_locked(t->vfs,vol,dir,name,0,&ent,false); if (e) return e;
        if (!(ent.attr&FAT_ATTR_DIR)) return -FS_ENOTDIR;
        n=strlen(ent.name);
        if (used+n+(used>1)>=sizeof(f->view_parent)) { f->view_parent[0]=0; return 0; }
        if (used>1) f->view_parent[used++]='/';
        memcpy(f->view_parent+used,ent.name,n+1); used+=n; dir=ent.first;
        if (*p) p++;
    }
    return dir==f->directory ? 0 : -FS_EBUSY;
}
/* The directory a search runs in. On a layout-1 volume the pattern's own
 * leaf is not a view to substitute ("C:\WINDOWS" searches C:\ for WINDOWS,
 * "C:\WINDOWS\*.INI" searches the view's backing directory): only the
 * parent is resolved, exactly as the search was authorized. */
static __attribute__((noinline)) int find_parent(struct vfs_table *t,const char *p,struct resolved *r,struct vfs_find *f) {
    unsigned d=t->vfs->default_drive;
    if (p[0] && p[1]==':') d=(unsigned)(path_upper((uint8_t)p[0])-'A');
    if (d>=26 || !native_layout_views || !native_layout_views(t->vfs,d)) return resolve(t,p,r);
    char parent[FS_PATH_BYTES]; size_t n=strlen(p); if (n>=sizeof(parent)) return -FS_ENAMETOOLONG;
    memcpy(parent,p,n+1); char *leaf=parent;
    for (char *a=parent;*a;a++) if (*a=='/' || *a=='\\' || *a==':') leaf=a+1;
    size_t k=strlen(leaf); if (!k || k>=sizeof(r->name)) return k ? -FS_ENAMETOOLONG : -FS_EINVAL;
    char name[FS_NAME_BYTES]; memcpy(name,leaf,k+1);
    if (leaf==parent) memcpy(parent,".",2);
    else if (leaf[-1]==':') { leaf[0]='.'; leaf[1]=0; }
    else if (leaf-1==parent || (leaf-1==parent+2 && parent[1]==':')) *leaf=0;
    else leaf[-1]=0;
    struct fat_entry directory; int e=lookup(t,parent,r,&directory); if (e) return e;
    if (!(directory.attr&FAT_ATTR_DIR)) return -FS_ENOTDIR;
    /* View parents are bounded by NL_NS_PATH in the shared child helpers.
     * A longer ordinary directory can have no such children. */
    char full[FS_PATH_BYTES]; unsigned drive; e=normalize(t,parent,&drive,full); if (e) return e;
    f->directory=directory.first; e=find_view_parent(t,drive,full,f); if (e) return e;
    r->parent=directory.first; memcpy(r->name,name,k+1);
    return 0;
}
static __attribute__((noinline)) int find_first_path(struct vfs_table *t,const char *p,uint8_t mask,const char *original_leaf,struct vfs_find *f,struct fat_entry *ent,struct fat_dir_hint *hint);
/* fx-ntfsreparse: the folder of a search follows links; the pattern (a
 * name that is a link included) is the link itself (FindFirstFile). */
static int find_first_scan(struct vfs_table *t,const char *p,uint8_t mask,const char *original_leaf,struct vfs_find *f,struct fat_entry *ent,struct fat_dir_hint *hint) {
    char *link; int e = reparse_rewrite(t, p, false, &link); if (e) return e;
    e = find_first_path(t, link ? link : p, mask, original_leaf, f, ent, hint);
    if (link) fs_free(link);
    return e;
}
static __attribute__((noinline)) int find_first_path(struct vfs_table *t,const char *p,uint8_t mask,const char *original_leaf,struct vfs_find *f,struct fat_entry *ent,struct fat_dir_hint *hint) {
    if (hint) *hint=(struct fat_dir_hint){0};
    f->network=false; int handled=0,net=vn_find_first(t,p,mask,f,ent,&handled); if(handled) return net;
    int ro=ro_target(t,p); if (ro<0) return ro;
    if (ro) {
        int admission=path_lock(t,p,0,0); if (admission) return admission; operation_tag(t->vfs,"find"); char parent[FS_PATH_BYTES];
        size_t n=strlen(p); int e=0; if (n>=sizeof(parent)) e=-FS_ENAMETOOLONG;
        if (!e) {
            memcpy(parent,p,n+1); char *leaf=parent;
            for (char *a=parent; *a; a++) if (*a=='/' || *a=='\\' || *a==':') leaf=a+1;
            if (strlen(leaf)>=sizeof(f->pattern)) { vfs_unlock(t->vfs); return -FS_ENAMETOOLONG; }
            memset(f,0,sizeof(*f)); memcpy(f->pattern,leaf,strlen(leaf)+1);
            if (leaf==parent) memcpy(parent,".",2); else if (leaf-parent==3 && parent[1]==':') *leaf=0; else leaf[-1]=0;
            struct vfs_policy_target grant; /* sec-k03 */
            struct fs_ro_node dir; e=table_authorize(t,p,VFS_POLICY_DIRECTORY,POLICY_READ,&grant);
            if (!e) e=ro_path(t,parent,&f->drive,&dir,0);
            if (!e) { f->ro=true; f->ro_directory=dir.id; f->generation=t->vfs->generation[f->drive]; f->attr_mask=mask;
                f->wildcard=find_pattern_wild(original_leaf?original_leaf:f->pattern); e=find_next(t,f,ent,0); }
        }
        vfs_unlock(t->vfs); return e;
    }

    int admission=path_lock_op(t,p,0,0,"find"); if (admission) return admission; struct resolved r;
    /* sec-k03: enumeration needs READ on the actual directory; the open
     * search then behaves as a retained directory description. */
    struct vfs_policy_target grant;
    int e=table_authorize(t,p,VFS_POLICY_DIRECTORY,POLICY_READ,&grant);
    if (!e) { memset(f,0,sizeof(*f)); e=find_parent(t,p,&r,f); }
    if (!e && !r.name[0]) e=-FS_EINVAL;
    if (!e && !grant.ro && t->subject && (!grant.exists || grant.volume!=t->vfs->volumes[r.drive] || grant.directory!=r.parent)) e=-FS_EBUSY;
    if (!e) { f->drive=r.drive; f->directory=r.parent; f->generation=t->vfs->generation[r.drive]; f->attr_mask=mask; memcpy(f->pattern,r.name,strlen(r.name)+1);
        f->wildcard=find_pattern_wild(original_leaf?original_leaf:f->pattern); e=find_next(t,f,ent,hint); }
    vfs_unlock(t->vfs); return e;
}
int vfs_find_first_scan(struct vfs_table *t,const char *p,uint8_t mask,const char *original_leaf,struct vfs_find *f,struct fat_entry *ent)
{ return find_first_scan(t,p,mask,original_leaf,f,ent,0); }
int vfs_find_first(struct vfs_table *t,const char *p,uint8_t mask,struct vfs_find *f,struct fat_entry *ent)
{ return find_first_scan(t,p,mask,0,f,ent,0); }
int vfs_find_first_at(struct vfs_table *t,const char *p,uint8_t mask,struct vfs_find *f,struct fat_entry *ent,struct fat_dir_hint *hint)
{ return find_first_scan(t,p,mask,0,f,ent,hint); }
int vfs_find_next_at(struct vfs_table *t, struct vfs_find *f, struct fat_entry *ent, struct fat_dir_hint *hint) {
    if(f->network) return vn_find_next(t,f,ent);
    int live=table_live(t); if (live) return live; /* sec-k03 */
    /* Tagged before the reservation: a find is admitted beside readers. */
    int admission=vfs_admit(t->vfs,0,t->request); if (admission) return admission; operation_tag(t->vfs,"find");
    admission=reserve_request(t->vfs,vfs_drive_mask(f->drive),t->request);
    if (admission) { vfs_unlock(t->vfs); return admission; }
    int e=find_next(t,f,ent,hint); vfs_unlock(t->vfs); return e;
}
int vfs_find_next(struct vfs_table *t, struct vfs_find *f, struct fat_entry *ent)
{ return vfs_find_next_at(t,f,ent,0); }
/* Does ancestor contain directory? Resolve on-disk parents, so aliases cannot
 * evade cycle/cwd checks. Root . . references are normalized to root(). */
static __attribute__((noinline)) int contains(struct vfs *space, struct fat_volume *v, uint32_t ancestor, uint32_t dir) {
    for (uint32_t i=0;i<v->clusters;i++) {
        if (dir==ancestor) return 1; if (!dir || dir==root(v)) return 0;
        struct fat_entry parent; int e=vfs_fat_transaction_locked(space,v,(struct fat_transaction_args){.op=FAT_TX_LOOKUP,.directory=dir,.name="..",.entry=&parent}); if (e) return e;
        dir=parent.first;
    }
    return -FS_ELOOP;
}
/* fx-inuse: the same on-disk walk for the native namespace, which decides
 * whether an open legacy node without a native identity lies inside a
 * directory (parent cluster of the node's owning entry). 1 inside, 0 not,
 * negative FS error. Caller holds v->lock. */
int vfs_directory_contains(struct vfs *v, struct fat_volume *vol, uint32_t ancestor, uint32_t directory) {
    return contains(v,vol,ancestor,directory);
}
/* Caller already holds v->lock; shared with the native path view. */
int vfs_directory_pinned(struct vfs *v, struct fat_volume *vol, uint32_t directory) {
    for (unsigned i=0;i<VFS_TABLES;i++) if (v->tables[i])
        for (unsigned d=0;d<26;d++) if (v->volumes[d]==vol) {
            uint32_t cwd=v->tables[i]->cwd_cluster[d];
            int e=contains(v,vol,directory,cwd ? cwd : root(vol));
            if (e) return e;
        }
    return 0;
}
/* fx-hlacc3 round 3 (fastfat): a running EXE or loaded DLL cannot be
 * deleted (access denied, DOS 5) but may itself be renamed. */
static int busy(struct vfs *v, struct fat_volume *vol, const struct fat_entry *ent, bool rename_source) {
    if (node_find(v,vol,ent)) return -FS_EBUSY;
    if (px_legacy_busy && px_legacy_busy(v,vol,ent)) return -FS_EBUSY;
    if (!rename_source && px_legacy_image && px_legacy_image(v,vol,ent)) return -FS_EACCES;
    if (!(ent->attr&FAT_ATTR_DIR)) return 0;
    for (unsigned i=0;i<VFS_NODES;i++) if (v->nodes[i].refs && v->nodes[i].volume==vol) {
        int e=contains(v,vol,ent->first,v->nodes[i].entry.parent); if (e) return e<0 ? e : -FS_EBUSY;
    }
    for (unsigned i=0;i<VFS_TABLES;i++) if (v->tables[i]) {
        struct vfs_table *t=v->tables[i];
        for (unsigned d=0;d<26;d++) if (v->volumes[d]==vol) {
            int e=contains(v,vol,ent->first,t->cwd_cluster[d] ? t->cwd_cluster[d] : root(vol));
            if (e) return e<0 ? e : -FS_EBUSY;
        }
    }
    return 0;
}
/* Separate frame: the unlink publication clears the caller's index, so the
 * announced identity is a copy (keeps vfs_log_rotate under 4 KiB on i686). */
static __attribute__((noinline)) int remove_announced(struct vfs *v,struct fat_volume *vol,struct fat_entry *entry,bool dir) {
    struct fat_entry before=*entry;
    int e=vfs_fat_transaction_locked(v,vol,(struct fat_transaction_args){.op=FAT_TX_REMOVE,.entry=entry,.flag=dir,.borrowed=true});
    if (!e && px_legacy_changed) px_legacy_changed(v,vol,&before,0,false);
    return e;
}
/* fx-bc-ntfsw: delete or rmdir on a writable fs_ro volume. Open files and
 * directories holding open files or a current directory are busy. */
static __attribute__((noinline)) int ro_remove(struct vfs_table *t, const char *path, bool dir) {
    int admission=path_lock(t,path,0,0); if (admission) return admission; operation_tag(t->vfs,"unlink");
    struct vfs_policy_target grant; struct fs_ro_node n, parent; unsigned d=26, pd; char leaf[FS_NAME_BYTES];
    int e=table_authorize(t,path,VFS_POLICY_ENTRY,POLICY_REMOVE,&grant);
    /* fx-ntfsbeta: an EFS-encrypted file or a reparse point is deleted by
     * name; only an authorized request gets here (the subject's resolver
     * found the same entry above). */
    if (!e) { e=ro_path(t,path,&d,&n,0); if (e==-FS_EOPNOTSUPP) e=ro_leaf_entry(t,path,&d,&n); }
    /* A read-only volume refuses every removal, its root included, as EROFS. */
    if (!e) e=VFS_IO(t->vfs,fs_ro_writable(t->vfs->ro_volumes[d]));
    if (!e) e=ro_parent(t,path,&pd,&parent,leaf);
    if (!e && dir != ((n.attr&FS_RO_DIRECTORY)!=0)) e=dir ? -FS_ENOTDIR : -FS_EACCES;
    if (!e && !dir && (n.attr&FS_RO_READONLY)) e=-FS_EACCES;
    if (!e && ro_open_id(t->vfs,t->vfs->ro_volumes[d],n.id)) e=-FS_EBUSY;
    if (!e && dir) {
        /* A current directory at or below it keeps it (DOS refuses too). */
        char full[FS_PATH_BYTES]; unsigned dd;
        if (!path_normalize(path,d,t->cwd[d],&dd,full)) {
            size_t len=strlen(full);
            for (unsigned i=0;i<VFS_TABLES && !e;i++) {
                struct vfs_table *o=t->vfs->tables[i]; if (!o) continue;
                if (!strncmp(o->cwd[d],full,len) && (o->cwd[d][len]==0 || o->cwd[d][len]=='/')) e=-FS_EBUSY;
            }
        }
    }
    if (!e) e=VFS_IO(t->vfs,fs_ro_remove(t->vfs->ro_volumes[d],parent.id,n.name));
    if (!e) namespace_changed();
    vfs_unlock(t->vfs); return e;
}
static int remove_link_path(struct vfs_table *t, const char *path, bool dir);
/* fx-ntfsreparse: delete and rmdir act on a final link, never its target. */
static int remove_path(struct vfs_table *t, const char *path, bool dir) {
    char *link; int e = reparse_rewrite(t, path, false, &link); if (e) return e;
    e = remove_link_path(t, link ? link : path, dir);
    if (link) fs_free(link);
    return e;
}
static int remove_link_path(struct vfs_table *t, const char *path, bool dir) {
    int handled=0,net=vn_stat_mutate(t,path,0,dir ? 2 : 1,0,&handled); if(handled) return net;
    int ro=ro_target(t,path); if (ro<0) return ro;
    if (ro) return ro_remove(t,path,dir);
    uint32_t turn; int admission=path_lock_writer(t,path,0,0,&turn); if (admission) return admission; operation_tag(t->vfs,"unlink"); struct resolved r; struct fat_entry ent;
    struct vfs_policy_target grant; /* sec-k03: REMOVE on the object, OWNER lease */
    int e=table_authorize(t,path,0,POLICY_REMOVE,&grant);
    if (!e) e=lookup(t,path,&r,&ent);
    if (!e && !r.name[0]) e=-FS_EACCES;
    if (!e && !target_matches(t,&grant,t->vfs->volumes[r.drive],&ent,0)) e=-FS_EBUSY;
    if (!e) {
        struct fat_volume *v=t->vfs->volumes[r.drive];
        if (!(e=busy(t->vfs,v,&ent,false))) e=remove_announced(t->vfs,v,&ent,dir);
    }
    writer_unlock(t->vfs,turn); return e;
}
int vfs_log_rotate(struct vfs_table *t, const char *current, const char *previous,
                   const char *oldest, uint32_t capacity) {
    const char *paths[3]={current,previous,oldest};
    struct fat_entry entries[3];
    struct resolved r;
    bool present[3]={false};
    unsigned drive=26; uint32_t parent=0;
    struct vfs *v=t->vfs;
    if (kernel_table(t)) return -FS_EACCES; /* sec-k03 */
    uint32_t turn; int admission=path_lock_writer(t,current,previous,oldest,&turn); if (admission) return admission; operation_tag(t->vfs,"rename");
    int e=capacity ? 0 : -FS_EINVAL;
    /* Preflight every entry before changing any name or reservation. */
    for (unsigned i=0;!e && i<3;i++) {
        e=lookup(t,paths[i],&r,&entries[i]);
        if (e==-FS_ENOENT) e=resolve(t,paths[i],&r);
        else if (!e) present[i]=true;
        if (e) break;
        if (!i) { drive=r.drive; parent=r.parent; }
        if (r.drive!=drive || r.parent!=parent || !r.name[0]) { e=-FS_EINVAL; break; }
        if (present[i]) {
            if (entries[i].attr&(FAT_ATTR_RO|FAT_ATTR_DIR)) { e=-FS_EACCES; break; }
            e=busy(v,v->volumes[drive],&entries[i],false);
        }
    }
    if (!e && v->volumes[drive]->readonly) e=-FS_EROFS;
    if (!e && present[2]) e=remove_announced(v,v->volumes[drive],&entries[2],false);
    for (unsigned i=2;!e && i;i--) if (present[i-1]) {
        struct fat_entry *entry=&entries[i-1];
        entries[2]=*entry; /* oldest is gone; reuse its scratch storage */
        /* Release the entire unpublished tail, even when size is zero.
         * Finishing in place does not allocate a second full-file chain. */
        if (entry->size>capacity) entry->size=capacity;
        e=vfs_fat_transaction_locked(v,v->volumes[drive],(struct fat_transaction_args){.op=FAT_TX_PUBLISH,.entry=entry,.flag=true,.borrowed=true});
        if (px_legacy_changed) px_legacy_changed(v,v->volumes[drive],&entries[2],entry,false);
        entries[2]=*entry;
        if (!e) e=resolve(t,paths[i],&r);
        if (!e) e=vfs_fat_transaction_locked(v,v->volumes[drive],(struct fat_transaction_args){.op=FAT_TX_RENAME,.entry=entry,.directory=parent,.name=r.name,.borrowed=true});
        if (!e && px_legacy_changed) px_legacy_changed(v,v->volumes[drive],&entries[2],entry,false);
    }
    writer_unlock(v,turn); return e;
}
int vfs_delete(struct vfs_table *t, const char *p) { return remove_path(t,p,false); }
int vfs_rmdir(struct vfs_table *t, const char *p) { return remove_path(t,p,true); }
static __attribute__((noinline)) int ro_mkdir(struct vfs_table *t, const char *p, uint8_t attr) {
    int admission=path_lock(t,p,0,0); if (admission) return admission; operation_tag(t->vfs,"mkdir");
    struct vfs_policy_target grant; struct fs_ro_node n, parent; unsigned d=26; char leaf[FS_NAME_BYTES];
    /* fx-ntfsbeta: an existing EFS file or reparse point is an existing name (EEXIST). */
    int e=table_authorize(t,p,VFS_POLICY_MISSING|VFS_POLICY_CREATE_DIR|VFS_POLICY_ENTRY,0,&grant);
    /* fx-redsd: a read-only volume (ISO 9660/UDF, NTFS mounted read-only)
     * refuses the create before the name is looked up, existing or not:
     * the F4 media contract ("every write/create ... mutation returns
     * EROFS"), NT CDFS CdCommonCreate (FILE_CREATE is STATUS_ACCESS_DENIED
     * before CdNormalizeFileNames and the walk) and the native layer's
     * mkdir_inner (posixpath.c). Only a writable NTFS volume reports an
     * existing name as EEXIST (CreateDirectory's ERROR_ALREADY_EXISTS). */
    if (!e) { unsigned w=t->drive; if (p && p[0] && p[1]==':') w=(unsigned)(path_upper((uint8_t)p[0])-'A');
              if (w<26 && t->vfs->ro_volumes[w]) e=VFS_IO(t->vfs,fs_ro_writable(t->vfs->ro_volumes[w])); }
    if (!e && t->subject && grant.exists) e=-FS_EEXIST;
    if (!e) {
        e=ro_path(t,p,&d,&n,0);
        if (e==-FS_EOPNOTSUPP) e=ro_leaf_entry(t,p,&d,&n); /* fx-ntfsbeta: an existing EFS file or reparse point */
        e=!e ? -FS_EEXIST : e==-FS_ENOENT ? 0 : e;
    }
    if (!e) e=ro_parent(t,p,&d,&parent,leaf);
    if (!e) e=VFS_IO(t->vfs,fs_ro_create(t->vfs->ro_volumes[d],parent.id,leaf,(uint8_t)(attr&7),true,&n));
    if (!e) namespace_changed();
    vfs_unlock(t->vfs); return e;
}
static int mkdir_path(struct vfs_table *t, const char *p, uint8_t attr);
int vfs_mkdir(struct vfs_table *t, const char *p, uint8_t attr) {
    char *link; int e = reparse_rewrite(t, p, false, &link); if (e) return e; /* fx-ntfsreparse */
    e = mkdir_path(t, link ? link : p, attr);
    if (link) fs_free(link);
    return e;
}
static int mkdir_path(struct vfs_table *t, const char *p, uint8_t attr) {
    int handled=0,net=vn_stat_mutate(t,p,0,0,0,&handled); if(handled) return net;
    int ro=ro_target(t,p); if (ro<0) return ro;
    if (ro) return ro_mkdir(t,p,attr);
    uint32_t turn; int admission=path_lock_writer(t,p,0,0,&turn); if (admission) return admission; operation_tag(t->vfs,"mkdir"); struct resolved r; struct fat_entry ent;
    struct vfs_policy_target grant; /* sec-k03: ADD on the actual parent and the name's rule */
    int e=table_authorize(t,p,VFS_POLICY_MISSING|VFS_POLICY_CREATE_DIR,0,&grant);
    if (!e && t->subject && grant.exists) e=-FS_EEXIST;
    if (!e) e=resolve(t,p,&r);
    if (!e && !r.name[0]) e=-FS_EEXIST;
    if (!e && !target_matches(t,&grant,t->vfs->volumes[r.drive],0,r.parent)) e=-FS_EBUSY;
    if (!e) e=vfs_fat_transaction_locked(t->vfs,t->vfs->volumes[r.drive],(struct fat_transaction_args){.op=FAT_TX_CREATE,.directory=r.parent,.name=r.name,.attr=attr|FAT_ATTR_DIR,.entry=&ent});
    writer_unlock(t->vfs,turn); return e;
}
/* One scratch node and one name: keeps the i686 frame under 4 KiB. */
static __attribute__((noinline)) int ro_rename(struct vfs_table *t, const char *from, const char *to) {
    int admission=path_lock(t,from,to,0); if (admission) return admission; operation_tag(t->vfs,"rename");
    struct vfs_policy_target source={0}, target={0}; struct fs_ro_node a, scratch;
    unsigned da=26, db=26, dd; char leaf[FS_NAME_BYTES]; int e=0; uint64_t from_dir=0, to_dir=0;
    if (t->subject) e=px_table_rename_locked ? px_table_rename_locked(t,from,to,&source,&target) : -FS_EACCES;
    /* fx-ntfsbeta: renamed by name, as ro_remove deletes it. */
    if (!e) { e=ro_path(t,from,&da,&a,0); if (e==-FS_EOPNOTSUPP) e=ro_leaf_entry(t,from,&da,&a); }
    if (!e) { e=ro_parent(t,from,&dd,&scratch,leaf); from_dir=scratch.id; }
    if (!e) { e=ro_parent(t,to,&db,&scratch,leaf); to_dir=scratch.id; }
    if (!e && da!=db) e=-FS_EXDEV;
    if (!e) e=VFS_IO(t->vfs,fs_ro_writable(t->vfs->ro_volumes[da]));
    if (!e) {
        int x=ro_path(t,to,&dd,&scratch,0);
        if (x==-FS_EOPNOTSUPP) x=ro_leaf_entry(t,to,&dd,&scratch); /* fx-ntfsbeta: such an entry exists */
        /* The target must not exist, except the same file (a case change). */
        if (!x && (scratch.id!=a.id || to_dir!=from_dir)) e=-FS_EEXIST;
        else if (x && x!=-FS_ENOENT) e=x;
    }
    if (!e && ro_open_id(t->vfs,t->vfs->ro_volumes[da],a.id)) e=-FS_EBUSY;
    if (!e) e=VFS_IO(t->vfs,fs_ro_rename(t->vfs->ro_volumes[da],from_dir,a.name,to_dir,leaf));
    if (!e) namespace_changed();
    vfs_unlock(t->vfs); return e;
}
static int rename_path(struct vfs_table *t, const char *from, const char *to,bool relocate);
/* fx-ntfsreparse: both names are entries (a link is renamed, not its target). */
static int rename_entry(struct vfs_table *t, const char *from, const char *to,bool relocate) {
    char *a, *b = 0; int e = reparse_rewrite(t, from, false, &a); if (e) return e;
    e = reparse_rewrite(t, to, false, &b);
    if (!e) e = rename_path(t, a ? a : from, b ? b : to, relocate);
    if (a) fs_free(a);
    if (b) fs_free(b);
    return e;
}
static int rename_path(struct vfs_table *t, const char *from, const char *to,bool relocate) {
    int handled=0,net=vn_stat_mutate(t,from,to,3,0,&handled); if(handled) return net;
    int ro=ro_target(t,from); if (ro<0) return ro;
    int ro_to=ro_target(t,to); if (ro_to<0) return ro_to;
    if (ro && ro_to) return ro_rename(t,from,to);
    if (ro || ro_to) return -FS_EXDEV;
    uint32_t turn; int admission=path_lock_writer(t,from,to,0,&turn); if (admission) return admission; operation_tag(t->vfs,"rename"); struct resolved a,b; struct fat_entry ent;
    /* sec-k03: both endpoints, a replaced object and the policy boundary,
     * decided before the legacy lookups read anything. */
    struct vfs_policy_target source={0}, target={0}; int e=0;
    if (t->subject) e=px_table_rename_locked ? px_table_rename_locked(t,from,to,&source,&target) : -FS_EACCES;
    if (!e) e=lookup(t,from,&a,&ent);
    if (!e) e=resolve(t,to,&b);
    if (!e && (!a.name[0] || !b.name[0])) e=-FS_EACCES;
    if (!e && a.drive!=b.drive) e=-FS_EXDEV;
    if (!e && t->subject && (!target_matches(t,&source,t->vfs->volumes[a.drive],&ent,0) ||
        (!target.exists && !target_matches(t,&target,t->vfs->volumes[b.drive],0,b.parent)))) e=-FS_EBUSY;
    if (!e) {
        struct fat_volume *v=t->vfs->volumes[a.drive]; e=busy(t->vfs,v,&ent,true);
        if (!e && (ent.attr&FAT_ATTR_DIR)) { e=contains(t->vfs,v,ent.first,b.parent); if (e>0) e=-FS_EINVAL; }
        if (!e) {
            struct fat_entry before=ent;
            e=vfs_fat_transaction_locked(t->vfs,v,(struct fat_transaction_args){.op=relocate ? FAT_TX_RENAME_REPLACE : FAT_TX_RENAME,.entry=&ent,.directory=b.parent,.name=b.name,.borrowed=true});
            if (!e && px_legacy_changed) px_legacy_changed(t->vfs,v,&before,&ent,false);
        }
    }
    writer_unlock(t->vfs,turn); return e;
}
int vfs_rename(struct vfs_table *t,const char *from,const char *to) { return rename_entry(t,from,to,false); }
int vfs_rename_relocate(struct vfs_table *t,const char *from,const char *to) { return rename_entry(t,from,to,true); }
/* fx-layout R3-3: when a view was substituted the table keeps the LOGICAL
 * text as its cwd (C:\WINDOWS, not the backing directory), so '..' and
 * TRUENAME behave as the program expects; the cluster is the physical one.
 * DOS tables get it upper-cased, as DOS reports a current directory. */
static __attribute__((noinline)) int cwd_logical(struct vfs_table *t,const char *p,const char *physical,char canonical[FS_PATH_BYTES]) {
    unsigned d=t->vfs->default_drive, drive;
    if (p[1]==':') d=(unsigned)(path_upper((uint8_t)p[0])-'A');
    char logical[FS_PATH_BYTES]; int e=path_normalize(p,d,t->cwd[d],&drive,logical); if (e) return e;
    if (!strncmp(logical,physical,FS_PATH_BYTES)) return 0; /* no view: keep the on-disk spelling */
    bool dos=t->owner_type==VFS_OWNER_DOS || (!t->owner_registered && t->owner && t->owner!=(uintptr_t)t);
    if (dos) for (char *c=logical;*c;c++) if (*c>='a' && *c<='z') *c-=32;
    memcpy(canonical,logical,strlen(logical)+1); return 0;
}
static int chdir_path(struct vfs_table *t, const char *p);
/* fx-ntfsreparse: a current directory reached through a junction keeps the
 * name it was entered by (Windows keeps the text of SetCurrentDirectory);
 * every later relative name is joined to it and reparsed again. The target
 * must be a folder the subject may traverse. */
static __attribute__((noinline)) int chdir_link(struct vfs_table *t, const char *p, const char *target) {
    int admission=path_lock(t,target,p,0); if (admission) return admission; operation_tag(t->vfs,"chdir");
    struct vfs_policy_target grant; char full[FS_PATH_BYTES]; unsigned d=t->drive, drive, td;
    int e=table_authorize(t,target,0,POLICY_TRAVERSE,&grant);
    if (!e) {
        if (t->vfs->ro_volumes[path_upper((uint8_t)target[0])-'A']) {
            struct fs_ro_node n; e=ro_path(t,target,&td,&n,0);
            if (!e && !(n.attr&FS_RO_DIRECTORY)) e=-FS_ENOTDIR;
        } else { struct resolved r; struct fat_entry ent; e=lookup(t,target,&r,&ent); if (!e && !(ent.attr&FAT_ATTR_DIR)) e=-FS_ENOTDIR; }
    }
    if (p[0] && p[1]==':') d=(unsigned)(path_upper((uint8_t)p[0])-'A');
    if (!e) e=d<26 ? path_normalize(p,d,t->cwd[d],&drive,full) : -FS_EINVAL;
    if (!e) { memcpy(t->cwd[drive],full,strlen(full)+1); t->cwd_cluster[drive]=0; }
    vfs_unlock(t->vfs); return e;
}
int vfs_chdir(struct vfs_table *t, const char *p) {
    char *link; int e = reparse_rewrite(t, p, true, &link); if (e) return e;
    e = link ? chdir_link(t, p, link) : chdir_path(t, p);
    if (link) fs_free(link);
    return e;
}
static int chdir_path(struct vfs_table *t, const char *p) {
    int ro=ro_target(t,p); if (ro<0) return ro;
    if (ro) {
        int admission=path_lock(t,p,0,0); if (admission) return admission; char canonical[FS_PATH_BYTES]; struct fs_ro_node n; unsigned d;
        struct vfs_policy_target grant; /* sec-k03 */
        int e=table_authorize(t,p,0,POLICY_TRAVERSE,&grant);
        if (!e) e=ro_path(t,p,&d,&n,canonical);
        if (!e && !(n.attr&FS_RO_DIRECTORY)) e=-FS_ENOTDIR;
        if (!e) memcpy(t->cwd[d],canonical,strlen(canonical)+1);
        vfs_unlock(t->vfs); return e;
    }

    int admission=path_lock_op(t,p,0,0,"chdir"); if (admission) return admission; struct resolved r; struct fat_entry ent;
    struct vfs_policy_target grant; /* sec-k03: traverse the new cwd as the subject */
    int e=table_authorize(t,p,0,POLICY_TRAVERSE,&grant);
    if (!e) e=lookup(t,p,&r,&ent);
    if (!e && !(ent.attr&FAT_ATTR_DIR)) e=-FS_ENOTDIR;
    if (!e && !target_matches(t,&grant,t->vfs->volumes[r.drive],&ent,0)) e=-FS_EBUSY;
    if (!e) {
        char full[FS_PATH_BYTES], canonical[FS_PATH_BYTES]; unsigned d; e=normalize(t,p,&d,full);
        if (!e) {
            unsigned used=1; canonical[0]='/'; canonical[1]=0; uint32_t dir=root(t->vfs->volumes[d]); const char *s=full+1;
            while (*s && !e) {
                unsigned n=0; while (*s && *s!='/') r.name[n++]=*s++; r.name[n]=0;
                e=vfs_dir_step_locked(t->vfs,t->vfs->volumes[d],dir,r.name,0,&ent,false); if (e) break;
                bool dos=t->owner_type==VFS_OWNER_DOS ||
                    (!t->owner_registered && t->owner && t->owner!=(uintptr_t)t);
                const char *component=dos && ent.alias[0] ? ent.alias : ent.name;
                n=(unsigned)strlen(component); if (used>1) canonical[used++]='/';
                if (used+n>=sizeof(canonical)) { e=-FS_ENAMETOOLONG; break; }
                memcpy(canonical+used,component,n+1); used+=n; dir=ent.first; if (*s) s++;
            }
            if (!e) e=cwd_logical(t,p,full,canonical);
            if (!e) { memcpy(t->cwd[d],canonical,strlen(canonical)+1); t->cwd_cluster[d]=dir; }
        }
    }
    vfs_unlock(t->vfs); return e;
}
int vfs_set_drive(struct vfs_table *t, unsigned d) {
    if (d>=26) return -FS_EINVAL; vfs_lock(t->vfs,vfs_drive_mask(d));
    int e=t->vfs->ro_volumes[d] ? vfs_ro_check_locked(t->vfs,d) : t->vfs->volumes[d] ? 0 : -FS_ENOENT; if (!e) t->drive=d; vfs_unlock(t->vfs); return e;
}
int vfs_getcwd(struct vfs_table *t, unsigned d, char out[FS_PATH_BYTES]) {
    if (d>=26 || !out) return -FS_EINVAL;
    int admission=vfs_admit(t->vfs,vfs_drive_mask(d),t->request); if (admission) return admission;
    int e=t->vfs->ro_volumes[d] ? vfs_ro_check_locked(t->vfs,d) : t->vfs->volumes[d] ? 0 : -FS_ENOENT; if (!e) memcpy(out,t->cwd[d],strlen(t->cwd[d])+1); vfs_unlock(t->vfs); return e;
}
int vfs_free_space(struct vfs_table *t, unsigned d, uint64_t *bytes, uint32_t *cb) {
    if (d<26 && t->vfs->ro_volumes[d]) {
        if (!bytes || !cb) return -FS_EINVAL; vfs_lock(t->vfs,vfs_drive_mask(d));
        int e=vfs_ro_check_locked(t->vfs,d);
        if (!e && t->vfs->ro_volumes[d]->writable && t->vfs->ro_volumes[d]->ops->write)
            e=VFS_IO(t->vfs,fs_ro_free_space(t->vfs->ro_volumes[d],bytes,cb)); /* fx-bc-ntfsw: mounted read-write */
        else if (!e) {
            struct fs_ro_volume *ro=t->vfs->ro_volumes[d];
            struct fs_ro_space space={.cluster_bytes=ro->dev->sector_size};
            if (ro->ops->space) e=VFS_IO(t->vfs,ro->ops->space(ro,&space));
            if (!e) e=vfs_ro_check_locked(t->vfs,d);
            if (!e && (!space.cluster_bytes || space.free_clusters>UINT64_MAX/space.cluster_bytes)) e=-FS_EINVAL;
            if (!e) { *bytes=space.free_clusters*space.cluster_bytes; *cb=space.cluster_bytes; }
        }
        vfs_unlock(t->vfs); return e;
    }

    if (d>=26 || !bytes || !cb) return -FS_EINVAL; vfs_lock(t->vfs,vfs_drive_mask(d));
    struct fat_volume *v=t->vfs->volumes[d]; int e=v ? 0 : -FS_ENOENT;
    if (v) { *cb=(uint32_t)v->spc*512; *bytes=(uint64_t)fat_free_estimate(v,0) * *cb; } /* fx-17b: bound while counting */
    vfs_unlock(t->vfs); return e;
}
/* fx-sshdisk: whether vfs_free_space answered an exact count (false while a
 * FAT volume's free clusters are still being counted: the answer is then an
 * upper bound). Read-only/NTFS volumes report exact space. */
bool vfs_free_space_known(struct vfs_table *t, unsigned d) {
    if (d>=26) return false;
    vfs_lock(t->vfs,vfs_drive_mask(d));
    bool known=t->vfs->ro_volumes[d]!=0;
    struct fat_volume *v=t->vfs->volumes[d];
    if (v) { (void)fat_free_estimate(v,&known); }
    vfs_unlock(t->vfs); return known;
}

/* G29d: program starts are queued here by exec (fdtable.c image_fat, the
 * namespace held) and written to CIUKIST.LOG later by the background flusher
 * (mount.c), as Windows 98's Task Monitor logs application starts
 * asynchronously. Before the queue, every launch wrote and committed the log
 * inside exec and so waited on C: publication (QEMU 56e58374). The record is
 * advisory: the queue is bounded, an overflow drops the oldest start, and a
 * stale identity is ignored at use (fat_startup.inc). */
void vfs_startup_observe_locked(struct vfs_description *d,struct fat_volume *vol,const struct fat_entry *file,uint64_t position,size_t bytes)
{
    if(!bytes || !vol || !vol->spc || vol->readonly || !file->size || d->startup_written ||
        (file->attr&FAT_ATTR_DIR) || path_equal(file->alias,"CIUKIST.LOG") || path_equal(file->alias,"CIUKIDF.LOG"))return;
    uint32_t now=fs_now_ms();
    if(!d->startup_started){d->startup_started=true;d->startup_begin=now;}
    if(now-d->startup_begin>30000 || position>=file->size)return;
    if(bytes>file->size-position)bytes=(size_t)(file->size-position);
    uint32_t unit=(uint32_t)vol->spc*512;
    uint32_t last=(uint32_t)((position+bytes-1)/unit);
    for(uint32_t c=(uint32_t)(position/unit);c<=last && d->startup_count<VFS_STARTUP_READS;c++) {
        bool seen=false;for(unsigned i=0;i<d->startup_count;i++)if(d->startup_order[i]==c)seen=true;
        if(!seen)d->startup_order[d->startup_count++]=c;
    }
}
void vfs_startup_finish_locked(struct vfs *v,struct vfs_description *d,struct fat_volume *vol,const struct fat_entry *file)
{
    if(!d->startup_written && d->startup_count)vfs_startup_record_locked(v,vol,file,d->startup_order,d->startup_count);
    d->startup_count=0;
}
void vfs_startup_record_locked(struct vfs *v,struct fat_volume *vol,const struct fat_entry *file,
                              const uint32_t *order,unsigned count)
{
    if (!count || count>VFS_STARTUP_READS || !vol || vol->readonly || !file->size || (file->attr&FAT_ATTR_DIR)) return;
    unsigned drive=26;
    for (unsigned d=0;d<26;d++) if (v->volumes[d]==vol) drive=d;
    if (drive==26) return;
    struct vfs_startup_hint hint={.volume=vol,.parent=file->parent,.index=file->index,.first=file->first,
        .size=file->size,.write_date=file->times.write_date,.write_time=file->times.write_time,
        .attr=file->attr,.count=(uint8_t)count};
    memcpy(hint.alias,file->alias,sizeof(hint.alias)-1);
    memcpy(hint.order,order,count*sizeof(*order));
    fs_lock_take(&v->identity_lock);
    hint.mount=identity_generation(v,vol);
    if (v->startup_count==VFS_STARTUP_QUEUE) { /* drop the oldest start */
        v->startup_head=(v->startup_head+1)%VFS_STARTUP_QUEUE; v->startup_count--; v->startup_dropped++;
    }
    v->startup_queue[(v->startup_head+v->startup_count)%VFS_STARTUP_QUEUE]=hint;
    v->startup_count++; v->startup_queued++; v->startup_last_ms=fs_now_ms();
    fs_lock_drop(&v->identity_lock);
    fs_event_wake(&v->startup_event);
}
bool vfs_startup_wait(struct vfs *v)
{
    fs_lock_take(&v->identity_lock);
    if (!v->startup_count) fs_event_wait(&v->startup_event,&v->identity_lock);
    bool queued=v->startup_count!=0;
    fs_lock_drop(&v->identity_lock);
    return queued;
}
/* fx-launch: the start log is written after the launch burst, once no
 * start has been queued for quiet_ms (a Win32 start queues its EXE and each
 * DLL over seconds; on T23 trial 2ca3b0b6 the flusher and CDPLAYER.EXE
 * waited on each other's C: holds in four consecutive windows), at the
 * latest max_ms after this call, and at once at 3/4 of the queue. */
void vfs_startup_settle(struct vfs *v,uint32_t quiet_ms,uint32_t max_ms)
{
    uint32_t start=fs_now_ms();
    fs_lock_take(&v->identity_lock);
    for (;;) {
        uint32_t now=fs_now_ms(), spent=now-start, idle=now-v->startup_last_ms;
        if (v->startup_count>=VFS_STARTUP_URGENT || spent>=max_ms || idle>=quiet_ms) break;
        uint32_t wait=quiet_ms-idle;
        if (wait>max_ms-spent) wait=max_ms-spent;
        fs_event_wait_ms(&v->startup_event,&v->identity_lock,wait);
    }
    fs_lock_drop(&v->identity_lock);
}
static void startup_entry(const struct vfs_startup_hint *h,struct fat_entry *e)
{
    memset(e,0,sizeof(*e));
    e->parent=h->parent; e->index=h->index; e->first=h->first; e->size=h->size; e->attr=h->attr;
    e->times.write_date=h->write_date; e->times.write_time=h->write_time;
    memcpy(e->alias,h->alias,sizeof(h->alias));
}
/* One volume's queued starts (batch[first..count) naming `vol` and `mount`):
 * ordinary exclusive handle, short FAT transactions, no volume reservation
 * across the log's device I/O. Returns the starts written or an error. */
static int startup_write(struct vfs *v,struct vfs_table *table,unsigned drive,struct fat_volume *vol,uint64_t mount,
                         const struct vfs_startup_hint *batch,unsigned first,unsigned count,void *data,void *spare)
{
    char path[]="A:/CIUKIST.LOG"; path[0]=(char)('A'+drive);
    int e=vfs_table_init(v,table,drive);
    if (e) return e;
    table->request=fs_request_current();
    int fd=vfs_open(table,path,VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM);
    int applied=0;
    if (fd<0) e=fd;
    else {
        struct fat_entry log; size_t done=0, size=fat_startup_size(); uint64_t position;
        e=vfs_handle_stat(table,fd,&log,0);
        if (!e && (log.attr&(FAT_ATTR_DIR|FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM))!=(FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM)) e=-FS_EACCES;
        if (!e && log.size==size) e=vfs_read(table,fd,data,size,&done);
        for (unsigned i=first;!e && i<count;i++) {
            if (batch[i].volume!=vol || batch[i].mount!=mount) continue;
            struct fat_entry image; startup_entry(&batch[i],&image);
            memcpy(spare,data,size); /* a refused hint leaves the log as it was */
            if (fat_startup_prepare(vol,&image,batch[i].order,batch[i].count,data,done)) { memcpy(data,spare,size); continue; }
            done=size; applied++;
        }
        if (!e && applied) {
            e=vfs_seek(table,fd,0,VFS_SEEK_SET,&position);
            if (!e) e=vfs_write(table,fd,data,size,&done);
            if (!e && done!=size) e=-FS_EIO;
            if (!e && log.size>size) e=vfs_truncate(table,fd,size);
            /* fx-brightset: no vfs_commit. It is FAT_TX_COMMIT, a durable
             * commit of the whole volume (every writer's dirty blocks, the
             * ordered drain and FLUSH CACHE): on T23 trial a0e05877 each
             * flush of this 3584-byte log took 267-1035 ms during a logon,
             * every 0.5-2 s, while ACCOUNTS lookups, registry requests and
             * the Shut Down dialog waited (registry op=16 1955 ms,
             * account_ms 1944). The log is advisory, like Windows 98 Task
             * Monitor's Applog records (Windows 98 Resource Kit ch. 10,
             * "Disk Defragmenter"), and self-validating (magic, volume
             * serial, CRC: a torn or stale record reads as empty,
             * fat_startup.inc): the lazy writer and the shutdown flush make
             * it durable. */
        }
        int closed=vfs_close(table,fd);
        if (!e) e=closed;
    }
    vfs_table_destroy(table);
    return e ? e : applied;
}
int vfs_startup_flush(struct vfs *v,bool wait)
{
    fs_lock_take(&v->identity_lock);
    bool idle=!v->startup_count && !v->startup_flushing, busy=v->startup_flushing;
    fs_lock_drop(&v->identity_lock);
    if (idle) return 0;
    if (busy && !wait) return -FS_EBUSY;
    struct vfs_startup_hint *batch=fs_contig_alloc(sizeof(v->startup_queue));
    struct vfs_table *table=fs_contig_alloc(sizeof(*table));
    void *data=fs_page_alloc(), *spare=fs_page_alloc();
    int result=!batch || !table || !data || !spare ? -FS_ENOMEM : 0;
    unsigned count=0;
    fs_lock_take(&v->identity_lock);
    if (result) { /* advisory: drop the queue once instead of retrying it */
        v->startup_failed+=v->startup_count; v->startup_head=v->startup_count=0;
    } else {
        /* A flush in progress holds the log open; only the start-log task
         * waits for it, then takes what remains. */
        while (wait && v->startup_flushing) fs_event_wait(&v->startup_event,&v->identity_lock);
        if (v->startup_flushing) result=-FS_EBUSY;
        else {
            for (;count<v->startup_count;count++)
                batch[count]=v->startup_queue[(v->startup_head+count)%VFS_STARTUP_QUEUE];
            v->startup_head=v->startup_count=0;
            v->startup_flushing=count!=0;
        }
    }
    fs_lock_drop(&v->identity_lock);
    unsigned written=0, failed=0;
    for (unsigned i=0;i<count;i++) {
        struct fat_volume *vol=batch[i].volume;
        if (!vol) continue; /* already written with an earlier start of its volume */
        uint64_t mount=batch[i].mount; unsigned drive=26, starts=0;
        for (unsigned j=i;j<count;j++) if (batch[j].volume==vol && batch[j].mount==mount) starts++;
        vfs_lock(v,0);
        for (unsigned d=0;d<26;d++) if (v->volumes[d]==vol) drive=d;
        bool live=drive<26 && !vol->readonly && identity_generation(v,vol)==mount;
        vfs_unlock(v);
        int e=live ? startup_write(v,table,drive,vol,mount,batch,i,count,data,spare) : -FS_ENOENT;
        if (e>=0) { written+=(unsigned)e; failed+=starts-(unsigned)e; }
        else { failed+=starts; if (!result) result=e; }
        for (unsigned j=i;j<count;j++) if (batch[j].volume==vol && batch[j].mount==mount) batch[j].volume=0;
    }
    if (count) {
        fs_lock_take(&v->identity_lock);
        v->startup_flushing=false; v->startup_written+=written; v->startup_failed+=failed;
        fs_lock_drop(&v->identity_lock);
        fs_event_wake(&v->startup_event);
    }
    fs_contig_free(batch,sizeof(v->startup_queue)); fs_contig_free(table,sizeof(*table));
    fs_page_free(data); fs_page_free(spare);
    return result ? result : (int)written;
}

#include "network_legacy.inc"
