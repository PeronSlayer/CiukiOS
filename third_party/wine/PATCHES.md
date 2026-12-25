# P5 patches

## fx-dlgdir classic destination browsing

`patches/0039-comdlg32-destination-browse.patch` applies after 0023 to
Wine 10.0 `dlls/comdlg32/filedlg31.c`. It formats drive labels and chooses
drive icons using complete volume roots, retaining `[-x-]` for the public
combo API. It initializes the folder tree from an explicit initial directory
or the path in the edit buffer, using existing ancestors for an uncreated
destination, and delivers OFN_NOVALIDATE input unchanged to FILEOK hooks.
This is authored CiukiOS code under LGPL-2.1-or-later; no upstream source or
additional C inclusion is imported. Research, limits and host evidence are
recorded in `docs/validation/fx-dlgdir.md` and the implementer's report.

## fx-winhelp viewer port

`scripts/win32/wine_help.py` applies the existing upper patches and patches
0026–0038, 0048, 0058 and 0059 to the pinned Wine 10.0 archive. It compiles every upstream
implementation unit in WINHLP32, HHCTRL, ITSS, HH, URLMON, PROPSYS and WININET;
no substitute HLP/CHM parser replaces them. All seven PEs use
the system MSVCRT. WININET retains patch 0016's explicit TLS failure.

- 0026 selects MSVCRT for the help modules and programs.
- 0027 connects copied WinHelp commands to the original reader, macro
  interpreter and RichEdit windows. CiukiOS adds positioning, context/hash
  popups, keyword/multikey lookup, contents overrides and caller lifetime.
- 0028 selects MSVCRT for the complete URLMON module and replaces its one
  `_recalloc` call with checked realloc and initialization of new slots.
- 0029 adds HTML Help popup/index/search/window-type commands and A/W
  structure conversions, including pointer-to-pointer HH_GET_WIN_TYPE.
- 0030 reads the missing binary KLink/ALink index through ITSS streams and
  feeds Wine's existing index/topic chooser; sitemap indexes remain.
- 0031 hosts the existing native NetSurf renderer in a real child HWND on
  CiukiOS. Wine retains its original WebBrowser COM container on other
  systems. The glue reuses the existing desktop message/surface parser.
- 0032 corrects HH_GET_WIN_HANDLE/HH_INITIALIZE argument semantics and
  bounds macro quote storage. Invalid macro arguments propagate failure.
- 0033 bounds the last uncompressed HLP topic block and makes byte decoding
  and context hashing defined in C. ASan/UBSan on the complete Wine reader
  exposed these upstream faults with an authored container.
- 0034 adds the documented HTML Help control-to-text-popup maps, including
  the default CHM member `/cshelp.txt`.
- 0035 selects MSVCRT for complete PROPSYS, required by eight URLMON ordinal
  forwarders. Upstream unsupported PROPSYS exports remain unsupported; their
  presence in a static audit is not a behavior qualification.
- 0036 lets private CiukiOS deployments instantiate ITSS through the real
  DLL's IClassFactory if global COM registration is absent. The CHM owns the
  module reference until every storage and stream reference is released.
- 0037 bounds CHM navigation URLs, handles an absent topic as an empty
  suffix, and corrects the archive-prefix comparison used by HH_SYNC.
- 0038 removes WININET's unused NT-only SetThreadDescription diagnostic.
  It changes neither collection nor connection-cache behavior.
- 0048 (fx-redswin32, applied after 0038) frees WINHLP32's copies of the
  |KWBTREE and |KWDATA keyword index with the help file
  (HLPFILE_FreeHlpFile never released them, one leak per opened .hlp with a
  keyword index), and leaves kwbtree NULL when |KWDATA is missing or its copy
  cannot be allocated (upstream left a dangling pointer that winhelp.c tests
  for NULL, and freed the NULL kwdata instead). LeakSanitizer on the complete
  Wine reader (tests/host/win32/wine/test_wine_help.py) exposed the leak.
  Number 0047 is fx-sshchk's shell32/comdlg32 Folder Options patch.
- 0058 (fx-triwin32) calls the procedure HHCTRL saved from the Search edit
  through CallWindowProcW. GetWindowLongPtr's documentation allows a handle
  there; CiukiOS USER returns one for an ANSI control asked by a Unicode
  caller, and the direct call (Wine 10.0 dlls/hhctrl.ocx/help.c
  EditChild_WndProc) ended every CHM window with a Search tab in an access
  violation.
- 0059 (fx-triwin32) keeps the tab identifiers when a command reuses an open
  help window (help.c CreateHelpViewer reset them to -1), so the Contents,
  Index and Search commands and later clicks on the tabs select a tab.

Canonical private glue under `sdk/win32/help/` is copied into the isolated
Wine source extraction; every copied input and patch is hashed. The small
NTDLL IPv6 text conversion helpers needed by URLMON are adapted from Wine
10.0 `rtlstr.c` into `sdk/win32/ntdll/ipv6.c`, under the same license. They
add no IPv6 socket capability. The isolated import audit includes OCX
providers, complete URLMON and both EXEs. It records static binding and W21
stub evidence separately from runtime qualification. These source changes
are staged through the normal image store under the lead's round 3 directive;
the deployment manifest never claims runtime qualification from static imports.
See `docs/validation/fx-winhelp.md` for decisions and verification limits.

## fx-bc-d3d candidate patches

