/* NTFS write support on the independent ntfs_ro library (fx-bc-ntfsw).
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * The write engine shares the read parser's workspace and callbacks. It is
 * freestanding: no allocation, no private block cache, no global state. All
 * block writes go through the caller's write callback; the flush callback
 * marks the ordering points the power-loss policy relies on
 * (docs/validation/fx-bc-ntfsw.md): data and bitmap bytes are durable before
 * the record that references them, the dirty flag is durable before the
 * first mutation, and unmount clears it only after everything is durable.
 *
 * Policy (ntfs-3g and Linux ntfs3 model): a read-write mount refuses a volume
 * whose dirty flag is set, whose $LogFile needs replay or whose hibernation
 * file is active; ntfs_ro_mount then mounts it read-only with that reason
 * (fx-ntfsbeta round 2, libntfs-3g's read-only fallback). The first mutation sets the dirty flag, then empties
 * $LogFile (all 0xFF) so Windows starts a new journal; unmount clears the
 * flag last. Windows runs chkdsk on a volume left dirty by a power loss.
 * Phase 2 (Windows XP volumes): files and directories with an
 * $ATTRIBUTE_LIST and extension records are writable; a runlist or a name
 * that no longer fits the base record moves to extension records (the list
 * is rebuilt); sparse $DATA allocates on write; a non-resident $I30 bitmap
 * grows in place and a resident one moves out when its record is full; new
 * names that are not DOS names get a generated 8.3 alias (DOS namespace).
 * Encrypted data are refused with EROFS before anything is written.
 * fx-ntfswrite round 3: streams of any number of fragments on a paged mount
 * (within the page source's budget, ENOMEM past it; the classic workspace
 * still refuses more than 1,036 with EOPNOTSUPP); attribute lists up to
 * Windows' 256 KiB (EFBIG past it); compression changed in place
 * (ntfs_rw_set_compression). fx-ntfswrite round
 * 2: LZNT1-compressed files are read and written (whole compression units,
 * copy on write; truncation keeps whole units), new files and folders in a
 * compressed folder are compressed, and a new security descriptor enters
 * $Secure ($SDS and its mirror, $SII, $SDH) as Windows and ntfs-3g do.
 */
#ifndef CIUKI_NTFS_RW_H
#define CIUKI_NTFS_RW_H
#include "ntfs_ro.h"
#include <stdbool.h>

enum ntfs_rw_error {
    NTFS_RW_EACCES=13, NTFS_RW_EEXIST=17, NTFS_RW_EFBIG=27, NTFS_RW_ENOSPC=28,
    NTFS_RW_EROFS=30, NTFS_RW_ENOTEMPTY=39
};
/* FILE_NAME/STANDARD_INFORMATION attribute bits the caller may set. */
#define NTFS_RW_ATTR_READONLY 0x1u
#define NTFS_RW_ATTR_HIDDEN 0x2u
#define NTFS_RW_ATTR_SYSTEM 0x4u
#define NTFS_RW_ATTR_ARCHIVE 0x20u
#define NTFS_RW_ATTR_MASK 0x27u

typedef int (*ntfs_rw_write_blocks)(void *, uint64_t lba, uint32_t count, const void *);
typedef int (*ntfs_rw_flush)(void *);

/* The classic workspace: state plus an arena for the write engine's buffers
 * and run pages (worst case); ntfs_rw_mount_paged needs ntfs_ro_core_size(). */
size_t ntfs_rw_workspace_size(void);
/* Mounts read-write. now is the current UTC FILETIME (100 ns since 1601).
 * On refusal *reason says why: NTFS_RO_DIRTY (chkdsk pending), RECOVERY_REQUIRED,
 * HIBERNATED, UNSUPPORTED, INVALID. Every ntfs_ro_* read call works on the
 * returned context. The volume is not modified by the mount itself. */
int ntfs_rw_mount(void *workspace, size_t bytes, ntfs_ro_read_blocks read,
                  ntfs_rw_write_blocks write, ntfs_rw_flush flush, void *opaque,
                  uint32_t sector_size, uint64_t volume_sectors, uint64_t now,
                  struct ntfs_ro **out, enum ntfs_ro_reason *reason);
/* Flushes, clears the dirty flag this mount set, flushes again. A failure
 * leaves the flag set (chkdsk on Windows); the context is unusable after. */
/* Same, with buffers from a page source (ntfs_ro.h); the workspace needs only
 * ntfs_ro_core_size() bytes. */
int ntfs_rw_mount_paged(void *workspace, size_t bytes, const struct ntfs_ro_pages *, ntfs_ro_read_blocks read,
                        ntfs_rw_write_blocks write, ntfs_rw_flush flush, void *opaque,
                        uint32_t sector_size, uint64_t volume_sectors, uint64_t now,
                        struct ntfs_ro **out, enum ntfs_ro_reason *reason);
int ntfs_rw_unmount(struct ntfs_ro *);
void ntfs_rw_clock(struct ntfs_ro *, uint64_t now);
/* Round 3: an extension past the allocation takes 1/8 of the file (64 KiB to
 * 1 MiB) at once, trimmed at the next ordering point (sync, unmount, a
 * namespace change); off allocates exactly (tests that need fragmentation). */
