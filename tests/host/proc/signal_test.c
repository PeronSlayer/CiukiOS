/* Reuse f2-02's fake RAM/scheduler fixtures, not its signal adapter. All
 * signal decisions, copies, waits, validators and FPU translations are real.
 * SPDX-License-Identifier: GPL-2.0-only */
#define HOST_TIMER_QUEUE
#define main proc_fixture_main
#define fpu_task_release fixture_fpu_release
#include "proc_test.c"
#undef main
#undef fpu_task_release
#include <ciuki/timing.h>

/* Only architectural hardware operations are replaced. */
#define SEL_UCODE 0x1b
#define SEL_UDATA 0x23
#define CR0_MP (1u << 1)
#define CR0_EM (1u << 2)
#define CR0_TS (1u << 3)
#define CR0_NE (1u << 5)
#define CR0_AM (1u << 18)
#define CR4_OSFXSR (1u << 9)
#define CR4_OSXMMEXCPT (1u << 10)
static uint32_t fake_cr0, fake_cr4;
bool g_cpu_fxsr, g_cpu_sse;
static uint8_t hardware_fp[512];
static unsigned hardware_saves, hardware_restores;
static uint32_t read_cr0(void) { return fake_cr0; }
static uint32_t read_cr4(void) { return fake_cr4; }
static void write_cr0(uint32_t v) { fake_cr0 = v; }
static void write_cr4(uint32_t v) { fake_cr4 = v; }
static void clts(void) { fake_cr0 &= ~CR0_TS; }
void fpu_fxsave(void *p) { CHECK(!(fake_cr0 & CR0_TS)); memcpy(p, hardware_fp, 512); hardware_saves++; }
void fpu_fxrstor(const void *p) { CHECK(!(fake_cr0 & CR0_TS)); memcpy(hardware_fp, p, 512); hardware_restores++; }
void fpu_fnsave(void *p) { CHECK(!(fake_cr0 & CR0_TS)); memcpy(p, hardware_fp, 108); hardware_saves++; memset(hardware_fp, 0, 108); }
void fpu_frstor(const void *p) { CHECK(!(fake_cr0 & CR0_TS)); memcpy(hardware_fp, p, 108); hardware_restores++; }
void fpu_reset_state(int sse)
{
    CHECK(!sse);
    CHECK((fake_cr0 & (CR0_MP | CR0_NE | CR0_AM | CR0_EM | CR0_TS)) ==
          (CR0_MP | CR0_NE | CR0_AM));
    memset(hardware_fp, 0, sizeof(hardware_fp));
}
#include "../../../src/kernel/proc/sigframe.c"
#include "../../../src/kernel/core/fpu.c"
/* G13: the user-visible fault report; recorded here, queued by diagnostics.c. */
static unsigned native_reports;
static uint32_t native_report_vector, native_report_address;
extern void native_fault_report(struct proc_thread *, const struct trap_frame *, uint32_t) __attribute__((weak));
void native_fault_report(struct proc_thread *t, const struct trap_frame *tf, uint32_t address)
{
    CHECK(t && tf && t->process->state == PROC_LIVE);
    native_reports++; native_report_vector = tf->vector; native_report_address = address;
}
#include "../../../src/kernel/proc/signal.c"
/* fx-tdfxfin part 12 (5729c45dc): proc/signal.c brackets delivery with
 * vm/user_trap.c's single-step hide/show. No trap-step window is armed in
 * this slice (g_current->trap_step stays 0), so the stubs are never reached. */
bool user_trap_step_hide(struct trap_frame *tf) { (void)tf; return false; }
void user_trap_step_show(struct trap_frame *tf) { (void)tf; }
#include "../../../src/kernel/proc/syscalls_signal.c"
#include "../../../src/kernel/proc/clock.c"

/* The host script extracts these unmodified production scheduler functions.
 * Only switching CPU stacks/CR3 and the BIOS worker's architecture hooks are
 * stubbed. The ordinary process fixture still owns allocation and lifecycle. */
uint32_t g_quantum_ticks = 10, g_starvation_boosts;
uint64_t g_task_switches, g_task_switches_other, g_switch_target;
volatile bool g_measure_stop;
#define schedule timing_schedule
#define sched_tick timing_tick
#define task_sleep_ms timing_sleep_ms
#define write_cr3(value) (host_cr3 = (value))
#define biosvm_task_cr3(task, normal) ((void)(task), (normal))
#define biosvm_task_esp0(task, normal) ((void)(task), 0u)
/* The production scheduler composes optional DOS ownership hooks. This
 * native timing fixture links without DOS VM instances. */
extern uint32_t dosvm_task_cr3(const struct task *, uint32_t) __attribute__((weak));
extern uint32_t dosvm_task_esp0(const struct task *, uint32_t) __attribute__((weak));
extern void dosvm_task_switch(const struct task *) __attribute__((weak));
extern void dosvm_tick(void) __attribute__((weak));
extern void serial_tick(void) __attribute__((weak));
#define vmm_kernel_pd() 0u
#define tss_set_kernel_stack(value) ((void)(value))
#define crit_begin() ((void)0)
#define crit_end() ((void)0)
/* This fixture replaces critical-section timing along with the CPU hooks. */
bool crit_begin_inactive(void) { return false; }
void crit_label(const char *section) { (void)section; }
#define switch_context(old, next) ((void)(old), (void)(next))
#define task_set_class timing_task_set_class
#define task_set_base timing_task_set_base   /* fx-threadprio: defined in the task.c slice too */
#define task_focus timing_task_focus
#define task_input_delivered timing_task_input_delivered
#define task_device_deadline timing_task_device_deadline
#define task_set_audio_class timing_task_set_audio_class
#define task_set_share_group timing_task_set_share_group
#define task_frame_boost timing_task_frame_boost
#define task_start timing_task_start
#define task_frame_boost timing_task_frame_boost   /* fx-animsmooth: defined in the task.c slice too */
#include <ciuki/work.h>
static kwork_fn signal_work;
static void *signal_work_arg;
bool kwork_queue(kwork_fn fn,void *arg) { signal_work=fn;signal_work_arg=arg;return true; }
/* fx-irqchain: the timer service is a latch (work.h); the same one deferred callback here. */
void kwork_latch_raise(struct kwork_latch *latch) { signal_work=latch->fn;signal_work_arg=latch->arg; }
uint64_t deadline_after_ms(uint32_t ms) { return g_ticks+ms; }
static uint32_t read_eflags(void) { return host_flags; }
void task_start(struct task *);
#include <deadline_timers.inc>
#include <signal_scheduler.inc>
#undef task_set_class
#undef task_set_base
#undef task_frame_boost
#undef task_focus
#undef task_input_delivered
#undef task_device_deadline
#undef task_set_audio_class
#undef task_set_share_group
#undef task_frame_boost
#undef task_start
#undef switch_context
#undef crit_end
#undef crit_begin
#undef tss_set_kernel_stack
#undef vmm_kernel_pd
#undef biosvm_task_cr3
#undef biosvm_task_esp0
#undef write_cr3
#undef task_sleep_ms
#undef sched_tick
#undef schedule
static const struct task *test_focus;
const struct task *dosvm_task_focus(void) { return test_focus; }
uint32_t dosvm_task_quantum(const struct task *t, uint32_t normal)
{ return t == test_focus ? 8 : normal; }

