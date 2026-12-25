/* Transactional user VA extents and object-backed demand paging.
 * PTE_OWN retains a frame even when PROT_NONE clears Present. F0 page tables
 * never contain this bit and remain owned by core/vmm.c.
 * Research/decisions: build/f2-02/research.md; execution-abi.md, F2 memory.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/process.h>
#include <ciuki/cpustat.h>
#include <ciuki/reclaim.h>
#include <ciuki/pager.h>
#include <ciuki/commit.h>
#include <ciuki/kpages.h>
#include "../core/lease_perf.h"
#include <ciuki/user_trap.h>

/* Recognise only the built-in, nonblocking zero-fault adapter. Keep the
 * ua_shared layout used by existing device/module adapters unchanged. */
extern int surface_shared_fault(void *,uint32_t,uint32_t *) __attribute__((weak));
static bool stable_shared(const struct ua_shared *shared)
{ return surface_shared_fault && shared->fault==surface_shared_fault; }


extern struct process *proc_current(void) __attribute__((weak));
extern int w32_view_access(struct uaddr *,uint32_t,bool) __attribute__((weak));
#pragma weak ledger_pressure

#define PTE_OWN 0x200u
#define PTE_NEW 0x400u
#define PTE_SHARED 0x800u
static uint64_t next_generation;
/* Read/mutate metadata in bounded slices. A stack-owned mutation pin keeps
 * existing extent nodes alive across service; disjoint new maps may still be
 * inserted. Never retain a raw list predecessor over an unreserved yield.
 * 128 cached extent visits * 1 us = 128 us; the counter spans nested walks. */
static unsigned walk_work;
static void walk_hold(const struct uaddr *u, struct ua_pin *pin)
{
    struct uaddr *owner=(struct uaddr *)u;
    *pin=(struct ua_pin){.base=0,.end=CIUKI_MAIN_STACK_LIMIT,.mutation=true,
                         .task=g_current,.next=owner->pins};
    owner->pins=pin;
}
static void walk_step(void)
{ if (!(++walk_work & 127u)) kpreempt_point(); }
static void walk_drop(const struct uaddr *u, struct ua_pin *pin)
{ ua_unpin((struct uaddr *)u,pin); }

/* Metadata pins (walks and protection transactions) are short and yield only
 * at service points. Another task's pin is waited out, as the fault path
 * does; a task never waits for its own pin, which stays a refusal. */
static int wait_metadata(const struct uaddr *u, uint32_t base, uint32_t end)
{
    for (;;) {
        bool other=false;
        for (const struct ua_pin *p=u->pins; p; p=p->next)
            if (p->mutation && base<p->end && end>p->base) {
                if (p->task==g_current) return -EBUSY;
                other=true;
            }
        if (!other) return 0;
        if (!g_current || g_current->preempt_holds || u->closing) return -EBUSY;
        task_sleep_ms(1);
    }
}

/* Object metadata is resident; a PTE is only a revocable translation. Slots
 * exist at reservation, frames only at touch. Index links form the resident set. */
#define SLOT_COMMIT 1u
#define SLOT_NEW 2u
#define SLOT_SWAPPED 4u /* no frame: swap holds the only copy (f0-49) */
#define NO_SLOT UINT32_MAX
/* refs: object slots sharing the PFN (COW). holds: reclaim queue lifetime,
 * never a sharing reference. object: sole owner while refs==1 (else NULL;
 * a once-shared frame stays resident). swap: pager slot with a copy that is
 * valid while the PFN descriptor's dirty epoch is zero. */
struct ua_frame {
    uint32_t phys, refs; bool zero; uint16_t holds;
    struct reclaim_page reclaim;
    struct memory_object *object;
    uint32_t swap;
    struct ua_frame *spare_next; /* fx-hlplay round 3: uaddr.spare list */
};
struct ua_slot {
    struct ua_frame *frame;
    uint32_t previous, next, index;
    uint16_t flags, waiters;
    uint32_t swap; /* SLOT_SWAPPED backing slot handle */
};
#define OBJECT_BUCKETS 32u
/* Native host pointers can enlarge slots. Keep each private block within
 * the same small-heap class on every target; i686 retains 64 slots. */
#define OBJECT_SLOT_CAPACITY ((KHEAP_MAX_REQUEST - 2*sizeof(void *))/sizeof(struct ua_slot))
#define OBJECT_SLOTS (OBJECT_SLOT_CAPACITY < 64u ? OBJECT_SLOT_CAPACITY : 64u)
struct ua_slot_block {
    struct ua_slot_block *next;
    uint32_t first;
    struct ua_slot slots[OBJECT_SLOTS];
};
/* The kernel is i686: the block fits the 2 KiB small-heap class there. */
_Static_assert(sizeof(struct ua_slot_block)<=KHEAP_MAX_REQUEST,"resident metadata fits small heap");
struct memory_object {
    uint32_t refs, count, resident, first;
    uint64_t generation;
    enum mm_backing_kind kind;
    struct ua_slot_block *blocks[OBJECT_BUCKETS];
    struct ua_extent *areas;
    /* C5 identity is retained by the external file adapter, never a path or
     * cluster number. No file page-in is inferred from a missing PTE. */
    struct vfs_file_identity *file;
    uint64_t file_generation, file_page;
    bool busy;
};
static struct ua_slot *object_slot(struct memory_object *o,uint32_t index)
{
    for (struct ua_slot_block *b=o->blocks[(index/OBJECT_SLOTS)%OBJECT_BUCKETS];b;b=b->next) {
        walk_step();
        if (index>=b->first && index-b->first<OBJECT_SLOTS) return &b->slots[index-b->first];
    }
    return 0;
}
static void object_free(struct memory_object *o)
{
    for (unsigned i=0;i<OBJECT_BUCKETS;i++) while (o->blocks[i]) {
        struct ua_slot_block *b=o->blocks[i]; o->blocks[i]=b->next;
        /* Defensive: a slot outside every area still returns its swap slot. */
        for (unsigned j=0;j<OBJECT_SLOTS;j++) if ((b->slots[j].flags&SLOT_SWAPPED) && pager_slot_free)
            pager_slot_free(b->slots[j].swap);
        kfree(b); kpreempt_point();
    }
    kfree(o);
}
static struct ua_frame *zero_frame;
static uint32_t fault_epoch;
static struct mm_page_descriptor *frame_descriptor(struct ua_frame *f)
{ return pmm_descriptor ? pmm_descriptor(f->phys) : 0; }
static void frame_get(struct ua_frame *f)
{
    uint32_t flags=irq_save();
    f->refs++;
    struct mm_page_descriptor *d=frame_descriptor(f);
    if (d) d->refs=f->refs;
    irq_restore(flags);
}
/* IRQ exclusion held; refs and holds are both zero. */
static uint32_t frame_retire(struct ua_frame *f)
{
    if (reclaim_untrack) reclaim_untrack(&f->reclaim);
    if (f==zero_frame) zero_frame=0;
    uint32_t swap=f->swap; f->swap=0; f->object=0;
    return swap;
}
static void frame_put(struct ua_frame *f)
{
    if (!f) return;
    uint32_t flags=irq_save();
    struct mm_page_descriptor *d=frame_descriptor(f);
    if (--f->refs || f->holds) {
        /* A reclaim queue hold keeps the PFN until its completion. */
        if (d) d->refs=f->refs;
        irq_restore(flags);
        return;
    }
    uint32_t swap=frame_retire(f);
    irq_restore(flags);
    if (swap && pager_slot_free) pager_slot_free(swap);
    mm_free(f->phys,MM_USER_PRIVATE); kfree(f);
}
static const struct reclaim_backing ua_backing;
static struct ua_frame *frame_new(bool zero,uint32_t owner_id)
{
    /* Allocation may wait for reclaim: never inside pager page-out/slot/I/O. */
    if (pager_order_check && !pager_order_check(PAGER_ORDER_ALLOC,(uintptr_t)__builtin_return_address(0))) return 0;
    uint32_t flags=irq_save();
    if (zero && zero_frame) {
        struct ua_frame *shared=zero_frame; frame_get(shared); irq_restore(flags); return shared;
    }
    irq_restore(flags);
    struct ua_frame *f=kmalloc(sizeof(*f));
    if (!f) return 0;
    uint32_t phys=pmm_alloc();
    if (!phys) { kfree(f); return 0; }
    mm_claim(phys,1,MM_USER_PRIVATE);
    *f=(struct ua_frame){.phys=phys,.refs=1,.zero=zero};
    struct mm_page_descriptor *d=frame_descriptor(f);
    if (d) { d->io_in_flight=1; d->backing_kind=zero?MM_BACKING_ZERO:MM_BACKING_PRIVATE; }
    memset(P2V(phys),0,PAGE_SIZE);
    if (d) d->io_in_flight=0;
    f->reclaim=(struct reclaim_page){.phys=phys,.generation=++fault_epoch,
        .owner=MM_USER_PRIVATE,.owner_id=owner_id,.backing=zero?0:&ua_backing};
    if (reclaim_track) reclaim_track(&f->reclaim);
    if (zero) zero_frame=f;
    return f;
}
static struct memory_object *object_new(uint32_t count)
{
    struct memory_object *o=kzalloc(sizeof(*o));
    if (!o) return 0;
    o->count=count; o->first=NO_SLOT; o->generation=next_generation;
    o->kind=MM_BACKING_PRIVATE;
    for (uint32_t first=0;first<count;first+=OBJECT_SLOTS) {
        struct ua_slot_block *b=kmalloc(sizeof(*b));
        if (!b) { object_free(o); return 0; }
        unsigned bucket=(first/OBJECT_SLOTS)%OBJECT_BUCKETS;
        b->first=first; b->next=o->blocks[bucket]; o->blocks[bucket]=b;
        for (unsigned i=0;i<OBJECT_SLOTS;i++) {
            b->slots[i]=(struct ua_slot){.index=first+i,.previous=NO_SLOT,.next=NO_SLOT};
            if (!((i+1)&15u)) kpreempt_point();
        }
    }
    return o;
}
static void object_attach(struct ua_extent *e,struct memory_object *o)
{
    e->backing=o; e->object_next=o->areas; o->areas=e; o->refs++;
}
static void slot_link(struct memory_object *o,uint32_t index,struct ua_frame *f)
{
    struct ua_slot *s=object_slot(o,index);
    s->frame=f; s->previous=NO_SLOT; s->next=o->first;
    if (o->first!=NO_SLOT) object_slot(o,o->first)->previous=index;
    o->first=index; o->resident++;
    /* Only a sole private owner can be paged; sharing makes it resident. */
    f->object=f->refs==1 && !f->zero ? o : 0;
}
/* Resident-set unlink without yielding (pager callbacks use it too). */
static struct ua_slot *slot_quiet(struct memory_object *o,uint32_t index)
{
    for (struct ua_slot_block *b=o->blocks[(index/OBJECT_SLOTS)%OBJECT_BUCKETS];b;b=b->next)
        if (index>=b->first && index-b->first<OBJECT_SLOTS) return &b->slots[index-b->first];
    return 0;
}
static void slot_unlink(struct memory_object *o,struct ua_slot *s,bool quiet)
{
    struct ua_slot *(*lookup)(struct memory_object *,uint32_t)=quiet?slot_quiet:object_slot;
    if (s->previous!=NO_SLOT) lookup(o,s->previous)->next=s->next;
    else o->first=s->next;
    if (s->next!=NO_SLOT) lookup(o,s->next)->previous=s->previous;
    s->previous=s->next=NO_SLOT; o->resident--;
}
static void slot_clear(struct memory_object *o,uint32_t index)
{
    struct ua_slot *s=object_slot(o,index);
    if (s->frame) {
        struct ua_frame *f=s->frame;
        slot_unlink(o,s,false);
        if (f->object==o) f->object=0; /* a queued page-out sees the owner gone */
        frame_put(f);
    }
    if ((s->flags&SLOT_SWAPPED) && pager_slot_free) pager_slot_free(s->swap);
    if ((s->flags&SLOT_COMMIT) && ledger_promise) ledger_promise(MM_USER_PRIVATE,0,-1);
    *s=(struct ua_slot){.index=index,.previous=NO_SLOT,.next=NO_SLOT};
}
/* The removing area's VA is excluded from use by its mutation pin. Other
 * aliases retain their slot. No raw predecessor survives an unprotected yield. */
static void object_detach(struct ua_extent *e)
{
    struct memory_object *o=e->backing;
    if (!o) return;
    bool was_busy=o->busy; o->busy=true;
    struct ua_extent **at=&o->areas;
    while (*at!=e) { walk_step(); at=&(*at)->object_next; }
    *at=e->object_next;
    for (uint32_t i=e->page_index;i<e->page_index+(e->end-e->base)/PAGE_SIZE;i++) {
        bool used=false;
        for (struct ua_extent *a=o->areas;a;a=a->object_next) {
            walk_step();
            if (i>=a->page_index && i-a->page_index<(a->end-a->base)/PAGE_SIZE) { used=true; break; }
        }
        if (!used) slot_clear(o,i);
        if (!((i-e->page_index+1)&15u)) kpreempt_point();
    }
    e->backing=0; e->object_next=0;
    if (!--o->refs) { object_free(o); }
    else o->busy=was_busy;
}
static struct ua_slot *area_slot(struct ua_extent *e,uint32_t va)
{ return object_slot(e->backing,e->page_index+(va-e->base)/PAGE_SIZE); }
static bool object_area(const struct ua_extent *e)
{ return e && e->backing && e->kind!=UA_SHARED &&
         (e->kind!=UA_W32 || !e->w32_type || e->w32_type==W32_MEM_PRIVATE); }

bool ua_extent_private(const struct ua_extent *e)
{ return object_area(e) && !e->shared.object && e->backing->kind==MM_BACKING_PRIVATE; }

static bool span(uint32_t base, uint32_t bytes, uint32_t *end)
{
    if (!bytes || (base & (PAGE_SIZE - 1)) || bytes > UINT32_MAX - (PAGE_SIZE - 1))
        return false;
    uint32_t rounded = PAGE_ALIGN_UP(bytes);
    if (base >= CIUKI_MAIN_STACK_LIMIT || rounded > CIUKI_MAIN_STACK_LIMIT - base)
        return false;
    *end = base + rounded;
    return true;
}

int ua_protection(uint32_t prot)
{
    if (prot & ~(PROT_READ | PROT_WRITE | PROT_EXEC))
        return -EINVAL;
    if (prot != PROT_NONE && prot != PROT_READ && prot != (PROT_READ | PROT_WRITE) &&
        prot != (PROT_READ | PROT_EXEC))
        return -EACCES;
    return 0;
}

static uint32_t *pte(struct uaddr *u, uint32_t va, bool create)
{
    uint32_t *pd = P2V(u->as.pd_phys);
    uint32_t *de = &pd[va >> 22];
    if (!(*de & PTE_P)) {
        if (!create)
            return 0;
        uint32_t phys = pmm_alloc();
        if (!phys)
            return 0;
        mm_claim(phys,1,MM_TABLE);
        memset(P2V(phys), 0, PAGE_SIZE);
        *de = phys | PTE_P | PTE_W | PTE_U;
        u->as.tables++;
    }
    uint32_t *pt = P2V(*de & ~(PAGE_SIZE - 1));
    return &pt[(va >> 12) & 1023];
}

/* IRQ0, interrupts off on the single CPU. Only an already resident,
 * private user word. Never fault, pin, allocate or touch device pages. */
bool ua_profile_word(struct uaddr *u,uint32_t va,uint32_t *word)
{
    if (!u || !u->as.pd_phys || va>=CIUKI_MAIN_STACK_LIMIT || (va&3)) return false;
    const uint32_t *entry=pte(u,va,false);
    if (!entry || (*entry & (PTE_P|PTE_U|PTE_OWN|PTE_SHARED|PTE_PCD|PTE_PWT))!=(PTE_P|PTE_U|PTE_OWN))
        return false;
    memcpy(word,P2V((*entry & ~(PAGE_SIZE-1))+(va & (PAGE_SIZE-1))),sizeof(*word));
    return true;
}

static void flush(struct uaddr *u, uint32_t va)
{
    if (read_cr3() == u->as.pd_phys)
        invlpg(va);
}

