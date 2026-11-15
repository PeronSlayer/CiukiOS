/* SPDX-License-Identifier: MIT
 * Paths inherited by native children. No global environment mutation. */
#ifndef CIUKI_NATIVE_PROFILE_H
#define CIUKI_NATIVE_PROFILE_H
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <strings.h>
#include <sys/stat.h>
#include "profile_folders.h"
#include "profile_path.h"
#include "../../src/shared/native_locations.h"
static inline const char *profile_home(void)
{
    const char *active=getenv("CIUKI_PROFILE");
    const char *s=active && *active ? getenv("HOME") : NULL;
    return s && s[0]=='/' && strlen(s)<96 ? s : "/Documents";
}
static inline const char *profile_settings(void)
{
    const char *s=getenv("CIUKI_SETTINGS");
    return s && s[0]=='/' && strlen(s)<128 ? s : "/system/settings/desktop.cfg";
}
#include <strings.h>
/* fx-layout L5: the session's layout, from its committed profile root
 * (docs/validation/fx-layout.md R3-5). Declared below. */
static inline const char *profile_root_path(void);
static inline bool profile_native(const char *root);
/* <Documents>/<child> on a layout-0 session. On a native session the
 * folders Windows 98 kept inside My Documents are the profile's own
 * (contract folder table: Desktop 5, Pictures 8, Music 9, Videos 10); any
 * other child stays below Documents. CHILD may continue with "/more". */
static inline void profile_child(char *out,size_t cap,const char *child)
{
    const char *root=profile_root_path();
    if(profile_native(root)) {
        static const struct { const char *name; uint32_t id; } moved[]={{"Desktop",5},{"Pictures",8},{"Music",9},{"Videos",10}};
        for(unsigned i=0;i<sizeof(moved)/sizeof(*moved);i++) {
            size_t n=strlen(moved[i].name);
            if(!strncasecmp(child,moved[i].name,n) && (!child[n] || child[n]=='/')) {
                snprintf(out,cap,"%s%s%s",root,nl_name_profile_suffix(moved[i].id,true),child+n);
                return;
            }
        }
    }
    snprintf(out,cap,"%s/%s",profile_home(),child);
}
/* sec-user-05: the session's committed profile root and private temporary
 * directory as the kernel launch generated them (USERPROFILE, TMPDIR below
 * /Windows/Profiles). Locations only, never an authority: the kernel checks
 * every access. A profile-less process gets NULL and the machine /tmp. */
static inline const char *profile_root_path(void)
{
    const char *s=getenv("USERPROFILE");
    if(!s || strlen(s)>=64) return NULL;
    if(!strncmp(s,"/CiukiOS/Users/",15)) {
        char padded[64]={0}; memcpy(padded,s,strlen(s));
        return nl_location_native_root(padded)?s:NULL;
    }
    return !strncmp(s,"/Windows/Profiles/",18) && s[18] && !strchr(s+18,'/') && !strstr(s,"/..") ? s : NULL;
}
static inline bool profile_native(const char *root)
{ return root && !strncmp(root,"/CiukiOS/Users/",15); }
static inline const char *profile_common_folder(uint32_t id)
{ return nl_name_machine_path(id,profile_native(profile_root_path())); }
/* fx-layout L5: the session's location of one immutable folder ID of the
 * contract table (config/native-layout-folders.json): 4-32 below the
 * committed profile root, 33-88 the machine folders. NULL when the folder
 * has no location in this session's layout (no profile; no layout-0
 * default such as Downloads) or does not fit. A location, never a right. */
static inline const char *profile_location(uint32_t id,char *out,size_t cap)
{
    const char *root=profile_root_path(),*path=NULL;
    int n=-1;
    if(id>=4 && id<=32) {
        path=root ? nl_name_profile_suffix(id,profile_native(root)) : NULL;
        if(path) n=snprintf(out,cap,"%s%s",root,path);
    } else if((path=nl_name_machine_path(id,profile_native(root)))) n=snprintf(out,cap,"%s",path);
    return n>=0 && (size_t)n<cap ? out : NULL;
}
/* A machine folder that keeps its layout-0 spelling LEGACY (the literal the
 * consumer used before fx-layout, returned unchanged on layout 0) and is
 * the native folder ID on a native session. */
static inline const char *profile_machine_folder(uint32_t id,const char *legacy)
{
    const char *native=profile_native(profile_root_path()) ? nl_name_machine_path(id,true) : NULL;
    return native ? native : legacy;
}
/* As profile_machine_folder, plus "/CHILD" (NULL or "": none); OUT on
 * success, LEGACY_PATH (the complete layout-0 literal) otherwise. */
