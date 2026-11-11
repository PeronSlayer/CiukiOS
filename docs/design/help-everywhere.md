# Help everywhere (G15, 2026-10-24)

Rows HP-1 to HP-4, KB-11, SM-7 of `os-feature-inventory.md`. Windows 98
reference behaviour (all from the Windows 98 Resource Kit text and the
Microsoft documentation named below); the decisions follow it.

## Reference behaviour

- **F1** sends `WM_HELP` (`HELPINFO`, `HELPINFO_WINDOW`: control id, handle,
  help context id, pointer) to the window with the keyboard focus;
  `DefWindowProc` passes it to the parent of a child window. The program opens
  its help. Sources: MSDN `WM_HELP`, `HELPINFO`, `SetWindowContextHelpId`
  (https://learn.microsoft.com/windows/win32/shell/wm-help); Resource Kit
  keyboard chapter (`RK-keys`).
- **Shift+F1** and the "?" caption button (`WS_EX_CONTEXTHELP`,
  `DS_CONTEXTHELP`) send `WM_SYSCOMMAND` `SC_CONTEXTHELP` (0xF180): the pointer
  becomes the help arrow (`IDC_HELP`), the next click is not delivered but sends
  `WM_HELP` for the window under it; Esc cancels. The "?" replaces minimise and
  zoom. Source: MSDN `WM_SYSCOMMAND` (https://learn.microsoft.com/windows/win32/menurc/wm-syscommand).
- **Tooltips** appear after the pointer rests about 500 ms and go away after
  5 s, a click or a key (`TTM_SETDELAYTIME` defaults, Resource Kit `RK-vmm`).
- **MB_HELP** message boxes: the Help button and F1 send `WM_HELP` to the owner.
- **Start > Help** opens Windows Help itself (no submenu).
- **Help** has Contents (books and topics), Index (keywords) and Search (all
  words); Back returns to the previous topic.

## What CiukiOS does

- `apps/accessories/help*.c`: 42 topics: the welcome page and four books (Using CiukiOS, Programs,
  Troubleshooting, Reference), one topic per built-in
  program (id = program name), Contents tree, Index tab (sorted keywords,
  type-ahead), Search tab (every word, prefix match, quoted phrases, ranking
  title 8 / keyword 6 / text 1), Back (16 deep). `help topic:<id>` opens a
  topic; a file path still opens a read-only text file.
- libdeskui: `du_help_topic`, `du_help`, `DU_EV_HELP` (F1 and context help;
  `help_consumed` lets a program answer itself), `widget.tip` tooltips,
  `widget.help` What's This? text, Shift+F1 mode with the help cursor, the
  dialog "?" button (`du_dialog_help_button`). A program without a topic keeps
  F1 as a key (DOS window). The client opens Help with `DESK_LAUNCH` of `help`
  and argument `topic:<id>`; the desktop accepts exactly that (or no argument)
  from any program (`desk_help_argument`).
- Desktop: Start > Help opens Help (About CiukiOS moved to the Start menu
  root, keyboard shortcuts are a Help topic); F1 on the empty desktop opens
  the desktop topic. v3 style bit `DESK_V3_CONTEXTHELP` (16) gives the "?"
  caption button in the minimise slot (also on owned windows); a press sends
  server-to-client `DESK_V3_HELP` (empty). Theme glyph `DESK_GLYPH_HELP`,
  `DESK_TB_HELP`. Window-model row 63 (renumbered after the integrated row 62).
- Win32 user32: F1 -> `WM_HELP` through `DefWindowProc` (controls forward F1),
  parent forwarding, `GetWindowContextHelpId`/`SetWindowContextHelpId`,
  `SC_CONTEXTHELP` mode with `IDC_HELP`, click and Esc handling in `input.c`,
  `MB_HELP`, `WS_EX_CONTEXTHELP`/`DS_CONTEXTHELP` -> v3 style, `DESK_V3_HELP`
  -> `SC_CONTEXTHELP`.

## G15B delivery

- `help_hlp.c`: checked internal-file B+ trees; block LZ77; WinHelp 3.x
  `|Phrases` and 4.x `|PhrIndex`/`|PhrImage`; topic headers and paragraph
  formatting records; `|CONTEXT`, numeric `|CTXOMAP`, `|KWBTREE`/`|KWDATA`;
  topic, external-file and macro hotspots. Original font and image layout is
  reduced to text and image placeholders. Related links preserve their text.
- `help_chm.c` with the pinned libmspack CHM/LZX reader: ITSF/ITSP,
  uncompressed and MSCompressed members, reset tables/SpanInfo, #SYSTEM,
  #IVB/#STRINGS, HHC hierarchy and HHK keywords. `help_markup.c` reads text,
  links and named anchors; script/style contents are excluded.
- WinHelp navigation macros: JumpId/JI, PopupId/PI, JumpContext/JC,
  PopupContext/PC, JumpHash/JH, PopupHash/PH, Contents, Finder, Index,
  Next/Prev/BrowseNext/BrowsePrev and KLink/KL/ALink/AL. Macro strings are
  parsed completely before a page changes. The UI also handles Back/B,
  Exit and CloseWindow. Browse uses the file's sequence addresses.
- `help_navigation.c` and `help_view.c`: built-in related-topic links,
  external relative links, anchors, Back, external Contents/Index/Search,
  and long-topic parts. Limits: 16 MiB input, 8 MiB decoded text, 1 MiB per
  topic, 1,024 topics, 2,048 contents entries, 4,096 index entries and 128
  links/anchors per topic. The 60,000-byte view part keeps the existing
  textarea capacity; Next/Previous Part exposes the rest. Cached allocations
  shrink to the decoded data, rather than retaining maximum-size buffers.
- Eleven reversible question-driven troubleshooters cover unresponsive
  programs, sound, display, DOS games, network, disks, startup/shutdown,
  memory, printing, hardware conflicts and Windows game graphics. Next is
  disabled until an answer is chosen; Back, Finish and Cancel work. They
  provide guidance and never silently change settings.
- `du_set_text` supplies default tooltip and context-help strings by control
  type and common action name. Explicit program strings take precedence;
  typed text is never used as its tooltip. Modal controls use the same
  defaults and now participate in delayed tooltip tracking. Host coverage
  checks every registered control of the 18 native application cases.
- The existing `DESK_LAUNCH` opcode carries the bounded argument described in
  `apps/desktop/help_request.h`. v2 server-to-Help launches forward new
  requests to the existing trusted Help client; v3 client requests may launch
  only Help. The desktop restores/focuses its existing window, including
  during asynchronous startup, and tracks WinHelp callers for HELP_QUIT.
  No syscall, devctl, message number or public ABI record was added. The
  background loader discards superseded requests; repeated requests for an
  open file preserve its Back history.
- `user32/help.c` implements ANSI/Unicode WinHelp dispatch, context/control
  maps, keywords and macros. `hhctrl.ocx` exports HtmlHelpA/W at ordinals
  14/15, forwarded to USER. Supported HTML Help commands: display topic,
  contents, index, search tab, numeric context and close all. Windows paths
  resolve through GetFullPathName/GetFileAttributes before conversion to
  native drive paths. HtmlHelp returns a real hidden USER child proxy which
  forwards WM_CLOSE; it is not a cross-process HWND for the native viewer.
  [Microsoft HH_HELP_CONTEXT](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/htmlhelp/hh-help-context-command)
  documents replacing the topic in an open help window. The primary export
  reference is [Wine's HHCTRL specification](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/hhctrl.ocx/hhctrl.ocx.spec).

## Remaining compatibility work

### fx-os-help implementation contract

Research checked against the reader and viewer on 2026-11-04:
[Microsoft WinHelpA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-winhelpa)
distinguishes HELP_CONTEXTPOPUP from normal topic navigation and tracks callers
until HELP_QUIT. The owner-provided Resource Kit `wrkc27_1.htm`, read in place,
requires Start Help, Contents and selection of a troubleshooting topic.
[Wine's primary HLP reader](https://raw.githubusercontent.com/wine-mirror/wine/master/programs/winhlp32/hlpfile.c)
documents classic 11-byte font descriptors, the 0x80 font switch, bitmap groups
and the even/odd popup/jump hotspot distinction. Microsoft's
[HTML Help executable reference](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/htmlhelp/about-the-html-help-executable-program)
describes authored Contents and Index as part of the viewer.

Implementation decisions: retain bounded text offsets for links and anchors,
and add style runs and inline raster objects to the same page model. Render
passive pages in a clipped, scrollable native canvas; use the existing raster
decoder for CHM images. Classic HLP bitmap decoding must validate packed fields,
palette, dimensions and expanded sizes before allocation. Context popups are
transient surfaces over the current page and do not consume Back entries.
Back records include file, page and position, reopening files on demand rather
than retaining multiple decoded archives. HWND-less requests use the existing
authenticated desktop service connection with window/generation zero, limited
to Help; they cannot launch arbitrary programs or browser URLs. No public SDK
or kernel ABI additions are needed. Macros remain a navigation-only allowlist;
active HTML receives an explicit unsupported-content notice.

The authored PE32 host probe keeps Windows x86 argument passing; its Linux
bridge is compiled with `-mstackrealign`. Without it, the PE's four-byte-aligned
stdcall call reaches Linux-targeted `dispatch` with a misaligned stack, where
the compiler emits `movaps` stores. Disassembly confirms stack realignment
before those stores with the flag. See Microsoft's
[x86 calling conventions](https://learn.microsoft.com/en-us/cpp/cpp/argument-passing-and-naming-conventions?view=msvc-170)
and Clang's [stack realignment option](https://clang.llvm.org/docs/ClangCommandLineReference.html#cmdoption-clang-mstackrealign).
This corrects the host probe's ABI boundary; no SDK calling convention changes.
The existing authored-PE-to-context-42 test remains the execution regression;
SIGSYS from sandbox-denied i386 syscalls is a skip, never execution evidence.

The fx-os-help page surface renders classic HLP size/color/bold/italic/underline/
strike/monospace runs, inline DIB bitmaps (stored, RLE, LZ77 and LZ77+RLE),
and passive CHM headings, emphasis and PNG/JPEG/BMP/GIF images. The renderer
substitutes system raster faces for original HLP font names. Normal and popup
hotspots differ; context popups dismiss on a key, a click or loss of focus and
retain the underlying page and Back history. CHM member anchors are validated
before navigation. Cross-file HLP hotspots and CHM `file.chm::member#anchor`
links retain file, page and position in Back; a failed reopen retains the entry.
The authenticated v3 connection permits Help-only HWND-less requests and matching
results with window/generation zero, after HELLO and sender PID validation.
Other per-window operations still require live IDs. HELP_QUIT tracks callers;
popup-only callers do not retain the viewer.

HP-5 remains partial for exact original font faces, full HLP table/float layout,
device-dependent bitmaps, metafiles, new/MVB font descriptors, binary CHM indexes,
full CSS/Unicode, HtmlHelp embedding/positioning and a true foreign viewer HWND.
Arbitrary toolbar/menu, conditional, mark and execution macros stay unsupported;
only the existing navigation allowlist is accepted. Cross-file navigation macros
outside that allowlist and Windows 3.0 TOMap are not qualified. Images or active
HTML that cannot be displayed have explicit error/unsupported notices. Existing
limits remain: 160-byte launch arguments, 16 MiB input, 8 MiB decoded storage,
1 MiB page text and a 32 MiB compressed-prefix budget; raster decoding additionally
bounds each image to 1024 by 1024. Raster buffers are loaded for displayed pages
and can be evicted and reloaded within that storage budget. Metadata is separately
bounded to 8 MiB. Native and host CHM builds retain `SIZEOF_OFF_T=8` and the pinned
upstream portability patch. G16 owns file dialogs' caption ? buttons.

The owner-local Resource Kit media were read in place for host validation;
their text and binaries were not copied into this repository. Both CHMs and
TZEDIT, WINDIFF and DEPENDS HLP topic streams decode in the host harness.
ASan/UBSan assertions and frame comparisons reach their success markers;
LeakSanitizer teardown requires a lead rerun outside this sandbox, whose
ptrace restriction prevents LSan's thread inspection. This is not a green
LSan result. See `build/codex/g15b-report.md` for exact commands and results.

## G15B reference and implementation contract

Research: Microsoft [WinHelpA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-winhelpa)
defines context, keyword, macro and contents requests; a missing topic must not
silently open an unrelated page. The [Wine 10.0 WinHelp reader](https://github.com/wine-mirror/wine/blob/wine-10.0/programs/winhlp32/hlpfile.c)
provides the primary implementation reference for HLP B+ trees, block LZ77,
3.x/4.x phrase dictionaries and topic addresses. The
[libmspack CHM decoder](https://github.com/kyz/libmspack/blob/55d501976171397ccd5d5a7a1ca7da065b1d9a06/libmspack/mspack/chmd.c)
implements ITSF directories, reset tables and LZX. Reuse that pinned decoder,
with a bounded native memory adapter, rather than implementing another LZX.
[Wine HTML Help](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/hhctrl.ocx/chm.c)
documents through its implementation the #SYSTEM defaults and #IVB/#STRINGS
context aliases. HHC/HHK sitemap objects supply Name/Local entries.
The owner's read-only Resource Kit `build/rskt/wrkc27_1.htm`, “Checking for
Common Issues”, specifies selecting a troubleshooter in Help and progressively
eliminating possible causes; `wrkc09_7.htm` describes clicking ? then a control.

Decisions: external help is read-only topic text with selectable cross-links,
Contents and Index, using the existing Help window. No help macro executes
shell commands or loads native code. Navigation macros resolve through the same
checked topic lookup as links; unsupported commands return an explicit error.
Archive input, decoded topic storage, topic count and per-topic text are bounded;
invalid offsets, truncated dictionaries and cycles fail without replacing the
current page. HLP rendering preserves readable text rather than original GDI
font/bitmap layout. Troubleshooters ask questions, provide Back/Next/Cancel and
record answers only in memory. Toolkit control defaults supply help by control
type and action name, with program-specific strings taking precedence.

## fx-os-help follow-up review

Checked 2026-11-04 against the committed viewer and the lead's three P2
findings. The directive's [WinHelpA reference](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-winhelpa)
still defines topic/context/popup routing and caller lifetime. The read-only
Resource Kit `wrkc27_1.htm`, “Checking for Common Issues”, requires navigating
Help to troubleshoot a component. Microsoft's [HTML Help viewer reference](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/htmlhelp/about-the-html-help-viewer)
describes separate navigation and selected-topic panes. Search must preserve
the selected topic's presentation: decoding search candidates must not evict
its raster data. Search will parse uncached CHM candidates into one bounded
temporary page, release that page after matching, and leave the document's
text/raster cache unchanged.

The external canvas will retain the existing read-only textarea's selection
model and clipboard commands. Pointer hit testing and selection highlighting
use the styled page layout; Shift/arrow and Ctrl selection use the existing
text offsets. A selection drag across a link must not activate that link.

Cross-file Back will queue an immutable history location through Help's
existing single background job. The worker opens/parses the file and prepares
the selected page and images; the UI adopts it only if both the request and
page revisions still match. Successful adoption consumes the history entry;
failed or superseded requests keep it. This follows Microsoft's general
[responsive UI guidance](https://learn.microsoft.com/en-us/previous-versions/windows/win32/win7appqual/preventing-hangs-in-windows-applications)
for moving blocking file work off the UI thread. That guidance documents newer
Windows; it is engineering support for the existing CiukiOS job design, not
evidence of a Windows 98 internal implementation. No new public ABI is needed.

## fx-bc-acc1 round 2: the WinHelp and HTML Help command tables (2026-11-11)

Sources: Microsoft [WinHelpA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-winhelpa)
(command semantics and dwData), the numbers in Wine 10.0 `include/winuser.rh` and `include/htmlhelp.h`,
Wine `dlls/user32/winhelp.c` (dwData sizing: strings for HELP_KEY/PARTIALKEY/COMMAND, `mkSize` for
HELP_MULTIKEY, `wStructSize` for HELP_SETWINPOS), Wine `programs/winhlp32/winhelp.c` (HELP_CONTENTS,
HELP_SETCONTENTS, HELP_FINDER handling), Microsoft [MULTIKEYHELPA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-multikeyhelpa),
helpdeco `helpfile.txt` ([Debian 2.1.3](https://sources.debian.org/src/helpdeco/2.1.3-3/helpfile.txt), `|xWBTREE`/`|xWDATA`
keyword tables per footnote letter) and Wine `dlls/hhctrl.ocx/hhctrl.c` (HtmlHelp command dispatch).

Defect corrected: user32 and the viewer treated command 3 (HELP_CONTENTS/HELP_INDEX, dwData ignored) as a
keyword search and refused dwData 0 with ERROR_INVALID_PARAMETER; HELP_KEY (0x101) was refused; 0xd
(HELP_SETPOPUP_POS, a position) was read as a control map, and 0xa (HELP_CONTEXTMENU) was missing. The whole
table now follows winuser.h:

- user32 resolves HELP_SETCONTENTS (per-process contents topic per file, used by later HELP_CONTENTS),
  HELP_HELPONHELP (the built-in "Using Help" topic), HELP_CONTEXTMENU (a "What's This?" menu, then the
  control's pop-up), HELP_WM_HELP (control map), HELP_SETPOPUP_POS (accepted) and the HELP_TCARD bit;
  HELP_TCARD_DATA/OTHER_CALLER fail with ERROR_CALL_NOT_IMPLEMENTED (no training cards).
- The viewer receives CONTEXT, CONTENTS, CONTEXTPOPUP, FORCEFILE, FINDER, KEY, PARTIALKEY, COMMAND,
  MULTIKEY (table letter + keyword) and SETWINPOS. Keyword strings are semicolon lists; exactly one topic
  opens it, none or several keep the page and show the Index with the keyword typed; HELP_PARTIALKEY ""
  shows the Index. HELP_FINDER selects the Contents tab; HELP_FORCEFILE on the open file and
  HELP_SETWINPOS do not navigate.
- HLP keyword tables: every `|xWBTREE`/`|xWDATA` pair is read with its letter; the Index lists only K
  keywords; the ALink/AL macro searches the A table, KLink/KL the K table.
- HtmlHelp: HH_KEYWORD_LOOKUP and HH_ALINK_LOOKUP (HH_AKLINK, keyword list, Index on failure),
  HH_SAFE_DISPLAY_TOPIC, HH_GET_WIN_HANDLE (the proxy), HH_INITIALIZE (cookie)/HH_UNINITIALIZE,
  HH_PRETRANSLATEMESSAGE (returns 0, not handled), HH_GET_LAST_ERROR (S_OK). Window types, text pop-ups
  (HH_DISPLAY_TEXT_POPUP), HH_TP_HELP_* and information types fail with ERROR_CALL_NOT_IMPLEMENTED.
- `.hlp` and `.chm` files open in Help from Files and the desktop (catalog association), as Winhlp32 and
  HH.EXE do.

Limits kept: pop-up position (HELP_SETPOPUP_POS) is not applied, HELP_SETWINPOS does not size the window,
and a `fIndexOnFail` of FALSE still shows the Index. No new wire opcode or public ABI record.
