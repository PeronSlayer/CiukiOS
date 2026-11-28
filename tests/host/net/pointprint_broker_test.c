/* Installer-broker core: authority, stale views, signature policy, Keep/Replace, the commit sequence, rollback and a
 * cancellation sweep over every poll point. Real protected-store generations on disk, authored kernel callbacks.
 * usage: test <ne-driver-file> <scratch-dir>   SPDX-License-Identifier: MIT */
#include "../../../apps/libprint/pointprint_broker.h"
#include <ciuki/sha256.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

struct mem { struct pp_metadata md; uint8_t *bytes[PP_FILES]; uint32_t size[PP_FILES]; };
static uint64_t clock_ms = 5000;
static uint64_t mem_now(void *v) { (void)v; return clock_ms; }
static int mem_poll(void *v) { (void)v; return 0; }
static int mem_open(void *v, const char *name, uint64_t end, uint32_t *handle, uint32_t *size, uint64_t *generation)
{
    struct mem *m = v; (void)end;
    for (unsigned i = 0; i < m->md.count; i++) if (!strcmp(m->md.files[i].name, name)) {
        *handle = i + 1; *size = m->size[i]; *generation = 1; return 0;
    }
    return -ENOENT;
}
static int mem_read(void *v, uint32_t h, uint32_t off, void *p, unsigned n, uint64_t end)
{
    struct mem *m = v; (void)end; unsigned i = h - 1;
    if (off > m->size[i]) return -EINVAL;
    if (n > m->size[i] - off) n = m->size[i] - off;
    memcpy(p, m->bytes[i] + off, n); return (int)n;
}
static int mem_inspect(void *v, uint32_t h, uint64_t end, uint32_t *size, uint64_t *generation)
{ struct mem *m = v; (void)end; *size = m->size[h - 1]; *generation = 1; return 0; }
static int mem_close(void *v, uint32_t h) { (void)v; (void)h; return 0; }
static uint8_t *ne_bytes; static size_t ne_size;
struct built { struct pp_metadata md; struct pp_manifest mf; struct pp_package *package; struct mem *mem; };
static void build(struct built *b, const char *model, uint32_t revision, const char *marker, int catalog)
{
    memset(b, 0, sizeof(*b));
    struct mem *m = calloc(1, sizeof(*m)); assert(m); b->mem = m;
    struct pp_metadata *md = &m->md;
    md->peer = PP_NT; md->revision = revision; md->count = catalog ? 3 : 2;
    snprintf(md->model, sizeof(md->model), "%s", model); strcpy(md->environment, "Windows 4.0");
    strcpy(md->source, "\\\\server\\print$\\win40\\0"); strcpy(md->datatype, "RAW");
    strcpy(md->driver, "driver.drv"); strcpy(md->config, "driver.drv"); strcpy(md->data, "model.dat");
    strcpy(md->files[0].name, "driver.drv"); strcpy(md->files[1].name, "model.dat");
    m->bytes[0] = ne_bytes; m->size[0] = (uint32_t)ne_size;
    m->bytes[1] = (uint8_t *)strdup(marker); m->size[1] = (uint32_t)strlen(marker);
    if (catalog) { strcpy(md->files[2].name, "model.cat"); m->bytes[2] = (uint8_t *)strdup("catalog"); m->size[2] = 7; }
    for (unsigned i = 0; i < md->count; i++) {
        struct sha256_ctx h; sha256_init(&h); sha256_update(&h, m->bytes[i], m->size[i]);
        b->mf.files[i].bytes = m->size[i]; sha256_final(&h, b->mf.files[i].digest); b->mf.bytes += m->size[i];
    }
    b->mf.count = md->count; b->md = *md;
    assert(!pp_metadata_digest(md, b->mf.metadata)); assert(!pp_manifest_digest(&b->mf, b->mf.digest));
    struct pp_package_ops ops = {m, mem_now, mem_poll, mem_open, mem_read, mem_inspect, mem_close};
    int e = pp_package_open(md, NULL, &b->mf, &ops, &b->package); assert(!e);
}
static void destroy(struct built *b)
{
    pp_package_close(b->package);
    for (unsigned i = 1; i < PP_FILES; i++) free(b->mem->bytes[i]);
    free(b->mem); memset(b, 0, sizeof(*b));
}
static void publish(const char *root, const struct built *b, uint8_t seed)
{
    uint8_t nonce[16] = {seed};
    struct pp_store_ops ops = {NULL, mem_now, mem_poll};
    struct pp_store_result r; int e = pp_store_put(root, nonce, b->package, NULL, &ops, &r); assert(!e);
}
static unsigned generations(const char *root, const char *model)
{
    struct pp_store_ops ops = {NULL, mem_now, mem_poll};
    struct pp_store_entry e[8]; unsigned n = 99;
    struct stat st; if (stat(root, &st)) return 0;
    assert(!pp_store_find(root, model, &ops, e, 8, &n)); return n;
}

