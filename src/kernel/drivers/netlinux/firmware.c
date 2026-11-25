/* Firmware lifetime at the native file-service seam. No payload is bundled.
 * The file owner provides stable bytes until its release callback, just as
 * request_firmware() does for the original interpreter.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "internal.h"
struct nlc_firmware {
    struct firmware image;
    struct nlc_linux *owner;
    void (*release)(void *,void *);
    void *service,*handle;
};
static void destroy(void *pointer)
{
    struct nlc_firmware *f=pointer;
    f->release(f->service,f->handle);
}
static bool allowed(const char *name)
{
    static const char *const files[]={
        "rtl_nic/rtl8168d-1.fw","rtl_nic/rtl8168d-2.fw",
        "rtl_nic/rtl8168e-1.fw","rtl_nic/rtl8168e-2.fw","rtl_nic/rtl8168e-3.fw",
        "rtl_nic/rtl8168f-1.fw","rtl_nic/rtl8168f-2.fw","rtl_nic/rtl8105e-1.fw",
        "rtl_nic/rtl8402-1.fw","rtl_nic/rtl8411-1.fw","rtl_nic/rtl8411-2.fw",
        "rtl_nic/rtl8106e-1.fw","rtl_nic/rtl8106e-2.fw",
        "rtl_nic/rtl8168g-2.fw","rtl_nic/rtl8168g-3.fw","rtl_nic/rtl8168h-2.fw",
        "rtl_nic/rtl8168fp-3.fw","rtl_nic/rtl8107e-2.fw",
        "rtl_nic/rtl8125a-3.fw","rtl_nic/rtl8125b-2.fw",
        "rtl_nic/rtl8126a-2.fw","rtl_nic/rtl8126a-3.fw"
    };
    if(!name)return false;
    for(unsigned i=0;i<ARRAY_SIZE(files);i++)
        if(!strncmp(name,files[i],64))return true;
    return false;
}
int nlc_linux_request_firmware(const struct firmware **out,const char *name,struct device *dev)
{
    if(!out)return -EINVAL;
    *out=0;
    if(!dev || !dev->context || dev->context!=nlc_linux_active || !allowed(name))return -EINVAL;
    struct nlc_linux *c=dev->context;
    if(!c->firmware.load || !c->firmware.release)return -ENOENT;
    struct nlc_firmware *f=nlc_linux_alloc(sizeof(*f),true);
    if(!f)return -ENOMEM;
    const u8 *data=0;size_t size=0;void *handle=0;
    int e=c->firmware.load(c->firmware.cookie,name,&data,&size,&handle);
    if(e) {nlc_linux_free(f);return e<0 ? e : -EIO;}
    if(!data || !size || size>64*1024) {
        c->firmware.release(c->firmware.cookie,handle);nlc_linux_free(f);return -EINVAL;
    }
    *f=(struct nlc_firmware){.image={.data=data,.size=size},.owner=c,
        .release=c->firmware.release,.service=c->firmware.cookie,.handle=handle};
    e=nlc_linux_allocation_release(f,destroy);
    if(e) {destroy(f);nlc_linux_free(f);return e;}
    *out=&f->image;return 0;
}
void nlc_linux_release_firmware(const struct firmware *image)
{
    if(!image)return;
    struct nlc_linux *c=nlc_linux_active;
    if(!c)return;
    /* Check ownership before dereferencing: an invalid/stale firmware record
     * must not become a call through a released service function pointer. */
    struct nlc_firmware *f=0;
    for(unsigned i=0;i<NLC_ALLOCATIONS;i++)if(c->allocations[i]==(const void *)image) {
        f=c->allocations[i];break;
    }
    if(!f || f->owner!=c) {c->core.fault=true;c->owner->fault_pending=true;return;}
    nlc_linux_free(f);
}
