# fx-hlblack2 — the rest of the resident-presentation class

Directive `docs/directives/fx-hlblack2.md` (2026-12-04 14:09). Worktree `wt/hlblack2` from
`wt/hlblack` 745cc7431. Written 2026-12-04. Host evidence only: no image, no QEMU, no hardware
access. The trial log was read in place (private, never copied); only record names and numbers
are quoted.

fx-hlblack (`docs/validation/fx-hlblack.md`, section 6) fixed USER's resident primary and left
three defects of the same class open. The class is: **a consumer shows, reads or hands over a
picture that is not the current one, because the current one lives in another store** (video
memory, a RAM staging image, a lease-format buffer, a window surface, the other flip page).

## 1. What the trial shows (package upd13f)

| record | meaning |
| --- | --- |
| `[win32] syscall-slow pid=39 ... name=Display op=513 action=9 ... ms=396`, `ms=468`, `ms=420` (three in two seconds), `longest=Display:513:9:468` | the launcher's video thread (a resident window at 640x480x16) spent 0.4 s in one `W32_DISPLAY_SURFACE` call: the whole-window `READ` |
| `present_lease=first-frame ... path=direct` on the 1024x768x16 leases, `path=resident` on the 640x480 and 800x600 ones | resident storage begins before or after the first RAM frame, depending on how long the accelerator's initialisation takes |
| `present_lease=compose ... desktop=1` / `desktop=0`, eight records | the desktop composed the launcher's windows four times (its quit dialog) |

No `present flip=start` record is in this boot: the RAM page flip did not run before resident
storage there. It did in package upd13c (same launcher, `present flip=start method=engine
row=480`).

## 2. Research

### 2.1 Windows 98: one screen surface, and who keeps it coherent

- Microsoft Learn, `IDirectDrawSurface7::Lock`
  (<https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-lock>):
  Lock "obtains a pointer to the surface memory", waits for the accelerator, and "GDI blit
  functions also silently fail when used on a locked video memory surface"; the lock holds the
  Win16Mutex until Unlock. A program reads and writes the video memory itself; there is no second
  copy that could differ.
- Microsoft Learn, `IDirectDrawSurface7::GetDC`
  (<https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-getdc>):
  "GetDC uses an internal version of the Lock method to lock the surface. The surface remains
  locked until ReleaseDC is called." GDI then draws on the same memory.
