/* Installed-program inventory and bounded removal. SPDX-License-Identifier: MIT */
#include "../../sdk/private/namespace_walk.h"
#include "../../sdk/libreg/extfold.h"   /* fx-f9update round 5: extensions by the registry's folding */
#include "../../sdk/private/machine_folders.h" /* fx-folderids */
#include "programs.h"
#include "../desktop/catalog.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __i386__
#include <ciuki/fileinfo.h>
#endif
#include "l10n.h"
/* The native FAT namespace has no symbolic links or lstat ABI. Host fixtures
 * use lstat so a symlink can never widen a removal beyond its fixture tree. */
#ifdef __i386__
#define program_stat stat
#else
#define program_stat lstat
#endif
#define WALK_DEPTH 16u
#define WALK_ENTRIES 16384u
static const char *const packages[]={"wolf3d-shareware","doom-shareware","quake-shareware","war2-demo","duke3d-shareware"};
static int path(struct cp_program_store *s,const char *relative,char *out,size_t cap)
{
    int n=snprintf(out,cap,"%s%s",s->root ? s->root : "",relative);
    return n<0 || (size_t)n>=cap ? -ENAMETOOLONG : 0;
}
/* Canonical absolute native/drive paths. Other drives map to /mnt/<letter>;
 * reject traversal and ambiguous separators before comparing components. */
static int normal(const char *in,char out[260])
{
    if(!in)return 0;
    unsigned n=0;
    if(in[0] && in[1]==':' && ((in[0]>='D' && in[0]<='Z') || (in[0]>='d' && in[0]<='z'))){
        char drive=in[0];if(drive<'a')drive+=('a'-'A');
        memcpy(out,"/mnt/",5);out[5]=drive;n=6;in+=2;
    }
    if((in[0]=='C' || in[0]=='c') && in[1]==':')in+=2;
    if(*in!='/' && *in!='\\')return 0;
    do {
        unsigned c=(unsigned char)*in++;
        if(c=='\\')c='/';
        if(c && (c<32 || c==127 || c==':'))return 0;
        if(n>=259)return 0;
        out[n++]=(char)c;
    } while(out[n-1]);
    if(n>2 && out[n-2]=='/')out[--n-1]=0;
    const char *p=out+1;
    while(*p){const char *end=strchr(p,'/');unsigned len=end ? (unsigned)(end-p) : (unsigned)strlen(p);
        if(!len || (len==1 && *p=='.') || (len==2 && !memcmp(p,"..",2)))return 0;
        if(!end)break;p=end+1;
    }
    return 1;
}
int cp_program_contains(const char *directory,const char *target)
{
    char a[260],b[260];if(!normal(directory,a) || !normal(target,b))return 0;
    size_t n=strlen(a);return !strncasecmp(a,b,n) && (!b[n] || b[n]=='/');
}
/* --- fx-layout L5: the store's layout is its session's committed profile
 * root (NULL or /Windows/Profiles/<name>: layout 0, unchanged). A native
 * session's All Users folders and profiles directory are the contract's
 * folder IDs (C:\CiukiOS\Shared\..., C:\CiukiOS\Users). Shape only: the
 * kernel decides every access. */
#include "../../src/shared/native_locations.h"
#define LEGACY_PROFILES "/Windows/Profiles"
#define NATIVE_PROFILES "/CiukiOS/Users"
static int native_profile(const char *profile)
{
    char padded[64]={0};size_t n=profile ? strlen(profile) : 0;
    if(!n || n>=sizeof(padded))return 0;
    memcpy(padded,profile,n);return nl_location_native_root(padded);
}
static const char *common_shell(const struct cp_program_store *s,unsigned id,const char *legacy)
{ return native_profile(s->profile) ? nl_name_machine_path(id,true) : legacy; }
/* LOCATION is inside (or is) a profiles directory of either layout. */
static int profiles_path(const char *location)
{ return cp_program_contains(LEGACY_PROFILES,location) || cp_program_contains(NATIVE_PROFILES,location); }
/* PROFILE is one profile's root, never a profiles directory itself. */
static int profile_root_shape(const char *profile)
{
    return (cp_program_contains(LEGACY_PROFILES,profile) && strcasecmp(profile,LEGACY_PROFILES)) ||
           (cp_program_contains(NATIVE_PROFILES,profile) && strcasecmp(profile,NATIVE_PROFILES));
}
/* The session's own Start Menu\Programs (FOLDER 13) or Desktop (5). */
static int personal_shell(const struct cp_program_store *s,unsigned folder,char out[160])
{
    const char *profile=s->profile;int native=native_profile(profile);
    if(!native && !(profile && !strncmp(profile,LEGACY_PROFILES "/",18) && profile[18] && !strstr(profile,"/..") && strlen(profile)<120))return 0;
    int n=snprintf(out,160,"%s%s",profile,nl_name_profile_suffix(folder,native));
    return n>0 && n<160;
}
/* --- end fx-layout L5 --- */
/* fx-accuninst: every program the image ships in /Programs is the system's.
 * Windows 98 lists only programs that registered an uninstaller in
 * Install/Uninstall; its own accessories and tools are Windows Setup
 * components (Resource Kit ch. 25). The former fixed list missed in-box
 * tools (ScanDisk, System Configuration, Printers, the card games, NetSurf,
 * the Developer tools, the protected installer store), so Remove deleted
 * system binaries. The launcher catalogue (catalog.h) names the shell
 * programs; the rest are the image's other /Programs entries
 * (scripts/build_image.py, apps/tcc/build_tcc.py, scripts/q3a_demo.py) and
 * the Setup CD's. Windows Setup still adds or removes the optional ones. */
static int system_name(const char *location,const char *name)
{
    char p[80];snprintf(p,sizeof(p),"/Programs/%s",name);
    return cp_program_contains(p,location);
}
static int system_path(const char *location)
{
    if(!strncasecmp(location,"/mnt/",5) && location[5] && location[6]=='/')location+=6;
    static const char *const names[]={"desktop","shell-launch","demo","gfxdemo","dosbox","files","tasks","ciuknote","ciukide","control","terminal","regedit","hwreport","resmeter","schedtask","sysinfo","sysmon","logview","calc","charmap","clock","help","mixer","music","paint","viewer","wordpad","lua","quickview","diskmaint",
        "printspool","sectest","areatest","tcc","hello","libc_smoke","setup","Installers"}; /* l10n-ignore: program ids and product name */
    /* fx-layout L5: the native root (Users, Shared, System) is the system's
     * as /Windows is; a profile's own files are reached through the
     * ownership rules of programs_owned.inc, as on layout 0. */
    if(cp_program_contains("/System",location) || cp_program_contains("/Windows",location) || cp_program_contains("/CiukiOS",location))return 1;
    for(unsigned i=0;i<sizeof(names)/sizeof(*names);i++)if(system_name(location,names[i]))return 1;
    for(unsigned i=0;i<DESK_CATALOG_COUNT;i++)if(system_name(location,desk_catalog[i].name))return 1;
    for(unsigned i=0;i<DESK_APPLICATION_COUNT;i++)if(system_name(location,desk_applications[i].name))return 1;
    return 0;
}
/* remove: 0 sizes the tree, 1 deletes it, WALK_PROBE opens every file for
 * writing first. fx-accuninst: a file held by a running program or refused
 * by the volume policy (read-only, another owner) fails the probe before the
 * first deletion, so a refused removal leaves the whole program in place
 * instead of a half-deleted tree (Windows refuses DeleteFile of a file in
 * use with ERROR_SHARING_VIOLATION and of a read-only one with
 * ERROR_ACCESS_DENIED). */
#define WALK_PROBE 2
static int program_delete_check(const char *name)
{
#ifdef __i386__
    return ciuki_file_check_remove(name) ? -errno : 0;
#else
    /* POSIX unlink authority lives in the parent directory. Host production
     * VFS tests additionally bridge to the native check through the store. */
    char parent[1024];if(strlen(name)>=sizeof(parent))return -ENAMETOOLONG;
    strcpy(parent,name);char *slash=strrchr(parent,'/');if(!slash)return -EINVAL;
    if(slash==parent)slash[1]=0;else *slash=0;
    return access(parent,W_OK|X_OK) ? -errno : 0;
#endif
}
static int walk(const char *name,unsigned depth,unsigned *budget,int remove,uint64_t *size)
{
    int view=ciuki_walk_path_view(name);if(view)return view<0 ? view : remove ? -EBUSY : 0;
    if(!depth || !*budget)return -E2BIG;
    --*budget;
    struct stat st;if(program_stat(name,&st))return -errno;
    if(!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode))return -EINVAL;
    *size+=(uint64_t)st.st_blocks*512u;
    if(remove==WALK_PROBE && S_ISREG(st.st_mode)){
        int e=program_delete_check(name);if(e)return e;
        int fd=open(name,O_RDWR);
        if(fd<0)return errno==ETXTBSY ? -EBUSY : -errno;
        if(close(fd))return -errno;
        return 0;
    }
    if(S_ISDIR(st.st_mode)){
        DIR *d=opendir(name);if(!d)return -errno;
        int error=0;struct dirent *e;
        errno=0;
        while((e=readdir(d))){
        if(ciuki_walk_entry_view(e))continue;
            if(!strcmp(e->d_name,".") || !strcmp(e->d_name,".."))continue;
            if(strchr(e->d_name,'/') || strchr(e->d_name,'\\')){error=-EINVAL;break;}
            char child[1024];int n=snprintf(child,sizeof(child),"%s/%s",name,e->d_name);
            if(n<0 || n>=(int)sizeof(child)){error=-ENAMETOOLONG;break;}
            error=walk(child,depth-1,budget,remove,size);if(error)break;
            errno=0;
        }
        if(!error && errno)error=-errno;
        if(closedir(d) && !error)error=-errno;
        if(error)return error;
        if(remove==1 && rmdir(name))return -errno;
    }else if(remove==1 && unlink(name))return -errno;
    return 0;
}
static int read_record(const char *file,struct desk_launch_record *out)
{
    FILE *f=fopen(file,"rb");if(!f)return -errno;
    uint8_t *bytes=malloc(DESK_LINK_BYTES+1);if(!bytes){fclose(f);return -ENOMEM;}
    size_t n=fread(bytes,1,DESK_LINK_BYTES+1,f);
    int bad=ferror(f);if(fclose(f))bad=1;
    int result=!bad && desk_link_decode(bytes,(unsigned)n,out) ? 0 : -EINVAL;
    free(bytes);return result;
}
/* fx-sshchk: what a launch record starts. Windows 98 lists the programs that
 * registered an uninstaller (Install/Uninstall); CiukiOS adds its own DOS
 * and native programs, which have no uninstaller of their own. A shortcut to
 * a document (Readme.htm, a .txt) neither makes nor names a program, and an
 * unregistered Windows (PE or NE) image is a Windows program that did not
 * register: Windows does not list it either. Rank: -1 nothing, 0 document,
 * 1 Windows image, 2 DOS or native program. */
