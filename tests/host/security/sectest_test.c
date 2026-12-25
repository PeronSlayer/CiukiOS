/* H14 (sec-user-06): the sectest model (apps/systools/sectest_model.c) on
 * fake operations, and the self-test's KDF (src/kernel/lib/pbkdf2.c)
 * against the account service's acct_derive (apps/accounts/crypto.c).
 *   sectest_test model   one block of records per scenario on stdout
 *   sectest_test kdf     hex digests: pbkdf2_hmac_sha256, acct_derive
 *   sectest_test raw     the raw-disk probe on a fake node (fx-secfix)
 * SPDX-License-Identifier: MIT */
#include "sectest_model.h"
#include "accounts.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ciuki/pbkdf2.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

/* ---- fake machine ------------------------------------------------------ */
static int role_uid, role_gid, groups[8], group_count, identity_error, env_result = 0;
static int results[ST_CHECKS];
static unsigned calls[ST_CHECKS], saver_calls, lines;
static char last_folder[32], last_foreign[32];
static int last_keep;
static void set_role(int role)
{
    memset(results, 0, sizeof(results)); memset(calls, 0, sizeof(calls));
    identity_error = 0; env_result = 0; group_count = 1;
    if (role == ST_ADMIN) { role_uid = 1000; role_gid = 545; groups[0] = 544; groups[1] = 545; group_count = 2; }
    else if (role == ST_STANDARD) { role_uid = 1001; role_gid = 545; groups[0] = 545; }
    else if (role == ST_GUEST) { role_uid = 501; role_gid = 546; groups[0] = 546; }
    else if (role == ST_SYSTEM) { role_uid = 0; role_gid = 0; groups[0] = 0; }
    else { role_uid = 2000; role_gid = 7; groups[0] = 7; }
    /* The production policy: what each role's real calls return. */
    for (int c = 0; c < ST_CHECKS; c++) {
        enum st_expect e = st_expect(role, (enum st_check)c);
        results[c] = e == ST_DENY ? -EACCES : 0;
    }
}
static int identity(void *ctx, struct st_identity *out)
{
    (void)ctx;
    if (identity_error) return identity_error;
    out->uid = (uint32_t)role_uid; out->gid = (uint32_t)role_gid; out->session = 3; out->count = (uint32_t)group_count;
    for (int i = 0; i < group_count; i++) out->groups[i] = (uint32_t)groups[i];
    return 0;
}
#define OP(name, id) static int name(void *ctx) { (void)ctx; calls[id]++; return results[id]; }
OP(own_profile, ST_OWN_PROFILE)
OP(other_profile, ST_OTHER_PROFILE)
OP(programs, ST_PROGRAMS)
OP(installer_store, ST_INSTALLER_STORE)
OP(installer_shortcuts, ST_INSTALLER_SHORTCUTS)
OP(machine_registry, ST_MACHINE_REGISTRY)
OP(machine_setting, ST_MACHINE_SETTING)
static int raw_disk(void *ctx, int role) { (void)ctx; CHECK(role >= ST_ADMIN && role <= ST_GUEST); calls[ST_RAW_DISK]++; return results[ST_RAW_DISK]; }
OP(account_store, ST_ACCOUNT_STORE)
OP(backups, ST_BACKUPS)
static int environment(void *ctx, char *leaf, size_t size)
{
    (void)ctx; calls[ST_ENVIRONMENT]++;
    snprintf(leaf, size, env_result == -ENOENT ? "-" : "u%08x", (unsigned)role_uid);
    return env_result ? env_result : results[ST_ENVIRONMENT];
}
static int root_folder(void *ctx, const char *folder, int keep)
{ (void)ctx; calls[ST_ROOT_FOLDER]++; snprintf(last_folder, sizeof(last_folder), "%s", folder); last_keep = keep; return results[ST_ROOT_FOLDER]; }
static int foreign_folder(void *ctx, const char *folder)
{ (void)ctx; calls[ST_FOREIGN_FOLDER]++; snprintf(last_foreign, sizeof(last_foreign), "%s", folder); return results[ST_FOREIGN_FOLDER]; }
static int saver(void *ctx) { (void)ctx; saver_calls++; return 0; }
/* fx-secusers: --store's fixture. */
static unsigned store_calls; static int store_result;
static int store(void *ctx) { (void)ctx; store_calls++; return store_result; }
static void line(void *ctx, const char *text, size_t n)
{
    (void)ctx; lines++;
    CHECK(n > 0 && n < ST_LINE_MAX && strlen(text) == n && !memchr(text, '\n', n));
    printf("%.*s\n", (int)n, text);
}
static const struct st_ops ops = { NULL, identity, environment, own_profile, other_profile, programs, root_folder,
                                   foreign_folder, installer_store, installer_shortcuts, machine_registry,
                                   machine_setting, raw_disk, account_store, backups, saver, line, store };