static void test_focused_budget(void)
{
    struct task vm = {.state=T_READY, .prio=P_NORMAL}, peers[5] = {0}, idle = {.state=T_RUNNING, .prio=P_IDLE};
    struct task *saved_current = g_current;
    uint64_t saved_ticks = g_ticks;
    g_ticks = 0; g_current = idle_task = &idle; all_tasks = &vm;
    memset(rq_head, 0, sizeof(rq_head)); memset(rq_tail, 0, sizeof(rq_tail));
    focus_task = 0; test_focus = &vm;ordinary_ticks=focus_ticks=device_used=device_history=0;
    rq_push(&vm);
    for (unsigned i = 0; i < ARRAY_SIZE(peers); i++) {
        peers[i].state = T_READY; peers[i].prio = P_NORMAL;
        peers[i].all_next = all_tasks; all_tasks = &peers[i]; rq_push(&peers[i]);
    }
    g_need_resched = true; timing_schedule();
    unsigned vm_ticks = 0, native_ticks[5] = {0};
    for (unsigned tick = 0; tick < 1000; tick++) {
        vm_ticks += g_current == &vm;
        for (unsigned i = 0; i < ARRAY_SIZE(peers); i++) native_ticks[i] += g_current == &peers[i];
        g_ticks++; timing_tick();
        for(unsigned n=0;signal_work && n<1024;n++) { kwork_fn fn=signal_work; signal_work=0;fn(signal_work_arg); }
        if (g_need_resched) timing_schedule();
    }
    CHECK(vm_ticks == 800);
    for (unsigned i = 0; i < ARRAY_SIZE(peers); i++) CHECK(native_ticks[i] == 40);
    /* The renderer/input owners sit above P_NORMAL. They still get service
     * at the two-tick opportunity, while focus gets the same reservation. */
    memset(rq_head, 0, sizeof(rq_head)); memset(rq_tail, 0, sizeof(rq_tail));
    vm.state = T_READY; g_current = &idle; idle.state = T_RUNNING; rq_push(&vm);
    for (unsigned i = 0; i < ARRAY_SIZE(peers); i++) {
        peers[i].prio = P_INTERACTIVE; peers[i].priority_valid=false; peers[i].state = T_READY; rq_push(&peers[i]); native_ticks[i] = 0;
    }
    vm_ticks = 0;ordinary_ticks=focus_ticks=0; timing_schedule();
    for (unsigned tick = 0; tick < 1000; tick++) {
        vm_ticks += g_current == &vm;
        for (unsigned i = 0; i < ARRAY_SIZE(peers); i++) native_ticks[i] += g_current == &peers[i];
        g_ticks++; timing_tick();
        for(unsigned n=0;signal_work && n<1024;n++) { kwork_fn fn=signal_work; signal_work=0;fn(signal_work_arg); }
        if (g_need_resched) timing_schedule();
    }
    CHECK(vm_ticks == 800);
    for (unsigned i = 0; i < ARRAY_SIZE(peers); i++) CHECK(native_ticks[i] == 40);
    struct task device = {.state=T_READY, .prio=P_DEVICE}; rq_push(&device);
    CHECK(rq_pop() == &device); /* no focused reservation blocks device work */
    test_focus = 0;
    /* f3-17: the monitor withdraws this token after an idle indication.
     * Even with eight focused ticks left, normal queue order now wins. */
    memset(rq_head, 0, sizeof(rq_head)); memset(rq_tail, 0, sizeof(rq_tail));
    focus_task = &vm; focus_ticks = 0; ordinary_ticks = 0;
    vm.state = T_READY; peers[0].state = T_READY;
    rq_push(&peers[0]); rq_push(&vm);
    CHECK(rq_pop() == &peers[0] && !focus_task && rq_pop() == &vm);
    memset(rq_head, 0, sizeof(rq_head)); memset(rq_tail, 0, sizeof(rq_tail));
    focus_task = 0; all_tasks = idle_task = 0;
    fixture_cancel_timers(&vm);fixture_cancel_timers(&idle);fixture_cancel_timers(&device);
    for(unsigned i=0;i<ARRAY_SIZE(peers);i++)fixture_cancel_timers(&peers[i]);
    g_current = saved_current; g_ticks = saved_ticks; g_need_resched = false;
    puts("f3-14 scheduler: focused VM 800/1000 ticks, five normal/interactive peers 40 ticks each, device priority preserved PASS");
    puts("f3-17 scheduler: withdrawn idle focus token restores native run-queue order PASS");
}

