# Savage DDX port

## Runtime and sources

Savage display mode setting, 2D primitives, cursor, DPMS and reset now execute
X.Org **xf86-video-savage 2.3.9** routines. The former independent
`supersavage_mode.c`, `supersavage_display.c`, `savage2d.c` and
`s3savage_register.c` have been deleted. `s3savage/owner.c` retains resource
ownership, diagnostics, the CPU-access proof and the validated Mesa/DRM PIO
transport. It contains no replacement mode, cursor, fill, copy or reset recipe.

The complete 47-file release is unmodified under
`third_party/xf86-video-savage-2.3.9/upstream/`. Its archive SHA-256 is
`2c93c4db1f71e725dda0caee5821253129d4b52d7aa0fd720593e7769bceec86`.
`SHA256SUMS` checks every file. The reproducible `ciuki/generate.py` compilation
view and [patch list](../../third_party/xf86-video-savage-2.3.9/PATCHES.md)
record every adaptation. X server interfaces are shared with the canonical
`wt/fx-vesaddx` layer, using **xorg-server 1.7.7**, vendored once in
`third_party/xorg-server-headers/`. The canonical VESA DDX, VBE module and
biosvm transport are prerequisites imported from that branch, not a second
firmware executor for Savage.

Primary research checked against the actual repository implementation:

