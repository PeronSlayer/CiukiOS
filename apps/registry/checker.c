/* sec-sysvc2: Registry Checker in the SYSTEM registry broker (checker.h;
 * research docs/validation/sec-sysvc2.md). The broker owns the machine
 * registry since sec-k06, so its backups and restores run here, as SYSTEM,
 * after the caller's check: listing, backups, restores and repairs are for
 * administrators (the Windows 98 Registry Checker restore and Windows XP
 * System Restore are administrator tools); the daily backup is a SYSTEM job
 * any session's desktop may ask for, made at most once a local day by the
 * broker's own clock (XP's System Restore makes its daily checkpoint as
 * LocalSystem whoever is logged on). No path or time comes from a request.
 * SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "checker.h"
#include "broker.h"
#include "../sysrecovery/recovery.h"
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int administrator(const struct rb_identity *c)
{
    if (!c->uid) return 1;
    for (unsigned i = 0; i < c->group_count && i < 8; i++) if (c->groups[i] == 544) return 1;
    return 0;
}
static void say(struct rb_checker *k, const char *line) { if (k->log) k->log(k->context, line); }
void rb_checker_boot(struct rb_checker *k)
{
    k->restored = 0; k->from[0] = k->applied[0] = 0;
    int e = rc_apply_pending(k->root, k->applied);
    int f = rc_autorestore_start(k->root, &k->restored, k->from);
    k->boot_error = e ? e : f;
    char line[160];
    snprintf(line, sizeof(line), "[registry] checker start restore=%s autorestore=%u from=%s result=%d",
             k->applied[0] ? k->applied : "-", k->restored, k->from[0] ? k->from : "-", k->boot_error);
    say(k, line);
}
static int reply_record(uint8_t *out, size_t cap, size_t *used, const struct rc_backup *b)
{
    if (cap < 32 + RC_WIRE) return -EINVAL;
    rb_put32(out + 4, 1); rc_wire_put(b, out + 32); *used = 32 + RC_WIRE;
    return 0;
}
int rb_checker_exchange(struct rb_checker *k, const struct rb_identity *c, unsigned op,
                        const uint8_t *in, size_t n, uint8_t *out, size_t cap, size_t *used)
{
    if (!k || !c || !in || !out || !used || n < 32 || cap < 32 || rb_get32(in) != 1) return -EINVAL;
    for (unsigned i = 4; i < 32; i++) if (in[i]) return -EINVAL;
    size_t tail = op == RB_CHECKER_BACKUP ? RC_COMMENT : op == RB_CHECKER_RESTORE ? 16 : 0;
    if (n != 32 + tail) return -EINVAL;
    int admin = administrator(c);
    if (op != RB_CHECKER_DAILY && op != RB_CHECKER_STATUS && !admin) return -EPERM;
    memset(out, 0, 32); rb_put32(out, 1); *used = 32;
    char line[160]; int e = 0;
    switch (op) {
    case RB_CHECKER_LIST: {
        struct rc_backup *list = calloc(100, sizeof(*list));
        if (!list) return -ENOMEM;
        int count = rc_list(k->root, list, 100);
        if (count >= 0 && cap < 32 + (size_t)count * RC_WIRE) count = (int)((cap - 32) / RC_WIRE);
        if (count < 0) e = count;
        else {
            rb_put32(out + 4, (uint32_t)count);
            for (int i = 0; i < count; i++) rc_wire_put(&list[i], out + 32 + (size_t)i * RC_WIRE);
            *used = 32 + (size_t)count * RC_WIRE;
        }
        free(list);
        return e;
    }
    case RB_CHECKER_BACKUP: {
        char comment[RC_COMMENT];
        memcpy(comment, in + 32, RC_COMMENT);
        if (comment[RC_COMMENT - 1]) return -EINVAL;
        for (size_t i = 0; comment[i]; i++) if ((unsigned char)comment[i] < 32 || (unsigned char)comment[i] > 126) return -EINVAL;
        int offset = 0; int64_t now = k->now ? k->now(k->context, &offset) : 0;
        struct rc_backup made;
        e = rc_backup(k->root, comment[0] ? comment : NULL, now, k->started && k->started(k->context) == 1, &made);
        snprintf(line, sizeof(line), "[registry] checker backup uid=%u name=%s result=%d", c->uid, e ? "-" : made.name, e);
        say(k, line);
        return e ? e : reply_record(out, cap, used, &made);
    }
    case RB_CHECKER_RESTORE: {
        char name[16];
        memcpy(name, in + 32, 16);
        if (name[15]) return -EINVAL;
        e = rc_stage_restore(k->root, name);
        snprintf(line, sizeof(line), "[registry] checker restore requested uid=%u name=%s result=%d", c->uid, name, e);
        say(k, line);
        return e;
    }
    case RB_CHECKER_FIX: {
        if (cap < 48) return -EINVAL;
        unsigned restored = 0; char from[16];
        e = rc_autorestore(k->root, &restored, from);
        snprintf(line, sizeof(line), "[registry] checker fix uid=%u restored=%u result=%d", c->uid, restored, e);
        say(k, line);
        if (e) return e;
        rb_put32(out + 4, restored); memcpy(out + 32, from, 16); *used = 48;
        return 0;
    }
    case RB_CHECKER_DAILY: {
        if (!k->now) return -EOPNOTSUPP;
        int offset = 0, made = 0; int64_t now = k->now(k->context, &offset);
        e = rc_daily(k->root, now, offset, &made);
        if (e || !made) return e;
        /* The newest backup is the one just made. */
        struct rc_backup list[RC_MAX_BACKUPS + 4];
        if (rc_list(k->root, list, RC_MAX_BACKUPS + 4) < 1) return -EIO;
        snprintf(line, sizeof(line), "[registry] checker daily backup uid=%u session=%u name=%s", c->uid, c->session, list[0].name);
        say(k, line);
        return reply_record(out, cap, used, &list[0]);
    }
    case RB_CHECKER_STATUS: {
        if (cap < 80) return -EINVAL;
        unsigned damaged = 0; char pending[16];
        e = rc_scan(k->root, &damaged);
        if (e) return e;
        if (rc_pending(k->root, pending) <= 0) pending[0] = 0;
        rb_put32(out + 4, damaged); rb_put32(out + 8, k->restored);
        memcpy(out + 32, k->from, 16); memcpy(out + 48, k->applied, 16); memcpy(out + 64, pending, 16);
        *used = 80;
        return 0;
    }
    default: return -EOPNOTSUPP;
    }
}