static uint8_t task_fp[CIUKI_THREAD_MAX][512];
static struct proc_thread *signal_process(struct process *parent, struct process **p)
{
    struct proc_thread *t = make_process(parent, p);
    /* Fake interactive admission, retaining the real signal/credential policy. */
    (*p)->subject->credential=(struct ciuki_credential){.version=1,.size=64,.uid=1000,
        .session_id=1,.flags=CIUKI_CRED_INTERACTIVE,.primary_gid=545,.group_count=1,.groups={545}};
    t->task->fpu_area = task_fp[t->slot];
    return t;
}
static struct trap_frame user_frame(struct proc_thread *t)
{
    return (struct trap_frame){ .gs = CIUKI_TLS_SELECTOR, .fs = SEL_UDATA, .es = SEL_UDATA,
        .ds = SEL_UDATA, .edi = 0x12345678, .esi = 0x87654321, .ebp = 0xfeedface,
        .ebx = 17, .edx = 19, .ecx = 23, .eax = (uint32_t)-EINTR, .vector = 0x80,
        .eip = CIUKI_IMAGE_BASE + 8, .cs = SEL_UCODE, .eflags = CIUKI_INITIAL_EFLAGS,
        .user_esp = t->stack_base + t->stack_bytes - 128, .user_ss = SEL_UDATA };
}
static void catch_signal(struct process *p, uint32_t signo)
{
    p->actions[signo] = (struct ciuki_sigaction){ .handler = CIUKI_IMAGE_BASE + 16,
        .flags = SA_SIGINFO, .restorer = CIUKI_IMAGE_BASE + 32 };
}
static void select_task(struct proc_thread *t)
{
    g_current = t->task;
    g_current->state = T_RUNNING;
}
static void destroy_signal_process(struct process *p)
{
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) {
        struct proc_thread *t = proc_thread_slot(i);
        if (t && t->process == p && t->task) fpu_task_release(t->task);
    }
    stop_collect(p);
}
static void test_pending(void)
{
    struct process *p, *other;
    struct proc_thread *t = signal_process(proc_supervisor(), &p), *u;
    CHECK(proc_thread_prepare(p, CIUKI_IMAGE_BASE, 0, CIUKI_IMAGE_BASE, CIUKI_THREAD_STACK_MIN,
                              0, 0, false, &u) == 0);
    task_start(u->task); u->task->fpu_area = task_fp[u->slot];
    CHECK(t->tid < u->tid);
    catch_signal(p, SIGUSR1); catch_signal(p, SIGUSR2);
    bool from_process;
    t->mask = u->mask = CIUKI_SIGBIT(SIGUSR1);
    proc_signal_post(p, 0, SIGUSR1, 71); proc_signal_post(p, 0, SIGUSR1, 72);
    CHECK(p->pending == CIUKI_SIGBIT(SIGUSR1) && !proc_signal_caught(t));
    CHECK(process_senders(p)[SIGUSR1] == 71);
    u->mask = 0;
    CHECK(proc_signal_next(u, &from_process) == SIGUSR1 && from_process);
    CHECK(!proc_signal_caught(t));
    t->mask = 0;
    CHECK(proc_signal_next(t, &from_process) == SIGUSR1 && from_process);
    CHECK(!proc_signal_caught(u));
    t->in_handler = true;
    CHECK(!proc_signal_caught(t) && proc_signal_caught(u));
    p->pending = 0;
    proc_signal_post(p, t, SIGUSR2, p->pid); proc_signal_post(p, t, SIGUSR2, p->pid);
    CHECK(t->pending == CIUKI_SIGBIT(SIGUSR2) && !proc_signal_caught(t) && !proc_signal_caught(u));
    t->in_handler = false;
    proc_signal_post(p, t, SIGUSR1, p->pid);
    CHECK(proc_signal_next(t, &from_process) == SIGUSR1 && !from_process);
    t->mask = CIUKI_SIGBIT(SIGUSR1);
    CHECK(proc_signal_next(t, &from_process) == SIGUSR2);
    p->actions[SIGUSR2].handler = SIG_IGN; proc_signal_refresh(p);
    CHECK(!(t->pending & CIUKI_SIGBIT(SIGUSR2)) && !t->interrupted);
    proc_signal_post(p, 0, SIGCHLD, 12); CHECK(!p->pending);
    catch_signal(p, SIGCHLD); proc_signal_child(p, 41);
    CHECK(process_senders(p)[SIGCHLD] == 41 && p->pending == CIUKI_SIGBIT(SIGCHLD));
    p->pending = t->pending = 0;
    signal_process(proc_supervisor(), &other); other->pgid = other->pid;
    CHECK(proc_signal_kill(p, 1, 0) == -EPERM);
    CHECK(proc_signal_kill(p, -1, 0) == -EINVAL);
    CHECK(proc_signal_kill(p, INT32_MIN, 0) == -EPERM);
    CHECK(proc_signal_kill(p, (int32_t)other->pid, 0) == -EPERM);
    CHECK(proc_signal_kill(p, -(int32_t)other->pgid, 0) == -EPERM);
    CHECK(proc_signal_kill(p, CIUKI_ID_MAX, 0) == -ESRCH);
    CHECK(proc_signal_kill(p, 0, 0) == 0 && !p->pending);
    CHECK(proc_signal_thread_kill(p, u->tid, SIGUSR1) == 0 && (u->pending & CIUKI_SIGBIT(SIGUSR1)));
    CHECK(proc_signal_thread_kill(other, u->tid, 0) == -ESRCH);
    CHECK(proc_signal_thread_kill(p, u->tid, 1) == -EINVAL);
    CHECK(proc_signal_kill(p, (int32_t)p->pid, 64) == -EINVAL);
    t->mask = PROC_SIGNAL_SET; t->in_handler = true;
    t->pending |= CIUKI_SIGBIT(SIGKILL);
    CHECK(proc_signal_next(t, &from_process) == SIGKILL);
    proc_signal_refresh(p); CHECK(p->state == PROC_STOPPING && p->status == SIGKILL);
    destroy_signal_process(p); destroy_signal_process(other);
    puts("signal pending: coalescing/senders, lowest-TID/number, masks, handler-active, SIGKILL, authority PASS");
}
static void test_frames(void)
{
    struct process *p;
    struct proc_thread *t = signal_process(proc_supervisor(), &p);
    select_task(t); catch_signal(p, SIGUSR1);
    struct trap_frame tf = user_frame(t), restored;
    tf.eflags |= (1u << 16) | (1u << 18) | (1u << 10); /* RF/AC/DF */
    struct ciuki_siginfo info = { .signo = SIGUSR1, .sender_pid = (int32_t)p->pid };
    struct ciuki_signal_frame frame, edit;
    uint32_t address;
    CHECK(!sigframe_build(t, &tf, &p->actions[SIGUSR1], &info, 0x1234567887654321ull, &frame, &address));
    CHECK(sizeof(frame) == 320 && sizeof(frame.context) == 256 && !(address & 3));
    CHECK(address == tf.user_esp - sizeof(frame));
    CHECK(frame.siginfo_ptr == address + offsetof(struct ciuki_signal_frame, info));
    CHECK(frame.context_ptr == address + offsetof(struct ciuki_signal_frame, context));
    CHECK(frame.context.gregs[CIUKI_REG_ESP] == tf.user_esp && frame.context.gregs[CIUKI_REG_USER_ESP] == tf.user_esp);
    CHECK(frame.context.gregs[CIUKI_REG_EAX] == (uint32_t)-EINTR && frame.token == 0x1234567887654321ull);
    struct sig_active active = { .tid = t->tid, .address = address, .tls = t->tls, .original = frame };
    t->in_handler = true;
    edit = frame; CHECK(!sigframe_validate(t, &active, address, &edit, &restored));
    CHECK(restored.eflags == tf.eflags && restored.eax == tf.eax);
#define BAD(field, value) do { edit = frame; edit.field = (value); CHECK(sigframe_validate(t, &active, address, &edit, &restored) == -EINVAL); } while (0)
    BAD(token, frame.token + 1); BAD(size, frame.size - 1); BAD(version, frame.version + 1);
    BAD(restorer, frame.restorer + 1); BAD(signo, SIGUSR2); BAD(siginfo_ptr, 0); BAD(context_ptr, 0);
    BAD(info.sender_pid, 0); BAD(info.reserved, 1); BAD(context.size, 0); BAD(context.flags, 1);
    BAD(context.link, 1); BAD(context.stack_base, 0); BAD(context.stack_bytes, 0); BAD(context.stack_flags, 1);
    BAD(context.cr2, 1); BAD(context.fp_format, 0);
    const unsigned fixed[] = { CIUKI_REG_GS, CIUKI_REG_FS, CIUKI_REG_ES, CIUKI_REG_DS,
        CIUKI_REG_CS, CIUKI_REG_SS, CIUKI_REG_VECTOR, CIUKI_REG_ERROR };
    for (unsigned i = 0; i < ARRAY_SIZE(fixed); i++) BAD(context.gregs[fixed[i]], 8);
    const unsigned flag_bits[] = { 1, 3, 5, 9, 12, 13, 14, 15, 16, 17, 19, 20, 21, 22, 31 };
    for (unsigned i = 0; i < ARRAY_SIZE(flag_bits); i++)
        BAD(context.gregs[CIUKI_REG_EFLAGS], tf.eflags ^ (1u << flag_bits[i]));
    BAD(context.gregs[CIUKI_REG_EIP], CIUKI_MAIN_STACK_LIMIT);
    BAD(context.gregs[CIUKI_REG_EIP], CIUKI_IMAGE_BASE + PAGE_SIZE);
    BAD(context.gregs[CIUKI_REG_ESP], tf.user_esp - 4);
    edit = frame; edit.context.gregs[CIUKI_REG_ESP] = edit.context.gregs[CIUKI_REG_USER_ESP] = CIUKI_MAIN_STACK_LIMIT;
    CHECK(sigframe_validate(t, &active, address, &edit, &restored) == -EINVAL);
    for (unsigned i = 0; i < sizeof(edit.context.reserved); i++) BAD(context.reserved[i], 1);
    for (unsigned i = 0; i < 64; i++) if (!(PROC_SIGNAL_SET & (UINT64_C(1) << i))) BAD(context.mask, UINT64_C(1) << i);
    const unsigned fp_reserved[] = { 2, 3, 6, 7, 10, 11, 26, 27 };
    for (unsigned i = 0; i < ARRAY_SIZE(fp_reserved); i++) BAD(context.fp_state[fp_reserved[i]], 1);
    BAD(context.fp_state[19], 0x80); BAD(context.fp_state[0], 0xff); BAD(context.fp_state[1], 0x80);
    edit = frame; CHECK(sigframe_validate(t, &active, address + 4, &edit, &restored) == -EINVAL);
    active.tid++; CHECK(sigframe_validate(t, &active, address, &edit, &restored) == -EINVAL); active.tid--;
    active.tls++; CHECK(sigframe_validate(t, &active, address, &edit, &restored) == -EINVAL); active.tls--;
    t->in_handler = false; CHECK(sigframe_validate(t, &active, address, &edit, &restored) == -EINVAL); t->in_handler = true;
    edit = frame;
    edit.context.gregs[CIUKI_REG_EAX] = 17;
    edit.context.gregs[CIUKI_REG_EIP] += 4;
    edit.context.gregs[CIUKI_REG_EFLAGS] ^= USER_FLAGS_EDITABLE;
    edit.context.mask = PROC_SIGNAL_SET;
    memset(edit.context.fp_state + 12, 0xff, 6); memset(edit.context.fp_state + 20, 0xff, 6);
    CHECK(!sigframe_validate(t, &active, address, &edit, &restored));
    CHECK(restored.eax == 17 && !(edit.context.mask & CIUKI_SIGBIT(SIGKILL)));
    CHECK(!sf_word(edit.context.fp_state + 12) && !sf_word(edit.context.fp_state + 20));
    t->in_handler = false;
    tf.user_esp = t->stack_base + sizeof(frame) - 1;
    CHECK(sigframe_build(t, &tf, &p->actions[SIGUSR1], &info, 1, &frame, &address) == -EFAULT);
    tf.user_esp = t->stack_base + sizeof(frame);
    CHECK(!sigframe_build(t, &tf, &p->actions[SIGUSR1], &info, 1, &frame, &address) && address == t->stack_base);
    tf.user_esp += 3;
    CHECK(!sigframe_build(t, &tf, &p->actions[SIGUSR1], &info, 1, &frame, &address) && address == t->stack_base);
    tf.user_esp = 0;
    CHECK(sigframe_build(t, &tf, &p->actions[SIGUSR1], &info, 1, &frame, &address) == -EFAULT);
    destroy_signal_process(p);
    puts("signal frames: ABI layout/token/alignment/exhaustion, every immutable/privileged edit, FPU sanitization PASS");
#undef BAD
}
static void test_fp(void)
{
    uint8_t fx[512], out[108], back[512];
    for (unsigned top = 0; top < 8; top++) {
        memset(fx, 0, sizeof(fx)); fp_put16(fx, 0x037f); fp_put16(fx + 2, (uint16_t)(top << 11));
        /* logical slots: zero, normal, infinity, denormal, unnormal, empty,
         * negative zero, NaN. Physical FTW must follow TOP. */
        for (unsigned i = 0; i < 8; i++) if (i != 5) fx[4] |= (uint8_t)(1u << ((top + i) & 7));
        fx[32 + 16 + 7] = 0x80; fp_put16(fx + 32 + 16 + 8, 0x3fff);
        fx[32 + 32 + 7] = 0x80; fp_put16(fx + 32 + 32 + 8, 0x7fff);
        fx[32 + 48] = 1;
        fx[32 + 64] = 1; fp_put16(fx + 32 + 64 + 8, 0x4000);
        fp_put16(fx + 32 + 96 + 8, 0x8000);
        fx[32 + 112 + 7] = 0xc0; fp_put16(fx + 32 + 112 + 8, 0x7fff);
        const unsigned tags[] = { 1, 0, 2, 2, 2, 3, 1, 2 };
        fpu_signal_to_fnsave(out, fx, true);
        for (unsigned i = 0; i < 8; i++) {
            CHECK(((fp_u16(out + 8) >> (((top + i) & 7) * 2)) & 3) == tags[i]);
            CHECK(!memcmp(out + 28 + i * 10, fx + 32 + i * 16, 10));
        }
        fpu_signal_from_fnsave(back, out, true);
        CHECK(back[4] == fx[4] && fp_u16(back + 2) == fp_u16(fx + 2));
        for (unsigned i = 0; i < 8; i++) CHECK(!memcmp(back + 32 + i * 16, fx + 32 + i * 16, 10));
    }
    for (unsigned mode = 0; mode < 2; mode++) {
        /* Intel SDM Vol. 3A sections 2.5, 9.2.1 and Chapter 6's #NM/#MF/#AC
         * entries: normalize firmware state before first x87 use,
         * then arm TS for lazy ownership. Preserve paging/WP/other bits. */
        for (unsigned flags = 0; flags < 32; flags++) {
            uint32_t firmware = 0x80010011u;
            if (flags & 1) firmware |= CR0_MP;
            if (flags & 2) firmware |= CR0_NE;
            if (flags & 4) firmware |= CR0_AM;
            if (flags & 8) firmware |= CR0_EM;
            if (flags & 16) firmware |= CR0_TS;
            fake_cr0 = firmware;
            fake_cr4 = (1u << 7) | CR4_OSFXSR | CR4_OSXMMEXCPT;
            g_cpu_fxsr = mode; fpu_init();
            CHECK(fake_cr0 == ((firmware & ~CR0_EM) | CR0_MP | CR0_NE | CR0_AM | CR0_TS));
            CHECK(fake_cr4 == (1u << 7));
        }
        struct task a = { .fpu_area = task_fp[0] }, b = { .fpu_area = task_fp[1] };
        g_current = &a; fpu_handle_nm(); CHECK(fpu_is_owner(&a));
        hardware_fp[mode ? 32 : 28] = 0x5a;
        unsigned saves = hardware_saves;
        g_current = &b; fpu_signal_export(&b, out);
        CHECK(hardware_saves == saves + 1 && !owner && a.fpu_valid);
        CHECK(!out[28] && fp_u16(out) == 0x037f && fp_u16(out + 8) == 0xffff);
        fpu_signal_export(&a, out); CHECK(out[28] == 0x5a);
        g_current = &a; fpu_signal_reset(&a); fpu_handle_nm();
        CHECK(!hardware_fp[mode ? 32 : 28]);
        unsigned restores = hardware_restores;
        fpu_signal_import(&a, out);
        CHECK(!owner && a.fpu_valid && hardware_restores == restores && (fake_cr0 & CR0_TS));
        fpu_handle_nm(); CHECK(hardware_restores == restores + 1 && hardware_fp[mode ? 32 : 28] == 0x5a);
        fpu_signal_export(&a,out);
        if(mode) {
            memset(a.fpu_area+24,0x6a,8);memset(a.fpu_area+160,0xb7,352);
        }
        out[28]=0x27;fpu_x87_import(&a,out);
        CHECK(!owner && a.fpu_valid && (fake_cr0&CR0_TS));
        CHECK(a.fpu_area[mode?32:28]==0x27);
        if(mode) {
            for(unsigned i=24;i<32;i++) CHECK(a.fpu_area[i]==0x6a);
            for(unsigned i=160;i<512;i++) CHECK(a.fpu_area[i]==0xb7);
        }
        fpu_task_release(&a);
    }
    g_current = &controller;
    puts("signal x87: all TOP/tag classes, FXSR/FNSAVE, actual lazy owner, first-use/reset/import isolation PASS");
}
static void test_fault_mapping(void)
{
    const struct { uint32_t vector, error, signal, code, address; } cases[] = {
        { 0, 0, SIGFPE, FPE_INTDIV, CIUKI_IMAGE_BASE },
        { 6, 0, SIGILL, ILL_ILLOPC, CIUKI_IMAGE_BASE },
        { 13, 0x28, SIGSEGV, SEGV_ACCERR, CIUKI_IMAGE_BASE },
        { 14, 4, SIGSEGV, SEGV_MAPERR, CIUKI_MMAP_BASE },
        { 14, 7, SIGSEGV, SEGV_ACCERR, CIUKI_MMAP_BASE },
        { 16, 0, SIGFPE, CIUKI_SI_X87, CIUKI_IMAGE_BASE },
        { 17, 0, SIGBUS, BUS_ADRALN, 0 },
        { 19, 0, SIGSEGV, SEGV_ACCERR, CIUKI_IMAGE_BASE },
        { 3, 0, SIGSEGV, SEGV_ACCERR, CIUKI_IMAGE_BASE }
    };
    for (unsigned i = 0; i < ARRAY_SIZE(cases); i++) {
        struct trap_frame tf = { .vector = cases[i].vector, .err = cases[i].error, .eip = CIUKI_IMAGE_BASE };
        struct ciuki_siginfo info;
        proc_signal_fault_info(&tf, CIUKI_MMAP_BASE, &info);
        CHECK(info.signo == (int32_t)cases[i].signal && info.code == (int32_t)cases[i].code);
        CHECK(info.vector == cases[i].vector && info.trap_error == cases[i].error && info.fault_addr == cases[i].address);
        CHECK(!info.sender_pid && !info.error && !info.reserved);
    }
    puts("signal faults: DE/UD/GP/PF absent+protection/MF/AC/other exact siginfo mapping PASS");
}
static void test_decisions(void)
{
    struct process *p;
    struct proc_thread *t = signal_process(proc_supervisor(), &p);
    select_task(t); catch_signal(p, SIGUSR1);
    unsigned cases = 0;
    for (unsigned caught = 0; caught < 2; caught++) {
        t->pending = 0; t->task->state = T_BLOCKED;
        if (caught) {
            proc_signal_post(p, t, SIGUSR1, p->pid);
            CHECK(t->task->state == T_READY);
        }
        for (unsigned kind = SIGNAL_WAIT_I; kind <= SIGNAL_WAIT_DEFER; kind++)
            for (unsigned commit = 0; commit < 2; commit++)
                for (unsigned issued = 0; issued < 2; issued++)
                    for (unsigned progress = 0; progress < 2; progress++) {
                        enum signal_wait_decision expect = SIGNAL_WAIT_CONTINUE;
                        if (caught && !progress) {
                            if (kind == SIGNAL_WAIT_I) expect = issued ? SIGNAL_WAIT_DRAIN : SIGNAL_WAIT_EINTR;
                            if (kind == SIGNAL_WAIT_D && !commit && !issued) expect = SIGNAL_WAIT_EINTR;
                        }
                        CHECK(proc_signal_decide(caught, kind, commit, issued, progress) == expect);
                        CHECK(proc_signal_wait(t, kind, commit, issued, progress) == expect);
                        cases++;
                    }
    }
    for (unsigned kind = SIGNAL_WAIT_I; kind <= SIGNAL_WAIT_DEFER; kind++) {
        t->mask = CIUKI_SIGBIT(SIGUSR1);
        CHECK(proc_signal_wait(t, kind, false, false, 0) == SIGNAL_WAIT_CONTINUE);
        t->mask = 0; t->in_handler = true;
        CHECK(proc_signal_wait(t, kind, false, false, 0) == SIGNAL_WAIT_CONTINUE);
        t->in_handler = false;
    }
    CHECK(proc_signal_read_result(17, true, false, -EIO) == 17);
    CHECK(proc_signal_read_result(0, true, true, 4096) == -EINTR);
    CHECK(proc_signal_read_result(0, true, false, 4096) == -EIO);
    CHECK(proc_signal_read_result(0, false, true, 4096) == 4096);
    destroy_signal_process(p);
    printf("signal interruption: %u decision rows and pending-signal helper rows, fake scheduler wake, masked/handler suppression, close/dup2 deferral, issued-read drain/result priority PASS\n", cases);
}
static struct proc_thread *wait_target;
static unsigned wait_steps;
static void send_while_waiting(void)
{
    if (++wait_steps == 1) proc_signal_post(wait_target->process, wait_target, SIGUSR2, wait_target->process->pid);
    if (wait_steps == 4) {
        struct ww_key key = wait_target->word_wait.key;
        ww_wake(&key, 1);
    }
}
/* f5-19b (review 1025 #1): the Win16 frame re-check follows every hook
 * that can block on the return path (a Win32 suspension parks the thread in
 * w32_user_return), so a selector freed meanwhile ends RUN by name. */
