/* Resource registry (docs/design/device-firmware-ownership.md).
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_REGISTRY_H
#define CIUKI_REGISTRY_H

#include <stdint.h>
#include <stdbool.h>
#include <ciuki/ckm_export.h>
#include "sync.h"

enum res_type { RES_PORT, RES_IRQ, RES_DMA, RES_MMIO };
enum res_state { RS_FIRMWARE, RS_CLAIMED, RS_ACTIVE, RS_QUIESCING, RS_RELEASED, RS_QUARANTINED,
                 RS_DISCOVERED };

struct resource {
    enum res_type type;
    uint32_t start, end;            /* inclusive start, exclusive end */
    const char *owner;
    gen_t generation;
    enum res_state state;
    bool shareable;
};

struct pci_func {
    uint8_t bus, dev, fn;
    uint16_t vendor, device, sub_vendor, sub_device;
    uint8_t class_code, subclass, prog_if, revision, header_type;
    uint8_t irq_line, irq_pin;
    uint16_t command;
    uint32_t bar[6];
};

/* Pointer-bearing private copy, never exported directly to userspace. */
struct registry_inventory_copy {
    struct resource resources[64];
    struct pci_func functions[32];
    unsigned resource_count, function_count;
    bool truncated;
    uint32_t generation;
};
CKM_EXPORT void registry_inventory(struct registry_inventory_copy *out);
uint32_t registry_generation(void);
/* fx-e500vid round 2: whether no live port reservation overlaps
 * [start, end) other than those of `except` (NULL: none excepted). Quiet. */
bool registry_port_free(uint32_t start, uint32_t end, const char *except);
/* fx-chromerec Part 9: the same query for any resource type (the VGA
 * A0000h-BFFFFh window is RES_MMIO). registry_port_free is RES_PORT. */
bool registry_range_free(enum res_type type, uint32_t start, uint32_t end, const char *except);
void registry_init(void);
CKM_EXPORT int registry_claim(enum res_type type, uint32_t start, uint32_t end, const char *owner, bool share);
/* CLAIMED rollback asserts no hardware access/work and no surviving mappings.
 * No attached IRQ is permitted. ACTIVE resources need quiesce + idle proof. */
CKM_EXPORT int registry_release(int handle, uint32_t generation);
/* Undo a successful quiesce whose owner retained its mappings and lifetime.
 * No release, replacement or quarantine may have intervened. */
int registry_quiesce_cancel(int handle, gen_t generation);
/* Diagnose live claims of an explicitly finished owner; does not reclaim. */
unsigned registry_check_leaks(const char *finished_owner);
CKM_EXPORT unsigned registry_count(void);
CKM_EXPORT const struct resource *registry_get(unsigned i);
CKM_EXPORT unsigned pci_count(void);
CKM_EXPORT const struct pci_func *pci_get(unsigned i);
/* fx-intelops round 2: config 19h of enumerated PCI-PCI bridge i, -1 otherwise. */
int pci_bridge_secondary(unsigned i);
/* Resource assignment and unique-primary proofs require the full census. */
bool pci_inventory_complete(void);
/* fx-gpuplat round 5: the size in bytes of BAR `bar` of the function with
 * f's bus/device/function (an entry of pci_get or a copy of it), measured
 * once at enumeration (registry.c pci_size_bars, Linux __pci_read_base);
 * 0 when the BAR is not implemented, could not be sized, lies above 4 GiB
 * or is the upper half of a 64-bit BAR. Round 6 (lead decision 1): every
 * function as Linux pci_read_bases sizes it: BARs 0-5 of a normal header,
 * 0-1 of a PCI-PCI bridge, 0 of a CardBus bridge, and PCI_BAR_ROM, the
 * expansion ROM (30h, or 38h of a bridge). The inventory's bar[] values
 * stay those of normal-header functions. */
#define PCI_BAR_ROM 6u
#define PCI_BAR_SLOTS 7u
CKM_EXPORT uint32_t pci_bar_bytes(const struct pci_func *f, unsigned bar);
/* Round 6: the resource flags __pci_read_base leaves for that BAR, with the
 * values of Linux include/linux/ioport.h (so the shared DRM layer's struct
 * resource takes them unchanged): 0 when it could not be sized. */
#define PCI_RES_IO 0x00000100u
#define PCI_RES_MEM 0x00000200u
#define PCI_RES_PREFETCH 0x00002000u
#define PCI_RES_READONLY 0x00004000u
#define PCI_RES_SIZEALIGN 0x00040000u
#define PCI_RES_MEM_64 0x00100000u
#define PCI_RES_DISABLED 0x10000000u
#define PCI_RES_UNSET 0x20000000u
#define PCI_RES_ROM_ENABLE 0x00000001u
CKM_EXPORT uint32_t pci_bar_flags(const struct pci_func *f, unsigned bar);
/* fx-cardbus (docs/design/pccard-cardbus.md 7): CardBus functions added
 * and removed with their card by the PC Card port (task context). add
 * returns the inventory slot; a removed slot becomes a tombstone (vendor
 * 0xffff) unless it was the last. Subscribers hear an addition after the
 * entry exists and a removal before it goes (drivers stop first). */
