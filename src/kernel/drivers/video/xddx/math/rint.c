/* rint of every DDX port: newlib 4.5.0.20241231 fdlibm s_rint.c
 * (third_party/newlib-xddx-math, unchanged) under the private name
 * xddx_rint, which xddx_dix.h maps rint to (GTF in monitor.c). One libm for
 * every DDX (fx-xddxinteg round 2, lead decision). Its TWO52 additions run
 * on the shared soft-float runtime on the kernel target (round to nearest,
 * ties to even, the X server's default FPU mode); the host models compare
 * it with the host's nearbyint.
 *
 * fdlibm re-inserts the sign with (sx<<31) for sx 0 or 1, a signed shift into
 * bit 31 that C17 leaves undefined. Clang emits it as a plain shl (no nsw
 * flag), and the GCC manual documents signed '<<' as defined for this case
 * while -fsanitize=shift still reports it. The function is therefore exempt
 * from UBSan's shift-base check only, in host builds with sanitizers; no
 * upstream byte changes. SPDX-License-Identifier: MIT */
#define rint xddx_rint
#ifdef __clang__
#pragma clang attribute push (__attribute__((no_sanitize("shift-base"))), apply_to = function)
#endif
#include "../../../../../../third_party/newlib-xddx-math/upstream/newlib/libm/common/s_rint.c"
#ifdef __clang__
#pragma clang attribute pop
#endif
