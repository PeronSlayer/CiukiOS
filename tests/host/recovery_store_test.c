/* fx-bc-st2: ST-14 production bindings on a real host filesystem: the
 * persistent manifest, the recovery-set file, the Setup offline recovery
 * lease/journal with restart reconstruction, and Registry Checker's import
 * as the REGISTRY participant. argv[1]: an empty scratch directory.
 * SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../../apps/sysrecovery/recovery_set.h"
#include "../../apps/sysrecovery/recovery.h"
#include <ciuki/sha256.h>

#include <ciuki/devices.h>
/* libreg's Hardware root is not used by these engines (as sysrecovery_test). */
int ciuki_devices(struct ciuki_devices_info *s) { (void)s; errno = ENOSYS; return -1; }

extern unsigned rename_noreplace_refusals;   /* tests/host/rename_noreplace.c */
static const char *base;
static uint8_t *stream[SR_PARTS];
static unsigned sizes[SR_PARTS] = {70001, 864, 480, 40000};
static struct sr_manifest manifest;
static int mutate;

static int src_valid(void *ctx, const struct sr_identity *id)
{ (void)ctx; return id->transaction == manifest.identity.transaction ? 0 : -EAGAIN; }
static int src_read(void *ctx, unsigned part, uint64_t at, void *out, unsigned n)
{
    (void)ctx; assert(part < SR_PARTS && at + n <= sizes[part]);
    memcpy(out, stream[part] + at, n);
    if (mutate && part == SR_FILES && at) ((uint8_t *)out)[0] ^= 1;      /* changed while written */
    return 0;
}
static void path(char *out, const char *dir, const char *p) { snprintf(out, 600, "%s/%s%s", base, dir, p); }
static void mkdirs(const char *full)
{
    char p[600]; snprintf(p, sizeof(p), "%s", full);
    for (char *s = p + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(p, 0755); *s = '/'; }
    mkdir(p, 0755);
}
static void put(const char *full, const void *data, size_t n)
{
    FILE *f = fopen(full, "wb"); assert(f); assert(fwrite(data, 1, n, f) == n); assert(!fclose(f));
}
static int exists(const char *full) { struct stat st; return !stat(full, &st); }

/* A registry CRB from a fixture drive, through the production engine. */
static void make_registry(void)
{
    char p[600];
    path(p, "source", "/system/settings"); mkdirs(p);
    path(p, "source", "/system/BOOT.CFG"); put(p, "safe=0 serial=1\n", 16);
    path(p, "source", "/system/settings/desktop.cfg"); put(p, "wallpaper=Ciuki\n", 16);
    path(p, "source", "");
    uint8_t *crb = NULL; size_t n = 0;
    assert(!rc_snapshot(p, "System Recovery", 2000000000, true, &crb, &n));
    stream[SR_REGISTRY] = crb; /* sizes[SR_REGISTRY] is replaced below */
    sizes[SR_REGISTRY] = (unsigned)n;
}
static void make_manifest(void)
{
    make_registry();
    for (unsigned i = 1; i < SR_PARTS; i++) {
        stream[i] = malloc(sizes[i]); assert(stream[i]);
        for (unsigned j = 0; j < sizes[i]; j++) stream[i][j] = (uint8_t)(j * 7 + i);
    }
    memset(&manifest, 0, sizeof(manifest));
    manifest.identity = (struct sr_identity){0x1122334455667788ull, 0x99, 7, 9, {1, 2, 3}};
    for (unsigned i = 0; i < SR_PARTS; i++) {
        manifest.stream[i].bytes = sizes[i];
        manifest.stream[i].generation = i == SR_ACCOUNTS ? 7 : i == SR_OWNERS ? 9 : 100 + i;
        sha256(stream[i], sizes[i], manifest.stream[i].digest);
    }
}

