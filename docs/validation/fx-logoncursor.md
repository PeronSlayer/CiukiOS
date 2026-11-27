# Shared rendering for system screens

Research and implementation record for `docs/directives/fx-logoncursor.md`.

## Primary sources and decision

- Microsoft, [Initializing Winlogon](https://learn.microsoft.com/en-us/windows/win32/secauthn/initializing-winlogon): Windows 2000/XP's GINA uses a restricted desktop within WinSta0, which represents the physical display, keyboard and mouse. Switching desktops changes the input/visibility owner.
- Microsoft, [Desktops](https://learn.microsoft.com/en-us/windows/win32/winstation/desktops): only one interactive desktop is active; logon and secure attention use Winlogon rather than the application's desktop.
- Microsoft, [DrvSetPointerShape](https://learn.microsoft.com/en-us/windows/win32/api/winddi/nf-winddi-drvsetpointershape): the display driver accepts supported cursor shapes or declines them for GDI software simulation; the interface includes hotspots and alpha. CiukiOS retains its own existing pixel format and driver contracts.
- Microsoft, [Visual Styles](https://learn.microsoft.com/en-us/windows/win32/controls/themes-overview): themed controls depend on application configuration. A common driver does not imply that XP Welcome, classic GINA and Explorer have identical layouts or per-user settings.
- Microsoft Windows 98 Resource Kit, chapter 28, **Core System Components**, local read-only `build/rskt/wrkc28_8.htm` in the lead checkout: USER manages mouse/keyboard and UI output; GDI and the common DIB engine serve display output and hardware minidrivers. This is the Windows 98 model, distinct from NT's Winlogon secure desktop. No private book text is copied into the repository.

Decision: retain CiukiOS's trusted console boundary and approved Welcome identity/layout. Use libdeskui's existing desktop compositor/presenter for system frames, including the exact `fx-cursors` raster, hotspot, driver upload and software shadow blending. Keep machine settings before logon and per-user settings in the user session; never read a user's profile into the trusted screen. Add an active-grant-only shared pointer position, without transferring any input events or secrets across the boundary. Inactive owners must neither draw nor publish a stale position. No alternative graphics engine or cursor artwork is introduced.

## Inventory before the change

| Screen | Renderer/presenter | Pointer | Fonts/theme |
| --- | --- | --- | --- |
| Starting, Welcome, typed/password logon, unavailable | `apps/logon/ui.c` libdeskui design canvas; `ui_main.c` copies to a display surface and calls `ciuki_present` | Private 12-row triangle, duplicated in model and native adapter; no hardware path | Desktop font IDs and default libdeskui theme; fixed Ciuki identity bands |
| Lock/unlock, Ctrl+Alt+Del, administrator override | Same LOGON_UI views | Same triangle | Same toolkit/fonts |
| Log-off confirmation, logging-off progress | Same LOGON_UI views | Same triangle | Same toolkit/fonts |
| Shutdown/restart confirmation, progress, terminal failure/safe-to-power-off | Same LOGON_UI views | Same triangle | Same toolkit/fonts |
| Upgrade/enrollment and first administrator setup | LOGON_UI enrollment views; accounts service supplies data, has no renderer | Same triangle | Same toolkit/fonts |
| First-boot session wizard | `firstboot_native.c`, `fb_draw` through libdeskui, direct `ciuki_present` | Another private triangle | Desktop toolkit/fonts/theme |
| User Accounts/password change in a running session | Desktop Control Panel / libdeskui, session compositor | Desktop cursor, hardware where available | Session theme/fonts/DPI |
| Desktop end-session prompts and power refusals | Desktop compositor/toolkit | Desktop cursor | Session theme/fonts/DPI |

The initial diagnosis is a separate cursor/presenter adapter, not direct framebuffer access by the logon process.

## Implementation

LOGON_UI now paints its toolkit content into the desktop compositor's system-scene callback. `desk_redraw` owns the visible frame, damage, 2D fills/copies, pointer save-under, driver capability negotiation, mono/ARGB cursor upload, fences and software fallback. The first-boot wizard uses the same callback and presenter. No shell, client server, or user process runs inside the trusted UI. Window-caption caches are unnecessary for system scenes and are skipped.

There is one pointer: the exact compiled `fx-cursors` artwork in the existing compositor, including its arrow/busy/text hotspots and software/ARGB shadow. Progress states use Busy, editable fields use Text and other controls use Arrow. A mono hardware cursor has the same existing desktop limitation: no alpha shadow. LOGON_UI reports its actual pointer path in `[logon-ui] renderer=desktop pointer=hw|argb|sw generation=...` records after a complete frame.

Both adapters use the desktop font/theme engine. LOGON_UI follows machine `desktop.cfg` through `desk_theme_poll`, uses theme font roles and field colours, and samples logical toolkit content into the physical surface using the toolkit's centre-sampling rule. The first-boot adapter uses the same logical font/DPI rule. Ciuki identity bands, portrait and English copy remain. The trusted UI does not read a session's private profile; per-user customisation still belongs to that user's desktop. System dialogs honour the configured DPI whenever their 640×480 logical content fits; otherwise the shared `du_screen_dpi` helper caps the scale to the physical viewport, preserving aspect ratio. Thus 640×480 / 120 DPI displays the complete layout at 96 DPI, and 800×600 / 144 DPI fits it at 120 DPI. Every enrollment action and field remains visible and hit-testable; the saved machine DPI and desktop setting are unchanged.

`INPUT_POINTER_GET/SET` use a 16-byte fixed-width record. Only the active input grant can read/publish the screen hotspot. SET validates size, display generation and bounds; GET clamps the last published position to the current mode and initially centres it. A complete frame publishes its position. Console RESYNC restores that position before processing subsequent motion, invalidates the old scanout and treats any foreign hardware cursor as potentially visible until the existing hide/reload path succeeds. A refused hide never enables a second software pointer. No cross-domain input/secret state is transferred, and no new panic path is added.

## Host evidence

`integ24-logon` link correction: the shared compositor's weak desktop hooks
survive section collection when LOGON_UI uses the full presenter. The
[ELF symbol binding specification](https://gabi.xinuos.com/elf/05-symtab.html#symbol-binding)
allows unresolved weak references to resolve to zero, so a successful static
link alone does not establish the SDK's stricter shipped-image contract.
LOGON_UI therefore supplies explicit empty shell/accessibility/client hooks
in its own link only: no overlays or occluders, no window icon, and no shell
or client completion work. Its system-scene callback and the shared pointer,
damage and presentation paths remain active. This preserves the trusted
display/input boundary described above without linking the user shell.
The i686 frame test must inspect its ELF with the unchanged SDK checker and
check `nm -u`, in addition to compiling/linking it.

`tests/host/security/test_logon_frames.py` links the real toolkit, logon view, first-boot scene and desktop compositor. Its independent artwork oracle checks 19 states at 640×480 and 1024×768 in software, mono hardware and ARGB hardware modes (114 combinations), all four clipped corners, old footprint restoration, editable-field hotspots, first boot and ownership hand-over. It also checks Platinum theme/fonts at 120 DPI, including the final sampled row, and proves 2D fill/copy use. The old view fails the pointer-free-scene regression because it paints its private triangle into the scene. Existing desktop pointer goldens cover the presenter's busy/refusal/fallback transitions.

The production kernel/account/logon harness additionally checks desktop → trusted → desktop position preservation, inactive-owner refusals, stale generations, record size, bounds and mode clamping. A separate harness invokes the real DEVCTL syscall dispatcher and verifies GET/SET admission and rejection of both reserved argument registers. The source-derived security census maps both new commands to their active-grant policy and real grant tests. The ABI oracle includes every new constant and record field; the API reference is regenerated. i686 checks compile the changed desktop/input/first-boot/kernel units (including the syscall dispatcher), link LOGON_UI, and use `nm` to verify that embedded region symbols remain internal and compositor exports do not collide with SDK libraries.

The exact commands, exit statuses and sandbox LeakSanitizer limitation are recorded in `build/codex/fx-logoncursor-report.md`. Assertion PASS markers followed by a failed leak scan are not reported as green sanitizer runs. No QEMU, image build or hardware run was performed by the implementer.

## Review follow-up

The lead's `fx-logoncursor-review-1304.md` identifies two P1 and three P2 defects. The following changes close the code paths and add regressions; final sanitizer and platform qualification still require the lead's environment.

| Finding | Change and regression |
| --- | --- |
| Trusted batches refused | Both presenters now pass through `grant_batch_authorized`'s owner, write-right, live-process, active-domain, suspension and neutral-frame checks. The real compositor fixture advertises native stretch commands and ARGB cursors, and calls the production grant policy on every batch. The production secure-console fixture separately checks installed trusted grants, pending neutral frames, concealment, invalid owners/rights/kinds and terminated callers. |
| Failed redraw enables controls | The native presenter returns a nonzero failure even when the compositor returns `-1` with `errno=0`; it also requires valid RAM/scanout and no remaining damage, cursor work or fence. The native adapter test injects batch and cursor-move failures through the real compositor and verifies that input is enabled only after the recovery frame. |
| Enlarged-DPI enrollment clipped | The common viewport cap above applies to logon and first boot. Physical-to-design hit testing uses the same sampling as painting. Tests cover every enrollment item, including Continue, renamed imported accounts, Old/New/Confirm password and power controls, at 640×480 and 800×600 with 120/144/168/192 DPI. They assert full-box visibility, mapped hits and matching scene pixels; first-boot bounds also fit. |
| Activation discards fresh motion | Frame invalidation is separate from pointer restoration. Hidden-to-visible activation and surface allocation invalidate the frame without requesting an older published position again. A native-loop RESYNC followed by motion in one batch asserts exactly one restore and publication of the advanced hotspot. |
| First boot exits during fallback | The native wizard retries renderer failures, gates controls until a complete frame, and remains active through hardware-cursor loss and software recovery. Its native-loop test sends Finish during recovery (ignored), then after recovery (accepted), and checks persisted completion and scene cleanup. |

The source research above was rechecked for this follow-up: secure input ownership remains distinct from the shared display path, and driver cursor refusal must permit software recovery. No public ABI additions beyond the previously documented pointer record/commands, new panic paths, cursor artwork changes or vendored code are introduced by the follow-up.

The subsequent `fx-logoncursor-review-1335.md` exposes a readiness/activation cycle and stale geometry during activation. Microsoft's [Desktops](https://learn.microsoft.com/en-us/windows/win32/winstation/desktops) explicitly places the switch to the user desktop after shell readiness. CiukiOS likewise must send readiness before starting the interactive first-boot wizard; an active input-grant pointer GET then proves activation without relaxing any grant check. An inactive grant leaves the wizard pending and returns to the normal desktop loop. For logon, refresh the physical surface geometry before restoring the hotspot and applying activation-batch motion, using the existing shared display provider. If refresh fails, defer motion until a valid geometry and pointer position are available. These decisions preserve the common USER/GDI-style display path described by the Windows 98 Resource Kit and the single active input desktop described by Microsoft.

| Subsequent finding | Change and regression |
| --- | --- |
| First boot blocks session activation | Startup now only marks first boot pending. The normal desktop loop sends readiness, then `firstboot_turn` checks the active input grant before entering the wizard once. The production shell-launcher fixture proves that the wizard is not called before readiness or during repeated suspended-grant `EBUSY` turns, starts once after activation, and still runs on standalone desktops. The real native wizard fixture now binds the pointer callback, restores its hotspot and verifies publication through cursor recovery and persisted Finish. |
| Activation motion uses stale dimensions | RESYNC/ATTENTION refresh the surface before restoring the hotspot. Motion retries that refresh while restoration is pending and is ignored if refresh fails. The native adapter/compositor fixture performs real surface replacement: 640×480 → 1024×768 preserves `(900,650)+(1,1)=(901,651)` in the published frame; shrinking clamps to the new bounds; a refused refresh leaves the pointer unpublished until a successful retry. |

Temporary negative controls restore the old activation-motion ordering and remove the first-boot activation guard. Each new regression rejects its corresponding defect with an expected assertion abort. Production files remain unchanged by these controls; the report records commands and results.

The lead's `fx-logoncursor-review-1407.md` finds that the native first-boot loop consumes RESYNC without notifying the session loop. Rechecked Microsoft's [Initializing Winlogon](https://learn.microsoft.com/en-us/windows/win32/secauthn/initializing-winlogon) and [Desktops](https://learn.microsoft.com/en-us/windows/win32/winstation/desktops): secure attention switches input ownership, while session actions remain the session controller's responsibility. The Windows 98 Resource Kit chapter 28 likewise assigns input dispatch to USER rather than an individual modal view. Repository comparison: ordinary `desk_input` sets `logon_query` on RESYNC, and `desk_logon_poll` fetches the choice before dispatching `desk_session_action`; the wizard bypasses both.

Decision: on a LOGON session's RESYNC, the wizard restores the shared pointer, preserves `logon_query`, and yields through its existing renderer/audio cleanup to the normal desktop session loop. It must not process later wizard controls from that batch or mark unfinished setup complete. The install record stays pending for a later logon. Standalone first boot retains its redraw/retry behavior. A native-loop regression must cover Log Off, Shut Down, Restart and Task Manager, plus a return without an action, then exercise the production session poll with an encoded LOGON reply. No trusted input is forwarded to the wizard and no separate action dispatcher is added.

Implemented with a native-loop regression exercising the production wizard and `desk_logon_poll`, real SESSION_EVENT notice/reply codecs, and seams only for LOGON transport and terminal action dispatch. All five choices preserve the notification and shared pointer, release the scene, ignore Finish in the same batch, retain pending setup, and fetch the choice once. The regression fails against the committed pre-fix native loop with SIGABRT at the notification/return assertion. Current assertions reach PASS before the sandbox's LeakSanitizer shutdown failure; the report records the exact commands and partial-evidence limit.

## Lead acceptance and screenshot review

After the canonical integrated build, rerun `acc-t23` cases `acc-desktop-cd`, `acc-accounts`, `acc-safe-restart-shutdown` and `acc-selftest`. For focused security evidence rerun `sec-users`: `su-01-ready`, `su-09-lock`, `su-11-logoff`, `su-14-shutdown`; complete its existing manual/blocked setup, resume and console cases where applicable. Example: `bash scripts/test/acceptance.sh --suite sec-users --case su-09-lock`. These are lead actions, under the project's normal resource caps.

Review paired desktop/system screenshots on the same image and mode: initial Welcome; typed-name and tile password with Text cursor; loading Welcome with Busy; lock/unlock and administrator override; Ctrl+Alt+Del and blank-password guidance; log-off confirmation/progress/returned Welcome; shutdown/restart confirmation/progress; stopped/uncertain power terminal screens; first administrator/enrollment/password conversion; first-boot wizard. Include pointer positions at the four physical screen edges, and compare before/after each domain switch. Repeat at 640×480, 1024×768 and a configured enlarged DPI, explicitly including 640×480 / 120 DPI enrollment and first boot. Include a native-command display provider, forced cursor fallback/recovery and motion in the activation batch. The T23 must show `pointer=hw` on both desktop and LOGON_UI, with matching silhouette/hotspot, no duplicate/trails and no visible flicker/tearing. Host pixel tests cannot measure physical scanout timing.

Specifically retest administrator logon with `firstboot=pending`: readiness and activation must precede the wizard, and Finish must persist through pointer fallback. While LOGON_UI is hidden, change 640×480 to 1024×768, place the hotspot at `(900,650)`, then lock/log off with motion during activation; verify the first frame retains the advanced position. Repeat with a mode shrink and a temporarily refused display refresh.

With the wizard active, select each Ctrl+Alt+Del action separately: Log Off, Shut Down, Restart and Task Manager must reach the normal session path without Finish. Returning without an action also yields the wizard, leaving incomplete setup pending for a later logon. Capture wizard → secure menu → resulting desktop/session screen and check the pointer at each hand-over.
