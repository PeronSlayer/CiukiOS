/* Private provider administration UI. SPDX-License-Identifier: MIT */
#ifndef CIUKI_CP_NETWORK_ADMIN_H
#define CIUKI_CP_NETWORK_ADMIN_H
#include <ciuki/abi.h>
enum { CP_NP_OPEN=9100,CP_NP_PASSWORDS,CP_NP_BACK,CP_NP_CLIENT,CP_NP_TCPIP,CP_NP_BIND0,CP_NP_BIND1,
 CP_NP_SERVER,CP_NP_USER,CP_NP_OLD,CP_NP_NEW,CP_NP_CONFIRM,CP_NP_APPLY,CP_NP_REFRESH,CP_NP_WINS };
struct cp_np_result {struct ciuki_network_admin record;int error;};
#endif
