# Runtime checks for core, network and system inventory rows

Directive: [fx-cxrtstnw](../directives/fx-cxrtstnw.md). This is an authored-check
record, not evidence of execution on CiukiOS. The lead collects runtime results
for the installed image through `ciuki-areatest`.

## Round 3 research decisions (2026-11-24)

Before implementation, the following primary sources were read again and
compared with the integrated round 2 code:

- Microsoft [Mouse Input Overview](https://learn.microsoft.com/en-us/windows/win32/inputdev/about-mouse-input):
  use the existing desktop pointer/capture path, including held modifiers and
  cancellation; do not dispatch application commands from a test target.
- Microsoft [WM_GETMINMAXINFO](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-getminmaxinfo):
  tracking limits are outer window dimensions. `u32_limits` converts these to
  desktop client limits. Observe actual content dimensions against those
  limits and require a fixture that supplies both nondefault bounds.
  The fixture independently samples [GetWindowRect](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getwindowrect)
  on its size notifications and requires the requested 220×160 and 460×320
  outer rectangles, rather than trusting the desktop's converted limits alone.
- Microsoft [WM_DROPFILES](https://learn.microsoft.com/en-us/windows/win32/shell/wm-dropfiles):
  only an actual accepted drop, with the receiving application querying and
  freeing its HDROP, proves the Windows receiver route. A file operation in
  Files alone cannot establish that row.
- Microsoft [GDI Print API](https://learn.microsoft.com/en-us/windows/win32/printdocs/gdi-print-api-functions):
  a completed, independently drained job and its output are required in
  addition to Print/Page Setup dialogs. Extend the existing isolated queue
  argument to the browser before attempting browser printing.
- Owner's read-only Windows 98 Resource Kit, Appendix G `wrkappg_1.htm`:
  F1 opens contextual Help, Shift+F1 enters What's This, Ctrl-drag copies,
  Ctrl+Shift-drag links, Ctrl-double-click opens a new folder window and
  Shift-close closes its parent windows. These are input recipes, not
  substitutes using menu commands.

The new recipes use the existing `ui` kind. The remaining-gap table in the
round 3 report distinguishes missing safe fixtures/rollback from disruptive
operations and unavailable devices. Host qualification does not establish a
runtime PASS on the owner's installed image.

Safety audit: Files' existing private Undo option did not isolate its separate
history/view publication. Fixture sessions now retain that navigation state
in memory; a changed fixture view cannot overwrite the owner's saved record
(the host oracle compares its bytes). Native fixture initialization also avoids
CiukNote font migration, Paint palette/MRU migration and the WordPad/Paint
Outgoing-directory creation. These guards apply only to the already explicit
self-test session arguments; the production operations under test are unchanged.

## Round 1 research and implementation decisions

The Windows 98 Resource Kit was read from the lead's read-only extraction under
`build/rskt` in the lead's main tree:

- Chapter 5, `wrkc05_8.htm`, Table 5.15: Startup menu and Safe Mode require a
  restart. They cannot be exercised by a desktop session that must stay alive.
- Chapter 10, `wrkc10_5.htm`: Disk Cleanup removes temporary files, Recycle Bin
  and Internet-cache contents; conversion changes the boot record and FAT and
  has no reverse conversion. Neither operation may target the owner's disk.
- Chapter 15, `wrkc15_3.htm`: Winipcfg displays live IP configuration. Releasing
  the interface used by SSH would break the observation channel.
- Appendix G, `wrkappg_1.htm` and `wrkappg_3.htm`: application/menu keyboard
  commands and accessibility shortcuts. The existing runner injects keys only;
  pointer-dependent operations cannot be proved by opening a window.

Microsoft's primary API references were checked before implementation:

- [WSAStartup](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-wsastartup):
  negotiate each DLL's version before using its sockets, then WSACleanup.
- [select](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-select):
  wait with a finite timeout before receiving; loopback needs no LAN server.
- [AddFontResource](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-addfontresourcea):
  load a font for text output and remove the resource after use. CiukiOS's
  `gdi32/font.c` keeps these additions in its process-local face table. Use a
  uniquely named authored raster sample, remove it before exit and never
  install it in the registry or Fonts folder. AddFontResourceEx is not
  implemented; the check uses the Windows 98 AddFontResource entry point.
- [GetGlyphIndicesW](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-getglyphindicesw):
  missing-glyph marking distinguishes real symbol coverage from substitution.
- [WM_QUERYENDSESSION](https://learn.microsoft.com/en-us/windows/win32/shutdown/wm-queryendsession):
  session shutdown asks every application and a veto cancels it. The current
  runner has no isolated session transaction; sending messages to a fixture
  alone would not prove the desktop's shutdown sequence.
- [GDI printing functions](https://learn.microsoft.com/en-us/windows/win32/printdocs/gdi-print-api-functions):
  StartDoc creates a print job; opening/cancelling Print proves only the dialog
  route, not printing or a printer driver.

The implementation uses the existing `ui` and `win32` kinds. Concrete `gap=`
reasons remain where the complete row cannot be proved safely by those paths.
No runtime PASS is inferred from host tests, a screenshot alone or an absent
rejection record.

- [acmStreamConvert](https://learn.microsoft.com/en-us/windows/win32/api/msacm/nf-msacm-acmstreamconvert):
  prepare the buffers, convert synchronously with START/END, check consumed and
  produced byte counts, unprepare and close. The codec samples/goldens are the
  authored corpus already used by `win32_codecs`, not recordings.
- [ICDecompress](https://learn.microsoft.com/en-us/windows/win32/api/vfw/nf-vfw-icdecompress):
  decode a single frame and check the output bytes. `VFWAPIV` is cdecl; the
  pinned [Wine 10.0 specification](../../tests/host/win32/wine_specs/dlls/msvfw32/msvfw32.spec)
  explicitly confirms it. The fixture builder now admits this specific
  undecorated import while continuing to reject unknown imports.
- [CreateTextFile](https://learn.microsoft.com/en-us/office/vba/language/reference/user-interface-help/createtextfile-method):
  returns a TextStream. Both scripts write `42` beside their own ScriptFullName;
  the runner reads the resulting file after the associated host has ended.

## Checks and safety

Run only this directive's checks, from the lead's SSH shell:

```
ciuki-areatest run only=cx.
```

The console user must be an administrator for `cx.boot_log`: reading system
logs retains the existing account check. A failure to read is a failure, not
an empty-log PASS. Nobody may use the console during a scripted run.

| Check | Rows | Operation and positive proof | Bound |
| --- | --- | --- | --- |
| `cx.floppy` | ST-5 | Already mounted A:/B:, exclusive scratch directory, known text, Files copy into a subfolder, byte-identical readback and successful copy-job record | 120 s |
| `cx.ntfs` | ST-16 | Same operation on a mounted NTFS volume other than C:; no volume loading, formatting, mounting or attribute changes | 90 s |
| `cx.boot_log` | BT-6 | Open Log Viewer, F5, settle, close; the production read of current BOOT.LOG must succeed and contain bytes | 30 s |
| `cx.codecs` | MM-8 | IMA/MS ADPCM through ACM and RLE/Video1/Cinepak through VfW; exact authored PCM/pixel goldens, all resources closed, exit mask zero | 30 s |
| `cx.winsock` | NW-7 | Load both socket DLLs, negotiate 1.1/2.2, send and receive distinct payloads in both directions over UDP and TCP loopback, finite select waits, nonblocking sockets, short TCP transfers handled, all sockets closed and WSACleanup | 60 s |
| `cx.fonts` | FT-1, FT-2, FT-6 | TrueType face/metrics and rendered ink, authored FNT 2.0 in NE FON with exact 3x8 pixels, a missing base glyph rendered by linking, Wingdings/Webdings face-local symbol glyphs and ink | 45 s |
| `cx.scripts` | AX-14 | Shell-open scratch .vbs and .js through their installed associations; each engine/FSO writes its own `.out`, read back as `42` | 60 s |

Bounds follow the existing 20–30 s program, 60 s Files navigation and 60–90 s
script checks. Floppy gets 120 s for its seeks. These are authored budgets for
the Pentium III, not measurements or performance claims.

`media:floppy` and `media:ntfs` are new `ui` verbs, permitted only as the first
step. They query `/dev/media` without any LOAD/FORMAT/REMOVE request. An absent
medium gives `SKIP floppy_media_absent`/`ntfs_media_absent`; an existing mount
that refuses scratch creation with EROFS/EACCES/EPERM gives `*_not_writable`.
Missing media service gives `media_service_absent`. Device/query I/O errors
fail. The selected folder `/mnt/<letter>/CiukiAreaTest<pid>` is created with
exclusive mkdir; EEXIST fails without touching that folder. Generation is
checked against both the state and filesystem query before every step and
recursively during cleanup. A changed/unmounted volume fails `media_changed`
and is never cleaned through the replacement mount; a newly created scratch
folder can remain on the original removed medium. Failed cleanup fails the
check. Ordinary UI checks retain their existing report-folder scratch path.
Files still uses its private Undo journal. The media checks leave no clipboard
operation on an owner's file.

`mktext` accepts `\q` as a quote in its value, alongside the existing `\n` and
`\\` escapes. This permits VBScript strings without breaking manifest token
quoting or the 112-byte operand bound. Raw quotes and paths escaping scratch
remain refused. No new check kind, syscall, public record or SDK header is
introduced. The three additional RTFM modes are staged by the existing
`builtins.py` fixture loop. Cleanup failure now sets fixture exit bit 30.

### Remaining rows

All 53 target placeholders have been resolved as nine rows with checks and
44 concrete gaps. These gaps are still UNCHECKED. Some are inherent to a live,
keys-only installed-session run; others need a future isolated harness or an
authored payload. They are not claims that the underlying feature is absent
or that future runtime coverage is impossible. In particular, the live
Winipcfg display is already covered by Control Panel, but its Release/Renew
operation is not covered here; Backup's UI is not a proof of System Recovery.

| Row | Manifest gap |
| --- | --- |
| BT-2 | `requires_restart_into_loader_menu` |
| BT-3 | `requires_separate_safe_mode_boot` |
| BT-5 | `startup_audio_before_driver_no_playback_oracle` |
| BT-8 | `requires_unclean_shutdown_and_restart` |
| BT-9 | `writes_boot_sectors_of_inserted_floppy` |
| BT-10 | `requires_two_failed_driver_boots` |
| BT-13 | `setup_repartitions_installed_system_disk` |
| SD-2 | `session_end_queries_all_owner_windows` |
| SD-4 | `reboots_and_terminates_runner` |
| SD-6 | `ends_console_session_and_runner` |
| SD-7 | `physical_power_button_ends_or_suspends_session` |
| SS-5 | `requires_logon_and_startup_key_changes` |
| SS-6 | `policy_editor_excluded_by_owner` |
| DT-1 | `no_runtime_desktop_icon_picture_census` |
| DT-3 | `needs_pointer_drag_and_saved_icon_restore` |
| DT-4 | `marquee_and_ctrl_shift_click_need_pointer` |
| DT-7 | `send_to_targets_outside_scratch` |
| DT-9 | `no_wallpaper_pattern_restore_transaction` |
| DT-11 | `needs_pointer_drag_input_is_keys_only` |
| FT-5 | `dpi_recreates_session_no_restore_transaction` |
| PR-2 | `no_isolated_printer_driver_queue` |
| PR-4 | `printing_needs_isolated_queue_for_all_apps` |
| PR-5 | `startdoc_uses_installed_printer_queue` |
| PR-6 | `needs_parallel_printer_and_dos_peer_fixture` |
| IN-8 | `needs_physical_touchpad_gestures` |
| AC-6 | `needs_serialkeys_input_device` |
| PW-7 | `hibernates_and_terminates_runner` |
| TM-3 | `changing_rtc_changes_request_and_ssh_clocks` |
| ST-10 | `moves_owner_volume_clusters` |
| ST-11 | `cleans_user_temp_bin_and_cache_not_scratch` |
| ST-12 | `irreversible_fat16_volume_conversion` |
| ST-14 | `system_recovery_rewrites_installed_system` |
| NW-4 | `dhcp_release_disconnects_observing_ssh` |
| NW-6 | `no_isolated_hosts_lmhosts_resolver_namespace` |
| NW-13 | `needs_ipx_spx_netbios_lan_peer` |
| NW-15 | `tray_status_tooltip_needs_pointer_hover` |
| SY-8 | `fault_probe_rotates_owner_crash_snapshots` |
| HP-3 | `context_help_needs_pointer_click` |
| HP-4 | `tooltip_needs_stationary_pointer` |
| HP-5 | `no_authored_hlp_chm_viewer_fixture_on_image` |
| ER-1 | `fault_probe_rotates_owner_crash_snapshots` |
| ER-2 | `fatal_exception_would_stop_system` |
| ER-3 | `desktop_crash_ends_owner_windows_and_runner` |
| ER-6 | `requires_system_memory_or_disk_exhaustion` |

## Inventory repair and evidence boundary

The initial check-manifest found two XF tables in the inventory. The duplicate
five-column table was consolidated into the canonical six-column table. XF-5's
newer fx-xf5 evidence and XF-6's newer fx-xf6 evidence are both retained; no
feature status was promoted. This removes all six duplicate-ID problems.

The exact font recipe is executed over production GDI/FreeType by
`tests/host/font/test_fallback.py` (its existing default UBSan policy). The
codec recipe is also linked into the production codec host corpus. Winsock's
host transport exercises success, partial transfers, corrupt payloads,
missing imports, failed calls, finite waits and complete handle cleanup.
`media_test.c` exercises absence, unwritable media, installed-volume exclusion,
exclusive creation, collision refusal, I/O failures and media replacement.
C/Python grammar tests reject misplaced/unknown media steps.

Host test commands and their actual results, including sanitizer restrictions,
are recorded in `build/codex/cxrtstnw-report.md`. There is no QEMU, image-build
or physical-machine evidence in this worktree. The lead must run the host
sanitizer gates on a host permitting LeakSanitizer's ptrace scan, then run the
seven checks on the integrated image before any row becomes done (runtime).


## Round 2 merge checkpoint before the amendment (2026-11-24)

The worktree's already-started merge retains both runtime-check lanes. The
C/Python UI parsers accept both media selection/quote escapes and the
window-state/clipboard verbs. Cleanup retains both the mount-generation guard
and clipboard cleanup. KB-16 keeps its property-tab check; KB-17 keeps its
accessibility reason; DT-1 keeps its concrete picture-census reason.

The RTFM fixture mode namespace was reconciled: codecs 7, Winsock 8, fonts 9,
and clipboard text 10. The build/import host test requires unique mode values
and the actual USER imports of the clipboard branch, so a valid PE containing
the codecs branch cannot silently stand in for the clipboard program.

Primary sources checked for this merge and the pending infrastructure:

- Resource Kit Appendix G, `wrkappg_1.htm` (lines 29-35, 94-98, 166-186),
  `wrkappg_2.htm` (lines 24-108), `wrkappg_3.htm` (lines 24-41), and
  `wrkappg_4.htm` (line 24), in the lead's read-only extraction. Retain the
  independent keyboard/property-tab proofs and accessibility hold-time gap.
- Microsoft [Using the clipboard](https://learn.microsoft.com/en-us/windows/win32/dataxchg/using-the-clipboard)
  describes private, text and callback-based formats. Retain the empty-owner
  precondition and cleanup; a text snapshot cannot restore every owner callback.
- Microsoft [DialogBoxIndirectParamA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-dialogboxindirectparama)
  describes the in-memory dialog route used by both EDIT fixtures. Keep the
  existing independent clipboard EDIT rather than replacing it with a direct
  native buffer read.
- Microsoft [Mouse Input Overview](https://learn.microsoft.com/en-us/windows/win32/inputdev/about-mouse-input),
  [notification area](https://learn.microsoft.com/en-us/windows/win32/shell/notification-area)
  and [MDI](https://learn.microsoft.com/en-us/windows/win32/winmsg/about-the-multiple-document-interface)
  describe hit-tested/captured mouse messages, icon callbacks and child windows.
  These support the lead's requested future fixtures; no implementation or
  runtime qualification of those paths is claimed by this merge checkpoint.

Manifest validation: 351 rows, 192 checks, 250 rows with a check, zero problems.
At this checkpoint the area host gate failed at LeakSanitizer's ptrace restriction
(53 tests: 43 pass, nine failures and one error at sanitized process exit).
Leak detection remains enabled. Round 2 step 0 explicitly requires green area
host tests before proceeding, so infrastructure changes and new row conversions
were pending that checkpoint or an explicit lead amendment. The amendment and
subsequent implementation are recorded below. Exact commands
and further verification results are in `build/codex/cxrtstnw-report.md`.

## Round 2 infrastructure after the lead amendment (2026-11-24)

The amendment at the directive's end accepts the merge checkpoint and permits
`ASAN_OPTIONS=detect_leaks=0` in this sandbox. It supersedes the LSan blocker
and pending-infrastructure statement above. Repository sanitizer defaults are
unchanged. Work remains uncommitted, including the already-started merge;
the index has not been changed.

The `cx2.` recipes add actual pointer input, read-only state observations,
scoped window arrangement, settings rollback, MDI/tray/clipboard/PIF fixtures
and an isolated printing queue. [Design section 14](../design/area-selftest.md#14-pointer-and-shared-runtime-fixtures-fx-cxrtstnw-round-2-2026-11-24)
specifies the protocol, grammar and safety boundaries. The current exact
check list, row mappings, commands/results and all remaining gaps are in
`build/codex/cxrtstnw-report.md`. A host PASS proves the relevant host model,
transport or authored fixture, and is not an installed-system runtime PASS.

Primary sources were compared with production implementations before coding:

- Microsoft [mouse input](https://learn.microsoft.com/en-us/windows/win32/inputdev/about-mouse-input)
  and [WM_GETMINMAXINFO](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-getminmaxinfo):
  movement/buttons must traverse normal hit testing/capture. Inspection of
  `input.c`, `desk_resize` and the protocol selected ABSOLUTE/BUTTON injection
  and observed geometry; no shortcut calls into Files or Help were added.
  Eight-border/limit runtime recipes remain a named gap.
- Microsoft [notification area](https://learn.microsoft.com/en-us/windows/win32/shell/notification-area)
  and [Shell_NotifyIconA](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shell_notifyicona):
  use the v1 structure and ordinary mouse callbacks, tooltip and popup-menu
  processing, without inferring later balloon/version behavior for Windows 98.
- Microsoft [MDI](https://learn.microsoft.com/en-us/windows/win32/winmsg/about-the-multiple-document-interface)
  and [TranslateMDISysAccel](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-translatemdisysaccel):
  create a real MDICLIENT/children, translate the message loop and prove
  activation change, child close, system menu and same-process window cycling.
- Microsoft [Using the Clipboard](https://learn.microsoft.com/en-us/windows/win32/dataxchg/using-the-clipboard)
  and [Clipboard Formats](https://learn.microsoft.com/en-us/windows/win32/dataxchg/clipboard-formats):
  retain ownership/delayed rendering semantics and explicitly release the
  private-format allocation. Observe formats without rendering, then native
  GET triggers WM_RENDERFORMAT. Empty-owner preconditions protect user data.
- Microsoft [GDI Print API](https://learn.microsoft.com/en-us/windows/win32/printdocs/gdi-print-api-functions):
  check StartDoc/StartPage/output/EndPage/EndDoc/DeleteDC and actual file output.
  Native and Win32 roots are process-local, while a production worker drains
  scratch jobs; no installed queue or hardware port is used.
- The read-only Windows 98 Resource Kit Appendix G (`wrkappg_1.htm` through
  `wrkappg_4.htm`) supplies keyboard/menu and accessibility hold timings.
  `settings.c` reads accessibility flags in hexadecimal: `46` enables the
  High Contrast hotkey/availability bits without the confirmation bit. The
  recipe starts with all features off and restores the original settings.
- Resource Kit chapter 25 `wrkc25_3.htm` (PIF properties/memory/MS-DOS mode)
  and Wine 10.0's [PIFEX reader](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/programs/winevdm/winevdm.c)
  inform the authored PIF. Wine's file format is the reference here; Windows
  NT NTVDM architecture is not used as a model for Windows 98 V86 sessions.
  The production codec's executable profile deliberately resolves the
  non-fullscreen flag to the owner's Graphics-mode policy; it is not changed.
- Resource Kit chapter 11 (`wrkc11_1.htm`, `wrkc11_4.htm`) distinguishes
  application/driver/spooler/output paths. A three-driver file fixture is
  separate from the unfinished all-application and DOS LPT workflows.

Host verification includes the C/Python grammar and record codecs, pointer
release at every injected failure, real desktop pointer hit testing/capture
and arrangement scope, real Files row geometry, toolkit observer publication,
exact settings restoration, independent fixture event omission, PE/import
validation, shared clipboard and private print transport. LSan and i386 H1
reruns belong to the lead outside the sandbox; neither is a decision blocker.
QEMU, image/hardware evidence and leak qualification are not claimed here.