static int program_target(const struct desk_launch_record *r)
{
    if(!r->target[0])return 0;
    const char *base=r->target;for(const char *p=r->target;*p;p++)if(*p=='\\' || *p=='/')base=p+1;
    const char *ext=strrchr(base,'.');
    if(!ext)return 1; /* native programs have no extension */
    static const char *const programs[]={".exe",".com",".bat",".pif"}; /* l10n-ignore: file extensions */
    for(unsigned k=0;k<sizeof(programs)/sizeof(*programs);k++)if(!strcasecmp(ext,programs[k]))return 1;
    return 0;
}
static int windows_image(struct cp_program_store *s,const char *target)
{
    char native[260],full[1024];if(!normal(target,native) || path(s,native,full,sizeof(full)))return 0;
    FILE *f=fopen(full,"rb");if(!f)return 0;
    unsigned char h[64];int windows=0;
    if(fread(h,1,sizeof(h),f)==sizeof(h) && h[0]=='M' && h[1]=='Z'){
        /* IMAGE_DOS_HEADER.e_lfanew names the new header: "PE\0\0" (Win32)
         * or "NE" (Win16); a DOS program has neither there. */
        uint32_t at=h[60]|(uint32_t)h[61]<<8|(uint32_t)h[62]<<16|(uint32_t)h[63]<<24;unsigned char sig[4];
        if(at>=sizeof(h) && at<(1u<<20) && !fseek(f,(long)at,SEEK_SET) && fread(sig,1,4,f)==4)
            windows=!memcmp(sig,"PE\0\0",4) || (sig[0]=='N' && sig[1]=='E');
    }
    fclose(f);return windows;
}
static int launch_rank(struct cp_program_store *s,const struct desk_launch_record *r)
{
    if(!r->target[0])return -1;
    if(!program_target(r))return 0;
    return windows_image(s,r->target) ? 1 : 2;
}
/* A folder of the native programs' kind: an ELF image at its top level. */
static int native_folder(const char *full)
{
    DIR *d=opendir(full);if(!d)return 0;
    int found=0;unsigned budget=256;struct dirent *e;
    while(!found && budget-- && (e=readdir(d))){
        if(ciuki_walk_entry_view(e) || e->d_name[0]=='.')continue;
        char child[1024];int n=snprintf(child,sizeof(child),"%s/%s",full,e->d_name);
        if(n<0 || n>=(int)sizeof(child))continue;
        struct stat st;if(program_stat(child,&st) || !S_ISREG(st.st_mode))continue;
        FILE *f=fopen(child,"rb");char magic[4];
        found=f && fread(magic,1,4,f)==4 && !memcmp(magic,"\177ELF",4);
        if(f)fclose(f);
    }
    closedir(d);return found;
}
/* A DOS Box record belongs to a game when one of its argument tokens names the
 * game's executable inside the location (kept out of records()' recursive frame). */
static __attribute__((noinline)) int dosbox_game(const struct desk_launch_record *r,const char *location)
{
    char launcher[260];
    if(!normal(r->target,launcher) || strcasecmp(launcher,"/Programs/dosbox"))return 0;
    /* Match a complete executable token, independently of optional
     * switches, path separators, drive case and catalog spelling. */
    const char *arg=r->arguments;
    while(*arg){
        while(*arg==' ' || *arg=='\t')arg++;
        char token[260];unsigned n=0;int quoted=*arg=='"';if(quoted)arg++;
        while(*arg && (quoted ? *arg!='"' : *arg!=' ' && *arg!='\t')){
            if(n+1<sizeof(token))token[n++]=*arg;arg++;
        }
        if(quoted && *arg=='"')arg++;token[n]=0;
        char executable[260];
        if(normal(token,executable) && cp_program_contains(location,executable)){
            const char *base=strrchr(executable,'/');
            if(base && (!strcasecmp(base,"/DOOM.EXE") || !strcasecmp(base,"/WOLF3D.EXE") || !strcasecmp(base,"/QUAKE.EXE") || !strcasecmp(base,"/WAR2.BAT") || !strcasecmp(base,"/WAR2.EXE") || !strcasecmp(base,"/DUKE3D.BAT") || !strcasecmp(base,"/DUKE3D.EXE")))return 1;
        }
    }
    return 0;
}
/* fx-accuninst: a DOS Box program's shortcuts start the DOS Box with a path
 * on its private C: (location "dosc:C:\GAME\<name>"); only those records,
 * never a host file of the same spelling. */
#define DOSC_PREFIX "dosc:"
static __attribute__((noinline)) int dosbox_token(const struct desk_launch_record *r,const char *location)
{
    char launcher[260];
    if(!normal(r->target,launcher) || strcasecmp(launcher,"/Programs/dosbox"))return 0;
    const char *arg=r->arguments;
    while(*arg){
        while(*arg==' ' || *arg=='\t')arg++;
        char token[260];unsigned n=0;int quoted=*arg=='"';if(quoted)arg++;
        while(*arg && (quoted ? *arg!='"' : *arg!=' ' && *arg!='\t')){
            if(n+1<sizeof(token))token[n++]=*arg;arg++;
        }
        if(quoted && *arg=='"')arg++;token[n]=0;
        if(cp_program_contains(location,token))return 1;
    }
    return 0;
}
/* A program group below a Start Menu\Programs folder, machine or personal;
 * never the Programs folder itself or StartUp. */
static int start_menu_group(const char *rel,const char *name)
{
    if((strncasecmp(rel,"/Windows/",9) && strncasecmp(rel,"/CiukiOS/Shared/",16) && strncasecmp(rel,NATIVE_PROFILES "/",15)) || !strcasecmp(name,"StartUp"))return 0;
    for(const char *p=rel;(p=strchr(p,'/'));p++)
        if(!strncasecmp(p,"/Start Menu/Programs/",21) && p[21])return 1;
    return 0;
}
/* cpaudit: the per-scan indexes. Every listed program used to walk the
 * launch roots again (launch_record: its folder, /Games, /Programs and the
 * shortcut folders, up to WALK_ENTRIES each) and every Win32 entry the Start
 * menu again (program_icon). One traversal per root, with the same records()
 * and icon_folder() rules, now serves the whole inventory. */
struct cp_launch_item { char rel[260]; struct desk_launch_record record; };
struct cp_icon_item { char rel[260], label[300], target[260]; int state; /* 0 unreadable, 1 normal target, 2 other */ };
#define LAUNCH_INDEX_ROOTS (2u+SHORTCUT_ROOTS_MAX)
#define SHORTCUT_ROOTS_MAX 7u
struct cp_program_shortcut_index {
    int collecting;                 /* records() appends instead of matching */
    struct cp_launch_item *items; unsigned count, cap;
    unsigned roots;
    struct { char name[160]; int error; unsigned first, count; } root[LAUNCH_INDEX_ROOTS];
    int launch_ready, icons_ready;
    struct cp_icon_item *icons; unsigned icon_count, icon_cap;
};
static __attribute__((noinline)) int launch_collect(struct cp_program_store *s,const char *rel,const struct desk_launch_record *r)
{
    struct cp_program_shortcut_index *x=s->shortcut_index;
    if(x->count==x->cap){
        unsigned cap=x->cap ? x->cap*2 : 64;
        struct cp_launch_item *items=realloc(x->items,cap*sizeof(*items));if(!items)return -ENOMEM;
        x->items=items;x->cap=cap;
    }
    struct cp_launch_item *item=&x->items[x->count++];
    snprintf(item->rel,sizeof(item->rel),"%s",rel);item->record=*r;return 0;
}
static int scan_cancelled(const struct cp_program_store *s)
{ return s->cancel && *s->cancel; }
/* A .ciuki launch record uses the existing CIUKLNK3 encoding, avoiding another
 * executable/argument parser. Shell .lnk records are also recognized. */