/* ---- the authored kernel side ---- */
struct kern {
    unsigned policy; int consent_error, in_use_value, registry_error, printer_error, fence_error;
    int poll_allowed;                    /* -1: always live, else live for that many polls */
    unsigned polls, puts, removes, printers, fences, phases[8];
    char put_path[PP_PATH], removed_path[PP_PATH];
    uint8_t put_digest[32]; struct pp_reg_key printer_key; unsigned make_default, capture; uint64_t ticket;
    int64_t utc;
};
static uint64_t k_now(void *v) { (void)v; return clock_ms; }
static int k_poll(void *v) { struct kern *k = v; k->polls++; return k->poll_allowed >= 0 && (int)k->polls > k->poll_allowed ? -ECANCELED : 0; }
static int64_t k_utc(void *v) { return ((struct kern *)v)->utc; }
static int k_random(void *v, uint8_t n[16]) { (void)v; static uint8_t c; memset(n, 0, 16); n[0] = 0xb0; n[1] = ++c; return 0; }
static int k_consent(void *v, const struct pp_broker_subject *s, uint64_t t, const char *target, const uint8_t m[32])
{ struct kern *k = v; (void)m; assert(s->role != PP_ROLE_GUEST && !strcmp(target, "\\\\SERVER\\LASER")); k->ticket = t; return k->consent_error; }
static int k_policy(void *v, unsigned *p) { *p = ((struct kern *)v)->policy; return 0; }
static int k_in_use(void *v, const uint8_t d[32]) { (void)d; return ((struct kern *)v)->in_use_value; }
static int k_put(void *v, const struct pp_reg_key *key)
{
    struct kern *k = v; k->puts++; if (k->registry_error) return k->registry_error;
    snprintf(k->put_path, sizeof(k->put_path), "%s", key->path); assert(!pp_reg_digest(key, k->put_digest)); return 0;
}
static int k_remove(void *v, const char *path) { struct kern *k = v; k->removes++; snprintf(k->removed_path, sizeof(k->removed_path), "%s", path); return 0; }
static int k_printer(void *v, const struct pp_broker_subject *s, const struct pp_reg_key *key, unsigned def, unsigned cap, unsigned *idx)
{
    struct kern *k = v; (void)s; if (k->printer_error) return k->printer_error;
    k->printers++; k->printer_key = *key; k->make_default = def; k->capture = cap; *idx = 4; return 0;
}
static int k_fence(void *v, enum pp_broker_phase p, const uint8_t m[32]) { struct kern *k = v; (void)m; k->phases[k->fences++] = (unsigned)p; return k->fence_error; }
static const struct pp_broker_ops ops_template = {NULL, k_now, k_poll, k_utc, k_random, k_consent, k_policy, k_in_use, k_put, k_remove, k_printer, k_fence};

