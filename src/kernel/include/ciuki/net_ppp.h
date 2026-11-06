/* Private COM-to-native-IP boundary. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NET_PPP_H
#define CIUKI_NET_PPP_H
#include <ciuki/abi.h>
int net_ppp_init(void);
/* Caller retains the exclusive COM description until the copied call returns.
 * All arguments are kernel buffers. No user pointer enters tcpip_thread. */
int net_ppp_control(const void *owner,unsigned operation,void *record,unsigned bytes);
/* Final description release: mark detached and schedule bounded core cleanup. */
void net_ppp_detach(const void *owner);
void net_ppp_maintenance(void);
struct netif;
void net_stack_ppp_dns_restore(struct netif *previous,const uint32_t saved[2]);
#endif
