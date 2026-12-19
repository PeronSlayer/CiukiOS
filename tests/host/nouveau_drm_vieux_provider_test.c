/* Typed v3.3 native cursor error lifetime, independent of GPU emulation.
 * SPDX-License-Identifier: MIT */
#include "../../src/kernel/drivers/video/nv2d/ddx_vieux.h"
#include <assert.h>
#include <stdio.h>
static int error, calls;
int nv_mesa_display_open(struct nv_mesa *n,int display,struct nv_mesa_display_file **f)
{ assert(n && display);*f=(struct nv_mesa_display_file *)n;return 0; }
int nv_mesa_display_close(struct nv_mesa_display_file *f) { assert(f);return 0; }
int nv_mesa_display_ioctl(struct nv_mesa_display_file *f,uint32_t cmd,void *arg,uint32_t bytes)
{ assert(f && (cmd&0xff)==0xa3 && !arg && !bytes);calls++;return error; }
int nv_mesa_display_map(struct nv_mesa_display_file *f,uint64_t offset,size_t bytes,void **p,struct nv_mesa_display_map **m)
{ (void)f;(void)offset;(void)bytes;(void)p;(void)m;assert(0);return -22; }
int nv_mesa_display_unmap(struct nv_mesa_display_map *m) { (void)m;assert(0);return -22; }
long nv_mesa_display_read(struct nv_mesa_display_file *f,void *p,size_t bytes)
{ (void)f;(void)p;(void)bytes;assert(0);return -22; }
int main(void)
{
    const struct xddx_drm_ops *ops=&nv2d_vieux_drm_ops;
    const int errors[]={-4,-11,-12,-22,-5,-110};
    for(unsigned i=0;i<sizeof(errors)/sizeof(*errors);i++) {
        struct nv2d_vieux_drm d={.device=(struct nv_mesa *)&calls};void *f=NULL;
        assert(!ops->open(&d,"nouveau",NULL,&f));error=errors[i];
        assert(ops->ioctl(&d,f,0xa3,NULL,0)==error);
        assert(d.failed==(error!=-4 && error!=-11));
        if(d.failed) { int before=calls;assert(ops->ioctl(&d,f,0xa3,NULL,0)==-5 && calls==before); }
        assert(!ops->close(&d,f) && !d.file && !d.references);
    }
    puts("v3.3 DDX cursor: retry errors preserved; non-retry void-callback failures remain sticky PASS");
}
