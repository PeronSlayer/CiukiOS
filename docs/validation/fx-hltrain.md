# fx-hltrain: Half-Life's Training does not start; launcher menu and cursor defects

Directive: `docs/directives/fx-hltrain.md` (2026-12-04, with the owner addendum of 23:47).
Base: `wt/beta-img53L` be25f52ef (package upd13h). Evidence: trial machine, upd13h, boot 128, hl.exe = pid 26.
The netlog and disk logs are private (`legacy/local/`); the records quoted here are short excerpts of
CiukiOS's own diagnostic lines.

All findings below come from the records of that one boot and from host models. Nothing in this lane ran
on the trial machine or in QEMU.

## 1. Training (and New Game) never starts: a USER/GDI lock inversion

### What the records say

The directive's "87 s wait" is not the cause. `syscall-slow pid=26 tid=63 ... name=Native action=23
... ms=87445 wait=thread` belongs to thread 63, which waits on a word in ddraw.dll's data from the
process's start (259362 ms) to its end: DirectDraw's idle pacing worker (`sdk/win32/ddraw/native.c:362`,
`CreateThread(0, 65536, pacing_worker, ...)`). It is idle by design.

The threads that stopped:

| Thread | Record | Meaning |
| --- | --- | --- |
| 62 (main) | `[win32] warning check=user-lock-wait module=user32.dll pid=26 tid=62`, then `activity ... tid=62 ... longest=Sleep:2147483648:4:7` for every later window | spins in `u32_lock` (`sdk/win32/user32/runtime.c`, the 1 ms polling loop) |
| 68 | hung-task dump at 331708 ms: `wait hl.exe#117 for_ms=44000 kind=word ... object=70433988 deadline_ms=none` | blocked without a deadline on a word inside gdi32.dll's `.data` |

`0x70433988` lies in gdi32's `.data` section in the upd13h build of the same sources (image base
0x703b0000, image size 0xa3000; checked against the host-store build of the upd13h tree).
gdi32 has exactly one address wait: `gdi_lock` waiting on `lock_owner`
(`sdk/win32/gdi32/objects.c`, `s->wait_word(s->opaque, &lock_owner, owner)`). So thread 68 waits for
GDI's lock and thread 62 waits for USER's lock, each for good. The layout match is an inference from an
equivalent build, not from the installed image.

The last lazily bound symbol of pid 26 is `[win32] demand pid=26 op=lookup dll=USER32.dll
symbol=w32_user_display_mode ok=1`, directly after `[3d] admission source=functional_cache
generation=10284 width=1024 height=768 probe=skipped hardware=1`. That is the order of
`offered_formats` in `sdk/win32/gdi32/pixelformat.c` (base): `accelerated_formats()` (the kernel's
admission query) and then `screen_depth()`, which resolves and calls USER's
`w32_user_display_mode`.

### Cause

- `ChoosePixelFormat` and `DescribePixelFormat` (gdi32 `pixelformat.c`) took `GDI_GUARD` and then,
  inside `offered_formats` -> `screen_depth`, called USER's `w32_user_display_mode`, which took
  `U32_GUARD` (`sdk/win32/user32/display.c`). `GetDeviceGammaRamp`/`SetDeviceGammaRamp` did the same
  through `display_full_screen`. That is GDI -> USER.
- Every drawing call made from inside USER is USER -> GDI.
- Half-Life's launcher keeps its animation control running while the engine starts. Thread 68 is the
  comctl32 SysAnimate32 animation thread (Wine's `ANIMATE_AnimationThread`: `GetDC`, draw, `ReleaseDC`
  in a loop); it drew at 220 ms of CPU a second up to the stop.
- hw.dll, loaded on the main thread after the owner chose Training (`[win32] module pid=26 name=hw.dll`),
  enumerates and chooses its pixel format. Thread 62 held GDI and waited for USER; thread 68 held USER
  and waited for GDI.

