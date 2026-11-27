# fx-dosperf: write-behind performance and capacity notification

## Amendment 13: spend reservations and preserve retry ownership

Research and decision, 2026-10-30. Re-read the owner's Resource Kit in
place (`wrkc10_6.htm`, VCACHE; `wrkc10_7.htm`, lazy VFAT writes;
`wrkc28_5.htm`, IFS architecture), Microsoft
[KB 247485](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/247/485.HTM),
[FreeDOS fatfs.c](https://github.com/FDOS/kernel/blob/master/kernel/fatfs.c)
and [Linux VFAT fat_free](https://github.com/torvalds/linux/blob/master/fs/fat/file.c).
Cached writes must retain a path to synchronous commit and orderly close;
shrinking keeps the size, EOF and detached-tail reclamation ordering.

Comparison with round 13 finds three local ownership/accounting defects.
The reservation endpoint must count an active marker only while an active
batch exists, a frozen marker as already included in the append endpoint,
one future marker per unspent record credit, and the final seal. A drain
transfers the active marker into the endpoint rather than creating another
promise. Completed coalesced publications retire their unused credits;
partial mirror retries keep the original completion target, so retrying an
already-published copy cannot spend another record's credit. Cancel deletion
state on any failure before the short-entry unlink succeeds. Finish a target
handle's pending shrink before replacing its mapping, preserving the mapping
on error. These are CiukiOS implementation decisions inferred from the
sources, not claims about undocumented Windows internals.

The round-14 regressions reproduce all three findings on round 13. The
production save harness then completes 57 functional PASS groups, including
the buffered-directory/phase-6/drain/exhausted-close cases, pre-unlink
EAGAIN/ENOSPC/timeout Retry, and dup over a last shrinking reference. Sealed
replay has exact bytes/free counts, no lost clusters or mirror repair, and
clean independent `fsck.fat -n`; the host page ledger balances. Explicit
credit counts check coalesced completion and exactly-once mirror repair.

The complete filesystem SUMMARY is `groups=68 failed=1`. All 3,220 converter
cuts pass; the failed group is `cache-adaptive`, at
`c.writeback_pending && max_us<=1000 && wrote_during_trim` (C4 line 502).
Those cache sources/fixture are unchanged from round 13. A scratch diagnostic
copy retaining the original assertion reports `writeback_pending=1`,
`max_step_cpu_us=4`, `wrote_during_trim=1`, and completes all C4 functional
checks, then exits at LSan's fatal ptrace diagnostic. The original failure's
individual condition was not logged; it remains an unreproduced functional
failure, not a passing filesystem qualification. No threshold was changed.

Eight affected/dependent production units compile with canonical i686
flags. The production harness has one definition of each of eighteen
selected storage/teardown/credit symbols and no duplicate external symbols.
The 1 MiB COPY model remains six barriers, one commit, 2,107,904 physical
bytes and 119,091 model microseconds. Leak-enabled host qualification and
fresh H57 fork qualification remain incomplete; exact command statuses and
first failures are in the round-14 report under `build/codex/`.

## Amendment 12: reserve unfinished filesystem obligations

Research and decision, 2026-10-30. Re-read the owner's Resource Kit in
place (`wrkc10_6.htm`, VCACHE; `wrkc10_7.htm`, lazy VFAT writes;
`wrkc28_5.htm`, filesystem architecture) and Microsoft
[KB 247485](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/247/485.HTM).
Write-behind must still allow a synchronous commit and orderly shutdown.
[FreeDOS shrink_file](https://github.com/FDOS/kernel/blob/master/kernel/fatfs.c)
and [Linux VFAT fat_free](https://github.com/torvalds/linux/blob/master/fs/fat/file.c)
reclaim the detached tail rather than copy retained data.

The existing implementation reserves each record independently. A first FAT
mirror or smaller directory entry can therefore create an obligation whose
remaining records no longer fit at outer exhaustion. Reserve a complete
mirror intent before its first copy, and the complete shrink/delete before
its first publication. Hold unused credits across retries and drains;
ordinary writes cannot spend them. Budget one marker per promised record
as a conservative bound on interrupted drains. Keep deletion's cursor in
volume-owned storage and reconcile cursor/free-count advancement with
mirror completion. These credit and retry details are local design choices,
inferred from the sources rather than claimed Windows internals.

Round-13 evidence uses the production provider/journal, private FAT/VFS and
orderly close. Exact quota and real outer exhaustion cover rejection before
shrink publication, fourteen shrink publication/barrier cuts and six
first/middle/last mirror cuts while deleting a 64-cluster file. Every close
finishes without freeing the outer filler, retires its credits, and replays
with exact data, size and free counts, no lost clusters or mirror repair,
and a clean independent `fsck.fat -n`. A further stopped-VM deletion fills
the real 3,584-sector buffer; close repairs/freezes/drains without external
help. The host page ledger returns to its initial count after all fixtures.

The final save run completes 54 functional PASS groups and then exits 1
at LSan's fatal ptrace diagnostic; leak qualification is not claimed. The
filesystem runner passes all 68 groups, including 3,220 conversion cuts,
with its unchanged ASan/UBSan policy and documented LSan setting. Eight
affected/dependent production units compile with the actual i686 flags;
`nm` finds one definition of each of sixteen teardown/storage symbols and
no duplicate external definition. The 1 MiB copy remains six barriers,
one commit, 2,107,904 physical bytes and 119,091 model microseconds.

Fresh H57 compilation stops at Watcom's `Bad system call`. Validated,
matching cached fork artifacts run all sixteen DOS-performance cases and
the broader H57/De-ICE checks; the seven original installer cases report
semantic PASS, but harness exit checks still fail with LSan ptrace errors.
These are nonzero runs, not fresh or leak-qualified H57 evidence. Exact
commands, first failures and remaining qualification are in the round-13
implementer report under `build/codex/`.

## Amendment 11: complete preparation before retiring ownership

Research and decision, 2026-10-30. Re-read Microsoft
[KB 247485](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/247/485.HTM)
and the owner's Resource Kit in place at
`/home/peronslayer/Desktop/CiukiOS/build/rskt` (`wrkc10_6.htm`, VCACHE;
`wrkc10_7.htm`, VFAT lazy writes; `wrkc28_5.htm`, filesystem architecture).
Cached writes and synchronous commits have different completion guarantees.
The local close protocol must finish ordinary mirror repair and its commit
before spending the fixed clean-flag/seal promise, and must seal before
retiring the unified runtime, handles or mount ownership. Completed phases
remain completed on Retry.

Upstream [FreeDOS shrink_file](https://github.com/FDOS/kernel/blob/master/kernel/fatfs.c)
and [Linux VFAT fat_free](https://github.com/torvalds/linux/blob/master/fs/fat/file.c)
detach and reclaim the tail without copying retained data. CiukiOS keeps
that order. During stopped-VM teardown, journal capacity pressure must drive
the existing repair/snapshot/writeback path before resuming reclamation.
Retries share the teardown storage deadline; a clean drain cannot justify
an endless retry of an unrelated EAGAIN. These state-machine choices are
CiukiOS decisions inferred from the sources, not documented Windows internals.

Round-12 regression evidence uses the production provider/journal, FAT/VFS,
DFV2 teardown and the extracted production `dosvm_destroy()` body:

| Regression | Functional result |
| --- | --- |
| Ordinary FAT mirror interruption | Delete at cluster 1024 stops before the actual second FAT write, in a sector absent from the active buffer. Close repairs it by appending one record while both clean-flag slots remain untouched. An initial-commit timeout and Retry still complete both flags and seal; replay and independent `fsck.fat -n` are clean. |
| Final-seal timeout | The real final seal freezes its batch, then its journal flush returns ETIMEOUT. The binding, mapped IFS handle, table, mount ownership, runtime, journal and VM commitment remain owned with `data_loss=0`. Retry seals and retires; offset-distinct acknowledged data replays exactly and independent fsck is clean. |
| Stopped-VM shrink at capacity | A pending 64 KiB to 4 KiB shrink faces a real 3,584-sector full buffer. The admission callback stays installed throughout Retry, with no external drain or lazy poll. Teardown drains through volume flush and resumes; sealed replay has the exact data, size and free-cluster count, with no lost clusters or mirror repair and a clean independent fsck. |

`nice -n 19 bash tests/host/dos/run_persistent_saves.sh` completes all 47
functional PASS groups, including the existing journal/power-cut/replay
matrices. It then exits 1 at LeakSanitizer's fatal ptrace diagnostic; leak
validation is not claimed. The 1 MiB copy remains six barriers, one commit,
2,107,904 physical bytes and 119,091 model microseconds. Full command results,
including qualification blockers, are in the round-12 implementer report
under `build/codex/`.

The canonical host filesystem runner passes all groups, including 3,220
conversion cuts and its fsck/mtools/security checks, with its unchanged
ASan/UBSan policy (LSan disabled by that runner). Its final artifact census
is 193 files, 207,161,961 logical bytes and 138,838,016 allocated bytes,
below the 240,000,000-byte limits. The fork-input suite passes 12 tests;
five affected production units compile with the i686 kernel flags; `nm`
finds one definition of each of 12 teardown/storage symbols and no duplicate
external definitions. Supplemental H57 replay uses a verified cached kernel
whose kernel-source inputs match this checkout and a newly assembled current
adapter: all 15 DOS-performance cases and the independent De-ICE sequence
plus seven installer cases finish their semantic checks, then fail at LSan
teardown. Fresh Watcom qualification is blocked by its `Bad system call`
failure. Supplemental replay does not replace that qualification.

## Amendment 10: retained teardown, close promises and mirror repair

Research and implementation decision, 2026-10-30. Re-read the owner's
Windows 98 Resource Kit in place (`wrkc10_6.htm`, VCACHE;
`wrkc10_7.htm`, lazy VFAT writes; `wrkc28_5.htm`, architecture) and
Microsoft [KB 247485](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/247/485.HTM).
They distinguish cached writes from synchronous commits. The implementation
must retain acknowledged data and its ownership until an orderly close can
finish. CiukiOS's exact reservation and retry state machines are local
implementation decisions, not Windows internals specified by these sources.

The production unified teardown now prepares the private volume's close
before destroying the DFV2 binding or its descriptions. Preparation finishes
pending shrink work and performs unmount I/O while handles remain owned.
Retryable failures return to `dosvm_destroy()` with the runtime, mount,
handles, journal and commitment retained. A successful retry does not turn
the previous timeout into a forced disk close. Preparation uses its own
storage request in the private table, replacing the stopped guest's cancelled
request. Foreign tables, descriptions and identity/page pins are checked
before unmount; the explicit device-failure discard retires only the owned
table and still refuses foreign claims. The unmount callback clears ownership
only after the corresponding volume retires, propagates retryable errors,
and keeps the runtime until every owned mount has retired.

Unmount spends an immutable endpoint promise, with separate remaining
clean-flag records and commit/seal markers. FAT unmount retains its initial
commit and per-mirror progress so retries cannot consume extra markers.
Admission during teardown never obtains fresh outer capacity.
Once clean-flag records start, an intervening non-seal flush returns EBUSY
instead of consuming the marker reserved for the final seal.

Upstream [FreeDOS shrink_file](https://github.com/FDOS/kernel/blob/master/kernel/fatfs.c)
and [VFAT fat_free](https://github.com/torvalds/linux/blob/master/fs/fat/file.c)
free a detached tail rather than copying retained data. The existing ordered
shrink follows that model. Its interrupted mirrored reclamation now owns
the shrink cursor until mirror repair also updates the free count and
advances that cursor. The next allocator cannot observe a reusable cluster
while a stale shrink cursor can still free it again.

Round 11 host evidence: all 44 persistent-save functional groups complete,
including the production unified teardown Retry chain, a foreign identity
pin, the stopped guest's cancelled request, all 16 exhausted outer-cluster
alignment cases and the interrupted mirrored-reclaim/reallocation test.
The close matrix restores the desktop quota before exhausting the outer FAT,
and an intervening non-seal flush preserves the final marker. Sealed replay
and independent fsck checks pass. The unified-fork source suite passes 12
tests; the 15 cached H57 performance cases and the independent De-ICE plus
seven installer cases finish their functional checks. Eight production units
compile with the real i686 flags, and the linked production teardown symbols
have no duplicate external definitions.

Qualification limits are recorded separately from functional completion.
Leak-enabled native runs terminate at LSan's ptrace diagnostic; desktop C:
runtime class setup cannot complete, so those class assertions are not
claimed. Fresh H57 stops when pinned Watcom wmake reports Bad system call.
The full filesystem runner completes its runtime/crash/fsck/conversion
matrices, then fails the pre-existing source census at
`test_file_enforcement.py:72`: `vfs_open_claim()` delegates to `open_claim()`,
which contains `table_authorize()`, while the census requires the call in
the wrapper body. Both files are unchanged from the branch head; the native
enforcement harness passes 101,349 checks. The filesystem artifact budget
passes separately. Exact commands, every nonzero exit and the remaining lead
qualification work are in `build/codex/fx-dosperf10-report.md`, also mirrored
as `fx-dosperf11-report.md` for the directive's round-specific filename.

## Amendment 9: admission, orderly close and shrinking

Research and implementation decision, 2026-10-30. Microsoft's
[KB 247485](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/247/485.HTM)
distinguishes write-behind caching from synchronous File-Commit calls. The
owner's Resource Kit (`build/rskt/wrkc10_6.htm`, VCACHE;
`wrkc10_7.htm`, VFAT; `wrkc28_5.htm`, architecture), read in place, describes
immediate cache writes followed by later VFAT disk writes. Admission must
therefore reserve disk space before acknowledging buffered records, including
their commit and final seal; a later unrelated allocator must not consume it.
These sources do not specify CiukiOS's reservation counters or batch sizes.

[FreeDOS shrink_file](https://github.com/FDOS/kernel/blob/master/kernel/fatfs.c)
and [upstream VFAT fat_free](https://github.com/torvalds/linux/blob/master/fs/fat/file.c)
truncate by freeing the tail, without copying the retained data. VFAT publishes
the size before changing the end link and reclaiming clusters. The private
DOS store will retain reclamation progress across admission interruptions,
and pre-admit each bounded publication before changing its sectors. A native
write slice likewise reserves its complete worst-case sector requirement
before publishing its first sector.

The reservation is a volume-wide cluster promise, held by the exclusive
journal node. Native allocation claims enter the same accounting before
their FAT images are published; publication consumes the charge and an
interrupted plan returns unused journal credit. This prevents another file
or an in-flight allocator from consuming acknowledged records' capacity.
Reservation itself issues no disk I/O. Existing rounded journal growth and
the immutable data-before-marker protocol remain in use. Production providers
also reserve the two private FAT clean-flag records written by unmount; the
unmount boundary spends that allowance before committing and marking clean.
Retryable orderly failures retain the mount/batch and the VM's commitment
and identity instead of being converted to forced teardown.

Private DOS shrink state belongs to the VFS node. Its phases publish the
smaller owning entry, detach the tail, and reclaim clusters while retaining
the next link before each interruptible mirrored update. Readmission resumes
that state; write/resize/commit/close complete pending reclamation first.
Native physical-volume truncate semantics are unchanged.

Whole-slice admission includes unaligned data, initialized gaps, worst-case
split FAT12 entries in both mirrors, tail links and directory/FSInfo updates.
Private gap initialization is bounded to 128 KiB so one admitted operation
fits the existing journal cap. A rejection records the required space as
pressure even if pending sectors are below the usual watermark; the writer
then unwinds its private ownership and drains before retrying the slice.
The IFS count/position and offset-distinct data records are checked together.

Host results: the default persistent-saves binary completes 41 PASS groups.
The exhausted outer-volume case acknowledges 185 sectors, refuses the next
record upfront, completes production private-volume and disk close without
freeing space, seals, reports `data_loss=0`, and replays every acknowledged
sector. A 12 MiB to 6 MiB shrink crosses 12 injected admission/drain points
with 46,592 journal bytes, exact free/owned cluster counts and a clean
ownership scan. A further interrupted shrink finishes during orderly volume
close before its node is retired. All nine 4 KiB slice capacity cases (room
for 0..8 sectors) record each offset-distinct sector exactly once. A 2 MiB+17
gap also resumes across drains without allocation or record amplification.

The original 1 MiB model remains at six barriers, one journal commit,
2,107,904 physical bytes and 119,091 model microseconds. H57's fragmented
60 MiB COPY retains 34,683 initially free 4 KiB clusters, completes 35 capacity
drains, commits 126,010,368 bytes, and replays with zero crosslinks/lost
clusters and exact data. The native filesystem runner completes with exit 0,
including its crash, fsck and mtools oracles, under its existing ASan/UBSan
policy (that runner disables LSan). Save/H57 executions keep leak detection
enabled: their functional assertions complete, followed by a fatal LSan
ptrace diagnostic at process teardown. Leak validation is not claimed.
Exact commands, all nonzero exits, the independent cache timing fixture
failure and remaining checks are in `build/codex/fx-dosperf10-report.md`.

## Amendment 7: bounded diagnostics, cancellation and clean idle work

Research and implementation decision, 2026-10-30. Re-read Microsoft's
[KB 247485](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/247/485.HTM)
and the owner's Windows 98 Resource Kit in place at
`/home/peronslayer/Desktop/CiukiOS/build/rskt/`: `wrkc10_6.htm`,
"VCACHE and CDFS Supplemental Cache", and `wrkc28_5.htm`, "VFAT File System".
The primary sources describe protected-mode read/write caching and distinguish
write-behind from synchronous File-Commit calls. They do not prescribe CiukiOS
gate admission or timeout constants. This amendment retains that write-behind
model and the existing durability protocol.

The lead review's P1 was addressed first: both optional lazy-run diagnostic
snapshots now try the provider gate once. If either sample cannot be taken,
the paired diagnostic is omitted. Request-aware mandatory flush admission
and uncancellable snapshot retirement remain intact. A diagnostic cannot
keep `save_lazy_busy` pinned waiting for another provider operation.

Capacity admission checks shared request status (including cancellation)
before checking the local no-progress and hard-limit timers. Cancellation
therefore retains the shared checker's precedence when both expire together.

Clean idle work is skipped before private FAT writer-turn admission when
the provider gate is free, the journal has no pending sectors or writeback,
there is no failed-flush debt, and the private FAT has neither publication
nor mirror repair pending. The observation has no preemption point under
the existing IRQ guard. Production logical FAT writes bypass the shared dirty
cache (`fat.c:writesec`), so those conditions establish a clean point without
taking the private writer turn. A subsequent write rearms the idle deadline.
Dirty capacity assistance, frozen batches, repair and failed-flush retries
continue through the existing flush path.

`tests/host/dosvm_persistent_test.inc` exercises production capacity/poll
helpers with occupied provider gates before and after flush, cancellation
at the 30-second and ten-minute boundaries (with and without simultaneous
shared expiry), and clean idle work with an occupied private writer turn.
The volume flush fixture also checks that publication, mirror and retry debt
still invoke the FAT boundary even with an empty journal. Real FAT repair,
snapshot overlap and replay remain covered by persistent saves and H57.
Exact commands, outcomes and sandbox limitations are recorded in
`build/codex/fx-dosperf8-report.md`; host results are not hardware evidence.

## Amendment 8: retry amplification and free space

Research, 2026-10-30. Re-read Resource Kit `wrkc10_6.htm` (VCACHE),
`wrkc10_7.htm` (VFAT lazy writes and IFSMGR's INT 21h dispatch), and
Microsoft [KB 247485](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/247/485.HTM).
Write-behind and synchronous explicit commits remain the model.

Upstream [FreeCOM COPY](https://github.com/FDOS/freecom/blob/master/cmd/copy.c)
seeks the destination to the source length and performs a zero-byte write
**before** copying data, then seeks back to zero. Its preferred buffer is
60 KiB. The same sequence exists in the repository's FreeCOM sources.
[RBIL AH=40h](https://www.delorie.com/djgpp/doc/rbinter/id/02/28.html)
requires a zero-byte write to extend/truncate at the current position.
The earlier H57 append-only workload omits that preallocation sequence.
Qualification must include it before changing journal indexing or retry
positions: `fat_truncate` currently relocates the whole file, whereas
ordinary growing writes use bounded, resumable chain extensions.

The preallocation reproduction (12 MiB, production fork/IFS/provider and
fragmented outer FAT32) reaches inner ENOSPC with zero payload bytes written
and a 36,050,944-byte committed journal. Repeated `fat_truncate` attempts
allocate detached replacement chains, then hit the journal hard cap while
initializing their data. Each drain allows another replacement allocation.
This is actual exhaustion caused by retry amplification, not a contiguous
outer extent requirement or a cache reservation leak.

Decision: DOS zero-byte **growth** on a private logical volume uses bounded
metadata-only chain extensions and retains each published size on retry.
Upstream [FreeDOS `dos_extend`](https://github.com/FDOS/kernel/blob/master/kernel/fatfs.c)
explicitly leaves newly allocated sectors uninitialized for DOS compatibility;
the repository's pinned K2043 `fatfs.c` has the same behavior. The new path is
restricted to the DOS VM's logical volume, containing that VM's own base and
profile journal. Native POSIX truncation and host files keep their existing
initialization rules. No uninitialized kernel/host memory is exposed.

An outer ENOSPC retains the old committed frontier and the immutable pending
batch, but is retryable after space is freed. It must not be treated as a
device failure that permanently revokes writes. Device errors still do so.

### Amendment 8 measurements

The new H57 case includes the exact FreeCOM seek/zero-byte-write/rewind and
final zero-byte write, using its preferred 60 KiB transfer size. The outer
FAT32 retains interleaved occupied/free clusters, then extends an owned
fixture file without data I/O to leave exactly **34,683 free 4 KiB clusters**
(142,061,568 bytes). A direct FAT census independently checks the available
space before and after the copy. The private disk and the 8 MiB shared cache
retain the production 512 MiB profile. Costs remain 100 us/ATA command,
33 MB/s transfer, 8 ms/barrier and 1 us/counted metadata operation.

| 60 MiB preallocated COPY | Measured result |
| --- | ---: |
| Payload/replayed file | 62,914,560 bytes |
| Journal frontier | 126,259,200 bytes (2.00684x) |
| Physical writes | 126,879,744 bytes (2.01670x) |
| Capacity drains / commits | 35 / 36 |
| Outer barriers / ATA commands | 252 / 34,806 |
| ATA model time | 9,376,032 us |
| Counted metadata / combined model time | 1,401,530 / 10,777,562 us |
| Longest request / batch model cost | 399,947 / 278,123 us |
| Outer clusters still free | 3,874 |

Replay verifies every file byte and the complete inner FAT ownership census:
no cross-links or lost clusters. This also detects skipped/repeated slices,
position drift and duplicate allocations across retries. Existing 1 MiB
and 4 MiB production IFS cases retain six/eighteen barriers, one/three
commits, 2,107,904/8,424,960 physical bytes and 119,091/429,713 model us.

The real-exhaustion control leaves only 8,192 free outer clusters. The batch
whose allocation exceeds the remaining 286 clusters returns ENOSPC at a
32,445,952-byte frontier; 17,920,000 payload bytes have completed. The pending
batch is retained, without `failed` or `readonly`. Deleting the fixture
filler permits that exact batch to commit in the same session and clears
`full`. Quota exhaustion still refuses new records while reserving the
existing commit/seal space. Device errors still revoke writing. The
unbuffered header/data/marker/barrier interruption matrix now also retries
ENOSPC and validates replay after recovery.
The frozen/active overlap matrix includes ENOSPC at all eleven physical
write/barrier cut points: 44 timeout/cancel/EAGAIN/ENOSPC retries plus 22
lost/torn cuts. Full is set only for the space failure, clears after its
successful retry, and old/new snapshots retain isolated hashes and rows.

The usual COMMAND LFN probes are expected: [RBIL 7147h](https://www.delorie.com/djgpp/doc/rbinter/id/15/32.html)
and the [71xxh interface](https://www.delorie.com/djgpp/doc/rbinter/id/07/32.html)
specify CF=1, AX=7100h for an unsupported service and fallback to the older
API. The diagnostic observer suppresses only this expected answer to 7160h
and 7147h; it leaves guest registers and other errors unchanged. Its host
test covers the suppression and continued reporting of other LFN failures.

Functional results, all nonzero exits and the fresh-fork `wmake` restriction
are recorded in `build/codex/fx-dosperf9-report.md`. A host assertion's
completion is distinct from a clean sanitizer/runner exit. No QEMU or image
timing is inferred from these costs.

## Amendment 6: progress budgets and commit accounting

Research and implementation decision, 2026-10-30. Re-read the owner's
Windows 98 Resource Kit in place: `wrkc10_6.htm`, "VCACHE and CDFS
Supplemental Cache"; `wrkc10_7.htm`, installable file systems; and
`wrkc28_5.htm`, file system architecture. VFAT accepts writes into VCACHE
and writes them later. Microsoft's [KB 247485](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/247/485.HTM)
separately documents normally synchronous File-Commit calls and deferred
write-behind. These sources describe Windows 98's DOS/IFS path; they do not
specify a 30-second or ten-minute timeout. Those are CiukiOS policy from
amendment 6, not a claimed Windows timeout constant.

The write request will use a 30-second no-progress budget, renewed on
accepted native write slices and completed nonempty journal commits. A
separate ten-minute wall-clock ceiling remains fixed for the attempt.
Dedicated durability scopes keep their existing total 30-second budget,
cancellation and device-error handling, also bounded by that ceiling.
Commit progress is a per-store atomic sequence. A retirement hook publishes
the sequence and completion timestamp as one IRQ-protected pair, using a
clock callback explicitly bound to the IFS wall clock. It does not compare
that clock's epoch with scheduler ticks. A late observer uses the completion
time, never its later wake time. Empty polls and failed commits cannot renew it.

The production journal currently regenerates each sector's record header
and hashes the data twice: once for append and again for the commit digest.
Accumulate the digest while emitting the immutable batch, preserving an
ordered hashed prefix and a fallback for nonsequential callback reads.
Retries retain the same payload and marker. Both ordering barriers and the
wire format stay intact; power-cut and replay tests must qualify the change.

### Measurements and regressions

The paired H57 12 MiB / 32 KiB benchmark retains the fragmented outer FAT32
file, production IFS/provider/cache and the existing qemu-t23 host cost
settings: 100 us/ATA command, 33 MB/s transfer, 8 ms/barrier and 1 us per
counted metadata operation. A scratch baseline restores only the old second
hash pass. For a 3,077-sector batch both versions use seven barriers
(56,000 us), 880 commands, 239,179 us of ATA cost and 9,082 us of counted
work. Thus non-barrier ATA costs 183,179 us; the model total is 248,261 us.
Outer metadata includes 7,556 FAT reads, two directory reads and zero
uncached cluster links. The unchanged seven barriers include outer FAT
publication and the two journal ordering barriers; neither can be removed
merely to meet a timing target.

Header generation falls from 6,154 to 3,077. Record hashing falls from
9,255,616 to 6,203,232 bytes (3,008 to 2,016 bytes/sector, excluding the
constant-size marker), a 33.0% reduction. Across eight full batches, median
host thread CPU falls from 81,519 to 59,278.5 us (27.3%). Physical bytes,
commands, barriers and replay content remain the same. This model does not
reproduce six seconds of guest wall time; those six seconds include costs
outside this transport model. New `io_ms` versus total `ms` diagnostics
separate snapshot writeback/retirement from admission/capture and scheduling.

H57's slow-device case charges exactly six seconds to each nonempty batch.
It suppresses supervisor dispatch/PIT delivery, forcing the production
writer-assisted path, then models a 25-second scheduling delay before the
writer resumes. Eight batches complete a 12 MiB open-file COPY. Seven
requests span a six-second drain plus that delay; the longest is 31,258,189
model us, so the former absolute deadline would reject it. Replay verifies
all 12,582,912 bytes, with no cross-links or lost clusters. The stalled-device
case makes the first physical barrier stop for exactly 30,000,000 wall-clock
us and return `ETIMEOUT`: one retryable INT 24h, no short-write success and no
read-only transition.

The persistent-save regression also runs one request through eight real
nonempty commits over 48 seconds, verifies no-progress and empty-poll expiry
at 30 seconds, cancellation and device errors, and the fixed 600-second
ceiling despite continuing commits. It also covers shared controller checks
and an observer first noticing a six-second commit
after another 30 seconds asleep: it expires at 36 seconds, without a renewed
observation-time budget. The callback-order regression covers
reverse, partial and repeated reads plus the missing-prefix fallback. All
existing power-cut, interrupted-mirror, overlap and replay assertions finish,
including 22 lost/torn overlap cuts and 33 timeout/cancel/EAGAIN retries.
H57 retains both 12 MiB mid-file cut/replay checks. Sanitizer and runner exit
statuses are recorded separately in `build/codex/fx-dosperf7-report.md`.

### The two apparently inconsistent records

Read the supplied `5bca5584/serial.log` around lines 626–630 and 812.
`committed_bytes` is the cumulative journal frontier, not bytes written by
that particular lazy invocation. `pending` includes the frozen batch: freeze
does not subtract it; retirement does. It is therefore incorrect to explain
`0->0` as an omitted frozen count. The two snapshots bracket admission,
writer-turn waits, capture and I/O; intervening writes or explicit commits
can change the frontier while both endpoint counts are zero. The old record
cannot attribute its 11.6 seconds to those phases.

The earlier `11->11` invocation advances the frontier from 3,584 to 15,360,
exactly eleven records plus a marker. The next recorded invocation drains
`11->0` in 23 ms and advances to 27,136: it was not stuck. Concurrent next-batch
ownership is expected and the overlap matrices exercise it. The logging
defect is incomplete accounting, addressed by gate-consistent active/frozen
counts, cumulative drained-sector deltas, frontier-byte deltas and `io_ms`.
No evidence justifies discarding that next batch or changing its ownership.

## Amendment 5 investigation

The Resource Kit chapters and Microsoft KB 247485 cited below were re-read
before implementation. They support write-behind with synchronous explicit
commits. Linux's upstream [FAT chain cache](https://raw.githubusercontent.com/torvalds/linux/master/fs/fat/cache.c)
also demonstrates generation-checked file/physical cluster positions and
bounded cached runs; this is a performance reference, not Windows 98 code.

Initial review finds that `vfs_seek` retains its cursor and allocation already
advances `next_free`. H57 previously omitted the VM's optional 64 KiB read
cache. Its production refill merges every journal sector in the block, which
can read older outer-file offsets in a different order than direct sector
reads. Qualification must include that path and fragmented outer FAT32 files
before deciding what chain cache is needed. A provider capacity error must
also unwind the private writer turn before admission waits; no wait inside
the provider may depend on a supervisor that needs that same turn.

### Cause and implementation

The growing cost is reproduced only after enabling the production VM read
cache in H57. Every successful persistent provider write used to invalidate
its entire 128-sector block. The next FAT/directory read refilled the base
block and merged every journal sector in it. On a fragmented outer file,
those older record offsets repeatedly walked from the outer chain's start.
The IFS seek, private write cursor and next-free hint are already preserved;
the measured inner chain walk is zero. No new cluster map is needed to make
the sequential write path independent of file size.

Successful writes now copy the changed sector into the resident VM block,
as the transient provider already does. Errors still invalidate it. This
uses existing resident RAM and does not change journal ownership, C2
publication barriers, snapshot capture, quota, cache sizing or wire format.
H57's outer fixture is FAT32 with 4 KiB clusters and an owned interleaved
file forcing fragmentation. It retains the production 512 MiB profile's
8 MiB filesystem cache and the production VM block-refill/merge path.

The hard-cap path returns `EAGAIN` from `dos_save_write` at 3520 pending
sectors (3584 total minus 64 repair sectors). The provider releases its gate;
`vfs_write` unwinds its private writer turn/reservations; IFS `retry_write`
then enters `dosvm_disk_write_ready`. The regression asserts ownership both
at the rejected provider sector and after unwind. No retained private turn
was found at this admission point in the current source. Progress still
depended entirely on a supervisor which may be delayed in its preceding work.
The waiter now invokes the same production lazy worker after native ownership
has unwound. The IRQ-protected `save_lazy_busy` claim excludes a concurrent
supervisor and preserves an already frozen batch. This removes the dependency
on supervisor dispatch without performing a commit inside a FAT publication.
The exact scheduling interleaving of the reported image remains lead evidence.

### Measurements

The work model charges one microsecond per FAT-entry decode, FAT/directory
read, chain link, provider sector and journal-index lookup, including hot
cache work. Physical ATA commands cost 100 us plus transfer at 33 MB/s;
each flush costs 8000 us. Host thread CPU time is also recorded per write
and per commit. These are host measurements, not T23 or QEMU cycle timings.

| 12 MiB file, write bytes | Before: cost at 64 KiB / 10 MiB (us) | After: cost at 64 KiB / 10 MiB (us) | After: outer links at either offset |
| ---: | ---: | ---: | ---: |
| 512 | 941 / 37454 | 39 / 39 | 0 |
| 32768 | 8784 / 396912 | 424 / 424 | 0 |

For 32768-byte writes, FAT reads remain 96, directory reads 16 and provider
reads 112 at both offsets. Index lookups fall from 5288 to 168; outer walks
fall from 280 / 129656 to zero. Host write CPU at the sampled offsets falls
from approximately 1.75 / 43.7 ms to 0.72 / 0.72 ms. The cost assertion requires
the 10 MiB write to cost at most four times the 64 KiB write, and every
request and every measured batch commit to stay below two model seconds.

| Write bytes | Physical bytes | Barriers / commits | ATA commands | Total work + ATA (us) | Max batch commit (us) |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 512 | 25353216 | 63 / 9 | 6970 | 2427183 | 252218 |
| 2048 | 25353216 | 63 / 9 | 6970 | 2279854 | 252311 |
| 32768 | 25346048 | 56 / 8 | 6954 | 2199880 | 250608 |

Amplification is 2.0143–2.0149x. The original 2.02x bound remains; the FAT16
fixture's 54-barrier bound becomes <=8 per commit for fragmented outer FAT32
with its additional FSInfo publication. Typical 3077-sector commits cost
about 9 ms of counted metadata work and 240 ms of ATA model time, with
roughly 65–68 ms of measured host CPU. These model commits do not reproduce
the reported image's 6–12 s; the lead must remeasure that image path.

Two 6 MiB tests bypass watermark admission until an actual provider hard-cap
rejection occurs inside a FAT write. Each hits/drains the real 3520-sector
cap three times, with zero PIT ticks and zero supervisor runs/notifications.
The writer commits while the DOS request remains active and then retries
the unpublished slice. Worst requests are 287224 us (2 KiB) and 287603 us
(32 KiB); max batch commit is 278123 us (host CPU below 79 ms). All bytes and
FAT ownership are verified after replay. The former no-kick negative control
now succeeds through writer assistance; amendment 4's pre-fix failure below
is retained as historical evidence. Both 12 MiB mid-file cuts also pass:
committed sizes 6279168 and 6291456, with no cross-links or lost clusters.

Paired negative controls use scratch copies of the production disk unit;
neither changes the checked-in source. Restoring only whole-block
invalidation makes both 12 MiB workloads fail the four-times cost assertion.
Removing only writer assistance, with supervisor notifications suppressed,
stops at 1798144 bytes / 3520 pending sectors, raises `1109h` / `ETIMEOUT`
after 30000388 model us, and issues zero ATA commands or barriers. The
control driver asserts these expected failures and exits zero. This proves
the cost and capacity tests detect their respective defects independently.

The persistent-save model retains 6 barriers / 2107904 physical bytes for
1 MiB, and 18 barriers / 8424960 bytes for 4 MiB. Its 12 MiB copies and all
publication, mirror, overlap, retry, quota and allocation-failure matrices
complete their assertions. Suite exit statuses and first failures, including
earlier corrected test assumptions, are in `build/codex/fx-dosperf6-report.md`.

## Amendment 4: prior notification evidence

Research and scheduling review, 2026-10-30.

The owner's Windows 98 Resource Kit, read in place at
`/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc10_6.htm`
("VCACHE and CDFS Supplemental Cache"), describes protected-mode caching
of reads and writes and a dynamically sized cache. Microsoft
[KB 247485](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/247/485.HTM)
distinguishes write-behind caching from the normally synchronous File-Commit
API. These primary sources support background writeback and explicit durable
commits; they do not specify CiukiOS's notification or journal protocol.
Chapter 28, `wrkc28_5.htm` ("File System Architecture"), also describes the
protected-mode IFS and block-I/O path and dynamic caching. This is Windows
98 DOS/IFS behavior, not the Windows NT NTVDM architecture.

The lead's `214404885` capacity kick follows the actual production chain:
`proc_notify()` sets `collect_pending` and starts a blocked supervisor task;
`supervisor_main()` calls `supervisor_poll()` -> `dosvm_client_poll()` ->
`dosvm_disk_poll()` -> `dosvm_disk_poll_one()`. The pending flag is checked
with interrupts disabled before the supervisor blocks, so a notification
before or during that transition is retained. The VM's `file_pause()` calls
`task_sleep_ms(1)`, which blocks that task and schedules another runnable task.

Admission in `dfv2_ifs.request()` calls `write_ready` before dispatch and before
any VFS writer turn or provider gate. `retry_write()` also calls it only after
the native operation has unwound. Neither path holds `save_view_busy`: the
unified adapter sets that flag for mount/unmount, not ordinary IFS requests.
The supervisor can therefore take the private writer turn, repair a complete
FAT publication, freeze under the provider gate, release the turn and gate,
and write back the frozen batch while admission waits. The original bounded
request and snapshot consistency rules remain unchanged.

One correction to the amendment's causal description: in this checkout,
`core/task.c:sched_tick()` calls `dosvm_tick()` from the global PIT top half,
which iterates all started VMs. It does not execute on a VM-specific timer
thread. Idle notification therefore also runs while the VM task sleeps or
halts, independently of guest PIT interrupt delivery. Written-file close and
explicit commit call the storage path directly; neither needs a timer wake.
The capacity kick is still appropriate: capacity admission should not depend
on a future PIT notification. The regression deliberately removes all PIT
notifications to qualify that stronger requirement.

Decision: retain the lead's capacity kick, correct its timer comment, and
add a two-thread H57 regression whose supervisor is dispatched only by
`proc_notify()` while the VM thread is parked in its request pause. Remove
only that kick in a paired negative control using a host linker wrapper.
No journal, public ABI, quota or memory-limit changes are required.

## Two-thread regression

H57 still executes the pinned FreeDOS fork and CIUKIDF.SYS on libx86emu;
INT 21h writes reach the actual redirector/DFV2 IFS, VM provider, journal,
outer FAT/VFS and cache. The cache uses the production 512 MiB profile
(8 MiB initial cache). The ATA cost remains 8 ms per flush, 100 us per
command and 33 MB/s transfer. This is a host model, not image timing.

The new mode keeps the guest on the calling thread and creates a separate
supervisor pthread. At `request.pause`, the VM parks on a condition variable
and the supervisor consumes a pending production `proc_notify()` before
calling the production `dosvm_disk_poll_one()`. With no notification there
is no poll. This models a single CPU's task handoff without allowing unrelated
parallel FAT mutations. Wall time advances without a PIT tick; a counter
asserts that no timer admission function is called. Neither post-request
dispatch nor the guest's synthetic overdue-timer control port wakes this
worker. The supervisor prefix and kernel task wake/block implementation were
reviewed in source, rather than replaced by a second kernel scheduler in H57.

A host-only linker wrapper suppresses `proc_notify()` in the paired negative
control. Since this mode has no PIT calls, this removes exactly the capacity
kick; it does not alter production code, capacity, request budgets or data.
Both controls attempt the same 6 MiB file without an intermediate close.

| DOS write bytes | Kick | Live file bytes | Pending maximum | Supervisor runs | Outer barriers | ATA model us | Longest request us |
| ---: | :---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 2,048 | off | 1,570,816 | 3,073 | 0 | 0 | 0 | 30,000,000 |
| 2,048 | on | 6,291,456 | 3,075 | 4 | 30 | 666,979 | 155,777 |
| 32,768 | off | 1,572,864 | 3,077 | 0 | 0 | 0 | 30,000,000 |
| 32,768 | on | 6,291,456 | 3,079 | 3 | 24 | 618,133 | 156,891 |

With the kick suppressed, each case asserts exactly one failed IFS write
and one critical error, `1109h` / `VFS_ETIMEOUT`, pressure at
`SAVE_BUFFER_HIGH=3072`, zero ATA commands and zero supervisor notifications.
The original commit frontier stays at 1,024 bytes. This is an expected guest
failure used as the regression's negative control. With the kick enabled,
every request completes below 2 s, close/replay gives all 6 MiB, the complete
directory/chain census finds no cross-links or lost clusters, both FAT copies
agree, the volume remains writable and every payload byte is verified.

The existing five growing-file cases also complete their assertions: 12 MiB
with 512 B, 2 KiB and 32 KiB writes, and two mid-file power cuts. The latter
replay committed sizes 6,279,168 and 6,291,456 with consistent FATs and data.
Existing persistent-save publication, mirror and overlap power-cut matrices
remain functionally green. Normal dosvm tests also check the lazy idle
deadline and a parked fullscreen VM through the production timer/poll path.

## Verification limits

The file API suite passes, including its i686 compile checks. Persistent
saves, focused H57, DOS identity and normal dosvm complete their functional
assertions but exit nonzero during default LeakSanitizer teardown because
ptrace is unavailable. These are not clean suite passes. Fresh H57 `--deice`
cannot execute Open Watcom (`wmake` receives SIGSYS); matching existing fork
artifacts are checked against all current source hashes and binary hashes
before supplemental performance and De-ICE replays. The independent De-ICE
sequence and seven original-installer cases complete their semantic checks.
No sanitizer setting was weakened and no new fork qualification was issued.

Exact commands, every nonzero result and outstanding lead verification are
recorded in `build/codex/fx-dosperf5-report.md`. No QEMU, systemd scope, OS
image build, staging, commit, merge or diary edit was performed.
