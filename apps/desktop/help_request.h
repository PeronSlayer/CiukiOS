/* SPDX-License-Identifier: MIT
 * G15B arguments carried by existing DESK_LAUNCH. No new wire opcode.
 * hlp:<command>:<context>:<path-byte-count>:<path><keyword-or-macro>
 * chm: uses the HTML Help command numbers. All fields fit DESK_ARG_MAX. */
#ifndef CIUKI_HELP_REQUEST_H
#define CIUKI_HELP_REQUEST_H
#include <stdint.h>
#include <stddef.h>
/* WinHelp commands (Microsoft winuser.h, as Wine include/winuser.rh lists them). The viewer receives the
 * navigation commands; user32 resolves HELP_SETCONTENTS, HELP_HELPONHELP, HELP_CONTEXTMENU, HELP_WM_HELP,
 * HELP_SETPOPUP_POS and the HELP_TCARD bit itself. HELP_MULTIKEY travels as the table letter followed by
 * the keyword in the query. */
enum {
    DESK_WH_CONTEXT=1, DESK_WH_QUIT=2, DESK_WH_CONTENTS=3, DESK_WH_HELPONHELP=4, DESK_WH_SETCONTENTS=5,
    DESK_WH_CONTEXTPOPUP=8, DESK_WH_FORCEFILE=9, DESK_WH_CONTEXTMENU=0xa, DESK_WH_FINDER=0xb, DESK_WH_WM_HELP=0xc,
    DESK_WH_SETPOPUP_POS=0xd, DESK_WH_TCARD_DATA=0x10, DESK_WH_TCARD_OTHER_CALLER=0x11, DESK_WH_KEY=0x101,
    DESK_WH_COMMAND=0x102, DESK_WH_PARTIALKEY=0x105, DESK_WH_MULTIKEY=0x201, DESK_WH_SETWINPOS=0x203, DESK_WH_TCARD=0x8000
};
/* HTML Help commands (Microsoft htmlhelp.h, as Wine include/htmlhelp.h lists them). */
enum {
    DESK_HH_DISPLAY_TOPIC=0, DESK_HH_DISPLAY_TOC=1, DESK_HH_DISPLAY_INDEX=2, DESK_HH_DISPLAY_SEARCH=3,
    DESK_HH_SET_WIN_TYPE=4, DESK_HH_GET_WIN_TYPE=5, DESK_HH_GET_WIN_HANDLE=6, DESK_HH_SYNC=9, DESK_HH_KEYWORD_LOOKUP=0xd,
    DESK_HH_DISPLAY_TEXT_POPUP=0xe, DESK_HH_HELP_CONTEXT=0xf, DESK_HH_TP_HELP_CONTEXTMENU=0x10, DESK_HH_TP_HELP_WM_HELP=0x11,
    DESK_HH_CLOSE_ALL=0x12, DESK_HH_ALINK_LOOKUP=0x13, DESK_HH_GET_LAST_ERROR=0x14, DESK_HH_INITIALIZE=0x1c,
    DESK_HH_UNINITIALIZE=0x1d, DESK_HH_SAFE_DISPLAY_TOPIC=0x20, DESK_HH_SET_GLOBAL_PROPERTY=0xfc, DESK_HH_PRETRANSLATEMESSAGE=0xfd
};
struct desk_help_request {
    unsigned format, command;
    uint32_t context;
    char path[161], query[161];
};
static inline int desk_help_number(const char **at,uint32_t *out)
{
    const char *p=*at; uint32_t n=0; unsigned digits=0;
    while (*p>='0' && *p<='9') {
        unsigned digit=(unsigned)(*p++-'0'); if (n>(UINT32_MAX-digit)/10) return 0;
        n=n*10+digit; digits++;
    }
    if (!digits || *p++!=':') return 0;
    *at=p; *out=n; return 1;
}
static inline int desk_help_decode(const char *arg,struct desk_help_request *r)
{
    if (!arg || !r) return 0;
    size_t len=0; while (arg[len]) { if (len==160 || (unsigned char)arg[len]<32 || arg[len]==127) return 0; len++; }
    if (len<4 || arg[3]!=':') return 0;
    if (arg[0]=='h' && arg[1]=='l' && arg[2]=='p') r->format=1;
    else if (arg[0]=='c' && arg[1]=='h' && arg[2]=='m') r->format=2;
    else return 0;
    const char *p=arg+4; uint32_t command,n;
    if (!desk_help_number(&p,&command) || !desk_help_number(&p,&r->context) || !desk_help_number(&p,&n) || n>160) return 0;
    size_t remaining=len-(size_t)(p-arg); if (n>remaining) return 0;
    r->command=command;
    for (uint32_t i=0;i<n;i++) r->path[i]=p[i];
    r->path[n]=0; p+=n;
    remaining-=n; for (size_t i=0;i<=remaining;i++) r->query[i]=p[i];
    return n || (r->format==1 && command==2) || (r->format==2 && command==18);
}
static inline int desk_help_decimal(char *out,size_t *at,uint32_t n)
{
    char digits[10]; unsigned count=0;
    do { digits[count++]=(char)('0'+n%10); n/=10; } while (n);
    if (*at+count+1>160) return 0;
    while (count) out[(*at)++]=digits[--count];
    out[(*at)++]=':'; return 1;
}
static inline int desk_help_encode(char out[161],unsigned format,unsigned command,uint32_t context,const char *path,const char *query)
{
    if (format!=1 && format!=2) return 0;
    size_t n=0,q=0; if (!path) path=""; if (!query) query="";
    while (path[n]) { if (n==160) return 0; n++; } while (query[q]) { if (q==160) return 0; q++; }
    const char *prefix=format==1 ? "hlp:" : "chm:";
    for (size_t i=0;i<4;i++) out[i]=prefix[i];
    size_t at=4;
    if (!desk_help_decimal(out,&at,command) || !desk_help_decimal(out,&at,context) || !desk_help_decimal(out,&at,(uint32_t)n) || n+q>160-at) return 0;
    for (size_t i=0;i<n;i++) out[at++]=path[i];
    for (size_t i=0;i<q;i++) out[at++]=query[i];
    out[at]=0; struct desk_help_request parsed; return desk_help_decode(out,&parsed);
}
#endif