static void set_pte(struct uaddr *u, uint32_t va, uint32_t *p, uint32_t value)
{
    if ((*p&PTE_OWN) && pmm_descriptor) {
        struct mm_page_descriptor *d=pmm_descriptor(*p&~4095u);
        if (d && (*p&0x60u)) {
            uint32_t epoch=++fault_epoch;
            if (*p&0x20u) d->accessed_epoch=epoch;
            if (*p&0x40u) d->dirty_epoch=d->dirty_epoch==UINT32_MAX?1:d->dirty_epoch+1;
        }
    }
    if ((*p&~4095u)==(value&~4095u)) value|=*p&0x60u;
    /* fx-hlperf4: ua_pin and DRM copy-in resolve already resident pages.
     * Harvest A/D above even on a hit. Identical bits change neither the
     * translation nor the ledger. Revocation, COW and protection changes
     * still publish and invalidate, as does the separate A/D clear path. */
    if (*p == value) return;
    bool was = !!(*p & PTE_P), now = !!(value & PTE_P);
    if (was != now) {
        if (now) { u->as.pages++; g_user_mappings++; }
        else { u->as.pages--; g_user_mappings--; }
    }
    if (ledger_mapping) ledger_mapping((int)now-(int)was,
        (int)(now && (value & PTE_SHARED))-(int)(was && (*p & PTE_SHARED)));
    *p = value;
    flush(u, va);
}

/* f0-49 pager provider. Every callback runs without yielding: cooperative
 * (non-preemptible, UP) atomicity replaces the object busy flag, so unmap,
 * mprotect and faults never observe a pager transaction as EBUSY. A busy
 * object (fault/alias/page-in in progress) defers the page instead. */
static struct ua_frame *frame_of(struct reclaim_page *p)
{ return (struct ua_frame *)(void *)((char *)p-offsetof(struct ua_frame,reclaim)); }
static struct ua_slot *frame_slot(struct ua_frame *f)
{
    struct memory_object *o=f->object;
    struct mm_page_descriptor *d=frame_descriptor(f);
    if (!o || !d || f->zero || f->refs!=1 || o->busy ||
        (o->kind!=MM_BACKING_PRIVATE && o->kind!=MM_BACKING_SHARED)) return 0;
    struct ua_slot *s=slot_quiet(o,d->backing_slot);
    if (!s || s->frame!=f || !(s->flags&SLOT_COMMIT)) return 0;
    for (struct ua_extent *a=o->areas;a;a=a->object_next) {
        uint32_t index=d->backing_slot;
        if (index<a->page_index || index-a->page_index>=(a->end-a->base)/PAGE_SIZE) continue;
        if (a->preparing || a->w32_locked || !a->space) return 0; /* VirtualLock stays resident */
    }
    return s;
}
/* Fold A/D of every alias. revoke clears the translations (page-out);
 * otherwise only D (and A when asked) is cleared with invalidation, keeping
 * the mapping (prewrite). Returns whether any alias had been accessed. */
static bool alias_sample(struct memory_object *o,uint32_t index,bool revoke,bool clear_accessed)
{
    bool accessed=false;
    for (struct ua_extent *a=o->areas;a;a=a->object_next) {
        if (index<a->page_index || index-a->page_index>=(a->end-a->base)/PAGE_SIZE) continue;
        uint32_t va=a->base+(index-a->page_index)*PAGE_SIZE, *p=pte(a->space,va,false);
        if (!p || !(*p&PTE_OWN)) continue;
        if (*p&PTE_A) accessed=true;
        if (revoke) { a->space->backing--; set_pte(a->space,va,p,0); continue; }
        uint32_t clear=PTE_D|(clear_accessed?PTE_A:0);
        if (!(*p&clear)) continue;
        struct mm_page_descriptor *d=pmm_descriptor?pmm_descriptor(*p&~4095u):0;
        if (d && (*p&PTE_D)) d->dirty_epoch=d->dirty_epoch==UINT32_MAX?1:d->dirty_epoch+1;
        if (d && (*p&PTE_A)) { d->accessed_epoch=++fault_epoch; d->reserved|=MM_PAGE_TOUCHED; }
        *p&=~clear; flush(a->space,va);
    }
    return accessed;
}
static bool copy_valid(const struct ua_frame *f,const struct mm_page_descriptor *d)
{ return f->swap && !d->dirty_epoch && pager_slot_readable && pager_slot_readable(f->swap); }
static bool ua_page_valid(struct reclaim_page *p)
{
    struct ua_frame *f=frame_of(p);
    if (!frame_slot(f)) return false;
    struct mm_page_descriptor *d=frame_descriptor(f);
    if (copy_valid(f,d)) return true; /* clean discard */
    return f->swap || (pager_can_reserve && pager_can_reserve());
}
static void ua_page_retain(struct reclaim_page *p) { frame_of(p)->holds++; }
static bool ua_page_release(struct reclaim_page *p)
{
    struct ua_frame *f=frame_of(p);
    if (f->holds) f->holds--;
    if (f->refs || f->holds) return false;
    uint32_t swap=frame_retire(f);
    if (swap && pager_slot_free) pager_slot_free(swap);
    mm_free(f->phys,MM_USER_PRIVATE); kfree(f);
    return true;
}
static bool ua_page_prewrite(struct reclaim_page *p)
{
    struct ua_frame *f=frame_of(p);
    if (!frame_slot(f)) return false;
    struct mm_page_descriptor *d=frame_descriptor(f);
    if (alias_sample(f->object,d->backing_slot,false,true)) { p->chances=2; return false; }
    if (p->chances) { p->chances--; return false; }
    return !copy_valid(f,d);
}
static void ua_page_prepare(struct reclaim_page *p,struct reclaim_io *io,void *buffer)
{
    struct ua_frame *f=frame_of(p);
    if (!f->object) { io->outcome=RECLAIM_GONE; return; }
    struct ua_slot *s=frame_slot(f);
    struct mm_page_descriptor *d=frame_descriptor(f);
    if (!s || d->pins>1) { io->outcome=RECLAIM_DEFER; return; } /* user pin since queueing */
    /* Page-out revokes every alias first; a racing access faults and
     * re-publishes the still-linked frame, which finish detects. */
    alias_sample(f->object,d->backing_slot,!io->prewrite,false);
    io->slot=f->swap;
    if (copy_valid(f,d)) { io->outcome=RECLAIM_CLEAN; return; }
    if (!buffer) { io->outcome=RECLAIM_DEFER; return; }
    memcpy(buffer,P2V(f->phys),PAGE_SIZE);
    io->outcome=RECLAIM_WRITE;
}
static bool ua_page_finish(struct reclaim_page *p,const struct reclaim_io *io,bool clean)
{
    struct ua_frame *f=frame_of(p);
    bool fresh=io->outcome==RECLAIM_WRITE && io->slot && io->slot!=f->swap;
    struct memory_object *o=f->object;
    if (!o || io->outcome==RECLAIM_GONE || io->outcome==RECLAIM_DEFER) {
        if (fresh && pager_slot_free) pager_slot_free(io->slot);
        return true;
    }
    if (o->busy) return false; /* a fault is in progress: complete later */
    struct ua_slot *s=frame_slot(f);
    struct mm_page_descriptor *d=frame_descriptor(f);
    if (!s) { if (fresh && pager_slot_free) pager_slot_free(io->slot); return true; }
    if (io->outcome==RECLAIM_WRITE) {
        if (io->written) {
            /* Adopt the copy; it stays valid only while the page is clean. */
            if (fresh) { if (f->swap && pager_slot_free) pager_slot_free(f->swap); f->swap=io->slot; }
            if (pager_slot_commit) pager_slot_commit(f->swap);
        } else {
            if (fresh && pager_slot_free) pager_slot_free(io->slot); /* no-op on a failed slot */
            else if (io->slot && !(pager_slot_readable && pager_slot_readable(io->slot))) f->swap=0;
            return true; /* resident page and its dirty version stay intact */
        }
    }
    if (!clean) return true;
    if (io->prewrite) { alias_sample(o,d->backing_slot,false,false); return true; }
    alias_sample(o,d->backing_slot,true,false); /* aliases re-published during I/O */
    if (d->dirty_epoch!=io->epoch || d->pins>1 || !f->swap || !(pager_slot_readable && pager_slot_readable(f->swap)))
        return true;
    /* The slot is now the only copy: detach the frame; the queue hold keeps
     * the PFN until release, after the last alias was invalidated above. */
    slot_unlink(o,s,true);
    s->frame=0; s->flags|=SLOT_SWAPPED; s->swap=f->swap;
    uint32_t flags=irq_save();
    f->swap=0; f->object=0; f->refs=0; d->refs=0;
    irq_restore(flags);
    return true;
}
static const struct reclaim_backing ua_backing={ua_page_valid,ua_page_retain,ua_page_release,
    ua_page_finish,ua_page_prepare,ua_page_prewrite};

/* fx-hlplay round 3: spare frames of decommitted Win32 pages.
 *
 * A C runtime heap commits and decommits pages inside its reservation
 * (VirtualAlloc MEM_COMMIT / VirtualFree MEM_DECOMMIT); on the trial log the
 * pairs ran at 100-550 a second each, every one followed by a demand fault
 * per page. Under Windows 95/98 a decommitted page's physical frame goes back
 * to the VMM's list of free physical pages, which "the VMM can assign to
 * committed pages when they are paged in", and a zero-initialised page is
 * regenerated "by zero-initialization" (Windows 95 DDK, "About Free Physical
 * Page Management" and "About Pagers",
 * techshelps.github.io/MSDN/WIN95DDK/HTML/S31FC.HTM and S3235.HTM). Here the
 * frame of a decommitted private page, while it has a sole owner, stays with
 * the process, with its commit charge, on a list of at most UA_SPARE_PAGES;
 * the next commit in the process takes it back zero-filled and already
 * mapped. The pair then costs no frame allocation, no commit admission and no
 * demand fault per page; VirtualAlloc's zero-filled contract and the
 * no-access state of a decommitted page are unchanged. The list is changed
 * only under ua_w32_change's whole-space mutation pin and by ua_destroy; the
 * pager never sees a spare (untracked while listed). */
static bool spare_area(const struct uaddr *u, const struct ua_extent *e)
{
    if (!object_area(e) || e->kind!=UA_W32 || e->shared.object || e->backing->kind!=MM_BACKING_PRIVATE)
        return false;
    /* The extents of one reservation share its object; no other space maps
     * a Win32 object (ua_alias refuses Win32 spaces), checked anyway. */
    for (const struct ua_extent *a=e->backing->areas;a;a=a->object_next)
        if (a->space!=u) return false;
    return true;
}
/* Before slot_clear of a decommitted page whose PTE free_pages cleared. */
/* fx-hlplay round 4: the spare list of each space and the list of spaces
 * holding spares change only with interrupts excluded, so ua_spare_trim (the
 * reclaim worker, another task) can take a whole list while a transaction of
 * the owning process is preempted between two pages. Frames are freed after
 * the exclusion. */
static struct uaddr *spare_spaces;
static void spare_push(struct uaddr *u, struct ua_frame *f)
{
    uint32_t flags=irq_save();
    f->spare_next=u->spare; u->spare=f; u->spares++; u->spares_kept++;
    if (!u->spare_listed) { u->spare_listed=true; u->spare_space_next=spare_spaces; spare_spaces=u; }
    irq_restore(flags);
}
static void spare_unlist(struct uaddr *u)
{
    if (!u->spare_listed) return;
    for (struct uaddr **at=&spare_spaces;*at;at=&(*at)->spare_space_next)
        if (*at==u) { *at=u->spare_space_next; break; }
    u->spare_listed=false; u->spare_space_next=0;
}
static struct ua_frame *spare_pop(struct uaddr *u)
{
    uint32_t flags=irq_save();
    struct ua_frame *f=u->spare;
    if (f) { u->spare=f->spare_next; f->spare_next=0; u->spares--; u->spares_reused++; }
    if (!u->spare) spare_unlist(u);
    irq_restore(flags);
    return f;
}
/* Detach the whole list (IF excluded), then free it outside the exclusion. */
static uint32_t spare_free_list(struct uaddr *u, bool trimmed)
{
    uint32_t flags=irq_save();
    struct ua_frame *f=u->spare;
    uint32_t n=u->spares;
    u->spare=0; u->spares=0;
    if (trimmed) u->spares_trimmed+=n;
    spare_unlist(u);
    irq_restore(flags);
    while (f) {
        struct ua_frame *next=f->spare_next;
        mm_free(f->phys,MM_USER_PRIVATE); kfree(f);
        if (ledger_promise) ledger_promise(MM_USER_PRIVATE,0,-1);
        f=next;
    }
    return n;
}
uint32_t ua_spare_trim(void)
{
    uint32_t total=0;
    for (;;) {
        uint32_t flags=irq_save();
        struct uaddr *u=spare_spaces;
        struct ua_frame *f=0;
        uint32_t n=0;
        if (u) {
            f=u->spare; n=u->spares;
            u->spare=0; u->spares=0; u->spares_trimmed+=n;
            spare_unlist(u);
        }
        irq_restore(flags);
        if (!u) break;
        /* The frames are this task's now; U itself is not touched again. */
        while (f) {
            struct ua_frame *next=f->spare_next;
            mm_free(f->phys,MM_USER_PRIVATE); kfree(f);
            if (ledger_promise) ledger_promise(MM_USER_PRIVATE,0,-1);
            f=next;
        }
        total+=n;
        kpreempt_point();
    }
    return total;
}
static void spare_keep(struct uaddr *u, struct ua_extent *e, uint32_t va)
{
    if (u->spares>=UA_SPARE_PAGES || u->closing || !spare_area(u,e)) return;
    /* fx-hlplay round 4: below the low-water mark the frame goes back to
     * the memory manager at once, as before round 3. */
    if (ledger_pressure && ledger_pressure()) return;
    struct memory_object *o=e->backing;
    struct ua_slot *s=area_slot(e,va);
    struct ua_frame *f=s ? s->frame : 0;
    if (!f || !(s->flags&SLOT_COMMIT) || (s->flags&SLOT_SWAPPED) || f->zero || f->refs!=1 ||
        f->holds || f->object!=o) return;
    struct mm_page_descriptor *d=frame_descriptor(f);
    if (d && (d->io_in_flight || d->pins || d->waiters)) return;
    slot_unlink(o,s,false); s->frame=0;
    uint32_t flags=irq_save();
    if (reclaim_untrack) reclaim_untrack(&f->reclaim);
    uint32_t swap=f->swap; f->swap=0; f->object=0;
    irq_restore(flags);
    if (swap && pager_slot_free) pager_slot_free(swap);
    s->flags&=~SLOT_COMMIT; /* the commit charge moves to the spare */
    spare_push(u,f);
}
/* Commit of an uncommitted page of E: a spare, zero-filled, linked and
 * mapped with no access (protect_pages publishes the commit protection).
 * The spare's charge is the page's charge. */
static bool spare_take(struct uaddr *u, struct ua_extent *e, uint32_t va, struct ua_slot *slot)
{
    if (!u->spare || !spare_area(u,e) || slot->frame || (slot->flags&SLOT_SWAPPED)) return false;
    uint32_t *p=pte(u,va,true);
    if (!p || (*p&PTE_OWN)) return false;
    struct ua_frame *f=spare_pop(u);
    if (!f) return false; /* trimmed meanwhile: the caller admits the page */
    struct mm_page_descriptor *d=frame_descriptor(f);
    if (d) d->io_in_flight=1;
    memset(P2V(f->phys),0,PAGE_SIZE);
    if (d) {
        d->io_in_flight=0; d->refs=f->refs;
        d->accessed_epoch=++fault_epoch; d->reserved|=MM_PAGE_TOUCHED;
        d->dirty_epoch=d->dirty_epoch==UINT32_MAX?1:d->dirty_epoch+1; /* no clean copy exists */
        d->backing_slot=slot->index; d->backing_kind=MM_BACKING_PRIVATE;
    }
    f->reclaim=(struct reclaim_page){.phys=f->phys,.generation=++fault_epoch,
        .owner=MM_USER_PRIVATE,.owner_id=u->as.pd_phys,.backing=&ua_backing};
    if (reclaim_track) reclaim_track(&f->reclaim);
    slot_link(e->backing,slot->index,f);
    set_pte(u,va,p,f->phys|PTE_OWN);
    u->backing++;
    if (u->backing>u->peak_backing) u->peak_backing=u->backing;
    return true;
}
static void spare_drain(struct uaddr *u) { (void)spare_free_list(u,false); }

