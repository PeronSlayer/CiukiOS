/* SPDX-License-Identifier: MIT
 * fx-pointprint continuation 21: a dead network printer must not stall the spooler's other queues.
 *
 * The Windows spooler prints each printer on its own thread (a port monitor thread per port): a document waiting on a server that does not answer holds that
 * printer only. The CiukiOS print worker is one thread that steps through every job; the SMB open, the NetWare SAP/NCP connect and every NCP round trip block
 * for seconds on a dead server. This adapter gives each network connection its own helper thread and turns the backend (netprint.h) into one that never blocks:
 *   open   returns a handle at once; the connection is made on the helper thread (a failure shows at the first write, as the open's errno);
 *   write  hands one buffer to the helper and returns CP_NET_PENDING (-3); the same call repeated after the helper finished returns the helper's result
 *          (accepted bytes, or -1 with errno), which is what the synchronous backend would have returned;
 *   close  likewise (0 / -1, or CP_NET_PENDING while it runs);
 *   abort  never waits: an operation in flight finishes on its thread, which then abandons the connection itself.
 * The helper rings `wake` whenever it finishes, so the worker sleeps until something is ready instead of polling. At most CP_ASYNC_SLOTS connections exist; a
 * further open is EBUSY (the job stays Offline and is retried). The inner backend must be callable from several threads at once, each with its own handle.
 * One connection serves one job copy at a time: netprint.c keeps one remote per (queue, job, copy), and the spooler lets only one job of a printer
 * talk to its server at a time (print.c). */
#ifndef CIUKI_PRINT_NETPRINT_ASYNC_H
#define CIUKI_PRINT_NETPRINT_ASYNC_H
#include "netprint.h"

#define CP_ASYNC_SLOTS 8u
#define CP_ASYNC_BUFFER 2048u        /* the largest write handed over (the spooler's steps are 1 KiB) */
/* The adapter over `inner` (the pointer must stay valid). `wake` (may be NULL) is called from a helper thread, with no lock held, after every finished operation. */
const struct cp_net_backend *cp_net_async(const struct cp_net_backend *inner, void (*wake)(void *), void *wake_ctx);
/* Abandons every connection and joins the helper threads: a worker that is stopping calls it after asking the inner providers to stop their waits. */
void cp_net_async_shutdown(void);
/* How many connections have an operation in flight (tests, and the worker's wait decision). */
unsigned cp_net_async_busy(void);
#endif
