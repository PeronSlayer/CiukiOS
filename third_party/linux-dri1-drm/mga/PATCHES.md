# Linux v6.1.100 `drivers/gpu/drm/mga`: every change to the upstream files

Upstream: Linux stable v6.1.100, `drivers/gpu/drm/mga` and `include/uapi/drm/mga_drm.h`
(<https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/mga?h=v6.1.100>).
`SHA256SUMS` records the original bytes; the originals in the lead's f7-sources cache
(`build/downloads/f7-sources/linux-6.1-mga`, `linux-6.1-drm/drivers/gpu/drm/mga`) match all seven
hashes (checked 2026-11-25, fx-legacydrm round 2).

Every change is a `CIUKI_MGA_DRM_PORT` preprocessor guard or an unsigned-constant fix that the
CiukiOS kernel flags (`-Werror`, shifts into the sign bit) require. No logic of the module is
changed. The Linux personality (register access, wait queues, atomics, the shared DRI1 interrupt
core) is `src/kernel/drivers/video/matrox/mesa_drm_port.h`; the verifier and the device instance
are `src/kernel/drivers/video/matrox/mesa_drm.c` (design: `docs/design/mesa-drm-port.md`,
sections L.3 and L.6).

| File | Changed | Change |
| --- | --- | --- |
| `mga_irq.c` | no | compiled unmodified since fx-legacydrm round 2 (2026-11-25) |
| `mga_drv.c` | no | Linux PCI/module registration: vendored, not compiled |
| `mga_drm.h` | yes | `drm.h` include guarded; `__struct_group` fallback for the copied UAPI |
| `mga_drv.h` | yes | Linux includes guarded (the port header instead); `port` member of `drm_mga_private_t`; `MGA_READ/WRITE` through the port; `DMAREG(reg3) << 24`, `MGA_CLIPDIS` and `MGA_MAP1_ENABLE` as unsigned |
| `mga_dma.c` | yes | `linux/delay.h` guarded; bootstrap, init/cleanup and the Linux lifecycle guarded (the owner's). Round 6 (fx-legacydrm, 2026-11-25): the freelist section (`mga_freelist_init/cleanup/get/put`) has its own guard, compiled when `CIUKI_MGA_DRM_FREELIST` is defined: the retained primary DMA unit `src/kernel/drivers/video/matrox/mesa_dma.c` compiles the primary stream and the freelist over the real MMIO (design L.12.2); the verifier unit still excludes it |
| `mga_state.c` | yes | the Linux ioctl table guarded (the owner dispatches the copied protocol). Round 2: `mga_getparam`, `mga_set_fence` and `mga_wait_fence` compiled (the guard moved below them) |
| `mga_warp.c` | yes | Linux firmware/module includes guarded (the port supplies `request_ihex_firmware`) |

## Complete diff against the originals

Generated with `diff -u <original> <vendored>` for each changed file (2026-11-25).

```diff
--- a/mga_drm.h
+++ b/mga_drm.h
@@ -35,7 +35,12 @@
 #ifndef __MGA_DRM_H__
 #define __MGA_DRM_H__
 
+#ifndef CIUKI_MGA_DRM_PORT
 #include "drm.h"
+#endif
+#ifndef __struct_group
+#define __struct_group(tag,name,attrs,...) union { struct { __VA_ARGS__ }; struct { __VA_ARGS__ } name; }
+#endif
 
 #if defined(__cplusplus)
 extern "C" {
--- a/mga_drv.h
+++ b/mga_drv.h
@@ -31,6 +31,9 @@
 #ifndef __MGA_DRV_H__
 #define __MGA_DRV_H__
 
+#ifdef CIUKI_MGA_DRM_PORT
+#include "../../../src/kernel/drivers/video/matrox/mesa_drm_port.h"
+#else
 #include <linux/irqreturn.h>
 #include <linux/pci.h>
 #include <linux/slab.h>
@@ -44,6 +47,8 @@
 #include <drm/drm_vblank.h>
 #include <drm/mga_drm.h>
 
+#endif
+
 /* General customization:
  */
 
@@ -89,6 +94,9 @@
 
 typedef struct drm_mga_private {
 	drm_mga_primary_buffer_t prim;
+#ifdef CIUKI_MGA_DRM_PORT
+    struct mga_mesa_drm *port;
+#endif
 	drm_mga_sarea_t *sarea_priv;
 
 	drm_mga_freelist_t *head;
@@ -210,6 +218,12 @@
 
 #define mga_flush_write_combine()	wmb()
 
+#ifdef CIUKI_MGA_DRM_PORT
+#define MGA_READ8(reg) ((u8)mga_port_read(dev_priv->port,(reg)))
+#define MGA_READ(reg) mga_port_read(dev_priv->port,(reg))
+#define MGA_WRITE8(reg,val) mga_port_write(dev_priv->port,(reg),(val))
+#define MGA_WRITE(reg,val) mga_port_write(dev_priv->port,(reg),(val))
+#else
 #define MGA_READ8(reg) \
 	readb(((void __iomem *)dev_priv->mmio->handle) + (reg))
 #define MGA_READ(reg) \
@@ -219,6 +233,8 @@
 #define MGA_WRITE(reg, val) \
 	writel(val, ((void __iomem *)dev_priv->mmio->handle) + (reg))
 
+#endif
+
 #define DWGREG0		0x1c00
 #define DWGREG0_END	0x1dff
 #define DWGREG1		0x2c00
@@ -340,7 +356,7 @@
 	DMA_WRITE(0, ((DMAREG(reg0) << 0) |				\
 		      (DMAREG(reg1) << 8) |				\
 		      (DMAREG(reg2) << 16) |				\
-		      (DMAREG(reg3) << 24)));				\
+		      ((u32)DMAREG(reg3) << 24)));				\
 	DMA_WRITE(1, val0);						\
 	DMA_WRITE(2, val1);						\
 	DMA_WRITE(3, val2);						\
@@ -449,7 +465,7 @@
 #	define MGA_BLTMOD_BU24RGB		(15 << 25)
 #	define MGA_PATTERN			(1 << 29)
 #	define MGA_TRANSC			(1 << 30)
-#	define MGA_CLIPDIS			(1 << 31)
+#	define MGA_CLIPDIS			(1u << 31)
 #define MGA_DWGSYNC			0x2c4c
 
 #define MGA_FCOL			0x1c24
@@ -517,7 +533,7 @@
 #define MGA_TEXCTL2			0x2c3c
 #	define MGA_DUALTEX			(1 << 7)
 #	define MGA_G400_TC2_MAGIC		(1 << 15)
-#	define MGA_MAP1_ENABLE			(1 << 31)
+#	define MGA_MAP1_ENABLE			(1u << 31)
 #define MGA_TEXFILTER			0x2c58
 #define MGA_TEXHEIGHT			0x2c2c
 #define MGA_TEXORG			0x2c24
--- a/mga_dma.c
+++ b/mga_dma.c
@@ -35,7 +35,9 @@
  * \author Gareth Hughes <gareth@valinux.com>
  */
 
+#ifndef CIUKI_MGA_DRM_PORT
 #include <linux/delay.h>
+#endif
 
 #include "mga_drv.h"
 
@@ -212,6 +214,7 @@
 	DRM_DEBUG("done.\n");
 }
 
+#if !defined(CIUKI_MGA_DRM_PORT) || defined(CIUKI_MGA_DRM_FREELIST)
 /* ================================================================
  * Freelist management
  */
@@ -382,7 +385,9 @@
 
 	return 0;
 }
+#endif
 
+#ifndef CIUKI_MGA_DRM_PORT
 /* ================================================================
  * DMA initialization, cleanup
  */
@@ -1166,3 +1171,5 @@
 	drm_mga_private_t *dev_priv = dev->dev_private;
 	return mga_do_wait_for_idle(dev_priv);
 }
+
+#endif /* Linux PCI/AGP/DRM lifecycle belongs to the existing owner. */
--- a/mga_state.c
+++ b/mga_state.c
@@ -1080,6 +1080,7 @@
 	return 0;
 }
 
+#ifndef CIUKI_MGA_DRM_PORT
 const struct drm_ioctl_desc mga_ioctls[] = {
 	DRM_IOCTL_DEF_DRV(MGA_INIT, mga_dma_init, DRM_AUTH|DRM_MASTER|DRM_ROOT_ONLY),
 	DRM_IOCTL_DEF_DRV(MGA_FLUSH, mga_dma_flush, DRM_AUTH),
@@ -1097,3 +1098,5 @@
 };
 
 int mga_max_ioctl = ARRAY_SIZE(mga_ioctls);
+
+#endif /* Linux ioctl table: the CiukiOS owner dispatches the copied protocol. */
--- a/mga_warp.c
+++ b/mga_warp.c
@@ -27,10 +27,12 @@
  *    Gareth Hughes <gareth@valinux.com>
  */
 
+#ifndef CIUKI_MGA_DRM_PORT
 #include <linux/firmware.h>
 #include <linux/ihex.h>
 #include <linux/module.h>
 #include <linux/platform_device.h>
+#endif
 
 #include "mga_drv.h"
 
```
