/* Private ST-14 service interfaces, not an SDK or syscall ABI.
 * Trusted bindings come from SYSTEM/Setup, never request function pointers.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_RECOVERY_SET_H
#define CIUKI_RECOVERY_SET_H
#include <stdint.h>
#include <stddef.h>

#define SR_PARTS 4u
#define SR_CHUNK 32768u
enum sr_part { SR_REGISTRY, SR_ACCOUNTS, SR_OWNERS, SR_FILES };
struct sr_identity {
    uint64_t transaction;
    uint64_t source_volume;
    uint64_t account_generation;
    uint64_t owner_generation;
    uint32_t sid[3];
};
struct sr_stream {
    uint64_t bytes;
    uint64_t generation;
    uint8_t digest[32];
};
struct sr_manifest {
    struct sr_identity identity;
    struct sr_stream stream[SR_PARTS];
};
/* Immutable, retained source. read returns exactly n bytes or -errno;
 * validate checks the live retained source/media lease before every read.
 * ACCOUNT and OWNER capture must be held at the manifest generations while
 * REGISTRY and FILES snapshots are taken. No password verifier is exposed
 * through the ordinary Backup/Files client. */
struct sr_source {
    void *ctx;
    int (*validate)(void *, const struct sr_identity *);
    int (*read)(void *, unsigned part, uint64_t offset, void *, unsigned n);
};
/* SYSTEM capture broker: freeze retains a coherent ACCOUNT/OWNER generation
 * barrier and allocates a nonreused transaction. snapshot returns an
 * immutable stream lease while that barrier is held (also capture every
 * profile's registry/files, not just the active user's hive). FILES may be
 * an existing broker-owned verified archive spool with matching ownership
 * generation; no filesystem COW/snapshot provider is presumed. close/thaw
 * always release owned resources even after caller revocation. */
struct sr_capture_ops {
    void *ctx;
    int (*authorize)(void *, uintptr_t auth);
    int (*freeze)(void *, uintptr_t auth, struct sr_identity *, uintptr_t *barrier);
    int (*snapshot)(void *, uintptr_t barrier, unsigned part, struct sr_stream *, uintptr_t *lease);
    int (*thaw)(void *, uintptr_t barrier);
    int (*validate)(void *, uintptr_t lease, const struct sr_identity *, unsigned part);
    int (*read)(void *, uintptr_t lease, uint64_t offset, void *, unsigned n);
    void (*close)(void *, uintptr_t lease);
};
struct sr_capture {
    struct sr_capture_ops ops;
    struct sr_manifest manifest;
    uintptr_t auth;
    uintptr_t barrier;
    uintptr_t lease[SR_PARTS];
};
int sr_capture_begin(struct sr_capture *, const struct sr_capture_ops *, uintptr_t auth);
int sr_capture_end(struct sr_capture *);
int sr_capture_source(struct sr_capture *, struct sr_source *);

/* All callbacks return 0 or -errno, except decision_status (0 none, 1 commit).
 * admit authenticates a retained Setup service in offline recovery mode,
 * checks the confirmed source and the destination disk identity, excludes
 * mounted/live/pagefile/log users, and acquires the exclusive write lease.
 * authorize revalidates that retained subject AND destination lease.
 * prepare/stage/seal only write unpublished staging objects. On any failure,
 * abort must remove even a partly prepared part; repeated abort is safe.
 * decide writes and flushes the commit intent (manifest digest + disk
 * identity + transaction) BEFORE any apply. An error is an uncertain write:
 * retain the lease and query decision_status; never assume it did not land.
 * Source generations are provenance, never target allocation watermarks.
 * Native ACCOUNT/OWNER prepare reserves one new G above both target high
 * watermarks and every imported uid, binds all profiles to the destination
 * volume/locators and retains the full SID/volume/G request digest (security
 * contract 3.5). Abort/restore must never lower G or next_uid. SHA-256 alone
 * is not offline authentication.
 * apply and publish must be idempotent across a restart. publish validates
 * ACCOUNT/OWNER generation correspondence and all files, flushes everything,
 * then publishes the volume/boot marker. Ordinary logon remains blocked
 * until then. A recovery bootstrap reconstructs this record from the intent.
 * release is called only after a proved abort or a successful publication. */
