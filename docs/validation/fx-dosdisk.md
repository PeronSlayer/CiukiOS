# fx-dosdisk: DOS VM reads of C: held 50-350 ms each

Directive: `docs/directives/fx-dosdisk.md`. Written on 2026-11-26. No QEMU
was run for this record: every statement about guest behaviour comes from
serial logs of earlier QEMU runs, the code, and host replays of the
production scheduler, block queue and cache. The QEMU runs still owed are at
the end.

## Result in short

1. **The stall is not new since build 7d48c55f.** A Shadow Warrior run of
   build 04876b55 (2026-11-05) has 123 records of the same kind. The directive
   was written on the opposite premise.
2. **Cause, as far as the logs and a host replay establish it.** Each
   controller queue's executor task (`storage-io`) ran at ordinary priority,
   at the level its requester lent. A DOS VM lends 7 or 9; every dispatch of
   one of its disk commands waited among the ready tasks of that level, or
   for the 100 ms starvation dispatch below a busier level. The replay gives
   206 ms for one command of a level-7 requester; the measured median is
   153-194 ms. The storage writer's requests, lent 24, took 2 ms. The QEMU
   runs owed confirm or refute this.
3. **Fix.** The executor is a device-class task (`P_DEVICE`), budgeted like
   the other device services.
4. **A second defect on the same path, new since 7d48c55f.** Since fx-idle43
   (2026-11-13) a stream's queued read-ahead could be left for the storage
   writer's whole 250 ms housekeeping wait. Fixed with a bounded retry. Its
   share of the measured stalls is not established (see "Not established").

## Evidence

Serial logs, all from QEMU `qemu-t23` (`-icount shift=1,sleep=on`, PIIX3
channel in PIO: `[ata0] ... mode=pio reason=piix3_no_udma`):

| Run | Build | DOS VM read holds | Median | Maximum | Total |
| --- | --- | --- | --- | --- | --- |
| `acc-dos-shadowwarrior` 147d7bad, image 5cfff0de | 2357bc180, 2026-11-26 | 55 | 184 ms | 352 ms | 10.2 s |
| `acc-install-quake` 1541faa8, image 5cfff0de | 2357bc180, 2026-11-26 | 75 | 194 ms | 258 ms | 13.4 s |
| `explore-gameplay-shadowwarrior` 5b825df7, image d205d786 | 04876b55, 2026-11-05 | 123 | 153 ms | 369 ms | 24.4 s |
| `acc-dos-duke3d` (acc24 runs) | 4c45edcc, 2026-11-05 | 15 | 163 ms | 510 ms | 2.7 s |

A hold is one record `[storage] vfs_hold drive=C ms=... task=dosvm#N op=read
site=vfs ... scope=file`. At most one record is logged per second, so the
counts are lower bounds. The first two logs are `build/codex/evidence/` of the
lane (SHA-256 05cbcd99... and ef811857...). The other two are kept by the lead
in the main checkout, `build/lead-scratch/sw-img23/serial.log` (SHA-256
4606d5ea68eee0f5...) and `build/lead-scratch/acc24-runs/acc-dos-duke3d/serial.log`
(dfc4fa255e66e332...). No log of build 7d48c55f with a DOS title was found
there.

What the records show:

- **The time is spent asleep, in a device request.** `blocked_ms` is
  within 29 ms of `ms` in all 130 records of image 5cfff0de (median difference 8 ms; `cpu_ms` at most 18) (the split exists since fx-syswait). The hold spans
  the read between `reader_begin` and `reader_end` (`vfs.c` `read_impl`); the
  VM waits there in `blk_request_wait`, polling with its 1 ms pause
  (`dos_file_vm.c` `file_pause`). The scheduler records name only that wait:
  `[sched] inherit from=dosvm#81 to=storage-io#13 ... reason=io`.
- **Size.** On image 5cfff0de a 512-byte read is held 50-64 ms (10
  records) and the other reads 70-352 ms (120 records, 118 of them 125 ms or
  more). A 4-byte read (a one-sector read with its read-ahead run to the end
  of the cluster) is held like a 4 KiB read. On build 04876b55 a 512-byte
  read is held 52-104 ms (43 records) and the others 69-369 ms (80 records).
- **The device itself is fast.** Barriers of up to 8 KiB by the storage
  writer (one or two writes and a flush) take 2 ms (median, 305 and 427
  records; 90th percentile 4 ms) in the same logs. Its requests run the
  executor at level 24: `[sched] inherit from=storage-writer#15
  to=storage-io#13 level=24 reason=io`.
- **Scheduler records.** The VM lends its executor 9 in the Quake log and
  in the 04876b55 log (`inherit from=dosvm#79 to=storage-io#13 level=9
  reason=io`). In the Shadow Warrior log of image 5cfff0de the record carries
  24, with `inherit from=storage-writer#15 to=dosvm#81 level=24 reason=drive
  count=248` in the same period: the storage writer waited for the VM (a
  drive dependency) and its level reached the executor through the VM. The
  other two logs have no such edge and the same holds, so this lending is
  not what bounds them.
