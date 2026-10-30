# fx-wgate validation

## fx-dosperf amendment 1: snapshot decision (2026-10-30)

Amendment 2 retains the same write-behind/explicit-commit decision from
Microsoft KB 247485 and Resource Kit chapters 10 and 28. Capacity admission
must happen before the private writer turn or provider gate is held, while
frozen-batch writeback releases both. The regression extends the production
IFS copy model to a 12 MiB single file and measures the longest request as
well as total time. This is a CiukiOS admission decision, not a timer or
capacity prescribed by Windows 98.

Rechecked the owner's Resource Kit at `build/rskt/wrkc10_6.htm:539–545`
(VCACHE), `wrkc10_7.htm:43` (VFAT lazy writes), `wrkc26_4.htm`
(dynamic cache and lazy writing), and `wrkc10_9.htm:378–390` (explicit
commits/write-behind), together with Microsoft's
[KB 247485](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/247/485.HTM).
Deferred ordinary writes and synchronous explicit commits remain the model.
The sources do not specify CiukiOS batch ownership or its timer.

Implementation decision: lazy volume flush repairs mirrors under the writer
turn, freezes a complete-publication batch under the provider gate, then
releases both before durable I/O. A separate mutable batch owns newer sector
versions. Only retirement under the gate changes shared hash/index/frontiers.
Retry keeps the exact frozen bytes and reserved marker offset. Both batches
share the existing sector capacity, quota and VM allocation callbacks.
Explicit commits join an in-flight snapshot before draining newer writes.
Immutable journal-prefix reads need independent positioned reads, so a FAT
read during foreground write admission cannot join the append description's
durability wait. Existing device/queue failure classification remains intact.
Review follow-up: this independent FAT parser must propagate corruption
back to its owning volume, exactly as ordinary positioned reads do. A
quarantined identity still refuses reads before parsing. Dropping
serialization must not drop confirmed device/corruption failures.

### Amendments 1 and 2, including the small-write addendum: host results

Final production IFS/provider/journal/outer FAT/cache run:

| MiB | Request bytes | Files | Barriers | Commits | Outer transactions | Physical write bytes | ATA commands | Model us | Longest INT 21h us |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 16384 | 1 | 6 | 1 | 2 | 2107904 | 78 | 119091 | 118975 |
| 4 | 16384 | 1 | 18 | 3 | 6 | 8424960 | 297 | 574713 | 236578 |
| 12 | 16384 | 1 | 48 | 8 | 16 | 25268224 | 894 | 1694212 | 220616 |
| 12 | 512 | 3 | 54 | 9 | 18 | 25274880 | 907 | 1677206 | 223826 |
| 12 | 1024 | 3 | 54 | 9 | 18 | 25274880 | 907 | 1675206 | 219857 |
| 12 | 2048 | 3 | 54 | 9 | 18 | 25274880 | 907 | 1676206 | 219919 |
| 12 | 4096 | 3 | 54 | 9 | 18 | 25274880 | 907 | 1677206 | 220926 |

Every create/write/close succeeds, and every payload byte and exact EOF is
checked. One journal and worker span all three small-write files. The 12 MiB
single-file run needs seven capacity waits/lazy runs; each three-file run
needs six. Longest request includes create/close and all modeled transport
and transfer work running during the request, conservatively charging
concurrent lazy work. All assertions pass: <=2 s/request, <=1 s/MiB,
1 MiB <=8 barriers, 4 MiB <=18 barriers/3 commits/6 outer transactions,
12 MiB <=54/9/18, and the lead-accepted 2.02x regression ceiling.

For the 12 MiB single-file run, per MiB: 4 barriers, 2/3 commits, 4/3 outer
transactions, 2105685.33 write bytes, 74.5 ATA commands and 141184.33 modeled
microseconds. Three-file runs cost 4.5 barriers, 0.75 commits, 1.5 outer
transactions, 2106240 bytes and 75.5833 commands per MiB. Four barriers per
batch are outer FAT publication, two are journal protocol; no independent
cache barrier appears. Scheduling changes the modeled pause contribution.
This remains the FAT16/4 KiB-cluster write-side model described below,
with synthetic guest source data, not FAT32/hardware throughput evidence.

