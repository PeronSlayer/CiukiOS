/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 4: the kernel's interrupt hooks of the shared Linux DRM
 * layer (struct linuxdrm_platform irq_attach/irq_detach/irq_save/
 * irq_restore; docs/design/gpu-platform-complete.md 12.5 and 13.4) on
 * fx-legacydrm's shared DRI1 interrupt core (src/kernel/drivers/video/drm/
 * dri1_irq.c and dri1_irq_kernel.c, unchanged), so a whole Linux module and
 * a classic DRI1 module reach the PCI line the same way and never at once:
 *
 *   irq_attach(irq)  dri1_kernel_claim(DRI1_DISPLAY_SLOT, the owner's PCI
 *                    function, its registry name): a firmware-proven,
 *                    shareable level route or -ENODEV (no route; also -EIO,
 *                    a line the registry quarantined) -> -ENODEV, which the
 *                    layer turns into a polled registration (doc 12.5);
 *                    then dri1_init of the slot's device, dri1_kernel_bind,
 *                    dri1_irq_install(line): the chain member's callback is
 *                    dri1_irq_dispatch -> this file's handler ->
 *                    linuxdrm_irq(the bound device);
 *   irq_detach(irq)  dri1_irq_uninstall (the member stops entering the
 *                    layer at once, then free_irq), or dri1_irq_detach when
 *                    an earlier removal was refused (-EBUSY: the layer
 *                    retries at linuxdrm_poll, unbind and the next bind);
 *                    then dri1_kernel_bind(slot, NULL), dri1_kernel_release;
 *   irq_save/restore dri1_kernel_platform.lock/unlock (irq_save/irq_restore
 *                    of the uniprocessor kernel).
 *
 * The slot's dri1_device declares one CRTC because dri1_init requires one;
 * its vblank hooks refuse (-EINVAL): a whole module's vblank is upstream
 * drm_vblank.c inside the layer (doc 12.5), never the DRI1 core's. The
 * module's handler masks its own sources before its free_irq (Linux
 * semantics); the core's irq_uninstall hook is therefore empty.
 *
 * Round 5: listed in the kernel build (scripts/build_kernel.py). Round 6:
 * fx-legacydrm's DRI1 core is in the tree (merged with its round 5) and
 * linked with this unit unconditionally. The kernel platform's interrupt
 * route (kernel.c ldk_irq_attach) is, in this order: the record an owner
 * installed with linuxdrm_kernel_irq_route (these hooks filled by
 * linuxdrm_kernel_irq_hooks on a record of its own), else the default
 * route below (linuxdrm_kernel_irq_default: the active device's owner
 * function found in the PCI registry, the same hooks), else the polled
 * mode. So every whole module's request_irq reaches the line the same way,
 * with no wiring in its owner. */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/registry.h>
#include <ciuki/work.h>
#include <ciuki/task.h>
#include "../render3d.h"
#include "linuxdrm.h"
#include "irq_kernel.h"
#include "../drm/dri1_irq.h"
#include "../drm/dri1_irq_kernel.h"

static struct {
    const struct pci_func *func;
    /* fx-kmod K2 (docs/design/kernel-modules.md KM10.7 rule 1): the owner's
     * registry name is a literal of the display module (struct
     * linuxdrm_owner.name) and this record outlives the module, so the
     * characters are copied when they are stored; `~` marks a truncation.
     * The DRI1 core copies them again for its slot and the IRQ chain. */
    char owner[24];
    struct dri1_device dev;
    uint32_t irq, thread_token, next_token;
    bool thread_pending;
    bool attached, uninstalled;
    uint32_t polled;
    uint32_t defaults, no_function;     /* round 6: default routes made, refused (no matching function) */
    struct linuxdrm_irq_personality personality;
    int personality_error;
    bool servicing;
} lk;

