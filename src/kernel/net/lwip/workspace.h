/* Permanent network backing, prepared before any lwIP initialization.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_LWIP_WORKSPACE_H
#define CIUKI_LWIP_WORKSPACE_H
#include "lwip/opt.h"
#include <ciuki/abi.h>
#include <ciuki/memory_limits.h>

/* The existing heap bucket includes allocator records and alignment slack.
 * tests/host/lwip/run.py checks it against upstream's actual struct mem. */
#define CU_HEAP_BYTES (1028u * 1024u)
struct cu_workspace {
    unsigned char heap[CU_HEAP_BYTES];
    unsigned char io_buffers[8][CIUKI_SOCKET_IO_MAX];
};
#define CU_WORKSPACE_PAGES ((sizeof(struct cu_workspace) + PAGE_SIZE - 1) / PAGE_SIZE)
extern struct cu_workspace *cu_workspace;
int cu_workspace_init(void);
#endif
