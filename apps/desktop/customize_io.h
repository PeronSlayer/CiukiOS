/* SPDX-License-Identifier: MIT
 * Internal, shared shell/Control Panel storage adapter. No external symbols.
 * Readers publish complete snapshots; mutations never run in shell painters. */
#ifndef CIUKI_CUSTOMIZE_IO_H
#define CIUKI_CUSTOMIZE_IO_H
#include "../../sdk/private/namespace_walk.h"
#include "../../sdk/libreg/extfold.h"   /* fx-f9update round 5: extensions by the registry's folding */
#include "../../sdk/private/machine_folders.h"   /* fx-gta3: seed records in SETTINGS (50) */
#include "customize.h"
#include "shell_link.h"
#include "../files/operations.h"
#include "../libdeskui/deskui.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
/* The asynchronous shell worker and Files resolve the same registered verb,
 * Shell Link chain and DDE association. Never choose a viewer from a suffix. */
static inline int sh_open_path(const struct fm_vfs *fs,const char *path,int (*launch)(const struct desk_launch_record *))
{
    struct desk_launch_record *r=calloc(1,sizeof(*r));if(!r)return -ENOMEM;
    int result=fm_launch_resolve(fs,path,NULL,r);
    if(result>=0) { result=launch(r);if(result>=0)result=0; }
    free(r);return result;
}
static inline const char *sh_basename(const char *p)
{ const char *b=strrchr(p,'/'); return b ? b+1 : p; }
/* fx-startmenu: the extension a Start menu or Favorites row never shows,
 * its length (4) or 0: the Windows 98 classes with NeverShowExt, lnkfile
 * (.lnk), InternetShortcut (.url, Favorites) and piffile (.pif). */
static inline size_t sh_hidden_extension(const char *name)
{
    const char *p=ciuki_reg_suffix(name,".lnk");
    if (!p) p=ciuki_reg_suffix(name,".url");
    if (!p) p=ciuki_reg_suffix(name,".pif");
    return p && p>name ? strlen(p) : 0;
}
static inline int sh_join(char *out,size_t cap,const char *dir,const char *name)
{
    int n=snprintf(out,cap,"%s%s%s",dir,dir[0] && dir[strlen(dir)-1]=='/' ? "" : "/",name);
    return n<0 || (size_t)n>=cap ? -ENAMETOOLONG : 0;
}
static inline int sh_path_valid(const char *path)
{
    if (!path || path[0]!='/' || strlen(path)>=CFG_PATH_MAX) return 0;
    for (const char *p=path;*p;p++) {
        if ((unsigned char)*p<32 || *p==127) return 0;
        if (*p=='/' && p[1]=='.' && (p[2]=='/' || !p[2] || (p[2]=='.' && (p[3]=='/' || !p[3])))) return 0;
    }
    return 1;
}
static inline int sh_mkdirs(const char *path)
{
    char p[CFG_PATH_MAX];
    if (!sh_path_valid(path)) return -EINVAL;
    strcpy(p,path);
    for (char *q=p+1;;q++) if (*q=='/' || !*q) {
        char ch=*q; *q=0;
        if (mkdir(p,0777) && errno!=EEXIST) return -errno;
        *q=ch; if (!ch) break;
    }
    return 0;
}
static inline int sh_write_atomic(const char *path,const void *data,size_t n)
{
    char temp[CFG_PATH_MAX+32];
    int len=snprintf(temp,sizeof(temp),"%s.g20-%ld",path,(long)getpid());
    if (len<0 || (size_t)len>=sizeof(temp)) return -ENAMETOOLONG;
    int fd=open(temp,O_WRONLY|O_CREAT|O_EXCL,0666);
    if (fd<0) return -errno;
    int err=0; size_t at=0;
    while (at<n) { ssize_t w=write(fd,(const char *)data+at,n-at); if (w<=0) { err=w<0 ? errno : EIO; break; } at+=(size_t)w; }
    if (!err && fsync(fd)) err=errno;
    if (close(fd) && !err) err=errno;
    if (!err && rename(temp,path)) err=errno;
    if (err) unlink(temp);
    return -err;
}
/* fx-gta3: the shell's once-only seed records (the G20 Start menu seed, its fx-iconaudit, fx-areafix1
 * and fx-areafix2 migrations, the disk-tool links) are private state, never files in a Start menu
 * folder. Earlier releases wrote them there as dot files (".g20-seeded" ... in the All Users Start
 * Menu, ".fx-bc-disk-tools" in the user's Start Menu\Programs): the native menu skipped them, but
 * every other lister showed them (dir, Files, a Win32 program's FindFirstFile, the owner's trial of
 * 2026-12-08 after the Grand Theft Auto III setup). Windows 98 keeps such "already done" state out of
 * the Start menu (per user in HKEY_CURRENT_USER, per machine in HKEY_LOCAL_MACHINE: Resource Kit
 * chapter 31, Table 31.11); CiukiOS keeps it in the matching settings folder: the session's own
 * (the folder of its desktop.cfg: <profile>/Settings, or the machine folder of a profile-less
 * session) for the user's links, the machine SETTINGS folder (ID 50) for the All Users seed.
 * A record left in a Start menu folder by an earlier release counts as done, is copied to the new
 * record and removed, so an updated profile keeps its deleted links deleted and loses the dot file.
 * Decision: docs/validation/fx-gta3.md. */
