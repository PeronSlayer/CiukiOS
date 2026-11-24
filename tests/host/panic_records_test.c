/* fx-hlpanic: the production panic paths of core/output.c (panic,
 * panic_frame, df_handler) on fake serial, black-box and network-log panic
 * sinks: every PANIC record follows a group=context record (task, interrupt
 * flag at entry, the open interrupt-off section from crit_snapshot, the last
 * system call) and a group=stack record (the EBP caller chain of the current
 * kernel stack, bounded by the task's stack), each within the 240-byte
 * record limit, on all three sinks, in the same order.
 * Build with -fno-omit-frame-pointer (the kernel's own flag).
 * SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <sys/mman.h>
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/task.h>
#include <ciuki/arch.h>
#include <ciuki/init.h>
#include <ciuki/fatal.h>

static unsigned failures;
#define CHECK(x) do { if (!(x)) { printf("FAIL panic records line %d: %s\n", __LINE__, #x); failures++; } } while (0)
struct task *g_current;
struct tss g_tss;
struct ciuki_boot_info g_boot;
static uint32_t eflags = 0x200;
static uint32_t test_irq_save(void) { uint32_t f = eflags; eflags = 0; return f; }
static void test_irq_restore(uint32_t f) { eflags = f; }
static void test_cli(void) { eflags = 0; }
static void test_hlt(void) { abort(); }
static uint32_t test_read_cr2(void) { return 0x0badc0deu; }
#undef irq_save
#define irq_save test_irq_save
#define irq_restore test_irq_restore
#define cli test_cli
#define hlt test_hlt
#define read_cr2 test_read_cr2

#define SINK_LINES 16
struct sink { unsigned n; char line[SINK_LINES][300]; };
static struct sink serial, blackbox, netlog;
static void sink_put(struct sink *s, const char *text, size_t n)
{
    CHECK(s->n < SINK_LINES && n < sizeof(s->line[0]));
    if (s->n < SINK_LINES && n < sizeof(s->line[0])) { memcpy(s->line[s->n], text, n); s->line[s->n++][n] = 0; }
}
void serial_write(const char *s, size_t n) { sink_put(&serial, s, n); }
void console_write(const char *s, size_t n) { (void)s; (void)n; }
void console_set_color(uint32_t fg, uint32_t bg) { (void)fg; (void)bg; }
void serial_panic(void) { }
void console_reclaim(void) { }
void bootlog_capture(const char *s, size_t n) { (void)s; (void)n; }
void bootlog_capture_ring(const char *s, size_t n) { (void)s; (void)n; }
void bootlog_capture_verbose(const char *s, size_t n) { (void)s; (void)n; }
#include "../../src/kernel/lib/fmt.c"
#include "../../src/kernel/core/output.c"
/* Defined after output.c, whose weak declarations and null checks they
 * satisfy as in the kernel. The panic-path sinks (core/blackbox.c,
 * core/netlog.c) run with IF off. */
void blackbox_panic(const char *s, size_t n) { CHECK(!(eflags & 0x200)); sink_put(&blackbox, s, n); }
void netlog_panic_record(const char *s, size_t n) { CHECK(!(eflags & 0x200)); sink_put(&netlog, s, n); }
static unsigned flushes;
void netlog_panic_flush(void) { flushes++; }
/* core/timing.c: the outermost interrupt-off section still open. */
static uint64_t crit_open;
static const char *crit_name = "none";
static uint32_t crit_at;
void crit_snapshot(uint64_t *start, const char **section, char owner[16], uint32_t *site)
{
    *start = crit_open; *section = crit_open ? crit_name : "none"; *site = crit_open ? crit_at : 0;
    memset(owner, 0, 16);
}
static jmp_buf screen;
static struct fatal_report shown;
__attribute__((noreturn)) void fatal_screen(const struct fatal_report *r) { shown = *r; longjmp(screen, 1); }

