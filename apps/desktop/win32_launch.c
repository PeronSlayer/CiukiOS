/* Bounded shell records; no shell interpreter. SPDX-License-Identifier: MIT */
#include "win32_adapter.h"
#include "../dosbox/autorun.h"
#include "../dosbox/profile_key.h"
#include "exe_kind.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
extern int desk_w32_dos_media(void) __attribute__((weak));
extern int ciuki_file_info_get(const char *,struct ciuki_file_info *) __attribute__((weak));
extern int ciuki_devctl(int,uint32_t,void *,uint32_t) __attribute__((weak));
__attribute__((weak)) int desk_w32_dos_media(void)
{
    if(!ciuki_devctl)return -ENOSYS;
    int fd=open("/dev/media",O_RDONLY);if(fd<0)return -errno;
    struct ciuki_media_state media={.version=CIUKI_MEDIA_VERSION,.size=sizeof(media)};
    int e=ciuki_devctl(fd,MEDIA_GET_STATE,&media,sizeof(media)) ? -errno : 0;
    close(fd);if(e)return e;
    for(unsigned i=3;i<26;i++)if(media.removable_mask&(1u<<i))return (int)i;
    return -ENODEV;
}
int desk_w32_native_path(const char *path, char *out, size_t cap)
{
    if (!path || !out || !cap) return -EINVAL;
    unsigned skip=0;
    if (path[0] && path[0]!='/' && path[1]==':' && (path[2]=='/' || path[2]=='\\')) {
        if (!((path[0]>='A' && path[0]<='Z') || (path[0]>='a' && path[0]<='z'))) return -EINVAL;
        if (path[0]!='C' && path[0]!='c') {
            int n=snprintf(out,cap,"/mnt/%c%s",path[0]|32,path+2);
            if(n<0 || (size_t)n>=cap)return -ENAMETOOLONG;
            for(char *p=out;*p;p++)if(*p=='\\')*p='/';
            return 0;
        }
        skip=2;
    } else if (path[0]!='/') return -EINVAL;
    size_t n=strlen(path+skip);
    if (n>=cap) return -ENAMETOOLONG;
    for (size_t i=0;i<=n;i++) out[i]=path[i+skip]=='\\' ? '/' : path[i+skip];
    return 0;
}
/* fx-autorun: the Windows name of a native path, the inverse of the
 * namespace the kernel loader uses (src/kernel/proc/win32/loader.c): C: is
 * the root, D: to Z: (and A:/B:) are /mnt/<letter>. On Windows a program's
 * GetModuleFileName and command line name its image "D:\\SETUP.EXE"; with
 * that name the kernel's IS5 admission finds SETUP.INS next to the stub
 * whatever the program's current drive is (a POSIX "/mnt/d/..." name is
 * read relative to the current drive by the Win32 loader namespace). */
int desk_w32_windows_path(const char *path, char *out, size_t cap)
{
    if (!path || !out || !cap) return -EINVAL;
    char drive='C'; const char *rest=path;
    if (path[0] && path[0]!='/' && path[1]==':' && (path[2]=='/' || path[2]=='\\' || !path[2])) {
        if (!((path[0]>='A' && path[0]<='Z') || (path[0]>='a' && path[0]<='z'))) return -EINVAL;
        drive=(char)(path[0]&~32); rest=path+2;
    } else if (path[0]!='/') return -EINVAL;
    else if (!strncmp(path,"/mnt/",5) && path[5]>='a' && path[5]<='z' && (path[6]=='/' || !path[6])) {
        drive=(char)(path[5]-'a'+'A'); rest=path+6;
    }
    while (*rest=='/' || *rest=='\\') rest++;
    size_t n=strlen(rest);
    if (n+4>cap) return -ENAMETOOLONG;
    out[0]=drive; out[1]=':'; out[2]='\\';
    for (size_t i=0;i<=n;i++) out[3+i]=rest[i]=='/' ? '\\' : rest[i];
    return 0;
}
/* fx-autorun: Start > Run, Files and My Computer, desktop shortcuts, the
 * Startup folder and AutoPlay all reach this classification. PE images and
 * 16-bit Windows (NE) programs go to the Win32 personality, whose spawn
 * admission starts the InstallShield 5 bootstrap for an IS5 setup stub and
 * refuses any other 16-bit Windows program with its own dialog; every other
 * MZ program (plain DOS, LE/LX DOS-extended, NE for OS/2) runs in the DOS
 * Box. The rule is exe_kind.h's (Wine get_image_params). */
