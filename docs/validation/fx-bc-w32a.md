# fx-bc w32a: Win32 UI compatibility

Research started 2026-11-05 (local `date --iso-8601=seconds` checked).
Scope: CD-3, CD-8, CD-9, CB-4, WM-15 and W32-2 through W32-6.
The supplied fx-bc.md has 31 lines and no appended amendments or lead notes.
Host results and remaining qualification are recorded below as work completes.

## Review fix: insertion tables and printed page bounds

The lead's `fx-bc-w32a-review-1032.md` reports two P2 defects. Primary
sources rechecked before changing production code:
[EM_SETCHARFORMAT](https://learn.microsoft.com/en-us/windows/win32/controls/em-setcharformat)
requires insertion-point formatting to apply to subsequent text;
[FORMATRANGE](https://learn.microsoft.com/en-us/windows/win32/api/richedit/ns-richedit-formatrange)
defines the twip rendering rectangle, and
[EM_FORMATRANGE](https://learn.microsoft.com/en-us/windows/win32/controls/em-formatrange)
returns the character immediately after the fitted range. Microsoft's
[printing example](https://learn.microsoft.com/en-us/windows/win32/controls/printing-rich-edit-controls)
uses that return as the next page's start. The Resource Kit's `wrkc28_9.htm`
User Interface section still establishes shared controls for applications.

Inspection: all three plain-input builders used fresh default document tables
with attributes indexed in the old document. Preserve the source font/colour
tables in one shared plain-document builder; `wp_insert_slice` then performs
its existing remapping for insertion into a surviving document. This covers
string setters, selected replacement, plain streams, typing and clipboard
paste without changing document quotas or public interfaces.

Inspection: the shared layout paints intersecting partial lines regardless of
`fitted_cp`. Introduce print-only fitting behavior, leaving interactive partial
line painting intact. Printing must stop at its first non-fitting line and
intersect the output DC's existing clip with the formatting rectangle.
[IntersectClipRect](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-intersectcliprect)
retains the caller's clip and excludes the bottom/right edges;
[SaveDC](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-savedc)
and RestoreDC preserve its state. If saving/clipping fails, draw nothing.
Host regressions and final results are recorded in the fix-round report.

Final review-fix evidence: both regressions fail on the supplied pre-fix
uncommitted source; the complete native dialog suite passes 26 tests, and the
separate production USER replay passes. The insertion matrix covers 90 cases
across all three classes. The final scalar i686 build, API-reference generation,
provider audit and export/private-namespace checks pass. The application/provider
run reports 58 tests with 31 explicit skips, which do not qualify skipped
behavior. The component run reports 48 tests with eight LeakSanitizer failures
and one i386 skip. The ABI probe compiles its complete i386 assertions and
reports 3,676 passing contract checks, then fails its leak scan under ptrace.
No sanitizer override was supplied; none of those failed commands is green.

Two successive print pages and both installer sizes were visually reviewed;
print pixels are confined to complete lines and the formatting/caller clip.
Exact commands, results, frame manifests, remaining lead checks and earlier
rounds are preserved in `build/codex/fx-bc-w32a-report.md`. Earlier records below
retain their original commands and sanitizer settings.

## Next round: specification-based installer fixtures

The Windows 98 Resource Kit's `wrkc28_9.htm` requires shared shell controls;
`wrkc25_2.htm` describes Setup/Install and uninstall integration. Missing
commercial media is therefore addressed with authored application fixtures,
with no assertion that those fixtures reproduce a proprietary installer.
The fixtures use the production providers and verify returned data and
notifications, rather than testing only export names. Real-media checks
remain separate lead-owned evidence.

Primary sources rechecked before changes:
[Microsoft common controls](https://learn.microsoft.com/en-us/windows/win32/controls/common-controls-intro),
[common dialogs](https://learn.microsoft.com/en-us/windows/win32/dlgbox/common-dialog-box-library),
[property sheets](https://learn.microsoft.com/en-us/windows/win32/controls/property-sheets),
[PSN_WIZNEXT](https://learn.microsoft.com/en-us/windows/win32/controls/psn-wiznext),
[Print dialog](https://learn.microsoft.com/en-us/windows/win32/dlgbox/print-dialog-box),
[Find/Replace](https://learn.microsoft.com/en-us/windows/win32/dlgbox/find-and-replace-dialog-boxes),
[Rich Edit versions](https://learn.microsoft.com/en-us/windows/win32/controls/about-rich-edit-controls),
and [Wine 10.0 editor](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/riched20/editor.c).

Inspection found a concrete license-page defect: native `WM_SETTEXT` displayed
ASCII RTF source literally, including on the Unicode class. The Wine reference
recognizes an ASCII RTF signature before interpreting plain Unicode. Preserve
that order, reuse the existing RTF parser, and reset selection, modification
and undo as for a normal whole-document replacement. Test both text-setting
and callback-stream license pages. Existing `EM_SETTEXTEX` also needs RTF
dispatch and its documented selection return count; this is an existing
extension, not a claim that Rich Edit 3.0 was bundled with initial Windows 98.
[EM_SETTEXTEX](https://learn.microsoft.com/en-us/windows/win32/controls/em-settextex)
defines that extension. No new SDK/ABI, memory quota or provider substitution
is required.

The composed license-page fixture also exposed a zero-mask wizard defect:
`PSM_SETWIZBUTTONS(0)` during sheet initialization was overwritten by automatic
Next/Finish defaults. Track whether an application explicitly configured its buttons,
including zero, so unaccepted licenses remain gated. The
[PSM_SETWIZBUTTONS contract](https://learn.microsoft.com/en-us/windows/win32/controls/psm-setwizbuttons)
allows that mask. Modeless cancellation retains the documented zero result,
then the application destroys the sheet after its current page becomes NULL
([PropertySheet](https://learn.microsoft.com/en-us/windows/win32/api/prsht/nf-prsht-propertysheeta),
[PSM_GETRESULT](https://learn.microsoft.com/en-us/windows/win32/controls/psm-getresult)).
Page activation uses posted button updates, as Microsoft requires in
`PSN_SETACTIVE`; the fixture pumps those messages before interacting.

The same class audit found that the native edit-entry limit also rejected
programmatic license text. Microsoft's
[EM_LIMITTEXT](https://learn.microsoft.com/en-us/windows/win32/controls/em-limittext)
exempts `WM_SETTEXT`, while
[EM_EXLIMITTEXT](https://learn.microsoft.com/en-us/windows/win32/controls/em-exlimittext)
exempts `SF_TEXT` stream input and retains the limit for `SF_RTF` streams.
Separate that API policy from the existing WordPad/USER allocation quotas.
Programmatic string setters and plain-text streams use the existing bounded
allocator without the typing limit; input, paste and RTF streams retain it.
No host/system/document memory ceiling is raised.

### Next-round evidence and qualification boundary

The composed native fixture passes for RICHEDIT, RichEdit20A and RichEdit20W:
RTF and alternate RTF headers, Unicode precedence, read-only license text,
format masks, string/selection return values, Undo and modify state,
programmatic text beyond a four-character input limit, one-byte plain-text
stream chunks, and ignored negative extended limits. The complete wizard
checks explicit initialization masks, posted page-activation updates,
acceptance/destination vetoes, retained state across Back, Finish/Cancel,
modeless result lifetime and exact allocation counts after repeated teardown.
It fails on the previous native implementation at the literal RTF display.

Native final-state USER/dialog/input replay: **34 tests, one i386 skip, PASS**.
The broader WordPad/clipboard/GDI/printing/console/input run: **77 tests, one
i386 skip, PASS**; the final 34-test replay includes the subsequent input-limit
correction. All applicable native sources are exercised with ASan/UBSan.
Two production installer frames (640x480 and 800x600) were visually reviewed:
readable bold license heading/body, acceptance checkbox/focus, distinct
disabled Back, default Next and Cancel, without clipped text or overlapping
controls. `build/codex/fx-bc-w32a-frames/installer-manifest.json` records hashes.

The independent i686 fixture uses only the SHA-256-pinned Wine 10.0 headers
and production imports. Windows 98 PRINTDLG, PAGESETUPDLG, CHOOSEFONT,
CHOOSECOLOR, FINDREPLACE, property-page V2 and EDITSTREAM layouts compile
with independent assertions. Its import closure passes, including the real
COMCTL32 and COMDLG32 entry points; it includes no successful API stubs and
does not use the system Wine runtime. Authored/provider/installer gate:
**58 tests, 28 explicit skips, PASS for executed checks**. Skipped runtime
gates do not establish PE behavior. The native workflow, compiled full-provider
fixture, eighteen existing file-dialog cases, upstream UI gate and existing
CAB/INF/NSIS/uninstall fixtures require no proprietary installer media.

ABI section: **3,676 target/native checks PASS**, complete i386 SDK assertions
compile, and the runtime probe uses its existing native/target-JSON fallback
after status -31. API-reference generation, final scalar i686 core DLL build,
provider audit/check and private/application document symbol separation pass.
The audit preserves all 1,642 decision rows, 118 declared typed W21-bound
imports and 22 pinned reused PE hashes. This is not new runtime evidence.
No public SDK declarations were added in this round; earlier rounds' public
records/constants remain covered by the literal ABI oracle.

Core/media/registry run: **58 tests, 11 failures, one skip**. The failures
are exactly one independent i386 DIV helper killed with SIGSYS and ten
LeakSanitizer exit failures: one KERNEL32 facade, eight media cases and the
registry connection-lifetime case. The latter reaches its functional PASS
messages. All ten report `LeakSanitizer does not work under ptrace`.
There is no ASan memory-error or UBSan runtime-error report in that run.
`ASAN_OPTIONS=detect_leaks=0` was supplied where permitted; scripts overriding
their leak settings remain unchanged, and these failed runs remain failed.

**True sandbox blockers:** `host kills i386 adapter startup/confinement with
SIGSYS before PE startup`, independent probe/helper status -31, and
`LeakSanitizer does not work under ptrace`. Missing commercial media or peers
did not stop source implementation or fixture construction. No policy
decision is pending. WM-15, CB-4 and W32-6 retain done (host); CD-3/8/9 and
W32-2/3/4/5 retain partial qualification until the full production-provider
runtime gates can actually execute. No observed native fixture failure is
left unfixed; unexecuted PE behavior is unqualified.

The lead must run the new H1 fixture, all eighteen file-dialog cases, the
31-unit upstream UI gate and the unchanged leak-enabled suites on a host
permitting their execution. Real-media follow-up: original InstallShield,
Wise, NSIS and IExpress install/Back/Cancel/Finish/uninstall; read-only
RTF licenses and long paths; component-tree/list notifications; original
document applications' Open/Save/Find/Font/Color/Print/Page Setup, cross-process
clipboard and MDI, plus multimedia and console smoke with real applications.
Then qualify one integrated image with its SHA-256, applicable f5-core
dialog/upper-DLL/NSIS/input/media/CD/GL cases, acc-t23 and the T23 self-test.
No QEMU, systemd scope, OS-image build, Git mutation or dev_diary edit ran.
Exact commands/results and all prior-round evidence are preserved in
`build/codex/fx-bc-w32a-report.md`.

## Round 3: native Rich Edit and property sheets

Research checked on 2026-11-06 with the local `date -Is` command. The full
AGENTS.md and fx-bc.md were read again. The directive in this worktree still
has 31 lines and no appended amendment or lead note. The current request's
integration requirements supplement that text.

Primary sources consulted before this implementation:

- [Microsoft Rich Edit overview](https://learn.microsoft.com/en-us/windows/win32/controls/about-rich-edit-controls),
  [EM_STREAMIN](https://learn.microsoft.com/en-us/windows/win32/controls/em-streamin),
  [EM_STREAMOUT](https://learn.microsoft.com/en-us/windows/win32/controls/em-streamout),
  [EM_SETCHARFORMAT](https://learn.microsoft.com/en-us/windows/win32/controls/em-setcharformat)
  and [EM_SETPARAFORMAT](https://learn.microsoft.com/en-us/windows/win32/controls/em-setparaformat).
  Stream callbacks can supply arbitrarily split chunks, report an error or
  terminate with zero bytes. Positions count UTF-16 units, not UTF-8 bytes.
  Formatting masks select fields; default, selected and whole-document
  character formatting are different operations.
- [Microsoft property sheets](https://learn.microsoft.com/en-us/windows/win32/controls/property-sheets),
  [wizards](https://learn.microsoft.com/en-us/windows/win32/controls/wizards),
  [PSN_WIZNEXT](https://learn.microsoft.com/en-us/windows/win32/controls/psn-wiznext)
  and [PSN_WIZFINISH](https://learn.microsoft.com/en-us/windows/win32/controls/psn-wizfinish).
  Pages are real modeless dialogs. DWL_MSGRESULT, rather than the dialog
  procedure's Boolean return, carries navigation/application vetoes.
  Wizard97 includes both historical flag values. Later Aero-only behavior
  is not the Windows 98 reference.
- [Wine 10.0 property-sheet implementation](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/comctl32/propsheet.c),
  [Rich Edit editor](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/riched20/editor.c),
  [Rich Edit tests](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/riched20/tests/editor.c)
  and [public Rich Edit declarations](https://github.com/wine-mirror/wine/blob/wine-10.0/include/richedit.h).
  These provide historical-version distinctions and independent ABI values.
- Local RK-vmm `wrkc28_9.htm`, User Interface, paragraphs 3–4: applications
  share shell controls. The pinned Wine COMCTL32/COMDLG32/RICHED20/RICHED32
  DLLs remain the providers used by ordinary Win32 programs. They are not
  replaced by a smaller authored compatibility DLL.

Repository inspection found no native Rich Edit class or general property
sheet/wizard manager. The native implementation now reuses the WordPad
document and RTF sources, with private symbol names and USER's existing
bounded allocator. It adds no second CRT and changes no memory quota.
Registration is explicit (`CiukiRichEditRegister`), preserving classes that
a loaded Wine DLL has registered. The native PropertySheetA/W implementation
uses production USER dialog creation, page procedures, notification delivery
and the production message pump. Wine COMCTL32's own exports remain in place.

Native and Wine coverage are distinct: the native document model supplies
the shared WordPad text/formatting repertoire; the full Wine implementations
continue to supply the wider Win32 control, OLE/text-services and dialog
interfaces. Native evidence alone cannot qualify the full Wine providers or
an original installer. Exact final verification and the external execution
blockers are recorded in the Round 3 report.

Additional native contracts checked against primary sources:
[EN_PROTECTED](https://learn.microsoft.com/en-us/windows/win32/controls/en-protected),
[EN_MSGFILTER](https://learn.microsoft.com/en-us/windows/win32/controls/en-msgfilter),
[EN_LINK](https://learn.microsoft.com/en-us/windows/win32/controls/en-link)
and [EM_FORMATRANGE](https://learn.microsoft.com/en-us/windows/win32/controls/em-formatrange).
They govern editing vetoes, input filtering, link ranges and print measurement
versus rendering. The Windows 98/ME distinction is kept; later Aero behavior
and Windows NT subsystem architecture are not introduced.

The native regression includes independent application-side RTF decoding,
chunked input and output error handling, UTF-16 surrogate positions, rich
clipboard formatting, paragraph geometry and line queries, print-to-DIB
pixels, links/filter/protection notifications, and reentrant destruction.
Wizard tests cover PSN_WIZNEXT/KILLACTIVE/SETACTIVE ordering, Back and
resource/template redirection, Finish/Cancel vetoes, dirty/apply/reset,
modeless result lifetime, modal owner blocking and dynamic page ownership.
Explicit allocation counters cover callback-free teardown. A separate
boundary regression fills the existing USER quota exactly, proving a
subsequent allocation cannot escape it by unsigned subtraction wrap.

Round 3 final evidence (all jobs sequential, `nice -n 19`):

- Broad native/UI/WordPad/clipboard/GDI/printer/console/input/GL run:
  104 tests, one skip, PASS. The full OpenGL module passes.
- Final dialog/USER/input replay after legacy positions and page keyboard
  navigation: 33 tests, one skip, PASS. Final Rich Edit/property-sheet
  replay after WM_SETFONT document/default formatting: two tests, PASS.
- Final native export/namespace/provider gate: 14 tests, three explicit
  i386 SIGSYS skips, PASS for the available checks. The larger installer
  fixture group reports 56 tests, 27 skips, PASS for available checks.
- SDK oracle: 26 records, 233 constants and 491 independently extracted
  i686 values. Every field is checked by literal assertions. ABI section:
  3,676 kernel contract checks plus the SDK compile-time checks, PASS;
  i386 execution is SIGSYS-blocked, so its existing native/target-JSON
  fallback runs. API reference generation and final i686 core DLL build pass.
- Final Wine audit/check passes against the new core: 1,642 historical
  decision rows preserved, 118 typed W21-bound imports still explicit,
  22 pinned upper PE hashes retained. No new runtime qualification is
  inferred from that audit. llvm-nm and the namespace fixture verify no
  private-model exports collide with the application model.
- Kernel32: 21 tests, two failures and one skip. The independent i386
  division helper exits with SIGSYS (-31); the facade's forced leak scan
  fails under ptrace. Media: 15 tests, eight forced LeakSanitizer exit
  failures under ptrace. Their repository leak policies are unchanged.
  These commands remain failed, with no ASan/UBSan memory error reported.
- Original-program runtime remains blocked before PE startup with the exact
  gate reason `host kills i386 adapter startup/confinement with SIGSYS before
  PE startup`. The required local original-installer media directory is
  absent. No local payload paths or contents are published.

Final production USER/GDI PNGs at both 640x480 and 800x600 were reviewed:
readable rich text, correct white Wizard97 header, visible focus/default
buttons and mnemonics, aligned controls and no overlap in the reviewed
areas. Hashes are in
`build/codex/fx-bc-w32a-frames/native-manifest.json`. These frames cover the
native paths; the full canonical Wine providers require their own runtime
evidence. Exact commands/results, remaining gates and historical rounds
are in `build/codex/fx-bc-w32a-report.md`.

## Sources checked before implementation

The owner's read-only Resource Kit extraction was consulted at
`/home/peronslayer/Desktop/CiukiOS/build/rskt`:

- RK-vmm, `wrkc28_9.htm`, User Interface: applications share shell common
  dialogs, tree views and list views. This supports reuse of the existing
  USER/GDI and Wine common-control implementations.
- RK-apps, `wrkc25_2.htm`, Installing Applications: Add/Remove discovers
  Setup/Install, records uninstall information and integrates program groups.
  `wrkc25_3.htm` distinguishes DOS sessions from rebooting into DOS mode;
  `wrkc25_4.htm` describes application launch and OLE data exchange.
- RK-mm, `wrkc12_1.htm`, Overview of Multimedia: DirectDraw, DirectSound,
  DirectInput and MCI are distinct services. Their existing host suites do
  not establish physical-device or original-game qualification.
- RK-keys, `wrkappg_1.htm`: the existing MDI contract records the window-menu
  and document-switching shortcuts. No NTVDM semantics are adopted.

Internet primary sources:

- [Microsoft Common Dialog Box Library](https://learn.microsoft.com/en-us/windows/win32/dlgbox/common-dialog-box-library),
  [Print dialog](https://learn.microsoft.com/en-us/windows/win32/dlgbox/print-dialog-box),
  [common controls](https://learn.microsoft.com/en-us/windows/win32/controls/common-controls-intro):
  retain classic comdlg32/comctl32 interfaces, including return structures,
  notifications, cancellation and hook behavior; API presence alone is not
  evidence that an original program works.
- [Microsoft MDI](https://learn.microsoft.com/en-us/windows/win32/winmsg/multiple-document-interface):
  retain frame/client/child routing and TranslateMDISysAccel. Inspection
  confirms WM_NEXTMENU and outline tracking already exist in this checkout;
  the inventory's older missing-feature wording is stale.
- [Microsoft clipboard formats](https://learn.microsoft.com/en-us/windows/win32/dataxchg/standard-clipboard-formats)
  and [GetClipboardData](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getclipboarddata):
  text synthesis must respect CF_LOCALE, and results belong to the clipboard.
  Preserve the existing desktop-owned transport and delayed-render protocol.
- [Microsoft bitmap compression](https://learn.microsoft.com/en-us/windows/win32/gdi/bitmap-compression):
  RLE4/RLE8 encoded, absolute, delta and end markers. The shared DIB parser,
  clipboard and GDI already implement these; no new decoder is necessary.
- [Microsoft code page reference](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-ucoderef/28fefe92-d66c-4b03-90a9-97b473223d43)
  identifies ANSI/OEM page pairs. The clipboard store currently maps all ANSI
  text as CP1252 and OEM as CP437/850, corrupting other input locales.
- [Wine 10.0 NLS generator](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/tools/make_unicode)
  and [NLS data](https://github.com/wine-mirror/wine/tree/wine-10.0/nls):
  use the repository's pinned upstream tables for single-byte and East Asian
  double-byte clipboard conversions. Keep Wine's existing notices in
  `third_party/wine/{LICENSE,COPYING.LIB,AUTHORS}`. The generated private table
  has only static data; it does not include upstream C translation units.

## Implementation decision

Keep locale conversion in the desktop-owned store so native and Win32 clients
receive the same bytes, including delayed CF_LOCALE. Add private generated
tables rather than a new public ABI or a second clipboard service. Bound
conversion output by the existing clipboard quota and preserve explicit
formats verbatim. Do not change memory limits or add panic paths.

## Delivered behavior

`apps/libdeskui/cliptext.h` replaces the store's three hard-coded code-page
tables with private, reproducible Wine NLS data: 30 pages and 345 LCID pairs.
It measures conversion size before allocation, handles DBCS input/output,
keeps UTF-16 terminators, replaces an unrepresentable surrogate pair once and
refuses unsupported locales for synthesis. Explicit formats remain byte exact.
The 30 pages include the ANSI CP1250–1258 family, Thai CP874, the existing
CP437/850 pages and East Asian CP932/936/949/950. This does not add Win32
process-wide ACP selection, keyboard input methods or DOS code pages.

The table generator, input hashes and upstream notices are under
`tests/host/desktop/clip_codepages.py` and `third_party/wine/clipboard/`.
No upstream C file is included. The i686 object exports only the eight
pre-existing `clip_*` functions. The resulting object is 592,844 bytes of
code/read-only data, with zero writable data and BSS; no memory limit changes.

Regressions cover 11 locale examples in every ANSI/OEM/UTF-16 direction
across native clients; truncated DBCS, a 70,000-character DBCS expansion,
supplementary fallback, unknown locale and output quota. The first
international conversion assertion fails on the old store. The production
USER replay covers Japanese text with delayed CF_LOCALE, synthesized Unicode
and exact OEM bytes, cached handles and conversion after owner release.

The independent codec audit checks 69,303 defined byte sequences and exact
reverse round trips. It explicitly checks 250 vendor-specific differences:
CP864's ASCII percent and the CP950 private-use extension. Reproduction from
all 31 hashed input files (30 pages plus locale.nls) is byte identical.

## Verification and limits

- Production USER replay: passed, including the new Win32 regression, MDI
  menu boundaries, outline/full-window movement, palette/metafile handles,
  RLE clipboard DIBs and native metafile/CLP interoperation.
  The complete USER module has four passing tests (production USER, GL,
  public layout and PE exports) and one sandbox-blocked icon-parser
  LeakSanitizer exit scan; the module as a whole is not green.
- Dialog suite: 20 tests passed; GDI suite: 23 tests passed. The production
  font-bridge frames match the pinned bytes. Visually reviewed the 640x480
  control gallery and 800x600 classic Setup Options dialog: legible text,
  focus indication and control layout, without overlap in the reviewed areas.
  These frames exercise built-in USER controls, not all reused Wine controls.
- Native clipboard UBSan replay: all assertions passed, including conversion
  bounds and existing delayed-render, file-list, CLP and legacy-DIB checks.
- The unmodified ASan/UBSan clipboard suite reaches its success messages but
  its LeakSanitizer exit checks are blocked by sandbox ptrace restrictions.
  The ABI section passes 3,676 assertions after its i386 runtime probe gets
  SIGSYS; its LeakSanitizer exit scan is blocked too. Neither is a green run.
- Console suite: UBSan and i686 CUI/GUI fixture checks pass; the ASan case's
  LeakSanitizer scan is blocked. No console implementation change is claimed.
- Core PE DLL build and native i686 store compilation pass. No public ABI or
  SDK header changed. API reference regeneration leaves tracked output intact.
- Both file-dialog tests skip. After building the core DLLs, the authored
  test reports a qualified-cache mismatch (21/22 upper DLLs); the upstream
  comdlg32 conformance PE is absent. In particular, the recorded comdlg32 hash
  is `176fcef6ffd2e78b8027176a1152fa456c4e7b115b6a4fefdfa2f300698cd769`,
  whereas the supplied cache has
  `88dc12a9b05acf4006b2bd87c0ac02b04558fe62e7985066563a499e2063f160`.
  The qualification record was not rewritten to accept mismatched binaries.

## Round 1 outstanding directive requirements (historical)

This lane is **not complete**. Keep its inventory rows partial until the
following have evidence or implementation:

- Win32 PrintDlg/PageSetupDlg, all reused common controls, rich edit, property
  sheets and wizards through original programs; the existing native rich-edit
  and general wizard-framework inventory gaps are not implemented here.
- Authored file-dialog cases and zero-failure upstream units against matching,
  qualified upper DLLs; current skips establish no runtime behavior.
- Remaining KERNEL32/USER32/GDI32/ADVAPI32 and reused shell/OLE API breadth,
  original installers/uninstall and multimedia/console runtime qualification.
- Clipboard metafile cross-format synthesis, unsupported locale/code-page
  behavior and the full leak-enabled checks outside this sandbox. Serialized
  exact-format palette/metafile handles and CLP retention already have tests;
  they are distinct from automatic cross-format conversion.
- Lead-owned canonical integrated build, guest checks and physical trials.
  No QEMU, systemd scope or image build was run here.

The report at `build/codex/fx-bc-w32a-report.md` lists exact verification
commands, final results and the lead's qualification checklist.

## Round 2 implementation decisions

The primary Microsoft contracts rechecked before this round's code are
[DocumentProperties](https://learn.microsoft.com/en-us/windows/win32/printdocs/documentproperties),
[DeviceCapabilities](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-devicecapabilitiesa),
[GetPrinterDriver](https://learn.microsoft.com/en-us/windows/win32/printdocs/getprinterdriver),
[DEVMODE](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-devmodea),
[Print dialog](https://learn.microsoft.com/en-us/windows/win32/dlgbox/print-dialog-box),
[Page Setup](https://learn.microsoft.com/en-us/windows/win32/dlgbox/page-setup-dialog-box),
and [synthesized clipboard formats](https://learn.microsoft.com/en-us/windows/win32/dataxchg/clipboard-formats).
Wine 10.0 `dlls/comdlg32/printdlg.c` was checked against the actual printer
exports. Its default-printer path dereferences PRINTER_INFO_2.pDevMode and
requires DRIVER_INFO_3; both are absent in the current native bridge.
Implement those contracts over the existing printers, including ANSI/Unicode
DEVMODE sizing, input/output merging, paper/bin/resolution queries and exact
buffer negotiation. Report unsupported physical features as unavailable.
Keep driver properties prompting separate from noninteractive mode queries;
never report an unshown prompt as accepted.

Clipboard conversion must use the existing GDI WMF/EMF converters and preserve
explicit formats. Announce the counterpart for enumeration, reconstruct local
handles only in the requesting process, and retain the original bytes after
owner exit. Unknown LCIDs use the store's default locale for synthesis (the
Windows fallback policy); supported LCIDs keep their own ANSI/OEM tables.
No new kernel service or memory limit is required.

The text policy also follows Wine's upstream
[`get_format_codepage` and text synthesis](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/user32/clipboard.c):
an unsupported LCID falls back to ACP/OEMCP, and conversion uses
WideCharToMultiByte with flags zero. Round 1's exact-only reverse table was
incompatible with that policy. The generated tables now retain Windows'
best-fit mappings; fullwidth A and Unicode minus regressions independently
check this distinction. This supersedes the earlier round's policy and limits.

### Printer bridge

The [CreateDC](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-createdca)
and [CreateIC](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-createica)
contracts also apply to the device-name/driver/port tuples COMDLG32 returns.
Ignore the legacy output port when creating a printer DC; it must not become
a pathname override. Retain FILE: as a Print-to-File request and obtain its
actual filename through the existing common Save dialog at StartDoc, as the
Print dialog contract specifies. A canceled prompt queues no job. The modal
loop must run without the GDI lock. Driver identity is selected by the native
printer, rather than rejecting its own returned driver name.

`GetPrinter(A/W)` and `EnumPrinters(A/W)` level 2 now include an aligned,
complete Windows 98 DEVMODE (156 ANSI bytes / 220 Unicode bytes).
`GetPrinterDriver(A/W)` implements levels 1/2/3 and exact buffer negotiation,
including a double-NUL dependent-file list. `DocumentProperties(A/W)` returns
the required size, initializes/merges caller settings (including in-place
input/output), validates declared member extents, preserves the caller on
error/cancel, and updates defaults for DM_UPDATE.
Default queries load the current printer configuration even through a handle
opened before another client changed its defaults. `DeviceCapabilities(A/W)`
reports the native driver's actual papers, sizes, bin, resolution, copies,
monochrome/duplex/collation limits and DEVMODE versions/sizes.

DM_IN_PROMPT opens a real USER dialog with orientation, paper size and copies.
It validates input, returns IDOK/IDCANCEL, and leaves no GDI lock held across
the modal loop. Its production USER/GDI test reviews both 640x480 and 800x600
frames, rejects zero copies, accepts A4/landscape/four copies, cancels without
changing the output, and verifies that the owner is enabled on return.
The inspected frames have readable labels, aligned fields and buttons, clear
focus, and no overlap. They are host toolkit renders, not original Win98 frames.

No public record or constant was added: the six new SDK declarations use
opaque DEVMODE/DRIVER_INFO buffers. Their exact signatures are in the ABI
oracle. The public SDK change still requires the ABI section and regenerated
API reference, recorded in the report.

### Metafile synthesis and shared GDI audit

Microsoft's [GetWinMetaFileBits](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-getwinmetafilebits)
and [SetWinMetaFileBits](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-setwinmetafilebits)
require a usable converted picture, not merely a handle. The new cross-format
test exposed that the old converters silently dropped object, text and bitmap
records. Both directions now replay through the existing production GDI
recorders. The EMF copy remains embedded in WMFC comments for byte-exact
round trips; native WMF playback recognizes those metadata comments and plays
the actual WMF drawing records that follow them.

The audit also found a word-aligned WMF BITMAPINFO passed to a DWORD-aligned
GDI reader, and pen/font sizes scaled before later mapping records. DIB
playback now copies to aligned storage with checked image extents; compressed
recording uses its declared compressed byte count. EMF pen/font scaling occurs
for the drawing operation, so objects selected before mapping changes retain
their intended appearance. Scoped temporary selections are restored/freed.

USER synthesizes CF_METAFILEPICT/CF_ENHMETAFILE with process-local handles,
advertises the counterpart for availability/enumeration/count, preserves
explicit formats, and caches the result for the clipboard sequence. Tests
compare every pixel of independently encoded brush/clip/text/bitmap diagrams
in both directions, including delayed sources and owner release. Exact-format
native WordPad/RTF/CLP byte retention remains covered by the same replay.

### Common control and dialog runtime gates

The pinned upper rebuild reproduces all 22 qualified PE hashes; no
qualification was rewritten to accept different DLLs. The upstream PE tests
are now built locally. The strict w32a host gate selects 24 Win98 common-control
units (including property sheets), the four common-dialog units and all three
rich-edit units. It requires a completed summary, nonzero assertions, zero
unexpected failures and exit zero for each unit, with exact program hashes.
It installs a native printer config for Print/Page Setup tests. A skipped
preflight is unavailable evidence, never a passed unit.

The sandbox kills the i386 H1 adapter with SIGSYS before any PE starts. Thus
original-program/common-control runtime qualification cannot be inferred from
successful compilation or from native USER/GDI tests. The report lists each
row's actual state and the remaining lead-executable checks. No QEMU, image
build, systemd scope, commit or dev_diary edit was performed.


## Final host state

The final printer/dialog replay passes 22 tests; production USER plus native
clipboard/code-page audit passes 12; scalar GDI passes 23; focused software GL
passes five. The final printer/defaults/export/audit replay passes its runnable
checks. The strict 31-unit PE gate remains skipped at SIGSYS startup. Audio,
input, DirectDraw and runnable native shell/installer checks pass with their
explicit unavailable cases retained. KERNEL32 has two environmental failures
(i386 SIGSYS and a restored leak scan); media has eight LeakSanitizer exit
failures because its script forces leak detection. Those modules are not green.
The full GL module also retains its intermediate setup compilation failures;
final focused GL and i686 core compilation pass after the correction.

The ABI section passes 3,676 target/native checks and the six added signature
assertions; the complete i386 oracle compiles, while its runtime probe is
SIGSYS-blocked. Core PE compilation, scalar instruction audit and API reference
regeneration pass. WINSPOOL forwards all six new driver APIs to real GDI
exports. The refreshed Wine audit has 118 W21-bound imports; the six printer
calls are absent from that set. Frozen historical actions are retained while
current closure text describes actual implementations. All 22 qualified upper
PE hashes remain unchanged. Private clipboard tables compile to 644,693 bytes
of code/read-only data, zero data/BSS, exporting only the original eight clip_*
functions. No vendor C include or new external table symbol was introduced.

WM-15, CB-4 and W32-6 have host completion within their documented contracts.
CD-3/CD-8/CD-9 and W32-2/3/4/5 remain partial. Native rich-edit/general wizard
framework work remains unimplemented, and original-program/PE/guest/device
qualification remains open. Every requirement retains its beta scope.
The report preserves the complete round-1 report and lists exact commands,
results, adopted policies and remaining checks for every row.
