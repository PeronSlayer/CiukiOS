# fx-hlmenu: Half-Life launcher menu on build 5aa45cc4, direct mouse route, transparency masks

Evidence: the trial-machine session of build 5aa45cc4 (integration `edcd37dd9`): the owner's
screenshot of the launcher's main menu and the session log `hl-menu-0928.txt`, both private and
read in place under `legacy/local/physical/5aa45cc4/`. Nothing from them is copied here; only
figures derived from them.

## What the session log shows

- hl.exe (`pe=36580dc5:00127000`) started with `load check=registry-once-applied`: the
  fx-hlplay-gl default (`EngineType=2`, `EngineGLDriver=Default`) was written before its entry
  point.
- The process stayed in the launcher for its whole life. Its only lease is the launcher's
  640x480x16 mode (`mode=273 format=2`, RGB565). No engine DLL was loaded (no `sw.dll`,
  `hw.dll`, `opengl32.dll` or `wineddraw.dll` demand), the engine window (`class=Half-Life`) was
  created hidden and never shown, and the session ended with the launcher's quit confirmation
  (`buttons=00000006`, then the lease revoke and `cds-restore`). **No game was started**, so this
  session says nothing about which renderer the game would use: `EngineType` is read by the
  engine loader only when a game starts (`fx-hlplay-gl.md`, binary analysis of `0x419ec0`).
- `game_us` 450-850 ms/s is the launcher itself: the main thread polls PeekMessage about 2,700
  times a second (`[3d] ops` 260.x and 512.9) inside its modal dialog loop, and the SysAnimate32
  playback thread (task 137) decodes the title AVI at 500-690 ms/s of user time.
- `[console] [desktop] lease ... route=no-pointer-window` for the first windows, then
  `route=unavailable` for the rest of the session, and no `[input] lease route=armed` record in
  any log of this boot.

## Defect 1: the direct mouse route never armed (desktop_us)

`desk_lease_route_state` reports `unavailable` only when `d->lease_route` is NULL, which
`desk_lease_route_tick` sets after an arm attempt fails with `-ENOTTY`, `-ENOSYS` or
`-EOPNOTSUPP`. The kernel handler exists (`grant_input_devctl`, `INPUT_LEASE_ROUTE`, fx-dinputdirect),
but the devctl system call (`syscalls_file.c`) routes to `grant_input_devctl` only the commands it
lists, and `INPUT_LEASE_ROUTE` was never added to that list: the request fell through to the
audio/file devctl and came back `-ENOTTY`. The desktop's first arm disabled the route for the
session, so every full-screen game since fx-dinputdirect kept receiving its mouse through the
desktop (the ~250 relayed messages a second fx-dinputdirect removed), which is the desktop's
110-140 ms/s during the launcher.

Fix: `INPUT_LEASE_ROUTE` is dispatched with the other input commands. Class check:
`tests/host/abi_devctl_unique.py` now also compares the `command==INPUT_*` cases of
`grant_input_devctl` with the commands the dispatcher routes to it; it reports
`INPUT_LEASE_ROUTE` on the old code and passes on the new.

## Defect 2: colour-to-monochrome masks of 16-bit and palette bitmaps

Since fx-hlplay round 2 a window that covers a 16-bit lease draws into a surface in the mode's
own layout, so `CreateCompatibleBitmap` on its DC returns a 16-bit bitmap, as on a Windows 98
16-bit desktop. The transparent-bitmap sequence every Windows program of the period uses
(Microsoft KB "How To Draw a Transparent Bitmap"; comctl32 animate's `ANIMATE_TransparentBlt`,
Wine 10.0 `dlls/comctl32/animate.c`) makes its mask with `SetBkColor(source, key)` and a SRCCOPY
BitBlt into a monochrome bitmap. Windows maps the key to the source's physical colour first;
Wine 10.0 `dlls/win32u/dibdrv/bitblt.c` (`get_pixel_color`) and `primitives.c`
(`convert_to_mono`) compare pixel values in the source's own encoding. gdi32 compared the
expanded pixel with the exact COLORREF, so a key that 5/6-bit channels (or an 8-bit palette)
hold only approximately matched no pixel: 42 of 64 mask bits wrong in the new host test on the
old code. The comparison is now made in the source's encoding (palette index or masked pixel
value); a layout without masks keeps the old comparison.

## Defect 3: opengl32 overflowed its stack record on every leased GL frame

