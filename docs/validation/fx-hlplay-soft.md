# fx-hlplay Lane B (fx-hlplay-soft): Half-Life software renderer and system load

Directive: `docs/directives/fx-hlplay.md` (in git history), Lane B. Status: round 1 host-tested on
2026-11-18, round 2 (frame copies, allocations), round 3 (no tearing, VM commit/decommit,
direct present for every layout) and round 4 (page flip at the vertical retrace, native
16-bit lease format, kept pages under memory pressure, odd pitches and scales, reserved bits)
host-tested on 2026-11-19; the T23 records to check are at the end of each round.

Evidence: the upd12a trial logs in `legacy/local/physical/hl-upd12a-2242/`, read in
place. Only the figures below are taken from them.
- `ciuki-logs.txt`: the Half-Life session.
- `ciuki-logs-close.txt`: the same boot, continued to uptime 505 s.
- `hl2.png`: the screenshot.

The profile pages were mapped with `llvm-objdump` on the builtins of the image build
(`build/apps/win32` of the beta-img53L worktree, version build 740e66d3a).

## Findings from the log

**The renderer path.**
- pid 23 (`hl.exe`, PE stamp 36580dc5) never loaded `hw.dll`, `opengl32.dll` or
  `dinput.dll`.
- DirectDraw set the 640x480x16 mode (`[ddraw] enum-modes`, lease mode 273).
- No DirectDraw frame reached the lease during play. The frames went through **GDI**:
  - during play, the hot pages of `[3d] prof` are gdi32 `w32_dib_validate`/`w32_dib_rgb`/
    `w32_dib_encode`/`w32_dib_put`/`w32_gdi_rop3` (0x703a1000) and `w32_dib_blt`
    (0x703a2000), together 50-60 % of the samples;
  - `StretchBlt`/`BitBlt` (0x703b0000) and the clip-region functions follow.