void ntfs_rw_preallocate(struct ntfs_ro *, bool on);
bool ntfs_rw_writable(const struct ntfs_ro *);
/* Creates a file (empty resident $DATA) or directory (empty $I30 root) with
 * the Windows-style inherited security descriptor of the parent. The name is
 * one UTF-8 component as for ntfs_ro_lookup; EEXIST if any namespace holds it. */
int ntfs_rw_create(struct ntfs_ro *, const struct ntfs_ro_node *directory, const char *name,
                   uint32_t attributes, bool directory_node, struct ntfs_ro_node *out);
/* Writes n bytes at off, extending the file; a gap below off reads as zeros.
 * n is bounded to 1 MiB per call. On error *written is 0 and the file is
 * unchanged or extended consistently (never with stale cluster contents). */
int ntfs_rw_pwrite(struct ntfs_ro *, const struct ntfs_ro_node *, uint64_t off,
                   const void *buffer, size_t n, size_t *written);
/* Sets the data size: shrinking frees clusters, growing exposes zeros. */
int ntfs_rw_truncate(struct ntfs_ro *, const struct ntfs_ro_node *, uint64_t size);
/* Removes a file or an empty directory (ENOTEMPTY otherwise). */
int ntfs_rw_remove(struct ntfs_ro *, const struct ntfs_ro_node *directory, const char *name);
/* Renames or moves within the volume; the target must not exist (EEXIST).
 * A directory cannot move under itself (EINVAL). */
int ntfs_rw_rename(struct ntfs_ro *, const struct ntfs_ro_node *from_directory, const char *from,
                   const struct ntfs_ro_node *to_directory, const char *to);
int ntfs_rw_set_attributes(struct ntfs_ro *, const struct ntfs_ro_node *, uint32_t attributes);
/* fx-ntfswrite round 3: FSCTL_SET_COMPRESSION. A folder changes only its
 * compressed flag (files created in it afterwards are compressed); a file's
 * data is compressed or uncompressed in place, unit by unit, safely across a
 * power cut (each unit old or new, at most leaked clusters). force runs the
 * compression again over a file already flagged (COMPACT /F). The file's
 * write time is kept. EOPNOTSUPP: encrypted, another compression method, or
 * clusters over 4 KiB; ENOSPC leaves a readable, partly converted file.
 * fx-ntfswrite round 4 (MS-FSA 2.1.5.10.30): the sparse state is not
 * changed; uncompressing a file that carries FILE_ATTRIBUTE_SPARSE_FILE (or
 * a sparse $DATA) keeps its holes, any other file gets every cluster
 * allocated (MS-FSA 2.1.5.10.38: a stream that is not sparse is fully
 * allocated). */
int ntfs_rw_set_compression(struct ntfs_ro *, const struct ntfs_ro_node *, bool compressed, bool force);
/* fx-ntfswrite round 4: the same conversion in bounded steps, so a caller
 * can show progress, cancel between steps (every file stays consistent:
 * converted units stay converted, the flags tell the real state) and the
 * namespace lock is not held for a whole large file. position (in/out) is
 * the byte offset of the next step, 0 for the first; units bounds the
 * compression units this call converts (0: all); total is the bytes the
 * conversion covers (whole units); done is set once the object is in the
 * requested state. A compression whose flag commit is done marks the file
 * compressed at once (its later units are converted by the next steps); an
 * uncompression clears the flag in its last step. */
struct ntfs_rw_cstep { uint64_t position, total; uint32_t units, done; };
int ntfs_rw_set_compression_step(struct ntfs_ro *, const struct ntfs_ro_node *, bool compressed, bool force,
                                 struct ntfs_rw_cstep *);
/* fx-ntfsbeta round 2: sets the volume label ($VOLUME_NAME of $Volume) to
 * count UTF-16 units (0: no label; the attribute stays, zero-length, as
 * libntfs-3g and Linux ntfs3 leave it). EINVAL above NTFS_RW_LABEL_UNITS
 * (0x100 bytes, $AttrDef); callers apply Windows' 32-character limit. */
#define NTFS_RW_LABEL_UNITS 128u
int ntfs_rw_set_label(struct ntfs_ro *, const uint16_t *units, uint32_t count);
/* Zero leaves a time unchanged. */
int ntfs_rw_set_times(struct ntfs_ro *, const struct ntfs_ro_node *, uint64_t create_time,
                      uint64_t access_time, uint64_t write_time);
int ntfs_rw_sync(struct ntfs_ro *);
/* fx-usbstick round 2: ntfs_rw_sync, then the dirty flag cleared (Linux
 * ntfs_sync_fs); the next change sets it again first. */
int ntfs_rw_sync_volume(struct ntfs_ro *);
/* Free clusters are counted from $Bitmap on the first call, then tracked. */
int ntfs_rw_free_space(struct ntfs_ro *, uint64_t *free_bytes, uint32_t *cluster_bytes);
#endif
