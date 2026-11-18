/* SPDX-License-Identifier: MIT
 * fx-acctpics: the session account's picture for the shell.
 *
 * The desktop runs with the session user's credential, the same as the
 * Control Panel's User Accounts page; it asks the SYSTEM account service
 * for the account list once in a worker thread (ACCOUNTS service, CPA_READ:
 * QUERY_SELF then LIST, apps/control/accounts_client.c) and keeps only the
 * caller's own picture name. The service filters what a Standard user or
 * Guest sees; nothing here is an authority and no secret is involved. The
 * call may wait for the service (15 s link timeout), so it never runs on
 * the input/presentation loop: the shell adopts the latest answer when it
 * builds the Start menu or the Log Off confirmation, and asks again then
 * (a picture changed in the Control Panel shows at the next opening). */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "account_picture_query.h"
#include "worker_role.h"
#include "../control/accounts_client.h"
#include "../libdeskui/deskui.h"
#include "../logon/logon_proto.h"
#include "../logon/sys_ciuki.h"
#include <ciuki/security.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define REFRESH_NS 2000000000ull

static struct {
    pthread_mutex_t lock;
    int running, answered, generation, seen;
    uint64_t started;
    char icon[DU_ICON_ACCOUNT_NAME];
    void (*wake)(void *);
    void *ctx;
} Q = {.lock = PTHREAD_MUTEX_INITIALIZER};
static struct lgn_client link_;   /* used by the worker only, one at a time */

static uint64_t now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}
static int call(void *ctx, uint32_t op, uint64_t generation, const void *body, size_t n, void *reply, size_t cap, size_t *used, int *status)
{
    (void)ctx;
    if (!link_.sys) lgn_client_init(&link_, &lgn_client_ciuki, CIUKI_SECURITY_SERVICE_ACCOUNTS, CIUKI_SECURITY_ROLE_ACCOUNT);
    return lgn_client_call(&link_, op, generation, body, n, reply, cap, used, status, 15000);
}
static int self(void *ctx, uint32_t *uid, uint32_t groups[8], unsigned *count)
{
    (void)ctx;
    struct ciuki_security_args a = {.version = 1, .size = 64, .operation = CIUKI_SECURITY_QUERY_SELF};
    struct ciuki_credential c; memset(&c, 0, sizeof(c));
    int e = lgn_client_ciuki.security(lgn_client_ciuki.ctx, &a, NULL, 0, &c, sizeof(c));
    if (e) return e < 0 ? e : -EIO;
    *uid = c.uid; *count = c.group_count > 8 ? 8 : c.group_count;
    for (unsigned i = 0; i < *count; i++) groups[i] = c.groups[i];
    return 0;
}
static const struct cpa_transport transport = {NULL, call, self, NULL};

static void *worker(void *unused)
{
    (void)unused;
    desk_worker_role("account-picture");
    struct cpa_request *q = calloc(1, sizeof(*q));
    struct cpa_view *v = calloc(1, sizeof(*v));
    char icon[DU_ICON_ACCOUNT_NAME] = "";
    int e = q && v ? (q->action = CPA_READ, cpa_execute(&transport, q, v)) : -ENOMEM;
    if (!e && v->valid) {
        const struct cpa_record *r = cpa_find(v, v->self_uid);
        snprintf(icon, sizeof(icon), "%s%s", DU_ICON_ACCOUNT_PREFIX, du_account_picture_resolve(r ? r->picture : NULL, v->self_uid));
    }
    fprintf(stderr, "[desktop] account picture query result=%d found=%d\n", e, icon[0] != 0);
    if (q) { cpa_wipe(q, sizeof(*q)); free(q); }
    free(v);
    pthread_mutex_lock(&Q.lock);
    if (icon[0] && strcmp(icon, Q.icon)) { memcpy(Q.icon, icon, sizeof(icon)); Q.generation++; }
    Q.answered = 1; Q.running = 0;
    void (*wake)(void *) = Q.wake; void *ctx = Q.ctx;
    pthread_mutex_unlock(&Q.lock);
    if (wake) wake(ctx);
    return NULL;
}
int desk_account_picture_refresh(void (*wake)(void *), void *ctx)
{
    uint64_t now = now_ns();
    pthread_mutex_lock(&Q.lock);
    if (Q.running || (Q.started && now - Q.started < REFRESH_NS)) { pthread_mutex_unlock(&Q.lock); return 0; }
    Q.running = 1; Q.started = now; Q.wake = wake; Q.ctx = ctx;
    pthread_attr_t attr; pthread_t thread;
    int e = pthread_attr_init(&attr);
    if (!e) {
        (void)pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        e = pthread_create(&thread, &attr, worker, NULL);
        pthread_attr_destroy(&attr);
    }
    if (e) Q.running = 0;
    pthread_mutex_unlock(&Q.lock);
    return -e;
}
int desk_account_picture_icon(char *out, size_t size)
{
    if (!out || !size) return 0;
    pthread_mutex_lock(&Q.lock);
    int changed = Q.answered && Q.icon[0] && Q.generation != Q.seen;
    if (changed) { snprintf(out, size, "%s", Q.icon); Q.seen = Q.generation; }
    pthread_mutex_unlock(&Q.lock);
    return changed;
}
