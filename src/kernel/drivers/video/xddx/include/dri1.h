/* Shared DRI1 screen hooks over an authenticated kernel rendering owner.
 * No X socket, AGP mapping or direct userspace register access.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_XDDX_DRI1_H
#define CIUKI_XDDX_DRI1_H
#include <stdint.h>
#include "../../../../include/ciuki/ckm_export.h"   /* fx-kmod K2: CKM_EXPORT, any include path */
struct xddx_dri1_ops {
    int (*screen_init)(void *);
    int (*finish_screen_init)(void *);
    int (*resume)(void *);
    int (*close_screen)(void *);
};
struct xddx_dri1 {
    void *ctx;
    const struct xddx_dri1_ops *ops;
    uint32_t generation;
    unsigned state;
};
CKM_EXPORT int xddx_dri1_screen_init(struct xddx_dri1 *,void *,const struct xddx_dri1_ops *,uint32_t);
CKM_EXPORT int xddx_dri1_finish_screen_init(struct xddx_dri1 *);
CKM_EXPORT int xddx_dri1_resume(struct xddx_dri1 *,uint32_t generation);
CKM_EXPORT int xddx_dri1_close_screen(struct xddx_dri1 *);
#endif
