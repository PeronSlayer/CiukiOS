/* fx-upd12xfails round 2: the background spooler's notification channel to
 * the desktop (apps/printers/spool_notify.c) when the desktop's end has gone.
 *
 * The production notify code over a fake ciuki_channel_send that answers
 * as src/kernel/proc/channel.c does for a closed peer: SIGPIPE to the sender
 * (ignored, as /System/printspool's main now does), then EPIPE. Before the
 * change the descriptor was kept and every later job sent into the dead
 * channel again; now the first failure retires it with one record. A full
 * channel (EAGAIN) still drops only that notification.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../../apps/libprint/print.h"
#include <ciuki/channel.h>
/* ciuki/abi.h's integer SIG_* values are the guest ABI; this host test calls
 * glibc's signal() (SIGPIPE is 13 in both). */
#undef SIG_ERR
#undef SIG_DFL
#undef SIG_IGN
#define SIG_ERR ((__sighandler_t)-1)
#define SIG_DFL ((__sighandler_t)0)
#define SIG_IGN ((__sighandler_t)1)

void spool_notify_init(void);
void (*cp_job_outcome)(const struct cp_job *, const char *, unsigned, int);

enum { NOTIFY_FD = 77 };
static unsigned sends, mode;   /* mode: 0 accepted, 1 peer gone (EPIPE), 2 channel full (EAGAIN) */
int ciuki_channel_send(int fd, const struct ciuki_message *m, uint32_t flags)
{
    assert(fd == NOTIFY_FD && flags == DONTWAIT && m->length);
    sends++;
    if (mode == 1) { raise(SIGPIPE); errno = EPIPE; return -1; }
    if (mode == 2) { errno = EAGAIN; return -1; }
    return 0;
}
static void outcome(int ok)
{
    struct cp_job job; memset(&job, 0, sizeof(job));
    snprintf(job.title, sizeof(job.title), "Report");
    cp_job_outcome(&job, "Laser", 0, ok);
}
static int open_fd(int fd) { return fcntl(fd, F_GETFD) != -1; }

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    /* The spooler's main ignores SIGPIPE first (spool.c); its own test is test_service_sigpipe. */
    assert(signal(SIGPIPE, SIG_IGN) != SIG_ERR);
    int null = open("/dev/null", O_WRONLY);
    assert(null >= 0 && dup2(null, NOTIFY_FD) == NOTIFY_FD); close(null);
    assert(!setenv("CIUKI_NOTIFY_FD", "77", 1));
    spool_notify_init();
    assert(cp_job_outcome);

    outcome(1);                                   /* delivered */
    unsigned delivered = sends; assert(delivered >= 1 && open_fd(NOTIFY_FD));

    mode = 2; outcome(0);                         /* full: this one dropped, channel kept */
    assert(sends == delivered + 1 && open_fd(NOTIFY_FD));

    mode = 1; outcome(1);                         /* the desktop's end has gone */
    assert(sends == delivered + 2);
    assert(!open_fd(NOTIFY_FD) && errno == EBADF);  /* retired: the descriptor is closed */

    mode = 0; outcome(1); outcome(0);             /* later jobs send nothing into it */
    assert(sends == delivered + 2);
    puts("PASS printspool notify: EPIPE retires the channel once, EAGAIN drops one notification");
    return 0;
}