- [X.Org Savage release](https://xorg.freedesktop.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2):
  `savage_driver.c`, `savage_accel.c`, `savage_vbe.c`, `savage_streams.c`,
  `savage_cursor.c`, `savage_xaa.c`, `savage_exa.c`, `savage_dri.c`, and manual.
- [X.Org X server 1.7.7](https://xorg.freedesktop.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2):
  the staged common, int10, VBE, VGA, DDC, mode, cursor and DRI interfaces;
  original `vgaHWInit` and blanking helpers are compiled by the shared layer.
- [Linux v6.1 savagefb](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/drivers/video/fbdev/savage?h=v6.1):
  staged reference for status and resource layouts. It does not replace DDX
  BIOS/output policy or add another reset around `SavageGEReset`.
- [Linux Savage DRM](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/drivers/gpu/drm/savage?h=v6.1)
  and the existing Mesa 7.11.2 port remain the authenticated 3D transport.

The resulting decisions are to preserve upstream UseBIOS policy and mobile
panel state, use shared VGA/monitor services, and borrow the existing firmware
executor under exact active leases. Generic guest VBE permissions do not
acquire S3 private services.

## Shared server layer

The canonical [xddx contract](xddx.md) retains its native and firmware
profiles. Savage extends the reduced firmware vocabulary in
`include/xserver.h` and uses the same `include/xddx_services.h` as VESA and
ViRGE. Its checked MMIO, VGA, scratch-buffer and framebuffer-write callbacks
extend that record; `checked_delay_us` distinguishes error-returning delay
from native delay. Resolved timings use `xddx_crtc_mode` / `xddx_resolve_mode`
to coexist with the native size/refresh request `xddx_mode`. Its private
header contains upstream state and entry-point plumbing only. A family
recipe uses the shared combine helper to export only `savage_ddx_*`; the
three-port host gate audits nm and links all objects together.

`services.c` supplies case-insensitive options, integer frequency parsing,
validated EDID detailed timings, standard DMT modes and integer CVT timings.
`vga_mode.c` executes the original 1.7.7 `vgaHWInit` and KGA blanking functions.
`vgahw.c` uses the existing standard VGA transport to retain register, palette
and text/font-plane state. Upstream flags are MODE=1, FONTS=2, CMAP=4. Font
capture undoes its planar transport setup; font-only restore retains the
current mode and palette. Fonts are never read through a missing aperture.
`resources.c` centralizes checked claims, generations, non-RAM extents,
alias revocation and release/quarantine. `dri1.c` supplies the shared DRI1
screen/finish/resume/close lifecycle.

The X server's window manager, XVideo overlay window, raw AGP client mappings
and rotation have no CiukiOS API. Their sources remain in the full vendor tree;
explicit requests requiring those server facilities are refused rather than
manufacturing a successful registration. The status shadow is the one
exception, and it is not an X option request (an X `ShadowStatus` option
request is still refused). The DRI page is the 3D owner's (fx-q3cpu round 5).
Since fx-q3cpu round 7, `display3d.cfg shadow=1` sets `ConfigShadowStatus`.
The original `SavageInitShadowStatus` then places X's frame-buffer status area
in the cursor page, and the owner hands the DDX's `ShadowWait`/`ShadowWaitQueue`
the status words per drawing entry (`PATCHES.md` item 14,
`docs/validation/fx-q3cpu.md` 13.1). Since round 8 the area is programmed
after the 2D attempt has ended, under a durable attempt of its own whose
fallback takes `shadow` one notch down, `1` to `auto` (`docs/validation/fx-q3cpu.md` 14.2). With `auto` the waits
read the DRI page while it is on, as X hooks them when DRI turned
`ShadowStatus` on (`savage_driver.c` 3302-3307; 14.1). Display,
monitor, colormap and hardware lifecycle needed by CiukiOS are runtime wired.

## Firmware and resource authority

`biosvm_xddx_services` lends `struct xddx_services` callbacks for a kernel
mode transaction. The borrow requires exact active mono/color VGA, A0000–C0000
aperture and register leases, generations, an initialized VM, interrupts and
a normal task context. It serializes on the canonical request mutex, uses the
canonical `ddx_enter` / `ddx_int10` / `ddx_leave` transport and charges queueing
and every call to one transaction deadline (at most 5 s; calls at most 2 s).
It does not execute a separate `submit` path. Savage's transaction budget is
4.5 s. The display service's existing overall budget remains unchanged.

The strict kernel allowlist includes only the upstream text, VBE and S3 4F14
operations plus the existing guest pass-through subset. Buffers use private
BIOS scratch; palette setters copy input; 4F00 copies a bounded mode list and
scrubs far pointers before returning to the kernel. An executed transport,
list or generation failure quarantines firmware video and matching borrowed
leases. Stale generations cannot quarantine a successor's lease. Any borrowed
call invalidates VESA's cached hardware state. Guests still cannot call 4F14
or use this kernel service.

`platform.c` borrows fbdev's stopped lease, claims/mapping-checks the chip's
BAR family and VGA resources, reserves the upstream cursor/COB layout, then
calls the DDX. CPU framebuffer and cursor writes remain bounded aliases.
Upstream completion is proved before a mode exposes a CPU alias.
Published modes revoke aliases and release mode claims before fbdev obtains
a new generation. Restoration borrows that current generation; the retained
desktop snapshot is layout, never authority to use the old lease.

SuperSavage retains its upstream linear default. The owner supplies the
upstream DisableTile option for its linear CPU surface. Since fx-savagecob
(2026-11-17) every family keeps the upstream default DisableCOB off: the
128 KiB COB is laid out by the original `SavageLayout` over the memory
upstream PreInit probes from CR36 (`savage_ddx_cob_plan`), and the PIO
transport credits it as Linux `savage_bci_wait_fifo_s4` does. When the COB
lies above the firmware total (the trial machine: VBE 15532032 bytes, CR36
16 MiB), the cursor and the usable framebuffer keep their firmware-total
placement. Savage4-class parts fall back to the upstream DisableCOB option
only when no COB fits; early Savage3D/MX and Savage2000 still require it.
See `docs/validation/fx-savagecob.md`.
There is no experimental 96-configuration descriptor search.

## Entry-point mapping

| Upstream code | CiukiOS path | Host evidence |
| --- | --- | --- |
| PCI table, PreInit hardware/layout/output portions | `savage_ddx_open`, all 23 IDs, shared options and monitor catalogue | all-ID mode traces; EDID/CVT/VGA goldens |
| `SavageMapMem` / `SavageUnmapMem` | resource-backed `platform.c`; acceleration borrows the existing owner aliases | claim/map cuts, partial cleanup, generation and unmap retry |
| `SavageSave` / `SavageWriteMode(FALSE)` | retained desktop/VT snapshot and engine attachment | mobile SR54–SR5B, generic font/palette, partial snapshot refusal |
| ScreenInit hardware / `SavageModeInit` / `SavageValidMode` | desktop and fullscreen begin; boot acceleration attaches without changing the loader scanout | 276 family/format/BIOS/panel cases, runtime provider, boot fallback |
| `SavageCalcClock` / `SavageGetRefresh` | native ModeInit, rational PLL | 2,475 comparisons with upstream float, i686 FPU audit |
| `SavageGetPanelInfo`, streams/expansion helpers | upstream LCD/CRT/DVI/TV detection and panel state; shared monitor ranges | active panel bounds, preserved expansion registers, CRT/LCD/TV/PAL traces |
| `SavageGetBIOSModes`, `SavageSetVESAMode` and CRTC helpers | real per-depth enumeration via borrowed canonical broker; UseBIOS decision remains upstream | 8/16/32 depth changes, refresh bound, linked primary/secondary heads |
| `SavageSwitchMode` | Win32 display changes and DOS VBE mode chains/timings | runtime provider plus core retained-provider/snapshot tests |
| `SavageEnterVT` / `SavageLeaveVT` | mode entry/return, exclusive owner handoff and suspend/resume | repeated VT, new-generation restoration, power lifecycle |
| `SavageInitialize2DEngine`, all family `SavageSetGBD` routines | mode init and acceleration attachment | descriptor/pitch goldens, production 16/32-bit pixel renderer |
| XAA fill/invert, keyed copy, mono pattern/expansion; EXA copy/upload | existing `accel_ops` and bounded display commands | trace comparisons, pixel results, overlap, row padding and guards |
| cursor load/colors/position/show/hide | deterministic CiukiOS 32×32 to original 64×64 AND/XOR conversion | payload/position goldens, real owner, fault/deferred hide |
| palette loaders, `SavageDPMS` | 8-bit system palette, display DPMS and power hooks | five-family palette traces, runtime power tests |
| `SavageGEReset` and waits | the sole recovery register program | 40 ms success / 370 ms exhaustion model, error latch, unsafe lease retention |
| `SavageInitShadowStatus`, `ShadowWait` / `ShadowWaitQueue` | `display3d.cfg shadow=1` (ConfigShadowStatus): the frame-buffer status area, proven by the owner and, since round 8, programmed under its own durable attempt after the 2D one. The waits are handed over per drawing entry with the owner's event counter (X's DRI lock handlers) and read through `status_read`; with `auto` also while the DRI page is on (3302-3307) | `savage_shadow_test.c` area cases: program, proof, refusal and off program, page replacement, tag continuity, register fallback with 3D queued; `page_auto`; `area_attempt_*` (lifecycle, fallback, fault, settle, unavailable marker, refusal) |
| DRI1 screen/init/finish/resume/close semantics | shared `xddx_dri1` hooks create/start/synchronize/destroy the existing authenticated Mesa/Linux DRM owner | callback failures/generations; real 3D owner; Mesa compile/symbol checks |
| `SAVAGEDRISetupTiledSurfaceRegs` / `SAVAGEDRIResume` | original hardware routine retained and checked; production PIO owner saves/programs/restores its validated surfaces per job | five-family register comparison; heap-bound refusal; backend scalar comparisons |

There is one native desktop scanout. The linked primary/secondary DDX and
DuoView BIOS paths are present and model-tested; the port does not invent a
new public multi-monitor API. Upstream firmware owns mobile expansion and
centering decisions. The disabled `SavageUseHWCursor` block in upstream 2.3.9
remains disabled; its manual's older cursor restriction is not reintroduced.

## Failures, safety and validation limits

The first failed service suppresses subsequent hardware access in that DDX
operation. A partial snapshot cannot certify restoration. The owner marks BCI
submission at the actual transport write, proves idle after initialization,
and keeps a snapshot's port/MMIO authority until LeaveVT has restored it.
Failed unsafe writers retain their guard and resources. There is no new panic
path and no generic firmware fallback beside a quarantined mode owner.

Boot attachment preserves the existing scanout. MMIO presence is checked
after upstream SavageEnableMMIO. Missing/dead MMIO is refused
before a BCI write; an untouched failure keeps the existing CPU display and
logs its reason. Failures after a possible GPU submission require idle proof
before software drawing, retaining the existing ownership safety model.

Host tests compare upstream register traces in a second namespace, selected
independent goldens, real ownership glue and a pixel model. The namespace
comparison shares compilation/service adaptations; it is not a separate GPU
emulator. Normal native mode delays in the model are at most 80.1 ms, not
multi-second resets. Real BIOS execution, panel expansion, scanout latency and
T23 3D performance still require the lead's permitted build/hardware evidence.
The report records exact commands, sanitizer results and outstanding lead work;
no hardware-ready image is claimed from host tests.

### Integration: restoration fault fixtures

Upstream `savage_accel.c` SetGBD routines program S3_PRI_BD_LOW/HIGH.
The former owner fixture left those registers zero; the DDX initializes
real descriptors. Every dropped-restoration fixture must therefore capture
its own post-prepare PBD, rather than reuse another case's snapshot or an
implicit zero. The full-size and attachment models now capture that state
and assert that a restore write was actually dropped. Production restoration
and quarantine checks remain in `savage3d.c`; no gate is weakened.

The minimum command golden also preserves the upstream desktop descriptors:
for the fixture's 32-bpp, 128-pixel pitch they are `0,10200080` for PBD and
SBD (`SavageSetGBD_PM`: block-write disabled, Bpp, stride, zero offset).
The initial idle sample has event zero because DDX attachment no longer emits
the former owner's custom qualification fence; all later stage samples still
require completion events. FIFO-idle checks remain mandatory for every stage.

The Win32 GL mode-generation fixture also restarts the real 2D owner after
changing scanout. Like the common prepare helper, it must end the model's
DDX initialization phase before attaching the independent 3D packet parser.
Otherwise genuine 3D packets are wrongly interpreted as DDX reset/programming
traffic, causing cascading qualification and lease failures. Check the new
owner is active/CPU-safe, then switch the model parser. Production ownership
and memory-lock assertions remain unchanged.

Win32 GL family recipes link Savage DDX/owner helpers only for the Savage
fixture. Other family fixtures provide their own hardware models and cannot
supply Savage PCI/boot/preemption dependencies; they must remain independent.
The existing per-family external-symbol audit stays enabled.

### fx-savagefam (2026-11-25): DRI1 per chip class

The DRI1 screen hooks above serve every chip the 2.3.9 `SavageScreenInit` runs
DRI on (Savage3D, Savage/MX/IX, Savage4, ProSavage, Twister, ProSavage DDR,
SuperSavage; not Savage2000), with the per-chip parts of `savage_dri.c` and
`savage_accel.c` the 3D path needs (`SAVAGEDRISetupTiledSurfaceRegs`'
Savage3D/MX branch and SuperSavage shift, `GetTileAperturePitch`, the aperture
BAR, zpp = cpp) taken from the original source into
`s3savage/savage_family.h`. The SuperSavage keeps its qualified path; the
others are admitted with the X.Org conditions (DRI list, acceleration on, COB,
`SavageCheckAvailableRamFor3D`). See [savage-family-3d.md](savage-family-3d.md).
