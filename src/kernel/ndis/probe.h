/* ARP functional check, independent of any configured local IPv4 address.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_PROBE_H
#define CIUKI_NDIS_PROBE_H
#include <stdbool.h>
#include <stdint.h>
bool ndis_arp_peer(const uint8_t *,unsigned,const uint8_t local[6],uint8_t peer[6],uint8_t ip[4]);
void ndis_arp_probe(uint8_t out[60],const uint8_t local[6],const uint8_t ip[4]);
bool ndis_arp_checked(const uint8_t *,unsigned,const uint8_t local[6],const uint8_t peer[6],const uint8_t ip[4]);
#endif
