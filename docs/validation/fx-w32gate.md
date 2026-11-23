# fx-w32gate: W32-3 gate measurement

Date checked with `date` before writing: 2026-11-23. Directive:
`docs/directives/fx-w32gate.md`, base `0d88a0c8fc1f3ea7d93097a5f5793f8c3ede1b26`,
worktree `wt/w32gate`. Host work only.

## Current evidence

The core built with `nice -n 19 python3 -B scripts/win32/builtins.py`.
`nice -n 19 python3 -B scripts/win32/wine_upper.py cached-build --keep-intermediates`
rebuilt all 32 upper DLLs and reproduced the recorded PE hashes, including the
recorded programs and type libraries. No Wine recipe, patch or test changed.
`nice -n 19 python3 -B scripts/win32/wine_upper.py conformance-build build/win32/upper`
built the upstream test programs.

The strict gate command was:

```sh
CIUKI_SDK=/home/peronslayer/Desktop/CiukiOS-wt-beta-img53L/build/tools/ciuki-sdk \
  nice -n 19 python3 -B -m unittest -v tests.host.win32.wine.test_w32a_controls
```

The PE test was **unavailable**: the host kills the i386 H1 adapter's
`sandbox-check` with SIGSYS before PE startup. This is the explicit preflight
skip in `tests/host/win32/wine/test_wine_upper.py` `require_h1_sandbox`, not a
failure in a DLL and not a passing gate. None of the 31 units ran; current
per-unit test/failure counts cannot be reported. The confinement filter and
the gate's recorded exclusions remain unchanged. A direct invocation of the
same preflight returned `-31` (SIGSYS), with empty stdout and stderr.

The last completed strict run is historical evidence on another source state:
[fx-w32gate8](fx-w32gate8.md), 2026-11-12, 31/31 units, 224,887 tests, 79 raw
failures covered by the recorded exclusions. It does not qualify this tree.
The older 109/67 unexpected-failure counts are superseded historical results.

The three W32-3 inventory rows are reconciled into one `partial` row, with this
measurement limitation explicit. A current failure list and any resulting
USER/GDI/KERNEL/shell fixes require the unchanged strict gate on a host that
can start the confined i386 H1 adapter. No speculative production change is
justified by this preflight failure.

The production-loader H0 check passed: all 31 reused DLLs bind against this
tree's core, each with nonzero and equal attach/detach observations and
released resources. Its current evidence is in
`build/win32/upper/h0-load.{txt,json}`. This does not execute the Wine UI
units and cannot replace the missing H1 measurement.

The native dialogs suite ran 41 checks: 40 passed; `test_syscolor_scheme_frames`
errored when its sanitized `syscolor-dump` helper exited with LeakSanitizer's
fatal ptrace restriction. Running that helper directly reproduced the same
diagnostic. Leak detection was not disabled. This error prevents calling the
whole dialogs suite green; it is separate from the H1 startup blocker.

The USER32 suite ran six checks: four passed; the desktop layout producer
and rectangular icon parser printed their behavioral PASS markers, then
failed with the same fatal LeakSanitizer ptrace diagnostic. GDI32 passed all
31 checks. The Wine frame test skipped all four schemes at the H1 preflight,
then failed its aggregate assertion because no frames had been produced
(`0 != 8`); no rendering mismatch was measured. None of these host failures
was hidden by a test, golden, exclusion or sanitizer-setting change.

The full kernel-loader suite passed its 22 available checks (23 run, one
skip for an absent or stale complete Help/acceptance payload). This includes
the 137-case corpus, image-cache parity, production builtin store and
shipped-program import closure, dialog resources, process/loader races,
upper/GL result-page ownership, DirectSetup store measurements and Win16
host launch. No OS image was built or run.

## Primary-source check

- Windows 98 Resource Kit, chapter 28, **User Interface**,
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc28_9.htm` (read-only): the
  shell supplies common dialogs, tree views and list views to applications.
  This supports retaining the common Wine providers and the row's scope.
- Pinned [Wine 10.0 source archive](https://dl.winehq.org/wine/source/10.0/wine-10.0.tar.xz),
  SHA-256 `c5e0b3f5f7efafb30e9cd4d9c624b85c583171d33549d933cd3402f341ac3601`,
  verified by the recipe. Inspected the extracted upstream source ranges:
  [v6util.h, 100–121](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/comctl32/tests/v6util.h#L100),
  [status.c, 651–672](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/comctl32/tests/status.c#L651),
  [propsheet.c, 1293–1296](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/comctl32/tests/propsheet.c#L1293),
  [editor.c, 9217–9228](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/riched20/tests/editor.c#L9217),
  [txtsrv.c, 835–846](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/riched20/tests/txtsrv.c#L835),
  and [test.h, 280–310](https://github.com/wine-mirror/wine/blob/wine-10.0/include/wine/test.h#L280).
  They establish the existing activation-context, mirrored-layout and
  `todo_wine`-success assertions. The browser could not fetch the Wine source
  pages; the inspection used the verified local upstream archive.
- Online Microsoft documentation:
  [CreateActCtxA](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-createactctxa)
  requires Windows XP;
  [SetLayout](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-setlayout)
  requires Windows 2000, and
  [Window Features](https://learn.microsoft.com/en-us/windows/win32/winmsg/window-features#window-layout-and-mirroring)
  describes mirrored layout. These support preserving the already recorded
  Windows 98 exclusions; no new exclusion is introduced.

The exact verification commands, native suite results, per-unit availability
and handoff items are in the worktree's `build/codex/w32gate-report.md`.
No image or guest qualification is claimed.

## Lead run outside the Codex sandbox (2026-11-24 00:11, integration ca5ee9155)

The SIGSYS above came from the Codex sandbox (its seccomp filter kills the i386 adapter's compat system calls), not
from the host: run by the lead outside it, `require_h1_sandbox` passes. Commands, in order:
`python3 -B scripts/win32/wine_upper.py build build/win32/upper` (every recorded PE reproduced),
`python3 -B scripts/win32/wine_upper.py conformance-build build/win32/upper`, then the strict gate
`python3 -B -m unittest -v tests.host.win32.wine.test_w32a_controls` (8 tests OK, none skipped). Result file
`build/host/win32/filedlg/fx-bc-controls.json`: **31/31 units executed, 224,887 tests, 79 raw failures, all 79 covered
by the recorded not-applicable exclusions** (comctl32 v6 activation contexts and the other recorded Windows XP-only
assertions); no unit with zero executed tests, so the `riched20:richole` stall of fx-gap61 round 3 no longer occurs.
Codex lanes cannot run this gate; the lead runs it.
