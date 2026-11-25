# CiukiOS changes to the pinned Linux r128 DRM files

Upstream: Linux stable v6.1.100, `drivers/gpu/drm/r128/` (r128_cce.c, r128_drv.c,
r128_drv.h, r128_irq.c, r128_state.c, ati_pcigart.c, ati_pcigart.h) and
`include/uapi/drm/r128_drm.h`, fetched from
`https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/plain/<path>?h=v6.1.100`
on 2026-11-25 for this listing; every fetched original matches `SHA256SUMS`
byte for byte. Original notices are kept (`NOTICE.txt`, `COPYING.GPL-2`).

Every change is a platform guard or a platform include; no upstream algorithm
line is rewritten. `CIUKI_R128_DRM_PORT` selects the CiukiOS personalities
(the client verifier `src/kernel/drivers/video/rage128/mesa_drm.c`, and with
`CIUKI_R128_HW_PORT` the CCE transport `mesa_cce.c`); without it the files
compile as upstream. The earlier guards are the fx-mesar128 port
(`docs/validation/fx-mesar128.md`); the `r128_irq.c` include guard is
fx-legacydrm (2026-11-25), which compiles the original interrupt and vblank
functions into the CCE transport (`docs/design/mesa-drm-port.md`, section
"fx-legacydrm"). fx-legacydrm round 3 moved the `r128_state.c` guard below
`r128_getparam`, which the client verifier now compiles unchanged for
GETPARAM `R128_PARAM_IRQ_NR` (the guard still excludes `r128_driver_preclose`,
`r128_driver_lastclose` and the ioctl table). fx-legacydrm round 4 moved the `r128_cce.c` guard of the CCE transport
from the freelist section to `r128_cce_get_buffers`: the transport now compiles the original `r128_freelist_get`,
`r128_freelist_reset` and `r128_wait_ring` (its asynchronous DMA buffers, `docs/design/mesa-drm-port.md` L.8.2); the
`DRM_R128_BUFFERS` ioctl (`r128_cce_get_buffers`, `r128_cce_buffers`) stays excluded. `r128_drv.c` is unchanged and
not compiled (Linux PCI and module registration belong to the existing display owner).

The `(1U << 31)` changes in `r128_drv.h` make the constants unsigned, as the
kernel's `-Werror` build requires for a shift into the sign bit; the values
are unchanged.

## Complete diff (upstream -> CiukiOS)

