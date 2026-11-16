# fx-img53L-acc: native-layout acceptance regressions

## Sources and implementation decisions

- [QEMU invocation: WAV audio backend](https://www.qemu.org/docs/master/system/invocation.html#audio-options):
  the WAV backend captures actual device output. `acceptance.Session.finish`
  combines this gameplay capture with `dos_output.assess`'s delivered PCM,
  OPL and sink counters. These checks do not read a logical guest pathname.
  Preserve the delivery gates; investigate the recorded transport halts.
- Windows 98 Resource Kit, chapter 28, `wrkc28_4.htm` (preemptive
  multitasking) and `wrkc28_5.htm` (reentrant VFAT and VCACHE), read in place
  from `/home/peronslayer/Desktop/CiukiOS/build/rskt`: filesystem background
  work must permit other threads to progress. Do not replace Windows 98's
  model with NTVDM or infer modern Windows implementation details from it.
- [Microsoft File Caching](https://learn.microsoft.com/en-us/windows/win32/fileio/file-caching):
  distinguishes delayed writeback from explicit durable flushing. This is
  supporting API context, not evidence of Windows 98 internals. Preserve
  explicit barriers and ordering while investigating writer self-wakes.

The supplied directive contains no separate primary-source list or appended
amendments. Its complete scope is ACCOUNT creation on layout 1 and Doom's
delivered-audio failure, with host verification only.

## Initial evidence

The supplied accounts serial log reaches several successful ACCOUNT barriers
before CREATE returns `-110`. The existing native rebind fixture does not
create a user after activating the native namespace. Extend that real
ACCOUNT/OWNER/FAT fixture before changing the implementation.

The Doom serial log records `writer_busy passes=12185 kicks=12185` and an
audio underrun attributed to `storage-writer stretch_ms=1967`. This is real
delivery failure, not an offline fixture-path lookup. The cache reschedules
already-due work even when another task owns that device's barrier; verify
whether this makes the writer runnable without work it can perform.

## Implemented change and host evidence

`cache_writeback_tick` already skips devices whose foreground barrier is
active. Its final deadline scan nevertheless rescheduled the same devices
with an expired dirty-block deadline and woke the writer itself. Exclude
those devices from both final scheduling passes. The foreground barrier
retains its finite write set and schedules remaining flush debt on exit;
other devices and explicit writer requests keep their existing behavior.

The production-cache test blocks an actual foreground barrier in transport:
the original implementation returns a zero writer wait; the change restores
the 250 ms housekeeping wait without extra I/O. Existing finite-frontier,
media-loss, throttle and explicit-wake cases still pass in `--writer-wake`.

The native rebind fixture now creates an enabled Standard profile under
`/CiukiOS/Users/newbob` after binding the native namespace. It exercises
real ACCOUNT staging, OWNER publication, CAFR storage and native policy,
with 32 concurrent reserved-log writes. A transport observer gives the
background writer a turn while foreground barriers are active. This case
fails its writer-wait assertion with the original cache code; with the fix,
CREATE returns zero (546 observed writer turns in the recorded run).

The original account log does **not** contain the OWNER RPC operation or
enough state to prove which request timed out. Its last successful ACCOUNT
barriers precede repeated PID 1 `truncate` and startup-log `write` publication
retries. A stalled RESERVE persistence is a plausible interpretation, not
established evidence. The added OWNER timeout record reports operation,
transport phase, request/reply byte counts and elapsed wait, without account
contents. Its host control expires an unanswered IDENTITY at exactly 5000 ms
and verifies that the link closes. Do not claim the original `acc-accounts`
timeout is fully diagnosed or fixed until the lead replays that acceptance
case and inspects this record if it fails.

The Doom fix addresses the proven writer self-wake mechanism behind the
recorded long storage-writer spans. Acceptance delivery still requires a
lead-run replay; no audio thresholds, timing gates or path mappings changed.

The security suites retain ASan/UBSan and their default leak detection. Their
C assertions complete, but their process exits fail because LeakSanitizer
cannot perform its ptrace exit scan in this sandbox. The filesystem runner's
own explicit LSan-off policy is unchanged. Exact commands and exit results
are recorded in `build/codex/fx-img53L-acc-report.md`.
