# fx-hlnew: Half-Life "New Game" on upd12o

Directive `docs/directives/fx-hlnew.md`. Evidence: the owner's trial log of
upd12o (boot 63, Half-Life pid 19; Worms Armageddon pid 46 as described in the
directive) and the retail binaries of the owner's installation, read in place
from the private T23 backup (`hl.exe` TimeDateStamp 0x36580dc5, `hw.dll`,
`gldrv\drvmap.txt`, `wa.exe` 26 Apr 1999). No byte of the games is in the
repository.

## 1. The CDS carrier's lease came back empty (USER32)

Trial records, in order: `create ... hwnd=31776 parent=0 class=Static` (the
ChangeDisplaySettings carrier), `[desktop] focus pid=19 window=8`,
`present_lease=grant ... result=0`, then USER32
`display phase=lease hwnd=31776 ... result=0 ... foreground=31745` and
`phase=cds-lease ... result=-1`. The desktop granted the mode; USER32's copy
of the grant (`w->lease.active`) was still empty and `GetForegroundWindow`
still named the launcher.

Cause: the launcher thread loaded hw.dll for about 5 s without pumping while
the owner moved the mouse. Inside the carrier's `CreateWindowEx` and
`SetForegroundWindow` waits those `DESK_MOTION` packets are held
(`mouse_held`, win16fix `c4d9e7d2d`, 2026-11-20: no hit test inside a pending
USER call), and every later event of the thread was queued FIFO behind them,
including the desktop's `DESK_V3_ACTIVATE` and `DESK_V3_LEASE_EVENT`.
`deferred_drain` stopped at the held head, while the `DESK_V3_RESULT` of the
request bypasses the queue and ended the wait. Not a regression from upd12n:
`c4d9e7d2d` is in `dc66d4e46`; the failure needs pointer input during the
engine load (the automated run had none).

Windows retrieves a thread's sent and posted messages before its input
(Microsoft Learn, [About Messages and Message Queues](https://learn.microsoft.com/en-us/windows/win32/winmsg/about-messages-and-message-queues));
[SetForegroundWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setforegroundwindow)
activates and [ChangeDisplaySettings](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa)
changes the mode inside the call whatever input is pending.

Fix (`sdk/win32/user32/desktop.c`, `control_past_held`): with a held pointer
event at the head of the queue, the oldest queued non-input event behind it is
dispatched; input events (pointer and key) keep their place and order, an
event of a window still being created still stops the scan. Every lease
caller goes through this queue (CDS carrier, DirectDraw exclusive mode and
the OpenGL drawable through `w32_user_display_lease`, the GDI presenter).
Host test `hlnew_test.inc` reproduces the trial records exactly without the
fix (`phase=lease ... result=0 ... foreground=<launcher>`, `cds-lease
result=-1`) and passes with it, for CDS and for a direct window lease.

Not changed: the desktop still grants a mode only to the application that has
the focus (`lease_request`, `desk_lease_same_app`); see decisions.

## 2. Why 3dfxgl.dll (registry, not a fallback)

From `hl.exe`: the launcher's `SetVideoMode` (0x41a320) calls
`ChangeDisplaySettingsA(dm, CDS_FULLSCREEN)` and its caller at 0x4199ba
ignores the result; the GL driver passed to hw.dll's `GL_SetMode`
(0x41a13e) comes from 0x40d1b0: `EngineGLDriver` empty or "default" gives
NULL (hw.dll then loads `opengl32.dll`, 0x1006bae6), any other value gives
`gldrv\<value>`. The default written by the launcher (0x40e14a and the Video
dialog 0x472aa6) is `3dfxgl.dll` only when `LoadLibraryA("glide2x")`
succeeds, else `Default`; every CiukiOS log refuses `glide2x`
(`load check=missing-dll module=glide2x`). So the owner's profile held
`EngineGLDriver=3dfxgl.dll`, written through the Video modes dialog (it lists
`gldrv\drvmap.txt`: `Default` and `3dfxgl.dll 3Dfx Mini Driver`), and the
registry-once marker of fx-hlplay-gl was already present. The CDS failure did
not choose 3dfxgl; fixing item 1 alone does not bring opengl32 back on that
profile.

Change (`assets/win32/SHIMS.INI`): the registry-once value adds
`EngineD3DDevice=sz:Default` (the third value the Video dialog writes on OK,
0x47377a-0x4737a0). The marker is the FNV-1a hash of the value text, so
profiles marked by the upd12o value get `EngineType=2`,
`EngineGLDriver=Default` once more (decision below).

## 3. c000008f (STATUS_FLOAT_INEXACT_RESULT)

Both trap sites are ordinary inexact operations executed with the x87
precision mask (FCW bit 5) clear:

- `hl.exe+0x3e1da`: `fildl; fmuls 0.001; fcoms` in the launcher's own timer
  code (0x43e1d1); #MF is reported at the next waiting instruction (Intel SDM
  Vol. 1 8.6). The same code ran without a trap before New Game.
- `opengl32.dll+0xd56cb` (the shipped build, sha256 `1a921b59...`, map
  `__mesa_create_framebuffer` region): `fld1; fdivp; fstps`, Mesa's
  `_MRD = 1.0 / _DepthMaxF` during `wglCreateContext`.

`w32_exception_code` names #MF c000008f only for `FSW & ~FCW & 0x20`, so the
thread's FCW had PM clear. Windows starts threads with FCW 027F and MXCSR
1F80 (SDM Vol. 1 8.1.5, 10.2.3; Wine 10.0 `dlls/msvcrt/math.c` `_fpreset`).

Checked and excluded (no path loads an unmasked control word):

- Kernel: `fpu_init` builds `w32_init_image` 027F/1F80; `fpu_handle_nm`,
  exception delivery (`fpu_signal_reset`), `NtContinue`/`SetThreadContext`
  (`w32_context_apply`), APC and suspend round trips keep the program's own
  words; the kernel is built with `-mno-80387 -mno-sse -mno-mmx` and has no
  MMX/SSE outside `fpu.asm`. No FPU change since upd12n (`dc66d4e46`); fx-bootmap
  (`5c1770dce`, new in upd12o) moved no FPU state.
- Every shipped Win32 DLL of the upd12o integration build, disassembled:
  only save/modify/restore `fldcw` pairs, `RtlCaptureContext`'s
  `fnsave/frstor`, the fiber switch (`kernel32`, 027F for new fibers),
  Mesa's `START_FAST_MATH` (mask 0x003f), Wine d3d `setup_fpu` (masks 0x3f),
  wineddraw `d3d_fpu_setup` (037F). Mesa's `_mesa_test_os_sse_exception_support`
  is linked but never called (`-UWIN32`). Wine msvcrt `_setfp` can load a
  zero control word through FLDENV when called with `cw == NULL` and a changed
  status (its `assert(cw)` is compiled out in our build), but in `msvcrt.dll`
  only `_clearfp` passes NULL and it clears every flag first, so that branch is
  unreachable there.
- `hl.exe`, `hw.dll`, `wa.exe`: no `_controlfp` call that unmasks; `wa.exe` has
  no `fldcw` at all; hw.dll's `Sys_PushFPCW_SetHigh` loads `fpu_full_cw` (0
  until `Sys_SetFPCW` runs in `Sys_Init`) but `Sys_FloatTime` restores the
  caller's word before returning and does no inexact operation before
  `Sys_Init`.