static void free_pages(struct uaddr *u, uint32_t base, uint32_t end, bool only_new)
{
    for (uint32_t va = base; va < end; va += PAGE_SIZE) {
        /* 16 * (6 us release + 1 us check) <=112 us, including holes.
         * No spinlock/IRQ hold; caller reserves the changing extent. */
        if (!(((va - base) / PAGE_SIZE) & 15u)) kpreempt_point();
        struct ua_extent *e=ua_find(u,va);
        if (object_area(e)) {
            struct ua_slot *slot=area_slot(e,va);
            if (only_new) {
                if (slot->flags&SLOT_NEW) {
                    /* A spare taken by this transaction is mapped already. */
                    uint32_t *entry=pte(u,va,false);
                    if (entry && (*entry&PTE_OWN)) { u->backing--; set_pte(u,va,entry,0); }
                    slot_clear(e->backing,slot->index);
                }
                continue;
            }
            uint32_t *entry=pte(u,va,false);
            if (entry && (*entry&PTE_OWN)) { u->backing--; set_pte(u,va,entry,0); }
            continue;
        }
        uint32_t *p = pte(u, va, false);
        if (!p || (only_new && (!(*p & PTE_NEW) || (*p & PTE_SHARED))))
            continue;
        uint32_t old=*p;
        /* Revoke and flush eager/COW translations before PMM can publish
         * their frame as free, just as for object-backed aliases above. */
        set_pte(u, va, p, 0);
        if (old & PTE_OWN) {
            if (!(old & PTE_SHARED))
                mm_free(old & ~(PAGE_SIZE - 1), MM_USER_PRIVATE);
            if (!(old & PTE_SHARED) && ledger_promise) ledger_promise(MM_USER_PRIVATE,0,-1);
            u->backing--;
        }
    }
    /* Empty page tables are reclaimed on rollback and on unmap, including
     * provisional tables created for a PROT_NONE reservation. */
    uint32_t *pd = P2V(u->as.pd_phys);
    for (uint32_t i = base >> 22; i <= (end - 1) >> 22; i++) {
        kpreempt_point();
        if (!(pd[i] & PTE_P))
            continue;
        uint32_t *pt = P2V(pd[i] & ~(PAGE_SIZE - 1));
        unsigned j = 0;
        /* Indivisible emptiness test: 1024 * 0.25 us = 256 us.
         * A yield here could free pt or populate an already checked entry. */
        while (j < 1024 && !pt[j]) j++;
        if (j == 1024) {
            mm_free(pd[i] & ~(PAGE_SIZE - 1), MM_TABLE);
            pd[i] = 0;
            u->as.tables--;
        }
    }
}

/* fx-q3kernel: one commit admission for the range, as VMM's _PageCommit
 * charges nPages at once and Linux's mmap/brk call __vm_enough_memory once
 * per mapping. ledger_commit recomputes the whole commit capacity (every
 * zone and owner) under IF clear, so one call per page made a 56 MiB
 * VirtualAlloc(MEM_COMMIT) about 14,000 capacity sums (Quake III's 42 ms
 * call on beta-img14). The count is taken under the caller's mutation pin;
 * a slot found uncommitted beyond it is still admitted page by page, and a
 * grant left over is returned. Failure before any slot changes is the old
 * all-or-nothing result. */
static uint32_t uncommitted_pages(struct uaddr *u, uint32_t base, uint32_t end)
{
    uint32_t want=0;
    for (uint32_t va = base; va < end; va += PAGE_SIZE) {
        struct ua_extent *e=ua_find(u,va);
        if (object_area(e) && !(area_slot(e,va)->flags&SLOT_COMMIT)) want++;
        if (!(((va-base)/PAGE_SIZE+1)&63u)) kpreempt_point();
    }
    return want;
}
/* fx-hlperf4: admission includes growable swap (ciuki/commit.h). Preserve
 * the fx-pagergrow retry boundary. ua_w32_change and ua_mprotect drop the
 * mutation pin, and ua_alias its source pin and busy object, before a
 * capacity recheck. Boot 187 held up three other Half-Life threads on
 * wait_metadata while a VirtualAlloc grew the file with the pin held. */
static bool commit_admit(uint32_t pages, uint32_t *deficit)
{
    if (ledger_admit(MM_USER_PRIVATE,pages,!deficit)) return true;
    if (deficit) *deficit=pages;
    return false;
}
/* With no pin held, retry only if there is now enough headroom. */
static bool commit_retry(uint32_t deficit, unsigned *round)
{
    return deficit && (*round)++<LEDGER_ADMIT_ROUNDS && ledger_admit_wait(deficit);
}
static int reserve_pages(struct uaddr *u, uint32_t base, uint32_t end, uint32_t *deficit)
{
    uint32_t granted=uncommitted_pages(u,base,end);
    /* fx-hlplay round 3: spares bring their own charge; a page that cannot
     * take one below falls back to the grant or to one admission. */
    granted-=granted<u->spares ? granted : u->spares;
    if (granted && !commit_admit(granted,deficit)) return -ENOMEM;
    for (uint32_t va = base; va < end; va += PAGE_SIZE) {
        struct ua_extent *e=ua_find(u,va);
        if (object_area(e)) {
            struct ua_slot *slot=area_slot(e,va);
            if (!(slot->flags&SLOT_COMMIT)) {
                if (spare_take(u,e,va,slot)) {}
                else if (granted) granted--;
                else if (!commit_admit(1,deficit)) goto fail;
                slot->flags|=SLOT_COMMIT|SLOT_NEW;
            }
            if (!(((va-base)/PAGE_SIZE+1)&15u)) kpreempt_point();
            continue;
        }
        uint32_t *p = pte(u, va, true);
        if (!p)
            goto fail;
        if (*p & PTE_OWN) {
            if (((va - base) / PAGE_SIZE + 1) % 16 == 0) kpreempt_point();
            continue;
        }
        uint32_t phys = pmm_alloc();
        if (!phys)
            goto fail;
        mm_claim(phys,1,MM_USER_PRIVATE);
        if (ledger_promise) ledger_promise(MM_USER_PRIVATE,0,1);
        memset(P2V(phys), 0, PAGE_SIZE);
        *p = phys | PTE_OWN | PTE_NEW;
        u->backing++;
        if(u->backing>u->peak_backing)u->peak_backing=u->backing;
        if (((va - base) / PAGE_SIZE + 1) % 16 == 0) kpreempt_point();
    }
    if (granted && ledger_promise) ledger_promise(MM_USER_PRIVATE,0,-(int32_t)granted);
    return 0;
fail:
    if (granted && ledger_promise) ledger_promise(MM_USER_PRIVATE,0,-(int32_t)granted);
    free_pages(u, base, end, true);
    return -ENOMEM;
}

static void protect_pages(struct uaddr *u, uint32_t base, uint32_t end, uint32_t prot)
{
    for (uint32_t va = base; va < end; va += PAGE_SIZE) {
        /* 16 PTE updates * 6 us = 96 us, counting reserved holes. */
        if (!(((va - base) / PAGE_SIZE) & 15u)) kpreempt_point();
        struct ua_extent *e=ua_find(u,va);
        if (object_area(e)) area_slot(e,va)->flags&=~SLOT_NEW;
        uint32_t *p = pte(u, va, false);
        if (!p || !(*p & PTE_OWN))
            continue;
        /* Shared+NEW denotes a stable COW alias; NEW alone is provisional
         * private backing. Never expose shared COW pages as writable, even
         * during a yielding VirtualProtect transaction. */
        bool cow=object_area(e) ? (area_slot(e,va)->frame &&
                 (area_slot(e,va)->frame->zero || area_slot(e,va)->frame->refs>1)) :
                 ((*p&PTE_SHARED)&&(*p&PTE_NEW));
        /* fx-gpuplat round 4: a device area's memory type (PCD/PWT) stays. */
        uint32_t value = (*p & ~(PAGE_SIZE - 1)) | PTE_OWN | (*p & (PTE_PCD | PTE_PWT)) |
            (object_area(e)?(cow?PTE_SHARED|PTE_NEW:0):((*p&PTE_SHARED)|(cow?PTE_NEW:0)));
        if (prot != PROT_NONE)
            value |= PTE_P | PTE_U | ((prot & PROT_WRITE) && !cow ? PTE_W : 0);
        set_pte(u, va, p, value);
    }
}

int ua_init(struct uaddr *u, void *identity)
{
    memset(u, 0, sizeof(*u));
    u->identity = identity;
    int err=as_create(&u->as);
    if (!err) u->as.memory=u;
    return err;
}

/* Intrusive AVL index: no allocation, recursion, lock acquisition or service
 * point. The cooperative UP kernel cannot switch an extent mutator in these
 * bounded sections. Range walkers still own metadata pins across service.
 * Research and ownership decisions: docs/validation/fx-uafind.md. */
static unsigned extent_height(const struct ua_extent *e)
{ return e ? e->height : 0; }

static void extent_height_update(struct ua_extent *e)
{
    unsigned l=extent_height(e->left), r=extent_height(e->right);
    e->height=1+(l>r?l:r);
}

static void extent_replace(struct uaddr *u, struct ua_extent *old, struct ua_extent *fresh)
{
    if (!old->parent) u->root=fresh;
    else if (old->parent->left==old) old->parent->left=fresh;
    else old->parent->right=fresh;
    if (fresh) fresh->parent=old->parent;
}

static struct ua_extent *extent_rotate_left(struct uaddr *u, struct ua_extent *e)
{
    struct ua_extent *r=e->right;
    extent_replace(u,e,r);
    e->right=r->left;
    if (e->right) e->right->parent=e;
    r->left=e; e->parent=r;
    extent_height_update(e); extent_height_update(r);
    return r;
}

static struct ua_extent *extent_rotate_right(struct uaddr *u, struct ua_extent *e)
{
    struct ua_extent *l=e->left;
    extent_replace(u,e,l);
    e->left=l->right;
    if (e->left) e->left->parent=e;
    l->right=e; e->parent=l;
    extent_height_update(e); extent_height_update(l);
    return l;
}

static void extent_balance(struct uaddr *u, struct ua_extent *e)
{
    for (; e; e=e->parent) {
        extent_height_update(e);
        int balance=(int)extent_height(e->left)-(int)extent_height(e->right);
        if (balance>1) {
            if (extent_height(e->left->right)>extent_height(e->left->left))
                extent_rotate_left(u,e->left);
            e=extent_rotate_right(u,e);
        } else if (balance < -1) {
            if (extent_height(e->right->left)>extent_height(e->right->right))
                extent_rotate_right(u,e->right);
            e=extent_rotate_left(u,e);
        }
    }
}

static void extent_insert(struct uaddr *u, struct ua_extent *e)
{
    struct ua_extent **at=&u->root, *parent=0, *previous=0, *next=0;
    while (*at) {
        parent=*at;
        if (e->base<parent->base) { next=parent; at=&parent->left; }
        else { previous=parent; at=&parent->right; }
    }
    e->left=e->right=0; e->parent=parent; e->height=1;
    e->previous=previous; e->next=next;
    if (previous) previous->next=e; else u->head=e;
    if (next) next->previous=e;
    *at=e; u->last_hit=0;
    extent_balance(u,parent);
}

static void extent_remove(struct uaddr *u, struct ua_extent *e)
{
    u->last_hit=0;
    if (e->previous) e->previous->next=e->next; else u->head=e->next;
    if (e->next) e->next->previous=e->previous;
    struct ua_extent *rebalance=e->parent;
    if (!e->left) extent_replace(u,e,e->right);
    else if (!e->right) extent_replace(u,e,e->left);
    else {
        /* Move the successor node, never its payload: backing aliases and
         * callers may retain extent pointers under a pin. */
        struct ua_extent *n=e->next;
        if (n->parent!=e) {
            rebalance=n->parent;
            extent_replace(u,n,n->right);
            n->right=e->right; n->right->parent=n;
        } else rebalance=n;
        extent_replace(u,e,n);
        n->left=e->left; n->left->parent=n;
        extent_height_update(n);
    }
    extent_balance(u,rebalance);
}

struct ua_extent *ua_lower_bound(const struct uaddr *u, uint32_t va)
{
    struct ua_extent *next=0;
    for (struct ua_extent *e=u->root; e;) {
        if (va<e->base) { next=e; e=e->left; }
        else if (va>=e->end) e=e->right;
        else return e;
    }
    return next;
}

struct ua_extent *ua_find(const struct uaddr *u, uint32_t va)
{
    struct ua_extent *e=u->last_hit;
    if (e && va>=e->base && va<e->end) return e;
    e=ua_lower_bound(u,va);
    if (e && va<e->base) e=0;
    ((struct uaddr *)u)->last_hit=e;
    return e;
}

static bool arena(const struct ua_extent *e)
{
    return e->kind != UA_W32 && e->base >= CIUKI_MMAP_BASE && e->end <= CIUKI_MMAP_LIMIT;
}

static bool vacant(const struct uaddr *u, uint32_t base, uint32_t end)
{
    const struct ua_extent *e=ua_lower_bound(u,base);
    return !e || e->base>=end;
}

static int map_area(struct uaddr *u, uint32_t base, uint32_t bytes, uint32_t prot,
              uint32_t maximum, enum ua_kind kind, uint32_t owner, bool pending, uint32_t *deficit)
{
    uint32_t end;
    if (u->closing) return -EFAULT;
    int err = u->win32 && !(prot & ~(PROT_READ | PROT_WRITE | PROT_EXEC)) ? 0 : ua_protection(prot);
    if (err)
        return err;
    if (!span(base, bytes, &end) || base < (u->win32 ? CIUKI_W32_LOW : CIUKI_IMAGE_BASE) ||
        (u->win32 && end > CIUKI_W32_QUEUE_STATUS + PAGE_SIZE))
        return -EINVAL;
    /* Metadata service pins serialize insertion too: otherwise a peer could
     * invalidate a prepared split's extent-count debit while its walker
     * yielded. Ordinary range pins retain disjoint mapping concurrency. */
    err = wait_metadata(u, base, end);
    if (err) return err;
    if (!vacant(u,base,end)) return -EINVAL;
    bool in_arena = kind != UA_W32 && base >= CIUKI_MMAP_BASE && end <= CIUKI_MMAP_LIMIT;
    if ((in_arena && u->arena_extents == CIUKI_MAPPING_MAX) || next_generation == UINT64_MAX)
        return -ENOMEM;
    struct ua_extent *e = kzalloc(sizeof(*e));
    if (!e)
        return -ENOMEM;
    *e = (struct ua_extent){ .base = base, .end = end, .prot = PROT_NONE, .maximum = maximum,
        .kind = kind, .owner = owner, .generation = ++next_generation, .preparing = true };
    extent_insert(u,e);
    u->extents++;
    if (in_arena) u->arena_extents++;
    uint64_t start = cpu_path_clock ? cpu_path_clock() : 0;
    if (kind!=UA_SHARED && kind!=UA_GUARD) {
        e->space=u;
        struct memory_object *o=object_new((end-base)/PAGE_SIZE);
        if (o) object_attach(e,o); else err=-ENOMEM;
    }
    if (!err && prot) err=reserve_pages(u,base,end,deficit);
    if (err) {
        /* Other disjoint mappings may have changed the list while yielded. */
        extent_remove(u,e); u->extents--;
        if (in_arena) u->arena_extents--;
        object_detach(e); kfree(e);
        return err;
    }
    protect_pages(u, base, end, prot);
    if (ledger_promise) ledger_promise(kind==UA_SHARED ? MM_USER_SHARED : MM_USER_PRIVATE,(end-base)/PAGE_SIZE,0);
    e->prot = prot; e->preparing = pending;
    if (cpu_path_add && cpu_path_clock) cpu_path_add(CPU_ZERO, cpu_path_clock() - start);
    return 0;
}

int ua_map_at(struct uaddr *u, uint32_t base, uint32_t bytes, uint32_t prot,
              uint32_t maximum, enum ua_kind kind, uint32_t owner)
{ return map_area(u,base,bytes,prot,maximum,kind,owner,false,0); }

static uint32_t first_fit(const struct uaddr *u, uint32_t bytes)
{
    struct ua_pin walk; walk_hold(u,&walk);
    uint32_t base = CIUKI_MMAP_BASE;
    for (const struct ua_extent *e = u->head; e; e = e->next) {
        walk_step();
        if (e->end <= base)
            continue;
        if (e->base >= base && bytes <= e->base - base)
            break;
        base = e->end;
    }
    walk_drop(u,&walk);
    return base <= CIUKI_MMAP_LIMIT && bytes <= CIUKI_MMAP_LIMIT - base ? base : 0;
}

