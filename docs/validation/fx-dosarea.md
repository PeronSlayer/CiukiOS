# DOS area: session start time, protected-mode time polls, LOADHIGH probe

Lane fx-dosarea, 2026-11-19. This is the Windows 95/98 V86 virtual-machine
model, not NTVDM. Evidence comes from the trial machine, build e5b329c1e,
network log `da2b6d17`. The logs are private and were read in place:
`war2-2040.log` and `duke-2105.log`, and for comparison the `5aa45cc4` boot
log.

## 1. Start of a DOS session

### Timeline from the logs

Times are kernel milliseconds from the log records:
`spawn_us`, `window_tick_ms`, the `[mem] ledger ... maximum-vm-created tick=`
record written at `vm_start`, display `fullscreen_step` ticks, and
`fullscreen_first_frame tick=`.

| Stage | Warcraft II (gen 98433) | Duke Nukem 3D (gen 220011) |
| --- | --- | --- |
| Process spawned to window shown | 1.2 s | 1.2 s |
| `vm-create` to `vm_start` (the `disk` stage: base identity, journal selection, journal open) | **80.4 s** (12548.1 to 12628.5) | **7.6 s** (13457.6 to 13465.2) |
| CD-audio probe | under 1 ms (`no_medium`) | under 1 ms |
| DOS boot (CONFIG, CIUKISH, FreeCOM, FDAUTO.BAT incl. `LH SHARE`, DOSREADY, launch) to `fullscreen_request` | 2.4 s | 2.4 s |
| Full-screen switch (firmware INT 10h: VBE 4F02h 682 ms and 394 ms, mode 3 425 ms) | 2.2 s | 1.7 s |
| Game start (DOS/4GW, first mode set, data files) to `fullscreen_first_frame` | 4.5 s | 7.2 s |
| Spawn to first frame | about 91 s | about 20 s |

What the `vm-create` stage shows:

- `vm_perf_cpu n=1` covers it: `ms=79736 guest_us=20` for Warcraft II and
  `ms=7015 guest_us=21` for Duke Nukem 3D. The guest did not run at all.
- Meanwhile `dosbox#140` held 748 permille of the CPU.
- The storage queue issued about 1,230 requests a second
  (`issued` 76228 to 169939 during the Warcraft II create).
- `game_launch ... cached=1 source=session`: the base hash was already
  known, so the cost was not the hash.

The `5aa45cc4` boot separates the cause:

- The first Warcraft II launch of that boot has `n=1 ms=5263`.
- The second launch, after its title journal had been written, has
  `ms=78611`.

### Root cause

`dosvm_disk_open_step` calls `dos_save_store_select(..., retained_base, ...)`.
When the title's current journal exists and has data, `save_is_empty` runs
`save_system_only`. That function is the fx-dukerestore classification of a
journal as "launcher bookkeeping only". It mounts the merged view and the
base, then compares every file in both directions, byte by byte. It reads
each sector with its own `vfs_seek` and a 512-byte `vfs_read`.

The cost differs between the two games:

- **Warcraft II.** The journal held 24 KB of launcher writes (`lazy-run ...
  committed_bytes=24576`). The view therefore equals the base, so the whole
  ~50 MB of files was read about four times.
- **Duke Nukem 3D.** The journal holds saves (`overlay_rows=80`), so the
  comparison stops at the first difference. It still costs 7 s.

The classification has only one purpose: to let an archived journal (`.BAK`)
of another, retained base replace a current journal that holds only
launcher bookkeeping. Without such an archive its answer cannot change the
selection, and it was still computed at every launch.

### Fix

The fix covers the whole class, every title and the desktop DOS Box, in
`src/kernel/vm/dos_save_store.c`, `dos_save_recovery.inc` and `dos_save.c`.

1. **`save_recovery_candidate`.** The classification runs only if a `.BAK`
   exists for the same title and kernel with a different base. Unreadable
   names, headers or searches count as candidates, so the complete path keeps
   its error reporting. The selection result is unchanged in every case. If
   no candidate exists, the current journal is kept whatever the
   classification would say: the "not empty" branch returns it, and the
   "empty" branch finds no `.BAK` and returns it as well.
2. **`recovery_same_storage`.** When the classification does run, a file
   whose metadata already match is byte-compared only if one of these holds:
   - the geometry differs;
   - the cluster chain differs (each link is read through its own volume's
     FAT, so a FAT sector held in the journal is honoured);
   - any sector of its clusters has a journal record (new
     `dos_save_present`, an index lookup).

   Otherwise both views read the same base sectors and equality is certain.
   This follows the FAT model of Microsoft FAT specification 1.03: content is
   addressed through the FAT chain, and metadata live in directory entries.
