# Runtime DOS and file-operation witnesses

Directive: `docs/directives/fx-cxrtfix3.md`. This document describes authored
checks and host verification, not execution evidence for an installed image.

Research decisions (2026-11-24; date checked before writing):

- The owner's read-only Windows 98 Resource Kit, Ch. 25 `wrkc25_3.htm`
  (Allow fast paste, Background, Mouse, Detect idle time) and `wrkc25_5.htm`
  (independent preemptive DOS VMs) distinguish DOS-window operation from a
  real-mode restart. Preserve the current VM design and memory limits.
- Microsoft's [Q67675, Access to the Windows Clipboard by MS-DOS-Based App](https://jeffpar.github.io/kbarchive/kb/067/Q67675/)
  documents the WINOLDAP INT 2Fh interface. Exercise OEM text in both
  directions through the production clipboard upcall, and close every open.
- Microsoft [Using the clipboard](https://learn.microsoft.com/en-us/windows/win32/dataxchg/using-the-clipboard)
  describes ownership and delayed rendering. Retain the existing empty-clipboard
  prerequisite; arbitrary owner data cannot safely be snapshotted and restored.
- Resource Kit Appendix G `wrkappg_1.htm` specifies the drag modifiers and
  cancellation keys. [Shell data transfer scenarios](https://learn.microsoft.com/en-us/windows/win32/shell/datascenarios)
  separates copy, move and deletion of the source. Require actual scratch
  bytes, source presence/absence and production job completion records.
- Resource Kit Ch. 10 `wrkc10_5.htm` describes defragmentation, cleanup and
  conversion as changes to the selected volume or user data. These remain
  explicit gaps in a non-destructive installed-session self-test.
- [WM_DROPFILES](https://learn.microsoft.com/en-us/windows/win32/shell/wm-dropfiles)
  requires a receiving application to consume its HDROP. A Files copy alone
  cannot establish the native/Win32/DOS receiver row.

The final mapping, safety boundaries and verification are recorded below and
in `build/codex/cxrtfix3-report.md`.

Additional primary-source comparison:

- Microsoft's [Mouse Programmer's Reference Guide, function 5, p. 6-10](https://bitsavers.trailing-edge.com/pdf/microsoft/mouse/990973002-600-R00-1186_Microsoft_Mouse_Programmers_Reference_Guide_1986.pdf#page=94)
  returns accumulated presses and clears the count. AREAIN requires a real
  left press after publishing its clipboard-ready value; changing INT33's
  position alone cannot satisfy the fixture. `dosvm_mouse.c` supplies that
  production count. No NTVDM behavior is inferred.
- Microsoft's [MSCDEX 2.1 specification, IOCTL input 8](https://gist.github.com/abrasive/7a615e6dde0c1da962f9930cc63ee43d)
  defines a five-byte volume-size block and the request's completed/error
  bits. AREALFN checks CF, both device-status bits and a nonzero sector count
  through `dosvm_cdaudio_interrupt`/`mscdex_interrupt`; it never opens the
  tray, locks the device or starts playback.
- Microsoft's [Windows 95 LFN description](https://techshelps.github.io/MSDN/DNWIN95/HTML/S712B.HTM)
  distinguishes an LFN from its generated alias. The fixture opens the full
  long pathname through 716Ch, read-only/open-existing, then requires exact
  authored bytes and closes the handle. The [Microsoft namespace patent](https://patents.google.com/patent/US6286013B1/en)
  documents the 716Ch interface and optional alias hint. The implementation
  uses the existing `dos_unified_lfn.inc` open route, with no alias hint.
  The Programmer's Guide PDF link returned HTTP 403; no PDF contents are
  claimed as newly read research.

## Checks and observation boundary

Select this lane with `ciuki-areatest run only=cx5.`. These are authored
checks; there is no installed-image execution evidence in this worktree.
Inventory implementation/status cells are unchanged.

| Row | Check | Required positive record or effect | Rejection |
| --- | --- | --- | --- |
| DOS-4 | `cx5.dos_idle` | AREAIDLE guest progress while CiukNote has focus; `[dosarea] result=pass background_ticks=2 idle16={>0} sensitivity=50` and `[dosproof] fixture=AREAIDLE result=pass` | Independent observer failure, guest failure, create refusal, missing progress or new idle blocks |
| DOS-10 | `cx5.dos_input` | CiukNote copies DosPaste42; INT2F 17xx/CF_OEMTEXT checks it; DosReady42 precedes a real client click/INT33 function 5; DosReply42 reaches the native clipboard; guest pass and normal end | Wrong bytes/size, failed service, absent mouse input, guest failure/create refusal, unclosed window |
| DOS-8 | `cx5.dos_lfn_cd` | Read-only 716Ch open/read of `Long name witness.txt` with exact AreaLFN42 plus LF; MSCDEX version and successful volume-size IOCTL; guest pass and normal end | CF, device error/incomplete status, zero size, bad bytes, guest failure/create refusal |
| FM-14 | `cx5.drag_move` | Production pointer drag into scratch subfolder; source absent, destination Drag42; `[files] job=move done ... errors=0` | Cancel, error, wrong source/destination bytes |
| FM-14 | `cx5.drag_copy` | Ctrl-drag; source and destination Drag42; `[files] job=copy done ... errors=0` | Cancel, error, wrong bytes or removed source |
| FM-15 | `cx5.drag_link` | Ctrl+Shift-drag; source retained, exactly one complete decoded shortcut naming that exact scratch source with no arguments | Header-only/truncated/malformed/oversized link, other target/arguments, extra destination file |
| FM-21 | `cx5.replace_cancel` | Actual Confirm File Replace, raw Escape, `[files] job=copy cancel`; original source/destination bytes retained and destination count one | Missing confirmation/cancel, replaced or extra file, failed cleanup |

The minimal new `[dosarea]` record is private diagnostics, not an ABI record.
It observes production focus/pause and empty INT16 wait counters; it changes
no scheduling, sensitivity setting, VM memory limit or reservation. Two
background ticks must be at least 500 nominal 1-ms PIT ticks apart. The POLL
marker snapshots a new idle baseline, so old boot/shell waits cannot satisfy
the check. Repeated finish cannot pass. This witnesses default sensitivity
50; it does not calibrate every sensitivity or prove title performance.

DOS launches use existing `--areatest --waited` and the complete explicit
startup tuple. The harmless `x` argument is ignored by these COM programs;
the desktop's whitespace splitter cannot represent an empty argv element.
Waited mode honors Close on exit immediately, avoiding the normal intentional
ten-second early-exit hold. `--areatest` confines DOS profiles to the existing
runner-owned scratch/DOS folder; no owner program profile is read or saved.
AREALFN and AREAIDLE wait for a normal `g` key before running, allowing the
runner to observe the real window before a short fixture completes.

`fixture:cdrom` is permitted only first. It queries `/dev/media` without any
mutation. An absent service or ready medium gives `media_service_absent` or
`cdrom_media_absent` SKIP; query I/O, fault and present-not-ready states fail.
Removal after the prerequisite cannot become PASS: the guest must complete
its read-only MSCDEX request. Scratch remains on the system report volume.

All Files data belongs to the current check's scratch tree. Private Undo,
navigation/view isolation, pointer/modifier release, peer closure and recursive
cleanup reuse the existing runner. Cleanup failure fails the check. The DOS
clipboard recipe retains the empty-owner prerequisite and empties its own
clipboard on every exit; owner formats/delayed owners are never snapshotted.
Copy/link modifiers are pressed only after `dragto` has acquired the source
with an ordinary press. Holding Ctrl or Ctrl+Shift at that initial press
could add the selected destination folder to the source selection. The recipe
waits for the actual copy/link effect before releasing the held drag.

`link:<folder>=<relative-target>` extends the existing private UI grammar in
both parsers. It fully decodes the existing native shortcut record, compares
the expanded scratch target and refuses argument tails. The earlier
`link:<folder>` form also now requires a complete decodable record.

## Rows intentionally without checks

The original 17 unchecked FM/DOS/ST/PR/PW targets now have three additional
rows with recipes and these 14 precise gaps. The four extra file-operation
recipes strengthen already covered rows; none conceals a destructive gap.

| Row | Unchanged reason |
| --- | --- |
| FM-31 | `destinations_outside_scratch_or_absent` |
| FM-33 | `erases_the_inserted_disk` |
| FM-34 | `erases_the_inserted_disks` |
| FM-35 | `ejects_media_a_person_must_reinsert` |
| FM-36 | `needs_an_smb_server_on_the_network` |
| DOS-9 | `requires_exclusive_dos_mode_restart` |
| DOS-11 | `kernel_lpt_capture_has_no_private_queue` |
| ST-10 | `moves_owner_volume_clusters` |
| ST-11 | `cleans_user_temp_bin_and_cache_not_scratch` |
| ST-12 | `irreversible_fat16_volume_conversion` |
| ST-13 | `missing_feature` (excluded DriveSpace) |
| ST-14 | `system_recovery_rewrites_installed_system` |
| PR-6 | `needs_parallel_printer_and_dos_peer_fixture` |
| PW-7 | `hibernates_and_terminates_runner` |

Boot-menu, Setup, RTC, reboot and peer/hardware rows outside this lane retain
their existing reasons as well. No cx4 recipe or W32/XF row is modified.

## Host validation

The report records exact commands, outcomes, any inherited failure and lead
reruns. Host coverage includes execution of all authored COM instructions
through libx86emu with independent service doubles and injected failures;
the actual production record-byte router and focus/pause/counter paths;
real Files drag copy/move/link and replacement-cancel transactions;
complete shortcut decoding and malformed-target refusal; media absence,
unready/fault/query failures; both grammars, production log predicates and
staging without an image build. ASan/UBSan runs use the explicitly authorized
sandbox override `ASAN_OPTIONS=detect_leaks=0`; they are not leak evidence.

There are no public ABI/SDK changes, new vendor sources, panic paths, memory
policy changes or runtime promotions. ABI regeneration and vendor `nm`
duplicate checks are therefore inapplicable. The lead still owns leak-enabled
host qualification and the integrated-image/hardware run.

Final host results: areatest 65/65, DOS fixture/parser 9/9, full DOS VM
24 groups/0 failed (195,639,636 main-harness assertions), Files UI/transfer
and English/Italian replacement-cancel PASS. The areatest translation unit
also compiles to an i686 object with the production flags/current headers.
Both manifest gates report 351 rows/246 checks/286 covered/0 problems, and
the layout classification has zero unclassified/stale hits.

The additional Explorer parity run retains an inherited two-frame mismatch:
`explorer-desktop-namespace.xrgb` and `explorer-tree-context.xrgb`. All eight
functional groups pass. The same mismatches reproduce with the original
`files_explorer2_test.inc` from HEAD, restored only for that comparison and
then replaced with this lane's tested bytes. No golden was changed; the lead
retains visual review of those inherited pins.

## Round 2: integration with fx-cxw32zip

The working-tree conflict resolution preserves all seven `cx5.*` recipes and
all eight `cx4.*` recipes exactly once. Both C and Python accept `fixture:zip`
and `fixture:cdrom`; CD readiness remains a first-step prerequisite. The UI
keeps shortcut validation, ZIP copying, launched-PID tracking and CD readiness
as separate existing routes. No fixture semantics or public interfaces change.

The combined manifest has 351 rows, 254 checks of the 256-check capacity and
294 covered rows. `validate` and `check-manifest` each report zero problems.
The classification audit preserves all 19,863 fingerprint decisions from the
three-way merge, including each occurrence count. Two additional screenshot
role references in `scripts/test/win32_play.py` are explicitly classified;
the final inventory reports zero unclassified and zero stale hits.

Round 2 host results: areatest 67/67; W32/ZIP six runnable tests pass with
the sandbox-blocked i386 Open Watcom test skipped; DOS fixture/parser 9/9;
full DOS VM 24 groups/0 failed; Win32 fixtures 11/11; production ZIP consumer
11/11 under UBSan. Files UI/frame, transfer-worker, English/Italian
replacement-cancel and ZIP UI tests pass. Explorer parity passes all eight
functional groups but retains exactly the two Round 1 frame mismatches with
the same actual and pinned hashes. No golden was changed.

Exact commands, logs, source comparisons and outside-sandbox leak/i386/H1
reruns are in both `build/codex/cxrtfix3-report.md` and
`build/codex/fx-cxrtfix3-report.md`, under Round 2. There is no installed-image
evidence. Conflict markers are removed only in the working tree; the lead
still owns staging and integration.
