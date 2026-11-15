/* Private revision-1 metadata readers. No installed selector or public setter.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NATIVE_LAYOUT_H
#define CIUKI_NATIVE_LAYOUT_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum nl_kind { NL_ALIAS, NL_ALLOCATION, NL_TABLE, NL_POLICY, NL_PROJECTION, NL_BUNDLE, NL_KINDS };
enum nl_blob_id { NL_ACCOUNTS, NL_OWNERS, NL_ALIASES, NL_ALLOCATIONS, NL_POLICIES, NL_PROJECTIONS, NL_BLOBS };
struct nl_identity {
    uint64_t sequence;
    uint64_t volume;
    uint64_t transaction;
    uint64_t generation;
};
struct nl_blob { const uint8_t *data; size_t bytes; };
struct nl_record {
    struct nl_identity identity;
    enum nl_kind kind;
    const uint8_t *data;
};
struct nl_table {
    struct nl_record header;
    enum nl_kind kind;
    uint32_t count;
    const uint8_t *records;
};
struct nl_bundle {
    struct nl_record header;
    struct nl_blob blobs[NL_BLOBS];
    struct nl_table tables[4];
};
struct nl_allocation {
    struct nl_identity identity;
    uint32_t uid;
    uint32_t state;
    uint64_t owner_key;
    uint64_t owner_generation;
    uint64_t account_generation;
    uint32_t sid[3];
    char login[32];
    char folder[41];
    uint8_t short_name[11];
    char root[64];
    char old_root[64];
    uint8_t account_sha256[32];
};
/* Views borrow sealed immutable storage. Caller retains it under the namespace
 * generation lock for their entire lifetime, including lookup. Outputs are
 * published only on success. Missing records are errors, never implicit OLD. */
uint32_t nl_u32(const void *);
uint64_t nl_u64(const void *);
void nl_put32(void *, uint32_t);
/* Shared byte encoder: both independent reader/journal test harnesses use it. */
static inline void nl_put64(void *v, uint64_t x)
{
    uint8_t *p=v;
    for (unsigned i=0;i<8;i++) p[i]=(uint8_t)(x>>(8*i));
}
bool nl_zero(const void *, size_t);
bool nl_padded(const void *, size_t);
bool nl_text_equal(const char *,const char *);
bool nl_text_has(const char *,const char *);
bool nl_path(const char *, size_t capacity, bool empty);
bool nl_login(const char *, size_t capacity);
bool nl_folder_name(const char *, size_t capacity);
bool nl_short_name(const uint8_t[11]);
void nl_short_spelling(const uint8_t[11],char[13]);
bool nl_native_root(const char[64]);
bool nl_legacy_root(const char[64]);
int nl_record_read(enum nl_kind, const void *, size_t, const struct nl_identity *, struct nl_record *);
int nl_record_build(enum nl_kind, const struct nl_identity *, const void *body, size_t body_bytes,
                    void *, size_t, size_t *);
int nl_allocation_read(const struct nl_record *, struct nl_allocation *);
int nl_allocation_encode(const struct nl_allocation *, void *, size_t, size_t *);
int nl_table_read(enum nl_kind, struct nl_blob, const struct nl_identity *, struct nl_table *);
int nl_table_record(const struct nl_table *, uint32_t, struct nl_record *);
int nl_bundle_read(struct nl_blob, const struct nl_blob[NL_BLOBS],
                   const struct nl_identity *, struct nl_bundle *);
int nl_allocation_find(const struct nl_bundle *, uint32_t uid, struct nl_allocation *);

/* Storage record kinds are separate from the metadata table kinds above. */
#define NL_INTENT_BYTES 65536u
#define NL_PATCH_BYTES 1120u
#define NL_PATCH_MAX 56u
#define NL_LOG_MAX 4096u
struct fat_volume;
struct fat_entry;
struct blkdev;
struct nl_fat;
enum nl_file { NL_SELECT0, NL_SELECT1, NL_CHECK0, NL_CHECK1,
    NL_INTENT0, NL_INTENT1, NL_LOG0, NL_LOG1 };
enum nl_storage_kind { NL_SELECTOR, NL_CHECKPOINT, NL_INTENT, NL_STORAGE_BUNDLE };
enum nl_state { NL_OLD=1, NL_BRIDGE_STAGED, NL_PREPARED, NL_MOVING,
    NL_METADATA_READY, NL_TRIAL_NEW, NL_CONFIRMED_NEW, NL_ROLLBACK_REQUESTED,
    NL_ROLLING_BACK, NL_FINALIZED };

