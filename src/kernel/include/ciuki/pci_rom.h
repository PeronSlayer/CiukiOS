/* Shared requester-bound expansion ROM snapshot. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_PCI_ROM_H
#define CIUKI_PCI_ROM_H
#include <ciuki/registry.h>

/* Thread context, consumer engines stopped. A serialized transaction claims
 * the entire decode extent, copies a validated image chain (<=64 KiB), then
 * restores config and mappings. Unassigned resources use available parent
 * bridge windows; VGA shadow requires bound-function primary ownership.
 * -EIO retains/quarantines uncertain ownership for the boot. No pointer or
 * callback into the caller is retained. */
CKM_EXPORT int pci_rom_copy(const struct pci_func *, void *, uint32_t capacity);
/* 0 only with no transaction, mapping, retained claim or restore failure. */
CKM_EXPORT int pci_rom_idle(void);
#endif
