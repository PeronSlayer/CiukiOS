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
resident DOS storage (kernel data until fx-dosmem; since then a DOS data
sub-block, in the UMBs with DOS=UMB), are validated at binding, and describe
the mounted volume rather than the bootstrap disk. The direct channel answers only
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
| A8h | Far pointer to resident query DPBs: kernel data, or since fx-dosmem a DOS data `E` sub-block (conventional or UMB) |
| ACh | Count, 26 |
| AEh | Stride, 61 bytes (K2043 extended DPB) |
| B0h–CFh | Existing direct-call claim bitmap, unchanged |

The adapter verifies dimensions, conventional-memory and segment bounds,
writability, kernel-data ownership, and disjointness from SDA, LoL, CDS,
SFTs, root PSP, driver/text, NLS, bind record and device headers. A backend
without drive ownership may omit the bank; activating the live IFS without
it fails closed. The bank uses 1,586 guest bytes; no memory limit changes.
In kernel data those bytes lowered the DOS prompt block below its floor;
fx-dosmem ([fx-dosmem.md](fx-dosmem.md)) allocates the bank at the late
bind as DOS data (UMB arena with DOS=UMB) and the adapter accepts that
sub-block (type `E`, start, size) in conventional or published upper memory.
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
| 21h/440Dh, CL=60h (CH=08h/48h) | Fixed-device attributes, exact mounted FAT BPB; 48h extended packet for FAT32 | Same, with actual FAT32 view BPB | Original driver BPB/default/current behavior |
| 21h/440Dh, CL=66h | Mounted serial, 11-byte label, FAT type | Same query on protected volume | Original media-ID/device errors |
| 21h/440Dh, CL=46h; 21h/6901h | CF=1, AX=5: existing DOS metadata-write policy grants no setter; packet/media unchanged | CF=1, AX=5; packet/media unchanged | Original upstream serial setter |
| 21h/440Dh, CL=67h | Access flag 1 (readable) | Access flag 1; read-only still enforced | Original driver's access flag |
| 21h/440Dh, CL=48h/68h | CF=1, AX=1: fixed disk has no media lock or floppy-media sensing | Same for fixed D: | Original driver's supported media functions |
| 21h/440Dh, CL=4Ah/6Ah, 4Bh/6Bh | CF=1, AX=5: no direct-access lock/unlock authority; physical selectors use BH | Same; no host physical lock | Original upstream driver/lock result |
| 21h/440Dh, CL=41h/61h (and 40h/42h/47h/62h) | CF=1, AX=5; buffer/media unchanged | Same, no host track access | Original driver controls |
| 21h/4411h | Queries 60h/66h/67h advertised; other functions unsupported | Same supported query family | Original physical driver capability query |
| 21h/47h | Native CDS path, without drive or initial slash | Native CDS path of protected view | Original CDS path/media behavior |
| 21h/52h, 2Fh/1217h | Physical/local CDS 4000h, IFS byte 2; query DPB in LoL chain | Same local flags and view DPB | Original physical CDS/DPB; chain link retained |
| 21h/5F02h, 5F05h; 2Fh/111Eh, 111Fh | Not a network assignment | Not a network assignment | Not a network assignment |
| 21h/60h, 2Fh/1123h | Native local canonical path; 1123h chains as before | Local canonical path; IFS path access remains gated | Original canonicalization |
| 21h/6900h (volume ID) | Same 25-byte ID as 440Dh/0866h; BH=0, AL=0; DS:DX output-only; errors returned without INT 24h | Same, read-only | Original block IOCTL 0866h |
| 21h/71A0h (LFN volume info) | Upstream CF=1, AX=7100h, buffers unchanged; no 71xxh API | Same | Same |
| 21h/7302h | Extended DPB copy; CX<63 -> DOS 24; SI signature controls pointer fields | Same, with protected view geometry | Original K2043 extended DPB |
| 21h/7303h | Existing K2043 extended-space path over 110Ch, spc masked to AL | Same; read-only policy unchanged | Original K2043 extended-space path |
| 2Fh/1100h | Original network-redirector installation result, unchanged | Same | Same |
| 2Fh/110Ch | AL=spc, AH=F8h, BX=total, CX=512, DX=free | View geometry/media, no write authority | Unowned call chains unchanged |
| 2Fh/122Bh, BP=4408h/4409h/440Dh/440Eh/4411h | Same local query/control policy as 21h, on a DOS internal stack | Same local query/control policy | Original driver path |
| Other 2Fh/11xxh and 12xxh queries | Original chaining/services; no network assignment introduced | Same; existing object-gated file calls retained | Original services |