/* All callbacks execute in an exclusive, drained maintenance reservation.
 * read/write address PREALLOCATED pinned files; they must never allocate,
 * rename or truncate. barrier includes the qualified device-cache flush.
 * proof validates retained identity, current chain, typed folder/path binding,
 * exact semantic masks and the OWNER destination lease. It MUST be usable
 * before orphan reclamation; ACCOUNT/OWNER normal services are not required.
 * pin(true) retains all source/destination/journal chains and slots. Failure
 * never releases them. pin(false) releases transient pins after a receipt;
 * inverse logs/destinations remain reserved until explicit finalization.
 */
struct nl_io {
    void *ctx;
    uint64_t volume, first_lba, sectors;
    unsigned log_capacity; /* preallocated records in EACH retained log */
    uint8_t bridge_sha256[32], recovery_sha256[32];
    int (*read)(void *,enum nl_file,uint64_t,void *,size_t);
    int (*write)(void *,enum nl_file,uint64_t,const void *,size_t);
    int (*barrier)(void *);
    int (*sector)(void *,bool,uint64_t,void *);
    int (*proof)(void *,const uint8_t *,bool); /* false before, true after */
    int (*pin)(void *,const uint8_t *,bool);
    /* Read exactly n from a sealed physical path, with exact file size.
     * bytes is the complete expected file size (not a read limit). */
    int (*blob)(void *,const char *,uint64_t,uint64_t,void *,size_t);
    int (*size)(void *,const char *,uint64_t *);
    /* Independent L1 ACCOUNT/OWNER generation/allocation agreement. */
    int (*metadata)(void *,const uint8_t bundle[4096]);
};
struct nl_journal {
    struct nl_io io;
    uint8_t selector[512], checkpoint[512];
    unsigned selector_slot, checkpoint_slot;
    bool opened, poisoned, pinned;
};

uint64_t nl_get64(const uint8_t *);
/* Explicit wire envelope, never native structure serialization. seal also
 * supplies the patch digest for CINT. Caller supplies zeroed unused bytes. */
int nl_seal(enum nl_storage_kind,uint8_t *,size_t);
int nl_validate(enum nl_storage_kind,const uint8_t *,size_t,uint64_t volume);
int nl_open(struct nl_journal *,const struct nl_io *);
int nl_replay(struct nl_journal *);
int nl_arm(struct nl_journal *,const uint8_t intent[NL_INTENT_BYTES]);
int nl_publish(struct nl_journal *,const uint8_t selector[512]);
int nl_checkpoint_publish(struct nl_journal *,const uint8_t checkpoint[512]);
int nl_admission(const struct nl_journal *,unsigned *layout);
/* A checkpoint/selector is never silently created for absent records. */

/* FAT's read-only preparation of relocation patches. No fat_rename call,
 * no destination allocation. ENOSPC requires a separate capacity operation.
 * out is a caller-owned zeroed 64 KiB buffer with its envelope identity,
 * OWNER key/lease/object proof and typed paths already supplied. */
int fat_layout_relocation(struct fat_volume *,const struct fat_entry *,
                          uint32_t target_parent,const char *name,uint8_t *out);
int fat_layout_capacity(struct fat_volume *,uint32_t directory,uint32_t free_cluster,uint8_t *out);
int fat_layout_capacity_inverse(struct fat_volume *,const uint8_t *forward,uint8_t *out);
int fat_layout_validate(struct fat_volume *,const uint8_t *intent);
void fat_layout_refresh(struct fat_volume *); /* exclusive clean raw-IO boundary */
/* Exact file-sector mapping for the preallocated, pinned journal adapter. */
int fat_layout_file_sector(struct fat_volume *,const struct fat_entry *,uint32_t,uint64_t *);
int fat_layout_files_check(struct fat_volume *,const struct fat_entry *files);
uint64_t fat_layout_base(const struct fat_volume *); /* physical LBA, UINT64_MAX on invalid view */
/* Geometry only for storage's gated wrapper; never changes its IO calldown. */
struct blkdev *fat_layout_backing_device(struct blkdev *) __attribute__((weak));
/* Production floor gate. Runs before FAT scans/reclaim, including header and
 * lazy mounts. A bridge coordinator may supply the private weak hook below;
 * absent qualification, ANY NLAY evidence withholds mount. */
int fat_layout_probe(struct fat_volume *);
int fat_layout_probe_step(struct fat_volume *,unsigned budget);
int native_layout_mount_recover(struct fat_volume *,uint32_t anchor) __attribute__((weak));

/* Adapter lifetime belongs to the bridge's exclusive volume reservation.
 * Its supplied records were resolved/ownership-proved before maintenance;
 * LOG sizes reserve the actual plan, never the maximum unconditionally.
 * Hooks are the credential/retained-object half from the bridge coordinator;
 * callbacks receive hooks.ctx, while data IO receives the adapter. */
int nl_fat_bind(struct nl_fat *,struct fat_volume *,const struct fat_entry *files,
                const struct nl_io *hooks,struct nl_io *out);
#endif
