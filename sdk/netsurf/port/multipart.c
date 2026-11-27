/* RFC 7578 form data inside the existing 64 KiB POST budget.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "utils/errors.h"
#include "content/fetch.h"
#include "http.h"
#include "multipart.h"
int getentropy(void *,size_t);
static int append(char *out,size_t *used,const void *data,size_t n)
{
    if(n>CIUKI_HTTP_POST-*used) { errno=EFBIG;return -1; }
    memcpy(out+*used,data,n);*used+=n;return 0;
}
static int string(char *out,size_t *used,const char *s) { return append(out,used,s,strlen(s)); }
static int quoted(char *out,size_t *used,const char *s)
{
    for(;*s;s++) {
        unsigned c=(unsigned char)*s;
        const char *escape=c=='"'?"%22":c=='\r'?"%0D":c=='\n'?"%0A":c=='\\'?"%5C":NULL;
        if(escape?string(out,used,escape):append(out,used,s,1))return -1;
    }
    return 0;
}
int ciuki_multipart(const struct fetch_multipart_data *fields,char **body,size_t *bytes,char type[101])
{
    *body=NULL;*bytes=0;unsigned char random[16];
    if(getentropy(random,sizeof(random)))return -1;
    char boundary[40]="Ciuki-";static const char hex[]="0123456789abcdef";
    for(unsigned i=0;i<16;i++) { boundary[6+i*2]=hex[random[i]>>4];boundary[7+i*2]=hex[random[i]&15]; }boundary[38]=0;
    snprintf(type,101,"multipart/form-data; boundary=%s",boundary); /* l10n-ignore */
    char *out=malloc(CIUKI_HTTP_POST+1);if(!out)return -1;
    size_t used=0;unsigned count=0;
    for(const struct fetch_multipart_data *m=fields;m;m=m->next) {
        if(++count>128 || !m->name || !m->value) { errno=EINVAL;goto fail; }
        if(string(out,&used,"--") || string(out,&used,boundary) ||
           string(out,&used,"\r\nContent-Disposition: form-data; name=\"") || quoted(out,&used,m->name) || string(out,&used,"\""))goto fail; /* l10n-ignore */
        if(m->file) {
            const char *name=strrchr(m->value,'/');name=name?name+1:m->value;
            if(string(out,&used,"; filename=\"") || quoted(out,&used,name) || /* l10n-ignore */
               string(out,&used,"\"\r\nContent-Type: application/octet-stream"))goto fail; /* l10n-ignore */
        }
        if(string(out,&used,"\r\n\r\n"))goto fail;
        size_t start=used;
        if(m->file && m->rawfile && *m->rawfile) {
            FILE *file=fopen(m->rawfile,"rb");if(!file)goto fail;
            struct stat st;
            if(fstat(fileno(file),&st) || !S_ISREG(st.st_mode) || st.st_size<0 || (uint64_t)st.st_size>CIUKI_HTTP_POST-used) {
                fclose(file);errno=EFBIG;goto fail;
            }
            size_t n=(size_t)st.st_size;
            int error=fread(out+used,1,n,file)!=n || fgetc(file)!=EOF || ferror(file);
            if(fclose(file))error=1;
            if(error) { errno=EIO;goto fail; }used+=n;
        } else if(!m->file && string(out,&used,m->value))goto fail;
        /* Fail closed if a generated delimiter occurs in an uploaded part. */
        for(size_t i=start;i+strlen(boundary)<=used;i++)if(!memcmp(out+i,boundary,strlen(boundary))) { errno=EINVAL;goto fail; }
        if(string(out,&used,"\r\n"))goto fail;
    }
    if(string(out,&used,"--") || string(out,&used,boundary) || string(out,&used,"--\r\n"))goto fail;
    out[used]=0;*body=out;*bytes=used;return 0;
fail:free(out);return -1;
}
