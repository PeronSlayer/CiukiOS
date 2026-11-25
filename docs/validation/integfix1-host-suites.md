# Integration host-suite repairs

The fx-integfix1 directive names no external specification. The relevant
primary sources checked before implementation are:

- [Clang `noinline`](https://clang.llvm.org/docs/AttributeReference.html#noinline)
  and [attribute diagnostics](https://clang.llvm.org/docs/DiagnosticsReference.html#wignored-attributes):
  keep the production attribute and include its declaration before defining a
  host replacement. Commit `2f64b46e93264bffaa65ba79a4f8e7db9e540829`
  added it for the hung-task caller record; removing it would change that
  evidence. Only the two failing fixtures need their include order corrected.
- [Khronos WGL_EXT_swap_control revision 1.5](https://registry.khronos.org/OpenGL/extensions/EXT/WGL_EXT_swap_control.txt):
  swap intervals describe frame periods and belong to the drawable. A host
  timing hook must advance the clock used by production pacing, rather than
  merely satisfy the linker.
- [Microsoft Sleep](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-sleep):
  the production Win32 pause suspends a thread for the requested interval.
  `sdk/win32/opengl32/census.c` already adapts that pause and clock to the host
  hooks. Preserve this production path and make the existing deterministic
  clock implementation available to every GL fixture family.

Repository comparison and decisions:

- `9319aad1d` (fx-cxwglswap) made `hardware.c` call
  `gl_test_clock_pause`. Its real definition and `gl_test_now_ms` were inside
  the Savage-only part of `quake3.c`; `ea71bf23e` added a no-op for some other
  families, still excluding Rage128 and i810. Move the existing real clock
  implementation outside both family conditionals and remove the no-op.
- `42859c8a1` (fx-testerlogs) inserted diagnostic setup between the driver
  activation record and its splash phase. Per [the splash contract](../boot.md),
  report the driver phase immediately after its record, then perform
  diagnostic setup with its own existing `[bootlog]` record. Keep the phase
  weights and the test's 400-character bound.
- `[vmwaresvga]` is a device record, like the other display-driver records.
  Class it as `REC_SYSTEM | REC_DEVICE` in the scrubber's single component
  table. The existing source census checks literal tags, numbered tags and
  kernel task names across the kernel, apps and SDK; retain that full check.
  Update the display-name test's exact-line exemption for this declarative
  table entry, keeping the generic display-policy checks intact.

Verification commands and sandbox limitations are recorded in
`build/codex/integfix1-report.md` in the implementation worktree. No hardware,
QEMU, full-image or LeakSanitizer qualification follows from these host checks.
