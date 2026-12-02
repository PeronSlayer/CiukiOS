/* Point and Print installer broker client. See pointprint_client.h. SPDX-License-Identifier: MIT */
#include "pointprint_client.h"
#include <ciuki/abi.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#define TIMEOUT_MS 60000u
void ppc_init(struct ppc *c, const struct lgn_client_sys *sys)
{
    memset(c, 0, sizeof(*c));
    c->sys = sys;
    lgn_client_init(&c->link, sys, PPW_SERVICE, PPW_ROLE);
}
void ppc_close(struct ppc *c) { if (c && c->sys) lgn_client_close(&c->link); }
static int consent_call(struct ppc *c, unsigned action, const char *target, const uint8_t manifest[32], uint64_t *ticket)
{
    if (!c || !c->sys || !target || !manifest || !ticket) return -EINVAL;
    if (strnlen(target, CIUKI_PRINT_TARGET_MAX) >= CIUKI_PRINT_TARGET_MAX) return -ENAMETOOLONG;
    struct ciuki_security_print_consent in, out;
    memset(&in, 0, sizeof(in)); memset(&out, 0, sizeof(out));
    in.version = CIUKI_SECURITY_PRINT_CONSENT_VERSION; in.size = sizeof(in); in.action = action;
    in.ticket_lo = (uint32_t)*ticket; in.ticket_hi = (uint32_t)(*ticket >> 32);
    memcpy(in.manifest, manifest, 32); memcpy(in.target, target, strlen(target) + 1);
    struct ciuki_security_args a = {.version = 1, .size = 64, .operation = CIUKI_SECURITY_PRINT_CONSENT};
    int e = c->sys->security(c->sys->ctx, &a, &in, sizeof(in), &out, sizeof(out));
    if (!e && action == CIUKI_PRINT_CONSENT_GRANT) *ticket = (uint64_t)out.ticket_lo | (uint64_t)out.ticket_hi << 32;
    return e;
}
int ppc_consent(struct ppc *c, const char *target, const uint8_t manifest[32], uint64_t *ticket)
{
    if (!ticket) return -EINVAL;
    *ticket = 0;
    return consent_call(c, CIUKI_PRINT_CONSENT_GRANT, target, manifest, ticket);
}
int ppc_revoke(struct ppc *c, const char *target, const uint8_t manifest[32], uint64_t ticket)
{ return consent_call(c, CIUKI_PRINT_CONSENT_REVOKE, target, manifest, &ticket); }

