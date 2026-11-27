# Win32 input, DDE, layout and MIDI gaps

## Round 1

Research checked 2026-11-27 (local `date -Iseconds` before writing).

The binding behavior references are Microsoft's [AttachThreadInput](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-attachthreadinput), [ShowWindowAsync](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-showwindowasync), [GetShellWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getshellwindow), [DDE transaction management](https://learn.microsoft.com/en-us/windows/win32/dataxchg/transaction-management), [DdeConnectList](https://learn.microsoft.com/en-us/windows/win32/api/ddeml/nf-ddeml-ddeconnectlist), [DdeEnableCallback](https://learn.microsoft.com/en-us/windows/win32/api/ddeml/nf-ddeml-ddeenablecallback), [XTYP_XACT_COMPLETE](https://learn.microsoft.com/en-us/windows/win32/dataxchg/xtyp-xact-complete), [XTYP_ADVDATA](https://learn.microsoft.com/en-us/windows/win32/dataxchg/xtyp-advdata), [SetLayout](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-setlayout), and [window mirroring](https://learn.microsoft.com/en-us/windows/win32/winmsg/window-features#window-layout-and-mirroring). Modern Learn minimum-version tables do not establish the absence of an API on Windows 98: the frozen Windows 98 export inventory and its Arabic/Hebrew mirroring support are the period baseline.

