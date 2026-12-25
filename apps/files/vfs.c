/* SPDX-License-Identifier: MIT
 * POSIX adapter for the Files model (CiukiOS SDK: readdir over getdents,
 * stat, mkdir, rename, unlink, rmdir, open/read/write/fsync/close). */
#define _DEFAULT_SOURCE 1
#include "model.h"
#include "cleanup.h"
#include "backup.h"
#include "../desktop/profile.h"
#include <sys/stat.h>
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#if defined(__ciuki__) || defined(__i386__)
#include <ciuki/fileinfo.h>
#include <ciuki/runtime.h>
#endif
#include "l10n.h"

#include "network_vfs.inc"

static int metadata_stat(void *ctx, const char *path, struct fm_meta *m)
{
    (void)ctx;
    int handled=0,network=net_stat(path,m,&handled);if(handled)return network;
    struct stat s;
    if (stat(path, &s)) return -errno;
    *m = (struct fm_meta){.type=S_ISDIR(s.st_mode) ? FM_DIR : S_ISREG(s.st_mode) ? FM_FILE : FM_OTHER,
        .size=(uint64_t)s.st_size, .ino=(uint64_t)s.st_ino, .dev=(uint32_t)s.st_dev,
        .mode=(uint32_t)s.st_mode, .modified=(int64_t)s.st_mtime,
        .uid=(uint32_t)s.st_uid, .owner_known=(uint32_t)s.st_uid!=UINT32_MAX,
        .allocated=(uint64_t)s.st_blocks * 512u, .allocated_known=1,
        .accessed=(int64_t)s.st_atime, .time_mask=FM_TIME_ACCESSED};
#if defined(__ciuki__) || defined(__i386__)
    struct ciuki_file_info info;
    if (ciuki_file_info_get(path, &info)) {
        if (errno != EOPNOTSUPP) return -errno;
    } else {
        m->attributes = info.attributes; m->allocated = info.allocated;
        if (info.flags & CIUKI_FILE_INFO_NAMESPACE_VIEW) m->attributes |= FM_ATTR_VIEW;
        m->allocated_known = !!(info.mask & CIUKI_FILE_INFO_ALLOCATED);
        m->time_mask=0;
        if (info.mask & CIUKI_FILE_INFO_CREATED) { m->created=info.created; m->time_mask|=FM_TIME_CREATED; }
        if (info.mask & CIUKI_FILE_INFO_ACCESSED) { m->accessed=info.accessed; m->time_mask|=FM_TIME_ACCESSED; }
    }
#else
    m->attributes = (s.st_mode & 0200 ? 0u : 1u) | (S_ISDIR(s.st_mode) ? 16u : 0u);
#endif
    m->attributes |= fm_internal_attributes(path);   /* fx-sshchk item 7: /dev, /mnt, /tmp are hidden+system */
    return 0;
}

/* Files without an extension are classified by their ELF32 i386 header. */
static int sniff(const char *path)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    unsigned char h[20];
    ssize_t n = read(fd, h, sizeof(h));
    close(fd);
    return n == (ssize_t)sizeof(h) && !memcmp(h, "\177ELF\1\1\1", 7) && h[16] == 2 && h[18] == 3;
}

static int list(void *ctx, const char *path, unsigned flags, fm_emit emit, void *arg)
{
    int handled=0,network=net_list(path,emit,arg,&handled);if(handled)return network;
    DIR *dir = opendir(path);
    if (!dir) return -errno;
    int r = 0; unsigned sniffed = 0;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) { if (errno) r = -errno; break; }
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        char full[FM_PATH]; struct fm_meta meta = {.type=FM_OTHER, .ino=entry->d_ino};
#if defined(CIUKI_DIRENT_METADATA)
        meta.type = entry->d_type == DT_DIR ? FM_DIR : entry->d_type == DT_REG ? FM_FILE : FM_OTHER;
        meta.size = entry->d_size; meta.modified = entry->d_mtime; meta.attributes = entry->d_attributes;
#elif defined(DT_DIR)
        /* Portable host builds lack Ciuki's metadata extension. */
        meta.type = entry->d_type == DT_DIR ? FM_DIR : entry->d_type == DT_REG ? FM_FILE : FM_OTHER;
#endif
        if (flags & FM_LIST_SNIFF) {
            r = fm_join(full, path, entry->d_name);
            if (!r) r = metadata_stat(ctx, full, &meta);
        }
#if !defined(CIUKI_DIRENT_METADATA)
        else if (flags & FM_LIST_METADATA) {
            r = fm_join(full, path, entry->d_name);
            if (!r) r = metadata_stat(ctx, full, &meta);
        }
