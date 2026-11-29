# Unified CiukiDOS: FreeDOS 2043 kernel contract

Status: cross-review approved with amendments; Amendment 1 applied, 2026-10-21,
directive f3-54. The lead decisions below are binding; the proposed DFV2 ROM
reservation still needs the lead's launch-time reservation. This is
an implementation contract, not an implemented guest or runtime qualification.
The [CiukiDOS inventory](unified-dos-inventory-ciukidos.md) and
[FreeDOS inventory](unified-dos-inventory-freedos.md) are part of it.

> **Superseded in part by user security** (sec-user-06 reconciliation, 2026-10-28). A DOS VM inherits its session's credential;
> C: is the user's private writable FAT16, D: a read-only system view, E: removable media, and
> INT 25h/26h and INT 21h 7305h stay failures with unchanged buffers ([native libc and DOS](user-security-contract.md#84-native-libc-and-dos),
> [removable media, DOS and Win32](user-security-kernel.md#removable-media-dos-and-win32)). Host evidence H06; the runtime case
> su-r1-dos waits for a DOS-side record probe (`tests/suites/sec-users.json`).

The owner's [2026-10-21 decision](../../dev_diary/2026-10-21-03-decisione-unificazione-ciukidos-freedos.md)
supersedes the old prohibition on adopting FreeDOS. The product remains
**CiukiDOS**, with a source-built fork of the FreeDOS 1.3 kernel 2043 as its
base. FreeDOS is credited as upstream. This contract supersedes only the
guest implementation choice in DF1–DF6 of [dos-dpmi-contract.md](dos-dpmi-contract.md#dos-file-api-in-the-vmm).
Their filesystem semantics, native ownership, deadlines and performance
acceptance remain binding. The directive's `resource-management-win98.md`
is a stale filename; the resource contract is
[win98-class-resource-management.md](win98-class-resource-management.md).
That baseline contains D1 but no separate D2 heading. The historical D2
file-service objective is concretely specified by DF1–DF6 and the owner's
decision; no missing D2 text is assumed to contain additional requirements.
No NTVDM architecture is introduced.

## Source register and reproducible coordinates

All `K:path:line` citations below refer to the **literal bytes** in
`kernel.zip::SOURCE/KERNEL/SOURCES.ZIP`, not current upstream master.
`F:` denotes `freecom.zip::SOURCE/FREECOM/SOURCES.ZIP`. Line numbers count
CRLF as one line. Research extraction is under
`build/codex/f3-54-sources/{kernel,shell,share}/`; no source import occurs here.

| Source | Primary reference and use |
| --- | --- |
| K2043 | [Official 1.3 kernel package](https://www.ibiblio.org/pub/micro/pc-stuff/freedos/files/repositories/1.3/base/kernel.zip), [upstream release](https://github.com/FDOS/kernel/releases/tag/ke2043). Package SHA-256 `1efdba830a473891bf4c5c81e1858d86c247a0c2a03f00d69b5f40969c442905`; inner source ZIP `a977497b7d1b2990dc50542cf1a8da2965079f74c37508d5894ecc02a4c8a9d5`. Authority for actual hook reachability and layouts. |
| F085a | [Official FreeCOM package](https://www.ibiblio.org/pub/micro/pc-stuff/freedos/files/repositories/1.3/base/freecom.zip). Package `25fef0309e94e87b88b634452b780bd2821fb6d94b0d0e149ad97633ea7d6be7`; inner ZIP `cdd1702c137037393f14adad64d4c3fe5e87d7381d1260c1be12b74f65d8e087`. Batch and shell source evidence. |
| DOS reference | [Microsoft MS-DOS 3.3 Programmer's Reference](https://www.pcjs.org/documents/books/mspl13/msdos/dosref33/), chapters 1, 2, 3.3, 4 and 5: process/device/FCB/NLS conventions. Its version predates 6Ch; use the later RBIL entry for extended open. |
| Redirector | RBIL release 61: [1100 installation](https://fd.lod.bz/rbil/interrup/network/2f1100.html), [1108 read](https://fd.lod.bz/rbil/interrup/network/2f1108.html), [1116 open](https://fd.lod.bz/rbil/interrup/network/2f1116.html), [1121 conditional EOF seek](https://fd.lod.bz/rbil/interrup/network/2f1121.html), [112E extended open](https://fd.lod.bz/rbil/interrup/network/2f112e.html). These are DOS callouts, not native VMM syscalls. |
| DOS internals | RBIL [SFT/List-of-Lists](https://fd.lod.bz/rbil/interrup/dos_kernel/2152.html), [SDA](https://fd.lod.bz/rbil/interrup/dos_kernel/215d06.html), [sharing](https://fd.lod.bz/rbil/interrup/dos_kernel/213d.html), [extended errors](https://fd.lod.bz/rbil/interrup/dos_kernel/2159_bx0000.html), [6C00](https://fd.lod.bz/rbil/interrup/dos_kernel/216c00.html). |
| Windows 98 | Owner-provided Resource Kit, chapter 28, *File System Architecture*, `build/rskt/wrkc28_5.htm:18–85`; chapter 29 `wrkc29_2.htm:24`. It establishes IFSMgr arbitration and ring-0 filesystem drivers, not a claim that Windows used FreeDOS's 11xx wire protocol. The supplied book is research-only and is not copied into the repository or image. Public related [Microsoft Win95 DDK IFSMgr_Ring0_FileIO](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S312A.HTM) supplies interface context. |
| Compilers | [OW 1.9 release and Linux installer](https://github.com/open-watcom/open-watcom-1.9/releases/tag/ow1.9), [OW 1.9 documentation](https://open-watcom.github.io/open-watcom-1.9/c_readme.html), [OW2 upstream](https://open-watcom.github.io/), [gcc-ia16 upstream](https://github.com/tkchia/gcc-ia16). Compare with K `makefile`, `config.m`, `mkfiles/{owlinux,watcom,gcc}.mak`, not compiler marketing claims alone. |

The existing unmodified reference `BIN/KERNL386.SYS` remains pinned at
`932c0c155701eddb7b902f7269a1b2ce31f5c82a6dc195172f2336d18a74e1fb`.
A new reproducible build need not match this vendor binary: its compiler,
options and compression history are not fully recorded. Two clean builds
with our pinned inputs must match one another. Keep that distinction in evidence.

## Architecture and activation

**fx-bc round-5 physical-mode amendment (lead decision 2026-11-06).** The
resident-VMM/IFS rules below apply to V86/DPMI sessions. Restart in CiukiDOS
mode instead completes native shutdown (including volume flush/unmount and
device quiesce) and resets. The loader consumes a one-shot configuration,
then boots the **same unified kernel binary** in real mode from physical
FAT32 C:. A private CDOSREAL cookie plus BH=C7h selects `/System/DOS/CONFIG.SYS`; no CIUKIDF.SYS means the
existing local FAT backend stays active. Custom AUTOEXEC or DOSSTART runs;
EXIT/program end/WIN flush DOS and reboot to the GUI. Root startup files are
preserved. There is no concurrent VMM, second DOS kernel, live handover or
private-journal export. See [DOS properties](dos-program-properties.md#physical-ciukidos-restart-and-outer-placement-fx-bc-round-5)
and [fx-bc evidence](../validation/fx-bc-dos.md). The new fork sources still
need a successful pinned rebuild/qualification outside this sandbox before
image integration.

**fx-gap61 amendment (2026-11-19, DOS-9).** The physical session now also
has the user's private DOS drive, without a live handover and without
changing the fork: before the orderly shutdown the VMM writes the merged
drive (base plus journal) to a file of the owner's store and names its
whole-disk sectors; the real-mode block driver `CIUKIDSK.SYS` serves it to
the same unified kernel's local FAT code; at the next native read of that
namespace the changed sectors become one journal commit. The statement above
that there is no private-journal export is superseded for this file-level
round trip; the V86/DPMI rules are unchanged. See
[dos-program-properties](dos-program-properties.md#the-ciukidos-drive-in-ciukidos-mode-fx-gap61-g4-dos-9)
and [fx-gap61-dosmode](../validation/fx-gap61-dosmode.md).


One guest kernel binary, its DOS drivers and its shell run in the existing
private V86/DPMI address space. The CiukiOS VMM remains a separately linked
protected-mode binary. Communication is through the documented checked DFVM
ABI and emulated devices. No FreeDOS kernel object or internal header is
linked into the VMM, and no native address is passed to the guest.

Use the FreeDOS redirector path as the principal file-data channel, with
explicit kernel hooks for operations that never call it. A redirector alone
cannot satisfy DF2; the omissions below are observed in 2043 source. A
second early INT21 filesystem emulator is not the proposed solution.

Boot has two phases, with **no live binding at device INIT**. Initially
FreeDOS uses its local FAT/block driver to read CONFIG.SYS and the Ciuki
character/control driver. At INIT the driver discovers DFV2, validates ROM
identity and registers only its own resident allocation and a deferred callback.
Registration is fork-local, not a native bind/event. It must not register
provisional kernel/SFT/CDS pointers, admit file requests,
mark drives redirected or acquire a native mount at this stage.

K `kernel/main.c:337` loads devices in `DoConfig(2)`, but `PostConfig()` then
extends the final SFT chain (`kernel/config.c:459–463`), replaces the CDS array
(`:465`), and `FsConfig()` reinitializes filesystem state (`main.c:348`).
`configDone()` can relocate kernel code for DOS=LOW (`config.c:483–506`);
`InitializeAllBPBs()` still runs afterward (`main.c:352`). Therefore the fork's
late callback is **after `init_kernel()` returns (`main.c:121`) and before
`DoInstall()` (`:128`)**, not merely before AUTOEXEC or the shell. INSTALL
programs are application code and must see the active filesystem too.

At that late boundary f3-56 resolves the final relocated entry/code ranges,
data/SDA, complete SFT chain, replacement CDS, root PSP/JFT, devices and driver
callback anew. No INIT-time kernel pointer or return CS is authority. f3-57
performs filesystem activation at this same boundary, in one transaction:

1. Revalidate DFV2, the fork identity and the complete final registered
   control areas. Refuse unsupported versions without exposing host volumes.
2. Finish/flush bootstrap local handles and buffers, retain only known device
   handles, and quiesce local C: filesystem access. Mount C: once through the
   existing f3-47 provider/cache/overlay and native FAT/VFS adapter.
3. Register/admit guest SFT slots, the root PSP/JFT, live SDA fields, CDS array,
   device headers and process hooks atomically. Convert the C: drive view to
   the redirected/IFS route; publish D:/E: according to the fx-dosrebase
   amendment below.
4. Publish the active binding only after both owners can unwind. After activation,
   COM/MZ/overlay loads, CONFIG shell loads and all FCB/handle I/O on managed
   drives use the VMM. No transparent local-FAT fallback is permitted on a
   bound-drive failure. An explicitly isolated fixture can stay local after
   rollback; `kernel=unified` reports a contained activation failure before
   INSTALL/shell execution. It never silently boots an unbound fallback.

H56-02 and H57-01 must execute the real initialization transitions with final
FILES/SFT allocation, LASTDRIVE/CDS replacement and DOS=LOW code relocation,
poison the provisional addresses, then prove only final addresses are admitted.
Fault each late registration/publication step; no stale callback, half-bound
drive or native resource survives failure.

Bootstrap sector I/O is allowed and counted separately. Runtime raw guest
sector access still uses the same provider/generation and serialization;
it must invalidate mapped metadata. The fork's local FAT cache cannot remain
an independently active writer after handoff. Activation and rollback are
part of f3-57 acceptance, not assumed to work because a redirector TSR loads.

## INT21 to redirector coverage

The full source-backed table is in the FreeDOS inventory. These are actual
2043 paths, conditional on network/IFS CDS or `SFT_FSHARED`, not every drive.

| INT21 caller | 11xx callout and K2043 hook |
| --- | --- |
| 39/3A/3B | 1103/1101/1105; `kernel/dosfns.c:943,1251` |
| 3C/3D/5B/6C | 1117/1116/112E; `DosOpenSft`, `kernel/dosfns.c:500–574`; 5B sets the create-new attribute high byte |
| 3E/68/6A | 1106/1107 through `DosCloseSft`, `kernel/dosfns.c:687–701` |
| 3F/40, internal EXEC and FCB transfers | 1108/1109 through `DosRWSft`, `kernel/dosfns.c:231–245`; transfer buffer is the current SDA DTA during callout |
| 41/43/56 | 1113/110F/110E/1111; `kernel/dosfns.c:1120–1258` |
| 4E/4F | 111B/111C; `kernel/dosfns.c:1022,1082`; remote search drive marker controls continuation |
| 1B/1C/36 | 110C through `DosGetFree`, `kernel/dosfns.c:755–790`; legacy allocation/space results. |
| 7303 | Separately, `DosGetExtFree` reaches 110C at `kernel/dosfns.c:885–887`; extended-space structure and bounds are not the 1B/1C/36 interface. |
| 5C | 110A for **both** lock and unlock, parameter block carries unlock; `kernel/dosfns.c:1276,1399–1413`, `kernel/int2f.asm:359` |
| 42 | 1121 **only** selected share modes and origin=EOF; `kernel/dosfns.c:310–350`; other seeks update guest SFT directly |
| Exit | 1122 and, for non-TSR child exit, 111D; `kernel/task.c:556–588`; insufficient by themselves for all PSP transitions |
| Path qualification | 1123 wrapper `kernel/int2f.asm:462`; not a replacement for shared CDS/alias policy |

### Exact interception sites

Choose **interception at each already-marshalled callout site**, immediately
before its original INT 2Fh. `call_int2f` is a dispatcher label, not a single
interrupt seam. The fork shim selects a registered local backend only for an
owned request; otherwise it restores the complete input and executes that
site's original interrupt once. The original wrapper still converts the local
backend's CF/register result into its C return. No additional INT2F frame is
invented for a handled call. All coordinates below are pristine K2043.

| `kernel/int2f.asm` site | Input/frame variant and original completion |
| --- | --- |
| :355 `remote_getfattr` / `remote_lseek` | No pushed argument word. 110F returns attributes in AX; 1121 loads signed offset CX:DX from the near argument, ES:DI is SFT, returns DX:AX. CF error negates AX. |
| :364 `remote_lock_unlock` | No pushed argument word; DS:DX parameter block, BL=unlock byte from block+8, CX=1, ES:DI=SFT. Success returns 0; failure zeroes AH then negates AX. |
| :407 `int2f_call` | Extra pushed argument WORD (mode/attributes for open/create/extended open), ES:DI points to the call-specific object; CX=0 and CF=0 on entry. Pop argument into BX; success AX=CX, error AX=-AX. |
| :432 `remote_print_doredir` | Extra argument WORD; registers loaded from `lregs`, DS can differ from SS. Pop word and restore DS=SS; return CF as 0/-1 or negative AX. Printer calls stay unowned and chain once. |
| :443 `remote_getfree` | Extra WORD is a near output pointer, ES:DI=CDS. Pop pointer into DI and copy AX/BX/CX/DX to four checked words on success; C return 0/-1. |
| :454 `remote_rw` | No extra argument WORD; ES:DI=SFT, CX=requested byte count, SDA DTA=buffer. Success DX:AX=zero-extended returned CX; error sign-extends -AX into DX:AX. |
| :471 `int2f_restore_ds` | No extra argument WORD. 1122 supplies DS=current PSP; 1123 supplies DS:SI from the far qualification source. Restore DS=SS after completion and return 0/-1 from CF. |

Every variant retains saved BP/SI/DI and the near return address below its
optional argument word; the far gate adds a four-byte return address, not an
application interrupt frame. Preserve live wrapper CF on return, and patch
application FLAGS only through the registered kernel return path. H56-03 must
publish exact stack diagrams for all seven sites, direct INT21, lifecycle and
critical continuation, and execute success/error/unowned-chain/pending fixtures
for each applicable variant, including both 355 and 471 branches. Do not call
the v1 direct-INT21 gate with any of these frames.

The following require kernel-side participation in addition to the redirector:

| Gap | Required hook/behavior |
| --- | --- |
| 42 SET/CUR and non-shared EOF | Synchronize authoritative VFS description position and signed error semantics for `SftSeek`; FCB seeks use it too. No private cached position owner. |
| 45/46, internal `CloneHandle`, EXEC inheritance | Native reference reservation/commit/rollback before guest JFT/SFT publication; `dosfns.c:632–685`, `task.c:215–265`. |
| 5700/01 | Read/set timestamps via common native description; upstream only reads/marks SFT, `dosfns.c:1087–1117`. Immediate query and reopen must agree. |
| FCB close 10h | Checked close-metadata hook before `fcbfns.c:609–613`; caller FCB size/date/time are explicit inputs, distinct from handle close and untrusted SFT edits. See below. |
| 0D, 0E/19, 1A/2F, 47, 59, 60, 67 | Flush mapped drives; synchronize default drive, DTA, CDS/cwd, persistent error, qualification/aliases and expanded JFT. `inthndlr.c:582–589,648–656,750,1036,1241,1364,1490`; `dosfns.c:916,1183`. |
| 44 file/drive queries | `kernel/ioctl.c:81–216` mostly answers from SFT/CDS or calls devices; use mapped-drive policy and real description type. Do not expose an emulated host drive as a raw writable device. |
| 26/55/50/51/62, 4B/4C/31, INT20/27, failed EXEC, VM stop | Kernel lifecycle hooks preserve immutable ancestry and notify exactly once. 1122 alone is too late/incomplete. |
| 34/52/5D06 and 2F/1203,1216,1220,1226,122D | Keep real FreeDOS internals visible and synchronize bound descriptions; never return the old compact SDA as FreeDOS's SDA. Internal 1226 reaches `DosOpen`, `inthndlr.c:2018`. |
| FCB 0F–17/21–24/27–29 and 38/65/66 NLS | Preserve f3-50 behavior using the upstream FCB/SFT engine plus checked adapters and the same CP437 tables. No duplicate private FCB FAT owner. |

5A's uniqueness loop calls `DosOpen` and so eventually reaches create, but
admission, failure rollback and writable-name bounds must satisfy DF5. The
existence of that callout alone does not prove atomic temp creation.

### Checked FCB-close metadata

K `kernel/fcbfns.c:609–613` copies `fcb_fsize` to `sft_size`, omits
`dos_merge_file_changes` for `SFT_FSHARED`, then sets the caller's packed
date/time before close. 1106 alone cannot express that metadata intent.
Introduce an authenticated kernel-origin **INT21/10h close-metadata hook**
before those assignments for managed FCBs. Pass checked standard/extended FCB
fields, validated SFT token/generation, owning PSP and explicit proposed u32
size/u16 date/u16 time. Never infer intent by comparing an application's
writes to exposed SFT memory. Handle 3Eh/commit retain their own semantics;
`FcbCloseAll` (`:621–629`) is cleanup, not an arbitrary caller-FCB proposal.

The semantic oracle is the pristine reference with SHARE enabled. For a valid
single writable FCB close, the proposal is the caller's byte size and packed
date/time, not rounded record count, current wall-clock time or a guessed
maximum of sizes. Reproduce the reference's ordered metadata/SHARE merging
(`fatfs.c:330–398`, `:214–232`, `fatdir.c:232–268`), including a second live
description changing size/date before close. Freeze appended reference cases
for shrink, grow, unchanged/stale FCB, concurrent handle/FCB writers in both
close orders, and attribute-read-only files. Record exact AL/59h, visible
metadata, reopened bytes/size/date and other open descriptions' results; source
inspection alone does not claim their runtime results. Reproduce any reference
metadata-only behavior on attribute-read-only files without granting data-write
authority. A read-only mounted D:/E: view remains non-writable (access denied 5).

Reserve/check all output ranges and native mutation resources before commit.
Serialize the metadata operation against other descriptions, apply its defined
merge once, close/decrement once, then publish checked guest state. A successful
close marks the FCB slot FF and returns AL=00; an already closed FF slot succeeds
without a second operation. Failure returns AL=FF and persistent 59h error;
failed precommit publication leaves the FCB open and authoritative metadata,
guest outputs and reference counts unchanged. No fallible guest copy may remain
after native commit. Provider faults/cancel/stop must not expose half a size/date
change or close twice; retry/reopen and ledgers are acceptance evidence.

FCB arithmetic hardening explicitly includes `kernel/fcbfns.c:252–271`: stop
on a negative `DosRWSft` result before unsigned count/record arithmetic, and
validate record size before the modulus at :268. Preserve f3-50 status/padding,
segment-wrap and checked multiplication/addition rules; test zero record size
and injected negative/partial transfers, with no DTA or FCB scribble.

### Redirected-drive classification matrix

**fx-dosrebase amendment, owner decision 2026-11-15:**
[The directive](../directives/fx-dosrebase.md) supersedes earlier statements
that force every host view read-only. User-session D:/E: writes use the VM
owner's retained subject and the same shared VFS/cache as native programs;
SEALED/SECRET paths and read-only media deny with DOS 05h. Internal/system
VMs retain read-only host mappings. Raw-sector restrictions are unchanged.
The same amendment preserves old private-C journals on verified retained
bases and offers explicit file-level migration in Properties / Program.
See [research and implementation decisions](../validation/fx-dosrebase.md).

Managed C: (private writable FAT16 view), D: (host system file view), and E:
(present removable view, policy-controlled read/write) use `CDSNETWDRV` with
the IFS `CDSPHYSDRV` bit. They do not expose a writable DOS DPB. In pristine
K2043 that network bit makes `get_dpb()` NULL (`fatfs.c:86–93`), rejects
`GetDriveDPB` (`dosfns.c:129–151`) and most block IOCTLs (`ioctl.c:187–190`).
The following freezes **post-activation** behavior, with valid parameters and
a present drive; bootstrap local drives retain upstream behavior.

| API | Managed C: | Managed D: | Managed E: present | Route/result |
| --- | --- | --- | --- | --- |
| 32h (also 1Fh default) | Fail | Fail | Fail | No DPB: AL=FF, CF preserved, DS:BX unchanged, persistent error 000F. `inthndlr.c:809–844`. |
| 4400h handle information | Native | Native | Native | CF=0, AX=DX=validated SFT flags: regular file has bit15 set, bit7 clear, low drive index C=2/D=3/E=4, actual clean/date flags; device handles keep their genuine device flags. Invalid handle CF=1 AX=0006. |
| 4408h removable query | Fail | Fail | Fail | CF=1 AX=000F, preserving K2043's redirected-drive rejection, rather than fabricating a block driver. |
| 4409h remote drive | Native | Native | Native | CF=0 AX=0300 DX=1000 for the unsubstituted IFS drive, as `ioctl.c:195–206`; remote classification is a DOS routing fact, not a public redirector advertisement. |
| 440Ah remote handle | Native | Native | Native | CF=0 AX=0000 DX=validated SFT flags (bit15 set for managed regular files); actual device flags for devices; invalid handle CF=1 AX=0006. |
| 440Eh logical block map | Fail | Fail | Fail | CF=1 AX=000F; no synthetic block-device mapping. |
| 7302h extended DPB | Fail | Fail | Fail | CF=1 AX=000F; no local flush/BPB refresh or exposed mutable DPB. |
| 7303h extended free space | Native | Native | Native | Separate checked extended-space adapter, CF=0 AX=7303 (K2043 preserves input AX on success); version/size/reserved fields and capacity/free counts describe the logical view. `dosfns.c:885–887` reaches 110Ch, separately from 1B/1C/36. |
| 7304h set/format DPB | Fail | Fail | Fail | CF=1 AX=000F; no formatting/DPB mutation. |
| 7305h absolute transfer | Fail | Fail | Fail | Valid packet: CF=1 AX=020C, matching `dskxfer` rejection mapped by `inthndlr.c:389–397`; no transfer or buffer change. |
| INT25h / INT26h | Fail | Fail | Fail | CF=1 AX=0201 from NULL DPB (`blockio.c:376–379`); preserve the special extra FLAGS word on the caller's stack, no transfer/buffer change. |

All native results come from registered native identity/state, never caller
SFT tampering. For 7303 preserve the full extended structure and checked
products; do not reuse 36h's narrowing or assume a larger structure fits the
110C four-word result. 1Bh/1Ch/36h retain their separate legacy layouts and
110C adapters. Allocation/free queries remain useful on a read-only drive.
Drive-query invalid/unmapped/absent E: yields CF=1 AX=000F (32h uses AL=FF
and preserved CF instead); 7305 invalid DL=0/out-of-range yields 0207,
and INT25/26 invalid drive yields 0201. An existing open handle invalidated
by media removal follows DF5 generation errors, not a newly invented 4400
drive error. Preserve K2043 validation precedence: 7302/03/04 undersized CX
returns CF=1 AX=0018, 7305 invalid CX/SI returns 0057; checked bad pointers
use DF5 without memory access. Drive-zero/default numbering is API-specific.
These deliberate errors are not substitutes for success in any original
conformance case; a baseline conflict must be reported, never normalized.

Sources: K `kernel/inthndlr.c:203–399,1655–1734`, `kernel/ioctl.c:81–216`;
RBIL [32h](https://fd.lod.bz/rbil/interrup/dos_kernel/2132.html),
[4408h](https://fd.lod.bz/rbil/interrup/dos_kernel/214408.html),
[4409h](https://fd.lod.bz/rbil/interrup/dos_kernel/214409.html),
[440Ah](https://fd.lod.bz/rbil/interrup/dos_kernel/21440a.html),
[440Eh](https://fd.lod.bz/rbil/interrup/dos_kernel/21440e.html),
[7303h](https://fd.lod.bz/rbil/interrup/dos_kernel/217303.html).
H57-08 executes every cell, including E: absent/read-only/writable, devices,
invalid handles/drives/packets, both input CF states, guarded buffers and stack.

**BIOS raw access is distinct.** INT13 CHS/EDD still accesses the virtual
provider under existing policy, generation, serialization and metadata/cache
invalidation rules. It grants no access to native physical disks and cannot
reactivate local FAT. DOS absolute APIs above deliberately reject managed
drives even though the BIOS provider exists; warm file reads use neither path.

### Persistent managed C: of a desktop DOS Box (fx-dosc, 2026-10-29)

**Finding.** Managed C: is one store with two routes. After activation,
INT 21h file I/O reaches the VMM's private FAT mount
(`dos_file_vm.c:195–197`), whose provider is `dosvm_disk_provider_init`.
Guest INT 13h reaches the same provider through `dosvm_file_disk`
(`dos_file_vm.c:432–443`). Both end in `disk_read_locked` and
`disk_write_locked` over the read-only `UNIFIED.IMG`. Before fx-dosc, only a
Programs > Games title wrote a persistent journal there
(`dosvm_disk.c:398`, f3-64). A desktop DOS Box (Run or Start, no title,
`apps/dosbox/dosbox.c:326`) has game 0 and kernel 2
(`dosvm_client.c:535–542`), so it took the transient path. That path is a
`G0K2<sha>V<gen>.COW` file in `PROFILE(uid)\Settings\DOS`
(`dosvm_disk.c:433–437`) with an in-memory index of 1024 sectors
(`dosvm_internal.h:30,321`). The 1025th distinct sector failed with
`-ENOSPC` (`dosvm_disk.c:636`), and the file was deleted at the end of the
session (`dosvm_disk.c:746`). Nothing the guest installed outlived the
window.

**Windows 98.** Each MS-DOS-based application runs in its own VM (Resource
Kit `build/rskt/wrkc25_5.htm:89–91`, `wrkc25_1.htm:30`). Its file calls are
not private to that VM. "The Installable File System Manager (IFSMGR)
receives all INT 21 calls and determines which file system driver should
receive the call" (`wrkc10_7.htm:47`; architecture in `wrkc28_5.htm:18–85`).
An MS-DOS application is installed "by running its Setup.exe file"
(`wrkc25_2.htm:56–58`), and the result stays on the disk. Microsoft's
[The Old New Thing, "What was the role of MS-DOS in Windows 95?"](https://devblogs.microsoft.com/oldnewthing/20071224-00/?p=24063)
says the same: a program's INT 21h goes first to the 32-bit file system
manager, which does the work itself. Interface context:
[Win95 DDK IFSMgr_Ring0_FileIO](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S312A.HTM).
The Resource Kit is research-only and is not copied into the repository.

**Decision.** A user's desktop DOS Box keeps its managed C: in the existing
f3-64 journal. No new store or format is added:

- It uses namespace 0, `DOS_SAVE_DESKTOP`, at
  `PROFILE(uid)\Settings\DOS\G0K2<base-sha256>.COW` (`dos_save.h`,
  `dosvm_disk.c`). Root, binding and per-user isolation are the sec-k05 rules
  (user-security-contract.md 8.4).
- The header, validation, commit frontiers, seal at an orderly close,
  forced-end recovery and identity archive are the f3-64 rules.
- The journal limit is 256 MiB (`DOS_SAVE_DESKTOP_QUOTA` = 262144 sectors ×
  1 KiB): room for one record per sector of the private disk. Titles keep
  64 MiB.
- At the limit, or when the system volume is full, writes report ENOSPC and
  the window says "Drive C: is full". Amendment 8 keeps the session writable
  so a retained batch can commit after outer space is freed. A successful
  retry clears the full indication if quota still permits new records.
- **One writer.** The journal is opened deny-all. A second desktop window of
  the same user, opened while the first holds it, gets the share conflict
  (`-VFS_ESHARE` or `-VFS_ECRITICAL_SHARE`) and keeps a transient overlay. That overlay is now named
  `VM<gen>.COW`, because the namespace-0 pattern `G0K*.COW` archives every
  other name it finds. The kernel logs
  `[dosvm] desktop-c ... action=transient reason=in-use`, and the window
  never reads the held journal.
- Kernel-internal VMs (probes, conformance) stay transient, also as
  `VM<gen>.COW`. Title windows are unchanged.
- A read-only system volume leaves C: read-only, as for titles.

**Lead amendment 1 (2026-10-29).** The deny-all handle owns the journal
before its size is read with `vfs_handle_stat`; the earlier path stat is only
an existence check for read-only-volume handling. A writer that commits and
closes during that check must hand over its complete committed frontier.
Use `vfs_open_claim` with explicit DOS deny-all sharing (mode 1) to preserve
its sharing-specific error. Only that result permits a transient desktop C:;
authorization denials, read-only file attributes and busy policy retries
propagate. ENOSPC from append, marker or either barrier marks the journal
full without advancing the committed frontier; amendment 8 makes this
recoverable after space is freed, preserving the immutable batch.

**fx-wgate: slow writes and commit.** The 2 s budget is appropriate for
ordinary DOS queries and lock waits, but not as a lifetime limit for a write
or durable close on a slow disk. Unified IFS mutations, close, explicit
commit, reset and synchronous opens use a 30 s total request budget; read
queries retain 2 s. INT 24h retries share the original operation's deadline.
fx-dosperf amendment 6 changes redirector writes to a 30 s no-progress
deadline: accepted native write slices and successful nonempty journal
commits renew it. A fixed ten-minute wall-clock ceiling bounds each attempt,
including nested storage scopes. Empty polls and failed commits do not renew
it. Queries and other mutation budgets are unchanged.
**fx-dosvm-beta1 (2026-10-31) supersedes the request budgets above.** A
guest file request through the unified IFS has no wall-clock budget, like a
native read or write (`syscalls_file.c`, deadline `UINT64_MAX`). It ends on
completion, a device error (EIO, quarantine, read-only media, media change)
or cancellation (VM stop, binding retired). A storage scope opened under such
a request inherits it. Internal bounded waits that still expire (the journal
capacity wait without progress, a command's queue age, a storage scope with
no DOS parent) return `-VFS_ETIMEOUT`, which the IFS replays as the guest's
Retry would, without INT 24h; a read never returns a short count for it.
INT 24h reports device and media conditions only (its DI codes 00h-0Ch).
Windows 98's IFSMGR hands each INT 21h to the file system driver, which
issues its I/O through IOS (Resource Kit `wrkc10_7.htm`); no elapsed-time
limit belongs to that path. Evidence and tests:
[fx-dosvm-beta1 validation](../validation/fx-dosvm-beta1.md).

These values are CiukiOS policy, not claimed Windows 98 constants. Journal
append and commit replace a DOS file deadline with a 30 s storage context,
preserving task identity and VM cancellation. Nested storage and journal
scopes retain the original storage deadline: gate waits, close timestamp
publication, and both journal barriers consume the same remaining budget.
Calls with
no caller context already run outside INT 21h and retain the device's bounds.
Transport timeout/quarantine remains owned by the device driver.

Timeout, cancellation and retry leave both FAT and the journal writable and
retriable. DOS receives its existing read/write-fault or not-ready result, never
write protection unless the medium really is protected. A journal retry
overwrites the tentative record/marker at the unchanged append frontier;
hash/index/committed state advances only after successful publication. Device
errors still fail the journal; ENOSPC follows amendment 8's retryable space
policy. The outer file buffers immutable records in the shared cache and
zero-extends by 64 KiB, avoiding a FAT transaction per record header and
payload. The journal retains both data-before-marker barriers. The
fx-dosc-commit lazy and close hooks use this same commit entry point.
See [fx-wgate validation](../validation/fx-wgate.md) for primary sources,
barrier measurements, recovery checks and integration limitations.

This follows the Resource Kit filesystem arbitration described above and
Microsoft's [Win95 DDK IFSMgr_Ring0_FileIO](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S312A.HTM)
(`GetFileSize` takes an opened handle), and
[Microsoft's explanation of Windows 95 DOS boxes](https://devblogs.microsoft.com/oldnewthing/20071224-00/?p=24063)
(global file sharing across boxes). The host calibration reader hashes the
exact declared base bytes, requires a 64-lowercase-hex-plus-newline sidecar
and matching journal identity, and treats an explicit digest as an assertion.
Short reads within the declared base fail; only bytes beyond the cut base
are synthesized as zeros. These are validation and error-handling repairs;
they add no new persistence policy or storage format.

**Bounded durability (fx-dosc-commit, 2026-10-29).** The Resource Kit's
`wrkc10_6.htm` (VCACHE), `wrkc10_7.htm` (VFAT lazy writes),
`wrkc26_4.htm` (cache lazy writing) and `wrkc10_9.htm` (synchronous commits
and write-behind) distinguish deferred writes from explicit commits.
Microsoft [KB 247485](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/247/485.HTM)
also documents synchronous file commits as the Windows 98 default. These
sources do not specify an exact lazy-write interval: **3 seconds is CiukiOS
policy**, within the directive's 2–5 second bound, not a claimed Windows
timer measurement. With fx-dosperf write-behind, successful writes reset the
idle deadline. Capacity pressure requests earlier service, so a continuous
copy still drains bounded batches.

The PIT only wakes the supervisor when a persistent VM's interval expires.
In task context the supervisor flushes the VM's private FAT mount through
VFS, then the provider commits the journal. The current logical FAT provider
bypasses the native block cache: its data, directory and FAT sector writes
already reach the journal directly. Private FAT C2 flushes now acknowledge
consistent points only; they never commit the journal. Explicit FAT commit
uses a separate internal callback after mirror repair under the writer turn,
through the same reservation-free device window. Lazy flush and unmount use
that path too; raw pre-activation flush commits the provider explicitly.
Before the mount exists it flushes the raw provider instead. This also runs
for halted, idle and parked VMs; no disk I/O runs on the PIT or VM audio clock.
Mount/unmount guards suppress lazy admission until a stable view is
published. They join any earlier lazy operation before changing the view,
including nested failed-activation cleanup; the raw fallback cannot commit
an unpublished mount between its FAT mirror writes.
An activation failure retains discard state through teardown, including an
orderly close, so an incomplete unpublished mount never seals its tail.
An in-flight flush pins the VM until teardown can safely release its mount.
Idle journal commits add no records; one flush coalesces a sector burst.
Storage errors retain the existing failure/read-only and recovery semantics;
the interval is a service deadline, not a guarantee across failed storage or
an unscheduled supervisor.

DOS close (including duplicate handles and FCB close) commits changed files
before releasing their native descriptions. Disk reset (0Dh), file commit
(68h), and extended-open write-through (6Ch, mode bit 14) retain their
synchronous VFS flush paths. Microsoft documents close/FCB close and disk
reset in [The MS-DOS Encyclopedia, system calls](https://www.pcjs.org/documents/books/mspl13/msdos/encyclopedia/section5/),
68h in the [MS-DOS 3.3 Programmer's Reference](https://www.pcjs.org/documents/books/mspl13/msdos/dosref33/),
and extended-open commit flags in the [MS-DOS Programmer's Reference, including version 5](https://ftpmirror.your.org/pub/misc/bitsavers/pdf/microsoft/msdos_5/Microsoft_-_MS-DOS_Programmers_Reference_1991.pdf)
(chapter 3.5.3, page 27).
The VMM's unified IFS close is shared by handle and FCB calls. Its own
trusted dirty state governs commits; guest SFT flags cannot suppress them.
Amendment 1 separates durability from the DOS file request's two-second
budget. A synchronous commit enters a dedicated, cancellable storage request
with a fresh 30-second total deadline, inherited task/owner attribution and
wait diagnostics. Close-time timestamp publication and final description
retirement share that request, since either can reach a FAT barrier.
Time spent there does not consume the remaining DOS file
budget, including its final bookkeeping and INT 24h Retry. A storage timeout
is a retryable critical error; timeout/device-error classification in the
journal, cache and FAT belongs to fx-wgate. Thirty seconds is a CiukiOS
storage bound, not a Windows timer claim. The lazy service uses the same
storage bound. Before flushing a mounted private C:, it takes the volume's
writer turn, releasing volume reservations while waiting, then enters the
provider gate. This prevents a commit between a logical FAT operation's
mirror writes. The Resource Kit's IFSMGR/VFAT account above and KB 247485
require synchronous explicit durability; neither justifies sharing the DOS
request deadline or flushing an incomplete FAT mutation.
Amendment 10 prepares orderly unified teardown before retiring the DFV2
binding or any descriptions. Retryable close failures keep the mount,
runtime, pending shrink and acknowledged journal owned for Retry. The
private unmount spends its existing endpoint promise: remaining clean-flag
records and commit/seal markers are accounted separately, and retries resume
after completed marker/mirror transitions without fresh outer capacity.
Amendment 11 completes ordinary mirror repair and its initial commit before
entering that fixed budget. The final journal seal is also preparation:
a retryable seal failure retains the unified binding, tables and runtime.
Pending shrink capacity pressure during STOPPING drives the existing volume
repair/snapshot/writeback path and resumes under the same storage deadline;
an attempt that drains no batch returns its retryable error.
An interrupted shrink's mirror repair also advances its reclamation cursor
and free-count accounting before another allocator can reuse that cluster.
Amendment 2 also retains an interrupted logical FAT mirror intent after the
writer returns. Before any later mutation or barrier, all copies of that
entry are completed under the writer turn, preserving FAT12 adjacent nibbles
and FAT32 reserved bits. Explicit handle commits take that turn too; unmount
repairs before the orderly journal seal. A power cut before repair discards
the uncommitted journal tail. A queue expiry before dispatch is a retryable
timeout and never a device failure. The lazy service retains transient flush
debt until a successful retry; only confirmed loss or a device failure sets
the VM's data-loss report.
Orderly stop still flushes and seals; forced stop replays only a valid
committed frontier. Journal format, per-user ownership, 64/256 MiB quotas,
two commit barriers and reserved seal space remain the existing rules.

**Write-behind throughput (fx-dosperf).** Persistent VM stores optionally
coalesce uncommitted versions of a sector in a bounded page-backed journal
buffer. Committed records are immutable. The buffer uses the VM's existing
private allocation callbacks and commitment; head, LBA and data pages appear
in the VM ledger and are freed after successful commit or teardown. Capacity
is 3584 sectors shared across the active and frozen batches. At most 458
buffer pages cover both heads, rounded data/LBA pages and partially failed
allocations; the index remains at most 256 pages.
3072 pending sectors requests lazy service before a new IFS mutation takes
any VFS lock or writer turn. Two seconds is the host-model latency target;
the original bounded DOS write request owns admission. A small
reserve permits interrupted mirror repair and orderly unmount at capacity.
Ordinary buffered writes issue no journal I/O. Large operations which exhaust
ordinary capacity retry admission outside native ownership under the same
request budget. Terminal deadline/device failures retain the critical-error
path and original transfer range rather than a disk-full short count.

**Cache coherence and throttling (fx-dosperf amendment 5).** A successful
provider sector write updates that sector in a resident 64 KiB VM read block.
An error invalidates the block, since an issued write may have changed data.
Successful writes must not discard the other 127 sectors and repeatedly
merge their journal records through the outer FAT. File-position cursors and
the allocator's next-free hint retain their existing validity rules.
When watermark admission or an internal capacity retry throttles a writer,
the native operation has already released its private writer turn,
reservations and provider gate. The waiter may claim the same lazy worker
operation and flush a complete snapshot on its own task. An atomic lazy-busy
claim excludes the supervisor; a batch already in flight keeps its ownership.
Durable I/O never runs while the waiting writer retains native ownership.
See [the measured costs and hard-cap regressions](../validation/fx-dosperf.md).

**Growing open files (fx-dosperf amendment 3).** A successful native write
publishes its current directory size and complete FAT mirrors; lazy service
can freeze that point without a DOS close. Reaching the 3072-sector high
watermark makes the worker due immediately, even during continuous writes.
Each supervisor poll consumes the PIT notification even if an intervening
write postponed the idle deadline. A later deadline or capacity kick can
therefore notify again. The notification is pending work, not proof that
the old deadline still holds. Timer callbacks only wake the supervisor;
snapshot capture and durable writeback retain their existing ownership.
A transient native `EAGAIN` during a later write slice unwinds native
ownership and retries capacity admission plus the unfinished byte offset
under the request's progress deadline and fixed wall-clock ceiling. A capacity wake is never exposed as DOS
"drive not ready"; terminal/device and media-generation errors retain
normal handling. Zero-length write/truncate retries use the same rule.
**FreeCOM preallocation (fx-dosperf amendment 8).** COPY seeks the destination
to the source length, writes zero bytes, then rewinds before transferring
data. On the private logical DOS volume, zero-byte growth uses bounded FAT
reservations, publishes each completed size, and leaves allocated sectors'
contents unchanged, matching FreeDOS `dos_extend`. It never relocates and
initializes another whole-file chain on retry. DOS positions advance only for completed
data slices; zero-byte resize leaves the position unchanged. Native POSIX
truncation and physical host-file initialization retain their existing rules.
This is limited to that VM's own logical disk, base and per-user journal.
See [amendment 8 research and measurements](../validation/fx-dosperf.md).
Rate-limited `lazy-defer` records distinguish capacity waits, unfinished
publications and consumed wakes whose idle deadlines moved forward.

At commit, the existing CSDAT01 records are generated from these pages into
one ordered outer FAT append, including initialized marker space. The append
reuses the existing one-page cluster claim table (at most 1024 claims), with
no large contiguous scratch allocation. Every outer C2 data/chain/link/size
barrier and both journal barriers remain. No journal format, reader, identity,
quota or public ABI changes. Admission/deadline errors after partial progress
retain the original SFT position and count and raise INT 24h (unless the
open mode suppresses critical errors); Retry replays the original range.
A timeout renews Retry's admission budget and never becomes write protection.

The production 4 KiB-cluster host model measures six barriers and 2.0103x
physical writes for a 1 MiB copy including close, and 18 barriers/2.0087x
for a 4 MiB copy with concurrent lazy service. The lead accepts this wire
format overhead in fx-dosperf amendment 1; packed records are deferred.

Lazy flush completes interrupted mirror repair under the private writer
turn, freezes a complete-publication snapshot under the provider gate, and
releases both before append and durability. The snapshot owns its original
bytes, previous committed frontier, hash prefix and reserved marker offset.
New writes own a separate batch, including new versions of frozen sectors;
reads prefer the newer versions. Both batches share sector capacity and
quota. Retirement updates only index slots still naming the frozen batch,
publishes its hash/frontier and frees its pages under the gate. Retryable
errors retain the identical snapshot; device errors revoke writes, while
ENOSPC retains the snapshot for retry after space is freed (amendment 8).
A newer incomplete mirror can never enter the old marker.
Explicit commit/close joins an active snapshot, then commits the newer tail;
seal finishes any retained attempt before adding a sealed frontier.

The amendment-2 regression copies one 12 MiB file in 16 KiB FreeCOM
requests through the production IFS, provider, journal, outer FAT/VFS and
cache. Capacity waits run before any private writer turn/provider gate;
retirement needs neither of those foreground reservations. Assertions require
full counts without critical errors, at most two modeled seconds per write
(including transfer during that request), and at most one modeled second per
MiB overall at 8 ms per physical flush. The entire payload is verified after
written close. These limits are host-model acceptance, not hardware timings.
The 03:41 addendum additionally runs 12 MiB as three sequential 4 MiB files
at each of 512 B, 1 KiB, 2 KiB and 4 KiB per write, retaining one journal and
lazy worker across all files. Every close and create is included in the same
request/time counters; each file's distinct payload and exact EOF are checked.
IFS failures log their function, underlying error, DOS error and 8.3 leaf:
the first eight failures per binding, then at most one per second. Sampling
continues after the eight-entry failure table fills; names cannot inject
serial control characters.

Committed journal-prefix reads use a reader-owned positioned FAT cursor and
a pinned description/mount, independent of the appender's cursor and busy
state. Append never rewrites or relocates that prefix. Thus foreground FAT
reads during a DOS write do not join idle commit barriers either. A volume
transaction reference pins the private mount throughout detached durability;
VM teardown continues to join the lazy worker before releasing ownership.

**Historical sizing before fx-dosperf.** These figures were measured on the
host with the production FAT/VFS and journal on the unified C: geometry (`docs/validation/fx-dosc.md`).
An install costs 3.1–3.8 journal bytes per installed byte with 32 KiB or
4 KiB writes, and 4.5–5.0 with many small files.

| Install (size) | Journal |
| --- | --- |
| Descent-sized (6.1 MB) | 19–23 MB |
| Duke Nukem 3D 1.3d shareware (12.8 MB) | 40–48 MB |
| Shadow Warrior 1.2 shareware (29.6 MB) | 92–111 MB |

The former path at the unchanged 64 MiB title bound refused the last of
these. Write-behind coalescing changes that cost; title-by-title installer
measurements must be repeated before asserting new capacity. The index costs 4 KiB
per populated 1024-sector range, at most 1 MiB, inside the VM commitment.
The host harness checks that a full index still passes the creation resident
bound.

**Limits (open, lead).**

- A changed `UNIFIED.IMG` archives the user's C: as `G0-<date>.BAK` and starts
  an empty one, as for titles. System updates change it. Without its old base
  the archive cannot be mounted, so a file-level migration is needed before
  such a change. Since fx-accuninst (G10) bundled-title removal no longer
  changes it: removal is the record `C:\SYSTEM\DOS\GONE<n>.FLG`, and each
  persistent view drops the title's untouched directory as one journal
  transaction when its next VM opens (`docs/validation/fx-accuninst.md`).
- Opening a window replays the whole journal. Host CPU cost is about
  5.5 ms/MB; the time on the T23 is unmeasured.
- Native programs cannot read the files: the journal is a sector log. Title
  SAVE_EXPORT accepts titles 1..N only (`dosvm_client.c:393`), and D:/E: are
  read-only in the DOS session (`dos_file_vm.c:198–215`). Windows 98 shows
  these files in Explorer at once.
- A second concurrent window is transient, not shared.
- There is no compaction.

These items are recorded in `docs/validation/fx-dosc.md`.

## Ownership and the DFVM adaptation

The native VMM registry remains authoritative for VFS identity, position,
sharing, locks, searches, pending requests and resource lifetime. FreeDOS
owns DOS process/memory execution and maintains genuine guest PSP/JFT/SFT,
SDA and CDS structures as the checked guest side of that registry. They
are neither trusted inputs to native pointers nor a disposable fake mirror.

| State | FreeDOS structure and agreement |
| --- | --- |
| JFT | `K:hdr/process.h`, `task.c:249–264`: initial 20 bytes; pointer/count support expansion. Preserve DF2's 232 handle ceiling and native admission bound. Only first 20 eligible handles inherited. Register guest allocation; don't substitute the old fixed JFT arena over FreeDOS-owned MCBs. |
| SFT | `K:hdr/sft.h:42–118`: DOS-compatible 3Bh entries, six-byte chain header. Register the actual admitted block(s), including device entries and FreeDOS's first SFT. Map each validated slot to one native description/generation. Native resources admitted before create/truncate or guest publication. Never sever the SFT chain by writing an all-FF next pointer. |
| Refcounts | Native authority plus transactional guest updates. 1116/1117/112E leave count management to DOS; `DosOpenSft` supplies an initial count only if zero. 1106's upstream caller expects the redirector to decrement count. Dup/clone and exit hooks must not count those changes a second time. |
| SDA | `K:kernel/kernel.asm:584–600`: critical=+00, InDOS=+01, error locus/code/action/class=+03/+04/+06/+07, DTA=+0C, selected PSP=+10, default drive=+16. Register fields individually and update only owned fields at declared safe points. FreeDOS uses the following bytes for its own state. |
| CDS | `K:hdr/cds.h:32–94`, `kernel/kernel.asm:388`: real VM-global cwd per drive and one default drive, shared across EXEC. `CDSNETWDRV` enables remote dispatch; its combination with `CDSPHYSDRV` denotes IFS. Pin returned 4409 flags/drive behavior to the agreed profile, not an invented network service. |
| Errors and waits | DF5 persistent 59h, 2000 ms file budget (suspended during the dedicated storage request for synchronous durability above), cancellation/generation checks and INT24 continuation apply through every new route. A redirector has no right to wait while holding storage locks. |

**v1 cannot be bound unchanged.** Today `src/kernel/vm/dos_file_hook.inc:46–48`
requires SDA, legacy entry, result and stack in the caller's single segment.
`dos_file.c:132–167` replaces a single SFT chain, rewrites a compact SDA and
stores Ciuki's owning PSP at SDA+1Ch. Those assumptions are unsafe for FreeDOS.
Keep v1 byte-for-byte for the selectable old guest. The lead selected a new
negotiated layout identity **DFV2**, with its own descriptor signature and
offsets; never parse it as the v1 compact record. Its gate/descriptor proposal
is specified in [f3-56](../directives/f3-56-unified-dos-binding-fcb-nls.md#dfv2-rom-and-discovery-proposal).
Only the lead reserves that ROM space and the proposed discovery/version and
capability assignments when launching f3-56; proposals are not live ABI.

The new descriptor/bind record must describe: personality/build identity;
actual kernel entry and data segments; explicit checked SDA fields and extent;
SFT block chain/entry format/admitted indices; CDS base/count/stride; live
PSP/DTA/default drive/InDOS/critical fields; driver-owned result and internal
stack; device headers; CP437 tables; supported direct and redirector entry
roles. Length/version tags, disjoint checked ranges, rollback, immutable
generation and unknown-field handling are mandatory. Own process ancestry
in native state or a separately registered side record, never SDA padding.

Preserve discovery AX=C148h/BX=4644h/CX=1/DX=564Dh and the v1 descriptor,
gates and tables byte-identically. Proposed DFV2 ROM space is F000:1C00–1FFF
in the existing protected F1 page: direct/file at 1C00, bind/lifecycle at 1C04,
critical continuation at 1C08, marshalled callout at 1C0C, descriptor at 1C10.
It is disjoint from BIOS vector stubs below 1000, EMS at 1000, mouse at 1020,
DPMI real stubs 1040–11FF, protected stubs 1200–13FF, and DFVM v1 1800–1B53.
f3-56 specifies exact gate bytes, descriptor offsets and reservation tests.
No new ROM page or conventional-memory reservation is needed.

**DFV2 reservations (f3-56 Amendment 1, lead, 2026-10-21).** These replace the
proposal order above; wire layout and diagrams are in
[f3-56-unified-binding.md](../validation/f3-56-unified-binding.md).

| Reserved item | Value | Reference |
| --- | --- | --- |
| Discovery | AX=C148h BX=4644h **CX=2** DX=564Dh → AX=0 CX=2 ES:DI=F000:1C10; v1 keeps CX=1 | `src/kernel/vm/dos_unified.c` `dos_unified_discover` |
| Descriptor / bind record identities, version | `DFV2` / `DFB2`, version 2, descriptor 48 bytes, call record 48 bytes, bind record D0h bytes | `src/kernel/vm/dos_unified.h` |
| Feature bits | 3Fh: direct, local 11xxh, lifecycle, critical continuation, two-phase late bind, single country-1/CP437 set | `dos_unified.h` `DFV2_FEATURES` |
| ROM window | F000:1C00–1C3F: 1C00 direct `CD FE CB D2`, 1C04 local 11xxh `CD FE CB A2`, 1C08 lifecycle/bind `CD FE CB E2`, 1C0C critical continuation `CD FE F4 C2`, 1C10 descriptor; 1C40–1FFF stays free | `dos_unified.c` `dos_unified_rom`, asserts in `dos_file_vm.c` |
| Role bytes | D2 / A2 / E2 / C2 | as above |
| Driver identity | device `CIUKIDF$`, control block `CIUKIDFC` v2 at header+12h, identity `CIUKIDF2 F3-56 1` | `third_party/freedos/unified/ciuki/fork/drivers/ciukidf.asm` |
| Kernel identity | `CIUKIDOS K2043 2` | `third_party/freedos/unified/ciuki/fork/kernel/ciukinit.c` |
| Events | 0 = BIND in both phases, distinguished by the bind record's phase field (phase 0: driver registration at INIT, no kernel pointer; phase 1: the final layout after `init_kernel()`); 1–7 as above; 8 issued only by the monitor | `dos_unified.c`, `ciukidf.asm` |
| Profile | `kernel=unified` (value 2) only, DOS=LOW required: the final bind refuses a kernel text or data range outside conventional memory | `dos_file_vm.c`, `dos_unified.c` |

No other number is reserved by f3-56.

f3-57 additions, reserved by the lead in f3-57 Amendment 1 (2026-10-21 21:52;
private wire only, no lifecycle selector, no public ABI; rationale in
`docs/validation/f3-57-unified-file-channel.md`). The f3-56 monitor-only
PENDING continuation (1C0C) stays for requests that have no INT 24h frame:

| Item | Value | Source |
| --- | --- | --- |
| Call status | 2 = CRITICAL (local role only): AX = INT 24h AH/AL, DI = cause, BP:SI = device; the driver raises it with INT 2Fh/1206h | `dos_unified.h` `DFV2_STATUS_CRITICAL`, `ciukidf.asm` |
| Retry word | call record +2Ah: 0, or 1 = Retry of the previous CRITICAL request (+2Ch–2Fh stay zero) | `dos_unified.c` `parse_call` |
| Fail result | 53h | `DFV2_FAIL_ON_INT24` |
| Control block | `CIUKIDFC` v3, 24 bytes; +16h = offset of the policy byte (1 = `/LOCAL`) | `ciukidf.asm`, `hdr/ciuki.h` |
| Identities | driver `CIUKIDF2 F3-57 1`, kernel `CIUKIDOS K2043 3` (supersede the f3-56 rows above) | `ciukidf.asm`, `ciukinit.c`, `dos_unified.c` |
| CDS publication | owned drives `C000h` (IFS) at event 0 phase 1 commit | `dos_unified_ifs.c` |
| Refused activation | the monitor stops the VM at the event 0 phase 1 gate call (`DOSVM_FAULT`) with one record `[dosvm] unified_activation_refused reason=<token>` ([a-z0-9_]), unless CIUKIDF.SYS has the `/LOCAL` policy; no event number added | `dos_unified.c` `dos_unified_activation_stop`, `dos_file_vm.c` |

Reuse event selector **0** for the late BIND and **1–8** for existing meanings:
1 PSP_CREATE, 2 PSP_SELECT, 3 EXEC_BEGIN, 4 EXEC_COMMIT, 5 EXEC_ROLLBACK,
6 PROCESS_EXIT, 7 TSR, 8 VM_DESTROY. INIT discovery/driver registration does
not issue 0. f3-57 activation is part of 0's transaction, not a new event.
File operations (including checked INT21/10h metadata and 45h/46h reference
updates) use their DOS operation identity on the file/callout path and native
reserve/commit/rollback; never overload lifecycle 3/4/5 with file transactions.
No additional selector is requested now. If implementation proves an operation
cannot be represented, stop that interface change and ask with its missing
transition and evidence, not a speculative number allocation.

For a managed-drive call, each enumerated already-marshalled site invokes the
registered local backend using its own 11xx convention. The GPL guest driver
translates it into the DFV2 checked marshalled-callout ROM role.
Unowned calls continue to the original INT2F chain. The VMM accepts INT FE only at that role's
immutable published address for a live binding. It checks the registered
caller/frame, guest memory, PSP, SFT token and generation. CHAIN applies only
to unowned requests; owned drive failures return a DOS error. DONE patches
the appropriate saved FLAGS; PENDING suspends in the monitor and resumes
once. Publish separate stack diagrams for direct INT21, each 11xx site and
lifecycle calls in f3-56; the far-CALL's four bytes do not replace the wrapper
stack or original application interrupt frame. A handled local call has no
intervening INT2F frame. Unknown multiplex requests chain once untouched.

**Lead-confirmed fork-local IFS seam:** a globally installed network redirector
conflicts with the unchanged battery. The `multiplex`
probe in `tests/host/dos/cases.py:719–729` requires public 1100 to return AL=0;
RBIL requires FF for an installed redirector. Both cannot be true in the
same profile. The confirmed choice is a **fork-local IFS backend at the seven
marshalled callout sites**. Keep public
1100 absent and public 11xx chaining/error behavior unchanged; advertise the
local backend only through its negotiated DFVM capability. Do not intercept
arbitrary application's INT2F as a privileged request. This preserves the
preferred upstream marshalling and the unchanged test with per-site kernel
hooks before each original INT2F instruction. The public 1100h probe continues
returning AL=0; its existing assertion stays unchanged.
Unsupported printer/5E/5F calls never report blanket success. Future F6
redirectors coexist through the original unowned chain.

## Features and shell decision

| Family | Disposition |
| --- | --- |
| DOS process/MCB/console/vectors, COM/MZ/overlay loader | Upstream-equivalent baseline; fork lifecycle hooks and regression tests retain known behavior. |
| Native file bridge, FCB edge semantics, CP437 NLS, DFVM | Port into fork and Ciuki binding driver as above. Preserve behavior, not the old sector parser. |
| `VER`, boot banner, shell name and prompt | CiukiDOS identity in fork + shell, with prominent FreeDOS/FreeCOM credits and retained license notices. Binary DOS version queries remain compatibility data. |
| Builtins, command lookup, history/completion, VM exit, launch and records | Port to the shell/driver; full mapping in CiukiDOS inventory. |
| HLT/INT28/2F1680 idle, virtual XMS/EMS/DPMI/mouse/video | Reuse upstream idle where equivalent and existing VMM services; retain missing yield behavior. Do not install competing memory/device owners. |
| Old loader ABI, CLFN sector entrypoints and old embedded desktop | Retire only from the unified runtime where there is a proved replacement; retain their old-guest/future-DOS sources. No restoration or build of the floppy profile. |

Choose a **source-built FreeCOM 0.85a fork** with the CiukiDOS identity and
ported Ciuki commands. `F:README.md:65–74`, `shell/cmdtable.c`, `cmd/{if,for,call,goto}.c`
and `shell/batch.c` provide an actual batch engine, environment, pipes and
redirection. The current canonical shell is not the embedded Stage1 UI:
`scripts/build_dos_image.py:238–244` installs the 113-line
`src/com/dosvm_shell.asm` wrapper and `shell.asm` with `COMMAND_COMPAT=1`.
That interpreter dispatches the small builtin list; the wrapper executes
AUTOEXEC lines through `/C` but supplies no general IF/FOR/CALL/GOTO engine.

This is source evidence for choosing a batch-capable foundation, not evidence
that all library installers already pass. f3-58 must run synthetic batch
matrices and the approved public DOS corpus; f3-59 closes every title and
installer with lead-owned runtime evidence. No private title list is read,
named or copied in this contract. Failed compatibility is repaired within the
contract, never by patching game binaries or weakening reference assertions.

Install the user shell as `SHELL.COM`; provide `COMMAND.COM` as a deterministic
copy/entry alias of the same shell for COMSPEC and DOS programs. Set COMSPEC
and PATH consistently. Preserve the Ciuki `/C`, `/K` and `/W` entry behavior
where the existing window runtime uses it; resolve any FreeCOM switch conflict
explicitly in the shell adapter. Keep the known prompt shape and command spellings;
replace its product label with `CiukiDOS SHELL` as the owner requires. Preserve English
messages and add the project tagline `Classic computing, one woof at a time.`
where the shell displays product identity. Credits must remain available
from VER and HELP; brand changes must not falsify AH30/3306 compatibility.
FreeCOM's own internal version/date and credits remain recorded in VER's
detailed output. Replace build date/time nondeterminism through documented
source changes in f3-58, not binary hex patches.

Preserve Ciuki PATH as a real environment variable initialized to the known
search directories, rather than the old read-only display. Preserve WHERE,
RUN, PWD, CLEAR, MOVE/RENAME aliases, queued REBOOT/SHUTDOWN/status/cancel,
and EXIT/QUIT's clean VM-window close semantics. FreeCOM PATH/SET behavior
must support installers. Power requests reuse the existing scoped shell/VM
interface, as the lead decided; no new capability or host-power authority is
requested. Do not transplant bare-metal reset/APM writes into the native desktop.
Preserve any legacy-only
behavior only in the old personality and identify it as such in tests.

**Amendment: the shell fork's first patch (fx-batchpause, 2026-11-27,
[fx-batchpause.md](../validation/fx-batchpause.md)).** Until this amendment
the fork guest shipped the pinned FreeCOM 0.85a release binaries
(`BIN/COMMAND.COM` and `XSWAP/CMD-IT.COM`; their C runtime banner reads
"Open Watcom Contributors 2002-2021", an Open Watcom 2.0 runtime): f3-58 was
never started. The fork guest now installs the source-built
shell this section chose, with one patch and no other f3-58 item:

| Item | Value |
| --- | --- |
| Sources | `freecom-0.85a-sources.zip` (pin above) plus `ciuki/patches/0003-freecom-shell-state.patch`, pinned with its postimages in `ciuki/shell.json` (four for the shell state; five more since fx-doslongpath, 2026-11-28: the long-path buffers of `$P`, `getshortfilename`, DIR, TAB completion and the XMS-swap EXEC name, `docs/validation/fx-doslongpath.md`); strict application, no offset or fuzz (`scripts/unified_shell.py`) |
| Change | `shell/batch.c` `ciukiShellState()`: INT 2Fh AX=C149h BX=4853h CX=0002h, DH=state (0 a command line was taken, 1 waiting for an interactive command line, 2 a batch file started or ended), DL=batch files in progress. Called around the interactive `readcommand` (`shell/command.c`) and at `batch()`/`exit_batch()`. `shell/ver.c`: `- CiukiDOS 1` in the version string and the fixed date `Nov 27 2026 00:00:00` in place of `__DATE__`/`__TIME__` |
| Build | upstream's `build.sh wc <language>` (XMS swap, heap patched to 6 KB), unchanged, with the Open Watcom 1.9 tools of `config/openwatcom.json`; English `COMMAND.COM` 85,678 bytes, Italian `IT\COMMAND.COM` 88,775 bytes at fx-batchpause; 85,666 and 88,763 bytes with the fx-doslongpath postimages (2026-11-28) |
| Runtime | the link map names FreeCOM's own four libraries and `lib286/dos/clibs.lib` (95 modules; Sybase Open Watcom Public License 1.0, the pinned support file); the compiler's default-library records also name `math87s.lib` and `emu87.lib`, which the pinned tool set does not hold: Wlink warns (W1008) and resolves every symbol without them |
| Qualification | H57 builds both languages twice (different roots and input times), requires identical bytes and records the two builds in `fork-qualified.json` (`shell_first`, `shell_second`); the installer, the Startup Disk payloads and the read-back take the shell only from that record |
| Identity | `/D48/UNI.JSN` `shell.personality` = `ciukidos-shell-fork` with the manifest, patch and release-binary hashes; `/D48/SHELL.LIC` stays FreeCOM's licence text; `CIUKIDOS.TXT` names the patch and the C runtime |
| Reference | the conformance reference guest and the pristine unified profile keep the release binaries |

The monitor's use of the announcement is in
[execution-abi.md](execution-abi.md) (fx-batchpause). The call is harmless
without the monitor: nothing serves multiplex number C1h with BX=4853h and
the registers return unchanged. Branding, the ported Ciuki commands and the
other rows of f3-58 are not part of this amendment.

## Memory and device boundaries

Do not raise any VM memory cap to make the new DOS fit. Existing VMM ownership
of low memory through 0010FFEF, A20/HMA, XMS, EMS, DPMI and pageable pool is
unchanged. Boot FreeDOS with DOS=LOW initially, matching the pinned reference;
do not add HIMEM, EMM386 or CWSDPMI. No HMA/UMB optimization is authorized
before conventional/upper/reserved memory is measured on the supported
profile and reviewed. BIOS VGA/ROM/EBDA reservations stay in force.

K `mkfiles/generic.mak:37` uses LOADSEG=0060; FreeDOS relocates its resident
data/code and allocates MCB-backed drivers/FreeCOM. It is **not** the old
CIUKIDOS header loaded at 0900 with runtime segment 0300 and F000-byte extent.
f3-55 must use the existing pinned FAT16 FreeDOS boot path, not prefix the
FreeDOS binary with the old header or pretend its relocation is unchanged.

| Region/owner | Required measurement and constraints |
| --- | --- |
| IVT/BDA, ROM and VGA/EBDA | Existing VMM mappings and protected synthetic ROM; validate all new gate reservations without consuming game RAM. |
| Conventional DOS | Report kernel resident paragraphs, buffers, SFT/CDS, driver+stack, shell resident/transient/environment, largest MCB and total free paragraphs before/after binding and EXEC. Compare old, pristine reference, unmodified rebuild and unified guest on the same profile. |
| HMA/UMB | Existing virtual host owns backing; DOS=LOW for initial acceptance. No duplicated XMS/EMS driver or unmeasured relocation. |
| Extended memory/DPMI | Same host services and admitted limits; no replacement extender. Quake go32/DJGPP and DOOM DOS/4GW are distinct regression paths. |
| File cache/overlay | Reuse f3-47 and global cache accounting; no second local runtime FAT writer or duplicate resident data cache. |

No physical-memory measurements are claimed by f3-54. Record these before
any later memory-policy proposal. The first conventional/upper memory
measurement of the `kernel=unified` guest (2026-10-24, host replay on the
production VM code) is in
[dos-dpmi-contract.md](dos-dpmi-contract.md#dos-box-memory-xms-in-front-of-the-guest-int-2fh-chain-2026-10-24):
the kernel's INT 2Fh does not chain AH=43h, so the VMM now answers XMS
discovery in front of it; DOS=LOW and the HMA/UMB rule above are unchanged.
The second measurement (2026-10-25,
[dos-dpmi-contract.md](dos-dpmi-contract.md#dos-box-memory-umbs-linked-share-high-the-emmxxxx0-device-2026-10-25))
is recorded there: the fork profile becomes `DOS=UMB,LOW` with `LH SHARE`;
kernel text and data, SDA, SFT, CDS and every device header stay
conventional, so the final-bind rule is unchanged, while the DFV2 lifecycle
checks accept a process (PSP, arena header, JFT) in the VM's UMB arena that
the monitor publishes (`dos_unified_upper`). `CIUKIEMM.SYS` only names the
VMM's EMS in the device chain (`EMMXXXX0`); it is not a second EMS owner.
The third measurement (fx-dosmem, 2026-11-01,
[fx-dosmem.md](../validation/fx-dosmem.md)) moves the fx-dosdrive query DPB
bank out of kernel data. It becomes DOS system data, an RBIL 01633 `E`
sub-block that the kernel allocates at the late bind, in the UMB arena with
DOS=UMB. The final bind accepts it there or in conventional memory. Every
structure listed above stays conventional. Desktop/window rendering and virtual BIOS
belong to CiukiOS, not the FreeDOS fork. Preserve the exact approved Ciuki
portrait and original splash; no asset is regenerated by this transition.

Amendment for device headers in the UMBs (fx-emmhigh, lead decision
2026-11-01, [fx-emmhigh.md](../validation/fx-emmhigh.md)). A device header
may live in the VM's published UMB arena (`dos_unified_upper`) when
`DEVICEHIGH` loaded it from a UMB-capable configuration. Kernel text and
data, SDA, SFT, CDS and the NUL header stay conventional, and so does the
`CIUKIDF$` header with the registered driver extent. The final bind walks the
device chain from NUL and accepts each header in conventional memory or
inside the published upper arena; it refuses a header anywhere else above
conventional memory (video RAM, the EMS frame, ROM, the HMA, an unpublished
or overrun arena). The DFV2 lifecycle checks read no device header, so they
are unchanged. The fork profile loads `CIUKIDF.SYS` with `DEVICE=` and
then `CIUKIEMM.SYS` with `DEVICEHIGH=`: FreeDOS 2043 links a pending DOS=UMB
only after a `DEVICE=`/`DEVICEHIGH=` line has loaded a driver, as HIMEM and
EMM386 precede `DEVICEHIGH` in MS-DOS. Without DOS=UMB, `DEVICEHIGH` loads
the driver low.

## Toolchain decision

Choose **Open Watcom C/C++ 1.9 Linux host tools**, the fixed `ow1.9` release,
plus pinned NASM 3.02 already in the SDK, for the initial 386/FAT32-capable
kernel. `K:makefile:74–122`, `config.m:1–71`, `mkfiles/owlinux.mak:1–19`
and `watcom.mak:5–38,67–69` already implement this path with wmake, wcc,
wlink and wlib, packed structures and DOS target conventions. Host GCC builds
exeflat and utilities. Record/pin the host compiler and libc environment too.
The workstation exposes `/lib/ld-linux.so.2`; actual installer/tool execution
is an f3-55 host gate, not inferred from that path's existence.

The lead has selected both assets and must acquire them under
`build/downloads/openwatcom/`, SHA-256 pinning them in `config/openwatcom.json`
using the schema in f3-55:

- [open-watcom-c-linux-1.9](https://github.com/open-watcom/open-watcom-1.9/releases/download/ow1.9/open-watcom-c-linux-1.9),
  83,959,748 bytes; the release lists MD5 `960fe6b5cf88769a42949f5fedf62827`,
  useful as a cross-check, **not** our SHA-256 pin.
- [open-watcom-1.9.0-src.tar.bz2](https://github.com/open-watcom/open-watcom-1.9/releases/download/ow1.9/open-watcom-1.9.0-src.tar.bz2)
  27,927,922 bytes; preserve source and license provenance. Verify asset
  availability/content before recording pins. Both hashes remain for the lead
  to fill; this documentation does not create the configuration file.

### Build evidence still required

No toolchain download, installation or kernel build was performed in f3-54;
no SHA-256 is invented. f3-55 cannot accept a mutable latest/daily installer
or a locally installed unpinned compiler. OW2 supports Linux x64, but changing
code generation is unnecessary for this baseline. gcc-ia16 is a real supported
alternative (`K:mkfiles/gcc.mak`, not ordinary i686 GCC/DJGPP); it adds a
compiler/binutils/runtime pin chain and different object/link/flatten paths.
Turbo C variants are listed in `K:config.b:35–47`, but require DOS-host tools,
additional proprietary-license analysis and an emulation build dependency.
Existing JWasm/JWlink and DJGPP are not substitutes for this kernel's 16-bit
C calling conventions and NASM sources.

OW's license is **Sybase Open Watcom Public License 1.0 (Watcom-1.0)**, not
GPL. Compiler use is distinct from linking its runtime into the GPL guest.
For the kernel, the Linux top-level makefile deliberately creates an empty
`lib/libm.lib`; `K:kernel/kernel.asm:887–897` provides unsigned multiply/divide
helpers. f3-55 must verify the link map contains only the source-built kernel
and device library and no Watcom CRT/startup/math objects. Do not run the
DOS `lib/makefile` recipe that extracts `i4m` from Watcom `clibm.lib`.

FreeCOM uses a C runtime, so f3-58 must audit its actual link map and the
selected toolchain runtime terms. The upstream [runtime-license discussion](https://github.com/open-watcom/open-watcom-v2/discussions/382)
does not grant an exception; no generic GPL-compatible runtime exception is
assumed. If linked runtime rights cannot be established, use a separately
SHA-pinned gcc-ia16 build for FreeCOM (supported by `F:docs/compile.txt:8–20`)
with its applicable GCC runtime exception and libc terms recorded. Escalate
that concrete link result to the lead; it does not justify silently shipping
an unreviewed mixed-license binary. Kernel compiler selection remains OW1.9.

f3-55 baseline build configuration: `BUILDENV=linux`, `XCPU=386`, `XFAT=32`,
`LOADSEG=0x60`, pinned XNASM, `XUPX` empty/unset, no debug flags. From each
fresh source extraction write only `config.mak` as an external build input
and invoke `make all` in that extraction with WATCOM and PATH pointing to
the pinned tools. No production image build in implementer sandboxes.
Uncompressed output is a standard supported configuration and avoids a new
UPX pin; it does not reproduce the compressed release bytes. Pin environment,
locale/timezone, file mtimes, host compiler, tool versions and configuration;
compare two clean build outputs and source manifests under **different actual
compiler wall-clock calendar dates**, not just roots/mtimes. H55-02 records
the clock seen by the compiler for each run and a fixed source epoch; changing
file mtimes or environment variables alone is insufficient. A narrowly scoped
host clock fixture may provide the two dates without changing the system clock;
prove the compiler observes them with an unfrozen date/time control. Audit `__DATE__`,
`__TIME__`, `__TIMESTAMP__`, linker timestamps and source paths. If they alter
the kernel bytes, preserve the failing evidence and seek a documented minimal
build reproducibility patch; never label a patched build “unmodified”.

## License and source delivery

The companion [per-file ledger](unified-dos-licenses.tsv) has 1,017 rows: all
983 files in the three pinned nested source archives, eight package binary/notice
members and 26 Ciuki input files selected for port/reuse. Each row lists origin,
raw SHA-256, license basis and use. It is a source
inventory, not an automatic license grant. Package-level assignments are
explicitly distinguished from file notices and unresolved imported binaries.
No FreeDOS/FreeCOM source is copied into tracked code by f3-54.

| Component | Terms and disposition |
| --- | --- |
| FreeDOS 2043 | GPL-2.0-or-later, as its notices state, including Pat Villani/DOS-C and subsequent contributors. Preserve `COPYING`, authors, file notices and modified-file dates. Keep Public Domain attributions in `sys/fdkrncfg.c` and credited portions; do not relabel those authors' work. |
| Ciuki kernel/driver additions | New fork-specific implementation must be GPL-2.0-or-later. Existing GPL-2.0-only files cannot simply be relabeled. The owner has been asked for the grant; f3-56 and f3-58 do not start until the lead records that answer. f3-55's unmodified upstream work may start without it. |
| FreeCOM 0.85a | Pinned package says GPL-2.0; distribute the shell conservatively under GPL v2 and preserve actual file notices. Bundled SUPPL contains LGPL-2.0-or-later notices and separate texts (`F:suppl/src/copying{,.lb}`). Build the supplied mini-SUPPL from source, not an opaque .LIB. Include its source, modifications and relinking materials as required for the chosen distribution route. |
| SHARE 08/2006a | Separate reference-only COM, package LSM says GPL without a precise version grant. Preserve original binary/source/LSM rather than invent a later-version permission. Unified native sharing/locks belong to VMM; do not load a competing SHARE over them. |
| SYS FAT16 boot template | GPL-2.0-or-later; exact template `boot16.bin`, authors and `K:boot/boot.asm` source accompany images using it. Wrapper MBR/build glue is separately attributed. |
| Ciuki VMM/native FS/probes | Existing repository licenses, separately linked native binary/test executables; no FreeDOS implementation transplant. Shared ABI specifications are documented; native and guest code do not import one another's private structs. |
| OW1.9 / NASM / host compiler | Build-time tools retain their own terms and pins; audit linked runtime separately as above. NASM is BSD-2-Clause; existing SDK provenance remains authoritative. |
| Portrait/Tango/book/manuals | Portrait is separately owned, Tango is Public Domain, book/manuals are research only. No relicense or redistribution of supplied Microsoft media. |

The separate-binary/address-space design avoids combining FreeDOS and native
CiukiOS kernel implementation code. It does not license copied code or waive
source obligations. Choose the GPLv2-compatible option for components when
required; do not assert that a GPL-only imported file gained “or later”.

For each distributable image f3-55 onward must install
`system/licenses/CIUKIDOS.TXT` (origin, build/fork identity, notices, modifications,
source path and hashes), `FDK-GPL2.TXT`, `FREECOM.TXT`, `SUPPL.TXT` and any
other shipped component's notice. Place the complete corresponding source
archive beside the released image (kernel fork, shell, driver, exact upstream
sources, patches and scripts/configuration needed to rebuild); publish its
SHA-256 and immutable downloadable URL in CIUKIDOS.TXT and release metadata.
The archive must actually be available at distribution time. A link to
upstream master alone is insufficient for modified code. Source for any
shipped boot code and linked support objects is included. Follow the existing
Tango practice of preserving source archive, exact notice and credits, without
claiming Tango's license applies to CiukiDOS. Lead selects and records the
actual source publication URL; f3-54 creates no release offer or upload. The
owner has been asked to approve the GitHub repository plus a per-release
corresponding-source archive and hash. That answer is also a start gate for
f3-56/f3-58; no repository URL or permission is invented here. f3-55 may prepare
the upstream build/source packaging meanwhile; actual distribution still needs
the approved destination and independently fetched archive/hash.

## Transition and gates

Keep three identities separate: current old CiukiDOS guest; immutable pristine
FreeDOS reference with bridge disabled and SHARE enabled; new source-built
unified CiukiDOS guest. The new guest is opt-in until acceptance. Each gets
kernel/base/content-specific COW namespaces. Existing per-game choices and
base SHA/hash-cache behavior remain stable; never reuse an old overlay after
changing its filesystem/kernel identity. The lead reserves the exact existing
BOOT.CFG/DOS Box setting **`kernel=unified`** and **schema value 2** for the
per-game kernel choice. Preserve `ciukidos` and the pristine reference's current
value, default and stored meanings; extend the existing `kernel` setting rather
than inventing a separate guest option. Reject invalid values and missing
unified images locally. f3-59 alone migrates the default after all gates pass.

| Gate | Required closure |
| --- | --- |
| f3-55 | Lead pins both OW1.9 assets/configuration; upstream work may start before owner rights/source-destination answer. Two identical clean unmodified kernel builds across different compiler calendar dates, host boot/layout and `kernel=unified`/schema2 checks; lead boots beside old/pristine guests. |
| f3-56 | Owner rights/source-destination answer recorded and DFV2 ROM reserved; two-phase late binding/lifecycle, all seven callout frames, checked FCB-close metadata/arithmetic and NLS/H50 tests; v1 unchanged. |
| f3-57 | Every coverage/gap row and frozen drive matrix through one native owner; activation after init_kernel/before DoInstall, H49/H50 and FCB metadata matrices; unchanged f3-48 base cases pass at 100% against pristine reference. |
| f3-58 | Source-built CiukiDOS FreeCOM shell, all commands, synthetic installer/batch tests, launch/records/idle regression, credits and reproducible shell bytes. |
| f3-59 | Every approved DOS-library title and original installer completes the lead's full validation; 100% base battery plus appended new cases; DPMI/audio/input/video/exit, resource and T23 performance closure; only then default change and diary-recorded old-guest retirement. |

The f3-48 battery's existing programs, tags, expected assertions and reference
profile are not changed to accommodate the fork. Append new cases for new
behavior. Test the local IFS capability through DFVM and guarded callout
fixtures; public 1100 remains absent as above. Do not normalize away a baseline
failure. Any incompatible original probe is a lead decision to resolve before
implementation, not permission to edit that probe.

Acceptance rejects missing cases, identical unsupported errors, trace drops,
timeouts, stale generations and nonzero ledgers. Lead runs runtime comparisons;
Codex runs host suites sequentially at `nice -n 19`. Preserve script-defined
sanitizer settings; never add an environment override to turn off leak
detection in scripts which do not do so. No new `panic()` path is permitted.
All unexpected guest failures remain local DOS errors, rollback or contained
VM stops.

Retirement requires both 100% conformance and **every** library title, not
just the three public shareware anchors. Host-only evidence cannot close
either runtime gate. The lead records the source/image hashes, serial/disk
logs, all titles' private acceptance outside tracked files, the default
switch and the retirement diary entry. Preserve the future DOS-personality
source until explicitly retired for that purpose too. No intermediate hardware
image is requested by this contract; existing owner limits on QEMU remain.


## fx-doscp850 amendment: Italian DOS national language support

The lead's 2026-11-14 decision supersedes the CP437-only country/NLS
requirements above (including the DFV2 feature description). A new Italian
session uses country 039 and OEM 850; English keeps country 001/OEM 437.
Selection is fixed for the session lifetime. This is Windows 98 V86 DOS-box
behaviour, not Windows NT NTVDM.

Research and repository audit:

- Windows 98 Resource Kit, Appendix A, “International Windows 98”,
  “Changing the Code Page” (`build/rskt/wrkappa_3.htm`, read-only owner media):
  regional settings and keyboard setup install the matching MS-DOS country,
  code page and keyboard. DOS keeps the installed page; CHANGECP adjusts
  fonts and configuration. Chapter 27, “General Troubleshooting”, lists
  COUNTRY.SYS, NLSFUNC, DISPLAY and KEYB among the upgraded MS-DOS 7.1
  components (`wrkc27_3.htm:462–556`); its MS-DOS mode section describes
  the separate single-application environment. This amendment concerns
  the V86 sessions hosted by CiukiOS.
- [Microsoft MS-DOS 6.22 COUNTRY.TXT, Q117850](https://jeffpar.github.io/kbarchive/kb/117/Q117850/),
  sections 1.3 and 4: Italy is 039, preferred page 850, keyboard IT
  (IDs 141/142); COUNTRY and DISPLAY/MODE/KEYB configure distinct parts.
- [FreeDOS COUNTRY](https://help.fdos.org/en/hhstndrd/cnfigsys/country.htm),
  [NLSFUNC](https://help.fdos.org/en/hhstndrd/base/nlsfunc.htm),
  [DISPLAY](https://help.fdos.org/en/hhstndrd/base/display.htm) and
  [KEYB](https://help.fdos.org/en/hhstndrd/base/keyb.htm): the kernel already
  supplies fixed NLS; NLSFUNC adds swapping, DISPLAY manages fonts, and KEYB
  translates the keyboard. CiukiDOS supplies these fixed-session functions
  in the fork and virtual BIOS rather than loading redundant TSRs.
- [FreeDOS country source](https://github.com/FDOS/country/blob/master/country.asm),
  verified against `kernel/country.asm` in the pinned K2043 source archive:
  use `it_850`, `ucase_850`, `it_collate_850` (= `en_collate_850`), empty
  DBCS, Italian S/N. Preserve the kernel's character-map far pointer.
- [GetOEMCP](https://learn.microsoft.com/en-us/windows/win32/api/winnls/nf-winnls-getoemcp)
  returns the system OEM page, and
  [MultiByteToWideChar](https://learn.microsoft.com/en-us/windows/win32/api/stringapiset/nf-stringapiset-multibytetowidechar)
  defines CP_OEMCP as that same page. ANSI remains 1252; native paths stay UTF-8.
- [Microsoft's FAT specification, version 1.03](https://cscie92.dce.harvard.edu/fall2025/Microsoft%20Extensible%20Firmware%20Initiative%20FAT32%20File%20System%20Specification%2C%20Version%201.03%2C%2020001206.pdf),
  pp. 29–32: Unicode LFNs preserve the name; an unrepresentable OEM alias
  character becomes `_` with the lossy flag and a collision-checked numeric
  tail. Apply that rule to CP850 characters absent from the existing disk's
  CP437 aliases (for example `À`), without widening the other supported-name
  limits. INT 21h/71A8h generates its basis in the session page, separately
  from the native disk encoding.
- [Microsoft's CP850 mapping](https://www.unicode.org/Public/MAPPINGS/VENDORS/MICSFT/PC/CP850.TXT)
  defines the OEM/Unicode boundary. [Italian keyboard](https://learn.microsoft.com/en-us/globalization/keyboards/kbdit)
  and the pinned FreeDOS MKEYB `KEYDEFIT.H` establish the vowel and modifier
  positions; CP850 has no euro character (CP858 is a separate page).

The previous implementation changed only the reported country to 039 while
leaving page 437, guest uppercase/collation, filename conversion, keyboard
translation and VGA ROM fonts unchanged. Replace that split with one
country-selected package, snapshotted and protected by the existing DFV2
bind checks. All IFS/LFN OEM boundaries use the session page. Native FAT
storage retains its existing encoding; a legal OEM 8.3 Unicode leaf can be
presented directly through the IFS, with the stored alias used otherwise.
This avoids reinterpreting existing disk bytes when opening another locale.
Classic find/next and wildcard deletion match the session's presented 8.3
name with the existing DOS wildcard matcher, retaining the native directory
cursor, attribute checks and access filtering. This also covers a CP850
8.3 leaf whose physical CP437 alias requires a lossy numeric tail.
Use the already licensed, pinned FreeDOS EGA.CPI page 850 at all three VGA
sizes, including BIOS reloads and full-screen plane uploads. Preserve
FreeCOM's pinned Italian shell. Its pinned `strings/italian.lng` declares
`Codepage: 850`; the shipped `CMD-IT.COM` contains those exact accented
message bytes. All six accented byte values in that translation are also
shared with CP437, so the source declaration is the encoding authority.

The kernel console keeps English diagnostic strings and unchanged serial
bytes. Its screen history decodes UTF-8 Latin-1 letters and renders an
additional deterministic Inconsolata CFN range; it does not translate logs.
Host evidence belongs in `build/codex/fx-doscp850-report.md`; runtime QEMU,
image construction and integration remain the lead's responsibility.

### fx-rfix-dos cross-review correction

The [correction record](../validation/fx-rfix-dos.md) qualifies the pinned
table above: replace the upstream `ucase_850[98h] = 99` typo with `98h` in
both the guest and the binding oracle. U+0178 is absent from CP850; retaining
ÿ preserves filename identity and restores idempotent uppercasing.

A legacy CP437 alias that CP850 cannot represent receives a collision-checked
session alias of the form `_~000123.EXT`: the six decimal digits encode the
native directory entry index plus one. Candidate prefix characters vary on a
collision with a real name or a directly representable session name. Different
native indices retain different numeric tails, including after another file is
deleted. The same component resolver serves classic and LFN input paths;
enumeration, canonical short paths and SFT names share its presentation rule.
Native aliases remain the addresses used for access filtering and wildcard
mutation. No disk alias is rewritten and no persistent session alias cache is
introduced. All scratch belongs to the serialized binding. Exhausted candidates
or a provider without a usable FAT entry index return an explicit error.

USER32 OEM conversions select KERNEL32's `GetOEMCP` once per conversion.
Italian keyboard translation preserves the existing left-Alt BIOS number-row
words; AltGr and Ctrl+Alt retain their separate layout rules. VGA console text
cells convert Latin-1 history to CP437, using `?` when the ROM page has no glyph.

## fx-doslongpath amendment: long paths and the working directory (2026-11-28)

Lead decisions of round 2 (`docs/directives/fx-doslongpath.md`); evidence in
[fx-doslongpath.md](../validation/fx-doslongpath.md).

1. **71xxh paths reach MAX_PATH.** Every 71xxh path input and output, 7160h
   CL=01h included, holds up to 260 bytes with the NUL. Microsoft's Windows 95
   reference for 7160h CL=00h/02h sizes the destination for "the largest
   possible Windows 95 path (260 characters, including the drive letter, colon,
   leading backslash, and terminating null character)"; the Windows 98
   Resource Kit (`wrkc10_7.htm`) gives "Maximum path length is 260 characters,
   including NULL (compared to 80 characters for a short name)"; DOSBox-X's
   `DOS_Int21_7160` writes the whole short path. RBIL's "67-byte (possibly
   128-byte)" for CL=01h is not a Windows limit and is not applied.
2. **A path over its limit is DOS error 3 (path not found)**, with the caller's
   buffer unchanged. RBIL lists 02h/03h as the 7160h errors and 03h for 3Bh
   and 713Bh; the FreeDOS kernel this image runs answers the same: its
   `truename()` stops an over-long path with `PATH_ERROR` (`kernel/newstuff.c`
   `addChar`), and `DosChangeDir()` returns `DE_PATHNOTFND` when the result
   does not fit `cdsCurrentPath` (`kernel/dosfns.c`). The internal ENAMETOOLONG
   is no longer reported as error 87.
3. **The working directory keeps the 66-character limit of MS-DOS, as Windows
   95/98 do.** The CDS current path is 67 bytes (RBIL table 01643): 66
   characters with drive and colon, counted on the 8.3 form. Microsoft KB
   [Q154059](https://jeffpar.github.io/kbarchive/kb/154/Q154059) states that on
   Windows 95 "the MS-DOS limitation of 66 characters, including the drive and
   colon, still applies. Long filenames are counted as 8 characters when
   determining the total length of a directory", and classes it "by design".
   IFSMgr's per-VM `pv_curdir[32]` (Stan Mitchell, *Inside the Windows 95
   File System*, O'Reilly 1997, ch. 12 `IFSMgr_Win32GetVMCurdir` and
   appendix C) stores the current directory per drive for Win32 callers; no source shows a DOS VM using it to hold a
   directory the CDS cannot. CiukiDOS therefore follows Windows: 3Bh and 713Bh
   to a directory whose 8.3 path exceeds 66 characters fail with error 3 and
   leave the current directory unchanged; 47h always fits its 64-byte buffer;
   7147h returns the long form, up to 260 bytes. Files, Run and the Start menu
   refuse an MS-DOS program whose working folder exceeds the limit with a
   message (English and Italian) naming the limit, the folder's MS-DOS length
   and the remedy (a shorter folder such as `C:\GAMES`); no Microsoft source
   shows the exact Windows 98 text. The DOS Box typist keeps its 66-character
   check (`apps/dosbox/startup.h`). The decision follows Windows and adds no
   CiukiOS restriction (lead, 2026-11-28 20:41).
