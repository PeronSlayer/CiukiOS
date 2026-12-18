/* SPDX-License-Identifier: MIT
 * fx-layout L5: structured fix-up of the shell's own path records after a
 * layout migration. Two formats, both written by this shell and decoded by
 * their production codecs:
 *   - CiukiOS shell links (shell_link.h, CIUKLNK3/CIUKLNK4): the target,
 *     working directory and icon path fields;
 *   - the recent documents list (libdeskui recent.h, recent.lst): one native
 *     path per line.
 * A path below a mapped old root is rewritten to the same relative path below
 * its new root. Everything else is returned unchanged, byte for byte: a file
 * that is not one of these formats (Microsoft .lnk, PIF, an application's own
 * database), a record whose paths lie outside every old root or already
 * below a new root, a rewritten record that would not fit its field. Labels,
 * arguments, show state, hotkey and the v4 target identity are never
 * touched: a link's argument tail is the program's own data, and the
 * identity names the moved object itself.
 * The ACCOUNT native-profile adapter calls the tree and recent-list adapters
 * before admitting its first native session.
 * Matching follows Microsoft "Naming Files, Paths, and Namespaces": whole
 * components, case-insensitive, '/' and '\\' equivalent. */
#ifndef CIUKI_LINK_FIXUP_H
#define CIUKI_LINK_FIXUP_H
#include "../../sdk/private/namespace_walk.h"
#include "../../sdk/libreg/extfold.h"   /* fx-f9update round 5: extensions by the registry's folding */
#include "shell_link.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
static inline int nl_fix_lstat(const char *path,struct stat *st)
{
#if defined(__i386__) && defined(__CIUKIOS__)
    /* Native FAT has no symlink object or lstat SDK entry point. */
    return stat(path,st);
#else
    return lstat(path,st);
#endif
}
/* Both roots are native absolute spellings ("/Windows/Profiles/u00000001",
 * "/CiukiOS/Users/Alice") on the system volume, without a trailing slash. */
struct nl_fix_map { const char *old_root, *new_root; };
enum { NL_FIX_TARGET=1, NL_FIX_DIRECTORY=2, NL_FIX_ICON=4 };
struct nl_fix_report { unsigned examined, modified, untouched, failed; };
static inline unsigned nl_fix_fold(unsigned c)
{ return c=='\\' ? '/' : c>='A' && c<='Z' ? c+32 : c; }
/* Length of ROOT when it is a whole-component prefix of PATH (both native
 * spelling, PATH may use either separator), or 0. */
static inline size_t nl_fix_prefix(const char *path,const char *root)
{
    size_t n=strlen(root);
    if(n<2 || root[0]!='/' || root[n-1]=='/') return 0;
    for(size_t i=0;i<n;i++) if(!path[i] || nl_fix_fold((unsigned char)path[i])!=nl_fix_fold((unsigned char)root[i])) return 0;
    return !path[n] || path[n]=='/' || path[n]=='\\' ? n : 0;
}
/* 1: OUT holds the rewritten path; 0: IN is not below a mapped old root (or
 * is already below a new root); -1: the rewritten path does not fit CAP.
 * IN is a native path ("/x/y") or the DOS spelling on the system drive
 * ("C:\\x\\y", "c:/x/y"); the result keeps the input's spelling. A path on
 * another drive, a relative path and a URL are never mapped. */
static inline int nl_fix_path(const struct nl_fix_map *map,unsigned count,const char *in,char *out,size_t cap)
{
    if(!map || !in || !out) return 0;
    int dos=(in[0]=='C' || in[0]=='c') && in[1]==':' && (in[2]=='\\' || in[2]=='/');
    const char *path=dos ? in+2 : in;
    if(path[0]!='/' && path[0]!='\\') return 0;
    for(const char *p=path;*p;p++) {
        /* "." and ".." components are not resolved here: leave such paths. */
        if((p[0]=='/' || p[0]=='\\') && p[1]=='.' && (!p[2] || p[2]=='/' || p[2]=='\\' ||
            (p[2]=='.' && (!p[3] || p[3]=='/' || p[3]=='\\')))) return 0;
    }
    size_t best=0; unsigned chosen=0;
    for(unsigned i=0;i<count;i++) {
        if(!map[i].old_root || !map[i].new_root) continue;
        if(nl_fix_prefix(path,map[i].new_root)) return 0;
        size_t n=nl_fix_prefix(path,map[i].old_root);
        if(n>best) { best=n; chosen=i; }
    }
    if(!best) return 0;
    const char *root=map[chosen].new_root,*tail=path+best;
    size_t r=strlen(root),t=strlen(tail),lead=dos ? 2 : 0;
    if(root[0]!='/' || lead+r+t>=cap) return -1;
    if(dos) { out[0]=in[0]; out[1]=':'; }
    for(size_t i=0;i<r;i++) out[lead+i]=dos && root[i]=='/' ? '\\' : root[i];
    memcpy(out+lead+r,tail,t+1);
    return 1;
}
/* One link file's bytes. Returns the mask of rewritten fields (OUT/OUT_N
 * then hold the new file), 0 when the file stays as it is, -1 when a
 * rewritten field or file would not fit (the file stays as it is). */