#endif
        if (r == -ENOENT) { r = 0; continue; }   /* removed during enumeration */
#if defined(CIUKI_DIRENT_METADATA)
        if (entry->d_flags & CIUKI_DIRENT_VIEW) meta.attributes |= FM_ATTR_VIEW;
        /* fx-ntfswrite round 4: compressed and encrypted NTFS entries (drawn
         * in colour, Folder Options), also after a metadata stat. */
        if (entry->d_flags & CIUKI_DIRENT_COMPRESSED) meta.attributes |= CIUKI_ATTR_COMPRESSED;
        if (entry->d_flags & CIUKI_DIRENT_ENCRYPTED) meta.attributes |= CIUKI_ATTR_ENCRYPTED;
        if (entry->d_flags & CIUKI_DIRENT_REPARSE) meta.attributes |= FM_ATTR_REPARSE;   /* fx-ntfsbeta */
#endif
        if (fm_hidden(path, entry->d_name)) meta.attributes |= FM_ATTR_INTERNAL;   /* fx-sshchk item 7 */
        if (!r && (flags & FM_LIST_SNIFF) && meta.type == FM_FILE && meta.size >= 52 && !strchr(entry->d_name, '.') && sniffed < 128) {
            sniffed++; meta.exec = (uint32_t)sniff(full);
        }
        if (!r) r = emit(entry->d_name, &meta, arg);
        if (r) break;
    }
    if (closedir(dir) && !r) r = -errno;
    if(!r&&!strcmp(path,"/mnt"))r=net_volumes(emit,arg);
    return r;
}

static int make_dir(void *ctx, const char *p) { (void)ctx;int h,r=net_mutate(p,NULL,0,&h);return h?r:mkdir(p,0777)?-errno:0; }
static int move(void *ctx, const char *a, const char *b) { (void)ctx;int h,r=net_mutate(a,b,3,&h);return h?r:rename(a,b)?-errno:0; }
static int remove_file(void *ctx, const char *p) { (void)ctx;int h,r=net_mutate(p,NULL,1,&h);return h?r:unlink(p)?-errno:0; }
static int remove_dir(void *ctx, const char *p) { (void)ctx;int h,r=net_mutate(p,NULL,2,&h);return h?r:rmdir(p)?-errno:0; }
static int open_file(void *ctx, const char *p, int create)
{ (void)ctx;int h,r=net_open(p,create,&h);if(h)return r;int fd = open(p, create ? O_WRONLY | O_CREAT | O_EXCL : O_RDONLY, 0666); return fd < 0 ? -errno : fd; }
static int read_file(void *ctx, int fd, void *p, unsigned n) { (void)ctx;int h,r=net_io(fd,p,n,0,&h);if(h)return r;r=(int)read(fd,p,n);return r<0?-errno:r; }
static int write_file(void *ctx, int fd, const void *p, unsigned n) { (void)ctx;int h,r=net_io(fd,(void *)p,n,1,&h);if(h)return r;r=(int)write(fd,p,n);return r<0?-errno:r; }
static int sync_file(void *ctx, int fd) { (void)ctx;int h,r=net_io(fd,NULL,0,2,&h);return h?r:fsync(fd)?-errno:0; }
static int close_file(void *ctx, int fd) { (void)ctx;int h,r=net_io(fd,NULL,0,3,&h);return h?r:close(fd)?-errno:0; }

/* fx-explorer: a copied item keeps its attributes and a file its last
 * modification time, as Windows CopyFile does ("File attributes for the
 * existing file are copied to the new file"; the copy is new, so its
 * creation time is the copy's own, and the archive bit marks it changed).
 * A move within a volume is a rename and keeps everything. */
