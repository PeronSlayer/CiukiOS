/* Native scanner source. Private to Imaging; SPDX-License-Identifier: MIT */
#ifndef CIUKI_IMAGING_SCAN_H
#define CIUKI_IMAGING_SCAN_H
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
/* A source owns its connection. The callbacks allow protocol peers and fault
 * injection to exercise exactly the production HTTP and acquisition path. */
struct scan_io {
    void *ctx;
    int (*open)(void *,const char *,unsigned,int cleanup);
    ssize_t (*read)(void *,void *,size_t);
    ssize_t (*write)(void *,const void *,size_t);
    void (*close)(void *);
    int (*checkpoint)(void *); /* 0 or -ECANCELED; also pumps the native UI */
    int (*wait)(void *,unsigned milliseconds);
};
struct scan_source {
    char host[256],base[256],format[24],mode[24],input[16];
    unsigned port,width,height,dpi;
    int selected,cleanup_error;
};
int scan_select(struct scan_source *,const char *,const struct scan_io *);
/* Returns an owned image file, only after a successful device transfer. */
int scan_acquire(struct scan_source *,const struct scan_io *,uint8_t **,size_t *);
/* POSIX IPv4 socket adapter, bounded by a monotonic deadline per request. */
struct scan_socket { int fd,cleanup; uint64_t deadline; int (*checkpoint)(void *); void *ctx; };
void scan_socket_io(struct scan_socket *,struct scan_io *);
#endif
