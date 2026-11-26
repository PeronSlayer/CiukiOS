/* SPDX-License-Identifier: MIT
 * fx-legacydrm: the kernel platform of the shared DRI1 interrupt core
 * (src/kernel/drivers/video/drm/dri1_irq_kernel.c) with models of the
 * registry (shareable RES_IRQ claim, activate, quiesce proof, release), the
 * shared PCI IRQ chain (add, remove, refused removal), kwait queues and the
 * firmware routing proof: what replaces Linux request_irq(IRQF_SHARED) /
 * free_irq for the DRI1 modules, including the retry of a refused free_irq. */
#include <assert.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#define CIUKI_CPU_H   /* no inline assembly on the host: the CPU services below */
static uint32_t eflags = 0x200;
static int irq_depth;
static inline uint32_t read_eflags(void) { return eflags; }
static inline uint32_t irq_save(void) { irq_depth++; return 0x200; }
static inline void irq_restore(uint32_t f) { assert(f == 0x200 && irq_depth > 0); irq_depth--; }
static inline uint64_t read_tsc_unserialized(void) { return 123456789ull; }
#include "../../src/kernel/drivers/video/drm/dri1_irq_kernel.c"

bool g_cpu_tsc = true;
uint64_t g_tsc_per_ms = 1000;
volatile uint64_t g_ticks;

/* ---- registry model ------------------------------------------------------ */
static struct resource res[4];
static unsigned nres;
static bool routed = true;
static int claim_error, quiesce_calls, quiesce_refused, releases;
bool pci_irq_routed(const struct pci_func *f) { (void)f; return routed; }
int registry_claim(enum res_type type, uint32_t start, uint32_t end, const char *owner, bool share)
{
    assert(type == RES_IRQ && end == start + 1 && share && owner);
    if (claim_error) return claim_error;
    assert(nres < 4);
    res[nres] = (struct resource){RES_IRQ, start, end, owner, 40u + nres, RS_CLAIMED, true};
    return (int)nres++;
}
const struct resource *registry_get(unsigned i) { return i < nres ? &res[i] : NULL; }
int registry_activate(int h, gen_t g) { assert(res[h].generation == g); res[h].state = RS_ACTIVE; return 0; }
int registry_quiesce(int h, gen_t g, registry_idle_proof_fn proof)
{
    quiesce_calls++;
    assert(res[h].generation == g && res[h].state == RS_ACTIVE);
    if (!proof(h, g)) { quiesce_refused++; res[h].state = RS_QUARANTINED; return -EBUSY; }
    res[h].state = RS_QUIESCING;
    return 0;
}
int registry_release(int h, uint32_t g)
{
    assert(res[h].generation == g);
    if (res[h].state != RS_QUIESCING && res[h].state != RS_CLAIMED) return -EBUSY;
    res[h].state = RS_RELEASED;
    releases++;
    return 0;
}

/* ---- IRQ chain model ----------------------------------------------------- */
static irq_chain_handler_t member;
static unsigned member_irq;
static const char *member_owner;
static int add_error, remove_error;
int irq_chain_add(unsigned irq, irq_chain_handler_t h, const char *owner)
{
    if (add_error) return add_error;
    assert(!member && h && owner);
    member = h; member_irq = irq; member_owner = owner;
    return 0;
}
int irq_chain_remove(unsigned irq, irq_chain_handler_t h, const char *owner)
{
    if (remove_error) return remove_error;   /* a deferred pass in progress */
    /* registry.h (fx-legacydrm round 3): not a member is -ENOENT. */
    if (member != h || irq != member_irq || strcmp(owner, member_owner)) return -ENOENT;
    member = NULL;
    return 0;
}
static bool line(void) { return member ? member(member_irq, member_owner) : false; }

