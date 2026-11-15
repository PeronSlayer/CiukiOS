/* SPDX-License-Identifier: GPL-2.0-only
 * CHM relative URLs have a document root after "::". Resolve that part with
 * NetSurf's normal URL algorithm so /root.css and ../../ links stay in the
 * archive; the archive name itself is never a dot-segment candidate. */
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "utils/nsurl.h"
int ciuki_help_join(const struct nsurl *base,const char *relative,struct nsurl **out)
{
    const char *address=nsurl_access(base),*separator,*p;
    char *fake=NULL,*joined=NULL;
    struct nsurl *inner=NULL,*resolved=NULL;
    nserror error;
    size_t prefix,n;
    if (strncasecmp(address,"its:",4) && strncasecmp(address,"ms-its:",7) && strncasecmp(address,"mk:@MSITStore:",13)) return -1;
    separator=strstr(address,"::");if(!separator)return -1;
    for(p=relative;*p && *p!='/' && *p!='?' && *p!='#';p++)if(*p==':')return -1;
    prefix=(size_t)(separator-address)+2;
    n=strlen(separator+2);
    fake=malloc(n+9);if(!fake)return NSERROR_NOMEM;
    strcpy(fake,"file://");
    if(separator[2]!='/')strcat(fake,"/");
    strcat(fake,separator+2);
    error=nsurl_create(fake,&inner);free(fake);
    if(error!=NSERROR_OK)return error;
    error=nsurl_join(inner,relative,&resolved);nsurl_unref(inner);
    if(error!=NSERROR_OK)return error;
    address=nsurl_access(resolved);
    if(strncmp(address,"file://",7)) { *out=resolved;return NSERROR_OK; }
    n=strlen(address+7);
    joined=malloc(prefix+n+1);
    if(!joined){nsurl_unref(resolved);return NSERROR_NOMEM;}
    memcpy(joined,nsurl_access(base),prefix);memcpy(joined+prefix,address+7,n+1);
    error=nsurl_create(joined,out);free(joined);nsurl_unref(resolved);return error;
}
