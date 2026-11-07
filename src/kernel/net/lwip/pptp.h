/* Private PPTP (Microsoft VPN Adapter) client. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_PPTP_H
#define CIUKI_PPTP_H
#include <ciuki/abi.h>
struct security_subject;
int net_pptp_init(void);
/* Syscall 90 DUN operation on the tunnel slot (record flags carry
 * CIUKI_DUN_VPN). Runs the operation on tcpip_thread; never call it there. */
int net_pptp_control(unsigned,struct ciuki_dialup *,struct security_subject *);
int net_pptp_dns_owned(void);
int net_pptp_busy(void);
#endif
