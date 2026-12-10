# fx-hlplay-gl: Half-Life starts with the hardware OpenGL renderer

Directive `docs/directives/fx-hlplay.md` (in git history), Lane A, with the owner's amendment
of 2026-11-18 23:00: Half-Life must start with the hardware OpenGL renderer
without the user touching Video options, and choosing a renderer in the game's
Video modes dialog must also work.

Evidence: the trial log of upd12a (`legacy/local/physical/hl-upd12a-2242/`,
read in place) and the retail binaries on the owner's CD image, read in
memory and in a deleted scratch copy (hl.exe SHA-256 prefix
`ffa4c95160419d30`, TimeDateStamp `0x36580dc5`, the identity of the trial
log's `pe=36580dc5:00127000`; hw.dll `7a62c4a6d92b5fc7`; sw.dll
`22b83ebfe6fce179`). No byte of the game is in the repository.

## Why the trial ran the software renderer

- `[win32] start pid=23 ... shims=ddraw-wined3d@1(hw.dll)`, then only
  `DDRAW.dll`, `WINMM.dll`, `mciavi32.dll` and `msvfw32.dll` were demanded:
  no `opengl32.dll`, no `wineddraw.dll`. hw.dll was never loaded.
- hl.exe 1.0 chooses the engine DLL from its own setting `EngineType`
  (below). Absent or out of range, it is 1, the software renderer
  (`sw.dll`, DirectDraw 640x480x16), and hl.exe writes it back at every start.
  A Windows 98 user gets OpenGL only after choosing it once in
  Configure > Video > Video modes.
- The record `[win32] load check=wined3d-unavailable module=ddraw.dll` was
  misleading: with an importer list the executable's own `ddraw.dll` is the
  authored DirectDraw by design. It now reads `authored-ddraw-scoped`.
  hw.dll's binding record `ddraw.dll=wineddraw.dll` never reached the log,
  because the kernel's record filter (`diag_token`) refuses `=`; it is now
  `ddraw.dll:wineddraw.dll` (or `ddraw.dll:wined3d-unavailable` when the
  builtin is missing).

## Sources