#define SH_SEED_MACHINE_DIR "/system/settings"
/* <directory of SETTINGS_FILE>/start-menu-<WHAT>.seed */
static inline int sh_seed_record_at(char *out,size_t cap,const char *settings_file,const char *what)
{
    const char *slash=settings_file ? strrchr(settings_file,'/') : NULL;
    if (!slash || slash==settings_file || settings_file[0]!='/') return -EINVAL;
    int n=snprintf(out,cap,"%.*s/start-menu-%s.seed",(int)(slash-settings_file),settings_file,what);
    return n<0 || (size_t)n>=cap ? -ENAMETOOLONG : 0;
}
/* The machine record start-menu-<WHAT>.seed in this session's spelling of the SETTINGS folder. */
static inline int sh_seed_machine_record(char *out,size_t cap,const char *what)
{
    int e=sh_seed_record_at(out,cap,SH_SEED_MACHINE_DIR "/desktop.cfg",what);
    if (!e && ciuki_settings_respell(out,cap)) e=-ENAMETOOLONG;
    return e;
}
static inline int sh_seed_record_mark(const char *record)
{
    char dir[CFG_PATH_MAX];
    if (strlen(record)>=sizeof(dir)) return -ENAMETOOLONG;
    strcpy(dir,record);
    char *slash=strrchr(dir,'/');
    if (!slash || slash==dir) return -EINVAL;
    *slash=0;
    int e=sh_mkdirs(dir);
    return e ? e : sh_write_atomic(record,"1\n",2);
}
/* fx-gta3 round 2: the write was refused by the access policy (a Standard or Guest session writing a
 * machine folder, security_policy.c policy_check), not failed. */
static inline int sh_seed_access_refused(int e) { return e==-EACCES || e==-EPERM || e==-EROFS; }
/* 1: done (RECORD exists, or LEGACY, an earlier release's Start menu marker, which becomes RECORD and
 * is removed); 0: not yet; -errno. LEGACY may be NULL. The marker was a file; should an image show it
 * as a folder (the owner's listing of 2026-12-08 called it one), an empty folder is removed as well and
 * a folder holding anything is left alone, since that content would not be ours.
 * fx-gta3 round 2: when the session may not write RECORD (a Standard or Guest session and a machine
 * record in SETTINGS), LEGACY still means done and is kept, so nothing is re-seeded and no error is
 * shown; the first administrator session migrates it. */
