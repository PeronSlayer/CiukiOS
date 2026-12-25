/* Point and Print installer-broker core. See pointprint_broker.h. SPDX-License-Identifier: MIT */
#include "pointprint_broker.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

struct run {
    const struct pp_broker_ops *ops;
    uint64_t last;
};
static int live(struct run *r)
{
    int e = r->ops->poll(r->ops->ctx);
    if (e > 0) e = -EPROTO;
    uint64_t now = r->ops->now(r->ops->ctx);
    if (!e && now < r->last) e = -ETIMEDOUT;
    r->last = now;
    return e;
}
static int store_poll(void *v) { return live(v); }
static uint64_t store_now(void *v) { struct run *r = v; return r->ops->now(r->ops->ctx); }
static int fence(struct run *r, enum pp_broker_phase phase, const uint8_t manifest[32])
{
    int e = r->ops->fence ? r->ops->fence(r->ops->ctx, phase, manifest) : 0;
    return e > 0 ? -EPROTO : e;
}
/* The large records live on the heap (the target's frame limit is 4 KiB). */
struct work {
    struct pp_metadata md, drv_md;
    struct pp_manifest mf, ignore;
    struct pp_store_entry found[8];
    struct pp_trust_package tp;
    struct pp_reg_key driver, printer;
    struct pp_reg_printer p;
};
static int commit(const char *store_root, const struct pp_broker_subject *who, const struct pp_package *candidate,
                  const struct pp_broker_request *request, const struct pp_trust_root *roots, size_t root_count,
                  const struct pp_broker_ops *ops, struct pp_broker_result *out, struct work *w);