- **The binary (primary source for this build).** hl.exe is an MFC
  application: `SetRegistryKey("Valve")` at `0x40d3a3`, application title
  string 57344 (`AFX_IDS_APP_TITLE`) = `Half-Life`, profile section
  `Settings`. Its settings loader (`0x40df10`) reads with
  `GetProfileInt`/`GetProfileString` and writes back:
  - `EngineType` (DWORD): accepted 1..3, else 1. The `-vt` switch maps `gl` to
    2, `d3d` to 3, anything else to 1, and writes it back (`0x40e2ab`); the
    HL_Res string 138 reads "-vt requires software, gl or d3d". The engine
    loader (`0x419ec0`) loads `hw.dll` for 2 and 3, `sw.dll` otherwise,
    through `Eng_Load` (`0x42aa30`), which unloads a different engine first
    ("Eng_Frame: Unloading engine"). A renderer change therefore swaps the
    engine DLL inside the running process at the next game start.
  - `EngineGLDriver` (string): default `3dfxgl.dll` when `LoadLibrary("glide2x")`
    succeeds, else `Default` (the system opengl32.dll); other names load from
    `gldrv\`. The CD's `gldrv\drvmap.txt` lists `Default` and
    `3dfxgl.dll 3Dfx Mini Driver`.
  - `EngineD3DDevice` (string, `Default`), `EngineMode`, `EngineModeW/H/BPP`
    (640, 480, 16), `EngineModeWindowed`, `EngineModeCaptured`,
    `LauncherWidth/Height/BPP`, `EngineStartMap`, `EngineTraining*`.
  - The Video modes dialog (`0x4724xx`) always lists `&Software`; it lists
    `Open&GL` when physical memory is at least 23 MiB (`0x45b5d8`), and
    `&Direct3D` only when `QueryInterface(IID_IDirect3D3)` succeeds on
    hl.exe's own DirectDraw (`0x421190`).
  - hw.dll asks `ChoosePixelFormat` for `PFD_DRAW_TO_WINDOW |
    PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER`, 24 colour bits, 32 depth bits, no
    stencil (its static descriptor), the GLQuake `bSetupPixelFormat` request,
    and uses `GL_SGIS_multitexture` only when the extension string has it.
  - hl.exe's only `CreateProcessA`/`WinExec` calls start the Sierra updater
    (`%s\hlupd.exe`); the binary never restarts itself.
- Microsoft, [CWinApp::SetRegistryKey](https://learn.microsoft.com/en-us/cpp/mfc/reference/cwinapp-class#setregistrykey):
  settings go to `HKEY_CURRENT_USER\Software\<company>\<application>\<section>`;
  [GetProfileInt](https://learn.microsoft.com/en-us/cpp/mfc/reference/cwinapp-class#getprofileint)
  reads a `REG_DWORD`. Hence `HKCU\Software\Valve\Half-Life\Settings`.
- Microsoft, [ChoosePixelFormat](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-choosepixelformat)
  and [PIXELFORMATDESCRIPTOR](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-pixelformatdescriptor):
  the closest supported format is returned; the caller checks it.
- Valve Developer Community, [Command line options (GoldSrc)](https://web.archive.org/web/2023/https://developer.valvesoftware.com/wiki/Command_line_options_(GoldSrc))
  (archived copy; the live page refuses automated readers): `-gl`, `-soft`,
  `-d3d` ("removed since 2013 SteamPipe update ... Direct3D 6") and the
  deprecated `-vid_mode`/`-vt` ("would've set the rendering mode"). The
  1998 hl.exe has `-vt` and `-vid_mode` only; `-gl`/`-soft` are later
  launchers.
- Sierra's 1998 readme on the CD (Italian edition): video settings are made
  in Configurazione\Video\Modalità video; OpenGL needs the "3Dfx Mini Driver"
  on 3Dfx cards, "Standard" elsewhere; on S3 Savage the 1998 game supported
  software and Direct3D, with an S3 OpenGL driver announced. CiukiOS's
  OpenGL is the Mesa Savage driver Quake III already uses on the trial
  machine (upd12a log: `[3d] present method=blit reason=drm-swap`,
  `[gl] second ... software_spans=0 fallback=0`).

## Decisions

1. **Default renderer: a one-time registry value from the compatibility
   database.** `SHIMS.INI` entries gain an optional key `registry-once=`:
   HKCU values the loader writes before the program's entry point, once per
   user profile, with a marker value under
   `HKCU\Software\CiukiOS\Compatibility\RegistryOnce` named
   `<exe>:<TimeDateStamp>:<FNV-1a of the value>`. The hl.exe entry writes
   `EngineType=2` and `EngineGLDriver=Default`: the state hl.exe's own dialog
   leaves after one choice of OpenGL with the standard driver. Later choices
   in the dialog are kept (the marker exists); a changed entry applies once
   more. It also covers the owner's existing install, where hl.exe has
   already written `EngineType=1`.
   - Process-local: the value is not part of the kernel's
     `ciuki_w32_compat` record (no ABI change, no kernel change). Only HKCU,
     item syntax `HKCU\<key>\<value>=dword:<n>` or `=sz:<text>`, at most 8
     items and 255 bytes. A failed write leaves no marker (retried at the
     next start). Record: `[win32] load check=registry-once-applied|present|failed
     module=hl.exe`.
   - Rejected alternative: `-vt gl` on the Start-menu shortcut. hl.exe writes
     the switch back to `EngineType` at every start, so a later choice of
     Software or Direct3D in the dialog would be overwritten whenever the
     game starts from the shortcut, unlike Windows 98, and the existing
     shortcut of the owner's install would need rewriting.
   - An ntdll older than this change rejects the whole database because of
     the new key; ntdll and `SHIMS.INI` ship together in the image.
2. **Direct3D.** hl.exe's own DirectDraw is the authored one (fx-d3dinteg
   decision), which has no Direct3D (QueryInterface for IDirect3D/2/3 answers
   `E_NOINTERFACE`, now asserted by the ddraw ABI test), so HL's Video modes
   dialog lists only Software and OpenGL: Direct3D is refused cleanly by the
   game itself, never selected and never hung. `-vt d3d` still selects
   hw.dll's Direct3D renderer, which binds Wine's DirectDraw through
   `ddraw-wined3d@1(hw.dll)` (fx-d3dhl host evidence).
3. **Pixel format.** hw.dll's 24/32 request gets the accelerated XRGB8888 +
   D24 format (cost order of `gdi32/pixelformat.c`, unchanged). In a 16 bpp
   mode (hl.exe's default `EngineModeBPP` 16) the GL window's lease asks for
   32 bpp, so USER replaces the 16 bpp mode with 640x480x32 (the existing
   "another frame layout" rule of `w32_user_display_lease`). Not changed
   here; see "Remaining" for the Windows 98 ICD alternative.
4. **Renderer change in the dialog.** hl.exe applies it in-process: it writes
   `EngineType` and the mode, and `Eng_Load` swaps `sw.dll` for `hw.dll` at
   the next game start. The binary has no self-restart path (its only
   process starts run the Sierra updater). In the upd12a log the process
   exited with code 0 after an Ok/Cancel dialog with no `opengl32.dll` or
   `wineddraw.dll` demand before it. That is consistent with HL's quit
   confirmations (HL_Res strings 235 and 236), not with a renderer swap,
   which would have loaded hw.dll and opengl32.dll. The
   cause of that exit belongs to Lane B (self-close). With decision 1 the
   game starts in OpenGL without the dialog.

## Host evidence

- `tests/host/win32/shims` (production parser and process start): the image's
  `SHIMS.INI` gives retail hl.exe the registry-once value; applied on an
  install that already holds `EngineType=1` (now 2, driver `Default`, marker
  1); a later Direct3D choice (3) is kept on the next start; a fresh profile
  gets 2 before the first read; a failed write leaves no marker and is
  retried; syntax limits, ranking and conflicts; another identity gets
  nothing.
- `tests/host/test_mesa_wgl.py` (production WGL, gdi32 pixel formats, the
  complete Mesa 7.11 Savage driver, the copied Linux DRM verifier): hw.dll's
  pixel format request selects format 5 (XRGB8888, D24, no stencil, double
  buffered), the context opens the Savage DRM client (hardware path, not the
  software provider), Mesa reports no `GL_SGIS_multitexture`, and six frames
  of GoldSrc GL states (GL_Init, gl_ztrick depth ranges without depth
  clears, GL_POLYGON faces, alpha-tested textures, two-pass lightmaps with
  `glTexSubImage2D`, decals with polygon offset, studio strips and fans in
  smooth shading, additive sprites, translucent water, particles, the view
  model's depth range, an untextured polyblend, GL_Set2D QUADS with
  REPLACE/MODULATE) run with zero fallback, zero software spans, no GL error,
  no rejected submission and one present per frame (842 GPU triangles).
- `tests/host/win32/ddraw` `abi`: IDirect3D, IDirect3D2 and IDirect3D3 are
  refused by the authored DirectDraw.

Packets and registry models, not the game: the T23 run is the evidence for
the game itself. The report `build/codex/hlgl-report.md` lists the records.

## Round 2: `hl.exe -gl` on the T23 never showed a window (upd12a, 2026-11-18 23:10)

Trial log `legacy/local/physical/hlgl-2313/ciuki-logs.txt` (read in place):
pid 36 ran 13 minutes; main thread `hl.exe#127` 680-890 ms/s user time
whose longest calls in every one-second window were `Counter`
(QueryPerformanceCounter), `Native:69` (DEVCTL, the audio path) and
`Object`; audio thread producing; no `[win32] window ... event=show`, no
`present_lease`, no `[3d]`/`[gl]` record and no Display, Render3D or USER
call for the process. The first minutes (start, loads) are lost from the
ring. A second `hl.exe` (pid 56) found the first and left after
`ChangeDisplaySettings(NULL)`. So the engine ran frames on the CPU and
never handed one to USER or to the GPU.

