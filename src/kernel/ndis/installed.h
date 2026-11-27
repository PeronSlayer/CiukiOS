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
#endif
