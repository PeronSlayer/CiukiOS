/* SPDX-License-Identifier: MIT
 * fx-openwith: the spelling of a file handed to a program on its command
 * line, by the kind of program, as Windows 98's shell32 hands it.
 *
 * Explorer expands a registered verb's %1 / %L to the document's FULL
 * Win32 path (drive letter, backslashes). Microsoft KB Q142275 ("Long File &
 * Path Names Shorten When Launched Using Association"): "Without the
 * quotation marks, short names are the result. With quotation marks, long
 * file names are the result", and "if it is a win32 .exe, the shell passes a
 * long name by default (as %1), if it is not, the shell passes the short
 * name". The Old New Thing 2004-10-20 ("How does Explorer detect whether your
 * program supports long file names?"): the shell reads the program's EXE
 * header; a 32-bit program is assumed to support long names, a 16-bit one
 * only when it is marked Windows 95-compatible (NE header "expected Windows
 * version" 4.0 or later, Wine dlls/krnl386.exe16 ne_expver >= 0x0400), and a
 * program the shell cannot read gets the short name. Wine 10.0
 * dlls/shell32/shlexec.c SHELL_ArgifyW expands %1/%L/%0 to the file as given
 * (a full Win32 path), the registry value supplying the quotes.
 * CiukiOS's own native programs (ELF, and the bundled /System/Win32
 * helpers, which are PE files that take native paths by design:
 * sdk/win32/tools/assocopen.c, sendmail.c) keep the POSIX spelling.
 *
 *   LP_NATIVE  a CiukiOS ELF program or /System helper: "/Games/a b.zip"
 *   LP_WIN32   a PE or a Windows 16-bit program marked Windows 95-compatible:
 *              a quoted "%1" is C:\Games\a b.zip (long name), an unquoted %1
 *              the short path C:\Games\AB~1.ZIP
 *   LP_WIN16   a Windows 16-bit program not so marked: always the short path
 *   LP_DOS     an MS-DOS program: the 8.3 path in the DOS Box's drive mapping.
 *              Only the desktop can compute it (FAT aliases and the DFV2 drive
 *              map: desk_w32_dos_path), so the record carries the native path
 *              in its structured document field (shell_link.h
 *              desk_launch_add_document), never as text in the arguments.
 * Pure string work except lp_target_kind and lp_short_path, which read the
 * program's header and the FAT short names. */
#ifndef DESK_LAUNCH_PATH_H
#define DESK_LAUNCH_PATH_H
#include "exe_kind.h"
#include "shell_link.h"
#include <ciuki/abi.h>
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

enum { LP_NATIVE, LP_WIN32, LP_WIN16, LP_DOS };
/* The FAT metadata call, referenced weakly under a private name (the asm label is the real symbol) so that
 * a program or host test that does not link it gets NULL, whatever other declaration of it the file includes. */
extern int lp_file_info_get(const char *,struct ciuki_file_info *) __asm__("ciuki_file_info_get") __attribute__((weak));

static inline int lp_drive_form(const char *p)
{
    return p && ((p[0]>='A' && p[0]<='Z') || (p[0]>='a' && p[0]<='z')) && p[1]==':' && (p[2]=='\\' || p[2]=='/' || !p[2]);
}
/* "X:\dir" / "X:/dir" / "/dir" to the native POSIX spelling (C: is the root,
 * the other drives /mnt/<letter>), as desk_w32_native_path. */
static inline int lp_native_path(const char *in,char *out,size_t cap)
{
    if (!in || !out || !cap) return -EINVAL;
    size_t at=0;
    if (lp_drive_form(in)) {
        char drive=(char)(in[0]|32); in+=2;
        if (drive!='c') {
            if (cap<7) return -ENAMETOOLONG;
            memcpy(out,"/mnt/",5); out[5]=drive; at=6;
        }
    } else if (in[0]!='/') return -EINVAL;
    if (!*in && !at) { if (cap<2) return -ENAMETOOLONG; out[0]='/'; out[1]=0; return 0; }
    for (;*in;in++) {
        if (at+1>=cap) return -ENAMETOOLONG;
        out[at++]=*in=='\\' ? '/' : *in;
    }
    out[at]=0; return 0;
}
/* The Win32 spelling of an absolute native path: C:\dir\file, D:\ for
 * /mnt/d, \\server\share\file for //server/share/file. An already Windows
 * path only gets backslashes. -EINVAL for anything that is not a path. */
