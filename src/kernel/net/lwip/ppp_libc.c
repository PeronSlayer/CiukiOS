/* Freestanding string helpers for the pinned upstream PPP sources, shared
 * by both serial PPP owners (ppp_port.c and dialup.c); arch/cc.h maps
 * strtol/strstr/strrchr to them. SPDX-License-Identifier: GPL-2.0-only */
#include "lwip/arch.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
/* Freestanding helpers used only by the pinned PPP source's bounded
 * MS-CHAP failure message and user-name parsing. */
long ciuki_lwip_strtol(const char *text,char **end,int base)
{
    const char *p=text;long result=0;bool negative=false;
    while (*p==' ' || *p=='\t' || *p=='\r' || *p=='\n') p++;
    if (*p=='-' || *p=='+') negative=*p++=='-';
    const char *digits=p;
    if (base!=10) { if (end) *end=(char *)text;return 0; }
    while (*p>='0' && *p<='9') { unsigned n=(unsigned)(*p++-'0');if (result>(2147483647L-(long)n)/10) result=2147483647L;else result=result*10+n; }
    if (end) *end=(char *)(p==digits?text:p);return negative?-result:result;
}
char *ciuki_lwip_strstr(const char *text,const char *needle)
{
    size_t bytes=strlen(needle);if (!bytes) return (char *)text;
    for (;*text;text++) if (!strncmp(text,needle,bytes)) return (char *)text;
    return NULL;
}
char *ciuki_lwip_strrchr(const char *text,int value)
{ const char *last=NULL;do { if ((uint8_t)*text==(uint8_t)value) last=text; }while (*text++);return (char *)last; }
