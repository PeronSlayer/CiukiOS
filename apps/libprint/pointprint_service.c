/* Point and Print installer service. See pointprint_service.h. SPDX-License-Identifier: MIT */
#include "pointprint_service.h"
#include "pointprint_stage.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define REFS_MAX_BYTES (256u * 1024u)
static const char hexd[] = "0123456789abcdef";
static void hex32(const uint8_t d[32], char out[65])
{ for (unsigned i = 0; i < 32; i++) { out[2 * i] = hexd[d[i] >> 4]; out[2 * i + 1] = hexd[d[i] & 15]; } out[64] = 0; }
static int terminated(const char *s, size_t n) { return memchr(s, 0, n) != NULL; }
static int path_join(char out[PP_PATH + 16], const char *a, const char *leaf)
{
    int n = snprintf(out, PP_PATH + 16, "%s/%s", a, leaf);
    return n < 0 || n >= (int)(PP_PATH + 16) ? -ENAMETOOLONG : 0;
}
int pps_init(struct pps *p, const char *store_root, const char *state_root, const struct pps_env *env)
{
    if (!p || !store_root || !state_root || !env || !env->now || !env->utc || !env->random || !env->poll || !env->peer ||
        !env->consent || !env->signing_policy || !env->registry_put || !env->registry_remove) return -EINVAL;
    if (store_root[0] != '/' || state_root[0] != '/' || strnlen(store_root, PP_PATH) >= PP_PATH - 40 ||
        strnlen(state_root, PP_PATH) >= PP_PATH - 40) return -EINVAL;
    memset(p, 0, sizeof(*p));
    snprintf(p->store_root, sizeof(p->store_root), "%s", store_root);
    snprintf(p->state_root, sizeof(p->state_root), "%s", state_root);
    p->env = *env;
    return 0;
}
/* ---- journal and references: small text files, rewritten whole, fsync'd, renamed ---- */
static int append_durable(const char *dir, const char *name, const char *line)
{
    char path[PP_PATH + 16];
    int e = path_join(path, dir, name); if (e) return e;
    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (fd < 0) return -errno;
    size_t n = strlen(line);
    ssize_t w = write(fd, line, n);
    e = w == (ssize_t)n ? 0 : (w < 0 ? -errno : -EIO);
    if (!e && fsync(fd)) e = -errno;
    if (close(fd) && !e) e = -errno;
    return e;
}
static int slurp(const char *dir, const char *name, char **out, size_t *n)
{
    char path[PP_PATH + 16];
    int e = path_join(path, dir, name); if (e) return e;
    *out = NULL; *n = 0;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return errno == ENOENT ? 0 : -errno;
    struct stat st;
    if (fstat(fd, &st) || st.st_size < 0 || (uint64_t)st.st_size > REFS_MAX_BYTES) { close(fd); return -EFBIG; }
    char *buf = malloc((size_t)st.st_size + 1); if (!buf) { close(fd); return -ENOMEM; }
    size_t at = 0;
    while (at < (size_t)st.st_size) {
        ssize_t r = read(fd, buf + at, (size_t)st.st_size - at);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) { free(buf); close(fd); return r < 0 ? -errno : -EIO; }
        at += (size_t)r;
    }
    close(fd); buf[at] = 0; *out = buf; *n = at;
    return 0;
}
static int replace_durable(const char *dir, const char *name, const char *data, size_t n)
{
    char path[PP_PATH + 16], tmp[PP_PATH + 16];
    int e = path_join(path, dir, name); if (e) return e;
    if ((e = path_join(tmp, dir, "refs.new"))) return e;
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return -errno;
    ssize_t w = n ? write(fd, data, n) : 0;
    e = w == (ssize_t)n ? 0 : (w < 0 ? -errno : -EIO);
    if (!e && fsync(fd)) e = -errno;
    if (close(fd) && !e) e = -errno;
    if (!e && rename(tmp, path)) e = -errno;
    if (e) (void)unlink(tmp);
    return e;
}
static int replace_journal(struct pps *p, const char *data, size_t n)
{
    char path[PP_PATH + 16], tmp[PP_PATH + 16];
    int e = path_join(path, p->state_root, "journal"); if (e) return e;
    if ((e = path_join(tmp, p->state_root, "journal.new"))) return e;
    if (!n) { if (unlink(path) && errno != ENOENT) return -errno; return 0; }
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return -errno;
    ssize_t w = write(fd, data, n);
    e = w == (ssize_t)n ? 0 : (w < 0 ? -errno : -EIO);
    if (!e && fsync(fd)) e = -errno;
    if (close(fd) && !e) e = -errno;
    if (!e && rename(tmp, path)) e = -errno;
    if (e) (void)unlink(tmp);
    return e;
}
static int ref_count(struct pps *p, const uint8_t digest[32], const char *only_name, uint32_t only_uid, int use_uid)
{
    char *text; size_t n; int e = slurp(p->state_root, "refs", &text, &n);
    if (e) return e;
    char hex[65]; hex32(digest, hex);
    int count = 0;
    for (char *line = text; line && *line;) {
        char *nl = strchr(line, '\n'); if (nl) *nl = 0;
        unsigned uid; char digest_text[80], name[80];
        if (sscanf(line, "%u %64s %63[^\n]", &uid, digest_text, name) == 3 && !strcmp(digest_text, hex) &&
            (!use_uid || uid == only_uid) && (!only_name || !strcmp(name, only_name))) count++;
        line = nl ? nl + 1 : NULL;
    }
    free(text);
    return count;
}
int pps_refs(struct pps *p, const uint8_t digest[32]) { return p ? ref_count(p, digest, NULL, 0, 0) : -EINVAL; }
static int ref_add(struct pps *p, uint32_t uid, const uint8_t digest[32], const char *name)
{
    char hex[65], line[160]; hex32(digest, hex);
    int n = snprintf(line, sizeof(line), "%u %s %s\n", uid, hex, name);
    if (n < 0 || n >= (int)sizeof(line)) return -ENAMETOOLONG;
    return append_durable(p->state_root, "refs", line);
}
static int ref_remove(struct pps *p, uint32_t uid, int any_uid, const uint8_t digest[32], const char *name)
{
    char *text; size_t n; int e = slurp(p->state_root, "refs", &text, &n);
    if (e) return e;
    char hex[65]; hex32(digest, hex);
    char *out = malloc(n + 1); if (!out) { free(text); return -ENOMEM; }
    size_t at = 0; int removed = 0;
    for (char *line = text; line && *line;) {
        char *nl = strchr(line, '\n'); if (nl) *nl = 0;
        unsigned u; char dt[80], nm[80];
        int hit = !removed && sscanf(line, "%u %64s %63[^\n]", &u, dt, nm) == 3 && !strcmp(dt, hex) && !strcmp(nm, name) &&
                  (any_uid || u == uid);
        if (hit) removed = 1;
        else at += (size_t)snprintf(out + at, n + 1 - at, "%s\n", line);
        line = nl ? nl + 1 : NULL;
    }
    e = removed ? replace_durable(p->state_root, "refs", out, at) : -ENOENT;
    free(out); free(text);
    return e;
}
int pps_journal_phase(struct pps *p, const uint8_t digest[32])
{
    char *text; size_t n; int e = slurp(p->state_root, "journal", &text, &n);
    if (e) return e;
    char hex[65]; hex32(digest, hex);
    int best = 0;
    for (char *line = text; line && *line;) {
        char *nl = strchr(line, '\n'); if (nl) *nl = 0;
        unsigned phase, uid; char dt[80];
        if (sscanf(line, "%u %64s %u", &phase, dt, &uid) == 3 && !strcmp(dt, hex) && (int)phase > best) best = (int)phase;
        line = nl ? nl + 1 : NULL;
    }
    free(text);
    return best;
}
static int poll_zero(void *v) { (void)v; return 0; }
int pps_recover(struct pps *p, unsigned *removed)
{
    if (!p) return -EINVAL;
    unsigned none = 0; if (!removed) removed = &none;
    *removed = 0;
    if (mkdir(p->state_root, 0700) && errno != EEXIST) return -errno;
    struct stat st;
    if (stat(p->store_root, &st)) { if (errno != ENOENT) return -errno; if (mkdir(p->store_root, 0700)) return -errno; }
    const struct pp_store_ops sops = {p->env.ctx, p->env.now, poll_zero};
    return pp_store_recover(p->store_root, &sops, removed);
}

