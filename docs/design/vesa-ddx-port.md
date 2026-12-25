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
| [xorg-server](https://xorg.freedesktop.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2) VBE module | 1.7.7, archive SHA-256 `54c4d32b…926ff`, SHA-1 as in the [release announcement](https://lists.x.org/archives/xorg-announce/2010-May/001310.html) | `third_party/xorg-server-headers/src/` (`vbe.c`, `vbeModes.c`) | Every VBE request the driver issues and the BIOS mode pool. The driver has no VBE code of its own: upstream moved it to this server module |
| xorg-server headers | 1.7.7 | `third_party/xorg-server-headers/include/` (`vbe.h`, `vbeModes.h`) | Vendored once for all DDX ports |

xorg-server 1.7.7 is the last release of the server series current when the
driver was released (January 2010). The upstream trees are byte for byte the
release content, with `SHA256SUMS`, `UPSTREAM.json` and `PATCHES.md` beside
each. The shared server inventory is verified against the staged
xorg-server 1.7.7 release; original paths and hashes are recorded once in
`third_party/xorg-server-headers/UPSTREAM.json`.

## Structure

The shared contract is [xddx.md](xddx.md). Its sole platform header is
`xddx/include/xddx_services.h`; VESA uses the firmware compilation profile
(`include/xserver.h`, `server.inc`, generated VBE views), while native DDX
ports use the pristine server headers and the native server profile. Both
use the shared generator, source inventory, soft runtime and build helpers.

`vesa/ddx.c` includes the server vocabulary, generated views, services and
lifecycle glue. `vesa/build.py` links it as one private object, exporting
only `vesa_ddx_*`. `biosvm.c` implements the platform callbacks with the
firmware-video transaction's leases. All imported X server files, including
the VBE module, now live in `third_party/xorg-server-headers`; the duplicate
VBE tree and metadata have been consolidated there.

The existing twelve view adaptations (integer arithmetic, memory safety,
undefined shift and includes) remain documented in the driver and server
`PATCHES.md` files. The upstream files stay unmodified; generators reject
changed inputs or stale views. No kernel file constructs independent VBE
mode-setting requests (`test_vesa_ddx.py`). Mapping callbacks now use the
shared mapping-kind/negative-errno/output-pointer contract; allocation
release retains its exact byte count, and logging retains its va_list.

## Mapping of CiukiOS events to driver entry points

| CiukiOS event | Kernel entry | Driver entry points |
| --- | --- | --- |
| First mode change of a colour depth | any below | `VESAPciProbe`, `VESAPreInit` (VBE info, depths, PanelID or DDC, mode pool, validation) |
| Desktop mode set | `biosvm_video_switch[_timing]` | `VESAScreenInit` the first time (state save, mode set, viewport); then `VESASwitchMode` + `VESAAdjustFrame` |
| Application mode change (Win32 `ChangeDisplaySettings`, DirectDraw, DOS VBE mode) | `biosvm_video_switch`, `biosvm_video_fullscreen_begin/_timing` with a packed mode | `VESASwitchMode` within the depth; for another depth the server regenerates: `VESACloseScreen`, `VESAScreenInit` |
| Exclusive lease in a standard VGA mode | `biosvm_video_fullscreen_begin/_timing` | `VESAScreenInit` only if no screen is initialized yet, then the VT switch without `VESALeaveVT`'s restore (`vesa_ddx_release`, fx-duke3dperf round 2); the client's own INT 10h AH=00h follows |
| Return from a lease | `biosvm_video_fullscreen_end` | `VESAEnterVT` after a VT leave, `VESASwitchMode` or regeneration after a packed mode |
| Suspend, resume | `biosvm_video_power_state` | `VESALeaveVT`, `VESAEnterVT` |
| Monitor power | `biosvm_video_dpms` | `VESADisplayPowerManagementSet` |
| Indexed desktop palette | inside the desktop mode set | `VESALoadPalette` (after `VESASetMode` chose the DAC width) |
| Windowed frame buffer | `biosvm_video_window_sync`, `vesa_ddx_shadow_sync` | ShadowFB, `VESAWindowWindowed`, `VESABankSwitch` |
| Banked DOS frame and offscreen pages | `biosvm_video_fullscreen_write`, `vesa_ddx_window_write` | `VESAWindowWindowed`, `VESABankSwitch`; DOS keeps its RAM backing |
| Emergency console on a windowed desktop | `biosvm_video_window_panic` | Normal transactions first park `VESAWindowWindowed` at zero; panic writes the existing aperture without entering the driver |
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
| Boot `src/kernel/core/init.c` | After input initialization `fbdev_windowed_start` picks the mode (largest frame up to 800x600, 16 bits before 8; above that the smallest), prepares the presentation worker, sets it through `biosvm_video_switch` (VESAScreenInit of a ShadowFB screen, no D14) and publishes the frame. Not in safe mode. Worker allocation failure leaves text mode intact; a refused mode does not publish a frame |
| fbdev `src/kernel/drivers/fbdev.c`, `fbdev_window.c` | `fb_device.windowed`; `mapped` and `phys` are a RAM shadow allocated once for the largest windowed mode. `fbdev_mode_decode` has the windowed layout rule; `fbdev_change_commit` maps no device window; the quiesce step revokes none. Presenter, console, desktop surfaces and DOS windows draw into the shadow unchanged (the desktop never maps the frame buffer itself) |
| Presentation | The task `display-window` runs about 30 times a second: `biosvm_video_window_sync` compares the shadow with the driver's copy of what the adapter shows (no lease and no firmware entry when equal) and writes the changed 256-byte blocks through `VESAWindowWindowed`/`VESABankSwitch`. After every mode set the whole frame is rewritten. A lease, a recovery or a mode change skips the round |
| Mode changes, VGA lease, DPMS, suspend | The same entries as on a linear adapter; a windowed mode is read back without D14 |
| Console `src/kernel/core/console.c` | Draws into the shadow; its revoke does not unmap kernel RAM |

Limits:

- The loader still requires a VBE 2.0 controller (`vbe_minimum` in
  `platform.inc`, `video_select`): a VBE 1.2 BIOS is refused before disk
  discovery. The lead confirmed this minimum in the 16:08 amendment.
- Panic presents only the complete text rows within the parked bank. If a
  lease or transaction owns the adapter, or the broker cannot prove the
  aperture, the console retains serial evidence without touching the card.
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

The 17:00 unified-layer integration keeps these firmware services in the
shared `xddx` firmware profile and uses `xddx_services` for both consumers.
The VESA and ViRGE recipes localize their upstream globals and soft runtime;
the host gate inspects their external symbols with `llvm-nm` and links the
combined objects together. There is no second private server implementation.

The separate `fx-dosvideo` lane changes the DOS inventory and full-screen
BIOS pass-through. Integration must preserve this lane's banked metadata
contract (`physical=0`, `mapped=NULL`, VRAM extent present) and copy flushes;
`dosvm_vbe_direct_enter` must still refuse borrowed PTEs for this transport.
Guest 4F05h remains virtual: only the broker's upstream window procedure
selects a physical bank. Keep the DOS lane's IDs/pitches and desktop LFB
admission distinct when reconciling their overlapping loader/display code.

The 30 Hz cost has two forms of evidence: the optimized host benchmark
(`test_vesa_ddx.py --benchmark`, unchanged/256-byte/full workloads in 8 and
16 bits), and the production `window_sync` log's cumulative rounds, bytes,
total/max microseconds and TSC calibration. Host timings model RAM and BIOS
callbacks; physical firmware/bus and scheduling cost needs the latter log
on hardware. The host BIOS model bounds the final aperture to installed
VRAM rather than copying a whole window beyond its backing array.

Host gate `tests/host/test_vesa_ddx.py`: upstream integrity and current
views; `vesa_ddx_test.c`, the production unit against a VBE 3.0 BIOS, VGA
register and banked-window model, with every expected INT 10h and port
sequence written from the upstream source; `vesa_handoff_test.c` on the
production registry; the canonical i686 flags without FPU instructions;
the source rule; `fbdev_windowed_test.c`, the production fbdev on a windowed
adapter. `tests/host/v86_test.c` runs the production `biosvm.c` with the
production driver against its BIOS model, including the window sync. The
assembled loader's windowed validation runs under x86emu
(`test_edid.py --loader`), including the complete second-pass loop, failed
queries, duplicates, table capacity and the VBE 1.2 refusal. Its rule is
also mirrored in the loader model. The production console is exercised on
8/16/24/32-bit shadows and guarded panic apertures with the real font.
Results and the hardware
confirmations that remain are in `docs/validation/fx-vesaddx.md`.

## Package integration: DOS ownership boundary

Directive `fx-integgfx` reconciles this port with the separate DOS firmware
inventory. The [VBE 3.0 specification](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/vbe3.pdf),
functions 01h/02h/03h/05h, distinguishes windowed pitch from linear pitch,
D14 from the mode number, and window granularity from window size. The
[X.Org DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
defines LeaveVT/EnterVT as releasing/reacquiring the console. Those roles,
and the pristine VESA driver's `VESALeaveVT`/`VESAEnterVT`, determine the
integration boundary below. The read-only Windows 98 Resource Kit chapter
24, Display Driver Overview, was also checked: it describes shared display
services and generic fallback, rather than prescribing an X screen for DOS.

This supersedes the earlier table's routing of DOS packed modes through
VESASwitchMode. The desktop, native/Win32 display changes, DPMS, suspend and
windowed desktop presentation retain the complete upstream driver. Every DOS
exclusive lease initializes and leaves the desktop once through the driver.
Validated DOS VGA/VBE IDs, private CRTC blocks and read-back then go directly
to firmware under the retained lease, using the existing 2 s firmware budget
and native VGA I/O policy. They do not become X screens, filter through the
DDX mode pool, or overwrite the saved desktop. Return uses VESAEnterVT.

fx-duke3dperf round 2 (T23 boot 93): the DOS lease no longer runs
`VESALeaveVT`. Upstream `VESALeaveVT` is `VESASaveRestore(MODE_RESTORE)`
alone (xf86-video-vesa 2.3.0 `vesa.c`): VBE 4F04h DL=02h and a 4F02h of the
saved mode, the desktop mode itself here, which the client's own mode set
overwrites in the next call (boot 93 s2: 42 + 457 ms of BIOS time and 416 ms
of panel repair before mode 3). The screen leaves the VT as `xf86VTSwitch`
does (`vtSema` off, no hardware access); `VESAEnterVT` (`VESASetMode` of the
current mode, `VESAAdjustFrame`) needs nothing from the restore. Suspend and
`VESACloseScreen` keep the upstream restore of the ScreenInit snapshot.

The loader copies the full DOS inventory before desktop validation. A
separate desktop-linear flag selects the windowed validation pass; inventory
count can no longer make this decision because it includes DOS-only modes.
IDs, duplicate tuples and padded pitches survive. A windowed desktop remains
a RAM shadow with upstream bank switching. Desktop admission follows the
current framebuffer model (linear or windowed).

Banked DOS leases retain metadata (`physical=0`, `mapped=NULL`, VRAM extent)
and RAM copy flushes. The broker retains the DOS lane's validated bank writer
independently of the desktop driver's screen/window cache: it uses firmware
window attributes, segment, granularity and size, and clears the visible
frame after mapping. Physical guest bank requests remain refused for this
transport; the VM's 4F05h still moves its virtual RAM window. The unchanged
DDX window writer remains available for driver-controlled screens. No new
SDK record, mode-setting driver, register programming or panic path is added.

The host source guard now permits raw VBE requests only inside the two
retained DOS mode/write helpers and still rejects independent desktop VBE
requests elsewhere. Integration results, sanitizer sandbox limitations and
per-conflict decisions are in `build/codex/fx-integgfx-report.md`.
