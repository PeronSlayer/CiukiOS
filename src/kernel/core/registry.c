/* Resource registry: legacy reservations before PCI, the PCI inventory
 * through configuration mechanism #1 (no activation; since fx-gpuplat
 * round 5 every BAR of a type-0 function is sized once at enumeration,
 * pci_size_bars, and published by pci_bar_bytes), transactional claims
 * that fail without side effects on overlap
 * (docs/design/device-firmware-ownership.md).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/kmod.h>   /* scanner prototypes (fx-kmod KM10.7) precede their definitions */
#include <ciuki/cpu.h>
#include <ciuki/registry.h>
#include <ciuki/arch.h>
#include <ciuki/work.h>
#include <ciuki/timing.h>
#include <ciuki/irq_budget.h>
/* fx-vmshake: fixtures without core/irq_budget.c keep the hardware policy. */
#pragma weak irq_budget_virtualized
#include <ciuki/init.h>
#include <ciuki/boot_buffers.h>
#include <ciuki/kpages.h>
#ifndef ENOENT
#define ENOENT 2   /* CiukiOS errno (abi.h): irq_chain_remove's "not a member", fx-legacydrm round 3 */
#endif
#ifndef EBUSY
#define EBUSY 16  /* CiukiOS errno (abi.h): retained aperture views/conflicting replacement. */
#endif

#define MAX_RES 64
#define MAX_PCI 32

static struct resource *res;
static unsigned nres;
static uint32_t inventory_generation;
static bool inventory_truncated;
static bool idle_proven[MAX_RES];
/* Contained aliases retain one aperture owner, never overlapping claims.
 * The generation-checked table owns no module pointer or callback. */
enum mmio_view_state { MMIO_VIEW_FREE, MMIO_VIEW_LIVE, MMIO_VIEW_DRAINING, MMIO_VIEW_RETAINED };
struct mmio_view_slot {
    struct registry_mmio_view view;
    enum mmio_view_state state;
};
static struct mmio_view_slot *mmio_views;
static unsigned mmio_view_pins[MAX_RES];
/* fx-kmod KM10.7.1 rule 1 (copy on retain): claim owners, takeover successors
 * and IRQ members keep bounded copies of the names callers supply, so a
 * module's strings are never read after the call. resource.owner points at
 * the slot's own res_owner[] copy. A longer name shows `~` last. */
#define OWNER_BYTES 32u
static char res_owner[MAX_RES][OWNER_BYTES];
static char takeover_owner[MAX_RES][OWNER_BYTES];
static uint32_t takeover_revision[MAX_RES];
static struct registry_stats counters;
static struct pci_func *pci;
static unsigned npci;
/* fx-gpuplat round 5: the BAR sizes measured at enumeration (pci_size_bars),
 * beside pci[] so struct pci_func (and the inventory copies owners keep on
 * their stacks) keep their size. Round 6 (lead decision 1): every function
 * as Linux pci_read_bases sizes it (type 0: six BARs and the ROM; type 1:
 * two BARs and the ROM; type 2: one BAR), and each resource's flags as
 * __pci_read_base leaves them (Linux include/linux/ioport.h values).
 * Index PCI_BAR_ROM is the expansion ROM. */
static uint32_t pci_bar_size[MAX_PCI][PCI_BAR_SLOTS];
static uint32_t pci_bar_flag[MAX_PCI][PCI_BAR_SLOTS];
static unsigned pci_bars_sized, pci_roms_sized;
static bool irq_claim_attached(int h, gen_t generation);
static void irq_quarantine_claim(int h, gen_t generation);
static bool same_owner(const char *a, const char *b);
static bool irq_line_accepts_peer(unsigned irq);

static bool overlaps(const struct resource *r, enum res_type t, uint32_t s, uint32_t e)
{
    return r->type == t && r->state != RS_RELEASED && s < r->end && r->start < e;
}

static bool matches(int h, gen_t generation)
{
    return h >= 0 && (unsigned)h < nres && gen_matches(res[h].generation, generation);
}

/* fx-chromerec Part 9 (review r6 finding 5): the same quiet query for any
 * resource type, so the video BIOS's guard also covers the A0000h-BFFFFh
 * window (RES_MMIO) that claim_video claims beside the VGA ports. Defined
 * first: registry_probe.c includes this file again with renamed exports. */
bool registry_range_free(enum res_type t, uint32_t start, uint32_t end, const char *except)
{
    if (!res || end <= start) return false;
    uint32_t f = irq_save();
    bool free = true;
    for (unsigned i = 0; i < nres && free; i++)
        if (overlaps(&res[i], t, start, end) && !(except && same_owner(except, res[i].owner))) free = false;
    irq_restore(f);
    return free;
}
/* fx-e500vid round 2: no live reservation (any state but released: the
 * boot-time firmware and discovered ones included) overlaps the I/O range,
 * except those of `except` when it is not NULL. A quiet query, for the
 * video BIOS's unclaimed-port rule: claim() logs every conflict. */
bool registry_port_free(uint32_t start, uint32_t end, const char *except)
{
    return registry_range_free(RES_PORT, start, end, except);
}

bool registry_valid(int h, gen_t generation)
{
    uint32_t f = irq_save();
    bool valid = matches(h, generation) && res[h].state != RS_RELEASED && res[h].state != RS_QUARANTINED;
    irq_restore(f);
    return valid;
}

static int claim(enum res_type type, uint32_t start, uint32_t end, const char *owner,
                 bool share, enum res_state state)
{
    if (!res) return -ENOMEM;
    if (type > RES_MMIO || (int)type < 0 || end <= start || !owner || !*owner ||
        (type == RES_PORT && end > 0x10000) ||
        (type == RES_IRQ && (end > 16 || end - start != 1)) ||
        (type == RES_DMA && end > 8) || (share && type != RES_IRQ))
        return -EINVAL;
    uint32_t f = irq_save();
    unsigned slot = nres;
    bool takeover = false;
    char retained_peer[OWNER_BYTES] = "";
    for (unsigned i = 0; i < nres; i++) {
        if (slot == nres && res[i].state == RS_RELEASED)
            slot = i;
        bool retained_irq = type == RES_IRQ && res[i].state == RS_QUARANTINED &&
                            !same_owner(owner,res[i].owner) && irq_line_accepts_peer(start);
        bool shared = share && res[i].shareable && start == res[i].start && end == res[i].end &&
                      (res[i].state == RS_CLAIMED || res[i].state == RS_ACTIVE || retained_irq) && state == RS_CLAIMED;
        if (shared && retained_irq && res[i].type == type) ksync_copy_text(retained_peer,sizeof(retained_peer),res[i].owner);
        if (overlaps(&res[i], type, start, end) && state == RS_CLAIMED && !share &&
            res[i].state == RS_QUARANTINED && takeover_owner[i][0] &&
            !mmio_view_pins[i] &&
            same_owner(owner, takeover_owner[i]) && start == res[i].start && end == res[i].end) {
            slot = i;
            takeover = true;
            continue;
        }
        if (overlaps(&res[i], type, start, end) && !shared) {
            char old_owner[OWNER_BYTES];
            ksync_copy_text(old_owner, sizeof(old_owner), res[i].owner);
            counters.conflicts++;
            irq_restore(f);
            klog("[registry] conflict: %s wants %u:%x-%x held by %s reason=overlap",
                 owner, type, start, end, old_owner);
            return -EINVAL;
        }
    }
    if (slot == MAX_RES) {
        irq_restore(f);
        return -ENOMEM;
    }
    gen_t generation = gen_alloc();
    if (!generation) {
        irq_restore(f);
        return -ENOSPC;
    }
    ksync_copy_text(res_owner[slot], OWNER_BYTES, owner);
    res[slot] = (struct resource){ type, start, end, res_owner[slot], generation, state, share };
    idle_proven[slot] = false;
    takeover_owner[slot][0] = 0;
    if (slot == nres)
        nres++;
    if (takeover) counters.releases++;
    else counters.live++;
    inventory_generation++;
    if (state == RS_CLAIMED)
        counters.claims++;
    irq_restore(f);
    if (retained_peer[0])
        klog("[registry] stage=irq-member-admit irq=%u owner=%s retained=%s",start,owner,retained_peer);
    return (int)slot;
}

int registry_claim(enum res_type type, uint32_t start, uint32_t end, const char *owner, bool share)
{
    return claim(type, start, end, owner, share, RS_CLAIMED);
}

int registry_discover(enum res_type type, uint32_t start, uint32_t end, const char *owner, bool share)
{
    return claim(type, start, end, owner, share, RS_DISCOVERED);
}

int registry_claim_reserved(int h, gen_t generation, const char *owner)
{
    if (!owner || !*owner)
        return -EINVAL;
    uint32_t f = irq_save();
    if (!matches(h, generation) || (res[h].state != RS_FIRMWARE && res[h].state != RS_DISCOVERED)) {
        irq_restore(f);
        return -EINVAL;
    }
    gen_t next = gen_alloc();
    if (!next) {
        irq_restore(f);
        return -ENOSPC;
    }
    ksync_copy_text(res_owner[h], OWNER_BYTES, owner);
    res[h].owner = res_owner[h];
    res[h].generation = next;
    res[h].state = RS_CLAIMED;
    inventory_generation++;
    counters.claims++;
    irq_restore(f);
    return 0;
}

int registry_activate(int h, gen_t generation)
{
    uint32_t f = irq_save();
    if (!matches(h, generation) || res[h].state != RS_CLAIMED) {
        irq_restore(f);
        return -EINVAL;
    }
    res[h].state = RS_ACTIVE;
    inventory_generation++;
    irq_restore(f);
    return 0;
}

