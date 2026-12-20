/* fx-ndis round 33 (agent E, lead decision 6): the non-PCI NDIS candidates
 * and their Configuration Manager allocation against the kernel's resource
 * registry (the kernel glue of isa_cm.h). Private kernel interface.
 *
 * Candidates, as Windows 98's enumerators report them (isa_cm.h IDs):
 *  - ISA PnP logical devices of the shared enumerator
 *    (isapnp_inventory.h), except one a native network client leases or
 *    whose current resources another owner holds: native CiukiOS drivers
 *    keep priority, as before for PCI. Requirements: the card's resource
 *    data (one configuration per dependent function, the independent
 *    entries in each; priority good/acceptable/sub-optimal as DESIRED/
 *    NORMAL/SUBOPTIMAL); boot configuration: the current resources of an
 *    active device.
 *  - ACPI devices of the firmware inventory (call 76 records) with
 *    resources no other owner holds (smcirda.sys's SMC IrCC, ACPI\SMCF010
 *    / *SMCF010). The private firmware bridge retains the complete _CRS
 *    and _PRS streams; _SRS and readback run on the ACPI worker.
 *  - PnP BIOS nodes when ACPI does not own enumeration: current allocated
 *    and possible resources, compatible IDs, dynamic Set Node and readback
 *    through the serialized real-mode firmware broker.
 *  - Legacy (non-PnP) cards are not enumerated: they exist once a package
 *    installs one (Windows 98 Add New Hardware), with the INF's LogConfig
 *    as their basic configurations (ndis_isa_add_root). */
#ifndef CIUKI_NDIS_ISA_KERNEL_H
#define CIUKI_NDIS_ISA_KERNEL_H
#include "isa_cm.h"
#include <ciuki/registry.h>
#define NDIS_ISA_DEVICES 16u
struct ndis_isa_device {
    struct ndis_isa_identity id;
    struct ndis_cm_requirements requirements;
    struct ndis_cm_assignment boot,assignment;
    bool has_boot,allocated,pinned;
    bool settings_loaded,forced,restart,retired,missing;
    struct ndis_cm_assignment saved;
    uint32_t problem;
    const char *why;
    unsigned source;                 /* ISA PnP inventory index, firmware record id, root instance */
};
/* Rebuild the candidate table (task context; the firmware inventory must
 * have completed). 0, -ENOMEM, or -EAGAIN while the firmware walk runs. */
int ndis_isa_enumerate(void);
/* Refresh stopped firmware candidates without changing their CM indices.
 * source UINT32_MAX means the whole origin; claims must already be gone. */
int ndis_isa_requery_cached(unsigned origin,unsigned source);
unsigned ndis_isa_count(void);
void ndis_isa_pin(unsigned);
const struct ndis_isa_device *ndis_isa_get(unsigned);
/* The candidate with this device ID (case-insensitive), or NULL. */
const struct ndis_isa_device *ndis_isa_find(const char *device_id);
/* A non-PnP card a package installed: ROOT\NET\<instance>, the INF ID and
 * its LogConfig requirements (parsed by the importer's rules, isa_cm.c).
 * 0, -ENOSPC, -EEXIST. */
int ndis_isa_add_root(const char *inf_id,unsigned instance,const struct ndis_cm_requirements *);
/* The Configuration Manager's allocation of candidate i against every
 * other owner's registry claim (forced: the Resources tab's forced
 * configuration, or NULL). 0, or -EBUSY with the device's problem code
 * (NDIS_CM_PROB_*) and reason recorded in it. */
int ndis_isa_allocate(unsigned i,const struct ndis_cm_assignment *forced);
/* PIC containment requires an exclusive line even when a card can share. */
int ndis_isa_allocate_exclusive(unsigned i,const struct ndis_cm_assignment *forced);
/* The registry view the allocator uses (isa_cm.h busy): other owners'
 * live claims; context: the owner to ignore (its own claims), or NULL. */
int ndis_isa_registry_busy(void *owner,unsigned type,uint32_t start,uint32_t length,bool shared);
/* Claim, then activate, every resource of an assignment for owner; on
 * any failure nothing stays claimed (claims not yet active are released,
 * active ones quarantined, as the PCI path's claim rollback). */
