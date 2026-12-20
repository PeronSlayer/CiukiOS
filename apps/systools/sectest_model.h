/* sec-user-06: /System/tests/sectest, the runtime security probe of the
 * acceptance (tests/suites/acc-t23.json) and security (sec-users.json)
 * suites. It runs as whoever starts it (from Run, in that user's session),
 * attempts each operation through the production entry point (kernel VFS,
 * SYSTEM registry broker, call-99 SYSTEM services, raw disk node) and writes
 * one record per check on its console, which the kernel copies to the serial
 * port as "[console] sectest ..." (proc/devnodes.c device_write). It never
 * elevates, never writes outside what the check itself creates and removes,
 * and prints no secret. The model is host-tested
 * (tests/host/security/test_runner_contract.py); sectest_main.c binds it to
 * the real calls. Expectations: docs/design/user-security-contract.md,
 * section 10.1 (SU-04/05/06) and the lead decisions M-Q7, K-Q1, K-Q4.
 * SPDX-License-Identifier: MIT */
#ifndef SECTEST_MODEL_H
#define SECTEST_MODEL_H
#include <stddef.h>
#include <stdint.h>

enum st_role { ST_SYSTEM, ST_ADMIN, ST_STANDARD, ST_GUEST, ST_UNKNOWN, ST_ROLES };
enum st_check {
    ST_ENVIRONMENT, ST_OWN_PROFILE, ST_OTHER_PROFILE, ST_PROGRAMS, ST_ROOT_FOLDER, ST_FOREIGN_FOLDER,
    ST_INSTALLER_STORE, ST_INSTALLER_SHORTCUTS, ST_MACHINE_REGISTRY, ST_MACHINE_SETTING, ST_RAW_DISK,
    ST_ACCOUNT_STORE, ST_BACKUPS, ST_CHECKS
};
/* Expectation of one check for one role. */
enum st_expect { ST_DENY = 0, ST_ALLOW = 1, ST_NOT_ATTEMPTED = 2 };

#define ST_GROUPS_MAX 8u
#define ST_LINE_MAX 200u
#define ST_FOLDER_MAX 31u
#define ST_PROFILE_LEAF 41u /* allocated login plus the optional uid suffix */

struct st_identity {
    uint32_t uid, gid, session, count;
    uint32_t groups[ST_GROUPS_MAX];
};
/* Every operation returns 0 when it was carried out (and undone, where the
 * check created something) or a negative errno. A check that cannot be tried
 * on this machine returns ST_ABSENT (-ENOENT/-ENODEV/-ENXIO are reported as
 * the reason, never as a refusal). */
struct st_ops {
    void *ctx;
    int (*identity)(void *, struct st_identity *);
    /* The session's committed profile root (USERPROFILE) and its leaf
     * (the account's folder name in the native layout, /CiukiOS/Users/<name>,
     * fx-layout-l5; u%08x in the legacy one) in leaf; 0 when TMPDIR and HOME
     * lie inside it, -EINVAL when one does not, -ENOENT without a profile
     * (sec-user-05 A1-10). */
    int (*environment)(void *, char *leaf, size_t);
    int (*own_profile)(void *);
    /* Open another account's profile root for listing; -ENOENT: there is none. */
    int (*other_profile)(void *);
    int (*programs)(void *);
    /* mkdir /<folder>, a file in it, then remove both unless keep. */
    int (*root_folder)(void *, const char *folder, int keep);
    /* A file in an existing root folder another account created (M-Q7:
     * the creator and administrators write, other users read). */
    int (*foreign_folder)(void *, const char *folder);
    /* A DLL beside the protected installer and a file in its presentation
     * folder (A1-5: /Programs/Installers, /Documents/Desktop/...). */
    int (*installer_store)(void *);
    int (*installer_shortcuts)(void *);
    int (*machine_registry)(void *);
    int (*machine_setting)(void *);
    int (*raw_disk)(void *, int role);
    int (*account_store)(void *);
    int (*backups)(void *);
    /* SC_SCREENSAVE through the screen policy (G10), as any program of the
     * session may ask (Windows WM_SYSCOMMAND SC_SCREENSAVE). */
    int (*saver)(void *);
    /* One whole record, without its newline. */
    void (*line)(void *, const char *, size_t);
    /* fx-secusers: --store, an administrator's preparation before the
     * checks: the installer store and its presentation folder exist (an
     * existing folder is kept, nothing else is written); 0 or -errno. The
     * canonical image ships no bundled installer since fx-cdfit, so without
     * it installer-store and installer-shortcuts find nothing to protect
     * (verdict=skip reason=absent, sec-users su-04 run e7195ee7). Last
     * member: older positional initializers that stop at line stay valid. */
    int (*store)(void *);
};
struct st_options {
    int expect;            /* enum st_role, or -1: report the role only */
    const char *folder;    /* root folder name; NULL: GAME (SECTEST for Guest) */
    const char *foreign;   /* another account's root folder: foreign-folder runs */
    int keep;              /* keep the root folder (a later account checks it) */
    unsigned mask;         /* checks to run (1u << enum st_check); 0: all */
    int store;             /* fx-secusers: --store (administrators only, st_ops.store) */
};
struct st_summary { unsigned checks, passed, failed, skipped; int role, system; };