static void manifest_codec(const char *oracle)
{
    uint8_t b[SR_MANIFEST_BYTES]; struct sr_manifest d;
    assert(!sr_manifest_encode(&manifest, b));
    put(oracle, b, sizeof(b));
    assert(!sr_manifest_decode(&d, b) && !memcmp(&d, &manifest, sizeof(d)));
    for (unsigned i = 0; i < SR_MANIFEST_BYTES; i++) {
        b[i] ^= 0x40; memset(&d, 0x5a, sizeof(d));
        assert(sr_manifest_decode(&d, b) == -EILSEQ && ((uint8_t *)&d)[0] == 0x5a);
        b[i] ^= 0x40;
    }
    struct sr_manifest bad = manifest; bad.stream[SR_ACCOUNTS].generation = 8;
    assert(sr_manifest_encode(&bad, b) == -EINVAL);
    puts("PASS manifest: explicit 288-byte encoding, every corrupted byte refused, incoherent generations refused");
}

static void set_file(void)
{
    char file[600]; path(file, "media", "/SYSTEM.CRS"); char dir[600]; path(dir, "media", ""); mkdirs(dir);
    struct sr_source src = {NULL, src_valid, src_read}, back;
    assert(!sr_set_write(file, &manifest, &src));
    struct sr_set_file f; assert(!sr_set_open(&f, file, &back));
    assert(!memcmp(&f.manifest, &manifest, sizeof(manifest)) && !sr_verify(&manifest, &back));
    sr_set_close(&f);
    /* A changed source never replaces the previous good set. */
    struct stat before; assert(!stat(file, &before));
    mutate = 1; assert(sr_set_write(file, &manifest, &src) == -EILSEQ); mutate = 0;
    struct stat after; assert(!stat(file, &after) && after.st_size == before.st_size);
    char temp[600]; snprintf(temp, sizeof(temp), "%s.crs~", file); assert(!exists(temp));
    assert(!sr_set_open(&f, file, &back) && !sr_verify(&manifest, &back));
    /* The medium shrinks under the reader: every later read is stale. */
    int fd = open(file, O_WRONLY); assert(fd >= 0); assert(!ftruncate(fd, before.st_size - 1)); close(fd);
    uint8_t one[1]; assert(back.validate(back.ctx, &manifest.identity) == -EAGAIN);
    assert(sr_verify(&manifest, &back) == -EAGAIN); (void)one;
    sr_set_close(&f);
    assert(sr_set_open(&f, file, &back) == -EILSEQ);     /* truncated set */
    assert(!sr_set_write(file, &manifest, &src));
    fd = open(file, O_RDWR); assert(fd >= 0);
    uint8_t x; assert(pread(fd, &x, 1, SR_MANIFEST_BYTES + 5) == 1); x ^= 1; assert(pwrite(fd, &x, 1, SR_MANIFEST_BYTES + 5) == 1); close(fd);
    assert(!sr_set_open(&f, file, &back) && sr_verify(&manifest, &back) == -EILSEQ);
    sr_set_close(&f);
    fd = open(file, O_WRONLY | O_APPEND); assert(fd >= 0); assert(write(fd, "x", 1) == 1); close(fd);
    assert(sr_set_open(&f, file, &back) == -EILSEQ);     /* trailing bytes */
    assert(!sr_set_write(file, &manifest, &src));
    /* fx-sfix-r7 (review P1): the harness refuses a rename onto an existing
     * file, as CiukiOS does; every set above replaced the previous one. */
    char other[600]; snprintf(other, sizeof(other), "%s.probe", file); put(other, "x", 1);
    assert(rename(other, file) == -1 && errno == EEXIST && rename_noreplace_refusals); unlink(other);
    /* A cut while writing left the temporary file: it never blocks the drive. */
    put(temp, "partial", 7);       /* <file>.crs~, named above */
    assert(!sr_set_write(file, &manifest, &src) && !exists(temp));
    /* A cut between the two renames of the switch: the previous set is read
     * from <path>.old and the next write puts it back first. */
    char old[600]; snprintf(old, sizeof(old), "%s.old", file);
    assert(!rename(file, old) && !exists(file));
    assert(!sr_set_open(&f, file, &back) && !sr_verify(&manifest, &back)); sr_set_close(&f);
    put(temp, "partial", 7);
    assert(!sr_set_write(file, &manifest, &src) && exists(file) && !exists(old) && !exists(temp));
    assert(!sr_set_open(&f, file, &back) && !sr_verify(&manifest, &back)); sr_set_close(&f);
    puts("PASS recovery-set file: verified round trip, changed source keeps the old set, truncation/trailing/corruption refused, shrinking medium stale; fx-sfix-r7: replaced without rename-over, stale temp and interrupted switch recovered");
}

