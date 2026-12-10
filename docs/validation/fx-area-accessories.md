# fx-area-accessories: accessories and system programs (area 3 of fx-areas)

Written 2026-11-19. Directive `docs/directives/fx-area-accessories.md` (in git history) under `docs/directives/fx-areas.md`. Host
evidence only: every row below is **done (host)** at most; **done (runtime)** is set by the lead from the self-test
(`docs/directives/fx-area-selftest.md`). The self-test program table is `apps/desktop/selftest_programs.h`
(one row per program, bounds for opening and loading), pinned by `tests/host/desktop/test_area_accessories.py`.

## 1. Method and sources

For each program: the Start-menu entry, the menu bar, the commands a Windows 98 user reaches and what they do with real
data, against the Windows 98 Resource Kit text (`build/rskt`, read-only) and the program's documented behaviour.

- Registry Editor: Resource Kit ch. 31 "Administrating with the Registry" (`wrkc31_3.htm`): Find (key, subkey, value
  name or data), Import Registry File, Export Registry File (branch or All), a confirmation after Import that the file
  was entered, `.reg` association. Menu names Registry/Edit/View/Help, Rename and Copy Key Name follow the Windows 98
  program (Favorites arrived with Windows XP, so none is added).
- Volume Control (`sndvol32`), Sound Recorder, Paint, HyperTerminal and Telnet: Resource Kit ch. 12 "Overview of
  Multimedia" (`wrkc12_2.htm`, Recording, Editing and Playing Audio), `RK-comp` component list, and the Windows 98
  program menus (File ▸ Save/Revert, Edit ▸ Copy To/Paste From, Edit ▸ Copy/Paste/Select All).
- System Information (`msinfo32`): ch. 27 "Troubleshooting Tools" (`wrkc27_2.htm`), File ▸ Save, Print, Exit.
- Menu organisation of Accessories: ch. 5 Table "Optional components" (`RK-comp`); Sound Recorder, Media Player, CD
  Player and Volume Control belong to Entertainment.

## 2. Per-program table (before / after)

"Compared" means the menu structure and commands were compared with Windows 98 in this lane; programs not listed as
compared have no finding yet (see section 4).

| Program | Before | After |
| --- | --- | --- |
| Registry Editor (`regedit`) | Menus File (Import, Export, Refresh) and Edit; no View menu; no Exit; no Rename (key or value), no Copy Key Name; no right-click menus; Import ended silently; Find Next with nothing to find showed an error; no status-bar toggle | Menus Registry (Import Registry File, Export Registry File, Exit), Edit (New key/string/integer/boolean/binary, Modify, Delete, Rename F2, Copy Key Name, Find Ctrl+F, Find Next F3), View (Status Bar, Refresh F5), Help; key and value rename by copy-then-delete with rollback and refusal of an existing name, a root and the (Default) value, case-only renames through a scratch key; right-click menus for a key, a value and the empty list; Import ends with "Information in x.reg has been successfully entered into the registry."; Find Next without a search opens Find; View ▸ Status Bar hides the bar and returns its row to the lists. `regedit_test.c` |
| Sound Recorder (`recorder`) | Only Save As; New and Open on an edited recording refused with a status line; no Revert; **not in the Start menu** (it fell into the Developer folder) | File ▸ Save (back into the open file; unnamed asks for a name), Save As, Revert (enabled only for an edited, named file), Save/Discard/Cancel prompt on New and Open (Save on an unnamed recording goes through Save As and then continues); Start > Programs > Accessories > Entertainment lists Sound Recorder. `recorder_test.c`, `test_area_accessories.py` |
| Volume Control (`mixer`) | Options had only Refresh, no way to leave by menu | Options ▸ Exit (after a separator). `mixer_test.c` |
| Telnet (`telnet`) | Edit ▸ Copy copied the whole screen; no mouse selection, no Select All | Real mouse selection (press, drag, release, highlighted in the system selection colours, a click selects nothing, new output clears it), Edit ▸ Copy needs a selection, Select All takes the whole buffer including scroll-back, Paste unchanged. `telnet_test.c` |
| Serial Terminal (`serial`) | No Edit menu: no copy, no paste, no selection | Edit menu (Copy, Paste, Select All) and the same selection; Paste types the text to the port, one carriage return per line break, and reports a short send. `serial_test.c` |
| System Information (`sysinfo`) | File had Save As Text and Exit only | File ▸ Print (Ctrl+P) hands the same report text to the shared print dialog; a refusal is reported. `systools_ui_test.c` |
| Paint (`paint`) | Edit ended at Select All | Edit ▸ Copy To... (selection to a BMP/PNG/GIF/JPEG file, free-form holes in the background colour, clipboard untouched) and Paste From... (a picture file becomes the floating selection). `paint_test.c` |
| CiukNote (Notepad) | compared | File, Edit (incl. Time/Date F5, Find, Replace, Go To), Format (Word Wrap, Font), Status Bar, Help match Windows 98; no finding |
| WordPad | compared | superset of the Windows 98 menus (Insert Object, Links, Bullet Style, Tabs, print preview); no finding |
| Calculator | compared | Edit, View (Standard, Scientific, Digit grouping), Help; Dec/Hex/Oct/Bin, angle units, Inv/Hyp, statistics keys as Windows 98; no finding |
| Character Map | compared | Windows 98 has no menu bar; Help only here; no finding |
| Briefcase | compared | File, Briefcase (Update Selection, Update All, Split from Original, Find Original) match Windows 98; no finding |
| Clipboard Viewer | compared | File (Open, Save As, Exit), Edit (Delete), Display; no Help menu (minor) |
| Media Player | compared | File, Edit (Copy Object), Device, Scale, Options; no Close, Selection or Help menu (section 4) |
| Image Viewer (Imaging) | compared | File, View, Annotation, Help with print, page thumbnails and scan; no finding |
| Mail and News | compared | File, Edit, View, Tools, Message, Help; no finding in the menu structure |
| Log Viewer, ScanDisk, System Configuration, Resource Meter, System Monitor, Task Manager, Scheduled Tasks, Disk Management, Hardware Report, Printers, Welcome, Help, CD Player, Phone Dialer, Direct Cable Connection, Music Player, Backup, Disk Cleanup, Disk Defragmenter, Drive Converter | not compared in depth | no finding recorded; each has a self-test row (open, load within the bound, close). The disk tools are Files `--disk-tool` windows, already covered by the Files lane tests |

