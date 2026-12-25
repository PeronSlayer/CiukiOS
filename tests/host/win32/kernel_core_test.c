#include "../boot_buffers_fixture.h"
/* Production personality mechanisms on the native process RAM fixture.
 * Only hardware/scheduling/VFS endpoints are mocked.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kheap_limits.h>
#include <strings.h>
#include <stdarg.h>
#include <time.h>
static const double host_clock_scale=CLOCKS_PER_SEC;
#undef CLOCKS_PER_SEC
#define kmalloc fixture_kmalloc
#define kzalloc fixture_kzalloc
#define kfree fixture_kfree
#define main proc_fixture_main
#define fpu_task_release fixture_fpu_release
/* This harness supplies its own px_chdir endpoint below. */
#define PROC_TEST_REAL_POSIXPATH 1
/* fx-w32wake: both queue wakes report to the test that models the sleepers
 * (kernel_wake_test.inc); without a hook they do nothing, as before. */
#define PROC_TEST_KWAIT_WAKES 1
#include "../proc/proc_test.c"
static void (*on_kwait_wake)(struct kwait *q, bool conditional);
void kwait_wake_all(struct kwait *q) { if (on_kwait_wake) on_kwait_wake(q, false); }
void kwait_wake_ready(struct kwait *q) { if (on_kwait_wake) on_kwait_wake(q, true); }
#undef main
#undef kmalloc
#undef kzalloc
#undef kfree
static void (*w32_allocation_hook)(void);
void *(kmalloc)(size_t n) { if (n > KHEAP_MAX_REQUEST) return 0;
    void *p=fixture_kmalloc(n);
    if(p&&w32_allocation_hook){void (*hook)(void)=w32_allocation_hook;w32_allocation_hook=0;hook();}
    return p;
}
void *(kzalloc)(size_t n) { if (n > KHEAP_MAX_REQUEST) return 0;void *p=kmalloc(n);if(p)memset(p,0,n);return p;}
void kfree(void *p){fixture_kfree(p);}
uint32_t pmm_alloc_contig(uint32_t n){if(fail_alloc()||!n)return 0;for(unsigned first=1;first+n<=HOST_PAGES;first++){unsigned i=0;while(i<n&&!allocated[first+i])i++;if(i!=n){first+=i;continue;}for(i=0;i<n;i++){allocated[first+i]=true;pages_used++;memset(P2V((first+i)*PAGE_SIZE),0xa5,PAGE_SIZE);}return first*PAGE_SIZE;}return 0;}
#undef fpu_task_release
#define SEL_UCODE 0x1b
#define SEL_UDATA 0x23
#define CR0_MP (1u << 1)
#define CR0_EM (1u << 2)
#define CR0_TS (1u << 3)
#define CR0_NE (1u << 5)
#define CR4_OSFXSR (1u << 9)
#define CR4_OSXMMEXCPT (1u << 10)
#include <ciuki/w32_objects.h>
#include <ciuki/files.h>
static uint32_t fake_cr0, fake_cr4;
bool g_cpu_fxsr, g_cpu_sse;
static uint8_t hardware[512] __attribute__((aligned(16)));
static uint32_t read_cr0(void) { return fake_cr0; }
static uint32_t read_cr4(void) { return fake_cr4; }
static void write_cr0(uint32_t v) { fake_cr0 = v; }
static void write_cr4(uint32_t v) { fake_cr4 = v; }
static void clts(void) { fake_cr0 &= ~CR0_TS; }
void fpu_fxsave(void *p) { CHECK(!(fake_cr0 & CR0_TS) && (fake_cr4 & CR4_OSFXSR)); CHECK(!((uintptr_t)p & 15)); memcpy(p, hardware, 512); }
void fpu_fxrstor(const void *p) { CHECK(!(fake_cr0 & CR0_TS) && (fake_cr4 & CR4_OSFXSR)); CHECK(!((uintptr_t)p & 15)); memcpy(hardware, p, 512); }
void fpu_fnsave(void *p) { CHECK(!(fake_cr0 & CR0_TS)); memcpy(p, hardware, 108); memset(hardware, 0, 108); }
void fpu_frstor(const void *p) { CHECK(!(fake_cr0 & CR0_TS)); memcpy(hardware, p, 108); }
void fpu_reset_state(int sse) { CHECK(!sse); memset(hardware, 0, 512); }
/* A console record may sleep on serial backpressure: a test hook runs other
 * tasks' work during the record (Codex review of wt/q3crash, P1). The USER
 * bridge prints its own klog and runs the same hook. */
static void (*on_klog)(const char *fmt);
/* fx-commitwait: the formatted record, for tests that read its values.
 * fx-safedisc round 6: while klog_format is set, every record is also kept
 * in klog_text. (upd13u merge: both hooks.) */
static void (*on_klog_line)(const char *line);
static bool klog_format;
static char klog_text[512];
/* fx-safedisc round 10: clock samples from the host PIT/TSC fixture,
 * with the same units as production; never a fabricated elapsed time. */
static bool protect_line(const char *line,const char *want){
    char expected[512];
    snprintf(expected,sizeof(expected),"%s tick_ms=%llu shared_ms=%u tsc=%llu",want,
             (unsigned long long)g_ticks,(uint32_t)(g_ticks*1193*1000/1193182),
             (unsigned long long)read_tsc_unserialized());
    return !strcmp(line,expected);
}
static unsigned klog_lines;
#ifndef W32_KERNEL_BRIDGE
void klog(const char *fmt, ...)
{
    if (klog_format || on_klog_line) {
        char line[512]; va_list ap; va_start(ap, fmt);
        vsnprintf(line, sizeof(line), fmt, ap); va_end(ap);
        if (klog_format) { memcpy(klog_text, line, sizeof(klog_text)); klog_lines++; }
        if (on_klog_line) on_klog_line(line);
    }
    if (on_klog) on_klog(fmt);
}
#endif
void arch_w32_fs_switch(uint32_t base) { (void)base; }
uint64_t arch_w32_counter(void) { return w32_counter_sample(g_ticks, 1193, false, 1190); }
#include "../../../src/kernel/lib/sha256.c"
#include "../../../src/kernel/proc/surface.c"
#include "../../../src/kernel/proc/channel.c"
/* priority.c and the task_set_base recorder come from proc_test.c (fx-threadprio). */
uint32_t supervisor_desktop_pid(void){return fake_desktop_pid;}
void grant_release(struct desktop_description *d){(void)d;}
static bool registry_grant=true;
bool grants_display_owner(const struct process *p){return registry_grant && p && p->pid==fake_desktop_pid;}
void proc_signal_pipe(struct proc_thread *t){(void)t;}
void kmutex_init(struct kmutex *m){memset(m,0,sizeof(*m));}
/* sync.c thread_context(): a blocking primitive panics with IF cleared or a
 * current task that is not running (the trap_return hook runs with IF off). */
static void thread_context(void){CHECK((host_flags&0x200)&&g_current&&g_current->state==T_RUNNING);}
/* fx-commitwait: held kmutexes (section locks among them), for the modelled
 * pagefile wait below. The model refuses a wait under any held kmutex, a
 * stricter rule than production: core/pager.c refuses only under preempt_holds
 * or a pager order level, so a kmutex holder could wait there. Round 2: no
 * Win32 site and no kernel module load waits under a kmutex (kmod_bind admits
 * before kmod_lock, review F1); this model holds the Win32 sites to it. */
static unsigned fixture_kmutexes;
void kmutex_lock(struct kmutex *m){thread_context();CHECK(!m->owner);m->owner=g_current;fixture_kmutexes++;}
void kmutex_unlock(struct kmutex *m){thread_context();CHECK(m->owner==g_current);m->owner=0;CHECK(fixture_kmutexes);fixture_kmutexes--;}
int file_clock_now(uint32_t clock,const struct process *p,struct ciuki_timespec *out){(void)clock;(void)p;*out=(struct ciuki_timespec){.tv_sec=1700000000+(int64_t)(g_ticks/1000),.tv_nsec=(int32_t)(g_ticks%1000)*1000000};return 0;}
static int32_t promises[MM_OWNERS][2], mapping_count, shared_mapping_count;
/* set_pte reports every published entry here, including unchanged Present
 * bits; since fx-hlperf4 (e251197f8) an entry whose bits do not change is not
 * published and not reported (fx-hostred2). */
#ifdef W32_KERNEL_BRIDGE
static unsigned pte_updates;
#endif
void ledger_promise(enum mm_owner owner,int32_t reserved,int32_t committed){promises[owner][0]+=reserved;promises[owner][1]+=committed;}
/* fx-commitwait: M1 admission (core/ledger.c ledger_commit) over a modelled
 * capacity: commit_limit pages of RAM plus commit_swap published pagefile
 * pages; unlimited (commit_limit < 0) admits everything as the promise path
 * did. pager_commit_wait models core/pager.c: it grows the pagefile by 16 MiB
 * extents (4096 pages) out of commit_growable and is refused, as production's
 * order/context checks refuse it, under a held kmutex or preempt_holds. */
/* Round 2 (review F7): commit_owner >= 0 limits only that owner's
 * admissions (the SDK loader suite refuses image sections, MM_USER_SHARED,
 * while the loader's own VirtualAlloc metadata is admitted); on_commit_wait
 * runs once inside the next modelled wait (before any growth), as another
 * task would run while this one sleeps: it may fault or read the page the
 * waiter wants, detach its medium, unmap or protect its view, or start a
 * second Win32 process. */
static int64_t commit_limit=-1,commit_swap,commit_growable;
static int commit_owner=-1;
static unsigned commit_waits,commit_growths,commit_wait_locked;
static void (*on_commit_wait)(void);
static int64_t commit_total(void){int64_t n=0;for(unsigned o=0;o<MM_OWNERS;o++)n+=promises[o][1];return n;}
bool ledger_commit(enum mm_owner owner,uint32_t pages)
{
    if((unsigned)owner>=MM_OWNERS)return false;
    if(commit_limit>=0&&(commit_owner<0||(int)owner==commit_owner)&&
       commit_total()+(int64_t)pages>commit_limit+commit_swap)return false;
    promises[owner][1]+=(int32_t)pages;return true;
}
bool pager_commit_wait(uint32_t pages)
{
    commit_waits++;
    if(fixture_kmutexes){commit_wait_locked++;return false;}
    if(commit_limit<0||(g_current&&g_current->preempt_holds))return false;
    if(on_commit_wait){void (*during)(void)=on_commit_wait;on_commit_wait=0;during();}
    int64_t deficit=commit_total()+(int64_t)pages-(commit_limit+commit_swap);
    if(deficit<=0)return true;
    int64_t add=(deficit+4095)/4096*4096;
    if(add>commit_growable)add=commit_growable/4096*4096;
    if(!add)return false;
    commit_swap+=add;commit_growable-=add;commit_growths++;
    return true;
}
void ledger_mapping(int32_t maps,int32_t shared){
#ifdef W32_KERNEL_BRIDGE
    pte_updates++;
#endif
    mapping_count+=maps;shared_mapping_count+=shared;
}
static struct file_description model_file;
static struct px_node model_node;
static struct px_namespace model_space;
static struct vfs model_vfs;
static uint8_t model_data[131072];
static bool model_io_error;
static void (*model_io_interleave)(void);
static unsigned model_file_refs;
static void model_file_retain(struct proc_object *o){(void)o;model_file_refs++;}
static void model_file_release(struct proc_object *o){(void)o;CHECK(model_file_refs);model_file_refs--;}
int file_description_close(struct file_description *d){model_file_release(&d->object);return 0;}
struct file_description *file_fd(const struct process *p,int32_t fd){return p&&p->fds&&fd>=0&&fd<CIUKI_OPEN_MAX&&p->fds[fd].object==&model_file.object?&model_file:0;}
int file_truncate_locked(struct file_description *d,uint64_t bytes){if(bytes>sizeof(model_data))return -EFBIG;d->node->entry.size=(uint32_t)bytes;return 0;}
int file_io_locked(struct file_description *d,void *buffer,size_t bytes,bool write,bool positioned,uint64_t off,size_t *done){
    CHECK(d==&model_file&&positioned);*done=0;if(model_io_error)return -EIO;
    if(model_io_interleave)model_io_interleave();
    if(off>sizeof(model_data)||bytes>sizeof(model_data)-off)return -EINVAL;
    int err=w32_file_sync(d->node);if(err)return err;
    if(write){memcpy(model_data+off,buffer,bytes);w32_file_changed(d->node,off,buffer,(uint32_t)bytes);}else memcpy(buffer,model_data+off,bytes);
    *done=bytes;return 0;
}
int file_section_io_locked(struct file_description *d,void *buffer,size_t bytes,bool write,
                           bool positioned,uint64_t off,size_t *done)
{return file_io_locked(d,buffer,bytes,write,positioned,off,done);}
#include "../../../src/kernel/proc/win32/objects.c"
#include "../../../src/kernel/proc/win32/wait.c"
#include "../../../src/kernel/proc/win32/apc.c"
#include "../../../src/kernel/proc/win32/message.c"
/* fx-launch: count the image bytes the section code hashes. */
static uint64_t sha256_bytes_hashed;
static void counted_sha256_update(struct sha256_ctx *ctx,const void *data,size_t bytes)
{ sha256_bytes_hashed+=bytes; sha256_update(ctx,data,bytes); }
#define sha256_update counted_sha256_update
static unsigned section_change_calls;
static int counted_section_change(struct uaddr *u,uint32_t base,uint32_t bytes,
                                   uint32_t operation,uint32_t protect,uint32_t native,bool internal)
{
    section_change_calls++;
    return ua_w32_change(u,base,bytes,operation,protect,native,internal);
}
#define ua_w32_change counted_section_change
#ifdef W32_KERNEL_BRIDGE
static unsigned section_bind_calls;
static int counted_section_bind(struct uaddr *u,uint32_t va,uint32_t phys,uint32_t prot,bool shared)
{
    section_bind_calls++;
    return ua_w32_bind(u,va,phys,prot,shared);
}
#define ua_w32_bind counted_section_bind
#endif
#include "../../../src/kernel/proc/win32/sections.c"
#undef ua_w32_bind
#undef ua_w32_change
#undef sha256_update
#include "../../../src/kernel/proc/win32/service.c"
#include "../../../src/kernel/proc/sigframe.c"
#include "../../../src/kernel/core/fpu.c"
#include "../../../src/kernel/proc/win32/memory.c"
#include "../../../src/kernel/proc/win32/records.c"
#define w32_log klog
#define ksnprintf snprintf
#ifndef W32_DIAGNOSTICS_SOURCE
#define W32_DIAGNOSTICS_SOURCE "../../../src/kernel/proc/win32/diagnostics.c"
#endif
#include W32_DIAGNOSTICS_SOURCE
#undef ksnprintf
#undef w32_log
#include "../../../src/kernel/proc/win32/context.c"
static unsigned dispatch_checks, dispatch_reads, dispatch_allocs;
#define ua_range(...) (dispatch_checks++, ua_range(__VA_ARGS__))
#define ua_read(...) (dispatch_reads++, ua_read(__VA_ARGS__))
#define kzalloc(...) (dispatch_allocs++, kzalloc(__VA_ARGS__))
#include "../../../src/kernel/proc/win32/exception.c"
#undef kzalloc
#undef ua_read
#undef ua_range
#include "../../../src/kernel/proc/win32/pe.c"
/* This unity seam includes process.c first, so loader.c's weak declaration
 * of proc_update_image_used (fx-updateux) follows its definition. Both
 * diagnostics concern that fixture hook only. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wignored-attributes"
#pragma clang diagnostic ignored "-Wpointer-bool-conversion"
#include "../../../src/kernel/proc/win32/loader.c"
#pragma clang diagnostic pop
#include "../../../src/kernel/proc/win32/personality.c"
/* f5-19b: NE classification, Win16 hosts and groups (personality.c and
 * objects.c call into it); its own rules: win16_kernel_test.c. */
#ifndef W16_HOST_STI
#define W16_HOST_STI
static inline void sti(void) { host_flags |= 0x200u; }
static inline void cli(void) { host_flags &= ~0x200u; }
#endif
void arch_ldt_load(const void *base, unsigned entries) { (void)base; (void)entries; } /* no LDTR on the host */
/* This harness owns no VFS-backed Win16 DOS session. The focused DOS
 * fixtures exercise that frontend; an accidental session here is a failure. */
void w32_win16_dos_cleanup(struct process *p) { CHECK(!p->w32->w16_host->dos); }
uint32_t w32_win16_dos_call(struct proc_thread *t,struct ciuki_w32_win16_dos_args *a) {
    CHECK(!t->process->w32 || !t->process->w32->w16_host);
    a->error=5;return W32_STATUS_ACCESS_DENIED;
}
void arch_ldt_load_plain(const void *base, unsigned entries) { (void)base; (void)entries; }
#include "../../../src/kernel/proc/win32/win16.c"
/* Display is a device endpoint here; its production implementation is
 * exercised by display_present_test.c. */
uint32_t w32_display_call(struct proc_thread *t,struct ciuki_w32_display_args *a)
{ (void)t;(void)a;return W32_STATUS_NOT_IMPLEMENTED; }
#include <ciuki/w32_core.h>
/* Cwd conversion is independently exercised by kernel32_files.c. With
 * native_path_root set, the stub completes a relative name against C:\ as
 * the real service does for a process whose current directory is the root
 * (fx-installcompat: CreateProcess names the found image fully qualified). */
static bool native_path_root, native_path_drive;
uint32_t w32_native_path(struct process *p,const char *n,char *out,char *full){(void)p;
    /* fx-inst-engines: with native_path_drive, C:\ is the native root as on the image. */
    if(native_path_drive && (n[0]=='C' || n[0]=='c') && n[1]==':' && (n[2]=='\\' || n[2]=='/')){
        snprintf(full,FS_PATH_BYTES,"%s",n);snprintf(out,CIUKI_PATH_MAX,"/%s",n+3);
        for(char *c=out;*c;c++)if(*c=='\\')*c='/';
        return 0;
    }
    if(!native_path_root || !n[0] || n[1]==':' || n[0]=='\\' || n[0]=='/')return 2;
    snprintf(full,FS_PATH_BYTES,"C:\\%s",n);snprintf(out,CIUKI_PATH_MAX,"/%s",n);return 0;}
/* fx-instacc round 9: runonce.exe's lpCurrentDirectory "C:\WINDOWS" (native_path_drive: /WINDOWS) exists. */
static bool chdir_windows;
int px_chdir(struct process *p,const char *path){(void)p;return chdir_windows && !strcmp(path,"/WINDOWS")?0:-ENOENT;}
#include "../../../src/kernel/proc/win32/process.c"
uint32_t w32_file_call(struct proc_thread *t,struct ciuki_w32_file_args *a){(void)t;(void)a;return W32_STATUS_NOT_IMPLEMENTED;}
uint32_t w32_render3d_call(struct proc_thread *t,struct ciuki_w32_render3d_args *a) __attribute__((weak));
uint32_t w32_render3d_call(struct proc_thread *t,struct ciuki_w32_render3d_args *a){(void)t;(void)a;return W32_STATUS_NOT_IMPLEMENTED;}
static unsigned plain_yields,process_yields;
void task_yield(void){plain_yields++;if(on_schedule)schedule();}
/* fx-scperf round 2: PeekMessage's yield (W32_S_YIELD_PROCESS). */
bool task_yield_process(void){process_yields++;return false;}
static unsigned joystick_calls;
int joystick_control(struct ciuki_joystick_control *) __attribute__((weak));
int joystick_hid_query(uint32_t,void *) __attribute__((weak));
int joystick_identity_query(struct ciuki_joystick_identity *q) __attribute__((weak));
int joystick_identity_query(struct ciuki_joystick_identity *q) {
    if(q->version!=1 || q->size!=sizeof(*q) || q->flags || q->session || !q->generation) return -EINVAL;
    if(q->device!=257 || q->generation!=7) return -ENODEV;
    q->flags=CIUKI_JOY_IDENTITY_UNIQUE;q->session=42;memset(q->identity,0x5a,32);return 0;
}
int joystick_control(struct ciuki_joystick_control *q) {
    joystick_calls++;q->device=257;q->attached=1;q->generation=7;q->axes=3;return 0;
}
int joystick_hid_query(uint32_t operation,void *p) {
    if(operation==INPUT_HID_GET_CAPS) {
        struct ciuki_hid_caps *c=p;
        c->classes=c->device==257 ? CIUKI_HID_JOYSTICK : CIUKI_HID_KEYBOARD;
        c->attached=1;c->axes=3;return 0;
    }
    struct ciuki_hid_state *state=p;state->attached=1;state->buttons=3;
    memset(state->keyboard,255,sizeof(state->keyboard));return 0;
}
/* Same host formatter boundary as diagnostics.c above. */
#define ksnprintf snprintf
#include "../../../src/kernel/proc/win32/system.c"
#undef ksnprintf
#include "../../../src/kernel/proc/win32/snapshot.c"
#ifndef W32_SYSCALL_SOURCE
#define W32_SYSCALL_SOURCE "../../../src/kernel/proc/win32/syscall.c"
#endif
/* fx-gtad3d round 5: the End Task report looks up a critical section's
 * owner with interrupts off (kernel_exit_threads_test.inc test_stop_report
 * counts lookups made with IF set). */
static unsigned stop_find_irq_on;
static struct proc_thread *stop_thread_find(struct process *p, uint32_t tid)
{
    if (host_flags & 0x200u) stop_find_irq_on++;
    return proc_thread_find(p, tid);
}
#define proc_thread_find stop_thread_find
#include W32_SYSCALL_SOURCE
#undef proc_thread_find
int px_getcwd_locked(struct px_node *n, char path[CIUKI_PATH_MAX]) { (void)n; strcpy(path, "/"); return 0; }
/* This fixture mocks the cwd endpoint; no volume admission or I/O occurs. */
void vfs_lock(struct vfs *v,uint32_t mask) { CHECK(!mask); fs_lock_take(&v->lock); }
void vfs_unlock(struct vfs *v) { fs_lock_drop(&v->lock); }
uint64_t deadline_after_ms(uint32_t ms) { return g_ticks + ms; }
static void (*on_kwait)(uint64_t deadline);
/* fx-syswait: the queue, predicate and deadline of a blocking wait. */
static void (*on_kwait_block)(struct kwait *q, bool (*p)(void *), void *arg, uint64_t deadline);
bool kwait_wait_until(struct kwait *q, bool (*p)(void *), void *arg, uint64_t deadline)
{ if(on_kwait && !p(arg))on_kwait(deadline); if(on_kwait_block && !p(arg))on_kwait_block(q,p,arg,deadline); (void)q; thread_context(); if(p(arg))return true; CHECK(deadline>=g_ticks); schedule();return p(arg); }
bool kwait_wait_ticket_until(struct kwait *q,kwait_cond_fn p,void *arg,uint64_t deadline,uint32_t *ticket)
{ (void)ticket;return kwait_wait_until(q,p,arg,deadline); }
static void vm_init(struct uaddr *u) { CHECK(!ua_init(u,u)); u->win32 = true; }
static struct ciuki_w32_vm request(uint32_t address, uint32_t bytes, uint32_t flags, uint32_t protect)
{ return (struct ciuki_w32_vm){ .address=address,.bytes=bytes,.flags=flags,.protect=protect }; }
static void test_memory(void)
{
    struct uaddr u; vm_init(&u);
    struct ciuki_w32_vm a = request(0x10003,0x1000,W32_MEM_RESERVE,W32_PAGE_READWRITE);
    CHECK(!w32_vm_alloc(&u,&a) && a.address==0x10000 && a.bytes==0x2000 && !u.backing && !u.as.pages);
    a = request(0x10fff,2,W32_MEM_COMMIT,W32_PAGE_EXECUTE_READWRITE);
    CHECK(!w32_vm_alloc(&u,&a) && a.address==0x10000 && a.bytes==0x2000 && u.backing==0);
    CHECK(ua_range(&u,0x10000,8192,PROT_READ|PROT_WRITE|PROT_EXEC));
    uint32_t value=0xfeed,read=0; CHECK(!ua_write(&u,0x10000,&value,4));
    a = request(0x10000,4096,W32_MEM_COMMIT,W32_PAGE_READONLY);
    CHECK(!w32_vm_alloc(&u,&a) && !ua_read(&u,&read,0x10000,4) && read==value && ua_find(&u,0x10000)->w32_protect==W32_PAGE_EXECUTE_READWRITE);
    a = request(0x10fff,2,0,W32_PAGE_NOACCESS);
    CHECK(!w32_vm_protect(&u,&a) && a.old_protect==W32_PAGE_EXECUTE_READWRITE && u.backing==1 && !u.as.pages);
    struct ciuki_w32_memory_info q;
    CHECK(!w32_vm_query(&u,0x10100,&q) && q.base==0x10000 && q.allocation_base==0x10000 && q.region_size==8192 && q.state==W32_MEM_COMMIT && q.protect==W32_PAGE_NOACCESS);
    a = request(0x10000,0,W32_MEM_DECOMMIT,0);
    CHECK(!w32_vm_free(&u,&a) && !u.backing && !u.as.tables);
    CHECK(!w32_vm_free(&u,&a));
    a = request(0x10000,4096,W32_MEM_COMMIT,W32_PAGE_READWRITE);
    CHECK(!w32_vm_alloc(&u,&a) && !ua_read(&u,&read,0x10000,4) && !read);
    a = request(0x10000,4096,W32_MEM_RELEASE,0); CHECK(w32_vm_free(&u,&a)==W32_STATUS_INVALID_PARAMETER);
    a.bytes=0;a.address++;CHECK(w32_vm_free(&u,&a)==W32_STATUS_CONFLICTING_ADDRESSES);
    a.address--;CHECK(!w32_vm_free(&u,&a) && !u.head && !u.backing);
    a=request(0,4096,W32_MEM_RESERVE|W32_MEM_COMMIT|W32_MEM_TOP_DOWN,W32_PAGE_READWRITE);
    CHECK(!w32_vm_alloc(&u,&a) && a.address==0x6fff0000);
    a=request(0x7fff0000,4096,W32_MEM_RESERVE,W32_PAGE_READWRITE);CHECK(w32_vm_alloc(&u,&a)==W32_STATUS_INVALID_PARAMETER);
    a=request(0,UINT32_MAX,W32_MEM_RESERVE,W32_PAGE_READWRITE);CHECK(w32_vm_alloc(&u,&a)==W32_STATUS_INVALID_PARAMETER);
    CHECK(ua_brk(&u,0)==-EPERM);struct ciuki_mmap_args n=map_args(4096,3);CHECK(ua_mmap(&u,&n)==-EPERM);
    ua_destroy(&u);
    /* Commit/protect cannot span two adjacent allocations. Pins prohibit all
     * backing/protection/release mutations through both public/internal calls. */
    vm_init(&u);
    for(unsigned i=0;i<2;i++){a=request(0x10000+i*65536,65536,W32_MEM_RESERVE|W32_MEM_COMMIT,W32_PAGE_READWRITE);CHECK(!w32_vm_alloc(&u,&a));}
    a=request(0x1f000,8192,0,W32_PAGE_READONLY);CHECK(w32_vm_protect(&u,&a)==W32_STATUS_CONFLICTING_ADDRESSES);
    CHECK(ua_range(&u,0x1f000,8192,PROT_WRITE));
    struct ua_pin pin;CHECK(!ua_pin(&u,&pin,0x10000,4,true));
    a=request(0x10000,0,W32_MEM_RELEASE,0);CHECK(w32_vm_free(&u,&a)==W32_STATUS_DEVICE_BUSY);ua_unpin(&u,&pin);
    a=request(0x10000,4096,0,W32_PAGE_GUARD|W32_PAGE_READWRITE);CHECK(!w32_vm_protect(&u,&a));
    struct process p={.memory=&u};struct proc_thread t={.process=&p};bool retry;
    CHECK(w32_guard_fault(&t,0x10000,&retry)==W32_EXCEPTION_GUARD && !retry && ua_range(&u,0x10000,1,PROT_WRITE));
    CHECK(w32_guard_fault(&t,0x10000,&retry)==W32_STATUS_ACCESS_VIOLATION);
    ua_destroy(&u);
    /* Allocation-failure sweep: initial reserve, split metadata, tables and
     * backing must all roll back, including partially committed reservations. */
    unsigned failures=0;
    for(int fail=0;fail<40;fail++){
        vm_init(&u);unsigned baseline=pages_used,blocks=heap_blocks;
        a=request(0,20*PAGE_SIZE,W32_MEM_RESERVE|W32_MEM_COMMIT,W32_PAGE_NOACCESS);
        alloc_fail=fail;uint32_t status=w32_vm_alloc(&u,&a);alloc_fail=-1;
        if(status){failures++;CHECK(status==W32_STATUS_NO_MEMORY && !u.head && !u.backing && !u.as.tables && pages_used==baseline && heap_blocks==blocks);}
        ua_destroy(&u);
    }
    CHECK(failures==3); /* area, object and one metadata block; data/PT faults tested separately */
    puts("w32 memory: rounding, W+X, noaccess commitment, repeated commit, queries, pins, zero recommit, guard, OOM rollback PASS");
}
static void test_records(void)
{
    uint32_t record[60]={0};struct ciuki_w32_header *h=(void*)record;
    for(unsigned op=1;op<=11;op++){
        memset(record,0,sizeof(record));*h=(struct ciuki_w32_header){1,w32_record_size(op),op,0};
        if(op>=3&&op<=5){struct ciuki_w32_vm *a=(void*)record;a->protect=op==4?0:4;a->flags=op==3?W32_MEM_RESERVE:op==4?W32_MEM_RELEASE:0;}
        if(op==11)((struct ciuki_w32_diagnostic*)record)->kind=1;
        CHECK(!w32_record_validate(record,h->size,true));
        CHECK(w32_record_validate(record,h->size,false)==-EPERM);
        CHECK(w32_record_validate(record,h->size-1,true)==-EINVAL);
        h->reserved=1;CHECK(w32_record_validate(record,h->size,true)==-EINVAL);h->reserved=0;
        h->version=2;CHECK(w32_record_validate(record,h->size,true)==-EINVAL);h->version=1;
    }
    *h=(struct ciuki_w32_header){1,16,0xffff,0};CHECK(w32_record_validate(record,16,true)==-ENOSYS);
    /* fx-areafix2 (trial upd12j, W32CORE exit 0x408): every action of the
     * file and system enumerations passes the copied-record check in its
     * minimal well-formed shape, and the next value is refused. The last
     * enumerators come from w32_core.h (test_kernel_core.py parses them), so
     * an action added later without its validator rule fails here: the
     * bounds had stopped at W32_F_COMM and W32_S_WRITE_MEMORY, refusing
     * FindFirst/NextChangeNotification, the time-zone record and
     * GetSystemPowerStatus with ERROR_INVALID_PARAMETER. */
#ifndef W32_TEST_LAST_FILE
#define W32_TEST_LAST_FILE W32_F_WATCH_NEXT
#endif
#ifndef W32_TEST_LAST_SYSTEM
#define W32_TEST_LAST_SYSTEM W32_S_EXIT_THREADS
#endif
    for(unsigned action=W32_F_OPEN;action<=(unsigned)W32_TEST_LAST_FILE+1;action++){
        struct ciuki_w32_file_args f={.header={1,sizeof(f),W32_FILE,0},.action=action};
        CHECK(w32_record_validate(&f,sizeof(f),true)==(action<=(unsigned)W32_TEST_LAST_FILE?0:-EINVAL));
    }
    for(unsigned action=W32_S_TIME;action<=(unsigned)W32_TEST_LAST_SYSTEM+1;action++){
        struct ciuki_w32_system_args s={.header={1,sizeof(s),W32_SYSTEM,0},.action=action};
        if(action==W32_S_JOYSTICK){s.low=0x10000;s.extra=sizeof(struct ciuki_joystick_control);}
        if(action==W32_S_TIME_ZONE){s.low=0x10000;s.extra=sizeof(struct ciuki_time_zone);}
        if(action==W32_S_PROCESS_INFO){s.low=0x10000;s.extra=sizeof(struct ciuki_w32_process_info);}
        CHECK(w32_record_validate(&s,sizeof(s),true)==(action<=(unsigned)W32_TEST_LAST_SYSTEM?0:-EINVAL));
    }
    {   /* The time-zone record as kernel32's k32_zone sends it, and its malformed shapes. */
        struct ciuki_w32_system_args s={.header={1,sizeof(s),W32_SYSTEM,0},.action=W32_S_TIME_ZONE,
                                        .low=0x10000,.extra=sizeof(struct ciuki_time_zone)};
        CHECK(!w32_record_validate(&s,sizeof(s),true));
        CHECK(w32_record_validate(&s,sizeof(s),false)==-EPERM);
        s.low=0;CHECK(w32_record_validate(&s,sizeof(s),true)==-EINVAL);s.low=0x10000;
        s.extra--;CHECK(w32_record_validate(&s,sizeof(s),true)==-EINVAL);s.extra++;
        s.high=1;CHECK(w32_record_validate(&s,sizeof(s),true)==-EINVAL);s.high=0;
        s.result=1;CHECK(w32_record_validate(&s,sizeof(s),true)==-EINVAL);s.result=0;
        s.action=W32_S_POWER;CHECK(w32_record_validate(&s,sizeof(s),true)==-EINVAL);   /* GetSystemPowerStatus sends outputs only */
        s.low=0;s.extra=0;CHECK(!w32_record_validate(&s,sizeof(s),true));
        s.value=1;CHECK(w32_record_validate(&s,sizeof(s),true)==-EINVAL);
    }
    puts("PASS fx-areafix2 copied-record bounds: every file and system action, time zone and power records");
    CHECK(w32_status(-EEXIST)==W32_STATUS_CONFLICTING_ADDRESSES && w32_last_error(w32_status(-EEXIST))==487);
    CHECK(w32_last_error(w32_status(-ENOEXEC))==193 && w32_last_error(w32_status(-EFAULT))==998);
    for(unsigned p=1;p<=128;p<<=1){uint32_t native;CHECK(!w32_protection(p,&native));CHECK(!w32_protection(p|W32_PAGE_NOCACHE,&native));}
    uint32_t native;CHECK(w32_protection(3,&native)==W32_STATUS_INVALID_PARAMETER);CHECK(w32_protection(0x101,&native)==W32_STATUS_INVALID_PARAMETER);CHECK(w32_protection(0x404,&native)==W32_STATUS_INVALID_PARAMETER);
    struct ciuki_w32_identity id={0};w32_identity(&id);CHECK(id.major==4&&id.minor==10&&id.build==2222&&id.platform==1&&id.get_version==0xc0000a04u&&!strcmp(id.csd," A ")&&id.directx==0x7000a);
    uint8_t desc[8];arch_w32_fs_encode(desc,0x12345678);CHECK(desc[0]==255&&desc[1]==31&&desc[2]==0x78&&desc[3]==0x56&&desc[4]==0x34&&desc[5]==0xf2&&desc[6]==0x40&&desc[7]==0x12);
    CHECK(w32_counter_sample(9,1193,false,1190)==9*1193+3);
    CHECK(w32_counter_sample(9,1190,true,1189)==10*1193+4);
    CHECK(w32_counter_sample(9,3,false,1191)==10*1193+2);
    CHECK(w32_counter_sample(UINT32_MAX,1193,false,1193)==(uint64_t)UINT32_MAX*1193);
    struct ciuki_w32_display_args display={.header={1,sizeof(display),W32_DISPLAY,0},.action=W32_DISPLAY_GRANT};
    CHECK(w32_record_size(W32_DISPLAY)==80);
    CHECK(!w32_record_validate(&display,sizeof(display),false));
    display.token=1;CHECK(w32_record_validate(&display,sizeof(display),true)==-EINVAL);
    display.token=0;display.action=W32_DISPLAY_FRAME;
    CHECK(!w32_record_validate(&display,sizeof(display),true));
    display.surface.width=1;CHECK(w32_record_validate(&display,sizeof(display),true)==-EINVAL);
    display.surface.width=0;
    /* fx-hlfix: a damaged FRAME (first=y<<16|x, count=height<<16|width) is
     * a valid record; USER's GDI presenter sends one per GDI paint on a
     * leased screen. Before, the validator refused it before dispatch. */
    display.first=100u|100u<<16;display.count=10u|4u<<16;
    CHECK(!w32_record_validate(&display,sizeof(display),true));
    CHECK(!w32_record_validate(&display,sizeof(display),false)); /* native presenters too */
    display.count=10u;CHECK(w32_record_validate(&display,sizeof(display),true)==-EINVAL); /* zero height */
    display.count=4u<<16;CHECK(w32_record_validate(&display,sizeof(display),true)==-EINVAL); /* zero width */
    display.count=0;CHECK(w32_record_validate(&display,sizeof(display),true)==-EINVAL); /* origin without size */
    display.first=0;display.count=1u|1u<<16;
    display.action=W32_DISPLAY_GAMMA;CHECK(w32_record_validate(&display,sizeof(display),true)==-EINVAL);
    /* fx-d3dsav round 2: GAMMA first=0 or W32_DISPLAY_GAMMA_HARDWARE, no count. */
    display.count=0;CHECK(!w32_record_validate(&display,sizeof(display),true));
    display.first=W32_DISPLAY_GAMMA_HARDWARE;CHECK(!w32_record_validate(&display,sizeof(display),true));
    display.first=2;CHECK(w32_record_validate(&display,sizeof(display),true)==-EINVAL);
    display.first=0;display.count=1u|1u<<16;
    display.action=W32_DISPLAY_PALETTE;CHECK(!w32_record_validate(&display,sizeof(display),true));
    display.error=1;CHECK(w32_record_validate(&display,sizeof(display),true)==-EINVAL);
    display=(struct ciuki_w32_display_args){.header={1,sizeof(display),W32_DISPLAY,0},.action=W32_DISPLAY_CAPTURE};
    CHECK(!w32_record_validate(&display,sizeof(display),false));
    display.address=4096;display.count=640*480*4;CHECK(!w32_record_validate(&display,sizeof(display),false));
    display.first=1;CHECK(w32_record_validate(&display,sizeof(display),false)==-EINVAL);display.first=0;
    display.address=0;CHECK(w32_record_validate(&display,sizeof(display),false)==-EINVAL);
    struct ciuki_w32_system_args feedback={.header={1,sizeof(feedback),W32_SYSTEM,0},.action=W32_S_LAUNCH_FEEDBACK};
    CHECK(!w32_record_validate(&feedback,sizeof(feedback),false));
    CHECK(!w32_record_validate(&feedback,sizeof(feedback),true));
    feedback.high=1;CHECK(w32_record_validate(&feedback,sizeof(feedback),false)==-EINVAL);feedback.high=0;
    feedback.action=W32_S_TIME;CHECK(w32_record_validate(&feedback,sizeof(feedback),false)==-EPERM);
    feedback.action=W32_S_LAUNCH_IDLE;CHECK(!w32_record_validate(&feedback,sizeof(feedback),true));
    CHECK(w32_record_validate(&feedback,sizeof(feedback),false)==-EINVAL);
    puts("w32 records: all sizes, versions, reserved fields, personality, protections, errors, identity, FS encoding, PIT rollover, display transport PASS");
}
static void test_fpu(void)
{
    for(unsigned mode=0;mode<3;mode++){
        g_cpu_fxsr=mode!=0;g_cpu_sse=mode==2;fpu_init();
        uint8_t images[3][512] __attribute__((aligned(16)));
        struct task tasks[3]={{.fpu_area=images[0]},{.fpu_area=images[1],.win32=true},{.fpu_area=images[2]}};
        g_current=&tasks[1];fpu_task_switch(g_current);fpu_handle_nm();
        CHECK(*(uint16_t*)hardware==0x27f);CHECK(!!(fake_cr4&CR4_OSFXSR)==(mode==2));
        memset(hardware+160,0x53,128);
        g_current=&tasks[0];fpu_task_switch(g_current);CHECK(!(fake_cr4&(CR4_OSFXSR|CR4_OSXMMEXCPT)));
        fpu_handle_nm();CHECK(*(uint16_t*)hardware==0x37f);
        if(mode)for(unsigned i=160;i<288;i++)CHECK(tasks[1].fpu_area[i]==0x53);
        /* Native/DPMI-style task -> Win32 with the old owner still resident. */
        g_current=&tasks[1];fpu_task_switch(g_current);fpu_handle_nm();
        if(mode)for(unsigned i=160;i<288;i++)CHECK(hardware[i]==0x53);
        struct ciuki_w32_context c={.flags=W32_CONTEXT_FULL|W32_CONTEXT_FLOAT};fpu_w32_export(g_current,&c);
        CHECK(!fpu_is_owner(g_current)&&fake_cr0&CR0_TS);
        if(mode)for(unsigned i=160;i<288;i++)CHECK(c.extended[i]==0x53);
        fpu_task_release(&tasks[1]);g_current=&tasks[2];fpu_task_switch(g_current);fpu_handle_nm();
        if(mode)for(unsigned i=160;i<288;i++)CHECK(!hardware[i]);
        fpu_task_release(&tasks[2]);
    }
    /* fx-swgl-sse: two independently dirty Win32 owners, a native interlude
     * which clears both CR4 SSE bits, and 1000 lazy round trips. */
    g_cpu_fxsr=g_cpu_sse=true;fpu_init();
    uint8_t areas[3][512] __attribute__((aligned(16)));
    uint8_t expected[2][128];
    struct task pair[3]={{.fpu_area=areas[0],.win32=true},
        {.fpu_area=areas[1],.win32=true},{.fpu_area=areas[2]}};
    for(unsigned thread=0;thread<2;thread++) {
        g_current=&pair[thread];fpu_task_switch(g_current);fpu_handle_nm();
        CHECK((fake_cr4&(CR4_OSFXSR|CR4_OSXMMEXCPT))==(CR4_OSFXSR|CR4_OSXMMEXCPT));
        for(unsigned k=0;k<128;k++) hardware[160+k]=expected[thread][k]=(uint8_t)(k*37+thread*71);
        *(uint32_t*)(hardware+24)=0x1f80u+(thread<<13);
    }
    for(unsigned round=0;round<1000;round++) {
        g_current=&pair[2];fpu_task_switch(g_current);fpu_handle_nm();
        CHECK(!(fake_cr4&(CR4_OSFXSR|CR4_OSXMMEXCPT)));
        for(unsigned thread=0;thread<2;thread++) {
            g_current=&pair[thread];fpu_task_switch(g_current);fpu_handle_nm();
            CHECK(!memcmp(hardware+160,expected[thread],128));
            CHECK(*(uint32_t*)(hardware+24)==0x1f80u+(thread<<13));
        }
    }
    for(unsigned k=0;k<3;k++) fpu_task_release(&pair[k]);
    g_current=&controller;
    puts("w32 FPU: non-FXSR, FXSR-only, SSE; lazy native/Win32/VM owner save, release, initialization and CR4 policy PASS");
}
/* fx-hlnew item 3 (trial upd12o: c000008f, STATUS_FLOAT_INEXACT_RESULT, in
 * hl.exe+3e1da after "fmuls 0.001" and in opengl32.dll+d56cb after Mesa's
 * "fld1; fdivp" for 1/DepthMax). Windows starts every thread with the x87
 * control word 027F and MXCSR 1F80, every exception masked (Intel SDM Vol. 1
 * 8.1.5 and 10.2.3; Wine 10.0 dlls/msvcrt/math.c _fpreset), so an inexact
 * result only sets the sticky PE flag. These run the inexact operations of
 * both trap sites on the host CPU with the control words a new Win32 thread
 * gets from the lazy FPU switch, without trapping: x87 exceptions are
 * deferred to the next waiting instruction (SDM Vol. 1 8.6), so ES (FSW bit 7)
 * set after FDIV is exactly "the next FP instruction would raise #MF". */
static uint16_t x87_inexact_status(uint16_t cw)
{
    uint16_t saved, sw; const double three = 3.0;
    __asm__ volatile("fnstcw %0" : "=m"(saved));
    __asm__ volatile("fnclex\n\tfldcw %0" :: "m"(cw));
    __asm__ volatile("fld1\n\tfdivl %1\n\tfnstsw %0\n\tfnclex\n\tfstp %%st(0)" : "=m"(sw) : "m"(three));
    __asm__ volatile("fnclex\n\tfldcw %0" :: "m"(saved));
    return sw;
}
static uint32_t sse_inexact_mxcsr(uint32_t mxcsr)
{
    uint32_t saved, after, start = mxcsr & ~0x3fu; const float one = 1.0f, three = 3.0f;
    __asm__ volatile("stmxcsr %0" : "=m"(saved));
    __asm__ volatile("ldmxcsr %1\n\tmovss %2,%%xmm0\n\tdivss %3,%%xmm0\n\tstmxcsr %0"
                     : "=m"(after) : "m"(start), "m"(one), "m"(three) : "xmm0");
    __asm__ volatile("ldmxcsr %0" :: "m"(saved));
    return after;
}
static unsigned hlnew_fpu_records;
static void hlnew_klog(const char *fmt) { if (strstr(fmt, "[win32] fpu-unmasked ")) hlnew_fpu_records++; }
static void test_fpu_hlnew(void)
{
    g_cpu_fxsr = g_cpu_sse = true; fpu_init();
    uint8_t areas[3][512] __attribute__((aligned(16)));
    struct task th[3] = {{.fpu_area = areas[0], .win32 = true}, {.fpu_area = areas[1], .win32 = true},
                         {.fpu_area = areas[2]}};
    /* Two new Win32 threads: the first FP instruction of each. */
    for (unsigned k = 0; k < 2; k++) {
        g_current = &th[k]; fpu_task_switch(g_current); fpu_handle_nm();
        uint16_t cw = *(uint16_t *)hardware; uint32_t mxcsr; memcpy(&mxcsr, hardware + 24, 4);
        CHECK(cw == 0x27f && mxcsr == 0x1f80);
        uint16_t sw = x87_inexact_status(cw);
        CHECK((sw & 0x20) && !(sw & 0x80));          /* PE flagged, nothing pending */
        CHECK(sse_inexact_mxcsr(mxcsr) & 0x20);       /* PE flagged; a #XM would end the test */
    }
    /* Negative control: the trial's state (PM clear) leaves #MF pending, and
     * the kernel names it STATUS_FLOAT_INEXACT_RESULT as in the trial. */
    CHECK(x87_inexact_status(0x0040) & 0x80);
    CHECK(x87_inexact_status(0x027f & ~0x20) & 0x80);
    CHECK(w32_exception_code(16, false, 0x0040, 0xa0, 0) == 0xc000008f);
    CHECK(w32_exception_code(19, false, 0, 0, 0x1f80 & ~0x1000u) == 0xc00002b5);
    /* The lazy saves note the first unmasked state of a Win32 thread only. */
    uint64_t saved_ticks = g_ticks;
    g_current = &th[2]; fpu_task_switch(g_current); fpu_handle_nm();       /* saves th[1]: masked */
    CHECK(!th[1].fpu_unmask_ms);
    *(uint16_t *)hardware = 0x0040;                                         /* a native task's own choice */
    g_current = &th[0]; fpu_task_switch(g_current); fpu_handle_nm();
    CHECK(!th[2].fpu_unmask_ms);
    *(uint16_t *)hardware = 0x0040; g_ticks = 4242;                         /* the program unmasked everything */
    g_current = &th[1]; fpu_task_switch(g_current); fpu_handle_nm();
    CHECK(th[0].fpu_unmask_ms == (4242u | 1u) && th[0].fpu_unmask_state == (0x0040u | 0x1f80u << 16));
    uint32_t sse_unmasked = 0x1f80 & ~0x1000u; memcpy(hardware + 24, &sse_unmasked, 4); g_ticks = 5000;
    g_current = &th[0]; fpu_task_switch(g_current); fpu_handle_nm();       /* th[1]: SSE PM clear */
    CHECK(th[1].fpu_unmask_ms == (5000u | 1u) && th[1].fpu_unmask_state == (0x027fu | 0x0f80u << 16));
    *(uint16_t *)hardware = 0x027f; g_ticks = 6000;
    g_current = &th[1]; fpu_task_switch(g_current); fpu_handle_nm();
    CHECK(th[0].fpu_unmask_ms == (4242u | 1u));                             /* the first one stays */
    /* fpu_w32_export (exception delivery, GetThreadContext) notes it too. */
    struct task late = {.fpu_area = areas[2], .win32 = true};
    g_current = &late; fpu_task_switch(g_current); fpu_handle_nm();
    *(uint16_t *)hardware = 0x0060; g_ticks = 7000;
    struct ciuki_w32_context c = {.flags = W32_CONTEXT_FULL | W32_CONTEXT_FLOAT}; fpu_w32_export(&late, &c);
    CHECK(late.fpu_unmask_ms == (7000u | 1u) && (c.floating.control & 0xffff) == 0x0060);
    /* One record per thread through the activity queue. */
    void (*saved_klog)(const char *) = on_klog; on_klog = hlnew_klog; hlnew_fpu_records = 0;
    th[0].w32_activity_valid = true; th[0].w32_activity_pid = 7; th[0].w32_activity_tid = 9;
    th[0].w32_activity_start = 0; g_ticks = 8000;
    w32_activity_tick(&th[0]); w32_activity_poll();
    CHECK(hlnew_fpu_records == 1 && th[0].fpu_unmask_reported);
    th[0].w32_activity_start = 0; g_ticks = 9500;
    w32_activity_tick(&th[0]); w32_activity_poll();
    CHECK(hlnew_fpu_records == 1);
    on_klog = saved_klog; g_ticks = saved_ticks;
    for (unsigned k = 0; k < 3; k++) fpu_task_release(&th[k]);
    fpu_task_release(&late);
    g_current = &controller;
    puts("PASS fx-hlnew FPU: new Win32 threads start with FCW 027F and MXCSR 1F80; x87 and SSE inexact operations flag PE without a trap; PM clear is c000008f; first unmasked state noted once");
}
/* fx-hlnew round 2 (lead decision 2026-11-23, item 1): the restore paths that
 * can give a Win32 thread a control word with the precision mask clear.
 * (1) A CONTEXT whose flags name the FPU over a FloatSave or ExtendedRegisters
 * nobody filled (NtContinue, NtRaiseException, SetThreadContext): the kernel
 * took it and its sanitizer turned the control word 0 into 0040 (every x87
 * exception unmasked), MXCSR 0. (2) A lazy save area that is zero when the
 * thread runs again (overwritten after the save): FXRSTOR loads FCW 0 and
 * MXCSR 0. Both now keep or restore Windows' initial words, with a record.
 * (3) Windows' order (ReactOS ntoskrnl/ke/i386/context.c KeContextToKframes):
 * FloatSave is converted into the FXSAVE area after ExtendedRegisters, MXCSR
 * and XMM untouched, so a handler's FloatSave mask reaches the thread and an
 * RtlUnwind CONTEXT (FLOAT only) keeps MXCSR/XMM. */
static unsigned hlnew2_repairs, hlnew2_contexts;
static void hlnew2_klog(const char *fmt)
{
    if (strstr(fmt, "[win32] fpu-repair ")) hlnew2_repairs++;
    if (strstr(fmt, "[win32] fpu-context ")) {
        CHECK(strstr(fmt, "zero_fcw=") && strstr(fmt, "applied=caller-state"));
        CHECK(!strstr(fmt, "kept=thread-state"));
        hlnew2_contexts++;
    }
}
static uint16_t ext16(const struct ciuki_w32_context *c, unsigned at) { uint16_t v; memcpy(&v, c->extended + at, 2); return v; }
static uint32_t ext32(const struct ciuki_w32_context *c, unsigned at) { uint32_t v; memcpy(&v, c->extended + at, 4); return v; }
static uint16_t hw16(unsigned at) { uint16_t v; memcpy(&v, hardware + at, 2); return v; }
static uint32_t hw32(unsigned at) { uint32_t v; memcpy(&v, hardware + at, 4); return v; }
/* fx-cxfpu P1: conflicting caller images, not just matching captured state. */
static void test_context_extended_precedence(void)
{
    struct ciuki_w32_context live = {.flags = W32_CONTEXT_FULL | W32_CONTEXT_FLOAT | W32_CONTEXT_EXTENDED};
    live.floating.control = 0x027f;
    for (unsigned zero_float = 0; zero_float < 2; zero_float++) {
        struct ciuki_w32_context user = live, state = live;
        user.floating.control = zero_float ? 0 : 0x027f;
        user.floating.status = 0x3800; user.floating.tag = 0xfffc;
        memset(user.floating.registers, 0xab, 80);
        user.extended[0] = 0x7f; user.extended[1] = 0x03;
        user.extended[2] = 0x00; user.extended[3] = 0x28; user.extended[4] = 0x80;
        memset(user.extended + 32, 0xcd, 10);
        uint32_t mx = 0x9f80; memcpy(user.extended + 24, &mx, 4);
        memset(user.extended + 160, 0xef, 128);
        CHECK(!w32_context_apply(&state, &user, true, 0xffbf));
        CHECK(ext16(&state, 0) == 0x037f && ext16(&state, 2) == 0x2800 && state.extended[4] == 0x80);
        CHECK(!memcmp(state.extended + 32, user.extended + 32, 10));
        CHECK(ext32(&state, 24) == mx && !memcmp(state.extended + 160, user.extended + 160, 128));
        CHECK(!memcmp(&state.floating, &live.floating, sizeof(live.floating)));
    }
    puts("PASS fx-cxfpu P1: ExtendedRegisters wins over conflicting FloatSave, including zero FCW in the ignored FloatSave");
}
/* fx-cxfpu P2: a zero input FCW selects real state; only reserved bits change. */
static void test_context_zero_fcw(void)
{
    struct ciuki_w32_context live = {.flags = W32_CONTEXT_FULL | W32_CONTEXT_FLOAT | W32_CONTEXT_EXTENDED};
    live.floating.control = 0x027f; live.extended[0] = 0x7f; live.extended[1] = 0x02;
    uint32_t mx = 0x9f80; memcpy(live.extended + 24, &mx, 4);
    memset(live.extended + 160, 0x5a, 128);
    for (unsigned both = 0; both < 2; both++) {
        struct ciuki_w32_context user = live, state = live;
        user.flags = W32_CONTEXT_EXTENDED | (both ? W32_CONTEXT_FLOAT : 0);
        user.extended[0] = user.extended[1] = 0;
        user.extended[2] = 0x20; user.extended[4] = 1;
        memset(user.extended + 32, 0xbc, 10); memset(user.extended + 160, 0xcd, 128);
        CHECK(w32_context_apply(&state, &user, true, 0xffbf) == W32_CONTEXT_FP_ZERO_EXTENDED);
        CHECK(ext16(&state, 0) == 0x0040 && ext16(&state, 2) == 0x20 && state.extended[4] == 1);
        CHECK(!memcmp(state.extended + 32, user.extended + 32, 10));
        CHECK(ext32(&state, 24) == mx && !memcmp(state.extended + 160, user.extended + 160, 128));
    }
    for (unsigned fxsr = 0; fxsr < 2; fxsr++) {
        struct ciuki_w32_context user = live, state = live;
        if (!fxsr) state.flags = W32_CONTEXT_FULL | W32_CONTEXT_FLOAT;
        user.flags = W32_CONTEXT_FLOAT; user.floating.control = 0;
        user.floating.status = 0x3800; user.floating.tag = 0xfffc;
        memset(user.floating.registers, 0xab, 80);
        CHECK(w32_context_apply(&state, &user, fxsr, 0xffbf) == W32_CONTEXT_FP_ZERO_FLOAT);
        CHECK(state.floating.control == 0x0040 && state.floating.status == 0x3800 && state.floating.tag == 0xfffc);
        CHECK(!memcmp(state.floating.registers, user.floating.registers, 80));
        if (fxsr) {
            CHECK(ext16(&state, 0) == 0x0040 && ext16(&state, 2) == 0x3800 && state.extended[4] == 1);
            for (unsigned k = 0; k < 8; k++) CHECK(!memcmp(state.extended + 32 + k * 16, user.floating.registers + k * 10, 10));
            CHECK(ext32(&state, 24) == mx && !memcmp(state.extended + 160, live.extended + 160, 128));
        }
    }
    puts("PASS fx-cxfpu P2: zero FCW applies selected x87/XMM state with masks preserved, with and without FXSR");
}
static uint16_t x87_stored_cw(uint16_t cw)
{
    uint16_t saved, out;
    __asm__ volatile("fnstcw %0" : "=m"(saved));
    __asm__ volatile("fnclex\n\tfldcw %1\n\tfnstcw %0" : "=m"(out) : "m"(cw));
    __asm__ volatile("fnclex\n\tfldcw %0" :: "m"(saved));
    return out;
}
static void test_fpu_hlnew_round2(void)
{
    /* Hardware normalizes reserved bit 6. This is an invariant of a
     * kernel-owned save image, not a sentinel for caller-supplied CONTEXT. */
    CHECK(x87_stored_cw(0x0000) & 0x40);
    CHECK(x87_stored_cw(0x037f) == 0x037f);
    g_cpu_fxsr = g_cpu_sse = true; fpu_init();
    uint8_t areas[3][512] __attribute__((aligned(16)));
    memset(areas, 0xcc, sizeof(areas));
    struct task tk = {.fpu_area = areas[0], .win32 = true}, other = {.fpu_area = areas[1], .win32 = true},
                native = {.fpu_area = areas[2]};
    /* The thread's live state: Windows' initial words, a program MXCSR
     * (FTZ, all masked; DAZ is outside the
     * fixture's MXCSR_MASK FFBF, as on early Pentium III) and XMM data. */
    g_current = &tk; fpu_task_switch(g_current); fpu_handle_nm();
    uint32_t live_mx = 0x9f80; memcpy(hardware + 24, &live_mx, 4);
    for (unsigned k = 0; k < 128; k++) hardware[160 + k] = (uint8_t)(0xa5 ^ k);
    struct ciuki_w32_context live; memset(&live, 0, sizeof(live));
    live.flags = W32_CONTEXT_FULL | W32_CONTEXT_FLOAT; live.eip = 0x401000;
    fpu_w32_export(&tk, &live);
    CHECK((live.flags & 0x20) && (live.floating.control & 0xffff) == 0x27f);
    CHECK(ext16(&live, 0) == 0x27f && ext32(&live, 24) == 0x9f80);
    struct process proc; memset(&proc, 0, sizeof(proc)); proc.pid = 77;
    struct proc_thread th; memset(&th, 0, sizeof(th)); th.tid = 78; th.process = &proc; th.task = &tk;
    struct trap_frame tf = {.gs = 0x23, .fs = 0x4b, .es = 0x23, .ds = 0x23, .cs = 0x1b, .user_ss = 0x23,
                            .eip = 0x401000, .user_esp = 0x12f000, .eflags = 0x202};
    void (*saved_klog)(const char *) = on_klog; on_klog = hlnew2_klog; hlnew2_repairs = hlnew2_contexts = 0;
    struct ciuki_w32_context user = live, state = live;
    /* The trial's cause: an RtlUnwind/RtlRaiseException CONTEXT (flags
     * 0x1000f, FloatSave captured by FNSAVE: 027F) continued. The merge used
     * to drop the extended image, the sanitizer zeroed it and fpu_w32_import
     * tested "flags & W32_CONTEXT_EXTENDED" (0x10020: true for every
     * CONTEXT), so the thread resumed with FCW 0000 and MXCSR 0 and the next
     * inexact operation raised c000008f (hl.exe after the engine's failed
     * start unwound; opengl32.dll under Worms' DirectDraw setup). */
    user = live; user.flags = 0x1000f; memset(user.extended, 0, 512); user.eip = 0x401300;
    CHECK(w32_continue(&th, &tf, &user) && tf.eip == 0x401300 && !hlnew2_contexts);
    g_current = &tk; fpu_task_switch(g_current); fpu_handle_nm();
    if (hw16(0) != 0x27f || hw32(24) != 0x9f80) { printf("fx-hlnew: RtlUnwind continue left FCW %04x MXCSR %08x\n", hw16(0), hw32(24)); fflush(stdout); }
    CHECK(hw16(0) == 0x27f && hw32(24) == 0x9f80 && !(x87_inexact_status(hw16(0)) & 0x80));
    /* fpu_w32_import alone: a FLOAT-only CONTEXT is its legacy image (x87
     * from FloatSave, MXCSR from the initial image), never the zeroed
     * extended bytes beside it. */
    struct ciuki_w32_context legacy_only = live; legacy_only.flags = W32_CONTEXT_FULL | W32_CONTEXT_FLOAT;
    memset(legacy_only.extended, 0, 512);
    fpu_w32_import(&tk, &legacy_only);
    g_current = &tk; fpu_task_switch(g_current); fpu_handle_nm();
    if (hw16(0) != 0x27f || hw32(24) != 0x1f80) { printf("fx-hlnew: FLOAT-only import left FCW %04x MXCSR %08x\n", hw16(0), hw32(24)); fflush(stdout); }
    CHECK(hw16(0) == 0x27f && hw32(24) == 0x1f80 && tk.fpu_repair_count == 0);
    fpu_w32_import(&tk, &live);            /* back to the thread's own state */
    /* fx-cxfpu: conflicting images and zero caller FCW are covered by
     * test_context_extended_precedence/test_context_zero_fcw. A FLOAT-only
     * continuation still merges into the thread's current SSE state. */
    /* FLOAT only (RtlUnwind/RtlRaiseException): x87 from FloatSave, the
     * tag word converted (ST in physical 0 valid only), registers in
     * logical order with zero padding; MXCSR and XMM stay the thread's
     * (they used to become 1F80 and zero), stack bytes past FloatSave ignored. */
    user = live; user.flags = 0x1000f; memset(user.extended, 0x5a, 512);
    user.floating.control = 0x037f; user.floating.tag = 0xfffc; user.floating.status = 0x3800;
    user.floating.error_selector = 0x05d9001bu; user.floating.error_offset = 0x401020;
    for (unsigned k = 0; k < 80; k++) user.floating.registers[k] = (uint8_t)(k + 1);
    state = live;
    CHECK(!w32_context_apply(&state, &user, true, 0xffbf) && (state.flags & 0x20));
    CHECK(ext16(&state, 0) == 0x037f && ext16(&state, 2) == 0x3800 && state.extended[4] == 0x01);
    CHECK(ext16(&state, 6) == 0x05d9 && ext32(&state, 8) == 0x401020 && !ext16(&state, 12)); /* FCS: the kernel owns selectors */
    for (unsigned i = 0; i < 8; i++) {
        CHECK(!memcmp(state.extended + 32 + 16 * i, user.floating.registers + 10 * i, 10));
        for (unsigned b = 10; b < 16; b++) CHECK(!state.extended[32 + 16 * i + b]);
    }
    CHECK(ext32(&state, 24) == 0x9f80);
    for (unsigned k = 0; k < 128; k++) CHECK(state.extended[160 + k] == (uint8_t)(0xa5 ^ k));
    /* Without FXSR the legacy image stays the state to load. */
    struct ciuki_w32_context plain = live; plain.flags = W32_CONTEXT_FULL | W32_CONTEXT_FLOAT;
    CHECK(!w32_context_apply(&plain, &user, false, 0) && !(plain.flags & 0x20));
    CHECK((plain.floating.control & 0xffff) == 0x037f);
    /* End to end through NtContinue: a requested zero FCW becomes 0040
     * (masks unchanged), with its register payload and the thread's SSE
     * state preserved; the diagnostic is once per thread and operation. */
    user = live; memset(&user.floating, 0, sizeof(user.floating)); user.flags = 0x1000f; user.eip = 0x401234;
    user.floating.tag = 0xfffc; memset(user.floating.registers, 0xcd, 10);
    CHECK(w32_continue(&th, &tf, &user) && tf.eip == 0x401234 && hlnew2_contexts == 1);
    CHECK(w32_continue(&th, &tf, &user) && hlnew2_contexts == 1);
    w32_fpu_context_note(&th, 1, W32_CONTEXT_FP_ZERO_EXTENDED, 0x401234);
    w32_fpu_context_note(&th, 2, W32_CONTEXT_FP_ZERO_FLOAT, 0x401234);
    w32_fpu_context_note(&th, 1, W32_CONTEXT_FP_ZERO_FLOAT, 0x401234);
    CHECK(hlnew2_contexts == 3 && tk.fpu_context_noted == 7);
    g_current = &tk; fpu_task_switch(g_current); fpu_handle_nm();
    CHECK(hw16(0) == 0x0040 && hw32(24) == 0x9f80 && (x87_inexact_status(hw16(0)) & 0x80));
    CHECK(!memcmp(hardware + 32, user.floating.registers, 10) && hardware[4] == 1 && !tk.fpu_repair_count);
    /* (2) The lazy area overwritten while the thread is switched out. A plain
     * FXRSTOR would load FCW 0: #MF pending after an inexact operation. */
    g_current = &other; fpu_task_switch(g_current); fpu_handle_nm();
    CHECK(tk.fpu_valid && hw16(0) == 0x27f);
    memset(areas[0], 0, 512);
    CHECK(x87_inexact_status(0) & 0x80);
    uint64_t saved_ticks = g_ticks; g_ticks = 12345;
    g_current = &tk; fpu_task_switch(g_current); fpu_handle_nm();
    CHECK(hw16(0) == 0x27f && hw32(24) == 0x1f80 && hardware[4] == 0);
    CHECK(tk.fpu_repair_ms == (12345u | 1u) && tk.fpu_repair_count == 1);
    CHECK(((tk.fpu_repair_state >> 16) & 0xff) == 1 && (tk.fpu_repair_state >> 24) == 1);
    CHECK(!(x87_inexact_status(hw16(0)) & 0x80));
    /* MXCSR bits the processor refuses (FXRSTOR would #GP in the kernel). */
    g_current = &other; fpu_task_switch(g_current); fpu_handle_nm();
    uint32_t refused = 0xffff1f80u; memcpy(areas[0] + 24, &refused, 4); g_ticks = 13000;
    g_current = &tk; fpu_task_switch(g_current); fpu_handle_nm();
    CHECK(hw16(0) == 0x27f && hw32(24) == 0x1f80 && tk.fpu_repair_count == 2 && tk.fpu_repair_ms == (12345u | 1u));
    /* The export path (exception delivery, GetThreadContext) repairs too. */
    g_current = &other; fpu_task_switch(g_current); fpu_handle_nm();
    memset(areas[0], 0, 512);
    struct ciuki_w32_context exported = {.flags = W32_CONTEXT_FULL | W32_CONTEXT_FLOAT};
    fpu_w32_export(&tk, &exported);
    CHECK((exported.floating.control & 0xffff) == 0x27f && ext16(&exported, 0) == 0x27f && tk.fpu_repair_count == 3);
    /* A native task's unfilled area gets the native word. */
    g_current = &native; fpu_task_switch(g_current); fpu_handle_nm();
    g_current = &other; fpu_task_switch(g_current); fpu_handle_nm();
    memset(areas[2], 0, 512);
    g_current = &native; fpu_task_switch(g_current); fpu_handle_nm();
    CHECK(hw16(0) == 0x37f && native.fpu_repair_count == 1);
    /* A filled area is never touched: a program's own unmasked word stays
     * (Windows lets a program unmask its exceptions). */
    g_current = &tk; fpu_task_switch(g_current); fpu_handle_nm();
    uint16_t own = 0x0060; memcpy(hardware, &own, 2);
    g_current = &other; fpu_task_switch(g_current); fpu_handle_nm();
    g_current = &tk; fpu_task_switch(g_current); fpu_handle_nm();
    CHECK(hw16(0) == 0x0060 && tk.fpu_repair_count == 3);
    /* One fpu-repair record per thread through the activity queue. */
    tk.w32_activity_valid = true; tk.w32_activity_pid = 77; tk.w32_activity_tid = 78;
    tk.w32_activity_start = 0; g_ticks = 20000;
    w32_activity_tick(&tk); w32_activity_poll();
    CHECK(hlnew2_repairs == 1 && tk.fpu_repair_reported);
    tk.w32_activity_start = 0; g_ticks = 21500;
    w32_activity_tick(&tk); w32_activity_poll();
    CHECK(hlnew2_repairs == 1);
    on_klog = saved_klog; g_ticks = saved_ticks;
    fpu_task_release(&tk); fpu_task_release(&other); fpu_task_release(&native);
    g_current = &controller;
    puts("PASS fx-hlnew round 2 FPU: FLOAT-only keeps MXCSR/XMM; zero caller FCW applies as 0040 with its payload; kernel-owned zero lazy area restores 027F/1F80 (native 037F), refused MXCSR bits cleared; truthful fpu-context and fpu-repair recorded once");
}
static void test_context_xp(bool rf)
{
    struct trap_frame tf={.vector=13,.err=0x0a,.eip=0x401000,.user_esp=0x12ff00,
        .cs=0x1b,.user_ss=0x23,.eflags=0x10347};
    struct ciuki_w32_context c;
    w32_context_capture(&c,&tf);
    if(rf){
        CHECK(c.eflags==0x10347);
        struct ciuki_w32_context resumed=c;
        w32_context_apply(&resumed,&c,false,0);
        CHECK(resumed.eflags==0x10347);
    }else{
        CHECK(c.flags==0x1001f);
        for(unsigned n=0;n<6;n++)CHECK(!c.debug[n]);
    }
    CHECK(c.eip==0x401000&&c.esp==0x12ff00);
    puts("PASS R17 XP context snapshot");
}
static void test_context(void)
{
    struct uaddr u;vm_init(&u);struct ciuki_w32_vm a=request(0x400000,4096,W32_MEM_RESERVE|W32_MEM_COMMIT,W32_PAGE_EXECUTE_READWRITE);CHECK(!w32_vm_alloc(&u,&a));
    struct trap_frame tf={.gs=0x23,.fs=0x4b,.es=0x23,.ds=0x23,.cs=0x1b,.user_ss=0x23,.eip=0x400000,.user_esp=0x400800,.eflags=0x202};
    struct ciuki_w32_context good,c;w32_context_capture(&good,&tf);
    /* w32crash: RtlCaptureContext (flags 0x1000f) leaves Dr0-Dr7 and the
     * FXSAVE area as the stack held them; NtContinue/NtRaiseException take
     * only the named parts and never refuse (trial upd12f: c000000d). */
    struct ciuki_w32_context state=good,user=good;
    for(unsigned i=0;i<6;i++)user.debug[i]=0x20a7c1e8u+i;memset(user.extended,0x5a,512);
    user.flags=0x1000f;user.eax=0x1234;user.eip=0x400010;user.esp=0x4007f0;
    w32_context_apply(&state,&user,false,0);
    CHECK(state.eax==0x1234&&state.eip==0x400010&&state.esp==0x4007f0);
    for(unsigned i=0;i<6;i++)CHECK(!state.debug[i]);
    for(unsigned i=0;i<512;i++)CHECK(!state.extended[i]);
    CHECK(state.flags==(W32_CONTEXT_FULL|W32_CONTEXT_FLOAT|0x10u));
    /* Selectors and system EFLAGS bits are forced, the user bits (ID) kept;
     * EIP/ESP are the program's (a bad one faults in ring 3, as on Windows,
     * heap code included: Windows 98 has no no-execute bit). */
    state=good;user=good;user.gs=0;user.fs=0x23;user.ds=0x0f;user.cs=0x08;user.ss=0x10;user.es=0x2b;
    user.eflags=0x00277ed7u;user.eip=0xc0000000u;user.esp=0x7ffe0000u;
    w32_context_apply(&state,&user,false,0);
    CHECK(state.cs==0x1b&&state.ss==0x23&&state.ds==0x23&&state.es==0x23&&state.gs==0x23&&state.fs==0x4b);
    CHECK(state.eflags==0x00250ed7u);CHECK(state.eip==0xc0000000u&&state.esp==0x7ffe0000u);
    /* Only the parts the flags name: CONTEXT_INTEGER alone keeps control. */
    state=good;user=good;user.flags=0x10002;user.eax=7;user.eip=0x400100;w32_context_apply(&state,&user,false,0);
    CHECK(state.eax==7&&state.eip==0x400000);
    /* Without CONTEXT_i386 no part applies (Windows KeContextToKframes). */
    state=good;user=good;user.flags=0x7;user.eax=9;w32_context_apply(&state,&user,false,0);CHECK(state.eax==good.eax);
    /* FXSAVE image: reserved fields and MXCSR sanitized. */
    state=good;state.flags|=W32_CONTEXT_EXTENDED;c=good;c.flags|=W32_CONTEXT_EXTENDED;memset(c.extended,255,512);
    w32_context_apply(&state,&c,true,0xffbf);
    uint32_t mx;memcpy(&mx,state.extended+24,4);CHECK(mx==0xffbf);for(unsigned i=288;i<512;i++)CHECK(!state.extended[i]);
    /* fx-hlnew round 2: a FLOAT-only CONTEXT (RtlCaptureContext, 0x1000f) is
     * converted into the thread's FXSAVE image, as Windows' KeContextToKframes
     * (it used to replace it, MXCSR/XMM included); without FXSR the legacy
     * image is the state to load. */
    c.flags=0x1000f;c.floating.control=0x27f;c.floating.tag=0xffff;state=good;state.flags|=W32_CONTEXT_EXTENDED;
    CHECK(!w32_context_apply(&state,&c,true,0));
    CHECK((state.flags&0x20)&&state.extended[0]==0x7f&&state.extended[1]==0x02&&!state.extended[4]);
    state=good;CHECK(!w32_context_apply(&state,&c,false,0)&&!(state.flags&0x20));
    /* Trap capture keeps ID/RF and drops system bits (IOPL, NT, VM, VIF, VIP). */
    tf.eflags=0x003f7ad7u;w32_context_capture(&c,&tf);CHECK(c.eflags==0x00250ad7u);
    uint8_t fast[]={0x66,0x0f,0x34};CHECK(w32_sysenter(fast,3));CHECK(!w32_sysenter(fast,2));
    uint8_t cli[]={0x66,0xfa},softint[]={0xcd,0x2e};CHECK(w32_privileged(cli,2));CHECK(!w32_privileged(softint,2));
    CHECK(w32_exception_code(0,false,0,0,0)==W32_EXCEPTION_DIVIDE);
    CHECK(w32_exception_code(4,false,0,0,0)==W32_EXCEPTION_OVERFLOW);
    CHECK(w32_exception_code(5,false,0,0,0)==W32_EXCEPTION_BOUNDS);
    CHECK(w32_exception_code(13,true,0,0,0)==W32_EXCEPTION_PRIVILEGED);
    CHECK(w32_exception_code(16,false,0,4,0)==0xc000008e);
    CHECK(w32_exception_code(16,false,0,0x41,0)==0xc0000092);
    ua_destroy(&u);
    puts("w32 contexts: named parts only, debug fields ignored, selectors/EFLAGS forced, x87/MXCSR sanitization, fault classes PASS");
    /* fx-safedisc round 7: int 2Dh/2Eh at CPL 3 (#GP, IDT bit, EXT clear)
     * in an NT-version process: NT's debug service and system call gate. */
    {
        struct ciuki_w32_exception e={0};
        const uint8_t d2d[]={0xcd,0x2d,0x90},d2e[]={0xcd,0x2e},pre[]={0x3e,0x26,0xcd,0x2d},i41[]={0xcd,0x41};
        struct trap_frame g={.vector=13,.err=0x2d<<3|2,.eip=0x401000,.eax=0,.ecx=0x11,.edx=0x22};
        CHECK(w32_nt_gate(false,&g,d2d,3,&e)==W32_GATE_NONE&&g.eip==0x401000&&!e.code);   /* Windows 98: an access violation */
        g.err=0x2d<<3|3;CHECK(w32_nt_gate(true,&g,d2d,3,&e)==W32_GATE_NONE);               /* EXT: not an INT n */
        g.err=0x2d<<3;CHECK(w32_nt_gate(true,&g,d2d,3,&e)==W32_GATE_NONE);                 /* a GDT selector */
        g.err=0x2d<<3|2;CHECK(w32_nt_gate(true,&g,d2d,1,&e)==W32_GATE_NONE);               /* unreadable second byte */
        CHECK(w32_nt_gate(true,&g,d2e,2,&e)==W32_GATE_NONE);                                /* the code names another vector */
        g.err=0x41<<3|2;CHECK(w32_nt_gate(true,&g,i41,2,&e)==W32_GATE_NONE);                /* int 41h stays an access violation */
        g.vector=14;g.err=0x2d<<3|2;CHECK(w32_nt_gate(true,&g,d2d,3,&e)==W32_GATE_NONE);g.vector=13;
        CHECK(w32_nt_gate(true,&g,d2d,3,&e)==W32_GATE_BREAKPOINT&&g.eip==0x401000&&!g.eax);
        CHECK(e.code==W32_EXCEPTION_BREAKPOINT&&e.address==0x401002&&e.count==3&&!e.flags&&
              !e.information[0]&&e.information[1]==0x11&&e.information[2]==0x22&&!e.information[3]);
        for(uint32_t service=1;service<=5;service++){
            g.eip=0x401000;g.eax=service;memset(&e,0,sizeof(e));
            unsigned r=w32_nt_gate(true,&g,d2d,3,&e);
            if(service==2||service==5)CHECK(r==W32_GATE_BREAKPOINT&&e.information[0]==service&&g.eip==0x401000);  /* PROMPT; COMMAND_STRING is 2003+ */
            else CHECK(r==W32_GATE_RESUME&&g.eip==0x401003&&g.eax==service&&!e.code);   /* KdpStub: one byte skipped */
        }
        g.eip=0x401000;g.eax=0;CHECK(w32_nt_gate(true,&g,pre,4,&e)==W32_GATE_BREAKPOINT&&e.address==0x401004);
        g.err=0x2e<<3|2;g.eax=0x25;g.edx=0x12ff00;
        CHECK(w32_nt_gate(true,&g,d2e,2,&e)==W32_GATE_RESUME&&g.eax==W32_STATUS_INVALID_SYSTEM_SERVICE&&g.eip==0x401002&&g.edx==0x12ff00);
        puts("PASS fx-safedisc round 7 int 2Dh/2Eh gate: NT breakpoint at the next instruction with EAX/ECX/EDX, "
             "KdpStub services 1/3/4 skip a byte, int 2Eh answers STATUS_INVALID_SYSTEM_SERVICE, Windows 98 and int 41h unchanged");
    }
}
static uint8_t pe_data[0x2400],loader_data[0x2400],dll_data[0x2400];
static int pe_read(void *cookie,uint32_t off,void *dst,uint32_t n){CHECK(off<=sizeof(pe_data)&&n<=sizeof(pe_data)-off);memcpy(dst,(uint8_t*)cookie+off,n);return 0;}
static void put16(uint8_t *p,uint16_t x){memcpy(p,&x,2);}static void put32(uint8_t *p,uint32_t x){memcpy(p,&x,4);}
static void make_pe(uint8_t *b,bool dll){memset(b,0,0x2400);put16(b,0x5a4d);put32(b+60,0x80);put32(b+0x80,0x4550);put16(b+0x84,0x14c);put16(b+0x86,1);put16(b+0x94,224);put16(b+0x96,dll?0x2102:0x102);uint8_t *o=b+0x98;put16(o,0x10b);put32(o+16,0x1000);put32(o+28,dll?0x70010000:0x400000);put32(o+32,4096);put32(o+36,512);put32(o+56,0x3000);put32(o+60,512);put16(o+68,3);put32(o+72,0x100000);put32(o+76,4096);put32(o+92,16);uint8_t *s=o+224;put32(s+8,0x1000);put32(s+12,0x1000);put32(s+16,512);put32(s+20,512);put32(s+36,0xe0000020);b[512]=0xc3;
    if(dll){
        put32(b+0x98+96,0x1100);put32(b+0x98+100,0x100);
        put32(b+0x300+20,1);put32(b+0x300+24,1);
        put32(b+0x300+28,0x1140);put32(b+0x300+32,0x1144);put32(b+0x300+36,0x1148);
        put32(b+0x340,0x1000);put32(b+0x344,0x1150);
        memcpy(b+0x350,"CiukiProcessStart",18);
    }
}
static bool loader_missing;
static bool is5_siblings, is5_helper_missing, is5_cleanup_record, w16_host_present;
/* fx-is5win16: the IS5 path record of the last spawn (klog formats). */
static const char *is5_record;
static const char *stop_record;
static void is5_klog(const char *fmt){if(!strncmp(fmt,"[win32] is5 path=",17))is5_record=fmt;if(!strncmp(fmt,"[win32] win16 host-stop ",24))stop_record=fmt;}
static bool dos_agent_missing;
static uint8_t dos_batch[0x2400]="@ECHO OFF\r\nCOPY A.TXT B.TXT\r\n";
static uint8_t is5_ini[0x2400]="[file0]\r\nmain=C:\\TEMP\\_INS1234._MP\r\nexeostype=1\r\nalt0=C:\\TEMP\\ZDataI51.dll\r\nalt1=C:\\TEMP\\_WUTL951.DLL\r\n";
/* fx-is5win16b: the stub as the host process reopens it by its path. */
static const uint8_t *is5_stub;
static int loader_open(void *cwd,const char *path,struct ciuki_file *out){
    (void)cwd;
    if(is5_stub && !strcmp(path,"/setup.exe")){*out=(struct ciuki_file){(void *)is5_stub,0x2400,pe_read,0};return 0;}
    if(!strcmp(path,"/WINDOWS/_delis43.ini")) {
        if(!is5_cleanup_record)return -ENOENT;
        *out=(struct ciuki_file){is5_ini,(uint32_t)strlen((char *)is5_ini),pe_read,0};return 0;
    }
    if(!strcmp(path,"/SETUP.INS") || !strcmp(path,"/_INST32I.EX_")) {
        if(!is5_siblings)return -ENOENT;
        *out=(struct ciuki_file){pe_data,sizeof(pe_data),pe_read,0};return 0;
    }
    if(!strncmp(path,"/_INST32",8))return -ENOENT;
    if(!strcmp(path,"/System/Win32/is5boot.exe")) {
        if(is5_helper_missing)return -ENOENT;
        *out=(struct ciuki_file){pe_data,sizeof(pe_data),pe_read,0};return 0;
    }
    if(!strcmp(path,"/fixture.exe")){*out=(struct ciuki_file){pe_data,sizeof(pe_data),pe_read,0};return 0;}
    if(!strcmp(path,"/fixture"))return -ENOENT;   /* fx-instacc round 5 (D9): no extension-less twin */
    /* fx-instacc round 9: the RunOnce child of acc-installer-restart (shellaudit's ONCE.EXE) under the
     * spellings the REGISTRY broker hands as the bound image (machine Temp, a profile's Temp). */
    if(!strcmp(path,"/WINDOWS/TEMP/ONCE.EXE") || !strcmp(path,"/CiukiOS/Users/CiukiUser/AppData/Local/Temp/ONCE.EXE"))
        {*out=(struct ciuki_file){pe_data,sizeof(pe_data),pe_read,0};return 0;}
    /* fx-inst-engines: a native program (ELF, no extension); no ".exe" twin. */
    if(!strcmp(path,"/Programs/ciuknote")){*out=fixture_file();return 0;}
    if(!strcmp(path,"/Programs/files")){*out=fixture_file();return 0;}   /* native service delegation */
    if(!strcmp(path,"/Programs/control")||!strcmp(path,"/Programs/tasks")||!strcmp(path,"/Programs/mixer")||!strcmp(path,"/Programs/sysmon")||!strcmp(path,"/tmp/control")){*out=fixture_file();return 0;}
    if(!strcmp(path,"/Programs/wordpad")){*out=fixture_file();return 0;}   /* fx-stockapps WRITE.EXE child */
    if(!strcmp(path,"/Programs/ciuknote.exe"))return -ENOENT;
    /* fx-dosfromwin: the DOS agent (a PE), a batch file found by
     * CreateProcess, and no native COMMAND.COM anywhere on the search path. */
    if(!strcmp(path,"/System/Win32/dosagent.exe")) {
        if(dos_agent_missing)return -ENOENT;
        *out=(struct ciuki_file){pe_data,sizeof(pe_data),pe_read,0};return 0;
    }
    if(!strcmp(path,"/INSTALL.BAT")){*out=(struct ciuki_file){dos_batch,sizeof(dos_batch)-1,pe_read,0};return 0;}
    { const char *b=strrchr(path,'/'); if(b && (!strcasecmp(b+1,"command.com") || !strcasecmp(b+1,"nothere.com")))return -ENOENT; }
    if(!strcmp(path,"/fixture.dll")){*out=(struct ciuki_file){dll_data,sizeof(dll_data),pe_read,0};return 0;}
    if(!strcmp(path,"/vgui2.dll")){*out=(struct ciuki_file){dll_data,0xa00,pe_read,0};return 0;}   /* fx-commitwait */
    /* f5-19b: the Win16 host image is not installed in this fixture, so a
     * Windows NE keeps the named Win16 refusal (win16-host-missing). */
    if(!strcmp(path,"/System/Win16/win16host.exe")) {
        if(!w16_host_present)return -ENOENT;
        *out=(struct ciuki_file){pe_data,sizeof(pe_data),pe_read,0};return 0;
    }
    CHECK(!strcmp(path,"/System/Win32/ntdll.dll"));if(loader_missing)return -ENOENT;
    *out=(struct ciuki_file){loader_data,sizeof(loader_data),pe_read,0};return 0;
}
static void test_is5_spawn(void) {
    unsigned baseline=pages_used;uint8_t ne[0x2400]={0};
    put16(ne,0x5a4d);put32(ne+60,128);put16(ne+128,0x454e);ne[128+54]=2;
    struct ciuki_file f={ne,sizeof(ne),pe_read,0};
    struct proc_strings *s=proc_strings_new();CHECK(s);
    CHECK(!proc_strings_add(s,"/setup.exe",11,false));
    const char command[]="\"/setup.exe\" -s -f1\"C:\\a b.iss\" -SMS";
    CHECK(!proc_strings_add(s,command,sizeof(command),false));
    CHECK(!proc_strings_add(s,"A=B",4,true));
    struct process *p=0;
    /* fx-autorun: a Windows NE without the IS5 evidence is refused as a
     * 16-bit Windows program (not as an invalid Win32 image). */
    w32_fault_count=0;
    CHECK(proc_spawn_file(proc_supervisor(),&f,s,0,0,0,0,&p)==-ENOEXEC);
    CHECK(w32_fault_count==1&&w32_fault_queue[w32_fault_head].kind==W32_REPORT_REFUSE&&
          w32_fault_queue[w32_fault_head].code==W32_REFUSE_WIN16&&w32_fault_queue[w32_fault_head].offset==193);
    w32_fault_count=0;
    /* fx-is5win16: without the Win16 host image the kernel falls back to
     * the substitute bootstrap, with one named record. */
    on_klog=is5_klog;is5_record=0;
    is5_siblings=true;is5_helper_missing=true;
    CHECK(proc_spawn_file(proc_supervisor(),&f,s,0,0,0,0,&p)==-ENOENT);
    CHECK(is5_record && !strcmp(is5_record,"[win32] is5 path=fallback reason=%s rule=%s pid=%u"));
    is5_helper_missing=false;is5_record=0;
    CHECK(proc_spawn_file(proc_supervisor(),&f,s,0,0,0,0,&p)>0);
    CHECK(is5_record && !strcmp(is5_record,"[win32] is5 path=fallback reason=%s rule=%s pid=%u"));
    uint32_t at=0;struct ciuki_w32_parameters params;char text[128];
    CHECK(!ua_read(p->memory,&at,p->w32_peb+16,4));CHECK(!ua_read(p->memory,&params,at,sizeof(params)));
    CHECK(!ua_read(p->memory,text,params.image_path,28));CHECK(!strcmp(text,"C:\\System\\Win32\\is5boot.exe"));
    CHECK(!ua_read(p->memory,text,params.command_line,sizeof(command)));CHECK(!strcmp(text,command));
    CHECK(!ua_read(p->memory,text,params.environment,5));CHECK(!memcmp(text,"A=B\0\0",5));
    proc_stop(p,0,0);proc_collect();
    /* fx-is5win16: with the Win16 host installed the original stub is a
     * Win16 program: the process maps the host and keeps the stub's name;
     * the bootstrap helper is not involved (Win16 contract, original
     * execution gate). The old kernel always substituted is5boot here. */
    w16_host_present=true;is5_helper_missing=true;is5_record=0;
    CHECK(proc_spawn_file(proc_supervisor(),&f,s,0,0,0,0,&p)>0);
    CHECK(is5_record && !strcmp(is5_record,"[win32] is5 path=win16 pid=%u"));
    CHECK(w32_win16_host(p));
    CHECK(!ua_read(p->memory,&at,p->w32_peb+16,4));CHECK(!ua_read(p->memory,&params,at,sizeof(params)));
    CHECK(!ua_read(p->memory,text,params.image_path,11));CHECK(!strcmp(text,"/setup.exe"));
    CHECK(!ua_read(p->memory,text,params.command_line,sizeof(command)));CHECK(!strcmp(text,command));
    /* The host's own fallback (missing import, refused stub) is one record
     * of this Win16 host, accepted once; other processes cannot forge it. */
    {
        struct proc_thread *t=0;for(unsigned i=0;i<CIUKI_THREAD_MAX;i++)if(proc_thread_slot(i)&&proc_thread_slot(i)->process==p){t=proc_thread_slot(i);break;}
        CHECK(t);struct ciuki_w32_diagnostic d={.kind=1};
        strcpy((char *)d.payload,"is5 check=missing-import:USER.85 module=SETUP.EXE");
        is5_record=0;w32_diagnostic_record(t,&d);
        CHECK(is5_record && !strcmp(is5_record,"[win32] is5 path=fallback reason=%s module=%s pid=%u"));
        is5_record=0;w32_diagnostic_record(t,&d);CHECK(!is5_record);
        /* fx-wormsw16: the host's stop record (step and error), accepted
         * once from the host. The trial machine's stub exited with 8 and
         * no record at all. */
        struct ciuki_w32_diagnostic stop={.kind=1};
        strcpy((char *)stop.payload,"win16-stop check=host-init:8:is5 module=SETUP.EXE");
        struct w16_host *record=p->w32->w16_host;p->w32->w16_host=0;   /* not a host: refused */
        stop_record=0;w32_diagnostic_record(t,&stop);CHECK(!stop_record);p->w32->w16_host=record;
        stop_record=0;w32_diagnostic_record(t,&stop);
        CHECK(stop_record && !strcmp(stop_record,"[win32] win16 host-stop reason=%s module=%s pid=%u"));
        stop_record=0;w32_diagnostic_record(t,&stop);CHECK(!stop_record);
        /* fx-safedisc round 8 (L2): mciseq's format-0 record reaches the log
         * as the kernel's "warning" event; an "audio" event is not kept. */
        {
            static const char want[]="[win32] warning check=midi-format0-track-count module=winmm.dll pid=";
            struct ciuki_w32_diagnostic midi={.kind=1};
            klog_format=true;klog_text[0]=0;
            strcpy((char *)midi.payload,"audio check=midi-format0-track-count module=winmm.dll");
            w32_diagnostic_record(t,&midi);CHECK(!klog_text[0]);
            strcpy((char *)midi.payload,"warning check=midi-format0-track-count module=winmm.dll");
            w32_diagnostic_record(t,&midi);CHECK(!strncmp(klog_text,want,sizeof(want)-1));
            klog_format=false;klog_text[0]=0;
            puts("PASS fx-safedisc round 8 MIDI record: the kernel logs mciseq's warning event, not an audio event");
        }
        /* fx-is5win16b: ntdll's CiukiProcessStart loads the image path as
         * its EXE (W32_LDR_OPEN, then W32_LDR_IMAGE). The retained snapshot
         * it receives is the host PE the kernel mapped, and binding it
         * reuses that seed view; the NE stays the image path and the host
         * reads it by a second, ordinary open. The old kernel retained the
         * NE here: ntdll refused it (pe-signature, error 193, "not a valid
         * Win32 application") and no Win16 program ever started. */
        struct task *saved=g_current;enum task_state state=t->task->state;
        g_current=t->task;t->task->state=T_RUNNING;
        struct ciuki_w32_loader_args exe={.action=W32_LDR_OPEN,.path=params.image_path};
        CHECK(!w32_loader_call(t,&exe)&&exe.address&&exe.bytes==sizeof(pe_data)&&!p->w32_source);
        uint8_t head[0x84];CHECK(!ua_read(p->memory,head,exe.address,sizeof(head)));
        CHECK(head[0]=='M'&&head[1]=='Z'&&!memcmp(head+0x80,"PE\0\0",4));
        struct ciuki_w32_loader_args bind={.action=W32_LDR_IMAGE,.source=exe.address,.bytes=exe.bytes};
        CHECK(!w32_loader_call(t,&bind)&&bind.address==p->w32_image);
        is5_stub=ne;
        struct ciuki_w32_loader_args stub={.action=W32_LDR_OPEN,.path=params.image_path};
        CHECK(!w32_loader_call(t,&stub)&&stub.address&&stub.address!=exe.address&&stub.bytes==sizeof(ne));
        CHECK(!ua_read(p->memory,head,stub.address,sizeof(head)));
        CHECK(head[0]=='M'&&head[1]=='Z'&&head[0x80]=='N'&&head[0x81]=='E');
        is5_stub=0;t->task->state=state;g_current=saved;
    }
    /* fx-win16beta: a Windows NE started by a member of a Win16 group (here
     * the host itself, as a 32-bit DLL in it would through CreateProcess)
     * is a Win16 program like any other: a host of its own new group, no
     * refusal (the old kernel answered win16-member-launch, error 50). Wine
     * 10.0 CreateProcessInternalW -> create_vdm_process does the same for
     * every caller. */
    {
        bool siblings=is5_siblings;is5_siblings=false;w32_fault_count=0;
        struct proc_strings *ms=proc_strings_new();CHECK(ms);
        CHECK(!proc_strings_add(ms,"/notepad.exe",13,false));
        struct process *m=0;
        CHECK(proc_spawn_file(p,&f,ms,0,0,0,0,&m)>0);
        CHECK(m && w32_win16_host(m) && m->w32->w16_group && m->w32->w16_group!=p->w32->w16_group);
        CHECK(m->w32->w16_group->host_pid==m->pid && p->w32->w16_group->members==1);
        CHECK(w32_fault_count==0);
        proc_stop(m,0,0);proc_collect();proc_strings_free(ms);is5_siblings=siblings;
    }
    proc_stop(p,0,0);proc_collect();
    w16_host_present=false;is5_helper_missing=false;
    w32_fault_count=0;
    /* fx-dosfromwin: an OS/2 NE is not Windows; Windows starts it in the
     * VDM (its DOS stub; Wine get_image_params: STATUS_INVALID_IMAGE_NE_FORMAT),
     * so it starts the DOS agent instead of the old error 193 refusal.
     * Merged with fx-is5win16: the DOS step runs before the IS5 admission,
     * so even beside SETUP.INS/_INST32I.EX_ (is5_siblings) the OS/2 NE is
     * neither the Win16 host nor the is5boot fallback: no is5 record. */
    is5_record=0;
    ne[128+54]=1;CHECK(proc_spawn_file(proc_supervisor(),&f,s,0,0,0,0,&p)>0);
    CHECK(!is5_record && !w32_win16_host(p));
    CHECK(!ua_read(p->memory,&at,p->w32_peb+16,4));CHECK(!ua_read(p->memory,&params,at,sizeof(params)));
    CHECK(!ua_read(p->memory,text,params.image_path,29));CHECK(!strcmp(text,"C:\\System\\Win32\\dosagent.exe"));
    CHECK(w32_fault_count==0);
    proc_stop(p,0,0);proc_collect();on_klog=0;
    w32_fault_count=0;
    ne[128+54]=2;put16(ne+128+12,0x8000);CHECK(proc_spawn_file(proc_supervisor(),&f,s,0,0,0,0,&p)==-ENOEXEC);
    CHECK(w32_fault_count==1&&w32_fault_queue[w32_fault_head].code==W32_REFUSE_WIN16); /* a Windows NE library */
    w32_fault_count=0;
    is5_siblings=false;proc_strings_free(s);
    put16(ne+128+12,0);s=proc_strings_new();CHECK(s);
    CHECK(!proc_strings_add(s,"/_ISDEL.EXE",12,false));
    CHECK(proc_spawn_file(proc_supervisor(),&f,s,0,0,0,0,&p)==-ENOEXEC);
    is5_cleanup_record=true;
    CHECK(proc_spawn_file(proc_supervisor(),&f,s,0,0,0,0,&p)>0);
    proc_stop(p,0,0);proc_collect();is5_cleanup_record=false;
    proc_strings_free(s);CHECK(pages_used==baseline);
    puts("w32 IS5 admission: NE+sibling evidence, generic/DLL refusal (Win16 named, fx-autorun), OS/2 NE to the DOS agent without an is5 record, helper rollback, argv/environment and teardown PASS");
}
/* fx-dosfromwin: every MS-DOS program a caller starts (plain MZ, LE/LX,
 * OS/2 NE, .COM, .PIF, .BAT) becomes the DOS agent with Wine's
 * create_vdm_process command line; a Win32, Win16 or ELF image does not. On
 * the old code each DOS case was refused (-ENOEXEC, error 193). */
static void dos_agent_child(struct process *p,const char *command)
{
    uint32_t at=0;struct ciuki_w32_parameters params;char text[256]={0};
    CHECK(!ua_read(p->memory,&at,p->w32_peb+16,4));CHECK(!ua_read(p->memory,&params,at,sizeof(params)));
    CHECK(!ua_read(p->memory,text,params.image_path,sizeof(W32_DOS_AGENT)));CHECK(!strcmp(text,W32_DOS_AGENT));
    memset(text,0,sizeof(text));
    CHECK(!ua_read(p->memory,text,params.command_line,(uint32_t)strlen(command)+1));
    if(strcmp(text,command)){printf("dos agent command: got [%s] expected [%s]\n",text,command);CHECK(false);}
    CHECK(!ua_read(p->memory,text,params.environment,5));CHECK(!memcmp(text,"A=B\0\0",5));
}
static void test_dos_spawn(void)
{
    unsigned baseline=pages_used;
    static uint8_t mz[0x400],le[0x400],os2[0x400],win16[0x400],truncated[0x84],com[2]={0xeb,0xfe},pif[0x171],
        text[]="hello",elf[0x40]={0x7f,'E','L','F'};
    memset(mz,0,sizeof(mz));put16(mz,0x5a4d);                                    /* e_lfanew 0: no new header */
    memcpy(le,mz,sizeof(mz));put32(le+60,0x80);le[0x80]='L';le[0x81]='E';           /* DOS/4GW-style LE */
    memcpy(os2,mz,sizeof(mz));put32(os2+60,0x80);put16(os2+0x80,0x454e);os2[0x80+0x36]=1;
    memcpy(win16,os2,sizeof(os2));win16[0x80+0x36]=2;
    memcpy(truncated,os2,sizeof(truncated));                                       /* NE header cut short */
    struct { const char *name; uint8_t *data; uint32_t bytes; int kind; } images[]={
        {"/GAME.EXE",mz,sizeof(mz),W32_DOS_PROGRAM},{"/DOOM.EXE",le,sizeof(le),W32_DOS_PROGRAM},
        {"/OS2APP.EXE",os2,sizeof(os2),W32_DOS_PROGRAM},{"/OLD.EXE",truncated,sizeof(truncated),W32_DOS_PROGRAM},
        {"/WIN16.EXE",win16,sizeof(win16),W32_DOS_NONE},{"/fixture.exe",pe_data,sizeof(pe_data),W32_DOS_NONE},
        {"/TOOLS/EDIT.COM",com,sizeof(com),W32_DOS_PROGRAM},{"/Tools/Edit.Com",com,sizeof(com),W32_DOS_PROGRAM},
        {"/GAME.PIF",pif,sizeof(pif),W32_DOS_PIF},{"/INSTALL.BAT",text,5,W32_DOS_BATCH},
        {"/RUN.CMD",text,5,W32_DOS_NONE},{"/README.TXT",text,5,W32_DOS_NONE},{"/LINUX.COM",elf,sizeof(elf),W32_DOS_NONE},
        {"/.COM",com,sizeof(com),W32_DOS_NONE},{"/XCOM",com,sizeof(com),W32_DOS_NONE}};
    for(unsigned i=0;i<ARRAY_SIZE(images);i++){
        struct ciuki_file f={images[i].data,images[i].bytes,pe_read,0};
        if(w32_dos_kind(&f,images[i].name)!=images[i].kind){printf("dos kind %s: %d\n",images[i].name,w32_dos_kind(&f,images[i].name));CHECK(false);}
    }
    CHECK(w32_dos_shell_name("command.com") && w32_dos_shell_name("C:\\WINDOWS\\COMMAND.COM") &&
          w32_dos_shell_name("c:/dos/Command.Com") && !w32_dos_shell_name("xcommand.com") &&
          !w32_dos_shell_name("command.exe") && !w32_dos_shell_name(0));
    char line[96];
    CHECK(w32_dos_command(line,sizeof(line),false,"C:\\X.BAT","")==0 &&
          !strcmp(line,"\"" W32_DOS_AGENT "\" --app-name \"C:\\X.BAT\" \"C:\\X.BAT\""));
    CHECK(w32_dos_command(line,sizeof(line),true,"C:\\WINDOWS\\COMMAND.COM","command.com /c a.bat")==0 &&
          !strcmp(line,"\"" W32_DOS_AGENT "\" --shell \"C:\\WINDOWS\\COMMAND.COM\" command.com /c a.bat"));
    CHECK(w32_dos_command(line,sizeof(line),false,"C:\\A\"B","")==-EINVAL);
    CHECK(w32_dos_command(line,20,false,"C:\\X.BAT","")==-ENAMETOOLONG);
    /* Native spawns: argv[0] names the program, argv[1] (optional) is the command line. */
    for(unsigned i=0;i<ARRAY_SIZE(images);i++){
        if(images[i].kind==W32_DOS_NONE)continue;
        struct ciuki_file f={images[i].data,images[i].bytes,pe_read,0};
        struct proc_strings *s=proc_strings_new();CHECK(s);
        CHECK(!proc_strings_add(s,images[i].name,(uint32_t)strlen(images[i].name)+1,false));
        char tail[64];bool with_tail=i%2==0;
        snprintf(tail,sizeof(tail),"%s /Q",images[i].name+1);
        if(with_tail)CHECK(!proc_strings_add(s,tail,(uint32_t)strlen(tail)+1,false));
        CHECK(!proc_strings_add(s,"A=B",4,true));
        struct process *p=0;w32_fault_count=0;
        int pid=proc_spawn_file(proc_supervisor(),&f,s,0,0,0,0,&p);
        if(pid<=0){printf("dos spawn %s: %d\n",images[i].name,pid);CHECK(false);}
        char expected[160];
        if(with_tail)snprintf(expected,sizeof(expected),"\"%s\" --app-name \"%s\" %s",W32_DOS_AGENT,images[i].name,tail);
        else snprintf(expected,sizeof(expected),"\"%s\" --app-name \"%s\" \"%s\"",W32_DOS_AGENT,images[i].name,images[i].name);
        dos_agent_child(p,expected);
        CHECK(p->personality==PROC_WIN32 && !w32_fault_count);
        proc_stop(p,0,0);proc_collect();proc_strings_free(s);
    }
    /* The agent missing: the spawn fails whole, nothing left behind. */
    {
        struct ciuki_file f={mz,sizeof(mz),pe_read,0};
        struct proc_strings *s=proc_strings_new();CHECK(s);
        CHECK(!proc_strings_add(s,"/GAME.EXE",10,false));
        struct process *p=0;dos_agent_missing=true;
        CHECK(proc_spawn_file(proc_supervisor(),&f,s,0,0,0,0,&p)==-ENOENT);
        dos_agent_missing=false;proc_strings_free(s);
    }
    /* Not DOS programs keep their own paths: a text file is no executable. */
    {
        struct ciuki_file f={text,5,pe_read,0};
        struct proc_strings *s=proc_strings_new();CHECK(s);
        CHECK(!proc_strings_add(s,"/README.TXT",12,false));
        struct process *p=0;
        CHECK(proc_spawn_file(proc_supervisor(),&f,s,0,0,0,0,&p)==-ENOEXEC);
        proc_strings_free(s);
    }
    CHECK(pages_used==baseline);
    puts("PASS fx-dosfromwin spawn: MZ/LE/OS2-NE/truncated-NE/.COM/.PIF/.BAT start the DOS agent (Wine create_vdm_process line), PE/Win16/ELF/.CMD/text do not, agent missing rolls back");
}
static void test_xp_process_information(struct proc_thread *t){
    struct ciuki_w32_vm scratch=request(0,4096,W32_MEM_RESERVE|W32_MEM_COMMIT,W32_PAGE_READWRITE);
    CHECK(!w32_vm_alloc(t->process->memory,&scratch));
    uint64_t kernel=t->task->kernel_ticks,user=t->task->user_ticks;
    t->task->kernel_ticks=7;t->task->user_ticks=11;
    struct ciuki_w32_system_args a={.header={1,sizeof(a),W32_SYSTEM,0},.action=W32_S_PROCESS_INFO,
        .handle=W32_CURRENT_PROCESS,.low=scratch.address,.extra=sizeof(struct ciuki_w32_process_info)};
    CHECK(!w32_record_validate(&a,sizeof(a),true));
    CHECK(!w32_system_call(t,&a)&&!a.error&&a.result);
    struct ciuki_w32_process_info info;
    CHECK(!ua_read(t->process->memory,&info,scratch.address,sizeof(info)));
    CHECK(info.handles==t->process->w32->handles && info.creation_time && !info.exit_time);
    CHECK(info.kernel_time>=70000 && info.user_time>=110000);
    uint32_t limited;CHECK(!w32_handle_install(t->process,t->process->w32->identity,0x100000,false,&limited));
    a.result=a.error=0;a.handle=limited;CHECK(!w32_system_call(t,&a)&&a.error==5);
    CHECK(!w32_handle_close(t->process,limited));
    a.result=a.error=0;a.handle=0x1234;CHECK(!w32_system_call(t,&a)&&a.error==6);
    a.error=0;a.handle=W32_CURRENT_PROCESS;a.low=0xfffffff0;CHECK(!w32_system_call(t,&a)&&a.error==998);
    a.error=0;a.low=scratch.address;a.extra--;CHECK(w32_record_validate(&a,sizeof(a),true)==-EINVAL);
    struct ciuki_w32_system_args hide={.header={1,sizeof(hide),W32_SYSTEM,0},.action=W32_S_THREAD_HIDE,.handle=W32_CURRENT_THREAD};
    CHECK(!w32_record_validate(&hide,sizeof(hide),true));
    CHECK(!w32_system_call(t,&hide)&&!hide.error&&hide.result&&t->w32->identity->u.thread.debug_hidden);
    CHECK(!w32_handle_install(t->process,t->w32->identity,0x40,false,&limited));
    hide.result=0;hide.handle=limited;CHECK(!w32_system_call(t,&hide)&&hide.error==5);
    CHECK(!w32_handle_close(t->process,limited));
    hide.error=0;hide.handle=0x1234;CHECK(!w32_system_call(t,&hide)&&hide.error==6);
    uint8_t debug=1;uint32_t global=1;
    CHECK(!ua_read(t->process->memory,&debug,t->process->w32_peb+2,1)&&!debug);
    CHECK(!ua_read(t->process->memory,&global,t->process->w32_peb+0x68,4)&&!global);
    t->task->kernel_ticks=kernel;t->task->user_ticks=user;
    scratch.flags=W32_MEM_RELEASE;scratch.bytes=0;CHECK(!w32_vm_free(t->process->memory,&scratch));
    puts("PASS R14 kernel XP queries: measured handles/times, access/length/pointer checks, ThreadHideFromDebugger and PEB fields");
}
/* fx-w32user: W32_S_HANDLES, the handle tables of NtQuerySystemInformation
 * classes 16 and 64 (Wine 10.0 server/handle.c get_system_handles). */
static void test_system_handles(struct proc_thread *t){
    struct ciuki_w32_vm scratch=request(0,8192,W32_MEM_RESERVE|W32_MEM_COMMIT,W32_PAGE_READWRITE);
    CHECK(!w32_vm_alloc(t->process->memory,&scratch));
    struct ciuki_w32_system_args a={.header={1,sizeof(a),W32_SYSTEM,0},.action=W32_S_HANDLES};
    CHECK(!w32_record_validate(&a,sizeof(a),true));
    CHECK(!w32_system_call(t,&a)&&!a.error&&!a.value);
    uint32_t before=a.result;
    CHECK(before>=t->process->w32->handles);
    uint32_t inheritable,plain;
    CHECK(!w32_handle_install(t->process,t->process->w32->identity,0x1f0fff,true,&inheritable));
    CHECK(!w32_handle_install(t->process,t->w32->identity,0x40,false,&plain));
    a.result=0;CHECK(!w32_system_call(t,&a)&&!a.error&&!a.value&&a.result==before+2);
    const uint32_t cap=8192/sizeof(struct ciuki_w32_handle_entry);
    CHECK(before+2<=cap);
    a=(struct ciuki_w32_system_args){.header={1,sizeof(a),W32_SYSTEM,0},.action=W32_S_HANDLES,
        .low=scratch.address,.extra=cap};
    CHECK(!w32_record_validate(&a,sizeof(a),true));
    CHECK(!w32_system_call(t,&a)&&!a.error&&a.value==before+2&&a.result==before+2);
    static struct ciuki_w32_handle_entry rows[8192/sizeof(struct ciuki_w32_handle_entry)];
    CHECK(!ua_read(t->process->memory,rows,scratch.address,a.value*sizeof(rows[0])));
    bool seen_inheritable=false,seen_plain=false;uint32_t own=0;
    for(uint32_t i=0;i<a.value;i++){
        CHECK(rows[i].handle&&!(rows[i].handle&3)&&rows[i].handle<=0x4000&&proc_find(rows[i].pid));
        if(i)CHECK(rows[i].pid!=rows[i-1].pid||rows[i].handle>rows[i-1].handle);
        if(rows[i].pid!=t->process->pid)continue;
        own++;
        if(rows[i].handle==inheritable){
            CHECK(rows[i].type==W32_OBJ_PROCESS&&rows[i].access==0x1f0fff&&rows[i].attributes==2);seen_inheritable=true;
        }
        if(rows[i].handle==plain){
            CHECK(rows[i].type==W32_OBJ_THREAD&&rows[i].access==0x40&&rows[i].attributes==0);seen_plain=true;
        }
    }
    CHECK(seen_inheritable&&seen_plain&&own==t->process->w32->handles);
    /* A short array: the rows that fit, the full count. */
    a.value=a.result=0;a.extra=1;
    memset(rows,0xa5,sizeof(rows));
    CHECK(!ua_write(t->process->memory,scratch.address,rows,sizeof(rows)));
    CHECK(!w32_system_call(t,&a)&&!a.error&&a.value==1&&a.result==before+2);
    struct ciuki_w32_handle_entry second;
    CHECK(!ua_read(t->process->memory,&second,scratch.address+sizeof(second),sizeof(second)));
    CHECK(second.pid==0xa5a5a5a5u);
    /* A closed handle is gone; a bad array is 998; malformed records are refused. */
    CHECK(!w32_handle_close(t->process,plain));
    a.value=a.result=0;a.extra=cap;
    CHECK(!w32_system_call(t,&a)&&!a.error&&a.value==before+1&&a.result==before+1);
    CHECK(!ua_read(t->process->memory,rows,scratch.address,a.value*sizeof(rows[0])));
    for(uint32_t i=0;i<a.value;i++)CHECK(rows[i].pid!=t->process->pid||rows[i].handle!=plain);
    a.value=a.result=0;a.low=0xfffff000u;CHECK(!w32_system_call(t,&a)&&a.error==998);
    a.error=0;a.low=scratch.address;
    a.value=1;CHECK(w32_record_validate(&a,sizeof(a),true)==-EINVAL);a.value=0;
    a.extra=0;CHECK(w32_record_validate(&a,sizeof(a),true)==-EINVAL);
    a.low=0;a.extra=1;CHECK(w32_record_validate(&a,sizeof(a),true)==-EINVAL);
    a.low=scratch.address;a.extra=W32_HANDLES_MAX+1;CHECK(w32_record_validate(&a,sizeof(a),true)==-EINVAL);
    a.extra=W32_HANDLES_MAX;CHECK(!w32_record_validate(&a,sizeof(a),true));
    a.handle=4;CHECK(w32_record_validate(&a,sizeof(a),true)==-EINVAL);a.handle=0;
    a.high=1;CHECK(w32_record_validate(&a,sizeof(a),true)==-EINVAL);a.high=0;
    CHECK(!w32_handle_close(t->process,inheritable));
    scratch.flags=W32_MEM_RELEASE;scratch.bytes=0;CHECK(!w32_vm_free(t->process->memory,&scratch));
    puts("PASS fx-w32user W32_S_HANDLES: every published process's handles with owner, value, type, access and OBJ_INHERIT; count-only, short array, closed handle, 998 and record bounds");
}
/* fx-w32user review High 1: W32_S_HANDLES lists another process's handles
 * only when the caller could open it as Windows grants PROCESS_DUP_HANDLE:
 * SYSTEM sees everything, an administrator sees every non-SYSTEM process, a
 * standard user only its own uid in its own logon session. */
static void handles_cred(struct security_subject *s,uint32_t uid,uint32_t session,bool admin){
    s->credential.uid=uid;s->credential.session_id=session;s->credential.primary_gid=CIUKI_GID_USERS;
    s->credential.group_count=1;s->credential.groups[0]=admin?CIUKI_GID_ADMINISTRATORS:CIUKI_GID_USERS;
}
static void test_handles_visibility(struct proc_thread *t){
    static struct process caller,target;
    static struct security_subject cs,ts;
    caller=*t->process;target=*t->process;cs=*t->process->subject;ts=*t->process->subject;
    caller.subject=&cs;target.subject=&ts;
    handles_cred(&cs,CIUKI_UID_FIRST_USER,1,false);
    handles_cred(&ts,CIUKI_UID_FIRST_USER,1,false);
    CHECK(w32_handles_visible(&caller,&target));
    ts.credential.session_id=2;CHECK(!w32_handles_visible(&caller,&target));
    handles_cred(&ts,CIUKI_UID_FIRST_USER+1,1,false);CHECK(!w32_handles_visible(&caller,&target));
    handles_cred(&ts,CIUKI_UID_SYSTEM,0,false);CHECK(!w32_handles_visible(&caller,&target));
    handles_cred(&cs,CIUKI_UID_ADMINISTRATOR,1,true);
    handles_cred(&ts,CIUKI_UID_FIRST_USER+1,2,false);CHECK(w32_handles_visible(&caller,&target));
    handles_cred(&ts,CIUKI_UID_SYSTEM,0,false);CHECK(!w32_handles_visible(&caller,&target));
    handles_cred(&cs,CIUKI_UID_SYSTEM,0,false);CHECK(w32_handles_visible(&caller,&target));
    handles_cred(&ts,CIUKI_UID_FIRST_USER,1,false);CHECK(w32_handles_visible(&caller,&target));
    target.subject=0;CHECK(!w32_handles_visible(&caller,&target));
    puts("PASS fx-w32user W32_S_HANDLES visibility: own uid+session, administrators all but SYSTEM, SYSTEM all");
}
static void test_advpack_process_flags(struct proc_thread *parent)
{
    test_xp_process_information(parent);
    test_system_handles(parent);
    test_handles_visibility(parent);
    /* fx-scperf round 2: W32_S_YIELD's value picks the yield. */
    {
        struct ciuki_w32_system_args y={.header={1,sizeof(y),W32_SYSTEM,0},.action=W32_S_YIELD};
        unsigned plain=plain_yields,local=process_yields;
        CHECK(!w32_system_call(parent,&y) && !y.error && plain_yields==plain+1 && process_yields==local);
        y.value=W32_S_YIELD_PROCESS;
        CHECK(!w32_system_call(parent,&y) && !y.error && plain_yields==plain+1 && process_yields==local+1);
        puts("PASS fx-scperf W32_S_YIELD: value 0 yields to any ready thread, W32_S_YIELD_PROCESS within the process");
    }
    struct ciuki_w32_vm scratch={.bytes=4096,.flags=W32_MEM_RESERVE|W32_MEM_COMMIT,.protect=W32_PAGE_READWRITE};
    CHECK(!w32_vm_alloc(parent->process->memory,&scratch));
    struct ciuki_joystick_control jq={.version=1,.size=sizeof(jq),.operation=CIUKI_JOY_NEXT};
    CHECK(!ua_write(parent->process->memory,scratch.address,&jq,sizeof(jq)));
    struct ciuki_w32_system_args ja={.header={1,sizeof(ja),W32_SYSTEM,0},.action=W32_S_JOYSTICK,
        .low=scratch.address,.extra=sizeof(jq)};
    CHECK(!w32_record_validate(&ja,sizeof(ja),true));
    CHECK(!w32_system_call(parent,&ja) && !ja.error && ja.result && joystick_calls==1);
    jq.operation=CIUKI_JOY_CALIBRATE;CHECK(!ua_write(parent->process->memory,scratch.address,&jq,sizeof(jq)));
    ja.result=ja.error=0;CHECK(!w32_system_call(parent,&ja) && ja.error==87 && joystick_calls==1);
    struct ciuki_hid_state js={.version=1,.size=sizeof(js),.device=257,.generation=7};
    ja.value=2;ja.extra=sizeof(js);ja.error=ja.result=0;
    CHECK(!ua_write(parent->process->memory,scratch.address,&js,sizeof(js)));
    CHECK(!w32_system_call(parent,&ja) && !ja.error && ja.result);
    CHECK(!ua_read(parent->process->memory,&js,scratch.address,sizeof(js)) && js.buttons==3);
    for(unsigned i=0;i<sizeof(js.keyboard);i++) CHECK(!js.keyboard[i]);
    js.device=1;CHECK(!ua_write(parent->process->memory,scratch.address,&js,sizeof(js)));
    ja.result=ja.error=0;CHECK(!w32_system_call(parent,&ja) && ja.error==5);
    struct ciuki_joystick_identity ji={.version=1,.size=sizeof(ji),.device=257,.generation=7};
    ja.value=CIUKI_JOY_IDENTITY_QUERY;ja.extra=sizeof(ji);ja.error=ja.result=0;
    CHECK(!ua_write(parent->process->memory,scratch.address,&ji,sizeof(ji)));
    CHECK(!w32_record_validate(&ja,sizeof(ja),true));
    CHECK(!w32_system_call(parent,&ja) && !ja.error && ja.result);
    CHECK(!ua_read(parent->process->memory,&ji,scratch.address,sizeof(ji)) && ji.flags==1 && ji.session==42 && ji.identity[0]==0x5a);
    ja.result=ja.error=0;
    CHECK(!w32_system_call(parent,&ja) && ja.error==87); /* nonzero output rejected */
    ja.error=0;ja.extra--;CHECK(w32_record_validate(&ja,sizeof(ja),true)==-EINVAL);
    CHECK(!ua_write(parent->process->memory,scratch.address,"C:\\fixture.exe",15));
    const char command[]="\"C:\\fixture.exe\" /from-inf",env[]="A=B\0\0";
    CHECK(!ua_write(parent->process->memory,scratch.address+256,command,sizeof(command)));
    CHECK(!ua_write(parent->process->memory,scratch.address+512,env,sizeof(env)));
    /* fx-oopcom: DETACHED_PROCESS (0x8; Wine 10.0 combase starts RPCSS and every LocalServer32 EXE with it) and
     * CREATE_NO_WINDOW (0x08000000; GDI32's print spooler start) are accepted; before, both were error 87 and every
     * CLSCTX_LOCAL_SERVER activation failed with E_INVALIDARG (InstallShield 6: "iKernel.exe could not be launched"). */
    const uint32_t flags[]={0,0x04000000,0x200,0x04000200,0x04000210,0x8,0x208,0x04000008,0x08000000,0x08000020,0x30};
    for(unsigned i=0;i<ARRAY_SIZE(flags);i++){
        struct ciuki_w32_spawn_args a={.image=scratch.address,.command=scratch.address+256,
            .environment=scratch.address+512,.environment_bytes=sizeof(env),.flags=flags[i]};
        CHECK(!w32_process_call(parent,&a) && !a.error && a.pid && a.process_handle && a.thread_handle);
        struct process *child=proc_find(a.pid);CHECK(child && child->published);
        CHECK(security_same(parent->process,child));
        CHECK(child->subject!=parent->process->subject);
        CHECK(child->ppid==parent->process->pid && child->creators[0]==parent->process->pid);
        struct ciuki_w32_system_args basic={.header={1,sizeof(basic),W32_SYSTEM,0},
            .action=W32_S_PROCESS_BASIC,.handle=a.process_handle};
        CHECK(!w32_record_validate(&basic,sizeof(basic),true));
        CHECK(!w32_system_call(parent,&basic) && !basic.error && basic.value==child->pid &&
            basic.low==parent->process->pid && basic.high==child->w32_peb && basic.extra==259 && basic.result==8);
        uint32_t ids[2];struct proc_thread *ct=0;
        for(unsigned j=0;j<CIUKI_THREAD_MAX;j++){
            struct proc_thread *v=proc_thread_slot(j);if(v && v->process==child){ct=v;break;}
        }
        CHECK(ct && !ua_read(child->memory,ids,ct->teb+0x20,sizeof(ids)) && ids[0]==a.pid && ids[1]==a.tid);
        struct ciuki_w32_snapshot_args snap={.action=1,.flags=2};
        CHECK(!w32_snapshot_call(parent,&snap) && !snap.error);
        struct ciuki_w32_snapshot_entry entry;bool found=false;
        for(unsigned j=0;j<CIUKI_PROCESS_MAX;j++){
            struct ciuki_w32_snapshot_args next={.action=j?3:2,.handle=snap.result,
                .buffer=scratch.address+2048,.bytes=sizeof(entry)};
            CHECK(!w32_snapshot_call(parent,&next));if(next.error==18)break;
            CHECK(!next.error && !ua_read(parent->process->memory,&entry,scratch.address+2048,sizeof(entry)));
            if(entry.id==child->pid){CHECK(entry.parent==parent->process->pid);found=true;break;}
        }
        CHECK(found && !w32_handle_close(parent->process,snap.result));
        CHECK(child->pgid==((flags[i]&0x200) && !(flags[i]&0x10)?child->pid:parent->process->pgid));
        uint32_t parameters;struct ciuki_w32_parameters p;char copied[sizeof(command)];
        CHECK(!ua_read(child->memory,&parameters,child->w32_peb+16,4));
        CHECK(!ua_read(child->memory,&p,parameters,sizeof(p)));
        CHECK(!ua_read(child->memory,copied,p.command_line,sizeof(copied)) && !memcmp(copied,command,sizeof(command)));
        char copied_env[sizeof(env)-1]; /* the block's double NUL, excluding C's extra terminator */
        CHECK(!ua_read(child->memory,copied_env,p.environment,sizeof(copied_env)) && !memcmp(copied_env,env,sizeof(copied_env)));
        struct ciuki_w32_system_args pi={.header={1,sizeof(pi),W32_SYSTEM,0},.action=W32_S_PROCESS_INFO,
            .handle=a.process_handle,.low=scratch.address+2048,.extra=sizeof(struct ciuki_w32_process_info)};
        struct ciuki_w32_process_info metadata;
        CHECK(!w32_system_call(parent,&pi)&&!pi.error&&pi.result);
        CHECK(!ua_read(parent->process->memory,&metadata,pi.low,sizeof(metadata)));
        CHECK(metadata.creation_time && !metadata.exit_time && metadata.handles==child->w32->handles);
        /* Source Unicode is decoded into an NT device path, not byte-widened. */
        const char unicode[]="C:\\Games\\caf\xc3\xa9.exe";
        memcpy(child->w32_source_name,unicode,sizeof(unicode));
        memset(metadata.image,0,sizeof(metadata.image));w32_process_metadata(child,&metadata);
        CHECK(metadata.image[0]=='\\'&&metadata.image[1]=='D');
        bool accent=false;for(unsigned n=0;n<288;n++)if(metadata.image[n]==0xe9)accent=true;CHECK(accent);
        /* Retired thread accounting survives a process-object query after
         * the process address space is gone. */
        ct->task->kernel_ticks=3;ct->task->user_ticks=5;
        w32_thread_died(ct);w32_thread_died(ct);w32_process_died(child);
        /* R15: a signalled thread is still a valid set-information object.
         * Its handle remains valid even after the broker child is reaped. */
        struct ciuki_w32_system_args hide={.header={1,sizeof(hide),W32_SYSTEM,0},
            .action=W32_S_THREAD_HIDE,.handle=a.thread_handle};
        CHECK(!w32_system_call(parent,&hide)&&!hide.error&&hide.result);
        CHECK(child->w32->identity->u.process.info->kernel_time==30000 &&
            child->w32->identity->u.process.info->user_time==50000);
        pi.result=pi.error=0;CHECK(!w32_system_call(parent,&pi)&&!pi.error);
        CHECK(!ua_read(parent->process->memory,&metadata,pi.low,sizeof(metadata)) && metadata.exit_time &&
            metadata.kernel_time==30000 && metadata.user_time==50000);
        proc_discard(child);
        hide.result=hide.error=0;
        CHECK(!w32_system_call(parent,&hide)&&!hide.error&&hide.result);
        CHECK(w32_lookup(parent,a.thread_handle,W32_OBJ_THREAD)->u.thread.debug_hidden);
        /* Reap cannot erase the full-credential isolation check. */
        struct ciuki_credential caller=parent->process->subject->credential;
        parent->process->subject->credential.session_id++;
        hide.result=hide.error=0;
        CHECK(!w32_system_call(parent,&hide)&&hide.error==5&&!hide.result);
        parent->process->subject->credential=caller;
        parent->process->subject->credential.group_count^=1;
        hide.result=hide.error=0;
        CHECK(!w32_system_call(parent,&hide)&&hide.error==5&&!hide.result);
        parent->process->subject->credential=caller;
        uint32_t query_thread;
        CHECK(!w32_handle_install(parent->process,w32_lookup(parent,a.thread_handle,W32_OBJ_THREAD),
            0x40,false,&query_thread));
        hide.handle=query_thread;hide.result=hide.error=0;
        CHECK(!w32_system_call(parent,&hide)&&hide.error==5&&!hide.result);
        CHECK(!w32_handle_close(parent->process,query_thread));
        pi.result=pi.error=0;CHECK(!w32_system_call(parent,&pi)&&!pi.error);
        CHECK(!ua_read(parent->process->memory,&metadata,pi.low,sizeof(metadata))&&metadata.exit_time&&metadata.kernel_time==30000&&metadata.user_time==50000);
        CHECK(!w32_handle_close(parent->process,a.process_handle) && !w32_handle_close(parent->process,a.thread_handle));
        hide.handle=a.thread_handle;hide.result=hide.error=0;
        CHECK(!w32_system_call(parent,&hide)&&hide.error==6&&!hide.result);
    }
    puts("PASS fx-safedisc round 11 CreateProcess: caller is creator, basic/Toolhelp/TEB agree, command and environment unchanged");
    /* The mask is W32_SPAWN_CREATION_FLAGS: DEBUG_PROCESS, CREATE_SEPARATE_WOW_VDM, a private bit and two priority
     * classes at once stay ERROR_INVALID_PARAMETER with no child. */
    {
        const uint32_t refused[]={0x1,0x2,0x800,0x00010000,0x60,0x8|0x60};
        for(unsigned i=0;i<ARRAY_SIZE(refused);i++){
            struct ciuki_w32_spawn_args a={.image=scratch.address,.command=scratch.address+256,
                .environment=scratch.address+512,.environment_bytes=sizeof(env),.flags=refused[i]};
            CHECK(!w32_process_call(parent,&a) && a.error==87 && !a.pid && !a.process_handle);
        }
        CHECK((W32_SPAWN_CREATION_FLAGS&0x0fffffffu)==0x0c0003fcu);
        puts("PASS fx-oopcom W32_PROCESS: DETACHED_PROCESS and CREATE_NO_WINDOW start the child, other flags stay 87");
    }
    /* fx-safedisc round 6: the SafeDisc process's children (its cleanup
     * child) are traced, the children of other processes are not; the
     * parent's CreateProcess is recorded, DEBUG_PROCESS included. */
    {
        CHECK(diag_state(parent->process) && !parent->process->w32->secdrv && !parent->process->w32->protect_trace);
        for(unsigned traced=0;traced<2;traced++){
            parent->process->w32->secdrv=traced;
            klog_format=true;klog_text[0]=0;
            struct ciuki_w32_spawn_args a={.image=scratch.address,.command=scratch.address+256,
                .environment=scratch.address+512,.environment_bytes=sizeof(env),.flags=4};
            CHECK(!w32_process_call(parent,&a) && !a.error && a.pid);
            struct process *child=proc_find(a.pid);CHECK(child && child->w32->protect_trace==(bool)traced && !child->w32->secdrv);
            char want[128];snprintf(want,sizeof(want),"site=CreateProcess detail=flags-00000004:error-0:child-%u",a.pid);
            CHECK(traced?strstr(klog_text,want)!=0:!klog_text[0]);
            CHECK(!w32_handle_close(parent->process,a.process_handle) && !w32_handle_close(parent->process,a.thread_handle));
            proc_discard(child);
            struct ciuki_w32_spawn_args debug={.image=scratch.address,.command=scratch.address+256,
                .environment=scratch.address+512,.environment_bytes=sizeof(env),.flags=1};
            klog_text[0]=0;
            CHECK(!w32_process_call(parent,&debug) && debug.error==87 && !debug.pid);
            CHECK(traced?strstr(klog_text,"site=CreateProcess detail=flags-00000001:error-87:child-0")!=0:!klog_text[0]);
            klog_format=false;
        }
        parent->process->w32->secdrv=false;
        puts("PASS fx-safedisc round 6 protection trace: a secdrv@1 process's children are traced, CreateProcess recorded (DEBUG_PROCESS 87)");
    }
    /* fx-installcompat: a bare image name found by the CreateProcess search
     * (here in the parent's current directory, the root) reaches the child
     * fully qualified: PEB ImagePathName, GetModuleFileName and the source
     * name the child's own searches and the IS5/Win16 admission read in the
     * child's current directory. Before, the child kept "fixture.exe". */
    {
        const char bare[]="fixture.exe",bare_command[]="fixture.exe /bare";
        CHECK(!ua_write(parent->process->memory,scratch.address+1024,bare,sizeof(bare)));
        CHECK(!ua_write(parent->process->memory,scratch.address+1280,bare_command,sizeof(bare_command)));
        /* The parent has no application directory, so the search reaches its
         * current directory (a native-named parent's directory step already
         * yields an absolute native name, which stays verbatim). */
        char saved_source[sizeof(parent->process->w32_source_name)];
        memcpy(saved_source,parent->process->w32_source_name,sizeof(saved_source));
        parent->process->w32_source_name[0]=0;
        for(unsigned qualified=0;qualified<2;qualified++){
            native_path_root=qualified;
            struct ciuki_w32_spawn_args a={.image=scratch.address+1024,.command=scratch.address+1280,
                .environment=scratch.address+512,.environment_bytes=sizeof(env)};
            CHECK(!w32_process_call(parent,&a) && !a.error && a.pid);
            struct process *child=proc_find(a.pid);CHECK(child);
            uint32_t parameters;struct ciuki_w32_parameters p;char image_path[64]={0},copied[sizeof(bare_command)];
            CHECK(!ua_read(child->memory,&parameters,child->w32_peb+16,4));
            CHECK(!ua_read(child->memory,&p,parameters,sizeof(p)));
            CHECK(!ua_read(child->memory,image_path,p.image_path,sizeof("C:\\fixture.exe")));
            /* The service completes it; a name it cannot complete keeps the searched spelling. */
            const char *expected=qualified?"C:\\fixture.exe":"fixture.exe";
            CHECK(!strcmp(image_path,expected) && !strcmp(child->w32_source_name,expected));
            CHECK(!ua_read(child->memory,copied,p.command_line,sizeof(copied)) && !memcmp(copied,bare_command,sizeof(bare_command)));
            CHECK(!w32_handle_close(parent->process,a.process_handle) && !w32_handle_close(parent->process,a.thread_handle));
            proc_discard(child);
        }
        /* fx-instacc round 5 (D9): lpApplicationName (W32_SPAWN_EXPLICIT_IMAGE): the name exactly, completed in the
         * current directory; no default extension ("This parameter must include the file name extension"). */
        {
            const char noext[]="fixture",noext_command[]="fixture /x";
            CHECK(!ua_write(parent->process->memory,scratch.address+1024,noext,sizeof(noext)));
            CHECK(!ua_write(parent->process->memory,scratch.address+1280,noext_command,sizeof(noext_command)));
            struct ciuki_w32_spawn_args a={.image=scratch.address+1024,.command=scratch.address+1280,
                .environment=scratch.address+512,.environment_bytes=sizeof(env),.handle_flags=W32_SPAWN_EXPLICIT_IMAGE};
            CHECK(!w32_process_call(parent,&a) && a.error==2 && !a.pid);   /* searched, ".exe" appended: it would start */
            CHECK(!ua_write(parent->process->memory,scratch.address+1024,bare,sizeof(bare)));
            struct ciuki_w32_spawn_args b={.image=scratch.address+1024,.command=scratch.address+1280,
                .environment=scratch.address+512,.environment_bytes=sizeof(env),.handle_flags=W32_SPAWN_EXPLICIT_IMAGE};
            CHECK(!w32_process_call(parent,&b) && !b.error && b.pid);      /* the current directory completes it */
            struct process *child=proc_find(b.pid);CHECK(child);
            CHECK(!w32_handle_close(parent->process,b.process_handle) && !w32_handle_close(parent->process,b.thread_handle));
            proc_discard(child);
        }
        native_path_root=false;
        memcpy(parent->process->w32_source_name,saved_source,sizeof(saved_source));
        puts("PASS fx-installcompat CreateProcess: a searched bare image name reaches the child fully qualified, command line verbatim");
        puts("PASS fx-instacc round 5 CreateProcess lpApplicationName: exact name in the current directory, no default extension, no search");
    }
    /* fx-instacc round 9: the RunOnce hand-off of acc-installer-restart (76379d87, image 1f26524ed) through the
     * syscall entry runonce.exe's CreateProcessA reaches (w32_syscall: w32_record_validate, then
     * w32_process_call), with the record kernel32 builds for apps/w32srv/runonce_client.c's
     * CreateProcessA(image, GetCommandLineA(), 0, 0, FALSE, 0, NULL, "C:\\WINDOWS", &startup, &info): the
     * REGISTRY broker's bound image as lpApplicationName (W32_SPAWN_EXPLICIT_IMAGE) and shellaudit's RunOnce
     * value "Cleanup" verbatim as the command line. On 1f26524ed the validator refused handle_flags bit 5
     * (-EINVAL; kernel32 k32_status: ERROR_INVALID_PARAMETER) and the desktop wrote
     * "[console] [win32] restart runonce launch-failed value=87". */
    {
        static const char *const images[]={"C:\\WINDOWS\\TEMP\\ONCE.EXE","C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local\\Temp\\ONCE.EXE"};
        const char handed[]="C:\\WINDOWS\\TEMP\\ONCE.EXE",directory[]="C:\\WINDOWS";
        const struct ciuki_w32_startup startup={0};
        native_path_drive=true;chdir_windows=true;
        for(unsigned i=0;i<ARRAY_SIZE(images);i++){
            CHECK(!ua_write(parent->process->memory,scratch.address+1024,images[i],(uint32_t)strlen(images[i])+1));
            CHECK(!ua_write(parent->process->memory,scratch.address+1536,handed,sizeof(handed)));
            CHECK(!ua_write(parent->process->memory,scratch.address+1792,directory,sizeof(directory)));
            CHECK(!ua_write(parent->process->memory,scratch.address+1856,&startup,sizeof(startup)));
            struct ciuki_w32_spawn_args a={.image=scratch.address+1024,.startup=scratch.address+1856,
                .handle_flags=W32_SPAWN_EXPLICIT_IMAGE,.command=scratch.address+1536,.directory=scratch.address+1792,
                .environment=scratch.address+512,.environment_bytes=sizeof(env)};
            a.header=(struct ciuki_w32_header){1,sizeof(a),W32_PROCESS,0};
            const uint32_t va=scratch.address+3072;
            CHECK(!ua_write(parent->process->memory,va,&a,sizeof(a)));
            struct trap_frame tf={.eax=96,.ebx=va,.ecx=sizeof(a)};
            int32_t status=w32_syscall(&tf);
            CHECK(!ua_read(parent->process->memory,&a,va,sizeof(a)));
            printf("runonce hand-off %s: status %d error %u pid %u\n",images[i],status,a.error,a.pid);
            CHECK(!status && tf.eax==0 && !a.error && a.pid && a.process_handle && a.thread_handle);
            struct process *child=proc_find(a.pid);CHECK(child && child->personality==PROC_WIN32);
            uint32_t parameters;struct ciuki_w32_parameters p;char got[96]={0};
            CHECK(!ua_read(child->memory,&parameters,child->w32_peb+16,4));
            CHECK(!ua_read(child->memory,&p,parameters,sizeof(p)));
            CHECK(!ua_read(child->memory,got,p.command_line,sizeof(handed)) && !strcmp(got,handed));   /* the value, verbatim */
            CHECK(!ua_read(child->memory,got,p.image_path,(uint32_t)strlen(images[i])+1) && !strcmp(got,images[i]));
            CHECK(!w32_handle_close(parent->process,a.process_handle) && !w32_handle_close(parent->process,a.thread_handle));
            proc_discard(child);
        }
        /* the same record with bit 5 and the standard descriptor map (CreateProcessA with lpApplicationName and
         * STARTF_USESTDHANDLES over native pipes) passes the validator too; the reserved bits stay refused */
        struct ciuki_w32_spawn_args v={.header={1,sizeof(v),W32_PROCESS,0},.image=scratch.address+1024,.command=scratch.address+1536,
            .environment=scratch.address+512,.environment_bytes=sizeof(env)};
        v.handle_flags=3u|W32_SPAWN_EXPLICIT_IMAGE;CHECK(!w32_record_validate(&v,sizeof(v),true));
        v.handle_flags=W32_SPAWN_EXPLICIT_IMAGE|W32_SPAWN_STD_MAP|(W32_SPAWN_STD_NONE<<8)|(W32_SPAWN_STD_NONE<<16)|(W32_SPAWN_STD_NONE<<24);
        CHECK(!w32_record_validate(&v,sizeof(v),true));
        static const uint32_t reserved[]={4u,8u,0x40u,0x80u};
        for(unsigned i=0;i<ARRAY_SIZE(reserved);i++){
            v.handle_flags=W32_SPAWN_EXPLICIT_IMAGE|reserved[i];CHECK(w32_record_validate(&v,sizeof(v),true)==-EINVAL);
            v.handle_flags=W32_SPAWN_STD_MAP|reserved[i]|(W32_SPAWN_STD_NONE<<8)|(W32_SPAWN_STD_NONE<<16)|(W32_SPAWN_STD_NONE<<24);
            CHECK(w32_record_validate(&v,sizeof(v),true)==-EINVAL);
        }
        native_path_drive=false;chdir_windows=false;
        puts("PASS fx-instacc round 9 RunOnce hand-off: CreateProcessA(bound image, command, \"C:\\WINDOWS\") passes the syscall validator and starts the child (acc-installer-restart 76379d87 launch-failed 87)");
    }
    /* fx-inst-engines: CreateProcess of a native program, as ShellExecute runs the txtfile association
     * ("/Programs/ciuknote" "%1") for a setup's readme. The name is tried as given (the Windows ".exe" rule named
     * a missing file: error 2), and the native child gets argv from the command line by the C runtime rules, a
     * drive path as its native path. The stack's string area ends at CIUKI_MAIN_STACK_LIMIT: argv, then envp. */
    {
        const char image[]="/Programs/ciuknote";
        const char line[]="\"/Programs/ciuknote\" \"C:\\Program Files\\Setup Factory\\readme.txt\" x\\\"y  \"a b\" \xe9";
        const char expected[]="/Programs/ciuknote\0/Program Files/Setup Factory/readme.txt\0x\"y\0a b\0\xc3\xa9\0A=B";
        CHECK(!ua_write(parent->process->memory,scratch.address+1024,image,sizeof(image)));
        CHECK(!ua_write(parent->process->memory,scratch.address+1280,line,sizeof(line)));
        native_path_drive=true;
        struct ciuki_w32_spawn_args a={.image=scratch.address+1024,.command=scratch.address+1280,
            .environment=scratch.address+512,.environment_bytes=sizeof(env)};
        CHECK(!w32_process_call(parent,&a));
        if(a.error){printf("native CreateProcess: error %u\n",a.error);CHECK(false);}
        struct process *child=proc_find(a.pid);CHECK(child && child->personality!=PROC_WIN32);
        char got[sizeof(expected)];
        CHECK(!ua_read(child->memory,got,CIUKI_MAIN_STACK_LIMIT-sizeof(expected),sizeof(expected)));
        if(memcmp(got,expected,sizeof(expected))){
            for(unsigned i=0;i<sizeof(got);i++)if(!got[i])got[i]='|';
            got[sizeof(got)-1]=0;printf("native argv: [%s]\n",got);CHECK(false);
        }
        CHECK(!w32_handle_close(parent->process,a.process_handle) && !w32_handle_close(parent->process,a.thread_handle));
        proc_discard(child);
        native_path_drive=false;
        puts("PASS fx-inst-engines CreateProcess: a native program by its own name, argv split by the C runtime rules, drive paths native");
    }
    /* fx-stockapps: WRITE.EXE's native child gets the exact Worms-style
     * document as one UTF-8 native argv entry, without the launcher name. */
    {
        const char image[]="/Programs/wordpad";
        const char line[]="\"/Programs/wordpad\" \"c:\\Team17\\Worms Armageddon\\readme.rtf\"";
        const char expected[]="/Programs/wordpad\0/Team17/Worms Armageddon/readme.rtf\0A=B";
        CHECK(!ua_write(parent->process->memory,scratch.address+1024,image,sizeof(image)));
        CHECK(!ua_write(parent->process->memory,scratch.address+1280,line,sizeof(line)));
        native_path_drive=true;
        struct ciuki_w32_spawn_args a={.image=scratch.address+1024,.command=scratch.address+1280,
            .environment=scratch.address+512,.environment_bytes=sizeof(env),.handle_flags=W32_SPAWN_EXPLICIT_IMAGE};
        CHECK(!w32_process_call(parent,&a) && !a.error);
        struct process *child=proc_find(a.pid);CHECK(child && child->personality!=PROC_WIN32);
        char got[sizeof(expected)];
        CHECK(!ua_read(child->memory,got,CIUKI_MAIN_STACK_LIMIT-sizeof(expected),sizeof(expected)));
        CHECK(!memcmp(got,expected,sizeof(expected)));
        CHECK(!w32_handle_close(parent->process,a.process_handle) && !w32_handle_close(parent->process,a.thread_handle));
        proc_discard(child);native_path_drive=false;
        puts("PASS fx-stockapps WRITE child: explicit native WordPad, quoted Worms RTF path in argv");
    }
    /* fx-dosfromwin: CreateProcess of a batch file and of the command
     * interpreter (no native COMMAND.COM: the DOS session's own, through the
     * agent's --shell). The process handle is the agent's; on the old code
     * the batch file was error 193 and command.com error 2. */
    {
        const char shell_env[]="A=B\0COMSPEC=C:\\WINDOWS\\COMMAND\\COMMAND.COM\0";
        struct { const char *image,*command,*expected; } runs[]={
            {"C:\\INSTALL.BAT","INSTALL.BAT /Q","\"" W32_DOS_AGENT "\" --app-name \"C:\\INSTALL.BAT\" INSTALL.BAT /Q"},
            {"command.com","command.com /c install.bat > log.txt",
             "\"" W32_DOS_AGENT "\" --shell \"C:\\WINDOWS\\COMMAND\\COMMAND.COM\" command.com /c install.bat > log.txt"},
            {"C:\\WINDOWS\\COMMAND.COM","C:\\WINDOWS\\COMMAND.COM /C X.BAT",
             "\"" W32_DOS_AGENT "\" --shell \"C:\\WINDOWS\\COMMAND.COM\" C:\\WINDOWS\\COMMAND.COM /C X.BAT"}};
        CHECK(!ua_write(parent->process->memory,scratch.address+2048,shell_env,sizeof(shell_env)));
        for(unsigned i=0;i<ARRAY_SIZE(runs);i++){
            CHECK(!ua_write(parent->process->memory,scratch.address+1024,runs[i].image,(uint32_t)strlen(runs[i].image)+1));
            CHECK(!ua_write(parent->process->memory,scratch.address+1280,runs[i].command,(uint32_t)strlen(runs[i].command)+1));
            struct ciuki_w32_spawn_args a={.image=scratch.address+1024,.command=scratch.address+1280,
                .environment=scratch.address+2048,.environment_bytes=sizeof(shell_env)};
            CHECK(!w32_process_call(parent,&a));
            if(a.error){printf("dos CreateProcess %s: error %u\n",runs[i].image,a.error);CHECK(false);}
            struct process *child=proc_find(a.pid);CHECK(child && child->personality==PROC_WIN32);
            uint32_t parameters;struct ciuki_w32_parameters p;char got[160]={0};
            CHECK(!ua_read(child->memory,&parameters,child->w32_peb+16,4));
            CHECK(!ua_read(child->memory,&p,parameters,sizeof(p)));
            CHECK(!ua_read(child->memory,got,p.image_path,sizeof(W32_DOS_AGENT)) && !strcmp(got,W32_DOS_AGENT));
            CHECK(!ua_read(child->memory,got,p.command_line,(uint32_t)strlen(runs[i].expected)+1));
            if(strcmp(got,runs[i].expected)){printf("dos CreateProcess line: [%s]\n",got);CHECK(false);}
            CHECK(!w32_handle_close(parent->process,a.process_handle) && !w32_handle_close(parent->process,a.thread_handle));
            proc_discard(child);
        }
        /* A name that is not the interpreter keeps the search's error 2. */
        const char missing[]="nothere.com";
        CHECK(!ua_write(parent->process->memory,scratch.address+1024,missing,sizeof(missing)));
        CHECK(!ua_write(parent->process->memory,scratch.address+1280,missing,sizeof(missing)));
        struct ciuki_w32_spawn_args a={.image=scratch.address+1024,.command=scratch.address+1280,
            .environment=scratch.address+2048,.environment_bytes=sizeof(shell_env)};
        CHECK(!w32_process_call(parent,&a) && a.error==2 && !a.pid);
        puts("PASS fx-dosfromwin CreateProcess: .BAT and COMMAND.COM (bare via COMSPEC, explicit) start the DOS agent, other missing names stay error 2");
        /* fx-instacc round 6 (third review, item 9): lpApplicationName (W32_SPAWN_EXPLICIT_IMAGE) names one file;
         * the virtual interpreter stands in only for its documented identity (Windows 98's C:\WINDOWS\COMMAND.COM,
         * the COMSPEC CiukiOS publishes), never for another missing COMMAND.COM (round 5 started the DOS agent). */
        static const struct { const char *image; uint32_t error; } explicit_runs[]={
            {"C:\\missing\\COMMAND.COM",2},{"command.com",2},{"C:\\WINDOWS\\SYSTEM\\command.com",2},
            {"C:\\WINDOWS\\COMMAND.COM",0},{"c:/windows/command/command.com",0}};
        for(unsigned i=0;i<ARRAY_SIZE(explicit_runs);i++){
            CHECK(!ua_write(parent->process->memory,scratch.address+1024,explicit_runs[i].image,(uint32_t)strlen(explicit_runs[i].image)+1));
            CHECK(!ua_write(parent->process->memory,scratch.address+1280,"command.com /c x.bat",sizeof("command.com /c x.bat")));
            struct ciuki_w32_spawn_args e={.image=scratch.address+1024,.command=scratch.address+1280,
                .environment=scratch.address+2048,.environment_bytes=sizeof(shell_env),.handle_flags=W32_SPAWN_EXPLICIT_IMAGE};
            CHECK(!w32_process_call(parent,&e));
            printf("explicit CreateProcess %s: error %u pid %u\n",explicit_runs[i].image,e.error,e.pid);
            if(explicit_runs[i].error){CHECK(e.error==explicit_runs[i].error && !e.pid);continue;}
            CHECK(!e.error && e.pid);
            struct process *child=proc_find(e.pid);CHECK(child && child->personality==PROC_WIN32);
            uint32_t parameters;struct ciuki_w32_parameters p;char got[160]={0};
            CHECK(!ua_read(child->memory,&parameters,child->w32_peb+16,4));
            CHECK(!ua_read(child->memory,&p,parameters,sizeof(p)));
            CHECK(!ua_read(child->memory,got,p.image_path,sizeof(W32_DOS_AGENT)) && !strcmp(got,W32_DOS_AGENT));
            CHECK(!w32_handle_close(parent->process,e.process_handle) && !w32_handle_close(parent->process,e.thread_handle));
            proc_discard(child);
        }
        puts("PASS fx-instacc round 6 CreateProcess lpApplicationName: a missing COMMAND.COM elsewhere is error 2, the interpreter's own identity starts the DOS agent");
    }
    /* fx-bc-ax8: STARTF_USESTDHANDLES over native descriptors: the parent's
     * descriptors 5 and 6 become the child's 1 and 2; 0 keeps the default. */
    {
        struct proc_fd saved[7];memcpy(saved,parent->process->fds,sizeof(saved));
        struct test_object pipe_ends[2]={{.object={obj_retain,obj_release,true},.id=0},{.object={obj_retain,obj_release,true},.id=1}};
        unsigned refs[2]={object_refs[0],object_refs[1]};
        parent->process->fds[5]=(struct proc_fd){&pipe_ends[0].object,0};
        parent->process->fds[6]=(struct proc_fd){&pipe_ends[1].object,0};
        uint32_t map=W32_SPAWN_STD_MAP|(W32_SPAWN_STD_NONE<<8)|(5u<<16)|(6u<<24);
        struct ciuki_w32_spawn_args a={.image=scratch.address,.command=scratch.address+256,
            .environment=scratch.address+512,.environment_bytes=sizeof(env),.handle_flags=map};
        a.header=(struct ciuki_w32_header){1,sizeof(a),W32_PROCESS,0};
        CHECK(!w32_record_validate(&a,sizeof(a),true));
        CHECK(!w32_process_call(parent,&a) && !a.error && a.pid);
        struct process *child=proc_find(a.pid);CHECK(child);
        CHECK(child->fds[1].object==&pipe_ends[0].object && child->fds[2].object==&pipe_ends[1].object);
        CHECK(child->fds[0].object==parent->process->fds[0].object);
        CHECK(object_refs[0]==refs[0]+1 && object_refs[1]==refs[1]+1);
        CHECK(!w32_handle_close(parent->process,a.process_handle) && !w32_handle_close(parent->process,a.thread_handle));
        proc_discard(child);
        struct ciuki_w32_spawn_args bad=a;bad.pid=bad.tid=bad.process_handle=bad.thread_handle=bad.error=0;
        bad.handle_flags=W32_SPAWN_STD_MAP|(200u<<8)|(W32_SPAWN_STD_NONE<<16)|(W32_SPAWN_STD_NONE<<24);
        CHECK(w32_record_validate(&bad,sizeof(bad),true)==-EINVAL);
        /* fx-instacc round 9: bit 5 is W32_SPAWN_EXPLICIT_IMAGE since round 5; bit 6 stays reserved */
        bad.handle_flags=0x40;CHECK(w32_record_validate(&bad,sizeof(bad),true)==-EINVAL);
        bad.handle_flags=W32_SPAWN_STD_MAP|(9u<<8)|(W32_SPAWN_STD_NONE<<16)|(W32_SPAWN_STD_NONE<<24);   /* descriptor 9 is not open */
        CHECK(w32_process_call(parent,&bad)<0 || bad.error);
        parent->process->fds[5].flags=FD_CLOEXEC;bad.error=0;   /* a non-inheritable source never reaches a child */
        bad.handle_flags=W32_SPAWN_STD_MAP|(5u<<8)|(W32_SPAWN_STD_NONE<<16)|(W32_SPAWN_STD_NONE<<24);
        CHECK(w32_process_call(parent,&bad)<0 || bad.error);
        memcpy(parent->process->fds,saved,sizeof(saved));
        puts("PASS w32 spawn standard descriptor map: pipe ends become 0-2, default kept, invalid sources refused");
    }
    /* fx-launchfb: real CreateProcess publication, independent pending children,
     * FORCEOFF/ON, delegated desktop query, presentation, idle, exit and timeout. */
    struct process *children[4];
    const uint32_t feedback_flags[]={0,0x40,0x80,0xc0};
    struct ciuki_w32_system_args denied={.action=W32_S_LAUNCH_FEEDBACK};
    CHECK(!w32_system_call(parent,&denied) && denied.error==5);
    for(unsigned i=0;i<4;i++){
        struct ciuki_w32_startup startup={.flags=feedback_flags[i]};
        CHECK(!ua_write(parent->process->memory,scratch.address+768,&startup,sizeof(startup)));
        struct ciuki_w32_spawn_args spawn={.image=scratch.address,.command=scratch.address+256,
            .environment=scratch.address+512,.environment_bytes=sizeof(env),.startup=scratch.address+768};
        CHECK(!w32_process_call(parent,&spawn) && !spawn.error);
        children[i]=proc_find(spawn.pid);CHECK(children[i]);
        CHECK(!!children[i]->w32->launch_feedback_until==(i<2));
        CHECK(!w32_handle_close(parent->process,spawn.process_handle));
        CHECK(!w32_handle_close(parent->process,spawn.thread_handle));
    }
    uint32_t saved_desktop=fake_desktop_pid;
    struct w32_process desktop_w32={.service=W32_SERVICE_DESKTOP};
    struct process desktop={.pid=0x123456,.state=PROC_LIVE,.personality=PROC_NATIVE,.w32=&desktop_w32,.subject=parent->process->subject};
    struct proc_thread desktop_thread={.process=&desktop};fake_desktop_pid=desktop.pid;
    parent->process->w32->launch_feedback_until=0;
    struct ciuki_w32_system_args query={.action=W32_S_LAUNCH_FEEDBACK};
    CHECK(!w32_system_call(&desktop_thread,&query) && !query.error && query.result==2);
    query.value=children[0]->pid;
    CHECK(!w32_system_call(&desktop_thread,&query) && !query.error && query.result==1);
    struct proc_thread child_thread={.process=children[1]};
    struct ciuki_w32_system_args idle={.action=W32_S_LAUNCH_IDLE};
    CHECK(!w32_system_call(&child_thread,&idle) && !idle.error);
    query.value=0;CHECK(!w32_system_call(&desktop_thread,&query) && query.result==0);
    children[0]->w32->launch_feedback_until=w32_now()+5000;
    children[1]->w32->launch_feedback_until=w32_now()+5000;
    children[1]->state=PROC_ZOMBIE;
    CHECK(!w32_system_call(&desktop_thread,&query) && query.result==1);
    uint64_t saved_ticks=g_ticks;g_ticks+=5000;
    CHECK(!w32_system_call(&desktop_thread,&query) && !query.result && !query.low && !query.high);
    g_ticks=saved_ticks;
    children[1]->state=PROC_LIVE;
    /* fx-inst-acceptance: the kernel half of WaitForInputIdle on a real child process. A GUI-subsystem child that has
     * not created its queue yet is not idle (WAIT_TIMEOUT: the caller keeps waiting; it used to fail at once with
     * ERROR_NOT_GUI_PROCESS); the idle latch answers 0; a console child, an exited child and a closed handle fail. */
    {
        uint32_t handle;struct w32_process *w=children[2]->w32;
        struct ciuki_w32_message_args q={.action=W32_MSG_INPUT_IDLE};
        CHECK(!w32_handle_install(parent->process,w->identity,0,false,&handle));
        w->gui=true;w->input_idle=false;q.token=handle;
        CHECK(!w32_message_call(parent,&q) && !q.error && q.result==W32_WAIT_TIMEOUT);
        w->input_idle=true;q=(struct ciuki_w32_message_args){.action=W32_MSG_INPUT_IDLE,.token=handle};
        CHECK(!w32_message_call(parent,&q) && !q.error && q.result==0);
        w->gui=false;w->input_idle=false;q=(struct ciuki_w32_message_args){.action=W32_MSG_INPUT_IDLE,.token=handle};
        CHECK(!w32_message_call(parent,&q) && q.error==1471 && q.result==W32_WAIT_FAILED);
        w->gui=true;children[2]->state=PROC_ZOMBIE;q=(struct ciuki_w32_message_args){.action=W32_MSG_INPUT_IDLE,.token=handle};
        CHECK(!w32_message_call(parent,&q) && q.error==6 && q.result==W32_WAIT_FAILED);
        children[2]->state=PROC_LIVE;
        CHECK(!w32_handle_close(parent->process,handle));
        q=(struct ciuki_w32_message_args){.action=W32_MSG_INPUT_IDLE,.token=handle};
        CHECK(!w32_message_call(parent,&q) && q.error==6 && q.result==W32_WAIT_FAILED);
        puts("PASS fx-inst-acceptance kernel input idle: no queue yet is not idle, latch, console 1471, exited and closed 6");
    }
    for(unsigned i=0;i<4;i++)proc_discard(children[i]);
    fake_desktop_pid=saved_desktop;
    puts("PASS fx-launchfb kernel: CreateProcess default/ON/OFF/both, overlap, authority, present, idle, exit, timeout");
    struct ciuki_w32_spawn_args bad={.flags=0x04000202};
    CHECK(!w32_process_call(parent,&bad) && bad.error==87 && !bad.pid && !bad.process_handle && !bad.thread_handle);
    struct ciuki_w32_vm release={.address=scratch.address,.flags=W32_MEM_RELEASE};
    CHECK(!w32_vm_free(parent->process->memory,&release));
    puts("w32 advpack spawn: default error mode, new group, console precedence, verbatim command and unknown-flag refusal PASS");
}
/* fx-safedisc round 8 (M1): another task while the kernel's NT-version
 * WriteProcessMemory waits. Each step it first sees the destination pages
 * unwritable with their protection, then ends one busy state: an object
 * page-in, then its own pin of a view page. (Round 9: a view being
 * unmapped is never waited for; test_safedisc_r9_unmap_races runs the
 * production unmap.) */
static struct uaddr *r8_memory;
static uint32_t r8_base,r8_pages,r8_protect;
static struct memory_object *r8_object;
static struct ua_pin *r8_pin;
static unsigned r8_waits;
static bool r8_closed(struct uaddr *u,uint32_t base,unsigned pages,uint32_t protect)
{
    if(ua_range(u,base,pages*PAGE_SIZE,PROT_WRITE))return false;
    for(unsigned i=0;i<pages;i++){
        struct ciuki_w32_memory_info q;uint32_t *e=pte(u,base+i*PAGE_SIZE,false);
        if((e&&(*e&PTE_W))||w32_vm_query(u,base+i*PAGE_SIZE,&q)||q.protect!=protect)return false;
    }
    return true;
}
static void r8_release(void)
{
    CHECK(r8_closed(r8_memory,r8_base,r8_pages,r8_protect));
    r8_waits++;
    if(r8_object){r8_object->busy=false;r8_object=0;}
    else if(r8_pin){ua_unpin(r8_memory,r8_pin);r8_pin=0;}
    if(!r8_object&&!r8_pin)on_schedule=0;
}
/* fx-safedisc round 9 (review H1): real interleavings of an NT-version
 * WriteProcessMemory (task A, the test's own context) with a production
 * UnmapViewOfFile (task B, a ucontext coroutine switched only at kernel
 * service points: a sleep, a preemption point, the file write of the view's
 * flush). Nothing is fabricated for A or B: B runs w32_view_call's unmap,
 * and a third task's pin is a real ua_pin (an I/O on the page). Round 8
 * slept under A's transaction (mutation) pin in w32_view_private (busy) and
 * in pin_wait_prepared, while B's release waits for that pin
 * (ua_w32_release -> pinned -> wait_metadata): the hooks fail the moment A
 * sleeps holding it. */
#include <ucontext.h>
static ucontext_t r9_main, r9_unmapper;
static char *r9_stack;
static struct task r9_task, r9_foreign_task;   /* B; the foreign pin's owner */
static struct task *r9_writer;                 /* A */
static struct proc_thread *r9_thread;
static struct uaddr *r9_u;
static uint32_t r9_view, r9_unmap_error;
static unsigned r9_mode, r9_writer_sleeps;
static bool r9_started, r9_done, r9_blocked, r9_in_flush;
static struct ua_pin *r9_foreign;
static void r9_switch(ucontext_t *from, ucontext_t *to, struct task *next)
{
    struct task *self=g_current;
    g_current=next; CHECK(!swapcontext(from,to)); g_current=self;
}
static bool r9_writer_pin(bool mutation)
{
    for (const struct ua_pin *q=r9_u->pins;q;q=q->next)
        if (q->task==r9_writer && (!mutation || q->mutation)) return true;
    return false;
}
static void r9_unmap_main(void)
{
    struct ciuki_w32_view_args unmap={.action=W32_VIEW_UNMAP,.address=r9_view};
    CHECK(!w32_view_call(r9_thread,&unmap));
    r9_unmap_error=unmap.error; r9_done=true;
    CHECK(!setcontext(&r9_main));
}
static void r9_start_unmap(void)
{
    if (!r9_stack) { r9_stack=malloc(512u*1024u); CHECK(r9_stack); }
    CHECK(!getcontext(&r9_unmapper));
    r9_unmapper.uc_stack.ss_sp=r9_stack; r9_unmapper.uc_stack.ss_size=512u*1024u; r9_unmapper.uc_link=0;
    makecontext(&r9_unmapper,r9_unmap_main,0);
    r9_started=true;
    r9_switch(&r9_main,&r9_unmapper,&r9_task);
}
static void r9_reset(unsigned mode, uint32_t view)
{
    r9_mode=mode; r9_view=view; r9_writer_sleeps=0; r9_unmap_error=0;
    r9_started=r9_done=r9_blocked=r9_in_flush=false;
    r9_task=(struct task){0}; r9_task.state=T_RUNNING;
}
static void r9_schedule(void)
{
    if (g_current==&r9_task) {
        /* B sleeps: its release waits (wait_metadata) for a mutation pin. */
        if (r9_writer_pin(true)) r9_blocked=true;
        r9_switch(&r9_unmapper,&r9_main,r9_writer);
        return;
    }
    if (g_current!=r9_writer) return;
    r9_writer_sleeps++;
    CHECK(!r9_writer_pin(true));   /* A never sleeps in its transaction */
    if (r9_mode==2 && r9_writer_sleeps==1) {
        /* A waits for the foreign pin holding no pin of the range: B's unmap
         * runs to its end (refused by that pin, as an unmap of a pinned
         * view always is), never blocked by A; then the pin's I/O ends. */
        r9_start_unmap();
        CHECK(r9_done && !r9_blocked && r9_unmap_error);
        struct task *self=g_current; g_current=&r9_foreign_task; ua_unpin(r9_u,r9_foreign); g_current=self;
        r9_foreign=0;
    } else if (r9_mode==3) {
        CHECK(r9_thread->process->state==PROC_LIVE);
        r9_thread->process->state=PROC_STOPPING;   /* TerminateProcess */
    }
}
static void r9_preempt(void)
{
    if (r9_mode!=1 || g_current!=r9_writer || r9_started || !r9_writer_pin(true)) return;
    /* A is at a service point of its transaction: B unmaps the view, is
     * admitted (nothing has touched the view yet), sets busy and blocks on
     * A's transaction pin. */
    r9_start_unmap();
    struct w32_view *v=view_at(r9_u,r9_view);
    CHECK(!r9_done && r9_blocked && v && v->busy);
}
static void r9_flush_io(void)
{
    if (r9_mode!=4 || g_current!=&r9_task) return;
    struct w32_view *v=view_at(r9_u,r9_view);
    CHECK(v && v->busy && !v->cow);   /* B is inside unmap_view's flush */
    r9_in_flush=true;
    r9_switch(&r9_unmapper,&r9_main,r9_writer);
}
static struct ciuki_w32_system_args r9_write(struct proc_thread *t, uint32_t from, uint32_t to, uint32_t bytes)
{
    struct process *p=t->process;
    const uint32_t record=t->teb+256;
    struct ciuki_w32_system_args s={.header={1,sizeof(s),W32_SYSTEM,0},.action=W32_S_WRITE_MEMORY,
                                    .handle=W32_CURRENT_PROCESS,.low=from,.high=to,.extra=bytes};
    CHECK(!ua_write(p->memory,record,&s,sizeof(s)));
    struct trap_frame tf={.eax=96,.ebx=record,.ecx=sizeof(s)};
    w32_syscall(&tf);
    CHECK(!ua_read(p->memory,&s,record,sizeof(s)));
    return s;
}
static uint32_t r9_map(struct proc_thread *t, uint32_t section, uint32_t bytes, uint32_t access, uint32_t protect)
{
    struct ciuki_w32_view_args v={.action=W32_VIEW_MAP,.section=section,.bytes=bytes,.access=access};
    CHECK(!w32_view_call(t,&v)&&!v.error);
    if (protect) { struct ciuki_w32_vm q=request(v.address,bytes,0,protect); CHECK(!w32_vm_protect(t->process->memory,&q)); }
    return v.address;
}
static void r9_unmap(struct proc_thread *t, uint32_t address)
{
    struct ciuki_w32_view_args v={.action=W32_VIEW_UNMAP,.address=address};
    CHECK(!w32_view_call(t,&v)&&!v.error&&!view_at(t->process->memory,address));
}
static void r9_close(struct proc_thread *t, uint32_t handle)
{
    struct ciuki_w32_object_args c={.action=W32_OBJ_CLOSE,.handle=handle};
    CHECK(!w32_object_call(t,&c)&&!c.error);
}
static void test_safedisc_r9_unmap_races(struct proc_thread *t)
{
    struct process *p=t->process;
    r9_writer=t->task; r9_thread=t; r9_u=p->memory;
    CHECK(g_current==t->task && !p->memory->pins);
    p->w32->nt_version=true;
    const uint32_t pages=17, bytes=pages*PAGE_SIZE;
    uint8_t *pattern=malloc(bytes),*read=malloc(bytes),*section_bytes=malloc(bytes);
    CHECK(pattern&&read&&section_bytes);
    for (uint32_t i=0;i<bytes;i++) pattern[i]=(uint8_t)(i*7u+1u);
    struct ciuki_w32_vm source=request(0,bytes,W32_MEM_RESERVE|W32_MEM_COMMIT,W32_PAGE_READWRITE);
    CHECK(!w32_vm_alloc(p->memory,&source)&&source.address);
    CHECK(!ua_write(p->memory,source.address,pattern,bytes));
    const unsigned credits=w32_accounts.cow_credits;
    struct ciuki_w32_section_args section={.kind=W32_SEC_PAGEFILE,.bytes=bytes,.protect=W32_PAGE_EXECUTE_READWRITE};
    CHECK(!w32_section_call(t,&section)&&!section.error);
    const uint32_t shared=r9_map(t,section.result,bytes,W32_FILE_MAP_WRITE,0);
    for (uint32_t i=0;i<bytes;i++) section_bytes[i]=(uint8_t)(0xa5u^(i>>12));
    CHECK(!ua_user_write(p->memory,shared,section_bytes,bytes));

    /* 1. B's unmap of a FILE_MAP_COPY view, PAGE_EXECUTE_READ, admitted at
     *    A's preemption point after 16 private pages, blocks on A's pin;
     *    A meets the busy view at page 17: 299 at once, no sleep, nothing
     *    written; then B's release goes on and the view is gone. */
    uint32_t copy=r9_map(t,section.result,bytes,W32_FILE_MAP_COPY,W32_PAGE_EXECUTE_READ);
    r9_reset(1,copy);
    on_preempt_point=r9_preempt; on_schedule=r9_schedule;
    struct ciuki_w32_system_args s=r9_write(t,source.address,copy,bytes);
    on_preempt_point=0; on_schedule=0;
    CHECK(r9_started && r9_blocked && !r9_done && !r9_writer_sleeps);
    CHECK(s.error==299 && !s.result && !r9_writer_pin(false));
    CHECK(!ua_read(p->memory,read,copy,16*PAGE_SIZE) && !memcmp(read,section_bytes,16*PAGE_SIZE));
    CHECK(r8_closed(p->memory,copy,16,W32_PAGE_EXECUTE_READ));
    CHECK(!ua_read(p->memory,read,shared,bytes) && !memcmp(read,section_bytes,bytes));
    r9_switch(&r9_main,&r9_unmapper,&r9_task);   /* B: no pin to wait for */
    CHECK(r9_done && !r9_unmap_error && !view_at(p->memory,copy) && !p->memory->pins);

    /* 2. Another task's pin (an I/O) on the first page: A waits holding no
     *    pin of the range, so B's unmap meanwhile ends (refused by that pin,
     *    not by A); the I/O ends and A writes its private copy. */
    copy=r9_map(t,section.result,2*PAGE_SIZE,W32_FILE_MAP_COPY,W32_PAGE_EXECUTE_READ);
    struct ua_pin foreign;
    g_current=&r9_foreign_task; CHECK(!ua_pin(p->memory,&foreign,copy,4,false)); g_current=t->task;
    r9_reset(2,copy); r9_foreign=&foreign;
    on_schedule=r9_schedule;
    s=r9_write(t,source.address,copy+0x10,4);
    on_schedule=0;
    CHECK(r9_writer_sleeps==1 && r9_started && r9_done && !r9_blocked && !r9_foreign);
    CHECK(!s.error && s.result==4 && !p->memory->pins && view_at(p->memory,copy));
    CHECK(!ua_read(p->memory,read,copy+0x10,4) && !memcmp(read,pattern,4));
    CHECK(r8_closed(p->memory,copy,2,W32_PAGE_EXECUTE_READ));
    CHECK(!ua_read(p->memory,read,shared+0x10,4) && !memcmp(read,section_bytes+0x10,4));
    r9_unmap(t,copy);

    /* 3. The same wait ends when the process is being stopped. */
    copy=r9_map(t,section.result,2*PAGE_SIZE,W32_FILE_MAP_COPY,W32_PAGE_EXECUTE_READ);
    g_current=&r9_foreign_task; CHECK(!ua_pin(p->memory,&foreign,copy,4,false)); g_current=t->task;
    r9_reset(3,copy);
    on_schedule=r9_schedule;
    struct ua_pin mine;
    int e=ua_pin_private(p->memory,&mine,copy+0x10,4);
    on_schedule=0;
    CHECK(p->state==PROC_STOPPING); p->state=PROC_LIVE;
    CHECK(e==-EINTR && r9_writer_sleeps==1 && !r9_writer_pin(false));
    g_current=&r9_foreign_task; ua_unpin(p->memory,&foreign); g_current=t->task;
    CHECK(!ua_read(p->memory,read,copy+0x10,4) && !memcmp(read,section_bytes+0x10,4));
    r9_unmap(t,copy);
    r9_unmap(t,shared);
    r9_close(t,section.result);
    CHECK(w32_accounts.cow_credits==credits);

    /* 4. A shared (not copy-on-write) view of a file, made
     *    PAGE_EXECUTE_READ: B's unmap is inside its flush's file write
     *    (busy set). A's write answers 299 at once for the shared view, not
     *    for the busy one; B's flush writes the page's own bytes and the
     *    view goes. */
    static struct file_description saved_file; static struct px_node saved_node;
    static struct px_namespace saved_space; static struct vfs saved_vfs; static uint8_t saved_data[sizeof(model_data)];
    saved_file=model_file; saved_node=model_node; saved_space=model_space; saved_vfs=model_vfs;
    memcpy(saved_data,model_data,sizeof(model_data));
    const unsigned saved_refs=model_file_refs;
    CHECK(p->fds);
    struct proc_object *saved_fd=p->fds[10].object;
    memset(&model_file,0,sizeof(model_file)); memset(&model_node,0,sizeof(model_node));
    memset(model_data,0,sizeof(model_data));
    model_node.kind=PX_FILE; model_node.space=&model_space; model_space.vfs=&model_vfs;
    model_node.entry.size=sizeof(model_data); model_file.node=&model_node; model_file.flags=O_RDWR;
    model_file.object=(struct proc_object){model_file_retain,model_file_release,false};
    model_file_refs=1; p->fds[10].object=&model_file.object;
    struct ciuki_w32_object_args file={.action=W32_OBJ_CREATE,.type=W32_OBJ_FILE,.source=10,.access=3};
    CHECK(!w32_object_call(t,&file)&&!file.error);
    struct ciuki_w32_section_args fsec={.kind=W32_SEC_FILE,.file=file.result,.bytes=2*PAGE_SIZE,
                                        .protect=W32_PAGE_EXECUTE_READWRITE};
    CHECK(!w32_section_call(t,&fsec)&&!fsec.error);
    CHECK(model_node.file_sections==1 && w32_file_mapped(&model_node) && w32_file_needs_sync(&model_node));
    const uint32_t fview=r9_map(t,fsec.result,2*PAGE_SIZE,W32_FILE_MAP_WRITE,0);
    const uint8_t marker[4]={0x5a,0x17,0xc3,0x99};
    CHECK(!ua_user_write(p->memory,fview+0x10,marker,4));
    struct ciuki_w32_vm q=request(fview,2*PAGE_SIZE,0,W32_PAGE_EXECUTE_READ);
    CHECK(!w32_vm_protect(p->memory,&q));
    r9_reset(4,fview);
    model_io_interleave=r9_flush_io; on_schedule=r9_schedule;
    r9_start_unmap();
    CHECK(r9_in_flush && !r9_done);
    s=r9_write(t,source.address,fview+0x10,4);
    CHECK(s.error==299 && !s.result && !r9_writer_sleeps && !r9_blocked && !r9_writer_pin(false));
    on_schedule=0;
    r9_switch(&r9_main,&r9_unmapper,&r9_task);   /* B: the write ends, the release finds no pin */
    model_io_interleave=0;
    CHECK(r9_done && !r9_unmap_error && !view_at(p->memory,fview) && !p->memory->pins);
    CHECK(!memcmp(model_data+0x10,marker,4));
    r9_close(t,fsec.result);
    CHECK(!model_node.file_sections && !w32_file_mapped(&model_node) && !w32_file_needs_sync(&model_node));
    r9_close(t,file.result);
    CHECK(model_file_refs==1);
    p->fds[10].object=saved_fd;
    model_file=saved_file; model_node=saved_node; model_space=saved_space; model_vfs=saved_vfs;
    memcpy(model_data,saved_data,sizeof(model_data)); model_file_refs=saved_refs;

    /* 5. (review L3) The supervisor write keeps the area's own limits: a
     *    locked (kernel-owned) area, and private memory whose maximum
     *    protection forbids writes, answer 299 and keep their bytes. Every
     *    private execute area has maximum RWX and is unlocked today, so
     *    the extent is given each state here. */
    struct ciuki_w32_vm code=request(0,PAGE_SIZE,W32_MEM_RESERVE|W32_MEM_COMMIT,W32_PAGE_EXECUTE_READ);
    CHECK(!w32_vm_alloc(p->memory,&code)&&code.address);
    struct ua_extent *area=ua_find(p->memory,code.address);
    CHECK(area && (area->maximum&PROT_WRITE) && !area->w32_locked);
    const uint32_t maximum=area->maximum;
    for (unsigned limit=0;limit<2;limit++) {
        if (!limit) area->w32_locked=true; else area->maximum=PROT_READ|PROT_EXEC;
        s=r9_write(t,source.address,code.address+0x10,4);
        area->w32_locked=false; area->maximum=maximum;
        CHECK(s.error==299 && !s.result && !p->memory->pins);
        CHECK(!ua_read(p->memory,read,code.address+0x10,4) && !read[0] && !read[1] && !read[2] && !read[3]);
        CHECK(r8_closed(p->memory,code.address,1,W32_PAGE_EXECUTE_READ));
    }
    s=r9_write(t,source.address,code.address+0x10,4);
    CHECK(!s.error && s.result==4 && !ua_read(p->memory,read,code.address+0x10,4) && !memcmp(read,pattern,4));
    CHECK(r8_closed(p->memory,code.address,1,W32_PAGE_EXECUTE_READ));
    code=request(code.address,0,W32_MEM_RELEASE,0);
    CHECK(!w32_vm_free(p->memory,&code));
    puts("PASS fx-safedisc round 9 supervisor write limits: a locked area and private memory without write in its "
         "maximum protection answer 299 and keep their bytes; the same page written once both are lifted");

    struct ciuki_w32_vm release=request(source.address,0,W32_MEM_RELEASE,0);
    CHECK(!w32_vm_free(p->memory,&release));
    free(pattern); free(read); free(section_bytes);
    p->w32->nt_version=false;
    puts("PASS fx-safedisc round 9 unmap races: a production UnmapViewOfFile against the NT-version "
         "WriteProcessMemory's transaction (admitted at its preemption point, inside its flush's file write) "
         "ends; the writer answers 299 at once for a view being unmapped or shared, waits for another "
         "task's pin holding no pin of the range (an unmap meanwhile ends), and stops waiting for a process stop");
}
static uint64_t fixture_cpu;
uint64_t cpu_path_clock(void) { return fixture_cpu; }
static unsigned window_lines;
static char cpu_text[4096];
static void capture_window(const char *line)
{
    if (!strstr(line,"[win32] cpu-window ")) return;
    CHECK((host_flags & 0x200u) && strlen(line)<240);
    CHECK(strlen(cpu_text)+strlen(line)+1<sizeof(cpu_text));
    strcat(cpu_text,line);
    window_lines++;
}
static void test_cpu_window(struct proc_thread *t, struct trap_frame tf)
{
    struct w32_cpu_window *w=&t->process->w32->cpu;
    CHECK(w->fixed[W32_CPU_SEH].count==5*4096);
    w32_cpu_drain(t->process->w32,0);
    uint64_t saved_ticks=g_ticks, saved_start=t->task->syscall_cpu;
    uint32_t saved_flags=t->task->w32_call_words[3];
    struct proc_thread peer={.process=t->process,.task=t->task,.tid=t->tid+1};
    /* No lease or previous thread activity required. The fixture trap
     * dispatcher just returns, as for a resolved page fault. */
    fixture_cpu=17;
    tf.vector=14;
    proc_trap_dispatch(&tf);
    tf.cs=0x08;
    proc_trap_dispatch(&tf);
    CHECK(w->fixed[W32_CPU_PF].count==1);
    w32_cpu_trap(t,1,16);w32_cpu_trap(&peer,1,15);
    w32_cpu_trap(t,3,14);w32_cpu_trap(t,6,14);w32_cpu_trap(t,13,14);
    CHECK(w->fixed[W32_CPU_DB].count==2 && w->fixed[W32_CPU_DB].cycles==3);
    const uint8_t rd[]={0x66,0x0f,0x21,0xc0},wr[]={0x0f,0x23,0xc0};
    CHECK(w32_debug_move(rd,sizeof(rd))==1 && w32_debug_move(wr,sizeof(wr))==2 &&
          !w32_debug_move(rd,3));
    for (unsigned i=0;i<2;i++) {
        /* MOV DR on a normal page and at its very end. Both still deliver
         * the privileged-instruction fault at the original address. */
        struct trap_frame gp=tf;
        gp.cs=0x1b; gp.vector=13; gp.eip=t->teb+(i ? PAGE_SIZE-sizeof(wr) : 2048);
        CHECK(!ua_write(t->process->memory,gp.eip,i ? wr : rd,i ? sizeof(wr) : sizeof(rd)));
        uint32_t pc=gp.eip;
        struct w32_frame frame;
        dispatch_reads=0;
        CHECK(w32_fault(&gp,0) && t->w32_delivery && gp.eip==t->process->w32_dispatcher);
        CHECK(i ? dispatch_reads>=3 : dispatch_reads==1);
        CHECK(!ua_read(t->process->memory,&frame,gp.user_esp,sizeof(frame)));
        CHECK(frame.exception.code==W32_EXCEPTION_PRIVILEGED && frame.exception.address==pc);
        CHECK(w32_continue(t,&gp,&frame.context) && gp.eip==pc && !t->w32_delivery);
    }
    CHECK(w->fixed[W32_CPU_DR_READ].count==1 && w->fixed[W32_CPU_DR_WRITE].count==1);
    t->task->syscall_cpu=15;t->task->w32_call_words[3]=0x10010;
    w32_cpu_call(t,W32_CONTEXT,W32_CTX_GET);w32_cpu_call(&peer,W32_CONTEXT,W32_CTX_SET);
    w32_cpu_call(t,W32_VM_PROTECT,0);w32_cpu_call(t,W32_VM_QUERY,0);
    w32_cpu_call(t,W32_DIAGNOSTIC,5);w32_cpu_call(&peer,W32_NATIVE_DIAGNOSTIC,CIUKI_SYS_DEVCTL);
    CHECK(w->fixed[W32_CPU_GET_DR].cycles==2 && w->fixed[W32_CPU_SET_DR].count==1);
    for(unsigned i=0;i<32;i++) w32_cpu_call(t,W32_SYSTEM,i);
    CHECK(w->used==32 && w->fixed[W32_CPU_OTHER].count==2);
    void (*saved)(const char *)=on_klog_line;
    on_klog_line=capture_window;
    g_ticks+=1000;
    w32_cpu_poll();
    CHECK(window_lines && strstr(cpu_text,"DB.0.0 count=2 us=3000") && strstr(cpu_text,"PF.0.0 count=1 us=0") &&
          strstr(cpu_text,"VirtualProtect.0.0 count=1 us=2000") && strstr(cpu_text,"VirtualQuery.0.0 count=1 us=2000") &&
          strstr(cpu_text,"Diagnostic.11.5 count=1 us=2000") && strstr(cpu_text,"DeviceControl.") &&
          strstr(cpu_text,"Other.0.0 count=2 us=4000"));
    unsigned first=window_lines;
    w32_cpu_poll(); CHECK(window_lines==first && !w->active);
    w32_cpu_call(t,W32_DIAGNOSTIC,5);
    g_ticks+=1000; w32_cpu_poll();
    CHECK(window_lines==first && !w->active && !w->used);
    /* One tick per ms here. Neither a fixed class nor the call reaches
     * 50 ms alone. The quiet window must also reset the counters. */
    fixture_cpu=50;
    for (unsigned ms=49;ms<=50;ms++) {
        w32_cpu_event(t,W32_CPU_QUERY,30);
        t->task->syscall_cpu=70-ms;
        w32_cpu_call(t,W32_DIAGNOSTIC,5);
        g_ticks+=1000; w32_cpu_poll();
        CHECK(window_lines==first+(ms==50));
    }
    CHECK(strstr(cpu_text,"VirtualQuery.0.0 count=1 us=20000") &&
          strstr(cpu_text,"Diagnostic.11.5 count=1 us=30000"));
    for (unsigned key=W32_CPU_DB; key<=W32_CPU_SEH; key++) {
        first=window_lines;
        for (unsigned n=999;n<=1000;n++) {
            for (unsigned i=0;i<n;i++) w32_cpu_event(t,key,fixture_cpu);
            g_ticks+=1000; w32_cpu_poll();
            CHECK(window_lines==first+(n==1000));
        }
    }
    first=window_lines;
    for (unsigned i=0;i<1000;i++) w32_cpu_event(t,W32_CPU_DR_READ,fixture_cpu);
    g_ticks+=1000; w32_cpu_poll(); CHECK(window_lines==first);
    w32_cpu_trap(t,1,49);
    w32_cpu_drain(t->process->w32,0); /* exit retains even a cheap event */
    CHECK(window_lines==first+1 && strstr(cpu_text,"DB.0.0 count=1 us=1000"));
    on_klog_line=saved;
    t->task->w32_call_words[3]=saved_flags;t->task->syscall_cpu=saved_start;
    fixture_cpu=0;g_ticks=saved_ticks;w->start=(uint32_t)g_ticks;
}
static void test_spawn_exceptions(void)
{
    proc_init();make_pe(pe_data,false);make_pe(loader_data,true);
    struct ciuki_file f={pe_data,sizeof(pe_data),pe_read,0};struct w32_image *im=malloc(sizeof(*im));CHECK(im);
    CHECK(w32_is_pe(&f)&&!w32_pe_validate(&f,im));
    memmove(pe_data+0x81,pe_data+0x80,24+224+40);put32(pe_data+60,0x81);
    CHECK(!w32_pe_validate(&f,im) && im->entry==0x1000 && im->section[0].offset==512);make_pe(pe_data,false);
    put32(pe_data+60,UINT32_MAX);CHECK(w32_is_pe(&f)&&w32_pe_validate(&f,im)==-ENOEXEC);make_pe(pe_data,false);
    put32(pe_data+0x98+96+4*8,0x2300);put32(pe_data+0x98+100+4*8,8);CHECK(!w32_pe_validate(&f,im));make_pe(pe_data,false);
    const struct ciuki_file_ops ops={.open=loader_open};proc_set_file_ops(&ops);
    test_is5_spawn();
    test_dos_spawn();
    { /* fx-autorun: a DLL started as a program is refused in words too. */
        static uint8_t library[0x2400];make_pe(library,true);
        struct ciuki_file dll={library,sizeof(library),pe_read,0};
        struct proc_strings *ds=proc_strings_new();CHECK(ds);CHECK(!proc_strings_add(ds,"/fixture.dll",13,false));
        struct process *dp=0;w32_fault_count=0;
        CHECK(proc_spawn_file(proc_supervisor(),&dll,ds,0,0,0,0,&dp)==-ENOEXEC);
        CHECK(w32_fault_count==1&&w32_fault_queue[w32_fault_head].code==W32_REFUSE_IMAGE);
        w32_fault_count=0;proc_strings_free(ds);
    }
    struct proc_strings *s=proc_strings_new();CHECK(s);CHECK(!proc_strings_add(s,"/fixture.exe",13,false));CHECK(!proc_strings_add(s,"\"quoted  argument\"",19,false));
    struct process *p;loader_missing=true;unsigned baseline=pages_used;
    CHECK(proc_spawn_file(proc_supervisor(),&f,s,0,0,0,0,&p)==-ENOENT&&pages_used==baseline);
    loader_missing=false;CHECK(proc_spawn_file(proc_supervisor(),&f,s,0,0,0,0,&p)>0);proc_strings_free(s);
    struct proc_thread *t=0;for(unsigned i=0;i<CIUKI_THREAD_MAX;i++)if(proc_thread_slot(i)&&proc_thread_slot(i)->process==p){t=proc_thread_slot(i);break;}
    CHECK(t&&p->personality==PROC_WIN32&&t->teb&&t->emergency&&t->stack_base+t->stack_bytes<p->w32_image);
    uint32_t prefix[14];CHECK(!ua_read(p->memory,prefix,t->teb,sizeof(prefix))&&prefix[0]==UINT32_MAX&&prefix[6]==t->teb&&prefix[8]==p->pid&&prefix[9]==t->tid&&prefix[12]==p->w32_peb);
    uint32_t heaps[3];CHECK(!ua_read(p->memory,heaps,p->w32_peb+0x88,sizeof(heaps)));
    CHECK(!heaps[0]&&heaps[1]==892&&heaps[2]==p->w32_peb+0x210);
    uint32_t params;CHECK(!ua_read(p->memory,&params,p->w32_peb+16,4));struct ciuki_w32_parameters par;CHECK(!ua_read(p->memory,&par,params,sizeof(par)));char command[24];CHECK(!ua_read(p->memory,command,par.command_line,19)&&!strcmp(command,"\"quoted  argument\""));
    uint8_t gate[3];CHECK(!ua_read(p->memory,gate,CIUKI_W32_GATE,3)&&gate[0]==0xcd&&gate[1]==0x80&&gate[2]==0xc3);
    p->w32_dispatcher=0x70011000;t->task->win32=true;
    uint8_t fp[512] __attribute__((aligned(16)));t->task->fpu_area=fp;g_cpu_fxsr=true;g_cpu_sse=true;fpu_init();g_current=t->task;t->task->state=T_RUNNING;
    test_advpack_process_flags(t);
    uint32_t original_source=p->w32_source;
    struct ciuki_w32_compat_args fingerprint={.action=1,.settings=t->teb+1024,.bytes=65};
    CHECK(original_source&&!w32_compat_call(t,&fingerprint)&&p->w32_source==original_source&&fingerprint.image_size==0x3000);
    CHECK(!ua_write(p->memory,t->teb+1536,"/fixture.exe",13));
    struct ciuki_w32_loader_args original_open={.action=W32_LDR_OPEN,.path=t->teb+1536};
    CHECK(!w32_loader_call(t,&original_open)&&original_open.address==original_source&&!p->w32_source);
    /* fx-launch: LDR_IMAGE of a DLL not yet in the image-section cache hashes
     * its pinned snapshot once (it hashed it twice: the loader, then the
     * section lookup), and a second process view reuses the section. */
    make_pe(dll_data,true);put32(dll_data+0x98+28,0x10000000);
    CHECK(!ua_write(p->memory,t->teb+1536,"/fixture.dll",13));
    struct ciuki_w32_loader_args dll_open={.action=W32_LDR_OPEN,.path=t->teb+1536};
    CHECK(!w32_loader_call(t,&dll_open)&&dll_open.address&&dll_open.bytes==sizeof(dll_data));
    /* The file may change after OPEN; IMAGE must still use the private snapshot. */
    dll_data[512]=0x90;
    uint64_t hashed=sha256_bytes_hashed;
    struct ciuki_w32_loader_args dll_image={.action=W32_LDR_IMAGE,.source=dll_open.address,.bytes=dll_open.bytes};
    CHECK(!w32_loader_call(t,&dll_image)&&dll_image.address==0x10000000);
    CHECK(sha256_bytes_hashed-hashed==sizeof(dll_data));
    uint8_t mapped[2];CHECK(!ua_read(p->memory,mapped,0x10000000,2)&&mapped[0]=='M'&&mapped[1]=='Z');
    CHECK(!ua_read(p->memory,mapped,0x10001000,1) && mapped[0]==0xc3);
    dll_data[512]=0xc3;
    struct ciuki_w32_loader_args dll_unmap={.action=W32_LDR_UNMAP,.address=0x10000000};
    CHECK(!w32_loader_call(t,&dll_unmap));
    struct ciuki_w32_vm dll_release={.address=dll_open.address,.flags=W32_MEM_RELEASE};
    CHECK(!w32_vm_free(p->memory,&dll_release));
    struct trap_frame tf={.vector=6,.gs=0x23,.fs=0x4b,.es=0x23,.ds=0x23,.cs=0x1b,.user_ss=0x23,.eip=0x401000,.user_esp=t->stack_base+t->stack_bytes-32,.eflags=0x202};
    struct ciuki_w32_context ctx;w32_context_capture(&ctx,&tf);fpu_w32_export(t->task,&ctx);
    struct ciuki_w32_exception exc={.code=W32_EXCEPTION_ILLEGAL,.address=tf.eip};
    /* Same resident instruction, stack and saved state for each round trip.
     * The host clock is evidence only. Check the work and the restored frame. */
    const unsigned vectors[] = {1, 3, 6, 13, 14};
    for (unsigned v=0; v<ARRAY_SIZE(vectors); v++) {
        struct trap_frame trial=tf;
        trial.vector=vectors[v];
        dispatch_checks=dispatch_reads=dispatch_allocs=0;
        const unsigned runs=4096;
        clock_t begin=clock();
        for (unsigned i=0; i<runs; i++) {
            CHECK(w32_fault(&trial,0) && trial.eip==p->w32_dispatcher && t->w32_delivery);
            CHECK(w32_continue(t,&trial,&ctx) && !t->w32_delivery &&
                  trial.eip==tf.eip && trial.user_esp==tf.user_esp);
        }
        clock_t elapsed=clock()-begin;
        CHECK(!dispatch_allocs && dispatch_checks==runs*(trial.vector==13?3:2) &&
              dispatch_reads==(trial.vector==13?runs:0));
        printf("dispatch vector=%u runs=%u checks=%u reads=%u allocs=%u ns=%.1f\n",
               trial.vector,runs,dispatch_checks/runs,dispatch_reads/runs,dispatch_allocs/runs,
               elapsed*1e9/host_clock_scale/runs);
    }
    test_cpu_window(t,tf);
    w32_deliver(t,&tf,&exc,&ctx);CHECK(t->w32_delivery&&!t->in_handler&&tf.eip==p->w32_dispatcher);
    w32_deliver(t,&tf,&exc,&ctx);CHECK(t->w32_delivery->next);
    CHECK(w32_continue(t,&tf,&ctx)&&t->w32_delivery);CHECK(w32_continue(t,&tf,&ctx)&&!t->w32_delivery&&tf.eip==0x401000);
    CHECK(w32_continue(t,&tf,&ctx)&&!t->w32_delivery); /* RtlUnwind outside delivery */
    exc.flags=1;w32_deliver(t,&tf,&exc,&ctx);
    CHECK(w32_continue(t,&tf,&ctx)&&!t->w32_delivery); /* noncontinuable handled by unwind */
    exc.flags=0;
    tf.user_esp=1;w32_deliver(t,&tf,&exc,&ctx);CHECK(t->w32_delivery->emergency&&tf.user_esp>=t->emergency);CHECK(w32_continue(t,&tf,&ctx));
    exc.code=W32_EXCEPTION_STACK;w32_context_restore(&tf,&ctx);
    w32_deliver(t,&tf,&exc,&ctx);CHECK(t->w32_delivery->emergency);CHECK(w32_continue(t,&tf,&ctx));exc.code=W32_EXCEPTION_ILLEGAL;
    uint32_t guard=t->stack_guard;bool retry;CHECK(!w32_guard_fault(t,guard,&retry)&&retry&&t->stack_guard==guard-4096);
    /* fx-exitq3: an exception taken 64 bytes above the guard page: the frame
     * starts inside the guard page, which is committed (the stack grows), not
     * replaced by the emergency stack (Quake III's exit, acc-quake3). */
    w32_context_restore(&tf,&ctx);tf.vector=6;guard=t->stack_guard;tf.user_esp=guard+4096+64;
    w32_deliver(t,&tf,&exc,&ctx);
    CHECK(t->w32_delivery&&!t->w32_delivery->emergency&&tf.user_esp>=guard&&tf.user_esp<guard+4096);
    CHECK(t->stack_guard==guard-4096&&t->stack_limit==guard);
    CHECK(w32_continue(t,&tf,&ctx)&&!t->w32_delivery);
    /* Clearing this guard succeeds, but committing its successor cannot.
     * The new frame fits on the now writable page. Keep emergency space
     * available for a nested stack exception. */
    {
        guard=t->stack_guard;
        tf.user_esp=guard+PAGE_SIZE+64;
        uint32_t sp=(tf.user_esp-sizeof(struct w32_frame))&~15u;
        unsigned waits=commit_waits;
        CHECK(commit_limit<0 && !commit_swap && !commit_growable);
        ua_spare_trim(); /* Spare pages already carry their own commit credit. */
        CHECK(!p->memory->spares);
        commit_limit=commit_total();
        dispatch_checks=0;
        w32_deliver(t,&tf,&exc,&ctx);
        commit_limit=-1;
        CHECK(commit_waits>waits && t->stack_guard==guard);
        CHECK(ua_find(p->memory,guard-PAGE_SIZE)->w32_state==W32_MEM_RESERVE);
        CHECK(t->w32_delivery && !t->w32_delivery->emergency && tf.user_esp==sp);
        CHECK(dispatch_checks==3);
        CHECK(w32_continue(t,&tf,&ctx) && !t->w32_delivery);
        CHECK(!ua_w32_change(p->memory,guard,PAGE_SIZE,W32_VM_PROTECT,
                             W32_PAGE_READWRITE|W32_PAGE_GUARD,0,true));
    }
    /* fx-safedisc round 7: w32_fault on int 2Dh/2Eh, delivered through the
     * dispatcher frame; an NT-version process only. */
    {
        const uint8_t gates[]={0xcd,0x2d,0x90,0x90,0xcd,0x2e,0x90};uint32_t at=t->teb+2048;
        CHECK(!ua_write(p->memory,at,gates,sizeof(gates)));
        struct trap_frame gp;struct w32_frame frame;
        for(unsigned nt=0;nt<2;nt++){
            p->w32->nt_version=nt;
            gp=(struct trap_frame){.vector=13,.err=0x2d<<3|2,.gs=0x23,.fs=0x4b,.es=0x23,.ds=0x23,.cs=0x1b,.user_ss=0x23,
                                    .eip=at,.user_esp=t->stack_base+t->stack_bytes-32,.eflags=0x202,.ecx=0x11,.edx=0x22};
            CHECK(w32_fault(&gp,0)&&t->w32_delivery&&gp.eip==p->w32_dispatcher);
            CHECK(!ua_read(p->memory,&frame,gp.user_esp,sizeof(frame)));
            if(nt)CHECK(frame.exception.code==W32_EXCEPTION_BREAKPOINT&&frame.exception.address==at+2&&frame.exception.count==3&&
                        !frame.exception.information[0]&&frame.exception.information[1]==0x11&&frame.exception.information[2]==0x22&&
                        frame.context.eip==at+2);
            else CHECK(frame.exception.code==W32_STATUS_ACCESS_VIOLATION&&frame.exception.address==at&&frame.context.eip==at);
            CHECK(w32_continue(t,&gp,&frame.context)&&!t->w32_delivery&&gp.eip==frame.context.eip);
        }
        gp=(struct trap_frame){.vector=13,.err=0x2d<<3|2,.gs=0x23,.fs=0x4b,.es=0x23,.ds=0x23,.cs=0x1b,.user_ss=0x23,
                                .eip=at,.user_esp=t->stack_base+t->stack_bytes-32,.eflags=0x202,.eax=1};
        CHECK(w32_fault(&gp,0)&&!t->w32_delivery&&gp.eip==at+3&&gp.eax==1);                   /* BREAKPOINT_PRINT, no debugger */
        gp.err=0x2e<<3|2;gp.eip=at+4;gp.eax=0x9a;
        CHECK(w32_fault(&gp,0)&&!t->w32_delivery&&gp.eip==at+6&&gp.eax==W32_STATUS_INVALID_SYSTEM_SERVICE);
        /* fx-safedisc round 7 (lead): int3 (vector 3, Eip after the byte).
         * ExceptionAddress is the int3 byte in both; Context.Eip is the int3
         * byte in an NT-version process (KiDebugHandler Eip--), after it in a
         * Windows 98 process. */
        for(unsigned nt=0;nt<2;nt++){
            p->w32->nt_version=nt;
            gp=(struct trap_frame){.vector=3,.gs=0x23,.fs=0x4b,.es=0x23,.ds=0x23,.cs=0x1b,.user_ss=0x23,
                                    .eip=at+3,.user_esp=t->stack_base+t->stack_bytes-32,.eflags=0x202,
                                    .eax=0xa1,.ecx=0xc1,.edx=0xd1};
            CHECK(w32_fault(&gp,0)&&t->w32_delivery&&gp.eip==p->w32_dispatcher);
            CHECK(!ua_read(p->memory,&frame,gp.user_esp,sizeof(frame)));
            CHECK(frame.exception.code==W32_EXCEPTION_BREAKPOINT&&frame.exception.address==at+2);
            CHECK(frame.context.eip==(nt?at+2:at+3));
            /* fx-safedisc round 8: NT's {BREAKPOINT_BREAK, ECX, EDX}; none on Windows 98. */
            if(nt)CHECK(frame.exception.count==3&&!frame.exception.information[0]&&
                        frame.exception.information[1]==0xc1&&frame.exception.information[2]==0xd1);
            else CHECK(!frame.exception.count&&!frame.exception.information[0]&&!frame.exception.information[1]);
            CHECK(w32_continue(t,&gp,&frame.context)&&!t->w32_delivery&&gp.eip==frame.context.eip);
        }
        /* R17: CD 01 at CPL3 faults at the instruction, not after it.
         * CPU-saved RF is part of the handler's CONTEXT, not a privilege. */
        const uint8_t int01[]={0xcd,0x01,0x90};
        CHECK(!ua_write(p->memory,at,int01,sizeof(int01)));
        p->w32->nt_version=true;
        for(unsigned fxsr=0;fxsr<2;fxsr++){
            bool saved_fxsr=g_cpu_fxsr;g_cpu_fxsr=fxsr;
            gp=(struct trap_frame){.vector=13,.err=0x0a,.gs=0x23,.fs=0x4b,.es=0x23,.ds=0x23,.cs=0x1b,.user_ss=0x23,
                .eip=at,.user_esp=t->stack_base+t->stack_bytes-32,.eflags=0x10347,
                .eax=0xa1,.ecx=0xc1,.edx=0xd1};
            CHECK(w32_fault(&gp,0)&&t->w32_delivery&&gp.eip==p->w32_dispatcher);
            CHECK(!ua_read(p->memory,&frame,gp.user_esp,sizeof(frame)));
            CHECK(frame.exception.code==0xc0000005&&frame.exception.address==at&&
                !frame.exception.flags&&!frame.exception.chain&&frame.exception.count==2&&
                !frame.exception.information[0]&&frame.exception.information[1]==0xffffffff);
            CHECK(frame.context.eip==at&&frame.context.eflags==0x10347&&
                frame.context.flags==(fxsr?0x1003fu:0x1001fu));
            for(unsigned n=0;n<6;n++)CHECK(!frame.context.debug[n]);
            CHECK(frame.context.eax==0xa1&&frame.context.ecx==0xc1&&frame.context.edx==0xd1);
            frame.context.eip+=2; /* The application's handler owns the skip. */
            CHECK(w32_continue(t,&gp,&frame.context)&&!t->w32_delivery&&gp.eip==at+2&&gp.eflags==0x10347);
            g_cpu_fxsr=saved_fxsr;
        }
        puts("PASS R17 INT01: AV record/address/parameters, fault EIP, RF/TF, valid inactive debug CONTEXT, FNSAVE/FXSAVE and handler-owned continuation");
        p->w32->nt_version=false;
        puts("PASS fx-safedisc round 7 w32_fault: int 2Dh breakpoint frame (address and Eip at the next instruction), "
             "silent BREAKPOINT_PRINT, int 2Eh status; Windows 98 access violation");
        puts("PASS fx-safedisc round 8 int3 parameters: NT-version count 3 {BREAKPOINT_BREAK, ECX, EDX}, Windows 98 none");
    }
    /* fx-safedisc round 7: the kernel half of KERNEL32's NT-version
     * WriteProcessMemory (round 7's core.c, replaced in round 8) and the
     * ReadProcessMemory review. W32_S_WRITE_MEMORY refuses a PAGE_EXECUTE
     * page with 299 and writes nothing; after VirtualProtect to
     * PAGE_EXECUTE_READWRITE the same write succeeds; a PAGE_EXECUTE page
     * reads as NT reads it (IA-32 without NX: execute implies read,
     * memory.c w32_protection). */
    {
        struct ciuki_w32_vm v=request(0,4096,W32_MEM_RESERVE|W32_MEM_COMMIT,W32_PAGE_EXECUTE);
        CHECK(!w32_vm_alloc(p->memory,&v)&&v.address);
        const uint32_t page=v.address,record=t->teb+256,source=t->teb+1024,back=t->teb+1536;
        const uint8_t bytes[4]={0xc3,0x90,0x90,0xcc};uint8_t read[4]={0};
        CHECK(!ua_write(p->memory,source,bytes,sizeof(bytes)));
        struct ciuki_w32_system_args s;
#define R7_MEMORY(op,from,to)                                                                                          \
        s=(struct ciuki_w32_system_args){.header={1,sizeof(s),W32_SYSTEM,0},.action=(op),.handle=W32_CURRENT_PROCESS,  \
                                         .low=(from),.high=(to),.extra=4};                                             \
        CHECK(!ua_write(p->memory,record,&s,sizeof(s)));tf=(struct trap_frame){.eax=96,.ebx=record,.ecx=sizeof(s)};     \
        w32_syscall(&tf);CHECK(!ua_read(p->memory,&s,record,sizeof(s)))
        R7_MEMORY(W32_S_WRITE_MEMORY,source,page+0x10);
        CHECK(s.error==299&&!s.result&&!ua_read(p->memory,read,page+0x10,4)&&!read[0]&&!read[3]);
        v=request(page,4096,0,W32_PAGE_EXECUTE_READWRITE);CHECK(!w32_vm_protect(p->memory,&v)&&v.old_protect==W32_PAGE_EXECUTE);
        R7_MEMORY(W32_S_WRITE_MEMORY,source,page+0x10);
        CHECK(!s.error&&s.result==4);
        v=request(page,4096,0,W32_PAGE_EXECUTE);CHECK(!w32_vm_protect(p->memory,&v)&&v.old_protect==W32_PAGE_EXECUTE_READWRITE);
        R7_MEMORY(W32_S_READ_MEMORY,page+0x10,back);
        CHECK(!s.error&&s.result==4&&!ua_read(p->memory,read,back,4)&&!memcmp(read,bytes,4));
        R7_MEMORY(W32_S_WRITE_MEMORY,source,page+0x10);
        CHECK(s.error==299&&!s.result);
#undef R7_MEMORY
        v=request(page,0,W32_MEM_RELEASE,0);CHECK(!w32_vm_free(p->memory,&v));
        puts("PASS fx-safedisc round 7 process memory: an execute page refuses a write with 299, takes it after "
             "PAGE_EXECUTE_READWRITE, and reads as on NT");
    }
    /* fx-safedisc round 8 (M1): the kernel writes an NT-version process's
     * own PAGE_EXECUTE/PAGE_EXECUTE_READ pages for WriteProcessMemory
     * (system.c nt_exec_span, uaddr.c ua_pin_private): no protection change
     * and no writable PTE at any point; a busy page is waited out on the
     * first and on the last step; Windows 98 keeps 299. */
    {
        const uint32_t record=t->teb+256,source=t->teb+1024,other_source=t->teb+1040;
        const uint8_t bytes[4]={0xc3,0x90,0x90,0xcc},others[4]={0x11,0x22,0x33,0x44},ones[8]={1,1,1,1,1,1,1,1};
        uint8_t read[4]={0},before[4];
        CHECK(!ua_write(p->memory,source,bytes,sizeof(bytes))&&!ua_write(p->memory,other_source,others,sizeof(others)));
        struct ciuki_w32_system_args s;struct ciuki_w32_memory_info q;
#define R8_WRITE(from,to)                                                                                               \
        s=(struct ciuki_w32_system_args){.header={1,sizeof(s),W32_SYSTEM,0},.action=W32_S_WRITE_MEMORY,                 \
                                         .handle=W32_CURRENT_PROCESS,.low=(from),.high=(to),.extra=4};                  \
        CHECK(!ua_write(p->memory,record,&s,sizeof(s)));tf=(struct trap_frame){.eax=96,.ebx=record,.ecx=sizeof(s)};     \
        w32_syscall(&tf);CHECK(!ua_read(p->memory,&s,record,sizeof(s)))
        struct ciuki_w32_vm v=request(0,8192,W32_MEM_RESERVE|W32_MEM_COMMIT,W32_PAGE_EXECUTE);
        CHECK(!w32_vm_alloc(p->memory,&v)&&v.address);
        const uint32_t page=v.address;
        p->w32->nt_version=false;
        R8_WRITE(source,page+0xffe);
        CHECK(s.error==299&&!s.result&&!ua_read(p->memory,read,page+0xffe,4)&&!read[0]&&!read[3]);
        /* Private memory across a page boundary; the object busy (a page-in)
         * on the first step. */
        p->w32->nt_version=true;
        r8_memory=p->memory;r8_base=page;r8_pages=2;r8_protect=W32_PAGE_EXECUTE;r8_waits=0;
        r8_object=ua_find(p->memory,page)->backing;r8_object->busy=true;on_schedule=r8_release;
        R8_WRITE(source,page+0xffe);
        CHECK(r8_waits==1&&!on_schedule&&!s.error&&s.result==4&&!p->memory->pins);
        CHECK(!ua_read(p->memory,read,page+0xffe,4)&&!memcmp(read,bytes,4)&&r8_closed(p->memory,page,2,W32_PAGE_EXECUTE));
        /* A source on the destination pages (a code move). */
        R8_WRITE(page+0xffe,page+0xffc);
        CHECK(!s.error&&s.result==4&&!ua_read(p->memory,read,page+0xffc,4)&&!memcmp(read,bytes,4));
        /* A read-only tail after the execute region: 299, nothing written. */
        v=request(page+4096,4096,0,W32_PAGE_READONLY);CHECK(!w32_vm_protect(p->memory,&v)&&v.old_protect==W32_PAGE_EXECUTE);
        CHECK(!ua_read(p->memory,before,page+0xffe,4));
        R8_WRITE(other_source,page+0xffe);
        CHECK(s.error==299&&!s.result&&!p->memory->pins&&!ua_read(p->memory,read,page+0xffe,4)&&!memcmp(read,before,4));
        CHECK(r8_closed(p->memory,page,1,W32_PAGE_EXECUTE)&&r8_closed(p->memory,page+4096,1,W32_PAGE_READONLY));
        v=request(page,0,W32_MEM_RELEASE,0);CHECK(!w32_vm_free(p->memory,&v));
        /* A FILE_MAP_COPY view made PAGE_EXECUTE_READ: another task's pin of
         * the shared frame on the last page, waited for with no pin of the
         * range held (round 9), then the transaction again; the section
         * keeps its bytes and the two credits are spent. */
        struct ciuki_w32_section_args section={.kind=W32_SEC_PAGEFILE,.bytes=8192,
                                               .protect=W32_PAGE_EXECUTE_READWRITE};
        CHECK(!w32_section_call(t,&section)&&!section.error);
        struct ciuki_w32_view_args shared={.action=W32_VIEW_MAP,.section=section.result,.bytes=8192,.access=W32_FILE_MAP_WRITE},
                                   copy={.action=W32_VIEW_MAP,.section=section.result,.bytes=8192,.access=W32_FILE_MAP_COPY};
        CHECK(!w32_view_call(t,&shared)&&!shared.error&&!w32_view_call(t,&copy)&&!copy.error);
        CHECK(!ua_user_write(p->memory,shared.address+0xffc,ones,8));
        v=request(copy.address,8192,0,W32_PAGE_EXECUTE_READ);CHECK(!w32_vm_protect(p->memory,&v));
        CHECK(!ua_read(p->memory,read,copy.address+0xffe,4)&&!memcmp(read,ones,4));
        struct task other={0};struct ua_pin foreign;
        g_current=&other;CHECK(!ua_pin(p->memory,&foreign,copy.address+4096,4,false));g_current=t->task;
        unsigned credits=w32_accounts.cow_credits;
        r8_base=copy.address;r8_pages=2;r8_protect=W32_PAGE_EXECUTE_READ;r8_waits=0;
        r8_pin=&foreign;on_schedule=r8_release;
        R8_WRITE(source,copy.address+0xffe);
        CHECK(r8_waits==1&&!on_schedule&&!s.error&&s.result==4&&!p->memory->pins&&w32_accounts.cow_credits==credits-2);
        CHECK(!ua_read(p->memory,read,copy.address+0xffe,4)&&!memcmp(read,bytes,4));
        CHECK(r8_closed(p->memory,copy.address,2,W32_PAGE_EXECUTE_READ));
        CHECK(!ua_read(p->memory,read,shared.address+0xffe,4)&&!memcmp(read,ones,4));
        /* A shared (not copy-on-write) view made PAGE_EXECUTE_READ: 299 and
         * nothing written (Windows makes such a page PAGE_WRITECOPY). */
        v=request(shared.address,8192,0,W32_PAGE_EXECUTE_READ);CHECK(!w32_vm_protect(p->memory,&v));
        R8_WRITE(source,shared.address+0xffe);
        CHECK(s.error==299&&!s.result&&!p->memory->pins&&!ua_read(p->memory,read,shared.address+0xffe,4)&&!memcmp(read,ones,4));
        CHECK(r8_closed(p->memory,shared.address,2,W32_PAGE_EXECUTE_READ));
        struct ciuki_w32_view_args unmap={.action=W32_VIEW_UNMAP,.address=copy.address};
        CHECK(!w32_view_call(t,&unmap)&&!unmap.error);
        unmap.address=shared.address;CHECK(!w32_view_call(t,&unmap)&&!unmap.error);
        struct ciuki_w32_object_args close={.action=W32_OBJ_CLOSE,.handle=section.result};
        CHECK(!w32_object_call(t,&close)&&!close.error);
        /* An image page without write permission (.text PAGE_EXECUTE_READ,
         * no credit): the credit is committed for the write; the image
         * section's page is unchanged for the next mapping. */
        make_pe(dll_data,true);put32(dll_data+0x98+28,0x10000000);put32(dll_data+0x98+224+36,0x60000020);
        for(unsigned round=0;round<2;round++){
            CHECK(!ua_write(p->memory,t->teb+1536,"/fixture.dll",13));
            struct ciuki_w32_loader_args open={.action=W32_LDR_OPEN,.path=t->teb+1536};
            CHECK(!w32_loader_call(t,&open)&&open.address);
            struct ciuki_w32_loader_args image={.action=W32_LDR_IMAGE,.source=open.address,.bytes=open.bytes};
            CHECK(!w32_loader_call(t,&image)&&image.address==0x10000000);
            CHECK(!w32_vm_query(p->memory,0x10001000,&q)&&q.protect==W32_PAGE_EXECUTE_READ&&q.type==W32_MEM_IMAGE);
            CHECK(!ua_read(p->memory,read,0x10001000,1)&&read[0]==0xc3);
            struct w32_view *iv=view_at(p->memory,0x10001000);CHECK(iv&&iv->cow&&!iv->credits[1]);
            if(!round){
                credits=w32_accounts.cow_credits;
                R8_WRITE(other_source,0x10001000);
                CHECK(!s.error&&s.result==4&&iv->credits[1]==UINT32_MAX&&w32_accounts.cow_credits==credits&&!p->memory->pins);
                CHECK(!ua_read(p->memory,read,0x10001000,4)&&!memcmp(read,others,4));
                CHECK(r8_closed(p->memory,0x10001000,1,W32_PAGE_EXECUTE_READ));
            }
            struct ciuki_w32_loader_args drop={.action=W32_LDR_UNMAP,.address=0x10000000};
            CHECK(!w32_loader_call(t,&drop));
            struct ciuki_w32_vm release={.address=open.address,.flags=W32_MEM_RELEASE};
            CHECK(!w32_vm_free(p->memory,&release));
        }
        make_pe(dll_data,true);put32(dll_data+0x98+28,0x10000000);
#undef R8_WRITE
        p->w32->nt_version=false;
        puts("PASS fx-safedisc round 8 process memory: NT-version writes to own execute pages in the kernel "
             "(private memory, copy-on-write and image views), busy first and last pages waited out, "
             "no writable PTE or protection change; read-only tail, shared view and Windows 98 keep 299");
        test_safedisc_r9_unmap_races(t);
    }
    struct ciuki_w32_identity id={.header={1,sizeof(id),W32_IDENTITY,0}};uint32_t va=t->teb+256;CHECK(!ua_write(p->memory,va,&id,sizeof(id)));
    tf=(struct trap_frame){.eax=96,.ebx=va,.ecx=sizeof(id)};CHECK(!w32_syscall(&tf));CHECK(!ua_read(p->memory,&id,va,sizeof(id))&&id.build==2222&&!p->memory->pins);
    tf=(struct trap_frame){.eax=CIUKI_SYS_BRK};CHECK(proc_syscall(&tf)==-EPERM);
    /* w32crash: a continuation with a ring-0 selector and stack garbage in
     * the debug fields (RtlCaptureContext names neither) is sanitized, not
     * fatal, as Windows' NtContinue; a native peer is untouched. */
    struct process *peer;struct proc_thread *peer_thread=make_process(proc_supervisor(),&peer);CHECK(peer_thread);
    w32_context_restore(&tf,&ctx);tf.vector=6;w32_deliver(t,&tf,&exc,&ctx);
    ctx.cs=8;ctx.flags=0x1000f;for(unsigned i=0;i<6;i++)ctx.debug[i]=0x7001c00au+i;
    CHECK(w32_continue(t,&tf,&ctx)&&!t->w32_delivery&&tf.cs==SEL_UCODE&&tf.eip==ctx.eip);
    CHECK(p->state==PROC_LIVE&&peer->state==PROC_LIVE);
    fpu_task_release(t->task);g_current=&controller;proc_stop(p,0,0);proc_collect();proc_stop(peer,0,0);proc_collect();proc_set_file_ops(0);free(im);
    CHECK(!g_user_mappings&&!pages_used);
    puts("w32 spawn/delivery: missing-loader rollback, preferred image, TEB/PEB/verbatim parameters, gate, nested continue, emergency stack, stack growth, syscall copying, teardown PASS");
}
struct file_blob { uint8_t *data; uint32_t bytes; };
static int blob_read(void *cookie, uint32_t off, void *dst, uint32_t bytes)
{
    const struct file_blob *b = cookie;
    if (off > b->bytes || bytes > b->bytes - off) return -EIO;
    memcpy(dst, b->data + off, bytes); return 0;
}

#include "kernel_objects_test.inc"
#include "kernel_safedisc_identity_test.inc"
#include "kernel_exit_threads_test.inc"

static struct process *alias_loader_process;
static uint32_t alias_loader_write;
static unsigned alias_loader_waits;
static void change_loader_alias(void)
{
    CHECK(image_section_building && alias_loader_process->memory->pins);
    const uint8_t changed=0x90;
    CHECK(!ua_user_write(alias_loader_process->memory,alias_loader_write+512,&changed,1));
    alias_loader_waits++;
    image_section_building=false;
    on_schedule=0;
}
static void test_loader_shared_alias(void)
{
    struct process *p;
    struct proc_thread *t=object_process(proc_supervisor(),&p);
    g_current=t->task; g_current->state=T_RUNNING;
    make_pe(dll_data,true); put32(dll_data+0x98+28,0x10000000);
    struct ciuki_w32_section_args section={.kind=W32_SEC_PAGEFILE,.bytes=sizeof(dll_data),
                                          .protect=W32_PAGE_READWRITE};
    CHECK(!w32_section_call(t,&section) && !section.error);
    struct ciuki_w32_view_args writer={.action=W32_VIEW_MAP,.section=section.result,
                                      .bytes=sizeof(dll_data),.access=W32_FILE_MAP_WRITE};
    CHECK(!w32_view_call(t,&writer) && !writer.error);
    struct ciuki_w32_view_args reader={.action=W32_VIEW_MAP,.section=section.result,
                                      .bytes=sizeof(dll_data),.access=W32_FILE_MAP_READ};
    CHECK(!w32_view_call(t,&reader) && !reader.error);
    CHECK(!ua_user_write(p->memory,writer.address,dll_data,sizeof(dll_data)));
    uint8_t byte=0;
    CHECK(!ua_user_read(p->memory,&byte,reader.address+512,1) && byte==0xc3);
    alias_loader_process=p; alias_loader_write=writer.address; alias_loader_waits=0;
    image_section_building=true; on_schedule=change_loader_alias;
    uint64_t hashed=sha256_bytes_hashed;
    struct ciuki_w32_loader_args image={.action=W32_LDR_IMAGE,.source=reader.address,
                                       .bytes=sizeof(dll_data)};
    uint32_t status=w32_loader_call(t,&image);
    /* Before the fix this waits, seeds changed bytes B with digest A, and
     * succeeds. The fixed API must refuse before hashing or waiting. */
    if(alias_loader_waits)
        fprintf(stderr,"loader alias mutated during serialization wait: status=%#x\n",status);
    CHECK(status==W32_STATUS_ACCESS_DENIED);
    CHECK(!alias_loader_waits && sha256_bytes_hashed==hashed && !p->memory->pins);
    on_schedule=0; image_section_building=false;
    /* Refusal does not freeze shared memory or leave a cache/view behind. */
    const uint8_t changed=0x90;
    CHECK(!ua_user_write(p->memory,writer.address+512,&changed,1));
    CHECK(!ua_user_read(p->memory,&byte,reader.address+512,1) && byte==changed);
    CHECK(!image.address && !w32_view_contains(p->memory,0x10000000));
    /* A private snapshot remains immutable while a writer changes the shared
     * source during the real serialization wait. Still hash just once. */
    CHECK(!ua_user_write(p->memory,writer.address,dll_data,sizeof(dll_data)));
    struct loader_snapshot source={p->memory,reader.address};
    struct ciuki_file file={&source,sizeof(dll_data),loader_read,0};
    uint32_t snapshot=0;
    CHECK(!w32_loader_snapshot(p,&file,&snapshot));
    image=(struct ciuki_w32_loader_args){.action=W32_LDR_IMAGE,.source=snapshot,.bytes=file.bytes};
    /* Reject a writable later extent even when the first extent is private RO. */
    struct ciuki_w32_vm protect={.address=snapshot+PAGE_SIZE,.bytes=PAGE_SIZE,
                                 .protect=W32_PAGE_READWRITE};
    CHECK(!w32_vm_protect(p->memory,&protect));
    CHECK(w32_loader_call(t,&image)==W32_STATUS_ACCESS_DENIED && !p->memory->pins);
    CHECK(sha256_bytes_hashed==hashed);
    protect.protect=W32_PAGE_READONLY;
    CHECK(!w32_vm_protect(p->memory,&protect));
    image_section_building=true; on_schedule=change_loader_alias;
    CHECK(!w32_loader_call(t,&image) && image.address==0x10000000);
    CHECK(alias_loader_waits==1 && !on_schedule && !image_section_building && !p->memory->pins);
    CHECK(sha256_bytes_hashed-hashed==sizeof(dll_data));
    CHECK(!ua_user_read(p->memory,&byte,reader.address+512,1) && byte==changed);
    CHECK(!ua_user_read(p->memory,&byte,image.address+PAGE_SIZE,1) && byte==0xc3);
    stop_collect(p); alias_loader_process=0;
    CHECK(!pages_used && !g_user_mappings && heap_blocks==1);
    puts("w32 loader: shared alias refusal, later writable extent, immutable snapshot across serialization/hash PASS");
}
/* fx-dllcache: the Win32 image cache (imagecache.c) over a modelled key
 * provider standing in for fdtable.c's file_image_key_as/_open_keyed_as.
 * Files are served by the harness's file ops (loader_open, or the kernel
 * loader bridge's disk files); a path's version is (drive generation,
 * per-path write generation), as the f3-51c version of its location. */
#define sha256_update counted_sha256_update /* count the miss hash too */
#include "../../../src/kernel/proc/win32/imagecache.c"
#undef sha256_update
static bool model_keys, model_pressure;
static unsigned model_key_reads, model_key_watches, model_key_unwatches;
static uint32_t model_drive_generation = 1;
static void (*model_key_during_read)(void);
struct model_key_file { char path[96]; uint64_t generation; bool denied, gone; };
static struct model_key_file model_key_files[8];
bool ledger_pressure(void) { return model_pressure; }
static struct model_key_file *model_key_file(const char *path)
{
    for (unsigned i = 0; i < ARRAY_SIZE(model_key_files); i++)
        if (!strcmp(model_key_files[i].path, path)) return &model_key_files[i];
    return 0;
}
static uint64_t model_key_object(const char *path)
{ uint64_t h = 1469598103934665603ull; for (; *path; path++) h = (h ^ (uint8_t)*path) * 1099511628211ull; return h; }
static void model_key_fill(const char *path, uint32_t size, struct file_image_key *key)
{
    const struct model_key_file *f = model_key_file(path);
    /* fx-hlacc3: a FAT key names its directory location (parent cluster,
     * entry index) and first cluster; derived from the path here. */
    uint64_t object = model_key_object(path);
    *key = (struct file_image_key){ .vfs = &model_vfs, .volume = &model_space, .mount = 1,
        .write_generation = f ? f->generation : 0, .object = object, .kind = FILE_IMAGE_KEY_FAT,
        .drive = 2, .drive_generation = model_drive_generation, .size = size,
        .parent = (uint32_t)object | 2u, .index = (uint32_t)(object >> 32) & 0xffffu, .first = (uint32_t)(object >> 48) | 2u };
}
/* fx-peimage (kernel_paged_test.inc): generated images past the snapshot
 * bound, opened as paged files of a modelled fdtable.c backing. */
struct big_image;
static struct big_image *big_for(const char *path);
static uint32_t big_file_bytes(const struct big_image *b);
static void big_open(struct big_image *b, struct ciuki_file *out);
static bool big_reopen_changed;
int file_image_key_as(struct px_node *cwd, const struct security_subject *subject, const char *path,
                      struct file_image_key *key)
{
    (void)subject;
    *key = (struct file_image_key){0};
    if (!model_keys) return -EOPNOTSUPP;
    const struct model_key_file *f = model_key_file(path);
    if (f && f->gone) return -ENOENT;
    if (f && f->denied) return -EACCES;
    if (big_for(path)) { model_key_fill(path, big_file_bytes(big_for(path)), key); return 0; }
    struct ciuki_file file = {0};
    int err = proc_get_file_ops()->open(cwd, path, &file); /* resolution only: not counted as a read */
    if (err) return err;
    model_key_fill(path, file.bytes, key);
    if (file.close) file.close(file.cookie);
    return 0;
}
int file_image_open_keyed_as(struct px_node *cwd, const struct security_subject *subject, const char *path,
                             struct ciuki_file *out, struct file_image_key *key)
{
    (void)subject;
    *key = (struct file_image_key){0};
    if (!model_keys) return -EOPNOTSUPP;
    if (big_for(path)) {
        const struct model_key_file *f = model_key_file(path);
        if (f && f->gone) return -ENOENT;
        if (f && f->denied) return -EACCES;
        big_open(big_for(path), out);
        model_key_reads++;
        model_key_fill(path, big_file_bytes(big_for(path)), key);
        if (big_reopen_changed) { big_reopen_changed = false; key->write_generation += 1000; }
        return 0;
    }
    int err = proc_get_file_ops()->open(cwd, path, out);
    if (err) return err;
    model_key_reads++;
    model_key_fill(path, out->bytes, key);
    if (model_key_during_read) {
        uint64_t before = key->write_generation;
        model_key_during_read();
        const struct model_key_file *f = model_key_file(path);
        if (f && f->generation != before) key->kind = 0;
    }
    return 0;
}
bool file_image_key_current(const struct file_image_key *key)
{
    if (key->drive_generation != model_drive_generation) return false;
    for (unsigned i = 0; i < ARRAY_SIZE(model_key_files); i++)
        if (model_key_files[i].path[0] && model_key_object(model_key_files[i].path) == key->object)
            return !model_key_files[i].gone && model_key_files[i].generation == key->write_generation;
    return !key->write_generation;
}
int file_image_key_watch(const struct file_image_key *key, uint64_t *serial)
{ *serial = file_image_key_current(key) ? ++model_key_watches : 0; return *serial ? 0 : -EAGAIN; }
void file_image_key_unwatch(const struct file_image_key *key, uint64_t serial)
{ (void)key; if (serial) model_key_unwatches++; }
static unsigned image_cache_valid(void)
{ unsigned n = 0; for (unsigned i = 0; i < W32_IMAGE_CACHE_ENTRIES; i++) n += image_cache[i].valid; return n; }
static struct image_entry *image_cache_entry_for(const char *path)
{
    for (unsigned i = 0; i < W32_IMAGE_CACHE_ENTRIES; i++)
        if (image_cache[i].valid && image_cache[i].key.object == model_key_object(path)) return &image_cache[i];
    return 0;
}
/* A relocatable DLL preferring 0x10000000: .text (a HIGHLOW target at
 * 0x1010 holding 0x10001000) and .reloc (one block, HIGHLOW + ABSOLUTE). */
static void make_reloc_dll(uint8_t *b)
{
    make_pe(b, true);
    uint8_t *o = b + 0x98, *sec = o + 224 + 40;
    put32(o + 28, 0x10000000);
    put16(b + 0x86, 2);
    memcpy(sec, ".reloc", 6);
    put32(sec + 8, 0x1000); put32(sec + 12, 0x2000); put32(sec + 16, 512); put32(sec + 20, 1024);
    put32(sec + 36, 0x42000040);
    put32(o + 96 + 5 * 8, 0x2000); put32(o + 100 + 5 * 8, 12);
    put32(b + 1024, 0x1000); put32(b + 1028, 12); put16(b + 1032, 0x3010); put16(b + 1034, 0);
    put32(b + 512 + 0x10, 0x10001000);
}
static uint32_t cache_headers(struct proc_thread *t, const char *path, struct ciuki_w32_loader_args *a)
{
    CHECK(!ua_write(t->process->memory, t->teb + 1536, path, (uint32_t)strlen(path) + 1));
    *a = (struct ciuki_w32_loader_args){ .action = W32_LDR_HEADERS, .path = t->teb + 1536 };
    return w32_loader_call(t, a);
}
static uint32_t cache_image(struct proc_thread *t, const struct ciuki_w32_loader_args *h, uint32_t flags, uint32_t *address)
{
    struct ciuki_w32_loader_args a = { .action = W32_LDR_IMAGE, .source = h->address, .bytes = h->bytes,
                                       .flags = W32_LDR_CACHED | flags };
    uint32_t status = w32_loader_call(t, &a);
    if (!status) {
        struct w32_view *v = t->process->w32->views;
        while (v && v->base != a.address) v = v->next;
        CHECK(v && v->image);
        const struct section_data *section = v->section->u.section;
        CHECK(!!(a.flags & W32_LDR_RELOCATED) == section->relocated);
    }
    *address = a.address;
    return status;
}
static void headers_release(struct process *p, uint32_t address)
{
    struct ciuki_w32_vm release = { .address = address, .flags = W32_MEM_RELEASE };
    CHECK(!w32_vm_free(p->memory, &release));
}
static uint32_t cache_load(struct proc_thread *t, const char *path, uint32_t flags)
{
    struct ciuki_w32_loader_args h;
    CHECK(!cache_headers(t, path, &h));
    uint32_t address = 0;
    CHECK(!cache_image(t, &h, flags, &address) && address);
    headers_release(t->process, h.address);
    return address;
}
static uint32_t mapped32(struct process *p, uint32_t va) { uint32_t v = 0; CHECK(!ua_read(p->memory, &v, va, 4)); return v; }
/* The frame behind va (uaddr.c's own page-table walk; present after a read). */
static uint32_t mapped_frame(struct process *p, uint32_t va)
{ (void)mapped32(p, va); uint32_t *e = pte(p->memory, va, false); CHECK(e && (*e & 1)); return *e & ~4095u; }
static struct proc_thread *cache_process(struct process **out)
{
    struct proc_thread *t = object_process(proc_supervisor(), out);
    g_current = t->task; t->task->state = T_RUNNING;
    return t;
}
static void model_key_bump(void) { model_key_files[0].generation++; }
static void test_image_cache(void)
{
    memset(model_key_files, 0, sizeof(model_key_files));
    snprintf(model_key_files[0].path, sizeof(model_key_files[0].path), "/fixture.dll");
    model_key_files[0].generation = 1;
    model_keys = true;
    /* The record and its rules. */
    const struct ciuki_w32_header wire = { 1, sizeof(struct ciuki_w32_loader_args), W32_LOADER, 0 };
    struct ciuki_w32_loader_args bad = { .header = wire, .action = W32_LDR_HEADERS, .path = 0x1000 };
    CHECK(!w32_record_validate(&bad, sizeof(bad), true));
    bad.flags = 1; CHECK(w32_record_validate(&bad, sizeof(bad), true) == -EINVAL);
    bad = (struct ciuki_w32_loader_args){ .header = wire, .action = W32_LDR_HEADERS, .path = 0x1000, .source = 4 };
    CHECK(w32_record_validate(&bad, sizeof(bad), true) == -EINVAL);
    bad = (struct ciuki_w32_loader_args){ .header = wire, .action = W32_LDR_IMAGE, .source = 0x1000, .bytes = 512,
                                          .flags = W32_LDR_CACHED | W32_LDR_EXACT };
    CHECK(!w32_record_validate(&bad, sizeof(bad), true));
    bad.flags |= W32_LDR_RELOCATED;
    CHECK(w32_record_validate(&bad, sizeof(bad), true) == -EINVAL);
    /* ntdll through the cache at spawn: the first spawn reads it, later ones do not. */
    unsigned reads = model_key_reads;
    struct process *p, *q, *r, *s;
    struct proc_thread *tp = cache_process(&p);
    CHECK(model_key_reads == reads + 1 && p->w32->ldr_misses == 1);
    reads = model_key_reads;
    uint64_t hashed = sha256_bytes_hashed;
    struct proc_thread *tq = cache_process(&q);
    /* Only the EXE's own seed view is hashed (its spawn snapshot; not this cache). */
    if (model_key_reads != reads || sha256_bytes_hashed - hashed != sizeof(pe_data))
        fprintf(stderr, "ntdll second spawn: reads=%u hashed=%llu hits=%u misses=%u\n", model_key_reads - reads,
                (unsigned long long)(sha256_bytes_hashed - hashed), q->w32->ldr_hits, q->w32->ldr_misses);
    CHECK(model_key_reads == reads && sha256_bytes_hashed - hashed == sizeof(pe_data));
    CHECK(q->w32->ldr_hits == 1 && !q->w32->ldr_misses);
    CHECK(!w32_image_file_views); /* fx-hlacc3: builtin seed views name no file */
    puts("w32 image cache: ntdll seed view from the cache on the second spawn (no read, no hash) PASS");
    /* Miss: one read, one hash, headers only to the process. */
    make_reloc_dll(dll_data);
    g_current = tp->task;
    reads = model_key_reads; hashed = sha256_bytes_hashed;
    unsigned sections = w32_accounts.sections;
    struct ciuki_w32_loader_args h;
    CHECK(!cache_headers(tp, "/fixture.dll", &h));
    CHECK(model_key_reads == reads + 1 && sha256_bytes_hashed - hashed == sizeof(dll_data));
    CHECK(h.bytes == 512 && h.source == sizeof(dll_data) && w32_accounts.sections == sections + 1);
    uint8_t header[512];
    CHECK(!ua_read(p->memory, header, h.address, 512) && !memcmp(header, dll_data, 512));
    CHECK(!ua_range(p->memory, h.address, 512, PROT_WRITE) && ua_range(p->memory, h.address, 512, PROT_READ));
    uint32_t base = 0;
    CHECK(!cache_image(tp, &h, 0, &base) && base == 0x10000000);
    /* fx-hlacc3: the loaded DLL's file is in use while a view maps it
     * (Windows 98: it cannot be deleted, renamed or written meanwhile). */
    struct file_image_key fixture_file, other_file;
    model_key_fill("/fixture.dll", sizeof(dll_data), &fixture_file);
    model_key_fill("/other.dll", sizeof(dll_data), &other_file);
#define IMAGE_MAPPED(k) w32_image_entry_mapped((k).vfs, (k).volume, (k).parent, (k).index, (k).first)
    CHECK(IMAGE_MAPPED(fixture_file) && !IMAGE_MAPPED(other_file) && w32_image_file_views == 1);
    /* fx-hlacc3 round 3: a rename moves the directory entry, not the data
     * (fastfat allows renaming a mapped image): same first cluster, new
     * parent/index is still the mapped file; another first cluster is not. */
    CHECK(fixture_file.first && fixture_file.first != other_file.first);
    CHECK(w32_image_entry_mapped(fixture_file.vfs, fixture_file.volume, fixture_file.parent + 1, fixture_file.index + 3,
                                 fixture_file.first));
    CHECK(!w32_image_entry_mapped(fixture_file.vfs, fixture_file.volume, fixture_file.parent, fixture_file.index,
                                  fixture_file.first + 1));
    CHECK(mapped32(p, 0x10001010) == 0x10001000 && (mapped32(p, 0x10001000) & 255) == 0xc3);
    CHECK(p->w32->ldr_misses == 2 && p->w32->ldr_cached_images == 1);
    /* The held headers are consumed by IMAGE; a second IMAGE is refused. */
    CHECK(cache_image(tp, &h, 0, &base) == W32_STATUS_INVALID_PARAMETER);
    headers_release(p, h.address);
    struct ciuki_w32_loader_args unmap = { .action = W32_LDR_UNMAP, .address = 0x10000000 };
    CHECK(!w32_loader_call(tp, &unmap));
    CHECK(!IMAGE_MAPPED(fixture_file) && !w32_image_file_views); /* fx-hlacc3: FreeLibrary releases the file */
    /* Hit after the last view went: no read, no hash, no new section or page. */
    reads = model_key_reads; hashed = sha256_bytes_hashed;
    unsigned pages = w32_accounts.pages;
    CHECK(cache_load(tp, "/fixture.dll", 0) == 0x10000000);
    CHECK(model_key_reads == reads && sha256_bytes_hashed == hashed && w32_accounts.pages == pages);
    CHECK(w32_accounts.sections == sections + 1 && p->w32->ldr_hits == 1);
    /* Another process shares the frames; its copy-on-write stays private. */
    g_current = tq->task;
    CHECK(cache_load(tq, "/fixture.dll", 0) == 0x10000000 && model_key_reads == reads);
    CHECK(mapped_frame(p, 0x10001000) == mapped_frame(q, 0x10001000));
    CHECK(IMAGE_MAPPED(fixture_file) && w32_image_file_views == 2); /* a hit maps the file too */
    const uint8_t nop = 0x90;
    CHECK(!ua_user_write(q->memory, 0x10001000, &nop, 1));
    CHECK((mapped32(q, 0x10001000) & 255) == 0x90 && (mapped32(p, 0x10001000) & 255) == 0xc3);
    struct image_entry *e = image_cache_entry_for("/fixture.dll");
    uint8_t first = 0;
    CHECK(e && !w32_image_section_read(e->pristine, 0x1000, &first, 1) && first == 0xc3);
    puts("w32 image cache: miss reads+hashes once, hit maps without read/hash/seed, shared frames, private COW PASS");
    /* Relocation once per base: r and s find 0x10000000 reserved. */
    struct proc_thread *tr = cache_process(&r);
    struct ciuki_w32_vm hold = request(0x10000000, 0x10000, W32_MEM_RESERVE, W32_PAGE_READWRITE);
    CHECK(!w32_vm_alloc(r->memory, &hold));
    reads = model_key_reads; hashed = sha256_bytes_hashed;
    uint32_t relocations = image_cache_stats.relocations;
    uint32_t moved = cache_load(tr, "/fixture.dll", 0);
    CHECK(moved != 0x10000000 && model_key_reads == reads && sha256_bytes_hashed == hashed);
    CHECK(mapped32(r, moved + 0x1010) == moved + 0x1000 && mapped32(r, moved + 0x98 + 28) == 0x10000000);
    CHECK(image_cache_stats.relocations == relocations + 1 && r->w32->ldr_relocated == 1);
    struct ciuki_w32_loader_args exact;
    CHECK(!cache_headers(tr, "/fixture.dll", &exact));
    CHECK(cache_image(tr, &exact, W32_LDR_EXACT, &base) && !base);
    headers_release(r, exact.address);
    struct proc_thread *ts = cache_process(&s);
    hold = request(0x10000000, 0x10000, W32_MEM_RESERVE, W32_PAGE_READWRITE);
    CHECK(!w32_vm_alloc(s->memory, &hold));
    CHECK(cache_load(ts, "/fixture.dll", 0) == moved && image_cache_stats.relocations == relocations + 1);
    CHECK(mapped32(s, moved + 0x98 + 28) == 0x10000000);
    CHECK(mapped32(s, moved + 0x1010) == 0x10001000 + (moved - 0x10000000) && !s->w32->ldr_relocated);
    CHECK(mapped_frame(r, moved + 0x1000) == mapped_frame(s, moved + 0x1000));
    /* The unrelocated section is never found by the digest lookup's relocated twin. */
    CHECK(e->variant[0].section && ((struct section_data *)e->variant[0].section->u.section)->relocated);
    puts("w32 image cache: relocated once per base, variant reused by the next process, preferred ImageBase preserved, EXACT refused PASS");
    /* Held headers are released with the process. */
    g_current = ts->task;
    CHECK(!cache_headers(ts, "/fixture.dll", &h) && e->refs == 1);
    stop_collect(s);
    CHECK(!e->refs);
    /* Invalidation: a write makes a new version (old one never served). */
    g_current = tp->task;
    unsigned invalidations = image_cache_stats.invalidations;
    model_key_files[0].generation++;
    dll_data[512] = 0x91;
    reads = model_key_reads;
    CHECK(!cache_headers(tp, "/fixture.dll", &h));
    CHECK(model_key_reads == reads + 1 && image_cache_stats.invalidations == invalidations + 1);
    CHECK(!cache_image(tp, &h, 0, &base) && base != 0x10000000); /* p still maps the old version there */
    CHECK((mapped32(p, base + 0x1000) & 255) == 0x91 && (mapped32(p, 0x10001000) & 255) == 0xc3);
    headers_release(p, h.address);
    unmap.address = base; CHECK(!w32_loader_call(tp, &unmap));
    dll_data[512] = 0xc3;
    /* A rejected relocation block still maps for SDK validation. Merely
     * landing away from the preference must not signal completed fixups. */
    model_key_files[0].generation++;
    put16(dll_data + 1032, 0x7010);
    base = cache_load(tp, "/fixture.dll", 0);
    CHECK(base != 0x10000000 && mapped32(p, base + 0x1010) == 0x10001000);
    CHECK(mapped32(p, base + 0x98 + 28) == 0x10000000);
    unmap.address = base; CHECK(!w32_loader_call(tp, &unmap));
    put16(dll_data + 1032, 0x3010);
    model_key_files[0].generation++;
    /* Removal, denial: resolved and authorized every time, the cache is no grant. */
    model_key_files[0].gone = true;
    CHECK(cache_headers(tp, "/fixture.dll", &h) == W32_STATUS_OBJECT_NAME_NOT_FOUND);
    model_key_files[0].gone = false; model_key_files[0].denied = true;
    CHECK(cache_headers(tp, "/fixture.dll", &h) == W32_STATUS_ACCESS_DENIED);
    model_key_files[0].denied = false;
    /* A change while the miss reads: not cacheable (OPEN serves it), nothing kept. */
    model_key_files[0].generation++;
    unsigned valid = image_cache_valid();
    model_key_during_read = model_key_bump;
    CHECK(cache_headers(tp, "/fixture.dll", &h) == W32_STATUS_NOT_IMPLEMENTED);
    model_key_during_read = 0;
    CHECK(image_cache_valid() <= valid);
    puts("w32 image cache: write invalidates, removal/denial refused despite the cache, change during the read not cached PASS");
    /* Pressure: only what no process maps goes, least recently used first. */
    stop_collect(r); stop_collect(q);
    g_current = tp->task;
    base = cache_load(tp, "/fixture.dll", 0);
    unmap.address = base; CHECK(!w32_loader_call(tp, &unmap));
    CHECK(image_cache_entry_for("/fixture.dll") && entry_idle(image_cache_entry_for("/fixture.dll")));
    model_pressure = false;
    CHECK(!w32_image_cache_trim() && image_cache_entry_for("/fixture.dll"));
    unsigned before = w32_accounts.pages;
    model_pressure = true;
    uint32_t trimmed = w32_image_cache_trim();
    model_pressure = false;
    CHECK(trimmed && w32_accounts.pages == before - trimmed);
    /* p still maps ntdll: that entry stays. */
    CHECK(!image_cache_entry_for("/fixture.dll") && image_cache_entry_for("/System/Win32/ntdll.dll"));
    /* Budget: idle pages above it are evicted at the next lookup. */
    base = cache_load(tp, "/fixture.dll", 0);
    unmap.address = base; CHECK(!w32_loader_call(tp, &unmap));
    CHECK(image_cache_entry_for("/fixture.dll"));
    uint32_t evictions = image_cache_stats.evictions;
    image_cache_budget_override = 1;
    tq = cache_process(&q); /* ntdll: a hit, then the budget */
    image_cache_budget_override = 0;
    CHECK(!image_cache_entry_for("/fixture.dll") && image_cache_stats.evictions == evictions + 1);
    CHECK(image_cache_entry_for("/System/Win32/ntdll.dll"));
    /* Dismount (or media change): every entry stale, idle ones dropped. */
    stop_collect(q); stop_collect(p);
    CHECK(!IMAGE_MAPPED(fixture_file) && !w32_image_file_views); /* fx-hlacc3: process exit releases the files */
#undef IMAGE_MAPPED
    puts("w32 image cache: a mapped EXE/DLL names its file in use until FreeLibrary or exit; builtin seeds name none PASS");
    model_drive_generation++;
    uint32_t unwatched = model_key_unwatches;
    w32_image_cache_trim();
    CHECK(!image_cache_valid() && model_key_unwatches > unwatched);
    puts("w32 image cache: pressure trims idle entries only, budget evicts at fill, dismount invalidates PASS");
    model_keys = false;
    w32_image_cache_flush();
    CHECK(!image_cache_valid());
}
/* fx-dllcache2: the program's EXE from the image cache. The spawn's open
 * reads and hashes it at most once (a hit: not at all), the seed view comes
 * from the cached section, the shim fingerprint is the entry's digest and
 * equals the snapshot path's, and ntdll's HEADERS of the image path binds
 * exactly the retained entry. */
static struct proc_thread *exe_spawn(const struct ciuki_file *f, struct process **out)
{
    struct proc_strings *s = proc_strings_new();
    CHECK(s && !proc_strings_add(s, "/fixture.exe", 13, false));
    CHECK(proc_spawn_file(proc_supervisor(), f, s, 0, 0, 0, 0, out) > 0);
    proc_strings_free(s);
    struct proc_thread *t = 0;
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++)
        if (proc_thread_slot(i) && proc_thread_slot(i)->process == *out) t = proc_thread_slot(i);
    CHECK(t);
    g_current = t->task; t->task->state = T_RUNNING;
    return t;
}
static void exe_identity(struct proc_thread *t, char hex[65], struct ciuki_w32_compat_args *a)
{
    *a = (struct ciuki_w32_compat_args){ .action = 1, .settings = t->teb + 1024, .bytes = 65 };
    CHECK(!w32_compat_call(t, a));
    CHECK(!ua_read(t->process->memory, hex, t->teb + 1024, 65) && !hex[64]);
}
/* fx-peimage round 2: W32_COMPAT action 3 into a fresh page of t's process. */
static void exe_attributes(struct proc_thread *t, struct ciuki_w32_compat_attributes *out)
{
    struct ciuki_w32_vm buffer = request(0, PAGE_SIZE, W32_MEM_RESERVE | W32_MEM_COMMIT, W32_PAGE_READWRITE);
    CHECK(!w32_vm_alloc(t->process->memory, &buffer));
    struct ciuki_w32_compat_args a = { .action = W32_COMPAT_ATTRIBUTES, .settings = buffer.address, .bytes = sizeof(*out) };
    struct task *current = g_current;
    g_current = t->task; /* copy_to_user writes the current process */
    CHECK(!w32_compat_call(t, &a));
    g_current = current;
    CHECK(!ua_read(t->process->memory, out, buffer.address, sizeof(*out)));
    CHECK(a.timestamp == out->link_date && a.image_size == out->image_size && a.file_size == out->file_size);
    CHECK(!w32_vm_free(t->process->memory, &(struct ciuki_w32_vm){ .address = buffer.address, .flags = W32_MEM_RELEASE }));
}
static void test_exe_cache(void)
{
    memset(model_key_files, 0, sizeof(model_key_files));
    snprintf(model_key_files[0].path, sizeof(model_key_files[0].path), "/fixture.exe");
    model_key_files[0].generation = 1;
    model_keys = true;
    make_pe(pe_data, false); make_pe(loader_data, true);
    loader_missing = false;
    static const struct ciuki_file_ops ops = { .open = loader_open };
    proc_set_file_ops(&ops);
    struct process *parent = proc_supervisor();
    /* The snapshot path's identity, for comparison (and ntdll warm). */
    struct ciuki_file plain = { pe_data, sizeof(pe_data), pe_read, 0 };
    struct process *a, *b, *c, *d;
    struct proc_thread *ta = exe_spawn(&plain, &a);
    char expected[65], hex[65];
    struct ciuki_w32_compat_args snapshot_id, cached_id;
    exe_identity(ta, expected, &snapshot_id);
    CHECK(a->w32_source && !a->w32->ldr_source);
    /* fx-hlnew round 2: the kernel refuses an fpu-cw shim value without bit 6
     * (0 would start every thread with all x87 exceptions unmasked), as
     * ntdll's parser does; a valid value becomes the threads' initial word. */
    static uint8_t shim_area[512] __attribute__((aligned(16)));
    uint8_t *fixture_area = ta->task->fpu_area; bool fixture_win32 = ta->task->win32;
    ta->task->fpu_area = shim_area; ta->task->win32 = true;
    /* fx-safedisc round 5: the same configuration carries secdrv@1, which
     * sets w32_process.secdrv (files.c secdrv_file) only when it is accepted. */
    /* fx-safedisc round 7: and version@1(xp), which sets w32_process.nt_version. */
    struct ciuki_w32_compat fpu_shim = {.mask = W32_SHIM_BIT(W32_SH_FPU_CW) | W32_SHIM_BIT(W32_SH_SECDRV) | W32_SHIM_BIT(W32_SH_VERSION),
                                        .fpu_cw = 0, .version = 5};
    struct ciuki_w32_compat_args fpu_set = {.action = 2, .settings = ta->teb + 4096, .bytes = sizeof(struct ciuki_w32_compat)};
    CHECK(!a->w32->secdrv && !a->w32->nt_version);
    CHECK(!ua_write(a->memory, ta->teb + 4096, &fpu_shim, sizeof(fpu_shim)));
    CHECK(w32_compat_call(ta, &fpu_set) == W32_STATUS_INVALID_PARAMETER && w32_initial_cw(a) == 0x027f && !a->w32->secdrv);
    fpu_shim.fpu_cw = 0x033f;
    CHECK(!ua_write(a->memory, ta->teb + 4096, &fpu_shim, sizeof(fpu_shim)));
    CHECK(w32_compat_call(ta, &fpu_set) == W32_STATUS_INVALID_PARAMETER && w32_initial_cw(a) == 0x027f && !a->w32->secdrv &&
          !a->w32->nt_version);
    fpu_shim.fpu_cw = 0x037f;
    /* fx-safedisc round 8: inherited layers are a subset of the set's layer
     * shims (W32_SHIM_LAYERS); the start record names them. */
    const uint32_t bad_inherited[] = {W32_SHIM_BIT(W32_SH_FPU_CW), W32_SHIM_BIT(W32_SH_HEAP_ZERO), W32_SHIM_LAYERS | 1u << 31};
    for (unsigned i = 0; i < sizeof(bad_inherited) / sizeof(bad_inherited[0]); i++) {
        fpu_shim.inherited = bad_inherited[i];
        CHECK(!ua_write(a->memory, ta->teb + 4096, &fpu_shim, sizeof(fpu_shim)));
        CHECK(w32_compat_call(ta, &fpu_set) == W32_STATUS_INVALID_PARAMETER && !a->w32->secdrv && !a->w32->nt_version);
    }
    fpu_shim.inherited = W32_SHIM_LAYERS;
    CHECK(!ua_write(a->memory, ta->teb + 4096, &fpu_shim, sizeof(fpu_shim)));
    {   /* fx-safedisc round 9 (review L2): a settings record of another size
         * (928 bytes: an NTDLL built before round 8's `inherited`) is refused
         * by the kernel call itself and by the dispatcher's record check;
         * nothing is configured, so the same (valid) record of the right
         * size is accepted after. */
        const uint32_t sizes[] = {928, sizeof(struct ciuki_w32_compat) + 4, 0};
        for (unsigned i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
            struct ciuki_w32_compat_args stale = fpu_set;
            stale.bytes = sizes[i];
            CHECK(w32_compat_call(ta, &stale) == W32_STATUS_INVALID_PARAMETER && !a->w32->secdrv && !a->w32->nt_version);
            stale.header = (struct ciuki_w32_header){1, sizeof(stale), W32_COMPAT, 0};
            CHECK(w32_record_validate(&stale, sizeof(stale), true) == -EINVAL);
        }
        CHECK(!diag_state(a)->configured);
        puts("PASS fx-safedisc round 9 compat record size: 928, 936 and 0 bytes refused by w32_compat_call and the "
             "record check, nothing configured");
    }
    /* fx-safedisc round 10: the PEB's OS version fields (0xa4..0xb0) hold
     * this system's own 4.10.2222 (platform 1) until an accepted version
     * layer replaces them; every refused configuration above left them. */
    uint32_t peb_version[4];
    CHECK(a->w32_peb && !ua_read(a->memory, peb_version, a->w32_peb + 0xa4, sizeof(peb_version)) &&
          peb_version[0] == 4 && peb_version[1] == 10 && peb_version[2] == 2222 && peb_version[3] == 1);
    klog_format = true; klog_text[0] = 0;
    CHECK(!w32_compat_call(ta, &fpu_set) && w32_initial_cw(a) == 0x037f && a->w32->secdrv && a->w32->nt_version);
    klog_format = false;
    CHECK(!ua_read(a->memory, peb_version, a->w32_peb + 0xa4, sizeof(peb_version)) &&
          peb_version[0] == 5 && peb_version[1] == 1 && peb_version[2] == 2600 && peb_version[3] == 2);
    CHECK(!strncmp(klog_text, "[win32] start pid=", 18) &&
          strstr(klog_text, " shims=version@1(xp),fpu-cw@1(895),secdrv@1 inherited=version@1(xp),secdrv@1 tick_ms="));
    puts("PASS fx-safedisc round 8 start record: inherited layers named (inherited=version@1(xp),secdrv@1), "
         "a non-layer or unset inherited shim refused");
    CHECK(w32_compat_call(ta, &fpu_set) == W32_STATUS_ACCESS_DENIED && a->w32->secdrv);   /* configured once */
    /* The configuring thread itself gets it at once (the FLOAT-only import
     * used to load its unchanged extended image instead). */
    CHECK(ta->task->fpu_valid && shim_area[0] == 0x7f && shim_area[1] == 0x03);
    fpu_task_release(ta->task); ta->task->fpu_area = fixture_area; ta->task->win32 = fixture_win32;
    /* Miss: one read, one hash; the file reads only the headers. */
    unsigned reads = model_key_reads;
    uint64_t hashed = sha256_bytes_hashed;
    struct ciuki_file f;
    CHECK(!w32_image_cache_exec_open(parent->cwd, parent->subject, "/fixture.exe", &f));
    CHECK(w32_image_cache_file(&f) && f.bytes == sizeof(pe_data));
    CHECK(model_key_reads == reads + 1 && sha256_bytes_hashed - hashed == sizeof(pe_data));
    uint8_t probe[64];
    CHECK(!f.read(f.cookie, 0, probe, 64) && !memcmp(probe, pe_data, 64));
    CHECK(f.read(f.cookie, 512, probe, 1) == -ENOEXEC);
    struct image_entry *e = image_cache_entry_for("/fixture.exe");
    CHECK(e && e->refs == 1);
    /* Spawn: the seed view from the cache, nothing hashed, no copy of the file. */
    hashed = sha256_bytes_hashed; reads = model_key_reads;
    struct proc_thread *tb = exe_spawn(&f, &b);
    f.close(f.cookie);
    CHECK(sha256_bytes_hashed == hashed && model_key_reads == reads);
    CHECK(!b->w32_source && !b->w32_source_bytes && b->w32->ldr_source == e && e->refs == 1);
    CHECK(b->w32->ldr_misses == 1 && b->w32->ldr_hits == 1 /* ntdll */ && b->w32->ldr_miss_kib == (sizeof(pe_data) + 1023) / 1024);
    CHECK((mapped32(b, 0x401000) & 255) == 0xc3);
    /* Shim identity: no hash, the same as the snapshot path's. */
    hashed = sha256_bytes_hashed;
    exe_identity(tb, hex, &cached_id);
    CHECK(sha256_bytes_hashed == hashed && !strcmp(hex, expected));
    CHECK(cached_id.timestamp == snapshot_id.timestamp && cached_id.image_size == snapshot_id.image_size &&
          cached_id.file_size == snapshot_id.file_size && cached_id.image_size == 0x3000);
    {   /* fx-peimage round 2: action 3 over the snapshot (file layout) and the cached entry (image layout). */
        static struct ciuki_w32_compat_attributes x, y;
        exe_attributes(ta, &x);
        exe_attributes(tb, &y);
        CHECK(!memcmp(&x, &y, sizeof(x)) && x.link_date == snapshot_id.timestamp && x.image_size == 0x3000 &&
              x.file_size == sizeof(pe_data) && !x.flags && !x.version_bytes && sha256_bytes_hashed == hashed);
    }
    {   /* fx-safedisc round 5: a configuration without secdrv@1 leaves w32_process.secdrv clear.
         * fx-safedisc round 7: version@1(me) is not an NT version answer. */
        struct ciuki_w32_compat none = {.mask = W32_SHIM_BIT(W32_SH_VERSION), .version = 2};
        struct ciuki_w32_compat_args set = {.action = 2, .settings = tb->teb + 4096, .bytes = sizeof(struct ciuki_w32_compat)};
        CHECK(!ua_write(b->memory, tb->teb + 4096, &none, sizeof(none)));
        CHECK(!w32_compat_call(tb, &set) && !b->w32->secdrv && a->w32->secdrv && !b->w32->nt_version && a->w32->nt_version);
        uint32_t peb_me[4];
        CHECK(!ua_read(b->memory, peb_me, b->w32_peb + 0xa4, sizeof(peb_me)) &&
              peb_me[0] == 4 && peb_me[1] == 90 && peb_me[2] == 3000 && peb_me[3] == 1);
        puts("PASS fx-safedisc round 10 PEB version: 4.10.2222 platform 1 until configured, refused configurations leave it, "
             "version@1(xp) writes 5.1.2600 platform 2 and version@1(me) 4.90.3000 platform 1 at PEB+0xa4");
        puts("PASS fx-safedisc round 5 secdrv flag: W32_DIAG_CONFIGURE sets w32_process.secdrv only for an accepted configuration holding secdrv@1, once");
        puts("PASS fx-safedisc round 7 nt_version flag: set by an accepted version@1(xp), not by version@1(me) or a refused configuration");
    }
    {   /* fx-safedisc round 6: "[win32] protect" records. Process a is the
         * SafeDisc process (secdrv@1), b an ordinary configured process. */
        char want[256];
        struct ciuki_w32_diagnostic d={.header={1,sizeof(d),W32_DIAGNOSTIC,0},.kind=1};
        klog_format=true;klog_text[0]=0;
        strcpy((char *)d.payload,"protect check=IsDebuggerPresent:result-0 module=kernel32.dll");
        CHECK(!w32_record_validate(&d,sizeof(d),true));
        w32_diagnostic_record(ta,&d);
        snprintf(want,sizeof(want),"[win32] protect pid=%u tid=%u site=IsDebuggerPresent detail=result-0",a->pid,ta->tid);
        CHECK(d.status==CIUKI_W32_DIAG_PROTECT_TRACED && protect_line(klog_text,want));
        /* Ordinary process: UNTRACED and nothing logged; before its shim set is
         * configured, no definite answer (0: ask again). */
        klog_text[0]=0;d.status=0;w32_diagnostic_record(tb,&d);
        CHECK(d.status==CIUKI_W32_DIAG_PROTECT_UNTRACED && !klog_text[0]);
        b->w32->diagnostics->configured=false;
        d.status=7;w32_diagnostic_record(tb,&d);CHECK(!d.status && !klog_text[0]);
        b->w32->diagnostics->configured=true;
        /* A process the SafeDisc process created is traced. */
        b->w32->protect_trace=true;
        w32_diagnostic_record(tb,&d);CHECK(d.status==CIUKI_W32_DIAG_PROTECT_TRACED && strstr(klog_text,"site=IsDebuggerPresent"));
        b->w32->protect_trace=false;
        /* No detail: "-"; malformed payloads are dropped, the answer stays. */
        strcpy((char *)d.payload,"protect check=OutputDebugString module=kernel32.dll");
        w32_diagnostic_record(ta,&d);
        snprintf(want,sizeof(want),"[win32] protect pid=%u tid=%u site=OutputDebugString detail=-",a->pid,ta->tid);
        CHECK(protect_line(klog_text,want));
        /* fx-safedisc round 7: NTDLL's "query" (sdk/win32/ntdll/prologue.c)
         * is answered and never logged or counted; the prologue share
         * measured at a DLL's load is one record (process b, traced here so
         * that a's budget below is unchanged). */
        memset(d.payload,0,sizeof(d.payload));strcpy((char *)d.payload,"protect check=query module=ntdll.dll");
        CHECK(!w32_record_validate(&d,sizeof(d),true));
        klog_text[0]=0;d.status=0;w32_diagnostic_record(ta,&d);
        CHECK(d.status==CIUKI_W32_DIAG_PROTECT_TRACED && !klog_text[0]);
        klog_text[0]=0;d.status=0;w32_diagnostic_record(tb,&d);
        CHECK(d.status==CIUKI_W32_DIAG_PROTECT_UNTRACED && !klog_text[0]);
        b->w32->protect_trace=true;
        const char *share="prologue-share:dll-kernel32.dll:exports-65536:analysed-65536:call-65536:beforestop-65536:undecoded-65536:percent-100";
        memset(d.payload,0,sizeof(d.payload));snprintf((char *)d.payload,sizeof(d.payload),"protect check=%s module=ntdll.dll",share);
        CHECK(!w32_record_validate(&d,sizeof(d),true));
        klog_text[0]=0;d.status=0;w32_diagnostic_record(tb,&d);
        snprintf(want,sizeof(want),"[win32] protect pid=%u tid=%u site=prologue-share detail=%s",b->pid,tb->tid,share+15);
        CHECK(d.status==CIUKI_W32_DIAG_PROTECT_TRACED && protect_line(klog_text,want));
        b->w32->protect_trace=false;
        puts("PASS fx-safedisc round 7 protect records: NTDLL's query answered, not logged; the longest prologue-share record logged whole");
        const char *bad[]={"protect check=:x module=kernel32.dll","protect check=a b module=kernel32.dll",
                           "protect check=a\"b module=kernel32.dll","protect check=a:b"};
        for(unsigned i=0;i<ARRAY_SIZE(bad);i++){
            memset(d.payload,0,sizeof(d.payload));strcpy((char *)d.payload,bad[i]);
            klog_text[0]=0;d.status=0;w32_diagnostic_record(ta,&d);
            CHECK(d.status==CIUKI_W32_DIAG_PROTECT_TRACED && !klog_text[0]);
        }
        /* Exceptions: debug-related CPU exceptions and raised codes; #GP of a
         * software interrupt names it; C++ throws and #MF do not (page faults: round 10 below). */
        w32_protect_fault(ta,3,0,0x80000003u,0x401000);
        snprintf(want,sizeof(want),"[win32] protect pid=%u tid=%u site=exception detail=vector-3:error-0:code-80000003:eip-00401000",a->pid,ta->tid);
        CHECK(protect_line(klog_text,want));
        w32_protect_fault(ta,13,0x2d<<3|2,0xC0000005u,0x401002);
        CHECK(strstr(klog_text,"site=exception detail=vector-13:int-2d:code-c0000005:eip-00401002"));
        w32_protect_fault(ta,13,0,0xC0000096u,0x401003);
        CHECK(strstr(klog_text,"detail=vector-13:error-0:code-c0000096:eip-00401003"));
        w32_protect_fault(ta,UINT32_MAX,0,0x40010006u,0x7c800000);
        CHECK(strstr(klog_text,"detail=raise:code-40010006:eip-7c800000"));
        /* fx-safedisc round 10: a delivered page fault is recorded with its
         * error code and the faulting address (task->fault_cr2), on its own
         * budget (category access); a raised access violation too. */
        uint32_t cr2_fixture=ta->task->fault_cr2;
        ta->task->fault_cr2=0x00a1b2c4;
        w32_protect_fault(ta,14,6,0xC0000005u,0x401000);
        CHECK(strstr(klog_text,"site=exception detail=vector-14:error-6:code-c0000005:eip-00401000:address-00a1b2c4"));
        w32_protect_fault(ta,14,7,0x80000001u,0x401004);
        CHECK(strstr(klog_text,"detail=vector-14:error-7:code-80000001:eip-00401004:address-00a1b2c4"));
        w32_protect_fault(ta,UINT32_MAX,0,0xC0000005u,0x401008);
        CHECK(strstr(klog_text,"detail=raise:code-c0000005:eip-00401008"));
        klog_text[0]=0;
        w32_protect_fault(tb,14,4,0xC0000005u,0x401000);
        CHECK(!klog_text[0]);
        unsigned access_lines=klog_lines;
        for(unsigned i=0;i<100;i++)w32_protect_fault(ta,14,4,0xC0000005u,0x401000);
        access_lines=klog_lines-access_lines;
        snprintf(want,sizeof(want),"[win32] protect pid=%u category=access suppressed",a->pid);
        CHECK(!strcmp(klog_text,want) && a->w32->diagnostics->protect_access==65 && access_lines==64-3+1);
        ta->task->fault_cr2=cr2_fixture;
        puts("PASS fx-safedisc round 10 page-fault records: delivered #PF with error code, exception code and address "
             "(traced only), raised 0xC0000005, own budget of 64 then one suppressed line");
        klog_text[0]=0;
        w32_protect_fault(ta,16,0,0xC0000090u,0x401000);
        w32_protect_fault(ta,UINT32_MAX,0,0xE06D7363u,0x401000);
        w32_protect_fault(tb,3,0,0x80000003u,0x401000);
        CHECK(!klog_text[0]);
        /* CreateProcess of a traced process (DEBUG_PROCESS is refused: 87). */
        w32_protect_spawn(ta,1,87,0);
        CHECK(strstr(klog_text,"site=CreateProcess detail=flags-00000001:error-87:child-0"));
        klog_text[0]=0;w32_protect_spawn(tb,0,0,9);CHECK(!klog_text[0]);
        /* Budgets: 256 API and 128 exception records per process, then one
         * suppressed line each and silence; the answer stays TRACED. */
        strcpy((char *)d.payload,"protect check=CloseHandle:handle-baadf00d:error-6 module=kernel32.dll");
        unsigned lines=klog_lines;
        for(unsigned i=0;i<300;i++){d.status=0;w32_diagnostic_record(ta,&d);CHECK(d.status==CIUKI_W32_DIAG_PROTECT_TRACED);}
        CHECK(a->w32->diagnostics->protect==257);
        snprintf(want,sizeof(want),"[win32] protect pid=%u category=api suppressed",a->pid);
        CHECK(!strcmp(klog_text,want));
        unsigned api_lines=klog_lines-lines;lines=klog_lines;
        for(unsigned i=0;i<200;i++)w32_protect_fault(ta,1,0,0x80000004u,0x401000);
        snprintf(want,sizeof(want),"[win32] protect pid=%u category=exception suppressed",a->pid);
        CHECK(!strcmp(klog_text,want) && a->w32->diagnostics->protect_faults==129);
        unsigned fault_lines=klog_lines-lines;
        CHECK(api_lines==256-3+1 && fault_lines==128-4+1);   /* 3 API and 4 debug exception records were logged above */
        klog_format=false;
        printf("PASS fx-safedisc round 6 protection records: kernel answer TRACED/UNTRACED/0, the SafeDisc process and its children only, "
               "exceptions (vectors 1/3/13 int-2d privileged, debug raises; not #MF/C++), CreateProcess, budgets 256+128 api_lines=%u fault_lines=%u\n",
               api_lines,fault_lines);
    }
    /* ntdll's HEADERS of the image path binds the retained entry, once. */
    struct ciuki_w32_loader_args h;
    CHECK(!cache_headers(tb, "/fixture.exe", &h) && h.bytes == 512 && h.source == sizeof(pe_data));
    CHECK(!b->w32->ldr_source && e->refs == 1 && model_key_reads == reads);
    uint32_t base = 0;
    unsigned views = 0;
    for (struct w32_view *v = b->w32->views; v; v = v->next) views++;
    CHECK(!cache_image(tb, &h, 0, &base) && base == 0x400000 && sha256_bytes_hashed == hashed);
    unsigned after = 0;
    for (struct w32_view *v = b->w32->views; v; v = v->next) after++;
    CHECK(after == views && !e->refs);
    headers_release(b, h.address);
    /* Consumed: the fingerprint now fails as after the snapshot's OPEN, and a
     * later HEADERS of the name is an ordinary (hit) lookup. */
    struct ciuki_w32_compat_args gone = { .action = 1, .settings = tb->teb + 1024, .bytes = 65 };
    CHECK(w32_compat_call(tb, &gone) == W32_STATUS_INVALID_IMAGE_FORMAT);
    unsigned hits = b->w32->ldr_hits;
    CHECK(!cache_headers(tb, "/fixture.exe", &h) && b->w32->ldr_hits == hits + 1 && model_key_reads == reads);
    headers_release(b, h.address);
    CHECK(cache_image(tb, &h, 0, &base) == 0 && base == 0x400000);
    puts("fx-dllcache2 EXE: miss reads+hashes once, spawn maps the cached seed without hash/copy, fingerprint = snapshot path's, HEADERS binds the retained entry once PASS");
    /* A retained snapshot (not cacheable at spawn) still binds through OPEN. */
    g_current = ta->task;
    CHECK(cache_headers(ta, "/fixture.exe", &h) == W32_STATUS_NOT_IMPLEMENTED && a->w32_source);
    /* Hit: no read, no hash at the open or the spawn. */
    reads = model_key_reads; hashed = sha256_bytes_hashed;
    CHECK(!w32_image_cache_exec_open(parent->cwd, parent->subject, "/fixture.exe", &f) && w32_image_cache_file(&f));
    struct proc_thread *tc = exe_spawn(&f, &c);
    f.close(f.cookie);
    CHECK(model_key_reads == reads && sha256_bytes_hashed == hashed && c->w32->ldr_hits == 2 && !c->w32->ldr_misses);
    CHECK(mapped_frame(b, 0x401000) == mapped_frame(c, 0x401000));
    {   /* fx-hlacc3: the running EXE's file is in use (the IS5 deleter waits on it). */
        struct file_image_key exe; model_key_fill("/fixture.exe", sizeof(pe_data), &exe);
        bool mapped_by_c = false;
        for (struct w32_view *v = c->w32->views; v; v = v->next)
            if (v->image && v->base == 0x400000 && v->file.parent == exe.parent && v->file.index == exe.index &&
                v->file.first == exe.first && v->file.volume == exe.volume) mapped_by_c = true;
        CHECK(mapped_by_c && w32_image_entry_mapped(exe.vfs, exe.volume, exe.parent, exe.index, exe.first));
    }
    /* Win32 CreateProcess (process.c, w32_loader_exec_open) takes the same
     * cached EXE: no read, no hash, the child retains the entry. */
    struct ciuki_w32_vm scratch = request(0, 4096, W32_MEM_RESERVE | W32_MEM_COMMIT, W32_PAGE_READWRITE);
    CHECK(!w32_vm_alloc(c->memory, &scratch));
    const char cp_command[] = "\"C:\\fixture.exe\"", cp_env[] = "A=B\0\0";
    CHECK(!ua_write(c->memory, scratch.address, "C:\\fixture.exe", 15));
    CHECK(!ua_write(c->memory, scratch.address + 256, cp_command, sizeof(cp_command)));
    CHECK(!ua_write(c->memory, scratch.address + 512, cp_env, sizeof(cp_env)));
    struct ciuki_w32_spawn_args cp = { .image = scratch.address, .command = scratch.address + 256,
        .environment = scratch.address + 512, .environment_bytes = sizeof(cp_env) };
    CHECK(!w32_process_call(tc, &cp) && !cp.error && cp.pid);
    struct process *cp_child = proc_find(cp.pid);
    CHECK(cp_child && cp_child->w32 && cp_child->w32->ldr_source == image_cache_entry_for("/fixture.exe"));
    CHECK(model_key_reads == reads && sha256_bytes_hashed == hashed && !cp_child->w32_source);
    stop_collect(cp_child);
    g_current = tc->task;
    /* OPEN of the image path with the entry retained: the same version binds... */
    CHECK(!ua_write(c->memory, tc->teb + 1536, "/fixture.exe", 13));
    struct ciuki_w32_loader_args open = { .action = W32_LDR_OPEN, .path = tc->teb + 1536 };
    CHECK(!w32_loader_call(tc, &open) && open.bytes == sizeof(pe_data) && !c->w32->ldr_source);
    uint8_t first[2];
    CHECK(!ua_read(c->memory, first, open.address, 2) && first[0] == 'M');
    /* ...a changed one does not (not the bytes that selected the shims). */
    CHECK(!w32_image_cache_exec_open(parent->cwd, parent->subject, "/fixture.exe", &f));
    struct proc_thread *td = exe_spawn(&f, &d);
    f.close(f.cookie);
    model_key_files[0].generation++;
    CHECK(!ua_write(d->memory, td->teb + 1536, "/fixture.exe", 13));
    open = (struct ciuki_w32_loader_args){ .action = W32_LDR_OPEN, .path = td->teb + 1536 };
    CHECK(w32_loader_call(td, &open) == W32_STATUS_UNSUCCESSFUL && !d->w32->ldr_source);
    puts("fx-dllcache2 EXE: hit opens/spawns (native and CreateProcess) without read or hash, the spawned EXE's file in use (fx-hlacc3), retained snapshot still binds via OPEN, OPEN binds only the retained version PASS");
    /* Denied or missing: refused exactly as the snapshot open. */
    model_key_files[0].denied = true;
    CHECK(w32_image_cache_exec_open(parent->cwd, parent->subject, "/fixture.exe", &f) == -EACCES);
    model_key_files[0].denied = false; model_key_files[0].gone = true;
    CHECK(w32_image_cache_exec_open(parent->cwd, parent->subject, "/fixture.exe", &f) == -ENOENT);
    model_key_files[0].gone = false;
    /* Not a PE (a native ELF): the snapshot as before, nothing cached. */
    unsigned valid = image_cache_valid();
    CHECK(!w32_image_cache_exec_open(parent->cwd, parent->subject, "/Programs/ciuknote", &f));
    CHECK(!w32_image_cache_file(&f) && f.read == fixture_read && image_cache_valid() == valid);
    if (f.close) f.close(f.cookie);
    /* Not cacheable here (no versions): -ENOSYS, callers open the snapshot. */
    model_keys = false;
    CHECK(w32_image_cache_exec_open(parent->cwd, parent->subject, "/fixture.exe", &f) == -ENOSYS);
    /* An unbound retained entry goes with its process. */
    model_keys = true; model_key_files[0].generation++;
    CHECK(!w32_image_cache_exec_open(parent->cwd, parent->subject, "/fixture.exe", &f));
    e = ((struct cached_file *)f.cookie)->entry;
    struct process *x;
    exe_spawn(&f, &x);
    f.close(f.cookie);
    CHECK(x->w32->ldr_source == e && e->refs == 1);
    stop_collect(x);
    CHECK(!e->refs);
    stop_collect(d); stop_collect(c); stop_collect(b); stop_collect(a);
    puts("fx-dllcache2 EXE: denial/removal as the snapshot open, ELF and unversioned files keep the snapshot, unbound entry released at exit PASS");
    model_keys = false;
    w32_image_cache_flush();
    CHECK(!image_cache_valid());
}
/* fx-vcachefix: an installer waits for its child (WaitForSingleObject on the
 * process handle), then deletes the child's EXE and its folder at once
 * (acc-installer-cab-sfx and acc-installer-iexpress, B6 image 2bcc4822:
 * DeleteFile error 5, RemoveDirectory error 170). Windows signals the process
 * object only after every handle is closed and the views are unmapped
 * (Microsoft ExitProcess remarks, steps 6-8; ReactOS PspExitThread:
 * ObKillProcess, MmCleanProcessAddressSpace, then KeSetProcess; Wine
 * process_killed: close_process_handles, free_mapped_views, then wake_up).
 * The watch is the waiter: from every wake and every scheduling point after
 * the signal, the EXE and its DLLs are mapped by nobody, the folders are
 * nobody's current directory, the handles are closed and the address space
 * is gone. Before the fix the signal came from w32_process_cleanup, ahead of
 * the views, handles, current directories and address space. */
static struct {
    struct w32_object *identity, *held;
    struct process *child;
    struct file_image_key files[2];
    unsigned file_count, cwd_releases, cwd_expected, observed;
    const uint32_t *backing_active; /* kernel_paged_test.inc: the paged EXE's holds */
} exit_watch;
static void exit_watch_cwd_release(void *cwd) { CHECK(cwd); exit_watch.cwd_releases++; }
static void exit_watch_check(void)
{
    struct w32_object *o = exit_watch.identity;
    if (!o || !o->signalled) return;
    for (unsigned i = 0; i < exit_watch.file_count; i++) {
        const struct file_image_key *k = &exit_watch.files[i];
        if (w32_image_entry_mapped(k->vfs, k->volume, k->parent, k->index, k->first)) {
            fprintf(stderr, "fx-vcachefix: process signalled while image file %u is still mapped\n", i);
            CHECK(false);
        }
    }
    if (exit_watch.backing_active && *exit_watch.backing_active) {
        fprintf(stderr, "fx-vcachefix: process signalled while its paged image holds its file (%u)\n",
                *exit_watch.backing_active);
        CHECK(false);
    }
    if (exit_watch.cwd_releases != exit_watch.cwd_expected) {
        fprintf(stderr, "fx-vcachefix: process signalled with %u of %u current directories held\n",
                exit_watch.cwd_expected - exit_watch.cwd_releases, exit_watch.cwd_expected);
        CHECK(false);
    }
    if (exit_watch.held && exit_watch.held->refs != 1) {
        fprintf(stderr, "fx-vcachefix: process signalled before its handles were closed\n");
        CHECK(false);
    }
    if (exit_watch.child) {
        const struct process *p = exit_watch.child;
        if (p->w32 || p->fds || p->cwd || p->memory) {
            fprintf(stderr, "fx-vcachefix: process signalled before its teardown (w32=%d fds=%d cwd=%d memory=%d)\n",
                    !!p->w32, !!p->fds, !!p->cwd, !!p->memory);
            CHECK(false);
        }
        exit_watch.child = 0; /* the record is reaped after this pass */
    }
    CHECK(o->exit_code == 37); /* stop_collect's code, set with the signal */
    exit_watch.observed++;
}
/* The wait-queue model of fx-w32wake passes the queue and the wake kind;
 * the exit watch checks the same state at every wake. */
static void exit_watch_wake(struct kwait *q, bool conditional) { (void)q; (void)conditional; exit_watch_check(); }
/* Watch child end (stop_collect) as its waiter does; cwd_expected counts
 * the current directories the child holds through exit_watch_cwd_release. */
static void exit_watch_collect(struct process *child, unsigned cwd_expected)
{
    struct w32_object *identity = child->w32->identity;
    w32_retain(identity); /* the waiter's handle */
    CHECK(!identity->signalled && identity->exit_code == 259);
    exit_watch.identity = identity; exit_watch.child = child;
    exit_watch.cwd_releases = 0; exit_watch.cwd_expected = cwd_expected; exit_watch.observed = 0;
    void (*preempt)(void) = on_preempt_point, (*scheduled)(void) = on_schedule;
    on_kwait_wake = exit_watch_wake; on_preempt_point = exit_watch_check; on_schedule = exit_watch_check;
    stop_collect(child);
    on_kwait_wake = 0; on_preempt_point = preempt; on_schedule = scheduled;
    CHECK(identity->signalled && identity->exit_code == 37 && exit_watch.observed && !exit_watch.child);
    CHECK(exit_watch.cwd_releases == cwd_expected);
    exit_watch.identity = 0;
    w32_release(identity);
}
/* The child's own current directories (the folder an installer passes as
 * lpCurrentDirectory) and one handle only its table holds. */
static void exit_watch_hold(struct process *child)
{
    static int folder, drive_folder;
    if (child->cwd && child->cwd_release) child->cwd_release(child->cwd);
    child->cwd = &folder; child->cwd_retain = 0; child->cwd_release = exit_watch_cwd_release;
    child->w32->drive_cwd[2] = (struct px_node *)&drive_folder;
    struct w32_object *held = w32_object_new(W32_OBJ_EVENT);
    uint32_t handle = 0;
    CHECK(held && !w32_handle_install(child, held, ~0u, false, &handle) && handle && held->refs == 2);
    exit_watch.held = held;
}
static void exit_watch_release_held(void)
{
    CHECK(exit_watch.held && exit_watch.held->refs == 1);
    w32_release(exit_watch.held);
    exit_watch.held = 0;
}
static void test_exit_release(void)
{
    memset(model_key_files, 0, sizeof(model_key_files));
    snprintf(model_key_files[0].path, sizeof(model_key_files[0].path), "/fixture.exe");
    snprintf(model_key_files[1].path, sizeof(model_key_files[1].path), "/fixture.dll");
    model_key_files[0].generation = model_key_files[1].generation = 1;
    model_keys = true;
    make_pe(pe_data, false); make_reloc_dll(dll_data);
    static const struct ciuki_file_ops ops = { .open = loader_open };
    proc_set_file_ops(&ops);
    struct process *parent = proc_supervisor();
    unsigned objects = w32_accounts.objects, handles = w32_accounts.handles;
    /* A Win32 child from the cached EXE that loads a DLL from its folder. */
    struct ciuki_file f;
    CHECK(!w32_image_cache_exec_open(parent->cwd, parent->subject, "/fixture.exe", &f));
    struct process *child;
    struct proc_thread *t = exe_spawn(&f, &child);
    f.close(f.cookie);
    (void)cache_load(t, "/fixture.dll", 0);
    model_key_fill("/fixture.exe", sizeof(pe_data), &exit_watch.files[0]);
    model_key_fill("/fixture.dll", sizeof(dll_data), &exit_watch.files[1]);
    exit_watch.file_count = 2;
    for (unsigned i = 0; i < 2; i++) {
        const struct file_image_key *k = &exit_watch.files[i];
        CHECK(w32_image_entry_mapped(k->vfs, k->volume, k->parent, k->index, k->first));
    }
    exit_watch_hold(child);
    exit_watch_collect(child, 2);
    exit_watch_release_held();
    puts("PASS fx-vcachefix EXE and DLL: the process object is signalled (exit code set) only after its EXE and DLL "
         "views, handles, current directories and address space are released");
    /* An MS-DOS program: the waited process is the DOS agent, whose current
     * directory is the program's folder (the DOS session's own files close
     * at CIUKI_DOSVM_CLOSE, before the desktop reports the DOS Box's end). */
    exit_watch.file_count = 0;
    static uint8_t mz[0x400];
    memset(mz, 0, sizeof(mz)); put16(mz, 0x5a4d);
    struct ciuki_file dos = { mz, sizeof(mz), pe_read, 0 };
    struct proc_strings *s = proc_strings_new();
    CHECK(s && !proc_strings_add(s, "/GAME.EXE", 10, false) && !proc_strings_add(s, "A=B", 4, true));
    struct process *agent = 0;
    CHECK(proc_spawn_file(parent, &dos, s, 0, 0, 0, 0, &agent) > 0 && agent->personality == PROC_WIN32 && agent->w32);
    proc_strings_free(s);
    exit_watch_hold(agent);
    exit_watch_collect(agent, 2);
    exit_watch_release_held();
    puts("PASS fx-vcachefix DOS program: the DOS agent's process object is signalled only after its current "
         "directories and handles are released");
    model_keys = false;
    w32_image_cache_flush();
    CHECK(!image_cache_valid());
    if (w32_accounts.objects != objects || w32_accounts.handles != handles)
        fprintf(stderr, "fx-vcachefix accounts: objects %u -> %u, handles %u -> %u\n", objects, w32_accounts.objects,
                handles, w32_accounts.handles);
    CHECK(w32_accounts.objects == objects && w32_accounts.handles == handles);
}
#include "kernel_paged_test.inc"
#include "kernel_commitwait_test.inc"
/* fx-safedisc round 6: the time-zone service's offset for counter.c's
 * KUSER_SHARED_DATA.TimeZoneBias (seconds east of UTC; UTC+1 here). */
static int32_t zone_offset_seconds=3600;
int32_t timezone_offset_at(int64_t utc){(void)utc;return zone_offset_seconds;}
#include "../../../src/kernel/proc/win32/counter.c"
static uint64_t shared_cycles(void) { return __builtin_ia32_rdtsc(); }
static unsigned shared_extents(const struct uaddr *u)
{ unsigned n=0; for(const struct ua_extent *e=u->head;e;e=e->next)n++; return n; }
/* What the tick did before t23-render for one live Win32 process
 * (counter.c w32_shared_update at 50a843517): one ua_range, one ua_read
 * and three ua_write calls on CIUKI_W32_SHARED. */
static void shared_old_update(struct process *p)
{
    struct ciuki_w32_shared data;
    CHECK(ua_range(p->memory,CIUKI_W32_SHARED+CIUKI_W32_SHARED_PRIVATE,sizeof(data),PROT_READ));
    CHECK(!ua_read(p->memory,&data,CIUKI_W32_SHARED+CIUKI_W32_SHARED_PRIVATE,sizeof(data)));
    CHECK(!ua_write(p->memory,CIUKI_W32_SHARED+CIUKI_W32_SHARED_PRIVATE,&data.sequence,4));
    CHECK(!ua_write(p->memory,CIUKI_W32_SHARED+CIUKI_W32_SHARED_PRIVATE+4,(uint8_t *)&data+4,sizeof(data)-4));
    CHECK(!ua_write(p->memory,CIUKI_W32_SHARED+CIUKI_W32_SHARED_PRIVATE,&data.sequence,4));
}
/* t23-render, trial c42f556e: with the Quake III installer running, one
 * shared tick took 1.0-1.08 ms on device-work ([work] budget exceeded
 * site=shared_tick_work) and device-work held 274-342 permille. Every Win32
 * process maps the same frame (w32_shared_map); the tick now publishes it
 * once, through the direct map, without walking any process's extents. */
static void test_shared_tick(void)
{
    struct process *a,*b;
    struct proc_thread *ta=object_process(proc_supervisor(),&a),*tb=object_process(proc_supervisor(),&b);
    CHECK(ta && tb && w32_shared_frame);
    g_current=ta->task; ta->task->state=T_RUNNING;
    /* An installer-sized address space beside two small ones. */
    for(unsigned i=0;i<1500;i++){
        struct ciuki_w32_vm r=request(0x20000000u+i*0x20000u,0x10000,W32_MEM_RESERVE,W32_PAGE_READWRITE);
        CHECK(!w32_vm_alloc(a->memory,&r));
    }
    unsigned extents=shared_extents(a->memory),small=shared_extents(b->memory);
    CHECK(extents>1500);
    unsigned before=walk_work; uint64_t t0=shared_cycles();
    shared_old_update(a); shared_old_update(b);
    uint64_t old_cycles=shared_cycles()-t0; unsigned old_steps=walk_work-before;
    /* fx-uafind (AVL extents): the old per-process update no longer walks
     * the 1500 extents linearly (indexed lookups count no walk steps); the
     * assertion that matters is below: the tick itself touches no extent. */
    CHECK(old_steps<5*1500);
    g_ticks+=5;
    before=walk_work; t0=shared_cycles();
    w32_shared_tick();
    uint64_t new_cycles=shared_cycles()-t0;
    CHECK(walk_work==before && !a->memory->pins && !b->memory->pins);
    struct ciuki_w32_shared seen_a,seen_b;
    const uint32_t private_block=CIUKI_W32_SHARED+CIUKI_W32_SHARED_PRIVATE;
    CHECK(!ua_read(a->memory,&seen_a,private_block,sizeof(seen_a)));
    CHECK(!ua_read(b->memory,&seen_b,private_block,sizeof(seen_b)));
    uint64_t interrupt=((uint64_t)seen_a.interrupt_hi<<32)|seen_a.interrupt_lo;
    uint64_t system=((uint64_t)seen_a.system_hi<<32)|seen_a.system_lo;
    struct ciuki_timespec wall; CHECK(!file_clock_now(CLOCK_REALTIME,0,&wall));
    CHECK(!memcmp(&seen_a,&seen_b,sizeof(seen_a)) && !(seen_a.sequence&1));
    CHECK(seen_a.tick==(uint32_t)g_ticks && interrupt==g_ticks*10000);
    /* fx-safedisc round 5: Windows XP's KUSER_SHARED_DATA.TickCount at
     * 0x7FFE0320, the same tick, both high parts equal (KSYSTEM_TIME). */
    /* fx-safedisc round 6: GetTickCount's millisecond count (kernel32
     * time.c: ticks * W32_PIT_DIVISOR * 1000 / W32_PIT_HZ). */
    uint64_t ms=g_ticks*W32_PIT_DIVISOR*1000u/W32_PIT_HZ;
    CHECK(w32_shared_ms(g_ticks)==ms);
    struct ciuki_w32_ksystem_time kt;
    CHECK(!ua_read(b->memory,&kt,CIUKI_W32_SHARED+CIUKI_W32_SHARED_TICK_COUNT,sizeof(kt)));
    CHECK(kt.low==(uint32_t)ms && kt.high1==(int32_t)(ms>>32) && kt.high2==kt.high1);
    uint64_t saved_ticks=g_ticks; g_ticks=0x123456789ull;
    w32_shared_tick();
    uint64_t big=w32_shared_ms(g_ticks);
    CHECK(big>0xFFFFFFFFull && big==0x123456789ull*W32_PIT_DIVISOR*1000u/W32_PIT_HZ);
    CHECK(!ua_read(a->memory,&kt,CIUKI_W32_SHARED+CIUKI_W32_SHARED_TICK_COUNT,sizeof(kt)));
    CHECK(kt.low==(uint32_t)big && kt.high1==(int32_t)(big>>32) && kt.high2==kt.high1);
    g_ticks=saved_ticks;
    w32_shared_tick();
    CHECK(!ua_read(a->memory,&seen_a,private_block,sizeof(seen_a)));
    puts("PASS fx-safedisc round 5 KUSER_SHARED_DATA.TickCount: 0x7FFE0320 carries the shared tick (low, high1 = high2), above 2^32 too, in every Win32 process");
    /* fx-safedisc round 6: Windows XP's KUSER_SHARED_DATA at offsets
     * 0-0x337 of the same page, identical in every process. */
    struct ciuki_w32_kuser ka,kb;
    CHECK(!ua_read(a->memory,&ka,CIUKI_W32_SHARED,sizeof(ka)));
    CHECK(!ua_read(b->memory,&kb,CIUKI_W32_SHARED,sizeof(kb)));
    CHECK(ka.system_call==0x70001000 && ka.system_call_return==0x70001010);
    CHECK(kb.system_call==ka.system_call && kb.system_call_return==ka.system_call_return);
    CHECK(!memcmp(&ka,&kb,sizeof(ka)));
    ms=w32_shared_ms(g_ticks);
    CHECK(ka.tick_count_low==(uint32_t)ms && ka.tick_count_multiplier==0x01000000u);
    CHECK((uint32_t)(((uint64_t)ka.tick_count_low*ka.tick_count_multiplier)>>24)==(uint32_t)ms);
    CHECK(ka.tick_count.low==(uint32_t)ms && ka.tick_count.high1==ka.tick_count.high2);
    uint64_t itime=((uint64_t)(uint32_t)ka.interrupt_time.high1<<32)|ka.interrupt_time.low;
    CHECK(itime==ms*10000u && ka.interrupt_time.high1==ka.interrupt_time.high2);
    uint64_t stime=((uint64_t)(uint32_t)ka.system_time.high1<<32)|ka.system_time.low;
    CHECK(stime==(((uint64_t)seen_a.system_hi<<32)|seen_a.system_lo) && ka.system_time.high1==ka.system_time.high2);
    /* The fixed fields (w32_shared_init at the first mapping). */
    static const char root[]="C:\\WINDOWS";
    for(unsigned i=0;i<sizeof(root);i++)CHECK(ka.nt_system_root[i]==(uint16_t)(uint8_t)root[i]);
    CHECK(ka.nt_product_type==1 && ka.product_type_is_valid==1);
    CHECK(ka.nt_major_version==5 && ka.nt_minor_version==1 && ka.suite_mask==0);
    CHECK(ka.kd_debugger_enabled==0 && ka.safe_boot_mode==0 && ka.alternative_architecture==0);
    CHECK(ka.reserved1==0x7FFEFFFFu && ka.reserved3==0x80000000u);
    {uint32_t ca=1,cb,cc=0,cd;__asm__ volatile("cpuid":"+a"(ca),"=b"(cb),"+c"(cc),"=d"(cd));(void)cb;
     CHECK(ka.processor_features[2]==!!(cd&(1u<<8)) && ka.processor_features[3]==!!(cd&(1u<<23)) &&
           ka.processor_features[6]==!!(cd&(1u<<25)) && ka.processor_features[8]==!!(cd&(1u<<4)));
     for(unsigned i=0;i<64;i++)if(i!=2&&i!=3&&i!=6&&i!=8)CHECK(!ka.processor_features[i]);}
    /* The system call gate keeps its three bytes, in NtSystemRoot's tail. */
    uint8_t gate[3];CHECK(!ua_read(a->memory,gate,CIUKI_W32_GATE,3));
    CHECK(gate[0]==0xcd && gate[1]==0x80 && gate[2]==0xc3);
    /* TimeZoneBias: UTC minus local time, 100 ns, refreshed outside the PIT
     * (w32_shared_tick, proc/process.c, already ran it above). */
    CHECK(!ua_read(b->memory,&kb,CIUKI_W32_SHARED,sizeof(kb)));
    int64_t bias=(int64_t)(((uint64_t)(uint32_t)kb.time_zone_bias.high1<<32)|kb.time_zone_bias.low);
    CHECK(bias==-36000000000LL && kb.time_zone_bias.high1==kb.time_zone_bias.high2);
    zone_offset_seconds=-5*3600; w32_shared_zone(); zone_offset_seconds=3600;
    CHECK(!ua_read(a->memory,&ka,CIUKI_W32_SHARED,sizeof(ka)));
    bias=(int64_t)(((uint64_t)(uint32_t)ka.time_zone_bias.high1<<32)|ka.time_zone_bias.low);
    CHECK(bias==180000000000LL);
    /* User mode cannot write the page. */
    CHECK(!ua_range(a->memory,CIUKI_W32_SHARED,4,PROT_WRITE));
    puts("PASS fx-safedisc round 6 KUSER_SHARED_DATA XP layout: TickCountLow, TickCountMultiplier 1<<24, InterruptTime, SystemTime, TimeZoneBias, TickCount agree; NtSystemRoot, NT 5.1, ProcessorFeatures, KdDebuggerEnabled 0; private block at 0xF00");
    /* fx-safedisc round 8 (L1): a new page's fixed fields leave
     * TickCountMultiplier 0, KERNEL32's "not published" (time.c
     * shared_ticks), until w32_shared_publish writes it after a tick. */
    {
        static _Alignas(4096) uint8_t fresh[4096];memset(fresh,0,sizeof(fresh));
        w32_shared_init(fresh);
        const struct ciuki_w32_kuser *k=(const struct ciuki_w32_kuser *)fresh;
        CHECK(!k->tick_count_multiplier&&!k->tick_count_low&&!k->tick_count.low&&k->nt_major_version==5);
        puts("PASS fx-safedisc round 8 KUSER tick multiplier: 0 on a new page until the first published tick");
    }
    CHECK(system/10000000==(uint64_t)wall.tv_sec+11644473600ULL);
    uint32_t sequence=seen_a.sequence; g_ticks++;
    w32_shared_tick();
    CHECK(!ua_read(b->memory,&seen_b,private_block,sizeof(seen_b)) && seen_b.sequence==sequence+2 && seen_b.tick==(uint32_t)g_ticks);
    /* The page stays published while any Win32 process maps it, and its
     * frame is forgotten before the last unmap frees it. */
    stop_collect(a);
    CHECK(w32_shared_frame);
    w32_shared_tick();
    CHECK(!ua_read(b->memory,&seen_b,private_block,sizeof(seen_b)) && seen_b.sequence==sequence+4);
    stop_collect(b);
    CHECK(!w32_shared_frame);
    w32_shared_tick();
    CHECK(!pages_used && !g_user_mappings && heap_blocks==1);
    printf("w32 shared tick: extents=%u+%u old_walk_steps=%u old_host_cycles=%llu new_walk_steps=0 new_host_cycles=%llu PASS\n",
           extents,small,old_steps,(unsigned long long)old_cycles,(unsigned long long)new_cycles);
}
/* fx-q3msg: the per-process queue status page (abi.h CIUKI_W32_QUEUE_STATUS,
 * Wine 10.0 queue_shm_t). Mapped read-only by the personality, written by the
 * kernel on every queue change before the change's wake, released with the
 * process. USER skips a call only on what this page shows. */
static volatile struct ciuki_w32_queue_thread *status_record(volatile struct ciuki_w32_queue_status *s, uint32_t tid)
{
    for (unsigned i = 0; i < CIUKI_W32_QUEUE_THREADS; i++)
        if (s->threads[i].tid == tid) return &s->threads[i];
    return 0;
}
/* fx-scperf round 3: the lease route's state as w32_status_process reads it
 * (proc/lease_input.c lease_input_pending, lease_input_cover). */
static uint32_t status_lease_pid, status_cover_pid;
bool lease_input_pending(const struct process *p) { return p && status_lease_pid && p->pid == status_lease_pid; }
bool lease_input_cover(const struct process *p) { return p && status_cover_pid && p->pid == status_cover_pid; }
static void test_queue_status_page(void)
{
    struct process *p, *o;
    struct proc_thread *t = object_process(proc_supervisor(), &p), *x = object_process(proc_supervisor(), &o), *u;
    CHECK(!proc_thread_prepare(p, 0x401000, 0, 0, 0, 0, 0, true, &u));
    CHECK(p->w32->status && p->w32->status_frame && o->w32->status_frame != p->w32->status_frame);
    volatile struct ciuki_w32_queue_status *s = P2V(p->w32->status_frame), *so = P2V(o->w32->status_frame);
    CHECK(s->version == CIUKI_W32_QUEUE_VERSION && (s->flags & CIUKI_W32_QUEUE_DESKTOP) && !s->desktop);
    /* Read-only, committed and fixed: the program cannot write, protect or free it. */
    CHECK(ua_range(p->memory, CIUKI_W32_QUEUE_STATUS, PAGE_SIZE, PROT_READ));
    CHECK(!ua_range(p->memory, CIUKI_W32_QUEUE_STATUS, 4, PROT_WRITE));
    struct ciuki_w32_memory_info info;
    CHECK(!w32_vm_query(p->memory, CIUKI_W32_QUEUE_STATUS, &info) && info.state == W32_MEM_COMMIT &&
          info.type == W32_MEM_MAPPED && info.protect == W32_PAGE_READONLY && info.region_size == PAGE_SIZE);
    CHECK(!w32_vm_query(p->memory, CIUKI_W32_QUEUE_STATUS + PAGE_SIZE, &info) && info.state == W32_MEM_RESERVE);
    struct ciuki_w32_vm change = request(CIUKI_W32_QUEUE_STATUS, PAGE_SIZE, 0, W32_PAGE_READWRITE);
    CHECK(w32_vm_protect(p->memory, &change));
    change = request(CIUKI_W32_QUEUE_STATUS, PAGE_SIZE, W32_MEM_RESERVE | W32_MEM_COMMIT, W32_PAGE_READWRITE);
    CHECK(w32_vm_alloc(p->memory, &change));
    /* A thread has a record once it has a queue. */
    CHECK(!status_record(s, t->tid) && !status_record(s, u->tid));
    g_current = t->task; t->task->state = T_RUNNING;
    struct ciuki_w32_message_args m = { .action = W32_MSG_MARK, .bits = W32_QS_PAINT, .message.wparam = W32_QS_PAINT };
    CHECK(!w32_message_call(t, &m) && !m.error);
    volatile struct ciuki_w32_queue_thread *r = status_record(s, t->tid);
    CHECK(r && !r->queued && r->synthetic == W32_QS_PAINT && (r->changed & W32_QS_PAINT) && !r->services);
    uint32_t sequence = r->sequence;
    /* A post by another thread is published in the target's record before
     * its wake; SELECT clears the class and its changed bit. */
    g_current = u->task; u->task->state = T_RUNNING;
    m = (struct ciuki_w32_message_args){ .action = W32_MSG_POST, .tid = t->tid, .message.message = 0x401 };
    CHECK(!w32_message_call(u, &m) && !m.error && m.result);
    CHECK(r->queued == W32_QS_POSTMESSAGE && (r->changed & W32_QS_POSTMESSAGE) && r->sequence != sequence);
    g_current = t->task;
    m = (struct ciuki_w32_message_args){ .action = W32_MSG_SELECT, .bits = W32_QS_ALL & ~W32_QS_SENDMESSAGE,
                                         .token = W32_SELECT_REMOVE };
    CHECK(!w32_message_call(t, &m) && m.result && m.message.message == 0x401);
    CHECK(!r->queued && !(r->changed & (W32_QS_POSTMESSAGE | W32_QS_PAINT)) && r->synthetic == W32_QS_PAINT);
    m = (struct ciuki_w32_message_args){ .action = W32_MSG_MARK, .message.wparam = W32_QS_PAINT };
    CHECK(!w32_message_call(t, &m) && !r->synthetic);
    /* A thread of another process (same credentials) posts: the target's
     * process page changes, the poster's does not hold the target. */
    g_current = x->task; x->task->state = T_RUNNING;
    m = (struct ciuki_w32_message_args){ .action = W32_MSG_POST, .tid = t->tid, .message.message = 0x402 };
    CHECK(!w32_message_call(x, &m) && !m.error);
    CHECK(r->queued == W32_QS_POSTMESSAGE && !status_record(so, t->tid));
    g_current = t->task;
    m = (struct ciuki_w32_message_args){ .action = W32_MSG_GET };
    CHECK(!w32_message_call(t, &m) && m.result && m.message.message == 0x402 && !r->queued);
    /* WM_QUIT counts as QS_POSTMESSAGE until it is retrieved. */
    m = (struct ciuki_w32_message_args){ .action = W32_MSG_QUIT, .message.wparam = 3 };
    CHECK(!w32_message_call(t, &m) && r->queued == W32_QS_POSTMESSAGE);
    m = (struct ciuki_w32_message_args){ .action = W32_MSG_SELECT, .bits = W32_QS_POSTMESSAGE, .token = W32_SELECT_REMOVE };
    CHECK(!w32_message_call(t, &m) && m.result && m.message.message == 0x12 && !r->queued);
    /* A sent record: QS_SENDMESSAGE until the receiver takes it. */
    g_current = u->task;
    m = (struct ciuki_w32_message_args){ .action = W32_MSG_START, .tid = t->tid, .message.message = 0x403 };
    CHECK(!w32_message_call(u, &m) && !m.error && m.result == W32_WAIT_PENDING && m.token);
    uint32_t token = m.token;
    CHECK(r->queued == W32_QS_SENDMESSAGE && (r->changed & W32_QS_SENDMESSAGE));
    g_current = t->task;
    m = (struct ciuki_w32_message_args){ .action = W32_MSG_GET, .bits = W32_QS_SENDMESSAGE };
    CHECK(!w32_message_call(t, &m) && m.result && m.token == token && !r->queued);
    m = (struct ciuki_w32_message_args){ .action = W32_MSG_REPLY, .token = token, .message.lparam = 9 };
    CHECK(!w32_message_call(t, &m) && m.result);
    g_current = u->task;
    m = (struct ciuki_w32_message_args){ .action = W32_MSG_POLL_REPLY, .token = token };
    CHECK(!w32_message_call(u, &m) && !m.error && m.result == 9 && !m.token);
    /* A session latch (font change) and its consumption by SESSION. */
    g_current = t->task;
    w32_fonts_changed();
    CHECK(r->services == CIUKI_W32_QUEUE_SESSION);
    struct ciuki_w32_service_args session = { .action = W32_SVC_SESSION, .service = W32_SERVICE_W32SRV };
    CHECK(!w32_service_call(t, &session) && !session.error && (session.result & CIUKI_SYSTEM_FONT_PENDING));
    CHECK(!r->services);
    /* The input-idle latch of a GUI process, once the launch feedback ended. */
    p->w32->gui = true;
    CHECK(!(s->flags & CIUKI_W32_QUEUE_IDLE));
    m = (struct ciuki_w32_message_args){ .action = W32_MSG_INPUT_IDLE, .tid = t->tid };
    CHECK(!w32_message_call(t, &m) && m.result == 1);
    CHECK((s->flags & CIUKI_W32_QUEUE_IDLE) && !p->w32->launch_feedback_until);
    /* fx-scperf: LEASE and LEASE_COVER follow the route; one refresh
     * publishes both, for the holder's page only. */
    status_lease_pid = status_cover_pid = p->pid;
    w32_status_refresh();
    CHECK((s->flags & CIUKI_W32_QUEUE_LEASE) && (s->flags & CIUKI_W32_QUEUE_LEASE_COVER) &&
          !(so->flags & (CIUKI_W32_QUEUE_LEASE | CIUKI_W32_QUEUE_LEASE_COVER)));
    status_cover_pid = 0; w32_status_refresh();   /* a captured route: records, no COVER */
    CHECK((s->flags & CIUKI_W32_QUEUE_LEASE) && !(s->flags & CIUKI_W32_QUEUE_LEASE_COVER));
    status_lease_pid = 0; status_cover_pid = p->pid; w32_status_process(p);   /* COVER, nothing waiting */
    CHECK(!(s->flags & CIUKI_W32_QUEUE_LEASE) && (s->flags & CIUKI_W32_QUEUE_LEASE_COVER));
    status_cover_pid = 0; w32_status_process(p);
    CHECK(!(s->flags & (CIUKI_W32_QUEUE_LEASE | CIUKI_W32_QUEUE_LEASE_COVER)));
    /* A thread's record goes with its USER objects; a new thread may take it. */
    g_current = u->task;
    m = (struct ciuki_w32_message_args){ .action = W32_MSG_MARK, .message.wparam = W32_QS_TIMER };
    CHECK(!w32_message_call(u, &m) && status_record(s, u->tid));
    w32_thread_objects_cleanup(u);
    CHECK(!status_record(s, u->tid) && status_record(s, t->tid) == r);
    /* The page is released with the process; the kernel stops writing first. */
    uint32_t sections = w32_accounts.sections;
    g_current = &controller;
    stop_collect(p);
    CHECK(w32_accounts.sections == sections - 1);
    stop_collect(o);
    puts("w32 queue status page: read-only mapping, post/select/quit/send/session/idle publication, thread record reuse, release PASS");
    puts("PASS fx-scperf queue status LEASE_COVER follows the lease route's kind");
}
/* fx-bc-nw4: a section on a network file (the model node marked remote).
 * Windows keeps no coherence for remote files between machines: a flush
 * must not rewrite a page this machine only read over another client's
 * change, and a view mapped after the last unmap rereads the server.
 * Before: every resident page was written back and pages lived as long as
 * the mapping object, so the second view kept the stale bytes. */
static uint64_t model_remote_tag[4];
static void test_network_sections(void)
{
    struct process *p;struct proc_thread *t=object_process(proc_supervisor(),&p);
    g_current=t->task;t->task->state=T_RUNNING;
    memset(&model_file,0,sizeof(model_file));memset(&model_node,0,sizeof(model_node));memset(model_data,0,sizeof(model_data));
    model_node.kind=PX_FILE;model_node.space=&model_space;model_space.vfs=&model_vfs;model_node.entry.size=8192;
    model_node.network=(struct px_network_node *)(void *)model_remote_tag;
    model_file.node=&model_node;model_file.flags=O_RDWR;
    model_file.object=(struct proc_object){model_file_retain,model_file_release,false};model_file_refs=1;
    p->fds[10].object=&model_file.object;
    struct ciuki_w32_object_args a={.action=W32_OBJ_CREATE,.type=W32_OBJ_FILE,.source=10,.access=3};
    CHECK(!w32_object_call(t,&a)&&!a.error);uint32_t file=a.result;
    struct ciuki_w32_section_args sec={.kind=W32_SEC_FILE,.file=file,.bytes=8192,.protect=W32_PAGE_READWRITE};
    CHECK(!w32_section_call(t,&sec)&&!sec.error);uint32_t section=sec.result;
    memcpy(model_data,"AAAA",4);memcpy(model_data+4096,"BBBB",4);
    struct ciuki_w32_view_args va={.action=W32_VIEW_MAP,.section=section,.bytes=8192,.access=W32_FILE_MAP_WRITE};
    CHECK(!w32_view_call(t,&va)&&!va.error);uint32_t base=va.address;char got[5]={0};
    CHECK(!ua_read(p->memory,got,base,4)&&!memcmp(got,"AAAA",4));
    CHECK(!ua_read(p->memory,got,base+4096,4)&&!memcmp(got,"BBBB",4));
    memcpy(model_data,"XXXX",4);                         /* another computer's write */
    CHECK(!ua_write(p->memory,base+4096,"CCCC",4));     /* this view changes page 1 only */
    va=(struct ciuki_w32_view_args){.action=W32_VIEW_FLUSH,.address=base};CHECK(!w32_view_call(t,&va)&&!va.error);
    CHECK(!memcmp(model_data,"XXXX",4)&&!memcmp(model_data+4096,"CCCC",4));
    unsigned resident=w32_accounts.pages;
    va=(struct ciuki_w32_view_args){.action=W32_VIEW_UNMAP,.address=base};CHECK(!w32_view_call(t,&va)&&!va.error);
    CHECK(w32_accounts.pages==resident-2);
    memcpy(model_data+4096,"DDDD",4);
    va=(struct ciuki_w32_view_args){.action=W32_VIEW_MAP,.section=section,.bytes=8192,.access=W32_FILE_MAP_READ};
    CHECK(!w32_view_call(t,&va)&&!va.error);base=va.address;
    CHECK(!ua_read(p->memory,got,base,4)&&!memcmp(got,"XXXX",4));
    CHECK(!ua_read(p->memory,got,base+4096,4)&&!memcmp(got,"DDDD",4));
    va=(struct ciuki_w32_view_args){.action=W32_VIEW_UNMAP,.address=base};CHECK(!w32_view_call(t,&va)&&!va.error);
    stop_collect(p);model_node.network=0;CHECK(!model_file_refs);
    puts("w32 network section: dirty-only flush, reread after the last view PASS");
}
/* fx-xf5 round 3: call 101 CIUKI_SECURITY_SERVICE_FILE's Win32 source
 * (objects.c w32_file_description): the open file of a Win32 file handle,
 * retained; any other handle, a pseudo-handle or a closed one is none. */
static void test_win32_handover(void)
{
    struct process *p;struct proc_thread *t=object_process(proc_supervisor(),&p);
    g_current=t->task;t->task->state=T_RUNNING;
    memset(&model_file,0,sizeof(model_file));memset(&model_node,0,sizeof(model_node));
    model_node.kind=PX_FILE;model_node.space=&model_space;model_space.vfs=&model_vfs;
    model_file.node=&model_node;model_file.flags=O_RDWR;
    model_file.object=(struct proc_object){model_file_retain,model_file_release,false};model_file_refs=1;
    p->fds[10].object=&model_file.object;
    struct ciuki_w32_object_args a={.action=W32_OBJ_CREATE,.type=W32_OBJ_FILE,.source=10,.access=3};
    CHECK(!w32_object_call(t,&a)&&!a.error);uint32_t file=a.result;unsigned refs=model_file_refs;
    struct file_description *d=w32_file_description(p,file);
    CHECK(d==&model_file&&model_file_refs==refs+1);d->object.release(&d->object);CHECK(model_file_refs==refs);
    a=(struct ciuki_w32_object_args){.action=W32_OBJ_CREATE,.type=W32_OBJ_EVENT,.flags=0,.value=0};
    CHECK(!w32_object_call(t,&a)&&!a.error);uint32_t event=a.result;
    CHECK(!w32_file_description(p,event)&&!w32_file_description(p,W32_CURRENT_PROCESS)&&!w32_file_description(p,0)&&
          !w32_file_description(p,file+4)&&!w32_file_description(NULL,file));
    a=(struct ciuki_w32_object_args){.action=W32_OBJ_CLOSE,.handle=file};CHECK(!w32_object_call(t,&a)&&!a.error);
    CHECK(!w32_file_description(p,file)&&model_file_refs==refs-1);   /* the handle's own reference went with it */
    stop_collect(p);CHECK(!model_file_refs);
    puts("w32 handover source (fx-xf5 CIUKI_SECURITY_SERVICE_FILE): a file handle's description retained; event, pseudo, closed and unknown handles are none PASS");
}
/* fx-w32files item 1: a file handle holds specific rights. DuplicateHandle
 * maps the requested generic rights before the subset check (Wine 10.0
 * server/handle.c duplicate_handle: obj->ops->map_access), so GENERIC_READ
 * duplicates a FILE_GENERIC_READ handle and GENERIC_WRITE does not; a file
 * section needs the handle's FILE_READ_DATA, plus FILE_WRITE_DATA for
 * PAGE_READWRITE (Wine ntdll/unix/sync.c NtCreateSection, server/mapping.c
 * get_file_obj), whatever the description allows. */
static void test_w32files_handle_rights(void)
{
    struct process *p;struct proc_thread *t=object_process(proc_supervisor(),&p);
    g_current=t->task;t->task->state=T_RUNNING;
    memset(&model_file,0,sizeof(model_file));memset(&model_node,0,sizeof(model_node));memset(model_data,0,sizeof(model_data));
    model_node.kind=PX_FILE;model_node.space=&model_space;model_space.vfs=&model_vfs;model_node.entry.size=8192;
    model_file.node=&model_node;model_file.flags=O_RDWR;
    model_file.object=(struct proc_object){model_file_retain,model_file_release,false};model_file_refs=1;
    p->fds[10].object=&model_file.object;
    struct ciuki_w32_object_args a={.action=W32_OBJ_CREATE,.type=W32_OBJ_FILE,.source=10,.access=0x00120089u};
    CHECK(!w32_object_call(t,&a)&&!a.error);uint32_t reader=a.result;
    a=(struct ciuki_w32_object_args){.action=W32_OBJ_DUPLICATE,.source=W32_CURRENT_PROCESS,.target=W32_CURRENT_PROCESS,
        .handle=reader,.access=0x80000000u};
    CHECK(!w32_object_call(t,&a)&&!a.error&&a.result);uint32_t copy=a.result;
    CHECK(w32_handle_access(t,copy,0x00120089u)&&!w32_handle_access(t,copy,0x80000000u));
    a=(struct ciuki_w32_object_args){.action=W32_OBJ_DUPLICATE,.source=W32_CURRENT_PROCESS,.target=W32_CURRENT_PROCESS,
        .handle=reader,.access=0x00100000u};
    CHECK(!w32_object_call(t,&a)&&!a.error&&w32_handle_access(t,a.result,0x00100000u)&&!w32_handle_access(t,a.result,1));
    a=(struct ciuki_w32_object_args){.action=W32_OBJ_DUPLICATE,.source=W32_CURRENT_PROCESS,.target=W32_CURRENT_PROCESS,
        .handle=reader,.access=0x40000000u};
    CHECK(!w32_object_call(t,&a)&&a.error==5);
    a=(struct ciuki_w32_object_args){.action=W32_OBJ_DUPLICATE,.source=W32_CURRENT_PROCESS,.target=W32_CURRENT_PROCESS,
        .handle=reader,.access=0x10000000u};
    CHECK(!w32_object_call(t,&a)&&a.error==5);
    struct ciuki_w32_section_args sec={.kind=W32_SEC_FILE,.file=reader,.bytes=8192,.protect=W32_PAGE_READONLY};
    CHECK(!w32_section_call(t,&sec)&&!sec.error);
    sec=(struct ciuki_w32_section_args){.kind=W32_SEC_FILE,.file=reader,.bytes=8192,.protect=W32_PAGE_READWRITE};
    CHECK(!w32_section_call(t,&sec)&&sec.error==5);
    a=(struct ciuki_w32_object_args){.action=W32_OBJ_CREATE,.type=W32_OBJ_FILE,.source=10,.access=0x00100080u};
    CHECK(!w32_object_call(t,&a)&&!a.error);
    sec=(struct ciuki_w32_section_args){.kind=W32_SEC_FILE,.file=a.result,.bytes=8192,.protect=W32_PAGE_READONLY};
    CHECK(!w32_section_call(t,&sec)&&sec.error==5);
    /* A wrap asked with generic rights holds their file rights. */
    a=(struct ciuki_w32_object_args){.action=W32_OBJ_CREATE,.type=W32_OBJ_FILE,.source=10,.access=0xc0000000u};
    CHECK(!w32_object_call(t,&a)&&!a.error);
    CHECK(w32_handle_access(t,a.result,0x00120089u|0x00120116u)&&!w32_handle_access(t,a.result,0x80000000u));
    sec=(struct ciuki_w32_section_args){.kind=W32_SEC_FILE,.file=a.result,.bytes=8192,.protect=W32_PAGE_READWRITE};
    CHECK(!w32_section_call(t,&sec)&&!sec.error);
    stop_collect(p);CHECK(!model_file_refs);
    puts("PASS fx-w32files item 1 handle rights: DuplicateHandle and the fd wrap map generic rights (GENERIC_READ of FILE_GENERIC_READ, no escalation), file sections need FILE_READ_DATA/FILE_WRITE_DATA on the handle");
}
#ifdef W32_KERNEL_BRIDGE
#define main kernel_mechanism_main
#endif
#include "../security/win32_isolation_test.inc"
#include "kernel_session_services_test.inc"
#include "kernel_wake_test.inc"
#include "kernel_pollherd_test.inc"
#ifdef CIUKI_H11_IDENTITY /* sec-user-05: H11 identity facade over these kernel tokens */
#include "../security/identity_kernel_test.inc"
#endif
#include "stockapps_native_kernel.inc"
int main(int argc, char **argv)
{
    struct image_entry *bootmap_backing=image_cache;
    image_cache=NULL;
    CHECK(!cache_slot() && !cache_find(NULL) && !cache_lru_idle_variant());
    image_cache=bootmap_backing;
    if (argc == 2 && !strcmp(argv[1], "--context-r17")) { test_context_xp(false); return 0; }
    if (argc == 2 && !strcmp(argv[1], "--context-r17-rf")) { test_context_xp(true); return 0; }
    if (argc == 2 && !strcmp(argv[1], "--context-extended")) { test_context_extended_precedence(); return 0; }
    if (argc == 2 && !strcmp(argv[1], "--context-zero")) { test_context_zero_fcw(); return 0; }
    if (argc == 3 && !strcmp(argv[1], "--pe")) {
        FILE *f = fopen(argv[2], "rb"); CHECK(f);
        CHECK(!fseek(f,0,SEEK_END)); long size = ftell(f); CHECK(size >= 0 && size <= 4194304);
        rewind(f); struct file_blob b = { malloc((size_t)size + 1), (uint32_t)size }; CHECK(b.data);
        CHECK(fread(b.data,1,b.bytes,f)==b.bytes); fclose(f);
        struct ciuki_file image={&b,b.bytes,blob_read,0};
        struct w32_image *parsed=malloc(sizeof(*parsed)); CHECK(parsed);
        int err=w32_pe_validate(&image,parsed);
        printf("%s\n",err?(parsed->failure?parsed->failure:"read-error"):"valid");
        free(parsed);free(b.data);return 0;
    }
    ram=calloc(HOST_PAGES,PAGE_SIZE);CHECK(ram);controller.state=T_RUNNING;g_current=&controller;
    if(argc==2 && !strcmp(argv[1],"--stock-native-desktop")) {
        test_stock_native_desktop();free(ram);return 0;
    }
    if(argc==2 && (!strcmp(argv[1],"--session-services") || !strcmp(argv[1],"--service-records"))){
        setvbuf(stdout,NULL,_IONBF,0);
        if(!strcmp(argv[1],"--session-services"))test_session_services();else test_service_records();
        printf("fx-t26 resources: pages=%u mappings=%u heap=%u\n",pages_used,g_user_mappings,heap_blocks);
        CHECK(!pages_used&&!g_user_mappings&&heap_blocks==(!strcmp(argv[1],"--session-services")?1u:0u));free(ram);return 0;
    }
    if(argc==2 && (!strcmp(argv[1],"--w32wake") || !strcmp(argv[1],"--w32wake-storm"))){
        setvbuf(stdout,NULL,_IONBF,0);
        if(!strcmp(argv[1],"--w32wake"))test_w32wake_classes();else test_w32wake_storm();
        printf("fx-w32wake resources: pages=%u mappings=%u heap=%u\n",pages_used,g_user_mappings,heap_blocks);
        CHECK(!pages_used&&!g_user_mappings&&heap_blocks==1);free(ram);return 0;
    }
    if(argc==2 && (!strcmp(argv[1],"--pollherd") || !strcmp(argv[1],"--pollherd-storm"))){
        setvbuf(stdout,NULL,_IONBF,0);
#ifndef POLLHERD_BASELINE
        if(!strcmp(argv[1],"--pollherd"))test_pollherd_classes();else
#endif
        test_pollherd_storm();
        printf("fx-pollherd resources: pages=%u mappings=%u heap=%u\n",pages_used,g_user_mappings,heap_blocks);
        CHECK(!pages_used&&!g_user_mappings&&heap_blocks==1);free(ram);return 0;
    }
    if(argc==2&&!strcmp(argv[1],"--commitwait")){   /* fx-commitwait alone */
        setvbuf(stdout,NULL,_IONBF,0);proc_init();test_commitwait();
        CHECK(!pages_used&&!g_user_mappings&&heap_blocks==1);free(ram);return 0;
    }
    if(argc==2&&!strcmp(argv[1],"--security")){
        setvbuf(stdout,NULL,_IONBF,0);test_security_isolation();
        CHECK(!pages_used&&!g_user_mappings&&heap_blocks==1);free(ram);return 0;
    }
#ifdef CIUKI_H11_IDENTITY /* sec-user-05 */
    if(argc==2&&!strcmp(argv[1],"--identity")){
        setvbuf(stdout,NULL,_IONBF,0);test_identity_facades();
        CHECK(!pages_used&&!g_user_mappings&&heap_blocks==1);free(ram);return 0;
    }
#endif
    test_context_extended_precedence();test_context_zero_fcw();
    test_memory();test_records();test_fpu();test_fpu_hlnew();test_fpu_hlnew_round2();test_context();test_spawn_exceptions();test_objects_sections();test_safedisc_identity();test_network_sections();test_win32_handover();test_w32files_handle_rights();test_exit_threads();test_exit_threads_population();test_exit_threads_dispatch();test_stop_report();test_loader_shared_alias();test_shared_tick();test_queue_status_page();test_image_cache();test_exe_cache();test_exit_release();test_paged_image();test_commitwait();
    CHECK(!pages_used&&!g_user_mappings&&heap_blocks==1);printf("w32 core: checks=%u PASS\n",checks);free(ram);return 0;
}