int pp_broker_commit(const char *store_root, const struct pp_broker_subject *who, const struct pp_package *candidate,
                     const struct pp_broker_request *request, const struct pp_trust_root *roots, size_t root_count,
                     const struct pp_broker_ops *ops, struct pp_broker_result *out)
{
    if (out) memset(out, 0, sizeof(*out));
    struct work *w = calloc(1, sizeof(*w)); if (!w) return -ENOMEM;
    int e = commit(store_root, who, candidate, request, roots, root_count, ops, out, w);
    free(w); return e;
}
static int commit(const char *store_root, const struct pp_broker_subject *who, const struct pp_package *candidate,
                  const struct pp_broker_request *request, const struct pp_trust_root *roots, size_t root_count,
                  const struct pp_broker_ops *ops, struct pp_broker_result *out, struct work *w)
{
    if (out) memset(out, 0, sizeof(*out));
    if (!store_root || !who || !candidate || !request || !ops || !out || !ops->now || !ops->poll || !ops->utc ||
        !ops->random || !ops->consent || !ops->signing_policy || !ops->in_use || !ops->registry_put ||
        !ops->registry_remove || !ops->fence || (!ops->printer_create && !request->defer_printer && !request->install.driver_only) ||
        request->defer_printer > 1) return -EINVAL;
    if (!roots != !root_count) return -EINVAL;
    if (strnlen(store_root, PP_PATH) == PP_PATH) return -ENAMETOOLONG;
    const struct pp_install_request *q = &request->install;
    struct run run = {ops, ops->now(ops->ctx)};
    /* 1. Authority comes only from the kernel-authenticated subject. */
    if (who->role > PP_ROLE_ADMIN) return -EINVAL;
    if (who->role == PP_ROLE_GUEST) return -EACCES;
    int e = pp_install_target_valid(q->target); if (e) return e;
    /* Continuation 21: installing a driver from the computer's own media (no server) or a printer on a local port is an administrator's act (Windows XP: only
     * Point and Print from a server lets a Standard user install a driver); a driver-only request must say so on the local target and creates no printer. */
    if (q->driver_only > 1 || (q->driver_only && !pp_install_target_local(q->target)) || (q->driver_only && request->defer_printer)) return -EINVAL;
    if (pp_install_target_local(q->target) && who->role != PP_ROLE_ADMIN) return -EACCES;
    if (!q->consent_ticket || !memchr(q->printer_name, 0, sizeof(q->printer_name)) ||
        !memchr(q->model, 0, sizeof(q->model))) return -EINVAL;
    if (q->make_default > 1 || q->capture > 3) return -EINVAL;
    if (request->acknowledged > 1) return -EINVAL;
    if ((e = live(&run))) return e;
    /* 2. The snapshot is the authority on what is installed, the request only says what the user saw. */
    struct pp_metadata *md_p = &w->md; struct pp_manifest *mf_p = &w->mf;
    if ((e = pp_package_records(candidate, md_p, mf_p))) return e;
    if ((e = pp_metadata_valid(md_p))) return e;
    if (memcmp(q->manifest_digest, mf_p->digest, 32) || strcmp(q->model, md_p->model)) return -ESTALE;
    /* 3. Consent bound to this subject, queue and generation. */
    if ((e = ops->consent(ops->ctx, who, q->consent_ticket, q->target, mf_p->digest))) return e > 0 ? -EPROTO : e;
    /* 4. Re-detect the installed generation here; a client view that no longer matches is stale. */
    struct pp_store_entry *found = w->found; unsigned count = 0;
    const struct pp_store_ops sops = {&run, store_now, store_poll};
    struct stat st;
    if (stat(store_root, &st)) { if (errno != ENOENT) return -errno; }
    else if ((e = pp_store_find(store_root, md_p->model, &sops, found, 8, &count))) return e;
    if (count > 8) return -E2BIG;
    enum pp_existing existing; uint8_t existing_digest[32]; uint32_t existing_revision;
    if ((e = pp_install_select(found, count, mf_p->digest, &existing, existing_digest, &existing_revision))) return e;
    if (existing != q->existing || memcmp(existing_digest, existing == PP_EXISTING_NONE ? (const uint8_t[32]){0} : q->existing_digest, 32))
        return -ESTALE;
    int keep = 0;
    if (existing == PP_EXISTING_DIFFERENT) {
        if (q->answer == PP_ANSWER_KEEP) keep = 1;
        else if (q->answer == PP_ANSWER_REPLACE || q->answer == PP_ANSWER_REPLACE_DOWNGRADE) {
            int used = ops->in_use(ops->ctx, existing_digest);
            if (used < 0) return used;
            if (used > 0) return -EBUSY;
            int downgrade = md_p->revision < existing_revision;
            if (downgrade && q->answer != PP_ANSWER_REPLACE_DOWNGRADE) return -ESTALE;
            if (!downgrade && q->answer == PP_ANSWER_REPLACE_DOWNGRADE) return -EINVAL;
        } else return -EINVAL;
    } else if (q->answer != PP_ANSWER_NONE) return -EINVAL;
    /* 5. Signature policy on what would be published. A kept generation was judged when it was installed. */
    out->action = PP_ALLOW;
    if (!keep) {
        unsigned policy = 0;
        if ((e = ops->signing_policy(ops->ctx, &policy))) return e > 0 ? -EPROTO : e;
        if (policy > 2) return -EINVAL;
        struct pp_trust_package *tpp = &w->tp; size_t n = root_count;
        const struct pp_trust_root *r = roots;
        if (!r) r = pp_trust_default_roots(&n);
        if ((e = pp_trust_package_check(candidate, r, n, ops->utc(ops->ctx), tpp))) return e;
        out->signature = tpp->signature; out->reason = tpp->reason; out->policy = policy;
        if ((e = pp_signature_action(policy, tpp->signature, &out->action))) return e;
        if (out->action == PP_BLOCK) return -EPERM;
        if (out->action == PP_WARN && !request->acknowledged) return -EAGAIN;
    }
    /* 6. The commit fence: nothing above changed any state. */
    if ((e = live(&run))) return e;
    const struct pp_package *source = candidate; struct pp_package *kept = NULL;
    struct pp_metadata *drv_p = &w->drv_md; *drv_p = *md_p;
    if (keep) {
        const struct pp_store_ops gops = {&run, store_now, store_poll};
        if ((e = pp_store_get(store_root, existing_digest, &gops, &kept))) return e;
        if ((e = pp_package_records(kept, drv_p, &w->ignore))) { pp_package_close(kept); return e; }
        source = kept;
        out->reused = 1; out->published = 1;
    } else {
        uint8_t nonce[16];
        if ((e = ops->random(ops->ctx, nonce))) return e > 0 ? -EPROTO : e;
        struct pp_store_result put; memset(&put, 0, sizeof(put));
        e = pp_store_put(store_root, nonce, source, q->bound ? q->binding : NULL, &sops, &put);
        if (put.state != PP_STORE_ABSENT) { out->published = 1; out->reused = put.reused; }
        if (e) {
            /* Visible-but-unflushed is the store's "never described as rolled back": report it and stop. */
            return e;
        }
    }
    (void)source;
    if ((e = fence(&run, PP_PHASE_PUBLISHED, mf_p->digest))) goto done;
    struct pp_reg_key *driver = &w->driver, *printer = &w->printer;
    if ((e = pp_reg_driver(drv_p, drv_p->model, driver))) goto freed;
    struct pp_reg_printer *pp = &w->p;
    snprintf(pp->name, sizeof(pp->name), "%s", q->printer_name);
    snprintf(pp->port, sizeof(pp->port), "%s", q->port[0] ? q->port : q->target);
    snprintf(pp->driver, sizeof(pp->driver), "%s", drv_p->model);
    snprintf(pp->datatype, sizeof(pp->datatype), "%s", drv_p->datatype);
    if (!q->driver_only && (e = pp_reg_printer(pp, printer))) goto freed;
    if ((e = ops->registry_put(ops->ctx, driver))) { e = e > 0 ? -EPROTO : e; goto freed; }
    int driver_new = !keep && existing == PP_EXISTING_NONE;
    if ((e = fence(&run, PP_PHASE_DRIVER_REGISTERED, mf_p->digest)) || (e = live(&run))) goto rollback;
    unsigned index = 0;
    if (q->driver_only) {
        /* No printer, nothing to finish: the driver is installed. A journal write failure is the recovery's (phase >= PRINTER_CREATED is complete). */
        out->install.replaced = !keep && existing == PP_EXISTING_DIFFERENT;
        (void)fence(&run, PP_PHASE_DRIVER_INSTALLED, mf_p->digest);
        e = 0; goto freed;
    }
    if (request->defer_printer) {
        out->pending = 1; out->pending_driver_new = (unsigned)driver_new;
        snprintf(out->pending_driver_path, sizeof(out->pending_driver_path), "%s", driver->path);
        memcpy(out->pending_manifest, keep ? existing_digest : mf_p->digest, 32);   /* the generation the printer will use */
        out->install.replaced = !keep && existing == PP_EXISTING_DIFFERENT;
        e = 0; goto freed;
    }
    e = ops->printer_create(ops->ctx, who, printer, q->make_default, q->capture, &index);
    if (e > 0) e = -EPROTO;
    if (e) goto rollback;
    out->install.printer_index = index; out->install.replaced = !keep && existing == PP_EXISTING_DIFFERENT;
    /* The printer exists now: a journal write failure is reported by the caller's recovery, never as a rollback. */
    (void)fence(&run, PP_PHASE_PRINTER_CREATED, mf_p->digest);
    e = 0; goto freed;
rollback:
    if (driver_new) (void)ops->registry_remove(ops->ctx, driver->path);
freed:
done:
    pp_package_close(kept);
    if (e) memset(&out->install, 0, sizeof(out->install));
    return e;
}
int pp_broker_finish(const struct pp_broker_ops *ops, struct pp_broker_result *r, int printer_error)
{
    if (!ops || !r || !ops->registry_remove || !ops->fence || !r->pending) return -EINVAL;
    unsigned fresh = r->pending_driver_new;
    uint8_t manifest[32]; memcpy(manifest, r->pending_manifest, 32);
    char path[PP_PATH]; memcpy(path, r->pending_driver_path, sizeof(path));
    r->pending = 0; r->pending_driver_new = 0;
    memset(r->pending_driver_path, 0, sizeof(r->pending_driver_path)); memset(r->pending_manifest, 0, 32);
    if (printer_error > 0) printer_error = -EPROTO;
    if (printer_error) {
        if (fresh) (void)ops->registry_remove(ops->ctx, path);
        memset(&r->install, 0, sizeof(r->install));
        return printer_error;
    }
    (void)ops->fence(ops->ctx, PP_PHASE_PRINTER_CREATED, manifest);
    return 0;
}
