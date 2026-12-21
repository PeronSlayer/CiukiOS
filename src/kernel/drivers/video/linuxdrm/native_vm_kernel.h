/* Native supervisor BO aliases; one platform implementation for all DDXs.
 * Private kernel interface. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_LINUXDRM_NATIVE_VM_KERNEL_H
#define CIUKI_LINUXDRM_NATIVE_VM_KERNEL_H
#include "native_ddx.h"
#include <ciuki/arch.h>
/* Fill the mapper for this retained native owner. Every native callback
 * using its aliases must execute through native_kernel_call. The owner
 * remains at its address until all files and aliases have been released. */
CKM_EXPORT int linuxdrm_native_kernel_mapper(struct linuxdrm_native *, struct linuxdrm_file_mapper *);
CKM_EXPORT int linuxdrm_native_kernel_call(struct linuxdrm_native *, int (*)(void *), void *);
/* Trap-dispatch hooks, before CPU trap accounting/pinned-context assertions.
 * IRQ nesting excludes a handler from its interrupted caller's authority. */
bool linuxdrm_native_kernel_exception(struct trap_frame *);
void linuxdrm_native_kernel_irq_enter(void);
void linuxdrm_native_kernel_irq_leave(void);
#endif