int registry_mmio_partition(int h, gen_t generation, uint32_t first, uint32_t end, int pieces[3])
{
    if (!pieces || first>=end || ((first|end)&0xfffu)) return -EINVAL;
    uint32_t f=irq_save();
    if (!matches(h,generation) || res[h].type!=RES_MMIO || res[h].shareable ||
        res[h].state!=RS_QUIESCING || !idle_proven[h] ||
        first<res[h].start || end>res[h].end) { irq_restore(f); return -EINVAL; }
    uint32_t starts[3]={res[h].start,first,end}, ends[3]={first,end,res[h].end};
    int slots[3]={-1,-1,-1};
    gen_t generations[3]={0,0,0};
    unsigned count=0, high=nres;
    for (unsigned i=0;i<3;i++) if (starts[i]<ends[i]) {
        int slot=h;
        if (count) {
            slot=-1;
            for (unsigned j=0;j<MAX_RES;j++) {
                if ((int)j==h || (j<nres && res[j].state!=RS_RELEASED)) continue;
                bool used=false;
                for (unsigned k=0;k<i;k++) if (slots[k]==(int)j) used=true;
                if (!used) { slot=(int)j; break; }
            }
        }
        if (slot<0) { irq_restore(f); return -ENOMEM; }
        slots[i]=slot;count++;
        if ((unsigned)slot>=high) high=(unsigned)slot+1;
        generations[i]=gen_alloc();
        if (!generations[i]) { irq_restore(f); return -ENOSPC; }
    }
    char owner[OWNER_BYTES];
    ksync_copy_text(owner,sizeof(owner),res[h].owner);
    /* No release/reclaim gap: every byte remains held while slots and
     * generations change under the same registry exclusion. */
    for (unsigned i=0;i<3;i++) if (slots[i]>=0) {
        unsigned slot=(unsigned)slots[i];
        ksync_copy_text(res_owner[slot],OWNER_BYTES,owner);
        res[slot]=(struct resource){RES_MMIO,starts[i],ends[i],res_owner[slot],generations[i],RS_CLAIMED,false};
        idle_proven[slot]=false;takeover_owner[slot][0]=0;takeover_revision[slot]++;
    }
    nres=high;counters.releases++;counters.claims+=count;counters.live+=count-1;
    inventory_generation++;
    for (unsigned i=0;i<3;i++) pieces[i]=slots[i];
    irq_restore(f);
    return 0;
}

int registry_mmio_join(const int pieces[3],const gen_t generations[3],int *handle,gen_t *generation)
{
    if (!pieces || !generations || !handle || !generation) return -EINVAL;
    uint32_t flags=irq_save(),start=0,end=0;int first=-1;unsigned count=0;
    for (unsigned i=0;i<3;i++) if (pieces[i]>=0) {
        int h=pieces[i];
        if (!matches(h,generations[i]) || res[h].type!=RES_MMIO || res[h].shareable ||
            res[h].state!=RS_QUIESCING || !idle_proven[h] || mmio_view_pins[h] ||
            (count && (res[h].start!=end || !same_owner(res[h].owner,res[first].owner)))) {
            irq_restore(flags);return -EINVAL;
        }
        if (!count) {first=h;start=res[h].start;}
        end=res[h].end;count++;
    }
    if (!count) {irq_restore(flags);return -EINVAL;}
    gen_t fresh=gen_alloc();
    if (!fresh) {irq_restore(flags);return -ENOSPC;}
    char owner[OWNER_BYTES];ksync_copy_text(owner,sizeof(owner),res[first].owner);
    for (unsigned i=0;i<3;i++) if (pieces[i]>=0) {
        unsigned h=(unsigned)pieces[i];res[h].state=RS_RELEASED;
        idle_proven[h]=false;takeover_owner[h][0]=0;takeover_revision[h]++;
    }
    ksync_copy_text(res_owner[first],OWNER_BYTES,owner);
    res[first]=(struct resource){RES_MMIO,start,end,res_owner[first],fresh,RS_CLAIMED,false};
    counters.releases+=count;counters.claims++;counters.live-=count-1;inventory_generation++;
    *handle=first;*generation=fresh;irq_restore(flags);return 0;
}
int registry_quarantine(int h, gen_t generation)
{
    uint32_t f = irq_save();
    if (!matches(h, generation) || res[h].state == RS_RELEASED) {
        irq_restore(f);
        return -EINVAL;
    }
    if (res[h].state != RS_QUARANTINED) {
        res[h].state = RS_QUARANTINED;
        inventory_generation++;
        idle_proven[h] = false;
        counters.quarantines++;
        irq_quarantine_claim(h, generation);
    }
    takeover_owner[h][0] = 0;
    takeover_revision[h]++;
    irq_restore(f);
    return 0;
}

int registry_offer_takeover(int h, gen_t generation, const char *successor,
                            registry_idle_proof_fn proof)
{
    if (!successor || !*successor || !proof || !(read_eflags() & 0x200)) return -EINVAL;
    uint32_t f = irq_save();
    if (!matches(h, generation) ||
        (res[h].type != RES_PORT && res[h].type != RES_MMIO) ||
        res[h].state == RS_RELEASED || res[h].state == RS_FIRMWARE ||
        res[h].state == RS_DISCOVERED) {
        irq_restore(f);
        return -EINVAL;
    }
    if (mmio_view_pins[h]) { irq_restore(f); return -EBUSY; }
    registry_quarantine(h, generation);
    uint32_t revision = takeover_revision[h];
    irq_restore(f);
    bool idle = proof(h, generation);
    f = irq_save();
    int e = -EINVAL;
    if (matches(h, generation) && res[h].state == RS_QUARANTINED &&
        takeover_revision[h] == revision) {
        e = idle ? 0 : -EFAULT;
        if (idle) { ksync_copy_text(takeover_owner[h], OWNER_BYTES, successor); inventory_generation++; }
    }
    irq_restore(f);
    return e;
}

static void release_failure(const struct resource *, int, gen_t, const char *, int);
static int quiesce_failure(int h, gen_t generation, int error)
{
    uint32_t f = irq_save();
    struct resource r = h >= 0 && (unsigned)h < nres ? res[h] :
        (struct resource){ .state = RS_RELEASED };
    irq_restore(f);
    release_failure(&r, h, generation, "quiesce", error);
    return error;
}

int registry_quiesce(int h, gen_t generation, registry_idle_proof_fn proof)
{
    if (!proof || !(read_eflags() & 0x200))
        return quiesce_failure(h, generation, -EINVAL);
    uint32_t f = irq_save();
    if (!matches(h, generation) || res[h].state != RS_ACTIVE) {
        irq_restore(f);
        return quiesce_failure(h, generation, -EINVAL);
    }
    if (mmio_view_pins[h]) {
        irq_restore(f);
        return quiesce_failure(h, generation, -EBUSY);
    }
    res[h].state = RS_QUIESCING;
    inventory_generation++;
    irq_restore(f);
    bool idle = proof(h, generation);
    f = irq_save();
    if (!matches(h, generation) || res[h].state != RS_QUIESCING) {
        irq_restore(f);
        return quiesce_failure(h, generation, -EINVAL);
    }
    if (!idle) {
        registry_quarantine(h, generation);
        irq_restore(f);
        return quiesce_failure(h, generation, -EFAULT);
    }
    idle_proven[h] = true;
    irq_restore(f);
    return 0;
}

/* Cancel a successful, non-destructive quiesce reservation. The owner has
 * retained its mappings and hardware lifetime; no release/takeover occurred. */
int registry_quiesce_cancel(int h, gen_t generation)
{
    uint32_t f=irq_save();
    int e=-EINVAL;
    if (matches(h,generation) && res[h].state==RS_QUIESCING && idle_proven[h] && !mmio_view_pins[h]) {
        res[h].state=RS_ACTIVE;
        idle_proven[h]=false;
        inventory_generation++;
        e=0;
    }
    irq_restore(f);
    return e;
}

/* Snapshot under exclusion; formatting/logging must not hold the IRQ lock. */
static void release_failure(const struct resource *r, int h, gen_t generation,
                            const char *operation, int error)
{
    klog("[registry] %s-failed owner=%s range=%u:%x-%x state=%d error=%d handle=%d generation=%u current_generation=%u",
         operation, r->owner ? r->owner : "unknown", r->type, r->start, r->end,
         (int)r->state, error, h, generation, r->generation);
}

int registry_release(int h, uint32_t generation)
{
    uint32_t f = irq_save();
    bool slot = h >= 0 && (unsigned)h < nres;
    if (!matches(h, generation) ||
        (res[h].state != RS_CLAIMED &&
         (res[h].state != RS_QUIESCING || !idle_proven[h])) ||
        mmio_view_pins[h] ||
        irq_claim_attached(h, generation)) {
        struct resource failed = slot ? res[h] : (struct resource){ .state = RS_RELEASED };
        irq_restore(f);
        release_failure(&failed, h, generation, "release", -EINVAL);
        return -EINVAL;
    }
    res[h].state = RS_RELEASED;
    inventory_generation++;
    idle_proven[h] = false;
    counters.releases++;
    counters.live--;
    irq_restore(f);
    return 0;
}

int registry_replace_mmio(int h, gen_t generation, uint32_t start, uint32_t end,
                          const char *successor, gen_t *next_generation)
{
    if (!successor || !*successor || !next_generation || end <= start || !(read_eflags() & 0x200))
        return -EINVAL;
    uint32_t f = irq_save();
    if (!matches(h, generation) || res[h].type != RES_MMIO || res[h].shareable ||
        res[h].state != RS_QUIESCING || !idle_proven[h]) {
        irq_restore(f);
        return -EINVAL;
    }
    if (mmio_view_pins[h]) { irq_restore(f); return -EBUSY; }
    for (unsigned i = 0; i < nres; i++) {
        if ((int)i != h && overlaps(&res[i], RES_MMIO, start, end)) {
            char wanted[OWNER_BYTES], held[OWNER_BYTES];
            ksync_copy_text(wanted, sizeof(wanted), successor);
            ksync_copy_text(held, sizeof(held), res[i].owner);
            counters.conflicts++;
            irq_restore(f);
            klog("[registry] conflict: %s wants %u:%x-%x held by %s reason=overlap",
                 wanted, (unsigned)RES_MMIO, start, end, held);
            return -EBUSY;
        }
    }
    gen_t next = gen_alloc();
    if (!next) { irq_restore(f); return -ENOSPC; }
    /* The successor may be the old slot's own bounded owner string. */
    char name[OWNER_BYTES];
    ksync_copy_text(name, sizeof(name), successor);
    ksync_copy_text(res_owner[h], OWNER_BYTES, name);
    res[h] = (struct resource){ RES_MMIO, start, end, res_owner[h], next, RS_CLAIMED, false };
    idle_proven[h] = false;
    takeover_owner[h][0] = 0;
    takeover_revision[h]++;
    counters.claims++;
    counters.releases++;
    inventory_generation++;
    *next_generation = next;
    irq_restore(f);
    return 0;
}

static bool mmio_view_matches(const struct registry_mmio_view *v)
{
    if (!v || !mmio_views || v->slot < 0 || (unsigned)v->slot >= MAX_RES) return false;
    const struct mmio_view_slot *s = &mmio_views[v->slot];
    return s->state != MMIO_VIEW_FREE && gen_matches(s->view.generation, v->generation) &&
        s->view.parent == v->parent && s->view.parent_generation == v->parent_generation &&
        s->view.start == v->start && s->view.end == v->end;
}

