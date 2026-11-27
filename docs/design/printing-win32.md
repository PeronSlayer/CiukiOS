# Win32 printing (G31)

## Point and Print implementation status

The accepted [fx-pointprint design](printing-point-and-print.md) covers
downloaded Windows 95/98 printer packages. Round 2 has session-bound native
discovery and tested SMB driver-share copy/staging components. Round 3 adds
private native source descriptors and a native staging adapter; the printer
INF/model/media planner and native source-media/SZDD/CAB staging path now have
component coverage. Round 6 adds typed, inert HKR AddReg records and their
complete staging binding. Round 7 adds immutable PE/NE inspection and import-graph
validation against an explicit host export oracle. Round 8 connects sealed
staging to complete immutable package snapshots and manifest revalidation,
without reopening checked files during graph inspection. The same handoff now
accepts explicitly bound native INF/layout/media inputs, including source
cabinets. A common user-mode preparation controller now owns discovery,
displayed-metadata consent, native copy/media snapshots and cancellation; the
Printers wizard uses it for actual discovery and copy confirmation. Its
model-only path now selects an INF from local/mounted media, with source retry
and the same immutable package outcome; no Win32 installation API is added. These
components do not install or execute downloaded files. The printer DDI, registry installation and Win32/native dispatch
through an installed vendor driver remain open. The native-driver boundary
below still describes the connected runtime.

The private local-source/controller interface also accepts explicit disk-ID
roots for simultaneously mounted media. It binds the canonical root map,
checks declared removable tags independently of per-file subdirectories, and
separates same-named cabinets on different disks; it also decodes linked
cabinet sets whose later cabinets are named by link and declared by the plan or
adjacent. This is byte preparation; the wizard still collects one INF root. Interactive media swapping, disk-set
UI collection and native removal/namespace lifetime qualification remain open.

The wizard now also covers Windows 98's "Insert Disk" situation (Retry, Browse,
Cancel) over the disk-ID map, a plan disk table that locates continuation
cabinets on other disks, KWAJ source files and the "Enter Network Password"
answer for a denied share (continuation 15 of printing-point-and-print.md). Native
removal/namespace lifetime qualification and the rest of P1/P3-P8 remain open.

## fx-bc review fixes

Raster and text EMFs share physical-page header generation. The selected
point dimensions determine `rclFrame` in .01 mm, independently of truncated
96-dpi raster pixels; `szlDevice` retains pixel geometry. Physical millimeter
caps use the selected point dimensions as well. Each page captures its own
paper and orientation, including ResetDC between pages. Letter, Legal and A4
work in both orientations; supported custom sizes retain the same invariant.
Explicit PostScript EMF jobs contain EMF bytes without a RAW PostScript prefix.

The common worker pins each delivery route before output, so SetPrinterA/W
levels 2 and 5 cannot apply a prior byte offset to a new port. Current
[verification and sanitizer limits](../validation/fx-bc-pr.md) supersede the
historical round-2 evidence below.

## fx-bc update — round 2

[Validation](../validation/fx-bc-pr.md) supersedes the G31 gaps recorded below.
Non-PostScript GDI printer DCs default to EMF: tiled raster records for PCL,
text records for Generic Text. PostScript and explicit RAW stay RAW. Conversion
runs in the shared background worker and a bad page cannot partly print.
This is a private sequence of standard EMFs, not foreign SPL-file import.

DeviceCapabilitiesA/W report the supported paper, copies, orientation and
logical resolution. GetPrinterDriverA/W pack levels 1, 2, 3 and 5, including
proper double-NUL dependent-file lists. GetJob/EnumJobs A/W provide levels 1
and 2, exact buffer sizes, owner/machine/time/page metadata, datatype, byte size
and a DEVMODE. GetPrinter level 2 also includes its DEVMODE. Installed UNC
connections enumerate with NETWORK attributes and can be opened by UNC name.

DocumentPropertiesA/W now display a real USER modal Paper properties dialog,
return OK/Cancel, preserve output on Cancel and merge only selected DEVMODE
fields. AdvancedDocumentProperties and PrinterProperties use the same path;
DM_UPDATE and SetPrinter levels 2/5 persist supported native settings under
the configuration lock. Unsupported driver options fail explicitly. ResetDC
preserves the DC handle, resets drawing/saved state and rejects an open page.
The supported native drivers report their actual capabilities; vendor Windows
printer-driver DLL loading is outside the established native driver model.

Win32 publishes boot-aware owner and optional details records before the final
job rename. W32R_PROCESS_OWNER's existing reply returns the current native boot
counter in disposition; the new W32R_PRINT_NOTIFY=27 rings only the broker's
own session queue. Neither request can choose another queue or signal target.
Published jobs and queue/config controls notify immediately. The kernel syscall
ABI is unchanged; public SDK records and the new RPC constant have literal ABI
oracle checks, and the generated API reference is refreshed.

WORK_OFFLINE, printer pause/purge and job pause/resume/restart/cancel/delete
share the native queue. Network transmission is supplied by nw1 through the
[private transport seam](printing-network-provider.md). The existing scalar
GDI engine bounds printer surfaces and the native EMF player reports unsupported
external records. Original applications, physical output and the merged network
provider require lead runtime qualification; host tests make no such claim.

## Reference behaviour and implementation decision

The Windows 98 Resource Kit, chapter 11, `wrkc11_1.htm` (local reference at
`build/rskt`), describes shared 32-bit background printing for Win32 and DOS,
EMF spooling for non-PostScript printers and RAW PostScript spooling. The shared
native spool queue is the authority for installed printers, defaults and jobs.
Win32 must never report a successful document when no queue entry exists.

