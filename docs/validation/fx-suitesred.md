# fx-suitesred: red host suites before the single update

Head wt/beta-img53L after fx-winunits. Each failure was traced to the commit that changed behaviour and
classified as product or test. No external sources are involved (toolkit and test maintenance only).

| Suite | Cause | Decision |
| --- | --- | --- |
| control_ui, multimedia-midi (windows-standard-it) | MIDI SoundFont list: Italian "Predefinito" in the last column needs 62 px, 56 left (fx-sfoptional layout, widths unchanged since) | Product: SoundFont column 160 -> 150 px (apps/control/midisf.inc) |
| control_ui goldens (204 frames) | Text-only winunits (KB/MB), fx-caretblink, the midi and Virtual Memory fixes | Every changed frame viewed (ciuki-blue en/it fully, windows-standard en/it midi, adapter, VM, accounts), then re-recorded |
| Virtual Memory dialog | One label padded with spaces carried both captions | Product: two labels over their edits (24 and 180), msgids "Minimum (KB)" / "Maximum (KB)", Italian catalog and search index regenerated |
| game_properties | fx-cpia3: System opened from Home starts on General, test re-selected tab 6 before the open | Test: assert General, then select Startup; 11 frames viewed, re-recorded |
| deskui dialog_places | fx-caretblink: du_next_deadline includes the focused filename caret blink (due now) | Test: assert the Places poll via du_dialog_deadline and next <= 500 ms; places-save-small re-recorded |
| deskui help_toolkit | fx-caretblink: focused edit draws the caret in help-tooltip | Frame viewed, re-pinned |
| l10n test_fit, wordpad s-find | Italian find bar overflowed the window by 1 px even with the edit at its 80 px floor | Product: edit may shrink to 40 px (apps/wordpad/app.c); English layout unchanged |
| control_providers test_toolkit | Five frames changed by later toolkit work; viewed | Re-recorded (control-completion-goldens.json) |
| netsurf test_amendment | Upstream Messages exists only after the port build | Test: skip the upstream key cross-check when the generated file is absent |
| test_q3perf3 | struct xddx_dri1 moved into a header; the harness extracts a product slice | Harness: include xddx/include/dri1.h |
| test_tasks | Fails only when run as a script (relative import); passes as a module | No change |
