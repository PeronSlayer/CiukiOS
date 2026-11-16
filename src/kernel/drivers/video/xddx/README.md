# xddx: the shared X server service layer of the DDX ports

Lead decision 2026-11-16 15:12: every ported X.Org driver (VESA, Savage and
the later families) uses this one CiukiOS implementation of the X server
services, never a private copy. Design: `docs/design/vesa-ddx-port.md`.

| File | Content |
| --- | --- |
| `include/xddx.h` | Platform services a kernel broker lends to a driver port: serialized INT 10h, real-mode pages, low-memory view, VGA ports, mappings, memory, log, monitor catalogue. `vm/biosvm.c` implements them inside its firmware-video transaction. |
| `include/xserver.h` | The X server interface as the drivers see it: types with the upstream field names, prototypes of every service. Integer only. |
| `server.inc` | The services: memory with per-screen ownership, messages, int10 transport with a first-error latch, port and bus access, configuration and options, monitor section, mode list (`xf86ValidateModes`, `xf86PruneDriverModes`), the registrations a `ScreenInit` makes (colormap, DPMS, shadow, DGA). No VBE call and no register programming. |
| `generate.py` | Renders compilation views of pristine upstream files (shared by the lanes) and owns the views of the vendored X server headers and of the VBE module in `gen/`. |
| `gen/` | Generated: `vbe.h.inc`, `vbeModes.h.inc`, `vbe.c.inc`, `vbeModes.c.inc` (xorg-server 1.7.7). Do not edit. |

A driver is compiled as one translation unit: `xserver.h`, the views of the
headers and sources it uses, then `server.inc`, then its own lifecycle glue
(`vesa/ddx.c` is the model). A lane that needs a service this layer lacks adds
its prototype to `xserver.h` and its implementation to `server.inc`.

Savage extends the canonical records and services in this same directory.
`services.c` supplies integer monitor timings and options; `vga_mode.c` runs
original vgaHWInit; `vgahw.c` retains generic VGA/fonts; `resources.c` handles
checked resource aliases; `dri1.c` supplies the authenticated lifecycle.
Their headers are in `include/`. `include/bios.h` defines a borrowed-lease
view of the canonical biosvm transport, not an independent VM endpoint.
See `docs/design/savage-ddx-port.md`. The service prefix used by VESA remains
compatible; checked MMIO callbacks are extensions for register-based DDXs.