static int copy_metadata(void *ctx, const char *path, const struct fm_meta *m)
{
    (void)ctx;
    int handled=0,network=net_metadata(path,m,&handled); if (handled) return network;
#if defined(__ciuki__) || defined(__i386__)
    if (m->time_mask&FM_TIME_ONLY_MODIFIED) {   /* ZIP extraction: the archive's last-write time, nothing else */
        struct ciuki_file_info time_only={.version=CIUKI_FILE_INFO_VERSION,.size=sizeof(time_only),.modified=m->modified};
        return ciuki_file_info_set(path,CIUKI_FILE_INFO_MODIFIED,&time_only) ? -errno : 0;
    }
    struct ciuki_file_info info={.version=CIUKI_FILE_INFO_VERSION,.size=sizeof(info),.modified=m->modified,
        .attributes=m->type==FM_DIR ? m->attributes&(CIUKI_ATTR_READONLY|CIUKI_ATTR_HIDDEN|CIUKI_ATTR_SYSTEM) :
                    (m->attributes&(CIUKI_ATTR_READONLY|CIUKI_ATTR_HIDDEN|CIUKI_ATTR_SYSTEM))|CIUKI_ATTR_ARCHIVE};
    uint32_t mask=CIUKI_FILE_INFO_ATTRIBUTES|(m->type==FM_FILE ? CIUKI_FILE_INFO_MODIFIED : 0u);
    return ciuki_file_info_set(path,mask,&info) ? -errno : 0;
#else
    struct stat s; if (stat(path,&s)) return -errno;
    if (m->time_mask&FM_TIME_ONLY_MODIFIED) {
        const struct timespec times[2]={{.tv_nsec=UTIME_OMIT},{.tv_sec=(time_t)m->modified}};
        return utimensat(AT_FDCWD,path,times,0) ? -errno : 0;
    }
    if (m->type==FM_FILE) {
        const struct timespec times[2]={{.tv_nsec=UTIME_OMIT},{.tv_sec=(time_t)m->modified}};
        if (utimensat(AT_FDCWD,path,times,0)) return -errno;
    }
    mode_t mode=(m->attributes&1u) ? (s.st_mode&~(mode_t)0222)&07777 : (s.st_mode|0200)&07777;
    return chmod(path,mode) ? -errno : 0;
#endif
}
/* fx-inuse: the kernel's own answer for a refused move (call 98 HOLDER),
 * so the job log names what keeps the folder in use. */
int fm_holder_text(const char *path, char out[FM_HOLDER_TEXT])
{
    snprintf(out, FM_HOLDER_TEXT, "none/-/none");
    if (!path || path[0] != '/' || !strncmp(path, "//", 2)) return -EINVAL;  /* network paths: the server decides */
#if defined(__ciuki__) || defined(__i386__)
    static const char *const kinds[] = {"none", "open", "cwd", "legacy", "legacy-cwd", "delete", "reference", "pin", "error"};
    static const char *const owners[] = {"unknown", "native", "win32", "dos", "kernel"};
    struct ciuki_file_holder h;
    if (ciuki_file_holder(path, &h)) return -errno;
    h.process[sizeof(h.process) - 1] = 0; h.object[sizeof(h.object) - 1] = 0;
    for (char *c = h.process; *c; c++) if (*c == ' ' || (unsigned char)*c < 32) *c = '_';
    for (char *c = h.object; *c; c++) if (*c == ' ' || (unsigned char)*c < 32) *c = '_';
    snprintf(out, FM_HOLDER_TEXT, "%u/%s/%s owner=%s object=%s", h.pid, h.process[0] ? h.process : "-",
             h.kind < sizeof(kinds) / sizeof(*kinds) ? kinds[h.kind] : "unknown",
             h.owner < sizeof(owners) / sizeof(*owners) ? owners[h.owner] : "unknown", h.object[0] ? h.object : "-");
    return 0;
#else
    return -ENOSYS;
#endif
}
static int holder(void *ctx, const char *path, char out[FM_HOLDER_TEXT]) { (void)ctx; return fm_holder_text(path, out); }
static int link_target(void *ctx, const char *path, char out[FM_PATH])
{
    (void)ctx;
    /* Redirected drives and UNC shares belong to the SMB provider, not the
     * kernel's local namespace. It cannot describe a remote link target. */
    struct fm_meta meta;
    int handled = 0, r = net_stat(path, &meta, &handled);
    if (handled) return r ? r : (meta.attributes & FM_ATTR_REPARSE) ? -EOPNOTSUPP : -EINVAL;
#if defined(__ciuki__) || defined(__i386__)
    struct ciuki_file_link link;
    if (ciuki_file_link(path, &link)) return -errno;
    if (!(link.flags & CIUKI_LINK_REACHABLE)) return -EOPNOTSUPP;
    snprintf(out, FM_PATH, "%s", link.path);
    return 0;
#else
    struct stat s;
    if (lstat(path, &s)) return -errno;
    if (!S_ISLNK(s.st_mode)) return -EINVAL;
    char *resolved = realpath(path, NULL);
    if (!resolved) return -errno;
    int n = snprintf(out, FM_PATH, "%s", resolved);
    free(resolved);
    return n >= FM_PATH ? -ENAMETOOLONG : 0;
#endif
}
const struct fm_vfs *fm_native_vfs(void)
{
    static const struct fm_vfs fs = {NULL, list, metadata_stat, make_dir, move, remove_file, remove_dir,
                                     open_file, read_file, write_file, sync_file, close_file, copy_metadata, NULL, NULL, NULL,
                                     holder, link_target};
    return &fs;
}

