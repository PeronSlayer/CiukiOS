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

## Round 2 (lead decisions 2026-11-23 12:20)

The caller-context zero-FCW filtering and FloatSave precedence below are
superseded by [fx-cxfpu](fx-cxfpu.md). The kernel-owned lazy save-area
invariant and FLOAT-only preservation of MXCSR/XMM remain applicable.

D1 and D3 accepted, D2 kept (the desktop grants a mode to the focused
application only; Windows 98 changes it for any caller of
ChangeDisplaySettings, recorded as a known difference).

### 1. Who can give a Win32 thread a control word with PM clear

**Root cause (kernel, found in this round).** Every NtContinue of a
FLOAT-only CONTEXT loaded an all-zero FPU state on processors with FXSR
(the T23's Pentium III, QEMU):

1. Our `RtlCaptureContext` (ntdll `context.S`, since f5-05 `3ca561231`)
   names CONTROL|INTEGER|SEGMENTS|FLOATING_POINT (0x1000f) and fills
   FloatSave with FNSAVE. `RtlUnwind` and `RtlRaiseException` continue with
   it. Every SEH unwind does: C++ throw/catch, `__try`/`__except`,
   `_global_unwind2`, Wine `__TRY`, MSVC `longjmp` across frames.
2. `w32_context_merge` dropped the thread's FXSAVE image for a CONTEXT
   without CONTEXT_EXTENDED_REGISTERS (w32crash `c63a18e4b`; before it,
   `w32_context_validate` passed the user CONTEXT through as is).
   `w32_context_sanitize` then zeroed the 512 extended bytes.
3. `fpu_w32_import` chose the image with `c->flags & W32_CONTEXT_EXTENDED`
   (f5-03 `9e9628984`). That constant is 0x10020, and its CONTEXT_i386 bit
   (0x10000) is in every valid CONTEXT, so the test was always true. The
   thread got the zeroed extended image: FCW 0000 (every x87 exception
   unmasked, 24-bit precision), MXCSR 0 (every SSE exception unmasked).

`SetThreadContext` with FLOAT-only flags stored the same zeroed image,
loaded when the suspended thread resumed (`w32_user_return`). The next
inexact operation of that thread raises #MF, named
STATUS_FLOAT_INEXACT_RESULT. This matches both trial records:

- hl.exe: the engine's failed start unwinds back into the launcher, whose
  timer code then runs `fmuls 0.001`.
- Worms: an unwind inside the DirectDraw/wined3d setup on its main thread,
  then Mesa's `fld1; fdivp`. Three GL contexts were created without a trap
  before it, the fourth trapped.

The defect existed since 2026-10-15. Before w32crash, an unwind whose
stale Dr0-Dr7 bytes were non-zero killed the thread with c000000d instead.
Since w32crash (in upd12n `dc66d4e46`) every unwind survives, and every
unwind unmasks. Round 1's diagnostics could not see it: the zero state is
imported, not saved. The trial logs show no FP-exception crash before
upd12o. Its new paths (HL's New Game failure, Worms through wined3d) are
the first recorded inexact operations after an unwind.

Fix: `fpu_w32_import` tests the 0x20 bit itself. The merge keeps the
thread's FXSAVE image and converts FloatSave into it, as Windows does (see
below), so a FLOAT-only continue keeps the program's control word, MXCSR
and XMM registers. Host proof (`test_fpu_hlnew_round2`): a thread on 027F
with MXCSR 9F80 continues an `RtlUnwind`-style CONTEXT (0x1000f, FloatSave
027F, extended bytes zero) through `w32_continue`. It resumes on 027F/9F80
and an inexact operation does not trap. `fpu_w32_import` alone, with a
FLOAT-only CONTEXT beside zeroed extended bytes, loads FloatSave. Negative
controls are in the report.

The rest of this section is the class search the lead asked for. It also
yields the defences below.

Static search, whole class, on the shipped upd12o binaries (kernel
`VMM.ELF` sha256 `775542d4...`, the integration build's `build/apps/win32`
and Wine upper `pe`/`providers` sets, 354 PE files) and on the game
binaries read in place:

- Kernel FPU use: the only x87/SSE/MMX instructions in `VMM.ELF` are in
  `fpu.asm` (`fpu_fxsave`, `fpu_fxrstor`, `fpu_fnsave`, `fpu_frstor`,
  `fpu_reset_state`) and one `fnclex` in `trap_dispatch` for native tasks
  killed by #MF. No Mesa, DRM verifier or render3d code is compiled with
  x87/SSE (`-mno-80387 -mno-sse -mno-mmx`, checked by `build_kernel.py`
  `FPU_ALLOWED`). Every CR0 write outside `fpu.c` (`mtrr.c` `program_wc`,
  `arch/sleep.c`, `wake_entry.asm`) runs with IF clear and writes back the
  CR0 it read, so CR0.TS is never lost; the scheduler has one switch path
  (`schedule` -> `fpu_task_switch` -> `switch_context`). The lazy owner is
  released before every reap (`proc_thread_discard`, `proc_thread_collect`,
  `task_exit`/`task_kill` for kernel tasks).
- CONTEXT restore paths: APC return, the suspend round trip (`apc.c`) and
  exception delivery (`w32_deliver`, `fpu_signal_reset` to the Windows
  initial image) restore contexts the kernel filled itself (export). The
  program's CONTEXT reaches NtContinue (`w32_continue`), NtRaiseException
  (`w32_raise`) and SetThreadContext (`w32_context_call`); these took the
  FPU parts its flags name without checking that they were filled.
  `w32_context_sanitize` turned a control word 0 into 0040: every x87
  exception unmasked. A CONTEXT with `CONTEXT_EXTENDED_REGISTERS` over an
  unfilled `ExtendedRegisters` also loaded MXCSR 0.
- User mode: in the 354 shipped PE files the only control-word loads from
  non-stack memory are ntdll's `RtlCaptureContext` (`fnsave`/`frstor` of
  the caller's own CONTEXT), kernel32's fiber switch (027F for new fibers)
  and Mesa's `START_FAST_MATH` mask in opengl32.dll (`0x715a1d4c`, value
  003F: all masked). The only environment load in a Wine DLL is msvcrt's
  `_setfp` FLDENV (0x7491927a), reached only with a control-word pointer:
  its three NULL control-word callers (0x74918f47 `_statusfp2`, 0x74919565
  `_statusfp`, 0x749195bc `_clearfp`) cannot change the status word with
  bits left set. No shipped module imports `NtContinue`, `RtlRestoreContext`,
  `SetThreadContext` or Wine syscall/unix-call thunks (our ntdll has no
  `__wine_syscall_dispatcher`). Wine 10.0 msvcrt `longjmp` and
  `__wine_longjmp` restore integer registers only; crtdll has no setjmp.
