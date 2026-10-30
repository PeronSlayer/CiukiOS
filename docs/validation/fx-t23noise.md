# T23 logging and version-language correction

Research and implementation contract for `fx-t23noise`:

- [Microsoft VerLanguageNameA](https://learn.microsoft.com/en-us/windows/win32/api/winver/nf-winver-verlanguagenamea)
  specifies a count excluding NUL, truncation to buffer length, and
  `Language Neutral` for unknown identifiers. Use the existing NLS language
  description fields for supported exact language IDs; do not resolve an
  unknown ID to the user's default locale. A full buffer has no terminator;
  a fitting string does. The W entry uses UTF-16 character capacities.
- [MinGW-w64's native-derived KERNEL32 export inventory](https://raw.githubusercontent.com/mingw-w64/mingw-w64/master/mingw-w64-crt/lib32/kernel32.def)
  documents Win9x availability separately from NT and warns that availability
  does not imply implementation of W functions. Audit the version-related
  names, without importing NT-only APIs into the Windows 98 contract.
- [Wine's locale implementation](https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/kernelbase/locale.c)
  delegates VerLanguageName to GetLocaleInfo. That implementation does not
  supply the specified unknown-ID fallback/truncation contract, so it is
  not copied. CiukiOS implements the directive's A/W behavior directly.
- [Microsoft WaitForSingleObject](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-waitforsingleobject)
  specifies an object event or timeout as normal completion. Deliberate
  waits are not system delays. Retain the 250 ms diagnostic threshold for
  execution outside the blocked interval and for elapsed time exceeding a
  finite requested timeout by 250 ms. File I/O and service transactions
  remain ordinary calls, even if they internally block.

The existing desktop observer reads atomically published state. Only owed
work justifies its stall record; loop heartbeat age alone is insufficient.
Publish damage/present/client-frame debt from the desktop thread, preserving
the observer's independence from desktop locks.

The version-related export audit found both missing language-name entries
in KERNEL32 and missing VERSION language-name forwarding (its ANSI name
previously had a census failure stub). KERNEL32 already implements GetVersion
and GetVersionExA/W. VERSION already implements GetFileVersionInfoA/W,
GetFileVersionInfoSizeA/W, VerFindFileA/W, VerInstallFileA/W and VerQueryValueA/W.
The traditional functions are checked against the
[Microsoft winver.h API inventory](https://learn.microsoft.com/en-us/windows/win32/api/winver/)
and the repository's pinned upstream VERSION spec. The newer `*Ex*` file
version APIs are outside the Windows 98 target; no NT-only compatibility
expansion is required here. Existing VerifyVersionInfoA/W and
VerSetConditionMask implementations remain unchanged.

Periodic-emitter audit: `ledger.c` records snapshots every 60 seconds;
`reclaim.c` emits only pending/active pressure episodes (coalesced at 1 s).
`cpustat.c` emits ordinary automatic diagnostics at most once per minute,
with additional statistics for explicitly logged/test boots; `output.c`
suppresses known statistics outside those windows. `smi.c` similarly uses
the existing periodic gate for event summaries and retains register/rearm
evidence. `cache.c` caps barrier rows at eight per two-second device window;
those records retain task and start/end fields used by acceptance. These
producers keep their evidence: sparse disk writes are coalesced at the sink.
Explicit verbose/test boots can still generate substantial diagnostic output;
the quiet-hour bound applies to ordinary steady-state operation, not floods
of explicitly requested diagnostics or real fault/pressure events.

Round 2 / Amendment 1: coalesce only CPU, memory ledger/activity, SMI register,
Win32 activity and successful barrier statistics for at most 10 seconds.
Every other admitted record latches the immediate pressure drain path.
The existing `fat_write_reserved_cursor` accepts sector-aligned writes and
barriers each ordinary log write. Keep 32 KiB maximum batches, but align
partial writes to 4 KiB instead of rewriting all 32 KiB. This is necessary
to keep the 10-second quiet-hour replay within a few MB. No FAT API changes.
[Microsoft FlushFileBuffers](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-flushfilebuffers)
distinguishes ordinary buffered output from an explicit durability request;
explicit synchronization retains its existing immediate commit path. The
10-second bound and statistic allowlist are the lead's policy, not values
prescribed by Microsoft or Linux. The Linux printk/dev-kmsg sources linked
in the design document retain the rationale for preserving whole records.
Pressure, explicit synchronization and shutdown bypass coalescing.
Periodic records outside the allowlist also drain at once: `[dosvm] perf`
rows (every 2 s per running DOS VM) and `[audio] transport` (every 5 s while
sound plays) are not suppressed in ordinary boots, so an hour of DOS play
with sound can add about 1,800-2,500 aligned 4 KiB writes (an estimate from
the emitter cadences, not a measurement); whether they join the allowlist is
open for the lead.
Metadata publication can wait for a pending sparse tail, but is independently
due within 10 seconds of the previous publication: the existing
reserved-chain recovery contract already handles delayed metadata. Preserve
all event records and acceptance activity samples. A quiet-hour host replay
must bound physical data writes, not just formatted text bytes.

Verification and the version-export audit are recorded in
`build/codex/fx-t23noise-report.md`; target builds and hardware validation
belong to the lead.

Host evidence: the production output/logger replay retains 6,900 records
over a simulated ordinary hour (3,600 activity samples, 1,800 SMI register
rows, 60 storage barriers and 1,440 ledger rows). Round 2 performs 422 aligned
data writes, 2,383,872 bytes, with no protected-record or statistic-budget
loss. This counts padded data I/O; FAT metadata and device-internal write
amplification are outside that counter. The desktop replay emits no idle
stall in any stage for an hour and retains pending input/work/cache-upload
stall cases. Eight acceptance attribution cases pass. Production PE tests
confirm KERNEL32 exports and VERSION forwarders. The ABI oracle checks
3,564 target/native contracts; there are no new ABI records/constants.
LeakSanitizer and native i386 execution cannot be qualified in the
implementer sandbox (ptrace restriction and SIGSYS respectively).
