# ddraw8b: 8-bpp DirectDraw, round 2

Follows round 1 (`ddraw8`, Worms Armageddon black screen, T23 upd12f; merged as `c26b16f16`).
Directive frame: `docs/directives/fx-hlplay.md` (in git history) (generic fixes, no per-title shims). Host
evidence only; no image has been built from this state yet.

## 1. Native Savage 8-bpp mode for Win32 present leases

### Sources

- xf86-video-savage 2.3.9 (`third_party/xf86-video-savage-2.3.9/upstream/src/savage_driver.c`):
  - `SavagePreInit` sets `pScrn->rgbBits = 8` for depth 8 (lines 1196-1197).
  - `SavageScreenInit` installs the colormap with `xf86HandleColormaps(pScreen, 256, pScrn->rgbBits,
    SavageLoadPalette[Savage4], ...)` (lines 3458-3462).
  - `SavageSetVESAMode` writes SR1B = 10h after the BIOS mode set, "Enable gamma correction, set CLUT
    to 8 bit" (line 2533). BIOS modes are therefore 8-bit-DAC modes under the DDX too.
  - `SavageLoadPalette` writes 3C8h (index), then 3C9h three times (R, G, B) per entry, with no wait
    (lines 4206-4250). `SavageLoadPaletteSavage4` waits for vertical retrace first (lines 4289-4310).
- xf86cmap.c (X server): `CMapSetColormap`/`CMapRefreshColors` call the driver's `LoadPalette` for a
  PseudoColor screen with entries scaled to `sigRGBbits`. The VESA port does the same scaling in
  `vesa_ddx_palette` (`src/kernel/drivers/video/vesa/ddx.c`).
- IBM VGA DAC: 3C7h sets the read index; each entry reads back as three 3C9h reads.
- DirectX 6 SDK, `IDirectDrawSurface::SetPalette`: "on a primary surface ... the palette of the display
  hardware". `IDirectDrawPalette::SetEntries` changes the hardware palette of an 8-bit primary.

### Decision and implementation

- `display_mode_provider` (kernel-internal `display_driver.h`) gains two optional hooks:
  `lease_prepare` and `lease_palette`.
- `display_set_impl` passes an 8-bpp delegated lease to a native provider only when the provider has
  both hooks. It calls `lease_prepare` for that lease. 16/32-bpp leases keep `prepare`, with no change.
- Savage (`s3savage/platform.c`):
  - The 8-bpp lease has its own counter, `strikes8`, with a limit of 1 (`LEASE8_STRIKES`). It is
    charged by any failure of such a transaction: begin, DAC verification, a DAC load during the lease,
    or a failed return (`complete(false)`).
  - The session `strikes` (limit 3, which also gates the 16/32-bpp leases of Quake III and Half-Life)
    are never charged by an 8-bpp lease transaction.
  - After the first failure, `lease_prepare` answers -EOPNOTSUPP. The display service treats that as
    a clean refusal, and the video BIOS sets the mode (the fx-ddraw8 VBE path).
  - A begin failure that LeaveVT rolls back cleanly already falls back to the video BIOS for the same
    request (`native-failed-firmware-vbe`).
  - `platform_tuple` gives 8-bpp scanouts fbdev's RGB332 index layout, which fbdev requires to commit
    the published lease.
  - At begin, the system palette is scaled to the DAC precision SR1B reports, loaded through the
    upstream `LoadPalette`, and read back through 3C7h/3C9h. A mismatch gives
    `step=palette-verify ... error=-5` and qualifies the path as failed.
  - Before this change the 8-bpp system palette was loaded unscaled (six-bit values) into an 8-bit
    DAC, at a quarter of its brightness.
  - A six-bit DAC (SR1B bit 4 does not stick) is accepted for the lease and loaded at six bits. The
    DOS full-screen path keeps its 8-bit requirement (`indexed_dac_bits = 8`).
  - `savage_display_lease_palette` claims only the VGA ports, the legacy window and the MMIO registers.
    It never touches the framebuffer that fbdev holds. It loads the entries through `SavageLoadPalette`
    and releases at once. Nothing in it yields, and the kernel is non-preemptible
    (`docs/design/execution-abi.md`), so no mode transaction can interleave. `display.c` also refuses
    it while `switching`.
- `display_present_palette` (`display.c`) routes the DAC load. A lease that a native provider set goes
  to that provider (`path=native-dac`). A BIOS lease keeps VBE 4F09h (`path=vbe-4f09`).

