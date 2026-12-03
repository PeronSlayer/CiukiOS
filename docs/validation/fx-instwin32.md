# fx-instwin32: Total Annihilation and Wise 32 installers (2026-11-27)

Directive `docs/directives/fx-instwin32.md`. Evidence read: the two failed
`acc-installers` cases on image `97a4e40b2c9a5805` (build `785bdf3ce`),
`build/codex/evidence/vendor-ta` and `build/codex/evidence/wise32`
(`result.json`, `serial.log`, the failure screens). No QEMU, image build or
hardware run was made in this lane: the evidence below is those two captures
and host runs of production code. The guest result of the changes is the
lead's rerun (last section).

## Causes

### acc-installer-vendor-ta: `installer-start` never matched

The installer starts: 21.7 MB are read from the CD and the process is
running 5.5 guest seconds after Run's Enter. Serial line 1076 of the capture:

```text
[win32] start pid=12 exe=D:\Total_Annihilation.exe pe=3468ec9a:01493000 shims= tick_ms=62599
```

The licence dialog is created, shown and focused (`[desktop] window pid=12
window=5 owner=4 modal=0 state=shown title=End_User_License_Agreement`,
`focus pid=12 window=5`), and the failure screen shows it with `Agree`
focused. The process then waits for input (`activity ... wait_ms=284100
longest=Wait:257:0:283325`) until the step's 300 s end. Nothing in the
launcher, the loader or process creation failed.

