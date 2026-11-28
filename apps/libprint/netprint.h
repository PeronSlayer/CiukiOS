/* SPDX-License-Identifier: MIT
 * Private redirector backend of the network print provider (netprint.c).
 * The canonical backend is the session's network redirector: open(2) of
 * \\server\printer for writing creates the remote spool file, write(2)
 * transmits and close(2) queues the job. Host fixtures substitute a
 * backend over the same kernel router. No public SDK/ABI. */
#ifndef CIUKI_PRINT_NETPRINT_H
#define CIUKI_PRINT_NETPRINT_H
#include <stddef.h>
/* Returned by write and close of a backend that works on its own thread (netprint_async.h): nothing happened yet, repeat the same call later. */
#define CP_NET_PENDING (-3)
struct cp_net_backend {
    void *ctx;
    /* A handle >= 0, or -1/errno (the printer is unreachable: Offline). */
    int (*open)(void *ctx, const char *target);
    /* Accepted bytes, or -1/errno. */
    int (*write)(void *ctx, int handle, const void *data, size_t n);
    /* 0 only after the server has queued the complete file. */
    int (*close)(void *ctx, int handle);
    /* Abandon the unfinished spool file without queuing it. lost is set
     * when the transport already failed (nothing remains to withdraw). */
    void (*abort)(void *ctx, int handle, const char *target, int lost);
};
/* Withdraw every unfinished remote copy of this process. Registered with
 * atexit on first use: a stopping worker must not let process exit close
 * (and so queue) half-sent spool files. The next worker resends them. */
void cp_network_abandon(void);
/* NULL restores the canonical backend. */
void cp_network_backend(const struct cp_net_backend *);
/* The backend in use (NULL on a host build without one): what a provider that sits in front of the canonical one (netprint_netware.h) wraps. */
const struct cp_net_backend *cp_network_backend_current(void);
#endif
