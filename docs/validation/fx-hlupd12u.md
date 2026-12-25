# fx-hlupd12u: Half-Life on update upd12u, the launcher menu and the game's resolution

Directive `docs/directives/fx-hlupd12u.md` (2026-11-27). Evidence: the boot
log of upd12u on the trial machine (boot 84, S3 Savage/IX, 1024x768 panel;
`build/codex/evidence/boot-084-upd12u.log`, private, read in place) and the
retail binaries of the owner's installation, read in place from the private
backup (`hl.exe` TimeDateStamp 0x36580dc5, `hw.dll`, `hl_res.dll`,
`gldrv\3dfxgl.dll`, `gldrv\drvmap.txt`). No byte of the game is in the
repository; the disassembly was kept in the ignored `build/` tree and
deleted. Nothing was run on the trial machine. The previous trial's log
(upd12t, boot 81) was read for comparison.

## 1. What the log shows

Two runs of `hl.exe` in boot 84.

**Run 1 (pid 35, started from the AutoPlay prompt at 468.7 s).**

- The launcher's window was shown 7.5 s after the start and the desktop
  refused it the foreground three times: `[desktop] foreground refused
  pid=35 window=13 why=activate foreground=0 input=0 lock=0`. The prompt had
  appeared 166 ms before the launch (first frame 468.541 s, launch
  468.707 s), so the launch came from the first press of a quick double
  press and the next press landed on the desktop after the launch.
- The process never held a display lease (no `present_lease=grant pid=35`,
  no `[user32] display phase=` record): the launcher, which is a 640x480x16
  full-screen program, ran as a window of the 1024x768x32 desktop.
- During its two opening movies the desktop marked the window not
  responding (`not-responding pid=35 window=13 state=1 cause=ping`, at
  482.9 s and 500.2 s, cleared when each movie ended), and the clicks made
  meanwhile were delivered 19 to 22 s late (`click-delay ... desk_ms=22609`).
- The owner opened Configure, Video, Video modes: one click in the mode
  list, the OpenGL driver list opened, one of its two entries chosen, OK.
  The process then left with code 0 after the quit confirmation.

**Run 2 (pid 37, started from the Start menu at 548.1 s).**

- The launcher got its mode: `mode=273 640x480x16`, `present_lease=grant`,
  `path=flip`; movies and menu ran full screen.
- New Game, Easy, the CD prompt answered: `hw.dll` loaded, the engine's mode
  was **1024x768x16** (`mode_path mode=279 path=native-driver result=0`,
  `display phase=cds-ready hwnd=40090 size=1024x768x16 result=0`), the
  engine window was shown, and `gldrv\3dfxgl.dll` was loaded and bound
  (`module pid=37 name=3dfxgl.dll`, every `gl*`/`wgl*` export looked up).
  No `opengl32` context, no `[gl]` and no Mesa record for pid 37.
