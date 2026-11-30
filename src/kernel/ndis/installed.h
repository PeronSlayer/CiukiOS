/* Installed miniport lifecycle; private kernel interface. GPL-2.0-only */
#ifndef CIUKI_NDIS_INSTALLED_H
#define CIUKI_NDIS_INSTALLED_H
#include <ciuki/registry.h>
#include <ciuki/abi.h>
void ndis_installed_start(void);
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
/* fx-ndis round 31: host i's native record (i < NDIS_HOST_MAX), or NULL. */
struct ndis_native;
struct ndis_native *ndis_installed_native(unsigned i);
#endif