The optional `--d3d-build` recipe applies the existing upper-DLL patches,
then `0019-direct3d-msvcrt.patch`, `0020-direct3d-c99-math.patch` and
`0021-direct3d-win98-display.patch` and `0022-ciuki-fixed-function-gl.patch` to a
fresh pinned Wine 10.0 extraction. They select the system MSVCRT ABI in
WineD3D/D3D8/D3D9/DirectDraw and the bundled VKD3D and math libraries;
WineD3D array growth uses its known logical capacity to zero the new tail
after `realloc`. The math archive contains only the upstream C99
min/max/log2 float/double units and their data/error helpers, avoiding
overrides of existing MSVCRT functions. No GL admission checks, shader
algorithms or rendering paths are removed. Wine and musl notices remain
unchanged. `scripts/win32/wine_d3d.py` checks archive symbols with llvm-nm.
Patch 0021 adapts adapter identity/output enumeration to the real Windows
98 style single-display USER path, without NT WDDM objects or an NT LUID
allocator. The DXGI-only exclusive ownership API refuses support. D3D7/8/9
fullscreen changes retain the real USER presenter lease. Downloaded
backbuffers use GDI StretchDIBits with their true masks and row pitch.
Texture GetDC/ReleaseDC uses CiukiOS's implemented DC-from-memory functions,
which alias caller-owned storage; these two imports remain intentional.
Patch 0022 adds a separate GL 1.1 fixed-function WineD3D adapter using the
existing CPU resource, device and command-stream machinery, real WGL draws,
CPU-owned D16/color transfers and GDI presentation. It implements samplers,
texture views/uploads and front-buffer notifications; DirectDraw Z surfaces
no longer require texture sampling unless requested. Shader versions remain
zero, and unsupported formats/features are not advertised. Native host
review regressions cover asymmetric XYZ/XYZRHW projection and winding,
integer pixel centres, render-to-texture and scissor draw/clear. Alpha
textures are sampleable but cannot be render targets on the XRGB drawable;
sampled textures require power-of-two dimensions. All fog capability families
are cleared, unsupported fog/lighting/stage combinations fail ValidateDevice,
and factor-only stages run without a bound texture. Flat list/strip/fan draws
use the D3D provoking diffuse color at each emitted corner while preserving
strip winding and per-corner UVs. Every draw applies point/wireframe/solid
polygon mode. Constant and slope-scale depth bias remain unsupported: both
capabilities are cleared and nonzero bias fails validation and draw admission.
Native host fixtures execute the actual Wine wrappers and renderer with software GL and
the qualified Savage model. PE32 and physical qualification remain separate.
These are runtime candidates, excluded from the qualified builtin
store; see `docs/validation/fx-bc-d3d.md` for the missing runtime gates.

No patch is applied to a Wine tree by the P5 recipe. The codec implementations
are maintained as normal source in `sdk/win32/codecs/`; they do not masquerade
as unmodified Wine DLLs. Interface metadata in `codecs/` is unmodified.
P4 patches belong to the parallel f5-14B implementation.

F5-14B delivery: no Wine source patch is applied and no reused P4 PE is
distributed. In-process COM/RPC transport changes remain unimplemented;
there are no invented or unapplied `.patch` files. DirectSetup is original
CiukiOS source in `sdk/win32/upper/`, built directly rather than patched into
Wine. The complete-source build prerequisite and remaining patches are
recorded in `docs/design/win32-wine-dependency-audit.md` and the B report.

## F5-14B continuation (2026-10-19)

The earlier no-patch statement describes the partial delivery. The offline
`--upper-build` recipe now applies these real patches, in order, with
`patch --fuzz=0 -p1`, to a fresh extraction of the SHA-256-pinned Wine 10.0
archive. The staged source tree is never modified. The PEs remain
unqualified and are not installed in an image (T1 rejects them).

1. `patches/0001-in-process-rpc-only.patch`: remove concrete named-pipe,
   LRPC, TCP and HTTP transports; reject transport lookup/tower parsing and
   return RPC_S_NO_PROTSEQS on enumeration. NDR and in-process code remain.
2. `patches/0002-disable-rpcss-activation.patch`: return server-unavailable
   from RPCSS/ROT/local-server paths before any service/process start or
   retry loop; disable apartment remoting. In-process COM remains upstream.
3. `patches/0003-setupdi-unsupported.patch`: fail the 90 implemented SetupDi
   exports with ERROR_CALL_NOT_IMPLEMENTED and their declared result type's
   failure value. INF/cabinet/registry/file/INI code remains upstream.

4. `patches/0004-single-msvcrt-crt.patch`: add `msvcrt` to the `IMPORTS` of
   every reused module (COMCTL32, COMDLG32, SHELL32, SHLWAPI, OLE32, COMBASE,
   OLEAUT32, RPCRT4, RICHED20/32, CABINET, ADVPACK, SETUPAPI, IMM32, COML2,
   SHCORE), so they link the one system `msvcrt.dll` instead of `ucrtbase.dll`
   (Windows 98 has no UCRT). Keep three UCRT-only calls locally with their
   documented semantics: `_recalloc` (SHLWAPI, SETUPAPI, SHELL32, SHCORE),
   `round()` (SHLWAPI) and `_swprintf_l` (OLEAUT32, mapped to the MSVCRT
   export `_snwprintf_l`, same arguments).
5. `patches/0005-builtin-region-base.patch`: drop RICHED20's upstream fixed
   image base; the recipe links every reused DLL at its CiukiOS builtin-store
   base (packed from `0x74000000`).

Recipe steps that are not source patches: `llvm-objcopy --strip-all` removes
the COFF symbol table that winegcc's mandatory `-debug:dwarf` leaves past
SizeOfImage (no mapped byte changes), and `-Wl,-base:` sets the bases.

## F5-20C (2026-10-20)

The decided Wine-side changes of `config/wine-upper.json` are now written;
the recipe applies them after 0005, in this order:

6. `patches/0006-shell32-icon-trim.json` (f5-14B amendment 2): a resource
   filter, not a text patch, because the inputs are binary `.ico` files.
   `scripts/win32/wine_upper.py` (`icon_trim`) keeps, in every
   `dlls/shell32/resources/*.ico`, only the Windows 98 formats (1/4/8 bpp
   images at 16, 32 and 48 px) and drops PNG-compressed and 24/32 bpp images;
   the JSON records the rule and the SHA-256 and image counts of each of the
   43 files before and after (430 images, 1,776,519 bytes in; 235 images,
   357,298 bytes out), and the recipe fails on any difference. SHELL32 drops
   from 9,363,456 to 3,293,184 bytes in memory and from 5,132 to 3,490
   resource directory entries (under the loader's 4,096-entry walk budget,
   so the bound is unchanged).
7. `patches/0007-kernelbase-retarget.patch`: COMCTL32 and SETUPAPI import
   KERNEL32 (default import), SHLWAPI and VERSION instead of KERNELBASE;
   COMCTL32's Str* ordinals 350-375 forward to SHLWAPI.