int desk_w32_identify(const char *path)
{
    FILE *f=fopen(path,"rb");if(!f)return -errno;
    uint8_t h[DESK_EXE_HEADER];size_t n=fread(h,1,sizeof(h),f);
    /* fx-inst-msi: an .msi is a document (Msi.Package association), not an image. */
    int result=-ENOEXEC;
    if(n>=4 && !memcmp(h,"\177ELF",4)) result=DESK_W32_ELF;
    else if(n>=2 && h[0]=='M' && h[1]=='Z') {
        uint32_t at=desk_exe_lfanew(h,n);uint8_t next[DESK_EXE_HEADER];size_t got=0;
        if(at && !fseek(f,(long)at,SEEK_SET)) got=fread(next,1,sizeof(next),f);
        int kind=desk_exe_classify(h,n,got ? next : NULL,got);
        result=kind==DESK_EXE_WIN32 || kind==DESK_EXE_WIN16 ? DESK_W32_PE : DESK_W32_DOS;
    } else {
        size_t len=strlen(path);
        if (len>=4 && (!strcasecmp(path+len-4,".com") || !strcasecmp(path+len-4,".bat")) && n) result=DESK_W32_DOS;
    }
    if(ferror(f))result=-EIO;
    if(fclose(f))result=-EIO;
    return result;
}
/* Translate every component through FAT's actual alias, including parents.
 * Never invent a ~1 name: aliases may collide or have a different suffix. */
static int dos_alias(const char *native,char *out,size_t cap,int directory)
{
    struct ciuki_file_info item;
    if(!ciuki_file_info_get)return -EOPNOTSUPP;
    if(ciuki_file_info_get(native,&item))return -errno;
    if(directory && !(item.attributes&CIUKI_ATTR_DIRECTORY))return -ENOTDIR;
    char windows[260];int e=desk_w32_windows_path(native,windows,sizeof(windows));if(e)return e;
    char prefix[260]="/";const char *part=native+1;
    if(!strncmp(native,"/mnt/",5) && native[5] && (!native[6] || native[6]=='/')) {
        memcpy(prefix,native,6);prefix[6]=0;part=native+6;if(*part)part++;
    }
    size_t used=3; if(cap<4)return -ENAMETOOLONG;
    memcpy(out,windows,3);out[3]=0;
    while(*part) {
        const char *end=strchr(part,'/');size_t n=end ? (size_t)(end-part) : strlen(part);
        if(!n || (n==1 && part[0]=='.') || (n==2 && !memcmp(part,"..",2)))return -EINVAL;
        size_t at=strlen(prefix);
        if(at+n+2>sizeof(prefix))return -ENAMETOOLONG;
        if(at>1)prefix[at++]='/';memcpy(prefix+at,part,n);prefix[at+n]=0;
        struct ciuki_file_info info;
        if(!ciuki_file_info_get)return -EOPNOTSUPP;
        if(ciuki_file_info_get(prefix,&info))return -errno;
        if(!(info.mask&CIUKI_FILE_INFO_SHORT_NAME) || !memchr(info.short_name,0,sizeof(info.short_name)) || !info.short_name[0])return -EOPNOTSUPP;
        size_t len=strlen(info.short_name);
        if(strpbrk(info.short_name," \t\r\n\\/:;&|><\"%") || len>12)return -EOPNOTSUPP;
        if(used+len+2>cap)return -ENAMETOOLONG;
        if(used>3)out[used++]='\\';memcpy(out+used,info.short_name,len+1);used+=len;
        if(!end)break;part=end+1;
    }
    return 0;
}
/* The managed DOS C: is private. DFV2 maps host C: to guest D: and
 * the first mounted removable host volume to E: (dos_file_vm.c).
 * Native drive letters therefore cannot be copied into guest commands. */
