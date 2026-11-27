# fx-invaudit — beta inventory reconciliation

Date checked before writing: 2026-11-27 (`date -Is`: `2026-11-27T01:44:29+01:00`).
Worktree `wt/invaudit`. The complete 16-line `docs/directives/fx-invaudit.md`
contains no separate amendment or lead-note section. This is an audit only;
no feature, ABI, SDK, sanitizer script, exclusion or runtime gate was changed.

## Census and status decisions

The directive's area abbreviations W3 and DO mean the inventory's W32 and DOS.
All **17 initially partial rows** were inspected, including related CD/XF rows.
FM, CP, DOS, PW, ST and PR have no nonexcluded partial/missing row in this
snapshot. Four scoped missing rows (AX-13, CP-22, NW-14, ST-13) cite owner D5
and remain excluded. No other omission is treated as an owner exclusion.

Six rows become **done (host)**: CD-3, CD-8, CD-9, NW-6, W32-3, XF-5.
Eleven stay partial. Inventory totals: 351 unique rows; 332 done (host),
11 partial, 8 missing, zero done (runtime). Without CP: 329 / 311 / 11 / 7.

A missing guest run alone does not mean an absent implementation. Dialog/provider
promotions use the lead's completed integrated ca5ee9155 strict gate recorded
in [fx-w32gate](fx-w32gate.md), including its final lead-run section, and
production sources/fixtures. XF-5 has independent format readers and complete
service/client fixtures. NW-6's remaining automatic authentication is allocated
once, to NW-12; its HOSTS/LMHOSTS naming machinery is implemented. These are
bounded host-completion claims. Original-program/device interoperability rows
stay partial when that defining acceptance has not been demonstrated.

## Per-row result and directive-sized follow-ups

References R1–R8 below define the expected behaviour. Files are implementation
entry points to change **if** a new directive assigns the gap; this lane changes
none of them. Qualification-only items need evidence before a production fix.