/* ---- Setup platform and participants ---------------------------------- */
struct platform { int subject, exclusive, fail_at, faulted; uint64_t volume; const char *fail; };
static int p_subject(void *c, uintptr_t auth) { struct platform *p = c; return auth == 77 && p->subject ? 0 : -EPERM; }
static int p_volume(void *c, uint64_t *v) { *v = ((struct platform *)c)->volume; return 0; }
static int p_exclusive(void *c) { return ((struct platform *)c)->exclusive ? 0 : -EBUSY; }
static int p_fault(void *c, const char *step)
{
    struct platform *p = c;
    if (p->fail && !strcmp(p->fail, step) && !p->faulted && --p->fail_at <= 0) { p->faulted = 1; return -EIO; }
    return 0;
}
struct participants { unsigned applied[SR_PARTS], published, write_pending; char root[600], crb[16]; };
static int a_apply(void *c, unsigned part, const char *staged, const struct sr_manifest *m)
{
    struct participants *q = c; (void)m;
    q->applied[part]++;
    if (part == SR_REGISTRY) return rc_import(q->root, staged, q->crb);
    return 0;
}
static int a_publish(void *c, const struct sr_manifest *m)
{
    struct participants *q = c; q->published++;
    return q->write_pending ? sr_boot_pending_write(q->root, m) : 0;   /* the production publisher's file */
}

