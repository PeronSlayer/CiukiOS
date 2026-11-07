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