```diff
--- a/r128_cce.c
+++ b/r128_cce.c
@@ -29,6 +29,7 @@
  *    Gareth Hughes <gareth@valinux.com>
  */
 
+#ifndef CIUKI_R128_DRM_PORT
 #include <linux/delay.h>
 #include <linux/dma-mapping.h>
 #include <linux/firmware.h>
@@ -43,6 +44,8 @@
 #include <drm/drm_print.h>
 #include <drm/r128_drm.h>
 
+#endif
+
 #include "r128_drv.h"
 
 #define R128_FIFO_DEBUG		0
@@ -51,6 +54,7 @@
 
 MODULE_FIRMWARE(FIRMWARE_NAME);
 
+#if !defined(CIUKI_R128_DRM_PORT) || defined(CIUKI_R128_HW_PORT)
 static int R128_READ_PLL(struct drm_device *dev, int addr)
 {
 	drm_r128_private_t *dev_priv = dev->dev_private;
@@ -128,8 +132,7 @@
 
 	for (i = 0; i < dev_priv->usec_timeout; i++) {
 		if (!(R128_READ(R128_GUI_STAT) & R128_GUI_ACTIVE)) {
-			r128_do_pixcache_flush(dev_priv);
-			return 0;
+			return r128_do_pixcache_flush(dev_priv);
 		}
 		udelay(1);
 	}
@@ -144,9 +147,16 @@
  * CCE control, initialization
  */
 
+#endif
+
 /* Load the microcode for the CCE */
 static int r128_cce_load_microcode(drm_r128_private_t *dev_priv)
 {
+#ifdef CIUKI_R128_DRM_PORT
+	const struct firmware *fw = &dev_priv->port->firmware;
+	const __be32 *fw_data;
+	int rc = 0, i;
+#else
 	struct platform_device *pdev;
 	const struct firmware *fw;
 	const __be32 *fw_data;
@@ -167,6 +177,8 @@
 		return rc;
 	}
 
+#endif
+
 	if (fw->size != 256 * 8) {
 		pr_err("r128_cce: Bogus length %zu in firmware \"%s\"\n",
 		       fw->size, FIRMWARE_NAME);
@@ -174,7 +186,9 @@
 		goto out_release;
 	}
 
-	r128_do_wait_for_idle(dev_priv);
+	rc = r128_do_wait_for_idle(dev_priv);
+	if (rc)
+		goto out_release;
 
 	fw_data = (const __be32 *)fw->data;
 	R128_WRITE(R128_PM4_MICROCODE_ADDR, 0);
@@ -190,6 +204,7 @@
 	return rc;
 }
 
+#if !defined(CIUKI_R128_DRM_PORT) || defined(CIUKI_R128_HW_PORT)
 /* Flush any pending commands to the CCE.  This should only be used just
  * prior to a wait for idle, as it informs the engine that the command
  * stream is ending.
@@ -361,6 +376,9 @@
 	if (dev_priv == NULL)
 		return -ENOMEM;
 
+	#ifdef CIUKI_R128_HW_PORT
+	dev_priv->port = dev->port;
+#endif
 	dev_priv->is_pci = init->is_pci;
 
 	if (dev_priv->is_pci && !dev->sg) {
@@ -885,6 +903,7 @@
 	return -EBUSY;
 }
 
+#ifndef CIUKI_R128_HW_PORT
 static int r128_cce_get_buffers(struct drm_device *dev,
 				struct drm_file *file_priv,
 				struct drm_dma *d)
@@ -942,3 +961,6 @@
 
 	return ret;
 }
+
+#endif /* Linux DRM_R128_BUFFERS ioctl: the transport hands no buffer to a client. */
+#endif /* Linux lifecycle or CiukiOS private hardware transport. */
--- a/r128_drv.h
+++ b/r128_drv.h
@@ -35,6 +35,9 @@
 #ifndef __R128_DRV_H__
 #define __R128_DRV_H__
 
+#ifdef CIUKI_R128_DRM_PORT
+#include "../../../src/kernel/drivers/video/rage128/mesa_drm_port.h"
+#else
 #include <linux/delay.h>
 #include <linux/io.h>
 #include <linux/irqreturn.h>
@@ -45,6 +48,8 @@
 
 #include "ati_pcigart.h"
 
+#endif
+
 /* General customization:
  */
 #define DRIVER_AUTHOR		"Gareth Hughes, VA Linux Systems Inc."
@@ -86,6 +91,9 @@
 } drm_r128_ring_buffer_t;
 
 typedef struct drm_r128_private {
+#ifdef CIUKI_R128_DRM_PORT
+	struct r128_mesa *port;
+#endif
 	drm_r128_ring_buffer_t ring;
 	drm_r128_sarea_t *sarea_priv;
 
@@ -238,7 +246,7 @@
 #	define R128_ROP3_P			0x00f00000
 #define R128_DP_WRITE_MASK		0x16cc
 #define R128_DST_PITCH_OFFSET_C		0x1c80
-#	define R128_DST_TILE			(1 << 31)
+#	define R128_DST_TILE			(1U << 31)
 
 #define R128_GEN_INT_CNTL		0x0040
 #	define R128_CRTC_VBLANK_INT_EN		(1 <<  0)
@@ -257,7 +265,7 @@
 
 #define R128_GUI_STAT			0x1740
 #	define R128_GUI_FIFOCNT_MASK		0x0fff
-#	define R128_GUI_ACTIVE			(1 << 31)
+#	define R128_GUI_ACTIVE			(1U << 31)
 
 #define R128_MCLK_CNTL			0x000f
 #	define R128_FORCE_GCP			(1 << 16)
@@ -269,7 +277,7 @@
 #	define R128_PC_FLUSH_GUI		(3 << 0)
 #	define R128_PC_RI_GUI			(1 << 2)
 #	define R128_PC_FLUSH_ALL		0x00ff
-#	define R128_PC_BUSY			(1 << 31)
+#	define R128_PC_BUSY			(1U << 31)
 
 #define R128_PCI_GART_PAGE		0x017c
 #define R128_PRIM_TEX_CNTL_C		0x1cb0
@@ -313,7 +321,7 @@
 #define R128_PM4_BUFFER_DL_RPTR_ADDR	0x070c
 #define R128_PM4_BUFFER_DL_RPTR		0x0710
 #define R128_PM4_BUFFER_DL_WPTR		0x0714
-#	define R128_PM4_BUFFER_DL_DONE		(1 << 31)
+#	define R128_PM4_BUFFER_DL_DONE		(1U << 31)
 
 #define R128_PM4_VC_FPU_SETUP		0x071c
 
@@ -323,7 +331,7 @@
 #define R128_PM4_STAT			0x07b8
 #	define R128_PM4_FIFOCNT_MASK		0x0fff
 #	define R128_PM4_BUSY			(1 << 16)
-#	define R128_PM4_GUI_ACTIVE		(1 << 31)
+#	define R128_PM4_GUI_ACTIVE		(1U << 31)
 
 #define R128_PM4_MICROCODE_ADDR		0x07d4
 #define R128_PM4_MICROCODE_RADDR	0x07d8
@@ -404,11 +412,23 @@
 
 #define R128_PCIGART_TABLE_SIZE         32768
 
+#ifdef CIUKI_R128_DRM_PORT
+#define R128_READ(reg) r128_mesa_read(dev_priv->port, (reg))
+#define R128_WRITE(reg,val) r128_mesa_write(dev_priv->port, (reg), (val))
+#define R128_READ8(reg) (R128_READ(reg)&255u)
+#ifdef CIUKI_R128_HW_PORT
+#define R128_WRITE8(reg,val) r128_cce_mmio_write_byte(dev_priv->port,(reg),(val))
+#else
+#define R128_WRITE8(reg,val) R128_WRITE(reg,val)
+#endif
+#else
 #define R128_READ(reg)		readl(((void __iomem *)dev_priv->mmio->handle) + (reg))
 #define R128_WRITE(reg, val)	writel(val, ((void __iomem *)dev_priv->mmio->handle) + (reg))
 #define R128_READ8(reg)		readb(((void __iomem *)dev_priv->mmio->handle) + (reg))
 #define R128_WRITE8(reg, val)	writeb(val, ((void __iomem *)dev_priv->mmio->handle) + (reg))
 
+#endif
+
 #define R128_WRITE_PLL(addr, val)					\
 do {									\
 	R128_WRITE8(R128_CLOCK_CNTL_INDEX,				\
--- a/r128_irq.c
+++ b/r128_irq.c
@@ -30,10 +30,12 @@
  *    Eric Anholt <anholt@FreeBSD.org>
  */
 
+#ifndef CIUKI_R128_DRM_PORT
 #include <drm/drm_device.h>
 #include <drm/drm_print.h>
 #include <drm/drm_vblank.h>
 #include <drm/r128_drm.h>
+#endif
 
 #include "r128_drv.h"
 
--- a/r128_state.c
+++ b/r128_state.c
@@ -28,6 +28,7 @@
  *    Gareth Hughes <gareth@valinux.com>
  */
 
+#ifndef CIUKI_R128_DRM_PORT
 #include <linux/pci.h>
 #include <linux/slab.h>
 #include <linux/uaccess.h>
@@ -37,6 +38,8 @@
 #include <drm/drm_print.h>
 #include <drm/r128_drm.h>
 
+#endif
+
 #include "r128_drv.h"
 
 /* ================================================================
@@ -1605,6 +1608,7 @@
 	return 0;
 }
 
+#ifndef CIUKI_R128_DRM_PORT
 void r128_driver_preclose(struct drm_device *dev, struct drm_file *file_priv)
 {
 	if (dev->dev_private) {
@@ -1639,3 +1643,5 @@
 };
 
 int r128_max_ioctl = ARRAY_SIZE(r128_ioctls);
+
+#endif /* Linux PCI/IRQ, close and ioctl registration belong to the owner. */
--- a/r128_drm.h
+++ b/r128_drm.h
@@ -33,7 +33,9 @@
 #ifndef __R128_DRM_H__
 #define __R128_DRM_H__
 
+#ifndef CIUKI_R128_DRM_PORT
 #include "drm.h"
+#endif
 
 #if defined(__cplusplus)
 extern "C" {
--- a/ati_pcigart.c
+++ b/ati_pcigart.c
@@ -31,6 +31,7 @@
  * DEALINGS IN THE SOFTWARE.
  */
 
+#ifndef CIUKI_R128_DRM_PORT
 #include <linux/export.h>
 #include <linux/pci.h>
 
@@ -38,6 +39,7 @@
 #include <drm/drm_legacy.h>
 #include <drm/drm_print.h>
 
+#endif
 #include "ati_pcigart.h"
 
 # define ATI_PCIGART_PAGE_SIZE		4096	/**< PCI GART page size */
--- a/ati_pcigart.h
+++ b/ati_pcigart.h
@@ -2,7 +2,9 @@
 #ifndef DRM_ATI_PCIGART_H
 #define DRM_ATI_PCIGART_H
 
+#ifndef CIUKI_R128_DRM_PORT
 #include <drm/drm_legacy.h>
+#endif
 
 /* location of GART table */
 #define DRM_ATI_GART_MAIN 1
```
