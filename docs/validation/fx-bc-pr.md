# fx-bc printing and Clipboard Viewer

## Review 1219: buffer snapshots and replay limits

Research before production changes: Microsoft [EnumJobs](https://learn.microsoft.com/en-us/windows/win32/printdocs/enumjobs)
and [GetJob](https://learn.microsoft.com/en-us/windows/win32/printdocs/getjob)
require the reported buffer size to cover all records, strings and referenced
data. The current implementation reads optional details and datatype twice,
allowing slot reuse to enlarge the packed result after the capacity check.
Decision: capture each job's details and datatype once per request, and size
and pack that same private snapshot. Audit other printing buffer packers for
external reads that can change variable-length data between the two passes.

Re-read the owner-provided Resource Kit `wrkc11_1.htm`, lines 98–114 and
365–427: EMF is interpreted in the background and one queued document must
not prevent management or delivery of other documents. The Microsoft
[Print Spooler API](https://learn.microsoft.com/en-us/windows/win32/printdocs/print-spooler-api)
documents job management; Ciuki's existing `CP_MAX_BYTES` is a local resource
limit, not a Windows API limit. Decision: apply the same output bound after
text and raster replay. Delete failed/oversized conversion output; quarantine
invalid cached renders as Error while retaining original input and allowing
the queue scan to continue. Test both direct replay and worker recovery.

Both review findings now have failing-before/passing-after host evidence.
Sixteen exact-buffer cases cover GetJob/EnumJobs, levels 1/2, ANSI/Unicode,
metadata growth and shrinkage, RAW/EMF changes and two-job enumeration. Text
EMF tests cover sparse expansion beyond 16 MiB, selection below/above the
bound, one selected/no selected page, retained source and later-job delivery.
Oversized and truncated cache tests verify Error, removed render artifacts,
retained offsets and successful cancellation. The other printing packers use
loaded configuration or static strings; native rendered submissions use the
bounded pre-publication copy; CLP export packs retained item buffers. These
audits found no further defect of the reviewed classes.

Current host gates all exit zero with ASan/UBSan and the session's explicitly
accepted `ASAN_OPTIONS=detect_leaks=0`. Repository sanitizer flags and scripts
are unchanged. This supersedes the earlier fix round's nonzero LSan status,
without establishing leak freedom. ABI checks (3676), API generation, i686
compilation, clipboard, native/Win32/dialog/browser printing, LPT and broker
checks pass. Fourteen regenerated toolkit frames were visually reviewed;
ten are pixel-identical to the prior round and four differ only in fixture
paths or job time. Exact commands, logs, frame sheets, class audit and lead
runtime checks are in `build/codex/fx-bc-pr-report.md`.

Research checked on 2026-11-06 (local date checked before writing).

## Review fix round: physical page, delivery route and import preflight

Research rechecked at 2026-11-06T09:30:59+01:00, before implementation.
The lead's `fx-bc-pr-review-0436.md` identifies one physical-page defect and
two data-preservation defects. The complete 31-line directive and the lead's
eight-line `build/lead-scratch/launch-codex.sh` were read. This round keeps
the repository sanitizer defaults, including leak detection; the historical
round-2 override below does not authorize an override for this round.

- Microsoft [ENHMETAHEADER](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-enhmetaheader)
  separates the physical frame (hundredths of a millimeter) from reference
  pixel resolution. Both raster and text EMF writers must derive the frame
  from selected paper points, before pixel truncation. Letter, Legal, A4 and
  supported custom sizes need both orientations and ResetDC coverage.
  [ResetDC](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-resetdca)
  permits paper changes between pages; each page must retain its own frame.
- Resource Kit `wrkc11_1.htm`, Enhanced Metafile Spooling and Managing Printer
  Queues / Deferred Printing Support, remains the Windows 98 behavioral rule.
  [Print Spooler API](https://learn.microsoft.com/en-us/windows/win32/printdocs/print-spooler-api)
  and [SetPrinter](https://learn.microsoft.com/en-us/windows/win32/printdocs/setprinter)
  separate printer configuration from queued delivery. The implementation
  decision is to durably pin the selected route in the existing job target
  before any output. A subsequent port change affects jobs that have not
  begun delivery; retries, copies, Restart and Cancel retain the pinned route.
  This covers native Properties, whole-config writes and Win32 A/W levels 2/5
  without a shared config lock that Standard profile workers cannot acquire.
  Legacy partial jobs with no recorded route must stop with Error rather than
  resume at an unknowable offset on a potentially changed port; explicit
  Restart resets their progress before selecting a route.
- Microsoft [EmptyClipboard](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-emptyclipboard)
  destroys prior data. [Standard Clipboard Formats](https://learn.microsoft.com/en-us/windows/win32/dataxchg/standard-clipboard-formats)
  defines the text/locale relationship, and ReactOS's primary
  [CLP implementation](https://raw.githubusercontent.com/reactos/reactos/master/base/applications/clipbrd/fileutils.c)
  distinguishes raw file WMF from in-memory METAFILEPICT. Preflight every local
  conversion allocation and the aggregate stored size, including WMF wrappers,
  bitmap DIB expansion and the implicit text locale, before clearing the old
  clipboard. No upstream code is copied.

The fixes and their class audits are implemented. Raster/text EMF headers now
retain physical point dimensions, as do physical millimeter caps. The paper
matrix covers Letter/Legal/A4 and custom sizes in both orientations, with
CreateDC and ResetDC between pages, full worker PCL/text output and complete
PostScript EMF replay. Explicit PostScript EMF no longer receives a RAW prefix.
Both A4 orientations complete delivery, rather than becoming Error jobs.
The remaining paper paths were checked: native rendering and RAW PostScript
already use selected point geometry, RAW PCL selects its Letter/Legal/A4 paper
ID directly, and DeviceCapabilities/DEVMODE conversion uses physical paper
units rather than raster pixels. No additional physical-size loss was found
there. At the 2448-point bound the frame conversion fits in 32-bit arithmetic;
rounding .01 mm back to points preserves every supported integer point value.

Route tests cover native Properties, whole-config saves, all SetPrinterA/W
level-2/5 setters, two-copy continuation after a worker process restart,
local-to-UNC and UNC-to-local/UNC changes, reconfiguration during a provider
write, Restart/Cancel, explicit file targets, never-started jobs, legacy unsafe
offsets and a failed first route checkpoint. Legacy unknown-route Cancel is
also refused, so no cancellation reaches an unrelated current server.

Clipboard tests reproduce the old destructive WMF size and allocation failures,
aggregate bitmap/WMF expansion and implicit text-locale capacity failures.
Additional checks cover bitmap allocation failure, two bitmap aliases mapping
to one DIB, text format-slot exhaustion, and successful exact-limit imports.
The existing viewer/file/producer tests reach their functional assertions.
This preflight does not make the existing multi-request clipboard transport a
transaction: transport or server-allocation failures after EmptyClipboard can
still interrupt publication. All local conversion allocations and deterministic
stored-size/format failures are checked before EmptyClipboard.

The current exact-command verification table is in
`build/codex/fx-bc-pr-report.md`. i686/native broker compilation, API generation,
the 131-check broker test and diff checks exit zero. The ABI oracle prints all
3676 target/native checks passing, and all revised regression fixtures reach
their PASS markers; their leak-enabled gates still exit nonzero because
LeakSanitizer cannot inspect threads under sandbox ptrace. These are **not green
sanitizer gates**. No sanitizer option or repository default was weakened.
The lead must rerun them on an unrestricted host before integration.

All fourteen real-toolkit frames were regenerated and reviewed; ten have
identical pixels to the round-2 frames, while four differ only in temporary
fixture paths or submission time. Images, comparison hashes and contact sheets
are under `build/codex/fx-bc-pr-fix-frames/`. Raw captures and the interrupted
large-output test queue were removed. No implementation decision is pending;
live SMB, integrated guest/application checks and physical qualification remain
with the lead. The report preserves the prior round-2 report separately.

## Current round-2 result (2026-11-06)

This section supersedes round-1 implementation limits and failed LSan
finalization below. All round-1 code and evidence remain available. The five
owned rows PR-3, PR-4, PR-5, PR-6 and CB-8 are implemented and marked
`done (host)` in the inventory. That state records host implementation evidence,
not an integrated image or hardware qualification.

| Row | Remaining round-1 gap closed in round 2 | Evidence |
| --- | --- | --- |
| PR-3 | Boot-aware native/Win32/DOS and legacy recovery, periodic recovery, richer queue/menus/metadata, durable network provider seam | Queue/provider/recovery, native worker/wait/UI and broker tests |
| PR-4 | Windows 98-style separate Print/Page Setup controls and nested tabbed Printer Properties with correct Cancel/persistence | Native dialog/application/browser suites; real toolkit keyboard routing and frames |
| PR-5 | Interactive ANSI/Unicode properties, driver levels 3/5, job levels 1/2, printer defaults, Generic Text EMF, network aliases and authenticated worker notification | Win32 printing/modal tests, ABI oracle and i686 compile |
| PR-6 | ECP command/RLE/reverse, nibble/byte Device ID, latched PIO interrupts, reverse/test DMA and recoverable DOS ownership | LPT suite and 24-group DOS VM regression |
| CB-8 | Independent foreign CLP formats, raw WMF, foreign bitmap conversion, ANSI/OEM retention and Unicode names | Five clipboard tests and reviewed toolkit frames |

The final 13-check verification table, exact commands and log paths are in
`build/codex/fx-bc-pr-report.md`; every command exits zero. ASan/UBSan remain
active. The explicitly authorized `ASAN_OPTIONS=detect_leaks=0` avoids the
sandbox ptrace limitation; no repository test sanitizer default was changed.
This evidence does not rule out leaks on an unrestricted host.

No lead decision is pending. nw1 owns the live SMB adapter and credentials;
this lane supplies `apps/libprint/provider.h` and the detailed private
[transport contract](../design/printing-network-provider.md). Adaptation to
nw1's network-provider contract, a canonical integrated build, guest original
applications, live SMB/printer output and physical port/margin checks remain
lead integration/qualification work. No image build, QEMU, systemd scope,
Git index/history mutation or development diary edit was performed here.

The native spool framing remains consecutive standard EMF pages, rather than
a Windows private SPL importer. The shared bounded metafile player reports
unsupported foreign drawing records explicitly, retains their original bytes,
and never reports partial printer output as a completed job. Native universal
drivers expose their actual supported paper/orientation/copy/graphics options;
arbitrary Windows binary printer drivers remain outside the existing driver
contract. These are compatibility bounds, not runtime qualification claims.

### Round-1 historical record


The complete `fx-bc.md` in this checkout has 31 lines, including the lane
table and five common requirements; it contains no appended amendments or
lead notes. `launch-codex.sh` was not found in the checkout or the available
lead checkout. The explicit session restrictions govern this lane.

Primary sources and implementation decisions:

- Windows 98 Resource Kit, chapter 11, `wrkc11_1.htm`, sections
  "Enhanced Metafile Spooling", "Printing Support for MS-DOS-based
  Applications", "Managing Printer Queues" and "Deferred Printing Support",
  and chapter 19 `wrkc19_10.htm`, "Deferred Printing": the common worker
  retains offline output, supports job/queue controls, and interprets EMF
  outside the submitting application. DOS data remains RAW. Add an explicit
  Use Printer Offline control separately from Pause Printer.
- [Print Spooler API](https://learn.microsoft.com/en-us/windows/win32/printdocs/print-spooler-api):
  preserve the common persistent queue and its error propagation.
- [MS-EMF EMR_STRETCHDIBITS](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-emf/89c0d808-0dea-413f-be40-2e9e51fa36ac):
  a raster page can be represented by a standard EMF bitmap transfer record.
  Reuse the existing bounded native EMF player in the worker. Keep original
  EMF bytes; publish converted output only after successful complete replay.
  Multiple pages use consecutive independent EMFs, each bounded by its own
  header length. This private queue framing is not a claim of Windows SPL
  file interchange.
- [DeviceCapabilities](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-devicecapabilitiesa):
  report only supported paper, copies, resolution and orientation options.
- [DocumentProperties](https://learn.microsoft.com/en-us/windows/win32/printdocs/documentproperties):
  size queries return bytes; output merges only the fields selected by
  dmFields. Unsupported interactive driver property sheets must fail.
- [GetPrinterDriver](https://learn.microsoft.com/en-us/windows/win32/printdocs/getprinterdriver):
  records and strings share the caller buffer, with exact required size.
- [ResetDC](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-resetdca):
  preserve the original DC handle when changing paper/orientation; reject
  changes during a page, and preserve the old state on failure.
- [Standard Clipboard Formats](https://learn.microsoft.com/en-us/windows/win32/dataxchg/standard-clipboard-formats)
  and Resource Kit `wrkappd_3.htm` (Clipboard Viewer): the current viewer
  already previews EMF, WMF and palettes and preserves original CLP payloads.
  Qualify those paths with the production viewer fixture and real toolkit
  frames instead of replacing the existing player.
- [Microsoft SDK wingdi.h](https://github.com/microsoft/win32metadata/blob/main/generation/WinSDK/RecompiledIdlHeaders/um/wingdi.h)
  fixes DeviceCapabilities indices and DEVMODE flag values. The capability
  fixture uses independent literal indices, including size/version, bins,
  paper IDs/names, duplex and copies.
- [SMSC FDC37C665GT/FDC37C666GT manual](https://media.digikey.com/pdf/Data%20Sheets/SMSC/FDC37C66xGT.pdf),
  printed pages 94–106, defines SPP/EPP registers, ECP mode/FIFO/configuration
  registers, test FIFO isolation and terminal-count service. Extend the
  captured DOS paths with independent LPT streams, EPP and forward ECP
  programmed I/O, plus LPT1 virtual DMA3/IRQ7. Reuse the existing checked
  8237 and page-pin settling; do not touch physical DMA. Keep 3BCh's low
  range at three registers to preserve VGA coexistence. Reverse printer
  protocols, ECP address/RLE commands and IRQ-driven PIO remain open.

Implementation boundary:

- The 424-byte job and 2988-byte printer configuration records are unchanged.
  An `owner` PID accompanies new native/Win32 reservations. Recovery at worker
  startup promotes a complete `job.tmp` only when its producer is known dead
  and the data length matches, and reclaims that producer's incomplete job
  and rendering reservations. Unknown owners and reused/live PIDs are retained.
- `type` containing `E` selects consecutive EMF pages. Only the canonical
  print worker links the replay engine. It retains `data`, flushes
  `render.tmp`, renames it to `render`, then persists delivery progress in
  the existing job record. Malformed/unsupported input becomes Error, with
  the source retained and no partial printer output. PCL printer DC pages
  use standard EMF DIB records by default; PostScript and Generic Text retain
  RAW generation. This is raster EMF spooling, with the existing player's
  limits, rather than complete arbitrary Windows SPL/EMF compatibility.
- Offline selection is a machine printer setting shared by native and Win32
  views, independent of queue pause. Profile job paths and existing
  authorization remain in force. The native button and Win32 level-4
  WORK_OFFLINE attribute change the same marker under the configuration lock.
- New Win32 entry points cover capability queries, driver levels 1/2,
  noninteractive DEVMODE query/merge and ANSI/Unicode ResetDC. Reset preserves
  the DC handle, resets drawing attributes and saved states, rejects an open
  page and preserves the old surface on validation/allocation failure.
  Interactive DocumentProperties returns an explicit unsupported error.
- DOS port routing streams the installed configuration in 64-byte reads and
  chooses the first printer mapped to `/dev/lptN`, falling back to the default.
  LPT2/3 have separate capture buffers; game None/File/Raw policies retain
  their existing gate. The virtual port table has 27 slots for the integrated
  peripherals, including NE2000 and the three ECP ranges. No guest memory,
  process, spool-byte, queue-slot or physical DMA limit was enlarged.

Target layout measurement (the canonical kernel C flags, `llvm-nm -S` on
literal sizeof-sized symbols): the old capture record is 552 bytes, the new
record is 576 bytes, and the three additional port descriptors occupy 36
bytes. Three captures in place of one increase per-VM metadata by 1212 bytes.
This is a static structure measurement, not a measurement of available RAM on
the T23 or permission to increase a memory limit.

Frame review uses the real toolkit renderer in the production Printers and
Clipboard Viewer fixtures. Reviewed frames cover the queue, explicit offline
selection, Add Printer, Unicode text, WMF and palette previews. Review caught
and fixed the Add Printer instruction's unsupported newline/truncation; the
screen now has a single-line instruction and labelled name/port fields.

The host regression fixture catches the original printer ResetDC rejection
and RAW PCL EndPage behavior when those individual functions are restored from
HEAD. A streaming-offset defect caught by UBSan during development was fixed;
final results are in the implementer report. No sanitizer setting was relaxed in round 1; the explicit round-2 environment override is recorded below.

Verification results, exact commands, limitations and lead runtime checks are
recorded in `build/codex/fx-bc-pr-report.md`. Host evidence does not qualify
physical printer output or Windows CLP/SPL interchange.

## Round 2 decisions (2026-11-06)

The session's round-2 instructions supersede the round-1 open decisions.
Windows 98 Resource Kit `wrkc11_1.htm`, lines 98–114 and 365–427, is the
behavioral rule: non-PostScript GDI output uses EMF, DOS output uses RAW,
printer properties configure the device, and offline output survives for
later delivery. Microsoft [DocumentProperties](https://learn.microsoft.com/en-us/windows/win32/printdocs/documentproperties),
[GetJob](https://learn.microsoft.com/en-us/windows/win32/printdocs/getjob) and
[GetPrinterDriver](https://learn.microsoft.com/en-us/windows/win32/printdocs/getprinterdriver)
were re-read before implementation. Buffer sizes include the trailing
strings; prompts return OK or Cancel, and cancelling preserves the caller's
DEVMODE. These API pages describe the common calling contract, not NT's
spooler architecture.

Network output uses a private provider seam in this lane, to be adapted to
nw1's SMB network-provider contract at merge. UNC targets must never become
local files. Provider failures retain the local spool and delivery position;
provider completion is required before a job is removed. No credentials are
stored in a printer/job record.

Recovery distinguishes boot epochs as well as PIDs. The existing native
boot-status counter and monotonic PID allocation (`proc_prepare`,
`src/kernel/proc/process.c`) provide this without extending the kernel ABI.
Legacy PID records remain readable. Recovery runs on the worker's timed
safety scan as well as at startup, without an idle polling loop. Completed
records are promoted; incomplete application jobs are discarded. Captured
DOS RAW bytes can be recovered after their owner dies. As with a physical
Windows 98 printer, a crash after output but before its checkpoint may
repeat output; exactly-once physical paper delivery cannot be inferred.

The user explicitly authorizes `ASAN_OPTIONS=detect_leaks=0` for this sandbox's
ptrace restriction. Test scripts keep their sanitizer flags and defaults;
the report distinguishes this run from leak checking on an unrestricted host.

The final reverse-channel audit also checked the primary Linux
[IEEE1284 negotiation implementation](https://raw.githubusercontent.com/torvalds/linux/master/drivers/parport/ieee1284.c)
and [nibble/byte operations](https://raw.githubusercontent.com/torvalds/linux/master/drivers/parport/ieee1284_ops.c).
Nibble data maps onto status bits with Busy inverted; AutoFd request and
acknowledgement edges advance a half-byte only after the host acknowledges it.
Byte mode holds data until the same acknowledgement. The capture endpoint
must deliver both negotiated modes, rather than accepting a Device ID request
whose status read then incorrectly reports no data. These are protocol rules,
not copied upstream code; no code is vendored.

Additional round-2 primary-source comparisons:

- Microsoft [SetPrinter](https://learn.microsoft.com/en-us/windows/win32/printdocs/setprinter),
  [SetJob](https://learn.microsoft.com/en-us/windows/win32/printdocs/setjob),
  [JOB_INFO_2](https://learn.microsoft.com/en-us/windows/win32/printdocs/job-info-2),
  [DRIVER_INFO_3](https://learn.microsoft.com/en-us/windows/win32/printdocs/driver-info-3)
  and [DRIVER_INFO_5](https://learn.microsoft.com/en-us/windows/win32/printdocs/driver-info-5):
  expose supported levels with exact string/DEVMODE buffer sizing, a double-NUL
  empty dependent-files MULTI_SZ, Restart and selected-field persistence.
  Unsupported security/scheduling fields fail explicitly instead of succeeding
  without changing anything. Win32 prompts use a real modal USER dialog; the
  native General/Details/Paper/Graphics tabs use the existing toolkit.
- ReactOS's original [CLP record definitions](https://raw.githubusercontent.com/reactos/reactos/master/base/applications/clipbrd/fileutils.h)
  and [Clipboard Viewer file implementation](https://raw.githubusercontent.com/reactos/reactos/master/base/applications/clipbrd/fileutils.c):
  C350 uses packed 89-byte records, C351/C352 use 172-byte wide-name records.
  CLP stores WMF bits and BITMAP descriptor/bits, not live pointer values.
  The independent implementation preserves byte formats, wraps raw WMF for the
  internal transport and converts Win16/Win32 bitmaps to DIB before clipboard
  replacement. A device bitmap without a needed palette is rejected, because
  its colours cannot be reconstructed. Owner-display callbacks have no durable
  representation; Save reports unsupported when no fallback format exists.
  The code is independently written; no upstream source was vendored.

Final toolkit review covers Print, nested Properties, Page Setup, all four
Properties tabs, queue, offline state, Add Printer, text, WMF, palette and a
foreign bitmap. It caught a clipped Submitted column; column widths now fit
the queue canvas. PNGs and their hashes are in the round-2 frame directory
listed in the implementer report. Tiny bitmap/metafile fixtures retain their
natural dimensions; exact pixels are also asserted in the host fixtures.

The CLP ANSI registered-name audit follows ReactOS's RegisterClipboardFormatA
call and the existing CiukiOS clipboard ACP (CP1252). C350 names therefore
use the shared ACP decoder before UTF-8 registration; they are not treated as
already UTF-8. Export uses the wide-name variant for non-ASCII names.
