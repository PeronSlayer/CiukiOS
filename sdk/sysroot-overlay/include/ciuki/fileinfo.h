/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_SDK_FILEINFO_H
#define CIUKI_SDK_FILEINFO_H
#include <ciuki/abi.h>
/* Read-only preflight of native unlink, 0 or -1/errno; does not reserve it. */
int ciuki_file_check_remove(const char *path);
/* Snapshot-conditional removal; unlike POSIX unlink it refuses open files. */
int ciuki_file_remove_if(const char *path, const struct ciuki_file_remove *snapshot);
/* G6: FAT attributes, created/accessed/modified times, size on disk and the
 * MS-DOS (8.3) name of a path; call 98, record in ciuki/abi.h. Both return
 * 0, or -1 with errno (EROFS on read-only media, EOPNOTSUPP for devices).
 * ciuki_file_info_get initializes version, size and operation itself.
 * ciuki_file_info_set changes only the fields named in mask
 * (CIUKI_FILE_INFO_ATTRIBUTES/CREATED/ACCESSED/MODIFIED). */
int ciuki_file_info_get(const char *path, struct ciuki_file_info *out);
int ciuki_file_info_set(const char *path, uint32_t mask, const struct ciuki_file_info *in);
/* Convenience: replace the four settable FAT attribute bits. */
int ciuki_set_attributes(const char *path, uint32_t attributes);
/* fx-ntfswrite round 3: compress (nonzero) or uncompress a file or folder
 * in place, as Windows' FSCTL_SET_COMPRESSION (COMPACT /C, /U); force
 * compresses a file already marked compressed again (COMPACT /F). A folder
 * only decides what files created in it become. 0, or -1 with errno
 * (EOPNOTSUPP: no compression on this volume or for this object, ENOSPC,
 * EROFS). */
int ciuki_set_compression(const char *path, int compressed, int force);
/* fx-ntfswrite round 4: one bounded step of the same conversion (system call
 * 98, CIUKI_FILE_INFO_COMPRESSION_STEP, record in ciuki/abi.h). The caller
 * sets step->flags (CIUKI_COMPRESSION_STEP_COMPRESS, _FORCE), step->units
 * (0: CIUKI_COMPRESSION_STEP_UNITS) and step->position (0 for the first
 * call, then what the previous call returned); the call fills position,
 * total and state (CIUKI_COMPRESSION_STEP_DONE). Stopping between calls is a
 * cancel: the object stays consistent. ciuki_set_compression runs these
 * steps to the end. 0, or -1 with errno as ciuki_set_compression. */
int ciuki_compression_step(const char *path, struct ciuki_compression_step *step);
/* fx-inuse: what keeps path "in use" (system call 98, CIUKI_FILE_INFO_HOLDER,
 * record in ciuki/abi.h): kind CIUKI_HOLDER_NONE when nothing holds it, else
 * the first open file, current directory or DOS/legacy handle at or below it
 * that a folder move would be refused for. 0, or -1 with errno as stat. */
int ciuki_file_holder(const char *path, struct ciuki_file_holder *out);
/* fx-ntfsreparse: what the junction or symbolic link path points to (system
 * call 98, CIUKI_FILE_INFO_LINK, record in ciuki/abi.h): the reparse tag, the
 * link's stored target text and, when the target can be reached, its native
 * path. The link itself is named, never followed. 0, or -1 with errno
 * (EINVAL: not a reparse point; otherwise as stat). */
int ciuki_file_link(const char *path, struct ciuki_file_link *out);
#endif
