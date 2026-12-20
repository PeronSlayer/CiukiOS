/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 3: interrupts of the shared Linux DRM layer
 * (docs/design/gpu-platform-complete.md section 4.7).
 *
 * kernel/irq/manage.c (v6.1.100) request_threaded_irq/free_irq for the one
 * line of the owner's PCI function, through the platform seam of
 * linuxdrm.h, which has the shape of fx-legacydrm's dri1_platform
 * (src/kernel/drivers/video/drm/dri1_irq.h at 6229ec572): irq_attach is
 * the routed, shareable claim plus the chain member (the kernel: the
 * display owner's DRI1 slot, dri1_kernel_claim/dri1_irq_install), the
 * chain callback calls linuxdrm_irq, irq_detach may refuse while a
 * callback is in flight (retried, as dri1_irq_detach), irq_save/
 * irq_restore are the interrupt masking of spin_lock_irqsave on the
 * uniprocessor kernel, wake ends the thread's current wait step.
 *
 * Polled mode is a full mode (doc 4.7): with no proven route (owner irq 0,
 * no irq_attach, or irq_attach answering -ENODEV) request_irq succeeds and
 * the handler runs at every wait step and linuxdrm_poll, in the same
 * interrupt frame (interrupts masked, interrupt context), so fences and
 * vblank counters advance exactly as from the interrupt. Linux would fail
 * request_irq on line 0; the module sees success because its handler
 * runs (nouveau_vieux's polled pattern, V/nv2d/mesa/port.c).
 *
 * One action per device (one INTx line per function). A threaded
 * handler's thread_fn runs in thread context after IRQ_WAKE_THREAD. The
 * kernel queues a real worker under the DRM reservation and holds the
 * shared level line; a client already waiting under that reservation may
 * drain the same work at its wait step, avoiding a reservation deadlock. */
#include "port.h"
#include <linux/list.h>

struct ldrm_irq_action {
    int used;
    struct linuxdrm_device *device;
    unsigned int irq;
    irq_handler_t handler, thread_fn;
    void *dev_id;
    const char *name;
    unsigned long flags;
    uint32_t mode;               /* LINUXDRM_IRQ_* */
    unsigned int disabled;       /* disable_irq depth */
    int suspended;               /* fx-nvops A6: suspend_device_irqs (linuxdrm_irq_suspend) */
    int freed;                   /* free_irq ran: never dispatched again */
    int thread_pending, thread_result;
    int detach_pending;          /* the platform refused the detach: retry */
    struct work_struct thread_work;
    uint64_t interrupts, handled, polled;
};
static struct ldrm_irq_action action;

/* ---- masking ------------------------------------------------------------------ */
unsigned long ldrm_irq_save(void)
{
    const struct linuxdrm_platform *p = ldrm.platform;
    unsigned long f = p && p->irq_save ? p->irq_save(p->ctx) : 0;
    ldrm.irq_saved++;
    return f;
}

void ldrm_irq_restore(unsigned long flags)
{
    const struct linuxdrm_platform *p = ldrm.platform;
    if (ldrm.irq_saved) ldrm.irq_saved--;
    if (p && p->irq_restore) p->irq_restore(p->ctx, flags);
}

void ldrm_irq_disable(void)
{
    if (ldrm.irq_disable_depth++ == 0) ldrm.irq_disable_flags = ldrm_irq_save();
}

void ldrm_irq_enable(void)
{
    if (!ldrm.irq_disable_depth) { WARN(1, "local_irq_enable without a disable"); return; }
    if (--ldrm.irq_disable_depth == 0) ldrm_irq_restore(ldrm.irq_disable_flags);
}

bool ldrm_irqs_disabled(void) { return ldrm.in_irq || ldrm.irq_saved; }
bool ldrm_in_irq(void) { return ldrm.in_irq != 0; }

/* ---- the interrupt frame --------------------------------------------------------- */
int ldrm_irq_frame(struct linuxdrm_device *dev, int (*fn)(void *), void *arg)
{
    struct ldrm_frame f;
    unsigned long flags = ldrm_irq_save();
    int saved_deferred = ldrm.running_deferred, saved_irq_work = ldrm.running_irq_work;
    int was_irq = ldrm.in_irq;
    ldrm.in_irq = 1;
    int ret = ldrm_enter(&f, dev);
    if (ret) { ldrm.in_irq = was_irq; ldrm_irq_restore(flags); return ret; }
    f.irq = 1;
    f.saved_running_deferred = saved_deferred;
    f.saved_running_irq_work = saved_irq_work;
    /* No user memory in interrupt context: the thread's window is saved in
     * the frame and comes back at its leave. */
    ldrm_set_window(NULL, 0, NULL, 0);
    if (__builtin_setjmp(f.jmp)) {
        ret = ldrm_unwound(&f);
        ldrm.in_irq = was_irq;
        ldrm_irq_restore(flags);
        return ret;
    }
    ret = fn(arg);
    ldrm_leave(&f);
    ldrm.in_irq = was_irq;
    ldrm_irq_restore(flags);
    return ret;
}

static void thread_work_fn(struct work_struct *w)
{
    struct ldrm_irq_action *a = container_of(w, struct ldrm_irq_action, thread_work);
    if (!a->thread_pending) return;
    a->thread_result = 0;
    if (a->used && !a->freed && !a->disabled && !a->suspended && a->device && !a->device->quarantined &&
        !a->device->owner_lost && a->thread_fn)
    {
        struct ldrm_callback cb;ldrm_callback_begin(&cb,a->dev_id,(uintptr_t)a->thread_fn);
        a->thread_result = a->thread_fn((int)a->irq, a->dev_id) != IRQ_NONE;
        ldrm_callback_end(&cb);
    }
    a->thread_pending = 0;
    const struct linuxdrm_platform *p = ldrm.platform;
    if (a->mode == LINUXDRM_IRQ_INTERRUPT && p->irq_thread_complete)
        p->irq_thread_complete(p->ctx, a->irq, a->thread_result);
}

static int run_handler(void *arg)
{
    struct ldrm_irq_action *a = arg;
    struct ldrm_callback cb;ldrm_callback_begin(&cb,a->dev_id,(uintptr_t)a->handler);
    irqreturn_t r = a->handler((int)a->irq, a->dev_id);
    ldrm_callback_end(&cb);
    if (r & IRQ_WAKE_THREAD) {
        if (a->thread_fn && !a->thread_pending) {
            a->thread_pending = 1;
            ldrm_queue_work(system_wq, &a->thread_work);
            const struct linuxdrm_platform *p = ldrm.platform;
            if (a->mode == LINUXDRM_IRQ_INTERRUPT && p->irq_thread_queue &&
                p->irq_thread_queue(p->ctx, a->irq)) {
                /* No worker/line hold: never let a level source storm. */
                a->disabled++;
                ldrm_cancel_work(&a->thread_work);
                ldrm_record("[linuxdrm] irq %u: thread wake refused", a->irq);
            }
        }
        else if (!a->thread_fn) WARN(1, "IRQ_WAKE_THREAD without a thread function");
    }
    return r != IRQ_NONE;
}

static bool dispatchable(const struct ldrm_irq_action *a, const struct linuxdrm_device *dev)
{
    return a->used && a->device == dev && !a->freed && !a->disabled && !a->suspended && !dev->quarantined &&
        !dev->owner_lost;
}

int linuxdrm_irq(struct linuxdrm_device *dev)
{
    /* dev is compared, never dereferenced, before it is known bound: the
     * chain member may outlive an unbind whose detach was refused. Round 6:
     * the device being bound is served too (Linux runs the handler as soon
     * as request_irq returns, so a probe may wait for its own interrupt:
     * radeon's ring and IB tests, r100_irq_process for their fences). */
    if (!ldrm.initialised || !dev || (dev != ldrm.bound && dev != ldrm.binding) || ldrm.in_irq) return 0;
    struct ldrm_irq_action *a = &action;
    if (a->mode != LINUXDRM_IRQ_INTERRUPT || !dispatchable(a, dev)) return 0;
    a->interrupts++;
    int r = ldrm_irq_frame(dev, run_handler, a);
    if (r > 0) { a->handled++; return 1; }
    return 0;
}

/* Real kernel worker entry, under the same reservation as client calls.
 * Deferred work may already have drained in a client's fence-wait step;
 * the queued wake then does nothing. This avoids waiting for a worker
 * blocked on the very reservation held by the fence waiter. */
static int run_thread(void *arg)
{
    struct ldrm_irq_action *a = arg;
    ldrm_cancel_work(&a->thread_work);
    thread_work_fn(&a->thread_work);
    return a->thread_result;
}
int linuxdrm_irq_thread(struct linuxdrm_device *dev)
{
    if (!ldrm.initialised || !dev || (dev != ldrm.bound && dev != ldrm.binding) ||
        !action.used || action.device != dev || !action.thread_pending) return 0;
    struct ldrm_frame f;
    int ret = ldrm_enter(&f, dev);
    if (ret) return ret;
    if (__builtin_setjmp(f.jmp)) return ldrm_unwound(&f);
    ret = run_thread(&action);
    ldrm_leave(&f);
    return ret;
}

/* At a wait step: a polled handler runs (unless the thread already masked
 * interrupts: then no interrupt could arrive either), and a refused
 * detach is retried. */
void ldrm_irq_poll(void)
{
    struct ldrm_irq_action *a = &action;
    if (a->detach_pending && !ldrm.in_irq) {
        const struct linuxdrm_platform *p = ldrm.platform;
        if (!p->irq_detach || !p->irq_detach(p->ctx, a->irq)) {
            a->detach_pending = 0;
            if (a->freed) memset(a, 0, sizeof(*a));
        }
    }
    struct linuxdrm_device *dev = a->device;
    if (a->mode != LINUXDRM_IRQ_POLLED || ldrm.in_irq || ldrm.irq_saved || !dev || !dispatchable(a, dev)) return;
    a->polled++;
    if (ldrm_irq_frame(dev, run_handler, a) > 0) a->handled++;
}

/* ---- kernel/irq/manage.c ------------------------------------------------------------- */
static irqreturn_t default_primary_handler(int irq, void *dev_id)
{
    (void)irq; (void)dev_id;
    return IRQ_WAKE_THREAD;     /* irq_default_primary_handler */
}

int ldrm_request_threaded_irq(unsigned int irq, irq_handler_t handler, irq_handler_t thread_fn,
                              unsigned long flags, const char *name, void *dev_id)
{
    const struct linuxdrm_platform *p = ldrm.platform;
    struct linuxdrm_device *dev = ldrm.binding ? ldrm.binding : ldrm.bound;
    struct ldrm_irq_action *a = &action;
    if (irq == IRQ_NOTCONNECTED) return -ENOTCONN;
    /* manage.c: a shared interrupt needs a dev_id; one of the handlers. */
    if ((flags & IRQF_SHARED) && !dev_id) return -EINVAL;
    if (!handler) {
        if (!thread_fn) return -EINVAL;
        handler = default_primary_handler;
    }
    if (!dev) return -ENODEV;
    if (irq != dev->owner.irq) {
        ldrm_record("[linuxdrm] request_irq %u refused: the owner's line is %u", irq, dev->owner.irq);
        return -EINVAL;
    }
    if (a->used || a->detach_pending) return -EBUSY;
    memset(a, 0, sizeof(*a));
    a->device = dev;
    a->irq = irq;
    a->handler = handler;
    a->thread_fn = thread_fn;
    a->dev_id = dev_id;
    a->name = name;
    a->flags = flags;
    INIT_WORK(&a->thread_work, thread_work_fn);
    a->mode = LINUXDRM_IRQ_POLLED;
    /* Published before the attach: a shared line may fire at once. */
    a->used = 1;
    if (irq && p->irq_attach) {
        a->mode = LINUXDRM_IRQ_INTERRUPT;
        int e = p->irq_attach(p->ctx, irq);
        if (e == -ENODEV) a->mode = LINUXDRM_IRQ_POLLED;
        else if (e) { memset(a, 0, sizeof(*a)); return e; }
    }
    ldrm_record("[linuxdrm] irq %u (%s): %s", irq, name ? name : "?",
                a->mode == LINUXDRM_IRQ_INTERRUPT ? "interrupt" : "polled (no proven route)");
    return 0;
}

const void *ldrm_free_irq(unsigned int irq, void *dev_id)
{
    const struct linuxdrm_platform *p = ldrm.platform;
    struct ldrm_irq_action *a = &action;
    if (!a->used || a->freed || a->irq != irq || a->dev_id != dev_id) {
        WARN(1, "Trying to free already-free IRQ %u", irq);   /* manage.c __free_irq */
        return NULL;
    }
    const char *name = a->name;
    /* From here the handler is never entered again (the module may free
     * its state as soon as free_irq returns; Linux's free_irq cannot fail). */
    a->freed = 1;
    ldrm_cancel_work_sync(&a->thread_work);
    ldrm_callback_wait(a->dev_id);
    if (a->thread_pending && a->mode == LINUXDRM_IRQ_INTERRUPT && p->irq_thread_complete)
        p->irq_thread_complete(p->ctx, irq, 0);
    a->thread_pending = 0;
    if (a->mode == LINUXDRM_IRQ_INTERRUPT && p->irq_detach && p->irq_detach(p->ctx, irq)) {
        a->detach_pending = 1;
        ldrm_record("[linuxdrm] irq %u: detach refused, retried at the next poll", irq);
        return name;
    }
    memset(a, 0, sizeof(*a));
    return name;
}

void ldrm_disable_irq(unsigned int irq)
{
    if (action.used && action.irq == irq) action.disabled++;
}

void ldrm_enable_irq(unsigned int irq)
{
    if (!action.used || action.irq != irq) return;
    if (!action.disabled) { WARN(1, "Unbalanced enable for IRQ %u", irq); return; }
    action.disabled--;
}

/* One CPU: a handler can only be running in the interrupt the caller is
 * itself, so nothing is in flight when thread code calls this. */
void ldrm_synchronize_irq(unsigned int irq) { (void)irq; WARN_ON(ldrm.in_irq); }

/* fx-nvops round A6 (linuxdrm.h): kernel/irq/pm.c v6.1.100. Linux's
 * suspend_device_irqs marks every action IRQS_SUSPENDED after the devices'
 * .suspend and synchronize_irq waits for running handlers; on one CPU no
 * handler can be running in thread context, and a queued threaded half is
 * a refusal (-EBUSY, nothing changed) instead of a wait. The caller (a
 * retained-PM owner) runs it before its function leaves D0, where Linux
 * runs it after: a handler reaching a D3hot function's registers is a
 * fault here (nouveau61/port.c), not an all-ones read. resume_device_irqs
 * runs before the devices' .resume, after their noirq phase. */
int linuxdrm_irq_suspend(struct linuxdrm_device *dev)
{
    if (!ldrm.initialised || !dev || dev != ldrm.bound) return -EINVAL;
    struct ldrm_irq_action *a = &action;
    unsigned long flags = ldrm_irq_save();
    int ret = 0;
    if (a->used && a->device == dev && !a->freed) {
        if (a->thread_pending) ret = -EBUSY;
        else a->suspended = 1;
    }
    ldrm_irq_restore(flags);
    return ret;
}
int linuxdrm_irq_resume(struct linuxdrm_device *dev)
{
    if (!ldrm.initialised || !dev || dev != ldrm.bound) return -EINVAL;
    unsigned long flags = ldrm_irq_save();
    if (action.device == dev) action.suspended = 0;
    ldrm_irq_restore(flags);
    return 0;
}
int linuxdrm_irq_suspended(const struct linuxdrm_device *dev)
{ return dev && action.used && action.device == dev && !action.freed && action.suspended; }

/* Unbind: a handler the module left registered is freed with a record; a
 * detach still refused keeps the action (never dispatched) for retry. */
int ldrm_irq_unbind(struct linuxdrm_device *dev)
{
    struct ldrm_irq_action *a = &action;
    if (a->used && a->device == dev && !a->freed) {
        ldrm_record("[linuxdrm] unbind: irq %u still requested by the module, freed", a->irq);
        (void)ldrm_free_irq(a->irq, a->dev_id);
    }
    ldrm_irq_poll();
    if (a->device == dev) a->device = NULL;
    return a->detach_pending ? -EBUSY : 0;
}

int ldrm_irq_busy(void)
{
    if (action.detach_pending) ldrm_irq_poll();
    return action.detach_pending;
}

void ldrm_irq_stats(const struct linuxdrm_device *dev, struct linuxdrm_stats *out)
{
    if (!dev || action.device != dev) { out->irq_mode = LINUXDRM_IRQ_NONE; return; }
    out->interrupts = action.interrupts;
    out->interrupts_handled = action.handled;
    out->interrupts_polled = action.polled;
    out->irq_mode = action.used && !action.freed ? action.mode : LINUXDRM_IRQ_NONE;
}

unsigned linuxdrm_irq_references(uint32_t lo,uint32_t hi)
{
    if(!action.used && !action.detach_pending)return 0;
    unsigned long fl=ldrm_irq_save();
    unsigned n=ldrm_reference(action.device,lo,hi)+ldrm_reference(action.dev_id,lo,hi)+
        ldrm_reference(action.name,lo,hi)+ldrm_reference((const void *)action.handler,lo,hi)+
        ldrm_reference((const void *)action.thread_fn,lo,hi);
    ldrm_irq_restore(fl);return n;
}
