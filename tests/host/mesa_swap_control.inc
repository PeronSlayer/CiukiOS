/* Shared deterministic sequence oracle for the real R128/R100/R200 drivers.
 * fx-legacydrm round 5: one hook, cm_display.wait_vblank on
 * CIUKI_DRM_WAIT_VBLANK (struct ciuki_drm_wait_vblank, abi.h). The oracle
 * answers as the kernel's shared DRI1 core does (drm_wait_vblank_ioctl,
 * Linux v6.1.100 drm_vblank.c): SIGNAL and EVENT refused (-EINVAL), one
 * CRTC (SECONDARY -EINVAL), relative requests returned absolute.
 * SPDX-License-Identifier: MIT */
#include "sdk/mesa/dri_platform.h"
#include "src/kernel/include/ciuki/abi.h"
#include <xf86drm.h>
static uint32_t vblank_sequence;
static unsigned vblank_queries,vblank_waits,vblank_calls;
static int vblank_failure;
static int test_vblank(void *opaque,struct ciuki_drm_wait_vblank *w) {
    (void)opaque;
    vblank_calls++;
    if(vblank_failure) return vblank_failure;
    if(w->type & (DRM_VBLANK_SIGNAL|DRM_VBLANK_EVENT|DRM_VBLANK_SECONDARY)) return -22;
    int relative=(w->type & DRM_VBLANK_RELATIVE)!=0;
    uint32_t target=w->sequence;
    if(relative && !target) vblank_queries++;
    else {
        vblank_waits++;
        if(relative) vblank_sequence+=target;
        else if((int32_t)(target-vblank_sequence)>0) vblank_sequence=target;
    }
    w->type&=~(uint32_t)DRM_VBLANK_RELATIVE; w->sequence=vblank_sequence;
    w->tval_sec=vblank_sequence/60u; w->tval_usec=vblank_sequence%60u*16666u;
    return 0;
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
    vblank_sequence=0xfffffffeu;vblank_failure=0;
    assert(!drmWaitVBlank(fd,&v) && v.reply.sequence==0xfffffffeu);
    /* libdrm: the reply type has RELATIVE cleared; the timestamps come back. */
    assert(!(v.reply.type & DRM_VBLANK_RELATIVE) && v.reply.tval_sec==(long)(0xfffffffeu/60u));
    v.request.type=DRM_VBLANK_RELATIVE;v.request.sequence=3;
    assert(!drmWaitVBlank(fd,&v) && v.reply.sequence==1);
    /* The kernel validates the type bits (one CRTC, no signals): the bridge
     * forwards the libdrm request and returns the kernel's answer. */
    unsigned calls=vblank_calls;
    v.request.type=DRM_VBLANK_RELATIVE|DRM_VBLANK_SECONDARY;v.request.sequence=0;
    assert(drmWaitVBlank(fd,&v)==-22 && vblank_calls==calls+1);
    v.request.type=DRM_VBLANK_RELATIVE|DRM_VBLANK_SIGNAL;
    assert(drmWaitVBlank(fd,&v)==-22 && vblank_calls==calls+2 && dev.vblank_error==-22);
    /* Capability contexts and families without the hook: local refusals. */
    calls=vblank_calls;
    d.read_only=1;v.request.type=DRM_VBLANK_RELATIVE;
    assert(drmWaitVBlank(fd,&v)==-95);
    d.read_only=0;d.wait_vblank=0;
    assert(drmWaitVBlank(fd,&v)==-95 && drmWaitVBlank(fd,0)==-22 && vblank_calls==calls);
    /* fx-legacydrm round 5: the kernel's 3 s bound (-EBUSY) breaks the
     * device's vblank for good: no later call reaches the kernel, and the
     * timed-out wait is not recorded as the swap's error. */
    d.wait_vblank=test_vblank;dev.vblank_error=0;vblank_failure=-16;
    v.request.type=DRM_VBLANK_ABSOLUTE;v.request.sequence=5;
    assert(drmWaitVBlank(fd,&v)==-16 && dev.vblank_broken && !dev.vblank_error && vblank_calls==calls+1);
    vblank_failure=0;v.request.type=DRM_VBLANK_RELATIVE;v.request.sequence=0;
    assert(drmWaitVBlank(fd,&v)==-95 && vblank_calls==calls+1);
    cm_dri_close(fd);assert(drmWaitVBlank(fd,&v)==-19);
    puts("PASS libdrm drmWaitVBlank bridge: one CIUKI_DRM_WAIT_VBLANK hook, kernel answers forwarded, local refusals, 3 s timeout fallback");
}
/* A context whose screen has no interrupt (IRQ_NR 0) or whose display has
 * no wait hook never offers swap control (upstream VBLANK_FLAG_NO_IRQ). */
static void test_mesa_no_swap_control(struct cm_context *c,int swap) {
    unsigned calls=vblank_calls;
    assert(!cm_swap_control(c) && cm_set_swap_interval(c,1)==-95 && cm_wait_swap(c)==-95);
    assert((!swap || !cm_swap(c)) && vblank_calls==calls);
}
static void test_mesa_swap_control(struct cm_context *c) {
    vblank_failure=0;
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
/* Last: the kernel's 3 s bound. The frame still swaps (0), swap control is
 * withdrawn, and later swaps on the interval drawable make no kernel call. */
static void test_mesa_swap_timeout(struct cm_context *c) {
    vblank_failure=0;
    assert(cm_swap_control(c) && !cm_set_swap_interval(c,1));
    unsigned calls=vblank_calls;
    vblank_failure=-16;
    assert(!cm_swap(c) && vblank_calls>calls);
    vblank_failure=0;calls=vblank_calls;
    assert(!cm_swap_control(c) && cm_set_swap_interval(c,1)==-95 && cm_wait_swap(c)==-95);
    assert(!cm_swap(c) && !cm_swap(c) && vblank_calls==calls);
    puts("PASS Mesa swap-control kernel timeout: frame swapped, control withdrawn, no further waits");
}
