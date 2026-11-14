/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_MESA_I810_PLATFORM_H
#define CIUKI_MESA_I810_PLATFORM_H
#include <xf86drm.h>
int cm_i810_map(int,drm_handle_t,drmSize,drmAddressPtr);
int cm_i810_command_none(int,unsigned long);
void cm_i810_texture(int,unsigned,unsigned);
void cm_i810_span(int,int);
#endif