struct sr_restore_ops {
    void *ctx;
    int (*admit)(void *, uintptr_t auth, const struct sr_manifest *, uintptr_t *lease);
    int (*authorize)(void *, uintptr_t auth, uintptr_t lease);
    int (*prepare)(void *, uintptr_t lease, unsigned part, const struct sr_stream *);
    int (*stage)(void *, uintptr_t lease, unsigned part, uint64_t, const void *, unsigned);
    int (*seal)(void *, uintptr_t lease, unsigned part, const uint8_t digest[32]);
    int (*abort)(void *, uintptr_t lease, unsigned part);
    int (*decide)(void *, uintptr_t lease, const struct sr_manifest *);
    int (*decision_status)(void *, uintptr_t lease, const struct sr_manifest *);
    int (*apply)(void *, uintptr_t lease, unsigned part, const struct sr_manifest *);
    int (*publish)(void *, uintptr_t lease, const struct sr_manifest *);
    void (*release)(void *, uintptr_t lease);
};
enum sr_phase { SR_EMPTY, SR_STAGING, SR_ABORTING, SR_DECIDING, SR_COMMITTED,
                SR_COMPLETE, SR_ABORTED };
struct sr_restore {
    struct sr_restore_ops ops;
    struct sr_manifest manifest;
    uintptr_t auth;
    uintptr_t lease;
    enum sr_phase phase;
    unsigned prepared;
    unsigned applied;
    int error;
};
int sr_manifest_valid(const struct sr_manifest *);
int sr_verify(const struct sr_manifest *, const struct sr_source *);
int sr_restore_start(struct sr_restore *, const struct sr_restore_ops *, uintptr_t auth,
                     const struct sr_manifest *, const struct sr_source *);
/* Retry owned abort, uncertain commit, application or publication. Never
 * retries a failed source capture or silently upgrades online authority. */
int sr_restore_resume(struct sr_restore *);

/* Reconstruct a coordinator after a restart (recovery bootstrap): admit
 * resumes the surviving lease of the same transaction; a durable commit
 * intent finishes application/publication (completed parts are not
 * repeated), its proved absence aborts every staged part. */
int sr_restore_recover(struct sr_restore *, const struct sr_restore_ops *, uintptr_t auth,
                       const struct sr_manifest *);

/* ---- fx-bc-st2 production bindings (recovery_store.c) ------------------
 * Persistent manifest: 288 bytes, explicit little-endian, SHA-256 sealed:
 * magic "CIUKIRSM", u32 version 1 @8, u32 bytes 288 @12, u64 transaction @16,
 * u64 source volume @24, u64 account G @32, u64 owner G @40, u32 SID[3] @48,
 * u32 parts 4 @60, 4 x {u64 bytes, u64 generation, digest[32]} @64,
 * SHA-256 of bytes 0..255 @256. */
#define SR_MANIFEST_BYTES 288u
#define SR_INTENT_BYTES (32u + SR_MANIFEST_BYTES + 32u)
#define SR_PATH 512u
int sr_manifest_encode(const struct sr_manifest *, uint8_t out[SR_MANIFEST_BYTES]);
int sr_manifest_decode(struct sr_manifest *, const uint8_t in[SR_MANIFEST_BYTES]);
int sr_manifest_digest(const struct sr_manifest *, uint8_t digest[32]);
/* Recovery-set file (.crs): manifest, then REGISTRY, ACCOUNT, OWNER, FILES.
 * write: exclusive temp beside path, fsync, rename; a stream that no longer
 * matches its manifest digest is EILSEQ and the previous set survives. */
int sr_set_write(const char *path, const struct sr_manifest *, const struct sr_source *);
struct sr_set_file { int fd; uint64_t size, inode, device; struct sr_manifest manifest; };
int sr_set_open(struct sr_set_file *, const char *path, struct sr_source *);
void sr_set_close(struct sr_set_file *);
/* Setup offline recovery. recovery_subject: auth is Setup's retained subject
 * started in offline recovery mode (never an installed session). volume: the
 * destination identity read from the disk. exclusive: no live mount, paging
 * file, disk log or other owner. fault: host fault injection, NULL native. */
