/* SPDX-License-Identifier: GPL-2.0-only
 * A GPU's VID inputs do not identify the host CPU's regulator. Use the
 * original hwmon-vid unknown-VRM path, not x86 CPU/MSR auto-detection.
 * Board-specific original drivers may still supply an explicit VRM code.
 */
#include "ciuki_nouveau_linux.h"
#undef CONFIG_X86