/* fx-irqchain (docs/design/irq-continuations.md): the wake of the module's
 * IRQ thread is a latch of the device work queue (work.h kwork_latch_raise).
 * It was a ring entry carrying the hold's token; a ring holding 64 other
 * entries refused it after the shared line had been held (masked), the layer
 * disabled the action ("thread wake refused", irq.c run_handler) and the
 * line stayed masked for every device on it until the module's free_irq.
 * Linux wakes the thread with a bit that is set now or was already set
 * (kernel/irq/handle.c v6.12 __irq_wake_thread: test_and_set_bit
 * (IRQTF_RUNTHREAD), wake_up_process; no failure path). The level is
 * lk.thread_pending: the callback reads the hold that is pending when it
 * runs. A raise for a later hold while the bit is still set folds into it,
 * and that one turn serves the later hold.
 * fx-irqchain round 2: the latch has a cancel (work.h kwork_latch_cancel,
 * Linux cancel_work), and lk_thread_complete uses it, as it cancelled the
 * ring entry before: a hold ended by free_irq or a detach before its turn
 * takes the turn with it. Latch and callback are this file's (the kernel's)
 * storage and the callback enters the module only under the render3d lock
 * with the device still active, so the unbind needs no wait here; a turn
 * that started and is waiting for that lock finds no pending hold.
 * fx-nvvieux round 10 (merged with fx-irqchain in rounds 11 and 12): a
 * bound IRQ personality (the routed nouveau_irq_handler of a whole v3.3
 * module) is served by the same turn under the DRM lock, and its
 * completion ends the hold from inside the callback (the worker cleared the
 * bit before it, so the cancel there finds nothing raised). Its -EAGAIN
 * keeps the line held: the worker sleeps 1 ms outside the lock and raises
 * the latch again only if the hold is still pending, so a detach or
 * free_irq during that sleep (its cancel found no raised bit) leaves no
 * retry, and one that ends the hold after the re-raise cancels it. */
static void lk_thread_complete(void *, uint32_t, int);
static void lk_thread_worker(void *arg);
static struct kwork_latch lk_thread_latch = KWORK_LATCH(lk_thread_worker, 0);
static int lk_thread_locked(void *arg)
{
    (void)arg;
    if (!lk.attached || !lk.thread_pending) return 0;
    if (lk.personality.service) {
        lk.servicing = true;
        int e = lk.personality.service(lk.personality.ctx);
        lk.servicing = false;
        if (e == -EAGAIN) return e; /* owner transition; keep the held line */
        if (e < 0) {
            lk.personality_error = e; /* Keep the line held/masked until detach. */
            return e;
        }
        lk_thread_complete(NULL, lk.irq, e > 0);
        return e;
    }
    struct linuxdrm_device *d = linuxdrm_active();
    return d ? linuxdrm_irq_thread(d) : 0;
}
static void lk_thread_worker(void *arg)
{
    int e = w32_render3d_locked(lk_thread_locked, arg);
    if (e == -EAGAIN) {
        /* A personality's presenter may be held by a mode transition or a
         * CPU writer. Retry in task context after releasing the DRM lock;
         * no spinning with that lock, and no IRQ rearm before service.
         * The worker cleared the latch's bit before this callback, so the
         * raise below is a new turn (work.h); a detach or free_irq that
         * ended the hold during the sleep leaves nothing to raise for. */
        task_sleep_ms(1);
        if (lk.attached && !lk.uninstalled && lk.thread_pending) kwork_latch_raise(&lk_thread_latch);
        return;
    }
    if (e < 0 && lk.personality.pending && lk.thread_pending) lk.personality_error = e;
}
static int lk_thread_queue(void *ctx, uint32_t irq)
{
    (void)ctx;
    if (!lk.attached || lk.irq != irq || lk.uninstalled) return -ENODEV;
    if (lk.thread_pending) return 0;
    uint32_t token = ++lk.next_token;
    if (!token) token = ++lk.next_token;
    if (!irq_chain_thread_hold(irq, lk.owner, token)) return -EIO;
    lk.thread_pending = true;
    lk.thread_token = token;
    kwork_latch_raise(&lk_thread_latch);   /* never refused: a held line always gets its thread */
    return 0;
}
static void lk_thread_complete(void *ctx, uint32_t irq, int recognized)
{
    (void)ctx;
    if (!lk.thread_pending || irq != lk.irq) return;
    (void)kwork_latch_cancel(&lk_thread_latch);   /* a turn still owed for this hold; none when the thread itself completes */
    (void)irq_chain_thread_complete(irq, lk.owner, lk.thread_token, recognized != 0);
    lk.thread_pending = false;
}

static bool lk_handler(void *ctx)
{
    (void)ctx;
    if (lk.personality.pending) {
        if (lk.personality_error || lk.thread_pending) return false;
        int pending = lk.personality.pending(lk.personality.ctx);
        if (pending < 0) lk.personality_error = pending;
        if (pending > 0) {
            int e = lk_thread_queue(NULL, lk.irq);
            if (e) lk.personality_error = e;
        }
        return pending > 0;
    }
    /* IRQ context: linuxdrm_irq compares the pointer with the device being
     * bound or bound before using it (a member that outlived an unbind is
     * harmless). Round 6: the active device, so a probe that waits for its
     * own interrupt gets it (linuxdrm_active). */
    struct linuxdrm_device *d = linuxdrm_active();
    return d && linuxdrm_irq(d) > 0;
}
static int lk_enable_vblank(void *ctx, unsigned pipe) { (void)ctx; (void)pipe; return -EINVAL; }
static void lk_disable_vblank(void *ctx, unsigned pipe) { (void)ctx; (void)pipe; }