- Games: hw.dll's Quake-style `Sys_PushFPCW_SetHigh`/`Sys_PopFPCW`
  (0x10095e06/0x10095e13, globals 0x100d77bc/0x100d77c8) are called only by
  `Sys_FloatTime` (0x10054140), which pops on its single exit path; the
  other hw.dll, hl.exe and WON DLL sites are MSVC CRT save/restore pairs.
  wa.exe calls `_controlfp(_PC_53, _MCW_PC)` only (0x504700). Worms' own
  MSVCRT.DLL is not loaded: Wine's msvcrt is a staged builtin
  (`scripts/win32/upper_dlls.py` `msvcrt_policy`) and protected builtins
  keep their precedence over the application folder (`sdk/win32/ldr/loader.c`,
  Win9x search order note). LeadTools hits are jump tables misread as code.

No program-level unmasker was found in the binaries. Besides the root
cause above, two more kernel paths reproduce exactly the trial's state.
Host tests (`kernel_core_test.c` `test_fpu_hlnew_round2`) prove both:

1. A CONTEXT whose flags name the FPU over memory nobody filled, reaching
   NtContinue/NtRaiseException/SetThreadContext: control word 0 became 0040
   (PM clear) and `ExtendedRegisters` gave MXCSR 0 as well.
2. A lazy save area that is zero when its thread runs again, for example an
   allocation overwritten after the save (fx-bootmap moved 1.7 MB of driver
   state into heap allocations on 2026-11-22). FXRSTOR then loads FCW 0
   and MXCSR 0.

Negative controls: with the new checks disabled, the same test fails at
the CONTEXT case (the unfilled FloatSave is taken) and at the restore case
(hardware FCW 0).

Fix (Windows semantics: threads run masked unless the program unmasks):

