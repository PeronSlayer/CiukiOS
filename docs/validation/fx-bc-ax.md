# fx-bc ax: Accessories

## Round 5 research and decisions (2026-11-06)

`date -Iseconds` was checked before this addition. Earlier rounds are retained.
The Windows 98 Resource Kit's RK-mobile (`wrkc19_10.htm`, paragraphs on
application reconciliation and docking) requires a registered application
handler when both documents change. The native model now gives the COM worker
private input copies and an unpublished result. It rechecks both live content
fingerprints before publishing; errors, cancellation and partial COM success
cannot publish the worker's output. Folder member conflicts use the same path.
The existing safe replacement/recovery machinery remains the publisher.

Primary interface contracts:
[Reconcile](https://learn.microsoft.com/en-us/windows/win32/api/reconcil/nf-reconcil-ireconcilableobject-reconcile),
[progress](https://learn.microsoft.com/en-us/windows/win32/api/reconcil/nf-reconcil-ireconcileinitiator-setprogressfeedback),
[abort object](https://learn.microsoft.com/en-us/previous-versions/bb761345(v=vs.85)).
The worker loads an in-process reconciler, uses IPersistFile or IPersistStorage,
passes a file moniker for the other input, accepts only complete S_OK with a
valid output index and saves a new result. It does not authorize a reconciler
to overwrite live originals. Original installed reconcilers and their SDK
binary interface remain a lead interoperability gate.

WSH continues to use the real pinned Wine 10.0 engines, host and Automation
implementation. [Upstream shell source](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/wshom.ocx/shell.c)
was compared with the tree. This round supplies process-environment enumeration,
SpecialFolders names/indices/count/enumeration, shortcut property retrieval,
loading and relative paths, and the WshNetwork adapters to installed MPR and
print providers. Missing optional network providers return their real errors.
The engine/COM/interface/type-library defaults are derived from the DLLs'
embedded WINE_REGISTRY resources, using a closed parser. New hives receive
these defaults; saved user changes and deletions remain authoritative.
The source generator, resource equality check, binary hashes, import gate and
nonoverlapping builtin ranges protect deployment consistency. Hosts are placed
at the Windows 98 paths, with `.js`/`.vbs` Open/Open2/Edit associations shared by
native Files and Win32 ShellExecute. Runtime qualification remains distinct
from those build/deployment checks.

WordPad's native Create from File callback now has an actual COM worker:
[OleCreateFromFile](https://learn.microsoft.com/en-us/windows/win32/api/ole2/nf-ole2-olecreatefromfile)
creates the embedded object in private structured storage; IPersistStorage
saves it and
[OleConvertIStorageToOLESTREAM](https://learn.microsoft.com/en-us/windows/win32/api/ole2/nf-ole2-oleconvertistoragetoolestream)
supplies the OLE1 interchange representation retained in RTF `objdata`.
[IViewObject::Draw](https://learn.microsoft.com/en-us/windows/win32/api/oleidl/nf-oleidl-iviewobject-draw)
records the presentation with both object and metafile bounds. The simpler
OleDraw helper is deliberately not used: Microsoft excludes metafile DCs from
its contract. The native side validates the OLE class/header and EMF frame,
retains both byte streams, and inserts them through existing undo/RTF logic.
Cancellation, Close and reentrant input cannot publish an object mid-operation.
The new native dialog frame was reviewed through the actual toolkit. Existing
picture-only hosts retain their frame. Linked-object update/activation and a
registered Create New class list remain separate implementation work.

The native PE bridge follows the existing kernel spawn convention: an argc-2
request carries a complete quoted Windows command line. Native argument
vectors with several entries would otherwise lose their PE command line in
the current personality loader. The bridge converts native/removable paths,
pumps cancellation, uses a monotonic deadline, terminates its own child and
reaps it. The host fixture exercises the production implementation with real
child processes, including missing workers and cancellation.

Shared metafile playback now implements the sixteen
[binary raster operations](https://learn.microsoft.com/en-us/windows/win32/gdi/binary-raster-operations),
[ternary DIB operations](https://learn.microsoft.com/en-us/windows/win32/gdi/ternary-raster-operations),
source-independent WMF PatBlt, cosmetic dash styles and rounded rectangles.
RLE4/RLE8 DIBs reach the shared decoder rather than an obsolete compression
rejection. Independent pixel expectations cover the new raster and shape
paths; they caught and corrected painting into transparent dash gaps.
Unknown/unsupported records still fail explicitly and preserve source bytes.

Research started 2026-11-05 (date checked before writing). Scope is the
directive's AX-1/2/3/6/8/9/10/12/14/17 inventory rows. The directive calls this
lane Accessibility, but these identifiers belong to Accessories; AC-* is a
different inventory section. No guest or image evidence is claimed here.

## Primary sources and implementation decisions

- **RK-comp**, Windows 98 Resource Kit appendix D, `[OptionalComponents]`,
  `wrkappd_3.htm` in the owner's read-only extraction: Briefcase, Imaging,
  Paint, Windows Scripting Host, WordPad and HyperTerminal are separate
  components. Existing native applications are reused.
- **RK-mobile**, chapter 19, “Using Briefcase to Synchronize Files”,
  `wrkc19_10.htm`, especially “Updating Files with Briefcase”: maintain file
  relationships, report status, update one/all, split relationships, replace
  an unchanged copy with its changed partner, and resolve simultaneous edits
  through a reconciler. A native Briefcase must keep a persisted baseline;
  timestamps alone cannot distinguish same-timestamp edits. Conflicts require
  an explicit choice and unavailable originals must never imply deletion.
  Native relationship storage is a CiukiOS format, not Microsoft's database.
- **RK-print**, chapter 11, “Imaging Support in Windows 98”,
  `wrkc11_2.htm`: acquisition is Select Source plus Acquire/Scan through
  TWAIN, with an actual data source and device driver. Opening an image file
  is not scanner support. [TWAIN Working Group](https://twain.org/specification/)
  is the acquisition interface authority.
- [Microsoft, Using COM Objects in Windows Script Host](https://learn.microsoft.com/en-us/windows/win32/com/using-com-objects-in-windows-script-host):
  WScript and CScript host JScript and VBScript ActiveX engines and COM
  objects. Lua or translating a few statement patterns is not WSH parity.
- [Microsoft, Word binary format](https://learn.microsoft.com/en-us/openspecs/office_file_formats/ms-doc/ccd7b486-7881-484c-a137-51170af7cc22):
  the modern MS-DOC specification covers Word 97–2003. It must not be used
  to label a Word 6 writer without a corresponding old-format specification.
- [ITU-T V.250](https://www.itu.int/rec/T-REC-V.250): serial asynchronous
  automatic dialling and control is a modem protocol, separate from a direct
  COM session and from transfer protocol framing.
- [Microsoft modem initialization](https://learn.microsoft.com/en-us/previous-versions/windows/hardware/modem/ff541624(v=vs.85))
  and [US Robotics AT commands](https://ads.usr.com/support/3cxm756/3cxm756-ug/ATCOMS.HTM):
  disable echo, request verbose results, monitor DTR and use carrier detect;
  `DT` dials, `A` answers, and `&D2` makes DTR loss hang up. The native
  COM-backed dialler will use these commands, bounded response lines, a
  timeout and an explicit disconnect. It is not a TAPI or Windows INF modem
  installer. Phone strings must not inject arbitrary modem commands.
- [Microsoft, PAUSE](https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/pause):
  batch execution waits for a key. The baseline already has a foreground
  PAUSE and interactive native-child input; both need fresh host evidence.
- [Microsoft, Text Object Model RTF paragraph controls](https://learn.microsoft.com/en-us/windows/win32/controls/about-text-object-model):
  `\\tx` places a tab in twips; `\\tqc`, `\\tqr` and `\\tqdec` select
  centered, right and decimal alignment. WordPad's baseline retained only
  positions. Alignment must travel with a tab through the model, RTF,
  layout, hit testing, print layout and the ruler, rather than only changing
  a dialog label. Default tabs remain left aligned every half inch.
- [Microsoft, decimal tab separators](https://support.microsoft.com/en-gb/word/use-decimal-tabs-to-line-up-numbers-with-decimal-points):
  the decimal symbol follows regional settings. The native renderer uses
  `localeconv()->decimal_point`, so a grouping comma in `1,000.5` does not
  take the place of a decimal period in the C/English locale.

## Initial evidence (before rounds 2–5)

**This lane is not complete.** AX-1's stale font gap is resolved by existing
code and fresh tests. This change implements a native Briefcase, WordPad tab
alignment and COM-backed modem calls. The acquisition, scripting and OLE
subsystems remain missing. Exact commands and results are in
`build/codex/fx-bc-ax-report.md`, with logs under
`build/codex/fx-bc-ax-tests/`. Runtime qualification belongs to the lead.

### Briefcase

`apps/accessories/briefcase.c` uses the existing Files VFS and SHA-256 code.
Its version-1 catalogue stores names, original paths and the last common
content fingerprint, with a checksum over the complete catalogue. Files are
hashed in 32 KiB chunks; a 256-file set is bounded in memory. The native
adapter rejects symbolic links and validates existing path components.
Read, write, sync, close and rename failures return errors; no new panic path
is introduced. A sibling stage is synced and closed, source and destination
contents are checked again, and replacement uses a recoverable backup.

A catalogue lock and fingerprint refuse concurrent/stale writers. A crash
can leave `.ciuki-briefcase.lock` or `.bc-backup-*` files; automatic recovery
is not implemented. A catalogue failure after file publication retains the
old baseline and both files; retry recognizes equal copies and re-baselines
them. A failed Add can retain an untracked copy rather than remove user data.
Arbitrary writers of an original file do not participate in the Briefcase
lock; content rechecks detect changes during the copy, not a write after the
final recheck. This is not a cross-filesystem atomic transaction.

The toolkit window has file, status and original-location columns, folder
creation/opening, file addition/drop, individual/all updates, explicit
conflict resolution with Cancel as default, original location and Split.
The catalogue is a CiukiOS format. Directory sets, application-specific OLE
reconcilers, docking notifications and automatic recovery remain open.

The fixture covers both update directions, same-length/same-timestamp edits,
conflict cancellation and both choices, missing originals/copies, short and
zero writes, sync failure, failed rename rollback, changing sources, stale
windows, locks, persistence, nested Briefcase rejection, symlinks, checksum
and recomputed-checksum malformed records. It reaches its final functional
PASS and reviewed frame hashes; LeakSanitizer then fails to inspect threads
under the sandbox. The command exits 1 and is **not** a green host gate.

### WordPad

Each private paragraph record now pairs tab positions with alignment. Model
copy/style/undo operations preserve it; RTF and Word import retain it. The
Tabs dialog, ruler marker drawing and drag/sort operations preserve that
pairing. The same field measurement places layout and drawable pieces,
including caret/hit testing and the existing print layout. Decimal alignment
uses the locale decimal symbol, rather than mistaking a grouping comma for
a decimal point. Font/style runs within a field are measured separately.
The model and application tests cover RTF round trips, tab positions, caret
and hit testing, grouped numbers, sorting, dialog persistence and invalid
suffixes. The original nine-test suite passed; focused final reruns are
listed in the report.

### Existing implementation corrections

- CiukNote's real-font backend passes its six-test suite: AX-1's one-face
  limitation was stale.
- Viewer exports exact rotated PNG/BMP and configurable JPEG; the native
  Viewer fixture passes. Annotations, multipage thumbnails and scanning
  remain absent.
- Serial profiles, CTS/RTS and bell exist. This change adds Call > Dial and
  Answer Call, a validated phone number, echo-off/verbose/DTR/carrier setup,
  bounded fragmented response parsing, call timeout, busy/error handling,
  DCD loss and DTR hang-up. Transfers and typing cannot inject data during
  the handshake; data after CONNECT is not parsed as result text. Kernel
  `drivers/com.c:com_close` writes MCR zero, keeping DTR low after close.
  Native v2 `.cserial` files preserve phone numbers; v1 direct-COM profiles
  remain accepted. Catalogue association opens saved connections from Files.
  The serial fixture passes, including a scripted modem and reviewed UI
  frames. This is not TAPI/Unimodem INF support or HyperTerminal `.ht`
  interchange. Batch transfers and independent modem/peer qualification remain.
- Paint RGB and native Terminal interactive/PAUSE fixtures reach functional
  PASS, but their leak-enabled gates fail at sandbox LSan shutdown.
  The two-test Paint application/provenance suite passes, including tools,
  selection, transforms, brush footprints, settings and cross-client DIBs.
- [Standard Clipboard Formats](https://learn.microsoft.com/en-us/windows/win32/dataxchg/standard-clipboard-formats)
  distinguishes DIB, metafile, enhanced metafile and palette data;
  [METAFILEPICT](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-metafilepict)
  includes mapping mode and extents. The current Clipboard Viewer already
  calls the bounded metafile renderer and palette preview. Its fresh test
  reaches pixel/CLP/owner-display/Delete PASS, then fails at LSan shutdown.
  It is not merely a header summary and is not a green host gate here.

### Required integration decisions

The directive does not define a native scanner data-source/device contract,
native-to-Win32 OLE object activation/linking contract, or WScript/CScript
engine/COM integration contract. These need the lead's written interfaces
and acceptance criteria. DOS/Win32 RUN also needs argument, environment,
stdin/stdout, exit and cancellation semantics across the session boundary;
the existing one-file desktop launch callback does not provide them.
Windows hive interchange remains XF-5. AX-9 media and AX-10 clipboard overlap
the mm/pr lanes and must be reconciled by the lead after integration.

### Lead runtime checks

After the required sanitizer reruns and canonical build, exercise Briefcase
in a writable temporary directory on the canonical image: original edit,
portable edit, both-edit conflict/cancel/each choice, Update All with a
conflict, disconnected removable original, reopen, Split and a failed write.
Verify the Start menu, drag/drop, keyboard navigation and original-location
display. In WordPad, import a mixed-run RTF/Word document with left, center,
right and decimal tabs, drag a non-left ruler marker, save/reopen, switch
regional decimal symbols and compare Print Preview to the printed layout.
On a modem-owned COM port, check initialization, dial/answer, busy/no dial
tone, user hang-up, carrier loss and reopening a saved connection. Confirm
DTR timing and the selected device's accepted initialization/flow settings.
These are requested checks, not results. No QEMU or image build was run here.

## Round 2 implementation and decisions (2026-11-06)

Date checked with `date -Iseconds` before this record. This section supersedes
the round-1 implementation limits where explicitly resolved below; the earlier
measurements and limitations remain as history. **The lane is still incomplete.**
No image, QEMU, physical-device, Microsoft application or scanner result is
implied by the host evidence.

The owner's round-2 instruction removes the wait for lead decisions. The rules
used here are Windows 98's documented ones: real ActiveScript engines and COM
for WSH, an actual TWAIN data source/device for acquisition, and full child
argument/environment/stream/lifecycle handling for a cross-personality RUN.
Those paths remain implementation deficits, not unanswered permission or
interface questions. No substitute script-pattern interpreter or file-open
operation is represented as completing them.

Additional primary sources checked online:

- [Aldus TIFF 6.0, preserved by ITU](https://www.itu.int/itudoc/itu-t/com16/tiff-fx/docs/tiff6.pdf),
  sections 2–9 and 12–14: IFD chains, typed inline/offset values, strip arrays,
  sample/photometric metadata, PackBits, LZW early code-width changes and
  horizontal differencing. Unsupported colour spaces/compressions/layouts return
  errors; this implementation does not claim all TIFF 6.0 baseline requirements
  (in particular Modified Huffman), CCITT fax, tiled TIFF or BigTIFF support.
- [Microsoft OfficeArtMetafileHeader](https://learn.microsoft.com/en-us/openspecs/office_file_formats/ms-odraw/ffdcc2b8-98fd-46b2-921e-6bb6693d05e5):
  use the declared stored and expanded lengths, RFC1950 compression and filter
  value. The Word importer bounds inflation and verifies Adler-32 before
  retaining the metafile.
- [Microsoft Prm0](https://learn.microsoft.com/en-us/openspecs/office_file_formats/ms-doc/35226a0b-9038-4427-83c2-3830a8554267):
  map simple Word 97 piece modifiers to their documented sprm, then apply the
  supported native character/paragraph properties. Word 6 uses its own opcode
  representation.
- [Microsoft MS-CFB](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cfb/):
  native Word export uses a compound file with a WordDocument stream, regular
  sectors, directory, FAT and DIFAT. The old Word 6/Write layouts already cited
  in `docs/design/wordpad.md` and the existing independently generated fixtures
  were checked against the new serializers. The archived old specifications
  were unavailable through the web reader during this round; their earlier
  documented research is not presented as a new successful web fetch.
- [Kermit Project packet reference](https://www.kermitproject.org/kpackets.html)
  and [Kermit Protocol Manual, section 6.1](https://www.kermitproject.org/protocol/kproto.pdf):
  batch files share a session; negotiated eighth-bit and repeat prefixes precede
  control quoting. The fixture includes a manually formed receive vector,
  independent of the production sender, for their order and literal quoting.
- RK-mobile `wrkc19_10.htm`, reread in the supplied read-only Resource Kit:
  updating files, folder relationships, simultaneous-edit reconciler and dock
  behaviour. RK-print `wrkc11_2.htm`, reread there: Select Source and Acquire
  communicate with a real data source. The [TWAIN DSM source](https://github.com/twain/twain-dsm)
  confirms that source discovery/driver execution is separate from opening an
  image. No scanner backend was completed in this round.

### Delivered changes

**Briefcase.** Directory fingerprints include sorted member names/types and
content, retaining empty directories and detecting additions/removals and edits.
A complete staged tree is fingerprinted, the source/destination are rechecked,
and publication retains the prior tree as a recoverable backup. Add Folder and
directory drops use this same model. A unique backup is restored when its target
is missing, including a catalogue interrupted during replacement. Lock files
record the owner PID; only a provably dead owner (`ESRCH`) can be reclaimed.
Live, empty, malformed and inaccessible locks remain protected. The portable
catalogue still opens when an original device is unavailable. Polling reconnects
previously unavailable originals and updates automatic cases, retaining conflicts.

Directory reconciliation currently treats each directory relationship as one
whole tree: independent edits on different sides still require choosing a whole
version. It does not yet have Windows 98's per-member merge, OLE reconcilers or
actual docking notification. Ambiguous backups and unverifiable locks are kept;
a crash while holding the separate recovery guard can still require inspection.
These are remaining implementation limits, not completed crash-transaction or
per-file parity claims. The original v1 catalogue remains compatible.

**WordPad.** Explicit `.doc` and `.wri` Save As names use the new native exporters.
They preserve the compatible text/style/paragraph/tab model and refuse features
that cannot be represented before publishing any output. Pictures/OLE export,
unsupported colours/sizes and unrepresentable code-page text remain limits;
RTF preserves the richer document. Native import also handles supported simple
piece modifiers and raw/compressed OfficeArt metafile BLIPs, checking output
bounds and zlib Adler-32. PICT storage is retained without a PICT renderer.
The application, model, print-layout and rich-clipboard regressions remain green.

**Serial Terminal.** YMODEM, ZMODEM and Kermit support multiple files in one
session, including empty members. The native adapter snapshots selected send
paths, closes and opens each successive source, and receives names into a chosen
folder through synced temporary files. Existing names are refused. The receive
basename validation excludes path traversal and command/path delimiters. A
fragmented standard ZMODEM init header can start receiving automatically after
the user selects a destination. Connection v3 persists that choice/enable flag
and phone number; existing v1/v2 connections remain accepted. Kermit negotiates
eighth-bit and repeat prefixes. Long packets, sliding windows, additional
checksum modes, TAPI/INF and `.ht` interoperability remain absent.

**Imaging.** Viewer decodes multipage TIFF strips (raw, PackBits, LZW), gray,
palette and RGB samples, orientations and horizontal prediction. It retains
only the current full image plus lazily cached small thumbnails; file/pixel/page
limits remain enforced. View commands and thumbnail clicks select pages.
Line, rectangle, highlight and text annotations use image coordinates, survive
page switches/rotation in memory, and can be undone. Close/open actions prompt
for unsaved annotations. PNG/BMP/JPEG export the current rendered page; the new
Save All Pages as TIFF command stages, syncs and publishes every rendered page
with annotations flattened. This is not editable Kodak/Wang annotation
interchange. Existing Print still operates on the current image.

The production toolkit fixture tests annotations, page isolation, undo, rotation,
thumbnail layout and close prompting. Pillow independently creates TIFF inputs
and verifies every decoded export pixel, including all eight orientations,
large LZW dictionary growth, bilevel/PackBits and palette/LZW. It independently
reopens the multi-page TIFF export and verifies page count, dimensions and the
unchanged second page. No new vendor component was added, and no vendor `.c`
file is included. App-private headers changed; the public SDK/ABI did not.

### Verification and remaining work

Exact final commands/results, per-row status and runtime checks are recorded in
`build/codex/fx-bc-ax-report.md`. The same repository sanitizer policies are
preserved. Runs explicitly using `ASAN_OPTIONS=detect_leaks=0` are limited to
harnesses that already use it. Other harnesses still exit at the known
LeakSanitizer/ptrace restriction after functional assertions; this does not
establish leak freedom. The native target additionally enforces a 4096-byte
frame limit, which caught and removed oversized Briefcase/Serial locals.

## Round 3 research and implementation (2026-11-06)

Date checked with `date -Iseconds` before writing. The on-disk `fx-bc.md`
remains 31 lines and has no amendment or lead-note section. Existing round-1
and round-2 edits are retained. This section supersedes their limits only where
an implementation and its verification are explicitly recorded.

Primary sources checked again in this round:

- RK-comp `wrkappd_3.htm`, RK-mobile `wrkc19_10.htm` (especially updating
  unmodified files, simultaneous edits, optional application reconcilers and
  Plug and Play docking), RK-print `wrkc11_2.htm` (Select Source/Acquire,
  actual source/driver/device layering), RK-net `wrkc21_1.htm` (HyperTerminal
  connects modems or direct serial links), and RK-mm `wrkc12_1.htm`, in the
  supplied read-only Resource Kit extraction. No book contents are redistributed.
- [Kermit Project packet reference](https://www.kermitproject.org/kpackets.html),
  block checks and Send-init negotiation: first packets use type 1; subsequent
  packets use the negotiated check. Types 2 and 3 are 12-bit sum and reflected
  CRC-16/KERMIT. Long packets and windows must be mutually negotiated; a peer
  must not infer them from the presence of Kermit support.
- [TIFF 6.0](https://www.itu.int/itudoc/itu-t/com16/tiff-fx/docs/tiff6.pdf),
  sections 10–11: Modified Huffman byte-aligned rows, T.4 EOL and optional
  mixed 1D/2D rows, T.6 reference rows and per-strip reset, FillOrder, and
  PhotometricInterpretation. Decode each segment within its declared bounds.
  The Huffman tables are from the pinned [LibTIFF 4.7.1 t4.h](https://github.com/libsdl-org/libtiff/blob/v4.7.1/libtiff/t4.h).
  Both table definitions have private linkage; upstream copyright and permission
  notices are retained in `third_party/tiff/`, with original/modified hashes.
- [MS-WMF META_STRETCHDIB](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-wmf/7ebae08d-61ee-4d82-9aa5-9217ba2aa8c1):
  an RGB24 DIB in a standard WMF presentation represents raster pictures in a
  Word 6 PIC without a private format. The pre-existing Word 6 and Windows
  3.1 SDK layout research and independent fixture writers were also checked
  against the serializer. The archived Word 6 specification remained unavailable
  through the web reader; modern MS-DOC is not substituted as an old-format source.
- [Microsoft WSH and COM](https://learn.microsoft.com/en-us/windows/win32/com/using-com-objects-in-windows-script-host)
  and the local pinned Wine 10.0 `programs/wscript`, `programs/cscript`,
  `dlls/jscript`, `dlls/vbscript`, `dlls/scrrun` and `dlls/wshom.ocx`: use
  real ActiveScript engines and COM automation. A focused PE build/import audit
  is separate from a working integrated host. Wine's own WSH unimplemented
  methods must not be mistaken for Windows 98 qualification.

Briefcase now persists per-member directory baselines in a versioned,
checksummed catalogue extension. A folder's independent file edits, additions
and removals are reconciled into a private merged tree. Conflict choices affect
conflicting members; unrelated edits from either computer are retained. A
removed directory versus an edited descendant remains a conflict. Both inputs
are rechecked before publication; failed staging changes neither location.
Reopening retains the baselines. Version-1 catalogues remain readable and use a
conservative whole-tree decision until the selected baseline can be upgraded.
Long hashes/copies have cooperative checkpoints. The native window continues
processing messages, rejects a reentrant mutation, and Escape/close cancels the
operation; publication/rollback and lock cleanup remain indivisible checkpoints.
Unverifiable owners are still protected, rather than guessed dead.

Imaging prints an owned immutable snapshot through `cp_ui_document`, including
all selected TIFF pages, annotations and rotation. PostScript and PCL output
honor inclusive first/last pages, paper, landscape and margins; the spooler owns
copies. Only the current decoded TIFF page is resident. Closing/changing the
foreground document does not change a pending print job. Text printers and
invalid ranges are refused before submission.

Word 6 export now emits picture PIC records and explicit picture-character
properties. Native WMF bytes remain exact. Decodable raster pictures are wrapped
in a standard RGB24 DIB/WMF presentation; downsampled/unsupported pictures and
OLE objects are refused rather than silently stripped. Write export accepts
standalone picture paragraphs and retains WMF presentations; inline pictures
that Write cannot represent are refused.

Kermit supports negotiated checks 1, 2 and 3, keeping Send-init and its ACK on
the mandatory type-1 check. Independent literal packet vectors exercise type-2
sums, type-3 CRCs, corrupt packets and recovery; old-peer prefix and batch cases
remain in the protocol tests. Unadvertised long-packet/window modes are not
promised.

Final verification, unresolved dependencies and per-row states are in
`build/codex/fx-bc-ax-report.md`. No guest, hardware, real scanner, modem or
foreign Windows application result is implied by a host assertion or PE build.

### Final round-3 evidence and dependency audit

The full WordPad suite passes (9 tests). Imaging passes its production toolkit
suite with independent Pillow pixel checks for fourteen fax configurations
(including white/black/patterned images, mixed/padded T.4, reverse FillOrder,
strips and long makeup runs) and the earlier TIFF/raster corpus. Ghostscript
independently interprets the all-pages and selected-page PostScript output,
checking page counts, Letter geometry and RGB pixels. The Print snapshot is
also exercised while the foreground TIFF signature is deliberately invalid.
The two changed TIFF frames were visually reviewed; only the expanded fixture
folder count changed. All six Viewer frame pins match.

Briefcase's final fixtures include persistence of per-member baselines,
independent edits from both sides, per-conflict choices, delete/edit conflicts,
file-to-folder and folder-to-file relationships, publication faults and actual
`du_input` Escape cancellation. Reentrant mutations are rejected while the
native event pump continues. Both existing Briefcase frame pins match. Its
script reaches functional PASS and then exits at the unchanged leak-enabled
LeakSanitizer/ptrace restriction.

Serial's native suite passes. Its protocol fixture reaches functional PASS for
checksum/CRC negotiation, batches, byte transparency, corrupt packets, lost
acknowledgements, cancellation and timeout, then encounters the same LSan
restriction. CiukNote's six tests, the two Paint application tests and seven
shared accessory/registration/Help/media tests pass. Paint RGB, Clipboard
Viewer/metafile and Terminal native-child leak-enabled completion remain
blocked by the sandbox. No repository sanitizer policy was changed.

The final i686 check compiles 21 changed translation units under `-Werror`,
builds the toolkit archive and links Briefcase, Serial, Viewer and WordPad.
There are no strong undefined symbols; WordPad retains three pre-existing
optional registry weak references. `nm -g --defined-only` confirms that the fax
tables/decoder export no global symbols. No vendor `.c` inclusion was added.
The TIFF payload/provenance host test verifies both hashes and the full notice.
No public SDK/ABI record changed, so the conditional ABI/API-reference rule was
not triggered.

`scripts/win32/wsh.py` builds all six real pinned Wine components against the
single MSVCRT. A fresh build of this worktree's core PE providers removes stale
cached-provider observations for time conversion and thread-window enumeration.
The remaining seven import occurrences name exactly six missing core exports:

- `kernel32!GetStartupInfoW`
- `kernel32!FindStringOrdinal`
- `kernel32!IsDBCSLeadByteEx`
- `kernel32!GetComputerNameW`
- `advapi32!IsTextUnicode`
- `advapi32!RegSetKeyValueW`

The import gate fails; no WSH executable or engine is staged or represented as
runnable. This is an explicit dependency on the Win32 runtime lane, separate
from COM/engine execution and original-script qualification. Source/object
intermediates were removed after retaining PEs, hashes, notices and audit logs.

The other external dependencies remain concrete: no installed TWAIN source or
native scanner transport; no native-to-Win32 OLE activation/reconciler bridge;
no docking notification or process-owned lock-lease API in the native protocol;
MM-3..MM-9 shared media work; and no native-pipe to DOS/Win32 foreground-stream
bridge. Native libreg is not Windows hive interchange (XF-5). The report keeps
these dependencies separate from remaining format limits such as editable
Wang/Kodak annotations, optional uncompressed/tiled TIFF, PICT and broader
foreign-document/metafile fidelity. **The lane remains incomplete.**

Exact commands, exit codes, log paths and the per-row remaining work are in
`build/codex/fx-bc-ax-report.md`. No QEMU, systemd scope, OS image build, Git
mutation or development-diary edit was performed in this session.


## Round 4 implementation decisions (2026-11-06)

The directive remains 31 lines, without on-disk amendment or lead-note
sections. Earlier rounds are preserved. The local clock was read before this
record. Windows 98 behaviour remains the rule; external peers and original
media are represented by independent fixtures, with real-device checks reserved
for the lead. There are no requests to reduce the assigned rows.

### Primary research and native pipes

The previous AX-17 evidence exercised Linux `pipe()`, while
`sdk/libciuki/excluded.c` returned `ENOSYS` for the actual native application.
This invalidates the inference that the native child fixture alone established
guest stream support. The required native API is still POSIX; the Windows
standard-handle model is documented separately by [Microsoft's redirected-child
example](https://learn.microsoft.com/en-us/windows/win32/procthread/creating-a-child-process-with-redirected-input-and-output).
[Linux v6.12 pipe.c](https://github.com/torvalds/linux/blob/v6.12/fs/pipe.c) was
read as a primary implementation reference for atomic short writes, partial
reads, zero-byte operations, nonblocking/full/empty cases, EOF, broken readers
and readiness. The Open Group pipe/write pages returned HTTP 403 in this
session; no successful fetch of those pages is claimed. No upstream pipe code
was copied.

Decision: add a one-way byte-stream mode to the existing CHANNEL_PAIR syscall
(`ecx = CIUKI_CHANNEL_PIPE`, value 1), retaining zero for the original message
channel. No syscall number or existing record changes. The read endpoint is
first and the write endpoint second; both start blocking with CLOEXEC clear.
The existing channel descriptions retain ownership across dup and spawn.
A separate 4096-byte physical page supplies the bounded stream; it is counted
in the desktop page ledger and freed with the last endpoint. This avoids the
2040-byte kernel-heap limit. Writes through 4096 bytes are atomic; larger writes
may return partial counts. Buffered data survives writer close, then read
returns EOF. A missing reader raises SIGPIPE and returns EPIPE. Pins and
complete copies precede ring publication. Existing process-operation cleanup
releases a waiting operation on thread cancellation. Pipe endpoints cannot
carry messages, descriptor attachments or desktop-peer authority. Native
read/write/fstat/seek route through the descriptor syscall dispatcher before
the generic file path; seek is ESPIPE and fstat reports FIFO mode.

The ABI flag has a literal entry in `tests/host/abi_layout_test.c`. The ABI
section and API-reference regeneration are mandatory integration checks.
The native pipe work does not by itself map those descriptors into Win32
startup handles or DOS VM standard handles. Those are separate personality
bridges, and no such runtime evidence is implied.

### Imaging acquisition source

RK-print `wrkc11_2.htm` distinguishes Select Source/Acquire from opening an
image file. [TWAIN DSM's upstream source](https://github.com/twain/twain-dsm/blob/master/TWAIN_DSM/src/dsm.cpp)
confirms source selection, driver execution and transfer as distinct operations.
The new native source communicates with an actual network scanner using eSCL.
Protocol facts were checked against [SANE AirScan's upstream eSCL implementation](https://github.com/alexpevzner/sane-airscan/blob/master/airscan-escl.c):
input capabilities and setting profiles, paired resolutions, RGB/gray modes,
image MIME types, ScanJobs creation, the returned job Location, NextDocument
and DELETE cleanup. It is an authored implementation; no AirScan code was
vendored. It is not a TWAIN binary-driver loader. Proprietary Windows data
sources still require a Win32/TWAIN bridge and the matching physical driver.

The production toolkit exposes Select Source and Acquire. Capability checks
select a coherent physical input/profile; failed selections retain the previous
source. The native HTTP socket adapter uses bounded nonblocking operations and
a monotonic deadline. The source requests HTTP/1.0 with connection close, accepts
length-delimited and close-delimited responses, and rejects unsupported transfer
or content codings. It bounds headers, XML and image bodies, rejects DTDs, and
refuses cross-origin job locations. A newly acquired image replaces the current
document only after successful transfer and decode. Escape/close cancels, and
job cleanup has a separate short deadline that remains usable after cancellation.
Transient NextDocument 503 responses are retried up to 30 times with a responsive
wait. The image is initially unsaved, so existing save/discard prompts protect it.
The old document is preserved on protocol, I/O, image or cancellation errors.
The independent peer fixture uses arbitrary short read/write fragments and
checks capability/scan request contents, job cleanup, failure isolation and
actual toolkit actions. A real scanner remains a lead qualification check,
not an implementation substitute.

### WSH prerequisites

The six missing facade exports are implemented: GetStartupInfoW,
GetComputerNameW, FindStringOrdinal, IsDBCSLeadByteEx, IsTextUnicode and
RegSetKeyValueW (also the ANSI registry convenience API). The definitions were
checked against Microsoft [FindStringOrdinal](https://learn.microsoft.com/en-us/windows/win32/api/libloaderapi/nf-libloaderapi-findstringordinal),
[IsDBCSLeadByteEx](https://learn.microsoft.com/en-us/windows/win32/api/winnls/nf-winnls-isdbcsleadbyteex),
[IsTextUnicode](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-istextunicode),
and [RegSetKeyValueW](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regsetkeyvaluew).
The newer convenience APIs are needed by the pinned Wine engines; their presence
is not represented as a claim that Windows 98 originally exported them.
Unicode detection delegates to the existing NT routine with correct BOOL
widening; registry writes use the real registry service and access checks.
Ordinal searches use counted UTF-16 offsets, all four directions/anchors,
case folding, embedded NULs and documented error codes. DBCS checks use the
published byte ranges without claiming multibyte conversion support.
Startup-info output includes inherited standard handles and wide title/desktop
pointers. Fresh core PEs remove all seven previously unresolved import
occurrences: every one of the six WSH component import lists is now clear.
Import resolution remains distinct from real ActiveScript/COM execution.


The WSH build also replaces the pinned Wine stubs for process-environment
write/remove/count/length and registry deletion. The exact authored adapter
source is `sdk/win32/wsh_automation.inc`, copied into the pinned source by
`adapt_automation`; original source, adapted source and helper hashes are in
the build manifest. Names are validated, Windows registry root boundaries are
checked case-insensitively, trailing backslashes distinguish key deletion from
value deletion, and service errors propagate as HRESULTs. Win9x recursive-key
deletion remains the existing registry facade policy. The existing
[Microsoft registry API description](https://learn.microsoft.com/en-us/windows/win32/sysinfo/writing-and-deleting-registry-data)
and the pinned Wine interfaces were checked against these adapters. Host
fixtures test the exact included helpers and the real registry facade.
`wsh_fixture.js` and `wsh_fixture.vbs` are authored scripts, using actual
ActiveScript language features and FSO/Shell Automation. The optional
reference-host test selects native candidate DLLs explicitly. It was attempted
and skipped only after `wineserver: bind: Operation not permitted`, before
DLL registration. This is no engine execution evidence. All six adapted PEs
build and have zero unresolved imports.

Final round-4 verification keeps every script's existing sanitizer policy.
CiukNote (6), WordPad (9), Paint (2), native Serial, Viewer, and seven shared
accessory/Help/media checks pass. Paint RGB, transfer, Briefcase, Clipboard
Viewer/metafile and native Terminal reach functional assertions then encounter
LSan's sandbox thread-inspection failure. The new pipe fixture passes under
ASan/UBSan with its explicit detect_leaks=0 policy, including blocking-read
interruption/cleanup, physical-page reclamation and actual spawn descriptor
inheritance. The pre-existing channel/scheduler regression passes with its
repository policy. All 22 native translation units and four static application
links pass; the three modified kernel units and two libc units compile for
i686 with warnings as errors.

The required ABI command checks the generated i686 layout and all 3677 oracle
assertions successfully, then exits 1 at LSan shutdown; its i386 probe exits
SIGSYS (-31), as expected under this sandbox. This remains a blocked sanitizer
gate, not an ABI mismatch or green script result. The API reference is
regenerated. The reviewed Select Source frame is pinned, alongside all six
unchanged Viewer pins. The final report contains exact commands, exit codes,
logs, remaining code and lead runtime checks. No image, QEMU, systemd, Git
mutation or diary operation is performed.

This round resolves neither the native-to-Win32 COM/OLE activation/reconciler
bridge nor complete WSH deployment/registration and original-host execution.
The native scanner is eSCL; proprietary TWAIN binaries remain a different
bridge. AX-9 still depends on shared media work, and AX-10 on the foreign
metafile renderer. These are remaining implementation/integration items, not
claims that absent original media prevented fixture construction. The lane is
still incomplete; there is no decision request or beta acceptance claim.


## Round 5 final evidence and limits (2026-11-06)

Date was checked before this record. All earlier uncommitted code and reports
remain; the preceding report is saved as `fx-bc-ax-report-round4.md`.

The current report, `build/codex/fx-bc-ax-report.md`, contains exact commands,
exit codes and log paths. The final command ledgers are
`build/codex/fx-bc-ax-tests/round5-results.json` and
`round5-final-results.json`. Six WSH tests pass and the actual-engine reference
skips only after the recorded Wine server bind denial. All eight PEs build
with zero unresolved imports; unchanged-input cache reuse is verified. The two
COM workers use the GUI subsystem so they do not request a console UI.

The native Files test reaches its WScript/CScript/Edit/quoted-path assertions;
registry public API and lifecycle/deletion tests pass (788 basics checks).
The new native OLE dialog is reviewed and pinned at
`8f7821dd2a90b2a7a66413cb99b5848a4cf774dd0bde1d457f609da30633acfb`.
All nine WordPad tests and its final object/toolkit test pass. The Briefcase
fixture exercises both scalar and folder-member registered application merges,
failed providers, extension-preserving input/output names and persisted results,
then hits the unchanged sandbox LeakSanitizer shutdown failure. Shared metafile
pixel tests additionally guard XOR polyline joins and rectangle borders; no
partially rendered image is admitted on unsupported combinations.

The i686 check compiles 26 translation units, builds the toolkit archive and
links Briefcase, Serial, Viewer and WordPad. Separate kernel/libc checks and nm
pass. The ABI section passes all 3677 contract assertions before LeakSanitizer
fails; its i386 probe is SIGSYS (-31). The API reference is regenerated. No new
public ABI record was introduced this round; the previous pipe constant and
its oracle row are retained. Existing leak policies were not disabled.

The directive remains incomplete. Remaining code includes WordPad Create New,
linked object update/editing/out-of-process activation; proprietary TWAIN and
Wang annotations; TAPI/INF/.ht; shared media device/routing/codec/GM gaps; full
foreign-metafile rendering; Briefcase docking/Add notifications/single-change
hooks; WSH existing-hive installation, URL shortcuts and host settings/timeouts;
and DOS/Win32 standard-stream bridges and Windows binary hive interchange.
Actual engines, installed reconcilers/OLE servers, devices and guest runtime
also remain unqualified. These are distinct from the sandbox execution limits.
There is no request to reduce the Windows 98 scope and no decision is needed.

No QEMU, systemd scope, OS image build, Git add/commit/merge/push or dev_diary
edit was performed. Source-offer/patch notes identify the scripting adaptation,
generated registration and authored worker sources; original notices remain.

## Next-round research and decisions

Date checked before this entry: 2026-11-06T12:23:21+01:00.

Microsoft's [OleCreate](https://learn.microsoft.com/en-us/windows/win32/api/ole2/nf-ole2-olecreate)
requires registered CLSIDs and initial editing for Create New. The native
Insert Object list will enumerate Insertable classes and send the selected
CLSID to the COM worker. [OleCreateLinkToFile](https://learn.microsoft.com/en-us/windows/win32/api/ole2/nf-ole2-olecreatelinktofile)
and [IOleLink](https://learn.microsoft.com/en-us/windows/win32/api/oleidl/nn-oleidl-iolelink)
provide persistent source binding and refresh; loading the retained OLE stream
will preserve that binding across RTF save/reopen. Editing must wait for the
server's close notification before admitting a new snapshot. Failed/cancelled
operations retain the prior object and its undo history. Existing Wine OLE
activation remains the provider; no mock provider is installed in an image.
The RK-mobile docking paragraph was rechecked: docking triggers automatic
Briefcase updates, while simultaneous modifications still require the
registered reconciler or an explicit conflict choice. Polling reconnect alone
does not prove docking event delivery.

The current primary [WSH host command reference](https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/wscript)
defines persisted per-user options and bounded script execution. The worker
host will persist Interactive/Timeout/DisplayLogo under the WSH Settings key;
timeout cancellation must terminate even a script that never yields, rather
than relying only on message-loop polling. Microsoft's [WSH URL example](https://learn.microsoft.com/en-us/troubleshoot/windows-client/admin-development/create-desktop-shortcut-with-wsh)
distinguishes URL shortcuts from shell links. The URL object will retain its
own target and write InternetShortcut data; it must not turn a URL into a
ShellLink target. The [MFC docking contract](https://learn.microsoft.com/en-us/cpp/mfc/docking-and-floating-toolbars?view=msvc-170)
distinguishes four frame edges and an independent floating mini-frame; client
repositioning alone will not be reported as full floating-toolbar behavior.

For toolbar docking, preserve the toolbar and format controls' command IDs,
selection and document undo state when moving a band between frame edges.
Save the edge in WordPad's existing settings file. Pointer cancellation must
restore the starting edge. Vertical bands wrap controls into columns on short
windows rather than placing commands outside the client. A detached desktop
mini-frame is still a distinct runtime capability and will be reported
separately if not supplied by this change.

The [TWAIN Working Group specification](https://twain.org/specification/) and
pinned Wine `dlls/twain_32/{twain32_main,dsm_ctrl}.c` are the acquisition
references. Wine's DSM already forwards DS_Entry and DAT_EVENT but discovers
only SANE/gphoto by name. Extend discovery to installed `.ds` modules, and use
the standard DSM state sequence: open manager, select/open source, enable,
process source messages, transfer native DIBs, acknowledge pending transfers,
disable/close source, close manager. The Imaging bridge will serialize all
successfully transferred pages into a private baseline RGB TIFF; cancellation
or a failed transfer never replaces the displayed document. This is a real
binary data-source path and remains dependent on that driver's lower hardware
services; no successful physical scan is inferred from a protocol fixture.

The shared audio endpoint/default records already exist in this worktree:
`audio_default_capture()` resolves a retained capture identity against admitted
input endpoints, and WinMM opens the preferred capture source. Recorder still
hard-codes microphone and toggles only line input. Following the [waveInOpen
mapper rule](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-waveinopen),
Recorder will initialize from the selected endpoint and expose all admitted
capture sources (including CD and stereo mix), preserving explicit selection.
This fixes accessory routing without inventing a second audio-device model.
Hardware capture implementations and decoder coverage remain shared MM work.

TAPI research rechecked RK chapter 29 `wrkc29_8.htm`: TAPI API, provider SPI,
Unimodem and port-driver ownership are separate layers. The pinned Wine
`tapi32/line.c` still refuses lineMakeCall; importing that DLL alone cannot
supply this missing service. Microsoft's [lineGetID](https://learn.microsoft.com/en-us/windows/win32/api/tapi/nf-tapi-linegetid)
provides the communication-device handoff; native direct-COM dialing does not
implement it. TAPI/SPI/Unimodem and modem INF installation are still code
items, not an installer/media qualification excuse. Similarly the documented
[redirected-child handle contract](https://learn.microsoft.com/en-us/windows/win32/procthread/creating-a-child-process-with-redirected-input-and-output)
requires inherited standard handles and independent EOF/lifetime handling.
The kernel's native byte pipes do not by themselves populate Win32 STARTUPINFO
or DOS standard handles. Those two personality bridges remain implementation
work; no new reserved-handle or syscall protocol has been invented here.

A final comparison with the exact pinned Wine `storage32.c` (functions
`OLECONVERT_GetOle20PresData` and `OleConvertIStorageToOLESTREAM`) found that
OLE2 storage is wrapped in a format-2 OLE1 stream even for links. Stream format
alone cannot identify the container's RTF object kind. Native result admission
therefore retains the requested link kind, or the existing object's kind on
Edit/Update, separately from the byte-preserved OLE storage. The host regression
uses a format-2 link result, matching the actual provider implementation.
Source: https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ole32/storage32.c

## Review fix research and decisions

The lead's `fx-bc-ax-review-1436.md` identifies four defects. Each has a
failing-before host regression in `build/codex/fx-bc-ax-tests/review-red-*.log`.
The full directive, related fx-bc-big directive and launch-codex.sh were read;
fx-bc.md has no further amendments or lead notes in this worktree.

- [GetEnvironmentStringsW](https://learn.microsoft.com/en-us/windows/win32/api/processenv/nf-processenv-getenvironmentstringsw)
  returns an owned, read-only, double-NUL-terminated block. Count and copy the
  same retained block rather than allocating from an earlier snapshot. The
  three-entry ASan regression currently overruns the old two-slot allocation.
- [TWAIN 1.9, chapter 3, concluding transfers](https://twain.org/wp-content/uploads/2016/03/Twain-Spec-1-9-197.pdf)
  requires ENDXFER for both completed and cancelled native transfers. A
  successful ENDXFER selects state 5 or 6 from PendingXfers.Count. The
  [TWAIN Working Group sample's state tracker](https://github.com/twain/twain-samples/blob/master/TWAIN-Samples/Twain_App_sample01/TWAIN_App_QT/TWAIN_App_QT/TWAINSession.cpp)
  confirms that transitions depend on successful calls. Retain state 7 on an
  ENDXFER failure; retry acknowledgement during cleanup and never issue a
  lower-state cleanup call until its predecessor succeeds. Persistent source
  failure returns an error without publishing the private output.
- [IOleObject::DoVerb](https://learn.microsoft.com/en-us/windows/win32/api/oleidl/nf-oleidl-ioleobject-doverb)
  defines OLEOBJ_S_CANNOT_DOVERB_NOW as inability to perform the action now,
  despite its successful HRESULT severity. Map that status to a failed edit
  before entering the close-notification wait. Preserve other documented
  success statuses and unadvise on every return. The native owner already
  publishes replacement bytes only after a successful worker result.
- [WSH execution limits](https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/wscript)
  limit script runtime in seconds and terminate the host after expiry.
  Move both Timeout property assertions before Quit, then execute separate
  non-yielding JScript and VBScript fixtures in the real-engine runner. A
  skipped reference runner is explicitly unqualified runtime evidence.

The read-only Resource Kit OptionalComponents list (`wrkappd_3.htm:105-120`),
Imaging's application/source/driver distinction and Select Source/Acquire
(`wrkc11_2.htm:55-90`), and Briefcase update/docking behavior
(`wrkc19_10.htm:148-155`) were checked again. These fixes do not establish
physical acquisition, installed-server interoperability or complete AX parity.

### Same-class audit and regression coverage

- Environment and collection ownership: the production enumerator is exercised
  with three retained entries versus earlier counts 0 through 8, mutation after
  creation, empty and hidden-drive-only handling, snapshot failure, every BSTR
  failure in snapshot/clone creation and all three array/object allocation
  failures. Next/Skip/Reset/Clone and failed-Next cursor rollback remain covered.
  WSH network enumeration allocates each pair before advancing its count;
  SpecialFolders has a fixed array. Neither uses a stale independently sampled
  allocation size. Native eSCL growth updates capacity after successful realloc;
  Briefcase and WordPad append/growth sites update their counts/capacities after
  allocation. No further instance of the reviewed stale-capacity defect was
  found in those paths.
  The underlying KERNEL32 `GetEnvironmentStringsW` also holds FastPebLock
  across sizing and copying and returns its own allocation, so retaining its
  returned block supplies the required stable lifetime.
- TWAIN's strict fixture rejects RESET in state 7. It covers cancellation with
  and without pending pages and native handles, one-shot and persistent failed
  ENDXFER, failed RESET/DISABLEDS/CLOSEDS/CLOSEDSM, missing or un-lockable image
  data and private-output deletion. The same success-dependent transition rule
  now applies to every teardown step. A persistent provider failure can leave
  its protocol state open until the worker exits; it is returned as an error,
  and lower-state calls and publication are suppressed.
- OLE's production edit loop is a private inclusion shared by worker and host
  fixture, copied and hashed by the PE recipe/cache. Busy success-severity
  status, ordinary failure, failed Advise/OleRun, close, WM_QUIT, save failure
  and the other documented successful DoVerb statuses are exercised. Native
  failed-edit/undo preservation already has toolkit coverage. The native bridge
  rejects a nonzero worker exit; Briefcase already rejects partial-success
  reconciliation HRESULTs. No other busy-success wait was found in these paths.
- Timeout: both script assertions now precede Quit. Separate pure-loop `.js`
  and `.vbs` fixtures test property arming with command-line timeout disabled,
  then command-line arming, expecting exit 1 and the watchdog diagnostic within
  12 seconds. A direct production-watchdog fixture additionally checks expiry,
  DWORD clock wrap, event stop/wait failure, runtime enable/disable and failed
  thread/event setup cleanup. This deterministic boundary fixture does not
  establish actual script-engine/thread scheduling; the reference engine test
  still records Wine's socket denial and skips in this sandbox.

No new ABI or public SDK header change, vendored component or panic path was
added by these corrections. The earlier CIUKI_CHANNEL_PIPE constant and its
literal ABI oracle row remain. The source offer now includes the private OLE
edit-loop helper; existing upstream notices remain intact.

### Review-fix verification

Exact command/exit/log tables, the four failing-before regressions and source
hashes are in `build/codex/fx-bc-ax-report.md` and
`build/codex/fx-bc-ax-tests/review-{red-,final-}results.json` (the main command
ledger is `review-results.json`). All host suites ran sequentially at nice 19.

- `nice -n 19 env CIUKI_WSH_PE_DIR=build/codex/fx-bc-ax-wsh-round5/pe python3 tests/host/win32/test_wsh.py`:
  final exit 0, nine pass and one real-engine reference skip. ASan/UBSan covers
  all corrected production algorithms. The skip records Wine socket denial;
  it does not establish actual engine execution.
- The cached WSH PE recipe rebuilt all ten candidates with zero unresolved
  imports, then passed an unchanged-input cache check. The five-group nm audit
  passes with the edit-loop helper included in copied sources/cache hashes.
- CiukNote (six tests), WordPad (nine tests), Viewer/acquisition/frame pins,
  selected accessories, Serial, Paint, COM bridge, production pipes and
  registry checks pass. The 28-unit i686 compile, toolkit archive, five native
  application links and three kernel/two libc object checks pass.
- `nice -n 19 bash scripts/test/host_kernel_tests.sh --abi` checks all 3677
  target/native layout contracts, then exits 1 at unchanged LeakSanitizer
  shutdown. Its i386 runtime probe returns SIGSYS (-31). API generation passes.
- Paint RGB, transfer, Briefcase, Clipboard Viewer, metafile and Terminal
  checks reach functional assertions before unchanged LeakSanitizer shutdown
  failure. Together with ABI, these are seven failed gates; their explicit
  leak settings were preserved. They still require an unrestricted host run.

The retained WordPad docking/Insert Object and Imaging source PNG frames were
visually reviewed again; the latest toolkit pins pass. No native layout changed
in the corrections. No QEMU, systemd scope, image build, Git mutation or
development-diary edit was performed. The earlier lane-wide code and runtime
gaps remain as listed in the implementer report and inventory.

## fx-bc-unsandboxed lane axq (2026-11-11)

The checks this lane could not run in the Codex sandbox (LeakSanitizer under ptrace, Wine
sockets, Watcom `wmake`) ran on the host. Results, the defects they exposed and their fixes
are in [fx-bc-axq.md](fx-bc-axq.md). Every leak-enabled AX gate passes; the real WSH engine run found three defects (JScript assignment to a call result, the ExpandEnvironmentStrings BSTR length, error reports without location), now fixed.
