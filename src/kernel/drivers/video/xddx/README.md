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

`dri.c` keeps `DRIScreenInit`'s refusal and supplies the DRI1 module's
other entry points as xorg-server 1.7.7 behaves without a DRI1 screen
private: context 0, no SAREA, lock/unlock/close without effect, and the
GLX `GlxSetVisualConfigs` compatibility stub. `DRIFinishScreenInit` and
`DRIGetDeviceInfo` dereference the private unchecked upstream. Here they
latch the `dri1_screen_absent` fault and return FALSE without writing any
output (deviation, f7-family-radeon-r300.md 21.21). `xf86LoaderCheckSymbol`
still reports GLX and the DRM library absent.

`server.c` keeps 1.7.7's ramdac screen record (`struct xddx_ramdac`) for
the platform sprite: `xddx_cursor_set` is `xf86CursorSetCursor` with a
retained CurrentCursor, `xf86ForceHWCursor` replays it as upstream, and the
optional `sprite` service is told when the platform must draw the cursor.
`xddx_leave` runs LeaveVT on its own fault record (`fault_hold`), so a
LeaveVT failure after an earlier quiesce fault keeps the VT.
`xddx_unbound_symbol` is the bounded outcome of a reference the 1.7.7
`RTLD_LAZY` loader would leave unbound (f7-family-radeon-r300.md 21.22).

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
The native extension registry retains its dispatch callbacks. Audited providers
explicitly enable bounded copied requests/replies for live client identities;
other registered extensions stay undispatchable. Native window lookup checks
that identity and namespace. `glx.c` stages DDX templates and binds actual
screen visuals. Borrowed windows retain a client lifetime generation, so a
recycled client slot cannot inherit them. New resource IDs cannot collide with
registered borrowed window IDs. The GLX binding checks unique IDs, masks,
depths, class and generation.
This supplies private frontend services, not an X socket or GPU lease.
The complete pinned historical `dri.c`, `xf86dri.c` and `drimodule.c` units
have a host/target-object port in `../historical/dri_server.py`, with these
shared services, a generation-bound loader and a labelled host DRM model.
Lock failure never steals a drawable lock; both wait bounds are explicit.
The historical provider remains outside production: actual DDX/DRM owner,
desktop window/clip/visual binding and D5/teardown remain open.
See [the historical design](../../../../../docs/design/gpu-historical-ports.md).

The optional native historical provider now has real namespaced DRM imports
on the shared DRI1 DMA device (`historical/dri_backend.c`, `drm/dri1_server.c`),
tested with both original family swap methods. Those units remain admission
holds. The production shared server honors their explicit drain/detach hooks
before extension/screen/generation/allocator teardown. GPU resource types
may install a pre-unlink guard; refusal retains resource and client identity
for retry. A frontend must retain its ClientRec/windows/clips while
`xddx_client_closing` is true. Request handlers can borrow the actual active
client from `xddx_extension_client`; only the kernel transport can translate
it to process/file authority. Allocation scopes are restored after dispatch.
These services do not install a family provider or grant a hardware lease.

`xvmc.c` compiles the complete 1.7.7 XvMC DDX bridge and extension on that
same DIX resource database and copied dispatcher. Its explicit native owner
binding checks the display generation and retirement proof. Registered XVideo
ports borrow existing DDX data. Context/surface/subpicture resources retain
the original child reference counts, with native reservations before GPU
allocation and checked reply/CloseScreen rollback. A bound screen prevents
allocator/configuration disposal until it closes and unbinds. This common
service has independent host evidence; the VIA DRI1/decoder frontend is still
unconnected and no raw client MMIO mapping is enabled. See shared PATCHES
MC1-MC3 and the OpenChrome design.
