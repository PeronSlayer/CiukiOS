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
| A process sees NT | The matched title's own process (9.3.1) and, since round 8, as on Windows XP, the processes it starts and any program started with `__COMPAT_LAYER` naming `version@1(...)` (13.3, 14.4). The title, and the game after the hand-off, may take other NT-only paths that CiukiOS answers as Windows 98 (for example NT security calls); each unimplemented call is named in the log. |
| `\\.\Secdrv` | No kernel code, no privilege, no memory or port access: the answers are fixed or computed from the request. MS07-067 cannot be reproduced. A program without the `secdrv@1` shim never sees the device (ERROR_FILE_NOT_FOUND). Since round 8 the shim is a Windows XP compatibility layer: the title's children inherit it and any program started with `__COMPAT_LAYER` naming it gets it, as on XP (13.3); it grants no access beyond these answers and the `SECDRV.SYS` copy rule, which the ACLs still bound (14.4). |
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

## Review (rounds 6-7)

The independent review of rounds 6, 7 and the lead's int3 commit, as written to
`build/codex/safediscrev-review.md` (verdict SHIP WITH FIXES). Appended unchanged in round 8,
except for the heading levels; round 8 (section 13) fixes M1, L1, L2, L4 and N1 and
records L3.

Written 2026-12-09 22:24 CET. Read-only review of `wt/safedisc` commits `949537be1..b9ccea3f7`:
`72643066a` (round 6), `a4540a301` (round 7), `b9ccea3f7` (lead, int3 context). Inputs: AGENTS.md, the directive
`docs/directives/fx-safedisc.md` (rounds 6 and 7), the report `build/codex/safedisc-report.md` (R6, R7).

No tracked file was edited. No QEMU or image build was run, nothing was committed, and nothing was published. Scratch
files are in `build/codex/safediscrev/`.

### Verdict

**SHIP WITH FIXES.** None of the findings blocks the next trial image:
- The inline USER/GDI lock behaves exactly like the out-of-line one.
- The NT behaviours are scoped correctly, so Windows 98 processes behave as before.
- The KUSER layout is right.
- The WIN.INI seed cannot overwrite an existing file.

M1 should be fixed before this lands on main: WriteProcessMemory has no retry when VirtualProtect is refused because the
page is busy. The rest are low or nits.

### Findings, by severity

#### M1 (Medium): NT WriteProcessMemory relies on two VirtualProtect calls that can fail while the page is busy, with no retry

- **Where:** `sdk/win32/kernel32/core.c:1068` (unprotect) and `:1076` (restore, return value ignored).
- **Kernel refusals:**
  - `src/kernel/proc/win32/sections.c:690`: `w32_view_protect` returns `W32_STATUS_DEVICE_BUSY` while `v->active` is
    non-zero.
  - `src/kernel/proc/uaddr.c:2012`: `ua_w32_change` returns `-EBUSY` while any pin overlaps the range (private memory).
- **When it happens:** `w32_view_access` (`sections.c:337`) holds `v->active` across `section_page_get`, which for a
  paged image calls `paged_page_in` (`sections.c:88`): a file read that can sleep. An image is one view. So while any
  other thread of the process demand-pages any page of the same EXE, VirtualProtect on that EXE's code fails.
  fx-commitwait round 2 (d19a28f89) releases `active` only during the pagefile wait, not during an ordinary page-in.
- **Scenario A: spurious failure.** A multi-threaded protected title writes its own `.text` with WriteProcessMemory
  (the case round 7 enables) while a second thread faults in another page of the EXE. The unprotect gets DEVICE_BUSY,
  `nt_write_executable` returns silently and the caller sees `FALSE`/299. NT never fails this write because of a
  concurrent page fault. This is the same visible answer as round 6, now timing-dependent.
- **Scenario B: protection not restored.** The unprotect succeeds and the write succeeds. The restore at `:1076` meets
  the same busy view and fails, and its result is ignored. The page stays `PAGE_EXECUTE_WRITECOPY`
  (`PAGE_EXECUTE_READWRITE` for private memory) for the rest of the process's life. This breaks the directive's
  "protection restored on every path". There is no effect on other processes: image views are copy-on-write
  (`map_view`, `cow = image || …`), and `ua_pin(…, true)` breaks COW before the kernel writes, so the copy is private.
- **The host test does not cover it.** `tests/host/win32/kernel32_core_upper.c:318` covers a refused unprotect but not
  a refused restore; the model's VirtualProtect never refuses the second call.
- **Suggested fix (preferred):** do the NT write in the kernel. Add a W32_S_WRITE_MEMORY flag, accepted only from an
  `nt_version` process and only for its own process. It would:
  - check that the destination's Win32 protection is EXECUTE or EXECUTE_READ;
  - break COW and write through the pin, without changing the visible protection;
  - wait out `v->active`, as a page fault does, instead of refusing.

  This also removes the window in which other threads see the page writable.
- **Suggested fix (minimal):** in `nt_write_executable`, retry both VirtualProtect calls while the error is the busy
  answer (bounded, with `W32_S_YIELD` between tries). If the restore still fails, record it with
  `k32_protect_hex("WriteProcessMemory", …, "restore", …)`. Add host cases for a busy restore and a busy unprotect.

#### L1 (Low): the KUSER tick multiplier is published before the first tick, defeating GetTickCount's "unpublished" guard

- **Where:** `src/kernel/proc/win32/counter.c:111` (`w32_shared_init` sets `tick_count_multiplier`), called from
  `src/kernel/proc/win32/sections.c:1417` on every map, including the one that creates the section. The reader is
  `sdk/win32/kernel32/time.c:113`, which treats "multiplier 0" as "not published, use the syscall".
- **Scenario:** a fresh section page gets multiplier 1 << 24 while `tick_count` is still 0 until the next PIT tick. A
  GetTickCount in that window returns 0 instead of falling back to the syscall. Round 5's private block guarded the
  same window with `sequence == 0`. It is reachable only when the first Win32 process after all others have exited
  runs user code within one tick, so it is practically unreachable on hardware.
- **Fix:** let `w32_shared_publish` be the only writer of `tick_count_multiplier`, or have `w32_shared_init` store the
  current tick fields (the same `ksystem_store` sequence, under `irq_save`) before the multiplier.

#### L2 (Low): internal OutputDebugStringA calls now change the last error in NT-version processes

- **Where:** `sdk/win32/audio/mciseq.c:296` calls `OutputDebugStringA("[midi] …")` inside the MCI sequencer's open.
  `sdk/win32/kernel32/win98.c:73` (FatalAppExitA) is harmless because the process is ending.
- **Scenario:**
  - In an NT-version process, an MCI open of a format-0 MIDI file whose header declares more than one track leaves
    last error 2. It also writes a `site=OutputDebugString` record that attributes CiukiOS's own diagnostic to the
    title in a traced process. That would mislead whoever reads the next trial log.
  - In a Windows 98 process the behaviour is unchanged.
- **Fix:** use `w32_diag("warning", "winmm", …)`, or `w32_diag` directly, for CiukiOS's internal diagnostics.

#### L3 (Low): an NT-version WriteProcessMemory to a writable mapped view writes the shared section, not a copy

- **Where:** `sdk/win32/kernel32/core.c:1068-1069`: `MEM_MAPPED` views get `PAGE_EXECUTE_WRITECOPY`. On CiukiOS,
  `w32_protection` (`src/kernel/proc/win32/memory.c:14`) maps WRITECOPY to plain write. `view_protect_inner` makes a
  page copy-on-write only when the view itself was mapped COW (`v->cow`).
- **Scenario:** a process maps a pagefile section with `FILE_MAP_WRITE|FILE_MAP_EXECUTE`, sets the view to
  `PAGE_EXECUTE_READ`, then WriteProcessMemory-writes it. The bytes land in the shared section, so other processes that
  map it see them.
  - This gives no privilege the caller did not already have (it holds write access to the section).
  - Whether NT makes a private copy here or refuses WRITECOPY on a non-COW view was not checked against a primary
    source.
- **Fix:** no change needed for SafeDisc. Note it in the validation document. If NT's answer is "refuse", match it.

#### L4 (Low, test gap): the production lock path reads `fs:[0x24]`, which no host test runs, and no assert pins the offset

- **Where:** `sdk/win32/user32/internal.h:447`, `sdk/win32/gdi32/internal.h:169`. The out-of-line bodies use
  `NtCurrentTeb()->ClientId.UniqueThread`, reached through `fs:[0x18]`: KERNEL32's `GetCurrentThreadId`
  (`core.c:86`) and the services' `tid`/`teb_thread` (`services/ciuki.c:137`, `ciuki_stub.c:46`).
- **Why the two are equal today:** the kernel writes `Self` at 0x18 and the tid at 0x24 (`personality.c:61-63`). But
  `ntdll.h:139` asserts only `Tib.Self == 0x18`. The `W32_LOCK_INLINE` host builds substitute `u32_tid()` and the
  thread-id service, so the `__seg_fs` load is never executed in a test.
- **Scenario:** a future TEB layout change moves `ClientId`. The inline path takes the lock with one id and the
  out-of-line path (`u32_lock`, `u32_resume`, `u32_suspend`, `gdi_lock_held`) compares another. A thread then waits
  for itself forever.
- **Fix:** read `offsetof(struct w32_teb, ClientId.UniqueThread)` instead of the literal, or add
  `_Static_assert(offsetof(struct w32_teb, ClientId.UniqueThread) == 0x24, …)` beside the existing TEB asserts.

#### Nits

- **N1: int3 record.** `src/kernel/proc/win32/exception.c:165`: in an NT-version process the int3 context now matches
  NT, but its record keeps `NumberParameters` 0. NT gives 3, with `[0] = BREAKPOINT_BREAK`: ReactOS `KiTrap03Handler`
  goes through `KiDebugHandler(…, BREAKPOINT_BREAK, 0, 0)` with three arguments, and Wine `signal_i386.c` sets 3.
  The int 2Dh path (`context.c:185`) already uses 3. A one-line `count = 3` under the same `nt_version` test would make
  them consistent.
- **N2: KUSER version.** `counter.c` publishes NT 5.1 to every process. A `version@1(nt4)` or `(2000)` process sees
  5.1 in KUSER but 4.0/5.0 from GetVersionEx. Today only `shim-fixture.exe` and the SafeDisc entry use the version
  shim, both as `xp`.
