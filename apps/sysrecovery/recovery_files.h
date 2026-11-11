/* fx-bc-st2: System Recovery's FILES participant over the archive engine.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_RECOVERY_FILES_H
#define CIUKI_RECOVERY_FILES_H
#include "../files/backup.h"
/* Local POSIX volumes only; no network shares or merged shell views. */
const struct fm_vfs *sr_files_vfs(void);
/* Archive every existing profile root (prefix + roots[i]) into spool. */
int sr_profiles_archive(const char *prefix, char (*roots)[64], unsigned count, const char *spool,
                        const struct bk_callbacks *);
/* A source profile root and the root it has on the destination. */
struct sr_profile_map { char from[64], to[64]; };
/* Restore archive below root (complete original paths, BK_ALWAYS), each
 * mapped profile root rewritten first. prefix: the capture's path prefix
 * ("" on CiukiOS, a fixture directory on the host). */
int sr_profiles_restore(const char *archive, const char *root, const char *prefix,
                        const struct sr_profile_map *, unsigned count, const struct bk_callbacks *);
#endif
