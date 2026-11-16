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

`generate.py` owns reproducible VBE views, default modes and inventory
verification. Each family recipe uses `build.py` to localize X symbols in
its combined object. Pristine server sources are imported once under
`third_party/xorg-server-headers/`; its `ciuki/generate.py` owns the standard
VGA function/constant compilation view. No chip register recipes belong here.
