#include "../boot_buffers_fixture.h"
/* Production F2 process code with fake physical RAM and scheduling only.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kheap_limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#undef WIFEXITED
#undef WEXITSTATUS
#undef WIFSIGNALED
#undef WTERMSIG
#include <ciuki/kernel.h>
#include <ciuki/process.h>
#include <ciuki/signal.h>

#define CIUKI_CPU_H
#define KERNEL_VBASE CIUKI_MAIN_STACK_LIMIT
#ifndef HOST_PAGES
#define HOST_PAGES 11000u
#endif
static uint8_t *ram;
static bool allocated[HOST_PAGES];
static unsigned pages_used, heap_blocks, checks;
static int alloc_fail = -1;
static uint32_t host_flags = CIUKI_INITIAL_EFLAGS, host_cr3;
static unsigned invlpgs, preempt_points;
static void (*on_preempt_point)(void);
void kpreempt_point(void) { preempt_points++; if (on_preempt_point) on_preempt_point(); }
static uint32_t tls_base;
static void (*on_schedule)(void);
static jmp_buf exited;
static bool expect_exit;
static unsigned trap_calls;
static int copy_fail_after = -1; /* input-copy boundary failure injection */
char copy_user_fault_start[8], copy_user_fault_end[1], copy_user_fixup[1];
void trap_dispatch(struct trap_frame *tf) { (void)tf; trap_calls++; }
struct task *g_current;
uint32_t g_task_count, g_user_mappings;
volatile uint64_t g_ticks;
static inline __attribute__((unused)) uint64_t read_tsc_unserialized(void) { return g_ticks*1000000; }
volatile bool g_need_resched;

#define CHECK(c) do { checks++; if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
#define P2V(p) ((void *)(ram + (p)))
#define V2P(v) ((uint32_t)((uint8_t *)(v) - ram))
static uint32_t irq_save(void) { uint32_t f = host_flags; host_flags &= ~0x200u; return f; }
static void irq_restore(uint32_t f) { host_flags = f; }
static uint32_t read_cr3(void) { return host_cr3; }
static void invlpg(uint32_t va) { (void)va; invlpgs++; }
static bool fail_alloc(void) { if (alloc_fail < 0) return false; if (!alloc_fail) return true; alloc_fail--; return false; }

/* Physical runs obey the production zone boundaries even on a 64-bit host.
 * Failure injection is applied once by the public allocation entry. */
static uint32_t host_alloc_run_zone(int zone, uint32_t count, uint32_t alignment)
{
    if ((zone!=ZONE_DMA && zone!=ZONE_NORMAL) || !count || !alignment ||
        (alignment&(alignment-1)) || alignment>PMM_NORMAL_START_PFN) return 0;
    unsigned lo=zone==ZONE_DMA ? PMM_DMA_START_PFN : PMM_NORMAL_START_PFN;
    unsigned hi=zone==ZONE_DMA ? PMM_NORMAL_START_PFN : HOST_PAGES;
    if (hi>HOST_PAGES) hi=HOST_PAGES;
    if (lo>=hi || count>hi-lo) return 0;
    for (unsigned first=(lo+alignment-1)&~(alignment-1);first<=hi-count;first+=alignment) {
        unsigned n=0; while (n<count && !allocated[first+n]) n++;
        if (n!=count) continue;
        for (n=0;n<count;n++) {
            allocated[first+n]=true; pages_used++;
            memset(P2V((first+n)*PAGE_SIZE),0xa5,PAGE_SIZE);
        }
        return first*PAGE_SIZE;
    }
    return 0;
}
uint32_t pmm_alloc(void)
{
    if (fail_alloc()) return 0;
    uint32_t p=host_alloc_run_zone(ZONE_NORMAL,1,1);
    return p ? p : host_alloc_run_zone(ZONE_DMA,1,1);
}
static __attribute__((unused)) uint32_t host_alloc_contig(uint32_t count)
{
    if (!count || fail_alloc()) return 0;
    uint32_t p=host_alloc_run_zone(ZONE_NORMAL,count,1);
    return p ? p : host_alloc_run_zone(ZONE_DMA,count,1);
}
void pmm_free(uint32_t p) { CHECK(p && !(p & (PAGE_SIZE - 1)) && p / PAGE_SIZE < HOST_PAGES && allocated[p / PAGE_SIZE]); allocated[p / PAGE_SIZE] = false; pages_used--; }
void *(kmalloc)(size_t n) { if (n > KHEAP_MAX_REQUEST) return 0; if (fail_alloc()) return 0; void *p = malloc(n); if (p) heap_blocks++; return p; }
void *(kzalloc)(size_t n) { if (n > KHEAP_MAX_REQUEST) return 0; void *p = kmalloc(n); if (p) memset(p, 0, n); return p; }
void kfree(void *p) { if (p) { CHECK(heap_blocks); heap_blocks--; free(p); } }
void panic(const char *fmt, ...) { fprintf(stderr, "unexpected panic: %s\n", fmt); abort(); }
int as_create(struct aspace *as) { as->pd_phys = pmm_alloc(); if (!as->pd_phys) return -ENOMEM; memset(P2V(as->pd_phys), 0, PAGE_SIZE); return 0; }
void as_destroy(struct aspace *as) { CHECK(!as->pages && !as->tables); if (as->pd_phys) pmm_free(as->pd_phys); memset(as, 0, sizeof(*as)); }
#ifndef HOST_TIMER_QUEUE
void ktimer_wait_task(struct task *t, uint64_t d) { t->wake_tick=d; }
#endif
void kwait_init(struct kwait *q) { memset(q,0,sizeof(*q)); }
void kwait_set_owner(struct kwait *q, struct task *owner) { q->owner=owner; }
/* fx-w32wake: a harness that models the wait queues supplies both wakes
 * (tests/host/win32/kernel_core_test.c). fx-vcachefix: otherwise a waker's
 * waiters may run from here (close_save_backend's exit watch). */
#ifndef PROC_TEST_KWAIT_WAKES
static void (*on_kwait_wake)(void);
void kwait_wake_all(struct kwait *q) { (void)q; if (on_kwait_wake) on_kwait_wake(); }
void kwait_wake_ready(struct kwait *q) { (void)q; if (on_kwait_wake) on_kwait_wake(); }
#endif
void kwait_wake_io(struct kwait *q) { (void)q; }
void kwait_wake_irq(struct kwait *q, bool io) { if(io) kwait_wake_io(q); else kwait_wake_all(q); }
void task_device_deadline(struct task *t,uint64_t d) { t->service_deadline=d; }
void task_set_audio_class(struct task *t) { t->audio_class=true; }
void task_set_share_group(struct task *t,bool member) { t->share_group=member; }
void task_set_class(struct task *t,enum task_prio p) { t->prio=p; t->configured_priority=0; }
/* fx-threadprio: the class and level task.c task_set_base records. */
static unsigned set_base_calls;
void task_set_base(struct task *t,enum task_prio p,unsigned level)
{ t->prio=p; t->configured_priority=(uint8_t)level; t->base_priority=(uint8_t)level; set_base_calls++; }
static struct task *fixture_focus;
unsigned fixture_inputs;
void task_focus(struct task *t) {
    if (fixture_focus) fixture_focus->focused=false;
    fixture_focus=t;if(t)t->focused=true;
}
void task_input_delivered(struct task *t) { if(t && t==fixture_focus)fixture_inputs++; }
/* fx-animsmooth: thread.c CIUKI_PRIORITY_FRAME's scheduler call, recorded. */
static unsigned frame_calls, frame_ms;
static struct task *frame_task;
void task_frame_boost(struct task *t, unsigned ms) { frame_calls++; frame_task=t; frame_ms=ms; }
static struct task *fixture_tasks;
struct task *sched_tasks(void) { return fixture_tasks ? fixture_tasks : g_current; }
void fpu_task_release(struct task *t) { t->fpu_valid = false; }
void arch_tls_switch(uint32_t base, bool native) { tls_base = native ? base : 0; }
struct task *task_create_kernel(const char *name, void (*fn)(void *), void *arg, enum task_prio prio)
{
    (void)name; (void)fn; (void)arg;
    struct task *t = kzalloc(sizeof(*t));
    if (t) { t->generation = 1; t->state = T_BLOCKED; t->prio = prio; g_task_count++; }
    return t;
}
struct task *task_create_native(struct process *p, uint32_t entry, uint32_t esp)
{
    (void)entry;
    struct task *t = task_create_kernel("native", 0, 0, P_NORMAL);
    if (t) { t->as = p->memory->as; t->user = true; t->saved_esp = esp; }
    return t;
}
void task_native_frame(struct task *t, uint32_t esp) { t->saved_esp = esp; }
static void fixture_cancel_timers(struct task *t)
{
#ifdef HOST_TIMER_QUEUE
    ktimer_cancel(&t->wake_timer);ktimer_cancel(&t->input_timer);ktimer_cancel(&t->ready_timer);
#else
    (void)t;
#endif
}
void task_start(struct task *t) {
    CHECK(t->state == T_BLOCKED);
#ifdef HOST_TIMER_QUEUE
    ktimer_cancel(&t->wake_timer);
#endif
    t->wake_tick=0;
    t->state = T_READY;
}
bool task_alive(const struct task *t) { return t->state != T_ZOMBIE && t->state != T_DEAD; }
void task_kill(struct task *t, int code) { if (!task_alive(t)) return; fixture_cancel_timers(t); proc_task_exiting(t, code); t->exit_code = code; t->state = T_ZOMBIE; }
void task_reap(struct task *t) { CHECK(t != g_current && t->state == T_ZOMBIE && !t->as.pd_phys); fixture_cancel_timers(t); g_task_count--; kfree(t); }
void task_exit(int code) { CHECK(expect_exit); task_kill(g_current, code); longjmp(exited, 1); }
void schedule(void)
{
    /* As in the kernel, schedule() itself accepts IF cleared (trap.c and the
     * user-return hooks park with IF off); the blocking waits mirror
     * thread_context() in their own stubs (kernel_core_test.c). */
    uint32_t saved = irq_save();
    g_ticks++;
    irq_restore(saved); /* callbacks execute other tasks, with physical IF */
    if (on_schedule) on_schedule();
    g_current->state = T_RUNNING;
}
void task_sleep_ms(uint32_t ms) { g_ticks += ms ? ms - 1 : 0; g_current->state = T_BLOCKED; schedule(); }
int copy_user(void *dst, const void *src, uint32_t bytes)
{
    if ((uintptr_t)src <= UINT32_MAX) {
        if (!copy_fail_after) return -EFAULT;
        if (copy_fail_after > 0) copy_fail_after--;
    }
    struct process *p = proc_current();
    if ((uintptr_t)src <= UINT32_MAX)
        return ua_read(p->memory, dst, (uint32_t)(uintptr_t)src, bytes);
    if ((uintptr_t)dst <= UINT32_MAX)
        return ua_write(p->memory, (uint32_t)(uintptr_t)dst, src, bytes);
    return -EFAULT;
}

/* f2-33 enumeration inputs: fixed fake memory/heap/idle figures, the
 * supervisor's desktop identity and a recording signal post. */
uint64_t g_idle_ticks;
static uint32_t fake_desktop_pid;
/* Renamed for syscalls_proc.c only: harnesses that include this fixture also
 * link the production supervisor.c/signal.c definitions. */
uint32_t proc_test_desktop_pid(void) { return fake_desktop_pid; }
uint32_t pmm_total_usable(void) { return HOST_PAGES - PMM_DMA_START_PFN; }
uint32_t pmm_free_count(void) { return pmm_total_usable() - pages_used; }
void kheap_snapshot(struct kheap_ledger *out) { *out = (struct kheap_ledger){ .pages = 7, .in_use = 1234, .peak = 5678 }; }
static struct { uint32_t pid, signo, sender; unsigned calls; } posted;
void proc_test_signal_post(struct process *p, struct proc_thread *t, uint32_t signo, uint32_t sender)
{
    CHECK(!t); posted.pid = p->pid; posted.signo = signo; posted.sender = sender; posted.calls++;
}

#include "../../../src/kernel/proc/uaddr.c"
#include "../../../src/kernel/proc/elf.c"
#include "../../../src/kernel/proc/waitword.c"
#ifndef PROC_PROCESS_SOURCE
#define PROC_PROCESS_SOURCE "../../../src/kernel/proc/process.c"
#endif
#include PROC_PROCESS_SOURCE
#include "../../../src/kernel/proc/security.c"
#include "../../../src/kernel/proc/priority.c"
#include "../../../src/kernel/proc/thread.c"
#include "../../../src/kernel/proc/spawn.c"
#define supervisor_desktop_pid proc_test_desktop_pid
#define proc_signal_post proc_test_signal_post
#include "../../../src/kernel/proc/syscalls_proc.c"
#undef proc_signal_post
#undef supervisor_desktop_pid