- This is the SciTech MGL windowed DC of the Quake lineage:
  - [WinQuake `vid_win.c`](https://raw.githubusercontent.com/id-Software/Quake/master/WinQuake/vid_win.c)
    creates `windc = MGL_createWindowedDC(mainwindow)` once per mode;
  - it keeps that DC across frames and blits each frame from a memory DIB DC.

**The drawing defect (item 1).**
- Only 78 lease frames were presented in 43 s, about 2 a second, mostly 640x100 partial
  rectangles (`[display] present ... frames=78`).
- USER publishes a window's drawing only when the DC is released.
  - The bridge returns the damage at `ReleaseDC`.
  - `paint.c` `flush()` skipped every window that still had a DC held (`w->dcs`).
- A program that keeps its window DC, as MGL/Quake and every `CS_OWNDC` window do,
  therefore never put its frames on the screen. The screen showed only the pixels that
  unrelated repaints happened to publish.
- On Windows 98, GDI output to a window DC is on the screen at once.
- Wine 10.0 publishes a window surface while the DC stays held:
  - [dibdrv/dc.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/win32u/dibdrv/dc.c)
    `#define FLUSH_PERIOD 50 /* time in ms since drawing started for forcing a surface
    flush */`. `unlock_surface` calls `window_surface_flush` once that period has passed;
  - [dce.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/win32u/dce.c)
    `flush_window_surfaces(idle)` publishes every surface when the thread is idle.
- The blurred "Modalità video" title in `hl2.png` is consistent with this defect: an
  intermediate frame of the launcher's animated title stayed on the screen. This is not
  proven, because the launcher binary is not available. Check it on the T23.

**The authored DirectDraw.**
- It only sets the mode and owns the cooperative window here, so none of its
  Lock/Flip/565/555 paths carried the defect.
- Its `ReleaseDC` presents (`surface.c` `release_dc` -> `dd_present`).
- The owner's rule "move the whole class to the Wine path" therefore does not apply.
- That path also stays blocked for a 640x480 CPU flip chain on the Savage (fx-hlfix
  round 3: a 1024x512 RGB565 texture is above the Mesa Savage limit).

**The cost of the copy path (item 2).**
- Each 640x480 frame ran through the generic per-pixel engine
  (`gdi_dib_blt_covered`). For every pixel it ran:
  - the clip callback;
  - `sample()`;
  - `w32_dib_rgb` (byte loop and mask loops);
  - `w32_dib_encode`;
  - `w32_gdi_rop3`;
  - `w32_dib_put` (read-modify-write).
- On this host that is 4.8 ms per frame (scalar -O2). On the Pentium III it is many
  times more.

**The launcher's PeekMessage loop (item 2).**
- Thread #93, the main thread, ran an empty PeekMessage loop of about 2,700 calls a
  second at 300-650 ms/s, beside the engine thread #98.
- Each empty peek made about 10 W32 calls:
  - three `W32_SVC_SESSION` (op 512.9: 8,083 of 28,082 calls in one second);
  - two `GET`, two `MARK`, one `SELECT`, one `INPUT_IDLE`;
  - it never yielded.
- Windows yields on an empty PeekMessage:
  - ReactOS `co_IntGetPeekMessage` calls `IdlePing(); ... ZwYieldExecution();` when
    `!(RemoveMsg & PM_NOYIELD)`
    ([message.c](https://raw.githubusercontent.com/reactos/reactos/master/win32ss/user/ntuser/message.c));
  - Wine 10.0 `NtUserPeekMessage` calls `flush_window_surfaces(TRUE)` and then
    `NtYieldExecution()` when no message is found
    ([message.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/win32u/message.c)).
- Microsoft documents `PM_NOYIELD` only in terms of WaitForInputIdle
  ([PeekMessageA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-peekmessagea)).

**The desktop's load during the lease (item 2).**
- `desktop_us` follows the input count. Examples:
  - `inputs=470` per 2 s with `desktop_us` 268-278 ms/s;
  - `inputs=0` with 45-65 ms/s.
- The fx-dinputdirect route did not help for any game, Quake III included: the boot has
  no `[input] lease route=armed` record. That commit is in upd12a, and the image SDK
  defines `INPUT_LEASE_ROUTE`.
- The desktop recorded neither its refusal nor which arming condition failed, so the
  cause cannot be read from this log.
- Half-Life also uses window messages for keys. On Quake's default path it reads the
  mouse with `SetCapture`, `ClipCursor` and `GetCursorPos`/`SetCursorPos`; DirectInput
  is used only with `-dinput`
  ([in_win.c](https://raw.githubusercontent.com/id-Software/Quake/master/WinQuake/in_win.c)).
- No `dinput.dll` was loaded by pid 23.

**Starvation of the network (item 2).**
- Every hl.exe thread runs at the foreground base 9:
  - `[cpu] task=hl.exe#98 class=2 base=9`;
  - this is R2's policy, after Pietrek's Win95 figures (normal class 7 in the
    background, 9 in the foreground; `docs/design/win98-class-resource-management.md`).
- The kernel's socket workers were created at P_NORMAL (base 7), like sshd:
  - `net-sockets` and `net-control`, created in `sys_arch.c` `sys_thread_new`;
  - only `tcpip_thread` was in the device band.
- Against a CPU-bound base-9 thread they ran only on the 100 ms starvation dispatch.
  Every sshd byte crosses them twice, so scp fell to 1-2 KB/s.
- In Windows 98 the Winsock transport providers are kernel-mode VxDs. Windows 98
  Resource Kit, ch. 29:
  - `Vtcp.vxd` is the TCP/IP module;
  - `Wsock2.vxd` gives "Kernel mode support for Windows Sockets 2.0 compatible transport
    service providers";
  - `Afvxd.vxd` gives "Kernel mode support ... exposing TDI interface".

**The self-close (item 3).**
- pid 23 exited normally at 336.7 s: `[win32] exit pid=23 code=00000000 reason=normal`.
  There was no crash, no kill and no attempt to relaunch.
- The exit followed Half-Life's own OK/Cancel message:
  - text from `HL_Res.dll` string tables #15/#16, buttons `0x6`, created at 332.2 s;
  - answered IDOK at 334.2 s;
  - after it, the engine window and the launcher closed.
- From 324 s to 332 s there was no input at all (`inputs=0`, `inputs=1`).
- The dialog and its answer came with only 4 and 3 input events, and no pointer motion.
  A user moving to the OK button produces many motion events.
- This fits two key presses, or the phantom USB button events of `fx-phantomclick`
  (reported on the same image). It is not a Win32-layer fault.

## Changes

1. **GDI SRCCOPY row path.**
   - Files: `sdk/win32/gdi32/dib.c` `gdi_dib_copy_prepare`/`gdi_dib_copy_rect`, and
     `bitmap.c` `blt_copy`.
   - Model: Wine 10.0 dibdrv `copy_rect` / `convert_to_*`.
   - SRCCOPY with no colour key, no RLE coverage and no reflection is converted row by
     row inside the DC's clip rectangles (`gdi_clip_rects`):
     - palette sources through a 256-entry table of encoded values;
     - specialised loops for 565, 555, 888 and X888.
   - Exactness rules:
     - the values are exactly the per-pixel engine's: `raw_rgb` plus `w32_dib_encode`,
       the palette index copied as is when the palettes are the same, and the bits
       outside the pixel mask kept;
     - averaging stretch modes, sources that are not wholly inside their bitmap,
       overlaps and destinations below 8 bpp stay on the per-pixel engine.
   - `w32_dib_encode` gained the unrolled XRGB1555 case.
2. **Held window DCs publish their drawing.**
   - `paint.c` `flush()` takes a held DC's damage through the new v5 tail
     `u32_gdi.touched` (`gdi_bridge.c`, under a private inner lock) instead of skipping
     the window. BeginPaint DCs still publish at EndPaint.
   - gdi32 calls a USER hook after a thread's outermost GDI call has released the GDI
     lock (`w32_gdi_unlock_hook`, the role of Wine's windrv `unlock_surface`).
   - USER publishes from there:
     - at the existing 17 ms frame pacing;
     - only if the USER lock is free (try-lock);
     - never from inside USER.
   - The lease's GDI presenter receives the same rectangles.
3. **Empty PeekMessage.**
   - The session service is polled once per call (it was polled three times).
   - The public PeekMessageA/W yields the processor, with the USER lock released,
     unless `PM_NOYIELD`. The yield is the optional `u32_backend.yield`, which
     production sets to `W32_S_YIELD` -> `task_yield`.
   - USER's own loops (GetMessage, modal dialogs and menus, `upper.c`) use `u32_peek`
     and do not yield, like Wine's internal `peek_message`.
4. **Kernel socket transport in the device band.**
   - `sys_arch.c` `stack_thread_class`: `tcpip_thread`, `net-sockets` and `net-control`
     are P_DEVICE.
   - The device band is budgeted and demoted on overrun (`task.c` `device_demote`).
   - sshd and other applications keep R2's policy.
5. **Diagnostics.** `[desktop] lease ... route=<state>` names the fx-dinputdirect
   route's state once per sample. The state is one of:
   - `armed`;
   - the first failing condition: `no-capture`, `focus-other`, `modal`,
     `shell-overlay`, `buttons-held`, ...;
   - `refused:<errno>`;
   - `unavailable` or `not-built`.

## Decisions for the lead

- Whether sshd-class background applications should outrank or share with a foreground
  game. R2 keeps them at 7 against 9, as in Win95. A Win98 application server would
  starve the same way, so this lane did not change it.
- The fx-dinputdirect route: decide after the first `route=` records from the T23.

## T23 records to check

- `[3d] prof pid=<hl>`: gdi32 `w32_dib_*`/`w32_gdi_rop3`/`w32_dib_blt` no longer lead.
  Map the pages with `llvm-objdump` of the image's gdi32.dll. The row path lives in
  `gdi_dib_copy_rect`.
- `[display] present at=periodic path=copy-damage frames=<n>`: n grows with the game's
  frame rate. upd12a had 78 in 43 s. `bytes=614400` means whole frames.
- `[3d] tasks`: `g:hl.exe#93` falls well below 300-650 ms/s while the engine thread runs.
- `[3d] ops`: `512.9` is about one per empty peek, against three before.
- `[desktop] lease ... route=`: `armed` while playing with the mouse captured; otherwise
  the reason, for the lead.
- `[cpu] task=net-sock... base=24` and `net-cont... base=24`.
- scp throughput while Half-Life plays.
- The screen in the menus (the "Modalità video" title) and in game.
- A recurrence of the self-close: the `[win32] ui ... buttons=00000006` records with the
  `inputs=` counts around them, together with the fx-phantomclick records.

## Round 2 (2026-11-19): copies per 16-bit frame, allocations

Kept: R2's foreground/background user priorities (9/7, Win95) and the kernel socket workers
in the device band (round 1).

**Copies per frame.** Before, each 640x480x16 software frame took four full passes:
- the game's RGB565 DIB section into the XRGB8888 window surface (GDI);
- the window surface back to RGB565 in the lease's screen copy (USER `gdi_compose`);
- the kernel's `ua_read` and LUT conversion into `band_native`;
- the write to the frame buffer.

Now two passes remain.
- A top-level window of the leasing process that covers the whole 16-bit leased screen,
  with nothing of the process above it, draws straight into the RGB565 screen copy
  (`user32/display.c` primary window, `w32_gdi_move_surface`).
- The kernel writes the pinned pages of that copy straight to the frame buffer when the
  pixels are already native (`display_present.c` `frame_direct`,
  `fbdev_present_native_spans`, `ua_pinned_view`).

Sources:
- Microsoft Learn,
  [IDirectDraw7::GetGDISurface](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-getgdisurface):
  "the surface memory that GDI is treating as the primary surface".
- Wine 10.0
  [dibdrv/bitblt.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/win32u/dibdrv/bitblt.c)
  `dibdrv_PutImage`: `matching_color_info`, then `copy_rect`.
- Wine 10.0
  [dibdrv/primitives.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/win32u/dibdrv/primitives.c)
  `copy_rect_16`: one `memmove` per row for `R2_COPYPEN`.

The window surface takes the pixels back on a window above, a move or resize,
`ScrollWindowEx`, a halted presenter, a regrant or the end of the lease. Any other format,
gamma ramp, scale or alignment keeps the band path.

**Allocations.**
- Every gdi32 object, region band array, saved DC state and clip intersection was one
  services page allocation: a `W32_VM_ALLOC`, a demand-zero fault and a `W32_VM_FREE`.
- Measured per call on HEAD's gdi32: GetClipBox 4; SaveDC+RestoreDC 1;
  IntersectClipRect+SelectClipRgn 3; a USER visible-region update 12;
  CreateCompatibleDC+DeleteDC 1; BitBlt/StretchBlt/StretchDIBits/SetDIBitsToDevice 0.
- gdi32 now allocates from a private growable heap (`HeapCreate`), after the Windows 98
  Resource Kit, ch. 26: GDI structures "formerly stored in the 16-bit graphics device
  interface (GDI) and User heaps are now stored in 32-bit heaps".
- DIB-section bits stay whole pages (Wine 10.0 `NtGdiCreateDIBSection` uses
  `NtAllocateVirtualMemory`).
- DirectDraw's RGB555 conversion frame no longer allocates per Flip.

Which calls Half-Life made per frame is not in the upd12a log. The new lease record
`[3d] vm` separates the possible sources:
- `runtime`: the Win32 runtime's page allocator;
- `commit`/`decommit`: a C runtime heap inside a reservation;
- `app`: the program's VirtualAlloc.

**Host before/after, one 640x480x16 frame** (HEAD sources against this tree):

| Stage | Before | After |
| --- | --- | --- |
| Game blit | 6.5-6.7 ms (565 to 8888, per-pixel engine) | 0.20 ms (565 to 565 rows) |
| USER compose | 0.21 ms | none |
| Kernel FRAME | 382-399 us, 614,400 B `ua_read` | 17-18 us, no `ua_read` |
| Total | about 7.2 ms | about 0.22 ms |

Settings: GDI and compose at scalar -O2; kernel bench at -O2.

**T23 records to check (round 2).**
- `[user32] display phase=gdi-primary` for the engine window, and `gdi-primary-leave` on a
  dialog or exit.
- `[display] present ... path=direct` / `direct-damage`. Expect `frames=` close to the
  game's frame rate and `us=` far below upd12a's 12,029-14,902.
- `[3d] vm pid=<hl>`: `runtime` near 0 during play. Any remaining `commit`/`decommit` or
  `app` names its source.
- `[3d] ops`: `3.0`/`4.0` far below 100-550 a second. `[3d] calls faults=` far below
  430-1,000 a second.
- `[3d] cpu game_us` and `[3d] prof` for the same scene, against upd12a.

## Round 3 (2026-11-19): no tearing, cheap commit/decommit, direct present for every layout

Lead decisions applied: (1) no tearing, with a second buffer and still one full-frame pass
fewer than before round 2; (2) measure the kernel cost of commit/decommit pairs and make the
reuse of recently decommitted pages cheap with a per-process list. Then the direct present
for 32-bit leases, RGB555 modes and non-identity gamma, for every DirectDraw/GDI program.

**Double-buffered primary surface (USER).**
- Round 2 let the game's DCs draw into the lease's screen copy that FRAME reads. A frame
  could then mix two game frames along a band.
- Now the primary window's DCs draw into a back buffer in the lease's own layout
  (`gdi.back`). Before each FRAME the presenter copies the rectangles it submits from the
  back buffer into the screen copy under the GDI lock (`w32_gdi_copy_surface`, USER table
  v7 `copy`). A blit is wholly before or wholly after the copy, and FRAME reads a buffer
  no drawing thread writes.
- The copy runs where the presenter runs: on the drawing thread right after its outermost
  GDI call (the unlock hook, Wine 10.0 `dibdrv/dc.c` `unlock_surface`'s flush point), or on
  another GUI thread's flush. That is the end of the game's frame for a program that blits
  one frame at a time (Half-Life's MGL windowed DC).
- fbdev has no generic vertical-blank service, so FRAME keeps its 60 Hz pacing and the CPU
  write to the frame buffer is not synchronised with the beam (see the decisions below).
- Passes per 640x480 frame: the game's same-format blit, the back-to-front copy, the
  kernel's write. HEAD (upd12a) had four.
- The same applies to 32-bit leases now (XRGB8888 at the lease pitch).
- Host evidence: the game blits its next frame while FRAME runs (a hook inside the fixture's
  FRAME). 2,436 samples over 3 rounds at 16 and 32 bpp: 0 torn. The same test on the
  round-2 single-buffer design: 2,436 of 2,436 torn.

**Commit/decommit pairs (kernel).**
- Windows 95 DDK, "About Free Physical Page Management": "Free physical pages are unused
  physical addresses that the VMM can assign to committed pages when they are paged in";
  "About Pagers": zero-initialised pages are regenerated by "zero-initialization"
  ([S31FC](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S31FC.HTM),
  [S3235](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S3235.HTM),
  [S3204](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S3204.HTM): "Decommitting pages
  is different from freeing a memory block because the pages remain reserved").
- Before, each VirtualAlloc(MEM_COMMIT) of N pages inside a reservation cost one commit
  admission (`ledger_commit` recomputes the whole capacity under IF clear), then N demand
  faults, each allocating, zeroing and tracking a frame. VirtualFree(MEM_DECOMMIT) freed the
  N frames again.
- Now `uaddr.c` keeps the frame of a decommitted private Win32 page with a sole owner, and
  its commit charge, on a per-process list of at most 64 pages (`UA_SPARE_PAGES`). The next
  commit anywhere in the process takes a spare: zero-filled, linked to the slot and mapped at
  commit, with the spare's charge. Decommitted pages stay no-access. Spares are untracked by
  the pager and freed with their charge at `ua_destroy`; a failed commit unmaps and frees the
  spares it took.
- Host evidence (`tests/host/proc/w32_spare_test.c`, production `memory.c` over `uaddr.c`,
  -O2, one resident page beside the groups as in a real heap), per commit+write+decommit pair:

  | Pages per pair | Before: faults / frame allocs / admissions / host us | After |
  | --- | --- | --- |
  | 1 | 1 / 1 / 1 / 1.42 | 0 / 0 / 0 / 0.46 |
  | 4 | 4 / 4 / 1 / 2.53 | 0 / 0 / 0 / 0.84 |
  | 16 | 16 / 16 / 1 / 7.07 | 0 / 0 / 0 / 2.13 |

  The host time leaves out the #PF round trip of each fault and the real ledger's capacity
  sum, which the T23 pays as well.

**Direct present for every layout (kernel).**
- `cvp_surface_lut.exact` now covers XRGB8888 on x8r8g8b8 and XRGB1555 on x1r5g5b5 besides
  RGB565 on r5g6b5. These go from the pinned pages straight to the frame buffer. The
  program's spare bits land in the mode's reserved bits (VBE RsvdFieldPosition), as Wine
  10.0 `copy_rect_32` copies whole words for matching formats.
- Any other frame at scale 1 with a pixel-aligned address and pitch is converted from the
  pinned pages into the band (`frame_pinned`, path `convert`/`convert-damage`): gamma
  ramps, RGB565 on an RGB555 mode, palettes, XRGB8888 on a 16-bit mode, frames with a border.
  No `ua_read` into `band_source` remains for them. Only an odd pitch or scale 2-3 keeps it.
- 16-bit sources convert with one table lookup per 5/6-bit field (`r5/g5/g6/b5`), the values
  `lut_pixel` gives.
- Host bench (-O2, one 640x480 frame, `display_present_frames_test --bench`, HEAD kernel
  sources against this tree):

  | Surface -> mode | HEAD | Now |
  | --- | --- | --- |
  | XRGB8888 -> 640x480x32 | copy, 70-72 us, 1,228,800 B read | direct, 33 us, 0 B |
  | RGB565 -> 640x480x16 | copy, 382 us | direct, 17-23 us |
  | RGB565 + gamma -> 640x480x16 | copy, 381 us | convert, 199-221 us, 0 B |
  | RGB565 -> 640x480x15 (RGB555 mode) | copy, 382-405 us | convert, 200 us, 0 B |
  | XRGB8888 -> 640x480x16 | copy, 215 us | convert, 197 us, 0 B |

**T23 records to check (round 3).**
- `[user32] display phase=gdi-primary ... size=640x480x16` (or `x32`), as in round 2.
- No torn frames in Half-Life's software renderer while turning.
- `[display] present ... path=direct|direct-damage` on 565/32-bit modes; `path=convert` when a
  program sets a gamma ramp (W32_DISPLAY_GAMMA) or on an RGB555 mode.
- `[3d] vm pid=<hl>`: `commit`/`decommit` pairs, with `[3d] calls faults=` far below their
  page count once the pairs reuse spares.


## Round 4 (2026-11-19): page flip at the retrace, native 16-bit leases, kept pages under pressure

Lead decisions applied: (1) remove the scanout tear by flipping the leased game's frames at the
vertical retrace, behind one function another display family can implement, with VBE 4F07h as
the generic fallback and the copy kept when the mode's video memory cannot hold two pages;
(2) lease every 16-bit mode in its own pixel format; (3) give the kept-page list back on the
memory manager's low-water notification. Also: MEM_RELEASE feeds the list, odd pitches and
scales 2-3 read the pinned pages, every screen read-back masks the reserved bits.

**Page flip (kernel: `drivers/fbdev.c`, `core/display_present.c`, `vm/biosvm.c`,
`drivers/video/vesa/ddx.c`).**
- Sources:
  - xf86-video-savage 2.3.9 (`third_party/xf86-video-savage-2.3.9/upstream/src`): the display
    start is `SavageAdjustFrame` -> `SavageDoAdjustFrame` (`savage_driver.c`), which writes the
    primary stream's frame-buffer address (`PRI_STREAM_FBUF_ADDR0/1`) and rounds a tiled start
    down to the tile height (16 lines, 32 on the Savage2000); DGA flips through it
    (`savage_dga.c` `Savage_SetViewport`). 2.3.9 has no function named `SavageSetStartAddress`.
    The retrace wait is `VerticalRetraceWait` (`savage_regs.h`).
  - xf86-video-vesa 2.3.0 `vesa.c` `VESAAdjustFrame`: `VBESetDisplayStart(pVesa->pVbe, x, y,
    TRUE)`; xorg `vbe.c` `VBESetDisplayStart`: AX=4F07h, BX=`wait_retrace ? 0x80 : 0x00`,
    CX=x, DX=y.
  - VESA BIOS Extension Core Functions 3.0, p. 50, Function 07h: BL=80h "Set Display Start
    during Vertical Retrace", CX "First Displayed Pixel In Scan Line", DX "First Displayed
    Scan Line"; "This function can also be used to rapidly switch between two different
    displayed screens for double buffered animation effects"
    (https://www.cs.utexas.edu/~dahlin/Classes/UGOS/reading/vbe3.pdf, the copy fbdev.c
    already cites).
- The one function a family implements is the accelerator's display start,
  `accel_ops.flip(ctx, row, wait)` with `accel_ops.wait_vblank(ctx)`, declared exactly as the
  fx-deskaccel lane declares them (its Savage glue: `savage_ddx_flip` -> `SavageAdjustFrame`,
  `savage_ddx_wait_vblank` -> `VerticalRetraceWait`). This lane adds no Savage glue: on this
  branch alone no accelerator implements `flip`, so the Savage keeps the copy until both
  branches are merged.
- fbdev API (`fbdev.h`): `fbdev_flip_page` (opens the second page, returns its first row and
  the hidden page), `fbdev_flip_rows` (a band into a page; refuses the shown page),
  `fbdev_flip_settle`, `fbdev_flip_show`, `fbdev_flip_home`.
  - Method `engine`: the active accelerator has `flip` and `write_rect`; the second page lies
    in its offscreen rows at the first row >= the mode's height aligned to 32, written by its
    `write_rect`; the desktop's offscreen cache epoch is advanced (those rows become the
    lease's).
  - Method `vbe`: no accelerator runs or starts; the second page starts at row `height`,
    needs `2 x pitch x height` <= the VBE TotalMemory, is claimed in the resource registry
    (`fbdev-flip`) while used, and is written by the CPU through `flip_window`, a
    write-combined alias of both pages from the visible page's address (one MTRR range). The
    display start is `biosvm_video_display_start` -> `vesa_ddx_adjust_frame` (upstream
    `VESAAdjustFrame`), entered without the presenter lock and only while
    `fbdev_flip_firmware_ready` (linear mode, no accelerator, no mode change) and the VESA
    driver's screen is active.
  - Neither (another accelerator without `flip`, a windowed/banked mode, too little video
    memory, a lease that used the 3D path, a 3D pin): the copy into the visible page, as before.
- Lease side (`frame()`): the frame's bands go into the hidden page, then `fbdev_flip_show`.
  Before writing the hidden page `fbdev_flip_settle` makes sure the previous flip is on screen:
  nothing to do when 20 ms (one refresh at >= 50 Hz) passed since it, otherwise the engine's
  `wait_vblank`, otherwise 1 ms sleeps up to 20 ms. Each page keeps the source rectangle
  changed since it was last written; a frame writes its damage plus the hidden page's
  pending rectangle. The first flipped frame and the first after a stop write both pages
  whole; GAMMA/PALETTE do the same through `whole_frame`. A lease that presents through the
  3D path (`display_present_render3d`) returns to row 0 and never flips again, as does a
  lease whose display start the family refused once (that frame fails, the next is written
  whole at row 0); revoke and
  every mode change (`change_begin`) return to row 0 and release the second page.
- Records: `[display] present flip=start method=engine|vbe row=<n> pid=<p> token=<t>`,
  `[display] present flip=stop reason=revoke|3d|unavailable|refused`, `flip=refused
  method=<m> error=<e>`, and `path=flip|flip-damage` in
  `[display] present`.
- A capture (desktop CAPTURE or SSH snapshot) during a flipped lease reads row 0, which is
  then at most one frame old.

**Native 16-bit lease format (ABI: `present_abi.h`; desktop, USER, DirectDraw).**
- `W32_DISPLAY_GRANT_NATIVE16` (= 1, in GRANT's `first`, accepted by
  `ciuki_w32_display_record_valid`): a 16-bit source leases the mode's own layout and GRANT
  returns it in `surface.format` (XRGB1555 on x1r5g5b5, RGB565 on r5g6b5). `first=0` keeps the
  asked format. No new syscall or message number.
- The desktop asks for it on every 16-bit lease (`win32_presenter.c`); the granted surface
  already travels in the lease event's tuple (format word).
- `struct dd_lease` gains `format` (8 words, `DD_LEASE_WORDS`, USER's pacing snapshot copies
  all of them). USER's screen copy, back buffer and composition use XRGB1555 on a 5:5:5 lease
  (`U32_SURFACE_XRGB1555`, `gdi_bridge.c` masks 7C00h/3E0h/1Fh).
- DirectDraw: the primary surface and its flip chain have the mode's masks, and
  GetDisplayMode reports them, as a Windows 98 5:5:5 mode does (DDPIXELFORMAT masks); a frame
  converts only when its layout differs from the lease's (555 on 565 as before, new 565 on 555
  with the DIB engine's values: green keeps its 5 high bits).
- Effect: every 16-bit mode goes direct; RGB555 modes converted at about 200 us a frame in
  round 3.

**Kept pages (kernel: `proc/uaddr.c`, `core/reclaim.c`).**
- Windows 95 DDK, "About Free Physical Page Management": a decommitted or freed page's frame
  is on the VMM's free list at once (S31FC above). The per-process list is a cache of such
  frames; under memory pressure it goes back.
- The low-water notification is the ledger's pressure crossing (`ledger.c`
  `pressure_update`: free normal pages below `low`), which wakes the reclaim worker. Its round
  now starts with `ua_spare_trim()`: every space's list goes back to the PMM with its commit
  charge (frames that cost no write-back), then the ordinary reclaim slice runs. While the
  pressure lasts, decommit and release keep nothing.
- The list and the list of spaces holding spares change with interrupts excluded, so the
  worker can take a whole list while the owning process is preempted inside a transaction.
- MEM_RELEASE of a private reservation now keeps up to the cap of its committed pages, as
  MEM_DECOMMIT does (`ua_w32_release`, under a mutation pin).

**Odd pitches and scales 2-3 (kernel: `display_present.c`).**
- Every lease frame reads the pinned pages; `ua_read` is gone from FRAME. A source row inside
  one page is converted in place; one crossing a page boundary is gathered first into
  `band_source` (a cached copy of one row). At scale 2-3 the n native rows of a source row are
  converted once and copied.
- The direct path takes any pitch: a span ends on a whole pixel, and a pixel split by a page
  boundary is assembled from both pages (`direct_rows.straddle`).

**Reserved bits in screen read-backs.**
- The desktop's `W32_DISPLAY_CAPTURE` and the SSH snapshot (`display_capture_system`) now share
  `capture_expand`, which decodes native pixels through the mode's colour masks only; the X
  byte of the XRGB8888 result is 0. Host test: x1r5g5b5 with bit 15 set and x8r8g8b8 with a
  random top byte give X=0 and the right colours.
- The desktop composes window surfaces with the X byte cleared (`compositor.c` `xrgb_row`);
  swdib's read-modify-write paths decode through the masks (`swdib.c` `decode`, `rgb_mask`).
  No other path reads the scanout back.

**Host evidence (round 4).**

| Test | What |
| --- | --- |
| `display_present_frames_test.c` `flip_frames` (engine) and `-DFLIP_VBE_FIXTURE` (vbe) | One-page video memory keeps the copy. 13 frames: the first into the second page, the second whole into row 0, then damage only; after every frame the shown page equals every frame presented so far (accumulated `cvp_surface_blit` reference); no write ever reaches the shown page; a frame within 20 ms of the last flip waits (`wait_vblank` once, or sleeps); GAMMA rewrites both pages whole; the 3D path and revoke return to row 0 and release the page. |
| same, `native16` | NATIVE16 grants XRGB1555 on mode 0x110 and RGB565 on 0x111 (direct), no flag/8-/32-bit keep the asked format, another `first` is refused by the record validator. |
| same, `direct_frames`, `formats` | Odd pitch (1283, 2563, and the 641 bordered case) direct/convert with 0 `ua_read`; all 96 format leases (scales 1-3) with 0 `ua_read`. |
| `display_capture_system_test.c` | x1r5g5b5 capture with bit 15 set; X byte 0 for every pixel at 8/16/32 bpp. |
| `vesa_ddx_test.c` `test_adjust_frame` | One 4F07h with BX=0080h, CX=0, DX=row; -ENODEV without a screen. |
| `v86_test.c` `test_display_start` | Real BIOS VM: one 4F07h BL=80h after the screen is active; -EBUSY with an accelerator, without the lease admission, or before the screen; -EINVAL for a bad row. |
| `reclaim_test.c` `spare_low_water` | Production PMM/ledger/uaddr: decommit and release keep 25 pages; the pressure round of the reclaim worker frees 24 kept pages with their charge (two spaces); nothing kept under pressure; destroy balanced. |
| `proc/w32_spare_test.c` `release_and_pressure` | MEM_RELEASE keeps frames and charge; the next block reuses them (no admission, no fault, zero-filled); `ua_spare_trim` frees 12 pages of two spaces; under pressure decommit and release free at once. |
| `user32_test.c` `hl_primary_run(16, 1)` | A 5:5:5 lease event gives `dd_lease.format` 3, an XRGB1555 back buffer, row copies from a 555 DIB section, no tearing, x1r5g5b5 pixels back on the window surface. |
| `ddraw_seam.c` `host_ddraw_native555` | On a 5:5:5 lease the primary and GetDisplayMode report 7C00h/3E0h/1Fh; 10 flips submit the surface itself, no allocation. |

**T23 records to check (round 4).**
- On the T23 (Savage) after the fx-deskaccel merge: `[display] present flip=start
  method=engine row=480` at Half-Life's first frame, then `[display] present ... path=flip` or
  `flip-damage`. No horizontal tear line while turning. Before that merge the Savage keeps
  `path=direct` (no `flip=start`).
- On an adapter without a native driver: `flip=start method=vbe row=<height>`; `[biosvm]
  step=failure` must not appear for function 4F07.
- `[display] present flip=stop reason=revoke` at the end of the lease; the desktop comes back
  without a shifted picture.
- A 16-bit mode that is 5:5:5: `[display] present_lease=grant ... format=3`, `path=direct` or
  `flip`. On the T23 (5:6:5) `format=2`.
- Under memory pressure: `[mem] spare-trim pages=<n> rounds=<r>` near `[mem] pressure
  active=1`.

## Round 5 (2026-11-19): scanout home on every exit, the mode's own refresh, captures and per-mode masks

Lead decisions applied: (1) on the merged tree (fx-deskaccel in), a Savage stop or quarantine
must move the scanout back to row 0, with a test; (2) the flip's settle period comes from the
mode's timing, not an assumed 50 Hz; (3) screen captures read the page on screen. Remaining
items closed: a panic or fatal-error screen first shows row 0 on every family and on VBE;
DirectDraw's mode list reports each mode's own masks; `dosvm_test` built with its generated
include and run.

**Sources.**
- xf86-video-savage 2.3.9 `savage_driver.c` `SavageDoAdjustFrame` (the pinned port,
  `third_party/xf86-video-savage-2.3.9/ciuki/entrypoints.inc`): the display start is two
  `OUTREG32` stores (`PRI_STREAM_FBUF_ADDR0/1`, per chip family), no engine access and no
  wait. In the port every register write goes through `port_write`, which drops the write once
  the entry's first error is held (`ddx.c`, the X server's error convention).
  `savage_ddx_cursor_quiesce` already clears and restores the held error around its one
  register program; the display-start reset now does the same.
- Savage `VerticalRetraceWait` (`savage_regs.h`): CR17 bit 7, then the input status vertical
  retrace bit, bounded loops. Two consecutive returns are one refresh of the CRTC that drives
  the display (the T23 panel included).
- VBE Core 3.0, function 07h: BL=80h "Set Display Start during Vertical Retrace"; the
  ModeInfoBlock fields GreenMaskSize (offset 33) and LinGreenMaskSize (offset 56), the same
  fields `fbdev_mode_decode` reads (base 31, or 54 for VBE 3.0).
- VBE 3.0 CRTCInfoBlock: the rate the VESA DDX reports for an explicit timing is
  `PixelClock*1000/(HTotal*VTotal)` (`drivers/video/vesa/ddx.c`), and display.c builds that block
  from the EDID detailed timing (`vbe_timing_edid`).
- VESA E-EDID 1.3/1.4, display range limits descriptor (tag FDh; byte 5 minimum vertical
  rate, the 1.4 +255 offset flag in byte 4 bit 0), as `ciuki_edid_decode` decodes it
  (`docs/validation/fx-edid.md` lists the source).
- Wine 9.0 (`third_party/wine9-d3d`, UPSTREAM wine-9.0) `dlls/ddraw/ddraw.c`
  `ddraw7_EnumDisplayModes` (lines 2450-2459): every enumerated mode gets the pixel format of
  its own `mode.format_id` (`ddrawformat_from_wined3dformat`, `utils.c` line 90 for
  B5G5R5X1). Per-mode masks are the upstream behaviour.
- Linux `drivers/video/fbdev/vesafb.c` pans through the VBE 2.0+ protected-mode interface
  (4F0Ah, `pmi_start`), called as 32-bit code. Recorded as the alternative for the VBE panic
  path (decision below), not implemented.

**1. Savage stop and quarantine show row 0 (merged tree).**
- Merged code checked: `fault()`, `stop_engine()`, `owed_fault()` and fbdev's
  `scanout_home_locked`/`fbdev_flip_home`.
- Defect found and fixed: after a quarantine caused by a failed DDX request (the held error),
  `savage_ddx_scanout_home` wrote nothing, so the display start stayed on the flipped page while
  the CPU fallback drew row 0. It now clears the held error for its own two stores and restores
  it afterwards.
- `stop_engine` homes before its idle proof, so a stop that fails it (-EIO) still shows row 0.
- `owed_fault` (a 3D quarantine taken without the presenter) homes when the presenter-held call
  comes.
- A flip that failed after the AdjustFrame stores records the row first, so the quarantine homes
  it.
- The owner's `flip` function is renamed `display_flip`: it clashed with fbdev's `flip` state
  in the one translation unit of `savage2d_test.c`, which did not compile on the integration
  head.

**2. The mode's own refresh (`fbdev_flip_timing`).** Taken once, when a lease starts to flip:
1. `crtc`: the rate of the timing programmed with the mode (`display_refresh_millihz`, the
   CRTCInfoBlock rate; 0 for the firmware default timing, whose rate the firmware does not
   report).
2. `retrace`: measured between two vertical retraces with the TSC.
   - Engine method: the accelerator's `wait_vblank` twice, under the presenter, once per
     lease.
   - VBE method: two 4F07h BL=80h calls at the first display start, without the presenter.
   - A result outside 5-50 ms is no retrace (a BIOS whose BL=80h does not wait, an emulated
     CRTC) and is ignored.
3. `edid-range`: the monitor's slowest accepted vertical rate. The running mode refreshes at
   least that fast.
4. `assumed`: 50 Hz.

The settle waits `ceil(period)+1` ms of `g_ticks`, because both readings of the 1 ms tick can be
up to 1 ms late. The round-4 bound (20 ms, compared with `>=`) was one tick short at exactly
50 Hz. On the engine method a frame inside the period still waits for the engine's own retrace;
on the VBE method it sleeps 1 ms at a time. Record: `[display] present flip=start ...
refresh_mhz=<n> timing=crtc|retrace|edid-range|assumed`.

**3. Captures read the page on screen.**
- `fbdev_capture_rows` serves both the desktop CAPTURE and the SSH snapshot, and reads from
  `capture_page`:
  - row 0 through the device mapping;
  - a VBE flip's second page through its CPU alias;
  - an engine page through a dedicated uncached window over exactly the captured rows:
    `vmm_replace_mmio` after the accelerator's sync, revoked before the presenter is released.
    This covers a flipped lease and a CIUKI_ACCEL_FLIP page. The accelerator's offscreen rows
    have no CPU mapping.
- The window is reserved once.
- The rows stay the owner's: the capture only reads them, with the engine idle.

**4. Panic and fatal screen.**
- `console_reclaim` (every `panic`, `panic_frame` and `df_handler`, before any panic line)
  first calls `fbdev_panic_scanout_home`. The call is lock-free, with interrupts off, no
  firmware and no engine wait.
  - Every family that implements `accel_ops.flip` must provide the new
    `accel_ops.panic_home`: a register-only reset to row 0. On the Savage this is
    `SavageAdjustFrame(0,0)` through the error-safe home above.
  - It is called whatever the bookkeeping says, so a flip interrupted between its register
    write and its record is homed too.
  - Families without `flip` never show another page.
- The VBE method's display start is a BIOS call, and the panic may have interrupted the BIOS
  VM: it is never made there. Instead `fatal_screen`, once the screen is drawn into row 0,
  calls `fbdev_panic_mirror`, which copies row 0 into the second page through the
  write-combined alias. The CRTC then shows the fatal screen on either page, including while a
  4F07h was in flight.
- A static test pins this order and the `.flip` -> `.panic_home` rule.

**5. Per-mode masks in DirectDraw's mode list.**
- The loader's inventory entry kept a zero spare byte. It now holds the mode's green mask size
  (`green_size`, `boot_info.h`): VBE 3.0 linear modes use offset 56, otherwise offset 33, and
  only direct-colour modes (memory model 6) set it.
  - `bootinfo_validate` accepts 0-8 and requires 0 for 8-bit modes.
  - An older loader's 0 keeps the old reading, 5:6:5.
- `display_query` sets the new `CIUKI_DISPLAY_MODE_X1R5G5B5` (2) bit beside
  `CIUKI_DISPLAY_MODE_LINEAR` (1, the old value) in `ciuki_display_mode.linear`. Only linear
  modes get it, so every truth test of the field is unchanged.
- DirectDraw keeps each hardware mode's pitch and bits (`dd_display.layout`). For each
  enumerated 16-bit size, `dd_lease_mode_555` runs the desktop's lease chooser
  (`ciuki_present_choose_mode` ranks). That size reports 7C00h/3E0h/1Fh when its lease lands on
  a 1:5:5:5 mode, F800h/7E0h/1Fh otherwise.

**Host evidence (round 5).**

| Test | What | Old code |
| --- | --- | --- |
| `savage2d_test.c` (new loop, 16 and 32 bpp) | (a) quarantine by a failed DDX request with the error held: the register that carried the page is 0; (b) `panic_home`; (c) a 3D quarantine owed without the presenter, homed at `cursor_off`; (d) a stop whose idle proof fails returns -EIO with row 0 shown. | (a)-(c) fail without the held-error fix (3 checks, run recorded). |
| `savage2d_test.c` (production owner through fbdev) | A lease flipped by `fbdev_flip_page/show` (method engine, page 64): `fbdev_panic_scanout_home` shows row 0; after showing the page again, a quarantine with a held error shows row 0 and fbdev releases its flip state. | Same. The test did not compile on the head (`flip` clash). |
| `display_present_frames_test.c` `flip_frames` (engine and `-DFLIP_VBE_FIXTURE`) | Captures equal the shown page and differ from the other one (engine page through the capture window, VBE page through the alias, a CIUKI_ACCEL_FLIP page); a panic shows row 0 (engine) or mirrors the fatal screen into the second page (VBE). | Captures read row 0. |
| same, `flip_timing` | Sources `crtc` 75 Hz (13,334 us), `retrace` (a CRTC model retracing every 16,667 us; measured), `edid-range` 56 Hz (17,858 us), `assumed` (20,000 us); a frame 1 ms after a flip sleeps exactly `period_ms-1` ms (VBE) or waits one retrace (engine). | Fixed 20 ms. |
| `test_presenter_display.py` `test_panic_scanout_order` | Static: `console_reclaim` starts with the home; each panic entry reclaims before `fatal_screen`; `fatal_screen` mirrors after drawing and before the key wait; every `.flip=` initialiser in `drivers/video` has `.panic_home=`. | - |
| `edid_loader_test.c` (assembled loader under x86emu) | `display_mode_copy` writes the green mask size: VBE 3.0 linear from offset 56, banked or VBE 2.0 from 33; 0 for an indexed mode. | Byte 11 was always 0. |
| `test_loader_model.py` `test_inventory_green_mask_size` | Model and packed bytes; the source contains the asm sequence. | - |
| `kernel_lib_test.c` | `bootinfo_validate`: green size 9 refused, 5 and 6 accepted, non-zero on an 8-bit mode refused. | `reserved` non-zero refused. |
| `win32/ddraw/engine.c` `edid` | Inventory with a 1:5:5:5 640x480, a 5:6:5 800x600, a 32-bit 1024x768 and a banked 5:5:5 mode: 640x480 and 320x240 report 5:5:5, 800x600, 400x300, 1024x768 and 512x384 report 5:6:5; the ranker equals `ciuki_present_choose_mode` on 2,000 random inventories. | Always 5:6:5. |
| `abi_layout_test.c` | `CIUKI_DISPLAY_MODE_LINEAR`/`X1R5G5B5` rows; `dd_mode_layout` and `dd_display.layout` offsets, `dd_display` 2,068 bytes. | - |

**T23 records to check (round 5).**
- `[display] present flip=start method=engine row=480 ... refresh_mhz=<n> timing=retrace` (the
  T23 panel at its firmware timing; about 60,000) or `timing=crtc` after a refresh was chosen in
  Display properties. `timing=assumed` on the T23 means the retrace measurement failed: report
  it.
- Stop the game with the engine quarantined (or the desktop restarted) while turning: the screen
  comes back unshifted.
- `ciuki-screenshot` while Half-Life flips: the picture is the current frame, not one frame
  behind, and never a page being written.
- Any panic during a flipped lease: the fatal screen is visible.