8. `patches/0008-kernelbase-compile-in.patch`: the upstream
   `dlls/kernelbase/path.c` and `string.c` are compiled into SHLWAPI through
   two wrapper units (built with kernelbase's EXTRADEFS; string.c's copies of
   the KERNEL32/USER32 Char*/lstrcmp*/LoadString functions renamed private),
   with QISearch/GetAcceptLanguagesA/W (`kernelbase/main.c`) and the USKEY
   section of `kernelbase/registry.c` copied unchanged into
   `kernelbase_misc.c`, IsChar*W over GetStringTypeW, the NT-native
   RtlDowncaseUnicodeChar over CharLowerW and IsDBCSLeadByteEx over
   GetCPInfo; `-import` is dropped for the 211 exports; SHLWAPI imports
   KERNEL32 and VERSION instead of KERNELBASE. OLE32 gets
   PathCchFindExtension (unchanged) and drops KERNELBASE.
9. `patches/0009-shell32-wine-private-calls.patch`: SHELL32 no longer calls
   `wine_get_dos_file_name`, `wine_get_unix_file_name` and
   `wine_get_host_version` (no Unix namespace, no host system; the
   recycle bin needs WINEHOMEDIR, never set).
10. `patches/0010-msvcrt-sbcs-code-page.patch` (found by the H1 DllMain run):
    the C locale and `_setmbcp(_MB_CP_SBCS)` use code page 0, as the
    Microsoft CRT documents for a single-byte code page, instead of
    US-ASCII 20127, which the CiukiOS KERNEL32 does not provide; MSVCRT's
    DLL_PROCESS_ATTACH failed on GetCPInfo(20127).

Two consecutive runs give identical PE hashes. MSVCRT has the H0 binding and
H1 DllMain evidence for qualification, and `scripts/build_image.py` stages
qualified reused PEs (`scripts/win32/upper_dlls.py stage_reused`).

## F5-20D (2026-10-20)

No patch changes. The recipe is a cached step of `make build-full` (`make
upper`): the sixteen reused PEs (every qualified entry of
`config/wine-upper.json`) are now distributed in the image, so this patch list
and SOURCE-OFFER.txt travel with them as `/system/licenses/WINE-*`.

