/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 4: the kernel's interrupt hooks of the shared Linux DRM
 * layer (src/kernel/drivers/video/linuxdrm/irq_kernel.c) on fx-legacydrm's
 * shared DRI1 interrupt core: dri1_irq.c and dri1_irq_kernel.c unchanged
 * (in the tree once integrated; built by tests/host/test_linuxdrm.py from
 * the pinned wt/legacydrm commit until then), with models of the registry,
 * the shared PCI IRQ chain and kwait queues as fx-legacydrm's own
 * dri1_irq_kernel_test.c builds them, and a model of the layer's seam
 * (linuxdrm_bound, linuxdrm_irq). Cases: no proven route / no pin /
 * quarantined line -> polled (-ENODEV); a busy line; an owner record
 * naming another line; the chain member entering linuxdrm_irq; masking;
 * a refused removal retried (the member stops entering the layer at once);
 * re-attach after release; attach while a removal is still refused. */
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
static struct resource res[8];
static unsigned nres;
static bool routed = true;
static int claim_error;
bool pci_irq_routed(const struct pci_func *f) { (void)f; return routed; }
int registry_claim(enum res_type type, uint32_t start, uint32_t end, const char *owner, bool share)
{
    assert(type == RES_IRQ && end == start + 1 && share && owner);
    if (claim_error) return claim_error;
    assert(nres < 8);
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
struct linuxdrm_device *linuxdrm_bound(void) { return bound; }
int linuxdrm_irq(struct linuxdrm_device *d)
{
    assert(d == (struct linuxdrm_device *)&bound_device && irq_depth == 0);
    irq_calls++;
    return irq_answer;
}

int main(void)
{
    struct linuxdrm_platform p;
    memset(&p, 0, sizeof(p));
    struct pci_func pci = {.irq_line = 11, .irq_pin = 1};
    linuxdrm_kernel_irq_hooks(&p, &pci, "radeon_kms");
    assert(p.irq_attach && p.irq_detach && p.irq_save && p.irq_restore);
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

    /* Attach again, detach at once; then a quarantined line: polled. */
    assert(!p.irq_attach(p.ctx, 11) && member && res[2].state == RS_ACTIVE);
    assert(!p.irq_detach(p.ctx, 11) && !member && res[2].state == RS_RELEASED);
    assert(!p.irq_attach(p.ctx, 11) && member);
    res[3].state = RS_QUARANTINED;                           /* the chain detached a stuck line */
    member = NULL;
    assert(!p.irq_detach(p.ctx, 11));                        /* -ENOENT from the chain: gone; release -EIO */
    assert(p.irq_attach(p.ctx, 11) == -ENODEV);              /* the slot answers -EIO: polled */
    linuxdrm_kernel_irq_state(&st);
    assert(st.polled == 3 && !st.attached);
    printf("re-attach after release; a line the registry quarantined leaves the module polled PASS\n");
    printf("linuxdrm kernel IRQ hooks on the DRI1 core PASS\n");
    return 0;
}