/* ---- open (pending) commits ---- */
static void open_add(struct pps *p, const uint8_t digest[32])
{ if (p->open_count < PPS_OPEN_MAX) memcpy(p->open[p->open_count++], digest, 32); }
static void open_remove(struct pps *p, const uint8_t digest[32])
{
    for (unsigned i = 0; i < p->open_count; i++)
        if (!memcmp(p->open[i], digest, 32)) { memmove(p->open[i], p->open[i + 1], (size_t)(p->open_count - i - 1) * 32); p->open_count--; return; }
}
static int open_has(const struct pps *p, const uint8_t digest[32])
{ for (unsigned i = 0; i < p->open_count; i++) if (!memcmp(p->open[i], digest, 32)) return 1; return 0; }
/* ---- the journal-driven recovery pass ---- */
#define JOURNAL_GROUPS 512u
struct jgroup { uint8_t digest[32]; unsigned phase; uint32_t uid; int64_t last; };
static int unhex32(const char *s, uint8_t out[32])
{
    for (unsigned i = 0; i < 32; i++) {
        int hi = s[2 * i] >= '0' && s[2 * i] <= '9' ? s[2 * i] - '0' : s[2 * i] >= 'a' && s[2 * i] <= 'f' ? s[2 * i] - 'a' + 10 : -1;
        int lo = s[2 * i + 1] >= '0' && s[2 * i + 1] <= '9' ? s[2 * i + 1] - '0' : s[2 * i + 1] >= 'a' && s[2 * i + 1] <= 'f' ? s[2 * i + 1] - 'a' + 10 : -1;
        if (hi < 0 || lo < 0) return -1;
        out[i] = (uint8_t)(hi << 4 | lo);
    }
    return s[64] ? -1 : 0;
}
static int journal_groups(struct pps *p, struct jgroup *g, unsigned *count)
{
    char *text; size_t n; int e = slurp(p->state_root, "journal", &text, &n);
    if (e) return e;
    *count = 0;
    for (char *line = text; line && *line;) {
        char *nl = strchr(line, '\n'); if (nl) *nl = 0;
        unsigned phase, uid; char dt[80]; long long when = 0;
        int k = sscanf(line, "%u %64s %u %lld", &phase, dt, &uid, &when);
        uint8_t digest[32];
        if (k >= 3 && phase >= 1 && phase <= PP_PHASE_DRIVER_INSTALLED && strlen(dt) == 64 && !unhex32(dt, digest)) {
            unsigned i = 0; while (i < *count && memcmp(g[i].digest, digest, 32)) i++;
            if (i == *count) {
                if (*count == JOURNAL_GROUPS) { free(text); return -ENOSPC; }
                memset(&g[i], 0, sizeof(g[i])); memcpy(g[i].digest, digest, 32); (*count)++;
            }
            if (phase > g[i].phase) g[i].phase = phase;
            g[i].uid = uid; g[i].last = k == 4 ? (int64_t)when : 0;
        }
        line = nl ? nl + 1 : NULL;
    }
    free(text);
    return 0;
}
static int journal_note(struct pps *p, enum pp_broker_phase phase, const uint8_t digest[32], uint32_t uid)
{
    char hex[65], line[160]; hex32(digest, hex);
    snprintf(line, sizeof(line), "%u %s %u %lld\n", (unsigned)phase, hex, uid, (long long)p->env.utc(p->env.ctx));
    return append_durable(p->state_root, "journal", line);
}
struct recon_work { struct pp_metadata md; struct pp_manifest mf; struct pp_reg_key key; struct pp_store_entry ents[16]; };
static int reconcile_one(struct pps *p, const struct jgroup *g)
{
    int refs = pps_refs(p, g->digest);
    if (refs < 0) return refs;
    if (refs > 0) return journal_note(p, PP_PHASE_PRINTER_CREATED, g->digest, g->uid);   /* the printer exists: repair the journal */
    const struct pp_store_ops sops = {p->env.ctx, p->env.now, poll_zero};
    struct recon_work *w = calloc(1, sizeof(*w)); if (!w) return -ENOMEM;
    struct pp_package *pkg = NULL, *other = NULL; int e = pp_store_get(p->store_root, g->digest, &sops, &pkg);
    if (!e) e = pp_package_records(pkg, &w->md, &w->mf);
    pp_package_close(pkg);
    unsigned count = 0;
    if (!e) e = pp_store_find(p->store_root, w->md.model, &sops, w->ents, 16, &count);
    if (!e && count > 16) e = -E2BIG;            /* too many generations of the model to know which one a printer uses */
    const struct pp_store_entry *best = NULL;
    for (unsigned i = 0; !e && i < count; i++) {
        if (!memcmp(w->ents[i].digest, g->digest, 32)) continue;
        int r = pps_refs(p, w->ents[i].digest);
        if (r < 0) { e = r; break; }
        if (r > 0 && (!best || w->ents[i].revision > best->revision)) best = &w->ents[i];
    }
    if (!e && best) {
        /* A printer still uses another generation: the key must describe that one. */
        struct pp_metadata *md2 = calloc(1, sizeof(*md2)); struct pp_manifest *mf2 = calloc(1, sizeof(*mf2));
        if (!md2 || !mf2) e = -ENOMEM;
        if (!e) e = pp_store_get(p->store_root, best->digest, &sops, &other);
        if (!e) e = pp_package_records(other, md2, mf2);
        pp_package_close(other);
        if (!e) e = pp_reg_driver(md2, md2->model, &w->key);
        if (!e) e = p->env.registry_put(p->env.ctx, &w->key);
        free(md2); free(mf2);
    } else if (!e) {
        e = pp_reg_driver(&w->md, w->md.model, &w->key);
        if (!e) e = p->env.registry_remove(p->env.ctx, w->key.path);
    }
    memset(w, 0, sizeof(*w)); free(w);
    if (e) return e;
    return journal_note(p, PP_PHASE_RECONCILED, g->digest, g->uid);
}
int pps_reconcile(struct pps *p, int64_t min_age_s, unsigned *settled)
{
    if (!p || min_age_s < 0) return -EINVAL;
    unsigned none = 0; if (!settled) settled = &none;
    *settled = 0;
    struct jgroup *g = malloc(JOURNAL_GROUPS * sizeof(*g)); if (!g) return -ENOMEM;
    unsigned count = 0; int first = journal_groups(p, g, &count);
    int64_t now = p->env.utc(p->env.ctx);
    for (unsigned i = 0; !first && i < count; i++) {
        if (g[i].phase >= PP_PHASE_PRINTER_CREATED || open_has(p, g[i].digest)) continue;
        if (min_age_s && g[i].last && now - g[i].last < min_age_s) continue;
        int e = reconcile_one(p, &g[i]);
        if (!e) (*settled)++; else if (!first) first = e;
    }
    free(g);
    return first;
}
int pps_journal_compact(struct pps *p)
{
    if (!p) return -EINVAL;
    char *text; size_t n; int e = slurp(p->state_root, "journal", &text, &n);
    if (e) return e;
    struct jgroup *g = malloc(JOURNAL_GROUPS * sizeof(*g)); char *out = malloc(n + 1);
    if (!g || !out) { free(g); free(out); free(text); return -ENOMEM; }
    unsigned count = 0; e = journal_groups(p, g, &count);
    size_t at = 0;
    for (char *line = text; !e && line && *line;) {
        char *nl = strchr(line, '\n'); if (nl) *nl = 0;
        unsigned phase, uid; char dt[80]; uint8_t digest[32];
        int keep = 0;
        if (sscanf(line, "%u %64s %u", &phase, dt, &uid) == 3 && strlen(dt) == 64 && !unhex32(dt, digest)) {
            for (unsigned i = 0; i < count; i++) if (!memcmp(g[i].digest, digest, 32)) keep = g[i].phase < PP_PHASE_PRINTER_CREATED;
        }
        if (keep) at += (size_t)snprintf(out + at, n + 1 - at, "%s\n", line);
        line = nl ? nl + 1 : NULL;
    }
    if (!e) e = replace_journal(p, out, at);
    free(g); free(out); free(text);
    return e;
}
/* ---- the staging location ---- */
int pps_stage_allowed(const char *profile, const char *stage)
{
    if (!profile || !stage || profile[0] != '/') return -EACCES;
    size_t pn = strnlen(profile, 64), sn = strnlen(stage, PPW_STAGE);
    if (!pn || pn >= 64 || sn >= PPW_STAGE || stage[0] != '/') return -EACCES;
    while (pn > 1 && profile[pn - 1] == '/') pn--;
    if (sn <= pn + 1 || memcmp(stage, profile, pn) || stage[pn] != '/') return -EACCES;
    /* canonical components: no empty, "." or ".." component and no backslash anywhere */
    size_t start = pn + 1, last = start;
    for (size_t i = start; i <= sn; i++) {
        if (i < sn && (stage[i] == '\\' || (unsigned char)stage[i] < 32 || (unsigned char)stage[i] >= 127)) return -EACCES;
        if (i == sn || stage[i] == '/') {
            size_t len = i - last;
            if (!len || (len == 1 && stage[last] == '.') || (len == 2 && stage[last] == '.' && stage[last + 1] == '.')) return -EACCES;
            last = i + 1;
        }
    }
    /* the last component is the attempt directory pp_stage_init makes: pp- and 32 lowercase hex digits */
    const char *leaf = strrchr(stage, '/') + 1;
    if (strlen(leaf) != 35 || memcmp(leaf, "pp-", 3)) return -EACCES;
    for (unsigned i = 3; i < 35; i++) if (!((leaf[i] >= '0' && leaf[i] <= '9') || (leaf[i] >= 'a' && leaf[i] <= 'f'))) return -EACCES;
    return 0;
}
/* The staged manifest (manifest.pp) written by pp_stage_seal: names, sizes and digests of the staged files. */
static uint32_t rd32(const uint8_t *b) { return b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24; }
static int read_stage_manifest(const char *stage, struct pp_metadata *md, struct pp_manifest *mf, struct pp_stage *st)
{
    char path[PP_PATH + 16]; int e = path_join(path, stage, "manifest.pp"); if (e) return e;
    int fd = open(path, O_RDONLY | O_CLOEXEC
#ifdef O_NOFOLLOW
                  | O_NOFOLLOW
#endif
                  );
    if (fd < 0) return -errno;
    struct stat sb;
    if (fstat(fd, &sb) || !S_ISREG(sb.st_mode) || sb.st_size < 80 || sb.st_size > 80 + (off_t)PP_FILES * 100) { close(fd); return -EINVAL; }
    size_t n = (size_t)sb.st_size; uint8_t *b = malloc(n); if (!b) { close(fd); return -ENOMEM; }
    size_t at = 0;
    while (at < n) {
        ssize_t r = read(fd, b + at, n - at);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) { free(b); close(fd); return -EIO; }
        at += (size_t)r;
    }
    close(fd);
    static const uint8_t magic[8] = {'P', 'P', 'S', 'T', 1, 0, 0, 0};
    uint32_t count = rd32(b + 8);
    if (memcmp(b, magic, 8) || !count || count > PP_FILES || n != 80 + (size_t)count * 100) { free(b); return -EINVAL; }
    memset(mf, 0, sizeof(*mf)); memset(st, 0, sizeof(*st)); st->fd = -1;
    mf->count = count; mf->bytes = rd32(b + 12);
    memcpy(mf->metadata, b + 16, 32); memcpy(mf->digest, b + 48, 32);
    md->count = count;
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *r = b + 80 + (size_t)i * 100;
        if (!memchr(r, 0, PP_NAME)) { free(b); return -EINVAL; }
        memcpy(md->files[i].name, r, PP_NAME); memcpy(st->names[i], r, PP_NAME);
        mf->files[i].bytes = rd32(r + PP_NAME); memcpy(mf->files[i].digest, r + PP_NAME + 4, 32);
    }
    free(b);
    size_t sl = strnlen(stage, PP_PATH); if (sl >= PP_PATH) return -ENAMETOOLONG;
    memcpy(st->path, stage, sl + 1);
    st->owned = 1; st->count = count; st->sealed = 1;
    return 0;
}
/* ---- the commit ---- */
struct call {
    struct pps *p;
    struct pps_link *l;
    uint32_t uid;
};
static uint64_t c_now(void *v) { struct call *c = v; return c->p->env.now(c->p->env.ctx); }
static int c_poll(void *v) { struct call *c = v; return c->p->env.poll(c->p->env.ctx, c->l->lease); }
static int64_t c_utc(void *v) { struct call *c = v; return c->p->env.utc(c->p->env.ctx); }
static int c_random(void *v, uint8_t nonce[16]) { struct call *c = v; return c->p->env.random(c->p->env.ctx, nonce); }
static int c_consent(void *v, const struct pp_broker_subject *who, uint64_t ticket, const char *target, const uint8_t digest[32])
{
    struct call *c = v; char profile[64];
    if (who->uid != c->uid) return -EACCES;
    return c->p->env.consent(c->p->env.ctx, c->l->lease, ticket, target, digest, 0, profile);
}
static int c_policy(void *v, unsigned *policy) { struct call *c = v; return c->p->env.signing_policy(c->p->env.ctx, policy); }
static int c_in_use(void *v, const uint8_t digest[32]) { struct call *c = v; return pps_refs(c->p, digest); }
static int c_put(void *v, const struct pp_reg_key *k) { struct call *c = v; return c->p->env.registry_put(c->p->env.ctx, k); }
static int c_remove(void *v, const char *path) { struct call *c = v; return c->p->env.registry_remove(c->p->env.ctx, path); }
static int c_fence(void *v, enum pp_broker_phase phase, const uint8_t manifest[32])
{
    struct call *c = v; char hex[65], line[160]; hex32(manifest, hex);
    snprintf(line, sizeof(line), "%u %s %u %lld\n", (unsigned)phase, hex, c->uid, (long long)c->p->env.utc(c->p->env.ctx));
    return append_durable(c->p->state_root, "journal", line);
}
static void ops_of(struct call *c, struct pp_broker_ops *o)
{
    memset(o, 0, sizeof(*o));
    o->ctx = c; o->now = c_now; o->poll = c_poll; o->utc = c_utc; o->random = c_random; o->consent = c_consent;
    o->signing_policy = c_policy; o->in_use = c_in_use; o->registry_put = c_put; o->registry_remove = c_remove; o->fence = c_fence;
}
static void fill_reply(struct ppw_reply *r, int status, const struct pp_broker_result *res)
{
    memset(r, 0, sizeof(*r));
    r->version = PPW_VERSION; r->status = status;
    if (res) {
        r->signature = (uint32_t)res->signature; r->reason = (uint32_t)res->reason; r->action = (uint32_t)res->action;
        r->policy = res->policy; r->reused = res->reused; r->published = res->published; r->pending = res->pending;
        r->replaced = res->install.replaced; r->printer_index = res->install.printer_index;
    }
}
/* Large records live on the heap (the target's frame limit is 4 KiB). */
struct commit_work {
    struct pp_metadata md;
    struct pp_manifest mf;
    struct pp_stage stage;
    struct pp_broker_request req;
    struct pp_broker_result res;
};
static int do_commit(struct pps *p, struct pps_link *l, const struct ppw_commit *q, struct ppw_reply *reply)
{
    if (p->open_count >= PPS_OPEN_MAX) { fill_reply(reply, -EBUSY, NULL); return 0; }     /* too many commits awaiting their FINISH */
    struct commit_work *w = calloc(1, sizeof(*w)); if (!w) return -ENOMEM;
    struct pps_peer peer; struct call call = {p, l, 0};
    int e = p->env.peer(p->env.ctx, l->lease, &peer);
    if (!e && (!peer.session || peer.role == PP_ROLE_GUEST || peer.role > PP_ROLE_ADMIN)) e = -EACCES;
    if (e) goto out;
    call.uid = peer.uid;
    if (!terminated(q->target, sizeof(q->target)) || !terminated(q->model, sizeof(q->model)) ||
        !terminated(q->printer_name, sizeof(q->printer_name)) || !terminated(q->environment, sizeof(q->environment)) ||
        !terminated(q->driver, sizeof(q->driver)) || !terminated(q->data, sizeof(q->data)) ||
        !terminated(q->config, sizeof(q->config)) || !terminated(q->help, sizeof(q->help)) ||
        !terminated(q->monitor, sizeof(q->monitor)) || !terminated(q->datatype, sizeof(q->datatype)) ||
        !terminated(q->source, sizeof(q->source)) || !terminated(q->stage, sizeof(q->stage)) || q->reserved ||
        (q->flags & ~(PPW_FLAG_ACK | PPW_FLAG_DRIVER_ONLY)) || q->bound > 1 || q->existing > PP_EXISTING_DIFFERENT || q->answer > PP_ANSWER_REPLACE_DOWNGRADE ||
        q->peer > PP_LOCAL || q->make_default > 1 || q->capture > 3 || !q->ticket) { e = -EINVAL; goto out; }
    if ((e = pp_install_target_valid(q->target))) goto out;
    /* Continuation 21: a local target (the computer's own media) is an administrator's, and a driver-only request names it; the broker core checks the same. */
    int driver_only = (q->flags & PPW_FLAG_DRIVER_ONLY) ? 1 : 0;
    if (driver_only && !pp_install_target_local(q->target)) { e = -EINVAL; goto out; }
    if (pp_install_target_local(q->target) && peer.role != PP_ROLE_ADMIN) { e = -EACCES; goto out; }
    /* 1. The kernel's consent record for this very link, queue and manifest decides whether anything is read. */
    char profile[64];
    if ((e = p->env.consent(p->env.ctx, l->lease, q->ticket, q->target, q->manifest_digest, 0, profile))) goto out;
    /* 2. Only a staging directory of the consenting user's own profile is opened. */
    if ((e = pps_stage_allowed(profile, q->stage))) goto out;
    struct pp_metadata *md = &w->md; struct pp_manifest *mf = &w->mf;
    md->peer = (enum pp_peer)q->peer; md->revision = q->revision;
    memcpy(md->model, q->model, sizeof(md->model)); memcpy(md->environment, q->environment, sizeof(md->environment));
    memcpy(md->source, q->source, sizeof(md->source)); memcpy(md->driver, q->driver, sizeof(md->driver));
    memcpy(md->data, q->data, sizeof(md->data)); memcpy(md->config, q->config, sizeof(md->config));
    memcpy(md->help, q->help, sizeof(md->help)); memcpy(md->monitor, q->monitor, sizeof(md->monitor));
    memcpy(md->datatype, q->datatype, sizeof(md->datatype));
    if ((e = read_stage_manifest(q->stage, md, mf, &w->stage))) goto out;
    if (memcmp(mf->digest, q->manifest_digest, 32)) { e = -ESTALE; goto out; }
    /* 3. The broker's own snapshot of the staged bytes, hashed against the manifest chain. */
    struct pp_package *pkg = NULL;
    if ((e = pp_stage_package(&w->stage, md, q->bound ? q->binding : NULL, mf, &call, c_now, c_poll, &pkg))) goto out;
    struct pp_install_request *r = &w->req.install;
    memcpy(r->target, q->target, sizeof(q->target)); r->consent_ticket = q->ticket;
    memcpy(r->manifest_digest, q->manifest_digest, 32); memcpy(r->binding, q->binding, 32); r->bound = q->bound;
    memcpy(r->model, q->model, sizeof(r->model)); r->existing = (enum pp_existing)q->existing;
    r->answer = (enum pp_answer)q->answer; memcpy(r->existing_digest, q->existing_digest, 32);
    memcpy(r->printer_name, q->printer_name, sizeof(r->printer_name)); r->make_default = q->make_default; r->capture = q->capture;
    w->req.acknowledged = (q->flags & PPW_FLAG_ACK) ? 1u : 0u; w->req.defer_printer = driver_only ? 0u : 1u; r->driver_only = (unsigned)driver_only;
    struct pp_broker_ops ops; ops_of(&call, &ops);
    struct pp_broker_subject who = {peer.uid, peer.session, peer.role};
    e = pp_broker_commit(p->store_root, &who, pkg, &w->req, p->roots, p->root_count, &ops, &w->res);
    pp_package_close(pkg);
    if (!e && driver_only) {
        /* Nothing follows (no printer, no FINISH): the consent is spent now and no reference is recorded. */
        char spent[64]; (void)p->env.consent(p->env.ctx, l->lease, q->ticket, q->target, q->manifest_digest, 1, spent);
    }
    if (!e && w->res.pending) {
        l->has_pending = 1; l->pending = w->res; l->subject = peer; open_add(p, w->res.pending_manifest);
        snprintf(l->printer_name, sizeof(l->printer_name), "%s", q->printer_name); memcpy(l->manifest, w->res.pending_manifest, 32);   /* the kept generation under KEEP */
        l->ticket = q->ticket; memcpy(l->target, q->target, sizeof(l->target)); memcpy(l->consent_digest, q->manifest_digest, 32);
    }
    fill_reply(reply, e, &w->res);
    e = 0;
out:
    if (e) fill_reply(reply, e, NULL);
    memset(w, 0, sizeof(*w)); free(w);
    return 0;
}
static int do_finish(struct pps *p, struct pps_link *l, const struct ppw_finish *q, struct ppw_reply *reply)
{
    struct call call = {p, l, l->subject.uid};
    int e = 0;
    if (!l->has_pending) { fill_reply(reply, -ENOENT, NULL); return 0; }
    if (q->reserved || q->printer_error > 0) { fill_reply(reply, -EINVAL, NULL); return 0; }
    struct pp_broker_ops ops; ops_of(&call, &ops);
    struct pp_broker_result res = l->pending;
    unsigned replaced = res.install.replaced;
    l->has_pending = 0; memset(&l->pending, 0, sizeof(l->pending)); open_remove(p, l->manifest);
    e = pp_broker_finish(&ops, &res, q->printer_error);
    if (!e) {
        e = ref_add(p, l->subject.uid, l->manifest, l->printer_name);
        if (e) e = 0; /* the printer exists; a reference that failed to persist is a repair item, never a rollback */
        char profile[64];   /* the consent is spent once the printer exists (a failure leaves it to expire) */
        (void)p->env.consent(p->env.ctx, l->lease, l->ticket, l->target, l->consent_digest, 1, profile);
        res.install.printer_index = q->printer_index; res.install.replaced = replaced;
    }
    fill_reply(reply, e, e ? NULL : &res);
    return 0;
}
static int do_remove(struct pps *p, struct pps_link *l, const struct ppw_remove *q, struct ppw_reply *reply)
{
    struct pps_peer peer; int e = p->env.peer(p->env.ctx, l->lease, &peer);
    if (!e && (!peer.session || peer.role == PP_ROLE_GUEST || peer.role > PP_ROLE_ADMIN)) e = -EACCES;
    if (!e && (q->reserved || !terminated(q->printer_name, sizeof(q->printer_name)) || !q->printer_name[0])) e = -EINVAL;
    if (!e) e = p->env.poll(p->env.ctx, l->lease);
    if (!e) e = ref_remove(p, peer.uid, peer.role == PP_ROLE_ADMIN, q->manifest_digest, q->printer_name);
    fill_reply(reply, e, NULL);
    return 0;
}
int pps_handle(struct pps *p, struct pps_link *l, uint32_t op, const void *body, size_t bytes, void *reply, size_t cap, size_t *used)
{
    if (!p || !l || !reply || !used || (bytes && !body)) return -EINVAL;
    *used = 0;
    struct ppw_reply r;
    if (cap < sizeof(r)) return -EMSGSIZE;
    int e;
    if (op == PPW_COMMIT) {
        if (bytes != sizeof(struct ppw_commit) || ((const struct ppw_commit *)body)->version != PPW_VERSION) return -EINVAL;
        if (l->has_pending) { fill_reply(&r, -EBUSY, NULL); e = 0; }
        else {
            struct ppw_commit *q = malloc(sizeof(*q)); if (!q) return -ENOMEM;
            memcpy(q, body, sizeof(*q));
            e = do_commit(p, l, q, &r);
            memset(q, 0, sizeof(*q)); free(q);
        }
    } else if (op == PPW_FINISH) {
        if (bytes != sizeof(struct ppw_finish) || ((const struct ppw_finish *)body)->version != PPW_VERSION) return -EINVAL;
        e = do_finish(p, l, body, &r);
    } else if (op == PPW_REMOVE) {
        if (bytes != sizeof(struct ppw_remove) || ((const struct ppw_remove *)body)->version != PPW_VERSION) return -EINVAL;
        e = do_remove(p, l, body, &r);
    } else return -EOPNOTSUPP;
    if (e) return e;
    memcpy(reply, &r, sizeof(r)); *used = sizeof(r);
    return 0;
}
void pps_link_gone(struct pps *p, struct pps_link *l)
{
    if (!l) return;
    if (p && l->has_pending) open_remove(p, l->manifest);   /* the abandoned commit is the recovery pass's, after its bound */
    memset(l, 0, sizeof(*l));
}
