# Files and DOS self-test corrections

Research checked on 2026-12-02 before implementation. This lane uses host
evidence; the hardware checks still require an integrated image.

The read-only Windows 98 Resource Kit, Appendix G (`wrkappg_1.htm`, lines
12–44), specifies Ctrl-drag for copy, Ctrl+Shift-drag for shortcuts,
Ctrl-double-click for a separate folder window and Shift-Close for parents.
Keep these operations and their file/lifecycle witnesses. A pointer must land
inside the actual item hit area, rather than a row's unused whitespace.

Primary sources and resulting implementation decisions:

- [Microsoft Shell drag and drop](https://learn.microsoft.com/en-us/windows/win32/shell/dragdrop)
  and [right-button drag](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/mmc/using-right-button-drag-and-drop):
  retain actual pointer delivery, modifier effects and the right-drop menu.
  Activate the owned test window before resolving its points; never send
  pointer input through a covering unrelated window.
- [Microsoft message queues](https://learn.microsoft.com/en-us/windows/win32/winmsg/about-messages-and-message-queues)
  and [WaitForInputIdle](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-waitforinputidle):
  observe a real first paint for every window, including subsequent windows
  on a V3 connection. A transport's first launch paint is not every window's
  first paint. Keep the existing quiet-period and responsiveness requirements.
- [Microsoft GetDiskFreeSpaceEx](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getdiskfreespaceexa)
  and [volume information](https://learn.microsoft.com/en-us/windows/win32/fileio/obtaining-volume-information):
  fixed-drive capacity/free space come with the first Computer rows.
  The fx-u13stfiles review below supersedes the earlier claim that querying a
  mounted ISO was cache-only: optical details and icons are discovered after
  cold first navigation and reused from a generation-matched resident cache
  for subsequent windows. Navigation never warms optical icons or queries
  optical space. A cold fixed-drive custom icon is completed on the worker.
  Resource Kit chapter 10 (`wrkc10_9.htm`, lines 289–293) distinguishes the
  extended space API from the older 2 GiB-limited API; retain 64-bit totals.
- [Microsoft folder picker](https://learn.microsoft.com/en-us/windows/win32/shell/folder-id):
  honor the caller's initial selection. The initial path was compared with
  enumerated names using case-sensitive comparisons despite FAT's case-insensitive
  lookup. A host replay of Copy To with a differently cased current path
  reproduces a copy into the wrong folder. Match initial path components
  case-insensitively and retain the tree-based Copy To/Move To recipes.
  [Microsoft naming rules](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file)
  and Resource Kit chapter 10 (`wrkc10_7.htm`) support that case policy.
- [Microsoft WinExec](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-winexec):
  executable and arguments are distinct launch inputs. Files' headless ZIP
  command must accept the desktop transport option without treating it as
  an archive or starting a GUI. ZIP tests explicitly choose the built-in
  compressed-folder namespace; a user's archive association remains valid.
- Resource Kit chapter 25 and [FreeCOM's command loop](https://github.com/FDOS/freecom/blob/master/shell/command.c)
  describe the DOS shell's command/prompt boundary. This is a Windows 98 DOS
  session model, not NTVDM.
  An observed EXEC that blocks for its first key has started even when its
  parent shell does not announce prompt state. The silent-shell unknown-command
  failure remains applicable at shell level.

The durable review findings, checks and integration limits are recorded below;
`build/codex/u13stfiles-report.md` contains the expanded command transcript.


## Review corrections (fx-u13stfiles)

Research rechecked on 2026-12-02 before implementation. `MEDIA_GET_SPACE`
currently calls `vfs_ro_check_locked` twice for read-only volumes; optical
checks can issue TEST UNIT READY. The GetDiskFreeSpaceEx contract above
specifies values, not cache-only execution. Keep optical queries and AutoRun
extraction in media discovery; first navigation consumes generation-matched
resident cache entries, with unknown optical details deferred on a cold cache.
Fixed disks retain their first-frame counters. Never wait for optical discovery
to publish a local folder.

[Microsoft SHBrowseForFolder](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shbrowseforfoldera)
distinguishes namespace aliases from physical folder paths. Resource Kit
`wrkc10_7.htm:92` also explicitly documents case-insensitive path APIs.
The original Copy To trace **does** record Confirm File Replace after the
picker closes. Replay the actual `/Documents/SelfTest/AreaTest` scratch tree
and its lookup-only namespace ancestors; the earlier mixed-case test alone
cannot establish the trial diagnosis. Retain the case fix and all file witnesses.

The Resource Kit Appendix G and Microsoft Shell drag/drop references above
require held modifiers and ordinary pointer routing. Behavioral coverage must
execute the production self-test pointer preparation with an overlapping
AutoPlay window, including a held drag and the covered-coordinate refusal.


Implementation and behavioral witnesses:

- First navigation skips physical optical space queries and uses only
  generation-matched counters discovered by resident Files media workers.
  Optical row icons use a cache-only accessor; an empty/cold/stale optical
  cache remains provisional until discovery. No kernel/media ABI is changed.
- `du_file_icon_warm_wait` joins queued/running extraction on a worker,
  checks cancellation on bounded condition waits, and verifies all requested
  sizes before returning complete. The cache-only lookup cannot queue work.
- Copy To/Move To include verified lookup-only initial ancestors in their
  local folder adapter. This supplements the retained case-insensitive
  picker fix. The replay uses `/Documents/SelfTest/AreaTest`, golf/hotel/sub,
  the actual Right, wait, type, Tab, Tab, Enter sequence, and exact byte and
  source-preservation/removal witnesses. The pre-correction adapter control
  runs that recipe twice: the first misplaced copy survives outside scratch;
  the second asks Confirm File Replace. This explains the failure mechanism;
  the preceding upd13 trial completed a 64-byte copy without errors but
  failed the same destination witness, whereas upd13b reached the replacement
  prompt. The historical traces record these outcomes, not the selected path, so
  attributing a particular physical destination on the trial remains inference.
- The pointer-preparation functions are included unchanged in the driver
  and a host replay of the real desktop request handlers. The replay covers
  AutoPlay obscuring the source, raising a covered but focused target,
  Ctrl+Shift retention, no activation during a held drag, and refusal of a
  subsequently covered drop. AutoPlay remains open.

The lead owns the Italian diary/index entry for package integration. No diary
file is edited by this implementation lane. Host evidence is not hardware,
QEMU, H1 or LeakSanitizer evidence; the sandbox explicitly disables leak
checking and skips the blocked i386 adapter. The lead must repeat the named
checks outside the sandbox with leak checking and i386 execution enabled.

The combined media rerun exposed a stale AutoPlay harness coordinate: lead
commit `c28a97835` already compresses the action rows, while `select_action`
still treated the action enum as its visible row. Update that test helper
to count only actions present on the fixture medium; retain the production
click and the strict selected-action assertion. AutoPlay product code is
unchanged by this lane.


### Final host verification

Commands ran sequentially at nice level 19, with the explicit sandbox
`ASAN_OPTIONS=detect_leaks=0` exception and `CIUKI_SKIP_I386=1`.
The media suite additionally selected the existing read-only SDK with
`CIUKI_TEST_SDK=/home/peronslayer/Desktop/CiukiOS/build/tools/ciuki-sdk`.

| Command (after the environment and `nice -n 19`) | Exit and evidence |
| --- | --- |
| `bash scripts/test/host_kernel_tests.sh --stfiles` | 0; 83 tests, one expected blocked i386/Watcom pin skip. Includes gated optical access, resident cache reuse, gated/cancelled extraction, persistent-generation refresh, actual scratch Copy To/Move To, the replacement control, real pointer preparation, DOS wait, V3 first paint, geometry and common dialogs. |
| `bash scripts/test/host_kernel_tests.sh --abi` | 0; 5,238 target/native contracts, 128 distinct devctl commands and 131 distinct desktop opcodes. New public function signatures checked; full i686 oracle compiled. The i386 probe is blocked (status -31); runtime evidence uses the native/target-JSON fallback. |
| `bash scripts/test/host_kernel_tests.sh --isomount` | 0; all 6 tests pass without skips: Files/native/Win32 media provider, nine target kernel units, native i686 Files/Terminal entry points, Terminal disk/IMGMOUNT and AutoPlay. |
| `python3 -B -m unittest tests.host.desktop.test_deskui.DeskuiTests.test_files_properties tests.host.desktop.test_deskui.DeskuiTests.test_files_launch_transport tests.host.desktop.test_iconcache` | 0; 4 tests, one optional old-tree baseline-comparison skip. Current Properties/transport and all current icon-cache cases pass. |
| `python3 -B -m unittest tests.host.desktop.test_desktop.DesktopTests.test_shell_launcher` | 0; full launcher, integrated Properties/Find Target, production pointer preparation and window observation pass. |
| `python3 scripts/gen_api_reference.py` / `python3 scripts/gen_api_reference.py --check` | 0; public DeskUI additions regenerated and checked. No ABI records/constants changed. |
| `bash -n scripts/test/host_kernel_tests.sh` / `git diff --check` | 0. |

Initial failures were in new/old host adapters: the synthetic driver missed
its handshake, the optical gate test accidentally called the synchronous
setup alias, and AutoPlay's old helper used an enum as a visible row. Each
was corrected and the affected full suite rerun green. Self-test file/effect
and lifecycle witnesses, pointer coverage and performance thresholds remain
strict. The cold optical first-frame expectation now follows the cache-only
policy: optical counters/pixels are required after discovery, and discovered
counters on the next resident window's first listing.

The final performance replay reports zero functional failures, with remaining
nonfatal cost-model gaps: first Computer rows 115.6 ms versus 100 ms and
4,000-row revisits up to 29.3 ms versus 16.7 ms, plus smaller movement/sort
and type-ahead overruns. These do not establish hardware latency.

Before integration the lead reruns the same commands with LeakSanitizer where
the harness supports it, removes `CIUKI_SKIP_I386=1`, and runs
`ASAN_OPTIONS=detect_leaks=1 nice -n 19 python3 -B -m unittest tests.host.win32.test_loader`
for the blocked H1 gate. The lead also owns the package diary/index entry,
canonical build and permitted acceptance/hardware validation. No QEMU or
image build is claimed here. No implementation decision remains open.
