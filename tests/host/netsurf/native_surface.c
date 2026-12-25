/* fx-triwin32 row 30: CiukiOS surfaces for the host NetSurf, on memfds.
 * SPDX-License-Identifier: MIT
 *
 * The host browser leaves the production `ciuki` framebuffer driver
 * (sdk/netsurf/port/nsfb_surface.c) out because Linux has no surface calls.
 * tests/host/win32/wine/native_browser.py links it back in with these three.
 * A surface is a memfd named "ciuki-surface:WIDTHxHEIGHT": the geometry
 * travels with the descriptor and cannot change, as in the kernel
 * (src/kernel/proc/surface.c). The peer is h1_native.c. */
#include <errno.h>
#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>
#include <ciuki/surface.h>

int ciuki_surface_info(int fd,struct ciuki_surface_info *info)
{
    char path[40],name[128];
    unsigned width,height;
    snprintf(path,sizeof(path),"/proc/self/fd/%d",fd);
    ssize_t n=readlink(path,name,sizeof(name)-1);
    if(n<=0) { errno=EBADF;return -1; }
    name[n]=0;
    if(sscanf(name,"/memfd:ciuki-surface:%ux%u",&width,&height)!=2 || !width || !height ||
       width>CIUKI_SURFACE_DIMENSION_MAX || height>CIUKI_SURFACE_DIMENSION_MAX) { errno=EBADF;return -1; }
    *info=(struct ciuki_surface_info){sizeof(*info),width,height,width*CIUKI_SURFACE_PIXEL_BYTES,
        CIUKI_SURFACE_XRGB8888,(width*CIUKI_SURFACE_PIXEL_BYTES*height+4095u)&~4095u};
    return 0;
}
int ciuki_surface_create(uint32_t width,uint32_t height,uint32_t format)
{
    char name[64];
    struct ciuki_surface_info info;
    if(!width || !height || width>CIUKI_SURFACE_DIMENSION_MAX || height>CIUKI_SURFACE_DIMENSION_MAX ||
       format!=CIUKI_SURFACE_XRGB8888) { errno=EINVAL;return -1; }
    if((uint64_t)width*CIUKI_SURFACE_PIXEL_BYTES*height>CIUKI_SURFACE_MAX) { errno=EOVERFLOW;return -1; }
    snprintf(name,sizeof(name),"ciuki-surface:%ux%u",width,height);
    int fd=memfd_create(name,MFD_CLOEXEC);
    if(fd<0)return -1;
    if(ciuki_surface_info(fd,&info) || ftruncate(fd,info.allocation_bytes)) { close(fd);return -1; }
    return fd;
}
void *ciuki_surface_map(int fd,int protection)
{
    struct ciuki_surface_info info;
    if(ciuki_surface_info(fd,&info))return MAP_FAILED;
    return mmap(NULL,info.allocation_bytes,protection,MAP_SHARED,fd,0);
}
