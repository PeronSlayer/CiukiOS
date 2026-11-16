# Generic VESA display driver: the X.Org VESA DDX port

Directive `fx-vesaddx` (2026-11-16). Driver method rule 3 of `AGENTS.md`: the
display driver of a graphics family is the complete upstream driver, ported
as a whole; CiukiOS writes only the platform glue and lists every change.
This document covers the generic driver, used for every adapter without a
qualified native mode driver, and the X server service layer it introduced
for all DDX ports.

## What is ported

| Upstream | Version | Where | Role |
| --- | --- | --- | --- |
| [xf86-video-vesa](https://xorg.freedesktop.org/releases/individual/driver/xf86-video-vesa-2.3.0.tar.bz2) | 2.3.0, archive SHA-256 `8ed85a0e…00d7a` | `third_party/xf86-video-vesa-2.3.0/upstream/` (the complete release) | The driver: probe, PreInit, ScreenInit, mode set, VT switch, palette, fonts, bank switch, DPMS, DGA table |
| [xorg-server](https://xorg.freedesktop.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2) VBE module | 1.7.7, archive SHA-256 `54c4d32b…926ff`, SHA-1 as in the [release announcement](https://lists.x.org/archives/xorg-announce/2010-May/001310.html) | `third_party/xorg-server-1.7.7-vbe/upstream/` (`vbe.c`, `vbeModes.c`) | Every VBE request the driver issues and the BIOS mode pool. The driver has no VBE code of its own: upstream moved it to this server module |
| xorg-server headers | 1.7.7 | `third_party/xorg-server-headers/upstream/` (`vbe.h`, `vbeModes.h`) | Vendored once for all DDX ports |

xorg-server 1.7.7 is the last release of the server series current when the
driver was released (January 2010). The upstream trees are byte for byte the
release content, with `SHA256SUMS`, `UPSTREAM.json` and `PATCHES.md` beside
each. The xorg-server archive was not among the staged sources; it was
downloaded from the X.Org release server and its checksums match the
announcement. It is kept in `build/downloads/fx-vesaddx/` of the worktree
(not tracked) and should be added to the staged batch.

## Structure

```
third_party/xf86-video-vesa-2.3.0/   upstream/, SHA256SUMS, UPSTREAM.json, PATCHES.md,
                                     ciuki/generate.py, ciuki/gen/vesa.{c,h}.inc
third_party/xorg-server-1.7.7-vbe/   upstream/ (module sources), PATCHES.md
third_party/xorg-server-headers/     upstream/ (headers), PATCHES.md
src/kernel/drivers/video/xddx/       shared X server service layer of all DDX ports
    include/xddx.h                   platform services a kernel broker lends
    include/xserver.h                the X server interface the drivers see
    server.inc                       the services
    generate.py, gen/                view generator; views of the server parts
src/kernel/drivers/video/vesa/       ddx.h (kernel boundary), ddx.c (lifecycle glue)
src/kernel/vm/biosvm.c               the kernel broker: firmware-video transaction
```

The kernel compiles one translation unit, `vesa/ddx.c`: the server interface,
the generated views of the pristine sources, the shared services, then the
driver's lifecycle glue. The views are the upstream text with `#include`
directives turned into comments and twelve listed replacements (floating
point to integers, three upstream memory errors, one undefined shift); the
generators fail when an upstream file or a view differs. No file under
`src/kernel` contains a VBE mode-setting request any more
(`test_vesa_ddx.py`).

### The shared layer (lead decision 2026-11-16 15:12)

All DDX ports use one implementation of the X server services at
`src/kernel/drivers/video/xddx/`. When this lane reached the decision the
Savage lane had a private vocabulary header and no shared directory yet, so
this lane created the layer with the services the VESA driver and the VBE
module call. It follows the Savage lane's style where the two overlap: one
header with the upstream names, static services in the driver's translation
unit, a services structure of callbacks returning negative errno, a first
error latch after which no hardware access is issued, integers instead of
floating point. What the Savage shims define differently (macros that discard
messages, a mode record without list links, a Savage-specific int10 record)
must be merged into this header by that lane; the report lists the points.

## Mapping of CiukiOS events to driver entry points

| CiukiOS event | Kernel entry | Driver entry points |
| --- | --- | --- |
| First mode change of a colour depth | any below | `VESAPciProbe`, `VESAPreInit` (VBE info, depths, PanelID or DDC, mode pool, validation) |
| Desktop mode set | `biosvm_video_switch[_timing]` | `VESAScreenInit` the first time (state save, mode set, viewport); then `VESASwitchMode` + `VESAAdjustFrame` |
| Application mode change (Win32 `ChangeDisplaySettings`, DirectDraw, DOS VBE mode) | `biosvm_video_switch`, `biosvm_video_fullscreen_begin/_timing` with a packed mode | `VESASwitchMode` within the depth; for another depth the server regenerates: `VESACloseScreen`, `VESAScreenInit` |
| Exclusive lease in a standard VGA mode | `biosvm_video_fullscreen_begin/_timing` | `VESALeaveVT`; the client's own INT 10h AH=00h follows |
| Return from a lease | `biosvm_video_fullscreen_end` | `VESAEnterVT` after a VT leave, `VESASwitchMode` or regeneration after a packed mode |
| Suspend, resume | `biosvm_video_power_state` | `VESALeaveVT`, `VESAEnterVT` |
| Monitor power | `biosvm_video_dpms` | `VESADisplayPowerManagementSet` |
| Indexed desktop palette | inside the desktop mode set | `VESALoadPalette` (after `VESASetMode` chose the DAC width) |
| Windowed frame buffer | `vesa_ddx_shadow_write` | ShadowFB, `VESAWindowWindowed`, `VESABankSwitch` |
| Recovery | reset callback, VGA text console | none: the driver forgets its screen and the next request is a fresh `VESAScreenInit` |

Display ownership, leases, quarantine, the recovery budget, deadlines and the
security model stay in `biosvm.c`, `display.c` and fbdev, unchanged. The
driver owns no device, lease or mapping.

## Decisions

1. **Screens.** An X screen has one depth. The glue keeps up to three screen
   configurations (depth, frame-buffer model, refresh policy), each the result
   of one `VESAPreInit`, and one of them initialized. A mode of another
   configuration regenerates as an X server does. The screen pixmap follows
   the mode size, so `VESASetMode` never needs `VBESetLogicalScanline`.
2. **First use.** The loader sets the boot mode before the kernel. PreInit and
   ScreenInit run at the first mode change, lease, DPMS or suspend, inside the
   existing firmware-video transaction, not at boot. A VGA lease or DPMS as
   the first event therefore sets the current desktop mode once more.
3. **Refresh.** The default request configures `Option "DefaultRefresh"` and
   `"NoDDC"`: the BIOS default refresh, as before. An explicit refresh is the
   screen's Modeline: the driver reads DDC, validates strictly, asks the BIOS
   for its clock (4F0Bh) and sets the mode with a CRTC block, retrying without
   it as upstream does. For a desktop request the kernel still refuses, before
   any mode set, a BIOS clock outside the EDID limits or more than 1 % from
   the request.
4. **Monitor section.** The CiukiOS display catalogue is the X monitor
   configuration. `display.c` admits each request before it reaches the
   driver; the driver's cached mode pool is not filtered a second time,
   because the catalogue can change after PreInit (ACPI `_DDC`).
   `xf86CheckModeForMonitor` therefore decides by size, and `xf86GTFMode`
   computes no timing (upstream's is floating point and only feeds that
   check).
5. **PanelID.** Without a DDC monitor the driver reads the VBE/FP PanelID
   (4F11h). Upstream derives sync ranges from the panel's CVT timing in
   floating point; the port records the size instead and `display.c` reports
   it as the panel's native size when it has neither EDID nor a panel source.
   It is information, not a bound.
6. **Display memory.** The driver sets every mode with D15 (memory preserved),
   as upstream and as fx-q3vbe. fbdev clears a desktop mode; `display.c` now
   clears a DOS guest's frame after mapping it.
7. **Real-mode memory.** The broker lends four pages: the VBE buffer of the
   initialized screen, the one of a PreInit in progress, and two for the saved
   state. A state of 8 KiB or more is not saved; upstream then restores by
   mode number. The previous limit was 16 KiB.
8. **Adapters outside the PCI match table.** Upstream matches PCI class
   030000h. A display function of another class, or no PCI display at all,
   gets an entity without PCI data, which `VESAMapVidMem` supports.
9. **Messages.** `xf86DrvMsg` lines go to the kernel log with the prefix
   `[vesa]`; verbose levels (the per-mode dump) are dropped.

## Behaviour that changes

- A lease in a VGA mode and a change of colour depth now pass through the
  state saved by ScreenInit (4F04h restore and a set of the saved mode) before
  the new mode: one more mode set than before on those paths.
- The return to the desktop is a mode set, not a 4F04h restore.
- In an indexed mode the DAC is switched to 8 bits when the BIOS reports a
  switchable DAC; `display_fullscreen_dac_bits()` reports the width.
- A BIOS without 4F04h no longer refuses a lease.
- A refused palette load no longer fails a desktop mode set.
- DPMS issues the set request only; an unsupported BIOS answers
  `-EOPNOTSUPP`, a refused state `-EIO`.

## Windowed (banked) frame buffers: state and plan

Lead decision 2026-11-16 15:50: adapters without a linear frame buffer
(Trident, Cirrus, early S3) are to work end to end. The driver side exists
and is tested: a windowed screen uses ShadowFB, `VESAWindowWindowed` and
`VESABankSwitch` (`vesa_ddx_shadow_write`, host model with windows A and B).
The system side is not written. The points below were read in the code on
2026-11-16; none is implemented.

| Layer | Today | Needed |
| --- | --- | --- |
| Loader `src/boot/ciukldr/video.inc` | `mode_validate` requires attribute bits 91h (linear) and `display_mode_copy` exports `linear=1` only; `video_select` sets the mode with D14 and reads the base at offset 40 | Accept a packed mode with attribute bits 11h and window A at A000h when no linear mode validates; export it with `linear=0`; set it without D14; draw the splash through 4F05h windows; pass the window geometry (granularity, size, window B) in the boot information (a new boot-info version) |
| Boot information `ciuki/boot_info.h` | `fb_phys`, `fb_pitch`, `fb_width`, one layout | A windowed marker and the window record; `tests/host/test_loader_model.py` and the x86emu loader test cover the selection |
| fbdev `src/kernel/drivers/fbdev.c` | `fbdev_mode_decode` requires 91h and a base of 1 MiB or more; `fbdev_change_commit` claims and maps the physical extent; `device.mapped` is the scanout | A shadow in RAM as `device.mapped` for a windowed mode (no MMIO lease), with dirty rows flushed through the driver; `fbdev_mode_decode` accepts the windowed layout |
| Flush | none | After each presenter operation, console line and `display_frame_complete`, copy the dirty rows with `vesa_ddx_shadow_write` inside a firmware-video transaction (`biosvm.c`: leases, aperture, one 4F05h per granularity step). Software drawing only: no family driver is bound on such an adapter |
| Desktop grant `src/kernel/proc/grants.c`, console `src/kernel/core/console.c` | The desktop and the console write the mapped scanout | They write the shadow; the flush above presents it. The console's panic path cannot enter the BIOS VM and stays invisible on a windowed adapter until the next flush |
| DOS full screen `display.c` `fullscreen_map` | Requires 91h and the desktop's physical aperture | Windowed DOS VBE modes keep their window presentation, or flush through the driver the same way |

Order: boot information and loader model first (host-testable with the
loader model and x86emu), then fbdev shadow and flush with a host model of
the window, then the grant and console paths, then QEMU with a VGA device
whose BIOS offers windowed modes only.

## Verification

Host gate `tests/host/test_vesa_ddx.py`: upstream integrity and current
views; `vesa_ddx_test.c`, the production unit against a VBE 3.0 BIOS, VGA
register and banked-window model, with every expected INT 10h and port
sequence written from the upstream source; `vesa_handoff_test.c` on the
production registry; the canonical i686 flags without FPU instructions;
the source rule. `tests/host/v86_test.c` runs the production `biosvm.c` with
the production driver against its BIOS model. Results and the hardware
confirmations that remain are in `docs/validation/fx-vesaddx.md`.