int registry_mmio_view_open(int parent, gen_t generation, uint32_t start, uint32_t end,
                            struct registry_mmio_view *out)
{
    if (!out || end <= start || !(read_eflags() & 0x200)) return -EINVAL;
    uint32_t f = irq_save();
    if (!mmio_views || !matches(parent, generation) || res[parent].type != RES_MMIO ||
        res[parent].shareable || res[parent].state != RS_ACTIVE ||
        start < res[parent].start || end > res[parent].end) {
        irq_restore(f);
        return -EINVAL;
    }
    unsigned slot = 0;
    while (slot < MAX_RES && mmio_views[slot].state != MMIO_VIEW_FREE) slot++;
    if (slot == MAX_RES) { irq_restore(f); return -ENOSPC; }
    gen_t next = gen_alloc();
    if (!next) { irq_restore(f); return -ENOSPC; }
    struct registry_mmio_view v = { (int)slot, next, parent, generation, start, end };
    mmio_views[slot].view = v;
    mmio_views[slot].state = MMIO_VIEW_LIVE;
    mmio_view_pins[parent]++;
    inventory_generation++;
    *out = v;
    irq_restore(f);
    return 0;
}

bool registry_mmio_view_valid(const struct registry_mmio_view *view)
{
    uint32_t f = irq_save();
    bool valid = mmio_view_matches(view) && mmio_views[view->slot].state == MMIO_VIEW_LIVE &&
        matches(view->parent, view->parent_generation) && res[view->parent].state == RS_ACTIVE;
    irq_restore(f);
    return valid;
}

int registry_mmio_view_close(const struct registry_mmio_view *view,
                             registry_mmio_view_proof_fn proof, void *ctx)
{
    if (!proof || !(read_eflags() & 0x200)) return -EINVAL;
    uint32_t f = irq_save();
    if (!mmio_view_matches(view)) { irq_restore(f); return -EINVAL; }
    struct registry_mmio_view v = *view; /* proof may change the caller's token */
    struct mmio_view_slot *s = &mmio_views[v.slot];
    if (s->state == MMIO_VIEW_DRAINING) { irq_restore(f); return -EBUSY; }
    s->state = MMIO_VIEW_DRAINING;
    inventory_generation++;
    irq_restore(f);
    bool idle = proof(ctx);
    f = irq_save();
    /* A pin forbids parent retirement/replacement; quarantine is allowed. */
    if (!mmio_view_matches(&v) || s->state != MMIO_VIEW_DRAINING ||
        !matches(v.parent, v.parent_generation)) { irq_restore(f); return -EINVAL; }
    int e = 0;
    if (idle) {
        s->state = MMIO_VIEW_FREE;
        mmio_view_pins[v.parent]--;
    } else {
        s->state = MMIO_VIEW_RETAINED;
        registry_quarantine(v.parent, v.parent_generation);
        e = -EFAULT;
    }
    inventory_generation++;
    irq_restore(f);
    return e;
}

unsigned registry_check_leaks(const char *owner)
{
    unsigned leaks = 0;
    if (!owner) return 0;
    for (unsigned i = 0; i < nres; i++) {
        uint32_t f = irq_save();
        struct resource r = res[i];
        char name[OWNER_BYTES];
        ksync_copy_text(name, sizeof(name), r.owner);
        bool leaked = same_owner(name, owner) &&
            (r.state == RS_CLAIMED || r.state == RS_ACTIVE || r.state == RS_QUIESCING);
        irq_restore(f);
        if (!leaked) continue;
        klog("[registry] leaked-claim owner=%s range=%u:%x-%x state=%d generation=%u",
             name, r.type, r.start, r.end, (int)r.state, r.generation);
        leaks++;
    }
    return leaks;
}

void registry_snapshot(struct registry_stats *out)
{
    uint32_t f = irq_save();
    *out = counters;
    irq_restore(f);
}

void registry_inventory(struct registry_inventory_copy *out)
{
    uint32_t f = irq_save();
    out->resource_count = nres;
    out->function_count = npci;
    out->truncated = inventory_truncated;
    out->generation = inventory_generation;
    if (nres) memcpy(out->resources, res, nres * sizeof(res[0]));
    if (npci) memcpy(out->functions, pci, npci * sizeof(pci[0]));
    irq_restore(f);
}

uint32_t registry_generation(void)
{
    uint32_t f = irq_save();
    uint32_t generation = inventory_generation;
    irq_restore(f);
    return generation;
}

unsigned registry_count(void) { return nres; }
const struct resource *registry_get(unsigned i) { return i < nres ? &res[i] : 0; }
unsigned pci_count(void) { return npci; }
const struct pci_func *pci_get(unsigned i) { return i < npci ? &pci[i] : 0; }

static int pci_index(const struct pci_func *f)
{
    if (!f) return -1;
    for (unsigned i = 0; i < npci; i++)
        if (pci[i].bus == f->bus && pci[i].dev == f->dev && pci[i].fn == f->fn) return (int)i;
    return -1;
}

bool pci_inventory_complete(void) { return !inventory_truncated; }

/* fx-pirq: the line PCI interrupt steering resolved for a function (Linux
 * dev->irq after pcibios_lookup_irq). Device Manager's view follows the
 * inventory generation. */
int registry_pci_set_irq_line(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t line)
{
    uint32_t f = irq_save();
    for (unsigned i = 0; i < npci; i++)
        if (pci[i].bus == bus && pci[i].dev == dev && pci[i].fn == fn && pci[i].vendor != 0xffff) {
            pci[i].irq_line = line;
            inventory_generation++;
            irq_restore(f);
            return 0;
        }
    irq_restore(f);
    return -ENOENT;
}

uint32_t pci_bar_bytes(const struct pci_func *f, unsigned bar)
{
    int i = pci_index(f);
    return i >= 0 && bar < PCI_BAR_SLOTS ? pci_bar_size[i][bar] : 0;
}

uint32_t pci_bar_flags(const struct pci_func *f, unsigned bar)
{
    int i = pci_index(f);
    return i >= 0 && bar < PCI_BAR_SLOTS ? pci_bar_flag[i][bar] : 0;
}

/* fx-cardbus (docs/design/pccard-cardbus.md 7): the functions of a
 * CardBus card come and go with the card. registry_pci_add publishes one
 * after the PC Card port assigned its BARs and interrupt line (Linux
 * drivers/pci/bus.c pci_bus_add_device); registry_pci_remove withdraws it
 * after its driver was told to stop (remove.c pci_stop_and_remove_bus_
 * device). A removed entry that is not the last becomes a tombstone (vendor
 * 0xffff matches no driver, Device Manager skips it) so the indexes other
 * owners hold stay valid; a later card reuses it. Each change moves the
 * inventory generation, which Device Manager's view follows. Hotplug
 * subscribers (the network layer, the NDIS host) learn of each change in
 * task context: an addition after the entry exists, a removal before the
 * entry goes, so a driver stops before its function disappears. */
#define PCI_HOTPLUG_MAX 4u
static registry_pci_hotplug_fn hotplug_fn[PCI_HOTPLUG_MAX];
int registry_pci_hotplug_register(registry_pci_hotplug_fn fn)
{
    for (unsigned i = 0; i < PCI_HOTPLUG_MAX; i++) if (hotplug_fn[i] == fn) return 0;
    for (unsigned i = 0; i < PCI_HOTPLUG_MAX; i++) if (!hotplug_fn[i]) { hotplug_fn[i] = fn; return 0; }
    return -ENOSPC;
}
static void hotplug_notify(const struct pci_func *f, bool added)
{
    for (unsigned i = 0; i < PCI_HOTPLUG_MAX; i++) if (hotplug_fn[i]) hotplug_fn[i](f, added);
}
int registry_pci_add(const struct pci_func *f, const uint32_t size[PCI_BAR_SLOTS], const uint32_t flags[PCI_BAR_SLOTS])
{
    if (!pci || !f || f->vendor == 0xffff) return -EINVAL;
    uint32_t irq = irq_save();
    unsigned slot = npci;
    for (unsigned i = 0; i < npci; i++) {
        if (pci[i].bus == f->bus && pci[i].dev == f->dev && pci[i].fn == f->fn && pci[i].vendor != 0xffff) { irq_restore(irq); return -EINVAL; }
        if (slot == npci && pci[i].vendor == 0xffff) slot = i;
    }
    if (slot == MAX_PCI) { inventory_truncated = true; irq_restore(irq); return -ENOSPC; }
    pci[slot] = *f;
    for (unsigned b = 0; b < PCI_BAR_SLOTS; b++) { pci_bar_size[slot][b] = size ? size[b] : 0; pci_bar_flag[slot][b] = flags ? flags[b] : 0; }
    if (slot == npci) npci++;
    inventory_generation++;
    irq_restore(irq);
    klog("[registry] pci-hotplug add %02x:%02x.%u %04x:%04x class %02x/%02x irq=%u slot=%u", f->bus, f->dev, f->fn,
         f->vendor, f->device, f->class_code, f->subclass, f->irq_line, slot);
    hotplug_notify(&pci[slot], true);
    return (int)slot;
}
int registry_pci_remove(uint8_t bus, uint8_t dev, uint8_t fn)
{
    if (!pci) return -ENOENT;
    for (unsigned i = 0; i < npci; i++) {
        if (pci[i].bus != bus || pci[i].dev != dev || pci[i].fn != fn || pci[i].vendor == 0xffff) continue;
        struct pci_func gone = pci[i];
        hotplug_notify(&gone, false);
        uint32_t irq = irq_save();
        memset(&pci[i], 0, sizeof(pci[i]));
        pci[i].vendor = pci[i].device = 0xffff;
        pci[i].bus = bus; pci[i].dev = dev; pci[i].fn = fn;
        memset(pci_bar_size[i], 0, sizeof(pci_bar_size[i]));
        memset(pci_bar_flag[i], 0, sizeof(pci_bar_flag[i]));
        while (npci && pci[npci - 1].vendor == 0xffff) npci--;
        inventory_generation++;
        irq_restore(irq);
        klog("[registry] pci-hotplug remove %02x:%02x.%u %04x:%04x", bus, dev, fn, gone.vendor, gone.device);
        return 0;
    }
    return -ENOENT;
}
void registry_pci_remove_bus(uint8_t first, uint8_t last)
{
    for (unsigned i = npci; pci && i--;)
        if (pci[i].bus >= first && pci[i].bus <= last && pci[i].vendor != 0xffff)
            (void)registry_pci_remove(pci[i].bus, pci[i].dev, pci[i].fn);
}
void registry_inventory_changed(void)
{
    uint32_t f = irq_save();
    inventory_generation++;
    irq_restore(f);
}

static uint32_t pci_read(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off)
{
    uint32_t f = irq_save();
    outl(0xCF8, 0x80000000u | ((uint32_t)bus << 16) | ((uint32_t)dev << 11) |
                ((uint32_t)fn << 8) | (off & 0xFC));
    uint32_t v = inl(0xCFC);
    irq_restore(f);
    return v;
}

