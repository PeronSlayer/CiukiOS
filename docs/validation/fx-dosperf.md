# fx-dosperf amendment 4: capacity notification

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
