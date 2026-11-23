# fx-cxfpu: caller FPU contexts and crash-held backlog detection

## Research and decision

The directive's three review findings supersede the caller-context conclusions
in [fx-hlnew round 2](fx-hlnew.md#round-2-lead-decisions-2026-11-23-1220).

- [Wine 10.0, NtSetContextThread, lines 910–928](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/unix/signal_i386.c#L910-L928)
  selects ExtendedRegisters first and FloatSave only in its else branch.
  CiukiOS follows that precedence. FLOAT-only conversion continues to preserve
  the live MXCSR and XMM registers. Its [getter, lines 993–1039](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/unix/signal_i386.c#L993-L1039)
  derives FloatSave from the authoritative extended state on FXSR. CiukiOS
  does the same, for FLOAT-only and combined GET requests after SET.
- [Microsoft SetThreadContext](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-setthreadcontext)
  selects portions through ContextFlags and permits the OS to correct fields
  it owns. CiukiOS accepts a selected image even when its input FCW is zero;
  reserved-bit normalization produces 0040 without changing exception masks.
  A zero input FCW is diagnostic information, not proof that the caller left
  the image unfilled. Logs say `zero_fcw=... applied=caller-state`.
- [ReactOS KeContextToTrapFrame, exp.c, lines 403–490](https://github.com/reactos/reactos/blob/master/ntoskrnl/ke/i386/exp.c#L403-L490)
  handles extended and legacy floating-point portions in separate if blocks,
  giving FloatSave precedence. That implementation differs from Wine 10.0;
  it is not evidence for the precedence chosen here.
- [Intel SDM volume 1, section 8.1.5 and figure 8-6](https://software.intel.com/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-1-manual.pdf)
  describes the control word, reserved fields and exception masks. Hardware
  normalization of reserved bit 6 does not define a caller-context sentinel.
  The existing zero-area defence remains confined to kernel-owned lazy save
  images in `core/fpu.c`; caller contexts are sanitized before import.
- [Microsoft IsHungAppWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-ishungappwindow)
  describes a message-processing timeout. The directive explicitly exempts a
  process stopped by its crash dialog. CiukiOS applies that exemption to
  PING tracking, backlog deadlines and backlog verdict generation, including
  every window sharing a transport. The queue remains available for delivery;
  ordinary backlog detection resumes when the dialog closes.

## Host verification

The production context harness contains separate regressions for conflicting
images and zero-FCW payloads. They fail on the original implementation.
The existing crash-dialog test now fills a v3 transmit ring, blocks all sends
and advances twelve seconds. It checks every window of the held process,
an unrelated process, and backlog detection after the dialog closes.
The kernel suite also retains its zeroed kernel-save-area repair coverage.

Exact commands, outcomes and integration limitations are recorded in
`build/codex/cxfpu-report.md`. These are host results; guest and hardware
validation belong to the lead.
