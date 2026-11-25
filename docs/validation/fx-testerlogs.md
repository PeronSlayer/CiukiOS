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