3. **`recovery_blocks`.** Base sectors not in the journal are read in one
   VFS read per run instead of one per sector. The bytes are identical.
4. **New record.** `[dosvm] game-data select-slow game= ms= result= source=`
   is written when the selection takes 250 ms or more.

### Start budget

These are the limits for a DOS session start on the trial machine:

| Stage | Limit |
| --- | --- |
| `vm-create` to `vm_start` | 1 s |
| DOS boot to `fullscreen_request` | 3 s (2.4 s measured, unchanged) |
| Full-screen switch | firmware time, 1.7–2.2 s measured. Windows 98 also runs the adapter's video BIOS for a full-screen mode set (Resource Kit chapter 28, VDD), so it is not changed here. |

The test in `tests/host/dos/dosarea_start_test.inc` enforces the
`vm-create` limit. A launch-time selection may read at most 256 KiB of
metadata. On the trial model it costs 54 ms: about 2.5 MB/s through the VFS,
derived from the 80 s Warcraft II case.

Host figures: the bytes read from the system disk during one selection, on a
4 MiB base with 2.3 MB of files.

| Case | Before | After |
| --- | --- | --- |
| A: launcher-only journal, no archive (Warcraft II) | 9,618,432 | 130,048 |
| B: launcher-only journal, retained archive | image + 5,126,656 | image + 719,872 |
| C: user bytes changed in place, retained archive | — | user data kept |
| D: saves, no archive (Duke Nukem 3D) | — | 141,312 |

In case B the "image" is the harness's base hash; the kernel uses the
verified stamp instead. Case C checks correctness: same size and timestamps
but different bytes keep the byte comparison, and the current journal wins.

## 2. Protected-mode time polls during video

### What the log shows

The Warcraft II intro, full screen, at about 1 fps. Per 5 s window, n=5:

| Cost | Exits | Monitor time | Cost per exit |
| --- | --- | --- | --- |
| `pm_int`: INT 21h AH=2Ch | 42,493 | 1,264 ms | 29.7 µs |
| `pm_flags`: CLI and STI | 172,483 | 1,153 ms | 6.7 µs |
| `pit_pic` | 44,242 | 644 ms | — |

The window also records:

- Guest share 161 permille and monitor share 690 permille
  (`vm_perf_share`).
- `vm_perf_frames updates=38 frames=19 int_ms=188/330`, which is about
  5 frames per second at that point. In window n=6 it is `int_ms=422/2151`.
- `[dosvm] control_refused hooked=42422 form=0 frame=0` in every window.
- `cause=other` has 1,335 exits. If the client's INT 21h handler chained to
  the host's default handler, the host stub would add one HLT exit per call,
  so it does not chain.

This answers the first question. The client hooked the protected-mode INT 21h
vector, which DOS/4GW does. The poll reaches the client's own handler, and
that handler answers AH=2Ch itself. The single exit per call was the
ordinary route's delivery of the INT to that handler:
`software_int` then `dpmi_pm_interrupt`. Its phases were
2.4/12.3/0/13.2/3.0 µs (`vm_perf_phase cause=pm_int`).

The fx-claude-dosperf entry route served AH=2Ch only for the host's default
handler, so it refused every one of these calls. The PIT latch and read, one
per call (`vm_perf_site ... bytes=e643eb00e44088c4e44086c4`), and two
CLI/STI pairs are the rest of each poll iteration. Each iteration therefore
cost about 80 µs of monitor time against about 19 µs of guest code.

### Does the returned time advance?

Yes. `dosvm_dos_time` derives AH=2Ch from the BIOS tick count, as MS-DOS,
FreeDOS and DOSBox do, so it advances in 5–6 hundredths every 55 ms.
`vm_perf_service pit=1001/5966` shows IRQ 0 delivered at the game's 200 Hz,
and `int 1c`/`bios 08` at 18.2 Hz. Ralf Brown's list states that this
granularity is normal for AH=2Ch. The test in
`tests/host/dosvm_dosarea_test.inc` checks 40 consecutive ticks.

### What Windows 98 does

A protected-mode software interrupt goes to the handler the client installed
with INT 31h 0205h. Only the host's default handler reflects it to the
virtual machine. That is DPMI 0.9, section 4.4.3, which Windows 95/98
implement. Windows 98 has no mechanism that answers a hooked INT 21h without
running the hook. The cost to remove is the host's delivery overhead.

### Fix

The fix is in `src/kernel/vm/dosvm.c` `fast_control` and in
`dpmi_pm_interrupt_fast`, a new function in `dpmi_dispatch.c`.

- For INT 21h, 1Ah and 33h whose PM vector names a live client handler, the
  trap-entry route builds the same IRET frame and jumps to the handler. It
  does this for any function, as `software_int` does, under the existing
  entry obligations (`lean_before`, `lean_after`, `dpmi_frame_check`).