static void reset(void)
{
    memset(&serial, 0, sizeof(serial)); memset(&blackbox, 0, sizeof(blackbox)); memset(&netlog, 0, sizeof(netlog));
    in_panic = 0; flushes = 0;
}
/* The last three panic records, the same on every sink, PANIC last
 * (panic_frame's group=registers record comes before them). */
static const char *record(unsigned i)
{
    CHECK(serial.n >= 4 && blackbox.n >= 3 && netlog.n >= 3 && flushes == 1);
    unsigned first = serial.n - 3, bfirst = blackbox.n - 3, nfirst = netlog.n - 3;
    CHECK(!strcmp(serial.line[first - 1], "Ciuki VMM panic: halting.\n") ||
          !strcmp(serial.line[first - 1], "Ciuki VMM double fault: halting.\n"));
    for (unsigned k = 0; k < 3; k++) {
        CHECK(strlen(serial.line[first + k]) <= 241);
        CHECK(!strcmp(serial.line[first + k], blackbox.line[bfirst + k]));
        CHECK(!strncmp(serial.line[first + k], netlog.line[nfirst + k], strlen(netlog.line[nfirst + k])));
    }
    CHECK(strstr(serial.line[first], "probe=panic event=DATA group=context "));
    CHECK(strstr(serial.line[first + 1], "probe=panic event=DATA group=stack ebp="));
    CHECK(strstr(serial.line[first + 2], "probe=panic event=PANIC "));
    return serial.line[first + i];
}
/* calls= as numbers. */
static unsigned calls(const char *line, uint32_t *out, unsigned max)
{
    const char *p = strstr(line, "calls=");
    unsigned n = 0;
    if (!p) return 0;
    p += 6;
    while (n < max && *p && *p != '\n' && strncmp(p, "none", 4)) {
        out[n++] = (uint32_t)strtoul(p, (char **)&p, 16);
        if (*p == ',') p++;
    }
    return n;
}

/* Fake kernel frames below 4 GiB: trap_frame and TSS hold 32-bit EBPs. */
static uintptr_t *low_frames(void)
{
    static uintptr_t *frames;
    if (!frames) {
        void *p = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
        if (p == MAP_FAILED) { puts("FAIL panic records: no MAP_32BIT page"); exit(1); }
        frames = p;
    }
    memset(frames, 0, 4096);
    return frames;
}
/* Stack bounds ending at `top` (a frame of this test): the walk reads no
 * frame above it (nothing outside this program's own call chain). */
static void *stack_ending_at(uintptr_t top) { return (void *)(top + 2 * sizeof(uintptr_t) - KSTACK_SIZE); }
static struct task hl = { .id = 147, .generation = 1, .state = T_RUNNING, .name = "hl.exe",
                          .sys_last_nr = 263, .sys_last_op = 0x10, .sys_inside = true };
static uint32_t ret_level2, ret_level3, ret_caller;
static uintptr_t level1_entry;
__attribute__((noinline)) static void level1(void)
{
    ret_level2 = (uint32_t)(uintptr_t)__builtin_return_address(0);
    level1_entry = (uintptr_t)&level1;
    /* What sync.c thread_context does with IF clear. */
    panic("sync: blocking operation outside thread context");
}
__attribute__((noinline)) static void level2(void)
{
    ret_level3 = (uint32_t)(uintptr_t)__builtin_return_address(0);
    level1();
    __asm__ volatile("" ::: "memory");
}
__attribute__((noinline)) static void level3(void)
{
    ret_caller = (uint32_t)(uintptr_t)__builtin_return_address(0);
    level2();
    __asm__ volatile("" ::: "memory");
}