static struct pp_broker_request request(const struct built *c, enum pp_existing existing, const uint8_t *existing_digest,
                                        enum pp_answer answer)
{
    struct pp_broker_request r; memset(&r, 0, sizeof(r));
    struct pp_install_request *q = &r.install;
    strcpy(q->target, "\\\\SERVER\\LASER"); q->consent_ticket = 11; memcpy(q->manifest_digest, c->mf.digest, 32);
    strcpy(q->model, c->md.model); q->existing = existing; q->answer = answer;
    if (existing_digest) memcpy(q->existing_digest, existing_digest, 32);
    strcpy(q->printer_name, "Laser on SERVER"); q->make_default = 1; q->capture = 2;
    return r;
}
static void kern_init(struct kern *k) { memset(k, 0, sizeof(*k)); k->poll_allowed = -1; k->utc = 1000000000; }
static int run(const char *root, const struct pp_broker_subject *who, const struct built *c, const struct pp_broker_request *r,
               struct kern *k, struct pp_broker_result *out)
{
    struct pp_broker_ops ops = ops_template; ops.ctx = k;
    return pp_broker_commit(root, who, c->package, r, NULL, 0, &ops, out);
}
static unsigned path_n;
static const char *fresh(char *buf, const char *scratch)
{ snprintf(buf, PP_PATH, "%s/s%u", scratch, ++path_n); assert(!mkdir(buf, 0700)); return buf; }

