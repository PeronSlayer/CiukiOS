/* Private Control Panel bridge to nw2's protected per-user password list.
 * No password or hash is returned by enumeration. SPDX-License-Identifier: MIT */
#ifndef CIUKI_CONTROL_PROVIDER_H
#define CIUKI_CONTROL_PROVIDER_H
#include <stdint.h>
#define CP_PROVIDER_ROWS 32
/* fx-gap61 (SS-2): CP_PROVIDER_REMOTE_ADMIN turns Remote Administration of
 * this server on (view.remote_admin=1, password and confirm) or off: with
 * share-level access control Windows 98 creates the hidden ADMIN$ share and
 * the drive share C$ protected by the remote-administration password
 * (Resource Kit ch. 23, "Setting Up Remote Administration"). */
enum { CP_PROVIDER_READ, CP_PROVIDER_CONFIGURE, CP_PROVIDER_PASSWORD, CP_PROVIDER_REMOTE_ADMIN };
#define CP_REMOTE_ADMIN_SHARE "ADMIN$"
#define CP_REMOTE_DRIVE_SHARE "C$"
#define CP_REMOTE_ADMIN_PATH "/Windows"      /* C:\WINDOWS, the Windows folder */
#define CP_REMOTE_DRIVE_PATH "/"             /* C:\ */
enum { CP_PROVIDER_OPEN=8700, CP_PROVIDER_BACK, CP_PROVIDER_LIST,
       CP_PROVIDER_FILES, CP_PROVIDER_PRINTERS, CP_PROVIDER_BROWSE,
       CP_PROVIDER_COMPUTER, CP_PROVIDER_GROUP, CP_PROVIDER_WINS1, CP_PROVIDER_WINS2,
       CP_PROVIDER_OLD, CP_PROVIDER_NEW, CP_PROVIDER_CONFIRM, CP_PROVIDER_APPLY, CP_PROVIDER_REFRESH,
       CP_PROVIDER_REMOTE_OPEN=8720, CP_PROVIDER_REMOTE_ENABLE };
struct cp_provider_resource {
    char share[13];
    char label[64];
    unsigned full;
};
struct cp_provider_view {
    uint32_t generation, owner, wins[2];
    unsigned files, printers, browse, count, remote_admin;
    char computer[16], workgroup[16];
    struct cp_provider_resource resources[CP_PROVIDER_ROWS];
    int error;
};
struct cp_provider_request {
    unsigned operation;
    struct cp_provider_view view;
    char share[13];
    unsigned full;
    char old_password[15], password[15], confirm[15];
};
void cp_provider_wipe(void *,unsigned long);
int cp_provider_available(void);
/* Worker only. path is the service's machine config, never a credential path.
 * ns_load/ns_save enforce owner and generation and publish the protected PWL. */
int cp_provider_run(const char *path,struct cp_provider_request *,struct cp_provider_view *);
#endif