typedef void (*registry_pci_hotplug_fn)(const struct pci_func *f, bool added);
int registry_pci_hotplug_register(registry_pci_hotplug_fn fn);
int registry_pci_add(const struct pci_func *f, const uint32_t size[PCI_BAR_SLOTS], const uint32_t flags[PCI_BAR_SLOTS]);
int registry_pci_remove(uint8_t bus, uint8_t dev, uint8_t fn);
void registry_pci_remove_bus(uint8_t first, uint8_t last);
/* Device Manager's view changed without a claim or inventory change (a
 * 16-bit PC Card appeared or left). */
void registry_inventory_changed(void);
/* fx-pirq (docs/validation/fx-pirq.md): PCI interrupt steering as Linux
 * v6.12 arch/x86/pci/irq.c and Windows 98 do it. pci_irq_init runs once,
 * after registry_init and before any driver: it finds the BIOS IRQ routing
 * table ($PIR, $IRT) and the chipset's PIRQ router, keeps every link the
 * firmware routed, gives an unrouted link an IRQ of its bitmap, makes the
 * IRQ level-triggered in the ELCR, writes the function's Interrupt Line and
 * the inventory, and holds each steered line with a shareable registry
 * claim of owner "pci-steering" (Windows 98 "IRQ Holder for PCI Steering").
 * An IRQ an exclusive legacy owner uses (12: PS/2; 14/15: an IDE channel
 * not proven native; 3/4: a COM port the BIOS data area lists; an
 * exclusive registry claim) is never programmed, made level, held or
 * written to a line by steering; resume restores a function's boot line,
 * whatever it is. A compatibility-mode IDE function is not steered.
 * Safe mode only records: no hardware write, no inventory change, no
 * holder; its records name the IRQ a boot with steering gives each link.
 * The boot log gets the table, its entries, the router and one
 * `[pirq] fn=` record per function. */
void pci_irq_init(void);
/* After a firmware suspend, before the devices resume: the links steering
 * found routed or programmed at boot that the firmware left unrouted get
 * their IRQ back, their ELCR bits are level again, and a present
 * function's Interrupt Line register is written back where it differs
 * from the inventory. One `[pirq] resume` record. Nothing in Safe mode. */
void pci_irq_resume(void);
/* The inventory's line for a function; -ENOENT when it is not there. */
int registry_pci_set_irq_line(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t line);
/* The function has a usable INTx line (a pin, a line a PCI link can take
 * and no exclusive legacy owner has, INTx not disabled; a CardBus
 * function: its bridge's line). No route oracle: a driver whose functional
 * test sees no interrupt falls back. */
bool pci_irq_routed(const struct pci_func *function);
/* pci_irq_routed, and the PIRQ router reads back the function's line for its
 * link now (or the table hard-wires the link to it). Reads only. For a
 * driver that starts DMA only on a proved route (audio_pci_routed). */
bool pci_irq_confirmed(const struct pci_func *function);

/* ICH3-M only, read-only H-page inspection. PCI address selection writes
 * CF8 but never changes PCI configuration or acknowledges W1C status. */
struct registry_smi {
    bool supported, decoded;
    uint32_t lpc_id, pmbase_raw, smi_en, smi_sts;
    uint16_t base, gen_pmcon1, pm1_sts, pm1_en, pm1_cnt;
    uint16_t gpe0_sts, gpe0_en, tco1_sts, usb_legkey[3];
    uint8_t acpi_cntl, usb_present;
};
bool registry_smi_snapshot(struct registry_smi *);

/* Counts are cumulative except live (includes discovery, reservations and
 * quarantine). registry_count remains the occupied slot high-water mark;
 * released slots are reused with fresh generations. Owners have static or
 * otherwise pinned names. valid excludes released/quarantined handles. */
struct registry_stats {
    uint64_t claims, releases, conflicts, quarantines;
    unsigned live;
};
CKM_EXPORT bool registry_valid(int handle, gen_t generation);
int registry_discover(enum res_type type, uint32_t start, uint32_t end, const char *owner, bool share);
int registry_claim_reserved(int handle, gen_t generation, const char *owner);
CKM_EXPORT int registry_activate(int handle, gen_t generation);
typedef bool (*registry_idle_proof_fn)(int handle, gen_t generation);
/* Thread context, IF=1. Publishes QUIESCING before calling proof outside the
 * registry irq lock. Proof must stop sources, drain callbacks, establish
 * idle and revoke mappings before success. Release is barred while it runs
 * or while the claim still has an attached IRQ handler.
 * A false proof quarantines; ordinary release/reclaim cannot bypass it.
 * A stopped access lease needs a separate explicit takeover proof below. */
