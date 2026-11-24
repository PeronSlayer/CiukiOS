/* Copy the shipped authored archive into this check's transaction.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_AREATEST_ZIP_FIXTURE_H
#define CIUKI_AREATEST_ZIP_FIXTURE_H
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
static inline int at_zip_fixture(const char *source,const char *destination)
{
    int in=open(source,O_RDONLY|O_CLOEXEC);if(in<0)return -errno;
    struct stat st;
    if(fstat(in,&st) || !S_ISREG(st.st_mode) || st.st_size<=0 || st.st_size>1024*1024) {close(in);return -EINVAL;}
    int out=open(destination,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);
    if(out<0) {int error=-errno;close(in);return error;}
    int error=0;off_t left=st.st_size;char buffer[2048];
    while(left && !error) {
        size_t want=left<(off_t)sizeof(buffer) ? (size_t)left:sizeof(buffer);
        ssize_t n=read(in,buffer,want);
        if(n<0 && errno==EINTR)continue;
        if(n<=0) {error=n<0 ? -errno:-EIO;break;}
        for(ssize_t at=0;at<n;) {
            ssize_t wrote=write(out,buffer+at,(size_t)(n-at));
            if(wrote<0 && errno==EINTR)continue;
            if(wrote<=0) {error=wrote<0 ? -errno:-EIO;break;}
            at+=wrote;
        }
        left-=n;
    }
    if(!error && fsync(out))error=-errno;
    if(close(out) && !error)error=-errno;
    if(close(in) && !error)error=-errno;
    if(error)unlink(destination);
    return error;
}
#endif
