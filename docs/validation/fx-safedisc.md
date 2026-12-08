# fx-safedisc: SafeDisc 2 as Windows 98 runs it (round 1, 2026-12-08)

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
| 9. Drive letter | Walks `HKEY_DYN_DATA\Config Manager\Enum`, follows `HardWareKey` to `HKLM\Enum\SCSI\…` (Class CDROM, `SCSITargetID`, `SCSILUN`, `CurrentDriveLetterAssignment`) and the IDE controller key; without them: "Missing CD-ROM … Err. 1001/1601" | Configuration Manager registry | **not yet**: HKDD is empty by contract (D3) | RD 391, 757 |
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

The registry server keeps `HKEY_DYN_DATA` empty by contract. Proposed change:
it publishes, from `/dev/media`'s optical slots, the Windows 98 SE keys of
each ATAPI drive: a Config Manager node with `HardWareKey`, `Problem=0`,
`Status`; `HKLM\Enum\SCSI\<vendor><product>_<rev>\…` with `Class=CDROM`,
`SCSITargetID` = unit (the WNASPI32 target above), `SCSILUN=0`,
`CurrentDriveLetterAssignment`, `DeviceType=5`; and the IDE controller key.
Read-only, volatile, derived from kernel state. Risk: low (public device
facts). Needs the contract amendment and the full value set (rust-dos
`registry.rs` documents it).

### D4. MSCDEX track count (step 10)

The request reaches CDFS's MSCDEX interface from a 16-bit DLL through
DPMI 0300h. Providing it needs the Win16 thunk path (KRNL386 through
KERNEL32 35–37 and `QT_Thunk`), which the owner moved after the 1.0 Beta
(2026-10-20), plus an INT 2Fh 15xx answer from the CD's TOC. Sequencing
decision for the lead.

### D5. Contract

`docs/design/win32-personality-contract.md` N2/Q11 (`:82`, `:1694`, `:2285`)
still exclude kernel-level copy protection; the owner's 2026-12-08 decision
needs to be written there by the lead.

### Risks of what is implemented

| Risk | Assessment |
| --- | --- |
| Raw sector content | The readable sectors of a data disc are already readable through the mounted volume by the same callers; raw headers, EDC/ECC and sub-channel add no user data. |
| Drive state | Only SET CD SPEED and spin-up change drive state; eject, lock, stop, audio transport and mode pages are refused. |
| Cross-session | The caller rule equals CD audio's; a process of a background session could still read the disc in the drive. Same as Windows 98 (any process). |
| Channel occupancy | A read of a mastered-unreadable sector holds the channel for the drive's retries (3–6 s, deadline 30 s); a program issuing many such reads slows a disk sharing that IDE channel. Windows 98 has the same property. A per-process budget is possible if the lead wants one. |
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
