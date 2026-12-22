/* Freestanding i386 SDK wire execution; lead runs outside the sandbox.
 * No libc/ptrace dependencies. SPDX-License-Identifier: MIT */
#include <ciuki/xvmc.h>
#include <errno.h>
unsigned __stack_chk_guard=0x5a39b17c;
static int error_number;
int *xddx_errno_location(void) { return &error_number; }
static __attribute__((noreturn)) void finish(int code)
{ __asm__ volatile("int $0x80" : : "a"(1),"b"(code) : "memory");__builtin_unreachable(); }
void __stack_chk_fail(void) { finish(100); }
#define CHECK(x) do { if(!(x))finish(__LINE__); } while(0)
void *memcpy(void *to,const void *from,unsigned n)
{ for(unsigned i=0;i<n;i++)((unsigned char *)to)[i]=((const unsigned char *)from)[i];return to; }
void *memset(void *to,int value,unsigned n)
{ for(unsigned i=0;i<n;i++)((unsigned char *)to)[i]=(unsigned char)value;return to; }
static unsigned calls;
static struct ciuki_drm_xvmc *original;
static void *original_payload;
int ciuki_devctl(int fd,uint32_t op,void *record,uint32_t bytes)
{
    CHECK(fd==7 && op==W32_RENDER3D && bytes==sizeof(struct ciuki_w32_render3d_args));
    struct ciuki_w32_render3d_args *a=record;
    CHECK(a->header.version==1 && a->header.size==sizeof(*a) && !a->header.reserved && a->header.operation==op);
    CHECK(a->action==CIUKI_R3D_DRM && a->token==11 && a->generation==9);
    if(!calls) {
        CHECK(a->kind==CIUKI_DRM_OPEN && a->resource==CIUKI_DRM_IOCTL_XVMC && !a->levels);
        CHECK(a->bytes==sizeof(struct ciuki_drm_info));
        struct ciuki_drm_info *info=(void *)a->address;info->driver=5;a->context=37;
    } else if(calls==1) {
        CHECK(a->kind==CIUKI_DRM_CONTROL_REF && a->resource==CIUKI_DRM_IOCTL_XVMC && !a->format && a->context==37);
        struct ciuki_drm_ioctl_ref *ref=(void *)a->address;
        CHECK(a->bytes==sizeof(*ref) && ref->argument_address==(uintptr_t)original &&
            ref->argument_bytes==sizeof(*original) && ref->data_address==(uintptr_t)original_payload && ref->data_bytes==32);
        CHECK(original->operation==CIUKI_XVMC_QUERY_VERSION);
        original->count=1;((unsigned char *)original_payload)[0]=1;
    } else CHECK(calls==2 && a->kind==CIUKI_DRM_CLOSE && !a->address && !a->bytes && a->context==37);
    calls++;a->error=0;a->result=1;return 0;
}
void _start(void)
{
    struct ciuki_w32_render3d_args channel={.token=11,.generation=9,.width=640,.height=480,.format=32};
    struct ciuki_drm_info info={0};
    CHECK(!ciuki_xvmc_open(7,&channel,&info) && channel.context==37 && info.driver==5);
    unsigned char payload[32]={0};
    struct ciuki_drm_xvmc request={.version=1,.operation=CIUKI_XVMC_QUERY_VERSION,.bytes=sizeof(payload)};
    original=&request;original_payload=payload;
    CHECK(!ciuki_xvmc_call(7,&channel,&request,payload) && request.count==1 && payload[0]==1);
    CHECK(!ciuki_xvmc_close(7,&channel) && !channel.context && calls==3);
    finish(0);
}
