#include "../boot_buffers_fixture.h"
/* fx-irqstall: the 9372c8d2f device-work stall, reproduced on the production
 * shared-IRQ chain. registry.c (chain_irq/chain_service/chain_resume),
 * work.c and irq_budget.c are compiled here with fake PIC and scheduler
 * boundaries, as in kernel_sync_test.c; the members of the level-triggered
 * line 11 are the production native AC'97 acknowledgement (native.c ack ->
 * snd_intel8x0_interrupt, audioroute_irqchain_device.c) and an idle network
 * peer, in the order of the failing qemu-t23 boot (ac97, then net-601). A
 * line is taken again as soon as it is unmasked while its source is asserted.
 * Failing image: after the silent-DMA proof's stop every period interrupt
 * left SR's BCIS set, so the line re-entered for ever: hard passes under the
 * budget, or, when a pass crossed the 100 us budget, an endless
 * mask -> device-work chain_resume -> unmask -> re-entry cycle.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kheap_limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/task.h>
#include <ciuki/sync.h>
#include <ciuki/work.h>
#include <ciuki/registry.h>
#include <ciuki/init.h>
#include "audioroute_irqchain.h"
#define SEL_KCODE 0x08

static unsigned failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

#define CIUKI_CPU_H
static uint32_t flags = 0x200;
static void (*on_restore)(void);
static unsigned writes, masks, unmasks, eois;
static bool masked[16];
static bool eoi_pending;
static irq_handler_t handlers[16];
static char last_log[256];
static unsigned budget_reports, detached_reports;
static struct task tasks[4];
static void (*on_schedule)(void);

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
static void cpu_outw(uint16_t port, uint16_t v) { (void)port; (void)v; writes++; }
void *(kzalloc)(size_t n) { if (n > KHEAP_MAX_REQUEST) return 0; return calloc(1, n); }
void *(kmalloc)(size_t n) { return n > KHEAP_MAX_REQUEST ? 0 : malloc(n); }
void kfree(void *p) { free(p); }

void klog(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(last_log, sizeof(last_log), fmt, ap);
    va_end(ap);
    if (strstr(last_log, "[irq] budget exceeded")) budget_reports++;
    if (strstr(last_log, "[irq] member_detached ")) detached_reports++;
}
__attribute__((noreturn)) void panic(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(last_log, sizeof(last_log), fmt, ap);
    va_end(ap);
    fprintf(stderr, "unexpected panic: %s\n", last_log);
    exit(2);
}
void task_start(struct task *t) { CHECK(t->state == T_BLOCKED); t->state = T_READY; }
void schedule(void)
{
    CHECK((flags & 0x200) && (g_current->state == T_BLOCKED || g_current->state == T_READY));
    uint32_t saved = irq_save();
    if (g_current->state == T_READY) { }
    else if (on_schedule) on_schedule();
    else { g_ticks = g_current->wake_tick; g_current->state = T_READY; }
    g_current->state = T_RUNNING;
    irq_restore(saved);
}
void task_yield(void) { CHECK(flags & 0x200); }
struct task *task_create_kernel(const char *name, void (*fn)(void *), void *arg, enum task_prio prio)
{
    (void)fn; (void)arg;
    CHECK(strcmp(name, "device-work") == 0 && prio == P_DEVICE);
    tasks[3] = (struct task){ .id = 4, .generation = 1, .state = T_BLOCKED, .prio = prio };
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
#include "../../../src/kernel/fs/fs_port.h"
#include "../scheduler_stubs.h"
#include "../../../src/kernel/core/sync.c"
static bool irq_clock_model;
static uint64_t irq_test_cycles;
static uint64_t read_tsc_serialized(void)
{
    if (!irq_clock_model) return ktime_cycles();
    return irq_test_cycles;
}
#include "../../../src/kernel/core/irq_budget.c"
#include "../../../src/kernel/core/work.c"
#include "../../../src/kernel/lib/stackprot.c"
#include "../../../src/kernel/core/registry.c"
int kvsnprintf(char *buf, size_t size, const char *fmt, va_list ap) { return vsnprintf(buf, size, fmt, ap); }

/* Model TSC: 1 cycle = 1 us (g_tsc_per_ms = 1000). */
static unsigned pio_cost_us, net_cost_us, net_calls, ac97_calls;
static bool sleep_irqs;
static unsigned sleep_passes;
void irqchain_pio(void) { if (irq_clock_model) irq_test_cycles += pio_cost_us; }