For a unified removable view E:, local identity is the same, 4408h reflects
the native removable flag (AX=0), geometry/media come from that mounted
volume, and the existing read-only identity gate remains in force. A
non-FAT read-only provider has no native FAT geometry: its compatibility
DPB has zero clusters and the existing zero-free-space result. No FAT
format or writable disk is implied for a CD/ISO provider.

JOIN/SUBST and 7304h remain upstream/unsupported for managed views.
The generic mutating controls listed above now fail explicitly with access
denied; this never binds an IFS view to a physical block driver.
INT 25h/26h and 7305h retain the sec-k05 failure paths with unchanged buffers. BIOS INT 13h remains confined to the VM's private provider.

Host coverage includes the production file API and live native IFS over
FAT/VFS, all named direct queries, a directory-creation sequence, DPB/CDS/
LoL links, real FAT32 D: geometry, protected D:/E: object gates, unknown
and floppy call chaining, 110Ch media, and 7302h buffer validation. The
assembly H57 suite adds real-dispatcher queries and the De-ICE sequence;
it assembles, but its new execution is blocked by the sandbox's Open
Watcom failure. Amendment 1 adds media/control packets and the internal
122Bh route to that guest suite; those guest cases also await execution.
The original-installers' question-mark defect is not yet causally closed. See `build/codex/fx-dosdrive-report.md` for exact commands,
non-zero results and remaining qualification work.

## Amendment 1: block controls and media identification

