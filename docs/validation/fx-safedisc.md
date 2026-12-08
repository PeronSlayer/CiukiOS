# fx-safedisc: SafeDisc 2 as Windows 98 runs it (rounds 1–3, 2026-12-08)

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

Step 5 compares part of VMM's code with retail Windows 98 SE. Matching it
needs Microsoft's bytes, which CiukiOS cannot ship. Options are an owner
licensing decision: none (the title does not run), or bytes taken at run time
from the owner's own licensed Windows 98 media, never committed.

### D3. Configuration Manager device keys (step 9)

Lead decision of round 2, implemented: section 7.3.

### D4. MSCDEX track count (step 10)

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