static inline int sh_seed_record_check(const char *record,const char *legacy)
{
    struct stat st;
    int done=!stat(record,&st);
    if (!done && errno!=ENOENT) return -errno;
    if (legacy && !stat(legacy,&st)) {
        int e=done ? 0 : sh_seed_record_mark(record);
        if (sh_seed_access_refused(e)) return 1;
        if (e) return e;
        int folder=S_ISDIR(st.st_mode);
        if ((folder ? rmdir(legacy) : unlink(legacy)) && errno!=ENOENT &&
            !(folder && (errno==ENOTEMPTY || errno==EEXIST))) return -errno;
        return 1;
    }
    return done;
}
static inline int sh_shortcut_read(const char *path,struct desk_launch_record *r)
{
    FILE *f=fopen(path,"rb"); if (!f) return -errno;
    uint8_t *buf=malloc(DESK_LINK_BYTES+1); if (!buf) { fclose(f); return -ENOMEM; }
    size_t n=fread(buf,1,DESK_LINK_BYTES+1,f); int err=ferror(f) ? EIO : 0;
    if (fclose(f)) err=EIO;
    if (!err && !desk_link_decode(buf,(unsigned)n,r)) err=EINVAL;
    free(buf); return -err;
}
static inline int sh_url_read(const char *path,char *out,size_t cap)
{
    FILE *f=fopen(path,"rb");if (!f) return -errno;
    char line[1024];unsigned total=0;int result=-EINVAL,section=0;
    while (fgets(line,sizeof(line),f) && total<8192) {
        total+=(unsigned)strlen(line);line[strcspn(line,"\r\n")]=0;
        if (line[0]=='[') section=!strcasecmp(line,"[InternetShortcut]");
        if (section && !strncasecmp(line,"URL=",4)) {
            const char *url=line+4;size_t n=strlen(url);
            if (n>=cap) { result=-ENAMETOOLONG;break; }
            if (!strncasecmp(url,"http://",7) || !strncasecmp(url,"https://",8) || !strncasecmp(url,"ftp://",6)) { memcpy(out,url,n+1);result=0;break; }
        }
    }
    if (ferror(f)) result=-EIO;
    if (fclose(f)) result=-EIO;
    return result;
}
static inline int sh_shortcut_add(const char *folder,const char *target,const char *label,const char *args)
{
    struct desk_launch_record *r=calloc(1,sizeof(*r));
    uint8_t *bytes=malloc(DESK_LINK_BYTES);
    if (!r || !bytes) { free(r); free(bytes); return -ENOMEM; }
    int err=0;
    if (strchr(label,'/') || strchr(label,'\\') || !*label || !strcmp(label,".") || !strcmp(label,"..") || strlen(label)>58 ||
        strlen(target)>=sizeof(r->target) || (args && strlen(args)>=sizeof(r->arguments))) err=-EINVAL;
    if (!err) {
        snprintf(r->label,sizeof(r->label),"%s",label); snprintf(r->target,sizeof(r->target),"%s",target);
        if (args) snprintf(r->arguments,sizeof(r->arguments),"%s",args);
        r->show=1;
        if (!strncasecmp(target,"http://",7) || !strncasecmp(target,"https://",8) || !strncasecmp(target,"ftp://",6)) {
            if (strchr(target,'"')) err=-EINVAL;
            snprintf(r->arguments,sizeof(r->arguments),"\"%s\"",target);strcpy(r->target,"/Programs/netsurf");
        }
        /* Dragging a shortcut copies its actual target, arguments, icon and show mode. */
        const char *lnk=ciuki_reg_suffix(target,".lnk");
        if (lnk && lnk>target) err=sh_shortcut_read(target,r);
        snprintf(r->label,sizeof(r->label),"%s",label);
        unsigned n=err ? 0 : desk_link_encode(r,bytes,DESK_LINK_BYTES);
        if (!err && !n) err=-EINVAL;
        if (!err) err=sh_mkdirs(folder);
        char name[64],path[CFG_PATH_MAX]; snprintf(name,sizeof(name),"%s.lnk",label);
        if (!err) err=sh_join(path,sizeof(path),folder,name);
        if (!err) {
            /* Reserve the destination rather than replacing an existing shortcut. */
            int fd=open(path,O_WRONLY|O_CREAT|O_EXCL,0666);
            if (fd<0) err=-errno;
            else {
                if (close(fd)) err=-errno;
                if (!err) err=sh_write_atomic(path,bytes,n);
                if (err) unlink(path);
            }
        }
    }
    free(r); free(bytes); return err;
}
static inline int sh_name_valid(const char *name)
{
    if (!*name || name[0]=='.' || strlen(name)>=CFG_PATH_MAX || strchr(name,'/') || strchr(name,'\\')) return 0;
    for (;*name;name++) if ((unsigned char)*name<32 || *name==127) return 0;
    return 1;
}
static inline int sh_order_write(const struct sh_edit_request *r)
{
    char path[CFG_PATH_MAX];size_t n=0,cap=SH_FOLDER_ITEMS*(CFG_PATH_MAX+1)+1;
    if (r->count>SH_FOLDER_ITEMS || sh_join(path,sizeof(path),r->path,".order")) return -EINVAL;
    char *buf=malloc(cap);if (!buf) return -ENOMEM;
    int error=0;
    for (unsigned k=0;k<r->count;k++) {
        if (!sh_name_valid(r->order[k])) { error=-EINVAL;break; }
        int len=snprintf(buf+n,cap-n,"%s\n",r->order[k]);
        if (len<0 || (size_t)len>=cap-n) { error=-ENOSPC;break; }
        n+=(size_t)len;
    }
    if (!error) error=sh_write_atomic(path,buf,n);
    free(buf);return error;
}
/* The icon object of a Start menu / toolbar entry (libdeskui icon_map.c keys): folders by their well-known
 * name, shortcuts by their target (/Programs/<name> or a Windows path), documents by extension. */
