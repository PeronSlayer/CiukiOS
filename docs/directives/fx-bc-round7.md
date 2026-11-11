# fx-bc round 7: remaining network and DOS rows (owner away 2026-11-11 to 11-13)

- **Written:** 2026-11-10 22:45 by the lead.
- **Owner decision 2026-11-10 22:23:** no hardware image until he returns; use the two days to complete the
  missing features, so that the image he receives is complete and working. Lanes follow `fx-bc.md`
  (research the Windows 98 behaviour, implement completely, write host tests that fail on the old code,
  run toolkit frames through the real toolkit, compile for i686, add ABI oracle rows, update the inventory row).
- **Base:** `wt/beta-img34it` at `571800816` or later. Each lane has its own worktree.

## Lane `nw3` (worktree `../CiukiOS-wt-fx-bc-nw3`)

Inventory rows NW-13 and FM-36 (`docs/design/os-feature-inventory.md`). Their remaining text:

1. **NetBIOS API for programs and games (NW-13).** "General game NetBIOS APIs and resolver-side WINS remain
   open."
   - The Win32 `Netbios()` NCB interface in `netapi32`: NCBADDNAME/ADDGRNAME/DELNAME, NCBCALL/LISTEN/SEND/RECV/
     HANGUP, NCBDGSEND/DGRECV/BCST, NCBASTAT (including the adapter MAC that programs read), NCBENUM,
     NCBRESET and NCBCANCEL, with async post routines and events. It must run over the existing NetBIOS-over-TCP
     (RFC 1001/1002) name, session and datagram services in `apps/netshare/`.
   - The DOS INT 5Ch NetBIOS interface for DOS VMs, as Windows 98 VNETBIOS provides it, with the same
     services and NCB semantics.
   - The resolver-side WINS client (H-node order: WINS, broadcast, LMHOSTS) for name queries.
   - Sources: the IBM NetBIOS Application Development Guide, RFC 1001/1002, Microsoft `Netbios` documentation,
     Wine `dlls/netapi32/netbios.c` and Samba `nmbd`.
2. **Map Network Drive remainder (FM-36):**
   - volume-space queries over SMB (`GetDiskFreeSpace(Ex)` on a mapped drive and on a UNC root, from
     TRANS2_QUERY_FS_INFORMATION) instead of the explicit failure;
   - the prompt for an unmapped UNC path that needs credentials;
   - the persistent per-user password cache (Windows 98 `.PWL` behaviour: remember a password, unlocked at
     logon, cleared on request);
   - the remaining metadata, volume and section APIs named in the row.
   - Sources: MS-CIFS/MS-SMB, Wine `mpr`.

## Lane `dos2` (worktree `../CiukiOS-wt-fx-bc-dos2`)

Inventory row DOS-3. Its remaining items:
- **Protected system-range and provenance interface** for PIF settings, as named in the row.
- **The Suggest MS-DOS mode / Configuration wizard** of the MS-DOS mode Advanced settings, in CiukiDOS
  naming: never "MS-DOS mode" in the UI. The wizard proposes CONFIG/AUTOEXEC options (EMS, mouse, CD-ROM,
  disk cache, sound driver lines) from the program and the machine, as Windows 98 `APPS.INF` and its
  wizard do.
- **Complete foreign custom PIF records:** read and write every Windows 9x PIF section (the 386 Enhanced,
  Windows 286, Windows NT 3.1/4.0 sections and the Windows 98 VMM sections) with round-trip preservation of
  unknown sections.
- **Private AUTOEXEC PATH discovery:** the program's PATH as Windows 98 derives it.
- Sources: the Windows 98 Resource Kit (`build/rskt`, read only, never copied into tracked files), Microsoft
  KB articles on PIF and `APPS.INF`, and the published PIF format descriptions.

## For both lanes

- No QEMU, no image builds, no commits, no helper agents.
- Run long suites with `nice -n 19`.
- Report in `build/codex/fx-bc-<lane>.md`, including the checks the lead should run in QEMU.

## Lane `dos3` (added 2026-11-11 00:20, worktree `../CiukiOS-wt-fx-bc-dos3`)

