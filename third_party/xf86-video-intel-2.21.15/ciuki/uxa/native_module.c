/* src/intel_module.c of xf86-video-intel 2.21.15 as the Xorg loader builds
 * every video driver module: xorg-server 1.7.7's generated xorg-server.h
 * defines XFree86LOADER for a loadable-module server, and the unit then
 * compiles its DriverRec (intel), the module's setup (intel_setup, which
 * hands that record to xf86AddDriver) and intelModuleData. The native
 * server has no module loader (xserver.c xf86AddDriver: the port runs the
 * DriverRec itself, server.c driver_probe), so the port reads the record
 * the setup would add; intel_uxa_driver is the only addition and the
 * upstream unit is included unchanged (fx-intelops round 4; listed in
 * third_party/xf86-video-intel-2.21.15/PATCHES.md).
 * SPDX-License-Identifier: MIT */
#define XFree86LOADER 1
#include "../../upstream/src/intel_module.c"

DriverPtr intel_uxa_driver(void);
DriverPtr intel_uxa_driver(void)
{
    return &intel;
}
