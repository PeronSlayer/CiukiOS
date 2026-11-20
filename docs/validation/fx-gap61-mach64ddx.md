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
