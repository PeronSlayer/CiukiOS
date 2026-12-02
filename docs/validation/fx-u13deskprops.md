# fx-u13deskprops — Properties ownership and long Find Target requests

This completes the fx-deskprops review on the integrated upd13c source.
Research and decisions are in [file-properties.md](../design/file-properties.md#fx-u13deskprops-asynchronous-ownership-and-fallback).

| Review finding | Change and regression |
| --- | --- |
| Late launch failure replaces the sheet/draft | Production `on_message` routes the saved Find Target serial to its saved sheet. The Properties regression sends parsed delayed success and failure replies, advances the ordinary launch serial with another launch, checks draft restoration, ignores cancelled/replaced sheets, and keeps context owners until acceptance. |
| Failed owned window leaves an invisible process | Standalone dialog-only rendering suppresses browser content. Real `libdeskui/client.c` window glue restores visibility on allocation failure and `DESK_CLOSED` refusal. Creation failure no longer fabricates a live owned number zero that would close the main owner. The regression checks visibility, task visibility, retained dialog identity, blank browser background and dismissal. |
| Child dialog discards lookup result | Both worker and launch completions wait while their sheet is stacked. The Properties regression completes Find Target beneath Change Icon, checks no premature launch, closes the child and verifies immediate completion without a further worker wake. Owned alert children that consume their close event resume on the existing regular UI timer. |
| Sender rejects targets over 151 bytes | Files sends ordered `DESK_FOLDER_SELECT` chunks. The Properties fixture creates an existing target longer than 151 bytes and presses the actual button. The launcher regression replays those emitted messages through real desktop dispatch, checks complete resident selection arguments and the matching reply, and refuses foreign/Task Manager clients. |
| Worker and catalog integration | SCAN_IMAGE_MOUNT and SCAN_FIND_TARGET branches and callbacks are retained. The existing short-selection authorization and unrelated authorization branches are unchanged. Existing Italian Find Target messages, image-mount additions and US-spelling updates are preserved. |

The image-mount group also exposed a stale AutoPlay fixture after lead commit `c28a97835` removed empty action rows. The fixture now clicks the offered row, including a disabled offered AutoRun action. No AutoPlay production code changed.

## Host evidence

Passing evidence:

* Properties and parsed delayed replies, long sender, draft and stacked-child regressions; transport; actual desktop dispatch/resident launcher; taskbar and folder/rename pinned frames.
* Real window glue with an editable sheet: allocation failure and desktop refusal, long title, nested error and draft restoration, root-browser suppression and dismissal.
* Image-mount kernel/controller and native i686 entry-point compilation; Terminal disk/IMGMOUNT and corrected AutoPlay fixture.
* Files self-test group: 81 tests, one explicit sandbox i386/Watcom witness skip. Includes keys, first-paint witnesses, explorer performance, geometry and common dialogs.
* ABI section: 5,238 target/native contract checks, complete i686 oracle compilation, devctl uniqueness and 132 desktop opcodes. The sandbox rejected the -m32 runtime probe; the supported native/target-JSON fallback passed.
* Toolkit/frame and modifier regressions, console and system-tools suites; all 10,777 catalog strings complete; API reference regenerated and checked; diff whitespace check.

The additional nested-dialog suite passes all behavior/memory assertions and five of six image pins. Its `nestdlg-progress-prompt.xrgb` expected hash is stale relative to both the pre-lane and current renderers: both produce `97858ab188c28a9948cf6d48d01ed274770ecdc9eff99cb1ddb010291d499368`. All six frames are byte-identical between those renderers. The existing pin is left unchanged for lead review; this is a supplemental baseline gap, not a lane-induced visual difference.

The exact commands, exit codes, development failures and outside-sandbox reruns
are recorded in `build/codex/u13deskprops-report.md`. Leak detection was disabled
only under the owner's explicit sandbox exception; these runs provide no
LeakSanitizer evidence. H1 gates were not run.

## Lead trial checks

* DP-1/DP-2: Desktop file/folder/shortcut/drive, Documents and Recycle Bin Properties through context menu, Alt+Enter and Alt+double-click show only their sheet; dismissing the final sheet/error ends its standalone owner. My Computer Properties still opens System.
* DP-3: Find Target from Desktop, Start and an existing folder opens the target's parent with the object selected. Include a target above 151 bytes, spaces, a folder, another drive and a private DOS target.
* DP-4: Delay the launch reply, reject it, open Change Icon during lookup or while a reply is pending, and cancel/replace the sheet. Errors remain owned and preserve drafts; temporary context sheets close only on acceptance; cancelled sheets do not open late targets.
* DP-5: Force owned-dialog allocation failure and desktop refusal. The embedded sheet remains visible and usable without browser controls; Cancel closes the standalone owner. Repeat with an error child.
* DP-6/DP-7: Open/Explore, My Computer/Recycle Bin browsing, Find, repeated Properties/Find Target, resident reuse/restart and image mounting retain their existing behavior.

No QEMU, image or hardware qualification is claimed. Exact Windows 98 missing-target wording remains unverified. The lead supplies the package's indexed Italian diary entry and performs integration/qualification.