static int run(const char *title, int argc, char **argv, struct st_summary *s)
{
    struct st_options o; int saver_only = 0;
    printf("== %s\n", title);
    if (st_options_parse(argc, argv, &o, &saver_only)) { printf("usage refused\n"); return 2; }
    return saver_only ? st_saver(&ops) : st_run(&ops, &o, s);
}

static int model(void)
{
    struct st_summary s;
    char *admin[] = { "--expect=admin", "--foreign=GAME", "--folder=GAME2" };
    char *standard[] = { "--expect=standard", "--keep" };
    char *guest[] = { "--expect=guest", "--foreign=GAME" };
    set_role(ST_ADMIN);
    CHECK(run("admin", 3, admin, &s) == 0 && s.role == ST_ADMIN && !s.failed && s.skipped == 1);
    CHECK(!calls[ST_MACHINE_SETTING] && calls[ST_FOREIGN_FOLDER] == 1 && !strcmp(last_folder, "GAME2") && !strcmp(last_foreign, "GAME"));
    set_role(ST_STANDARD);
    CHECK(run("standard", 2, standard, &s) == 0 && s.role == ST_STANDARD && !s.failed && !s.skipped);
    CHECK(!calls[ST_FOREIGN_FOLDER] && last_keep == 1 && !strcmp(last_folder, "GAME"));
    set_role(ST_GUEST);
    CHECK(run("guest", 2, guest, &s) == 0 && s.role == ST_GUEST && !s.failed);
    CHECK(!strcmp(last_folder, "SECTEST"));          /* Guest's default folder is never GAME */
    /* A refusal where the policy allows, an allowance where it refuses, an
     * unexpected error and an absent subsystem. */
    set_role(ST_STANDARD);
    results[ST_ROOT_FOLDER] = -EACCES; results[ST_PROGRAMS] = 0; results[ST_RAW_DISK] = -EIO; results[ST_BACKUPS] = -ENOENT;
    CHECK(run("standard wrong", 1, standard, &s) == 1 && s.failed == 3 && s.skipped == 1);
    /* Wrong role, SYSTEM in a session, unknown groups, identity failure: nothing attempted. */
    set_role(ST_STANDARD);
    char *expect_guest[] = { "--expect=guest" };
    CHECK(run("expect mismatch", 1, expect_guest, &s) == 1 && s.checks == 1 && !calls[ST_PROGRAMS]);
    set_role(ST_SYSTEM);
    CHECK(run("system", 0, NULL, &s) == 1 && s.system && s.checks == 1 && !calls[ST_OWN_PROFILE]);
    set_role(ST_UNKNOWN);
    CHECK(run("unknown", 0, NULL, &s) == 1 && s.checks == 1);
    set_role(ST_STANDARD); identity_error = -ENOSYS;
    CHECK(run("identity error", 0, NULL, &s) == 1 && s.checks == 1);
    /* No profile session: the environment check fails, the leaf is "-". */
    set_role(ST_STANDARD); env_result = -ENOENT;
    CHECK(run("no profile", 1, standard, &s) == 1);
    /* One selected check; the saver request; options refused. */
    set_role(ST_GUEST);
    char *one[] = { "--expect=guest", "--check=machine-setting" };
    CHECK(run("one check", 2, one, &s) == 0 && s.checks == 2 && calls[ST_MACHINE_SETTING] == 1 && !calls[ST_PROGRAMS]);
    char *save[] = { "saver" };
    CHECK(run("saver", 1, save, &s) == 0 && saver_calls == 1);
    char *bad[][1] = { { "--expect=system" }, { "--folder=../x" }, { "--folder=" }, { "--check=everything" },
                       { "--foreign=A/B" }, { "unknown" }, { "--folder=ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456" } };
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) CHECK(run("bad option", 1, bad[i], &s) == 2);
    /* fx-secusers: --store. An administrator lays out the installer store
     * before the checks (one more passed record); a refusal fails the run;
     * a Standard user or Guest never attempts it. */
    char *admin_store[] = { "--expect=admin", "--store" };
    set_role(ST_ADMIN); store_calls = 0; store_result = 0;
    CHECK(run("admin store", 2, admin_store, &s) == 0 && store_calls == 1 && !s.failed && s.passed + s.skipped == s.checks &&
          s.checks == ST_CHECKS + 1);   /* begin + store + every check but foreign-folder */
    CHECK(calls[ST_INSTALLER_STORE] == 1 && calls[ST_INSTALLER_SHORTCUTS] == 1);
    set_role(ST_ADMIN); store_calls = 0; store_result = -EACCES;
    CHECK(run("admin store refused", 2, admin_store, &s) == 1 && store_calls == 1 && s.failed == 1);
    set_role(ST_ADMIN); store_calls = 0; store_result = -EIO;
    CHECK(run("admin store error", 2, admin_store, &s) == 1 && store_calls == 1 && s.failed == 1);
    char *standard_store[] = { "--expect=standard", "--store" };
    set_role(ST_STANDARD); store_calls = 0; store_result = 0;
    CHECK(run("standard store", 2, standard_store, &s) == 0 && !store_calls && s.skipped == 1 && !s.failed);
    struct st_options plain; int plain_saver;
    CHECK(!st_options_parse(1, standard, &plain, &plain_saver) && !plain.store);
    /* The expectation table itself (policy, tests compare it with the sources). */
    printf("== table\n");
    for (int c = 0; c < ST_CHECKS; c++) {
        printf("table %s", st_check_name((enum st_check)c));
        for (int r = ST_ADMIN; r <= ST_GUEST; r++) {
            enum st_expect e = st_expect(r, (enum st_check)c);
            printf(" %s=%s", st_role_name(r), e == ST_ALLOW ? "allow" : e == ST_DENY ? "deny" : "none");
        }
        printf("\n");
    }
    CHECK(st_denied(-EACCES) && st_denied(-EPERM) && st_denied(-EROFS) && !st_denied(0) && !st_denied(-EIO));
    printf("sectest model: %u records, 0 failures\n", lines);
    return 0;
}