static void destroy_signal_process(struct process *p);
static unsigned return_order, w32_return_step, win16_resume_step;
void w32_user_return(struct proc_thread *t, struct trap_frame *tf) { (void)t; (void)tf; w32_return_step = ++return_order; }
void w32_win16_resume(struct trap_frame *tf) { (void)tf; win16_resume_step = ++return_order; }
static void test_win16_resume_after_blocking_hooks(void)
{
    struct process *p;
    struct proc_thread *t = signal_process(proc_supervisor(), &p);
    select_task(t);
    struct trap_frame tf = user_frame(t);
    p->personality = PROC_WIN32; t->task->w16_run = true;
    proc_signal_return_to_user(&tf);
    CHECK(w32_return_step == 1 && win16_resume_step == 2);
    t->task->w16_run = false; return_order = w32_return_step = win16_resume_step = 0;
    proc_signal_return_to_user(&tf);                     /* outside RUN: no re-check */
    CHECK(w32_return_step == 1 && !win16_resume_step);
    p->personality = PROC_NATIVE;
    destroy_signal_process(p);
    puts("signal win16: frame re-check after the blocking Win32 return hook, none outside RUN PASS");
}
static void test_delivery(void)
{
    struct process *p;
    struct proc_thread *t = signal_process(proc_supervisor(), &p);
    select_task(t); catch_signal(p, SIGUSR1); catch_signal(p, SIGUSR2);
    struct trap_frame tf = user_frame(t), original = tf;
    t->mask = CIUKI_SIGBIT(SIGINT);
    proc_signal_post(p, t, SIGUSR1, p->pid);
    CHECK(proc_signal_caught(t));
    proc_signal_return_to_user(&tf);
    CHECK(t->in_handler && tf.eip == p->actions[SIGUSR1].handler);
    CHECK((t->mask & (CIUKI_SIGBIT(SIGUSR1) | CIUKI_SIGBIT(SIGINT))) == t->mask);
    uint32_t active_address = tf.user_esp;
    struct ciuki_signal_frame frame;
    CHECK(!ua_read(p->memory, &frame, active_address, sizeof(frame)));
    CHECK(frame.context.gregs[CIUKI_REG_EAX] == original.eax && frame.context.mask == CIUKI_SIGBIT(SIGINT));
    uint32_t word = CIUKI_IMAGE_BASE + PAGE_SIZE + 64;
    put_word(p->memory, word, 0);
    wait_target = t; wait_steps = 0; on_schedule = send_while_waiting;
    CHECK(proc_wait_word(word, 0, 0, CLOCK_MONOTONIC) == 0 && wait_steps == 4);
    on_schedule = 0;
    CHECK(t->pending == CIUKI_SIGBIT(SIGUSR2) && !proc_signal_caught(t));
    proc_signal_return_to_user(&tf); CHECK(tf.user_esp == active_address);
    proc_signal_sigreturn(&tf, active_address);
    CHECK(!t->in_handler && tf.eax == original.eax && tf.eip == original.eip && t->mask == CIUKI_SIGBIT(SIGINT));
    CHECK(proc_signal_caught(t));
    proc_signal_return_to_user(&tf); CHECK(t->in_handler);
    CHECK(!ua_read(p->memory, &frame, tf.user_esp, sizeof(frame)) && frame.signo == SIGUSR2);
    uint64_t last_token = frame.token;
    proc_signal_sigreturn(&tf, tf.user_esp);
    wait_steps = 0; on_schedule = send_while_waiting;
    CHECK(proc_wait_word(word, 0, 0, CLOCK_MONOTONIC) == -EINTR && wait_steps == 1);
    on_schedule = 0;
    tf.eax = (uint32_t)-EINTR;
    proc_signal_return_to_user(&tf);
    CHECK(!ua_read(p->memory, &frame, tf.user_esp, sizeof(frame)) && frame.token != last_token);
    CHECK(frame.context.gregs[CIUKI_REG_EAX] == (uint32_t)-EINTR);
    struct trap_frame sr = tf;
    sr.eax = CIUKI_SYS_SIGRETURN; sr.ebx = tf.user_esp;
    CHECK(proc_signal_syscall(&sr) && sr.eax == (uint32_t)-EINTR && !t->in_handler);
    destroy_signal_process(p);
    puts("signal delivery: frame copy, handler wait no EINTR/nesting, deferred catcher, outside wait EINTR, sigreturn EAX PASS");
}
static bool sleep_paced_peers;
static uint64_t sleep_started;
static unsigned sleep_injections;
static void interrupt_sleep(void)
{
    CHECK(wait_target->task->state == T_BLOCKED);
    /* Reproduce the production probe's P_INTERACTIVE 1 ms polling, three
     * P_NORMAL background peers and first_tick+10 injection into a blocked
     * 20 ms nanosleep. Start at the actual block, undoing the fixture's
     * schedule() increment; all subsequent 1 ms ticks use sched_tick().
     *
     * POSIX permits delayed dispatch after expiry to finish the sleep:
     * https://pubs.opengroup.org/onlinepubs/9799919799/functions/nanosleep.html
     * Icount measures guest instruction time, not host serial wall time:
     * https://www.qemu.org/docs/master/devel/tcg-icount.html
     * Decision: pace the probe's peers, retaining the 20 ms/EINTR contract. */
    g_ticks = sleep_started;
    uint32_t saved_cr3 = host_cr3, saved_tls = tls_base;
    struct task peers[3] = { 0 }, probe = { 0 }, idle = { 0 };
    struct task *sleeper = wait_target->task;
    struct task *old_next = sleeper->all_next;
    idle.prio = P_IDLE;
    idle.state = T_BLOCKED;
    idle_task = &idle;
    probe.prio = P_INTERACTIVE;
    probe.state = T_BLOCKED;
    probe.generation=1; ktimer_wait_task(&probe,g_ticks+1);
    all_tasks = &probe;
    probe.all_next = sleeper;
    sleeper->all_next = &peers[0];
    for (unsigned i = 0; i < ARRAY_SIZE(peers); i++) {
        peers[i].prio = P_NORMAL;
        peers[i].state = T_READY;
        peers[i].user = true;
        peers[i].all_next = i + 1 < ARRAY_SIZE(peers) ? &peers[i + 1] : 0;
        rq_push(&peers[i]);
    }
    sleep_injections = 0;
    timing_schedule();
    unsigned turns = 0;
    while (g_current != sleeper) {
        CHECK(++turns < 1000 && g_ticks < sleep_started + 100);
        if (g_current == &probe) {
            if (!sleep_injections && sleeper->state == T_BLOCKED && g_ticks >= sleep_started + 10) {
                CHECK(g_ticks == sleep_started + 10);
                CHECK(proc_signal_thread_kill(wait_target->process, wait_target->tid, SIGUSR1) == 0);
                CHECK(sleeper->state == T_READY && !sleeper->wake_tick);
                /* proc_test.c's task_start changes the state only. Enqueue
                 * exactly as production task_start does after that change. */
                rq_push(sleeper);
                sleep_injections++;
            }
            timing_sleep_ms(1);
        } else if (g_current != &idle && sleep_paced_peers) {
            timing_sleep_ms(1);
        } else {
            /* A spinning peer consumes its real 10-tick quantum. Sleeping
             * peers voluntarily switch before a timer quantum elapses. */
            do { g_ticks++; timing_tick();
        for(unsigned n=0;signal_work && n<1024;n++) { kwork_fn fn=signal_work; signal_work=0;fn(signal_work_arg); } } while (!g_need_resched);
            timing_schedule();
        }
    }
    CHECK(sleep_injections == 1);
    /* Higher-priority timer wakes now preempt each busy peer. The normal
     * sleeper gets a turn after at most the three queued peers. */
    CHECK(g_ticks - sleep_started >= 10 && g_ticks - sleep_started <= 13);
    if (sleep_paced_peers) CHECK(g_ticks - sleep_started == 10);
    for (unsigned i = 0; i < SCHED_LEVELS; i++) rq_head[i] = rq_tail[i] = 0;
    all_tasks = idle_task = 0;
    fixture_cancel_timers(&probe);fixture_cancel_timers(&idle);
    for(unsigned i=0;i<ARRAY_SIZE(peers);i++)fixture_cancel_timers(&peers[i]);
    sleeper->all_next = old_next;
    host_cr3 = saved_cr3;
    tls_base = saved_tls;
    g_need_resched = false;
}
static void test_nanosleep_reporting(bool payload_paces_peers)
{
    for (unsigned paced = 0; paced < 2; paced++) {
        struct process *p;
        struct proc_thread *t = signal_process(proc_supervisor(), &p);
        select_task(t); catch_signal(p, SIGUSR1);
        uint32_t request_va = CIUKI_IMAGE_BASE + PAGE_SIZE + 64;
        uint32_t remaining_va = request_va + sizeof(struct ciuki_timespec);
        struct ciuki_timespec request = { .tv_nsec = 20000000 }, remaining;
        CHECK(!ua_write(p->memory, request_va, &request, sizeof(request)));
        wait_target = t; sleep_started = g_ticks;
        sleep_paced_peers = paced && payload_paces_peers;
        on_schedule = interrupt_sleep;
        int result = file_nanosleep(request_va, remaining_va);
        on_schedule = 0;
        CHECK(result == -EINTR);
        CHECK(!ua_read(p->memory, &remaining, remaining_va, sizeof(remaining)));
        CHECK(!remaining.tv_sec && !remaining.reserved);
        CHECK(remaining.tv_nsec == (int32_t)((20 - (g_ticks - sleep_started)) * 1000000));
        /* Mirror the dispatcher's completed-result assignment, then use
         * production handler delivery and sigreturn, with no context edit. */
        struct trap_frame tf = user_frame(t);
        tf.eax = (uint32_t)result;
        proc_signal_return_to_user(&tf);
        CHECK(t->in_handler);
        struct ciuki_signal_frame frame;
        uint32_t address = tf.user_esp;
        CHECK(!ua_read(p->memory, &frame, address, sizeof(frame)));
        CHECK(frame.context.gregs[CIUKI_REG_EAX] == (uint32_t)result);
        CHECK(!ua_read(p->memory, &remaining, remaining_va, sizeof(remaining)));
        CHECK(remaining.tv_nsec == (int32_t)((20 - (g_ticks - sleep_started)) * 1000000));
        proc_signal_sigreturn(&tf, address);
        CHECK(!t->in_handler && tf.eax == (uint32_t)result);
        printf("signal nanosleep timing: peers=%s inject_ms=10 resume_ms=%u serial_bytes=0 result=%d saved_eax=%08x resumed_eax=%08x remainder_ns=%d PASS\n",
               paced ? "payload" : "legacy-spin", (unsigned)(g_ticks - sleep_started),
               result, frame.context.gregs[CIUKI_REG_EAX], tf.eax, remaining.tv_nsec);
        destroy_signal_process(p);
    }
}
static void test_syscalls(void)
{
    struct process *p;
    struct proc_thread *t = signal_process(proc_supervisor(), &p);
    select_task(t);
    uint32_t va = CIUKI_IMAGE_BASE + PAGE_SIZE + 64, old = va + 64;
    struct ciuki_sigaction action = { .handler = CIUKI_IMAGE_BASE + 16, .restorer = CIUKI_IMAGE_BASE + 32,
        .flags = SA_SIGINFO, .mask = CIUKI_SIGBIT(SIGKILL) | CIUKI_SIGBIT(SIGUSR2) };
    CHECK(!ua_write(p->memory, va, &action, sizeof(action)));
    CHECK(proc_sigaction(SIGUSR1, va, CIUKI_IMAGE_BASE) == -EFAULT && !p->actions[SIGUSR1].handler);
    CHECK(proc_sigaction(SIGKILL, va, 0) == -EINVAL);
    CHECK(proc_sigaction(SIGKILL, 0, old) == 0);
    CHECK(proc_sigaction(1, va, 0) == -EINVAL);
    CHECK(!proc_sigaction(SIGUSR1, va, old));
    CHECK(p->actions[SIGUSR1].mask == CIUKI_SIGBIT(SIGUSR2));
    struct ciuki_sigaction saved = p->actions[SIGUSR1];
    for (unsigned variant = 0; variant < 5; variant++) {
        action = saved;
        if (variant == 0) action.reserved = 1;
        if (variant == 1) action.flags = 1;
        if (variant == 2) action.mask = 1;
        if (variant == 3) action.handler = CIUKI_IMAGE_BASE + PAGE_SIZE;
        if (variant == 4) action.restorer = CIUKI_MAIN_STACK_LIMIT;
        CHECK(!ua_write(p->memory, va, &action, sizeof(action)));
        CHECK(proc_sigaction(SIGUSR1, va, 0) == -EINVAL && !memcmp(&saved, &p->actions[SIGUSR1], sizeof(saved)));
    }
    uint64_t mask = PROC_SIGNAL_SET;
    CHECK(!ua_write(p->memory, va, &mask, sizeof(mask)));
    CHECK(proc_sigprocmask(SIG_SETMASK, va, CIUKI_IMAGE_BASE) == -EFAULT && !t->mask);
    CHECK(!proc_sigprocmask(SIG_SETMASK, va, old) && t->mask == (PROC_SIGNAL_SET & ~CIUKI_SIGBIT(SIGKILL)));
    CHECK(!proc_sigprocmask(UINT32_MAX, 0, old));
    CHECK(proc_sigprocmask(UINT32_MAX, va, 0) == -EINVAL);
    mask = 1; CHECK(!ua_write(p->memory, va, &mask, sizeof(mask)));
    CHECK(proc_sigprocmask(SIG_BLOCK, va, 0) == -EINVAL);
    mask = CIUKI_SIGBIT(SIGUSR1); CHECK(!ua_write(p->memory, va, &mask, sizeof(mask)));
    proc_signal_post(p, t, SIGUSR1, p->pid); CHECK(!proc_signal_caught(t));
    CHECK(!proc_sigprocmask(SIG_UNBLOCK, va, 0) && proc_signal_caught(t));
    p->actions[SIGPIPE].handler = SIG_IGN; proc_signal_pipe(t); CHECK(!(t->pending & CIUKI_SIGBIT(SIGPIPE)));
    p->actions[SIGPIPE].handler = SIG_DFL; proc_signal_pipe(t); CHECK(t->pending & CIUKI_SIGBIT(SIGPIPE));
    destroy_signal_process(p);
    puts("signal syscalls: single-snapshot validation/no mutation on failure, mask operations, SIGPIPE PASS");
}
static void test_fatal(void)
{
    native_reports = 0;
    for (unsigned variant = 0; variant < 8; variant++) {
        struct process *p;
        struct proc_thread *t = signal_process(proc_supervisor(), &p);
        select_task(t); catch_signal(p, SIGSEGV); catch_signal(p, SIGUSR1);
        struct trap_frame tf = user_frame(t);
        tf.vector = 14; tf.err = 4;
        if (variant == 0) p->actions[SIGSEGV].handler = SIG_DFL;
        if (variant == 1) t->mask = CIUKI_SIGBIT(SIGSEGV);
        if (variant == 2) p->actions[SIGSEGV].handler = SIG_IGN;
        if (variant == 3) t->in_handler = true;
        if (variant == 4) tf.user_esp = t->stack_base;
        expect_exit = true;
        if (!setjmp(exited)) {
            if (variant < 5) proc_signal_fault(&tf, CIUKI_MMAP_BASE);
            else if (variant == 5) proc_signal_sigreturn(&tf, tf.user_esp);
            else {
                t->in_handler = true; t->in_syscall = true; t->task->state = T_BLOCKED;
                proc_signal_post(p, t, variant == 6 ? SIGTERM : SIGKILL, p->pid);
                proc_signal_return_to_user(&tf);
            }
            CHECK(false);
        }
        expect_exit = false;
        CHECK(p->state == PROC_STOPPING && p->status == (variant == 6 ? SIGTERM : variant == 7 ? SIGKILL : SIGSEGV));
        t->in_syscall = false;
        destroy_signal_process(p);
    }
    /* Variants 0-3 died of the fault itself and were reported; a caught
     * fault, a bad stack frame and signals sent with kill are not reports. */
    CHECK(native_reports == 4 && native_report_vector == 14 && native_report_address == CIUKI_MMAP_BASE);
    {
        struct process *p;
        struct proc_thread *t = signal_process(proc_supervisor(), &p);
        select_task(t); catch_signal(p, SIGSEGV);
        struct trap_frame tf = user_frame(t);
        tf.vector = 14; tf.err = 4;
        unsigned before = native_reports;
        proc_signal_fault(&tf, CIUKI_MMAP_BASE);
        CHECK(native_reports == before && p->state == PROC_LIVE && t->in_handler);   /* delivered, not dead */
        destroy_signal_process(p);
    }
    puts("signal fatal: default/blocked/ignored/handler fault, bad stack, forged return, handler TERM/KILL PASS");
}
static uint32_t payload_u32(const uint8_t *data, size_t size, size_t offset)
{
    uint32_t value;
    CHECK(offset <= size && size - offset >= sizeof(value));
    memcpy(&value, data + offset, sizeof(value));
    return value;
}
static bool payload_paces_survivors(const uint8_t *data, size_t size)
{
    /* Interpret only mode 20's tiny progress loop in the assembled ELF.
     * This connects the timing regression to the delivered payload rather
     * than assuming that peers yield. It is not a ring-3/x87 emulator. */
    uint32_t result_va = CIUKI_IMAGE_BASE + 4 * PAGE_SIZE;
    size_t ip = 0;
    for (size_t i = PAGE_SIZE; i + 13 <= size; i++) {
        if (data[i] != 0x83 || data[i + 1] != 0x3d || data[i + 6] != 20)
            continue;
        if (payload_u32(data, size, i + 2) != result_va) continue;
        size_t branch = i + 7;
        CHECK(data[branch] == 0x0f && data[branch + 1] == 0x84);
        int64_t target = (int64_t)branch + 6 + (int32_t)payload_u32(data, size, branch + 2);
        CHECK(target >= PAGE_SIZE && (uint64_t)target < size);
        ip = (size_t)target;
        break;
    }
    CHECK(ip);
    uint32_t eax = 0, ebx = 0;
    unsigned progress = 0, sleeps = 0;
    bool zero = false;
    for (unsigned steps = 0; steps < 64; steps++) {
        CHECK(ip + 10 <= size);
        if (data[ip] == 0xc7 && data[ip + 1] == 5) {
            CHECK(payload_u32(data, size, ip + 2) == result_va + 4);
            CHECK(payload_u32(data, size, ip + 6) == 1);
            ip += 10;
        } else if (data[ip] == 0xff && data[ip + 1] == 5) {
            CHECK(payload_u32(data, size, ip + 2) == result_va + 124);
            progress++;
            ip += 6;
        } else if (data[ip] == 0xb8 || data[ip] == 0xbb) {
            uint32_t value = payload_u32(data, size, ip + 1);
            if (data[ip] == 0xb8) eax = value; else ebx = value;
            ip += 5;
        } else if (data[ip] == 0xcd && data[ip + 1] == 0x80) {
            CHECK(eax == CIUKI_SYS_SLEEP_MS && ebx == 1);
            CHECK(progress == ++sleeps);
            if (sleeps == 2) return true;
            eax = 0;
            ip += 2;
        } else if (data[ip] == 0x83 && data[ip + 1] == 0x3d) {
            CHECK(payload_u32(data, size, ip + 2) == result_va + 140);
            zero = data[ip + 6] == 0; /* RELEASE remains zero while probing. */
            ip += 7;
        } else if (data[ip] == 0x74) {
            int8_t displacement = (int8_t)data[ip + 1];
            ip += 2;
            if (zero) ip = (size_t)((int64_t)ip + displacement);
        } else {
            CHECK(false);
        }
    }
    CHECK(progress > 1 && !sleeps);
    return false; /* Original tight loop consumes complete timer quanta. */
}
static void test_signal_payload(const char *path)
{
    FILE *f = fopen(path, "rb"); CHECK(f);
    CHECK(!fseek(f, 0, SEEK_END)); long size = ftell(f);
    CHECK(size > 0 && size < 8 * PAGE_SIZE); rewind(f);
    uint8_t *data = malloc((size_t)size); CHECK(data);
    CHECK(fread(data, 1, (size_t)size, f) == (size_t)size); fclose(f);
    struct ciuki_file file = { .cookie = data, .bytes = (uint32_t)size, .read = real_payload_read };
    struct elf_image image;
    CHECK(!elf_validate(&file, &image) && image.entry == CIUKI_IMAGE_BASE && image.count == 2);
    struct uaddr u; CHECK(!ua_init(&u, &u) && !elf_load(&file, &image, &u));
    CHECK(ua_range(&u, image.entry, 1, PROT_EXEC));
    CHECK(ua_range(&u, CIUKI_IMAGE_BASE + 4 * PAGE_SIZE, PAGE_SIZE, PROT_READ | PROT_WRITE));
    CHECK(!get_word(&u, CIUKI_IMAGE_BASE + 4 * PAGE_SIZE));
    ua_destroy(&u);
    test_nanosleep_reporting(payload_paces_survivors(data, (size_t)size));
    free(data);
    printf("signal NASM ELF: bytes=%ld production parser/load PASS (execution not run)\n", size);
}
int main(int argc, char **argv)
{
    ram = calloc(HOST_PAGES, PAGE_SIZE); CHECK(ram);
    controller.state = T_RUNNING; g_current = &controller; proc_init();
    g_cpu_fxsr = true; fpu_init();
    test_pending(); test_frames(); test_fp(); test_fault_mapping(); test_decisions();
    test_win16_resume_after_blocking_hooks(); test_delivery(); test_syscalls(); test_fatal();
    if (argc == 2) test_signal_payload(argv[1]);
    test_focused_budget();
    g_current = &controller;
    struct proc_ledger l; proc_snapshot(&l);
    CHECK(l.processes == 1 && !l.threads && !l.zombies && !pages_used && heap_blocks == 1);
    printf("signal final: checks=%u pages=0 threads=0 zombies=0 PASS\n", checks);
    free(ram);
    return 0;
}