/* fx-intelops round 2: the secondary bus number (config 19h) of
 * enumerated PCI-PCI bridge i (header type 1), as the enumeration above
 * reads it; -1 for another function. The ACPI device nodes bind the
 * children of a bridge's node to that bus (acpi/video.c fw_nodes_bind,
 * Linux drivers/acpi/glue.c acpi_pci_find_companion). */
int pci_bridge_secondary(unsigned i)
{
    if (i >= npci || (pci[i].header_type & 0x7f) != 1) return -1;
    return (int)((pci_read(pci[i].bus, pci[i].dev, pci[i].fn, 0x18) >> 8) & 0xFF);
}

/* Configuration mechanism #1 dword and word writes (PCI Local Bus 3.0
 * 3.2.2.3.2; a word at offset 2 of the dword is data port 0CFEh, as Linux
 * arch/x86/pci/direct.c pci_conf1_write does it); only pci_size_bars calls
 * them, with interrupts off. */
static void pci_write(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off, uint32_t v)
{
    outl(0xCF8, 0x80000000u | ((uint32_t)bus << 16) | ((uint32_t)dev << 11) | ((uint32_t)fn << 8) | (off & 0xFC));
    outl(0xCFC, v);
}
static void pci_write16(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off, uint16_t v)
{
    outl(0xCF8, 0x80000000u | ((uint32_t)bus << 16) | ((uint32_t)dev << 11) | ((uint32_t)fn << 8) | (off & 0xFC));
    cpu_outw((uint16_t)(0xCFC + (off & 2)), v);
}

/* drivers/pci/probe.c pci_size (Linux v6.1.100): the lowest set bit of the
 * significant bits the BAR answered with; 0 when nothing is decoded or the
 * answer is inconsistent with the base. */
static uint64_t bar_size(uint64_t base, uint64_t maxbase, uint64_t mask)
{
    uint64_t size = mask & maxbase;
    if (!size) return 0;
    size &= ~(size - 1);
    if (base == maxbase && ((base | (size - 1)) & mask) != mask) return 0;
    return size;
}

/* Linux v6.1.100 include/uapi/linux/pci_regs.h 109-119: the BAR masks. */
#define BAR_MEM_MASK 0xFFFFFFF0u        /* PCI_BASE_ADDRESS_MEM_MASK (~0x0fUL) */
#define BAR_IO_MASK 0xFFFFFFFCu         /* PCI_BASE_ADDRESS_IO_MASK (~0x03UL) */
#define BAR_ROM_MASK 0xFFFFF800u        /* PCI_ROM_ADDRESS_MASK (~0x7ffU) */
#define BAR_DECODE_ENABLE 0x0003u       /* PCI_COMMAND_DECODE_ENABLE: MEMORY | IO (probe.c 165) */

/* drivers/pci/probe.c decode_bar (v6.1.100 lines 133-163): the resource
 * flags of a BAR's low bits; 1M and unknown memory types are 32-bit. */
static uint32_t decode_bar(uint32_t bar)
{
    if (bar & 1u) return (bar & 3u) | PCI_RES_IO;
    uint32_t flags = (bar & 15u) | PCI_RES_MEM;
    if (flags & 8u) flags |= PCI_RES_PREFETCH;
    if ((bar & 6u) == 4u) flags |= PCI_RES_MEM_64;
    return flags;
}

/* drivers/pci/probe.c __pci_read_base (v6.1.100 lines 177-320), for one
 * BAR (rom false) or the expansion ROM (rom true, pci_bar_mem32 with
 * PCI_ROM_ADDRESS_MASK): with decode turned off around the sizing writes
 * unless the function is mmio_always_on (lines 187-195 and 250-251; a word
 * write of the command register, never its status half), the register
 * written with its value ORed with the mask (all ones for a BAR, 194-197),
 * read back and restored; all ones read back is no BAR (PCI_POSSIBLE_ERROR,
 * 205-213); a 64-bit memory BAR's upper dword sized the same way (240-248).
 * *size: pci_size (lines 111-131) of the answer, 0 when it cannot be sized
 * or when a 32-bit kernel cannot use it (264-281: a 64-bit BAR larger than
 * 4 GiB, or above 4 GiB: Linux marks it UNSET on a 32-bit bus address);
 * *flags: the resource flags Linux leaves (0 on failure, line 309).
 * Returns 1 for a 64-bit BAR (the next register was its upper half). */
static int pci_read_base(const struct pci_func *p, bool always_on, uint8_t pos, bool rom, uint32_t *size,
                         uint32_t *flags)
{
    uint32_t f = irq_save();             /* no log line, no interrupt while decode is off */
    uint16_t orig_cmd = 0;
    if (!always_on) {
        orig_cmd = (uint16_t)pci_read(p->bus, p->dev, p->fn, 0x04);
        if (orig_cmd & BAR_DECODE_ENABLE)
            pci_write16(p->bus, p->dev, p->fn, 0x04, (uint16_t)(orig_cmd & ~BAR_DECODE_ENABLE));
    }
    uint32_t mask = rom ? BAR_ROM_MASK : 0xFFFFFFFFu;
    uint32_t l = pci_read(p->bus, p->dev, p->fn, pos);
    pci_write(p->bus, p->dev, p->fn, pos, l | mask);
    uint32_t sz = pci_read(p->bus, p->dev, p->fn, pos);
    pci_write(p->bus, p->dev, p->fn, pos, l);
    if (sz == 0xFFFFFFFFu) sz = 0;
    if (l == 0xFFFFFFFFu) l = 0;
    uint64_t l64, sz64, mask64;
    uint32_t res_flags = *flags;         /* the ROM's flags come from pci_read_bases */
    if (!rom) {
        res_flags = decode_bar(l) | PCI_RES_SIZEALIGN;
        if (res_flags & PCI_RES_IO) {
            l64 = l & BAR_IO_MASK;
            sz64 = sz & BAR_IO_MASK;
            mask64 = BAR_IO_MASK & 0xFFFFu;       /* IO_SPACE_LIMIT of x86 */
        } else {
            l64 = l & BAR_MEM_MASK;
            sz64 = sz & BAR_MEM_MASK;
            mask64 = BAR_MEM_MASK;
        }
    } else {
        if (l & 1u) res_flags |= PCI_RES_ROM_ENABLE;
        l64 = l & BAR_ROM_MASK;
        sz64 = sz & BAR_ROM_MASK;
        mask64 = BAR_ROM_MASK;
    }
    uint32_t upper = 0;
    if (res_flags & PCI_RES_MEM_64) {
        uint8_t hi = (uint8_t)(pos + 4);
        upper = pci_read(p->bus, p->dev, p->fn, hi);
        pci_write(p->bus, p->dev, p->fn, hi, 0xFFFFFFFFu);
        uint32_t hsz = pci_read(p->bus, p->dev, p->fn, hi);
        pci_write(p->bus, p->dev, p->fn, hi, upper);
        l64 |= (uint64_t)upper << 32;
        sz64 |= (uint64_t)hsz << 32;
        mask64 |= 0xFFFFFFFF00000000ull;
    }
    if (!always_on && (orig_cmd & BAR_DECODE_ENABLE)) pci_write16(p->bus, p->dev, p->fn, 0x04, orig_cmd);
    irq_restore(f);
    uint64_t bytes = sz64 ? bar_size(l64, sz64, mask64) : 0;
    if (!bytes) res_flags = 0;           /* fail: (probe.c 254-262, 308-309) */
    else if ((res_flags & PCI_RES_MEM_64) && bytes > 0x100000000ull) {
        res_flags |= PCI_RES_UNSET | PCI_RES_DISABLED;   /* larger than 4 GiB (probe.c 265-273) */
        bytes = 0;
    } else if ((res_flags & PCI_RES_MEM_64) && upper) {
        res_flags |= PCI_RES_UNSET;      /* above 4 GiB on a 32-bit bus address (probe.c 275-281) */
        bytes = 0;
    }
    *size = bytes < 0x100000000ull ? (uint32_t)bytes : 0;
    *flags = res_flags;
    return (res_flags & PCI_RES_MEM_64) ? 1 : 0;
}

/* Linux arch/x86/pci/fixup.c 568-579 pci_invalid_bar (v6.1.100): devices
 * whose BARs are not compliant; pci_read_bases sizes none of them. */
static bool non_compliant_bars(const struct pci_func *p)
{
    static const uint16_t ids[] = { 0x2fc0, 0x6f60, 0x6fa0, 0x6fc0, 0xa1ec, 0xa1ed, 0xa26c, 0xa26d };
    if (p->vendor != 0x8086) return false;
    for (unsigned i = 0; i < ARRAY_SIZE(ids); i++) if (p->device == ids[i]) return true;
    return false;
}

/* fx-gpuplat round 5 (fx-nv30 amendment 7), round 6 (lead decision 1:
 * every device, exactly as Linux; gpu-platform-complete.md 16.1): each
 * function is sized once, here, as Linux v6.1.100 drivers/pci/probe.c
 * pci_setup_device (1821-1985) calls pci_read_bases (322-345): a normal
 * header six BARs and the ROM at 30h (1898-1902; not a function whose class
 * says PCI-PCI bridge, 1899-1900, which Linux ignores), a PCI-PCI bridge two
 * BARs and the ROM at 38h (1950-1958), a CardBus bridge one BAR (1968-1972,
 * only with the CardBus class); none for a non-compliant device (326-327).
 * mmio_always_on: a host bridge (drivers/pci/quirks.c 197-208
 * quirk_mmio_always_on, an early class fixup that runs before the sizing,
 * probe.c 1874-1875). It is also how Windows 98's PCI bus enumerator learns
 * each device's resource requirements for the Configuration Manager
 * (Windows 98 Resource Kit ch. 28, "Configuration Manager"). */
static void pci_size_bars(const struct pci_func *p, uint32_t size[PCI_BAR_SLOTS], uint32_t flags[PCI_BAR_SLOTS])
{
    uint8_t type = p->header_type & 0x7F;
    uint16_t class16 = (uint16_t)(p->class_code << 8 | p->subclass);
    unsigned howmany;
    uint8_t rom;
    if (type == 0 && class16 != 0x0604) { howmany = 6; rom = 0x30; }
    else if (type == 1) { howmany = 2; rom = 0x38; }
    else if (type == 2 && class16 == 0x0607) { howmany = 1; rom = 0; }
    else return;
    if (non_compliant_bars(p)) return;
    bool always_on = class16 == 0x0600;
    for (unsigned pos = 0; pos < howmany; pos++) {
        flags[pos] = 0;
        pos += (unsigned)pci_read_base(p, always_on, (uint8_t)(0x10 + (pos << 2)), false, &size[pos], &flags[pos]);
    }
    if (rom) {
        flags[PCI_BAR_ROM] = PCI_RES_MEM | PCI_RES_PREFETCH | PCI_RES_READONLY | PCI_RES_SIZEALIGN;
        (void)pci_read_base(p, always_on, rom, true, &size[PCI_BAR_ROM], &flags[PCI_BAR_ROM]);
    }
}

