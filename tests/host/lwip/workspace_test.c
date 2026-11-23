/* Execute the production NORMAL-only allocator/ownership path on fake RAM.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../src/kernel/net/lwip/workspace.h"
#include <ciuki/mm.h>

#define CIUKI_CPU_H
#define P2V(p) fake_direct_map(p)
static unsigned calls, claims;
static bool refuse = true;
static void *backing;
static void *fake_direct_map(uint32_t physical)
{
    assert(physical == 0x01000000);
    return backing;
}
uint32_t pmm_alloc_normal_run(uint32_t pages)
{
    assert(pages == 321);
    calls++;
    if (refuse) return 0;
    backing = malloc(pages * PAGE_SIZE);
    assert(backing);
    memset(backing, 0xa5, pages * PAGE_SIZE);
    return 0x01000000;
}
/* fx-bootmap: cu_workspace_init first sets up the sys_arch mailbox pool (covered by stack_test.c). */
int cu_arch_init(void) { return 0; }
void ledger_move(uint32_t physical, uint32_t pages, enum mm_owner from, enum mm_owner to)
{
    assert(physical == 0x01000000 && pages == 321 && from == MM_KERNEL && to == MM_NET);
    claims++;
}
#include "../../../src/kernel/net/lwip/workspace.c"

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    assert(cu_workspace_init() == -ENOMEM);
    assert(calls == 1 && !claims && !cu_workspace && !ciuki_lwip_heap);
    refuse = false;
    assert(!cu_workspace_init());
    assert(calls == 2 && claims == 1 && cu_workspace == backing);
    assert(ciuki_lwip_heap == cu_workspace->heap);
    const unsigned char *bytes = backing;
    for (size_t i = 0; i < sizeof(*cu_workspace); i++) assert(!bytes[i]);
    /* Both boundaries and all eight full-sized buffers remain independent. */
    cu_workspace->heap[CU_HEAP_BYTES - 1] = 0x79;
    for (unsigned i = 0; i < 8; i++)
        memset(cu_workspace->io_buffers[i], (int)i + 1, CIUKI_SOCKET_IO_MAX);
    assert(!cu_workspace_init() && calls == 2 && claims == 1);
    assert(cu_workspace->heap[CU_HEAP_BYTES - 1] == 0x79);
    for (unsigned i = 0; i < 8; i++) for (unsigned j = 0; j < CIUKI_SOCKET_IO_MAX; j++)
        assert(cu_workspace->io_buffers[i][j] == i + 1);
    free(backing);
    puts("PASS fx-bootmap: NORMAL-only 321-page allocation; failure, zeroing, MM_NET ownership, capacity and idempotence");
}
