/* SPDX-License-Identifier: MIT
 * fx-legacydrm: the kernel platform of the shared DRI1 interrupt and vblank
 * core (dri1_irq.h). What it replaces in Linux v6.1.100:
 *  - request_irq(irq, handler, IRQF_SHARED) / free_irq (drm_irq.c 69-160):
 *    a routed, shareable registry IRQ claim of the display owner and one
 *    member of the shared PCI IRQ chain (registry.h irq_chain_add/remove),
 *    the platform's level-routing proof (pci_irq_routed: PIRQ route plus
 *    ELCR) first, as every other CiukiOS PCI interrupt user;
 *  - wait queues (wait_event_interruptible_timeout, wake_up): one static
 *    kwait per queue (sync.h; kwait_wake_irq from the IRQ callback);
 *  - spin_lock_irqsave: irq_save/irq_restore (UP kernel).
 * Static slots: the chain callback has no context argument, and kwait
 * queues woken from an interrupt must be static storage (sync.h). */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/cpu.h>
#include <ciuki/registry.h>
#include <ciuki/sync.h>
#include <ciuki/timing.h>
#include <ciuki/kmod.h>   /* scanner prototypes (fx-kmod KM10.7) precede their definitions */
#include "dri1_irq.h"
#include "dri1_irq_kernel.h"

#define DRI1_KERNEL_QUEUES (DRI1_CRTCS + DRI1_QUEUES)

struct dri1_slot {
    struct dri1_device *dev;   /* published while the chain member is attached */
    char owner[32];            /* the display owner's registry name: a copy (KM10.7.1 rule 1) */
    int claim;
    gen_t generation;
    unsigned irq;
    bool claimed, attached, queues_ready;
    /* fx-legacydrm round 3: the claim was quarantined (the chain detached
     * the member of a stuck line): the line is masked for the boot and the
     * registry refuses its release and any new claim of it, so the slot
     * answers -EIO and the module keeps its no-IRQ path. */
    bool quarantined;
    struct kwait queues[DRI1_KERNEL_QUEUES];
};
static struct dri1_slot slots[DRI1_SLOTS];

static bool slot_irq(unsigned slot)
{
    struct dri1_device *d = __atomic_load_n(&slots[slot].dev, __ATOMIC_ACQUIRE);
    return d ? dri1_irq_dispatch(d) : false;
}
static bool slot0_irq(unsigned irq, const char *owner) { (void)irq; (void)owner; return slot_irq(0); }
static bool slot1_irq(unsigned irq, const char *owner) { (void)irq; (void)owner; return slot_irq(1); }
static const irq_chain_handler_t handlers[DRI1_SLOTS] = {slot0_irq, slot1_irq};
_Static_assert(DRI1_SLOTS == 2, "one chain callback per slot");

int dri1_kernel_claim(unsigned slot, const struct pci_func *f, const char *owner)
{
    if (slot >= DRI1_SLOTS || !f || !owner || !*owner || !(read_eflags() & 0x200)) return -EINVAL;
    struct dri1_slot *s = &slots[slot];
    if (s->quarantined) return -EIO;
    if (s->claimed || s->attached) return -EBUSY;
    /* Only a firmware-proven level route: a guessed line is never claimed. */
    if (!f->irq_pin || !pci_irq_routed(f)) return -ENODEV;
    int h = registry_claim(RES_IRQ, f->irq_line, f->irq_line + 1u, owner, true);
    if (h < 0) return h;
    gen_t g = registry_get((unsigned)h)->generation;
    int e = registry_activate(h, g);
    if (e) { (void)registry_release(h, g); return e; }
    if (!s->queues_ready) {
        for (unsigned i = 0; i < DRI1_KERNEL_QUEUES; i++) kwait_init(&s->queues[i]);
        s->queues_ready = true;
    }
    ksync_copy_text(s->owner, sizeof(s->owner), owner);
    s->claim = h;
    s->generation = g;
    s->irq = f->irq_line;
    s->claimed = true;
    return (int)f->irq_line;
}

/* The claim's quiesce proof: the chain member is gone (free_irq ran). */
static bool detached_proof(int handle, gen_t generation)
{
    for (unsigned i = 0; i < DRI1_SLOTS; i++)
        if (slots[i].claimed && slots[i].claim == handle && slots[i].generation == generation)
            return !slots[i].attached;
    return false;
}

