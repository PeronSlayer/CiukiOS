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
};
extern const struct cm_driver *const cm_drivers[];
int cm_option_set(void *,const char *,int);
void *cm_device_staging(void *,size_t); /* the wire_control opaque; retained, not freed by the caller */
#endif
