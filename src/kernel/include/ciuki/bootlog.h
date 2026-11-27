/* Bounded RAM producer; VFS work only from ordinary task context.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_BOOTLOG_H
#define CIUKI_BOOTLOG_H
#include "folder_path.h"
#include "ckm_export.h"   /* fx-kmod K2: CKM_EXPORT, any include path */
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
/* f0-56: three boot logs of 2.75 MiB (8.25 MiB, >= the 8 MiB the T23 trial
 * needs) share the budget, including cluster rounding. Before f0-56 each was
 * 320 KiB (960 KiB in all), which held ~1,975 of the 13,588 lines of a 12
 * minute boot. (fx-t31-ui first raised each to 5.5 MiB; the lead's review
 * kept 2.75 MiB and rate-limited the stall dumps below instead.) */
#define BOOTLOG_BUDGET (9u * 1024u * 1024u)
#define BOOTLOG_LIMIT (2816u * 1024u)
#define BOOTLOG_PROTECTED (128u * 1024u)
#define BOOTLOG_RING (BOOTLOG_LIMIT - BOOTLOG_PROTECTED)
#define BOOTLOG_RAM 65536u
#define BOOTLOG_BATCH 32768u
#define BOOTLOG_HIGH_WATER (BOOTLOG_RAM * 3u / 4u)
#define BOOTLOG_DRAIN_MS 1000u
#define BOOTLOG_TURN_MS 10u
#define BOOTLOG_TURN_BLOCKS 4u
#define BOOTLOG_RECORD_BYTES 256u
#define BOOTLOG_RECORDS (BOOTLOG_RAM / BOOTLOG_RECORD_BYTES)
#define BOOTLOG_METADATA_MS 5000u
/* Periodic statistics: at most LINES per window overall and KIND_LINES per
 * kind (e.g. "cpu/task"); the rest is summarized by one line per window. The
 * last STATISTIC_RESERVE free RAM slots are kept for protected records. */
#define BOOTLOG_BUDGET_WINDOW_MS 2000u
#define BOOTLOG_BUDGET_LINES 40u
#define BOOTLOG_BUDGET_KIND_LINES 8u
/* fx-t31-ui review: a stall dump prints one `[cpu] task=` line per task
 * (about 70 on a trial desktop); the 8-per-kind cut kept 8 (img31c lost
 * 2,084 lines). The first BOOTLOG_DUMP_FULL windows that exceed the budget,
 * then at most one window a minute, take the dump limits instead, so a
 * one-hour trial keeps complete dumps without wrapping a 2.75 MiB log. */
#define BOOTLOG_DUMP_LINES 160u
#define BOOTLOG_DUMP_KIND_LINES 80u
#define BOOTLOG_DUMP_FULL 8u
#define BOOTLOG_DUMP_INTERVAL_MS 60000u
#define BOOTLOG_STATISTIC_RESERVE 32u
/* fx-folderids: the three boot logs are leaves of the LOGS folder (ID 64),
 * placed by bootlog_path (ciuki/folder_path.h): C:/CiukiOS/System/Logs/BOOT.LOG
 * on a native layout, C:/System/Logs/BOOT.LOG otherwise. */
#define BOOTLOG_LEAF "BOOT.LOG"
#define BOOTLOG_PREVIOUS_LEAF "BOOT1.LOG"
#define BOOTLOG_OLDEST_LEAF "BOOT2.LOG"
#define BOOTLOG_PATH_BYTES 48u
/* fx-t23logs D2 (lead decision 2026-11-22): the boot log covers the whole
 * boot. Trial upd12n boot 58 kept 0-2 and 40-46 minutes of a 46-minute
 * session: each wrap cut BOOT.LOG back to its 128 KiB prefix (rotations=2).
 * BOOT.LOG keeps the prefix and the boot's first lap; the ring then goes on
 * in segment files BOOT.L01..BOOT.L<max> (BOOT1.Lnn, BOOT2.Lnn for the two
 * earlier boots, renamed with their BOOT.LOG at activation). Each segment
 * starts with "[bootlog] segment seq=<n> ms=<uptime>" and holds whole
 * records; when the segments are all used the oldest is dropped and its
 * name reused. At most BOOTLOG_SEGMENTS per boot (2.75 + 12 x 2.625 =
 * 34.25 MiB, about five hours at the 7-8 MB/h boot 58 wrote with the DOS
 * perf banks every 5 s, more without them), and the three kept boots'
 * segments take at most 1/BOOTLOG_SEGMENT_SHARE of the free space found at
 * activation; below one segment's share the single-file wrap stays. The RAM
 * footprint is unchanged (no per-segment buffer). ciuki-logs boot, boot1
 * and boot2 print BOOT.LOG and its segments in order. */
#define BOOTLOG_SEGMENT BOOTLOG_RING
#define BOOTLOG_SEGMENTS 12u
#define BOOTLOG_SEGMENT_SHARE 8u
/* fx-folderids round 2: one rule for BOOT.LOG and its segments. The segment
 * names are leaves of the same LOGS folder (bootlog_segment_leaf, then
 * bootlog_path): C:/CiukiOS/System/Logs/BOOT1.L07 on a native layout,
 * C:/System/Logs/BOOT1.L07 otherwise. */
