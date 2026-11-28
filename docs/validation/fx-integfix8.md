# fx-integfix8 desktop integration

Research checked on 2026-11-27 before implementation. Directive:
`docs/directives/fx-integfix8.md`. Host evidence only; the execution record is
`build/codex/integfix8-report.md`.

## Sources and decisions

- [Microsoft mouse_event](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-mouse_event)
  distinguishes relative mouse counts, which undergo pointer acceleration,
  from absolute positions, which do not. [SystemParametersInfo](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfoa)
  exposes the threshold/acceleration tuple separately from pointer speed.
  Commit `9b8ce3a38` (fx-mouseaccel) intentionally added that transform.
  Geometry fixtures that name a pixel destination must send pixel motion;
  they must not reinterpret the destination difference as hardware counts.
  Keep the relative-input acceleration implementation and its own tests.
  The Start-orb fixture has the same pixel-helper defect, hidden on the
  baseline by catalog validation. The first complete verification after the
  catalog repair reached its clock-hover assertion at `start_orb_test.c:362`.
  Correct that helper too, keeping the hover and existing raster goldens.
  The automated desktop gate's existing PS/2 and USB scripts describe pixel
  distances at neutral speed. Give that runtime-only test session an explicit
  acceleration level of zero, before publishing its pointer settings. Apply
  this in the shared shell setup so the host replay and guest gate use the
  same profile. Normal sessions retain the Windows defaults (6, 10, 1, speed
  10); raw event order, packet boundaries, timing models and success criteria
  remain exercised. Add a regression that contrasts normal and gate motion.
  `desktop.c:main` accepts `--gate` only with `--test=crash-isolation`;
  the only production assignments to `sh.gate` copy that test flag during
  shell startup. Ordinary logon uses the separate `sh.user_gate` field.
- [Microsoft dialog-box ownership](https://learn.microsoft.com/en-us/windows/win32/dlgbox/about-dialog-boxes)
  says a modal dialog disables its owner and restores it on completion.
  Preserve the existing owned-dialog focus, alert and input-exclusion checks;
  first ensure their clicks actually reach the owner.
- [Microsoft property sheets](https://learn.microsoft.com/en-us/windows/win32/controls/property-sheets)
  treats page indices as indices of pages actually added to a sheet. Commit
  `fde8a559e` (fx-voodoo12), generalized by `b8e4e4459` (fx-integfix6),
  introduced an optional board page, not another universal Display page.
  Fixtures without a board must explicitly enumerate their standard pages.
- [Microsoft KB285193](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/285/193.HTM)
  documents selecting a system icon and using Change Icon. Commit
  `0315431de` (fx-cxdeskicons) intentionally replaced the two old picture
  combos with a system-icon selector and a Change Icon dialog. Exercise that
  UI, including its actual choices and resulting settings. Its separate
  visibility controls are the documented CiukiOS extension, not a claim of
  stock Windows 98 UI equivalence (see `fx-cxdeskicons.md`).
- [Microsoft WM_QUERYENDSESSION](https://learn.microsoft.com/en-us/windows/win32/shutdown/wm-queryendsession)
  specifies that a refusal cancels session end. Keep fx-endsession's query,
  refusal and completion regressions, including hidden windows and prompts.
- The integration also includes fx-netgaps (`46969c12a`, `442ad515a`), which
  added marked strings without updating the control, logon and netsurf
  catalogs. Follow the existing localization contract: extract those domains,
  preserve existing translations, translate new entries and run catalog checks.
  English source strings and the localization validator remain authoritative.
  [GNU gettext's catalog update workflow](https://www.gnu.org/software/gettext/manual/html_node/Updating.html)
  likewise synchronizes marked messages while retaining translations.
- The independent FAT license-copy fixture must generate Mail's real Unicode
  notice, just as it already generates FreeType/TinyGL notices. The notice was
  added in `436b063d7` (fx-mail round 3); relying on a previous target build
  breaks a fresh worktree. Use `apps/mail/parserutils.py:tables()` on the
  hash-pinned [NetSurf 3.11 source release](https://www.netsurf-browser.org/downloads/source/)
  in the fixture's temporary directory. Keep the complete production license
  payload list and verify every payload's size/hash through the FAT copier.
  No target build or replacement notice is needed.

The owner's read-only Windows 98 Resource Kit was consulted at
`/home/peronslayer/Desktop/CiukiOS/build/rskt`: `wrkc05_4.htm:479–509`
(mouse registry settings and Mouse Control Panel), `wrkc24_3.htm:181–201`
(Display Properties), and `wrkc24_4.htm:330–335` (pointer speed). These
support the settings/UI boundary; they do not establish an exact nondefault
sensitivity curve. No kit contents are copied or redistributed.

## Frame review

The focused Control Panel run preserved every other existing frame pin.
`control-effects` now shows the five visibility checkboxes, one system-icon
selector, Change Icon and Restore Default from fx-cxdeskicons. Visually checked
the complete 560x436 render: controls, group borders, breadcrumb and buttons
fit without overlap or clipped text. Its XRGB SHA-256 is
`af0038e5c05757362bd527107b841bb7a02a0d081351f41842c7ad3476ca9aa9`.
Only that reviewed pin is updated; the run also exercised both icon choices
through the actual dialog. English UI source text is unchanged.

The Start-orb suite passes after its pixel helper repair with every existing
English/Italian frame hash unchanged. Its hover, layering, damage and geometry
assertions are preserved; no Start-orb golden was re-recorded.

## Host verification

The final `ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B -m unittest -v
tests.host.desktop.test_desktop` run reports 45 tests, OK (skipped=3), in
1312.434 seconds. The three pre-existing skips require target desktop build
artifacts, which this directive forbids building. Both owned-dialog cases,
the focused Control Panel/real-license copier cases, the full native model,
interaction goldens, Start-orb goldens, pointer acceleration and server
end-session regressions also pass. The complete launcher fixture and every
replay model pass in the full run; the slow-USB negative control is retained.

This is host evidence only, with LeakSanitizer disabled as instructed for
the sandbox. No H1, QEMU, systemd scope or canonical image build was run.
Exact commands, intermediate failures, results and required lead reruns are
in `build/codex/integfix8-report.md`. No public ABI/SDK header changed, no
third-party code was vendored and no panic path was added.
