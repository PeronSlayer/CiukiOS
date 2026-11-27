/* Private Control Panel phonebook, no saved passwords. SPDX-License-Identifier: MIT */
#ifndef CIUKI_CP_DIALUP_H
#define CIUKI_CP_DIALUP_H
#include <ciuki/abi.h>
#define CP_DUN_ENTRIES 8
#define CP_DUN_READ 0u
#define CP_DUN_SAVE 1u
#define CP_DUN_REMOVE 2u
#define CP_DUN_CONNECT 3u
#define CP_DUN_DISCONNECT 4u
#define CP_DUN_STATUS 5u
enum { CP_DUN_OPEN=8900,CP_DUN_BACK,CP_DUN_LIST,CP_DUN_NAME,CP_DUN_PHONE,CP_DUN_USER,CP_DUN_PASSWORD,
       CP_DUN_PORT,CP_DUN_BAUD,CP_DUN_IDLE,CP_DUN_AUTH,CP_DUN_ENCRYPT,CP_DUN_ROUTE,CP_DUN_DIRECT,
       CP_DUN_STORE,CP_DUN_DELETE,CP_DUN_DIAL,CP_DUN_HANGUP,CP_DUN_REFRESH,
       /* fx-gap61 NW-11: Enable software compression (MPPC). */
       CP_DUN_COMPRESS,
       /* fx-net-scope: Microsoft VPN Adapter (PPTP) connection type. */
       CP_DUN_VPN,CP_DUN_PHONE_LABEL };
struct cp_dun_entry {char name[48];struct ciuki_dialup connection;};
struct cp_dun_view {
    uint32_t generation,owner;
    struct cp_dun_entry entries[CP_DUN_ENTRIES];
    struct ciuki_dialup live;
    int error;
};
struct cp_dun_request {unsigned operation,index;uint32_t generation;struct cp_dun_entry entry;struct ciuki_dialup live;};
typedef int (*cp_dun_call)(unsigned,struct ciuki_dialup *);
int cp_dun_run(const char *,struct cp_dun_request *,struct cp_dun_view *,cp_dun_call);
#endif