CKM_EXPORT int registry_quiesce(int handle, gen_t generation, registry_idle_proof_fn proof);
/* Split one idle-proven exclusive MMIO claim, atomically retaining its
 * entire extent. pieces receives left, [first,end), right handles (-1 for
 * empty sides), each CLAIMED with a fresh generation and the same owner.
 * The caller has drained writers/revoked every CPU alias before quiesce
 * completes. Activate/remap only retained subranges; an exact middle offer
 * can then pass to fbdev without freeing unrelated BO backing. Refusal
 * leaves the original quiesced claim intact. Kernel-only ownership API. */
CKM_EXPORT int registry_mmio_partition(int handle, gen_t generation, uint32_t first, uint32_t end, int pieces[3]);
/* Inverse of partition: join up to three ordered, contiguous, same-owner
 * QUIESCING exclusive MMIO pieces after all idle proofs/alias revocations.
 * Atomically retains their union, returns one fresh CLAIMED generation.
 * Empty pieces are -1. Failure preserves every piece and both outputs. */
CKM_EXPORT int registry_mmio_join(const int pieces[3], const gen_t generations[3], int *handle, gen_t *generation);
CKM_EXPORT int registry_quarantine(int handle, gen_t generation);
/* Explicit handoff of a stopped CPU access lease. The proof runs in thread
 * context, IF=1, after quarantine. Only an exact PORT/MMIO claim by the named
 * successor may consume the offer, with a fresh generation. Ordinary
 * quarantine never permits takeover; the successor name must remain pinned. */
CKM_EXPORT int registry_offer_takeover(int handle, gen_t generation, const char *successor,
                            registry_idle_proof_fn proof);
/* Atomic replacement of a proven QUIESCING exclusive MMIO lease. No other
 * reservation may overlap the new half-open range. Reuses the slot, returns
 * a fresh CLAIMED generation, and preserves the old claim/output on failure.
 * Thread context, IF=1; all mappings/work must already be retired by proof. */
CKM_EXPORT int registry_replace_mmio(int handle, gen_t generation, uint32_t start, uint32_t end,
                                   const char *successor, gen_t *next_generation);

/* Private kernel tokens for aliases under one exclusive aperture owner.
 * These pin the parent resource; they do not pin a BO, map memory, validate
 * cache attributes or arbitrate CPU/GPU access. The caller supplies those
 * lifetimes before exposing the mapping. Treat all fields as immutable. */
struct registry_mmio_view {
    int slot;
    gen_t generation;
    int parent;
    gen_t parent_generation;
    uint32_t start;
    uint32_t end;
};
typedef bool (*registry_mmio_view_proof_fn)(void *ctx);
/* Thread context, IF=1. Open requires an ACTIVE exclusive MMIO parent and a
 * nonempty contained range. Failure leaves output untouched. Parent quiesce,
 * release, replacement and offered takeover refuse outstanding aliases. */
CKM_EXPORT int registry_mmio_view_open(int parent, gen_t generation, uint32_t start, uint32_t end,
                                     struct registry_mmio_view *out);
/* Snapshot only: the owner must serialize actual access against quarantine
 * and close, and count its readers until the close proof has drained them. */
CKM_EXPORT bool registry_mmio_view_valid(const struct registry_mmio_view *view);
/* Marks draining (access invalid) before proof, outside the registry lock.
 * Proof must drain readers/writers and revoke all mappings of this view.
 * A false proof retains its pin and quarantines the parent; retry may clean
 * up the view but never revives the parent. No callback/context is retained.
 * Caller keeps its token until success; repeat/recursive close is refused. */
CKM_EXPORT int registry_mmio_view_close(const struct registry_mmio_view *view,
                                      registry_mmio_view_proof_fn proof, void *ctx);
void registry_snapshot(struct registry_stats *out);

#define IRQ_CHAIN_MAX 8u
/* fx-irqchain round 2 (lead decision 1): the stuck-line detector is Linux
 * v6.12 kernel/irq/spurious.c note_interrupt, with its numbers. Once a line
 * has an unhandled interrupt its interrupts are counted; at the 100,000th
 * the line is disabled when more than 99,900 of them were unhandled, and the
 * count starts again. An unhandled interrupt more than HZ/10 (100 ms) after
 * the previous unhandled one restarts the unhandled count at 1. A disabled
 * line is polled every HZ/10 (poll_spurious_irqs, POLL_SPURIOUS_IRQ_INTERVAL).
 * These replace the rule of 1000 consecutive unclaimed passes. */