int32_t ua_mmap(struct uaddr *u, const struct ciuki_mmap_args *a)
{
    if (u->win32) return -EPERM;
    uint32_t known = MAP_PRIVATE | MAP_SHARED | MAP_FIXED | MAP_ANONYMOUS;
    if (a->size != sizeof(*a) || (a->flags & ~known) || !a->length ||
        a->length > UINT32_MAX - (PAGE_SIZE - 1) ||
        (a->flags & (MAP_PRIVATE | MAP_SHARED)) == (MAP_PRIVATE | MAP_SHARED) ||
        !(a->flags & (MAP_PRIVATE | MAP_SHARED)))
        return -EINVAL;
    if ((a->flags & (MAP_FIXED | MAP_SHARED)) || !(a->flags & MAP_ANONYMOUS))
        return -EOPNOTSUPP;
    if (a->fd != -1 || a->offset != 0)
        return -EINVAL;
    int err = ua_protection(a->prot);
    if (err)
        return err;
    uint32_t bytes = PAGE_ALIGN_UP(a->length), base = PAGE_ALIGN_DOWN(a->hint);
    if (bytes > CIUKI_MMAP_LIMIT - CIUKI_MMAP_BASE ||
        (a->hint && (base < CIUKI_MMAP_BASE || base >= CIUKI_MMAP_LIMIT ||
                    bytes > CIUKI_MMAP_LIMIT - base)))
        return -EINVAL;
    if (!a->hint || !vacant(u, base, base + bytes))
        base = first_fit(u, bytes);
    if (!base)
        return -ENOMEM;
    err = ua_map_at(u, base, bytes, a->prot, PROT_READ | PROT_WRITE | PROT_EXEC, UA_ANON, 0);
    return err ? err : (int32_t)base;
}

static void user_notify(struct uaddr *u, uint32_t base, uint32_t end, bool exiting);
static bool pinned(const struct uaddr *u, uint32_t base, uint32_t end)
{
    if (wait_metadata(u, base, end)) return true;
    struct ua_pin walk; walk_hold(u,&walk); bool busy=false;
    for (const struct ua_extent *e = ua_lower_bound(u,base); e && e->base<end; e = e->next) {
        walk_step();
        if ((e->preparing || (e->backing && e->backing->busy)) && base < e->end && end > e->base) { busy=true; break; }
    }
    /* Pins are stack-owned by active callers (<=16 process threads plus
     * bounded kernel callers); do not yield while following their links. */
    for (const struct ua_pin *p = walk.next; !busy && p; p = p->next)
        if (base < p->end && end > p->base) busy=true;
    walk_drop(u,&walk); return busy;
}

/* At most two new records: the boundaries of a single transaction. Allocate
 * them before touching either metadata or backing. No large kernel stack. */
static int prepare_split(struct uaddr *u, uint32_t base, uint32_t end, bool removing,
                         struct ua_extent **left, struct ua_extent **right)
{
    *left = *right = 0;
    struct ua_extent *a = ua_find(u, base), *b = ua_find(u, end - 1);
    bool l = a && base > a->base, r = b && end < b->end;
    int final = (int)u->arena_extents + (l && arena(a)) + (r && arena(b));
    if (removing) {
        struct ua_pin walk; walk_hold(u,&walk);
        for (struct ua_extent *e = ua_lower_bound(u,base); e && e->base<end; e = e->next) {
            walk_step();
            if (arena(e) && e->base < end && e->end > base) final--;
        }
        walk_drop(u,&walk);
    }
    if (final > CIUKI_MAPPING_MAX)
        return -ENOMEM;
    if (l && !(*left = kmalloc(sizeof(**left))))
        return -ENOMEM;
    if (r && !(*right = kmalloc(sizeof(**right)))) {
        kfree(*left);
        *left = 0;
        return -ENOMEM;
    }
    return 0;
}

static void split(struct uaddr *u, uint32_t at, struct ua_extent *fresh)
{
    if (!fresh)
        return;
    struct ua_extent *e = ua_find(u, at);
    *fresh = *e;
    if (fresh->shared.object) fresh->shared.retain(fresh->shared.object);
    fresh->page_index+=(at-e->base)/PAGE_SIZE;
    fresh->base = at;
    if (fresh->backing) object_attach(fresh,fresh->backing);
    e->end = at;
    extent_insert(u,fresh);
    u->extents++;
    if (arena(fresh))
        u->arena_extents++;
}

static void remove_range(struct uaddr *u, uint32_t base, uint32_t end)
{
    struct ua_pin walk; walk_hold(u,&walk);
    struct ua_extent *e=ua_lower_bound(u,base);
    while (e && e->base<end) {
        walk_step();
        struct ua_extent *next=e->next;
        if (e->base >= base && e->end <= end) {
            if (ledger_promise) ledger_promise(e->kind==UA_SHARED ? MM_USER_SHARED : MM_USER_PRIVATE,-(int32_t)((e->end-e->base)/PAGE_SIZE),0);
            ww_cancel(u->identity, e->generation, e->base, e->end);
            e->preparing = true;
            free_pages(u, e->base, e->end, false);
            if (e->shared.object) e->shared.release(e->shared.object);
            object_detach(e);
            extent_remove(u,e);
            u->extents--;
            if (arena(e))
                u->arena_extents--;
            kfree(e);
        }
        e=next;
    }
    walk_drop(u,&walk);
}

static bool protected_kind(const struct ua_extent *e)
{
    return e->kind == UA_STACK || e->kind == UA_GUARD || e->kind == UA_TLS;
}

int ua_munmap(struct uaddr *u, uint32_t base, uint32_t bytes)
{
    uint32_t end;
    if (!span(base, bytes, &end) || base < CIUKI_MMAP_BASE || end > CIUKI_MMAP_LIMIT)
        return -EINVAL;
    user_notify(u, base, end, false);       /* fx-i915 round 9: MMU_NOTIFY_UNMAP */
    if (pinned(u, base, end))
        return -EBUSY;
    struct ua_pin walk; walk_hold(u,&walk); bool protected=false;
    for (struct ua_extent *e = ua_lower_bound(u,base); e && e->base<end; e = e->next) {
        walk_step();
        if (base < e->end && end > e->base && protected_kind(e)) { protected=true; break; }
    }
    walk_drop(u,&walk);
    if (protected) return -EBUSY;
    struct ua_extent *l, *r;
    int err = prepare_split(u, base, end, true, &l, &r);
    if (err)
        return err;
    split(u, base, l);
    split(u, end, r);
    remove_range(u, base, end);
    return 0;
}

static int mprotect_once(struct uaddr *u, uint32_t base, uint32_t bytes, uint32_t prot, uint32_t *deficit)
{
    uint32_t end;
    if (!span(base, bytes, &end) || base < CIUKI_IMAGE_BASE)
        return -EINVAL;
    int err = u->win32 && !(prot & ~(PROT_READ | PROT_WRITE | PROT_EXEC)) ? 0 : ua_protection(prot);
    if (err)
        return err;
    if (end <= CIUKI_MAIN_STACK_RESERVATION_BASE)
        user_notify(u, base, end, false);   /* fx-i915 round 9: MMU_NOTIFY_PROTECTION_VMA */
    if (pinned(u, base, end) || end > CIUKI_MAIN_STACK_RESERVATION_BASE)
        return -EBUSY;
    for (uint32_t va = base; va < end;) {
        struct ua_extent *e = ua_find(u, va);
        if (!e)
            return -ENOMEM;
        if (protected_kind(e))
            return -EBUSY;
        if (prot & ~e->maximum)
            return -EACCES;
        va = e->end < end ? e->end : end;
    }
    struct ua_extent *l, *r;
    err = prepare_split(u, base, end, false, &l, &r);
    if (err)
        return err;
    /* Retain metadata ownership through backing, protection and publication.
     * Whole-space mutation pins keep predecessor nodes and split debits
     * stable while page and extent walks service unrelated tasks. */
    struct ua_extent *first = ua_find(u, base), *last = ua_find(u, end - 1);
    struct ua_pin transaction = { .base = 0, .end = CIUKI_MAIN_STACK_LIMIT, .mutation = true, .task = g_current, .next = u->pins };
    u->pins = &transaction;
    unsigned debit = (l && arena(first)) + (r && arena(last));
    u->arena_extents += debit;
    if (prot) err = reserve_pages(u, base, end, deficit);
    u->arena_extents -= debit;
    if (err) { ua_unpin(u, &transaction); kfree(l); kfree(r); return err; }
    split(u, base, l);
    split(u, end, r);
    protect_pages(u, base, end, prot);
    for (struct ua_extent *e = ua_lower_bound(u,base); e && e->base<end; e = e->next) {
        walk_step();
        if (e->base >= base && e->end <= end) e->prot = prot;
    }
    ua_unpin(u, &transaction);
    return 0;
}
/* Recheck capacity after dropping the whole-space pin. */
int ua_mprotect(struct uaddr *u, uint32_t base, uint32_t bytes, uint32_t prot)
{
    for (unsigned round = 0;;) {
        uint32_t deficit = 0;
        int err = mprotect_once(u, base, bytes, prot, &deficit);
        if (err != -ENOMEM || !commit_retry(deficit, &round)) return err;
    }
}

bool ua_range(const struct uaddr *u, uint32_t va, uint32_t bytes, uint32_t prot)
{
    if (!bytes)
        return true;
    if (va < (u->win32 ? CIUKI_W32_LOW : CIUKI_IMAGE_BASE) || va >= CIUKI_MAIN_STACK_LIMIT ||
        bytes > CIUKI_MAIN_STACK_LIMIT - va)
        return false;
    uint32_t end = va + bytes;
    while (va < end) {
        const struct ua_extent *e = ua_find(u, va);
        if (!e || e->preparing || e->kind == UA_GUARD || (e->prot & prot) != prot)
            return false;
        va = e->end < end ? e->end : end;
    }
    return true;
}

/* fx-tdfxfin Part 13 (review r1 finding 5): the trapped window of a display
 * add-in (ua_trap_set). A page of it the access needs and the process
 * cannot make (no extent rights) is the add-in's: its user_access hook
 * moves the bytes (0, or -errno with *done the bytes moved). */
int display_addin_user_access(struct uaddr *u, uint32_t va, void *buffer, uint32_t bytes, bool write, uint32_t *done)
    __attribute__((weak));
void display_addin_user_access_refused(uint32_t va, uint32_t bytes, uint32_t operands, uint32_t holds)
    __attribute__((weak));
int ua_trap_set(struct uaddr *u, uint32_t base, uint32_t bytes)
{
    if (!u) return -EINVAL;
    if (bytes && ((base | bytes) & (PAGE_SIZE - 1) || base < (u->win32 ? CIUKI_W32_LOW : CIUKI_IMAGE_BASE) ||
                  base >= CIUKI_MAIN_STACK_LIMIT || bytes > CIUKI_MAIN_STACK_LIMIT - base)) return -EINVAL;
    u->trap_base = bytes ? base : 0;
    u->trap_bytes = bytes;
    return 0;
}
bool ua_trap_overlap(const struct uaddr *u, uint32_t va, uint32_t bytes)
{
    uint64_t end = (uint64_t)va + bytes, low = u ? u->trap_base : 0, high = u ? low + u->trap_bytes : 0;
    return u && u->trap_bytes && bytes && va < high && end > low;
}
static bool trap_page(const struct uaddr *u, uint32_t va, uint32_t prot)
{
    return u->trap_bytes && va - u->trap_base < u->trap_bytes &&
           !ua_range(u, va & ~(PAGE_SIZE - 1), PAGE_SIZE, prot);
}
/* The run of [va, va + bytes) from va whose pages are all trapped or all
 * not (whole pages; the window is page aligned). */
static uint32_t trap_run(const struct uaddr *u, uint32_t va, uint32_t bytes, uint32_t prot, bool *trapped)
{
    uint32_t n = 0;
    *trapped = trap_page(u, va, prot);
    while (n < bytes) {
        uint32_t at = va + n, k = PAGE_SIZE - (at & (PAGE_SIZE - 1));
        if (n && trap_page(u, at, prot) != *trapped) break;
        n += k < bytes - n ? k : bytes - n;
    }
    return n;
}
/* Part 14 (review r2 finding 1): the add-in polls the board for every
 * operand and takes its preemption points between bounded runs, which do
 * nothing under a preemption hold (core/task.c kpreempt_point). A caller
 * that holds one (a filesystem or other kernel lock) gets at most one such
 * run, USER_TRAP_ELEMENTS operands (about 1 ms, ciuki/user_trap.h); a
 * longer copy fails visibly instead of stalling the system: -EFAULT,
 * logged once by the add-in layer. */
static int trap_access(const struct uaddr *u, uint32_t va, void *buffer, uint32_t bytes, bool write, uint32_t *done)
{
    uint32_t moved = 0;
    int e = -EFAULT;
    uint32_t operands = user_trap_pieces(va, bytes);
    if (g_current && g_current->preempt_holds && operands > USER_TRAP_ELEMENTS) {
        if (display_addin_user_access_refused)
            display_addin_user_access_refused(va, bytes, operands, g_current->preempt_holds);
    } else if (display_addin_user_access)
        e = display_addin_user_access((struct uaddr *)u, va, buffer, bytes, write, &moved);
    if (done) *done += e ? (moved < bytes ? moved : bytes) : bytes;
    return e && !moved ? -EFAULT : e;            /* nothing arrived: the buffer is not accessible */
}
/* Part 14 (review r2 finding 4): the runs of [va, va + bytes) outside the
 * trapped window, checked whole before any run moves (the pre-Part-13
 * contract: an inaccessible ordinary page fails the copy with nothing
 * moved). check: the rights required (0 for a supervisor transfer: any
 * extent that is not a guard). *at: the first byte that fails. */
static uint32_t first_denied(const struct uaddr *u, uint32_t va, uint32_t bytes, uint32_t prot)
{
    for (uint32_t at = va; at - va < bytes;) {
        uint32_t n = PAGE_SIZE - (at & (PAGE_SIZE - 1));
        if (n > bytes - (at - va)) n = bytes - (at - va);
        if (!ua_range(u, at, n, prot)) return at;
        at += n;
    }
    return va;
}
static bool runs_accessible(const struct uaddr *u, uint32_t va, uint32_t bytes, uint32_t prot, uint32_t check,
                            uint32_t *at)
{
    while (bytes) {
        bool trapped;
        uint32_t n = trap_run(u, va, bytes, prot, &trapped);
        if (!trapped && !ua_range(u, va, n, check)) {
            if (at) *at = first_denied(u, va, n, check);
            return false;
        }
        va += n; bytes -= n;
    }
    return true;
}

/* All callers retain a range pin before a possible service/sleep. UP object
 * ownership coalesces even faults through different address-space aliases. */
#define FRAME_WAIT_TRIES 500u /* 10 ms each: 5 s for reclaim to make progress */
static bool fault_cancelled(struct uaddr *u)
{
    struct process *p=proc_current?proc_current():0;
    return u->closing || (p && p->state==PROC_STOPPING);
}
/* fx-gpuplat round 4: an absent page of a device area (ua_shared.fault).
 * The owner's fault() may sleep (it takes the owner's lock and runs the
 * driver's fault handler), so the extent is looked up again afterwards and
 * the frame is installed only if no ua_revoke_shared touched the area in
 * between (its revokes count), with interrupts off: a revoke either came
 * before (the fault runs again) or zaps the new entry after. The owner
 * revokes before it frees or moves a page (TTM ttm_bo_unmap_virtual), so
 * a frame installed under an unchanged count is still the area's. */
static int shared_fault(struct uaddr *u,struct ua_extent *e,uint32_t va)
{
    void *object=e->shared.object;
    void (*release)(void *)=e->shared.release;
    e->shared.retain(object);              /* the extent may go while fault() sleeps */
    int err=-EAGAIN;
    for (unsigned attempt=0;attempt<4 && err==-EAGAIN;attempt++) {
        struct ua_extent *at=ua_find(u,va);
        if (!at || at->kind!=UA_SHARED || at->shared.object!=object || !at->shared.fault) { err=-EFAULT; break; }
        uint32_t revokes=at->revokes, index=at->page_index+(va-at->base)/PAGE_SIZE, frame=0;
        err=at->shared.fault(object,index,&frame);
        if (err) break;
        uint32_t flags=irq_save();
        at=ua_find(u,va);
        if (!at || at->kind!=UA_SHARED || at->shared.object!=object) err=-EFAULT;
        else if (at->revokes!=revokes || at->preparing) err=-EAGAIN;
        else {
            uint32_t *p=pte(u,va,true);
            if (!p) err=-ENOMEM;
            else if (!(*p&PTE_OWN)) {
                uint32_t value=(frame&~(PAGE_SIZE-1))|(frame&(PTE_PCD|PTE_PWT))|PTE_OWN|PTE_SHARED;
                if (at->prot) value|=PTE_P|PTE_U|((at->prot&PROT_WRITE)?PTE_W:0);
                set_pte(u,va,p,value);
                u->backing++;
                if(u->backing>u->peak_backing)u->peak_backing=u->backing;
            }
        }
        irq_restore(flags);
    }
    release(object);
    return err==-EAGAIN ? 0 : err;         /* revoked meanwhile: the access faults again */
}