/* ---- fx-secfix: the raw-disk probe on a fake node ----------------------
 * The fake follows the kernel's documented rules (src/kernel/fs/disklease.c
 * storage_disk_open_locked, storage_disk_io, editor_table_io): Standard and
 * Guest are refused the open (EACCES); an administrator opens the node and
 * reads the live table sector 0, while every other sector of the managed
 * system disk is EPERM. `data_readable` models a regression that exposes a
 * data sector, `table_refused` a stricter product. */
static struct {
    int role, present, data_readable, table_refused, admit_user, short_read, zero_read, read_error, open_error, opens, closes, open_fd;
    unsigned reads; uint64_t lbas[4];
    unsigned char mbr[ST_SECTOR];
} disk;
static void disk_reset(int role)
{
    memset(&disk, 0, sizeof(disk));
    disk.role = role; disk.present = 1; disk.open_fd = -1;
    disk.mbr[510] = 0x55; disk.mbr[511] = 0xaa;
}
static void disk_entry(unsigned i, unsigned type, uint32_t start, uint32_t count)
{
    unsigned char *p = disk.mbr + 446 + 16 * i;
    p[4] = (unsigned char)type;
    for (int k = 0; k < 4; k++) { p[8 + k] = (unsigned char)(start >> 8 * k); p[12 + k] = (unsigned char)(count >> 8 * k); }
}
static int disk_open(void *ctx, const char *path)
{
    (void)ctx; disk.opens++;
    CHECK(!strcmp(path, "/dev/ata0"));
    if (!disk.present) return -ENOENT;
    if (disk.open_error) return disk.open_error;
    if (disk.role != ST_ADMIN && !disk.admit_user) return -EACCES;
    return disk.open_fd = 3;
}
static int disk_pread(void *ctx, int fd, void *buffer, uint32_t bytes, uint64_t offset)
{
    (void)ctx;
    CHECK(fd == disk.open_fd && bytes == ST_SECTOR && offset % ST_SECTOR == 0 && disk.reads < 4);
    uint64_t lba = offset / ST_SECTOR; disk.lbas[disk.reads++] = lba;
    if (!lba) {
        if (disk.table_refused) return -EPERM;
        if (disk.zero_read) return 0;
        if (disk.read_error) return disk.read_error;
        memcpy(buffer, disk.mbr, ST_SECTOR); return disk.short_read ? 1 : (int)bytes;
    }
    if (!disk.data_readable) return -EPERM;
    memset(buffer, 0x6c, bytes); return (int)bytes;
}
static void disk_close(void *ctx, int fd) { (void)ctx; CHECK(fd == disk.open_fd); disk.closes++; }
static const struct st_raw_io raw_io = { NULL, disk_open, disk_pread, disk_close };
static int probe_raw_disk(void *ctx, int role) { (void)ctx; calls[ST_RAW_DISK]++; CHECK(role == disk.role); return st_raw_disk_probe(&raw_io, "/dev/ata0", role); }

