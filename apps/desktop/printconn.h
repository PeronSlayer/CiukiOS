/* SPDX-License-Identifier: MIT
 * fx-pointprint continuation 20: the desktop binding of the winspool relay (printconn_exec.h). A worker thread takes the
 * queued AddPrinterConnection requests of w32srv (woken by the service's W32C_WATCH_PRINTCONN event, once at start and at a slow
 * safety interval) and reports their results; the frame thread starts Printers through the desktop's ordinary launcher
 * (desk_task_launch_args, origin DESK_LAUNCH_PRINTCONN) and learns its end from the child reaper. */
#ifndef CIUKI_DESKTOP_PRINTCONN_H
#define CIUKI_DESKTOP_PRINTCONN_H
#include <stdint.h>
struct desktop;
#define DESK_PRINTCONN_SAFETY_MS 10000u   /* the worker looks even without an event: a dropped notification must not strand a caller */
#define DESK_PRINTCONN_RETRY_MS 1000u     /* between attempts to report a result the service could not take */
/* Frame thread, every turn: starts what the worker took and wakes the worker on the service's event. Starts the worker once. */
void desk_printconn_tick(struct desktop *);
/* Frame thread: the completion of a deferred launch of origin DESK_LAUNCH_PRINTCONN (a pid > 0 or -errno) and every reaped child. */
void desk_printconn_completed(struct desktop *, int pid_or_negative_errno);
void desk_printconn_exited(struct desktop *, uint32_t pid, int status);
void desk_printconn_stop(struct desktop *);
/* win32_native.c: 1 once after w32srv signalled a waiting request on the watch channel (or the channel changed). */
int desk_w32_printconn_event(void);
#endif