- **N3: CreateFileW (checked, no defect).** `device_protect` (`sdk/win32/kernel32/files.c`) is called only from
  `CreateFileA`, but `CreateFileW` converts the name and calls `CreateFileA` (`sdk/win32/kernel32/unicode.c:36`), so
  wide-name opens of `\\.\` devices are recorded too.
- **N4: log schema.** `apps/hwreport/log_schema.inc` changes about 4,000 lines per round (index churn). At merge,
  regenerate it with `scripts/gen_log_schema.py` rather than merging by hand.

### Checks requested by the lead

#### 1. Inline USER/GDI lock: correct, no new window

Checked against the unchanged bodies in `sdk/win32/user32/runtime.c` and `sdk/win32/gdi32/objects.c`.

**The thread ids are the same.**
- USER: `u32_self` reads `fs:[0x24]`. `u32_tid()` is `u32_backend.tid`, which is `current_tid`, which is
  `GetCurrentThreadId`, which is `NtCurrentTeb()->ClientId.UniqueThread`. In production these are the same value
  (L4). `u32_set_backend` is called only by tests.
- GDI: `gdi_self` maps 0 to 1 exactly like `gdi_lock`. The only production service is `services/ciuki.c` `tid`,
  which reads the TEB.

**Acquisition is the same.**
- The inline enter performs exactly `u32_lock`/`gdi_lock`'s first two steps: owner equal to tid gives `depth++`; a free
  word taken by `__sync_bool_compare_and_swap` (a `lock cmpxchg`, full barrier) gives `depth = 1`.
- Anything else calls the unchanged body, which repeats both steps before it counts itself as a waiter:
  - `U32_HANDOFF` is non-zero and not a tid, so a pending handoff always goes out of line, and the "arrived" logic of
    fx-hlblack3 is unchanged;
  - a lost race goes out of line.

**Release is the same.**
- `u32_leave` is `u32_unlock` with the store-0 branch of `u32_lock_release` inlined: decrement, acquire-load of
  `u32_lock_waiters`, then either `u32_lock_release()` (which re-checks and hands off) or a release-store of 0.
- `gdi_leave` inlines only the nested decrement. The outermost release is still `gdi_unlock`, with its resident end,
  seq_cst exchange, counted wake and hook.

**No lost wake.**
- USER waiters poll every millisecond (`u32_backend.pause(1)`) and never sleep on the word. A waiter that counts
  itself after the releaser's waiter load finds 0 on its next poll and takes the lock.
- GDI's futex-style wake path is untouched.

**Memory ordering.**
- Acquire comes from the CAS (full barrier) or the acquire-load in the recursion branch. Release comes from the
  release-store, or from the call into `u32_lock_release`/`gdi_unlock`.
- The depth is only touched by the owner. Ownership transfers through CAS or release/acquire pairs.
- On x86 TSO this is enough on SMP as well; the critical section's stores cannot pass the releasing store.

**Shared windows are unchanged.** `depth = 1` after the CAS, abandoned-owner takeover (`w32_exit_takeover`), thread
cleanup (`w32_user_thread_cleanup`) and recycled-tid recursion all behave exactly as in the out-of-line code.

**Scope.** No module outside the owning DLL uses the guards or the lock globals; only `sdk/win32/user32` and
`sdk/win32/gdi32` do. So there is no cross-DLL data reference.

**I found no state in which two threads both believe they own the lock, or a waiter sleeps forever, that did not
already exist in the out-of-line code.** Contended behaviour is unchanged.

**Coverage:**
- `test_user32` (with `W32_LOCK_INLINE`) runs multi-thread contention through the inline guards:
  `user32_test.c:6233` and `:6402`.
- `lock_wake_test` tests the extracted out-of-line GDI bodies.

#### 2. NT scoping: correct

- **The two predicates agree.** The kernel flag (`diagnostics.c:692`) and KERNEL32's `k32_nt_version` (`core.c`)
  test the same configured shim mask and version. The kernel refuses a version above 5 (`diagnostics.c:671`), so
  ">= 3" and "3..5" are the same set. The configuration is sent once, before any DLL loads (`services/start.c:381`),
  and a second configure is refused (`diagnostics.c:669`).
- **Gated per item:**
  - OutputDebugStringA and W;
  - `nt_write_executable` (returns at once unless `k32_nt_version()`);
  - `w32_nt_gate` (first test `!nt`);
  - the int3 `ctx.eip` (`exception.c:165`).

  Windows 98 processes keep the old answers: OutputDebugStringW's new save/restore is an identity for them.
- **Not byte-for-byte for every process:** the round 6 instrumentation, behaviour-neutral, already accepted by the
  lead.
  - Each process makes one `W32_DIAGNOSTIC` "query" when it loads the first core DLL (`ntdll/prologue.c`).
  - Each process makes one `protect` record at its first call of a recorded API (`core.c` `k32_protect`).
  - Both preserve the last error. The status is copied back (`syscall.c:150`), and every process configures
    (`shim_start.c:35`), so the kernel answers UNTRACED and the calls stop after the first.
- **Lead decision, not a defect: the cleanup child.** The SafeDisc cleanup child (traced, no shims) is a Windows 98
  process: it gets the 98 version answer and none of the NT behaviours. On XP both processes are NT. If the next trial
  shows the child acting (`site=` records from its pid), inheriting the version shim into `protect_trace` children
  would be the XP-faithful choice.

#### 3. WriteProcessMemory's temporary protection

- **Other processes are never affected.**
  - The kernel serves only the caller's own process (`system.c:233`: another pid gets 5). The retry happens only after
    a 299 from the caller's own process, and `VirtualQuery`/`VirtualProtect` act on the caller's own address space.
  - Image views are COW, so the write breaks COW into a private copy. A later restore rebinds only shared pages;
    `view_protect_inner` keeps the private PTEs.
- **The range is right.**
  - It is clipped to the first region and page-rounded.
  - All pages in one VirtualQuery region share one protection, so restoring the first page's `old` is exact.
  - The guard bit is restored with `old`.
- **The writable window is the same as NT's:** one write syscall between the two protects.
- **Defect: M1.** The restore is not guaranteed while the view is busy.
- **Minor (L3).** The WRITECOPY request for `MEM_MAPPED` views does not give COW on a non-COW view.

#### 4. KUSER_SHARED_DATA layout

- **Layout:** `struct ciuki_w32_kuser` (`abi.h`) matches XP SP2.
  - Offsets asserted: 0x30, 0x264, 0x26C, 0x274, 0x2C8, 0x2D4, 0x2E8, 0x2F8, 0x300, 0x320, 0x330; size 0x338.
  - Also checked by hand: InterruptTime 0x08, SystemTime 0x14, TimeZoneBias 0x20.
  - The gate at 0x100 lies in `NtSystemRoot`'s zero tail.
  - The private block at 0xF00 is outside KUSER.
- **Readers:**
  - The only page readers are GetTickCount (`time.c`, high1/low/high2 with the multiplier) and the secdrv tick
    (`ntdevice.c:72`, `.low`). They agree because the multiplier is 1 << 24.
  - No SDK or app code still reads `struct ciuki_w32_shared`.
  - NTDLL does not read the page. The Wine readers are not compiled.
- **Writers:** the KSYSTEM_TIME store order (high2, low, high1) matches the reader's order.
- **GetTickCount value:** for Windows 98 processes it is the same as round 5's (low 32 bits of
  `ticks*DIV*1000/HZ`).
- **Defect: L1.**
- **Against fx-commitwait (d19a28f89):**
  - `w32_shared_map` conflicts textually: both branches rewrite the lines around the gate memcpy and
    `w32_shared_frame = page`.
  - Semantics to keep in the merged function: call `w32_shared_init` on the single section's page before it is
    published (`w32_shared_frame = page`) and before the first `ua_w32_bind`. A call from both concurrent first
    mappers is harmless, because `w32_shared_init` writes the same values every time.
  - Commitwait's new tests check frames, not layout, so they do not conflict with the XP layout.
  - Round 6 does not make commitwait's frozen-tick case worse: before, the frozen page also had a non-zero sequence.
  - Commitwait's single section is still needed: a second, unpublished section would freeze GetTickCount at its last
    value.

#### 5. WIN.INI start-up seeding: correct

- **Never overwrites.**
  - `vfs_stat` comes first.
  - The copy goes to `<path>.NEW`, which is committed.
  - `vfs_rename` uses `FAT_TX_RENAME`: `fat_rename` returns `-FS_EEXIST` for an existing target. The seed maps that to
    "kept" and deletes the temporary file.
- **Race with a profile write.**
  - KERNEL32's first write reads the System default through the `read_ini` fallback and writes default plus change.
  - Seed first, then write: the file ends as default plus change.
  - Write first: the seed's rename refuses. Either order converges, and no user data is lost.
- **Never runs on a missing or read-only volume.**
  - `update_boot_service` returns before `seed_trigger` for a probe, Setup, safe mode without storage, a missing C:,
    a rollback, a failed apply, and a kernel-reload apply.
  - `seed_watch` waits up to 60 s for a writable C: and otherwise logs `result=unwritable`.
  - On a layout-1 volume the kernel table maps `/WINDOWS` through the native-layout view (`vfs.c` `normalize` →
    `layout_view`, for a NULL subject too).
- **No resurrection after removal.** `/WINDOWS/WIN.INI` and `/System/Win32/` belong to the same `windows` component.
  Removing the component removes the source as well, so the seed finds no source.
- **Test gaps (low):**
  - `seed_scenario` does not cover the rename-EEXIST race or a layout-1 volume.
  - `seed_watch` is not host-run (R7.6 says so).

#### 6. Tests: the report's claims hold for the two I re-ran

| # | Command (from the worktree root; scratch in `build/codex/safediscrev/`) | Exit | Result |
| --- | --- | --- | --- |
| 1 | `bash build/codex/safediscrev/k32check.sh`: `test_kernel32._host`'s clang flags, `kernel32_core_upper.c` with HEAD `core.c`/`wide.c`/`text.c`, then the same with `core.c`/`wide.c` from 72643066a; each run under `timeout 60 nice -n 19` | build 0/0; run HEAD 0, round 6 134 | HEAD: `PASS fx-safedisc round 7 KERNEL32 NT version: …`. Round 6: `core upper line 291: GetLastError() == (nt ? 2u : 0x1234u)`, as report R7.3 row 6 states |
| 2 | `bash build/codex/safediscrev/mirror.sh`: `test_kernel_core`'s exact clang command (captured by `capture.py`). Built once on HEAD and once on a symlink mirror whose only difference is `src/kernel/proc/win32/exception.c` from a4540a301; run under `timeout 300 nice -n 19` | build 0/0; run HEAD 0, parent 1 | HEAD: every PASS line, including `PASS fx-safedisc round 7 w32_fault: …`. Parent: `FAIL …kernel_core_test.c:1675: frame.context.eip==(nt?at+2:at+3)`, as the lead's commit message states |

**Not re-run:**
- `test_prologue_share`: needs the store DLL builds.
- `test_update_apply`, `test_gdi32`, `test_user32`.

The report's logs for those are in `build/host/safedisc/r7/`. Other lanes were running host suites at the time (load
about 8.5), so I limited my runs to the two above. The test binaries and the mirror were deleted afterwards.

**Coverage gaps worth adding with M1/L1:**
- a refused restore and a busy unprotect in `kernel32_core_upper.c`;
- GetTickCount on a page with the multiplier but no published tick in `tick_shared_test.c`;
- the seed's EEXIST race in `test_update_apply.c`.

### Summary for the lead

| ID | Severity | File:line | Fix |
| --- | --- | --- | --- |
| M1 | Medium | `sdk/win32/kernel32/core.c:1068,1076`; `src/kernel/proc/win32/sections.c:690`, `:337`; `src/kernel/proc/uaddr.c:2012` | Kernel-side NT write (preferred), or bounded retry on busy for both protects, a record when the restore fails, and host cases |
| L1 | Low | `src/kernel/proc/win32/counter.c:111`; `sdk/win32/kernel32/time.c:113` | Publish the multiplier only with a tick, or store the tick first |
| L2 | Low | `sdk/win32/audio/mciseq.c:296` | `w32_diag` instead of `OutputDebugStringA` |
| L3 | Low | `sdk/win32/kernel32/core.c:1069` | Note it in the validation document; match NT if NT refuses |
| L4 | Low | `sdk/win32/user32/internal.h:447`; `sdk/win32/gdi32/internal.h:169` | `offsetof`, or a static assert for `ClientId.UniqueThread` at 0x24 |
| N1, N2, N4 | Nit | see above | optional (N3 checked: no defect) |

**Verdict: SHIP WITH FIXES.** Fix M1 before the merge into main; the rest can follow.

## 13. Round 8 (2026-12-09): the review's fixes and the child processes

Directive "Round 8". Host evidence only; the commands and exit codes are in
`build/codex/safedisc-report.md` R8. "NT-version process" has 12's meaning.

### 13.1 Sources (round 8)

| Key | Source | Used for |
| --- | --- | --- |
| WRK-RW | WRK v1.2 `base/ntos/mm/readwrt.c` (`NtWriteVirtualMemory` → `MmCopyVirtualMemory` → `MiDoMappedCopy`: `ProbeForWrite` then `RtlCopyMemory`, no protection change; the probe's exception or `STATUS_PARTIAL_COPY`), `base/ntos/ex/probe.c` (`ProbeForWrite` writes one byte per page), `base/ntos/ke/i386/newsysbg.asm` (CR0.WP set); mirror https://github.com/9176324/WRK | 13.2 |
| WRK-PROT | WRK `base/ntos/mm/protect.c` (`MiProtectVirtualMemory`: a non-image view's new protection must pass `MiIsPteProtectionCompatible`, else `STATUS_SECTION_PROTECTION`; WRITECOPY on private memory is `STATUS_INVALID_PARAMETER_4`; `MiSetProtectionOnSection` makes an image or copy-on-write view's READWRITE into WRITECOPY and charges commit for the shared pages it makes copy-on-write), `base/ntos/mm/mmsup.c` (`MmCompatibleProtectionMask`) | 13.2, 13.10 |
| ROS-PROC, WINE-MEM | 12.1 (KERNEL32 `WriteProcessMemory`: `PAGE_EXECUTE`/`PAGE_EXECUTE_READ` made writable, written, restored) | 13.2 |
| MSL-WPM | Microsoft Learn, WriteProcessMemory, https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-writeprocessmemory ("The entire area to be written to must be accessible, and if it is not accessible, the function fails.") | 13.2 |
| MSL-PROT | Microsoft Learn, Memory Protection Constants, https://learn.microsoft.com/en-us/windows/win32/memory/memory-protection-constants (`PAGE_WRITECOPY`: "An attempt to write to a committed copy-on-write page results in a private copy of the page being made for the process") | 13.2 |
| KB286705 | Microsoft KB 286705, "HOW TO: Script Compatibility Layers in Windows XP" (Rev 4, 2006), mirror https://mskb.pkisolutions.com/kb/286705: "set __COMPAT_LAYER=[!]layer_name1 [layer_name2 ...]"; "[!] Layers should not be added to existing compatibility fixes in the database files"; "To disable the compatibility layer … set __COMPAT_LAYER="; "the compatibility layer is passed on recursively to any other process that might be spawned" | 13.3 |
| MSL-CP | Microsoft Learn, CreateProcessW, https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createprocessw ("If this parameter is NULL, the new process uses the environment of the calling process"); Environment Variables, https://learn.microsoft.com/en-us/windows/win32/procthread/environment-variables ("By default, a child process inherits the environment variables of its parent process") | 13.3 |
| ROS-SHIM | ReactOS `dll/appcompat/apphelp/shimeng.c` `SeiSetLayerEnvVar` ("Propagate layers to child processes"), `SeiBuildShimRefArray` (joins every applied layer, registry, database and environment, with spaces); commit r75262, "Propagate applied layers to child processes by setting the env var __COMPAT_LAYER" (https://github.com/reactos/reactos/blob/master/dll/appcompat/apphelp/shimeng.c) | 13.3 |
| WRK-TRAP | WRK `base/ntos/ke/i386/trap.asm` `_KiTrap03` (`mov eax, BREAKPOINT_BREAK`; ECX and EDX become parameters 2 and 3; `mov ecx, 3`; `CommonDispatchException`), `kimacro.inc` `ENTER_TRAP` (ECX loaded with the current KTHREAD), `exceptn.c` (`case STATUS_BREAKPOINT: ContextFrame.Eip--`) | 13.4 |
| ROS-TRAP, WINE-SIG | 12.1 (ReactOS `KiTrap03Handler` → `KiDebugHandler(TrapFrame, BREAKPOINT_BREAK, 0, 0)`; Wine `TRAP_x86_BPTFLT`: 3 parameters, all 0, "FIXME") | 13.4 |
| RK-SFC | Windows 98 Resource Kit `build/rskt/wrkc27_2.htm`, "More Information about System File Checker": "There are files created during Windows 98 Setup that cannot be found by System File Checker Extract … files such as Control.ini, Exchange32.ini, and Msbatch.inf are not found" | 13.8 |
| RK-WIN | 12.1 (Setup writes Win.ini and adds entries to it) | 13.8 |

### 13.2 Item 1 (M1): WriteProcessMemory to an execute page, in the kernel

- **What NT does.** `NtWriteVirtualMemory` never changes a protection: it
  probes the target for writing and copies (WRK-RW); a write to a
  `PAGE_EXECUTE_READ` page faults. KERNEL32's `WriteProcessMemory` opens the
  page for the call (`NtProtectVirtualMemory` to `PAGE_EXECUTE_READWRITE`,
  which an image or copy-on-write view turns into `PAGE_EXECUTE_WRITECOPY`),
  writes and restores (ROS-PROC, WINE-MEM). The write to a WRITECOPY page
  makes a private copy (MSL-PROT, WRK-PROT).
- **CiukiOS, round 8.** KERNEL32's round-7 VirtualProtect pair is gone
  (`sdk/win32/kernel32/core.c`, `nt_write_executable` removed): KERNEL32 makes
  one `W32_S_WRITE_MEMORY` call. In an NT-version process the kernel
  (`src/kernel/proc/win32/system.c` `nt_exec_span`, `nt_store`) writes the
  bytes of the destination's first region when that region is committed
  `PAGE_EXECUTE` or `PAGE_EXECUTE_READ` (NOCACHE ignored) through private
  frames, without changing any protection:
  - `ua_pin_private` (`src/kernel/proc/uaddr.c`) is a mutation pin while it
    works: it holds off new pins, metadata changes and faults of the range,
    gives every page its private frame and then becomes an ordinary pin.
    Private memory gets its frame from `resolve_page` (a supervisor write
    breaks a zero or shared frame). A view page goes through
    `w32_view_private` (`sections.c`): a copy-on-write view's page takes its
    credit (committed now when the view had none, as an image page without
    write permission) and the private copy keeps the extent's protection.
  - `ua_pin_store` copies into the pinned frames through the kernel's direct
    map and bumps the frame's dirty epoch, as a write fault does.
  - The rest of a range beyond the first region keeps the ordinary write pin
    (a writable tail is written; a read-only tail answers 299, as before).
- **Busy pages (corrected in round 9, review H1; 14.2).** Round 8 wrote here
  that a busy view (an image page-in, an unmap, a protection change) was
  waited for in 1 ms sleeps and that process exit cancelled the wait. Both
  statements were wrong: a page-in and VirtualProtect raise the view's
  `active` count, which this path never waits on, so `busy` meant only "being
  unmapped"; and that wait, made under the write's transaction (mutation)
  pin, never ended, not even for a process stop, because the unmap waits for
  that very pin. Since round 9:
  - a view being unmapped answers 299 at once (`w32_view_private`), after
    the copy-on-write check, so a shared view answers 299 for its own reason;
  - another task's prepared pin on a view page that still maps the shared
    frame (that pin debited the shared frame; the copy must not replace it
    under the pin) is waited for with no pin of the range held, in 1 ms
    sleeps, and the transaction then starts again (`ua_pin_private`); the
    wait ends when the process is stopping (299);
  - the caller's own pins and a context that cannot sleep answer 299;
  - under the transaction pin only page-ins and frame waits remain
    (I/O- or reclaim-bounded, ended by a process stop where they loop).
- **No writable window.** No PTE gains `PTE_W` and no protection is changed,
  so other threads never see the page writable and there is nothing to
  restore on any path. A protection change between the query and the pin
  answers 299 (the span is queried again under the pin).
- **Not changed:** a guard page keeps 299, as does a `PAGE_READONLY` or
  `PAGE_NOACCESS` page (NT answers 998: 12.4, decision R7.5). Windows 98
  processes keep round 6's answers.
- **Host cases** (`tests/host/win32/kernel_core_test.c`, "PASS fx-safedisc
  round 8 process memory"): Windows 98 process 299; private memory, busy
  (another task's prepared pin) on the first step, then written with
  `PAGE_EXECUTE_READ` kept; a code move inside one page; a read-only tail 299
  and nothing written; a copy-on-write view with a foreign pin on its last
  page (the "restore" step of round 7), its credits used once (round 9: the
  hand-set busy view of round 8 is replaced by the production unmap of 14.2); a shared non-COW view 299; an image `.text` page (0x60000020)
  written privately, its credit committed and the section unchanged after a
  remap. KERNEL32's model (`kernel32_core_upper.c`) checks one kernel call and
  no protection query or change.

### 13.3 Item 2: compatibility layers pass to child processes

- **What Windows XP does.** A layer set with `__COMPAT_LAYER` passes to every
  process its process starts, because the child inherits the environment
  (KB286705, MSL-CP); `set __COMPAT_LAYER=` removes it. ReactOS's shim engine
  also sets the variable to the layers it applied from the registry or the
  database (ROS-SHIM). No Microsoft document says that a database-applied
  layer is propagated; this round follows ReactOS for the layers CiukiOS
  applies, as the directive asks.
- **CiukiOS.** `sdk/win32/ntdll/shim_start.c` `shim_layers`, right after the
  shim entry is chosen:
  - The tokens of the variable (case-insensitive name, space-separated,
    `!` stripped) that are CiukiOS layer shims (`W32_SHIM_LAYERS`:
    `version@1(...)`, `secdrv@1`) are taken when the process's own entry does
    not set them; the entry wins. Other tokens (`Win95`, `RunAsInvoker`, …)
    are kept untouched and mean nothing here; `!` (KB286705: no database
    fixes in addition) is not implemented (R8 decisions).
  - `ciuki_w32_compat.inherited` (new field; the record grows from 928 to 932
    bytes, `abi_layout_test.c` rows) holds the inherited mask; the kernel
    refuses an inherited bit outside the mask or outside `W32_SHIM_LAYERS`
    (`diagnostics.c`).
  - When the process's own layers differ from the variable's, the start
    environment block (PEB `ProcessParameters->Environment`) is rebuilt with
    `__COMPAT_LAYER=<foreign tokens> <layers>` (e.g.
    `version@1(xp) secdrv@1`), bounded by kernel32's 32767-character block;
    KERNEL32's `CreateProcess` with a NULL environment passes it to the child.
    A child given an environment without the variable inherits nothing.
- **Selectable by any program (round 9, review L1).** As on Windows XP, the
  variable is not limited to the title's descendants: any program started
  with `__COMPAT_LAYER=version@1(xp) secdrv@1` (for example from a console
  after `set`) gets these two layers, and with them the NT-version kernel
  behaviours (WriteProcessMemory, int3, int 2Dh, OutputDebugString), the
  `\\.\Secdrv` and SCM answers and the `SECDRV.SYS` copy rule. No other
  shim is taken from the environment, the kernel refuses an inherited bit
  outside the set's own layers, and no privilege boundary is crossed (14.4).
- **The start record:** `[win32] start pid=… exe=… pe=… shims=… inherited=…
  tick_ms=…`, e.g. `shims=version@1(xp),fpu-cw@1(895),secdrv@1
  inherited=version@1(xp),secdrv@1`. SafeDisc's engine and cleanup children
  (`_de4acf.tmp`, `_f51e43.tmp`) of a `version@1(xp)` `gta3.exe` now run as XP.
- **Host cases** (`tests/host/win32/shims/shims_test.c`, "PASS fx-safedisc
  round 8 __COMPAT_LAYER"): a shimmed parent sets the variable; its child
  inherits `version@1(xp)` and `secdrv@1`, recorded as inherited; an entry of
  its own wins; an unshimmed parent's child, and a child whose variable was
  cleared, get nothing; foreign tokens are kept; a non-layer shim is never
  inherited. `kernel_core_test.c` ("start record") checks the refusal and the
  record.

### 13.4 Item 3: int3's parameters

An NT-version process's `int3` record has 3 parameters: `BREAKPOINT_BREAK`
(0), ECX and EDX (WRK-TRAP), with the context EIP at the `int3` byte (round
7). WRK's second parameter is the ECX that `ENTER_TRAP` loaded, the current
KTHREAD's address; CiukiOS gives the user's ECX, as the directive says, and
never exposes a kernel address (ReactOS gives 0, Wine 0). Windows 98
processes keep 0 parameters. Host check: "PASS fx-safedisc round 8 int3
parameters".

### 13.5 Item 4 (L1): the KUSER tick multiplier

`w32_shared_init` no longer sets `tick_count_multiplier`; `w32_shared_publish`
writes the tick fields, a compiler barrier, then the multiplier
(`counter.c`). KERNEL32's `GetTickCount` keeps reading the syscall while the
multiplier is 0, so it never reads the page's tick 0. Host checks:
`kernel_core_test.c` (a fresh page reads multiplier 0 until the first
publish) and `tick_shared_test.c` (the model publishes in the same order).

### 13.6 Item 5 (L2): the MIDI diagnostic

`mciseq.c` reports a format-0 file that declares other than one track with
`w32_diag("warning", "winmm.dll", "midi-format0-track-count")`. The kernel's
diagnostic gate keeps only known events (`diagnostics.c`; an `audio` event
is dropped), so it logs `[win32] warning check=midi-format0-track-count
module=winmm.dll pid=… tid=…`, at most 64 warnings per process. The title's
`OutputDebugStringA`, its last error and the `site=OutputDebugString` record
are not touched. Host checks: `classaudit_midi.c` (the loader's three
diagnostics, `OutputDebugStringA` aborts) and `kernel_core_test.c` ("MIDI
record": the warning is logged, an `audio` event is not).

### 13.7 Item 6 (L4): the TEB thread id

`sdk/win32/include/w32/teb_thread.h` defines `W32_TEB_THREAD_ID` (0x24) and
`w32_teb_thread_id()`, the `fs:[0x24]` read the inline USER/GDI lock uses
(`u32_self`, `gdi_self`). `ntdll.h` asserts
`offsetof(struct w32_teb, ClientId.UniqueThread) == W32_TEB_THREAD_ID`;
`abi_layout_test.c` asserts the constant. `tests/host/win32/teb_thread_test.c`
(32-bit, an LDT FS selector on a host TEB) runs the production read, then
`u32_self` and `gdi_self`, against `NtCurrentTeb()->ClientId.UniqueThread`.

### 13.8 Item 7: WIN.INI is user data

Windows 98 Setup creates WIN.INI and programs write it (RK-WIN); System File
Checker cannot restore such Setup-created INI files (RK-SFC). The catalogue
now says so (`docs/design/add-remove-programs.md`, "User-data records"):
`config/cd-components.json` gives the `windows` row
`"user_data": ["/WINDOWS/WIN.INI"]`; `scripts/setup_components.py` validates it
and writes `U<TAB>windows<TAB>/WINDOWS/WIN.INI` after the `F` records (the `F`
numbering and `SFC.CMP` bits do not move; the native-layout projection maps
it). Control Panel installs it only when absent, never verifies or removes it
and keeps it out of the row's count and state, so a profile write no longer
makes "Windows application support" refuse with `-EBUSY` (R7.5 decision 6).
SFC accepts `U` records; WIN.INI stays outside `SFC.LST`; the kernel's
component job ignores non-`F` records. Host cases: `test_setup_components.py`
(`test_user_data_records`, the lifecycle's "PASS fx-safedisc round 8 user
data"), `system_services_test.c` ("PASS fx-safedisc round 8 SFC").

### 13.9 Item 8: the log schema

`apps/hwreport/log_schema.inc` is regenerated with `python3 -B
scripts/gen_log_schema.py` (then `--check`). Against the parent's schema
(`--list`): the `[midi]` tag is gone (the record is now a `[win32] warning`),
the start record has `inherited=`, declared as a shim list like `shims=`
(`("win32", "inherited"): "path"` in the generator's `DECLARED`).

### 13.10 L3, recorded

NT's KERNEL32 asks `NtProtectVirtualMemory` for `PAGE_EXECUTE_READWRITE`
(ROS-PROC). For a view that is neither an image nor copy-on-write,
`MiIsPteProtectionCompatible` allows that only when the view was mapped
`EXECUTE_READWRITE`, and `MiSetProtectionOnSection` keeps it read-write (its
WRITECOPY conversion is for image and copy-on-write views only), so the write
lands in the shared section; a view mapped `EXECUTE_READ` answers
`STATUS_SECTION_PROTECTION` and WriteProcessMemory fails (WRK-PROT,
`MmCompatibleProtectionMask`). Wine's KERNELBASE asks `PAGE_EXECUTE_WRITECOPY`
for every mapped view instead (WINE-MEM). CiukiOS now answers 299 for both
kinds of shared non-COW view: round 7's KERNEL32 pair wrote the shared bytes
(review L3), round 8's kernel path refuses them. Matching NT for an
`EXECUTE_READWRITE`-mapped view means writing the shared section again
(report R8.5). SafeDisc's writes go to its image and private memory.

### 13.11 To read after the next trial

As 12.7, and in addition:

1. The SafeDisc children's start records: `inherited=version@1(xp),secdrv@1`.
2. `site=WriteProcessMemory … error-0` for the title's own code, with no
   VirtualProtect records around it.
3. Any `[win32] warning check=midi-format0-track-count`.

## Review (round 8)

The independent review of round 8 (`925193994`), as written to `build/codex/safedisc8rev-review.md`
(verdict SHIP WITH FIXES; H1 blocks the merge). Appended unchanged in round 9, except for the heading
levels; round 9 (section 14) fixes H1, L1, L2, L3 and N2 and records the others.

Written 2026-12-10 00:55 CET. This is a read-only review of `wt/safedisc` commit `925193994` against its parent `b9ccea3f7`.
Inputs: AGENTS.md, the directive `docs/directives/fx-safedisc.md` (round 8), the earlier review
`build/codex/safediscrev-review.md`, the report `build/codex/safedisc-report.md` (round 8) and validation section 13.

No tracked file was edited. Nothing was staged or committed, no QEMU or image build was run, and nothing was published.
Scratch files are in `build/codex/safedisc8rev/`: the probe source, its diff against the tracked test, the build script and
the output. The probe binary was deleted.

### Verdict

**SHIP WITH FIXES.** H1 must be fixed before the merge into main and before any trial image. Without that fix the
answer is **DO NOT SHIP**, because the new kernel path can leave a process that cannot be terminated. The fix is small
and local (see H1). Everything else is low severity or a nit and can follow.

Fixed correctly:
- **Inheritance.** `__COMPAT_LAYER` inheritance is sound:
  - only the two layer shims can pass;
  - a child can drop them;
  - the kernel bounds the `inherited` field;
  - no privilege boundary is crossed.
- **The 932-byte record** is consistent in the kernel, the sysroot copy, NTDLL and `abi_layout_test`.
- **WIN.INI user data** is handled consistently by Setup's `U` records, Control Panel, SFC, the kernel job and the image
  and CD catalogue checks. `F` numbering and the SFC bits are unchanged.
- **Smaller items:** int3, the tick multiplier and the TEB thread-id assert are correct.

### Findings, by severity

#### H1 (High, confirmed by a host probe): `w32_view_private` waits on `v->busy` while holding a mutation pin, which deadlocks against `UnmapViewOfFile`, and the wait ignores process termination

**The lock cycle:**
- **Writer (thread A).**
  - `src/kernel/proc/win32/system.c:274` calls `ua_pin_private`.
  - That function pushes a *mutation* pin over the destination at `src/kernel/proc/uaddr.c:1651`. The pin stays a
    mutation pin until `:1672`.
  - For a view page that is not yet private it calls `w32_view_private` (`uaddr.c:1659`).
  - `w32_view_private` (`src/kernel/proc/win32/sections.c:380-391`) loops on `task_sleep_ms(1)` while `v->busy`. It
    leaves only on `u->closing`, `preempt_holds` or a NULL `g_current`.
- **Unmapper (thread B).**
  - The only writer of `v->busy` is `unmap_view` (`sections.c:597`).
  - That function then calls `ua_w32_release` (`:605`), which calls `pinned()` (`uaddr.c:2157`).
  - `pinned()` calls `wait_metadata` (`uaddr.c:1031` → `:42-55`). That function sleeps for as long as another task holds
    an overlapping mutation pin, and it too checks only `u->closing`.
- **Result.** A waits for B to clear `busy`, and B waits for A's mutation pin. Neither loop ever ends.

**Why the process cannot be terminated:**
- `task_kill` of a thread inside a syscall only calls `proc_stop` (`src/kernel/core/task.c:1702`). It relies on the
  thread noticing `PROC_STOPPING`, and neither loop checks it.
- `u->closing` is set only in `ua_destroy` (`uaddr.c:1965`), which panics if any pin is still live (`:1962`). So
  `closing` can never be set while A's pin exists.
- Result: TerminateProcess or End Task never completes, the process's memory and views leak, and anything that waits for
  the process to exit (log-off, shutdown) waits forever.

**Reachable interleavings, both confirmed on the host:**
1. **Copy-on-write view (image or `FILE_MAP_COPY`).**
   - Thread A's NT-version WriteProcessMemory reaches the page after any sleep inside `ua_pin_private`: another task's
     pin on the page (`pin_wait_prepared`), a commit wait in `ledger_commit`, the `kpreempt_point` every 16 pages, or a
     page-in of an earlier page of another view in the range.
   - During that sleep thread B calls UnmapViewOfFile (or FreeLibrary) on the same view.
   - B passes `unmap_view`'s `busy || active` admission, because A has not touched that view yet. B then sets `busy` and
     blocks in `pinned()`.
2. **Shared, non-COW view (a file mapping made `PAGE_EXECUTE_READ`).**
   - `w32_view_private` checks `busy` *before* `!v->cow` (`sections.c:393`), so a write whose correct answer is an
     immediate 299 also waits.
   - Here A needs no sleep of its own. B's `view_flush` (file I/O) runs with `busy` set, A starts and enters the loop,
     and B then blocks on A's pin.

**Host evidence.** `build/codex/safedisc8rev/kernel_core_probe.c` is a copy of `tests/host/win32/kernel_core_test.c` with
two added cases (`probe.diff`). `probe.sh` builds it with the runner's exact clang command (captured by `capture.py`)
under `nice -n 19` and `timeout 900`. Build exit 0, run exit 0, `w32 core: checks=715719 PASS`. Probe output:

```
PROBE unmap-deadlock: b_admitted=1 b_blocked_on_A_mutation_pin=1 stage=2 spins_after_PROC_STOPPING=1000 ... error=0 result=4
PROBE2 non-cow unmap-deadlock: b_blocked_on_A_mutation_pin=1 spins_after_PROC_STOPPING=1000 error=299
```

How the probe works:
- B's steps are the real ones: `view_at`, the admission test, `busy = true`, `view_flush`, and the `wait_metadata`
  overlap test.
- After B "blocks", the probe sets `p->state = PROC_STOPPING`.
- `w32_view_private` kept sleeping 1000 times and never returned. The probe then clears `busy` by hand so the run can
  finish.
- In PROBE2 the final answer is 299 anyway, so the wait achieved nothing.

**Why the existing tests miss it:**
- The round-8 case in `kernel_core_test.c` ("PASS fx-safedisc round 8 process memory") sets `r8_view->busy = true` by
  hand and clears it from the sleep hook. Production never reaches that state: `busy` comes only from an unmap, and
  that unmap is itself waiting on the writer's pin.
- Validation 13.2 (`docs/validation/fx-safedisc.md:1714-1719`) says a view is busy for "an image page-in, an unmap, a
  protection change" and that "Process exit cancels the wait". Both claims are wrong:
  - page-in and VirtualProtect raise `v->active`, which `view_access` does not wait on;
  - only `pin_wait_prepared` honours `PROC_STOPPING`, through `fault_cancelled`.

**Suggested fix.** In `w32_view_private`, check `!v->cow || !v->credits` first. Then on `v->busy` return `-EBUSY` at once
(answer 299) instead of waiting.
- `busy` only ever means "this view is being unmapped". NT gives a write that races the release of its region a partial
  copy or an access violation, never a wait.
- Review M1's spurious failure came from `v->active` during a page-in, and that is unaffected: `view_access` never waits
  on `active`, and `w32_view_protect` refuses rather than waits.
- If a wait is kept anywhere under the mutation pin, it must test `fault_cancelled(u)` as `pin_wait_prepared` does. That
  alone is not enough, though: the live process would still hang until it is killed.
- Replace the hand-set-busy test with the real interleaving: the probe's two cases expecting 299 and no spin.
- Correct validation 13.2.

#### L1 (Low): the NT-version and `secdrv@1` paths are now opt-in for any program through the environment, and three documents still say otherwise

**Where:** `sdk/win32/ntdll/shim_start.c` (`shim_layers`). Stale statements:
- `docs/validation/fx-safedisc.md:655`: "An unprotected program never sees the device";
- `assets/win32/SHIMS.INI:78`: "any other program, and this one's child processes, see Windows 98";
- `assets/win32/SHIMS.INI:4`: "Behavioral changes require a shim version bump and requalification". `version@1` and
  `secdrv@1` now propagate without a bump.

**What changed:** a user who runs `set __COMPAT_LAYER=version@1(xp) secdrv@1` in a console gets those shims in any Win32
program started from it. That program receives:
- the NT-version kernel behaviours: the kernel WriteProcessMemory path (and H1), int3 and int 2Dh, OutputDebugString;
- the `\\.\Secdrv` answers, the SCM's Secdrv answers and the `SECDRV.SYS` exemption from the driver-destination refusal
  (`src/kernel/proc/win32/files.c:1642`).

This is how Windows XP behaves (KB 286705), and I found no privilege crossing:
- `layer_token` admits only tokens whose mask is a subset of `W32_SHIM_LAYERS`.
- The kernel refuses `inherited` bits outside `mask` or outside the layers (`diagnostics.c:673`).
- `secdrv_file` lifts only the driver-destination refusal. `protected_path` (the ACLs) is checked first (`files.c:1628`),
  so a Standard user still cannot write `C:\WINDOWS\SYSTEM\DRIVERS`, and CiukiOS loads no Windows driver.
- `io-pit`, `io-gameport` and every other non-layer shim cannot be inherited.
- A Standard user's child gains nothing it could not get by running the program itself.

**Fix:**
- Update the three statements above.
- Record in validation section 13.3 and the security table that the layer shims are environment-selectable by any
  program, as on XP.
- Have the lead confirm the `SHIMS.INI` version-bump rule, or bump the shims.

#### L2 (Low): the kernel ignores `ciuki_w32_compat_args.bytes`, so the 928→932 change makes a stale NTDLL's record read 4 bytes past its buffer

**Where:** `src/kernel/proc/win32/diagnostics.c:670` (`copy_from_user(&c, a->settings, sizeof(c))`, with `a->bytes`
unchecked). NTDLL sends `.bytes = sizeof(*settings)` (`sdk/win32/services/ciuki.c:239-241`).

**Scenario:** a round-7 NTDLL with a round-8 kernel (a partial update, or a payload staged by hand) allocates 928 bytes.
The kernel copies 932 bytes:
- the extra 4 bytes come from the next heap object, or the copy faults;
- the result is a random `INVALID_PARAMETER` (garbage `inherited`) or `ACCESS_VIOLATION` at process start.

Report R8.6 says there is "no size field on this call"; there is one, it is just not checked.

**Fix:** in action 2, `if (a->bytes != sizeof(c)) return W32_STATUS_INVALID_PARAMETER;` before the copy, and add a host
case.

#### L3 (Low, defence in depth): the private-memory branch of `ua_pin_private` writes with supervisor rights and checks neither `e->maximum` nor `w32_locked`

**Where:** `src/kernel/proc/uaddr.c:1663` (`resolve_page(u, va, true, true)` skips the extent's `prot` and `maximum`). The
only protection gate is `nt_exec_span` (`system.c:151`), which checks the Win32 protection.

**Today this is safe.** Every UA_W32 private-type area is one of:
- `w32_vm_alloc` memory, with maximum RWX, which the owner could VirtualProtect to writable anyway;
- a `w32_map_system` area (TEB, emergency stack), which is locked and `PAGE_READWRITE`, never execute.

KUSER and the queue-status page are `MEM_MAPPED`, read-only and locked, so they never reach this branch.

**Scenario (future):** a kernel-owned read-only private area marked `PAGE_EXECUTE_READ` (for example a shared code
thunk) would become writable through WriteProcessMemory, because this path bypasses the maximum protection that
`ua_pin(…, true)` enforces.

**Fix:** in the `object_area(e)` case, refuse (`-EACCES`) when `!(e->maximum & PROT_WRITE) || e->w32_locked`.

#### Nits

- **N1: int3 parameter 1** (`src/kernel/proc/win32/exception.c:171-176`).
  - In an NT-version process the record has the user's ECX in `information[1]`. NT's KiTrap03 passes a KTHREAD address
    (always ≥ 0x80000000), and ReactOS and Wine pass 0.
  - No kernel address leaks, which is correct.
  - If a later trial shows the protection checking `information[1]`, a fixed system-range constant would match NT's
    shape without exposing anything. This is report decision R8.5.1; no change is needed now.
- **N2: user-data drift** (`scripts/setup_components.py:74-94`).
  - A `user_data` path that names no payload silently produces no `U` record. The file would then be verified and
    removed again as an ordinary `F` file if the payload came back under a different case or path.
  - Raise when a declared user-data path is not among the row's payload records.
- **N3: kernel TEB writer** (`src/kernel/proc/win32/personality.c:61-62`).
  - The kernel writes the thread id positionally (`prefix[9]`, offset 0x24). Nothing ties it to `W32_TEB_THREAD_ID`.
  - The SDK asserts the struct offset, but changing the struct and the constant together would go unnoticed by the
    kernel. Add `_Static_assert(9 * 4 == 0x24, …)` beside `prefix`, or a shared abi.h constant.
- **N4: still open from the earlier review (its N2).** `counter.c` still publishes NT 5.1 in KUSER to every process,
  including a `version@1(nt4)` or `(2000)` process. Inheritance makes such processes slightly more likely; this is
  informational.
- **N5: `!` in `__COMPAT_LAYER`.** "No database fixes in addition" is not implemented, and a `!` before a layer token is
  silently dropped when the variable is rewritten. This is report decision R8.5.2.

### Status of the earlier review's findings

| ID | Status | Notes |
| --- | --- | --- |
| M1 | **Fixed by design, with a new defect** | The KERNEL32 VirtualProtect pair is gone (`kernel32/core.c` makes one call). No PTE gains `PTE_W`, nothing needs restoring, private copies are correct and the accounting is correct. But the new busy wait introduces H1. |
| L1 | Fixed | `w32_shared_init` no longer writes the multiplier. `w32_shared_publish` stores the tick fields, a compiler barrier, then the multiplier (`counter.c:74-84`). IA-32 store order makes it visible last. The reader reads the multiplier first. A fresh section page (zeroed by `section_page_fill`) reads 0 until the first publish. |
| L2 | Fixed | `mciseq.c` uses `w32_diag("warning","winmm.dll",…)`. The `audio` gate gap is pre-existing (R8.5.4). |
| L3 | Recorded and changed | A shared non-COW view now answers 299 instead of writing the shared section (validation 13.10). |
| L4 | Fixed | `w32/teb_thread.h` and the `ntdll.h:142` assert. `abi_layout_test` checks the constant. `teb_thread_test.c` runs the production FS read on an LDT TEB, and the `ClientId`-swap mutant fails to compile (R8.3 B9). Kernel side: N3. |
| N1 | Fixed | count 3, `{0, ECX, EDX}`, under `nt_version` only (`exception.c:171`). |
| N2 | Open | N4 above. |
| N4 | Fixed | `gen_log_schema.py --check` exits 0 on 925193994 (re-run here). |

### The lead's checks

#### 1. Kernel WriteProcessMemory copy

**Own process only.** `system.c:259-261` refuses any handle whose object id is not the caller's pid (error 5), and
`u = t->process->memory`.

**Never writes another process's page or a shared section it should not:**
- `ua_pin_private` requires `e->kind == UA_W32` and not `preparing`.
- A view page that is not yet private goes through `w32_view_private`:
  - a non-COW view gets `-EACCES` → 299;
  - a COW view takes its credit, and `view_access(…, write=true, own=true)` copies the section frame into a new
    `MM_USER_PRIVATE` frame and binds it with `ua_w32_bind(…, shared=false)`. That gives `PTE_OWN` without
    `PTE_SHARED`, and `PTE_W` only if the extent's `prot` has `PROT_WRITE`;
  - the section frame and other processes' PTEs are untouched.
- Builtin DLL image views (above `CIUKI_W32_APP_LIMIT`) are COW, so a write patches only the caller's copy. That was
  already possible through VirtualProtect (`view_protect_inner` allows WRITE on image views).
- KUSER (`sections.c:1460-1474`) and the queue-status page are `PAGE_READONLY`, `w32_locked` and not views, so
  `nt_exec_span` returns 0 and VirtualProtect cannot make them executable.
- Private memory: L3.

**Busy-wait bound and process stop:**
- `pin_wait_prepared` (`uaddr.c:1628`) ends on `fault_cancelled` (closing or `PROC_STOPPING`). Its wait lasts as long as
  another task's pin; I found no cycle.
- `w32_view_private`'s loop is neither bounded nor ended by a process stop, and it deadlocks with an unmap: H1.

**Accounting:**
- A missing credit is committed (`ledger_commit`, or `ledger_promise` without a ledger) and set to `COW_PROMISE`,
  mirroring `view_protect_inner`.
- `view_access` consumes the credit (`UINT32_MAX`, `cow_credits--`).
- When `view_access` fails, the credit stays `COW_PROMISE`, and `view_free` releases it. Nothing leaks.
- `ua_pin_private` takes `d->pins++` on the private frame, and `ua_unpin` retires that count through the same PTE.
- A refused re-query or tail pin leaves pages privatized but unwritten. That costs memory only.
- `ua_pin_store` bounds-checks the range against the pin, writes only `PTE_P|PTE_OWN` non-shared frames and advances
  `dirty_epoch`.

**Order:** the destination's private pin comes before the source pin, so a code move inside one page reads the private
copy.

#### 2. `__COMPAT_LAYER` inheritance

**Only layer shims pass.** `layer_token` accepts printable tokens under 64 bytes that `w32_shim_list` parses (it zeroes
its output) with a mask that is a non-empty subset of `W32_SHIM_LAYERS` (0x2001). Everything else is kept verbatim as a
foreign token.

**The entry wins.** `inherited = layer_mask & ~w32_shims.mask`, and the version is taken only when inherited.

**A child can drop the shims:**
- an empty or absent variable gives `inherited = 0`;
- a CreateProcess child with its own environment block gets nothing;
- `shims_test.c` covers both cases.

**Environment rebuild:**
- The length arithmetic matches the copy loops, both with and without an existing entry.
- The block is bounded by 32767 characters, as KERNEL32 bounds it.
- The old block is not freed; KERNEL32 frees only its own `owned_env`.
- The rebuild runs before any DLL initializes, so KERNEL32's live reads of `ProcessParameters->Environment` see it.

**Security:** no boundary is crossed (L1). The kernel validates `inherited` against both the mask and the layers.

**Start record:**
- `inherited=` is built from the same `names[]` and version table as `shims=`, in a 40-byte buffer; the longest value,
  `version@1(2000),secdrv@1`, is 24 bytes.
- The unconfigured stop record prints `inherited=` empty.
- The schema declares it as a path list.

**928 → 932 bytes:**
- The kernel and sysroot `w32_diagnostics.h` are identical (diffed).
- `_Static_assert(... == 932)` holds.
- `abi_layout_test.c` has rows for the size, the alignment and every offset including `inherited` at 928.
- NTDLL passes `sizeof(*settings)`.
- No other copy of the old size exists (searched for 928).
- `struct w32_shim_match` embeds the record only process-locally.
- Gap: L2.

#### 3. WIN.INI as user data

**Setup and image build** (`scripts/setup_components.py`):
- validates `user_data` (exact paths inside the row's own paths);
- writes `U` records after all `F` records, so `F%07u.BIN` numbering and the `SFC.CMP` bit indices do not move;
- refuses a row that would contain only user data;
- projects the `U` path for the native layout.

`stage_cd` regenerates the catalogue and compares it byte for byte, so the image and CD checks accept it.

**Control Panel** (`apps/control/components.c`):
- `U` must follow the `F` records, name a file of the same row, and appear at most once;
- the file leaves the row's count and size;
- `list`/`retry` skip it;
- install copies it only when absent (presence only, never hash-checked), and the CD source's digest is still verified;
- removal skips it.

**SFC** accepts `U` and never reads WIN.INI, which is not in `SFC.LST`.

**Kernel component job** (`syscalls_components.inc:22`) counts only `F` lines, so the indices agree. It works per file:
an add of an absent WIN.INI stages it and refuses with `-EBUSY` if the file appeared meanwhile.

The other catalogue users (the terminal's admin tools) go through `components.c`.

Not checked: how an update that changes `SETUP.LST` refreshes `SFC.CMP`'s catalogue hash. That is generic to every
catalogue change, not specific to this round.

#### 4. int3, the tick multiplier and the TEB assert

- **int3:** correct, under `nt_version`, with the context EIP at the int3 byte. Parameter 1: N1.
- **Tick multiplier:** valid only after the first publish (see L1 above). `secdrv_tick` reads `.low` without the
  multiplier; that is unchanged and consistent with what the title reads from the page.
- **TEB offset:** asserted in `ntdll.h:142` and `abi_layout_test.c`. The production `fs:[0x24]` read runs in
  `teb_thread_test.c`. Kernel side: N3.

### Host runs (this review; one at a time, `nice -n 19`, `timeout 900`)

| # | Command (worktree root) | Exit | Result |
| --- | --- | --- | --- |
| 1 | `python3 -B build/codex/safedisc8rev/capture.py build/codex/safedisc8rev/clang.json` | 0 | 22 clang commands captured |
| 2 | `bash build/codex/safedisc8rev/probe.sh` (the `test_kernel_core` command with the probe copy, `-iquote tests/host/win32`) | build 0, run 0 | `w32 core: checks=715719 PASS`, every round-8 PASS line, plus the two H1 probe lines above |
| 3 | `python3 -B scripts/gen_log_schema.py --check` | 0 | schema current |
| 4 | `python3 -B -m unittest tests.host.win32.shims.test_shims` | 0 | 2 tests OK |
| 5 | `python3 -B -m unittest tests.host.desktop.test_setup_components` | 0 | 6 tests OK |

Not re-run: `test_kernel32`, `test_media`, `test_system_services`, the ABI check and the production compiles. Their
logs are in `build/host/safedisc/r8/`. The host load average was about 8.7.

### Summary for the lead

| ID | Severity | File:line | Fix |
| --- | --- | --- | --- |
| H1 | High | `src/kernel/proc/win32/sections.c:380-393`; `src/kernel/proc/uaddr.c:1651,1659,2157,42-55`; `docs/validation/fx-safedisc.md:1714-1719` | Check COW first, then return `-EBUSY` on `v->busy` (no wait under the mutation pin); a host case with the real unmap interleaving (the probe); correct validation 13.2 |
| L1 | Low | `sdk/win32/ntdll/shim_start.c`; `docs/validation/fx-safedisc.md:655`; `assets/win32/SHIMS.INI:4,78` | Document that the layer shims are environment-selectable by any program, as on XP; confirm or bump per the database's rule |
| L2 | Low | `src/kernel/proc/win32/diagnostics.c:670` | Refuse `a->bytes != sizeof(c)` |
| L3 | Low | `src/kernel/proc/uaddr.c:1663` | Refuse private areas without `PROT_WRITE` in `maximum`, or `w32_locked` ones |
| N1–N5 | Nit | see above | optional |

**Verdict: SHIP WITH FIXES.** H1 blocks the merge and the next trial image; with H1 fixed the round can ship.

## 14. Round 9 (2026-12-10): the review of round 8

Directive "Round 9". Host evidence only; the commands and exit codes are in
`build/codex/safedisc-report.md` R9. "NT-version process" has 12's meaning;
"the transaction" is `ua_pin_private`'s mutation pin (13.2).

### 14.1 Sources (round 9)

| Key | Source | Used for |
| --- | --- | --- |
| WRK-RW | WRK v1.2 `base/ntos/mm/readwrt.c` (13.1). `MmCopyVirtualMemory` takes only `ExAcquireRundownProtection` on the other process (`STATUS_PROCESS_IS_TERMINATING` when that fails) and no address-creation, working-set or VAD lock. `MiDoMappedCopy` locks the source with `MmProbeAndLockPages` and writes the target with `ProbeForWrite` and `RtlCopyMemory` inside `try`; a fault returns the exception code (while probing) or `STATUS_PARTIAL_COPY`. Nothing in it waits for a region that another thread unmaps or frees. Mirror https://github.com/9176324/WRK. | 14.2 |
| KB286705, MSL-CP, ROS-SHIM | 13.1 (`__COMPAT_LAYER`: any process started with the variable gets the layers; children inherit it; `set __COMPAT_LAYER=` drops it) | 14.4 |
| RK-SFC, RK-WIN | 13.1 (WIN.INI is Setup-created user data) | 14.6 |

### 14.2 H1: no wait under the transaction pin

- **The defect (review H1).** Round 8's `w32_view_private` slept while
  `v->busy`. In that state the writer holds the transaction pin over the
  destination, and `busy` comes only from `unmap_view`. The unmap then waits
  for that pin in `ua_w32_release` → `pinned` → `wait_metadata`, so neither
  side could ever go on. Neither loop looked at `PROC_STOPPING`, and
  `u->closing` cannot be set while a pin lives, so End Task never finished.
  Round 8's own `pin_wait_prepared` slept under the same pin waiting for
  another task's ordinary pin.
- **The rule (round 9).** Every other mutation-pin holder refuses an ordinary
  pin instead of waiting for it (`pinned()`), while an ordinary pin's holder
  may wait for a mutation pin (`wait_metadata` at the start of its next pin,
  an unmap's release). The NT write now follows the same order:
  - **`w32_view_private`** (`src/kernel/proc/win32/sections.c`) never sleeps.
    It checks copy-on-write first, so a shared view answers 299 for its own
    reason, then answers -EBUSY (299) for a view being unmapped. This matches
    NT (WRK-RW): a write racing the release of its region gets a partial copy
    or an access violation, never a wait.
  - **`ua_pin_private`** (`src/kernel/proc/uaddr.c`), on another task's
    prepared pin of a view page that still maps the shared frame:
    - it drops the transaction; the pages made private so far stay private,
      which costs memory only, as NT's copy-on-write copy;
    - it sleeps holding no pin of the range until that pin is gone, or answers
      -EINTR when the process is being stopped;
    - it then starts again from `wait_metadata`.
  - The caller's own pin, and a context that cannot sleep, still answer 299.
- **Waits left under the transaction pin.** Only page-ins and frame waits
  remain (`resolve_page`, `view_access`). They are bounded by I/O or reclaim,
  and where they loop they end on a process stop (`fault_cancelled`): the
  same waits every fault and pin of the range takes. Every other round-8
  wait has been checked:

  | Wait (round 8) | Under the transaction pin? | Ends on process stop? | Round 9 |
  | --- | --- | --- | --- |
  | `w32_view_private` busy loop | yes | no | removed: -EBUSY |
  | `pin_wait_prepared` (another task's pin) | yes | yes | moved out of the pin |
  | `ledger_commit` for a missing credit | yes | (never sleeps) | unchanged |
  | `resolve_page` object busy, frame wait | yes | yes (`fault_cancelled`) | unchanged: a page-in |
  | `kpreempt_point` every 16 pages | yes | (a yield, not a wait) | unchanged |
  | `ua_pin` of the tail and the source (`system.c`) | no: the transaction is already an ordinary pin | as every `ua_pin` | unchanged |
- **upd13u (lead merge).** Its `w32_view_private` also waits for pagefile
  growth after a refused admission (`ledger_admit_wait`), and that wait runs
  under the transaction. It is bounded (`PAGER_COMMIT_WAIT_MS`, at most
  `LEDGER_ADMIT_ROUNDS`, it stops when a growth fails) and ends on a stop
  (`pager_commit_wait` `wait_cancelled`), so it can delay an overlapping
  unmap but not deadlock it. The proposed resolution and an option to move
  that wait out too are in `build/codex/safedisc9-upd13u-w32_view_private.c`
  (report R9.5).
- **Host cases** (`tests/host/win32/kernel_core_test.c`
  `test_safedisc_r9_unmap_races`, "PASS fx-safedisc round 9 unmap races"):
  - **The setup.** Task A is the test's context and makes the NT-version
    write through `w32_syscall`. Task B runs the production `w32_view_call`
    unmap in a `ucontext` coroutine, switched only at kernel service points.
    The third task's pin is a real `ua_pin`. Nothing is fabricated. The
    scheduling hook fails the moment A sleeps while it holds its transaction
    pin.
  - **Case 1 (copy-on-write view, the reviewer's interleaving 1).** B is
    admitted at A's preemption point after 16 private pages: B sets busy and
    blocks on A's pin. A answers 299 at page 17 without sleeping and writes
    nothing. Then B's release goes on and the view goes.
  - **Case 2.** A waits for another task's pin with no pin of the range held.
    B's unmap meanwhile ends, refused by that pin as every unmap of a pinned
    view is. Once the pin goes, A writes its private copy.
  - **Case 3.** The same wait ends with -EINTR when the process is being
    stopped.
  - **Case 4 (shared file view, the reviewer's interleaving 2).** B is inside
    its flush's file write with busy set. A answers 299 at once. B's flush
    writes the page's own bytes.
  - **Against the parent.** Each case fails with 925193994's `sections.c` or
    `uaddr.c` (report R9.3 B). Round 8's hand-set busy view is removed; its
    copy-on-write case keeps the foreign pin on the last page (one wait).

### 14.3 L2: the compat record's size

`w32_compat_call` (`diagnostics.c`) refuses settings whose `bytes` is not
`sizeof(struct ciuki_w32_compat)` (932) with `STATUS_INVALID_PARAMETER`
before it reads anything.

The reviewer's scenario was already refused one layer up. The syscall
dispatcher validates the record (`records.c` `w32_record_validate`:
`a->bytes != sizeof(struct ciuki_w32_compat)` for action 2), so a round-7
NTDLL's 928-byte record got -EINVAL and never reached the copy. The new check
covers direct kernel callers.

Host case "PASS fx-safedisc round 9 compat record size": 928, 936 and 0 bytes
are refused by both layers, and nothing is configured. The test's two direct
calls now pass action 2 and the exact size.

### 14.4 L1: layers are environment-selectable, as on Windows XP

Recorded in 13.3 ("Selectable by any program"), in 9.4's two rows (an NT
version and `\\.\Secdrv`), and in `assets/win32/SHIMS.INI` (the header and the
`gta3.exe` entry).

Any program started with `__COMPAT_LAYER` naming `version@1(...)` or
`secdrv@1` gets those layers, and the title's children inherit them, as on
XP (KB286705). The review found no privilege crossing:
- only the two layer shims can come from the environment, and the kernel
  refuses inherited bits outside the set's layers;
- `secdrv_file` lifts only the driver-destination refusal, after the ACL
  check (`files.c` `protected_path`), so a Standard user still cannot write
  `C:\WINDOWS\SYSTEM\DRIVERS`;
- CiukiOS loads no Windows driver.

The `SHIMS.INI` header now says that this selection is not a behavioural
change of the shims and bumps no version. The lead confirms or reverses that
(report R9.6).

### 14.5 L3: the supervisor write keeps the area's limits

`ua_pin_private` refuses with -EACCES (299):
- a locked area (`w32_locked`: `w32_map_system`'s TEB, emergency stack, PEB,
  process parameters and child records, KUSER and the queue-status page; all
  read-write or read-only, none an execute page today);
- private memory whose maximum protection lacks `PROT_WRITE`.

No current area is affected: every `w32_vm_alloc` reservation has maximum
RWX. Host case "PASS fx-safedisc round 9 supervisor write limits": the
extent is given each state, the write answers 299 and the page keeps its
bytes; with both lifted the same write succeeds.

### 14.6 N2: declared user data must have its payload

`scripts/setup_components.py` `catalogue` refuses a row in the catalogue
whose declared `user_data` path has no payload record ("optional user data
has no payload: windows /WINDOWS/WIN.INI"), instead of dropping the `U`
record. A row with no payload at all is still left out.

The image always stages `/WINDOWS/WIN.INI` with the Win32 builtins
(`build_image.py`), so the canonical catalogue is unchanged. Two host
fixtures that selected the `windows` row without WIN.INI now carry it:
`test_setup_components.py` (shared sources, manifest payloads) and
`scripts/test/cd_media_tests.py` `PAYLOAD`.

### 14.7 Not changed (recorded)

- **N1:** int3's parameter 1 stays the user's ECX (R8.5.1).
- **N3:** the kernel's positional TEB thread-id write (`personality.c`
  `prefix[9]`) has no static assert.
- **N4:** KUSER reports NT 5.1 to every process.
- **N5:** `!` in `__COMPAT_LAYER` is not implemented.

These are listed for the lead (report R9.6, R9.7).

## 15. Round 10: Secdrv protocol and the boot 162 debugger dialog

Research and implementation decision, 2026-12-10 (local date checked with
`date --iso-8601=seconds`). The directive supplies the boot 162 observations;
no game or disc bytes are used by the host cases.

### 15.1 Sources checked before completing the partial implementation

- [SafeDiscShim protocol implementation](https://github.com/RibShark/SafeDiscShim/blob/master/src/secdrv_ioctl.cpp),
  also readable as [upstream source](https://raw.githubusercontent.com/RibShark/SafeDiscShim/master/src/secdrv_ioctl.cpp).
  The directive's `nckstwrt/SafeDiscShim` URL was unavailable; the existing
  upstream is RibShark/SafeDiscShim. The prior round's pinned raw URL was
  also unavailable; this round checked the readable upstream source.
  Interface facts only, no code vendored.
- Laurent Pinchart's [Wine driver implementation and exception analysis](https://www.winehq.org/pipermail/wine-patches/2002-April/002146.html)
  (April 2002): historical driver operations, not evidence that every
  SafeDisc 2.51 check is identical to SafeDisc 1.3.
- [Wine bug 30155, comment 3](https://www.winehq.org/pipermail/wine-bugs/2012-March/316697.html):
  one IOCTL, 1300 input and 3096 output bytes. Bugzilla itself presents an
  anti-bot page; comment 6's disassembly was not independently retrieved
  this round. The existing section 9 cites it; no new conclusion relies on it.
- [ReactOS driver discussion](https://lists.reactos.org/hyperkitty/list/ros-general%40reactos.org/2003/11/?page=2):
  driver initialization creates Secdrv/AscKmd devices; it gives no definition
  of error 0x1D and no newer reply contract.
- [Wine 10.0 version_init](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/version.c#L513):
  the PEB receives the process's selected OS version.
- Microsoft [GetProfileString](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-getprofilestringa),
  [GetTickCount](https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-gettickcount),
  and [high resolution timestamps](https://learn.microsoft.com/en-us/windows/win32/sysinfo/acquiring-high-resolution-time-stamps):
  missing profile keys use the supplied default; uptime milliseconds and
  hardware counter cycles are different units. No protection-specific
  timing adjustment is justified.

### 15.2 Reply contract and decision

IOCTL 0xEF002407 input is 0x514 bytes: version DWORDs at 0/4/8,
command at 0xC, verification area at 0x10 (0x400 bytes), extra size at
0x410, extra data at 0x414. Output is 0x610 or 0xC18 bytes: version at
0/4/8, verification at 0xC (0x400 bytes), extra size at 0x40C, data at
0x410. The version answer is 4.3.86 regardless of the client version.

Historical 0x3C reads debug-register state (DR7 mask 0x500); 0x3D compares
the int 3/int 1 handler offsets; 0x3E initializes verification. The modern
4.3.86 contract returns fixed values 0x400, 0x2C8, 0x5278D11B respectively,
with a four-byte extra result. Verification words 1/2/3 are
0x4F190D3A/0xA82E94FD/0x3CBB7C84; word 0 XORs their aggregate
0xDB8CE543 with the shared kernel tick. Other bytes are left alone.

Later commands already implemented: 0x3F requires output 0xC18 and first
extra word <=0x60; 0x40 also requires two nonzero words and selects its
answer at second-word 0x80; 0x41 requires a nonzero low byte and leaves
the extra word untouched; 0x42 fails; 0x43 checks 0x98A64100 and index
0..7 except 4. Unsupported commands fail. Section 9 records their answers.

**Decision:** keep these reply semantics. Boot 162's 0x3E answer is the
published value, not evidence of a wrong answer. Add an independent literal
oracle for the logged buffer sizes, all written fields and untouched bytes,
client-version independence and tick wrap. A different constant or a
fabricated disc-success result would have no evidence. Neither is used.

### 15.3 OS differences to fix or measure

The partial implementation found a real version inconsistency:
`personality.c` initializes PEB+0xA4..0xB0 to 4.10.2222/platform 1 and
`w32_compat_call` previously left it there after accepting `version@1(xp)`.
Complete the update from the accepted layer, before guest entry, matching
GetVersionEx's existing table. No version layer leaves the default intact;
refused configurations must leave it intact too.

The clean default WIN.INI has no C-DILLA section. Preserve the observed
empty defaults for TESTMESSAGES and INTERACTIVE; test the actual profile
reader and its existing length-only records. Do not insert private keys.

Keep bounded protection records, add actual clock/cycle samples to their
checkpoints, and record only delivered page faults (code, EIP, fault address)
on a separate budget. Demand-paging faults the kernel resolves are excluded.
This distinguishes intentional SEH probes from debug exceptions without
changing delivery or reading protected bytes. Temporary module names with
`~` must survive the existing diagnostic token grammar.

### 15.4 Error 0x1D and evidential limit

Checking both supplied log ranges changes the premise: pid 29 opens
`SAFEDISC_ERROR_0000001D`, whereas pid 32 opens `SAFEDISC_ERROR_00000020`.
29 == 0x1D and 32 == 0x20. **Inference:** the suffix identifies the process
whose error-report mapping is being opened, rather than naming the error.
The OpenFileMapping failure is Win32 error 2 (no mapping); it reveals no
contents of an error report. No checked public primary source supplies an
internal error-name table or proves this inference independently. No name
for "error 0x1D" can honestly be assigned from these records.

Both runs have the same successful 0x3E answer and no recorded delivered
debug exception before the dialog. There is no evidence that 0x3E itself
caused it; intervening user-mode checks can choose the same dialog. The
failing branch remains unknown. A new owner-disc trial must determine
progress; host protocol cases cannot prove disc authentication.

### 15.5 Host evidence and remaining gates

The native Secdrv subset passes the full public command sequence and the
new literal oracle. Kernel-core (12 tests), shims, registry, device policy,
the 394-selector census, filesystem enforcement, ATA/ATAPI, ABI (5523
checks), registry-hive and the Windows 98 export behavior model pass.
After changing the suppression formatter to explicit literal categories
and regenerating `log_schema.inc`, the collector's 15 tests pass too:
clock numbers and suppression labels survive, while site/detail text keeps
the collector's existing redaction policy. Freestanding i686 compilation
passes with the canonical flags and 4096-byte frame warning limit.

These are sandbox H0 results with ASan/UBSan and leak detection disabled
as explicitly instructed for this run. Secdrv/WNASPI32 native i386 binaries,
eight kernel32 i386 cases and the loader's 32-bit Open Watcom fixture
compiler terminate with SIGSYS. The full loader suite therefore remains
unqualified (11 fixture-construction errors, one stale Help/acceptance-cache
skip); both 137-image corpus paths and the changed diagnostic cases pass.
No QEMU, OS image build, real XP driver comparison or original-disc trial
was performed. The complete exact commands, results, environment repairs
and outside-sandbox reruns are in `build/codex/safedisc-report.md`, R10.4.

## 16. Round 11: process identity and mapping audit

### 16.1 Evidence and design before implementation

The boot 164 premise is a radix mismatch. `core.c:k32_protect_hex` prints
every numeric detail in hexadecimal; `diagnostics.c:w32_protect_spawn`
prints its child PID in decimal. Thus the cleanup child's `pid-22` is
0x22 = 34, the game. It does not show a handle to decimal PID 22. The
earlier pair in the same capture is consistent: child 30 opens `pid-1a`,
the game at decimal 26. No protection or command-line conversion should
be changed on the basis of this record. Make the OpenProcess field's
radix explicit and test 34 as well as a value containing a hexadecimal
letter. Do not copy private captures into tracked evidence.

Primary sources and resulting implementation decisions:

- Microsoft [NtQueryInformationProcess](https://learn.microsoft.com/en-us/windows/win32/api/winternl/nf-winternl-ntqueryinformationprocess)
  specifies the six-field PROCESS_BASIC_INFORMATION, including the parent
  process ID. Add this missing native API's basic-information class over a
  checked kernel record; unsupported classes remain explicit errors.
  Microsoft [scheduling priorities](https://learn.microsoft.com/en-us/windows/win32/procthread/scheduling-priorities)
  supplies NT base priorities (normal 8, idle 4, high 13), distinct from
  CiukiOS scheduler levels. The process object retains identity after reap.
  [Wine 10.0's native query](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/unix/process.c#L1069)
  corroborates the layout/rights transport and the basic class's size
  handling: an oversized result receives the defined prefix and a length
  mismatch; its tail remains untouched. No Wine source was copied.
- Microsoft [PROCESSENTRY32](https://learn.microsoft.com/en-us/windows/win32/api/tlhelp32/ns-tlhelp32-processentry32)
  identifies the parent as the creator. Use the existing immutable
  `creators[0]`, rather than the wait/reap `ppid` that changes on orphaning.
  Both APIs must agree, including after the creator exits.
- Microsoft [CreateProcess](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createprocessa)
  gives the child the caller's security context, command line and supplied
  or inherited environment. The actual path is kernel32 -> W32_PROCESS ->
  `proc_prepare(t->process)`; there is no spawn broker substituting a PID
  on this path. Test this exact transport path, unchanged
  argument/environment bytes, and the
  kernel-written TEB ClientId. The PEB has no parent-ID field.
- Microsoft [GetCurrentProcessId](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-getcurrentprocessid)
  returns the caller's own identity, never its parent's. Keep the TEB read;
  add bounded records for process identity, Toolhelp and native queries.
  Command/environment records contain lengths only, never their contents.
- Microsoft [OpenProcess](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-openprocess)
  and [process access rights](https://learn.microsoft.com/en-us/windows/win32/procthread/process-security-and-access-rights)
  require checking requested rights against the process security. The
  existing `security_query_process` already refuses SYSTEM targets to
  non-SYSTEM callers, including administrators. Add production-path
  regressions for native SYSTEM targets and the existing user/session/right
  matrix. Native personality alone does not make an ordinary same-user
  application a protected system process. No blanket native-process denial
  or grant of debug privilege is justified by the trial.
- Microsoft [kernel object namespaces](https://learn.microsoft.com/en-us/windows/win32/termserv/kernel-object-namespaces)
  distinguishes session-local names from Global names. CiukiOS currently
  strips Local/Global for creation and confines named creation to one security
  session. The section-open scan must filter the same session before
  matching names, as creation already does; otherwise a foreign session's
  section can be opened across sessions or shadow an accessible section.
  This enforces the existing session-isolation contract. Test child-create/parent-open,
  data visibility, aliases, collisions and lifetime. Full cross-session
  Global semantics would expand the security contract and remains a lead
  decision; do not silently grant that access.

No mapping named SAFEDISC_ERROR is synthesized. The original program must
create it. Boot 164 has no such CreateFileMapping record before the failed
open; its absence is not evidence that a correctly created section was
lost. The failing protection check and disc authentication remain runtime
work for the lead.

### 16.2 Implementation and host evidence

The immutable creator now supplies Toolhelp and the added native
ProcessBasicInformation query. The existing process object retains its
identity, PEB address and NT base priority after teardown/reap; the query
requires PROCESS_QUERY_INFORMATION on a held handle. The new additive
W32_S_PROCESS_BASIC=19 action reuses the existing fixed-width record and
has an ABI-oracle assertion. No arbitrary memory access is added.

The section-open session filter now matches named creation/event opens.
Production cases cover a child-created PID-named mapping read by its
parent, views and handle lifetime, a newer foreign-session homonym, absent
foreign-only names, user/administrator access to native SYSTEM processes,
and the creator's actual exit/reparent/reap. The initialized TEB, native
query and Toolhelp agree for CreateProcess, including flags 0x30; command
and environment data are unchanged. Facade cases exercise the production
Toolhelp, command/environment block and variable APIs and numeric-only
records. The radix is explicit in OpenProcess's `pid_hex` field.

Final native host results: kernel-core 12 tests; native-session 1; shims 2;
registry 31 including recovery; devices 8 plus nested cases; policy census
and adversarial checks 11 (394 selectors in nine families); filesystem
enforcement 5; collection/privacy/schema 15; both 137-image loader corpus
paths; the export behavior model; ABI 5523 target/native contract checks
and the new action assertion, with 131 distinct devctl commands and 132
desktop opcodes. API-reference generation succeeded. The log schema was
regenerated, adding three code literals and reflowing its packed lexicon.
Its tag/pattern counts and privacy rules did not change. Fresh core DLL
prologues agree with llvm-objdump and stay below 50%: kernel32 48.3%
(385/797), user32 24.1% (176/730), gdi32 27.0% (126/467). All four changed
kernel translation units compile with the canonical freestanding i686
flags and 4096-byte frame limit; all four changed SDK units compile as
i386 COFF, including the 24-byte native-result assertion.

Limits: these are ASan/UBSan H0 results with the explicitly authorized
sandbox LSan override. The final kernel32 run has 35 cases: 26 pass, eight
i386 binaries end with SIGSYS, one instructed H1 skip. The full loader
suite remains unqualified: 11 of 23 cases pass, 11 cannot construct their
Win16 fixture because Open Watcom is SIGSYS, and one complete Help/cache
case skips. The script's supported ABI target-JSON/native-width fallback
passes after the native -m32 execution probe is SIGSYS. No QEMU, OS image,
clean XP comparison, original-disc authentication or GTA III startup is
claimed. Exact commands, corrected intermediate harness failures, final
results and mandatory outside-sandbox reruns are in
`build/codex/safedisc-report.md`, Round 11.

Full XP cross-session Global names remain a lead security-contract
decision. The existing Local/Global aliases remain confined to a security
session; this is explicitly a remaining compatibility limit, not a claim
of complete XP namespace semantics. The observed unprefixed same-session
parent/child mapping path is host-proven. No substitute error mapping is
created on the protection's behalf.

## Round 12: bounded import and exception observation

Research and implementation decision (read before code): Microsoft's
[PE import address table specification](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format#import-address-table)
defines the IAT as the loader's resolved function pointers. Microsoft's
[x86 calling conventions](https://learn.microsoft.com/en-us/cpp/cpp/argument-passing-and-naming-conventions?view=msvc-170)
distinguish caller/callee stack cleanup, register arguments and EDX:EAX
results. [GetLastError](https://learn.microsoft.com/en-us/windows/win32/api/errhandlingapi/nf-errhandlingapi-getlasterror)
is thread-local and must survive the observer. Wine 10.0's upstream
[relay/snoop implementation](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/relay.c)
is a primary precedent for paired entry/return observation; no implementation
is copied. The repository's existing export-prologue checks mean changing
export bodies or GetProcAddress results would perturb the very checks under
investigation. Instrument loader-owned IAT slots only, with separately mapped
RX thunks, preserving registers, flags, x87 state and last error. Unknown
argument signatures must not cause unrelated stack words to be recorded.

[Windows exception handling](https://learn.microsoft.com/en-us/windows/win32/debug/exception-handling)
covers hardware and explicitly raised exceptions. Record first dispatch,
each SEH disposition, final dispatch status and numeric context changes;
never change disposition, context or exception delivery. Record the supplied
context before and after each handler, including TF and debug registers.

[QPC](https://learn.microsoft.com/en-us/windows/win32/api/profileapi/nf-profileapi-queryperformancecounter)
returns counter counts through its output parameter;
[timeGetTime](https://learn.microsoft.com/en-us/windows/win32/api/timeapi/nf-timeapi-timegettime)
returns wrapping DWORD milliseconds. Record those actual results with
independent deltas, and sample the kernel's published KUSER tick at each
checkpoint. RDTSC remains untrapped. Logging itself takes time: a trace is
diagnostic evidence, not an uninstrumented timing measurement.

Scope and privacy: only a process configured with secdrv@1 can open the
window, at its first Secdrv request. It closes permanently at the first
MessageBox or after 4096 records. Existing Secdrv records remain independent.
Unshimmed processes install no thunks, allocate no trace metadata and send no
trace syscalls. Import observation includes ordinary loader-bound IAT calls
to system and title DLLs, including its redirected DirectDraw delay thunks.
Compiler-owned /DELAYLOAD helpers and runtime-rewritten IATs are not bound
by pe_walk_imports. Those calls, direct/intra-module calls, export-table walks
and raw GetProcAddress-returned pointers are outside IAT observation; do not describe
their absence as proof that no check ran. Unknown signatures have no stack
argument sample; known signatures use at most four scalar argument words,
never pointed-to strings or buffers. The report must expose these limits.

The paired thunks save/restore the 108-byte x87 image with FNSAVE/FRSTOR
on the existing Pentium Pro baseline, without assuming FXSR; see Intel's
[SDM Vol. 1, x87 state management](https://cdrdv2-public.intel.com/843827/253665-sdm-vol-1-dec-24.pdf).
Caller-context APIs (RtlCaptureContext/RtlRaiseException/RtlUnwind/NtContinue
and KiUserExceptionDispatcher) are entry-only so their real return PC is
unchanged. Context changes include segments and hashes of x87/extended state,
alongside the integer/debug-register values. Same-slot tail jumps retain
the outer return; abandoned frames and different fiber stacks are accounted
separately. Native H0 cases exercise these decisions; the real i386 gate
is compiled/linked here and must run outside the seccomp sandbox.

The symbol counts come from the already pinned upstream Wine 10.0
[kernel32](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/kernel32/kernel32.spec),
[user32](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/user32/user32.spec),
[gdi32](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/gdi32/gdi32.spec),
[advapi32](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/advapi32/advapi32.spec),
[ntdll](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/ntdll.spec) and
[winmm](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/winmm/winmm.spec)
specifications, with the repository's Windows 98 ABI corrections. No new
third-party implementation is vendored. Unknown/ordinal signatures are
explicitly marked known=0 and expose no stack sample. Direct KUSER loads and
RDTSC instructions remain untrapped: published-page samples at checkpoints
are observations, not a reconstruction of every memory/instruction read.
The existing collector preserves numeric fields and event names; its
existing non-module-extension rule redacts .tmp basenames. Read the private
raw serial capture for their exact module names.

Teardown decision: DLL_THREAD_DETACH is a notification that can return through
an observed import. It does not retire the observer's pending returns.
Shadow storage is bounded (64 TEB slots, 64 pending frames each), recycled
when a current TEB's client ID changes, and released by full loader teardown
or the OS's process-address-space teardown. Allocation/descriptor exhaustion
emits a numeric gap and leaves the original call binding/flow usable.

Host evidence: the five new observer checks pass (including real ordinary,
OFT=0 and bound IAT binding, original dynamic lookup addresses, native SEH,
tail calls, context-tail forwarding, fiber stacks and lifecycle accounting).
The kernel diagnostics, core, shim, loader models and public ABI oracle pass;
the ABI oracle has 5544 target/native checks. Kernel32/user32/gdi32 prologue
shares remain 48.3%/24.1%/27.0%. The final trace collector/freshness checks
pass, with generated schema entries. Leak detection and i386/H1 execution
remain sandbox exclusions: see the exact outside-sandbox commands and full
verification table in `build/codex/safedisc-report.md`, Round 12. No original
disc run, QEMU run or image build is evidence for this round.

## Round 13: observer continuation safety

Research and implementation decision, before code: Wine 10.0's
[i386 CRT context capture](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/msvcrt/except_i386.c)
saves the incoming stack pointer and return PC for `_setjmp` and `_setjmp3`;
its `longjmp` restores that continuation. Microsoft's
[setjmp contract](https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/setjmp)
requires a later longjmp to resume after the original call. A return observer
cannot replace that PC. Audit the six Wine 10.0 specifications linked above,
plus the pinned MSVCRT/CRTDLL specifications, for the entire context/exception
transfer family. Classify them entry-only by import name and by the resolved
target's export names; unknown ordinal targets are conservatively entry-only.
No additional DLL load or export-body modification is needed to classify them.

Microsoft's [SwitchToFiber remarks](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-switchtofiber)
permit synchronized migration to a different thread. CiukiOS's `fiber.c`
already restores the fiber stack bounds on the destination TEB. Pending
observations therefore belong to that stack, independently of its current
thread. Keep bounded shadow slots by StackBase, never recycle them merely
because a TEB or thread ID changes, and retire them at loader teardown.
Use immutable, assembly-defined return gateways with unique continuation
indices. Store each exact continuation before installing its gateway and
never reuse its index during the observation window. The return helper first
restores that continuation, even if its optional shadow record is missing.
If stack slots, depth or continuation indices are exhausted, leave the call
entry-only. This adds no executable allocation or writable code and no panic
path. Reserve the last of the 4096 log lines for `event=limit`.

### R13 context-family audit

The six pinned files are `tests/host/win32/wine_specs/dlls/` followed
by each module's name and `.spec`. The additional CRT sources are
[MSVCRT](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/msvcrt/msvcrt.spec)
and [CRTDLL](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/crtdll/crtdll.spec).
No Wine implementation is vendored in this round.

| Specification | Caller-context/transfer candidates and disposition |
| --- | --- |
| kernel32 | Entry-only: RtlCaptureContext, RtlCaptureStackBackTrace, RtlRestoreContext, RtlUnwind*, GetThreadContext, SetThreadContext, Wow64Get/SetThreadContext; ConvertThreadToFiber[Ex], ConvertFiberToThread, CreateFiber[Ex], DeleteFiber, SwitchToFiber, GetCurrentFiber, GetFiberData, IsThreadAFiber; RaiseException, RaiseFailFastException, DebugBreak[Process], OutputDebugStringA/W, UnhandledExceptionFilter, ExitProcess/Thread, FreeLibraryAndExitThread, FatalExit, FatalAppExitA/W. RtlRaiseException, RtlUnwindEx/VirtualUnwind and _local_unwind are covered even where the pinned spec excludes i386. CopyContext, InitializeContext[2], Get/SetHandleContext and filter/handler registration operate on buffers or stored handlers and keep ordinary paired observation. Win64 UMS functions do not apply to i386. |
| ntdll | Entry-only: RtlCaptureContext, RtlCaptureStackBackTrace, RtlGetCallersAddress, RtlWalkFrameChain; RtlRestoreContext, RtlUnwind*, RtlVirtualUnwind*; Nt/ZwContinue[Ex], Nt/ZwCallbackReturn, Nt/ZwGetContextThread, Nt/ZwSetContextThread, RtlWow64Get/SetThreadContext; Nt/ZwRaiseException, RtlRaiseException/Status, KiRaiseUserExceptionDispatcher, KiUser* dispatchers, RtlUserThreadStart, RtlExitUserProcess/Thread, Nt/ZwTerminateProcess/Thread, DbgBreakPoint, DbgUserBreakPoint, RtlAssert, DbgPrint[Ex], vDbgPrintEx[WithPrefix]. setjmp/longjmp/_local_unwind are covered despite their non-i386 specification entries. RtlCopy[Extended]Context, Initialize[Extended]Context, activation contexts, debug continuation of another process and handler registration do not capture/transfer the current caller and remain ordinary calls. |
| user32 | No caller-context capture/transfer APIs in this class. Capture/release of mouse input and DPI-awareness contexts are unrelated. |
| gdi32 | No caller-context capture/transfer APIs in this class. |
| advapi32 | No caller-context capture/transfer APIs in this class. CryptAcquire/ReleaseContext and CryptContextAddRef concern cryptographic providers. |
| winmm | No caller-context capture/transfer APIs in this class. joySet/ReleaseCapture concern joystick delivery. |
| msvcrt | Entry-only: _setjmp, _setjmp3, _setjmpex, setjmp, longjmp, _longjmpex; _except_handler2/3/4_common, __CxxFrameHandler[2/3 and later family suffixes], _global_unwind2, _local_unwind[2/4], __jump_unwind, _seh_longjmp_unwind[4], __CxxLongjmpUnwind; _EH_prolog (also changes its incoming stack), _CxxThrowException, __CxxDetectRethrow, __CxxExceptionFilter, _XcptFilter, __CppXcptFilter, _fpieee_flt, raise, abort, terminate and its decorated export, _assert/_wassert. Registration/query/exception-object management and signal-handler installation retain ordinary observation. |
| crtdll | Entry-only: _setjmp, longjmp, _except_handler2, _global_unwind2, _local_unwind2, _XcptFilter, _fpieee_flt, raise, abort, _assert. The common classifier also covers _setjmp3 if supplied by another CRT build. |

Classification combines the import's name with all names attached to its
resolved EAT target. Thus a named alias or ordinal resolving to
RtlCaptureContext gets the same policy. Forwarders arrive at their final
loaded target and are examined there, without resolving another export or
loading a dependency. An unnamed/unknown ordinal is conservatively
entry-only and retains its numeric identifier and unknown-arity marker.
A tail-forwarded context API restores the original continuation even after
the trace window closes or shadow allocation fails. The additional immutable
RX gateway table is 40 KiB and its private continuation words are 16 KiB on
i386; neither is written by ordinary, unshimmed execution. A synchronized
stack owns its shadow records; thread identity changes cannot retire them.
The 64-stack/64-depth observer bounds limit diagnostics, never the API call.
Continuation indices are bounded at 4096; exhaustion leaves calls entry-only.

R13 host evidence: the final observer suite passes all five checks, including
native observed setjmp/longjmp, reverse-export/ordinal policy, original
continuations and missing-frame fallback. The kernel diagnostics (3), core
(12), shim (2), collector (16) and policy census (11) checks pass; both
137-image kernel-loader paths agree. Kernel32 passes its 26 sandbox-capable
cases (9 i386 exclusions); the loader passes its 13 H0/static cases (6 H1
exclusions). The i386 production bridge/fiber gate compiles and links but
was not run. Target compiles and the 5544-check ABI oracle pass, the API
reference is current, and llvm-nm finds no duplicate external definition
across the four checked NTDLL objects. Core DLL prologue shares remain
48.3%/24.1%/27.0%. The log schema was regenerated with the repository tool;
its six new code-literal hashes repack the generated lexicon without changing
the tags/patterns. Collector freshness, fuzz and privacy checks pass after
regeneration. Exact commands, sandbox exclusions and required external
leak/i386 reruns are in `build/codex/safedisc-report.md`, Round 13. No new
policy decision, QEMU run, image build or original-media result is claimed.


## Round 14 — XP information queries and a retained trace tail

Research/design recorded before implementation, after `date` reported
2026-12-11 10:59 CET. Private boot evidence is summarized only as record
names and numbers: pid 54, class 7, status C0000003, trace limit 4096.
This identifies a compatibility defect; it does not prove which check
produced the protection's dialog.

### Sources and decision

- Microsoft [NtQueryInformationProcess](https://learn.microsoft.com/en-us/windows/win32/api/winternl/nf-winternl-ntqueryinformationprocess)
  defines basic information, the debug port and the image-name string.
  [CheckRemoteDebuggerPresent](https://learn.microsoft.com/en-us/windows/win32/api/debugapi/nf-debugapi-checkremotedebuggerpresent)
  reports another process's debugger state, not the location of a debugger.
- Wine 10.0 [process.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/unix/process.c)
  implements classes 0, 4, 7, 20, 27, 30 and 31. Debug port/object require
  pointer-sized buffers; flags require a DWORD. Its handle-count branch is
  a stub, unsuitable as CiukiOS's data source.
- Wine's [information tests](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/tests/info.c)
  test XP explicitly: a wrong debug-query size leaves ReturnLength alone;
  successful port/flags queries return 0/1; an unattached debug object is
  NULL with STATUS_PORT_NOT_SET (C0000353), and returns its length even
  on that status. Null outputs fault. XP can probe outputs before handles.
- ReactOS [query.c](https://github.com/reactos/reactos/blob/master/ntoskrnl/ps/query.c)
  checks PROCESS_QUERY_INFORMATION and the exact fixed lengths before
  reading process state. Its [API tests](https://github.com/reactos/reactos/blob/master/modules/rostests/apitests/ntdll/NtQueryInformationProcess.c)
  also check lengths, alignment, null outputs and real process times.
- Wine 10.0 [thread.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/unix/thread.c)
  accepts ThreadHideFromDebugger (17) only with zero input length and a
  valid thread with set-information access. Record the hidden state; no
  debugger is attached or attachable in this implementation.
- Wine 10.0 [system.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/unix/system.c)
  returns two BOOLEANs for SystemKernelDebuggerInformation (35): enabled
  FALSE, not-present TRUE. A buffer of at least two bytes is required.
- Microsoft [CloseHandle](https://learn.microsoft.com/en-us/windows/win32/api/handleapi/nf-handleapi-closehandle)
  documents the invalid-handle exception only under a debugger.
  [OutputDebugString](https://learn.microsoft.com/en-us/windows/win32/api/debugapi/nf-debugapi-outputdebugstringa)
  does nothing without a user/system debugger; Wine's
  [debug.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/kernelbase/debug.c)
  models the legacy DBWIN open and CheckRemoteDebuggerPresent's errors.
  Existing NT-version OutputDebugString's last error 2 and CloseHandle's
  FALSE/error 6 need regression coverage, not a new debug exception.
- Microsoft [GetProcessTimes](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-getprocesstimes)
  specifies creation/exit FILETIMEs and summed thread kernel/user durations
  in 100 ns units. Use CiukiOS's measured task counters, including retired
  threads; never a fixed synthetic CPU time or handle count.
- Microsoft [PEB](https://learn.microsoft.com/en-us/windows/win32/api/winternl/ns-winternl-peb)
  documents BeingDebugged. The existing zero-filled kernel PEB leaves it
  and NtGlobalFlag at zero. The current Wine heap prefix already gives the
  default heap's XP offsets 0x0C/0x10 as growable/zero; expose mirrors of
  the actual flags there for explicitly configured heaps too, without
  changing the allocator or enabling debug flags. Keep the upstream file
  unchanged and assert the legacy offsets in its CiukiOS wrapper.

Implementation design: keep the existing basic-query transport and add a
fixed-width copied process-information record for measured handle count,
FILETIMEs and the resolved image name. The kernel validates the process
handle/access; retained process identity owns the data after exit. Only
ThreadHideFromDebugger adds a thread action, with existing same-session and
set-information access checks. The no-debugger answers apply to every
process and never depend on an executable, signature or protection shim.
Unknown classes remain errors.

Trace design: replace the first-4096 cutoff with a per-process, chunked
4096-entry binary ring. Capture timestamps, clock outputs and exception
module offsets when the event occurs, not at flush. At first MessageBox or
exit, freeze it and write the retained records in order through w32_log.
Count hot memory/string/critical-section routines per resolved function
instead of emitting each call. Their counters do not evict other events.
No arbitrary buffers/strings are followed. Allocate only for the existing
secdrv trace window; allocation failure disables observation without
changing the program's result. Teardown frees every chunk. No new panic,
security policy, disc reply, debugger attachment or program patch is added.


### R14 implementation audit

The answers are general services, independent of title/shim selection.
No Win32 debugger can attach, and no kernel debugger is active.

| Surface | XP without a debugger | CiukiOS after R14 (i386) |
| --- | --- | --- |
| ProcessBasicInformation (0) | 24-byte process identity | Actual PID, creator, PEB, priority and exit status; exact length |
| ProcessTimes (4) | Four 64-bit times (32 bytes) | Creation/exit FILETIME and measured kernel/user durations, including retired threads |
| ProcessDebugPort (7) | SUCCESS, port 0; 4 bytes | Same; validates query access |
| ProcessHandleCount (20) | Actual handle count; 4 bytes | Current Win32 object-table count, zero after table teardown |
| ProcessImageFileName (27) | UNICODE_STRING plus NT device path | Preserved Unicode image identity; device class/number from volume inventory; required size includes the terminator |
| ProcessDebugObjectHandle (30) | PORT_NOT_SET (C0000353), NULL; 4 bytes | Same, including ReturnLength on this status |
| ProcessDebugFlags (31) | SUCCESS, flags 1; 4 bytes | Same; debug creation/attachment remains unavailable |
| ThreadHideFromDebugger (17) | Zero input bytes, valid set-information thread | Stores hidden state; invalid/denied thread handles fail |
| SystemKernelDebuggerInformation (35) | Two BOOLEANs: 0, 1 | Same; accepts at least two bytes, reports two |
| CheckRemoteDebuggerPresent | TRUE, FALSE output for a queryable process | Same, with invalid-parameter/handle/access errors and preserved last error on success |
| IsDebuggerPresent / PEB | BeingDebugged initially 0 | Reads the actual PEB byte, including application edits; fresh PEB tested at +2 and NtGlobalFlag at +68h |
| OutputDebugStringA/W | No listener: NT's legacy DBWIN open leaves error 2 | Existing NT-version path retained; Win98 last-error behavior retained |
| Invalid CloseHandle / NtClose | FALSE/error 6 or INVALID_HANDLE; exception only under debugger | Existing no-debugger behavior retained |
| Process heap | Growable flags, no forced debugging | Default 2/0 at XP offsets 0Ch/10h; mirrors preserve explicitly requested heap flags |
| GetThreadContext debug registers | No active hardware breakpoints | Existing context policy retained (covered by kernel core and kernel32 suites) |

Fixed process-query lengths are exact. Wrong lengths leave output and
ReturnLength unchanged; valid fixed queries report their size. Native
outputs and ReturnLength use the existing production SEH guard, translating
bad aligned pointers to ACCESS_VIOLATION instead of escaping into the
application's handlers. The host regression injects the fault through that
production guard/unwind; real i386 page-fault execution remains a lead gate.
Unknown classes remain INVALID_INFO_CLASS. These records expose no kernel
addresses or generic kernel access.

Additional primary layout references are Wine 10.0
[winternl.h](https://github.com/wine-mirror/wine/blob/wine-10.0/include/winternl.h)
(PEB NtGlobalFlag at 68h) and
[heap.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/heap.c)
(the allocator's active fields and otherwise unused legacy prefix words).
The upstream allocator is unchanged. The wrapper mirrors actual flags;
it does not erase debug flags or change heap operations.

The process metadata is owned by a separately allocated, retained process
identity record. It survives reap and is released with the last identity
reference; live and retired thread CPU accounting is transferred once with
IRQ exclusion. Synthetic tests cover broker children, query permissions,
Unicode, post-reap queries, invalid output pointers and hidden-thread rights.
No process-open permission or native-system protection was relaxed.

The binary ring retains 4096 snapshots. Seven snapshots fit one small-heap
chunk; the pointer table/hot counters are allocated only for an active
secdrv observation window. Flushing freezes the ring before logging, so
subsequent API/exception records cannot overwrite the data being written.
The output remains capped at 4096 trace lines including its ring summary
and per-function counts: these final metadata lines evict the same number
of oldest snapshots, and `overwritten` accounts for those omissions too.
A single hot counter therefore leaves the newest 4094 event snapshots,
including the MessageBox end event, plus two metadata lines. No first-N
cutoff stops the observer before the failing check.

QPC outputs, KUSER ticks, timing deltas and exception module offsets are
captured when the event occurs; flush never follows API buffer pointers.
MessageBox and exit each freeze/flush once. Counter-table exhaustion falls
back to ordinary entry records rather than losing the function silently.
Allocation failure closes observation with a bounded memory-reason record;
tests cover failure of both the table and a later chunk and prove cleanup.
An unshimmed process performs no ring allocation, buffer sampling or clock
sampling. Function counting changes diagnostic volume only, not API calls.

The generated log schema accepts ring/count/memory records and preserves
the retired round-12/13 numeric limit record through an explicit historical
format in its generator. The privacy filter has no new free-text allowance.
API reference and schema were regenerated with their repository tools.
Exact commands, results, exclusions and lead reruns are in the Round 14
section of `build/codex/safedisc-report.md`. No disc-verification success,
new image, QEMU or hardware result is asserted by these host tests.

## Round 15 — review corrections

Research/design recorded before implementation, after running `date`
(2026-12-11T12:37:43+01:00). The complete review was read from the main
checkout's `build/lead-scratch/safedisc-review-120604-1571087.md`.

- Microsoft [guard pages](https://learn.microsoft.com/en-us/windows/win32/memory/creating-guard-pages)
  documents the one-shot GUARD_PAGE_VIOLATION (80000001) and service failure
  when the access occurs inside a system service. ReactOS
  [process queries](https://github.com/reactos/reactos/blob/master/ntoskrnl/ps/query.c)
  catches output-copy exceptions and returns their status. The native-query
  output helper must catch memory faults, including guard/in-page faults,
  return the original exception status, and unwind its internal frame;
  caller handlers must not receive these faults. Keep the existing general
  access-violation-only SEH helper unchanged.
- Wine 10.0 [NtSetInformationThread](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/unix/thread.c)
  sends ThreadHideFromDebugger with zero length. Its
  [server thread object](https://github.com/wine-mirror/wine/blob/wine-10.0/server/thread.c)
  stores the hidden bit after checking handle rights, without requiring a
  running thread. ReactOS [ThreadHideFromDebugger](https://github.com/reactos/reactos/blob/master/ntoskrnl/ps/query.c#L2663)
  likewise sets the referenced object's flag. Move CiukiOS's hidden state
  to the retained thread identity; preserve the creator credential there
  so the existing full-credential isolation check survives thread/process
  reap. Preserve caller liveness and THREAD_SET_INFORMATION requirements.
- Wine 10.0 [relay.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/relay.c)
  is the existing upstream observer reference. CiukiOS's immutable return
  gates protect continuations across nonlocal unwind/fiber migration and
  must not be recycled. Hot functions already counted by the kernel need
  only an entry event: send that event without installing a return gate or
  allocating a pending call. Keep normal query ENTER/LEAVE records intact.
  Regress through the production user observer, not only the kernel ring.

These are general native-service and diagnostic corrections. No title
code, Secdrv reply, disc data, debugger policy or panic path is changed.

### R15 implementation and regression coverage

`protect_trace.c` now sends hot ENTERs before allocating pending-call
storage or taking a return gate. Ordinary calls still capture their numeric
result and last error. The production observer regression sends 6,000
hot entries across the complete counter-name set, then verifies a paired
NtQueryInformationProcess status. The kernel's existing ring/counter tests
remain the sink check. The immutable continuation pool for ordinary calls
and its explicit exhaustion gap remain bounded as before.

`native.c` uses a private output frame that returns the original fault code
and unwinds/pops its registration. It covers both information queries and
ReturnLength. Synthetic AV, guard and in-page faults exercise the production
handler/unwind with an outer application handler that must remain unused;
the next query succeeds after the synthetic guard is cleared. The separate
i386 O0/O2 gates use real faulting instructions and full production dispatch
with a Linux signal bridge supplying Windows' one-shot guard status. They
are compiled here, for execution by the lead outside sandbox seccomp.

Thread hidden state and the complete creator credential now live in the
retained thread object, rather than a live task slot. No new reference or
allocation is needed. Production kernel cases check success after thread
termination and process reap, retained state, denied rights, changed session
and group credentials, and INVALID_HANDLE after final close. The native
facade still rejects nonzero input lengths and maps the kernel's errors.

The public ABI and SDK headers are unchanged. Exact commands, sanitizer
exclusions and qualification reruns are in the Round 15 report section.

## Round 16: hot imports resolved by export identity

Research and implementation decision (2026-12-11): Microsoft's
[PE specification](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format#import-lookup-table)
defines ordinal imports and replaces the IAT with resolved addresses during
binding. Its [export tables](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format#export-ordinal-table)
associate optional names with those same export addresses. The pinned
[Wine 10.0 NTDLL specification](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/ntdll.spec)
also lists the Rtl critical-section exports in the hot counter family.

The observer currently reverse-classifies context-sensitive exports after
binding, but retains an ordinal's `#xxxx` spelling for hot classification.
Extend that bounded export walk to identify hot aliases at the resolved
address, and record their owning module and hot export name. The existing
hot ENTER/counter path then handles name, alias and ordinal imports alike,
without a return gate. No DLL load or resolver call is introduced; unknown
ordinals retain the existing entry-only fallback. The context policy must
still inspect every alias and preserve an entry-only match. This change is
private diagnostics metadata and changes no public ABI or title behavior.