| Row | Status | Inspected implementation/tests and exact remaining work |
| --- | --- | --- |
| CD-3 | done (host) | `apps/libprint/dialog.c`, `print.c`, `render.c`; `sdk/win32/gdi32/printing.c`; `printing_dialog_test.c`, `printing_doc_test.c`, `win32/gdi32/printing_test.c`. Fresh controller, formatted-document and Win32 queue/DC tests pass. R1: no demonstrated missing native dialog behaviour; qualify actual guest/physical printing and leak completion. |
| CD-8 | done (host) | Pinned Wine COMDLG32 is selected by `scripts/win32/upper_dlls.py`; `tests/host/win32/wine/test_w32a_controls.py`, `test_filedlg.py`, `test_installer_ui.py`; lead ca5ee9155 executes the dialog units. R1: current-tree H1 and guest application rerun, no speculative feature edit. |
| CD-9 | done (host) | Same provider recipe/gate, native toolkit and USER/GDI fixtures. Lead: 31/31 units, 224,887 assertions, 79 raw failures all matched to existing allowances, no stalled unit. R1: preserve allowances; guest/hardware control interactions and current H1 remain. RTL drawing is separately W32-2; this promotion does not assert an unqualified Arabic/Hebrew port. |
| W32-3 | done (host) | `scripts/win32/wine_upper.py`, provider/registration records, `apps/w32srv/{ole_defaults,shell_defaults}.inc`; strict gate plus `cx4.upper`/`cx4.links`. R1: current-tree H1 and original/guest applications remain, without a demonstrated missing provider implementation. Old richole stall is fixed, not a current open defect. |
| W32-2 | partial | `scripts/win32/win98_exports.py`, `sdk/win32/user32/{input,windows,dde,w32r4_ports}.c`, GDI mapping/clip/blit/text cores; `user32/w32r4_test.inc`, `gdi32/w32r4_test.c`, export/stub guards. R2: (1) AttachThreadInput must share focus/activation/capture/key state and detach correctly; (2) ShowWindowAsync must enqueue cross-thread show changes; (3) GetShellWindow must return the actual shell identity; (4) DDE conversation lists/enumeration/disconnect, asynchronous completion, REQUEST/ADVISE transactions and disabled-callback queuing are absent (current DdeClientTransaction admits only EXECUTE/POKE, refuses TIMEOUT_ASYNC); (5) SetLayout RTL must mirror transforms, clips, blits and text, including BITMAPORIENTATIONPRESERVED and SaveDC/RestoreDC. Add behavioural fixtures for each, rather than merely exporting success. The old long remaining-API list is stale: cursor/GUI inspection, callbacks, CombineTransform, MIDI stream position and driver services now exist. |
| W32-4 | partial | `sdk/win32/audio/{midi,mmio,drvcall}.c`, export obligations; media w32r4 fixtures; DirectDraw/GL/DirectInput paths. R2/R7: midiConnect/midiDisconnect still return a typed unsupported result, not MIDI event routing; midiOutCachePatches/midiOutCacheDrumPatches also remain unsupported. Establish Windows 98 expectations with an applicable MIDI driver before requiring cache success (FM need not cache patches); implement actual routing/capability results in audio, then test messages, detach, bad handles and unsupported endpoints. Wine's own lack of implementation does not prove Windows lacked it. Direct3D handover limit is MM-10. Original/device/guest tests remain. |
| MM-10 | partial | `sdk/win32/ddraw/direct3d.c` dd_direct3d_query and `objects.c` dd_handover_ready; `tests/host/win32/ddraw/test_ddraw.py` handover/no-HAL tests; Wine9 recipe/staging checks. R7: querying Direct3D with other authored surfaces/clippers/palettes/objects alive still returns E_NOINTERFACE. A source-compatible Windows program may create them first (Wine's Windows-run tests do). Supporting that sequence requires a reviewed object/provider ownership design in direct3d/objects/device/surface and tests preserving COM identity, display state and old objects; no unsafe handover is proposed. Current recipe checks pass; three PE staging checks skip because current Wine9 binaries are absent. Original games, force-feedback actuator, GL and guest evidence remain. |
| NW-1 | partial | `src/kernel/ndis/profiles.c` is a zero sentinel; `accepted`, `ndis_qualified_package`, `ndis_qualified_profile` enforce hash/seal/PCI identity and qualified masking/stop methods; miniport fixture tested. R3: lead must choose a package/PCI revision, obtain ND13 runtime CPU/IRQ/fence/stop evidence, then add exactly that profile. No generic profile or bypass. Synthetic/native NIC tests cannot substitute. |
| NW-6 | done (host) | `sdk/libciuki/names.c` preload_from/protected opener/resolver, `name_wire.h` parser; kernel NetBIOS permanent records; LOGON preload_lmhosts retry; `apps/netshare/browser.c` domain-master path. `netbios_test.c` passes; resolver/logon fixtures include PRE/include tests; [resolvqual](fx-resolvqual.md) records independent DNS/WINS witnesses. R3: protected startup includes deliberately stay in SYSTEM settings; general includes are available to administrator NBTSTAT -R. Domain-browser/original guest checks remain; automatic domain validation/script belongs to NW-12. No absent PRE/INCLUDE/Browser implementation claim remains. |
| NW-8 | partial | `sdk/netsurf/port/{chrome,chrome_ui,library,tabs,window_names,printing,fetch_ciuki,httpauth}.c`; `apps/control/internet.inc`; browser UI/Print fixtures. R4: implement PAC URL/script policy and per-request direct/proxy choice; connect automatic dial-up to DUN; provide persistent cache and retrieval while offline. `chrome.c` explicitly zeros disc_cache_size and clears its path; current options only configure manual proxies and memory cache. Add PAC routing/failure/no-secret-leak tests, dial/cancel/offline tests and cache restart/offline-document tests. Files to change: Internet Options model/UI, chrome/fetch and cache/transport glue. WPAD discovery is a separate later-IE requirement, not inferred from stock IE4. Negotiate/Kerberos and cross-process modern Web APIs are recorded limits, not silently added beta obligations. Native/guest and LSan evidence remain. |
| NW-11 | partial | lwIP `dialup.c`, `pptp.c`, `mppc.c`, `apps/accessories/dcc_*`/Dial-Up Server and Files DUN UI; PPP/MPPC fixtures. R5: no missing MPPC codec or VJ path. Independent pppd/pptpd evidence is 51 PASS plus eight limits. Obtain independent MPPC/stateful-MPPE witnesses, PPTP StopCCRQ/StopCCRP and long echo, original Windows RAS and DCC name/View Host, physical modem and null-modem control/timing. Parallel-port DCC, RAS/NetBEUI server type and user-level caller lists are unsupported recorded modes, not D5 exclusions: confirm scope before closing row. Qualification files: `tests/host/lwip/test_pppqual.py`, `tests/suites`/lead validation. Change production only on an observed failure. |
| NW-12 | partial | `src/kernel/fs/network_smb.c` DFS follow/metadata/volume, `apps/files/smb_client.c`, LOGON, MPR, `apps/netshare/browser.c`; SMB wire/DFS/metadata and peerqual fixtures. R3/R6: (1) automatic domain validation and NETLOGON script read/execute at interactive logon (manual NET LOGON already supplies the record); hook/account/credential/session policy needs the lead's security review; (2) cross-server DFS credential handling (same-server tree switching exists; foreign targets currently EACCES); (3) decide optional SMB signing policy against raw-NT1 Samba, which advertises but does not activate signing; preserve required-signing integrity; (4) Point and Print has local-list/missing-compatible-driver refusal only—Windows driver download/execution needs an explicit compatibility decision. Files: LOGON/ACCOUNT/network provider, network_smb/smb_client and printer provider/UI. Server node status (<03>/<1E>/MAC) and announcement backoff (60 s currently versus MS-BRWS progression) need a guest wire witness before a server change. Original share-level/Win98/domain/printer/guest checks remain. Old claims that volume/metadata/mapped sections are wholly absent are stale: metadata/volume and remote section paths exist. NTLMSSP/SPNEGO is not required by stock Win98. |
| W32-5 | partial | Production loader/USER/registry/restart, original-engine H1 census; `tests/host/win32/installers/{census,h1_game}.py/c`, Win16 setup fixture and restart work fixtures. R8: obtain a current census proving IS5 PE/5.5/6/Express install product files and exit cleanly; prior IS6 prepared/registered IKernel but no product wizard/files, IS5.5 exited engine code 4, ISX2 stayed idle. Do not assume their historical stop is still a specific API defect: trace current first failure, then assign loader/COM/USER/engine work. Wise Uplink completion, Win16 fixture support and secured restart journals supersede their older missing claims. Rerun install/uninstall/restart acceptance on the canonical image; validate self-delete and other engine copy failures rather than counting an H1 GUI limit as a kernel defect. |
| W32-11 | partial | `docs/validation/fx-bc-w32b.md`, current private acceptance matrix, authored/installer/title fixtures. R8: demonstrate installation, actual interaction, save/reload and clean exit of the owner's original titles on a named image. Host API/unit success alone cannot establish this row. Use the existing private matrix without copying titles/payloads into tracked files; file changes depend on the first reproducible failure. No fabricated missing API list. |
| AX-8 | partial | `apps/serial/{serial_profile,serial_tapi,serial_view,transfer,xmodem,screen}.c`; serial/G27B/transfer-peer fixtures. R5: implement real HyperTerminal .ht load/save preserving connection/port/TAPI settings only after a verifiable specification/sample is provided, or obtain an explicit owner exclusion. Current loader returns ENOEXEC for .ht. [cxzmodem](fx-cxzmodem.md) already qualifies lrzsz CRC32/resume and 60 G receives; it is stale to call all peer recovery unqualified. Fresh independent tools are absent here; C-Kermit remains optional/unqualified. Qualify physical UART/modem/error-controlled G link and printer; implementation changes only for measured defects. |
| XF-5 | done (host) | `sdk/libreg/winreg.inc`, `apps/regedit`, `advapi32/registry_hive.c`, `apps/w32srv/hive.inc`; independent REGEDIT/CREG readers plus 13 service/client modes. R6: import/export, A/W load/unload/save/replace, attributes, lazy/log durability, path-swap confinement, broker restart and boot identity all have tests. Real Win98 accepting emitted CREG and guest XF5HIVE.EXE remain qualification; do not replace the approved caller-handle/NT durability model with a claimed Win9x architecture. RegRestoreKey is unsupported on 9x. |
| XF-6 | partial | `sdk/libzip`, `apps/files/{zip.c,zip_ui.inc,main.c}`, SDK recipe; 11 sanitized consumer cases, ZIP folder/cx4 witnesses. R6: `scripts/test/dos_titles.py` still uses host Python zipfile to populate /MEDIA. Migrate applicable ZIP installer staging through the shipped consumer into the isolated VM contract, preserving size/hash/unsafe-path checks; test installed bytes and refusal/cleanup. Files to change: DOS fixture planner/staging and runtime recipe/witness integration, not another decompressor. Guest stage-and-run remains. BIN/CUE conversion and CAB setup are separate formats. |
| AX-13 | missing, excluded | Owner D5: Address Book/Outlook Express/NetMeeting/FrontPage Express/Chat. No implementation directive. |
| CP-22 | missing, excluded | Owner D5: scanners/cameras/infrared. No implementation directive. |
| NW-14 | missing, excluded | Owner D5: Internet Connection Sharing. No implementation directive. |
| ST-13 | missing, excluded | Owner D5: DriveSpace 3. No implementation directive. |

## Primary sources checked

The owner's Resource Kit extraction was read in place, never copied or modified:
`/home/peronslayer/Desktop/CiukiOS/build/rskt`. Current Learn pages describe
present-day minimum versions; those labels alone are not proof of absence on
Windows 98. Historical RK behaviour and the repository's frozen export/source
records bound the 9x comparisons.

- **R1 — dialogs/controls:** RK chapter 28 `wrkc28_9.htm` (shell controls);
  [Microsoft Common Dialog Box Library](https://learn.microsoft.com/en-us/windows/win32/dlgbox/common-dialog-box-library).
  Retain canonical common providers and the completed lead gate rather than
  infer a provider bug from sandbox confinement failure.
- **R2 — core behaviour:** [AttachThreadInput](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-attachthreadinput),
  [ShowWindowAsync](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-showwindowasync),
  [GetShellWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getshellwindow),
  [DdeConnectList](https://learn.microsoft.com/en-us/windows/win32/api/ddeml/nf-ddeml-ddeconnectlist),
  [SetLayout](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-setlayout),
  [DdeClientTransaction](https://learn.microsoft.com/en-us/windows/win32/api/ddeml/nf-ddeml-ddeclienttransaction),
  [midiConnect](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-midiconnect).
  These specify shared input, RTL drawing, asynchronous/advise transactions and
  MIDI routing; a typed failure export is not those behaviours. RTL on 9x is
  edition-specific; do not remove the existing strict-gate allowance without
  a scope decision. The w32r4 record/source confirms most of the old list is ported.
- **R3 — network naming/NDIS:** RK `wrkappf_2.htm` (#PRE, #DOM, includes and
  alternate groups), `wrkc18_2.htm` (Client for Microsoft Networks domain logon);
  [RFC 1002](https://www.rfc-editor.org/rfc/rfc1002);
  [Microsoft NDIS miniport roadmap](https://learn.microsoft.com/en-us/windows-hardware/drivers/network/roadmap-for-developing-ndis-miniport-drivers).
  Modern NDIS documentation does not qualify a 9x/XP binary; the repository's
  ND13 exact-revision contract governs admission.
- **R4 — browser:** RK `wrkc20_2.htm` (automatic PAC scripts and persistent
  Temporary Internet Files), `wrkc20_3.htm` (history/Favorites/offline reading).
  Manual proxy/memory cache do not implement PAC/offline disk retrieval.
- **R5 — communications:** RK `wrkc21_1.htm`, `wrkc21_2.htm` (HyperTerminal,
  TAPI and transfer protocols); `wrkc19_5.htm`/`wrkc19_6.htm` (DUN/server);
  [RFC 2118](https://www.rfc-editor.org/rfc/rfc2118) (MPPC),
  [Forsberg X/YMODEM protocol reference](https://techheap.packetizer.com/communications/modems/xmodem-ymodem_reference.html).
  Independent wire/peer qualification is distinct from physical UART timing;
  no invented HyperTerminal binary format.
- **R6 — formats/sharing:** RK `wrkc31_1.htm`/`wrkc31_2.htm` (System.dat,
  User.dat and registry tools);
  [Microsoft registry files](https://learn.microsoft.com/en-us/windows/win32/sysinfo/registry-files),
  [libyal CREG specification](https://github.com/libyal/libcreg/blob/main/documentation/Windows%209x%20Registry%20File%20(CREG)%20format.asciidoc),
  [PKWARE APPNOTE 6.3.10](https://pkware.cachefly.net/webdocs/casestudies/APPNOTE.TXT),
  [Microsoft MS02-054](https://learn.microsoft.com/en-us/security-updates/securitybulletins/2002/ms02-054),
  [MS-CIFS](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/).
  CREG is not NT regf. ZIP folders are Plus!98/ME/XP; the directive's consumer
  requirement is retained. CIFS file/print operations exist; domain policy is separate.
- **R7 — DirectX:** RK `wrkc12_1.htm`; upstream
  [Wine 9 DirectDraw QueryInterface](https://raw.githubusercontent.com/wine-mirror/wine/wine-9.0/dlls/ddraw/ddraw.c)
  and local pinned Windows-run test sequences cited in [fx-wormsdd](fx-wormsdd.md).
  A pristine-only bridge has an explicit compatibility boundary; do not restore
  the stale claim that every unshimmed program lacks Direct3D.
- **R8 — application/installer use:** RK `wrkc25_3.htm`/`wrkc25_4.htm`,
  [Microsoft CreateProcessA](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createprocessa)
  and the production paths/primary-source records in [fx-instacc](fx-instacc.md).
  Installed bytes, working UI, exit/uninstall/restart are testable acceptance,
  not guaranteed by an import census.

## Verification boundary

Fresh host tests run sequentially at nice 19 with ASan/UBSan where provided.
LeakSanitizer is disabled only under the user's explicit sandbox instruction;
the hive and ZIP test classes' child environments are overridden in memory
without editing scripts. NDIS's selected miniport test uses UBSan only.
No H1, QEMU, systemd scope, OS image build, diary edit, git mutation or payload
publication was performed. No ABI/public-header changes: ABI oracle generation
and API regeneration are not applicable. No vendor changes: duplicate-symbol
nm requirement is not triggered. No panic path was added.

Exact fresh commands/results, skipped checks and unchanged outside-sandbox
reruns are in `build/codex/invaudit-report.md`. Build logs are evidence of this
host audit only, never qualification of a booted image.