static inline int nl_fix_link(const struct nl_fix_map *map,unsigned count,const uint8_t *bytes,unsigned n,
                              uint8_t *out,unsigned cap,unsigned *out_n)
{
    struct desk_launch_record record;
    if(!desk_link_decode(bytes,n,&record)) return 0;
    char *fields[]={record.target,record.directory,record.icon};
    const size_t caps[]={sizeof(record.target),sizeof(record.directory),sizeof(record.icon)};
    int mask=0;
    for(unsigned k=0;k<3;k++) {
        char moved[260];
        if(!fields[k][0]) continue;
        int r=nl_fix_path(map,count,fields[k],moved,caps[k]<sizeof(moved) ? caps[k] : sizeof(moved));
        if(r<0) return -1;
        if(r) { memcpy(fields[k],moved,strlen(moved)+1); mask|=1<<k; }
    }
    if(!mask) return 0;
    unsigned written=desk_link_encode(&record,out,cap);
    if(!written) return -1;
    /* A v3 file stays v3 and a v4 file v4: the identity decides the header. */
    if(memcmp(out,bytes,8)) return -1;
    if(out_n) *out_n=written;
    return mask;
}
/* The recent documents list. Lines keep their order and terminators; only a
 * line that is a mapped native path changes. Returns the number of rewritten
 * lines (OUT/OUT_N hold the new text), 0 when nothing changes, -1 when OUT
 * is too small or a rewritten line would exceed LINE_CAP-1 bytes (the list
 * stays as it is). LINE_CAP is libdeskui's DU_RECENT_PATH. */
static inline int nl_fix_recent(const struct nl_fix_map *map,unsigned count,const char *text,size_t length,
                                char *out,size_t cap,size_t *out_n,size_t line_cap)
{
    size_t at=0,used=0; int modified=0;
    if(line_cap<2 || line_cap>1024) return -1;
    while(at<length) {
        size_t end=at; while(end<length && text[end]!='\n') end++;
        size_t n=end-at,terminator=end<length ? 1 : 0;
        size_t body=n && text[at+n-1]=='\r' ? n-1 : n;
        char line[1024],moved[1024]; int r=0;
        if(body && body<line_cap && !memchr(text+at,0,body)) {
            memcpy(line,text+at,body); line[body]=0;
            r=nl_fix_path(map,count,line,moved,line_cap);
            if(r<0) return -1;
        }
        if(r) {
            size_t m=strlen(moved);
            if(used+m+(n-body)+terminator>cap) return -1;
            memcpy(out+used,moved,m); used+=m;
            memcpy(out+used,text+at+body,n-body+terminator); used+=n-body+terminator;
            modified++;
        } else {
            if(used+n+terminator>cap) return -1;
            memcpy(out+used,text+at,n+terminator); used+=n+terminator;
        }
        at=end+terminator;
    }
    if(!modified) return 0;
    if(out_n) *out_n=used;
    return modified;
}
/* ---- File adapters (POSIX). Retain a checksummed before-image and desired
 * result hash, then sync the candidate and its directory before replacement.
 * The drained coordinator owns namespace recovery/admission; fsync/rename
 * alone is not a crash-atomic FAT transaction. NOTICE receives every modified (FIELDS>0:
 * the NL_FIX_* mask, or the line count of a recent list) and every failed
 * (FIELDS<0: -errno) file; untouched files are only counted. */
