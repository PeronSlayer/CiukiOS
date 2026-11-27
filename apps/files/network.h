/* Private Files network worker request. SPDX-License-Identifier: MIT */
#ifndef CIUKI_FILES_NETWORK_H
#define CIUKI_FILES_NETWORK_H
#include "model.h"
struct files_network_request {
    int disconnect, remember, reconnect, query;
    /* fx-bc-nw3: an unmapped \\server\share asks for its password; remember
     * then means "Save this password in your password list". */
    int device_less;
    int save_password;
    char drive[4], unc[FM_PATH], user[128], password[128], domain[128];
    char retry[FM_PATH];
};
int fm_network_action(struct files_network_request *);
void fm_network_shutdown(void);
int fm_network_drive_target(unsigned, char [FM_PATH]);
int fm_network_drive_targets(char [26][FM_PATH]);
#endif