static int cleanup_metadata_stat(void *ctx, const char *path, struct fm_meta *m)
{
#if defined(__ciuki__) || defined(__i386__)
    /* Current native filesystems have no symbolic links and SDK has no lstat. */
    return metadata_stat(ctx, path, m);
#else
    (void)ctx;
    struct stat s;
    if (lstat(path, &s)) return -errno;
    *m = (struct fm_meta){.type=S_ISDIR(s.st_mode) ? FM_DIR : S_ISREG(s.st_mode) ? FM_FILE : FM_OTHER,
        .size=(uint64_t)s.st_size, .ino=(uint64_t)s.st_ino, .dev=(uint32_t)s.st_dev,
        .mode=(uint32_t)s.st_mode, .modified=(int64_t)s.st_mtime,
        .uid=(uint32_t)s.st_uid, .owner_known=(uint32_t)s.st_uid!=UINT32_MAX,
        .attributes=(s.st_mode & 0200 ? 0u : 1u) | (S_ISDIR(s.st_mode) ? 16u : 0u),
        .allocated=(uint64_t)s.st_blocks * 512u, .allocated_known=1,
        .accessed=(int64_t)s.st_atime, .time_mask=FM_TIME_ACCESSED};
    return 0;
#endif
}
static int cleanup_remove_if(void *ctx, const char *path, const struct fm_meta *m)
{
#if defined(__ciuki__) || defined(__i386__)
    (void)ctx;
    struct ciuki_file_remove r = {.version=CIUKI_FILE_INFO_VERSION,.size=sizeof(r),
        .operation=CIUKI_FILE_INFO_REMOVE_MATCH,.attributes=m->attributes,.device=m->dev,
        .mode=m->mode,.inode=m->ino,.file_size=m->size,.modified=m->modified};
    int e=ciuki_error(ciuki_syscall(CIUKI_SYS_FILE_INFO,CU_PTR(path),CU_PTR(&r),sizeof(r),0,0,0));
    return -e;
#else
    /* Linux has no corresponding atomic unlink-by-stat operation. This is
     * the portable host adapter only; the native path above is the gate. */
    struct fm_meta now;
    int e=cleanup_metadata_stat(ctx,path,&now);
    if (!e && (now.ino!=m->ino || now.dev!=m->dev || now.mode!=m->mode ||
        now.attributes!=m->attributes || now.size!=m->size || now.modified!=m->modified)) e=-EAGAIN;
    return e ? e : m->type==FM_DIR ? remove_dir(ctx,path) : remove_file(ctx,path);
#endif
}
static int cleanup_internet_cache(void *ctx,char out[FM_PATH])
{
    (void)ctx;
    const char *home=profile_home();
    int n=snprintf(out,FM_PATH,"%s/%s/Cache",home,!strcmp(home,"/Documents") ? "NetSurf" : "Application Data/NetSurf");  /* l10n-ignore */
    return n<0 || n>=FM_PATH ? -ENAMETOOLONG : 0;
}
const struct fm_vfs *fm_native_cleanup_vfs(void)
{
    static const struct fm_vfs fs = {NULL, list, cleanup_metadata_stat, make_dir, move, remove_file, remove_dir,
                                     open_file, read_file, write_file, sync_file, close_file, NULL, NULL, cleanup_remove_if, cleanup_internet_cache,
                                     holder, link_target};
    return &fs;
}

static int backup_metadata(void *ctx,const char *path,const struct fm_meta *m)
{
    (void)ctx;
#if defined(__ciuki__) || defined(__i386__)
    struct ciuki_file_info info={.modified=m->modified};
    return ciuki_file_info_set(path,CIUKI_FILE_INFO_MODIFIED,&info) ? -errno : 0;
#else
    const struct timespec times[2]={{.tv_nsec=UTIME_OMIT},{.tv_sec=(time_t)m->modified}};
    return utimensat(AT_FDCWD,path,times,AT_SYMLINK_NOFOLLOW) ? -errno : 0;
#endif
}
const struct fm_vfs *fm_native_backup_vfs(void)
{
    static const struct fm_vfs fs={NULL,list,cleanup_metadata_stat,make_dir,move,remove_file,remove_dir,
        open_file,read_file,write_file,sync_file,close_file,backup_metadata,NULL,NULL,NULL,holder,link_target};
    return &fs;
}

#include "peversion.inc"   /* G6: PE32 RT_VERSION, shared with Quick View */