Idle overlap passes at all 11 stopped physical writes/barriers, including
committed-prefix reads and a real IFS write while transport remains stopped.
Replay passes 22 lost/torn overlap cuts and 33 timeout/cancel/EAGAIN retries;
the frozen and newer sector versions/hashes stay isolated. A newer
interrupted mirror never enters the older marker. Quota/marker/seal bounds,
3520 ordinary/3584 repair sectors shared across batches, <=458 buffer pages,
and four allocation-failure sites pass with zero owned-page debt.
The existing journal, C2 mirror, repair interruption, queue-expiry and
power-cut matrices remain passing. Prefix read tests distinguish quarantined
identity refusal from parser-discovered corruption propagated to the volume.
IFS diagnostics pass bounded burst/rate, later sampling and control escaping.

The full filesystem runner exits zero using its existing sanitizer policy.
The persistent-save run completes all functional assertions, then exits 1
at LeakSanitizer shutdown; leak detection was left enabled. Exact commands,
other suite results, the corrected test expectation and remaining checks are
in `build/codex/fx-dosperf2-report.md`.

## fx-dosperf research and baseline (2026-10-30)

The Resource Kit was checked in place at `build/rskt/wrkc10_6.htm`
(VCACHE), `wrkc10_7.htm` (VFAT lazy writes), `wrkc26_4.htm`
(cache sizing/lazy writing), and `wrkc10_9.htm` (commit and write-behind
settings). Microsoft [KB 247485](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/247/485.HTM)
confirms synchronous explicit commits by default and write-behind on fixed
disks. Decision: a private FAT publication boundary is a consistent point
for the sector journal; only explicit commit, lazy service and seal require
physical durability. Retain the writer turn and interrupted mirror repair.
The sources do not specify a three-second interval or CiukiOS journal format.

Before changing production code, `run_persistent_saves.sh --copy-bench`
measured the production unified IFS, VM provider, journal, outer FAT/VFS and
8 MiB shared cache. Both FAT16 volumes have 4 KiB clusters; outer capacity is
64 MiB, private capacity 32 MiB. FreeCOM-sized requests are 16 KiB, split by
the IFS into its normal 4 KiB slices. The deterministic device model charges
100 microseconds per ATA command, 8 ms per flush (host fdatasync estimate),
and 33 MB/s transfer. Setup/base-image creation is outside the copy window;
file create, writes and written close are included. This is a cost model,
not observed device timing or a FAT32 throughput claim.

| Baseline COPY | Barriers | Journal commits | Outer mutating transactions | Physical write bytes | ATA commands | Model time |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 MiB | 2292 | 1026 | 7746 | 8,024,064 | 10444 | 19.395 s |
| 4 MiB | 9156 | 4098 | 30966 | 32,090,112 | 41749 | 77.481 s |

The 1 MiB row attributes 2052 barriers to the two journal commit barriers
and 240 to zero-initialized journal growth; the 4 MiB row attributes 8196
and 960 respectively. Cache write-back adds no independent barriers in these
runs. The raw format costs 1024 bytes per changed 512-byte sector before
FAT rewrites/growth: a strict total amplification of at most 2 requires
packing records or a format-policy decision. Both baseline functional runs
completed, then LeakSanitizer failed at process shutdown under ptrace.

### fx-dosperf implementation measurements

The same model now coalesces uncommitted sectors in page-backed journal
storage, acknowledges private C2 points without committing, and writes each
batch through the production ordered native append. Ordinary INT 21h writes
issue zero outer barriers in the 1 MiB regression. Written close commits the
batch. The 4 MiB case uses a concurrent lazy thread, woken on capacity
pressure outside VFS locks; its full payload is read back and checked.

| COPY | Barriers | Commits | Outer mutating transactions | Physical write bytes | ATA commands | Model time |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 MiB | 6 | 1 | 2 | 2,107,904 | 78 | 0.119091 s |
| 4 MiB | 18 | 3 | 6 | 8,424,960 | 297 | about 0.57 s |