static void current(unsigned n) { g_current = &tasks[n]; g_current->state = T_RUNNING; flags = 0x200; }
static void drain_work(void)
{
    struct task *old = g_current;
    current(3);
    unsigned bound = 0;
    while (kwork_run_one()) CHECK(++bound < 10000);
    g_current = old;
    flags = 0x200;
}
static void fake_irq(unsigned irq)
{
    CHECK(handlers[irq] && !masked[irq]);
    struct trap_frame tf = { .vector = 0x20 + irq };
    flags = 0;
    eoi_pending = true;
    handlers[irq](&tf);
    CHECK(masked[irq] == (chains[irq].stats.deferred || chains[irq].stats.quarantined));
    eois++;
    eoi_pending = false;
    flags = 0x200;
}
/* Level INTx: re-entered whenever unmasked while asserted. A deferred pass is
 * finished by the device-work continuation, which unmasks once. */
static unsigned deliver(unsigned bound, unsigned *continuations)
{
    unsigned passes = 0;
    while (irqchain_device_level() && !masked[11] && passes < bound) {
        fake_irq(11);
        passes++;
        if (chains[11].stats.deferred) {
            (*continuations)++;
            drain_work();
        }
    }
    return passes;
}
void irqchain_thread_sleep(void)
{
    unsigned continuations = 0;
    if (sleep_irqs) sleep_passes += deliver(64, &continuations);
}
static bool idle_proof(int h, gen_t g) { (void)h; (void)g; return true; }
void irqchain_release_claim(int handle, uint32_t generation)
{
    CHECK(!registry_quiesce(handle, generation, idle_proof));
    CHECK(!registry_release(handle, generation));
}
static bool ac97_member(unsigned irq, const char *owner)
{
    CHECK(irq == 11 && !strcmp(owner, "ac97") && !(flags & 0x200) == eoi_pending);
    ac97_calls++;
    return irqchain_device_ack();
}
static bool net_member(unsigned irq, const char *owner)
{
    CHECK(irq == 11 && !strcmp(owner, "net-601"));
    net_calls++;
    if (irq_clock_model) irq_test_cycles += net_cost_us;
    return false; /* idle e1000: its own source is never asserted here */
}

/* One scenario: proof, restart, `periods` period interrupts, then a stop
 * with one completion pending, all on a fresh device and chain. */
