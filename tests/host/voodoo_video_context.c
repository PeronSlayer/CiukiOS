/* SPDX-License-Identifier: GPL-2.0-only
 * Invoke the actual per-chip init adapter with its original types. */
#define FX_DLL_DEFINITION 1
#include <3dfx.h>
#include <fxdll.h>
#include <glide.h>
#include "fxglide.h"
#include "../../sdk/voodoo/glide/glue_internal.h"
#include <assert.h>
#include <string.h>
struct _GlideRoot_s _GlideRoot;

int test_video_counts(unsigned resolution, unsigned rate, const struct cm_voodoo_timing *input,
                       unsigned ncol, unsigned naux)
{
    sst1VideoTimingStruct t = {0};
    if (input) {
        t.hSyncOn=input->hsync_on; t.hSyncOff=input->hsync_off;
        t.vSyncOn=input->vsync_on; t.vSyncOff=input->vsync_off;
        t.hBackPorch=input->hback; t.vBackPorch=input->vback;
        t.xDimension=input->width; t.yDimension=input->height;
        t.memOffset=input->mem_offset; t.vFifoThreshold=input->vfifo;
        t.video16BPPIsOK=input->ok16; t.video24BPPIsOK=input->ok24;
        memcpy(&t.clkFreq16bpp, &input->clock16_bits, 4);
        memcpy(&t.clkFreq24bpp, &input->clock24_bits, 4);
#ifdef CIUKI_GLIDE_SST1
        t.tilesInX_Over2=input->tiles_x_over2;
        t.memFifoEntries_1MB=input->memfifo[0]; t.memFifoEntries_2MB=input->memfifo[1];
        t.memFifoEntries_4MB=input->memfifo[2];
#else
        t.tilesInX=input->tiles_x; t.refreshRate=input->refresh; t.miscCtrl=input->misc;
#endif
    }
#ifdef CIUKI_GLIDE_SST1
    int width=0, height=0, stride=0;
    int ok = initSetVideo(0, resolution, rate, 0, 0, ncol, naux, &width, &height, &stride, input ? &t : NULL);
    if (ok) {
        const struct cm_voodoo_info *i=cm_voodoo_glide_info();
        assert(width==(int)i->width && height==(int)i->height && stride==1024);
    }
    return ok;
#else
    return sst1InitVideoBuffers((void *)cm_voodoo_glide_window(), resolution, rate, ncol, naux,
                                input ? &t : NULL, 0);
#endif
}
int test_video(unsigned resolution, unsigned rate, const struct cm_voodoo_timing *input)
{
    return test_video_counts(resolution,rate,input,2,1);
}
#ifndef CIUKI_GLIDE_SST1
int test_pair_identity(void)
{
    assert(sst1InitNumBoardsInSystem()==2);
    FxU32 *master=sst1InitMapBoard(0),*slave=sst1InitMapBoard(1);
    assert(master && slave && master!=slave && !sst1InitMapBoard(2));
    sst1DeviceInfoStruct info={0};
    assert(sst1InitGetDeviceInfo(slave,&info) && info.sliDetected && info.sliPaired);
    assert(info.numberTmus==2 && info.fbiMemSize==4);
    return 1;
}
int test_pair_video(void)
{
    return sst1InitVideoBuffers(sst1InitMapBoard(1),7,0,2,1,NULL,0);
}
int test_pair_ready(void) { return sst1InitSli(sst1InitMapBoard(0),sst1InitMapBoard(1)); }
void test_monitors(unsigned master, unsigned slave)
{
    sst1DeviceInfoStruct info={0};
    assert(sst1InitGetDeviceInfo(sst1InitMapBoard(0),&info) && info.monitorDetected==master);
    if (sst1InitMapBoard(1)) assert(sst1InitGetDeviceInfo(sst1InitMapBoard(1),&info) && info.monitorDetected==slave);
}
int test_buffers(unsigned ncol,unsigned naux)
{
    return sst1InitAllocBuffers((void *)cm_voodoo_glide_window(),ncol,naux);
}
int test_buffers_invalid_base(void)
{
    return sst1InitAllocBuffers((void *)(uintptr_t)0x1234,2,1);
}
#endif