Secondary implementation cross-checks are upstream [Wine DDE client](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/user32/dde_client.c), [input queues](https://github.com/wine-mirror/wine/blob/wine-10.0/server/queue.c), and [mapping](https://github.com/wine-mirror/wine/blob/master/dlls/win32u/mapping.c). Wine's incomplete functions are not evidence of Windows limitations. No upstream code is vendored by this change.

Decisions: input attachment needs a graph, shared focus/activation/keyboard state and keyboard reset at attachment changes. ShowWindowAsync must queue the actual show operation on the owner thread. The native shell's desktop identity is already `U32_DESKTOP`; its live desktop connection determines shell presence. DDE must preserve private handle ownership while copying wire data, assign asynchronous transaction IDs, defer completion, retain blocked callbacks, and enumerate distinct server conversations. RTL mapping reflects about the device width; rectangle edges need the pixel-center versus exclusive-edge adjustment, and saved DC attributes include layout.

MIDI behavior references are Microsoft's [midiConnect](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-midiconnect), [midiDisconnect](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-mididisconnect), [midiOutCachePatches](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-midioutcachepatches), and [midiOutCacheDrumPatches](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-midioutcachedrumpatches). The locally available Windows 98 Resource Kit `wrkc12_1.htm` describes the shared software wavetable synth and MIDI mixer architecture; `wrkc25_6.htm` explains preemptive DDE servicing and installer timeouts. These private texts are read-only and are not copied here.

The current device inventory has zero MIDI inputs, a wavetable synth with volume/stereo-volume support (no MIDICAPS_CACHE), and optional output ports; none is a MIDI thru device. Therefore there is no supported input/thru routing source on this image. Valid non-thru output endpoints must refuse routing; invalid handles and invalid cache arguments must be distinguished from unsupported caching. Adding a fictitious input/thru device would change the device inventory and is outside this directive's existing-device requirement.


Implemented and bounded behavior
------------------------------

The attachment graph and shared input record are private to a USER process. Focus, activation, keyboard state and capture visibility follow the connected component; detaching splits that component and removes foreign focus/activation from each resulting queue. Thread cleanup rebuilds ownership before its record is reclaimed. Another process has no entry in this USER thread table: cross-process attachment is still an open implementation item, and W32-2 stays partial.

DDEML peers exchange copied byte records over the existing detached WM_COPYDATA transport. Clients receive unique transaction IDs and posted completion notifications; synchronous requests wait in the modal pump. Server requests and client advise notifications survive disabled callbacks; EC_ENABLEONE, EC_ENABLEALL, EC_QUERYWAITING and CBR_BLOCK replay are covered. Conversation lists enumerate registered DDEML services and wildcard topic pairs; disconnect frees lists, transactions and links. Callback invocation releases USER's lock, and callback-owned data retains its ownership flag. The existing raw WM_DDE bridge still covers execute transactions; Acknowledged advise updates are paced until the client replies and repeated updates coalesce while it is blocked. Raw REQUEST/ADVISE and full cross-application qualification remain open.

RTL state belongs to saved DC attributes. Pixel centers reflect about width minus one, exclusive rectangle/blit edges receive the corresponding adjustment, and bitmap-orientation preservation suppresses the associated horizontal transfer reflection. The font fixture checks readable Latin glyph placement. This is not evidence of Arabic/Hebrew shaping or bidirectional text correctness.

The native host evidence uses ASan/UBSan with leak detection disabled only for this sandbox session, as explicitly instructed by the owner. Repository sanitizer defaults are unchanged. H1 and LeakSanitizer must be rerun by the lead outside the sandbox. No image, QEMU or hardware evidence is claimed. No public ABI or public SDK header changed; only private USER/GDI records were extended. No code was vendored.


Verification: the production USER fixture passes with the new attachment graph, shell/show, transaction-ID/user-data, wildcard-list, disabled-callback, CBR_BLOCK and acknowledged-advise tests. All 32 GDI tests pass, including PE32 exports and the integer-only audit. Seven export/transport/layout contract tests pass. The MIDI/MCI C fixture passes, including its allocation balance. The ABI section passes 5,092 target/native checks plus devctl/opcode checks; the sandbox rejects the native i386 probe, so the script uses its documented target-JSON fallback. Eleven USER/DDE/MIDI PE32 stdcall symbols were checked with llvm-nm. The API reference generator produces no change. These are host results, with the sandbox limitations above.


The full PE-store unittest builds the core DLLs but cannot finish its authored Win16 fixture: the sandbox kills Open Watcom's i386 `wcl` with SIGSYS. Four frozen-export/ordinal tests pass directly against the completed core DLLs, and 15 USER/GDI/MIDI exports are confirmed as implementations. The full test command and outside-sandbox rerun are recorded in the local handoff report; the gate itself is unchanged. Pending background/caption activation is part of the shared process-local input record and has a peer-owner/foreground-lock regression.

## Round 2

Research and implementation checked 2026-11-27 (local `date` before writing).
This section supersedes Round 1's process-local attachment, zero-input MIDI
inventory and execute-only raw DDE limitations.

The design is [Win32 input attachment across processes](../design/win32-input-attachment.md).
The desktop server now owns authenticated queue registrations, a bounded
attachment graph and the shared focus, activation, capture and keyboard
record. Detach and channel/process exit rebuild the components and prune
foreign owners. Ordered snapshots and attached-focus key/text events use the
same desktop channel; USER preserves reentrant input mutations while a query
waits and uses its existing owner-thread deferral and TranslateMessage path.
The three new fixed-width ABI records have size, alignment and every member
offset in the ABI oracle, together with every new public constant.

MIDI inputs enumerate actual admitted AudioPCI and Solo-1/Vortex UARTs. The
existing Linux v6.12 MPU-401/AudioPCI input operations drain hardware RX into
bounded copied buffers with independent input/output ownership. WinMM
assembles running-status and realtime messages, queues MIM_DATA and
MIM_LONGDATA with timestamps, and owns prepared SysEx buffers until their
completion is delivered. midiConnect routes short input messages to the
opened synth or output port; disconnect and output close remove the route.
Start/stop flush stale RX, suspend/resume reopen a retained input, and a close
during sleep cancels it. The synth/mapper still expose no MIDICAPS_CACHE.

The raw WM_DDE bridge copies global-memory contents and reconstructs local
packed lParams. Raw clients and servers interoperate with DDEML for REQUEST,
ADVISE, UNADVISE and DATA, including hot/warm links, asynchronous completion,
disabled callbacks, acknowledged pacing, busy and negative replies. The
existing execute timeout/retention fixtures now assert the actual foreign
client identity and a server-local copied command block.

Primary references are Microsoft's [AttachThreadInput](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-attachthreadinput)
and [SetFocus](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setfocus),
[midiInStart](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-midiinstart),
[midiInStop](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-midiinstop),
[midiInReset](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-midiinreset),
[MIM_DATA](https://learn.microsoft.com/en-us/windows/win32/multimedia/mim-data),
[MIDI thru](https://learn.microsoft.com/en-us/windows/win32/multimedia/managing-midi-thru),
[midiConnect](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-midiconnect)
and [midiDisconnect](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-mididisconnect).
The wire/ownership references are [WM_DDE_REQUEST](https://learn.microsoft.com/en-us/windows/win32/dataxchg/wm-dde-request),
[WM_DDE_ADVISE](https://learn.microsoft.com/en-us/windows/win32/dataxchg/wm-dde-advise),
[WM_DDE_UNADVISE](https://learn.microsoft.com/en-us/windows/win32/dataxchg/wm-dde-unadvise),
[WM_DDE_DATA](https://learn.microsoft.com/en-us/windows/win32/dataxchg/wm-dde-data)
and [WM_DDE_ACK](https://learn.microsoft.com/en-us/windows/win32/dataxchg/wm-dde-ack).
Linux v6.12's [MPU-401 UART](https://github.com/torvalds/linux/blob/v6.12/sound/drivers/mpu401/mpu401_uart.c)
and [AudioPCI](https://github.com/torvalds/linux/blob/v6.12/sound/pci/ens1370.c)
were checked in the pinned local source. The Resource Kit sections and Wine
cross-checks cited in Round 1 remain applicable; no private text or upstream
code is newly vendored.

Round 2 host evidence: the production USER suite passes, including both raw
DDE directions and native key/text pairing under cross-process attachment.
Two attachment tests pass; the actual desktop wire/input/drop scenario runs
on all five presenters (10 frames equal a full redraw), including a caller
that supplies the foreign thread as the first argument. Seven WinMM/runtime
and frozen-obligation tests, the MIDI/MCI driver-services test, and five
built-store/public-layout checks pass. USER32, WINMM and DSOUND compile and
link as PE32 with the production build recipes (729 USER32 and 200 WINMM
exports). This checks individual DLLs, not an integrated image's closure.

The audiomore suite passes six groups, 10,132 production checks and all four
MPU-401 models; AudioTrident passes four groups and 8,902 production checks,
including AudioPCI UART receive, full-duplex ownership, a stuck RX-ready
budget, absent hardware, suspend/resume and close during sleep. The target
namespace audits pass: audiomore 30 objects/246 globals, AudioTrident nine
units/82 globals, no unreadable foreign objects or external collisions. The
pinned audiomore source check passes 92 files. The ABI gate passes 5,144
target/native checks, 125 distinct devctls and 129 desktop opcodes; the API
reference is regenerated and its check passes. Native i386 execution of the
ABI probe is unavailable (SIGSYS); its documented target-JSON fallback ran.

These are H0 host results with ASan/UBSan and the explicitly requested
`ASAN_OPTIONS=detect_leaks=0` sandbox override. Repository sanitizer defaults
are unchanged. H1 and LeakSanitizer were not run here. The worktree report
`build/codex/w32gaps-report.md` contains the exact commands, results and lead
reruns. Fixtures use distinct authenticated process identities in native
models; isolated PE32 processes, original applications and physical UART
loopback remain lead qualification. No QEMU, OS image build or hardware run
is claimed. W32-2 and W32-4 therefore remain partial. No decision is needed
for the Round 2 implementation; Western Windows 98 shaping stays out.
