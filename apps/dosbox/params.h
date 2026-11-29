/* SPDX-License-Identifier: MIT
 * fx-openwith round 2: the "?" parameters prompt of an MS-DOS program.
 *
 * Windows 95/98: a "?" at the end of a shortcut's or PIF's command line (the
 * Program tab's Cmd line) makes the system ask for the parameters when the
 * program starts. Microsoft KB Q137825 ("How to Be Prompted for Optional
 * Parameters for MS-DOS Program": "add a space and a question mark to the end
 * of the command in the Cmd Line box", example "c:\windows\command.com ?"),
 * and KB Q84668: the parameters stored in a PIF are used only when no other
 * parameters are given. The prompt's own wording is not documented in the
 * Windows 98 Resource Kit or the KB; the panel (window.h db_ask_*) is the
 * dialog of WINOA386.MOD (the Windows 98 PIF launcher, resource 1): the label
 * "Parameters:", an edit line and OK. What the user types follows the command's
 * own words; the close box or Escape does not start the program.
 *
 * Pure string work, no I/O. */
#ifndef CIUKI_DOSBOX_PARAMS_H
#define CIUKI_DOSBOX_PARAMS_H
#include <stddef.h>
#include <string.h>

#define DOSBOX_PARAMS_TAIL 125u    /* the PSP command tail (startup.h) */
#define DOSBOX_PARAMS_LINE 254u    /* program and tail on one DOS line */
/* 1 when the last word of `line` is "?" (alone, or after a blank or tab):
 * `base` is the line without it and the blanks before it. -1: base too small. */
static inline int dosbox_params_question(const char *line,char *base,size_t cap)
{
    size_t n=strlen(line);
    while (n && (line[n-1]==' ' || line[n-1]=='\t')) n--;
    if (!n || line[n-1]!='?' || (n>1 && line[n-2]!=' ' && line[n-2]!='\t')) return 0;
    n--;
    while (n && (line[n-1]==' ' || line[n-1]=='\t')) n--;
    if (n>=cap) return -1;
    memcpy(base,line,n); base[n]=0; return 1;
}
/* A character the prompt accepts: printable ASCII, and none of the shell
 * operators a DOS command tail built by the desktop refuses (startup.h)
 * unless the command is COMMAND.COM's own (`shell`). */
static inline int dosbox_params_char(unsigned char c,int shell)
{ return c>=32 && c<=126 && (shell || !strchr(";&|><%",c)); }
/* How many characters the user may type after `base` so that the tail stays
 * within 125 characters and the whole line within 254 with `executable`. */
static inline unsigned dosbox_params_room(const char *executable,const char *base)
{
    size_t tail=strlen(base),exe=executable ? strlen(executable)+1 : 0;
    size_t limit=DOSBOX_PARAMS_TAIL;
    if (exe+limit>DOSBOX_PARAMS_LINE) limit=DOSBOX_PARAMS_LINE-exe;
    size_t used=tail+(tail ? 1 : 0);
    return used>=limit ? 0 : (unsigned)(limit-used);
}
/* base, a blank, and the typed text without its leading and trailing blanks. */
static inline int dosbox_params_compose(const char *base,const char *typed,char *out,size_t cap)
{
    while (*typed==' ' || *typed=='\t') typed++;
    size_t t=strlen(typed); while (t && (typed[t-1]==' ' || typed[t-1]=='\t')) t--;
    size_t b=strlen(base),at=0;
    if (b+(b && t ? 1 : 0)+t+1>cap) return -1;
    memcpy(out,base,b); at=b;
    if (b && t) out[at++]=' ';
    memcpy(out+at,typed,t); out[at+t]=0; return 0;
}
#endif
