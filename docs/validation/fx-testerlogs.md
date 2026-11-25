# fx-testerlogs: beta testers collect and send logs

Directive: [`docs/directives/fx-testerlogs.md`](../directives/fx-testerlogs.md)
(owner decision 2026-11-25 00:30). Worktree `wt/testerlogs`, base `16abb7aef`.
Host evidence only; no QEMU, no image build, no hardware run.

## Research

| Source | What it establishes | Decision |
| --- | --- | --- |
| Windows 98 Resource Kit, ch. 27 "Troubleshooting Tools", Table 27.1 (`build/rskt/wrkc27_2.htm`) | MSInfo "displays system information, such as hardware resources, devices installed, and the corresponding device drivers"; File > Save writes `.nfo`/`.txt`; Dr. Watson "automatically creates a log file when an application fault occurs ... in the \Windows\Drwatson directory with a .wlg extension" and "cannot create a snapshot in the event of a system hang"; the Windows Report Tool (`Winrep.exe`) "gathers system information and uploads it using HTTP to a support provider", including an MSInfo snapshot | One tester action gathers the same three classes (system information, fault logs, startup records). CiukiOS keeps the crash reports (CRASHn.TXT / WCRASHn.TXT, Dr. Watson's place) and adds the hang evidence Dr. Watson lacks (black box, hangdiag). Unlike WinRep, **nothing is uploaded** (owner decision): the tester saves the file and sends it. |
| Resource Kit ch. 27 "Troubleshooting Procedures" (`wrkc27_3.htm`) | "To check whether a specific driver is stalling the computer: ... hold down the left CTRL key ... select Logged (Bootlog.txt). Search Bootlog.txt for errors" | The Startup menu's Logged choice is the early-hang tool: item 2 becomes "Logged (start with diagnostic logging)" and writes through to disk. |
| Resource Kit ch. 5 "System Startup Files" (`wrkc05_4.htm`, Tables 5.11/5.12) and "Using Startup Menu Options" Table 5.15 (`wrkc05_8.htm`, cited by `docs/design/startup-recovery.md`) | Bootlog.txt "describes the system startup processes", is written in sequence in about five sections, and loadfailed/Error/Fail entries locate the failing component | The boot logs of the current, previous and last failed boot are the core of the archive; their end state is named in the manifest. |
| PKWARE APPNOTE 6.3.10 (<https://pkware.cachefly.net/webdocs/casestudies/APPNOTE.TXT>), 4.3.7 local file header, 4.3.12 central directory header, 4.3.16 end of central directory, 4.4.3 version needed (2.0 deflate), 4.4.2 version made by (0 = MS-DOS), 4.4.4 general purpose flag (bit 3 descriptor, bit 11 UTF-8), 4.4.5 method 0/8, 4.4.7 CRC-32 | The fields and values the writer emits | `archive.c` `hr_zip_*`: sequential writer, every entry compressed whole before its local header (no data descriptor, flag 0), ASCII 8.3-friendly names, no ZIP64 (entries under 16 MiB). |
| Microsoft FAT Specification, section 7 (<https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf>) | MS-DOS date/time: years from 1980, 2-second resolution | `hr_dos_time`, UTC (the tester's zone is not recorded). |
| RFC 1951 (DEFLATE) through the repository's stb compressor (`third_party/stb`, already used by CIUKILOG.GZ) | Raw DEFLATE is the zlib stream without its 2-byte header and Adler-32 | The same stb instance (archive.c) serves gzip and ZIP; no new compressor. |
| XF-6 reader (`sdk/libzip`, minizip 1.3.1 + zlib 1.3.1 inflate, [fx-xf6](fx-xf6.md)) | XF-6 is a ZIP **reader**; no ZIP writer existed in the tree | The directive's "xf6 zip writer" does not exist: a writer was added and is verified by reading every archive back with the XF-6 reader, Python `zipfile` (CRC of every member) and Info-ZIP `unzip -t`. |
| RFC 1918 (10/8, 172.16/12, 192.168/16), RFC 3927 (169.254/16), RFC 6598 (100.64/10), RFC 4291 section 2.2 (IPv6 text forms), IEEE EUI-48 colon/hyphen notation, RFC 5322 addr-spec (simplified), RFC 2812 section 2.3.1 (IRC prefix `nick!user@host`), Telegram FAQ username rule (5 to 32 of a-z, 0-9, `_`; not re-fetched in this session) | The shapes of the personal identifiers in records | `scrub.c` recognisers; private and public IPv4 are told apart (`<lan-ip>`/`<ip>`), loopback, unspecified, broadcast and netmasks stay. |

Existing pieces audited first: Hardware Report (`apps/hwreport`: CIUKIREP.TXT with
a whitelist log filter, CIUKILOG.GZ of the three boot logs, USB generation checks),
Setup's Rescue copy (`apps/setup/rescue.c`: raw SETUP.LOG/HARDWARE.TXT/SETUP.STATE/
BOOT.LOG to a dated USB folder), the LOGS folder (folder ID 64: BOOT.LOG, BOOT1.LOG,
BOOT2.LOG and their segments BOOT*.Lnn after fx-t23logs D2, SCANDISK.LOG, SFC.LOG,
SELFTEST.LOG, CRASHn.TXT/WCRASHn.TXT, SSH.LOG, NETSURF.LOG) read through the SYSTEM log
service (administrators), the black box (raw sectors, replayed as `[blackbox]` lines
at the start of the next boot's BOOT.LOG), panic records (`PANIC` in the black box
and the log), the hang report (`ciuki_hang_report`, `[hangdiag] previous boot: ...
end=N`), the boot status (`ciuki_recovery_status`, `[bootstat]`), the power stage
records (`[power] previous shutdown ... final=1|record=none`), the area self-test
report (`/Documents/SelfTest/AREAREPORT.TXT`) and `ciuki-logs`/`ciuki-status` over SSH.

## What was built

- **One action, one file.** `hwreport --collect` opens "Collect logs for CiukiOS":
  a summary of what is included and what is removed, the list of parts with
  size and state, the destination (USB stick first, floppy, other or mapped
  drives, Documents) with its free space, the size estimate (expected and upper
  bound), Save with a confirmation, progress (percent and current part) and
  Cancel. The result names the saved file and how many parts could not be
  collected; the list says which and why. Entry points: Start > Programs >
  Accessories > System Tools (`SH_ACT_COLLECT_LOGS`, beside Hardware Report, with
  the ZIP type icon `package-x-generic`),
  the Hardware Report window (button), CiukiOS Help's Help menu and its topic
  "Reporting a problem", the program-fault dialog (third button "Collect
  logs...", key L) and the failed restart/shut-down dialog
  (`DESK_DIALOG_SHUTDOWN_FAILED`: OK, Collect logs...). The desktop admits
  `DESK_LAUNCH hwreport --collect` from any client (it only opens the window).
- **CIUKILOG.ZIP** (`bundle.c`): `README.TXT` (what is in it, what was removed,
  how to send), `MANIFEST.TXT` (mode, level, each boot's end and the record
  that decided it, every item with state, size read, filtered and stored, and
  the filter's replacement counts), `HARDWARE/CIUKIREP.TXT`, `BOOT/BOOT*.LOG`
  and segments, `STATE/RECORDS.TXT` (black-box, panic, hangdiag, bootstat,
  fault, hung-task, power and ASD records per boot), `STATE/DRIVERS.TXT` (the
  last 40 display, 3D, audio and network records of the current boot),
  `STATE/STATE.TXT` (live hang report, boot status, display/recovery, 2D
  engine, network state without addresses, driver bindings), `LOGS/SCANDISK.LOG`,
  `SFC.LOG`, `SETUP.LOG`, `SELFTEST/SELFTEST.LOG`, `AREAREPORT.TXT`, `CRASH/*`,
  `SYSTEM/BUILD.TXT`, `BASE.TXT`. SSH and NetSurf logs are never included.
- **Boots kept**: the current one and the previous one always; BOOT2 only when
  it is the last failed boot (BOOT1 did not fail and BOOT2 did not end cleanly).
  A boot's end is read from the next boot's `[hangdiag] previous boot ... end=`
  (1 clean, 2 watchdog, 3 unclean) or `[power] previous shutdown` (final=1
  clean, final=0 or record=none failed); in Rescue the last boot is classified
  from its own `[power] shutdown stage=` tail.
- **Budgets**: full collection keeps whole files, segments newest first up to
  16 MiB per boot; the compact collection (a floppy, or less free space than
  the upper bound) keeps the first 128 KiB (protected prefix with the black-box
  replay) and the newest 192 KiB of each boot, 64 KiB of other files. Measured
  on the three trial logs of 2026-11-22 (read in place, numbers only): the
  filtered logs compress 4.6:1 to 6.8:1, filter plus compression ran at about
  35 MB/s on the host; the estimate uses 4.5:1, the upper bound 2:1.
- **Privacy filter** (`scrub.c`), applied to every text that enters the archive
  (logs, generated texts, boot reasons): known names (accounts and profile
  folders, `USERNAME`, the computer name, workgroup, sharing comment and share
  names from `sharing.cfg`), profile paths (`CiukiOS\Users\<user>`, `Users`,
  `Windows\Profiles`, `Documents and Settings`) and the names of files under
  user and shared document folders (`<name>.ext`, well-known folder names kept),
  IPv4/IPv6/MAC, e-mail, IRC prefixes, `@handles` and `t.me/` links, URLs, host
  names with a known TLD, and the values of keys that carry typed or personal
  text (`title=`, `text=`, `label=`, `user=`, `server=`, `password=`, HID report
  `bytes=`, ...). Numbers and register values of those keys stay (`[pci]
  command=0147`, `[3d] token=12`, `bytes=4096`); record tags and key names are
  never replaced. Control bytes become `?`.
- **Failures**: an absent source is `missing`, an unreadable one `failed` with
  its error, a read error in the middle keeps what was read plus a marker
  (`partial`), a generated text that failed is written as "Not collected:
  error N". A full destination, a removed or changed USB medium, a sink error
  or Cancel stop the archive: the temporary `CIUKILOG.TMP` is deleted and an
  earlier `CIUKILOG.ZIP` is kept (it is replaced by rename only once the new
  file is complete, synced and the medium generation is unchanged).
  A non-administrator gets the parts it can read and is told so.
- **No boot**: Safe mode runs the same program (mode recorded as "safe mode");
  the Setup CD's Rescue page button "Collect logs to USB" writes CIUKILOG.ZIP
  from the installed disk (legacy `X:\SYSTEM\LOGS` or native
  `X:\CiukiOS\System\Logs` layout, read only, names from its profile folders
  and sharing settings) to the USB volume only, then the existing raw dated
  copy as before. Startup menu 2 "Logged (start with diagnostic logging)"
  (also the L key) makes the boot log write every record at once and the
  black box every 250 ms (`boot-log-publication.md` amendment).
- **Localisation**: every window, dialog, menu and Setup string is marked and
  translated (hwreport 58, setup 10, desktop 2, accessories 5 entries);
  archive texts (README/MANIFEST) stay English like the kernel logs
  (`localization.md` rule), marked `l10n-ignore`.

## Decisions taken here (for the lead to confirm)

1. The ZIP writer is new (`hr_zip_*` in `archive.c`); "xf6 zip writer" did not exist.
2. Redaction filter for the archive, whitelist kept for CIUKIREP.TXT.
3. Startup menu item 2 is renamed instead of adding a tenth item; no boot-info
   flag is free and Logged already selects the verbose producers.
4. Setup's Rescue button keeps its raw dated copy after writing CIUKILOG.ZIP
   (the lab's existing workflow); the page and the release notes tell testers to
   send CIUKILOG.ZIP. Retiring the unfiltered copy is the owner's call.
5. Any client may open the collector (`DESK_LAUNCH hwreport --collect`).
6. The fault dialog widens from 420 to 480 px for its third button.

## Verification

Exact commands and exit codes: `build/codex/testerlogs-report.md`. In short: the new
`tests/host/test_testerlogs.py` (ZIP read back by the XF-6 reader, Python `zipfile`
and Info-ZIP; privacy fixtures; boot selection; compact windows; Rescue
classification; missing, unreadable, short-read, full-destination, medium-change
and cancel paths; the desktop adapter with the log service, the older-kernel
fallback and a non-administrator), the Setup suite with the new rescue test, the
boot-log test with diagnostic logging, the assembled Startup menu, the l10n
catalogue/lint/app/desktop lanes, the area self-test suite, the native-layout
classification gate and the desktop v3/icon/icon-audit/accessories suites pass.
Pre-existing reds met on this base and left alone: `test_hwreport.py`
`test_smbios_identity` (`task.h:345`), `test_desktop.py` `test_control_display_modes`
(Control Panel desktop-icon combo) and `test_payload_fixture_growth_and_license_readback`
(build artifact absent in a fresh worktree).

## Remaining

- QEMU and hardware: the window, the dialogs, the Rescue path on the Setup CD,
  real USB/floppy destinations and the diagnostic-logging cadence are host-tested
  only. The release notes keep the report destination as a placeholder.
- Rescue reads each file whole (4 MiB cap per file, 32 MiB archive in memory);
  a larger file is listed as unreadable. The Rescue page has no progress display
  (it runs synchronously, as the raw copy did).
- The privacy filter cannot recognise a personal name it was not given that is
  not in a path, address or key it knows (free text in program output, the
  `[console]` lines); USB volume labels and removable-drive file names outside
  user folders are only covered by `label=` and identity words.