static inline void sh_object_set(char *out,const char *kind,const char *name)
{
    int n=snprintf(out,sizeof(((struct sh_folder_item *)0)->icon),"%s%s",kind,name);
    if (n<0 || (size_t)n>=sizeof(((struct sh_folder_item *)0)->icon)) out[0]=0;
}
static inline void sh_object_ext(char *out,const char *name)
{
    const char *base=name,*p;
    for (p=name;*p;p++) if (*p=='/' || *p=='\\') base=p+1;
    const char *dot=strrchr(base,'.');
    if (!dot || dot==base || !dot[1] || strlen(dot)>10) { out[0]=0; return; }
    char ext[16]; size_t k=0;
    for (;dot[k] && k<sizeof(ext)-1;k++) ext[k]=(char)(dot[k]>='A' && dot[k]<='Z' ? dot[k]+32 : dot[k]);
    ext[k]=0; sh_object_set(out,"type:",ext);
}
static inline void sh_item_icon(struct sh_folder_item *e,int is_dir,size_t len)
{
    e->icon[0]=0; e->own_icon=0;
    /* fx-exeicons: decided here, on the worker, by the shortcut's or
     * program's resources; the shell extracts the pixels asynchronously. */
    char type_key[DU_FILE_ICON_KEY];   /* filesperf3: a registered type's DefaultIcon too (resolved by the path) */
    if (!is_dir && (du_file_icon_candidate(sh_basename(e->path),0) || du_file_icon_type_key(sh_basename(e->path),type_key,sizeof(type_key)))) {
        struct du_icon_source *src=malloc(sizeof(*src));
        if (src && du_file_icon_resolve(e->path,0,src)>0) e->own_icon=1;
        free(src);
    }
    if (is_dir) {
        static const struct { const char *label,*object; } known[]={
            {"Accessories","menu:accessories"},{"System Tools","menu:system-tools"},{"Games","menu:games"}, /* l10n-ignore */
            {"Communications","menu:communications"},{"Entertainment","menu:entertainment"}, /* l10n-ignore */
            {"Developer","menu:development"},{"Multimedia","menu:multimedia"},{"Internet","menu:internet"},{"Office","menu:office"}};
        for (unsigned k=0;k<sizeof(known)/sizeof(*known);k++) if (!strcasecmp(e->label,known[k].label)) { strcpy(e->icon,known[k].object);return; }
        return;
    }
    const char *name=sh_basename(e->path);
    if (!ciuki_reg_suffix(name,".lnk")) {
        if (len>4 && !strcasecmp(name+len-4,".url")) strcpy(e->icon,"program:netsurf"); else sh_object_ext(e->icon,name);
        return;
    }
    struct desk_launch_record *r=calloc(1,sizeof(*r));
    if (!r) return;
    if (!sh_shortcut_read(e->path,r)) {
        const char *t=r->target;
        if (!strncasecmp(t,"http://",7) || !strncasecmp(t,"https://",8) || !strncasecmp(t,"ftp://",6)) strcpy(e->icon,"program:netsurf");
        else {
            const char *base=t; for (const char *p=t;*p;p++) if (*p=='/' || *p=='\\') base=p+1;
            char program[32]; size_t k=0;
            const char *dot=strrchr(base,'.');
            int native=!strncmp(t,"/Programs/",10);
            int executable=native || (dot && (!strcasecmp(dot,".exe") || !strcasecmp(dot,".com") || !strcasecmp(dot,".elf")));
            if (!dot && !native) strcpy(e->icon,"type:folder");   /* a folder shortcut */
            else if (executable) {
                for (const char *p=base;*p && *p!='.' && k<sizeof(program)-1;p++) program[k++]=(char)(*p>='A' && *p<='Z' ? *p+32 : *p);
                program[k]=0;
                char tool[24];
                if (!strcmp(program,"dosbox") && r->arguments[0]) sh_object_set(e->icon,"menu:","game");   /* a bundled DOS game */
                else if (native && !strcmp(program,"files") && du_icon_disk_tool(r->arguments,tool,sizeof(tool))) strcpy(e->icon,tool);   /* fx-iconaudit */
                else if (native && du_icon_collect_logs(t,r->arguments)) strcpy(e->icon,du_icon_collect_logs(t,r->arguments));   /* fx-startcollect */
                else if (k) sh_object_set(e->icon,"program:",program);
            } else sh_object_ext(e->icon,base);
        }
    }
    free(r);
}
static inline struct fm_meta sh_stat_meta(const struct stat *st)
{
    return (struct fm_meta){.type=S_ISDIR(st->st_mode) ? FM_DIR : S_ISREG(st->st_mode) ? FM_FILE : FM_OTHER,
        .size=(uint64_t)st->st_size,.ino=(uint64_t)st->st_ino,.dev=(uint32_t)st->st_dev,
        .mode=(uint32_t)st->st_mode,.modified=(int64_t)st->st_mtime};
}
static inline void sh_folder_scan(struct sh_folder_snapshot *s,unsigned folder)
{
    const char *path=s->folders[folder]; if (!*path) return;
    struct stat parent; if (!stat(path,&parent)) { s->folder_meta[folder]=sh_stat_meta(&parent); s->folder_meta_known[folder]=1; }
    DIR *dir=opendir(path); if (!dir) return;
    unsigned first=s->count;
    struct dirent *de;
    while ((de=readdir(dir))) {
        int start_root=folder==SH_ROOT_START || folder==SH_ROOT_USER_START;
        if (!sh_name_valid(de->d_name) || (start_root && !strcasecmp(de->d_name,"Programs"))) continue;
        /* fx-startmenu: a cut marks this folder only (its menu's Open Folder). */
        if (s->count>=SH_ENTRIES || s->count-first>=SH_MENU_FOLDER_ITEMS) { s->truncated=1; s->cut[folder]=1; continue; }
        struct sh_folder_item *e=&s->entries[s->count];
        if (sh_join(e->path,sizeof(e->path),path,de->d_name)) { s->truncated=1; s->cut[folder]=1; continue; }
        struct stat st; if (stat(e->path,&st)) continue;
        e->meta=sh_stat_meta(&st); e->meta_known=1;
        int is_dir=S_ISDIR(st.st_mode); size_t len=strlen(de->d_name);
        if ((start_root || folder==SH_ROOT_PROGRAMS || folder==SH_ROOT_USER_PROGRAMS) && !is_dir &&
            !ciuki_reg_suffix(de->d_name,".lnk")) continue;
        e->parent=(int)folder; e->folder=-1;
        snprintf(e->label,sizeof(e->label),"%.*s",(int)(is_dir ? len : len-sh_hidden_extension(de->d_name)),de->d_name);
        if (is_dir) {
            if (s->folders_count>=SH_FOLDERS) { s->truncated=1; s->cut[folder]=1; continue; }
            e->folder=(int)s->folders_count;
            strcpy(s->folders[s->folders_count++],e->path);
        }
        sh_item_icon(e,is_dir,len);
        s->count++;
    }
    closedir(dir);
    /* fx-iconaudit: groups before shortcuts, each by name, as the Windows 98
     * Programs menu (Accessories, StartUp, ... then Windows Explorer); a
     * folder's .order (the user's own arrangement) still wins below. */
    for (unsigned k=first+1;k<s->count;k++) {
        struct sh_folder_item e=s->entries[k]; unsigned j=k;
        while (j>first && ((s->entries[j-1].folder<0 && e.folder>=0) ||
               ((s->entries[j-1].folder>=0)==(e.folder>=0) && strcasecmp(s->entries[j-1].label,e.label)>0))) { s->entries[j]=s->entries[j-1];j--; }
        s->entries[j]=e;
    }
    char order[CFG_PATH_MAX]; if (sh_join(order,sizeof(order),path,".order")) return;
    FILE *f=fopen(order,"rb"); if (!f) return;
    s->ordered[folder]=1;
    unsigned pos=first; char name[CFG_PATH_MAX+1];
    while (pos<s->count && fgets(name,sizeof(name),f)) {
        name[strcspn(name,"\r\n")]=0;
        for (unsigned k=pos;k<s->count;k++) if (!strcmp(sh_basename(s->entries[k].path),name)) {
            struct sh_folder_item e=s->entries[k];
            memmove(s->entries+pos+1,s->entries+pos,(k-pos)*sizeof(e)); s->entries[pos++]=e; break;
        }
    }
    fclose(f);
}
/* user_programs (fx-acc4): the session's own Start Menu\Programs, or NULL/""
 * without a profile; the All Users folder itself is never scanned twice. */
