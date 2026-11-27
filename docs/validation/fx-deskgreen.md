# fx-deskgreen: desktop frames, Shut Down access keys, app-case replays, native layout census

Host-only evidence on the integration head `wt/beta-img53L` (a1bd5f75e); no QEMU,
no image. Every differing frame was rendered at the revision that recorded its
pin (the render reproduced the pinned SHA-256 exactly), compared with the
current render, and viewed side by side. Paired review copies:
`build/codex/fx-deskgreen-frames/*-side.png` (left: pinned, right: current).

## Shut Down dialog: Hibernate key (product defect)

Cause: three lanes combined. fx-bc-pwst (e872e0dbd) added `&Hibernate` (H);
fx-w98func2 (a6a53b6d5) rebuilt the dialog on the shared form widgets with an
`&Help` button (H); fx-w98audit (e8200fdc8) made a mnemonic shared by several
controls only move the focus. H therefore toggled the focus between Hibernate
and Help and never selected Hibernate; `test_power_policy` (key 0x23) failed.

Microsoft's [dialog box keyboard interface](https://learn.microsoft.com/en-us/windows/win32/dlgbox/dlgbox-programming-considerations#mnemonics)
recommends unique mnemonics and sends `BM_CLICK` to a button "if ... there is
no other control in the dialog box having the same mnemonic": the toolkit rule
is correct, the dialog's labels were not.

Fix (product): Hibernate is `H&ibernate` (I); the Italian label `S&ospensione`
is unchanged. The defect class is "an access key repeated inside one dialog";
the catalogue check (`scripts/l10n.py`, `ACCEL_GROUP`) only saw the dialog's
`dialog:shutdown` context, so the buttons now use it too
(`C_("dialog:shutdown","OK"/"Cancel"/"&Help")`) and the Italian check covers the
whole dialog. The Shut Down form is the shell's only `du_form_dialog`.

Regression tests: `desktop_test.c` `test_power_policy` presses I and asserts
that every shown control of the open dialog has its own access key (fails on
the old label at line 1812); `tests/host/l10n/test_desktop_lane.py` checks the
eight labels of the context in English and Italian.

Not changed here (reported to the lead): the same English-side check over every
`dialog:`/`menu:` context finds 38 collisions in other domains (for example
`dialog:print` `&From:`/`Print to &file`, `dialog:page setup` `&Port:`/`&Portrait`).
Several are alternates never shown together; each needs its own Windows 98
dialog research and frame review.

## App-case replays (test harness defect)

Cause: fx-tgtray3 (2c1f4dee4) makes libdeskui keep a duplicate of each owned
window surface for its queued CREATE: `fcntl(surface, F_DUPFD_CLOEXEC, 0)`. The
kernel serves it (`src/kernel/proc/fdtable.c` `file_fcntl`, `src/kernel/proc/surface.c`
`desktop_dup`); the replay's virtual kernel `rp_fcntl` answered EINVAL. Every
pop-up and owned dialog of Files, CiukNote and Task Manager failed
(`[deskui] pop-up window failed: Invalid argument`), the toolkit fell back in-window
and the scripted keys no longer did what they do on the guest (CiukNote typed
nothing and quit, Files exited 1, Task Manager quit after New Task).

