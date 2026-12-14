# fx-integ13v host integration repairs

Baseline: `949537be1` (upd13t). Integrated input: `41e428921` (upd13u).
Full command results and baseline comparisons are in the implementer's local
`build/codex/integ13v-report.md`.

## Sources and decisions

The directive names no external specifications. The primary
[Python unittest documentation](https://docs.python.org/3/library/unittest.html#command-line-interface)
defines the method selectors used to bound the long desktop runs.
[Microsoft's ChangeDisplaySettings documentation](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa)
describes returning from a temporary graphics mode to the default mode. The
HiQV test exercises that return through the production presenter and fbdev;
it must supply coherent framebuffer ownership metadata throughout teardown.

### Generated API reference

`gen_api_reference.py --check` passes on the baseline and fails on the integrated
input. Regenerate `docs/developer-api.md` from the merged headers: the display
black/grace constants, replacement-lease validation and mode-programming return
count are already implemented public declarations. No API changes are needed.

### HiQV presenter fixture

`PresenterTests.test_hiqv_firmware_primary` passes on the baseline. On the
integrated input it aborts in the host registry's overlap assertion during
return from the temporary mode. The fixture changes the common framebuffer's
visible geometry from 640x480 to the independent HiQV model's 64x48 geometry.
It also reduces `device.size` to 144*48 without resizing the resource claim.
The merged pre-set clear correctly acquires any extension beyond `device.size`;
that fabricated small extent makes the extension overlap the still-owned claim.

Keep the original leased MMIO extent when cropping the visible test geometry.
The extent is backing capacity, not the visible frame's byte count. Preserve the
real adapter's CREATE/FILL/SHOW, pixel verification and production revoke; do
not weaken the overlap assertion or change the display implementation.

## Sandbox-only verification adaptation

The initial accessory module run and the identical run on `949537be1` both
execute 24 tests and report the same 20 failures and one skip. Each failing
method reports LeakSanitizer's ptrace fatal error, after the native program's
behavior checks; the Python frame-pin checks are not reached in those cases.
The shared fixture explicitly overrides its child environment to enable leaks.

The user's final sandbox amendment explicitly requests `ASAN_OPTIONS=detect_leaks=0`.
The ignored local sweep launcher applies that setting to explicit Python child
environments as well, retaining all other sanitizer options. Repository test
policies remain unchanged. A child-environment check confirms that halt-on-error
and allocation options survive. These adapted runs provide ASan/UBSan evidence
only; the lead must rerun the original commands without the local launcher or
sanitizer/skip overrides outside the sandbox for leak and i386 qualification.
[Python's subprocess documentation](https://docs.python.org/3/library/subprocess.html#subprocess.Popen)
explains the explicit child-environment behavior;
[LLVM's AddressSanitizer documentation](https://clang.llvm.org/docs/AddressSanitizer.html)
describes its additional leak checks. Exact commands and results remain in the
local report.

## Historical animation controls and caption guard

The full `test_animhw2` run has two errors on the integrated input; the baseline
has only `test_frozen_parent_comparison`, whose copied fixture already refers
to the frozen parent's absent `drain` and `stale_boxes` members. Record that
pre-existing failure without changing the historical production tree.

The new completion-control error is different: fx-uiperf's fixture updates
refer directly to `playback_staged`, which the frozen parent never had.
[Git archive](https://git-scm.com/docs/git-archive) exports the selected tree,
so the control must accommodate its original declarations. Select the old
`preparing` state for parent builds, retaining the current staging assertions
for current builds. Guard the analogous new producer-staging read in the
animation model as well. The historical control must still execute and fail
its original frame-budget assertion; compilation failure is not control evidence.

`AreaShellGuards.test_shell_dialogs_close_only` passes on the baseline and fails
on the integrated input because it searches for an unconditional Minimize bit.
The merged Win32 caption fix intentionally gates Minimize/Maximize separately;
[Microsoft's window-style definitions](https://learn.microsoft.com/en-us/windows/win32/winmsg/window-styles)
assign these buttons to `WS_MINIMIZEBOX` and `WS_MAXIMIZEBOX`. Keep the dialog
close-only branch guard, and check the new conditional button selection rather
than the obsolete unconditional source spelling. Existing shell frame pins
remain unchanged and must pass.

The appearance i686 glyph audit initially fails on both source states solely
because this worktree has no installed SDK headers. Use the existing read-only
installed SDK through `CIUKI_SDK` (the exact local path is in the report);
no SDK or image build is required.

## Graphics-audit animation accounting

The complete `test_deskurgent` module fails on both source states. Its volume
notification frames pass unchanged. Both audit tables have the same four stale
rows: caption menu, outline drag, picture-updating drag and resize edge.
The integrated table additionally changes `window_open_close_animation`.

The existing [fx-uiperf D1 decision](fx-uiperf.md#d1-the-motion-starts-at-the-click-the-scene-is-staged-during-playback)
starts CPU playback at the click and stages the scene during playback. The
[primary AnimateWindow reference](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-animatewindow)
describes playback duration and WM_PRINT handling; it does not specify these
CiukiOS counter totals. Those totals come from the deterministic host fixture.
Its animation row samples exactly sixteen service turns, with settlement
excluded, so the changed distribution of staging and playback changes the
sampled copies, frames, damage and presents. This is not a total-playback cost
comparison. The standalone current animation and completion tests already pass.

Update only that row to the integrated deterministic result, and explain the
fixed sampling interval in the fixture. Preserve all full/partial/outside-pixel
assertions and all four baseline-only pin discrepancies. Save both complete
counter tables and their comparison in the local report evidence.

## File-keyboard optical gate

`test_files_keys` passes on `949537be1` and fails on the integrated input at
`gate_wait_reached`: the worker has completed `SCAN_TREE` (kind 3), and its
result is waiting for the UI thread. Fx-uiperf deliberately publishes local
rows before tree/Favorites/Undo work. `files_apply` now submits that tree pass
and, after applying its completion, starts the deferred drive-details scan.
The fixture stopped dispatching completions as soon as `app.listed` became
true, then waited for optical discovery that could not yet be submitted.

[Microsoft's message-loop documentation](https://learn.microsoft.com/en-us/windows/win32/winmsg/using-messages-and-message-queues)
requires a window-owning thread to retrieve and dispatch its messages. This
supports keeping the fixture's event loop active; it does not prescribe the
CiukiOS worker ordering. That ordering is the existing fx-uiperf decision in
`fx-uiperf.md`, implemented at `apps/files/app.c:5397`.

After checking that local rows are already published, continue dispatching
bounded real UI ticks until the optical worker reaches its closed gate.
Read the gate flag under its existing mutex. Keep all blocked-optical,
resident-counter reuse, keyboard-input and completion assertions, and leave
production scheduling unchanged. Other gate waits deliberately hold list
requests and retain their original semantics.

## Installed SDK linker scratch

Both `test_fx_bc_w32b` runs pass four methods, including fifteen i686 native
compilation units, and fail only the printer-link method. The unchanged
installed `ciuki-cc` driver always creates linker intermediates under its own
`work/temp`, which is outside the writable sandbox. Its environment has no
temporary-directory override.

Use a local byte-identical driver copy with links to the existing read-only
sysroot, manifest, licenses and inspection tests, plus a writable local
`work/temp`. Both checkout SDK links select that same local directory; no
installed files, compiler flags, source or public headers change. The focused
i686 printer link then passes, without a rebuild or native i386 execution.
Exact commands and driver hash are in the local report.

## Authored WinHelp PE host lock seam

`test_help_formats` passes on the baseline (with its i386 execution subcase
skipped by sandbox SIGSYS), but the merged helper fails to link the new
SafeDisc round 7 inline USER lock state. `help_pe_bridge.c` already supplies
stand-in `u32_lock`/`u32_unlock` functions; it supplies no Windows TEB. The
existing `W32_HOST_MODEL` conditional in `user32/internal.h` is expressly for
such stand-ins. A plain compiler define would also erase `W32API`'s stdcall in
`w32/base.h`, breaking the real PE32 import boundary.

[Microsoft WinHelpA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-winhelpa)
defines HELP_CONTEXT's topic identifier. The [primary stdcall specification](https://learn.microsoft.com/en-us/cpp/cpp/stdcall?view=msvc-170)
assigns argument-stack cleanup to the callee. Preserve that boundary: the
fixture's forced host prelude includes `w32/base.h` before defining the host
model, and statically checks that `W32API` still has stdcall function type.
Only C translation units receive the prelude; startup assembly is unchanged.
The real production help implementation, parser, PE import and encoded topic
assertions remain. Explicit i386/H1 skip flags defer execution after compile
and link, instead of attempting the known forbidden syscall path. The lead
must rerun the same module without those flags outside the sandbox.

## Additional i386 compiler prerequisite

The complete Audio and Codecs modules run on both source states. Audio passes
eight of ten methods; Codecs passes forty of forty-two. Their remaining two
methods each fail while the shared built-in store prepares its mandatory
Win16 witness: Open Watcom's Linux i386 `wcl` is rejected with SIGSYS, before
the consuming test can complete. The same method names and compiler failure
appear on the baseline. This is separate from ASan/UBSan and supplies no
compiler or H1 runtime evidence.

Defer later entry points that require that proven unavailable builder,
directly or through their own class helpers, retaining their native sibling
selectors. The Windows export-table
suite's existing `CIUKIOS_W32_STORE` option can instead inspect the real DLLs
already compiled from each source state before the unrelated Win16 fixture
step failed. Use a relative path so baseline comparisons select the baseline's
own compiled DLLs. No compiler function is replaced and no binary is
substituted. These artifact checks qualify only this source state; the lead
reruns the default suite with a fresh store outside the sandbox. The local
report lists every deferred selector and exact rerun command.

## Wine 9 provider prerequisites

All eight original provider methods fail on both source states solely because
the prepared Wine 9 source tree is absent. The existing pinned archive is
available. `wine9_d3d.prepare()` verifies its archive and vendored-file hashes
and applies the platform patch with zero fuzz. Source-only preparation enables
the two static checks; six native cases additionally need generated IDL
headers such as `objidlbase.h`.

The existing `wine9_d3d.build(prepared=True)` graphics-library recipe generates
those headers and builds its DLL candidates; it never builds an OS image.
Preparation passes in 1.52 seconds, the dependency recipe in 38.06 seconds.
The complete original eight-case provider module then passes in 511.57 seconds,
including public-state, resource and presentation models under its original
sanitizer variants. These are native Wine/COM host models; they do not execute
PE32 or qualify its calling convention. No source or SDK header changes are
needed, and no record file is regenerated.

## GL compositor teardown after handover grace

The GL compositor completion fixture assumes that a successful lease-release
request synchronously clears `v3_lease_state`. The merged modeseam policy
instead keeps a released primary fenced and black until its existing
`v3_mode_hold_until` deadline. `desk_v3_present_update` expires that deadline
through the real revoke path. Other updated V3 fixtures already advance their
fake clock and service that deadline before checking the restored desktop.

[ChangeDisplaySettingsEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsexa)
defines the NULL-settings default-mode restore;
[RestoreDisplayMode](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-restoredisplaymode)
restores the pre-change primary mode. Neither specifies a handover timer.
The 1,500 ms interval is the existing CiukiOS scheduling decision recorded in
[fx-modeseam](fx-modeseam.md), not a Windows timing requirement.

Keep the GL test's release-success assertion, assert the held/released state,
advance to the existing deadline and invoke the production expiry service.
Then retain the original revoked-state and subsequent completion/visibility
assertions. This updates fixture teardown timing without changing lease
policy; the directive's separately excluded second-holder request test stays
with modeseam round 2. Baseline comparison and focused results are recorded in
the local report.

## GL lifecycle attribution and saturated frame sink

The GL performance fixture saturates its diagnostic sink before the first
SwapBuffers. Modeseam intentionally adds one `[wgl] display-call` attribution
record on first lease acquisition (and separate release/replacement records).
It leaves optional `GL_FRAME` census records gated by `c->census`. The original
fixture therefore rejects the required lifecycle record before it reaches its
steady-state frame/path-change checks.

[Microsoft SwapBuffers](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-swapbuffers)
defines successful front/back presentation, not a logging policy. The sparse
API attribution requirement and opt-in per-frame census are existing CiukiOS
policies, visible in the modeseam record and production `present.c`.

Count lifecycle attribution separately in the fixture. Perform one successful
initial acquisition with the sink available and require exactly one lifecycle
record and no frame-census records. Keep that acquisition inside the original
two-second timing budget. Then saturate the sink for all original sixty-four
swaps with rapidly changing row padding: the existing unconditional callback
assertion still rejects every diagnostic there. Require unchanged lifecycle
and frame counters after the loop. Allocation, pixel conversion, failures,
paused-source ownership and opt-in/throttled census checks remain intact.
No production logging or presentation policy changes are needed.

## Minimal IMM PE adapter lock seam

`test_imm` passes on the baseline and fails on the integrated input only while
linking its minimal PE USER adapter: production `imm.c` now references the
SafeDisc inline lock globals, but `adapter.c` deliberately supplies its own
counted stand-in lock functions. Its native sanitizer context tests pass.

Use the existing host-lock conditional for that small adapter, with the same
ABI-preserving order as the WinHelp fixture: include the real `w32/base.h`
before defining `W32_HOST_MODEL`, and statically require stdcall function type.
[Microsoft's stdcall specification](https://learn.microsoft.com/en-us/cpp/cpp/stdcall?view=msvc-170)
defines the callee's stack cleanup. The prelude applies only to the three
minimal adapter objects. The full production USER32 build, every forwarder
and decorated-export argument-width assertion, and the real PE client remain
unchanged. Explicit sandbox flags defer i386 execution after those compile,
link and census checks; the original outside-sandbox execution path remains.
