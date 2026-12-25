# fx-extractprogress: long Files operations always show their progress

Directive `docs/directives/fx-extractprogress.md` (owner report 2026-11-28 19:43, upd12w, 797 MB ZIP). This record
holds the research, the decisions and the evidence; the host test is
`tests/host/desktop/files_extract_test.c` (run by `DeskuiTests.test_files_extract_progress`).

## Research (primary sources)

- **IProgressDialog**, Microsoft Learn: <https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nn-shlobj_core-iprogressdialog>
  and `StartProgressDialog`
  (<https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-iprogressdialog-startprogressdialog>).
  The dialog has an animation (`SetAnimation`, an AVI clip), two text lines, a bar, an estimated time remaining
  (`PROGDLG_AUTOTIME`, line 3) and a Cancel button; the application is not notified of Cancel and polls
  `HasUserCancelled` while it works. It is a window of its own, not part of the folder window that started the work.
  `IProgressDialog::Timer` resets the time-remaining clock.
- **SHFileOperation** (copy/move/delete) uses this dialog for every operation: Explorer shows it after the operation
  has run for about a second, so a short operation never flashes a window.
- **Compressed Folders Extraction Wizard** (Windows XP `zipfldr.dll`, Windows Me): the last wizard page is a progress
  window with the file name, a bar and Cancel; the extracted folder opens when "Show extracted files" is checked.
- **Wine**, `dlls/browseui/progressdlg.c` (`ProgressDialog_StartProgressDialog` creates the dialog on its own thread)
  and Wine bug 45970 (the `PROGDLG_AUTOTIME` flag): <https://list.winehq.org/hyperkitty/list/wine-bugs@list.winehq.org/thread/HJ5BG22ITHHG2BZXP2NGAM6LFQNJAK4V/>.
  A progress dialog runs independently of the window that started the work.
- **ZIP timestamps**: PKWARE APPNOTE.TXT 6.3.x section 4.4.6 (the DOS last-mod file time and date: local time of the
  zipper, 2 s resolution), 4.5.2 (extra field layout: header id, data size, data) and 4.5.5 (NTFS extra field 0x000a:
  4 reserved bytes, then tags; tag 1 holds three 64-bit FILETIMEs, 100 ns since 1601-01-01 UTC: mtime, atime, ctime):
  <https://pkware.cachefly.net/webdocs/casestudies/APPNOTE.TXT>. Info-ZIP `proginfo/extrafld.txt` (extended timestamp
  0x5455: a flags byte, bit 0 = a 32-bit UTC modification time follows; in the central directory the field carries
  only the modification time): <https://sources.debian.org/src/zip/3.0-6/proginfo/extrafld.txt> (also <https://libzip.org/specifications/extrafld.txt>).

Not found in any primary source: what the XP Extraction Wizard leaves on disk after Cancel. The decision below follows
the Explorer copy it is built on, and is listed under *Decisions needed* in the lane report.

## Root causes of the owner's report

1. **Nothing on screen**: Extract All ran as a private thread (`files_zip_job`) with a fixed "Extracting files..." box
   without Cancel, outside the transfer machinery (no progress, no `[files] job=` log, no time remaining).
2. **The window did not close**: `files_close_request` returned 0 for a running extraction without showing the
   close question and without remembering the request (`close_pending`), so nothing closed the window afterwards.
3. **The UI thread was busy in desktop round trips** (log boot-000090, `[hungtask] ... chain=desktop#53`, request head
   `00015c02` = protocol v2, opcode 92 = `DESK_CLIPBOARD`): Files' periodic media poll (every second, not gated on the
   extraction because it was not a job) reloads the file clipboard on the UI thread (`scan_done`,
   `fm_clipboard_load`). With a CF_HDROP on the clipboard each load is register, open, get, get, query, close
   (7 requests) with no regard for whether anything changed; with the desktop busy writing 1 GB each request
   waited up to 0.8 s, so the thread spent its time inside the loads (28 to 46 scheduler runs per second) instead of
   serving the close. It was not one request per extracted file.
4. **The folder polls ran during the extraction** too (log: `[files] folder ... loading_shown=1` every second).

## What changed

- `apps/files/zip.c`: `files_zip_extract_progress` (progress callback per chunk and member, cancel polled before each
  chunk and member). Cancel keeps the completed files and removes only the unfinished one; every other failure still
  removes everything the extraction created. Every handle is closed before the next member.