Fix (harness): `rp_fcntl` implements `F_DUPFD`/`F_DUPFD_CLOEXEC` as the kernel's
`file_dup` does (lowest free number >= arg, shared object, only the CLOEXEC bit
new; [POSIX fcntl](https://pubs.opengroup.org/onlinepubs/9799919799/functions/fcntl.html)).
Regression: `AppCaseReplayTests.replay` fails on any `[deskui] ... window failed:`
line, so a virtual-kernel gap is named instead of surfacing as a lost checkpoint.

Open product finding: with owned windows refused, the in-window fallback did not
work (no visible New Task dialog, Enter quit Task Manager; CiukNote lost typed
text). Reproduction: remove the two `F_DUPFD` cases from `rp_fcntl` and run
`app_replay --case tasks --trace --shots DIR`. It only matters when the desktop
refuses an owned window (EMFILE/ENOMEM); it needs its own directive.

## Control Panel and interaction frames

| Frame | Verdict | Responsible commit |
| --- | --- | --- |
| control-thumbnail-1, -2, -3 | golden re-recorded: breadcrumb `Display`, the eight `Pattern:` rows left the Picture list (taller scroll thumb), Pattern control disabled for a Fill picture | 3fd690550 fx-cpia3 |
| control-adapter-unavailable, control-adapter-unknown, control-appearance, control-display-confirm, control-display-modes, control-screen-saver, control-settings-adapter | golden re-recorded: only the breadcrumb changes (`Display Properties` -> `Display`, 58x12 px at 256,376) | 3fd690550 fx-cpia3 |
| double-title, maximize-outline | golden re-recorded: the bar's bottom row (y=31) no longer carries the maximized window's shadow; the bar stacks above ordinary windows | 6dbd1d779 fx-orbz |

Bisection: the thumbnails render the old pins at e4702cc03 and the new ones at
3fd690550; the interaction frames the old pins at 90e8d70af and the new ones
at 6dbd1d779; HEAD renders equal those. The changes are documented decisions:
`docs/design/control-panel-taxonomy.md` "Category and title audit (fx-cpia3)"
(breadcrumb uses Display; only the Pattern combo selects patterns, enabled for
no wallpaper or Center) and `docs/validation/fx-orbz.md`
([ABN_FULLSCREENAPP](https://learn.microsoft.com/en-us/windows/win32/shell/abn-fullscreenapp):
the appbar drops below full-screen applications only).

`control_modes_test.c` still selected Picture row 8 expecting `pattern:0` in a
16-row list. It now asserts the 8-row list and chooses the pattern in the
Pattern control (`wallpaper=none`, `wallpaper_pattern=bricks`), as fx-cpia3
specifies.

Viewed and unchanged (same pixels as the pinned frames, recorded earlier as
reviewed): the Scheme list of `control-appearance` and the Picture list of the
thumbnails show a partially visible last row, as Windows list views do.

## Native layout census

`scripts/native_layout_inventory.py --check-classes` reported 320 unclassified
and 102 stale entries. The stale occurrences were removed (106 lines with the catalogue references
this lane changed: retired
`savage2d.c`/`supersavage_*`/`s3savage_register.c`, edited lines). Every new hit
was reviewed against its file (scratch reviewer, not committed): 273 reference
(desktop/command vocabulary, translations, test runners, generated X.Org VBE
code), 21 move, 23 view, 7 retain. Path-bearing decisions:

- Soundfont paths in the image builder, CD catalogue and Setup map: move SYSTEM;
  `desktop.cfg` readers (Setup, image builder): move SETTINGS; S3 Savage attempt
  files (owner.c, register.c): move SETTINGS, as the retired savage2d.c lines.
- Update restart classes (`make_update.py restart_path`, kernel
  `update_restart_path`, `update_in_place`, `VMM.ELF` checks on both spellings):
  view, with the kernel resolver reason for kernel code.
- FAT resizer (fx-resizeowner): OWNER store roots move SECURITY (as
  `owner_layout_roots.c`); the layout journal `/System/Update/NLAY` and the
  unified DOS base/stamp are pinned physical records: retain UPDATE / retain DOS.
- `make_update.py` reads the sealed `NATIVE.LAY` marker: retain UPDATE.

Existing fingerprints keep their action, folders and reason. Result: zero
unclassified, zero stale; move 2682, reference 12522, retain 314, view 975.

## test_appearance

`test_i686_glyph_code_has_no_wide_division` passes with
`CIUKI_SDK=/home/peronslayer/Desktop/CiukiOS-wt-beta-img53L/build/tools/ciuki-sdk`
(this worktree has no SDK build); no code change.