Each patch identifies its pinned base and modification date. Patch and PE
SHA-256 values are recorded in `config/wine-upper.json` (and per run in the
build directory's `build.json`). These are build/subset patches, not proof
that the remaining core ABI matches.

## F6-26 (2026-10-28)

11. `patches/0011-directplay-lan.patch`: build DPLAYX/DPWSOCKX against the
    same MSVCRT as the other upper DLLs; TCP/IP host enumeration listener on
    47624, replies, legacy Send, complete TCP writes, compound-address
    selection and an address dialog. Use the existing Win32 event primitives
    for Winsock's event convenience operations. Rearm UDP reception after a
    malformed packet and preserve SP-owned player data on allocation failure.
12. `patches/0012-directplay-lobby.patch`: implement A/W lobby application
    registration, unregistration and enumeration; close enumeration keys;
    bound and quote launch commands; convert Unicode launch connections and
    release process handles. Do not treat a registry write failure as success.
13. `patches/0013-directplay-enumeration.patch`: require a matching, open,
    hosted session and a complete enumeration request; honour availability
    filtering; handle allocation failure and an absent session name.

These extend the pinned sources; they do not establish Windows 98 IPX wire
compatibility or add a DirectPlay 8 runtime. See
[`docs/design/directplay.md`](../../docs/design/directplay.md) for the source
research, test boundaries and outstanding gates. The source offer covers
these patches and the three added PE builds under LGPL-2.1-or-later.

## F6-27 (2026-10-28)

14. `patches/0014-directplay-ipx.patch`: AF_IPX datagrams and SPX streams in
    the actual Wine provider, correctly sized socket addresses and node keys,
    broadcast enumeration and truthful datagram caps. Unsupported migration
    and DirectPlay reliable-protocol session engines fail explicitly. The IPX
    enumeration socket/provider header/SPX selection are documented CiukiOS
    assumptions; Windows 98 wire compatibility is not claimed.
15. `patches/0015-directplay-lobby-lifetime.patch`: transactional A/W launch,
    reservation/settings/notification/resume failure rollback, remote handle
    cleanup, allocation failure preservation, and a notification worker whose
    owned handles and reservation end with the child or launch cancellation.
    The worker retains no lobby-object pointer.

## fx-hlutils: OLE dialogs and WinINet

`0016-wininet-no-tls.patch` applies to Wine 10.0 at the pinned commit. It
links oledlg and wininet to the same reused MSVCRT as the existing upper
DLLs, avoiding an unintended UCRT dependency. Until a Schannel provider is
available, NETCON_secure_connect returns
ERROR_INTERNET_SECURITY_CHANNEL_ERROR before entering security delay imports.
Plain HTTP and FTP retain Wine's ws2_32 calls, resolved to CiukiOS Winsock.
This is an LGPL-2.1-or-later source modification, supplied with the recipe.
The new PEs require the same import closure and H0/H1 evidence as the others.

The same patch makes WinINet's optional legacy MPR password-cache helpers
return ERROR_NOT_SUPPORTED and refuses non-Basic HTTP authentication with
ERROR_INTERNET_LOGIN_FAILURE before SSPI delay imports. Credentials entered
for a request can still use Wine's in-process Basic authentication path.

## fx-beta-dplay

Changes made by CiukiOS on 2026-11-03, under LGPL-2.1-or-later.

18. `patches/0018-directplay-lobby-messages.patch`: implement the actual
    Lobby 1–3 A/W message methods over copied, bounded parent/child queues.
    Shared message fragments use offsets; independently owned event copies
    are routed through pinned peer process handles. Size queries and short
    receives preserve the front message. Registration, queue exhaustion and
    failed sends roll back ownership. Settings-read and termination messages
    use reserved storage. DLL unload, parent/child death and launch rollback
    retire channel ownership; the notification worker holds a DLL reference
    until FreeLibraryAndExitThread. The shared mapping has a new versioned
    name because its private record layout changed. Oversized connection
    settings fail allocation rather than copying past a truncated block.

This source modification is covered by LGPL-2.1-or-later and the source
offer. The three DirectPlay PEs still require exact-hash H1 execution and
image readback before deployment, and independent Windows captures before
claiming Windows IPX interoperability. See `docs/design/directplay.md`.

The separate `scripts/win32/wsh.py` recipe adapts the same pinned source for
the ActiveScript engines, FSO, WSH Automation and both hosts. It selects the
single MSVCRT, replaces JScript's CRT spelling, fills Automation collection,
environment, shortcut and network-provider paths, connects script events,
implements object binding/standard streams and propagates script errors.
All original notices remain in the extracted source. The authored helpers
are `sdk/win32/wsh_*.inc`; exact before/after and helper hashes are in the
build record. The registration generator reads embedded Wine registration
resources and refuses unknown grammar. `reconcile.c` and `ole_object.c` are
authored COM clients using the existing OLE runtime; they replace two program
module slots only inside this separate build. Their source is MIT licensed.
See `SOURCE-OFFER.txt` for the complete corresponding-source set.

The same recipe now builds the pinned TWAIN DSM and an authored Imaging
worker (`sdk/win32/twain_scan.c`, `twain_pixels.inc`). Its private discovery
helper enumerates installed `.ds` files, initializes the origin identity,
bounds enumeration and closes modules when DS_Entry is absent. All upstream
TWAIN/Wine notices remain. The OLE operation and edit-loop helpers and WSH
options helper are also part of the corresponding-source set and recorded
by hash. The environment enumerator retains one snapshot for sizing and
copying; TWAIN cleanup advances states only after successful acknowledgments;
the OLE edit loop rejects a busy DoVerb status before waiting for OnClose.

## fx-dplaylan: the DirectPlay name server answers a join (2026-11-24)

`patches/0050-directplay-host-join.patch` applies after 0018 to Wine 10.0
`dlls/dplayx` (`dplay.c`, `dplay_global.h`, `dplayx_messages.c`,
`name_server.c`). Wine 10.0 joins remote hosts only: a DPSP_MSG_ADDFORWARDREQUEST
reaching a session this interface created sent a message to player 1 and was
never answered, so no machine could join a CiukiOS-hosted session (first live
lan-t23, image `6c026c17`). The patch implements the name-server rules of
[MC-DPL4CS] 3.2.5.4-3.2.5.6 and 3.2.6.1: REQUESTPLAYERID honours
JoinDisabled/NewPlayersDisabled and MaxPlayers (DPERR_NONEWPLAYERS); the
joining system player is created from ADDFORWARDREQUEST (session password
checked, DPSP_MSG_ADDFORWARDREPLY on refusal); every other joined machine gets
DPSP_MSG_ADDFORWARD, and after all DPSP_MSG_ADDFORWARDACKs, or the 15 s Name
Table Population timer, a worker thread sends DPSP_MSG_SUPERENUMPLAYERSREPLY
(session description, name, password, every player and group) laid out as the
Windows host Wine's conformance test emulates. The host system player becomes
SYSPLAYER|NAMESRVR (not counted, not an application player), the enumeration
reply honours a Unicode session description and zeroes its pointer fields,
an unsolicited reply is ignored instead of raising DebugBreak, and
`SetSessionDesc(NULL)` returns DPERR_INVALIDPARAMS (as Windows does in Wine's
`test_SessionDesc`) instead of dereferencing NULL. Authored
CiukiOS change under LGPL-2.1-or-later. Evidence:
`docs/validation/fx-dplaylan.md`.

## fx-dplaylan round 2: DirectPlay peer departure (2026-11-24)

`patches/0051-directplay-delete-player.patch` applies after 0050 to Wine 10.0
`dlls/dplayx` (`dplay.c`, `dplayx_messages.c`, `dplayx_messages.h`) and
`dlls/dpwsockx` (`dpwsockx_main.c`, `dpwsockx_dll.h`). Upstream Wine after
10.0 has no departure code to port: the dplayx and dpwsockx commits and merge
requests on gitlab.winehq.org since 2025-01-01, checked 2026-11-24, touch only
a missing `break`, an ANSI flag, the lobby `Connect` interface and build files.
Wine 10.0 sent no DPSP_MSG_DELETEPLAYER and ignored one, so a departed
machine stayed in every other machine's system group. The patch implements
[MC-DPL4CS] 2.2.25, 3.1.4.5 and 3.1.5.14 with the DirectX SDK semantics of
`IDirectPlay3::DestroyPlayer`/`Close`: `DestroyPlayer` (local players only,
otherwise `DPERR_ACCESSDENIED`) and `Close` (every local player, then the
system player) send DPSP_MSG_DELETEPLAYER to every joined machine; a received
one removes a remote player, and a remote system player's deletion removes
that machine's players first. Each removal gives the local players
DPSYS_DELETEPLAYERFROMGROUP for each group the player was in, then
DPSYS_DESTROYPLAYERORGROUP with its data, name and flags (Wine's Windows-run
`test_interactive_Receive`/`test_host_migration`); `Close` leaves no queued
message. In dpwsockx, a guaranteed group send reaches every reachable member
and fails only if no member was reached; on the session host, a remote
machine's stream that ends while its address refuses new connections is
reported to DirectPlay as its system player's deletion, and the name server
repeats the deletions for that machine to the remaining machines; a deleted
remote system player's cached stream is closed. Authored CiukiOS change under
LGPL-2.1-or-later. Design: `docs/design/directplay.md`; evidence:
`docs/validation/fx-dplaylan.md`.

## fx-dplaylan round 3: DirectPlay group traffic and session control (2026-11-24)

Upstream Wine master was checked again on 2026-11-24 (gitlab.winehq.org
`dlls/dplayx` and `dlls/dpwsockx` commits and merge requests): it has no host
migration, DPSYS_SESSIONLOST, IAMNAMESERVER, keep-alive or group wire traffic
beyond Wine 10.0's ADDPLAYERTOGROUP send, so both patches are authored.

`patches/0052-directplay-group-messages.patch` applies after 0051 to
`dlls/dplayx` (`dplay.c`, `dplay_global.h`, `dplayx_messages.c`,
`dplayx_messages.h`). Wine 10.0 found only top-level groups, gave
`CreateGroupInGroup` no id, put `AddGroupToGroup`'s shortcut into the child
itself, and of the group changes after a join sent only ADDPLAYERTOGROUP
and handled none. The patch
implements [MC-DPL4CS] 3.1.4.6-3.1.4.15 and 3.1.5.11-3.1.5.24:
CreateGroup/CreateGroupInGroup (a joined machine asks the host for the id with
DPSP_MSG_REQUESTGROUPID), DestroyGroup (subgroups first), AddPlayerToGroup,
DeletePlayerFromGroup, AddGroupToGroup and DeleteGroupFromGroup send
DPSP_MSG_CREATEGROUP, DELETEGROUP, ADDPLAYERTOGROUP, DELETEPLAYERFROMGROUP,
ADDSHORTCUTTOGROUP and DELETEGROUPFROMGROUP to every joined machine, and the
receiver applies them with the system messages the local call gives
(DPSYS_CREATEPLAYERORGROUP with DPGROUP_LOCAL for a local group and the
parent, DPSYS_DESTROYPLAYERORGROUP, DPSYS_ADD/DELETEPLAYERFROMGROUP,
DPSYS_ADD/DELETEGROUPFROMGROUP). Subgroups are found in their parents' lists;
shortcuts are listed in SUPERENUMPLAYERSREPLY's shortcut section and applied
by the joiner; EnumGroupsInGroup flags shortcuts DPENUMGROUPS_SHORTCUT (Wine's
Windows-run `test_EnumGroupsInGroup`).

`patches/0053-directplay-session-control.patch` applies after 0052 to the
same dplayx files and `dlls/dpwsockx` (`dpwsockx_main.c`, `dpwsockx_dll.h`).
Abnormally terminated players are removed only in DPSESSION_KEEPALIVE
sessions (DirectX SDK DPSESSIONDESC2): the Ping Timer (35 s, eight unanswered
DPSP_MSG_PING, [MC-DPL4CS] 3.1.2.5, 3.1.6.2, 3.2.2.2, 3.2.6.2) and the
provider's evidence of a machine whose stream ended and whose address refuses
connections (now reported, without a message header, on every machine of a
KEEPALIVE or MIGRATEHOST session; DirectPlay decides). The session host's
departure (its system player's DPSP_MSG_DELETEPLAYER, or its loss in a
KEEPALIVE session) follows 3.1.7.1: with DPSESSION_MIGRATEHOST the remaining
system player with the lowest id becomes the host, sends
DPSP_MSG_IAMNAMESERVER, repeats the old host's deletions, opens the provider
again as the session's creator and its players get DPSYS_HOST (Wine's
Windows-run `test_host_migration`); without it the others get
DPSYS_SESSIONLOST and send nothing more. DPSP_MSG_YOUAREDEAD is sent for a
ping from an unknown machine or a second host claim and ends the session of
its receiver (3.1.5.32, 3.2.5.10-11); PINGREPLY and game messages count as a
machine's chatter. Messages that reach a joining machine between its
DPSP_MSG_ADDFORWARDREQUEST and the end of `Open` (a player or group created,
a membership change, DPSP_MSG_ADDFORWARD of a concurrent joiner) are kept in
order and applied once the name table is in place, instead of being dropped
(a kept player already in the table is not created twice; its ADDFORWARD is
still acknowledged). dpwsockx no longer refuses MIGRATEHOST sessions. Authored
CiukiOS change under LGPL-2.1-or-later. Design: `docs/design/directplay.md`;
evidence: `docs/validation/fx-dplaylan.md`.

