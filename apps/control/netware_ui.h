/* SPDX-License-Identifier: MIT
 * fx-pointprint round c26: the Network properties of Microsoft Client for NetWare Networks and Microsoft Service for NetWare Directory Services, and the NetWare passwords of
 * "Change Other Passwords". The settings and where they live: apps/libprint/netware_config.h (Windows 98 Resource Kit CD, WINDOWS.ADM); the page: network_admin.inc; the
 * registry transport: netware_settings.inc. */
#ifndef CIUKI_CP_NETWARE_UI_H
#define CIUKI_CP_NETWARE_UI_H
#include <stdint.h>
#include "../libprint/netware_config.h"

enum { CP_NW_PROVIDER_MS = 0, CP_NW_PROVIDER_NETWARE = 1, CP_NW_PROVIDER_NDS = 2 };      /* the entries of "Change Other Passwords" */
enum { CP_NW_PROVIDER_COMBO = 9300, CP_NW_PW_NOTE };
/* One password change on a NetWare server (bindery) or in a tree: the host runs cp_netware_change_password away from the UI thread and wipes the request. */
struct cp_nw_password_request {
    unsigned nds;
    char server[CP_NW_SERVER_MAX + 1];
    char user[128];
    char old_password[128];
    char new_password[128];
};
struct cp_nw_password_result { int error; };
#endif
