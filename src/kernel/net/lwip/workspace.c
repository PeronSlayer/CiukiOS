/* One allocation before the TCP/IP core can observe the backing.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "workspace.h"
#include "arch/sys_arch.h" /* fx-bootmap: cu_arch_init */
#include <ciuki/kernel.h>
#ifdef LWIP_HOST
#include <stdlib.h>
#else
#include <ciuki/mm.h>
#include <ciuki/cpu.h>
#endif

struct cu_workspace *cu_workspace;
void *ciuki_lwip_heap;

int cu_workspace_init(void)
{
    if (cu_workspace) return 0;
    if (cu_arch_init()) return -ENOMEM; /* fx-bootmap: the sys_arch mailbox pool */
#ifdef LWIP_HOST
    struct cu_workspace *memory = calloc(1, sizeof(*memory));
    if (!memory) return -ENOMEM;
#else
    uint32_t physical = pmm_alloc_normal_run(CU_WORKSPACE_PAGES);
    if (!physical) return -ENOMEM;
    mm_claim(physical, CU_WORKSPACE_PAGES, MM_NET);
    struct cu_workspace *memory = P2V(physical);
    memset(memory, 0, sizeof(*memory));
#endif
    /* Keep this backing even if a later startup stage fails: once lwIP starts,
     * its core/transport workers can retain pointers, just as with static BSS. */
    ciuki_lwip_heap = memory->heap;
    cu_workspace = memory;
    return 0;
}
