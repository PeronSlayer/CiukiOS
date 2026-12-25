/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 4: the kernel's interrupt hooks of the shared Linux DRM
 * layer (src/kernel/drivers/video/linuxdrm/irq_kernel.c) on fx-legacydrm's
 * shared DRI1 interrupt core: dri1_irq.c and dri1_irq_kernel.c unchanged
 * (in the tree once integrated; built by tests/host/test_linuxdrm.py from
 * the pinned wt/legacydrm commit until then), with models of the registry,
 * the shared PCI IRQ chain and kwait queues as fx-legacydrm's own
 * dri1_irq_kernel_test.c builds them, and a model of the layer's seam
 * (linuxdrm_active, linuxdrm_owner_of, linuxdrm_irq) and of the PCI
 * registry's functions (pci_count, pci_get; round 6). Cases: no proven route / no pin /
 * quarantined line -> polled (-ENODEV); a busy line; an owner record
 * naming another line; the chain member entering linuxdrm_irq; masking;
 * a refused removal retried (the member stops entering the layer at once);
 * re-attach after release; attach while a removal is still refused.
 * Round 6 (the DRI1 core is in the tree): the default route
 * (linuxdrm_kernel_irq_default) finds the active device's owner function
 * in the registry by bus/slot/function and IDs, refuses a missing function
 * or another line, keeps its function while attached. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define CIUKI_CPU_H   /* no inline assembly on the host: the CPU services below */
static uint32_t eflags = 0x200;
static int irq_depth;
static inline uint32_t read_eflags(void) { return eflags; }
static inline uint32_t irq_save(void) { irq_depth++; return 0x200; }
static inline void irq_restore(uint32_t f) { assert(f == 0x200 && irq_depth > 0); irq_depth--; }
static inline uint64_t read_tsc_unserialized(void) { return 123456789ull; }
#include "../drm/dri1_irq_kernel.c"
#include "irq_kernel.c"

bool g_cpu_tsc = true;
uint64_t g_tsc_per_ms = 1000;
volatile uint64_t g_ticks;

/* ---- registry model ------------------------------------------------------ */
static struct resource res[32];
static unsigned nres;
static bool routed = true;
static int claim_error;
bool pci_irq_routed(const struct pci_func *f) { (void)f; return routed; }
int registry_claim(enum res_type type, uint32_t start, uint32_t end, const char *owner, bool share)
{
    assert(type == RES_IRQ && end == start + 1 && share && owner);
    if (claim_error) return claim_error;
    assert(nres < 32);
    res[nres] = (struct resource){RES_IRQ, start, end, owner, 40u + nres, RS_CLAIMED, true};
    return (int)nres++;
}
const struct resource *registry_get(unsigned i) { return i < nres ? &res[i] : NULL; }
int registry_activate(int h, gen_t g) { assert(res[h].generation == g); res[h].state = RS_ACTIVE; return 0; }
int registry_quiesce(int h, gen_t g, registry_idle_proof_fn proof)
{
    assert(res[h].generation == g && res[h].state == RS_ACTIVE);
    if (!proof(h, g)) { res[h].state = RS_QUARANTINED; return -EBUSY; }
    res[h].state = RS_QUIESCING;
    return 0;
}
int registry_release(int h, uint32_t g)
{
    assert(res[h].generation == g);
    if (res[h].state != RS_QUIESCING && res[h].state != RS_CLAIMED) return -EBUSY;
    res[h].state = RS_RELEASED;
    return 0;
}

/* ---- IRQ chain model ----------------------------------------------------- */
static irq_chain_handler_t member;
static unsigned member_irq;
static const char *member_owner;
static int remove_error;
int irq_chain_add(unsigned irq, irq_chain_handler_t h, const char *owner)
{
    assert(!member && h && owner);
    member = h; member_irq = irq; member_owner = owner;
    return 0;
}
int irq_chain_remove(unsigned irq, irq_chain_handler_t h, const char *owner)
{
    if (remove_error) return remove_error;   /* a deferred pass in progress */
    if (member != h || irq != member_irq || strcmp(owner, member_owner)) return -ENOENT;
    member = NULL;
    return 0;
}
static bool line(void) { return member ? member(member_irq, member_owner) : false; }

/* fx-irqchain: the thread wake is a latch (work.h kwork_latch_raise). The
 * model is core/work.c's: a raised bit, cleared before the callback. The
 * work ring of this model is full: it refuses every entry, as it refused
 * the wake when the wake was a ring entry (-ENOMEM, the line left held). */
