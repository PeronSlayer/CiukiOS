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
