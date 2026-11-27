/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 11: <linux/fb.h> for the i915 module is Linux v6.1.100's own
 * include/linux/fb.h (vendored unchanged, third_party/linux-i915-6.1.100),
 * after the family overlay. The shared layer's header of the same name is
 * its one-line stub (no fbdev for the other modules); build.py names the
 * vendored file (CIUKI_I915_LINUX_FB_H). */
#ifndef CIUKI_I915_LINUX_FB_WRAPPER_H
#define CIUKI_I915_LINUX_FB_WRAPPER_H
#include <ciuki_i915_overlay.h>
/* The layer's two conversion macros are include/uapi/linux/fb.h's own
 * (239-240), which the real header brings. */
#undef PICOS2KHZ
#undef KHZ2PICOS
#include CIUKI_I915_LINUX_FB_H
#endif
