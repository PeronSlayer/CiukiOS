#include "boot_buffers_fixture.h"
/* T0: production F1 services with fake scheduler and PIC boundaries.
 * Build: scripts/test/host_kernel_tests.sh (ASan/UBSan).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kheap_limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <ciuki/kernel.h>
#include <ciuki/task.h>
#include <ciuki/sync.h>
#include <ciuki/work.h>
#include <ciuki/registry.h>
#include <ciuki/vga_ports.h>
#include <ciuki/init.h>
#define SEL_KCODE 0x08

static unsigned failures;
/* Every failure is counted; the first FAIL_LINES are printed (fx-irqchain
 * round 2: the stuck-line cases check inside loops of 100,000 interrupts,
 * and a regression there printed over 100 MiB). */
#define FAIL_LINES 100u
#define CHECK(c) do { if (!(c)) { if (failures < FAIL_LINES) printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

/* cpu.h contains privileged i386 inline assembly. Supply its boundary,
 * rather than a second implementation of any service being tested. */
#define CIUKI_CPU_H
static uint32_t flags = 0x200;
static void (*on_restore)(void);
static unsigned writes, masks, unmasks, eois, starts, schedules, yields, creates;
static bool masked[16];
static bool eoi_pending;
static irq_handler_t handlers[16];
static char last_log[256];
static unsigned budget_reports;
static unsigned detached_reports;
static char last_detached[256];
static unsigned refusal_reports, quarantine_reports, irq_budget_reports;
static bool expect_panic;
static jmp_buf panic_env;
static struct task tasks[4];
static void (*on_schedule)(void);
static void (*worker_entry)(void *);
static void *worker_arg;

struct task *g_current;
volatile uint64_t g_ticks;
volatile bool g_need_resched;
uint64_t g_tsc_per_ms;
bool g_cpu_tsc;
struct ciuki_boot_info g_boot;

static uint32_t read_eflags(void) { return flags; }
static uint32_t irq_save(void) { uint32_t f = flags; flags = 0; return f; }
static void irq_restore(uint32_t f) { flags = f; if ((f & 0x200) && on_restore) on_restore(); }
static void outb(uint16_t port, uint8_t v) { (void)port; (void)v; writes++; }
static void outl(uint16_t port, uint32_t v) { (void)port; (void)v; writes++; }
static uint32_t inl(uint16_t port) { (void)port; return UINT32_MAX; }
static uint16_t cpu_inw(uint16_t port) { (void)port; return UINT16_MAX; }
static void cpu_outw(uint16_t port, uint16_t v) { (void)port; (void)v; writes++; }   /* registry.c pci_write16 */
void *(kzalloc)(size_t n) { if (n > KHEAP_MAX_REQUEST) return 0; return calloc(1, n); }
void kfree(void *p) { free(p); }

void klog(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(last_log, sizeof(last_log), fmt, ap);
    va_end(ap);
    if (strstr(last_log, "budget exceeded")) budget_reports++;
    if (strstr(last_log,"[irq] member_detached ")) {
        detached_reports++;strcpy(last_detached,last_log);
    }
    if (strstr(last_log, "[kmod] rearm_refused ")) refusal_reports++;
    if (strstr(last_log, "[irq] quarantined ")) quarantine_reports++;
    if (strstr(last_log, "[irq] budget exceeded ")) irq_budget_reports++;
}

__attribute__((noreturn)) void panic(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(last_log, sizeof(last_log), fmt, ap);
    va_end(ap);
    if (expect_panic)
        longjmp(panic_env, 1);
    fprintf(stderr, "unexpected panic: %s\n", fmt);
    exit(2);
}

void task_start(struct task *t)
{
    CHECK(t->state == T_BLOCKED);
    t->state = T_READY;
    starts++;
}

void schedule(void)
{
    CHECK((flags & 0x200) && (g_current->state == T_BLOCKED || g_current->state == T_READY));
    uint32_t saved = irq_save(); /* model schedule's own short run-queue lock */
    schedules++;
    if (g_current->state == T_READY) { /* wake between IF restore and schedule */ }
    else if (on_schedule)
        on_schedule();
    else {
        g_ticks = g_current->wake_tick;
        g_current->state = T_READY;
    }
    CHECK(g_current->state == T_READY);
    g_current->state = T_RUNNING;
    irq_restore(saved);
}

/* fx-irqchain: the registry probe waits for the device worker (its deferred
 * pass through core/work.c's latch); the hook lets the test be that worker. */
static void (*on_yield)(void);
void task_yield(void) { CHECK(flags & 0x200); yields++; if (on_yield) on_yield(); }
void task_sleep_ms(uint32_t ms) { CHECK(flags & 0x200); g_ticks += ms; if (on_yield) on_yield(); }

struct task *task_create_kernel(const char *name, void (*fn)(void *), void *arg, enum task_prio prio)
{
    CHECK(strcmp(name, "device-work") == 0 && prio == P_DEVICE);
    creates++;
    tasks[3] = (struct task){ .id = 4, .generation = 1, .state = T_BLOCKED, .prio = prio };
    worker_entry = fn;
    worker_arg = arg;
    return &tasks[3];
}

void pic_mask(unsigned irq)
{ CHECK(irq < 16); if (!masked[irq]) { masked[irq] = true; masks++; writes++; } }
void pic_unmask(unsigned irq)
{
    CHECK(irq < 16 && !eoi_pending);
    if (irq >= 8) pic_unmask(2);
    if (masked[irq]) { masked[irq] = false; unmasks++; writes++; }
}
void irq_set_handler(unsigned irq, irq_handler_t h) { CHECK(irq < 16); handlers[irq] = h; }

#define P2V(p) ((void *)(uintptr_t)(p))
#define V2P(p) ((uint32_t)(uintptr_t)(p))
#include "../../src/kernel/fs/fs_port.h"
#include "scheduler_stubs.h"
#include "../../src/kernel/core/sync.c"
static bool irq_clock_model;
static uint64_t irq_test_cycles;
static unsigned irq_stall_read, irq_work_us;
static uint64_t read_tsc_serialized(void)
{
    if (!irq_clock_model) return ktime_cycles();
    if (irq_stall_read && !--irq_stall_read) irq_test_cycles += 2100;
    return irq_test_cycles;
}
#include "../../src/kernel/core/irq_budget.c"
#include "../../src/kernel/core/work.c"
#include "../../src/kernel/lib/stackprot.c"
#include "../../src/kernel/core/registry.c"

int kvsnprintf(char *buf, size_t size, const char *fmt, va_list ap) { return vsnprintf(buf, size, fmt, ap); }
static unsigned probe_records;
static char probe_deferred[2][256], probe_stuck[2][256];
void rec_emit(const char *probe, const char *event, const char *fmt, ...)
{
    char extra[512] = {0};
    va_list ap;
    va_start(ap, fmt);
    if (fmt) vsnprintf(extra, sizeof(extra), fmt, ap);
    va_end(ap);
    if (!strncmp(extra, "case=deferred_irq ", 18)) snprintf(probe_deferred[0], sizeof(probe_deferred[0]), "%s", extra);
    if (!strncmp(extra, "case=deferred_irq_ring_full ", 28)) snprintf(probe_deferred[1], sizeof(probe_deferred[1]), "%s", extra);
    if (!strncmp(extra, "case=stuck_irq ", 15)) snprintf(probe_stuck[0], sizeof(probe_stuck[0]), "%s", extra);
    if (!strncmp(extra, "case=stuck_irq_poll ", 20)) snprintf(probe_stuck[1], sizeof(probe_stuck[1]), "%s", extra);
    CHECK(55 + strlen(probe) + strlen(event) + strlen(extra) <= 240);
    if (55 + strlen(probe) + strlen(event) + strlen(extra) > 240) printf("oversized %s %s %s\n", probe, event, extra);
    if (!strcmp(event, "END")) CHECK(strstr(extra, "status=PASS"));
    probe_records++;
}
#include "../../src/kernel/probes/registry_probe.c"

static void current(unsigned n)
{
    g_current = &tasks[n];
    g_current->state = T_RUNNING;
    flags = 0x200;
}

static void drain_work(void)
{
    struct task *old = g_current;
    current(3);
    unsigned bound = 0;
    while (kwork_run_one())
        CHECK(++bound < 10000);
    g_current = old;
}

static bool idle_ok(int h, gen_t g)
{
    CHECK(flags & 0x200);
    CHECK(registry_get((unsigned)h)->state == RS_QUIESCING);
    CHECK(registry_release(h, g) == -EINVAL);  /* proof has not returned */
    CHECK(registry_activate(h, g) == -EINVAL);
    CHECK(registry_quiesce(h, g, idle_ok) == -EINVAL);
    return true;
}

static bool idle_bad(int h, gen_t g)
{
    CHECK(flags & 0x200);
    CHECK(registry_valid(h, g));
    return false;
}

static void release_active(int h)
{
    gen_t g = registry_get((unsigned)h)->generation;
    CHECK(registry_quiesce(h, g, idle_ok) == 0);
    CHECK(registry_release(h, g) == 0);
}

static void test_boot_reservations(void)
{
    g_boot.fb_phys = 0xE0000000u;
    g_boot.fb_pitch = 2560;
    g_boot.fb_height = 480;
    registry_init();
    unsigned input_ports = 0, framebuffers = 0;
    for (unsigned i = 0; i < registry_count(); i++) {
        const struct resource *r = registry_get(i);
        if (!strcmp(r->owner, "input") || !strcmp(r->owner, "boot-framebuffer")) {
            CHECK(r->state == RS_FIRMWARE);
            if (!strcmp(r->owner, "input")) input_ports++;
            else framebuffers++;
            gen_t old = r->generation;
            CHECK(!registry_claim_reserved((int)i, old, "boot-fixture"));
            CHECK(r->state == RS_CLAIMED && r->generation != old);
            CHECK(!registry_activate((int)i, r->generation));
            release_active((int)i);
        }
    }
    CHECK(input_ports == 2 && framebuffers == 1);
    const uint16_t bases[] = { 0x3F8, 0x2F8, 0x3E8, 0x2E8 };
    for (unsigned b = 0; b < ARRAY_SIZE(bases); b++) {
        g_boot.uart_base = bases[b];
        registry_init();
        unsigned irq = b % 2 ? 3 : 4, found = 0;
        for (unsigned i = 0; i < registry_count(); i++) {
            const struct resource *r = registry_get(i);
            if (r->type == RES_IRQ && r->start == irq && !strcmp(r->owner, "uart")) {
                CHECK(!r->shareable && r->end == irq + 1);
                found++;
            }
        }
        CHECK(found == 1);
        CHECK(registry_claim(RES_IRQ, irq, irq + 1, "pci-intx-fixture", true) < 0);
    }
    memset(&g_boot, 0, sizeof(g_boot));
    printf("boot reservations: PASS (input/framebuffer firmware leases transfer with fresh generations)\n");
    puts("UART reservations: PASS (COM1/3 IRQ4, COM2/4 IRQ3, exclusive claims reject PCI INTx overlap)");
}

static void test_mmio_partition(void)
{
    registry_init();
    struct registry_stats before,after;
    registry_snapshot(&before);
    int h=registry_claim(RES_MMIO,0xd0000000,0xd0800000,"partition",false), pieces[3];
    CHECK(h>=0);
    gen_t g=registry_get((unsigned)h)->generation;
    CHECK(registry_mmio_partition(h,g,0xd0200000,0xd0400000,pieces)==-EINVAL);
    CHECK(!registry_activate(h,g));
    CHECK(registry_mmio_partition(h,g,0xd0200000,0xd0400000,pieces)==-EINVAL);
    CHECK(!registry_quiesce(h,g,idle_ok));
    struct resource saved=*registry_get((unsigned)h);
    CHECK(registry_mmio_partition(h,g+1,0xd0200000,0xd0400000,pieces)==-EINVAL);
    CHECK(registry_mmio_partition(h,g,0xc0000000,0xd0400000,pieces)==-EINVAL);
    CHECK(registry_mmio_partition(h,g,0xd0200001,0xd0400000,pieces)==-EINVAL);
    CHECK(!memcmp(&saved,registry_get((unsigned)h),sizeof(saved)));
    CHECK(!registry_mmio_partition(h,g,0xd0200000,0xd0400000,pieces));
    CHECK(!registry_valid(h,g));
    const uint32_t bounds[]={0xd0000000,0xd0200000,0xd0400000,0xd0800000};
    for (unsigned i=0;i<3;i++) {
        const struct resource *r=registry_get((unsigned)pieces[i]);
        CHECK(r && r->state==RS_CLAIMED && r->generation!=g && !strcmp(r->owner,"partition"));
        CHECK(r->start==bounds[i] && r->end==bounds[i+1]);
        CHECK(registry_claim(RES_MMIO,r->start,r->end,"intruder",false)==-EINVAL);
        CHECK(!registry_activate(pieces[i],r->generation));
    }
    for (unsigned i=0;i<3;i++) release_active(pieces[i]);
    registry_snapshot(&after);
    CHECK(after.live==before.live && after.claims==before.claims+4 && after.releases==before.releases+4);
    /* Whole-extent and edge splits must not manufacture empty claims. */
    for (unsigned edge=0;edge<3;edge++) {
        h=registry_claim(RES_MMIO,0xd0000000,0xd0800000,"partition",false);
        g=registry_get((unsigned)h)->generation;
        CHECK(!registry_activate(h,g) && !registry_quiesce(h,g,idle_ok));
        CHECK(!registry_mmio_partition(h,g,edge==2 ? 0xd0400000 : 0xd0000000,
            edge==1 ? 0xd0400000 : 0xd0800000,pieces));
        CHECK((pieces[0]>=0)==(edge==2) && (pieces[2]>=0)==(edge==1));
        for (unsigned i=0;i<3;i++) if (pieces[i]>=0) {
            CHECK(!registry_activate(pieces[i],registry_get((unsigned)pieces[i])->generation));release_active(pieces[i]);
        }
    }
    h=registry_claim(RES_MMIO,0xd0000000,0xd0800000,"partition",false);
    g=registry_get((unsigned)h)->generation;
    CHECK(!registry_activate(h,g) && !registry_quiesce(h,g,idle_ok));
    int held[MAX_RES];unsigned count=0;
    while (count<MAX_RES) {
        int next=registry_claim(RES_MMIO,0x40000000+count*4096,0x40001000+count*4096,"fill",false);
        if (next<0) break;
        held[count++]=next;
    }
    saved=*registry_get((unsigned)h);registry_snapshot(&before);
    pieces[0]=pieces[1]=pieces[2]=-99;
    CHECK(registry_mmio_partition(h,g,0xd0200000,0xd0400000,pieces)==-ENOMEM);
    registry_snapshot(&after);
    CHECK(!memcmp(&saved,registry_get((unsigned)h),sizeof(saved)) && before.live==after.live);
    CHECK(before.claims==after.claims && before.releases==after.releases && pieces[0]==-99 && pieces[1]==-99 && pieces[2]==-99);
    for (unsigned i=0;i<count;i++) CHECK(!registry_release(held[i],registry_get((unsigned)held[i])->generation));
    CHECK(!registry_release(h,g));
    puts("registry MMIO partition: idle proof, atomic full coverage, fresh generations, invalid/exhausted refusal, edge splits PASS");
}

static void test_registry(void)
{
    registry_init();
    unsigned baseline = registry_count();
    struct registry_stats before, after;
    registry_snapshot(&before);
    CHECK(before.live == baseline && baseline >= 15);
    CHECK(registry_activate(-1, 1) == -EINVAL);
    CHECK(registry_claim(RES_MMIO, 10, 10, "bad", false) == -EINVAL);
    CHECK(registry_claim(RES_PORT, UINT32_MAX - 1, 3, "bad", false) == -EINVAL);
    CHECK(registry_claim(RES_IRQ, 16, 17, "bad", true) == -EINVAL);
    CHECK(registry_claim(RES_PORT, 0x500, 0x510, "bad", true) == -EINVAL);
    CHECK(registry_claim(RES_MMIO, 10, 20, 0, false) == -EINVAL);
    gen_t last = 0;
    for (unsigned i = 0; i < 100; i++) {
        unsigned w = writes;
        int h = registry_claim(RES_PORT, 0x500, 0x510, "driver-a", false);
        CHECK(h == (int)baseline);
        gen_t g = registry_get((unsigned)h)->generation;
        CHECK(g > last && !registry_valid(h, last) && registry_valid(h, g));
        CHECK(registry_release(h, g + 1) == -EINVAL);
        CHECK(registry_quiesce(h, g, idle_ok) == -EINVAL);
        CHECK(registry_activate(h, g + 1) == -EINVAL);
        CHECK(registry_activate(h, g) == 0);
        CHECK(registry_activate(h, g) == -EINVAL);
        struct resource saved = *registry_get((unsigned)h);
        CHECK(registry_claim(RES_PORT, 0x508, 0x518, "driver-b", false) == -EINVAL);
        CHECK(memcmp(&saved, registry_get((unsigned)h), sizeof(saved)) == 0);
        CHECK(strstr(last_log, "driver-a") && strstr(last_log, "driver-b"));
        CHECK(registry_release(h, last) == -EINVAL);
        CHECK(registry_quiesce(h, last, idle_ok) == -EINVAL);
        CHECK(registry_quarantine(h, last) == -EINVAL);
        release_active(h);
        CHECK(!registry_valid(h, g));
        CHECK(registry_release(h, g) == -EINVAL);
        CHECK(registry_activate(h, g) == -EINVAL);
        CHECK(registry_quiesce(h, g, idle_ok) == -EINVAL);
        CHECK(writes == w);
        last = g;
    }
    registry_snapshot(&after);
    CHECK(after.live == before.live && after.claims - before.claims == 100);
    CHECK(after.releases - before.releases == 100 && after.conflicts - before.conflicts == 100);
    CHECK(after.quarantines == before.quarantines && registry_count() == baseline + 1);

    int h = registry_discover(RES_MMIO, 0x10000000, 0x10001000, "discovery", false);
    gen_t g = registry_get((unsigned)h)->generation;
    CHECK(registry_get((unsigned)h)->state == RS_DISCOVERED);
    CHECK(registry_release(h, g) == -EINVAL && registry_activate(h, g) == -EINVAL);
    CHECK(registry_quiesce(h, g, idle_ok) == -EINVAL);
    CHECK(registry_claim_reserved(h, g + 1, "display") == -EINVAL);
    CHECK(registry_claim_reserved(h, g, "display") == 0);
    CHECK(!registry_valid(h, g));
    g = registry_get((unsigned)h)->generation;
    CHECK(registry_claim_reserved(h, g, "other") == -EINVAL);
    CHECK(registry_activate(h, g) == 0);
    CHECK(registry_quiesce(h, g, 0) == -EINVAL);
    flags = 0;
    CHECK(registry_quiesce(h, g, idle_ok) == -EINVAL);
    flags = 0x200;
    unsigned w = writes;
    CHECK(registry_quiesce(h, g, idle_bad) == -EFAULT);
    struct resource retained = *registry_get((unsigned)h);
    CHECK(retained.state == RS_QUARANTINED && !registry_valid(h, g));
    CHECK(registry_release(h, g) == -EINVAL && registry_activate(h, g) == -EINVAL);
    CHECK(registry_claim_reserved(h, g, "other") == -EINVAL);
    CHECK(registry_quiesce(h, g, idle_ok) == -EINVAL);
    CHECK(registry_claim(RES_MMIO, retained.start, retained.end, "intruder", false) == -EINVAL);
    CHECK(memcmp(&retained, registry_get((unsigned)h), sizeof(retained)) == 0 && writes == w);
    registry_snapshot(&before);
    CHECK(registry_quarantine(h, g) == 0);
    registry_snapshot(&after);
    CHECK(before.quarantines == after.quarantines);

    /* Explicit firmware lease transfer changes the generation. */
    g = registry_get(0)->generation;
    CHECK(registry_get(0)->state == RS_FIRMWARE);
    CHECK(registry_activate(0, g) == -EINVAL && registry_release(0, g) == -EINVAL);
    CHECK(registry_quiesce(0, g, idle_ok) == -EINVAL);
    CHECK(registry_claim_reserved(0, g, "pic-service") == 0);
    CHECK(!registry_valid(0, g));
    CHECK(registry_activate(0, registry_get(0)->generation) == 0);
    printf("kernel services registry: PASS (100 cycles, stale/conflict/quarantine/lease)\n");
}

/* Exercise the exact production rollback rule for every audited caller class,
 * across resource kinds, IF=0, reused slots and failed activation generations. */
