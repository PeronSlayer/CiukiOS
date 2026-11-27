/* SPDX-License-Identifier: MIT
 * Direct Cable Connection (Windows 98 Accessories > Communications): host
 * and guest over a null-modem serial cable. The kernel serial Dial-Up slot
 * runs the Windows "CLIENT"/"CLIENTSERVER" exchange and PPP (abi.h
 * CIUKI_DUN_CABLE_HOST/GUEST); the guest names the host with an RFC 1002
 * node-status query and browses its shares with the SMB client in Files.
 * Parallel cables are refused: CiukiOS has no LPT network transport.
 * Decisions and sources: docs/validation/fx-net-scope.md. */
#ifndef CIUKI_ACC_DCC_H
#define CIUKI_ACC_DCC_H
#include "acc.h"
#include <ciuki/abi.h>
#define DCC_W 500
#define DCC_H 340
#define DCC_PORTS 5           /* COM1..COM4, LPT1 */
#define DCC_LPT 4u
#define DCC_BAUDS 4
enum { DCC_HOST = 0, DCC_GUEST = 1 };
struct dcc_settings { unsigned role, port, baud, password_on; };
/* Persisted text form "role=host|guest\nport=N\nbaud=N\npassword=0|1\n".
 * Passwords are never stored. */
int dcc_settings_parse(const char *text, struct dcc_settings *);
int dcc_settings_format(const struct dcc_settings *, char *out, size_t cap);
void dcc_settings_default(struct dcc_settings *);
const char *dcc_port_label(unsigned port);
extern const unsigned dcc_bauds[DCC_BAUDS];
/* Builds the syscall 90 CONNECT record; -EOPNOTSUPP for the parallel port,
 * -EINVAL for an invalid setting or password. */
int dcc_record(const struct dcc_settings *, const char *password, uint32_t generation, struct ciuki_dialup *);
/* RFC 1002 4.2.17 NODE STATUS REQUEST for "*" and its response (4.2.18):
 * the first unique name with suffix 0x20 (else 0x00), trailing spaces cut. */
size_t dcc_nbstat_query(uint8_t out[50], uint16_t id);
int dcc_nbstat_parse(const uint8_t *, size_t, uint16_t id, char name[16]);
/* "\\a.b.c.d" for an address in network byte order. */
int dcc_host_path(uint32_t address, char *out, size_t cap);
/* Message for a kernel error, in the Windows 98 wording style. */
const char *dcc_error_text(int error, char *out, size_t cap, unsigned port);

struct dcc_backend {
    int (*call)(void *, unsigned op, struct ciuki_dialup *);       /* 0 or -errno */
    int (*query)(void *, uint32_t peer, const uint8_t *, size_t);   /* send a UDP 137 datagram */
    int (*answer)(void *, uint8_t *, size_t);                       /* bytes, or -EAGAIN */
    int (*open_host)(void *, const char *unc);                      /* Files at \\host */
    int (*sharing)(void *);                                         /* 1 on, 0 off, <0 unknown */
    int (*load)(void *, char *, size_t);
    int (*save)(void *, const char *);
    void *ctx;
};
enum { DCC_PAGE_SETUP, DCC_PAGE_STATUS };
struct dcc_app {
    struct du_ui *ui; const struct dcc_backend *backend;
    struct dcc_settings settings;
    int page, running, closing, sharing;
    struct ciuki_dialup live;
    char host_name[16];
    uint16_t nb_id; unsigned nb_tries; uint64_t nb_next;
    char status[200], detail[160];
    struct du_item port_items[DCC_PORTS], baud_items[DCC_BAUDS];
};
enum { DCC_ROLE_HOST = 100, DCC_ROLE_GUEST, DCC_PORT, DCC_BAUD, DCC_USE_PASSWORD, DCC_PASSWORD, DCC_INTRO,
       DCC_PORT_LABEL, DCC_BAUD_LABEL, DCC_PASSWORD_LABEL, DCC_FINISH, DCC_CANCEL,
       DCC_STATUS = 200, DCC_DETAIL, DCC_START, DCC_VIEW, DCC_CHANGE, DCC_CLOSE, DCC_ICON,
       DCC_T_POLL = 1, DCC_D_PARALLEL = 1, DCC_D_ERROR };
void dcc_attach(struct dcc_app *, struct du_ui *, const struct dcc_backend *);
void dcc_event(struct du_ui *, const struct du_event *, void *);
void dcc_paint(struct du_ui *, void *);
void dcc_poll(struct dcc_app *);                /* one status/name step (the timer) */
int dcc_close(struct dcc_app *);                /* Close: disconnects; 1 when the window may close */
#endif
