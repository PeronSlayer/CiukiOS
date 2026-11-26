/* Port declaration seam; upstream algorithms and pool geometry are unchanged.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_LWIP_MEMP_BACKING_H
#define CIUKI_LWIP_MEMP_BACKING_H
#include_next "lwip/memp.h"
#if MEMP_MEM_MALLOC
#error boot backing requires the fixed upstream pools
#endif
#undef LWIP_MEMPOOL_PROTOTYPE
#define LWIP_MEMPOOL_PROTOTYPE(name) extern struct memp_desc memp_ ## name
#undef LWIP_MEMPOOL_DECLARE
#define LWIP_MEMPOOL_DECLARE(name,count,bytes,label) \
  const unsigned ciuki_pool_bytes_ ## name __attribute__((used)) = \
    LWIP_MEM_ALIGN_SIZE(LWIP_MEM_ALIGN_BUFFER((count)*(MEMP_SIZE+MEMP_ALIGN_SIZE(bytes)))); \
  LWIP_MEMPOOL_DECLARE_STATS_INSTANCE(memp_stats_ ## name) \
  static struct memp *memp_tab_ ## name; \
  struct memp_desc memp_ ## name = { \
    DECLARE_LWIP_MEMPOOL_DESC(label) \
    LWIP_MEMPOOL_DECLARE_STATS_REFERENCE(memp_stats_ ## name) \
    LWIP_MEM_ALIGN_SIZE(bytes), (count), NULL, &memp_tab_ ## name \
  };
int lwip_buffers_reserve(void);
int socket_buffers_reserve(void);
int cu_socket_boot_ready(void);
unsigned cu_socket_boot_pages(void);
void cu_socket_boot_account(void);
int cu_boot_ready(void);
unsigned cu_boot_pages(void);
void cu_boot_account(void);
#endif