static void test_release_rollback(void)
{
    static const char *owners[] = {
        "gameport", "com-isa", "com1", "i8042", "chipshiqv", "unichrome",
        "unichrome-upload", "matrox-registers", "intel2d", "sis", "tdfx",
        "riva128", "fdc", "savage-3d", "matrox-3d", "radeon-3d", "sis-3d",
        "mach64-3d", "tdfx-3d", "vmwaresvga-3d", "unichrome-3d"
    };
    registry_init();
    struct registry_stats before, after;
    registry_snapshot(&before);
    unsigned w=writes;
    for (unsigned o=0; o<ARRAY_SIZE(owners); o++) for (unsigned t=0; t<=RES_MMIO; t++) {
        uint32_t base=t==RES_PORT ? 0x700 : t==RES_IRQ ? 11 : t==RES_DMA ? 3 : 0xe0000000;
        flags=0; /* untouched rollback must work before STI */
        int h=registry_claim(t,base,base+1,owners[o],false);
        CHECK(h>=0);
        gen_t g=registry_get(h)->generation;
        CHECK(registry_activate(h,g+1)==-EINVAL);
        CHECK(registry_release(h,g+1)==-EINVAL);
        CHECK(strstr(last_log,"release-failed owner=") && strstr(last_log,owners[o]) &&
              strstr(last_log,"range=") && strstr(last_log,"state=1 error=-22"));
        CHECK(!registry_release(h,g) && !flags);
        CHECK(registry_get(h)->state==RS_RELEASED && !registry_valid(h,g));
        CHECK(!registry_check_leaks(owners[o]));
    }
    flags=0x200;
    registry_snapshot(&after);
    CHECK(before.live==after.live && after.releases-before.releases==ARRAY_SIZE(owners)*4);
    CHECK(writes==w);
    int h=registry_claim(RES_PORT,0x700,0x701,"panel-detect",false);
    gen_t g=registry_get(h)->generation;
    CHECK(registry_check_leaks("panel-detect")==1);
    CHECK(strstr(last_log,"[registry] leaked-claim owner=panel-detect range=0:700-701 state=1"));
    CHECK(!registry_activate(h,g));
    CHECK(registry_check_leaks("panel-detect")==1 && strstr(last_log,"state=2"));
    CHECK(registry_release(h,g)==-EINVAL); /* ACTIVE cannot bypass proof */
    CHECK(!registry_quiesce(h,g,idle_ok));
    CHECK(registry_check_leaks("panel-detect")==1 && strstr(last_log,"state=3"));
    CHECK(!registry_release(h,g) && !registry_check_leaks("panel-detect"));
    h=registry_claim(RES_PORT,0x700,0x701,"failed-driver",false);
    g=registry_get(h)->generation;
    CHECK(!registry_activate(h,g));
    CHECK(registry_quiesce(h,g,idle_bad)==-EFAULT);
    CHECK(strstr(last_log,"quiesce-failed owner=failed-driver") && strstr(last_log,"state=5 error=-14"));
    CHECK(!registry_check_leaks("failed-driver") && !registry_check_leaks("input"));
    CHECK(registry_release(h,g)==-EINVAL);
    CHECK(!registry_check_leaks(0));
    puts("PASS fx-regrelease: audited owners x 4 resource kinds, IF=0 rollback, stale diagnostics, active/proof/quarantine protection and finished-owner leak checks");
}

static void test_deadlines(void)
{
    g_ticks = UINT64_MAX - 2;
    uint64_t d = deadline_after_ms(5);
    CHECK(d == 2 && !deadline_passed(d));
    CHECK(deadline_passed(deadline_after_ms(0)));
    g_ticks = UINT64_MAX;
    CHECK(!deadline_passed(d));
    g_ticks = 0;
    CHECK(!deadline_passed(d) && deadline_passed(UINT64_MAX));
    g_ticks = 2;
    CHECK(deadline_passed(d));
    flags = 0;
    CHECK(deadline_after_ms(1) == 3 && !flags);
    CHECK(udelay(51) == -EINVAL);
    flags = 0x200;
    CHECK(udelay(1001) == -EINVAL && udelay(0) == 0);
    g_cpu_tsc = false;
    CHECK(udelay(1) == -ENOSYS);
    g_cpu_tsc = true;
    g_tsc_per_ms = 0;
    CHECK(udelay(1) == -ENOSYS);
    g_tsc_per_ms = 1;
    flags = 0;
    struct task *previous_task = g_current;
    struct task delay_task = {.delay_caller = 0x12345678};
    g_current = &delay_task;
    CHECK(udelay(51) == -EINVAL && delay_task.delay_caller == 0x12345678);
    CHECK(udelay(50) == 0 && !flags);
    CHECK(delay_task.delay_caller == 0x12345678); /* every delay exit restores its enclosing site */
    g_current = previous_task;
    flags = 0x200;
    g_tsc_per_ms = 1ull << 40;     /* prevent host scheduling noise in IRQ budget tests */
    printf("kernel services deadlines: PASS (64-bit wrap, pacing bounds)\n");
}

static struct kwait test_wait;
static bool condition;
static struct kmutex mutexes[2];
static bool ready(void *arg) { CHECK(!flags); return *(bool *)arg; }

static void wake_irq(void)
{
    unsigned n = starts;
    condition = true;
    kwait_wake_all(&test_wait);
    kwait_wake_all(&test_wait);
    CHECK(starts == n + 1 && !flags && g_current->wake_tick == 0);
}

static unsigned wake_attempts;
static void spurious_wake(void)
{
    condition = ++wake_attempts == 2;
    kwait_wake_all(&test_wait);
}

static void timer_then_irq(void)
{
    g_ticks = g_current->wake_tick;
    g_current->wake_tick = 0;
    g_current->state = T_READY;
    unsigned n = starts;
    kwait_wake_all(&test_wait);
    CHECK(starts == n);                  /* timer already queued it */
    condition = true;                   /* condition wins at the deadline */
}

static void wake_in_unlocked_gap(void)
{
    if (g_current->state != T_BLOCKED) return;
    on_restore = 0;
    uint32_t f = irq_save();
    wake_irq();
    irq_restore(f);
}

static void unlock_owner(void)
{
    struct task *sleeping = g_current;
    current(0);
    kmutex_unlock(&mutexes[0]);
    CHECK(sleeping->state == T_READY);
    g_current = sleeping;
    flags = 0;
}

#define PANICS(stmt) do { expect_panic = true; if (!setjmp(panic_env)) { stmt; CHECK(false); } \
    expect_panic = false; flags = 0x200; } while (0)

static void test_sync(void)
{
    current(0);
    kwait_init(&test_wait);
    condition = true;
    unsigned n = schedules;
    CHECK(kwait_wait_until(&test_wait, ready, &condition, deadline_after_ms(5)));
    CHECK(schedules == n);
    condition = false;
    on_schedule = wake_irq;
    CHECK(kwait_wait_until(&test_wait, ready, &condition, deadline_after_ms(5)));
    CHECK(schedules == n + 1 && !test_wait.head && !waiters);
    condition = false;
    on_schedule = spurious_wake;
    CHECK(kwait_wait_until(&test_wait, ready, &condition, deadline_after_ms(5)));
    CHECK(wake_attempts == 2);
    condition = false;
    on_schedule = timer_then_irq;
    CHECK(kwait_wait_until(&test_wait, ready, &condition, deadline_after_ms(5)));
    on_schedule = 0;
    condition = false;
    CHECK(!kwait_wait_until(&test_wait, ready, &condition, deadline_after_ms(5)));
    CHECK(!test_wait.head && !waiters && !g_current->wake_tick);
    condition = false;
    on_restore = wake_in_unlocked_gap;
    unsigned before_gap = starts;
    CHECK(kwait_wait_until(&test_wait, ready, &condition, deadline_after_ms(5)));
    CHECK(!on_restore && starts == before_gap + 1 && !test_wait.head && !waiters && flags == 0x200);
    puts("kernel wait: IRQ wake between unlock and schedule, exactly one enqueue, IF enabled across sleep PASS");
    kmutex_init(&mutexes[0]);
    kmutex_init(&mutexes[1]);
    kmutex_lock(&mutexes[0]);
    PANICS(kmutex_lock(&mutexes[0]));
    /* Owner-death release is exercised in the production scheduler replay. */
    kmutex_lock(&mutexes[1]);
    PANICS(kmutex_unlock(&mutexes[0]));
    kmutex_unlock(&mutexes[1]);
    current(1);
    PANICS(kmutex_unlock(&mutexes[0]));
    on_schedule = unlock_owner;
    kmutex_lock(&mutexes[0]);
    CHECK(mutexes[0].owner == g_current);
    kmutex_unlock(&mutexes[0]);
    on_schedule = 0;
    flags = 0;
    PANICS(kmutex_lock(&mutexes[0]));
    CHECK(!held && !waiters);
    /* A terminating sleeper is unlinked before its stack/task is freed. */
    struct kwaiter w = { .task = &tasks[2], .queue = &test_wait };
    test_wait.head = waiters = &w;
    tasks[2].wake_tick = 99;
    ksync_task_exit(&tasks[2]);
    CHECK(!test_wait.head && !waiters && !tasks[2].wake_tick);
    /* The void API reports a persistent cycle after one real safety wait;
     * callers using the timed API can recover instead (scheduler replay). */
    struct kwait dependency; kwait_init(&dependency);dependency.owner=&tasks[1];
    tasks[0].waiting_on=&dependency;kmutex_init(&mutexes[0]);
    mutexes[0].owner=&tasks[0];kwait_set_owner(&mutexes[0].wait,&tasks[0]);
    current(1);uint64_t cycle_started=g_ticks;
    PANICS(kmutex_lock(&mutexes[0]));
    CHECK(strstr(last_log,"cyclic wait timeout") && g_ticks-cycle_started==1000 && !waiters);
    kwait_set_owner(&mutexes[0].wait,0);mutexes[0].owner=0;tasks[0].waiting_on=0;
    CHECK(!owned_queues);
    printf("kernel services sync: PASS (fake schedule, IRQ wake, mutex/exit checks)\n");
}

/* fx-5: the T23 trial of image 9a60215f panicked `mutex: lock order` with
 * no lock named. The record now names both locks (class/address@site) and
 * the order key is (level, address). */
static void lock_at_site(struct kmutex *m) { kmutex_lock(m); }
static void test_lock_order_records(void)
{
    current(0);
    strcpy(tasks[0].name, "desktop");
    /* Two separate statics in the trial layout: the outer above the inner. */
    static struct { struct kmutex inner, outer; } trial;
    kmutex_init_named(&trial.inner, "audio.control");
    kmutex_init_named(&trial.outer, "audio.service");
    CHECK(trial.inner.init_site && trial.inner.init_site != trial.outer.init_site && !trial.inner.level);
    lock_at_site(&trial.outer);
    CHECK(trial.outer.site && trial.outer.owner == g_current);
    PANICS(kmutex_lock(&trial.inner));
    char want[64], held_text[64];
    snprintf(want, sizeof(want), "want=audio.control/%08lx@", (unsigned long)(uint32_t)(uintptr_t)&trial.inner);
    snprintf(held_text, sizeof(held_text), "held=audio.service/%08lx@%08lx", (unsigned long)(uint32_t)(uintptr_t)&trial.outer,
             (unsigned long)(uint32_t)trial.outer.site);
    CHECK(!strncmp(last_log, "mutex: lock order want=", 23) && strstr(last_log, want) && strstr(last_log, held_text));
    CHECK(strstr(last_log, " task=desktop") && strlen(last_log) < 160); /* panic()'s message buffer */
    CHECK(!trial.inner.owner && held == &trial.outer); /* refused before any state change */
    kmutex_unlock(&trial.outer);
    CHECK(!held && !trial.outer.site);
    /* An unnamed mutex is identified by its kmutex_init call site. */
    kmutex_init(&trial.inner);
    lock_at_site(&trial.outer);
    PANICS(kmutex_lock(&trial.inner));
    char init_class[32];
    snprintf(init_class, sizeof(init_class), "want=init@%08lx/", (unsigned long)(uint32_t)trial.inner.init_site);
    CHECK(strstr(last_log, init_class));
    kmutex_unlock(&trial.outer);
    /* Recursion names the same lock and where it was first taken. */
    lock_at_site(&trial.outer);
    snprintf(held_text, sizeof(held_text), "held=audio.service/%08lx@%08lx", (unsigned long)(uint32_t)(uintptr_t)&trial.outer,
             (unsigned long)(uint32_t)trial.outer.site);
    PANICS(kmutex_lock(&trial.outer));
    CHECK(!strncmp(last_log, "mutex: recursive acquisition want=audio.service/", 48) && strstr(last_log, held_text));
    kmutex_unlock(&trial.outer);
    /* Level orders classes regardless of address: an outer class above an
     * ordinary mutex nests it; the reverse panics even though it ascends. */
    kmutex_init_level(&trial.outer, "audio.service", KMUTEX_LEVEL_OUTER);
    kmutex_init_named(&trial.inner, "dma.register");
    kmutex_lock(&trial.outer); kmutex_lock(&trial.inner);
    CHECK(trial.inner.owner == g_current && held == &trial.inner);
    kmutex_unlock(&trial.inner); kmutex_unlock(&trial.outer);
    kmutex_lock(&trial.inner);
    PANICS(kmutex_lock(&trial.outer));
    CHECK(strstr(last_log, "lock order want=audio.service/") && strstr(last_log, "held=dma.register/"));
    kmutex_unlock(&trial.inner);
    /* The audio pair in its fixed struct order nests with no record. */
    static struct { struct kmutex service, control; } audio_pair;
    kmutex_init_level(&audio_pair.service, "audio.service", KMUTEX_LEVEL_OUTER);
    kmutex_init_level(&audio_pair.control, "audio.control", KMUTEX_LEVEL_OUTER);
    kmutex_lock(&audio_pair.service); kmutex_lock(&audio_pair.control); kmutex_lock(&trial.inner);
    PANICS(kmutex_unlock(&audio_pair.control));
    CHECK(strstr(last_log, "mutex: unlock order want=audio.control/") && strstr(last_log, "held=dma.register/"));
    kmutex_unlock(&trial.inner); kmutex_unlock(&audio_pair.control); kmutex_unlock(&audio_pair.service);
    CHECK(!held && !waiters);
    tasks[0].name[0] = 0;
    printf("kernel services lock order: PASS (record names both locks with class/address@site and task, init-site class, recursion, (level,address) key, unlock order)\n");
}

/* fx-5 follow-up, lead decision 2026-10-23: a normal boot logs an order
 * report once per class pair, counts it and continues; a test request and
 * hosted builds keep it fatal; recursion and unlock order stay fatal. */
static void test_lock_order_policy(void)
{
    current(0);
    strcpy(tasks[0].name, "desktop");
    CHECK(ksync_order_fatal); /* hosted default */
    ksync_order_fatal = false; g_boot.flags = 0;
    static struct { struct kmutex inner, outer; } pair;
    kmutex_init_named(&pair.inner, "audio.control");
    kmutex_init_named(&pair.outer, "audio.service");
    struct ksync_order_stats base, now;
    ksync_order_snapshot(&base);
    kmutex_lock(&pair.outer); kmutex_lock(&pair.inner); /* reported, then acquired */
    CHECK(pair.inner.owner == g_current && held == &pair.inner);
    CHECK(!strncmp(last_log, "[kernel] lock_order want=audio.control/", 39) && strstr(last_log, "held=audio.service/") &&
          strstr(last_log, " task=desktop") && strstr(last_log, "action=continue"));
    kmutex_unlock(&pair.inner); kmutex_unlock(&pair.outer);
    last_log[0] = 0;
    kmutex_lock(&pair.outer); kmutex_lock(&pair.inner); /* same pair: counted, no second record */
    CHECK(!last_log[0]);
    kmutex_unlock(&pair.inner); kmutex_unlock(&pair.outer);
    ksync_order_snapshot(&now);
    CHECK(now.violations == base.violations + 2 && now.pairs == base.pairs + 1 && now.dropped == base.dropped);
    /* Recursion and unlock order remain fatal in a normal boot. */
    kmutex_lock(&pair.outer);
    PANICS(kmutex_lock(&pair.outer));
    CHECK(strstr(last_log, "mutex: recursive acquisition"));
    kmutex_unlock(&pair.outer);
    kmutex_lock(&pair.inner); kmutex_lock(&pair.outer);
    PANICS(kmutex_unlock(&pair.inner));
    CHECK(strstr(last_log, "mutex: unlock order"));
    kmutex_unlock(&pair.outer); kmutex_unlock(&pair.inner);
    /* A boot carrying a test request keeps the order report fatal. */
    g_boot.flags = CBI_F_TEST_REQUEST;
    kmutex_lock(&pair.outer);
    PANICS(kmutex_lock(&pair.inner));
    CHECK(!strncmp(last_log, "mutex: lock order want=audio.control/", 37) && !pair.inner.owner);
    kmutex_unlock(&pair.outer);
    g_boot.flags = 0;
    /* The pair table is bounded: later new pairs are counted as dropped. */
    static struct kmutex classes[KSYNC_ORDER_PAIRS + 4];
    static char names[KSYNC_ORDER_PAIRS + 4][8];
    for (unsigned i = 0; i < KSYNC_ORDER_PAIRS + 4; i++) {
        snprintf(names[i], sizeof(names[i]), "c%02u", i);
        kmutex_init_level(&classes[i], names[i], KMUTEX_LEVEL_OUTER);
        kmutex_lock(&pair.outer); kmutex_lock(&classes[i]); /* outer level under level 0 */
        kmutex_unlock(&classes[i]); kmutex_unlock(&pair.outer);
    }
    ksync_order_snapshot(&now);
    CHECK(now.pairs == KSYNC_ORDER_PAIRS && now.dropped == base.dropped + (base.pairs + 1 + KSYNC_ORDER_PAIRS + 4 - KSYNC_ORDER_PAIRS));
    CHECK(now.violations == base.violations + 2 + KSYNC_ORDER_PAIRS + 4 && !held && !waiters);
    ksync_order_fatal = true;
    tasks[0].name[0] = 0;
    printf("kernel services lock order policy: PASS (normal boot logs once per class pair and continues, counters and bounded table, test request and hosted builds fatal, recursion and unlock order fatal)\n");
}

static unsigned work_seen, work_expected;
static void count_work(void *arg)
{
    CHECK(flags & 0x200);
    CHECK((unsigned)(uintptr_t)arg == work_expected++);
    work_seen++;
}
static void tick_work(void *arg) { (void)arg; g_ticks++; }

/* fx-w32wake round 2: latches (work.h kwork_latch_raise), the deferred work
 * that a full ring cannot drop. */
static unsigned early_seen, early_ring_seen;
static void early_latch_work(void *arg) { CHECK(!arg && (flags & 0x200)); early_seen++; early_ring_seen = work_seen; }
static struct kwork_latch early_latch = KWORK_LATCH(early_latch_work, 0);
/* Before kwork_init there is no worker and kwork_queue refuses (test_work);
 * a raise stays pending and the worker's first turn runs it. */
static void test_work_latch_before_init(void)
{
    current(0);
    unsigned before = starts;
    flags = 0;                           /* raised in an IRQ */
    kwork_latch_raise(&early_latch);
    kwork_latch_raise(&early_latch);
    CHECK(!flags);
    flags = 0x200;
    struct kwork_stats s;
    kwork_snapshot(&s);
    CHECK(s.latched == 1 && s.latch_coalesced == 1 && s.latch_pending == 1 && !s.latch_completed);
    CHECK(early_latch.raised && starts == before && !early_seen && !s.lost);
}

static void test_work(void)
{
    current(0);
    CHECK(!kwork_queue(count_work, 0));
    CHECK(kwork_init() == 0 && kwork_init() == 0);
    CHECK(creates == 1 && worker_entry && !worker_arg);
    struct kwork_stats s;
    kwork_snapshot(&s);
    CHECK(s.lost == 1);
    for (unsigned round = 0; round < 3; round++) {
        flags = 0;                       /* enqueue from IRQ */
        for (unsigned i = 0; i < KWORK_CAPACITY; i++)
            CHECK(kwork_queue(count_work, (void *)(uintptr_t)(round * KWORK_CAPACITY + i)));
        CHECK(!kwork_queue(count_work, (void *)(uintptr_t)UINT32_MAX) && !flags);
        flags = 0x200;
        kwork_snapshot(&s);
        CHECK(s.pending == KWORK_CAPACITY && s.lost == round + 2);
        drain_work();
        CHECK(work_seen == (round + 1) * KWORK_CAPACITY);
        CHECK(strstr(last_log, "lost="));
    }
    unsigned n = yields;
    CHECK(kwork_queue(tick_work, 0));
    drain_work();
    CHECK(yields > n);
    kwork_snapshot(&s);
    CHECK(!s.pending && s.completed == 3 * KWORK_CAPACITY + 1 && s.queued == s.completed);
    printf("kernel services work: PASS (IRQ enqueue, FIFO wrap, counted overflow, yield)\n");
}