/* ---- kwait model --------------------------------------------------------- */
static int inits, waits, wake_all, wake_irq;
void kwait_init(struct kwait *q) { memset(q, 0, sizeof(*q)); inits++; }
bool kwait_wait_until(struct kwait *q, kwait_cond_fn cond, void *arg, uint64_t deadline)
{
    (void)q; assert(deadline == 7);
    waits++;
    return cond(arg);
}
void kwait_wake_all(struct kwait *q) { (void)q; wake_all++; }
void kwait_wake_irq(struct kwait *q, bool io) { (void)q; assert(!io); wake_irq++; }
uint64_t deadline_after_ms(uint32_t ms) { assert(ms >= 1); return 7; }

/* ---- a module on the core ------------------------------------------------ */
static int handled, masked, preinstalled;
static uint32_t status;
static void m_pre(void *c) { (void)c; preinstalled++; }
static void m_uninst(void *c) { (void)c; masked = 1; }
static bool m_handler(void *c) { (void)c; if (!status) return false; status = 0; handled++; return true; }
static int m_enable(void *c, unsigned p) { (void)c; (void)p; return 0; }
static void m_disable(void *c, unsigned p) { (void)c; (void)p; }

int main(void)
{
    static struct dri1_device dev;
    struct pci_func pci = {.irq_line = 11, .irq_pin = 1};
    struct dri1_driver drv = {.ctx = &dev, .name = "t", .irq_preinstall = m_pre, .irq_uninstall = m_uninst,
                              .irq_handler = m_handler, .enable_vblank = m_enable, .disable_vblank = m_disable};

    /* Thread context only; no proven route, no pin: -ENODEV, nothing claimed. */
    eflags = 0;
    assert(dri1_kernel_claim(DRI1_DISPLAY_SLOT, &pci, "radeon-dri1") == -EINVAL);
    eflags = 0x200;
    assert(dri1_kernel_claim(DRI1_SLOTS, &pci, "radeon-dri1") == -EINVAL);
    routed = false;
    assert(dri1_kernel_claim(DRI1_DISPLAY_SLOT, &pci, "radeon-dri1") == -ENODEV && !nres);
    routed = true;
    pci.irq_pin = 0;
    assert(dri1_kernel_claim(DRI1_DISPLAY_SLOT, &pci, "radeon-dri1") == -ENODEV && !nres);
    pci.irq_pin = 1;
    claim_error = -EBUSY;   /* an exclusive owner of the line */
    assert(dri1_kernel_claim(DRI1_DISPLAY_SLOT, &pci, "radeon-dri1") == -EBUSY && !slots[0].claimed);
    claim_error = 0;

    /* The routed shareable claim, activated; the queues initialised once. */
    assert(dri1_kernel_claim(DRI1_DISPLAY_SLOT, &pci, "radeon-dri1") == 11);
    assert(res[0].state == RS_ACTIVE && inits == DRI1_KERNEL_QUEUES && slots[0].claimed);
    assert(dri1_kernel_claim(DRI1_DISPLAY_SLOT, &pci, "radeon-dri1") == -EBUSY);
    /* Install: attach needs the bound device; the chain member names it. */
    assert(!dri1_init(&dev, &drv, &dri1_kernel_platform, DRI1_DISPLAY_SLOT, 1));
    assert(dri1_irq_install(&dev, 11) == -EINVAL && !member);   /* not bound yet */
    assert(dri1_kernel_bind(1, &dev) == -EINVAL);                /* the device is slot 0's */
    assert(!dri1_kernel_bind(DRI1_DISPLAY_SLOT, &dev));
    assert(dri1_irq_install(&dev, 12) == -EINVAL && !member);   /* not the claimed line */
    assert(!dri1_irq_install(&dev, 11) && member && member_irq == 11 && !strcmp(member_owner, "radeon-dri1"));
    assert(slots[0].attached && dri1_kernel_bind(DRI1_DISPLAY_SLOT, NULL) == -EBUSY);
    assert(dri1_kernel_release(DRI1_DISPLAY_SLOT) == -EBUSY && quiesce_calls == 0);   /* still installed */
    /* The chain callback: the module's handler through the slot. */
    assert(!line() && !handled);
    status = 1;
    assert(line() && handled == 1);
    /* Wakes: IRQ context uses the IRQ-safe wake, thread context wakes all;
     * a sleeper whose word already moved returns at once. */
    eflags = 0;
    dri1_kernel_platform.wake(NULL, 0, 0);
    eflags = 0x200;
    dri1_kernel_platform.wake(NULL, 0, 1);
    assert(wake_irq == 1 && wake_all == 1);
    uint32_t word = 5;
    assert(dri1_kernel_platform.wait(NULL, 0, 0, &word, 4, 0) == 0 && waits == 1);
    assert(dri1_kernel_platform.wait(NULL, 0, DRI1_KERNEL_QUEUES, &word, 4, 10) == -EINVAL);

    /* free_irq refused (a deferred pass in progress): the member stays,
     * gated; the release retries the removal and then quiesces with the
     * proof that the member is gone. */
    remove_error = -EINVAL;
    assert(dri1_irq_uninstall(&dev) == -EBUSY && masked && member && slots[0].attached);
    status = 1;
    assert(!line() && handled == 1);   /* the module is no longer entered */
    assert(dri1_kernel_release(DRI1_DISPLAY_SLOT) == -EBUSY && slots[0].claimed && !quiesce_calls);
    remove_error = 0;
    assert(!dri1_kernel_release(DRI1_DISPLAY_SLOT) && !member && !slots[0].attached && !slots[0].claimed);
    assert(!slots[0].dev && quiesce_calls == 1 && !quiesce_refused && releases == 1 && res[0].state == RS_RELEASED);
    assert(!dri1_kernel_release(DRI1_DISPLAY_SLOT));   /* nothing claimed */

    /* A second session on a new claim: ordinary uninstall, unbind, release. */
    status = 0; masked = 0;
    /* fx-kmod KM10.7.1 rule 1: the slot keeps a copy of the owner name, so a
     * module buffer poisoned after the call is never read. */
    char module_owner[16] = "radeon-dri1";
    assert(dri1_kernel_claim(DRI1_DISPLAY_SLOT, &pci, module_owner) == 11 && inits == DRI1_KERNEL_QUEUES);
    memset(module_owner, 'X', sizeof(module_owner) - 1);
    assert(!strcmp(slots[0].owner, "radeon-dri1") && slots[0].owner != module_owner);
    assert(!dri1_init(&dev, &drv, &dri1_kernel_platform, DRI1_DISPLAY_SLOT, 1));
    int pre = preinstalled;   /* also the refused installs ran the preinstall, as Linux's request_irq failures */
    assert(pre == 3 && !dri1_kernel_bind(DRI1_DISPLAY_SLOT, &dev) && !dri1_irq_install(&dev, 11) && preinstalled == pre + 1);
    assert(!dri1_irq_uninstall(&dev) && !member && !slots[0].attached);
    assert(!dri1_kernel_bind(DRI1_DISPLAY_SLOT, NULL) && !dri1_kernel_release(DRI1_DISPLAY_SLOT) && releases == 2);
    /* A chain that refuses the member: the install fails, nothing attached. */
    assert(dri1_kernel_claim(DRI1_DISPLAY_SLOT, &pci, "radeon-dri1") == 11);
    assert(!dri1_init(&dev, &drv, &dri1_kernel_platform, DRI1_DISPLAY_SLOT, 1));
    add_error = -EINVAL;
    assert(!dri1_kernel_bind(DRI1_DISPLAY_SLOT, &dev) && dri1_irq_install(&dev, 11) == -EINVAL);
    assert(!member && !slots[0].attached && !dev.irq_enabled && !dev.irq);
    add_error = 0;
    assert(!dri1_kernel_bind(DRI1_DISPLAY_SLOT, NULL) && !dri1_kernel_release(DRI1_DISPLAY_SLOT) && releases == 3);

    /* fx-legacydrm round 3 (lead decision 7): the chain detached the member
     * itself (a stuck line: chain_quarantine quarantines the claim and
     * unpublishes every member). Before, the removal answered -EINVAL like a
     * refusal and the slot stayed attached for the boot; now the removal
     * answers -ENOENT, the member counts as gone, the core's device is
     * unbound, and the quarantined claim is recorded once: -EIO at release
     * and at every later claim, never a registry quiesce of it. */
    status = 0; masked = 0;
    assert(dri1_kernel_claim(DRI1_DISPLAY_SLOT, &pci, "radeon-dri1") == 11);
    assert(!dri1_init(&dev, &drv, &dri1_kernel_platform, DRI1_DISPLAY_SLOT, 1));
    assert(!dri1_kernel_bind(DRI1_DISPLAY_SLOT, &dev) && !dri1_irq_install(&dev, 11) && member);
    member = NULL;                                   /* chain_detach */
    res[slots[0].claim].state = RS_QUARANTINED;      /* chain_quarantine -> registry_quarantine */
    int quiesces = quiesce_calls;
    assert(!dri1_irq_uninstall(&dev) && masked && !dev.irq && !slots[0].attached);
    assert(!dri1_kernel_bind(DRI1_DISPLAY_SLOT, NULL));
    assert(dri1_kernel_release(DRI1_DISPLAY_SLOT) == -EIO && slots[0].quarantined && slots[0].claimed);
    assert(dri1_kernel_release(DRI1_DISPLAY_SLOT) == -EIO && quiesce_calls == quiesces && releases == 3);
    assert(dri1_kernel_claim(DRI1_DISPLAY_SLOT, &pci, "radeon-dri1") == -EIO && nres == 4);
    status = 1;
    assert(!line() && status == 1);                  /* nothing is dispatched any more */
    /* The same recovery when the refusal came first: a deferred pass refused
     * the removal, then the chain detached the member; the release retry
     * sees -ENOENT and ends the refused state (here on slot 1, the spare). */
    static struct dri1_device dev1;
    struct dri1_driver drv1 = drv;
    drv1.ctx = &dev1;
    res[0].state = RS_RELEASED;                      /* model: free one record for the new claim */
    nres = 0;
    assert(dri1_kernel_claim(1, &pci, "radeon-dri1") == 11);
    assert(!dri1_init(&dev1, &drv1, &dri1_kernel_platform, 1, 1));
    assert(!dri1_kernel_bind(1, &dev1) && !dri1_irq_install(&dev1, 11) && member == handlers[1]);
    remove_error = -EINVAL;
    assert(dri1_irq_uninstall(&dev1) == -EBUSY && slots[1].attached);
    assert(dri1_kernel_release(1) == -EBUSY);
    remove_error = 0;
    member = NULL;
    res[slots[1].claim].state = RS_QUARANTINED;
    assert(dri1_kernel_release(1) == -EIO && !slots[1].attached && !slots[1].dev && !dev1.irq);
    /* fx-kmod KM10.7: the scanner counts a slot whose published device lies in
     * the range and ignores every other range. */
    assert(!dri1_kernel_bind(1, &dev1));
    assert(dri1_references((uint32_t)(uintptr_t)&dev1, (uint32_t)(uintptr_t)&dev1 + sizeof(dev1)) == 1);
    assert(dri1_references((uint32_t)(uintptr_t)&dev1 + sizeof(dev1), (uint32_t)(uintptr_t)&dev1 + 2 * sizeof(dev1)) == 0);
    assert(dri1_references(0, 0) == 0);
    assert(!dri1_kernel_bind(1, NULL));
    assert(dri1_references(0, UINT32_MAX) == 0);
    assert(!irq_depth);
    puts("dri1 kernel platform (fx-legacydrm): routed shareable claim, -ENODEV without a proven route, bound chain "
         "member, IRQ/thread wakes, refused free_irq gated then retried at release with the quiesce proof, "
         "chain refusal, member detached by the chain (-ENOENT) recovered and the quarantined claim recorded (-EIO) PASS");
    return 0;
}
