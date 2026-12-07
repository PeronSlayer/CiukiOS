# fx-e500cursor: Armada E500 kernel panic in the Mach64 hardware cursor at boot

Directive: `docs/directives/fx-e500cursor.md`. Base: `wt/beta-img53L` 42ea8bde8 (upd13q).
Host evidence and the full audit table: `build/codex/e500cursor-report.md`.

## Cause (boot 148, upd13q 42ea8bde8)

- Panic: vector 14 error 2, `cr2=edi=f856ec00`, task `display-marker#40`,
  `eip=MACH64.CKM+0x222d2` = `ATIMach64LoadCursorImage` (atimach64cursor.c:157)
  called from `m64ddx_cursor_set` (ddx.c:241), `op_cursor_set` (driver.c:467),
  `activation`, `start` (driver.c:718).
- The E500's numbers, read from the logs:
  - VBE controller `TotalMemory` = 127 x 64 KiB = **8323072 bytes** (0x7F0000):
    `[dosvm] vbe_map ... hardware_bytes=8323072` in
    `legacy/local/physical/e500-2026-12-06/ciuki-logs-boot1.txt` (that field is
    `g_boot.display.vram_bytes`, `src/kernel/vm/dosvm_vga_vbe.c:958`, filled from
    VbeInfoBlock offset 12h by `src/kernel/core/display.c:434`; VESA BIOS
    Extension Core Functions 3.0, Function 00h, `TotalMemory`: number of 64 KiB
    memory blocks).
  - Rage Mobility 1002:4c4d with the auxiliary register aperture (BAR2), 8 MiB
    (`MEM_CNTL` size 11). **Expected, not measured.** The value comes from the
    panic arithmetic (CR2 ends in `c00`, the 0x10C00 overshoot) and from the
    `vram=8192K` of the expected-record template in
    `docs/validation/fx-gap61-mach64ddx.md:48` (values in angle brackets come
    from the unit; that line is a template, not a hardware log). No E500 log
    has a `[mach64] ddx start` record: the boot-148 log ends before it, so
    `MEM_CNTL` itself is not in any log. The next E500 `ddx start` record is
    the first direct evidence. Safety does not depend on it: the port's
    `CursorOffset`/`pCursorImage` are compared with the mapped page after
    every start and lease and before every upload.
- `driver.c acquire` clamped the `MEM_CNTL` size to the VBE total
  (8 MiB -> 0x7F0000) and mapped the cursor page at
  `0x7F0000 - 1 KiB` -> page **0x7EF000**; `sv_map` handed the DDX
  `pMemory = mapped[C_CURSOR] - 0x7EF000`.
- Upstream ATIPreInit (xf86-video-mach64 6.9.7 `atipreinit.c` 806-825,
  1783-1852) sizes VideoRAM from `MEM_CNTL` (8192 KiB), LinearSize from
  `CONFIG_CNTL` (8 MiB), keeps no MMIO tail (BAR2 present, Rage Mobility is
  after the 264VT-B), so `CursorOffset = (8192 - 1) KiB = 0x7FFC00`;
  `ATIMapApertures` sets `pCursorImage = pMemory + CursorOffset`
  (`atividmem.c` 287-289).
- The store landed at `mapped + 0x7FFC00 - 0x7EF000 = mapped + 0x10C00`, 64 KiB
  plus 3 KiB past the single mapped page: the fault address' low bits `ec00`
  and a page-aligned window at `f855e000` are consistent with it.
- Before fx-e500vid (ea48b838a, upd13o) the E500's 24 bpp desktop was refused
  by `m64ddx_describe`, so no DDX and no hardware cursor ran on it.

## Fix

- `m64_port_cursor_offset` (`third_party/xf86-video-mach64-6.9.7/ciuki/m64_port.c`):
  ATIPreInit's `CursorOffset` rule from the same `MEM_CNTL` and `CONFIG_CNTL`
  values and the BAR2 presence (MMIOInLinear, `atiprobe.c` 216-247).
- `driver.c acquire`: the cursor page is that offset's page; the VBE total
  still bounds the presenter, the resident rows and the 3D heaps
  (`resident_heap_init` and `mesa_platform.c prepare` take the lower of the
  cursor page and the VBE total).
