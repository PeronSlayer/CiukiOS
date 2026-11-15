/* Credential-bound caller of the shell's managed format adapters.
 * The sealed marker supplies the exact historical path pairs. No profile
 * basename, environment value or translated label establishes identity.
 * SPDX-License-Identifier: MIT */
#ifndef ACCT_PROFILE_FIXUP_H
#define ACCT_PROFILE_FIXUP_H
#include "../desktop/link_fixup.h"
#include "../../src/shared/native_locations.h"
static inline int acct_profile_fixup_at(const char *directory,const char *root,const char *marker,size_t bytes,
                                        struct nl_fix_report *report)
{
    if(!directory || !nl_location_native_path(root) || !marker || bytes<26 || bytes>65536 ||
       memcmp(marker,"CIUKI-NATIVE-LAYOUT 1\n",22) || memchr(marker,0,bytes) ||
       memcmp(marker+bytes-4,"end\n",4)) return -EINVAL;
    char *text=malloc(bytes+1);struct nl_fix_map *map=calloc(320,sizeof(*map));
    if(!text || !map) { free(text);free(map);return -ENOMEM; }
    memcpy(text,marker,bytes);text[bytes]=0;unsigned count=0;int error=0;
    for(char *line=text+22;strcmp(line,"end\n");) {
        char *end=strchr(line,'\n');
        if(!end || strncmp(line,"view\t",5) || count==320) { error=-EINVAL;break; }
        *end=0;char *target=strchr(line+5,'\t');
        if(!target) { error=-EINVAL;break; }*target++=0;
        const char *source=line+5;
        if(source[0]!='/' || target[0]!='/' || strlen(source)>=160 || strlen(target)>=160 || strchr(target,'\t')) {
            error=-EINVAL;break;
        }
        map[count++]=(struct nl_fix_map){source,target};line=end+1;
    }
    struct nl_fix_report local={0};
    if(!error) error=nl_fix_tree(map,count,directory,0,&local,NULL,NULL);
    char recent[1024];int n=snprintf(recent,sizeof(recent),"%s/Recent/recent.lst",directory);
    if(!error && (n<0 || (size_t)n>=sizeof(recent))) error=-ENAMETOOLONG;
    if(!error) nl_fix_count(&local,NULL,NULL,recent,nl_fix_recent_file(map,count,recent,256));
    if(!error && local.failed) error=-EIO;
    if(report) *report=local;
    free(text);free(map);return error;
}
#endif