This lane closes DOS-3 after `dos2` (`5c8eff953`, `build/codex/fx-bc-dos2.md`).

- **What dos2 left:** page-level write trapping of the protected DOS system memory in the V86 monitor. dos2
  records the system ranges at the DOS kernel bind, refuses INT 21h output into them, and re-checks the
  kernel structures at EXEC, child creation and exit.
- **What to do:** as Windows 98 does for "Protected", write-protect the pages that hold only DOS system
  structures while application code runs. A guest write from application code to them stops the VM with the
  same `protected_violation` record; kernel and driver code keep write access.
  - Use the existing V86 page tables and the paged-VM machinery.
  - The cost must be bounded: no fault on the normal paths of DOOM, Keen, Duke3D or Warcraft II with
    Protected on (replays).
  - Sources: Windows 98 Resource Kit "Protected" (read only), and the DOS memory layout of the unified kernel.
- **Host tests:** a violation fixture that fails on the old code, `--dosvm` green, and the game replays not
  regressed.

## Lane `nw4` (added 2026-11-11 00:32, worktree `../CiukiOS-wt-fx-bc-nw4`, based on `wt/fx-bc-nw3`)

This lane closes FM-36 after `nw3` (`ce28d84d6`, `build/codex/fx-bc-nw3.md`). Remaining work:
- **Timestamps:** setting creation, access and write timestamps over SMB (`SetFileTime` and DOS 5701h/5705h/
  5707h on mapped drives and UNC paths), with TRANS2_SET_FILE_INFORMATION / SET_PATH_INFORMATION (NT levels
  first, then the Windows 9x SMB_INFO_STANDARD fallback).
- **Memory-mapped files:** keep memory-mapped files on network drives coherent, as Windows 98 does for
  network files: no oplock-based caching without a lease, and flush and reread at the documented points.
- **MPR dialog:** add the "Save this password in your password list" check box, wired to the nw3 password
  list.
- **Sources:** MS-CIFS, MS-SMB, Wine `kernel32`/`mpr`, Samba.
- **Host tests:** they must fail on the old code; frames reviewed; ABI rows for any new record.

## Lane `nw5` (added 2026-11-11 06:20, worktree `../CiukiOS-wt-fx-bc-nw5`)

Rows NW-8 (browser) and NW-11 (Dial-Up). Their remaining text:

- **NW-8, the remaining features:**
  - the broader IE Internet Options (the Windows 98 IE 5 tabs and settings the row lists as missing);
  - HTTP authentication beyond Basic: Digest (RFC 7616/2617) and NTLM, as IE 5 offers them for intranet sites;
  - cross-process JavaScript WindowProxy and named-window targeting (`window.open(url, name)` and
    `target=name` reaching an existing browser window in another process).
  - Sources: NetSurf upstream, the RFCs, MS-NLMP, and the IE 5 documentation.
- **NW-11, the Dial-Up Server:** answering incoming calls with the PPP server role that nw2 put in place.
  This means the Windows 98 Dial-Up Server UI (Allow caller access, password, server type), modem answer,
  and authentication.
- **For both rows:** host tests that fail on the old code, reviewed frames, i686 builds, ABI rows for new
  records, and an inventory update. No QEMU, no image builds, no commits, no helper agents. Report in
  `build/codex/fx-bc-nw5.md`.

## Lane `ax8` (added 2026-11-11 07:27, worktree `../CiukiOS-wt-fx-bc-ax8`)

The implementation items still open in the accessory rows (`docs/design/os-feature-inventory.md`):
- **AX-17 Command prompt:** DOS and Win32 standard-handle/personality bridges (pipes and redirection
  between native, DOS and Win32 programs in one command line, as `COMMAND.COM` under Windows 98 does
  with Win32 console programs), and Windows binary hive interchange.
- **AX-2 WordPad:**
  - independent floating mini-frames (the Format bar and Ruler floating);
  - out-of-process OLE activation;
  - link management UI (Edit ▸ Links) with automatic updates.
- **AX-12 Briefcase:** docking events (update on dock/undock), Add notifications and SingleChangeHook.
- **For all rows:** host tests that fail on the old code, reviewed frames, i686 builds, ABI rows, and an
  inventory update. No QEMU, no image builds, no commits, no helper agents. Report in
  `build/codex/fx-bc-ax8.md`.

