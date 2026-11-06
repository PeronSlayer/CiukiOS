/* Production parser + store; deterministic I/O faults, no guest. SPDX-License-Identifier: MIT */
#include "sdk/netsurf/port/http.h"
#include "sdk/netsurf/port/download_store.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>
#include <unistd.h>
static int short_io,write_fault,read_fault,sync_fault,space_fault,zero_write,open_fault,close_fault;
static size_t max_slice;
int __real_open(const char *,int,...);
int __wrap_open(const char *path,int flags,...)
{
    if(open_fault) { open_fault=0;errno=EACCES;return -1; }
    mode_t mode=0;if(flags&O_CREAT) { va_list ap;va_start(ap,flags);mode=va_arg(ap,int);va_end(ap); }
    return __real_open(path,flags,mode);
}
int __real_close(int);
int __wrap_close(int fd)
{ int r=__real_close(fd);if(close_fault) { close_fault=0;errno=EIO;return -1; }return r; }
ssize_t __real_write(int,const void *,size_t);
ssize_t __wrap_write(int fd,const void *p,size_t n)
{
    if(write_fault && !--write_fault) { errno=ENOSPC;return -1; }
    if(zero_write)return 0;
    if(short_io && n>3)n=3;
    return __real_write(fd,p,n);
}
ssize_t __real_read(int,void *,size_t);
ssize_t __wrap_read(int fd,void *p,size_t n)
{
    if(read_fault) { int error=read_fault==1?EINTR:EIO;read_fault=0;errno=error;return -1; }
    if(short_io && n>43)n=43;
    return __real_read(fd,p,n);
}
int __real_fsync(int);
int __wrap_fsync(int fd)
{ if(sync_fault) { sync_fault=0;errno=ENOSPC;return -1; }return __real_fsync(fd); }
int __real_statvfs(const char *,struct statvfs *);
int __wrap_statvfs(const char *path,struct statvfs *s)
{ int r=__real_statvfs(path,s);if(!r && space_fault)s->f_bavail=0;return r; }
static void clean(const char *dir)
{
    DIR *d=opendir(dir);assert(d);struct dirent *e;
    while((e=readdir(d)))assert(strncmp(e->d_name,".netsurf-",9));
    assert(!closedir(d));
}
struct sink { struct ciuki_download_store s;struct ciuki_http *http;int download,cancel; };
static bool receive(void *ctx,enum ciuki_http_event event,const void *p,size_t n)
{
    struct sink *s=ctx;
    if(event==CIUKI_HTTP_HEAD && s->download)s->http->body_limit=CIUKI_HTTP_DOWNLOAD;
    if(event!=CIUKI_HTTP_DATA)return true;
    assert(n<=CIUKI_HTTP_SLICE);if(n>max_slice)max_slice=n;
    if(s->cancel)return false;
    return !ciuki_download_write(&s->s,p,n);
}
static bool feed(struct ciuki_http *h,const void *p,size_t n)
{
    if(!ciuki_http_feed(h,p,n))return false;
    while(ciuki_http_pending(h))if(!ciuki_http_drain(h))return false;
    return true;
}
static void stream(const char *dir,size_t bytes,int chunked,int document,int cancel,int truncated)
{
    struct ciuki_http h;struct sink sink={.http=&h,.download=!document,.cancel=cancel};
    assert(sizeof(h)<64*1024 && sizeof(sink.s)<1024);
    assert(!ciuki_download_begin(&sink.s,dir,"../Ciuki.txt"));
    ciuki_http_init(&h,false,receive,&sink);
    char header[160];int n=snprintf(header,sizeof(header),"HTTP/1.1 200 OK\r\n%s",chunked?"Transfer-Encoding: chunked\r\n\r\n":"");
    if(!chunked)n+=snprintf(header+n,sizeof(header)-(size_t)n,"Content-Length: %zu\r\n\r\n",bytes);
    bool ok=feed(&h,header,(size_t)n);unsigned char data[4096];
    for(unsigned i=0;i<sizeof(data);i++)data[i]=(unsigned char)(i*17+3);
    size_t sent=0,target=truncated?bytes-1:bytes;
    while(ok && sent<target) {
        size_t size=target-sent;if(size>sizeof(data))size=sizeof(data);
        if(chunked) { n=snprintf(header,sizeof(header),"%zx\r\n",size);ok=feed(&h,header,(size_t)n); }
        if(ok)ok=feed(&h,data,size);
        if(ok && chunked)ok=feed(&h,"\r\n",2);
        sent+=size;
    }
    if(ok && chunked && !truncated)ok=feed(&h,"0\r\n\r\n",5);
    if(ok)ok=ciuki_http_eof(&h);
    if(cancel || truncated || (document && bytes>CIUKI_HTTP_BODY)) {
        assert(!ok);assert(sink.s.bytes<=CIUKI_HTTP_BODY || !document);
        ciuki_download_discard(&sink.s);
    } else {
        assert(ok && h.done && h.body_bytes==bytes && sink.s.bytes==bytes);
        assert(!ciuki_download_complete(&sink.s));
        if(document) { ciuki_download_discard(&sink.s);ciuki_http_destroy(&h);clean(dir);return; }
        char dest[700];snprintf(dest,sizeof(dest),"%s/%zu-%d.bin",dir,bytes,chunked);
        assert(!ciuki_download_save(&sink.s,dest));
    }
    ciuki_http_destroy(&h);clean(dir);
}
static void faults(const char *dir)
{
    struct ciuki_download_store s;char dest[700],temp[560];
    snprintf(dest,sizeof(dest),"%s/saved.bin",dir);
    assert(!setenv("CIUKI_DOWNLOAD_QUOTA_BYTES","16",1));
    assert(!ciuki_download_begin(&s,dir,"../../bad\\safe?.txt"));assert(!strcmp(s.name,"safe_.txt"));
    assert(s.quota==16);assert(ciuki_download_write(&s,"x",17)<0 && errno==EFBIG && s.fd<0);clean(dir);
    assert(!setenv("CIUKI_DOWNLOAD_QUOTA_BYTES","18446744073709551616",1));
    assert(ciuki_download_begin(&s,dir,"x")<0 && errno==EINVAL);clean(dir);unsetenv("CIUKI_DOWNLOAD_QUOTA_BYTES");
    space_fault=1;assert(ciuki_download_begin(&s,dir,"x")<0 && errno==ENOSPC);space_fault=0;clean(dir);
    for(int mode=0;mode<4;mode++) {
        assert(!ciuki_download_begin(&s,dir,"x"));
        if(mode==0)space_fault=1;
        if(mode==1) { short_io=1;write_fault=2; }
        if(mode==2)zero_write=1;
        if(mode==3) { s.bytes=SIZE_MAX; }
        /* Small callback data is now accepted into the bounded buffer;
         * storage failures surface when that buffer is drained. */
        if(mode==3)assert(ciuki_download_write(&s,"abcdef",6)<0 && s.fd<0);
        else assert(!ciuki_download_write(&s,"abcdef",6) && ciuki_download_complete(&s)<0 && s.fd<0);
        space_fault=short_io=write_fault=zero_write=0;clean(dir);
    }
    assert(!ciuki_download_begin(&s,dir,"x"));assert(!ciuki_download_write(&s,"Ciuki",5));
    sync_fault=1;assert(ciuki_download_complete(&s)<0 && s.fd<0);clean(dir);
    assert(!ciuki_download_begin(&s,dir,"x"));assert(!ciuki_download_write(&s,"Ciuki",5));
    assert(!ciuki_download_complete(&s));strcpy(temp,s.temporary);
    int fd=open(dest,O_WRONLY|O_CREAT|O_EXCL,0600);assert(fd>=0 && write(fd,"old",3)==3 && !close(fd));
    assert(ciuki_download_save(&s,dest)<0 && errno==EEXIST && !access(temp,F_OK));assert(!unlink(dest));
    const char *denied="/nonexistent-ciuki-download-directory/file";
    assert(ciuki_download_save(&s,denied)<0 && !access(temp,F_OK));
    for(int mode=0;mode<7;mode++) {
        if(mode==0)space_fault=1;
        if(mode==1)write_fault=1;
        if(mode==2)sync_fault=1;
        if(mode==3)open_fault=1;
        if(mode==4)read_fault=2;
        if(mode==5)close_fault=1;
        if(mode==6)assert(!ftruncate(s.fd,2));
        assert(ciuki_download_save(&s,dest)<0 && access(dest,F_OK) && !access(temp,F_OK) && s.complete);
        space_fault=write_fault=sync_fault=read_fault=open_fault=close_fault=0;
    }
    ciuki_download_discard(&s);clean(dir);
    assert(!ciuki_download_begin(&s,dir,"x"));short_io=1;
    assert(!ciuki_download_write(&s,"Ciuki",5) && !ciuki_download_complete(&s));read_fault=1;
    assert(!ciuki_download_save(&s,dest));short_io=0;
    char readback[6]={0};fd=open(dest,O_RDONLY);assert(fd>=0 && read(fd,readback,6)==5 && !strcmp(readback,"Ciuki") && !close(fd));
    assert(!unlink(dest));clean(dir);
    puts("PASS quota/overflow/reserve, short writes, ENOSPC/zero writes, interrupted reads, fsync/truncated-save failures, duplicate/invalid destination, retry and exact staging cleanup");
}
int main(int argc,char **argv)
{
    assert(argc==2);setvbuf(stdout,NULL,_IOLBF,0);faults(argv[1]);
    const size_t sizes[]={8388608,8388609,33554432};
    for(unsigned i=0;i<3;i++)for(int chunk=0;chunk<2;chunk++)stream(argv[1],sizes[i],chunk,0,0,0);
    for(int chunk=0;chunk<2;chunk++) {
        stream(argv[1],8388608,chunk,1,0,0);
        stream(argv[1],8388609,chunk,1,0,0);
        stream(argv[1],8388609,chunk,0,1,0);
        stream(argv[1],8388609,chunk,0,0,1);
    }
    assert(max_slice<=16384);puts("PASS 8 MiB/8 MiB+1/32 MiB length/chunked streams, document ceiling, truncation/cancel, fixed parser/store and callback buffers");
    return 0;
}