### How hl.exe starts the OpenGL renderer (binary, primary source)

hl.exe 1.0 `VID_SetGameMode` (`0x419f00`, its own trace strings
`_SetGameMode`, `GL_SetMode and GL_Init`, `Force foreground`): for
`EngineType` 2 it calls `VID_SetDIBMode` (`0x4198a0`):
`ChangeDisplaySettingsA(640x480x16, CDS_FULLSCREEN)` (`0x41a320`, fields
`0x1c0000`), `SetWindowPos` of its **hidden** main window
(`HalfLifeLauncher`, `WS_POPUP|WS_CLIPSIBLINGS`, created without
`WS_VISIBLE` at `0x45df6b`) to 640x480 without `SWP_SHOWWINDOW`, a
"Loading..." `DrawTextA` and `UpdateWindow`; then hw.dll's `GL_SetMode`
(export table at `0x4ca1c4`) on that window: `ChoosePixelFormat` (24 colour,
32 depth), `SetPixelFormat`, `wglCreateContext`, `wglMakeCurrent`, `GL_Init`;
only afterwards `SetWindowPos(..., SWP_SHOWWINDOW|SWP_NOSIZE|SWP_NOMOVE|...)`
(`0x41a1b4`, flags `0x163`) and `SetForegroundWindow`. hw.dll has no
`CreateWindow`, `ShowWindow` or `ChangeDisplaySettings` import: the window
and the mode are hl.exe's. hw.dll's only `DirectDrawCreate` call
(`0x100450bd`) is in its Direct3D initialization.

