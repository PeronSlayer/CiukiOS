/* Private native DRI1 declarations; no X client resources or provider.
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_DRI_H
#define XDDX_DRI_H
#include "xddx.h"
#include "xf86drm.h"
#include "GL/glxint.h"
#define _XF86DRI_SERVER_
#include "dri.h"
#include "sarea.h"
int *xddx_errno_location(void);
int xddx_dri1_available(void);
void xddx_dri1_reset(void);
int xddx_dri1_busy(void);
/* Native synchronous request passes use the whole upstream block/wakeup
 * callbacks to lend/reacquire the server hardware lock between requests. */
int xddx_dri1_resume(struct xddx *);
int xddx_dri1_pause(struct xddx *);
int xddx_dri1_recover_lock(struct xddx *);
int xddx_dri1_recover_unlock_ready(struct xddx *);
int xddx_dri1_recover_unlock(struct xddx *);
/* fx-chromerec Part 7 (review r4 finding 5): the nesting before a recovery
 * lock, and the rollback that releases only what that lock added. */
int xddx_dri1_lock_depth(struct xddx *);
int xddx_dri1_recover_rollback(struct xddx *, int depth);
void xddx_dri1_recover_abort_unlock(struct xddx *);
int xddx_dri1_return_begin(struct xddx *);
int xddx_dri1_return_lock(struct xddx *);
int xddx_dri1_return_commit(struct xddx *);
int xddx_dri1_return_abort(struct xddx *);
#endif
