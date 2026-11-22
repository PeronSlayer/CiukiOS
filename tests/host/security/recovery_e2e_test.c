/* SPDX-License-Identifier: GPL-2.0-only
 * fx-bc-st2: System Recovery end to end on the host, production code only
 * except the fault-injecting kernel/OWNER fakes of the account harness:
 *   1. the registry broker's capture job (apps/registry/recovery.c) over the
 *      ACCOUNTS wire ops of the real account service (REGISTRY role), the
 *      machine CRB and an archive of every profile root -> SYSTEM.CRS;
 *   2. the installation is damaged (accounts, profiles, configuration);
 *   3. Setup's offline run (sr_offline_restore) on the confirmed disk;
 *   4. the next start: the broker's ScanReg restore and the account
 *      service's first-start import (recovery_boot.c), logon closed until
 *      it finishes. argv[1]: an empty scratch directory. */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "fake.h"
#include "wire.h"
#include "../../../apps/registry/recovery.h"
#include "../../../apps/registry/broker.h"
#include "../../../apps/sysrecovery/recovery_set.h"
#include "../../../apps/sysrecovery/recovery.h"
#include <ciuki/devices.h>
#include <ciuki/sha256.h>

int ciuki_devices(struct ciuki_devices_info *d) { (void)d; errno = ENOSYS; return -1; }
extern unsigned rename_noreplace_refusals;   /* tests/host/rename_noreplace.c */
static const char *base;
static struct acct_service service;
static struct fake f;
static void put(const char *rel, const char *text)
{
    char path[1024], dir[1024]; snprintf(path, sizeof(path), "%s%s", base, rel); snprintf(dir, sizeof(dir), "%s", path);
    for (char *q = dir + strlen(base) + 1; *q; q++) if (*q == '/') { *q = 0; mkdir(dir, 0700); *q = '/'; }
    FILE *fp = fopen(path, "wb"); assert(fp); fputs(text, fp); assert(!fclose(fp));
}
static int same(const char *rel, const char *text)
{
    char path[1024], got[256] = {0}; snprintf(path, sizeof(path), "%s%s", base, rel);
    FILE *fp = fopen(path, "rb"); if (!fp) return 0;
    size_t n = fread(got, 1, sizeof(got) - 1, fp); fclose(fp);
    return n == strlen(text) && !memcmp(got, text, n);
}
static int exists(const char *rel) { char path[1024]; struct stat st; snprintf(path, sizeof(path), "%s%s", base, rel); return !stat(path, &st); }
/* The kernel-routed ACCOUNTS exchange, as __ciuki_account_rpc returns it. */
static unsigned rpcs;
static int rpc(void *c, uint32_t op, const void *in, uint32_t n, void *out, uint32_t cap, uint32_t *used)
{
    (void)c; rpcs++;
    uint8_t body[32]; assert(n == sizeof(body)); memcpy(body, in, n);
    struct acct_response r;
    int e = acct_submit_body(&service, 5, 2, op, body, n, service.db.generation, 0, &r);
    if (!e) { assert(acct_work(&service, &r) == 1); e = r.error; }
    if (e) return -e;
    uint8_t reply[300]; size_t m = 0;
    if (acct_reply_body(2, op, &r, reply, sizeof(reply), &m) || m > cap) return EPIPE;
    if (m) memcpy(out, reply, m);
    *used = (uint32_t)m;
    return 0;
}
static int entropy(void *c, void *out, size_t n)
{ (void)c; static uint8_t next = 0x40; uint8_t *p = out; for (size_t i = 0; i < n; i++) p[i] = ++next; return 0; }
static int management(unsigned op, uint32_t uid, const char *name, const char *password)
{
    struct acct_request q; struct acct_response r;
    fake_request(&q, op, service.db.generation, uid, name, password);
    if (op == ACCT_CREATE) { q.flags = ACCT_ENABLED; q.groups = ACCT_STANDARD; }
    return fake_run(&service, 1, &q, &r);
}
static int find(const char *name)
{
    for (unsigned i = 0; i < service.db.count; i++) if (!strcmp(service.db.records[i].name, name)) return (int)i;
    return -1;
}
static void capture(struct rb_recovery *r, unsigned drive, int *result)
{
    struct rb_identity admin; memset(&admin, 0, sizeof(admin)); admin.uid = 1000; admin.group_count = 1; admin.groups[0] = 544;
    struct rb_identity user = admin; user.groups[0] = 545;
    uint8_t in[32] = {0}, out[64]; size_t used = 0; in[0] = 1; in[4] = (uint8_t)drive;
    assert(rb_recovery_exchange(r, &user, RB_RECOVERY_CAPTURE, in, 32, out, 64, &used) == -EPERM);
    assert(!rb_recovery_exchange(r, &admin, RB_RECOVERY_CAPTURE, in, 32, out, 64, &used) && used == 32);
    uint8_t status[32] = {0}; status[0] = 1;
    for (;;) {
        /* fx-w32fix round 4: this loop stands for the broker's service loop,
         * which gives the capture its registry copy (rb_background_step);
         * this broker holds no Win32 hive in memory, so the committed slot
         * file is read. */
        if (rb_recovery_wanted(r)) rb_recovery_copy(r, 0, 0, NULL, 0, 0);
        assert(!rb_recovery_exchange(r, &admin, RB_RECOVERY_STATUS, status, 32, out, 64, &used) && used == 64);
        uint32_t state = out[4];
        if (state != RB_RECOVERY_RUNNING) { *result = state == RB_RECOVERY_DONE ? 0 : (int32_t)(out[8] | out[9] << 8 | out[10] << 16 | (uint32_t)out[11] << 24); break; }
        struct timespec t = {0, 5000000}; nanosleep(&t, NULL);
    }
}
/* fx-sfix-r7 (review P0): every way the first-start import can be cut or
 * damaged ends with logon open again; nothing stays PENDING for good. */
