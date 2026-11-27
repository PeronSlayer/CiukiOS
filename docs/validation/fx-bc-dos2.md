# DOS-3 remainder (fx-bc round 7, lane dos2)

Research date: 2026-11-10 (workstation `date -Is` checked before writing).
Directive: `docs/directives/fx-bc-round7.md`, lane `dos2`; lane rules in
`docs/directives/fx-bc.md`. Earlier DOS-3 work and its open items:
[fx-bc-dos.md](fx-bc-dos.md). This lane closes the four DOS-3 items left
there: Protected, the Suggest/Configuration wizard, complete foreign PIF
records and private AUTOEXEC PATH discovery.

All behaviour below is the Windows 98 behaviour of DOS sessions (V86
virtual machines and MS-DOS mode), not the Windows NT NTVDM. The Windows NT
PIF sections are read only for round-trip preservation.

## Sources

Primary:

- The owner's Windows 98 Resource Kit (read in place, `build/rskt`, never
  copied): `wrkc25_3.htm` "Understanding the Apps.inf File" (Table 25.1
  `[PIF95]` syntax, Table 25.2 option codes, including `gmp` Global memory
  protection, `dos` Real mode, `ems`, `mse`, `cdr`, `net`, `dsk`, `awc`,
  `rwp`), "Changing PIF Files" (PIF search: the program's folder,
  `\Windows\PIF`, "the path specified in Autoexec.bat", then Apps.inf),
  "Changing Memory Settings" (custom CONFIG.SYS/AUTOEXEC.BAT and the
  Configuration button for options such as EMS and Direct Disk Access),
  "Setting Paths" (the PATH of an MS-DOS-mode program is set in its
  AUTOEXEC.BAT box; a global path comes from AUTOEXEC.BAT; a Batch file may
  extend it); `wrkc25_1.htm` "Improved memory protection" (a global
  memory-protection attribute protects the MS-DOS system area from errant
  MS-DOS-based applications); `wrkc25_5.htm` (a VM's errant access: "the
  system notifies the user and ends the MS-DOS-based application").
- Microsoft, Windows 95 Resource Kit text [Setting Properties for MS-DOS-Based Applications](https://techshelps.github.io/MSDN/DNWIN95/HTML/S65BF.HTM):
  "Suggest MS-DOS Mode As Necessary ... If it detects such an application,
  Windows 95 runs a wizard to set up a custom command"; Specify a new
  configuration "or by clicking the Configuration button"; the AUTOEXEC.BAT
  box sets an MS-DOS-mode program's path.
- Microsoft's Windows 95 PIF manager header `PIF95.H`, as distributed with
  the upstream [386MAX source](https://github.com/sudleyplace/386MAX/blob/main/INCLUDE/PIF95.H)
  (read for its constants only; nothing copied): section signatures
  `MICROSOFT PIFEX`, `WINDOWS 286 3.0`, `WINDOWS 386 3.0`, `WINDOWS VMM 4.0`,
  `CONFIG  SYS 4.0`, `AUTOEXECBAT 4.0`; `MAX_CONFIG_SIZE`/`MAX_AUTOEXEC_SIZE`
  4096; the PfW386Flags "New for 4.00" bits `fGlobalProtect` 00080000h,
  `fRealMode` 00800000h, `fNoSuggestMSDOS` 04000000h, `fRealModeSilent`
  10000000h; `MEMINIT_GLOBALPROTECT`; `PRG_NOSUGGESTMSDOS`; `RMOPT_MOUSE` 1,
  `RMOPT_EMS` 2, `RMOPT_CDROM` 4, `RMOPT_NETWORK` 8, `RMOPT_DISKLOCK` 10h,
  `RMOPT_PRIVATECFG` 20h; the W286PIF30 field `PfMaxXmsK`.
- Microsoft, *Introducing Microsoft Windows 95*, Memory Protection
  ([bitsavers copy](https://ftpmirror1.infania.net/sites/bitsavers/pdf/microsoft/windows_95/Introducing_Microsoft_Windows_95_1995.pdf),
  as recorded in [fx-bc-dos.md](fx-bc-dos.md)): the protected system area
  plus additional INT 21h parameter checks.
- Microsoft [PROPPRG](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/ns-shlobj_core-propprg)
  (the same `PRGINIT_*` and real-mode option fields).
- Dr. Dobb's Journal, Undocumented Corner, July 1993 ([PIF structure](https://jacobfilipp.com/DrDobbs/articles/DDJ/1993/9307/9307l/9307l.htm)):
  the record chain from 171h, `next` FFFFh ends it, the `WINDOWS NT  3.1`
  section (two spaces) with the session AUTOEXEC/CONFIG paths at +0Ch/+4Ch,
  record order not significant, a `COMMENT` record read by both PIF editors.
- The existing field table of `apps/dosbox/pif.h` (Wine `winevdm.c`
  `pifhead_t`/`pif386rec_t`; Merzlikin's VMM 4.0 offsets, cited in
  [dos-program-properties.md](../design/dos-program-properties.md)).
- The MS-DOS Options registry of Windows 95/98 (HKLM\Software\Microsoft\
  Windows\CurrentVersion\MS-DOS Options\<option>: `CONFIG.SYS`,
  `AUTOEXEC.BAT`, `ORDER`, `StdOption`, `Flags`, `TipText`; CD-ROM StdOption
  4), described by [WinFAQ tip 103](https://www.winfaq.de/faq_html/Content/tip0000/onlinefaq.php?h=tip0103.htm)
  (secondary; used for the option model, not for any value).
- The pinned FreeDOS 1.3 Floppy Edition (`third_party/freedos/1.3`, boot
  disk `FREEDOS/CONFIGS/CONFIG.DEF` and `AUTOEXEC.DEF`): the memory-manager
  lines `DEVICE=...\HIMEMX.EXE`, `DEVICE=...\JEMM386.EXE X=TEST NOVME
  NOINVLPG` ("Expanded Memory" menu entry), `DOS=HIGH`/`DOS=UMB`, `CTMOUSE`,
  `SET BLASTER=...`; FDAUTO.BAT's `LBACACHE.COM`. K2043 `kernel/main.c`
  (pinned `third_party/freedos/kernel-master`): the master environment
  starts as `PATH=.`. K2043 `kernel/intr.asm`, `io.asm` and `console.asm`
  write variables and an INT operand inside code segments.
- RBIL (Ralf Brown's Interrupt List), INT 21h: the output buffers of
  functions 0Fh-17h/21h-24h/27h/28h (FCB), 1Ah, 29h, 38h, 3Fh, 44h-02h/04h,
  47h, 60h, 65h and LFN 7147h/714Eh/714Fh/7160h/71A0h/71A6h.

## Decisions

### Protected (PIF fGlobalProtect)

Windows 98: a per-program attribute that protects the MS-DOS system area
from the application, with additional INT 21h parameter validation; a
violation ends the application with a notice. The CiukiOS implementation:

- **Setting and interchange.** DFPB `protect`; Memory page "Protected";
  PIF 386 flag `fGlobalProtect`; Apps.inf `gmp`. CREATE boot flag
  `CIUKI_DOSVM_BOOT_PROTECT` (16; `CIUKI_DOSVM_BOOT_FLAGS` 31); the command
  record stays 136 bytes.
- **System ranges.** At the DFV2 final bind, `dos_unified.c` records the
  bound kernel text, kernel data (DGROUP: SDA, SFT, CDS, LoL, NLS, NUL) and
  the CIUKIDF driver extent as the protected system ranges
  (`struct dfv2_protect`).
- **Provenance.** A buffer named by an application's INT 21h registers is
  USER provenance; a write the DOS kernel or the VMM makes to its own
  structures is SYSTEM. An INT 21h issued from code inside a system range
  (the kernel or CIUKIDF) is SYSTEM. `dos_unified_user_write` refuses USER
  writes into a system range; `dos_unified_int21_output` lists the output
  buffer of every INT 21h function that has one (RBIL); the adapter
  (`dos_file_vm.c`) refuses such a call before the kernel runs (CF=1,
  AX=5; INT 21h/1Ah, which has no error return, is not executed), the
  monitor's direct 3Fh path declines first, and the IFS marks its
  direct-role register buffers (`ugwr`). SDA/SFT/CDS writes stay SYSTEM.
- **Detection and containment.** The structures the final bind validated
  (List of Lists pointers, SFT block headers, the six NLS tables, the
  CIUKIDF device header and the device chain from NUL) are re-checked at
  every process event (EXEC, child, exit, TSR). A damaged structure refuses
  the event and the adapter stops the VM with `DOSVM_FAULT` and one
  `[dosvm] protected_violation` record naming the structure; the stop
  discards the private C: changes not yet committed. Kernel text bytes are
  not hashed: K2043 keeps variables in its code segments and patches its
  own INT operand, so byte identity of text is not a DOS invariant and a
  hash would stop correct programs.
- **Not done here, and why.** Windows' VMM write-protects pages; that is a
  monitor page-fault path (`dosvm.c`/`v86.c`), excluded from this lane by
  the directive (the Duke3D lane works there). Page-granular trapping also
  needs provenance per faulting instruction, which the monitor does not
  carry. The parameter validation and structural detection above are the
  complete settings/launch/DFV2-layer part; page protection remains a
  monitor item.

### Suggest CiukiDOS mode and the Configuration options

- **Suggest.** DFPB `suggest` (default on, PIF `fNoSuggestMSDOS` cleared);
  Advanced "Suggest CiukiDOS mode as necessary", greyed while the program
  already uses CiukiDOS mode. At a launch in a window, a program whose
  Apps.inf section enables `dos` and whose profile is not set to CiukiDOS
  mode gets the suggestion before its command is typed: Set up CiukiDOS
  mode opens the Advanced settings prefilled (CiukiDOS mode on, a new
  configuration, the proposed options) for review, and the program is not
  started in the window; Run in a window continues; Don't suggest again
  stores the setting off. No program is classified by guesswork: the
  database (Apps.inf) decides, as in Windows 98. The wording of the dialog
  is CiukiOS's own.
- **Configuration...** (Advanced, enabled with "Specify a new"
  configuration): options EMS, mouse, CD-ROM, disk cache, command-line
  editing (DOSKEY) and sound card. Like the Windows 98 MS-DOS Options
  registry, each option is a set of CONFIG.SYS and AUTOEXEC.BAT lines;
  checking adds them (memory managers first), clearing removes exactly
  them, and the check marks follow the text. CiukiOS ships no real-mode
  drivers, so the lines come from the machine: the computer's own
  C:\CONFIG.SYS and C:\AUTOEXEC.BAT (the physical C: CiukiDOS mode boots),
  classified with the driver tables of `dosmode.h`, else installed driver
  files in the usual DOS folders with the FreeDOS 1.3 template lines and
  the Windows 98 startup-disk CD-ROM pattern (`/D:` device name). An
  option is complete only with its pair (EMS needs its EMS manager, the
  CD-ROM its driver and extension); otherwise it is shown "not installed
  on this computer". The machine is read when a dialog first needs it, not
  at every DOS Box start. Sound is offered only from the machine's own
  configuration (`SET BLASTER/SOUND/ULTRASND/MIDI`, the Creative and GUS
  tools, SBEMU), never invented. The proposal for a program is the options
  its Apps.inf names (`mse`, `ems`, `cdr` → `RMOPT_*`, stored in DFPB
  `realmode`) plus the machine's sound configuration. Network
  (`RMOPT_NETWORK`) and Direct Disk Access (`RMOPT_DISKLOCK`, Windows'
  volume lock for its protected-mode file system) are not offered: the
  first is not a line set this machine supplies, the second has no meaning
  when CiukiDOS mode boots alone.
- **Naming.** The UI says CiukiDOS mode everywhere; English and Italian
  strings are in the dosbox catalogue (Italian: "modalità CiukiDOS",
  glossary in `docs/design/localization.md`).

### Every Windows 9x PIF section, with round-trip preservation

- **Container.** `dosbox_pif_parse` reads the whole section chain (basic
  section plus up to 16 records, bounds as before, no section over the
  basic section or past the file). Known sections are 286, 386, VMM 4.0,
  CONFIG SYS 4.0 and AUTOEXECBAT 4.0; NT 3.1/4.0, COMMENT and any other
  record are foreign and kept byte for byte.
- **Reading.** New 4.0 flags (Protected, MS-DOS mode, its warning,
  Suggest); a 286-only PIF's XMS limit; the CONFIG/AUTOEXEC sections become
  the custom configuration when every line fits the editable bounds (24
  lines, 127/96 characters, printable ASCII); otherwise they are reported
  (`DOSBOX_PIF_KEPT_CONFIG`) and kept as written.
- **Writing.** "Write .PIF file" now merges into the PIF it replaces (the
  one beside the program, else the PIF Windows would read for it, which is
  never written). A field table maps each profile member to its PIF bytes or
  bits; only members whose value differs from what that PIF says are
  rewritten. Unknown bits, unedited bytes and foreign sections are copied
  unchanged, so an unchanged profile writes the same file byte for byte. A
  missing 386 or VMM section is added (Windows 9x writes both); a 286
  section is added only to a PIF without a 386 one. A new custom
  configuration replaces the CONFIG/AUTOEXEC sections (CR LF lines, a final
  CR LF and NUL); "Use current" removes them.
- **Inference recorded.** PIF95.H names the 4.0 configuration sections but
  not their text framing; CR LF lines ending in NUL is the inference
  (`MAX_CONFIG_SIZE` 4096 bounds it). The disk offset of `dwRealModeFlags`
  is not in any source found, so the real-mode options are stored in the
  CiukiOS profile only, never written to an unverified PIF offset; the
  PIF's unknown bytes, wherever Windows put them, are preserved.

### Private AUTOEXEC PATH discovery

- **Interface.** `CIUKI_DOSVM_PRIVATE_FILE` (27): one file of the caller's
  own private C: (unified base plus journal), read-only, own-session and
  without a VM, as TITLE_LIST; at most `CIUKI_DOSVM_PRIVATE_FILE_MAX` (8192)
  bytes, absolute 8.3 path of at most `CIUKI_DOSVM_PRIVATE_PATH_MAX` (128).
  Kernel: `dos_titles_read` (path validated before the volume is touched)
  and `dosvm_private_file`.
- **Derivation.** The guest's session shell runs C:\FDAUTO.BAT (the
  FreeDOS name of AUTOEXEC.BAT). `dospath.h` evaluates it as FreeCOM would,
  without running programs: the master environment starts as `PATH=.`
  (K2043), `PATH`/`PATH=`/`PATH ;`/`SET` change it, `%NAME%` expands, `CALL`
  runs another private batch, `GOTO` jumps (bounded steps), `EXIT` ends,
  `IF [NOT] EXIST` (including the `\NUL` directory test) is evaluated on the
  private C: and the native D: view; conditions that depend on a run
  (ERRORLEVEL, string comparisons) skip their line.
- **Use.** PIF lookup now follows Resource Kit order: beside the program,
  \Windows\PIF, then each PATH directory in order (guest C: through
  PRIVATE_FILE, guest D: as native C:), then Apps.inf and _default.pif.
  The former `DOSPATH`/Unix `PATH` environment fallback is removed: no
  launcher supplied it and the Unix PATH is not a DOS path. While another
  DOS window holds the journal the read is refused (EBUSY, the TITLE_LIST
  sharing rule) and the PATH step is skipped for that lookup, never guessed.

## Host evidence

Commands, results and exit codes are in `build/codex/fx-bc-dos2.md`. The
regressions fail on the code before this lane: the interfaces they call
(`dosbox_pif_build`, `dosbox_pif_lookup`, `dosbox_session_path`,
`dosbox_machine_scan`, `dos_unified_user_call`, `dos_titles_read`, the DFPB
fields) did not exist, and the behaviours they check (Apps.inf `gmp`
accepted, a merged PIF keeping NT/COMMENT sections, the PATH taken from the
private FDAUTO.BAT) were absent: the old `Disable=gmp` case was ENOTSUP and
the old save wrote the fixed 995-byte layout over every PIF. Five new
real-toolkit frames were reviewed as PNGs before pinning.

## Runtime qualification left to the lead

QEMU or hardware only: Protected refusal and violation records in a real
VM, PRIVATE_FILE against a real journal, the suggestion at a real launch
and a CiukiDOS-mode boot with Configuration lines. The exact checks are in
the report.