/* fx-animfluid round 3: the root folders alone (no directory is read), so
 * the Start menu worker can arm its change watches on them before the scan
 * (customize_runtime.inc custom_watch_arm). */
static inline void sh_snapshot_roots(struct sh_folder_snapshot *s,const struct ciuki_settings *cfg,const char *user_programs)
{
    memset(s,0,sizeof(*s)); s->folders_count=SH_ROOTS;
    char marker[CFG_PATH_MAX],quick[CFG_PATH_MAX],links[CFG_PATH_MAX];
    /* fx-gta3: the G20 seed record (sh_seed_record_check), or an earlier release's marker. */
    struct stat seeded;
    s->native_seeded=(!sh_seed_machine_record(marker,sizeof(marker),"g20") && !stat(marker,&seeded)) ||
        (snprintf(marker,sizeof(marker),"%s/.g20-seeded",sh_start_folder())<(int)sizeof(marker) && !stat(marker,&seeded));
    const char *roots[]={sh_start_folder(),sh_programs_folder(),sh_quick_folder(quick,sizeof(quick)),sh_links_folder(links,sizeof(links)),sh_desktop_folder()};
    for (unsigned k=0;k<SH_ROOT_CUSTOM;k++) snprintf(s->folders[k],CFG_PATH_MAX,"%s",roots[k]);
    for (unsigned k=0;k<CFG_TOOLBARS;k++) strcpy(s->folders[SH_ROOT_CUSTOM+k],cfg->toolbar_folder[k]);
    sh_favorites_path(s->folders[SH_ROOT_FAVORITES],CFG_PATH_MAX);
    if (user_programs && *user_programs && strlen(user_programs)<CFG_PATH_MAX && sh_path_valid(user_programs) &&
        strcasecmp(user_programs,sh_programs_folder())) {
        strcpy(s->folders[SH_ROOT_USER_PROGRAMS],user_programs);
        /* fx-startmenu: the user's Start Menu is the folder holding that
         * Programs (users.c: <profile>\Start Menu\Programs), never All Users'. */
        char *user_start=s->folders[SH_ROOT_USER_START];
        strcpy(user_start,user_programs);
        char *slash=strrchr(user_start,'/');
        if (!slash || slash==user_start || strcasecmp(slash+1,"Programs") || (*slash=0,!strcasecmp(user_start,sh_start_folder())))
            user_start[0]=0;
    }
}
/* fx-startmenu round 2 (review M1): the order in which sub-folders take the
 * snapshot's SH_ENTRIES/SH_FOLDERS. Every root's own level is read first,
 * as before (the desktop icons and the toolbars' buttons come from it:
 * shell.c shortcut_icon, compositor.c toolbar_push); then the sub-folders, breadth first within
 * each class: the Start menu's four roots, the taskbar toolbars, Favorites,
 * the shared Desktop. Before, one breadth-first queue over every root let an
 * imported bookmark collection (20 Favorites folders x 25 Internet
 * shortcuts) or a folder tree on the Desktop use up the entries at depth 1,
 * and a setup's depth-2 group (Rockstar Games\GTAIII) showed only
 * "More... Open Folder" (the boot-156 symptom, reviewer probe). */
