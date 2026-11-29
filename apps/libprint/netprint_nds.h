/* SPDX-License-Identifier: MIT
 * fx-pointprint round c25: the Microsoft Service for NetWare Directory Services configuration of the print worker.
 *
 * Sources. Windows 98 Resource Kit: chapter 3 / appendix D (Msbatch.inf, section [NWRedir4]: "PreferredTree=<tree>", "NameContext=<name context>"), chapter 17 ("If prompted to set a Preferred Server,
 * Preferred Tree, and Name Context ... For NetWare 4.x, set a Preferred Server, Preferred Tree, Name Context, and First Network Drive"; "Client for NetWare Networks also supports NDS, if you are
 * running Service for NetWare Directory Services. Be sure that you have specified the correct context") and chapter 8 (the system policies "Preferred Tree" and "Default Name Context" of
 * Microsoft Service for NetWare Directory Services). Neither the Resource Kit text nor any other source available to this lane names the registry path Setup writes those two settings to; the
 * lane keeps them with the NetWare network provider's other settings, HKLM\System\CurrentControlSet\Services\NWNP32\NetworkProvider (where chapter 17 puts DisableDefaultPassword), under the
 * Msbatch.inf names as REG_SZ values PreferredTree and NameContext. This is an assumption to be confirmed against a Windows 98 registry export with the service installed (listed as owner
 * material in the report); only this unit knows the path.
 *
 * Meaning. A preferred tree names the NDS tree the user logs on to; the name context is where relative user and queue names are resolved (Novell's naming rules: pointprint_nds.h). With no
 * preferred tree Service for NDS is not in use and servers are reached through their bindery emulation as Client for NetWare Networks always does. */
#ifndef CIUKI_LIBPRINT_NETPRINT_NDS_H
#define CIUKI_LIBPRINT_NETPRINT_NDS_H
#include "netprint_order.h"
#include "pointprint_nds_conn.h"

#define CP_NDS_KEY "System\\CurrentControlSet\\Services\\NWNP32\\NetworkProvider"
#define CP_NDS_TREE_VALUE "PreferredTree"
#define CP_NDS_CONTEXT_VALUE "NameContext"
/* 0 and the configuration (a context may be empty), -ENOENT when no usable preferred tree is set (absent, empty, or not a valid tree name; a context that is not a valid name is ignored as
 * empty: the tree root), -EINVAL for no reader. A registry that cannot be read is -ENOENT (the worker never fails for it). */
int cp_nds_config_read(const struct cp_order_reader *, struct pp_nds_config *out);
#endif
