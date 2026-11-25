/* Private native netif callbacks for complete Linux NIC units.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NETLINUX_NATIVE_H
#define CIUKI_NETLINUX_NATIVE_H
#include <ciuki/net.h>
struct vfs;
void nlc_native_firmware_bind(struct vfs *);
bool nlc_native_idle(struct netif *);
int nlc_native_init(struct netif *);
int nlc_native_start(struct netif *);
int nlc_native_stop(struct netif *);
int nlc_native_transmit(struct netif *,const uint8_t *,unsigned);
int nlc_native_poll(struct netif *,uint8_t *);
enum net_link nlc_native_link(struct netif *);
void nlc_native_mac(struct netif *,uint8_t[6]);
bool nlc_native_interrupt(struct netif *);
void nlc_native_irq_enable(struct netif *,bool);
int nlc_native_promiscuous(struct netif *,bool);
int nlc_native_multicast(struct netif *,const uint8_t (*)[6],unsigned,bool);
#define NLC_NATIVE_DRIVER(label,matcher,span,resource_bar) { \
    .name=(label),.match=(matcher),.aperture=(span),.bar=(resource_bar),.dma_pages=7, \
    .idle=nlc_native_idle,.init=nlc_native_init,.start=nlc_native_start,.stop=nlc_native_stop, \
    .transmit=nlc_native_transmit,.receive_poll=nlc_native_poll,.link_state=nlc_native_link, \
    .mac=nlc_native_mac,.interrupt=nlc_native_interrupt,.irq_enable=nlc_native_irq_enable, \
    .promiscuous=nlc_native_promiscuous }
#endif