static int lk_attach(void *ctx, uint32_t irq)
{
    (void)ctx;
    if (!lk.func || !lk.owner[0]) return -ENODEV;
    if (lk.attached) return -EBUSY;                 /* a refused removal still holds the slot */
    int line = dri1_kernel_claim(DRI1_DISPLAY_SLOT, lk.func, lk.owner);
    if (line == -ENODEV || line == -EIO) { lk.polled++; return -ENODEV; }
    if (line < 0) return line;                     /* -EBUSY: the slot or the line is another owner's */
    if ((uint32_t)line != irq) {                   /* the owner record names another line */
        (void)dri1_kernel_release(DRI1_DISPLAY_SLOT);
        return -EINVAL;
    }
    const struct dri1_driver driver = {
        .ctx = NULL, .name = lk.owner, .irq_handler = lk_handler,
        .enable_vblank = lk_enable_vblank, .disable_vblank = lk_disable_vblank,
    };
    int e = dri1_init(&lk.dev, &driver, &dri1_kernel_platform, DRI1_DISPLAY_SLOT, 1);
    if (!e) e = dri1_kernel_bind(DRI1_DISPLAY_SLOT, &lk.dev);
    if (!e) {
        lk.irq = (uint32_t)line;
        lk.attached = true;
        lk.uninstalled = false;
        e = dri1_irq_install(&lk.dev, (unsigned)line);
    }
    if (e) {
        lk.attached = false;
        (void)dri1_kernel_bind(DRI1_DISPLAY_SLOT, NULL);
        (void)dri1_kernel_release(DRI1_DISPLAY_SLOT);
        return e;
    }
    lk.irq = (uint32_t)line;
    lk.attached = true;
    lk.uninstalled = false;
    return 0;
}

static int lk_detach(void *ctx, uint32_t irq)
{
    (void)ctx;
    if (!lk.attached || irq != lk.irq) return -EINVAL;
    lk_thread_complete(NULL, irq, 0);
    if (!lk.uninstalled) {
        lk.uninstalled = true;                      /* from here the member no longer enters the layer */
        if (dri1_irq_uninstall(&lk.dev)) return -EBUSY;
    } else if (dri1_irq_detach(&lk.dev)) {
        return -EBUSY;
    }
    (void)dri1_kernel_bind(DRI1_DISPLAY_SLOT, NULL);
    /* -EIO: the registry quarantined the claim (the member's own budget
     * strikes or a corrupt line record; a stuck line is disabled and polled
     * with its claims intact, fx-irqchain round 2); the member is gone
     * either way and the slot records it. */
    (void)dri1_kernel_release(DRI1_DISPLAY_SLOT);
    lk.attached = false;
    lk.uninstalled = false;
    lk.irq = 0;
    return 0;
}

static unsigned long lk_save(void *ctx) { (void)ctx; return dri1_kernel_platform.lock(dri1_kernel_platform.ctx); }
static void lk_restore(void *ctx, unsigned long flags)
{
    (void)ctx;
    dri1_kernel_platform.unlock(dri1_kernel_platform.ctx, (uint32_t)flags);
}

void linuxdrm_kernel_irq_hooks(struct linuxdrm_platform *p, const struct pci_func *func, const char *owner)
{
    if (lk.personality.pending || lk.attached) return;
    lk.func = func;
    size_t n = 0;
    for (; owner && owner[n] && n + 1 < sizeof(lk.owner); n++) lk.owner[n] = owner[n];
    if (owner && owner[n] && n) lk.owner[n - 1] = '~';
    lk.owner[n] = 0;
    p->irq_attach = lk_attach;
    p->irq_detach = lk_detach;
    p->irq_save = lk_save;
    p->irq_restore = lk_restore;
    p->irq_thread_queue = lk_thread_queue;
    p->irq_thread_complete = lk_thread_complete;
}

/* fx-kmod K2 (KM10.7 rule 2): this file's slots that can name a display
 * module, counted when they lie in [lo, hi): the DRI1 device's driver
 * context (the handler and vblank hooks are this file's, the name is the
 * copy above). The device record itself is built in. */
