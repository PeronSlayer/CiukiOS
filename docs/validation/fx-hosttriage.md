# fx-hosttriage: host discover failures on the img42 integration head

Directive: fx-hosttriage (lead: Claude), worktree `wt/fx-hosttriage` at
`fb9dd4c1a` (frozen img42 integration head). Host tests only, each alone with
`nice -n 19`; no QEMU, no image build, no commit. Input: the 39 failure lines
of the full `python3 -m unittest discover -s tests/host -t .` run on
`wt/beta-img34it` (35 distinct test ids). Dates checked with `date`: started
2026-11-12 15:35 CET, interrupted 16:20 by the host filesystem going
read-only, resumed 22:55.

Classes: (a) environment or overlap, passes alone; (b) stale expectation after
merged features; (c) product defect.

## Method

Each failing id was rerun alone. Where the cause was not evident, the
first-parent history of `wt/beta-img34it` was bisected with `git archive`
exports of single commits into `build/bisect/` (removed afterwards) and the
unchanged test run on each export.

## Decisions and sources

- **Mail and News / Telnet launcher catalogue (c).** fx-bc-net7 added
  `mail` and `telnet` to `build_desktop.ACCESSORIES` and `/Programs`, and to
  the Start menu table of `shell.c`, but not to `apps/desktop/catalog.h`.
  `apps/control/programs.c` `system_path()` treats a `/Programs` entry as a
  system component only when it is in its `names[]` list or in the catalogue,
  so Add/Remove Programs listed both as removable user programs (an uninstall
  would delete system binaries). The audit of every `/Programs/<name>` the
  image recipes install found one more instance of the class, `diskmaint`
  (fx-bc Maintenance Wizard worker, no launcher entry). Fix: catalogue rows for
  `mail` and `telnet` (no file types, so Open With is unchanged; labels in
  `l10n_shared.inc`, Italian "Posta e notizie" already in the catalog and
  "Telnet", the Windows 98 Italian program name), `diskmaint` in
  `programs.c` `names[]`; `assets/icons/inventory.json` regenerated with
  `system_icons.py --prepare` (two catalogue rows, store unchanged). A new test,
  `test_image_programs_are_system_components`, fails on the old code. Windows 98 keeps Outlook Express and Telnet out of
  the Install/Uninstall list; they are Windows Setup components.
- **TCC SDK headers (c).** `apps/tcc/build_tcc.py` copied `protocol.h`,
  `theme.h`, `appearance.h` and `font_codes.h` into the on-image SDK, but
  `appearance.h` includes `classic_schemes_data.h` since fx-hicontrast round 2
  (`ca7c05a2b`, 2026-10-29). Every program that includes `deskui.h` (the
  HelloWindow sample) failed to compile with the shipped TinyCC SDK. Fix: copy
  the header; a new host test computes the quoted-include closure of
  `deskui.h` and fails on the old recipe.
- **notepad16 trace pin (b).** The Win16 call trace lost one
  `USER.107 DefWindowProc` after fx-bc-w32q rounds 5 and 6. Message logs of
  the two trees: ShowWindow now sends WM_NCPAINT where it sent
  WM_GETMINMAXINFO, and the child EDIT growing from an empty rectangle no
  longer makes the parent erase again. Wine 10.0
  `dlls/user32/tests/msg.c` `WmShowOverlappedSeq` (ShowWindow(SW_SHOW) of a
  not visible overlapped window, recorded from Windows) has WM_NCPAINT before
  the erase and no WM_GETMINMAXINFO
  (https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/user32/tests/msg.c).
  Correct behaviour, so the pin follows the fx-bc-w16c round 2 rule and is
  repinned to `1635903a`.
- **Win16 app tests and the USER state directory (b).** `user32_test.c`
  makes its server state with a relative `mkdtemp` under
  `build/host/win32/user32`; `test_user32.run_fixture` creates that directory,
  the Win16 app tests did not, so on a clean `build/host` (win16 is discovered
  before win32) all eight failed. The tests now create it.
- **DOS window direct presentation replay (b).** Since fx-bc-w32q round 4
  (`f53dc57eb`, `client.c adopt_surface`) only a window whose client is
  already marked `dosbox` keeps its surface descriptor for direct
  presentation; production marks a launched DOS box in `desktop.c
  launch_bind` before its window exists. The replay set the flag after
  creating the window. It now sets it first. Other desktop fixtures that set
  `dosbox` after creation (`t23_cpu_model_test.c`, `desktop_test.c`) still
  pass but no longer exercise direct presentation; noted for the lead.
- **WSH reference-host test (b).** Two fixture defects from fx-bc-net7
  round 2: the second run (through a `.wsh` file) found the `.url` the first
  run saved, so "new URL shortcut" failed; and `wsh_fixture.vbs` used `url`
  without `Dim` under `Option Explicit` (Wine's VBScript reports "Call
  failed"). The test deletes the `.url` between runs; the variable is declared.
- **l10n lint (b).** Two technical literals are marked `l10n-ignore`, the
  repository convention: the dial-string character set in
  `serial_model.c` and an HTML-entity line in `mime.c` whose `'"'` character
  literal the lint lexer reads as a string start. Comments only.
- **Credits (b).** `third_party/dosfsck`, `ffmpeg`, `pl_mpeg` and `tiff`
  (fx-bc-cp, fx-bc-mm, fx-bc-ax) had no credits rows; the reused Wine PEs are
  22 since fx-bc-oleoop (`actxprxy.dll`). Rows added to `docs/credits.md` and
  `apps/desktop/credits.inc`, with version pins checked by the test; About
  frames re-recorded after inspection. `config/release-policy.json` still says
  "twenty-one": the release policy is the owner's decision and is unchanged.
- Other stale expectations: codec catalogue count (+1, G.711 built-in ACM
  driver of fx-bc-ax9), viewer harness source lists (`viewer_wang.c`,
  fx-bc-ax9), provenance and payload sets (`welcome`, `update`, fx-bc-ux1;
  Duke Nukem 3D licences, fx-duke-t23), Control Panel goldens
  (`control-internet`, fx-bc-nw5 buttons; `control-regional`, fx-l10n
  Display language row), extracted-source harnesses (`focus_budget`,
  fx-dossched; `storage_boot_services_service`, fx-diskmgmt2;
  `storage_system_volume_settle`, `c44737dda`), the Start button colour check
  (fx-t31 ui C2 pill), the PE replay's kernel32 stub for
  `GetUserDefaultUILanguage` (fx-l10n).
- **DirectSound COM activation (c, open).** `test_real_pe_com_activation` exits 69
  (`dsound_com.h` line 69, Initialize on the simulated device) once the pinned upper PE cache is
  present; without the cache it skips. Same at `4f43ca9ae`; fx-bc-w32q recorded it as
  pre-existing. Not fixed here.
- Viewer harness in `test_music.py` also writes the Wang fixture (`wang_fixtures.write`), as
  `test_accessories.py` does since fx-bc-ax9.
- DOS title recipe tests (`test_acc23_inputs`, `test_dos_games20`,
  `test_dos_calibrate`) are reported to the lead unchanged.
