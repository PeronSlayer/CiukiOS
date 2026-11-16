# fx-suitefix2 host suite repairs

## Research and decisions

The directive names no external specification. The relevant primary contracts are:

- Microsoft [CreateFileW](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createfilew)
  returns `INVALID_HANDLE_VALUE` on failure; [CloseHandle](https://learn.microsoft.com/en-us/windows/win32/api/handleapi/nf-handleapi-closehandle)
  accepts a valid open handle. `redirected_documents` in
  `sdk/win32/shell/folders.c` used `(HANDLE)~0u`, which differs from the SDK's
  pointer-sized `K32_INVALID` on the 64-bit host. Use the existing SDK constant;
  keep the fixture's strict handle accounting. The i386 ABI does not change.
- The certificate frames follow the approved [CiukiOS design language](../design/ciukios-design-language.md),
  sections 9–10: framed tab pages and text aligned under headers for rows without
  icons. All six certificate-toolkit frames were rendered and visually inspected:
  the frame surrounds the page, names align under Name, fingerprints remain in
  their column, and the import dialog retains default Cancel. Update only those
  six hashes. Windows 98 Resource Kit, `wrkc28_9.htm`, confirms shell common
  controls include common dialogs, tree and list views; it does not prescribe
  our pixels.
- Installer plans deliberately returned to `needs-lead-calibration` for the five
  optical-media routes in [fx-acc28](fx-acc28.md). Pin that pending set explicitly
  and retain full action/calibration checks for the other fifteen titles.
  Gameplay promotion is independent: commit `f8586efb5` explicitly approves
  Raptor's barrier recipe. Keep both registration barriers and assert its
  promoted state. Timed-input tests must also check the gameplay screendump and
  the safe observation inputs introduced for Wolf3D, with exact action lists.
  The [Raptor registration implementation](https://raw.githubusercontent.com/skynettx/dosraptor/master/SOURCE/WINDOWS.C)
  clears keyboard state around the form transition, supporting the existing
  screen barriers; the [QMP reference](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html#command-screendump)
  defines the screendump used by that existing oracle. Neither source supplies
  new calibration evidence, and no title is promoted by these repairs.
- The desktop footprint/frame-debt harness links the production real-mode
  launcher, whose layout views now query `ciuki_file_info_get` for actual FAT
  aliases. [GetShortPathNameA](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-getshortpathnamea)
  documents component lookup and possible parent-access failure. Preserve that
  production lookup and supply the existing `dos_alias_fixture.h` host boundary
  in `shell_launch_test.c`, as the other DOS launcher harnesses already do.
  This fixes the missing host symbol without inventing runtime aliases or
  weakening any frame-debt assertions.
- GCC's native desktop replay rejects two same-line statement sequences under
  `-Werror=misleading-indentation`. The [GCC warning contract](https://gcc.gnu.org/onlinedocs/gcc/Warning-Options.html#index-Wmisleading-indentation)
  diagnoses indentation inconsistent with actual scope. Split the independent
  page bounds checks and format the Win+M switch arm with explicit braces and
  a separate `break`. Preserve behavior and all warning flags.
- The settings regression fixture injected only `cfg_read_at` failures, while
  `users_settings_load` now reads through stdio. Inject the same I/O error at
  its `fopen` boundary too. A [glibc custom stream](https://sourceware.org/glibc/manual/latest/html_node/Streams-and-Cookies.html)
  supplies the original malformed prefix and then reports the injected read
  error, retaining partial-read coverage and the assertions that failures
  preserve preferences and prevent writes. The G30B boot-settings fixture must answer
  the production sealed-marker probe with `ENOENT` for its layout-0 volume,
  rather than asserting that every unrecognised open is `hwprofiles.cfg`.
- The randomized window test's apparent cache mismatch is in its independent
  visibility oracle: after Win+D raises the desktop, it still demands the
  pixels of a non-minimizable ordinary tool window behind the desktop. The
  production scene deliberately hides that window; topmost windows remain
  above the desktop (`desktop.h`, `desk_scene_visible`). Match this documented
  layer in the oracle for both candidate windows and their occluders. Keep
  full-composite comparison and all six randomized runs on every presenter.
  Microsoft [keyboard shortcuts](https://support.microsoft.com/en-us/accessibility/windows/keyboard-shortcuts-in-windows)
  distinguishes showing the desktop with Win+D from minimizing with Win+M;
  the exact CiukiOS layering is the existing project contract, not inferred
  from the modern Windows page.
- The authored v3 host peer's simulated sleep serviced the fixture monitor and
  channel flush only. Production lease restoration now also needs repaint and
  heartbeat recovery before regrant (`client.c`, `desk_v3_reactivate`). Service
  those existing production paths in the host loop, as the adjacent lease
  regression already does. Keep its eight ordered observations, two successful
  frames and bounded channel ledger; do not increase the ledger to mask a stall.
  Keep the two keyboard phases distinct and issue each only once. The return
  phase holds Alt and cycles Tab to the actual lease holder in the switcher,
  rather than assuming one Tab always selects it or repeatedly stealing focus
  while repaint recovery is pending. Windows 98 Resource Kit `wrkappg_2.htm`
  documents holding Alt and repeating Tab to choose another window.
- Localization lint found three machine literals newly containing spaces or a
  binary terminator: a Quick Launch suffix, the `CNLFIX1` storage magic and a
  native cache directory. Mark those exact lines `l10n-ignore`, following the
  existing path/format convention. These are filesystem/wire identities, not
  UI messages; translating them would break lookups or stored records.
- Installer-shell replay now retains `SHGetFolderPath`'s Default-user token
  branch, which queries Administrators membership. Its file/registry adapter
  lacked that token boundary. Supply a strict Administrators-SID fixture and
  replay both granted and refused Default-user lookups. Microsoft
  [CheckTokenMembership](https://learn.microsoft.com/en-us/windows/win32/api/securitybaseapi/nf-securitybaseapi-checktokenmembership)
  defines NULL as the caller's effective token and reports enabled membership;
  the kernel-backed identity facade separately verifies the real token path.
  The same fixture also still rejected CSIDL 31, now the supported
  `CSIDL_COMMON_FAVORITES` ([Microsoft CSIDL table](https://learn.microsoft.com/en-us/windows/win32/shell/csidl)).
  Assert its exact legacy Favorites path and PIDL round trip, and retain an
  explicit unsupported-ID refusal using 255.
- The w32srv main-loop fixture expected a plain nonblocking send. Production
  replies now carry `CIUKI_CHANNEL_REPLY` as well. Assert that exact reply flag
  combination at the host channel boundary, retaining descriptor, size and
  response-content checks. No channel behavior or public ABI changes.
- The launcher customization regression still assumed a direct `.lnk` read,
  while `custom_open_path` now uses the shared association/link resolver
  (`customize_io.h`; [ShellExecuteEx](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shellexecuteexa)
  describes the registered-operation path). Give that test a filesystem
  boundary for its real temporary link and synthetic executable, and expect
  the resolver's native path spelling. Retain positive-PID, zero-success,
  launch-error and missing-link assertions, plus closed-stream accounting.
- The Run and Shut Down pins also predated the integrated UI lanes. Rendered
  and inspected both complete desktop frames: English labels remain legible,
  Run has a single explanation and aligned command row, Shutdown has the
  intended three radio choices and OK/Cancel/Help, and both keep the approved
  Ciuki portrait. Pin the reviewed complete frames, retaining exact hashes and
  geometry checks.

Host commands, results, sandbox failures and remaining lead work are recorded in
`build/codex/fx-suitefix2-report.md`. Host frames are not guest evidence.

## Host evidence

The image-52 baseline reproduces exactly the three DOS regressions in all 35
tests; the repaired tests pass 35/35. Full desktop, localization, security and
Win32 discovery ran sequentially, followed by focused reruns for every
non-sandbox failure. No sanitizer setting or existing skip policy was changed.

The final localization run passes 65/66 tests; its remaining failure is the
LeakSanitizer ptrace error after the accent painter's own PASS. The repaired
window model compares 12,780 frames across all five presenters, including all
six randomized sequences per presenter; occlusion compares 6,019 frames and
109,824,151 visible client pixels. Both reach PASS before that same LSan exit
failure. Launcher/broker, reviewed desktop pins, v3 lease transitions, installer
adapter and all ten SDK-dependent checks pass their focused reruns. Prepared
Help deployment, loader binding, registration and real NetSurf CHM rendering
and printing pass; its four remaining failures are LSan-only, and the existing
confined i386 test skips on SIGSYS.

These results do not replace unrestricted sanitizer runs, native i386 execution
or guest acceptance. No QEMU, systemd scope, image build or diary edit was made.

## Integration merge resolution

Rechecked the merged visibility contract (`desktop.h`, `desk_scene_visible`)
and retained the independent candidate/occluder oracle, including native and
v3 topmost windows. The host v3 peer retains restoration repaint and heartbeat
service plus one keyboard transition per phase; the return chord selects the
actual holder. Resource Kit `wrkappg_2.htm` again confirms held Alt/repeated Tab.
The two production conflicts are formatting only: retain separate bounds checks
and braces in Win+M, preserving GCC warning enforcement.

The [Microsoft CSIDL table](https://learn.microsoft.com/en-us/windows/win32/shell/csidl)
again confirms Common Favorites is a supported folder. Preserve its exact-path
and PIDL checks and both branches' unsupported identifiers (126 and 255).
The merged date/time and certificate frames will be rendered and checked before
settling their pins; neither branch's conflicting hashes are assumed correct.

All eleven conflicting/related frames were rendered from merged production
code and visually inspected. The five date/time hashes match the incoming
property-command layout; the five certificate collection/import hashes retain
the reviewed framed/list alignment. Content Advisor now has the integrated
OK/Cancel/Apply row, so its separate hash is updated too. Password masking,
default Cancel on certificate trust and column alignment remain visible.

The first focused compile also found an automatically merged duplicate
`CheckTokenMembership` in the installer host adapter. Both fixture consumers
now share the incoming `host_administrator` control and one checked SID
boundary; retain both IsUserAnAdmin and Default-user allowed/refused replays.
No production token or folder implementation changes.

The interrupted full desktop discovery exposed three newly required host
boundaries. Launcher/startup, app replay and the production desktop gate now
return `-ENOSYS` for their absent display-recovery provider. The app replay's
absent network provider also clears all 26 drive targets and returns
`-ENOSYS`, matching its existing unavailable mapping/action boundary. Real
display recovery and network mapping remain covered by their production tests.

The provider's historical Control Panel replay copied old `power.inc` but
included the current private `cp_app`, whose timer-cell storage changed.
Force-include that revision's `control.h` in every baseline translation unit
so the fixture and app share one layout. Retain the original provider assertion
and the current-tree compile path. The focused rerun compiles successfully and
then encounters the sandbox's fatal LeakSanitizer/ptrace exit; it supplies no
successful baseline-regression evidence in this sandbox. All seven app-case
replays and the frame-debt replay pass after the boundary repairs.

The merged freestanding i686 check also exposes a `strchr` call in
`find_view`. The kernel string implementation and internal declarations do
not provide it; host libc had hidden that missing target dependency.
[GNU libc's search contract](https://sourceware.org/glibc/manual/latest/html_node/Search-Functions.html)
defines the character-membership check. Preserve the existing exclusion of
DOS/LFN wildcard views with a local scan for `*` or `?` through the terminated
pattern, without adding a kernel API or changing the matching rules. Recheck
the freestanding compile and the existing layout-find redirector regression.

The legacy Sounds fixture now checks both the dedicated sound reload and the
subsequent settings broadcast required by the merged `preferences_done` path;
retain exact persistence and failure assertions. Microsoft
[WM_SETTINGCHANGE](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-settingchange)
and [PSN_APPLY](https://learn.microsoft.com/en-us/windows/win32/controls/psn-apply)
support notifying consumers after a successful Apply. The shutdown fixture
must press and release through the shared shell control path.

The security denial fixture must acknowledge its actual Retry/Cancel dialog,
asserting EACCES/EPERM before Escape selects Cancel, as documented by
[MessageBox](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-messagebox).
Its source-byte and absent-destination checks remain. The large sanitized
native-policy fixture retains GOT accesses with the host-only `--no-relax`
linker option ([GNU ld](https://sourceware.org/binutils/docs/ld/Options.html));
warning and sanitizer checks remain enabled.

The additional DOS file-API rerun exposes a contract conflict, not a
LeakSanitizer-only failure: `dos/layoutfind_test.inc:63` requires nested
representable views during wildcard searches, while the merged
`fx-revfix-layout` filter from `fe9dfdaab` suppresses every DOS/LFN wildcard
view. The [layout-find validation](fx-layoutfind.md) and the earlier policy
paragraph in [layout review](fx-revfix-layout.md) disagree; the latter's merge
amendment mentions only unrepresentable views. Microsoft
[FindFirstFile](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-findfirstfilea),
the original [MS-DOS 4Eh/4Fh contract](https://www.pcjs.org/documents/books/mspl13/msdos/encyclopedia/section5/#interrupt-21h-33-function-4eh-78),
and Resource Kit `wrkc10_7.htm` describe matching and legacy aliases, but do
not decide CiukiOS's synthetic-view policy. The local scan preserves the
merged runtime policy; no expected entry was removed from the regression.
The lead's policy decision is pending.


## Second merge resolution

The final lead note limits this continuation to the eight conflicted files and
focused host checks. Preserve the base's `find_pattern_wild` helper: its scan
recognizes `*` and `?` without importing unavailable `strchr` into the freestanding
kernel. This leaves DOS/LFN view policy to the separate `fx-viewpolicy` lane.
Microsoft [FindFirstFileA](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-findfirstfilea)
and Resource Kit `wrkc10_7.htm`, lines 57–96 (read-only original), describe wildcard
searches and physical short aliases; neither decides synthetic-view visibility.

Keep the stricter fixture checks on both merged sides: non-null/non-invalid
handles and positive open counts ([CloseHandle](https://learn.microsoft.com/en-us/windows/win32/api/handleapi/nf-handleapi-closehandle));
exact per-Apply sound reload and settings broadcast increments
([WM_SETTINGCHANGE](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-settingchange)).
Keep the expanded G30B native/legacy marker and fallback assertions. The three
localization conflicts contain identical machine literals; retain the more
specific filesystem/binary annotations. Re-render conflicting Control Panel
pins against the combined code and inspect changed frames before selecting pins.


Focused verification: 14 tests, five pass and nine return fatal LSan/ptrace errors
after C assertions/PASS output. Canonical freestanding VFS and native shell/
Control Panel units compile; diskmaint links. All 29 conflicting frames were
rendered and visually inspected; 23 match the base, while six certificate/
Content Advisor frames combine its taxonomy footer with retained list alignment.
All 36 conflicting/related captured pins match the resolved JSON. The focused DOS
file-API regression retains the existing `layoutfind_test.inc:63` failure; this
belongs to `fx-viewpolicy` and its expectation was not changed. Exact commands
and result distinctions are in `build/codex/fx-suitefix2-report.md`.
