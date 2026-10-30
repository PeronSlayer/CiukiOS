# Local DOS drive identity (fx-dosdrive)

The desktop C: is the private FAT volume, and D:/E: remain protected host
views. File operations continue through the unified IFS and its sec-k05
object gates. A local disk identity must not enable raw host-sector access.

## Sources and implementation decision

- [RBIL AH=32h](https://www.delorie.com/djgpp/doc/rbinter/id/35/27.html),
  [DPB layout](https://www.delorie.com/djgpp/doc/rbinter/it/95/13.html), and
  [extended DPB](https://www.delorie.com/djgpp/doc/rbinter/it/87/17.html).
- [RBIL CDS layout](https://www.delorie.com/djgpp/doc/rbinter/it/43/16.html):
  bit 15 describes the network redirector and bit 14 the physical drive.
- [RBIL 4408h](https://www.delorie.com/djgpp/doc/rbinter/id/02/29.html),
  [4409h](https://www.delorie.com/djgpp/doc/rbinter/id/03/29.html),
  [440Eh](https://www.delorie.com/djgpp/doc/rbinter/id/19/29.html), and
  [AH=1Ch](https://www.delorie.com/djgpp/doc/rbinter/id/02/26.html).
- [RBIL 7302h](https://fd.lod.bz/rbil/interrup/dos_kernel/217302.html),
  [110Ch](https://www.delorie.com/djgpp/doc/rbinter/id/33/43.html), and
  [122Bh](https://fd.lod.bz/rbil/interrup/dos_kernel/2f122b.html).
- [FreeDOS K2043 dispatcher](https://github.com/FDOS/kernel/blob/ke2043/kernel/inthndlr.c),
  [DOS functions](https://github.com/FDOS/kernel/blob/ke2043/kernel/dosfns.c),
  [IOCTL](https://github.com/FDOS/kernel/blob/ke2043/kernel/ioctl.c), and
  [pathname routing](https://github.com/FDOS/kernel/blob/ke2043/kernel/newstuff.c).
  The repository's SHA-pinned K2043 source archive is the implementation
  oracle. Its `get_dpb()` rejects redirected drives; simply clearing CDS
  bit 15 would send file and raw-sector requests into the guest FAT driver.
- Windows 98 Resource Kit, `wrkc29_2.htm`, “Redirectors and Installable
  File System Manager”, and chapter 28: IFS Manager selects the local or
  remote provider. A provider callout alone does not make a disk remote.
  The owner's local text was read without copying it into the repository.

The fork distinguishes IFS transport using CDS's IFS byte (offset 51h,
value 2), while publishing physical/local flags (4000h). Native file and
raw-sector routing retains the same ownership checks. Query DPBs live in
resident kernel storage, are validated at binding, and describe the mounted
volume rather than the bootstrap disk. The direct channel answers only
owned-drive queries; genuine floppy and other unowned calls remain upstream.

## Installer investigation

The exact pinned `doom19s.zip`, `htic_v12.zip`, and `quake106.zip` archives
were inspected as local research input. Their LZEXE 0.91 load modules were
decoded in scratch storage using the algorithm documented by
[UNLZEXE](https://github.com/mywave82/unlzexe/blob/master/unlzexe.c).
No installer bytes are part of this change.

De-ICE 1.2 selects the requested drive with AH=0Eh (load-module offset
1F14h), confirms it with AH=19h (1EFCh), and checks free space with AH=36h
(2071h). Its `getcwd` constructs the drive character from AH=19h plus 'A'
(4239h), appends `:\\`, then calls AH=47h (1FFAh). An AH=1Ch wrapper
exists at 2052h but is not called by that drive-validation sequence.
De-ICE 1.4 has equivalent wrappers (AH=19h at 1096h, AH=0Eh at 10B0h,
AH=1Ch at 1339h, AH=36h at 135Ah). No AH=32h instruction was found in
either decompressed executable. Exact causal confirmation of the displayed
question mark requires the original installer input path; the query
regression exercises the identified selection/free-space/getcwd sequence.

The archives' DAT members specify rooted paths (`\DOOMS`, `\HERETIC`,
`\QUAKE_SW`), without a drive prefix. The drive character therefore comes
from the installer/runtime, not the DAT configuration. The three outer
archives matched the size and SHA-256 pins in `config/dos-titles.json`.

## Binding and routing

The private final-bind record reuses the previously reserved bytes A8h–AFh:

| Offset | Value |
| --- | --- |
| A8h | Far pointer to resident query DPBs in kernel data |
| ACh | Count, 26 |
| AEh | Stride, 61 bytes (K2043 extended DPB) |
| B0h–CFh | Existing direct-call claim bitmap, unchanged |

The adapter verifies dimensions, conventional-memory and segment bounds,
writability, kernel-data ownership, and disjointness from SDA, LoL, CDS,
SFTs, root PSP, driver/text, NLS, bind record and device headers. A backend
without drive ownership may omit the bank; activating the live IFS without
it fails closed. The bank uses 1,586 guest bytes; no memory limit changes.
Unowned DPBs, including the floppy, keep their contents except the next
pointer needed to link managed DPBs into the same List of Lists chain.

The fork's operational `CDSREDIR()` predicate recognizes the IFS byte as
well as genuine network flags. Path/file routing and exclusion from the
guest FAT/raw-sector backend use that predicate. The published CDS flags
are 4000h, and a CDS points at its corresponding query DPB. IOCTL handle
queries mask the internal SFT transport bit without changing the SFT.
The internal 122Bh IOCTL route delegates to the same direct query handler
and copies query results back to its caller.

110Ch now returns the RBIL AL=sectors/cluster, AH=media convention. K2043's
7303h consumer masks the media byte, matching its existing 36h consumer;
this prevents the old F8xx-sized-cluster bug without dropping the media ID.
The direct 1Bh/1Ch paths return a pointer to the DPB's media byte.
FAT32 DPBs retain real extended geometry and the active-FAT/mirroring flags;
legacy allocation calls scale cluster counts to their 16-bit interface.
An unfinished FAT free-space census remains unknown in the DPB.

## Query audit and verification

This matrix covers the DOS drive-query families in the K2043 dispatcher
and its 11xxh/12xxh interfaces, including previously unsupported interfaces.
It describes intended/source-audited behavior; execution coverage follows
the table. It does not claim that the full Windows 98 LFN API exists.

| Query | C: private local FAT16 | D: protected local system view | Genuine guest floppy |
| --- | --- | --- | --- |
| 21h/0Eh, 19h | Select C:; current=2; native LASTDRIVE result | Select D:; current=3 | Original selection/current-drive logic |
| 21h/1Bh, 1Ch | Actual/scaled allocation geometry; DS:BX -> F8h | View geometry; FAT media descriptor; no write authority | Original BPB/media query; no-media result unchanged |
| 21h/1Fh, 32h | AL=0, resident query DPB, real geometry | AL=0, view DPB; FAT32 extension and standard FAT32 sentinels | Original physical DPB/media checks |
| 21h/36h | Actual/scaled spc, free/total clusters, 512-byte sectors | Same query on protected volume; writes still denied | Original geometry/free-space/no-media behavior |
| 21h/4408h | AX=1 fixed | AX=1 fixed for system disk | Original removable answer AX=0 |
| 21h/4409h | DX=0200h: local, direct I/O prohibited | Same; read-only enforced separately | Original device attributes; bit 12 clear |
| 21h/440Eh | AL=0, one logical assignment | AL=0 | Original driver mapping (including A:/B: aliases) |
| 21h/4400h, 440Ah (file handle) | Local result; internal IFS/SFT transport flag masked | Same for authorized open files | Original SFT/device behavior |
| 21h/440Dh, 4411h (generic device queries) | Upstream unsupported-drive/function result; no raw driver binding | Same; cannot reach a host block driver | Original physical driver's supported subfunctions |
| 21h/47h | Native CDS path, without drive or initial slash | Native CDS path of protected view | Original CDS path/media behavior |
| 21h/52h, 2Fh/1217h | Physical/local CDS 4000h, IFS byte 2; query DPB in LoL chain | Same local flags and view DPB | Original physical CDS/DPB; chain link retained |
| 21h/5F02h, 5F05h; 2Fh/111Eh, 111Fh | Not a network assignment | Not a network assignment | Not a network assignment |
| 21h/60h, 2Fh/1123h | Native local canonical path; 1123h chains as before | Local canonical path; IFS path access remains gated | Original canonicalization |
| 21h/6900h (volume ID) | Existing K2043 unsupported-function result on IFS | Same existing unsupported-function result | Original block IOCTL 0866h |
| 21h/71A0h (LFN volume info) | K2043 unsupported LFN result | Same | Same |
| 21h/7302h | Extended DPB copy; CX<63 -> DOS 24; SI signature controls pointer fields | Same, with protected view geometry | Original K2043 extended DPB |
| 21h/7303h | Existing K2043 extended-space path over 110Ch, spc masked to AL | Same; read-only policy unchanged | Original K2043 extended-space path |
| 2Fh/1100h | Original network-redirector installation result, unchanged | Same | Same |
| 2Fh/110Ch | AL=spc, AH=F8h, BX=total, CX=512, DX=free | View geometry/media, no write authority | Unowned call chains unchanged |
| 2Fh/122Bh, BP=4408h/4409h/440Eh | Same local query as 21h, on a DOS internal stack | Same local query | Original driver path |
| Other 2Fh/11xxh and 12xxh queries | Original chaining/services; no network assignment introduced | Same; existing object-gated file calls retained | Original services |

For a unified removable view E:, local identity is the same, 4408h reflects
the native removable flag (AX=0), geometry/media come from that mounted
volume, and the existing read-only identity gate remains in force. A
non-FAT read-only provider has no native FAT geometry: its compatibility
DPB has zero clusters and the existing zero-free-space result. No FAT
format or writable disk is implied for a CD/ISO provider.

Mutating drive controls are not queries: JOIN/SUBST, volume-ID changes,
format/parameter writes and 7304h remain upstream/unsupported for managed
views. INT 25h/26h and 7305h retain the sec-k05 failure paths with unchanged
buffers. BIOS INT 13h remains confined to the VM's private provider.

Host coverage includes the production file API and live native IFS over
FAT/VFS, all named direct queries, a directory-creation sequence, DPB/CDS/
LoL links, real FAT32 D: geometry, protected D:/E: object gates, unknown
and floppy call chaining, 110Ch media, and 7302h buffer validation. The
assembly H57 suite adds real-dispatcher queries and the De-ICE sequence;
it assembles, but its new execution is blocked by the sandbox's Open
Watcom failure. The original-installers' question-mark defect is not yet
causally closed. See `build/codex/fx-dosdrive-report.md` for exact commands,
non-zero results and remaining qualification work.