/* ---- fx-w32fix round 3 (lead decision 2): backups written by a worker ----
 * The broker's thread validates the request and copies the registry in
 * memory (rb_checker_begin); one worker thread writes the archive. The job
 * owns its copy: the worker touches no broker state, only the backup
 * directory and the configuration files it reads, so no lock is shared.
 * `done` is published with release order after the results; the broker
 * reads it with acquire order and joins the thread before using them. */
struct rb_checker_job {
    pthread_t thread;
    int threaded, done, status, made;
    unsigned op;
    uint32_t uid, session;
    int64_t now;
    int offset;
    bool started;
    char comment[RC_COMMENT];
    const char *root;
    struct rc_capture *capture;
    struct rc_backup record;
    /* fx-w32fix round 4 (lead decision 2): System Backup's export
     * (RB_SNAPSHOT_BEGIN): the CRB image the worker built, for the broker. */
    uint8_t *image;
    size_t image_bytes;
    uint64_t snapshot_ms, write_ms;
    void (*gate)(void *);
    void *context;
};
static uint64_t monotonic_ms(void)
{
    struct timespec t;
    return clock_gettime(CLOCK_MONOTONIC, &t) ? 0 : (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}
static void *job_run(void *p)
{
    struct rb_checker_job *j = p;
    if (j->gate) j->gate(j->context);
    uint64_t t0 = monotonic_ms();
    if (j->op == RB_CHECKER_BACKUP) {
        j->status = rc_capture_backup(j->root, j->capture, j->comment[0] ? j->comment : NULL, j->now, j->started, &j->record);
        j->made = !j->status;
    } else if (j->op == RB_SNAPSHOT_BEGIN)
        j->status = rc_capture_export(j->root, j->capture, "System Backup registry snapshot", j->now, j->started,
                                      &j->image, &j->image_bytes);
    else j->status = rc_capture_daily(j->root, j->capture, j->now, j->offset, &j->made, &j->record);
    j->write_ms = monotonic_ms() - t0;
    __atomic_store_n(&j->done, 1, __ATOMIC_RELEASE);
    return NULL;
}
int rb_checker_begin(struct rb_checker *k, const struct rb_identity *c, unsigned op, const uint8_t *in, size_t n,
                     int hive_given, uint8_t *hive, size_t hive_bytes, unsigned hive_slot)
{
    uint64_t t0 = monotonic_ms();
    int e = 0;
    if (!k || !c || !in || n < 32 || rb_get32(in) != 1 ||
        (op != RB_CHECKER_BACKUP && op != RB_CHECKER_DAILY && op != RB_SNAPSHOT_BEGIN)) e = -EINVAL;
    for (unsigned i = 4; !e && i < 32; i++) if (in[i]) e = -EINVAL;
    if (!e && n != 32 + (op == RB_CHECKER_BACKUP ? RC_COMMENT : 0)) e = -EINVAL;
    if (!e && op != RB_CHECKER_DAILY && !administrator(c)) e = -EPERM;   /* BACKUP and the export */
    char comment[RC_COMMENT] = { 0 };
    if (!e && op == RB_CHECKER_BACKUP) {
        memcpy(comment, in + 32, RC_COMMENT);
        if (comment[RC_COMMENT - 1]) e = -EINVAL;
        for (size_t i = 0; !e && comment[i]; i++) if ((unsigned char)comment[i] < 32 || (unsigned char)comment[i] > 126) e = -EINVAL;
    }
    if (!e && op == RB_CHECKER_DAILY && !k->now) e = -EOPNOTSUPP;
    if (!e && k->job) e = -EBUSY;
    struct rb_checker_job *j = e ? NULL : calloc(1, sizeof(*j));
    if (!e && !j) e = -ENOMEM;
    if (e) { free(hive); return e; }
    /* The copy, here between requests: what clients see at this moment. */
    e = rc_capture_registry(k->root, hive_given, hive, hive_bytes, hive_slot, &j->capture);
    if (e) { free(j); return e; }
    j->op = op; j->uid = c->uid; j->session = c->session; j->root = k->root;
    memcpy(j->comment, comment, sizeof(comment));
    j->offset = 0; j->now = k->now ? k->now(k->context, &j->offset) : 0;
    j->started = op == RB_CHECKER_DAILY || (k->started && k->started(k->context) == 1);
    j->gate = k->job_gate; j->context = k->context;
    j->snapshot_ms = monotonic_ms() - t0;
    k->job = j;
    if (pthread_create(&j->thread, NULL, job_run, j)) job_run(j);   /* no thread: written now, answered the same way */
    else j->threaded = 1;
    return -EINPROGRESS;
}
static void image_drop(struct rb_checker_job *j)
{
    if (j->image) { memset(j->image, 0, j->image_bytes); free(j->image); }
    j->image = NULL; j->image_bytes = 0;
}
int rb_checker_job(const struct rb_checker *k)
{
    if (!k || !k->job) return 0;
    return __atomic_load_n(&k->job->done, __ATOMIC_ACQUIRE) ? 2 : 1;
}
/* The finished job: joined, logged, its reply written (out NULL: the
 * requester left) or, for an export, its image handed over (image NULL:
 * dropped); the job is freed. */
static int finish(struct rb_checker *k, uint8_t *out, size_t cap, size_t *used, uint8_t **image, size_t *bytes)
{
    if (used) *used = 0;
    if (rb_checker_job(k) != 2) return -EINVAL;
    struct rb_checker_job *j = k->job;
    if (j->threaded) pthread_join(j->thread, NULL);
    int is_export = j->op == RB_SNAPSHOT_BEGIN, given = is_export ? image != NULL : out != NULL;
    const char *gone = given ? "" : " requester=gone";
    char line[200];
    if (is_export)
        snprintf(line, sizeof(line), "[registry] checker export uid=%u bytes=%llu result=%d snapshot_ms=%llu write_ms=%llu%s",
                 j->uid, (unsigned long long)j->image_bytes, j->status, (unsigned long long)j->snapshot_ms,
                 (unsigned long long)j->write_ms, gone);
    else if (j->op == RB_CHECKER_BACKUP)
        snprintf(line, sizeof(line), "[registry] checker backup uid=%u name=%s result=%d snapshot_ms=%llu write_ms=%llu%s",
                 j->uid, j->status ? "-" : j->record.name, j->status, (unsigned long long)j->snapshot_ms,
                 (unsigned long long)j->write_ms, gone);
    else
        snprintf(line, sizeof(line), "[registry] checker daily backup uid=%u session=%u name=%s result=%d snapshot_ms=%llu write_ms=%llu%s",
                 j->uid, j->session, j->made ? j->record.name : "-", j->status, (unsigned long long)j->snapshot_ms,
                 (unsigned long long)j->write_ms, gone);
    if (j->status || j->made || j->op != RB_CHECKER_DAILY) say(k, line);   /* a day already backed up stays quiet */
    int e = j->status;
    if (is_export) {
        if (!e && image) {
            if (!j->image || !j->image_bytes) e = -EIO;
            else { *image = j->image; *bytes = j->image_bytes; j->image = NULL; j->image_bytes = 0; }
        }
        image_drop(j);
    } else if (!e && out) {
        if (cap < 32) e = -EINVAL;
        else {
            memset(out, 0, 32); rb_put32(out, 1); if (used) *used = 32;
            if (j->made) { size_t got = 0; e = reply_record(out, cap, &got, &j->record); if (!e && used) *used = got; }
        }
    }
    rc_capture_free(j->capture);
    free(j); k->job = NULL;
    return e;
}
int rb_checker_finish(struct rb_checker *k, uint8_t *out, size_t cap, size_t *used)
{
    if (rb_checker_job(k) == 2 && k->job->op == RB_SNAPSHOT_BEGIN && out) {   /* an export has no reply */
        (void)finish(k, NULL, 0, used, NULL, NULL);
        return -EINVAL;
    }
    return finish(k, out, cap, used, NULL, NULL);
}
int rb_checker_take(struct rb_checker *k, uint8_t **image, size_t *bytes)
{
    if (!image || !bytes) return -EINVAL;
    *image = NULL; *bytes = 0;
    if (rb_checker_job(k) != 2) return -EINVAL;
    if (k->job->op != RB_SNAPSHOT_BEGIN) { (void)finish(k, NULL, 0, NULL, NULL, NULL); return -EINVAL; }
    return finish(k, NULL, 0, NULL, image, bytes);
}
void rb_checker_join(struct rb_checker *k)
{
    if (!k || !k->job) return;
    if (k->job->threaded) { pthread_join(k->job->thread, NULL); k->job->threaded = 0; }
    __atomic_store_n(&k->job->done, 1, __ATOMIC_RELEASE);
    (void)rb_checker_finish(k, NULL, 0, NULL);
}

