/* Expose the production baseline encoder to the composed host fixture.
 * No replacement engine or restoration function. SPDX-License-Identifier: MIT */
#include "src/kernel/drivers/video/unichrome/unichrome3d_backend.c"
int chrome_wgl_baseline(struct uc3d_device *d)
{
    d->baseline_bindings=(struct uc3d_bindings){.heap=d->heap};
    struct uc3d_surface *color=&d->baseline_bindings.color,*depth=&d->baseline_bindings.depth;
    int error=uc3d_surface_layout(d->heap.first+4096,d->mode_width,d->mode_height,false,color);
    if(!error)error=uc3d_surface_layout(color->first+color->bytes+8192,d->mode_width,d->mode_height,true,depth);
    if(error)return error;
    int n=encode(d,NULL,&d->baseline_bindings,d->baseline,ARRAY_SIZE(d->baseline),true);
    if(n<0)return n;
    d->baseline_words=(unsigned)n;return 0;
}
