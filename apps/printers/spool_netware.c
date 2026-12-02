/* SPDX-License-Identifier: MIT
 * fx-pointprint continuation 21: the print worker's network providers (linked in the image's printspool only; spool.c reaches it through weak references).
 * The NetWare provider behind the canonical SMB one in the order of HKLM\\System\\CurrentControlSet\\Control\\NetworkProvider (netprint_order.h), every network
 * connection on its own thread so a dead server holds only its printer (netprint_async.h), and the question "Enter Network Password" when a NetWare queue needs
 * a credential: the worker has no window, so the server is recorded (cp_nwwant_add) and the user is told through the ordinary notification, whose action opens the
 * printer's queue in the Printers program (apps/printers/main.c asks there). */
#include "../libprint/print.h"
#include "../libprint/netprint.h"
#include "../libprint/netprint_async.h"
#include "../libprint/netprint_netware.h"
#include "../libprint/nwcred.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* spool_notify.c (also printspool only). */
extern void spool_notify_credential(const char *server, unsigned printer) __attribute__((weak));

static void need_password(void *unused, const char *server, const char *target)
{
    (void)unused;
    char dir[256];
    if (!cp_nwcred_dir(dir, sizeof(dir))) return;
    unsigned printer = CP_PRINTERS;
    struct cp_config *c = malloc(sizeof(*c));
    if (c) {
        if (!cp_config_load(NULL, c))
            for (unsigned i = 0; i < CP_PRINTERS; i++) if (c->printers[i].present && !strcasecmp(c->printers[i].port, target)) { printer = i; break; }
        free(c);
    }
    if (cp_nwwant_add(dir, server, printer) > 0 && printer < CP_PRINTERS && spool_notify_credential) spool_notify_credential(server, printer);
}
int spool_netware_start(void (*wake)(void *))
{
    cp_netware_native_need_password(need_password, NULL);
    enum cp_provider first = CP_PROVIDER_SMB; int source = 0;
    int e = cp_provider_order_read(cp_provider_order_native(), &first, &source);   /* read once, as Windows reads its provider order at start */
    cp_network_backend(cp_netware_chain_ordered(cp_network_backend_current(), cp_netware_native_env(), first));
    cp_network_backend(cp_net_async(cp_network_backend_current(), wake, NULL));
    return e;
}
void spool_netware_stop_requested(void) { cp_netware_native_stop(); }
void spool_netware_shutdown(void) { cp_net_async_shutdown(); }
