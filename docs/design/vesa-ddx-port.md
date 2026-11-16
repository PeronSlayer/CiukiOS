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

## Windowed (banked) frame buffers

Lead decision 2026-11-16 15:50: adapters without a linear frame buffer are
to work end to end. A linear adapter keeps exactly its previous path: every
branch below is taken only for an inventory mode with `linear=0`, which the
loader exports only when no linear mode validates.

| Layer | What happens on a windowed adapter |
| --- | --- |
| Loader `src/boot/ciukldr/video.inc` | After the linear pass found no mode, a second pass validates packed modes by the windowed rule (attributes supported, graphics, VGA-compatible window; window A relocatable, readable and writable at A000h; windowed pitch and masks) and exports them with `linear=0`. The loader stays in text mode, as it did for such adapters. The boot information needs no new field: the window record comes from the driver's own 4F01h |
| Boot `src/kernel/core/init.c` | After input initialization `fbdev_windowed_start` picks the mode (largest frame up to 800x600, 16 bits before 8; above that the smallest), sets it through `biosvm_video_switch` (VESAScreenInit of a ShadowFB screen, no D14) and publishes the frame. Not in safe mode. A failure leaves the text console |
| fbdev `src/kernel/drivers/fbdev.c`, `fbdev_window.c` | `fb_device.windowed`; `mapped` and `phys` are a RAM shadow allocated once for the largest windowed mode. `fbdev_mode_decode` has the windowed layout rule; `fbdev_change_commit` maps no device window; the quiesce step revokes none. Presenter, console, desktop surfaces and DOS windows draw into the shadow unchanged (the desktop never maps the frame buffer itself) |
| Presentation | The task `display-window` runs about 30 times a second: `biosvm_video_window_sync` compares the shadow with the driver's copy of what the adapter shows (no lease and no firmware entry when equal) and writes the changed 256-byte blocks through `VESAWindowWindowed`/`VESABankSwitch`. After every mode set the whole frame is rewritten. A lease, a recovery or a mode change skips the round |
| Mode changes, VGA lease, DPMS, suspend | The same entries as on a linear adapter; a windowed mode is read back without D14 |
| Console `src/kernel/core/console.c` | Draws into the shadow; its revoke does not unmap kernel RAM |

Limits, each a deliberate boundary of this round:

- The loader still requires a VBE 2.0 controller (`vbe_minimum` in
  `platform.inc`, `video_select`): a VBE 1.2 BIOS is refused before disk
  discovery. Lowering it changes the refusal message, the loader model and
  the controller-string copy, which reads VBE 2.0 fields.
- A DOS program's packed VBE mode stays in its desktop window on a windowed
  adapter (`fullscreen_firmware` accepts linear modes only); standard VGA
  modes go full screen.
- A kernel panic text is drawn into the shadow and is not presented.
- Two copies of the frame exist (fbdev's shadow and the driver's ShadowFB).

## Verification

### Continuation: banked leases and emergency console

The lead's 16:08 decisions retain VBE 2.0 as the minimum. Research of
[VBE 3.0](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/vbe3.pdf),
pp. 30–39 and 46–47, and the pristine driver's `VESAWindowWindowed` and
`VESABankSwitch` confirms that a banked aperture addresses VRAM in
`WinGranularity` units, independently of `WinSize`; D14 is for linear mode
setting only. A leased banked mode therefore uses the same upstream window
procedure to write VRAM, including offscreen pages. The existing private
`display_lfb` result can describe its size and geometry with physical address
zero and `mapped=NULL`: DOS retains its RAM backing and cannot borrow device
PTEs. This preserves the DOS subsystem's physical VBE scanline, display-start
and palette pass-through. No SDK or userspace ABI changes are needed.

Panic cannot schedule the BIOS VM. Normal desktop transactions park the
upstream window at offset zero and publish its already mapped aperture only
after success. Panic uses that aperture directly for the complete text rows
that fit in the window. It performs no BIOS call, allocation or lock. The
descriptor is disarmed before any transaction and is unavailable during a
lease, suspend, recovery or firmware failure; serial panic evidence remains
available there. With a 64 KiB window and 1600-byte pitch it shows two text
rows at the top of the display, scrolling to the latest panic lines.

These are CiukiOS broker decisions, not claims that the VBE standard or the
Windows 98 Resource Kit prescribes a panic implementation. The Resource Kit
chapter 30 (`build/rskt/wrkc30_3.htm`, read-only owner copy) distinguishes the
BIOS-selected primary VGA from secondary GUI displays; this fallback continues
to use only the primary adapter. It adds no secondary-controller policy.

Host gate `tests/host/test_vesa_ddx.py`: upstream integrity and current
views; `vesa_ddx_test.c`, the production unit against a VBE 3.0 BIOS, VGA
register and banked-window model, with every expected INT 10h and port
sequence written from the upstream source; `vesa_handoff_test.c` on the
production registry; the canonical i686 flags without FPU instructions;
the source rule; `fbdev_windowed_test.c`, the production fbdev on a windowed
adapter. `tests/host/v86_test.c` runs the production `biosvm.c` with the
production driver against its BIOS model, including the window sync. The
assembled loader's windowed validation runs under x86emu
(`test_edid.py --loader`), its rule is mirrored in the loader model. Results and the hardware
confirmations that remain are in `docs/validation/fx-vesaddx.md`.
