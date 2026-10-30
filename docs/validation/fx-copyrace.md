# fx-copyrace: COPY replay investigation

Research reviewed on 2026-10-30 before implementation. The directive names no
external specification directly; the write-behind contract inherited from
fx-dosperf cites Microsoft's [KB 247485](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/247/485.HTM)
and the owner's Windows 98 Resource Kit. The latter was read in place at
`/home/peronslayer/Desktop/CiukiOS/build/rskt/`: `wrkc10_6.htm`,
"VCACHE and CDFS Supplemental Cache", and `wrkc28_5.htm`, "File System
Architecture" / "VFAT File System". These describe protected-mode caching
for reads and writes; KB 247485 distinguishes write-behind from the default
synchronous File-Commit API. They do not specify CiukiOS's journal format
or prove that a particular journal/cache interleaving is safe.

The retained failure completed 35 capacity drains, with zero supervisor
runs, before the byte assertion in `perf_cleanup`. Consequently, concurrent
lazy-worker execution is a hypothesis to test, not an established cause.
The first local replay checked all 62,914,560 bytes and the FAT ownership
audit; its process then failed at LeakSanitizer's sandbox thread inspection.
Leak detection remains enabled.

Decision: retain the existing write-behind, explicit commit, quota, repair
reserve and publication rules. Instrument byte mismatches with the file
offset, expected/actual byte, logical sector and indexed journal record;
exercise scheduling boundaries with repeatable host-only sleeps. A kernel
change requires a demonstrated mechanism and a deterministic regression.
The implementer's report records the exact source states, commands,
stress counts, first failures and outstanding integration requirements.

The completed loaded runs found zero byte/FAT failures in 50 local baseline
copies, 50 copies using the current read-only `fx-lfn2` tree, and 50 final
local copies, with seeds 1–50 and two CPU burners on the same two CPUs at
nice 19. Every copy retained 35 hard-cap drains, 126,259,200 committed journal
bytes, 126,879,744 physical written bytes, 252 barriers and zero supervisor
runs. Every native process returned 1 after complete replay verification,
with LeakSanitizer's fatal thread-inspection diagnostic; these are not
passing leak checks.

The deterministic audit completes with the VM read cache at all 11 stopped
physical write/barrier points. Its additional full-capacity schedule verifies
3,520 frozen sectors plus one newer repair sector, ordinary EAGAIN, cache
invalidation/refill, retirement, retry and replay. Existing assertions remain.
Both schedules pass the unchanged kernel, so neither is a cause-specific
regression for the original defect. A host-fixture declaration was moved
outside the optional guest-CPU block to let the complete dosvm section compile.

The full filesystem suite exits 0 with its existing ASan/UBSan-on,
LSan-off policy. Other required commands were executed, with exact nonzero
exits in `build/codex/fx-copyrace-report.md`: the native snapshot, file-API,
identity and dosvm checks emit completion records, while leak-enabled exits
remain nonzero. Full H57 qualification stops before H61, and the desktop-C
class stops in setup; neither suite is green. The original corruption still
has no reproduced offset/value or established cause. No production fix or
acceptance closure is claimed; the Beta block remains.