- `context.c` `w32_context_merge`: an FPU part whose control word is 0 is
  not taken. FNSTCW/FNSAVE/FXSAVE store bit 6 of the control word as 1
  (Intel SDM Vol. 1 8.1.5, reserved; initial word 037F; measured on the
  host CPU, an AMD Ryzen 7 7800X3D: after `fldcw 0000` both FNSTCW and
  FXSAVE give 0040, and the host test checks it), so 0 is memory no save
  filled. The thread keeps its own state. The result names the part;
  `w32_fpu_context_note` writes `[win32] fpu-context pid= tid=
  op=continue|raise|set-context unfilled=float|extended|float+extended
  eip= kept=thread-state`, once per thread and operation.
- Windows order for a filled CONTEXT (ReactOS `ntoskrnl/ke/i386/context.c`
  `KeContextToKframes`): `ExtendedRegisters` first, then `FloatSave`
  converted into the FXSAVE area's x87 part (`w32_float_to_extended`:
  abridged tag word, FOP from `ErrorSelector`'s high word, registers in
  logical order). MXCSR and XMM are untouched. Before, the extended image
  won over a handler's `FloatSave` change (an FP-fault handler masking the
  control word before `EXCEPTION_CONTINUE_EXECUTION` resumed unmasked and
  faulted again). A FLOAT-only CONTEXT (`RtlUnwind`, `RtlRaiseException`,
  flags 0x1000f) also rebuilt MXCSR (1F80) and zeroed XMM.
- `fpu.c` `repair_area`, at the lazy restore (#NM) and at export: an area
  with control word 0 gets the task's initial word (Win32 027F or the
  process's fpu-cw shim, native 037F). Its MXCSR becomes 1F80 when it is 0
  or holds bits the processor refuses (FXRSTOR would #GP in the kernel). An
  FNSAVE image gets an empty tag word. The first repair, its site and a
  count go to `w32_activity`: `[win32] fpu-repair pid= tid= task= first_ms=
  site=restore|export fcw=unfilled|kept mxcsr= count=`. A filled area
  is never changed: a program's own unmasked word stays (test: 0060).
- `diagnostics.c`: the kernel refuses an `fpu-cw` shim value without bit 6,
  as ntdll's parser already did. A direct compat call could otherwise give
  new threads control word 0. With the import fix the shim's word also
  reaches the configuring thread at once. Its FLOAT-only import used to
  load the unchanged extended image, so only later threads got the word
  (host test in `test_exe_cache`).

With the root cause fixed, the next trial should show no c000008f after
unwinds. An `fpu-context` or `fpu-repair` record names any of the other
two paths. A trap with neither record is a user-mode load the search did
not see; the round-1 `f=`/`u=` crash fields and the `fpu-unmasked` record
date it.

### 2. The launcher's IDS_* texts

Not a resource failure. hl.exe's menu routine at 0x45f620 runs when the
main menu is shown after the intro movies; the trial log shows it at
361.5-362.4 s. It shows the ten menu buttons (the ten `event=show` records)
and gives every button its caption (string IDs 0x100-0x108 and 0x18f,
`SetWindowTextA`). Every help static (IDs 0xbc-0xc6 and 0x190) gets its
text through 0x432d50: `SetWindowTextA(h, "")`, the string kept in the
object, `InvalidateRect`, `UpdateWindow`. The class paints it itself
(0x432a00-0x432d50: `GetWindowRect`, `GetParent`, `CreateCompatibleBitmap`,
`FillRect`, `DrawTextExA`, `BitBlt`, `ValidateRect`) in grey 7F7F7F with
an 11-pixel font. The string blocks 17, 12, 13, 25 and 26 that these IDs
need are exactly the lookups logged then, all `result=1`, each beside the
WM_DRAWITEM of the button being captioned. `0x412290` returns an empty
string without loading only while the global 0x4bcc78 is set.

The `IDS_MAIN_*HELP` and `IDS_BTN_PREVIEWS` strings in the log are the
dialog template's literal texts, recorded at CreateWindow/ShowWindow time
before the routine replaces them. The owner's upd12h screenshot of the
same launcher (`legacy/local/physical/upd12h/hlmenu.png`, Video panel)
shows the help texts painted in grey and localised. No code change.

### Records to read on the T23 (round 2)

`grep -E "fpu-context|fpu-repair|fpu-unmasked|crash pid|registry-once|cds-|phase=lease|wgl phase"`