- Windows 95 DDK, DIB engine, `DIB_BeginAccess`
  (<https://techshelps.github.io/MSDN/WIN95DDK/HTML/S287E.HTM>): "Grants direct access to the
  frame buffer or excludes the cursor from the given rectangle" (`FB_ACCESS`, `CURSOREXCLUDE`),
  paired with `DIB_EndAccess`. The DIB engine and the minidriver's accelerated primitives draw on
  the same frame buffer; the access bracket is per rectangle. "Using the DIB Engine"
  (<https://techshelps.github.io/MSDN/WIN95DDK/HTML/S27C7.HTM>): the engine needs a packed-pixel
  frame buffer it can address.
- Microsoft Learn, `IDirectDrawSurface7::Restore` and `WM_PAINT`/`RedrawWindow` (cited in
  `docs/validation/fx-hlblack.md` 2.3): a lost surface's memory is undefined, its owner redraws
  it; a window whose pixels were lost is invalidated and repaints.
- This is the Windows 95/98 model (GDI, the DIB engine and DirectDraw in one address space on one
  frame buffer). It is not derived from the NT NTVDM or the NT display driver model.

**What follows for CiukiOS.** Windows has one store, so "the current picture" needs no
definition. CiukiOS has several (the kernel's resident rows, the RAM staging image GDI draws
software primitives on, the window surface the desktop composes, the two pages of a RAM flip).
Each fix below makes one of them follow the others at the moment they diverge, or names exactly
the rectangle in which they differ, instead of a whole-surface transfer or nothing.

### 2.2 Reading video memory

- Linux v6.6 `arch/x86/lib/iomem.c`, `string_memcpy_fromio`
  (<https://github.com/torvalds/linux/blob/v6.6/arch/x86/lib/iomem.c>): one byte if the I/O
  source is odd, one word if it is not 4-byte aligned, then `rep_movs` (`rep movsl` and the
  tail). The I/O side is aligned, the bulk goes in 32-bit loads.
- The kernel's resident `READ` (`src/kernel/drivers/fbdev.c` 4008-4010 at 745cc7431) loaded one
  byte per iteration through a `volatile uint8_t *`: 614400 bus reads for 640x480x16 from
  write-combined or uncached video memory. The trial's 396-468 ms are that loop plus the two
  copies around it (band, user).

### 2.3 The kernel's resident operations (as implemented, `src/kernel/core/display_present.c`)

- `CREATE` of the primary returns the existing one or allocates a new one; a new one in the
  offscreen rows was cleared (1423-1428).
- `resident_frame_home` (1566): a RAM `FRAME` under resident state copies the primary to row 0,
  shows row 0 and writes the frame's damage there.
- `flip_stop` (791) homes a RAM page flip: row 0 is shown again and "may be a frame old" (the
  frame path then writes its next frame whole, 1706-1711; under resident state it took the
  handoff branch instead, 1666, and wrote only the damage).
- `compose(first)` (2388) forgets every resident allocation; `admission` (852) answers every
  later request of the holder `EAGAIN` until the desktop returns the screen.
- `READ`/`WRITE` move at most `FBDEV_NATIVE_BAND_BYTES` per engine call, through a pinned user
  range.

## 3. Causes (line numbers of 745cc7431)

1. **A new primary did not hold the screen's picture.**
   - Kernel: `display_present.c` 1423-1428 cleared a new offscreen primary although row 0 already
     showed frames. Its first `SHOW` displays those rows. Worse than the directive states: with
     USER's presenter creating the primary (it retries `CREATE` every 100 ms) while a program
     presents partial RAM frames, the next `FRAME` copied the cleared primary over row 0
     (`resident_frame_home`) and wrote only the damage: a black screen around the dirty
     rectangle until the program's next whole frame.
   - Kernel: after a RAM page flip stopped by resident storage, row 0 could be a frame old and
     the next `FRAME` was partial (1666).
   - DirectDraw: `sdk/win32/ddraw/resident.c` 26 attached a late primary as stale without
     uploading what the program had drawn in RAM; `dd_surface_ready` (`surface.c` 398) attaches
     at every Lock and Blt, and the Lock's readback (`surface.c` 1015) then replaced the
     program's own picture with the primary's rows.
2. **A whole-surface readback for a software primitive.** `sdk/win32/gdi32/resident.c` 78 and 97
   marked the staging image stale after every engine fill or copy; `gdi_resident_read` (50-51)
   then read the complete surface. A binding always started stale (38), although USER had just
   uploaded the staging image. The kernel moved it byte by byte (`fbdev.c` 4008-4010).
3. **The desktop composed window surfaces that were not current.** A resident window keeps "its
   shared XRGB surface for desktop handback" (`sdk/win32/user32/display.c` 651-653) and a primary
   publishes nothing when it leaves (882-884); neither is updated while the picture lives in
   video memory or in the lease-format buffer. `desk_v3_present_update`
   (`apps/desktop/client.c` 6804) pauses the lease and composes those surfaces. USER had no way
   to notice: every answer during the composition is `EAGAIN`, which it treats as a busy frame.

## 4. Fixes

### 4.1 The primary is the screen (kernel, `src/kernel/core/display_present.c`)

- A new primary allocated in the offscreen rows starts as an engine copy of row 0
  (`CIUKI_PRESENT2D_COPY`, the operation `resident_preserve_row0` already uses), not as cleared
  rows. Row 0 is the scan-out at that point: no resident `SHOW` can have run without a primary
  (it would own slot 0), `flip_stop` homed a RAM flip, and a RAM `FRAME` under resident state
  homes too. The clear stays in two cases: an epoch loss inside the same call (the former
  scan-out row is not known there) and software gamma (row 0 then holds converted pixels and the
  primary raw ones). Offscreen allocations are cleared as before.
- `flip_stale`: resident storage that stops a running RAM page flip marks row 0 as possibly a
  frame old; the next RAM `FRAME` is written whole and clears the mark. A resident `SHOW` does
  not clear it (it shows what its consumers wrote, not the program's RAM picture).
- No ABI change: `ciuki_present2d` and the action set are unchanged.

### 4.2 DirectDraw (`sdk/win32/ddraw/resident.c`, `surface.c`, `internal.h`)

- `dd_damage` records the lease (token, generation) during which CPU drawing reached a primary
  that had no resident storage. When `dd_resident_ensure` later attaches that primary in the same
  lease generation it uploads the staging image whole (`CIUKI_PRESENT2D_WRITE`), as the
  program's next whole RAM frame would have (`DD_WHOLE_REFRESH_NS`); a failed upload leaves the
  surface non-resident. A primary the program never drew in RAM still takes the shared image as
  it is (the existing rule, kept: "attaching another consumer must not replace the shared image").
- The new-versus-existing question of the directive is answered in the kernel (4.1), where it is
  known; DirectDraw decides only by what it knows itself (its own RAM drawing). A probe was not
  usable here: before `CREATE` there is no handle to probe, and after it a new and an existing
  primary answer alike.

### 4.3 GDI staging image (`sdk/win32/gdi32/resident.c`)

- The stale state is a rectangle (empty: current). An engine fill or copy that succeeded is
  repeated in the staging image, RAM to RAM (`mirror_fill`, `mirror_copy`): the next software
  primitive reads nothing back. A copy whose source's staging image is itself stale in the source
  rectangle cannot be repeated; its destination rectangle is added to the stale rectangle.
- `gdi_resident_read` reads only the stale rectangle. A stamp change (another consumer presented
  on the shared primary) and a refused upload still make the whole image stale.
- The attach notification can answer 2: "video memory is a copy of this staging image". USER
  answers it after seeding a window or the primary (`display.c` `resident_gdi_call`), so a new
  binding does not start with a whole readback. DirectDraw answers 1 as before (its staging image
  is unknown until the first readback).
- The private interface is unchanged in shape (same callback, same operations).

### 4.4 Kernel READ (`src/kernel/drivers/fbdev.c`)

`vram_read_row`: bytes up to the source's 4-byte alignment, 32-bit loads, the tail in bytes
(Linux `string_memcpy_fromio`). The mapping, the band size and the checks are unchanged.

### 4.5 The desktop's composition (`sdk/win32/user32/display.c`)

- `desktop_composes`: a one-pixel `READ` of handle 0 without a front proof. `admission` runs
  first, so `EAGAIN` means a composition (or its transfer), and outside one the answer is
  `EACCES` before any engine work. It runs after any `EAGAIN` answer, at most every 250 ms while
  a picture lives outside its window surface, and every 100 ms during a composition
  (`u32_display_gdi_due` wakes an idle message wait for it). No ABI change.
- When a composition is found: every resident window and a bound resident primary are detached
  without a readback (the staging image is current, 4.3), a back-buffered primary leaves, every
  picture returns to its window surface, the whole surface is reported as damage (`DESK_DAMAGE`)
  and the windows are invalidated. USER presents nothing until the composition ends; drawing goes
  to the window surfaces and reaches the desktop as ordinary damage.
- When it ends: the resident lookup is forced, the next composition is complete, windows become
  resident again. Records: `display phase=gdi-desktop-composes ... result=1` and `result=0`.
- `resident_abandon` (also the fx-hlblack recovery) now reports the whole window as damage.

### 4.6 Not changed

- Every family's driver: they see the same `FILL`, `COPY`, `WRITE`, `READ`, `SHOW`.
- The desktop (`apps/desktop`) and the wire protocol.
- `sdk/win32/user32` files other than `display.c`.

## 5. Proven against every family's driver model

The fixes are in the common layers; the family gate
`tests.host.test_presenter_display.PresenterTests.test_resident_primary_families` runs the
production presenter and fbdev against each registered provider's model, and
`test_fullscreen_lifecycle_families` / `test_window_present_families` the lifecycle. Results in
`build/codex/hlblack2-report.md`.

## 6. Open, not changed here

- **Latency of 4.5.** USER learns of a composition from the first refused request or the 250 ms
  watch; until then the desktop shows the window surfaces as they were. A notification from the
  kernel or the desktop before the composition starts would remove that interval; it needs a
  protocol or ABI addition.
- **A DirectDraw exclusive primary during the desktop's composition.** The program's picture is
  in DirectDraw's surfaces; the window surface the desktop composes holds whatever GDI drew.
  Windows 98 shows the desktop there and the program restores its surfaces afterwards
  (`IDirectDrawSurface7::Restore`). Not changed.
- **A DirectDraw primary still reads whole on every Lock and on every GDI call through its DC**
  (`dd_resident_read`: the shared primary may hold USER/GDI pixels). The READ itself is faster
  (4.4); a damage stamp per consumer would bound it. A separate lane.
- **Software gamma** keeps the cleared start of a late primary (4.1).
- **Hardware confirmation.** The READ's time on write-combined video memory and the seeded
  primary on the panel are read from the trial records listed in the report, not from a model.
