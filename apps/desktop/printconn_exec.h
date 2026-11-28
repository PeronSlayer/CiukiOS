/* SPDX-License-Identifier: MIT
 * fx-pointprint continuation 20: the desktop's side of the winspool relay (W32R_PRINT_CONNECT, sdk/win32/include/w32/server.h).
 * A Win32 program's AddPrinterConnection("\\server\printer") queues a request in w32srv; the session's desktop takes it (TAKE),
 * starts the Printers program on that target (`printers --relay --network=\\server\printer`: the user's consent, media and
 * signature prompts and the SYSTEM installer broker are Printers' business), waits for it to end and reports the Win32 result
 * (DONE). The exit status of Printers carries the result (apps/libprint/printconn_status.h); a process ended by a signal was
 * cancelled (ERROR_CANCELLED). AddPrinterDriver (continuation 21) starts Printers on the driver (`printers --relay --driver-dir=<dir> --driver-name=<name>`:
 * the server-less Have Disk install, an administrator's act decided by the broker); its exit status carries the result the same way.
 *
 * This unit has no desktop dependency: the RPC to the service and the program launch are behind struct pcx_io, so that
 * tests/host/desktop/printconn_exec_test.c runs it against the production service. One request is active at a time (the
 * prompts are modal); the others wait in the service, whose own bound and the client's 30 s wait for "taken" apply.
 *
 * Threads: pcx_take and pcx_report make RPCs and belong to a worker (the desktop never blocks its frame thread on w32srv);
 * pcx_launch, pcx_started and pcx_exited belong to the frame thread. The structure has its own lock; no callback runs under it. */
#ifndef CIUKI_DESKTOP_PRINTCONN_EXEC_H
#define CIUKI_DESKTOP_PRINTCONN_EXEC_H
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include "../../sdk/win32/include/w32/server.h"

struct pcx_io {
    void *ctx;
    /* One request/reply exchange with w32srv (desk_w32_exchange's contract): 0, or the Win32 error of the transport. */
    uint32_t (*exchange)(void *ctx, const void *in, uint32_t n, void *out, uint32_t cap, uint32_t *used);
    /* Frame thread: start Printers for the request: kind 1 (AddPrinterConnection) with `path` = `\\server\printer` and `name` empty, kind 2 (AddPrinterDriver,
     * continuation 21) with `path` = the absolute directory of the driver's INF and `name` = the driver. A pid > 0, 0 when the start completes later
     * (pcx_started), or -errno. */
    int (*launch)(void *ctx, unsigned kind, const char *path, const char *name);
    void (*record)(void *ctx, const char *event, uint32_t value);   /* may be NULL */
    /* Frame thread (continuation 21): the caller of the running request cancelled it or exited, so the Printers program it started must go: ask its windows to
     * close (force = 0: the user's own Close, which a prompt of the program may answer) or, when that did not end it, end the process (force = 1). 0, or -errno. May be NULL. */
    int (*close)(void *ctx, int pid, int force);
};
enum pcx_state { PCX_IDLE, PCX_TAKEN, PCX_LAUNCHING, PCX_RUNNING, PCX_FINISHED };
#define PCX_EARLY 4u              /* exits seen while a start was still being bound to its pid */
#define PCX_LAUNCH_TRIES 600u     /* frames a busy launcher (no free slot) is retried before ERROR_BUSY */
#define PCX_REPORT_TRIES 20u      /* DONE attempts before an unreachable service is given up */
#define PCX_CLOSE_FRAMES 120u     /* frames between the close requests of an abandoned program, and before it is ended (about two seconds) */
#define PCX_CLOSE_TRIES 3u        /* close requests before the process is ended */
struct pcx {
    struct pcx_io io;
    pthread_mutex_t lock;
    enum pcx_state state;
    uint32_t token, client, result;
    unsigned kind, launch_tries, report_tries;
    int abandoned;             /* the caller no longer waits (continuation 21): the program it started is closed */
    unsigned close_frames, close_tries;
    uint32_t take_error;       /* the last failed TAKE: logged once per distinct error, not every safety interval */
    int pid;
    struct { int pid, status; } early[PCX_EARLY];
    unsigned early_next;
    char path[W32R_PC_PATH], name[W32R_PC_NAME];
};
void pcx_init(struct pcx *, const struct pcx_io *);
void pcx_destroy(struct pcx *);
/* Worker: takes the oldest queued request when none is active. 1 taken, 0 nothing to take (or busy), -1 the service failed. */
int pcx_take(struct pcx *);
/* Worker: reports a finished request. 1 reported (the request is released), 0 nothing finished, -1 the service could not be reached (kept, to retry;
 * released after PCX_REPORT_TRIES). */
int pcx_report(struct pcx *);
/* Worker (continuation 21): asks the service (POLL) whether the caller of the active request still waits. 1 when the caller is gone (the request is marked abandoned), 0
 * when it waits or there is nothing active, -1 when the service could not be reached (asked again later). */
int pcx_check(struct pcx *);
/* Frame thread, every turn: carries out an abandonment. A request not yet started finishes at once as ERROR_CANCELLED (nothing launches for a caller that left); a running
 * program is asked to close, again every PCX_CLOSE_FRAMES frames, and ended after PCX_CLOSE_TRIES requests. 1 when the state changed. */
int pcx_abandon_tick(struct pcx *);
/* Frame thread: starts the taken request. 1 when the state changed, 0 otherwise. */
int pcx_launch(struct pcx *);
void pcx_started(struct pcx *, int pid_or_negative_errno);   /* the completion of a deferred start */
void pcx_exited(struct pcx *, int pid, int status);          /* a reaped child (any pid; unrelated ones are ignored) */
enum pcx_state pcx_state(struct pcx *);
/* The Win32 result for a launch failure (-errno). */
uint32_t pcx_launch_error(int negative_errno);
#endif