static int dos_guest_drive(char *path)
{
    if(path[0]=='C'){path[0]='D';return 0;}
    if(path[0]<'D' || path[0]>'Z')return -EOPNOTSUPP;
    int removable=desk_w32_dos_media ? desk_w32_dos_media() : -EOPNOTSUPP;
    if(removable<0)return removable;
    if(path[0]!='A'+removable)return -ENODEV;
    path[0]='E';return 0;
}
int desk_w32_dos_path(const char *native,char *out,size_t cap,int directory)
{
    int e=dos_alias(native,out,cap,directory);return e ? e : dos_guest_drive(out);
}
/* The program's native path and its working folder: Start in, or the
 * program's own folder when Start in is empty (as Windows 98 starts it). */
static int dos_folder(const struct desk_launch_record *r,char path[260],char cwd[260])
{
    int e=desk_w32_native_path(r->target,path,260);if(e)return e;
    if(r->directory[0])return desk_w32_native_path(r->directory,cwd,260);
    strcpy(cwd,path);char *slash=strrchr(cwd,'/');if(!slash)return -EINVAL;if(slash==cwd)slash[1]=0;else *slash=0;
    return 0;
}
/* fx-openwith: the DOS program's command tail. The record's arguments are
 * text the user may have typed: they are copied as they are (control
 * characters and shell operators, and every '%', stay refused). Where Files
 * or the desktop named a document for the program (the record's structured
 * document field, shell_link.h), Windows 98's 8.3 path goes at the recorded
 * offset: here its FAT alias in the DOS Box's drive mapping (desk_w32_dos_path:
 * C: is D:, a removable volume E:). The expanded tail is at most 125
 * characters (the PSP command tail) and, with the program, 254. */
static int dos_arguments(const struct desk_launch_record *r,struct desk_dos_startup *out)
{
    const char *in=r->arguments;char *tail=out->arguments;size_t at=0,limit=125,length=strlen(in);
    if(strlen(out->executable)+1+limit>254)limit=254-strlen(out->executable)-1;
    if(strpbrk(in,"\r\n;&|><%"))return -EINVAL;
    size_t from=0;
    for(unsigned k=0;k<=r->document_count && k<=DESK_LAUNCH_DOCS;k++){
        size_t upto=k<r->document_count ? r->document_at[k] : length;
        if(upto<from || upto>length)return -EINVAL;
        if(at+(upto-from)>limit)return -E2BIG;
        memcpy(tail+at,in+from,upto-from);at+=upto-from;from=upto;
        if(k<r->document_count){
            const char *native=desk_launch_document(r,k);char alias[260];
            if(!native || native[0]!='/' || strpbrk(native,"\r\n;&|><%"))return -EINVAL;
            int e=desk_w32_dos_path(native,alias,sizeof(alias),0);if(e)return e;
            size_t n=strlen(alias);if(at+n>limit)return -E2BIG;
            memcpy(tail+at,alias,n);at+=n;
        }
    }
    tail[at]=0;return 0;
}
int desk_w32_dos_prepare(const struct desk_launch_record *r,struct desk_dos_startup *out)
{
    if(!r || !out || !desk_launch_valid(r))return -EINVAL;
    memset(out,0,sizeof(*out));char path[260],cwd[260];
    int e=dos_folder(r,path,cwd);if(e)return e;
    /* Validate cwd first so a missing Start in reports its own failure. */
    e=dos_alias(cwd,out->directory,sizeof(out->directory),1);if(e)return e;
    /* fx-doslongpath round 2: 66 characters (desk_w32_dos_folder_over); the
     * 68-byte field admitted 67, which the DOS Box typist then refused
     * without a word (apps/dosbox/startup.h). */
    if(strlen(out->directory)>DESK_DOS_FOLDER_MAX)return -ENAMETOOLONG;
    e=dos_alias(path,out->executable,sizeof(out->executable),0);if(e)return e;
    /* Only native root has an established physical DOS assignment (C:).
     * A removable guest E: says nothing about its post-reboot drive letter. */
    if(out->executable[0]=='C' && out->directory[0]=='C') {
        strcpy(out->physical_executable,out->executable);
        strcpy(out->physical_directory,out->directory);
    }
    if(dosbox_native_key(path,out->profile))return -errno;
    e=dos_guest_drive(out->directory);if(e)return e;
    e=dos_guest_drive(out->executable);if(e)return e;
    return dos_arguments(r,out);
}
/* fx-doslongpath round 2: an MS-DOS program's working folder must fit the
 * 67-byte CDS (66 characters with the drive, 8.3 names), as on Windows 95/98:
 * Microsoft KB Q154059 ("the MS-DOS limitation of 66 characters, including
 * the drive and colon, still applies. Long filenames are counted as 8
 * characters"; "by design"), Resource Kit ch. 10 (80-character short paths).
 * desk_w32_dos_prepare refuses such a folder with -ENAMETOOLONG; the caller
 * of a failed launch asks here whether that was the cause, to say so. Writes
 * the folder's MS-DOS path (physical drive letter) and returns its length
 * when it exceeds 66 characters, 0 when it fits or the target is not an
 * MS-DOS program, -errno when it cannot be determined. Worker thread
 * (metadata reads). desk_w32_dos_folder_length: the folder's MS-DOS path
 * and its length for any target. */
