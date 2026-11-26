# Shared X server services for DDX ports

The canonical contract, profiles, provenance and extension rules are in
[the design](../../../../../docs/design/xddx.md). VESA, ViRGE and Savage
share `include/xddx_services.h`; native X records and reduced firmware X
records remain private to their compilation units. Platform headers coexist.

`xserver.c` / `server.c` implement the native profile. `include/xserver.h`
and `server.inc` supply the firmware vocabulary and VESA services. Savage
extends that vocabulary, using checked services, `xddx_crtc_mode` resolved
timings, standard VGA (`vga_mode.c`, `vgahw.c`), options (`services.c`),
resource ownership (`resources.c`) and DRI1 lifecycle (`dri1.c`).

`fbman.c` supplies qualified pinned offscreen areas
and framebuffer-cached mono patterns (`driver_offscreen`, false by default);
the i740 fixture qualifies the new path. Reservations share the linear
ledger, exclude visible rows, check the real mapping and end with the generation.
`i2c.c` compiles the complete pinned native I2C protocol; pin callbacks stay
in the upstream DDX. Screen eviction and
server destruction unlink bus/device registries before freeing their arenas.
Native ports explicitly opt in with the `driver_i2c` member of their
descriptor's `struct xddx_hooks` (`xddx_driver_i2c()` dispatches to it; one
server serves every port since fx-xddxinteg round 5) after qualifying pin
resources and any probes enabled by successful registration.

`ddc.c` compiles the pinned DDC1/DDC2/E-EDID readers, EDID interpreter and
printer and complete property module. `monitor.c` compiles the pinned EDID
mode policy and CVT/GTF timing algorithms with checked allocation. The full
module requires `xddx_driver_ddc()` after pin/retrace qualification;
existing ports keep the disabled default. Monitor policy and pending property
values commit together, with screen-owned allocations and bounded malformed-
data rejection. The firmware profile keeps its existing monitor path.

`generate.py` owns reproducible VBE/I2C/DDC views, default modes and inventory
verification. Each family recipe uses `build.py` to localize X symbols in
its combined object. Pristine server sources are imported once under
`third_party/xorg-server-headers/`; its `ciuki/generate.py` owns the standard
VGA function/constant compilation view. No chip register recipes belong here.


The kernel's native ports link ONE server (build.py server_sources/link_ports)
with default RENDER/PANORAMIX, not a server per card. combine() retains the
standalone composition for host gates. The Radeon source stage uses the same
inventory, private descriptor hooks and one newlib import. Cursor/RandR and
native damage/shadow records are owned by that server; source compilation
is separate from device/DRM admission. See docs/design/radeon-ddx-port.md.

`dix_resources.c` owns native client/type/resource lifetimes for historical
DRI. `dix_legacy.c` supplies separate old private indexes, borrowed windows
and bounded tree/block/wakeup dispatch; keyed DIX privates remain distinct.
Stopped-screen teardown deletes resources before closing extensions, and
callback reentry cannot close/destroy the server or free its allocator.
The complete pinned historical `dri.c` unit has a host/target-object port in
`../historical/dri_server.py`, with real shared DIX services and a labelled
host DRM model. It is held outside production; GLX visual registration,
the loader/protocol units, DDX/DRM owner binding and D5/teardown remain open.
See [the historical design](../../../../../docs/design/gpu-historical-ports.md).
