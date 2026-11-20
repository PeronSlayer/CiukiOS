# fx-gap61 G5 — Mach64 2D DDX port (lane mach64ddx)

Design: `docs/design/mach64-ddx-port.md`. Upstream: xf86-video-mach64 6.9.7
(`third_party/xf86-video-mach64-6.9.7/`, every change in its `PATCHES.md`).
Host evidence only; no image was built and no QEMU or hardware run was made
by this lane (QEMU `ati-vga` is not a Mach64).

## Row table

| Row | Before | After |
| --- | --- | --- |
| Mach64 Rage Pro/Mobility (F7 GPU family row, 2D part) | 2D owner: Haiku r1beta5-derived FILL/COPY/legacy cursor on the firmware mode (`mach64-2d.md`); "the xf86-video-mach64 2D DDX port … remain open" | 2D owner: the complete X.Org DDX (mode setting incl. LT Pro/XL/Mobility LCD panel, XAA fill/copy/8x8 pattern/scanline colour expansion, 64x64 hardware cursor, DPMS, LeaveVT/EnterVT) on the shared xddx layer. done (host). |
| Mach64 3D (Mesa 7.11.2 + drm.git mach64) | Ran on the Haiku owner; 2D context restored with the owner's own values | Runs on the DDX owner; after each submission the DDX restores its context (`m64_port_dri_sync` = upstream `ATIMach64Sync` NeedDRISync). Host suites unchanged and passing. |

## Host results (2026-11-20)

| Suite | Result |
| --- | --- |
| `tests/host/test_mach64_ddx.py` | 5 tests OK: 107 release files verified, generated view current; model 280 checks / 0 failures in the ASan/UBSan 64-bit build and the 32-bit no-x87/SSE build; 20/20 golden register-sequence digests equal in both builds; glue PASS; 41 objects under kernel flags, 23 `m64_port_*` exports, only the kernel C subset undefined, no FPU/SIMD instruction |
| `tests/host/test_xddx.py` | VESA, ViRGE, Savage and Mach64 ports linked together; nm/undefined/FPU audits PASS |
| `tests/host/test_s3virge_ddx.py` | 1040/1040 golden digests in both builds (shared-layer changes are neutral for ViRGE) |
| `tests/host/test_savage_ddx.py`, `test_vesa_ddx.py` | PASS |
| `tests/host/test_mach64.py`, `test_mach64_3d.py`, `test_mesa_mach64.py`, `test_display_driver_model.py` | PASS |

Model scenarios: E500-like Rage Mobility (1002:4C4D) in a firmware
1024x768x16 panel mode — panel ID 4, 1024x768, panel clock 65227 kHz read
from the chip, native mode kept (no stretching), SwitchMode to 800x600
stretches (HORZ/VERT_STRETCH_EN) and back; fills, copies in four overlap
directions, 8x8 patterns, scanline expansion vs. a software reference;
cursor image interleave at `CursorOffset` 7FFC00h, position, colours,
enable; DPMS off clears `LCD_ON`, on restores it; DRI restore of a
scribbled 2D context; LeaveVT returns CRTC, DSP, MEM, DAC, BUS registers,
LCD 0–7, PLL VCLK dividers and the palette exactly; EnterVT; an engine
hang ends in `-ETIMEDOUT` within the 500 ms budget with `engine_timeout`
latched. Rage Pro (1002:4750) CRT desktop at 8, 16 and 32 bpp with
SwitchMode and LeaveVT. ATIFindVGA's 46E8h/102h wake sequence observed.

## Log lines the E500 must show