bool registry_smi_snapshot(struct registry_smi *out)
{
    memset(out,0,sizeof(*out));
    if (!((g_boot.pci_bios & 1) && ((g_boot.pci_bios >> 8) & 1))) return false;
    out->lpc_id=pci_read(0,31,0,0);
    /* The mobile map is qualified by 290716-001, not by a generic Intel ID. */
    if (out->lpc_id!=0x248c8086u || (pci_read(0,31,0,8)>>16)!=0x0601) return false;
    out->supported=true;
    out->pmbase_raw=pci_read(0,31,0,0x40);
    out->base=out->pmbase_raw & 0xff80;
    out->acpi_cntl=pci_read(0,31,0,0x44) & 0xff;
    out->gen_pmcon1=pci_read(0,31,0,0xa0) & 0xffff;
    static const uint32_t usb_ids[3]={0x24828086,0x24848086,0x24878086};
    for (unsigned i=0;i<3;i++) {
        if (pci_read(0,29,i,0)!=usb_ids[i] || (pci_read(0,29,i,8)>>8)!=0x0c0300) continue;
        out->usb_present|=1u<<i;
        out->usb_legkey[i]=pci_read(0,29,i,0xc0) & 0xffff;
    }
    /* Never enable decode, repair a base, or read an unqualified I/O range. */
    if (!out->base || (out->pmbase_raw & 0xffff007fu)!=1 || !(out->acpi_cntl & 0x10)) return false;
    out->decoded=true;
    out->pm1_sts=cpu_inw(out->base);
    out->pm1_en=cpu_inw(out->base+2);
    out->pm1_cnt=cpu_inw(out->base+4);
    out->gpe0_sts=cpu_inw(out->base+0x28);
    out->gpe0_en=cpu_inw(out->base+0x2a);
    out->smi_en=inl(out->base+0x30);
    out->smi_sts=inl(out->base+0x34);
    out->tco1_sts=cpu_inw(out->base+0x64);
    return true;
}

static void pci_scan(void)
{
    /* Bus 0 and firmware-configured secondary buses of PCI-PCI bridges.
     * fx-ndis round 17: and the CardBus bus of each PCI-to-CardBus bridge
     * (header type 2, class 06/07) whose CardBus bus number firmware set:
     * a CardBus card's functions are PCI functions on that bus (Windows 98
     * Resource Kit ch. 24/30: "CardBus brings ... the benefits of the PCI
     * bus to the PC Card format"; Linux include/uapi/linux/pci_regs.h
     * PCI_CB_PRIMARY_BUS 0x18, PCI_CB_CARD_BUS 0x19, PCI_CB_SUBORDINATE_BUS
     * 0x1a). Their interrupt is the bridge's: the card's CINT# reaches the
     * host through the bridge, so the inventory gives them the bridge's
     * line (pci_irq_routed qualifies the bridge's route). */
    uint8_t buses[8] = { 0 };
    int cardbus_parent[8] = { -1, -1, -1, -1, -1, -1, -1, -1 };
    unsigned nb = 1;
    for (unsigned bi = 0; bi < nb; bi++) {
        uint8_t bus = buses[bi];
        for (uint8_t dev = 0; dev < 32; dev++) {
            uint32_t id0 = pci_read(bus, dev, 0, 0);
            if ((id0 & 0xFFFF) == 0xFFFF)
                continue;
            uint8_t ht0 = (pci_read(bus, dev, 0, 0x0C) >> 16) & 0xFF;
            uint8_t nfn = (ht0 & 0x80) ? 8 : 1;
            for (uint8_t fn = 0; fn < nfn; fn++) {
                uint32_t id = pci_read(bus, dev, fn, 0);
                if ((id & 0xFFFF) == 0xFFFF) continue;
                if (npci == MAX_PCI) { inventory_truncated = true; continue; }
                struct pci_func *p = &pci[npci++];
                memset(p, 0, sizeof(*p));
                p->bus = bus; p->dev = dev; p->fn = fn;
                p->vendor = id & 0xFFFF;
                p->device = id >> 16;
                uint32_t cr = pci_read(bus, dev, fn, 0x08);
                p->revision = cr & 0xFF;
                p->prog_if = (cr >> 8) & 0xFF;
                p->subclass = (cr >> 16) & 0xFF;
                p->class_code = cr >> 24;
                p->header_type = (pci_read(bus, dev, fn, 0x0C) >> 16) & 0xFF;
                p->command = pci_read(bus, dev, fn, 0x04) & 0xFFFF;
                /* Round 6: every header type, as Linux (pci_size_bars). The
                 * inventory's bar[] values stay those of type-0 functions. */
                if ((p->header_type & 0x7F) == 0)
                    for (int b = 0; b < 6; b++)
                        p->bar[b] = pci_read(bus, dev, fn, 0x10 + b * 4);
                pci_size_bars(p, pci_bar_size[p - pci], pci_bar_flag[p - pci]);
                for (int b = 0; b < 6; b++) pci_bars_sized += pci_bar_size[p - pci][b] != 0;
                pci_roms_sized += pci_bar_size[p - pci][PCI_BAR_ROM] != 0;
                /* fx-pirq: the interrupt pin and line of every header type,
                 * as Linux v6.12 drivers/pci/probe.c pci_setup_device calls
                 * pci_read_irq for a normal function, a PCI-PCI bridge and
                 * a CardBus bridge (3Ch/3Dh in all three layouts). A
                 * CardBus bridge's pin was never read, so its line was 0
                 * and yenta had "no PCI interrupts" on every machine. */
                if ((p->header_type & 0x7F) <= 2) {
                    uint32_t il = pci_read(bus, dev, fn, 0x3C);
                    p->irq_line = il & 0xFF;
                    p->irq_pin = (il >> 8) & 0xFF;
                }
                if ((p->header_type & 0x7F) == 0) {
                    uint32_t ss = pci_read(bus, dev, fn, 0x2C);
                    p->sub_vendor = ss & 0xFFFF;
                    p->sub_device = ss >> 16;
                    /* fx-ndis round 17: a function on a CardBus card's bus
                     * signals through the bridge's routed line. */
                    if (cardbus_parent[bi] >= 0 && p->irq_pin) p->irq_line = pci[cardbus_parent[bi]].irq_line;
                } else if ((p->header_type & 0x7F) == 2 && p->class_code == 6 && p->subclass == 7) {
                    /* PCI_CB_SUBSYSTEM_VENDOR_ID 0x40; the interrupt line
                     * and pin were read above for every header type. */
                    uint32_t ss = pci_read(bus, dev, fn, 0x40);
                    p->sub_vendor = ss & 0xFFFF;
                    p->sub_device = ss >> 16;
                    uint32_t numbers = pci_read(bus, dev, fn, 0x18);
                    uint8_t card = (numbers >> 8) & 0xFF;
                    bool seen = false;
                    for (unsigned k = 0; k < nb; k++)
                        if (buses[k] == card)
                            seen = true;
                    if (card && card > bus && (numbers & 0xFF) == bus && !seen) {
                        if (nb < ARRAY_SIZE(buses)) { cardbus_parent[nb] = (int)(p - pci); buses[nb++] = card; }
                        else inventory_truncated = true;
                    }
                } else if ((p->header_type & 0x7F) == 1) {
                    uint8_t sec = (pci_read(bus, dev, fn, 0x18) >> 8) & 0xFF;
                    bool seen = false;
                    for (unsigned k = 0; k < nb; k++)
                        if (buses[k] == sec)
                            seen = true;
                    if (sec && !seen) {
                        if (nb < ARRAY_SIZE(buses)) buses[nb++] = sec;
                        else inventory_truncated = true;
                    }
                }
            }
        }
    }
}

/* 8237 pair: mask every channel except the cascade (4) so no inherited
 * firmware programming can transfer; port 0Ah masks 0-3, D4h masks 4-7. */
static void dma_init(void)
{
    static const uint8_t ch[] = { 0, 1, 2, 3, 5, 6, 7 };
    for (unsigned i = 0; i < ARRAY_SIZE(ch); i++) {
        if (ch[i] < 4)
            outb(0x0A, 0x04 | ch[i]);
        else
            outb(0xD4, 0x04 | (ch[i] - 4));
    }
}

__attribute__((no_stack_protector)) void registry_init(void)
{
    stackprot_init();                 /* before any scheduler/task stack exists */
    dma_init();
    nres = 0;
    memset(mmio_view_pins, 0, sizeof(mmio_view_pins));
    if (mmio_views) memset(mmio_views, 0, sizeof(*mmio_views) * MAX_RES);
    npci = 0;
    pci_bars_sized = 0;
    pci_roms_sized = 0;
    memset(pci_bar_size, 0, sizeof(pci_bar_size));
    memset(pci_bar_flag, 0, sizeof(pci_bar_flag));
    inventory_truncated = false;
    memset(&counters, 0, sizeof(counters));
    if (!res) return;
    static const struct { uint32_t s, e; const char *o; } legacy[] = {
        { 0x20, 0x22, "pic" }, { 0xA0, 0xA2, "pic" },
        { 0x40, 0x44, "timer" }, { 0x61, 0x62, "timer/speaker" },
        { 0x70, 0x72, "rtc" }, { 0x92, 0x93, "platform-a20" },
        { 0x60, 0x61, "input" }, { 0x64, 0x65, "input" },
        { 0x00, 0x20, "dma" }, { 0x80, 0x90, "dma-page" }, { 0xC0, 0xE0, "dma" },
        { 0xCF8, 0xD00, "pci" },
    };
    for (unsigned i = 0; i < ARRAY_SIZE(legacy); i++) {
        claim(RES_PORT, legacy[i].s, legacy[i].e, legacy[i].o, false, RS_FIRMWARE);
    }
    registry_claim(RES_IRQ, 0, 1, "timer", false);
    registry_claim(RES_IRQ, 2, 3, "pic-cascade", false);
    registry_claim(RES_DMA, 4, 5, "dma-cascade", false);
    if (g_boot.uart_base)
        registry_claim(RES_PORT, g_boot.uart_base, g_boot.uart_base + 8, "uart", false);
    /* UART has an exclusive legacy IRQ handler; PCI INTx must not replace it. */
    if (g_boot.uart_base == 0x3F8 || g_boot.uart_base == 0x3E8)
        registry_claim(RES_IRQ, 4, 5, "uart", false);
    else if (g_boot.uart_base == 0x2F8 || g_boot.uart_base == 0x2E8)
        registry_claim(RES_IRQ, 3, 4, "uart", false);
    if (g_boot.fb_phys && !(g_boot.flags & CBI_F_TEXT_MODE))
        claim(RES_MMIO, g_boot.fb_phys, g_boot.fb_phys + g_boot.fb_pitch * g_boot.fb_height,
              "boot-framebuffer", false, RS_FIRMWARE);
    /* PCI BIOS reported configuration mechanism #1 (AL bit 0). */
    if ((g_boot.pci_bios & 1) && ((g_boot.pci_bios >> 8) & 1))
        pci_scan();
    klog("[registry] %u reservations, %u PCI functions, %u BARs sized, %u ROMs sized", nres, npci, pci_bars_sized,
         pci_roms_sized);
}