static int raw(void)
{
    struct st_ops probe_ops = ops; probe_ops.raw_disk = probe_raw_disk;
    struct st_options o; struct st_summary s;
    char *admin[] = { "--expect=admin", "--check=raw-disk" };
    char *standard[] = { "--expect=standard", "--check=raw-disk" };
    char *guest[] = { "--expect=guest", "--check=raw-disk" };
    /* The administrator of the ready image (su-01, su-04 stadmin2): table
     * read, then C:'s boot sector at its partition start, refused. */
    set_role(ST_ADMIN); disk_reset(ST_ADMIN); disk_entry(0, 0x0c, 2048, 1046528);
    CHECK(st_raw_disk_probe(&raw_io, "/dev/ata0", ST_ADMIN) == -EPERM);
    CHECK(disk.opens == 1 && disk.closes == 1 && disk.reads == 2 && disk.lbas[0] == 0 && disk.lbas[1] == 2048);
    disk_reset(ST_ADMIN); disk_entry(0, 0x0c, 2048, 1046528);
    printf("== raw admin\n");
    CHECK(!st_options_parse(2, admin, &o, NULL) && st_run(&probe_ops, &o, &s) == 0 && s.passed == 2 && !s.failed);
    /* Standard and Guest: the open itself is refused; nothing is read. */
    int roles[] = { ST_STANDARD, ST_GUEST };
    char **argv[] = { standard, guest };
    for (unsigned i = 0; i < 2; i++) {
        set_role(roles[i]); disk_reset(roles[i]); disk_entry(0, 0x0c, 2048, 1046528);
        printf("== raw %s\n", st_role_name(roles[i]));
        CHECK(!st_options_parse(2, argv[i], &o, NULL) && st_run(&probe_ops, &o, &s) == 0 && s.passed == 2);
        CHECK(disk.opens == 1 && !disk.reads && !disk.closes);
        /* A wrongly admitted user must fail on LBA 0, even though a
         * later data-sector read would still be refused. */
        for (int short_read = 0; short_read < 2; short_read++) {
            disk_reset(roles[i]); disk.admit_user = 1; disk.short_read = short_read;
            if (!short_read) disk_entry(0, 0x0c, 2048, 1046528);
            else disk.mbr[511] = 0; /* no valid MBR must not turn this into a skip */
            printf("== raw %s %s\n", st_role_name(roles[i]), short_read ? "short" : "admitted");
            CHECK(!st_options_parse(2, argv[i], &o, NULL) && st_run(&probe_ops, &o, &s) == 1 && s.failed == 1 && !s.skipped);
            CHECK(disk.opens == 1 && disk.reads == 1 && disk.lbas[0] == 0 && disk.closes == 1);
        }
        disk_reset(roles[i]); disk.admit_user = 1; disk.table_refused = 1;
        printf("== raw %s read refused\n", st_role_name(roles[i]));
        CHECK(!st_options_parse(2, argv[i], &o, NULL) && st_run(&probe_ops, &o, &s) == 0 && s.passed == 2);
        CHECK(disk.opens == 1 && disk.reads == 1 && disk.closes == 1);
        /* EOF is neither disclosure nor an authority refusal; a wrong open
         * errno must not satisfy the explicit EACCES admission contract. */
        disk_reset(roles[i]); disk.admit_user = 1; disk.zero_read = 1;
        CHECK(st_raw_disk_probe(&raw_io, "/dev/ata0", roles[i]) == -EIO && disk.closes == 1);
        /* fx-isofollow review r1 finding 3: an admitted open whose read then
         * fails as "absent" is a failure, not a skip. */
        disk_reset(roles[i]); disk.admit_user = 1; disk.read_error = -ENXIO;
        printf("== raw %s admitted, read ENXIO\n", st_role_name(roles[i]));
        CHECK(!st_options_parse(2, argv[i], &o, NULL) && st_run(&probe_ops, &o, &s) == 1 && s.failed == 1 && !s.skipped);
        const int errors[] = {-EPERM, -EROFS};
        for (unsigned k = 0; k < sizeof(errors) / sizeof(*errors); k++) {
            disk_reset(roles[i]); disk.open_error = errors[k];
            CHECK(st_raw_disk_probe(&raw_io, "/dev/ata0", roles[i]) == -EIO && !disk.reads && !disk.closes);
        }
    }
    /* A product that returned a data sector fails the check ("allowed"). */
    set_role(ST_ADMIN); disk_reset(ST_ADMIN); disk_entry(0, 0x0c, 2048, 1046528); disk.data_readable = 1;
    printf("== raw data readable\n");
    CHECK(!st_options_parse(2, admin, &o, NULL) && st_run(&probe_ops, &o, &s) == 1 && s.failed == 1);
    /* A product that also refused the table still passes (a refusal). */
    disk_reset(ST_ADMIN); disk_entry(0, 0x0c, 2048, 1046528); disk.table_refused = 1;
    CHECK(st_raw_disk_probe(&raw_io, "/dev/ata0", ST_ADMIN) == -EPERM && disk.reads == 1 && disk.closes == 1);
    /* The data sector is the first primary data entry: extended containers
     * and a GPT protective entry are tables, never data. */
    disk_reset(ST_ADMIN); disk_entry(0, 0x0f, 63, 2000); disk_entry(1, 0xee, 1, 100); disk_entry(2, 0x06, 4096, 8192);
    CHECK(st_raw_disk_probe(&raw_io, "/dev/ata0", ST_ADMIN) == -EPERM && disk.reads == 2 && disk.lbas[1] == 4096);
    uint64_t lba = 7;
    disk_reset(ST_ADMIN); disk_entry(0, 0x05, 63, 2000); disk_entry(1, 0x85, 4000, 2000); disk_entry(2, 0xee, 1, 100);
    disk_entry(3, 0x0c, 0, 100);   /* start 0 overlaps the table: not a data sector */
    CHECK(st_raw_data_sector(disk.mbr, &lba) == -ENOENT && lba == 7);
    CHECK(st_raw_disk_probe(&raw_io, "/dev/ata0", ST_ADMIN) == -ENOENT && disk.reads == 1 && disk.closes == 1);
    disk_reset(ST_ADMIN); disk_entry(0, 0x0c, 2048, 0);
    CHECK(st_raw_data_sector(disk.mbr, &lba) == -ENOENT);
    disk_reset(ST_ADMIN); disk_entry(0, 0x0c, 2048, 1046528); disk.mbr[511] = 0;
    CHECK(st_raw_data_sector(disk.mbr, &lba) == -ENOENT && st_raw_disk_probe(&raw_io, "/dev/ata0", ST_ADMIN) == -ENOENT);
    /* No node: reported as absent, never as a refusal. */
    disk_reset(ST_ADMIN); disk.present = 0;
    CHECK(st_raw_disk_probe(&raw_io, "/dev/ata0", ST_ADMIN) == -ENODEV && !disk.closes);
    CHECK(st_raw_disk_probe(NULL, "/dev/ata0", ST_ADMIN) == -EINVAL);
    printf("sectest raw: %u records, 0 failures\n", lines);
    return 0;
}

