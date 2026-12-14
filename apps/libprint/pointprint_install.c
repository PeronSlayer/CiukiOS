/* Point and Print installation sequencing. See pointprint_install.h. SPDX-License-Identifier: MIT */
#include "pointprint_install.h"
#include "port.h"
#include <ciuki/sha256.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

struct pp_install {
    struct pp_install_ops ops;
    char root[PP_PATH];
    struct pp_metadata metadata;
    struct pp_manifest manifest;
    uint8_t binding[32];
    unsigned bound;
    struct pp_install_request request;
    struct pp_install_view view;
    uint64_t last;
    int working;
};
static int normalized(int e) { return e > 0 ? -EPROTO : e; }
static int session(struct pp_install *c)
{
    int e = normalized(c->ops.poll(c->ops.ctx));
    uint64_t now = c->ops.now(c->ops.ctx);
    if (!e && now < c->last) e = -ETIMEDOUT;
    c->last = now;
    return e;
}
int pp_install_target_local(const char *s) { return s && !strcmp(s, PP_LOCAL_TARGET); }
int pp_install_target_valid(const char *s)
{
    if (pp_install_target_local(s)) return 0;
    if (!s || strnlen(s, PP_PATH) == PP_PATH || s[0] != '\\' || s[1] != '\\') return -EINVAL;
    const char *queue = strchr(s + 2, '\\');
    if (!queue || queue == s + 2 || !queue[1] || strchr(queue + 1, '\\') || queue - (s + 2) > 127 || strlen(queue + 1) > 127) return -EINVAL;
    for (const char *p = s + 2; *p; p++) {
        unsigned c = (unsigned char)*p;
        if (p == queue) continue;
        if (c < 33 || c >= 127 || strchr("/:*?\"<>|%~", (int)c)) return -EINVAL;
    }
    /* "." and ".." are not servers (pp_connect_open refuses them too): the local-device prefix is only PP_LOCAL_TARGET, never a way around its administrator rule. */
    size_t host = (size_t)(queue - (s + 2));
    if ((host == 1 && s[2] == '.') || (host == 2 && s[2] == '.' && s[3] == '.')) return -EINVAL;
    return 0;
}
int pp_install_open(const char *root, const struct pp_metadata *m, const struct pp_manifest *mf,
                    const uint8_t binding[32], const char *target, uint64_t ticket,
                    const struct pp_install_ops *ops, struct pp_install **out)
{
    if (!out) return -EINVAL;
    *out = NULL;
    if (!root || !m || !mf || !ops || !ops->now || !ops->poll || !ops->in_use || !ops->commit || !ticket) return -EINVAL;
    int e = pp_install_target_valid(target); if (e) return e;
    if (strnlen(root, PP_PATH) == PP_PATH) return -ENAMETOOLONG;
    e = pp_metadata_valid(m); if (e) return e;
    if (binding) e = pp_manifest_check(m, binding, mf);
    else {
        /* A package whose source binding the caller no longer holds (pp_package_records does not return it): the
         * manifest digest still covers the bound metadata digest, so check the manifest's own consistency. */
        uint8_t digest[32];
        e = mf->count != m->count ? -EINVAL : pp_manifest_digest(mf, digest);
        if (!e && memcmp(digest, mf->digest, 32)) e = -ESTALE;
        for (unsigned i = 0; !e && i < mf->count; i++) if (mf->files[i].bytes > PP_FILE_BYTES) e = -EFBIG;
    }
    if (e) return e;
    struct pp_install *c = calloc(1, sizeof(*c)); if (!c) return -ENOMEM;
    c->ops = *ops; strcpy(c->root, root); c->metadata = *m; c->manifest = *mf;
    if (binding) { memcpy(c->binding, binding, 32); c->bound = 1; }
    struct pp_install_request *r = &c->request;
    strcpy(r->target, target); r->consent_ticket = ticket; memcpy(r->manifest_digest, mf->digest, 32);
    if (c->bound) { memcpy(r->binding, binding, 32); r->bound = 1; }
    strcpy(r->model, m->model);
    c->view.state = PP_INSTALL_OPEN; c->view.candidate_revision = m->revision;
    c->last = c->ops.now(c->ops.ctx);
    *out = c; return 0;
}
void pp_install_close(struct pp_install *c) { free(c); }
int pp_install_view(const struct pp_install *c, struct pp_install_view *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    if (!c) return -EINVAL;
    if (c->working) return -EBUSY;
    *out = c->view; return 0;
}
static int store_poll(void *v) { struct pp_install *c = v; return session(c); }
static uint64_t store_now(void *v) { struct pp_install *c = v; return c->ops.now(c->ops.ctx); }
int pp_install_select(const struct pp_store_entry *found, unsigned count, const uint8_t candidate[32],
                      enum pp_existing *existing, uint8_t digest[32], uint32_t *revision)
{
    if (!existing || !digest || !revision || (count && !found) || !candidate) return -EINVAL;
    *existing = PP_EXISTING_NONE; memset(digest, 0, 32); *revision = 0;
    unsigned newest = 0, have = 0, same = 0;
    for (unsigned i = 0; i < count; i++) {
        if (!memcmp(found[i].digest, candidate, 32)) { same = 1; newest = i; have = 1; break; }
        if (!have || found[i].revision > found[newest].revision) { newest = i; have = 1; }
    }
    if (!have) return 0;
    memcpy(digest, found[newest].digest, 32); *revision = found[newest].revision;
    *existing = same ? PP_EXISTING_SAME : PP_EXISTING_DIFFERENT;
    return 0;
}
int pp_install_detect(struct pp_install *c)
{
    if (!c) return -EINVAL;
    if (c->view.state != PP_INSTALL_OPEN) return -EINVAL;
    int e = session(c); if (e) goto fail;
    struct pp_store_entry found[8]; unsigned count = 0;
    const struct pp_store_ops store = {c, store_now, store_poll};
    /* A store that was never created holds no generation (a first installation). Any other failure, including a
     * missing record inside an existing store, is repair-needed and fails closed. */
    struct stat root_stat;
    if (stat(c->root, &root_stat) && errno == ENOENT) e = 0;
    else e = pp_store_find(c->root, c->metadata.model, &store, found, 8, &count);
    if (e) goto fail;
    c->view.generations = count;
    /* A generation of this exact manifest, anywhere in the list, is the same driver; a list longer than the buffer
     * cannot be judged and fails closed. */
    if (count > 8) { e = -E2BIG; goto fail; }
    e = pp_install_select(found, count, c->manifest.digest, &c->view.existing, c->view.existing_digest, &c->view.existing_revision);
    if (e) goto fail;
    if (c->view.existing != PP_EXISTING_NONE) {
        int used = c->ops.in_use(c->ops.ctx, c->view.existing_digest);
        if (used < 0) { e = used; goto fail; }
        c->view.existing_in_use = (unsigned)used;
    }
    c->request.existing = c->view.existing;
    memcpy(c->request.existing_digest, c->view.existing_digest, 32);
    e = session(c); if (e) goto fail;
    c->view.state = PP_INSTALL_DETECTED; return 0;
fail:
    c->view.state = e == -ECANCELED ? PP_INSTALL_CANCELLED : PP_INSTALL_FAILED; return e;
}
int pp_install_answer(struct pp_install *c, enum pp_answer answer)
{
    if (!c) return -EINVAL;
    if (c->view.state != PP_INSTALL_DETECTED || c->view.existing != PP_EXISTING_DIFFERENT) return -EINVAL;
    if (answer != PP_ANSWER_KEEP && answer != PP_ANSWER_REPLACE && answer != PP_ANSWER_REPLACE_DOWNGRADE) return -EINVAL;
    int e = session(c);
    if (e) { c->view.state = e == -ECANCELED ? PP_INSTALL_CANCELLED : PP_INSTALL_FAILED; return e; }
    if (answer != PP_ANSWER_KEEP) {
        /* Re-ask the use count: it can change between detection and the answer. */
        int used = c->ops.in_use(c->ops.ctx, c->view.existing_digest);
        if (used < 0) return used;
        c->view.existing_in_use = (unsigned)used;
        if (used > 0) return -EBUSY;
        int downgrade = c->view.candidate_revision < c->view.existing_revision;
        if (downgrade && answer != PP_ANSWER_REPLACE_DOWNGRADE) return -ESTALE;
        if (!downgrade && answer == PP_ANSWER_REPLACE_DOWNGRADE) return -EINVAL;
    }
    c->request.answer = answer; c->view.state = PP_INSTALL_READY; return 0;
}
int pp_install_ready(struct pp_install *c)
{
    if (!c) return -EINVAL;
    if (c->view.state != PP_INSTALL_DETECTED || c->view.existing == PP_EXISTING_DIFFERENT) return -EINVAL;
    c->view.state = PP_INSTALL_READY; return 0;
}
static int printer_name_valid(const char *s)
{
    size_t n = s ? strnlen(s, 64) : 0;
    if (!n || n >= 64) return -EINVAL;
    for (size_t i = 0; i < n; i++) {
        unsigned c = (unsigned char)s[i];
        if (c < 32 || c >= 127 || c == '\\' || c == ',' || c == '!' || c == '"') return -EINVAL;
    }
    if (s[0] == ' ' || s[n - 1] == ' ') return -EINVAL;
    return 0;
}
int pp_install_set_driver_only(struct pp_install *c)
{
    if (!c || !pp_install_target_local(c->request.target) || (c->view.state != PP_INSTALL_OPEN && c->view.state != PP_INSTALL_DETECTED && c->view.state != PP_INSTALL_READY)) return -EINVAL;
    c->request.driver_only = 1; return 0;
}
int pp_install_set_port(struct pp_install *c, const char *port)
{
    if (!c || !port || !pp_install_target_local(c->request.target) || c->request.driver_only ||
        (c->view.state != PP_INSTALL_OPEN && c->view.state != PP_INSTALL_DETECTED && c->view.state != PP_INSTALL_READY)) return -EINVAL;
    size_t n = strnlen(port, PP_PATH);
    if (!n || n >= PP_PATH || cp_port_is_network(port) || !cp_port_syntax(port, n)) return -EINVAL;   /* a local port, never a server's */
    memcpy(c->request.port, port, n + 1); return 0;
}
int pp_install_commit(struct pp_install *c, const char *name, unsigned make_default, unsigned capture,
                      struct pp_install_result *out)
{
    if (out) memset(out, 0, sizeof(*out));
    if (!c || !out) return -EINVAL;
    if (c->view.state != PP_INSTALL_READY) return -EINVAL;
    if (c->request.driver_only) { name = ""; make_default = 0; capture = 0; }
    /* A local printer needs the port its user chose; a driver-only installation has no printer. */
    int e = c->request.driver_only ? 0 : printer_name_valid(name);
    if (!e && pp_install_target_local(c->request.target) && !c->request.driver_only && !c->request.port[0]) e = -EINVAL;
    if (!e && (make_default > 1 || capture > 3)) e = -EINVAL;
    if (e) return e; /* bad input leaves READY: the user corrects the form */
    e = session(c);
    if (!e && c->request.existing == PP_EXISTING_DIFFERENT && c->request.answer == PP_ANSWER_NONE) e = -EINVAL;
    if (e) { c->view.state = e == -ECANCELED ? PP_INSTALL_CANCELLED : PP_INSTALL_FAILED; return e; }
    strcpy(c->request.printer_name, name); c->request.make_default = make_default; c->request.capture = capture;
    struct pp_install_result result; memset(&result, 0, sizeof(result));
    c->working = 1;
    e = c->ops.commit(c->ops.ctx, &c->request, &result);
    c->working = 0;
    /* -EAGAIN: the broker refused nothing but asks for the user's Continue on the signature warning. Nothing was
     * applied, so the installation stays READY and the same commit is asked again once the user answered. */
    if (e == -EAGAIN) { memset(out, 0, sizeof(*out)); return e; }
    if (e < 0) { c->view.state = e == -ECANCELED ? PP_INSTALL_CANCELLED : PP_INSTALL_FAILED; memset(out, 0, sizeof(*out)); return e; }
    /* A positive callback value is a protocol error, never a half success. */
    if (e > 0) { c->view.state = PP_INSTALL_FAILED; return -EPROTO; }
    c->view.state = PP_INSTALL_COMMITTED; c->view.printer_index = result.printer_index; *out = result;
    return 0;
}
int pp_install_test_page(struct pp_install *c)
{
    if (!c) return -EINVAL;
    if (c->view.state != PP_INSTALL_COMMITTED || !c->ops.test_page) return -EINVAL;
    int e = normalized(c->ops.test_page(c->ops.ctx, c->view.printer_index));
    return e; /* the printer stays installed whatever this returns */
}
int pp_install_cancel(struct pp_install *c)
{
    if (!c) return -EINVAL;
    if (c->view.state == PP_INSTALL_COMMITTED) return -EALREADY;
    if (c->view.state != PP_INSTALL_CANCELLED) c->view.state = PP_INSTALL_CANCELLED;
    return 0;
}