const char *st_role_name(int role);
int st_role_parse(const char *name);              /* -1 unknown */
int st_role_of(const struct st_identity *);
const char *st_check_name(enum st_check);
int st_check_parse(const char *name);             /* -1 unknown */
enum st_expect st_expect(int role, enum st_check);
/* Refusals the policy produces: EACCES, EPERM and EROFS. */
int st_denied(int result);
/* Parses argv (after the program name); 0, or -1 with a usage record.
 * fx-secusers: --store prepares the installer store fixture (st_ops.store)
 * after the begin record and before the checks, as one more record:
 *   sectest store expect=allow result=%d verdict=pass|fail[ reason=...]
 * For a Standard user or Guest it is not attempted (the policy refuses the
 * store to them, which the checks themselves prove):
 *   sectest store expect=none result=0 verdict=skip reason=not_attempted_for_<role> */
int st_options_parse(int argc, char **argv, struct st_options *, int *saver);
/* The whole run: begin record, one record per check, end record. Returns
 * 0 when every attempted check met its expectation. */
int st_run(const struct st_ops *, const struct st_options *, struct st_summary *);
int st_saver(const struct st_ops *);

/* fx-secfix: the raw-disk check (st_ops.raw_disk) through the authority a
 * read actually meets. Since fx-diskmgmt an administrator may open a raw
 * node and read its live MBR/EBR table sectors (Disk Management, FDISK);
 * every data sector of the managed system disk stays refused (K-Q4,
 * src/kernel/fs/disklease.c storage_disk_io and editor_table_io).
 * Standard and Guest are refused the open itself (EACCES). A plain read()
 * of a raw node is ESPIPE before any authority check
 * (src/kernel/proc/syscalls_file.c disk_byte_io), so it proves nothing.
 * The probe opens the node read-only, reads sector 0 (a refusal there is
 * the result). Standard and Guest fail as soon as any bytes are returned;
 * only an administrator then reads the first sector of the first primary data
 * partition, a volume boot sector, never a table: 0 when that data sector
 * was returned, its negative errno otherwise, -ENOENT without a data
 * partition and -ENODEV without the node. It never writes. */
struct st_raw_io {
    void *ctx;
    int (*open)(void *, const char *path);   /* read-only: a descriptor or -errno */
    int (*pread)(void *, int fd, void *buffer, uint32_t bytes, uint64_t offset);   /* bytes or -errno */
    void (*close)(void *, int fd);
};
#define ST_SECTOR 512u
/* The first primary partition entry that holds data (not empty, not an
 * extended container 05h/0Fh/85h, not a GPT protective EEh): 0 and its
 * first LBA, or -ENOENT (no 55AAh signature or no such entry). */
int st_raw_data_sector(const unsigned char mbr[ST_SECTOR], uint64_t *lba);
int st_raw_disk_probe(const struct st_raw_io *, const char *path, int role);
#endif
