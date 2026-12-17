# Win32 release-candidate host triage

## Sources and implementation decisions

- [Wine 10.0 painting, win32u/dce.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dce.c): retain the existing bounded busy-painter publication policy. The four per-window scheduling arrays in `user32/paint.c` contain only zero/one flags; byte storage preserves their meaning and keeps each invocation's scratch storage private while meeting the existing 4096-byte frame limit.
- [GCC nonlocal goto contract](https://gcc.gnu.org/onlinedocs/gcc/Nonlocal-Gotos.html): compiler jump buffers differ from the host C library's buffers and must not jump within the function that saved them. Host sanitizer tests need the host CRT jump implementation and a separate unsanitized check of the freestanding implementation. Allocation-failure cleanup and live-allocation assertions remain enabled.
- [Wine 10.0 dialog.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/user32/dialog.c) and [Microsoft DialogBoxIndirectParamA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-dialogboxindirectparama): a valid modal dialog returns the EndDialog result; creation failure returns -1 with extended last-error information. The reported failure (row 71) was the test adapter's, not the product's: see "Dialogs under four schemes" below.
- [Wine 10.0 hhctrl.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/hhctrl.ocx/hhctrl.c), [help.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/hhctrl.ocx/help.c) and [itss chm_lib.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/itss/chm_lib.c): HH_DISPLAY_TOC creates/reuses the help viewer and returns its HWND. Three product defects were found behind row 30: see "HTML Help viewer" below.
- [Microsoft GetWindowLongPtrW](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getwindowlongptrw), GWLP_WNDPROC: "Retrieves the pointer to the window procedure, or a handle representing the pointer to the window procedure. You must use the CallWindowProc function to call the window procedure." [CallWindowProcW](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-callwindowprocw): the value is "either the address of a window or dialog box procedure, or a special internal value meaningful only to CallWindowProc." USER's handles for an ANSI control read by a Unicode caller are therefore correct, and HHCTRL's direct call is not.
- [Wine 10.0 ddraw.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ddraw/ddraw.c) and the [active Wine 9.0 ddraw.c](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/ddraw/ddraw.c), `d3d7_EnumDevices`: Wine enumerates its synthetic device list even on a NO3D adapter. The current CiukiOS public roots retain authored identity and lazily open the private Wine provider; they no longer take the old factory handover. The native regression reproduced `EnumDevices hr=00000000 callbacks=3` after GL refusal. Reject NO3D only in `ciuki_provider_open`, release that root, and return DDERR_UNSUPPORTED to the authored operation fallback. Keep explicit Wine factories unchanged. Retain H1's behavioral checks while removing assertions for the retired QI/factory diagnostic messages.
- [Wine 10.0 synchronization, sync.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/sync.c), `RtlInitializeCriticalSectionEx`: FORCE_DEBUG_INFO requires a real debug block, while the unforced case uses the no-debug sentinel. The single-thread Toolhelp fixture supplies and frees per-section host debug blocks outside the enumerated NT heap so the real heap's busy-block assertions keep their meaning.

The per-row results, the H1 commands and the remaining runtime observations are in "Verification" at the end of this document.

## Reproduction and generated inputs

The original frame check reproduced an 8972-byte `paint_hold` frame against
the unchanged 4096-byte limit. The native no-HAL regression linked the actual
authored DirectDraw bridge to the patched Wine sources and reproduced three
device callbacks after the GL capability entry point was refused. This
isolates a product defect independently of PE execution in H1.

The same regression, run with leak checking, found a second defect: Wine 9.0
`dlls/wined3d/adapter_gl.c` `wined3d_adapter_gl_create` freed an adapter
refused after `wined3d_adapter_init` without its output and mode lists. Every
root created without a GL provider leaked them, and the public bridge tries
again on later Direct3D operations. The creator now calls
`wined3d_adapter_cleanup`, which covers every refusal in `wined3d_adapter_gl_init`.

After both fixes, two fresh `wine9_d3d.build()` runs produced identical
hashes, bases and image sizes for all four graphics PEs. Both `llvm-nm`
symbol audits reported no duplicate external symbols. Two payloads changed:

- `wineddraw.dll` (built as `ddraw.dll`):
  `fb3fee2f57de9331fdc02c4753d4f4615e3dfe03ff0ed085b7369f07aa228034`
- `wined3d.dll`:
  `6651d1fea1566de42e61eaebb701f0826da59d35b239529d65acee401599cda9`

`config/wine9-d3d.json` records that build without runtime qualification.

Core Win32 DLLs, the upper Wine lane, the Help lane and DX81 were rebuilt
from this checkout; `scripts/win32/builtins.py` completes, its Open Watcom
Win16 step included. The real upper/Help/Wine9/DX81 staging functions then
produced a 114-DLL store without building an OS image. The DX81 tests derive their
input by removing only entries explicitly marked as DX81-owned and their
payloads/maps; ordinary builtins remain subject to the production refusal.

The GLU failure was not deterministic in the initial rerun or 30 further
executions of the original oracle. The private compiler-jump shim still
violated its documented contract at three local EndPolygon error exits.
Those exits now use the existing cleanup label. The sanitizer oracle uses
the host CRT jump implementation; a separate unsanitized oracle retains
the target compiler jump implementation. Both sweep the allocation-failure
sites, count live blocks, and reuse each tessellator after the failure.

H1 preflight is allowed to report a sandbox limitation before any PE runs.
On this host H1 runs, and every result in the report was produced by it.

## Dialogs under four schemes (row 71)

`DialogBoxIndirectParamA` returned -1 with last error 2 because USER lost its
desktop connection. fx-mouseaccel (9b8ce3a38) grew the input snapshot to 37
values; with an appearance record the H1 stand-in desktop then sent one
268-byte packet, and a channel message carries 256 bytes. The real desktop
(`apps/desktop/client.c` `input_state`) sends a 37-value snapshot and then four
appearance parts with 34 values. `h1_game.c` now follows it and refuses an
oversized packet by name.

Six of the eight golden frames matched unchanged. The two High Contrast Black
ones were re-pinned: with the appearance records of the commit that pinned
them (2303e5ff7) today's DLLs draw all eight original frames, so the
difference is the record that fx-arcade (91111af2f) changed, not drawing code.

## HTML Help viewer (row 30)

The CHM half of `whole_viewer.c` had never run to its end in H1. HHCTRL starts `/Programs/netsurf` with direct native calls
(`sdk/win32/help/help_browser.c`) and H1 answered them ENOSYS, so the viewer
was destroyed (last error 1400). The test now gives those calls the kernel's
contract on Linux objects (`tests/host/win32/wine/h1_native.c`) and starts a
real NetSurf (`native_browser.py`): the host build of `sdk/netsurf/build.py`,
linked once more with the production surface driver
(`sdk/netsurf/port/nsfb_surface.c`) over memfd surfaces. With a real browser
behind it the test reached, one after the other, three defects in what ships:

1. `dlls/hhctrl.ocx/help.c` `EditChild_WndProc` (Wine 10.0, unchanged in
   Wine's master on 2026-12-17) calls the Search edit's saved procedure as a
   function. USER returns a handle for it (0xffff0001), so every CHM window
   with a Search tab ended in an access violation. Patch 0058. A search of
   every reused Wine module that sets GWLP_WNDPROC (comctl32, comdlg32,
   shell32, msi, winhlp32) found no other direct call of a saved procedure.
2. `sdk/win32/help/help_browser.c` `pump` (CiukiOS code) parsed the browser's
   DAMAGE packets without a surface. They name pixels of the surface already
   shown and carry no descriptor, so `desk_parse` refused each one and the
   topic pane stayed white. The same line was in Mail and News
   (`apps/mail/mail_html.c`). Both now parse them against the shown surface,
   and treat SCROLL, which moves pixels inside it, as a repaint too.
3. `dlls/hhctrl.ocx/help.c` `CreateHelpViewer` (Wine 10.0) reset the tab
   identifiers of a window that is already open, so a second command selected
   no tab and later clicks emptied the navigation pane. Patch 0059.

The authored CHM fixture had two faults of its own: no LZX reset table
(ITSS reads no compressed member without one, libmspack only prefers it) and
no folder entries (ITSS enumerates a storage, which full-text search needs,
from the folder's own entry).

## Verification

Every owned row was run alone from the worktree root on the final round 1
source (commit 0b5b82e10) with

    nice -n 19 python3 -B -m unittest -v tests.host.<test id>

and exited 0 with one test run, no skip and no failure.

| Row | Test id (after `tests.host.`) | Kind | H1 | Time |
|---|---|---|---|---|
| 3 | `win32.d3d9.test_d3dsav.H1Tests.test_fallback_path_through_the_real_loader` | product (2) | yes | 11 s |
| 7 | `win32.installers.test_flow_fixtures.FlowFixtureTests.test_reused_fdi_exact_extraction_and_bad_checksum` | fixture | yes | 12 s |
| 8 | `win32.dx81.test_dx81.RecordTests.test_record_describes_this_recipe` | fixture | no | 0 s |
| 9 | `win32.dx81.test_dx81.DeploymentTests.test_stage_into_the_staged_store` | fixture | no | 0 s |
| 10 | `win32.dx81.test_dx81.DeploymentTests.test_stage_refuses_a_shadowed_builtin_and_a_changed_provider` | fixture | no | 0 s |
| 11 | `win32.dx81.test_dx81.DeploymentTests.test_production_loader_h0_binding` | fixture | no (H0) | 3 s |
| 12 | `win32.dx81.test_dx81.DeploymentTests.test_h1_dllmain_attach_detach_of_each_lane_dll` | fixture | yes | 5 s |
| 13 | `win32.dx81.test_dx81.DeploymentTests.test_h1_runtime_probe_loads_registers_and_activates` | fixture | yes | 8 s |
| 14 | `win32.dx81.test_dx81.DeploymentTests.test_h1_directmusic_plays_midi_with_the_gm_collection` | fixture | yes | 17 s |
| 15 | `win32.dx81.test_dx81.DeploymentTests.test_h1_dsound_accepts_the_synth_sink_notifications` | fixture | yes | 8 s |
| 18 | `test_hlmenu9.Hlmenu9Tests.test_native_user_pe_link` | fixture | no (PE link) | 8 s |
| 22 | `win32.d3d9.test_provider.ProviderTests.test_authored_and_wine_use_the_identical_private_protocol` | fixture | no | 0 s |
| 23 | `win32.d3d9.test_provider.ProviderTests.test_every_direct3d_slot_has_a_typed_bridge` | fixture | no | 0 s |
| 24 | `win32.d3d9.test_provider.ProviderTests.test_actual_wine_public_identities_and_stateblocks` | fixture | no | 52 s |
| 25 | `win32.d3d9.test_provider.ProviderTests.test_actual_wine_public_bridge_under_address_sanitizer` | fixture | no | 75 s |
| 26 | `win32.d3d9.test_provider.ProviderTests.test_actual_public_presentation_and_costs` | fixture | no | 53 s |
| 27 | `win32.d3d9.test_provider.ProviderTests.test_actual_public_presentation_under_address_sanitizer` | fixture | no | 80 s |
| 28 | `win32.d3d9.test_provider.ProviderTests.test_actual_wine_resources_and_borrowed_display` | fixture | no | 27 s |
| 29 | `win32.d3d9.test_provider.ProviderTests.test_actual_wine_resources_under_address_sanitizer` | fixture | no | 40 s |
| 30 | `win32.wine.test_help_deployment.HelpDeploymentTests.test_whole_viewers_on_confined_runtime` | product (3) and fixture | yes | 16 s |
| 34 | `win32.msi.test_msi.CoreTests.test_md5_sid_strings_and_crc32_on_the_host_model` | fixture | no | 1 s |
| 52 | `win32.test_g61w32r3_kmisc.KernelMisc.test_toolhelp_heap_walk_over_the_ntdll_heap` | fixture | no | 0 s |
| 57 | `win32.glu.test_glu.GLUTests.test_numerics_pixels_callbacks_and_malformed_inputs` | host boundary and product (jump contract) | no | 2 s |
| 58 | `win32.test_frame_limit.FrameLimitTests.test_user32_paint_acquire` | product | no | 0 s |
| 69 | `win32.user32.test_gl_lease_patterns.GlLeasePatternTests.test_three_patterns_and_helper_windows` | fixture | no | 3 s |
| 71 | `win32.wine.test_syscolor_frames.SchemeFrameTests.test_wine_open_box_and_common_controls_under_four_schemes` | fixture (two frames re-pinned) | yes | 59 s |

Row causes: 3, 30, 57, 58 and 71 are described above. 7: H1 answered
NTDLL's diagnostic record (operation 0x0b) with ENOSYS; `h1_services.c` now
accepts it and refuses malformed ones. 8-15: the tests copied a store that
already held the DirectX 8.1 DLLs; the fixture removes only entries marked
DX81-owned, and the refusal in `scripts/win32/wine_dx81.py` stays. 18: exports
now carry ordinals, which the import definition keeps. 22-29: the generated
Wine 9 sources had been pruned; the tests run the production recipe
(`tests/host/win32/d3d9/build.py` `ensure_source`) and skip by name only
without the pinned archive. 34: the CRC unit was copied to the end of the
file; the copied function is bounded. 52: a new heap dependency; the
critical-section seam supplies real debug blocks outside the walked heap. 69:
new link dependencies; a `u32_alloc` seam, and `InvalidateRect` asserts that
it is never reached.

The whole modules of these rows and their neighbours also passed: among
them `test_hlmenu9` (10 tests), `test_hlmenu5`, `test_hlmenu6` (in batches
under the 900 s cap), `test_hlmenu7`, `win32.test_hlpaint`,
`win32.test_hlpaint3`, `win32.user32.test_user32`, `win32.dialogs.test_dialogs`
(44 tests), `win32.d3d9.test_d3dsav` (class by class), `win32.d3d9.test_provider`,
`win32.dx81.test_dx81`, `win32.wine.test_help_deployment`,
`win32.wine.test_wine_help`, `desktop.test_mail` and `test_native_layout_inventory`.

### H1 commands

H1 executes the i386 PEs on Linux; it runs on the workstation, and is
killed by the Codex sandbox (SIGSYS). Its inputs are produced by the build:

    python3 -B scripts/win32/builtins.py              # core builtin store, incl. ddraw.dll, user32.dll, glu32.dll
    python3 -B scripts/win32/wine_help.py cached-build # Help lane (hhctrl.ocx with patches 0058 and 0059)
    python3 -B scripts/win32/wine9_d3d.py --keep        # Wine 9 graphics PEs (config/wine9-d3d.json)
    python3 -B sdk/netsurf/build.py --host              # host NetSurf for row 30

Then each H1 row alone (`nice -n 19 python3 -B -m unittest -v` followed by):

    tests.host.win32.d3d9.test_d3dsav.H1Tests.test_fallback_path_through_the_real_loader
    tests.host.win32.installers.test_flow_fixtures.FlowFixtureTests.test_reused_fdi_exact_extraction_and_bad_checksum
    tests.host.win32.dx81.test_dx81.DeploymentTests.test_h1_dllmain_attach_detach_of_each_lane_dll
    tests.host.win32.dx81.test_dx81.DeploymentTests.test_h1_runtime_probe_loads_registers_and_activates
    tests.host.win32.dx81.test_dx81.DeploymentTests.test_h1_directmusic_plays_midi_with_the_gm_collection
    tests.host.win32.dx81.test_dx81.DeploymentTests.test_h1_dsound_accepts_the_synth_sink_notifications
    tests.host.win32.wine.test_help_deployment.HelpDeploymentTests.test_whole_viewers_on_confined_runtime
    tests.host.win32.wine.test_syscolor_frames.SchemeFrameTests.test_wine_open_box_and_common_controls_under_four_schemes

Row 30 shares descriptors with the confined process through `pidfd_getfd`
(it ran with ptrace scope 1) and needs the SDK at `build/tools/ciuki-sdk`.

### Not covered on the host

HTML Help (open a CHM, search, reopen) and an HTML message in Mail and News
have not been seen on a real desktop. Wine's ITSS divides by the LZX reset
interval, which a damaged CHM can set to 0; read in the code, not run or
changed.

## Round 2 (2026-12-17): the refused Direct3D root

Round 1's `ciuki_provider_open` refusal was not remembered by the authored
side: `sdk/win32/ddraw/provider.c` `dd_provider_open` left `provider_root`
and `provider_ops` unset, so every Direct3D call on a display without 3D
(EnumDevices, FindDevice, CreateDevice, EnumZBufferFormats, a surface's
device QI) made a new GL adapter attempt, a no-3D wined3d, `ddraw_init` and
a device, and before each attempt read back and dropped every resident 2D
surface. The refusal is now stored on the `dd_device` with the display
snapshot and the driver GUID it answered, and later calls return
DDERR_UNSUPPORTED to the authored no-HAL fallback before the resident
handoff. A mode set, a cooperative-level change or `Initialize` with another
driver asks the provider again; a busy, lost or out-of-memory open is not
remembered. `third_party/wine9-d3d/README.md` records it, together with the
round 1 side effect that 2D residency stays available after a refused root
(`resident.c` `dd_resident_ensure` gives lease storage only while
`provider_ops` is NULL, and a refusal leaves it NULL).

`test_public_no_hal_provider_falls_back_without_enumerating_devices` now
counts provider OPENs and resident READs (the harness's
`dd_native_surface`): EnumDevices, CreateDevice, EnumZBufferFormats and
EnumDevices on one snapshot make one open and one readback, and a surface
made resident again in between stays resident; after a cooperative-level
change two EnumDevices make one more open and one more readback. With the
stored refusal disabled the first sequence made four opens and two readbacks,
and the test failed.

Round 2 verification on this source, each command alone with
`nice -n 19 python3 -B -m unittest -v`, all exit 0:
`win32.d3d9.test_provider` (9 tests), `win32.d3d9.test_d3dsav` class by class
(HeaderTests, ImageTests and H1Tests together, then CooperativeLevelTests,
CpuPathTests, DirectDrawFirstTests, ParkedTests, RetargetTests, SwitchTests,
WindowTargetTests, WindowedCapsTests), `win32.wine.test_help_deployment`
(8 tests, after `python3 -B scripts/win32/wine_help.py cached-build`
rebuilt the Help candidate for the 0058 header change: all seven Help PEs
byte-identical), `win32.wine.test_syscolor_frames`, `win32.ddraw.test_ddraw`
(43 tests), `test_voodoo_d3d`, `win32.d3d9.test_hl_d3d6`,
`win32.d3d9.test_integration`, `win32.user32.test_user32`,
`win32.test_frame_limit` and `test_native_layout_inventory`. The H1 tests
among them ran on the workstation after `python3 -B scripts/win32/builtins.py`
rebuilt `ddraw.dll`.

### High Contrast Black frames re-pinned in round 1 (row 71)

`build/codex/fx-syscolor-frames/wine-hc-black-open.png` and
`wine-hc-black-controls.png` (today's records) were viewed beside the
frames drawn with the records of 2303e5ff7, the commit that pinned the old
goldens. Both new frames are readable High Contrast Black: black faces,
white text and 1-pixel white control outlines, the white default-button
frame on Open and OK, the purple (#800080) progress bar, the tree view's
dotted lines and the slider; nothing is clipped or overlapping.

- Controls frame (390 x 276, unchanged size): 754 pixels differ, all inside
  the list view's horizontal scroll bar (x 10-217, y 135-151). The bar is
  16 px instead of 17, so its arrow buttons are 1 px narrower.
- Open frame: 423 x 242 instead of 421 x 240. Text and left-aligned
  controls are pixel-identical; the controls anchored to the right and
  bottom edges move with the larger client area, and the size grip is drawn
  at the 16 px scroll-bar size.

Decoding the two High Contrast Black records (`tests/host/desktop/syscolor_dump.c`,
`cfg_scheme_use(&s,"High Contrast Black")`) shows that only size and font
fields changed, the ones `apps/desktop/settings.c` `scheme_skin_metrics`
(fx-arcade, 91111af2f) takes from the skin: scroll bar 17 -> 16 px (item and
`AP_SCROLL_HEIGHT`), active and inactive border 1 -> 3, active and inactive
caption fonts 0 and 1 at 8 points -> font 2 at 10 points, small caption and
palette caption 15 -> 18 px, menu, message, icon and tooltip text 8 -> 9
points, icon spacing 75 x 75 -> 96 x 94, and the caption-width dimensions
20/15/18 -> 18/18/18. The record now also carries the skin-caption flag.
Colours and edges are identical. This matches the fx-arcade scheme change
(a chosen Windows 98 scheme keeps its colours; its sizes and fonts become the
skin's), and it is why High Contrast White, which the dump applies as the
accessibility contrast over Ciuki Blue rather than through `cfg_scheme_use`,
did not move.