- After the start the port's own `CursorOffset` and `pCursorImage`
  (`m64_info.cursor_image`) must be in the mapped page (`cursor_mismatch`); a
  mismatch is recorded (`[mach64] cursor refused reason=...`) and the port
  restarts with Option "SWCursor" (no aperture dereference). Every image upload
  is checked the same way first (`cursor_guard`); a refusal masks the cursor
  capability and never stores.
- With BAR2 on a 264VT-B or later the kept ModeSet loads `NewHW.bus_cntl` with
  `BUS_APER_REG_DIS` (`atimach64.c` 97-112 and 870-877) before any cursor store
  at the aperture tail; the host model checks it on the E500 scenario.

## Records to check on the next E500 boot

The `vram=8192K` and `cursor=1@7ffc00` values below are expected values (see
the note on `MEM_CNTL` above), not measurements; this record is the first
direct evidence of the E500's `MEM_CNTL` size.

```
[mach64] ddx start result=0 reason=active chip=4c4d class=21 vram=8192K mode=1024x768x24 pitch=3072 kept=1 panel=<id> 1024x768 clock=<~65000>kHz bios=<size>/c0000 refclk=<n>kHz cursor=1@7ffc00 mmio=<BAR2> cpio=<BAR1> wake=<0|1> arena_peak=<n> cursor_page=7ff000 hw_cursor=1 cursor_refused=0 firmware_vram=8323072
[accel] mach64 ready=1 quarantine=0 cpu_ready=1 ...
```

No `[mach64] cursor refused` line is expected; if one appears, the desktop
still starts with the software pointer and the line carries the port's offset,
image address, the mapped page, `video_ram` and `firmware_vram`.

## Round 2 (2026-12-07): the class rule for Rage 128 and Trident, and a never-mapped SWCursor base

Lead decisions on round 1: Rage 128 and Trident get the same after-start
cursor check as Mach64; with the software cursor no family hands a DDX the
address of a live kernel object as its video memory; the cursor in the top
64 KiB the E500 VBE BIOS does not report follows upstream (confirmed on the
next E500 boot, no change).

- **Rage 128** (`src/kernel/drivers/video/rage128/driver.c`, `ddx.c`;
  `third_party/xf86-video-r128-6.12.1/ciuki/r128_port.c`). Upstream
  `R128CursorInit` (`r128_cursor.c` 196-265) places one 1 KiB image per CRTC at
  `cursor_offset + c * 1 KiB` in an offscreen area (here
  `ciuki_r128_cursor_area`, at the top of `videoRam`), and
  `r128_crtc_load_cursor_image` (159-193) stores at
  `info->FB + cursor_offset + fbOffset`. The port now reports that image
  pointer and the span of every CRTC's image (`r128_port_info.cursor_image`,
  `cursor_bytes`). After start the glue requires the span inside the 16 KiB
  tail it mapped and the pointer at the matching place; a mismatch is refused,
  the port is stopped (LeaveVT) and restarted with upstream's Option
  "SWcursor" (`r128_driver.c` 1239-1244, `info->swCursor`), and the record
  `[rage128] cursor refused reason=... restart=<result> hw_cursor=0` is
  written after the presenter's exclusion ends. Every upload is checked first;
  a refusal masks the cursor capability. A DOS mode lease refuses the cursor
  and opens its next port with "SWcursor".
- **Trident** (`trident/driver.c`; `ciuki/trident_port.c`).
  `TridentHWCursorInit` (CiukiOS view `ciuki/gen/trident_dac.c` 1183-1186)
  sets `CursorOffset = videoRam * 1024 - 4096`, clamped to 0x3FE000 below the
  CyberBlade E4; `TridentLoadCursorImage` (1108-1124) stores 1 KiB at
  `FbBase + CursorOffset`. The port reports that pointer; after start and on
  every upload it must be the mapped page (`state.cursor_page_offset`). A
  mismatch is refused (`[trident] cursor refused reason=...`), the port
  restarts with Option "SWcursor" (`trident_driver.c` 228, 2067), and the
  `[trident] start` record gains `hw_cursor`, `cursor` and `cursor_refused`.