int ua_revoke_shared(struct uaddr *u, uint32_t base, uint32_t bytes, const void *object)
{
    uint32_t end;
    if (!u || !object || !span(base,bytes,&end)) return -EINVAL;
    uint32_t flags=irq_save(), pages=0;
    for (struct ua_extent *e=ua_lower_bound(u,base);e && e->base<end;e=e->next) {
        if (e->kind!=UA_SHARED || e->shared.object!=object || !e->shared.fault) continue;
        e->revokes++;
        uint32_t a=e->base>base?e->base:base, b=e->end<end?e->end:end;
        for (uint32_t va=a;va<b;va+=PAGE_SIZE) {
            uint32_t *p=pte(u,va,false);
            if (p && (*p&PTE_OWN)) { set_pte(u,va,p,0); u->backing--; pages++; }
        }
    }
    irq_restore(flags);
    return (int)pages;
}

static int resolve_page(struct uaddr *u,uint32_t va,bool write,bool supervisor)
{
    struct ua_extent *e=ua_find(u,va);
    if (fault_cancelled(u)) return u->closing?-EFAULT:-EINTR;
    if (!e || e->preparing || e->kind==UA_GUARD) return -EFAULT;
    if (!supervisor && (!(e->prot&PROT_READ) || (write && !(e->prot&PROT_WRITE)))) return -EFAULT;
    uint32_t *bound=pte(u,va,false);
    bool section_fault=!bound || !(*bound&PTE_OWN) ||
        (write && (*bound&(PTE_SHARED|PTE_NEW))==(PTE_SHARED|PTE_NEW));
    /* Stable surface faults only clear an already reserved page; map_shared
     * has prepared its page table. They cannot sleep/allocate, so the first
     * touch is also safe under the existing preemption hold. */
    if (section_fault && g_current && g_current->preempt_holds &&
        !(e->kind==UA_SHARED && stable_shared(&e->shared))) return -EBUSY;
    if (u->win32 && w32_view_access && section_fault) {
        int err=w32_view_access(u,va,write);
        if (err) return err;
    }
    if (!object_area(e)) {
        uint32_t *p=pte(u,va,false);
        if (p && (*p&PTE_OWN)) return 0;
        return e->kind==UA_SHARED && e->shared.fault ? shared_fault(u,e,va) : -EFAULT;
    }
    struct memory_object *o=e->backing;
    if (o->kind!=MM_BACKING_PRIVATE && o->kind!=MM_BACKING_SHARED && o->kind!=MM_BACKING_ZERO)
        return -EFAULT; /* file/pagefile/device adapters must supply verified backing */
    struct ua_slot *s=area_slot(e,va);
    if (!(s->flags&SLOT_COMMIT) || (e->kind==UA_W32 && e->w32_state!=W32_MEM_COMMIT)) return -EFAULT;
    uint64_t generation=e->generation, object_generation=o->generation;
    uint64_t frame_deadline=0;
    struct ua_frame *fresh=0, *retired=0;
    int err=0;
    /* Frames are obtained before the object is marked busy: a wait for
     * reclaim/page-out must not freeze the rest of this object, whose cold
     * pages may be exactly what the pager needs to free. */
    for (unsigned attempt=0;;attempt++) {
        while (o->busy) {
            if (reclaim_fault) reclaim_fault(true);
            s->waiters++;
            struct ua_frame *waiting=s->frame;
            if (waiting) {
                frame_get(waiting);
                struct mm_page_descriptor *d=frame_descriptor(waiting);
                if (d) d->waiters++;
            }
            task_sleep_ms(1);
            if (waiting) {
                struct mm_page_descriptor *d=frame_descriptor(waiting);
                if (d) d->waiters--;
                frame_put(waiting);
            }
            s->waiters--;
            /* The pin keeps metadata alive; every wake revalidates identity. */
            if (fault_cancelled(u)) { frame_put(fresh); return u->closing?-EFAULT:-EINTR; }
            if (e->generation!=generation || o->generation!=object_generation) { frame_put(fresh); return -EFAULT; }
        }
        bool swapped=!s->frame && (s->flags&SLOT_SWAPPED);
        bool needs=swapped || !s->frame || (write && (s->frame->zero || s->frame->refs>1));
        bool zero=!write && !swapped;
        if (fresh && (!needs || fresh->zero!=zero)) { frame_put(fresh); fresh=0; }
        if (!needs || fresh) break; /* no yield from here until busy is taken */
        if (attempt>=64) return -EBUSY;
        if (ledger_assert_pinned_context) ledger_assert_pinned_context(true,(uintptr_t)__builtin_return_address(0));
        if (g_current && g_current->preempt_holds) return -EBUSY;
        /* Ordinary task context, before any pager/filesystem lock. */
        kpreempt_point();
        if (fault_cancelled(u)) return u->closing?-EFAULT:-EINTR;
        if (e->generation!=generation || o->generation!=object_generation) return -EFAULT;
        /* A durable swap reservation may outlast the normal reclaim budget.
         * Pause that budget while the manager can make slots available,
         * but bound even a stuck manager by the disk retry interval. */
        for (unsigned tries=0;;) {
            fresh=frame_new(zero,u->as.pd_phys);
            if (fresh || !(pager_online && pager_online()) ||
                (g_current && g_current->preempt_holds)) break;
            uint64_t now=ktime_ticks();
            if (!frame_deadline) frame_deadline=now+GROW_RETRY_MS;
            if (now>=frame_deadline) break;
            if (!(pager_growth_pending && pager_growth_pending())) {
                if (tries>=FRAME_WAIT_TRIES) break;
                tries++;
            }
            if (reclaim_hurry) reclaim_hurry(); else if (reclaim_wake) reclaim_wake();
            if (pager_wake) pager_wake();
            task_sleep_ms(frame_deadline-now<10 ? (uint32_t)(frame_deadline-now) : 10);
            if (fault_cancelled(u)) return u->closing?-EFAULT:-EINTR;
            if (e->generation!=generation || o->generation!=object_generation) return -EFAULT;
        }
        if (!fresh) return -ENOMEM;
    }
    /* Non-recursive order: an object fault inside pager page-out/slot/I/O
     * context, or a nested object fault, is refused before taking busy. */
    if (pager_order_enter && !pager_order_enter(PAGER_ORDER_OBJECT,(uintptr_t)__builtin_return_address(0))) {
        frame_put(fresh); return -EDEADLK;
    }
    o->busy=true;
    if (fresh && !s->frame && (s->flags&SLOT_SWAPPED)) {
        /* Verified page-in into the unpublished frame, or a contained
         * backing error: never zeros, never another owner's bytes. The
         * busy object coalesces other faults on this page into this I/O. */
        struct mm_page_descriptor *d=frame_descriptor(fresh);
        if (d) d->io_in_flight=1;
        int in=pager_page_in ? pager_page_in(s->swap,P2V(fresh->phys)) : -EIO;
        if (d) d->io_in_flight=0;
        if (!in && fault_cancelled(u)) in=u->closing?-EFAULT:-EINTR;
        else if (!in && (e->generation!=generation || o->generation!=object_generation)) in=-EFAULT;
        else if (in && in!=-EDEADLK) in=-EIO;
        if (in) { frame_put(fresh); fresh=0; err=in; goto done; }
        if (pager_keep_copy && pager_keep_copy()) fresh->swap=s->swap;
        else if (pager_slot_free) pager_slot_free(s->swap);
        s->swap=0; s->flags&=~SLOT_SWAPPED;
        if (d) d->dirty_epoch=0; /* a kept slot copy matches until written */
    } else if (fresh && write && s->frame && !s->frame->zero) {
        struct mm_page_descriptor *d=frame_descriptor(fresh);
        if (d) d->io_in_flight=1;
        memcpy(P2V(fresh->phys),P2V(s->frame->phys),PAGE_SIZE);
        if (d) d->io_in_flight=0;
    }
    uint32_t page=PAGE_ALIGN_DOWN(va), *entry=pte(u,page,true);
    if (!entry) { err=-ENOMEM; frame_put(fresh); goto done; }
    if (fresh) {
        if (s->frame) { retired=s->frame; s->frame=fresh; fresh->object=fresh->zero?0:o; }
        else slot_link(o,s->index,fresh);
    }
    struct ua_frame *f=s->frame;
    struct mm_page_descriptor *d=frame_descriptor(f);
    if (d) {
        d->accessed_epoch=++fault_epoch;
        d->reserved|=MM_PAGE_TOUCHED;
        if (ledger_page_activity) ledger_page_activity(f->phys,true);
        if (write) d->dirty_epoch=d->dirty_epoch==UINT32_MAX?1:d->dirty_epoch+1;
        d->backing_slot=s->index;
        d->backing_kind=f->zero?MM_BACKING_ZERO:o->kind;
    }
    /* Replace translations in all already-resident shared aliases. Publishing
     * one new frame may never leave a second alias on the old zero/COW PFN. */
    for (struct ua_extent *a=o->areas;a;a=a->object_next) {
        walk_step();
        uint32_t index=s->index;
        if (index<a->page_index || index-a->page_index>=(a->end-a->base)/PAGE_SIZE) continue;
        uint32_t address=a->base+(index-a->page_index)*PAGE_SIZE;
        uint32_t *p=pte(a->space,address,false);
        if (!p || (!(*p&PTE_OWN) && (a!=e || address!=page))) continue;
        if (!(*p&PTE_OWN)) a->space->backing++;
        bool cow=f->zero || f->refs>1;
        uint32_t value=f->phys|PTE_OWN|(cow?PTE_SHARED|PTE_NEW:0);
        if (a->prot) value|=PTE_P|PTE_U|((a->prot&PROT_WRITE)&&!cow?PTE_W:0);
        set_pte(a->space,address,p,value);
    }
done:
    /* Retain the old PFN until the final stale alias has been invalidated,
     * including across every service point in the alias walk. */
    frame_put(retired);
    o->busy=false;
    if (pager_order_exit) pager_order_exit(PAGER_ORDER_OBJECT);
    return err;
}
/* No output or allocation in fault context. Count nested fault attempts,
 * but charge the outer service interval once. A page summary can sample
 * the open interval while this task is asleep in the pager. */
static struct task *fault_profile_begin(void)
{
    struct task *t=g_current;
    if (!t) return 0;
    uint32_t flags=irq_save();
    t->page_fault_count++;
    if (t->w32_paint_mask && w32_paint_clock_tick) w32_paint_clock_tick(t);
    if (!t->page_fault_depth++) {
        t->page_fault_since=g_ticks;
        t->page_fault_blocked_start=t->blocked_ticks;
    }
    irq_restore(flags);
    return t;
}
static void fault_profile_end(struct task **task)
{
    struct task *t=*task;
    if (!t) return;
    uint32_t flags=irq_save();
    if (t->page_fault_depth && !--t->page_fault_depth) {
        t->page_fault_ticks+=g_ticks-t->page_fault_since;
        t->page_fault_blocked+=t->blocked_ticks-t->page_fault_blocked_start;
    }
    irq_restore(flags);
}
int ua_fault(struct uaddr *u,uint32_t address,uint32_t error)
{
    struct task *probe __attribute__((cleanup(fault_profile_end)))=fault_profile_begin();
    if (reclaim_fault) reclaim_fault(false);
    if (!u || !(error&4) || (error&8) || address>=CIUKI_MAIN_STACK_LIMIT || fault_cancelled(u)) return -EFAULT;
    uint32_t wanted=(error&16)?PROT_EXEC:PROT_READ|((error&2)?PROT_WRITE:0);
    if (!ua_range(u,address,1,wanted)) return -EFAULT; /* unpublished/guard/invalid stays a fault */
    struct ua_pin pin={.base=PAGE_ALIGN_DOWN(address),.end=PAGE_ALIGN_DOWN(address)+PAGE_SIZE,
                      .task=g_current,.next=u->pins};
    u->pins=&pin;
    int err=-EFAULT;
    for (;;) {
        bool changing=false;
        for (struct ua_pin *p=u->pins;p;p=p->next)
            if (p->mutation && address>=p->base && address<p->end) { changing=true; break; }
        if (!changing) break;
        if (g_current && g_current->preempt_holds) { err=-EBUSY; goto done; }
        task_sleep_ms(1); /* no area pointer retained; validate the new area below */
        if (fault_cancelled(u)) goto done;
    }
    if (!ua_range(u,address,1,wanted)) goto done;
    struct ua_extent *e=ua_find(u,address);
    if (error&1) {
        if (!(error&2) || !object_area(e)) goto done;
        struct ua_frame *f=area_slot(e,address)->frame;
        uint32_t *p=pte(u,address,false);
        if (!f || !p || (*p&PTE_W) || (*p&(PTE_SHARED|PTE_NEW))!=(PTE_SHARED|PTE_NEW)) goto done;
        if (probe) probe->page_fault_classes.cow++;
    }
    /* The existing range check and pin keep the extent stable. Record
     * only its class, never the address, offset, owner or file name. */
    if (probe && e) {
        struct task_fault_classes *c=&probe->page_fault_classes;
        if (e->kind==UA_IMAGE || e->w32_type==W32_MEM_IMAGE) c->image++;
        else if (e->w32_type==W32_MEM_MAPPED) c->mapped++;
        else if (e->kind==UA_SHARED) c->shared++;
        else if (e->kind==UA_STACK) c->stack++;
        else if (e->kind==UA_W32 || e->kind==UA_HEAP || e->kind==UA_ANON) c->private_vm++;
    }
    err=resolve_page(u,address,!!(error&2),false);
done:
    ua_unpin(u,&pin); return err;
}

void ua_backing_identity(struct uaddr *u,uint32_t base,uint32_t bytes,
                          struct vfs_file_identity *file,uint64_t generation,uint64_t page)
{
    struct ua_pin walk; walk_hold(u,&walk);
    for (struct ua_extent *e=ua_lower_bound(u,base);e && e->base<base+bytes;e=e->next) {
        walk_step();
        if (e->base<base || e->base>=base+bytes || !e->backing) continue;
        e->backing->kind=file?MM_BACKING_FILE:MM_BACKING_SHARED;
        e->backing->file=file; e->backing->file_generation=generation;
        e->backing->file_page=page;
    }
    walk_drop(u,&walk);
}
static int32_t alias_once(struct uaddr *dst,struct uaddr *src,uint32_t base,uint32_t bytes,uint32_t prot,
                          bool private_copy,uint32_t *deficit)
{
    uint32_t end;
    if (!span(base,bytes,&end) || end-base!=bytes || dst->win32 || src->win32 || ua_protection(prot)) return -EINVAL;
    /* fx-i915 round 9: a private copy write-protects the source's pages
     * (copy_page_range notifies MMU_NOTIFY_PROTECTION_PAGE for COW). */
    if (private_copy) user_notify(src, base, end, false);
    if (pinned(src,base,end)) return -EBUSY;
    struct ua_extent *source=ua_find(src,base);
    if (!object_area(source) || end>source->end || (prot&~source->maximum)) return -EACCES;
    struct memory_object *old=source->backing;
    if (private_copy && old->kind!=MM_BACKING_PRIVATE) return -EOPNOTSUPP;
    /* A private copy shares resident PFNs: bring swapped pages back first.
     * While old is busy below, the pager cannot swap any of them out. */
    for (uint32_t off=0;private_copy && off<bytes;off+=PAGE_SIZE) {
        struct ua_slot *slot=area_slot(source,base+off);
        if (slot->flags&SLOT_SWAPPED) { int e=resolve_page(src,base+off,false,true); if (e) return e; }
    }
    struct ua_pin pin={.base=base,.end=end,.mutation=true,.task=g_current,.next=src->pins};
    src->pins=&pin; old->busy=true;
    uint32_t address=0; int err=0;
    for (uint32_t off=0;off<bytes;off+=PAGE_SIZE) {
        if (!(area_slot(source,base+off)->flags&SLOT_COMMIT)) { err=-EFAULT; break; }
        if (private_copy && (area_slot(source,base+off)->flags&SLOT_SWAPPED)) { err=-EAGAIN; break; }
        if (!((off/PAGE_SIZE+1)&15u)) kpreempt_point();
    }
    if (!err) {
        address=first_fit(dst,bytes);
        err=address?map_area(dst,address,bytes,prot,source->maximum,UA_ANON,0,true,deficit):-ENOMEM;
    }
    if (!err && !prot) {
        err=reserve_pages(dst,address,address+bytes,deficit);
        if (!err) protect_pages(dst,address,address+bytes,0);
        else remove_range(dst,address,address+bytes);
    }
    if (!err) {
        struct ua_extent *e=ua_find(dst,address);
        uint32_t start=source->page_index+(base-source->base)/PAGE_SIZE;
        if (private_copy) {
            for (uint32_t i=0;i<bytes/PAGE_SIZE;i++) {
                struct ua_frame *f=object_slot(old,start+i)->frame;
                if (f) {
                    uint32_t *original=pte(src,base+i*PAGE_SIZE,false);
                    if (original && (*original&PTE_OWN))
                        set_pte(src,base+i*PAGE_SIZE,original,(*original&~PTE_W)|PTE_SHARED|PTE_NEW);
                    /* Revoke writable source translations before a service
                     * can expose a newly shared PFN to either private area. */
                    frame_get(f); slot_link(e->backing,i,f);
                }
                if (!((i+1)&15u)) kpreempt_point();
            }
            protect_pages(src,base,end,source->prot);
        } else {
            object_detach(e); e->page_index=start;
            old->kind=MM_BACKING_SHARED; object_attach(e,old);
        }
        e->preparing=false;
    }
    old->busy=false; ua_unpin(src,&pin);
    return err?err:(int32_t)address;
}
/* Retry outside the source pin and its busy object. */
int32_t ua_alias(struct uaddr *dst,struct uaddr *src,uint32_t base,uint32_t bytes,uint32_t prot,bool private_copy)
{
    for (unsigned round=0;;) {
        uint32_t deficit=0;
        int32_t r=alias_once(dst,src,base,bytes,prot,private_copy,&deficit);
        if (r!=-ENOMEM || !commit_retry(deficit,&round)) return r;
    }
}