Four barriers per batch are outer FAT publication; two are journal protocol.
The cache adds no independent barrier. Per MiB the 4 MiB run costs 4.5
barriers, 0.75 commits, 1.5 outer transactions, 2,106,240 write bytes and
74.25 commands. Thread scheduling changes the modeled wait contribution;
counts and payload verification remain deterministic. Assertions enforce
at most eight 1 MiB barriers, one close commit, <=1 modeled second per MiB,
and a 2.02x regression ceiling. Actual amplification is 2.0103x/2.0087x.
The lead accepted this wire-format overhead in amendment 1 and deferred
record packing; `--copy-accept` now checks that accepted ceiling. Round 1
still serialized writes during idle commits. The snapshot implementation
above removes that serialization and retains the same copy counter bounds.

Microsoft's [MS-DOS Encyclopedia, function 40h](https://www.pcjs.org/documents/books/mspl13/msdos/encyclopedia/section5/)
documents carry-clear short file writes as disk-full indications. A deadline
therefore uses error/INT 24h Retry rather than a successful partial count;
the original SFT range remains unchanged until a write-through commit
finishes too, preventing duplicate data on Retry.

The host matrix includes every physical lost/torn write for the buffered
native append (22 cuts), coalesced updates, uncommitted-tail rollback,
timeout after partial IFS progress with full-range INT 24h Retry, and the
existing mirror/slow-commit/ENOSPC cases. Results and exact commands are in
`build/codex/fx-dosperf-report.md`; a suite's shutdown failure is separate
from completed functional assertions. No QEMU/image evidence is claimed.

## Research and implementation decision