- With virtual IF clear, the plain-CLI proof is carried to the handler entry
  exactly as the ordinary route's `if_recovery_prepare` marks it. A pending
  IRQ, a host-offset vector, a stale handler, a prefix or a failed push
  leaves the frame unchanged for the ordinary route.
- The new counter `control_fast[9]` appears as `hooked=` in
  `[dosvm] control_fast`.

This covers the class: every DOS-extender game that polls the DOS time or
the BIOS ticks through INT 21h AH=2Ch or INT 1Ah AH=00h. If the vector is
the host's own, the fx-claude-dosperf service answers. If the client hooked
it, the call now goes to the hook at trap entry. Reading the tick count at
0040:006Ch costs no exit.

The model is not a host timing. The entry route costs 6.9 µs on the same
trial (`vm_perf_phase pm_flags` 0.8/3.1/0/0.15/2.9) against 30.9 µs on the
ordinary route. At 8,500 calls a second, monitor time falls from about
263 ms to about 59 ms per second.

### Not changed

- **CLI and STI** take about 23 % of the CPU in the clip. `pvi enabled=0`
  is refused with `if_on`, `no_sti` and `recovery`. This is the guarded-PVI
  work: Intel SDM vol. 3, protected-mode virtual interrupts (PVI), with POPF not restoring VIF.
  It needs QEMU and trial evidence and was left to the lead in fx-dosvideo
  rounds 1 and 2.
- **The PIT run** is already one exit per read (fx-dosvideo round 2,
  `run=85631` for `hits=42941`).

## 3. The EXEC of ";=/"

Every game launch in every log has exactly one record
`dos-fail fn=4b00 name=;=/ dos=2 bx=070f psp=10d2`: 19 records in the trial
logs. It comes from FreeCOM 0.85a, `shell/loadhigh.c`, `initialise()`. For
the XMS-swap build, LOADHIGH relocates its transient portion by calling
`exec(";=/","",0)`. The upstream comment says it "will fail, but won't
display an error message". Our FDAUTO.BAT runs `LH C:\SHARE.COM`.

This is upstream behaviour and harmless: one failed path lookup. The fix
classifies it in `dos_file_failure.inc`, as the LFN probes already are. An
EXEC of `;=/` that returns file-not-found no longer appears in `dos-fail` or
uses the record quota. Any other failing EXEC is still recorded.

Other start-time records are guest probes with correct DOS answers:

- `dos-fail fn=3eff/3e90 bx=ffff dos=6` is the game closing handle FFFFh,
  answered "invalid handle".
- `ifs-fail ... WAR2.ETX/DUKE3D.ETX` is a file-not-found probe.

Neither is changed.

## 4. `[win32] syscall-slow name=Service op=512 action=7`

This is refuted as a cause.

- It recurs every 5.0 s from before the launch (start 12542444), with
  `wait=server blocked_ms` about 4.6 s. It is followed each time by the
  desktop broker's `storage-result kind=win32 operation=7`, which is
  `BR_IDLE` in `apps/desktop/win32_storage.inc`.
- It is a blocking wait with a timeout, not CPU work. `w32srv` does not
  appear in `[cpu] top=` while `dosbox#140` holds 748 permille.

## Sources

- Microsoft FAT specification 1.03, FAT and directory structure:
  https://www.pcjs.org/documents/papers/microsoft/MS_FAT_OVERVIEW_103-2000-12-06.pdf
- DPMI 0.9, 4.4.3 Software Interrupts:
  http://www.delorie.com/djgpp/doc/dpmi/ch4.4.3.html. Handlers installed with
  0205h serve PM software interrupts, and the IF state is unchanged except
  for INT 0–7.
- Ralf Brown's Interrupt List, INT 21h AH=2Ch:
  https://www.ctyme.com/intr/rb-2703.htm. It says "the resolution of the
  system clock is about 5/100sec".
- DOSBox Staging `src/dos/dos.cpp`, `case 0x2c`:
  https://github.com/dosbox-staging/dosbox-staging/blob/main/src/dos/dos.cpp.
  It answers through INT 1Ah's BIOS tick count, scaled to hundredths.
- FreeCOM, `shell/loadhigh.c` `initialise()`. The local copy is
  `third_party/freedos/freecom-master`, and upstream is
  https://github.com/FDOS/freecom/blob/master/shell/loadhigh.c.
- Windows 98 Resource Kit, chapter 28 (`build/rskt/wrkc28_3.htm`): VxD/VDD
  virtualisation. Chapter 25 (`wrkc25_3.htm`): MS-DOS game sessions.