static unsigned latch_seen, latch_level, latch_level_seen, latch_again, latch_order[8], latch_order_n;
static unsigned fill_seen, fill_raise_at;
static struct kwork_latch level_latch, second_latch;
static void level_latch_work(void *arg)
{
    CHECK(arg == &latch_level && (flags & 0x200) && kwork_current() && kwork_notifications() == 1);
    CHECK(!level_latch.raised);          /* cleared before the callback */
    latch_seen++;
    latch_level_seen = latch_level;
    if (latch_order_n < ARRAY_SIZE(latch_order)) latch_order[latch_order_n++] = 1;
    if (latch_again) { latch_again--; kwork_latch_raise(&level_latch); CHECK(level_latch.raised); }
}
static void second_latch_work(void *arg)
{
    (void)arg;
    if (latch_order_n < ARRAY_SIZE(latch_order)) latch_order[latch_order_n++] = 2;
}
static void fill_work(void *arg)
{
    (void)arg;
    fill_seen++;
    if (latch_order_n < ARRAY_SIZE(latch_order)) latch_order[latch_order_n++] = 0;
    if (fill_raise_at && fill_seen == fill_raise_at) { flags = 0; kwork_latch_raise(&level_latch); flags = 0x200; }
}
static bool work_turn(void)
{
    struct task *old = g_current;
    current(3);
    bool ran = kwork_run_one();
    g_current = old;
    return ran;
}
static void fill_ring(void)
{
    struct kwork_stats s;
    kwork_snapshot(&s);
    uint64_t lost = s.lost;
    flags = 0;
    for (unsigned i = 0; i < KWORK_CAPACITY; i++) CHECK(kwork_queue(fill_work, (void *)(uintptr_t)(i + 1)));
    CHECK(!kwork_queue(fill_work, 0));   /* the ring is full: an entry is refused and counted */
    flags = 0x200;
    kwork_snapshot(&s);
    CHECK(s.pending == KWORK_CAPACITY && s.lost == lost + 1);
}
/* Tops the ring up to KWORK_CAPACITY with entries distinct from fill_ring's,
 * and checks that one more is refused. */
static unsigned fill_serial = 1000;
static void fill_ring_again(void)
{
    struct kwork_stats s;
    kwork_snapshot(&s);
    uint64_t lost = s.lost;
    flags = 0;
    while (s.pending < KWORK_CAPACITY) {
        CHECK(kwork_queue(fill_work, (void *)(uintptr_t)++fill_serial));
        kwork_snapshot(&s);
    }
    CHECK(!kwork_queue(fill_work, (void *)(uintptr_t)++fill_serial));
    flags = 0x200;
    kwork_snapshot(&s);
    CHECK(s.pending == KWORK_CAPACITY && s.lost == lost + 1);
}
static void test_work_latch(void)
{
    current(0);
    struct kwork_stats s, t;
    /* The raise made before kwork_init ran once, at the worker's first turn,
     * before any ring entry (test_work's first drain). */
    kwork_snapshot(&s);
    CHECK(early_seen == 1 && !early_ring_seen && !early_latch.raised && s.latch_completed == 1 && !s.latch_pending);

    /* A blocked worker (worker_main's wait: queue `available`, predicate
     * has_work) is made runnable by a raise from an IRQ, once. */
    level_latch = (struct kwork_latch)KWORK_LATCH(level_latch_work, &latch_level);
    second_latch = (struct kwork_latch)KWORK_LATCH(second_latch_work, 0);
    CHECK(!has_work(0));
    struct kwaiter idle = { .task = &tasks[3], .queue = &available, .cond = has_work };
    available.head = waiters = &idle;
    tasks[3].sync_waiter = &idle;
    tasks[3].state = T_BLOCKED;
    unsigned before = starts;
    latch_level = 7;                     /* the state is published before the raise */
    flags = 0;
    kwork_latch_raise(&level_latch);
    CHECK(!flags && starts == before + 1 && tasks[3].state == T_READY && has_work(0));
    for (unsigned i = 0; i < 1000; i++) kwork_latch_raise(&level_latch);
    flags = 0x200;
    wait_unlink(&idle);
    CHECK(starts == before + 1 && !waiters && !available.head);
    kwork_snapshot(&t);
    CHECK(t.latched == s.latched + 1 && t.latch_coalesced == s.latch_coalesced + 1000 && t.latch_pending == 1 &&
          t.queued == s.queued && t.pending == 0 && t.lost == s.lost);
    CHECK(kwork_references((uint32_t)(uintptr_t)&level_latch, (uint32_t)(uintptr_t)(&level_latch + 1)) == 1);
    CHECK(work_turn() && latch_seen == 1 && latch_level_seen == 7 && !level_latch.raised && !has_work(0));
    CHECK(!work_turn() && latch_seen == 1);          /* 1001 raises: one turn */
    CHECK(!kwork_references((uint32_t)(uintptr_t)&level_latch, (uint32_t)(uintptr_t)(&level_latch + 1)));
    kwork_snapshot(&t);
    CHECK(t.latch_completed == s.latch_completed + 1 && !t.latch_pending && t.completed == s.completed);

    /* The work ring forced full. kwork_queue refuses the 65th entry; the
     * latch is raised all the same and runs at the worker's next turn,
     * before the 64 entries queued ahead of it. */
    fill_seen = 0; latch_order_n = 0;
    fill_ring();
    kwork_snapshot(&s);
    latch_level = 8;
    flags = 0;
    kwork_latch_raise(&level_latch);
    flags = 0x200;
    kwork_snapshot(&t);
    CHECK(level_latch.raised && t.latch_pending == 1 && t.pending == KWORK_CAPACITY && t.lost == s.lost);
    CHECK(work_turn() && latch_seen == 2 && latch_level_seen == 8 && !fill_seen);
    kwork_snapshot(&t);
    CHECK(t.pending == KWORK_CAPACITY && !t.latch_pending);
    drain_work();
    CHECK(fill_seen == KWORK_CAPACITY && latch_seen == 2);

    /* A record queued while the callback runs raises the latch again: the
     * callback's own raise is a new turn, never lost and never inline. With
     * the ring full the two alternate: latch, entry, latch, entry. */
    fill_seen = 0; latch_order_n = 0; latch_seen = 0;
    fill_ring();
    latch_again = 3;
    flags = 0;
    kwork_latch_raise(&level_latch);
    flags = 0x200;
    for (unsigned i = 0; i < 8; i++) CHECK(work_turn());
    CHECK(latch_seen == 4 && fill_seen == 4 && !latch_again);
    static const unsigned alternate[8] = { 1, 0, 1, 0, 1, 0, 1, 0 };
    CHECK(latch_order_n == 8 && !memcmp(latch_order, alternate, sizeof(alternate)));
    /* A latch that raises itself at every turn does not keep the ring off
     * the worker: its 60 remaining entries finish within 120 turns. */
    latch_again = 1000;
    kwork_latch_raise(&level_latch);
    for (unsigned i = 0; i < 2 * (KWORK_CAPACITY - 4); i++) CHECK(work_turn());
    CHECK(fill_seen == KWORK_CAPACITY && latch_seen == 4 + KWORK_CAPACITY - 4);
    latch_again = 0;
    drain_work();
    CHECK(!has_work(0) && !level_latch.raised);

    /* Raised from a ring callback (the input queue's work raises the lease
     * wake this way): it runs at the next turn, before the entries behind. */
    fill_seen = 0; latch_order_n = 0; latch_seen = 0;
    fill_ring();
    fill_raise_at = 2;
    CHECK(work_turn() && work_turn() && fill_seen == 2 && level_latch.raised && !latch_seen);
    CHECK(work_turn() && latch_seen == 1 && fill_seen == 2);
    fill_raise_at = 0;
    drain_work();
    CHECK(fill_seen == KWORK_CAPACITY && latch_seen == 1);

    /* Two latches run in the order they were raised; a raise of the first
     * while it waits does not move it. */
    latch_order_n = 0;
    flags = 0;
    kwork_latch_raise(&second_latch);
    kwork_latch_raise(&level_latch);
    kwork_latch_raise(&second_latch);
    flags = 0x200;
    kwork_snapshot(&t);
    CHECK(t.latch_pending == 2);
    drain_work();
    CHECK(latch_order_n == 2 && latch_order[0] == 2 && latch_order[1] == 1);
    kwork_snapshot(&t);
    CHECK(!t.latch_pending && !t.pending && t.latched == t.latch_completed);

    /* A latch without a callback is a programming error, refused loudly. */
    static struct kwork_latch empty;
    expect_panic = true;
    if (!setjmp(panic_env)) { kwork_latch_raise(&empty); CHECK(false); }
    expect_panic = false;
    CHECK(strstr(last_log, "latch without a callback") && !empty.raised && !has_work(0));
    flags = 0x200;
    printf("kernel services work latch: PASS (raise before init, blocked worker woken once, ring full: 65th entry refused "
           "and the latch still runs at the next turn, 1001 raises one turn, self-raise is a new turn, "
           "latch/ring alternation, FIFO, no starvation)\n");
}


extern void irq_model_phase(unsigned) __attribute__((weak));
static struct ktimer timer_entries[1000];
static uint32_t timer_generations[1000];
static unsigned timer_seen, timer_last;
static bool timer_rearm, timer_cancel_inflight;
static void timer_callback(void *arg, uint32_t generation, unsigned kind)
{
    unsigned i=(unsigned)(uintptr_t)arg;
    CHECK(flags & 0x200); CHECK(generation==timer_generations[i]);
    CHECK(kind==7);timer_seen++;timer_last=i;
    if(timer_cancel_inflight) { CHECK(!ktimer_cancel(&timer_entries[i])); timer_cancel_inflight=false; }
    if(timer_rearm) { timer_rearm=false;ktimer_arm(&timer_entries[i],g_ticks+1,7,arg,&timer_generations[i],timer_callback); }
}
static unsigned timer_tree_check(struct ktimer *t, struct ktimer *parent)
{
    if(!t)return 0;
    CHECK(t->parent==parent && t->state==KTIMER_ARMED);
    unsigned a=timer_tree_check(t->left,t),b=timer_tree_check(t->right,t);
    CHECK(a<=b+1 && b<=a+1 && t->height==1+(a>b?a:b));
    return t->height;
}
static void timer_drain(void)
{
    for(unsigned n=0;n<2000;n++) {
        ktimer_tick(g_ticks);drain_work();
        if(!timer_stats.armed && !timer_stats.due)break;
    }
}
static void test_timer_queue(void)
{
    current(0);g_ticks=0;timer_seen=0;
    for(unsigned n=0;n<2;n++) {
        unsigned count=n?1000:10;
        if(irq_model_phase)irq_model_phase(count);
        for(unsigned i=0;i<count;i++) {
            timer_generations[i]=gen_alloc();
            ktimer_arm(&timer_entries[i],100+(i*613)%count,7,(void *)(uintptr_t)i,&timer_generations[i],timer_callback);
            timer_tree_check(timer_root,0);
        }
        struct ktimer_stats a,b;ktimer_snapshot(&a);
        for(unsigned i=0;i<100;i++)ktimer_tick(0);
        ktimer_snapshot(&b);
        CHECK(b.comparisons==a.comparisons && b.armed==count && !b.due);
        /* Shuffled cancellation exercises both-child AVL deletion. */
        for(unsigned i=0;i<count;i+=3) {CHECK(ktimer_cancel(&timer_entries[i]));timer_tree_check(timer_root,0);}
        g_ticks=3000;timer_drain();timer_tree_check(timer_root,0);
        CHECK(!timer_root && !timer_first && !timer_stats.armed && !timer_stats.due);
        printf("f0-46 timers count=%u idle_ticks=100 insertion_comparisons=%llu irq_batch<=%u task_walk=0 PASS\n",count,(unsigned long long)a.comparisons,KTIMER_IRQ_BATCH);
        g_ticks=0;
        if(irq_model_phase)irq_model_phase(0);
    }
    unsigned before=timer_seen;
    timer_generations[0]=gen_alloc();g_ticks=UINT64_MAX-2;
    ktimer_arm(&timer_entries[0],0,7,0,&timer_generations[0],timer_callback);
    ktimer_tick(UINT64_MAX);drain_work();CHECK(timer_seen==before);
    g_ticks=0;timer_drain();CHECK(timer_seen==before+1 && !timer_last);
    /* Rearm a due entry: the queued old callback cannot consume new state. */
    ktimer_arm(&timer_entries[0],0,7,0,&timer_generations[0],timer_callback);
    ktimer_tick(0);CHECK(timer_entries[0].state==KTIMER_DUE);
    ktimer_arm(&timer_entries[0],5,7,0,&timer_generations[0],timer_callback);
    drain_work();CHECK(timer_seen==before+1);
    g_ticks=5;timer_rearm=true;ktimer_tick(g_ticks);drain_work();
    CHECK(timer_entries[0].state==KTIMER_ARMED && timer_seen==before+2);
    g_ticks=6;timer_drain();CHECK(timer_seen==before+3);
    /* Expiry/cancel interleaving, destruction/reuse, stale generation. */
    ktimer_arm(&timer_entries[0],6,7,0,&timer_generations[0],timer_callback);
    ktimer_tick(6);CHECK(ktimer_cancel(&timer_entries[0]));
    timer_generations[0]=gen_alloc();drain_work();CHECK(timer_seen==before+3);
    ktimer_arm(&timer_entries[0],7,7,0,&timer_generations[0],timer_callback);
    ktimer_tick(7);timer_generations[0]=gen_alloc();drain_work();
    CHECK(timer_seen==before+3 && timer_stats.stale);
    ktimer_arm(&timer_entries[0],7,7,0,&timer_generations[0],timer_callback);
    timer_cancel_inflight=true;g_ticks=7;ktimer_tick(7);drain_work();
    CHECK(!timer_cancel_inflight && timer_entries[0].state==KTIMER_CANCELLED && !timer_entries[0].executing);
    before++; /* cancellation in flight retains owner until callback completion */
    struct ktimer *retired=calloc(1,sizeof(*retired));CHECK(retired);
    ktimer_arm(retired,7,7,0,&timer_generations[0],timer_callback);
    ktimer_tick(7);CHECK(ktimer_cancel(retired));free(retired);drain_work();
    CHECK(timer_seen==before+3); /* ASan checks that no deferred pointer survives */
    /* A lost-tick/firmware pause is one absolute-time advance, no tick loop. */
    for(unsigned i=0;i<1000;i++) {
        timer_generations[i]=gen_alloc();
        ktimer_arm(&timer_entries[i],10+i,7,(void *)(uintptr_t)i,&timer_generations[i],timer_callback);
    }
    g_ticks=100000;ktimer_tick(g_ticks);CHECK(timer_stats.due==KTIMER_IRQ_BATCH);
    timer_drain();CHECK(timer_seen==before+1003 && timer_stats.max_irq_batch==KTIMER_IRQ_BATCH);
    CHECK(!timer_stats.armed && !timer_stats.due);
    puts("f0-46 timers: exact zero/wrap, due rearm, callback rearm, cancel/expiry, generation reuse, lost ticks/firmware pause, 1000 simultaneous deadlines PASS");
}
/* fx-irqchain: the timer service with the work ring forced full. Its request
 * was a ring entry (kwork_queue(timer_work, 0)); a full ring refused it and
 * only the next tick asked again, so due timers and every kwait_wake_irq
 * fallback waited for the first tick that found a free slot. It is a latch:
 * the worker's next turn serves the first due timer and the service then
 * continues by itself, with no ring slot and no further tick. */
static void test_timer_ring_full(void)
{
    current(0); g_ticks = 0;
    struct kwork_stats s, t; struct ktimer_stats ts;
    unsigned before = timer_seen;
    for (unsigned i = 0; i < 10; i++) {
        timer_generations[i] = gen_alloc();
        ktimer_arm(&timer_entries[i], 1, 7, (void *)(uintptr_t)i, &timer_generations[i], timer_callback);
    }
    fill_seen = 0;
    fill_ring();
    kwork_snapshot(&s);
    g_ticks = 1; flags = 0; ktimer_tick(g_ticks); flags = 0x200;        /* the PIT tick, ring full */
    kwork_snapshot(&t); ktimer_snapshot(&ts);
    CHECK(ts.due == KTIMER_IRQ_BATCH && ts.armed == 10 - KTIMER_IRQ_BATCH && timer_latch.raised);
    CHECK(t.latch_pending == s.latch_pending + 1 && t.pending == KWORK_CAPACITY && t.lost == s.lost && t.queued == s.queued);
    flags = 0; for (unsigned i = 0; i < 100; i++) ktimer_tick(g_ticks); flags = 0x200;  /* later ticks fold into the bit */
    kwork_snapshot(&t);
    CHECK(t.latch_pending == s.latch_pending + 1 && t.latched == s.latched + 1 && t.lost == s.lost);
    CHECK(work_turn() && timer_seen == before + 1 && !fill_seen);       /* next turn: one timer, no ring entry first */
    /* timer_work transfers the next due entries and raises its own latch
     * (a new turn): the ten timers complete in ten latch turns that
     * alternate with nine ring entries, and g_ticks never advances. */
    for (unsigned i = 0; i < 18; i++) CHECK(work_turn());
    ktimer_snapshot(&ts);
    CHECK(timer_seen == before + 10 && fill_seen == 9 && !ts.armed && !ts.due && !timer_latch.raised && g_ticks == 1);
    drain_work();
    CHECK(fill_seen == KWORK_CAPACITY);

    /* kwait_wake_irq with the ring full (USB HID, the poll wake, the pointer
     * tracker): its own ring entry is refused and the queue's notification
     * timer armed for the current tick. Round 2 (lead decision 4): it raises
     * the timer service's latch itself, so the worker's next turn wakes the
     * first waiter with no tick in between; the notification re-armed for
     * the second (ring still full, asked for from inside the service) is
     * taken by the service's own continuation. g_ticks never advances. */
    static struct kwait q;
    kwait_init(&q);
    bool done = true;
    struct kwaiter a = { .task = &tasks[0], .queue = &q, .cond = ready, .arg = &done };
    struct kwaiter b = { .task = &tasks[1], .queue = &q, .cond = ready, .arg = &done };
    a.next = a.all_next = &b; q.head = waiters = &a;
    tasks[0].sync_waiter = &a; tasks[1].sync_waiter = &b;
    tasks[0].state = tasks[1].state = T_BLOCKED;
    fill_seen = 0;
    fill_ring();
    kwork_snapshot(&s);
    unsigned started = starts;
    uint64_t tick = g_ticks;
    struct ktimer_stats tb; ktimer_snapshot(&tb);
    flags = 0; kwait_wake_irq(&q, true); flags = 0x200;
    kwork_snapshot(&t); ktimer_snapshot(&ts);
    /* Refused by the ring (counted), armed for this tick, the service asked
     * for at once; the interrupt itself moved no timer. */
    CHECK(q.notify_active && q.notification.state == KTIMER_ARMED && starts == started && t.lost == s.lost + 1);
    CHECK(timer_latch.raised && t.latch_pending == s.latch_pending + 1 && ts.transferred == tb.transferred && !ts.due);
    CHECK(work_turn() && starts == started + 1 && tasks[0].state == T_READY && tasks[1].state == T_BLOCKED && !fill_seen);
    CHECK(q.notify_active && timer_latch.raised && g_ticks == tick);    /* re-armed, due again, still no tick */
    CHECK(work_turn() && fill_seen == 1 && starts == started + 1);      /* the ring entry that waited through the latch turn */
    CHECK(work_turn() && starts == started + 2 && tasks[1].state == T_READY && !q.notify_active && g_ticks == tick);
    ktimer_snapshot(&ts);
    CHECK(!ts.armed && !ts.due && ts.max_irq_batch <= KTIMER_IRQ_BATCH);
    wait_unlink(&a); wait_unlink(&b);
    CHECK(!waiters && !q.head && !q.notify_cursor);
    tasks[0].state = tasks[1].state = T_RUNNING;
    current(0);
    drain_work();
    CHECK(fill_seen == KWORK_CAPACITY && !has_work(0));

    /* The rearm_refused record of a shut-down timer (fx-kmod KM10.4): a
     * timer is recorded once, so a refused hand-off left the record in its
     * ring until another timer was refused. */
    static struct ktimer shut;
    static uint32_t shut_generation;
    shut_generation = gen_alloc();
    CHECK(ktimer_shutdown_sync(&shut));
    fill_seen = 0;
    fill_ring();
    kwork_snapshot(&s);
    unsigned reported = refusal_reports;
    flags = 0;                           /* armed from an interrupt */
    ktimer_arm(&shut, g_ticks + 1, 7, 0, &shut_generation, timer_callback);
    ktimer_arm(&shut, g_ticks + 1, 7, 0, &shut_generation, timer_callback);
    flags = 0x200;
    kwork_snapshot(&t); ktimer_snapshot(&ts);
    CHECK(shut.state == KTIMER_CANCELLED && shut.refused && timer_refused_latch.raised && refusal_reports == reported);
    CHECK(t.lost == s.lost && t.latch_pending == s.latch_pending + 1 && !ts.armed);
    CHECK(work_turn() && refusal_reports == reported + 1 && !fill_seen && !timer_refused_count);
    drain_work();
    CHECK(refusal_reports == reported + 1 && fill_seen == KWORK_CAPACITY);
    CHECK(ktimer_reset(&shut));
    kwork_snapshot(&t);
    CHECK(!t.pending && !t.latch_pending && t.latched == t.latch_completed);
    g_ticks = 0;
    puts("fx-irqchain timers: ring full (65th entry refused), the tick's request is a latch: no loss counted, first due timer at the "
         "worker's next turn, ten timers in ten latch turns alternating with nine ring entries and no further tick; "
         "kwait_wake_irq fallback raises the timer latch itself: two waiters woken in three worker turns with no tick; "
         "rearm_refused record not lost PASS");
}
static void test_irq_notification(void)
{
    static struct kwait q;
    kwait_init(&q);
    bool done=true;
    struct kwaiter a={.task=&tasks[0],.queue=&q,.cond=ready,.arg=&done};
    struct kwaiter b={.task=&tasks[1],.queue=&q,.cond=ready,.arg=&done};
    a.next=a.all_next=&b;q.head=waiters=&a;
    tasks[0].sync_waiter=&a;tasks[1].sync_waiter=&b;
    tasks[0].state=tasks[1].state=T_BLOCKED;
    unsigned before=starts;flags=0;
    for(unsigned i=0;i<1000;i++)kwait_wake_irq(&q,true);
    CHECK(starts==before && q.notifications==1000 && q.notify_active);
    /* Cancel the first stack waiter before the deferred cursor reaches it. */
    ksync_task_exit(&tasks[0]);tasks[0].state=T_ZOMBIE;
    flags=0x200;drain_work();
    CHECK(starts==before+1 && tasks[1].state==T_READY && !q.notify_active);
    wait_unlink(&b);CHECK(!waiters && !q.head && !q.notify_cursor);
    current(0);
    puts("f0-46 IRQ notifications: 1000 captures do no predicate/donation/ready walk, one cancelled owner, one live completion, counted bounded continuations PASS");
}
/* f1-90: the audio refill's single wait is the interrupt's own deferred
 * work and is woken in the top half; any other waiter, an I/O wake or a
 * second waiter keeps the deferred, bounded notification path. */