static int records(struct cp_program_store *s,const char *dir,const char *location,
                   struct desk_launch_record *found,int remove,unsigned depth,unsigned *budget)
{
    if(!depth || !*budget)return -E2BIG;
    char full[1024];int error=path(s,dir,full,sizeof(full));if(error)return error;
    DIR *d=opendir(full);if(!d)return errno==ENOENT ? 0 : -errno;
    int matched=0;struct dirent *e;
    while((e=readdir(d))){
        if(ciuki_walk_entry_view(e))continue;
        if(!strcmp(e->d_name,".") || !strcmp(e->d_name,".."))continue;
        if(!(*budget)--){error=-E2BIG;break;}
        char rel[260];int n=snprintf(rel,sizeof(rel),"%s/%s",dir,e->d_name);
        if(n<0 || n>=(int)sizeof(rel)){error=-ENAMETOOLONG;break;}
        error=path(s,rel,full,sizeof(full));if(error)break;
        struct stat st;if(program_stat(full,&st)){error=-errno;break;}
        if(S_ISDIR(st.st_mode)){
            int r=records(s,rel,location,found,remove,depth-1,budget);
            if(r<0){error=r;break;}matched+=r;
            /* fx-accuninst: a Start menu program group this removal emptied
             * goes with its shortcuts, as an uninstaller deletes its group
             * (NSIS RMDir $SMPROGRAMS\<name>). rmdir removes only an empty
             * folder; a failure leaves an empty folder, never data. */
            if(remove==1 && r>0 && start_menu_group(rel,e->d_name))(void)rmdir(full);
        }else if(S_ISREG(st.st_mode)){
            if(!ciuki_reg_suffix(e->d_name,".lnk") && !ciuki_reg_suffix(e->d_name,".ciuki"))continue;
            struct desk_launch_record r;
            int read_error=read_record(full,&r);
            if(read_error==-EINVAL)continue;
            if(read_error){error=read_error;break;}
            if(!remove && s->shortcut_index && s->shortcut_index->collecting){
                error=launch_collect(s,rel,&r);if(error)break;
                continue;
            }
            int dosc=!strncmp(location,DOSC_PREFIX,sizeof(DOSC_PREFIX)-1);
            int belongs=dosc ? dosbox_token(&r,location+sizeof(DOSC_PREFIX)-1) : cp_program_contains(location,r.target);
            if(!belongs && !dosc)belongs=dosbox_game(&r,location);
            if(!belongs)continue;
            if(found && launch_rank(s,&r)>=launch_rank(s,found))*found=r;
            if(remove==1 && unlink(full)){error=-errno;break;}
            if(remove==2 && s->forget_icon)s->forget_icon(s->ctx,r.label);
            matched++;
        }
    }
    if(closedir(d) && !error)error=-errno;
    return error ? error : matched;
}
/* sec-user-04: the shortcut folders of Windows XP's two scopes, machine
 * (All Users) first, then the user's own Start Menu/Programs and Desktop
 * (CSIDL_PROGRAMS, CSIDL_DESKTOPDIRECTORY). Returns the count. */
#define SHORTCUT_ROOTS 7u
static unsigned shortcut_roots(const struct cp_program_store *s,char storage[2][160],const char *roots[SHORTCUT_ROOTS])
{
    static const char *const machine[]={"/Windows/Start Menu/Programs","/Windows/Desktop","/Documents/Desktop","/Games","/Programs"};
    unsigned n=0;
    if(native_profile(s->profile)){
        /* One All Users Desktop: both layout-0 spellings are views of it. */
        roots[n++]=nl_name_machine_path(36,true);roots[n++]=nl_name_machine_path(34,true);roots[n++]=machine[3];roots[n++]=machine[4];
    }else for(unsigned i=0;i<5;i++)roots[n++]=machine[i];
    if(personal_shell(s,13,storage[0]) && personal_shell(s,5,storage[1])){roots[n++]=storage[0];roots[n++]=storage[1];}
    return n;
}
/* records()' match of one launch record against a location (remove 0). */
static int launch_belongs(const struct desk_launch_record *r,const char *location)
{
    int dosc=!strncmp(location,DOSC_PREFIX,sizeof(DOSC_PREFIX)-1);
    int belongs=dosc ? dosbox_token(r,location+sizeof(DOSC_PREFIX)-1) : cp_program_contains(location,r->target);
    if(!belongs && !dosc)belongs=dosbox_game(r,location);
    return belongs;
}
/* One traversal of each launch root (the program trees, then the shell
 * folders, as launch_record orders them), with records()' own bounds. */
static int launch_index(struct cp_program_store *s)
{
    struct cp_program_shortcut_index *x=s->shortcut_index;
    if(x->launch_ready)return 0;
    char storage[2][160];const char *shortcuts[SHORTCUT_ROOTS];unsigned count=shortcut_roots(s,storage,shortcuts);
    const char *roots[2+SHORTCUT_ROOTS]={"/Games","/Programs"};
    unsigned total=2;for(unsigned i=0;i<count;i++)if(strcmp(shortcuts[i],"/Games") && strcmp(shortcuts[i],"/Programs"))roots[total++]=shortcuts[i];
    x->roots=0;x->collecting=1;
    for(unsigned i=0;i<total && x->roots<LAUNCH_INDEX_ROOTS;i++){
        unsigned budget=WALK_ENTRIES,first=x->count;
        int n=records(s,roots[i],"",NULL,0,WALK_DEPTH,&budget);
        snprintf(x->root[x->roots].name,sizeof(x->root[0].name),"%s",roots[i]);
        x->root[x->roots].error=n<0 ? n : 0;x->root[x->roots].first=first;x->root[x->roots].count=x->count-first;
        x->roots++;
        if(n==-ENOMEM){x->collecting=0;return n;}
    }
    x->collecting=0;x->launch_ready=1;return 0;
}
static int launch_record_walk(struct cp_program_store *s,const char *location,struct desk_launch_record *r);
static int launch_record(struct cp_program_store *s,const char *location,struct desk_launch_record *r)
{
    struct cp_program_shortcut_index *x=s->shortcut_index;
    if(!x || launch_index(s))return launch_record_walk(s,location,r);
    /* The location first: its records are the contiguous part of its
     * program tree's traversal. A tree that exceeded the bounds is walked
     * directly, as before. */
    size_t n=strlen(location);int found=0,direct=1;
    for(unsigned i=0;i<x->roots;i++){
        if(!cp_program_contains(x->root[i].name,location) || !strcasecmp(x->root[i].name,location))continue;
        if(x->root[i].error)break;
        direct=0;
        for(unsigned k=x->root[i].first;k<x->root[i].first+x->root[i].count;k++){
            const struct cp_launch_item *item=&x->items[k];
            if(strncasecmp(item->rel,location,n) || item->rel[n]!='/')continue;
            if(launch_belongs(&item->record,location) && launch_rank(s,&item->record)>=launch_rank(s,r)){*r=item->record;found=1;}
        }
        break;
    }
    if(direct){
        unsigned budget=WALK_ENTRIES;int count=records(s,location,location,r,0,WALK_DEPTH,&budget);
        if(count>0)return 1;if(count<0 && count!=-ENOTDIR)return count;
    }
    if(found)return 1;
    for(unsigned i=0;i<x->roots;i++){
        if(x->root[i].error && x->root[i].error!=-ENOTDIR)return x->root[i].error;
        for(unsigned k=x->root[i].first;k<x->root[i].first+x->root[i].count;k++)
            if(launch_belongs(&x->items[k].record,location) && launch_rank(s,&x->items[k].record)>=launch_rank(s,r)){*r=x->items[k].record;found=1;}
        if(found)return 1;
    }
    return 0;
}
static int launch_record_walk(struct cp_program_store *s,const char *location,struct desk_launch_record *r)
{
    char storage[2][160];const char *shortcuts[SHORTCUT_ROOTS];unsigned count=shortcut_roots(s,storage,shortcuts);
    /* The location, the program trees, then the shell folders in order. */
    const char *roots[3+SHORTCUT_ROOTS]={location,"/Games","/Programs"};
    unsigned total=3;for(unsigned i=0;i<count;i++)if(strcmp(shortcuts[i],"/Games") && strcmp(shortcuts[i],"/Programs"))roots[total++]=shortcuts[i];
    for(unsigned i=0;i<total;i++){
        unsigned budget=WALK_ENTRIES;int n=records(s,roots[i],location,r,0,WALK_DEPTH,&budget);
        if(n>0)return 1;if(n<0 && n!=-ENOTDIR)return n;
    }
    return 0;
}
static int json_string(const char *json,const char *key,char *out,size_t cap)
{
    char pattern[80];snprintf(pattern,sizeof(pattern),"\"%s\"",key);
    const char *p=strstr(json,pattern);if(!p)return 0;p+=strlen(pattern);
    while(*p==' ' || *p=='\n' || *p=='\r' || *p=='\t')p++;
    if(*p++!=':')return 0;
    while(*p==' ' || *p=='\n' || *p=='\r' || *p=='\t')p++;
    if(*p++!='"')return 0;
    unsigned n=0;
    while(*p && *p!='"'){
        char c=*p++;if(c=='\\'){c=*p++;if(c!='"' && c!='\\' && c!='/')return 0;}
        if((unsigned char)c<32 || n+1>=cap)return 0;out[n++]=c;
    }
    out[n]=0;return *p=='"';
}
static __attribute__((noinline)) int game_metadata(struct cp_program_store *s,unsigned game,struct desk_uninstall_entry *r)
{
    char rel[260],full[1024];snprintf(rel,sizeof(rel),"/system/licenses/%s-UPSTREAM.json",packages[game-1]);
    int e=path(s,rel,full,sizeof(full));if(e)return e;
    FILE *f=fopen(full,"rb");if(!f)return -errno;
    char *json=malloc(65537);if(!json){fclose(f);return -ENOMEM;}
    size_t n=fread(json,1,65537,f);int bad=ferror(f);if(fclose(f))bad=1;
    if(bad || n>65536){free(json);return -EIO;}json[n]=0;
    char project[256]={0};int ok=json_string(json,"project",project,sizeof(project)) && json_string(json,"authors",r->publisher,sizeof(r->publisher));
    if(!json_string(json,"version",r->version,sizeof(r->version))){
        char *v=strstr(project," v");if(v){v+=2;unsigned len=0;while(v[len] && v[len]!=' ' && v[len]!=')' && len+1<sizeof(r->version))len++;memcpy(r->version,v,len);r->version[len]=0;}
    }
    const char *lic=strstr(json,"\"license_files\"");char file[128];
    if(lic && json_string(lic,"name",file,sizeof(file)))snprintf(r->licence,sizeof(r->licence),"/system/licenses/%s-%s",packages[game-1],file);
    free(json);return ok ? 0 : -EINVAL;
}
/* A folder that may be one program's own: never the system, the volume root,
 * a programs root or the shared Common Files (CSIDL_PROGRAM_FILES_COMMON). */