static inline int lp_windows_path(const char *in,char *out,size_t cap)
{
    if (!in || !out || cap<4) return -EINVAL;
    char drive='C'; const char *rest=in; size_t at=0;
    if (lp_drive_form(in)) { drive=(char)(in[0]&~32); rest=in+2; }
    else if (in[0]=='/' && in[1]=='/' && in[2] && in[2]!='/') {
        out[at++]='\\'; out[at++]='\\';
        for (rest=in+2;*rest;rest++) {
            if (at+1>=cap) return -ENAMETOOLONG;
            out[at++]=*rest=='/' ? '\\' : *rest;
        }
        out[at]=0; return 0;
    } else if (in[0]!='/') return -EINVAL;
    else if (!strncmp(in,"/mnt/",5) && in[5]>='a' && in[5]<='z' && (in[6]=='/' || !in[6])) { drive=(char)(in[5]-'a'+'A'); rest=in+6; }
    out[at++]=drive; out[at++]=':'; out[at++]='\\';
    while (*rest=='/' || *rest=='\\') rest++;
    for (;*rest;rest++) {
        if (at+1>=cap) return -ENAMETOOLONG;
        char c=*rest=='/' ? '\\' : *rest;
        if (c=='\\' && out[at-1]=='\\') continue;
        out[at++]=c;
    }
    out[at]=0; return 0;
}
/* The kind of program the launcher will start for `target` (native or
 * Windows spelling). The header decides, as desk_w32_identify does; a
 * program that cannot be read falls back on its extension (an .exe is a
 * Windows program, .com/.bat/.pif run in the DOS Box). /System helpers keep
 * the native spelling whatever they are. */
static inline int lp_target_kind(const char *target)
{
    char path[512];
    if (!target || lp_native_path(target,path,sizeof(path))) return LP_NATIVE;
    if (!strncmp(path,"/System/",8)) return LP_NATIVE;
    const char *dot=strrchr(path,'.'),*slash=strrchr(path,'/');
    int fallback=LP_NATIVE;
    if (dot && slash && dot>slash) {
        if (!strcasecmp(dot,".exe")) fallback=LP_WIN32;
        else if (!strcasecmp(dot,".com") || !strcasecmp(dot,".bat") || !strcasecmp(dot,".pif")) fallback=LP_DOS;
    }
    FILE *f=fopen(path,"rb"); if (!f) return fallback;
    uint8_t head[DESK_EXE_HEADER],next[DESK_EXE_HEADER]; size_t n=fread(head,1,sizeof(head),f); int kind=fallback;
    if (n>=4 && !memcmp(head,"\177ELF",4)) kind=LP_NATIVE;
    else if (n>=2 && head[0]=='M' && head[1]=='Z') {
        uint32_t at=desk_exe_lfanew(head,n); size_t got=0;
        if (at && !fseek(f,(long)at,SEEK_SET)) got=fread(next,1,sizeof(next),f);
        int exe=desk_exe_classify(head,n,got ? next : NULL,got);
        /* ne_expver (NE+0x3E, little endian word): 0x0400 or more = marked Windows 95-compatible */
        if (exe==DESK_EXE_WIN16) kind=got>0x3f && (next[0x3e]|next[0x3f]<<8)>=0x0400 ? LP_WIN32 : LP_WIN16;
        else kind=exe==DESK_EXE_WIN32 ? LP_WIN32 : LP_DOS;
    }
    fclose(f); return kind;
}
/* A Win32 command line needs quotes around an argument holding a blank or a
 * character cmd.exe, a batch file or a switch parser treats specially. */
static inline int lp_needs_quotes(const char *text)
{
    return !*text || strpbrk(text," \t&()[]{}^=;!'+,%`")!=NULL;
}
/* The 8.3 spelling of an absolute native path as Windows 98 passes a
 * program that does not support long names: C:\DIR~1\FILE~1.ZIP, each
 * component's FAT alias as the file system reports it (never invented: an
 * alias may collide or take another suffix). -EOPNOTSUPP when the volume
 * keeps no short names, -errno when a component cannot be read. */
