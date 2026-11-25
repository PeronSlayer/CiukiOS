/* Kernel-private SiS900 seam. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NET_SIS900_H
#define CIUKI_NET_SIS900_H
#include <ciuki/net.h>
extern const struct netif_driver net_sis900;
/* Thread context with the device mutex held; no user pointers. */
int net_sis900_multicast(struct netif *, const uint8_t (*addresses)[6], unsigned count, bool all);
#endif