static int shared_folder(const char *name)
{ return !strcasecmp(name,"Common Files"); } /* l10n-ignore: the Windows shell folder name */
static int install_folder(const char *directory)
{
    if(!directory[0] || !strcmp(directory,"/") || system_path(directory))return 0;
    static const char *const roots[]={"/Programs","/Games","/Program Files"};
    for(unsigned k=0;k<sizeof(roots)/sizeof(*roots);k++){
        size_t n=strlen(roots[k]);
        if(!strcasecmp(directory,roots[k]))return 0;
        if(!strncasecmp(directory,roots[k],n) && directory[n]=='/' && shared_folder(directory+n+1))return 0;
        if(!strncasecmp(directory,roots[k],n) && directory[n]=='/' && !strncasecmp(directory+n+1,"Common Files/",13))return 0;
    }
    return 1;
}
/* fx-sshchk: an uninstaller kept in the Windows directory names its log in
 * the installation folder: InstallShield 5 "C:\WINDOWS\IsUninst.exe
 * -f"<folder>\Uninst.isu"" (Half-Life, Worms Armageddon), Wise "UNWISE.EXE
 * <folder>\INSTALL.LOG", VISE "uninstal.exe <folder>\INSTALL.LOG" (the
 * Quake III Arena demo). That log's folder is the program's. */
static int uninstall_log_folder(const char *arguments,char out[260])
{
    const char *p=arguments;
    while(*p){
        while(*p==' ' || *p=='\t')p++;
        if(!*p)break;
        char token[260];unsigned n=0;int quoted=0,over=0;
        while(*p && (quoted || (*p!=' ' && *p!='\t'))){
            if(*p=='"'){quoted=!quoted;p++;continue;}
            if(n+1<sizeof(token))token[n++]=*p;else over=1;
            p++;
        }
        token[n]=0;if(over)continue;
        const char *file=token;
        if((file[0]=='-' || file[0]=='/') && (file[1]=='f' || file[1]=='F') && file[2] && file[3]==':')file+=2;
        size_t len=strlen(file);
        if(len<5 || (strcasecmp(file+len-4,".isu") && strcasecmp(file+len-4,".log")))continue;
        char native[260];if(!normal(file,native))continue;
        char *slash=strrchr(native,'/');if(!slash || slash==native)continue;*slash=0;
        if(!install_folder(native))continue;
        memcpy(out,native,strlen(native)+1);return 1;
    }
    return 0;
}
/* Older uninstall keys often omit InstallLocation. A private uninstaller's
 * containing directory can identify its shortcuts; never infer a shared or
 * system directory, and never use this inference for deleting files. */
static __attribute__((noinline)) void uninstall_location(struct desk_uninstall_entry *entry)
{
    if(entry->location[0]){
        char canonical[260];if(normal(entry->location,canonical))strcpy(entry->location,canonical);
        return;
    }
    struct desk_launch_record record;char directory[260];
    if(!desk_uninstall_command(entry->command,&record) || !normal(record.target,directory))return;
    char *slash=strrchr(directory,'/');if(!slash || slash==directory)return;*slash=0;
    if(!install_folder(directory)){
        if(uninstall_log_folder(record.arguments,directory))snprintf(entry->location,sizeof(entry->location),"%s",directory);
        return;
    }
    snprintf(entry->location,sizeof(entry->location),"%s",directory);
}
/* fx-sshchk: Windows XP's Add or Remove Programs shows EstimatedSize, else
 * the size of the program's folder (R. Chen, The Old New Thing, 2004-07-09);
 * the same bounded walk sizes the DOS and native programs. */
int cp_program_folder_stamp(const char *full,int64_t *stamp)
{
    struct stat st;if(stat(full,&st))return -errno;
    if(!S_ISDIR(st.st_mode))return -ENOTDIR;
    uint64_t h=1469598103934665603ull;
#define STAMP_MIX(v) do{uint64_t x_=(uint64_t)(v);for(unsigned b_=0;b_<8;b_++){h^=(x_>>(8*b_))&0xffu;h*=1099511628211ull;}}while(0)
    STAMP_MIX(st.st_mtime);
    DIR *d=opendir(full);if(!d)return -errno;
    struct dirent *e;unsigned count=0;char child[1024];
    while((e=readdir(d)) && count<WALK_ENTRIES){
        if(!strcmp(e->d_name,".") || !strcmp(e->d_name,".."))continue;
        int n=snprintf(child,sizeof(child),"%s/%s",full,e->d_name);if(n<0 || n>=(int)sizeof(child))continue;
        struct stat c;if(stat(child,&c))continue;
        count++;for(const char *p=e->d_name;*p;p++)STAMP_MIX((unsigned char)*p);
        STAMP_MIX(c.st_mtime);STAMP_MIX(c.st_size);
    }
    closedir(d);STAMP_MIX(count);
#undef STAMP_MIX
    *stamp=(int64_t)(h>>1);return 0;
}
/* fx-sshchk decision 5: Windows keeps the size it computed for a program in
 * the ARPCache (HKLM\...\App Management\ARPCache\<Uninstall key>,
 * "SlowInfoCache": size, last used) and computes it again only when the
 * cached data is stale (R. Chen, "How does Add/Remove Programs get the size
 * and other information?", The Old New Thing, 2004-07-09). Here the cache
 * holds the size with the install folder's stamp; a changed folder (an
 * update, a partial uninstall) walks again. */
static void folder_size(struct cp_program_store *s,struct desk_uninstall_entry *entry)
{
    if(entry->estimated_kb || !install_folder(entry->location))return;
    char full[1024];if(path(s,entry->location,full,sizeof(full)))return;
    uint64_t bytes=0;unsigned budget=WALK_ENTRIES;
    int64_t stamp=0;int cacheable=entry->key[0] && strncmp(entry->key,"HKCU/",5) && !cp_program_folder_stamp(full,&stamp);
    if(cacheable && s->size_cache_get && !s->size_cache_get(s->ctx,entry->key,stamp,&bytes)){entry->disk_bytes=bytes;return;}
    s->size_walks++;
    if(!walk(full,WALK_DEPTH,&budget,0,&bytes)){
        entry->disk_bytes=bytes;
        if(cacheable && s->size_cache_put)s->size_cache_put(s->ctx,entry->key,stamp,bytes);
    }
}
/* fx-exeicons: the icon of a Windows program's entry, as a libdeskui file
 * icon key. DisplayIcon names it ("file[,index]": Windows Installer's
 * ARPPRODUCTICON); without it, Windows 2000/XP's Add/Remove Programs took
 * the Start menu shortcut whose name shares the most words with DisplayName
 * (R. Chen, "How does Add/Remove Programs get the size and other
 * information?", The Old New Thing, 2004-07-09). Here a shortcut whose
 * target lies in the program's folder outranks a name match, and the
 * shortcut that runs the uninstaller never wins. Bounded walk of the Start
 * menu: three levels, SHORTCUT_SCAN entries, CIUKLNK3 records only. */
#define SHORTCUT_SCAN 256u
static unsigned words_shared(const char *a,const char *b)
{
    char wa[16][24];unsigned na=0,shared=0;
    for(const char *p=a;*p && na<16;){
        while(*p && !((*p>='a' && *p<='z') || (*p>='A' && *p<='Z') || (*p>='0' && *p<='9')))p++;
        unsigned n=0;while((*p>='a' && *p<='z') || (*p>='A' && *p<='Z') || (*p>='0' && *p<='9')){if(n<23)wa[na][n++]=(char)(*p>='A' && *p<='Z' ? *p+32 : *p);p++;}
        if(n>1){wa[na][n]=0;na++;}
    }
    for(const char *p=b;*p;){
        while(*p && !((*p>='a' && *p<='z') || (*p>='A' && *p<='Z') || (*p>='0' && *p<='9')))p++;
        char w[24];unsigned n=0;while((*p>='a' && *p<='z') || (*p>='A' && *p<='Z') || (*p>='0' && *p<='9')){if(n<23)w[n++]=(char)(*p>='A' && *p<='Z' ? *p+32 : *p);p++;}
        w[n]=0;
        for(unsigned k=0;n>1 && k<na;k++)if(!strcmp(wa[k],w)){wa[k][0]=0;shared++;break;}
    }
    return shared;
}
/* cpaudit: the shortcuts are read once per scan (icon_folder's traversal,
 * same order and bounds) and every entry is scored against that list. */