Dead-menu audit (class check, scratchpad script, not committed): every command id of a menu template in the 17 app
directories was matched against a comparison or case in the same directory; the only unmatched ids were range tests
(`MN_BEGINNER..MN_EXPERT`, the Registry Editor's `RE_NEW_*` range, Files `FC_VIEW`) and the Printers View ▸ Refresh,
which runs through the generic worker command. No dead item was found.

## 3. Self-test rows

`apps/desktop/selftest_programs.h` lists 36 programs (30 native, 2 Win32 shell targets, 4 Files disk tools) with
their inventory row, launch kind and bounds. The check each row stands for: the program starts through its normal
Start-menu path, shows its window within `open_ms`, has its data on screen within `load_ms` (registry tree, report
text, device list, queue) and closes. `test_area_accessories.py` fails when a directive program lacks a row, a row
names an unknown inventory id, a native row is not in the shell catalogue or the build, a Win32 row has no target, or
a disk-tool row is not a Files tool. The Sound Recorder row would have failed before this lane.

## 4. Remaining gaps (for the lead)

- Registry Editor: Print, Find options (look at keys, values or data; whole string), Export range All (a registry
  file holds one root by contract, so All needs one file per root), the splitter.
- Volume Control: Properties (visible lines) and Advanced Controls; Sound Recorder: Edit ▸ Paste, Audio Properties,
  Help menu; Media Player: Close, Selection, Help; Paint: Print Preview, Send, recent files, View Bitmap, custom zoom;
  Serial Terminal: Print and Page Setup; Telnet: Help Topics; Clipboard Viewer: Help menu.
- The programs marked "not compared in depth" need the same menu-by-menu pass and a data pass on the trial machine.
- Start menu: `netshare`, `printspool` and `ciuki-update` are installed in `/Programs` but absent from the shell
  table, so they also fall into the Developer folder; that belongs to fx-iconaudit (Start-menu organisation) and is not
  changed here.
- Runtime: nothing here is runtime evidence. The selection drag, the Regedit rename on the real registry store and
  the Sound Recorder prompt need the self-test or a trial.

## 5. Verification

Commands and exit codes are in `build/codex/areaacc-report.md`.
