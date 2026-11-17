/* Explicit DOS startup; executable and argument tail stay independent of CD.
 * The caller verifies the guest CDS before submitting the final Enter.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DOSBOX_STARTUP_H
#define CIUKI_DOSBOX_STARTUP_H
#include "program.h"
#include "pipe.h"
/* pipe (fx-bc-dospipe): the command line ends with DOSBOX_PIPE_REDIRECT.
 * shell (fx-dosfromwin): the executable is the session's COMMAND.COM and the
 * arguments are a Win32 caller's command line for it ("/C INSTALL.BAT >
 * LOG.TXT"): redirection, pipes and separators stay the shell's to read, as
 * COMMAND.COM reads them on Windows 98; only CR and LF are refused. */
struct dosbox_startup { const char *executable,*arguments,*directory; int pipe, shell; };
static inline int dosbox_startup_keys(const struct dosbox_startup *s,struct dosbox_key *keys,unsigned capacity)
{
    if(!s->executable || !s->arguments || !s->directory || strlen(s->arguments)>125 ||
       strlen(s->directory)>66 || strlen(s->executable)>259 ||
       strpbrk(s->executable," \t\r\n;&|><\"%") || strpbrk(s->directory," \t\r\n;&|><\"%") ||
       strpbrk(s->arguments,s->shell ? "\r\n" : "\r\n;&|><%"))return -1;
    if(strlen(s->directory)<3 || s->directory[1]!=':' || s->directory[2]!='\\' ||
       strlen(s->executable)<3 || s->executable[1]!=':' || s->executable[2]!='\\')return -1;
    if(strlen(s->executable)+!!*s->arguments+strlen(s->arguments)+(s->pipe ? strlen(DOSBOX_PIPE_REDIRECT) : 0)>
       (s->pipe ? DOSBOX_PIPE_LINE_MAX : 254u))return -1;
    char line[392],drive[3]={s->directory[0],':',0};
    unsigned at=0;int n=dosbox_profile_line(drive,keys,at,capacity);if(n<0)return -1;at=(unsigned)n;
    snprintf(line,sizeof(line),"CD %s",s->directory);   /* l10n-ignore */
    n=dosbox_profile_line(line,keys,at,capacity);if(n<0)return -1;at=(unsigned)n;
    snprintf(line,sizeof(line),"%s%s%s%s",s->executable,*s->arguments?" ":"",s->arguments,s->pipe ? DOSBOX_PIPE_REDIRECT : "");
    /* An executable path is not part of DOS's 126-byte argument tail. */
    for(const char *p=line;;p++) {
        int shift=0;unsigned code=*p ? dosbox_key_for(*p,&shift) : CIUKI_KEY_ENTER;
        if(!code || at+4>capacity)return -1;
        uint16_t group=(uint16_t)at,main=(uint16_t)(at+!!shift);
        if(shift)keys[at++]=(struct dosbox_key){CIUKI_KEY_LEFTSHIFT,1,0,group,main};
        keys[at++]=(struct dosbox_key){(uint16_t)code,1,0,group,main};
        keys[at++]=(struct dosbox_key){(uint16_t)code,0,(uint8_t)!*p,group,main};
        if(shift)keys[at++]=(struct dosbox_key){CIUKI_KEY_LEFTSHIFT,0,0,group,main};
        if(!*p)break;
    }
    return (int)at;
}
/* A DOS shortcut is its PIF: explicit launch fields override saved command
 * and Start in defaults. Execution/memory/input policy and batch stay intact. */
static inline int dosbox_startup_profile_keys(const struct dosbox_startup *s,const struct dosbox_profile *p,
                                             struct dosbox_key *keys,unsigned capacity,unsigned *prefix)
{
    if(p->dosmode.enabled)return -2;
    *prefix=0;
    if(p->batch[0]) {
        int n=dosbox_profile_line(p->batch,keys,0,capacity);
        if(n<0)return -1;
        *prefix=(unsigned)n;
    }
    int n=dosbox_startup_keys(s,keys+*prefix,capacity-*prefix);
    if(n<=0)return -1;
    dosbox_keys_rebase(keys+*prefix,(unsigned)n,*prefix);
    return (int)*prefix+n;
}
#endif