static uint8_t fixture[4 * PAGE_SIZE];
static int fixture_read(void *cookie, uint32_t off, void *dst, uint32_t n)
{
    (void)cookie;
    /* Sparse zero suffix permits a 32 MiB file boundary without a copy. */
    if (off >= sizeof(fixture)) { memset(dst, 0, n); return 0; }
    CHECK(n <= sizeof(fixture) - off);
    memcpy(dst, fixture + off, n);
    return 0;
}
static struct ciuki_file fixture_file(void)
{
    memset(fixture, 0, sizeof(fixture));
    struct elf_header h = { .ident = { 0x7f, 'E', 'L', 'F', 1, 1, 1 }, .type = 2,
        .machine = 3, .version = 1, .entry = CIUKI_IMAGE_BASE, .phoff = sizeof(h),
        .ehsize = sizeof(h), .phentsize = sizeof(struct elf_phdr), .phnum = 2 };
    struct elf_phdr ph[] = {
        { .type = 1, .offset = PAGE_SIZE, .va = CIUKI_IMAGE_BASE, .filesz = 127, .memsz = PAGE_SIZE, .flags = 5, .align = PAGE_SIZE },
        { .type = 1, .offset = 2 * PAGE_SIZE, .va = CIUKI_IMAGE_BASE + PAGE_SIZE, .filesz = 13, .memsz = PAGE_SIZE + 3, .flags = 6, .align = PAGE_SIZE }
    };
    memcpy(fixture, &h, sizeof(h)); memcpy(fixture + sizeof(h), ph, sizeof(ph));
    memset(fixture + PAGE_SIZE, 0x37, 127); memset(fixture + 2 * PAGE_SIZE, 0x71, 13);
    return (struct ciuki_file){ .bytes = sizeof(fixture), .read = fixture_read };
}
static struct elf_header *eh(void) { return (struct elf_header *)fixture; }
static struct elf_phdr *ph(unsigned n) { return (struct elf_phdr *)(fixture + sizeof(struct elf_header)) + n; }
static void test_elf(void)
{
    struct ciuki_file f = fixture_file(); struct elf_image im;
    CHECK(elf_validate(&f, &im) == 0 && im.count == 2 && im.bytes == 3 * PAGE_SIZE);
#define REJECT(change) do { f = fixture_file(); change; CHECK(elf_validate(&f, &im) == -ENOEXEC); } while (0)
    for (unsigned n = 0; n < sizeof(struct elf_header); n++) { f = fixture_file(); f.bytes = n; CHECK(elf_validate(&f, &im) == -ENOEXEC); }
    REJECT(eh()->ident[0] = 0); REJECT(eh()->ident[4] = 2); REJECT(eh()->ident[5] = 2);
    REJECT(eh()->ident[6] = 0); REJECT(eh()->ident[7] = 3); REJECT(eh()->ident[8] = 1);
    REJECT(eh()->machine = 62); REJECT(eh()->version = 0); REJECT(eh()->type = 3);
    REJECT(eh()->flags = 1); REJECT(eh()->ehsize--); REJECT(eh()->phentsize--);
    REJECT(eh()->phnum = 0); REJECT(eh()->phnum = CIUKI_ELF_PHDR_MAX + 1);
    REJECT(eh()->phoff = UINT32_MAX - 8); REJECT(f.bytes = sizeof(struct elf_header) + sizeof(struct elf_phdr));
    for (unsigned type = 2; type <= 8; type++) if (type != 4 && type != 6) { REJECT(ph(1)->type = type); }
    REJECT(ph(1)->type = 0x12345678); REJECT(ph(1)->type = 0x6474e551; ph(1)->flags = 1);
    REJECT(ph(1)->offset = UINT32_MAX - 1); REJECT(ph(1)->filesz = ph(1)->memsz + 1);
    REJECT(ph(1)->va = UINT32_MAX - 8); REJECT(ph(1)->align = 1); REJECT(ph(1)->va++);
    REJECT(ph(1)->offset++); REJECT(ph(1)->flags = 2); REJECT(ph(1)->flags = 0x80 | 6);
    REJECT(ph(1)->flags = 7); REJECT(ph(1)->va = CIUKI_IMAGE_BASE - PAGE_SIZE);
    REJECT(ph(1)->va = CIUKI_IMAGE_LIMIT); REJECT(ph(1)->va = CIUKI_IMAGE_LIMIT - PAGE_SIZE);
    REJECT(ph(1)->va = CIUKI_IMAGE_BASE); REJECT(eh()->entry = CIUKI_IMAGE_BASE + 127);
    REJECT(eh()->entry = ph(1)->va); REJECT(f.bytes = CIUKI_ELF_BYTES_MAX + 1);
    REJECT(ph(0)->memsz = CIUKI_ELF_BYTES_MAX + 1);
    REJECT(eh()->shoff = UINT32_MAX - 8; eh()->shnum = 1; eh()->shentsize = sizeof(struct elf_shdr));
    REJECT(eh()->shoff = 256; eh()->shnum = 1; eh()->shentsize = sizeof(struct elf_shdr); ((struct elf_shdr *)(fixture + 256))->type = 6);
    REJECT(eh()->shoff = 256; eh()->shnum = 1; eh()->shentsize = sizeof(struct elf_shdr); ((struct elf_shdr *)(fixture + 256))->type = 1; ((struct elf_shdr *)(fixture + 256))->offset = UINT32_MAX; ((struct elf_shdr *)(fixture + 256))->size = 4);
    REJECT(eh()->shnum = 1); REJECT(eh()->shoff = 256; eh()->shnum = 1; eh()->shentsize = 39);
    REJECT(eh()->shoff = 256; eh()->shnum = 1; eh()->shentsize = 40; eh()->shstrndx = 1);
    f = fixture_file(); eh()->phnum = 1; ph(0)->memsz = CIUKI_ELF_BYTES_MAX; f.bytes = CIUKI_ELF_BYTES_MAX;
    CHECK(elf_validate(&f, &im) == 0 && im.bytes == CIUKI_ELF_BYTES_MAX);
    ph(0)->memsz++; CHECK(elf_validate(&f, &im) == -ENOEXEC);
    f = fixture_file(); ph(1)->type = 0; ph(1)->offset = UINT32_MAX; CHECK(elf_validate(&f, &im) == 0);
    f = fixture_file(); ph(1)->type = 4; CHECK(elf_validate(&f, &im) == 0);
    f = fixture_file(); eh()->phnum = 16; CHECK(elf_validate(&f, &im) == 0);
    f = fixture_file(); CHECK(elf_validate(&f, &im) == 0);
    struct uaddr u; CHECK(ua_init(&u, &u) == 0); CHECK(elf_load(&f, &im, &u) == 0);
    uint8_t b[PAGE_SIZE]; CHECK(ua_read(&u, b, CIUKI_IMAGE_BASE + PAGE_SIZE, PAGE_SIZE) == 0);
    for (unsigned i = 0; i < PAGE_SIZE; i++) CHECK(b[i] == (i < 13 ? 0x71 : 0));
    CHECK(ua_read(&u, b, CIUKI_IMAGE_BASE + 2 * PAGE_SIZE, PAGE_SIZE) == 0);
    for (unsigned i = 0; i < PAGE_SIZE; i++) CHECK(!b[i]);
    ua_destroy(&u);
    puts("proc ELF: valid, every header/segment rejection, bounds, BSS/padding PASS");
#undef REJECT
}
static struct ciuki_mmap_args map_args(uint32_t bytes, uint32_t prot)
{
    return (struct ciuki_mmap_args){ .size = sizeof(struct ciuki_mmap_args), .length = bytes,
        .prot = prot, .flags = MAP_PRIVATE | MAP_ANONYMOUS, .fd = -1 };
}
static uint32_t get_word(struct uaddr *u, uint32_t va) { uint32_t v; CHECK(ua_read(u, &v, va, sizeof(v)) == 0); return v; }
static void put_word(struct uaddr *u, uint32_t va, uint32_t v) { CHECK(ua_write(u, va, &v, sizeof(v)) == 0); }
static void test_arena(void)
{
    unsigned base_pages = pages_used, base_heap = heap_blocks;
    struct uaddr u; CHECK(ua_init(&u, &u) == 0);
    struct ciuki_mmap_args a = map_args(3 * PAGE_SIZE - 1, PROT_READ | PROT_WRITE);
    CHECK(ua_mmap(&u, &a) == CIUKI_MMAP_BASE);
    CHECK(u.backing == 0 && u.arena_extents == 1);
    put_word(&u, CIUKI_MMAP_BASE, 0xdeadbeef); put_word(&u, CIUKI_MMAP_BASE + 2 * PAGE_SIZE, 0x12345678);
    a.hint = CIUKI_MMAP_BASE + 17; a.length = PAGE_SIZE;
    CHECK(ua_mmap(&u, &a) == CIUKI_MMAP_BASE + 3 * PAGE_SIZE);
    CHECK(ua_munmap(&u, CIUKI_MMAP_BASE + PAGE_SIZE, 1) == 0 && u.arena_extents == 3);
    CHECK(get_word(&u, CIUKI_MMAP_BASE) == 0xdeadbeef && get_word(&u, CIUKI_MMAP_BASE + 2 * PAGE_SIZE) == 0x12345678);
    a.hint = 0; CHECK(ua_mmap(&u, &a) == CIUKI_MMAP_BASE + PAGE_SIZE);
    CHECK(get_word(&u, CIUKI_MMAP_BASE + PAGE_SIZE) == 0);
    CHECK(ua_munmap(&u, CIUKI_MMAP_BASE + 100 * PAGE_SIZE, PAGE_SIZE) == 0);
    CHECK(ua_mprotect(&u, CIUKI_MMAP_BASE, 5 * PAGE_SIZE, PROT_NONE) == -ENOMEM);
    const uint32_t prot[] = { PROT_NONE, PROT_READ, PROT_READ | PROT_WRITE, PROT_READ | PROT_EXEC };
    for (unsigned i = 0; i < 4; i++) for (unsigned j = 0; j < 4; j++) {
        CHECK(ua_mprotect(&u, CIUKI_MMAP_BASE, PAGE_SIZE, prot[i]) == 0);
        CHECK(ua_mprotect(&u, CIUKI_MMAP_BASE, PAGE_SIZE, prot[j]) == 0);
        CHECK(get_word(&u, CIUKI_MMAP_BASE) == 0xdeadbeef);
        CHECK(ua_find(&u, CIUKI_MMAP_BASE)->maximum == (PROT_READ | PROT_WRITE | PROT_EXEC));
        CHECK(ua_range(&u, CIUKI_MMAP_BASE, 4, PROT_READ) == (prot[j] != PROT_NONE));
        CHECK(ua_range(&u, CIUKI_MMAP_BASE, 4, PROT_WRITE) == !!(prot[j] & PROT_WRITE));
    }
    CHECK(ua_mprotect(&u, CIUKI_MMAP_BASE, PAGE_SIZE, 7) == -EACCES);
    CHECK(ua_mprotect(&u, CIUKI_MMAP_BASE, PAGE_SIZE, PROT_WRITE) == -EACCES);
    CHECK(ua_mprotect(&u, CIUKI_MMAP_BASE, PAGE_SIZE, 8) == -EINVAL);
    CHECK(ua_munmap(&u, CIUKI_MMAP_BASE + 1, PAGE_SIZE) == -EINVAL);
    CHECK(ua_munmap(&u, CIUKI_MMAP_BASE, UINT32_MAX) == -EINVAL);
    CHECK(ua_mprotect(&u, CIUKI_MAIN_STACK_BASE, PAGE_SIZE, PROT_READ) == -EBUSY);
    a = map_args(PAGE_SIZE, PROT_NONE); a.hint = 0x90000017;
    CHECK((uint32_t)ua_mmap(&u, &a) == 0x90000000); CHECK(u.backing == 3);
    CHECK(ua_mprotect(&u, 0x90000000, PAGE_SIZE, PROT_READ | PROT_WRITE) == 0);
    CHECK(get_word(&u, 0x90000000) == 0);
    struct ua_pin pin; CHECK(ua_pin(&u, &pin, 0x90000000, 4, true) == 0);
    CHECK(ua_munmap(&u, 0x90000000, PAGE_SIZE) == -EBUSY);
    CHECK(ua_mprotect(&u, 0x90000000, PAGE_SIZE, PROT_NONE) == -EBUSY);
    ua_unpin(&u, &pin);
    a.flags |= MAP_FIXED; CHECK(ua_mmap(&u, &a) == -EOPNOTSUPP);
    a.flags = MAP_SHARED | MAP_ANONYMOUS; CHECK(ua_mmap(&u, &a) == -EOPNOTSUPP);
    a.flags = MAP_PRIVATE; CHECK(ua_mmap(&u, &a) == -EOPNOTSUPP);
    a.flags = MAP_PRIVATE | MAP_SHARED; CHECK(ua_mmap(&u, &a) == -EINVAL);
    a = map_args(0, PROT_READ); CHECK(ua_mmap(&u, &a) == -EINVAL);
    a.length = UINT32_MAX; CHECK(ua_mmap(&u, &a) == -EINVAL);
    a = map_args(PAGE_SIZE, PROT_READ); a.fd = 0; CHECK(ua_mmap(&u, &a) == -EINVAL);
    a.fd = -1; a.offset = 1; CHECK(ua_mmap(&u, &a) == -EINVAL);
    ua_destroy(&u); CHECK(pages_used == base_pages && heap_blocks == base_heap);

    /* Fail each reservation allocation, checking data, metadata and tables. */
    for (int failure = 0; failure < 7; failure++) {
        CHECK(ua_init(&u, &u) == 0); unsigned before = pages_used;
        a = map_args(4 * PAGE_SIZE, PROT_READ | PROT_WRITE);
        alloc_fail = failure; int32_t r = ua_mmap(&u, &a); alloc_fail = -1;
        if (r < 0) CHECK(!u.extents && !u.backing && !u.as.tables && pages_used == before);
        else CHECK(r == CIUKI_MMAP_BASE);
        ua_destroy(&u); CHECK(pages_used == base_pages && heap_blocks == base_heap);
    }
    CHECK(ua_init(&u, &u) == 0); a = map_args(3 * PAGE_SIZE, PROT_NONE);
    CHECK(ua_mmap(&u, &a) == CIUKI_MMAP_BASE);
    for (int failure = 0; failure < 5; failure++) {
        unsigned before = pages_used;
        alloc_fail = failure; int r = ua_mprotect(&u, CIUKI_MMAP_BASE + PAGE_SIZE, PAGE_SIZE, PROT_READ | PROT_WRITE); alloc_fail = -1;
        if (r) CHECK(r == -ENOMEM && u.extents == 1 && !u.backing && pages_used == before);
        else { CHECK(u.extents == 3); break; }
    }
    ua_destroy(&u);
    CHECK(ua_init(&u, &u) == 0); a = map_args(3 * PAGE_SIZE, PROT_NONE);
    CHECK(ua_mmap(&u, &a) == CIUKI_MMAP_BASE);
    for (unsigned i = 1; i < CIUKI_MAPPING_MAX; i++) { a = map_args(PAGE_SIZE, PROT_NONE); CHECK(ua_mmap(&u, &a) > 0); }
    CHECK(ua_mmap(&u, &a) == -ENOMEM);
    CHECK(ua_munmap(&u, CIUKI_MMAP_BASE + PAGE_SIZE, PAGE_SIZE) == -ENOMEM && u.arena_extents == CIUKI_MAPPING_MAX);
    /* Removing a complete extent makes the middle split fit exactly. */
    CHECK(ua_munmap(&u, CIUKI_MMAP_BASE + 3 * PAGE_SIZE, PAGE_SIZE) == 0);
    CHECK(ua_munmap(&u, CIUKI_MMAP_BASE + PAGE_SIZE, PAGE_SIZE) == 0 && u.arena_extents == CIUKI_MAPPING_MAX);
    ua_destroy(&u);
    CHECK(ua_init(&u, &u) == 0); u.heap_base = u.brk = CIUKI_IMAGE_BASE + 3 * PAGE_SIZE;
    CHECK(ua_brk(&u, 0) == (int32_t)u.heap_base);
    CHECK(ua_brk(&u, u.heap_base + PAGE_SIZE + 9) == (int32_t)(u.heap_base + PAGE_SIZE + 9));
    put_word(&u, u.heap_base, 123); put_word(&u, u.heap_base + PAGE_SIZE, UINT32_MAX);
    CHECK(ua_brk(&u, u.heap_base + 7) == (int32_t)(u.heap_base + 7));
    CHECK(ua_brk(&u, u.heap_base + PAGE_SIZE + 9) > 0);
    CHECK(get_word(&u, u.heap_base) == 123 && get_word(&u, u.heap_base + PAGE_SIZE) == 0);
    unsigned before = pages_used; uint32_t old = u.brk;
    alloc_fail = 0; CHECK(ua_brk(&u, u.brk + 2 * PAGE_SIZE) == -ENOMEM); alloc_fail = -1;
    CHECK(u.brk == old && pages_used == before);
    CHECK(ua_brk(&u, CIUKI_HEAP_LIMIT) == -EINVAL);
    ua_destroy(&u); CHECK(pages_used == base_pages && heap_blocks == base_heap);
    puts("proc arena: first-fit/hints, 16 protections, pins, splits/holes, limits, brk, allocation rollback PASS");
}
static void test_stack(void)
{
    struct proc_strings *s = proc_strings_new(); CHECK(s);
    CHECK(proc_strings_add(s, "program", 8, false) == 0);
    CHECK(proc_strings_add(s, "hello", 6, false) == 0);
    CHECK(proc_strings_add(s, "A=B", 4, true) == 0);
    struct uaddr u; CHECK(ua_init(&u, &u) == 0);
    CHECK(ua_map_at(&u, CIUKI_MAIN_STACK_BASE, CIUKI_THREAD_STACK_DEFAULT, PROT_READ | PROT_WRITE,
                     PROT_READ | PROT_WRITE, UA_STACK, 1) == 0);
    uint32_t esp; CHECK(proc_stack_build(&u, s, CIUKI_IMAGE_BASE, CIUKI_MMAP_BASE, &esp) == 0);
    CHECK(!(esp & 3) && get_word(&u, esp) == 2);
    CHECK(get_word(&u, esp + 3 * 4) == 0 && get_word(&u, esp + 5 * 4) == 0);
    char txt[8]; CHECK(ua_read(&u, txt, get_word(&u, esp + 4), 8) == 0 && !strcmp(txt, "program"));
    const uint32_t aux[] = { AT_PAGESZ, CIUKI_PAGE_SIZE, AT_ENTRY, CIUKI_IMAGE_BASE,
        AT_CIUKI_TLS, CIUKI_MMAP_BASE, AT_CIUKI_TLS_SIZE, CIUKI_TLS_SIZE, AT_CIUKI_ABI, CIUKI_ABI_VERSION, AT_NULL, 0 };
    for (unsigned i = 0; i < 12; i++) CHECK(get_word(&u, esp + (6 + i) * 4) == aux[i]);
    proc_strings_free(s);
    s = proc_strings_new(); CHECK(s);
    for (unsigned i = 0; i < CIUKI_ARGV_MAX; i++) CHECK(proc_strings_add(s, "", 1, false) == 0);
    CHECK(proc_strings_add(s, "", 1, false) == -E2BIG); proc_strings_free(s);
    s = proc_strings_new(); CHECK(s);
    for (unsigned i = 0; i < CIUKI_ENVP_MAX; i++) CHECK(proc_strings_add(s, "", 1, true) == 0);
    CHECK(proc_strings_add(s, "", 1, true) == -E2BIG); proc_strings_free(s);
    char *large = malloc(CIUKI_ARG_MAX); CHECK(large); memset(large, 'x', CIUKI_ARG_MAX);
    uint32_t max = CIUKI_ARG_MAX - 16 * 4; large[max - 1] = 0;
    s = proc_strings_new(); CHECK(proc_strings_add(s, large, max, false) == 0);
    CHECK(proc_stack_build(&u, s, CIUKI_IMAGE_BASE, CIUKI_MMAP_BASE, &esp) == 0 && esp == CIUKI_MAIN_STACK_LIMIT - CIUKI_ARG_MAX);
    proc_strings_free(s); large[max - 1] = 'x'; large[max] = 0;
    s = proc_strings_new(); CHECK(proc_strings_add(s, large, max + 1, false) == -E2BIG); proc_strings_free(s);
    free(large); ua_destroy(&u);
    puts("proc stack: argc/argv/envp/auxv, alignment, counts, exact ARG_MAX/one-over PASS");
}
static void test_queue(void)
{
    struct uaddr u; CHECK(ua_init(&u, &u) == 0);
    struct ciuki_mmap_args a = map_args(PAGE_SIZE, PROT_READ | PROT_WRITE);
    CHECK(ua_mmap(&u, &a) == CIUKI_MMAP_BASE);
    struct ww_key key; CHECK(ww_bind(&u, CIUKI_MMAP_BASE, &key) == 0);
    CHECK(ww_bind(&u, CIUKI_MMAP_BASE + 1, &key) == -EINVAL);
    CHECK(ww_bind(&u, CIUKI_MMAP_LIMIT, &key) == -EFAULT);
    struct ww_waiter w[3] = { 0 };
    CHECK(ww_enqueue(&w[0], &key, 0, 7, 8) == -EAGAIN && !w[0].queued);
    CHECK(ww_wake(&key, 3) == 0); /* signal before enqueue saves no credit */
    for (unsigned i = 0; i < 3; i++) CHECK(ww_enqueue(&w[i], &key, 0, 7, 7) == 0);
    CHECK(ww_wake(&key, 0) == 0); CHECK(ww_wake(&key, 1) == 1 && !w[0].queued && w[1].queued);
    CHECK(ua_munmap(&u, CIUKI_MMAP_BASE, PAGE_SIZE) == 0);
    CHECK(w[1].result == -ECANCELED && w[2].result == -ECANCELED && !w[2].queued);
    CHECK(ua_mmap(&u, &a) == CIUKI_MMAP_BASE);
    struct ww_key fresh; CHECK(ww_bind(&u, CIUKI_MMAP_BASE, &fresh) == 0 && key.generation != fresh.generation);
    CHECK(ww_enqueue(&w[0], &fresh, 0, 0, 0) == 0);
    CHECK(ww_wake(&key, 1) == 0 && w[0].queued); CHECK(ww_wake(&fresh, 1) == 1);
    CHECK(ww_enqueue(&w[1], &fresh, 0, 0, 0) == 0); ww_interrupt(&w[1], -EINTR); CHECK(w[1].result == -EINTR);
    struct ciuki_timespec time; g_ticks = 100; proc_clock_seed(1700000000, 100);
    CHECK(proc_clock_now(CLOCK_REALTIME, &time) == 0 && time.tv_sec == 1700000000 && !time.tv_nsec);
    g_ticks = 120; time = (struct ciuki_timespec){ .tv_sec = 0, .tv_nsec = 120000001 };
    CHECK(!proc_deadline_passed(&time, CLOCK_MONOTONIC)); g_ticks++; CHECK(proc_deadline_passed(&time, CLOCK_MONOTONIC));
    time = (struct ciuki_timespec){ .tv_sec = INT64_MAX }; CHECK(!proc_deadline_passed(&time, CLOCK_REALTIME));
    /* Reseeding wakes only queued REALTIME deadlines, including another
     * thread's wait; ordinary words and MONOTONIC deadlines stay blocked. */
    struct task clock_tasks[3] = {{.state=T_BLOCKED},{.state=T_BLOCKED},{.state=T_BLOCKED}};
    for (unsigned i=0;i<3;i++) CHECK(!ww_enqueue(&w[i],&fresh,&clock_tasks[i],0,0));
    w[0].realtime=true; g_need_resched=false;
    proc_clock_seed(1700000001,g_ticks);
    CHECK(clock_tasks[0].state==T_READY && clock_tasks[1].state==T_BLOCKED && clock_tasks[2].state==T_BLOCKED && g_need_resched);
    CHECK(w[0].queued && ww_wake(&fresh,3)==3);
    g_need_resched=false;
    ua_destroy(&u);
    puts("proc waits: mismatch, FIFO, no credits, unmap/reuse generation, EINTR, deadlines PASS");
}
static struct process *parent_process;
static struct task controller;
static struct proc_thread *make_process(struct process *parent, struct process **out)
{
    struct ciuki_file file = fixture_file(); struct proc_strings *s = proc_strings_new();
    CHECK(s && proc_strings_add(s, "test", 5, false) == 0);
    CHECK(proc_spawn_file(parent, &file, s, 0, 0, 0, 0, out) > 0);
    proc_strings_free(s);
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) { struct proc_thread *t = proc_thread_slot(i); if (t && t->process == *out) return t; }
    CHECK(false); return 0;
}
static unsigned object_refs[4];
struct test_object { struct proc_object object; unsigned id; };
static void obj_retain(struct proc_object *o) { struct test_object *t = (struct test_object *)o; object_refs[t->id]++; }
static void obj_release(struct proc_object *o) { struct test_object *t = (struct test_object *)o; CHECK(object_refs[t->id]); object_refs[t->id]--; }
static void stop_collect(struct process *p) { g_current = &controller; proc_stop(p, 37, 0); proc_collect(); }
static void schedule_timeout(void) { }
static void schedule_wake(void) { struct proc_thread *t = proc_thread_for(g_current); CHECK(ww_wake(&t->word_wait.key, 1) == 1); }
static void schedule_cancel(void) { CHECK(ua_munmap(proc_current()->memory, CIUKI_MMAP_BASE + PAGE_SIZE, PAGE_SIZE) == 0); }
static unsigned deadline_turns, deadline_mode;
static uint64_t deadline_start, deadline_armed;
static void schedule_deadline(void)
{
    deadline_turns++;
    deadline_armed = g_current->wake_tick;
    CHECK(deadline_armed);
    if (deadline_mode && deadline_turns == 1) {
        if (deadline_mode == 3) { schedule_wake(); return; } /* wake before a distant timeout */
        proc_clock_seed(deadline_mode == 1 ? 1700000010 : 1699999990, g_ticks);
        CHECK(g_current->state == T_READY); /* clock changes notify the sleeping waiter */
        return;
    }
    CHECK(deadline_armed >= g_ticks);
    g_ticks = deadline_armed;
}
static void test_timed_word_waits(struct process *p, uint32_t word)
{
    /* Same production WAIT_WORD as pthread_cond_timedwait: the watchdog's
     * 1 s and scheduler's 60 s must each cost one turn, not 1000/60000. */
    for (unsigned clock = CLOCK_REALTIME; clock <= CLOCK_MONOTONIC; clock++) {
        for (unsigned seconds = 1; seconds <= 60; seconds += 59) {
            g_ticks = 10000; proc_clock_seed(1700000000, g_ticks);
            struct ciuki_timespec deadline;
            CHECK(!proc_clock_now(clock, &deadline)); deadline.tv_sec += seconds;
            CHECK(!ua_write(p->memory, word + 16, &deadline, sizeof(deadline)));
            deadline_turns = deadline_mode = 0; deadline_start = g_ticks;
            on_schedule = schedule_deadline;
            CHECK(proc_wait_word(word, 0, word + 16, clock) == -ETIMEDOUT);
            CHECK(deadline_turns == 1 && g_ticks - deadline_start == seconds * 1000u);
            CHECK(!proc_thread_for(g_current)->word_wait.queued && !g_current->wake_tick);
        }
    }
    /* Fractional deadline rounds up; never report timeout a nanosecond early. */
    g_ticks = 10000;
    struct ciuki_timespec deadline = { .tv_sec = 10, .tv_nsec = 1000001 };
    CHECK(!ua_write(p->memory, word + 16, &deadline, sizeof(deadline)));
    deadline_turns = deadline_mode = 0;
    CHECK(proc_wait_word(word, 0, word + 16, CLOCK_MONOTONIC) == -ETIMEDOUT);
    CHECK(deadline_turns == 1 && g_ticks == 10002);
    g_ticks = 10999;
    deadline = (struct ciuki_timespec){ .tv_sec = 11, .tv_nsec = 1 };
    CHECK(!ua_write(p->memory, word + 16, &deadline, sizeof(deadline)));
    deadline_turns = 0;
    CHECK(proc_wait_word(word, 0, word + 16, CLOCK_MONOTONIC) == -ETIMEDOUT);
    CHECK(deadline_turns == 1 && g_ticks == 11001); /* borrow across the second */
    /* Realtime steps forward expire now; steps backward rearm the remaining
     * absolute interval. A clock update never dequeues a word or loses a wake. */
    for (deadline_mode = 1; deadline_mode <= 2; deadline_mode++) {
        g_ticks = 10000; proc_clock_seed(1700000000, g_ticks);
        deadline = (struct ciuki_timespec){ .tv_sec = 1700000001 };
        CHECK(!ua_write(p->memory, word + 16, &deadline, sizeof(deadline)));
        deadline_turns = 0;
        CHECK(proc_wait_word(word, 0, word + 16, CLOCK_REALTIME) == -ETIMEDOUT);
        CHECK(deadline_turns == deadline_mode);
        CHECK(g_ticks == (deadline_mode == 1 ? 10001u : 21001u));
    }
    /* Saturating conversion retains very large valid deadlines. A real
     * signal wakes promptly, with no periodic retry or overflowing product. */
    g_ticks = 10000; deadline_start = g_ticks;
    deadline = (struct ciuki_timespec){ .tv_sec = INT64_MAX, .tv_nsec = 999999999 };
    CHECK(!ua_write(p->memory, word + 16, &deadline, sizeof(deadline)));
    deadline_turns = 0; deadline_mode = 3;
    CHECK(!proc_wait_word(word, 0, word + 16, CLOCK_MONOTONIC));
    CHECK(deadline_turns == 1 && deadline_armed - deadline_start == (1ull << 62));
    proc_clock_seed(INT64_MIN,g_ticks); deadline_start=g_ticks; deadline_turns=0;
    CHECK(!proc_wait_word(word, 0, word + 16, CLOCK_REALTIME));
    CHECK(deadline_turns == 1 && deadline_armed-deadline_start == (1ull << 62));
    proc_clock_seed(1700000000,g_ticks);
    on_schedule = NULL; deadline_mode = 0;
    puts("fx-idle43 timed waits: 1s 1000->1 turns, 60s 60000->1; realtime steps, fractional ceil and distant wake PASS");
}
static void test_processes(void)
{
    proc_init(); g_current = &controller;
    struct proc_thread *parent_thread = make_process(proc_supervisor(), &parent_process);
    struct process *p = parent_process;
    struct test_object objects[4];
    for (unsigned i = 0; i < 4; i++) { objects[i] = (struct test_object){ .object = { obj_retain, obj_release, true }, .id = i }; object_refs[i] = 1; p->fds[i].object = &objects[i].object; }
    p->fds[3].flags = FD_CLOEXEC;
    struct process *child; CHECK(proc_prepare(p, &child) == 0);
    struct ciuki_spawn_fd fds[] = { { 0, 1 }, { 1, 0 }, { -1, 2 } };
    CHECK(proc_inherit(child, p, fds, 3) == 0);
    CHECK(child->fds[0].object == &objects[1].object && child->fds[1].object == &objects[0].object && !child->fds[2].object && !child->fds[3].object);
    CHECK(object_refs[0] == 2 && object_refs[1] == 2 && object_refs[2] == 1); proc_discard(child);
    CHECK(proc_prepare(p, &child) == 0); fds[0].source = 3; CHECK(proc_inherit(child, p, fds, 1) == -EBADF);
    fds[0].source = 1; objects[1].object.inheritable = false; CHECK(proc_inherit(child, p, fds, 1) == -EPERM); objects[1].object.inheritable = true;
    fds[1].target = fds[0].target; CHECK(proc_inherit(child, p, fds, 2) == -EINVAL); proc_discard(child);
    struct proc_ledger baseline; proc_snapshot(&baseline); unsigned baseline_pages = pages_used, baseline_heap = heap_blocks;
    uint32_t last_pid = 0, last_tid = 0;
    for (unsigned cycle = 0; cycle < 100; cycle++) {
        struct proc_thread *ct = make_process(p, &child);
        CHECK(child->pid > last_pid && ct->tid > last_tid); last_pid = child->pid; last_tid = ct->tid;
        CHECK(child->ppid == p->pid && child->pgid == p->pgid && child->fds[2].object == p->fds[2].object && !child->fds[3].object);
        CHECK(child->memory->as.pd_phys != p->memory->as.pd_phys);
        put_word(p->memory, CIUKI_IMAGE_BASE + PAGE_SIZE, 0x12345678);
        CHECK(get_word(child->memory, CIUKI_IMAGE_BASE + PAGE_SIZE) == 0x71717171);
        struct process *found = 0; CHECK(proc_wait_select(p, (int32_t)child->pid, &found) == 0);
        g_current = parent_thread->task; g_current->state = T_RUNNING;
        CHECK(proc_waitpid((int32_t)child->pid, 0, WNOHANG) == 0);
        g_current = &controller;
        if (cycle & 1) { ct->task->fault_vector = 14; ct->task->fault_cr2 = 0; task_kill(ct->task, EXIT_FAULT_BASE + 14); }
        else proc_stop(child, 37, 0);
        CHECK(child->state == PROC_STOPPING); proc_collect();
        CHECK(child->state == PROC_ZOMBIE && !child->memory && !child->fds && !child->threads);
        CHECK(child->status == ((cycle & 1) ? SIGSEGV : 9472));
        g_current = parent_thread->task;
        CHECK(proc_waitpid((int32_t)child->pid, CIUKI_IMAGE_BASE, 0) == -EFAULT);
        uint32_t pid = child->pid;
        CHECK(proc_waitpid((int32_t)pid, CIUKI_IMAGE_BASE + PAGE_SIZE, 0) == (int32_t)pid);
        CHECK(proc_waitpid((int32_t)pid, 0, 0) == -ECHILD);
        CHECK(proc_reap(p, child) == -ECHILD);
        g_current = &controller;
        struct proc_ledger after; proc_snapshot(&after);
        CHECK(!memcmp(&baseline, &after, sizeof(after)) && pages_used == baseline_pages && heap_blocks == baseline_heap);
    }
    printf("proc cycles=100 pages=%u/%u heap_blocks=%u/%u processes=%u threads=%u zombies=%u handles=%u maps=%u backing=%u tables=%u leaked=0\n",
        baseline_pages, pages_used, baseline_heap, heap_blocks, baseline.processes, baseline.threads, baseline.zombies, baseline.handles, baseline.extents, baseline.backing, baseline.tables);

    /* Full production blocking paths under controlled schedules. */
    g_current = parent_thread->task; g_current->state = T_RUNNING;
    struct ciuki_mmap_args a = map_args(PAGE_SIZE, PROT_READ | PROT_WRITE);
    CHECK(ua_mmap(p->memory, &a) == CIUKI_MMAP_BASE + PAGE_SIZE);
    uint32_t word = CIUKI_MMAP_BASE + PAGE_SIZE;
    CHECK(proc_wait_word(word, 1, 0, CLOCK_MONOTONIC) == -EAGAIN);
    on_schedule = schedule_wake; CHECK(proc_wait_word(word, 0, 0, CLOCK_MONOTONIC) == 0);
    struct ciuki_timespec deadline = { .tv_sec = (int64_t)(g_ticks / 1000), .tv_nsec = (int32_t)(g_ticks % 1000) * 1000000 + 2000000 };
    if (deadline.tv_nsec >= 1000000000) { deadline.tv_sec++; deadline.tv_nsec -= 1000000000; }
    CHECK(ua_write(p->memory, word + 16, &deadline, sizeof(deadline)) == 0);
    on_schedule = schedule_timeout; CHECK(proc_wait_word(word, 0, word + 16, CLOCK_MONOTONIC) == -ETIMEDOUT);
    CHECK(proc_deadline_passed(&deadline, CLOCK_MONOTONIC));
    test_timed_word_waits(p, word);
    on_schedule = schedule_cancel; CHECK(proc_wait_word(word, 0, 0, CLOCK_REALTIME) == -ECANCELED); on_schedule = 0;

    struct ciuki_thread_args args = { .size = sizeof(args), .entry = CIUKI_IMAGE_BASE,
        .return_trampoline = CIUKI_IMAGE_BASE + 1, .stack_bytes = CIUKI_THREAD_STACK_MIN, .argument = 0x1234 };
    uint32_t args_va = CIUKI_IMAGE_BASE + PAGE_SIZE + 128;
    CHECK(ua_write(p->memory, args_va, &args, sizeof(args)) == 0);
    int tid = proc_thread_create(args_va); CHECK(tid > 0);
    struct proc_thread *t = proc_thread_find(p, (uint32_t)tid); CHECK(t && t->tls != parent_thread->tls);
    /* fx-q3fps4: proc_thread_for reads the task's published thread, the scan's answer */
    CHECK(proc_thread_for(t->task) == t && t->task->proc_thread == t && proc_thread_for(parent_thread->task) == parent_thread);
    CHECK(!proc_thread_for(&controller) && !proc_thread_for(0));
    { struct task forged = {0}; forged.proc_thread = t; CHECK(!proc_thread_for(&forged)); }   /* names another task */
    CHECK(get_word(p->memory, t->tls) == t->tls && get_word(p->memory, t->tls + 4) == t->tid);
    CHECK(get_word(p->memory, t->task->saved_esp) == args.return_trampoline && get_word(p->memory, t->task->saved_esp + 4) == args.argument);
    CHECK(ua_munmap(p->memory, t->stack_base, PAGE_SIZE) == -EBUSY);
    CHECK(ua_mprotect(p->memory, t->tls, PAGE_SIZE, PROT_READ) == -EBUSY);
    CHECK(proc_tls_set(t->tls, CIUKI_TLS_SIZE) == -EBUSY);
    CHECK(proc_thread_join(parent_thread->tid, 0) == -EDEADLK);
    t->joiner = parent_thread; CHECK(proc_thread_detach(t->tid) == -EINVAL); t->joiner = 0;
    parent_thread->interrupted = true;
    CHECK(proc_thread_join(t->tid, args_va) == -EINTR && !t->joiner);
    parent_thread->interrupted = false;
    t->value = 0xfeedbeef; t->exiting = true; task_kill(t->task, 0);
    g_current = &controller; proc_collect(); CHECK(t->retained && !t->task && !t->tls && p->state == PROC_LIVE);
    g_current = parent_thread->task;
    CHECK(proc_thread_join((uint32_t)tid, CIUKI_IMAGE_BASE) == -EFAULT);
    CHECK(proc_thread_join((uint32_t)tid, args_va) == 0 && get_word(p->memory, args_va) == 0xfeedbeef);
    CHECK(proc_thread_join((uint32_t)tid, 0) == -ESRCH);
    a = map_args(2 * PAGE_SIZE, PROT_READ | PROT_WRITE); int32_t tls = ua_mmap(p->memory, &a); CHECK(tls > 0);
    CHECK(proc_tls_set((uint32_t)tls + 4, CIUKI_TLS_SIZE) == 0 && tls_base == (uint32_t)tls + 4);
    CHECK(ua_munmap(p->memory, (uint32_t)tls, PAGE_SIZE) == -EBUSY);
    CHECK(proc_tls_set((uint32_t)tls + 1, CIUKI_TLS_SIZE) == -EINVAL);
    parent_thread->in_handler = true; CHECK(proc_tls_set((uint32_t)tls, CIUKI_TLS_SIZE) == -EBUSY); parent_thread->in_handler = false;
    CHECK(proc_strings_copy((struct proc_strings[1]){{0}}, 0, 0) == -EINVAL);
    struct proc_strings *s = proc_strings_new(); CHECK(proc_strings_copy(s, CIUKI_MMAP_LIMIT, 0) == -EFAULT); proc_strings_free(s);
    g_current = &controller;
    /* Adoption of both live children and zombies; PID 1 reaps automatically. */
    struct process *orphan; make_process(p, &child); make_process(child, &orphan);
    uint32_t orphan_pid = orphan->pid; stop_collect(child); CHECK(orphan->ppid == 1);
    CHECK(proc_reap(p, child) == 0); stop_collect(orphan); CHECK(!proc_find(orphan_pid));
    struct process *second; make_process(p, &child); make_process(p, &second);
    stop_collect(second); stop_collect(child);
    struct process *selected = 0;
    CHECK(proc_wait_select(p, -1, &selected) == (int)child->pid && selected == child);
    CHECK(proc_reap(p, child) == 0);
    CHECK(proc_wait_select(p, -1, &selected) == (int)second->pid && selected == second);
    CHECK(proc_reap(p, second) == 0);
    p->actions[SIGCHLD].handler = SIG_IGN;
    make_process(p, &child); uint32_t ignored_pid = child->pid; stop_collect(child);
    CHECK(!proc_find(ignored_pid) && proc_wait_select(p, -1, &selected) == -ECHILD);
    p->actions[SIGCHLD].handler = SIG_DFL;
    struct proc_thread *last = make_process(p, &child), *detached;
    CHECK(proc_thread_prepare(child, CIUKI_IMAGE_BASE, 0, CIUKI_IMAGE_BASE, CIUKI_THREAD_STACK_MIN,
        CIUKI_THREAD_DETACHED, 0, false, &detached) == 0);
    uint32_t detached_tid = detached->tid; task_start(detached->task);
    CHECK(proc_thread_for(detached->task) == detached);   /* fx-q3fps4 */
    detached->exiting = true; task_kill(detached->task, 0); proc_collect();
    CHECK(!proc_thread_find(child, detached_tid) && child->live_threads == 1);
    g_current = last->task; g_current->state = T_RUNNING;
    expect_exit = true;
    if (!setjmp(exited)) proc_thread_exit(0x12345678);
    expect_exit = false; g_current = &controller; proc_collect();
    CHECK(child->state == PROC_ZOMBIE && child->status == 0 && !child->threads);
    CHECK(proc_reap(p, child) == 0);
    last = make_process(p, &child);
    last->in_syscall = true;
    last->task->state = T_BLOCKED;
    proc_stop(child, 37, 0);
    CHECK(last->task->state == T_READY && child->state == PROC_STOPPING);
    proc_collect(); CHECK(child->memory && child->state == PROC_STOPPING);
    last->in_syscall = false;
    task_kill(last->task, 37); proc_collect();
    CHECK(child->state == PROC_ZOMBIE && child->status == 9472);
    CHECK(proc_reap(p, child) == 0);
    uint32_t parent_pid = p->pid; stop_collect(p); CHECK(!proc_find(parent_pid));
    for (unsigned i = 0; i < 4; i++) CHECK(!object_refs[i]);
    puts("proc lifecycle: inheritance, snapshots, fault status, wait copyout/reap, adoption, threads/TLS/join PASS");
}
static void test_creation_failure(void)
{
    g_current = &controller;
    struct process *p; make_process(proc_supervisor(), &p);
    struct proc_strings *s = proc_strings_new(); CHECK(s && proc_strings_add(s, "test", 5, false) == 0);
    struct ciuki_file file = fixture_file(); unsigned base_pages = pages_used, base_heap = heap_blocks;
    struct proc_ledger base; proc_snapshot(&base); unsigned successes = 0;
    for (int failure = 0; failure < 285; failure++) {
        struct process *child = 0;
        alloc_fail = failure; int r = proc_spawn_file(p, &file, s, 0, 0, 0, 0, &child); alloc_fail = -1;
        if (r > 0) { successes++; stop_collect(child); CHECK(proc_reap(p, child) == 0); }
        else CHECK(r == -ENOMEM);
        struct proc_ledger now; proc_snapshot(&now);
        CHECK(!memcmp(&base, &now, sizeof(now)) && pages_used == base_pages && heap_blocks == base_heap);
    }
    CHECK(successes); proc_strings_free(s); stop_collect(p);
    puts("proc spawn: allocation failure at every preparation stage, no publication/leaks PASS");
}
static jmp_buf canceled_spawn;
static bool cancel_during_open, cancel_during_read, corrupt_snapshot;
static unsigned snapshots_closed;
static void snapshot_close(void *cookie) { (void)cookie; snapshots_closed++; }
static int snapshot_read(void *cookie, uint32_t off, void *dst, uint32_t bytes)
{
    if (cancel_during_read && off >= PAGE_SIZE) {
        task_kill(g_current, 37);
        longjmp(canceled_spawn, 1);
    }
    return fixture_read(cookie, off, dst, bytes);
}
static unsigned child_cwd_calls;
/* files_test.c links the real POSIX path view (posixpath.c). */
#ifndef PROC_TEST_REAL_POSIXPATH
int px_chdir(struct process *p,const char *path)
{
    CHECK(p!=proc_current() && !p->published && p->state==PROC_PREPARING);
    child_cwd_calls++;
    if(!strcmp(path,"/missing"))return -ENOENT;
    if(!strcmp(path,"/denied"))return -EACCES;
    CHECK(!strcmp(path,"/other folder") || !strcmp(path,"/mnt/d/work"));
    p->cwd=!strcmp(path,"/other folder") ? (void *)0x1234 : (void *)0x5678;
    return 0;
}
#endif
static int snapshot_open(void *cwd, const char *path, struct ciuki_file *file)
{
    (void)cwd; CHECK(!strcmp(path, "/fixture"));
    *file = fixture_file(); file->close = snapshot_close; file->read = snapshot_read;
    if (corrupt_snapshot) eh()->type = 3;
    if (cancel_during_open) { task_kill(g_current, 37); longjmp(canceled_spawn, 1); }
    /* The loader must use its argument snapshot, not this changed parent. */
    CHECK(ua_write(proc_current()->memory, CIUKI_IMAGE_BASE + PAGE_SIZE + 320, "changed", 8) == 0);
    return 0;
}
static const struct ciuki_file_ops snapshot_ops = { .open = snapshot_open };
static uint32_t prepare_spawn_args(struct process *p)
{
    uint32_t base = CIUKI_IMAGE_BASE + PAGE_SIZE;
    struct ciuki_spawn_args args = { .size = sizeof(args), .path = base + 256, .argv = base + 512 };
    uint32_t vector[2] = { base + 320, 0 };
    CHECK(ua_write(p->memory, base + 128, &args, sizeof(args)) == 0);
    CHECK(ua_write(p->memory, base + 256, "/fixture", 9) == 0);
    CHECK(ua_write(p->memory, base + 320, "program", 8) == 0);
    CHECK(ua_write(p->memory, base + 512, vector, sizeof(vector)) == 0);
    return base + 128;
}
static void test_spawn_syscall(void)
{
    struct process *p; struct proc_thread *pt = make_process(proc_supervisor(), &p);
    g_current = pt->task; g_current->state = T_RUNNING;
    proc_set_file_ops(&snapshot_ops);
    p->actions[SIGUSR1].handler = CIUKI_IMAGE_BASE;
    p->actions[SIGUSR2].handler = SIG_IGN;
    pt->mask = CIUKI_SIGBIT(SIGUSR1);
    unsigned baseline_pages = pages_used, baseline_heap = heap_blocks;
    uint32_t args = prepare_spawn_args(p);
    unsigned closed = snapshots_closed;
    int pid = proc_spawn(args); CHECK(pid > 0 && snapshots_closed == closed + 1);
    struct process *child = proc_find((uint32_t)pid); CHECK(child);
    CHECK(!child->actions[SIGUSR1].handler && child->actions[SIGUSR2].handler == SIG_IGN && !child->pending);
    struct proc_thread *ct = 0;
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) if (proc_thread_slot(i) && proc_thread_slot(i)->process == child) ct = proc_thread_slot(i);
    CHECK(ct && ct->mask == pt->mask);
    char arg[8]; CHECK(ua_read(child->memory, arg, get_word(child->memory, ct->task->saved_esp + 4), sizeof(arg)) == 0);
    CHECK(!strcmp(arg, "program"));
    CHECK(!strcmp(child->name, "fixture") && child->start_tick == g_ticks); /* f2-33: path basename */
    stop_collect(child); CHECK(proc_reap(p, child) == 0);
    g_current = pt->task;
    CHECK(pages_used == baseline_pages && heap_blocks == baseline_heap);
    for(unsigned k=0;k<4;k++) {
        args=prepare_spawn_args(p);uint32_t base=CIUKI_IMAGE_BASE+PAGE_SIZE;
        struct ciuki_spawn_cwd_args extended;
        CHECK(!ua_read(p->memory,&extended.spawn,args,sizeof(extended.spawn)));
        extended.spawn.size=sizeof(extended);extended.cwd=base+800;
        const char *dirs[]={"/other folder","/mnt/d/work","/missing","/denied"};
        CHECK(!ua_write(p->memory,extended.cwd,dirs[k],strlen(dirs[k])+1));
        CHECK(!ua_write(p->memory,args,&extended,sizeof(extended)));
        unsigned before=child_cwd_calls;int launched=proc_spawn(args);
        CHECK(child_cwd_calls==before+1 && !p->cwd);
        if(k<2) {struct process *c=proc_find((uint32_t)launched);CHECK(c && c->cwd==(k ? (void *)0x5678 : (void *)0x1234));stop_collect(c);CHECK(!proc_reap(p,c));}
        else CHECK(launched==(k==2 ? -ENOENT : -EACCES));
        g_current=pt->task;CHECK(pages_used==baseline_pages && heap_blocks==baseline_heap);
    }
    args = prepare_spawn_args(p); corrupt_snapshot = true;
    CHECK(proc_spawn(args) == -ENOEXEC); corrupt_snapshot = false;
    CHECK(!pt->operation && !pt->cleanup && pages_used == baseline_pages && heap_blocks == baseline_heap);
    put_word(p->memory, args + offsetof(struct ciuki_spawn_args, argv), CIUKI_MMAP_LIMIT);
    CHECK(proc_spawn(args) == -EFAULT && pages_used == baseline_pages && heap_blocks == baseline_heap);
    args = prepare_spawn_args(p);
    put_word(p->memory, args + offsetof(struct ciuki_spawn_args, reserved), 1);
    CHECK(proc_spawn(args) == -EINVAL);
    args = prepare_spawn_args(p);
    uint32_t data = CIUKI_IMAGE_BASE + PAGE_SIZE;
    for (unsigned i = 0; i <= CIUKI_ARGV_MAX; i++) put_word(p->memory, data + 1024 + i * 4, data + 320);
    put_word(p->memory, args + offsetof(struct ciuki_spawn_args, argv), data + 1024);
    CHECK(proc_spawn(args) == -E2BIG && pages_used == baseline_pages && heap_blocks == baseline_heap);
    args = prepare_spawn_args(p);
    put_word(p->memory, args + offsetof(struct ciuki_spawn_args, argv), data + 2 * PAGE_SIZE - 2);
    CHECK(proc_spawn(args) == -EFAULT && pages_used == baseline_pages && heap_blocks == baseline_heap);
    args = prepare_spawn_args(p);
    struct ciuki_spawn_fd duplicate[2] = { { -1, 0 }, { -1, 0 } };
    CHECK(ua_write(p->memory, data + 768, duplicate, sizeof(duplicate)) == 0);
    put_word(p->memory, args + offsetof(struct ciuki_spawn_args, fd_list), data + 768);
    put_word(p->memory, args + offsetof(struct ciuki_spawn_args, fd_count), 2);
    CHECK(proc_spawn(args) == -EINVAL && pages_used == baseline_pages && heap_blocks == baseline_heap);
    stop_collect(p);
    for (unsigned stage = 0; stage < 2; stage++) {
        pt = make_process(proc_supervisor(), &p);
        g_current = pt->task; g_current->state = T_RUNNING;
        args = prepare_spawn_args(p); closed = snapshots_closed;
        cancel_during_open = stage == 0; cancel_during_read = stage == 1;
        if (!setjmp(canceled_spawn)) { (void)proc_spawn(args); CHECK(false); }
        cancel_during_open = cancel_during_read = false;
        g_current = &controller; proc_collect();
        CHECK(snapshots_closed == closed + 1 && !pages_used && heap_blocks == 1);
    }
    proc_set_file_ops(0);
    puts("proc syscall: argv/signal snapshots, vector bounds/straddles, fd validation, cancellation during open/read PASS");
}
static void test_limits(void)
{
    struct process *ps[CIUKI_PROCESS_MAX] = { 0 };
    unsigned base_pages = pages_used, base_heap = heap_blocks;
    for (unsigned i = 1; i < CIUKI_PROCESS_MAX; i++) CHECK(proc_prepare(proc_supervisor(), &ps[i]) == 0);
    struct process *extra = 0; CHECK(proc_prepare(proc_supervisor(), &extra) == -EAGAIN);
    for (unsigned i = 1; i < CIUKI_PROCESS_MAX; i++) proc_discard(ps[i]);
    CHECK(pages_used == base_pages && heap_blocks == base_heap);
    unsigned n = 0;
    for (unsigned i = 0; i < CIUKI_THREAD_MAX / CIUKI_PROCESS_THREAD_MAX; i++) {
        CHECK(proc_prepare(proc_supervisor(), &ps[i]) == 0);
        for (unsigned j = 0; j < CIUKI_PROCESS_THREAD_MAX; j++) {
            struct proc_thread *t;
            CHECK(proc_thread_prepare(ps[i], CIUKI_IMAGE_BASE, 0, CIUKI_IMAGE_BASE,
                CIUKI_THREAD_STACK_MIN, 0, 0, false, &t) == 0); n++;
        }
        struct proc_thread *t; CHECK(proc_thread_prepare(ps[i], CIUKI_IMAGE_BASE, 0, CIUKI_IMAGE_BASE,
            CIUKI_THREAD_STACK_MIN, 0, 0, false, &t) == -EAGAIN);
    }
    CHECK(n == CIUKI_THREAD_MAX);
    CHECK(proc_prepare(proc_supervisor(), &extra) == 0);
    struct proc_thread *t; CHECK(proc_thread_prepare(extra, CIUKI_IMAGE_BASE, 0, CIUKI_IMAGE_BASE,
        CIUKI_THREAD_STACK_MIN, 0, 0, false, &t) == -EAGAIN); proc_discard(extra);
    for (unsigned i = 0; i < CIUKI_THREAD_MAX / CIUKI_PROCESS_THREAD_MAX; i++) proc_discard(ps[i]);
    CHECK(pages_used == base_pages && heap_blocks == base_heap);
    /* fx-desk-threads (img27 "Startup programs unavailable - No more
     * processes (11)"): the desktop's login census is its UI thread, fifteen
     * persistent workers and the startup worker (17). The per-process bound
     * leaves room for that set plus on-demand jobs: a desktop-sized process
     * holds 17 threads and sixteen on-demand jobs without EAGAIN. */
    {
        struct process *desk = 0; struct proc_thread *dt[33];
        CHECK(proc_prepare(proc_supervisor(), &desk) == 0);
        for (unsigned j = 0; j < 33; j++)
            CHECK(proc_thread_prepare(desk, CIUKI_IMAGE_BASE, 0, CIUKI_IMAGE_BASE,
                CIUKI_THREAD_STACK_MIN, 0, 0, false, &dt[j]) == 0);
        CHECK(desk->threads == 33);
        proc_discard(desk);
        CHECK(pages_used == base_pages && heap_blocks == base_heap);
    }
    /* Exhaustion injection is host-local; production has no ID reset hook. */
    uint32_t saved_pid = next_pid, saved_tid = next_tid;
    next_pid = CIUKI_ID_MAX;
    CHECK(proc_prepare(proc_supervisor(), &extra) == 0 && extra->pid == CIUKI_ID_MAX);
    CHECK(proc_prepare(proc_supervisor(), &ps[0]) == -EAGAIN);
    next_tid = CIUKI_ID_MAX;
    CHECK(proc_thread_prepare(extra, CIUKI_IMAGE_BASE, 0, CIUKI_IMAGE_BASE, CIUKI_THREAD_STACK_MIN,
        0, 0, false, &t) == 0 && t->tid == CIUKI_ID_MAX);
    CHECK(proc_thread_prepare(extra, CIUKI_IMAGE_BASE, 0, CIUKI_IMAGE_BASE, CIUKI_THREAD_STACK_MIN,
        0, 0, false, &t) == -EAGAIN);
    proc_discard(extra); next_pid = saved_pid; next_tid = saved_tid;
    CHECK(pages_used == base_pages && heap_blocks == base_heap);
    puts("proc limits: 64 processes, 256 retained/live threads, 64 per process, desktop login census 33 in one process, INT32_MAX exhaustion PASS");
}
/* f2-33: record layout, ordering/accounting over a fake process set,
 * validation, truncation, and the termination authority (EPERM paths). */