## fx-t31-ddraw: the Windows 3.1-style Directories list

`0023-comdlg32-fd31-folder-tree.patch` (upper recipe, after 0017) changes
`dlls/comdlg32/filedlg31.c` only. The old-style Open/Save dialog's folder
list (`lst2`) holds the drive root and every folder of the current path,
each with the open-folder icon and indented one level deeper (the current
folder last of them, selected), then the current folder's subfolders sorted
case-insensitively with the closed-folder icon one level below, as plain
names (no brackets, no `[..]`); a double click opens the folder the item
names. Hidden and system folders stay out (as DlgDirList(DDL_DIRECTORY |
DDL_EXCLUSIVE) left them out), the subfolders are sorted with qsort, and a
current directory that is not on a drive (UNC) keeps DlgDirList's bracketed
list. Evidence: Wine bug 48589 (Windows XP/7/10 show this tree; an
application hook reading the list strings failed on Wine's bracketed
names). No Microsoft page giving the exact item layout was found; the
8-pixel indent per level and the selection covering the name only are
CiukiOS choices. Host test: `tests/host/win32/wine/test_fd31_tree.py`.

## fx-bc-oleoop: local RPC and out-of-process OLE (2026-11-11)

Changes made by CiukiOS on 2026-11-11, under LGPL-2.1-or-later. The first
two patches of the F5-14B list are replaced (new names, same positions):

1. `patches/0001-local-rpc-transport.patch` (was `0001-in-process-rpc-only`):
   rpcrt4 keeps Wine's `ncacn_np` and `ncalrpc` transports; only
   `ncacn_ip_tcp` and `ncacn_http` are not built. The NT calls of the pipe
   code become their documented Win32 forms over the CiukiOS named pipes:
   `NtReadFile`/`NtWriteFile` with an IO_STATUS_BLOCK are `ReadFile`/
   `WriteFile` with an OVERLAPPED (Internal is the status, InternalHigh the
   count; ERROR_MORE_DATA is STATUS_BUFFER_OVERFLOW), `NtFsControlFile
   (FSCTL_PIPE_LISTEN)` is `ConnectNamedPipe` with an OVERLAPPED (its
   errors mapped back to STATUS_PIPE_CONNECTED/STATUS_PENDING),
   `NtCancelIoFileEx` is `CancelIoEx`. A failed listen releases its event.
   There are no impersonation tokens in the Windows 98 model: the pipe
   impersonation returns RPC_S_OK without changing identity (the result
   upstream gives when ImpersonateNamedPipeClient fails), and the
   Vista-only client-PID query returns RPC_S_INVALID_BINDING.
2. `patches/0002-rpcss-process-activation.patch` (was
   `0002-disable-rpcss-activation`): combase's RPCSS calls, local-server
   activation (`LocalServer32 -Embedding`), class registration and
   apartment remoting are upstream again. `start_rpcss` starts
   `RPCSS.EXE` from the system directory as an ordinary detached process,
   as Windows 9x runs it (no service control manager), awaits the
   `irpcss` endpoint for at most 30 seconds, and does not restart a
   listening RPCSS. `programs/rpcss` is built as a GUI-subsystem program
   linked to the system MSVCRT; its `wWinMain` serves the endpoint mapper,
   ROT and class table directly, one instance per session (named mutex).
3. `patches/0025-actxprxy-msvcrt.patch`: ACTXPRXY (the standard proxies
   of IServiceProvider and the other ActiveX interfaces) links the system
   MSVCRT, as 0004 does for the other modules. Its WINE_REGISTRY resource
   joins the w32srv OLE defaults.