Microsoft's [GDI printing sequence](https://learn.microsoft.com/en-us/windows/win32/printdocs/using-the-gdi-print-api)
uses CreateDC, StartDoc, StartPage, EndPage and EndDoc, with AbortDoc discarding
the document. [RAW printing](https://learn.microsoft.com/en-us/windows/win32/printdocs/sending-data-directly-to-a-printer)
uses OpenPrinter, StartDocPrinter, page delimiters and WritePrinter.
[EnumPrinters](https://learn.microsoft.com/en-us/windows/win32/printdocs/enumprinters)
requires packed output records and strings, precise required-buffer reporting,
and local printer enumeration at levels 1, 2, 4 and 5.

The existing scalar GDI engine already renders text, shapes and DIBs; G31 adds
printer-owned monochrome page surfaces and exports printer lifecycle functions.
Output goes through the same persistent spool protocol as native applications.
The initial renderer uses a bounded 96 DPI monochrome page and native raster
spool data. It does not implement Windows printer driver DLL loading, EMF spool
files, network print providers or colour/driver-specific DEVMODE options. These
remain explicit compatibility gaps rather than successful placeholders.

Windows pointer-containing SDK layouts retain the i386 ABI. State transitions
reject invalid ordering and abort incomplete documents when the DC/handle is
released. Queue errors propagate as Win32 failures. Enumeration supports ANSI
and Unicode entry points using the same installed native printer state.

## Delivered Win32 boundary

`winspool.drv` forwards its implemented exports to the original GDI producer;
there is one process-local handle table and the shared on-disk queue at
`/WINDOWS/SPOOL`. The compatibility file service protects `/System` against
Win32 writes, which is why the queue belongs to the existing writable Windows
compatibility tree. No kernel syscall or service ABI is added.

The facade implements local EnumPrinters/GetPrinter levels 1, 2, 4 and 5,
default-printer selection, RAW document streaming, per-printer pause/resume/purge,
GetJob/EnumJobs levels 1/2 and SetJob pause/resume/cancel/delete. Output buffers
include records and strings with an exact byte requirement. ANSI and Unicode
job queries capture the job, optional details and datatype once per request;
sizing and packing consume that same private snapshot. Worker completion or
slot reuse cannot enlarge a previously sized output record. The snapshot
does not make separate spool files an atomic cross-file transaction.
Unknown network/provider flags and other levels
return explicit failures. [EnumPorts](https://learn.microsoft.com/en-us/windows/win32/printdocs/enumports)
(fx-is5boot; the InstallShield 5 engine imports `EnumPortsA`) lists, for the
local server only (NULL or empty name; any other name is ERROR_NOT_SUPPORTED as
for EnumPrinters), the native queue's output devices `/dev/lpt0` to
`/dev/lpt2` at levels 1 and 2 with exact sizes, spelled as PRINTER_INFO_2/5
report `pPortName` so a program can match the two. Level-2 records name the
`CiukiOS native` monitor, `Printer Port (LPTn)` and PORT_TYPE_WRITE. Print to
file names a path, not a port, so no `FILE:` entry is invented. See Microsoft's [EnumJobs](https://learn.microsoft.com/en-us/windows/win32/printdocs/enumjobs)
and [SetJob](https://learn.microsoft.com/en-us/windows/win32/printdocs/setjob).

GDI printer DCs use 96 DPI logical monochrome pages. PostScript uses the
selected physical PageSize. PCL emits standard 100 DPI raster data with nearest
resampling to preserve the physical page dimensions, plus Letter/Legal/A4 and
orientation commands. Generic Text Only places TextOut characters on an 8 by 16
logical-pixel grid; it does not render
graphics or font-dependent text metrics. Pages share the normal scalar GDI
surface and object lifetime. StartDoc returns the reserved native job identifier,
matching [StartDoc](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-startdoca).
DEVMODEA/W support orientation, Letter/Legal/A4/custom paper dimensions and copies;
other scaling and driver-specific options remain unsupported. Output-file paths
are resolved by GetFullPathName and translated to native UTF-8 paths before the
native worker receives them.

Data and metadata are flushed before publication. The configuration writer uses
the native exclusive `config.lock` directory and owner PID file, then the same
`printers.tmp`/`printers.bak` replacement sequence. Existing locks fail busy;
stale-lock reclamation is owned by the native implementation. Open incomplete
jobs are removed when a handle/DC closes or GDI detaches normally. Abrupt process
death can leave an unpublished directory and requires later queue recovery.

Remaining Win32 compatibility gaps: EMF spooling; Windows printer DLL loading;
DeviceCapabilities, DocumentProperties and GetPrinterDriver; ResetDC/SetAbortProc;
network printer providers; JOB_INFO levels above 1 and job-property edits;
printer-specific colour, duplex, bin, resolution and font options; accurate
Generic Text Only proportional font/alignment/clipping; timestamps/username/page
counts in JOB_INFO_1 (unknown fields are zero/empty); abrupt-death cleanup of
unpublished spool directories. Hardware output and original applications need
lead validation; host tests prove shared queue/worker behaviour and raster data,
not physical printer compatibility.

The [HP PCL5 technical reference](https://www.hp.com/ctg/Manual/bpl13210.pdf),
chapter 15, Raster Graphics Resolution (printed page 15-7 / PDF page 314), lists
75/100/150/200/300/600 DPI. The renderer therefore emits 100 DPI instead of
sending unsupported 96 DPI. The [Adobe PostScript Language Reference](https://www.adobe.com/jp/print/postscript/pdfs/PLRM.pdf),
section 6.2, defines PageSize media selection through setpagedevice. PCL custom
paper selection and physical printer unprintable margins require qualification.