int ua_pin(struct uaddr *u, struct ua_pin *pin, uint32_t base, uint32_t bytes, bool write)
{
    uint32_t prot = PROT_READ | (write ? PROT_WRITE : 0);
    /* fx-tdfxfin Part 13: the trapped window's pages are the add-in's
     * (copy_from_user/copy_to_user route them); only the rest is checked
     * and prepared. The pin still covers the whole range. */
    if (ua_trap_overlap(u, base, bytes) && base < CIUKI_MAIN_STACK_LIMIT && bytes <= CIUKI_MAIN_STACK_LIMIT - base) {
        for (uint32_t at = base, left = bytes; left;) {
            bool trapped;
            uint32_t n = trap_run(u, at, left, prot, &trapped);
            if (!trapped && !ua_range(u, at, n, prot)) return -EFAULT;
            at += n; left -= n;
        }
    } else if (!ua_range(u, base, bytes, prot))
        return -EFAULT;
    int wait = wait_metadata(u, base, base + bytes);
    if (wait) return wait;
    *pin = (struct ua_pin){ .base = base, .end = base + bytes, .prepared_end=PAGE_ALIGN_DOWN(base),
        .write = write, .task = g_current, .next = u->pins };
    u->pins = pin;
    for (uint32_t va=PAGE_ALIGN_DOWN(base); bytes && va<(uint64_t)base+bytes; va+=PAGE_SIZE) {
        if (trap_page(u, va, prot)) { pin->prepared_end=va+PAGE_SIZE; continue; }
        /* fx-gpuplat round 4: a device area is never pinned (its pages may
         * be revoked at any time): get_user_pages' VM_IO|VM_PFNMAP refusal. */
        struct ua_extent *device=ua_find(u,va);
        if (device && device->kind==UA_SHARED && device->shared.fault && !stable_shared(&device->shared)) { ua_unpin(u,pin); return -EFAULT; }
        int err=resolve_page(u,va,write,false);
        struct ua_extent *e=ua_find(u,va);
        if (!err && object_area(e)) {
            struct ua_frame *f=area_slot(e,va)->frame;
            if (f && (f->zero || f->refs>1)) err=resolve_page(u,va,true,true);
        }
        if (err) { ua_unpin(u,pin); return err; }
        uint32_t *entry=pte(u,va,false);
        if (!err && u->win32 && !write && e && (e->prot&PROT_WRITE) &&
            entry && (*entry&(PTE_SHARED|PTE_NEW))==(PTE_SHARED|PTE_NEW) && w32_view_access) {
            err=w32_view_access(u,va,true);
            if (err) { ua_unpin(u,pin); return err; }
        }
        struct mm_page_descriptor *d=pmm_descriptor?pmm_descriptor(*entry&~4095u):0;
        if (d) d->pins++;
        pin->prepared_end=va+PAGE_SIZE;
        if (!(((va-PAGE_ALIGN_DOWN(base))/PAGE_SIZE+1)&15u)) kpreempt_point();
    }
    return 0;
}

void ua_unpin(struct uaddr *u, struct ua_pin *pin)
{
    struct ua_pin **at=&u->pins;
    while (*at && *at!=pin) at=&(*at)->next;
    if (*at) {
        /* Keep the VA lease linked until every PFN debit is retired. A
         * service point must not let unmap free the remaining pinned pages. */
        unsigned work=0;
        while (!pin->mutation && pin->prepared_end>PAGE_ALIGN_DOWN(pin->base)) {
            pin->prepared_end-=PAGE_SIZE;
            uint32_t *entry=pte(u,pin->prepared_end,false);
            struct mm_page_descriptor *d=entry && (*entry&PTE_OWN) && pmm_descriptor?pmm_descriptor(*entry&~4095u):0;
            if (d && d->pins) d->pins--;
            if (!(++work&15u)) kpreempt_point();
        }
        /* Other stack-owned pins can change predecessors during service. */
        at=&u->pins;
        while (*at && *at!=pin) at=&(*at)->next;
        if (*at) *at=pin->next;
    }
    memset(pin,0,sizeof(*pin));
}

const void *ua_pinned_view(struct uaddr *u, const struct ua_pin *pin, uint32_t va, uint32_t *bytes)
{
    if (!u || !pin || !bytes || va < pin->base || va >= pin->end || va >= pin->prepared_end)
        return 0;
    uint32_t *p = pte(u, va, false);
    if (!p || (*p & (PTE_P | PTE_OWN)) != (PTE_P | PTE_OWN))
        return 0;
    uint32_t off = va & (PAGE_SIZE - 1), n = PAGE_SIZE - off;
    if (n > pin->end - va)
        n = pin->end - va;
    *bytes = n;
    return P2V((*p & ~(PAGE_SIZE - 1)) + off);
}

void ua_cancel_pins(struct uaddr *u, const struct task *task)
{
    struct ua_pin **at = &u->pins;
    while (*at) {
        if ((*at)->task == task) {
            struct ua_pin *pin=*at;
            ua_unpin(u,pin); at=&u->pins;
        }
        else
            at = &(*at)->next;
    }
}

/* ---- fx-safedisc round 8 (M1): NT WriteProcessMemory to execute pages -------
 * uaddr.h has the contract. Windows NT's KERNEL32 makes the pages writable
 * with NtProtectVirtualMemory, writes them with NtWriteVirtualMemory and
 * restores the old protection; NT's memory manager waits for a busy page
 * (its working-set and PFN locks) and never fails these steps for a
 * concurrent page fault. Here the kernel writes the frame itself, so the
 * PTE never gains PTE_W and nothing is restored: the transaction pin holds
 * off new pins, metadata changes and object faults of the range while the
 * pages become private, then becomes an ordinary pin.
 * A view page that still maps the section's shared frame waits for every
 * other task's prepared pin on it: such a pin debited that frame
 * (ua_unpin retires the debit through the current PTE), so the private
 * copy must not replace it under the pin. A fault's lease (prepared_end 0)
 * debits nothing and is not waited for; it waits for this pin instead.
 * fx-safedisc round 9 (review H1): that wait never happens under the
 * transaction pin. Every other holder of a mutation pin refuses an ordinary
 * pin instead of waiting for it (pinned()), while an ordinary pin's holder
 * may wait for a mutation pin (wait_metadata at the start of its next pin,
 * an unmap's release): a mutation pin waiting for an ordinary pin closes
 * that cycle. So the transaction is dropped (the pages made private so far
 * stay private: memory only, as NT's copy-on-write copy), the task sleeps
 * holding no pin of the range until the other pin is gone or the process
 * is stopping, and the transaction starts again. Under the transaction pin
 * only page-ins and frame waits remain (resolve_page, view_access): I/O-
 * and reclaim-bounded, ended by a process stop where they loop, the waits
 * every fault and pin of the range takes anyway. */
extern int w32_view_private(struct uaddr *,uint32_t) __attribute__((weak));
/* 1: another task's prepared pin covers VA; 0: none; -EBUSY: the caller's own. */
static int pin_prepared_other(const struct uaddr *u, const struct ua_pin *mine, uint32_t va)
{
    int other=0;
    for (const struct ua_pin *p=u->pins; p; p=p->next)
        if (p!=mine && !p->mutation && va>=PAGE_ALIGN_DOWN(p->base) && va<p->prepared_end) {
            if (p->task==g_current) return -EBUSY;
            other=1;
        }
    return other;
}
int ua_pin_private(struct uaddr *u, struct ua_pin *pin, uint32_t base, uint32_t bytes)
{
    if (!u->win32 || !bytes || base<CIUKI_W32_LOW || base>=CIUKI_MAIN_STACK_LIMIT ||
        bytes>CIUKI_MAIN_STACK_LIMIT-base) return -EFAULT;
    for (;;) {
        int err=wait_metadata(u,base,base+bytes);
        if (err) return err;
        *pin=(struct ua_pin){ .base=base, .end=base+bytes, .prepared_end=PAGE_ALIGN_DOWN(base),
            .mutation=true, .task=g_current, .next=u->pins };
        u->pins=pin;
        bool blocked=false;
        uint32_t va;
        for (va=PAGE_ALIGN_DOWN(base); va<(uint64_t)base+bytes; va+=PAGE_SIZE) {
            struct ua_extent *e=ua_find(u,va);
            if (!e || e->preparing || e->kind!=UA_W32) { err=-EFAULT; break; }
            /* fx-safedisc round 9 (review L3): this path writes with
             * supervisor rights, so the area's own limits apply here: a
             * kernel-owned (locked) area, and private memory whose maximum
             * protection never allows a write, refuse. */
            if (e->w32_locked || (object_area(e) && !(e->maximum&PROT_WRITE))) { err=-EACCES; break; }
            uint32_t *entry=pte(u,va,false);
            bool owned=entry && (*entry&(PTE_OWN|PTE_SHARED))==PTE_OWN;
            if (!object_area(e) && !owned) {
                int other=pin_prepared_other(u,pin,va);
                if (other>0) { blocked=true; break; }
                err=other;
                if (!err) err=w32_view_private ? w32_view_private(u,va) : -EFAULT;
            }
            /* Supervisor write: breaks a zero or shared frame of private memory
             * and dirties it; the extent's protection still decides PTE_W/P. */
            if (!err) err=resolve_page(u,va,true,true);
            entry=err ? 0 : pte(u,va,false);
            if (!err && (!entry || (*entry&(PTE_P|PTE_OWN|PTE_SHARED))!=(PTE_P|PTE_OWN))) err=-EFAULT;
            if (err) break;
            struct mm_page_descriptor *d=pmm_descriptor?pmm_descriptor(*entry&~4095u):0;
            if (d) d->pins++;
            pin->prepared_end=va+PAGE_SIZE;
            if (!(((va-PAGE_ALIGN_DOWN(base))/PAGE_SIZE+1)&15u)) kpreempt_point();
        }
        pin->mutation=false; /* an ordinary pin: ua_unpin retires the prepared debits */
        if (!err && !blocked) return 0;
        ua_unpin(u,pin);
        if (err) return err;
        /* Another task's pin of VA: wait for it holding nothing here. */
        for (;;) {
            if (fault_cancelled(u)) return u->closing?-EFAULT:-EINTR;
            if (!g_current || g_current->preempt_holds) return -EBUSY;
            task_sleep_ms(1);
            int other=pin_prepared_other(u,0,va);
            if (other<0) return other;
            if (!other) break;
        }
    }
}
int ua_pin_store(struct uaddr *u, const struct ua_pin *pin, uint32_t va, const void *src, uint32_t bytes)
{
    const uint8_t *from=src;
    if (!u || !pin || pin->mutation || va<pin->base || va>pin->end || bytes>pin->end-va) return -EFAULT;
    while (bytes) {
        uint32_t *p=va<pin->prepared_end ? pte(u,va,false) : 0;
        if (!p || (*p&(PTE_P|PTE_OWN|PTE_SHARED))!=(PTE_P|PTE_OWN)) return -EFAULT;
        uint32_t off=va&(PAGE_SIZE-1), n=PAGE_SIZE-off;
        if (n>bytes) n=bytes;
        memcpy((uint8_t *)P2V((*p&~(PAGE_SIZE-1))+off),from,n);
        /* As a write fault does: a kept swap copy no longer matches. */
        struct mm_page_descriptor *d=pmm_descriptor?pmm_descriptor(*p&~4095u):0;
        if (d) d->dirty_epoch=d->dirty_epoch==UINT32_MAX?1:d->dirty_epoch+1;
        va+=n; from+=n; bytes-=n;
    }
    return 0;
}

/* ---- fx-i915 round 9: long-lived pins and the change notifier --------------
 * uaddr.h has the contract. Linux keeps a FOLL_PIN page by its page
 * reference (mm/gup.c try_grab_folio, GUP_PIN_COUNTING_BIAS) and frees it at
 * unpin_user_pages when the mapping went meanwhile; here the frame's holds
 * (the count reclaim's queue already uses: frame_put keeps a held frame and
 * the last release frees it, ua_page_release) and the descriptor's pins
 * (reclaim, spare_keep and pmm_free leave a pinned frame alone) do the same.
 * slot_clear drops the frame's owner when its range goes, so a held frame
 * past its range is no slot's and nothing pages it. */
struct ua_user_pin {
    uint32_t pages;
    size_t bytes;
    struct ua_frame *frames[];
};
static ua_user_notifier user_notifier;
static struct ua_user_stats user_stats;
void ua_set_user_notifier(ua_user_notifier fn) { user_notifier = fn; }
void ua_user_get_stats(struct ua_user_stats *out)
{
    uint32_t flags = irq_save();
    *out = user_stats;
    irq_restore(flags);
}
/* Before a mutation of [base, end): no space lock is held yet, so the
 * notifier may wait (i915 waits for the object's GPU work). */
static void user_notify(struct uaddr *u, uint32_t base, uint32_t end, bool exiting)
{
    ua_user_notifier fn = user_notifier;
    if (!fn || !u->identity || end <= base) return;
    user_stats.notifications++;
    fn(u->identity, base, end, exiting);
}
static bool user_area(const struct ua_extent *e, bool write)
{
    return object_area(e) && !e->shared.object && e->backing->kind == MM_BACKING_PRIVATE &&
        !e->preparing && (e->prot & PROT_READ) && (!write || (e->prot & PROT_WRITE)) &&
        e->kind != UA_GUARD;
}
int ua_user_plain(struct uaddr *u, uint32_t base, uint32_t bytes)
{
    uint32_t end;
    if (!u || !span(base, bytes, &end) || base < PAGE_SIZE) return 0;
    struct ua_pin walk; walk_hold(u, &walk);
    int plain = 1;
    for (uint32_t va = PAGE_ALIGN_DOWN(base); plain && va < end; va += PAGE_SIZE) {
        walk_step();
        if (!user_area(ua_find(u, va), false)) plain = 0;
    }
    walk_drop(u, &walk);
    return plain;
}
/* One frame's hold goes; the frame is freed when its range went meanwhile
 * (no slot refers to it: refs 0), as ua_page_release frees a page-out's. */