struct icon_scan { struct cp_program_store *s; unsigned budget; struct cp_icon_item *items; unsigned count, cap; int error; };
static void icon_folder(struct icon_scan *x,const char *dir,const char *folder_label,unsigned depth)
{
    char full[1024];if(path(x->s,dir,full,sizeof(full)))return;
    DIR *d=opendir(full);if(!d)return;
    struct dirent *ent;
    while(x->budget && !x->error && (ent=readdir(d))){
        if(ciuki_walk_entry_view(ent))continue;
        x->budget--;
        if(ent->d_name[0]=='.')continue;
        char rel[260],child[1024];
        if(snprintf(rel,sizeof(rel),"%s/%s",dir,ent->d_name)>=(int)sizeof(rel) || path(x->s,rel,child,sizeof(child)))continue;
        struct stat st;if(program_stat(child,&st))continue;
        size_t n=strlen(ent->d_name);
        if(S_ISDIR(st.st_mode)){if(depth)icon_folder(x,rel,ent->d_name,depth-1);continue;}
        {const char *lnk=ciuki_reg_suffix(ent->d_name,".lnk");if(!lnk || lnk==ent->d_name)continue;}
        if(x->count==x->cap){
            unsigned cap=x->cap ? x->cap*2 : 32;
            struct cp_icon_item *items=realloc(x->items,cap*sizeof(*items));
            if(!items){x->error=-ENOMEM;break;}
            x->items=items;x->cap=cap;
        }
        struct cp_icon_item *item=&x->items[x->count++];memset(item,0,sizeof(*item));
        snprintf(item->rel,sizeof(item->rel),"%s",rel);
        snprintf(item->label,sizeof(item->label),"%.*s %s",(int)(n-4),ent->d_name,folder_label);
        struct desk_launch_record *record=malloc(sizeof(*record));
        if(!record){x->error=-ENOMEM;break;}
        if(!read_record(child,record))item->state=normal(record->target,item->target) ? 1 : 2;
        free(record);
    }
    closedir(d);
}
static __attribute__((noinline)) int icon_index(struct cp_program_store *s,struct cp_icon_item **items,unsigned *count)
{
    struct cp_program_shortcut_index *index=s->shortcut_index;
    if(index && index->icons_ready){*items=index->icons;*count=index->icon_count;return 0;}
    struct icon_scan x={.s=s,.budget=SHORTCUT_SCAN};
    icon_folder(&x,common_shell(s,36,"/Windows/Start Menu/Programs"),"",2);
    char personal[160];
    if(!x.error && personal_shell(s,13,personal))icon_folder(&x,personal,"",2); /* sec-user-04 */
    if(x.error){free(x.items);return x.error;}
    *items=x.items;*count=x.count;
    if(index){index->icons=x.items;index->icon_count=x.count;index->icon_cap=x.cap;index->icons_ready=1;}
    return 0;
}
static __attribute__((noinline)) void program_icon(struct cp_program_store *s,struct desk_uninstall_entry *r)
{
    char location[300],native[260];
    snprintf(location,sizeof(location),"%s",r->icon);r->icon[0]=0;
    if(location[0]){
        /* "C:\Path\File.exe,3": split the trailing integer index. */
        char *comma=strrchr(location,',');long index=0;
        if(comma){char *end;index=strtol(comma+1,&end,10);while(*end==' ')end++;if(!*end && end!=comma+1)*comma=0;else index=0;}
        char *q=location;while(*q==' ' || *q=='"')q++;
        size_t n=strlen(q);while(n && (q[n-1]==' ' || q[n-1]=='"'))q[--n]=0;
        if(normal(q,native)){snprintf(r->icon,sizeof(r->icon),"%s|%ld",native,index);return;}
    }
    struct cp_icon_item *items=NULL;unsigned count=0;
    if(icon_index(s,&items,&count))return;
    char uninstaller[260]={0};
    struct desk_launch_record *record=malloc(sizeof(*record));
    if(record && desk_uninstall_command(r->command,record) && !normal(record->target,uninstaller))uninstaller[0]=0;
    free(record);
    int best=0;const char *chosen=NULL;
    for(unsigned i=0;i<count;i++){
        const struct cp_icon_item *item=&items[i];
        int score=(int)words_shared(r->name,item->label);
        if(item->state==1){
            if(uninstaller[0] && !strcasecmp(item->target,uninstaller))score=-1;
            else {
                const char *ext=strrchr(item->target,'.');
                int program=ext && !strcasecmp(ext,".exe");
                if(r->location[0] && cp_program_contains(r->location,item->target))score+=program ? 100 : 50;
                else if(score>0 && program)score++;   /* a name match that starts a program */
            }
        } else if(!item->state) score=score ? score : -1;
        if(score>0 && score>best){best=score;chosen=item->rel;}
    }
    if(chosen)snprintf(r->icon,sizeof(r->icon),"%s",chosen);
    if(!s->shortcut_index || items!=s->shortcut_index->icons)free(items);
}
static int compare(const void *a,const void *b)
{
    const struct desk_uninstall_entry *x=a,*y=b;int n=strcasecmp(x->name,y->name);
    if(n)return n;n=strcmp(x->location,y->location);return n ? n : strcmp(x->key,y->key);
}
/* Keep the launch record workspace separate from the inventory candidate;
 * both fit the existing native 4 KiB frame budget without changing flags. */
static int own_attach(struct cp_program_store *,struct desk_uninstall_entry *);
static int own_blocks_inferred(struct cp_program_store *,const char *);
/* A bounded registry page is not the complete set of directories claimed by
 * uninstallers. Probe every page before offering an inferred parent. */
/* cpaudit: every installation directory the registry claims, read once per
 * listing: from the listing's own complete answer, else by one paged pass
 * (a later page of a bounded listing). The former probe paged through the
 * whole registry again for each program folder without an uninstall key. */