static inline const char *profile_machine_child(uint32_t id,const char *child,const char *legacy_path,char *out,size_t cap)
{
    const char *native=profile_native(profile_root_path()) ? nl_name_machine_path(id,true) : NULL;
    if(!native) return legacy_path;
    int n=snprintf(out,cap,"%s%s%s",native,child && *child ? "/" : "",child ? child : "");
    return n>=0 && (size_t)n<cap ? out : legacy_path;
}
/* <profile><application data>/<leaf> for this session's layout (roaming:
 * contract folder 16, otherwise local 17), nothing created; 0 without a
 * profile or when it does not fit. */
static inline int profile_appdata(char *out,size_t cap,const char *leaf,int roaming)
{
    const char *root=profile_root_path();
    int n=root ? snprintf(out,cap,"%s%s/%s",root,nl_name_profile_suffix(roaming?16:17,profile_native(root)),leaf) : -1;
    return n>=0 && (size_t)n<cap;
}
/* The session's Pictures folder: <Documents>/Pictures on layout 0
 * (DOCUMENTS, or the shared /Documents without a profile), the profile's
 * own Pictures (contract folder 8) on a native session. */
static inline void profile_pictures(char *out,size_t cap,const char *documents)
{
    const char *root=profile_root_path();
    if(profile_native(root)) snprintf(out,cap,"%s%s",root,nl_name_profile_suffix(8,true));
    else snprintf(out,cap,"%s/Pictures",documents && *documents ? documents : "/Documents");
}
/* profile_path_tail: profile_path.h (no <sys/stat.h>, for headers included
 * by programs that have members named stat). */
/* The contract folder ID that PATH names in this native session (exact
 * path, compared without case), or 0: no native session, or not a known
 * folder. Used for display labels only; a directory is never renamed. */
static inline uint32_t profile_folder_id(const char *path)
{
    const char *root=profile_root_path();
    if(!path || !profile_native(root)) return 0;
    size_t r=strlen(root);
    if(!strncasecmp(path,root,r) && (!path[r] || path[r]=='/')) {
        for(uint32_t id=4;id<=32;id++) {
            const char *suffix=nl_name_profile_suffix(id,true);
            if(suffix && !strcasecmp(path+r,suffix)) return id;
        }
        return 0;
    }
    if(!strcasecmp(path,"/CiukiOS/Users")) return 3;
    for(uint32_t id=33;id<=88;id++) {
        const char *machine=nl_name_machine_path(id,true);
        if(machine && !strcasecmp(path,machine)) return id;
    }
    return 0;
}
static inline const char *profile_temp(void)
{
    const char *root=profile_root_path(),*s=getenv("TMPDIR");
    if(!root)return "/tmp";
    size_t n=strlen(root);
    if(s && !strncmp(s,root,n) && s[n]=='/' && strlen(s)<160 && !strstr(s,"/.."))return s;
    static char derived[128];
    snprintf(derived,sizeof(derived),"%s%s",root,nl_name_profile_suffix(18,profile_native(root)));
    return derived;
}
/* fx-hlis5: <profile>/Local Settings/Temp exists for the whole session, as
 * on Windows 2000/XP, where every profile is a copy of Default User and
 * Local Settings\Temp holds the user's temporary files (Microsoft, "User
 * Profile Structure", Windows Server 2003 Technical Reference). Windows
 * programs take it for granted: GetTempPath "does not verify that the path
 * exists" (Microsoft Learn, GetTempPathA), and InstallShield 5's bootstrap
 * writes its engine there directly. No account service skeleton creates it
 * (apps/accounts owner_kernel.c), so a fresh profile had none and the
 * Half-Life setup stopped at "unable to create a temporary file" (QEMU,
 * image c02b6731). Missing components of TEMP below the committed root are
 * created here, owner-only, when the session's desktop loads the profile;
 * anything outside the root, a ".." or a file in the way is refused. */
static inline int profile_temp_ready_at(const char *root,const char *temp)
{
    size_t r=root ? strlen(root) : 0,n=temp ? strlen(temp) : 0;
    if(!r || n<=r+1 || n>=200 || strncmp(temp,root,r) || temp[r]!='/' || strstr(temp,"/..")) { errno=EINVAL; return -1; }
    char path[200]; memcpy(path,temp,n+1);
    for(size_t i=r+1;i<=n;i++) {
        if(i<n && path[i]!='/') continue;
        if(path[i-1]=='/') continue;
        char c=path[i]; path[i]=0; struct stat st; int failed=0;
        if(!stat(path,&st)) { if(!S_ISDIR(st.st_mode)) { errno=ENOTDIR; failed=1; } }
        else if(errno!=ENOENT) failed=1;
        else if(mkdir(path,0700)) {
            if(errno!=EEXIST || stat(path,&st)) failed=1;
            else if(!S_ISDIR(st.st_mode)) { errno=ENOTDIR; failed=1; }
        }
        path[i]=c; if(failed) return -1;
    }
    return 0;
}
/* sec-sysvc2: the one per-user log folder below Local Settings\Application
 * Data, the kernel log service's USER scope (src/kernel/fs/sysvc.h
 * SYSVC_USER_LOGS): NETSURF.LOG and the crash reports CRASHn.TXT (native)
 * and WCRASHn.TXT (Win32). Programs reach it through the service; this name
 * is for the fallback when the service is absent (ENOSYS, ENODEV). */