static unsigned list_records(struct process *caller, uint32_t buffer, uint32_t bytes,
                             struct ciuki_proc_system *sys, struct ciuki_proc_record *out)
{
    (void)caller;
    int n = proc_list(buffer, bytes); CHECK(n >= 0);
    CHECK(ua_read(proc_current()->memory, sys, buffer, sizeof(*sys)) == 0);
    if (n) CHECK(ua_read(proc_current()->memory, out, buffer + sizeof(*sys), (uint32_t)n * sizeof(*out)) == 0);
    return (unsigned)n;
}
static const struct ciuki_proc_record *find_record(const struct ciuki_proc_record *r, unsigned n, uint32_t pid)
{
    for (unsigned i = 0; i < n; i++) if (r[i].pid == pid) return &r[i];
    return 0;
}
static void test_enumeration(void)
{
    struct process probe = { 0 };
    proc_set_name(&probe, "/Programs/tasks"); CHECK(!strcmp(probe.name, "tasks"));
    proc_set_name(&probe, "a/b/0123456789abcdefghijklmnopqrstuvwxyz"); CHECK(!strcmp(probe.name, "0123456789abcdefghijklmnopqrstu"));
    proc_set_name(&probe, "x\x01y"); CHECK(!strcmp(probe.name, "x?y"));
    proc_set_name(&probe, "/dir/"); CHECK(!probe.name[0]);
    CHECK(!strcmp(proc_supervisor()->name, "supervisor"));

    unsigned base_pages = pages_used, base_heap = heap_blocks;
    struct process *p, *child, *grand, *keeper, *other, *desk, *desk_child, *owner;
    g_ticks = 5000;
    struct proc_thread *pt = make_process(proc_supervisor(), &p);
    struct proc_thread *ct = make_process(p, &child);
    struct proc_thread *gt = make_process(child, &grand);
    struct proc_thread *kt = make_process(proc_supervisor(), &keeper); /* keeps other's zombie */
    struct ciuki_file file = fixture_file(); struct proc_strings *s = proc_strings_new();
    CHECK(s && proc_strings_add(s, "/Programs/other", sizeof("/Programs/other"), false) == 0);
    CHECK(proc_spawn_file(keeper, &file, s, 0, 0, CIUKI_SPAWN_NEW_GROUP, 0, &other) > 0);
    CHECK(proc_spawn_file(proc_supervisor(), &file, s, 0, 0, CIUKI_SPAWN_NEW_GROUP, 0, &desk) > 0);
    proc_strings_free(s);
    struct proc_thread *dt = 0;
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) if (proc_thread_slot(i) && proc_thread_slot(i)->process == desk) dt = proc_thread_slot(i);
    CHECK(dt); make_process(desk, &desk_child);
    CHECK(proc_prepare(proc_supervisor(), &owner) == 0); proc_publish(owner, 0); /* kernel controller owner */
    CHECK(!strcmp(other->name, "other") && !strcmp(child->name, "test") && other->pgid == other->pid);
    CHECK(child->pgid == p->pgid && grand->ppid == child->pid && desk_child->pgid == desk->pgid);
    p->cpu_ticks = 11; child->cpu_ticks = 22; grand->cpu_ticks = 33; other->cpu_ticks = UINT64_C(0x100000007);
    g_ticks = 9000; g_idle_ticks = 4000;

    g_current = pt->task; g_current->state = T_RUNNING;
    struct ciuki_mmap_args a = map_args(2 * PAGE_SIZE, PROT_READ | PROT_WRITE);
    int32_t mapped = ua_mmap(p->memory, &a); CHECK(mapped > 0);
    uint32_t buffer = (uint32_t)mapped;
    CHECK(proc_list(buffer, CIUKI_PROC_LIST_MIN - 1) == -EINVAL);
    CHECK(proc_list(buffer, CIUKI_PROC_LIST_MAX + 1) == -EINVAL);
    CHECK(proc_list(CIUKI_IMAGE_BASE - PAGE_SIZE, 512) == -EFAULT);
    CHECK(proc_list(buffer, 2 * PAGE_SIZE + 4) == -EFAULT);          /* straddles the mapping end */
    CHECK(proc_list(UINT32_MAX - 63, 64) == -EFAULT);
    struct ciuki_proc_system sys; struct ciuki_proc_record rec[CIUKI_PROCESS_MAX];
    uint8_t fill[2 * PAGE_SIZE]; memset(fill, 0xcc, sizeof(fill)); CHECK(ua_write(p->memory, buffer, fill, sizeof(fill)) == 0);
    CHECK(list_records(p, buffer, CIUKI_PROC_LIST_MIN, &sys, rec) == 0);
    CHECK(sys.version == CIUKI_PROC_VERSION && sys.size == sizeof(sys) && sys.records == 0 && sys.processes == 9);
    CHECK(sys.tick_hz == 1000 && sys.total_ticks == 9000 && sys.idle_ticks == 4000 && !sys.disk_read_kib && !sys.disk_write_kib);
    CHECK(sys.usable_pages == pmm_total_usable() && sys.free_pages == pmm_free_count());
    CHECK(sys.kheap_pages == 7 && sys.kheap_bytes == 1234 && sys.kheap_high_water == 5678);
    CHECK(get_word(p->memory, buffer + 64) == 0xccccccccu);           /* nothing beyond the system record */
    CHECK(list_records(p, buffer, 64 + 2 * 80 + 79, &sys, rec) == 2 && sys.processes == 9 && sys.records == 2);
    CHECK(rec[0].pid == 1 && rec[1].pid == p->pid && get_word(p->memory, buffer + 64 + 160) == 0xccccccccu);
    unsigned n = list_records(p, buffer, 2 * PAGE_SIZE, &sys, rec);
    CHECK(n == 9 && sys.records == 9 && sys.processes == 9);
    for (unsigned i = 1; i < n; i++) CHECK(rec[i].pid > rec[i - 1].pid);
    for (unsigned i = 0; i < n; i++) CHECK(rec[i].version == CIUKI_PROC_VERSION && rec[i].size == sizeof(rec[i]) && !rec[i].name[31]);
    CHECK(!strcmp(rec[0].name, "supervisor") && rec[0].ppid == 0 && rec[0].pgid == 1 && rec[0].threads == 1 && rec[0].state == CIUKI_PROC_LIVE);
    const struct ciuki_proc_record *r = find_record(rec, n, child->pid);
    CHECK(r && r->ppid == p->pid && r->pgid == p->pgid && r->threads == 1 && r->cpu_ticks == 22 && r->start_tick == 5000);
    CHECK(r->resident_pages == child->memory->backing && r->resident_pages > 0 && !strcmp(r->name, "test"));
    r = find_record(rec, n, other->pid); CHECK(r && r->cpu_ticks == UINT64_C(0x100000007) && r->pgid == other->pid && !strcmp(r->name, "other"));
    r = find_record(rec, n, owner->pid); CHECK(r && !r->threads && !r->resident_pages && !r->name[0] && r->state == CIUKI_PROC_LIVE);

    /* fx-b2acc: CIUKI_PROC_LIST_CREATORS. acc-t23 run 4588e9d9 (acc-uninstall-win32): the NSIS
     * uninstaller started its copy and ended; the copy's ppid then named the supervisor, nothing
     * said who had started it, and the desktop refused it the foreground Windows gives a process
     * "started by the foreground process". The creation-time ancestry is listed, nearest first,
     * and stays when a creator ends (before the fix this call answered EINVAL: no such list). */
    {
        struct ciuki_proc_creator_record cr[CIUKI_PROCESS_MAX];
        const uint32_t all = CIUKI_PROC_LIST_MIN + CIUKI_PROCESS_MAX * sizeof(cr[0]);
        CHECK(all <= 2 * PAGE_SIZE);
        CHECK(proc_list_flags(buffer, all, 4) == -EINVAL && proc_list_flags(buffer, all, 8 | CIUKI_PROC_LIST_CREATORS) == -EINVAL);
        int listed = proc_list_flags(buffer, all, CIUKI_PROC_LIST_CREATORS); CHECK(listed == 9);
        CHECK(ua_read(p->memory, cr, buffer + CIUKI_PROC_LIST_MIN, (uint32_t)listed * sizeof(cr[0])) == 0);
        const struct ciuki_proc_creator_record *cg = 0, *cc = 0, *cp = 0;
        for (int i = 0; i < listed; i++) {
            CHECK(cr[i].version == CIUKI_PROC_CREATOR_VERSION && cr[i].size == sizeof(cr[i]) && !cr[i].reserved[0] && !cr[i].reserved[1]);
            CHECK(cr[i].pid == rec[i].pid && cr[i].ppid == rec[i].ppid && !memcmp(cr[i].name, rec[i].name, sizeof(rec[i].name)));
            if (cr[i].pid == grand->pid) cg = &cr[i];
            if (cr[i].pid == child->pid) cc = &cr[i];
            if (cr[i].pid == p->pid) cp = &cr[i];
            if (cr[i].pid == 1) CHECK(!cr[i].creators[0] && !cr[i].creators[1] && !cr[i].creators[2] && !cr[i].creators[3]);
        }
        CHECK(cg && cg->creators[0] == child->pid && cg->creators[1] == p->pid && cg->creators[2] == 1 && !cg->creators[3]);
        CHECK(cc && cc->creators[0] == p->pid && cc->creators[1] == 1 && !cc->creators[2] && !cc->creators[3]);
        CHECK(cp && cp->creators[0] == 1 && !cp->creators[1]);
        /* SESSIONS with it changes nothing; a short buffer holds whole records only. */
        CHECK(proc_list_flags(buffer, all, CIUKI_PROC_LIST_CREATORS | CIUKI_PROC_LIST_SESSIONS) == 9);
        CHECK(get_word(p->memory, buffer + CIUKI_PROC_LIST_MIN + 4) == sizeof(cr[0]));
        CHECK(proc_list_flags(buffer, CIUKI_PROC_LIST_MIN + 2 * sizeof(cr[0]) + 100, CIUKI_PROC_LIST_CREATORS) == 2);
        /* A launcher starts a program that starts its copy; launcher and program end. */
        struct process *first, *middle, *last, *deep;
        make_process(p, &first); make_process(first, &middle); make_process(middle, &last); make_process(last, &deep);
        CHECK(deep->creators[0] == last->pid && deep->creators[1] == middle->pid && deep->creators[2] == first->pid && deep->creators[3] == p->pid);
        uint32_t first_pid = first->pid, middle_pid = middle->pid;
        stop_collect(middle); stop_collect(first);
        for (unsigned round = 0; round < 3; round++) {
            g_current = &controller; proc_collect();
            struct process *z = proc_find(middle_pid); if (z && z->state == PROC_ZOMBIE) CHECK(proc_reap(proc_find(z->ppid), z) == 0);
            z = proc_find(first_pid); if (z && z->state == PROC_ZOMBIE) CHECK(proc_reap(proc_find(z->ppid), z) == 0);
        }
        CHECK(!proc_find(middle_pid) && !proc_find(first_pid) && last->ppid == 1);
        g_current = pt->task; g_current->state = T_RUNNING;
        listed = proc_list_flags(buffer, all, CIUKI_PROC_LIST_CREATORS); CHECK(listed == 11);
        CHECK(ua_read(p->memory, cr, buffer + CIUKI_PROC_LIST_MIN, (uint32_t)listed * sizeof(cr[0])) == 0);
        const struct ciuki_proc_creator_record *cl = 0;
        for (int i = 0; i < listed; i++) if (cr[i].pid == last->pid) cl = &cr[i];
        CHECK(cl && cl->ppid == 1 && cl->creators[0] == middle_pid && cl->creators[1] == first_pid && cl->creators[2] == p->pid && cl->creators[3] == 1);
        stop_collect(deep); stop_collect(last);
        for (unsigned round = 0; round < 3; round++) { g_current = &controller; proc_collect(); }
        g_current = pt->task; g_current->state = T_RUNNING;
        puts("fx-b2acc proc creators: creation-time ancestry listed (call 70, edx 2), kept after the creators ended PASS");
    }

    /* Termination: arguments, descriptor, target, then permission. */
    /* sec-k04: admission fixtures use real credentials; an authority fd
     * never changes uid/session or group membership. */
    struct ciuki_credential ordinary={.version=1,.size=64,.uid=1000,.primary_gid=545,
        .session_id=1,.flags=CIUKI_CRED_INTERACTIVE,.group_count=1,.groups={545}};
    p->subject->credential=child->subject->credential=grand->subject->credential=ordinary;
    other->subject->credential=ordinary;other->subject->credential.uid=1001;
    desk->subject->credential=desk_child->subject->credential=ordinary;
    desk->subject->credential.uid=desk_child->subject->credential.uid=1002;
    const int32_t none = (int32_t)CIUKI_PROC_NO_AUTHORITY;
    CHECK(proc_terminate(p, (int32_t)other->pid, SIGUSR1, none) == -EINVAL);
    CHECK(proc_terminate(p, 0, SIGTERM, none) == -EINVAL && proc_terminate(p, -3, SIGTERM, none) == -EINVAL);
    CHECK(proc_terminate(p, (int32_t)p->pid, SIGKILL, none) == -EINVAL);
    CHECK(proc_terminate(p, (int32_t)other->pid, SIGTERM, 9) == -EBADF);
    CHECK(proc_terminate(p, (int32_t)other->pid, SIGTERM, 200) == -EBADF);
    CHECK(proc_terminate(p, (int32_t)other->pid, SIGTERM, 0) == -EBADF || !p->fds[0].object);
    CHECK(proc_terminate(p, 1, SIGKILL, none) == -EPERM);
    CHECK(proc_terminate(p, 999999, SIGTERM, none) == -ESRCH);
    CHECK(proc_terminate(p, (int32_t)other->pid, SIGTERM, none) == -EPERM && !posted.calls);
    CHECK(proc_terminate(p, (int32_t)grand->pid, SIGTERM, none) == 0);  /* descendant: no authority needed */
    CHECK(posted.calls == 1 && posted.pid == grand->pid && posted.signo == SIGTERM && posted.sender == p->pid);
    unsigned heap_before = heap_blocks;
    int fd = proc_authority_install(p); CHECK(fd >= 3 && proc_authority_object(p->fds[fd].object));
    CHECK(heap_blocks == heap_before + 1 && p->fds[fd].object->inheritable && !(p->fds[fd].flags & FD_CLOEXEC));
    CHECK(proc_authority_install(proc_supervisor()) == -EPERM);
    CHECK(proc_terminate(p, (int32_t)other->pid, SIGKILL, fd) == -EPERM);
    p->subject->credential.group_count=2;p->subject->credential.groups[0]=544;p->subject->credential.groups[1]=545;
    CHECK(!proc_terminate(p, (int32_t)other->pid, SIGKILL, none));
    CHECK(posted.pid==other->pid && posted.signo==SIGKILL);
    p->subject->credential=ordinary;
    CHECK(proc_terminate(p, (int32_t)owner->pid, SIGKILL, fd) == -EPERM);  /* no user thread */
    /* Explicit delegation reaches the owner's direct child only. */
    struct ciuki_spawn_fd map = { fd, 4 };
    struct process *delegate, *nested;
    struct ciuki_file file2 = fixture_file(); s = proc_strings_new();
    CHECK(s && proc_strings_add(s, "tasks", 6, false) == 0);
    CHECK(proc_spawn_file(p, &file2, s, &map, 1, 0, 0, &delegate) > 0 && proc_authority_object(delegate->fds[4].object));
    struct ciuki_spawn_fd again = { 4, 4 };
    CHECK(proc_spawn_file(delegate, &file2, s, &again, 1, 0, 0, &nested) > 0 && proc_authority_object(nested->fds[4].object));
    proc_strings_free(s);
    CHECK(proc_terminate(delegate, (int32_t)other->pid, SIGTERM, 4) == -EPERM);
    CHECK(proc_terminate(nested, (int32_t)other->pid, SIGTERM, 4) == -EPERM);
    /* A delegate never ends its owner or the owner's group, even unrecorded. */
    CHECK(!fake_desktop_pid && proc_terminate(delegate, (int32_t)p->pid, SIGKILL, 4) == -EPERM);
    CHECK(proc_terminate(delegate, (int32_t)child->pid, SIGKILL, 4) == -EPERM);
    CHECK(proc_terminate(p, (int32_t)grand->pid, SIGKILL, fd) == 0);    /* the owner itself may */
    CHECK(proc_terminate(delegate, (int32_t)other->pid, SIGTERM, none) == -EPERM);
    /* The desktop's group is ended only through the desktop. */
    fake_desktop_pid = desk->pid;
    CHECK(proc_terminate(p, (int32_t)desk_child->pid, SIGKILL, fd) == -EPERM);
    CHECK(proc_terminate(p, (int32_t)desk->pid, SIGKILL, fd) == -EPERM);
    CHECK(proc_terminate(desk, (int32_t)desk_child->pid, SIGTERM, none) == 0 && posted.pid == desk_child->pid);
    /* fx-smallfix: an administrator (ciuki-stop from SSH, no authority descriptor) ends a program of
     * the desktop's group, never the desktop; a standard user still may not. */
    p->subject->credential.group_count=2;p->subject->credential.groups[0]=544;p->subject->credential.groups[1]=545;
    CHECK(proc_terminate(p, (int32_t)desk_child->pid, SIGKILL, none) == 0 && posted.pid == desk_child->pid);
    CHECK(proc_terminate(p, (int32_t)desk->pid, SIGKILL, none) == -EPERM);
    fake_desktop_pid = 0;
    CHECK(proc_terminate(p, (int32_t)desk_child->pid, SIGKILL, fd) == 0);
    /* Zombies are not targets; their records report state 3 and no threads. */
    stop_collect(other); g_current = pt->task;
    CHECK(proc_terminate(p, (int32_t)other->pid, SIGKILL, fd) == -ESRCH);
    n = list_records(p, buffer, 2 * PAGE_SIZE, &sys, rec);
    r = find_record(rec, n, other->pid); CHECK(r && r->state == CIUKI_PROC_ZOMBIE && !r->threads && !r->resident_pages);
    CHECK(n == 11 && find_record(rec, n, delegate->pid) && !strcmp(find_record(rec, n, delegate->pid)->name, "tasks"));
    (void)ct; (void)gt; (void)dt; (void)kt;
    uint32_t pids[] = { nested->pid, delegate->pid, grand->pid, child->pid, desk_child->pid, desk->pid, p->pid, other->pid, keeper->pid };
    for (unsigned i = 0; i < sizeof(pids) / sizeof(pids[0]); i++) {
        struct process *z = proc_find(pids[i]);
        if (z && z->state == PROC_LIVE) stop_collect(z);
    }
    for (unsigned round = 0; round < 4; round++) {
        g_current = &controller; proc_collect();
        for (unsigned i = 0; i < sizeof(pids) / sizeof(pids[0]); i++) {
            struct process *z = proc_find(pids[i]), *parent = z ? proc_find(z->ppid) : 0;
            if (z && z->state == PROC_ZOMBIE && parent) CHECK(proc_reap(parent, z) == 0);
        }
    }
    for (unsigned i = 0; i < sizeof(pids) / sizeof(pids[0]); i++) CHECK(!proc_find(pids[i]));
    proc_discard(owner);
    CHECK(pages_used == base_pages && heap_blocks == base_heap); /* authority freed with its last holder */
    g_ticks = 0; g_idle_ticks = 0;
    puts("proc enumeration: 64+80-byte records, PID order, truncation, EINVAL/EFAULT, names, accounting; terminate EINVAL/EBADF/ESRCH/EPERM, descendants, delegated authority, desktop group PASS");
}
static int real_payload_read(void *cookie, uint32_t off, void *dst, uint32_t bytes)
{
    memcpy(dst, (const uint8_t *)cookie + off, bytes);
    return 0;
}
static void test_real_payload(const char *path)
{
    FILE *file = fopen(path, "rb"); CHECK(file);
    CHECK(fseek(file, 0, SEEK_END) == 0);
    long size = ftell(file); CHECK(size > 0 && size < 4 * PAGE_SIZE);
    rewind(file); uint8_t *bytes = malloc((size_t)size); CHECK(bytes);
    CHECK(fread(bytes, 1, (size_t)size, file) == (size_t)size); fclose(file);
    struct ciuki_file input = { .cookie = bytes, .bytes = (uint32_t)size, .read = real_payload_read };
    struct elf_image image; CHECK(elf_validate(&input, &image) == 0);
    CHECK(image.entry == CIUKI_IMAGE_BASE && image.count == 2 && image.bytes == 3 * PAGE_SIZE);
    struct uaddr u; CHECK(ua_init(&u, &u) == 0 && elf_load(&input, &image, &u) == 0);
    CHECK(get_word(&u, CIUKI_IMAGE_BASE + PAGE_SIZE) == 0x71717171);
    CHECK(get_word(&u, CIUKI_IMAGE_BASE + PAGE_SIZE + 4) == 0);
    ua_destroy(&u); free(bytes);
    puts("proc actual NASM ELF: production validation/load PASS (execution not run)");
}
static int filled_image_read(void *cookie, uint32_t off, void *dst, uint32_t bytes)
{ (void)cookie; (void)off; memset(dst, 0x5a, bytes); return 0; }
static struct uaddr *preparing_memory;
static void concurrent_mapping(void)
{
    on_preempt_point = 0;
    struct uaddr *u = preparing_memory;
    CHECK(ua_munmap(u, CIUKI_MMAP_BASE, PAGE_SIZE) == -EBUSY);
    CHECK(ua_mprotect(u, CIUKI_MMAP_BASE, PAGE_SIZE, PROT_READ) == -EBUSY);
    CHECK(!ua_range(u, CIUKI_MMAP_BASE, PAGE_SIZE, PROT_READ));
    struct ciuki_mmap_args a = map_args(PAGE_SIZE, PROT_READ);
    CHECK((uint32_t)ua_mmap(u, &a) == CIUKI_MMAP_BASE + 64 * PAGE_SIZE);
}
static void concurrent_protection(void)
{
    on_preempt_point = 0;
    struct uaddr *u = preparing_memory;
    struct ua_pin pin;
    CHECK(ua_range(u, CIUKI_MMAP_BASE, PAGE_SIZE, PROT_READ));
    CHECK(ua_pin(u, &pin, CIUKI_MMAP_BASE, PAGE_SIZE, false) == -EBUSY);
    CHECK(ua_munmap(u, CIUKI_MMAP_BASE, PAGE_SIZE) == -EBUSY);
}
static void test_bounded_mapping(void)
{
    struct uaddr u;
    CHECK(!ua_init(&u, 0));
    preparing_memory = &u; preempt_points = 0; on_preempt_point = concurrent_mapping;
    CHECK(!ua_map_at(&u, CIUKI_MMAP_BASE, 64 * PAGE_SIZE, PROT_READ|PROT_WRITE,
                    PROT_READ|PROT_WRITE, UA_ANON, 0));
    CHECK(preempt_points >= 9 && !on_preempt_point && u.extents == 2 && u.backing == 0);
    CHECK(ua_range(&u, CIUKI_MMAP_BASE, 64 * PAGE_SIZE, PROT_READ|PROT_WRITE));
    uint8_t byte=1;CHECK(!ua_read(&u,&byte,CIUKI_MMAP_BASE+64*PAGE_SIZE-1,1) && byte==0);
    ua_destroy(&u);
    CHECK(!ua_init(&u, 0));
    CHECK(!ua_map_at(&u, CIUKI_MMAP_BASE, 16*PAGE_SIZE, PROT_READ, PROT_READ|PROT_WRITE, UA_ANON, 0));
    CHECK(!ua_map_at(&u, CIUKI_MMAP_BASE+16*PAGE_SIZE, 64*PAGE_SIZE, PROT_NONE, PROT_READ|PROT_WRITE, UA_ANON, 0));
    preempt_points=0;on_preempt_point=concurrent_protection;
    CHECK(!ua_mprotect(&u, CIUKI_MMAP_BASE, 80*PAGE_SIZE, PROT_READ|PROT_WRITE));
    CHECK(preempt_points>=10 && !on_preempt_point && !u.pins && u.backing==0);
    ua_destroy(&u);
    CHECK(!ua_init(&u, 0)); preempt_points = 0;
    struct elf_image image = { .count=1, .end=CIUKI_IMAGE_BASE+3*65536,
        .segments={{.address=CIUKI_IMAGE_BASE,.filesz=2*65536+17,.bytes=3*65536,
                    .prot=PROT_READ|PROT_WRITE}} };
    struct ciuki_file file = { .bytes=2*65536+17, .read=filled_image_read };
    CHECK(!elf_load(&file, &image, &u) && preempt_points>=8);
    byte=0;CHECK(!ua_read(&u,&byte,CIUKI_IMAGE_BASE+2*65536+16,1) && byte==0x5a);
    CHECK(!ua_read(&u,&byte,CIUKI_IMAGE_BASE+2*65536+17,1) && byte==0);
    ua_destroy(&u);
}