/* The trial's panic: IF clear inside w32_render3d_call's section. */
static void atomic_panic(void)
{
    reset();
    hl.kstack = stack_ending_at((uintptr_t)__builtin_frame_address(0));
    g_current = &hl;
    eflags = 0;                                    /* inside irq_save */
    crit_open = 1; crit_name = "w32_render3d_call"; crit_at = 0xc02dab12u;
    if (!setjmp(screen)) level3();
    CHECK(!shown.frame && !strcmp(shown.task, "hl.exe"));
    const char *context = record(0), *stack = record(1), *done = record(2);
    CHECK(strstr(context, "group=context task=hl.exe#147 if=0 state=1 crit=w32_render3d_call crit_site=c02dab12 "));
    CHECK(strstr(context, " sys=263:00000010 inside=1"));
    CHECK(strstr(done, "vector=none reason=sync:_blocking_operation_outside_thread_context"));
    uint32_t c[PANIC_CALLERS];
    unsigned n = calls(stack, c, PANIC_CALLERS);
    /* panic()'s caller (in level1), then level2, level3, this function and
     * its caller, whose frame ends the stack's bounds. */
    CHECK(n == 5);
    CHECK(c[0] >= (uint32_t)level1_entry && c[0] < (uint32_t)level1_entry + 4096);
    CHECK(c[1] == ret_level2 && c[2] == ret_level3 && c[3] == ret_caller);
    /* IF at entry is reported, then cleared for the whole panic path. */
    CHECK(!(eflags & 0x200));
    puts("PASS fx-hlpanic panic(): task, IF=0 at entry, the open irq_save section and its site, the last system call, the EBP caller chain (panic's caller first), same three records on serial, black box and network log, PANIC last");
}
/* IF set, no task (boot) and no boot stack: the caller still has its own
 * return address. The kernel's irq_save in panic() opens a section of its
 * own when IF was set ("panic"): it is not the caller's, crit stays none. */
static void boot_panic(void)
{
    reset();
    g_current = 0;
    eflags = 0x200; crit_open = 1; crit_name = "panic"; crit_at = 0xc02c5400u;
    if (!setjmp(screen)) level3();
    const char *context = record(0), *stack = record(1);
    CHECK(strstr(context, "group=context task=boot#0 if=1 state=0 crit=none crit_site=00000000 "));
    uint32_t c[PANIC_CALLERS];
    CHECK(calls(stack, c, PANIC_CALLERS) == 1 && c[0] >= (uint32_t)level1_entry && c[0] < (uint32_t)level1_entry + 4096);
    puts("PASS fx-hlpanic boot panic: no task, no stack bounds: only panic()'s own return address, nothing read outside a known stack");
}
/* panic_frame: a kernel fault walks the faulting frame's chain, bounded and
 * strictly upward; a user or V86 frame records only its EIP. */