static bool user_release_frame(struct ua_frame *f)
{
    uint32_t flags = irq_save();
    struct mm_page_descriptor *d = frame_descriptor(f);
    if (d && d->pins) d->pins--;
    if (f->holds) f->holds--;
    if (f->refs || f->holds) { irq_restore(flags); return false; }
    uint32_t swap = frame_retire(f);
    irq_restore(flags);
    if (swap && pager_slot_free) pager_slot_free(swap);
    mm_free(f->phys, MM_USER_PRIVATE);
    kfree(f);
    return true;
}
static void user_record_free(struct ua_user_pin *rec)
{
    if (rec->bytes > KHEAP_MAX_REQUEST) kpages_free(rec, rec->bytes);
    else kfree(rec);
}
void ua_user_unpin(struct ua_user_pin *pin)
{
    if (!pin) return;
    uint32_t orphans = 0;
    for (uint32_t i = 0; i < pin->pages; i++) {
        if (user_release_frame(pin->frames[i])) orphans++;
        if (!((i + 1) & 15u)) kpreempt_point();
    }
    uint32_t flags = irq_save();
    user_stats.unpins++;
    user_stats.pages_live -= pin->pages;
    user_stats.pages_orphaned += orphans;
    irq_restore(flags);
    user_record_free(pin);
}
int ua_user_pin(struct uaddr *u, uint32_t base, uint32_t pages, bool write, uint32_t *phys,
                struct ua_user_pin **out)
{
    *out = 0;
    uint32_t end;
    if (!u || !phys || !pages || (base & (PAGE_SIZE - 1)) || pages > (CIUKI_MMAP_LIMIT >> 12) ||
        !span(base, pages * PAGE_SIZE, &end) || u->closing) { user_stats.refused++; return -EFAULT; }
    size_t bytes = sizeof(struct ua_user_pin) + (size_t)pages * sizeof(struct ua_frame *);
    struct ua_user_pin *rec = bytes > KHEAP_MAX_REQUEST ? kpages_alloc(bytes) : kzalloc(bytes);
    if (!rec) { user_stats.refused++; return -ENOMEM; }
    rec->bytes = bytes;
    /* The short VA lease faults every page in (and copies zero/COW frames:
     * ua_pin), keeps unmap and protection changes out while the holds are
     * taken, then goes; the holds keep the frames. */
    struct ua_pin lease;
    int err = ua_pin(u, &lease, base, pages * PAGE_SIZE, write);
    bool leased = !err;
    for (uint32_t i = 0; !err && i < pages; i++) {
        uint32_t va = base + i * PAGE_SIZE;
        struct ua_extent *e = ua_find(u, va);
        struct ua_frame *f = user_area(e, write) ? area_slot(e, va)->frame : 0;
        uint32_t *entry = f ? pte(u, va, false) : 0;
        if (!f || f->zero || f->refs != 1 || !entry || (*entry & ~4095u) != f->phys) { err = -EFAULT; break; }
        uint32_t flags = irq_save();
        f->holds++;
        struct mm_page_descriptor *d = frame_descriptor(f);
        if (d) d->pins++;
        irq_restore(flags);
        rec->frames[rec->pages++] = f;
        phys[i] = f->phys;
        if (!((i + 1) & 15u)) kpreempt_point();
    }
    if (leased) ua_unpin(u, &lease);
    if (err) {
        for (uint32_t i = 0; i < rec->pages; i++) (void)user_release_frame(rec->frames[i]);
        user_record_free(rec);
        user_stats.refused++;
        return err;
    }
    uint32_t flags = irq_save();
    user_stats.pins++;
    user_stats.pages_pinned += pages;
    user_stats.pages_live += pages;
    irq_restore(flags);
    *out = rec;
    return 0;
}

static int transfer_plain(const struct uaddr *u, uint32_t va, void *buffer, uint32_t bytes, bool write, bool supervisor,
                          uint32_t *at);
/* Part 14 (review r2 findings 2 and 4): all or nothing (the ordinary runs
 * are checked whole first, a window error is -EFAULT), and *at names the
 * first byte that failed (ua_user_read_at). */
static int transfer(const struct uaddr *u, uint32_t va, void *buffer, uint32_t bytes, bool write, bool supervisor,
                    uint32_t *at)
{
    if (!ua_trap_overlap(u, va, bytes) || va >= CIUKI_MAIN_STACK_LIMIT || bytes > CIUKI_MAIN_STACK_LIMIT - va)
        return transfer_plain(u, va, buffer, bytes, write, supervisor, at);
    uint8_t *b = buffer;
    uint32_t prot = PROT_READ | (write ? PROT_WRITE : 0);
    if (!runs_accessible(u, va, bytes, prot, supervisor ? 0u : prot, at)) return -EFAULT;
    while (bytes) {
        bool trapped;
        uint32_t n = trap_run(u, va, bytes, prot, &trapped);
        int e = trapped ? trap_access(u, va, b, n, write, 0) : transfer_plain(u, va, b, n, write, supervisor, at);
        if (e && trapped) {
            if (at) *at = va;
            e = -EFAULT;                         /* the window's own errno stays with the _part copies */
        }
        if (e) return e;
        va += n; b += n; bytes -= n;
    }
    return 0;
}
static int transfer_plain(const struct uaddr *u, uint32_t va, void *buffer, uint32_t bytes, bool write, bool supervisor,
                          uint32_t *at)
{
    if (at) *at = va;
    if (va < (u->win32 ? CIUKI_W32_LOW : CIUKI_IMAGE_BASE) || va >= CIUKI_MAIN_STACK_LIMIT ||
        bytes > CIUKI_MAIN_STACK_LIMIT - va)
        return -EFAULT;
    struct uaddr *owner=(struct uaddr *)u;
    struct ua_pin transaction={.base=va,.end=va+bytes,.mutation=true,.task=g_current,.next=owner->pins};
    owner->pins=&transaction;
    unsigned pages=0; int result=0;
    /* Check the complete range after reserving it: a concurrent protection
     * change cannot invalidate permission checks while resolution sleeps. */
    if (!supervisor && !ua_range(u,va,bytes,PROT_READ | (write ? PROT_WRITE : 0))) {
        if (at) *at = first_denied(u, va, bytes, PROT_READ | (write ? PROT_WRITE : 0));
        ua_unpin(owner,&transaction);
        return -EFAULT;
    }
    uint8_t *b = buffer;
    while (bytes) {
        if (at) *at = va;                        /* Part 14: the page being resolved */
        result=resolve_page(owner,va,write,supervisor); if(result)break;
        uint32_t *p = pte((struct uaddr *)u, va, false);
        if (!p || !(*p & PTE_OWN)) { result=-EFAULT; break; }
        uint32_t off = va & (PAGE_SIZE - 1), n = PAGE_SIZE - off;
        if (n > bytes)
            n = bytes;
        uint8_t *physical = P2V((*p & ~(PAGE_SIZE - 1)) + off);
        if (write) memcpy(physical, b, n);
        else memcpy(b, physical, n);
        va += n;
        b += n;
        bytes -= n;
        /* 16 direct-map copies * 8 us = 128 us, with the whole range
         * reserved against unmap/protect until the copy ends. */
        if (!(++pages & 15u)) kpreempt_point();
    }
    ua_unpin(owner,&transaction);
    return result;
}

int ua_read(const struct uaddr *u, void *dst, uint32_t src, uint32_t bytes)
{
    return transfer(u, src, dst, bytes, false, true, 0);
}

int ua_write(const struct uaddr *u, uint32_t dst, const void *src, uint32_t bytes)
{
    return transfer(u, dst, (void *)src, bytes, true, true, 0);
}

int ua_user_read(const struct uaddr *u, void *dst, uint32_t src, uint32_t bytes)
{ return transfer(u,src,dst,bytes,false,false,0); }
int ua_user_read_at(const struct uaddr *u, void *dst, uint32_t src, uint32_t bytes, uint32_t *at)
{ return transfer(u,src,dst,bytes,false,false,at); }
/* fx-tdfxfin Part 15 (review r3 finding 2): transfer_plain's prologue
 * (bounds, the pin transaction, the whole range's user read/write rights)
 * and then its resolution of every page in ascending order, without
 * copying. Under a preemption hold (a trapped window's executor runs under
 * the board's lock) resolve_page refuses a page that would need a frame,
 * a swap-in or a section fault (-EBUSY), and nothing else can change a
 * page between this check and the copy; so a store that passes it writes
 * every byte, and one that fails it has written none, as the processor's
 * store leaves no state on a page fault (Intel SDM Vol. 3A 6.5). */
int ua_user_write_ready(const struct uaddr *u, uint32_t va, uint32_t bytes, uint32_t *at)
{
    if (at) *at = va;
    if (!u || va < (u->win32 ? CIUKI_W32_LOW : CIUKI_IMAGE_BASE) || va >= CIUKI_MAIN_STACK_LIMIT ||
        bytes > CIUKI_MAIN_STACK_LIMIT - va)
        return -EFAULT;
    struct uaddr *owner=(struct uaddr *)u;
    struct ua_pin transaction={.base=va,.end=va+bytes,.mutation=true,.task=g_current,.next=owner->pins};
    owner->pins=&transaction;
    unsigned pages=0; int result=0;
    if (!ua_range(u,va,bytes,PROT_READ | PROT_WRITE)) {
        if (at) *at = first_denied(u, va, bytes, PROT_READ | PROT_WRITE);
        result=-EFAULT;
    }
    for (uint32_t p=va; !result && p-va<bytes; p=(p|(PAGE_SIZE-1))+1u) {
        if (at) *at = p;                         /* the page being resolved, as transfer_plain names it */
        result=resolve_page(owner,p,true,false); if (result) break;
        uint32_t *entry = pte(owner, p, false);
        if (!entry || !(*entry & PTE_OWN)) { result=-EFAULT; break; }
        if (!(++pages & 15u)) kpreempt_point();
    }
    ua_unpin(owner,&transaction);
    return result;
}
/* Part 15 (review r3 finding 2): all or nothing, as the processor's store:
 * every page is made ready first (a page-split store whose later page is
 * refused leaves the earlier one unwritten), then the bytes move. */
int ua_user_write_at(const struct uaddr *u, uint32_t dst, const void *src, uint32_t bytes, uint32_t *at)
{
    int e = ua_user_write_ready(u, dst, bytes, at);
    return e ? e : transfer(u,dst,(void *)src,bytes,true,false,at);
}

static uint32_t sample_page(struct uaddr *u, uint32_t va, uint32_t restore, bool exports)
{
    if (!u || va >= CIUKI_MAIN_STACK_LIMIT || (va & (PAGE_SIZE - 1))) return 0;
    uint32_t *p = pte(u, va, false);
    if (!p) return 0;
    if (restore) {
        /* No remap or context switch can intervene. Only restore the same
         * present RAM mapping. Preserve hardware-updated A/D bits. */
        if (((*p ^ restore) & ~(PTE_A | PTE_D)) != PTE_U) return 0;
        *p |= PTE_U;
    } else {
        const struct ua_extent *e = ua_find(u, va);
        if (!e || u->closing || e->kind != UA_W32 || !(e->prot & PROT_READ) ||
            (exports ? (e->w32_type != W32_MEM_IMAGE || e->w32_allocation != CIUKI_W32_NT_GATE - PAGE_SIZE ||
                        (e->prot & PROT_WRITE)) : (e->prot & PROT_EXEC)) ||
            e->w32_state != W32_MEM_COMMIT ||
            (e->w32_protect & W32_PAGE_GUARD) ||
            (*p & (PTE_P | PTE_U | PTE_OWN)) != (PTE_P | PTE_U | PTE_OWN))
            return 0;
        restore = *p;
        *p &= ~PTE_U;
    }
    flush(u, va);
    return restore;
}
uint32_t ua_sample_page(struct uaddr *u, uint32_t va, uint32_t restore)
{
    return sample_page(u, va, restore, false);
}
uint32_t ua_sample_export_page(struct uaddr *u, uint32_t va)
{
    return sample_page(u, va, 0, true);
}

int ua_user_read_resident(const struct uaddr *u, void *dst, uint32_t src, uint32_t bytes)
{
    if (!u || bytes > 256) return -EFAULT;
    uint32_t flags = irq_save();
    bool readable = !u->closing && ua_range(u, src, bytes, PROT_READ);
    /* Validate the complete bounded span before copying anything. The UP
     * kernel cannot unmap/reclaim these frames in this IF-clear section. */
    uint32_t at = src, left = bytes;
    while (readable && left) {
        const struct ua_extent *e = ua_find(u, at);
        uint32_t *p = pte((struct uaddr *)u, at, false);
        /* Driver-owned UA_SHARED pages can name MMIO even without a fault
         * callback. Image/section RAM uses the separate UA_W32 mappings. */
        if (e->kind == UA_SHARED || !p ||
            (*p & (PTE_P | PTE_U | PTE_OWN)) != (PTE_P | PTE_U | PTE_OWN)) {
            readable = false; break;
        }
        uint32_t n = PAGE_SIZE - (at & (PAGE_SIZE - 1));
        if (n > left) n = left;
        at += n; left -= n;
    }
    if (readable) {
        uint8_t *out = dst; at = src; left = bytes;
        while (left) {
            uint32_t *p = pte((struct uaddr *)u, at, false);
            uint32_t off = at & (PAGE_SIZE - 1), n = PAGE_SIZE - off;
            if (n > left) n = left;
            memcpy(out, P2V((*p & ~(PAGE_SIZE - 1)) + off), n);
            at += n; out += n; left -= n;
        }
    }
    irq_restore(flags);
    return readable ? 0 : -EFAULT;
}

int ua_user_write(const struct uaddr *u, uint32_t dst, const void *src, uint32_t bytes)
{ return transfer(u,dst,(void *)src,bytes,true,false,0); }

static int zero_range(struct uaddr *u, uint32_t base, uint32_t end)
{
    while (base < end) {
        struct ua_extent *e=ua_find(u,base);
        struct ua_slot *slot=object_area(e)?area_slot(e,base):0;
        if (!slot || (!slot->frame && !(slot->flags&SLOT_SWAPPED))) return 0; /* untouched tail is zero */
        int err=resolve_page(u,base,true,true); if (err) return err;
        uint32_t *p = pte(u, base, false);
        uint32_t n = PAGE_SIZE - (base & (PAGE_SIZE - 1));
        if (n > end - base)
            n = end - base;
        memset(P2V((*p & ~(PAGE_SIZE - 1)) + (base & (PAGE_SIZE - 1))), 0, n);
        base += n;
    }
    return 0;
}

int32_t ua_brk(struct uaddr *u, uint32_t end)
{
    if (u->win32) return -EPERM;
    if (!end)
        return (int32_t)u->brk;
    if (end < u->heap_base || end >= CIUKI_HEAP_LIMIT)
        return -EINVAL;
    uint32_t old = u->brk, old_page = PAGE_ALIGN_UP(old), new_page = PAGE_ALIGN_UP(end);
    if (end == old)
        return (int32_t)old;
    if (new_page < old_page)
        user_notify(u, new_page, old_page, false);   /* fx-i915 round 9: the heap's tail goes */
    if (pinned(u, end < old ? end : old, end > old ? end : old))
        return -EBUSY;
    if (end > old) {
        /* Existing partially exposed pages must remain writable. */
        if (old_page > old && !ua_range(u, old, old_page - old, PROT_WRITE))
            return -EBUSY;
        if (new_page > old_page) {
            int err = ua_map_at(u, old_page, new_page - old_page, PROT_READ | PROT_WRITE,
                                PROT_READ | PROT_WRITE, UA_HEAP, 0);
            if (err)
                return err == -EINVAL ? -ENOMEM : err;
        }
        /* Fresh pages were zeroed before publication. Only a previously
         * exposed tail can contain old heap bytes; it is < one page. */
        int err=zero_range(u, old, end < old_page ? end : old_page);
        if (err) { if (new_page>old_page) remove_range(u,old_page,new_page); return err; }
    } else if (new_page < old_page) {
        struct ua_extent *l, *r;
        int err = prepare_split(u, new_page, old_page, true, &l, &r);
        if (err)
            return err;
        split(u, new_page, l);
        split(u, old_page, r);
        remove_range(u, new_page, old_page);
    }
    u->brk = end;
    return (int32_t)end;
}

void ua_release_owner(struct uaddr *u, uint32_t owner)
{
    if (!owner) return;
    for (;;) {
        struct ua_pin walk; walk_hold(u,&walk);
        struct ua_extent *e = u->head;
        while (e && e->owner != owner) { walk_step(); e = e->next; }
        walk_drop(u,&walk);
        if (!e) break;
        uint32_t base = e->base, end = e->end;
        user_notify(u, base, end, false);   /* fx-i915 round 9: a thread's own mapping goes */
        if (pinned(u, base, end))
            panic("uaddr: releasing pinned thread mapping");
        remove_range(u, base, end);
    }
}