The owner's Windows 98 Resource Kit was read in place, without copying its
text: `build/rskt/wrkc10_6.htm`, "VCACHE and CDFS Supplemental Cache";
`wrkc10_7.htm`, file systems; `wrkc10_9.htm`, synchronous file commits; and
`wrkc28_5.htm`, file-system architecture, VCACHE and IOS. VFAT supplies lazy
writes, IFSMgr routes INT 21h, and IOS owns device requests. This establishes
separate buffered, durable and device-completion roles, not a universal
two-second file-operation limit. The DDK's
[IFSMgr_Ring0_FileIO](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S312A.HTM)
separates cached file I/O, no-cache I/O and privileged swapper I/O; normal
read/write return the actual transferred byte count and errors.
[Microsoft's Windows 98 IDE cache update](https://download.windowsupdate.com/msdownload/update/v3/static/rtf/en/4239.htm)
also explicitly distinguishes cached writes from hardware durability.

Decision: preserve C2 metadata ordering and both immutable-journal barriers;
buffer only initialized, exclusively owned journal DATA in the shared cache.
Use bounded 64 KiB zero extensions and an independent journal durability
budget; retain cancellation. Caller interruption is not a device failure.
[Microsoft's IOS Guide for Windows 9x/Me](https://docshare01.docshare.tips/files/5609/56093391.pdf),
section 6, pp. 23–26, describes queuing an IOP when hardware is busy,
returning without a completion callback, polling again while hardware is
unfinished, and invoking the completion chain only after I/O completes.
Appendix 2, p. 44, gives separate current/original IOP timeout fields with a
7.5 s default. The example polling interval is not a failed-I/O deadline.
This supports separate caller and device lifetimes; 30 s remains our policy,
not an IOS constant. Do not substitute NT NTVDM or NT IRP semantics for IOS.

## Host evidence

The persistent desktop fixture now enables write-back on both the logical
provider and its physical disk. Its former write-through settings skipped
the provider flushes and hid the production barrier amplification.
On the unchanged implementation, a 1 MiB install in 16 KiB writes produced
84,046 physical flushes, 64,146,432 physical write bytes, and at most 1,024
bytes between flushes. This is a deterministic production FAT/VFS/journal
model measurement, not QEMU timing. Final commands, results, updated counts
and the complete sticky-state audit are in
`build/codex/fx-wgate-report.md` in the implementation worktree.

The comparable unified-IFS regression uses the production IFS dispatcher,
logical FAT16 C:, journal and native FAT/VFS/cache. Its memory-backed outer
volume is FAT16; existing filesystem suites separately cover FAT32 ordering
and crash recovery. No timing or barrier-count equivalence to a FAT32 image
is claimed.

| 1 MiB IFS copy | Device flushes | Physical write bytes | Maximum bytes between flushes |
| --- | ---: | ---: | ---: |
| Original storage implementation | 90,190 | 67,685,376 | 1,024 |
| Buffered journal | 2,746 | 23,081,472 | 95,232 |

Both rows use the same IFS dispatch and 30 s request policy to compare the
storage cost. Flushes decrease by 96.96%. The final production regression
also separately verifies a journal commit outliving a 2 s caller, a 3 s
flush during the IFS copy, zero additional read-only log records, explicit
commit and reboot/replay of the exact payload. It enforces fewer than 4,096
flushes for the 1 MiB copy. Interrupted barriers retain `incomplete` while a
flush is pending even when no newly accepted or dirty bytes remain.

The full C3 matrix passes all 14 old/new variants after preserving normal
writer assistance during healthy active barriers. An early implementation
incorrectly excluded that assistance; the failed throughput run and its
unchanged-source comparison remain documented in the report. The FAT/cache
and recovery suites preserve existing C2 boundaries and error handling.

No image, QEMU or hardware result is claimed. Integration must merge the
fx-dosc-commit lazy/close hooks and run the owner's authorized acceptance
path before using an image for installer calibration.

## Amendment 2: retained publication and total storage budget

The IOS Guide section 6 (printed pp. 23–25) was checked again against the
queue implementation: an enqueued IOP is distinct from an issued command
and its completion. Queue expiration therefore returns a retryable timeout;
it cannot establish a media error. Generation changes and quarantine still
win over a simultaneous cancellation/expiry. The Resource Kit file-system,
VCACHE and IOS sections listed above were read in place again. Their lazy
write and explicit commit roles support retaining an incomplete publication
until a later durable operation can complete it; they do not specify CiukiOS's
30-second policy or a journal implementation.

Logical FAT now retains the unfinished mirror entry and its generation.
Repair re-reads each copy under the writer turn and preserves reserved bits
and adjacent FAT12 nibbles. Writes and barriers drain that intent first;
explicit logical commits take the same turn as lazy flush. Unmount repairs
before seal, while a cut before repair replays only the prior valid frontier.
BIOS writes drain an outstanding intent before overwriting raw sectors.

The storage request carries an internal budget-ownership flag. Nested
storage scopes and journal calls retain its remaining deadline; only a DOS
file context starts a new storage budget. Lazy flush keeps transient debt
separate from the VM's confirmed loss/device-failure report. Successful retry
clears debt without erasing any previously confirmed failure.

New deterministic host regressions interrupt after the first FAT copy,
exercise lazy/explicit/unmount-and-seal retries and pre-repair cuts, compare
both copies and remount writable. The queue regression covers worker-first
and waiter-first expiry without issuing transport I/O. The budget model
uses a real request-aware gate wait, a nested timestamp storage scope with
modeled publication time, and both journal barriers, totaling 32 seconds
against the original 30-second deadline. Lazy tests cover timeout/retry and
real-error reporting. Exact commands, results and sandbox limitations are
recorded in `build/codex/fx-wgate2-report.md` in the implementation worktree.
The new persistent-save assertions and the complete default DOS VM harness
reach their success markers; the DOS file API and target compile checks exit
successfully. Leak-enabled processes cannot complete LeakSanitizer shutdown
inside the implementer's ptrace-restricted sandbox. The supplementary full
storage power-cut matrix was stopped while still active after over 16 minutes;
no completed result is claimed for it. The lead must rerun that matrix and
the leak-enabled sections before claiming green integration validation.

## Amendment 3: queued cancellation and device validity

The [Microsoft IOS Guide](https://docshare01.docshare.tips/files/5609/56093391.pdf),
section 6, printed pp. 23–25, was checked again: queued requests, hardware
dispatch and completion have separate lifetimes. The owner's Resource Kit
`wrkc28_5.htm` identifies IOS as the request queue/routing layer;
`wrkc10_6.htm` describes VFAT's separate VCACHE layer. Neither source defines
CiukiOS media generations or quarantine. The implementation decision is to
classify those existing device-invalid states before caller cancellation,
under the queue lock, in a helper shared by the worker and queued cancellation.
Healthy queue expiry remains retryable, with no transport command issued.

The ordering regression now covers both worker/waiter orders and both
generation loss/quarantine, with and without an ambient caller deadline.
The persistent-save regression also expires a live storage scope during an
actual mirror repair write, checks the retained intent and unchanged commit
frontier, retries from another thread, and compares both FAT copies after
power-cut reopen. Exact commands and results are appended to
`build/codex/fx-wgate2-report.md`; no image or guest validation is claimed.