static void frame_panic(void)
{
    uintptr_t *frames = low_frames();
    hl.kstack = (void *)frames;   /* stack bounds: frames[0..] + KSTACK_SIZE */
    g_current = &hl;
    /* Three frames, the last pointing down (end of chain). */
    frames[10] = (uintptr_t)&frames[20]; frames[11] = 0xc0100010u;
    frames[20] = (uintptr_t)&frames[30]; frames[21] = 0xc0100020u;
    frames[30] = (uintptr_t)&frames[2];  frames[31] = 0xc0100030u;
    struct trap_frame tf = { .vector = 14, .err = 2, .eip = 0xc0401234u, .cs = 0x08, .eflags = 0x202,
                             .ebp = (uint32_t)(uintptr_t)&frames[10] };
    reset(); crit_open = 0; eflags = 0x200;
    if (!setjmp(screen)) panic_frame(&tf, "test");
    uint32_t c[PANIC_CALLERS];
    const char *context = record(0), *stack = record(1);
    CHECK(strstr(context, "task=hl.exe#147 if=1 "));
    CHECK(calls(stack, c, PANIC_CALLERS) == 4 && c[0] == 0xc0401234u && c[1] == 0xc0100010u &&
          c[2] == 0xc0100020u && c[3] == 0xc0100030u);
    CHECK(strstr(record(2), "probe=panic event=PANIC vector=14 "));
    /* An EBP below the task's stack: the EIP only, nothing dereferenced. */
    tf.ebp = (uint32_t)(uintptr_t)frames - 64;
    reset();
    if (!setjmp(screen)) panic_frame(&tf, "test");
    CHECK(calls(record(1), c, PANIC_CALLERS) == 1 && c[0] == 0xc0401234u);
    /* A user-mode frame: no kernel chain. */
    tf.ebp = (uint32_t)(uintptr_t)&frames[10]; tf.cs = 0x1b; tf.eflags = 0x3202;
    reset();
    if (!setjmp(screen)) panic_frame(&tf, "test");
    CHECK(calls(record(1), c, PANIC_CALLERS) == 1 && c[0] == 0xc0401234u);
    /* A chain longer than PANIC_CALLERS stops there. */
    for (unsigned i = 0; i < 20; i++) { frames[2 * i] = (uintptr_t)&frames[2 * i + 2]; frames[2 * i + 1] = 0xc0200000u + i; }
    tf.cs = 0x08; tf.eflags = 0x202; tf.ebp = (uint32_t)(uintptr_t)&frames[0];
    reset();
    if (!setjmp(screen)) panic_frame(&tf, "test");
    CHECK(calls(record(1), c, PANIC_CALLERS) == PANIC_CALLERS && c[PANIC_CALLERS - 1] == 0xc0200000u + PANIC_CALLERS - 2);
    puts("PASS fx-hlpanic panic_frame(): the faulting EIP then its kernel frames (bounded, upward only, at most 8); an EBP outside the task's stack or a user frame records the EIP alone");
}
/* df_handler: the faulting context saved in the previous TSS. */
static void double_fault(void)
{
    uintptr_t *frames = low_frames();
    hl.kstack = (void *)frames;
    g_current = &hl;
    frames[4] = (uintptr_t)&frames[2]; frames[5] = 0xc0300040u;   /* points down: end */
    memset(&g_tss, 0, sizeof(g_tss));
    g_tss.eip = 0xc0300000u; g_tss.ebp = (uint32_t)(uintptr_t)&frames[4]; g_tss.cs = 0x08; g_tss.eflags = 0x002;
    reset(); crit_open = 1; crit_name = "irq_save"; crit_at = 0xc0300004u;
    if (!setjmp(screen)) df_handler();
    uint32_t c[PANIC_CALLERS];
    CHECK(strstr(record(0), "task=hl.exe#147 if=0 state=1 crit=irq_save crit_site=c0300004 "));
    CHECK(calls(record(1), c, PANIC_CALLERS) == 2 && c[0] == 0xc0300000u && c[1] == 0xc0300040u);
    CHECK(strstr(record(2), "vector=8 ") && strstr(record(2), "why=double_fault"));
    puts("PASS fx-hlpanic df_handler(): the previous TSS's EIP and frame chain, its interrupt flag, before the PANIC record");
}
/* The longest fields stay within one record (no record_overflow ERROR). */
static void bounds(void)
{
    static struct task named = { .id = 4294967295u, .state = T_BLOCKED, .name = "0123456789abcde",
                                 .preempt_holds = 4294967295u, .sys_last_nr = 4294967295u,
                                 .sys_last_op = 0xffffffffu, .sys_inside = true };
    named.kstack = stack_ending_at((uintptr_t)__builtin_frame_address(0));
    g_current = &named;
    reset(); eflags = 0;
    crit_open = 1; crit_name = "a_very_long_interrupt_off_section_name_beyond_the_clip"; crit_at = 0xffffffffu;
    if (!setjmp(screen)) level3();
    for (unsigned i = 0; i < 3; i++) CHECK(!strstr(record(i), "record_overflow") && strlen(record(i)) <= 241);
    /* The section clips at 39 characters; the trailing fields (counters,
     * the last system call) are the ones a 170-byte cut drops. */
    CHECK(strstr(record(0), "task=0123456789abcde#4294967295 if=0 state=2 crit=a_very_long_interrupt_off_section_name_ crit_site=ffffffff "));
    puts("PASS fx-hlpanic bounds: 15-character task, 10-digit counters and a long section name stay one record");
}

int main(void)
{
    rec_set_run("00000000");
    rec_emit("boot", "BEGIN", 0);
    atomic_panic();
    boot_panic();
    frame_panic();
    double_fault();
    bounds();
    printf("panic records: %s (%u failures)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