## Lane `st2` (added 2026-11-11 08:30, worktree `../CiukiOS-wt-fx-bc-st2`)

Row ST-14, backup and recovery (`docs/design/os-feature-inventory.md`, `docs/design/backup-recovery-contract.md`,
`docs/validation/fx-bc-pwst.md`). What remains:
- the ACCOUNT, OWNER and all-profile snapshot bindings;
- the native Setup recovery lease and journal;
- the runtime UI and service integration: Microsoft Backup-class backup, restore and compare jobs, and the
  Registry Checker daily backup with restore, as Windows 98 runs them;
- Windows 95/98 QIC raw/compressed tape read and write, plus staged restore. Implement them against the
  documented formats. If no tape transport exists on the hardware baseline, record that and keep the
  file-based QIC image path.

Host tests must fail on the old code. Review frames, compile for i686, add ABI rows, and update the inventory
row. No QEMU, no image builds, no commits, no helper agents. Report in `build/codex/fx-bc-st2.md`.

## Lanes `dospipe` and `oleoop` (added 2026-11-11 12:00)

Both lanes take over items that ax8 designed but did not build (`build/codex/fx-bc-ax8.md` rounds 2–4,
`docs/validation/fx-bc-ax8.md` sections 6–8). Base: `wt/beta-img34it` at `7d48c55f8` or later.

- **`dospipe`** (worktree `../CiukiOS-wt-fx-bc-dospipe`): DOS programs in pipelines and redirections,
  as COMMAND.COM does under Windows 98. The work has three layers:
  - a desktop launch form that carries three descriptors and a command line, with a second reply that
    carries the DOS exit status, plus a new VM status field and its ABI row;
  - a `dosbox` mode that exits with the program;
  - VMM file names in `dfv2_ifs` bound to the descriptors, used as COMMAND.COM's standard handles.
  The Terminal's DOS branch (`term_run_command`) uses it.
- **`oleoop`** (worktree `../CiukiOS-wt-fx-bc-oleoop`): out-of-process OLE (CLSCTX_LOCAL_SERVER) over the
  round-4 named pipes:
  - restore Wine rpcrt4's local transport, which patch 0001 removes, either over the kernel32 named-pipe
    calls or with the needed ntdll calls;
  - build and start `rpcss`, which patch 0002 disables;
  - let combase launch `LocalServer32 -Embedding` and register the class object;
  - rebuild rpcrt4, combase and ole32, and requalify their loading;
  - write a local-server fixture with its QEMU check described for the lead.
- **For both lanes:** host tests that fail on the old code, leak detection on, i686 builds, ABI rows, and
  an inventory update. No QEMU, no image builds, no commits, no helper agents. Report in
  `build/codex/fx-bc-<lane>.md`. If your context gets tight, stop at a clean boundary and write a
  handover.

## Lane `nw6` (added 2026-11-11 12:50, worktree `../CiukiOS-wt-fx-bc-nw6`)

Rows NW-3 (Network applet) and NW-7 (Winsock). Their remaining text:
- **NW-3:**
  - client and provider bindings in the Network applet: Client for Microsoft Networks, the protocol and
    adapter bindings, and the Primary Network Logon, as the Windows 98 Network control panel shows them;
  - resolver-side DHCP/WINS integration: the WINS server from DHCP option 44 and the node type from
    option 46. With the node type, the order follows the Resource Kit (m-node when DHCP supplies WINS
    without a node type, as the nw3 report noted).
- **NW-7:** Winsock out-of-band data (MSG_OOB, SO_OOBINLINE, SIOCATMARK) and the remaining providers
  (WSAEnumProtocols entries for the protocols present, WSCEnumProtocols where Windows 98 has it), copied
  from Wine ws2_32 and the Winsock 2 specification.
- **Rules:** host tests that fail on the old code, reviewed frames, i686 builds, ABI rows, and an inventory
  update. No QEMU, no image builds, no commits, no helper agents. Report in `build/codex/fx-bc-nw6.md`.

## Lane `w16c` (added 2026-11-11 13:15, worktree `../CiukiOS-wt-fx-bc-w16c`)