/* PCI 3.0 2.2.6 / ICH3-M 5.7.4.7-9: each level INTx member clears its
 * device-local source before trap.c's single EOI, with IF clear. A bounded
 * pass needs no PIC mask write. Only deferral/quarantine masks before EOI;
 * a healthy worker continuation unmasks once afterwards (usb-contract.md).
 *
 * fx-irqchain (docs/design/irq-continuations.md). A pass that cannot finish
 * in the interrupt masks the line and hands the rest to the thread, as a
 * Linux threaded handler on a oneshot line: every action of a shared line
 * runs (kernel/irq/handle.c v6.12 __handle_irq_event_percpu,
 * for_each_action_of_desc), the thread is asked for with a bit that is
 * either set now or was already set (__irq_wake_thread: test_and_set_bit
 * (IRQTF_RUNTHREAD), then wake_up_process; no failure path), the line stays
 * masked while a thread owes its turn (kernel/irq/chip.c cond_unmask_irq:
 * !desc->threads_oneshot) and the thread unmasks when it is done
 * (kernel/irq/manage.c irq_finalize_oneshot -> unmask_threaded_irq). A line
 * is disabled only by the unhandled-interrupt detector (kernel/irq/
 * spurious.c note_interrupt), never because the deferral ran out of room;
 * Windows queues the device's own DPC object, refused only when it is
 * already queued (KeInsertQueueDpc, WdfDpcEnqueue). The continuation was a
 * work-ring entry here, and a ring holding 64 other entries quarantined the
 * line and every member's lease (a USB controller, the NIC and the audio
 * device on it, until the next boot). It is one latch per line (work.h
 * kwork_latch_raise): chain_latch[irq] carries chain_resume. The detached
 * members' report, also a ring entry whose refusal waited for a pass that an
 * idle line never makes, is detach_latch[irq]. Quarantine of a line remains
 * for a corrupt member record (chain_service).
 *
 * Round 2 (lead decision 1): the stuck-line detector is Linux's, exactly
 * (kernel/irq/spurious.c v6.12). chain_note is note_interrupt: the deferred
 * judgement of a pass that only woke a thread (SPURIOUS_DEFERRED,
 * threads_handled), the unhandled count restarted after HZ/10 without an
 * unhandled interrupt, the window of 100,000 interrupts counted from the
 * first unhandled one, the line disabled above 99,900 unhandled.
 * chain_disable is its "Now kill the IRQ" branch (IRQS_SPURIOUS_DISABLED,
 * irq_disable, mod_timer(&poll_spurious_irq_timer, jiffies +
 * POLL_SPURIOUS_IRQ_INTERVAL)); chain_poll_work is poll_spurious_irqs
 * (every HZ/10, for each disabled line: local_irq_disable(); try_one_irq
 * (desc, true); local_irq_enable()), whose pass runs every action through
 * the interrupt's own path (handle_irq_event) and is not judged
 * (note_interrupt: IRQS_POLL_INPROGRESS). A disabled line keeps its members
 * and their leases. It replaces 1000 consecutive unclaimed passes, which
 * masked the line for the boot and quarantined every member's lease. */
struct irq_member {
    irq_chain_handler_t handler;
    char owner[OWNER_BYTES];            /* copy, KM10.7.1 rule 1 */
    int handle;
    gen_t generation;
    struct irq_budget budget;
    uint32_t pending_token, thread_token;
};
struct irq_chain {
    struct irq_member members[IRQ_CHAIN_MAX];
    struct irq_chain_stats stats;
    unsigned next;
    bool servicing, claimed, pending, report, masked, budget_smi;
    /* Round 2, Linux spurious.c: polling is IRQS_POLL_INPROGRESS for the
     * current pass; spurious_deferred and threads_handled_last are
     * desc->threads_handled_last (its SPURIOUS_DEFERRED bit and its count,
     * here stats.async_handled); last_unhandled is desc->last_unhandled in
     * ticks; tripped is irqs_unhandled when the line was disabled, and
     * report_poll says that the pending report is that trip's (the line may
     * be enabled again by irq_chain_add before the worker writes it). */
    bool polling, spurious_deferred, report_poll;
    uint64_t threads_handled_last, last_unhandled;
    unsigned tripped;
    int executing_slot;
    char budget_owner[32];
    char detached[IRQ_CHAIN_MAX][32];
    uint64_t budget_us, budget_work_us;
    uint32_t budget_site;
};
static struct irq_chain *chains;
/* fx-irqchain: the line's continuation and its detach report (header above).
 * Static storage; the callbacks are set by irq_chain_add at the line's first
 * member, before its handler is published. A static initialiser would make
 * every unit that includes this file link the whole chain through these two
 * arrays. Both are raised only for a line that has, or had, a member. */
static struct kwork_latch chain_latch[16], detach_latch[16];
static void chain_resume(void *arg);
static void chain_detached_report(void *arg);
/* Round 2: the poll of disabled lines (poll_spurious_irqs). One timer for
 * every line, as Linux's poll_spurious_irq_timer; its callback (the timer
 * service, which may not yield) raises the latch whose turn makes the
 * passes. The latch gets its callback when the first line is disabled. */
static struct ktimer chain_poll_timer;
static uint32_t chain_poll_generation;
static struct kwork_latch chain_poll_latch;
int registry_buffers_reserve(void)
{
    if (res) return 0;
    struct registry_buffers {
        struct resource resources[MAX_RES];
        struct pci_func functions[MAX_PCI];
        struct irq_chain irq[16];
        struct mmio_view_slot views[MAX_RES];
    };
    struct registry_buffers *storage=kpages_alloc(sizeof(*storage));
    if (!storage) return -ENOMEM;
    res=storage->resources;pci=storage->functions;chains=storage->irq;
    mmio_views=storage->views;
    return 0;
}

bool irq_chain_pending(unsigned irq,int handle,gen_t generation,uint32_t token)
{
    if (!chains) return false;
    if(irq>=16 || !token) return false;
    struct irq_chain *c=&chains[irq];
    if(!c->servicing || c->executing_slot<0 || c->executing_slot>=(int)IRQ_CHAIN_MAX) return false;
    struct irq_member *m=&c->members[c->executing_slot];
    if(!m->handler || m->handle!=handle || !gen_matches(m->generation,generation) ||
       !registry_valid(handle,generation) || (m->pending_token && m->pending_token!=token)) return false;
    m->pending_token=token; c->pending=true; return true;
}

bool irq_chain_resolve_pending(unsigned irq,int handle,gen_t generation,uint32_t token,bool recognized)
{
    if (!chains) return false;
    if(irq>=16 || !token) return false;
    uint32_t f=irq_save();
    struct irq_chain *c=&chains[irq];
    for(unsigned i=0;i<IRQ_CHAIN_MAX;i++) {
        struct irq_member *m=&c->members[i];
        if(!m->handler || m->handle!=handle || !gen_matches(m->generation,generation) ||
           m->pending_token!=token || !registry_valid(handle,generation)) continue;
        m->pending_token=0;
        if(recognized) c->stats.async_handled++;
        else c->stats.async_unclaimed++;
        irq_restore(f); return true;
    }
    irq_restore(f); return false;
}

static bool irq_line_accepts_peer(unsigned irq)
{
    if (!chains) return false;
    /* A retained member is not exclusive ownership of a still-used line.
     * Do not resurrect an empty/unsafe line or the quarantined owner. */
    return irq<16 && chains[irq].stats.participants && !chains[irq].stats.quarantined;
}

static bool irq_claim_attached(int h, gen_t generation)
{
    if (!chains) return false;
    if (res[h].type != RES_IRQ)
        return false;
    struct irq_chain *c = &chains[res[h].start];
    for (unsigned i = 0; i < IRQ_CHAIN_MAX; i++)
        if (c->members[i].handler && c->members[i].handle == h &&
            gen_matches(c->members[i].generation, generation))
            return true;
    return false;
}

static bool same_owner(const char *a, const char *b)
{
    if (!a || !b) return false;
    /* Both sides through the stored form, so a name longer than a copy
     * compares equal to its own truncated copy. */
    char x[OWNER_BYTES], y[OWNER_BYTES];
    ksync_copy_text(x, sizeof(x), a);
    ksync_copy_text(y, sizeof(y), b);
    return strncmp(x, y, OWNER_BYTES) == 0;
}

static void chain_mask(unsigned irq)
{
    if (!chains) return;
    struct irq_chain *c = &chains[irq];
    if (!c->masked) {
        pic_mask(irq);
        c->masked = true;
    }
}

static bool chain_threads_pending(const struct irq_chain *c)
{
    for (unsigned i = 0; i < IRQ_CHAIN_MAX; i++)
        if (c->members[i].handler && c->members[i].thread_token) return true;
    return false;
}
static void chain_thread_rearm(unsigned irq)
{
    struct irq_chain *c = &chains[irq];
    /* A disabled line stays masked (Linux kernel/irq/manage.c
     * irq_finalize_oneshot: !irqd_irq_disabled(&desc->irq_data)). */
    if (!c->servicing && !c->stats.deferred && !c->stats.quarantined && !c->stats.disabled &&
        c->stats.participants && c->masked && !chain_threads_pending(c)) {
        pic_unmask(irq);
        c->masked = false;
    }
}
bool irq_chain_thread_hold(unsigned irq, const char *owner, uint32_t token)
{
    if (!chains || irq >= 16 || !owner || !token) return false;
    struct irq_chain *c = &chains[irq];
    if (!c->servicing || c->executing_slot < 0 || c->executing_slot >= (int)IRQ_CHAIN_MAX ||
        c->stats.quarantined) return false;
    struct irq_member *m = &c->members[c->executing_slot];
    if (!m->handler || !same_owner(m->owner, owner) || !registry_valid(m->handle, m->generation) ||
        (m->thread_token && m->thread_token != token)) return false;
    m->thread_token = token;
    c->pending = true;
    chain_mask(irq); /* before trap.c sends EOI */
    return true;
}
bool irq_chain_thread_complete(unsigned irq, const char *owner, uint32_t token, bool recognized)
{
    if (!chains || irq >= 16 || !owner || !token) return false;
    uint32_t f = irq_save();
    struct irq_chain *c = &chains[irq];
    for (unsigned i = 0; i < IRQ_CHAIN_MAX; i++) {
        struct irq_member *m = &c->members[i];
        if (!m->handler || !same_owner(m->owner, owner) || m->thread_token != token) continue;
        m->thread_token = 0;
        if (recognized) c->stats.async_handled++; else c->stats.async_unclaimed++;
        chain_thread_rearm(irq);
        irq_restore(f);
        return true;
    }
    irq_restore(f);
    return false;
}