static void stop_thread_creation(void)
{
    on_preempt_point = 0;
    struct process *p = proc_current();
    CHECK(p && !proc_thread_find(p, next_tid - 1)); /* provisional TID stays private */
    proc_stop(p, 0, SIGKILL);
}
static void test_stopped_thread_creation(void)
{
    struct process *p;
    struct proc_thread *parent = make_process(proc_supervisor(), &p);
    uint32_t pid = p->pid;
    g_current = parent->task; g_current->state = T_RUNNING; parent->in_syscall = true;
    struct ciuki_thread_args args = { .size=sizeof(args), .entry=CIUKI_IMAGE_BASE,
        .return_trampoline=CIUKI_IMAGE_BASE+1, .stack_bytes=32*PAGE_SIZE };
    uint32_t va=CIUKI_IMAGE_BASE+PAGE_SIZE+128;
    CHECK(!ua_write(p->memory, va, &args, sizeof(args)));
    on_preempt_point = stop_thread_creation;
    CHECK(proc_thread_create(va)==-EINTR && !on_preempt_point);
    CHECK(p->state==PROC_STOPPING && p->threads==1 && p->live_threads==1);
    parent->in_syscall=false;g_current=&controller;task_kill(parent->task,0);proc_collect();
    CHECK(!proc_find(pid));
}