int main(int argc, char **argv)
{
    assert(argc == 3);
    FILE *f = fopen(argv[1], "rb"); assert(f); fseek(f, 0, SEEK_END); ne_size = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
    ne_bytes = malloc(ne_size); assert(ne_bytes && fread(ne_bytes, 1, ne_size, f) == ne_size); fclose(f);
    const char *scratch = argv[2]; char root[PP_PATH];
    const struct pp_broker_subject user = {1000, 7, PP_ROLE_STANDARD}, admin = {0, 8, PP_ROLE_ADMIN}, guest = {1001, 9, PP_ROLE_GUEST};
    struct kern k; struct pp_broker_result res; struct pp_broker_request rq;
    struct built a, b2, c3, cat;
    build(&a, "HP LaserJet 4", 5, "generation-a", 0);
    build(&b2, "HP LaserJet 4", 7, "generation-b", 0);
    build(&c3, "HP LaserJet 4", 3, "generation-c", 0);
    build(&cat, "HP LaserJet 4", 9, "generation-cat", 1);

    /* 1. Authority and arguments: refused before anything is touched. */
    kern_init(&k); fresh(root, scratch); rq = request(&a, PP_EXISTING_NONE, NULL, PP_ANSWER_NONE);
    assert(run(root, &guest, &a, &rq, &k, &res) == -EACCES && !k.puts && !k.fences && !generations(root, a.md.model));
    struct pp_broker_subject bad = user; bad.role = (enum pp_broker_role)3;
    assert(run(root, &bad, &a, &rq, &k, &res) == -EINVAL);
    struct pp_broker_request x = rq; x.install.consent_ticket = 0; assert(run(root, &user, &a, &x, &k, &res) == -EINVAL);
    x = rq; strcpy(x.install.target, "\\\\SERVER"); assert(run(root, &user, &a, &x, &k, &res) == -EINVAL);
    x = rq; x.install.capture = 4; assert(run(root, &user, &a, &x, &k, &res) == -EINVAL);
    x = rq; x.install.make_default = 2; assert(run(root, &user, &a, &x, &k, &res) == -EINVAL);
    x = rq; x.acknowledged = 2; assert(run(root, &user, &a, &x, &k, &res) == -EINVAL);
    x = rq; x.install.manifest_digest[0] ^= 1; assert(run(root, &user, &a, &x, &k, &res) == -ESTALE);
    x = rq; strcpy(x.install.model, "Other"); assert(run(root, &user, &a, &x, &k, &res) == -ESTALE);
    k.consent_error = -EACCES; assert(run(root, &user, &a, &rq, &k, &res) == -EACCES); k.consent_error = 0;
    k.poll_allowed = 0; assert(run(root, &user, &a, &rq, &k, &res) == -ECANCELED); k.poll_allowed = -1;
    assert(!k.puts && !k.printers && !k.fences && !generations(root, a.md.model));

    /* 2. Policy 0 (the Windows 98 default): unsigned installs; the sequence and the records are exact. */
    k.policy = 0; assert(!run(root, &user, &a, &rq, &k, &res));
    assert(res.signature == PP_UNSIGNED && res.action == PP_ALLOW && res.published && !res.reused && res.install.printer_index == 4);
    assert(k.fences == 3 && k.phases[0] == PP_PHASE_PUBLISHED && k.phases[1] == PP_PHASE_DRIVER_REGISTERED &&
           k.phases[2] == PP_PHASE_PRINTER_CREATED && k.puts == 1 && k.printers == 1 && !k.removes);
    struct pp_reg_key want; uint8_t d[32];
    assert(!pp_reg_driver(&a.md, a.md.model, &want) && !pp_reg_digest(&want, d) && !memcmp(d, k.put_digest, 32));
    assert(!strcmp(k.put_path, want.path));
    assert(!strcmp((const char *)pp_reg_find(&k.printer_key, "Port")->data, "\\\\SERVER\\LASER") &&
           !strcmp((const char *)pp_reg_find(&k.printer_key, "Printer Driver")->data, "HP LaserJet 4") &&
           !strcmp((const char *)pp_reg_find(&k.printer_key, "Name")->data, "Laser on SERVER") &&
           k.make_default == 1 && k.capture == 2 && k.ticket == 11 && generations(root, a.md.model) == 1);
    /* The same generation again: SAME, reused, still registered (self-healing). */
    kern_init(&k); rq = request(&a, PP_EXISTING_SAME, a.mf.digest, PP_ANSWER_NONE);
    assert(!run(root, &admin, &a, &rq, &k, &res) && res.reused && res.published && generations(root, a.md.model) == 1 && k.puts == 1);
    rq = request(&a, PP_EXISTING_SAME, a.mf.digest, PP_ANSWER_KEEP); assert(run(root, &user, &a, &rq, &k, &res) == -EINVAL);
    rq = request(&a, PP_EXISTING_NONE, NULL, PP_ANSWER_NONE); assert(run(root, &user, &a, &rq, &k, &res) == -ESTALE); /* stale view */

    /* 3. Policies 1 and 2 on an unsigned package, and a catalog the verifier cannot judge. */
    kern_init(&k); fresh(root, scratch); rq = request(&a, PP_EXISTING_NONE, NULL, PP_ANSWER_NONE);
    k.policy = 1; assert(run(root, &user, &a, &rq, &k, &res) == -EAGAIN && res.action == PP_WARN && res.signature == PP_UNSIGNED);
    assert(!k.puts && !k.fences && !generations(root, a.md.model));
    rq.acknowledged = 1; assert(!run(root, &user, &a, &rq, &k, &res) && res.action == PP_WARN && k.printers == 1);
    kern_init(&k); fresh(root, scratch); rq = request(&a, PP_EXISTING_NONE, NULL, PP_ANSWER_NONE);
    k.policy = 2; rq.acknowledged = 1;
    assert(run(root, &user, &a, &rq, &k, &res) == -EPERM && res.action == PP_BLOCK && !k.puts && !generations(root, a.md.model));
    k.policy = 3; assert(run(root, &user, &a, &rq, &k, &res) == -EINVAL);
    rq = request(&cat, PP_EXISTING_NONE, NULL, PP_ANSWER_NONE); k.policy = 2;
    assert(run(root, &user, &cat, &rq, &k, &res) == -EPERM && res.signature == PP_UNVERIFIED && !generations(root, a.md.model));
    k.policy = 0; assert(!run(root, &user, &cat, &rq, &k, &res) && res.signature == PP_UNVERIFIED && res.action == PP_ALLOW);

    /* 4. Keep / Replace of a different installed generation (A installed, B or C offered). */
    fresh(root, scratch); publish(root, &a, 1);
    kern_init(&k); rq = request(&b2, PP_EXISTING_DIFFERENT, a.mf.digest, PP_ANSWER_NONE);
    assert(run(root, &user, &b2, &rq, &k, &res) == -EINVAL && !k.puts);
    rq.install.answer = PP_ANSWER_KEEP;
    assert(!run(root, &user, &b2, &rq, &k, &res) && res.reused && generations(root, a.md.model) == 1 && k.printers == 1);
    assert(!pp_reg_driver(&a.md, a.md.model, &want) && !pp_reg_digest(&want, d) && !memcmp(d, k.put_digest, 32)); /* A's record */
    kern_init(&k); k.policy = 2; assert(!run(root, &user, &b2, &rq, &k, &res)); /* a kept driver is not re-judged */
    kern_init(&k); rq.install.answer = PP_ANSWER_REPLACE; k.in_use_value = 1;
    assert(run(root, &user, &b2, &rq, &k, &res) == -EBUSY && !k.puts && generations(root, a.md.model) == 1);
    k.in_use_value = -EIO; assert(run(root, &user, &b2, &rq, &k, &res) == -EIO); k.in_use_value = 0;
    rq.install.answer = PP_ANSWER_REPLACE_DOWNGRADE; assert(run(root, &user, &b2, &rq, &k, &res) == -EINVAL);
    rq.install.answer = PP_ANSWER_REPLACE; assert(!run(root, &user, &b2, &rq, &k, &res));
    assert(res.install.replaced && generations(root, a.md.model) == 2 && !k.removes);
    /* After B is published the installed one is B (revision 7): C (3) is a downgrade. */
    kern_init(&k); rq = request(&c3, PP_EXISTING_DIFFERENT, b2.mf.digest, PP_ANSWER_REPLACE);
    assert(run(root, &user, &c3, &rq, &k, &res) == -ESTALE && !k.puts);
    rq.install.answer = PP_ANSWER_REPLACE_DOWNGRADE; assert(!run(root, &user, &c3, &rq, &k, &res) && generations(root, a.md.model) == 3);
    /* A client that still shows A as installed is stale. */
    rq = request(&c3, PP_EXISTING_DIFFERENT, a.mf.digest, PP_ANSWER_REPLACE_DOWNGRADE);
    kern_init(&k); assert(run(root, &user, &c3, &rq, &k, &res) == -ESTALE);

    /* 5. Failures of the privileged effects. */
    fresh(root, scratch); kern_init(&k); rq = request(&a, PP_EXISTING_NONE, NULL, PP_ANSWER_NONE);
    k.registry_error = -EIO; assert(run(root, &user, &a, &rq, &k, &res) == -EIO && !k.printers && !k.removes && res.published);
    fresh(root, scratch); k.registry_error = 0; k.printer_error = -ENOSPC;
    assert(run(root, &user, &a, &rq, &k, &res) == -ENOSPC && !k.printers && k.removes == 1 && !strcmp(k.removed_path, want.path));
    fresh(root, scratch); publish(root, &a, 2); kern_init(&k); k.printer_error = -ENOSPC;
    rq = request(&b2, PP_EXISTING_DIFFERENT, a.mf.digest, PP_ANSWER_REPLACE);
    assert(run(root, &user, &b2, &rq, &k, &res) == -ENOSPC && !k.removes); /* a replaced driver key stays */
    fresh(root, scratch); publish(root, &a, 3); kern_init(&k); k.fence_error = -EIO; rq = request(&b2, PP_EXISTING_DIFFERENT, a.mf.digest, PP_ANSWER_REPLACE);
    assert(run(root, &user, &b2, &rq, &k, &res) == -EIO && !k.printers && !k.puts);

    /* 6. Cancellation sweep: for every poll position the outcome is success, or no printer and no leftover new driver
     * key; whatever was published stays a complete, valid generation. */
    unsigned successes = 0, refusals = 0;
    for (int allowed = 0; allowed < 400; allowed++) {
        fresh(root, scratch); kern_init(&k); k.poll_allowed = allowed;
        rq = request(&a, PP_EXISTING_NONE, NULL, PP_ANSWER_NONE);
        int e = run(root, &user, &a, &rq, &k, &res);
        if (!e) { successes++; assert(k.printers == 1 && !k.removes); break; }
        refusals++; assert(e == -ECANCELED && !k.printers && k.puts <= k.removes + 1 && (k.puts == 0 || k.removes == 1 || k.fences < 2));
        assert(generations(root, a.md.model) <= 1);
    }
    assert(successes == 1 && refusals > 3);

    /* Continuation 17: the deferred printer (the user's own process creates it): the driver is registered, the printer
     * callback is never called, and the finish journals the printer or removes the key this call wrote. */
    kern_init(&k); fresh(root, scratch); rq = request(&a, PP_EXISTING_NONE, NULL, PP_ANSWER_NONE); rq.defer_printer = 1;
    {
        struct pp_broker_ops ops = ops_template; ops.ctx = &k; ops.printer_create = NULL;
        int dr = pp_broker_commit(root, &user, a.package, &rq, NULL, 0, &ops, &res);
        assert(!dr && res.pending && res.pending_driver_new &&
               k.puts == 1 && k.printers == 0 && k.fences == 2 && !memcmp(res.pending_manifest, a.mf.digest, 32) &&
               !strcmp(res.pending_driver_path, k.put_path) && res.published);
        assert(!pp_broker_finish(&ops, &res, 0) && !res.pending && k.fences == 3 && k.phases[2] == PP_PHASE_PRINTER_CREATED && !k.removes);
        assert(pp_broker_finish(&ops, &res, 0) == -EINVAL);                                        /* nothing pending */
        kern_init(&k); fresh(root, scratch); ops.ctx = &k;
        assert(!pp_broker_commit(root, &user, a.package, &rq, NULL, 0, &ops, &res) && res.pending);
        assert(pp_broker_finish(&ops, &res, -ENOSPC) == -ENOSPC && !res.pending && k.removes == 1 && !strcmp(k.removed_path, k.put_path) &&
               k.fences == 2 && generations(root, a.md.model) == 1);                                /* key removed, generation kept */
        /* an existing driver: the finished-with-error rollback leaves the key (it describes a published generation) */
        kern_init(&k); fresh(root, scratch); ops.ctx = &k;
        assert(!run(root, &user, &a, &(struct pp_broker_request){.install = request(&a, PP_EXISTING_NONE, NULL, PP_ANSWER_NONE).install}, &k, &res));
        rq = request(&a, PP_EXISTING_SAME, a.mf.digest, PP_ANSWER_NONE); rq.defer_printer = 1; k.removes = 0;
        assert(!pp_broker_commit(root, &user, a.package, &rq, NULL, 0, &ops, &res) && res.pending && !res.pending_driver_new);
        assert(pp_broker_finish(&ops, &res, -EIO) == -EIO && k.removes == 0);
        /* KEEP: the printer will use the installed generation, whose digest is the pending one */
        kern_init(&k); fresh(root, scratch); ops.ctx = &k;
        assert(!run(root, &user, &b2, &(struct pp_broker_request){.install = request(&b2, PP_EXISTING_NONE, NULL, PP_ANSWER_NONE).install}, &k, &res));
        rq = request(&a, PP_EXISTING_DIFFERENT, b2.mf.digest, PP_ANSWER_KEEP); rq.defer_printer = 1;
        assert(!pp_broker_commit(root, &user, a.package, &rq, NULL, 0, &ops, &res) && res.pending && !memcmp(res.pending_manifest, b2.mf.digest, 32));
        assert(!pp_broker_finish(&ops, &res, 0));
        struct pp_broker_ops no_printer = ops; rq.defer_printer = 0;
        assert(pp_broker_commit(root, &user, a.package, &rq, NULL, 0, &no_printer, &res) == -EINVAL);   /* no callback and no deferral */
        /* a positive finish error is a protocol error, never success */
        kern_init(&k); fresh(root, scratch); ops.ctx = &k; rq = request(&a, PP_EXISTING_NONE, NULL, PP_ANSWER_NONE); rq.defer_printer = 1;
        assert(!pp_broker_commit(root, &user, a.package, &rq, NULL, 0, &ops, &res) && pp_broker_finish(&ops, &res, 5) == -EPROTO);
        rq.defer_printer = 2; assert(pp_broker_commit(root, &user, a.package, &rq, NULL, 0, &ops, &res) == -EINVAL);
    }
    puts("PASS P6 deferred printer");
    destroy(&a); destroy(&b2); destroy(&c3); destroy(&cat); free(ne_bytes);
    puts("PASS P6 broker core");
    return 0;
}
