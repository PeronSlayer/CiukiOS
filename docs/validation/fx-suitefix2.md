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