static struct uaddr *zero_observed;
static unsigned zero_turns,copy_turns,last_backing,protect_turns;
static bool fail_after_zero;
static void zero_peer_turn(void)
{
    CHECK(g_current->state==T_RUNNING && (host_flags&0x200));
    if (zero_observed->head && zero_observed->head->preparing) {
        if (zero_observed->backing>last_backing) {
            CHECK(zero_observed->backing-last_backing==16); /* exactly 64 KiB */
            last_backing=zero_observed->backing;zero_turns++;
        } else protect_turns++; /* bounded publication or failure cleanup */
        if (fail_after_zero) alloc_fail=0;
    } else copy_turns++;
}
static void test_elf_cooperative(void)
{
    struct task *saved=g_current;g_current=&controller;
    unsigned base_pages=pages_used,base_heap=heap_blocks;
    struct ciuki_file file=fixture_file();
    eh()->phnum=1;ph(0)->filesz=131077;ph(0)->memsz=4*1024*1024;
    file.bytes=PAGE_SIZE+ph(0)->filesz;
    struct elf_image image;CHECK(!elf_validate(&file,&image));
    struct uaddr u;CHECK(!ua_init(&u,&u));zero_observed=&u;
    zero_turns=copy_turns=last_backing=protect_turns=0;fail_after_zero=false;on_preempt_point=zero_peer_turn;
    CHECK(!elf_load(&file,&image,&u));on_preempt_point=NULL;
    CHECK(zero_turns==0 && protect_turns>=64 && copy_turns>=2 && u.backing==33);
    uint8_t bytes[PAGE_SIZE];
    for(uint32_t at=CIUKI_IMAGE_BASE+131077;at<CIUKI_IMAGE_BASE+4*1024*1024;) {
        uint32_t n=CIUKI_IMAGE_BASE+4*1024*1024-at;
        if(n>sizeof(bytes))n=sizeof(bytes);
        CHECK(!ua_read(&u,bytes,at,n));for(unsigned i=0;i<n;i++)CHECK(!bytes[i]);at+=n;
    }
    ua_destroy(&u);CHECK(pages_used==base_pages && heap_blocks==base_heap);
    CHECK(!ua_init(&u,&u));zero_observed=&u;zero_turns=last_backing=0;
    fail_after_zero=true;on_preempt_point=zero_peer_turn;
    CHECK(elf_load(&file,&image,&u)==-ENOMEM);on_preempt_point=NULL;alloc_fail=-1;
    CHECK(zero_turns==0 && !u.backing && !u.as.tables);
    ua_destroy(&u);CHECK(pages_used==base_pages && heap_blocks==base_heap);
    g_current=saved;
    puts("proc ELF M2: untouched 4MiB BSS has no data frames, bounded metadata/copy, every BSS byte zero, allocation-failure rollback PASS");
}
static void test_update_holders(void)
{
    struct process *p; CHECK(!proc_prepare(proc_supervisor(),&p));
    char name[32]={0};
    CHECK(proc_update_holder("/Programs/ClosedApp",name)==-EBUSY); /* loader in flight */
    proc_set_name(p,"/Programs/Telegram/Telegram");p->state=PROC_LIVE;
    CHECK(proc_update_holder("/Programs/Telegram/assets/ui.dat",name)==-EBUSY && !strcmp(name,"Telegram"));
    CHECK(!proc_update_holder("/Programs/OtherApp",name));
    p->personality=PROC_WIN32;
    proc_update_image_used(p,"/WINDOWS/SYSTEM/shared.DLL");
    CHECK(proc_update_holder("/WINDOWS/SYSTEM/shared.DLL",name)==-EBUSY);
    struct process *other;CHECK(!proc_prepare(proc_supervisor(),&other));other->state=PROC_LIVE;
    proc_set_name(other,"CiukiNote");proc_update_image_used(other,"/WINDOWS/SYSTEM/shared.DLL");
    char names[256];CHECK(proc_update_holders("/WINDOWS/SYSTEM/shared.DLL",names)==-EBUSY && strstr(names,"Telegram") && strstr(names,"CiukiNote"));
    proc_discard(other);
    CHECK(!proc_update_holder("/WINDOWS/SYSTEM/unused.dll",name));
    CHECK(!proc_update_holder("/System/Fonts/Unused.ttf",name));
    alloc_fail=0;proc_update_image_used(p,"/WINDOWS/SYSTEM/another.dll");alloc_fail=-1;
    CHECK(p->update_images_unknown && proc_update_holder("/WINDOWS/SYSTEM/unknown.dll",name)==-EBUSY);
    p->state=PROC_ZOMBIE;CHECK(!proc_update_holder("/Programs/Telegram/Telegram",name));
    proc_discard(p);
    puts("PASS fx-updateux production process holders: executable, app assets, DLL, fonts, preparing, exited");
}
/* fx-threadprio: call 104 through the production dispatcher and thread
 * table. Fails on the pre-change kernel (ENOSYS). */
