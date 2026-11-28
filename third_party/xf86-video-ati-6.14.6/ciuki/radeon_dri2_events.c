/* DRI2 version-3 event handlers of the native KMS composition.
 * SPDX-License-Identifier: MIT
 *
 * xorg-server 1.7.7 (the pinned server) implements DRI2 version 3
 * (hw/xfree86/dri2/dri2.h:74 DRI2INFOREC_VERSION 3: buffers and CopyRegion,
 * no ScheduleSwap/GetMSC/ScheduleWaitMSC) and ships no include/list.h. ATI
 * 6.14.6 therefore compiles its DRI2 scheduler out (radeon_dri2.c:60-62
 * USE_DRI2_SCHEDULING needs DRI2INFOREC_VERSION >= 4 && HAVE_LIST_H;
 * configure.ac:236-247), including radeon_dri2_frame_event_handler and
 * radeon_dri2_flip_event_handler (radeon_dri2.c:503-1307). drmmode_display.c
 * still names both from its vblank/flip callbacks (:1437-1478). Those run
 * only for DRM_EVENT_VBLANK / DRM_EVENT_FLIP_COMPLETE on the DDX's own DRM
 * file, which only that scheduler requests (DRM_VBLANK_EVENT at
 * radeon_dri2.c:990, 1010, 1208, 1245; radeon_do_pageflip's one caller at
 * :671). The 1.7.7 loader opens the module RTLD_LAZY
 * (hw/xfree86/loader/dlloader.c:136-142): the two references stay unbound
 * and are never called on that server.
 *
 * The native composition is linked statically, so the references bind to
 * the definitions below, the RTLD_LAZY outcome of a first call: the server's
 * use of the device ends (xddx_unbound_symbol latches its fault). event_data
 * belongs to the scheduler that does not exist here and is never touched.
 * tests/host/test_radeon_ddx.py proves the composition requests neither
 * event (f7-family-radeon-r300.md 21.22). */
#include "config.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#include "xddx.h"
#include "radeon.h"
#include "radeon_dri2.h"

void radeon_dri2_frame_event_handler(unsigned int frame, unsigned int tv_sec,
                                     unsigned int tv_usec, void *event_data)
{
    (void)frame; (void)tv_sec; (void)tv_usec; (void)event_data;
    xddx_unbound_symbol("radeon_dri2_frame_event_handler");
}

void radeon_dri2_flip_event_handler(unsigned int frame, unsigned int tv_sec,
                                    unsigned int tv_usec, void *event_data)
{
    (void)frame; (void)tv_sec; (void)tv_usec; (void)event_data;
    xddx_unbound_symbol("radeon_dri2_flip_event_handler");
}
