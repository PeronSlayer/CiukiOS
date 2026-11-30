/* SPDX-License-Identifier: MIT
 * Production desktop LOGON transport, bound only at the kernel syscall seam.
 * The session id normally comes from LOGON's kernel-generated launch labels.
 */
#include "../desktop/replay_base.h"
#include "../../../apps/desktop/logon_session.c"
#include <errno.h>
/* fx-netgaps round 2: logon_session.c's domain logon (network_logon.inc) and win32_native.c's short
 * workers spill onto desktop.c's launcher worker, which this panel fixture does not link or start:
 * as desktop.c answers before its launcher has started, EAGAIN (the next session poll retries). */
int desk_worker_spill(void (*run)(void *),void *arg) { (void)arg; return run ? EAGAIN : EINVAL; }

void cpt_desktop_bind(const struct lgn_client_sys *sys,uint32_t session)
{
    session_id=session;
    lgn_client_init(&logon_link,sys,LGN_SERVICE_LOGON,LGN_ROLE_LOGON);
}
void cpt_desktop_unbind(void)
{
    lgn_client_close(&logon_link);
}