int desk_w32_dos_folder_length(const struct desk_launch_record *r,char *out,size_t cap)
{
    if(!r || !out || cap<4 || !desk_launch_valid(r))return -EINVAL;
    /* A long name can have a longer alias ("a b" is AB~1): a legal folder's
     * MS-DOS path can exceed MAX_PATH; its length is still reported. */
    char path[260],cwd[260],full[520];int e=dos_folder(r,path,cwd);if(e)return e;
    e=dos_alias(cwd,full,sizeof(full),1);if(e)return e;
    snprintf(out,cap,"%s",full);return (int)strlen(full);
}
int desk_w32_dos_folder_over(const struct desk_launch_record *r,char *out,size_t cap)
{
    if(!r || !out || cap<4 || !desk_launch_valid(r))return -EINVAL;
    char path[260];int e=desk_w32_native_path(r->target,path,sizeof(path));if(e)return e;
    if(desk_w32_identify(path)!=DESK_W32_DOS)return 0;
    e=desk_w32_dos_folder_length(r,out,cap);
    return e<0 ? e : (unsigned)e>DESK_DOS_FOLDER_MAX ? e : 0;
}
/* fx-bc-dospipe (AX-17): DOS_PIPE's DOS Box. The Terminal names the program
 * and its working directory natively; they get the same FAT aliases and
 * DFV2 drive mapping as a shortcut or a Files launch (desk_w32_dos_prepare,
 * physical paths unused: a pipe never restarts in CiukiDOS mode), and the
 * DOS Box takes them in its pipe mode. Input thread only (static records). */
struct desktop;
int desk_task_launch_args(struct desktop *,const char *,const char *const *,unsigned) __attribute__((weak));
int desk_dos_pipe_launch(struct desktop *d,const char *program,const char *arguments,const char *directory)
{
    static struct desk_launch_record record;static struct desk_dos_startup startup;
    if(!desk_task_launch_args)return -ENOSYS;
    if(!program || !arguments || !directory || strlen(program)>=sizeof(record.target) ||
       strlen(arguments)>=sizeof(record.arguments) || strlen(directory)>=sizeof(record.directory))return -ENAMETOOLONG;
    memset(&record,0,sizeof(record));record.show=1;
    snprintf(record.label,sizeof(record.label),"DOS");
    strcpy(record.target,program);strcpy(record.arguments,arguments);strcpy(record.directory,directory);
    int e=desk_w32_dos_prepare(&record,&startup);if(e)return e;
    const char *args[]={"--pipe","--executable",startup.executable,"--arguments",startup.arguments,
        "--directory",startup.directory,"--profile-key",startup.profile};
    return desk_task_launch_args(d,"dosbox",args,9);
}
/* fx-dosfromwin: a .PIF named as the program. Windows 98 runs the program the
 * PIF names with its settings (Resource Kit ch. 25 "Changing PIF Files"); the
 * basic section holds the program (offset 24h, 63 bytes), the Start in folder
 * (65h, 64 bytes) and the parameters (A5h, 64 bytes), the fields Wine 10.0
 * reads (programs/winevdm/winevdm.c pifhead_t, read_pif_file, pif_cmd: the
 * PIF's parameters only when the command line has none). A program without a
 * folder is the PIF's neighbour. Writes the native program path, the
 * arguments and the native directory; -errno. */