Not found by reading; two diagnostics added so the next trial dates it:

- `[win32] crash ... f=<FCW>:<FSW>:<MXCSR> u=<first_ms>:<FCW>:<MXCSR>`: the
  crashing context's control words and the first time the kernel saw an
  unmasked exception in that thread (`u=0:...` = never seen at a lazy save).
- `[win32] fpu-unmasked pid tid task first_ms fcw mxcsr`: once per Win32
  thread, through the per-second activity queue, from the first lazy FPU save
  (#NM switch, exception export, power save) that finds an unmasked x87 or
  SSE exception. Integer reads only in `fpu.c`.

Host proof (`kernel_core_test.c` `test_fpu_hlnew`): new Win32 threads get FCW
027F and MXCSR 1F80 from the lazy switch; the two trap sites' operations run
on the host CPU with those words and only set PE (FSW ES clear, no #XM); the
trial's word (PM clear) leaves #MF pending and is classified c000008f; the
note and the one-time record.

## 4. After the crash

Trial: the crash dialog opened at 389.6 s and was closed at 755.8 s; the
windows went with the process then, as on Windows 98 (the Resource Kit's
"This program has performed an illegal operation and will be shut down",
`wrkc17_17.htm`). Meanwhile the desktop pinged the held process and marked
both windows "Not responding" (392.5 s). The owner's screenshot `now-1035`
(taskbar: "Not responding" and the pending "Windows program error" task)
shows the unpainted 640x480 engine window and a full-width black band, the
dialog itself not visible. Windows has no "not responding" verdict for a program stopped by its
fault dialog ([IsHungAppWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-ishungappwindow):
a thread not processing messages for 5 s).

Change (`apps/desktop`): `desk_fault_held` (a crash dialog holding that pid)
removes the process from `desk_ping_tracked`; when that dialog opens, earlier
marks of the process are withdrawn (record `cause=crash-dialog`) and the whole
screen is damaged for a full composition. Host case 5b in
`hang_close_test.h`.

Launcher texts (`IDS_MAIN_*HELP`, `IDS_BTN_PREVIEWS`): these are the dialog
template's literal texts (hl.exe RT_DIALOG 144, Statics 1081-1087 and
1123-1126 beside each button, subclassed through MFC `DDX_Control` at
0x45d8e0). The launcher replaces them with `SetWindowText` (fx-hlrun); the
trial shows the string lookups succeeding (`resource module=2228224 type=6
name=#12/#13/#17/#25/#26 result=1`) only after the engine failure, none at
startup. The launcher's initial fill path was not identified in this lane
(remaining).