#define BOOTLOG_SEGMENT_LEAF_BYTES 10u
#define BOOTLOG_SYNC_TIMEOUT_MS 2000u
/* Mount-crash's runner deadline is 300 seconds, including the cut workload. */
#define BOOTLOG_PAUSE_MAX_MS 300000u
static inline bool bootlog_path(char out[BOOTLOG_PATH_BYTES], const char *leaf)
{ return folder_path(out, BOOTLOG_PATH_BYTES, "C:", FOLDER_ID_LOGS, leaf); }
/* "BOOT.L07", "BOOT1.L07", "BOOT2.L07" (8.3): boot 0 is this boot, 1 and 2
 * the earlier ones; index 1..BOOTLOG_SEGMENTS. false for anything else. */
static inline bool bootlog_segment_leaf(char out[BOOTLOG_SEGMENT_LEAF_BYTES], unsigned boot, unsigned index)
{
    static const char *const bases[3] = {"BOOT", "BOOT1", "BOOT2"};
    unsigned o = 0;
    out[0] = 0;
    if (boot > 2 || !index || index > 99) return false;
    for (const char *base = bases[boot]; *base; base++) out[o++] = *base;
    out[o++] = '.'; out[o++] = 'L';
    out[o++] = (char)('0' + index / 10 % 10); out[o++] = (char)('0' + index % 10); out[o] = 0;
    return true;
}
static inline bool bootlog_segment_path(char out[BOOTLOG_PATH_BYTES], unsigned boot, unsigned index)
{
    char leaf[BOOTLOG_SEGMENT_LEAF_BYTES];
    if (!bootlog_segment_leaf(leaf, boot, index)) { out[0] = 0; return false; }
    return bootlog_path(out, leaf);
}
struct vfs;
struct block_cache;
struct bootlog_stats {
    uint32_t size, queued, dropped, rotations, qualification_sequence, first_write_sequence;
    uint64_t storage_calls, writes, captured;
    int error;
    bool active;
    uint32_t boot_size, boot_queued, ring_queued;
    uint64_t metadata_writes, bytes_written;
    /* Loss is bytes (legacy dropped), plus evicted/refused publication slices. */
    uint32_t dropped_protected, dropped_verbose;
    uint32_t records_dropped_protected, records_dropped_verbose;
    /* f0-56: involuntary loss of budgeted statistics (queue pressure), and the
     * deliberate per-window suppression, which is not part of `dropped`. */
    uint32_t dropped_statistic, records_dropped_statistic;
    uint32_t budget_dropped_lines, budget_windows;
    /* fx-t23logs D2: segments opened this boot (the current one's sequence),
     * names reused (oldest dropped), the per-boot maximum chosen at
     * activation (0: single-file wrap) and the first segment error. */
    uint32_t segments, segment_reuses, segment_max;
    int segment_error;
};
/* No allocation, no VFS, no logging. Ordinary output only; never call from
 * kputs_raw/rec_emit_panicsafe/panic. May collect before storage_init. */
void bootlog_capture(const char *, size_t);
/* Periodic summaries bypass the protected prefix, including before mount. */
void bootlog_capture_ring(const char *, size_t);
/* Droppable diagnostics never occupy the immutable boot prefix. */
void bootlog_capture_verbose(const char *, size_t);
int bootlog_activate(struct vfs *, bool qualified, uint32_t sequence);
/* Bind only the active sink's writer, in task context. No I/O; requests
 * made before binding are notified too. The cache lives until log shutdown. */
void bootlog_bind_writer(struct vfs *, struct block_cache *);
int bootlog_drain(void); /* storage task: bounded device-paced turn */
bool bootlog_due(uint32_t now); /* RAM only; includes pending metadata/sync */
/* Single-owner, non-nesting drain exclusion; capture continues unchanged.
 * RAM only. -EBUSY means a drain/shutdown or another pause owns the sink;
 * success guarantees no in-flight drain. 0 or >MAX durations are invalid.
 * due/drain/shutdown automatically release an expired pause (clock wrap safe).
 * The owner must resume on every returning path, with no VFS locks held
 * while retrying acquisition. */
int bootlog_pause_drain(uint32_t timeout_ms);
void bootlog_resume_drain(void);
/* Thread context, with no storage or USB reservation held. Request a captured
 * byte watermark from the storage task and wait with cancellation/deadline;
 * the caller never performs disk I/O. queued includes a pending commit token. */
CKM_EXPORT int bootlog_sync(bool (*cancel)(void *), void (*pause)(void *), void *);
/* Request the current watermark without waiting or doing VFS work. Returns
 * -EAGAIN while durability is unconfirmed (also when no sink is active).
 * A pending request still receives an eventual storage-task commit. */
int bootlog_try_sync(void);
/* EBUSY: sink still owned, no shutdown change. Other errors: sink retired;
 * the original diagnostic error remains available through snapshot. */
int bootlog_shutdown(void);
CKM_EXPORT void bootlog_snapshot(struct bootlog_stats *);
/* Read-only report snapshot. At most 4096 pending bytes, oldest first; no
 * allocation, VFS or producer changes. Position is the current disk write
 * point (ring-aware), not the preallocated file's physical end. */
bool bootlog_report_snapshot(uint32_t *position, uint32_t *dropped,
                             char *pending, size_t capacity, size_t *length);
void bootlog_reset(void); /* quiescent, detached only; host reboot fixture */
/* fx-testerlogs: Startup menu 2 "Logged (start with diagnostic logging)"
 * (boot_info.h cbi_diagnostic_logging: the verbose producers are on). Every
 * admitted record latches an immediate drain (no 10 s statistic coalescing),
 * so the most verbose records reach the disk before a hang; eviction keeps
 * its classes (under saturation the oldest diagnostics go first, the newest
 * stay). Sizes stay bounded by the RAM queue, the ring and its segments. */
void bootlog_set_diagnostic(bool on);
bool bootlog_diagnostic(void);
#endif