- `apps/files/zip_ui.inc`: Extract All is a job: `a->job_active` while it runs (so folder and clipboard polls,
  navigation, commands and a second job wait, as for copy), progress dialog with elapsed time, time remaining and Cancel
  after the delay, `[files] job=extract start/progress/cancel/done`, a worker that wakes the UI at most every 100 ms,
  the close question and the close when the operation has ended or been cancelled.
- `apps/files/transfer_ui.h`: `fm_extract_progress_dialog` (animation, file, from, to, bytes, files, elapsed, time
  remaining, bar); Italian strings in `apps/files/po/it.po` ("Estrazione in corso...", "Tempo rimanente: circa ...",
  "Annulla").
- Delay: every Files job (copy, move, delete, recycle, network and CD copies, Properties counting, extract) opens its
  progress dialog after `progress_delay_ns` (1 s in the program; 0, the default, in test harnesses that pin immediate
  dialogs). The desktop's own file operations (drag and drop onto the desktop, desktop folder) do the same for their
  Copying window (`desk_folder_progress_delay_ns`, set by the desktop program).
- `apps/files/clipboard.c`: the periodic reload costs one sequence query while the desktop's clipboard sequence is the
  one the model holds (the sequence is never 0 once used, `libdeskui/clipstore.c`).
- Archive dates (Addendum 3): `ciukizip_entry_mtime` (new, additive SDK function) reads the central extra field:
  precedence of Info-ZIP UnZip 6.0 (see Round 3: 0x5455, else 0x5855/0x000d; 0x000a is not read, as in UnZip);
  otherwise the DOS date and time are converted from the system zone. Round 1 ignored a malformed block as a whole and
  read 0x000a; Round 3 replaced both with UnZip's block-by-block scan. A found zero, an invalid DOS date and a time
  FAT cannot hold keep the extraction time. Files are stamped after they are closed, folders (explicit directory
  entries) last, deepest first, through the optional `fm_vfs.metadata` setter with the new
  `FM_TIME_ONLY_MODIFIED` request (time only, attributes untouched); on SMB shares the same request sets the
  modification time only.

## Audit of long operations

| Operation | Progress dialog | Cancel | Close during the operation | Log |
| --- | --- | --- | --- | --- |
| Files copy / move / delete / recycle / empty / restore (also CD, network) | yes, now after 1 s | yes | question, then close when ended/cancelled (existing) | `[files] job=...` |
| Files Extract All | new, after 1 s | new, clean stop | new: question, then close | new `job=extract` |
| Files Properties counting | yes, after 1 s | yes | as a job | none (by design) |
| Compress attribute (NTFS) | yes (opens after 400 ms, `COMPRESS_SHOW_MS`) | yes | existing | none |
| Desktop drag and drop, desktop folder copy/move/delete | yes, own window, now after 1 s | yes | the window is the program's | no |
| Disk tools (format, copy disk, convert, defrag, backup) | own dialogs, unchanged by this lane | unchanged | `disk_close_request` (existing) | no |

## Evidence

See `build/codex/extractprogress-report.md` (commands and exit codes). The mutation runs recorded there show each new
check failing when the corresponding fix is removed (clipboard poll cost, job gating, close question, dates, wake
coalescing).

## Round 2 (lead decisions of 2026-11-28 21:05)

- **Close during an operation, as Explorer** (decision 2). The folder window's close request now detaches the window
  (`DU_WINDOW_DETACHED`, `DESK_NATIVE_DETACHED`, design note `docs/design/owned-windows.md`): the Files window goes, its
  progress dialog becomes a top-level window with a task button and Cancel (shown at once, not after the delay), and
  the program closes when the operation ends or is cancelled. Applies to copy, move, delete, recycle and Extract All.
  Why a desktop flag and not a second window: the desktop allows one main window per connection and drops the
  connection when it closes (`DESK_CLOSE`), and the operation lives in the Files process; a second connection can only
  be created by the desktop itself.