#define PROFILE_LOGS "CiukiOS/Logs"
/* <profile>/Local Settings/Application Data/<leaf> (or Application Data
 * when roaming), missing folders created inside the profile; NULL without a
 * profile session or when the folder cannot be made. Per-user logs, crash
 * reports and application state go here, never into machine log folders. */
static inline const char *profile_data(char *out,size_t cap,const char *leaf,int roaming)
{
    const char *root=profile_root_path();
    int n=root ? snprintf(out,cap,"%s%s/%s",root,nl_name_profile_suffix(roaming?16:17,profile_native(root)),leaf) : -1; /* l10n-ignore */
    if(n<0 || (size_t)n>=cap)return NULL;
    for(char *p=out+1;;p++){
        if(*p && *p!='/')continue;
        char c=*p;*p=0;struct stat st;
        int ok=!stat(out,&st) ? S_ISDIR(st.st_mode) : errno==ENOENT && (!mkdir(out,0700) || errno==EEXIST);
        *p=c;if(!ok)return NULL;if(!c)return out;
    }
}
/* sec-user-05: <profile>/<leaf> of a kernel profile session (the user's
 * Start Menu/Programs, Documents/Desktop, StartUp); 0 without a profile or
 * when it does not fit. */
static inline int profile_folder(char *out,size_t cap,const char *leaf)
{
    const char *root=profile_root_path(); char path[192];
    if(profile_native(root)) {
        for(unsigned id=4;id<=32;id++) {
            const char *old=nl_name_profile_suffix(id,false);
            if(old && *old && !strcmp(leaf,old+1)) { leaf=nl_name_profile_suffix(id,true)+1; break; }
        }
    }
    int n=root ? snprintf(path,sizeof(path),"%s/%s",root,leaf) : -1;
    if(n<0 || (size_t)n>=sizeof(path) || (size_t)n>=cap)return 0;
    memcpy(out,path,(size_t)n+1);return 1;
}
/* fx-deskbasics: the profile's standard folders (profile_folders.h) on the
 * POSIX table, with the calling process's subject: the session desktop at
 * logon and Files before it opens one of them. Returns the number created
 * or a negative errno. */
static inline int profile_posix_kind(void *ctx,const char *path)
{
    (void)ctx; struct stat st;
    if(!stat(path,&st)) return S_ISDIR(st.st_mode) ? 1 : -ENOTDIR;
    return errno==ENOENT ? 0 : -errno;
}
static inline int profile_posix_mkdir(void *ctx,const char *path) { (void)ctx; return mkdir(path,0700) ? -errno : 0; }
static inline int profile_folders_ready_at(const char *root)
{
    struct profile_folder_io io={NULL,profile_posix_kind,profile_posix_mkdir};
    return profile_folders_repair_io(&io,root);
}
/* The session's own standard folder that path names (compared without case,
 * as FAT does), or 0. Files recreates such a folder before it opens it, as
 * the Windows shell does for its special folders (SHGetFolderPath with
 * CSIDL_FLAG_CREATE); any other missing folder stays an error. */
static inline int profile_shell_folder_path(const char *path)
{
    const char *root=profile_root_path(); size_t n=root ? strlen(root) : 0;
    if(!n || !path || strncasecmp(path,root,n) || path[n]!='/' || strstr(path,"/.."))return 0;
    unsigned count=0; const char *const *set=profile_shell_folder_set(root,&count);
    for(unsigned i=0;set && i<count;i++) if(!strcasecmp(path+n+1,set[i]))return 1;
    return 0;
}
/* Appends HOME and TMPDIR and, in a profile session, USERPROFILE, TEMP and
 * TMP (at most five entries) at env[at]; returns the new count. The caller
 * terminates the array. Win32 startup DOS-spells the profile values. */
struct profile_env { char home[112], tmpdir[176], root[112], temp[176], tmp[176]; };
static inline unsigned profile_env_add(struct profile_env *s,char **env,unsigned at)
{
    const char *root=profile_root_path(),*temp=profile_temp();
    snprintf(s->home,sizeof(s->home),"HOME=%s",profile_home());
    snprintf(s->tmpdir,sizeof(s->tmpdir),"TMPDIR=%s",temp);
    env[at++]=s->home;env[at++]=s->tmpdir;
    if(root){
        snprintf(s->root,sizeof(s->root),"USERPROFILE=%s",root);
        snprintf(s->temp,sizeof(s->temp),"TEMP=%s",temp);
        snprintf(s->tmp,sizeof(s->tmp),"TMP=%s",temp);
        env[at++]=s->root;env[at++]=s->temp;env[at++]=s->tmp;
    }
    return at;
}
#endif
