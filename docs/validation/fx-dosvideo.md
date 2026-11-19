# DOS firmware video

Research checked on 2026-11-16 before implementation.

The [VESA VBE 3.0 specification](https://www.sra.uni-hannover.de/Lehre/SS21/V_BSB/doc/vbe3.pdf), functions 00h/01h/02h/06h/08h, defines a terminated firmware mode list, separate banked and linear pitches, and six-bit DAC precision after a mode set. Firmware mode numbers must retain their meaning; a synthetic resolution/depth projection must not hide or rename the physical inventory in full screen. Guest pointers and framebuffer addresses still require translation into VM-owned storage.

[Quake's original DOS video implementation](https://github.com/id-Software/Quake/blob/master/WinQuake/vid_ext.c), VID_InitExtra/VID_ExtraGetModeInfo, enumerates 4F00h/4F01h and maps four MiB with DPMI before selecting a mode. It requires supported indexed colour modes and an LFB for resolutions above 320x200. Keep that pre-mode mapping valid through mode changes.

[Intel SDM volume 3B](https://cdrdv2-public.intel.com/874250/253669-090-sdm-vol-3b.pdf), section 23.2.8.1, permits native V86 I/O through the TSS permission bitmap. Grant only the firmware worker's already claimed VGA/dispi ports during a video call; revoke at exit and reinstall on task switches. Keep PIC/PIT/RTC/input and unrelated devices trapped. This is independent of the DOS guest's more restrictive VGA grant.

The owner's Windows 98 Resource Kit, chapter 25 (wrkc25_1.htm and wrkc25_3.htm), describes MS-DOS virtual machines, automatic video-port monitoring and full-screen game settings; chapter 28 (wrkc28_3.htm) describes VDD ownership and restoration. This is the Windows 9x V86 model, not NTVDM. Interactive VESA requests use the existing full-screen ownership transaction; a retained window has virtual VGA.

The private Warcraft II log does not measure 120 seconds inside INT 10h. The bios-call watermark precedes execution, and its step_ms measures time since the previous watermark. The cited mode-13h call returns 616 ms after bios-call; the first 4101h call returns 940 ms later, including logging/scheduling. Add execution-only elapsed time and trap deltas before attributing remaining hardware latency to firmware or SMI. Do not increase memory limits or firmware deadlines.

The later lead amendment supplies a physical-screen photo: correct indexed pixels occupy approximately 102 of 480 rows, the size of one 64-KiB window at pitch 640. The code establishes the mechanism: dosvm_vbe_bios pinned every hardware-backed VBE call, including the VM-local 4F05h bank selector; its fullscreen_hold flag prevented video_direct from exchanging the window's native PTEs. Software bank metadata advanced, while native A000h stores repeatedly overwrote bank zero. Keep the local bank selector outside the firmware pin. The regression first reproduces the stale-PTE control, then renders twelve complete frames through five actual PTE banks per frame and compares every output pixel. BIOS WinFuncPtr uses the same corrected gateway. The physical firmware's bank register is used only by the banked-only copy transport.

For retained DOS calls, queue bios-call/bios-return evidence instead of synchronously draining both disk logs twice for each query/palette operation. Initial ownership transfer and recovery keep their durable checkpoints. New fullscreen_exec records distinguish submission/execution time and I/O-trap counts from time between display watermarks. Actual cutscene cadence and SMI attribution require lead measurements on the T23; host replay proves the full-frame data path and the absence of per-bank firmware calls.

The [VBE 2.0 specification](https://www.phatcode.net/res/221/files/vbe20.pdf), functions 01h/05h, also permits a packed mode with only a banked window. The loader must collect DOS mode inventory independently of desktop LFB admission. A full-screen DOS banked-only mode can retain its VM buffer and flush through the firmware's writable window, using its reported granularity and size; it must never advertise a physical LFB lease.

Implementation and host evidence are recorded in build/codex/fx-dosvideo-report.md. The desktop mode-setting path remains owned by the fx-vesaddx lane; changes here concern DOS retained full-screen calls and their admission/transport.

## Intro stutter (directive fx-dosvideo of 2026-11-19 09:20)

Evidence read on 2026-11-19 (T23, test build 5aa45cc4, private logs in
`legacy/local/physical/5aa45cc4/`): `wc2-0920.txt` (menu session, which also
contains a first intro playback, VM gen 28728) and `wc2-intro-0936.txt`
(intro, VM gen 101098). In both runs drive D: had no medium
(`[storage] optical ... reason=no_medium`): Warcraft II ran from `C:\GAMES`
on the ATA disk (ICH3-M 8086:248A, UDMA2, `reason=negotiated`), so the CD
path was not exercised by this trial. The optical unit is the secondary
master and bound `dma=0 mode=pio reason=atapi_pio`.

Measured pipeline, per 5 s window during the 640x480/320x200 intro clips:

| Stage | Record | Value |
| --- | --- | --- |
| Data in | `[dosvm] ifs_fast`, `vm_perf_disk` | 22–47 KB/s from C:, one 64 KiB read per window; no read stall, no `vfs_hold` on the VM |
| Frame presentation | `fullscreen_first_frame source=aperture-write`, `vm_perf_video frames=0`, `vm_perf_vga exits=0..1` | full screen: A0000h/LFB mapped to the hardware; no presenter copy, no trapped VGA |
| Mode changes between clips | `[biosvm] fullscreen_exec` | INT 10h 0013h 438–491 ms (552–618 trapped I/O), VBE 4F02h 977–1031 ms (531–615); the VM is parked meanwhile (`cadence ack_max_ms=447..653 parked=446..652`) |
| Sound Blaster | `[vm-audio] cadence`, `irq_delivery` | underruns 0, IRQ latency average 0.58–0.87 ms, maximum 1.2–7.7 ms outside the mode-set parks |
| VM scheduling | `[cpu] top`, `vm_perf_share` | dosvm 80 % of the CPU; off-CPU 0.75–1.05 s (audio renderer 5 %, device work 3 %, desktop 3 %) |
| VM CPU split | `vm_perf_cpu`, `vm_perf_share` | guest 135–145 ‰, monitor 655–704 ‰ |
| Monitor cost | `vm_perf_cost`, `vm_perf_phase` | `pit_pic` 1.07 s (40h read 24 µs, 43h latch 8 µs, ~2 800 latch+read pairs/s); `pm_int` 0.95 s (INT 21h AH=2Ch from PM, ~6 400/s, ~30 µs, all on the ordinary route: 2.3 µs entry, 12.1 µs dispatch, 13.7 µs tail); `pm_flags` 0.89 s (CLI/STI ~26 000/s, 6.9 µs, `pvi enabled=0`); `timer` 0.17 s (76 µs per host tick exit) |

In the menu that follows the clips the PIT polling stops, AH=2Ch continues
(~7 600/s) and the guest share rises to 295–302 ‰. The clip's frame-clock
loop (PIT latch/read plus AH=2Ch plus CLI/STI) is therefore the dominant
cost of playback; the same loop runs at a constant rate in every window, so
these records cannot by themselves separate a starved decoder from a player
that is waiting. `[dosvm] control_fast ... time=0` in every window of both
logs means the fx-claude-dosperf entry route for PM AH=2Ch is still refused
on this image, at a gate that has no lean refusal reason (the lean counters
show only 0.7–2 k refusals per window against ~32 k calls).

### Fix 1: ATAPI bus-master DMA (the CD-streaming class)

Sources:

- [ATA/ATAPI-6 d1410r3a](https://www.read.seas.harvard.edu/~kohler/class/04f-aos/ref/hardware/ATA-d1410r3a.pdf)
  8.16 IDENTIFY PACKET DEVICE (words 0, 49, 53, 80, 88, 93; the DMADIR bit,
  word 62 bit 15, is ATA/ATAPI-7), 8.23 PACKET (Features bit 0 "DMA": the data
  transfer, not the command packet, is by DMA), 8.46 SET FEATURES subcommand
  03h, 9.7 DMA and 9.8 PACKET command protocols (one INTRQ at the end);
  SFF-8038i / Intel "Programming Interface for Bus Master IDE Controller"
  1.0 (PRD table, Start after the command, Interrupt/Active/Error).
- Linux v6.12 libata (read 2026-11-19):
  [libata-scsi.c `atapi_xlat`](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/ata/libata-scsi.c)
  (`tf.feature |= ATAPI_PKT_DMA`, DMADIR when `ATA_DFLAG_DMADIR`, byte count
  loaded as `min(nbytes, 63 * 1024)` because controllers snoop it);
  [libata-core.c `atapi_check_dma`](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/ata/libata-core.c)
  ("Don't allow DMA if it isn't multiple of 16 bytes");
  [libata-sff.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/ata/libata-sff.c)
  (`ata_bmdma_qc_issue`: bus-master setup before the command;
  `atapi_send_cdb`: `bmdma_start` after the CDB; `ata_bmdma_port_intr`: an
  edge without the master's Interrupt bit is idle);
  [include/linux/ata.h `atapi_id_dmadir`](https://raw.githubusercontent.com/torvalds/linux/v6.12/include/linux/ata.h)
  (`ata_id_major_version >= 7 && (id[62] & 0x8000)`); `ata_piix.c` (already
  adapted in `src/kernel/drivers/ata_piix.c`, UDMA timing per drive number).
- Windows 98 Resource Kit (owner's copy, `build/rskt/wrkc26_4.htm`,
  "Optimizing I/O Transfers by Using Direct Memory Access"): DMA for IDE
  CD-ROM drives lowers CPU use, is enabled per drive in Device Manager and
  is the OEM default; `wrkc10_6.htm`: drives must report DMA in their ID data.
  ESDI_506.PDR is the driver behind that check box (V86 DOS VMs reach the
  disc through CDFS/MSCDEX, not NTVDM).

Decision and implementation (`src/kernel/drivers/ata.c`, `ata_chipset.c`):
discovery negotiates the packet unit like an ATA disk on the same function
(`ata_chipset_plan_packet`, Intel PIIX/ICH family only; other families keep
PIO with `reason=atapi_dma_unqualified`), programs the controller, sends
SET FEATURES 03h with nIEN clear and verifies the selected UDMA mode with a
second IDENTIFY PACKET. A refusal (ABRT) or a mode that does not verify
stays PIO without quarantine. READ(10) and READ CD with a length that is a
multiple of 16 bytes go by DMA: PRDs and direction, PACKET with Features
bit 0 (bit 2 for a DMADIR device), CDB by PIO at DRQ/CoD, Start, one
interrupt. The interrupt sequence and the master's Interrupt latch are
taken before the CDB, so a CHECK CONDITION that ends the command before
Start is still this command's end. ERR at the end is CHECK CONDITION:
master stopped, sense by PIO, DMA stays enabled. Every other end follows
the f1-92 rules: with both engines idle the read is repeated once by PIO
and DMA is quarantined for the unit; an issued command that never started
or a busy drive quarantines the channel. DRDY is not required for the
packet idle test (SFF-8020i 5.2) and a 00h packet status is no longer
classified `no_device`. Power resume restores the timing and the mode
with `packet_select`.

Host evidence (`tests/host/atapi_dma_test.inc`): 1–32-block READ(10) by
bounce and direct PRDs, immediate and deferred completion, byte-exact data,
zero data-port words; small packets stay PIO; CHECK CONDITION keeps DMA;
a master error with idle engines (status 50h and 00h) repeats once by PIO;
a drive stuck BSY quarantines the channel within the 30 s medium deadline;
READ CD by DMA; PIIX negotiation (ICH2-M model, UDMA2 without an 80-wire
cable, registers 48h/4Ah), DMADIR, refusal, verify mismatch, missing UDMA,
VIA (unqualified), no bus master. Time bound on a drive model with a 1 ms
media gap between 2 KiB DRQ phases: a 64 KiB READ(10) costs 32 768
data-port words and 31 ms by PIO, 0 words and 1 ms by DMA.

### Fix 2: the silent gates of the PM time fast path are counted

`fast_control` (dosvm.c) now counts a candidate PM service call (INT 21h
AH=2Ch, INT 1Ah AH=00h, INT 33h AX=0003h) that it refuses at a gate with no
lean reason: `[6]` the client hooked the PM vector, `[7]` the instruction
form (prefix, opcode, immediate), `[8]` the frame state at trap entry
(`fast_retired`, frame mode or DPMI inactive). They are printed as
`[dosvm] control_refused vm= gen= window_ms= hooked= form= frame=`.
The fx-claude-dosperf record already noted that the stub-chained form (a
client hook that jumps to the host's default handler) was not implemented;
`hooked` > 0 on the T23 would name that case. Host evidence: the perfdos
suite checks the hooked PM 33h and 21h vectors count once and other
functions never count.

### T23 records to check

- `[ata1] unit=0 kind=atapi ... mode=udma2 bm=... reason=negotiated` (or
  `mode=pio reason=...`) and `[optical] bind ... dma=1 mode=udma2`.
- With the Warcraft II CD in the drive and the game started from D:,
  `[ata1] dma first-completion unit=0 kind=atapi opcode=28`, no
  `dma quarantine`/`dma retry ... kind=atapi`, and `[dosvm] ifs_fast` reads
  from D: during the intro.
- `[dosvm] control_refused` during the intro and the menu: which of
  `hooked`/`form`/`frame` carries the ~6 400 AH=2Ch calls per second.
- `[vm-audio] cadence` and `vm_perf_share` as above, for comparison.

## Round 2 (2026-11-19 13:00–14:00): full-screen stutter records and the timer-read exit

Owner correction (lead notes 09:36–09:39): Warcraft II is installed and runs
from C: through the IFS, not from the CD, so the ATAPI DMA of Fix 1 does not
touch this case. Audio and video stutter together when the game's sound is
on; both T23 logs above were taken with the sound off (`[dos-output]
path=pcm energy=0,0` throughout).

### What the logs say about each suspected delay (5aa45cc4, gen 101098)

The clip itself is a mode 13h full screen: `fullscreen_exec fn=0013`
(lines 2027 and 2142 of `wc2-intro-0936.txt`) starts 22 windows
(n=10..31, 110 s, the length of the intro) with the same pattern, and the
VBE 101h menu follows (`fn=4f02`, n=32..53); after the menu's idle time
the game returns to 13h and the pattern repeats (n=55..). Per 5 s window
of the clip:

| Question | Records | Finding |
| --- | --- | --- |
| IFS reads and declines | `[dosvm] ifs_fast` | 4–5 reads/s, 3–16 KB/s during the clip; 10 declines in the whole session against 7 505 served reads. The ordinary INT 21h 3Fh route (vm_perf_vector `path=int ax=3f00`) costs ~140 µs a call, but only at load time (1 584 calls in the first window). Not a clip-time delay. |
| Timer interrupt delivery | `vm_perf_service pit=1000/5966`, `[vm-audio] cadence_clock`, `irq_delivery`, `[dosvm] clock` | Channel 0 at divisor 5966 (200 Hz): exactly 1 000 periods per window, `irq0_coalesced` constant (2 737) through the clip, `cadence_clock gap_max_ms` 3–9, `irq0_owed_max=2`; the VM clock ran inline in the worker for ~1 100 ticks/s and was signalled to vm-clock ~45 times/s. IRQ 0 reaches the guest at its rate. |
| VM time slices | `[cpu] top`, `[cpu] window_ms`, `vm_perf_share` | `idle_pm=0`: the host was not idle. dosvm 801–823 ‰, audio-refill 50 ‰ (mixing a silent VM source), device-work 33 ‰, desktop 30–40 ‰; `boosts_starvation` 227–243 per 2 s (each at most one tick), `desktop_share` lent turns ≤ 1 ms. Off-CPU 0.75–0.85 s per 5 s; how it is spread (many 1 ms turns or a few long gaps) is not in any record: `vm_perf_sched` below adds it. |
| Sound Blaster refill | `vm_perf_service audio_us`, `irq_delivery` | 34 ms of VM-clock audio work per 5 s; SB IRQ deliveries 11/s (silence keeps DMA running), 46–50 of 54 under 1 ms, at most 1–2 in 5–20 ms per window. No log with the sound on exists yet. |
| Monitor cost | `vm_perf_cost`, `vm_perf_port`, `vm_perf_phase` | 70 % of the CPU: `pit_pic` 1.15 s (port 40h 35 571 exits at 24.1 µs on the lean burst, port 43h 34 877 exits at 8.1 µs at trap entry), `pm_int` 1.02 s (INT 21h AH=2Ch from PM, 34 295 calls on the ordinary route), `pm_flags` 0.97 s (139 266 CLI/STI at 7 µs, already at trap entry). Guest code: 142–145 ‰. |

Common cause of the joint audio/video stutter: with no idle time left, the
guest gets 14 % of the CPU while the monitor spends 70 % on the player's
timer polling (about 7 000 timer reads a second, each an 8254 latch command
and two counter reads, plus an INT 21h AH=2Ch and CLI/STI). The polling
runs at a constant rate, so these records cannot show whether frames come
late; the new records below measure it on the next run. Windows 98 gives a
DOS game foreground and exclusive priority without PIF settings (Resource
Kit ch. 25, wrkc25_3: "foreground and background priorities, exclusive
priority, video memory usage, and video port monitoring" are managed
automatically); whether the off-CPU 15 % here comes as short turns or as
gaps long enough to drop a frame is what `vm_perf_sched` reports.

### Fix 3: the 8254 timer read retires in one trap-entry exit

Before: the latch command `OUT 43h,AL` retired alone at trap entry
(dosvm_trap_fast; 8.1 µs) whenever the next instruction was not a burst
candidate, and the two `IN AL,40h` reads took the ordinary exit and its
lean burst (24.1 µs): two exits and 32.2 µs per timer read.

Now (dosvm.c `pit_run_plan`, `fast_pit_run`): after a PIT access at trap
entry, the run continues at trap entry through further PIT accesses (40h
reads, 43h counter-latch commands: `dosvm_io_hot`'s own admission; a
programming write still takes the ordinary route) and through the
register-only instructions of timer-read code: MOV AL,imm8; MOV AH,AL
(88 C4 / 8A E0); XCHG AH,AL (86 C4 / 86 E0); XOR AL,AL and XOR (E)AX,(E)AX
(OF=CF=SF=0, ZF=PF=1, AF kept: undefined per the Intel SDM vol. 2B XOR
entry); MOV (E)DX,imm; NOP; and the AT I/O-recovery `JMP $+2` (EB 00).
Setup instructions retire only together with a following port cycle, as in
the io_burst rule. Before every further instruction the burst's stop
conditions apply (TF, DR7, return steps, a shadow, a reschedule, the VM
stopping, an IRQ pending with virtual IF set). A run whose first stop is an
instruction the lean burst could continue (another hot port, string I/O)
keeps the previous route. The latched count is frozen until both bytes are
read (Intel 8254 datasheet 231164-005, Counter Latch Command), so the whole
read is device-model work, as a VxD port trap handler serves a trapped
timer port in Windows 98 (Windows 98 Resource Kit ch. 28, "The
Virtualization Driver", wrkc28_3: the VTD virtualizes the timer, and a DOS game's
direct port access is trapped and served by the VxD ("Legacy
Virtualization Drivers", wrkc28_3); each MS-DOS application runs in its own
VM, ch. 28 "Application Support", wrkc28_10).

Host evidence (`tests/host/dosvm_dosvideo2_test.inc`, production monitor
with libcvx as the CPU, 20 timer reads per shape, registers, flags, EIP,
PIT state and V86 instruction counts identical on the reference, lean and
trap-entry routes):

| Shape | Exits ref/lean/entry | Entry route | T23 cost model per read |
| --- | --- | --- | --- |
| PM32 latch, JMP $+2, IN, MOV AH,AL, IN, XCHG | 60/40/20 | 20 trap-entry exits, 40 run cycles | 8.1 µs (before: 40 exits, 32.2 µs) |
| PM32 latch, XOR EAX,EAX, IN, 8A MOV, IN, XCHG | 60/60/20 | 20 | 8.1 µs |
| PM32 latch, IN, 8A MOV AH,AL, IN | 60/40/20 | 20 | 8.1 µs |
| V86 DX forms (MOV DX / OUT DX / IN DX) | 60/20/20 | 20 (before: lean) | 8.1 µs |
| V86 latch, JMP $+2, read pair | 60/40/20 | 20 | 8.1 µs |
| V86 IRQ 0 pending with IF set at the latch | 61/41/22 | the run stops at the latch; same delivery boundary | — |
| PM32 pair followed by IN AL,21h | lean 20, entry 20 | 0 trap-entry exits (lean burst kept) | — |

The cost model takes the T23's measured per-exit costs (window n=15:
43h at trap entry 283 594 µs / 34 877, 40h on the lean burst
856 358 µs / 35 571). Negative control: the same suite on the previous
`dosvm.c` gives entry=40 and 32.2 µs per read and fails. At the clip's
7 000 reads/s the model saves about 0.17 s of every second of CPU, more
than the guest's whole 0.145 s share; the measured gain is for the T23 run.

### New records (full screen only)

Emitted in the 5 s disk window of a VM that held the full screen in that
window, beside the existing `vm_perf_*` rows; that window skips its
all-zero windowed-presenter rows (`vm_perf_video`, `vm_perf_present`,
`vm_perf_presenter`, `vm_perf_tracker`), so the f1-86 four-VM stalled-drain
slot budget (255) is unchanged for windowed VMs and lower in full screen.
Counters are written by IF-clear producers into an active bank; the
reporter detaches it with one store and formats and clears it with IF set
(f3-31: no IF-clear division, clear or copy is added to the report).

- `vm_perf_sched run=min/avg/max/seconds pre=N wait_ms=sum/max
  hist=<1,1-5,5-20,20-50,>=50 ms by=task#id blk=N/max_ms`: the VM worker's
  on-CPU share of each closed one-second bucket (permille), its preemptions
  with the time until it ran again and the task that ran during the longest
  one, and its voluntary blocks (HLT/idle sleep, I/O waits).
- `vm_perf_irqlat irq0=n/avg_us/max_us h0=<0.5,0.5-2,2-5,5-20,>=20 ms
  sb=line:n/avg/max hsb=...`: from the request to the guest's acceptance;
  IRQ 0's request is its 8254 edge (dosvm_pit.c `pit_edge_at`), coalesced
  and held time included; the SB line from its raise.
- `vm_perf_ifs reads= bytes= us= max_us= hist=<0.1,0.1-1,1-5,5-20,>=20 ms
  declined= declined_us=`: the service time of each monitor-served INT 21h
  3Fh and of the declined ones.
- `vm_perf_frames samples= gap_max_ms= updates= frames= int_ms=avg/max
  hist=<50,50-84,84-134,134-250,250-500,>=500 ms`: the display watchdog's
  samples of the aperture (planar/13h: PTE D bits moved into the existing
  full-screen dirty record, as the f3-61 one-second sample does) or of the
  LFB (`dosvm_vbe_flush`'s own result) about every 10 ms; a frame starts at
  a dirty sample after a clean one. A 15 fps Smacker clip shows its
  intervals in 50–84 ms; a stutter shows as 134+ ms intervals; `gap_max_ms`
  shows whether the sampler itself was held off.
- `vm_perf_site port= hits= run= pm|rm=cs:eip bytes=`: the code bytes at the
  window's first PIT access offered to trap entry, the window's such
  accesses, and the PIT cycles the runs retired: the real instruction shape
  of the game's timer read.

### T23 records to check (round 2)

- During the intro (mode 13h): `vm_perf_site run=` about twice `hits=`
  (both reads joined the latch), `vm_perf_port` 0040h near zero and 0043h
  carrying the reads; `vm_perf_share guest_permille` above 145.
- `vm_perf_frames int_ms` near 66 (15 fps) and `hist` empty from 134 ms up;
  otherwise `vm_perf_sched` (long `wait_ms`, its `by=`) and
  `vm_perf_irqlat` (IRQ 0 or SB above 5 ms) for the same window.
- `[dosvm] control_refused` (Fix 2): the gate that keeps AH=2Ch off the
  entry route.
- With the sound on: `vm_perf_irqlat hsb=` and `[vm-audio] cadence` for the
  SB refill, and `vm_perf_frames` in the same windows.
