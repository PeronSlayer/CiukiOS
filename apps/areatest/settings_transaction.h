/* fx-cxrtstnw: exact-byte settings rollback, including the absent-file case.
 * The snapshot stays active until restore succeeds. SPDX-License-Identifier: MIT */
#ifndef CIUKI_AREATEST_SETTINGS_TRANSACTION_H
#define CIUKI_AREATEST_SETTINGS_TRANSACTION_H
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
struct at_settings_transaction { int active,present; mode_t mode; size_t size; char path[192],temporary[224]; unsigned char bytes[65536]; };
static inline int at_settings_save(struct at_settings_transaction *s,const char *path)
{
    if(s->active) return -EBUSY;
    if(strlen(path)>=sizeof(s->path)) return -ENAMETOOLONG;
    struct stat st;
    int fd=open(path,O_RDONLY|O_CLOEXEC);
    if(fd<0 && errno!=ENOENT) return -errno;
    s->present=fd>=0; s->size=0;
    if(fd>=0) {
        if(fstat(fd,&st) || !S_ISREG(st.st_mode)) {int e=errno ? errno:EINVAL;close(fd);return -e;}
        s->mode=st.st_mode&0777;
        ssize_t n;
        while(s->size<sizeof(s->bytes) && (n=read(fd,s->bytes+s->size,sizeof(s->bytes)-s->size))!=0) {
            if(n<0) {if(errno==EINTR) continue;int e=errno;close(fd);return -e;}
            s->size+=(size_t)n;
        }
        unsigned char extra;
        n=read(fd,&extra,1); int e=n<0 ? errno:n>0 ? EFBIG:0;
        if(close(fd) && !e) e=errno;
        if(e) return -e;
    }
    strcpy(s->path,path);
    snprintf(s->temporary,sizeof(s->temporary),"%s.areatest-%u",path,(unsigned)getpid());
    s->active=1;return 0;
}
static inline int at_settings_replace(struct at_settings_transaction *s,const void *bytes,size_t size)
{
    if(!s->active) return -EINVAL;
    int fd=open(s->temporary,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,s->present ? s->mode:0600);
    if(fd<0) return -errno; /* a collision belongs to someone else */
    size_t done=0;int e=0;
    while(done<size) {
        ssize_t n=write(fd,(const unsigned char *)bytes+done,size-done);
        if(n<0 && errno==EINTR) continue;
        if(n<=0) {e=n<0 ? errno:EIO;break;}
        done+=(size_t)n;
    }
    if(!e && fchmod(fd,s->present ? s->mode:0600)) e=errno;
    if(!e && fsync(fd)) e=errno;
    if(close(fd) && !e) e=errno;
    if(!e && rename(s->temporary,s->path)) e=errno;
    if(e) {unlink(s->temporary);return -e;}
    return 0;
}
static inline int at_settings_access(struct at_settings_transaction *s)
{
    static unsigned char text[65536];
    static const char fixture[]="\naccess_sticky=6\naccess_filter=6,0,0,0,0\naccess_toggle=6\naccess_mouse=6,80,3000,1\naccess_contrast=46,High Contrast Black\naccess_timeout=0,300\n";
    if(!s->active)return -EINVAL;
    if(s->size+sizeof(fixture)-1>sizeof(text))return -EFBIG;
    memcpy(text,s->bytes,s->size);memcpy(text+s->size,fixture,sizeof(fixture)-1);
    return at_settings_replace(s,text,s->size+sizeof(fixture)-1);
}
static inline int at_settings_restore(struct at_settings_transaction *s)
{
    if(!s->active)return -EINVAL;
    if(!s->present) {if(unlink(s->path) && errno!=ENOENT)return -errno;s->active=0;return 0;}
    int e=at_settings_replace(s,s->bytes,s->size);
    if(!e)s->active=0;
    return e;
}
#endif
