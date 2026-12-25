# Windows 98 DOS Box long filenames (fx-lfn)

## fx-doslongpath amendment (2026-11-28)

Every 71xxh path input and output, 7160h CL=01h included, is limited by MAX_PATH
(260 bytes with the NUL); the 67-byte CDS limits only 713Bh and SUBST creation; a path
over its limit is DOS error 3 with the caller's buffer unchanged. Sources and evidence:
[fx-doslongpath.md](fx-doslongpath.md).

## Amendment 5 investigation (2026-10-30)

The [Microsoft LFN specification, section 6.1](https://www.karry.cz/download/longfilename.pdf)
and [RBIL 716Ch](https://fd.lod.bz/rbil/interrup/dos_kernel/21716c.html)
require a missing action-12h target to be created (CX=2), and an existing
target to be replaced (CX=3). Retain Amendment 4's distinction rather than
recreating a newly created read-only file. [RBIL AH=40h](https://fd.lod.bz/rbil/interrup/dos_kernel/2140.html)
defines a zero-byte write as resizing to the current file position; seeking
back to zero must then write the reserved file's beginning. The owner's
Windows 98 Resource Kit `wrkc28_5.htm`, “Installable File Systems,” describes
DOS requests through IFS/VFAT and the shared VCACHE. This is a single native
file and allocation chain throughout create, preallocation, write and close.

Investigate the reported 60 MiB replay corruption with the actual fork,
adapter, native FAT and capacity-drain path. Report contiguous unexpected
byte ranges and values before asserting on replay data, so a recurrence
identifies the damaged offsets. Do not infer a production fix from a
sanitizer exit or remove any Amendment 4 correction to obtain a passing run.

The pinned FreeCOM 0.85a source archive's `cmd/copy.c:377-404` confirms
seek-to-source-length, zero-byte truncate/extend, rewind, buffered copy,
final truncate and ordinary close; the same sequence is in
[upstream FreeCOM](https://github.com/FDOS/freecom/blob/master/cmd/copy.c).
Add a real-fork 716Ch action-12h replacement of a pre-existing 32 KiB
destination to the 60 MiB test, plus a native boundary test of action-12h
creation and replacement with position-dependent data and a partial final
sector. Poison read buffers before replay verification.

In this sandbox the original COPY, both single-hunk comparisons (old
truncate condition, old OEM conversion), and the new replacement COPY all
verify the complete 62,914,560-byte range as 0x5A. No damaged offset was
observed and no production correction is justified by these runs. The full
H57 replay exits nonzero because LeakSanitizer cannot inspect processes;
the later H61/Quake stages are not reached. The file-API script completes its
functional checks, including the new patterned-data tests in both provider
modes, then encounters the same LSan failure. These are incomplete acceptance
results, not passing qualifications. Exact commands and remaining diagnosis
are recorded under “Round 2” in `build/codex/fx-lfn2-report.md`.

## Sources and implementation decision

Sources checked on 2026-10-30. RBIL and the Resource Kit were read before
implementation; the historical draft was compared during final verification:

- [RBIL Windows 95 LFN interface index](https://fd.lod.bz/rbil/interrup/dos_kernel/2171.html)
  and its linked per-function register and record definitions, especially
  [FindFirst](https://fd.lod.bz/rbil/interrup/dos_kernel/21714e.html),
  [extended open](https://fd.lod.bz/rbil/interrup/dos_kernel/21716c.html),
  [handle information](https://fd.lod.bz/rbil/interrup/dos_kernel/2171a6.html),
  [time conversion](https://fd.lod.bz/rbil/interrup/dos_kernel/2171a7bl00.html),
  and [alias basis](https://fd.lod.bz/rbil/interrup/dos_kernel/2171a8.html).
- Microsoft Windows 98 Resource Kit, chapter 28, “Installable File Systems”
  (`wrkc28_5.htm`, owner's read-only extracted text): DOS requests use IFS
  Manager and VFAT; long names and aliases describe the same on-disk file.
- Microsoft's *Long Filename Specification*, version 0.5,
  [published white paper mirror](https://www.karry.cz/download/longfilename.pdf),
  sections 3.2 and 6 (pages 9–10 and 15–19): one namespace, automatic aliases,
  and register-based INT 21h calls with explicit search handles. This early
  draft's 48-character limit and dash suffix differ from shipped Windows;
  the later Resource Kit/RBIL and native FAT contract govern those details.

The existing fork already offers a claimed-AH direct channel before its
upstream INT 21h dispatcher. Claim AH=71h there and leave the short-name
dispatcher and redirector unchanged. Native VFS/FAT remains the only name
store and the authority for alias collisions. LFN opens must publish ordinary
guest JFT/SFT entries so short-name read/write/dup/close/EXEC paths retain
their existing bookkeeping. Current directories remain short paths in the
guest CDS; LFN queries resolve their native long components. Searches have
explicit PSP-owned handles and retain the existing host-view object gates.
No new public SDK or syscall ABI is needed.

The native namespace uses UTF-8; the fork's pinned DOS personality uses
CP437. Convert at the boundary, including conversion flags on enumeration.
FILETIME conversion uses the system time-zone rules when linked, with UTC
in isolated host fixtures without a zone provider.

[71AAh](https://fd.lod.bz/rbil/interrup/dos_kernel/2171aabh00.html)
creates a SUBST association in an unused guest CDS. K2043's `newstuff.c`
already resolves CDSSUBST and its root offset for the short-name dispatcher.
Store its existing physical short-path representation there, and resolve
LFN paths against that same CDS, clamping `..` at the substituted root.
Query returns the native long root; termination retires only that association.
Existing mounted drive letters cannot be replaced. The source view's gate
and read-only policy follow the backing drive, including through SUBST.

## Amendment 1 implementation decisions (2026-10-30)

The Microsoft [LFN specification](https://www.karry.cz/download/longfilename.pdf)
section 6.1 assigns creation/replacement attributes to the same open operation.
The native FAT owning-entry publication carries replacement attributes and
zero length together. Only the LFN open entry point adds DOS archive defaults,
alias hints and access-date updates; the existing short-name API stays unchanged.
[RBIL 716Ch](https://fd.lod.bz/rbil/interrup/dos_kernel/21716c.html)
defines mode 4 as suppressing access-date updates and DI as a numeric-tail hint.
FAT tries that tail before its existing collision allocator.

[RBIL 7141h](https://fd.lod.bz/rbil/interrup/dos_kernel/217141.html) applies
SI=1 attribute filtering to literal names too. [FindFirst](https://fd.lod.bz/rbil/interrup/dos_kernel/21714e.html)
separates allowable CL from required CH; CL allowing volume labels must not
exclude ordinary files. CL=0 truename is syntactic and accepts a missing final
component; existence-dependent name conversion belongs to CL=1/2.
Microsoft's [published LFN API description](https://patents.google.com/patent/US6286013B1/en)
contains the explicit FindFirst matching formula, nonvalidating CL=0
canonicalization, the alias-hint flag, access-date suppression and the
no-buffering/commit contracts. These are the primary API description; RBIL
supplies the later register/record details.

For unbuffered handles, request-scoped reads bypass the VM sector read
cache and writes will commit before success. The shared native block cache
remains coherent and in use; no claim of physical block-cache bypass is made.
This implements the no-buffering and commit flags of 716Ch at the VM boundary.
The Resource Kit `wrkc28_5.htm` describes the shared VFAT/VCACHE model; it does
not equate flushing with bypassing a cache.

ANSI conversion uses Microsoft's [CP1252 mapping](https://www.unicode.org/Public/MAPPINGS/VENDORS/MICSFT/WINDOWS/CP1252.TXT),
including U+0192 to 83h. OEM conversion retains the existing CP437 table.
Read-only handle information exposes the provider node ID and the existing
volume identity (NTFS boot serial; CDFS PVD identity), XOR-folded to 32 bits for
the DOS serial field. The [upstream NTFS boot layout](https://github.com/torvalds/linux/blob/master/fs/ntfs3/ntfs.h)
places the 64-bit volume serial at 48h. The [Microsoft CP437 mapping](https://www.unicode.org/Public/MAPPINGS/VENDORS/MICSFT/PC/CP437.TXT)
is the OEM conversion oracle.

## Amendment 4 boundary corrections

The pinned [Microsoft CP437 map](https://www.unicode.org/Public/MAPPINGS/VENDORS/MICSFT/PC/CP437.TXT)
applies to ordinary redirector paths and SFT/DTA aliases as well as 71xxh.
Decode FN1/FN2 before native lookup; encode native alias code points before
constructing guest 8.3 fields. The CDS remains the same OEM short path.

[716Ch](https://fd.lod.bz/rbil/interrup/dos_kernel/21716c.html) action 12h
creates a missing file (CX=2) or replaces an existing file (CX=3). Creation
must not run the replacement transaction against its newly set read-only
attribute. Bit 13 suppresses INT 24h; with it clear, both DIRECT and LOCAL
driver calls can return CRITICAL. The direct driver keeps its original iregs
untouched across the kernel's INT 2Fh/1206h callback and rebuilds Retry from
that frame. Nested AH=59h calls may overwrite the shared driver call record.

Handled LFN errors publish the code, class, action and locus into the existing
SDA before returning, because the direct hook precedes FreeDOS's error
epilogue. [AH=59h](https://fd.lod.bz/rbil/interrup/dos_kernel/2159_bx0000.html)
then reads the same extended cause, including sharing errors. Missing
directories in 713Ah/713Bh use path-not-found (3), consistent with the
[ordinary CHDIR contract](https://fd.lod.bz/rbil/interrup/dos_kernel/213b.html).
An ordinary FindFirst cannot evict a live explicit LFN search and must release
its newly retained directory when that bank is full.

Read-only provider nodes carry UTC FILETIMEs. NTFS reads authoritative
$STANDARD_INFORMATION creation/modification/access fields, as laid out in
[upstream ntfs3](https://github.com/torvalds/linux/blob/master/fs/ntfs3/ntfs.h)
at offsets 00h/08h/18h; index copies are not authoritative. CDFS uses the
recording time and signed 15-minute UTC offset from
[ECMA-119, second edition, 9.1.5](https://ecma-international.org/wp-content/uploads/ECMA-119_2nd_edition_december_1987.pdf).
Zero/invalid optional ISO dates remain unavailable. VFS projects supplied
times into its local FAT calendar for DOS-format handle, find and path
metadata, with out-of-range dates saturated to 1980..2107. DOS-format times
retain two-second write-time resolution and date-only access. Native entries
also retain the provider's original UTC values so 71A6h and FILETIME-format
714Eh preserve the full precision and range without a packed-DOS round trip.
These structures are internal provider interfaces; no syscall or SDK ABI changes.

## Service matrix

| INT 21h service | Native IFS behavior |
| --- | --- |
| 7139h/713Ah/713Bh, 7147h | Create/remove/change directory and return long CWD; the guest CDS holds the real short path. |
| 7141h | Exact deletion or explicitly requested wildcard deletion, allowable/required attributes, directories excluded. |
| 7143h, BL=0–8 | Attributes, allocated size, write/access/creation dates and creation hundredths through native metadata. |
| 714Eh/714Fh/71A1h | 318-byte FindData, long names and real aliases, OEM conversion flags, DOS or FILETIME stamps, explicit PSP-owned search handles, close/exit reclamation. |
| 7156h | Native file/directory rename; cross-drive error 17. |
| 7160h, CL=0/1/2 | Canonical syntax, actual short path or actual case-preserving long path; CH=80h preserves the SUBST letter. |
| 716Ch | Native open/create/replace and ordinary guest JFT/SFT publication; sharing/access/inheritance, no-critical-error and synchronous modes. Unbuffered opens enforce sector-sized/positioned transfers and durable writes. DI selects the first numeric tail attempted; collisions fall back to the native allocator. Reads bypass the VM sector read cache; the shared native block cache remains in use. |
| 71A0h | FAT/CDFS/NTFS name as applicable, case-preserving/Unicode/LFN flags, 255-character component and 260-byte DOS path buffer limits. |
| 71A6h | 52-byte handle information, native identity, size, serial and dates. |
| 71A7h | Both FILETIME/DOS directions, range/calendar validation and the system time-zone rules. |
| 71A8h | The native FAT alias basis without a collision tail; directory-entry or dotted format, ANSI/OEM/UCS-2 boundaries. |
| 71AAh, BH=0/1/2 | Create/terminate/query a guest-CDS SUBST association; protected drive letters cannot be replaced. |

716Ch also recognizes the guest character-device chain, using the pinned
K2043 `DeviceOpenSft` representation. Ordinary NUL/CON handles stay in the
guest device dispatcher and cannot become native files. A third-party
character driver requiring an OPEN request receives documented error 7100h
so the caller can use the old DOS open API and its driver callback.

7142h has no assigned LFN service in the published interface; it and unknown
selectors return CF=1/AX=7100h. The historical fx-dosdrive record's statement
that 71A0h is unsupported is superseded for active native IFS views by this
change. An unowned genuine guest A:/B: retains its original fork/driver
path; any FAT removable view mapped through the IFS uses the same LFN
services and retains its existing read-only or writable policy.

The native boundary tests exercise real FAT bytes, collision aliases, ordinary
SFT transfers, explicit search exhaustion and PSP cleanup, CDS/SUBST roots,
metadata, Unicode basis generation, calendar/time-zone conversions, protected
host-view traversal/filtering and denial through a SUBST alias. The H57 COM
adds the actual short-name dispatcher, ordinary duplicate/close and X: SUBST
access to the same native files. Assembly alone does not establish execution.

## Amendment 2: failure attribution (2026-10-30)

The shared IFS error exit already stores the original AX and translated DOS
error for direct LFN calls, but its `!direct` guard left their names empty.
H61's parser additionally accepted only 11xxh. LFN errors now extract a leaf
from the original registers, following [RBIL 716Ch](https://fd.lod.bz/rbil/interrup/dos_kernel/21716c.html)
(DS:SI), [7143h](https://fd.lod.bz/rbil/interrup/dos_kernel/217143.html)
and [714Eh](https://fd.lod.bz/rbil/interrup/dos_kernel/21714e.html) (DS:DX).
Both APIs use the same eight-entry failure table, twelve-byte OEM leaf
preview and bounded serial sampling. Handle calls use JFT/SFT names;
FindNext uses its PSP-owned search pattern. Nameless, invalid-handle and
unreadable-pointer requests retain their function/error without a stale name.
H61 accepts 11xxh and 71xxh records, including names containing spaces, and
still requires exactly `NOFILE.TXT` with DOS error 2 or 18.

The pinned FreeCOM 0.85a source archive refines the directive's 716Ch
hypothesis: `cmd/type.c:56` calls `devopen`, `lib/devopen.c:59` calls
`dos_open`, and `include/lfnfuncs.h:78` maps it to
`sfn_open(getshortfilename(...))`. `lib/lfnfuncs.c:43–61` attempts 7160h
(CX=8001h, DS:SI), then falls back to the input name when it fails. A missing
name can therefore fail first through 7160h before the ordinary short open.
This is source evidence; confirmation on the matching H61 guest remains
subject to the host-build limitations recorded in the Round 3 report.

Execution evidence and unresolved qualifications are recorded in
`build/codex/fx-lfn-report.md`; host results are not hardware evidence.

## Amendment 3: caller frames in upper memory

Research and the production-VM replay on 2026-10-30 isolate the first failure
to `7160h`, `CX=8001h`, `C:\DOSREADY.COM`: FreeCOM's caller frame is at
`D8D8:1C6A` (linear `DA9EAh`), inside the published `C9000h–E0000h` UMB
window. The adapter rejects it as a `direct iregs frame` before the IFS;
later gates fail their serial checks. This explains the frozen IFS counters
and the missing DOSREADY notification, rather than a blocked LFN search.

The pinned FreeCOM archive's `lib/lfnfuncs.c:43–61` supplies the 7160h input
and short-name fallback; `lib/prprompt.c` uses 7147h for the prompt. The
fork's `ciukidf.asm` copies the saved `iregs` from the caller's stack, as
documented in `f3-56-unified-binding.md`. [RBIL 7160h CL=1](https://fd.lod.bz/rbil/interrup/dos_kernel/217160cl01.html)
defines DS:SI input and ES:DI output, including the CH=80h SUBST selector;
[7147h](https://fd.lod.bz/rbil/interrup/dos_kernel/217147.html) returns CWD
without its drive or leading separator. Neither requires a conventional
caller stack. Microsoft's [LFN specification, section 6](https://www.karry.cz/download/longfilename.pdf)
defines register-based interfaces over the shared FAT namespace; the owner's
Windows 98 Resource Kit `wrkc28_5.htm` confirms the IFS/VFAT DOS-access model.
These sources specify interface behavior, not CiukiOS's private gate layout;
the pinned fork is the authority for that layout.

Decision: read a direct call's saved `iregs` with the existing process-memory
validator (conventional memory or the VM's published UMB window), just like
its PSP and JFT. Keep offset-wrap checks, readable-page checks, exact register
and FLAGS comparisons, private driver-stack and return-site checks, and
serial/generation checks. Kernel, driver and local redirector frames retain
their conventional-memory restrictions. No memory limit or UMB range changes.

With that change, the matching production-VM replay reaches `shell_idle=1`
before and after both TYPE commands and displays every line of FDAUTO.BAT.
The final IFS counters are 152 requests, 16 opens/16 closes, zero held
objects and two error-2 records for NOFILE.TXT (7160h and 1116h). The traced
interval contains only 7160h and 7147h LFN calls: no 71A0h volume query or
714Eh/71A1h search lifecycle occurs there. All successful 7160h calls return
the expected uppercase full short path; 7147h at the root returns an empty
string. No LFN output-format change was needed.

The native matrix adds sixteen caller-frame cases, including exact UMB
edges, the real H61 address, denied reads, segment-offset wrap, unpublished
memory, VGA, ROM, EMS and register/FLAGS mismatches. It completes 333 checks
with zero assertion failures. H61's script step passes with its existing
sanitizer configuration. Explicit leak-enabled H61 and the full H57 run
remain non-green because LSan fails at process exit after their functional
checks; the full runner consequently stops before publishing qualification.
The detailed commands, failures and remaining qualification are in Round 4
of `build/codex/fx-lfn-report.md`. No Windows 98 guest or hardware was run.
