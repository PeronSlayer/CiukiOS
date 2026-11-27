/* SPDX-License-Identifier: MIT; use the existing native FAT metadata service. */
#include "share.h"
#include <errno.h>
#if defined(__CIUKIOS__) && !defined(__linux__)
#include <ciuki/fileinfo.h>
int ns_metadata_get(const char *path,struct ns_metadata *m)
{
    struct ciuki_file_info f;if (ciuki_file_info_get(path,&f)) return -1;
    *m=(struct ns_metadata){f.created,f.accessed,f.modified,f.attributes};return 0;
}
int ns_metadata_set(const char *path,unsigned mask,const struct ns_metadata *m)
{
    uint32_t native=0;
    if (mask&NS_META_CREATED) native|=CIUKI_FILE_INFO_CREATED;
    if (mask&NS_META_ACCESSED) native|=CIUKI_FILE_INFO_ACCESSED;
    if (mask&NS_META_MODIFIED) native|=CIUKI_FILE_INFO_MODIFIED;
    if (mask&NS_META_ATTRIBUTES) native|=CIUKI_FILE_INFO_ATTRIBUTES;
    struct ciuki_file_info f={.created=m->created,.accessed=m->accessed,.modified=m->modified,.attributes=m->attributes&CIUKI_ATTR_SETTABLE};
    return ciuki_file_info_set(path,native,&f);
}
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <time.h>
int ns_metadata_get(const char *path,struct ns_metadata *m)
{
    struct stat st;if (stat(path,&st)) return -1;
    *m=(struct ns_metadata){st.st_ctime,st.st_atime,st.st_mtime,S_ISDIR(st.st_mode) ? 16u : 32u};if (!(st.st_mode&S_IWUSR)) m->attributes|=1;return 0;
}
int ns_metadata_set(const char *path,unsigned mask,const struct ns_metadata *m)
{
    /* The host has no portable creation-time or FAT H/S attributes. Refuse
     * them explicitly rather than simulate native filesystem evidence. */
    if ((mask&NS_META_CREATED) || ((mask&NS_META_ATTRIBUTES) && (m->attributes&6))) { errno=EOPNOTSUPP;return -1; }
    struct stat st;if (stat(path,&st)) return -1;
    if ((mask&NS_META_ATTRIBUTES) && chmod(path,m->attributes&1 ? st.st_mode&~(mode_t)0222 : st.st_mode|0200)) return -1;
    if (mask&(NS_META_ACCESSED|NS_META_MODIFIED)) {
        struct timespec times[2]={{.tv_sec=mask&NS_META_ACCESSED ? m->accessed : st.st_atime},{.tv_sec=mask&NS_META_MODIFIED ? m->modified : st.st_mtime}};
        if (utimensat(AT_FDCWD,path,times,0)) return -1;
    }
    return 0;
}
#endif
