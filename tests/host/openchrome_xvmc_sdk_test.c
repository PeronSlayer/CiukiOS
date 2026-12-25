/* Native SDK transport failures and retryable close. SPDX-License-Identifier: MIT */
#include <ciuki/xvmc.h>
#include <errno.h>
#include <assert.h>
#include <string.h>
static unsigned calls;
static int refusal;
int ciuki_devctl(int fd,uint32_t op,void *record,uint32_t bytes)
{
    assert(fd==7 && op==W32_RENDER3D && bytes==sizeof(struct ciuki_w32_render3d_args));
    struct ciuki_w32_render3d_args *a=record;
    assert(a->header.version==1 && a->header.size==sizeof(*a) && a->header.operation==op && !a->header.reserved);
    assert(a->action==CIUKI_R3D_DRM && a->kind==CIUKI_DRM_CLOSE && !a->address && !a->bytes);
    calls++;a->error=refusal;a->result=!refusal;return 0;
}
int main(void)
{
    struct ciuki_w32_render3d_args channel={.context=37,.token=11,.generation=9};
    struct ciuki_drm_xvmc r={.version=1,.operation=CIUKI_XVMC_STATUS};
    assert(ciuki_xvmc_open(7,NULL,NULL)==-1 && errno==EFAULT && !calls);
    assert(ciuki_xvmc_call(7,NULL,&r,NULL)==-1 && errno==EFAULT && !calls);
    r.bytes=1;assert(ciuki_xvmc_call(7,&channel,&r,NULL)==-1 && !calls);
    if(sizeof(void *)>4) {
        assert(ciuki_xvmc_open(7,&channel,(void *)(uintptr_t)UINT64_C(0x100000000))==-1 && errno==EOVERFLOW);
        assert(ciuki_xvmc_call(7,&channel,(void *)(uintptr_t)UINT64_C(0x100000000),NULL)==-1);
    }
    struct ciuki_w32_render3d_args saved=channel;
    refusal=EBUSY;assert(ciuki_xvmc_close(7,&channel)==-1 && errno==EBUSY && !memcmp(&saved,&channel,sizeof(saved)));
    refusal=0;assert(!ciuki_xvmc_close(7,&channel) && !channel.context && channel.token==11 && channel.generation==9 && calls==2);
    assert(ciuki_xvmc_close(7,NULL)==-1 && errno==EFAULT);
    return 0;
}