Row W32-7, the Win16 subsystem. Codex is out of quota until 2026-11-12 23:34, so a Claude agent takes the
lane. Remaining work:
- **Ownership and API schemas:** the Win16 API schemas and ownership records the row lists as remaining;
  check the f5-19 contract (`docs/design/f5-19-win16-subsystem-contract.md`) and
  `docs/validation/fx-bc-w16ui.md`.
- **Win386, Universal and flat binary connectors:**
  - Win386 is the Watcom Win386 extender (32-bit flat programs under Windows 3.x/9x through
    `W386DLL.EXT`/`win386.ext`);
  - Universal/flat binaries are the other mixed 16/32-bit forms the contract names.
  - Implement them as Windows 98 runs them, with sources (the Open Watcom win386 sources are in the Open
    Watcom tree).
- **Original-installer path on the host:** run Win16 original-installer forms (Windows 3.x SETUP.EXE with
  LZ-compressed files, `SETUPAPI`-free INF-less installers) with freely redistributable fixtures, and fix
  what fails.
- **Rules:** host tests that fail on the old code, leak detection on, i686 builds, ABI rows, and an
  inventory update. No QEMU, no image builds, no commits, no helper agents. Report in
  `build/codex/fx-bc-w16c.md`. If your context gets tight, stop at a clean boundary and write a handover.

## Lane `ax9` (added 2026-11-11 15:30, worktree `../CiukiOS-wt-fx-bc-ax9`)

Rows AX-6 (Imaging) and AX-9 (Sound Recorder, Media Player, CD Player, Volume Control):
- **AX-6:**
  - editable Wang/Kodak Imaging annotations (the Wang annotation TIFF tag 32932 format: lines, freehand,
    highlighter, filled and hollow rectangles, text, attach-a-note, stamps), saved and reloaded as Windows 98
    Imaging does;
  - the remaining TIFF variants: CCITT G3/G4 fax, LZW with a predictor, PackBits, JPEG-in-TIFF, multi-page
    and tiled.
  - Sources: the Wang annotation specification as libtiff and LibreOffice document it, and the TIFF 6.0
    specification.
- **AX-9:** the audio codec coverage that Windows 98 ACM provides to Sound Recorder and Media Player: MS
  ADPCM, IMA ADPCM, GSM 6.10, CCITT A-law and µ-law, and PCM conversion. Also General MIDI playback
  coverage through the existing synthesizer.
  - Sources: Wine msadp32, imaadp32 and msgsm32 with libgsm.
- **Rules:** host tests that fail on the old code, reviewed frames, i686 builds, ABI rows, and an inventory
  update. No QEMU, no image builds, no commits, no helper agents. Report in `build/codex/fx-bc-ax9.md`.

## Lanes `ux1` and `acc1` (added 2026-11-11 17:40): the remaining open rows outside the first beta areas

The owner's 2026-11-10 request is a complete and working build, so these rows enter round 7. The scope
exclusions recorded in the inventory stay as they are: Active Desktop DT-10, system policies SS-6, multiple
monitors WM-19, and OS uninstall BT-15.

- **`ux1`** (worktree `../CiukiOS-wt-fx-bc-ux1`): the shell rows.
  - **SM-1, SM-5, SM-6:** the Start menu top level and Settings items, Find ▸ Computer, On the Internet and
    People. Windows Update opens the CiukiOS update centre.
  - **KB-12:** every Windows-key shortcut.
  - **DT-1, DT-7:** the system desktop icons and the full icon context menu.
  - **WM-22:** a fast window frame with the AppStarting cursor in between.
  - **BT-14:** the first-run Welcome (registration, tour, maintenance; CiukiOS naming).
  - **BT-9:** create a startup disk from Add/Remove Programs.
  - **SY-14:** Windows Update maps to the CiukiOS update packages.