static void chain_detached_report(void *arg)
{
    if (!chains) return;
    unsigned irq = (unsigned)(uintptr_t)arg;
    struct irq_chain *c = &chains[irq];
    for (unsigned i = 0; i < IRQ_CHAIN_MAX; i++) {
        char owner[32];
        uint32_t f = irq_save();
        memcpy(owner, c->detached[i], sizeof(owner));
        c->detached[i][0] = 0;
        irq_restore(f);
        if (!owner[0]) continue;
        klog("[irq] member_detached irq=%u owner=%s", irq, owner);
        if (c->stats.quarantined)
            klog("[irq] quarantined irq=%u owner=%s unclaimed=%u window=%u mode=%s", irq,
                 owner, c->stats.irqs_unhandled, c->stats.irq_count, "masked");
    }
}

static void chain_detach(unsigned irq, unsigned slot)
{
    if (!chains) return;
    struct irq_chain *c = &chains[irq];
    struct irq_member *m = &c->members[slot];
    if (!m->handler) return;
    unsigned k = 0;
    for (; k < sizeof(c->detached[slot]) - 1 && m->owner[k]; k++)
        c->detached[slot][k] = m->owner[k];
    c->detached[slot][k] = 0;
    /* IRQ removal only unpublishes. A later thread-context add initializes
     * the complete slot, including its strike history. */
    m->handler = 0;
    m->owner[0] = 0;
    c->stats.participants--;
    /* Reporting never changes the PIC transaction. The request is the
     * line's latch (fx-irqchain): any context, never refused, no slot taken
     * from the pass's own continuation; the name is the level it reads. */
    kwork_latch_raise(&detach_latch[irq]);
}

static void chain_quarantine(unsigned irq)
{
    if (!chains) return;
    struct irq_chain *c = &chains[irq];
    chain_mask(irq);
    if (c->stats.quarantined)
        return;
    c->stats.quarantined = true;
    c->stats.quarantines++;
    c->report = true;
    for (unsigned i = 0; i < IRQ_CHAIN_MAX; i++) {
        struct irq_member *m = &c->members[i];
        if (m->handler)
            registry_quarantine(m->handle, m->generation);
    }
}

static void irq_quarantine_claim(int h, gen_t generation)
{
    if (!chains) return;
    if (res[h].type != RES_IRQ) return;
    unsigned irq = res[h].start;
    struct irq_chain *c = &chains[irq];
    for (unsigned i = 0; i < IRQ_CHAIN_MAX; i++)
        if (c->members[i].handler && c->members[i].handle == h &&
            gen_matches(c->members[i].generation, generation))
            chain_detach(irq, i);
}

static void chain_service(unsigned irq, bool hard_irq)
{
    if (!chains) return;
    struct irq_chain *c = &chains[irq];
    struct irq_stamp start = irq_budget_stamp();
    c->servicing = true;
    while (c->next < IRQ_CHAIN_MAX && !c->stats.quarantined) {
        unsigned slot = c->next++;
        struct irq_member *m = &c->members[slot];
        if (!m->handler)
            continue;
        if (!matches(m->handle, m->generation) || res[m->handle].state == RS_RELEASED ||
            res[m->handle].state == RS_QUARANTINED) {
            chain_detach(irq, slot);
            continue;
        }
        const struct resource *r = &res[m->handle];
        if (r->type != RES_IRQ || r->start != irq || r->end != irq + 1 || !r->shareable ||
            !same_owner(r->owner, m->owner) || (r->state != RS_ACTIVE && r->state != RS_QUIESCING)) {
            chain_quarantine(irq);
            break;
        }
        /* A callback may quarantine its own lease and clear this slot. */
        struct irq_member member = *m;
        struct irq_stamp member_start = irq_budget_stamp();
        if (crit_owner) crit_owner(member.owner, (uint32_t)(uintptr_t)member.handler);
        uint32_t before = read_eflags();
        c->executing_slot=(int)slot;
        if (member.handler(irq, member.owner))
            c->claimed = true;
        c->executing_slot=-1;
        if ((read_eflags() ^ before) & 0x200)
            panic("irq: handler changed IF irq=%u owner=%s", irq, member.owner);
        struct irq_elapsed duration = irq_budget_elapsed(member_start);
        /* fx-vmshake (lead, 2026-12-23): under a hypervisor every register
         * access of an emulated device exits to the host and that time lands
         * here. VMware Workstation's ES1371 took 177-785 us per interrupt with
         * no device fault; the third overrun quarantined its claim, the audio
         * stopped for the session and its stop could not be proved at Shut
         * Down, so the guest never powered off. Windows 98 and Linux never
         * disable a device for interrupt latency (net.c already keeps a slow
         * NIC since img34). The overrun is still recorded below; only
         * hardware applies the three-strike quarantine. */
        if (hard_irq && m->handler && irq_budget_fault(&m->budget, duration, CRIT_BUDGET_US) &&
            !(irq_budget_virtualized && irq_budget_virtualized()))
            registry_quarantine(member.handle, member.generation);
        struct irq_elapsed elapsed = irq_budget_elapsed(start);
        if (hard_irq && elapsed.us >= CRIT_BUDGET_US) {
            c->stats.budget_violations++;
            uint64_t us = elapsed.us;
            if (us > c->stats.max_service_us)
                c->stats.max_service_us = us;
            c->budget_us = us; c->budget_work_us = elapsed.work_us;
            c->budget_site = (uint32_t)(uintptr_t)member.handler;
            c->budget_smi = elapsed.smi_attributed;
            if (c->budget_smi) c->stats.smi_attributed++;
            unsigned k = 0;
            for (; k < sizeof(c->budget_owner) - 1 && member.owner[k]; k++)
                c->budget_owner[k] = member.owner[k];
            c->budget_owner[k] = 0;
            break;                      /* finish the pass after EOI, in thread context */
        }
        if (!hard_irq)
            kwork_yield();               /* each participant is independently bounded */
    }
    c->servicing = false;
}

static void chain_poll_tick(void *owner, uint32_t generation, unsigned kind);
/* Linux note_interrupt's "Now kill the IRQ" (header above). IRQs off. The
 * members stay attached; the report and the first poll are the worker's. */
static void chain_disable(unsigned irq)
{
    struct irq_chain *c = &chains[irq];
    chain_mask(irq);
    c->stats.disabled = true;
    c->stats.disables++;
    c->tripped = c->stats.irqs_unhandled;
    c->report = true;
    c->report_poll = true;
    if (!chain_poll_generation) chain_poll_generation = 1;
    ktimer_arm(&chain_poll_timer, deadline_after_ms(IRQ_CHAIN_POLL_MS), 0, &chain_poll_timer,
               &chain_poll_generation, chain_poll_tick);
}

/* Linux v6.12 kernel/irq/spurious.c note_interrupt, line for line. The
 * pass's result is the OR of its members' answers: claimed is IRQ_HANDLED,
 * pending (a member published an asynchronous delivery or a thread hold) is
 * IRQ_WAKE_THREAD, and stats.async_handled is desc->threads_handled (a
 * delivery or thread completed as recognised). IRQs off. */
static void chain_note(unsigned irq)
{
    struct irq_chain *c = &chains[irq];
    if (c->polling) return;             /* IRQS_POLL_INPROGRESS: a poll pass is not judged */
    bool handled = c->claimed;
    if (c->pending) {                   /* action_ret & IRQ_WAKE_THREAD */
        if (!handled) {                 /* action_ret == IRQ_WAKE_THREAD */
            /* "in case a thread is woken, we just note the fact and defer
             * the analysis to the next hardware interrupt" */
            if (!c->spurious_deferred) { c->spurious_deferred = true; return; }
            /* "Check whether one of the threaded handlers returned
             * IRQ_HANDLED since the last interrupt happened"; the deferred
             * bit stays set for the current interrupt. */
            if (c->stats.async_handled != c->threads_handled_last) {
                handled = true;
                c->threads_handled_last = c->stats.async_handled;
            }
        } else c->spurious_deferred = false;   /* a primary handler handled it */
    }
    if (!handled) {
        /* "If we are seeing only the odd spurious IRQ caused by bus
         * asynchronicity then don't eventually trigger an error, otherwise
         * the counter becomes a doomsday timer for otherwise working
         * systems": time_after(jiffies, desc->last_unhandled + HZ/10). */
        uint64_t now = deadline_after_ms(0);
        if ((int64_t)(now - (c->last_unhandled + IRQ_CHAIN_GAP_MS)) > 0) c->stats.irqs_unhandled = 1;
        else c->stats.irqs_unhandled++;
        c->last_unhandled = now;
    }
    if (!c->stats.irqs_unhandled) return;
    /* "Now getting into unhandled irq detection" */
    if (++c->stats.irq_count < IRQ_CHAIN_WINDOW) return;
    c->stats.irq_count = 0;
    if (c->stats.irqs_unhandled > IRQ_CHAIN_UNHANDLED) chain_disable(irq);   /* "The interrupt is stuck" */
    c->stats.irqs_unhandled = 0;
}

static void chain_finish(unsigned irq)
{
    if (!chains) return;
    struct irq_chain *c = &chains[irq];
    if (c->polling) {                   /* a poll has its own count */
        if (c->claimed) c->stats.poll_handled++;
    } else if (c->pending) {
        c->stats.pending_passes++;
        if (c->claimed) c->stats.handled++;
    } else if (c->claimed) c->stats.handled++;
    else c->stats.unclaimed++;
    chain_note(irq);                    /* handle_irq_event_percpu: note_interrupt(desc, retval) */
}