static void test_audio_irq_wake(void)
{
    static struct kwait q;
    bool done=true;
    for (unsigned mode=0;mode<4;mode++) {
        kwait_init(&q);
        struct kwaiter a={.task=&tasks[0],.queue=&q,.cond=ready,.arg=&done};
        struct kwaiter b={.task=&tasks[1],.queue=&q,.cond=ready,.arg=&done};
        q.head=waiters=&a; if (mode==2) a.next=a.all_next=&b;
        tasks[0].sync_waiter=&a;tasks[1].sync_waiter=&b;
        tasks[0].audio_class=mode!=1;tasks[0].state=tasks[1].state=T_BLOCKED;
        struct kwork_stats before_work;kwork_snapshot(&before_work);
        unsigned before=starts;flags=0;
        kwait_wake_irq(&q,mode==3);
        struct kwork_stats after_work;kwork_snapshot(&after_work);
        if (!mode) CHECK(starts==before+1 && tasks[0].state==T_READY && !q.notify_active && after_work.queued==before_work.queued);
        else CHECK(starts==before && q.notify_active && after_work.queued==before_work.queued+1);
        flags=0x200;drain_work();
        CHECK(tasks[0].state==T_READY && !q.notify_active);
        if (mode==2) { CHECK(tasks[1].state==T_READY); wait_unlink(&b); }
        wait_unlink(&a);CHECK(!waiters && !q.head);
        tasks[0].audio_class=false;tasks[0].state=tasks[1].state=T_RUNNING;
    }
    current(0);
    puts("f1-90 IRQ wake: audio-class single waiter woken in the top half without deferred work; other, shared or I/O waits stay deferred PASS");
}
static unsigned coalesced_seen, coalesced_count;
static void coalesced_work(void *arg)
{
    (void)arg;coalesced_seen++;coalesced_count=kwork_notifications();
    if(coalesced_seen==1)for(unsigned i=0;i<1000;i++)CHECK(kwork_queue(coalesced_work,0));
}
static void test_coalesced_work(void)
{
    current(0);
    for(unsigned i=0;i<1000;i++)CHECK(kwork_queue(coalesced_work,0));
    struct kwork_stats s;kwork_snapshot(&s);CHECK(s.pending==1);
    drain_work();CHECK(coalesced_seen==2 && coalesced_count==1000);
    kwork_snapshot(&s);CHECK(!s.pending && s.coalesced>=1998);
    puts("f0-46 deferred: 2000 notifications, two counted turns, callback self-notifications requeue, no inline chain PASS");
}
static fs_lock contended_fs;
static unsigned fs_schedules;
static void release_fs_owner(void)
{
    CHECK(!flags && g_current->state == T_BLOCKED && g_current->prio == P_DEVICE);
    struct task *waiter = g_current;
    g_current = &tasks[0]; CHECK(g_current->prio == P_NORMAL);
    fs_schedules++;
    fs_lock_drop(&contended_fs);
    g_current = waiter;
}
static void test_fs_wait_lock(void)
{
    fs_lock_init(&contended_fs);
    for (unsigned i = 0; i < 32; i++) {
        current(0); tasks[0].prio = P_NORMAL;
        fs_lock_take(&contended_fs); CHECK(contended_fs.held && flags == 0x200);
        current(1); tasks[1].prio = P_DEVICE; on_schedule = release_fs_owner;
        fs_lock_take(&contended_fs);
        CHECK(contended_fs.held && flags == 0x200 && !contended_fs.wait.head && !waiters);
        fs_lock_drop(&contended_fs); CHECK(!contended_fs.held && flags == 0x200);
    }
    CHECK(fs_schedules == 32);
    on_schedule = 0; current(0);
    /* Wake before enqueue: the recheck acquires without sleeping. */
    fs_lock_take(&contended_fs); fs_lock_drop(&contended_fs);
    unsigned before = schedules;
    fs_lock_take(&contended_fs); CHECK(schedules == before); fs_lock_drop(&contended_fs);
    fs_lock_destroy(&contended_fs);
    puts("kernel fs_lock: P_DEVICE blocks behind P_NORMAL, wake/recheck, IF and waiter baselines PASS");
}
/* fx-e500boot (Compaq Armada E500, 2026-12-04): the boot task asked for the
 * namespace lock it held and waited in one-second slices for the rest of the
 * boot ("[sched] donation_cycle waiter=8 owner=8", 428 records). A filesystem
 * lock is not recursive and only its holder releases it: the request stops
 * with a named panic instead. A wait on any other queue the waiter owns is
 * named once a second with the wait's caller and class. */
static unsigned self_wait_schedules;
static void self_wait_escape(void)
{
    /* Without the check the take would sleep here for ever. */
    if (++self_wait_schedules > 3 && expect_panic) {
        puts("FAIL fs_lock: the recursive take slept instead of stopping"); fflush(stdout); failures++;
        longjmp(panic_env, 1);
    }
    g_ticks = g_current->wake_tick; g_current->state = T_READY;
}
static bool never_ready(void *arg) { (void)arg; return false; }
static void test_fs_lock_recursive(void)
{
    static fs_lock ns;
    fs_lock_init(&ns); fs_lock_classify(&ns, 1, '-');
    current(0); strcpy(tasks[0].name, "probes");
    fs_lock_take(&ns);
    unsigned before = schedules; self_wait_schedules = 0; on_schedule = self_wait_escape; last_log[0] = 0;
    PANICS(fs_lock_take(&ns));
    CHECK(strstr(last_log, "fs: recursive lock") && schedules == before && !self_wait_schedules);
    CHECK(ns.held && ns.wait.owner == &tasks[0] && ns.next == ns.serving + 1 && !ns.wait.head);
    flags = 0x200;
    /* Another task's wait for the same lock is the ordinary contended path. */
    contended_fs = ns; fs_schedules = 0;
    current(1); tasks[1].prio = P_DEVICE; tasks[0].prio = P_NORMAL; on_schedule = release_fs_owner;
    fs_lock_take(&contended_fs); CHECK(fs_schedules == 1 && contended_fs.wait.owner == &tasks[1]);
    fs_lock_drop(&contended_fs); fs_lock_destroy(&contended_fs);
    /* A wait on an owned queue by its owner: the cycle record and its place. */
    static struct kwait owned;
    kwait_init(&owned); current(0); kwait_set_owner(&owned, &tasks[0]);
    cycle_recorded = false; on_schedule = 0; last_log[0] = 0; g_ticks += 5000;
    CHECK(!kwait_wait_until(&owned, never_ready, 0, g_ticks + 10));
    CHECK(!strncmp(last_log, "[sched] self_wait task=probes#", 30) && strstr(last_log, " site=") && strstr(last_log, " kind="));
    kwait_set_owner(&owned, 0); on_schedule = 0; current(0);
    puts("kernel fs_lock: a recursive take is a named panic, not a silent self-wait; owned-queue self-wait is named PASS");
}
static void overrun_work(void *arg) { (void)arg; g_ticks += 2; }
static void test_work_report_bound(void)
{
    unsigned before = budget_reports;
    bool tsc = g_cpu_tsc; g_cpu_tsc = false; /* deterministic two-ms callbacks */
    for (unsigned i = 0; i < 2048; i++) {
        current(0); CHECK(kwork_queue(overrun_work, 0)); drain_work();
    }
    struct kwork_stats s; kwork_snapshot(&s);
    CHECK(s.budget_violations >= 2048 && budget_reports - before <= 10 && !s.pending);
    g_cpu_tsc = tsc;
    puts("kernel work reports: 2048 sustained overruns produce at most ten reports PASS");
}

static unsigned calls_a, calls_b;
static bool source_a, source_b;
static bool irq_a(unsigned irq, const char *owner)
{
    CHECK((!(flags & 0x200) || masked[irq]) && strcmp(owner, "irq-a") == 0);
    calls_a++;
    if (irq_clock_model) irq_test_cycles += irq_work_us;
    return source_a;
}
static bool irq_b(unsigned irq, const char *owner)
{
    CHECK((!(flags & 0x200) || masked[irq]) && strcmp(owner, "irq-b") == 0);
    calls_b++;
    return source_b;
}

static unsigned calls_third;
static bool irq_third(unsigned irq, const char *owner)
{
    CHECK((!(flags & 0x200) || masked[irq]) && strcmp(owner, "irq-c") == 0);
    calls_third++;
    return true;
}

static void fake_irq(unsigned irq)
{
    CHECK(handlers[irq] && !masked[irq]);
    struct trap_frame tf = { .vector = 0x20 + irq };
    flags = 0;
    eoi_pending = true;
    handlers[irq](&tf);
    CHECK(masked[irq] == (chains[irq].stats.deferred || chains[irq].stats.quarantined || chains[irq].stats.disabled ||
                          chain_threads_pending(&chains[irq])));
    eois++;
    eoi_pending = false;
    flags = 0x200;
}

static int irq_claim(unsigned irq, const char *owner)
{
    int h = registry_claim(RES_IRQ, irq, irq + 1, owner, true);
    CHECK(h >= 0);
    CHECK(registry_activate(h, registry_get((unsigned)h)->generation) == 0);
    return h;
}
static int async_claim;
static gen_t async_generation;
static uint32_t async_token=1;
static bool async_source(unsigned irq,const char *owner)
{
    CHECK(irq==7 && !strcmp(owner,"async-net") && eoi_pending);
    /* Qualified native function mask occurs here, before pending/EOI;
     * this model never masks the shared PIC line. */
    CHECK(!irq_chain_pending(irq,async_claim,async_generation+1,async_token));
    CHECK(irq_chain_pending(irq,async_claim,async_generation,async_token));
    return false; /* pending is separate from the synchronous Boolean */
}
static void test_async_irq(void)
{
    current(0);
    async_claim=irq_claim(7,"async-net");
    async_generation=registry_get((unsigned)async_claim)->generation;
    int peer=irq_claim(7,"irq-b");source_b=false;
    CHECK(!irq_chain_add(7,async_source,"async-net") && !irq_chain_add(7,irq_b,"irq-b"));
    struct irq_chain_stats before,after;CHECK(irq_chain_snapshot(7,&before));
    CHECK(!irq_chain_pending(7,async_claim,async_generation,async_token)); /* outside callback */
    for(unsigned i=0;i<1002;i++) fake_irq(7);
    CHECK(irq_chain_snapshot(7,&after) && !after.quarantined && !after.disabled && !masked[7]);
    CHECK(after.unclaimed==before.unclaimed && after.pending_passes==before.pending_passes+1002);
    /* Linux note_interrupt: the first pass that only woke a thread is noted,
     * each later one is judged by the threads' handled count, which has not
     * moved: 1001 unhandled of 1001 counted, far below the window. */
    CHECK(after.irqs_unhandled==1001 && after.irq_count==1001);
    CHECK(irq_chain_resolve_pending(7,async_claim,async_generation,1,false));
    CHECK(!irq_chain_resolve_pending(7,async_claim,async_generation,1,true));
    async_token=2;fake_irq(7);
    CHECK(!irq_chain_resolve_pending(7,async_claim,async_generation,1,true));
    CHECK(!registry_quarantine(async_claim,async_generation));
    CHECK(!irq_chain_resolve_pending(7,async_claim,async_generation,2,true));
    source_b=true;unsigned calls=calls_b;fake_irq(7);
    CHECK(calls_b==calls+1 && !masked[7]);drain_work();
    CHECK(!irq_chain_remove(7,irq_b,"irq-b"));release_active(peer);
    puts("ND14 shared IRQ: pending separated from not-mine, stale/duplicate generations/tokens refused, peer survives PASS");
}
static unsigned shared_status[3], shared_acks[3], shared_calls[3];
static bool assert_during_handler;
static bool three_devices(unsigned irq, const char *owner)
{
    unsigned i = (unsigned)(owner[0] - '0');
    CHECK(i < 3 && (!(flags & 0x200) || masked[irq]));
    shared_calls[i]++;
    unsigned status = shared_status[i];
    if (status) { shared_acks[i] |= status; shared_status[i] &= ~status; }
    if (i == 2 && assert_during_handler) { shared_status[0] |= 8; assert_during_handler = false; }
    return status != 0;
}
static void test_three_shared_devices(void)
{
    static const char *const owners[] = {"0-audio", "1-usb", "2-net"};
    int handles[3]; unsigned before = eois;
    for (unsigned i = 0; i < 3; i++) {
        handles[i] = irq_claim(7, owners[i]);
        CHECK(!irq_chain_add(7, three_devices, owners[i]));
    }
    for (unsigned i = 0; i < 3; i++) {
        shared_status[i] = 1u << i;
        fake_irq(7); drain_work();
        CHECK(shared_acks[i] == (1u << i) && eois == before + i + 1);
    }
    shared_status[2] = 4; assert_during_handler = true;
    fake_irq(7); drain_work();
    CHECK(shared_status[0] == 8 && !masked[7]); /* asserted after its handler */
    fake_irq(7); drain_work();
    CHECK(!shared_status[0] && shared_acks[0] == 9 && eois == before + 5);
    for (unsigned i = 0; i < 3; i++) CHECK(shared_calls[i] == 5);
    /* Failed device has stopped its source; detach after a normal pass. */
    fake_irq(7);
    CHECK(!irq_chain_remove(7, three_devices, owners[1]));
    release_active(handles[1]);
    drain_work(); CHECK(!masked[7]);
    shared_status[0] = shared_status[2] = 16;
    fake_irq(7); drain_work();
    CHECK(shared_calls[1] == 6 && shared_calls[0] == 7 && shared_calls[2] == 7);
    struct irq_chain_stats s;
    CHECK(irq_chain_snapshot(7, &s) && s.participants == 2 && s.handled == 6 && s.unclaimed == 1);
    CHECK(registry_get((unsigned)handles[1])->state == RS_RELEASED);
    irq_chain_spurious(7); irq_chain_spurious(15);
    CHECK(irq_chain_snapshot(7, &s) && s.spurious == 1 && eois == before + 7);
    CHECK(irq_chain_snapshot(15, &s) && s.spurious == 1);
    unsigned mask_before = masks, unmask_before = unmasks;
    for (unsigned i = 0; i < 3; i += 2) {
        CHECK(!irq_chain_remove(7, three_devices, owners[i])); release_active(handles[i]);
    }
    CHECK(!masked[7] && !handlers[7] && masks == mask_before && unmasks == unmask_before);
    puts("shared INTx: three devices, interleaved/late assertion, one EOI per pass, failed device release preserves peers PASS");
}
/* fx-isodevices: disk, sound, NIC and USB on one level line. The register
 * sources are independent fixtures; delivery, leases and detach are the
 * production registry chain. Exercise every combination, not just one busy
 * member with idle peers. */
static unsigned iso_status[4], iso_calls[4], iso_acks[4];
static bool iso_late;
static bool iso_irq_member(unsigned irq, const char *owner)
{
    unsigned i = (unsigned)(owner[0] - '0');
    CHECK(irq == 7 && i < 4 && !flags && eoi_pending);
    iso_calls[i]++;
    unsigned status = iso_status[i];
    iso_acks[i] |= status;
    iso_status[i] &= ~status;
    if (i == 3 && iso_late) { iso_status[0] = 0x80; iso_late = false; }
    return status != 0;
}
static void test_four_shared_devices(void)
{
    static const char *const owners[] = {"0-disk", "1-audio", "2-net", "3-usb"};
    int handles[4];
    for (unsigned i = 0; i < 4; i++) {
        handles[i] = irq_claim(7, owners[i]);
        CHECK(!irq_chain_add(7, iso_irq_member, owners[i]));
    }
    struct irq_chain_stats before, after;
    CHECK(irq_chain_snapshot(7, &before) && before.participants == 4);
    unsigned first_eoi = eois;
    for (unsigned sources = 1; sources < 16; sources++) {
        for (unsigned i = 0; i < 4; i++) iso_status[i] = sources & (1u << i);
        fake_irq(7); drain_work();
        CHECK(!masked[7] && eois == first_eoi + sources);
        for (unsigned i = 0; i < 4; i++) CHECK(!iso_status[i] && iso_calls[i] == sources);
    }
    for (unsigned i = 0; i < 4; i++) CHECK(iso_acks[i] == (1u << i));
    /* A disk completion after its callback remains for the next level IRQ. */
    iso_status[3] = 8; iso_late = true;
    fake_irq(7); CHECK(iso_status[0] == 0x80 && !masked[7]);
    fake_irq(7); drain_work(); CHECK(!iso_status[0]);
    CHECK(irq_chain_snapshot(7, &after) && after.handled - before.handled == 17 &&
          after.unclaimed == before.unclaimed && eois == first_eoi + 17);
    /* Refusing an exclusive driver must not disturb shared delivery. */
    CHECK(registry_claim(RES_IRQ, 7, 8, "isa-exclusive", false) < 0);
    /* A USB failure revokes only its lease. The other three still complete
     * in one pass, without masking their common PIC input. */
    unsigned usb_calls = iso_calls[3];
    CHECK(!registry_quarantine(handles[3], registry_get((unsigned)handles[3])->generation));
    drain_work();
    for (unsigned i = 0; i < 3; i++) iso_status[i] = 0x100;
    fake_irq(7); drain_work();
    CHECK(!masked[7] && iso_calls[3] == usb_calls);
    CHECK(irq_chain_snapshot(7, &after) && after.participants == 3 && !after.quarantined);
    for (unsigned i = 0; i < 3; i++) {
        CHECK(!iso_status[i] && (iso_acks[i] & 0x100));
        CHECK(!irq_chain_remove(7, iso_irq_member, owners[i])); release_active(handles[i]);
    }
    /* Fixture disposal: the fake controller and its retained lease vanish
     * with this model. Production never releases an unproved DMA owner. */
    res[handles[3]].state = RS_RELEASED; counters.live--;
    puts("PASS fx-isodevices shared IRQ: disk/audio/net/USB, all 15 source sets, late disk completion, exclusive refusal, USB quarantine preserves peers");
}
static int fatal_irq_lease;
static unsigned fatal_irq_passes;
static bool fatal_irq_source(unsigned irq, const char *owner)
{
    CHECK(irq == 6 && !strcmp(owner, "fatal-usb") && !flags && eoi_pending);
    fatal_irq_passes++;
    CHECK(!registry_quarantine(fatal_irq_lease, registry_get((unsigned)fatal_irq_lease)->generation));
    CHECK(!masked[irq]); /* only this member is revoked, before EOI */
    return true;       /* a persistent source claims every pass */
}
static void test_claimed_fatal_quarantine(void)
{
    fatal_irq_lease = irq_claim(6, "fatal-usb");
    int peer = irq_claim(6, "irq-b");
    CHECK(!irq_chain_add(6, fatal_irq_source, "fatal-usb"));
    CHECK(!irq_chain_add(6, irq_b, "irq-b"));
    unsigned mask_before = masks, unmask_before = unmasks, eoi_before = eois;
    fake_irq(6);
    struct irq_chain_stats s;
    CHECK(irq_chain_snapshot(6, &s) && !s.quarantined && s.participants == 1 && s.passes == 1 && !s.unclaimed);
    CHECK(fatal_irq_passes == 1 && eois == eoi_before + 1 && !masked[6]);
    CHECK(registry_get((unsigned)peer)->state == RS_ACTIVE);
    drain_work();
    unsigned calls = calls_b;
    fake_irq(6); drain_work();
    CHECK(fatal_irq_passes == 1 && calls_b == calls + 1);
    CHECK(!masked[6] && masks == mask_before && unmasks == unmask_before);
    CHECK(!chains[6].members[0].handler);
    puts("shared IRQ: self-quarantine clears one member before EOI; peers continue without mask writes PASS");
}