int desk_dos_pif_target(const char *pif_native,const char *arguments,const char *directory,
                        char *program,size_t program_cap,char *args_out,size_t args_cap,char *dir_out,size_t dir_cap)
{
    if(!pif_native || pif_native[0]!='/' || !arguments || !directory)return -EINVAL;
    FILE *f=fopen(pif_native,"rb");if(!f)return -errno;
    uint8_t head[0x171];size_t n=fread(head,1,sizeof(head),f);int bad=ferror(f);
    if(fclose(f) || bad)return -EIO;
    if(n<sizeof(head))return -ENOEXEC;
    char name[64],start[65],params[65];
    const struct { const uint8_t *at; size_t size; char *out; } fields[]={{head+0x24,63,name},{head+0x65,64,start},{head+0xA5,64,params}};
    for(unsigned k=0;k<3;k++){
        size_t len=0;while(len<fields[k].size && fields[k].at[len])len++;
        memcpy(fields[k].out,fields[k].at,len);fields[k].out[len]=0;
        while(len && fields[k].out[len-1]==' ')fields[k].out[--len]=0;
        for(size_t j=0;j<len;j++)if((unsigned char)fields[k].out[j]<32 || (unsigned char)fields[k].out[j]>126)return -ENOEXEC;
    }
    if(!name[0])return -ENOEXEC;
    int e;
    if(name[1]==':' || name[0]=='\\' || name[0]=='/') {
        if(name[0]=='\\' || name[0]=='/'){char drive[68];snprintf(drive,sizeof(drive),"C:%s",name);e=desk_w32_native_path(drive,program,program_cap);}
        else e=desk_w32_native_path(name,program,program_cap);
        if(e)return e;
    } else {
        const char *slash=strrchr(pif_native,'/');size_t folder=(size_t)(slash-pif_native)+1;
        if(folder+strlen(name)+1>program_cap)return -ENAMETOOLONG;
        memcpy(program,pif_native,folder);
        for(size_t j=0;;j++){program[folder+j]=name[j]=='\\' ? '/' : name[j];if(!name[j])break;}
    }
    const char *use=*arguments ? arguments : params;
    if(strlen(use)>=args_cap)return -E2BIG;
    strcpy(args_out,use);
    if(*directory){ if(strlen(directory)>=dir_cap)return -ENAMETOOLONG; strcpy(dir_out,directory); }
    else if(start[0]) { e=desk_w32_native_path(start,dir_out,dir_cap);if(e)return e; }
    else dir_out[0]=0;
    return 0;
}
/* fx-openwith round 3: a Win32 caller (ShellExecute, CreateProcess) names a file in
 * its command line with the drive letters it sees (C: is the host's root; the
 * short path ShellExecute produces for a DOS program, Windows 98 hands it the
 * 8.3 name). The DOS VM's C: is its own private drive: DFV2 maps the host's C: to
 * D: and the removable volume to E: (dos_guest_drive). So each blank-separated
 * word of the tail that starts with an absolute Win32 path of an existing file or
 * folder is given as the DOS VM sees it (FAT alias per component, guest drive);
 * any other word, and a word that cannot be mapped, stays as the caller wrote it.
 * A tail that would pass 125 characters (the PSP command tail) is left alone. */