Implemented in the existing reverse export walk: a hot export alias supplies
the owning loaded module and canonical counter name, including when the
original import was an ordinal or referred to a forwarding module. Context
matches remain entry-only regardless of alias order. The new production
observer regression binds synthetic PE32 IAT addresses and sends 6,000
ordinal calls for each of the 26 hot names; it verifies canonical ENTERs,
zero hot return gates, the next query's LEAVE/status and a named alias.
It failed on `c74dd5a35` at the subsequent query's missing return gate and
passes after the fix. Existing observer (5), diagnostics (3), shims (2)
and native loader (13) checks pass; six loader H1 checks are excluded as
directed. ELF/COFF/i386 compile checks pass. Leak detection and i386 runtime
qualification remain with the lead; the Round 16 report lists exact commands.

## Round 17: boot 169, Secdrv and the retained call tail

Research/implementation decision (local `date --iso-8601=seconds` checked:
2026-12-11T21:39:04+01:00), before changing code. Base `fea9ada0d` has the
same relevant source as `7d7e0b94f`; its only intervening commit updates
toolchain pins.

### Sources and limits

- [RibShark/SafeDiscShim protocol source](https://raw.githubusercontent.com/RibShark/SafeDiscShim/main/src/secdrv_ioctl.cpp)
  and [header](https://raw.githubusercontent.com/RibShark/SafeDiscShim/main/src/secdrv_ioctl.h),
  main as retrieved this round, release 0.9.0, emulated driver 4.3.86.
  The earlier abbreviated commit URL is unavailable, so it is not claimed
  as this round's retrieved revision. No code is copied or vendored.
- [Author's explanation, issue 18](https://github.com/RibShark/SafeDiscShim/issues/18)
  (May 2024): last-driver replies are fixed; original-disc verification
  remains in the executable. This is interface evidence, not an XP trial.
- [ReactOS i386 trap handler](https://raw.githubusercontent.com/reactos/reactos/master/ntoskrnl/ke/i386/traphdlr.c),
  master retrieved this round, KiTrap0DHandler, and
  [context/dispatch conversion](https://raw.githubusercontent.com/reactos/reactos/master/ntoskrnl/ke/i386/exp.c),
  KeTrapFrameToContext/KiDispatchException: #GP gives AV with two parameters
  0/FFFFFFFF, EIP at the fault; captured EFlags are preserved, debug fields
  are valid and zero when inactive.
- [Wine 10.0 system.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/unix/system.c),
  SystemKernelDebuggerInformation: two bytes 00/01, size/ReturnLength 2.
  [Wine 10.0 exception tests](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/tests/exception.c),
  test_debug_registers: inactive thread CONTEXT debug registers are zero,
  including DR7 (hardware reserved bit 10 need not appear in CONTEXT).
- Microsoft [EXCEPTION_RECORD](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-exception_record)
  and [x86 CONTEXT](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-context-r2),
  current documentation: record/parameter and selected-context layout.
  [Intel SDM](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html),
  Volume 3A, interrupt privilege checks and fault saved flags: INT 01h at
  CPL3 against a DPL0 gate faults at the instruction, not two bytes after.
- Public archive searches also found Laurent Pinchart's SafeDisc analysis
  (https://www.winehq.org/pipermail/wine-patches/2002-April/002146.html),
  Wine's NT interrupt discussion
  (https://www.winehq.org/pipermail/wine-devel/2002-October/009644.html),
  and Wine bug 30155's trace
  (https://www.winehq.org/pipermail/wine-bugs/2012-March/316697.html).
  Search excerpts support historical INT01/AV and the IOCTL sizes;
  direct archive retrieval failed this round. Neither those excerpts nor
  the ReactOS/DOSBox-X searches define the stripped command 3F's historical
  operation or the loader's FEEDFACE branch. Do not invent a command name
  or equate it with a disc-authentication result.

### Findings and implementation decision

The raw boot 169 log, read directly from the supplied private path, has
**3E before 3C** (line 1433), contrary to the directive's abbreviated
summary. The command records contain no extra-input size, x0, x1 or buffer
hash. Exact recovery of those inputs is impossible from this log. Add the
three scalar fields plus a request hash from the validated snapshot;
never log verification buffers, program bytes or disc contents.

Driver 4.3.86 command 3F is unnamed in the public implementation (symbols
were stripped): with 0xC18 output and x0 <= 0x60 it writes ExtraDataSize=4,
ExtraData[0]=0, version 4.3.86 and the common tick-verification words. x1 is
unused. CiukiOS already matches. 3C/3D/3E return 400/2C8/5278D11B; 40
requires big output and nonzero x0/x1, selects 56791283 or 587C1284 at
x1=80; 41 requires big output and a nonzero low byte of x0, writes size 4
but leaves the extra word untouched; 42 fails; 43 requires x0=98A64100 and
x1 in 0..7 except 4, returns zero. Keep these replies unchanged.

INT01 currently has the correct AV code, address, two parameters and EIP;
there are two context discrepancies: RF is removed from EFlags, and the
debug-register-valid bit is absent. Preserve RF (a nonprivileged resume
flag) and mark the zero inactive debug fields valid. Do not change the
inactive DR7 value to 400: XP's CONTEXT conversion normalizes it to zero,
whereas the driver returns its fixed hardware-oriented answer. Do not
enable debug-register programming. System class 23h is already correct;
add exact-size/canary/ReturnLength regression coverage without changing it.

Finite immutable return gateways must never be recycled: a saved or
migrated continuation can still resume. When any optional return metadata
(stack table, allocation, depth or gateways) is unavailable, emit the
ordinary numeric ENTER with entry_only=1, without replacing the return PC.
This retains every later call in the existing kernel tail ring, instead
of filling it with gap reason 2. Context-sensitive imports stay entry-only;
hot imports stay counters. Ordinary paired returns remain while storage is
available. No unshimmed process does observer work. No game/protection
patches, disc answers, new panic paths or new public ABI are needed.

The number of retries alone cannot identify the failing loader branch.
The corrected trace and input metadata are needed on another original-disc
trial; these host changes do not claim to make GTA III start.

### Round 17 host evidence

Four change regressions fail on the `7d7e0b94f` production sources and pass
with the corrections: ordinary-call capacity, Secdrv scalar/hash records,
CONTEXT debug validity and RF capture/continue. Class 23h and inactive
GetThreadContext were already correct; their audit assertions do not claim
a prior failure. The synthetic replay covers the observed 3E, five 3C/3D
pairs and 59 3F calls, for every accepted x0 selector (0..60h), not unknown
boot-log buffer contents.

35 host unittest checks pass with ASan/UBSan and the owner's sandbox-only
`ASAN_OPTIONS=detect_leaks=0`: native Secdrv, observer/real-loader metadata,
debug queries, kernel core, diagnostics, six loader H0 cases and shims.
That total includes compile/link-only i386 checks; no H1 execution is
credited. Three additional freestanding target compilations and
`git diff --check` pass. The existing kernel sink retains the last 4096
records and flushes at MessageBox/exit; the user observer now preserves
entries under pressure with entry_only=1 instead of reason-2 gaps.

No public header/ABI change or vendoring occurred. Exact commands, limits,
LSan/i386 lead reruns and remaining original-disc evidence are in
`build/codex/safedisc-r17-report.md` (also indexed by the cumulative report).

### Round 17 review fix (lead, 2026-12-11)

The round 17 review found the eleven-field `secdrv-ioctl` record longer than
the 120 characters `k32_protect` keeps of `SITE:DETAIL` (command 40 with
eight-digit `x0`/`x1` lost the hash). The record is split: `secdrv-ioctl`
keeps its seven round 6 fields, and a second record `secdrv-input` carries
`xs`, `x0`, `x1` and `h` (at most 58 characters). The host fake of
`k32_protect` now fails any record over 120 characters.

## Round 18: XP CD device requests and decision checkpoints

### Sources and decision before implementation

Round 18 uses the existing NT-version device namespace and MEDIA_CD_SCSI;
there is no new kernel capability or authentication answer. Disc bytes, TOC,
capacity, configuration, inquiry and sense must come from the actual drive.
The host boundary supplies synthetic packets only in tests.

Primary references consulted for this round:

- Microsoft WDK DDI, current pages retaining the XP contracts:
  [CD-ROM IOCTL index](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddcdrm/),
  [READ_TOC](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddcdrm/ni-ntddcdrm-ioctl_cdrom_read_toc),
  [READ_TOC_EX](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddcdrm/ni-ntddcdrm-ioctl_cdrom_read_toc_ex),
  [TOC_EX input](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddcdrm/ns-ntddcdrm-_cdrom_read_toc_ex),
  [RAW_READ](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddcdrm/ni-ntddcdrm-ioctl_cdrom_raw_read),
  [GET_CONFIGURATION](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddcdrm/ni-ntddcdrm-ioctl_cdrom_get_configuration),
  [QUERY_PROPERTY](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddstor/ni-ntddstor-ioctl_storage_query_property),
  [adapter descriptor](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddstor/ns-ntddstor-_storage_adapter_descriptor),
  [GET_MEDIA_TYPES](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddstor/ni-ntddstor-ioctl_storage_get_media_types).
- [ReactOS cdrom/ioctl.c, retrieved master](https://raw.githubusercontent.com/reactos/reactos/master/drivers/storage/class/cdrom/ioctl.c):
  RequestValidateReadTocEx, RequestHandleReadTOC/ReadTocEx,
  RequestHandleGetDriveGeometry/CheckVerify, DeviceHandleRawRead,
  GET_MEDIA_TYPES_EX. This is the Microsoft-derived WDF sample, **not an
  independently verified XP DDK revision**. The requested old XP DDK sample
  could not be retrieved from the current Microsoft sample tree. No code is
  copied from either tree. Historical parity remains a hardware-trial item.
- [Wine 10.0 cdrom.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/unix/cdrom.c)
  and the pinned local Wine 10.0 ntddcdrm.h, ntddstor.h, winioctl.h:
  x86 records and validation. Wine leaves READ_TOC_EX/GET_LAST_SESSION
  unimplemented and fakes GET_MEDIA_TYPES_EX/device numbers; those stubs are
  **not** evidence for a successful drive answer.
- [ReactOS ntddcdrm.h](https://doxygen.reactos.org/db/d1b/ntddcdrm_8h_source.html)
  and [ntddmmc.h](https://doxygen.reactos.org/db/ddb/ntddmmc_8h_source.html):
  XP-era control values and GET_CONFIGURATION's 16-byte x86 input.
- [SafeDiscShim v0.9.0](https://github.com/RibShark/SafeDiscShim/releases),
  [hooks.cpp, retrieved main](https://raw.githubusercontent.com/RibShark/SafeDiscShim/main/src/hooks.cpp),
  [author's issue 18 explanation](https://github.com/RibShark/SafeDiscShim/issues/18):
  the shim handles Secdrv and passes other IOCTLs through to the OS. It does
  not supply a complete SafeDisc 2.51 CD IOCTL inventory. Public searches of
  DOSBox-X, PCem/86Box and ReactOS reports did not establish that inventory.
  Boot 171 records an unsupported request but not its code. Thus this round
  implements the directive's compatibility set and instruments actual codes;
  it cannot honestly label a guessed sequence as this title's observed one.

Design: validate x86 records before issuing MMC TEST UNIT READY, READ TOC
(43h, all XP formats), READ CAPACITY, GET CONFIGURATION, INQUIRY and READ CD.
RAW_READ offsets are in 2048-byte units; results are 2352-byte sectors. Cooked
ReadFile uses READ(10), 2048-byte aligned offsets/counts, chunked at the
adapter's existing 64 KiB limit. Failed/short reads never manufacture bytes;
MEDIUM ERROR remains a failure. Storage descriptors describe the real inquiry
and CiukiOS's actual PIO adapter limits. The existing kernel role checks remain
in force for PREVENT/ALLOW; the class wrapper grants no administrative power.
Private byte-layout encoders avoid expanding the public ABI.

Diagnostics: log distinct CD request codes with numeric sizes/results, no
buffers. Retain the trace before child creation, DLL unload and nonzero exit
using a detached immutable ring, then resume on a fresh ring. Checkpoints and
final flush share the existing 4096-line process budget; reserve space for
later checkpoints/final tail. No behavior changes to the observed program.

### Implementation details and research follow-up

The only native ABI addition is `MEDIA_CD_REMOVAL=0x4d2a`, reusing the
20-byte `ciuki_media_cd_tray` layout, with action 0/1 for unlock/lock. Its
kernel count is shared by processes and duplicate handles for the physical
slot, resets on device/media-generation replacement, changes only after a
successful transition command, and ignores excess unlocks. The explicit
outer mutex precedes ATA admission. This preserves the existing CiukiOS
administrator rule for state-changing pass-through: a standard user receives
access denied rather than gaining a new tray-control capability. This policy
difference from XP's read-access class IOCTL is explicit; no policy exception
is inferred from the game. Literal administrator SPTI remains literal.

Additional Microsoft contracts:
[CHECK_VERIFY](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddstor/ni-ntddstor-ioctl_storage_check_verify),
[CHECK_VERIFY2](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddstor/ni-ntddstor-ioctl_storage_check_verify2),
[LAST_SESSION](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddcdrm/ni-ntddcdrm-ioctl_cdrom_get_last_session),
[GEOMETRY](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddcdrm/ni-ntddcdrm-ioctl_cdrom_get_drive_geometry),
[GEOMETRY_EX](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddcdrm/ni-ntddcdrm-ioctl_cdrom_get_drive_geometry_ex),
[DISK_GEOMETRY](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntdddisk/ni-ntdddisk-ioctl_disk_get_drive_geometry),
[DEVICE_NUMBER](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddstor/ni-ntddstor-ioctl_storage_get_device_number),
[MEDIA_TYPES_EX](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddstor/ni-ntddstor-ioctl_storage_get_media_types_ex),
[MEDIA_REMOVAL](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddstor/ni-ntddstor-ioctl_storage_media_removal).
These are current WDK pages; XP wire layouts are checked against the pinned
headers and the Microsoft-derived class implementation, not a claimed run
of Windows XP. In particular GEOMETRY_EX returns its 32-byte fixed prefix
(the class implementation's FIELD_OFFSET(Data)), not a fabricated partition.

| Request | Kernel/drive operation and output |
| --- | --- |
| STORAGE_CHECK_VERIFY / VERIFY2, CDROM_CHECK_VERIFY | TEST UNIT READY; optional 4-byte actual media-generation counter |
| CDROM_READ_TOC | READ TOC format 0, MSF; caller supplies 804 bytes, return actual drive transfer |
| CDROM_READ_TOC_EX | READ TOC formats 0–5, requested MSF bit and track/session; 4-byte input, at least 2-byte output, at most 65535 |
| CDROM_GET_LAST_SESSION | READ TOC format 1 in LBA, 12-byte session response |
| CDROM_RAW_READ | 16-byte input; aligned 2048-byte offset, count and YellowMode2/XAForm2/CDDA; 2352-byte READ CD sectors in bounded packets |
| CDROM_GET_CONFIGURATION | 16-byte x86 query, 8-byte minimum response; GET CONFIGURATION, no invented features |
| CDROM/DISK_GET_DRIVE_GEOMETRY(_EX) | READ CAPACITY, require 2048-byte blocks; removable geometry and exact byte size |
| STORAGE_GET_MEDIA_TYPES(_EX) | geometry array / CD-ROM removable-media descriptor from the same real capacity |
| STORAGE_GET_DEVICE_NUMBER | actual enumerated optical ordinal, CD-ROM device type, non-partitioned sentinel |
| STORAGE_QUERY_PROPERTY | device INQUIRY bytes and trimmed vendor/product/revision; no invented serial; actual PIO/64KiB adapter capabilities; header-only/exists queries |
| STORAGE_MEDIA_REMOVAL | kernel per-device counted PREVENT/ALLOW; administrator check retained |
| ReadFile / SetFilePointer(Ex) | real READ(10), 2048-byte alignment, duplicate handles share the cursor, overlapped offsets do not advance it |

Class requests translate fixed-format sense to Win32 errors: no medium 1112,
not ready 21, medium error 23, invalid opcode 1, invalid field 87, missing
sector 27, medium change 1110, write protection 19. Transport/short/overrun
failures return 1117. There is no success fallback and no reconstructed raw
sector, ECC, TOC, weak-sector signature or authentication result.

### Volume information and trace checkpoints

The supplied boot-171 facts do not show whether GetVolumeInformation succeeded
on the CD root; the original query record was absent. The new bounded
`GetVolumeInformation` protection record reports error, serial, component
limit, filesystem flags, CDFS identity and a label hash, without label bytes.

The mounted ISO/Joliet provider already supplies CDFS, the real volume label,
read-only/unicode flags and the descriptor checksum. An NT-version caller
now receives NT's reversed checksum byte order and CDFS's 221-character ISO /
110-character Joliet component limit plus case-sensitive-search capability;
Windows 98 callers retain their established view. Sources:
[Microsoft CDFS volinfo.c, retrieved main](https://raw.githubusercontent.com/microsoft/Windows-driver-samples/main/filesys/cdfs/volinfo.c)
(CdQueryFsAttributeInfo),
[Wine 10.0 mountmgr device.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/mountmgr.sys/device.c)
(VOLUME_GetSuperblockSerial, explicit NT/9x distinction).
The modern sample also advertises open-by-file-ID; this round does not add
that filesystem capability merely because a volume-information caller asks.

Trace checkpoint signals come from the actual KERNEL32 API bodies, with only
numeric arguments, preserving last error. They also work when the caller uses
an ordinal, GetProcAddress or an already exhausted return observer. Import
entries do not trigger duplicate snapshots. Each checkpoint detaches and
flushes an immutable ring (at most 512 lines), resumes on a fresh ring, and
shares the total 4096-line process budget. A final 1024-line reserve keeps the
MessageBox/exit tail. The freeze includes attempted valid CreateProcess calls
and FreeLibrary calls; it may include an unload that retains a module through
another reference. No new application state is read and no API result changes.

The CD diagnostics formatter recognizes only four bounded hexadecimal scalars
from the SDK and emits the typed record
`[win32] nt-cdrom-ioctl pid=... code=... in=... out=... result=... tick_ms=...`.
Here `result=0` means success; a nonzero result is the Win32 error number.
It consumes one existing protection-record slot, and code deduplication has
256 entries, matching that existing budget. The regenerated collection schema
preserves these numeric fields and the checkpoint reason enumeration.

Host evidence: `build/codex/safedisc-r18-report.md` records exact commands,
results, negative controls on 39518bc87, and the required outside-sandbox
LSan/i386 commands. The boot-171 replay uses its observed Secdrv counts
(3C x5, 3D x5, 3E x1, 3F x42), followed by an explicitly synthetic CD class
inventory. It does not claim that the unlogged request's code/order or its
original input buffer can be recovered. Authentication on the original disc
remains unqualified until the lead's next trial.

Validation details from RequestValidateReadTocEx, RequestValidateRawRead and
RequestHandleEjectionControl: a short TOC_EX or media-removal input maps
STATUS_INFO_LENGTH_MISMATCH to ERROR_BAD_LENGTH (24); a short RAW_READ_INFO
maps STATUS_BUFFER_TOO_SMALL to 122. Raw output smaller than count*2352 is
an invalid parameter (87). These deliberately differ from the generic input
parameter error and have independent host assertions.

## Round 19: review corrections (design before implementation)

The Round 18 review found lifetime and XP class-interface defects. This
round keeps the existing security policy and drive-backed packet interface.

Sources consulted for the correction:

- [Microsoft ReadFile](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-readfile),
  synchronous/asynchronous handle rules: an explicit OVERLAPPED offset on a
  synchronous handle still updates its file position. An asynchronous
  handle requires OVERLAPPED and does not use/update that position. The
  offset fields identify the request; they are not a returned file cursor
  (also [OVERLAPPED](https://learn.microsoft.com/en-us/windows/win32/api/minwinbase/ns-minwinbase-overlapped)
  and [NtReadFile](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntifs/nf-ntifs-ntreadfile)).
- [Microsoft MEDIA_REMOVAL](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddstor/ni-ntddstor-ioctl_storage_media_removal)
  specifies a physical-device count, independent of the inserted medium.
  [Microsoft classpnp class.c, retrieved main (1991–2010 copyright)](https://raw.githubusercontent.com/microsoft/Windows-driver-samples/main/storage/class/classpnp/src/class.c)
  distinguishes simple MEDIA_REMOVAL locks from file-object protected
  EJECTION_CONTROL locks. Neither is reset by a media-generation notice.
  This round corrects the simple count, without adding EJECTION_CONTROL.
- [Microsoft GET_MEDIA_TYPES_EX](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddstor/ni-ntddstor-ioctl_storage_get_media_types_ex)
  describes supported types, not just inserted-media geometry.
  [Microsoft KB Q305184, 2002 EnumCD sample (archived)](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/305/184.HTM)
  explicitly covers the XP DDK and distinguishes this query from detailed
  drive capabilities. [ReactOS Microsoft-derived cdrom/ioctl.c, retrieved master](https://raw.githubusercontent.com/reactos/reactos/master/drivers/storage/class/cdrom/ioctl.c),
  RequestHandleGetMediaTypeEx, reports CD_ROM plus RemovableMedia for MMC;
  TEST UNIT READY failure only clears the mounted indication. MMC and
  current writable features must be obtained from real GET CONFIGURATION
  replies; geometry, when available, comes from READ CAPACITY. This is a
  later WDF reference, not a verified XP DDK source revision; the Round 18
  historical-source qualification remains explicit.
- The same class source's RequestValidateRawRead rejects the cooked-byte
  end offset beyond PartitionLength before READ CD.
- [Microsoft adapter descriptor](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddstor/ns-ntddstor-_storage_adapter_descriptor)
  defines AdapterUsesPio. The repository's ata.c packet_uses_dma admits
  READ(10)/READ CD when dma_enabled and the channel DMA backend are set.
  Publish that live state as an additive MEDIA_CD_INFO capability bit;
  retain its record size and every field offset.
- [Microsoft GET_CONFIGURATION](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddcdrm/ni-ntddcdrm-ioctl_cdrom_get_configuration)
  specifies STATUS_INVALID_BUFFER_SIZE above 65535 output bytes;
  [Wine 10.0 error mapping](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/error.h)
  maps it to ERROR_INVALID_USER_BUFFER (1784).

Lifetime decision: under a short descriptor-table lock, acquire a cursor
reference and duplicate the native descriptor for each active CD operation.
Release the table lock before disk I/O or waiting for the shared cursor.
Close detaches only its handle reference; reads, seeks and IOCTLs retain
their original slot, access, open flags and native file object even if the
public descriptor is closed and reused. All error paths release both pins.
No additional panic path or authentication result is introduced.

Tests will isolate each review regression, exercise production API bodies
for CreateProcessA/W, FreeLibrary and ExitProcess, and record unchanged-test
controls against both the Round 18 head and its parent. Secdrv replay is an
existing regression suite, not evidence of a new CD fix.

### Round 19 implementation evidence and qualifications

This section supersedes Round 18's statements that media generation resets
class locks, that the adapter is always PIO, that GET_MEDIA_TYPES_EX is only
inserted-media geometry, and that every OVERLAPPED read leaves the file
cursor unchanged.

- Every active CD read, seek and IOCTL holds a cursor reference and an
  atomic F_DUPFD_CLOEXEC native-description pin. The table lock does not
  span disk I/O. Duplicates share the immutable slot/access/open flags and
  the synchronous cursor. A deterministic close/reopen at the packet
  boundary reproduces both old read/seek use-after-frees under ASan.
- MEDIA_REMOVAL keeps its physical-device count across UNIT ATTENTION
  generation advances; failed PREVENT/ALLOW transitions retain the count.
  This is the simple physical count from the cited contract, distinct
  from EJECTION_CONTROL's protected per-file count.
- Synchronous explicit-offset reads set the shared cursor to offset plus
  bytes read. Asynchronous handles require OVERLAPPED and leave the cursor
  unchanged. OVERLAPPED offset fields remain the caller's input; the
  dedicated OVERLAPPED contract explicitly says the system does not modify
  them, resolving the ambiguous wording on the ReadFile page.
- RAW_READ obtains real capacity and rejects an out-of-range cooked-byte
  extent with error 87 before READ CD. GET_MEDIA_TYPES_EX probes real MMC
  configuration and readiness, reports both class media entries on MMC
  drives, and clears mounted flags for an empty tray. No sector contents
  are reconstructed. The mounted writable entry is selected from current
  drive feature descriptors (random/incremental/restricted writable).
- The kernel publishes live block-read DMA admission through
  CIUKI_CD_CAP_PACKET_DMA=64 in the existing MEDIA_CD_INFO capability word.
  Record sizes and offsets stay fixed; the ABI oracle and generated API
  reference include the new constant. GET_CONFIGURATION output above
  65535 bytes now returns 1784.
- Seven independently selectable CD regression cases fail on both
  e2a30c3f0 and 39518bc87 with unchanged fixtures. Kernel mode/count cases
  fail on e2a30c3f0; the older parent lacks the class-lock service and DMA
  reporting. Four production API-boundary cases pass on Round 18 and fail
  on 39518bc87. Removing each production checkpoint call site independently
  also fails the relevant case (CreateProcessW delegates through A).

The implementation takes one temporary native descriptor per active CD
operation; descriptor/allocation failure is returned to the caller, with
all references released. This trades an additional descriptor for retaining
both kernel and SDK file-object lifetime without extending the native ABI.

Host ASan/UBSan checks used detect_leaks=0 under the owner's sandbox
exception. The full loader-store fixture build reaches the 32-bit Open
Watcom wcl tool and receives SIGSYS under seccomp; the separate 12-case
kernel-loader H0 subset passes. LSan, i386/H1 execution and that compiler
build remain outside-sandbox qualifications, with exact commands in
build/codex/safedisc-r19-report.md. These results do not establish original
GTA III disc authentication or resolve its FEEDFACE exit. The exact XP DDK
source revision and the title's actual CD request inventory remain the
Round 18 research/trial qualifications.
## Round 20: review corrections (design before implementation)

Sources checked for this round:

- [Microsoft RAW_READ](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddcdrm/ni-ntddcdrm-ioctl_cdrom_raw_read)
  and [RAW_READ_INFO](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddcdrm/ns-ntddcdrm-__raw_read_info):
  CDDA, YellowMode2 and XAForm2 return 2352-byte sectors with offsets in
  2048-byte units. The real LBA-format TOC lead-out bounds all three modes;
  READ CAPACITY is not a prerequisite on an audio disc. CiukiOS's ata.c
  already uses TOC capacity when a CDDA drive refuses READ CAPACITY.
- [Microsoft GET_MEDIA_TYPES_EX](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddstor/ni-ntddstor-ioctl_storage_get_media_types_ex)
  describes device-supported types. The Microsoft-derived [ReactOS master
  cdrom/ioctl.c](https://raw.githubusercontent.com/reactos/reactos/master/drivers/storage/class/cdrom/ioctl.c),
  RequestHandleGetMediaTypeEx, retains static IsMmc and always succeeds after
  a readiness failure. RequestValidateRawRead bounds the cooked-byte extent
  against PartitionLength for all three legacy track modes. This remains a
  later WDF reference, not a verified XP DDK revision.
- [Microsoft DuplicateHandle](https://learn.microsoft.com/en-us/windows/win32/api/handleapi/nf-handleapi-duplicatehandle)
  specifies another handle to the same object. Native duplication, metadata
  copying and source close must share the descriptor-table critical section.
  No table lock will span CD packet I/O or a cursor wait.
- [Microsoft MEDIA_REMOVAL](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddstor/ni-ntddstor-ioctl_storage_media_removal)
  counts physical-device/simple locks, unlike EJECTION_CONTROL's protected
  per-file locks. A close or media generation change does not erase them.

Implementation decision: obtain raw bounds from the drive's TOC, cache only
successfully discovered MMC/legacy capability per physical slot (never reset
it on disc change), retry a discovery UNIT ATTENTION once, and treat current
feature/readiness failures as unavailable mounted information. An unknown
drive still reports its guaranteed CD_ROM type, without inventing MMC
support. No disc bytes or authentication-success data are synthesized.
Historical diagnostic controls must use only public records and emitted
text, so the unchanged fixture compiles and reaches assertions on 39518bc87.

### Round 20 implementation evidence

The TOC-bound raw read, cached drive classification, best-effort mounted
information and atomic native descriptor/metadata transactions are now
implemented. [Microsoft READ_TOC_EX](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddcdrm/ns-ntddcdrm-_cdrom_read_toc_ex)
defines MSF=0 as LBA addressing and AA as the last complete session's
lead-out; [CDROM_TOC](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddcdrm/ns-ntddcdrm-_cdrom_toc)
excludes the length field's two bytes from its length. The raw-bound parser
checks the returned extent and complete eight-byte descriptors before
using that lead-out. No cooked-sector reconstruction is performed.

Nine isolated Round 20 CD cases and the existing Round 19 CD/Secdrv cases
pass with ASan/UBSan (the user-authorized sandbox LSan exception applies).
Two pthread cases deterministically pause after native duplication and
interleave source close/reuse, without a timing sleep. Historical controls
compile identical fixtures against 55f9c0f92 and 39518bc87: all six builds
succeed and 30 expected runtime assertion failures establish the controls.
In particular, both diagnostic cases now fail behaviorally on 39518bc87,
instead of referring to a helper or field that revision does not define.

Protect-trace, Kernel32 H0, both loader H0 sets, ATA/ATAPI, security, policy,
lock-level and record suites pass. Target compilation and generated-file
checks pass. No public header/ABI change, new panic path, vendor code or
security-policy exception was added. Physical/simple removal counts remain
in the kernel and survive handle duplication/close and medium changes;
the security design contract now records that behavior.

The exact commands/results and outside-sandbox LSan/H1 reruns are in
`build/codex/safedisc-r20-report.md`, also appended to the main report.
Unknown drive classification reports only the guaranteed CD_ROM type and
retries discovery on a later query; it never invents MMC support. Exact
historical XP DDK parity and original-disc authentication remain unproven.

## Round 21: unresolved drive classification (design before implementation)

This section supersedes Round 20's unknown-drive fallback. A successful
GET_MEDIA_TYPES_EX must enumerate the drive's supported types; an unresolved
MMC query cannot return the smaller pre-MMC enumeration.

Primary sources checked:

- [Microsoft GET_MEDIA_TYPES_EX](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddstor/ni-ntddstor-ioctl_storage_get_media_types_ex)
  (DDI, updated 2024-02-22) specifies device-supported media types.
- [ReactOS cdrom/ioctl.c](https://raw.githubusercontent.com/reactos/reactos/master/drivers/storage/class/cdrom/ioctl.c),
  master, RequestHandleGetMediaTypeEx: static IsMmc determines the supported
  enumeration before the readiness probe. Readiness affects mounted flags.
- [Microsoft classpnp/class.c](https://raw.githubusercontent.com/microsoft/Windows-driver-samples/main/storage/class/classpnp/src/class.c),
  main, ClassSendSrbSynchronous: one initial attempt and MAXIMUM_RETRIES
  further attempts for retryable errors, then return the last status.
  [ReactOS classpnp.h](https://raw.githubusercontent.com/reactos/reactos/master/sdk/include/ddk/classpnp.h),
  master, defines MAXIMUM_RETRIES as 4. These are public class-driver
  references, not an independently verified historical XP DDK snapshot.

Decision: retry discovery's media-change UNIT ATTENTION (06/28, mapped to
1110) at most four times after the first attempt. If discovery still cannot
classify the drive, return its error with zero bytes and leave the caller's
output and the unknown cache entry untouched. Cache only conclusive MMC or
pre-MMC replies, as before. Readiness and mounted-information handling do
not change. Tests cover two successive UNIT ATTENTION replies, recovery on
the last allowed attempt, exhaustion without reduced enumeration, and a
non-retryable discovery error followed by successful rediscovery.

Implementation evidence: all four new cases fail at runtime against the
unchanged 77b03ed2a production source and pass with this fix. The CD-ROM and
Secdrv H0 suites pass with ASan/UBSan; Kernel32 passes 25 host checks with
10 instructed i386/H1 exclusions. The i686 Windows target compilation and
API-reference check pass. Exact commands, limitations and outside-sandbox
LSan/H1 reruns are in `build/codex/safedisc-r21-report.md` and the appended
Round 21 section of `build/codex/safedisc-report.md`. No public ABI changes.


## Round 22: complete XP optical class and persistent decision diagnostics

Design recorded before implementation, after reading the complete directive.
The lane already equals the requested upd14a base b04d3d76f; no branch reset
is necessary. Round 22 extends the private x86 class encoders, using the
existing media descriptor pin and kernel ATAPI interface. No new public
ABI or kernel capability is planned. CD/DVD payloads and sense come from
the drive; only Windows record framing and device/adapter metadata are
encoded locally. Authentication is never answered by the class facade.

Primary sources consulted online and against local Wine 10.0 headers:

- [Microsoft optical DDI](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddcdrm/),
  [subchannel](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddcdrm/ni-ntddcdrm-ioctl_cdrom_read_q_channel),
  [volume read](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddcdrm/ni-ntddcdrm-ioctl_cdrom_get_volume),
  [volume write](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddcdrm/ni-ntddcdrm-ioctl_cdrom_set_volume):
  validate the records; query subchannel and audio mode page; retain channels
  when changing volume. Use the existing kernel audio/tray operations.
- [Microsoft storage DDI](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddstor/),
  [hotplug](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddstor/ni-ntddstor-ioctl_storage_get_hotplug_info),
  [media serial](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddstor/ni-ntddstor-ioctl_storage_get_media_serial_number):
  serial-number IOCTL is a USB request, not an ATAPI media serial source.
- [Microsoft partition query](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntdddisk/ni-ntdddisk-ioctl_disk_get_partition_info_ex),
  [writability](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntdddisk/ni-ntdddisk-ioctl_disk_is_writable),
  [inquiry](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddscsi/ni-ntddscsi-ioctl_scsi_get_inquiry_data),
  [capabilities](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddscsi/ns-ntddscsi-_io_scsi_capabilities),
  [miniport](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddscsi/ni-ntddscsi-ioctl_scsi_miniport),
  [mount name](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/mountmgr/ni-mountmgr-ioctl_mountdev_query_device_name).
- [Microsoft DVD DDI](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddcdvd/),
  [key read](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddcdvd/ni-ntddcdvd-ioctl_dvd_read_key),
  [structure read](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddcdvd/ni-ntddcdvd-ioctl_dvd_read_structure):
  report the real drive response on CD media, including its refusal.
- [ReactOS cdrom/ioctl.c](https://raw.githubusercontent.com/reactos/reactos/master/drivers/storage/class/cdrom/ioctl.c),
  [classpnp](https://raw.githubusercontent.com/reactos/reactos/master/drivers/storage/class/classpnp/class.c),
  [scsiport](https://raw.githubusercontent.com/reactos/reactos/master/drivers/storage/port/scsiport/ioctl.c),
  retrieved master: class framing, partition records, mount overflow replies,
  reserve/release and port validation. This is a later Microsoft-derived
  class reference, not a verified historical XP DDK snapshot.
- [Wine 10.0 cdrom.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/unix/cdrom.c)
  and local include/ntddcdrm.h, ntddstor.h, ntddscsi.h, ddk/ntddcdvd.h:
  x86 layouts and legacy interface inventory. Wine stubs are not evidence
  for disc information. [Linux v6.12 sr_ioctl.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/scsi/sr_ioctl.c)
  provides a second upstream MMC packet reference.

Diagnostics design: admit the first distinct CD codes in a separate bounded
per-process set before considering the shared protection budget. Preserve a
small numeric operation tail independently of the import ring, so cleanup
cannot erase the last CD/Secdrv operations. The nonzero-exit checkpoint and
final flush include this tail within the existing total trace line budget.
The real DeviceIoControl body records its scalar code even through dynamic
or ordinal resolution. No buffer contents enter either record path.


Round 22 implementation notes: CD completion records now enter a dedicated
`cdrom-ioctl` diagnostic event, allowed for NT-version processes even without
Secdrv tracing. The kernel admits 64 distinct codes independently of the
256 protection API records, emits a coded unsupported record and an explicit
saturation record, and retains the most recent 16 numeric CD/Secdrv operations.
The first nonzero-exit decision can use 512 lines beyond the ordinary
checkpoint allowance, while keeping 512 lines for the final tail; total trace
output remains at most 4096 lines. Every real DeviceIoControl body contributes
its code as scalar a0 to the import ring, including dynamically resolved calls.

The extended optical encoders are private to KERNEL32. They preserve native
file-object pins, handle access checks, the kernel session rule and the existing
administrator-only pass-through commands/data-out rule. Audio play/pause/stop
and tray requests use the established native media operations. SET_VOLUME,
RESERVE/RELEASE, REPORT/SEND KEY and SET READ AHEAD go through MEDIA_CD_SCSI;
commands outside its read-only list require the existing administrator role.
No code silently elevates a caller to obtain an XP-style success. This existing
policy qualification is explicit in the handoff inventory.

Partition/layout answers are Windows class metadata over real READ CAPACITY,
not fabricated sectors. Mount names/opaque identifiers describe CiukiOS device
objects, independent of the inserted medium; adapter limits and DMA/PIO come
from the real kernel descriptor. USB-only media serial requests and absent
miniport services fail rather than manufacturing a serial/miniport response.
The public references do not establish the exact historical XP binary response
for every unlisted control code, so universal XP class parity is not claimed.


Round 22 source-driven correction before final verification:
[Microsoft SCSI_GET_CAPABILITIES](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddscsi/ni-ntddscsi-ioctl_scsi_get_capabilities)
explicitly rejects port-created PDO targets, and the inquiry documentation
requires an HBA handle. ReactOS scsiport ScsiPortDeviceControl independently
rejects both on a LUN. Since this namespace opens CD devices rather than
HBAs, both return STATUS_INVALID_DEVICE_REQUEST / ERROR_INVALID_FUNCTION
without a drive packet. Device/adapter properties remain available through
STORAGE_QUERY_PROPERTY. Do not copy Wine's permissive legacy HBA facade into
this endpoint.


ClasspInitializeHotplugInfo confirms MediaHotplug is false for a drive
whose medium can be locked (the normal fixed ATAPI profile); it is not the
same flag as MediaRemovable. The new hotplug encoder uses that distinction.
Busy eject, write protection and timeout errno values map to 170, 19 and 121.

## Round 23 review: class authority and completion contract

Research checked 2026-12-13 before kernel changes. The complete review at
`build/lead-scratch/safedisc-review-120550-497155.md` identifies seven
findings; it lists no additional Low finding.

- [Microsoft DVD_SEND_KEY](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddcdvd/ni-ntddcdvd-ioctl_dvd_send_key):
  SEND_KEY accepts challenge, bus-key-2 and invalidate only; SEND_KEY2 has
  read/write access and accepts the other defined key types. Neither class
  route inherits the administrator check for arbitrary SPTI commands.
- [ReactOS DVD header](https://raw.githubusercontent.com/reactos/reactos/master/sdk/include/psdk/ntddcdvd.h):
  DVD_READ_STRUCTURE is packed to 17 bytes. The 24-byte record is the
  separate DVD_COPY_PROTECT_KEY header.
- [Microsoft buffered requests](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/buffer-descriptions-for-i-o-control-codes):
  capture the declared input length before any device side effect, including
  ignored tails; preserve input against output aliasing.
- [Microsoft mount query](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/mountmgr/ni-mountmgr-ioctl_mountdev_query_device_name):
  an overflow returns STATUS_BUFFER_OVERFLOW (80000005), error 234 and the
  length header; publish status and byte count before signalling completion.
- [Microsoft ejection locks](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddstor/ni-ntddstor-ioctl_storage_ejection_control)
  and [MCN](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddstor/ni-ntddstor-ioctl_storage_mcn_control):
  protected counts belong to the file object; unrelated unlocks cannot
  consume them, duplicates share them and final close releases them. MCN
  accepts attribute-only handles and temporarily disables automatic polling.
- [Microsoft generic file rights](https://learn.microsoft.com/en-us/windows/win32/fileio/file-security-and-access-rights):
  READ and EXECUTE include FILE_READ_ATTRIBUTES; WRITE alone does not. The
  protected-lock handle check uses that mapping, independently of data I/O.
- [ReactOS class handlers](https://raw.githubusercontent.com/reactos/reactos/master/drivers/storage/class/cdrom/ioctl.c),
  [classpnp](https://raw.githubusercontent.com/reactos/reactos/master/drivers/storage/class/classpnp/class.c),
  [storage header](https://raw.githubusercontent.com/reactos/reactos/master/sdk/include/psdk/ntddstor.h),
  [Wine 10.0](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/unix/cdrom.c):
  comparison implementations, with later-version features distinguished from
  the XP contract. No upstream implementation is copied.

Implementation decision: add a separate closed optical class packet operation
using the existing packet record. The kernel validates command fields and
payloads; this is never an administrator impersonation or arbitrary CDB
route. Keep MEDIA_CD_SCSI's policy intact. Track protected locks by native
file description in the kernel, with a final-close hook. Do not retain
per-file locks in process-local DLL state. Removal failures retain counts.
Numeric unsupported-code records escape both distinct-code and protection
budgets, including a failure following an earlier success for the same code.

Additional inventory sources and decisions:

- [STORAGE_SET_HOTPLUG_INFO](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddstor/ni-ntddstor-ioctl_storage_set_hotplug_info)
  validates the descriptor and persists removal policy. A typed native
  MEDIA_CD_POLICY request, admitted for a live local session or SYSTEM,
  stores one validated DeviceHotplug bit per physical slot in the machine
  Settings folder (`CDPOL00.CFG` through `CDPOL15.CFG`). SET additionally
  requires the actual native description's write grant. No caller path or
  arbitrary bytes are accepted; the fixed eight-byte record is committed
  through the production FAT/VFS. This avoids imposing caller HKLM write
  permissions on an otherwise valid class-device write handle. The
  [classpnp definitions](https://raw.githubusercontent.com/reactos/reactos/master/drivers/storage/class/classpnp/classp.h)
  name the equivalent Windows setting UserRemovalPolicy (orderly/surprise).
  DeviceHotplug describes OS removal policy, not fabricated drive data.
- [STORAGE_PROPERTY_ID](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddstor/ne-ntddstor-storage_property_id):
  DeviceIdProperty converts real INQUIRY VPD page 83h descriptors into the
  XP STORAGE_DEVICE_ID_DESCRIPTOR framing; unsupported VPD stays unsupported.
- [SET STREAMING](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddcdrm/ns-ntddcdrm-_cdrom_set_streaming)
  and the Microsoft-derived class handler encode a 28-byte performance
  descriptor. The source's Persistent=true keeps the setting, false restores
  defaults at medium change; this resolves the reversed Persistent wording
  on the Learn page in favor of the implementation. Kernel state, rather
  than DLL lifetime, owns the restoration policy.
- [FIND_NEW_DEVICES](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddstor/ni-ntddstor-ioctl_storage_find_new_devices)
  is a PnP inventory operation. The facade checks the kernel's current optical
  inventory; it does not issue a bus reset. ATAPI LUN requests for HBA rescan,
  reset and SMART prediction remain INVALID_DEVICE_REQUEST/error 1 when no
  corresponding port service exists. The permitted reset refusal statuses
  are documented by [RESET_DEVICE](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddstor/ni-ntddstor-ioctl_storage_reset_device).

The comparison source versions are Wine 10.0 and ReactOS master retrieved on
2026-12-13 (the latter includes a later WDF/Microsoft-derived class driver).
Those sources establish interface facts and are not an execution of an XP
binary or the owner's original disc. The Round 23 report records the exact
host checks, behavioral parent controls and outside-sandbox qualifications.

Round 23 host evidence: 5,589 ABI checks and 136 distinct devctls; 33,974
native file checks with no final descriptors, pins or pages; 1,502 device
authority checks; 399 policy selectors; the full ATA fixture; real FAT
hotplug-policy commit/remount; all 12 new CD and both diagnostic regressions
red against unchanged 55328d4a4 and green on the implementation. Strict
i686 COFF/ELF compilation passes, including the corrected H1 test's compile
and link. ASan/UBSan ran with the owner's sandbox-only leak-detection
exception. LSan, i386/H1 execution and Win16-compiler-dependent loader gates
remain assigned to the lead; no hardware or original-disc result is claimed.

## Round 24: class-driver review corrections (2026-12-13)

Research and implementation decision, recorded before code:

- [Microsoft DVD_KEY_TYPE](https://learn.microsoft.com/es-es/windows-hardware/drivers/ddi/ntddcdvd/ne-ntddcdvd-dvd_key_type)
  explicitly permits AGID invalidation through REPORT KEY. Admit format
  3Fh alongside the existing formats, with the same closed packet validation
  and native read-handle authority; do not broaden arbitrary SPTI access.
- [ReactOS cdrom/ioctl.c](https://raw.githubusercontent.com/reactos/reactos/master/drivers/storage/class/cdrom/ioctl.c),
  DeviceHandleReadDvdStructure, swaps the physical descriptor's three sector
  fields as well as its length, only when each entire field was transferred.
  Apply this to format 0 using the offsets in the
  [DVD header](https://raw.githubusercontent.com/reactos/reactos/master/sdk/include/psdk/ntddcdvd.h).
  Other descriptor payloads stay in their specified wire representation.
- [Microsoft SET_SPEED](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddcdrm/ni-ntddcdrm-ioctl_cdrom_set_speed)
  specifies INFO_LENGTH_MISMATCH/error 24 for short input, including the
  initial 12-byte record. Preserve full declared-input capture first.
- [Microsoft OVERLAPPED](https://learn.microsoft.com/en-us/windows/win32/api/minwinbase/ns-minwinbase-overlapped)
  defines Internal as the completed NTSTATUS. Replace device completions'
  private C007/Win32 encoding with native statuses for the errors this class
  produces. Decode these statuses in both GetOverlappedResult paths, keeping
  compatibility with other I/O producers' existing encoding. Status mappings
  are checked against [Wine 10.0's NT error table](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/error.h).
- DeviceHandleSetSpeed in the class-driver reference serializes descriptor,
  command and RestoreDefaults policy through ScratchBuffer_BeginUse/EndUse.
  Hold the existing optical policy mutex across SET STREAMING and successful
  policy publication, matching restoration's lock order (policy, then ATA).
  Failed commands retain the previous policy; user copies stay outside this
  lock. No new lock, limit, public ABI or panic path is needed.

Sources consulted on 2026-12-13: Microsoft Learn, Wine tag wine-10.0 and
ReactOS master (which contains later Microsoft-derived WDF class code).
They establish interface behavior, not an execution of an XP binary.
The Windows 98 Resource Kit does not define these NT DVD/class IOCTLs.
Tests use synthetic drive replies and the production native packet validator;
no original-disc authentication result is inferred.

Round 24 host evidence: all seven defect regressions compile against the
unchanged 2c43682fe production sources and fail at runtime there, then pass
with the fixes. The full ATA fixture, NT-device/CD class suite, shared
completion decoder, KERNEL32, diagnostics, trace, records, device security,
policy census and WNASPI32 checks pass within the sandbox's execution
limits. The ABI oracle passes 5,589 checks; strict i686 COFF/ELF compilation
and nm pass (91 strong SDK symbols, no duplicates). The native-layout gate
reports zero unclassified/stale entries; generated schema and API checks
pass. The full H1 NT-device fixture compiles/links only. LSan, i386 runtime
and original-disc qualification remain lead-owned; exact commands and
per-gate evidence are in the Round 24 report.

## Round 25: preserve optical completion status (2026-12-13)

Research and implementation decision, recorded before code after
`date --iso-8601=seconds` returned `2026-12-13T15:38:11+01:00`:

- [ReactOS cdrom/ioctl.c, RequestValidateGetConfiguration](https://raw.githubusercontent.com/reactos/reactos/master/drivers/storage/class/cdrom/ioctl.c)
  returns STATUS_INVALID_BUFFER_SIZE for output lengths above 65535.
  Add its missing completion mapping (C0000206 / error 1784).
- [Microsoft classpnp, ClassInterpretSenseInfo](https://raw.githubusercontent.com/microsoft/Windows-driver-samples/main/storage/class/classpnp/src/class.c)
  and [ReactOS cdrom/sense.c, SenseInfoInterpretBySenseKey](https://raw.githubusercontent.com/reactos/reactos/master/drivers/storage/class/cdrom/sense.c)
  map medium errors to STATUS_DEVICE_DATA_ERROR (C000009C), including
  unrecovered reads and medium CRC/ECC errors. An aborted command, including
  an interface CRC/parity sense, maps to STATUS_IO_DEVICE_ERROR (C0000185).
  Preserve the native sense-derived status in each active operation, clear
  it before every packet, and use it at class/ReadFile completion. A reverse
  Win32 mapping cannot distinguish DEVICE_DATA_ERROR from CRC_ERROR.
- [Wine 10.0's status table](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/error.h)
  maps both C000009C and C000003F to ERROR_CRC (23), and C0000185 to
  ERROR_IO_DEVICE (1117). Update both KERNEL32 completion decoders and the
  exported RtlNtStatusToDosError surface for these statuses and C0000206.
- [Microsoft SCSI_PASS_THROUGH](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddscsi/ns-ntddscsi-_scsi_pass_through)
  and [Wine 10.0 cdrom.c, CDROM_ScsiPassThrough/Direct](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/unix/cdrom.c)
  keep the target's SCSI status and sense separate from transport completion.
  Preserve successful SPTI completion with ScsiStatus=2 and the drive's sense
  for READ(10)/READ CD CHECK CONDITION; do not apply class-read translation
  to raw SPTI.

Sources consulted: Microsoft upstream main, ReactOS master (including later
Microsoft-derived class code), Wine tag wine-10.0 and Microsoft Learn.
These establish the requested XP-compatible interface behavior; no XP
binary was executed. The Windows 98 Resource Kit does not define NT optical
completion statuses. Tests use synthetic sense/packets only. No public ABI,
security policy, disc data or authentication decision changes are required.

Round 25 host evidence: seven regression invocations compile against
unchanged fa463ae56 production sources and fail at runtime there, then pass
with the corrections. Three preservation controls pass on both revisions,
including buffered/direct SPTI READ(10)/READ CD sense and aborted-command
CRC completion. The device/CD, shared decoder, exported RTL translation,
KERNEL32, ATA/ATAPI, diagnostics, trace, records, security, policy, WNASPI32
and loader gates pass within the sandbox's execution limits. The ABI oracle
passes 5,589 checks; strict i686 COFF/ELF compilation passes and nm reports
113 strong SDK symbols without duplicates. Two new protocol comments are
classified as reference vocabulary; layout classification has zero stale or
unclassified hits. Schema/API regeneration and checks pass without changes.

LSan and i386/H1 execution remain outside-sandbox qualifications. The
kernel-loader suite additionally reaches a 32-bit Watcom compiler forbidden
by seccomp (SIGSYS); its final sandbox rerun skips that fixture, with the
full outside-sandbox rerun recorded in `build/codex/safedisc-report.md`.
No QEMU, systemd scope, OS image build, git write or dev_diary edit was
performed. Host packets do not establish original-disc authentication.

## Round 26: DVD RPC scheme and session encoding (2026-12-13)

Research and narrow implementation decision, recorded before code after
running `date --iso-8601=seconds`:

- [ReactOS master, RequestHandleGetDvdRegion and DvdSendKey](https://raw.githubusercontent.com/reactos/reactos/master/drivers/storage/class/cdrom/ioctl.c)
  rejects RPC schemes other than 1 with STATUS_INVALID_DEVICE_REQUEST.
  SEND KEY assigns KeyFormat and AGID separately. Apply both rules at the
  existing packet/completion boundary; failed region queries publish no
  output bytes.
- [ReactOS SCSI CDB definitions](https://raw.githubusercontent.com/reactos/reactos/master/sdk/include/ddk/scsi.h)
  allocate six bits to KeyFormat and two to AGID. Mask the format before
  combining it with the validated session, including DvdDiskKey (80h).
- [ReactOS DVD records](https://raw.githubusercontent.com/reactos/reactos/master/sdk/include/psdk/ntddcdvd.h)
  place RpcScheme at byte 2 of DVD_RPC_KEY, hence byte 6 of REPORT KEY's
  response. Compare that byte only after the existing transfer-length check.

Sources consulted online on 2026-12-13; these are interface references,
including later Microsoft-derived driver code, rather than XP execution
evidence. The Windows 98 Resource Kit does not define these NT DVD IOCTLs.
Synthetic host cases check rejected schemes, successful scheme 1,
native completion status and all four session IDs. No public ABI or
security-policy changes are needed. Round 26 evidence and exact lead reruns
are recorded in `build/codex/safedisc-report.md`.

Round 26 evidence: all 104 CD fixture invocations pass. Five regressions
fail at runtime against unchanged 8144ca3c0 production sources, and three
preservation controls pass there and after the fix. NT-device, KERNEL32,
diagnostics, trace and records suites pass within sandbox execution limits;
5,589 ABI checks, strict i686 COFF compilation and generated-file/layout
checks pass. LSan and i386/H1 execution remain lead-owned outside-sandbox
qualifications, with exact rerun commands in the report. No original-disc
or hardware result is inferred.
## Round 27: port requests and the optical decision history

Research checked on 2026-12-13. This round covers boot 176 only. The raw
window remains local under `build/codex/safedisc-r27/`.

### Sources and decision before implementation

| Source/version | Relevant behavior |
| --- | --- |
| [Microsoft GET_INQUIRY_DATA](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddscsi/ni-ntddscsi-ioctl_scsi_get_inquiry_data), DDK interface | User callers open the HBA; device information uses STORAGE_QUERY_PROPERTY. |
| [Microsoft GET_CAPABILITIES](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddscsi/ni-ntddscsi-ioctl_scsi_get_capabilities), DDK interface | Legacy adapter request; fails on a port-created PDO. |
| [ReactOS scsiport/ioctl.c](https://github.com/reactos/reactos/blob/master/drivers/storage/port/scsiport/ioctl.c), master inspected this round, SpiGetInquiryData/SpiDeviceControl | Inquiry/capabilities reject a LUN with STATUS_INVALID_DEVICE_REQUEST before buffer sizing. Adapter inquiry enumerates cached LUN INQUIRY records; undersized adapter buffers return STATUS_BUFFER_TOO_SMALL. Dump pointers expose a kernel crash-dump interface. MINIPORT is unimplemented in this source. |
| [ReactOS ntddscsi.h](https://github.com/reactos/reactos/blob/master/sdk/include/psdk/ntddscsi.h), master, DDK-compatible definitions | x86 bus header: NumberOfBuses at 0, BusData at 4; bus entry 8 bytes, InquiryDataOffset at 4; inquiry header 12 bytes before raw data. Offsets are buffer-relative, ULONG-aligned; final NextInquiryDataOffset is zero. |
| [Microsoft RESCAN_BUS](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddscsi/ni-ntddscsi-ioctl_scsi_rescan_bus), [MINIPORT](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddscsi/ni-ntddscsi-ioctl_scsi_miniport) | Rescan targets the legacy adapter FDO. Miniport responses depend on the HBA implementation, with an SRB_IO_CONTROL header and input/output extent. |
| [Microsoft querying SCSI Port](https://learn.microsoft.com/en-us/windows-hardware/drivers/storage/querying-scsi-port-for-hardware-information) | Adapter/device descriptors are the PnP replacements for the two legacy queries; adapter properties on a device PDO forward to its adapter. |
| [Wine 10.0 cdrom.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/unix/cdrom.c), GetInquiryData/CDROM_ScsiGetCaps | Wine instead permits these queries on a CD fd and constructs a one-device bus. This diverges from the documented PDO interface; its inquiry implementation does not validate OutBufferSize. Do not copy that behavior. |
| [ReactOS cdrom/ioctl.c](https://github.com/reactos/reactos/blob/master/drivers/storage/class/cdrom/ioctl.c), RequestHandleUnknownIoctl, and [classpnp/class.c](https://github.com/reactos/reactos/blob/master/drivers/storage/class/classpnp/class.c), ClassDeviceControl | Unhandled class controls go down the device stack, not sideways to an adapter handle. These current sources are later implementations, not an XP binary oracle. |
| [ReactOS cdrom/sense.c](https://github.com/reactos/reactos/blob/master/drivers/storage/class/cdrom/sense.c), SenseInfoInterpretBySenseKey/RefineByScsiCommand | Medium errors are terminal DEVICE_DATA_ERROR; hardware and some not-ready errors can retry; default retry bound is four, smaller for synchronous discovery. This is later WDK-derived code, not proof of every XP retry detail. |
| [Microsoft classpnp/class.c](https://github.com/microsoft/Windows-driver-samples/blob/main/storage/class/classpnp/src/class.c), ClassInterpretSenseInfo, and [classp.h](https://github.com/microsoft/Windows-driver-samples/blob/main/storage/class/classpnp/src/classp.h), current WDK sample with legacy branches | Medium errors are terminal; the legacy generic class I/O budget is eight, discovery one. This is distinct from cdrom's four-retry policy and from transport recovery. Do not transplant one layer's count into another. |

Decision: retain GET_INQUIRY_DATA/GET_CAPABILITIES refusal on the CD LUN,
including a zero returned length and untouched output. Do not invent an HBA
enumeration for this handle. STORAGE_QUERY_PROPERTY continues to use real
drive INQUIRY and live kernel DMA/transfer limits. No new crash-dump pointers
or arbitrary miniport/kernel interface is exposed. The exact XP atapi.sys
user-mode dump-pointer and HBA-specific miniport behavior still needs an XP
oracle; current sources do not establish it.

The 64 KiB successful read is correlated with the first file-load interval
for `00000410.256` (size 66614), three reads, no seeks, high position 66614.
It starts at the same tick as that interval and accounts for its 2787 ms
maximum. The exact read offset is absent from the capture; a sequential
first read at zero is an inference. The second load of that file takes
21 ms with no transport wait. The slow read reports 33 cache hits, zero
chain steps/FAT reads and about 2783 ms in transport. That establishes
successful waiting in the optical transport path, not a timeout or a
damaged-sector error. The log cannot distinguish queue/cache-fill waiting,
spin-up, seek and firmware recovery. CiukiOS's cooked
filesystem path uses READ(10), its raw path READ CD; the cache operates on
2048-byte cooked sectors. Existing NOT READY 04/01 waits and transport EH
are separate from medium-error completion. No evidence justifies reducing
deadlines, changing the drive's read-recovery mode page, or adding retries
to successful reads. Keep those policies and add measured packet evidence.

Implementation design: keep separate bounded recent tails for CD IOCTLs,
Secdrv and file operations, independent of the import/cleanup ring and
shared protection-record cap. Capture scalar handle, thread, exact 64-bit
offset, requested/completed bytes, error and elapsed time. Preserve Secdrv's
written/answer fields. Filesystem CD history also carries the existing
provider file ID and drive, without names or contents. At a nonzero-exit or
exit flush, reserve space for these tails inside the existing 4096-line
limit. SDK events preserve last error and never inspect user buffers for
diagnostics. Kernel file capture runs on the retained file object at the
serialized cursor boundary; it allocates nothing and emits no log under a
VFS lock. Slow optical packets record elapsed time and issued commands,
so firmware delay can be separated from OS retries on the next trial.
The packet measurement starts after channel admission. A slow file call
without a matching slow packet may reflect admission/cache waiting or
several packets each shorter than the 250 ms reporting threshold.
The existing named file-load interval gains the provider file ID in its
position record, allowing an exact join to the numeric file history.

Audit result: the six legacy SCSI controls remain outside the CD LUN's
adapter interface. Dump/free-dump pointers explicitly fail without exposing
kernel state. MINIPORT now accepts a declared payload that fits either
buffer, then reports the absent miniport service; an insufficient combined
extent returns BUFFER_TOO_SMALL rather than INVALID_PARAMETER. These are
input-validation fixes, not a new HBA service. The storage property queries
retain the actual INQUIRY data and live adapter capabilities. No public
SDK/ABI record or access policy changes.


Round 27 host evidence: NT-device/CD, KERNEL32, ATA/ATAPI, diagnostics,
13 loader H0/static methods, the permitted kernel-loader corpus, trace,
filesystem/profile and 19 collector cases pass. Four regression groups
fail against unchanged c25b8dfd2 sources; inquiry and descriptor controls
pass there. The ABI oracle passes 5,589 checks. Canonical i686/frame-guard
compilation, both SDK COFF ABIs, ELF compilation, generated schema/API and
layout classification (zero stale/unclassified hits) pass. LSan and H1
execution remain explicitly unqualified in this sandbox. Exact commands,
exclusions, source limitations and lead reruns are in
`build/codex/safedisc-r27-report.md` and the appended Round 27 section of
`build/codex/safedisc-report.md`. No original-disc startup result is claimed.

## Round 28: request-specific optical diagnostics

Design recorded before implementation: retain RAW_READ's byte offset and
sector count from its validated local snapshot. Retain SPTI's opcode,
requested/actual transfer lengths, SCSI status and fixed-format sense
length/key/ASC/ASCQ from the local request and completion; never reread the
caller's buffers for diagnostics. Keep Win32 completion and SCSI status
separate: successful DeviceIoControl can carry CHECK CONDITION. Extend the
existing closed scalar history grammar, keeping the 16-entry control tail
and 4096-line dump budget. No protection or transport policy changes.

Sources inspected: [Microsoft SCSI_PASS_THROUGH](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddscsi/ns-ntddscsi-_scsi_pass_through)
separates ScsiStatus, DataTransferLength and sense; [ReactOS DDK header](https://github.com/reactos/reactos/blob/master/sdk/include/psdk/ntddcdrm.h)
defines RAW_READ_INFO's DiskOffset, SectorCount and TrackMode.
[Linux v6.12 scsi_lib.c](https://github.com/torvalds/linux/blob/v6.12/drivers/scsi/scsi_lib.c),
scsi_io_completion_action, normalizes the current command's sense and
prints sense only when valid. [Linux v6.12 sr.c](https://github.com/torvalds/linux/blob/v6.12/drivers/scsi/sr.c)
uses the command's sense buffer in sr_done; persistent drive state is not
request sense evidence. CiukiOS currently logs persistent d->sense_key on
any error, and omits READ(12) from its slow-packet selector.

Decision: pass a stack-local sense observation through the checked packet
and recovery wrapper, reset before each attempted request, and populate
only for the terminal valid REQUEST SENSE. Transport failures report
sense_valid=0 and zero sense scalars, without reusing EH-generated or old
drive sense. Include opcode a8 in the existing slow-read selector. These
records state observations only and change no retry, timeout or disc data.


Round 28 evidence: both SDK history cases, the extended kernel history
case and the three packet cases fail on unchanged 497490ff6 production
sources and pass with this patch. ATA/ATAPI, available NT-device/KERNEL32/
WNASPI32, diagnostics/core, trace, all 19 collector cases, ABI, canonical
i686/frame-guard and both SDK COFF/ELF compilation pass. The generated
schema and API reference are current. Six changed diagnostic vocabulary
hits retain reference/SYSTEM classification; one stale fingerprint retires.
The layout gate reports zero unclassified/stale hits. Public ABI/SDK
headers and transport/protection answers are unchanged. Exact commands,
results and mandatory outside-sandbox LSan/H1 reruns are in
`build/codex/safedisc-r28-report.md`, also appended to the main SafeDisc
report. Original-disc startup remains unqualified.