The inversion has existed since fx-hlplay-gl (commit ed04d41d8, "pixel formats follow the program's
full-screen depth"). It became likely with upd13h: fx-hlblack3 hands the USER lock to a waiting thread,
so the animation thread now runs inside USER most of the time the main thread polls (before, it lost
the lock almost always: 1-76 ms of CPU a second on upd13g). No `[gl]` record exists for pid 26 because
the engine never got past pixel format selection.

### Fix

1. `w32_user_display_mode` no longer takes USER's lock. The full-screen mode is published as one
   atomic word (`cds_published`: bit 31 active, bpp, height, width; every accepted mode is at most
   2048 wide and high) at the three places that change it (`cds_publish`). Callers in gdi32 and
   opengl32, which hold their own locks, can no longer wait for USER there.
2. gdi32 asks USER before it takes its own lock: `DescribePixelFormat`, `ChoosePixelFormat`,
   `GetDeviceGammaRamp`, `SetDeviceGammaRamp`. `offered_formats` and `gamma_device` receive the
   answer as an argument.
3. `gdi_lock_held()` (gdi32 `objects.c`) lets tests assert the rule.
4. The same class through the loader's lock. gdi32 `objects.c display_format` looked up USER's two
   display queries with `GetModuleHandleA` + `GetProcAddress` on every call, inside GDI's lock
   (`GetDeviceCaps` at most every 250 ms, every `CreateCompatibleBitmap`/`CreateCompatibleDC` of a
   display DC). `LdrGetProcedureAddress` takes the loader's lock
   (`sdk/win32/ntdll/ldr_exports.c`), and a `DllMain` runs under the loader's lock and may call GDI
   (`sdk/win32/user32/paint.c`, comment at `u32_held_drawn`). That is GDI -> loader against
   loader -> GDI, open while a program loads a DLL and another of its threads draws: hw.dll's load
   against the launcher's animation thread. No record of boot 128 shows this one happening; it was
   found by the audit. Fix: USER registers the two queries when it binds gdi32
   (`w32_gdi_user_display`, called from `u32_gdi_ensure`), GDI keeps the pointers, and a process
   without USER's registration resolves them once and keeps the answer.

Class audit (GDI lock held while a USER function that takes USER's lock is called):

| gdi32 site | USER function | Under GDI's lock? |
| --- | --- | --- |
| `pixelformat.c` `screen_depth`, `display_full_screen` | `w32_user_display_mode` | yes: fixed |
| `objects.c` `display_format` | `w32_user_display_caps`, `w32_user_display_format` | yes, but neither takes USER's lock (one kernel query each) |
| `printing.c` `StartDocA` -> `printer_output_file` | `GetActiveWindow`, comdlg32 | no (the guard scope ends first) |
| `printing.c` `document_properties` -> `gdi_printer_prompt` | dialog functions | no (explicit unlock before) |
| `uniscribe.c` `system_color` | `GetSysColor` | no guard in that file |
| `resident.c` callbacks into `display.c` `resident_gdi_call` | none that locks (kernel requests only) | yes, by design |
| `objects.c` unlock hook -> `u32_held_drawn` | `u32_try_lock` only | after GDI's lock is released |

user32 does not call opengl32 or ddraw, so no USER -> GL edge exists; `SwapBuffers` dispatches to
opengl32 without GDI's lock.

Loader lookups left in gdi32, each made once per process and cached: `font.c` (registry and file
enumeration entry points), `printing.c` (profile, locale, process functions), `upper.c` (heap),
`uniscribe.c` (`GetSysColor`). Their first use can still meet a `DllMain` that is inside GDI; that
window is one call per process and is not closed here.

### Windows model and sources

- Windows 95/98 run most 32-bit USER and GDI calls under one lock: "most 32-bit USER and GDI
  functions thunk to 16-bit USER and GDI" and take Win16Mutex around the thunk
  ([KB 125867, Understanding Win16Mutex](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/125/867.HTM)).
  With one lock there is no order between USER and GDI. CiukiOS has two locks, so the order is fixed:
  USER, then GDI. This is the Windows 9x V86/Win16Mutex architecture, not NT's win32k.
- Wine's animate control draws from its own thread
  ([dlls/comctl32/animate.c](https://goma.googlesource.com/wine/+/master/dlls/comctl32/animate.c),
  `ANIMATE_AnimationThread`).
- [ChoosePixelFormat](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-choosepixelformat)
  and [DescribePixelFormat](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-describepixelformat)
  (Microsoft Learn): the calls hw.dll makes before `wglCreateContext`.
- Half-Life 1.1 start path: hl.exe is the launcher; it loads hw.dll (hardware rendering) or sw.dll
  (software rendering) and the engine sets the display mode and creates its window. The WON version's
  launch options (`-gl`, `-gldrv Default`) are recorded by
  [Lutris](https://lutris.net/games/install/35871/view); no public document of the engine's load
  order inside hl.exe was found (the Valve Developer Community page refused the fetch, HTTP 403). The
  order used here is the one observed in the log: hw.dll loaded, launcher lease revoked, desktop mode
  back for 0.2 s, `ChangeDisplaySettings` 1024x768x16, engine window shown, opengl32 bound, pixel
  format enumeration. No disassembly was made.

## 2. The cursor blinks from Half-Life's start

Records: `[display] lease-cursor token=7880 software=1 shapes=1 ... tracked=251 draws=379
restores=379 excludes=165` beside `[display] lease-cursor-hw token=7880 hw_shapes=42 hw_shows=2
hw_hides=1 hw_moves=5 hw_tracked=508 ... final=hw`.

Cause: the desktop sets the lease's pointer at the grant. The leased mode's accelerator starts after
the grant (`present_lease=grant` precedes `[accel] savage ... init_result=0` and `savage ready
us=106399`), so at that moment `fbdev_accel_request` finds no hardware cursor and
`lsc_request` (`src/kernel/drivers/fbdev.c`) makes a software pointer. It stayed a software pointer
until the program changed the cursor shape. A software pointer is removed and redrawn for every frame
that overlaps it; over the launcher's continuous repaints it blinks. fx-hlcursor had recorded this
("the first two-colour shape was drawn in software") without changing it.

Fix (common layer, every family): `lsc_promote`. The two-colour shape a software pointer was made
from is kept (`lsc.mono_*`). When a hardware cursor is usable, the pointer goes to it with its shape,
colours, position and visibility, and the software pixels leave the page. It is tried when the
accelerator's initialisation ends, at each pointer motion (`fbdev_cursor_track`), at each MOVE/SHOW
request and before a page is shown (`lsc_page_ready`). A colour pointer stays in software (the hardware
cursor has two colours); a hardware cursor that refuses the shape is asked once. The lease record gains
`promoted=N` at the end of the `lease-cursor-hw` line.

Windows model: the display driver decides per `SetCursor` whether its hardware cursor shows the shape,
and falls back to the DIB engine's software cursor otherwise (Windows 95 DDK, Display Drivers, "Cursor
Support"; the DDK text is in the owner's Resource Kit media, not online). The driver is initialised
before any cursor is set, so a 32x32 two-colour pointer is never in software on a chip with a hardware
cursor. Hardware sequence unchanged: `cursor_show(false)`, `cursor_set`, `cursor_move`,
`cursor_show(true)` of the family driver, as the existing SET path (X.Org `xf86SetCursor` order:
hide, load image, set position, show).

Not established: whether the hide/show pair around each of the 42 later hardware shape changes is
visible. On the Savage it is two register writes microseconds apart; no record measures it.

## 3. A menu section "refreshes" and appears late

The launcher's sections (New Game, Configure, ...) are 640x480 top-level dialogs shown above the
launcher window. Records at the New Game page: `[user32] show hwnd=55328`, `lease-expose hwnd=55328
change=1 old=0,0-0,0 new=0,0-640,480`, `gdi-primary-leave hwnd=55297`, `gdi-resident-window` for both
windows, and in that second `[3d] prof pid=26 samples=806 user=583 kernel=223` with the main thread at
556 ms user time.

Two causes were found.

**3a. The page was composed before its handlers had drawn.** `placement_check`
(`sdk/win32/user32/display.c`) exposed the whole rectangle of a window at its show, and `gdi_compose`
copied the window's surface. A fresh kernel surface is zero (black; `desktop.c`, comment at
`surface_carry`). The screen therefore went black at the show and the page arrived as its
`WM_ERASEBKGND`/`WM_PAINT` handlers drew, several hundred milliseconds later. On Windows 98 the screen
is one surface and a shown window changes no pixel until its handlers draw: the system "marks the
affected portion of the window as ready for updating and, at the next opportunity, sends a WM_PAINT
message to the window procedure" ([When to Draw in a Window](https://learn.microsoft.com/en-us/windows/win32/gdi/when-to-draw-in-a-window)).

Fix: each top-level window records the bounding box of everything drawn on its surface since the
surface was made (`u32_window.drawn`, fed by the flush in `paint.c`; the whole surface after a resize,
whose new surface carries the old bits and the class background). The lease composition takes a
window's pixels only inside that box (`drawn_rect` in `gdi_compose`, `gdi_expose` and
`placement_check`). Outside it the windows below stay on the screen. A window whose pixels belong to an
OpenGL driver is exempt (it keeps occluding with the neutral picture until its first frame). Growth of
the box is recorded without an extra exposure (`placement_drawn`), so the damage that caused it is the
only thing composed and a later hide still uncovers what the window covered.

Limit: the box is a bounding box. A window that first paints two distant controls and its background
afterwards shows black between them until the background arrives. The launcher's pages erase their
whole background first.

**3b. 24-bit pictures on the 16-bit screen were converted by two function calls per pixel.** During
the intro videos the profile is `[3d] prof pid=26 samples=1067 ... top=703b3000:225,703b1000:200,
703b2000:94` (gdi32 at 0x703b0000: `dib.c`'s `gdi_dib_copy_rect`, `w32_dib_encode`, `raw_rgb`), six
seconds in a row, with `present-cadence ... avg_us=64303..92869`. `gdi_dib_copy_rect` had no row case
for a 24-bit source on an RGB565/XRGB1555 destination and used its exact fallback. Since fx-hlaccel
the launcher's windows are RGB565. Added: `S_888 -> D_565`, `S_888 -> D_555`, `S_565 -> D_888`,
`S_555 -> D_888`, with the formulas of the existing cases (bit-for-bit equal to the per-pixel engine,
checked by the 7776-case equivalence test). Host cost of a 640x480 blit, scalar build: 1.08 ms before,
0.23-0.25 ms after.

Open, with its evidence: in the second the New Game page opened the profile was
`703b1000:91,703b2000:89,703b4000:45,703b3000:38` of 806 samples, which includes
`gdi_dib_blt_covered` (the general per-pixel engine) or many small palette copies; the records do not
say which requests reached it (stretch mode, colour key, mirrored or partly outside sources are the
engine's remaining cases, `bitmap.c blt_covered`). A candidate (converting only the used palette
entries for small copies) was measured on the host and gave 25 % on an 8x16 cell, too little to be the
cause; it was not kept. Finding the request needs a per-call record on the trial machine (section 6).
The launcher binary is not available on the workstation, so its drawing sequence cannot be replayed
(the same limit as `docs/validation/hlmenu.md`).

The same second also holds the page's own input and output: `[3d] ops pid=26 ... 266.12:339/19,
265.18:309/35, ... 3.0:247/5, 4.0:239/7` (about 250 file opens and closes and 340 calls of class 266)
with `kernel_ms=223`. The page loads its pictures and settings each time it opens; that part is the
program's and was not changed.

## 4. Other observations, not changed

- `[hungtask] blocked task=desktop#54 ... chain=hl.exe#109 ... request desktop#54 peer=26 age_ms=4454
  ... head=00000e03`: while hl.exe was deadlocked the desktop waited on a request to it in bounded
  25 ms steps for more than 10 s. It recovered when the owner ended the task. The deadlock is the
  cause; the desktop's dependency on an unresponsive client is worth its own look.
- `click-delay hwnd=55297 msg=201 ... queue_ms=3152` (four records) and `dialog-hidden hwnd=55323
  ms=7410`: clicks waited 2-3 s in the queue while the intro videos played. The main thread was busy
  drawing video frames through the slow conversion of 3b; expected to shrink with it.
- `empty-peek pid=26 window_ms=2031 peeks=43500 empty=43034 ... work_us=884191`: the launcher's idle
  loop polls `PeekMessage` about 20 000 times a second and uses a whole CPU. That is the program's
  loop; it competes with its own animation thread and painting.
- `file-fail ... path="D:\n5.tmp" access=40000000 ... error=5`: a write probe on the CD drive,
  refused as a read-only volume refuses it.

## 5. Tests

New regressions (each fails on the base code):

| Test | Asserts | On base |
| --- | --- | --- |
| `tests/host/win32/user32/hltrain_test.inc` `test_hltrain` | with another thread holding USER's lock, `ChoosePixelFormat`, `DescribePixelFormat`, `GetDeviceGammaRamp` and `w32_user_display_mode` return within 10 s; the published mode follows `ChangeDisplaySettings` | `hltrain_test.inc:85: !joined` |
| `tests/host/win32/gdi32/engine_test.c` `quake3` | USER's mode query is never made with GDI's lock held; the queries registered with `w32_gdi_user_display` answer display DC questions | `q3_mode_queries_locked` assertion (and no such export) |
| `hltrain_test.inc` `test_hltrain_sections` | a full-screen page shown above the leased launcher leaves the screen unchanged until it draws, appears where it has drawn, uncovers the launcher when hidden or destroyed; RAM and resident composition, 16 and 32 bpp | `kept=0 upper=0` (scanout 0x0000) |
| `tests/host/display_present_frames_test.c` `lease_cursor_promoted` | promotion at motion and at a request, shape/colours/position, no exclude/draw afterwards, colour pointer and refused shape stay in software, `promoted=1` in the record | new behaviour |
| `tests/host/win32/gdi32/copyrows_test.c` costs | a 24-bit source on a 16-bit destination costs at most 2.5 times the 32-bit source's row loop | 4.1 times |

Suite results are in `build/codex/hltrain-report.md`.

## 6. What the trial machine must show

1. Training and New Game: after the click, `[gl]` records for the hl.exe pid (`wgl phase=make-current
   reason=ready`), no `check=user-lock-wait`, no `[hungtask] blocked task=desktop`.
2. Cursor: at the end of the launcher's lease, `lease-cursor ... draws=` near zero and
   `lease-cursor-hw ... final=hw ... promoted=1`.
3. Menu sections: `lease-expose hwnd=<page> change=1 old=0,0-0,0 new=0,0-0,0` at the show (the page
   has drawn nothing yet) and no black frame; the owner's eye is the evidence for the picture.
4. Intro videos: `[3d] prof` without `703b3000`/`703b1000` (gdi32 base + 0x3000/0x1000) at the top;
   `present-cadence avg_us` near the video's frame interval.
5. If a section still arrives late: the `[3d] prof` line of that second, to see whether
   `gdi_dib_blt_covered` (gdi32 base + 0x1950..0x2a80 in this build) is still at the top.