static inline unsigned sh_root_class(unsigned root)
{
    if (root==SH_ROOT_START || root==SH_ROOT_PROGRAMS || root==SH_ROOT_USER_PROGRAMS || root==SH_ROOT_USER_START) return 0;
    return root==SH_ROOT_FAVORITES ? 2 : root==SH_ROOT_DESKTOP ? 3 : 1;
}
static inline void sh_snapshot_scan(struct sh_folder_snapshot *s)
{
    unsigned char top[SH_FOLDERS];   /* the root each folder lies under */
    unsigned roots=s->folders_count<SH_FOLDERS ? s->folders_count : SH_FOLDERS;
    for (unsigned k=0;k<roots;k++) {
        unsigned before=s->folders_count;
        top[k]=(unsigned char)k;
        sh_folder_scan(s,k);
        for (unsigned f=before;f<s->folders_count;f++) top[f]=(unsigned char)k;
    }
    for (unsigned pass=0;pass<4;pass++)
        for (unsigned k=roots;k<s->folders_count;k++) {   /* folders_count grows: this class's new folders follow */
            if (sh_root_class(top[k])!=pass) continue;
            unsigned before=s->folders_count;
            sh_folder_scan(s,k);
            for (unsigned f=before;f<s->folders_count;f++) top[f]=top[k];
        }
}
static inline void sh_snapshot_load_user(struct sh_folder_snapshot *s,const struct ciuki_settings *cfg,const char *user_programs)
{ sh_snapshot_roots(s,cfg,user_programs); sh_snapshot_scan(s); }
static inline void sh_snapshot_load(struct sh_folder_snapshot *s,const struct ciuki_settings *cfg)
{ sh_snapshot_load_user(s,cfg,NULL); }
/* fx-settings-save: the recent documents list is per user ($HOME/recent.lst,
 * libdeskui du_recent_file: the profile's Documents in a session, as Windows
 * keeps Recent in the profile); SH_RECENT_FILE is the profile-less one. */