- **CPU.** The `[cpu]` windows of the Quake install show 0-13 % idle and
  37-221 starvation dispatches per 2 s (`boosts_starvation=`), those of the
  04876b55 run 0-6 % idle and up to 208; the DOS VM, the DOS box process
  (base 9) and the desktop tasks are the consumers. The two windows of the
  Shadow Warrior run of image 5cfff0de show 31-33 % idle and 13-16
  starvation dispatches. A window is 2 s; none isolates one stall.
- **Not a reader waiting behind a writer.** The VM depends on the storage
  writer for a drive once in those periods (`inherit from=dosvm#81
  to=storage-writer#15 ... reason=drive count=1`); during the Quake install
  it waits for the cache lock held by the writer 33-42 times per period
  (`reason=cache`). The queue records show a depth of 0 or 1 and no timeout
  or backpressure (`[storage] queue name=ata0 depth=0/0/0 ... timeout=0`).

## Cause

`blk_queue_start` created each controller's `storage-io` task with
`P_NORMAL` (base 7). A command needs that task to issue it and again after
the completion interrupt, whose wake is deferred work (`sync.c`
`kwait_wake_irq`, the `device-work` task); a PIO transfer needs it once more
after every 2 KiB burst (`ata.c` `transfer_block`, `task_yield`). Since the
T23 trial 2ca3b0b6 a waiting requester lends the executor its own level
(`blkreq.c` `executor_lend`,
[t23-theme-music-hang-2026-10-25.md](t23-theme-music-hang-2026-10-25.md)).

That donation is worth the requester's level. A DOS VM's task is ordinary
(base 7, or 9 as the foreground): what makes it run first is the scheduler's
focused-VM preference (`task.c` `rq_pop`), which is not a level and is not
lent. While the VM sleeps in its poll, its executor is one ready task among
those the VM had kept off the CPU.

Replay (`tests/host/fs/wait_latency_test.c`: production block queue,
scheduler, `ksync_depend` and kwait; a 5 ms device; one renderer at level 9
that never blocks):

| Requester | Executor | Issue | Service | Requester sees |
| --- | --- | --- | --- | --- |
| DOS VM, level 7, donation on | ordinary (7) | 100 ms | 206 ms | 206 ms |
| native reader, level 9, donation on | ordinary (7) | 10 ms | 21 ms | 31 ms |
| storage writer, level 24, donation on | ordinary (7) | 0 ms | 6 ms | 6 ms |
| DOS VM, level 7 | device class (24) | 0 ms | 6 ms | 6 ms |
| native reader, level 9 | device class (24) | 0 ms | 6 ms | 6 ms |

The first row has the size of the measured holds: two starvation dispatches
for one command. The second is the cost of a level-9 requester beside one
busy task of its own level (one renderer slice per step); below a busier
level (the compositor class at 13, a starvation-dispatched task at 15) it
waits for the starvation dispatch like the first row. Which of the two a
given logged stall was is not established.

## Sources

- Windows 95 DDK, VMM, [Multitasking](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S22ED.HTM)
  (read 2026-11-26): "The VMM often raises the execution priority for a
  virtual machine that needs to service a high-priority device event", "such
  as an interrupt that must be serviced in a timely manner". Service of a
  device event runs above ordinary work. The page gives no boost constants.
