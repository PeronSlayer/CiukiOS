/* Bounded, private, single-use navigation records. SPDX-License-Identifier: GPL-2.0-only */
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "utils/errors.h"
#include "utils/nsurl.h"
#include "content/fetch.h"
#include "navigation.h"
#define RECORD_LIMIT (128u*1024u)
void ciuki_navigation_free(struct ciuki_navigation *n)
{
    if(n->url)nsurl_unref(n->url);
    if(n->referrer)nsurl_unref(n->referrer);
    free(n->post);fetch_multipart_data_destroy(n->multipart);
    *n=(struct ciuki_navigation){0};
}
bool ciuki_navigation_copy(struct ciuki_navigation *n,struct nsurl *url,struct nsurl *ref,
                           const char *post,const struct fetch_multipart_data *multi)
{
    *n=(struct ciuki_navigation){0};
    if(!url || strlen(nsurl_access(url))>4096 || (ref && strlen(nsurl_access(ref))>4096) ||
       (post && strlen(post)>65536) || (post && multi))return false;
    size_t charge=128+strlen(nsurl_access(url))+(ref?strlen(nsurl_access(ref)):0)+(post?strlen(post):0);
    unsigned count=0;
    for(const struct fetch_multipart_data *m=multi;m;m=m->next) {
        if(++count>128 || !m->name || !m->value)return false;
        const char *parts[]={m->name,m->value,m->rawfile};
        for(unsigned i=0;i<3;i++)if(parts[i]) {
            size_t bytes=strnlen(parts[i],RECORD_LIMIT+1)+1;
            if(bytes>RECORD_LIMIT-charge)return false;
            charge+=bytes;
        }
        if(sizeof(*m)+32>RECORD_LIMIT-charge)return false;
        charge+=sizeof(*m)+32;
    }
    n->url=nsurl_ref(url);n->referrer=ref?nsurl_ref(ref):NULL;
    if(post && !(n->post=strdup(post)))goto fail;
    if(multi && !(n->multipart=fetch_multipart_data_clone(multi)))goto fail;
    return true;
fail:ciuki_navigation_free(n);return false;
}
static int token_path(char *path,size_t cap,const char *profile,const char *token)
{
    if(strlen(token)!=6)return -1;
    for(unsigned i=0;i<6;i++)if(!isalnum((unsigned char)token[i]))return -1;
    int n=snprintf(path,cap,"%s/Window-%s",profile,token);
    return n<0 || (size_t)n>=cap?-1:0;
}
void ciuki_navigation_remove(const char *profile,const char *token)
{ char path[600];if(!token_path(path,sizeof(path),profile,token))unlink(path); }
static int put(FILE *f,const char *s,size_t *used)
{
    unsigned n=s?(unsigned)strlen(s)+1:0;
    if(n>RECORD_LIMIT-*used || *used+4+n>RECORD_LIMIT)return -1;
    unsigned char b[4]={(unsigned char)n,(unsigned char)(n>>8),(unsigned char)(n>>16),(unsigned char)(n>>24)};
    *used+=4+n;
    return fwrite(b,1,4,f)!=4 || (n && fwrite(s,1,n,f)!=n)?-1:0;
}
int ciuki_navigation_write(const char *profile,const struct ciuki_navigation *n,char token[32])
{
    char path[600];int len=snprintf(path,sizeof(path),"%s/Window-XXXXXX",profile);
    if(!n->url || len<0 || (size_t)len>=sizeof(path))return -1;
    int fd=mkstemp(path);if(fd<0)return -1;
    FILE *f=fdopen(fd,"wb");if(!f) { close(fd);unlink(path);return -1; }
    size_t used=0;
    /* fx-bc-nw5: version 2 adds the window name, handle and script flag. */
    int error=put(f,"CiukiWindow2",&used) || put(f,nsurl_access(n->url),&used) ||
        put(f,n->referrer?nsurl_access(n->referrer):NULL,&used) || put(f,n->post,&used) ||
        put(f,n->name,&used) || put(f,n->handle,&used) || put(f,n->script?"1":"0",&used);
    unsigned count=0;
    for(const struct fetch_multipart_data *m=n->multipart;m && !error;m=m->next) {
        if(++count>128) { error=1;break; }
        error=put(f,m->file?"file":"value",&used) || put(f,m->name,&used) ||
            put(f,m->value,&used) || put(f,m->rawfile,&used);
    }
    if(!error)error=put(f,NULL,&used) || fflush(f) || fsync(fd);
    if(fclose(f))error=1;
    if(error) { unlink(path);errno=EFBIG;return -1; }
    strcpy(token,strrchr(path,'-')+1);return 0;
}
static int get(FILE *f,char **out,size_t *used)
{
    unsigned char b[4];*out=NULL;
    if(fread(b,1,4,f)!=4)return -1;
    size_t n=(size_t)b[0]|(size_t)b[1]<<8|(size_t)b[2]<<16|(size_t)b[3]<<24;
    if(*used>RECORD_LIMIT-4 || n>RECORD_LIMIT-*used-4)return -1;
    *used+=4+n;if(!n)return 0;
    char *s=malloc(n);if(!s)return -1;
    if(fread(s,1,n,f)!=n || s[n-1] || strlen(s)!=n-1) { free(s);return -1; }
    *out=s;return 0;
}
int ciuki_navigation_read(const char *profile,const char *token,struct ciuki_navigation *n)
{
    *n=(struct ciuki_navigation){0};char path[600];
    if(token_path(path,sizeof(path),profile,token))return -1;
    int fd=open(path,O_RDONLY);if(fd<0)return -1;
    struct stat st;
    if(fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_size<0 || st.st_size>RECORD_LIMIT) { close(fd);return -1; }
#if !defined(__CIUKIOS__) || defined(CIUKI_HOST)
    if(st.st_uid!=getuid() || (st.st_mode&077)) { close(fd);return -1; }
#else
    /* px_stat_fill synthesizes 0666/uid 0 for FAT files. The kernel's
     * authenticated profile-prefix/owner policy authorizes open/unlink;
     * POSIX permission bits cannot serve as an ownership oracle here. */
#endif
    /* Consume before dispatch; even an invalid record can never replay POST. */
    if(unlink(path)) { close(fd);return -1; }
    FILE *f=fdopen(fd,"rb");if(!f) { close(fd);return -1; }
    size_t used=0;char *magic=NULL,*url=NULL,*ref=NULL,*kind=NULL,*name=NULL,*handle=NULL,*script=NULL;
    int error=get(f,&magic,&used) || !magic || (strcmp(magic,"CiukiWindow1") && strcmp(magic,"CiukiWindow2")) ||
        get(f,&url,&used) || !url || strlen(url)>4096 || nsurl_create(url,&n->url)!=NSERROR_OK ||
        get(f,&ref,&used) || (ref && nsurl_create(ref,&n->referrer)!=NSERROR_OK) || get(f,&n->post,&used);
    if(!error && !strcmp(magic,"CiukiWindow2")) {
        error=get(f,&name,&used) || get(f,&handle,&used) || get(f,&script,&used) || !script ||
            (name && strlen(name)>=sizeof(n->name)) || (handle && *handle && strlen(handle)!=16) || (strcmp(script,"0") && strcmp(script,"1"));
        if(!error) { if(name)strcpy(n->name,name);if(handle)strcpy(n->handle,handle);n->script=script[0]=='1'; }
        for(const char *h=n->handle;!error && *h;h++)if(!((*h>='0'&&*h<='9')||(*h>='a'&&*h<='f')))error=1;
        for(const unsigned char *c=(const void *)n->name;!error && *c;c++)if(*c<32 || *c==127)error=1;
    }
    free(name);free(handle);free(script);
    struct fetch_multipart_data **tail=&n->multipart;unsigned count=0;
    while(!error) {
        if(get(f,&kind,&used)) { error=1;break; }
        if(!kind)break;
        if(++count>128 || (strcmp(kind,"value") && strcmp(kind,"file"))) { error=1;break; }
        struct fetch_multipart_data *m=calloc(1,sizeof(*m));
        if(!m) { error=1;break; }
        *tail=m;tail=&m->next;m->file=!strcmp(kind,"file");free(kind);kind=NULL;
        error=get(f,&m->name,&used) || !m->name || get(f,&m->value,&used) || !m->value || get(f,&m->rawfile,&used);
    }
    if(!error && fgetc(f)!=EOF)error=1;
    if(ferror(f))error=1;
    fclose(f);free(magic);free(url);free(ref);free(kind);
    if(error)ciuki_navigation_free(n);
    return error?-1:0;
}
