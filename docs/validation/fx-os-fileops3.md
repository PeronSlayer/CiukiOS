# Recycle Bin owner-death recovery

Recorded: 2026-11-04T04:55:36+01:00 (after running `date -Is`).

The follow-up to `fx-os-fileops2` replaces permanently blocked abandoned
`INFO2.lck` files with the lead's desktop Undo ownership rule. Both native Files
and Win32 SHFileOperation record native PID plus the full 64-bit start tick.
The broker serializes inspect/recover/create/publication using its existing
profile lease and supplies Win32 with the same kernel process identity that
native callers enumerate. See the protocol and primary-source rationale in
[recycle-bin.md](../design/recycle-bin.md#owner-death-recovery-fx-os-fileops3).

Host evidence covers:

- Native and Win32 owners stopped with SIGSTOP while holding the bin lock,
  then killed with SIGKILL. Both contender APIs retain the stopped owner's
  inode, record and INFO2 bytes; after death they recycle and restore the
  contender's exact bytes. All four owner/contender combinations run.
- A long Win32 scan paused past the former age threshold; the live lock stays
  exclusive and both new original-path records remain restorable.
- The same PID with a different high generation word; empty/partial lock
  publication; unknown-liveness failures preserving the lock and source.
- Four simultaneous native/Win32 process takeover races, each preserving all
  four INFO2 records and restoring both contenders' exact bytes.
- Logon cleanup on C:, D: and Z:, including a saved identity matching a live
  current process. Missing drives are tolerated; records and items survive;
  repeated cleanup is harmless.
- The real broker snapshot adapter, authenticated self/arbitrary-PID queries,
  STOPPING, absence/zombies, malformed snapshots and query failures, plus the
  broker lease's existing death/disconnect and concurrent-client checks.

The interop and registry behavioral checks and i386 shell PE/link checks pass.
Native capacity, Recycle Bin service and UI/goldens pass. Existing quota,
eviction, failed-capacity, INFO2 failure, partial Undo and expanded-command
regressions were exercised as well.

Leak verification remains unavailable in this sandbox. Two desktop operation
tests, the broker-loop test and the ABI section finish their assertions then
fail at LeakSanitizer teardown (`LeakSanitizer has encountered a fatal error`,
thread inspection/ptrace restriction). The installer harness's existing policy
skips that same failure. These are not green sanitizer gates. No sanitizer
options were changed. The ABI oracle prints 3,581 passing contract checks;
the command still exits 1 at teardown. The API reference generator succeeds
without a content change.

Exact commands, results and remaining integration work are recorded in
`build/codex/fx-os-fileops3-report.md`. This is host evidence only; no image,
QEMU or hardware result is claimed.