Sources and decisions: `docs/validation/fx-bc-oleoop.md`.

## fx-inst-msi: Windows Installer 2.0 (2026-11-18)

Changes made by CiukiOS on 2026-11-18, under LGPL-2.1-or-later.
`patches/0041-msi-windows-installer-2.patch` (upper recipe, after 0025) adds
the whole Wine 10.0 Windows Installer to the reused set: MSI.DLL (database,
SQL, streams and storages, costing, file/registry/shortcut/COM/font/ODBC
actions, custom actions of every type, patching, automation),
MSIEXEC.EXE (front end and custom action server), MSPATCHA.DLL and
ODBCCP32.DLL. Every upstream implementation unit is compiled; the changes:

- MSI, MSIEXEC, MSPATCHA and ODBCCP32 link the system MSVCRT (as 0004).
- MSI's helpers for URL sources, Win32 assemblies, BindImage, patch deltas,
  ODBC setup and signatures are delay imports (`DELAYIMPORTS = urlmon wininet
  sxs imagehlp mspatcha odbccp32 wintrust crypt32`); MSPATCHA and ODBCCP32
  are reused PEs, the others resolve to the CiukiOS W21 stubs only when an
  action that needs them runs.
- Windows Installer 2.0 as InstMsiA 2.0 installs it on Windows 98: MSI.DLL
  and MSIEXEC.EXE version resources 2.0.2600.2, `MSI_MAJORVERSION` 2 /
  `MSI_BUILDNUMBER` 2600 (DllGetVersion, VersionDatabase 200), VersionMsi
  "2.00" (two-digit minor version, as Windows Installer formats it) and the
  MsiServer `DllVersion` registry value 2.0.2600.
- Windows 98 facts without NT-only calls: GetVersionExW instead of
  RtlGetVersion (WindowsBuild is the low word of the 9x build number,
  ServicePackLevel 0), GetSystemInfo instead of GetNativeSystemInfo and
  IsWow64Process2 (32-bit x86 only), GetBinaryTypeW instead of NT section
  objects for custom action DLLs.
- The custom action server (`msiexec -Embedding`) starts with CreateProcessW:
  Windows 9x has no access tokens (no elevated linked token) and no WOW64.

The process model, RPC interface and all actions remain upstream. Sources,
decisions and the CiukiOS core additions MSI needs (ADVAPI32 MD5 and
ConvertSidToStringSid, NTDLL RtlComputeCrc32) are recorded in
`docs/validation/fx-inst-msi.md`.

## area3d Cinepak: Wine 10.0 iccvid