- **Never-mapped base** (`src/kernel/drivers/video/aperture_trap.h`). When no
  aperture page is mapped for the port (Option "SWCursor", or the Mach64 image
  in the register page), Mach64, Trident, S3 ViRGE and the Rage 128 SWcursor
  restart now answer the framebuffer map with a kernel MMIO window reserved by
  `vmm_reserve_mmio` and never mapped (`core/vmm.c`: reservations come from
  F8000000h-FF800000h with 4 KiB leaves and a guard page after each, and are
  handed to nobody else until `vmm_release_mmio`). A stray store is a
  not-present supervisor write, a #PF whose record names the module's frame
  (Intel SDM Vol. 3A section 4.7, page-fault error code P=0, W/R=1), instead
  of silently changing `engine`/`state`. One window per load, the size of the
  first request; a larger later request fails the map; the module's exit
  releases it.
- **Other families' framebuffer answers** (decision 2's check): Matrox
  (`matrox/ddx.c` 51), tdfx (`tdfx/driver.c` 222-229), i740
  (`i740/platform.c` 114), SiS (`sis/register.c` 413), Cirrus
  (`cirrus/driver.c` 189) and VMware (`vmwaresvga/driver.c` 196) map real
  pages or refuse the map; Radeon and nouveau refuse it. Riva128
  (`riva128/engine.c` 18-28), Savage (`s3savage/engine_ddx.c` 19-26,
  `platform.c` 127-139) and vesa (`vm/biosvm.c` 2376-2384) hand a physical
  address token by design: their generated views route every access through
  bounded read/write services and never dereference it. Such a token is not
  guaranteed unmapped (used as a pointer, C0000000h-EFFFFFFFh is the kernel
  direct map, F0000000h-F7FFFFFFh the kernel stacks, F8000000h up the MMIO
  windows, and below C0000000h the current process; Savage's register token
  is 10000000h), so a defect in a generated view would not fault visibly;
  left for the lead (report, decisions).

Host evidence: `build/codex/e500cursor-report.md`, Round 2.

Records to check on a Rage 128 or Trident boot: no `cursor refused` line;
`[trident] start ... hw_cursor=1 cursor=<page> cursor_refused=0` on a
Trident with a hardware cursor.

## Follow-ups (fx-followups7, 2026-12-07)

Items of the lead's review of this lane (`docs/directives/fx-followups7.md`):

- **L1 (evidence wording).** The E500's `MEM_CNTL` size (8 MiB, `vram=8192K`)
  is expected, not measured; see the note at the top of this file and the
  one before the records to check. No E500 log has a `[mach64] ddx start`
  record yet.
- **N1 (Rage 128).** `cursor_refuse` now selects Option "SWcursor" itself
  (`r128_ddx_software_cursor(true)`), so a refusal found at upload time also
  makes the next port of the load (a `r128_ddx_mode` reopen at another bpp)
  open without a hardware cursor, as the start and mode paths already did.
- **L2 (trap reservation).** `aperture_trap.h` keeps the size of a refused
  request (`refused_bytes`) when `vmm_reserve_mmio` fails or a request
  exceeds the reservation held. Each family that uses the trap clears it at
  the start of an attempt and, when the start fails with it set, names the
  cause: reason `aperture_trap_enomem` (Rage 128 `engine.reason` after the
  SWcursor restart and after a mode lease; Mach64 `ddx start` record and
  `fallback=firmware`; S3 ViRGE and Trident `start` record and
  `s->reason`) and a `trap_refused=<bytes>` field on the Mach64, S3 ViRGE,
  Trident and Rage 128 (`cursor refused`) records. A lost DDX on a crowded
  MMIO region is therefore diagnosable from the log.

Records (new field, always present): `[mach64] ddx start ... firmware_vram=<n>
trap_refused=<bytes>` (0 normally), `[s3virge] start ... trap_refused=<bytes>`,
`[display] native_mach64 phase=enter ... clock=<n>kHz trap_refused=<bytes>`,
`[trident] start ... cursor_refused=<n> trap_refused=<bytes>`,
`[rage128] cursor refused ... hw_cursor=<n> trap_refused=<bytes>` and, in a
mode lease that loses the trap, `[rage128] mode=<id> result=<e>
reason=aperture_trap_enomem trap_refused=<bytes>`.