static inline int lp_short_path(const char *native,char *out,size_t cap)
{
    char path[512];
    int e=lp_native_path(native,path,sizeof(path)); if (e) return e;
    if (!lp_file_info_get || (path[0]=='/' && path[1]=='/')) return -EOPNOTSUPP;   /* no FAT alias: a network name */
    char prefix[512]="/"; const char *part=path+1; char drive='C';
    if (!strncmp(path,"/mnt/",5) && path[5] && (!path[6] || path[6]=='/')) {
        memcpy(prefix,path,6); prefix[6]=0; drive=(char)(path[5]&~32); part=path+6; if (*part) part++;
    }
    if (cap<4) return -ENAMETOOLONG;
    out[0]=drive; out[1]=':'; out[2]='\\'; out[3]=0; size_t used=3;
    while (*part) {
        const char *end=strchr(part,'/'); size_t n=end ? (size_t)(end-part) : strlen(part);
        if (!n) { if (!end) break; part=end+1; continue; }
        size_t at=strlen(prefix);
        if (at+n+2>sizeof(prefix)) return -ENAMETOOLONG;
        if (at>1) prefix[at++]='/';
        memcpy(prefix+at,part,n); prefix[at+n]=0;
        struct ciuki_file_info info;
        if (lp_file_info_get(prefix,&info)) return errno ? -errno : -EIO;
        if (!(info.mask&CIUKI_FILE_INFO_SHORT_NAME) || !memchr(info.short_name,0,sizeof(info.short_name)) || !info.short_name[0]) return -EOPNOTSUPP;
        size_t len=strlen(info.short_name);
        if (strpbrk(info.short_name," \t\r\n\\/:;&|><\"%") || len>12) return -EOPNOTSUPP;
        if (used+len+2>cap) return -ENAMETOOLONG;
        if (used>3) out[used++]='\\';
        memcpy(out+used,info.short_name,len+1); used+=len;
        if (!end) break;
        part=end+1;
    }
    return 0;
}
static inline int lp_absolute(const char *file)
{ return file && (file[0]=='/' || lp_drive_form(file)); }
/* text in double quotes, trailing backslashes doubled (CommandLineToArgvW). */
static inline int lp_quote(const char *text,char *out,size_t cap)
{
    size_t n=strlen(text),slashes=0; while (slashes<n && text[n-1-slashes]=='\\') slashes++;
    if (n+slashes+3>cap) return -E2BIG;
    out[0]='"'; memcpy(out+1,text,n); size_t at=1+n;
    for (size_t i=0;i<slashes;i++) out[at++]='\\';
    out[at++]='"'; out[at]=0; return 0;
}
/* What %1, %L and %0 become for a program of `kind` in a command template.
 * `inside`: the expansion sits between double quotes in the template.
 *   native program        the POSIX path, as it is
 *   Win32 program         inside quotes the long Win32 path; bare, the short
 *                         path (quoted long only when the volume keeps no short
 *                         names, as a program that cannot be sniffed gets them)
 *   Win16 program         the short path whatever the quotes
 *   MS-DOS program        nothing: *document is set and the caller records the
 *                         native path in the structured document field
 * Text that is not an absolute path (a URL, a virtual folder) is kept; a name
 * holding a double quote is refused (-EINVAL). */
static inline int lp_substitute(int kind,const char *file,int inside,char *out,size_t cap,int *document)
{
    *document=0;
    if (!file || !out || !cap || strchr(file,'"')) return -EINVAL;
    if (kind==LP_NATIVE || !lp_absolute(file)) {
        size_t n=strlen(file); if (n>=cap) return -E2BIG;
        memcpy(out,file,n+1); return 0;
    }
    if (kind==LP_DOS) {
        char native[512]; int e=lp_native_path(file,native,sizeof(native)); if (e) return e;
        if (strpbrk(native,"\r\n")) return -EINVAL;
        out[0]=0; *document=1; return 0;
    }
    if (kind==LP_WIN16 || !inside) {
        int e=lp_short_path(file,out,cap);
        if (!e) return 0;
        if (e==-ENAMETOOLONG) return -E2BIG;
    }
    char text[600]; int e=lp_windows_path(file,text,sizeof(text)); if (e) return e==-ENAMETOOLONG ? -E2BIG : e;
    if (!inside && text[0] && lp_needs_quotes(text)) return lp_quote(text,out,cap);
    size_t n=strlen(text); if (n>=cap) return -E2BIG;
    memcpy(out,text,n+1); return 0;
}
/* Names one more file for the program of `kind` at the end of a launch
 * record's arguments, as Explorer does for a drop or Open With: the long path
 * quoted for a Win32 program, the short path for a Win16 one, the POSIX path
 * quoted for a native one, and for an MS-DOS program a document of the
 * record (shell_link.h). A trailing backslash before the closing quote is
 * doubled (CommandLineToArgvW), so "C:\" does not escape its own quote. */
/* A space is due before the next token when the arguments end in text or in a document. */
static inline int lp_space_due(const struct desk_launch_record *r)
{
    size_t at=strlen(r->arguments);
    return at || (r->document_count && r->document_at[r->document_count-1]==at);
}
static inline int lp_append_document(struct desk_launch_record *r,int kind,const char *file)
{
    char text[600],token[640]; int document=0;
    int quote=kind==LP_WIN32 || kind==LP_NATIVE || !lp_absolute(file);   /* else the short path stands alone */
    int e=lp_substitute(kind,file,quote,text,sizeof(text),&document); if (e) return e;
    char native[512]; token[0]=0;
    if (document) { e=lp_native_path(file,native,sizeof(native)); if (e) return e; }
    else if (quote) { e=lp_quote(text,token,sizeof(token)); if (e) return e; }
    else strcpy(token,text);
    size_t at=strlen(r->arguments),n=strlen(token),space=lp_space_due(r);
    if (at+space+n+1>sizeof(r->arguments)) return -E2BIG;
    if (space) r->arguments[at++]=' ';
    memcpy(r->arguments+at,token,n+1);
    return document ? desk_launch_add_document(r,native) : 0;
}
#endif