static void scenario(const char *name, unsigned pio_us, unsigned net_us, bool deferred)
{
    current(0);
    pio_cost_us = 0; net_cost_us = 0; irq_clock_model = false;
    irqchain_device_setup();
    CHECK(!irq_chain_add(11, ac97_member, "ac97")); /* backend_controller_attach */
    int net = registry_claim(RES_IRQ, 11, 12, "net-601", true);
    CHECK(net >= 0);
    gen_t net_generation = registry_get((unsigned)net)->generation;
    CHECK(!registry_activate(net, net_generation) && !irq_chain_add(11, net_member, "net-601"));
    CHECK(!masked[11]);
    irqchain_device_prove();
    irq_clock_model = true; pio_cost_us = pio_us; net_cost_us = net_us;
    struct irq_chain_stats before, after;
    CHECK(irq_chain_snapshot(11, &before));
    unsigned budget_before = budget_reports, storms = 0, stale = 0, extra_passes = 0, extra_continuations = 0;
    irqchain_device_start();
    unsigned lvi = irqchain_device_lvi();
    for (unsigned period = 0; period < 40; period++) {
        irq_test_cycles += 5333; /* one 256-frame period at 48 kHz */
        irqchain_device_complete();
        CHECK(irqchain_device_level());
        unsigned continuations = 0, passes = deliver(64, &continuations);
        if (passes != 1 || irqchain_device_level()) storms++;
        if (continuations != (deferred ? 1u : 0u)) extra_continuations += continuations;
        if (passes > 1) extra_passes += passes - 1;
        if (irqchain_device_lvi() != (lvi + period + 1) % 32) stale++;
        if (!irqchain_device_running() || masked[11] || chains[11].stats.quarantined) break;
    }
    CHECK(irq_chain_snapshot(11, &after));
    if (storms || stale || extra_continuations)
        printf("%s: %u periods kept INTx asserted (%u extra passes, %u extra device-work continuations), %u without LVI refill, line %s\n",
               name, storms, extra_passes, extra_continuations, stale,
               after.quarantined ? "quarantined" : masked[11] ? "masked" : "open");
    CHECK(!storms && !stale && !extra_continuations);
    CHECK(!after.quarantined && !masked[11] && after.participants == 2);
    CHECK(after.handled - before.handled == 40 && after.unclaimed == before.unclaimed);
    CHECK(budget_reports - budget_before == (deferred ? 40u : 0u));
    CHECK(!detached_reports);
    /* A completion that lands as the stop begins: the line is taken while
     * the stop proof sleeps, and must clear in that one pass. */
    irq_test_cycles += 5333;
    irqchain_device_complete();
    CHECK(irqchain_device_level());
    sleep_passes = 0; sleep_irqs = true;
    CHECK(!irqchain_device_halt());
    sleep_irqs = false;
    if (sleep_passes != 1) printf("%s: %u passes on the asserted line during the stop proof\n", name, sleep_passes);
    CHECK(sleep_passes == 1 && !irqchain_device_level() && !(irqchain_device_sr() & 0x1c));
    irq_clock_model = false;
    CHECK(!irq_chain_remove(11, ac97_member, "ac97") && !irq_chain_remove(11, net_member, "net-601"));
    irqchain_release_claim(net, net_generation);
    irqchain_device_release();
    printf("%s: 40 period IRQs, one pass each, %s, LVI refilled, stop-proof IRQ acknowledged PASS\n",
           name, deferred ? "one device-work continuation each" : "no deferral");
}

int main(void)
{
    memset(masked, true, sizeof(masked));
    for (unsigned i = 0; i < ARRAY_SIZE(tasks); i++)
        tasks[i] = (struct task){ .id = i + 1, .generation = 1, .state = T_RUNNING };
    current(0);
    g_cpu_tsc = true; g_tsc_per_ms = 1000;
    registry_init();
    /* 14 port accesses per period IRQ (ack 7, cursor 7). Under the budget, a
     * level line that is never cleared is a hard-IRQ storm. */
    scenario("fx-irqstall shared IRQ 11, hard pass", 4, 10, false);
    /* ac97 84 us + net 45 us: each pass crosses CRIT_BUDGET_US in the peer and
     * is finished by device-work, as the KVM log's owner=net-601 reports. No
     * member alone exceeds the budget, so no strike detaches either. The
     * failing image's latched pass (ack 3 + cursor 7 accesses, 60 us + 45 us)
     * crosses it too: mask, device-work chain_resume, unmask, re-entry. */
    scenario("fx-irqstall shared IRQ 11, deferred pass", 6, 45, true);
    /* Every pass ran both members; the only extra unmasks are line 11's and
     * its cascade line 2's first unmask when the chain was created. */
    CHECK(ac97_calls == net_calls && eois == ac97_calls && unmasks == masks + 2 && !masked[11]);
    printf("fx-irqstall shared IRQ chain: %s (%u failures, %u device checks; %u passes, %u member calls, %u deferral masks, %u PIC writes)\n",
           failures ? "FAIL" : "PASS", failures, irqchain_device_checks(), eois, ac97_calls + net_calls, masks, writes);
    return failures ? 1 : 0;
}