- About 3 s later the engine window was hidden, the mode went back to the
  desktop's and then to 640x480x16, and the launcher showed an OK/Cancel
  message (HL_Res string 428, "La modalità OpenGL selezionata non è
  supportata dalla scheda video").
- From 612.9 s the log is disturbed by an SSH `ciuki-areatest run
  only=games.q3.timedemo`, which took the foreground and minimised the
  launcher; the records after it are not the game's own behaviour.

**Previous trial (upd12t, boot 81, the same installation).** The game ran:
`mode=276 800x600x16`, `[gl] path=render3d ... reason=mesa`, 25 to 45
frames per second on the Mesa Savage driver. `EngineGLDriver` was `Default`
then.

## 2. How hl.exe 1.0 chooses the mode and the driver (binary, primary source)

- Settings live in `HKCU\Software\Valve\Half-Life\Settings` (fx-hlplay-gl).
  The loader at 0x40df10 reads `LauncherBPP`/`LauncherWidth`/`LauncherHeight`
  (defaults 16, 640, 480: the launcher itself is a 640x480x16 program by
  design), `EngineType`, `EngineGLDriver`, `EngineD3DDevice`, `EngineMode`,
  `EngineModeW`/`H`/`BPP` (640, 480, 16), `EngineModeWindowed`. hl.exe
  imports no `EnumDisplaySettings`.
- The Video modes dialog builds its list in 0x4509f0. For the software
  renderer in full screen it calls `IDirectDraw::EnumDisplayModes` on its own
  DirectDraw (callback 0x4508c0: 15/16 bpp, 4:3). For OpenGL and Direct3D it
  uses a fixed table at 0x4bf840 (320x240, 400x300, 512x384, 640x480,
  800x600, 1024x768, 1152x864, 1280x960), always 16 bpp, filtered only by
  physical memory (0x450890); the mode test of the OK handler (0x450820)
  returns 1. No display API takes part in the OpenGL list.
- The OpenGL driver list is `gldrv\drvmap.txt` (0x473d00): `Default Default`
  and `3dfxgl.dll 3Dfx Mini Driver`. Choosing an entry copies its file name
  (0x473ca0); OK writes `EngineType`, `EngineMode`, `EngineModeW/H/BPP`,
  `EngineModeWindowed`, `EngineGLDriver` and `EngineD3DDevice`
  (0x4736a9-0x4737a0). The dialog's hint (string 469) tells owners of
  Voodoo, Voodoo 2 and Banshee cards to choose the 3DFX mini driver.
- An empty `EngineGLDriver` becomes `3dfxgl.dll` when
  `LoadLibraryA("glide2x")` succeeds, else `Default` (0x40e14a at start,
  0x472aa6 in the dialog).
- At a game start `hw.dll`'s `GL_SetMode` (0x10095080) loads the driver
  (`QGL_Init` 0x1006bad0: `LoadLibraryA`, every entry by `GetProcAddress`);
  a failed load ends in its error "Error initializing gl driver, check that
  the file '%s' exists". A loaded driver's failing `wglCreateContext` makes
  `GL_SetMode` return 0; hl.exe then unloads the engine and shows string 428
  (0x42b2d8). hl.exe has no fallback to another driver or renderer.
- `gldrv\3dfxgl.dll` imports `glide2x.dll` statically (52 functions).

## 3. Answers to the directive

**Item 1, "always starts at low resolution".** No CiukiOS step lost the
mode: the dialog wrote 1024x768, the engine asked for 1024x768x16 and the
native Savage path set it. The game start failed because `EngineGLDriver`
was `3dfxgl.dll`, written by the Video modes dialog in run 1 (it was
`Default` on upd12t). The 640x480 screen the owner came back to is the
launcher's own mode. Whether the entry was chosen on purpose or the
dialog's list mis-selected cannot be told from the log (the list is the
program's own control; see "Remaining").

What CiukiOS did differently from Windows 98 on that path: the image has
carried `GLIDE2X.DLL` and `GLIDE3X.DLL` in `C:\WINDOWS\SYSTEM` on every
machine since fx-voodoo12 (front DLLs whose exports answer 0 without a
board). On Windows 98 those DLLs exist only where a 3dfx kit installed its
board (Voodoo Graphics kit 3.01.00 `voodoo.inf`, Voodoo2 kit 3.02.02
`voodoo2.inf`, sources and hashes in `docs/design/f7-family-3dfx-voodoo.md`).
So on the trial machine `gldrv\3dfxgl.dll` loaded and failed only after the
mode change, and hl.exe's own default for a profile without the value would
be the 3dfx driver. On Windows 98 with the same adapter the 3dfx entry fails
too, at the driver's load.

**Item 2, the menu.** Run 1 is the defect: the launcher never became the
foreground window, so it had no full-screen mode, ran inside the desktop,
was marked not responding during its movies and received clicks late. Run 2,
where it had the foreground, shows the menu's window, mode, present and
input records in order (lease 640x480x16, flip present, ten buttons shown
and captioned, input latency 1 to 4 ms in the menu).

## 4. Changes

### 4.1 Foreground: a program the shell started (apps/desktop/client.c)

Microsoft, [SetForegroundWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setforegroundwindow),
Remarks: "No menus are active", and at least one of "The foreground lock
time-out has expired", "The calling process is the foreground process",
"The calling process was started by the foreground process", "There is
currently no foreground window, and thus no foreground process", "The
calling process received the last input event".

The desktop gave a launched program a grant that ends with the next press
aimed at another process (AllowSetForegroundWindow's rule), and tested
"started by the foreground process" only against a program's PID. When the
shell's own window is the foreground (the desktop, the taskbar, one of its
prompts; Explorer's on Windows) that test could never match, so a press on
the shell after a launch took the right away from the program the shell had
just started.

`fg_allowed` now also allows a process the shell started for the user (it
has a launch grant record: every launch origin but the Task Scheduler and a
background program's request), or the child of one, while the shell itself
is the foreground process. Menus still refuse it first; another program in
the foreground that took the last press still refuses it; the grant's own
time rule is unchanged.

Not changed: the desktop grants a display mode only to the application that
has the focus (fx-hlnew decision D2, a recorded difference from Windows 98).

### 4.2 The Glide DLLs load only with a 3dfx board (sdk/voodoo/glide/front.c)

`GLIDE2X.DLL`/`GLIDE3X.DLL` ask the kernel for the board at
`DLL_PROCESS_ATTACH` (`CM_VOODOO_QUERY`, which needs no session and answers
ENODEV without a board; opengl32's `gl_board_query` asks the same) and
return FALSE without one. Microsoft, [DllMain](https://learn.microsoft.com/en-us/windows/win32/dlls/dllmain):
"If the return value is FALSE when DllMain is called because the process
uses the LoadLibrary function, LoadLibrary returns NULL. (The system
immediately calls your entry-point function with DLL_PROCESS_DETACH and
unloads the DLL.)"; "If the return value is FALSE when DllMain is called
during process initialization, the process terminates with an error." The
CiukiOS loader does the same (`sdk/win32/ldr/loader.c`, error 1114
`dllmain-attach-failed`).

Effect on a machine without a board: `LoadLibrary("glide2x")` fails, a
module that imports the DLL fails to load, hl.exe's default driver is
`Default`, and `gldrv\3dfxgl.dll` fails at its load as on Windows 98. With a
board nothing changes: the per-chip build is still loaded at the first
export call, outside DllMain. The error code is ERROR_DLL_INIT_FAILED where
Windows 98 without the kit gives ERROR_MOD_NOT_FOUND.

The files stay in the image and in the System File Checker baseline. Both
front DLLs change (new hashes).

### 4.3 MCI "wait" lets sent messages through (sdk/win32/audio/mci.c)

Microsoft, [IsHungAppWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-ishungappwindow):
"An application is considered to be not responding if it is not waiting for
input, is not in startup processing, and has not called PeekMessage within
the internal timeout period of 5 seconds." Microsoft, [mciSetYieldProc](https://learn.microsoft.com/en-us/previous-versions/dd757163(v=vs.85)):
the yield procedure is "called periodically when an MCI device is waiting
for a command to finish because the "wait" (MCI_WAIT) flag was specified".
Microsoft, [The Wait Flag](https://learn.microsoft.com/en-us/windows/win32/multimedia/the-wait-flag):
"The user can cancel a wait operation by pressing a break key."
Wine 10.0 `dlls/winmm/mci.c` `mciDriverYield` (pinned archive
`wine-10.0.tar.xz`, `config/wine-pin.json`): without a yield procedure,
`PeekMessageW(&msg, 0, 0, 0, PM_REMOVE | PM_QS_SENDMESSAGE)`.

The wait of a "wait" command is in the MCI core here (`mci_execute`), and
its default yield only tested the break key, so a thread playing a movie
with `MCI_WAIT` called no `PeekMessage` for the whole movie. The default
yield now lets sent messages through first (the code `mciDriverYield`
already had, now shared), then tests the break key. A program's own yield
procedure still replaces it. Posted messages and input stay queued, as
before.

## 5. Host evidence

| Test | What it proves | Old code |
| --- | --- | --- |
| `tests/host/desktop/v3_test.c` `hlupd12u_shell_foreground` (in `tests.host.desktop.test_v3`) | The trial's sequence: answer to the prompt, AutoPlay launch, a press on the desktop, the window 7.5 s later takes the foreground. Also the child of a started program. Still refused: the scheduler's program, a program nobody started, an open menu, another program in the foreground. | Fails at the first assertion with the trial's record, `foreground refused pid=35 window=1 why=create foreground=0 input=0 lock=0`. |
| `tests/host/voodoo_front_test.c` (`tests.host.test_voodoo_front`, production `front.c` built `-m32`, fake kernel gate and loader), for glide2x and glide3x | No board, a failed kernel call and an unknown device refuse the attach and load nothing; a Voodoo Graphics or Voodoo2 attaches, loads its build once at the first call, forwards, frees it at detach; a missing build still answers 0. | Fails: the attach succeeds without a board. |
| `tests/host/win32/media/mci_test.c` (`test_mci_waveaudio_sequencer_traces`) | A default wait yields to sent messages at every turn; the break key is tested after one yield; a program's yield procedure replaces the default. The pinned trace is unchanged. | Fails at `mci_peeks > peeks`. |

The Glide DLLs link with the changed front and keep their exports and
imports (`tests.host.test_voodoo_glide`, `tests.host.test_voodoo_image`).

## 6. Records to read on QEMU and on the trial machine

- `[desktop] foreground refused pid=<hl>`: none when Half-Life is started
  from the AutoPlay prompt, also after a press on the desktop while it
  loads.
- `[user32] display phase=lease hwnd=<launcher> size=640x480x16 result=1`
  and `present_lease=grant pid=<hl> ... mode=273` in that run.
- `[desktop] not-responding pid=<hl>`: none during the two movies when the
  launcher runs as a window.
- `[win32] load check=dllmain-attach-failed module=glide2x.dll` when a
  program asks for the Glide DLL on a machine without a Voodoo; on a
  machine with one, `[voodoo]` records as before.
- With `EngineGLDriver=Default`: `[win32] demand ... op=library
  dll=opengl32.dll`, `[gl] path=render3d ... reason=mesa`, `mode=279
  1024x768x16` for the owner's current mode choice.

## 7. Remaining

- The owner's profile still holds `EngineGLDriver=3dfxgl.dll`. With these
  changes New Game fails at the driver's load, as on Windows 98; the game
  starts when the OpenGL driver is set to "Default" in Video modes. Whether
  CiukiOS should correct that value itself is a decision for the lead (the
  report lists the options).
- Whether the launcher's driver list selects the entry that was clicked was
  not replayed: the host twin of the real launcher
  (`tests.host.win32.installers.test_halflife`) needs the owner's disc and
  key, which this lane did not use.
- The OpenGL mode list is the program's fixed table: it offers 1152x864 and
  1280x960 on a 1024x768 panel, and hl.exe ignores a failed mode change
  (0x4199ba). Not a CiukiOS defect; not changed.