## 2. CopyImage(LR_CREATEDIBSECTION)

- Source: Wine 10.0 `dlls/user32/cursoricon.c`, `CopyImage` (lines 2242-2408), plus Microsoft's
  CopyImage documentation.
- A DIB section source keeps its header and colour table (or masks). Any other source gets a BI_RGB
  header of its own depth and the colour table from GetDIBits.
- The size is cx x cy; zero keeps the source's dimension.
- The pixels are copied with GetDIBits/StretchDIBits, in HALFTONE mode above 1 bpp, when the source is
  a DIB section, monochrome, or of the display's depth. LR_COPYDELETEORG deletes the source.
- Wine's `dibdrv_PutImage` (`win32u/dibdrv/bitblt.c` 990-1007, `matching_color_info` 898-925) copies
  bits unconverted when the colour tables match and nothing is stretched, whatever the stretch mode.
  CiukiOS's SRCCOPY row path (`gdi32/dib.c gdi_dib_copy_prepare`) kept indices only in COLORONCOLOR
  mode. It now keeps them for any unstretched same-table copy. Before, an exact copy folded duplicate
  palette entries.

## 3. LoadImage with a requested size

- Source: Wine 10.0 `BITMAP_Load` (lines 1998-2125), `is_dib_monochrome` (156-193) and
  `create_color_bitmap` (48-54).
- A non-zero cx/cy that differs from the file's size creates the bitmap at the requested size:
  - with LR_CREATEDIBSECTION, a DIB section in the file's format with BI_RGB (BI_BITFIELDS is kept);
  - otherwise, a monochrome bitmap for a black/white 1-bpp DIB, or else a display-compatible bitmap.
- The file's pixels are drawn into it with StretchDIBits, in HALFTONE above 1 bpp. A top-down DIB
  stays top-down.
- The file's own size takes the round-1 path, which keeps indices as stored.

## 4. Cost of the palette call per fade step, and batching

| Path | Cost per palette call |
| --- | --- |
| Host kernel call (copy, table, DAC entries; display_present_frames_test) | about 150 ns (1 entry) to 1.15 us (256 entries) |
| VBE route (xf86-video-vesa 2.3.0 `VESALoadPalette`, vesa.c 1310-1338) | one `VBESetGetPaletteData(..., wait_retrace = TRUE)` per contiguous run: one INT 10h 4F09h with BL = 80h, which waits for vertical retrace (up to one refresh, 16.7 ms at 60 Hz) |
| Native Savage route | 3 x count + 1 port writes, plus the SR21/SR47 CLUT select; no wait on the non-Savage4 path |

Before this change every `SetEntries` on the primary was one kernel call and one DAC load. A
per-entry fade of 32 steps cost 8192 VBE calls, which is minutes of retrace waits.

Changes:

- `sdk/win32/ddraw/surface.c dd_palette_update` records the union of the changed entries. `dd_present`
  loads them once per frame slot, with the frame. If the slot is not due, the 1 ms pacing tick loads
  them.
- The kernel runs one DAC loader at a time per lease. A SetEntries that arrives during a load widens
  the dirty range. The running loader takes that range on its next pass, from the current table. This
  makes loads reach the DAC in update order, so the last table always arrives. Round 1 could load two
  concurrent callers out of order.

Measured on the host model (`engine palettes`), for the same fade: 8192 calls before, 32 after.

## T23 records to check

Worms Armageddon, 640x480x8 (mode 257) on the SuperSavage/IX:

- `[display] mode_path mode=257 path=native-driver result=0`
- `[savage-ddx] step=colormap mode=257 bpp=8 kind=system-palette error=0 dac_bits=8`
- `[display] present_lease=grant ... mode=257 ... format=4`
- `[display] present_lease=palette token=<t> path=native-dac first=<f> count=<n> result=0`
- `[savage-ddx] step=leave_vt mode=257 error=0 ...`
- at the revoke: `[display] present_lease=palette-summary token=<t> loads=<n> result=0`

Fallback lines (8-bpp only):

- `[savage-ddx] step=palette-verify ...`, `[savage-ddx] step=lease-palette ...`, or
  `[savage-ddx] step=lease8-disabled where=<w> mode=257 error=<e> path=firmware-vbe`
- then the next 8-bpp lease shows `path=firmware-vbe` and `path=vbe-4f09`

A later Quake III or Half-Life lease must still show `path=native-driver`.
