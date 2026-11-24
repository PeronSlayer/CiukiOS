/* Exclusive copy and failure cleanup of the runtime ZIP corpus.
 * SPDX-License-Identifier: MIT */
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
static unsigned io_calls, fail_at, interrupted_read, interrupted_write;
static int short_io;
static int io_failure(void) {return ++io_calls==fail_at;}
static ssize_t copy_read(int fd,void *data,size_t bytes)
{
    if(io_failure()) {errno=EIO;return -1;}
    if(interrupted_read) {interrupted_read=0;errno=EINTR;return -1;}
    return read(fd,data,short_io && bytes>97 ? 97:bytes);
}
static ssize_t copy_write(int fd,const void *data,size_t bytes)
{
    if(io_failure()) {errno=EIO;return -1;}
    if(interrupted_write) {interrupted_write=0;errno=EINTR;return -1;}
    return write(fd,data,short_io && bytes>31 ? 31:bytes);
}
static int copy_sync(int fd)
{
    if(io_failure()) {errno=EIO;return -1;}
    return fsync(fd);
}
static int copy_close(int fd)
{
    int result=close(fd);
    if(io_failure()) {errno=EIO;return -1;}
    return result;
}
#define read copy_read
#define write copy_write
#define fsync copy_sync
#define close copy_close
#include "../../../apps/areatest/zip_fixture.h"
#undef read
#undef write
#undef fsync
#undef close
int main(int argc,char **argv)
{
    assert(argc==2);char source[512],dest[512];
    snprintf(source,sizeof(source),"%s/source",argv[1]);snprintf(dest,sizeof(dest),"%s/dest",argv[1]);
    assert(at_zip_fixture(source,dest)==-ENOENT);
    FILE *f=fopen(source,"wb");assert(f);assert(fwrite("ZIP42",1,5,f)==5);assert(!fclose(f));
    assert(!at_zip_fixture(source,dest));
    char text[8]={0};f=fopen(dest,"rb");assert(f && fread(text,1,8,f)==5);fclose(f);assert(!strcmp(text,"ZIP42"));
    assert(at_zip_fixture(source,dest)==-EEXIST); /* Existing output is never replaced or removed. */
    assert(!unlink(dest));
    char payload[5000],actual[5000];
    for(unsigned i=0;i<sizeof(payload);i++)payload[i]=(char)(i%251);
    f=fopen(source,"wb");assert(f && fwrite(payload,1,sizeof(payload),f)==sizeof(payload));assert(!fclose(f));
    short_io=1;interrupted_read=interrupted_write=1;io_calls=0;
    assert(!at_zip_fixture(source,dest));
    unsigned operations=io_calls;
    f=fopen(dest,"rb");assert(f && fread(actual,1,sizeof(actual),f)==sizeof(actual));assert(!fclose(f));
    assert(!memcmp(payload,actual,sizeof(payload)));assert(!unlink(dest));
    for(unsigned n=1;n<=operations;n++) {
        io_calls=0;fail_at=n;interrupted_read=interrupted_write=1;
        assert(at_zip_fixture(source,dest)==-EIO);
        struct stat st;assert(stat(dest,&st)==-1 && errno==ENOENT);
    }
    fail_at=0;
    assert(!truncate(source,0));assert(at_zip_fixture(source,dest)==-EINVAL);
    assert(!truncate(source,1024*1024+1));assert(at_zip_fixture(source,dest)==-EINVAL);
    assert(!unlink(source));puts("PASS ZIP fixture copy and rollback");
}
