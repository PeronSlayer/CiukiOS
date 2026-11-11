/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_SDK_NET_H
#define CIUKI_SDK_NET_H
#include <ciuki/abi.h>
#include <stddef.h>
/* Public read-only /dev/net: open(O_RDONLY), NET_GET_STATE, close.
 * Cable carrier is independent of IP configuration or Internet access. */
int ciuki_devctl(int fd, uint32_t op, void *record, uint32_t size);
/* Existing /dev/net NET_GET_STATE helper: opens read-only, initializes the
 * version/size, queries and closes. present/link/state/address_configured
 * describe local availability. */
int ciuki_net_status(struct ciuki_net_state *);
/* DNS v2: start fills a process-owned token; poll returns status 4 while pending.
 * Cancel invalidates that token immediately; late upstream results are discarded. */
/* H-node: WINS, broadcast (kernel NetBIOS engine), then LMHOSTS; suffix
 * is the NetBIOS service byte. */
int ciuki_netbios_resolve(const char *, unsigned, uint32_t *);
/* fx-bc-net7 (NW-6): NBTSTAT -R. Purges the kernel's remote name cache and
 * preloads the LMHOSTS #PRE entries (CIUKI_NETBIOS_PRELOAD); 0 and *loaded,
 * or -1 with errno (EACCES: administrators only; E2BIG: too many #PRE lines). */
int ciuki_netbios_preload(unsigned *loaded);
/* The boot-time preload of the SYSTEM logon service: the same purge and
 * preload, but #INCLUDE is followed only inside C:\SYSTEM\SETTINGS. */
int ciuki_netbios_preload_protected(unsigned *loaded);
/* HOSTS then PTR DNS, no numeric fallback. */
int ciuki_hosts_reverse4(uint32_t, char *, size_t);
int ciuki_reverse4(uint32_t, char *, size_t);
int ciuki_resolve4_query(struct ciuki_resolve_query *);
/* Numeric/HOSTS/localhost first; otherwise starts a cancellable DNS query. */
int ciuki_resolve4_begin(const char *, struct ciuki_resolve_query *);
/* Privileged configuration; returns 0 or -1 with errno. */
int ciuki_net_control(unsigned operation, struct ciuki_net_control *);
/* Read-only CONFIG, SOCKETS, STATS or ROUTES snapshot; no capability.
 * operation is CIUKI_NET_INFO_*; bytes must match the corresponding record. */
int ciuki_net_info(unsigned operation, void *record, uint32_t bytes);
int ciuki_dialup_control(unsigned operation, struct ciuki_dialup *);
#endif
