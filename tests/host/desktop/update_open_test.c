/* fx-updopen: the CiukiOS Update centre never opens by itself at a session
 * start; it opens only on a transition seen during the session.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/desktop/recovery.c"
#include <assert.h>

static struct ciuki_update_job kernel;
static unsigned launches, focuses, notices;
int ciuki_update(struct ciuki_update_job *j) { *j = kernel; return 0; }
int desk_task_launch(struct desktop *d, const char *app, const char *arg)
{
    (void)arg; launches++;
    snprintf(d->clients[0].application, sizeof(d->clients[0].application), "%s", app);
    d->clients[0].window = 1;   /* any non-NULL window */
    return 0;
}
void desk_focus(struct desktop *d, int i) { (void)d; (void)i; focuses++; }
void desk_minimize(struct desktop *d, int i) { (void)d; (void)i; }
void desk_shell_notify_system(struct desktop *d, int k, int u, const char *t, const char *x, const char *key, const char *l)
{ (void)d; (void)k; (void)u; (void)t; (void)x; (void)key; (void)l; notices++; }

int rc_status(const char *r, struct rc_status *s) { (void)r; (void)s; return -1; }
int rc_daily(const char *r, int64_t n, int o, int *m) { (void)r; (void)n; (void)o; (void)m; return 0; }
int ciuki_recovery_status(struct ciuki_recovery_status *s) { (void)s; return -1; }
int ciuki_system_job(unsigned k, uint32_t *a) { (void)k; (void)a; return -1; }
int ciuki_scandisk_report(unsigned dr, struct ciuki_scandisk *r) { (void)dr; (void)r; return -1; }
/* fx-hangdiag2: recovery.c reads the previous session's hang report;
 * no report here, as on a session without a recorded hang. */
int ciuki_hang_report(struct ciuki_hang_report *r) { (void)r; return -1; }
void desk_shell_notice_class(struct desktop *d, const char *t, const char *x, int i) { (void)d; (void)t; (void)x; (void)i; }
void desk_shell_notify(struct desktop *d, const char *t, const char *x, int i, int k) { (void)d; (void)t; (void)x; (void)i; (void)k; }
void desk_zoom(struct desktop *d, int i) { (void)d; (void)i; }

static struct desktop *D;
static void tick(void) { D->now_ns += 2000000000ull; desk_recovery_tick(D); }
static void reset(void)
{
    memset(D, 0, sizeof(*D)); memset(&kernel, 0, sizeof(kernel));
    kernel.version = CIUKI_UPDATE_VERSION; kernel.size = sizeof(kernel);
    update_primed = 0; update_sequence = update_phase = update_generation = 0; update_target[0] = 0;
    update_poll_ns = 0; update_pending = 0; launches = focuses = notices = 0;
    D->shell = 1;
}
int main(void)
{
    D = calloc(1, sizeof(*D));
    /* The trial machine: installed earlier, the kernel keeps reporting DONE. */
    reset(); kernel.phase = CIUKI_UPDATE_PHASE_DONE; kernel.sequence = 3;
    tick(); tick();
    assert(launches == 0);
    /* A package already staged at boot: notification, no window. */
    reset(); kernel.phase = CIUKI_UPDATE_PHASE_PENDING; kernel.flags = CIUKI_UPDATE_FLAG_PENDING; kernel.pending_files = 2;
    kernel.sequence = 1; memcpy(kernel.target, "ab", 3);
    tick();
    assert(launches == 0 && notices == 1);
    tick(); assert(launches == 0);
    /* Staged during the session: IDLE -> VERIFY -> PENDING. */
    reset(); tick(); assert(launches == 0);
    kernel.phase = CIUKI_UPDATE_PHASE_VERIFY; tick(); assert(launches == 1);
    kernel.phase = CIUKI_UPDATE_PHASE_PENDING; kernel.flags = CIUKI_UPDATE_FLAG_PENDING; kernel.pending_files = 2;
    kernel.sequence = 1; memcpy(kernel.target, "ab", 3);
    tick(); assert(launches == 1 && focuses == 1 && notices >= 1);
    /* DONE alone never opens it. */
    D->clients[0].window = 0; kernel.phase = CIUKI_UPDATE_PHASE_DONE; kernel.flags = 0; tick();
    assert(launches == 1);
    free(D);
    puts("PASS update_open: 4 cases");
    return 0;
}
