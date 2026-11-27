# Bounded IMM startup support

Research checked on 2026-11-03. Scope: `docs/directives/fx-beta-imm.md`.

The period import census names five IMM calls. This checkout classifies
`ImmAssociateContext` as fatal, emits failure stubs for the others, and does
not qualify the measured Wine IMM32 candidate. Reused COMCTL32/RICHED20 also
import `ImmGetCompositionStringW`, `ImmSetCompositionFontW` and
`ImmSetCompositionWindow`.

Primary references:

- [Microsoft: ImmAssociateContext](https://learn.microsoft.com/en-us/windows/win32/api/imm/nf-imm-immassociatecontext):
  return the previous association; applications can save and restore it.
- [Microsoft: Input Context](https://learn.microsoft.com/en-us/windows/win32/intl/input-context):
  default context lifetime belongs to the thread.
- [Microsoft: ImmCreateContext](https://learn.microsoft.com/en-us/windows/win32/api/imm/nf-imm-immcreatecontext)
  and [ImmGetContext](https://learn.microsoft.com/en-us/windows/win32/api/imm/nf-imm-immgetcontext):
  creation and retrieval have distinct ownership; retrieval requires release.
- [Microsoft: ImmSetOpenStatus](https://learn.microsoft.com/en-us/windows/win32/api/imm/nf-imm-immsetopenstatus):
  failure is a BOOL result, never process termination.
- [Microsoft: ImmGetCompositionStringA](https://learn.microsoft.com/en-us/windows/win32/api/imm/nf-imm-immgetcompositionstringa):
  absent composition data has a negative result, not an empty success string.
- [Wine 10.0 IMM implementation](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/imm32/imm.c)
  (`ImmAssociateContext`, `ImmDestroyContext`, `ImmReleaseContext`,
  `ImmSetOpenStatus`) and the repository's pinned
  `tests/host/win32/wine_specs/dlls/imm32/imm32.spec`: use the published
  stdcall widths. Wine refuses destruction of the default or foreign-thread
  context; release is an unconditional successful no-op.

Implementation decision: author the bounded facade instead of qualifying Wine's
WIN32U-dependent candidate. Forward IMM32 exports to USER32, sharing its recursive
lock, window records and existing normal/forced thread and process cleanup.
No new loader-lock cleanup callback, kernel syscall or public SDK record is needed.

Contexts are opaque, monotonically allocated tokens in a bounded table, never
application pointers. A thread's default context is allocated lazily, starts
closed and survives destruction of an individual window. Null association is an
explicit per-window state; it must not lazily recreate the default. Application
contexts can be associated only with windows of their owning thread. Invalid,
stale and foreign-thread mutations fail without changing an association.

There is no installed IME: `ImmIsIME` and `ImmIsUIMessageA/W` return FALSE,
`ImmGetDefaultIMEWnd` returns NULL, closing an owned valid context succeeds, and opening
or configuring composition returns FALSE without W21 diagnostics. Composition
queries return `IMM_ERROR_NODATA` (-1) for a valid context and
`IMM_ERROR_GENERAL` (-2) for an invalid context, without writing the caller's
buffer. These results do not advertise a multilingual composition engine.

Validation must cover production USER32 lifetime and locking, PE32 import
forwarders and actual calls, and the runtime-selected `w32-user32` probe.
Runtime/hardware execution is reserved to the lead. Full multilingual composition
remains outside this directive.