unsigned linuxdrm_kernel_irq_references(uint32_t lo, uint32_t hi)
{
    uint32_t ctx = (uint32_t)(uintptr_t)lk.dev.driver.ctx, name = (uint32_t)(uintptr_t)lk.dev.driver.name;
    uint32_t pc = (uint32_t)(uintptr_t)lk.personality.ctx;
    uint32_t pp = (uint32_t)(uintptr_t)lk.personality.pending;
    uint32_t ps = (uint32_t)(uintptr_t)lk.personality.service;
    return (unsigned)(ctx && ctx >= lo && ctx < hi) + (unsigned)(name && name >= lo && name < hi) +
        (unsigned)(pc && pc >= lo && pc < hi) + (unsigned)(pp && pp >= lo && pp < hi) +
        (unsigned)(ps && ps >= lo && ps < hi);
}
void linuxdrm_kernel_irq_state(struct linuxdrm_kernel_irq_state *s)
{
    s->irq = lk.irq;
    s->attached = lk.attached;
    s->uninstalled = lk.uninstalled;
    s->polled = lk.polled;
    s->defaults = lk.defaults;
    s->no_function = lk.no_function;
}

/* Round 6: the default route. The device the layer binds or has bound
 * (linuxdrm_active) names its PCI function in its owner record (bus, slot,
 * function, vendor, device: struct linuxdrm_owner, filled from the
 * registry's enumeration by every owner); its registry entry is the
 * function the DRI1 core claims the line of (dri1_kernel_claim: the
 * firmware-proven shareable route, or -ENODEV and the polled mode). A line
 * that is not the function's own (the owner record and the registry
 * disagree) or a function the registry does not list: NULL, polled. While
 * the hooks hold a claim (attached), the route keeps the function it has. */
const struct linuxdrm_platform *linuxdrm_kernel_irq_default(uint32_t irq)
{
    static struct linuxdrm_platform route;
    if (lk.personality.pending) return NULL;
    if (lk.attached) return route.irq_attach ? &route : NULL;
    const struct linuxdrm_owner *o = linuxdrm_owner_of(linuxdrm_active());
    if (!o) return NULL;
    const struct pci_func *f = NULL;
    for (unsigned i = 0, n = pci_count(); i < n && !f; i++) {
        const struct pci_func *c = pci_get(i);
        if (c && c->bus == o->bus && c->dev == o->slot && c->fn == o->function && c->vendor == o->vendor &&
            c->device == o->device)
            f = c;
    }
    if (!f || !irq || f->irq_line != irq) { lk.no_function++; return NULL; }
    route = (struct linuxdrm_platform){ .ctx = NULL };
    linuxdrm_kernel_irq_hooks(&route, f, o->name ? o->name : "linuxdrm");
    lk.defaults++;
    return &route;
}

int linuxdrm_kernel_irq_personality_bind(const struct pci_func *p, const char *name,
                                        const struct linuxdrm_irq_personality *personality)
{
    if (!p || !name || !*name || !personality || !personality->pending || !personality->service ||
        !personality->ctx) return -EINVAL;
    if (lk.attached || lk.personality.pending || linuxdrm_active()) return -EBUSY;
    const struct pci_func *f = NULL;
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *c = pci_get(i);
        if (c && c->bus == p->bus && c->dev == p->dev && c->fn == p->fn && c->vendor == p->vendor &&
            c->device == p->device && c->irq_line == p->irq_line) { f = c; break; }
    }
    if (!f) return -ENODEV;
    struct linuxdrm_platform route = {0};
    linuxdrm_kernel_irq_hooks(&route, f, name);
    lk.personality = *personality;
    lk.personality_error = 0;
    int e = lk_attach(NULL, f->irq_line);
    if (e && !lk.attached) memset(&lk.personality, 0, sizeof(lk.personality));
    return e;
}
int linuxdrm_kernel_irq_personality_unbind(void *ctx)
{
    if (!lk.personality.pending) return 0;
    if (ctx != lk.personality.ctx) return -EINVAL;
    if (lk.servicing) return -EBUSY;
    int e = lk.attached ? lk_detach(NULL, lk.irq) : 0;
    if (e) return e;
    memset(&lk.personality, 0, sizeof(lk.personality));
    lk.personality_error = 0;
    lk.func = NULL;
    return 0;
}
int linuxdrm_kernel_irq_personality_status(void *ctx)
{
    return lk.personality.pending && ctx == lk.personality.ctx ? lk.personality_error : -ENODEV;
}
