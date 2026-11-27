/* Shared standard VGA owner, including retained font planes. SPDX-License-Identifier: MIT */
#ifndef CIUKI_XDDX_VGAHW_H
#define CIUKI_XDDX_VGAHW_H
#include "services.h"
#include "../../../../include/ciuki/ckm_export.h"   /* fx-kmod K2: CKM_EXPORT, any include path */
#include "../../../../vm/vga_hardware.h"
struct xddx_vgahw {
    struct vga_hardware_bus bus;
    cvga_state saved;
    bool fonts;
};
CKM_EXPORT int xddx_vga_save(struct xddx_vgahw *,struct xddx_vga *,unsigned);
CKM_EXPORT int xddx_vga_restore(struct xddx_vgahw *,const struct xddx_vga *,unsigned);
CKM_EXPORT int xddx_vga_protect(struct xddx_vgahw *,bool);
#endif
