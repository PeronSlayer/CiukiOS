/* Persisted identities for shell entries that predate filesystem links.
 * Paths depend on the original launch tuple, never a translated label or
 * edited target. SPDX-License-Identifier: MIT */
#ifndef CIUKI_BUILTIN_LINK_H
#define CIUKI_BUILTIN_LINK_H
#include "shell_link.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
static inline int desk_builtin_path(char out[260],const char *root,const char *program,const char *argument)
{
    if (!program || !*program || strlen(program)>48) return -EINVAL;
    for (const char *p=program;*p;p++) if (!((*p>='a' && *p<='z') || (*p>='0' && *p<='9') || *p=='-' || *p=='_')) return -EINVAL;
    uint64_t hash=UINT64_C(14695981039346656037);
    for (const unsigned char *p=(const unsigned char *)(argument ? argument : "");*p;p++) { hash^=*p; hash*=UINT64_C(1099511628211); }
    int n=snprintf(out,260,"%s/Settings/Shell Links/%s-%08x%08x.lnk",root && *root ? root : "/system",program,(unsigned)(hash>>32),(unsigned)hash);
    return n<0 || n>=260 ? -ENAMETOOLONG : 0;
}
static inline int desk_builtin_default(struct desk_launch_record *r,const char *program,const char *argument,const char *label)
{
    memset(r,0,sizeof(*r)); r->show=1;
    int windows=!strcmp(program,"win32");
    int n=windows ? snprintf(r->target,sizeof(r->target),"%s",argument ? argument : "") : snprintf(r->target,sizeof(r->target),"/Programs/%s",program);
    if (n<0 || (size_t)n>=sizeof(r->target)) return -ENAMETOOLONG;
    snprintf(r->label,sizeof(r->label),"%s",label && *label ? label : program);
    /* launch_named's argument is one argv item, including spaces. */
    if (!windows && argument && *argument) {
        if (strchr(argument,'"')) return -EINVAL;
        n=snprintf(r->arguments,sizeof(r->arguments),"\"%s\"",argument);
        if (n<0 || (size_t)n>=sizeof(r->arguments)) return -ENAMETOOLONG;
    }
    return desk_launch_valid(r) ? 0 : -EINVAL;
}
#endif
