/* Private revision-1 move journal of the native layout migration.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NATIVE_LAYOUT_H
#define CIUKI_NATIVE_LAYOUT_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

uint64_t nl_get64(const uint8_t *);
static inline void nl_put64(void *v, uint64_t x)
{
    uint8_t *p=v;
    for (unsigned i=0;i<8;i++) p[i]=(uint8_t)(x>>(8*i));
}

/* Storage records of the move journal /System/Update/NLAY. */
#define NL_INTENT_BYTES 65536u
#define NL_PATCH_BYTES 1120u
#define NL_PATCH_MAX 56u
#define NL_LOG_MAX 4096u
#define NL_MARKER_PATH "/System/Update/NATIVE.LAY"
struct fat_volume;
struct fat_entry;
struct blkdev;
struct nl_fat;
enum nl_file { NL_SELECT0, NL_SELECT1, NL_CHECK0, NL_CHECK1,
    NL_INTENT0, NL_INTENT1, NL_LOG0, NL_LOG1 };
enum nl_storage_kind { NL_SELECTOR, NL_CHECKPOINT, NL_INTENT };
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
    uint8_t bridge_sha256[32], recovery_sha256[32]; /* run identity digest, run record digest */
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
};
struct nl_journal {
    struct nl_io io;
    uint8_t selector[512], checkpoint[512];
    unsigned selector_slot, checkpoint_slot;
    bool opened, poisoned, pinned;
};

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
/* Unfenced, before a relocation that met -FS_EILSEQ: frees long-name slots without an entry. */
int fat_layout_orphans(struct fat_volume *,uint32_t directory,unsigned *freed);
int fat_layout_capacity_inverse(struct fat_volume *,const uint8_t *forward,uint8_t *out);
int fat_layout_validate(struct fat_volume *,const uint8_t *intent);
void fat_layout_refresh(struct fat_volume *); /* exclusive clean raw-IO boundary */
/* Exact file-sector mapping for the preallocated, pinned journal adapter. */
int fat_layout_file_sector(struct fat_volume *,const struct fat_entry *,uint32_t,uint64_t *);
int fat_layout_files_check(struct fat_volume *,const struct fat_entry *files);
struct nl_extent { uint64_t lba; uint32_t sector, count; }; /* file sector index -> physical run */
int fat_layout_file_extents(struct fat_volume *,const struct fat_entry *,struct nl_extent *,unsigned capacity,unsigned *count);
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
/* The executor alternates raw journal work (fenced: every ordinary reader and
 * mutator is refused) with ordinary FAT operations (open). Fencing requires a
 * committed, clean cache; opening restores the state found at bind. */
int nl_fat_fence(struct nl_fat *,bool fenced);
void nl_fat_unbind(struct nl_fat *); /* releases the adapter's extent maps; the volume is left as it is */
#endif