struct ndis_isa_claims { int handle[NDIS_CM_ASSIGNED];gen_t generation[NDIS_CM_ASSIGNED];unsigned count; };
struct ndis_isa_restore_guard { struct ndis_isa_restore_guard *next;int handle;gen_t generation; };
int ndis_isa_claim(const struct ndis_cm_assignment *,const char *owner,struct ndis_isa_claims *);
/* The host's fault fence: every claim quarantined (the host's I/O ports,
 * IRQ line, DMA channel and memory window stay unusable until restart). */
void ndis_isa_quarantine(struct ndis_isa_claims *);
/* Activate the allocated ISA PnP tuple after all claims are active. */
int ndis_isa_activate(unsigned,const struct ndis_cm_assignment *,const struct ndis_isa_claims *);
/* Restore the enumerator's original state while the host still owns its
 * claims. Clear the live CM assignment only after every release succeeds. */
int ndis_isa_restore(const struct ndis_isa_identity *);
int ndis_isa_restore_resources(const struct ndis_isa_identity *,const char *owner,struct ndis_cm_assignment *original);
/* Reserve every part of the original tuple outside current claims across
 * sleeping firmware calls. Records grow with the tuple, charged to MM_NET. */
int ndis_isa_restore_reserve(const struct ndis_isa_identity *,const char *owner,const struct ndis_isa_claims *,
                           struct ndis_cm_assignment *,struct ndis_isa_restore_guard **);
void ndis_isa_restore_quarantine(struct ndis_isa_restore_guard *);
int ndis_isa_restore_release(struct ndis_isa_restore_guard **,registry_idle_proof_fn);
void ndis_isa_stopped(const struct ndis_isa_identity *);
int ndis_isa_release(struct ndis_isa_claims *,registry_idle_proof_fn);
bool ndis_isa_configurable(unsigned);
/* Package removal retires ForcedConfig. Firmware devices remain present
 * without a driver; a legacy root devnode disappears until reinstalled. */
int ndis_isa_retire(unsigned);
/* --- Packages on non-PCI devices (package_kernel.c) --- */
struct ndp_manifest;
struct ndis_nonpci_package { struct ndp_manifest *package;char path[240]; };
/* The enabled, verified miniport packages installed on non-PCI devices
 * (package.h ndp_device_nonpci), at most cap; release each with
 * ndis_package_release. */
unsigned ndis_package_nonpci(struct ndis_nonpci_package *,unsigned cap);
/* Root (legacy) devices from those packages: each NDP_DEVICE_NONPCI slot 4
 * package adds ROOT\NET\<function> with its INF ID and the LogConfig
 * sections recorded in its driver key (HKR\LogConfig\<NNNN>, the importer's
 * text, parsed again here). Returns the number added; a package whose
 * LogConfig does not parse is logged and skipped (CM_PROB_NO_VALID_LOG_CONF,
 * Device Manager code 27). */
unsigned ndis_isa_roots_from_packages(const struct ndis_nonpci_package *,unsigned count);
/* The installed package of candidate d: a package whose device record is
 * d's key (isa_cm.h ndis_isa_device_key) and whose INF ID ranks highest
 * against d's IDs (ndis_isa_id_rank); index into list, or -1. */
int ndis_isa_package_for(const struct ndis_isa_device *,const struct ndis_nonpci_package *,unsigned count);
/* The device's attempt-record key (keyed_attempt.h KATTEMPT_ISAPNP). */
struct kattempt_key;
int ndis_isa_attempt_key(const struct ndis_isa_device *,struct kattempt_key *);
/* Resources UI, durable boot settings, and store transport (SYSTEM only). */
struct ciuki_isa_resources;
int ndis_isa_resources(struct ciuki_isa_resources *);
int ndis_isa_settings_load(const struct ndis_isa_identity *,uint32_t *,struct ndis_cm_assignment *);
int ndis_isa_settings_save(const struct ndis_isa_identity *,uint32_t,const struct ndis_cm_assignment *);
#endif
