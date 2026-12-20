/* Isolated 2D suite supplies no 3D runtime; the separate 3D owner suite
 * links and exercises all production owner/marker/resource code. */
#include "../../src/kernel/drivers/video/tdfx/tdfx3d.h"
const struct render3d_backend *tdfx3d_backend(void) { return 0; }
int tdfx3d_owner_stop(struct tdfx_engine *e) { (void)e; return 0; }
unsigned tdfx3d_resets;
void tdfx3d_owner_reset(struct tdfx_engine *e) { (void)e; tdfx3d_resets++; }
void tdfx3d_owner_reset_complete(struct tdfx_engine *e,bool success) { (void)e; (void)success; }
int tdfx3d_owner_retire_marker(struct vfs *v) { (void)v; return 0; }
void tdfx3d_boot_diagnostic(struct tdfx_engine *e,struct vfs *v) { (void)e; (void)v; }
void tdfx3d_module_release(void) { }   /* the 3D owner's windows: tdfx3d_owner_test.c */
/* fx-kmod K2: the exit joins the 3D owner's qualification worker first, unconditionally (lane unbind). */
unsigned tdfx3d_joins;
int tdfx3d_probe_join(void) { tdfx3d_joins++; return 0; }
