# NVIDIA Riva 128 / NV03

The runtime 2D/mode/cursor owner uses the complete `riva_sources` closure of
X.Org xf86-video-nv 2.1.17 on the shared xddx layer. Only PCI `12d2:0018`
qualifies; NV04+ remains the independent nouveau/NVIDIA lane.

- `driver.c`: registry leases, small UC windows, durable attempt marker,
  native mode-provider transaction and firmware/DOS handoff.
- `engine.c`: CiukiOS rectangles/cursors, bounded NORMAL-page allocations,
  checked platform callbacks and sticky quarantine. No independent chip
  programming sequence or local copy of upstream tables remains.
- `build.py`: all eight upstream NV03 C units and the port wrapper. The
  canonical linker joins them to the one shared X server; the port exports
  only `riva_port_*` entry points.
- `nv3.h`: private kernel/test records; no userspace ABI.
- `third_party/xf86-video-nv-2.1.17/`: complete authenticated release-tag
  source, notices, compilation views and exhaustive patch record. The exact
  release archive comparison is still an admission gate; see UPSTREAM.json.

The supported depths follow upstream: indexed 8, RGB555 in 16-bit words and
XRGB8888 in 32-bit words. RGB565 and packed 24-bit storage are refused.
The boot scanout is retained; explicit application modes run the upstream
mode code. Native DOS 101h/103h use 8 bits; 111h/114h remain firmware paths
because their RGB565 format is not an NV03 depth. DDC2/E-DDC, DPMS, palette,
32x32 cursor and VT save/restore execute the DDX/shared server paths.
Hardware 3D remains truthfully `R3D_NOT_IMPLEMENTED`.

Design: [riva128-ddx-port.md](../../../../../docs/design/riva128-ddx-port.md).
Run `nice -n 19 python3 -B tests/host/test_riva_ddx.py` and
`nice -n 19 python3 -B tests/host/test_riva128.py`. The first compiles the
whole driver against the canonical server configuration, exercises the
register/EEPROM/pixel model, measures driver and server object sizes, and
audits i686 symbols/FPU instructions. The second runs production registry/marker/mode
and failure handling over that same upstream driver. These are host models,
not qualification of physical silicon. Normal test commands retain default
LeakSanitizer; the sandbox override and external reruns belong in the report.

The previous donor pin remains in `import.json` as historical provenance;
it is not the source selection of the current runtime.
