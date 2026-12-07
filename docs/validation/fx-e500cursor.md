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
    (`MEM_CNTL` size 11, the E500's `vram=8192K` in
    `docs/validation/fx-gap61-mach64ddx.md`; the boot-148 log ends before the
    `[mach64] ddx start` record, so `MEM_CNTL` itself is not in the log).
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

```
[mach64] ddx start result=0 reason=active chip=4c4d class=21 vram=8192K mode=1024x768x24 pitch=3072 kept=1 panel=<id> 1024x768 clock=<~65000>kHz bios=<size>/c0000 refclk=<n>kHz cursor=1@7ffc00 mmio=<BAR2> cpio=<BAR1> wake=<0|1> arena_peak=<n> cursor_page=7ff000 hw_cursor=1 cursor_refused=0 firmware_vram=8323072
[accel] mach64 ready=1 quarantine=0 cpu_ready=1 ...
```

No `[mach64] cursor refused` line is expected; if one appears, the desktop
still starts with the software pointer and the line carries the port's offset,
image address, the mapped page, `video_ram` and `firmware_vram`.
