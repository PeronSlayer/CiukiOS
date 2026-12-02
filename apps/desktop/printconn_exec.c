/* SPDX-License-Identifier: MIT
 * fx-pointprint continuation 20: see printconn_exec.h. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "printconn_exec.h"
#include "../libprint/printconn_status.h"
#include <errno.h>
#include <string.h>

static void note(const struct pcx *x, const char *event, uint32_t value)
{ if (x->io.record) x->io.record(x->io.ctx, event, value); }
void pcx_init(struct pcx *x, const struct pcx_io *io)
{
    memset(x, 0, sizeof(*x));
    x->io = *io;
    pthread_mutex_init(&x->lock, NULL);
}
void pcx_destroy(struct pcx *x) { pthread_mutex_destroy(&x->lock); }
enum pcx_state pcx_state(struct pcx *x)
{
    pthread_mutex_lock(&x->lock);
    enum pcx_state s = x->state;
    pthread_mutex_unlock(&x->lock);
    return s;
}
uint32_t pcx_launch_error(int e)
{
    if (e > 0) e = -e;
    switch (e) {
    case -ENOENT: return 2;                       /* ERROR_FILE_NOT_FOUND: the Printers program is not installed */
    case -ENOMEM: return 14;                      /* ERROR_OUTOFMEMORY */
    case -EACCES: case -EPERM: return 5;          /* ERROR_ACCESS_DENIED */
    case -EAGAIN: case -EBUSY: return 170;        /* ERROR_BUSY: no free program slot, or a session ending */
    default: return 31;                           /* ERROR_GEN_FAILURE */
    }
}
/* One TAKE/DONE exchange. The request carries two empty strings (path, name) as the service's other desktop calls do. */
static uint32_t call(struct pcx *x, unsigned action, uint32_t key, uint32_t type, struct w32r_reply *reply, uint8_t *data, size_t cap)
{
    struct { struct w32r_request r; char empty[2]; } in;
    memset(&in, 0, sizeof(in));
    in.r.version = W32R_VERSION; in.r.op = W32R_PRINT_CONNECT; in.r.index = action; in.r.key = key; in.r.type = type;
    in.r.path_bytes = 1; in.r.name_bytes = 1;
    uint8_t out[sizeof(struct w32r_reply) + W32R_PC_PATH + W32R_PC_NAME];
    uint32_t used = 0, e = x->io.exchange(x->io.ctx, &in, (uint32_t)(sizeof(struct w32r_request) + 2), out, (uint32_t)sizeof(out), &used);
    if (e) return e;
    if (used < sizeof(*reply)) return 13;                       /* ERROR_INVALID_DATA */
    memcpy(reply, out, sizeof(*reply));
    if (reply->version != W32R_VERSION || reply->name_bytes) return 13;
    if (reply->error) return reply->error;
    if (reply->data_bytes > cap || used != sizeof(*reply) + reply->data_bytes) return 13;
    if (reply->data_bytes) memcpy(data, out + sizeof(*reply), reply->data_bytes);
    return 0;
}
int pcx_take(struct pcx *x)
{
    pthread_mutex_lock(&x->lock);
    int busy = x->state != PCX_IDLE;
    pthread_mutex_unlock(&x->lock);
    if (busy) return 0;
    struct w32r_reply r;
    uint8_t data[W32R_PC_PATH + W32R_PC_NAME];
    uint32_t e = call(x, W32R_PC_TAKE, 0, 0, &r, data, sizeof(data));
    if (e == 259) { x->take_error = 0; return 0; }               /* ERROR_NO_MORE_ITEMS: nothing waits */
    if (e) {
        if (e != x->take_error) note(x, "[printconn] take failed", e);
        x->take_error = e;
        return -1;
    }
    x->take_error = 0;
    /* path NUL name NUL, both inside what the service may send */
    size_t pl = strnlen((const char *)data, r.data_bytes);
    if (r.data_bytes < 2 || pl >= W32R_PC_PATH || pl + 1 >= r.data_bytes ||
        strnlen((const char *)data + pl + 1, r.data_bytes - pl - 1) >= W32R_PC_NAME || (r.type != 1 && r.type != 2) || !r.key) {
        note(x, "[printconn] take refused: malformed", r.key);
        /* A request we cannot read is finished as invalid so its client is not left waiting. */
        pthread_mutex_lock(&x->lock);
        memset(x->path, 0, sizeof(x->path)); memset(x->name, 0, sizeof(x->name));
        x->token = r.key; x->kind = r.type; x->client = r.disposition; x->pid = 0; x->result = 87; x->state = r.key ? PCX_FINISHED : PCX_IDLE;
        x->report_tries = 0;
        pthread_mutex_unlock(&x->lock);
        return r.key ? 1 : -1;
    }
    pthread_mutex_lock(&x->lock);
    x->token = r.key; x->kind = r.type; x->client = r.disposition; x->pid = 0; x->result = 0;
    x->launch_tries = x->report_tries = 0; x->abandoned = 0; x->close_frames = x->close_tries = 0; x->early_next = 0; memset(x->early, 0, sizeof(x->early));
    memset(x->path, 0, sizeof(x->path)); memset(x->name, 0, sizeof(x->name));
    memcpy(x->path, data, pl); memcpy(x->name, data + pl + 1, strlen((const char *)data + pl + 1));
    x->state = PCX_TAKEN;
    pthread_mutex_unlock(&x->lock);
    note(x, "[printconn] taken", r.key);
    return 1;
}
int pcx_report(struct pcx *x)
{
    pthread_mutex_lock(&x->lock);
    if (x->state != PCX_FINISHED) { pthread_mutex_unlock(&x->lock); return 0; }
    uint32_t token = x->token, result = x->result;
    pthread_mutex_unlock(&x->lock);
    struct w32r_reply r;
    uint32_t e = call(x, W32R_PC_DONE, token, result, &r, NULL, 0);
    pthread_mutex_lock(&x->lock);
    /* 87: the service no longer has it (its client cancelled or the service restarted): nothing is owed. */
    if (!e || e == 87 || e == 5 || ++x->report_tries >= PCX_REPORT_TRIES) {
        x->state = PCX_IDLE; x->token = 0; x->pid = 0; x->abandoned = 0;
        pthread_mutex_unlock(&x->lock);
        note(x, e ? "[printconn] done refused" : "[printconn] done", e ? e : result);
        return e && e != 87 && e != 5 ? -1 : 1;
    }
    pthread_mutex_unlock(&x->lock);
    return -1;
}
int pcx_check(struct pcx *x)
{
    pthread_mutex_lock(&x->lock);
    enum pcx_state st = x->state;
    uint32_t token = x->token;
    int already = x->abandoned;
    pthread_mutex_unlock(&x->lock);
    if ((st != PCX_TAKEN && st != PCX_LAUNCHING && st != PCX_RUNNING) || !token || already) return already ? 1 : 0;
    struct w32r_reply r;
    uint32_t e = call(x, W32R_PC_POLL, token, 0, &r, NULL, 0);
    int gone;
    if (e == 87) gone = 1;                                        /* the service no longer has it: the caller collected its result or left */
    else if (e) return -1;                                        /* unreachable: asked again at the next look */
    else gone = r.disposition != W32R_PC_LAUNCHED;
    if (!gone) return 0;
    pthread_mutex_lock(&x->lock);
    if (x->token == token && (x->state == PCX_TAKEN || x->state == PCX_LAUNCHING || x->state == PCX_RUNNING)) { x->abandoned = 1; x->close_frames = 0; x->close_tries = 0; }
    pthread_mutex_unlock(&x->lock);
    note(x, "[printconn] caller gone", token);
    return 1;
}
int pcx_abandon_tick(struct pcx *x)
{
    pthread_mutex_lock(&x->lock);
    if (!x->abandoned) { pthread_mutex_unlock(&x->lock); return 0; }
    if (x->state == PCX_TAKEN) {                                  /* never started: nothing to close */
        x->result = PCS_CANCELLED; x->state = PCX_FINISHED; x->abandoned = 0;
        pthread_mutex_unlock(&x->lock);
        note(x, "[printconn] abandoned before launch", x->token);
        return 1;
    }
    if (x->state != PCX_RUNNING) {                                /* a start still binding its pid: closed once it has one; finished: nothing left */
        if (x->state == PCX_FINISHED || x->state == PCX_IDLE) x->abandoned = 0;
        pthread_mutex_unlock(&x->lock);
        return 0;
    }
    if (x->close_frames) { x->close_frames--; pthread_mutex_unlock(&x->lock); return 0; }
    int pid = x->pid, force = x->close_tries >= PCX_CLOSE_TRIES;
    x->close_tries++; x->close_frames = PCX_CLOSE_FRAMES;
    pthread_mutex_unlock(&x->lock);
    if (x->io.close) (void)x->io.close(x->io.ctx, pid, force);
    note(x, force ? "[printconn] caller gone: program ended" : "[printconn] caller gone: closing", (uint32_t)pid);
    return 0;
}
int pcx_launch(struct pcx *x)
{
    pthread_mutex_lock(&x->lock);
    if (x->state != PCX_TAKEN || x->abandoned) { pthread_mutex_unlock(&x->lock); return 0; }
    char path[W32R_PC_PATH], name[W32R_PC_NAME]; unsigned kind = x->kind;
    memcpy(path, x->path, sizeof(path)); memcpy(name, x->name, sizeof(name));
    x->state = PCX_LAUNCHING;
    pthread_mutex_unlock(&x->lock);
    int rv = x->io.launch(x->io.ctx, kind, path, name);
    pthread_mutex_lock(&x->lock);
    if (x->state != PCX_LAUNCHING) { pthread_mutex_unlock(&x->lock); return 1; }   /* a completion or exit already arrived */
    if (rv > 0) { x->pid = rv; x->state = PCX_RUNNING; }
    else if (rv < 0) {
        if ((rv == -EAGAIN || rv == -EBUSY) && ++x->launch_tries < PCX_LAUNCH_TRIES) x->state = PCX_TAKEN;   /* retried next frame */
        else { x->result = pcx_launch_error(rv); x->state = PCX_FINISHED; }
    }
    /* rv == 0: the pid arrives with pcx_started */
    int state = x->state;
    pthread_mutex_unlock(&x->lock);
    if (state == PCX_FINISHED) note(x, "[printconn] launch failed", (uint32_t)-rv);
    return state != PCX_TAKEN;
}
static int early_status(struct pcx *x, int pid, int *status)
{
    for (unsigned i = 0; i < PCX_EARLY; i++) if (x->early[i].pid == pid && pid > 0) { *status = x->early[i].status; x->early[i].pid = 0; return 1; }
    return 0;
}
void pcx_started(struct pcx *x, int rv)
{
    pthread_mutex_lock(&x->lock);
    if (x->state != PCX_LAUNCHING) { pthread_mutex_unlock(&x->lock); return; }
    if (rv > 0) {
        int status = 0;
        x->pid = rv;
        if (early_status(x, rv, &status)) { x->result = pcs_decode(status); x->state = PCX_FINISHED; }   /* ended before it was bound */
        else x->state = PCX_RUNNING;
    } else { x->result = pcx_launch_error(rv ? rv : -EIO); x->state = PCX_FINISHED; }
    pthread_mutex_unlock(&x->lock);
}
void pcx_exited(struct pcx *x, int pid, int status)
{
    if (pid <= 0) return;
    pthread_mutex_lock(&x->lock);
    if (x->state == PCX_RUNNING && x->pid == pid) { x->result = pcs_decode(status); x->state = PCX_FINISHED; }
    else if (x->state == PCX_LAUNCHING) {
        x->early[x->early_next % PCX_EARLY].pid = pid; x->early[x->early_next % PCX_EARLY].status = status; x->early_next++;
    }
    pthread_mutex_unlock(&x->lock);
}
