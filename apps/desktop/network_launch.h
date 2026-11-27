/* SPDX-License-Identifier: MIT: private Files provider-launch allowlist.
 * The desktop grants channels; the kernel still checks every file access. */
#ifndef CIUKI_FILES_NETWORK_LAUNCH_H
#define CIUKI_FILES_NETWORK_LAUNCH_H
#include <string.h>
#define DESK_DIALUP_FOLDER "/.ciukios/dialup-connections"
static inline int desk_network_local_path(const char *path)
{
    size_t n=strlen(path);
    if (path[0]!='/' || !path[1] || strchr(path,'\\') || strstr(path,"//") || strstr(path,"/../") || strstr(path,"/./") ||
        (n>=3 && !strcmp(path+n-3,"/..")) || (n>=2 && !strcmp(path+n-2,"/."))) return 0;
    for (const unsigned char *p=(const void *)path;*p;p++) if (*p<32 || *p==127) return 0;
    return 1;
}
static inline int desk_files_network_launch(const char *program,const char *argument)
{
    if (!program || !argument) return 0;
    if (!strcmp(program,"files")) {
        if (!strcmp(argument,"dialup:")) return 1;
        size_t n=strlen(argument);
        if (n<3 || n>17 || argument[0]!='\\' || argument[1]!='\\') return 0;
        for (const unsigned char *p=(const void *)argument+2;*p;p++)
            if (!((*p>='a' && *p<='z') || (*p>='A' && *p<='Z') || (*p>='0' && *p<='9') || *p=='-' || *p=='_')) return 0;
        return 1;
    }
    if (!strcmp(program,"netshare")) return !strncmp(argument,"folder:",7) &&
        (argument[7]=='/' && !argument[8] ? 1 : desk_network_local_path(argument+7));
    /* fx-bc-nw5: Connections > Dial-Up Server opens the server window. */
    if (!strcmp(program,"dcc")) return !strcmp(argument,"--dial-up-server");
    if (!strcmp(program,"serial")) {
        size_t n=strlen(argument);
        return n>8 && !strcmp(argument+n-8,".cserial") && desk_network_local_path(argument);
    }
    return 0;
}
#endif