static struct kwork_latch *raised_latch;
static unsigned ring_requests, latch_raises, latch_folds;
static unsigned holds, completes, thread_runs, reservations;
static uint32_t held_token;
int kwork_init(void) { return 0; }
bool kwork_queue(kwork_fn fn, void *arg) { (void)fn; (void)arg; ring_requests++; return false; }
void kwork_latch_raise(struct kwork_latch *latch)
{
    assert(latch->fn && (!raised_latch || raised_latch == latch));
    if (latch->raised) { latch_folds++; return; }
    latch->raised = true; raised_latch = latch; latch_raises++;
}
/* Round 2: the latch has a cancel (work.h kwork_latch_cancel). */
static unsigned latch_cancels;
bool kwork_latch_cancel(struct kwork_latch *latch)
{
    bool was = latch->raised;
    if (was) { assert(raised_latch == latch); raised_latch = NULL; latch->raised = false; latch_cancels++; }
    return was;
}
static bool latch_turn(void)
{
    struct kwork_latch *latch = raised_latch;
    if (!latch) return false;
    raised_latch = NULL; latch->raised = false;
    latch->fn(latch->arg);
    return true;
}
int w32_render3d_locked(int (*fn)(void *), void *arg)
{ reservations++; return fn(arg); }
static unsigned retry_sleeps;
static void *sleep_unbind;  /* round 12: a personality unbound while the worker sleeps */
int linuxdrm_kernel_irq_personality_unbind(void *ctx);
void task_sleep_ms(uint32_t ms)
{
    assert(ms==1); retry_sleeps++;
    if (sleep_unbind) { void *ctx = sleep_unbind; sleep_unbind = NULL; assert(!linuxdrm_kernel_irq_personality_unbind(ctx)); }
}
bool irq_chain_thread_hold(unsigned irq, const char *owner, uint32_t token)
{ assert(irq==member_irq && !strcmp(owner,member_owner) && token && !held_token); holds++; held_token=token; return true; }
bool irq_chain_thread_complete(unsigned irq, const char *owner, uint32_t token, bool recognized)
{ (void)recognized; assert(irq==member_irq && !strcmp(owner,member_owner) && token==held_token); held_token=0; completes++; return true; }
int linuxdrm_irq_thread(struct linuxdrm_device *dev)
{ assert(dev==linuxdrm_active()); thread_runs++; lk_thread_complete(NULL, member_irq, 1); return 1; }

/* ---- kwait model --------------------------------------------------------- */
void kwait_init(struct kwait *q) { memset(q, 0, sizeof(*q)); }
bool kwait_wait_until(struct kwait *q, kwait_cond_fn cond, void *arg, uint64_t deadline)
{ (void)q; (void)deadline; return cond(arg); }
void kwait_wake_all(struct kwait *q) { (void)q; }
void kwait_wake_irq(struct kwait *q, bool io) { (void)q; (void)io; }
uint64_t deadline_after_ms(uint32_t ms) { assert(ms >= 1); return 7; }

/* ---- the layer's seam (model) -------------------------------------------- */
static char bound_device;
static struct linuxdrm_device *bound = (struct linuxdrm_device *)&bound_device;
static int irq_answer = 1;
static unsigned irq_calls;
struct linuxdrm_device *linuxdrm_active(void) { return bound; }
static struct linuxdrm_owner owner_rec = {.size = sizeof(struct linuxdrm_owner), .name = "radeon_kms_default",
                                          .vendor = 0x1002, .device = 0x4e44, .bus = 1, .slot = 0, .function = 0,
                                          .irq = 11};
const struct linuxdrm_owner *linuxdrm_owner_of(const struct linuxdrm_device *d) { return d ? &owner_rec : NULL; }
/* The registry's enumerated functions (core/registry.c pci_count/pci_get). */
static struct pci_func funcs[3] = {
    {.bus = 0, .dev = 0, .fn = 0, .vendor = 0x8086, .device = 0x7190, .irq_line = 0, .irq_pin = 0},
    {.bus = 0, .dev = 7, .fn = 2, .vendor = 0x8086, .device = 0x7112, .irq_line = 11, .irq_pin = 4},
    {.bus = 1, .dev = 0, .fn = 0, .vendor = 0x1002, .device = 0x4e44, .irq_line = 11, .irq_pin = 1},
};
static unsigned nfuncs = 3;
unsigned pci_count(void) { return nfuncs; }
const struct pci_func *pci_get(unsigned i) { return i < nfuncs ? &funcs[i] : NULL; }
int linuxdrm_irq(struct linuxdrm_device *d)
{
    assert(d == (struct linuxdrm_device *)&bound_device && irq_depth == 0);
    irq_calls++;
    return irq_answer;
}