struct sr_setup_platform {
    void *ctx;
    int (*recovery_subject)(void *, uintptr_t auth);
    int (*volume)(void *, uint64_t *);
    int (*exclusive)(void *);
    int (*fault)(void *, const char *step);
};
/* Participants install one verified staged part (idempotent) and publish:
 * REGISTRY through Registry Checker's restore at the next start, ACCOUNT/OWNER
 * through acct_recovery_import, FILES through the archive engine. */
struct sr_participant {
    void *ctx;
    int (*apply)(void *, unsigned part, const char *staged, const struct sr_manifest *);
    int (*publish)(void *, const struct sr_manifest *);
};
struct sr_setup {
    char root[256];
    uint64_t confirmed_volume, transaction;
    uint8_t confirmed_set[32], digest[32];
    uint64_t staged[SR_PARTS];
    struct sr_setup_platform platform;
    struct sr_participant participant;
    int leased, aborted, published;
};
int sr_setup_init(struct sr_setup *, const char *root, uint64_t confirmed_volume, const uint8_t set_digest[32],
                  const struct sr_setup_platform *, const struct sr_participant *);
void sr_setup_ops(struct sr_setup *, struct sr_restore_ops *);
/* 0 none, 1 decided (finish), 2 undecided (abort); transaction and manifest. */
int sr_setup_pending(const char *root, uint64_t *transaction, struct sr_manifest *);
/* 1 while a recovery lease or a pending first-start import exists (the
 * volume is closed to ordinary logon). */
int sr_logon_blocked(const char *root);
/* The first normal start finishes System Recovery: Setup leaves the verified
 * ACCOUNT, OWNER and FILES streams at SR_ACCOUNT_STREAM, SR_OWNER_STREAM,
 * SR_FILES_STREAM and the sealed marker (manifest + transaction); the
 * account service imports them before admitting a logon, then clears it. */
#define SR_BOOT_PENDING "/System/Recovery/PENDING"
/* fx-sfix-r7 (review P1): the one place a recovery set is written, on the
 * installation's own system volume, in the SYSTEM-only Registry Checker
 * backup folder (kernel security_policy.c: /System/SysBckup is
 * POLICY_SECRET; every other volume and folder is readable by every user,
 * removable FAT is writable by Users, and the set holds the PBKDF2
 * verifiers and every profile). */
#define SR_SET_PATH "/System/SysBckup/SYSTEM.CRS"
#define SR_SET_DOS "\\System\\SysBckup\\SYSTEM.CRS"
#define SR_ACCOUNT_STREAM "ACCOUNT.STM"
#define SR_OWNER_STREAM "OWNER.STM"
#define SR_FILES_STREAM "FILES.CBK"
#define SR_UID_MAP "/System/Recovery/UIDMAP"
int sr_boot_pending_write(const char *root, const struct sr_manifest *);
int sr_boot_pending_read(const char *root, struct sr_manifest *);   /* 1 found, 0 none, -errno */
int sr_boot_pending_clear(const char *root);
/* fx-sfix-r7: with no lease and no PENDING, wipe and remove what a finished
 * (or abandoned) first-start import left: the streams, UIDMAP and the
 * RESTORED marker. Returns the count removed, -EBUSY while a lease or
 * PENDING exists. */
int sr_boot_sweep(const char *root);
/* Give the unfinished import up: PENDING removed first, then the sweep. */
int sr_boot_abandon(const char *root);
int sr_install_stream(const char *root, const char *staged, const char *name, const struct sr_stream *);
int sr_stream_check(const char *path, const struct sr_stream *);

/* The offline System Recovery run (recovery_offline.c) of the Setup rescue
 * console: start from a confirmed set, or finish/abort an interrupted run.
 * root: the installation's native root; volume: its identity. Returns 1
 * restored (finished at the next start), 2 interrupted run aborted, -errno. */
