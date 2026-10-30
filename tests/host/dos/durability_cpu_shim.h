/* Only privileged CPU operations are replaced; disk/FAT/VFS/cache are real.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DURABILITY_CPU_SHIM_H
#define CIUKI_DURABILITY_CPU_SHIM_H
#include <stdint.h>
#define CIUKI_CPU_H
void *durability_phys(uint32_t);
#define P2V(p) durability_phys(p)
#define V2P(p) ((uint32_t)(uintptr_t)(p))
uint32_t durability_irq_save(void);
void durability_irq_restore(uint32_t);
#define irq_save() durability_irq_save()
#define irq_restore(f) durability_irq_restore(f)
#endif