Research checked on 2026-10-30 before implementation:
[RBIL generic block IOCTL](https://fd.lod.bz/rbil/interrup/dos_kernel/21440d.html)
defines categories 08h/48h, the BPB packets, media-ID and access packets.
[AH=69h](https://fd.lod.bz/rbil/interrup/dos_kernel/2169.html) uses the
same 25-byte media-ID record; BH must be zero and errors return without
INT 24h. [71A0h](https://fd.lod.bz/rbil/interrup/dos_kernel/2171a0.html)
returns CF=1/AX=7100h when the LFN API is absent.
The pinned FreeDOS K2043 `kernel/inthndlr.c`, `kernel/ioctl.c` and
`kernel/dsk.c` were read from the SHA-verified archive, including the fork.
Upstream reference: [K2043 dispatcher](https://github.com/FDOS/kernel/blob/ke2043/kernel/inthndlr.c)
and [block driver](https://github.com/FDOS/kernel/blob/ke2043/kernel/dsk.c).
The fork has no 71xxh implementation: its WITHFAT32 dispatcher returns
7100h with carry. Native VFAT support and FreeDOS's separate 74xxh helper
API do not implement the Windows DOS-box LFN API. Leave 71A0h upstream.

48h locks removable media and 68h senses floppy media type; neither is a
Windows volume lock. The actual pairs are
[4Ah/6Ah logical](https://fd.lod.bz/rbil/interrup/dos_kernel/21440dcx084a.html)
and [4Bh/6Bh physical](https://www.delorie.com/djgpp/doc/rbinter/id/10/29.html).
Physical lock/unlock select the drive in BH, logical locks in BL.
Managed views cannot grant exclusive direct access: these lock/unlock
requests return access denied, without changing state; track reads/writes
also return access denied. Fixed views have no removable-media lock or
floppy-media-type facility (48h/68h return invalid function).
INT 25h/26h and 7305h retain their existing sec-k05 refusals.

Device parameters use the mounted volume's boot BPB (25 bytes in category
08h, 53 in FAT32 category 48h), with local device attributes. Queries
serialize with the native VFS and validate the mapped generation.
Both media-ID entry points use the mounted serial, padded label (NO NAME
when absent), and FAT12/FAT16/FAT32 type. Non-FAT providers do not fabricate
a FAT BPB or ID. The access flag means readable, including protected D:.
Existing DOS file/FCB paths deny volume-label writes; serial changes have
no authorized DOS mutation service. Therefore both SET media-ID entry
points return access denied on C: as well as D:, without inspecting or
modifying their packets. Native privileged label controls remain separate.
The existing Windows 98 Resource Kit local text, `wrkc28_5.htm` and
`wrkc29_2.htm`, confirms that IFS Manager selects local and remote providers;
no private book text is copied here.

Amendment 1 host verification covers both production adapters on C:/D:,
all listed controls, exact packet bounds and BPB bytes, default-drive
selection, invalid input/guest memory, zero-write refusals, native label
changes/removal, stale-generation AH=69h without INT 24h, and byte-exact
chaining for every new family on the real guest floppy. The security
fixture also exercises the actual FAT32 D: and removable FAT16 E: BPBs and
media-ID consistency. Its E: fixture explicitly publishes the removable
flag. Capability queries advertise the packet family; querying a non-FAT
BPB/ID or a FAT32-category BPB on FAT12/16 still returns invalid function.
The fork's internal IOCTL route now includes 440Dh and 4411h; patch and
postimage SHA-256 pins and the source licence ledger were refreshed.
See `build/codex/fx-dosdrive2-report.md` for exact commands, failures and
remaining qualification. Host functional assertions are distinct from a
successful sanitizer process exit; blocked runs are not green suites.

## Amendment 2: AH=69h output-buffer semantics

Research checked on 2026-10-30 against
[RBIL AH=69h](https://fd.lod.bz/rbil/interrup/dos_kernel/2169.html),
[generic block IOCTL](https://fd.lod.bz/rbil/interrup/dos_kernel/21440d.html),
and the SHA-verified K2043 archive's `kernel/inthndlr.c`, `kernel/ioctl.c`
and `kernel/dsk.c` ([upstream dispatcher](https://github.com/FDOS/kernel/blob/ke2043/kernel/inthndlr.c),
[upstream driver](https://github.com/FDOS/kernel/blob/ke2043/kernel/dsk.c)).
AH=69h supplies the input information level in BH. Its GET destination at
DS:DX does not supply another input level; the returned record starts with
the level word. The upstream block driver's GET copies serial/label/type
without validating the destination's old level word. The Resource Kit
`wrkc29_2.htm` was checked again for local/remote IFS routing; it does not
specify this interrupt's packet ABI.

On the unified image, `int21_service()` calls `ciuki_direct()` before its
own AH=69h switch. The live backend claims AH=69h, so `CIUKIDF.SYS` invokes
the DFV2 direct gate, which calls `dfv2_ifs`'s direct `drive_query()`.
Owned C:/D: never reach the fork's AH=69h-to-440Dh conversion or a local
11xxh redirector request. This explains why the logged function remains
6900h. The old adapter read the destination's first word and passed it to
`dos_drive_packet()`, whose media-ID input check returned `-FS_EINVAL`
(DOS 87) when that word was nonzero. A prefilled-buffer regression
reproduced this failure before the fix. The evidence does not include the
original installer's buffer bytes, so that final installer confirmation
remains with the lead.

Both native adapters now validate the writable 25-byte destination while
providing a zero-initialized internal query record; AH=69h does not read
the caller's old packet. BH/subfunction checks, invalid-memory and stale
generation errors, no-INT24 handling, and 440Dh's separate packet-input
validation remain. GET returns the existing media ID for explicit C:/D:
and BL=0. SET retains amendment 1's existing access-denied policy on both
managed views, without packet or disk writes. No guest fork, public ABI,
metadata authority or raw-sector policy changed.

The file-API regressions run through both production adapters, with a
nonzero old destination word, exact 25-byte output and a guard byte,
BL=0/3/4, denied SET and byte-exact unowned-floppy chaining. H57 adds the
same real INT 21h sequence and compares unowned A:'s GET/SET results,
guarded packets and INT24 counts with pristine K2043 in separate boots.
That floppy fixture has no media; it does not qualify serial changes on
a physical diskette. The file-API suite passes with ASan/UBSan and the
script's existing leak-detection setting; the ten unified-fork input tests
pass. H57 stops before any guest assertion: Open Watcom `wmake` receives
“Bad system call” at the first build command. The new guest suite assembles,
but fork requalification remains blocked. DOS identity's three enabled
child programs reach their final functional checks, then exit nonzero on
a LeakSanitizer fatal error; the suite is not green (three failures, one
expected fork skip). Leak detection was not disabled. Exact commands,
first failures and remaining qualification are in
`build/codex/fx-dosdrive3-report.md`.
