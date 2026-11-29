/* SPDX-License-Identifier: MIT
 * fx-openwith: how a WinRAR-style program reads its command line. The line is
 * split by the Microsoft C runtime's rules (quotes group, backslashes are
 * literal except before a quote); argument 0 is the image; every later
 * argument that begins with '/' or '-' is a switch. WinRAR answered
 * "<argument>  opzione sconosciuta" for " Games/DUKE2/..." (boot 90): the
 * shell had handed it a POSIX path. A document's Win32 path never begins with
 * a slash, so it is never a switch. */
#ifndef CIUKI_TEST_LAUNCH_SWITCH_H
#define CIUKI_TEST_LAUNCH_SWITCH_H
#include <stdio.h>
#include <string.h>
#define LS_WORDS 32
#define LS_TEXT 2048
struct ls_line { char text[LS_TEXT]; char *argv[LS_WORDS]; int argc; };
static inline int ls_split(const char *line,struct ls_line *out)
{
    char *w=out->text; const char *r=line; out->argc=0;
    if (strlen(line)>=LS_TEXT) return -1;
    while (*r) {
        while (*r==' ' || *r=='\t') r++;
        if (!*r) break;
        if (out->argc==LS_WORDS) return -1;
        out->argv[out->argc++]=w; int quoted=0;
        while (*r && (quoted || (*r!=' ' && *r!='\t'))) {
            unsigned slashes=0; while (*r=='\\') { slashes++; r++; }
            if (*r=='"') {
                for (unsigned i=0;i<slashes/2;i++) *w++='\\';
                if (slashes%2) *w++='"'; else quoted=!quoted;
                r++;
            } else { while (slashes--) *w++='\\'; if (*r) *w++=*r++; }
        }
        if (quoted) return -1;
        *w++=0;
    }
    return out->argc;
}
/* Switches among the arguments (not the image); -1 when the quoting is unbalanced. */
static inline int ls_switches(const char *line)
{
    struct ls_line l; int n=ls_split(line,&l), count=0;
    for (int i=1;i<n;i++) if (l.argv[i][0]=='/' || l.argv[i][0]=='-') count++;
    return n<0 ? -1 : count;
}
#endif