static unsigned personality_polls, personality_runs;
static int personality_answer = 1;
static char private_context;
static int personality_pending(void *ctx) { assert(ctx == &private_context); personality_polls++; return 1; }
static int personality_service(void *ctx)
{
    assert(ctx == &private_context && reservations && held_token);
    assert(linuxdrm_kernel_irq_personality_unbind(ctx) == -EBUSY);
    personality_runs++;
    return personality_answer;
}

int main(void)
{
    struct linuxdrm_platform p;
    memset(&p, 0, sizeof(p));
    struct pci_func pci = {.irq_line = 11, .irq_pin = 1};
    /* fx-kmod K2 (docs/design/kernel-modules.md KM10.7 rule 1): the owner
     * name is a display module's literal; the hooks copy it when they store
     * it, so the module's storage (poisoned here) is never read again. */
    char module_name[] = "radeon_kms";
    linuxdrm_kernel_irq_hooks(&p, &pci, module_name);
    memset(module_name, 'X', sizeof(module_name) - 1);
    assert(p.irq_attach && p.irq_detach && p.irq_save && p.irq_restore);
    assert(!linuxdrm_kernel_irq_references((uint32_t)(uintptr_t)module_name,
                                           (uint32_t)(uintptr_t)module_name + (uint32_t)sizeof(module_name)));
    struct linuxdrm_kernel_irq_state st;

    /* No proven route, no pin: polled (-ENODEV), nothing claimed. */
    routed = false;
    assert(p.irq_attach(p.ctx, 11) == -ENODEV && !nres);
    routed = true;
    pci.irq_pin = 0;
    assert(p.irq_attach(p.ctx, 11) == -ENODEV && !nres);
    pci.irq_pin = 1;
    linuxdrm_kernel_irq_state(&st);
    assert(st.polled == 2 && !st.attached);
    /* A line another owner holds exclusively: the module's request_irq fails. */
    claim_error = -EBUSY;
    assert(p.irq_attach(p.ctx, 11) == -EBUSY && !nres);
    claim_error = 0;
    /* The owner record names another line: refused, the claim released. */
    assert(p.irq_attach(p.ctx, 12) == -EINVAL && nres == 1 && res[0].state == RS_RELEASED && !member);
    printf("attach refusals: no route / no pin polled (-ENODEV), a busy line -EBUSY, another line -EINVAL "
           "(claim released) PASS\n");

    /* Interrupt mode: the chain member enters linuxdrm_irq of the bound device. */
    assert(!p.irq_attach(p.ctx, 11) && member && member_irq == 11 && !strcmp(member_owner, "radeon_kms"));
    assert(res[1].state == RS_ACTIVE);
    linuxdrm_kernel_irq_state(&st);
    assert(st.attached && st.irq == 11);
    assert(line() && irq_calls == 1);
    irq_answer = 0;
    assert(!line() && irq_calls == 2);                       /* IRQ_NONE: another device's interrupt */
    irq_answer = 1;
    bound = NULL;
    assert(!line() && irq_calls == 2);                       /* nothing bound: never entered */
    bound = (struct linuxdrm_device *)&bound_device;
    assert(p.irq_attach(p.ctx, 11) == -EBUSY);               /* one action per device */
    unsigned long f = p.irq_save(p.ctx);
    assert(irq_depth == 1);
    p.irq_restore(p.ctx, f);
    assert(irq_depth == 0);
    printf("interrupt mode: the DRI1 display slot's chain member enters linuxdrm_irq (handled / not mine / "
           "nothing bound), irq_save/irq_restore mask through the core's lock PASS\n");

    /* The kernel wake is raised, then runs under the reservation;
     * completion releases exactly that line hold. fx-irqchain: the ring
     * refuses every entry throughout (full); the wake is the file's latch,
     * so the held line always gets its thread. */
    assert(p.irq_thread_queue && p.irq_thread_complete);
    assert(!p.irq_thread_queue(p.ctx, 11) && holds == 1 && raised_latch && raised_latch->raised && !thread_runs);
    assert(latch_raises == 1 && !ring_requests);
    assert(!p.irq_thread_queue(p.ctx, 11) && holds == 1 && latch_raises == 1 && !latch_folds); /* one hold, one wake */
    assert(latch_turn());
    assert(thread_runs == 1 && reservations == 1 && completes == 1 && !held_token);
    assert(!latch_turn());                                   /* one raise, one turn */
    assert(!latch_cancels);                                  /* the thread's own completion had nothing to withdraw */
    /* Round 2: a hold ended before its turn (free_irq, detach) takes the
     * turn with it (kwork_latch_cancel, as the ring entry was cancelled
     * before the wake became a latch): nothing is owed, no module entered. */
    assert(!p.irq_thread_queue(p.ctx, 11) && holds == 2 && latch_raises == 2);
    p.irq_thread_complete(p.ctx, 11, 0);
    assert(completes == 2 && !held_token && !raised_latch && latch_cancels == 1);
    assert(!latch_turn() && thread_runs == 1 && reservations == 1);
    /* The next hold is a new raise, served by its own turn. */
    assert(!p.irq_thread_queue(p.ctx, 11) && holds == 3 && latch_raises == 3 && !latch_folds);
    assert(latch_turn() && thread_runs == 2 && reservations == 2 && completes == 3 && !held_token);
    assert(latch_cancels == 1 && !latch_turn());
    /* A turn the worker had begun before the hold ended (it was waiting for
     * the reservation) finds no hold and enters no module. */
    assert(!p.irq_thread_queue(p.ctx, 11) && holds == 4 && latch_raises == 4);
    struct kwork_latch *begun = raised_latch;
    p.irq_thread_complete(p.ctx, 11, 0);
    assert(completes == 4 && !held_token && !raised_latch && latch_cancels == 2);
    begun->fn(begun->arg);
    assert(thread_runs == 2 && reservations == 3 && completes == 4 && !ring_requests);
    puts("threaded IRQ kernel worker: reservation, shared hold, one wake per hold, completion, a hold ended first takes its turn with it; "
         "fx-irqchain: the wake is a latch, never refused with the work ring full PASS");

    /* free_irq with the removal refused: the member stays but no longer
     * enters the layer; the retries end when the chain lets it go. */
    remove_error = -EBUSY;
    assert(p.irq_detach(p.ctx, 11) == -EBUSY && member);
    assert(!line() && irq_calls == 2);                       /* masked: not entered */
    assert(p.irq_attach(p.ctx, 11) == -EBUSY);               /* the next bind waits */
    assert(p.irq_detach(p.ctx, 11) == -EBUSY && member);
    remove_error = 0;
    assert(!p.irq_detach(p.ctx, 11) && !member && res[1].state == RS_RELEASED);
    linuxdrm_kernel_irq_state(&st);
    assert(!st.attached && !st.uninstalled && !st.irq);
    assert(p.irq_detach(p.ctx, 11) == -EINVAL);              /* nothing attached */
    printf("free_irq: a refused chain removal stops dispatch at once, is retried, and the bind after it "
           "waits (-EBUSY); the claim is released at the end PASS\n");

    /* ---- round 6: the default route ---- */
    bound = NULL;
    assert(!linuxdrm_kernel_irq_default(11));                /* nothing active */
    bound = (struct linuxdrm_device *)&bound_device;
    nfuncs = 2;
    assert(!linuxdrm_kernel_irq_default(11));                /* the owner's function is not enumerated */
    nfuncs = 3;
    assert(!linuxdrm_kernel_irq_default(12));                /* not the function's line */
    funcs[2].device = 0x4e45;
    assert(!linuxdrm_kernel_irq_default(11));                /* same address, other device: not this owner */
    funcs[2].device = 0x4e44;
    linuxdrm_kernel_irq_state(&st);
    assert(st.no_function == 3 && st.defaults == 0);   /* nothing active is not counted */
    const struct linuxdrm_platform *d = linuxdrm_kernel_irq_default(11);
    assert(d && d->irq_attach && d->irq_detach && d->irq_save && d->irq_restore);
    unsigned before = nres;
    assert(!d->irq_attach(d->ctx, 11) && member && member_irq == 11 && !strcmp(member_owner, "radeon_kms_default"));
    assert(nres == before + 1 && res[before].state == RS_ACTIVE);
    assert(linuxdrm_kernel_irq_default(11) == d);            /* attached: the same route, its function kept */
    assert(line() && irq_calls == 3);                        /* the active device's handler */
    assert(!d->irq_detach(d->ctx, 11) && !member && res[before].state == RS_RELEASED);
    linuxdrm_kernel_irq_state(&st);
    assert(st.defaults == 1 && st.no_function == 3 && !st.attached);
    printf("default route: the active device's owner function found in the registry (bus/slot/function and "
           "IDs, its own line), refused otherwise (polled), kept while attached PASS\n");

    /* fx-kmod K2: a name longer than the copy is truncated visibly (`~`). */
    struct linuxdrm_platform q;
    memset(&q, 0, sizeof(q));
    linuxdrm_kernel_irq_hooks(&q, &pci, "a_display_owner_name_longer_than_the_copy");
    assert(!q.irq_attach(q.ctx, 11) && member && strlen(member_owner) == 23 && member_owner[22] == '~');
    assert(!q.irq_detach(q.ctx, 11) && !member);
    linuxdrm_kernel_irq_hooks(&p, &pci, "radeon_kms");
    printf("fx-kmod K2: the owner name is copied when stored (the module's poisoned literal never read; "
           "a longer name ends in ~) PASS\n");
    /* v3.3 and other private personalities share the same route. Their
     * hard half masks the device; service executes under the reservation.
     * Retained callbacks are included in the K2 scanner until detach. */
    const struct linuxdrm_irq_personality personality = {
        .ctx = &private_context, .pending = personality_pending, .service = personality_service};
    assert(linuxdrm_kernel_irq_personality_bind(&funcs[2], "nouveau-v3.3", &personality) == -EBUSY);
    bound = NULL;
    assert(!linuxdrm_kernel_irq_personality_bind(&funcs[2], "nouveau-v3.3", &personality));
    assert(!linuxdrm_kernel_irq_default(11));
    struct linuxdrm_platform occupied = {0};
    linuxdrm_kernel_irq_hooks(&occupied, &pci, "other");
    assert(!occupied.irq_attach); /* ordinary route cannot replace a private owner */
    uint32_t pc = (uint32_t)(uintptr_t)&private_context;
    uint32_t pp = (uint32_t)(uintptr_t)personality_pending, ps = (uint32_t)(uintptr_t)personality_service;
    assert(linuxdrm_kernel_irq_references(pc,pc+1) == 1);
    assert(linuxdrm_kernel_irq_references(pp,pp+1) == 1 && linuxdrm_kernel_irq_references(ps,ps+1) == 1);
    assert(line() && raised_latch && held_token && !personality_runs && latch_raises == 5);
    assert(!line() && personality_polls == 1 && latch_raises == 5); /* coalesced while source masked */
    assert(latch_turn());
    assert(personality_runs == 1 && !held_token && !raised_latch && !linuxdrm_kernel_irq_personality_status(&private_context));
    assert(linuxdrm_kernel_irq_personality_unbind(&bound_device) == -EINVAL);
    /* fx-irqchain round 2 (round 12 merge): a detach that ends the hold
     * before its turn takes the turn with it (kwork_latch_cancel), even
     * when the removal itself is refused; nothing is owed to this lifetime
     * or the next one. */
    unsigned cancels_before = latch_cancels;
    assert(line() && raised_latch && held_token);
    remove_error = -EBUSY;
    assert(linuxdrm_kernel_irq_personality_unbind(&private_context) == -EBUSY);
    assert(!raised_latch && latch_cancels == cancels_before + 1);
    assert(!held_token && !line() && linuxdrm_kernel_irq_references(pc,pc+1) == 1);
    remove_error = 0;
    assert(!linuxdrm_kernel_irq_personality_unbind(&private_context));
    assert(!member && !linuxdrm_kernel_irq_references(pc,pc+1));
    assert(!linuxdrm_kernel_irq_references(pp,pp+1) && !linuxdrm_kernel_irq_references(ps,ps+1));
    assert(latch_cancels == cancels_before + 1);       /* no hold left: the second detach withdrew nothing */
    assert(!linuxdrm_kernel_irq_personality_bind(&funcs[2], "nouveau-v3.3", &personality));
    assert(!latch_turn() && !raised_latch && !held_token); /* no stale turn reaches the new lifetime */
    assert(personality_runs == 1);
    /* A turn the worker had begun (bit cleared, waiting for the DRM lock)
     * when the detach ended the hold finds no hold: no service. */
    assert(line() && raised_latch && held_token);
    struct kwork_latch *taken = raised_latch;
    raised_latch = NULL; taken->raised = false;        /* the worker took the turn */
    assert(!linuxdrm_kernel_irq_personality_unbind(&private_context) && !held_token);
    assert(latch_cancels == cancels_before + 1);       /* nothing raised to withdraw */
    taken->fn(taken->arg);
    assert(personality_runs == 1 && !raised_latch);
    assert(!linuxdrm_kernel_irq_personality_bind(&funcs[2], "nouveau-v3.3", &personality));
    personality_answer = -EIO;
    assert(line() && raised_latch);
    assert(latch_turn());
    assert(personality_runs == 2 && held_token && !raised_latch &&
           linuxdrm_kernel_irq_personality_status(&private_context) == -EIO);
    assert(!line());
    assert(!linuxdrm_kernel_irq_personality_unbind(&private_context) && !held_token);
    /* The work ring refuses every entry (model: full) throughout: the
     * personality's wake takes no ring slot, so there is no -ENOMEM left
     * to contain and the held line gets its service. */
    personality_answer = 1;
    assert(!linuxdrm_kernel_irq_personality_bind(&funcs[2], "nouveau-v3.3", &personality));
    assert(line() && held_token && raised_latch && !linuxdrm_kernel_irq_personality_status(&private_context));
    assert(latch_turn() && personality_runs == 3 && !held_token && !raised_latch);
    assert(!linuxdrm_kernel_irq_personality_unbind(&private_context) && !held_token);
    personality_answer = -EAGAIN;
    assert(!linuxdrm_kernel_irq_personality_bind(&funcs[2], "nouveau-v3.3", &personality));
    assert(line() && raised_latch && held_token);
    assert(latch_turn());
    assert(raised_latch && held_token && retry_sleeps==1 && personality_runs == 4 &&
           !linuxdrm_kernel_irq_personality_status(&private_context)); /* -EAGAIN: the worker raised it again */
    personality_answer = 1;
    assert(latch_turn());
    assert(!raised_latch && !held_token && personality_runs == 5 && !linuxdrm_kernel_irq_personality_status(&private_context));
    personality_answer = -EAGAIN;
    assert(line() && raised_latch);
    assert(latch_turn());
    assert(raised_latch && held_token && retry_sleeps==2 && personality_runs == 6);
    unsigned cancels_retry = latch_cancels;
    assert(!linuxdrm_kernel_irq_personality_unbind(&private_context) && !held_token);
    assert(!raised_latch && latch_cancels == cancels_retry + 1); /* the re-raised retry is withdrawn */
    assert(!latch_turn() && personality_runs == 6);
    /* Round 12: a detach during the worker's 1 ms -EAGAIN sleep: its cancel
     * finds no raised bit, and the worker raises nothing for the ended hold. */
    assert(!linuxdrm_kernel_irq_personality_bind(&funcs[2], "nouveau-v3.3", &personality));
    assert(line() && raised_latch && held_token);
    sleep_unbind = &private_context;
    assert(latch_turn());
    assert(!sleep_unbind && retry_sleeps == 3 && personality_runs == 7);
    assert(!raised_latch && !held_token && !member && latch_cancels == cancels_retry + 1);
    assert(!latch_turn() && personality_runs == 7 && !ring_requests);
    bound = (struct linuxdrm_device *)&bound_device;
    printf("private DRM IRQ personality: serialized service, source coalescing, retained detach, a detach cancels the owed turn (fx-irqchain round 2) and a begun turn finds no hold, fault containment, a latch wake with the work ring full, -EAGAIN re-raise and a detach during its sleep, K2 scanner PASS\n");
    linuxdrm_kernel_irq_hooks(&p, &pci, "radeon_kms");
    /* Attach again, detach at once; then a quarantined line: polled. */
    unsigned again = nres;
    assert(!p.irq_attach(p.ctx, 11) && member && res[again].state == RS_ACTIVE);
    assert(!p.irq_detach(p.ctx, 11) && !member && res[again].state == RS_RELEASED);
    assert(!p.irq_attach(p.ctx, 11) && member);
    res[again + 1].state = RS_QUARANTINED;                   /* the chain detached a stuck line */
    member = NULL;
    assert(!p.irq_detach(p.ctx, 11));                        /* -ENOENT from the chain: gone; release -EIO */
    assert(p.irq_attach(p.ctx, 11) == -ENODEV);              /* the slot answers -EIO: polled */
    linuxdrm_kernel_irq_state(&st);
    assert(st.polled == 3 && !st.attached);
    printf("re-attach after release; a line the registry quarantined leaves the module polled PASS\n");

    printf("linuxdrm kernel IRQ hooks on the DRI1 core PASS\n");
    return 0;
}
