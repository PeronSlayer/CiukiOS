/* The SYSTEM Point and Print broker's service loop (role CIUKI_SECURITY_ROLE_PRINT, service 8): accepts the kernel's
 * links, assembles CSC1 requests, hands each to pps_handle and sends the reply frames. Every kernel fact it uses
 * (peer credential, session state, consent) comes from call 101 through the accounts kernel_sys seam.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_PRINTBROKER_SERVER_H
#define CIUKI_PRINTBROKER_SERVER_H
#include "../libprint/pointprint_service.h"
#include "registry_w32r.h"
#include <ciuki/abi.h>

#define PPB_LINKS 8u
#define PPB_STREAM_MS 5000u
struct ppb_client {
    int used, fd;
    uint32_t generation, pid;
    struct ciuki_credential credential;
    struct pps_link link;
    uint32_t op, total, received;
    uint64_t request, last, deadline;
    uint8_t *body;
};
struct ppb_server {
    struct pps pps;
    struct reg_remote *registry;
    int listener;                     /* call 101 SERVICE_LISTEN descriptor + 1 (0: none yet) */
    struct ppb_client clients[PPB_LINKS];
    uint8_t reply[CIUKI_SECURITY_SERVICE_BODY_MAX];   /* the one reply being built (the target frame limit is 4 KiB) */
};
/* store_root and state_root must be the broker's own protected directories. */
int ppb_server_init(struct ppb_server *, const char *store_root, const char *state_root, struct reg_remote *registry);
/* One pass: drop dead links, accept, serve whole requests, wait at most idle_ms for readiness. */
void ppb_server_step(struct ppb_server *, unsigned idle_ms);
void ppb_server_shutdown(struct ppb_server *);
/* The role of a kernel credential: Guest for SYSTEM, sessionless, non-interactive and Guest accounts. */
enum pp_broker_role ppb_role_of(const struct ciuki_credential *);
#endif