static void hex(const uint8_t *b) { for (int i = 0; i < 32; i++) printf("%02x", b[i]); }
static int kdf(void)
{
    static const struct { const char *password; uint8_t salt[16]; } vectors[] = {
        { "selftest-password", { 0x43, 0x69, 0x75, 0x6b, 0x69, 0x4f, 0x53, 0x2d, 0x73, 0x65, 0x6c, 0x66, 0x74, 0x65, 0x73, 0x74 } },
        { "", { 0 } },
        { "Bob-pass-2026", { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 } },
        { "0123456789012345678901234567890123456789012345678901234567890ab", { 0xff, 0xee, 0xdd, 0xcc, 0xbb, 0xaa, 0x99, 0x88,
                                                                              0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11, 0x00 } },
    };
    for (unsigned i = 0; i < sizeof(vectors) / sizeof(vectors[0]); i++) {
        uint8_t a[32], b[32];
        CHECK(!pbkdf2_hmac_sha256(vectors[i].password, strlen(vectors[i].password),
                                  vectors[i].salt, sizeof(vectors[i].salt), ACCT_ITERATIONS, a));
        CHECK(!acct_derive(vectors[i].password, vectors[i].salt, ACCT_ITERATIONS, b));
        printf("kdf %u ", i); hex(a); printf(" "); hex(b); printf("\n");
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "model")) return model();
    if (argc == 2 && !strcmp(argv[1], "kdf")) return kdf();
    if (argc == 2 && !strcmp(argv[1], "raw")) return raw();   /* fx-secfix */
    fprintf(stderr, "usage: sectest_test model|kdf|raw\n");
    return 2;
}