- **Timestamp precedence** (decision 3). Checked against Info-ZIP UnZip 5.52 `win32/win32.c` `getNTfiletime`
  (<https://pubs.usgs.gov/ds/2007/245/SOFTWARE/Zip_UnZip_Compression/unzip552_source/win32/win32.c>, lines 935-990): the
  UT extended timestamp (0x5455, through `ef_scan_for_izux`, when its flag says a modification time is present) wins;
  otherwise the DOS date and time of the entry (local time) are used. That release never reads the NTFS field (0x000a).
  `ciukizip_entry_mtime` follows the same order for UT and DOS and, between them, honours the NTFS times (0x000a, the
  field 7-Zip and Windows writers store) because a source that carries only that field has a more exact time than the
  2-second DOS one; with both UT and NTFS present UT wins as in UnZip. No primary source describes zipfldr's field
  order, so the order was not changed further. Decision for the lead: say if NTFS-before-DOS should go (strict UnZip 5.52).

## Round 3 (lead decision of 2026-11-29 01:07): UnZip 6.0 timestamp precedence

Source read: Info-ZIP UnZip 6.0, files `process.c` (`ef_scan_for_izux`, lines 2766-3125), `win32/win32.c`
(`getNTfiletime` 933-985, `close_outfile` 1144-1152), `unzpriv.h` (block ids, `DOSTIME_MINIMUM` 0x00210000,
`DOSTIME_2038_01_18` 0x74320000), `extract.c`/`zipinfo.c` (the only other places naming 0x000a). Fetched from the
Debian source package unzip 6.0-28 (<https://sources.debian.org/src/unzip/6.0-28/>), which is the unmodified 6.0 code
for these files. Findings:

- Under WIN32 the time comes from `ef_scan_for_izux` only; with no mtime there it is the entry's DOS time
  (`DosDateTimeToFileTime` + `LocalFileTimeToFileTime`, or `dos_to_unix_time` on a UTC-stamped file system).
- **UnZip 6.0 never reads the NTFS field 0x000a (`EF_PKW32`)**: `extract.c` and `zipinfo.c` only name it (a CRC/
  listing case) and `win32.c` lists it among skipped blocks. Round 1/2 honoured it; it no longer is.
- Scan: block by block; a block whose size runs past the field ends the scan but keeps what was found; the last block
  of a kind wins. 0x5455 clears any earlier time, then sets the mtime if its flag bit 0 is set and 5 bytes are present
  (otherwise no mtime). 0x5855 (UX) and 0x000d (PKUNIX, same layout, mtime at data offset 4, minimum 8 bytes) apply only
  while no 0x5455/0x7855/0x7875 block has been seen. A time with bit 31 set is trusted only when the DOS time is
  >= 0x74320000 (2038-01-18, the 64-bit `time_t` branch); otherwise the block's time is dropped. Accepted values are
  read as unsigned (UnZip's `(time_t)(long)` cast would sign-extend on a 32-bit `long`; judged an artefact, see
  Decisions).
- `ciukizip_entry_mtime` (sdk/libzip/ciukizip.c) is that scan over the central extra field (the central form of 0x5455
  carries only the mtime, as `ef_is_c` handles). A found value of 0 is "found" (UnZip would stamp 1970); the caller
  keeps the extraction time because FAT cannot store it.

Host test `tests/host/desktop/files_extract_test.c` (`test_files_extract_progress`), 17 precedence cases: UT over NTFS,
UT without mtime then NTFS (DOS), NTFS only (DOS), short/overrun blocks before and after a UT, UX, PKUNIX, UX shorter
than 8 bytes, UX after UT (ignored), UT after UX (UT), UT without mtime after UX (DOS), UX after Ux (ignored), two UT
blocks (last wins), a second UT without mtime (DOS), bit 31 with a 1996 DOS time (ignored) and a 2038 one (trusted),
zero (extraction time stays).

## Round 4 (lead decision of 2026-11-29 01:13): the local header, as UnZip reads it

UnZip 6.0 (Debian source package 6.0-28, <https://sources.debian.org/src/unzip/6.0-28/>): `extract.c`
`extract_or_test_entrylist` frees the central extra field kept for the listing (lines 1371-1373) and reads the local
header's extra field again (`do_string(..., G.lrec.extra_field_length, EXTRA_FIELD)`, `fileio.c` case `EXTRA_FIELD`);
`win32/win32.c` `getNTfiletime` (lines 951-957) scans that `G.extra_field` with the local `G.lrec.extra_field_length`
and the local `G.lrec.last_mod_dos_datetime`. There is no fallback to the central field (an unreadable local header
means the entry is not extracted). `ciukizip_entry_mtime` now opens the entry through minizip (which validates the local
header against the central record), reads the local extra field and the local DOS date/time, applies the Round 3 scan,
and returns the local DOS time (`local_dos`) so `apps/files/zip.c` converts it when no extra field gives a time. If the
local header is unreadable nothing is found and the central DOS time is used (the extraction fails anyway).
Tests: five entries with disagreeing local/central fields or dates (`LOC_UT`, `LOC_ONLY`, `CEN_ONLY`, `LOC_DOS`,
`LOC_DOS2`) in `test_files_extract_progress`; fixture builder `zipfixtures.Entry` gained `local_extra`, `central_extra`, `local_date`.