On the first boot with the image (values in angle brackets come from the
unit; `<bpp>`/`<pitch>` are the firmware desktop's):

```
[mach64] ddx (WW) Unable to load vbe module.
[mach64] ddx (WW) Cannot shadow an accelerated frame buffer.
[mach64] ddx (WW) Mode "..." cannot scroll to bottom right corner of virtual resolution. Horizontal dimension not a multiple of 4.   (some, at most 24 ddx lines in all)
[mach64] ddx (WW) I2C bus Mach64 initialisation failure.
[mach64] ddx start result=0 reason=active chip=4c4d vram=8192K mode=1024x768x<bpp> pitch=<pitch> panel=<id> 1024x768 clock=<about 65000>kHz cursor=1@7ffc00 mmio_cache=1 cpio=<BAR1> wake=1 arena_peak=<n>
[accel] mach64 ready=1 quarantine=0 cpu_ready=1 commands=<n> engine_timeouts=0 dri_syncs=<n> dropped_ports=0 reason=active
```

`chip` is the unit's PCI device id (4C4D, 4C4E, 4C52 or 4C53 for Rage
Mobility); `vram` its `MEM_CNTL` size; `panel=<id>` must not be `-1` and the
panel size must be the LCD's. On a mode change, DOS full screen or shutdown:
`[mach64] ddx LeaveVT result=0`, and the firmware picture must come back on
the panel. Failure signatures: `reason=mode_refused`, `geometry_mismatch`,
`lease_refused`, `chip_id_mismatch`, `engine_timeout`, or `panel=-1` on the
E500 (the panel registers were not as the firmware should leave them).

## Runtime check

The existing kernel self-test check `kernel.display.2d_engine` (row DS-11)
covers the active 2D engine on every machine; on the E500 its evidence is
the `[accel] mach64 … ready=1 … reason=active` line above. A Mach64-only
`expect=` predicate would fail on other trial machines, so none was added
(decision for the lead).

## Round 2 (lane mach64ddx2, 2026-11-20): lead decisions implemented

Lead decisions of 2026-11-20 and the mandatory pre-merge items, with their
host evidence (`docs/design/mach64-ddx-port.md` "Lead decisions"):