#define IRQ_CHAIN_WINDOW 100000u
#define IRQ_CHAIN_UNHANDLED 99900u
#define IRQ_CHAIN_GAP_MS 100u
#define IRQ_CHAIN_POLL_MS 100u
typedef bool (*irq_chain_handler_t)(unsigned irq, const char *owner);
struct irq_chain_stats {
    uint64_t passes, handled, unclaimed, spurious, budget_violations;
    uint64_t max_service_us, smi_attributed;
    /* irqs_unhandled, irq_count: Linux desc->irqs_unhandled, desc->irq_count. */
    unsigned participants, irqs_unhandled, irq_count, quarantines;
    /* disabled: Linux IRQS_SPURIOUS_DISABLED. The line is masked, its members
     * stay attached with valid leases and are polled; quarantined is the
     * other, final state (a corrupt member record): masked, leases
     * quarantined, members detached. */
    bool quarantined, deferred, disabled;
    uint64_t pending_passes, async_handled, async_unclaimed;
    /* Times the detector disabled the line; poll passes made on it and how
     * many of them a member claimed. */
    uint64_t disables, polls, poll_handled;
};
/* Qualified PCI level routing only: caller validates chipset/ELCR and owns
 * an ACTIVE shareable registry IRQ claim. Fixed edge/cascade lines reject.
 * Handlers test/ack only their own source, return handled/not-mine, never
 * sleep or alter PIC/IF, and may run in the worker when draining is deferred.
 * Every callback must fit the remaining hard-IRQ budget (250 us aggregate).
 * add/remove run in thread context; removal retains peers and invalidates
 * pending callbacks before returning. Removal during a callback returns
 * -EINVAL (including self-removal); retry after it finishes. Driver context
 * stays pinned until successful removal. A handler/owner pair that is not a
 * member returns -ENOENT (fx-legacydrm round 3): never added, already
 * removed, or detached by the chain itself (quarantined line or claim, see
 * below); its callback can no longer run, so a caller whose earlier removal
 * was refused may treat -ENOENT as removed.
 *
 * trap.c retains spurious detection and exactly one EOI after this chain's
 * handler returns. A complete bounded pass leaves the PIC mask untouched.
 * Deferral masks before EOI; the worker finishes the pass and unmasks once
 * after EOI in the non-preemptible kernel. The continuation is the line's
 * own latch (work.h kwork_latch_raise; fx-irqchain, docs/design/
 * irq-continuations.md): a full work ring cannot refuse it, so a deferred
 * pass always finishes and re-arms.
 * A stuck line (round 2, the constants above) is disabled as Linux does it:
 * masked, `[irq] quarantined ... mode=poll` written for each member, and
 * every member's handler called every IRQ_CHAIN_POLL_MS with interrupts
 * off, as in an interrupt (the devices keep working, more slowly; handlers
 * need no change). The members keep their leases. irq_chain_add on a
 * disabled line restarts the detector and unmasks the line again (Linux
 * __setup_irq: "Reenable it and give it another chance").
 * Quarantine (a corrupt member record only) retains the masked line and
 * quarantines all its claims (usb-contract.md).
 * A stale/released/quarantined member alone is detached and logged; peers
 * survive, including a queued rearm. Per-member overruns use irq_budget.h. */
CKM_EXPORT_RETAINS(irq_chain, irq_chain_remove) int irq_chain_add(unsigned irq, irq_chain_handler_t handler, const char *owner);
CKM_EXPORT int irq_chain_remove(unsigned irq, irq_chain_handler_t handler, const char *owner);
/* ND14 asynchronous delivery. Only the currently executing member can publish
 * pending, after masking its qualified source. It is neither handled nor
 * not-mine. Completion must match the exact claim generation and token. */
bool irq_chain_pending(unsigned irq,int handle,gen_t,uint32_t delivery_token);
bool irq_chain_resolve_pending(unsigned irq,int handle,gen_t,uint32_t delivery_token,bool recognized);
/* Linux IRQF_ONESHOT shared-line hold. Publish only from the currently
 * executing member; complete matches its token. The last live hold rearms
 * after EOI and any chain continuation, preserving healthy peers. */
bool irq_chain_thread_hold(unsigned irq, const char *owner, uint32_t token);
bool irq_chain_thread_complete(unsigned irq, const char *owner, uint32_t token, bool recognized);
bool irq_chain_snapshot(unsigned irq, struct irq_chain_stats *out);
void irq_chain_spurious(unsigned irq);

#endif
