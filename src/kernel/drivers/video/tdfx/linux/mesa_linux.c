/* SPDX-License-Identifier: MIT
 * Glue of the unmodified Linux v6.2 tdfx DRM module (tdfx_drv.c): its
 * drm_legacy_pci_init records the module's driver record and PCI id table.
 * The tdfx DRM is admitted only for a device in that table (Banshee,
 * Voodoo3, Voodoo4/5: tdfx_PCI_IDS), and reports the module's version. */
#include "ciuki_tdfx_linux.h"
#include <stdbool.h>
static const struct drm_driver *registered;
static const struct pci_device_id *table;
static bool started;
int drm_legacy_pci_init(const struct drm_driver *driver, struct pci_driver *pci)
{
    if (!driver || !pci || !pci->id_table || !(driver->driver_features & DRIVER_LEGACY)) return -22;
    registered = driver;
    table = pci->id_table;
    return 0;
}
void drm_legacy_pci_exit(const struct drm_driver *driver, struct pci_driver *pci)
{
    (void)pci;
    if (driver == registered) { registered = 0; table = 0; }
}
static void start(void)
{
    if (!started) { started = true; (void)tdfx_linux_module_init(); }
}
bool tdfx_linux_device(uint16_t vendor, uint16_t device)
{
    start();
    for (const struct pci_device_id *id = table; id && (id->vendor || id->device); id++)
        if ((id->vendor == PCI_ANY_ID || id->vendor == vendor) && (id->device == PCI_ANY_ID || id->device == device))
            return true;
    return false;
}
void tdfx_linux_version(int *major, int *minor, int *patch, const char **name)
{
    start();
    *major = registered ? registered->major : 0;
    *minor = registered ? registered->minor : 0;
    *patch = registered ? registered->patchlevel : 0;
    *name = registered ? registered->name : "";
}
