/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_MESA_DRIVER_H
#define CIUKI_MESA_DRIVER_H
#include "device.h"
struct cm_driver {
    uint32_t id;
    void *(*create)(const struct cm_display *,void *);
    void (*destroy)(void *);
    int (*make_current)(void *);
    int (*swap)(void *);
    int (*finish)(void *);
    void (*cost)(void *,struct cm_cost *);
    int (*wire_control)(void *,cm_exchange,unsigned,void *,size_t);
    int (*share)(void *,void *);
    /* Largest CIUKI_DRM_UPLOAD/READ record this family's kernel transfer
     * accepts (render3d_wire_valid allows at most 262144). */
    uint32_t transfer_bytes;
    /* q3vid: the device (the display.opaque of its contexts) was reopened on
     * a new lease (cm_device_follow): drop any fence or sequence numbers of
     * the old kernel device and make the next submission reload the
     * complete hardware state. Null when the family keeps none. */
    void (*rebound)(void *device);
    /* fx-d3dsav round 2: this family's kernel display provider loads the
     * device gamma ramp of a full-screen lease into the hardware colormap
     * (W32_DISPLAY_GAMMA with W32_DISPLAY_GAMMA_HARDWARE), so the GL
     * provider may present device gamma and WineD3D may offer
     * D3DCAPS2_FULLSCREENGAMMA (opengl32 gl_caps_gamma). 0: no such path. */
    uint32_t lease_gamma;
};
extern const struct cm_driver *const cm_drivers[];
int cm_option_set(void *,const char *,int);
void *cm_device_staging(void *,size_t); /* the wire_control opaque; retained, not freed by the caller */
#endif
