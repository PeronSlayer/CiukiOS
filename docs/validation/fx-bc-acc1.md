# fx-bc-acc1: accessibility, input and system tools (round 7)

- **Directive:** `docs/directives/fx-bc-round7.md`, lane `acc1` (and `fx-bc.md`). Rows AC-3, AC-4, AC-6,
  AC-7, IN-3, IN-8, FT-6, HP-5, SY-9, SY-13, TM-3 of `docs/design/os-feature-inventory.md`.
- **Written:** 2026-11-11 (date checked before writing). Worktree `wt/fx-bc-acc1`, base `wt/beta-img34it` at `a9ecc655b`.
- **Evidence class:** host only (no QEMU, no image). Runtime and hardware checks for the lead are at the end.

## Round 2 (2026-11-11): HP-5, AC-7 files, FT-6 Webdings, AC-4 qualification, Internet Options fit

### Sources

| Topic | Source | Used for |
| --- | --- | --- |
| WinHelp commands | Microsoft [WinHelpA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-winhelpa); numbers from Wine 10.0 `include/winuser.rh`; Wine `dlls/user32/winhelp.c` (dwData sizing) and `programs/winhlp32/winhelp.c` (HELP_CONTENTS/SETCONTENTS/FINDER) | Command semantics: HELP_CONTENTS ignores dwData, HELP_KEY 0x101 exact/Index, HELP_PARTIALKEY "" shows the Index, HELP_WM_HELP 0xc, HELP_SETPOPUP_POS 0xd, HELP_CONTEXTMENU 0xa, HELP_TCARD bit |
| Keyword tables | Microsoft [MULTIKEYHELPA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-multikeyhelpa); helpdeco [helpfile.txt](https://sources.debian.org/src/helpdeco/2.1.3-3/helpfile.txt) (`|xWBTREE`/`|xWDATA`; MULTIKEY footnote letters) | HELP_MULTIKEY tables, A-keywords for ALink |
| HTML Help | Wine 10.0 `include/htmlhelp.h`, `dlls/hhctrl.ocx/hhctrl.c` | HH_* numbers, HH_AKLINK, HH_LAST_ERROR, HH_PRETRANSLATEMESSAGE "not handled" |
| `.acw` files | Resource Kit `wrkapph_4.htm` (save settings to a disk for another computer); Microsoft KB 256956 ([archive](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/256/956.HTM)): double-click applies, then OK | Save on the administrative page, confirmation before applying |
| Webdings mapping | [Unicode N4384](https://www.unicode.org/L2/L2012/12368-n4384.pdf), normative annex mapping and section 6 tables | 222 identities; two independent extractions agree |
| Webdings outlines | Noto Sans Symbols 2 2.008, Noto Sans Symbols 2.003 (already retained), [Noto Sans Math 3.000](https://github.com/notofonts/math/releases/tag/NotoSansMath-v3.000), SIL OFL 1.1 | All 222 identities present; Math supplies U+2296, U+29B8 |
| High Contrast data | Windows 2000 Resource Kit registry reference: [Colors element-name](https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-2000-server/cc957412(v=technet.10)), [Current](https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-2000-server/cc978599(v=technet.10)); Wine 10.0 `dlls/win32u/sysparams.c` | Checked for published scheme values (none, see decision 15) |
| Internet Options | `tests/host/l10n/layout_audit.h` (button need = label + 8) | Italian fit rule |

### Decisions

11. **WinHelp is one command table** shared by user32 and the viewer (`DESK_WH_*`, `DESK_HH_*` in
    `apps/desktop/help_request.h`). The defect was the whole number mapping, not one command: 3 was a keyword
    search refusing dwData 0, 0x101 was refused, 0xd was read as a control map, 0xa was missing. user32 resolves
    SETCONTENTS (per process, per file), HELPONHELP (`topic:help`), CONTEXTMENU (TrackPopupMenu "What's This?",
    dismissal returns TRUE), WM_HELP, SETPOPUP_POS (accepted, not applied) and the TCARD bit; TCARD_DATA and
    TCARD_OTHER_CALLER fail with ERROR_CALL_NOT_IMPLEMENTED. Keyword lists are semicolon separated; exactly one
    topic opens it; none or several leave the page and show the Index with the first keyword (Microsoft's
    "Topics Found" list is the Index list here). Every `|xWBTREE` table is read with its letter; the Index shows
    only K; ALink searches A. HtmlHelp adds HH_KEYWORD_LOOKUP/ALINK_LOOKUP, SAFE_DISPLAY_TOPIC, GET_WIN_HANDLE,
    INITIALIZE/UNINITIALIZE, PRETRANSLATEMESSAGE, GET_LAST_ERROR; `fIndexOnFail` FALSE still shows the Index.
    `.hlp`/`.chm` open in Help through the catalogue (Files and desktop).
12. **`.acw` is a CiukiOS text format**: header `[CiukiOS Accessibility Wizard]`, `version=1`, the access_* lines of
    desktop.cfg (same validators), `text_dpi` (96/120/144) and `mouse_swap`. Parsing is all or nothing. Windows'
    binary `.acw` is unpublished, so Windows-written files are refused with a message, never half-applied. Opening
    a `.acw` (catalogue document type → `control <path>`) shows Accessibility Options and applies on OK, merging
    only what changed (`ac_merge`). Control Panel is not a launcher-catalogue accessory: the association lives in
    a separate `desk_document_types` table and the desktop allows Files to launch `control` only with such a path.
13. **Webdings** follows the Wingdings recipe (FT-6): semantic OFL outlines, symbol cmap, Wingdings line metrics,
    reproducible build; GDI lists `webdings.ttf` among the system faces, so `CreateFont("Webdings",
    SYMBOL_CHARSET)` realises it with GetTextFace "Webdings" and SYMBOL_CHARSET.
14. **Internet Options rows** keep their English boxes and grow to the translated label; the edit field on the
    left gives up the width. English frames are unchanged (the control lane's English goldens pass).
15. **AC-4 qualification.** The sources named in the directive were checked: the Windows 2000 registry reference
    documents `Control Panel\Colors` entries only generically (no per-element values) and `Current` as unused;
    Wine 10.0 has no High Contrast scheme table (`SPI_GETHIGHCONTRAST` reports the feature unavailable,
    `SPI_SETHIGHCONTRAST` is a FIXME). No published primary source gives the Windows 98 binary scheme records, so
    the ReactOS `hivedef.inf` records (fx-hicontrast-r2) stay the colour source. The row is closed as done (host)
    with equality to an installed Windows 98 registry recorded as a qualification limit.
16. **Desktop main**: its poll tables are static, as on the integration branch; round 2 adds no stack array to
    `main()` (frame 4492 bytes, down from 7644).
17. **version.dll facade**: round 1's VerInstallFile VCM copy imports GetWindowsDirectoryA, CreateDirectoryA,
    GetSystemTimeAsFileTime and WriteFile; `scripts/win32/facades.py` did not declare them, so the PE facade did
    not link (`test_real_pe_census_and_unicode_exports`). They are now declared with their stdcall arities.

### Host evidence (round 2)

See `build/codex/fx-bc-acc1.md`, round 2 table. Old-code failures: user32 HELP_CONTENTS with dwData 0 returned
ERROR_INVALID_PARAMETER, HELP_KEY returned ERROR_CALL_NOT_IMPLEMENTED, 0xd read a position as a pointer; the
viewer opened no topic for 0x101 and searched keywords for 3; no A/V tables; `acw_*`, `cp_accwiz_file`,
`desk_document_program`, `webdings.ttf` and the GDI "Webdings" face did not exist; the Italian Internet Options
buttons failed `test_control_lane`.

## Round 1

## Sources

| Topic | Source | Used for |
| --- | --- | --- |
| SerialKeys | Windows 98 Resource Kit, appendix H, `wrkapph_6.htm` "Replacing the Mouse or Keyboard with Other Devices" (owner's extraction, `build/rskt`, read only) | What SerialKeys is, General tab check box and Settings (port, baud rate) |
| GIDEI | Trace R&D Center, *General Input Device Emulating Interface (GIDEI) Proposal*, Draft 2.0, 1994, https://park.org/Guests/Trace/pavilion/gideido1.htm | Character mode, `<esc>` sequences, period terminator, lower-casing, spaces ignored, restart on a new escape, combine/hold/lock/rel, click/dblclick/moulock/mourel/move/goto/anchor/mougo/moustop/moureset, `but1`..`but5`, baudrate 300..19200, NUL status and triple-NUL reset, the key-name aliases |
| SerialKeys on Windows 95/98 | Microsoft KB 260739, "SerialKeys Advanced Usage and Troubleshooting", https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/260/739.HTM | Command examples (`[esc],move,+1,0.`, `[esc],combine,shift,ctrl,enter.`, `mouanchor` toggle), DTR/RTS and XON/XOFF handshaking, the 101-key emulation, short/long beeps, the NT COM ownership note |
| SERIALKEYS, SOUNDSENTRY, SPI | Microsoft Learn: [SERIALKEYSA](https://learn.microsoft.com/windows/win32/api/winuser/ns-winuser-serialkeysa), [SOUNDSENTRYA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-soundsentrya), [SystemParametersInfo](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfoa), [Supporting ShowSounds](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/dnacc/supporting-showsounds-in-your-applications) | Field layouts, reserved `lpszPort`, `lpszWindowsEffectDLL`, `iWindowsEffectOrdinal`, SPIF_UPDATEINIFILE, captions as the program's duty |
| Accessibility Wizard | Resource Kit appendix H, `wrkapph_3.htm` ("Features Available Through Control Panel", 12 high-contrast selections, six through the Wizard) and `wrkapph_4.htm` ("Configuring Accessibility Features with the Accessibility Wizard") | Start menu location, purpose, vision/hearing/mobility grouping, the saved-settings option (not implemented) |
| Signature Verification, VCM | Resource Kit `wrkc27_2.htm` (Windows 98 system tools table: Sigverif.exe, Vcmui.exe) and `wrkc02_1.htm` ("Version Conflicts") | Signed / modified-after-signing semantics; Setup keeps the newer file in `%WinDir%\VCM`, no dialog, restore from VCM |
| CiukiOS signing | `src/kernel/include/ciuki/update.h`, `docs/design/ciukios-update.md` (ECDSA P-256 manifest, `target_identity` = SHA-256 of the new SFC.LST, `APPLIED.TXT identity=`) | The catalogue's authority |
| Time synchronisation | Resource Kit tools media `third_party/mswin98rskt/TMC/NETADMIN.HTM` and `NETADMIN/NETTIME.EXE` strings (`NETTIME [\\computername | /DOMAIN[:domainname] | /WORKGROUP:wgname]`, runs `net time ... /set /y`) | The Windows 98 tool and syntax |
| SMB server time | [MS-CIFS] 2.2.4.52.2 (SMB_COM_NEGOTIATE NT LM 0.12 response: SystemTime FILETIME UTC, ServerTimeZone); Samba `source3/utils/net_time.c` (`cli_servertime`); [MS-SMB] 2.1 direct TCP framing | NET TIME's source of the server clock |
| Touchpad, layouts, disk tools, fonts | Existing records: `docs/design/fx-os-devices.md` (Linux v6.12 synaptics.c/alps.c), `docs/validation/fx-layouts.md`, inventory ST-9..ST-14, `assets/fonts/fallback/README.md` (Unicode N4384) | Row reconciliation (IN-3, IN-8, SY-13, FT-6) |

## Decisions

1. **SerialKeys keys go through the full input path.** Windows injects SerialKeys input like keyboard input, so
   StickyKeys/FilterKeys apply to it; pointer events are exact pixels (`DESK_ACCESS_SOURCE`, as MouseKeys).
2. **GIDEI details the sources leave open:** after a bad byte the interface returns to character mode and types the
   rest (the proposal's error rule); the overflowing byte of a sequence longer than 95 characters is dropped;
   `mougo` speed n moves 20·n pixels per second (GIDEI gives only the range 1..10); `anchor` without a letter is
   KB 260739's toggle (`mouanchor`); the Windows keys (`lwin`, `rwin`, `win`, `apps`) are accepted as a CiukiOS
   extension of the 1994 key list. Bytes 128..255 type nothing (the 101-key emulation has no such keys).
3. **The SerialKeys port is exclusive** while the feature is on (Windows NT behaviour in KB 260739); the Settings
   note says so.
4. **ShowSounds, SoundSentry and SerialKeys are system-wide Win32 settings** carried as desktop input keys 15..21
   (`DESK_INPUT_VALUES` 14 → 21; the snapshot grows from 176 to 204 bytes of the 256-byte channel; ABI rows updated).
   `SSWF_CUSTOM` and `SSTF_CHARS` are refused: the custom-effect fields are reserved and Windows 98 offers neither.
   STICKYKEYS/FILTERKEYS/TOGGLEKEYS/MOUSEKEYS/ACCESSTIMEOUT stay per process (outside this lane's rows).
5. **The Accessibility Wizard lives in Accessibility Options** (one more view of the applet, opened from the General
   tab and from Start > Accessories, `control --panel=accwiz`). Each page applies at once, as Control Panel does;
   Cancel restores the access record, DPI and mouse buttons. `.acw` save/load is not provided (the Windows format is
   undocumented): AC-7 stays partial for that item only.
6. **Signature Verification trusts SFC.LST**, which is SEALED and replaced only by signed updates. When an update
   was applied, its signed identity must match SFC.LST or no file is reported signed. SFC.DAT ("update verification
   information") is never a signature. System files are the catalogue's files, every program under `/Programs` and
   the Windows executable types under `/System` and `/Programs`.
7. **Version Conflict Manager** is fed by `VerInstallFile` with `VIFF_FORCEINSTALL` over a newer version on C:
   (CiukiOS has no Windows 98 Setup that overwrites files); the copy is best effort and never fails the install.
   A restore swaps the files and versions so the same entry restores back, as Vcmui allows switching versions.
8. Both tools are tabs of System Configuration (window widened to 600 px for six tabs) rather than new programs.
9. **NET TIME uses the negotiate clock**, which is UTC and needs no zone arithmetic; Windows 98's own client uses
   the RAP NetRemoteTOD call, which CiukiOS's SMB server does not answer yet (recorded limit).
10. **Rows without code changes:** IN-3 (behaviour complete; Windows 98 per-key parity is a qualification limit),
    IN-8 (settings page exists since fx-os-devices; Windows 98 itself has none), SY-13 (all five tools done (host);
    DriveSpace is ST-13, outside the row), FT-6 (Wingdings complete since fx-os-symbols; Webdings remains), AC-4
    (no change: the open item is equality with original Windows 98 registry data, unavailable), HP-5 (not reached
    in this lane: original layout/popups, advanced macros, binary CHM indexes remain).

## Host evidence (all with `nice -n 19`)

| Suite | Result |
| --- | --- |
| `tests.host.test_fx_bc_acc1` (GIDEI engine, Sigverif/VCM, NET TIME with LeakSanitizer; i686 native + Win32 compile, frame limit on touched functions) | 4 OK |
| `desktop.test_access` (engine, settings with `access_serial`, applet incl. SerialKeys settings, Magnifier High Contrast, Wizard; 15 frames) | 3 OK |
| `tests.host.win32.user32.test_user32` (SERIALKEYS A/W, SOUNDSENTRY, ShowSounds system-wide and persisted) | 5 OK |
| `desktop.test_accessories.test_msconfig` (Signature Verification and Version Conflicts tabs, leak detection on) | OK |
| `tests.host.test_sysrecovery` (all sysrecovery units incl. the new ones) | 1 OK |
| `tests.host.win32.installers.test_installers` (VerInstallFile) | 9 OK |
| ABI oracle (`test_display_driver_model -k test_abi_oracle`) | OK, 4154 checks |
| `desktop.test_v3`, `test_window_model`, `test_g18_shell`, `test_accessories`, `net.test_smb` | 4, 2, 1, 21 (1 skipped), 11 OK |
| l10n `test_l10n`, `test_desktop_lane`, `test_apps`, `test_gaps` | 24, 6, 10, 12 OK |
| l10n `test_control_lane` | 1 failure in Internet Options (fx-bc-nw5 buttons), outside this lane |
| `scripts/l10n.py check` | 7984 strings, catalogues complete |

The old code fails the new assertions: `SPI_GETSERIALKEYS` returned `ERROR_CALL_NOT_IMPLEMENTED`; SOUNDSENTRY/SHOWSOUNDS
never reached `saved_input`; `access_serial` was rejected as unknown; the applet's SerialKeys box was disabled and the
Wizard/High Contrast controls did not exist; sigverif/vcm/nettime did not exist.

Reviewed frames: `access-serial`, `access-general`, `access-magnifier`, `access-wizard-{text,options,color,mouse,finish}`,
`msconfig-sigverif`, `msconfig-vcm`.

## For the lead (QEMU / hardware)

- SerialKeys: a null-modem or socket-backed COM port (`-serial tcp::…`) feeding `\x1b,combine,ctrl,esc.` must open the
  Start menu; `abc` types text in Notepad; `\x1b,move,+50,0.` moves the pointer; three NULs log nothing but reset to
  300 baud. Serial log records: `[access] serialkeys port=com1 baud=300`, and on failure
  `[access] serialkeys port=comN open errno=…`.
- A Win32 program calling `SystemParametersInfo(SPI_SETSHOWSOUNDS, 1, 0, SPIF_UPDATEINIFILE)` must make
  `access_general=1,…` appear in `desktop.cfg` and the Sound tab show ShowSounds on.
- Start > Programs > Accessories > Accessibility Wizard opens the applet on "Accessibility Wizard: Text Size".
- System Configuration: Signature Verification > Start on the installed image lists no "Modified after signing"
  system file; `C:\WINDOWS\SIGVERIF.TXT` is written. Version Conflicts lists entries after an installer forces an
  older DLL (Win32 diagnostic `installer vcm-keep <path>`).
- Terminal: `NET TIME \\<samba or Windows host>` prints the server time; `/SET /YES` as administrator sets it
  (Date/Time applet shows the new time).