/* Round 4: a word is quote-aware (blanks inside a pair of quotes belong to it) and may carry a switch glued to
 * the path ("/f:C:\\x", "-o=C:\\x", "/f:\"C:\\a b\\c\""): the prefix is an optional quote and an optional
 * "/" or "-" switch name ending in ':' or '='; a path found after it is replaced by its DOS spelling, and the
 * quotes around it go (the alias never holds blanks and a DOS program does not strip quotes). */
static int dos_map_word(const char *p,size_t n,char *out,size_t cap,size_t *used)
{
    size_t i=0;int quoted=0;
    if(i<n && p[i]=='"'){quoted=1;i++;}
    if(i<n && (p[i]=='/' || p[i]=='-')){
        size_t j=i+1;
        while(j<n && p[j]!=':' && p[j]!='=' && p[j]!='"' && p[j]!='\\' && p[j]!='/' && p[j]!=' ' && p[j]!='\t')j++;
        if(j<n && (p[j]==':' || p[j]=='=')){i=j+1;if(i<n && p[i]=='"'){quoted=1;i++;}}
    }
    if(!(i+2<n && ((p[i]>='A' && p[i]<='Z') || (p[i]>='a' && p[i]<='z')) && p[i+1]==':' && (p[i+2]=='\\' || p[i+2]=='/')))return 0;
    size_t end=i;
    if(quoted){while(end<n && p[end]!='"')end++;}
    else end=n;
    size_t len=end-i;
    if(quoted && (end>=n || end+1!=n))return 0;       /* unterminated, or text after the closing quote: left as written */
    if(!quoted && memchr(p+i,'"',len))return 0;
    if(len>=260)return 0;
    char word[260],native[260],alias[260];
    memcpy(word,p+i,len);word[len]=0;
    if(desk_w32_native_path(word,native,sizeof(native)) || desk_w32_dos_path(native,alias,sizeof(alias),0))return 0;
    size_t head=0;                                    /* the switch text up to the path, without quotes */
    for(size_t k=0;k<i;k++)if(p[k]!='"')head++;
    size_t al=strlen(alias);
    if(*used+head+al>=cap)return -1;
    for(size_t k=0;k<i;k++)if(p[k]!='"')out[(*used)++]=p[k];
    memcpy(out+*used,alias,al);*used+=al;
    return 1;
}
static void dos_map_tail(const char *in,char *out,size_t cap)
{
    size_t at=0;const char *p=in;
    while(*p){
        if(*p==' ' || *p=='\t'){ if(at+1>=cap){out[0]=0;return;} out[at++]=*p++; continue; }
        const char *end=p;int q=0;
        while(*end && (q || (*end!=' ' && *end!='\t'))){if(*end=='"')q=!q;end++;}
        size_t n=(size_t)(end-p);
        int r=dos_map_word(p,n,out,cap,&at);
        if(r<0){out[0]=0;return;}
        if(!r){
            if(at+n>=cap){out[0]=0;return;}
            memcpy(out+at,p,n);at+=n;
        }
        p=end;
    }
    out[at]=0;
}
/* fx-dosfromwin: DOS_RUN's DOS Box (the DOS agent's request for a program a
 * Win32 or Win16 caller started). Program and directory get the FAT aliases
 * and DFV2 drive mapping of a shortcut launch (desk_w32_dos_prepare), so its
 * PIF, _DEFAULT.PIF and Apps.inf adoption apply by the program's identity;
 * a .PIF target runs the program it names with that PIF's settings for this
 * launch (--pif). With DESK_DOS_RUN_SHELL the program is COMMAND.COM: the DOS
 * session's own interpreter (C:\COMMAND.COM, its MS-DOS Prompt profile
 * "@PROMPT", as Windows 98 gives COMMAND.COM the MS-DOS Prompt PIF) gets the
 * caller's command line, redirection included. --waited makes the DOS Box
 * report the program's exit word (DOS_PIPE_EXIT) and honour "Close on exit"
 * at once, as Windows 98 does; with the caller's descriptors (pipe: the
 * request's attachments wait in d->launch_pipe) it runs in pipe mode. The
 * caller (client.c) sets the window's first state. Input thread only. */