fx-hlplay round 4 added a `format` word to `struct dd_lease` (`w/display_lease.h`, 8 words).
`w32_user_display_lease` clears and fills `sizeof(struct dd_lease)` bytes of the caller's record,
but opengl32 (`present.c`) kept a private 7-word `struct gl_lease`: `gl_present` (software
present) and `gl_mesa_lease` (the Mesa hardware path Quake III and Half-Life's hw.dll use) had
4 bytes of their stack frame overwritten on every lease call. The integration head's user32
GL fixture reports it (`AddressSanitizer: stack-buffer-overflow ... w32_fill ...
w32_user_display_lease ... gl_present`). Fix: opengl32 uses `struct dd_lease` itself; the host
stubs that mirrored the old 7-word record now mirror the 8-word one; the PE32 layout test of
USER's public headers asserts `sizeof(struct dd_lease) == 32` and the v5-v7 `u32_gdi` tail
(it still asserted the v4 size and failed at the integration head).

## Stale tests at the integration head

- `test_public_pe32_layout` asserted the v4 `u32_gdi` size (48); fx-hlplay made it v7 (60).
- fx-deskaccel's ScrollDC check expected no SCROLL while a DC is held; fx-hlplay publishes a
  held DC's drawing (Wine 10.0 `dce.c` `flush_window_surfaces`), its scroll with it. The check now
  asserts exactly one SCROLL in total.
- The GL fixture includes `fbdev.c` (static `flip` state) and `s3savage/owner.c` (static
  `flip` hook) in one unit and did not compile; the hook is now `page_flip`.
- The DirectDraw indexed PE replay did not link since fx-hlplay round 2 (gdi32 imports
  `HeapCreate`/`HeapAlloc`/`HeapFree`/`HeapDestroy`); its stub kernel now answers `HeapCreate`
  with NULL, so gdi32 keeps the services allocator the replay counts.

## The menu drawing

Observed on the screenshot: the background is complete, the owner-drawn buttons of the left
column are absent, the help texts of the lowest four rows are present and those of the upper
rows absent, and the title band (the SysAnimate32 control playing the title AVI) shows the
animation over a background whose texture does not line up with the rest of the screen.

Checked on the host, all passing at the integration head:

- `tests/host/win32/user32/user32_test.c` `hl_menu_run` (new, RGB565 and XRGB1555): the
  launcher's window covers a 640x480x16 lease and becomes the primary window; a child button
  drawn with a SRCCOPY BitBlt from an 8-bit bottom-up bitmap in its own DC, at its own offset,
  reaches the back buffer and the screen copy the kernel reads; a 640x100 title child drawn
  three times with SetDIBitsToDevice of bottom-up 8-bit frames lands at its offset with the right
  row order; the button survives the animation.
- The SRCCOPY row path is bit-for-bit equal to the per-pixel engine for every layout pair
  (`copyrows_test.c`), and the kernel's page flip keeps both pages equal to the source for
  damaged frames (`display_present_frames_test.c`).

So the generic DirectDraw/GDI paths the lead suspected (held DC drawing, back-buffer swap, row
pitch, 555/565 layout, flipped pages) reproduce correctly on the host. The difference between the
working upd12a screenshot and this one is not established either: the upd12a picture is the
Video modes submenu, which has no SysAnimate32 control and whose buttons drew correctly; this one
is the main menu, which has it. The launcher binary is not available here, so the main menu's
exact drawing sequence (owner-draw code, the animate control's rectangle and style, the brush its
WM_CTLCOLORSTATIC returns) cannot be replayed. The records below decide it on the trial machine.

One more flip-related finding, not changed here: the SSH screenshot and `W32_DISPLAY_CAPTURE`
read rows from row 0 (`fbdev_capture_rows`), while a flipping lease may show its second page.
A screenshot taken during a flip is one frame older than the screen; the two pages differ only
by the last frame's damage, so it does not explain missing controls.

## Sources

- Microsoft Learn, [SetBkColor](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-setbkcolor)
  and [BitBlt](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-bitblt)
  (colour to monochrome: pixels matching the background colour become white).
- Wine 10.0 [dlls/win32u/dibdrv/bitblt.c](https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/dlls/win32u/dibdrv/bitblt.c)
  (`get_pixel_color`) and [primitives.c](https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/dlls/win32u/dibdrv/primitives.c)
  (`convert_to_mono`, `rgb_to_pixel_colortable`).
- Wine 10.0 [dlls/comctl32/animate.c](https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/dlls/comctl32/animate.c)
  (`ANIMATE_PaintFrame`, `ANIMATE_TransparentBlt`, `ANIMATE_EraseBackground`).
- `docs/validation/fx-dinputdirect.md` (the route), `docs/validation/fx-hlplay-gl.md`
  (`EngineType`), `docs/validation/fx-hlplay-soft.md` (primary surface, flips).
