/* SPDX-License-Identifier: MIT
 * Private native Help -> Windows viewer handoff. argc==2 PE spawn uses a
 * complete quoted Windows command line (the established com_bridge rule). */
#ifndef CIUKI_HELP_LAUNCH_H
#define CIUKI_HELP_LAUNCH_H
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
static inline int help_viewer_command(const char *path, const char **program, char *command, size_t cap)
{
    if (!path) return 0;
    const char *extension=strrchr(path,'.');
    if (!extension || (strcasecmp(extension,".hlp") && strcasecmp(extension,".chm"))) return 0;
    if (path[0]!='/') return -EINVAL;
    char drive='C'; const char *rest=path;
    if (!strncmp(path,"/mnt/",5) && ((path[5]>='a' && path[5]<='z') || (path[5]>='A' && path[5]<='Z')) && path[6]=='/') {
        drive=path[5]>='a' ? (char)(path[5]-'a'+'A') : path[5]; rest=path+6;
    }
    if (strchr(rest,'"') || strchr(rest,'\\') || strchr(rest,'\r') || strchr(rest,'\n')) return -EINVAL;
    char windows[260]; size_t n=strlen(rest);
    if (n+3>sizeof(windows)) return -ENAMETOOLONG;
    windows[0]=drive; windows[1]=':';
    for (size_t i=0;i<=n;i++) windows[i+2]=rest[i]=='/' ? '\\' : rest[i];
    *program=!strcasecmp(extension,".hlp") ? "/WINDOWS/WINHLP32.EXE" : "/WINDOWS/HH.EXE";
    const char *exe=!strcasecmp(extension,".hlp") ? "WINHLP32.EXE" : "HH.EXE";
    int count=snprintf(command,cap,"\"C:\\WINDOWS\\%s\" \"%s\"",exe,windows);   /* l10n-ignore: Win32 command line */
    return count<0 || (size_t)count>=cap ? -ENAMETOOLONG : 1;
}
#endif