int ppc_restage(const struct pp_package *pkg, const char *parent, const uint8_t nonce[16], struct pp_stage *st)
{
    if (!pkg || !parent || !nonce || !st) return -EINVAL;
    struct pp_metadata *md = calloc(1, sizeof(*md)); struct pp_manifest *mf = calloc(1, sizeof(*mf));
    uint8_t *buf = malloc(PP_COPY_BYTES);
    int e = !md || !mf || !buf ? -ENOMEM : 0;
    if (!e) e = pp_package_records(pkg, md, mf);
    if (!e) e = pp_stage_init(st, parent, nonce);
    if (!e) e = pp_stage_begin(st);
    for (unsigned i = 0; !e && i < md->count; i++) {
        if ((e = pp_stage_open(st, md->files[i].name))) break;
        uint32_t at = 0;
        while (at < mf->files[i].bytes) {
            unsigned want = mf->files[i].bytes - at > PP_COPY_BYTES ? PP_COPY_BYTES : mf->files[i].bytes - at;
            int got = pp_package_read(pkg, i, at, buf, want);
            if (got <= 0) { e = got < 0 ? got : -EIO; break; }
            if ((e = pp_stage_write(st, buf, (unsigned)got))) break;
            at += (uint32_t)got;
        }
        if (!e) e = pp_stage_finish(st);
    }
    if (!e) e = pp_stage_seal(st, mf);
    if (e) pp_stage_abort(st);
    free(md); free(mf); free(buf);
    return e;
}
static int call(struct ppc *c, uint32_t op, const void *body, size_t n, struct ppw_reply *reply)
{
    size_t used = 0; int status = 0;
    int e = lgn_client_call(&c->link, op, 0, body, n, reply, sizeof(*reply), &used, &status, TIMEOUT_MS);
    if (e) return e;
    if (status) return status;
    if (used != sizeof(*reply) || reply->version != PPW_VERSION) return -EPROTO;
    return 0;
}
int ppc_install(struct ppc *c, const struct pp_install_request *q, const struct pp_metadata *md, const struct pp_stage *st,
                unsigned acknowledged, ppc_create_fn create, void *ctx, struct pp_install_result *result,
                struct ppw_reply *reply_out)
{
    if (!c || !c->sys || !q || !md || !st || (!create && !q->driver_only) || !result || !reply_out) return -EINVAL;
    memset(result, 0, sizeof(*result)); memset(reply_out, 0, sizeof(*reply_out));
    if (!st->owned || !st->sealed || strnlen(st->path, PPW_STAGE) >= PPW_STAGE || strnlen(q->target, PP_PATH) >= PPW_TARGET)
        return -EINVAL;
    struct ppw_commit *w = calloc(1, sizeof(*w)); if (!w) return -ENOMEM;
    w->version = PPW_VERSION; w->flags = (acknowledged ? PPW_FLAG_ACK : 0u) | (q->driver_only ? PPW_FLAG_DRIVER_ONLY : 0u); w->ticket = q->consent_ticket;
    memcpy(w->target, q->target, strlen(q->target) + 1);
    memcpy(w->manifest_digest, q->manifest_digest, 32); memcpy(w->binding, q->binding, 32);
    w->bound = q->bound; w->existing = (uint32_t)q->existing; w->answer = (uint32_t)q->answer;
    w->make_default = q->make_default; w->capture = q->capture; w->peer = (uint32_t)md->peer; w->revision = md->revision;
    memcpy(w->existing_digest, q->existing_digest, 32);
    int e = 0;
    if (strnlen(q->model, sizeof(q->model)) >= sizeof(w->model) || strnlen(q->printer_name, sizeof(q->printer_name)) >= sizeof(w->printer_name) ||
        strnlen(md->source, sizeof(md->source)) >= sizeof(w->source)) e = -ENAMETOOLONG;
    if (!e) {
        memcpy(w->model, q->model, strlen(q->model) + 1); memcpy(w->printer_name, q->printer_name, strlen(q->printer_name) + 1);
        memcpy(w->environment, md->environment, sizeof(w->environment)); memcpy(w->driver, md->driver, sizeof(w->driver));
        memcpy(w->data, md->data, sizeof(w->data)); memcpy(w->config, md->config, sizeof(w->config));
        memcpy(w->help, md->help, sizeof(w->help)); memcpy(w->monitor, md->monitor, sizeof(w->monitor));
        memcpy(w->datatype, md->datatype, sizeof(w->datatype)); memcpy(w->source, md->source, sizeof(w->source));
        memcpy(w->stage, st->path, strlen(st->path) + 1);
        e = call(c, PPW_COMMIT, w, sizeof(*w), reply_out);
    }
    memset(w, 0, sizeof(*w)); free(w);
    if (e) return e;
    if (reply_out->status) return reply_out->status;
    if (q->driver_only) {                       /* no printer, no FINISH: the broker has recorded the installation */
        if (reply_out->pending) return -EPROTO;
        result->replaced = reply_out->replaced;
        return 0;
    }
    if (!reply_out->pending) return -EPROTO;
    /* The driver is registered. The printer is the user's own: created here, in the user's profile. */
    unsigned index = 0;
    int created = create(ctx, q, &index);
    if (created > 0) created = -EPROTO;
    struct ppw_finish f = {PPW_VERSION, created, index, 0};
    struct ppw_reply done;
    e = call(c, PPW_FINISH, &f, sizeof(f), &done);
    if (created) return created;
    if (e) return e;      /* the printer exists but the broker could not be told: never reported as a rollback */
    if (done.status) return done.status;
    result->printer_index = index; result->replaced = reply_out->replaced;
    return 0;
}
int ppc_remove(struct ppc *c, const uint8_t manifest[32], const char *name)
{
    if (!c || !c->sys || !manifest || !name || strnlen(name, 64) >= 64 || !*name) return -EINVAL;
    struct ppw_remove r; memset(&r, 0, sizeof(r));
    r.version = PPW_VERSION; memcpy(r.manifest_digest, manifest, 32); memcpy(r.printer_name, name, strlen(name) + 1);
    struct ppw_reply reply;
    int e = call(c, PPW_REMOVE, &r, sizeof(r), &reply);
    return e ? e : reply.status;
}
/* winerror.h values. Sources: Microsoft "System Error Codes" (0-499, 1000-1299, 1700-3999) and Wine 10.0
 * include/winerror.h; the mapping is the lead's decision 4 of continuation 17. */
uint32_t pp_win32_error(int err)
{
    if (err > 0) err = -err;
    switch (err) {
    case 0: return 0;                       /* ERROR_SUCCESS */
    case -EACCES: return 5;                 /* ERROR_ACCESS_DENIED: Guest, no or foreign consent, protected store */
    case -EPERM: return 5;                  /* ERROR_ACCESS_DENIED: driver signing policy Block */
    case -EAGAIN: return 1237;              /* ERROR_RETRY: the warning needs the user's Continue (the UI asks, an API caller retries) */
    case -EBUSY: return 3001;               /* ERROR_PRINTER_DRIVER_IN_USE */
    case -ESTALE: return 13;                /* ERROR_INVALID_DATA: the driver set, consent or installed state no longer matches what the user saw */
    case -EINVAL: return 87;                /* ERROR_INVALID_PARAMETER */
    case -ENOENT: return 2;                 /* ERROR_FILE_NOT_FOUND */
    case -ENAMETOOLONG: return 206;         /* ERROR_FILENAME_EXCED_RANGE */
    case -ENOMEM: return 14;                /* ERROR_OUTOFMEMORY */
    case -ENOSPC: return 112;               /* ERROR_DISK_FULL */
    case -EEXIST: return 1802;              /* ERROR_PRINTER_ALREADY_EXISTS */
    case -ENOSYS: case -EOPNOTSUPP: return 120;   /* ERROR_CALL_NOT_IMPLEMENTED */
    case -ETIMEDOUT: return 1460;           /* ERROR_TIMEOUT */
    case -ECANCELED: return 1223;           /* ERROR_CANCELLED */
    case -ESRCH: return 1722;               /* RPC_S_SERVER_UNAVAILABLE: no broker */
    case -EMSGSIZE: case -E2BIG: return 234; /* ERROR_MORE_DATA */
    case -EIO: return 1117;                 /* ERROR_IO_DEVICE */
    default: return 31;                     /* ERROR_GEN_FAILURE */
    }
}
