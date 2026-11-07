/* Bounded, administrator-admitted .rat snapshots. SPDX-License-Identifier: MIT */
#ifndef CIUKI_RATING_STORAGE_H
#define CIUKI_RATING_STORAGE_H
#include "content_advisor.h"
#include <errno.h>
#include <fcntl.h>
#ifdef __linux__
/* Host ABI headers also name the native sysconf selectors. */
#undef _SC_ARG_MAX
#undef _SC_OPEN_MAX
#undef _SC_PAGESIZE
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#endif
#include <unistd.h>
#include <sys/stat.h>
#include "../../src/kernel/include/ciuki/sha256.h"
#define PICS_SERVICE_PATH "/system/settings/ContentAdvisor%u.rat"
static inline int pics_service_file(const char *path,struct pics_service *s,char **retained,size_t *length)
{
    FILE *f=fopen(path,"rb");if(!f)return -1;
    char *data=malloc(PICS_SERVICE_BYTES+1);if(!data) { fclose(f);errno=ENOMEM;return -1; }
    size_t n=fread(data,1,PICS_SERVICE_BYTES+1,f);int error=ferror(f)?EIO:0;if(fclose(f) && !error)error=errno;
    if(!error && (n>PICS_SERVICE_BYTES || !pics_service_parse(data,n,s)))error=EINVAL;
    if(error) { free(data);errno=error;return -1; }
    uint8_t digest[32];sha256(data,n,digest);sha256_hex(digest,s->identity);
    if(length)*length=n;if(retained)*retained=data;else free(data);return 0;
}
/* Import stores the exact validated bytes as a machine snapshot (administrator writable, browser readable).
 * A user-editable original is never the browser's authority after admission. */
static inline int pics_service_write(char *data,size_t bytes,const char *target)
{
    char temporary[512];int n=snprintf(temporary,sizeof(temporary),"%s.XXXXXX",target);
    if(n<0 || (size_t)n>=sizeof(temporary)) { free(data);errno=ENAMETOOLONG;return -1; }
    int fd=mkstemp(temporary);if(fd<0) { free(data);return -1; }int error=0;size_t used=0;
    while(used<bytes) { ssize_t written=write(fd,data+used,bytes-used);if(written<0 && errno==EINTR)continue;if(written<=0) { error=written<0?errno:EIO;break; }used+=(size_t)written; }
    if(!error && fchmod(fd,0644))error=errno;
    if(!error && fsync(fd))error=errno;if(close(fd) && !error)error=errno;
    if(!error && rename(temporary,target))error=errno;if(error)unlink(temporary);free(data);if(error)errno=error;return error?-1:0;
}
static inline int pics_service_import(const char *source,const char *target,struct pics_service *service)
{
    char *data=NULL;size_t bytes=0;if(pics_service_file(source,service,&data,&bytes))return -1;
    return pics_service_write(data,bytes,target);
}
static inline int pics_service_admit(const char *source,const char *directory,char path[256],struct pics_service *service)
{
    char *data=NULL;size_t bytes=0;if(pics_service_file(source,service,&data,&bytes))return -1;
    int n=snprintf(path,256,"%s/ContentAdvisor-%s.rat",directory,service->identity);if(n<0 || n>=256) { free(data);errno=ENAMETOOLONG;return -1; }
    return pics_service_write(data,bytes,path);
}
static inline int pics_service_path_valid(const char *path)
{
    const char *prefix=PICS_SERVICE_DIRECTORY "/ContentAdvisor-";size_t n=strlen(prefix);
    if(strncmp(path,prefix,n) || strlen(path)!=n+68 || strcmp(path+n+64,".rat"))return 0;
    for(unsigned i=0;i<64;i++)if(!strchr("0123456789abcdef",path[n+i]))return 0;return 1;
}
static inline void pics_custom_destroy(struct pics_custom custom[PICS_SERVICES],unsigned count)
{ for(unsigned i=0;i<count;i++) { free(custom[i].service);custom[i].service=NULL; } }
static inline int pics_custom_load(struct pics_custom *custom,const char *path,const char *settings)
{
    memset(custom,0,sizeof(*custom));custom->service=calloc(1,sizeof(*custom->service));
    if(!custom->service)return -1;
    if(pics_service_file(path,custom->service,NULL,NULL) || !pics_policy_decode(custom->service,settings,&custom->policy)) {
        free(custom->service);custom->service=NULL;errno=EINVAL;return -1;
    }
    const char *base=strrchr(path,'/');base=base?base+1:path;
    if(!strncmp(base,"ContentAdvisor-",15) && (strlen(base)!=83 || strncmp(base+15,custom->service->identity,64) || strcmp(base+79,".rat"))) {
        free(custom->service);custom->service=NULL;errno=EACCES;return -1;
    }return 0;
}
#endif