static int registry_known_load(struct cp_program_store *s)
{
    s->registry_known_count=0;
    if(!s->registry_page)return 0;
    s->registry_reads++;
    struct desk_uninstall_entry *records=calloc(DESK_UNINSTALL_MAX+1,sizeof(*records));if(!records)return -ENOMEM;
    struct desk_uninstall_entry *cursor=records+DESK_UNINSTALL_MAX;
    int result=0,have=0;unsigned budget=WALK_ENTRIES,cap=0;
    for(;;){
        if(scan_cancelled(s)){result=-ECANCELED;break;}
        int count=s->registry_page(s->ctx,records,DESK_UNINSTALL_MAX,have ? cursor : NULL);
        if(count==-EPIPE || count==-ENOSYS || count==-EAGAIN)break;
        if(count<0){result=count;break;}if(!count)break;
        if((unsigned)count>DESK_UNINSTALL_MAX){result=-EIO;break;}
        if((unsigned)s->registry_known_count+(unsigned)count>cap){
            unsigned next=cap ? cap*2 : 64;while(next<(unsigned)s->registry_known_count+(unsigned)count)next*=2;
            char (*grown)[260]=realloc(s->registry_known,next*sizeof(*grown));if(!grown){result=-ENOMEM;break;}
            s->registry_known=grown;cap=next;
        }
        for(int i=0;i<count;i++){
            uninstall_location(records+i);
            memcpy(s->registry_known[s->registry_known_count++],records[i].location,sizeof(records[i].location));
        }
        if(!records->inventory_more)break;
        if(!budget--){result=-E2BIG;break;}
        if(have && desk_program_order(cursor,records+count-1)>=0){result=-EIO;break;}
        *cursor=records[count-1];have=1;
    }
    free(records);
    if(result){free(s->registry_known);s->registry_known=NULL;s->registry_known_count=-1;}
    return result;
}
static int registry_contains(struct cp_program_store *s,const char *location,
    const struct desk_uninstall_entry *out,int n)
{
    for(int i=0;i<n;i++)if(out[i].kind==DESK_PROGRAM_WIN32 && cp_program_contains(location,out[i].location))return 1;
    if(s->registry_known_count<0){int e=registry_known_load(s);if(e)return e;}
    for(int i=0;i<s->registry_known_count;i++)if(s->registry_known[i][0] && cp_program_contains(location,s->registry_known[i]))return 1;
    return 0;
}
static __attribute__((noinline)) int user_program(struct cp_program_store *s,
    const char *root_path,const char *name,unsigned root,struct desk_uninstall_entry *r,
    const struct desk_uninstall_entry *out,int n)
{
    /* U6-4: retain the runtime probe on disk, outside Add/Remove Programs. */
    if (root && !strcasecmp(name,"sectest")) return 0;
    char full[1024];int e;
    *r=(struct desk_uninstall_entry){.kind=root ? DESK_PROGRAM_NATIVE : DESK_PROGRAM_DOS};
    int len=snprintf(r->location,sizeof(r->location),"%s/%s",root_path,name);
    if(len<0 || len>=(int)sizeof(r->location)){e=-ENAMETOOLONG;return e;}
    e=path(s,r->location,full,sizeof(full));if(e)return e;
    struct stat st;if(program_stat(full,&st)){e=-errno;return e;}
    if(!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode))return 0;
    int owned=own_attach(s,r);if(owned)return owned;if(r->ownership[0])return 0;
    owned=own_blocks_inferred(s,r->location);if(owned)return owned<0 ? owned : 0;
    /* fx-sshchk (supersedes fx-accuninst's protected rows): the image's own
     * programs are Windows Setup components, never Install/Uninstall rows
     * (Resource Kit ch. 25); Common Files is the folder programs share.
     * A row is a DOS or native program: a shortcut that starts one (never a
     * document, never an unregistered Windows image), or for /Programs a
     * native ELF file or folder. Loose documents are never programs. */
    if(system_path(r->location) || (root && shared_folder(name)))return 0;
    struct desk_launch_record record={0};
    int have=launch_record(s,r->location,&record);if(have<0){e=have;return e;}
    if(have && launch_rank(s,&record)<2)have=0;
    if(!root && !have)return 0;
    if(S_ISDIR(st.st_mode)){
        if(!have && !native_folder(full))return 0;
    }else{
        FILE *f=fopen(full,"rb");char magic[4];int elf=f && fread(magic,1,4,f)==4 && !memcmp(magic,"\177ELF",4);if(f)fclose(f);if(!elf && !have)return 0;
    }
    /* Registry entries already own their installation directory. */
    int duplicate=registry_contains(s,r->location,out,n);if(duplicate)return duplicate<0 ? duplicate : 0;
    snprintf(r->name,sizeof(r->name),"%.63s",have ? record.label : name);
    if(have){const char *ext=strrchr(record.target,'.');if(ext && (strcasecmp(ext,".exe")==0 || strcasecmp(ext,".com")==0 || strcasecmp(ext,".bat")==0))r->kind=DESK_PROGRAM_DOS;}
    unsigned budget=WALK_ENTRIES;e=walk(full,WALK_DEPTH,&budget,0,&r->disk_bytes);if(e)return e;
    return 1;
}
static void offer(struct cp_program_store *s,struct desk_uninstall_entry *out,unsigned cap,int *n,const struct desk_uninstall_entry *r)
{
    if(s->paged){unsigned count=(unsigned)*n;desk_program_offer(out,cap,&count,&s->overflow,s->after,r);*n=(int)count;}
    else if((unsigned)*n<cap)out[(*n)++]=*r;
    else {s->overflow=1;if(r->system_component){unsigned at=cap;while(at && out[at-1].system_component)at--;if(at)out[at-1]=*r;}}
}
#include "programs_owned.inc"
int cp_program_page(struct cp_program_store *s,struct desk_uninstall_entry *out,unsigned cap,const struct desk_uninstall_entry *after)
{
    if(!s)return -EINVAL;
    if(s->inventory){
        /* cpaudit: a slice of the scan's inventory, ordered as the paged
         * providers order it (desk_program_offer). */
        if(!out || !cap)return -EINVAL;
        unsigned count=0,more=0;
        for(int i=0;i<s->inventory_count;i++)desk_program_offer(out,cap,&count,&more,after,&s->inventory[i]);
        if(count)out[0].inventory_more=more;
        return (int)count;
    }
    s->paged=1;s->after=after;
    int n=cp_program_list(s,out,cap);
    s->paged=0;s->after=NULL;return n;
}
static void shortcut_index_free(struct cp_program_shortcut_index *x)
{
    if(!x)return;
    free(x->items);free(x->icons);free(x);
}
void cp_program_inventory_release(struct cp_program_store *s)
{
    if(!s)return;
    free(s->inventory);s->inventory=NULL;s->inventory_count=0;
    shortcut_index_free(s->shortcut_index);s->shortcut_index=NULL;
}
int cp_program_inventory_load(struct cp_program_store *s)
{
    if(!s)return -EINVAL;
    cp_program_inventory_release(s);
    struct desk_uninstall_entry *all=calloc(CP_PROGRAM_INVENTORY_MAX,sizeof(*all));if(!all)return -ENOMEM;
    /* The Start menu and launch indexes live as long as the inventory. */
    s->shortcut_index=calloc(1,sizeof(*s->shortcut_index));
    int paged=s->paged;const struct desk_uninstall_entry *after=s->after;
    s->paged=0;s->after=NULL;
    int n=cp_program_list(s,all,CP_PROGRAM_INVENTORY_MAX);
    s->paged=paged;s->after=after;
    if(n<0 || (n && all[0].inventory_more)){
        /* An inventory larger than the bound keeps the bounded paged path. */
        free(all);shortcut_index_free(s->shortcut_index);s->shortcut_index=NULL;
        return n<0 ? n : 0;
    }
    struct desk_uninstall_entry *fit=realloc(all,(n ? (unsigned)n : 1u)*sizeof(*all));
    s->inventory=fit ? fit : all;s->inventory_count=n;
    return n;
}
static int program_list(struct cp_program_store *s,struct desk_uninstall_entry *out,unsigned cap);
int cp_program_list(struct cp_program_store *s,struct desk_uninstall_entry *out,unsigned cap)
{
    if(!s || !out || !cap)return -EINVAL;
    /* cpaudit: the indexes and the registry snapshot of this listing. */
    int own_index=!s->shortcut_index;
    if(own_index)s->shortcut_index=calloc(1,sizeof(*s->shortcut_index));
    char (*known)[260]=s->registry_known;int known_count=s->registry_known_count;
    s->registry_known=NULL;s->registry_known_count=-1;
    int n=program_list(s,out,cap);
    free(s->registry_known);s->registry_known=known;s->registry_known_count=known_count;
    if(own_index){shortcut_index_free(s->shortcut_index);s->shortcut_index=NULL;}
    return n;
}
static int program_list(struct cp_program_store *s,struct desk_uninstall_entry *out,unsigned cap)
{
    s->overflow=0;
    if(scan_cancelled(s))return -ECANCELED;
    if((s->paged && s->registry_page) || s->registry_list)s->registry_reads++;
    int n=s->paged && s->registry_page ? s->registry_page(s->ctx,out,cap,s->after) :
        s->registry_list ? s->registry_list(s->ctx,out,cap) : 0;
    if(s->paged && !s->registry_page && n>0 && out[0].inventory_more)return -EOVERFLOW;
    /* Registry service absence must not hide DOS/native programs.
     * fx-sshchk: nor may it pass for "no Windows programs": the state goes
     * to both front-ends, which say the Windows programs could not be read
     * (an SSH session got EPIPE here and listed none of them). */
    s->registry_state=0;
    if(n==-EPIPE || n==-ENOSYS || n==-EAGAIN){s->registry_state=n;n=0;}
    if(n<0 || (unsigned)n>cap)return n<0 ? n : -EIO;
    if(n && out[0].inventory_more)s->overflow=1;
    /* cpaudit: a complete answer (every key, not a later page) is what
     * registry_contains needs; keep its locations for this listing (hidden
     * system components' folders included). */
    int complete=!(n && out[0].inventory_more) && !(s->paged && s->registry_page && s->after);
    if(complete){
        s->registry_known=malloc((n ? (unsigned)n : 1u)*sizeof(*s->registry_known));
        if(!s->registry_known)return -ENOMEM;
        s->registry_known_count=0;
    }
    int kept=0;
    for(int i=0;i<n;i++){
        if(scan_cancelled(s))return -ECANCELED;
        uninstall_location(&out[i]);
        if(complete)memcpy(s->registry_known[s->registry_known_count++],out[i].location,sizeof(s->registry_known[0]));
        /* fx-sshchk: SystemComponent=1 "prevents display of the application
         * in the Programs List of Add/Remove Programs" (Microsoft Learn,
         * Uninstall Registry Key). A paged provider leaves them out itself
         * (win32_registry.c), so its pages keep their order and cursor. */
        if(out[i].system_component && !(s->paged && s->registry_page))continue;
        if(kept!=i)out[kept]=out[i];
        struct desk_uninstall_entry *e=&out[kept++];
        program_icon(s,e);
        e->kind=DESK_PROGRAM_WIN32;e->disk_bytes=(uint64_t)e->estimated_kb*1024;
        int owned=own_attach(s,e);if(owned)return owned;
        if(e->ownership[0] ? !own_root_allowed(s,e->location) : system_path(e->location))e->no_remove=1;
        if(!e->command[0] && !e->ownership[0])e->no_remove=1;
        folder_size(s,e);
    }
    n=kept;
    if(s->paged && !s->registry_page && n){
        struct desk_uninstall_entry *snapshot=malloc((unsigned)n*sizeof(*snapshot));if(!snapshot)return -ENOMEM;
        unsigned count=(unsigned)n;memcpy(snapshot,out,count*sizeof(*snapshot));n=0;
        for(unsigned i=0;i<count;i++)offer(s,out,cap,&n,snapshot+i);free(snapshot);
    }
    for(unsigned game=1;game<=DESK_GAME_COUNT;game++){
        if(scan_cancelled(s))return -ECANCELED;
        uint32_t bytes=0;int present=s->game ? s->game(s->ctx,game,0,&bytes) : 0;
        if(present<0)return present;if(!present)continue;
        struct desk_uninstall_entry candidate;
        struct desk_uninstall_entry *r=&candidate;
        *r=(struct desk_uninstall_entry){.kind=DESK_PROGRAM_GAME,.game=game,.disk_bytes=bytes};
        snprintf(r->name,sizeof(r->name),"%s",desk_games[game-1].label);
        snprintf(r->location,sizeof(r->location),"/%s",game==1 ? "WOLF3D" : game==2 ? "DOOM" : game==3 ? "QUAKE" : game==4 ? "WAR2" : "DUKE3D");
        int e=game_metadata(s,game,r);if(e)return e;offer(s,out,cap,&n,r);
    }
    /* fx-accuninst G1: programs installed in the user's DOS Box. Windows 98
     * lists only registered programs; CiukiOS also lists these, deliberately. */
    s->dos_state=0;
    if(s->dos_titles || s->dos_page){
        char *text=malloc(4096);if(!text)return -ENOMEM;
        char after[13]={0};unsigned more=0,pages=0;
        do {
            text[0]=0;
            int count=s->dos_page ? s->dos_page(s->ctx,text,4096,after,&more) : s->dos_titles(s->ctx,text,4096);
            if(count<0){s->dos_state=count;break;}
            s->dos_state+=count;
            const char *line=text;char last[13]={0};
            for(int k=0;k<count;k++){
                const char *tab=strchr(line,'\t'),*end=tab ? strchr(tab,'\n') : NULL;
                if(!tab || !end){free(text);return -EIO;}
                char name[13];unsigned len=(unsigned)(tab-line);
                if(!len || len>=sizeof(name)){free(text);return -EIO;}
                memcpy(name,line,len);name[len]=0;strcpy(last,name);
                const char *root=memchr(tab+1,'\t',(size_t)(end-tab-1));
                struct desk_uninstall_entry candidate={.kind=DESK_PROGRAM_DOSC};
                struct desk_uninstall_entry *r=&candidate;
                r->disk_bytes=(uint64_t)strtoul(tab+1,NULL,10)*1024u;
                snprintf(r->name,sizeof(r->name),_("%s (MS-DOS program)"),!strncmp(name,"OWN:",4) ? name+4 : name);
                snprintf(r->key,sizeof(r->key),"DOSC/%s",name);
                if(root){unsigned size=(unsigned)(end-root-1);if(!size || size+5>=sizeof(r->location)){free(text);return -EIO;}
                    memcpy(r->location,DOSC_PREFIX,5);memcpy(r->location+5,root+1,size);r->location[5+size]=0;
                }else snprintf(r->location,sizeof(r->location),DOSC_PREFIX "C:\\GAME\\%s",name);
                snprintf(r->publisher,sizeof(r->publisher),"DOS Box %.112s",r->location+5); /* l10n-ignore: program ids and product name */
                offer(s,out,cap,&n,r);line=end+1;
            }
            if(more && (!*last || strcmp(after,last)>=0 || ++pages>16384)){free(text);return -EIO;}
            strcpy(after,last);
        }while(more);
        free(text);
    }
    const char *const roots[]={"/Games","/Programs"};
    for(unsigned root=0;root<2;root++){
        char full[1024];int e=path(s,roots[root],full,sizeof(full));if(e)return e;
        DIR *d=opendir(full);if(!d){if(errno==ENOENT)continue;return -errno;}
        struct dirent *ent;unsigned entries=WALK_ENTRIES;
        while((ent=readdir(d))){
        if(ciuki_walk_entry_view(ent))continue;
            if(!entries--){e=-E2BIG;break;}
            if(ent->d_name[0]=='.')continue;
            if(scan_cancelled(s)){e=-ECANCELED;break;}
            struct desk_uninstall_entry candidate;
            struct desk_uninstall_entry *r=&candidate;
            int present=user_program(s,roots[root],ent->d_name,root,r,out,n);
            if(present<0){e=present;break;}if(!present)continue;
            offer(s,out,cap,&n,r);
        }
        if(closedir(d) && !e)e=-errno;if(e)return e;
    }
    /* fx-sshchk lead decision 1: the CiukiDOS kernel, the Windows service and
     * the system fonts are CiukiOS Setup components (components.c
     * system_rows), not Install/Uninstall rows. */
    int owned=own_scan(s,out,cap,&n);if(owned)return owned;
    if(!s->paged)qsort(out,(unsigned)n,sizeof(*out),compare);
    if(n)out[0].inventory_more=s->overflow;
    return n;
}
/* Shared by manifest component removal; performs the same two-phase icon and
 * shortcut cleanup as application uninstall, without widening file deletion. */
