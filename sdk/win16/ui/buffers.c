/* Checked segmented copies. SPDX-License-Identifier: MIT */
#include "internal.h"
int w16ui_read(struct w16ui *c,uint32_t p,void *out,uint32_t n) {
    if(!n)return !c->dying;
    if(c->dying || !p || n>65536u-(p&65535) || !c->ops.read || !c->ops.read(c->opaque,p,out,n))
        return w16ui_fail(c,487,"win16-buffer-read");
    return 1;
}
int w16ui_write(struct w16ui *c,uint32_t p,const void *in,uint32_t n) {
    if(!n)return !c->dying;
    if(c->dying || !p || n>65536u-(p&65535) || !c->ops.write || !c->ops.write(c->opaque,p,in,n))
        return w16ui_fail(c,487,"win16-buffer-write");
    return 1;
}
int w16ui_read_huge(struct w16ui *c,uint32_t p,void *out,uint32_t n) {
    if(n<=65536u-(p&65535))return w16ui_read(c,p,out,n);
    if(c->dying || !c->ops.huge_read || !c->ops.huge_read(c->opaque,p,out,n))
        return w16ui_fail(c,487,"win16-huge-read");
    return 1;
}
int w16ui_write_huge(struct w16ui *c,uint32_t p,const void *in,uint32_t n) {
    if(n<=65536u-(p&65535))return w16ui_write(c,p,in,n);
    if(c->dying || !c->ops.huge_write || !c->ops.huge_write(c->opaque,p,in,n))
        return w16ui_fail(c,487,"win16-huge-write");
    return 1;
}
