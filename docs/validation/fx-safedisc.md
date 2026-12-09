# fx-safedisc: SafeDisc 2 as Windows 98 runs it (rounds 1–3) and its NT route (round 4), 2026-12-08

Directive: `docs/directives/fx-safedisc.md`. Owner decision 2026-12-08 14:55:
support SafeDisc 2 without bypassing, cracking or patching it; CiukiOS provides
the operating-system services the protection uses on Windows 98, so that the
original disc is verified as Windows 98 verifies it. First title: Grand Theft
Auto III 1.0, SafeDisc 2.51.021 (`docs/validation/fx-gta3.md`).

This record keeps the protection at the level of the operating-system
services it asks for. It does not describe how to defeat it, and contains no
protection code, no game bytes and no Microsoft code or data.

## 1. Sources

| Id | Source | Used for |
| --- | --- | --- |
| RK | Microsoft Windows 98 Resource Kit, chapter 10 "Disks and File Systems", SCSI devices (`build/rskt`, owner's media, `wrkc10_6.htm`): "Windows 98 also includes 16-bit and 32-bit drivers to support Windows-based ASPI clients" | WNASPI32 is a Windows 98 service |
| S1 | Adaptec, *ASPI for Win32 Technical Reference*, 1997-01-02, https://web.archive.org/web/20041126072306/http://www.adaptec.com/pdfs/Aspi32.pdf | SRB layouts, commands, flags, status codes, completion |
| S2 | Windows 95 DDK, "ASPI for Win32", https://techshelps.github.io/MSDN/WIN95DDK/HTML/S2F9F.HTM (S2FA0–S2FB4) | `GetASPI32SupportInfo`, HA_Unique byte 2 bit 1, IOS DCB fields |
| S3 | Adaptec SDK `WNASPI32.H` as copied in CiderPress, https://raw.githubusercontent.com/fadden/ciderpress/master/diskimg/CP_WNASPI32.H | offsets |
| S4 | Wine `include/wnaspi32.h`, `dlls/wnaspi32/wnaspi32.spec`, and `dlls/wnaspi32/winaspi32.c` at wine-5.0, https://github.com/wine-mirror/wine | cross-check; underrun reported as HASTAT_OK |
| S9 | "Sorting out the ASPI driver mess", https://web.ncf.ca/aa571/aspi.htm | Windows 9x ASPI files |
| S10 | Windows 98 SE `WNASPI32.DLL` (sha256 `55b3398b…ff8b`), `APIX.VXD` (sha256 `d98f340a…d571`), `ESDI_506.PDR` from the owner's licensed media, examined locally for behaviour only; nothing extracted is kept or committed | export set, return values, supported commands, addressing |
| MMC | T10 MMC-3 r10g, MMC-2 r11a, SPC-2 r20, SFF-8020i r2.6 (archived t10.org / bswd.com drafts) | command layouts and sense codes |
| E130 | ECMA-130 2nd ed., ECMA-119 | raw sector layout; PVD application-use area |
| RD | rust-dos issues and PRs 346, 364, 367, 380, 391, 419, 747, 748, 757, 889, 996, 2918, 3146, 3323, 3330, 3379, 3399 and `docs/copy-protection.md`, https://github.com/dividebysandwich/rust-dos (issue text and documentation only) | the only detailed public record of SafeDisc 2.05–2.30 on Windows 98 SE, traced on booted Windows 98 SE images |
| W | Wine bugs 219, 30155, 36934, https://bugs.winehq.org | NT driver path; the 9x path differs (36934 c2) |
| LP | L. Pinchart, SafeDisc FAQ in the 2002 wine-devel patch, https://list.winehq.org/hyperkitty/list/wine-devel@list.winehq.org/message/CE5JRNS4YEKJFRID3SUUARUZN5INFGWA/ | NT uses a driver; Windows 9x runs code at ring 0 |
| BOS | SabreTools BinaryObjectScanner `Macrovision.SafeDisc.cs` | file names per version; CLCD16/CLCD32 appear on 9x only |
| SDS | RibShark/SafeDiscShim, https://github.com/RibShark/SafeDiscShim | the NT driver interface exists and is replaceable in user mode (interface level only) |
| MS | MS07-067, CVE-2007-5587 | the NT driver's interface was a privilege-escalation vector |
| MSX | Microsoft MS-DOS CD-ROM Extensions 2.1 specification (`MSCDEX21.DOC`), https://data.phys.ucalgary.ca/sort_by_instrument/other/poca/eu9900/005/IN2000/CDROM/MSCDEX21.DOC | round 2 (F7): "Device drivers should fail all requests to the physical device that require head movement when the device is playing and return the request with this bit [busy] and the error bit set" |
| MMC3 | T10 MMC-3 r10g, https://www.13thmonkey.org/documentation/SCSI/mmc3r10g.pdf, §5.11 PLAY AUDIO(10), §5.19 START STOP UNIT (Power Conditions), §5.26 READ SUB-CHANNEL (Table 219 audio status), §6.1.5 READ CD field sizes | round 2 (F2 transfer bounds, F3, F7) |
| LX | Linux v6.12 `drivers/ata/libata-scsi.c` (`ata_scsi_dma_need_drain`, `atapi_xlat`), `libata-sff.c` (`atapi_pio_bytes` drain of the bytes beyond the buffer), `include/linux/libata.h`, https://github.com/torvalds/linux/tree/v6.12/drivers/ata; CVE-2017-14991 (sg reserve buffer not zeroed) | round 2 (F1, F2): PIO drain instead of a channel reset; zeroed bounce |
| RK31 | Microsoft Windows 98 Resource Kit, chapter 31 "Windows 98 Registry" (`build/rskt/wrkc31_5.htm`): "HKEY_DYN_DATA … The Config Manager subkey, sometimes referred to as the hardware tree, is a record in RAM of the current system configuration … created every time the system starts"; "Enum Subtree in HKEY_LOCAL_MACHINE … device type, assigned drive letter, hardware ID, and device manufacturer" | round 2 (D3) |
| KB | Microsoft KB 250568, "Description of the HKEY_DYN_DATA Registry Key in Windows 95, Windows 98, and Windows 98 Second Edition", https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/250/568.HTM | round 2 (D3): the hardware tree is in RAM, made at every start |
| CLS | Microsoft Learn, "System-Defined Device Setup Classes Available to Vendors", https://learn.microsoft.com/en-us/windows-hardware/drivers/install/system-defined-device-setup-classes-available-to-vendors | round 2 (D3): CDROM `{4d36e965-…}`, HDC `{4d36e96a-…}` |

No public trace of SafeDisc 2.51 (GTA III) on Windows 9x was found. The
evidence covers 2.05.030, 2.10.030 and 2.30.033; 2.51 must be confirmed on the
owner's disc (section 6).

## 2. What a SafeDisc 2 title asks of Windows 98, step by step

| Step | What the protection does | Windows 98 service | CiukiOS state | Source |
| --- | --- | --- | --- | --- |
| 1. Wrapper start | Maps its stub, reads its overlay, extracts `~*.tmp` files to `%TEMP%`, loads them, starts a helper process | PE loader, file, temp, mutex, process APIs | provided (fx-gta3) | W 36934; fx-gta3 §2 |
| 2. Platform | `GetVersionExA` selects the 9x path | KERNEL32 | provided: 4.10.2222, platform 1 | RD 346 |
| 3. Driver/VxD | 2.05–2.30 load no driver and no VxD on 9x; `drvmgt.dll`/`secdrv.sys` are the NT path. `SecDrv04.VxD` is documented only in SafeDisc 3.x/4.x file lists; 2.51 is unverified | none on 9x | `\\.\` opens fail with error 2, as on 98 without the file | LP; W 36934 c2; BOS; research notes |
| 4. Ring-0 entry | Runs part of its own code at CPU privilege level 0, which Windows 9x lets any Win32 process do because its system tables are reachable from ring 3 | the Windows 9x architecture itself | **absent by design** (section 4, D1) | LP; W 36934 c2; RD 367, 748 |
| 5. Services at ring 0 | Calls VMM and VXDLDR services, reads the VxD lists, compares part of VMM's code | VMM, VXDLDR | **absent** (D1, D2) | RD 747, 889, 996 |
| 6. Debugger checks | Kernel-debugger presence tests at ring 0 and device-name opens (`\\.\SICE` and similar) | VMM; CreateFile | device opens fail as on a machine without a debugger; the ring-0 tests belong to D1 | RD 419; fx-gta3 §2 |
| 7. 16-bit helper | 9x-only CLCD16 in `%TEMP%`, reached through KERNEL32 ordinals 35–37 and `QT_Thunk` | KRNL386, WOW32 | ordinals exported; the Win16 subsystem is scheduled after the 1.0 Beta (D4) | BOS; RD 364, 380 |
| 8. Finding the drive | `GetASPI32SupportInfo` (one adapter), INQUIRY `12 00 00 00 38 00` of adapter 0 targets 0–7 with event-notify SRBs (flags 48h) that return SS_PENDING; absent targets answer SS_NO_DEVICE | WNASPI32 → APIX → IOS → ESDI_506 | **provided by this change** (section 3) | RD 391, 757; S10 |
| 9. Drive letter | Walks `HKEY_DYN_DATA\Config Manager\Enum`, follows `HardWareKey` to `HKLM\Enum\SCSI\…` (Class CDROM, `SCSITargetID`, `SCSILUN`, `CurrentDriveLetterAssignment`) and the IDE controller key; without them: "Missing CD-ROM … Err. 1001/1601" | Configuration Manager registry | **provided by round 2** (D3): volatile, read-only keys published by the registry service at each start (section 7.3) | RD 391, 757; RK31; KB |
| 10. Track count | MSCDEX "audio disk info" (INT 2Fh AX=1510h, IOCTL input code 0Ah) through the 16-bit helper | CDFS's MSCDEX interface | DOS VMs only (D4) | RD 757, 3379 |
| 11. Volume signature | READ(10) of LBA 16 (the PVD) twice; looks for its signature in the application-use area; reads `00000001.TMP` | ASPI; file system | **provided**: pass-through and the ISO 9660 mount | RD 757, 3379; E130 |
| 12. Raw reads | READ CD MSF of the first track's pregap (LBA −75…−1, user data); READ CD with all fields (F8h) over the disc | ASPI | **provided**: the drive's own answer is returned unchanged | RD 2918, 3323, 3330 |
| 13. Mastered errors | Sectors mastered unreadable must fail with CHECK CONDITION, MEDIUM ERROR 03/11/05 (a real drive takes 3–6 s each); readable ones must read | ASPI sense data | **provided**: CHECK CONDITION is an answer carrying the drive's sense; the kernel's 30 s medium deadline covers the drive's retries | RD 346, 3146, 3389 |
| 14. Hand-off | VirtualProtect, Read/WriteProcessMemory, deliberate access violations handled through SEH, own import resolution, jump into the decrypted game | KERNEL32, SEH | provided (fx-gta3) | W 36934; RD 391, 889 |

## 3. Implemented: WNASPI32 and the raw CD pass-through

### 3.1 Kernel: `MEDIA_CD_SCSI` (devctl 0x4d29 on `/dev/media`)

- One MMC packet per call to the optical drive of a slot, never retried,
  through the existing ATAPI packet path (`packet_admit`, channel ownership,
  libata-class error handling). A CHECK CONDITION is returned as status 2 with
  the drive's fixed-format sense; the unit is not quarantined (CHECK CONDITION
  is per request in `packet_checked`).
- Allowed opcodes (`atapi_passthrough_allowed`, `src/kernel/drivers/ata.c`):
  TEST UNIT READY, REQUEST SENSE, INQUIRY, READ CAPACITY, READ(10), SEEK,
  READ SUB-CHANNEL, READ TOC/PMA/ATIP, READ HEADER, GET CONFIGURATION, GET
  EVENT STATUS NOTIFICATION, READ DISC/TRACK INFORMATION, MODE SENSE(10),
  READ(12), READ DVD STRUCTURE, READ CD MSF, SET CD SPEED, MECHANISM STATUS,
  READ CD, and START STOP UNIT for spin-up only. Every one is device-to-host or
  carries no data.
- Refused before any packet, logged once per opcode and unit
  (`[optical] scsi slot=… opcode=… stage=refused`): writes, format, MODE
  SELECT, eject/load/stop, PREVENT ALLOW MEDIUM REMOVAL, the analog audio
  transport (owned by `MEDIA_CD_PLAY`/`MEDIA_CD_PAUSE`), the DVD key exchange,
  vendor-specific and every other opcode.
- Caller rule: a live local interactive credential or SYSTEM (Guest
  admitted), the rule of `MEDIA_CD_READ_AUDIO`.
- Data path: a kernel bounce of at most 64 KiB, copied to the caller's checked
  buffer after the channel is released; freed on every path.

### 3.2 Win32: `WNASPI32.DLL` builtin

Behaviour follows Windows 98 SE (S10) where the references disagree:

| Item | Windows 98 SE | CiukiOS |
| --- | --- | --- |
| Exports | `GetASPI32SupportInfo` @1, `SendASPI32Command` @2, `GetASPI32DLLVersion` @4, cdecl; file version 1.0.0.1; no `GetASPI32Buffer`/`FreeASPI32Buffer`/`TranslateASPI32Address` | same |
| Adapter count | read once per process at load; `(SS_COMP<<8)\|n`, or `0xE400` (SS_FAILED_INIT) when there is no adapter (S1 says SS_NO_ADAPTERS) | same; counted on first use |
| Addressing | adapter from the IOS DCB, target = unit on the IDE channel (0 master, 1 slave), LUN 0 | one adapter per IDE channel with an optical drive, in channel order; target = unit; LUN 0. Whether Windows 98 splits two channels into two adapters is unverified; a single CD (the common case and the published traces) is adapter 0 |
| Commands | 0–4 and 6; 5, 7, 8 and above SS_INVALID_CMD; the adapter is checked before the command | same |
| HA inquiry | `ASPI for WIN32  `, identifier from the port driver (`ESDI_506`…), HA_Unique byte 2 = 02h (residual counting), extended inquiry on AA55h | same; 8 targets, 64 KiB maximum transfer |
| Execute, reset | asynchronous: SS_PENDING returned; event-notify SRBs signal the caller's event; posting routines run on a DLL worker thread | SS_PENDING returned after the request completed synchronously; the event is set or the routine called before the call returns (difference K1) |
| Short transfer | APIX may report SS_COMP with HASTAT_DO_DU; residual in SRB_BufLen when enabled | SS_COMP with HASTAT_OK (Wine's answer); residual when enabled (difference K2) |
| Reset | bus device reset through IOS | not sent: the kernel's error handling owns resets; completes SS_COMP and is named once (`aspi-reset-not-sent`) |
| Refused command | (no such case: Windows 98 sends anything) | answered as a drive without the command answers: CHECK CONDITION, ILLEGAL REQUEST 20/00; named once (`aspi-command-refused`, `aspi-data-out-refused`) |

Known differences:

- K1: a posting routine runs on the caller's thread before
  `SendASPI32Command` returns, not later on a worker thread. SafeDisc uses
  event notification, which is unaffected.
- K2: a short transfer reports HASTAT_OK. A program that runs on Windows 98
  with drives returning fewer bytes than asked cannot depend on HASTAT_DO_DU
  there, and SafeDisc's INQUIRY asks 38h bytes of drives that return 36.
- K3: data-out commands are refused (read-only list).

## 4. Design for the remaining services, and risks

Security rule for every item: no Win32 process code runs at CPU ring 0, and
no process gets a kernel interface wider than what it needs.

### D1. The ring-0 step (steps 4–6): decision needed before any code

Windows 9x gives every Win32 process the means to run its own code at ring 0;
the protection depends on it. CiukiOS must not. The options:

1. **An emulated Windows 9x machine inside the opted-in process.** The
   process sees per-process copies of the system structures it inspects and
   of the VMM/VXDLDR services it calls; what it would run at ring 0 runs at
   CPL 3 under kernel supervision, with every privileged or system-state
   instruction trapped and answered from per-process state. Nothing touches
   the real descriptor tables, real ring 0 or hardware.
   - Hard part: a Pentium III has no UMIP, so the instructions that read the
     descriptor-table registers do not trap at CPL 3 and return the real
     values. Answering them per process needs instruction-level handling of
     the protection's code (interpretation of that code region), the scale of
     the V86/DPMI monitor work.
   - Risk: a large, security-critical emulator surface reachable from any
     opted-in process; must be scoped per title, cross-reviewed (V86/DPMI
     class) and fuzzed.
2. **The NT path.** A per-title version answer of Windows NT selects
   `secdrv.sys`'s interface, which a CiukiOS service would answer.
   - This is not "as Windows 98 verifies it": it is how Windows XP verifies
     it, so it needs the owner's confirmation.
   - Risk: that interface was a privilege-escalation vector (MS07-067); a
     CiukiOS service must grant nothing beyond its answers.
3. **Real ring 0 for the process**: rejected (arbitrary kernel access).

Until D1 is decided, the first privileged instruction the protection executes
at CPL 3 raises `STATUS_PRIVILEGED_INSTRUCTION` (0xC0000096;
`src/kernel/proc/win32/context.c:142`, `:160`) where Windows 9x continues, and
the protection reports a debugger or the process faults (as Wine bug 36934
records for 2.05). This happens before any disc access.

### D2. VMM code comparison

Closed in round 4: not needed under path B (owner decision 2026-12-08 21:30,
section 9).

Step 5 compares part of VMM's code with retail Windows 98 SE. Matching it
needs Microsoft's bytes, which CiukiOS cannot ship. Options are an owner
licensing decision: none (the title does not run), or bytes taken at run time
from the owner's own licensed Windows 98 media, never committed.

### D3. Configuration Manager device keys (step 9)

Lead decision of round 2, implemented: section 7.3.

### D4. MSCDEX track count (step 10)

Closed in round 4: not needed under path B (owner decision 2026-12-08 21:30,
section 9).

The request reaches CDFS's MSCDEX interface from a 16-bit DLL through
DPMI 0300h. Providing it needs the Win16 thunk path (KRNL386 through
KERNEL32 35–37 and `QT_Thunk`), which the owner moved after the 1.0 Beta
(2026-10-20), plus an INT 2Fh 15xx answer from the CD's TOC. Sequencing
decision for the lead.

### D5. Contract

Written in round 2: `docs/design/win32-personality-contract.md` N2 amendment
(owner decision 2026-12-08 14:55: SafeDisc 2 supported through the
operating-system services the protection uses, never bypassed, cracked or
patched; the ring-0 path stays the owner's open D1/D2/D4 decision), Q11 in
the questions list and the Q11 row of the review table.

### Risks of what is implemented

| Risk | Assessment |
| --- | --- |
| Raw sector content | The readable sectors of a data disc are already readable through the mounted volume by the same callers; raw headers, EDC/ECC and sub-channel add no user data. |
| Drive state | Only SET CD SPEED and spin-up change drive state (round 2, F3: START STOP UNIT only with byte 4 exactly 01h: Start, no LoEj, Power Conditions 0); eject, lock, stop, power-condition changes, audio transport and mode pages are refused. |
| CD audio | Round 3 (lead decision, as Windows 98): a pass-through command is sent while the drive plays CD audio. A drive that ends the play for it ends it, as on Windows 98 (MMC3 §5.11 leaves this to the drive), and the kernel's play record follows the drive (section 8.2). One session's program can therefore end another session's CD audio by reading the disc, as any Windows 98 process can. Round 2's EBUSY refusal is gone. |
| Cross-session | The caller rule equals CD audio's; a process of a background session could still read the disc in the drive. Same as Windows 98 (any process). |
| Channel occupancy | A read of a mastered-unreadable sector holds the channel for the drive's retries (3–6 s, deadline 30 s). Round 3 (lead decision): no per-process budget, as Windows 98 has none; after each pass-through packet that another task waited for, the fair hand-off lets the queued requests (the system disk's among them) run before the caller's next CD command (section 8.1). On a channel shared with the system disk, a disc check delays the disk by at most one CD command at a time; see the topology note in 7.2. |
| Firmware | Vendor-specific and write-buffer commands never reach the drive. |

## 5. Verification

Host evidence of this round (commands and exit codes in
`build/codex/safedisc-report.md`):

- `ata_test` (all families): `PASS fx-safedisc /dev/media MEDIA_CD_SCSI`:
  the read-only list, CHECK CONDITION 03/11/05 with the LBA and the unit kept
  up, refusal before any packet, record validation, bounce run, no-medium
  sense, transport failure.
- `tests/host/win32/test_wnaspi32.py`: the DLL over a scripted drive model:
  topologies, adapter inquiry, the published disc-check sequence (INQUIRY of
  adapter 0 targets 0–7 with event SRBs, PVD read twice, 75 pregap reads,
  READ CD F8h across a mastered band), completion and error cases; the DLL as
  `builtins.py` builds it (exactly ordinals 1, 2, 4; imports `SetEvent` and
  `w32_diag`; version 1.0.0.1). 16 mutants of the DLL are all detected.
- `tests/host/security/test_devices.py`: a credential without an interactive
  session (and uid 0 inside a session) gets EPERM before `media_cd.c`; Guest
  and SYSTEM reach it. A mutant removing the gate is detected.
- ABI layout, policy census, log schema, API reference.

What the host model shows: the published Windows 98 request sequence of
SafeDisc 2.05–2.30 completes through the real WNASPI32 code with the answers a
Windows 98 caller gets. It does not run GTA III's protection, whose code needs
the ring-0 step (D1) first and is not available to host tests.

## 6. To confirm on the owner's disc

- Whether 2.51 takes the same 9x route (any `\\.\` open, a VxD, ATIP).
- Which GTA III disc carries the PVD signature and `00000001.TMP`.
- The pregap answer the owner's drive gives (the pass-through returns it
  unchanged).
- The exception record of the first privileged instruction (code c0000096,
  EIP in a `~*.tmp` module) and any SafeDisc message box.

## 7. Round 2 (2026-12-08): the review's findings and the lead's decisions

Review: `CiukiOS/build/lead-scratch/safedisc-review.md` (verdict SHIP WITH
FIXES, on round 1 = `44e2660f3`). Commands, exit codes and the mutation
results are in `build/codex/safedisc-report.md` ("Round 2").

### 7.1 Findings F1–F10

| Finding | Fix | Where | Host evidence |
| --- | --- | --- | --- |
| F1 (DMA `done` = capacity) | A pass-through packet always runs by PIO; the kernel's own packets keep DMA. The bounce run is zeroed before the packet (as Linux sg zeroes its reserve buffer, CVE-2017-14991). | `ata.c` `packet_transfer` (`pass \|\|`), `packet_checked`; `media_cd.c` `cd_scsi` | `atapi_dma_test.inc` `test_media_cd_scsi_dma`: READ(10), READ CD 10h and F8h on a DMA unit: no bus-master start, data words = bytes moved / 2, user tail untouched, bounce tail zero, DMA still enabled, no reset |
| F2 (length mismatch → channel reset) | The bytes a drive sends beyond the buffer are read and discarded (`packet_discard`), bounded by the transfer length the CDB itself requests (`atapi_passthrough_transfer`, MMC-3/SPC-2 field per opcode, READ CD per its expected sector type and fields), as Linux drains them (libata-sff `atapi_pio_bytes`); reported as `overrun` in the record. A CDB whose own transfer exceeds 64 KiB is refused before any packet (E2BIG). The DLL answers HASTAT_DO_DU, with SS_COMP when SRB_DIR_IN/OUT is set and SS_ERR otherwise (S10: APIX). | `ata.c` `packet_raw`, `packet_discard`, `atapi_passthrough`; `abi.h` `ciuki_media_cd_scsi.overrun`; `wnaspi32.c` `exec` | the review's probe: INQUIRY of 36 bytes into 16 and into 0, 40 times: before −EIO with one channel reset each; after: success, overrun 20/36, 0 resets, 0 EH failures; an odd split (35); READ(10) of 2 blocks into 2048 |
| F3 (START STOP power conditions) | Allowed only when byte 4 is exactly 01h and byte 1 has no bit other than Immed. | `ata.c` `atapi_passthrough_allowed` | refused: 51h, 31h, 21h, LoEj, reserved bits |
| F4 (REQUEST SENSE swallows UNIT ATTENTION) | A pass-through REQUEST SENSE reads at least the 18 fixed-format bytes; a UNIT ATTENTION or NOT READY it consumes updates the drive's media state as the kernel's own sense handling does (`packet_sense_state`), then the caller gets its own allocation. | `ata.c` `packet_sense_state`, `packet_admit` | UA consumed with allocation 4: generation +1, ATAPI_CHANGED; NO SENSE leaves the state; allocation 18 into 8: overrun 10 |
| F5 (SET CD SPEED deadline) | BBh has ATAPI_MEDIUM_MS. | `ata.c` `atapi_packet_deadline_ms` | deadline check |
| F6 (channel occupancy) | Per-process budget and fair hand-off (7.2). **Round 3: the budget is removed; the hand-off stays (8.1).** | `media_cd.c` `cd_scsi_pace`/`cd_scsi_charge`; `ata.c` `passthrough_handoff`; `process.h` | 12 s packet → 2 s pause; pause ≤ 5 s; debt capped; 30 back-to-back 2 s packets take 105–115 s; 8 s packets each followed by a 5 s pause; hand-off after one sleep, bounded at 50 ms, none without a waiter |
| F7 (CD audio) | Refused while the drive plays (7.4). **Round 3: the refusal is removed; the command is sent (8.2).** | `ata.c` `passthrough_keeps_play`, `passthrough_play_busy`, `packet_admit` | EBUSY with a READ SUB-CHANNEL refresh; the commands that keep play pass; a paused play is busy; a completed play clears the record |
| F8 (spin lock) | The adapter scan runs once at DLL_PROCESS_ATTACH (`WnaspiMain`, `/entry:WnaspiMain@12`); no lock. Windows 98 reads the count at load. | `wnaspi32.c`, `scripts/win32/wnaspi32.py` | scan at attach, no first-use scan |
| F9 (DLL nits) | SRB fields read once into locals; transport failure → HASTAT_COMMAND_TIMEOUT (0Bh); DLL_PROCESS_DETACH closes `/dev/media` (no descriptor per load cycle); residual set on CHECK CONDITION. | `wnaspi32.c` | concurrent rewrite of SRB_BufLen/SenseLen/CDBLen during the call; 4 load/unload cycles = 4 opens, 4 closes |
| F10 (counters) | `passthrough_packets`/`passthrough_checks` removed (written unlocked, read nowhere). | `ata.h` | build |

### 7.2 Channel budget and topology (F6)

Round 3 removed the budget described in this section; the hand-off and the
topology stand (section 8.1).

Each call adds the time its packet held the channel to the process's debt;
the time the process spends without the channel pays it back one ms per ms.
A call that finds more than 10 s (`CIUKI_CD_SCSI_BURST_MS`) owed first sleeps
the excess, at most 5 s per call; the debt is capped at 15 s. Then the call
queues for the channel. After a packet during which another task queued for
the channel, the caller waits until a waiter owns it (at most 50 ms,
`ATAPI_HANDOFF_MS`), because `kmutex_unlock` wakes waiters without handing
the lock over.

Effect:
- An ordinary sequence (INQUIRY, TOC, PVD reads, 75 pregap reads, a few
  mastered-error reads) never waits.
- Back-to-back packets of up to 5 s each get at most half of the channel's
  time once the first 10 s are spent; longer ones (a drive's retries, up to
  30 s) are each followed by a 5 s pause.
- Compatibility cost: Windows 98 has no such limit. A disc check that reads
  many slow mastered-error sectors takes up to twice as long after its
  first 10 s.

Topology:
- The T23's CD-ROM is the secondary master, slot 2 (`docs/design/optical-drive-binding.md:15`, from the T23 log).
- The `qemu-t23` acceptance twin attaches it at the same position (`scripts/test/acceptance.py:1090`); `run.py` uses the secondary slave.
- No machine record puts the CD on the system disk's channel. A desktop with the CD as primary slave would share it; since round 3 the system disk's queued requests run between two CD commands there (8.1).
- The E500's and the desktops' placement is not recorded (`docs/design/hardware-baseline.md`, "Optical drive placement").

### 7.3 Configuration Manager keys (D3)

`apps/w32srv/hardware.inc` (included by `defaults.c`), called from
`wr_load` (`storage.c`) at every start of the registry service.

Source data:
- `wr_cd_probe` reads `/dev/media`'s optical slots (MEDIA_CD_STATE: present, letter).
- It sends one 36-byte INQUIRY per drive through MEDIA_CD_SCSI. The broker is a SYSTEM service; INQUIRY needs no medium and keeps CD audio playing.
- A drive that fails INQUIRY is named `ATAPI` plus its IDENTIFY model (MEDIA_CD_INFO).

Keys (contract table, `win32-personality-contract.md` "Registry"):
- `HKEY_DYN_DATA\Config Manager\Enum\<node>`: `HardWareKey`, `Problem`, `Status`.
- `HKLM\Enum\BIOS\*PNP0600\<0F|10>`: the channel's controller.
- `HKLM\Enum\SCSI\<vendor8><product16><rev1>\BIOS&*PNP0600&<node><target>0`: the CDROM key, with:
  - `SCSITargetID` = the unit (the WNASPI32 target);
  - `SCSILUN` = 0;
  - `CurrentDriveLetterAssignment`;
  - the INQUIRY fields as sent.

Values follow the Windows 98 SE trace that RD PR #391 records. The code is
written independently of rust-dos, which is GPL-2.0.

Volatile and read-only:
- Every key is in hive 3, which no hive file holds. `serialise` and RegSaveKey write only their own hive's keys.
- No caller can change the keys. `walk()` creates nothing below a volatile key, and W32R_SET and W32R_DELETE_VALUE answer 5.
- The secured broker refuses write access.
- W32R_DELETE_KEY of a volatile key, or of a key that holds one (`volatile_subtree`), answers 5 in every mode.
- Existing intermediate keys are reused.
- A persistent key at a drive's own name (an administrator made it) is left alone. That drive is not published, and a `[win32] registry cd-enum skipped` line is logged.

Host evidence: `tests/host/win32/test_registry.py`
`test_fx_safedisc_configuration_manager_keys` (mode `cd-enum`):
- SafeDisc's walk over three drives on two channels finds the target, LUN, letter and controller description of each.
- The exact values are checked.
- Writes are refused in the normal mode, for an administrator and for a Standard user.
- A commit holds none of the keys, and the next start has none.
- The persistent-key conflict case is covered.

Not from Windows:
- Node names: Windows 98 uses CONFIGMG addresses; these are fixed ones.
- `Status` 0000600Ah, which PR #391 also did not take from Windows. SafeDisc reads neither.
- Controller names for channels beyond the secondary (`0F` + channel). Windows 98 enumerates an add-in controller under `PCI\…`.

### 7.4 Deliberate differences from Windows 98 (round 2)

Round 3 removed the CD audio refusal and the budget, accepted the 64 KiB
limit and the transport failure code (section 8).

- **CD audio busy (F7):** while MEDIA_CD_PLAY's play (or pause) is current, a pass-through command other than TEST UNIT READY, REQUEST SENSE, INQUIRY, READ CAPACITY and READ SUB-CHANNEL is refused before any packet: kernel EBUSY, DLL SS_ASPI_IS_BUSY (logged once, `aspi-cd-audio-busy`).
  - Windows 98's APIX sends the command, and MMC-3 §5.11 leaves its effect on play to the drive.
  - The MSCDEX 2.1 driver contract (MSX) fails head-moving requests during play with the busy bit. This keeps one session's CD audio from being ended by another session's program.
  - Impact: a disc check started while another program plays CD audio from that drive fails until the audio stops.
- **Oversized CDB transfer (F2):** a CDB whose own transfer length exceeds 64 KiB is refused (E2BIG → SS_BUFFER_TO_BIG) even when the SRB buffer is smaller. Windows 98 sends it, and the excess is an overrun.
- **Budget (F6):** described in 7.2.
- **Transport failure (F9):** HASTAT_COMMAND_TIMEOUT (0Bh) instead of round 1's HASTAT_SEL_TO (11h, selection timeout: no device), as the review asked. The ASPI headers (S1, S3) also define HASTAT_TIMEOUT (09h). Which value APIX returns for a timed-out ATAPI packet is not established: S10 examined export behaviour only.

## 8. Round 3 (2026-12-08): the lead's decisions on round 2

Directive `docs/directives/fx-safedisc.md`, "Round 3". Commands, exit codes and
the mutation results are in `build/codex/safedisc-report.md` ("R3").

### 8.1 No per-process channel budget; the fair hand-off stays

- Removed: the debt, the 10 s burst, the 5 s pause, the 15 s cap
  (`CIUKI_CD_SCSI_BURST_MS`, `media_cd.c` `cd_scsi_pace`/`cd_scsi_charge`,
  `struct process` `cd_scsi_debt_ms`/`cd_scsi_stamp_ms`, `atapi_clock_ms`,
  `atapi_passthrough.held_ms`), with their tests and mutants. Windows 98 has
  no such limit, and AGENTS.md forbids caps the owner has not approved.
- A command keeps its drive's deadline (READ and READ CD: the medium
  deadline, SET CD SPEED: ATAPI_MEDIUM_MS since round 2).
- Kept: `ata.c` `passthrough_handoff`. After a pass-through packet during
  which another task queued for the IDE channel, the caller waits until a
  waiter owns the channel (at most `ATAPI_HANDOFF_MS`, 50 ms, if the waiter
  never runs), so the queued requests, the system disk's among them, run
  between two CD commands. Without a waiter there is no wait.
- Source: the Windows 98 Resource Kit (RK, chapter 28, `wrkc28_5.htm`) names
  the I/O Supervisor as the layer that "receives requests from VFAT and CDFS
  file systems and loads the drivers for accessing local disk devices and
  drives, including SCSI and IDE", and its port drivers ("Port drivers
  (such as SCSIPORT, ESDI_506, and NEC)", Table 28.3) drive the adapter, so
  the disk's and the CD's requests on one IDE channel meet in IOS and
  ESDI_506 as they meet in CiukiOS's channel mutex. The DDK pages on IOS request
  queueing were not reachable (the Windows 95 DDK index on techshelps.github.io
  answers 404), so the exact order IOS gives two devices' queues is not
  established. The hand-off gives the order the lead asked for: what queued
  during a CD command runs before the next one.

Host evidence (`tests/host/atapi_test.inc` `test_media_cd_scsi`):
- a 12 s command completes on the drive's time and the next command is not
  paused;
- 30 back-to-back commands of 2 s each take 60 s (round 2: 105–115 s);
- a system-disk request queued during each of 8 consecutive CD commands owns
  the channel after that command and before the next one reaches the drive
  (one disk turn between every two CD commands);
- a waiter that never runs holds the caller 50 ms; no waiter, no wait.

### 8.2 CD audio: commands are sent, as on Windows 98

- Removed: the EBUSY refusal while MEDIA_CD_PLAY's play or pause is current
  (`passthrough_play_busy` and the `packet_admit` branch), the kernel's EBUSY
  mapping in `cd_scsi`, and the DLL's SS_ASPI_IS_BUSY answer
  (`aspi-cd-audio-busy`).
- A command is sent while the drive plays. If the drive ends the play for it,
  the play ends (MMC3 §5.11: "All other commands that may effect the
  termination of PLAY or SCAN are implementation specific").
- After a command other than TEST UNIT READY, REQUEST SENSE, INQUIRY, READ
  CAPACITY and READ SUB-CHANNEL, while the kernel's play record is set, the
  kernel asks the drive once (READ SUB-CHANNEL, current position, still
  under the channel owner: `passthrough_play_refresh`). Its record of its
  own PLAY AUDIO MSF (`cd_playing`: MEDIA_CD_TRAY's EBUSY while playing,
  MEDIA_CD_PLAY state) then follows what the drive did. The caller's
  answer, including its own CHECK CONDITION sense, is taken before the query.
- Kept (round 1, CiukiOS user-security rule for a non-administrator caller,
  `docs/design/user-security-kernel.md` MEDIA_CD_SCSI row): eject, stop,
  tray lock, the analog audio transport (play, pause/resume, stop), writes,
  format, MODE SELECT, power conditions, key exchange, vendor and firmware
  commands never reach the drive through the pass-through.

Host evidence: a READ(10) during play reaches the drive and is followed by
one query; INQUIRY, READ CAPACITY, TEST UNIT READY and READ SUB-CHANNEL cost
no query; with a drive that ends play on a head-moving command, SEEK, READ
CD, SET CD SPEED and READ TOC each reach it, the record clears after the
first and no further query follows; a paused play is ended by a READ; a
CHECK CONDITION during play keeps the caller's MEDIUM ERROR sense and still
refreshes the record. DLL: INQUIRY and READ during play complete SS_COMP;
nothing answers SS_ASPI_IS_BUSY.

### 8.3 One transfer limit: the adapter's declared Maximum Transfer Length

- WNASPI32's SC_HA_INQUIRY puts `ASPI_MAX_TRANSFER` in HA_Unique bytes 4–7.
  The Windows 95 DDK (S2, `S2FA3.HTM`, "Host Adapter Inquiry Command") lists
  "Byte 7-4: Maximum Transfer Length"; SS_BUFFER_TO_BIG means "The ASPI
  manager cannot handle the given transfer size" (`S2FA6.HTM`, "Execute SCSI
  I/O Command").
- `ASPI_MAX_TRANSFER` is `CIUKI_CD_SCSI_MAX_BYTES` (65536). `media_cd.c` now
  asserts at compile time that it equals the driver's `ATAPI_MAX_BYTES`. The
  DLL answers SS_BUFFER_TO_BIG for a buffer above it, and for a CDB whose own
  transfer is above it (kernel E2BIG). So the refusal limit is the limit the
  adapter declares.
- The value Windows 98 SE's APIX declares for an ESDI_506 adapter is not
  established from a primary source: the DDK does not say where the field
  comes from, and S10 examined export behaviour only.
- Host evidence: the DLL's HA inquiry reports 65536 = CIUKI_CD_SCSI_MAX_BYTES;
  a READ(10) of exactly 32 blocks into a 64 KiB buffer reaches the drive and
  completes; a 64 KiB + 1 buffer and a 33-block CDB answer SS_BUFFER_TO_BIG
  without a packet. Kernel: a 32-block CDB passes, 33 is E2BIG before the
  bounce run.

### 8.4 Accepted as recorded

- Transport failure: HASTAT_COMMAND_TIMEOUT (0Bh) (7.4).
- The D3 details (7.3): HKDD node names, `Status`, controller names beyond the
  secondary, an administrator's own key at a drive's name.
- D1, D2 and D4 still wait for the owner; no ring-0 code was written.
  (Round 4: D1 decided, path B; D2 and D4 closed as not needed; section 9.)

## 9. Round 4 (2026-12-08): path B, the NT route, and administrators

Directive `docs/directives/fx-safedisc.md`, "Owner decision (2026-12-08 21:30):
path B" and "Round 4". The owner chose the NT route: for SafeDisc-protected
titles CiukiOS answers the protection's NT route through a CiukiOS
`\\.\Secdrv` service, and the original disc is verified as Windows XP verifies
it, never bypassed, cracked or patched. D1 is decided (path B). D2 (Windows 98
VMM bytes) and D4 (Win16 before the beta) are not needed and leave the open
items. Design written 2026-12-08 21:50, before the code of this round.

### 9.1 Sources (round 4)

| Id | Source | Used for |
| --- | --- | --- |
| SDS4 | RibShark/SafeDiscShim, commit `759b1039` (2025-09-29), https://github.com/RibShark/SafeDiscShim: `src/secdrv_ioctl.h`, `src/secdrv_ioctl.cpp`, `src/hooks.cpp`, `src/dllmain.cpp`, `SafeDiscShim.sdb.xml`. GPL-3.0 with an additional permission; read for interface facts only (names, codes, sizes, answer values), no code taken | the `\\.\Secdrv` device names, IOCTL 0xEF002407, the request and answer layouts, the commands and the answers of driver 4.3.86, the unhandled 0xCA002813, `drvmgt.dll`'s `Setup`/`Remove` (100 = success) |
| W30155 | Wine bug 30155, comments 3, 5, 6 (A. Focht, 2012), https://bugs.winehq.org/show_bug.cgi?id=30155 | the NT route traced on SafeDisc 2.05.030: `CreateFileA("\\.\Secdrv")`, `DeviceIoControl` 0xEF002407 with 0x514 bytes in and 0xC18 out, command 0x3E "SECDRV_CMD_SETUP"; `drvmgt.dll` and `secdrv.sys` extracted to `%TEMP%\~ef87a1`; `secdrv.sys` copied to `system32\drivers` after a failed run |
| W36934 | Wine bug 36934 comment 2; bug 219 comments 5, 16 | `GetVersionExA` selects the 9x or the NT path; "set winver to win2k to run safedisc"; "Unknown/unsupported VxD Secdrv" under an NT version |
| MS067 | Microsoft Security Bulletin MS07-067 (2007-12-11) and Advisory 944653 (2007-11-05, rev. 2007-11-07), https://learn.microsoft.com/en-us/security-updates/securitybulletins/2007/ms07-067 | the driver ships with Windows XP and Server 2003; service `Secdrv`; fixed version 4.3.86.0; "the Macrovision driver incorrectly handles configuration parameters"; workaround Start = 4, "Programs that require this driver will not run" |
| RM | Reversemode, Bugtraq 2007-10-18, https://seclists.org/bugtraq/2007/Oct/272 and /282 | the MS07-067 flaw: IOCTL 0xCA002813, METHOD_NEITHER, `rep movs` to addresses taken from the caller's buffers: "you can overwrite any address you wish, even kernel addresses" |
| NTD | Microsoft Learn, ntddscsi.h: `IOCTL_SCSI_PASS_THROUGH`, `IOCTL_SCSI_PASS_THROUGH_DIRECT`, `SCSI_PASS_THROUGH`, `SCSI_PASS_THROUGH_DIRECT`, `IOCTL_SCSI_GET_ADDRESS`, `SCSI_ADDRESS`, https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddscsi/ | layouts, DataIn values, "Applications do not require administrative privileges to send a pass-through request to a device, but they must have read/write access to the device", DataTransferLength and SenseInfoLength updated, Information = bytes returned |
| WINE10 | Wine 10.0 `include/ntddscsi.h` and `dlls/ntdll/unix/cdrom.c`, https://github.com/wine-mirror/wine/tree/wine-10.0 | CTL_CODE values (0x0401/0x0405 METHOD_BUFFERED, FILE_READ_ACCESS \| FILE_WRITE_ACCESS; 0x0406 FILE_ANY_ACCESS); cross-check of the pass-through validation |
| IMAPI | Microsoft Learn, "Providing User Permissions for Media Burning Devices", https://learn.microsoft.com/en-us/windows/win32/imapi/providing-user-permissions-for-media-burning-devices | "in Windows XP and Windows Server 2003 an administrator must grant these device read/write privileges to other user groups": on XP the full SPTI set is the administrators' |
| ACF | Microsoft Learn, "Compatibility fixes for Windows 8, Windows 7, and Windows Vista", https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-10/deployment/compatibility/compatibility-fixes-for-windows-8-windows-7-and-windows-vista | "The version lie fix returns the appropriate operating system version information"; a fix is applied to the application the shim database matches |

No public trace of SafeDisc 2.51's NT route exists; the evidence covers
2.05.030 (W30155) and the driver interface (SDS4). Which CD interface 2.x uses
on NT is not in any source found (W30155, W36934 and bug 219 name none; bug
219 #93, 2011: "Media validation works fine" under Wine, whose CD layer offers
the SCSI pass-through). This is the first thing the owner's trial records
(9.6).

### 9.2 What a SafeDisc 2 title asks of Windows XP, step by step

| Step | What the protection does | Windows XP service | CiukiOS, round 4 | Source |
| --- | --- | --- | --- | --- |
| 1. Wrapper start | as on Windows 98 (section 2, step 1) | PE loader, files, temp, processes | provided (fx-gta3) | W36934 |
| 2. Platform | `GetVersionExA` reports platform 2: the NT route | KERNEL32 | the title's shim entry answers Windows XP 5.1.2600, platform 2, to that process only (9.3.1) | W36934 c2; 219 c16 |
| 3. Driver management | `drvmgt.dll` from `%TEMP%`, export `Setup` (100 = success): makes sure the `Secdrv` service is installed and running; copies `secdrv.sys` to `system32\drivers` when needed | Service Control Manager; on XP the driver is preinstalled (MS067) | the SCM answers for the one preinstalled `Secdrv` service in the title's process (9.3.3); no driver file is written or loaded | SDS4; W30155 c3, c5; MS067 |
| 4. Device | `CreateFileA("\\.\Secdrv")` (SDS4 also accepts `\\.\Global\SecDrv`) | `secdrv.sys` device | a CiukiOS user-mode `\\.\Secdrv` service in the title's process (9.3.2) | W30155 c6; SDS4 |
| 5. Driver requests | `DeviceIoControl` 0xEF002407 (METHOD_NEITHER, FILE_ANY_ACCESS), 0x514 bytes in, 0x610 or 0xC18 out; command 0x3C debug registers, 0x3D interrupt table, 0x3E setup verification, 0x3F–0x43 in later drivers | `secdrv.sys` 4.3.86 (XP after KB944653) | answered as 4.3.86 answers them (9.3.2) | SDS4; W30155 c6 |
| 6. Disc check | READ(10) of the volume descriptor, raw READ CD of the pregap, mastered unreadable sectors (section 2, steps 11–13) through a CD interface; NT has no ASPI layer of its own | cdrom class driver: SCSI pass-through on the CD device | `\\.\X:` and `\\.\CdRomN` with `IOCTL_SCSI_PASS_THROUGH(_DIRECT)` and `IOCTL_SCSI_GET_ADDRESS` onto MEDIA_CD_SCSI with the same rules (9.3.4); WNASPI32 stays available | NTD; WINE10; directive |
| 7. Hand-off | as on Windows 98 | KERNEL32, SEH | provided (fx-gta3) | W36934 |

### 9.3 Design

#### 9.3.1 The version answer: per title, as Windows' application compatibility layer applies a version shim

- One SHIMS.INI entry per title, keyed on the protected executable:
  ```
  [gta3.exe]
  protection=safedisc2
  shims=version@1(xp),secdrv@1
  ```
- `protection=safedisc2` is a new identity key. It matches only when the
  kernel's compatibility attributes of the executable (W32_COMPAT action 3,
  read from the PE headers only) report the SafeDisc 2 wrapper: the section
  table names both `stxt774` and `stxt371`, the signature the loader already
  names (`copy-protection-safedisc2`, fx-gta3). It is a header key (rank 2),
  like Windows' shim database matching an executable by its name and file
  attributes (apphelp `SdbGetFileAttributes`). A `gta3.exe` without the
  wrapper does not match; another protected executable needs its own entry.
- `version@1(xp)` is the existing shim: `GetVersion`, `GetVersionEx` and
  `VerifyVersionInfo` answer Windows XP (5.1.2600, platform 2) in that process
  only, as a "version lie" fix does (ACF). Every other process, and the
  title's child processes, see Windows 98 (no `__COMPAT_LAYER` inheritance).
- `secdrv@1` is a new shim (id 13): the `\\.\Secdrv` service and the SCM's
  `Secdrv` answers exist in that process.

#### 9.3.2 The CiukiOS `\\.\Secdrv` service

- **User mode, in KERNEL32** (`sdk/win32/kernel32/ntdevice.c`). Reasons:
  - every answer of driver 4.3.86 is a constant, a function of the request,
    or the system tick count: nothing needs kernel state or kernel privilege;
  - no kernel code reads or writes a caller's pointer, so the MS07-067 class
    (a kernel handler copying to an address the caller chose, RM) cannot
    exist: a crafted request can at worst make its own process fail;
  - per process by construction: the device exists only in a process whose
    shim set has `secdrv@1`; any other process opening `\\.\Secdrv` gets
    ERROR_FILE_NOT_FOUND (2), as Windows 98 answers a `\\.\` name without a
    VxD (unchanged).
- The handle is a native descriptor of `/dev/null` (CloseHandle,
  DuplicateHandle and inheritance as for the other native handles); it grants
  no access to anything.
- IOCTL 0xEF002407, METHOD_NEITHER, as 4.3.86 answers (SDS4):
  - input exactly 0x514 bytes, output exactly 0x610 or 0xC18 bytes, both
    buffers present; each buffer is checked readable or writable with the
    virtual-memory query before it is touched (an unusable one fails with
    ERROR_NOACCESS, 998, the I/O manager's STATUS_ACCESS_VIOLATION);
  - the output's version fields are 4, 3, 86;
  - command 0x3C (debug registers): extra data 0x400, the DR7 reset value of
    a machine without a debugger; 0x3D (interrupt table): 0x2C8; 0x3E (setup
    verification): 0x5278D11B; 0x3F: 0 when the output is 0xC18 bytes and the
    request's first extra word is at most 0x60; 0x40: 0x56791283 (second
    extra word at most 0x80) or 0x587C1284, output 0xC18 and both words
    non-zero; 0x41: no value, output 0xC18 and the first word's low byte
    non-zero; 0x43: 0 when the first word is 0x98A64100 and the second at
    most 7 and not 4; each with extra-data size 4;
  - after each answered command the first four words of the verification
    data are built from the system tick count as 4.3.86 builds them (SDS4:
    a linear congruential sequence from 0xF367AC7F, multiplier −0xD5ACB1B,
    increment 0x361962E9, words 3, 2, 1, and word 0 the tick XOR the three);
    the tick is CiukiOS's kernel tick from the read-only shared page
    (`CIUKI_W32_SHARED`), where XP's driver uses the kernel tick count;
  - success: TRUE, bytes returned = the output length (SDS4); any failure
    (command 0x42, an unknown command, a size or a condition not met):
    STATUS_UNSUCCESSFUL, ERROR_GEN_FAILURE (31);
  - as SDS4's handler does, the answer is not cleared: the version words are
    written once both sizes are right (also when the command then fails),
    the command's extra-data words and the verification words only on
    success; command 0x41 writes the extra-data size alone; verification
    words 4–255 are never written (checked again against SDS4
    `src/secdrv_ioctl.cpp` on 2026-12-08, after this design was first
    written: SDS4 reads the tick from KUSER_SHARED_DATA at 0x7FFE0320, the
    interrupt tick count, which is what CiukiOS's shared page carries).
- IOCTL 0xCA002813 (the MS07-067 request): nothing is read or copied;
  STATUS_UNSUCCESSFUL (as SDS4), named once in the log
  (`secdrv-ioctl-ca002813`).
- Any other code: STATUS_INVALID_DEVICE_REQUEST, ERROR_INVALID_FUNCTION (1),
  named once (`secdrv-ioctl-unknown`).
- What the answers mean for the protection: "no debugger" (DR7 without an
  enabled breakpoint; the interrupt table answer of an untouched system), as
  XP's driver answers on a machine without a debugger.

#### 9.3.3 The Service Control Manager's `Secdrv` service

- On Windows 98 the SCM entry points fail with ERROR_CALL_NOT_IMPLEMENTED
  (`sdk/win32/advapi32/security.c`). In a `secdrv@1` process they answer for
  one service, `Secdrv`, as a Windows XP with the driver preinstalled and
  started (MS067): kernel driver (type 1), demand start (3), running.
- OpenSCManager gives a handle; OpenService gives one for `Secdrv`
  (case-insensitive) and ERROR_SERVICE_DOES_NOT_EXIST (1060) for any other
  name; QueryServiceStatus reports SERVICE_RUNNING; StartService answers
  ERROR_SERVICE_ALREADY_RUNNING (1056); CreateService of `Secdrv` answers
  ERROR_SERVICE_EXISTS (1073), any other driver service the existing driver
  refusal; ControlService(SERVICE_CONTROL_INTERROGATE) reports running, a
  stop is refused (ERROR_ACCESS_DENIED: the service stays, nothing is
  unloaded); DeleteService ERROR_ACCESS_DENIED; CloseServiceHandle closes.
- No driver file is written or loaded. A copy of `secdrv.sys` into
  `C:\WINDOWS\System32\drivers` keeps the existing driver refusal
  (`W32_REFUSE_DRIVER`).
- Unverified: `drvmgt.dll`'s exact calls and checks (for example a version
  check of an installed `secdrv.sys`). The trial names each SCM call and each
  unimplemented one (9.6).

#### 9.3.4 How the disc check reaches the drive

- **WNASPI32** (round 1) stays: a title that loads it on NT finds it.
- **The NT SCSI pass-through.** In a process whose version answer is NT,
  `CreateFile("\\.\X:")` for an optical drive's letter and
  `CreateFile("\\.\CdRomN")` (the N-th optical drive) open the drive: a
  native descriptor of `/dev/media`, its slot and the access asked for.
  Windows 98 processes keep ERROR_FILE_NOT_FOUND for these names.
- `IOCTL_SCSI_PASS_THROUGH` (0x4D004) and `_DIRECT` (0x4D014):
  - the handle must have been opened with read and write access (the IOCTL's
    FILE_READ_ACCESS \| FILE_WRITE_ACCESS), else ERROR_ACCESS_DENIED (5);
  - the record is checked as Windows and Wine check it: input at least the
    44-byte structure (x86), Length equal to it, CdbLength 1–16, DataIn 0–2,
    a data buffer for a transfer, the data and sense areas inside the
    caller's buffers (and after the structure), DataTransferLength at most
    64 KiB (the adapter's Maximum Transfer Length, as WNASPI32 declares it);
    a failure is ERROR_INVALID_PARAMETER (87); an output shorter than the
    structure is ERROR_INSUFFICIENT_BUFFER (122, Wine's
    STATUS_BUFFER_TOO_SMALL); an unusable buffer (the virtual-memory query)
    is ERROR_NOACCESS (998); DataIn SCSI_IOCTL_DATA_UNSPECIFIED is sent as
    data-in (the drive's own phase decides; a data-out phase then is a
    transport failure);
  - the request's PathId, TargetId and Lun are not used: the handle names the
    drive, as Windows' class driver fills them in;
  - one MEDIA_CD_SCSI call, with the same rules as WNASPI32: the kernel's
    caller rule, the read-only command list for a non-administrator and the
    full set for an administrator (9.3.5); a command the kernel refuses is
    answered as a drive without it answers (CHECK CONDITION, ILLEGAL REQUEST
    20/00);
  - the answer: ScsiStatus 0 or 2, the sense (at most SenseInfoLength bytes)
    and SenseInfoLength set to its length, DataTransferLength set to the bytes
    moved, TRUE; bytes returned: the structure, plus the sense and the data
    placed after it for the buffered form;
  - a transport failure: ERROR_IO_DEVICE (1117).
- `IOCTL_SCSI_GET_ADDRESS` (0x41018): PortNumber = the IDE channel (XP's
  `atapi.sys` presents each channel as a SCSI port), PathId 0, TargetId = the
  unit, Lun 0; Length 8, 8 bytes returned; an output under 8 bytes is
  ERROR_INSUFFICIENT_BUFFER.
- Not provided (named once in the log when a program asks): any other IOCTL
  on the drive handle (`IOCTL_CDROM_RAW_READ`, `IOCTL_CDROM_READ_TOC`,
  `IOCTL_STORAGE_*`) and `ReadFile` of the raw volume. Whether 2.51 uses one
  of them is a trial item.

#### 9.3.5 Administrators: the full pass-through command set

Lead decision 19:10 (directive "Round 4", item 2), as Windows XP's SPTI lets
administrators send any command (IMAPI, NTD):

- MEDIA_CD_SCSI from a caller that `security_storage_admin` admits (the
  Administrators group, or SYSTEM without a session) sends any CDB: eject and
  load, stop, tray lock, the analog audio transport, writes, format, MODE
  SELECT, vendor and firmware commands.
- The record gains a direction: data-in (or none, the default) or data-out.
  For a command outside the read-only list the transfer bound is the caller's
  buffer: data-in beyond it is drained (within 64 KiB) and reported as
  overrun; a drive that asks for more data-out than the buffer holds, or
  moves data the other way, is a transport failure. Data-out bytes are copied
  into the kernel bounce before the channel is taken; the kernel only reads a
  data-out buffer, so read access is enough for it (a const parameter list),
  and a data-in buffer needs write access.
- A command outside the read-only list gets the medium deadline (30 s, as
  Linux sr gives every packet).
- The kernel's play record follows an administrator's PLAY AUDIO (10), (12)
  and MSF and STOP PLAY/SCAN; an eject is sent while the drive plays, and the
  medium change it causes reaches the media poller as any other.
- Interactive non-administrators (Guest included) keep the read-only list;
  sessions without the interactive flag keep EPERM; nothing else changes.
- WNASPI32 now passes data-out requests to the kernel, which decides by role.

### 9.4 Security model and risks of path B

| Risk | Assessment |
| --- | --- |
| A process sees NT | Only the matched title's own process (9.3.1). The title, and the game after the hand-off, may take other NT-only paths that CiukiOS answers as Windows 98 (for example NT security calls); each unimplemented call is named in the log. |
| `\\.\Secdrv` | No kernel code, no privilege, no memory or port access: the answers are fixed or computed from the request. MS07-067 cannot be reproduced. An unprotected program never sees the device (ERROR_FILE_NOT_FOUND). |
| SCM answers | Fixed answers for one service in one process; nothing is installed, started or unloaded. |
| NT pass-through | No new kernel interface: the same MEDIA_CD_SCSI call, caller rule and command lists as WNASPI32. |
| Administrators' full set | As on Windows XP: an administrator's program can eject a mounted disc under open files, leave the tray locked (until ALLOW or a reset), change the drive's block size with MODE SELECT (the kernel's 2,048-byte reads then fail until the disc is reinserted), end another session's CD audio, write a recordable disc or replace the drive's firmware. The command still runs under the channel owner with a deadline, and a drive that breaks the transfer protocol is reset by the kernel's error handling. |

### 9.5 Host tests planned

- the NT IOCTL sequence of SDS4/W30155 on the CiukiOS service: open, the
  commands 0x3C–0x43 with the 2.x output size and the 0x610 size, the
  verification words, refusals of malformed sizes, unusable buffers, the
  MS07-067 request and unknown codes; close and duplicate;
- regression: without the shim no `\\.\Secdrv`, no SCM answer, no NT device
  namespace and the Windows 98 version; the shim database matches the entry
  only with the SafeDisc signature and the name;
- the NT pass-through over a scripted drive with synthetic sectors: the
  published disc-check requests (INQUIRY, PVD READ(10) twice, 75 pregap READ
  CD, READ CD F8h across mastered unreadable sectors answering MEDIUM ERROR),
  access and record validation, GET_ADDRESS;
- administrators and non-administrators: the kernel's command lists, data-out
  phases and the play record, the device gate for both roles, WNASPI32's
  data-out.

### 9.6 To confirm on the owner's disc (round 4)

The image must carry these sources; the trial needs no build variant and no
setting: the SHIMS.INI entry of 9.3.1 is active.

1. Start `gta3.exe` from the installed copy with the GTA III disc in the
   drive, first as the interactive administrator, then as a standard user.
   Repeat with the other disc (only one carries the signature).
2. Records to collect (serial capture and the Win32 diagnostics log):
   - `[win32] start … exe=…gta3.exe … shims=version@1(xp),secdrv@1`: the
     entry matched (no line with these shims for any other program);
   - `[win32] warning check=copy-protection-safedisc2` (the loader, fx-gta3);
   - the SCM: a `[win32] stub <name>` line names each ADVAPI32 call the
     title makes that CiukiOS does not answer (for example
     `QueryServiceConfigA`);
   - `[win32] warning check=secdrv-open`, `check=secdrv-ioctl-unknown` or
     `check=secdrv-ioctl-ca002813` (kernel32.dll);
   - the CD interface the protection takes: `check=nt-cdrom-open` (the NT
     device namespace), `check=nt-cdrom-ioctl-unsupported` or
     `check=nt-device-read-unsupported` (an interface CiukiOS does not
     provide), the load of `wnaspi32.dll` and its `check=aspi-*` lines;
   - `check=spti-command-refused` with `[optical] scsi slot=… opcode=…
     stage=refused` (a command outside the read-only list from a standard
     user), `[optical] scsi channel=… unit=… opcode=… stage=administrator`
     (the commands outside the list an administrator sent) and
     `check=spti-transport-error`;
   - the outcome: the game's menu, a SafeDisc message box (its text and
     code), or the exception record of a stop (code, EIP, module);
   - the round 5 records of 10.9 (child processes of `gta3.exe`, debug API
     stubs, the `secdrv.sys` copy, the SCM and TimeOutValue answers).
3. Independent of GTA III: any other Win32 program still reports Windows 98
   (`winver`, or a program calling `GetVersionEx`), and `\\.\Secdrv` is not
   found from it.

### 9.7 Implemented (round 4)

- Kernel: MEDIA_CD_SCSI admits an administrator's full command set
  (`media_cd_scsi_devctl`, `src/kernel/drivers/media_cd.c:282`, `cd_scsi`
  at :180; role from `media_dev.c:223`); the record's `direction` byte
  (`abi.h`, `CIUKI_CD_SCSI_DATA_IN`/`_OUT`, the record stays 80 bytes);
  `atapi_passthrough_full` (`src/kernel/drivers/ata.c:1474`) with the
  data-out PIO phase (:793), the medium deadline and the play record
  (:1261–1272) and one `stage=administrator` log line per opcode (:1443).
- WNASPI32 passes data-out requests with the direction byte
  (`sdk/win32/wnaspi32/wnaspi32.c`); the kernel decides by role.
- The `\\.\Secdrv` service and the NT device namespace in KERNEL32
  (`sdk/win32/kernel32/ntdevice.c`): `k32_secdrv_answer` (:171),
  `k32_ntdev_open` (:267), `secdrv_ioctl` (:309), `pass_through` (:335),
  `cdrom_ioctl` (:400); `CreateFileA`, `ReadFile`, `WriteFile`,
  `DeviceIoControl`, `CloseHandle` and `DuplicateHandle` route these handles
  (`sdk/win32/kernel32/files.c:50–95`).
- The SCM's `Secdrv` answers in ADVAPI32 (`sdk/win32/advapi32/security.c`,
  from :246), reading the process's shim set through ntdll's
  `w32_shim_current` (new import of the ADVAPI32 facade,
  `scripts/win32/facades.py`).
- The shim `secdrv` (id 13, `W32_SHIM_COUNT` 14), the identity key
  `protection=safedisc2` (`W32_SHIM_ID_SAFEDISC2`, `sdk/win32/ntdll/shims.c`)
  from the kernel's compatibility attributes (`W32_COMPAT_SAFEDISC2`,
  `src/kernel/proc/win32/imagecache.c`), and the `[gta3.exe]` entry in
  `assets/win32/SHIMS.INI`.
- No new syscall, devctl or message number: MEDIA_CD_SCSI (0x4d29) is the
  round 1 call with the direction byte in its former reserved space.

### 9.8 Verification (round 4, host only)

Host suites only, one at a time, under `nice -n 19` and a 15-minute cap each. Commands and exit codes
are in `build/codex/safedisc-report.md` R4.3, and mutation checks in R4.4.

Passed (all exit 0):
- `ata_test`, every family. The administrators' set, data-out (a read-only buffer is enough), the
  medium deadline, eject during play, and the play record.
- WNASPI32: an administrator's data-out.
- The new `test_ntdevice`:
  - the regression: no `\\.\Secdrv` and no drive names without the shims;
  - the 4.3.86 answers, the verification words, the refusals, MS07-067 and unknown codes;
  - SPTI over a synthetic disc (INQUIRY, the PVD twice, 75 pregap READ CD, the mastered unreadable
    sectors), DATA_UNSPECIFIED, record validation, access, GET_ADDRESS, duplicate and close.
- Shims: the key and the GTA III entry.
- Kernel compatibility attributes.
- Registry: the SCM with and without the shim.
- Security devices (the role passed for each user class) and the policy census.
- ABI layout (5457 checks).
- kernel32, the loader, `w32exports`, named pipes and mailslots, `file_enforcement`.
- `test_storage_namespace`.
- Log schema and API reference current.
- The kernel compile of the touched files and every `ciuki/ata.h` includer, and the SDK compile.

Mutation checks: 21 of 21 KERNEL32 mutants and 9 of 9 kernel mutants killed. Two survivors in the
first runs exposed test gaps, both fixed:
- DATA_UNSPECIFIED was not tested;
- a local variable shadowed `ata_test`'s CHECK counter.

Pre-existing failures, found in this round:
- `files_test.c:1497` (MEDIA_GET_STATE's removable mask) fails identically on the round 3 sources;
- `kernel_loader_main.c` expected 60 builtins; round 1's `wnaspi32.dll` is the 61st, now fixed.

No QEMU, image or hardware evidence.

## 10. Round 5 (2026-12-09): before the merge into the package

Directive "Round 5"; review `safedisc-review2.md` (verdict SHIP, findings
R2-1 to R2-6). Host evidence only; commands and exit codes are in
`build/codex/safedisc-report.md` R5.

### 10.1 Sources (round 5)

| Key | Source | Used for |
| --- | --- | --- |
| LX-SFF | Linux `drivers/ata/libata-sff.c` (torvalds/linux master): `atapi_pio_bytes`, `__atapi_pio_bytes` ("unexpected or too much trailing data"), `ata_sff_data_xfer` ("Transfer trailing byte, if any": one whole word read for an odd byte) | the odd byte and the drain (R2-1) |
| LX-SCSI | Linux `drivers/ata/libata-scsi.c`: `atapi_xlat` ("If the number of bytes to transfer is 2n+1 ... transfer 2n+2 bytes where the last byte is padding"; `if (nbytes & 0x1) nbytes++`), `ata_scsi_dma_need_drain` ("ATAPI commands which transfer variable length data to host might overflow due to application error or hardware bug"; true for `ATAPI_MISC`), `ata_scsi_dev_config` (`sdev->dma_drain_len = ATAPI_MAX_DRAIN`) | R2-1 |
| LX-CORE | Linux `drivers/ata/libata-core.c` `atapi_cmd_type` (READ(10)/(12) `ATAPI_READ`, WRITE(10)/(12)/WRITE AND VERIFY `ATAPI_WRITE`, READ CD/READ CD MSF `ATAPI_READ_CD`, the rest `ATAPI_MISC`); `include/linux/libata.h` `ATAPI_MAX_DRAIN = 16 << 10` | R2-1 |
| MS-SPT | Microsoft Learn, `SCSI_PASS_THROUGH` (ntddscsi.h): TimeOutValue "Indicates the interval in seconds that the request can execute before the port driver considers it timed out. Do not set this value to 0."; no maximum stated. `IOCTL_SCSI_PASS_THROUGH`: STATUS_INVALID_PARAMETER for an improper Length | R2-4 |
| ROS-SPTI | ReactOS `sdk/lib/drivers/sptilib` (2025 reimplementation, not Windows code): `PASSTHROUGH_CMD_TIMEOUT_MIN_SEC 1`, `PASSTHROUGH_CMD_TIMEOUT_MAX_SEC (30 * 60 * 60)`, out-of-range TimeOutValue STATUS_INVALID_PARAMETER; direction flags set only `if (Spt->DataTransferLength != 0)` | R2-4, R2-6 |
| WINE-SPT | Wine `dlls/mountmgr.sys/cdrom.c` (`cmd.timeout = in_pkt->TimeOutValue * 1000`): no clamp, 0 accepted | R2-4 (the other reading) |
| MS-SRB | Microsoft Learn, `SCSI_REQUEST_BLOCK`: "SRB_FLAGS_NO_DATA_TRANSFER Indicates no data transfer with this request"; Microsoft's SPTI sample (`storage/tools/spti/src/spti.c`) sends TEST UNIT READY with `DataIn = SCSI_IOCTL_DATA_IN`, `DataTransferLength = 0` | R2-6 |
| GC-KUSER | Geoff Chappell, "KUSER_SHARED_DATA" (geoffchappell.com, modified 2023-03-02): offset 0x0320 `union { KSYSTEM_TIME volatile TickCount; ULONG64 volatile TickCountQuad; }`, "late 5.1 to 6.0" ("The build of version 5.1 for Windows XP SP2 picks up the new TickCount"); 0x0004 `TickCountMultiplier`; "The kernel always writes the second high part and only then the usual low and high parts" | the TickCount (lead decision 5) |
| RK-B | Windows 98 Resource Kit, Appendix B, "Setup Files Overview", folder tree: `System32` / `Drivers` | the image's `System32\Drivers` |
| OGC-GTA3 | oldgamescracking, "Grand Theft Auto 3" (SafeDisc v2.51.021) and part 2: the runtime is a DLL in the game ("the original name seemed to have been SecServ.dll"); "Then worker.exe is started. More files (SECDRV.SYS and DrvMgt.dll) are created"; "we never left gta3.exe ... and no new process was created" (beside the cleanup worker); no debugger, nanomites or debug events | R2-5 |
| OGC-SH | oldgamescracking, "Stronghold Deluxe" (SafeDisc 2.60.010): "Starting from this version onwards ... an improved anti debugging scheme was used"; "The game.exe creates another process, let's call it debugger.exe ... and passes it's PID to it"; events `ALT_{PID}`/`BLT_{PID}`; it attaches as a debugger and restores or emulates instructions by "altering the thread context"; "Stronghold Crusader" (2.70.030): hooks on CreateProcessA, DebugActiveProcess, ReadProcessMemory, WriteProcessMemory, ContinueDebugEvent, WaitForDebugEvent, GetThreadContext, SetThreadContext | R2-5 |
| W25243 | Wine bug 25243 (SafeDisc 4.81): "it creates a second process by design which acts as debugger to the first one (parent)"; `CreateProcessA("...\Temp\~e5.0001", ..., 0x30)` (no DEBUG_PROCESS), then `DebugActiveProcess`, `WaitForDebugEvent`, `GetThreadContext`, `ReadProcessMemory`, `WriteProcessMemory`, `FlushInstructionCache` | R2-5 |
| W46627 | Wine bug 46627 (NFS Underground 2, SafeDisc 4.00.00x), comment 9: "'~e5.0001' is the SafeDisc debugger (child) process, internal name 'SecServ'" | R2-5 |
| W33275 | Wine bug 33275 (Far Cry, SafeDisc 3.20.022): `~e5.0001` among the embedded files, the earliest version found with that name | R2-5 |
| W27349 | Wine bug 27349 (SafeDisc 2.80/2.90): embedded `~e5d141.tmp`, which FreeFixer lists as "Macrovision Europe Ltd. Cleanup" (Cleanup.exe): the 2.x `~e5d…` file is the cleanup helper | R2-5 |

### 10.2 R2-1: the drain, as Linux drains it

- A listed command may now receive (`atapi_passthrough_drain_bound`,
  `src/kernel/drivers/ata.c:1430`): its own transfer
  (`atapi_passthrough_transfer`) rounded up to even (LX-SCSI's even byte
  count; LX-SFF reads the pad byte with the last word); and, for every
  command but READ(10), READ(12), READ CD and READ CD MSF (LX-CORE's
  `ATAPI_MISC`), at least the caller's buffer plus 16 KiB
  (`ATAPI_PT_DRAIN`, LX-SCSI's `ATAPI_MAX_DRAIN`); never above 64 KiB.
- The bytes beyond the buffer are read and discarded and reported as
  overrun, as since round 2. The block reads keep their exact transfer: more
  data than blocks times the sector size is still a protocol failure.
- REQUEST SENSE keeps the caller's own allocation for `overrun` (the kernel
  asks for the 18 fixed-format bytes itself, round 2 F4).
- The byte count limit loaded for an `ATAPI_MISC` command covers the drain
  (buffer + 16 KiB, at most 0xfffe), so a drive sending its answer in one
  phase does not exceed it.
- The review's probe is a host case: INQUIRY 35 into 35 (the drive sends
  36) and 8 into 8 (36 sent), 40 times each: done 35/8, overrun 1/28, no
  reset and no EH failure. A drive that sends beyond buffer + 16 KiB, or a
  READ(10) with one more phase, still fails (EIO).

### 10.3 R2-2: HKLM\Enum parents are persistent

`hw_path_key` (`apps/w32srv/hardware.inc:117`) makes an absent parent in its
parent's hive: under `HKLM\Enum` (`Enum`, `Enum\BIOS`,
`Enum\BIOS\*PNP0600`, `Enum\SCSI`, `Enum\SCSI\<id>`) ordinary persistent
HKLM keys, as Windows 98's `SYSTEM.DAT` holds them; under HKEY_DYN_DATA
volatile as before. Only the device keys (drive instance, controller, the
Configuration Manager nodes) are volatile and read-only. Programs (no access
control) and administrators create keys under `HKLM\Enum` again; a Standard
user of the secured broker gets HKLM's refusal (5). The persistent parents
are written to the hive (empty) and reused at the next start; the device
keys' values never reach the disk. `registry-contract.md` and the F5 table
of `win32-personality-contract.md` carry the amendment.

### 10.4 R2-4: an administrator's TimeOutValue

- The record gains `timeout_seconds` (`abi.h:3221`; the record grows from
  80 to 84 bytes; all callers are in-tree) and
  `CIUKI_CD_SCSI_TIMEOUT_MAX` = 108 000 (30 hours).
- For an administrator the command's deadline is `timeout_seconds` when it
  is longer than the kernel's own deadline for the command (`packet_admit`,
  `ata.c:1271`); a shorter TimeOutValue never shortens it (it could only turn
  a slow drive's answer into a channel reset). 0 keeps the kernel's deadline
  (WNASPI32 sends 0: an ASPI SRB has no time-out).
- Every other caller keeps the kernel's deadlines (2 s, 10 s, 30 s).
- Above 30 hours the record is EINVAL for every caller, before any packet
  (`media_cd.c:186`; `ata.c:1471`), which `ntdevice.c` answers
  ERROR_INVALID_PARAMETER (ROS-SPTI's rule; MS-SPT states no maximum).
  `ntdevice.c` passes TimeOutValue as given (`ntdevice.c:370`), 0 included:
  MS-SPT says "Do not set this value to 0", ROS-SPTI refuses it and Wine
  accepts it; CiukiOS takes 0 as the kernel's deadline rather than refuse a
  title that sends it.
- The kernel's limits: while an administrator's command runs it owns the
  drive's IDE channel, for at most the TimeOutValue (30 hours); a system disk
  on the same channel waits, as on Windows XP, whose port driver serialises
  the channel. Stop and quiesce still end the wait.

### 10.5 R2-6

- The once-per-opcode log bitmaps (`passthrough_refused`,
  `passthrough_admin`) are updated by `atapi_opcode_once` (`ata.c:1458`), a
  test-and-set in a short irq_save section (this uniprocessor's lock for a
  few instructions). The channel mutex is not used: a refusal must not wait
  behind another task's command.
- An administrator's DATA_OUT record with no buffer is a command without
  data, documented in `abi.h`: Windows XP's SPTI treats DataTransferLength 0
  as no data transfer whatever DataIn says (ROS-SPTI, MS-SRB, Microsoft's
  SPTI sample). A non-administrator's DATA_OUT record stays EPERM.

### 10.6 Lead decisions on round 4

- **Secdrv stop and delete** (`sdk/win32/advapi32/security.c:332`, `:347`):
  in a `secdrv@1` process `ControlService(SERVICE_CONTROL_STOP)` and
  `DeleteService` succeed without doing anything. The stop answers
  SERVICE_STOPPED, and this process's later status queries report
  SERVICE_STOPPED until a StartService, which then succeeds; a second stop or
  an interrogation of the stopped service answers ERROR_SERVICE_NOT_ACTIVE
  (1062), as on XP. Nothing outside the process changes; the service still
  opens after the delete.
- **secdrv.sys** (`src/kernel/proc/win32/files.c:173`): a process whose
  configured shim set holds `secdrv@1` (`w32_process.secdrv`, set once at
  W32_DIAG_CONFIGURE, `diagnostics.c:623`) may create, write, move and delete
  a file named `secdrv.sys` in `C:\WINDOWS\System32\drivers`, in
  `C:\WINDOWS\SYSTEM\DRIVERS` (the same copy as the title computes it from
  GetSystemDirectory, which answers Windows 98's `C:\WINDOWS\SYSTEM`) and
  below `C:\WINDOWS\TEMP` (where the title extracts it first, W30155,
  OGC-GTA3, when TEMP is the Windows 98 default). The file is stored, never
  loaded. Every other driver file, every other folder and every other process
  keep the driver refusal. The image gains Windows 98's empty
  `C:\WINDOWS\SYSTEM32\DRIVERS` (RK-B; `scripts/build_image.py:1616`).
  Risk: a program to which the shim database or its registry override assigns
  `secdrv@1` can store a file of that name there; nothing reads or loads it.
- **KUSER_SHARED_DATA.TickCount** (`abi.h:7601`, `counter.c:44`): the shared
  page carries XP's TickCount at 0x7FFE0320 (GC-KUSER), a KSYSTEM_TIME
  written at every tick with the same value as `tick`, the second high part
  first. The unit is CiukiOS's 1 ms tick; Windows counts clock ticks (about
  15.6 ms) and converts with TickCountMultiplier at offset 4, which CiukiOS
  does not have (`tick` is there). KERNEL32's `\\.\Secdrv` now takes its
  verification tick from this field (`ntdevice.c:66`), so the title reading
  0x7FFE0320 sees the same count.

### 10.7 R2-5: does SafeDisc 2.51 start a debugger child?

- **The public analysis of GTA III 1.0 (SafeDisc 2.51.021) shows no debugger
  child** (OGC-GTA3). The 2.51 runtime is a DLL loaded into `gta3.exe`
  (SecServ.dll); the only extra process is a cleanup worker; SECDRV.SYS and
  DrvMgt.dll are extracted to the temporary folder. No nanomites, debug
  events or debug API appear in either part.
- The self-debugging child is first documented in SafeDisc **2.60.010**
  (OGC-SH: a `~f….tmp` "debugger.exe" given the game's PID, an
  `ALT_{PID}`/`BLT_{PID}` event handshake, attach as a debugger, restore or
  emulate instructions through the thread context), then 2.70.030 (OGC-SH),
  and as `~e5.0001` ("SecServ") from **3.20** (W33275) to 4.x (W25243,
  W46627). In 2.80/2.90 the `~e5d….tmp` file is the cleanup helper (W27349).
- What that child needs (W25243, OGC-SH): CreateProcessA without
  DEBUG_PROCESS, then in the child DebugActiveProcess on the parent,
  WaitForDebugEvent/ContinueDebugEvent, GetThreadContext/SetThreadContext,
  ReadProcessMemory/WriteProcessMemory and FlushInstructionCache. CiukiOS's
  KERNEL32 has DebugActiveProcess, WaitForDebugEvent and ContinueDebugEvent
  only as generated stubs.
- **Answer: SafeDisc 2.51 is not known to need the debug API**; no source
  says 2.51 lacks it outright, but the only 2.51 analysis never meets it and
  the scheme is introduced in 2.60. Titles with SafeDisc 2.60 or later would
  stop at the debugger child until the Win32 debug API exists. The debug API
  is not implemented in this round (directive).
- Records added to the trial (9.6, item 2): any `[win32] start … exe=…` line
  for a process other than `gta3.exe` started by it (its executable name, for
  example `~e5.0001`, `~f….tmp` or a cleanup worker, and its shims), and any
  `[win32] stub kernel32.dll DebugActiveProcess`, `WaitForDebugEvent`,
  `ContinueDebugEvent`, `GetThreadContext` or `SetThreadContext` line.

### 10.8 R2-3

Kept as Windows XP (lead decision): administrators have the full command
set. The lead informs the owner.

### 10.9 Trial records added (to 9.6)

- The child processes of `gta3.exe` and the debug API stubs (10.7).
- The SCM: no `stub` line is expected any more for ControlService or
  DeleteService of `Secdrv`; a `QueryServiceConfig*` or
  `EnumServicesStatus*` stub line still names a call CiukiOS does not answer.
- The `secdrv.sys` copy: no driver refusal dialog for `secdrv.sys` from
  `gta3.exe`; a refusal dialog naming another driver file is a finding.
- An administrator's SPTI command that reaches the kernel with a TimeOutValue
  logs nothing new; a command refused for its TimeOutValue answers
  ERROR_INVALID_PARAMETER to the title.

## 11. Round 6 (2026-12-09): the first trial on the owner's disc

Directive "Round 6". The upd13t trial (boot 159) took the NT route as
designed (shims `version@1(xp),secdrv@1`, `drvmgt.dll` `Setup`, the
`\\.\Secdrv` open, the engine module `_de4acf.tmp`, the cleanup child
`_f51e43.tmp`), then the title showed its own "debugger detected" message
box with no record of the check that fired. Host evidence only; commands
and exit codes are in `build/codex/safedisc-report.md` R6.

### 11.1 Sources (round 6)

| Key | Source | Used for |
| --- | --- | --- |
| GC-KUSER | 10.1; offsets of version 5.1: TickCountLow 0, TickCountMultiplier 4, InterruptTime 8, SystemTime 0x14, TimeZoneBias 0x20, NtSystemRoot 0x30, NtProductType 0x264, NtMajorVersion 0x26C, ProcessorFeatures 0x274, KdDebuggerEnabled 0x2D4, NumberOfPhysicalPages 0x2E8, SystemCall 0x300, TickCount 0x320 (XP SP2), Cookie 0x330; "the second high part" written first | the shared page (11.3) |
| WINE-WDM | Wine 10.0 `include/ddk/wdm.h` `KUSER_SHARED_DATA` | the same offsets, a second reading |
| WINE-BOOT | Wine 10.0 `programs/wineboot/wineboot.c` (`create_user_shared_data`): NtSystemRoot, NtProductType and ProductTypeIsValid, the NT version, ProcessorFeatures, NumberOfPhysicalPages | the fixed fields |
| WINE-FD | Wine 10.0 `server/fd.c` (`set_user_shared_data_time`): TickCountLowDeprecated and TickCount in milliseconds with TickCountMultiplier `1 << 24`, InterruptTime, SystemTime, TimeZoneBias, refreshed by the server | the time fields and their unit |
| WINE-SYNC | Wine 10.0 `dlls/kernelbase/sync.c` `GetTickCount64`: TickCount read high1, low, high2 | KERNEL32's reader |
| WINE-NTOS | Wine 10.0 `dlls/ntoskrnl.exe/ntoskrnl.c` `KeQueryTickCount`: the tick a real `secdrv.sys` reads under Wine, updated before each request it dispatches | the secdrv answers and the page agree |
| W10273 | Wine bug 10273 (A. Focht, 2007), comments 0, 8, 9, 16, 18: "Parts of SafeDisc 2.x analyze the API code" of kernel32, user32, gdi32, "all named exports"; c1, c2, c3 are percentages "calculated from all entry point code"; a call within the first 8 instructions counts as bad ("it is the fact that there is a call at all"); failure `ExitProcess(0xfeedface)` | the API-entry analyzer (11.5) |
| W27349 | Wine bug 27349 (Focht, 2011–2012), comments 4, 9, 14, 20, 22: the thresholds c1 < 0x5F, c2 < 0x3C, c3 < 0x5A; "counting decoded/disassembled _instructions_, not bytes"; Wine 1.4's default build "keeps a safe distance to threshold" (kernel32 c2 0x1B, user32 0x2D, gdi32 0x21) | the same |
| W36934 | Wine bug 36934 comment 2 (Focht, 2014): `OpenFileMappingA(..., "SAFEDISC_ERROR_00000008")` returning NULL, then `MessageBoxA` "A debugger has been detected" / "Unload the debugger and try again" | the error-code channel (11.2) |
| W30155 | 9.1; comment 6: the request layout (version, command, verification data, user data) | the secdrv record (11.2) |
| WINE-DBG | Wine 10.0 `dlls/kernelbase/debug.c:182` `OutputDebugStringA`: raises `DBG_PRINTEXCEPTION_C`; without a debugger it opens `DBWinMutex` and `DBWIN_BUFFER`, whose failed open leaves the last error 2 | OutputDebugString (11.5) |
| WINE-MEM | Wine 10.0 `dlls/kernelbase/memory.c:603` `WriteProcessMemory`: a `PAGE_EXECUTE`/`PAGE_EXECUTE_READ` target is made writable, written, restored and its instruction cache flushed; any other non-writable page is `STATUS_ACCESS_VIOLATION` | WriteProcessMemory (11.5) |
| INTEL-6.13 | Intel SDM Vol. 3A, 6.13 "Error Code": the IDT flag (bit 1) and the descriptor index in bits 3–15 | naming `int nn` refused at CPL 3 |
| RK-31 | Windows 98 Resource Kit, chapter 31, "Managing Initialization Files" (`build/rskt/wrkc31_3.htm`): WIN.INI and SYSTEM.INI kept "for compatibility with earlier applications"; Table 31.8, the entries moved to the registry ([desktop] and [Windows] to `HKCU\Control Panel\Desktop`, [sounds] to `AppEvents`); the entries retained and supported in the UI ([Windows] CursorBlinkRate, Device, DoubleClick*, Keyboard*, MouseSpeed, MouseTrails, SwapMouseButtons; [Intl]; [fonts]; [ports]; [PrinterPorts]) and retained without UI ([embedding], [FontSubstitute], [Mail] MAPI, [mci extensions], [Windows] Load and Run) | WIN.INI (11.4) |
| KB-83433 | Microsoft KB Q83433, "Windows 3.1 Resource Kit WIN.INI Section Settings" (techshelps mirror) | the section names and the `[windows]` defaults |
| WINE-INF | Wine 10.0 `loader/wine.inf.in:2303` (`win.ini, mail,,"mapi=1"`, its only WIN.INI entry) and `:407-414` (the NT `IniFileMapping` of win.ini to the registry) | WIN.INI contents; the NT mapping Windows 98 does not have |
| MCI | `sdk/win32/audio/mci.c:191`, the CiukiOS MCI extension table | `[mci extensions]` |

### 11.2 Item 1: protection records (behaviour unchanged)

A traced process is one whose configured shim set holds `secdrv@1`
(`w32_process.secdrv`), or a process created by a traced process
(`w32_process.protect_trace`, `src/kernel/proc/win32/process.c:481`): the
cleanup child is traced although it has no shims. Every record is one line

    [win32] protect pid=P tid=T site=SITE detail=DETAIL

made of tokens (letters, digits, `. _ - @ ? $ : #`), never program, disc or
user-data bytes. The budget is per process: 256 API records and 128
exception records, then one `[win32] protect pid=P category=api|exception
suppressed` line (`src/kernel/proc/win32/diagnostics.c:136`). Nothing
allocates and nothing changes the caller's result or last error.

- **The wire.** KERNEL32 sends a kind 1 `W32_DIAGNOSTIC` record whose
  payload is `protect check=SITE:DETAIL module=kernel32.dll`
  (`sdk/win32/kernel32/core.c:39`). The kernel answers in the record's
  status: `CIUKI_W32_DIAG_PROTECT_TRACED` (1) when it logs for this process,
  `CIUKI_W32_DIAG_PROTECT_UNTRACED` (2) when it never will, 0 before the
  shim set is configured (`abi.h:7521`, `diagnostics.c:252`). KERNEL32 keeps
  the first definite answer: an untraced process makes one call in total.
  No new system call or message number; two constants on the existing
  record.
- **User-side sites.**

  | SITE | DETAIL | Where |
  | --- | --- | --- |
  | `secdrv-ioctl` | `code-…:cmd-…:in-…:out-…:error-…:written-…:answer-…`: the IOCTL code, the request's command word (`ffffffff` without a whole request), the buffer sizes, the error, and the answer word this layer wrote (`ffffffff` and `written-0` when none); never the verification words or the user data | `sdk/win32/kernel32/ntdevice.c:327`, on every path of `secdrv_ioctl` |
  | `CreateFile` | `access-…:error-…:name-TAIL` for every `\\.\` name (Secdrv, the SoftICE and monitor names) | `sdk/win32/kernel32/files.c:175` |
  | `IsDebuggerPresent` | `result-0` | `sdk/win32/kernel32/win98.c:45` |
  | `OutputDebugString` | `length-…:lasterror-…` (the error the caller set; never the text) | `core.c:704` |
  | `GetThreadContext`, `SetThreadContext` | `flags-…:thread-…:error-…`, plus `dr7-…` after a successful get of CONTEXT_DEBUG_REGISTERS | `core.c:467` |
  | `CloseHandle` | `handle-…:error-6` (NT raises STATUS_INVALID_HANDLE here only under a debugger) | `core.c:205` |
  | `OpenProcess` | `pid-…:access-…:self-…:error-…` | `core.c:303` |
  | `ReadProcessMemory`, `WriteProcessMemory` | `handle-…:address-…:size-…:error-…:done-…` (never the bytes) | `core.c:1030` |
  | `TerminateProcess` | `handle-…:code-…` | `core.c:716` |
  | `CreateFileMapping`, `OpenFileMapping` | `ok-0/1:error-…:name-…` (SafeDisc's `SAFEDISC_ERROR_%08X`, W36934) | `core.c:489` |
  | `GetProfileString` | `file-WIN.INI|SYSTEM.INI:section-…:key-…:length-…` (WIN.INI and SYSTEM.INI only; never the value) | `sdk/win32/kernel32/profile.c:178` |

- **Kernel sites.** `exception`: a CPU exception about to be dispatched
  (`src/kernel/proc/win32/exception.c:159`), except #NM, #PF, #MF and #XM,
  as `vector-N:error-…:code-…:eip-…`; a #GP whose error code has the IDT bit
  as `vector-13:int-NN:…` (INTEL-6.13: `int 2Dh`, `int 2Eh`, `int 41h` at
  CPL 3); a RaiseException (`exception.c:79`) only for the debug codes
  (breakpoint 0x80000003, single step 0x80000004, invalid handle
  0xC0000008, privileged instruction 0xC0000096, illegal instruction
  0xC000001D, `DBG_CONTROL_C` 0x40010005, `DBG_PRINTEXCEPTION_C` 0x40010006,
  `DBG_RIPEXCEPTION` 0x40010007, the thread-name code 0x406D1388) as `raise:code-…:eip-…`. `CreateProcess`:
  `flags-…:error-…:child-…` (`process.c:282`, `:529`); DEBUG_PROCESS and
  DEBUG_ONLY_THIS_PROCESS are refused with error 87, as before.
- **Already present.** NtQueryInformationProcess, NtQuerySystemInformation
  and CheckRemoteDebuggerPresent do not exist in CiukiOS's NTDLL and
  KERNEL32: a lookup by GetProcAddress appears as
  `[win32] demand … symbol=NAME ok=0`, an import as a load failure, on every
  boot; the debug API stubs appear as `[win32] stub`.

### 11.3 Item 2: KUSER_SHARED_DATA with Windows XP's layout

- The page at `0x7FFE0000` carries XP SP2's `KUSER_SHARED_DATA`
  (`struct ciuki_w32_kuser`, 0x338 bytes, `abi.h:7670`; offsets asserted
  against GC-KUSER). CiukiOS's own sequence-protected block moved to offset
  `CIUKI_W32_SHARED_PRIVATE` 0xF00 (`abi.h:7619`), which no Windows version
  uses. Until round 5 it sat at offset 0, where XP has TickCountLow,
  TickCountMultiplier, InterruptTime and SystemTime.
- At every tick (`src/kernel/proc/win32/counter.c:39`), as WINE-FD:
  TickCountLow and TickCount are the millisecond count GetTickCount returns,
  TickCountMultiplier is `1 << 24`, so `(TickCount * TickCountMultiplier) >> 24`
  is the same count; InterruptTime is that count in 100 ns units; SystemTime
  is UTC. Each KSYSTEM_TIME is written high2, low, high1 (`counter.c:24`).
  TimeZoneBias is refreshed outside the PIT interrupt (`counter.c:87`,
  called from `src/kernel/proc/process.c:766`).
- When the page is created (`src/kernel/proc/win32/sections.c:1417`,
  `counter.c:105`), as WINE-BOOT: NtSystemRoot `C:\WINDOWS`, NtProductType 1
  with ProductTypeIsValid, NT 5.1 with suite mask 0 (what the NT-route
  version shim reports), ProcessorFeatures as IsProcessorFeaturePresent
  answers, NumberOfPhysicalPages, the highest user address and the system
  range start. KdDebuggerEnabled and every other field stay 0. The system
  call gate at 0x100 lies in the unused tail of NtSystemRoot.
- Readers: KERNEL32's GetTickCount reads TickCount as WINE-SYNC does
  (`sdk/win32/kernel32/time.c:107`); the `\\.\Secdrv` verification tick is
  the same count (`ntdevice.c:66`), as a real `secdrv.sys` reads it under
  Wine (WINE-NTOS). No other reader exists: CiukiOS's NTDLL and the SDK do
  not read the page.

### 11.4 Item 3: C:\WINDOWS\WIN.INI

- Windows 98 reads WIN.INI and SYSTEM.INI as files (RK-31); the
  `IniFileMapping` that redirects sections to the registry is Windows NT's
  (WINE-INF :407). CiukiOS's `profile.c` reads the files directly, as
  Windows 98 does; that is unchanged.
- `assets/win32/WIN.INI` is Windows 98 Setup's file reduced to what
  CiukiOS does not keep elsewhere: `[windows]` with empty `load=` and `run=`
  and `NullPort=None` (KB-83433); empty `[Desktop]`, `[intl]`, `[fonts]`,
  `[extensions]`, `[files]`, `[Mail]` (no MAPI32), `[embedding]`,
  `[FontSubstitutes]` and `[Compatibility]`; `[mci extensions]` equal to
  CiukiOS's MCI table (MCI). Regional formats (`desktop.cfg`), USER's
  settings and the printers (synchronised by GDI32) stay live and are not
  copied; the Win16 host still reads `[Compatibility]` from the file.
- The image writes it to `C:\WINDOWS\WIN.INI` and to the read-only
  `C:\System\Win32\WIN.INI` (`scripts/build_image.py:1525`); the Setup CD's
  windows component includes `/WINDOWS/WIN.INI`
  (`config/cd-components.json:102`, `:265`). WIN.INI is user data, outside
  SFC; updates deliver only SFC paths. On an installed system that has no
  `C:\WINDOWS\WIN.INI`, `profile.c` reads the `System\Win32` copy while the
  file is absent (`profile.c:115`); the first write creates
  `C:\WINDOWS\WIN.INI`, as before.

### 11.5 Item 4: the public record of "debugger detected" and the trial log

- **Error-code channel.** SafeDisc 2 opens a section named
  `SAFEDISC_ERROR_%08X` just before its message box (W36934). The new
  `OpenFileMapping` record names that code on the next trial.
- **API-entry analyzer (W10273, W27349).** SafeDisc 2.x disassembles every
  named export of kernel32, user32 and gdi32 and counts the entries with a
  call in their first 8 instructions. A share at or above 0x3C (60 %) in
  any of them (c2) fails the check. Wine passed it by changing how the
  DLLs are built (no PIC thunk call, the PE header's placement, then frame
  pointers and hidden visibility), not the API code. A host approximation of c2 (`llvm-objdump`, named non-forwarded
  exports, a call before any `ret`/`jmp` within 8 instructions) on the
  upd13t store DLLs:

  | DLL | entries with a call | share | first call target |
  | --- | --- | --- | --- |
  | kernel32 | 381 of 797 | 47.8 % | indirect import calls (252 through three slots) |
  | user32 | 477 of 730 | 65.3 % (above 0x3C) | one internal recursive-lock helper (303; owner check and `lock cmpxchg`, the USER lock of `sdk/win32/user32/runtime.c`), an indirect import call (129) |
  | gdi32 | 377 of 467 | 80.7 % (above 0x3C) | `gdi_lock` (256, `sdk/win32/gdi32/objects.c:134`), indirect import calls (95) |

  If SafeDisc 2.51 runs the same analyzer on the NT route, USER32 and
  GDI32 fail c2. c1 and c3 are not documented well enough to measure. This
  is a candidate for the message box; the round's records cannot confirm
  it, because the analyzer reads code and calls no API. A decision for the
  lead (R6 in the report).
- **OutputDebugString.** On NT (WINE-DBG) the call changes the last error
  to 2 when no debugger listens. CiukiOS keeps Windows 98's behaviour
  (preserved). A program that checks the last error around
  OutputDebugString reads "debugger present" in an NT-version process. The
  record carries the caller's last error.
- **WriteProcessMemory.** The trial's pid 26 resolved WriteProcessMemory
  and ReadProcessMemory with GetProcAddress before `drvmgt.dll`. NT writes
  its own execute-only and execute-read pages (WINE-MEM). CiukiOS's
  `W32_S_WRITE_MEMORY` needs a writable page (`ua_pin`) and answers 299.
  It refuses another process with 5. The record names the target, address,
  size and error.
- **The trial's other lines.**
  - The cleanup child (pid 27) and pid 26 resolved exactly GDI32's lazy
    font set. Their WIN.INI misses are GDI's font-substitute lookup for the
    message box font, not the check.
  - pid 26's first WIN.INI read (line 1897) is unnamed and is now recorded.
  - The CreateFile failure after the Secdrv open (line 1736: access
    `c0000000`, OPEN_EXISTING, error 2) is a device probe with no logged
    name. It is now named.
  - `demand pid=26 op=overflow` (line 1616) is a GetProcAddress name the
    demand record could not encode.
- **No change of behaviour in this round** (directive). The decisions are
  listed in the report.

### 11.6 To read after the next trial

`grep "\[win32\] protect pid=" ` on the raw boot log (a scrubbed hwreport
bundle replaces `detail=` with `<text>`), in time order, for the SafeDisc
process and its cleanup child. Then:

1. `OpenFileMapping … name-SAFEDISC_ERROR_…`: the protection's error code.
2. The last records before the message box:
   - `exception` lines with `int-2d`, `int-2e`, `int-41`, `vector-1`,
     `vector-3` or a raise code;
   - `IsDebuggerPresent`;
   - `OutputDebugString … lasterror-…`;
   - `GetThreadContext … dr7-…`;
   - `CloseHandle … error-6`;
   - `CreateFile … name-…` (SoftICE or monitor names);
   - `WriteProcessMemory … error-12b` or `error-5`.
3. `secdrv-ioctl` lines: each command (`cmd-3c`, `3d`, `3e`) with
   `error-0` and the answer written.
4. `GetProfileString` sections and keys.
5. The child's `OpenProcess`, `ReadProcessMemory`, `TerminateProcess`.
6. `demand … ok=0` lines for `NtQueryInformationProcess`,
   `NtQuerySystemInformation` or `CheckRemoteDebuggerPresent`.

A message box with none of these before it points at a check that calls
no API, such as the API-entry analyzer (11.5).

## 12. Round 7 (2026-12-09): round 6's findings, before the next trial

Directive "Round 7". Host evidence only; the commands and exit codes are in
`build/codex/safedisc-report.md` R7. "NT-version process" means a process
whose configured shim set holds `version@1` answering NT 4.0, 2000 or XP
(`W32_SH_VERSION`, version 3–5), the NT route's `version@1(xp)` among them;
Windows 95/98/ME-version processes keep every round 6 behaviour.

### 12.1 Sources (round 7)

| Key | Source | Used for |
| --- | --- | --- |
| W10273, W27349 | 11.1 | the API-entry analyzer (12.2) |
| INTEL-A | Intel SDM Vol. 2, 2.1 "Instruction Format" (Tables 2-1, 2-2) and Appendix A "Opcode Map" (one-byte, two-byte, 0F 38 and 0F 3A maps) | NTDLL's length decoder (12.2) |
| WINE-DBG | 11.1 (Wine 10.0 `dlls/kernelbase/debug.c` `OutputDebugStringA`/`W`) | 12.3 |
| ROS-DBG | ReactOS `dll/win32/kernel32/client/debugger.c`: `OutputDebugStringA` raises `DBG_PRINTEXCEPTION_C` (2 parameters: length + 1 and the string) inside SEH; its handler creates or opens `DBWinMutex`, waits for it and calls `OpenFileMappingW(SECTION_MAP_WRITE, FALSE, L"DBWIN_BUFFER")`; no SetLastError anywhere, so the failed open's ERROR_FILE_NOT_FOUND stays. `OutputDebugStringW` converts with `RtlUnicodeStringToAnsiString` and calls the A function | 12.3 |
| WINE-MEM | 11.1 (Wine 10.0 `dlls/kernelbase/memory.c` `WriteProcessMemory`) | 12.4 |
| ROS-PROC | ReactOS `dll/win32/kernel32/client/proc.c` `WriteProcessMemory`: `NtProtectVirtualMemory(…, PAGE_EXECUTE_READWRITE, &OldValue)` over the whole range; a page that was writable is restored first and written; a `PAGE_NOACCESS`/`PAGE_READONLY` page is restored and answered `STATUS_ACCESS_VIOLATION` (last error 998, and the nonzero status returned as the BOOL, "what Windows returns and code depends on it"); any other page (`PAGE_EXECUTE`, `PAGE_EXECUTE_READ`) is written, restored and its instruction cache flushed | 12.4 |
| ROS-TRAP | ReactOS `ntoskrnl/ke/i386/traphdlr.c`: `KiDebugServiceHandler` (`TrapFrame->Eip++`, then `KiDebugHandler(TrapFrame, Eax, Ecx, Edx)`), `KiDebugHandler` (`STATUS_BREAKPOINT` at `TrapFrame->Eip - (Parameter1 == BREAKPOINT_BREAK)`, 3 parameters), `KiSystemServiceHandler` (`Id >= DescriptorTable->Limit`: `STATUS_INVALID_SYSTEM_SERVICE`, `KiServiceExit` stores it in EAX) | 12.5 |
| ROS-EXP | ReactOS `ntoskrnl/ke/i386/exp.c` `KiDispatchException`: `case STATUS_BREAKPOINT: Context.Eip--` | 12.5 |
| ROS-KD | ReactOS `ntoskrnl/kd64/kdtrap.c` `KdpStub`: with no kernel debugger, `STATUS_BREAKPOINT` with `BREAKPOINT_PRINT`, `LOAD_SYMBOLS`, `UNLOAD_SYMBOLS` (and `COMMAND_STRING`, a Server 2003 service) is handled by stepping the context PC one byte, returning TRUE | 12.5 |
| WINE-SIG | Wine 10.0 `dlls/ntdll/unix/signal_i386.c` `handle_interrupt` case 0x2d (services 1, 3, 4, 5 skip silently; otherwise `EXCEPTION_BREAKPOINT` with EAX, ECX, EDX) and `setup_raise_exception` ("fix up instruction pointer in context for EXCEPTION_BREAKPOINT": `context->Eip--`) | 12.5 |
| CP-AD | Check Point Research, Anti-Debug Tricks, "Assembly instructions", 2. INT 2D (https://anti-debug.checkpoint.com/techniques/assembly.html): "Windows uses the EIP register as an exception address and then increments the EIP register value"; EAX 1, 3 or 4 on all versions, 5 on Vista+, change it | 12.5 |
| INTEL-6.13 | 11.1 | the #GP error code of `int nn` at CPL 3 |
| RK-WIN | Windows 98 Resource Kit: `build/rskt/wrkc31_3.htm:431` ("System.ini, Win.ini, and Winfile.ini files still appear in the \Windows directory"), `:439` (Setup migrates Win.ini settings into the registry), `wrkc25_5.htm:141` ("Windows 98 Setup adds entries to Win.ini"), `wrkc31_2.htm:23` (ScanRegW backs up Win.ini at every start) | 12.6 |

### 12.2 Item 1: export prologues and the inline USER/GDI lock

- **The fast path.** `U32_GUARD` (`sdk/win32/user32/internal.h:450`) and
  `GDI_GUARD` (`sdk/win32/gdi32/internal.h:173`), the guards every USER and
  GDI export opens with, now inline the uncontended steps of `u32_lock`
  and `gdi_lock`: the owner word read (the caller's thread: recursion,
  depth + 1), then one `lock cmpxchg` from 0 to the caller's thread id
  (depth 1). Anything else, a contended or handed-off word, calls the
  unchanged out-of-line body (`u32_lock` with its handoff and
  `fx-cdclose` timeout, `gdi_lock` with its counted waiters and
  `fx-exitproc` takeover), which re-runs both steps before it waits. A
  nested release only lowers the depth; the outermost release is the
  unchanged body (USER: the store of 0, or `u32_lock_release`'s handoff
  when a waiter is counted; GDI: `gdi_unlock` with the resident end, the
  release, the counted wake and the USER hook). The thread id is
  `TEB.ClientId.UniqueThread` (`fs:[0x24]`), which is what the backends'
  `thread_id`/GetCurrentThreadId return, so the inline and out-of-line
  paths name the same owner. Owner, recursion and contention rules are
  therefore exactly round 6's; the globals were renamed and made
  library-internal (`u32_lock_owner`, `u32_lock_depth`,
  `u32_lock_waiters`; `gdi_lock_owner`, `gdi_lock_depth`) so the header
  reaches them. Host models with stand-in locks keep the calls; the
  production host suites build with `W32_LOCK_INLINE`
  (`tests/host/win32/test_gdi32.py`, `user32/test_user32.py`).
- **Measured** (round 6's `llvm-objdump` tool: a call before any `ret`/`jmp`
  among the first 8 instructions of each named non-forwarded export; the
  "linear" column counts a call among the first 8 instructions decoded in
  a straight line, which is also NTDLL's C count):

  | DLL | upd13t (R6) | before the change | round 7 | round 7, linear |
  | --- | --- | --- | --- | --- |
  | kernel32 | 381/797 47.8 % | 382/797 47.9 % | 382/797 47.9 % | 385/797 48.3 % |
  | user32 | 477/730 65.3 % | 477/730 65.3 % | 176/730 24.1 % | 176/730 24.1 % |
  | gdi32 | 377/467 80.7 % | 377/467 80.7 % | 126/467 27.0 % | 126/467 27.0 % |

  USER32 and GDI32 are far under 0x3C (60 %). KERNEL32 is unchanged by
  this round and is 11.7 points under 0x3C but only 1.7 under the
  directive's 50 % target: 252 of its entries call one of three NTDLL
  imports within their first instructions, the generated shim and stub
  gates `w32_shim_w_stub` (138), `w32_shim_stub` (79) and `w32_stub_hit`
  (35). Lowering it means changing the generated gates of every DLL
  (`scripts/win32/stub_signatures.py`): a decision for the lead
  (report R7).
- **The record at DLL load.** NTDLL's loader (`sdk/win32/ldr/loader.c:741`)
  calls `w32_prologue_note` (`sdk/win32/ntdll/prologue.c:235`) for each
  KERNEL32, USER32 or GDI32 it maps as an image. It first asks the kernel
  with a `protect check=query` record whether the process is traced (no
  line is logged for the question, `diagnostics.c:289`); an untraced
  process asks once and never measures. A traced process measures the
  mapped image with the length decoder of `prologue.c:54` (INTEL-A, checked
  in the host suite against `llvm-objdump` on 38 485 opcode forms) and
  logs

      [win32] protect pid=P tid=T site=prologue-share detail=dll-kernel32.dll:exports-797:analysed-797:call-385:beforestop-382:undecoded-0:percent-48

  (`exports-none` when the export table cannot be read). Counts only,
  never code bytes. Each record uses one of the 256 API records of the
  process budget.
- **fx-uiperf.** Round 7 does not touch `sdk/win32/user32/paint.c`,
  `gdi32/bitmap.c` or `gdi32/draw.c`. In `gdi32/objects.c` it renames the
  lock globals inside `gdi_lock`, `gdi_lock_held`, `gdi_unlock` and
  `gdi_outside_lock`; in `gdi32/internal.h` it adds the inline guard. A
  three-way `git merge-file` of `gdi32/objects.c`, `gdi32/internal.h`,
  `user32/internal.h` and `user32/runtime.c` against `wt/uiperf` e0e8cadae
  (base 949537be1) has no conflict, and fx-uiperf's additions name none
  of the renamed globals.

### 12.3 Item 2: OutputDebugString in an NT-version process

Windows NT's OutputDebugStringA raises `DBG_PRINTEXCEPTION_C`; with no
debugger attached its own handler opens `DBWinMutex` and the
`DBWIN_BUFFER` section of a system-wide monitor, and the failed open leaves
ERROR_FILE_NOT_FOUND (WINE-DBG, ROS-DBG). OutputDebugStringW converts and
calls the A function, so it leaves the same error. CiukiOS has neither a
Win32 debugger nor a DBWIN monitor: an NT-version process now gets last
error 2 from both (`sdk/win32/kernel32/core.c:729`, `wide.c:443`);
Windows 98-version processes keep the caller's last error. The round 6
record (`OutputDebugString … lasterror-…`) still names the error the caller
set before the call.

### 12.4 Item 3: WriteProcessMemory and ReadProcessMemory

- **WriteProcessMemory** (`core.c:1058` `nt_write_executable`). In an
  NT-version process, when the kernel answers 299 for the caller's own
  process and the destination's region is `PAGE_EXECUTE` or
  `PAGE_EXECUTE_READ` (GUARD/NOCACHE ignored), KERNEL32 does what NT's
  does (WINE-MEM, ROS-PROC): VirtualProtect the pages of the first region
  in the range to `PAGE_EXECUTE_READWRITE` (private memory) or
  `PAGE_EXECUTE_WRITECOPY` (an image), write once more, and restore the old
  protection; the instruction-cache flush is a no-op on i386. A refused
  VirtualProtect or a second failure keeps 299; the last error of the
  helper calls is not leaked. Windows 98-version processes, another
  process (5), and every other protection keep round 6's answers.
- **Not changed:** an NT-version write to a `PAGE_READONLY` or
  `PAGE_NOACCESS` page keeps 299 and FALSE. NT answers 998 and returns
  the nonzero `STATUS_ACCESS_VIOLATION` as its BOOL (ROS-PROC); a decision
  for the lead (report R7).
- **ReadProcessMemory: no change needed.** `w32_protection`
  (`src/kernel/proc/win32/memory.c:13`) maps `PAGE_EXECUTE` to
  `PROT_READ | PROT_EXEC`, as IA-32 without NX reads every executable page,
  so the kernel's read path (`system.c:229`, `ua_pin` for read) already
  reads execute-only pages as NT does; unreadable pages answer 299, the
  ERROR_PARTIAL_COPY NT's ReadProcessMemory also reports. The new kernel
  host check covers both halves: an execute page refuses a write with 299,
  takes it after `PAGE_EXECUTE_READWRITE`, and reads back.

### 12.5 Item 4: int 2Dh, int 2Eh, the shared page

- **The gates.** NT opens IDT gates 2Dh and 2Eh to CPL 3; CiukiOS's are
  DPL 0, so `int 2Dh`/`int 2Eh` raise #GP with the IDT bit and the vector in
  the error code (INTEL-6.13). In an NT-version process
  (`w32_process.nt_version`, set with the shim configuration,
  `diagnostics.c:692`) `w32_fault` (`exception.c:137`) hands such a #GP to
  `w32_nt_gate` (`src/kernel/proc/win32/context.c`), after checking the
  bytes at EIP are `CD 2D`/`CD 2E` (prefixes allowed):
  - `int 2Dh` with EAX 1, 3 or 4 (`BREAKPOINT_PRINT`, `LOAD_SYMBOLS`,
    `UNLOAD_SYMBOLS`): resumes one byte past the next instruction, no
    exception (ROS-KD, WINE-SIG, CP-AD; service 5 only from Server 2003);
  - `int 2Dh` with any other EAX: `STATUS_BREAKPOINT` (0x80000003) with 3
    parameters EAX, ECX, EDX at the next instruction, and the handler's
    Context.Eip also at the next instruction (ROS-TRAP, ROS-EXP, CP-AD).
    For EAX 0, the common anti-debug form, all sources agree on the
    address; for other services Wine and ReactOS put the exception address
    one byte later, Check Point's description does not;
  - `int 2Eh`: CiukiOS has no NT system service table, so every service
    number gets what NT answers a number past its table:
    `STATUS_INVALID_SYSTEM_SERVICE` (0xC000001C) in EAX, at the next
    instruction, no exception (ROS-TRAP).
  - Windows 98-version processes keep the access violation of round 6.
  - Records, as round 6's format: `site=exception
    detail=vector-13:int-2d:code-80000003:eip-<next>` for the breakpoint,
    `vector-13:int-2d:code-00000000:eip-<int>` for a silent service,
    `vector-13:int-2e:code-c000001c:eip-<int>` for the system call.
- **The shared page: not changed.** Round 6's evidence holds no read of
  TickCount or SystemCall at 0x7FFE0000 (the page has no record: a read is
  a memory access), so XP's TickCount unit and `SystemCall` at 0x300 stay
  as round 6 left them (1 ms with multiplier `1 << 24`; 0x300 holds 0).
  The directive's condition is not met.

### 12.6 Item 4: a missing C:\WINDOWS\WIN.INI

Every Windows 98 installation has WIN.INI in `\Windows`: Setup writes it and adds entries to it, and the start-up registry check backs it up (RK-WIN). On CiukiOS:
- **Setup**: the Setup CD's `windows` component carries `/WINDOWS/WIN.INI`
  (`config/cd-components.json:102`); a fresh install with that component
  has the file (round 6).
- **The update path** (`src/kernel/fs/update_boot.c:137` `seed_watch`):
  after every start-up update pass, also when an update applied without a
  kernel reload, a kernel task waits until drive C: is writable and calls
  `update_seed_absent` (`src/kernel/fs/update.c:963`) for
  `/WINDOWS/WIN.INI` from the read-only `/System/Win32/WIN.INI`. It never
  replaces an existing file; it copies (at most 64 KiB) to `WIN.INI.NEW`,
  commits, and renames, so a torn copy never becomes WIN.INI and a stale
  `.NEW` is removed first. A failure leaves the system as before (the
  System copy is read while the file is absent, 11.4). Record:
  `[update] seed path=/WINDOWS/WIN.INI result=<0|-errno|unwritable>` when
  it creates the file or fails (none when the file exists);
  `[update] seed task unavailable` when the task cannot start. Both
  templates are in the log schema; the task's name, `update-seed`, is in
  the tester-log scrubber's kernel task table (`apps/hwreport/scrub.c`).

### 12.7 To read after the next trial

As 11.6, and in addition:

1. `site=prologue-share` (three lines per traced process, kernel32,
   user32, gdi32): the measured `percent-` of the DLLs the title runs on.
2. `site=exception detail=vector-13:int-2d:…` or `int-2e:…`: the NT gate's
   answer to the title.
3. `site=OutputDebugString` followed by the title's behaviour: the record
   still shows the caller's last error before the call.
4. `site=WriteProcessMemory … error-0` where round 6 had `error-12b`.
5. `[update] seed path=/WINDOWS/WIN.INI` on the first boot after the
   update.
