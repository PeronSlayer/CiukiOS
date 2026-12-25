# fx-hlblack — the Half-Life launcher stays black on a resident-primary lease

Directive `docs/directives/fx-hlblack.md` (2026-12-04 12:41). Worktree `wt/hlblack` from
`wt/beta-img53L` d3639f544. Written 2026-12-04. Host evidence only: no image, no QEMU, no
hardware access. The trial log was read in place (private, never copied); only record names
and numbers are quoted.

## 1. What the trial shows (package upd13f, 640x480x16 on the 1024x768 panel)

| record | meaning |
| --- | --- |
| `[display] mode=273 640x480x16 pitch=1280`, `present_lease=grant` | the lease and the native mode set succeed |
| `[user32] display phase=gdi-primary` | USER entered the **RAM back buffer** primary, not `gdi-resident-primary`: the kernel refused resident storage at that moment |
| `[accel] savage ... init_result=0`, `savage offscreen first=480 end=2048` | the accelerator finished its initialisation after that record |
| `[display] present2d method=flip generation=... row=480 pitch=1280`, `present_lease=first-frame ... path=resident`, `[user32] display phase=gdi-frame` | the first frame was a SHOW of the resident primary at row 480 |
| `present at=periodic path=resident ... bytes=0` for 86 s | every later frame was a SHOW of the same rows |
| `present_lease=compose desktop=1` / `desktop=0`, twice (the program's quit dialog) | the desktop composed and returned the screen |
| `gdi-primary-leave`, `gdi-refused-partial error=11`, `gdi-resident-window hwnd=<launcher>` | after the first return the launcher became a resident window |
| `gdi-halted error=22` after the second return | the presenter stopped for the rest of the lease |

The same order (`gdi-primary`, then `present2d method=flip ... row=608`) is in the same boot for
Quake III's 800x600x16 GDI phase. Its 1024x768x16 leases show the other timing: `gdi-primary`,
then `first-frame ... path=direct` (the accelerator was not ready when the grace period ended).

Package upd13c, same launcher: `gdi-primary`, `present flip=start method=engine row=480`,
`path=flip` / `flip-damage` with `bytes=614400`: 1600 RAM frames written into both pages and
flipped by the same `SavageAdjustFrame`. The resident primary did not exist yet.

## 2. Research

### 2.1 The display start of the trial machine's chip

- The chip is PCI 5333:8c2e. xf86-video-savage 2.3.9 (`third_party/xf86-video-savage-2.3.9/upstream`,
  <https://gitlab.freedesktop.org/xorg/driver/xf86-video-savage/-/tree/xf86-video-savage-2.3.9>)
  names it `PCI_CHIP_SUPSAV_IXCSDR` (`src/savage_pciids.h` 47) and matches it to
  **`S3_SUPERSAVAGE`** (`src/savage_driver.c` 173, 248), not to `S3_SAVAGE_MX`.
- `SavageAdjustFrame` (`savage_driver.c` 4048-4057) calls `SavageDoAdjustFrame(pScrn, x, y, FALSE)`
  unless the screen is the secondary of a dual-head pair. `SavageDoAdjustFrame` (4062-4123), untiled:
  `address = y*lDelta + (x - x%64)*Bpp`, rounded down to 32 bytes, plus `fbOffset`. The
  `S3_SUPERSAVAGE` IGA1 branch (4103-4107) writes `PRI_STREAM_FBUF_ADDR0` (MM81C0) = `0x80000000`
  and `PRI_STREAM_FBUF_ADDR1` (MM81C4) = `address & 0xFFFFFFF8`, in that order, and nothing else.
- `SavageSetGBD_PM` (`savage_accel.c` 910-1121, the SuperSavage mode-set half) sets CR67 bit 3 on
  both controllers ("stream processor MMIO address and stride register are used to control the
  primary stream"; clear, "standard VGA address and stride registers" would), CR65 bits 0-1
  ("load ps1 active registers as determined by MM81C0/81C4"), the stream strides from `lDelta`,
  and MM81C0 = `fbOffset`, MM81C4 = `0x80000000`. With CR67 bit 3 set the CRTC start registers
  (CR0C/CR0D/CR69) do not address the primary stream; upstream never writes them for a pan.
- Panel expansion is a property of the same controller: `savage_streams.c` 498-527 reads the
  expansion state and the factors from `HZEXP_FACTOR_IGA1`/`VTEXP_FACTOR_IGA1` (SR59/SR5B) to place
  the overlay on an expanded panel. The stream address is upstream of the scaler; upstream has no
  second register sequence for a mode smaller than the panel (`SavagePanningCheck` 4633-4648 only
  records `FPExpansion`).
- The Linux Savage DRM (`third_party/linux-savage-drm`: `savage_bci.c`, `savage_state.c`,
  `savage_drv.c`) contains no display-start program at all (no MM81C0/MM81C4, no CR69): it leaves
  the scanout to the DDX.
- Tiling: the fbdev owner selects `DisableTile` (`platform.c` 453, `engine_ddx.c` 126) and
  upstream forces it on SuperSavage (`ddx.c` 305 keeps that), so `lDelta` is the linear pitch and
  equals `device.pitch` (1280, 1600, 2048/4096).

### 2.2 Comparison with our flip

`savage_ddx_flip` (`src/kernel/drivers/video/s3savage/ddx.c`) is: engine idle
(`SavageEXASync`/`SavageAccelSync`), `SavageAdjustFrame(0, row)` — the upstream routine itself,
compiled from the vendor tree — then `VerticalRetraceWait`. The new host case
(`tests/host/savage_ddx_test.c` `ix_panel_flip`) records the register trace for 5333:8c2e, untiled,
at 640x480, 800x600 and 1024x768, 16 and 32 bpp, with and without panel expansion: exactly two
writes, MM81C0 = `80000000` then MM81C4 = `row*pitch`; the home flip writes `80000000` and `0`.
The address is the first byte of the row fbdev writes resident rows to
(`fbdev_resident_command`: row `dst.row + y` at `device.pitch`). Rows 480, 608 and 768 are
multiples of 32, the pitches are multiples of 32, the largest address (768 x 4096) is 3 MiB.

**Decision.** The Savage flip is the upstream sequence, step by step, on every mode the panel
shows; nothing in it is changed. No hardware record contradicts it (the upd13c launcher ran 1600
frames through the same call). What the records cannot show is the register state after a flip,
so the owner now writes one diagnostic record per shown page (section 4.3).

### 2.3 What Windows does with a display surface

- Microsoft Learn, `IDirectDrawSurface7::Restore`
  (<https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-restore>):
  a restored surface's memory is not restored; the owner redraws it.
- Microsoft Learn, `IDirectDraw7::GetGDISurface`
  (<https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-getgdisurface>):
  the GDI surface is the surface GDI draws on; the primary surface is the screen.
- Microsoft Learn, `WM_PAINT` / `RedrawWindow`
  (<https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-redrawwindow>): a
  window whose pixels were lost is invalidated and repaints.
- This is the Windows 95/98 behaviour (a V86 full-screen DOS session or a DirectDraw exclusive
  application returning the display makes USER repaint every window); it is not derived from the
  NT NTVDM architecture.

## 3. Cause (all in the common USER presenter, `sdk/win32/user32/display.c`, HEAD d3639f544)

The flip is not the defect. The rows it showed were never written.

1. **A back-buffered primary was presented as if it were the resident front** (the black screen).
   `primary_enter` takes the RAM back buffer when `gdi.resident_id` is 0 (record `gdi-primary`,
   line 883). `resident_begin` is refused while the accelerator initialises
   (`fbdev_resident_info`: `-EBUSY`/`-EOPNOTSUPP`), retries 100 ms later (line 602) and succeeds
   inside the 250 ms grace period. `primary_swap` then returns at once —
   `if (primary_root && gdi.resident_id) return 1;` (line 888) — because it takes the id as proof
   that the primary is the bound resident front. No pixel is copied or uploaded, and `gdi_submit`
   (line 1188) sends `CIUKI_PRESENT2D_SHOW` for an allocation the kernel placed in the offscreen
   rows and cleared (`display_present.c` 1363-1364, 1423-1428). Every later damage takes the same
   path. The 2D model with the accelerator ready at the grant never has this order, which is why
   the acceptance suites passed.
2. **A primary obtained after the first RAM frame showed only the next damage.** When the
   accelerator needs longer than the grace period the first frame is a `FRAME` at row 0
   (`path=direct`); the resident primary arrives later, cleared, in the offscreen rows, and the
   presenter composed only the pending rectangle onto it.
3. **A composition by the desktop loses every resident allocation and USER did not notice.**
   `compose()` calls `resident_forget()` (`display_present.c` 2388). Afterwards a primary operation
   answers `EAGAIN` and `resident_begin` gets a new, cleared primary; the presenter kept composing
   only damage onto it. A window that was resident kept its dead handle: its `COPY` into the
   primary answers `EINVAL` (missing source, `display_present.c` 1394-1395), `gdi_refused` counted
   eight of them (line 1237) and stopped the presenter: `gdi-halted error=22`. A readback of a
   dead handle (`resident_window_drop`, `primary_leave`) set `gdi.halted` as well and blocked the
   next grant's set-up.

The defect class is "USER shows resident rows that do not hold its picture". It is independent of
the display family: every family driver sees only `SHOW`, and a family without `flip` copies the
same unwritten rows to row 0 (`fbdev_resident_command`, the `copy_rect` branch). No family flip
path was changed.

## 4. Fix

### 4.1 `sdk/win32/user32/display.c`

- `primary_resident` records which storage the primary is. `primary_swap` skips only a bound
  resident front; a back buffer is copied to the lease shadow as before and, when a resident
  primary exists, the damage is uploaded with `CIUKI_PRESENT2D_WRITE` (with the front proof)
  before `gdi_submit` shows it. A resident path therefore presents by copy whenever the picture
  is in RAM.
- `resident_begin` marks a first primary of the generation (`resident_fresh`): the next
  composition is complete unless the program presents its own frames.
- `resident_begin` detects a lost generation: when the primary id changes it probes the former
  id with a one-pixel `READ` (`resident_handle_lost`); a DirectDraw flip keeps the former id
  alive, a kernel `resident_forget` does not. No ABI change.
- `resident_recover` (USER context, before the next composition): every resident window and a
  bound resident primary are detached without a readback, their RAM staging image goes back to
  the window surface, the windows are invalidated (`RedrawWindow` with
  `RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME`), and the next composition is
  complete. Until it runs, GDI draws are refused as transient so the cleared front is never read
  into the staging image.
- `gdi_compose`: a `COPY` from a window whose handle the kernel no longer knows starts the same
  recovery instead of counting towards the halt (at most three recoveries without a presented
  frame; after that the refusal counts as before).
- `resident_window_drop` and `primary_leave`: a failed readback of a lost handle abandons the
  allocation (staging image back, repaint) instead of halting; an engine fault (the handle still
  exists) keeps the previous behaviour.

### 4.2 Not changed

- The Savage flip and every other family's flip.
- The kernel's resident interface and ABI (`ciuki_present2d` stays 60 bytes).

### 4.3 Diagnostic record (`src/kernel/drivers/video/s3savage/`)

`savage_ddx_scanout_read` (two reads of MM81C0/MM81C4, never a fault) and, in the owner's
`display_flip`, one record per shown page and mode set:

`[accel] savage flip row=<n> pitch=<p> start=<row*pitch> mm81c0=<x> mm81c4=<y> read=<e> source=xorg-2.3.9-SavageDoAdjustFrame`

Expected on the trial machine at 640x480x16: `row=480 pitch=1280 start=00096000 mm81c0=80000000
mm81c4=00096000 read=0`. It decides nothing (driver rule 1); it tells a display start the chip
holds from a page nobody wrote.

## 5. Host evidence

See `build/codex/hlblack-report.md` for the commands and numbers. The regression
(`tests/host/win32/user32/hlblack_test.inc`, production USER and gdi32 against the independent
VRAM model) fails on d3639f544 at three points: the shown allocation is black after a late
resident primary (`hlblack_test.inc:29`), nothing is shown after a lost generation with resident
windows (`:75`, the halt), and a lost resident primary is black (`:116`).

## 6. Open, not changed here

- **Resident windows read the whole surface back for a CPU primitive.** `gdi_resident_read`
  (`sdk/win32/gdi32/resident.c`) reads the complete window from VRAM whenever an engine draw made
  the staging image stale, and the kernel's `READ` copies byte by byte from write-combined video
  memory. The trial has `syscall-slow ... name=Display op=513 action=9 ... ms=396` and
  `longest=Display:513:9:468` on the launcher's video thread while the launcher was a resident
  window. The back-buffered primary does not take this path. A separate lane.
- **The desktop composes the window surfaces while a window's current picture is in VRAM.** During
  `compose desktop=1` the desktop draws the lease holder's shared surfaces; a resident window's
  shared surface is as old as its move to VRAM. After this fix the picture returns with the
  repaint when the desktop gives the screen back.
- **DirectDraw attaches a late resident primary without an upload** (`sdk/win32/ddraw/resident.c`
  `dd_resident_ensure`, the `DDSCAPS_PRIMARYSURFACE` branch): a program that drew its primary
  through RAM frames before the accelerator was ready and then draws only parts of it would show
  the cleared rows around them. A flip chain is not affected (each back buffer is uploaded when
  it attaches). Not seen in a trial record.
- **Hardware confirmation of the flip itself.** The register sequence is upstream's; whether the
  panel shows the flipped page at 640x480 is read from the trial (section 4.3 record plus the
  launcher on screen), not from a model.