static unsigned newcomer_calls;
static bool irq_newcomer(unsigned irq,const char *owner)
{
    CHECK((!(flags&0x200) || masked[irq]) && !strcmp(owner,"irq-c"));
    newcomer_calls++;return true;
}
static void test_chain_smi_budget(void)
{
    unsigned detached_before=detached_reports;
    current(0); irq_clock_model = true; g_cpu_tsc = true; g_tsc_per_ms = 1000;
    source_a = source_b = true;
    int a = irq_claim(4, "irq-a"), b = irq_claim(4, "irq-b");
    CHECK(!irq_chain_add(4, irq_a, "irq-a") && !irq_chain_add(4, irq_b, "irq-b"));
    unsigned nb = calls_b;
    irq_stall_read = 6; /* second read of the first member's end probe */
    fake_irq(4);
    struct irq_chain_stats s;
    CHECK(irq_chain_snapshot(4, &s) && s.deferred && s.smi_attributed == 1 && !s.quarantined);
    CHECK(calls_b == nb && !chains[4].members[0].budget.count);
    drain_work(); CHECK(calls_b == nb + 1 && !masked[4]);
    irq_work_us = 2100;
    for (unsigned i = 0; i < 3; i++) {
        /* The third overrun detaches the offender in a deferred pass: its
         * report and the pass's continuation both need the worker. They
         * competed for ring slots; fx-irqchain made both latches, so the
         * ring is forced full here and neither is refused. */
        if (i == 2) fill_ring();
        fake_irq(4); drain_work();
        CHECK(irq_chain_snapshot(4, &s) && !s.quarantined && !masked[4]);
        CHECK(s.smi_attributed == 1 && s.participants == (i == 2 ? 1u : 2u));
        CHECK(registry_get((unsigned)b)->state == RS_ACTIVE);
    }
    CHECK(registry_get((unsigned)a)->state == RS_QUARANTINED);
    CHECK(calls_b == nb + 4);
    CHECK(detached_reports==detached_before+1 && strstr(last_detached,"irq=4 owner=irq-a"));
    /* f0-40: the failed lease must not reject an unrelated future member
     * while the surviving peer still owns this healthy shared line. */
    CHECK(registry_claim(RES_IRQ,4,5,"irq-a",true)==-EINVAL); /* no self-restart */
    CHECK(registry_claim(RES_IRQ,4,5,"exclusive",false)==-EINVAL);
    int newcomer=registry_claim(RES_IRQ,4,5,"irq-c",true);
    CHECK(newcomer>=0);if(newcomer<0)exit(1);
    CHECK(strstr(last_log,"stage=irq-member-admit irq=4 owner=irq-c retained=irq-a"));
    gen_t admitted=registry_get((unsigned)newcomer)->generation;
    CHECK(!registry_activate(newcomer,admitted) && !irq_chain_add(4,irq_newcomer,"irq-c"));
    irq_work_us=0;nb=calls_b;fake_irq(4);drain_work();
    CHECK(newcomer_calls==1 && calls_b==nb+1 && !masked[4] && !chains[4].stats.quarantined);
    CHECK(registry_get((unsigned)a)->state==RS_QUARANTINED);
    CHECK(!irq_chain_remove(4,irq_newcomer,"irq-c"));release_active(newcomer);
    /* Replay a lease already released elsewhere: never invoke that slot. */
    res[b].state = RS_RELEASED;
    nb = calls_b; fake_irq(4); drain_work();
    CHECK(calls_b == nb && !chains[4].stats.participants && !chains[4].stats.quarantined);
    res[b].state = RS_ACTIVE; /* restore fixture accounting for real release */
    release_active(b);
    CHECK(registry_claim(RES_IRQ,4,5,"empty-line",true)==-EINVAL);
    /* A stale generation is skipped and cleared without poisoning peers. */
    a = irq_claim(3, "irq-a"); b = irq_claim(3, "irq-b");
    CHECK(!irq_chain_add(3, irq_a, "irq-a") && !irq_chain_add(3, irq_b, "irq-b"));
    chains[3].members[0].generation++;
    nb = calls_b; fake_irq(3); drain_work();
    CHECK(!chains[3].members[0].handler && calls_b == nb + 1 && !masked[3]);
    CHECK(registry_get((unsigned)b)->state == RS_ACTIVE && !chains[3].stats.quarantined);
    /* A mismatched IRQ identity is corruption of the line itself. */
    res[b].end++;
    fake_irq(3); drain_work();
    CHECK(chains[3].stats.quarantined && masked[3]);
    irq_clock_model = false; irq_work_us = 0; g_tsc_per_ms = 1ull << 40;
    puts("shared IRQ F0-39: measured SMI defers without fault; third genuine overrun detaches only offender; stale skip and corrupt-line quarantine PASS");
}

static void test_irq_chain(void)
{
    current(0);
    int a = irq_claim(11, "irq-a"), b = irq_claim(11, "irq-b");
    unsigned w = writes;
    CHECK(irq_chain_add(0, irq_a, "irq-a") == -EINVAL);
    CHECK(irq_chain_add(11, irq_a, "missing") == -EINVAL && writes == w);
    CHECK(irq_chain_add(11, irq_a, "irq-a") == 0);
    CHECK(irq_chain_add(11, irq_b, "irq-b") == 0);
    CHECK(irq_chain_add(11, irq_a, "irq-a") == -EINVAL);
    source_a = source_b = true;
    w = writes;
    struct kwork_stats work_before, work_after;
    kwork_snapshot(&work_before);
    fake_irq(11);
    kwork_snapshot(&work_after);
    CHECK(calls_a == 1 && calls_b == 1 && eois == 1 && writes == w && !masked[11]);
    CHECK(!chains[11].stats.deferred && work_after.queued == work_before.queued);
    drain_work();
    CHECK(!masked[11] && writes == w);
    source_a = false;
    fake_irq(11);
    CHECK(calls_a == 2 && calls_b == 2);
    gen_t ag = registry_get((unsigned)a)->generation;
    res[a].state=RS_CLAIMED; /* corrupt caller cannot use rollback around an attached IRQ */
    CHECK(registry_release(a,ag)==-EINVAL);
    res[a].state=RS_ACTIVE;
    CHECK(registry_quiesce(a, ag, idle_ok) == 0);
    CHECK(registry_release(a, ag) == -EINVAL); /* handler must be detached */
    drain_work();
    fake_irq(11);                         /* quiescing owner can still drain */
    CHECK(calls_a == 3 && calls_b == 3);
    CHECK(irq_chain_remove(11, irq_a, "irq-a") == 0);
    CHECK(registry_release(a, ag) == 0);
    drain_work();
    fake_irq(11);
    drain_work();
    CHECK(calls_a == 3 && calls_b == 4 && !masked[11]);
    source_b = false;
    unsigned mask_before = masks, unmask_before = unmasks;
    struct irq_chain_stats s;
    /* Round 2: 1000 consecutive unclaimed passes no longer take the line
     * (the rule this replaced); they are 1000 of the 100,000 Linux counts. */
    for (unsigned i = 0; i < 1000; i++) {
        fake_irq(11);
        drain_work();
        CHECK(irq_chain_snapshot(11, &s));
        CHECK(s.irqs_unhandled == i + 1 && s.irq_count == i + 1 && !s.quarantined && !s.disabled);
        CHECK(masks == mask_before && unmasks == unmask_before);
    }
    CHECK(!masked[11] && !s.quarantines && !s.disables && s.participants == 1);
    CHECK(s.handled == 4 && s.unclaimed == 1000 && s.passes == 1004);
    CHECK(registry_get((unsigned)b)->state == RS_ACTIVE);
    /* The one remaining cause of a quarantined line: a member record that
     * no longer matches its registry claim. The line is masked for the
     * boot and the lease quarantined; the record says mode=masked. */
    unsigned quarantine_before = quarantine_reports;
    res[b].shareable = false;
    fake_irq(11);
    res[b].shareable = true;
    drain_work();
    CHECK(irq_chain_snapshot(11, &s) && s.quarantined && !s.disabled && masks == mask_before + 1 && unmasks == unmask_before);
    CHECK(quarantine_reports == quarantine_before + 1 &&
          strstr(last_log, "[irq] quarantined irq=11 owner=irq-b unclaimed=1000 window=1000 mode=masked"));
    CHECK(masked[11] && s.quarantines == 1 && s.participants == 0);
    CHECK(registry_get((unsigned)b)->state == RS_QUARANTINED);
    CHECK(registry_release(b, registry_get((unsigned)b)->generation) == -EINVAL);
    CHECK(registry_claim(RES_IRQ, 11, 12, "new-sharer", true) == -EINVAL);
    CHECK(irq_chain_add(11, irq_b, "irq-b") == -EINVAL);
    CHECK(irq_chain_remove(11, irq_b, "irq-b") == -ENOENT && masked[11]); /* detached by the quarantine */

    /* Remaining handlers run in the worker after the aggregate IRQ budget. */
    a = irq_claim(10, "irq-a");
    b = irq_claim(10, "irq-b");
    CHECK(irq_chain_add(10, irq_a, "irq-a") == 0);
    CHECK(irq_chain_add(10, irq_b, "irq-b") == 0);
    source_a = source_b = true;
    unsigned nb = calls_b;
    mask_before = masks; unmask_before = unmasks;
    g_tsc_per_ms = 1;
    fake_irq(10);
    CHECK(calls_b == nb && masked[10] && masks == mask_before + 1 && unmasks == unmask_before);
    /* Even an already latched dispatch while deferred must not mask twice. */
    struct trap_frame pending = { .vector = 0x20 + 10 };
    flags = 0; handlers[10](&pending); flags = 0x200;
    CHECK(masks == mask_before + 1);
    g_tsc_per_ms = 1ull << 40;
    drain_work();
    CHECK(calls_b == nb + 1 && !masked[10] && masks == mask_before + 1 && unmasks == unmask_before + 1);
    CHECK(irq_chain_snapshot(10, &s) && s.budget_violations == 1);
    g_tsc_per_ms = 1;
    fake_irq(10);
    g_tsc_per_ms = 1ull << 40;
    CHECK(irq_chain_remove(10, irq_b, "irq-b") == 0); /* deferred callback not yet invoked */
    release_active(b);
    drain_work();
    CHECK(calls_b == nb + 1 && !masked[10]);
    mask_before = masks; unmask_before = unmasks;
    CHECK(irq_chain_remove(10, irq_a, "irq-a") == 0);
    CHECK(irq_chain_remove(10, irq_b, "irq-b") == -ENOENT && !masked[10] && !handlers[10]); /* already removed */
    CHECK(masks == mask_before && unmasks == unmask_before);
    release_active(a);

    /* Clean reattach is a cached no-op. Removing the final member while
     * deferred must retain that existing mask until a new activation. */
    a = irq_claim(10, "irq-a");
    CHECK(!irq_chain_add(10, irq_a, "irq-a") && handlers[10]);
    CHECK(masks == mask_before && unmasks == unmask_before);
    g_tsc_per_ms = 1;
    fake_irq(10);
    g_tsc_per_ms = 1ull << 40;
    CHECK(chains[10].stats.deferred && masks == mask_before + 1);
    CHECK(!irq_chain_remove(10, irq_a, "irq-a") && !handlers[10]);
    release_active(a);
    drain_work();
    CHECK(!chains[10].stats.deferred && masked[10] && masks == mask_before + 1 && unmasks == unmask_before);
    a = irq_claim(10, "irq-a");
    CHECK(!irq_chain_add(10, irq_a, "irq-a") && !masked[10]);
    CHECK(masks == mask_before + 1 && unmasks == unmask_before + 1);
    CHECK(!irq_chain_remove(10, irq_a, "irq-a") && !handlers[10] && !masked[10]);
    release_active(a);

    /* A failed member proof during deferral preserves the peer/rearm. */
    a = irq_claim(5, "irq-a");
    b = irq_claim(5, "irq-b");
    CHECK(irq_chain_add(5, irq_a, "irq-a") == 0);
    CHECK(irq_chain_add(5, irq_b, "irq-b") == 0);
    mask_before = masks; unmask_before = unmasks;
    g_tsc_per_ms = 1;
    fake_irq(5);
    g_tsc_per_ms = 1ull << 40;
    CHECK(chains[5].stats.deferred && masks == mask_before + 1);
    CHECK(registry_quiesce(a, registry_get((unsigned)a)->generation, idle_bad) == -EFAULT);
    drain_work();
    CHECK(irq_chain_snapshot(5, &s) && !s.quarantined && !masked[5] && s.participants == 1);
    CHECK(registry_get((unsigned)a)->state == RS_QUARANTINED);
    CHECK(registry_get((unsigned)b)->state == RS_ACTIVE);
    CHECK(masks == mask_before + 1 && unmasks == unmask_before + 1);

    /* fx-irqchain: the work ring forced full. The continuation of a pass
     * that cannot finish in the interrupt was a ring entry; its refusal
     * quarantined the line and every member's lease until the next boot.
     * It is the line's latch: the pass is finished by the worker's next
     * turn, ahead of the 64 entries, and the line is re-armed. */
    a = irq_claim(9, "irq-a");
    b = irq_claim(9, "irq-b");
    CHECK(irq_chain_add(9, irq_a, "irq-a") == 0 && irq_chain_add(9, irq_b, "irq-b") == 0);
    source_a = source_b = true;
    fill_seen = 0;
    fill_ring();
    mask_before = masks; unmask_before = unmasks;
    kwork_snapshot(&work_before);
    /* A complete claiming pass asks the worker for nothing. */
    fake_irq(9);
    kwork_snapshot(&work_after);
    CHECK(irq_chain_snapshot(9, &s) && !s.quarantined && !s.deferred && !masked[9]);
    CHECK(masks == mask_before && unmasks == unmask_before && work_after.latched == work_before.latched);
    unsigned na = calls_a, budget_before = irq_budget_reports;
    nb = calls_b;
    g_tsc_per_ms = 1;
    fake_irq(9);
    /* A dispatch the PIC had latched while the pass is deferred: nothing runs, no second raise. */
    struct trap_frame latched = { .vector = 0x20 + 9 };
    flags = 0; handlers[9](&latched); flags = 0x200;
    g_tsc_per_ms = 1ull << 40;
    kwork_snapshot(&work_after);
    CHECK(irq_chain_snapshot(9, &s) && s.deferred && !s.quarantined && masked[9] && chain_latch[9].raised);
    CHECK(calls_a == na + 1 && calls_b == nb && masks == mask_before + 1 && unmasks == unmask_before);
    CHECK(work_after.pending == KWORK_CAPACITY && work_after.lost == work_before.lost &&
          work_after.latched == work_before.latched + 1 && work_after.latch_coalesced == work_before.latch_coalesced &&
          work_after.latch_pending == work_before.latch_pending + 1);
    CHECK(registry_get((unsigned)a)->state == RS_ACTIVE && registry_get((unsigned)b)->state == RS_ACTIVE);
    CHECK(work_turn() && !fill_seen);    /* the worker's next turn is the continuation */
    CHECK(irq_chain_snapshot(9, &s) && !s.deferred && !s.quarantined && !masked[9] && !chain_latch[9].raised);
    CHECK(calls_a == na + 1 && calls_b == nb + 1 && masks == mask_before + 1 && unmasks == unmask_before + 1);
    CHECK(irq_budget_reports == budget_before + 1 && s.budget_violations == 1 && s.participants == 2 && !s.quarantines);
    CHECK(registry_get((unsigned)a)->state == RS_ACTIVE && registry_get((unsigned)b)->state == RS_ACTIVE);
    /* The line serves its devices again while the ring is still full. */
    fake_irq(9);
    CHECK(calls_a == na + 2 && calls_b == nb + 2 && !masked[9] && masks == mask_before + 1);
    /* Three deferrals in a row, each finished by one latch turn; ring
     * entries alternate with them (one entry waits through each turn). */
    for (unsigned i = 0; i < 3; i++) {
        g_tsc_per_ms = 1; fake_irq(9); g_tsc_per_ms = 1ull << 40;
        CHECK(masked[9] && chain_latch[9].raised);
        unsigned turns = 0;
        while (chain_latch[9].raised && turns < 3) { CHECK(work_turn()); turns++; }
        CHECK(turns <= 2 && irq_chain_snapshot(9, &s) && !s.deferred && !s.quarantined && !masked[9]);
    }
    CHECK(calls_b == nb + 5 && fill_seen <= 3);

    /* A member detached outside a pass (its driver quarantines its own
     * lease from thread context) on a line that makes no further pass, ring
     * still full. The report was a ring entry: refused, its name kept the
     * member slot and the record waited for a pass that never came. */
    unsigned detached_before = detached_reports;
    kwork_snapshot(&work_before);
    CHECK(work_before.pending >= KWORK_CAPACITY - 3);
    fill_ring_again();
    kwork_snapshot(&work_before);
    CHECK(!registry_quarantine(a, registry_get((unsigned)a)->generation));
    kwork_snapshot(&work_after);
    CHECK(chains[9].detached[0][0] && detach_latch[9].raised && detached_reports == detached_before &&
          work_after.lost == work_before.lost && work_after.pending == KWORK_CAPACITY);
    unsigned seen = fill_seen, turns = 0;
    while (detach_latch[9].raised && turns < 3) { CHECK(work_turn()); turns++; }
    CHECK(turns <= 2 && fill_seen <= seen + 1);
    CHECK(detached_reports == detached_before + 1 && strstr(last_detached, "irq=9 owner=irq-a") && !chains[9].detached[0][0]);
    CHECK(irq_chain_snapshot(9, &s) && !s.quarantined && s.participants == 1 && !masked[9]);
    CHECK(registry_get((unsigned)b)->state == RS_ACTIVE);
    /* The freed slot takes a new member at once. */
    int c = irq_claim(9, "irq-c");
    CHECK(irq_chain_add(9, irq_third, "irq-c") == 0 && chains[9].members[0].handler == irq_third);
    fake_irq(9);
    CHECK(calls_third == 1 && !masked[9]);
    CHECK(irq_chain_remove(9, irq_third, "irq-c") == 0);
    release_active(c);

    /* Round 2: the stuck-line detector (Linux note_interrupt) with the ring
     * full. 100,000 unclaimed interrupts disable the line: masked, the
     * member kept and its lease ACTIVE, the record written by the line's
     * latch (mode=poll), the poll timer armed for 100 ms later. */
    source_b = false;
    unsigned quarantined_before = quarantine_reports;
    detached_before = detached_reports;
    fill_ring_again();
    kwork_snapshot(&work_before);
    mask_before = masks; unmask_before = unmasks;
    for (unsigned i = 0; i < IRQ_CHAIN_WINDOW; i++) {
        CHECK(!masked[9]);
        fake_irq(9);
    }
    kwork_snapshot(&work_after);
    CHECK(irq_chain_snapshot(9, &s) && s.disabled && !s.quarantined && s.disables == 1 && !s.quarantines);
    CHECK(masked[9] && masks == mask_before + 1 && unmasks == unmask_before && s.participants == 1);
    CHECK(registry_get((unsigned)b)->state == RS_ACTIVE && work_after.lost == work_before.lost);
    CHECK(chain_latch[9].raised && !detach_latch[9].raised && quarantine_reports == quarantined_before);
    CHECK(chain_poll_timer.state == KTIMER_ARMED && chain_poll_timer.deadline == g_ticks + IRQ_CHAIN_POLL_MS);
    unsigned report_turns = 0;           /* ahead of the 64 entries (one of them may be owed its turn) */
    while (chain_latch[9].raised && report_turns < 3) { CHECK(work_turn()); report_turns++; }
    CHECK(report_turns <= 2 && quarantine_reports == quarantined_before + 1 && !chain_latch[9].raised);
    CHECK(strstr(last_log, "[irq] quarantined irq=9 owner=irq-b unclaimed=100000 window=100000 mode=poll"));
    CHECK(irq_chain_snapshot(9, &s) && !s.deferred && masked[9] && detached_reports == detached_before);
    /* The poll with the ring still full: the timer service (a latch) raises
     * the poll latch; the device is served with interrupts off, 100 ms after
     * the trip, by latch turns that only alternate with ring entries. */
    nb = calls_b; source_b = true;
    g_ticks += IRQ_CHAIN_POLL_MS; flags = 0; ktimer_tick(g_ticks); flags = 0x200;
    unsigned poll_turns = 0;
    kwork_snapshot(&work_before);
    while (!chains[9].stats.polls && poll_turns < 6) { CHECK(work_turn()); poll_turns++; }
    kwork_snapshot(&work_after);
    CHECK(poll_turns <= 4 && irq_chain_snapshot(9, &s) && s.polls == 1 && s.poll_handled == 1 && calls_b == nb + 1);
    CHECK(s.disabled && masked[9] && unmasks == unmask_before && work_after.lost == work_before.lost);
    CHECK(work_after.pending >= KWORK_CAPACITY - 3 && work_before.pending - work_after.pending <= 2);
    CHECK(chain_poll_timer.state == KTIMER_ARMED && chain_poll_timer.deadline == g_ticks + IRQ_CHAIN_POLL_MS);
    /* A corrupt member record found by a poll quarantines the line (the
     * final state), and the poll stops: no member is left to serve. */
    source_b = false;
    res[b].shareable = false;
    g_ticks += IRQ_CHAIN_POLL_MS; flags = 0; ktimer_tick(g_ticks); flags = 0x200;
    drain_work();
    res[b].shareable = true;
    CHECK(irq_chain_snapshot(9, &s) && s.quarantined && s.quarantines == 1 && masked[9] && !s.participants && !s.deferred);
    CHECK(registry_get((unsigned)b)->state == RS_QUARANTINED);
    CHECK(detached_reports == detached_before + 1 && strstr(last_detached, "irq=9 owner=irq-b"));
    CHECK(quarantine_reports == quarantined_before + 2 && strstr(last_log, "owner=irq-b") && strstr(last_log, "mode=masked"));
    CHECK(chain_poll_timer.state != KTIMER_ARMED && chain_poll_timer.state != KTIMER_DUE);
    kwork_snapshot(&work_after);
    CHECK(!work_after.pending && !work_after.latch_pending &&
          work_after.latched == work_after.latch_completed + work_after.latch_cancelled);
    source_b = true;
    printf("kernel services IRQ: PASS (claiming pass/clean final detach=0 mask writes; deferral=1 mask/1 unmask; 1000 unclaimed passes take nothing; corrupt member record=1 quarantine mask; EOI, removal, budget)\n");
    printf("fx-irqchain shared IRQ: PASS (ring full, 65th entry refused: a deferred pass raises the line's latch, no loss counted, "
           "finished at the worker's next turn and re-armed, no member quarantined; detach report on an idle line not lost and its slot reused; "
           "100,000 unclaimed interrupts disable the line with its member and lease kept, reported through the latch, polled after 100 ms with the ring full)\n");
}


