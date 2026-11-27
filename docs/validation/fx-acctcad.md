# fx-acctcad: secure-console entry and input readiness

## References and implementation decision

Primary sources checked on 2026-11-03:

- Microsoft, [Initializing Winlogon](https://learn.microsoft.com/en-us/windows/win32/secauthn/initializing-winlogon): SAS selects Winlogon's protected desktop before GINA is called.
- Microsoft, [WlxLoggedOnSAS](https://learn.microsoft.com/en-us/windows/win32/api/winwlx/nf-winwlx-wlxloggedonsas): the Winlogon desktop is current before the logged-on SAS handler runs; returning `WLX_SAS_ACTION_NONE` returns to the application desktop.
- Microsoft, [Desktops](https://learn.microsoft.com/en-us/windows/win32/winstation/desktops): only the active input desktop receives user input; XP/2000/Server 2003 use the Winlogon desktop for SAS.
- Microsoft, [SwitchDesktop](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-switchdesktop): switching makes a desktop visible and able to receive input.
- Microsoft, [System Error Codes (0–499)](https://learn.microsoft.com/en-us/windows/win32/debug/system-error-codes--0-499-): error 5 is Access Denied.

This is the NT/XP Winlogon desktop model requested by the directive, not a
claim about Windows 98 authentication or NTVDM. No memory limit changes.

The current kernel already conceals display/input before returning `-EBUSY`
from SECURE_ENTER while a present or neutral frame drains. LOGON currently
publishes SECURITY/LOCKED on that incomplete entry; LOGON_UI currently records
a view during composition, before the actual present. Its cached console can
therefore predate the restoration cookie. A Cancel with that console fails
the coordinator's correlation check and is not retried.

Decision: retain a physical attention request through a busy kernel fence,
complete it idempotently, and prevent session activation until completion.
Before PID 1 commits the input producer's queued physical request,
SECURE_ENTER and activation return busy rather than reusing an old cookie.
LOGON defers the target screen until SECURE_ENTER supplies its usable tuple.
LOGON_UI records readiness only after successful presentation and accepts
ordinary input only for that presented mode, console and view. Events consumed
before readiness are discarded; RESYNC/ATTENTION are always processed. This
keeps transition keystrokes out of the session and makes the existing view
record the observable point after which input is accepted. No harness timing
change is justified.

The desktop console notification watcher currently calls legacy service 2 on
every poll after failure. The kernel forbids that native route (including a
limited user's desktop); Access Denied must remain denied, without a retry
storm or an authorization relaxation. Cache that denial for the immutable
process credential lifetime and back off transient watcher failures.

## Failure reconstruction

The supplied beta-img16 `result.json` records the security view at t=245.110
and Esc at t=246.196. Serial line 2024 subsequently records that same menu
with `status=wait`. `ui.c:failed` maps EAGAIN/EBUSY to this class. Thus Esc
reached the trusted UI and its Cancel request was rejected; the evidence
does not support delivery to the session desktop or loss in the input queue.

The original `query` scheduled its next poll using the *previous* visibility:
the first transition from HIDDEN to SECURITY waited another 2000 ms instead
of 250 ms. With SECURE_ENTER initially busy, the first SECURITY state carried
the cached pre-entry console; the one-second settle was shorter than that
refresh interval. `security_target` rejected Cancel's stale console before
`menu_return` could refresh the restoration tuple. There was no queued Cancel.
This explains the trace including its wait status. The regression holds a
restore display lease busy across several queries, independently of load.
Polling now follows the returned visibility (250 ms for the visible UI).

`result=-16` is `-EBUSY`: the initial physical concealment owes a neutral
frame and/or an admitted present is still draining. It is not evidence that
the logical SECURE_LEAVE itself yielded: activation commits without yielding,
while the desktop's subsequent restoration present can still be in flight.

The copied serial contains 1,974 exact pid-13 service-2 denial records
(`rg -c '^\[win32\] service pid=13 action=connect service=2 error=5' serial.log`).
The caller is `desktop.c`'s poll-set construction, via
`desk_w32_console_fd` in `win32_native.c`. Every failed enrollment used to
repeat on the next poll. This adds syscall, logging and scheduling work and
can widen the race window; neither this trace nor the host regression
quantifies its causal timing contribution. The failure does not require it.

## Transition-class audit

| Transition | Readiness and input rule |
| --- | --- |
| Physical SAS during restore/present or a fence | Retain the request through EBUSY, finish without another UI relay, prevent activation until completion; no stale deferred retry after Cancel. |
| Lock from desktop/security menu | Keep the requested screen pending until a cookie exists. While entry is pending, UI_STATE exposes console 0 and requests fail busy. |
| Password-protected saver / Stand by / firmware resume | Same entry and deferred LOCKED screen; authentication is never lowered by SAS. Resume requests the protected owner's authentication before waiting, and retains the blank owner's return continuation even if the fence exceeds the firmware association window. |
| Saver unlock / Cancel / Task Manager | SECURE_LEAVE activates before HIDDEN is published. The existing input domain switch flushes trusted keys and inserts session RESYNC. SAS arriving during the restoration present uses the retained path above. |
| LOGON_UI restart or service restart | Kernel concealment and authentication raising remain in force; fresh UI needs a successful present of its current mode/console before accepting ordinary input. |
| Logoff / change account | Session teardown remains ENDING until collection; Welcome then requires successful trusted presentation. There is one active interactive session; no separate fast Switch User command exists in the current LOGON protocol. Changing account follows logoff and Welcome. |
| Security shutdown/logoff confirmation | A changed modal view cannot accept keys until that view has been presented. Returning from a confirmation likewise requires presentation of the menu. Power requests retain desktop query/veto and collection ordering. |
| Boot/Welcome/enrollment | No usable console (console 0), failed present or invalid state means no ordinary input and no ready record. Existing portrait and frame contents are preserved. |

RESYNC and ATTENTION always bypass the ordinary-input readiness check.
Ordinary events consumed before the current mode/console/view is presented
are discarded, rather than replayed into a password field or another desktop.
Domain changes still flush the old domain's queued events in `i8042.c`.
Successful presentation emits the existing `[logon-ui] view ...` format;
composition alone emits nothing. The acceptance harness is unchanged.

## Review follow-up: consuming protected resume association

Rechecked Microsoft's linked Winlogon/SAS and desktop documentation on
2026-11-04. A logged-on, unlocked session handles a new SAS independently;
the documents above support the existing desktop and readiness ordering.
They do not specify CiukiOS's two-second firmware association window, which
is an internal mechanism for matching a firmware event to its gate.

The review found that a protected SECURE_RESUME already returns
`authentication_required=1`, bypassing the branches that consumed
`resume_until`. Prompt unlock followed by another SAS could therefore reuse
the completed resume and lock again. Decision: consume the association when
SECURE_ENTER successfully supplies a protected RESUME tuple, at the shared
`console_enter` completion point. Busy/error returns retain it; successful
completion covers watch, UI attention relay and deferred retries. The kernel's
authentication requirement and the blank owner's continuation are preserved.

The account-controls regression keeps the existing long-fence coverage and
adds prompt and briefly deferred protected resumes: unlock, then physical SAS
before two seconds elapse must show SECURITY with ATTENTION and no
authentication requirement. See `build/codex/fx-acctcad2-report.md` for this
follow-up's exact verification results.

## Original implementation verification status

See `build/codex/fx-acctcad-report.md` for exact commands and final results.
Sanitizer leak detection must remain enabled; a sandbox LeakSanitizer
inspection failure is not a passing sanitizer run.

Final focused logon (20 tests), secure gate (3), account controls (7) and
Control Panel completion (2) runs reach their functional PASS markers, but
their ASan executables fail at LeakSanitizer shutdown because thread
inspection is unavailable in the sandbox. No leak-detection override was
used. The broad security discovery ran 137 tests before the focused test
corrections; it is not green. The kernel script stops at its early COM test
for the same environment reason. The two existing UBSan-only desktop console
tests pass, including denial/backoff/recovery. Actual target SDK syntax checks
pass for the changed LOGON sources and native desktop transport, and all 21
LOGON_UI frame goldens match. Lead review and unrestricted sanitizer reruns
remain necessary before integration; no QEMU, image build or hardware run was
performed here.

## Correction after beta-img17 acceptance (lead, 2026-11-04)

The denial latch assumed that Access Denied on the legacy service connect is
final for the process. It is not: `registry_desktop()` admits the session
desktop only once it holds the display-owner grant, so the first connect of
a normal session can be denied and later ones allowed. On beta-img17
(`93a3ec4d`) the latch disabled every later `desk_w32_exchange`, the power
sequence could not list Win32 programs (`power list unavailable error=5`) and
`acc-safe-restart-shutdown` and `acc-installshield5` timed out at their power
steps; both passed on beta-img16. The latch is removed: the console watcher
backs off denied connects like any failure (1 s doubling to 30 s), the power
sequence's broker calls always connect, and the denial is logged once.
`tests/host/desktop/test_win32_console.py` covers backoff and recovery.