int cp_program_shortcuts(struct cp_program_store *s,const char *location)
{
    if (!s || !location) return -EINVAL;
    char storage[2][160]; const char *roots[SHORTCUT_ROOTS];
    unsigned count=shortcut_roots(s,storage,roots); int result=0;
    for (unsigned phase=2;phase && !result;phase--) {
        for (unsigned i=0;*location && !result && i<count;i++) {
            unsigned budget=WALK_ENTRIES;
            int e=records(s,roots[i],location,NULL,(int)phase,WALK_DEPTH,&budget);
            if (e<0) result=e;
        }
        if (phase==2 && !result && s->persist) result=s->persist(s->ctx);
    }
    return result;
}
int cp_program_restore_shortcut(struct cp_program_store *s,const char *location)
{
    if (strncmp(location,"/Programs/",10) || !location[10] || strchr(location+10,'/')) return 0;
    const char *name=location+10,*label=name;
    for (unsigned i=0;i<sizeof(desk_catalog)/sizeof(*desk_catalog);i++) if (!strcmp(name,desk_catalog[i].name)) label=desk_catalog[i].label;
    for (unsigned i=0;i<DESK_APPLICATION_COUNT;i++) if (!strcmp(name,desk_applications[i].name)) label=desk_applications[i].label;
    char rel[260],full[1024],temporary[1040];
    static const char *const legacy_parents[]={"/Windows","/Windows/Start Menu","/Windows/Start Menu/Programs"};
    int native=native_profile(s->profile);
    const char *const native_parents[]={nl_name_machine_path(33,true),nl_name_machine_path(35,true),nl_name_machine_path(36,true)};
    const char *const *parents=native ? native_parents : legacy_parents;
    for (unsigned i=0;i<3;i++) {
        int e=path(s,parents[i],full,sizeof(full)); if (e) return e;
        struct stat st;
        if (program_stat(full,&st)) {
            if (errno!=ENOENT || mkdir(full,0777)) return -errno;
        } else if (!S_ISDIR(st.st_mode)) return -EINVAL;
    }
    snprintf(rel,sizeof(rel),"%s/%s.lnk",parents[2],label);
    int e=path(s,rel,full,sizeof(full)); if (e) return e;
    /* A user may already have a default-named link; never overwrite it. */
    struct stat existing;
    if (!program_stat(full,&existing)) return S_ISREG(existing.st_mode) ? 0 : -EINVAL;
    if (errno!=ENOENT) return -errno;
    snprintf(temporary,sizeof(temporary),"%s.cp-new",full);
    /* The staging name belongs to this restore only: a file left by an interrupted earlier
     * attempt (created or written but not yet renamed) is discarded so the retry proceeds. */
    struct stat stale;
    if (!program_stat(temporary,&stale)) { if (!S_ISREG(stale.st_mode)) return -EINVAL; if (unlink(temporary)) return -errno; }
    else if (errno!=ENOENT) return -errno;
    int fd=open(temporary,O_WRONLY|O_CREAT|O_EXCL,0666);
    if (fd<0) return -errno;
    struct desk_launch_record *r=calloc(1,sizeof(*r)); uint8_t *bytes=malloc(DESK_LINK_BYTES);
    if (!r || !bytes) e=-ENOMEM;
    unsigned n=0;
    if (!e) {
        snprintf(r->label,sizeof(r->label),"%s",label); snprintf(r->target,sizeof(r->target),"%s",location);
        r->show=1; n=desk_link_encode(r,bytes,DESK_LINK_BYTES); if (!n) e=-EINVAL;
    }
    unsigned at=0;
    while (!e && at<n) { ssize_t k=write(fd,bytes+at,n-at); if (k<=0) e=k<0 ? -errno : -EIO; else at+=(unsigned)k; }
    if (!e && fsync(fd)) e=-errno;
    if (close(fd) && !e) e=-errno;
    if (!e && rename(temporary,full)) e=-errno;
    if (!e) {
        fd=open(full,O_RDONLY); if (fd<0) e=-errno;
        else { if (fsync(fd)) e=-errno; if (close(fd) && !e) e=-errno; }
    }
    if (e) unlink(temporary);
    free(r); free(bytes); return e;
}
/* fx-acc12: errors that mean "the service did not answer now": the Win32
 * registry transport's 1062 (-EPIPE: timeout or broken link, win32_registry.c
 * native_error), a timeout, a busy or restarting service. A lasting answer
 * (EACCES, EINVAL, EIO from the registry itself) is never retried here. */
int cp_program_transient(int e)
{ return e==-EPIPE || e==-ETIMEDOUT || e==-EAGAIN || e==-EBUSY || e==-ESRCH || e==-EINTR || e==-ECONNRESET || e==-ENOTCONN; }
/* The long part of a removal (G9: a worker): uninstaller, kernel removal or
 * deletion, and the Win32 key wait. Never touches icons or settings. */