static void put_bytes(const char *rel, const void *p, size_t n)
{
    char path[1024]; snprintf(path, sizeof(path), "%s%s", base, rel);
    FILE *fp = fopen(path, "wb"); assert(fp); assert(fwrite(p, 1, n, fp) == n); assert(!fclose(fp));
}
static void first_start_cuts(const struct sr_manifest *m)
{
    struct acct_recovery_report report; uint64_t g = service.db.generation;
    /* The old order wiped the streams before PENDING: a cut in between left
     * PENDING without streams, ENOENT was never abandoned. */
    assert(!sr_boot_pending_write(base, m) && sr_logon_blocked(base));
    assert(acct_recovery_boot(&service, base, &report) == -ENOENT && report.abandoned && report.damaged);
    assert(!sr_logon_blocked(base) && service.db.generation == g);
    /* Committed before the cut (UIDMAP holds the committed G): finished, the
     * missing profiles reported, never imported twice. */
    uint8_t map[56] = {0}; memcpy(map, "CIUKIUMP", 8); w32(map + 8, 1); w32(map + 12, 0); w64(map + 16, g);
    sha256(map, 24, map + 24); put_bytes("/System/Recovery/UIDMAP", map, sizeof(map));
    assert(!sr_boot_pending_write(base, m));
    assert(acct_recovery_boot(&service, base, &report) == 1 && report.profiles_failed && !report.abandoned);
    assert(!sr_logon_blocked(base) && !exists("/System/Recovery/UIDMAP") && service.db.generation == g);
    /* A damaged marker: abandoned and reported. */
    put("/System/Recovery/PENDING", "damaged marker");
    assert(sr_logon_blocked(base));
    assert(acct_recovery_boot(&service, base, &report) == -EILSEQ && report.damaged && report.abandoned);
    assert(!sr_logon_blocked(base) && service.db.generation == g);
    /* PENDING cleared, then a cut before the sweep: the next start removes
     * the leftovers; never while a Setup lease exists. */
    put("/System/Recovery/ACCOUNT.STM", "verifiers"); put("/System/Recovery/RESTORED", "marker");
    put("/System/Recovery/LEASE", "an interrupted Setup run");
    assert(acct_recovery_boot(&service, base, &report) == 0 && exists("/System/Recovery/ACCOUNT.STM"));
    char lease[1024]; snprintf(lease, sizeof(lease), "%s/System/Recovery/LEASE", base); assert(!unlink(lease));
    assert(acct_recovery_boot(&service, base, &report) == 0 && !exists("/System/Recovery/ACCOUNT.STM") &&
           !exists("/System/Recovery/RESTORED") && !sr_logon_blocked(base));
    puts("PASS fx-sfix-r7 first start: streams lost before PENDING abandoned, committed import finished without its streams, damaged marker abandoned, leftovers swept after PENDING but never under a lease");
}
int main(int argc, char **argv)
{
    assert(argc == 2); base = argv[1];
    /* The installation: accounts, profiles and configuration. */
    fake_init(&f); fake_boot(&f, &service);
    struct acct_request q; struct acct_response rr;
    fake_request(&q, ACCT_PASSWORD, service.db.generation, 1000, NULL, "newpass12"); assert(!fake_run(&service, 1, &q, &rr));
    assert(!management(ACCT_CREATE, 0, "Bob", "password1") && !management(ACCT_CREATE, 0, "Carol", "password1"));
    if (!f.owner_generation) f.owner_generation = 1;
    put("/Windows/Profiles/u000003e8/Documents/letter.txt", "CiukiUser's letter");
    put("/Windows/Profiles/u000003e9/Documents/notes.txt", "Bob original notes");
    put("/Windows/Profiles/u000003ea/Documents/diary.txt", "Carol diary");
    put("/system/BOOT.CFG", "safe=0 serial=1\n");
    put("/system/settings/desktop.cfg", "wallpaper=Ciuki\n");
    put("/mnt/f/README.TXT", "removable drive");
    put("/System/Security/.placeholder", "");   /* the system volume's SYSTEM-only tree */
    put("/System/SysBckup/.placeholder", "");   /* Registry Checker's SYSTEM-only backups */
    /* fx-sfix-r7: the harness refuses rename onto an existing file, as CiukiOS. */
    put("/probe.a", "a"); put("/probe.b", "b");
    { char a[1024], b[1024]; snprintf(a, sizeof(a), "%s/probe.a", base); snprintf(b, sizeof(b), "%s/probe.b", base);
      assert(rename(a, b) == -1 && errno == EEXIST); unlink(a); unlink(b); }
    f.peers[5].subject.uid = 0; f.peers[5].subject.role = ACCT_ROLE_REGISTRY;
    f.peers[5].subject.group_count = 1; f.peers[5].subject.groups[0] = 544;
    /* 1. Backup asks the broker for a System Recovery set. fx-sfix-r7 (review
     * P1): the set holds every verifier and profile, so a removable drive
     * (F:, shared transport that every user reads) is refused; the set goes
     * to the system volume's SYSTEM-only Registry Checker folder. */
    struct rb_recovery r; memset(&r, 0, sizeof(r));
    r.root = base; r.rpc = rpc; r.entropy = entropy;
    assert(!rb_recovery_init(&r));
    {
        struct rb_identity admin; memset(&admin, 0, sizeof(admin)); admin.uid = 1000; admin.group_count = 1; admin.groups[0] = 544;
        uint8_t in[32] = {0}, out[64]; size_t used = 0; in[0] = 1; in[4] = 5;
        assert(rb_recovery_exchange(&r, &admin, RB_RECOVERY_CAPTURE, in, 32, out, 64, &used) == -EACCES && !rpcs);
        assert(!exists("/mnt/f/CIUKIREC"));
    }
    int result = 1; capture(&r, 2, &result);
    if (result) fprintf(stderr, "capture result %d rpcs %u barrier %llu\n", result, rpcs, (unsigned long long)service.recovery_barrier);
    assert(!result && rpcs >= 4 && !service.recovery_barrier && !service.recovery.account);
    assert(exists(SR_SET_PATH) && !exists("/CIUKIREC") && !exists("/System/Recovery/capture.spl"));
    /* 2. Damage after the backup. */
    fake_request(&q, ACCT_PASSWORD, service.db.generation, 1001, NULL, "laterpass1"); assert(!fake_run(&service, 1, &q, &rr));
    assert(!management(ACCT_DELETE, 1002, NULL, NULL) && !management(ACCT_CREATE, 0, "Dave", "password1"));
    put("/Windows/Profiles/u000003e9/Documents/notes.txt", "Bob damaged");
    char path[1024]; snprintf(path, sizeof(path), "%s/Windows/Profiles/u000003e8/Documents/letter.txt", base); assert(!unlink(path));
    put("/system/BOOT.CFG", "safe=1 damaged\n");
    uint64_t before = service.db.generation;
    /* 3. Setup's System Recovery on the confirmed installation. */
    struct sr_offline_job *job = calloc(1, sizeof(*job)); assert(job);
    snprintf(job->set_path, sizeof(job->set_path), "%s" SR_SET_PATH, base);
    snprintf(job->root, sizeof(job->root), "%s", base);
    job->volume = 1234;
    struct sr_set_file set; struct sr_source src;
    assert(!sr_set_open(&set, job->set_path, &src) && !sr_manifest_digest(&set.manifest, job->confirmed));
    assert(set.manifest.identity.source_volume == 1234 && set.manifest.identity.account_generation < before);
    sr_set_close(&set);
    assert(!sr_logon_blocked(base));
    /* fx-sfix-r7 (review P1): another installation (another SID) is refused
     * before anything is written. */
    memcpy(job->sid, service.db.sid, sizeof(job->sid)); job->sid[2] ^= 1;
    assert(sr_offline_restore(job) == -EXDEV && !sr_logon_blocked(base) && !exists("/System/Recovery/LEASE"));
    memcpy(job->sid, service.db.sid, sizeof(job->sid));
    assert(sr_offline_restore(job) == 1);
    assert(sr_logon_blocked(base) && !exists("/System/Recovery/LEASE") && exists("/System/Recovery/PENDING"));
    assert(service.db.generation == before);              /* nothing imported offline */
    /* 4. The next start: the broker restores the registry before any use,
     * the account service imports before any logon. */
    char applied[16]; assert(!rc_apply_pending(base, applied) && !strcmp(applied, job->crb));
    assert(same("/system/BOOT.CFG", "safe=0 serial=1\n"));
    struct acct_recovery_report report;
    assert(acct_recovery_boot(&service, base, &report) == 1 && report.imported == 5 && report.moved == 1 && report.files);
    assert(!sr_logon_blocked(base) && !exists("/System/Recovery/ACCOUNT.STM") && !exists("/System/Recovery/UIDMAP"));
    assert(!exists("/System/Recovery/RESTORED") && !exists("/System/Recovery/FILES.CBK"));   /* fx-sfix-r7 */
    int bob = find("Bob"), carol = find("Carol");
    assert(bob >= 0 && carol >= 0 && find("Dave") < 0);
    assert(acct_verify(&service.db.records[bob], "laterpass1"));          /* no older password revived */
    uint32_t carol_uid = service.db.records[carol].uid; assert(carol_uid > 1003);
    assert(same("/Windows/Profiles/u000003e9/Documents/notes.txt", "Bob original notes"));
    assert(same("/Windows/Profiles/u000003e8/Documents/letter.txt", "CiukiUser's letter"));
    char moved[128]; snprintf(moved, sizeof(moved), "/Windows/Profiles/u%08x/Documents/diary.txt", carol_uid);
    assert(same(moved, "Carol diary"));
    /* The import is not repeated at a later start. */
    assert(acct_recovery_boot(&service, base, &report) == 0 && !report.pending);
    /* Damaged streams can never be imported: abandoned before any commit,
     * so logon opens again and the accounts are unchanged. */
    uint64_t now_generation = service.db.generation;
    assert(!sr_set_open(&set, job->set_path, &src)); struct sr_manifest m = set.manifest; sr_set_close(&set);
    assert(!sr_boot_pending_write(base, &m));
    put("/System/Recovery/ACCOUNT.STM", "not the captured accounts");
    put("/System/Recovery/OWNER.STM", "not the captured owners");
    assert(sr_logon_blocked(base));
    assert(acct_recovery_boot(&service, base, &report) == -EILSEQ && report.abandoned);
    assert(!sr_logon_blocked(base) && service.db.generation == now_generation && !exists("/System/Recovery/ACCOUNT.STM"));
    first_start_cuts(&m);
    /* A second capture works once the first has finished (no stale barrier)
     * and replaces the first set although rename never replaces a file. */
    char set_path[1024]; snprintf(set_path, sizeof(set_path), "%s" SR_SET_PATH, base);
    struct stat first; assert(!stat(set_path, &first));
    unsigned refusals = rename_noreplace_refusals;
    capture(&r, 2, &result);
    assert(!result && exists(SR_SET_PATH) && rename_noreplace_refusals == refusals);
    assert(!sr_set_open(&set, set_path, &src) && set.manifest.identity.transaction != m.identity.transaction); sr_set_close(&set);
    rb_recovery_destroy(&r);
    free(job);
    acct_service_close(&service); fake_destroy(&f);
    puts("PASS System Recovery end to end: broker capture over the REGISTRY ACCOUNTS link, damage, Setup offline restore, next-start ScanReg restore and account/profile import with the uid map, logon closed until done, no older password revived, not repeated, damaged streams abandoned without a commit");
    return 0;
}
