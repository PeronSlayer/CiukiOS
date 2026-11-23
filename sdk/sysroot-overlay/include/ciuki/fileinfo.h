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
#endif