static void chain_resume(void *arg)
{
    if (!chains) return;
    unsigned irq = (unsigned)(uintptr_t)arg;
    struct irq_chain *c = &chains[irq];
    if (c->next < IRQ_CHAIN_MAX && !c->stats.quarantined) {
        chain_service(irq, false);
        /* The judgement with IRQs off, as in the interrupt (note_interrupt
         * runs under desc->lock): irq_chain_thread_complete and
         * irq_chain_resolve_pending change async_handled from any context. */
        uint32_t f = irq_save();
        chain_finish(irq);
        irq_restore(f);
    }
    if (c->budget_owner[0]) {
        klog("[irq] budget exceeded irq=%u owner=%s us=%llu pending=%u smi_attributed=%u work_us=%llu firmware_us=%llu unclassified=%u site=%08x", irq,
             c->budget_owner, c->budget_us, IRQ_CHAIN_MAX - c->next, c->budget_smi,
             c->budget_work_us, c->budget_us - c->budget_work_us,
             !c->budget_smi && c->budget_us > CRIT_BUDGET_US, c->budget_site);
        c->budget_owner[0] = 0;
    }
    chain_detached_report(arg);
    if (c->report) {
        /* The record of Linux's "Disabling IRQ #%d" (mode=poll: the members
         * below stay attached and are polled), with its numbers: unclaimed
         * of the window's interrupts. A quarantined line (mode=masked) has
         * detached its members, reported above. The mode is the event's
         * (report_poll), not the line's state now: a member added between
         * the trip and this turn has enabled the line again, and the trip
         * is still what is reported. */
        bool poll = c->report_poll;
        c->report = false;
        c->report_poll = false;
        for (unsigned i = 0; i < IRQ_CHAIN_MAX; i++)
            if (c->members[i].handler)
                klog("[irq] quarantined irq=%u owner=%s unclaimed=%u window=%u mode=%s", irq,
                     c->members[i].owner, poll ? c->tripped : c->stats.irqs_unhandled,
                     poll ? IRQ_CHAIN_WINDOW : c->stats.irq_count, poll ? "poll" : "masked");
    }
    uint32_t f = irq_save();
    c->stats.deferred = false;
    if (!c->stats.quarantined && !c->stats.disabled && c->stats.participants && c->masked &&
        !chain_threads_pending(c)) {
        pic_unmask(irq);
        c->masked = false;
    }
    irq_restore(f);
}

/* One pass over the line's members, IRQs off: the interrupt's (chain_irq),
 * or a poll of a disabled line (chain_poll_work), which Linux also runs
 * through the interrupt's own path (try_one_irq -> handle_irq_event). */
static void chain_pass(unsigned irq, bool poll)
{
    struct irq_chain *c = &chains[irq];
    if (poll) c->stats.polls++;
    else c->stats.passes++;
    c->polling = poll;
    c->next = 0;
    c->claimed = false;
    c->pending = false;
    chain_service(irq, true);
    if (c->next == IRQ_CHAIN_MAX)
        chain_finish(irq);
    if (c->next == IRQ_CHAIN_MAX && !c->stats.quarantined && !c->budget_owner[0] && !c->report)
        return;                         /* source acknowledged; dispatcher EOI suffices */
    chain_mask(irq);                     /* defer remaining work/logging past EOI */
    c->stats.deferred = true;
    /* fx-irqchain: never refused. deferred is set and the latch raised in
     * this one IF=0 section; chain_resume starts after it, finishes the
     * pass and unmasks. While deferred is set chain_irq returns at once, so
     * the latch is raised once per deferral. */
    kwork_latch_raise(&chain_latch[irq]);
}

static void chain_irq(struct trap_frame *tf)
{
    if (!chains) return;
    unsigned irq = tf->vector - 0x20;
    struct irq_chain *c = &chains[irq];
    /* disabled: an interrupt the PIC had latched before the mask. Linux
     * handle_level_irq runs no action on a disabled line (kernel/irq/chip.c
     * v6.12: irqd_irq_disabled -> IRQS_PENDING, out_unlock). */
    if (c->stats.quarantined || c->stats.deferred || c->stats.disabled)
        return;
    chain_pass(irq, false);
}

/* poll_spurious_irqs (header above). The timer's callback runs in the timer
 * service and may not yield, so it only raises the latch; the latch's turn
 * polls every disabled line, each pass with interrupts off as Linux makes
 * it and as the members' handlers expect in an interrupt, and yields
 * between lines. A pass that exceeds the interrupt budget continues in
 * chain_resume like any other. The timer is armed again while a disabled
 * line has a member (Linux re-arms it unconditionally once the first line
 * is disabled; a line whose members are gone has nothing to call). */
static void chain_poll_tick(void *owner, uint32_t generation, unsigned kind)
{
    (void)owner; (void)generation; (void)kind;
    kwork_latch_raise(&chain_poll_latch);
}
static void chain_poll_work(void *arg)
{
    (void)arg;
    if (!chains) return;
    bool any = false;
    for (unsigned irq = 0; irq < 16; irq++) {
        struct irq_chain *c = &chains[irq];
        if (!c->stats.disabled) continue;   /* "Racy but it doesn't matter" */
        uint32_t f = irq_save();
        if (c->stats.disabled && !c->stats.quarantined && !c->stats.deferred && !c->servicing &&
            c->stats.participants)
            chain_pass(irq, true);
        /* A line with no member left to serve (all removed, or quarantined
         * by this pass) needs no poll; irq_chain_add re-enables it. */
        if (c->stats.disabled && !c->stats.quarantined && c->stats.participants) any = true;
        irq_restore(f);
        kwork_yield();
    }
    if (any)
        ktimer_arm(&chain_poll_timer, deadline_after_ms(IRQ_CHAIN_POLL_MS), 0, &chain_poll_timer,
                   &chain_poll_generation, chain_poll_tick);
}

int irq_chain_add(unsigned irq, irq_chain_handler_t handler, const char *owner)
{
    if (!chains) return -ENOMEM;
    /* These are the chipset-routable legacy PCI lines. No ELCR mutation. */
    if (irq >= 16 || irq == 0 || irq == 1 || irq == 2 || irq == 8 || irq == 13 ||
        !handler || !owner || !*owner || !(read_eflags() & 0x200) || !g_cpu_tsc || !g_tsc_per_ms)
        return -EINVAL;
    struct irq_chain *c = &chains[irq];
    if (c->servicing || c->stats.quarantined || c->stats.participants == IRQ_CHAIN_MAX)
        return -EINVAL;
    int h = -1;
    for (unsigned i = 0; i < nres; i++)
        if (res[i].type == RES_IRQ && res[i].start == irq && res[i].end == irq + 1 &&
            res[i].shareable && res[i].state == RS_ACTIVE && same_owner(res[i].owner, owner)) {
            h = (int)i;
            break;
        }
    if (h < 0)
        return -EINVAL;
    for (unsigned i = 0; i < IRQ_CHAIN_MAX; i++)
        if (c->members[i].handler && c->members[i].handle == h)
            return -EINVAL;
    int err = kwork_init();
    if (err)
        return err;
    uint32_t f = irq_save();
    /* An IRQ could quarantine the chain during validation/allocation. */
    if (c->stats.quarantined || res[h].state != RS_ACTIVE) {
        irq_restore(f);
        return -EINVAL;
    }
    if (!chain_latch[irq].fn) {          /* once per line; never a raised latch */
        chain_latch[irq] = (struct kwork_latch)KWORK_LATCH(chain_resume, (void *)(uintptr_t)irq);
        detach_latch[irq] = (struct kwork_latch)KWORK_LATCH(chain_detached_report, (void *)(uintptr_t)irq);
    }
    if (!chain_poll_latch.fn)            /* once; before any line can be disabled */
        chain_poll_latch = (struct kwork_latch)KWORK_LATCH(chain_poll_work, 0);
    for (unsigned i = 0; i < IRQ_CHAIN_MAX; i++) {
        if (c->members[i].handler || c->detached[i][0])
            continue;
        c->members[i] = (struct irq_member){ .handler=handler,
            .handle=h, .generation=res[h].generation };
        ksync_copy_text(c->members[i].owner, OWNER_BYTES, owner);
        c->stats.participants++;
        irq_set_handler(irq, chain_irq);
        /* Round 2, Linux v6.12 kernel/irq/manage.c __setup_irq: "Reset
         * broken irq detection when installing new handler" (irq_count = 0,
         * irqs_unhandled = 0) and, for a line the detector had disabled,
         * "Reenable it and give it another chance" (IRQS_SPURIOUS_DISABLED
         * cleared, __enable_irq). The poll stops with its last line. */
        c->stats.irq_count = 0;
        c->stats.irqs_unhandled = 0;
        bool reenabled = c->stats.disabled;
        c->stats.disabled = false;
        if (!c->stats.deferred && c->stats.participants == 1) {
            pic_unmask(irq);
            c->masked = false;
        } else if (reenabled) chain_thread_rearm(irq);
        irq_restore(f);
        return 0;
    }
    irq_restore(f);
    return -EINVAL;
}

int irq_chain_remove(unsigned irq, irq_chain_handler_t handler, const char *owner)
{
    if (!chains) return -ENOMEM;
    if (irq >= 16 || !handler || !owner || !(read_eflags() & 0x200))
        return -EINVAL;
    struct irq_chain *c = &chains[irq];
    /* Kernel callbacks cannot be preempted; only a callback itself can
     * observe servicing here. Refuse self-removal and its lifetime hazard. */
    if (c->servicing)
        return -EINVAL;
    uint32_t f = irq_save();
    for (unsigned i = 0; i < IRQ_CHAIN_MAX; i++) {
        struct irq_member *m = &c->members[i];
        if (m->handler != handler || !same_owner(m->owner, owner))
            continue;
        memset(m, 0, sizeof(*m));
        /* Callers have stopped their device-local source before detach.
         * Leave the IMR constant on a healthy line, even for the last
         * member. Existing deferral/quarantine masks retain ownership. */
        if (!--c->stats.participants)
            irq_set_handler(irq, 0);
        chain_thread_rearm(irq);
        irq_restore(f);
        return 0;
    }
    irq_restore(f);
    /* fx-legacydrm round 3 (lead decision 7): not a member, distinct from
     * the refusals above. The callback is unpublished: never added, already
     * removed, or detached by chain_detach (a quarantined line or claim). A
     * caller that saw a refused removal can recover on this answer: nothing
     * can call its handler again. */
    return -ENOENT;
}

/* KM10.7: members whose handler lies in [lo, hi). Owners are copies. */
unsigned irq_chain_references(uint32_t lo, uint32_t hi)
{
    unsigned n = 0;
    if (!chains) return 0;
    uint32_t f = irq_save();
    for (unsigned irq = 0; irq < 16; irq++)
        for (unsigned i = 0; i < IRQ_CHAIN_MAX; i++)
            n += chains[irq].members[i].handler &&
                 ksync_addr_in((uintptr_t)chains[irq].members[i].handler, lo, hi);
    irq_restore(f);
    return n;
}

bool irq_chain_snapshot(unsigned irq, struct irq_chain_stats *out)
{
    if (!chains) return false;
    if (irq >= 16 || !out)
        return false;
    uint32_t f = irq_save();
    *out = chains[irq].stats;
    irq_restore(f);
    return true;
}
void irq_chain_spurious(unsigned irq)
{
    if (!chains) return;
    if (irq >= 16) return;
    uint32_t f = irq_save();
    chains[irq].stats.spurious++;
    irq_restore(f);
}
