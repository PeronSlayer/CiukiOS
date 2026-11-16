/* Namespace views are aliases, never recursive tree members.
 * Private application helper, not an SDK interface. SPDX-License-Identifier: MIT */
#ifndef CIUKI_NAMESPACE_WALK_H
#define CIUKI_NAMESPACE_WALK_H
#include <dirent.h>
#include <errno.h>
#if defined(__ciuki__) || defined(__i386__)
#include <ciuki/fileinfo.h>
#endif
static inline int ciuki_walk_entry_view(const struct dirent *entry)
{
#ifdef CIUKI_DIRENT_METADATA
    return !!(entry->d_flags & CIUKI_DIRENT_VIEW);
#else
    (void)entry; return 0;
#endif
}
/* A direct selection can also name a view. Errors remain errors, so a
 * failed metadata query cannot turn an alias into an ordinary tree. */
static inline int ciuki_walk_path_view(const char *path)
{
#if defined(__ciuki__) || defined(__i386__)
    struct ciuki_file_info info;
    if (ciuki_file_info_get(path,&info)) return errno==EOPNOTSUPP ? 0 : -errno;
    return !!(info.flags & CIUKI_FILE_INFO_NAMESPACE_VIEW);
#else
    (void)path; return 0;
#endif
}
#endif