typedef void (*nl_fix_notice)(void *context,const char *path,int fields);
#define NL_FIX_TEMPORARY ".nlf"
#define NL_FIX_DEPTH 16u
#define NL_FIX_RECENT_BYTES 8192u
#include "link_fixup_store.h"
static inline void nl_fix_count(struct nl_fix_report *report,nl_fix_notice notice,void *context,const char *path,int result)
{
    if(report) { report->examined++; if(result>0) report->modified++; else if(result<0) report->failed++; else report->untouched++; }
    if(result && notice) notice(context,path,result);
}
/* One link file; returns the NL_FIX_* mask, 0 or -errno. */
static inline int nl_fix_link_file(const struct nl_fix_map *map,unsigned count,const char *path)
{
    int recovery=nl_fix_restore_missing(path);if(recovery) return recovery;
    uint8_t *buffer=malloc(2*DESK_LINK_BYTES+1); if(!buffer) return -ENOMEM;
    int result=0,fd=open(path,O_RDONLY);
    if(fd<0) { result=-errno; free(buffer); return result; }
    ssize_t n=0,r;
    while((size_t)n<=DESK_LINK_BYTES && (r=read(fd,buffer+n,DESK_LINK_BYTES+1-(size_t)n))>0) n+=r;
    if(r<0) result=-errno;
    close(fd);
    if(!result && n>0 && (size_t)n<=DESK_LINK_BYTES) {
        unsigned written=0;
        int mask=nl_fix_link(map,count,buffer,(unsigned)n,buffer+DESK_LINK_BYTES+1,DESK_LINK_BYTES,&written);
        if(mask<0) result=-ENAMETOOLONG;
        else if(mask) { result=nl_fix_replace(path,buffer+DESK_LINK_BYTES+1,written); if(!result) result=mask; }
    }
    free(buffer); return result;
}
/* The recent list at PATH; returns the number of rewritten lines, 0 or -errno. */
static inline int nl_fix_recent_file(const struct nl_fix_map *map,unsigned count,const char *path,size_t line_cap)
{
    int recovery=nl_fix_restore_missing(path);if(recovery) return recovery;
    char *buffer=malloc(3*NL_FIX_RECENT_BYTES); if(!buffer) return -ENOMEM;
    int result=0,fd=open(path,O_RDONLY);
    if(fd<0) { result=errno==ENOENT ? 0 : -errno; free(buffer); return result; }
    ssize_t n=0,r;
    while((size_t)n<=NL_FIX_RECENT_BYTES && (r=read(fd,buffer+n,NL_FIX_RECENT_BYTES+1-(size_t)n))>0) n+=r;
    if(r<0) result=-errno;
    close(fd);
    if(!result && (size_t)n>NL_FIX_RECENT_BYTES) result=-EFBIG;
    if(!result && n>0) {
        size_t written=0;
        int lines=nl_fix_recent(map,count,buffer,(size_t)n,buffer+NL_FIX_RECENT_BYTES+1,2*NL_FIX_RECENT_BYTES-1,&written,line_cap);
        if(lines<0) result=-ENAMETOOLONG;
        else if(lines) { result=nl_fix_replace(path,buffer+NL_FIX_RECENT_BYTES+1,written); if(!result) result=lines; }
    }
    free(buffer); return result;
}
/* Every *.lnk below DIRECTORY (at most NL_FIX_DEPTH levels; symbolic links
 * and other objects are skipped). Returns 0 or the first directory error;
 * per-file failures are reported and do not stop the walk. */
static inline int nl_fix_tree(const struct nl_fix_map *map,unsigned count,const char *directory,unsigned depth,
                              struct nl_fix_report *report,nl_fix_notice notice,void *context)
{
    if(depth>NL_FIX_DEPTH) return -E2BIG;
    struct stat parent;
    if(nl_fix_lstat(directory,&parent)) return -errno;
    if(!S_ISDIR(parent.st_mode)) return -ENOTDIR;
    DIR *dir=opendir(directory); if(!dir) return -errno;
    char *child=malloc(1024); if(!child) { closedir(dir); return -ENOMEM; }
    int error=0; struct dirent *entry;
    while(!error) {
        errno=0;entry=readdir(dir);
        if(!entry) { if(errno) error=-errno;break; }
        if(ciuki_walk_entry_view(entry)) continue;
        const char *name=entry->d_name; size_t n=strlen(name);
        if(!strcmp(name,".") || !strcmp(name,"..")) continue;
        int w=snprintf(child,1024,"%s/%s",directory,name);
        if(w<0 || w>=1024) { nl_fix_count(report,notice,context,directory,-ENAMETOOLONG); continue; }
        struct stat st;
        if(nl_fix_lstat(child,&st)) { nl_fix_count(report,notice,context,child,-errno);continue; }
        if(st.st_dev!=parent.st_dev) { nl_fix_count(report,notice,context,child,-EXDEV);continue; }
        if(S_ISDIR(st.st_mode)) {
            int nested=nl_fix_tree(map,count,child,depth+1,report,notice,context);
            if(nested) nl_fix_count(report,notice,context,child,nested);
            continue;
        }
        if(!S_ISREG(st.st_mode)) continue;
        if(n>8 && !strcasecmp(name+n-strlen(NL_FIX_BACKUP),NL_FIX_BACKUP)) {
            size_t k=strlen(child)-strlen(NL_FIX_BACKUP);child[k]=0;
            const char *lnk=ciuki_reg_suffix(child,".lnk");
            if(!lnk || lnk[-1]=='/') continue;
            struct stat current;
            if(nl_fix_lstat(child,&current) && errno==ENOENT)
                nl_fix_count(report,notice,context,child,nl_fix_link_file(map,count,child));
            continue;
        }
        const char *lnk=ciuki_reg_suffix(name,".lnk");
        if(!lnk || lnk==name) continue;
        nl_fix_count(report,notice,context,child,nl_fix_link_file(map,count,child));
    }
    free(child); closedir(dir);
    return error;
}
#endif
