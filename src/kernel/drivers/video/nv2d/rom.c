/* SPDX-License-Identifier: GPL-2.0-only
 * The family borrows the shared PCI ROM owner; no private allocator/decoder. */
#include <ciuki/pci_rom.h>
#include "rom.h"
int nv2d_rom_copy(const struct pci_func *p, void *out, uint32_t capacity)
{
    return pci_rom_copy(p, out, capacity);
}
int nv2d_rom_unload_ready(void) { return pci_rom_idle(); }