static void setup_for(struct sr_setup *s, struct sr_restore_ops *ops, struct platform *p, struct participants *q, uint64_t volume,
                      const struct sr_manifest *set)
{
    char root[600]; path(root, "dest", "");
    uint8_t digest[32]; assert(!sr_manifest_digest(set, digest));
    struct sr_setup_platform pf = {p, p_subject, p_volume, p_exclusive, p_fault};
    struct sr_participant pt = {q, a_apply, a_publish};
    snprintf(q->root, sizeof(q->root), "%s", root);
    assert(!sr_setup_init(s, root, volume, digest, &pf, &pt));
    sr_setup_ops(s, ops);
}
static void setup(struct sr_setup *s, struct sr_restore_ops *ops, struct platform *p, struct participants *q, uint64_t volume)
{ setup_for(s, ops, p, q, volume, &manifest); }
static int staging_left(void)
{
    char p[600]; path(p, "dest", "/System/Recovery/g1122334455667788");
    return exists(p);
}
static void reset_dest(void)
{
    char cmd[700]; snprintf(cmd, sizeof(cmd), "rm -rf '%s/dest'", base); assert(!system(cmd));
    char p[600]; path(p, "dest", "/System"); mkdirs(p);
}
static void restore_case(void)
{
    char file[600]; path(file, "media", "/SYSTEM.CRS");
    struct sr_set_file f; struct sr_source src;
    reset_dest();
    char root[600]; path(root, "dest", "");
    /* Admission: the confirmed disk, Setup's recovery subject, exclusivity
     * and the confirmed set; no lease or write on refusal. */
    struct platform p = {1, 1, 0, 0, 0x99, NULL}; struct participants q; memset(&q, 0, sizeof(q));
    struct sr_setup s; struct sr_restore_ops ops; struct sr_restore r;
    setup(&s, &ops, &p, &q, 0x99);
    p.volume = 0x98; memset(&r, 0, sizeof(r)); assert(!sr_set_open(&f, file, &src));
    assert(sr_restore_start(&r, &ops, 77, &manifest, &src) == -ENODEV && !sr_logon_blocked(root));
    p.volume = 0x99; p.subject = 0; memset(&r, 0, sizeof(r));
    assert(sr_restore_start(&r, &ops, 77, &manifest, &src) == -EPERM && !sr_logon_blocked(root));
    p.subject = 1; p.exclusive = 0; memset(&r, 0, sizeof(r));
    assert(sr_restore_start(&r, &ops, 77, &manifest, &src) == -EBUSY && !sr_logon_blocked(root));
    p.exclusive = 1; memset(&r, 0, sizeof(r));
    struct sr_manifest other = manifest; other.identity.transaction++;
    assert(sr_restore_start(&r, &ops, 77, &other, &src) == -EAGAIN && !r.lease);   /* not the set on the medium */
    /* Success: four verified parts, participants, the marker last. */
    memset(&r, 0, sizeof(r));
    assert(!sr_restore_start(&r, &ops, 77, &manifest, &src) && r.phase == SR_COMPLETE);
    for (unsigned i = 0; i < SR_PARTS; i++) assert(q.applied[i] == 1);
    assert(q.published == 1 && !sr_logon_blocked(root) && !staging_left());
    char marker[600]; path(marker, "dest", "/System/Recovery/RESTORED"); assert(exists(marker));
    char pending[16]; assert(rc_pending(root, pending) == 1 && !strcmp(pending, q.crb));
    struct rc_backup list[8]; int count = rc_list(root, list, 8); assert(count == 1 && list[0].valid);
    /* A competing transaction while another lease is held is busy. */
    reset_dest(); memset(&q, 0, sizeof(q)); memset(&r, 0, sizeof(r));
    p.fail = "decide"; p.fail_at = 1; p.faulted = 0;
    assert(sr_restore_start(&r, &ops, 77, &manifest, &src) == -EIO && r.phase == SR_DECIDING && r.lease);
    assert(sr_logon_blocked(root));
    struct sr_setup s2; struct sr_restore_ops ops2; struct participants q2; memset(&q2, 0, sizeof(q2));
    setup_for(&s2, &ops2, &p, &q2, 0x99, &other); uintptr_t lease = 0;
    assert(ops2.admit(ops2.ctx, 77, &other, &lease) == -EBUSY && !lease);
    sr_set_close(&f);
    puts("PASS Setup recovery admission: confirmed disk, recovery subject, exclusivity and confirmed set; success publishes the marker last and releases the lease; logon closed while leased");
}
/* A restart: a new process reconstructs the coordinator from the journal. */
static void restart(struct platform *p, struct participants *q, int expect)
{
    char root[600]; path(root, "dest", "");
    uint64_t txn = 0; struct sr_manifest m;
    int pending = sr_setup_pending(root, &txn, &m);
    assert(pending == expect && txn == manifest.identity.transaction && !memcmp(&m, &manifest, sizeof(m)));
    struct sr_setup s; struct sr_restore_ops ops; struct sr_restore r; memset(&r, 0, sizeof(r));
    setup(&s, &ops, p, q, 0x99);
    assert(!sr_restore_recover(&r, &ops, 77, &m));
    assert(r.phase == (expect == 1 ? SR_COMPLETE : SR_ABORTED));
    assert((q->write_pending || !sr_logon_blocked(root)) && !staging_left());
    assert(sr_setup_pending(root, &txn, &m) == 0);
}
/* A second System Recovery of another set on the same installation. */
static struct sr_manifest second;
static int second_valid(void *ctx, const struct sr_identity *id)
{ (void)ctx; return id->transaction == second.identity.transaction ? 0 : -EAGAIN; }
static void second_recovery(const char *root)
{
    char file[600]; path(file, "media", "/SECOND.CRS");
    second = manifest; second.identity.transaction ^= 0xff;
    struct sr_source w = {NULL, second_valid, src_read}, src;
    assert(!sr_set_write(file, &second, &w));
    struct platform p = {1, 1, 0, 0, 0x99, NULL}; struct participants q; memset(&q, 0, sizeof(q));
    struct sr_setup s; struct sr_restore_ops ops; struct sr_restore r; memset(&r, 0, sizeof(r));
    struct sr_set_file f; assert(!sr_set_open(&f, file, &src));
    setup_for(&s, &ops, &p, &q, 0x99, &second);
    assert(!sr_restore_start(&r, &ops, 77, &second, &src) && r.phase == SR_COMPLETE);
    sr_set_close(&f);
    assert(!sr_logon_blocked(root) && q.published == 1);
    uint64_t txn; struct sr_manifest m; assert(sr_setup_pending(root, &txn, &m) == 0);
    /* The boot marker names the second transaction now. */
    char done[600]; path(done, "dest", "/System/Recovery/RESTORED");
    FILE *fp = fopen(done, "rb"); assert(fp); uint8_t b[96]; assert(fread(b, 1, 96, fp) == 96); fclose(fp);
    uint64_t t = 0; for (unsigned i = 0; i < 8; i++) t |= (uint64_t)b[16 + i] << (8 * i);
    assert(t == second.identity.transaction);
    /* Sweep: nothing while PENDING exists; afterwards RESTORED goes. */
    assert(!sr_boot_pending_write(root, &second) && sr_boot_sweep(root) == -EBUSY && exists(done));
    assert(!sr_boot_abandon(root) && !exists(done) && !sr_logon_blocked(root));
}
static void fault_matrix(void)
{
    char file[600]; path(file, "media", "/SYSTEM.CRS");
    static const char *const before[] = {"lease", "prepare", "stage", "seal"};
    for (unsigned i = 0; i < 4; i++) for (int at = 1; at <= (i ? 4 : 1); at++) {
        reset_dest();
        struct platform p = {1, 1, at, 0, 0x99, before[i]}; struct participants q; memset(&q, 0, sizeof(q));
        struct sr_setup s; struct sr_restore_ops ops; struct sr_restore r; memset(&r, 0, sizeof(r));
        struct sr_set_file f; struct sr_source src; assert(!sr_set_open(&f, file, &src));
        setup(&s, &ops, &p, &q, 0x99);
        int e = sr_restore_start(&r, &ops, 77, &manifest, &src);
        char root[600]; path(root, "dest", "");
        assert(e == -EIO && (r.phase == SR_ABORTED || r.phase == SR_EMPTY) && !sr_logon_blocked(root) && !staging_left());
        for (unsigned k = 0; k < SR_PARTS; k++) assert(!q.applied[k]);
        sr_set_close(&f);
    }
    /* Uncertain decision: not landed -> restart aborts; landed -> finishes. */
    for (int landed = 0; landed < 2; landed++) {
        reset_dest();
        struct platform p = {1, 1, 1, 0, 0x99, landed ? "decided" : "decide"}; struct participants q; memset(&q, 0, sizeof(q));
        struct sr_setup s; struct sr_restore_ops ops; struct sr_restore r; memset(&r, 0, sizeof(r));
        struct sr_set_file f; struct sr_source src; assert(!sr_set_open(&f, file, &src));
        setup(&s, &ops, &p, &q, 0x99);
        assert(sr_restore_start(&r, &ops, 77, &manifest, &src) == -EIO && r.phase == SR_DECIDING);
        sr_set_close(&f);
        restart(&p, &q, landed ? 1 : 2);
        for (unsigned k = 0; k < SR_PARTS; k++) assert(q.applied[k] == (unsigned)landed);
        assert(q.published == (unsigned)landed);
    }
    /* Interrupted application: completed parts are never repeated. */
    for (int at = 1; at <= 4; at++) {
        reset_dest();
        struct platform p = {1, 1, at, 0, 0x99, "apply"}; struct participants q; memset(&q, 0, sizeof(q));
        struct sr_setup s; struct sr_restore_ops ops; struct sr_restore r; memset(&r, 0, sizeof(r));
        struct sr_set_file f; struct sr_source src; assert(!sr_set_open(&f, file, &src));
        setup(&s, &ops, &p, &q, 0x99);
        assert(sr_restore_start(&r, &ops, 77, &manifest, &src) == -EIO && r.phase == SR_COMMITTED);
        sr_set_close(&f);
        char root[600]; path(root, "dest", ""); assert(sr_logon_blocked(root));
        restart(&p, &q, 1);
        for (unsigned k = 0; k < SR_PARTS; k++) assert(q.applied[k] == 1);
        assert(q.published == 1);
        struct rc_backup list[8]; assert(rc_list(root, list, 8) == 1);   /* no second CRB copy */
    }
    /* Publication cut before the marker: publish again, then release. */
    reset_dest();
    struct platform p = {1, 1, 1, 0, 0x99, "marker"}; struct participants q; memset(&q, 0, sizeof(q));
    struct sr_setup s; struct sr_restore_ops ops; struct sr_restore r; memset(&r, 0, sizeof(r));
    struct sr_set_file f; struct sr_source src; assert(!sr_set_open(&f, file, &src));
    setup(&s, &ops, &p, &q, 0x99);
    assert(sr_restore_start(&r, &ops, 77, &manifest, &src) == -EIO);
    sr_set_close(&f);
    restart(&p, &q, 1);
    assert(q.published == 2);
    /* A damaged intent is never adopted as either decision. */
    reset_dest();
    struct platform p2 = {1, 1, 1, 0, 0x99, "apply"}; memset(&q, 0, sizeof(q)); memset(&r, 0, sizeof(r));
    assert(!sr_set_open(&f, file, &src)); setup(&s, &ops, &p2, &q, 0x99);
    assert(sr_restore_start(&r, &ops, 77, &manifest, &src) == -EIO);
    sr_set_close(&f);
    char intent[600]; path(intent, "dest", "/System/Recovery/g1122334455667788/INTENT");
    int fd = open(intent, O_RDWR); assert(fd >= 0); uint8_t x; assert(pread(fd, &x, 1, 40) == 1); x ^= 1;
    assert(pwrite(fd, &x, 1, 40) == 1); close(fd);
    char root[600]; path(root, "dest", ""); uint64_t txn; struct sr_manifest m;
    assert(sr_setup_pending(root, &txn, &m) == -EILSEQ && sr_logon_blocked(root));
    /* fx-sfix-r7 (review P0): a published PENDING is published again after
     * a restart (same bytes), and a second recovery replaces RESTORED; with
     * rename-over refused both used to fail, keeping the lease for good. */
    reset_dest();
    struct platform p3 = {1, 1, 1, 0, 0x99, "marker"}; memset(&q, 0, sizeof(q)); memset(&r, 0, sizeof(r)); q.write_pending = 1;
    assert(!sr_set_open(&f, file, &src)); setup(&s, &ops, &p3, &q, 0x99);
    assert(sr_restore_start(&r, &ops, 77, &manifest, &src) == -EIO);
    sr_set_close(&f);
    restart(&p3, &q, 1);
    assert(q.published == 2 && sr_boot_pending_read(root, &m) == 1 && sr_logon_blocked(root));
    assert(!sr_boot_pending_clear(root) && !sr_logon_blocked(root));
    char done[600]; path(done, "dest", "/System/Recovery/RESTORED"); assert(exists(done));
    second_recovery(root);
    puts("PASS Setup recovery journal: every staging fault aborts and releases; uncertain decision resolved by the durable intent after restart; interrupted application resumes without repeating parts; publication retried; damaged intent closes recovery");
}
static void registry_participant(void)
{
    char root[600], staged[600], settings[600]; path(root, "regdest", ""); mkdirs(root);
    path(settings, "regdest", "/system/settings"); mkdirs(settings);   /* an installed destination */
    path(staged, "regdest", "/staged.crb"); put(staged, stream[SR_REGISTRY], sizes[SR_REGISTRY]);
    char a[16], b[16];
    assert(!rc_import(root, staged, a) && !rc_import(root, staged, b) && !strcmp(a, b));
    struct rc_backup list[8]; assert(rc_list(root, list, 8) == 1);
    char pending[16]; assert(rc_pending(root, pending) == 1 && !strcmp(pending, a));
    stream[SR_REGISTRY][10] ^= 1; put(staged, stream[SR_REGISTRY], sizes[SR_REGISTRY]); stream[SR_REGISTRY][10] ^= 1;
    assert(rc_import(root, staged, b) == -EILSEQ && !b[0]);
    char applied[16]; assert(rc_apply_pending(root, applied) == 0 && !strcmp(applied, a));
    char boot[600]; path(boot, "regdest", "/system/BOOT.CFG"); assert(exists(boot));
    puts("PASS REGISTRY participant: verified CRB joins the ScanReg backups once and is restored at the next start; damaged CRB refused");
}