### The defect class (generic, any wgl game)

1. **The GL provider is chosen at the first `wglMakeCurrent`, from the
   window's lease eligibility.** `opengl32 gl_mesa_bind` opens the Mesa
   hardware driver only when `w32_user_gl_target` says the window may take
   the full-screen lease and the lease is granted; the choice is permanent
   for the context (`mesa_selected`). USER answered yes only for a
   **visible** captionless top-level popup. A full-screen engine that makes
   its context current before showing its window (Half-Life; the "created
   hidden, then shown" pattern) got the CPU provider for the whole session:
   frames rasterized in user mode at full CPU, and while the window was
   hidden every `SwapBuffers` failed in `StretchDIBits` without a record.
   That is the T23 picture (user-mode CPU, no Render3D, no lease, no
   present). On Windows 98 the ICD binds the hardware context to the window
   whatever its visibility (Microsoft, `wglMakeCurrent`/`SetPixelFormat`
   place no visibility condition).
2. **Colour depth.** hw.dll's 24-bit request got XRGB8888 in hl.exe's
   16 bpp mode, so the context did not match the mode hl.exe had set: the
   lease could not alias the CDS carrier's grant and needed a second mode
   switch to 32 bpp (a desktop round trip that can be refused, and a refusal
   with `ERROR_GEN_FAILURE` marks the window `lease_failed` for good).
3. **The ddraw-wined3d importer binding** loaded and initialized
   `wineddraw.dll`, `wined3d.dll` and their imports (`opengl32.dll` included)
   at hw.dll's load in every renderer, though only Direct3D uses them; their
   PE32 execution on CiukiOS has no hardware evidence (lead's suspect #3).

Which of 1-3 stopped the T23 run cannot be told from the log (its start is
lost); 1 alone reproduces every recorded symptom, 2 and 3 are on the same
path. All three are fixed generically.

### Fixes

- **USER, full-screen GL window** (`user32/display.c`
  `u32_gl_lease_eligible`, used by `paint.c w32_user_gl_target`): a top-level
  captionless popup is lease-eligible when visible, and also while hidden
  when it is the window of the full-screen mode: client size equal to the
  mode the process set with `ChangeDisplaySettings`, or, with no such mode,
  to the whole display. A small hidden helper window (extension probe), a
  captioned or a child window never leases, so they never switch the mode.
  Deviation: frames presented while such a window is still hidden reach the
  leased screen (the program owns the full-screen mode; engines show the
  window right after `GL_Init`).
- **gdi32 `ChoosePixelFormat`**: ranks the formats of the current display
  depth (the process's CDS mode, else the desktop's) first, after the
  accelerated class; formats of the other depth stay listed with the same
  indices. Sources: Microsoft, [ChoosePixelFormat](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-choosepixelformat)
  (a request for more colour bits than the device context offers returns
  the depth it offers; the caller must check the result);
  [PIXELFORMATDESCRIPTOR](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-pixelformatdescriptor);
  OpenGL FAQ, [Microsoft Windows Specifics](https://opengl.org.ru/docs/faq/mswindows.htm)
  (acceleration depends on the desktop colour depth);
  Khronos forum, [pixel format enumeration](https://community.khronos.org/t/pixelformat-enumeration/50651)
  (the enumerated formats have the colour depth of the current display
  mode). Quake III asks for the desktop depth itself and is unchanged; a
  game in a 16 bpp mode now gets RGB565 (Mesa Savage renders 16 bpp, trial
  probe `rgb565=1`), and its lease aliases the CDS carrier's grant.
- **Loader, delay load** (`ldr/loader.c` `bind_descriptor`/`bind_symbol`,
  new `ntdll/delay_import.c`): the importer's redirected `ddraw.dll`
  imports get ntdll thunks; `wineddraw.dll` (and through it `wined3d.dll`,
  `opengl32.dll`) is loaded under the loader lock at the first call, the
  export is cached, the module stays loaded. Model: Microsoft,
  [Linker support for delay-loaded DLLs](https://learn.microsoft.com/en-us/cpp/build/reference/linker-support-for-delay-loaded-dlls)
  and [Understand the delay load helper function](https://learn.microsoft.com/en-us/cpp/build/reference/understanding-the-helper-function).
  Exports and signatures: Wine 9.0 `dlls/ddraw/ddraw.spec`, `dlls/ddraw/main.c`.
  An OpenGL session of hw.dll maps no Wine module; `-vt d3d` loads them at
  `DirectDrawCreate`. A failed delay load returns `DDERR_GENERIC` (the D3D
  renderer is refused, the game does not stop).

### Host evidence (round 2)

- `tests/host/win32/user32/test_gl_lease_patterns.py` (production
  `display.c`: CDS, carrier, lease, eligibility; ASan/UBSan): pattern A (CDS
  before `CreateWindow`, visible popup: carrier grant aliased, presents on
  one token), pattern B (Half-Life: hidden full-screen popup, CDS 640x480x16,
  resize, `wglMakeCurrent` while hidden gets the lease, presents after the
  show; a 32 bpp context in the 16 bpp mode gets its own grant), pattern C
  (no CDS, hidden desktop-sized popup, lease at make-current, presents after
  show); negatives (hidden 1x1 probe, captioned, child, off-size hidden
  window: no lease, only the carrier's grant). With the old visible-only rule
  the test fails at pattern B.
- `tests/host/test_mesa_wgl.py` (both tiers): Half-Life's GL path in a
  32 bpp mode (format 5, XRGB8888 D24) and in its default 16 bpp mode
  (format 6, RGB565 D24, accelerated): Mesa Savage hardware provider, 6
  frames, 6 presents, 842 GPU triangles, zero fallback, zero software spans,
  in both.
- `tests/host/win32/test_loader.py` search case (run on the H0 model):
  loading `hw.dll` under `ddraw-wined3d@1(hw.dll)` maps no `wineddraw.dll`,
  its IAT holds the thunk, the first resolution loads `wineddraw.dll` once
  and returns the export, later resolutions are cached, without the hook the
  binding is eager as before.

## Round 2, second session (2026-11-19): game start sequence, colour depth, records

Read in place again: the T23 log `legacy/local/physical/hlgl-2313/ciuki-logs.txt`,
the upd12a log `legacy/local/physical/hl-upd12a-2242/ciuki-logs.txt`, and the
retail hl.exe/hw.dll (identities above), disassembled in the session
scratchpad only. A host execution of the retail game is not possible here:
the host adapter (`tests/host/win32/adapter`) runs console PE fixtures over a
kernel32 subset, not USER/GDI/OpenGL/DirectSound programs, and host Wine is
not CiukiOS's personality. The sequence below is from the binaries; the
production USER/GDI/WGL/Mesa code paths it reaches are exercised by the host
tests.

### hl.exe 1.0 starts the engine only when a game starts

- The engine DLL is loaded by `VID_SetGameMode` (`0x419e80`, trace string
  `VID_SetGameMode`) through `0x419ec0` (`hw.dll` for `EngineType` 2 and 3,
  `sw.dll` otherwise) and `Eng_Load` (`0x42aa30`); hl.exe never loads it at
  launcher start. `Eng_Load`: CD check (`0x4099e0`, three tries two seconds
  apart), `LoadLibrary`, the export table, the engine window (`0x45df80`:
  class `Half-Life`, `WS_POPUP|WS_CLIPSIBLINGS`, owned by the launcher
  window, desktop-sized, hidden), `_SetGameMode` (`0x419f00`) with its
  no-show flag set (`0x4cd0c4`=1): for OpenGL `VID_SetDIBMode`
  (ChangeDisplaySettings 640x480x16 `CDS_FULLSCREEN`, the hidden window
  resized), then hw.dll's `GL_SetMode`/`GL_Init` on the hidden window; then
  the engine's init export, `Eng_Load:  Running a frame`,
  `Bringing Engine to Top` and `MakeEngVisible` (`0x41a790`):
  `ShowWindow(engine, SW_SHOW)`, `ShowWindow(launcher, SW_HIDE)`,
  `SetForegroundWindow(engine)`, `SetFocus(engine)`. Correction to the first
  part of round 2: on this path the engine window is shown by
  `MakeEngVisible`'s `ShowWindow`; the `SetWindowPos(SWP_SHOWWINDOW)` at
  `0x41a1b4` is skipped by the flag and serves later mode changes. The
  order (context made on the hidden window, shown afterwards) is the same.
- hw.dll `GL_SetMode` (`0x10095080`) with the `Default` driver: `GetDC`,
  `ChoosePixelFormat`, `SetPixelFormat`, `DescribePixelFormat` (GDI), then
  `wglCreateContext`/`wglMakeCurrent` through its QGL table; a failure shows
  a `MessageBoxA` and returns 0.
- If `_SetGameMode` fails, `Eng_Load` frees hw.dll, unloads the engine and
  returns the launcher's error string 428 (OpenGL), 429 (Direct3D) or 430
  (software).
- The engine window's `WM_ACTIVATEAPP` handler (`0x45bd90`): a deactivation
  while a game runs (`0x4c7300`=1) calls `0x41a3b0`: `ShowWindow(engine,
  SW_HIDE)`, `ShowWindow(launcher, SW_MINIMIZE)` and, in OpenGL,
  `ChangeDisplaySettings(NULL, 0)`; the main loop keeps running.

### What the T23 log then shows

- `peak_commit=71102464` means hw.dll was loaded, so a game start
  (`VID_SetGameMode`) happened; its records are lost with the start of the
  ring.
- For the last 13 minutes pid 36 held no display lease: no `[3d] cpu
  pid=36` record (the kernel writes one per second for a lease holder, as for
  pid 23 in the upd12a log), no `present_lease`, no `[user32] display`, no
  window or focus record. So no full-screen mode of the program was active
  in that window either (a CDS mode holds the carrier's grant).
- The main thread's calls (`Counter`, i.e. QueryPerformanceCounter, and
  `Native:69`, i.e. `CIUKI_SYS_DEVCTL`) at 85 % user time are those of
  hl.exe's main loop; the upd12a software session spent 500-850 ms/s the same
  way in the launcher menu, so the figure alone does not show where the loop
  was.
- Two hl.exe paths end in exactly that state: the `_SetGameMode`/`GL_SetMode`
  failure path (hw.dll freed, error dialog, display mode restored), and the
  deactivation path above (engine hidden, launcher minimized, mode
  restored). Both start at the game-start transition whose records are lost.
  Before the mode change `_SetGameMode` releases hl.exe's own DirectDraw
  (`0x421450`: FlipToGDISurface, surfaces, Release), so the 640x480x16 mode
  is a `ChangeDisplaySettings` mode with USER's carrier grant
  (`VID_SetDIBMode` takes the CDS branch, `0x41a380`). On the upd12a build
  the most consistent chain is then: `wglMakeCurrent` on the hidden window
  selects the software provider (USER: not eligible while hidden); hw.dll's
  24/32 request got XRGB8888, so the first present after `MakeEngVisible`
  asks USER for a 640x480x32 lease in the 16 bpp mode; USER releases the
  carrier's grant (`w32_user_display_lease`, "another frame layout") and
  asks the desktop for a new mode; when that request is refused or revoked
  the program is left with no lease and no mode; a deactivation from then
  on makes hl.exe hide the engine window and minimize the launcher.
  This is inference from the binaries and the code; the log has no record
  of the transition.
  Round 2's three fixes remove the CiukiOS causes found on that transition
  (software provider for the hidden window, 32 bpp context in the 16 bpp
  mode with its second mode switch, the Wine Direct3D stack initialised in
  an OpenGL session). This session adds the records that name the path in
  one log (below) and the lead's colour-depth rule.

### Colour depth like Windows 98 (lead decision 4)

`sdk/win32/gdi32/pixelformat.c offered_formats`: while the process holds a
full-screen mode it set (`w32_user_display_mode`, the CDS/DirectDraw mode
USER records), the driver formats offered as accelerated are those of that
mode's depth; the other depth's formats are described
`PFD_GENERIC_FORMAT` (Windows' generic implementation) and rank after them
in `ChoosePixelFormat`. Indices are unchanged; a format of the other depth
stays selectable as the closest match. On the desktop (no program mode) the
driver's whole set is offered as before, so WineD3D's adapter enumeration,
made on the desktop before a game's mode change, keeps every format. With no
qualified driver nothing is described generic and the mode's depth only
breaks ties. Effect: Half-Life in its 16 bpp mode gets RGB565 (format 6 with
the Mesa Savage model); Quake III's own enumeration (`GLW_ChoosePFD` skips
generic formats) in a 16 bpp mode picks RGB565 (format 2) instead of the
XRGB8888 format that forced a second mode switch; 32 bpp modes are
unchanged (format 5 / 9). Sources: Microsoft
[ChoosePixelFormat](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-choosepixelformat),
[PIXELFORMATDESCRIPTOR](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-pixelformatdescriptor)
(`PFD_GENERIC_FORMAT`, `PFD_GENERIC_ACCELERATED`); OpenGL FAQ
[Microsoft Windows Specifics](https://opengl.org.ru/docs/faq/mswindows.htm);
Khronos forum [pixel format enumeration](https://community.khronos.org/t/pixelformat-enumeration/50651).

### New records (decisive in one log)

- opengl32 `mesa.c provider_record`: `[gl] provider=software reason=<window|refused|size|target> error=<e> c=<hglrc> width= height= bpp=`,
  once per context, when its first `wglMakeCurrent` leaves it on the
  software provider because USER gave no full-screen lease (`window`: not a
  top-level captionless popup, or hidden and not sized to the mode;
  `refused`: the lease request failed, with its error; `size`: the lease does
  not match the drawable). Not on the frame path (the per-frame debug sink
  rule of `present.c` is kept).
- user32 `windows.c pos_refused`: `[user32] position refused stage=<place|order> pid= tid= hwnd= flags= visible= error=`
  when the desktop refuses a top-level `SetWindowPos`/`ShowWindow`
  placement or stacking (the call returns FALSE and the window keeps its
  state; Half-Life never checks `ShowWindow`). At most 32 per process.

### Host evidence (second session)

- `tests/host/win32/gl/kernel_replay.c mode_formats` (production gdi32 with
  the qualified driver set of `default_formats(2)`): in a 16 bpp mode only
  formats 2 and 4 are accelerated, hw.dll's request gets RGB565, the Quake
  III enumeration gets format 2; in a 32 bpp mode formats 1, 3, 5, 9 and
  format 9; with no mode the driver set and choices are unchanged. Fails on
  the old code (no format is ever described generic by mode).
- `tests/host/mesa_wgl_test.c`: the context whose lease reply is inactive
  writes one `[gl] provider=software reason=refused` record, and only one
  across make-current calls.
- `tests/host/win32/user32/gl_lease_patterns_test.c` pattern D: a visible
  window created before the mode change, resized to the mode, aliases the
  carrier's grant (with A, B, C: CDS before CreateWindow, after it with a
  hidden window, and no CDS).