void ua_destroy(struct uaddr *u)
{
    if (!u->as.pd_phys)
        return;
    if (u->pins)
        panic("uaddr: destroy with live pins");
    /* fx-i915 round 9: exit_mmap's mmu_notifier_release, before anything goes. */
    user_notify(u, u->win32 ? CIUKI_W32_LOW : CIUKI_IMAGE_BASE, CIUKI_MAIN_STACK_LIMIT, true);
    u->closing=true;
    for (;;) {
        bool busy=false;
        for (struct ua_extent *e=u->head;e;e=e->next) {
            walk_step(); if (e->backing && e->backing->busy) { busy=true; break; }
        }
        if (!busy) break;
        task_sleep_ms(1); /* rewalk; no area pointer survives the sleep */
    }
    if (read_cr3() == u->as.pd_phys)
        panic("uaddr: destroy active process");
    remove_range(u, u->win32 ? CIUKI_W32_LOW : CIUKI_IMAGE_BASE, CIUKI_MAIN_STACK_LIMIT);
    spare_drain(u);
    as_destroy(&u->as);
}

/* Syscalls pin their output before a filesystem/mutex lock and copy under
 * it (byte_io, stat, getdents, channel and input receive). The caller's own
 * prepared pin already excludes unmap, protection and alias changes and keeps
 * its pages resident (private when pinned for write), so the copy needs no
 * second pin. A second pin would wait for a peer thread's metadata walk, and
 * under a preemption hold that wait is refused with EBUSY. Long metadata
 * walks hold a whole-space mutation pin across their service points, so a
 * peer preempted there can make read()/stat() fail with EBUSY. */
static bool own_pin_covers(const struct uaddr *u, uint32_t base, uint32_t bytes, bool write)
{
    uint32_t end = base + bytes; /* ua_range bounded it below the stack limit */
    for (const struct ua_pin *p = u->pins; p; p = p->next)
        if (p->task == g_current && !p->mutation && (p->write || !write) &&
            base >= p->base && end <= p->end && end <= p->prepared_end)
            return true;
    return false;
}

extern int copy_user(void *dst, const void *src, uint32_t bytes);
static int copy_from_plain(void *dst, uint32_t src, uint32_t bytes);
static int copy_to_plain(uint32_t dst, const void *src, uint32_t bytes);
/* fx-tdfxfin Part 13: the runs of a user range, ordinary memory through
 * `plain`, the trapped window's pages through the add-in. Part 14 (review
 * r2 finding 4): the ordinary runs are checked whole before any run moves
 * (an inaccessible page: -EFAULT, nothing moved), and without `done` (the
 * plain copy_*_user) a window error is -EFAULT. */
static int copy_part(uint32_t user, uint8_t *kernel, uint32_t bytes, bool to_user, uint32_t *done)
{
    struct process *p = proc_current();
    if (done) *done = 0;
    if (!p || !ua_trap_overlap(p->memory, user, bytes) || user >= CIUKI_MAIN_STACK_LIMIT ||
        bytes > CIUKI_MAIN_STACK_LIMIT - user)
        return to_user ? copy_to_plain(user, kernel, bytes) : copy_from_plain(kernel, user, bytes);
    uint32_t prot = PROT_READ | (to_user ? PROT_WRITE : 0);
    if (!runs_accessible(p->memory, user, bytes, prot, prot, 0)) return -EFAULT;
    while (bytes) {
        bool trapped;
        uint32_t n = trap_run(p->memory, user, bytes, prot, &trapped);
        int e;
        if (trapped) {
            e = trap_access(p->memory, user, kernel, n, to_user, done);
            if (e && !done) e = -EFAULT;
        } else {
            e = to_user ? copy_to_plain(user, kernel, n) : copy_from_plain(kernel, user, n);
            if (!e && done) *done += n;
        }
        if (e) return e;
        user += n; kernel += n; bytes -= n;
    }
    return 0;
}
int copy_from_user_part(void *dst, uint32_t src, uint32_t bytes, uint32_t *done)
{
    return copy_part(src, dst, bytes, false, done);
}
int copy_to_user_part(uint32_t dst, const void *src, uint32_t bytes, uint32_t *done)
{
    return copy_part(dst, (uint8_t *)(uintptr_t)src, bytes, true, done);
}
int copy_from_user(void *dst, uint32_t src, uint32_t bytes)
{
    return copy_part(src, dst, bytes, false, 0);
}
int copy_to_user(uint32_t dst, const void *src, uint32_t bytes)
{
    return copy_part(dst, (uint8_t *)(uintptr_t)src, bytes, true, 0);
}
static int copy_from_plain(void *dst, uint32_t src, uint32_t bytes)
{
    struct process *p = proc_current();
    if (!p || !ua_range(p->memory, src, bytes, PROT_READ))
        return -EFAULT;
    if (own_pin_covers(p->memory, src, bytes, false))
        return copy_user(dst, (const void *)(uintptr_t)src, bytes);
    struct ua_pin pin;
    int err=ua_pin(p->memory,&pin,src,bytes,false);
    if (err) return err;
    err=copy_user(dst,(const void *)(uintptr_t)src,bytes);
    ua_unpin(p->memory,&pin); return err;
}

static int copy_to_plain(uint32_t dst, const void *src, uint32_t bytes)
{
    struct process *p = proc_current();
    if (!p || !ua_range(p->memory, dst, bytes, PROT_READ | PROT_WRITE))
        return -EFAULT;
    if (own_pin_covers(p->memory, dst, bytes, true))
        return copy_user((void *)(uintptr_t)dst, src, bytes);
    struct ua_pin pin;
    int err=ua_pin(p->memory,&pin,dst,bytes,true);
    if (err) return err;
    err=copy_user((void *)(uintptr_t)dst,src,bytes);
    ua_unpin(p->memory,&pin); return err;
}

/* Every mapped extent holds a ref; splitting preserves maximum rights and
 * backing identity. Failed page-table preparation rolls back the whole map. */
int32_t ua_map_shared(struct uaddr *u, uint32_t bytes,
                       uint32_t prot, uint32_t maximum, const struct ua_shared *shared)
{
    if (!bytes || (bytes & (PAGE_SIZE - 1)) || !shared ||
        !shared->object || !shared->retain || !shared->release || !shared->page ||
        (shared->fault && bytes > (64u << 20)) || /* a revoke walks one area with IRQs off */
        (prot != PROT_READ && prot != (PROT_READ | PROT_WRITE)) ||
        (maximum != PROT_READ && maximum != (PROT_READ | PROT_WRITE))) return -EINVAL;
    if (prot & ~maximum) return -EACCES;
    uint32_t base = first_fit(u, bytes);
    if (!base) return -ENOMEM;
    int err = ua_map_at(u, base, bytes, PROT_NONE, maximum, UA_SHARED, 0);
    if (err) return err;
    struct ua_extent *e = ua_find(u, base);
    e->preparing = true;
    e->shared = *shared;
    e->shared.retain(e->shared.object);
    for (uint32_t off = 0; off < bytes; off += PAGE_SIZE) {
        uint32_t *p = pte(u, base + off, true);
        if (!p) { remove_range(u, base, base + bytes); return -ENOMEM; }
        uint32_t frame = shared->page(shared->object, off / PAGE_SIZE);
        /* A lazy shared page may be absent (0, it faults in). Device
         * pages may also carry their memory type in PCD/PWT. */
        if (shared->fault && !frame) {
            /* Stable RAM reserves its prepared page table too. A nonpresent
             * shared marker stops partial unmap from freeing that table
             * while untouched pages remain; first touch never allocates,
             * including under a preemption hold. It owns no data PTE yet. */
            if (stable_shared(shared)) *p=PTE_SHARED;
            continue;
        }
        *p = (frame & ~(PAGE_SIZE - 1)) | (shared->fault ? frame & (PTE_PCD | PTE_PWT) : 0) | PTE_OWN | PTE_SHARED;
        u->backing++;
        if(u->backing>u->peak_backing)u->peak_backing=u->backing;
        /* One mapping/table allocation per page, <=18 us; batch <=288 us. */
        if (!((off / PAGE_SIZE + 1) & 15u)) kpreempt_point();
    }
    protect_pages(u, base, base + bytes, prot);
    e->prot = prot; e->preparing = false;
    return (int32_t)base;
}

/* The Win32 layer owns allocation identity; this backend reuses the native
 * eager page accounting and rollback. No metadata/backing is published until
 * every allocation succeeds. Existing PTE_NEW bits are cleared at publication. */
static void w32_coalesce(struct uaddr *u, uint32_t base, uint32_t end)
{
    struct ua_extent *e=ua_lower_bound(u,base);
    if (e && e->previous) e=e->previous;
    for (; e && e->next && e->base<=end;) {
        walk_step();
        struct ua_extent *n = e->next;
        if (e->kind == UA_W32 && n->kind == UA_W32 && e->end == n->base &&
            e->w32_allocation == n->w32_allocation && e->w32_state == n->w32_state &&
            e->w32_protect == n->w32_protect && e->owner == n->owner &&
            e->w32_locked == n->w32_locked && e->w32_type == n->w32_type &&
            e->generation == n->generation && e->backing==n->backing &&
            e->page_index+(e->end-e->base)/PAGE_SIZE==n->page_index) {
            extent_remove(u,n); e->end = n->end;
            object_detach(n); u->extents--; kfree(n);
        } else e = n;
    }
}

static int w32_change_once(struct uaddr *u, uint32_t base, uint32_t bytes, uint32_t operation,
                           uint32_t protect, uint32_t native, bool internal, uint32_t *deficit)
{
    uint32_t end;
    if (!u->win32 || !span(base, bytes, &end) || end > CIUKI_W32_QUEUE_STATUS + PAGE_SIZE)
        return -EINVAL;
    if (pinned(u, base, end)) return -EBUSY;
    struct ua_extent *first = ua_find(u, base);
    if (!first || first->kind != UA_W32) return -EEXIST;
    for (uint32_t va = base; va < end;) {
        struct ua_extent *e = ua_find(u, va);
        if (!e || e->kind != UA_W32 || e->w32_allocation != first->w32_allocation)
            return -EEXIST;
        if (e->w32_locked && !internal) return -EACCES;
        if (operation == W32_VM_PROTECT && e->w32_state != W32_MEM_COMMIT)
            return -EEXIST;
        va = e->end < end ? e->end : end;
    }
    /* fx-i915 round 9: decommit and protection changes of committed pages. */
    if (operation == W32_VM_FREE || operation == W32_VM_PROTECT) user_notify(u, base, end, false);
    struct ua_extent *l, *r;
    int err = prepare_split(u, base, end, false, &l, &r);
    if (err) return err;
    struct ua_pin transaction = { .base = 0, .end = CIUKI_MAIN_STACK_LIMIT,
        .mutation = true, .next = u->pins };
    u->pins = &transaction;
    if (operation == W32_VM_ALLOC) err = reserve_pages(u, base, end, deficit);
    if (err) { ua_unpin(u, &transaction); kfree(l); kfree(r); return err; }
    split(u, base, l); split(u, end, r);
    for (struct ua_extent *e = ua_lower_bound(u,base); e && e->base<end; e = e->next) {
        walk_step();
        if (e->base < base || e->end > end) continue;
        if (operation == W32_VM_FREE) {
            ww_cancel(u->identity, e->generation, e->base, e->end);
            free_pages(u, e->base, e->end, false);
            if (object_area(e)) for (uint32_t va=e->base;va<e->end;va+=PAGE_SIZE) {
                spare_keep(u,e,va);
                slot_clear(e->backing,e->page_index+(va-e->base)/PAGE_SIZE);
                if (!(((va-e->base)/PAGE_SIZE+1)&15u)) kpreempt_point();
            }
            e->w32_state = W32_MEM_RESERVE; e->w32_protect = 0; e->prot = 0;
        } else if (operation == W32_VM_PROTECT || e->w32_state != W32_MEM_COMMIT) {
            protect_pages(u, e->base, e->end, native);
            e->w32_state = W32_MEM_COMMIT; e->w32_protect = protect; e->prot = native;
        } else {
            /* Commit of an already committed page preserves its protection. */
            protect_pages(u, e->base, e->end, e->prot);
        }
    }
    w32_coalesce(u,base,end);
    ua_unpin(u, &transaction);
    return 0;
}
/* VirtualAlloc(MEM_COMMIT) retries from scratch after a capacity recheck
 * outside the whole-space pin. */
int ua_w32_change(struct uaddr *u, uint32_t base, uint32_t bytes,
                  uint32_t operation, uint32_t protect, uint32_t native, bool internal)
{
    for (unsigned round = 0;;) {
        uint32_t deficit = 0;
        int err = w32_change_once(u, base, bytes, operation, protect, native, internal, &deficit);
        if (err != -ENOMEM || !commit_retry(deficit, &round)) return err;
    }
}

int ua_w32_release(struct uaddr *u, uint32_t base, bool internal)
{
    struct ua_extent *e = ua_find(u, base);
    if (!e || e->kind != UA_W32 || e->w32_allocation != base || e->base != base)
        return -EEXIST;
    struct ua_pin walk; walk_hold(u,&walk);
    uint32_t end = base;
    for (struct ua_extent *it = e; it && it->w32_allocation == base; it = it->next) {
        walk_step();
        if (!internal && (it->w32_locked || it->w32_type != W32_MEM_PRIVATE)) {
            walk_drop(u,&walk); return -EACCES;
        }
        end = it->end;
    }
    walk_drop(u,&walk);
    user_notify(u, base, end, false);       /* fx-i915 round 9: MEM_RELEASE */
    if (pinned(u, base, end)) return -EBUSY;
    /* fx-hlplay round 4: MEM_RELEASE of a private reservation feeds the
     * kept-page list as MEM_DECOMMIT does (a C runtime or the program
     * releasing and reallocating a block each frame). Each committed page's
     * translation goes first, then its frame and charge move to the list;
     * remove_range frees the rest. The mutation pin keeps other pins and
     * Win32 transactions of the space out while this walk yields. */
    if (u->spares<UA_SPARE_PAGES && !u->closing && !(ledger_pressure && ledger_pressure())) {
        struct ua_pin transaction = { .base = 0, .end = CIUKI_MAIN_STACK_LIMIT,
            .mutation = true, .next = u->pins };
        u->pins = &transaction;
        for (struct ua_extent *it = e; it && it->base < end && u->spares < UA_SPARE_PAGES; it = it->next) {
            walk_step();
            if (!object_area(it) || it->w32_state != W32_MEM_COMMIT || !spare_area(u,it)) continue;
            for (uint32_t va = it->base; va < it->end && u->spares < UA_SPARE_PAGES; va += PAGE_SIZE) {
                uint32_t *entry = pte(u, va, false);
                if (entry && (*entry & PTE_OWN)) { u->backing--; set_pte(u, va, entry, 0); }
                spare_keep(u, it, va);
                if (!(((va - it->base) / PAGE_SIZE + 1) & 15u)) kpreempt_point();
            }
        }
        ua_unpin(u, &transaction);
    }
    remove_range(u, base, end);
    return 0;
}

/* f5-04 backend hook: section retains shared frames; private COW credits are
 * transferred exactly once to PTE_OWN. Native mappings never use this hook. */
int ua_w32_bind(struct uaddr *u,uint32_t va,uint32_t phys,uint32_t prot,bool shared)
{
    if(!u->win32 || (va&4095) || !phys || (phys&4095))return -EINVAL;
    uint32_t *p=pte(u,va,true);if(!p)return -ENOMEM;
    if((*p&PTE_OWN)&&!(*p&PTE_SHARED))return 0;
    if(!(*p&PTE_OWN))u->backing++;
    if(u->backing>u->peak_backing)u->peak_backing=u->backing;
    bool cow=shared&&!!(prot&0x80000000u);prot&=7;
    uint32_t value=phys|PTE_OWN|(shared?PTE_SHARED:0)|(cow?PTE_NEW:0);
    if(prot)value|=PTE_P|PTE_U|((prot&PROT_WRITE)&&!cow?PTE_W:0);
    set_pte(u,va,p,value);return 0;
}
int ua_w32_shared_frame(struct uaddr *u, uint32_t va, uint32_t phys, bool revoke)
{
    if (!u || !u->win32 || (va & 4095) || !phys || (phys & 4095)) return 0;
    uint32_t *pd = P2V(u->as.pd_phys);
    if (!(pd[va >> 22] & PTE_P)) return 0;
    uint32_t *p = pte(u, va, false);
    if (!p || (*p & (PTE_OWN | PTE_SHARED)) != (PTE_OWN | PTE_SHARED) || (*p & ~4095u) != phys) return 0;
    for (const struct ua_pin *pin = u->pins; pin; pin = pin->next)
        if (va < pin->end && va + PAGE_SIZE > pin->base) return -EBUSY;
    if (revoke) {
        set_pte(u, va, p, 0);
        u->backing--;
        return 0;
    }
    if (!(*p & PTE_A)) return 0;
    *p &= ~PTE_A;
    flush(u, va);
    return 1;
}