| Item | Before (round 1) | After (round 2) |
| --- | --- | --- |
| E500 firmware panel/scanout at boot | Full ModeInit at the firmware's geometry (CRTC, PLL, DSP, LCD, DAC reprogrammed) | Kept (`m64_port_attach`, PATCHES.md item 13): no CRTC/PLL/LCD/DSP/DAC/palette write, no CRTC reset pulse, blank or pan; only cursor registers, GUI reset, draw engine. Model: picture snapshot identical and zero scanout events on 7 chip/depth configurations, through attach, 2D, cursor, DRI hand-back, LeaveVT, re-attach |
| Explicit mode change | n/a | `m64_port_enter` closes the kept screen, programs the mode (panel stretch on the Mobility/LT Pro), LeaveVT restores the full firmware state (model: snapshot identical after the application's LeaveVT) |
| Video BIOS image / reference clock | None; 14.318 MHz always | `rom` service + `xddx_video_bios` (PATCHES.md item 12, xddx.md amendment): C0000h shadow when PCIR names 1002h/display and `SCRATCH_REG1` says C0000h; model: 29.5 MHz and 14.32 MHz clock tables reach `refclk`; absent/invalid/foreign image → 14.318 MHz fallback |
| driver.c lease/activation fixture tests | Compile/wiring only (Haiku fixtures retired) | `tests/host/mach64_driver_test.c` + `mach64_driver_model.c`: production registry selection, fbdev presenter and activation probe, ddx.c, engine.c and the port against the model behind the driver's leases (selection and refusals, leases and release, marker, kept picture, 9 fallback reasons, engine hang guard, BIOS image refusals, LT Pro/XL/tail-MMIO 264VT-B/Rage IIc, 3D gate, provider) |
| Mach64 mode provider | None (firmware path) | 0x101/0x111/0x114 native (begin/set_mode/write/lfb/publish/end/complete), 0x103 and 88800GX/CX on the firmware VBE path; restore checked against the firmware snapshot |
| Chip ids | f2-114 whitelist (9 ids) | All 34 of upstream Mach64PciChipsets with upstream's quirks (tail MMIO without BAR2, sparse-I/O and 4 MiB-aperture boards refused, 88800 depth 8 / 6-bit DAC, pre-264VT-B memory decode, old chip-ID encoding, early 3D Rage as 264VT, DRI only from the 3D Rage Pro) |
| Fallback | Release and software, no evidence line | `[mach64] fallback=firmware reason=<why> picture=<untouched|kept|changed>` on every refusal; engine hang leaves a rejecting guard released by a read-only status-register idle proof |

Model correction: the round-1 model's firmware `CRTC_GEN_CNTL` had a stray
bit 9 inside `CRTC_PIX_WIDTH` (a 32-bpp field under the 16-bpp frame). The
new firmware-scanout precheck refused it; with the bit removed the six
16-bpp ScreenInit/LeaveVT/EnterVT digests of round 1 changed (their
sequences carry the saved `CRTC_GEN_CNTL`); 2D, 8- and 32-bpp digests did
not. The golden file now holds 77 digests, equal in the native and the
no-FPU 32-bit build.

## Exact E500 log lines (round 2)

First boot with the image, desktop in the firmware's 1024x768 panel mode
(values in angle brackets come from the unit):

```
[mach64] ddx (WW) Unable to load vbe module.
[mach64] ddx (WW) Cannot shadow an accelerated frame buffer.
[mach64] ddx (WW) Mode "640x350" cannot scroll to bottom right corner of virtual resolution. Horizontal dimension not a multiple of 4.
[mach64] ddx (WW) Mode "320x175" cannot scroll to bottom right corner of virtual resolution. Horizontal dimension not a multiple of 4.
   ... (four panning warnings in all, then the other driver messages, at most 24 "ddx" lines;
        e.g. "(WW) I2C bus Mach64 initialisation failure.")
[mach64] ddx start result=0 reason=active chip=<4c4d|4c4e|4c52|4c53> class=21 vram=<n>K mode=1024x768x<bpp> pitch=<pitch> kept=1 panel=<id> 1024x768 clock=<~65000>kHz bios=<size>/c0000 refclk=<BIOS clock table, e.g. 14318 or 29500>kHz cursor=1@<vram-1K> mmio=<BAR2> cpio=<BAR1> wake=<0|1> arena_peak=<n>
[accel] mach64 ready=1 quarantine=0 cpu_ready=1 commands=<n> engine_timeouts=0 dri_syncs=<n> dropped_ports=0 kept=1 kept_loads=1 reason=active
```

The panel must show the firmware picture without any flicker, blank or
re-sync at that moment (no CRTC or panel register is written). Then:

- mode change of the desktop, DOS full screen, shutdown:
  `[mach64] ddx LeaveVT result=0 picture=kept`;
- a DOS/application mode 640x480x8, 640x480x16 or 800x600x16:
  `[display] native_mach64 phase=enter mode=<101|111|114> <w>x<h>x<bpp> result=0 panel=<id> stretch=1 clock=<kHz>`
  (the image fills the panel, stretched), and on return
  `[display] native_mach64 phase=restore result=0 picture=restored`
  followed by a new `[mach64] ddx start ... kept=1` line;
- `bios=0/<not_primary|no_signature|not_ati_display|not_at_c0000> refclk=14318kHz`
  instead of `bios=<size>/c0000` means the BIOS image was not used (the
  14.318 MHz fallback); report it with the unit's video BIOS.

Failure signatures (each leaves the firmware picture and the software
renderer): `[mach64] fallback=firmware reason=<lease_refused|chip_id_mismatch|firmware_vga_mode|firmware_depth_mismatch|firmware_pitch_mismatch|probe_refused|mode_refused|geometry_mismatch|no_primitive|presenter_busy|activation_failed|engine_timeout> picture=<untouched|kept>`.
`picture=changed` or `phase=restore result=<nonzero>` / `picture=changed`
is a defect to report with the serial capture.

## Runtime check (round 2)

Unchanged by lead decision 3: no Mach64-only self-test; the generic
`kernel.display.2d_engine` (DS-11) plus the lines above.