/* fx-irqchain round 2 (lead decision 1): the stuck-line detector is Linux
 * v6.12 kernel/irq/spurious.c note_interrupt with its numbers, and a
 * disabled line is polled as poll_spurious_irqs does. */
static bool stuck_claims[2];
static unsigned stuck_calls[2], stuck_calls_if0[2];
static bool stuck_member(unsigned irq, const char *owner)
{
    unsigned i = owner[6] == 'b';
    CHECK((!(flags & 0x200) || masked[irq]) && !strncmp(owner, "stuck-", 6));
    stuck_calls[i]++;
    if (!(flags & 0x200)) stuck_calls_if0[i]++;
    return stuck_claims[i];
}
static void stuck_passes(unsigned irq, unsigned n, bool claimed)
{
    stuck_claims[0] = claimed;
    for (unsigned i = 0; i < n; i++) fake_irq(irq);
    stuck_claims[0] = false;
}
/* One poll period: the tick that finds the poll timer due, then the worker. */
static void stuck_poll(void)
{
    g_ticks += IRQ_CHAIN_POLL_MS;
    flags = 0; ktimer_tick(g_ticks); flags = 0x200;
    drain_work();
}
/* An interrupt at the first instant IF is on (irq_restore's hook). */
static unsigned trip_seen;
static void trip_observer(void)
{
    if (!chains[14].stats.disabled) return;
    trip_seen++;
    CHECK(!chains[14].stats.irqs_unhandled && !chains[14].stats.irq_count && chain_poll_timer.state == KTIMER_ARMED);
}
static void test_stuck_line(void)
{
    current(0);
    struct irq_chain_stats s;
    int a = irq_claim(14, "stuck-a");
    CHECK(!irq_chain_add(14, stuck_member, "stuck-a"));
    unsigned mask_before = masks, unmask_before = unmasks, reports = quarantine_reports;
    g_ticks = 5000;

    /* The 100 ms rule. Unhandled interrupts more than HZ/10 apart restart
     * the unhandled count at 1 (time_after: strictly later than last + 100);
     * exactly 100 ms apart they accumulate. The window's count runs on. */
    for (unsigned i = 0; i < 200; i++) {
        g_ticks += IRQ_CHAIN_GAP_MS + 1;
        fake_irq(14);
        CHECK(irq_chain_snapshot(14, &s) && s.irqs_unhandled == 1 && s.irq_count == i + 1);
    }
    g_ticks += IRQ_CHAIN_GAP_MS; fake_irq(14);
    CHECK(irq_chain_snapshot(14, &s) && s.irqs_unhandled == 2 && s.irq_count == 201);
    g_ticks += IRQ_CHAIN_GAP_MS + 1; fake_irq(14);
    CHECK(irq_chain_snapshot(14, &s) && s.irqs_unhandled == 1 && s.irq_count == 202 && !s.disabled && !masked[14]);
    /* The rule the detector replaced would have quarantined here: 202
     * unclaimed passes in a row with no claimed pass, and 1000 more now. */
    for (unsigned i = 0; i < 1000; i++) { g_ticks += IRQ_CHAIN_GAP_MS + 1; fake_irq(14); }
    CHECK(irq_chain_snapshot(14, &s) && s.irqs_unhandled == 1 && s.irq_count == 1202 && s.unclaimed == 1202 && !s.disabled);
    /* The window ends at its 100,000th interrupt whatever they were: here
     * 98,798 claimed ones. One unhandled of 100,000: nothing, and the count
     * starts again. */
    stuck_passes(14, IRQ_CHAIN_WINDOW - 1202 - 1, true);
    CHECK(irq_chain_snapshot(14, &s) && s.irq_count == IRQ_CHAIN_WINDOW - 1 && s.irqs_unhandled == 1);
    stuck_passes(14, 1, true);
    CHECK(irq_chain_snapshot(14, &s) && !s.irq_count && !s.irqs_unhandled && !s.disabled);
    /* A line with only handled interrupts is not counted at all (the count
     * starts with the first unhandled one). */
    stuck_passes(14, 5000, true);
    CHECK(irq_chain_snapshot(14, &s) && !s.irq_count && !s.irqs_unhandled);

    /* The threshold, exactly. 99,900 unhandled of 100,000 is not "more than
     * 99,900": the line stays. */
    stuck_passes(14, 1, false);                           /* opens the window: 1 of 1 */
    stuck_passes(14, 99, true);                           /* 1 of 100 */
    stuck_passes(14, IRQ_CHAIN_UNHANDLED - 1, false);     /* 99,900 of 99,999 */
    CHECK(irq_chain_snapshot(14, &s) && s.irqs_unhandled == IRQ_CHAIN_UNHANDLED && s.irq_count == IRQ_CHAIN_WINDOW - 1);
    stuck_passes(14, 1, true);                            /* the 100,000th */
    CHECK(irq_chain_snapshot(14, &s) && !s.disabled && !s.quarantined && !masked[14] && !s.irq_count && !s.irqs_unhandled);
    CHECK(masks == mask_before && unmasks == unmask_before && quarantine_reports == reports && !s.disables);
    /* 99,901 of 100,000 is: disabled at the 100,000th interrupt. A second
     * member joins first, so the line has two to poll; a new member starts
     * the detector's counts again (Linux __setup_irq). */
    stuck_passes(14, 5, false);
    CHECK(irq_chain_snapshot(14, &s) && s.irqs_unhandled == 5 && s.irq_count == 5);
    int b = irq_claim(14, "stuck-b");
    CHECK(!irq_chain_add(14, stuck_member, "stuck-b"));
    CHECK(irq_chain_snapshot(14, &s) && !s.irqs_unhandled && !s.irq_count && !masked[14] && unmasks == unmask_before);
    stuck_passes(14, 1, false);
    stuck_passes(14, 98, true);
    stuck_passes(14, IRQ_CHAIN_UNHANDLED, false);         /* 99,901 of 99,999 */
    CHECK(irq_chain_snapshot(14, &s) && s.irqs_unhandled == IRQ_CHAIN_UNHANDLED + 1 && !s.disabled && !masked[14]);
    struct kwork_stats w0, w1;
    kwork_snapshot(&w0);
    stuck_passes(14, 1, true);                            /* the 100,000th, a handled one */
    kwork_snapshot(&w1);
    CHECK(irq_chain_snapshot(14, &s) && s.disabled && !s.quarantined && s.disables == 1 && !s.quarantines);
    CHECK(masked[14] && masks == mask_before + 1 && unmasks == unmask_before && s.participants == 2 && s.deferred);
    CHECK(!s.irq_count && !s.irqs_unhandled && chains[14].tripped == IRQ_CHAIN_UNHANDLED + 1);
    CHECK(registry_get((unsigned)a)->state == RS_ACTIVE && registry_get((unsigned)b)->state == RS_ACTIVE);
    CHECK(registry_valid(a, registry_get((unsigned)a)->generation) && registry_valid(b, registry_get((unsigned)b)->generation));
    CHECK(chain_latch[14].raised && w1.latched == w0.latched + 1 && quarantine_reports == reports);
    CHECK(chain_poll_timer.state == KTIMER_ARMED && chain_poll_timer.deadline == g_ticks + IRQ_CHAIN_POLL_MS);
    unsigned detached = detached_reports;
    drain_work();
    /* One record per member that stays attached, with Linux's numbers. */
    CHECK(quarantine_reports == reports + 2 && detached_reports == detached &&
          strstr(last_log, "[irq] quarantined irq=14 owner=stuck-b unclaimed=99901 window=100000 mode=poll"));
    CHECK(irq_chain_snapshot(14, &s) && !s.deferred && s.disabled && masked[14] && unmasks == unmask_before);

    /* An interrupt the PIC had latched before the mask runs no member. */
    unsigned calls = stuck_calls[0] + stuck_calls[1];
    struct trap_frame tf = { .vector = 0x20 + 14 };
    flags = 0; handlers[14](&tf); flags = 0x200;
    CHECK(stuck_calls[0] + stuck_calls[1] == calls && irq_chain_snapshot(14, &s) && s.passes == 3 * IRQ_CHAIN_WINDOW + 5005);

    /* The poll. Nothing before the 100 ms; then every member is called once
     * with interrupts off, and the timer is armed for the next period. */
    unsigned if0[2] = { stuck_calls_if0[0], stuck_calls_if0[1] };
    g_ticks += IRQ_CHAIN_POLL_MS - 1; flags = 0; ktimer_tick(g_ticks); flags = 0x200; drain_work();
    CHECK(irq_chain_snapshot(14, &s) && !s.polls && stuck_calls[0] + stuck_calls[1] == calls);
    g_ticks -= IRQ_CHAIN_POLL_MS - 1;
    stuck_poll();
    CHECK(irq_chain_snapshot(14, &s) && s.polls == 1 && !s.poll_handled && s.disabled && masked[14]);
    CHECK(stuck_calls_if0[0] == if0[0] + 1 && stuck_calls_if0[1] == if0[1] + 1 && stuck_calls[0] + stuck_calls[1] == calls + 2);
    CHECK(chain_poll_timer.state == KTIMER_ARMED && chain_poll_timer.deadline == g_ticks + IRQ_CHAIN_POLL_MS);
    /* The devices keep working: member b asserts and is served by the next
     * poll, 100 ms later; a poll pass is not judged by the detector. */
    stuck_claims[1] = true;
    stuck_poll();
    stuck_claims[1] = false;
    for (unsigned i = 0; i < 20; i++) stuck_poll();
    CHECK(irq_chain_snapshot(14, &s) && s.polls == 22 && s.poll_handled == 1 && !s.irq_count && !s.irqs_unhandled);
    CHECK(s.passes == 3 * IRQ_CHAIN_WINDOW + 5005 && s.disables == 1 && masked[14] && unmasks == unmask_before);
    CHECK(registry_get((unsigned)a)->state == RS_ACTIVE && registry_get((unsigned)b)->state == RS_ACTIVE);
    /* A poll pass that exceeds the interrupt budget continues in the worker
     * like an interrupt's pass, and leaves the line masked. */
    unsigned budget_before = irq_budget_reports, c0 = stuck_calls[0], c1 = stuck_calls[1];
    g_ticks += IRQ_CHAIN_POLL_MS; flags = 0; ktimer_tick(g_ticks); flags = 0x200;
    CHECK(work_turn());                                   /* the timer service raises the poll latch */
    g_tsc_per_ms = 1;
    CHECK(work_turn());                                   /* the poll: member a, then over budget */
    g_tsc_per_ms = 1ull << 40;
    CHECK(irq_chain_snapshot(14, &s) && s.deferred && s.polls == 23 && stuck_calls[0] == c0 + 1 && stuck_calls[1] == c1);
    drain_work();
    CHECK(irq_chain_snapshot(14, &s) && !s.deferred && s.disabled && masked[14] && unmasks == unmask_before);
    CHECK(stuck_calls[1] == c1 + 1 && irq_budget_reports == budget_before + 1 && s.participants == 2);
    CHECK(chain_poll_timer.state == KTIMER_ARMED);

    /* A new member (Linux __setup_irq): the detector starts again and the
     * line is unmasked, "another chance". The poll stops with its line. */
    int c = irq_claim(14, "irq-c");
    CHECK(!irq_chain_add(14, irq_third, "irq-c"));
    CHECK(irq_chain_snapshot(14, &s) && !s.disabled && !masked[14] && unmasks == unmask_before + 1 && s.participants == 3);
    unsigned third = calls_third;
    fake_irq(14);
    CHECK(calls_third == third + 1 && !masked[14]);
    unsigned polls = (unsigned)s.polls;
    stuck_poll();
    CHECK(irq_chain_snapshot(14, &s) && s.polls == polls && chain_poll_timer.state != KTIMER_ARMED &&
          chain_poll_timer.state != KTIMER_DUE);
    CHECK(!irq_chain_remove(14, irq_third, "irq-c"));
    release_active(c);
    /* Stuck again: disabled again, polled again. */
    stuck_passes(14, IRQ_CHAIN_WINDOW, false);
    CHECK(irq_chain_snapshot(14, &s) && s.disabled && s.disables == 2 && masked[14] && chains[14].tripped == IRQ_CHAIN_WINDOW);
    drain_work();
    CHECK(quarantine_reports == reports + 4 && chain_poll_timer.state == KTIMER_ARMED);
    stuck_poll();
    CHECK(irq_chain_snapshot(14, &s) && s.polls == polls + 1);
    /* A member added between a trip and the worker's turn that reports it.
     * The line is enabled again at once (the continuation still holds the
     * mask), and the record written afterwards is the trip's, with its
     * count, for every member now attached: not a "masked" quarantine with
     * the restarted counts. The continuation then unmasks. */
    c = irq_claim(14, "stuck-c");
    CHECK(!irq_chain_add(14, stuck_member, "stuck-c") && !masked[14]);    /* enabled: a third trip can happen */
    stuck_passes(14, IRQ_CHAIN_WINDOW, false);
    CHECK(irq_chain_snapshot(14, &s) && s.disabled && s.disables == 3 && s.deferred && masked[14] && chain_latch[14].raised);
    CHECK(!irq_chain_remove(14, stuck_member, "stuck-c") && masked[14]);
    unsigned unmasks_trip = unmasks, reports_trip = quarantine_reports;
    CHECK(!irq_chain_add(14, stuck_member, "stuck-c"));
    CHECK(irq_chain_snapshot(14, &s) && !s.disabled && s.deferred && masked[14] && unmasks == unmasks_trip &&
          !s.irq_count && !s.irqs_unhandled && quarantine_reports == reports_trip);
    drain_work();
    CHECK(quarantine_reports == reports_trip + 3 && !strstr(last_log, "mode=masked") &&
          strstr(last_log, "[irq] quarantined irq=14 owner=stuck-c unclaimed=100000 window=100000 mode=poll"));
    CHECK(irq_chain_snapshot(14, &s) && !s.disabled && !s.deferred && !s.quarantined && !masked[14] &&
          unmasks == unmasks_trip + 1 && s.participants == 3);
    calls = stuck_calls[0] + stuck_calls[1];
    stuck_passes(14, 1, true);
    CHECK(stuck_calls[0] + stuck_calls[1] == calls + 3 && !masked[14]);
    stuck_poll();                                                         /* the poll armed by that trip finds no disabled line */
    CHECK(irq_chain_snapshot(14, &s) && s.polls == polls + 1 && chain_poll_timer.state != KTIMER_ARMED &&
          chain_poll_timer.state != KTIMER_DUE);
    /* A fourth trip, judged in the worker: the window's last pass exceeds
     * the interrupt budget after member a and is finished by the line's
     * continuation, which judges it. The judgement is one IF=0 section there
     * too (Linux: note_interrupt under desc->lock): an interrupt at the
     * first instant IF is on again finds the line disabled with its counts
     * restarted and its poll armed, never a state in between. */
    stuck_passes(14, IRQ_CHAIN_WINDOW - 1, false);
    CHECK(irq_chain_snapshot(14, &s) && s.irq_count == IRQ_CHAIN_WINDOW - 1 && s.irqs_unhandled == IRQ_CHAIN_WINDOW - 1 && !s.disabled);
    c0 = stuck_calls[0]; c1 = stuck_calls[1];
    g_tsc_per_ms = 1;
    stuck_passes(14, 1, false);
    g_tsc_per_ms = 1ull << 40;
    CHECK(irq_chain_snapshot(14, &s) && s.deferred && !s.disabled && masked[14] && s.irqs_unhandled == IRQ_CHAIN_WINDOW - 1);
    CHECK(stuck_calls[0] == c0 + 1 && stuck_calls[1] == c1);
    trip_seen = 0;
    on_restore = trip_observer;
    drain_work();
    on_restore = 0;
    CHECK(trip_seen && stuck_calls[1] == c1 + 1);
    CHECK(irq_chain_snapshot(14, &s) && s.disabled && s.disables == 4 && masked[14] && !s.deferred && s.participants == 3 &&
          quarantine_reports == reports_trip + 6 && strstr(last_log, "owner=stuck-c unclaimed=100000 window=100000 mode=poll"));
    CHECK(chain_poll_timer.state == KTIMER_ARMED && chain_poll_timer.deadline == g_ticks + IRQ_CHAIN_POLL_MS);
    CHECK(!irq_chain_remove(14, stuck_member, "stuck-c") && masked[14]);
    release_active(c);
    /* Removing the members of a disabled line: the poll ends, the line
     * stays masked until a member is added again. */
    CHECK(!irq_chain_remove(14, stuck_member, "stuck-a"));
    CHECK(!irq_chain_remove(14, stuck_member, "stuck-b") && masked[14] && !handlers[14]);
    release_active(a); release_active(b);
    stuck_poll();
    CHECK(irq_chain_snapshot(14, &s) && s.polls == polls + 1 && s.disabled && !s.participants);
    CHECK(chain_poll_timer.state != KTIMER_ARMED && chain_poll_timer.state != KTIMER_DUE);
    a = irq_claim(14, "stuck-a");
    CHECK(!irq_chain_add(14, stuck_member, "stuck-a") && !masked[14]);
    CHECK(irq_chain_snapshot(14, &s) && !s.disabled && s.participants == 1);
    stuck_passes(14, 3, true);
    CHECK(!irq_chain_remove(14, stuck_member, "stuck-a"));
    release_active(a);
    /* A quarantine after a reported trip is reported as a quarantine. The
     * line trips once more and its records are written (mode=poll); a new
     * member enables it again. Then a pass finds member a's claim corrupt
     * (the line's final quarantine) while member b's record names a
     * generation its claim does not have: the registry cannot quarantine b,
     * b stays attached, and the record written for it is the quarantine's
     * (mode=masked, the detector's counts of that instant), not the trip's. */
    a = irq_claim(14, "stuck-a");
    b = irq_claim(14, "stuck-b");
    CHECK(!irq_chain_add(14, stuck_member, "stuck-a") && !irq_chain_add(14, stuck_member, "stuck-b") && !masked[14]);
    stuck_passes(14, IRQ_CHAIN_WINDOW, false);
    drain_work();
    CHECK(irq_chain_snapshot(14, &s) && s.disabled && s.disables == 5 && !s.quarantines &&
          strstr(last_log, "[irq] quarantined irq=14 owner=stuck-b unclaimed=100000 window=100000 mode=poll"));
    c = irq_claim(14, "stuck-c");
    CHECK(!irq_chain_add(14, stuck_member, "stuck-c") && !masked[14]);
    stuck_poll();                                                         /* that trip's poll: no disabled line */
    CHECK(chain_poll_timer.state != KTIMER_ARMED && chain_poll_timer.state != KTIMER_DUE);
    stuck_passes(14, 2, false);
    res[a].shareable = false;
    chains[14].members[1].generation++;
    reports_trip = quarantine_reports;
    detached = detached_reports;
    fake_irq(14);
    drain_work();
    res[a].shareable = true;
    chains[14].members[1].generation--;
    CHECK(irq_chain_snapshot(14, &s) && s.quarantined && s.quarantines == 1 && masked[14] && s.participants == 1 && !s.deferred);
    CHECK(registry_get((unsigned)a)->state == RS_QUARANTINED && registry_get((unsigned)c)->state == RS_QUARANTINED &&
          registry_get((unsigned)b)->state == RS_ACTIVE);
    CHECK(detached_reports == detached + 2 && quarantine_reports == reports_trip + 3);
    CHECK(strstr(last_log, "[irq] quarantined irq=14 owner=stuck-b unclaimed=2 window=2 mode=masked"));
    CHECK(!irq_chain_remove(14, stuck_member, "stuck-b") && masked[14]);
    release_active(b);
    struct kwork_stats w;
    kwork_snapshot(&w);
    CHECK(!w.pending && !w.latch_pending);
    puts("fx-irqchain round 2 stuck line: Linux note_interrupt PASS (unhandled count restarted after a gap over 100 ms, kept at exactly 100 ms; "
         "window of 100,000 counted from the first unhandled interrupt; 99,900 unhandled keep the line, 99,901 disable it; "
         "members and leases kept, one mode=poll record per member; latched dispatch runs nothing; every member polled with IF=0 "
         "each 100 ms, a claiming poll counted, polls not judged; over-budget poll finished by the worker; "
         "irq_chain_add re-enables; second trip; a member added before a trip's report: the record is still the trip's (mode=poll); "
         "a trip judged in the worker's continuation is one IF=0 section; "
         "poll ends with the last member; a quarantine after a reported trip is reported as mode=masked)");
}

