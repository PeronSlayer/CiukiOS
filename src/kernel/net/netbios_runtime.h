/* Kernel NetBIOS runtime entry points. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NETBIOS_RUNTIME_H
#define CIUKI_NETBIOS_RUNTIME_H
#include <stdint.h>
struct process;
struct file_description;
struct nb_client;
struct nb_request;
int netbios_start(void);
/* NET_NETBIOS on /dev/net: one blocking NCB for the calling description. */
int netbios_user(struct process *, struct file_description *, uint32_t address, uint32_t bytes);
/* file_description_close: the description's NetBIOS environment ends. */
void netbios_device_close(struct file_description *);
/* sockets.c: a socket binds TCP 139; the engine gives that port up. */
void net_nbt_session_yield(void);
/* DOS VM environments (INT 5Ch). open/close block briefly on the tcpip
 * thread; submit never blocks and completes on the tcpip thread. */
int netbios_vm_open(struct nb_client **);
void netbios_vm_close(struct nb_client *);
int netbios_vm_submit(struct nb_request *);
#endif