int cp_program_remove_begin(struct cp_program_store *s,const struct desk_uninstall_entry *r)
{
    if(!s || !r)return -EINVAL;
    int result=0;uint64_t epoch=0;
    if(r->no_remove || r->system_component || (r->kind!=DESK_PROGRAM_DOSC &&
        (r->ownership[0] ? !own_root_allowed(s,r->location) : system_path(r->location))))result=-EPERM;
    else if(r->ownership[0] && (r->kind!=DESK_PROGRAM_WIN32 || !r->command[0]))return own_remove(s,r);
    else if(r->kind==DESK_PROGRAM_WIN32){
        epoch=s->epoch ? s->epoch(s->ctx) : 0;
        result=s->registry_run ? s->registry_run(s->ctx,r->key) : -ENOSYS;
    }else if(r->kind==DESK_PROGRAM_GAME){
        uint32_t bytes=0;result=s->game ? s->game(s->ctx,r->game,1,&bytes) : -ENOSYS;
        if(result>=0)result=0;
        if(!result){
            char legacy[128],spelled[128],full[1024];snprintf(legacy,sizeof(legacy),"/system/settings/dos-game-%u.cfg",r->game);
            result=path(s,ciuki_settings_path(legacy,spelled,sizeof(spelled)),full,sizeof(full)); /* fx-folderids */if(!result && unlink(full) && errno!=ENOENT)result=-errno;
        }
        /* fx-accuninst: the registration goes too, before the pending marker
         * (kept until the end) so a failed attempt is retried in full. */
        if(!result && s->unregister_game){result=s->unregister_game(s->ctx,r->game);if(result==-ENOENT)result=0;}
    }else if(r->kind==DESK_PROGRAM_DOSC){
        /* fx-accuninst G1: one transaction on the DOS Box's own C:. */
        uint32_t kib=0;
        if(strncmp(r->key,"DOSC/",5) || !r->key[5])result=-EINVAL;
        else result=s->dos_remove ? s->dos_remove(s->ctx,r->key+5,&kib) : -ENOSYS;
    }else if(r->kind==DESK_PROGRAM_DOS || r->kind==DESK_PROGRAM_NATIVE){
        char normalized[260],full[1024];
        if(!normal(r->location,normalized) ||
           (!cp_program_contains("/Games",normalized) && !cp_program_contains("/Programs",normalized)) ||
           !strcasecmp(normalized,"/Games") || !strcasecmp(normalized,"/Programs"))result=-EPERM;
        else {
            result=own_blocks_inferred(s,normalized);
            if(result>0)result=-EPERM;
            if(!result)result=path(s,normalized,full,sizeof(full));uint64_t bytes=0;unsigned budget=WALK_ENTRIES;
            if(!result)result=walk(full,WALK_DEPTH,&budget,WALK_PROBE,&bytes); /* preflight: bounds and write access */
            budget=WALK_ENTRIES;if(!result)result=walk(full,WALK_DEPTH,&budget,1,&bytes);
        }
    }else result=-EINVAL;
    if(!result){
        /* Win32 success means the process exited, not that it unregistered.
         * Keep its shortcuts until a fresh inventory proves key absence. */
        if(r->kind==DESK_PROGRAM_WIN32 && s->registry_check){
            int present=s->registry_check(s->ctx,r->key),last=0;
            unsigned retries=0;
            /* fx-accuninst: an uninstaller that delegated to a temporary
             * copy (NSIS: original exits, Au_.exe removes) is still at work
             * while a process started after the UninstallString lives. Wait
             * for the key to go, bounded; a cancelled or failed uninstaller
             * leaves no such process and keeps its key: -EAGAIN at once.
             * fx-acc12: a check the registry service did not answer in time
             * (cp_program_transient) says nothing about the key: keep
             * waiting while the delegate lives, then ask again at most
             * CP_PROGRAM_CHECK_RETRIES times. Only an answer (absent,
             * present, or a lasting error) ends the removal. */
            for(unsigned poll=0;s->pause && poll<CP_PROGRAM_SETTLE_POLLS;poll++){
                if(!present || (present<0 && !cp_program_transient(present)))break;
                if(present>0 && !s->newer)break;
                int live=s->newer ? s->newer(s->ctx,epoch) : 0;
                if(present>0 && live<=0)break;
                if(present<0){
                    if(present!=last && s->trace){
                        char line[200],name[64];snprintf(name,sizeof(name),"%s",r->name);
                        for(char *c=name;*c;c++)if((unsigned char)*c<32 || *c==127)*c='?';
                        snprintf(line,sizeof(line),"[control] remove settle name=%s check=%d live=%d poll=%u\n",name,present,live,poll);
                        s->trace(s->ctx,line);
                    }
                    last=present;
                    if(live<=0 && ++retries>CP_PROGRAM_CHECK_RETRIES)break;
                }
                s->pause(s->ctx);present=s->registry_check(s->ctx,r->key);
            }
            result=present<0 ? present : present ? -EAGAIN : 0;
        }else if(r->kind==DESK_PROGRAM_WIN32){
            struct desk_uninstall_entry *fresh=calloc(DESK_UNINSTALL_MAX,sizeof(*fresh));
            int n=fresh && s->registry_list ? s->registry_list(s->ctx,fresh,DESK_UNINSTALL_MAX) : -ENOMEM;
            if(n<0)result=n;
            /* An incomplete snapshot cannot prove that a surviving key is absent. */
            if(n>0 && fresh[0].inventory_more)result=-EAGAIN;
            for(int i=0;i<n;i++)if(!strcmp(fresh[i].key,r->key))result=-EAGAIN;
            free(fresh);
        }
    }
    if(!result && r->kind==DESK_PROGRAM_WIN32 && r->ownership[0])result=own_remove(s,r);
    return result;
}
/* The UI thread's part: shortcuts (icon identities persisted before any
 * record is deleted, so a failed save or a restart never loses what a retry
 * needs), the bundled title's pending marker last, and the record. */
int cp_program_remove_finish(struct cp_program_store *s,const struct desk_uninstall_entry *r,int result)
{
    if(!s || !r)return -EINVAL;
    if(!result && r->ownership[0])result=own_finish(s,r);
    else if(!result && !(r->kind==DESK_PROGRAM_DOSC && !strncmp(r->key,"DOSC/OWN:",9)))result=cp_program_shortcuts(s,r->location);
    if(!result && r->kind==DESK_PROGRAM_GAME){
        char rel[64],full[1024];snprintf(rel,sizeof(rel),"/System/REMOVE%u.PND",r->game);
        result=path(s,rel,full,sizeof(full));
        if(!result && unlink(full) && errno!=ENOENT)result=-errno;
    }
    cp_program_record(s,r,result);return result;
}
int cp_program_remove(struct cp_program_store *s,const struct desk_uninstall_entry *r)
{
    if(!s || !r)return -EINVAL;
    return cp_program_remove_finish(s,r,cp_program_remove_begin(s,r));
}
const char *cp_program_kind(unsigned kind)
{
    static const char *const kinds[]={"win32","bundled-dos","dos","native","dos-c"};
    return kind<5 ? kinds[kind] : "invalid";
}
const char *cp_program_package(unsigned game)
{ return game && game<=sizeof(packages)/sizeof(*packages) ? packages[game-1] : NULL; }
static void record_name(char out[64],const char *name)
{ snprintf(out,64,"%s",name);for(char *p=out;*p;p++)if((unsigned char)*p<32 || *p==127)*p='?'; }
void cp_program_record(struct cp_program_store *s,const struct desk_uninstall_entry *r,int result)
{
    if(s->log){char line[256];
        char name[64];record_name(name,r->name);
        snprintf(line,sizeof(line),"[control] remove name=%s kind=%s result=%d\n",name,cp_program_kind(r->kind),result);s->log(s->ctx,line);
    }
}
/* FNV-1a over what the list shows: the entry set, never sizes (a running
 * program's size changes would otherwise repeat the whole list). */
static uint32_t digest_text(uint32_t h,const char *text)
{ for(;;text++){h=(h^(uint8_t)*text)*16777619u;if(!*text)return h;} }
void cp_program_report(struct cp_program_store *s,const struct desk_uninstall_entry *e,int count,uint32_t *last)
{
    if(!s || !s->log)return;
    char line[256];unsigned removable=0;uint32_t h=2166136261u;
    for(int i=0;i<count;i++){
        int locked=e[i].no_remove || e[i].system_component;removable+=!locked;
        char kind[3]={(char)('0'+(e[i].kind&7)),(char)('0'+locked),0};
        h=digest_text(digest_text(digest_text(h,kind),e[i].name),e[i].key[0] ? e[i].key : e[i].location);
    }
    snprintf(line,sizeof(line),"[control] programs count=%d more=%u removable=%u digest=%08x dos=%d result=%d\n",
             count>0 ? count : 0,count>0 ? e[0].inventory_more : 0u,removable,count>0 ? (unsigned)h : 0u,s->dos_state,count<0 ? count : 0);
    s->log(s->ctx,line);
    if(count<=0 || (last && *last==h))return;
    if(last)*last=h;
    for(int i=0;i<count;i++){
        char name[64];record_name(name,e[i].name);
        snprintf(line,sizeof(line),"[control] program index=%d kind=%s protected=%u size_kb=%llu name=%s\n",i,cp_program_kind(e[i].kind),
                 (unsigned)(e[i].no_remove || e[i].system_component),(unsigned long long)((e[i].disk_bytes+1023)/1024),name);
        s->log(s->ctx,line);
    }
}
int cp_program_installer(const char *name)
{
    if(!name || strlen(name)>DESK_ARG_MAX)return 0;
    const char *base=strrchr(name,'/');base=base ? base+1 : name;
    size_t n=strlen(base);return !strcasecmp(base,"SETUP.EXE") || !strcasecmp(base,"INSTALL.EXE") || (n>4 && !strcasecmp(base+n-4,".BAT"));
}