/* The deferred judgement of note_interrupt (SPURIOUS_DEFERRED): a pass that
 * only woke a thread or published an asynchronous delivery is judged at the
 * next interrupt, by whether a thread recognised something since. */
static int judged_claim;
static gen_t judged_generation;
static bool judged_source(unsigned irq, const char *owner)
{
    (void)owner;
    CHECK(irq_chain_pending(irq, judged_claim, judged_generation, 7));
    return false;
}
static unsigned held_calls;
static bool held_member(unsigned irq, const char *owner)
{
    held_calls++;
    CHECK(irq_chain_thread_hold(irq, owner, 77));
    return false;
}
static void test_stuck_line_threads(void)
{
    current(0);
    struct irq_chain_stats s;
    judged_claim = irq_claim(15, "judged");
    judged_generation = registry_get((unsigned)judged_claim)->generation;
    CHECK(!irq_chain_add(15, judged_source, "judged"));
    g_ticks = 9000;
    /* Threads that recognise their device: never counted, however long. */
    for (unsigned i = 0; i < 2 * IRQ_CHAIN_WINDOW; i++) {
        fake_irq(15);
        CHECK(irq_chain_resolve_pending(15, judged_claim, judged_generation, 7, true));
    }
    CHECK(irq_chain_snapshot(15, &s) && !s.irqs_unhandled && !s.irq_count && !s.disabled && !masked[15]);
    CHECK(s.pending_passes == 2 * IRQ_CHAIN_WINDOW && !s.unclaimed);
    /* Threads that never do: the first such pass is only noted, each later
     * one is unhandled; the line is disabled at the 100,000th counted. */
    CHECK(!irq_chain_remove(15, judged_source, "judged") && !irq_chain_add(15, judged_source, "judged"));   /* a fresh window */
    fake_irq(15);                                         /* judged handled: the last recognition */
    CHECK(irq_chain_resolve_pending(15, judged_claim, judged_generation, 7, false));
    CHECK(irq_chain_snapshot(15, &s) && !s.irqs_unhandled && !s.irq_count);
    for (unsigned i = 0; i < IRQ_CHAIN_WINDOW - 1; i++) {
        fake_irq(15);
        CHECK(irq_chain_resolve_pending(15, judged_claim, judged_generation, 7, false));
    }
    CHECK(irq_chain_snapshot(15, &s) && s.irqs_unhandled == IRQ_CHAIN_WINDOW - 1 && !s.disabled && !masked[15]);
    fake_irq(15);
    CHECK(irq_chain_snapshot(15, &s) && s.disabled && masked[15] && s.participants == 1 &&
          chains[15].tripped == IRQ_CHAIN_WINDOW && registry_get((unsigned)judged_claim)->state == RS_ACTIVE);
    CHECK(irq_chain_resolve_pending(15, judged_claim, judged_generation, 7, false));
    drain_work();
    CHECK(strstr(last_log, "[irq] quarantined irq=15 owner=judged unclaimed=100000 window=100000 mode=poll"));
    /* The poll keeps asking the member; its delivery still completes. */
    stuck_poll();
    CHECK(irq_chain_snapshot(15, &s) && s.polls == 1 && masked[15]);
    CHECK(irq_chain_resolve_pending(15, judged_claim, judged_generation, 7, true) && masked[15]);
    CHECK(!irq_chain_remove(15, judged_source, "judged"));
    release_active(judged_claim);
    stuck_poll();
    CHECK(chain_poll_timer.state != KTIMER_ARMED && chain_poll_timer.state != KTIMER_DUE);
    /* A threaded member (Linux IRQF_ONESHOT) on a disabled line: its hold,
     * taken in a poll pass, ends without unmasking the line (Linux
     * irq_finalize_oneshot: !irqd_irq_disabled). */
    int held = irq_claim(15, "held");
    CHECK(!irq_chain_add(15, held_member, "held") && !masked[15]);       /* a new member: the line is enabled again */
    unsigned unmask_before = unmasks;
    for (unsigned i = 0; i < IRQ_CHAIN_WINDOW + 1; i++) {
        fake_irq(15);
        CHECK(masked[15] && irq_chain_thread_complete(15, "held", 77, false));
    }
    CHECK(irq_chain_snapshot(15, &s) && s.disabled && s.disables == 2 && masked[15]);
    CHECK(unmasks == unmask_before + IRQ_CHAIN_WINDOW);                   /* every hold before the trip re-armed; the last did not */
    drain_work();
    unsigned held_before = held_calls;
    stuck_poll();
    CHECK(held_calls == held_before + 1 && chains[15].members[0].thread_token == 77 && masked[15]);
    CHECK(irq_chain_thread_complete(15, "held", 77, true) && masked[15] && unmasks == unmask_before + IRQ_CHAIN_WINDOW);
    CHECK(irq_chain_snapshot(15, &s) && s.disabled && s.polls == 2);
    CHECK(!irq_chain_remove(15, held_member, "held"));
    release_active(held);
    stuck_poll();
    CHECK(chain_poll_timer.state != KTIMER_ARMED && chain_poll_timer.state != KTIMER_DUE);
    struct kwork_stats w;
    kwork_snapshot(&w);
    CHECK(!w.pending && !w.latch_pending);
    puts("fx-irqchain round 2 stuck line: deferred judgement PASS (200,000 thread-only passes with recognising threads never counted; "
         "with threads that recognise nothing the first is noted and the line disabled at the 100,000th counted; delivery completes under poll; "
         "a thread hold taken in a poll ends without unmasking the disabled line)");
}

static void test_stackprot(void)
{
    uintptr_t saved = __stack_chk_guard;
    CHECK(saved && seeded);
    g_ticks += 99;
    stackprot_init();
    CHECK(saved == __stack_chk_guard);
    strcpy(g_current->name, "guard-test");
    expect_panic = true;
    if (!setjmp(panic_env)) { __stack_chk_fail(); }
    expect_panic = false;
    CHECK(strstr(last_log, "task=guard-test"));
    printf("stack protector guard: PASS (nonzero, initialized once, task-name panic)\n");
}
static bool probe_working;
static void probe_worker(void)
{
    if (probe_working || !(flags & 0x200)) return;   /* kwork_run_one's own yield */
    probe_working = true;
    struct task *old = g_current;
    uint8_t state = (uint8_t)old->state;
    current(3);
    kwork_run_one();
    g_current = old;
    g_current->state = state;
    probe_working = false;
}
static void test_registry_probe(void)
{
    struct registry_stats before, after;
    registry_snapshot(&before);
    g_cpu_tsc = true;
    g_tsc_per_ms = 1ull << 40;
    unsigned unmasked_before = unmasks;
    /* fx-irqchain: the probe's second deferred pass goes through
     * core/work.c's latch with the production ring full and waits for the
     * device worker; this test is that worker while the probe sleeps. */
    struct kwork_stats work_before, work_after;
    kwork_snapshot(&work_before);
    CHECK(!work_before.pending && !work_before.latch_pending);
    on_yield = probe_worker;
    CHECK(!probe_registry());
    on_yield = 0;
    registry_snapshot(&after);
    CHECK(after.live == before.live + 1 && after.claims - before.claims == 102 &&
          after.releases - before.releases == 101 && after.quarantines - before.quarantines == 1);
    CHECK(unmasks == unmasked_before && probe_records >= 10 && !fixture_pic.writes);
    kwork_snapshot(&work_after);
    /* One production latch (the shadow line's continuation), 64 ring
     * entries, nothing refused, nothing left. */
    CHECK(work_after.latched == work_before.latched + 1 && work_after.latch_completed == work_before.latch_completed + 1);
    CHECK(work_after.queued == work_before.queued + KWORK_CAPACITY && work_after.lost == work_before.lost);
    CHECK(!work_after.pending && !work_after.latch_pending);
    /* Line 11 of the production registry was quarantined by test_irq_chain,
     * so the probe reserves 10 and its second shadow line is 11. */
    CHECK(!strcmp(probe_deferred[0], "case=deferred_irq irq=11 latch=model budget_us=200 callbacks_c=1 callbacks_d=1 "
                                     "held=1 resumed=1 quarantined=0 ok=1"));
    CHECK(!strcmp(probe_deferred[1], "case=deferred_irq_ring_full irq=11 latch=production ring=64 capacity=64 entries=64 "
                                     "entries_first=0 entries_run=64 worker=1 held=1 resumed=1 quarantined=0 ok=1"));
    /* Round 2: the stuck line with Linux's numbers on the shadow chain. */
    CHECK(!strcmp(probe_stuck[0], "case=stuck_irq owner=fixture-b window=100000 threshold=99900 restarts=3 passes=100000 "
                                  "unclaimed=100000 counted=99998 disabled=1 quarantined=0 masked=1 eois=100000 ok=1"));
    CHECK(!strcmp(probe_stuck[1], "case=stuck_irq_poll owner=fixture-b gap_ms=100 poll_ms=100 lease_active=1 reported=1 polls=3 "
                                  "claimed=1 callbacks_if0=3 callbacks_b=100004 rearmed=3 reenabled=1 ok=1"));
    if (failures) printf("probe records:\n  %s\n  %s\n  %s\n  %s\n", probe_deferred[0], probe_deferred[1], probe_stuck[0], probe_stuck[1]);
    /* The latch model: the trip's report, three polls, the deferred pass. */
    CHECK(fixture_pic.latched == 1 + 3 + 1 && fixture_pic.latch_turns == fixture_pic.latched && !fixture_latch_head);
    CHECK(fixture_pic.poll_logs == 1 && !fixture_pic.masked_logs && fixture_pic.poll_arms == 4);
    printf("registry probe: PASS (100 cycles, zero rejected writes, quarantine, production shadow IRQ/PIC; "
           "stuck line disabled by Linux's numbers, polled and re-enabled; "
           "deferred pass on the latch model and through the production latch with the ring full)\n");
}

static void test_generation_exhaustion(void)
{
    CHECK(!gen_matches(0, 0));
    CHECK(!registry_valid(-1, 1) && !registry_valid(1000, 1));
    int aperture = registry_claim(RES_MMIO, 0xc0000000, 0xc8000000, "last-aperture", false);
    CHECK(aperture >= 0);
    gen_t ag = registry_get(aperture)->generation;
    CHECK(!registry_activate(aperture, ag));
    /* Last test: force the allocator's terminal state without billions of calls. */
    last_gen = UINT32_MAX - 1;
    CHECK(gen_alloc() == UINT32_MAX && gen_alloc() == 0 && gen_alloc() == 0);
    struct registry_stats before, after;
    registry_snapshot(&before);
    CHECK(registry_claim(RES_PORT, 0x600, 0x610, "exhausted", false) == -ENOSPC);
    registry_snapshot(&after);
    CHECK(before.live == after.live && before.claims == after.claims);
    struct registry_mmio_view view, unchanged;
    memset(&view, 0x5a, sizeof(view)); unchanged = view;
    uint32_t version = registry_generation();
    CHECK(registry_mmio_view_open(aperture, ag, 0xc0000000, 0xc0001000, &view) == -ENOSPC);
    CHECK(!memcmp(&view, &unchanged, sizeof(view)) && registry_generation() == version);
    CHECK(!registry_quiesce(aperture, ag, idle_ok));
    version = registry_generation();
    gen_t next = 0x12345678;
    CHECK(registry_replace_mmio(aperture, ag, 0xc0000000, 0xc0100000, "fbdev", &next) == -ENOSPC);
    CHECK(next == 0x12345678 && registry_generation() == version);
    CHECK(registry_get(aperture)->generation == ag && registry_get(aperture)->state == RS_QUIESCING);
    CHECK(!registry_release(aperture, ag));
}

static bool takeover_idle(int h, gen_t g)
{
    CHECK(flags & 0x200);
    CHECK(registry_get(h)->state==RS_QUARANTINED);
    CHECK(registry_release(h,g)==-EINVAL);
    return true;
}
static bool takeover_busy(int h, gen_t g) { (void)h; (void)g; return false; }
static bool takeover_cancelled(int h, gen_t g)
{ CHECK(!registry_quarantine(h,g)); return true; }
static void release_active_or_claimed(int h)
{
    gen_t g = registry_get((unsigned)h)->generation;
    CHECK(registry_activate(h, g) == 0);
    release_active(h);
}
/* fx-1 on the production registry: LPT1 at 3BCh (the T23's BDA value) holds
 * 3BCh-3BEh; the display claims the Windows pair 3B0h-3BBh + 3C0h-3DFh. */
static void test_vga_ports_with_lpt(void)
{
    static const uint16_t lpt_bases[] = {0x3BC, 0x378, 0x278};
    for (unsigned i = 0; i < 3; i++) {
        registry_init();
        int lpt = registry_claim(RES_PORT, lpt_bases[i], lpt_bases[i] + 3u, "lpt1", false);
        CHECK(lpt >= 0);
        gen_t lg = registry_get((unsigned)lpt)->generation;
        CHECK(registry_activate(lpt, lg) == 0);
        /* The pre-fx-1 single span collides only where LPT1 really lives. */
        int span = registry_claim(RES_PORT, 0x3B0, 0x3E0, "savage-vga", false);
        CHECK((span < 0) == (lpt_bases[i] == 0x3BC));
        if (span >= 0) release_active_or_claimed(span);
        int color = registry_claim(RES_PORT, CIUKI_VGA_COLOR_FIRST, CIUKI_VGA_COLOR_END, "savage-vga", false);
        int mono = registry_claim(RES_PORT, CIUKI_VGA_MONO_FIRST, CIUKI_VGA_MONO_END, "i810", false);
        CHECK(color >= 0 && mono >= 0);
        /* Genuine overlaps with either side are still refused and change nothing. */
        struct registry_stats before, after; registry_snapshot(&before);
        CHECK(registry_claim(RES_PORT, 0x3C8, 0x3CC, "intruder", false) == -EINVAL);
        CHECK(registry_claim(RES_PORT, 0x3B4, 0x3B6, "intruder", false) == -EINVAL);
        CHECK(registry_claim(RES_PORT, lpt_bases[i] + 2u, lpt_bases[i] + 4u, "intruder", false) == -EINVAL);
        registry_snapshot(&after);
        CHECK(after.live == before.live && after.claims == before.claims);
        if (color >= 0) { gen_t g = registry_get((unsigned)color)->generation; CHECK(registry_activate(color, g) == 0); release_active(color); }
        if (mono >= 0) { gen_t g = registry_get((unsigned)mono)->generation; CHECK(registry_activate(mono, g) == 0); release_active(mono); }
        release_active(lpt);
    }
    puts("VGA ports with LPT: PASS (3BCh/378h/278h x Windows VGA ranges; old single span refused only at 3BCh; true overlaps refused)");
}
static void test_takeover(void)
{
    for (unsigned kind=0;kind<2;kind++) {
        enum res_type type=kind ? RES_MMIO : RES_PORT;
        uint32_t start=kind ? 0xF0000000 : 0x3B0, end=kind ? 0xF0080000 : 0x3E0;
        int h=registry_claim(type,start,end,"savage-vga",false); CHECK(h>=0);
        gen_t g=registry_get(h)->generation;
        CHECK(!registry_activate(h,g) && !registry_quarantine(h,g));
        CHECK(registry_claim(type,start,end,"supersavage-mode",false)==-EINVAL);
        CHECK(registry_offer_takeover(h,g+1,"supersavage-mode",takeover_idle)==-EINVAL);
        flags=0; CHECK(registry_offer_takeover(h,g,"supersavage-mode",takeover_idle)==-EINVAL); flags=0x200;
        CHECK(registry_offer_takeover(h,g,"supersavage-mode",takeover_busy)==-EFAULT);
        CHECK(registry_claim(type,start,end,"supersavage-mode",false)==-EINVAL);
        CHECK(registry_offer_takeover(h,g,"supersavage-mode",takeover_cancelled)==-EINVAL);
        CHECK(registry_claim(type,start,end,"supersavage-mode",false)==-EINVAL);
        CHECK(!registry_offer_takeover(h,g,"supersavage-mode",takeover_idle));
        struct registry_stats before,after; registry_snapshot(&before);
        CHECK(registry_claim(type,start,end,"intruder",false)==-EINVAL);
        CHECK(registry_claim(type,start+1,end,"supersavage-mode",false)==-EINVAL);
        CHECK(registry_claim(type,start,end+1,"supersavage-mode",false)==-EINVAL);
        CHECK(registry_claim(type,start,end,"supersavage-mode",false)==h);
        gen_t next=registry_get(h)->generation;
        CHECK(next!=g && registry_valid(h,next) && !registry_valid(h,g));
        CHECK(registry_quarantine(h,g)==-EINVAL && registry_release(h,g)==-EINVAL);
        registry_snapshot(&after);
        CHECK(after.live==before.live && after.claims==before.claims+1 && after.releases==before.releases+1);
        CHECK(!registry_activate(h,next)); release_active(h);
    }
    puts("PASS f3-43 registry: idle-authorized exact port/MMIO takeover only, unsafe/unoffered/foreign/stale rejected, fresh generation and live counters");
}