int desk_dos_run_launch(struct desktop *d,uint32_t flags,int pipe,const char *program,const char *arguments,const char *directory)
{
    static struct desk_launch_record record;static struct desk_dos_startup startup;
    static char pif_path[260],target[260],args[126],dir[260];
    if(!desk_task_launch_args)return -ENOSYS;
    if(!program || !arguments || !directory || (flags&~3u))return -EINVAL;
    if(strlen(program)>=sizeof(target) || strlen(arguments)>=sizeof(args) || strlen(directory)>=sizeof(dir))return -ENAMETOOLONG;
    int e=0,pif=0,ask_parameters=0,shell=!!(flags&2u);   /* DESK_DOS_RUN_SHELL */
    memset(&record,0,sizeof(record));memset(&startup,0,sizeof(startup));
    if(*directory){e=desk_w32_native_path(directory,dir,sizeof(dir));if(e)return e;}else dir[0]=0;
    if(shell) {
        /* The caller's own command line for COMMAND.COM (/C, /K, or none). */
        for(const char *q=arguments;*q;q++)if(*q=='\r' || *q=='\n')return -EINVAL;
        char cwd[260];
        if(dir[0])snprintf(cwd,sizeof(cwd),"%s",dir);
        else snprintf(cwd,sizeof(cwd),"/");
        e=desk_w32_dos_path(cwd,startup.directory,sizeof(startup.directory),1);if(e)return e;
        snprintf(startup.executable,sizeof(startup.executable),"C:\\COMMAND.COM");
        snprintf(startup.arguments,sizeof(startup.arguments),"%s",arguments);
        snprintf(startup.profile,sizeof(startup.profile),"@PROMPT");
    } else {
        e=desk_w32_native_path(program,target,sizeof(target));if(e)return e;
        size_t len=strlen(target);
        if(len>4 && !strcasecmp(target+len-4,".pif")) {
            snprintf(pif_path,sizeof(pif_path),"%s",target);pif=1;
            char resolved[260],pif_dir[260];
            e=desk_dos_pif_target(pif_path,arguments,dir,resolved,sizeof(resolved),args,sizeof(args),pif_dir,sizeof(pif_dir));
            if(e)return e;
            snprintf(target,sizeof(target),"%s",resolved);snprintf(dir,sizeof(dir),"%s",pif_dir);
        } else snprintf(args,sizeof(args),"%s",arguments);
        {   /* round 3: the file names of the caller's line as the DOS VM sees them; the parameters a PIF ending in "?" asks for */
            char mapped[sizeof(args)];dos_map_tail(args,mapped,sizeof(mapped));
            if(mapped[0] || !args[0])snprintf(args,sizeof(args),"%s",mapped);
            size_t al=strlen(args);
            ask_parameters=pif && !*arguments && al && args[al-1]=='?' && (al==1 || args[al-2]==' ');
        }
        record.show=1;snprintf(record.label,sizeof(record.label),"DOS");
        if(strlen(target)>=sizeof(record.target) || strlen(args)>=sizeof(record.arguments) || strlen(dir)>=sizeof(record.directory))return -ENAMETOOLONG;
        strcpy(record.target,target);strcpy(record.arguments,args);strcpy(record.directory,dir);
        e=desk_w32_dos_prepare(&record,&startup);if(e)return e;
        size_t tl=strlen(startup.executable);
        if(tl>4 && !strcasecmp(startup.executable+tl-4,".bat")) {
            /* A batch file runs as Wine's create_cmd_process runs it
             * ("COMSPEC /s/c batch"), in a secondary COMMAND.COM: the DOS Box
             * waits for that shell's exit, not for the batch's first
             * program, and a PAUSE inside it is not the prompt. Its
             * profile stays the batch file's. */
            char line[sizeof(startup.arguments)];
            int ln=snprintf(line,sizeof(line),"/C %s%s%s",startup.executable,startup.arguments[0] ? " " : "",startup.arguments);
            if(ln<0 || (size_t)ln>125)return -E2BIG;
            strcpy(startup.arguments,line);
            snprintf(startup.executable,sizeof(startup.executable),"C:\\COMMAND.COM");
            shell=1;
        }
    }
    const char *argv[16];unsigned n=0;
    argv[n++]="--waited";
    if(pipe)argv[n++]="--pipe";
    if(shell)argv[n++]="--shell";
    argv[n++]="--executable";argv[n++]=startup.executable;argv[n++]="--arguments";argv[n++]=startup.arguments;
    argv[n++]="--directory";argv[n++]=startup.directory;argv[n++]="--profile-key";argv[n++]=startup.profile;
    if(pif){argv[n++]="--pif";argv[n++]=pif_path;}
    if(ask_parameters && !pipe)argv[n++]="--ask-parameters";
    return desk_task_launch_args(d,"dosbox",argv,n);
}
/* fx-dosfromwin: the DOS window's first state for the caller's
 * STARTUPINFO wShowWindow: SW_SHOWMAXIMIZED (3) maximised; SW_HIDE (0),
 * SW_SHOWMINIMIZED (2), SW_MINIMIZE (6), SW_SHOWMINNOACTIVE (7) and
 * SW_FORCEMINIMIZE (11) minimised (a desktop window cannot be hidden; an
 * installer's hidden batch step must not cover its own window); any other
 * value normal. Values as a shortcut's Run (1, 3, 7). */