/* ---- one attempt per printer across windows ---- */
static void hex16(char out[17], const uint8_t digest[8])
{
    static const char hex[] = "0123456789abcdef";
    for (unsigned i = 0; i < 8; i++) { out[2 * i] = hex[digest[i] >> 4]; out[2 * i + 1] = hex[digest[i] & 15]; }
    out[16] = 0;
}
int pp_install_lock(const char *lock_root, const char *target, char token[PP_PATH])
{
    if (token) token[0] = 0;
    if (!lock_root || !token || pp_install_target_valid(target)) return -EINVAL;
    size_t n = strnlen(lock_root, PP_PATH);
    if (n < 2 || n > PP_PATH - 64 || lock_root[0] != '/') return -EINVAL;
    char lower[PP_PATH]; size_t k = strlen(target);
    for (size_t i = 0; i <= k; i++) { char ch = target[i]; lower[i] = ch >= 'A' && ch <= 'Z' ? (char)(ch + 32) : ch; }
    struct sha256_ctx h; sha256_init(&h);
    static const char domain[] = "CiukiOS Point and Print attempt lock 1"; /* l10n-ignore: digest domain tag */
    sha256_update(&h, domain, sizeof(domain) - 1); sha256_update(&h, lower, k);
    uint8_t digest[32]; sha256_final(&h, digest);
    char hex[17]; hex16(hex, digest);
    char dir[PP_PATH], owner[PP_PATH + 8];
    snprintf(dir, sizeof(dir), "%s/pp-%s.lock", lock_root, hex);
    snprintf(owner, sizeof(owner), "%s/owner", dir);
    for (unsigned attempt = 0; attempt < 2; attempt++) {
        if (!mkdir(dir, 0700)) {
            int fd = open(owner, O_WRONLY | O_CREAT | O_TRUNC, 0600);
            uint32_t pid = (uint32_t)getpid();
            int bad = fd < 0 || write(fd, &pid, sizeof(pid)) != (ssize_t)sizeof(pid) || fsync(fd);
            if (fd >= 0 && close(fd)) bad = 1;
            if (bad) { unlink(owner); rmdir(dir); return -EIO; }
            strcpy(token, dir); return 0;
        }
        if (errno != EEXIST) return -errno;
        /* A live owner keeps the attempt; a dead (or unreadable-because-half-made-by-a-dead) one is stolen once. */
        uint32_t pid = 0; int fd = open(owner, O_RDONLY);
        if (fd >= 0) { if (read(fd, &pid, sizeof(pid)) != (ssize_t)sizeof(pid)) pid = 0; close(fd); }
        if (pid && (!kill((pid_t)pid, 0) || errno != ESRCH)) return -EBUSY;
        if (!pid) {
            /* No readable owner record: a creator may be between mkdir and write. Only a lock directory that is
             * old (a creator that died there) is stolen. */
            struct stat st;
            if (stat(dir, &st) || st.st_mtime > time(NULL) - 60) return -EBUSY;
        }
        unlink(owner);
        if (rmdir(dir)) return -EBUSY;
    }
    return -EBUSY;
}
void pp_install_unlock(const char *token)
{
    if (!token || !token[0]) return;
    int saved = errno;
    char owner[PP_PATH + 8];
    if (snprintf(owner, sizeof(owner), "%s/owner", token) < (int)sizeof(owner)) unlink(owner);
    rmdir(token);
    errno = saved;
}
