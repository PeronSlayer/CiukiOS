/* Private Files network worker request. SPDX-License-Identifier: MIT */
#ifndef CIUKI_FILES_NETWORK_H
#define CIUKI_FILES_NETWORK_H
#include "model.h"
struct files_network_request {
    int disconnect, remember, reconnect, query;
    char drive[4], unc[FM_PATH], user[128], password[128], domain[128];
    char retry[FM_PATH];
};
int fm_network_action(struct files_network_request *);
void fm_network_shutdown(void);
#endif
