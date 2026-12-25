# fx-u13uismall: small UI corrections

Research and implementation decisions (host evidence is recorded in
`build/codex/u13uismall-report.md`). Private hardware captures stay outside
this worktree.

1. Calendar: [Microsoft LOCALE_IFIRSTDAYOFWEEK](https://learn.microsoft.com/en-us/windows/win32/intl/locale-ifirstdayofweek)
   defines Monday as 0 and Sunday as 6. Use the existing Regional Settings
   `REG_FIRSTDAY` value for headings, day placement and hit testing together;
   Italian defaults to Monday and US English to Sunday, independently of UI language.
2. CD Player: the directive specifies the Windows 98 display `[tt] mm:ss`.
   [Microsoft MCI set command](https://learn.microsoft.com/en-us/windows/win32/multimedia/set)
   distinguish device TMSF/MSF values from display text. Keep frame precision
   in playback commands; omit frames and the redundant total from the display.
   [Wine's mcicda implementation](https://github.com/wine-mirror/wine/blob/master/dlls/mcicda/mcicda.c)
   independently handles the same TMSF components; no upstream code was copied.
3. File Properties: [Microsoft File Times](https://learn.microsoft.com/en-us/windows/win32/sysinfo/file-times)
   documents FAT access resolution as one day. Resource Kit `wrkc10_5.htm`
   also describes Windows 98's Last Access Date. Per the continuation lead
   decision, Properties now queries the containing native volume on its existing
   worker for both files and roots. FAT/FAT12/FAT16/FAT32 Accessed values use
   `%x` after the existing local-time conversion. Other or unknown filesystems
   retain `%x %X`, including a real midnight; precision is not guessed from the
   timestamp. Creation/modification formatting and absent fields stay unchanged.
4. Printer queue: [Microsoft JOB_INFO_2](https://learn.microsoft.com/en-us/windows/win32/printdocs/job-info-2)
   explicitly requires conversion of Submitted from UTC before display.
   Keep persisted UTC, convert for presentation using the C library time-zone
   rules, and show Document Name, Status, Owner, Pages, Size, Submitted and Port.
   Resource Kit `wrkc11_1.htm`, “Print Queue,” describes Windows 98 queue management;
   modern API documentation supports timestamp semantics, not an assertion of
   pixel-identical Windows 98 column geometry.
5. Paper: Resource Kit `wrkc11_1.htm` describes persistent printer settings
   including paper size. [Microsoft LOCALE_IPAPERSIZE](https://learn.microsoft.com/en-us/windows/win32/intl/locale-ipapersize)
   identifies locale defaults (Letter 1, A4 9; this constant is documented from
   Windows 2000). Existing native `cp_page_default` follows regional measurement
   settings, but saved printer records pin those initial dimensions; Win32
   AddPrinter also hard-codes Letter. Preserve explicit choices and distinguish
   new automatic defaults. The continuation lead decision settles old records:
   migrate unmarked Letter to the regional default once and mark it automatic;
   preserve every other old size and mark it explicit. CiukiOS never asked for
   paper size when those printers were added, so their Letter was not a user
   choice. This is a CiukiOS migration policy, not a claim about a Windows API.
6. Help: [Microsoft Edit Control Styles](https://learn.microsoft.com/en-us/windows/win32/controls/edit-control-styles)
   describes multiline wrapping at the right edge. Built-in Help uses the toolkit
   textarea, whose word wrapping is already correct. Its hard-wrapped indented
   menu descriptions bypass paragraph joining; join those continuations too.
7. Computer capacity: the first-open volume detail handoff is recorded below;
   fx-u13stfiles carries that repair, with no item-7 change in this lane.
8. Start menu: private evidence identifies Clear Recent Documents. The inherited
   upd13c code already supplies Tango `edit-clear` in `shell.c`; retain that fix
   and add a census assertion covering both languages. [Tango upstream](https://tango.freedesktop.org/)
   is the approved family; source and Public Domain notices are in `assets/icons/`.

## Findings and host evidence

The calendar uses one regional origin for painting and hit testing. The host
fixture compares the first heading's pixels and clicks day 1, day 15 and
preceding blank cells for all seven allowed origins. Existing English frames
are unchanged. CD model/worker assertions show `[01] 03:14`, zero-padded
minutes/seconds, and frame-accurate unchanged PLAY commands. The production
Help harness checks English and Italian continuation text and intact words at
40, 60 and 80 columns. Joining is restricted to the description column of an
unindented table label; paragraph breaks and separate menu rows remain.

The queue keeps job IDs internally for controls but presents the seven columns
listed above. Its tests verify English/Italian headings and port values;
UTC/CET/CEST conversion includes midnight rollover and malformed-date refusal.
The window opts into regional date/time formatting with `setlocale(LC_TIME, "")`.
The native printer UI's existing two frame goldens pass without repinning.

New printer records mark an automatic default in the existing `present` word
(`CP_PAPER_AUTO`), retaining the version-1 2988-byte record. Native readers use
the existing regional default; Win32 readers query `LOCALE_IPAPERSIZE` instead
of hard-coding Letter. Explicit paper choices clear that flag, including the
currently displayed size. Margins, copies and orientation are retained;
Cancel leaves the saved choice untouched. `CP_PAPER_KNOWN` (bit 2) distinguishes
migrated or explicitly chosen dimensions from legacy records. Both native and
Win32 readers re-read under the existing configuration lock and persist the
migration through their existing record replacement before returning; writers
retain the marker when paper becomes explicit. The dimensions alone can never
trigger a second migration. Read-only sessions resolve the default in memory and leave durable migration to a writable reader; they
can still enumerate and use printers. Private AreaTest queues resolve old records
in memory without touching the machine queue or WIN.INI. No kernel ABI or public
SDK header was changed.

The missing menu row is already repaired in the inherited upd13c code:
`SH_MENU_DOCUMENTS` assigns Tango `edit-clear` to `SH_ACT_CLEAR_RECENT`.
The added production-census regression requires exactly one such command and
nonzero icon hashes. English and Italian census results have 22 menus, 127
entries, 98 distinct subjects and zero duplicates, missing or generic icons.
The private trial's unrelated generic Read Me row is not a missing-icon fix.

### Computer capacity handoff (item 7 unchanged)

The original capacity cause is visible in the parent of inherited commit
`d9c6fc79b`: `labels_refresh` skipped `media_space` entirely when
`SCAN_NAVIGATE && !history_count`. Computer's first row publication therefore
had unknown capacity until the follow-up media scan. That commit already
queries cached mounted fixed/ISO counters before publication, defers USB,
floppy, empty optical and remote probes, and copies `volume_spaces` from the
worker snapshot before rows are formatted. Its existing
`files_explorerperf_test.c` assertions require two initial space calls and
536870912 bytes for C: in the first Computer listing. The fx-u13stfiles lane
should retain those assertions through its navigation changes; this lane did
not run that lane's performance suite or claim hardware qualification.

Item 3 is now implemented locally in Properties under the continuation's
permission to edit `apps/files`. The focused host harness checks English and
Italian Accessed text for FAT, FAT12, FAT16, FAT32, NTFS, exFAT and failed
filesystem queries on C: and D:. It preserves creation/modification times and
uses a midnight access timestamp on NTFS too, ensuring midnight is not treated
as missing precision. The host `desk_localtime` adapter uses UTC; target time
zone conversion is unchanged and is not newly qualified by that harness.

The private DOS view is also date-only: its metadata adapter explicitly obtains
`accessed` from the FAT `access_date` field (`files.c:native_info`,
`dos_vfs.h:fm_dos_meta`). The focused test covers that view, absent access masks,
zero values and a nonmidnight FAT value. This does not invent time precision for
unknown volumes. The full Properties harness exercises existing tabs, workers,
Apply/Cancel, compression and launch targets; only `g6-file` and `g6-folder`
changed frame hashes. Both were visually reviewed and re-pinned for the
removed Accessed time; all other Properties pins remain unchanged.
