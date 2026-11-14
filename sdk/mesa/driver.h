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
};
extern const struct cm_driver *const cm_drivers[];
int cm_option_set(void *,const char *,int);
#endif
