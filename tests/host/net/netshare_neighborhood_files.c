/* SPDX-License-Identifier: MIT
 * fx-netnbhd: Files' real Find Computer reader (apps/files/network_objects.inc)
 * in its own translation unit, beside the real netshare daemon of
 * netshare_neighborhood_test.c. A wildcard query reads only the browse view:
 * no socket is opened (fn_lookup returns before NBNS for "*"). */
#include <arpa/inet.h>
#include <poll.h>
#include <sys/socket.h>
#include "../../../apps/control/profile_lock.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include "../../../apps/libdeskui/deskui.h"
#pragma clang diagnostic pop
#include "../../../apps/desktop/network_launch.h"
#define FILES_NETWORK_TEST
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#include "../../../apps/files/network_objects.inc"
#pragma clang diagnostic pop

const char *files_view_path(char out[NS_PATH]) { return fn_view_path(out); }
/* Find Computer with a wildcard: "<name> <address>" per result, in order. */
unsigned files_find(const char *query, char out[][48], unsigned cap)
{
    struct fn_objects *a = calloc(1, sizeof(*a));
    if (!a) abort();
    snprintf(a->query, sizeof(a->query), "%s", query);
    fn_lookup(a);
    if (a->error) { fprintf(stderr, "Find Computer error %d\n", a->error); abort(); }
    unsigned n = a->count < cap ? a->count : cap;
    for (unsigned i = 0; i < n; i++) snprintf(out[i], 48, "%s %s", a->peers[i].name, a->peers[i].address);
    free(a);
    return n;
}