- **`acc1`** (worktree `../CiukiOS-wt-fx-bc-acc1`): accessibility, input and system tools.
  - **AC-3, AC-4, AC-6, AC-7:** SoundSentry/ShowSounds, High Contrast with its hotkey, SerialKeys, the
    Accessibility Wizard, Magnifier, large and inverted pointers.
  - **IN-3:** keyboard layout switching with Left Alt+Shift or Ctrl+Shift and the tray indicator.
  - **IN-8:** touchpad tapping and scrolling.
  - **FT-6:** font fallback.
  - **HP-5:** WinHelp `.hlp` and HTML Help `.chm` for Windows programs.
  - **SY-9:** System File Checker, Signature Verification, Version Conflict Manager.
  - **SY-13:** the disk tools rows.
  - **TM-3:** RTC in local time and time synchronisation.
- **For both lanes:** follow each row's remaining text. Write host tests that fail on the old code, review
  frames, use Italian and English strings, build for i686, add ABI rows, and update the inventory. No QEMU,
  no image builds, no commits, no helper agents. Report in `build/codex/fx-bc-<lane>.md`. If your context
  gets tight, stop at a clean boundary and write a handover.

## Lane `q3gate` (added 2026-11-11 18:00, worktree `../CiukiOS-wt-fx-bc-q3gate`)

The acc-t23 item 2 sustained-play gate (`docs/design/win32-play-gate.md`) cannot pass for the Quake III demo.
The private plan now exists (`legacy/local/win32-play/workloads.json` in the integration worktree, private,
never tracked), and its validator run found four code gaps:
1. **Provider set:** `acceptance_census.Resolver` must accept the staged `builtin-store.json` with a fallback
   to the base provider folder, as the image builder's `win32_payloads` builds the image. Today it resolves
   ole32 against the generated placeholder, not the Wine ole32 in the image.
2. **Intro path:** a per-record, explicit way to declare the intro path not applicable when the title decodes
   its intro inside the game (RoQ). Keep "missing is not_run" for every declared path.
3. **Coverage classification:** classify the exports that are really implemented in the image so they stop
   counting as unresolved: ntdll forwards, wsock32 ordinals, Wine ole32 Co*, opengl32 wgl*, gdi32
   SwapBuffers/SetPixelFormat/DescribePixelFormat, user32 CloseWindow and the kernel32 entries listed in the
   lead's notes. Each one must be verified against the real export and implementation; nothing is promoted
   blindly.
4. **Capture case:** an `f5:win32-play` suite case with a mastered fixture of the installed demo tree. Its
   payload identity must match the plan's `payload_sha256`, so the lead can produce `play-11-serial.log` and
   `play-11-identity.json` on the same image as acceptance.

Rules: host tests that fail on the old code, no QEMU, no image builds, no commits, no helper agents. No title
names, media or private paths in tracked files: use generic IDs as the contract requires. Report in
`build/codex/fx-bc-q3gate.md`, with the exact QEMU commands for the lead.

## Lane `net7` (added 2026-11-11 18:30, worktree `../CiukiOS-wt-fx-bc-net7`)

The implementation items still open in rows NW-6, NW-9, NW-10, AX-8 and AX-14:
- **NW-9:** the graphical mail and news client (Outlook Express 5 class: accounts, folders, compose with
  attachments, newsgroups) over the existing POP3/SMTP/NNTP code. Also the Windows Address Book: the WAB
  API, its binary format and import, LDAP directories and mail integration.
- **NW-10:** VT100/ANSI terminal emulation and the Windows 98 Telnet GUI with its options (terminal
  preferences, logging, local echo).
- **NW-6:** LMHOSTS remote `#INCLUDE` and alternate groups (`#BEGIN_ALTERNATE`), `#PRE` boot-time caching
  into the WINS-ordered cache, and `#DOM` (name registered for the domain).
- **AX-8:** HyperTerminal dials through tapi32 (lineMakeCall/lineGetID) instead of its native Hayes path,
  and `.ht` session file interchange with Windows 98 HyperTerminal.
- **AX-14:** WSH URL shortcuts (`.url`), the no-script Settings UI, the remaining host options, and the
  WshNetwork MPR/print services.
- **Rules:** host tests that fail on the old code, reviewed frames, Italian and English strings, i686 builds,
  ABI rows, and an inventory update. No QEMU, no image builds, no commits, no helper agents. Report in
  `build/codex/fx-bc-net7.md`. If your context gets tight, stop at a clean boundary and write a handover.