struct sr_offline_job {
    char set_path[SR_PATH], root[SR_PATH];
    uint64_t volume, transaction;
    /* fx-sfix-r7 (review P1): the destination installation's SID (its
     * machine.sid). A set made on another installation is refused (-EXDEV):
     * the account import matches accounts by uid, so it would give the
     * destination's uid-1001 account another installation's name and
     * profile with its own password. */
    uint32_t sid[3];
    uint8_t confirmed[32];
    char crb[16];
    int resumed;
    void *ctx;
    int (*fault)(void *, const char *);      /* host tests only */
    int (*exclusive)(void *);                /* NULL: the Setup boot owns every disk */
    struct sr_setup setup;
    struct sr_restore restore;
};
int sr_offline_restore(struct sr_offline_job *);

/* Capture broker binding (recovery_capture.c), hosted by the SYSTEM registry
 * broker. sr_account_copy mirrors the account service's capture record
 * (apps/accounts acct_recovery_capture); the ACCOUNT bytes carry verifiers
 * and never leave the SYSTEM services except inside a recovery set. */
struct sr_account_copy {
    uint64_t barrier, account_generation, owner_generation, volume;
    uint32_t sid[3];
    uint8_t *account, *owner;
    size_t account_bytes, owner_bytes;
};
struct sr_capture_providers {
    void *ctx;
    int (*authorize)(void *, uintptr_t auth);        /* retained administrator */
    int (*entropy)(void *, void *, size_t);           /* nonreused transaction */
    int (*account_freeze)(void *, struct sr_account_copy *);
    int (*account_held)(void *, const struct sr_account_copy *);
    int (*account_thaw)(void *, struct sr_account_copy *);
    void (*account_release)(void *, struct sr_account_copy *);
    int (*registry)(void *, uint8_t **, size_t *);    /* malloc-owned machine CRB */
    int (*files)(void *, const char *spool);          /* archive of every profile root */
};
struct sr_broker {
    struct sr_capture_providers p;
    struct sr_account_copy account;
    uint8_t *registry;
    size_t registry_bytes;
    uint64_t transaction, spool_bytes, spool_inode, spool_device;
    int spool_fd, frozen, account_open;
    unsigned leases;
    char spool[SR_PATH];
};
int sr_broker_init(struct sr_broker *, const struct sr_capture_providers *, const char *spool);
void sr_broker_ops(struct sr_broker *, struct sr_capture_ops *);
void sr_broker_close(struct sr_broker *);

/* Sequential media service boundary. A retained lease pins the device and
 * medium generation. record returns a complete record or a filemark/EOM;
 * these are distinct from a zero-byte successful record. exchange is a
 * service-authorized handoff to the requested set + next cartridge, never
 * an arbitrary same-letter replacement. No callback retires active DMA. */
enum sr_record_status { SR_RECORD, SR_FILEMARK, SR_END_MEDIA };
struct sr_media_identity {
    uint8_t set[16];
    uint32_t cartridge;
    uint64_t device;
    uint64_t generation;
};
struct sr_media_ops {
    void *ctx;
    int (*validate)(void *, uintptr_t lease, const struct sr_media_identity *);
    int (*record)(void *, uintptr_t lease, int write, void *, unsigned cap,
                  unsigned *bytes, enum sr_record_status *);
    int (*filemark)(void *, uintptr_t lease);
    int (*rewind)(void *, uintptr_t lease);
    int (*position)(void *, uintptr_t lease, uint64_t *file, uint64_t *record);
    int (*exchange)(void *, uintptr_t lease, const struct sr_media_identity *,
                    struct sr_media_identity *, uintptr_t *new_lease);
    void (*release)(void *, uintptr_t lease);
};
struct sr_media {
    struct sr_media_ops ops;
    struct sr_media_identity identity;
    uintptr_t lease;
    int failed;
};
int sr_media_record(struct sr_media *, int write, void *, unsigned cap,
                    unsigned *bytes, enum sr_record_status *);
int sr_media_next(struct sr_media *);
int sr_media_filemark(struct sr_media *);
int sr_media_rewind(struct sr_media *);
int sr_media_position(struct sr_media *, uint64_t *file, uint64_t *record);
void sr_media_close(struct sr_media *);
#endif
