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

## Round 2 (2026-11-25): design-conformance review

The lead's Codex review of `42859c8a1` (`build/codex/review-testerlogs-1.md`)
found twelve defects. All twelve are closed below, each with a host test that
fails on the round-1 sources. The lead's principle for the filter: an
**allow-list, not a deny-list**.

### Sources added in round 2

| Source | What it establishes | Decision |
| --- | --- | --- |
| RFC 4291 section 2.2 item 3 (<https://www.rfc-editor.org/rfc/rfc4291.html#section-2.2>) | The mixed form `x:x:x:x:x:x:d.d.d.d` is a valid IPv6 text form; `::` appears once | `ipv6_at` takes an IPv4 tail as two groups (`2001:db8:...:192.0.2.1`, `::ffff:192.168.1.2` are one `<ipv6>`). |
| RFC 5322 section 3.4.1 (<https://www.rfc-editor.org/rfc/rfc5322.html#section-3.4.1>) | `local-part = dot-atom / quoted-string`, `domain = dot-atom / domain-literal` | `email_at` accepts a quoted local part (`"alice.smith"@...`), every atext byte (`'`, `+`, `=`, ...) and a domain literal (`bob@[192.0.2.1]`); the domain may end in any top-level domain. |
| IANA Root Zone Database (<https://www.iana.org/domains/root/db>) | The set of top-level domains is open-ended (more than a thousand generic TLDs) | No TLD list: a dotted name with an alphabetic last label of two or more letters is a host unless it is a file name (an allow-list of the file extensions CiukiOS logs about). |
| Microsoft FAT specification section 7 "Long File Name Implementation" (cited above) | Long names may hold spaces, several periods and `+ , ; = [ ]`; `" * / : < > ? \ |` and control bytes never | A path field ends only at a byte no long name can hold, or at the end of its field (closing quote, next `key=`); commas, apostrophes, brackets and spaces belong to the name. |
| POSIX.1-2017 `open()` and `rename()` (<https://pubs.opengroup.org/onlinepubs/9699919799/functions/open.html>, <https://pubs.opengroup.org/onlinepubs/9699919799/functions/rename.html>) | O_EXCL: "The check for the existence of the file and the creation of the file if it does not exist shall be atomic with respect to other threads executing open() naming the same filename in the same directory"; rename: "If the link named by the new argument exists, it shall be removed and old renamed to new ... a link named new shall remain visible to other threads throughout the renaming operation" (quotes checked 2026-11-25, as those of RFC 4291 and RFC 5322 above) | One exclusively created temporary per collection; publication by `rename()` where CiukiOS implements it as one replacement. |
| CiukiOS `src/kernel/proc/posixpath.c` `rename_commit` / `src/kernel/fs/fat.c` `fat_rename_replace`; `ro_rename_inner` (NTFS); `src/kernel/drivers/media_dev.c` `MEDIA_GET_FILESYSTEM` | On FAT a rename over an existing file is one `FAT_TX_RENAME_REPLACE` transaction ("no intermediate step creates two owners"); on writable NTFS the target is removed first ("not atomic without a journal"); the media device names each mounted filesystem | The desktop collector replaces `CIUKILOG.ZIP` only on FAT12/16/32; anywhere else it never replaces: it reserves the next free `CIUKILnn.ZIP` with `O_EXCL` and renames over that empty reservation. Setup's Rescue writes only to USB FAT volumes, so its publication is always the FAT replacement. |
| `src/kernel/core/blackbox.c` (`blackbox_bind`, `record`), `src/kernel/include/ciuki/bootstat.h` (`bootstat_decode`), `docs/design/startup-recovery.md` 2.1, `docs/design/cd-setup-plan.md` (160 reserved sectors, descriptor at 8, ring at 32-159) | The raw records a failed system never replayed: CBS1 at partition sector 9, CBB1 at 8, CBR1 records at 32-159 with serial and CRC-32 | `hr_raw_records` (bundle.c) repeats `blackbox_bind`'s checks and replay order and decodes CBS1 with the kernel's own inline decoder; Rescue reads the sectors read-only (`read_sectors`, libdisk `disk_read_raw`). |
| `src/kernel/proc/devnodes.c` `device_write` (`[console] `), `src/kernel/core/syscall.c` `sys_debug_write` (`[user N] `), `src/kernel/proc/win32/diagnostics.c` `ui_record` (`title=`/`class=`/`text=`), `apps/desktop/win32_crash.c` and `fault_text.h` (`Executable:`, `Program:`, `Module:`), `src/kernel/usb/usb_hid.c` and `drivers/i8042.c` (`[input] usb key usage= set1= down=`, `[input] ps2 resync byte= held=`), `drivers/thinkpad_ec.c` (`[smbios] vendor="..." product="..."`), `apps/areatest` (`[areatest] begin|end|phase|pid|heartbeat <id>`) | The record formats whose fields carry program output, typed text, keystrokes, hardware identity or the self-test's own identifiers | The record-format rules below. |

### The filter, round 2 (apps/hwreport/scrub.c)

- **Values are kept only when diagnostic.** A `key=value` keeps its value
  when it is a number (decimal, hex, versions, sizes, ratios, times, PCI ids,
  units such as `12ms`), a code literal (lower-case led, all capitals or with a
  digit: `savage`, `FAT32`, `en0`, `fpu_cw(37f)`, `hl.exe`), a symbol of a
  binary for symbol keys (`symbol=`, `api=`, `dll=`, ...: `CreateWindowExA`),
  or a hardware identifier of a device record. Anything else (a capitalised
  word, spaces, non-ASCII, punctuation of prose) becomes `<text>`, keeping a
  file extension.
- **Record context.** Input records (`[input]`, `[fwdelivery]`, `[pointer]`,
  ...) replace every per-event field (`usage`, `set1`, `byte`, `held`,
  `last_byte`, `value`, `down`, ...) with `<input>`; outside them the key and
  scan-code keys are `<input>` too. Register-like keys (`command`, `token`,
  `key`, `class`, `serial`, `report`, `input`, `pin`, ...) keep a number only in
  identified records (the kernel's and the system programs' own tags), so
  `[optical] key=05` and `[pci] command=0147` stay while `[login] pin=0815`
  does not. Text keys (`title`, `text`, `class` strings, `password`, `label`,
  `comment`, ...) are always replaced, numbers included (`text=1234`).
- **Program output.** A `[console]` or `[user N]` line that is not one of our
  own records (`[console] [desktop] ...`, `[user 97] [areatest] ...`,
  `sectest`, `ciuki-update`) becomes `<program output, N bytes>`.
- **Crash reports.** `Executable:`, `Program:` and a program `Module:` keep the
  name only when it is shaped like a code identifier and holds no known name;
  otherwise `<program>.ext` (system DLLs keep their names). The PID and the
  boot log's `[win32] start exe=<path>` (filtered by folder) identify it.
- **Paths.** The component after a profile root is always `<user>` (an
  account named `Downloads` included); later components keep only the system
  folder names; the path field runs to its end, so `Tax,Salary.txt`,
  `Conto d'Anna (2026).doc` and `Lista; spesa.txt` are wholly `<name>.ext`.
  Paths under the program and system roots (`/Programs`, `/Program Files`,
  `/Windows`, `/System`, `/CiukiOS/System`, `/Games`; native-layout-contract.md
  machine folders) are kept unless a known name appears in them.
- **Addresses.** IPv4, IPv6 with an IPv4 tail, MAC in colon, hyphen and dotted
  notation, e-mail with quoted local parts and domain literals, any top-level
  domain. Two-label dotted names in the system programs' own records stay
  (`games.worms` of the self-test); everywhere else they are hosts
  (`[net] resolver example.com`).
- **Hardware identity.** In device records the hardware fields (`vendor`,
  `product`, `model`, `codec`, `name`, ...) are kept verbatim, so an account
  named `IBM` does not turn `[smbios] vendor="IBM"` into `<user>`. The report's
  hardware lines (`Vendor:`, `Product:`, `BIOS vendor:`, ... and their Italian
  labels) keep a value equal to one of this computer's hardware strings
  (`hr_identity_protect`: SMBIOS, BIOS, CPU, display adapter; Rescue: disk
  models); any other label (`Owner: IBM`) is filtered.
- **Known names inside words.** A one-word account name is also replaced
  inside a word at a case change, `_` or a digit (`MarioGame`, `SuperMario64`,
  `mario_rossi`), not inside ordinary words (`marker` for an account `Mark`).
- New manifest counters: `free_text`, `input_events`, `program_names`.

### The twelve findings

| # | Finding | Fix | Test (fails on round 1) |
| --- | --- | --- | --- |
| 1 | console text, Win32 classes, crash program names pass | program-output wrapper, `class=` text key, crash-report labels, allow-list values | `testerlogs_review_test.c` finding 1 (6 cases) |
| 2 | input events and typed numbers pass | input records, `<input>`, text keys always, register numbers only in identified records | finding 2 (6 cases) |
| 3 | path fragments after `,` `'` `;`; account `Downloads` visible | whole path fields, account component always `<user>` | finding 3 (5 cases) |
| 4 | quoted local parts, any TLD, mixed IPv6 missed | `email_at`, `host_at` without TLD list, `ipv6_at` IPv4 tail, dotted MAC, domain literals | finding 4 (8 cases) |
| 5 | known name replaces hardware vendor | device-record hardware keys (printable values only), protected hardware strings in the report | finding 5 (2 cases, + 6 round-2-only); `testerlogs_native_test.c` |
| 6 | shared `CIUKILOG.TMP`, delete-before-rename fallback | exclusive `CIUKxxxx.TMP`, FAT replacement or next free name, never delete the earlier archive | `testerlogs_native_test.c` round 2 (3 cases, each fails on round 1) |
| 7 | Rescue writes the final ZIP in place | `publish_file`: temporary, sync, one rename, USB-checked | `setup_test.c` rescue round 2; `setup/native_test.c` publish cases |
| 8 | Rescue action exports unfiltered logs | the button runs only `st_rescue_collect` | `setup_test.c` (no `write_file`, no `logs_export` record) |
| 9 | Rescue misses profile/held crash reports and raw records | profile and `LOGS\Users\u<uid>` enumeration, `hr_raw_records` over `read_sectors` | `setup_test.c` (CRASH/P0-*, CRASH/u000003e8-*, STATE/RAWRECORDS.TXT, unreadable sector) |
| 10 | unreadable segment header vanishes | the segment is kept and listed `failed ... cannot be read (error -5)` | finding 10 |
| 11 | early EOF reported as complete | partial with "the file ended after N of M bytes" | finding 11 |
| 12 | Cancel during the last source ignored | checked after every entry, before and after the end record, and before publication | finding 12 |

The review reproductions run in `tests/host/test_testerlogs.py`
(`testerlogs_review_test.c`); built against the round-1 sources the same file
reports **30 of 35 cases failed** (the five that pass are "keep" checks such as
`[pci] command=0147`); the nine further cases need the round-2 interface
(`hr_identity_protect`) and also cover names inside words and control bytes.
All 44 pass on round 2. The adapter and Setup cases were run against the
round-1 `collect.c`, `rescue.c` and `app.c` (temporary swap, restored): each
fails at its first round-2 assertion.

### Real-log calibration (private trial logs, read in place, counts only)

The three T23 boot logs of 2026-11-22 (26,008 lines, 2.79 MB), filtered with
no identity list: 0 IPv4, MAC, e-mail or profile-path patterns left; the 18
colon-hex matches left are a four-group `ref=` field, not addresses. The
calibration printed only counts and the record tags and key names of the
replaced values (both from our own format strings), and drove four rule
changes: Win32 symbol keys keep any letter case, `[desktop]` timing values
with units are numbers, `[i8042]` is a device record (its `command=` is the
controller's), and the self-test's dotted identifiers are kept. What the
allow-list still replaces there: window titles (286) and Win32 window
classes (354), as the review asks, 84 Win32 process names spelled as one
capitalised word (indistinguishable from a personal name), 31 program-output
lines and 17 input events.

### Decisions (round 2)

- Round-1 decision 4 is withdrawn: the tester's Rescue action no longer
  writes the raw dated copy. `st_rescue_copy` stays in the source and its
  tests but has no button (the lead decides whether to retire it or give the
  lab a separate entry).
- A bare program name is kept when it looks like a code identifier
  (`hl.exe`, `WA.EXE`, `quake3.exe`) and replaced otherwise, in crash
  reports and records alike; the alternative, always replacing, would hide the
  crashing game in every report.
- Off FAT the collector never replaces an archive: the second collection on
  an NTFS disk or a network drive is `CIUKIL01.ZIP` (the window names it).

### Remaining (round 2)

- Free prose of the system's own records still keeps unknown words (the
  kernel's format strings are prose); a personal word reaches the archive only
  through a `%s` the format rules above do not know. Two-label host names in
  the system programs' own records are kept.
- An interrupted collection can leave its own `CIUKxxxx.TMP`; it is never
  mistaken for an archive and the next collection does not touch it.
- QEMU and hardware runs are still the lead's: the Rescue raw-sector read on a
  real installed disk and the NTFS/network destinations are host-tested only.

## Round 3 (2026-11-25): second design-conformance review

The lead's Codex review of the round-2 merge `f8ed3c273`
(`build/codex/review-testerlogs-2.md`) found five P1 and seven P2 deviations.
All twelve are closed below on `wt/testerlogs` at `f9f99b42b`, each with a host
test that fails on the round-2 sources, following the lead's round-3 decisions
(directive section "Round 3"). Host evidence only.

### Sources added in round 3

| Source | What it establishes | Decision |
| --- | --- | --- |
| IANA Root Zone Database, <https://data.iana.org/TLD/tlds-alpha-by-domain.txt> (version 2026112302, 1,435 delegated TLDs, read 2026-11-25) | `ax`, `cab`, `cat`, `com`, `map`, `md`, `mov`, `new`, `py`, `run`, `sh`, `so` and `zip`, all file extensions the round-2 filter exempted, are delegated top-level domains | Lead decision P1-4: a file extension exempts a dotted name only inside a token parsed as a file path; everywhere else a dotted name with an alphabetic last label is a host, in every record. |
| [MS-DTYP] "UNC" (<https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-dtyp/62e862f4-2a51-452e-8eeb-dc4ff5ee33cc>): `UNC = "\\" host-name "\" share-name [ "\" object-name ]`, `host-name = IPv6address / IPv4address / reg-name`, `share-name = 1*80pchar` | The first two components of a UNC path are the remote computer (a name or an address) and the share | `unc_at`: `\\<computer>\<share>\...`, the object name filtered as a user's files. |
| Microsoft, "Naming Files, Paths, and Namespaces" (<https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file>): UNC names "always start with two backslash characters"; the `\\?\` prefix sends the rest "straight to the file system"; `\\.\` "will access the Win32 device namespace" | `\\.\PhysicalDrive0` and `\\?\C:\...` are not UNC; `\\?\UNC\server\share\...` is the long UNC form | Device and file-namespace prefixes are skipped and the path after them filtered; `\\?\UNC\` is treated as UNC. |
| Windows 98 Resource Kit ch. 11 (`build/rskt/wrkc11_1.htm`, Point and Print: "the universal naming convention (UNC) path (in the form \\ server \ volume \ directory)") and ch. 17 (`wrkc17_7.htm`, NET.CFG: "NODE ADDRESS 12-digit media access control address assigned to the network adapter") | The Windows 98 forms testers' records carry; an IPX node number is the adapter's MAC | UNC rule above; the `[dos-ipx] src=/dst=` node numbers (12 hex digits, `src/kernel/vm/dosvm_network.c`) and the `network.node:socket` IPX text form (`src/kernel/net/lwip/sockets.c`) are link addresses (`<mac>`, `<ipx>`). |
| `docs/design/self-test.md` section 4 (SELFTEST.LOG: `PASS <id> key=...` and its FAIL, SKIP forms, detail lines `<id> key=...`) and `docs/design/area-selftest.md` (CHECK, ROW, SHOT, RUNNING; `[areatest] begin <id>`) | The self-tests' own dotted identifiers (`display.mode`, `games.worms`) | Lead decision P1-4: the two-label exception applies only to these records. |
| `docs/design/program-ownership.md` and `apps/control/programs_owned.inc` (`CIUKOWN1` records in the profile's `AppData/Installations/*.own`), `docs/design/native-layout-contract.md` (machine folders PROGRAM_FILES, SYSTEM, COMPAT_WINDOWS, the games folder) | The installed-programs ledger and the program and system roots | Lead decision P1-2: the provenance of a program name. |
| `src/kernel` `task_create_kernel`, `task_create_user` and lwIP `sys_thread_new` literals; lwIP 2.2.1 `opt.h` default `TCPIP_THREAD_NAME "tcpip_thread"`; every `"[tag]"` format string of `src/kernel`, `apps` and `sdk` (`"[ata%u]"`, `"[en%u]"` numbered) | The kernel's own task names and the record tags CiukiOS components write | `kernel_tasks` and the one tag table `component_tags` in `scrub.c`, checked against the sources by `tests/host/test_testerlogs.py`. |

### The filter, round 3 (apps/hwreport/scrub.c)

- **One tag table.** `component_tags` lists every record tag of a CiukiOS
  component (167 entries) with its class: input events, device (hardware
  identification kept), system, plus process (its `name=`/`from=`/`to=`/`top=`
  name a program), network (`src=`/`dst=`/`node=` are link addresses) and
  self-test (dotted ids). Only these keep their prose. A `[console]` or
  `[user N]` line led by any other tag is program output; a record with an
  unknown tag keeps its key names and filtered values and every other run of
  words becomes `<text>`; once a line meets an unknown tag, a later known tag
  does not restore trust. The two untagged console formats of CiukiOS's own
  command-line tools (`sectest `, `ciuki-update `) stay records, as in round 2.
- **Program names need provenance.** A program, module or task name stays
  when its path lies under the program or system roots, when it is a kernel
  task (`kernel_tasks`, `ata0`, `usb-00:1d.0`), or when it is in
  `hr_identity.programs`: the program and module files the collector finds
  under `/Programs`, `/Program Files`, `/Games`, `/Windows`, `/System` and the
  native spellings (depth 3, 6,144 entries; Rescue: the installed disk, 160
  folders) and the profile's installed-programs ledger. Records truncate names,
  so a cut of six bytes or more ("quake3.e", "storage-") and the name without
  its extension ("hl") match too; a known personal name inside never does. A
  pid, `-` or `none` stays; an unquoted multi-word value ("app=My Game") is
  one name.
  This covers the crash-report labels (`Executable:`, `Program:`, `Module:`),
  the process keys (`exe`, `module`, `image`, `program`, `process`, `task`,
  `resched_task`, `comm`, `app`, ...), `name`/`from`/`to`/`top` of process
  records, and every token with an executable or module extension. Anything
  else is `<program>.ext`.
- **No numeric exception for personal fields.** `user=`, `account=`,
  `password=`, `text=`, `host=`, `ssid=`, `mac=`, ... are replaced whatever
  the value (`0`, `-`, `123456`); `hr_identity_add` keeps numeric names, so an
  account `424242` is replaced wherever it appears as a word.
- **Host names.** Dotted names of any top-level domain are hosts in every
  record; two labels stay only in the self-tests' own records; a file
  extension exempts a name only inside a path field or the value of a file
  key (`file`, `path`, `filename`, `source`, `src`, `dest`, `dst`, `target`,
  `log`, `script`, `library`, `driver`, `font`, `archive`, `config`, `ini`,
  `*_file`, `*_path`).
- **UNC.** `\\<computer>\<share>\<name>...`, also `//host/share/...`,
  `\\?\UNC\...` and an IPv6 host.

### The twelve findings

| # | Finding | Fix | Test (fails on round 2) |
| --- | --- | --- | --- |
| P1-1 | any bracketed tag kept console prose | one tag table; other tags are program output or unknown records | `testerlogs_review3_test.c` P1-1 (9 cases); `test_component_tags_cover_the_sources` |
| P1-2 | code-shaped private executable names kept | provenance (roots, ledger, kernel tasks) for every program, module and task name | P1-2 (13 cases + 1 ledger check); `testerlogs_native_test.c` round 3; `setup_test.c` round 3 (Rescue walk) |
| P1-3 | `"0"` and numbers kept in personal fields; numeric names dropped | no exception; numeric names kept | P1-3 (3 cases) |
| P1-4 | `alice.zip`, two-label hosts in system prose | hosts everywhere; extensions only in file paths; two labels only in self-test records | P1-4 (6 cases) |
| P1-5 | UNC computer/share names kept | `unc_at` (and IPX/node MAC forms) | P1-5 (9 cases) |
| P2-6 | Rescue replaced the SMBIOS vendor equal to an account name | `hr_identity_protect_report` over the generated report, plus CPU, display and disk strings | `setup_test.c` round 3; review3 P2-6 |
| P2-7 | off-FAT publication showed an empty final ZIP | the completed temporary takes the next free name with one rename; no reservation | `testerlogs_native_test.c` round 3 (`visible_empty`) |
| P2-8 | unreadable Rescue crash report recorded `ok size=0` | the plan probes every crash report | review3 P2-8; `setup_test.c` round 3 (actual adapter) |
| P2-9 | an unreadable BOOT.LOG discarded its readable segments | a boot is present when its main log or a segment is; segments planned and the last boot classified from the newest one | review3 P2-9 |
| P2-10 | failed profile-root listing silently dropped | `hr_bundle_plan_failed`: every listing error (not ENOENT) and every limit reached is a failed or omitted item; the plan's own listing error too | review3 P2-10 (2 cases); `setup_test.c` round 3 (`-EIO`, `-EOVERFLOW`) |
| P2-11 | Rescue's CIUKIREP.TXT only after viewing | the collection runs the report program itself (`st_rescue_report_fetch`) | `setup_test.c` round 3 |
| P2-12 | Rescue had no estimate, progress or Cancel | `st_rescue_prepare` / `st_rescue_run`; a confirmation with what is included and removed and the expected size, progress on the page, the button reads Cancel, Esc cancels, nothing is published unless complete | `setup_test.c` round 3 (estimate, progress, Esc, decline) |

`st_rescue_copy` is retired with its `copy_file` and `make_dir` host
operations: no unfiltered log path remains in Setup.

Evidence against the round-2 sources (`git archive HEAD` of `f9f99b42b`
into `build/host/r3`, deleted afterwards): `testerlogs_review3_test.c` reports
**41 of its 49 round-2-buildable cases failed** (rerun after the class audit
below: 35 of the 42 review cases and 6 of the 7 audit cases; the 8 passing are
keep-side checks such as `\\.\PhysicalDrive0` and `KERNEL32.DLL`, or cases
round 2 already handled); the Setup round-3 block, made non-fatal in that copy
(measured before the class audit), reports **12 of
its 16 executed checks failed** (the 4 passing ones are "the collection
completes" preconditions); the adapter test stops at `assert(!visible_empty)`.

### Real-log calibration (round 3; private T23 logs of 2026-11-22, read in place, counts only)

- 26,011 lines: no line with a tag outside `component_tags` (the numbered
  `[ata0]`...`[ata7]` were the only tags missing from the round-2 lists).
- 0 IPv4, MAC, e-mail, profile-path or 12-hex node patterns left; 33
  program-output lines, 1,186 `<text>`, 32 `<host>`.
- Program names: with no provenance at all 3,567 are replaced; with the
  image's program files (approximated from the build manifest and build
  scripts) and the three games installed on that machine, 227 remain
  (third-party and service names outside that approximation; the collector's
  walk sees the machine's real folders).

### Class audit: user folders inside the Windows folder

Auditing the class of P1-2 (provenance) and the profile-path rule against the
Windows 98 model found one more way in. The Windows 98 Resource Kit, ch. 7
(`build/rskt/wrkc07_3.htm`, User Profiles), lists the per-user folders of a
profile (Application Data, Cookies, Desktop, Favorites, History, My Documents,
NetHood, Recent, Start Menu, Temporary Internet Files); without personalized
profiles they are the folders of the Windows folder itself, and ch. 5
(`wrkc05_4.htm`) gives the default `TEMP=C:\WINDOWS\TEMP`. CiukiOS uses the
same compatibility spellings (`native-layout-contract.md`: `/Windows/Profiles`
is the Users alias, `/Windows/Desktop` the shared desktop, `/Windows/Start
Menu` the shared Start menu). Round 3 kept every path under `/windows/`
verbatim and let the program walks reach `/Windows/Desktop` and
`/Windows/Profiles/<user>/...` (depth 3), so a letter on that desktop kept its
file name and a private program there gained provenance.

- `scrub.c`: those folders (and `/windows/temp/`, `/windows/sendto/`) are data
  anchors, matched before the program root `/windows/`: their file names are
  `<name>.ext`, system folder names kept. `C:\WINDOWS\SYSTEM\...` is unchanged.
- `hr_program_folder_skip` (`bundle.h`): the desktop walk (`collect.c`) and the
  Rescue walk (`rescue.c`) never enter a profile root or a per-user folder.
- Tests that fail without the change: `testerlogs_review3_test.c` "audit"
  (6 of 7 cases fail on a copy with only this change reverted;
  `KERNEL32.DLL` is the keep-side case), `testerlogs_native_test.c` ("a user's
  file gained provenance: diario.exe"), and the Setup round-3 block (with
  `E:\WINDOWS\Desktop\diario_privato.exe` on the installed disk the private
  program's crash report kept its name).

### Display driver names (lead addendum, 08:47)

`tests/host/test_display_driver_names.py` (DM12: no graphics-family names in
generic sources) failed on the integration at the round-2 lines that list the
display drivers' own record tags (`bundle.c` driver-state digest, `scrub.c`
tag table) and, in round 3, the two 3D probe task names. The test's scope
note allows, in files that mix display with other subjects, only exact
declarative lines listed in its `EXACT` table, never a whole file. The chip
tags now sit on one dedicated line in each table (`bundle.c`: the four tags
of the display digest; `scrub.c`: the nine display-driver entries of
`component_tags` and the line `"savage-3d-probe","unichrome-3d-probe",` of
`kernel_tasks`), and those three lines are listed in `EXACT` with the reason
(log record identity, not display policy); `test_allowlist_is_current` keeps
them honest. The tables' contents and order-independent lookups are
unchanged, `test_component_tags_cover_the_sources` still parses them, and
the native-layout fingerprint of the re-wrapped `kernel_tasks` line was
recomputed (same classification). Before: 1 failure, 9 lines; after: 4 OK.

### Decisions (round 3)

- The lead's round-3 decisions replace round-2 decisions 3 (bare program
  names) and 4 (two-label host names) and the round-1 decision on
  `st_rescue_copy`.
- "A token parsed as a file path" is a path field, the value of a file key,
  or a program or module name with provenance; a bare `BOOT.LOG` in prose is
  now a host (15 such tokens in the calibration logs).

### Remaining (round 3)

- The Uninstall registry is not read (no registry client in the collector or
  in Setup offline): a program registered only there and installed outside the
  program roots is replaced, never kept.
- Folder names of paths outside the profile, data and program roots (a USB
  stick's `/mnt/e/...`) keep their code-shaped components; the program name in
  them needs provenance. A code-shaped data file name in a file key
  (`file=notes_2026.zip`) is kept.
- Off FAT, two collections publishing at the same moment can choose the same
  free name (CiukiOS has no rename that refuses an existing target).
- Setup's Hardware report button (`st_save_report`, f9-07) still writes
  HARDWARE.TXT (partition and volume labels) and CIUKIREP.TXT to USB without
  this filter.
- Start-menu shortcut names under `/Windows/Start Menu` (as already under a
  profile's Start Menu) are now `<name>.lnk`, installed programs' shortcuts
  included.
- QEMU and hardware runs are the lead's.

### Verification (round 3)

Exact commands and exit codes: `build/codex/testerlogs-report.md`. On the final
sources: the testerlogs suite (review3 0 of 57 failed), Setup (146 PASS, 68
frame goldens), the four l10n lanes and catalog checks, the area self-test,
the Startup menu, the boot-log and black-box host tests, the native-layout gate
and test, the display-driver-names test and the desktop icon-audit, icons and
v3 suites pass; all 24 hwreport and Setup C files compile for i686 with
`-Werror` and the 4 KiB frame limit. Pre-existing reds, as in rounds 1-2:
`test_hwreport.py` `test_smbios_identity` (`task.h:345`), `test_desktop.py`
`test_control_display_modes` (Control Panel combo) and
`test_payload_fixture_growth_and_license_readback` (build artifact absent in
this worktree). The accessories
suite's `test_update` failed once under load and passed alone (a worker-thread
timing test of the Update accessory, outside this lane).

## Round 4 (2026-11-25): the filter becomes an allow-list

The third review (`build/codex/review-testerlogs-3.md`, of the round-3 merge
`c1eafcb35`) found seven P1 leaks, each through a different exception of a
deny-list, and four P2 remainders. The lead's round-4 section of the
directive asks for the class fix: every record has a declared schema and a
value outside its declared class is replaced. All findings and the lead's
items are closed below on `wt/testerlogs` at `47282ee40`, with host tests
that fail on the round-3 sources. Host evidence only (no QEMU, no image).

### Sources added in round 4

| Source | What it establishes | Decision |
| --- | --- | --- |
| ISO/IEC 9899:2018 (C17) 7.21.6.1, the `fprintf` conversion specification: flags, field width (`*` takes an argument), precision, length modifier, conversion specifier; `%%` | How a record's format string divides into fixed text and values, and which argument each conversion takes | `scripts/gen_log_schema.py` parses every record format string into fixed text and slots; `d i u` decimal, `x X o p` hexadecimal, `f e g a` fraction, `c` one character, `s` resolved below; `*` advances the argument index. Byte runs that print an address (six `%02x`, four `%u` joined by `.`) are one MAC or IPv4 slot. |
| IETF draft-eastlake-fnv-35 (published as RFC 9923), section 2 FNV-1a pseudo-code, section 5 tables 1-2 (32-bit prime `0x01000193`, basis `0x811C9DC5`; 64-bit prime `0x100000001B3`, basis `0xCBF29CE484222325`) | A specified, table-free string hash | The schema stores texts as FNV-1a hashes (64-bit for fixed texts and enum values, 32-bit for tag and key names and the code-literal set): the table carries no log text, so it does not duplicate every log message into the native-layout and display-name inventories, and it stays small. |
| POSIX.1-2024 `open()`: "If O_CREAT and O_EXCL are set, open() shall fail if the file exists. The check for the existence of the file and the creation of the file if it does not exist shall be atomic ..." (`EEXIST`); `rename()`: "if the directory entry named by new exists, it shall be removed and old renamed to new" | The exclusive creation is the only no-replace primitive; CiukiOS has no `RENAME_NOREPLACE` and no `link()` (`abi.h`), and its NTFS path removes the target before renaming (`posixpath.c ro_rename_inner`) | Off FAT the final name is claimed with `O_CREAT|O_EXCL` first (EEXIST: the next number), then the completed temporary is renamed over that claim, which is this collection's own (finding 10, lead decision). |
| Windows 98 Resource Kit ch. 31 (`build/rskt/wrkc31_10.htm`): "the Install/Uninstall list in the Add/Remove Programs Properties dialog box ... HKEY_LOCAL_MACHINE\Software\Microsoft\Windows\CurrentVersion\Uninstall"; Microsoft Learn "Uninstall Registry Key" (<https://learn.microsoft.com/en-us/windows/win32/msi/uninstall-registry-key>: `InstallLocation`, `UninstallString`); `apps/desktop/win32_registry.c` `uninstall_list` (CiukiOS's Add/Remove Programs also reads `DisplayIcon` and the HKCU key) | Where the installed Windows programs are registered | Lead item: `apps/hwreport/uninstall.c` reads both keys through libreg's registry broker (`reg_remote_win32`, W32R `OPEN`/`ENUM_KEY`/`QUERY`/`CLOSE`, read access) and adds the executables of `UninstallString` and `DisplayIcon` and the program files of `InstallLocation` (one level) to the provenance list. |
| `config/win98-exports.json` (the Windows 98 DLL export names, 2,210 identifiers) | The names a Win32 program can import from a system DLL | A symbol is kept with provenance: an export name, a CiukiOS code literal, or the symbol of a module of the same record that kept its name. |
| ISO 8601 calendar date and time of day (`YYYY-MM-DD`, `Thh:mm[:ss]`, `Z`) | The date forms CiukiOS writes (`BUILD.TXT` `build_date`, records' `when=`) | The `date` class accepts only those forms (the fuzz showed a looser shape keeping `192.168.7.77`). |
| `apps/accounts/account_rules.h` (account names of one character are valid) | A one-character account name exists | P1-6: every name of length >= 1 is an identity. |

### The schema (`apps/hwreport/log_schema.inc`, generated)

`python3 scripts/gen_log_schema.py` scans `src/kernel`, `apps` and `sdk`
(about 6 s) and writes the table; `--check` fails when it is not current,
`--list` prints it readably for review. What it collects:

- **Groups.** Every record tag (`[ata%u]` numbered, 155 groups in all), two
  tool words (`sectest`, `CIUKI_TEST`: no prefix is trusted, they have
  schemas like tags), and the untagged lines of the files the collection
  takes (crash reports `fault_text.h`/`win32_crash.c`, the Hardware Report,
  Setup's `HARDWARE.TXT`, the self-test reports, ScanDisk, SFC, Setup and
  update logs, `BUILD.TXT` declared by hand) with their Italian catalog
  lines. Record builders are followed: string macros (`AT_MARK_PREFIX`, also
  from headers), `rec_emit`/`rec_emit_panicsafe` (the `CIUKI_TEST` evidence
  records; the probe and event enums are the union of every caller's
  literals), `selftest_figures`/`selftest_detail`, key fragments of the same
  function (`n+=snprintf(line+n," frames=%llu ...")`) and builder calls
  (`number(line,&at," ms=",v)`).
- **Per group:** the prose patterns (the fixed text between the keys,
  positional values as slots; a trailing `%s` may print nothing, so the text
  without it is declared too) and, per key, the patterns of its value
  (`status=%02x`, `res=%ux%u`, `path=C:%s`, `task=%s#%u`).
- **The class of every `%s`:** first the enum of the string literals its
  argument can take, found by following the call (ternaries, tables and
  struct tables indexed by anything, functions returning names, a
  parameter's literals at every call site, variables assigned only
  literals, `__func__`, `_()` text with its translations; a `#ifndef`
  default such as `CIUKI_BUILD_ID "unknown"` is not a value), else the class
  `DECLARED` gives the key in that group or in every group, else free text
  for a keyed value and field filtering for a positional one. On the current
  sources: 944 enum slots, 1,121 declared, 266 free text, 628 field.
- **The code-literal set** (`word` class): every short lower- or upper-case
  string literal of the CiukiOS sources (third-party trees excluded), the
  area self-test manifest's check, row and area ids, and the Windows 98
  export names: 14,023 values.

Result: 155 groups, 3,846 patterns of 5,931 parts, 9,747 key rows, 547
enums of 2,154 values; 637 KB of generated C, about 300 KB of i686 object.

### The filter, round 4 (`apps/hwreport/scrub.c`)

A line is one of: a tagged record (`[tag]`), a tool line (`sectest ...`,
`CIUKI_TEST ...`), a wrapper (`[blackbox] `, `[console] `, `[user N] `,
`[user N report] `) around one of those, or an untagged line of a collected
file. A record is read field by field: `key=value` with a key its group
declares keeps the value through the first key pattern that keeps every
value (else the first that matches, values replaced); an undeclared key is
`<key>=<value>`; a run of prose stays only when it matches one of the
group's prose patterns, else it is `<text>`; a tag with no schema keeps
only `[tag] <N fields>`. Inside `[console]` and `[user N]` only a record
with a schema is a record; anything else is `<program output, N bytes>`;
the kernel's own `[console]` records stay only when nothing in them had to
be replaced. Value classes:

| Class | Kept when | Otherwise |
| --- | --- | --- |
| dec, hex, float, char | the conversion's shape (one `.` in a fraction; one alphanumeric character) | the pattern does not match: `<value>` |
| enum | the value is one of the declared literals | `<text>` |
| word | a CiukiOS code literal, a number, or one of CiukiOS's own file names, with no known name | `<text>` |
| hardware | printable, at most 64 bytes, no `@`, `\`, URL, IP or MAC shape, not a path (a known name does not replace it: rounds 2-3) | `<text>` |
| path | after resolving `.` and `..`, under `/Programs`, `/Program Files`, `/Windows`, `/System`, `/CiukiOS/...`, `/Games`, `/dev` and not in a per-user folder, no known name; or one of CiukiOS's own file names | `<path>` (a bare name: `<name>.ext`) |
| module | a kernel task, or a name with provenance (program walk, ledger, Uninstall key); a path follows the path rule; a numeric `+0x..`/`#n`/`:n` suffix stays | `<program>.ext` |
| symbol | an export name or code literal; or the symbol of a module of the same record that kept its name, when none lost it | `<symbol>` |
| version | digit groups, an optional `v`, a pre-release suffix (`1.0-beta.53`); a dotted quad is an address first | `<text>` / address rules |
| unit, busid, date | a number with a unit of a fixed list; hex groups (a MAC or IPv4 there goes to the address rules); ISO 8601 | `<value>` |
| ip, mac | loopback, unspecified and netmask addresses stay | `<lan-ip>`, `<ip>`, `<ipv6>`, `<mac>` |
| text, user, host, url, network, input | never | `<text>`, `<user>`, `<host>`, `<url>`, `<network>`, `<input>` |
| field | one token: as a word; more: the same group's fields | as above |

Keys that are personal (user, password, title, host, SSID, MAC, IP, ...)
keep their class whatever conversion printed them (round 3 P1-3: no numeric
exception). Input groups (`[input]`, `[kbd]`, `[ps2]`, ...) replace every
per-event value. No control byte reaches the archive.

### The findings

| Finding | Fix | Test (fails on round 3) |
| --- | --- | --- |
| P1-1 `sectest`/`ciuki-update` prefix trust | no prefix list: `sectest` lines match the `sectest` schema; `ciuki-update` writes no prefixed line, so it is program output | `testerlogs_review4_test.c` P1-1 (4 cases; every finding also as the review ran it, with no known name) |
| P1-2 unknown records keep code-shaped values | an unknown tag keeps `[tag] <N fields>` | P1-2 (2) |
| P1-3 `dll=` and `symbol=` bypass provenance | `dll` is a module; symbols need provenance and are replaced with a module that lost its name; no raw-value shortcut | P1-3 (4) |
| P1-4 `version=1.alice.zip`, `contact=alice.smith@...` | versions by grammar; an undeclared key is `<key>=<value>` | P1-4 (3) |
| P1-5 `C:\Windows\..\Users\alice\...` | `.` and `..` resolved before the root test | P1-5 (3) |
| P1-6 one-character names | `hr_identity_add` accepts length >= 1 | P1-6 (2), `testerlogs_test.c` |
| P1-7 split lines lose their classification | `hr_scrub_piece`: the first piece records its class, the later pieces of the line are filtered as it (bundle writer `continued`) | P1-7 (3, one through `hr_bundle_write`) |
| 8 native LOGS listing error read as legacy | `layout()`: only `-ENOENT` rules a layout out; the error is named; neither LOGS folder: named | `setup_test.c` round 4 |
| 9 plan exhaustion | 88 items, 6 kept for failure markers; crash reports the plan cannot take are counted in a marker; markers past the reserve are counted in `MANIFEST.TXT` | review4 P2-9 |
| 10 off-FAT publication race | exclusive claim of the final name, then one rename; a failed rename removes the claim only while it is empty | `testerlogs_native_test.c` round 4 (another collector takes the name first) |
| 11 Rescue USB writing | `publish_file` writes in 64 KiB chunks with progress ("Saving CIUKILOG.ZIP ...") and Cancel after each chunk and before sync and rename | `setup_test.c` round 4 |
| lead: `st_save_report` | `HARDWARE.TXT` and `CIUKIREP.TXT` go through `hr_scrub_text` with the installed system's names and this computer's hardware strings | `setup_test.c` round 4 |
| lead: own file names | `hr_own_file_name` (`BOOT.LOG`, `BOOT.Lnn`, `BOOTn.LOG`, `CIUKILOG.ZIP`, `CIUKILnn.ZIP`, `CIUKxxxx.TMP`, `CRASHn.TXT`, ...) kept as values and as prose | review4 "lead" |
| lead: Uninstall key | `uninstall.c` (above), linked with `-lreg` | review4 command lines; the registry client is not host-testable |
| lead: stale temporaries | `hr_collect_stale` and Setup's `remove_stale`: `CIUKxxxx.TMP` and empty `CIUKILOG.ZIP`/`CIUKILnn.ZIP` older than 15 minutes (or dated a day ahead) are removed before the next save; a fresh one is kept | native test round 4 |

### Generated fuzz

`test_schema_fuzz` builds, from the generator's own schema, a record for
every key of every group with each of eleven values of the wrong class (an
account name, a word no source writes, a quoted phrase, an e-mail, private
IPv4, IPv4 with a port, a MAC, a Windows and a native user path, a URL, a
UNC path), the same values as prose and under an undeclared key, and each
value in `[console]`, `[user N]` and `[blackbox] [console]` output: 88,334
lines on the final sources. None keeps a personal part (the three bare-word values are not tried
on hardware keys, which keep vendor strings by the round-2 rule). The first
run found five classes too loose (`version` and `float` kept a dotted quad,
`date` kept IP and MAC shapes, `busid` kept `IP:port`, `hardware` kept an
absolute path); all five are fixed. The same fuzz through the round-3
filter (`testerlogs_review4_test.c --filter` built against `47282ee40`)
leaks on 9,966 of the 88,334 lines.

### Real-log calibration (private T23 logs of 2026-11-22, read in place, counts only)

26,011 lines, the same program list for both filters (the image's program
names and 21 system DLLs): round 3 left 23,382 lines unchanged (3,443
placeholders), round 4 leaves 20,501 (10,565 placeholders). The difference
is what the allow-list now replaces: test-run evidence (`CIUKI_TEST`)
values outside their enums, window titles and classes, dynamic statistic
keys (`render=220ms/49`, a key printed with `%s=`), task names without
provenance in this calibration (the real collector walks the disk) and
addresses. Speed: 0.9 s for the 26,011 lines on the host.

### Decisions (round 4)

1. **Hashes, not texts, in the generated table** (above). Reviewers read it
   with `python3 scripts/gen_log_schema.py --list`.
2. **The `word` class** is the set of CiukiOS code literals (a fixed,
   generated set) for `%s` values whose argument the generator cannot follow
   (`reason=`, `state=`, ...); a personal word that happens to equal a
   source literal stays. The alternative, `<text>` for every unresolved
   status word, loses more diagnostics; the lead may choose it.
3. **Hardware strings** keep the round-2 rule (a known name never replaces
   a vendor or product); everything else about them is checked.
4. **Off-FAT claim:** the round-3 rule "no empty final ZIP visible" yields
   to the lead's round-4 decision; an empty claim is visible between the
   exclusive creation and the rename, and a stale one is removed by the next
   collection.

### Remaining (round 4)

- Rescue does not read the installed system's Uninstall key: the machine
  hive is the registry service's secured store
  (`/System/Security/Registry/Machine`, `POLICY_SECRET`) and Setup has no
  offline reader; Rescue's provenance stays the program walk and the ledgers.
- The desktop's `uninstall.c` is compiled for i686 here; the link with
  `-lreg` is the lead's canonical build (the SDK sysroot installed in the
  main checkout is older than this tree).
- Composed prose (`hangdiag` descriptions assembled with `put()` calls,
  dynamic keys `%s=`) is replaced; the same facts stay in the records'
  declared keys.
- QEMU and hardware remain the lead's.

### Verification (round 4)

Exact commands and exit codes: `build/codex/testerlogs-report.md`. On the final
sources: the schema is current (`gen_log_schema.py --check`) and deterministic;
the testerlogs suite passes (review rounds 1-3: 0 of 45 and 0 of 57 failed;
round 4: 0 of 32; the generated fuzz: 0 of 88,334 lines keep a value of the
wrong class); the round-4 reproductions fail on the round-3 sources (21 of 27
buildable cases, all seven review reproductions) and the fuzz leaks there on
9,966 lines. Setup (with the round-4 Rescue cases), the l10n lanes and catalog
checks, the area self-test, the Startup menu and the native-layout gate and
test pass; the 25 hwreport and Setup C files compile for i686 with `-Werror`
and the 4 KiB frame limit. Pre-existing reds outside this lane:
`test_hwreport.py` `test_smbios_identity` (`task.h:345`) and
`test_display_driver_names.py` `test_generic_sources` on
`src/kernel/drivers/video/radeon_kms` and `sdk/gallium/r300.c` (no hwreport
line).


## Integration round (2026-11-25)

The integration combines the round-4 allow-list with fx-hwhook's
`HARDWARE/HWMANIFEST.JSON` and fx-integfix1's `[vmwaresvga]` records.
The five conflicted files retain the round-4 filter and both lanes' tests.
`build_desktop.py` links both `uninstall.c` and `hwmanifest.c`.

The manifest has a context/key schema in `scripts/gen_log_schema.py`, emitted
into the existing generated `log_schema.inc`. The generator checks every
formatter key against this declaration. Each scalar passes the same value
classes as log records, with fixed-width hexadecimal PCI/USB identifiers,
CPUID/register/hash fields, a bounded bus location, decimal counters, booleans,
fixed enums, hardware strings, dates and modules with provenance. Free-text
binding/failure reasons and driver descriptions are replaced in full. Unknown
keys and their values are replaced. Numeric array elements have their class in
the same schema. The line reader handles the formatter's bounded, unescaped
printable JSON fragments; it never restores the old tag/prose trust table.

`[vmwaresvga]` gets the schema derived from its actual driver record formats.
The ZIP fixture verifies its boot record and privacy treatment. Existing
hwhook fixtures keep their identity/identifier assertions; their expected
partial text redactions now require full replacements, as round 4 requires.
A generated wrong-class JSON fixture covers every declared manifest field;
explicit cases cover nested mode arrays, hardware names, USB ids, all PCI
identity fields, malformed hex widths/prefixes, and free-text reasons that
happen to equal source words. The native collector ZIP is parsed as JSON and
ingested by `hwledger.py` with its revision evidence intact.

The display-name inventory now recognises the integrated private Radeon KMS
driver directory and the exact R300 Gallium adapter file. Generic files still
reject those names. Its exact audio-owner declaration follows the expanded
integrated device list; the obsolete scrub.c tag exemption stays removed.

Primary sources checked for this integration:

- Windows 98 Resource Kit, chapter 27, “Troubleshooting Tools,” Table 27.1,
  “Using Microsoft System Information” and “Viewing, Saving, and Printing
  Information”: read-only `build/rskt/wrkc27_2.htm` in the owner's checkout.
  MSInfo saves hardware/driver information locally; its file types include
  report archives and Dr. Watson logs. Decision: keep machine-readable
  hardware identity with the existing local diagnostic bundle; no upload.
- [Microsoft: Identifiers for PCI devices](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/identifiers-for-pci-devices):
  vendor/device/subsystem identifiers are four hexadecimal digits, revision
  two. Preserve those complete fields independently of account identities.
- [Microsoft: Standard USB identifiers](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/standard-usb-identifiers):
  VID/PID are four-digit hexadecimal identifiers. Preserve them as ids,
  rather than treating their contents as user text.
- [RFC 8259, sections 4–7](https://www.rfc-editor.org/rfc/rfc8259.html):
  objects, arrays and scalar JSON types. Keep the formatter's structure and
  filter values by declared context/type; no blanket JSON-line exemption.

Verification commands, results, sandbox exceptions and lead reruns are in
`build/codex/testerlogs-report.md`, “Integration round,” also appended to
`build/codex/fx-testerlogs-report.md`. No ABI/SDK header or kernel implementation
changed; no new panic path or vendored source. Integration remains unstaged
for the lead to review and complete.

All four requested integration suites passed: testerlogs 10 tests, display
names 4, hardware ledger 14, Setup 147 PASS lines / 68 unchanged frame goldens.
All 26 hwreport/Setup C files compiled for i686 with warnings as errors.
The integrated Control Panel catalog needed one Italian entry before Setup
could compile the catalogs. The final localization gaps suite passes 13
checks. Its quote-literal adjustment in scrub.c changes no runtime bytes:
i686 objects before/after match after stripping debug information. The final
schema freshness and scoped whitespace checks pass. LeakSanitizer/H1 reruns
outside the sandbox are listed in the report; no new integration decision is
needed. The original report-destination placeholder stays pending.


## Round 5 (2026-11-25): program names without provenance

The owner's 14:35 decision supersedes the round-3/round-4 provenance rule
for program, executable, module, symbol and Start-menu/shortcut names.
The schema allow-list remains binding. Account identities, personal path
components, addresses and free-text/input fields remain filtered. A module
path outside the program/system roots keeps its basename after a `<path>`
marker; it does not disclose the directory or account component. Known
account identities still take priority inside a name. A path-valued document
remains a personal path; the exception is for executable/module/shortcut
names, not arbitrary document filenames.

Primary-source research checked before implementation:

- Windows 98 Resource Kit, chapter 27, `wrkc27_2.htm`, “Using Dr. Watson”
  (local read-only copy at `/home/peronslayer/Desktop/CiukiOS/build/rskt`):
  the fault log identifies both the faulting program and the program where
  the fault occurred, alongside the fault address. Its “Using Microsoft
  System Information” and “Using Windows Report Tool” sections describe
  saving diagnostic reports and an offline CAB for later transfer. Decision:
  preserve diagnostic names without requiring an installed-program ledger;
  retain the existing local-save-only ZIP workflow.
- [Microsoft System Information](https://support.microsoft.com/en-us/windows/experience/description-of-microsoft-system-information-msinfo32-exe-tool)
  and [msinfo32](https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/msinfo32)
  document saved hardware/software reports. These corroborate the report
  model, not Windows 98 implementation details.
- [RFC 4291 section 2.2](https://www.rfc-editor.org/rfc/rfc4291.html#section-2.2)
  and [RFC 5322 section 3.4.1](https://www.rfc-editor.org/rfc/rfc5322.html#section-3.4.1):
  compressed/mixed IPv6 and e-mail addresses remain personal data even in
  a name-valued field. Decision: name classes keep their syntax checks and
  reject addresses; free-text fields gain no exception.


Round-5 implementation details:

- Module/name values no longer query the program walk, ownership ledger,
  Uninstall registry, export table or another module of the same record.
  The remaining kernel-task table is a spelling check for names such as
  `usb-00:1d.0`, not an installation requirement. The symbol second pass
  that depended on module provenance is removed.
- Private module paths retain only `<path>/basename`; document paths remain
  replaced. Shortcut basenames use the same name check. An incomplete UNC
  path never treats the computer/share as a program or shortcut. A profile
  path ending at its account component does not disclose that component.
- Known account identities still redact a name containing them; identities
  in hardware vendor/product fields retain the established hardware rule.
  Name-shaped unknown text is allowed only in schema-declared name fields.
  Console/debug output, titles, input, clipboard, messages, unknown keys and
  unknown record tags keep the round-4 policy.
- [Microsoft's decorated-name reference](https://learn.microsoft.com/en-us/cpp/build/reference/decorated-names?view=msvc-170)
  describes x86 stdcall/fastcall suffixes and C++ decorations. Decision:
  preserve those diagnostic spellings without provenance, while rejecting
  e-mail-shaped `bob@private` and `?bob@private` values. The symbol class
  does not grant a general exception to addresses containing `@`.
- The desktop confirmation now explains the retained names in English and
  Italian. The desktop guide, tester guide and beta notes agree. The
  unfiltered Rescue copy remains retired.

Regression evidence: the new Round-5 test initially failed ten preservation
cases against round 4 (`testerlogs-round5-before.log`). Three additional
boundary cases failed before their fixes (`testerlogs-round5-boundaries-before.log`):
UNC computer/share-only paths and a single-label-domain e-mail in a symbol.
The prior review fixtures now explicitly expect unregistered program names
and private executable basenames to stay. Their account, personal directory,
address, free-text and input cases remain checked. Schema fuzz still rejects
personal data; its arbitrary unknown word is now valid in module/symbol
classes, so it is no longer classified as a secret there.


### Verification (round 5)

The final testerlogs suite passes all 11 tests, including the new 28-case
Round-5 fixture, all three prior review fixtures, schema freshness and
class checks, schema/manifest fuzz, ZIP contents and filtered ledger ingest.
Display-name checks pass 4 tests; hardware-ledger checks pass 14; Setup
passes 147 PASS lines and 68 unchanged frame goldens; localization passes
13 tests. All 26 hwreport/Setup C files compile for i686 with `-Werror` and
`-Wframe-larger-than=4096`. Whitespace checks pass.

Setup was built before the final USB-worker spelling restriction; its
fixtures do not use that exception. The final testerlogs fixture directly
checks the MAC masquerade, and localization/i686 compilation ran afterward.
ASan/UBSan stayed enabled; LeakSanitizer was disabled through the explicitly
instructed `ASAN_OPTIONS=detect_leaks=0` environment only. H1 was skipped as
instructed. Exact commands/results, primary-source links and the lead's
outside-sandbox LeakSanitizer/H1 reruns are in
`build/codex/testerlogs-report.md`, “Round 5,” also appended to
`build/codex/fx-testerlogs-report.md`. No ABI/public SDK header, vendored code
or panic path changed. No new decision is needed; the existing destination
placeholder remains for the owner/lead.