/* ---- the capture broker binding, end to end ---------------------------- */
static unsigned released, freezes_seen;
static int held_error, thaw_error, spool_writes;
static int k_authorize(void *c, uintptr_t auth) { (void)c; return auth == 55 ? 0 : -EPERM; }
static int k_entropy(void *c, void *out, size_t n) { (void)c; uint64_t v = 0x0badc0ffee000001ull; memcpy(out, &v, n < 8 ? n : 8); return 0; }
static int k_freeze(void *c, struct sr_account_copy *a)
{
    (void)c; freezes_seen++;
    a->barrier = 41; a->account_generation = 7; a->owner_generation = 9; a->volume = 0x99;
    a->sid[0] = 1; a->sid[1] = 2; a->sid[2] = 3;
    a->account = malloc(sizes[SR_ACCOUNTS]); a->owner = malloc(sizes[SR_OWNERS]);
    assert(a->account && a->owner);
    memcpy(a->account, stream[SR_ACCOUNTS], sizes[SR_ACCOUNTS]); memcpy(a->owner, stream[SR_OWNERS], sizes[SR_OWNERS]);
    a->account_bytes = sizes[SR_ACCOUNTS]; a->owner_bytes = sizes[SR_OWNERS];
    return 0;
}
static int k_held(void *c, const struct sr_account_copy *a) { (void)c; assert(a->barrier == 41); return held_error; }
static int k_thaw(void *c, struct sr_account_copy *a) { (void)c; assert(a->barrier == 41); return thaw_error; }
static void k_release(void *c, struct sr_account_copy *a)
{ (void)c; memset(a->account, 0, a->account_bytes); free(a->account); free(a->owner); a->account = a->owner = NULL; released++; }
static int k_registry(void *c, uint8_t **out, size_t *n)
{ (void)c; char p[600]; path(p, "source", ""); return rc_snapshot(p, "System Recovery", 2000000000, true, out, n); }
static int k_files(void *c, const char *spool)
{ (void)c; spool_writes++; put(spool, stream[SR_FILES], sizes[SR_FILES]); return 0; }
static void capture_case(void)
{
    char spool[600], dir[600], file[600]; path(dir, "spool", ""); mkdirs(dir); path(spool, "spool", "/FILES.SPL");
    path(file, "media", "/CAPTURED.CRS");
    struct sr_capture_providers pv = {NULL, k_authorize, k_entropy, k_freeze, k_held, k_thaw, k_release, k_registry, k_files};
    struct sr_broker b; struct sr_capture_ops ops; struct sr_capture c; struct sr_source src;
    assert(!sr_broker_init(&b, &pv, spool)); sr_broker_ops(&b, &ops);
    memset(&c, 0, sizeof(c));
    assert(sr_capture_begin(&c, &ops, 54) == -EPERM && !freezes_seen);
    assert(!sr_capture_begin(&c, &ops, 55) && !b.frozen && released == 0);
    assert(c.manifest.identity.transaction == 0x0badc0ffee000001ull && c.manifest.identity.account_generation == 7);
    for (unsigned i = 1; i < SR_PARTS; i++) {
        uint8_t d[32]; sha256(stream[i], sizes[i], d); assert(!memcmp(d, c.manifest.stream[i].digest, 32));
    }
    assert(!sr_capture_source(&c, &src) && !sr_set_write(file, &c.manifest, &src));
    struct sr_manifest captured = c.manifest;
    /* Replacing the spool's name does not change the held copy; writing the
     * held file itself makes every later read stale. */
    int fd = open(spool, O_WRONLY | O_APPEND); assert(fd >= 0);
    char other[600]; path(other, "spool", "/OTHER"); put(other, "x", 1); assert(!unlink(spool) && !rename(other, spool));
    assert(!sr_verify(&c.manifest, &src));
    assert(write(fd, "y", 1) == 1); close(fd);
    assert(sr_verify(&c.manifest, &src) == -EAGAIN);
    assert(!sr_capture_end(&c) && released == 1 && b.spool_fd < 0 && !b.registry);
    assert(access(spool, F_OK) == 0 || errno == ENOENT);
    unlink(spool);
    /* The captured set restores through the Setup binding. */
    reset_dest();
    struct sr_set_file f; assert(!sr_set_open(&f, file, &src));
    char root[600]; path(root, "dest", "");
    uint8_t digest[32]; assert(!sr_manifest_digest(&captured, digest));
    struct platform p = {1, 1, 0, 0, 0x99, NULL}; struct participants q; memset(&q, 0, sizeof(q)); snprintf(q.root, sizeof(q.root), "%s", root);
    struct sr_setup_platform pf = {&p, p_subject, p_volume, p_exclusive, p_fault};
    struct sr_participant pt = {&q, a_apply, a_publish};
    struct sr_setup s; struct sr_restore_ops rops; struct sr_restore r; memset(&r, 0, sizeof(r));
    assert(!sr_setup_init(&s, root, 0x99, digest, &pf, &pt)); sr_setup_ops(&s, &rops);
    assert(!sr_restore_start(&r, &rops, 77, &captured, &src) && r.phase == SR_COMPLETE);
    char pending[16]; assert(rc_pending(root, pending) == 1 && !strcmp(pending, q.crb));
    sr_set_close(&f);
    /* The barrier is lost before FILES: no partial set, everything released. */
    memset(&c, 0, sizeof(c)); released = 0; held_error = 0;
    spool_writes = 0;
    assert(!sr_broker_init(&b, &pv, spool)); sr_broker_ops(&b, &ops);
    held_error = -EAGAIN;
    assert(sr_capture_begin(&c, &ops, 55) == -EAGAIN && released == 1 && !spool_writes && !b.frozen && !b.leases);
    held_error = 0;
    /* A failed thaw keeps the barrier and the copies until a retry. */
    memset(&c, 0, sizeof(c)); released = 0; thaw_error = -EBUSY;
    assert(sr_capture_begin(&c, &ops, 55) == -EBUSY && b.frozen && c.barrier && released == 0 && !b.leases);
    assert(access(spool, F_OK) && errno == ENOENT);
    thaw_error = 0;
    assert(!sr_capture_end(&c) && !b.frozen && released == 1);
    sr_broker_close(&b);
    puts("PASS capture broker: ACCOUNT/OWNER barrier held for REGISTRY and FILES, immutable copies, rewritten spool stale, lost barrier and failed thaw retained/released, captured set restored through Setup");
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    base = argv[1];
    make_manifest();
    manifest_codec(argv[2]);
    set_file();
    registry_participant();
    restore_case();
    fault_matrix();
    capture_case();
    for (unsigned i = 0; i < SR_PARTS; i++) free(stream[i]);
    puts("recovery store: 0 failures");
    return 0;
}