static inline const char *sh_recent_path(char *out,size_t cap)
{
    const char *home=getenv("HOME");
    /* fx-layout L5: a native session keeps the list in its Recent folder
     * (contract folder 24), where libdeskui du_recent_file writes it. */
    const char *root=profile_root_path();
    if (profile_native(root)) {
        int w=snprintf(out,cap,"%s%s/recent.lst",root,nl_name_profile_suffix(24,true));
        if (w<=0 || (size_t)w>=cap) return SH_RECENT_FILE;
        /* A migrated profile's list is still in Documents until the first
         * program stores it again (libdeskui recent.c). */
        struct stat st;
        if (stat(out,&st) && errno==ENOENT) {
            char legacy[CFG_PATH_MAX];
            int v=snprintf(legacy,sizeof(legacy),"%s%s/recent.lst",root,nl_name_profile_suffix(6,true));
            if (v>0 && (size_t)v<sizeof(legacy) && (size_t)v<cap && !stat(legacy,&st)) memcpy(out,legacy,(size_t)v+1);
        }
        return out;
    }
    /* Only a profile session's HOME (never a host or bootstrap HOME). */
    if (!home || strncmp(home,"/Windows/Profiles/",18) || strstr(home,"/..")) return SH_RECENT_FILE;
    size_t n=strlen(home);
    int w=snprintf(out,cap,"%s%srecent.lst",home,n && home[n-1]=='/' ? "" : "/");
    return w>0 && (size_t)w<cap ? out : SH_RECENT_FILE;
}
static inline int sh_recent_clear(const char *path)
{ return unlink(path) && errno!=ENOENT ? -errno : 0; }
static inline int sh_menu_remove(const char *path,unsigned depth)
{
    if (!sh_path_valid(path) || depth>16) return -EINVAL;
    int view=ciuki_walk_path_view(path);if(view)return view<0?view:-EBUSY;
    struct stat st;if (stat(path,&st)) return -errno;
    if (!S_ISDIR(st.st_mode)) return unlink(path) ? -errno : 0;
    DIR *dir=opendir(path);if (!dir) return -errno;
    int err=0;unsigned count=0;struct dirent *de;
    while (!err && (de=readdir(dir))) {
        if(ciuki_walk_entry_view(de)) continue;
        if (!strcmp(de->d_name,".") || !strcmp(de->d_name,"..")) continue;
        if (++count>SH_ENTRIES) { err=-E2BIG;break; }
        char child[CFG_PATH_MAX];err=sh_join(child,sizeof(child),path,de->d_name);
        if (!err) err=sh_menu_remove(child,depth+1);
    }
    closedir(dir);
    return err ? err : rmdir(path) ? -errno : 0;
}
static inline int sh_item_validate(const struct desk_file_item *item)
{
    if (!item->path[0]) return 0;
    struct stat st; if (stat(item->path,&st)) return -errno;
    struct fm_meta meta=sh_stat_meta(&st);
    /* fx-deskbasics: a desktop row's capture holds the listing's metadata,
     * whose device is unknown (0) on CiukiOS (folder.c item_validate). */
    return item->known && (meta.type!=item->meta.type || (item->meta.dev && meta.dev!=item->meta.dev)) ? -ESTALE : 0;
}
static inline int sh_edit_apply(const struct sh_edit_request *r)
{
    int error=sh_item_validate(&r->item); if (error) return error;
    error=sh_item_validate(&r->destination_item); if (error) return error;
    for (unsigned i=0;i<r->sources_count && i<SH_FOLDER_ITEMS;i++) {
        error=sh_item_validate(&r->source_items[i]); if (error) return error;
    }
    switch (r->operation) {
    case SH_EDIT_ADD:
        if (r->sources_count) {
            if (r->sources_count>SH_FOLDER_ITEMS) return -E2BIG;
            for (unsigned k=0;k<r->sources_count;k++) {
                char label[64];snprintf(label,sizeof(label),"%.*s",58,sh_basename(r->sources[k]));
                char *lnk=(char *)ciuki_reg_suffix(label,".lnk");if (lnk && lnk>label) *lnk=0;
                int err=sh_shortcut_add(r->destination,r->sources[k],label,NULL);
                if (err) return err;
            }
            return 0;
        }
        /* A second shortcut to the same program is "Name (2)", never an error (Explorer's unique name). */
        for (unsigned n=1;n<10;n++) {
            char label[64];
            if (n==1) snprintf(label,sizeof(label),"%s",r->name); else snprintf(label,sizeof(label),"%.50s (%u)",r->name,n);
            int err=sh_shortcut_add(r->destination,r->path,label,r->arguments[0] ? r->arguments : NULL);
            if (err!=-EEXIST) return err;
        }
        return -EEXIST;
    case SH_EDIT_DELETE: return sh_menu_remove(r->path,0);
    case SH_EDIT_RENAME: {
        char parent[CFG_PATH_MAX],path[CFG_PATH_MAX];
        if (!sh_name_valid(r->name) || strlen(r->path)>=sizeof(parent)) return -EINVAL;
        strcpy(parent,r->path); char *last=strrchr(parent,'/'); if (!last) return -EINVAL; *last=0;
        char name[68];snprintf(name,sizeof(name),"%s",r->name);
        size_t old_len=strlen(r->path),new_len=strlen(name),hidden=sh_hidden_extension(r->path);
        /* fx-startmenu: the row showed the name without its hidden extension
         * (.lnk, .url, .pif); the renamed file keeps it. */
        if (hidden && (new_len<4 || strcasecmp(name+new_len-4,r->path+old_len-4))) {
            if (new_len>58) return -ENAMETOOLONG;
            strcat(name,r->path+old_len-4);
        }
        if (!sh_path_valid(r->path) || sh_join(path,sizeof(path),parent,name)) return -EINVAL;
        struct stat st; if (!stat(path,&st)) return -EEXIST;
        return rename(r->path,path) ? -errno : 0;
    }
    case SH_EDIT_ORDER: return sh_order_write(r);
    case SH_EDIT_CLEAR: { char recent[CFG_PATH_MAX]; return sh_recent_clear(sh_recent_path(recent,sizeof(recent))); }
    case SH_EDIT_TOOLBAR: { struct stat st; if (!sh_path_valid(r->path)) return -EINVAL;return stat(r->path,&st) ? -errno : S_ISDIR(st.st_mode) ? 0 : -ENOTDIR; }
    default: return 0;
    }
}
/* Existing shell-only entries form the older tail. Apps' list is newest first. */
static inline int sh_recent_merge(struct ciuki_settings *cfg,const char *path)
{
    FILE *f=fopen(path,"rb"); if (!f) return errno==ENOENT ? 0 : -errno;
    char (*paths)[CFG_PATH_MAX]=calloc(CFG_RECENT_MAX,CFG_PATH_MAX);
    if (!paths) { fclose(f); return -ENOMEM; }
    unsigned count=0; char line[1024];
    while (fgets(line,sizeof(line),f)) {
        size_t n=strcspn(line,"\r\n");
        if (line[n]==0 && !feof(f)) { int ch; while ((ch=fgetc(f))!=EOF && ch!='\n') {} continue; }
        line[n]=0;
        if (!n || n>=CFG_PATH_MAX || !sh_path_valid(line)) continue;
        int found=0; for (unsigned k=0;k<count;k++) if (!strcmp(paths[k],line)) found=1;
        if (!found && count<CFG_RECENT_MAX) strcpy(paths[count++],line);
    }
    int err=ferror(f) ? -EIO : 0; fclose(f);
    if (!err) {
        for (unsigned i=0;i<cfg->recent_count && count<CFG_RECENT_MAX;i++) {
            int found=0; for (unsigned k=0;k<count;k++) if (!strcmp(paths[k],cfg->recent[i])) found=1;
            if (!found) strcpy(paths[count++],cfg->recent[i]);
        }
        memcpy(cfg->recent,paths,CFG_RECENT_MAX*CFG_PATH_MAX);cfg->recent_count=count;
    }
    free(paths);return err;
}
#endif
