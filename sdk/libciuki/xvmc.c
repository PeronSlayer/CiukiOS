/* Thin native SDK transport; all decoder/device algorithms are upstream in
 * the single authenticated server. No client MMIO/VRAM mapping or master.
 * SPDX-License-Identifier: MIT */
#include <ciuki/xvmc.h>
#include <errno.h>
#include <stdint.h>
int ciuki_devctl(int, uint32_t, void *, uint32_t);
static int fail(int error) { errno=error;return -1; }
static int address(const void *p, uint32_t *out)
{
    if((uintptr_t)p>UINT32_MAX)return fail(EOVERFLOW);
    *out=(uint32_t)(uintptr_t)p;return 0;
}
static int exchange(int fd,struct ciuki_w32_render3d_args *a)
{
    a->header=(struct ciuki_w32_header){.version=1,.size=sizeof(*a),.operation=W32_RENDER3D};
    a->action=CIUKI_R3D_DRM;a->result=a->error=0;
    if(ciuki_devctl(fd,W32_RENDER3D,a,sizeof(*a))<0)return -1;
    return a->error ? fail(a->error) : a->result ? 0 : fail(EIO);
}
int ciuki_xvmc_open(int fd,struct ciuki_w32_render3d_args *channel,struct ciuki_drm_info *info)
{
    if(!channel || !info)return fail(EFAULT);
    struct ciuki_w32_render3d_args a=*channel;
    a.kind=CIUKI_DRM_OPEN;a.resource=CIUKI_DRM_IOCTL_XVMC;a.levels=0;a.bytes=sizeof(*info);
    if(address(info,&a.address) || exchange(fd,&a))return -1;
    *channel=a;return 0;
}
int ciuki_xvmc_call(int fd,const struct ciuki_w32_render3d_args *channel,
                    struct ciuki_drm_xvmc *request,void *payload)
{
    if(!channel || !request)return fail(EFAULT);
    if((uintptr_t)request>UINT32_MAX)return fail(EOVERFLOW);
    if(request->bytes && !payload)return fail(EFAULT);
    struct ciuki_drm_ioctl_ref ref={.argument_bytes=sizeof(*request),.data_bytes=request->bytes};
    if(address(request,&ref.argument_address) || (request->bytes && address(payload,&ref.data_address)))return -1;
    struct ciuki_w32_render3d_args a=*channel;
    a.kind=CIUKI_DRM_CONTROL_REF;a.resource=CIUKI_DRM_IOCTL_XVMC;a.format=0;a.bytes=sizeof(ref);
    if(address(&ref,&a.address))return -1;
    return exchange(fd,&a);
}
int ciuki_xvmc_close(int fd,struct ciuki_w32_render3d_args *channel)
{
    if(!channel)return fail(EFAULT);
    struct ciuki_w32_render3d_args a=*channel;
    a.kind=CIUKI_DRM_CLOSE;a.address=a.bytes=0;
    if(exchange(fd,&a))return -1;
    channel->context=0;return 0;
}