static int32_t prio_call(uint32_t op, uint32_t scope, uint32_t id, uint32_t encoding, int32_t value)
{
    struct trap_frame tf = { .eax = CIUKI_SYS_PRIORITY, .ebx = op, .ecx = scope, .edx = id,
        .esi = encoding, .edi = (uint32_t)value };
    return proc_syscall(&tf);
}
#define PG CIUKI_PRIORITY_GET
#define PS CIUKI_PRIORITY_SET
#define PPROC CIUKI_PRIORITY_PROCESS
#define PTHR CIUKI_PRIORITY_THREAD
#define PNICE CIUKI_PRIORITY_NICE
#define PSTEP CIUKI_PRIORITY_STEP
#define BIAS CIUKI_PRIORITY_GET_BIAS
static int prio_create_thread(struct process *p)
{
    struct ciuki_thread_args args = { .size = sizeof(args), .entry = CIUKI_IMAGE_BASE,
        .return_trampoline = CIUKI_IMAGE_BASE + 1, .stack_bytes = CIUKI_THREAD_STACK_MIN };
    uint32_t va = CIUKI_IMAGE_BASE + PAGE_SIZE + 128;
    CHECK(ua_write(p->memory, va, &args, sizeof(args)) == 0);
    return proc_thread_create(va);
}
static void test_priority(void)
{
    struct process *p, *other, *same, *sysp, *child;
    struct proc_thread *main_thread = make_process(proc_supervisor(), &p);
    make_process(proc_supervisor(), &other); make_process(proc_supervisor(), &same);
    make_process(proc_supervisor(), &sysp);
    CHECK(security_system(sysp));
    struct ciuki_credential ordinary = { .version = 1, .size = 64, .uid = 1000, .primary_gid = 545,
        .session_id = 1, .flags = CIUKI_CRED_INTERACTIVE, .group_count = 1, .groups = { 545 } };
    p->subject->credential = same->subject->credential = other->subject->credential = ordinary;
    other->subject->credential.uid = 1001;
    g_current = main_thread->task; g_current->state = T_RUNNING;
    unsigned calls = set_base_calls;
    int tid = prio_create_thread(p); CHECK(tid > 0);
    struct proc_thread *worker = proc_thread_find(p, (uint32_t)tid);
    CHECK(worker && !worker->nice && worker->task->prio == P_NORMAL && set_base_calls == calls);

    /* Defaults and argument validation. */
    CHECK(prio_call(PG, PPROC, 0, PNICE, 0) == BIAS && prio_call(PG, PTHR, (uint32_t)tid, PSTEP, 0) == BIAS);
    CHECK(prio_call(PG, PTHR, 0, PNICE, 0) == BIAS);
    CHECK(prio_call(3, PTHR, 0, PNICE, 0) == -EINVAL && prio_call(PG, 2, 0, PNICE, 0) == -EINVAL);
    CHECK(prio_call(PG, PTHR, 0, 2, 0) == -EINVAL && prio_call(PG, PTHR, 0, PNICE, 1) == -EINVAL);
    CHECK(prio_call(PS, PTHR, 0, PNICE, 20) == -EINVAL && prio_call(PS, PTHR, 0, PNICE, -21) == -EINVAL);
    CHECK(prio_call(PS, PTHR, 0, PSTEP, 16) == -EINVAL && prio_call(PS, PTHR, 0, PSTEP, -16) == -EINVAL);
    struct trap_frame bad = { .eax = CIUKI_SYS_PRIORITY, .ebp = 1 }; CHECK(proc_syscall(&bad) == -EINVAL);
    CHECK(prio_call(PS, PTHR, 999999, PSTEP, -1) == -ESRCH);

    /* pthread_setschedparam(worker, SCHED_OTHER, BELOW_NORMAL): the class
     * and level SetThreadPriority gives a NORMAL_PRIORITY_CLASS thread. */
    CHECK(prio_call(PS, PTHR, (uint32_t)tid, PSTEP, CIUKI_THREAD_PRIORITY_BELOW_NORMAL) == 0);
    CHECK(worker->nice == 3 && worker->task->prio == P_NORMAL && worker->task->configured_priority == 6);
    CHECK(prio_call(PG, PTHR, (uint32_t)tid, PSTEP, 0) == BIAS - 1 && prio_call(PG, PTHR, (uint32_t)tid, PNICE, 0) == BIAS + 3);
    CHECK(!main_thread->task->configured_priority && !p->nice); /* only that thread */
    /* Every unprivileged step against the Win32 table. */
    const int lowered[] = { CIUKI_THREAD_PRIORITY_IDLE, CIUKI_THREAD_PRIORITY_LOWEST,
        CIUKI_THREAD_PRIORITY_BELOW_NORMAL, CIUKI_THREAD_PRIORITY_NORMAL };
    for (unsigned i = 0; i < 4; i++) {
        CHECK(prio_call(PS, PTHR, (uint32_t)tid, PSTEP, lowered[i]) == 0);
        CHECK(worker->task->prio == proc_priority_kind(0x20, lowered[i]));
        CHECK(worker->task->configured_priority == proc_priority_win32(0x20, lowered[i], false));
        CHECK(prio_call(PG, PTHR, (uint32_t)tid, PSTEP, 0) == BIAS + lowered[i]);
    }
    /* pthreads-win32 rounding toward NORMAL inside the gaps. */
    CHECK(prio_call(PS, PTHR, (uint32_t)tid, PSTEP, -10) == 0 && prio_call(PG, PTHR, (uint32_t)tid, PSTEP, 0) == BIAS - 2);
    /* setpriority per thread: the nice value is kept exactly. */
    CHECK(prio_call(PS, PTHR, (uint32_t)tid, PNICE, 7) == 0 && worker->task->configured_priority == 5);
    CHECK(prio_call(PG, PTHR, (uint32_t)tid, PNICE, 0) == BIAS + 7 && prio_call(PG, PTHR, (uint32_t)tid, PSTEP, 0) == BIAS - 2);
    CHECK(prio_call(PS, PTHR, (uint32_t)tid, PNICE, 19) == 0 && worker->task->prio == P_IDLE && worker->task->configured_priority == 1);
    CHECK(prio_call(PS, PTHR, (uint32_t)tid, PNICE, 0) == 0 && worker->task->prio == P_NORMAL && worker->task->configured_priority == 7);

    /* Raising above normal needs an administrator (EACCES); nothing changes. */
    calls = set_base_calls;
    CHECK(prio_call(PS, PTHR, (uint32_t)tid, PNICE, -1) == -EACCES);
    CHECK(prio_call(PS, PTHR, (uint32_t)tid, PSTEP, CIUKI_THREAD_PRIORITY_ABOVE_NORMAL) == -EACCES);
    CHECK(prio_call(PS, PTHR, (uint32_t)tid, PSTEP, CIUKI_THREAD_PRIORITY_TIME_CRITICAL) == -EACCES);
    CHECK(prio_call(PS, PPROC, 0, PNICE, -20) == -EACCES);
    CHECK(set_base_calls == calls && !worker->nice && !p->nice);
    p->subject->credential.group_count = 2; p->subject->credential.groups[0] = 544; p->subject->credential.groups[1] = 545;
    CHECK(prio_call(PS, PTHR, (uint32_t)tid, PSTEP, CIUKI_THREAD_PRIORITY_HIGHEST) == 0);
    CHECK(worker->task->prio == P_NORMAL && worker->task->configured_priority == 9 && worker->nice == -5);
    CHECK(prio_call(PS, PTHR, (uint32_t)tid, PSTEP, CIUKI_THREAD_PRIORITY_TIME_CRITICAL) == 0);
    CHECK(worker->task->prio == P_INTERACTIVE && worker->task->configured_priority == SCHED_BOOST_CAP);
    CHECK(prio_call(PS, PTHR, (uint32_t)tid, PSTEP, CIUKI_THREAD_PRIORITY_NORMAL) == 0); /* API class stays adjustable */
    CHECK(worker->task->prio == P_NORMAL && worker->task->configured_priority == 7);
    p->subject->credential = ordinary;

    /* PRIO_PROCESS / nice(): every thread, and the threads created later. */
    CHECK(prio_call(PS, PPROC, 0, PNICE, 10) == 0 && p->nice == 10 && prio_call(PG, PPROC, p->pid, PNICE, 0) == BIAS + 10);
    CHECK(main_thread->nice == 10 && worker->nice == 10 && worker->task->configured_priority == 5 &&
          main_thread->task->configured_priority == 5);
    CHECK(prio_call(PS, PTHR, 0, PNICE, 1) == 0 && main_thread->nice == 1); /* the calling thread */
    int later = prio_create_thread(p); CHECK(later > 0);
    struct proc_thread *third = proc_thread_find(p, (uint32_t)later);
    CHECK(third->nice == 1 && third->task->configured_priority == 6); /* the creator's value */
    /* The compositor class is never a POSIX priority. */
    task_set_class(third->task, P_INTERACTIVE);
    CHECK(prio_call(PS, PTHR, (uint32_t)later, PNICE, 5) == -EPERM && third->nice == 1);
    CHECK(prio_call(PS, PPROC, 0, PNICE, 12) == 0 && third->task->prio == P_INTERACTIVE &&
          !third->task->configured_priority && worker->nice == 12);
    /* fx-animsmooth: FRAME, the compositor's frame boost, for its own
     * thread in the system compositor class only. */
    frame_calls = 0;
    CHECK(prio_call(CIUKI_PRIORITY_FRAME, PTHR, 0, 0, 16) == -EPERM && !frame_calls);   /* a P_NORMAL thread */
    {
        struct task *saved = g_current;
        g_current = third->task; g_current->state = T_RUNNING;
        CHECK(prio_call(CIUKI_PRIORITY_FRAME, PTHR, 0, 0, 16) == 0 && frame_calls == 1 && frame_task == third->task && frame_ms == 16);
        CHECK(prio_call(CIUKI_PRIORITY_FRAME, PTHR, 0, 0, CIUKI_PRIORITY_FRAME_MAX_MS) == 0 && frame_ms == CIUKI_PRIORITY_FRAME_MAX_MS);
        CHECK(prio_call(CIUKI_PRIORITY_FRAME, PTHR, 0, 0, 0) == 0 && frame_calls == 3 && !frame_ms);
        CHECK(prio_call(CIUKI_PRIORITY_FRAME, PTHR, 0, 0, (int32_t)CIUKI_PRIORITY_FRAME_MAX_MS + 1) == -EINVAL);
        CHECK(prio_call(CIUKI_PRIORITY_FRAME, PTHR, 0, 0, -1) == -EINVAL && prio_call(CIUKI_PRIORITY_FRAME, PPROC, 0, 0, 16) == -EINVAL);
        CHECK(prio_call(CIUKI_PRIORITY_FRAME, PTHR, (uint32_t)later, 0, 16) == -EINVAL && prio_call(CIUKI_PRIORITY_FRAME, PTHR, 0, PSTEP, 16) == -EINVAL);
        /* a compositor-class thread whose level a priority call configured is no compositor */
        third->task->configured_priority = SCHED_BOOST_CAP;
        CHECK(prio_call(CIUKI_PRIORITY_FRAME, PTHR, 0, 0, 16) == -EPERM && frame_calls == 3);
        third->task->configured_priority = 0;
        g_current->state = T_READY; g_current = saved;
    }

    /* Spawn: a lowered parent's nice is inherited, a raised one is not. */
    CHECK(make_process(p, &child) && child->nice == 12);
    struct proc_thread *child_main = proc_thread_slot(0);
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) if (proc_thread_slot(i) && proc_thread_slot(i)->process == child) child_main = proc_thread_slot(i);
    CHECK(child_main->process == child && child_main->nice == 12 && child_main->task->configured_priority == 5);
    child->subject->credential = ordinary;
    /* Another process: GET is public, SET needs the same user or an
     * administrator, SYSTEM only for SYSTEM, never PID 1. */
    CHECK(prio_call(PG, PPROC, other->pid, PNICE, 0) == BIAS);
    CHECK(prio_call(PS, PPROC, other->pid, PNICE, 5) == -EPERM && !other->nice);
    CHECK(prio_call(PS, PPROC, same->pid, PNICE, 5) == 0 && same->nice == 5);
    CHECK(prio_call(PS, PPROC, sysp->pid, PNICE, 5) == -EPERM && prio_call(PS, PPROC, 1, PNICE, 5) == -EPERM);
    CHECK(prio_call(PG, PPROC, 999999, PNICE, 0) == -ESRCH);
    CHECK(prio_call(PS, PTHR, child_main->tid, PNICE, 5) == -ESRCH); /* thread IDs are per process */
    p->subject->credential.group_count = 2; p->subject->credential.groups[0] = 544; p->subject->credential.groups[1] = 545;
    CHECK(prio_call(PS, PPROC, other->pid, PNICE, 4) == 0 && other->nice == 4);
    CHECK(prio_call(PS, PPROC, sysp->pid, PNICE, 5) == -EPERM);
    CHECK(prio_call(PS, PPROC, 0, PNICE, -5) == 0 && p->nice == -5);
    struct process *raised; make_process(p, &raised); CHECK(!raised->nice);
    p->subject->credential = ordinary;
    /* Win32 processes use SetThreadPriority/SetPriorityClass. */
    p->personality = PROC_WIN32;
    CHECK(prio_call(PG, PPROC, 0, PNICE, 0) == -EPERM); p->personality = PROC_NATIVE;
    same->personality = PROC_WIN32;
    CHECK(prio_call(PG, PPROC, same->pid, PNICE, 0) == -EPERM); same->personality = PROC_NATIVE;

    stop_collect(raised); stop_collect(child); stop_collect(sysp); stop_collect(same); stop_collect(other); stop_collect(p);
    puts("fx-threadprio call 104: thread/process nice and Win32 steps through one table, rounding, raise needs administrator, compositor class kept, creator/spawn inheritance, cross-process rules PASS");
}
#undef PG
#undef PS
#undef PPROC
#undef PTHR
#undef PNICE
#undef PSTEP
#undef BIAS
int main(int argc, char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    ram = calloc(HOST_PAGES, PAGE_SIZE); CHECK(ram);
    controller.state = T_RUNNING;
    test_bounded_mapping(); test_elf(); test_elf_cooperative(); test_arena(); test_stack(); test_queue(); test_processes(); test_stopped_thread_creation(); test_creation_failure(); test_spawn_syscall(); test_limits(); test_enumeration(); test_update_holders(); test_priority();
    if (argc == 2) test_real_payload(argv[1]);
    struct trap_frame tf = { .vector = 14, .cs = 8,
        .eip = (uint32_t)(uintptr_t)copy_user_fault_start };
    proc_trap_dispatch(&tf);
    CHECK(!trap_calls && tf.eip == (uint32_t)(uintptr_t)copy_user_fixup);
    tf.eip = (uint32_t)(uintptr_t)copy_user_fault_end;
    proc_trap_dispatch(&tf); CHECK(trap_calls == 1);
    tf.eip = (uint32_t)(uintptr_t)copy_user_fault_start; tf.cs = 0x1b;
    proc_trap_dispatch(&tf); CHECK(trap_calls == 2);
    CHECK(invlpgs == 0); /* host tests never activate a native CR3 */
    struct proc_ledger ledger; proc_snapshot(&ledger);
    CHECK(ledger.processes == 1 && !ledger.threads && !ledger.zombies && !ledger.handles && !ledger.extents && !ledger.backing && !ledger.tables);
    CHECK(!pages_used && !g_user_mappings && heap_blocks == 1); /* PID 1 scheduler task */
    printf("proc final: pages=0 user_mappings=0 processes=1 threads=0 zombies=0 handles=0 maps=0 checks=%u PASS\n", checks);
    free(ram);
    return 0;
}
