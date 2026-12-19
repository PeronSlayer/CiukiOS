/* Installed miniport lifecycle; private kernel interface. GPL-2.0-only */
#ifndef CIUKI_NDIS_INSTALLED_H
#define CIUKI_NDIS_INSTALLED_H
#include <ciuki/registry.h>
#include <ciuki/abi.h>
#include <stddef.h>
void ndis_installed_start(void);
void ndis_installed_schedule(void);
void ndis_installed_removed(const struct pci_func *);
void ndis_installed_arrived(const struct pci_func *);
int ndis_installed_isa_query(struct ciuki_isa_device *);
struct kmod_device;
int ndis_installed_isa_kmod_device(uint32_t,struct kmod_device *);
struct ndp_device;
/* Installed-package service observations for enumerator-backed devices;
 * manual ROOT devices are present by the administrator's installation. */
int ndis_installed_nonpci(const struct ndp_device *,bool *busy);
/* 0 at end; a retired slot returns 1 with id=0 so later PC Cards remain visible. */
int ndis_installed_isa_record(unsigned,struct ciuki_device_record *);
/* kmod worker hook: -ENODEV means no installed NDIS owner. */
int ndis_installed_control(const struct pci_func *,bool enabled);
void ndis_installed_device(const struct pci_func *,struct ciuki_device_record *);
const char *ndis_installed_name(const struct pci_func *);
/* fx-ndis round 12 (lead decision 1): ControlService(SERVICE_CONTROL_STOP)
 * for the installed miniport of this adapter, requested by the SYSTEM
 * driver-pack service for a DelService with SPSVCINST_STOPSERVICE.
 * 0 stopped, 1 not active, -EBUSY a control request is in progress,
 * -ETIMEDOUT the halt did not complete (contained as a fault). */
int ndis_installed_service_stop(const struct pci_func *);
/* The same service stop for a validated Configuration Manager identity. */
int ndis_installed_nonpci_stop(const struct ndp_device *);
/* Apply an already durable CM setting to a dynamically configurable ISA
 * node. A refusal leaves its restart flag set; no settings are discarded. */
int ndis_installed_isa_reconfigure(unsigned index);
/* fx-ndis round 27: the children of the bus driver running on out's
 * function (abi.h struct ciuki_device_children; version, size and the
 * function set by the caller, the rest zero). Always 0. */
int ndis_installed_children(struct ciuki_device_children *);
/* fx-ndis round 30 (lead decision 5): the same, a page of devnodes from
 * out->first (abi.h struct ciuki_device_children_page), with total. */
int ndis_installed_children_page(struct ciuki_device_children_page *);
/* fx-ndis round 30: a protocol package is loaded in a live NDIS host.
 * Round 32 (hot binding): a component is in transition in a live host
 * (its image loading, its DriverEntry or its removal running); loaded
 * components leave or join running hosts after the package transaction. */
bool ndis_installed_components_busy(void);
/* fx-ndis round 32 (agent H): a bus package for the devnode devnode_id
 * below this function is busy (its devnode's driver runs or is changing). */
int ndis_installed_devnode_busy(const struct pci_func *,const char *devnode_id);
/* fx-ndis round 33 (lead decision 2): before a package transaction deletes
 * the files of the network component it removes or replaces (leaving), the
 * running hosts unbind and unload it, synchronously (fs/sysvc.h release);
 * keep(kctx, record, bytes) receives its last written values (one call per
 * host that had newer ones). arriving: the package that comes (checked
 * alone when leaving is NULL). 0 done, 1 an image of the leaving or arriving
 * package stays held by device objects (the change completes after a
 * restart), -ETIMEDOUT the hosts did not finish, or keep's error. Until
 * ndis_installed_release_end the hosts do not compare their components
 * with the installed packages; the end schedules that comparison (a
 * transaction that failed leaves its package installed: it loads again). */
struct ndp_manifest;
int ndis_installed_component_release(const struct ndp_manifest *leaving,const struct ndp_manifest *arriving,
                                     int (*keep)(void *kctx,const void *record,size_t bytes),void *kctx);
void ndis_installed_release_end(void);
/* fx-ndis round 33 (lead decision 7): the component package whose driver
 * image has this SHA-256 (a protocol, or its virtual-miniport package of the
 * same image) waits for the restart Windows asks for: the image could not
 * load because an earlier image of the same name is held by device objects,
 * or it was removed while that image stays held; not once it loaded again. */
bool ndis_installed_component_restart(const uint8_t image_hash[32]);
/* fx-ndis round 31: host i's native record (i < NDIS_HOST_MAX), or NULL. */
struct ndis_native;
struct ndis_native *ndis_installed_native(unsigned i);
/* Passive control work outside the call-108 table mutex pins a removable
 * row. release accepts a NULL slot and is suitable for a cleanup guard. */
struct ndis_native *ndis_installed_native_acquire(unsigned i);
void ndis_installed_native_release(struct ndis_native **);
/* Serialize inventory unlink with call-108's borrowed services views.
 * unlink is short/nonblocking; it runs with the table mutex held. */
void ndis_control_inventory_detach(void (*unlink)(void *),void *);
#endif