The step waited for `exe=...Total\ Annihilation\.exe `: the file name with its
space. The record never has that spelling. `docs/design/execution-abi.md`
(protected serial formats): "`[win32] start pid=<decimal>
exe=<escaped-title-path>` ... Title paths retain drive/separators;
nonidentifier bytes are escaped as underscores", written by `diag_path` in
`src/kernel/proc/win32/diagnostics.c`. `scripts/test/installer_cases.py`
`start_step` built the expression from the raw entry name
(`re.escape(entry)`), so a census entry with a space or a parenthesis could
not be matched: `vendor-ta` (`Total Annihilation.exe`) and `gentee` (`Setup
Generator.ver.2000.2.6.Multi (eng).exe`). The earlier failure of 2026-11-25
(run `19c5979f`) stopped before this point, at the Run helper's 1.5 s deadline
that fx-accinst repaired, so this is the first run that reached the record.

### acc-installer-wise32: the wizard had no press left for Finish

The install completes. `Installation Completed!` is shown and focused at
guest second 950 (`[desktop] window pid=12 window=9 ... state=shown
title=Python_2.2_Installation`, the failure screen shows the page with
`Finish` focused) and stays there for the remaining 294 guest seconds of the
step. `result.json`, step `installer-exit`: 40 wizard presses, 8 on the pages
before the copy and 32 on the `Installing` window (rule `small`, 12.2 s
apart, host seconds 207 to 584); from then on 2,018 polls are blocked with
`presses used up`.

Two things made that happen.

1. **The copy phase lasted 874 guest seconds** (75.5 s to 949.6 s; about 2,200
   host seconds). The installer's thread spent 433 s of it in the kernel and
   219 s blocked; the longest call of 783 of its 869 one-second activity
   records is `File:265:11`, `MoveFile`. Wise writes every file as
   `~GLHnnnn.TMP` and renames it to its long name; 331 of those renames are
   recorded as slow calls (over 250 ms; 155.6 s together, the longest 1.06 s):

   ```text
   [win32] file-cost pid=12 tid=39 name=File action=11 bytes=0 result=0 ms=684 kernel_ms=621 blocked_ms=22 ...
   [win32] file-cost-us-fat pid=12 tid=39 tx=656747 scan=0 data=0 publish=662 barrier=24612 meta=0 post=0 guard=390
   ```

   Over the phase: 97,526 file calls, 299 s in FAT transactions (`tx`), 215 s
   in 22,424 barriers, 2.9 million FAT link decodes. Two loops of
   `src/kernel/fs/fat.c` account for the transaction time:

   * `make_alias` tested the candidates `BASIS~1`, `BASIS~2`, ... with one
     whole-directory scan each (`alias_exists`). 631 of the 2,182 files go to
     `C:\Python22\Doc\lib` and most are `module-*.html`, basis `MODULE`: the
     k-th one cost k scans. Replaying the capture's 2,182 target names through
     the rule gives 33,282 scans and 26.3 million directory slots read, 35
     times what one pass per name reads.
   * `slots` (the free-slot search of every create and of a rename that moves
     the entry) read each slot with `dir_read`: a cluster-chain walk from the
     directory's first cluster and a sector read for every slot, about 1,900
     slots in 15 clusters for a folder of that size (the host replay's
     figure).

2. **The wizard spent its presses on the progress window.** Since
   fx-idlework the wizard also presses when only a small region changes (a
   caret, a progress bar) and the focus record has been the same for
   `focus_stable` (12 s). A progress window is exactly that for as long as the
   copy lasts, so every copy phase longer than (40 - pages) x 12 host seconds
   ends with `presses used up`, whatever the installer does.

## Sources

### Round 2 source check and decision (2026-11-27)

The lead's Round 2 directive accepts `small_backoff: 16` and requires the
keyboard-driven Total Annihilation case to expect exactly `0000000d`, as
Windows 98 does for that run. The existing measurement and explanation are
in `docs/validation/fx-inst-engines.md` (Total Annihilation) and
`tests/host/win32/installers/census.py` (`EXIT_OK`). This round does not
claim a new Windows 98 measurement.

Microsoft's [CWinApp::ExitInstance documentation](https://learn.microsoft.com/en-us/cpp/mfc/reference/cwinapp-class?view=msvc-170#exitinstance)
identifies its return value as the application's exit code. Microsoft's
MFC implementation, read as primary authored source in a source mirror,
shows [AfxWinMain](https://github.com/adzm/atlmfc/blob/master/src/mfc/winmain.cpp)
calling `ExitInstance` when `InitInstance` returns FALSE (the dialog-based
application path), and [CWinApp::ExitInstance](https://github.com/adzm/atlmfc/blob/master/src/mfc/appcore.cpp)
returning the current message's `wParam`. [The message pump](https://github.com/adzm/atlmfc/blob/master/src/mfc/thrdcore.cpp)
stores the retrieved message as the current message. Microsoft defines
[`VK_RETURN` as 0x0D](https://learn.microsoft.com/en-us/windows/win32/inputdev/virtual-key-codes).
These support the existing explanation of exit 13 after Enter; the modern
source mirror corroborates the mechanism, while the lead's decision and
the existing census record establish this installer's expected value.

Decision: make this case's completion required, remove its known-failure
annotation, require normal exit with exactly `0000000d`, and reject every
other exit code or a crash. Other families retain their existing exit
expectations. Preserve process-family keyboard targeting from fx-endsession
alongside backoff, and keep one `record_path`-based start expression for
each case. Storage barriers remain unchanged by the lead's decision; the
owner's storage question is outside Round 2.

The local Resource Kit chapter 10, `wrkc10_7.htm` (long-name aliases) and
`wrkc10_9.htm` (write-behind caching), was re-read at
`/home/peronslayer/Desktop/CiukiOS/build/rskt`. No filesystem algorithm is
changed in this round.

### Round 1 sources

| Topic | Source | What it says | Decision |
| --- | --- | --- | --- |
| Start record | `docs/design/execution-abi.md`, "Protected serial/boot-log formats"; `src/kernel/proc/win32/diagnostics.c` `diag_path` | the path is escaped: every byte other than `A-Z a-z 0-9 . _ - / \ :` is `_` | the record is the contract; the generated expression uses the recorded spelling (`record_path`), still anchored on the whole file name |
| Alias of a long name | Windows 98 Resource Kit, chapter 10, "Long File Name Support in Windows 98" (`build/rskt/wrkc10_7.htm`) | "Automatically generated aliases are composed of the first six characters of the file name plus ~n (where n is a number) and the first three characters after the last period ... If the alias name already exists, the algorithm will generate a unique value for n." Examples `STATUS~1.TXT`, `STATUS~2.TXT`, `STATUS~3.TXT` | the names CiukiOS forms already follow this; they do not change |
| Numeric tail | Microsoft, *FAT32 File System Specification, FAT: General Overview of On-Disk Format*, version 1.03, 2000-12-06, "The Numeric-Tail Generation Algorithm" ([fatgen103.doc](https://download.microsoft.com/download/1/6/1/161ba512-40e2-4cc9-843a-923143f3456c/fatgen103.doc)) | "The \"~n\" string can range from \"~1\" to \"~999999\". The number \"n\" is chosen so that it is the next number in a sequence of files with similar basis-names. ... Assume the following short names existed: LETTER~1.DOC, LETTER~3.DOC. Again, the next auto-generated name ... would be LETTER~2.DOC. However, one absolutely cannot count on this behavior. In a directory with a very large mix of names of this type, the selection algorithm is optimized for speed" | keep the lowest free tail (the documented result); find it in one directory pass per 1,024 tails instead of one pass per candidate |
| Other implementations | Linux v6.12 `fs/fat/namei_vfat.c` `vfat_create_shortname` ([source](https://raw.githubusercontent.com/torvalds/linux/v6.12/fs/fat/namei_vfat.c)) | "Try to find a unique extension. This used to iterate through all possibilities sequentially, but that gave extremely bad performance. Windows only tries a few cases before using random values for part of the base." It scans for `~1`..`~9`, then uses four hexadecimal digits of the clock | the same defect, known there; its remedy changes the names after nine collisions, which Windows 98 does not do, so it is not taken |
| Wine | Wine 10.0 `dlls/ntdll/unix/file.c` `hash_short_file_name` ([source](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/unix/file.c)) | "Transform a Unix file name into a hashed DOS name": a hash of the long name, no directory search | not a model here: Wine has no FAT directory to keep consistent and its aliases are not Windows 98's |
| Write caching | Windows 98 Resource Kit, chapter 10, "Troubleshooting Disks and File Systems" (`build/rskt/wrkc10_9.htm`) | "Disable write-behind caching for all drives ... greatly slows down the processing of writing (saving) data to the drives, but it is safe. When a program indicates that data is written to the disk, the data is on the disk and not in a cache waiting to be written" | not changed here; see "Remaining" (the 215 s of barriers) |
| Foreground | Microsoft Learn, [SetForegroundWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setforegroundwindow), Remarks, as already implemented in `apps/desktop/client.c` (fx-xprocwin) | a process may take the foreground when it "received the last input event" | not changed; explains serial line 1068 of the Wise capture (below) |

## Changes

1. `scripts/test/installer_cases.py`: `record_path` gives the spelling
   `diag_path` records; `start_step` waits for it. Regenerated
   `tests/suites/acc-installers.json`: the two expressions become
   `(?i:Total_Annihilation\.exe) ` and
   `(?i:Setup_Generator\.ver\.2000\.2\.6\.Multi__eng_\.exe) `. No other
   start step changes (every other entry name consists of unescaped bytes).
2. `src/kernel/fs/fat.c` `make_alias`: one directory pass (`alias_pass`)
   settles the plain basis, the preferred tail (`fat_create_hint`) and a
   window of 1,024 tails (`FAT_ALIAS_WINDOW`, a 128-byte bitmap in
   `struct fat_volume` beside `alias_scratch`); the lowest free tail is then
   read off the bitmap. A name counts for a tail only when the candidate of
   that tail compares equal to it with `path_equal`, the comparison each
   candidate was tested with before. One pass whenever fewer than 1,024
   names of the directory share the basis, one more for every further 1,024.
   The bitmap is 128 bytes because every transaction carries a view of the
   volume in its one-page head: `sizeof(struct fat_transaction)` goes from
   3,080 to 3,208 of 4,096 bytes on the i686 build.
3. `src/kernel/fs/fat.c` `slots`: the free-slot search reads through one
   `dir_walk` (a FAT decode per cluster, a sector read per 16 slots), as
   lookups do since f1-93b. It only reads through the walk; the buffered
   sector is dropped before the directory is grown or a growth is settled.
   What it writes, and in which order, is unchanged.
4. `scripts/test/acceptance.py`: wizard option `small_backoff` (2..64, absent:
   as before). A press made under the `small` rule that the window does not
   answer (no change larger than `small_px`, the same focus record) is
   repeated after `focus_stable` twice more, then after 2, 4, 8... times
   `focus_stable`, at most `small_backoff` times it; a larger change or
   another focus record starts again. `installer_cases.wizard()` sets 16 for
   the 38 wizard steps of the suite: presses 12, 12, 12, 24, 48, 96 and then
   192 s apart, 21 presses for a progress window that lasts the whole 1200
   guest seconds of a step at the 0.4 guest/host rate of the Wise run. `max`
   (40), `idle`, the step's timeout and the awaited exit record are unchanged.

No change to `src/kernel/include/ciuki/abi.h` or a public SDK header: no new
system call, devctl or desktop message.

## Host evidence

`tests/host/fs/w32alias.py` (`w32alias_paths.c`): the production Win32 file
service over VFS/FAT/cache and a fake block device, FAT32 with 4 KiB
clusters. 631 files are written as `~GLHnnnn.TMP` and renamed with `MoveFile`
(three in five `module-*.html`, one in five `node*.html`, one in five a plain
8.3 name). Directory sectors read by the renames:

| | sectors read by 631 MoveFile | directory passes per MoveFile | worst MoveFile | time of the renames (ASan host) |
| --- | --- | --- | --- | --- |
| before | 3,645,904 | 92.5 | 206.9 passes | 13.8 s |
| alias search only | 790,435 | 20.1 | 23.9 passes | 2.3 s |
| alias and free-slot search | 235,877 | 6.0 | 8.8 passes | 1.2 s |

The same program checks the names against an independent model of the
numeric-tail rule: every alias of the 631 files, `STATUS~1.TXT` to
`STATUS~9.TXT`, `STATU~10.TXT`, `STAT~100.TXT`, a freed tail taken again
(`STATU~42.TXT`), a preferred tail taken when free and passed over when held,
a basis that itself contains `~1`, an 8.3 name that is its own alias, a rename
in place that keeps its tail, and a folder that already holds 2,499 tails of
one basis with a gap at 2200, more than two windows (`LON~2200.TXT`, then
`LON~2501.TXT`; 925 and 1,190 directory passes before, 4.7 each after). All
of these name checks pass on the code before the change as well: only the
cost differs. `fsck.fat -n` is clean before and after.

`tests/host/test_accinst.py`: the generated start expressions match the two
captures' records and the Gentee spelling, do not match another program or a
name that merely contains the escaped one, and `record_path` equals the
kernel's `diag_path` (compiled from `diagnostics.c`) for every census entry.

`tests/host/test_acceptance.py`: the Wise sequence (a page, 700 s of a
progress window whose bar changes every poll, the final page) ends with the
final page confirmed within 8 s of its appearance and 8 presses on the
progress window; without `small_backoff` the same sequence reproduces the capture (40
presses on `Installing`, `presses used up`, the last focus record is the
final page). A second test checks that a window which answers is pressed at
`focus_stable` again.

`scripts/test/host_fs_tests.sh` on the changed tree: every FAT group passes,
including `directory-growth` (crash cuts at each growth stage, the path of
the changed `slots`), `ordered-write`, `fat-transactions`, `legacy-fat*` and
`w32alias`. Five groups fail, and fail the same way on the base `3c6ac4cf6`:
`fairness`, `scandiskboot`, `ntfs-write-paths` (`storage_setup` fails),
`throughput-dma` (`ata_amd_oracle` unresolved) and `policy-coverage`
(selector `0x6a`). Every VMM.ELF source that includes `fat.h` compiles with
the `scripts/build_kernel.py` flags (`-Wframe-larger-than=4096`). On i686,
`sizeof(struct fat_transaction)` is 3,208 bytes (3,080 before) and
`sizeof(struct fat_volume)` is 1,712 bytes (1,584 before).

Commands, exit codes and the before/after runs are in
`build/codex/instwin32-report.md`.

## Other observations in the captures (not changed)

* Wise, serial line 1068: `[desktop] foreground refused pid=12 window=7
  why=activate foreground=10 input=10 lock=0`. After Wise's splash window
  closed, the focus went to the logon Welcome window; the wizard, which
  presses on any application window that holds the focus, pressed Enter on
  Welcome (line 1042) before Wise showed its wizard window (line 1066). That
  made Welcome the process that received the last input, so the foreground
  rule refused the new window. A second Enter closed Welcome and the focus
  returned to the installer: two presses and about 18 host seconds, no
  failure. The refusal follows the documented rule; the stimulus is the
  harness's.
* Round 1 observation, superseded by the Round 2 decision above:
  Total Annihilation's setup returns 13 after Enter on its last dialog
  (`docs/validation/fx-inst-engines.md`: MFC returns the last pumped
  message's `wParam`, the key-up of `VK_RETURN`). The census accepts 0 and 13
  (`census.py` `EXIT_OK`); the acceptance case waits for exit code 0 and its
  `completed` step is a recorded known failure above the family's floor
  (`copied`). Unchanged here.

## QEMU runs for the lead

On a canonical build of the integrated tree (one QEMU at a time, the usual
scope caps):

1. `scripts/test/acceptance.sh --suite acc-installers --case acc-installer-vendor-ta`:
   expected `installer-start` (line `exe=D:\Total_Annihilation.exe`),
   `installer-ui`, the wizard's Enter on the licence and on the install
  dialog, files under the chosen directory (`copied`); Round 2 requires
  `installer-exit` to pass on normal exit code `0000000d`, with no
  known-failure annotation.
2. `scripts/test/acceptance.sh --suite acc-installers --case acc-installer-wise32`:
   expected a shorter copy phase (the `file-cost-window` records give
   `chain_steps` and `tx` to compare with 2.9 million and 299 s), presses on
   `Installing` 12, 12, 12, 24, 48, 96, 192 s apart, Enter on `Installation
   Completed!` and `[win32] exit pid=<inst> code=00000000 reason=normal`.
3. `--case acc-installer-gentee` (the other corrected start expression), then
   the whole suite, since `small_backoff` is on every wizard step.

## Remaining

* The guest result: none of the above has run on QEMU.
* 215 s of the Wise copy phase are 22,424 barriers, about ten per file: every
  metadata step of a create, write, time/attribute change and rename is made
  durable before the next. Windows 98 answers such calls from its
  write-behind cache (Resource Kit quotation above). This is the storage
  contract's choice. Round 2 leaves it unchanged; the owner's storage
  question remains outside this lane.
* A same-directory rename whose new name needs more long-name slots than the
  old one still falls back to the replace path (a second lookup and alias
  pass): six directory passes per `MoveFile` in the host run where three
  would do.
