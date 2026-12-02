/* SPDX-License-Identifier: MIT
 * fx-pointprint round c25, rewritten in round c26: the Microsoft Service for NetWare Directory Services configuration of the print worker.
 *
 * Round c26 (lead decision 1): the registry locations are the ones Windows 98 itself uses, taken from the Resource Kit CD's system policy template NETADMIN\POLEDIT\WINDOWS.ADM and
 * documented in netware_config.h: PreferredNDSTree and DefaultNameContext under HKLM\System\CurrentControlSet\Services\VxD\NWREDIR, and the Client for NetWare Networks "Preferred server"
 * (AuthenticatingAgent) under NWNP32\NetworkProvider. The c25 assumption (values PreferredTree / NameContext, which are only Msbatch.inf setup parameters, under NWNP32\NetworkProvider)
 * is gone.
 *
 * Meaning. A preferred tree names the NDS tree the user logs on to; the name context is where relative user and queue names are resolved (Novell's naming rules: pointprint_nds.h);
 * the preferred server is the server the client connects to first when it is asked for the tree. With no preferred tree Service for NDS is not in use and servers are reached through
 * their bindery emulation as Client for NetWare Networks always does. */
#ifndef CIUKI_LIBPRINT_NETPRINT_NDS_H
#define CIUKI_LIBPRINT_NETPRINT_NDS_H
#include "netware_config.h"
#include "pointprint_nds_conn.h"

/* 0 and the configuration (a context may be empty; the preferred server too), -ENOENT when no usable preferred tree is set (absent, empty, or not a valid tree name; a context that is not a
 * valid name is ignored as empty: the tree root), -EINVAL for no output. A registry that cannot be read is -ENOENT (the worker never fails for it). */
int cp_nds_config_read(const struct cp_order_reader *, struct pp_nds_config *out);
#endif