int dri1_kernel_release(unsigned slot)
{
    if (slot >= DRI1_SLOTS || !(read_eflags() & 0x200)) return -EINVAL;
    struct dri1_slot *s = &slots[slot];
    if (!s->claimed) return 0;
    if (s->attached) {
        /* A free_irq refused during dri1_irq_uninstall: the member no
         * longer enters the module (dri1_irq.h); retry the removal here.
         * Still installed, or still refused: -EBUSY, claim kept. */
        struct dri1_device *d = __atomic_load_n(&s->dev, __ATOMIC_ACQUIRE);
        if (!d || dri1_irq_detach(d) || s->attached) return -EBUSY;
        __atomic_store_n(&s->dev, NULL, __ATOMIC_RELEASE);
    }
    if (s->quarantined) return -EIO;
    /* A claim the registry quarantined (registry.c chain_quarantine on a
     * stuck line, which also detached the member) can never be quiesced
     * nor released: record it once instead of retrying at every close. */
    const struct resource *r = registry_get((unsigned)s->claim);
    if (r && r->generation == s->generation && r->state == RS_QUARANTINED) {
        s->quarantined = true;
        return -EIO;
    }
    int e = registry_quiesce(s->claim, s->generation, detached_proof);
    if (!e) e = registry_release(s->claim, s->generation);
    if (e) return e;                  /* a quarantined claim stays recorded */
    s->claimed = false;
    s->claim = -1;
    s->irq = 0;
    return 0;
}

static int k_attach(void *ctx, unsigned slot, unsigned irq)
{
    (void)ctx;
    if (slot >= DRI1_SLOTS) return -EINVAL;
    struct dri1_slot *s = &slots[slot];
    if (!s->claimed || s->attached || irq != s->irq || !s->dev) return -EINVAL;
    s->attached = true;
    int e = irq_chain_add(irq, handlers[slot], s->owner);
    if (e) s->attached = false;
    return e;
}

static int k_detach(void *ctx, unsigned slot, unsigned irq)
{
    (void)ctx;
    if (slot >= DRI1_SLOTS) return -EINVAL;
    struct dri1_slot *s = &slots[slot];
    if (!s->attached || irq != s->irq) return -EINVAL;
    /* The module masked its own sources (irq_uninstall) before this. A
     * removal refused (a callback in flight) keeps the member: retry.
     * -ENOENT (registry.h, fx-legacydrm round 3, lead decision 7): not a
     * member any more, because the chain itself detached it (quarantined
     * line or claim); its callback can no longer run, so the member is gone
     * and the refused-removal state ends instead of pinning the slot. */
    int e = irq_chain_remove(irq, handlers[slot], s->owner);
    if (e == -ENOENT) e = 0;
    if (!e) s->attached = false;
    return e;
}

static uint64_t k_now(void *ctx)
{
    (void)ctx;
    if (g_cpu_tsc && g_tsc_per_ms) {
        uint64_t c = read_tsc_unserialized();
        return c / g_tsc_per_ms * 1000u + c % g_tsc_per_ms * 1000u / g_tsc_per_ms;
    }
    return g_ticks * 1000u;
}

static uint32_t k_lock(void *ctx) { (void)ctx; return irq_save(); }
static void k_unlock(void *ctx, uint32_t f) { (void)ctx; irq_restore(f); }

struct wake_test { const volatile uint32_t *word; uint32_t seen; };
static bool woken(void *arg)
{
    const struct wake_test *w = arg;
    return *w->word != w->seen;
}

static int k_wait(void *ctx, unsigned slot, unsigned queue, const volatile uint32_t *word, uint32_t seen,
                  uint32_t timeout_ms)
{
    (void)ctx;
    if (slot >= DRI1_SLOTS || queue >= DRI1_KERNEL_QUEUES || !slots[slot].queues_ready || !word) return -EINVAL;
    struct wake_test w = {word, seen};
    (void)kwait_wait_until(&slots[slot].queues[queue], woken, &w, deadline_after_ms(timeout_ms ? timeout_ms : 1u));
    return 0;   /* no signals in the kernel's waits: never -EINTR */
}

static void k_wake(void *ctx, unsigned slot, unsigned queue)
{
    (void)ctx;
    if (slot >= DRI1_SLOTS || queue >= DRI1_KERNEL_QUEUES || !slots[slot].queues_ready) return;
    if (read_eflags() & 0x200) kwait_wake_all(&slots[slot].queues[queue]);
    else kwait_wake_irq(&slots[slot].queues[queue], false);
}

const struct dri1_platform dri1_kernel_platform = {NULL, k_attach, k_detach, k_now, k_lock, k_unlock, k_wait, k_wake};

/* The device a slot dispatches to: published before the module's
 * dri1_irq_install attaches the member, cleared after its uninstall. */
int dri1_kernel_bind(unsigned slot, struct dri1_device *dev)
{
    if (slot >= DRI1_SLOTS || (dev && (dev->slot != slot || dev->platform != &dri1_kernel_platform))) return -EINVAL;
    struct dri1_slot *s = &slots[slot];
    if (s->attached) return -EBUSY;
    __atomic_store_n(&s->dev, dev, __ATOMIC_RELEASE);
    return 0;
}

/* fx-kmod KM10.7: slots whose published device (the module's dri1_device)
 * lies in [lo, hi). The owner name is a copy; handlers and the platform are
 * built in. Only the address is compared, the device is never read. */
unsigned dri1_references(uint32_t lo, uint32_t hi)
{
    unsigned n = 0;
    for (unsigned i = 0; i < DRI1_SLOTS; i++)
        n += ksync_addr_in((uintptr_t)__atomic_load_n(&slots[i].dev, __ATOMIC_ACQUIRE), lo, hi);
    return n;
}