`codecs/iccvid/iccvid.c` and `iccvid_private.h` are the Wine 10.0
`dlls/iccvid` files from the pinned archive (`config/wine-pin.json`), with
`codecs/iccvid/0001-iccvid-hardening.patch` applied (upstream file plus that
patch reproduces the vendored file byte for byte). The patch makes the frame
reader stop at `biSizeImage` (bytes past it read as zero, and a strip's
chunk loop ends there, since a zero chunk size read past the end would
never decrease the strip size), codebook chunks write at most the 260
entries each codebook holds (upstream lets a truncated 0x2400/0x2600 header
turn `chunk_size/4` into 0xffffffff entries, a heap overflow found by ASan
with a truncated frame), the codebook count never shrinks so every
allocated codebook is freed (upstream leaks the codebooks of strips beyond a
later frame's strip count; found by the fuzz harness's heap balance), and
writes the
chroma doubling as `* 2` instead of a left shift of a negative `char`. The
whole driver (DriverProc, query, get-format, begin, decompress, end) is
compiled into the codec images through `sdk/win32/codecs/wine_iccvid.inc`,
over the forwarding headers `sdk/win32/codecs/{windef,winbase,wingdi,winuser,
commdlg,vfw,mmsystem}.h` and `wine/debug.h` (`wine_codec_compat.h`: i386
layouts and values copied from Wine's include/). The ICM manager sends 'cvid'
decompression messages to `ICCVID_DriverProc`. Record and evidence:
`docs/validation/area3d.md`.

## fx-gap61 W32-2: CryptoAPI 1.0 and SERIALUI (2026-11-19)

Four patches (`0043` to `0046`, after 0042) append four modules to the reused set, so no recorded
base moves: ADVCRYPT.DLL, BCRYPT.DLL, RSAENH.DLL and SERIALUI.DLL. Windows 98 ADVAPI32 4.80 exports
the CryptoAPI 1.0 client; the CiukiOS ADVAPI32 is authored, so the upstream client is built as its own
module and the authored ADVAPI32 forwards the 39 Windows 98 `Crypt*` exports to it
(`scripts/win32/facades.py CRYPT_FORWARDS`). Details and sources: `docs/validation/fx-gap61-w32r3-crypt.md`.

- `0043-advcrypt-module.patch`: registers a new module directory `dlls/advcrypt` (configure and
  configure.ac) whose two sources include, unchanged, Wine 10.0 `dlls/advapi32/crypt.c` (the CryptoAPI
  client) and `dlls/ntdll/crypt.c` (MD4, MD5 and SHA-1; Windows 98 has no NTDLL, and the reused BCRYPT
  hashes through them). Exports: the Windows 98 `Crypt*` names, the digests and `SystemFunction036`
  (RtlGenRandom, which RSAENH imports). One code change: Wine seeds `SystemFunction036` from NT interrupt
  statistics; it reads the kernel entropy service (`CIUKI_SYS_GETENTROPY`) through the user-mode system
  call gate page, the way the CiukiOS ADVAPI32 and USER32 call the kernel.
- `0044-bcrypt-hash-only.patch`: BCRYPT without the Unix library (no GnuTLS): `UNIX_CALL` reports
  `STATUS_NOT_IMPLEMENTED`, as Wine does when the library is absent, and the NTDLL private unix call
  dispatcher is not linked. The hash, HMAC, random and derivation algorithms work. Links the system
  msvcrt.dll (as 0004) and takes the digests from ADVCRYPT.
- `0045-rsaenh-no-dpapi.patch`: RSAENH as the provider image. Windows 98 has no DPAPI: the
  `CryptProtectData`/`CryptUnprotectData` calls that protect key container blobs store them as exported;
  containers live under `Software\Microsoft\Cryptography\UserKeys` (HKCU) and `...\MachineKeys` (HKLM)
  instead of a Wine key; a verify context no longer asks for the user name. msvcrt.dll as in 0004;
  CRYPT32 is not imported.
- `0046-serialui-msvcrt.patch`: SERIALUI.DLL (the provider KERNEL32's CommConfigDialog and
  Get/SetDefaultCommConfig load) links the system msvcrt.dll.

## fx-scinst: shell folders on the session's environment (2026-11-23)

`patches/0049-shell32-profile-environment.patch` applies after 0047 to Wine 10.0
`dlls/shell32/shellpath.c`. A native CiukiOS profile publishes "User Shell Folders" as REG_EXPAND_SZ
on `%USERPROFILE%` (as Windows 2000/XP do), and Windows expands such values with the user's
environment block (Microsoft Learn, ExpandEnvironmentStringsForUser). Wine's
`_SHExpandEnvironmentStrings` replaced `%USERPROFILE%` with its own default profile tree instead
(the `ProfileList` value `ProfilesDirectory`, `C:\users` when absent and then written into HKLM,
plus `GetUserNameW`), so `SHGetFolderPathW(CSIDL_DESKTOPDIRECTORY)` named a folder that does not
exist, `ISF_Desktop_Constructor` returned `E_UNEXPECTED` and SHGetDesktopFolder failed (the
StarCraft installer's install-directory dialog, "exp1:Error 2"); the derived path was also written
back into HKCU "Shell Folders". With the patch a value whose leading `%VARIABLE%` the process's
environment defines expands through `ExpandEnvironmentStringsW`; Wine's derivation remains for a
process without the variable, and a failed `GetUserNameW` no longer leaves an uninitialized buffer
as the user name. Authored CiukiOS change under LGPL-2.1-or-later. Evidence:
`docs/validation/fx-scinst.md`.

## area3d round 2: Wine 10.0 DIB engine in gdi32

`dibdrv/primitives.c`, `dc.c`, `objects.c`, `bitblt.c` and `dibdrv.h` are
the Wine 10.0 `dlls/win32u/dibdrv` files from the pinned archive
(`config/wine-pin.json`); `dibdrv.h` is unmodified, the other four are upstream
plus `dibdrv/0001-dibdrv-ciukios.patch` (reproduced with `patch -p1
--fuzz=0`; hashes in `dibdrv-sources.json`, checked by
`tests/host/win32/test_gdi32.py` `test_dibdrv_sources_are_wine_10_plus_recorded_patch`).
`dib_default_color_table.c` is `dlls/win32u/dib.c` lines 1067-1156
(`get_default_color_table`) and `bitblt_free_heap_bits.c` is
`dlls/win32u/bitblt.c` lines 166-169 (`free_heap_bits`), both verbatim.
`dibdrv_ciukios.h` is CiukiOS-authored: the win32u types and constants the
engine names (copied from Wine `include/windef.h`, `wingdi.h`,
`wine/gdi_driver.h`, `dlls/win32u/ntgdi_private.h`), gdi32's allocator as
malloc/free, freestanding memmove/memset/memcmp, no-op debug channels and a
`wine_dibdrv_` prefix on the engine's global names. `sdk/win32/gdi32/wine_dibdrv.c`
compiles all of it as one unit and holds the glue (`wine_dib.h`).

Patch 0001, every change:

- each file includes `dibdrv_ciukios.h` instead of `<assert.h>`,
  `"ntgdi_private.h"`, `"dibdrv.h"` and `"wine/*.h"`;
- `primitives.c` enables the existing x86 `memset_16` and `memset_32`
  assembly with Clang, whose Windows MSVC target omits `__GNUC__`.
  Both inline assembly blocks declare their memory writes.
- `primitives.c`: the eight `halftone_*` functions and their helpers (float
  bilinear filtering) are `#if 0`, their table entries point at
  `halftone_null`: gdi32 is built without the FPU (`-mno-80387`), and HALFTONE
  stretching stays with the per-pixel engine;
- `primitives.c`: six `<< 24` of a `BYTE`-valued `int` in the alpha-blend and
  gradient helpers become `(DWORD)... << 24` (signed overflow, UBSan in the
  equivalence test; same bits on every compiler that defined it);
- `dc.c`: `init_dib_info_from_bitmapobj`, `convert_bitmapinfo` and everything
  from `get_clipped_rects` on (win32u regions, DC driver, window surfaces,
  OpenGL) are `#if 0`;
- `objects.c`: the DC colour helpers, pens and lines, `solid_brush`, hatch and
  dither brush creation, `select_pattern_brush` and brush/pen selection are
  `#if 0`; in `pattern_brush` the `select_pattern_brush` call becomes a plain
  failure (gdi32 always hands over the pattern already in the destination
  format) and the `BS_SOLID`/`BS_HATCHED` cases are `#if 0` (gdi32 renders
  those brushes as 8x8 patterns too);
- `bitblt.c`: `blend_rect`, the gradient helpers and everything from
  `set_color_info` on (image driver entry points, stretching, gradients) are
  `#if 0`;
- `bitblt.c` `execute_rop`, `OP_ARGS(PAT,SRC)`: the brush origin moves by
  `SRC - DST` instead of `DST - SRC`. A source pixel (u, v) lands on
  (u - SRC.left + DST.left, ...), so the pattern index of the destination
  pixel x, (x - origin) as in `OP_ARGS(PAT,DST)`, needs origin + SRC - DST on
  the source. Upstream misplaces the brush by twice the offset whenever the
  two rectangles differ (Wine 11.20 on the build host shows it: ROP 0x0C at
  x = 3 takes pattern column x - 6, PATCOPY column x; area3d validation
  record). Found by `tests/host/win32/gdi32/wineblt_test.c`, which compares
  every ROP3 with gdi32's per-pixel engine.

## fx-comclean: references of an ended client process (2026-12-08)

Change made by CiukiOS on 2026-12-08 (rounds 1 and 2), under
LGPL-2.1-or-later. `patches/0054-combase-client-rundown.patch` applies after
0053 to `include/wine/irpcss.idl`, `dlls/combase/combase_private.h`,
`dlls/combase/marshal.c`, `dlls/combase/rpc.c` and
`programs/rpcss/rpcss_main.c`. Wine 10.0 has no OXID resolver and no
pinging, so a client process that ended while it held references on another
process's objects (killed, crashed, or ended without Release) kept that
server alive for the rest of the session. Windows reclaims them when the
client's pings stop ([MS-DCOM] 3.2.6.1, 3.2.2, 3.1.2.6, 3.1.1.6.2); on one
machine the end of the process is seen directly:

- `irpcss.idl`: `irpcss_refs_note(pid, oxid, IRemUnknown IPID, IPID,
  delta)`, appended to the interface (no earlier procedure number moves);
- `marshal.c` `ifproxy_note_refs`: combase notes at RPCSS every change of the
  public references an interface proxy holds, except its own process's
  objects, the IRemUnknown proxies and SORF_NOPING references ([MS-DCOM]
  2.2.18.2). Gains are noted after they are made (an existing proxy's under
  its `remoting_mutex`, as its releases are). A loss is noted before the
  server sees it and reaches the server only if RPCSS applied the note:
  otherwise `ifproxy_release_public_refs` keeps the references (RPCSS gives
  them back when the process ends) and `Proxy_MarshalInterface` hands no
  references over (the new proxy gets its own with RemAddRef). A failed
  RemRelease is not noted back, since the server may have run it;
- `rpc.c` `rpcss_note_refs`: no lock, never starts RPCSS. A failed loss note
  lets the loss go ahead only when RPCSS holds nothing of this process (no
  gain note was applied or failed after it was sent: each one failed to
  connect or was refused by RPCSS, as for a client RPCSS cannot open; and
  none is on its way);
- `rpcss_main.c`: one set per client process, holding a signed count per
  (OXID, IPID) with no clamp, so the order of the notes of a process's
  threads does not matter and a negative balance releases nothing. RPCSS
  opens a SYNCHRONIZE handle to the process (`OpenProcess`; the Windows 98
  model has no `GetNamedPipeClientProcessId`, and where rpcrt4 can name the
  caller a note for another process is refused), and one thread waits on all
  of them with `WaitForMultipleObjects`. When a process ends, its set leaves
  the list and its positive counts are given back with
  IRemUnknown::RemRelease (opnum 5, [MS-DCOM] 3.1.1.5.6.1.3) on the server
  apartment's endpoint, one OXID after the other on a thread of their own;
  a server that does not answer within 5 s is left to its thread (at most 16
  such threads). The call is built as combase's client channel builds one
  (interface version 0.0, empty transfer syntax, the ORPCTHIS prefix of
  [MS-DCOM] 2.2.13.3), since combase registers COM interfaces without the NDR
  transfer syntax a MIDL client stub binds with. Bounds: a note or a balance
  of at most 0x10000 references either way, 4096 interfaces per process, 63
  watched processes.

Sources, decisions and evidence: `docs/validation/fx-comclean.md`.

## fx-d3d89 round 2: the DirectX 8.1 runtime lane (2026-12-08)

Changes made by CiukiOS on 2026-12-08, under LGPL-2.1-or-later.
`scripts/win32/wine_dx81.py` builds DirectPlay 8 (`dpnet`, `dpnaddr`,
`dpnhpast`, `dpnhupnp`, `dpnlobby`, `dpvoice`), DirectMusic (`dmusic`,
`dmusic32`, `dmime`, `dmloader`, `dmstyle`, `dmsynth`, `dmband`, `dmcompos`,
`dswave`, `dmscript`), the DirectSound effect DMOs (`dsdmo`), Direct3D
Retained Mode and its X file loader (`d3drm`, `d3dxof`), DirectDraw Ex
(`ddrawex`) and the DxDiag provider (`dxdiagn`) from the pinned Wine 10.0
archive with the upper patches and these two, at fixed bases in
0x75400000-0x75800000 (record `config/wine-dx81.json`). Every upstream
implementation unit of these modules is compiled.

- `patches/0055-directx81-msvcrt.patch` adds `msvcrt` to the `IMPORTS` of
  the 21 modules and of `libs/fluidsynth` (the static FluidSynth library
  dmsynth links), so they link the one system MSVCRT as 0004 and 0019 do,
  and gives `dlls/dmime/performance.c` the exact half-away-from-zero
  `round()` helper 0004 gives shlwapi (msvcrt.dll exports no C99 `round`).
- `patches/0056-directx81-win98-kernel32.patch` keeps the lane on the
  Windows 98 KERNEL32 surface of the CiukiOS core: FluidSynth's GLib shim
  (`libs/fluidsynth/glib.h`) uses a critical section created on first use
  instead of a slim reader/writer lock (a zeroed mutex, `FLUID_MUTEX_INIT`,
  stays unlocked) and `SleepConditionVariableCS` for its condition wait;
  `dlls/dxdiagn/provider.c` finds a running `conf.exe` (NetMeeting) with
  Toolhelp (`CreateToolhelp32Snapshot`, `Process32First`/`Next`) instead of
  PSAPI; `dlls/dmime/performance.c` and `dlls/dmsynth/synthsink.c` no longer
  set the NT-only diagnostic thread name, as 0038 does for WININET.

Sources, the DirectX 8.1 file list and evidence:
`docs/validation/fx-d3d89-dx81.md`.

## Animate frame masks (fx-hlmenu8)

`patches/0057-comctl32-animate-frames.patch` changes Wine 10.0
`dlls/comctl32/animate.c`. The control retains its monochrome bitmap and
compares a snapshot of the decoded frame bytes, header and palette before
reusing its contents. The key and destination channel precision are part
of the comparison. Pointer identity and frame index never qualify a hit.
Indexed destinations, unsupported layouts and allocation failure regenerate
the mask. Snapshot reads are bounded by the decoded buffer capacity. Failed
snapshot preparation invalidates cache eligibility independently of a
successful uncached mask draw; A, B-fallback, A always regenerates A's mask.
Failed private-frame preparation is discarded before the window copy, and failed
window copies are excluded from frame counts. The existing control critical
section protects this state; stream close frees it after stopping the worker.

One numeric summary per stream per second, plus its final summary, counts
frames, total/maximum drawing milliseconds and mask hits. It uses the
existing `__wine_dbg_output` boundary with a private numeric prefix; NTDLL
validates that prefix before forwarding it as a `frames` diagnostic. Ordinary
Wine debug text remains disabled. Host evidence and the remaining boot 176
acceptance work are described in `docs/validation/fx-hlmenu8.md`.
