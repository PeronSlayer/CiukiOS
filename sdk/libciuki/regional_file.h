/* fx-settings-save: the regional formats a process uses, read the Windows
 * way. Regional settings are per user (HKCU\Control Panel\International,
 * Windows 98 Resource Kit Table 31.11 "Control Panel"; HKEY_USERS\.DEFAULT
 * holds the defaults a new user starts from), and "whenever similar data
 * exists in HKEY_LOCAL_MACHINE and HKEY_CURRENT_USER, the data in
 * HKEY_CURRENT_USER takes precedence" (Resource Kit, HKEY_USERS). Here the
 * machine desktop.cfg gives the defaults and the session's own desktop.cfg,
 * which the Control Panel's Regional Settings writes, overrides them key by
 * key. Bounded streaming reads; a failed or oversized file is ignored as a
 * whole. Private header of libciuki (no SDK ABI). SPDX-License-Identifier: MIT */
#ifndef CIUKI_REGIONAL_FILE_H
#define CIUKI_REGIONAL_FILE_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "regional_model.h"
#include "../private/machine_folders.h" /* fx-folderids */

/* 0 when the file was read (absent counts as read, nothing changed), -1
 * when it failed or exceeded REG_FILE_MAX; r may then be partly updated. */
static inline int reg_file_overlay(struct regional *r,const char *path)
{
    FILE *f=path ? fopen(path,"rb") : NULL;
    if(!f) return 0;
    char line[160]; unsigned used=0,total=0; int c,long_line=0,failed=0;
    while((c=fgetc(f))!=EOF) {
        if(++total>REG_FILE_MAX) { failed=1; break; }
        if(c=='\n') {
            if(!long_line) { line[used]=0; reg_line(r,line); }
            used=0; long_line=0;
        } else if(used+1<sizeof(line)) line[used++]=(char)c; else long_line=1;
    }
    if(ferror(f)) failed=1;
    if(!failed && used && !long_line) { line[used]=0; reg_line(r,line); }
    fclose(f);
    return failed ? -1 : 0;
}
/* The session's own desktop.cfg: CIUKI_PROFILE_SETTINGS (the session
 * desktop), else CIUKI_SETTINGS (programs the desktop starts), never the
 * machine file itself. NULL without a session profile. */
static inline const char *reg_session_file(void)
{
    static const char *const names[]={"CIUKI_PROFILE_SETTINGS","CIUKI_SETTINGS"};
    for(unsigned i=0;i<2;i++) {
        const char *s=getenv(names[i]);
        if(s && s[0]=='/' && strlen(s)<200 && strncasecmp(s,"/system/",8)) return s;
    }
    return NULL;
}
/* Machine defaults, then the user's values over them. */
static inline void reg_session_region(struct regional *r,const char *machine,const char *own)
{
    /* fx-folderids: the machine file in this session's SETTINGS folder. */
    char spelled[96]; machine=ciuki_settings_path(machine,spelled,sizeof(spelled));
    reg_defaults(r,0);
    if(reg_file_overlay(r,machine)) reg_defaults(r,0);
    if(own) {
        struct regional saved=*r;
        if(reg_file_overlay(r,own)) *r=saved;
    }
    reg_sanitize(r);
}
#endif
