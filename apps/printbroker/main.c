/* Sealed /System/Services/printbroker (role CIUKI_SECURITY_ROLE_PRINT): the Point and Print installer broker of
 * docs/design/user-security-kernel.md. Started by PID 1 beside the registry broker. SPDX-License-Identifier: MIT */
#include "server.h"
#include "../accounts/kernel_sys.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define STORE_ROOT "/System/PrintDrivers/store"
#define STATE_ROOT "/System/Security/PrintDrivers"   /* SYSTEM-only: who has which printer is not for every user to read */
static struct ppb_server server;
static struct reg_remote registry = {.fd = -1};
int main(void)
{
    struct ciuki_credential self; struct ciuki_security_args a = {.version = 1, .size = 64, .operation = CIUKI_SECURITY_QUERY_SELF};
    if (acct_sys_security(&a, NULL, 0, &self, 64) || self.uid || self.session_id) { acct_sys_log("[printbroker] refused: not the SYSTEM service"); return 1; }
    (void)mkdir("/System/PrintDrivers", 0700);
    int e = ppb_server_init(&server, STORE_ROOT, STATE_ROOT, &registry);
    unsigned removed = 0; int recovered = 0;
    if (!e) e = pps_recover(&server.pps, &removed);            /* unpublished store attempts: a damaged one stops the service */
    if (!e) recovered = ppb_server_recover(&server);           /* journal compaction and abandoned registrations: retried when the registry is not ready */
    if (e) { char line[96]; snprintf(line, sizeof(line), "[printbroker] start failed: %d", e); acct_sys_log(line); return 1; }
    if (recovered) { char line[96]; snprintf(line, sizeof(line), "[printbroker] journal recovery incomplete: %d (retried every minute)", recovered); acct_sys_log(line); }
    acct_sys_log("[printbroker] ready");
    for (;;) ppb_server_step(&server, 1000);
}