- Windows 98 Resource Kit (owner's copy, read in place), chapter 10,
  `wrkc10_7.htm` "File System Management": "The file system driver processes
  requests from applications and initiates low-level I/O requests through the
  I/O Supervisor", and "All these file systems support long file names and
  can use the protected-mode cache (VCACHE) for read-ahead (except CDFS)."
  Chapter 28, `wrkc28_5.htm` "Installable File Systems": "The I/O Supervisor
  ... carries out all control and management tasks for the protected-mode
  file system and block device drivers". The book gives no scheduling
  priorities for disk completion and no read-ahead sizes or timing (as
  already recorded for contract items P31 and P34).
- Contract `docs/design/win98-class-resource-management.md`: R2 "kernel
  device service in the reserved high band", "Device service has explicit
  per-turn deadlines and a proposed aggregate budget of at most 4 ms per
  10 ms"; amendment f1-90 (shared budget, max-min demotion); C3 "IRQ
  completion only records/acknowledges/wakes"; C4 "After two adjacent reads
  propose 16 KiB prefetch, growing on use to at most 64 KiB per stream;
  cancel/decay on seek, close, pressure or competing demand".

## Changes

### Executor in the device class

`src/kernel/fs/blkreq.c`: `blk_queue_start` creates `storage-io` with
`BLK_EXECUTOR_CLASS` (`P_DEVICE`). The executor's CPU is charged to the
shared device budget and it is demoted like any device task that exceeds its
share (f1-90); while demoted it keeps the requester's donation, which is
unchanged. This applies to every controller queue (ATA channels,
usb-storage).

Replay results: the table above, and a CPU-bound device-class executor beside
a level-9 renderer for 1000 ms gets 364 ms, the renderer 636 ms, with 91
budget exhaustions. Negative control: the same replay built with
`-DBLK_EXECUTOR_CLASS=P_NORMAL` fails at the DOS VM case (206 ms).

### Read-ahead owed to a stream bounds the writer's wait

`cache_stream_queue` wakes the storage writer once (`kick_writer`). By the
code (kernel code is not preempted; not measured on a guest), the writer, a
device-class task, runs at the reader's next blocking point, which for a VM
reading 4 KiB at a time (`dos_unified_ifs.c` `rw_transfer`) is the device
wait of the same stream's next read. `cache_prefetch_tick` then finds
`demand_active` and issues nothing; the window stays queued and
`cache_stream_end` does not queue it again. Until fx-idle43 the writer
polled every 10 ms (`cache_writer_wait(c,10)`) and retried. fx-idle43 made
the wait up to 250 ms, shortened for census, quick removal, dirty data and
explicit requests only, so the window stayed queued for that long and the
reads meant to be served by it became the reader's own device commands.

`src/kernel/fs/cache.c`, `cache.h`: `prefetch_owed` is published under the
cache lock when a stream queues a window and after every
`cache_prefetch_tick`; `cache_writer_wait_ms` bounds the wait by
`CACHE_PREFETCH_RETRY_MS` (10 ms, the former poll period) while it is set.
An idle cache keeps the 250 ms housekeeping wait. A window cancelled by a
seek or a close leaves the flag set for at most one writer pass.

Test `tests/host/fs/cache_readahead_wait_test.c` (group
`cache-readahead-wait` of `scripts/test/host_fs_tests.sh`): the deferred
pass, the retry bound, one speculative command for the rest of the window,
cache hits for the following reads, cancel, close, two streams, an explicit
request, dirty debt over the budget. Negative control: built with
`-DDOSDISK_BEFORE` against the cache
sources before the change it fails at the wait after the deferred pass
(250 ms instead of 10 ms).

## Not established

- Which task holds the CPU during a given stall. The logs name the classes
  (DOS box process at 9, starvation-dispatched desktop tasks at 15) and not
  the dispatch order.
- Why a 512-byte read is held about 55 ms and a 4 KiB read about 190 ms on
  image 5cfff0de. The driver sets READ MULTIPLE to the drive's maximum block
  (`ata.c`, IDENTIFY word 47; the value is not logged); if that is 8 sectors
  or more both reads are one block, and the 4 KiB transfer has one more
  executor dispatch (the yield after its first 2 KiB burst). The replay does
  not model that burst.
- How many of the VM's reads the read-ahead served before and after
  fx-idle43. The logs carry no read-ahead counter (`[cache]` appears only in
  the hardware-check page).
- Behaviour on a DMA channel. A DMA command has two executor dispatches and
  no transfer loop; the replay's 31 ms for a level-9 requester and 206 ms for
  a level-7 requester are that case under a busy CPU. No hardware log was
  read for this record, so whether the T23 shows these holds is not known.

## QEMU runs owed (lead)

One canonical build of the integrated tree, then, one QEMU at a time:

1. `scripts/test/acceptance.sh --case acc-dos-shadowwarrior` and
   `scripts/test/acceptance.sh --case acc-install-quake`. What the change
   predicts: the `[storage] vfs_hold ... task=dosvm#N op=read ... scope=file`
   records of 100 ms and more go away (52 and 66 in the image 5cfff0de logs).
   A record that remains is to be read with its neighbours:
   - `[sched] device_overrun task=storage-io` (the budget demoted the
     executor, which then runs at the requester's level as before);
     `[sched] inherit ... to=storage-io ... reason=io` is recorded only in
     that state, since nothing raises a level-24 holder;
   - `[cpu] ... device_pm=` and `device_budget=` against the windows of the
     old logs (50-188 per mille, 1-78 exhaustions per 2 s);
   - `[vm-audio] ... irq_latency_max_us=` and `ack_max_ms=` (193567 and 194 in
     the Shadow Warrior log: the read holds as the guest's sound driver saw
     them);
   - `[dosvm] perf_cost ... vector=fe ... vector_us=` per window.
2. The boot smoke (`make qemu-test-full`) and the first acceptance case, for
   boot-time disk load with the device-class executor.
3. `scripts/test/acceptance.sh --case acc-dos-duke3d` and one DOOM audio
   case: the audio refill has its own budget (f1-90); `[audio] ... underruns=`
   and `audio_refill_overrun` must stay at their values on image 5cfff0de.
