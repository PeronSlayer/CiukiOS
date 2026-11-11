/* SPDX-License-Identifier: MIT
 * Dial-Up Server (Windows 98 Dial-Up Networking > Connections > Dial-Up
 * Server): No caller access / Allow caller access on a modem port, share-
 * level password protection (Change Password), a comment, the status with
 * Disconnect User, and Server Type (Default or PPP; Require encrypted
 * password). The kernel serial Dial-Up slot answers the calls
 * (CIUKI_DUN_ANSWER in abi.h) and keeps answering after this window closes,
 * as the Windows server does, until No caller access. Hosted by the dcc
 * program (/Programs/dcc --dial-up-server). Passwords are never stored.
 * Decisions and sources: docs/validation/fx-bc-nw5.md. */
#ifndef CIUKI_ACC_DUNSRV_H
#define CIUKI_ACC_DUNSRV_H
#include "acc.h"
#include <ciuki/abi.h>
#define DUNSRV_W 460
#define DUNSRV_H 360
#define DUNSRV_PORTS 4
#define DUNSRV_BAUDS 5
/* Type of Dial-Up Server: Default and "PPP: Internet, Windows NT Server,
 * Windows 98" both answer with PPP; "Windows for Workgroups and Windows NT
 * 3.1" (RAS over NetBEUI) has no transport in CiukiOS and is refused. */
enum { DUNSRV_TYPE_DEFAULT, DUNSRV_TYPE_PPP, DUNSRV_TYPE_RAS, DUNSRV_TYPES };
struct dunsrv_settings { unsigned allow, port, baud, type, encrypted, password_on; char comment[64]; };
extern const unsigned dunsrv_bauds[DUNSRV_BAUDS];
void dunsrv_settings_default(struct dunsrv_settings *);
int dunsrv_settings_parse(const char *, struct dunsrv_settings *);
int dunsrv_settings_format(const struct dunsrv_settings *, char *, size_t);
/* The syscall 90 CONNECT record; -EOPNOTSUPP for the RAS server type,
 * -EINVAL for invalid settings or a missing password. */
int dunsrv_record(const struct dunsrv_settings *, const char *password, uint32_t generation, struct ciuki_dialup *);
/* "Idle", "Monitoring", ... for the Status box; error text for a failure. */
const char *dunsrv_status(const struct ciuki_dialup *, char *out, size_t cap);
const char *dunsrv_error_text(int error, char *out, size_t cap, unsigned port);
const char *dunsrv_type_label(unsigned type);

struct dunsrv_backend {
    int (*call)(void *, unsigned op, struct ciuki_dialup *);   /* 0 or -errno */
    int (*load)(void *, char *, size_t);
    int (*save)(void *, const char *);
    void *ctx;
};
struct dunsrv_app {
    struct du_ui *ui; const struct dunsrv_backend *backend;
    struct dunsrv_settings settings;
    struct ciuki_dialup live;
    char password[128];   /* typed in this window only */
    int restart, closing, password_changed;
    char status[160];
    struct du_item port_items[DUNSRV_PORTS], baud_items[DUNSRV_BAUDS], type_items[DUNSRV_TYPES];
    struct du_item sheet_pages[1];
};
enum { DUNSRV_PORT = 300, DUNSRV_BAUD, DUNSRV_NONE, DUNSRV_ALLOW, DUNSRV_PASSWORD, DUNSRV_COMMENT, DUNSRV_STATUS,
       DUNSRV_DISCONNECT, DUNSRV_TYPE, DUNSRV_OK, DUNSRV_CANCEL, DUNSRV_APPLY, DUNSRV_PORT_LABEL, DUNSRV_BAUD_LABEL,
       DUNSRV_PASSWORD_LABEL, DUNSRV_COMMENT_LABEL, DUNSRV_STATUS_LABEL,
       DUNSRV_D_PASSWORD = 340, DUNSRV_D_TYPE, DUNSRV_D_ERROR, DUNSRV_T_POLL = 2 };
void dunsrv_attach(struct dunsrv_app *, struct du_ui *, const struct dunsrv_backend *);
void dunsrv_event(struct du_ui *, const struct du_event *, void *);
void dunsrv_paint(struct du_ui *, void *);
void dunsrv_poll(struct dunsrv_app *);
/* OK applies; Cancel does not. 1 when the window may close (the server
 * keeps answering). */
int dunsrv_apply(struct dunsrv_app *);
#endif
