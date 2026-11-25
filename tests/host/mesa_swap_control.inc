/* Shared deterministic sequence oracle for the real R128/R100/R200 drivers.
 * SPDX-License-Identifier: MIT */
#include "sdk/mesa/dri_platform.h"
#include <xf86drm.h>
static uint32_t vblank_sequence;
static unsigned vblank_queries,vblank_waits;
static int vblank_failure;
static int test_vblank(void *opaque,int relative,uint32_t target,uint32_t *reply) {
    (void)opaque;
    if(vblank_failure) return vblank_failure;
    if(relative && !target) vblank_queries++;
    else {
        vblank_waits++;
        if(relative) vblank_sequence+=target;
        else if((int32_t)(target-vblank_sequence)>0) vblank_sequence=target;
    }
    *reply=vblank_sequence; return 0;
}
static int unused_vblank_command(void *opaque,unsigned cmd,void *data,size_t bytes) {
    (void)opaque;(void)cmd;(void)data;(void)bytes;assert(0);return -22;
}
static void test_vblank_bridge(void) {
    struct cm_display d={.wait_vblank=test_vblank};
    unsigned lock=0;
    struct cm_dri_device dev={.display=&d,.lock=&lock,.command=unused_vblank_command};
    int fd=cm_dri_open(&dev);assert(fd>=0);
    drmVBlank v={0};v.request.type=DRM_VBLANK_RELATIVE;
    vblank_sequence=0xfffffffeu;
    assert(!drmWaitVBlank(fd,&v) && v.reply.sequence==0xfffffffeu);
    v.request.type=DRM_VBLANK_RELATIVE;v.request.sequence=3;
    assert(!drmWaitVBlank(fd,&v) && v.reply.sequence==1);
    unsigned calls=vblank_queries+vblank_waits;
    v.request.type=DRM_VBLANK_SECONDARY;
    assert(drmWaitVBlank(fd,&v)==-95);
    v.request.type=DRM_VBLANK_SIGNAL;
    assert(drmWaitVBlank(fd,&v)==-95 && calls==vblank_queries+vblank_waits);
    d.read_only=1;v.request.type=DRM_VBLANK_RELATIVE;
    assert(drmWaitVBlank(fd,&v)==-95);
    d.read_only=0;d.wait_vblank=0;
    assert(drmWaitVBlank(fd,&v)==-95 && drmWaitVBlank(fd,0)==-22);
    cm_dri_close(fd);assert(drmWaitVBlank(fd,&v)==-19);
}
static void test_mesa_swap_control(struct cm_context *c) {
    assert(cm_swap_control(c) && cm_set_swap_interval(c,-1)==-22);
    vblank_sequence=0xfffffffeu;vblank_queries=vblank_waits=0;
    assert(!cm_set_swap_interval(c,2) && vblank_queries==1);
    assert(!cm_swap(c) && vblank_waits==1 && vblank_sequence==0);
    assert(!cm_swap(c) && vblank_waits==2 && vblank_sequence==2);
    unsigned calls=vblank_queries+vblank_waits;
    assert(!cm_set_swap_interval(c,0) && !cm_swap(c));
    assert(calls==vblank_queries+vblank_waits);
    assert(!cm_set_swap_interval(c,1) && !cm_swap(c) && vblank_sequence==3);
    assert(!cm_wait_swap(c) && vblank_sequence==4);
    vblank_failure=-5;assert(cm_swap(c)==-5 && cm_wait_swap(c)==-5);vblank_failure=0;
    assert(!cm_set_swap_interval(c,0));
    puts("PASS Mesa swap-control upstream 0/1/2 intervals, 32-bit sequence wrap, wait errors and drm capability refusals");
}
