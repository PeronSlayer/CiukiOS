# One system clipboard (G5, G5b)

Implementation review, 2026-10-23 22:43 CEST. Scope: G5 of
`docs/directives/g1-g6-os-gaps-batch-1.md`, inventory CB-1, CB-3–CB-8 and
KB-10. The G5b contract below completes Amendment 1; qualification limits and
remaining G17 work are recorded at the end.

## Research and expected behaviour

Primary sources checked against the former implementation:

- Microsoft [Clipboard Operations](https://learn.microsoft.com/en-us/windows/win32/dataxchg/clipboard-operations):
  exclusive access, ownership acquired by EmptyClipboard, multiple formats,
  delayed rendering and memory ownership. This requires a desktop lock shared
  by native and Win32 clients, rather than three unrelated stores.
- Microsoft [Clipboard Formats](https://learn.microsoft.com/en-us/windows/win32/dataxchg/clipboard-formats)
  and [Standard Clipboard Formats](https://learn.microsoft.com/en-us/windows/win32/dataxchg/standard-clipboard-formats):
  standard IDs, synthesized text and bitmap formats, CF_LOCALE, CF_HDROP,
  private and registered formats. A process-local sequence counter cannot
  describe changes made by another program.
- Microsoft [WM_RENDERFORMAT](https://learn.microsoft.com/en-us/windows/win32/dataxchg/wm-renderformat),
  [WM_RENDERALLFORMATS](https://learn.microsoft.com/en-us/windows/win32/dataxchg/wm-renderallformats),
  and [SetClipboardViewer](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setclipboardviewer):
  rendering a requested format does not open the clipboard; rendering on
  owner destruction does. Viewers receive change notifications and maintain
  their existing chain.
- Microsoft [Shell Clipboard Formats](https://learn.microsoft.com/en-us/windows/win32/shell/clipboard),
  [DROPFILES](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/ns-shlobj_core-dropfiles)
  and [Handling Shell Data Transfer Scenarios](https://learn.microsoft.com/en-us/windows/win32/shell/datascenarios):
  transfer file lists as CF_HDROP; communicate Cut with Preferred DropEffect;
  consume a successfully completed move without deleting a newer clipboard.
- Microsoft code-page mappings:
  [1252](https://www.unicode.org/Public/MAPPINGS/VENDORS/MICSFT/WINDOWS/CP1252.TXT),
  [437](https://www.unicode.org/Public/MAPPINGS/VENDORS/MICSFT/PC/CP437.TXT),
  [850](https://www.unicode.org/Public/MAPPINGS/VENDORS/MICSFT/PC/CP850.TXT).
  Tables are deterministic; no third-party implementation is vendored.
- The owner's Windows 98 Resource Kit, Appendix G (`wrkappg_2.htm`, lines
  60–65), assigns Print Screen to the desktop and Alt+Print Screen to the
  active window. Appendix D (`wrkappd_3.htm`, line 180) lists Clipboard
  Viewer. Chapter 25 (`wrkc25_3.htm`–`wrkc25_5.htm`) supplies the Windows 98
  DOS-session context; this implementation does not use NTVDM as its model.
  Media remain read-only and are not redistributed.
- [V7 VGA Technical Reference, table 4-4](https://www.vgamuseum.info/images/doc/headland/video7_v7vga_technical_reference_manual_jun88.pdf):
  BIOS text mode, columns, displayed page offset, rows and character height.
  The VM snapshot validates those guest-controlled fields before reading
  character bytes from B0000/B8000.
- Phoenix [System BIOS for IBM PC/XT/AT Computers and Compatibles](https://vtda.org/books/Computing/Programming/SystemBIOSforIBMPC_XT_ATComputersandCompatibles_Phoenix.pdf),
  keyboard character tables (p. 149) and the 40:19 BIOS work byte: Alt plus
  decimal keypad digits produces an OEM character. The synthetic INT 9
  must accumulate those digits and emit one character when Alt is released;
  focus cancellation must discard an unfinished accumulator.
- Upstream [ReactOS Clipboard Viewer file reader/writer](https://raw.githubusercontent.com/reactos/reactos/master/base/applications/clipbrd/fileutils.c)
  documents interoperable CLP format selection. The 0xC350 encoding here
  is written independently: a four-byte header followed by 89-byte format
  entries (WORD ID, DWORD size, DWORD offset, 79-byte ANSI name).

## Runtime contract

### G5b completion contract (2026-10-24)

Research: Microsoft's [Q67675, Access to the Windows Clipboard by
MS-DOS-Based App](https://jeffpar.github.io/kbarchive/kb/067/Q67675/)
documents the enhanced-mode WINOLDAP interface, also indexed in
[RBIL, Windows multiplex functions](https://fd.lod.bz/rbil/interrup/windows/index.html)
and the [mirrored original WINOLDAP register tables](https://wiki.nox-rhea.org/back2root/ibm-pc-ms-dos/interrupts/old/ms_interrupt_list-22-30).
This is the Windows 9x V86 session interface, independent of NTVDM.
AX=1700h identifies support (AL major, AH minor); 1701h opens, 1702h
empties, 1703h copies SI:CX bytes from ES:BX in format DX, 1704h returns
the size in DX:AX, 1705h copies into ES:BX, 1708h closes, and 1709h
returns available bounded transfer space in DX:AX. Boolean calls return
AX=0 on failure and nonzero on success. Only CF_TEXT/CF_OEMTEXT are
required here; all other formats fail without altering the store.

The VM has one transient request slot, not a clipboard. A VM interrupt
publishes a serialised request, wakes WAIT_PRESENT with EVENT_CLIPBOARD,
and waits on a completion gate for at most two seconds. The owner-only
CLIP_REQUEST/CLIP_COMPLETE operations copy a bounded 64 KiB transfer;
serial and VM generation reject late completions. No guest pointer reaches
the desktop. Failure, timeout and owner death release transfer memory.
DPMI 0300h and default INT 2Fh reflection use the same real-mode buffer
semantics and the existing host return stub. The DOS client executes each
operation against the existing desktop RPC store, retaining its exclusive
open across guest calls; no polling copy or file mirror is introduced.

Microsoft [Standard Clipboard Formats](https://learn.microsoft.com/en-us/windows/win32/dataxchg/standard-clipboard-formats),
[Clipboard Operations](https://learn.microsoft.com/en-us/windows/win32/dataxchg/clipboard-operations)
and [Using the Clipboard](https://learn.microsoft.com/en-us/windows/win32/dataxchg/using-the-clipboard)
require format-specific handle destruction and owner-display messages.
GDI handles are serialized as DIB, LOGPALETTE, metafile bits with the
METAFILEPICT mapping/extents, or enhanced-metafile bits. The receiving
process creates its own handles; rendered bytes survive owner exit.
EmptyClipboard destroys system-owned local handles and the stored bytes;
unrendered promises and owner-display state disappear on owner exit.
Delayed CF_BITMAP retains its advertised format while rendering a DIB.
Native producers receive RENDER/RENDERALL/DESTROY callbacks; normal window
close renders promises before sending CLOSE while its channel remains live,
with rendered
PUT allowed while the requester owns the open lock. Registered names are
atoms and compare as the registry's names do (fx-regcase: one UTF-16 unit at a
time after the Windows XP uppercase table, `sdk/libreg/upcase.h`).

Full-screen DOS Print Screen publishes the visible BIOS text page as
CF_OEMTEXT; graphics modes leave the clipboard unchanged (Amendment 1's
Windows 98 rule). The input path only queues the request: the VM worker
captures text after synchronising the VGA aperture, and its DOS client
publishes through the ordinary store. QuickEdit and Exclusive mode are
saved per program (interactive shell has its own key) through a shared
settings API for G17. Exclusive mode gives mouse input to the DOS program and suppresses automatic
QuickEdit selection; it does not disable the programmatic clipboard.
The Resource Kit Chapter 25, table 25.2 (`wrkc25_3.htm`), distinguishes
Exclusive mode, fast paste and the Alt+Print Screen application shortcut.

`apps/libdeskui/clipstore.c` implements the one RAM store, instantiated by
`apps/desktop/clipboard.c` in the desktop. The desktop's own folder worker
uses the same store; a recursive mutex serializes worker and UI access.
Clipboard data survive a producer's exit once rendered, but not a desktop
restart. Runtime native text and file paths no longer use `text.clip` or
`files.clip`. Their old VFS providers remain only in host-test builds.

The store holds at most 32 formats and 16 MiB of data. Each GET returns an
independent copy. Incoming surfaces are copied before the producer may
reuse them; outgoing surfaces are fresh, and the existing kernel channel
attachment path grants the receiver read-only access. Rejected PUTs do
not change the store. EmptyClipboard remains a separate destructive
operation, matching Windows; an allocation failure after EmptyClipboard
can therefore leave an empty or partially published clipboard.

One opener excludes all other native, DOS-window and Win32 clients.
QUERY, registration and watching need no open lock; EMPTY and ordinary PUT
require the opener; rendered PUT requires the existing owner. CLOSE adds
an input locale when missing and publishes CHANGED. A disconnected owner
loses unrendered promises; rendered bytes remain. RELEASE handles the
owner window disappearing while other windows in its process remain.
The sequence is global, including synthesized locale placement.

Protocol IDs preserve main's fx-19 messages 42–48 and G3 messages 49–51.
G5 uses native 52/53 (request/event), DOS-window command 54, and v3 80/81
with window and generation zero. Operations are QUERY, EMPTY, PUT, CLOSE,
GET, WATCH, REGISTER, NAME, OPEN and RELEASE. G5b appends DISPLAY and
DISPLAY_REPLY plus DISPLAY_EVENT for bounded owner-display viewer messages. Payloads are explicitly
encoded bytes, not C-structure layouts. Data use bounded XRGB8888
surfaces; `desk_clip_dims` computes their geometry.

A delayed GET sends RENDER to the owner and has a deadline (two seconds until fx-explorerperf round 5, now 30 s).
fx-explorerperf round 4 (lead decision: a reader of a delayed format waits for its owner, as GetClipboardData with
WM_RENDERFORMAT and IDataObject::GetData do): an owner that renders asynchronously answers RENDER with a PUT flagged
`DESK_CLIP_RENDERING` (no bytes, no OPEN). Its GETs then wait with no deadline; the desktop tells each reader once with
the event `DESK_CLIP_WAIT` (the GET's serial), on which the reader's runtime lifts its own 3 s reply limit (libdeskui,
Win32 USER, the DOS window, NetSurf). The RENDERED data answers them; a zero-byte RENDERED answer to such a format
declines it (the format is removed: -ENOENT); the owner's end drops it (-ENOENT). Files' promised CF_HDROP (a copy out
of a compressed folder) is the user; see `docs/design/files-explorer-performance.md`, round 4.
fx-explorerperf round 5 (lead decision 2: follow Windows): the deadline of an owner that does not answer RENDER is
Windows' 30 s ("Thirty seconds is the longest the clipboard manager will wait for the clipboard data to be rendered",
Raymond Chen, The Old New Thing, 2022-06-09): `DESK_CLIP_RENDER_NS`, no longer two seconds. Requesters keep a 3 s
reply limit (`DESK_CLIP_REPLY_NS`) for what the desktop answers at once and wait `DESK_CLIP_GET_REPLY_NS` (33 s) for a
GET or DISPLAY. A runtime whose owner returns without rendering declines at once with a zero-byte RENDERED PUT
(libdeskui `du_clip_event` after the producer; Win32 USER after WM_RENDERFORMAT without SetClipboardData), as
GetClipboardData returns NULL then; a declined format is removed (Windows keeps it listed and asks again on the next
GetClipboardData). A native program blocked in a clipboard call answers the messages sent to it meanwhile (a RENDER
through its producer, PING, DESTROY), as a thread blocked in SendMessage does, and queues posted ones up to Windows'
10,000 per queue (PostMessage), coalescing pointer motion; beyond that a message is dropped, never failing the call.
Text conversion can request the promised source first, then a promised
CF_LOCALE, within that same deadline; conversion never reads an unrendered
locale block. Native self-reads render their promised text/bitmap source
and locale before entering the synchronous GET.
Shell Run and rename edits use an asynchronous local GET: the same opener
remains reserved until rendering completes, fails, or reaches its deadline.
The event loop requests the source and, when required, CF_LOCALE. A paste
snapshot binds completion to the unchanged control, text and selection;
new editing input, activation changes and control closure cancel it. Failed
reads preserve the selection and Undo; a successful empty string still
replaces the selection. Edit menus use format availability
rather than reading delayed data. See [review validation](../validation/fx-revfix-w98.md).

Replies remain in a per-client slot when the outgoing channel is full;
a client may have one outstanding clipboard request, with owner rendering
PUT/QUERY/NAME/REGISTER allowed while that owner waits on its own delayed GET. Clients wait for
matching serials and retain unrelated UI packets. Native RPC waits retain up to 1024 deferred UI messages and do not
re-enter application callbacks. Menu availability uses change-notification
caching; an actual Paste queries the current sequence before using cached
text, so a delayed notification cannot make Paste use an older copy. The desktop retries replies without
retaining a surface descriptor after a send attempt.

## Clients and formats

- Native text fields and accessories use UTF-16 CF_UNICODETEXT with CRLF
  through their desktop connection. The toolkit exposes UTF-8/LF to apps.
  Non-BMP characters round-trip. ANSI/OEM synthesis uses CF_LOCALE and the
  pinned Wine 10.0 NLS mappings for 30 SBCS/DBCS pages, including CP932/936/949/950
  and CP1250–1258. Native and Win32 clients use the same store converter,
  including delayed locale rendering. Missing locale uses the desktop's
  current input locale (currently US or Italian); explicitly published bytes
  are preserved. An unknown LCID uses the desktop's current ANSI/OEM pages.
  Canonical reverse mappings include the Windows best-fit mappings, with `?` for unrepresentable characters and one
  replacement per supplementary pair; this does not change the Win32
  process ACP or add an IME. Output, including its terminator, must fit the
  existing clipboard item quota. See [fx-bc w32a validation](../validation/fx-bc-w32a.md).
- Files and desktop icons publish wide CF_HDROP with Windows drive paths
  and Preferred DropEffect (2 for move, 5 for copy/link). ANSI HDROP is
  accepted as CP1252. A complete move consumes the clipboard only if its
  saved sequence still matches atomically (EMPTY carries the expected
  sequence). The saved sequence comes from CLOSE while publishing, rather
  than a query after releasing the lock. Native Files reads the clipboard on its UI
  thread, outside the background directory scanner. Copy/Paste errors are
  presented through existing dialogs.
- Paint publishes a bottom-up 24-bit DIB and reads a shared DIB, mapping
  received colours into its palette. Paint/Viewer decode 1/4/8-bit indexed,
  16/24/32-bit RGB, contiguous RGB bitfields, and top-down images within
  their existing image bounds. Unsupported compression is refused.
- USER32 uses the v3 store for data, ownership, format enumeration,
  availability and sequence. w32srv retains only the Win32 thread lock,
  viewer chain and atom namespace for this path; its retired data operations
  return ERROR_CALL_NOT_IMPLEMENTED, so they cannot create a second store.
  Registered formats map by
  name between the Unicode-aware atom and desktop tables. Global data blocks
  do not consume USER's unchanged 4 MiB metadata allowance. CF_BITMAP
  retains its format ID, carries DIB bytes, and is recreated through GDI.
  Palette, metafile-picture and enhanced-metafile objects (including display
  variants) are serialized and reconstructed per process. Returned handles
  remain valid after CloseClipboard until replacement or process exit.
  WM_RENDERFORMAT, WM_RENDERALLFORMATS and WM_DESTROYCLIPBOARD use the
  owner window. Private-format allocation remains the owner's responsibility.
- DOS windows expose Mark, Copy, Paste and a QuickEdit toggle in their
  window menu. Mark pauses the VM at its existing checkpoints. Text Copy
  reads the visible BIOS text page, trims row-end blanks and publishes
  Unicode converted with the guest's selected OEM page. Graphics Copy
  publishes the selected pixels as DIB. Enter copies; Esc resumes. Toolbar,
  menu and QuickEdit use one paste queue with strict Unicode-to-CP437/850
  conversion, fast-paste pacing, suspension and cancellation. It retries
  queue pressure, folds CRLF into one Enter, and uses Alt+numpad for
  characters without a US key. Unsupported pages and unrepresentable text
  are reported before any input. The guest NLS/CDS binding supplies page
  metadata; the current unified guest is CP437. No keyboard-layout guess
  is used. See [session validation](../validation/fx-os-session.md). This is a
  window bridge. The G5b programmatic multiplex path is the request/completion
  interface above, using the same store and text conversions.
- Print Screen and Alt+Print Screen/SysRq capture the composed desktop or
  clipped active window frame as DIB, without a separate display grant.
- `/Programs/clipbrd`, under Accessories > System Tools, shows text, DIBs
  and file lists, lists format names/sizes, subscribes to changes, deletes
  the clipboard, and opens/saves byte formats as Windows 3.1/9x CLP files.
  Export keeps synthesized text as Unicode and bitmaps as DIB. Imports
  validate directory bounds, overlap, duplicates, aggregate size and text
  terminators before replacing data. CLP names must fit 78 ASCII bytes;
  other registered names are refused rather than truncated.
- fx-clipview (AX-10): the Display menu checks the selected format and greys
  out formats the viewer cannot show (only text, Unicode text, bitmap/DIB,
  metafile, enhanced metafile, file lists and owner-display are enabled); Edit
  > Delete asks "Do you want to clear the contents of the Clipboard?" with
  Yes/No before emptying. Metafile and enhanced-metafile entries are checked
  (EMR_HEADER signature, METAFILEPICT prefix) and summarised; record playback is
  not implemented. Sources: Windows 98 Resource Kit chapter 25 (Clipboard
  Viewer, as cited above; `build/rskt/` is absent in this worktree, so the
  Display/Delete behaviour follows the cited Microsoft documentation and the
  ReactOS clipbrd reference listed above), and the `.CLP` layout already
  recorded in this note.

## G5b qualification and remaining work

- G5b adds host coverage for register results, V86 guest buffers, DPMI return
  frames, owner isolation, request serials/deadlines, text-mode full-screen
  capture, graphics no-op, native producer callbacks, Unicode registration,
  GDI object reconstruction/lifetimes and owner-display viewer messages.
- Kernel transfers use two temporary 64 KiB PMM allocations at peak (VM
  request and native marshalling); kheap's 2040-byte limit forbids using
  kmalloc for them. Allocation failure returns API failure, not a VM fault.
  Existing DOS memory/admission limits are unchanged.
- Owner-display messages marshal viewer parameters, rectangles and names.
  WM_PAINTCLIPBOARD gives the owner a local HGLOBAL PAINTSTRUCT and local
  GDI DC backed by a bounded bitmap, then returns a DIB for the viewer's DC.
  Handles do not cross process boundaries. The desktop authenticates the
  answering owner and assigns a distinct request nonce, preventing late
  replies from matching a reused client slot.
- Registered names remain bounded to 127 UTF-8 bytes. Case comparison is
  the registry's (fx-regcase, `sdk/libreg/upcase.h`), without normalization. ANSI/OEM
  families beyond 1252/437/850 and RLE DIB decoding remain outside G5b.
- DOS selection and full-screen text capture use BIOS geometry, rather than
  arbitrary custom CRTC text layouts. G17 supplies the DOS toolbar and
  persisted property pages; G5b's shared settings API persists QuickEdit and
  Exclusive mouse preferences. Complete exclusive pointer-capture UX remains
  in G17's implementation scope.
- CLP export retains supported byte formats and DIB; exporting GDI
  metafile/palette handles or owner-display callbacks is not added here.
  OLE IDataObject operations and exclusive Win32 framebuffer screenshots
  remain outside this work. Full-screen DOS text publication and graphics
  no-op are covered.
- Host evidence and sandbox limitations are recorded in
  `build/codex/g5b-report.md`. Guest/hardware integration and lead cross-review
  remain required. No QEMU, systemd scope or image build was run.

## fx-keys2: text context menus and exclusive capture

Research checked before implementation (2026-10-29): Microsoft
[WM_CONTEXTMENU](https://learn.microsoft.com/en-us/windows/win32/menurc/wm-contextmenu)
specifies Shift+F10 and Application-key release, keyboard coordinates (-1,-1),
and forwarding unhandled child requests to the parent.
[Virtual-Key Codes](https://learn.microsoft.com/en-us/windows/win32/inputdev/virtual-key-codes)
assigns VK_APPS=0x5D; the existing E0 5D layout mapping already supplies it.
[About Edit Controls](https://learn.microsoft.com/en-us/windows/win32/controls/about-edit-controls)
documents edit selection, read-only/password restrictions and the existing
WM_CUT/COPY/PASTE/CLEAR/UNDO operations. Both native editors and Win32 EDIT
reuse their editing operations for Undo, Cut, Copy, Paste, Delete and Select All.
Keyboard menus use the caret; right clicks preserve the selection.

Microsoft [SetCooperativeLevel](https://learn.microsoft.com/en-us/previous-versions/ms785063(v=vs.85))
assigns the whole primary to an exclusive application; GDI need not describe it.
[FlipToGDISurface](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-fliptogdisurface)
distinguishes the GDI surface from the currently visible surface. These sources
do not promise automatic Print Screen capture in every historical driver.
The directive explicitly requires it here: capture the completed visible primary
for both Print Screen chords, without switching to GDI or copying every present.
The existing DirectDraw and OpenGL presenters both write the visible framebuffer.
A desktop-authorized, token/generation-checked one-shot readback must therefore
use that common presenter and publish through the existing CF_DIB store.

The reused Wine 10.0 [comctl32 EDIT source](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/comctl32/edit.c)
already handles WM_CONTEXTMENU and falls back to DefWindowProcW for the
Application-key release and system F10. It loads `EDITMENU` from USER32,
then selects commands by fixed positions 0/2/3/4/5/7 and dispatches the
standard edit message IDs. The original USER32 build previously supplied
only version resources. `sdk/win32/user32/editmenu.rc` now supplies the
English menu, including its two separator slots, without changing Wine.
The host dialog fixture compiles this same resource and checks its positions
and command IDs. Native USER EDIT uses the same six operations through its
existing editor state. No third-party code was added or copied.

Implementation: `W32_DISPLAY_CAPTURE=6` reuses the existing 80-byte record.
Only the current desktop display owner may capture the exact live holder,
token and framebuffer generation. Address zero queries packed XRGB8888
output dimensions; otherwise count is the writable destination capacity.
The request pins the destination and allocates temporary physical snapshot
pages outside display locks. Under the lease/presenter locks it reads one
completed visible primary, stripping row padding. Native 3D scanout has
already idled its engine before frame completion; 2D acceleration is drained
before CPU readback. RGB565/native-mask conversion and the user copy run
after both locks are released. Both chords publish that frame through the
existing DIB encoder and desktop clipboard store. No screenshot allocation
or copy occurs on ordinary presents. Temporary pages are freed on success,
fault, allocation failure and cancellation; no new panic path is introduced.

An in-flight or not-yet-presented frame returns EAGAIN. The desktop retries
from clipboard ticks for at most one second, canceling on token change or
lease return; it never captures a partially uploaded frame. Auto-repeat and
key release do not capture again. This avoids waiting in the render path;
the one native framebuffer read still serializes briefly with presentation.
Hardware latency and completion under sustained rendering require the lead's
runtime validation. Contiguous snapshot allocation can return ENOMEM under
fragmentation; the clipboard is preserved in that case. No memory limit or
build variant changed.

Native applications that already provide an edit context menu keep that menu;
unhandled context requests receive the toolkit's six-command default. The
keyboard request carries caret coordinates to both paths. Modal input fields
route popup commands through the dialog controller, and the popup paints above
the dialog. Capture retry contributes a 10 ms deadline to the desktop's event
wait only while a capture is pending; idle desktops acquire no periodic work.

## Native diagram and palette previews (fx-os-metaview)

The earlier summary-only and CLP metafile/palette limitations above are
superseded for the bounded subset in [native-metafile.md](native-metafile.md).
Clipboard Viewer renders serialized WMF and EMF with the same player WordPad
uses, enables CF_PALETTE and displays its ordered colour swatches. Unsupported,
damaged and oversized pictures have an explanatory message and no partial
preview. Native CLP export/import now retains the serialized metafile and
palette payloads verbatim; it does not save process-local GDI handles.

Host tests publish the diagrams through real Win32 SetClipboardData, compare
native playback against independent expected pixels, exercise the WordPad
picture adapter and real application paste/print paths, and verify unchanged
WMF/EMF bytes through RTF and CLP round trips. Guest and Windows CLP file
interoperability qualification remain lead work.
