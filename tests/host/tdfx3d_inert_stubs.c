/* Isolated 2D suite supplies no 3D runtime; the separate 3D owner suite
 * links and exercises all production owner/marker/resource code. */
#include "../../src/kernel/drivers/video/tdfx/tdfx3d.h"
const struct render3d_backend *tdfx3d_backend(void) { return 0; }
int tdfx3d_owner_stop(struct tdfx_engine *e) { (void)e; return 0; }
int tdfx3d_owner_retire_marker(struct vfs *v) { (void)v; return 0; }
void tdfx3d_boot_diagnostic(struct tdfx_engine *e,struct vfs *v) { (void)e; (void)v; }