static int aperture_claim(const char *owner)
{
    int h = registry_claim(RES_MMIO, 0xd0100000, 0xd0200000, owner, false);
    CHECK(h >= 0);
    return h;
}
static unsigned aperture_proofs;
static bool replace_during_proof(int h, gen_t generation)
{
    gen_t next = 0xfeed;
    CHECK(flags & 0x200);
    CHECK(registry_replace_mmio(h, generation, 0xd0000000, 0xd8000000, "kms", &next) == -EINVAL);
    CHECK(next == 0xfeed);
    aperture_proofs++;
    return true;
}
static bool view_clean(void *ctx)
{
    CHECK(flags & 0x200);
    if (ctx) (*(unsigned *)ctx)++;
    return true;
}
static bool view_dirty(void *ctx)
{
    CHECK(flags & 0x200);
    if (ctx) (*(unsigned *)ctx)++;
    return false;
}
static bool view_reentrant(void *ctx)
{
    struct registry_mmio_view *v = ctx;
    CHECK(flags & 0x200);
    CHECK(!registry_mmio_view_valid(v));
    CHECK(registry_mmio_view_close(v, view_clean, NULL) == -EBUSY);
    CHECK(registry_quiesce(v->parent, v->parent_generation, idle_ok) == -EBUSY);
    CHECK(registry_release(v->parent, v->parent_generation) == -EINVAL);
    CHECK(registry_offer_takeover(v->parent, v->parent_generation, "intruder", takeover_idle) == -EBUSY);
    CHECK(registry_get(v->parent)->state == RS_ACTIVE);
    CHECK(registry_claim(RES_MMIO, v->start, v->end, "intruder", false) == -EINVAL);
    aperture_proofs++;
    return true;
}
static bool view_quarantine_in_proof(void *ctx)
{
    struct registry_mmio_view *v = ctx;
    CHECK(!registry_quarantine(v->parent, v->parent_generation));
    CHECK(!registry_mmio_view_valid(v));
    return true;
}
static bool view_clear_token(void *ctx)
{
    memset(ctx, 0, sizeof(struct registry_mmio_view));
    return true;
}
static void test_mmio_replacement(void)
{
    registry_init();
    unsigned before_writes = writes;
    int h = aperture_claim("fbdev");
    gen_t old = registry_get(h)->generation, next = 0xfeed;
    CHECK(registry_replace_mmio(h, old, 0xd0000000, 0xd8000000, "kms", &next) == -EINVAL); /* CLAIMED */
    CHECK(!registry_activate(h, old));
    CHECK(registry_replace_mmio(h, old, 0xd0000000, 0xd8000000, "kms", &next) == -EINVAL); /* ACTIVE */
    CHECK(!registry_quiesce(h, old, replace_during_proof));
    struct registry_stats before, after;
    registry_snapshot(&before);
    uint32_t version = registry_generation();
    CHECK(registry_replace_mmio(-1, old, 0xd0000000, 0xd8000000, "kms", &next) == -EINVAL);
    CHECK(registry_replace_mmio(h, old + 1, 0xd0000000, 0xd8000000, "kms", &next) == -EINVAL);
    CHECK(registry_replace_mmio(h, old, 0xd0000000, 0xd8000000, NULL, &next) == -EINVAL);
    CHECK(registry_replace_mmio(h, old, 0xd0000000, 0xd8000000, "", &next) == -EINVAL);
    CHECK(registry_replace_mmio(h, old, 0xd0000000, 0xd8000000, "kms", NULL) == -EINVAL);
    CHECK(registry_replace_mmio(h, old, 0xd0000000, 0xd0000000, "kms", &next) == -EINVAL);
    CHECK(registry_replace_mmio(h, old, 0xfffff000, 0x1000, "kms", &next) == -EINVAL);
    flags = 0;
    CHECK(registry_replace_mmio(h, old, 0xd0000000, 0xd8000000, "kms", &next) == -EINVAL);
    CHECK(!flags); flags = 0x200;
    CHECK(next == 0xfeed && registry_generation() == version);
    registry_snapshot(&after);
    CHECK(before.live == after.live && before.claims == after.claims && before.releases == after.releases);

    /* Each kind of retained reservation blocks expansion, including both
     * edge overlaps and an interior cursor/cache allocation. */
    for (enum res_state state = RS_FIRMWARE; state <= RS_DISCOVERED; state++) {
        if (state == RS_RELEASED) continue;
        int other = claim(RES_MMIO, 0xd0300000, 0xd0301000, "cursor", false, state);
        CHECK(other >= 0);
        version = registry_generation();
        CHECK(registry_replace_mmio(h, old, 0xd0000000, 0xd8000000, "kms", &next) == -EBUSY);
        CHECK(registry_replace_mmio(h, old, 0xd0000000, 0xd0300001, "kms", &next) == -EBUSY);
        CHECK(registry_replace_mmio(h, old, 0xd0300fff, 0xd8000000, "kms", &next) == -EBUSY);
        CHECK(registry_generation() == version && next == 0xfeed);
        CHECK(registry_get(h)->generation == old && registry_get(h)->state == RS_QUIESCING);
        /* Test fixture removes only its artificial unrelated reservation. */
        res[other].state = RS_RELEASED; counters.live--;
    }

    /* No spare registry slot is needed, and the successor name is copied. */
    for (unsigned i = 0; i < MAX_RES && registry_count() < MAX_RES; i++) {
        int added = registry_claim(RES_MMIO, 0xa0000000 + i * 0x1000, 0xa0001000 + i * 0x1000,
                                   "unrelated", false);
        CHECK(added >= 0);
        if (added < 0) break;
    }
    /* A previously released interior slot was reused by the fill above. */
    char successor[] = "radeon-kms";
    registry_snapshot(&before);
    CHECK(!registry_replace_mmio(h, old, 0xd0000000, 0xd8000000, successor, &next));
    successor[0] = 'X';
    registry_snapshot(&after);
    const struct resource *r = registry_get(h);
    CHECK(next && next != old && !registry_valid(h, old));
    CHECK(r->generation == next && r->start == 0xd0000000 && r->end == 0xd8000000 && r->state == RS_CLAIMED);
    CHECK(!strcmp(r->owner, "radeon-kms") && !r->shareable);
    CHECK(after.live == before.live && after.claims == before.claims + 1 && after.releases == before.releases + 1);
    CHECK(registry_count() == MAX_RES && registry_release(h, old) == -EINVAL);
    CHECK(registry_claim(RES_MMIO, 0xd0200000, 0xd0300000, "intruder", false) == -EINVAL);
    CHECK(!registry_activate(h, next));
    CHECK(!registry_quiesce(h, next, idle_ok));
    old = next;
    /* Reverse narrowing, then relocation, with a name aliasing the old slot. */
    CHECK(!registry_replace_mmio(h, old, 0xd0100000, 0xd0200000, "fbdev", &next));
    CHECK(next != old && !registry_activate(h, next) && !registry_quiesce(h, next, idle_ok));
    old = next;
    CHECK(!registry_replace_mmio(h, old, 0xe0100000, 0xe0200000, registry_get(h)->owner, &next));
    CHECK(!strcmp(registry_get(h)->owner, "fbdev") && next != old);
    CHECK(!registry_release(h, next)); /* untouched successor rollback */
    CHECK(registry_replace_mmio(h, next, 0xd0000000, 0xd8000000, "kms", &old) == -EINVAL); /* RELEASED */
    CHECK(writes == before_writes);

    registry_init();
    h = aperture_claim("unsafe"); old = registry_get(h)->generation;
    CHECK(!registry_activate(h, old) && !registry_quarantine(h, old));
    CHECK(registry_replace_mmio(h, old, 0xd0000000, 0xd8000000, "kms", &next) == -EINVAL);
    h = registry_claim(RES_PORT, 0x700, 0x710, "not-mmio", false); old = registry_get(h)->generation;
    CHECK(!registry_activate(h, old) && !registry_quiesce(h, old, idle_ok));
    CHECK(registry_replace_mmio(h, old, 0xd0000000, 0xd8000000, "kms", &next) == -EINVAL);
    CHECK(!registry_release(h, old));
    puts("PASS aperture: atomic expand/narrow/relocate at full capacity, conflict/state/proof/stale/overflow/IF rejection, copied owners, fresh generations, no hardware writes");
}

static void test_mmio_views(void)
{
    registry_init();
    int h = aperture_claim("aperture"); gen_t g = registry_get(h)->generation;
    struct registry_mmio_view v, saved, other;
    memset(&v, 0x5a, sizeof(v)); saved = v;
    uint32_t version = registry_generation();
    CHECK(registry_mmio_view_open(h, g, 0xd0100000, 0xd0101000, &v) == -EINVAL); /* CLAIMED */
    CHECK(!memcmp(&v, &saved, sizeof(v)) && registry_generation() == version);
    CHECK(!registry_activate(h, g));
    version = registry_generation();
    CHECK(!registry_mmio_view_valid(NULL));
    CHECK(registry_mmio_view_open(-1, g, 0xd0100000, 0xd0101000, &v) == -EINVAL);
    CHECK(registry_mmio_view_open(h, g + 1, 0xd0100000, 0xd0101000, &v) == -EINVAL);
    CHECK(registry_mmio_view_open(h, g, 0xd0100000, 0xd0100000, &v) == -EINVAL);
    CHECK(registry_mmio_view_open(h, g, 0xfffff000, 0x1000, &v) == -EINVAL);
    CHECK(registry_mmio_view_open(h, g, 0xd00fffff, 0xd0101000, &v) == -EINVAL);
    CHECK(registry_mmio_view_open(h, g, 0xd0100000, 0xd0200001, &v) == -EINVAL);
    CHECK(registry_mmio_view_open(h, g, 0xd0100000, 0xd0101000, NULL) == -EINVAL);
    flags = 0;
    CHECK(registry_mmio_view_open(h, g, 0xd0100000, 0xd0101000, &v) == -EINVAL);
    CHECK(!flags); flags = 0x200;
    CHECK(!memcmp(&v, &saved, sizeof(v)) && registry_generation() == version);
    CHECK(!registry_mmio_view_open(h, g, 0xd0100000, 0xd0101000, &v));
    CHECK(registry_mmio_view_valid(&v)); saved = v;
    CHECK(registry_quiesce(h, g, idle_ok) == -EBUSY && registry_get(h)->state == RS_ACTIVE);
    CHECK(registry_offer_takeover(h, g, "intruder", takeover_idle) == -EBUSY);
    CHECK(registry_get(h)->state == RS_ACTIVE && registry_mmio_view_valid(&v));
    CHECK(registry_release(h, g) == -EINVAL);
    for (unsigned field = 0; field < 6; field++) {
        other = v;
        switch (field) {
        case 0: other.slot = MAX_RES; break;
        case 1: other.generation++; break;
        case 2: other.parent = -1; break;
        case 3: other.parent_generation++; break;
        case 4: other.start--; break;
        default: other.end++; break;
        }
        CHECK(!registry_mmio_view_valid(&other));
        CHECK(registry_mmio_view_close(&other, view_clean, NULL) == -EINVAL);
    }
    CHECK(registry_mmio_view_close(&v, NULL, NULL) == -EINVAL);
    flags = 0; CHECK(registry_mmio_view_close(&v, view_clean, NULL) == -EINVAL); flags = 0x200;
    CHECK(registry_mmio_view_valid(&v));
    CHECK(!registry_mmio_view_close(&v, view_reentrant, &v));
    CHECK(!registry_mmio_view_valid(&v) && registry_mmio_view_close(&v, view_clean, NULL) == -EINVAL);
    CHECK(!registry_mmio_view_open(h, g, 0xd0100000, 0xd0200000, &v));
    CHECK(v.slot == saved.slot && v.generation != saved.generation);
    CHECK(!registry_mmio_view_valid(&saved) && registry_mmio_view_close(&saved, view_clean, NULL) == -EINVAL);
    CHECK(registry_mmio_view_valid(&v));
    saved = v;
    CHECK(!registry_mmio_view_close(&v, view_clear_token, &v));
    CHECK(!registry_mmio_view_valid(&saved));

    /* Every view keeps a pin; overlapping aliases share the same owner. */
    struct registry_mmio_view views[MAX_RES];
    struct registry_stats before, after; registry_snapshot(&before);
    unsigned resources = registry_count(), proofs = 0;
    for (unsigned i = 0; i < MAX_RES; i++)
        CHECK(!registry_mmio_view_open(h, g, 0xd0100000 + i, 0xd0200000, &views[i]));
    memset(&v, 0x5a, sizeof(v)); saved = v; version = registry_generation();
    CHECK(registry_mmio_view_open(h, g, 0xd0100000, 0xd0101000, &v) == -ENOSPC);
    CHECK(!memcmp(&v, &saved, sizeof(v)) && registry_generation() == version);
    for (unsigned i = 0; i < MAX_RES; i++) {
        CHECK(registry_quiesce(h, g, idle_ok) == -EBUSY);
        CHECK(registry_mmio_view_valid(&views[i]));
        CHECK(!registry_mmio_view_close(&views[i], view_clean, &proofs));
    }
    registry_snapshot(&after);
    CHECK(proofs == MAX_RES && before.live == after.live && resources == registry_count());
    CHECK(before.claims == after.claims && before.releases == after.releases);
    CHECK(!registry_quiesce(h, g, idle_ok));
    gen_t next;
    CHECK(!registry_replace_mmio(h, g, 0xd0000000, 0xd8000000, "kms", &next));
    CHECK(!registry_activate(h, next));
    CHECK(registry_mmio_view_open(h, g, 0xd0100000, 0xd0101000, &v) == -EINVAL);
    CHECK(!registry_mmio_view_open(h, next, 0xd0000000, 0xd8000000, &v));
    CHECK(!registry_mmio_view_close(&v, view_clean, NULL));
    CHECK(!registry_quiesce(h, next, idle_ok) && !registry_release(h, next));

    /* Failed revocation retains both pin and quarantine; cleanup never
     * turns an uncertain aperture into another CPU writer. */
    h = aperture_claim("failure"); g = registry_get(h)->generation;
    CHECK(!registry_activate(h, g));
    CHECK(!registry_mmio_view_open(h, g, 0xd0100000, 0xd0101000, &v));
    CHECK(!registry_mmio_view_open(h, g, 0xd0101000, 0xd0102000, &other));
    CHECK(registry_mmio_view_close(&v, view_dirty, &proofs) == -EFAULT);
    CHECK(registry_get(h)->state == RS_QUARANTINED && !registry_valid(h, g));
    CHECK(!registry_mmio_view_valid(&v) && !registry_mmio_view_valid(&other));
    CHECK(registry_offer_takeover(h, g, "intruder", takeover_idle) == -EBUSY);
    CHECK(registry_mmio_view_open(h, g, 0xd0102000, 0xd0103000, &saved) == -EINVAL);
    CHECK(registry_mmio_view_close(&v, view_dirty, NULL) == -EFAULT);
    CHECK(!registry_mmio_view_close(&v, view_clean, NULL));
    CHECK(registry_offer_takeover(h, g, "intruder", takeover_idle) == -EBUSY);
    CHECK(!registry_mmio_view_close(&other, view_quarantine_in_proof, &other));
    CHECK(registry_get(h)->state == RS_QUARANTINED);
    CHECK(registry_release(h, g) == -EINVAL && registry_activate(h, g) == -EINVAL);
    CHECK(registry_claim(RES_MMIO, 0xd0100000, 0xd0200000, "intruder", false) == -EINVAL);
    CHECK(registry_replace_mmio(h, g, 0xd0000000, 0xd8000000, "kms", &next) == -EINVAL);
    CHECK(!registry_offer_takeover(h, g, "explicit-stopped-owner", takeover_idle));
    CHECK(aperture_proofs == 2);
    puts("PASS aperture aliases: containment, edited/stale tokens, 64 views, pinned/reentrant drain, quarantine/failure/retry, parent generations and immutable callback snapshot");
}

static bool thread_member(unsigned irq, const char *owner)
{
    CHECK(irq == 12 && !flags && eoi_pending);
    uint32_t token = !strcmp(owner, "thread-a") ? 41u : 42u;
    CHECK(irq_chain_thread_hold(irq, owner, token));
    return false; /* recognition is deferred, not a spurious pass */
}
static void test_threaded_line(void)
{
    int a = registry_claim(RES_IRQ,12,13,"thread-a",true);
    int b = registry_claim(RES_IRQ,12,13,"thread-b",true);
    CHECK(a >= 0 && b >= 0);
    CHECK(!registry_activate(a,registry_get(a)->generation) && !registry_activate(b,registry_get(b)->generation));
    CHECK(!irq_chain_add(12,thread_member,"thread-a") && !irq_chain_add(12,thread_member,"thread-b"));
    CHECK(!irq_chain_thread_hold(12,"thread-a",1)); /* outside callback */
    unsigned before = unmasks;
    fake_irq(12);
    CHECK(masked[12] && !chains[12].stats.deferred && chains[12].stats.pending_passes);
    CHECK(!irq_chain_thread_complete(12,"thread-a",99,true) && masked[12]);
    CHECK(irq_chain_thread_complete(12,"thread-a",41,true) && masked[12]);
    CHECK(irq_chain_thread_complete(12,"thread-b",42,true) && !masked[12] && unmasks==before+1);
    CHECK(!irq_chain_thread_complete(12,"thread-b",42,true));
    fake_irq(12);
    CHECK(masked[12]);
    CHECK(!irq_chain_remove(12,thread_member,"thread-a") && masked[12]);
    release_active(a);
    CHECK(irq_chain_thread_complete(12,"thread-b",42,false) && !masked[12]);
    CHECK(!irq_chain_thread_complete(12,"thread-a",41,true)); /* removed lifetime */
    CHECK(!irq_chain_remove(12,thread_member,"thread-b")); release_active(b);
    puts("shared threaded level IRQ: hold before EOI, two peers, last completion rearms once, stale tokens and removal PASS");
}

static void test_mmio_join(void)
{
    registry_init();
    int h=registry_claim(RES_MMIO,0xd0000000,0xd0800000,"join",false),pieces[3],joined=-99;
    CHECK(h>=0);gen_t g=registry_get((unsigned)h)->generation,gens[3],fresh=99;
    CHECK(!registry_activate(h,g) && !registry_quiesce(h,g,idle_ok));
    CHECK(!registry_mmio_partition(h,g,0xd0200000,0xd0400000,pieces));
    for(unsigned i=0;i<3;i++){gens[i]=registry_get((unsigned)pieces[i])->generation;CHECK(!registry_activate(pieces[i],gens[i]));}
    CHECK(registry_mmio_join(pieces,gens,&joined,&fresh)==-EINVAL && joined==-99 && fresh==99);
    for(unsigned i=0;i<3;i++)CHECK(!registry_quiesce(pieces[i],gens[i],idle_ok));
    gens[1]++;CHECK(registry_mmio_join(pieces,gens,&joined,&fresh)==-EINVAL);gens[1]--;
    int reversed[3]={pieces[1],pieces[0],pieces[2]};gen_t reverse_gens[3]={gens[1],gens[0],gens[2]};
    CHECK(registry_mmio_join(reversed,reverse_gens,&joined,&fresh)==-EINVAL);
    CHECK(registry_claim(RES_MMIO,0xd0000000,0xd0800000,"intruder",false)==-EINVAL);
    CHECK(!registry_mmio_join(pieces,gens,&joined,&fresh) && fresh!=gens[0]);
    const struct resource *r=registry_get((unsigned)joined);
    CHECK(r && r->start==0xd0000000 && r->end==0xd0800000 && r->state==RS_CLAIMED);
    for(unsigned i=0;i<3;i++)CHECK(!registry_valid(pieces[i],gens[i]));
    CHECK(!registry_activate(joined,fresh));release_active(joined);
    puts("PASS fx-modeseam MMIO join: idle proofs, ordered contiguous ownership, stale generations, no release gap, fresh union claim");
}
int main(void)
{
    memset(masked, true, sizeof(masked));
    for (unsigned i = 0; i < ARRAY_SIZE(tasks); i++)
        tasks[i] = (struct task){ .id = i + 1, .generation = 1, .state = T_RUNNING };
    current(0);
    test_boot_reservations();
    test_registry();
    test_mmio_partition();
    test_mmio_join();
    test_stackprot();
    test_deadlines();
    test_sync();
    test_lock_order_records();
    test_lock_order_policy();
    test_work_latch_before_init();
    test_work();
    test_work_latch();
    test_timer_queue();
    test_timer_ring_full();
    test_coalesced_work();
    test_irq_notification();
    test_audio_irq_wake();
    test_irq_chain();
    test_threaded_line();
    test_three_shared_devices();
    test_four_shared_devices();
    test_async_irq();
    test_claimed_fatal_quarantine();
    test_chain_smi_budget();
    test_stuck_line();
    test_stuck_line_threads();
    test_registry_probe();
    test_fs_wait_lock();
    test_fs_lock_recursive();
    test_work_report_bound();
    test_takeover();
    test_vga_ports_with_lpt();
    test_release_rollback();
    test_mmio_replacement();
    test_mmio_views();
    test_generation_exhaustion();
    printf("kernel services: %s (%u failures)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