unsigned desk_dos_run_show(uint32_t show)
{
    return show==3 ? 3u : (show==0 || show==2 || show==6 || show==7 || show==11) ? 7u : 1u;
}
/* Compatibility formatter; new callers retain all three startup fields. */
int desk_w32_dos_command(const struct desk_launch_record *r,char *out,size_t cap)
{
    struct desk_dos_startup startup;int e=desk_w32_dos_prepare(r,&startup);if(e)return e;
    int n=snprintf(out,cap,"%s%s%s",startup.executable,startup.arguments[0]?" ":"",startup.arguments);
    return n<0 || (size_t)n>=cap ? -E2BIG : 0;
}
int ciuki_win32_shell_launch(const struct desk_launch_record *record)
{
    if(!record || !desk_launch_valid(record))return -EINVAL;
    char path[260];int error=desk_w32_native_path(record->target,path,sizeof(path));
    if(error)return error;
    int kind=desk_w32_identify(path);
    return kind<0 ? kind : desk_w32_launch((enum desk_w32_kind)kind,record);
}
int ciuki_win32_shell_launch_origin(const struct desk_launch_record *record, unsigned origin)
{
    if (!record || !desk_launch_valid(record)) return -EINVAL;
    char path[260]; int error=desk_w32_native_path(record->target,path,sizeof(path));
    if (error) return error;
    int kind=desk_w32_identify(path);
    return kind<0 ? kind : desk_w32_launch_origin((enum desk_w32_kind)kind,record,origin);
}

int ciuki_win32_shell_launch_wait(const struct desk_launch_record *record)
{
    if(!record || !desk_launch_valid(record))return -EINVAL;
    char path[260];int e=desk_w32_native_path(record->target,path,sizeof(path));
    if(e)return e;
    int kind=desk_w32_identify(path);
    return kind<0 ? kind : desk_w32_launch_wait((enum desk_w32_kind)kind,record);
}

/* Windows CRT quote/backslash rules; caller supplies its argv bound. */
int desk_w32_arguments(char *text,char **argv,unsigned cap)
{
    char *read=text,*write=text;unsigned count=0;
    while(*read){
        while(*read==' ' || *read=='\t')read++;
        if(!*read)break;
        if(count==cap)return -E2BIG;
        argv[count++]=write;int quoted=0;
        while(*read && (quoted || (*read!=' ' && *read!='\t'))){
            unsigned slashes=0;while(*read=='\\'){slashes++;read++;}
            if(*read=='"'){
                for(unsigned j=0;j<slashes/2;j++)*write++='\\';
                if(slashes%2)*write++='"';else quoted=!quoted;
                read++;
            }else{
                while(slashes--)*write++='\\';
                if(*read)*write++=*read++;
            }
        }
        if(quoted)return -EINVAL;
        while(*read==' ' || *read=='\t')read++;
        *write++=0;
    }
    return (int)count;
}
