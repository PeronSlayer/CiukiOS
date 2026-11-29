/* SPDX-License-Identifier: MIT
 * fx-openwith: the spelling of a file handed to a program on its command
 * line, by the kind of program, as Windows 98's shell32 hands it.
 *
 * Explorer expands a registered verb's %1 / %L to the document's FULL
 * Win32 path (drive letter, backslashes). Microsoft KB Q142275: "if it is a
 * win32 .exe, the shell passes a long name by default (as %1); if it is
 * not, the shell passes the short name", and The Old New Thing 2004-10-20
 * ("How does Explorer detect whether your program supports long file
 * names?": the shell reads the program's EXE header; 32-bit programs are
 * assumed to support long names, 16-bit and unknown ones are not). Wine
 * 10.0 dlls/shell32/shlexec.c SHELL_ArgifyW expands %1/%L/%0 to the file as
 * given (a full Win32 path), the registry value supplying the quotes.
 * CiukiOS's own native programs (ELF, and the bundled /System/Win32
 * helpers, which are PE files that take native paths by design:
 * sdk/win32/tools/assocopen.c, sendmail.c) keep the POSIX spelling.
 *
 *   LP_NATIVE  a CiukiOS ELF program or /System helper: "/Games/a b.zip"
 *   LP_WIN32   a PE or Windows 16-bit program: C:\Games\a b.zip (long name)
 *   LP_DOS     an MS-DOS program: the 8.3 alias in the DOS Box's drive
 *              mapping. Only the desktop can compute it (FAT aliases and the
 *              DFV2 drive map: desk_w32_dos_path), so the record carries the
 *              native path between the markers "%[" and "%]", which
 *              desk_w32_dos_prepare expands. Every other '%' in DOS
 *              arguments stays refused there.
 * Pure string work except lp_target_kind, which reads the program's header. */
#ifndef DESK_LAUNCH_PATH_H
#define DESK_LAUNCH_PATH_H
#include "exe_kind.h"
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

enum { LP_NATIVE, LP_WIN32, LP_DOS };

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
        kind=exe==DESK_EXE_WIN32 || exe==DESK_EXE_WIN16 ? LP_WIN32 : LP_DOS;
    }
    fclose(f); return kind;
}
/* A Win32 command line needs quotes around an argument holding a blank or a
 * character cmd.exe, a batch file or a switch parser treats specially. */
static inline int lp_needs_quotes(const char *text)
{
    return !*text || strpbrk(text," \t&()[]{}^=;!'+,%`")!=NULL;
}
/* The spelling of one file for a program of `kind`, without quotes. Text
 * that is not an absolute path (a URL, a virtual folder, a name) is kept. */
static inline int lp_file_text(int kind,const char *file,char *out,size_t cap)
{
    if (!file || !out || !cap) return -EINVAL;
    if (strchr(file,'"')) return -EINVAL;
    if (kind==LP_NATIVE || (file[0]!='/' && !lp_drive_form(file))) {
        size_t n=strlen(file); if (n>=cap) return -E2BIG;
        memcpy(out,file,n+1); return 0;
    }
    if (kind==LP_WIN32) return lp_windows_path(file,out,cap);
    char native[512]; int e=lp_native_path(file,native,sizeof(native)); if (e) return e;
    if (strstr(native,"%]") || strstr(native,"%[")) return -EINVAL;
    size_t n=strlen(native);
    if (n+5>cap) return -E2BIG;
    memcpy(out,"%[",2); memcpy(out+2,native,n); memcpy(out+2+n,"%]",3); return 0;
}
/* text in double quotes, trailing backslashes doubled (CommandLineToArgvW). */
static inline int lp_quote(const char *text,char *out,size_t cap)
{
    size_t n=strlen(text),slashes=0; while (slashes<n && text[n-1-slashes]=='\\') slashes++;
    if (n+slashes+3>cap) return -E2BIG;
    out[0]='"'; memcpy(out+1,text,n); size_t at=1+n;
    for (size_t i=0;i<slashes;i++) out[at++]='\\';
    out[at++]='"'; out[at]=0; return 0;
}
/* Append one quoted argument for `file` to a launch record's argument text
 * (Open With, drop onto a program): "C:\dir\file", "/dir/file" or the DOS
 * marker. A trailing backslash before the closing quote is doubled (the
 * CommandLineToArgvW rule), so "C:\" does not escape its own quote. */
static inline int lp_append_argument(char *args,size_t cap,int kind,const char *file)
{
    char text[600]; int e=lp_file_text(kind,file,text,sizeof(text)); if (e) return e;
    char token[640]; if (kind!=LP_DOS) { e=lp_quote(text,token,sizeof(token)); if (e) return e; }
    else strcpy(token,text);
    size_t at=strlen(args),n=strlen(token);
    if (at+(at?1:0)+n+1>cap) return -E2BIG;
    if (at) args[at++]=' ';
    memcpy(args+at,token,n+1); return 0;
}
#endif
