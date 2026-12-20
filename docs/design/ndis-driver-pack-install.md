# f6-07 local driver package import

Current state: Round 11 (last section): NDP v5 with INF-named destination
files, DelFiles and DelService applied by the SYSTEM transaction. Earlier:
Round 9 continuation: NDP v4 captures the NT installation language;
NDP v3's 192 private records and exact v1/v2/v3 readers and seals remain. Global
registry declarations and the ownership-ledger digest retain their v2 layout.
The live broker participant now drives the private SYSTEM store journal through
ownership publication, exact hive flushes, COMMIT and retirement. Device Manager
uses that coordinator. Admission accepts its bound global registry effects and
verifies the ownership file, with pending recovery still closing admission.
The final sections record the current boundary; earlier round notes describe
their respective implementation states. Other INF effects still refuse.

The implementation follows [ND11](ndis-miniport-host-contract.md). Research
compared `scripts/build_hwids.py` with Microsoft's
[Manufacturer](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-manufacturer-section),
[TargetOSVersion](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/combining-platform-extensions-with-operating-system-versions),
[Services](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-ddinstall-services-section),
[AddService](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-addservice-directive),
[CopyFiles](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-copyfiles-directive),
[AddReg](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-addreg-directive)
and [configuration](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndisreadconfiguration)
documentation, plus the [general INF syntax](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/general-syntax-rules-for-inf-files)
for quoted fields and string substitution. The local Resource Kit, Appendix C, `wrkappc_1.htm`, describes
device-ID selection and ordered section entries. That Win98 description does
not authorize NT miniports; the NT 5.x contract supplies the target policy.

Decisions: retain INF comments, continuations, case-insensitive section names
and neutral Strings precedence, but follow the Manufacturer/models/install/
associated-service chain. Prefer complete subsystem/revision IDs and the closest
applicable NT x86 minimum version. Keep distinct INFs as explicit user choices.
Include/Needs is bounded and cycle checked; unresolved dependencies, unsupported
registry operations, executable helpers and compressed sources are refused.
Only HKR string, DWORD and binary values enter the private adapter/service tree;
this is separate from the Win32 registry. Ndi parameter metadata is retained and
validated defaults are materialized. No vendor setup command runs.

Packages use an exclusive staging directory beside their final directory.
Only a completely copied, hash-verified package with its typed registry and
versioned manifest can be renamed into place. Existing packages are never
overwritten; removal precedes replacement explicitly. An interrupted staging
directory is not an installed manifest. Filesystem error rollback is supported;
this does not claim power-loss atomicity beyond the native FAT rename/flush
guarantees. The native filesystem has no symbolic links; host adapters reject
links at every path component. All input and dependency sizes are bounded.

fx-ndis replaces the compiled binary/profile oracle with the installed INF
and actual functional bring-up; see [admission](ndis-admission.md) and
[the current pack inventory](ndis-pack-inventory.md). The manifest seal and
all dependency hashes remain integrity checks. Native source matches keep
priority even when their owner is disabled or quarantined. The installer and
boot path now start eligible installed packages through the isolated user host.

Disable/Enable use the existing kernel driver-request queue and persist the
hardware profile first. Disabling drains TX and sets the packet filter to zero;
it retains the host, IRQ ownership and pinned backing. Enabling restores the
filter and preserves the functional-admission state. A faulted host cannot be
restarted in the same boot. A previous open CKA1 attempt is skipped on the next
boot; explicit Enable clears its failure history before a new attempt.

Driver update stages and verifies the entire new package before moving the
previous package aside and publishing the new directory. A failed publication
restores the old directory; uncertain rollback keeps it disabled for recovery.
The old host's copied image, parameters and backing remain owned until reboot;
replacement takes effect after restart. Active/quarantined hosts cannot be
replaced. The driver-file sheet reads the committed manifest.

Importer bounds are eight INFs, 512 KiB per INF, 8192 entries per INF, 4095
characters per logical line, 16 dependency levels, 32 files (4 MiB each), and
96 typed registry values (256 bytes each). Scans stop at 4096 directory entries,
eight directory levels and 32 candidate INFs. Paths are at most 255 bytes and
each filename is at most 63. Unsupported extensions/flags, NT decorations
with product/suite constraints, multi-string/expand-string registry types,
additional service binaries, helper directives and compressed files are
refused rather than approximated. File-list pages show every declared file.

Successful removal drops the committed directory name first, then deletes its
bounded inventory. Failed cleanup retains a disabled tombstone with its
manifest; retry finishes it. An empty tombstone left by a failed final rmdir
can also be removed on retry. Staging recovery requires an exact matching
transaction inventory. There is no append-only installation ledger.

The larger bounded INF parser accommodates measured original Intel INFs (for
example `UIU/e1000325.inf`, 329975 bytes) and Broadcom model tables. This is an
installer input bound; the F6 runtime memory ceiling is unchanged. Microsoft
[DDInstall](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-ddinstall-section)
permits a plain installation section selected by an NT-decorated Models table.
[Network characteristics](https://learn.microsoft.com/en-us/windows-hardware/drivers/network/ddinstall-section-in-a-network-inf-file)
0x84 is physical plus optional UI metadata. [CopyFiles](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-copyfiles-directive)
WARN_IF_SKIP/NOSKIP flags retain the all-files-required transaction. Optional
[AddService event-log metadata](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-addservice-directive)
stays in a private eventlog view. Its EventMessageFile is retained as literal
text; native logging never expands an NT environment or loads a message DLL.
Global AddReg and executable helpers still refuse with a concrete reason.

The logical-line buffer follows the [4096-character INF field/string bound](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/general-syntax-rules-for-inf-files#inf-size-limits), including the terminator. Destination names, selected section names and typed values keep their smaller format bounds.

## Round 9: SYSTEM publication journal

The lead's Round 9 contract supersedes the earlier authority exclusions as
implementation requirements: preserve the selected INF's HKLM/HKCU/HKCR/HKR
effects, named file destinations, owned services and registered helper DLLs;
stage and verify everything before applying it; durably journal begin/apply/
commit and reverse only the package's owned effects on removal. The current
parser still refuses effects it cannot implement. Permission in the contract
does not make a refused directive successfully installed.

Research: the owner's read-only Resource Kit Appendix C, `wrkappc_6.htm`,
defines Install, Add Registry, Delete Registry, DestinationDirs and File-List
sections. Its LDID 12 means Windows\\Iosubsys; this differs from NT DIRID 12
(drivers), so the NT importer must not apply its directory mapping to Win9x.
Microsoft's retained [INF install example](https://learn.microsoft.com/en-us/windows/win32/setupapi/inf-install-section-example),
[DestinationDirs](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-destinationdirs-section)
and [file installation](https://learn.microsoft.com/en-us/windows/win32/setupapi/installing-from-an-inf-file)
distinguish queued file copies from registry/service installation.
[DelService](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-delservice-directive)
can stop a service, while [RegisterDlls](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-registerdlls-directive)
executes self-registration; neither can be represented by a successful no-op.
The historical Windows 98 DDK download/reference could not be retrieved by the
available network tools; no claim of reading that original DDK text is made.

Comparison with `fs/update.c`: the existing update machinery keeps immutable
verified source/rollback files until durable recovery retirement. The driver
store previously renamed the old directory aside without a durable decision
record. `fs/sysvc_drivers.c` now applies that same recoverable ordering to its
currently supported package-local effects:

* A SYSTEM-only `_ndp.lock` deny-all handle serializes install, removal and
  recovery. Admission holds a deny-write reader handle while verifying the
  catalogue. A pending BEGIN or unreadable lock refuses admission.
* After complete staging/hash/registry verification and volume flush, immutable
  copies of the next and previous sealed manifests go into `_ndp.transaction`.
  Recheck device presence, host-busy state and eligibility after staging, under
  the store lock, before publishing BEGIN; staging may have slept for disk I/O.
  BEGIN includes their names, seals, action, version, size and SHA-256. It is
  committed under a temporary name before durable publication.
* Applying a replacement detaches the old directory, then publishes the
  staged directory. An absent-target FAT rename that reserves LFN slots
  handles longer tombstone names without relying on adjacent deleted slots.
* A separately committed copy of BEGIN's digest selects roll-forward cleanup.
  Before it exists, recovery removes the uncommitted new package and restores
  the exact old directory. Removal uses the same protocol. No live package is
  deleted during uncommitted removal.
* Replay validates immutable inventories and identities, retains corrupt or
  unreadable records, and is idempotent after partial cleanup. Retire BEGIN
  durably before removing COMMIT; the opposite order could request rollback
  after its old package was already deleted. The existing FAT/VFS durability
  guarantees remain the underlying boundary.
* Recovery runs before boot/rescan admission and before the next store request,
  including safe-mode admission calls. A failure keeps new host starts closed.
  Legacy interrupted-removal markers and NDP v1 packages remain readable.

The host cut/reopen tests exercise the real SYSTEM service, FAT/VFS and sharing
checks, not a parallel transaction simulator. They cover fresh installs,
same-name/renamed updates, removals, both decision outcomes, repeated recovery,
and corrupt/truncated decision records. They inject failures after durable
boundaries; they do not claim arbitrary physical-sector power-loss coverage.

This is the durable publication portion of Round 9. NDP v2 global effect and
ownership records/migration, the SYSTEM registry-broker participant, destination
file undo, owned service stop/removal and transactional helper execution remain
implementation work. No new global mutation authority, manifest version, parser
bound or F6 memory ceiling is introduced by the publication journal.

Continuation comparison: Microsoft's [Advanced property parameter rules](https://learn.microsoft.com/en-us/windows-hardware/drivers/network/specifying-configuration-parameters-for-the-advanced-properties-page)
define numeric `int`, `long`, `word` and `dword`, minimum/maximum/step constraints,
and optional parameters that can be absent. The original Broadcom package uses
`dword` for RxMtu and an optional empty NetworkAddress. Materialize bounded
nonnegative numeric defaults as DWORDs, check the declared step from the minimum,
and leave an optional empty edit default absent. Do not turn an empty optional
address into an invalid override.
Global registry changes, DelService, executable helpers and packages
exceeding the private format's parameter count retain their specific refusals.

Round 4 comparison: Microsoft's [DelReg directive](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-delreg-directive)
defines HKR-relative key/value deletion and the KEYONLY_COMMON/32BITKEY flags.
The upstream [ReactOS SetupAPI install implementation](https://doxygen.reactos.org/df/d7f/dll_2win32_2setupapi_2install_8c_source.html)
processes Include/Needs first, then DelReg before AddReg, regardless of directive
placement. Apply that order to each selected section. Deletions operate only on
the new package's private adapter, associated-service or eventlog value tree;
updates still construct a fresh tree and never edit the live old package.
Delete named values or complete subtrees with case-insensitive component
boundaries, preserving sibling prefixes and the other views. An absent key is
already deleted. Empty value names select key deletion; 0x2000 forces key
deletion and 0x4000 selects this host's sole 32-bit view. Multi-string deletion,
64-bit flags, global roots and noncanonical paths refuse explicitly. Services
sections themselves denote a global Services root, so HKR operations there
remain refused; only the associated service's install section is private.
Microsoft's [DelService directive](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-delservice-directive)
removes installed services and may stop them; it cannot be treated as a harmless
success in this per-adapter installer. No external implementation is copied.

The installed SDK enforces a 4096-byte frame limit. The larger logical-line
bound originally exceeded it in ten parser functions. Keep the documented INF
limit, moving temporary line pairs to scoped heap storage, freed on every
return. Each recursive expansion/install walk owns its own pair; depth bounds
remain eight and sixteen respectively. Allocation failure refuses parsing;
no stack limit, runtime network budget or compiler guard is relaxed.

Round 7 removes the unsigned-only numeric-default restriction. Microsoft
[SetupGetIntField](https://learn.microsoft.com/en-us/windows/win32/api/setupapi/nf-setupapi-setupgetintfield)
accepts signs and decimal/hexadecimal fields. For this NT/i386 importer,
[Windows types](https://learn.microsoft.com/en-us/windows/win32/winprog/windows-data-types)
make int/long signed 32-bit, word unsigned 16-bit and dword unsigned 32-bit.
Validate numeric defaults and bounds in that domain, including signed hex bit
patterns. Validate positive steps from the declared minimum with 64-bit
arithmetic, then materialize the same existing four-byte DWORD record. Preserve
the original metadata strings. Malformed numbers, empty numeric fields,
overflow, inverted ranges and off-step defaults refuse; neither the manifest
version nor its 96-value limit changes. Direct AddReg fields keep their existing
parser; this extension concerns Ndi defaults and their declared constraints.

Round 8 extends direct AddReg DWORD data to the signed decimal/hex syntax of
[SetupGetIntField](https://learn.microsoft.com/en-us/windows/win32/api/setupapi/nf-setupapi-setupgetintfield).
Negative values must fit signed i386 LONG; nonnegative DWORDs retain the full
32-bit range. Materialize their four-byte two's-complement bits. Empty fields,
bare/repeated signs, suffixes and overflow refuse; type/operation flags retain
their existing parser. This changes no private manifest layout or authority.

## Round 9 continuation: declared effects and ownership mechanism

The v2 manifest retains the exact 48088-byte v1 prefix and its seal offset,
then adds at most 96 ordered global registry declarations and an ownership-file
digest. Its total size is 108796 bytes. Version and size are checked before
streaming the rest; truncated/oversized records and trailing bytes refuse.
V1 reads zero the extension and preserve the original seal. The SYSTEM
publication journal writes each inventory's own declared size, so rollback
from a staged v2 update restores the original v1 record byte for byte.
This does not assign a legacy package ownership of any global object.
The call-99 adapter accepts both exact v1 and v2 transport extents, clears the
unused v1 extension and checks the embedded size against the supplied length;
an old client cannot accidentally turn trailing user memory into v2 authority.

Research comparison: the local read-only Resource Kit `wrkappc_6.htm`,
Add Registry and Delete Registry sections, distinguishes a named value from
a complete subkey. Microsoft's [AddReg reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-addreg-directive)
specifies NOCLOBBER, OVERWRITEONLY, KEYONLY and DELVAL; its
[DelReg reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-delreg-directive)
distinguishes an omitted value field from an explicitly empty default-value
name. The extended parser records those operations in dependency/delete/add
order with the originating INF, section and logical entry ordinal. String,
binary and DWORD additions retain the existing NT data encoding; this is not
Win9x's different flag interpretation. Global key/value identities currently
require ASCII pending the broker's Windows Unicode name-folding interface.
An INF whose text conversion replaced a non-ASCII character cannot declare
global effects: refuse it explicitly, including substitutions in value data,
instead of recording a different registry name or value. Lossless system-ACP
and UTF-16 INF materialization remains part of the broker integration work.
Unsupported types/flags and oversized identities refuse. These are declarations
for a transaction, not successfully applied hive mutations. The original
Windows 98 DDK INF help remains unavailable through the attempted primary
download/reference URLs; no reading of it is claimed.

`ndis/reg_effects.c` provides the bounded mechanism. Preparation snapshots
exact object identity, prior value/type/bytes/owner, proposed state and resulting
ownership without mutating a hive. HKCU uses the retained initiator's uid,
including when another administrator updates/removes an old package. HKCR
canonicalizes to the existing broker's HKLM Software\\Classes view, as
`w32srv/registry.c:resolve` already does; it cannot acquire a second claim through
an alias. The current Microsoft [HKCR page](https://learn.microsoft.com/en-us/windows/win32/sysinfo/hkey-classes-root-key)
also documents a newer merged user/machine view; that is not silently imported
as Windows 98 behavior or a change to this repository's existing view.

A sealed plan and a sealed ownership ledger hold at most 192 distinct objects
(the union of old/new 96-effect plans). Preparation handles replacement,
NOCLOBBER and overwrite-only semantics, restores removed prior owned objects,
refuses competing package claims and preserves system/other-package values.
Removal restores a pre-existing system value instead of deleting it. Recovery
compares both exact current state and owner, is idempotent after each applied
record, refuses forward conflicts and preserves intervening ownership during
undo. Enumeration is bounded and verifies subtree component boundaries.
Binding the ledger to a manifest checks that every claimed object is declared;
installed integrity checks hash the complete `ownership.ndp`, refusing a missing,
changed, short or extended file. Empty v1 migration yields no global claims.
This mechanism allocates nothing; its caller must use bounded heap storage
for the plan/ledger, not a kernel stack. No network memory ceiling is raised.

**Integration at this earlier continuation remained incomplete.** The live registry broker participant,
ownership persistence/invalidation on other clients' writes, implicit parent-key
ownership, prepared-plan publication and broker flush before outer COMMIT are
not wired. Both install routes and runtime admission explicitly refuse an
effect-bearing manifest or an attached ownership ledger. No hive file is written
behind the broker cache; no HKLM/HKCU/HKCR declaration is reinterpreted as HKR.
Destination files, extra owned services, helper execution and Win9x installation
remain subsequent work. The standalone cut/replay fixture is mechanism evidence;
the real FAT/VFS fixture proves package-local publication, v1-to-v2 update and
rollback only. Neither proves a live global transaction or original driver start.

## Round 9: prepared live registry participant

Research compared the read-only Resource Kit Appendix C, `wrkappc_6.htm`, Add
Registry/Delete Registry, with Microsoft's [AddReg reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-addreg-directive)
and [DelReg reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-delreg-directive).
The declarations create keys and typed values; ownership also has to include
the missing parent keys needed to materialize them. Only parents of declared
creations can bind to a package ledger. Creating parents precedes values;
removal removes values before children and parents. Shared parents remain,
and rollback relinquishes a parent claim if a foreign child appeared after
BEGIN. No system/other-package child is recursively removed.

Microsoft's [RegSetValueExW](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regsetvalueexw)
documents counted string storage; [RegFlushKey](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regflushkey)
distinguishes immediately visible changes from completed persistence. The
existing broker's `rb_registry_step` already requires allocation failures to
precede its memory change and retains dirty memory after a flush failure.
The new participant uses that contract: clone the affected hives, replay the
verified plan against detached trees, then publish without allocation, preserving
pre-existing key pointers/open handles. The callback refuses stale state before
mutation. A failed detached write poisons the batch so it cannot be published.
Existing cache fences and the exact CRG slot commit path remain in use.
Restart cut/replay coverage starts with an already committed machine/user hive.
A previously unpersisted user profile has no valid old slot to fall back to
after an interrupted first write. The outer BEGIN must also retain a complete
baseline hive image and its retained profile identity, and restore/load that
baseline through the broker before per-object recovery. This first-slot recovery
is still part of the unfinished outer journal integration; it is not supplied
by an in-memory retry or claimed by the committed-slot tests.
Cloning is bounded by three affected hives and 12 MiB of copied node/value/map
storage; declared replay additions remain bounded by 192 plan objects and three
metadata paths. This is installer broker scratch, not a new F6 runtime allowance.
Allocation/capacity failure refuses before live mutation.

Ownership uses versioned private binary records under protected
`Software\CiukiOS\DriverPacks\Ownership` in each object's own machine/user hive.
The normal hive format and recovery tools see ordinary keys/values. Data and
ownership therefore commit in one existing hive slot. Successful nonparticipant
value writes/deletes relinquish claims; an identical-byte rewrite persists the
ownership removal even though the value itself needs no rewrite. Ordinary key
deletion relinquishes descendant claims. Whole-machine-hive replacement drops
old claims and strips the replacement image's claims; it cannot forge ownership.
Clients cannot mutate the protected metadata or delete an ancestor holding it.
Registry identity comparisons fold ASCII letters only, preserving punctuation
such as `@`/backtick and brackets/braces as distinct names. The same audit fixes
the package/media comparison helpers: Microsoft's [PCI ID formats](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/identifiers-for-pci-devices)
require the actual separator characters, not a pipe in place of a backslash or
DEL in place of an underscore. Selection still uses the owner's existing rank
order. KEYONLY on an existing shared key keeps its current owner unchanged.

The live adapter converts complete counted UTF-16 REG_SZ values to the shared
system ACP with explicit malformed/unrepresentable/oversize errors; new values
use the inverse of that same CP1252 table. Binary/DWORD retain exact bytes.
Unsupported native types or non-ASCII identities refuse during preparation.
Client-loaded hives attached below those roots remain separate participants
and cannot be reached through the machine/user ownership view.
No silent substitution or conversion into HKR occurs. These are the current
manifest's limits, not claims of complete Unicode INF support.

`rb_ndp_open` scopes HKCU to the authenticated initiating link and, for an update,
the previous installed uid's committed profile through `rb_user_branch`.
The disabled user's hive remains their own. Open/stage/publish/close is one
serialized broker request; it must not yield to other RPC/profile maintenance.
There is deliberately no new wire operation exposing an arbitrary sealed plan
as registry authority. The original Windows 98 DDK download was unavailable
through the network tool; original DDK INF-reference verification remains open.

**The outer integration still remains:** authenticate and verify selected-INF
effects in SYSTEM, persist initiating/previous account and profile identities,
publish the immutable plan with its BEGIN digest, drive this participant through
the existing store journal, flush all participants before COMMIT, recover before
admission and bind the final ledger into the manifest. Global installation and
admission refusals remain until that end-to-end path works. Named destination
files, owned services/helpers, Win9x/LE and original-driver runtime evidence remain.

## Round 9: staged-INF verification before registry preparation

The read-only Resource Kit Appendix C `wrkappc_6.htm`, Add Registry/Delete
Registry, requires those sections to be referenced by the selected Install
section. Microsoft's [INF syntax reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/general-syntax-rules-for-inf-files)
describes selection through Manufacturer/Models/DDInstall; its
[AddReg reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-addreg-directive)
distinguishes the declaration's target, type and operation. A valid checksum
of caller-provided declarations establishes none of that selection authority.
The original [Windows 98 DDK download](https://download.microsoft.com/download/win98se/install/gold/w98/en-us/98ddk.exe)
was retried but could not be retrieved. This continuation does not claim to
have verified the original DDK INF reference or Win9x flag semantics.

`dp_verify_staged` reuses the importer to parse the actual selected staged INF
and its declared Include/Needs inputs. It reads only inventory basenames through
a trusted immutable snapshot reader; it cannot fall back to original media or
an undeclared file. After streaming the complete file/private-registry hashes
and extents, it compares the full canonical selection, files, private parameters
and ordered global declarations, including each originating INF/section/entry.
The current installer target remains NT 5.2 x86. Enable/disabled intent and the
separately bound ownership digest are not inferred from INF text. Reserved/
unused record bytes cannot carry extra declarations. Re-sealing a changed
effect, selection or private value therefore cannot authorize it.

`rb_ndp_prepare` is a private in-process binding over that verifier and the real
live hive participant. New package manifests cannot supply ownership. For an
update/removal it reads the old immutable snapshot's `ownership.ndp` itself,
validates its size, seal, manifest digest, declared claims and retained old uid,
then feeds the ledger into the shared planner. A v1 package contributes no global
claims. Preparation mutates no live registry object. A successful preparation
binds that participant to the resulting plan digest; another plan cannot replace
it at publication. The low-level replay interface remains private for recovery.

Installer checks use full kernel/account inspection, including when ordinary
registry requests use the optional cheap live-link check. The participant
revalidates the retained endpoint, process/session/role, administrator authority,
account generation, profile path, volume and machine SID before preparation and
again before memory publication. An update also revalidates the previous user's
profile identity; disabled users keep their own hive. Changed/recreated accounts
refuse rather than redirecting HKCU. These identities must still be encoded into
the durable outer BEGIN and checked when recovering after a restart.

The shared [system ACP contract](ndis-host-netif.md) and Microsoft's
[CP1252 mapping](https://www.unicode.org/Public/MAPPINGS/VENDORS/MICSFT/WINDOWS/CP1252.TXT)
replace the parser's previous `?` substitution. ANSI input preserves its bytes;
UTF-16 LE/BE, including the existing BOM-less detection, must map exactly into
that page. Malformed/unrepresentable text and UTF-8 BOM input refuse explicitly.
The original full bounded model/provider names retain accents and punctuation.
Private configuration/instance names convert through the same table to NDIS
UTF-16; UI labels convert to UTF-8 and clip only between complete code points.
Global registry identities remain ASCII until Unicode folding is integrated;
no identity is changed to make it fit. This does not complete all INF name,
registry type/flag or private-capacity cases.

**The outer transaction is still unconnected.** These snapshot readers are
trusted private interfaces, not new caller-accessible RPC authority. The kernel
must provide frozen SYSTEM staging/installed snapshots and authenticate their
initiator; persist the complete plan, identities, ownership and first-profile
baseline images; serialize the broker/filesystem decision; and recover before
admission. Neither installation/admission refusal is removed. No first-profile
crash recovery, original installer, LE/VxD or original-driver execution success
follows from the preparation tests. The 384-byte UTF-8 display cache is included
in the existing `sizeof(installed)` MM_NET allocation; no memory ceiling changes.

## Round 9: authenticated store snapshots

Research again compared the read-only Resource Kit Appendix C
`wrkappc_6.htm` Add Registry/Delete Registry with Microsoft's
[AddReg declaration](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-addreg-directive).
The selected staged INF, rather than a caller's sealed effect array, supplies
declaration authority. [RegFlushKey](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regflushkey)
also keeps verification distinct from durable publication. The original
[Windows 98 DDK archive](https://download.microsoft.com/download/win98se/install/gold/w98/en-us/98ddk.exe)
was unavailable through the web tool; original DDK verification remains open.

The private call-99 driver-pack snapshot record is restricted to the SYSTEM
REGISTRY role and an accepted REGISTRY endpoint. The kernel acquires that
endpoint's initiating subject, checks administrator rights, uses its retained
namespace for source reads, checks the actual PCI identity, recovers the store,
and stages/verifies the full inventory under the exclusive store lock. It
selects the previous package itself. Each snapshot has a separate bounded VFS
table and pinned content-version counters for every declared file and metadata
record; callers can read only those basenames through short deny-write handles.
File bytes are streamed, not copied into an unbounded memory snapshot. Reads revalidate the exact retained
link and a nonreused token. Closing drops the handles before deleting only the
new stage; installed files never change. Process exit invalidates the snapshot;
the next store operation retires abandoned state before acquiring the lock.

REGISTRY's private preparation request uploads bounded manifest/source/root
bytes through its existing authenticated link. Those bytes select a candidate,
never a registry plan. The production kernel adapter opens/reads/closes the
snapshot, and the participant reconstructs the INF declarations and reads old
ownership from it. The request returns a plan digest and counts only. It applies
no hive change and retains no user-controlled plan for replay. The outer
coordinator still has to persist the plan, frozen identities and full baseline
hives before apply, flush all participants before COMMIT, bind ownership into
the manifest, and recover on restart. Global-effect installation/admission
refusals therefore remain until that transaction is complete.

## Round 9 continuation: bounded snapshots and complete baseline capture

The private upload schema is version 1 with removing=0/1 and an inferred root
extent following the counted manifest/source records. The conflicting second
enumeration/schema was removed; the broker, kernel adapter and fixtures retain
one interpretation. PREPARE remains diagnostic and has no apply/commit opcode.

The real FAT/VFS test exposed a shared resource bound: two full inventories
need 68 files (70 with ownership), exceeding `VFS_NODES=64` even with separate
64-handle tables. Do not raise those bounds or reserve more F6 memory. Retain
the SYSTEM store lock, and use existing `vfs_version_pin` counter watches
(`VFS_VERSION_PINS=88`) instead of keeping every file open. Each bounded read
opens only its inventory basename with deny-write sharing, compares its entire
version, and checks all frozen inventory counters before/after I/O. Any write,
truncate, rename, unlink or media change invalidates the snapshot; even an
identical-byte rewrite refuses. Watch exhaustion refuses and releases partial
state. An authorized installer writer remains excluded by the store lock.
Other trusted SYSTEM maintenance can invalidate the snapshot; it cannot supply
changed bytes as frozen authority. CLOSE still releases an invalidated snapshot.

Microsoft's [CreateFile sharing contract](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createfilea)
confirms that sharing restrictions last only while a handle is open. Counter
watches are CiukiOS's existing content-version mechanism, not a claim that a
closed sharing handle freezes a file. The Resource Kit Appendix C
`wrkappc_6.htm`, Add Registry/Delete Registry, and Microsoft's
[AddReg reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-addreg-directive)
still supply the selected-section declaration rule. The original Windows 98
DDK archive could not be retrieved; its verification remains outstanding.

Recovery now reaps an abandoned snapshot even on the clean-store fast path:
verification has no BEGIN yet, so checking only for a pending journal left a
dead endpoint's store lock retained. Tests use real service CONNECT/ACCEPT and
kernel endpoint acquisition, with production namespace/user copies/FAT/VFS;
only hardware observations, RAM and block I/O remain fixtures. They cover
initiator namespace/rights, stale endpoint/process/session, maximum inventories,
watch exhaustion, allocation cuts, exact inventory reads and no live effects.

`wr_ndp_baseline_image` serializes a complete CRG record even for a clean
sequence-zero profile. `rb_ndp_capture` accepts only its participant's verified
plan and copies that plan/ownership, both frozen identities and at most three
complete machine/new-user/previous-user hive images. It validates identities
again after capture, wipes/frees partial results on refusal, and changes neither
live hives nor disk. PREPARE now performs this capture before returning diagnostics.
Tests reopen those baseline records through the real CRG parser, preserve
unrelated preferences, refuse corrupt records and inject allocation failures.
The existing backup `wr_hive_image` retains its absent-clean-first-slot behavior.

[RegFlushKey](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regflushkey)
distinguishes visibility from completed persistence. These capture records are
private in-process inputs, not a versioned outer BEGIN, a durable recovery path
or user replay authority. The outer coordinator must still encode/seal/persist
them with the immutable store selection, retain snapshots/exclusion through
apply, validate restart profile identities, restore first-profile baselines,
flush all participants before COMMIT and bind ownership into the published
manifest. No global-effect refusal is lifted by this continuation.

## Round 9 continuation: immutable checkpoint and first-slot repair

Research compared the read-only Resource Kit Appendix C `wrkappc_6.htm`, Add
Registry/Delete Registry, with Microsoft's
[AddReg reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-addreg-directive).
Only selected sections supply declarations. The original
[Windows 98 DDK archive](https://download.microsoft.com/download/win98se/install/gold/w98/en-us/98ddk.exe)
remained inaccessible through the web tool; its original INF reference is
still unverified. Microsoft's
[RegFlushKey contract](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regflushkey)
distinguishes live visibility from completed persistence. Repository comparison
with `wr_load_hive`, `wr_commit`, `rb_ndp_capture` and `journal_recover` found
that a torn first-ever slot has no valid record for the existing fallback.
The outer transaction must retain a complete baseline and restore it before
loading that hive, rather than interpreting a bad slot as a default profile.

The private NDJ1 checkpoint has explicit little-endian header/identity fields,
the existing versioned NDP manifest/plan subrecords, all complete baseline CRGs,
per-image SHA-256 and a whole-record SHA-256. It contains no pointers or native
identity padding. Capture copies the prepared manifests only while their
recorded seals still match. Encode/decode verify the selection, plan/ownership,
bounded account strings (normalizing unused trailing bytes on encode),
account scope and exact participant set; counted extents must be contiguous
and exact. Truncation, trailing bytes, overlap, unknown versions/reserved bits,
bad nested records and omitted/duplicate hives refuse. The bound remains three
existing 4 MiB hive-text records plus the two bounded manifests and plan;
neither F6 memory nor hive capacities change. The checksum is an integrity
check on trusted SYSTEM journal inputs, never declaration/replay authority.

Restart checks use committed uid/account generation/profile path/volume/machine
SID for both initiating and previous users, including disabled accounts.
Process/session tokens and current role/group membership do not redirect a
durable recovery. Account/profile changes refuse. The private baseline seed
and resume entry points expose no caller RPC. Their caller must retain the
outer SYSTEM journal/store exclusion, run seed before loading hives/serving
clients, and hold the immutable checkpoint through serialized recovery.

Baseline repair first validates the complete saved record and both current
slots. Any current valid slot is preserved for per-object replay, including
unrelated writes and an inactive slot with stale trailing bytes. Only when
neither slot is valid does repair write the baseline with the existing
write/fsync/marker/fsync order. Parser allocation failures are distinguished
from corrupt data, so low memory cannot authorize overwriting a valid slot.
Repair retries are idempotent. Normal hive loading then feeds a private
maintenance participant that revalidates saved account identities before
detached replay/publication and keeps other broker requests excluded until
close. Original dead endpoints need not be recreated.

The first-profile restart test exposed a participant mismatch in the old
`rb_ndp_apply`: `rb_registry_step` flushed every dirty loaded hive, so a torn
first write of the default-user template could escape the captured participant
set. Apply now uses the same cache-fence order but flushes exactly the machine,
initiating-user and previous-user hives it captured. Other clients retain the
existing all-hive step. This matches the addressed-hive persistence boundary of
RegFlushKey; it does not silently add another baseline or raise a hive bound.

Host tests persist/decode the checkpoint across broker/tree destruction, cut
the participant writes, seed torn first slots, reopen the production CRG reader
and replay both decisions repeatedly while preserving unrelated preferences.
These are registry-participant tests using the injected file adapter. They do
not prove the still-unwired kernel BEGIN/checkpoint publication, final ownership
file/manifest binding, global COMMIT, retirement or boot admission ordering.
PREPARE remains diagnostic; installation/admission refusals remain in place.

## Round 9 continuation: SYSTEM checkpoint journal and startup consumer

Comparison with the Resource Kit Appendix C `wrkappc_6.htm` still requires
effects to come from the selected Install sections. Microsoft's
[RegFlushKey contract](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regflushkey)
separates live publication from completed hive persistence. The new private
transport carries only an already verified broker checkpoint; it exposes no
client-supplied replay-plan RPC and does not lift global-effect refusals.

The private call-99 snapshot interface now streams contiguous checkpoint pages
of at most 4096 bytes under its retained administrator link and exclusive
SYSTEM store handle. The extent is the existing NDJ1 bound. The kernel verifies
the envelope's exact selected next/previous manifests, initiating uid, flags,
header sizes and trailing digest, rechecks retained subjects/input versions,
and publishes an immutable version-2 BEGIN with the payload extent and full-file
SHA-256. The version-1 236-byte journal remains readable; version 2 is exactly
272 bytes. Unknown versions, length/version disagreements and trailing bytes
refuse. Existing next/old inventories remain bound by the BEGIN seal. The
kernel streams the payload with its existing 4096-byte buffer; it does not
allocate or parse whole registry trees. Nested plan/CRG/account semantics
remain the trusted broker's responsibility, checked before persistence and
again before seed/replay.

BEGIN also requires the new namespace and previous-package tombstone to be
free when appropriate. An unrelated directory without a manifest cannot be
claimed as a transaction's partial cleanup. Failed/unsealed uploads can be
discarded without live effects. A durable BEGIN survives snapshot close,
initiator death and service death; its exact inventories/checkpoint stay in
place. Kernel-only recovery and admission return a pending-recovery error
until REGISTRY acknowledges completed hive replay. Closing a recovery handle
does not acknowledge it. Ordinary clients and plain SYSTEM processes cannot
obtain this recovery capability.

The SYSTEM REGISTRY role can reopen pending recovery without the original
client endpoint. A fresh, nonreused service-bound token holds store exclusion
through checkpoint streaming, seed, normal hive loading and owned-object
replay. OPEN returns the kernel's durable decision and BEGIN-bound payload
digest; the broker verifies that digest before decoding or touching hives.
Only a fully validated decision/checkpoint sets the pending-participant state;
an unrelated I/O/sharing error cannot grant a recovery token. FINISH requires
the same BEGIN and commit decision returned at OPEN and revalidates the
on-disk checkpoint and inventories before namespace
rollback/cleanup and existing retirement barriers. Failure keeps durable
inputs and the handle for retry; CLOSE releases only the handle. Successful
retirement schedules the ordinary NDIS rescan.

Production REGISTRY startup and service restart now use this consumer before
accepting clients. Baseline repair precedes normal CRG loading; private
maintenance replay flushes the exact captured participants before FINISH.
Registry Checker whole-hive restoration runs with those hives closed, after
pending driver-pack recovery. A clean start still loads its registry once.
Startup refuses/retries on checkpoint, account, seed, load, replay or retirement
failure. This startup ordering is source-wired and i686-compiled; it has no
native OS runtime evidence in this lane.

Host evidence distinguishes the boundaries: the actual syscall/SYSTEM/FAT/VFS
fixture tests envelope storage, fresh/update rollback, five durability cuts,
streaming, token/role/sharing checks, corruption and foreign-directory safety.
Its opaque dummy nested records do not demonstrate registry replay. The real
broker/CRG participant fixture tests genuine encoded checkpoints over an
injected kernel transport, interrupted upload/read, identity changes,
BEGIN-bound digest verification and both reported decisions, alongside the
existing restart/first-slot replay matrix. These are separate fixtures, not a
joined outer FAT/broker power-cut test.

**The live install coordinator is still incomplete.** `rb_ndp_persist` is a
private retained-participant helper, but production PREPARE still drops its
capture; no client action invokes persistence/apply/commit. The new writer
publishes durable inputs only; it does not publish a bound ownership file or
package namespace and exposes no forward COMMIT operation. The existing
local-only install/remove path continues to use version-1 publication. Finish
ownership/manifest binding, live serialized filesystem/broker apply/commit,
update/removal and the joined retirement-cut tests before enabling global
effects. Named destinations, services/helpers, Unicode/INF limits, Win9x/LE,
3Com structural refusals and remaining mediated stores also remain.

## Round 9 continuation: live publication ordering

Research rechecked the read-only Resource Kit Appendix C `wrkappc_6.htm`,
Add Registry/Delete Registry, against Microsoft's
[AddReg reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-addreg-directive)
and [RegFlushKey persistence contract](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regflushkey).
The original [Windows 98 DDK download](https://download.microsoft.com/download/win98se/install/gold/w98/en-us/98ddk.exe)
is still inaccessible through the web tool; that original reference remains
unverified. Selected INF sections define authority; a flush completes hive
persistence. These sources do not define CiukiOS's crash journal format.

Repository comparison found that the sealed checkpoint already contains the
trusted resulting ledger, while its selected next manifest intentionally has
no ownership digest. Keep those inputs immutable. A live journal version must
derive its final manifest deterministically from that selected manifest and
the checkpoint's ledger, rather than replace BEGIN's selected inventory.
Recovery can then recognize both the original staged manifest and the final
bound manifest across the ownership-file/manifest publication cuts. Keep the
old namespace until the broker has flushed every captured hive and SYSTEM
has durably published COMMIT. Failure after BEGIN requires serialized recovery
using the actual durable decision; a failed COMMIT reply cannot authorize
unconditional rollback. Existing version-1 and version-2 journals remain
readable, with their original meanings. Client-supplied ownership or plans
never enter this private coordinator.

Version 3 retains the exact 272-byte BEGIN extent and version-2 checkpoint
transport, giving the version field a distinct sealed meaning. Its selected
next inventory remains unchanged; the final manifest is derived from the
checkpoint's valid, scoped ownership ledger. The writer commits the ownership
file and a complete temporary manifest before switching the staged manifest,
then detaches the old package and publishes the new namespace. Recovery knows
both manifest identities and cleans only the selected inventory. The manifest
switch may leave the old manifest, the final manifest or no manifest; its
immutable transaction inventory and reserved namespace survive those cuts.
Both package cleanup paths include the bound ownership file.

The new private EXECUTE operation consumes the same authenticated bounded
selection upload as diagnostic PREPARE. It reopens/reparses the staged INF,
retains the participant and frozen inputs, captures and seals BEGIN, applies
the namespace, publishes and flushes exactly the captured hives, commits in
SYSTEM, then acknowledges retirement. No client supplies a replay plan,
ownership ledger or recovery decision. An error after starting persistence
faults the broker before it can serve another client; startup reads the actual
durable decision. A failed COMMIT reply never requests unconditional rollback.
Device Manager install/update/removal uses this synchronous broker operation.
The older package-local paths refuse replacement/removal of bound effects,
preventing removal behind the registry broker. Admission requires a bound
ownership digest for any global declarations, verifies the ledger bytes and
retains the existing store lock/pending-BEGIN/native-driver checks.

This implements the currently parsed global registry subset. Unicode identity
folding, additional INF types/flags/capacities, named destination files, owned
services/helpers, Win9x loading and original driver execution remain separate
requirements; no unsupported directive becomes a successful no-op.

The H16 host fixture now joins the production broker, staged-INF verifier,
checkpoint codec, call-99 adapter, SYSTEM store, FAT/VFS and CRG slot writer.
It covers nine outer durability cuts, all eight first-profile writes/flushes
of the machine and initiating-user hives, both durable decisions, repeated
restart, bound update/removal, byte-exact v1 rollback/migration and preservation
of an unrelated preference. Separate kernel-envelope tests cover 29 fresh/
update/removal cases and the intermediate ownership-manifest switch. All
kernel page/heap/contiguous-allocation/watch counters return to their baseline.
The joined fixture supplies fixed account/profile and hardware adapters and
invokes the broker/transport synchronously; it does not execute native service
startup, original miniport code or a physical-sector power-loss simulation.
The existing three-hive/cross-administrator participant tests remain separate.

## Round 9 continuation: registry identity and typed data

Research compared the owner's read-only Resource Kit Appendix C,
`wrkappc_6.htm` Add Registry/Delete Registry, with Microsoft's
[AddReg](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-addreg-directive),
[registry value types](https://learn.microsoft.com/en-us/windows/win32/sysinfo/registry-value-types)
and [registry structure](https://learn.microsoft.com/en-us/windows/win32/sysinfo/structure-of-the-registry).
Registry keys are case insensitive; MULTI_SZ has a final empty-string sentinel,
and EXPAND_SZ stores its environment references without expanding them.
The original Windows 98 DDK download was retried but remains unavailable.
Retained NT INF flags therefore describe the current NT importer, not verified
Windows 98 flag behavior.

Repository comparison found that the planner's ASCII comparison disagrees with
the live broker's existing Unicode 16 full folding. Share that exact folding
mechanism across both, preserving the existing broker namespace. The
[Unicode mapping](https://www.unicode.org/Public/16.0.0/ucd/CaseFolding.txt)
permits expanding folds; prefix comparisons must respect complete components,
rather than assume equal byte lengths. This is consistency with the current
CiukiOS registry, not a claim that its Unicode 16 folding table is identical to
Windows 98's NLS tables. Keep NDP v1/v2's exact ACP encoding and extents; convert
names losslessly at the UTF-8 broker boundary. Non-ACP INF text and over-capacity
effects continue to refuse. Ordinary Unicode writes must relinquish a claim
through aliases even when the native spelling cannot be encoded in the ACP.

Extend global declarations and before-images to NONE, EXPAND_SZ and MULTI_SZ,
with bounded validation and exact type/bytes preserved through the existing
checkpoint, ownership and hive transaction. Private NDIS configuration retains
its separately supported types until its runtime consumer implements more.
AddReg APPEND is valid only for MULTI_SZ. Compare entries case insensitively
without multi-character expansion, using the existing NT counted-string simple
uppercase table; preserve existing order and skip duplicates. Microsoft's
AddReg reference and Wine's upstream
[SetupAPI implementation](https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/setupapi/install.c)
agree that append operates on a multi-string and refuses a different existing
type. This is a behavior comparison; no Wine implementation is copied. The
entire resulting value must fit the existing bound before any mutation, and
removal restores its exact typed before-image rather than deleting foreign
entries from a shared value.
No layout, memory ceiling, destination/service/helper authority or Win9x ABI
is changed by these extensions.

## Round 9 continuation: optional fields and private configuration

The read-only Resource Kit Appendix C `wrkappc_6.htm` marks AddReg's subkey,
value name, flags and data as optional. Microsoft's retained
[AddReg reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-addreg-directive)
also defines KEYONLY's ignored value fields and the native/32-bit view flags.
The parser currently requires four fields and handles operation flags only
for global values. Normalize omitted fields before typed parsing, preserve
explicit default-value names for DelReg, and apply NOCLOBBER/OVERWRITEONLY and
DELVAL to the newly staged private tree. KEYONLY cannot be represented by that
value-only private format and must still refuse. Global KEYONLY records can
ignore the supplied name/data without granting extra authority. The original
Windows 98 DDK archive remains inaccessible; these NT flags do not establish
Win9x flag semantics.

Microsoft's [NdisReadConfiguration](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndisreadconfiguration)
defines counted names and returned storage lasting until CloseConfiguration;
the requested type is ignored on NT. Compare private names using the same
existing NT simple-uppercase table as the counted-string services, at both
ACP materialization and UTF-16 lookup. Keep broker global identities on their
separate existing full-fold namespace. Preserve MULTI_SZ's counted embedded
terminators when converting to NDIS parameter type 3; retain empty binary data.
No environment expansion is supplied for private EXPAND_SZ, so that type stays
an explicit refusal outside the existing descriptive eventlog exception.
Check the existing 256-byte runtime value buffer before conversion, without
raising any manifest, runtime parameter or network-memory ceiling.

The retained [DelReg reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-delreg-directive)
defines MULTI_SZ_DELSTRING (an XP extension) as removing every case-insensitive
match. Preserve that operation as an explicit declaration and use the same NT
simple-uppercase comparison as append. A private tree has only this package's
new values. For global effects, the owner contract additionally requires a
current package claim: deletion cannot modify a system or competing package's
value. Keep the exact original before-image when a current owned list changes,
including an empty resulting list, and use the existing replay/ownership path.
No new record extent or executable helper authority is needed.

## Round 9 continuation: private key namespace and bounded configuration views

Research before implementation: Resource Kit Appendix C, `wrkappc_6.htm`,
describes independently creating keys and deleting keys or named values. The
retained Microsoft [AddReg reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-addreg-directive)
specifies that KEYONLY ignores value fields. A value-only tree cannot preserve
an empty key or distinguish it from an unnamed value. Use a private, v2-only
key marker in the existing parameter record, with no registry-type ambiguity:
empty name, zero bytes/data, a validated HKR view/path, and the same 96-record
bound. Keep roots implicit and ancestors implied by descendants. Deleting a
last value preserves its key; deleting a subtree preserves an existing parent.
Do not invent a key when deleting a nonexistent value or subtree. v1 remains
readable without key markers. These are package-local state, covered by the
existing manifest, staging verification and directory transaction.

Microsoft's [named configuration keys](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndisopenconfigurationkeybyname)
are relative to an already open handle, require separate CloseConfiguration,
and keep returned value storage until that handle closes. Implement the NT
counted-Unicode service with the existing ACP/simple-uppercase boundary;
expose only this package's adapter view, including implicit ancestors and
explicit empty keys. Read the retained immutable manifest on demand, rather
than duplicating only 32 root values. Keep 96 manifest records, 16 handles,
32 retained results, 256 runtime value bytes and the 4 MiB network ceiling.
Malformed inputs fault only the adapter; absent keys/values or exhausted
bounded storage return failure/resources. This supplies no Win9x ABI.

The original Windows 98 DDK download remains inaccessible via the web tool.
The retained NT documentation does not establish Win9x flag/entry semantics.

Implementation now supplies both named and zero-based indexed opens, with
four/five stdcall words appended to the existing private veneer table.
[The NT NDIS 5 root-open reference](https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff553676(v=vs.85))
explicitly links both relative-subkey APIs. The direct indexed-reference URL
was inaccessible; Microsoft's retained
[indexed API description](https://learn.microsoft.com/en-us/previous-versions/windows/embedded/ms904080(v=msdn.10))
is a CE reference and is used only to cross-check its five-word signature and
zero-based enumeration, not to infer Win9x entry or string encoding.
Enumeration returns distinct immediate children in retained declaration order,
preserving their original spelling. No Windows-specific ordering is promised.
The returned counted name belongs to the new handle, even after its parent
closes. Values and NetworkAddress lookups are scoped to that handle's exact key;
service/eventlog/global trees are never exposed by these adapter handles.

Lookup comparison preserves NT simple-uppercase aliases whose original Unicode
spelling is outside CP1252 (for example long-s/S and Greek-mu/micro-sign).
Converting the query to ACP first would lose those valid aliases. Stored names
and data still come from the lossless installer ACP boundary; malformed UTF-16
faults the adapter, whereas valid unmatched text returns ordinary failure.
Read/root-open/close/network-address calls require PASSIVE_LEVEL; subkey opens
permit IRQL below DISPATCH_LEVEL. Root values retain their existing bring-up
conversion check. A nested value exceeding the existing conversion buffer, or
with an unsupported type, returns failure when requested without allocating a
partial result. No private EXPAND_SZ/NONE or write-configuration service is
introduced. Empty-key/default-value, ancestor deletion, capacity, staging,
v1 migration, checkpoint, close/reopen and malformed-input host fixtures cover
these boundaries; original driver execution remains the lead's runtime work.

## Round 9 continuation: omitted global subkeys

Research compared the optional subkey in Resource Kit Appendix C,
`wrkappc_6.htm`, and Microsoft's retained
[AddReg reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-addreg-directive)
with `ndp_effect_valid`, `ndp_reg_identity` and the live registry participant.
An empty subkey addresses the selected root, rather than a malformed path.
Permit it in global declarations and ownership records without loosening
nonempty path validation. HKCR's empty path aliases `HKLM\Software\Classes`
without a trailing separator. HKCU remains bound to the retained initiating
account, never to whichever user is logged on during recovery.

HKLM and HKCU root keys always exist and remain system-owned: KEYONLY opens
them; no manifest, ledger, replay or direct staged participant exchange may
claim, create or delete them. Named and default values at those roots retain
exact typed before-images and normal package ownership. A root TREE deletion
can undo only this transaction's matching owned values/keys, preserving all
system and competing-package objects. Machine/account root deletion visits
only the bounded staged claims: prior package claims were already retired
by the update planner, and unrelated system data supplies no deletion authority.
Nonempty subtrees retain the existing bounded enumeration/refusal policy.
Use the existing checkpoint, hive flush, COMMIT and recovery path, with no
new public ABI, record extent, capacity or helper authority. The original
Windows 98 DDK download remains inaccessible; retained NT flags are not evidence
of Win9x loader or entry semantics.

Private v2 HKR values also retain REG_NONE and REG_EXPAND_SZ without changing
their type or expanding environment references. Microsoft's
[registry types](https://learn.microsoft.com/en-us/windows/win32/sysinfo/registry-value-types)
define that stored representation. Compared the retained
[NDIS read contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndisreadconfiguration)
and upstream [ReactOS configuration service](https://github.com/reactos/reactos/blob/master/drivers/network/ndis/ndis/config.c)
with the four existing native NDIS parameter representations. Neither NONE
nor EXPAND_SZ has a native NDIS parameter type; the upstream service returns
failure for both. Preserve the values for installation, staged reparse,
update and removal, but return ordinary NDIS_STATUS_FAILURE on read without
an output pointer, allocation or adapter fault. Do not reject initialization
merely because an INF includes such metadata. Existing supported root-value
conversion checks and runtime bounds stay in place. Remove the eventlog-only
EXPAND_SZ-to-SZ rewrite for newly parsed v2 packages; no native message-DLL
loading or environment expansion follows. Historical v1 type validation is
unchanged. This establishes NT behavior only, not Win9x services.

## Round 9 continuation: private record capacity and NT conversion

Research compared the read-only Resource Kit Appendix C `wrkappc_6.htm`
(Add Registry permits multiple entries) and Microsoft's retained
[INF syntax](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/general-syntax-rules-for-inf-files),
[Ndi parameters](https://learn.microsoft.com/en-us/windows-hardware/drivers/network/specifying-configuration-parameters-for-the-advanced-properties-page)
and [NDIS configuration reads](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndisreadconfiguration)
and its [parameter structure](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/configurationparameter/ns-configurationparameter-ndis_configuration_parameter)
with the parser, private manifest and runtime converter. The SiS original
selected install chain contains more than 96 private declarations. The
converter's 256-byte output also cannot represent every accepted 256-byte
ACP value as UTF-16; a single-byte page needs at most 512 bytes. Neither
restriction is an NDIS ABI rule. The original Windows 98 DDK download remains
inaccessible; retained NT references establish no Win9x loading semantics.

Use NDP v3 with 192 private records: retain the complete original v1/v2
prefix and append 96 additional records. Existing v1/v2 images, seals and
96-record limits remain readable unchanged; new v3 seals cover the tail.
Use checked logical indexing and streaming registry-file slices across the
physical split. Staging, trusted reparse, checkpoint and SYSTEM recovery must
retain all records; no parser-only capacity exemption. Increase the temporary
NT conversion result to 512 bytes, preserving stored bytes, counted string
lengths and CloseConfiguration ownership. Keep 96 global effects, 256 stored
data bytes, 16 handles and 32 retained results. Installer scratch increases
by the manifest extension; installed metadata and returned pool storage stay
charged to the unchanged 4 MiB F6 ceiling. Refuse an exhausted allocation
through existing status/cleanup paths. Do not add panic paths or change a
hardware memory limit.

The next original-input preview reaches 135 SiS private records and then
exposes a second parser refusal: an all-zero NetworkAddress default. Microsoft's
[NdisReadNetworkAddress](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndisreadnetworkaddress)
explicitly leaves address validity and length validation to the caller. The
importer must preserve typed metadata instead of interpreting a default as a
functioning Ethernet address. Remove its NetworkAddress semantic check, and
make the NT service return bounded decoded byte pairs (hyphens ignored), even
for zero, multicast or non-six-byte data. Absent/non-string, malformed hex,
empty or incomplete byte pairs return ordinary failure; exhausted result
storage returns resources. Preserve outputs on failure and retain successful
buffers until the exact handle closes. The functional Ethernet admission
check still validates the MAC returned by the miniport's OID. This supplies
neither a valid address nor a Win9x configuration ABI by assumption.

## Round 9 continuation: literal tokens and deferred text conversion

Research compared Resource Kit Appendix C `wrkappc_8.htm` (Strings) and
`wrkappc_6.htm` (Add Registry), Microsoft's retained
[INF syntax](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/general-syntax-rules-for-inf-files)
and [Strings reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-strings-section),
and upstream Wine's [parser](https://github.com/wine-mirror/wine/blob/master/dlls/setupapi/parser.c)
and [parser tests](https://github.com/wine-mirror/wine/blob/master/dlls/setupapi/tests/parser.c).
Wine preserves unknown/incomplete percent tokens and substitutes a Strings
value once, without recursively interpreting its contents. This is an upstream
behavior comparison, not proof of every Windows 98 Setup detail. The original
Windows 98 DDK download is still inaccessible through the web tool.

The measured Intel refusal is a literal `%SystemRoot%` in an EXPAND_SZ value.
Preserve unknown tokens, incomplete tokens and replacement contents exactly;
continue decoding `%%` in the original field. Directory IDs 11/12 remain
literal until the existing destination policy validates them. Do not expand
an operating-system environment or execute the referenced program. Strings
contents containing commas, semicolons, quotes or percent signs stay in their
original field. A substitution must fit its complete bounded destination.

The measured Marvell UTF-16 INF contains Chinese and other localized Strings
sections unrelated to its neutral selection. Keep valid Unicode source text
until a row is consumed, rather than requiring the entire document to fit
CP1252. Convert consumed rows/Strings values losslessly through the same system
ACP table. An unrepresentable consumed row poisons the parse, including optional
lookups, so fallback cannot hide it. Malformed UTF-16, NULs, UTF-8 input and
unrepresentable section identifiers still refuse. Unused localized values and
comments never supply installation effects. The existing neutral-first Strings
selection is unchanged; full locale selection remains separate work. This
changes installer scratch only, not manifest extents or F6 runtime memory.

Compressed source decision: Microsoft's
[LZCopy](https://learn.microsoft.com/en-us/windows/win32/api/lzexpand/nf-lzexpand-lzcopy)
copies ordinary input and expands compressed input to an ordinary destination;
[LZOpenFile](https://learn.microsoft.com/en-us/windows/win32/api/lzexpand/nf-lzexpand-lzopenfilea)
documents compressed-name lookup. Compare upstream libmspack's
[SZDD header reader](https://github.com/kyz/libmspack/blob/master/libmspack/mspack/szddd.c)
and [LZSS decoder](https://github.com/kyz/libmspack/blob/master/libmspack/mspack/lzssd.c):
normal SZDD mode A has a 14-byte header, little-endian output extent, a
4096-byte space-filled window starting at 4080, low-bit-first literal flags
and 3–18-byte backreferences. Implement an authored bounded streaming decoder,
shared by preview/local staging and SYSTEM staging. No upstream code is copied.
Keep both source and expanded extents within the existing 4 MiB per-file bound;
require exact declared output and complete input consumption, and hash the
decoded bytes written into the stage. Corrupt/truncated/oversized streams,
unsupported compression modes and trailing bytes refuse before publication.

Only a missing regular media filename may try its final-character underscore
spelling. Unsafe paths, case collisions, access errors and links cannot request
fallback. Installed readers never use this lookup. The manifest continues to
describe ordinary installed files; trusted staged-INF reparse, BEGIN, COMMIT,
rollback and recovery need no new format or compression authority. CAB, KWAJ
and Win9x selection remain separate work. Decoder storage is bounded installer
scratch, allocated off the kernel stack, and freed on every staging exit.

## Round 9 continuation: locale-bound NT Strings selection

Research compared Resource Kit Appendix C `wrkappc_8.htm` (Strings), the
machine `regional_locale` setting in the existing regional model, and
Microsoft's retained [Strings reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-strings-section)
and [international INF guidance](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/creating-international-inf-files).
The retained NT reference selects one section for the entire INF: exact
LANGID, primary language with neutral sublanguage, another sublanguage in that
family, then undecorated Strings. It requires complete token sets in each
localized section. The current per-token neutral-first/arbitrary-language
fallback can consume unrelated localized data, including otherwise unused
Unicode. Replace it for new NT imports. Do not infer Win9x decorated-Strings
or Unicode support from these retained NT references. The original Windows 98
DDK download remains inaccessible through the web tool.

Each document, including an included INF, chooses independently before any
substitution. Use the first matching family section in document order where
the reference leaves the sublanguage tie unspecified. Empty selected sections
remain selected. Missing tokens remain literal and never fall through to
another language. Only consumed values cross the lossless ACP boundary.
Selection uses the machine's `regional_locale` in `/system/settings/desktop.cfg`,
independent of profile, process, UI language and environment. English and Italian
are the supported machine locales and share CP1252; absent machine settings
retain the existing English default. I/O failure refuses preview.

NDP v4 appends the installation LANGID to the exact v3 prefix. Hash, bound,
checkpoint, staged verification and recovery include it. Retain v1/v2/v3
readers and their old substitution policy when verifying those historical
inventories. A staged v4 reparse uses the captured LANGID, so changing system
settings cannot reinterpret an already staged transaction. No driver-loader,
network-memory, execution or hardware qualification boundary changes.
## Round 9 continuation: numeric registry types and combined operation flags

Research compared Resource Kit Appendix C `wrkappc_6.htm`, Add Registry/Delete
Registry, with Microsoft's retained
[AddReg reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-addreg-directive),
[registry types](https://learn.microsoft.com/en-us/windows/win32/sysinfo/registry-value-types)
and Wine's upstream
[operation implementation](https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/setupapi/install.c).
AddReg separates operation bits from its type encoding. Numeric types use
the high word and binary fields; DWORD also accepts one integer field.
KEYONLY and DELVAL do not consume value data. The repository instead compares
whole flag words and restricts both stored values and live before-images to
six types. Extend parsing and the existing ownership/recovery path together.
No upstream code is copied. The named original Windows 98 DDK download was
retried and remains inaccessible; these retained NT rules do not establish
Win9x flag semantics.

Keep the v4 layout, seal and capacities. Newly accepted private/global numeric
types retain counted raw bytes, including big-endian DWORD, QWORD, resource
metadata and provider-defined types through 65535. Require four/eight bytes for
DWORD/QWORD, reject raw encodings of character types, and retain the existing
string representations. REG_LINK still refuses: neither link creation nor
target resolution is implemented. v1/v2/v3 manifests retain their previous
type vocabulary and exact extents. The live participant must capture supported
raw system before-images without reinterpretation, and restore them exactly
on rollback/removal. Every accepted value remains bounded by 256 bytes.

Ignore type bits for KEYONLY/DELVAL while retaining existing operation-option
refusals and ownership restrictions. Unknown low bits and the unsupported
64-bit registry view still refuse. Private metadata with no NT NDIS parameter
representation must not fail initialization; configuration reads return
ordinary failure without allocating or changing outputs. No public ABI,
memory ceiling, executable helper or destination/service authority changes.

The shared hive writer also serves Win32 registry clients. Compare the
[RegSetValueEx contract](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regsetvalueexw)
and [RegGetValue type filters](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-reggetvaluew)
with those consumers: numeric values retain raw bytes in ANSI and Unicode
queries, and RRF_RT_ANY must impose no type restriction even for a type absent
from the RRF_RT_REG_* masks. Preserve restricted-type failures, short-buffer
behavior and malformed numeric-size refusals. Test these through the real
client/server path so installed numeric metadata remains readable there too.
The existing CREG save/load path is another consumer: its import sink rewrites
previously unsupported numeric types as BINARY. Compare
[RegSaveKey](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regsavekeyw)
and [RegLoadKey](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regloadkeyw)
with the existing raw CREG writer/reader. Preserve supported numeric type codes
and bytes through that path; fail unsupported types through the checked scratch
tree instead of silently changing their type. Verify saved files using the
independent Python CREG reader as well as reloading them through the service.

## Round 9 continuation: scalar QWORD and KWAJ source streams

Research compares the Resource Kit's Appendix C `wrkappc_6.htm` Add Registry
and File-List sections with Microsoft's retained [AddReg reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-addreg-directive)
and [registry type definitions](https://learn.microsoft.com/en-us/windows/win32/sysinfo/registry-value-types).
The retained reference permits decimal/0x numeric fields and identifies QWORD;
the current importer accepts only its eight-byte form. Add a checked 64-bit
scalar conversion, retaining the byte-list form and the existing eight-byte
little-endian manifest representation. Match the existing DWORD sign policy:
optional plus, negative signed-range magnitudes, unsigned positive range;
leading zeroes remain decimal. Reject empty, partial, overflowing and malformed
numbers. This is NT import behavior, not evidence of Win9x QWORD support.
Wine's [SetupAPI implementation](https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/setupapi/install.c)
only special-cases scalar DWORD, so it supplies no QWORD scalar oracle. The
named original Windows 98 DDK download remains inaccessible.

Compare [LZCopy](https://learn.microsoft.com/en-us/windows/win32/api/lzexpand/nf-lzexpand-lzcopy)
with upstream libmspack's [KWAJ reader](https://github.com/kyz/libmspack/blob/master/libmspack/mspack/kwajd.c)
and [LZSS decoder](https://github.com/kyz/libmspack/blob/master/libmspack/mspack/lzssd.c).
Extend the authored shared source reader to KWAJ methods 0 (stored), 1 (XOR
0xff) and 2 (LZSS). Method 2 starts its dictionary at 4078, unlike SZDD's
4080. Parse bounded optional headers and honor the absolute payload offset;
embedded names/text never select a filesystem destination. When length is
absent, stored/XOR length follows the payload extent and LZSS uses a bounded
counting pass before allocation. Declared lengths and decoded input/output
extents must agree. Malformed headers, truncated tokens, expansion beyond the
existing 4 MiB bound, unknown flags/codecs and trailing declared-length data
refuse. Keep decoder storage off the stack and preserve ordinary installed
files, manifest versions, trusted reparse and SYSTEM journal ordering. No
upstream implementation is copied or newly linked. CAB, KWAJ LZH/MSZIP and
the other outstanding installer effects remain subsequent implementation.

Authored host evidence covers scalar boundary/refusal vectors at all four
roots, all 192 codec/optional-header combinations, failure injection, exact
4 MiB decoding and one-byte overflow refusal. A separate 195-vector comparison
matches the installed upstream libmspack byte for byte. Local staging checks
compressed dependency INFs, exact ordinary files, trusted reparse, removal and
source changes after preview. The joined SYSTEM fixture retains its full
existing journal/hive/migration matrix on SZDD, and adds successful publication,
pre-COMMIT undo and post-COMMIT replay for every new method/length combination.
Each encoding also refuses a shortened source before BEGIN. Completed fixture
traces are reused between encodings while retaining undo sectors and pending
writes; no fixture or production memory cap changes. These are host facts,
not original-driver execution or hardware evidence.

## Round 9 continuation: Huffman KWAJ media

Research compares the Resource Kit Appendix C `wrkappc_6.htm` File-List and
DestinationDirs definitions with the existing shared source reader, local
staging and SYSTEM staging. Microsoft's
[LZCopy](https://learn.microsoft.com/en-us/windows/win32/api/lzexpand/nf-lzexpand-lzcopy)
describes decoding source media into ordinary destination bytes. Upstream
libmspack's [format description](https://github.com/kyz/libmspack/blob/master/libmspack/doc/szdd_kwaj_format.html),
[KWAJ decoder](https://github.com/kyz/libmspack/blob/master/libmspack/mspack/kwajd.c)
and [MSZIP decoder](https://github.com/kyz/libmspack/blob/master/libmspack/mspack/mszipd.c),
plus [RFC 1951](https://www.rfc-editor.org/rfc/rfc1951) and Microsoft's
[MS-MCI](https://learn.microsoft.com/en-us/openspecs/exchange_server_protocols/ms-mci/27f0a9bf-9567-4e40-ad66-6ae9ab9d2786),
define LZH's five canonical Huffman tables and MSZIP's CK-prefixed DEFLATE
frames. The current reader refuses both methods. Implement them in the authored
private reader with bounded bit/table operations and a 32 KiB history window,
allocated in the existing off-stack installer workspace. Keep the 4 MiB input
and decoded-file limits, ordinary installed bytes and the existing transaction.
Do not import upstream code, invoke a driver or interpret embedded filenames.

LZH has no end marker: EOF during a final symbol/token can also be legal byte
padding, and a lengthless stream cannot prove intended completeness. Count it
before allocation, preserve upstream's final-partial-symbol EOF interpretation
with at most seven padding bits, and require an exact declared extent when
supplied. Staging still checks the manifest's decoded
extent/hash. MSZIP frames carry their exact compressed lengths, at most 32 KiB
decoded per frame, shared history and a final zero-length frame; reject bad
trees, reserved codes, impossible distances, short/overlong frames and trailing
bytes. The original Windows 98 DDK download remains inaccessible through the
web tool; these format references do not establish Win9x installer/loader ABI.

The MSZIP compressed length is its KWAJ 16-bit field, bounded by the source
extent. Do not impose a 32780-byte compressor-output assumption: a valid raw
DEFLATE stream can partition incompressible data into more stored blocks.
Decoded frames still cannot exceed 32768 bytes, and all but the last must
fill that frame. This distinction is tested with independently generated
zlib streams and compared with upstream libmspack.

The authored source fixture covers all 320 method/header combinations, all
1024 LZH table-encoding combinations with unequal canonical code lengths,
short/full literal runs, overlap and dictionary wrap. Independent DEFLATE
inputs exercise stored/fixed/dynamic blocks, cross-frame history, distance
32768, empty/one-symbol distance alphabets, reserved codes, invalid repeats,
bad trees, exact extents, read/write failures, the 4 MiB output boundary and
one-byte overflow refusal. Local staging tests all ten KWAJ method/length
combinations, compressed dependency INFs, trusted reparse and source changes
after preview. The joined broker/call-99/FAT/CRG fixture retains its full
existing SZDD recovery/migration matrix and adds LZH/MSZIP to the encoding
matrix: malformed-source refusal before BEGIN, successful publication, undo
before COMMIT, replay after COMMIT, repeated reopen and exact owned removal.
Completed traces are reused without raising trace, pending-write, undo-sector
or production resource limits. Host tests establish no original DriverEntry,
Win9x VxD, IRQ/DMA, packet or hardware-family result.

## Round 9 continuation: cabinet source selection

Research compares the read-only Resource Kit Appendix C `wrkappc_6.htm`
File-List/SourceDisksFiles/SourceDisksNames sections with Microsoft's retained
[SourceDisksNames](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-sourcedisksnames-section)
and [SourceDisksFiles](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-sourcedisksfiles-section)
references. The existing importer ignores cabinet names and source flags.
Honor the declared cabinet as fallback after missing loose/compressed files;
0x10 explicitly selects cabinet-only media (an XP extension, not a Win9x rule).
Resolve source subdirectories relative to the distribution root, including its
documented leading backslash. Search the declared disk path and distribution
root for the named cabinet. Respect the source's optional decoded size during
preview and trusted staged-INF reparse. Reject unknown flags and unsafe paths.
Keep the resolved media selection in the existing private source list; it grants no
destination authority and adds no public ABI or manifest version.

Microsoft's [CAB specification](https://download.microsoft.com/download/4/D/A/4DA14F27-B4EF-4170-A6E6-5B1EF85B1BAA/%5BMS-CAB%5D.pdf)
is identified but the web tool cannot read its octet-stream response. Upstream
libmspack's [CAB reader](https://raw.githubusercontent.com/kyz/libmspack/master/libmspack/mspack/cabd.c)
and [format constants](https://raw.githubusercontent.com/kyz/libmspack/master/libmspack/mspack/cab.h)
provide the inspected primary implementation for header, folder, file, block
and checksum rules. The authored shared reader handles stored/MSZIP cabinets,
selects one exact case-insensitive relative member, validates metadata extents
and the selected folder's checksums, and decodes it before allocation. Filter
its output by the member's counted interval while retaining MSZIP history across blocks. Embedded
names never become destination paths. Keep the 4 MiB source/decoded-folder
bound and off-stack workspace. Limit cabinets to 32 folders/4096 files,
CFDATA to 38912 compressed/32768 decoded bytes, and member identities to the
existing 191-byte relative ASCII source syntax. Refuse cabinet sets,
split blocks, unsupported codecs and ambiguous matches. LZX/Quantum and Win9x
loader/installer semantics remain work; the original Windows 98 DDK download
still cannot be retrieved. No upstream implementation is copied or linked.
Wine's upstream [file-queue implementation](https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/setupapi/queue.c)
separates source-media selection from the final destination. It matches a CAB
member's basename. The following continuation adopts that source-name rule
while retaining explicit relative selection and ambiguity refusal.

No public ABI or SDK record changes. The private preview plan retains bounded
cabinet alternatives until one source is frozen; native SYSTEM staging splits
`archive.cab/member` before opening the archive as the initiating caller.
Only ordinary decoded/hash-verified files enter the existing package inventory.
All BEGIN/apply/COMMIT, ownership and recovery ordering remains in force.

The authored ASan/UBSan source fixture covers checksums (including short tails),
reserve fields, multiple folders/members, exact selection, cross-block history,
the 32-folder/4096-file bounds, malformed tables/blocks, read/write failures,
exact 4 MiB output and overflow refusal. An independent comparison matches
504 selected outputs with installed upstream libmspack byte for byte. Local
fixtures cover source flags/precedence, root fallback, renaming, unchanged
destinations, trusted reparse and resealed size discrepancies. The joined
SYSTEM fixture keeps its earlier full SZDD cut/migration matrix and adds four
CAB encodings (stored/MSZIP, direct single-member/named multi-member), each
with staging refusal before BEGIN, publication, undo, durable replay, repeated
reopen and exact owned removal. No original-driver/hardware result follows.

## Round 9 continuation: unique cabinet basenames

Re-read Resource Kit Appendix C `wrkappc_6.htm`, File-List and SourceDisks
definitions: source names and destination names are separate. Compare the
retained upstream [SetupAPI cabinet callback](https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/setupapi/queue.c)
with `sdk/private/pack_cab.h`: a bare INF source filename currently fails to
select a member under a directory. Match that bare selector against the
case-insensitive basename, treating both cabinet separators equivalently.
Keep an explicitly directory-bearing selector exact. Validate the full table
before decoding; refuse multiple matches, including root/nested duplicates,
independently of their order. Member names never authorize a destination or
another namespace open. Retain the existing ASCII syntax and all bounds.
The NT SetupAPI implementation does not establish Win9x loader/INF semantics;
the original Windows 98 DDK download remains inaccessible.

Exercise stored/MSZIP basename selection in the stream, local installer and
real SYSTEM transaction. Introduce a second basename after preview and require
staging refusal even with the selected bytes unchanged. Extend the joined
broker/INF/call-99/FAT/CRG matrix to seventeen encodings, retaining rollback,
COMMIT replay, repeated restart and owned removal. No public layout, service,
helper, destination authority or memory ceiling changes.

## Round 9 continuation: bounded binary bit operations

Research compares the read-only Resource Kit Appendix C `wrkappc_6.htm`
Add/Delete Registry sections with Microsoft's retained
[BitReg reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-bitreg-directive).
The latter specifies a byte mask and zero-based byte index applied to an existing
REG_BINARY value, after ordinary registry installation. Wine's current
[SetupAPI implementation](https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/setupapi/install.c)
orders BitReg after AddReg but its BitReg callback is a stub, so it supplies no
result oracle. The original Windows 98 DDK archive remains inaccessible through
the web tool. These retained NT rules establish no Win9x BitReg support.

Keep the current v4 record extent and all capacities. A distinct private declared
operation stores only mask/index and set/clear intent, with originating
INF/section/row. Earlier manifest versions cannot carry it. Stage private HKR
changes after dependency/delete/add processing. Global changes use the existing
prepared live participant, sealed ownership, exact before-images, SYSTEM BEGIN,
hive flush, COMMIT and recovery. A missing value is unchanged; a wrong type or
out-of-range index refuses before live mutation. No key or value is created by
BitReg. Competing package claims refuse; a system value may be modified with
its exact before-image retained and restored on removal. Updates preserve the
previous owned bytes as input and transfer their original before-image; the
existing bounded ancestor mechanism retains their existing path. Binding
permits that declared value and its ancestors, never an unrelated sibling. Unsupported flags/views and
malformed or over-bound operands refuse. No public ABI, allocation allowance,
service/helper authority or executable-host policy changes.

## Round 9 continuation: UTF-8 cabinet member identities

Research compares the Resource Kit Appendix C `wrkappc_6.htm` File-List and
SourceDisks sections with the current ASCII-only cabinet table reader.
Microsoft's [CAB format reference](https://download.microsoft.com/download/4/D/A/4DA14F27-B4EF-4170-A6E6-5B1EF85B1BAA/%5BMS-CAB%5D.pdf)
is indexed but its octet-stream response remains unreadable by the web tool;
the shell cannot resolve that host. The inspected upstream
[CFFILE attribute definitions](https://raw.githubusercontent.com/kyz/libmspack/master/libmspack/mspack/mspack.h)
identify bit 0x80 as a UTF-8 filename. Its description of legacy names does
not establish a locale-independent Windows code page. Support strict flagged
UTF-8 names; retain ASCII for unflagged names until their page is established.
The original Windows 98 DDK archive remains unavailable. This does not establish
Win9x INF or loader behavior.

Member identities are bounded to the existing 191 encoded bytes and 63 Unicode
scalars per component. Permit ordinary spaces and punctuation within components,
and UTF-8 directory/member text, while rejecting malformed encoding, controls,
absolute/traversal paths, reserved separators and trailing dots/spaces. Source
selectors and actual source/destination paths retain their existing ASCII
bounds. A bare selector may match an ASCII basename below a Unicode directory;
an explicit relative selector remains exact. Compare with the existing NT
simple-uppercase table, without expanding folds or Unicode normalization, so
an alternate Unicode spelling cannot conceal an ambiguous selected basename.
Validate every entry before decoding. Names never authorize a filesystem open
or destination. Keep stored/MSZIP codecs, workspace, manifest and transaction
bounds unchanged. Other codecs, cabinet sets and non-ASCII source selectors
remain separate implementation work. No upstream implementation is copied.

## Round 9 continuation: bounded LZX cabinet folders

Research (after `date -Is` returned `2026-11-27T15:15:55+01:00`) compares the
read-only Resource Kit Appendix C `wrkappc_6.htm` File-List/SourceDisks sections
with the shared reader and upstream libmspack's
[CAB controller](https://raw.githubusercontent.com/kyz/libmspack/master/libmspack/mspack/cabd.c)
and pinned [LZX decoder](https://raw.githubusercontent.com/kyz/libmspack/55d501976171397ccd5d5a7a1ca7da065b1d9a06/libmspack/mspack/lzxd.c).
Microsoft's CAB specification still returns an unreadable octet-stream response
through the web tool, and the original Windows 98 DDK download is inaccessible.
These codec sources establish no Win9x INF/loader semantics.

Implement standard CAB LZX, including verbatim/aligned/uncompressed blocks,
delta-coded Huffman lengths, repeated offsets, cross-frame history and Intel
E8 output translation. Keep CAB framing distinct from the LZX block stream:
require 32768 decoded bytes for every nonfinal CFDATA frame, validate checksums
before decoding each frame, and retain all metadata/member/source bounds.
Reject invalid window flags, malformed trees/runs/offsets, frame/block overruns
and truncated input. Quantum, cabinet sets and split blocks remain unsupported.

The decoder is authored here, with no upstream source inclusion or linkage.
Supply explicit private allocation/release callbacks for its off-stack state
and 32 KiB–2 MiB window. Allocate only for a selected LZX folder, release on
every outcome, and leave older callback-free stream callers refusing LZX.
The local importer uses its existing heap; SYSTEM uses its existing checked
filesystem allocator. No allocation ceiling, network budget, manifest/public
ABI, destination authority or transaction ordering changes. Decode the complete
selected folder during preflight, before destination creation, then decode it
again through the existing counted member filter and hash-verified stage.

Host evidence: 108 authored selected outputs match installed upstream
libmspack byte for byte, including either placement of an odd raw block's
alignment byte at a CFDATA boundary. The independent i686 size object measures
39132 bytes of state and a 71900–2136284-byte temporary allocation; the source
workspace is 38772 bytes (12 more than before for the callback/context fields).
The ASan/UBSan stream fixture checks allocation/read/write failures and exact
release counts. The joined broker/INF/call-99/FAT/CRG fixture now covers 25 media
encodings, retaining both durable decisions, repeated restart and owned removal.
Repository sanitizer defaults are unchanged; these sandbox runs use the owner's
`ASAN_OPTIONS=detect_leaks=0` exception and establish no LeakSanitizer, original
miniport, Win9x, canonical-image or hardware result.

## Round 9 continuation: DelService under package ownership

Research (after `date -Is` returned `2026-11-27T22:38:10+01:00`): Microsoft's
[DelService directive](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-delservice-directive)
defines `DelService=ServiceName[,[flags][,[EventLogType][,EventName]]]` and
documents only 0x4 (delete the event-log entry) and 0x200 (stop before
deleting). It does not state the order relative to AddService or the result
for an absent service. Wine's upstream
[SetupAPI install implementation](https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/setupapi/install.c)
processes every AddService line of a Services section before its DelService
lines, returns success when the named service does not exist, and acts only
on the stop flag. Its [INF parser](https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/setupapi/parser.c)
reads the flags with base-0 `strtol`, so the Marvell/SysKonnect `204` is
decimal 0xCC (event-log bit set, stop bit clear). The original Windows 98 DDK
remains inaccessible; Resource Kit Appendix C `wrkappc_6.htm` has no DelService
entry, so these NT sources do not establish Win9x semantics.

Decision, from the lead's Round 9 contract (4): a package deletes or stops
only a service it owns. In this per-adapter installer the only owned service
is the associated miniport service of the package. A DelService naming the
previous package's service for the same adapter is already satisfied by the
replacement, which requires the adapter to be disabled first and removes the
old service and event-log views with the old package. A name owned by another
adapter's package, or by the system, is never deleted or stopped; an absent
service is success, as in SetupAPI. Accepted declarations therefore add no
mutation, manifest field, ownership record or public ABI. A DelService naming
the package's own new AddService service would leave nothing to start (AddService
runs first), so the INF is refused. Flag bits other than 0x4/0x200 have no
documented DelService meaning and are not refused; the stop/event-log bits
reduce to the replacement rule above. The optional event-log type must be
System, Security or Application and the event name a bounded component. At
most 16 distinct names are accepted per installation; DelService outside a
Services section still refuses as an unsupported install directive.

Host evidence: `tests/host/ndis/package_test.c` checks 27 DelService cases
(ordering on both sides of AddService, Needs-reached Services sections,
case-insensitive own-service refusal, malformed fields and flags, the 16-name
bound, install/service-install section refusal, and byte-identical plans for
every accepted form apart from the selected INF's own extent/hash). The
read-only original preview of `Driver/D/yk51x86.inf` (1148:4320, subsystem
1148:0121) now passes with 102 private values and the associated `yukonwxp`
service selecting `yk51x86.sys`; its `yukon`/`sk98wxp` DelService lines are
not applied. That is a parsing/hash result only: the miniport's static
imports still include 19 unimplemented NDIS/NT services (see
[the pack inventory](ndis-pack-inventory.md)), so admission refuses it before
any original entry runs. No host, broker, SYSTEM transaction, F6 memory or
evidence-gate behavior changes.

## Round 11: INF-named destination files, DelFiles and DelService

Lead decision 5 of 2026-11-27 (the CopyFiles/DelFiles plan, approved) and
the Round 10 decisions 1 (DelService of another package's service, executed
as SetupAPI does inside an administrator install) and 2 (DIRID 12 is
`C:\WINDOWS\SYSTEM32\DRIVERS`; SetupAPI copy semantics; the replaced
original kept). Written 2026-11-28; host-tested; no QEMU or hardware run.

Research. Microsoft [DestinationDirs](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-destinationdirs-section)
(`file-list-section=dirid[,subdir]`, `DefaultDestDir`; `CopyFiles=@file`
uses DefaultDestDir), [CopyFiles](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-copyfiles-directive)
(entry `destination[,source[,unused[,flags]]]`, the third field "no longer
supported"; COPYFLG values; NO_OVERWRITE "cannot be combined with any other
flags"; "If the target file is not an executable or resource image, or the
file does not contain file version information, then device install assumes
that the target file is older"; FORCE_FILE_IN_USE copies "with a temporary
name so that it can be renamed and used when the next restart occurs";
IN_USE_RENAME completes "during the next system restart"),
[DelFiles](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-delfiles-directive)
(entry `name[,,,flag]`, DELFLG_IN_USE 0x1 queues an in-use deletion until
restart, "otherwise, such a file will not be deleted"; DELFLG_IN_USE1
0x10000), [DelService](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-delservice-directive)
and [Using Dirids](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/using-dirids).
Wine's [queue.c](https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/setupapi/queue.c)
`get_destination_dir` returns the system directory when neither the section
nor DefaultDestDir is listed; it reads DelFiles/CopyFiles flags from field 4.
The local Resource Kit, Appendix C `wrkappc_6.htm`, defines DestinationDirs
and the Windows 98 LDIDs (10 Windows, 11 System, 12 Iosubsys, 17 INF,
18 Help, 20 Fonts) and the `@file` DefaultDestDir rule. The Windows 98 DDK
remains unavailable.

NDP v5 (159,432 bytes; `CIUKI_DRIVER_PACK_MANIFEST_BYTES`, abi.h) keeps the
exact v4 prefix (152,576 bytes) and adds, per package file, its destination
(DIRID, subdirectory, COPYFLG bits; DIRID 0 for the INF itself and every
v1-v4 file), up to 16 DelFiles entries and up to 16 DelService entries
(name, SPSVCINST flags, event-log type and name). v1-v4 records keep their
readers and seals; their reparse comparison excludes the v5 records (they
were installed package-local). Mapped DIRIDs (`ndp_dirid_folder`, below the
Windows folder, folder ID 77): 10 the Windows directory, 11 `SYSTEM`
(Windows 98's system directory), 12 `SYSTEM32\DRIVERS`, 17 `INF`, 18 `HELP`,
20 `FONTS`; another DIRID refuses with a reason. The importer now accepts
any file type as a CopyFiles destination (the installer never executes it;
the INF's own loads keep their restricted types), the ignored temporary-name
field, every documented COPYFLG combination, DelFiles sections and records
DelService names; COPYFLG_NODECOMP (copy compressed bytes verbatim) refuses
because staging always decodes; a file named for two destinations refuses.

SYSTEM transaction (`fs/sysvc_drivers.c`, both the call-99 route and the
REGISTRY participant route used by Device Manager):

* Before BEGIN, under the store lock and after complete staging: the plan
  (`_ndp.transaction/files.ndp`, self-sealed, bound to BEGIN's next/previous
  seals and removal flag), the next package's owned record
  (`<stage>/files.ndp`) and originals (`oNN.ndp`), then the before-image of
  every target the transaction modifies (`bNN.ndp`). Each sealed inventory is
  written before the files it lists, so an interrupted preparation is removed
  exactly from it. Recovery requires the plan whenever either manifest has
  file effects.
* Decisions follow `ndis/setup_files.c` (`ndp_copy_decide`,
  `ndp_delete_decide`): identical bytes are not rewritten; a newer
  VS_FIXEDFILEINFO target is kept (and equal with OVERWRITE_OLDER_ONLY);
  no version on either side treats the target as older; NO_OVERWRITE and
  REPLACEONLY as documented; an open target (a deny-all open fails with a
  sharing violation) or REPLACE_BOOT_FILE is replaced at the next restart.
* After the namespace switch, before COMMIT: each write goes through a
  temporary file in the target directory (`~nd<plan><step>.tmp`) and a
  rename, on a VFS table bound to the initiating administrator, so SYSTEM
  writes exactly where that administrator's own open could (host test:
  another user's profile is accepted or refused identically). Missing
  destination directories are created and never removed, as SetupAPI.
  Restart operations keep their temporary file beside the target and a
  sealed record in `_ndp.pending`; the first `sysvc_pack_recover` of each
  boot applies them (MOVEFILE_DELAY_UNTIL_REBOOT), keeps one whose target is
  still open, and drops one whose owning package (name and seal) is no longer
  installed, so a removal or update before the restart cancels it.
* Recovery before COMMIT reverses each step: a target that holds this
  transaction's bytes, or that it removed, gets its before-image back; a
  foreign change is kept; this plan's restart records are withdrawn.
* Ownership. The owned record lists, per target, the package's bytes (or its
  deletion) and the original. An update takes over the previous package's
  claim and original, and so does a package installing bytes another
  installed package already placed there. Removal (and an update that drops
  a target) restores the original, or deletes a target the package created,
  only while the target still holds the package's bytes and no other
  installed package claims them; a DelFiles deletion is restored when the
  target is still absent. Removal of the package directory deletes the
  originals it lists.
* DelService: a name matching another installed package's associated
  service (identical adapters share a service name, as Windows devices share
  one service, so every match) writes `<that package>/deleted.ndp`
  (`struct ndp_deleted_marker`: deleting package, flags, event-log fields,
  plan seal); recovery before COMMIT removes it; a name matching nothing is
  success; every case is a line of the install log. Admission
  (`ndis/package_kernel.c`) skips a marked package with a log line; Device
  Manager's Driver File Details names the deleting package. Removing the
  deleting package does not restore the service (Windows does not);
  reinstalling or updating the deleted package creates a fresh directory,
  as AddService re-creates the service. The replaced package of the same
  adapter is retired by the replacement and never marked.

Device Manager's Driver File Details lists each file's destination
(`Windows\SYSTEM32\DRIVERS`, ...) and the DelFiles entries.

Original packages (read-only preview of the owner's pack): 3Com Typhoon
`Driver/D/EL99x_NT.inf` (10B7:9902) now passes with `EL99XN51.SYS` and
`EL99XRUN.OUT` to DIRID 12 (NOSKIP); Intel PRO/1000 `Driver/D/e1000325.inf`
(8086:1000, 1014:0119) passes with `e1000325.sys` to DIRID 12 and
`Prounstl.exe`/`e1000325.din` to DIRID 11; Marvell `yk51x86.inf` records its
`yukon`/`sk98wxp` DelService entries (flags 0xCC), which resolve as absent on
a system without those packages. Static parsing only; no original entry ran.

Known gaps, stated: (1) STOPSERVICE cannot stop the deleted package's
running host at once: the SYSTEM service has no driver-queue stop request,
so the host keeps running until it is disabled or the machine restarts (the
flag is recorded and logged); interface needed: a SYSTEM-side
`ops->stop(ctx, device)` that queues the existing Device Manager disable
request and waits for its completion. (2) DELETEEVENTLOGENTRY is recorded in
the marker; the deleted package's private event-log view stays in its
sealed `registry.ndp` and is unused while the package is not admitted.
(3) Destination subdirectories and names use the package name rules
(`[A-Za-z0-9_.-]`, 63 characters per component); a destination with spaces
or other characters still refuses. (4) A target larger than 64 MiB refuses
(transaction-time bound for its before-image and original copies).

Lead runtime evidence for this section (QEMU or hardware, not run here):
`ndis-destfiles-intel` (install the Intel PRO/1000 package through Device
Manager: `C:\WINDOWS\SYSTEM\Prounstl.exe`, `e1000325.din` and
`SYSTEM32\DRIVERS\e1000325.sys` appear; removal restores the previous state),
`ndis-destfiles-restart` (one destination held open by a program during the
install: replaced at the next boot, not before), and `ndis-delservice-marvell`
(the Marvell install logs `yukon`/`sk98wxp` as absent).

## Round 12: STOPSERVICE, long destination names, originals kept by rename

Lead decisions of 2026-11-28 11:00 (follow Windows; no restriction without
the owner). Written 2026-11-28; host-tested; no QEMU or hardware run. They
close known gaps (1), (3) and (4) of Round 11.

Research. Wine [install.c](https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/setupapi/install.c)
`del_service` (lines 1467-1484 of the current file): `OpenServiceW(scm,
name, SERVICE_STOP | DELETE)`; `ERROR_SERVICE_DOES_NOT_EXIST` returns
success; `if (flags & SPSVCINST_STOPSERVICE) ControlService(service,
SERVICE_CONTROL_STOP, &status);` with its result unused; then
`DeleteService`. Microsoft [ControlService](https://learn.microsoft.com/en-us/windows/win32/api/winsvc/nf-winsvc-controlservice):
SERVICE_CONTROL_STOP "Notifies a service that it should stop";
ERROR_SERVICE_NOT_ACTIVE "The service has not been started". Microsoft
[MINIPORT_UNLOAD](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nc-ndis-miniport_unload):
NDIS "will not call MiniportDriverUnload until after NDIS calls the
MiniportHaltEx function one time for each device instance";
[MINIPORT_HALT](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nc-ndis-miniport_halt)
lists the stop/remove reasons (the NDIS 5 page of MiniportHalt is no longer
published). Microsoft [Naming Files, Paths, and Namespaces](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file):
the reserved characters `< > : " / \ | ? *`, "characters whose integer
representations are in the range from 1 through 31", the reserved names
CON, PRN, AUX, NUL, COM1-COM9, LPT1-LPT9, "also avoid these names followed
immediately by an extension", and "Do not end a file or directory name with
a space or a period". Microsoft [MoveFileExW](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-movefileexw):
a move to another volume "simulates the move by using the CopyFile and
DeleteFile functions" (a same-volume move does not copy);
MOVEFILE_DELAY_UNTIL_REBOOT moves "until the operating system is restarted".
The local Resource Kit, Chapter 25 (`wrkc25_5.htm`): "After you install an
application, Windows 98 checks for files that are commonly overwritten by
setup applications. If any are found, a dialog box appears, enabling you to
restore the files from the hidden \Windows\Sysbckup directory".

Decision 1, STOPSERVICE. `struct sysvc_pack_ops` gains `stop(ctx, device)`
with ControlService(SERVICE_CONTROL_STOP) meaning: 0 stopped, 1 not active
(ERROR_SERVICE_NOT_ACTIVE), <0 failed. The call-99 adapter and the REGISTRY
participant route both pass `pack_stop` (`proc/syscalls_sysvc.c`), which
mediates the kernel's `ndis_installed_service_stop` (`ndis/installed.c`): a
published interface leaves the stack through `netif_stop`, whose NDIS stop
(`ndis/netif.c`) issues MiniportHalt and then stops and fences the host; an
unpublished adapter is halted the same way; one still initializing has its
host stopped (NDIS halts only initialized adapters). A completed stop closes
any open probe attempt and leaves the instance SKIPPED with reason
`service_stopped`; package admission already skips a package whose service
was deleted (Round 11), as Windows does not start a deleted service. A halt
that does not complete within the 2 s control deadline, or a stop without
an idle proof, is a fault (quarantine and the durable CKA1 attempt). The
SYSTEM transaction records, while resolving DelService, the device of each
installed package whose service it deletes with SPSVCINST_STOPSERVICE, and
calls `stop` for each once the deletion is committed (after COMMIT and the
journal cleanup, or after FINISH on the participant route): a rolled-back
installation stops nothing. As in SetupAPI the stop result never fails the
installation; it is logged (`stop: stopped|not active|failed`). An
installation interrupted after COMMIT completes at recovery without the
stop; the deleted package is then no longer admitted, so its host does not
run after the next start.

Decision 2, destination names. Destination subdirectories, DelFiles names
and CopyFiles destination names accept every Windows long-name character
(`ndp_long_name`/`ndp_long_relative`, `ndis/package.c`): refused are only
the characters Windows rejects (0x00-0x1F, `" * / : < > ? \ |`), DEL (the
CiukiOS VFS refuses it: `fs/path.c` `path_validate_name`), a trailing space
or period, the reserved device names with or without an extension, and
".", ".." or empty components (traversal outside the DIRID root). Bytes
0x80-0xFF are letters of the manifest's ANSI page; the SYSTEM transaction
spells paths as the VFS's UTF-8 (`ndp_ansi_utf8`, `ndis/setup_files.c`).
Store names stay strict: NDP v6 (161,480 bytes,
`CIUKI_DRIVER_PACK_MANIFEST_BYTES`; exact v5 prefix and seal, 159,432 bytes)
appends `destination_names[32][64]`, the CopyFiles destination name of a
file whose name is not a strict store name; the importer stores those bytes
as `lfnNN.dat`. A v5 record keeps its strict rules; a long name needs a
destination, never spells the store name itself, and a strict name that is
a device to Windows (`CON.dat`) is no destination either. Records keep
UTF-8 target paths of at most 256 bytes (Windows MAX_PATH less
`C:\WINDOWS\` for an ASCII path): the owned record (`files.ndp`, NDF1
version 2; the Round 11 version 1 is read exactly and widened) and the
restart record (NDQ1 version 2; version 1 read exactly). A Round 11 plan
(NDP5 version 1) is not replayed: its before-images were copies this code no
longer reads; recovery refuses and admission stays closed (no Round 11 image
left the lead's QEMU runs).

Decision 3, originals kept by rename. No target is copied any more, so its
size does not matter (the 64 MiB bound is gone; observation streams 4 KiB
reads for the hash and version). When a write or DelFiles step applies, the
target (verified to still hold the bytes the plan observed, else ESTALE)
moves through the administrator-bound table to `~nd<seal><step>.old` beside
it (proving that administrator may rename it), then through the SYSTEM table
into the store: to the next package's `oNN.ndp` when those bytes are its
original, otherwise to the journal's `bNN.ndp`, discarded after COMMIT. A
removal (or an update for targets it no longer covers) moves the previous
package's original back from `<previous>.remove/oNN.ndp`; an update takes
the previous package's originals over by rename (plan step ADOPT). Only an
original another installed package keeps is copied, inside the store. An
in-use target is replaced at the next restart as before; the restart moves
the replaced target into its owner's `oNN.ndp` when it still holds the
recorded original (otherwise it is replaced as Windows replaces it, and
logged); until then the package has no original for that target and its
removal leaves the target alone. Recovery before COMMIT reverses every step
by renames it can repeat after any interruption: new bytes leave the target
(a next-package copy is deleted, a previous original moves back to
`.remove`), then the kept bytes (beside the target, in the journal or in the
next package) move back; a foreign change still wins. Renames reserve fresh
LFN slots (`vfs_rename_relocate`): FAT's in-place rename keeps the short
entry's index and fails when a longer name needs more slots.

Decision 4. The destination-file cases of H16 run in their own runner,
`tests/host/security/test_driver_pack_files.py` (the same program in its
`driver-pack-files` mode; 45 s including the build), so the main H16 runner
(237 s including the build) stays under its 300 s program limit. The main
runner now creates `C:\WINDOWS\SYSTEM` before its resource baseline, as the
moved cases did: the namespace keeps a directory identity until teardown.
`test_updateux.py` (services group) and `test_policy_coverage.py` build the
H16 program through `test_system_services.build`, replacing copies of its
source list that had lost the registry participant sources and include path.

Host tests: the Round 11 H16 cases (35) on the rename design; Round 12 H16
cases: originals and update hand-over by rename (the same first cluster),
the journal keeping replaced bytes until COMMIT, every rename of an install,
an update, a removal and a rollback interrupted (28 cases, two recoveries
each), long destination names with spaces and an ANSI letter through
install and removal, 13 Windows-rejected names and 7 refused subdirectories,
v5/v6 rules, and STOPSERVICE (stopped, not active, failed, no flag,
rolled back, already deleted); `installed_test.c` (netif stop, halt,
initializing, busy, halt timeout, unproved idle); importer long names
(`package_test.c`); `ndp_ansi_utf8` and long-name leaves
(`setup_files_test.c`); the exact v5 reader (`manifest_versions_test.c`).

Lead runtime evidence for this section (QEMU or hardware, not run here):
`ndis-delservice-stop` (two NDIS packages; installing one whose INF deletes
the other's service with 0x200 halts and stops the other's running host,
`stop: stopped` in the log, its interface leaves Network Neighborhood),
`ndis-destfiles-lfn` (a package whose DestinationDirs names a subdirectory
with spaces: the files appear there and removal restores the previous
state), `ndis-destfiles-large` (an existing destination larger than 64 MiB
on the image is replaced and restored by rename, no second copy on the
volume).

## Round 12: device co-installers, a contract for review (not implemented)

AGENTS.md requires a reviewed contract before a new mechanism's code. This
section is that proposal for the helper item of the Remaining list; no code
runs a vendor DLL yet, and the importer still ignores `[DDInstall.CoInstallers]`
sections (so a package installs without its co-installer, as before).

Measured on the owner's pack (read-only scan of its 89 `Class=Net` INFs,
2026-11-28): 87 carry decorated NT sections and the other two are
`$Windows NT$` INFs; 38 declare `CoInstallers32` (37 through a
`.CoInstallers` section): `intelnic.dll` 8, `nicco.dll` 7, `cinsx500.dll` 4,
`w29ncpa.dll` 3, `fdco1ins.dll` 3, `etcoinst.dll`, `3c99x.dll`, `fdco1.dll`,
`nvcoe.dll`, `wl5cfg.dll`, `w20ncpa.dll`, `aeiwlcfg.cpl` 2 each, others 1.
None uses RegisterDlls/UnregisterDlls, ProfileItems, UpdateInis, RunOnce or
ClassInstall32; the pack holds no cabinet (CAB Quantum and cabinet sets are
not needed for it). Windows 98's own setup has no co-installers; they belong
to the NT SetupAPI semantics the selected NT sections carry.

Windows behaviour (Microsoft [Registering a Device-Specific Co-installer](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/registering-a-device-specific-co-installer),
[Co-installer Interface](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/co-installer-interface),
[Co-installer Operation](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/co-installer-operation)):
the `.CoInstallers` section copies the DLL (DIRID 11) and adds `HKR,,CoInstallers32,0x00010000,"file,entry"`
(REG_MULTI_SZ; the entry defaults to `CoDeviceInstall`); "Device-specific
co-installers are registered during the process of installing a device,
when the Coinstallers INF section is processed", and SetupAPI "then calls the
co-installers at each subsequent step". The entry is `DWORD CALLBACK
(DI_FUNCTION, HDEVINFO, PSP_DEVINFO_DATA, PCOINSTALLER_CONTEXT_DATA)`;
NO_ERROR, ERROR_DI_POSTPROCESSING_REQUIRED ("called again after the Class
Installer has processed the request") or another error, never
ERROR_DI_DO_DEFAULT. Per DIF request: class co-installers, device
co-installers, the class installer, the default handler (SetupDiInstallDevice
for DIF_INSTALLDEVICE), then post-processing "in reverse order", also after
an earlier failure. Device co-installers take no part in DIF_ALLOW_INSTALL,
DIF_INSTALLDEVICEFILES or DIF_SELECTBESTCOMPATDRV.

Proposed contract (decisions needed before code; see the report):

1. Declaration. The importer reads the selected `DDInstall.CoInstallers`
   section: its CopyFiles become ordinary v6 destination files (Round 11/12
   machinery), its `HKR,,CoInstallers32` value a new v6 helper record
   `{dll name, entry point}` (at most 8; store name rules as for files; the
   DLL must be one of the package's destination files). Other AddReg lines of
   the section are ordinary declared effects. Any other helper form refuses
   with its own reason.
2. Runner. `apps/ndhelper` (new): a Win32 process started by Device Manager's
   install/removal flow as the initiating administrator, loading only the
   recorded DLL from its staged copy, calling the entry with one
   HDEVINFO/SP_DEVINFO_DATA for the target PCI function and the DIF codes
   SetupAPI sends from DIF_REGISTER_COINSTALLERS on (install:
   DIF_REGISTER_COINSTALLERS, DIF_INSTALLINTERFACES, DIF_INSTALLDEVICE,
   DIF_NEWDEVICEWIZARD_FINISHINSTALL; removal: DIF_REMOVE), with pre- and
   post-processing as above. Needed from the Win32 lane: a setupapi.dll
   subset (SetupDiGetDeviceRegistryProperty, SetupDiOpenDevRegKey(DIREG_DRV)
   to the package's private HKR view, SetupDiGetDeviceInstallParams/
   SetupDiSetDeviceInstallParams, SetupDiGetSelectedDriver,
   SetupDiGetDeviceInstanceId), and a process restriction: no network
   sockets, file writes only below the Windows folder through the
   administrator's own access.
3. Effects. The helper's registry writes go to a capture session of the
   REGISTRY participant bound to the transaction token (reads see the
   staged plan over the live hives); captured values become declared,
   package-owned effects of the same SYSTEM transaction, undone by its
   rollback and by removal. Files it writes outside the package's
   destinations are recorded as owned destination files.
4. Placement. Pre-processing of DIF_INSTALLDEVICE runs after staging and
   before BEGIN; the default handler is the SYSTEM transaction up to APPLY;
   post-processing runs after APPLY and before COMMIT, so all effects commit
   or roll back together (Windows starts the device before post-processing;
   CiukiOS starts it after COMMIT). An error, a crash or a hang (deadline,
   then termination) of the helper fails the request and rolls back.

Win9x VxD loading, measured: the pack's only Net-class VxD is Cisco's
`vxdx500.vxd`, in the Windows 9x sections of `netX500.inf`/`netA504.inf`
(42 model bindings) whose NT sections are selected instead. No NIC of the
pack needs an LE/VxD loader; whether the item stays open for other media is
a lead decision.

## Round 13: device co-installers implemented

Lead decisions of 2026-11-28 12:35: the Round 12 contract above is approved
(isolated Win32 helper process, registry writes captured into the install
transaction, post-processing before commit, DIF codes in Windows order).
Written 2026-11-28; host-tested; no QEMU or hardware run.

Research. Microsoft [Co-installer Operation](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/co-installer-operation),
[Co-installer Interface](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/co-installer-interface),
[INF DDInstall.CoInstallers Section](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-ddinstall-coinstallers-section),
the DIF pages ([DIF_REGISTER_COINSTALLERS](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/dif-register-coinstallers),
[DIF_INSTALLDEVICE](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/dif-installdevice),
[DIF_NEWDEVICEWIZARD_FINISHINSTALL](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/dif-newdevicewizard-finishinstall),
[DIF_DESTROYPRIVATEDATA](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/dif-destroyprivatedata)),
[Identifiers for PCI Devices](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/identifiers-for-pci-devices),
[Instance IDs](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/instance-ids),
[SetupDiBuildDriverInfoList](https://learn.microsoft.com/en-us/windows/win32/api/setupapi/nf-setupapi-setupdibuilddriverinfolist)
and [SetupDiOpenDevRegKey](https://learn.microsoft.com/en-us/windows/win32/api/setupapi/nf-setupapi-setupdiopendevregkey)
(Co-installer Operation, DIF_NEWDEVICEWIZARD_FINISHINSTALL,
DIF_DESTROYPRIVATEDATA, Instance IDs, SetupDiBuildDriverInfoList and
SetupDiOpenDevRegKey fetched again on 2026-11-28; the others are the
Round 12 research and the previous session's citations, not re-fetched.
The co-installer and DIF pages are now archived under `/previous-versions/`
with the note that co-installer packages no longer receive a Microsoft
signature, which does not change the Windows XP-era behaviour the pack's
INFs expect). Quoted: "For postprocessing,
SetupDiCallClassInstaller calls co-installers in reverse order"; "A
co-installer that requests postprocessing is called even if a previous
co-installer failed the install request"; no co-installer timeout is
stated; DIF_NEWDEVICEWIZARD_FINISHINSTALL is sent "on successful completion
of DIF_INSTALLDEVICE processing", default handler None;
DIF_DESTROYPRIVATEDATA is sent "When Windows destroys a device information
set", and "A co-installer does not handle this DIF request. It simply
returns NO_ERROR in its preprocessing pass" (so it is still called); "An
instance ID is persistent across system restarts"; "If DI_ENUMSINGLEINF is
set, DriverPath contains a path of a single INF file".
Wine 10.0, the pinned source of CiukiOS's reused `setupapi.dll`
(`build/external/wine-10.0`): `dlls/setupapi/devinst.c`
`SetupDiOpenDeviceInfoW` (opens `Enum\<instance>`, requires `ClassGUID`,
refuses a `Phantom` instance), `create_device` (writes `ClassGUID` and
`Class`, upper-cases the instance ID), `SetupDiCallClassInstaller` and
`call_coinstallers`, `SetupDiBuildDriverInfoList` (`DI_ENUMSINGLEINF`
reads only `DriverPath`); `include/setupapi.h` (1-byte packing on 32-bit
builds). The co-installer DLLs of the owner's pack (read-only import scan,
2026-11-28) import the SetupDi device/driver/registry-key functions, ADVAPI32
registry functions, and several USER32/COMCTL32 dialog functions (property
sheets and message boxes).

What runs (lead decision 1):

1. Declaration (NDP v7, `CIUKI_DRIVER_PACK_MANIFEST_BYTES` 162,060; exact v6
   reader and seal kept). The importer reads the selected
   `DDInstall.CoInstallers` section before `DDInstall` itself: its
   `HKR,,CoInstallers32` multi-string (`0x00010000`, or `0x00010008` to
   append) becomes up to eight `{file, entry}` helper records (entry
   default `CoDeviceInstall`), each naming one of the package's files copied
   to DIRID 11; its other AddReg/CopyFiles/DelFiles/BitReg lines are ordinary
   declared effects. `device/`, the device instance key, joins the private
   views in v7 (co-installers write it with `SetupDiOpenDevRegKey(DIREG_DEV)`).
2. Capture (`apps/registry/driver_pack_capture.c`). Device Manager uploads the
   INF-only package and sends `RB_NDP_CAPTURE` (57): the REGISTRY broker
   verifies the staged package against its INF exactly as for EXECUTE,
   prepares its plan and opens the one capture session, owned by that link:
   two detached copies of the live hives, the *view* (the helper's registry)
   and the *reference*. Both receive the device as SetupAPI shows it to
   co-installers (the `Enum\PCI\...` instance key with HardwareID,
   CompatibleIDs, ClassGUID, Class, DeviceDesc, Mfg, LocationInformation,
   ConfigFlags; the Net class key's Class and description); the reference
   also receives what the default handlers alone write. The reply holds a
   16-byte join token from `getentropy`. Detached copies own their own
   HKEY_USERS root and number their handles from `0x60000000`, so a live
   handle the helper opened before it joined names nothing in the view
   (`ERROR_INVALID_HANDLE`) and no later profile switch of the live registry
   can free a key the copies use (found by the host test: a use-after-free).
3. Helper (`apps/ndhelper`, `/System/Win32/ndhelper.exe`). Device Manager
   copies the INF and each co-installer DLL, verified against the manifest's
   size and SHA-256, into `<TMPDIR>/ndh<token>` and starts the helper as the
   administrator: `ndhelper.exe install TOKEN INSTANCE INF DLL ENTRY...`
   (`apps/ndhelper/command.h`). The helper joins with
   `W32R_DRIVER_CAPTURE` (30; 29 before the final-round merge with `W32R_PRINT_CONNECT`) JOIN (same user and session, once, never the
   owner's link); from then on every registry request of the process reads
   and writes the view (HKLM, HKCU, HKCR and handles; HKU/HKCC/HKDD refused).
   It loads each DLL and entry as `call_coinstallers` does, opens the device
   with Wine's `SetupDiCreateDeviceInfoList`/`SetupDiOpenDeviceInfo`,
   selects the best compatible driver of the package INF
   (`DI_ENUMSINGLEINF`, then `SetupDiSelectBestCompatDrv`: the lowest rank,
   as Windows' DIF_SELECTBESTCOMPATDRV default handler), and runs DIF_REGISTER_COINSTALLERS,
   DIF_INSTALLINTERFACES, DIF_INSTALLDEVICE,
   DIF_NEWDEVICEWIZARD_FINISHINSTALL and DIF_DESTROYPRIVATEDATA in that order
   (`apps/ndhelper/dif.c`: device co-installers in registration order with
   PostProcessing FALSE, stopping at the first error; the default handler;
   post-processing in reverse order with InstallResult and the
   co-installer's own PrivateData, also after a failure; after a failed
   registration no device co-installer is called again, as none was
   registered). The default
   handlers of REGISTER_COINSTALLERS (driver key with CoInstallers32 and the
   instance's Driver value) and INSTALLDEVICE (the package's prepared INF
   plan, its private values, DriverDesc/ProviderName/DriverDate/
   DriverVersion/MatchingDeviceId/InfPath/InfSection/NetCfgInstanceId, the
   Service value and the service key) are the broker's PHASE request on the
   view, in that order only. FINISHINSTALL is sent without wizard pages
   (no class-install parameters). Exit status 0 only when
   DIF_INSTALLDEVICE succeeded.
4. Effects. `RB_NDP_CAPTURE_END` (58) compares view and reference: the net
   changes under the driver key, the service and event-log keys and the
   instance key become private values (`adapter/`, `service/`, `eventlog/`,
   `device/`: SET, DELETE, KEY, TREE); every other change becomes a declared
   effect of the package (`section CoInstallers32`, HKLM/HKCU/HKCR), owned and
   undone by removal and rollback like the INF's own. The record is sealed
   (NDC1) and applied once, to the next EXECUTE of the same package on the
   same link: the broker applies it to the INF-only manifest
   (`dp_capture_apply`), the manifest carries the record's seal
   (`capture_seal`), and staged verification accepts that manifest only
   with exactly that record. A client never uploads a captured manifest.
5. Placement and failure. Pre-processing, default handlers and
   post-processing all run on the view before the SYSTEM transaction
   begins; EXECUTE then applies the package and the captured changes in one
   durable transaction, so they commit or roll back together, as decided.
   Windows starts the device between DIF_INSTALLDEVICE's default handler and
   its post-processing; the view holds the same registry state at that
   point, but the miniport starts only after COMMIT (as every CiukiOS
   package). Any failure aborts the capture (`RB_NDP_CAPTURE_ABORT`, 59) and
   installs nothing: a refused capture, a file that is unreadable or differs
   from the manifest, a helper that cannot start, exits nonzero, crashes, or
   outlives `DP_COINSTALL_DEADLINE_MS` (300 s, then it is killed; SetupAPI has
   no co-installer timeout and a co-installer may wait for a message box),
   an END refusal (more changes than a package records: 96 effects, 192
   private values), or the owner's link closing. The private folder is
   removed in every case.

Round 13 lead decision 3: no Round 11 image ran, so the version-1 records
of Round 11 (NDF1/NDQ1 v1, NDP5 plan v1) are no longer read; another size
or version refuses. Decision 4: the Control Panel H12 fixture gains the
`ciuki_driver_control` stub its link needed since the Device Manager
Disable/Enable round.

Not done in this round, in order (see the report): DIF_REMOVE on removal
(the removal transaction does not take co-installer changes yet; packages
with co-installers are removed without calling them, which undoes every
value they captured at installation); the process restriction of the
contract (no network sockets, file writes only below the Windows folder)
needs a kernel spawn restriction that does not exist; files the helper
writes are not recorded as owned destination files.

Host tests: `tests/host/ndis/test_coinstallers.py` (the DIF sequence
including failures, post-processing order and removal; ndhelper's command
line format/parse with refusals; Win32 paths with CP1252 and refusals;
Device Manager's capture/extract/helper/END order and each of the ten abort
paths; verified extraction, including changed media, existing names and
names Windows refuses), `test_package.py` `test_coinstallers` (selection,
append, refusals, v7 records, capture application and staged comparison),
`test_registry_participant.py` (the capture over the real broker and live
hives: no EXECUTE before the helper ran, one session, token/user/session
JOIN rules, the live handle refused in the view, PHASE order, default
handler values, net private/global changes including `device/Device
Parameters`, owner-only END, a captured manifest never accepted from a
client, EXECUTE applying the record, the session ending with its link).

Lead runtime evidence for this section (QEMU or hardware, not run here):
`ndis-coinstaller-intel` (install the Intel PRO/1000 package whose INF
registers `IntelNic.dll`: ndhelper.exe runs, `ndhelper check=ended module=install` in the
log, the package's Device Manager details list the co-installer's values,
removal leaves the registry as before), `ndis-coinstaller-fail` (a package
whose co-installer returns an error from DIF_INSTALLDEVICE: nothing is
installed, the reason shows), `ndis-coinstaller-hang` (a co-installer that
never returns: Device Manager stops it after 300 s and nothing is
installed).

## Round 13 continuation: installer effects original packages use

Recorded 2026-11-28 (Remaining list item "other installer effects"). A
read-only census of the owner's pack (77 `Class=Net` INFs, 64 with a PCI
hardware ID, each previewed for its first PCI ID with
`build/codex/ndis-preview`) found refusals where SetupAPI installs the
package. Each rule below follows the reused implementation (Wine 10.0,
`build/external/wine-10.0/dlls/setupapi`) or Microsoft's INF pages; nothing
here adds a CiukiOS-only restriction.

* **Missing or empty sections.** An AddReg, DelReg, BitReg, CopyFiles or
  DelFiles directive naming a section that is missing or has no lines has
  no effect (Wine `install.c`: `registry_callback` finds no first line and
  succeeds; `copy_files_callback` and `delete_files_callback` ignore the
  queue result). Cisco `net21.inf` and `net5211.inf` name an empty
  `[DEFAULTDESTDIRS]` in CopyFiles. A section defined only in another
  loaded INF is refused with its own reason (the parser does not merge
  appended INFs); `DelFiles=@file` stays refused (Microsoft documents `@`
  only for CopyFiles).
* **DriverVer in DDInstall.** Microsoft [INF DriverVer
  directive](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-driverver-directive):
  "DriverVer directives in the DDInstall sections are more specific and
  take precedence over the global DriverVer directive in the Version
  section". The selected DDInstall section's DriverVer replaces the
  package's version (`DriverDate`/`DriverVersion` in the driver key); in a
  Needs section it is accepted without effect (Broadcom `bcmwl5.inf`).
* **Port1DeviceNumber / Port1FunctionNumber.** Microsoft [DDInstall
  Section in a Network INF
  File](https://learn.microsoft.com/en-us/windows-hardware/drivers/network/ddinstall-section-in-a-network-inf-file):
  the first port's PCI device or function number of a multiport adapter,
  "displayed in the Connection Properties dialog box". Accepted as
  metadata (device 0-31, function 0-7; Intel `e1e5132.inf`).
* **DelReg lines with AddReg flags.** Microsoft [INF DelReg
  directive](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-delreg-directive)
  documents 0x2000, 0x4000 and 0x18002 and says flags may define "the data
  type for a value entry". Wine's `registry_callback` ignores a DelReg line
  whose nonzero flags lack `FLG_ADDREG_DELREG_BIT` (0x8000), deletes with
  it (the key for `FLG_DELREG_KEYONLY_COMMON`), and reads no field after
  the flags except the MULTI_SZ_DELSTRING string. Cisco `netX500.inf`
  reuses AddReg lines (`HKR,,PCCARDAttributeMemoryAddress,1,01,00,00,00`)
  in its DelReg section. The forms Microsoft documents keep their meaning;
  a line with no key (`HKR` alone) stays refused.
* **INF line length.** SetupAPI has no logical-line limit (Wine
  `parser.c` bounds only a field); Intel `e100b325.inf` has a
  6,937-character `[ControlFlags] ExcludeFromSelect` line. A line of 4,096
  characters or more is kept and refuses the installation only when the
  installation reads it.
* **Ndi `Base`.** `HKR,Ndi\params\<name>,Base,,16` makes the parameter's
  Min, Max, Step and Default hexadecimal text, with or without `0x` (Cisco
  `netX500.inf` SSID1: `Max "ffffffff"`), as NDIS reads
  NdisParameterHexInteger strings; the default is written as a DWORD.
  Microsoft's Advanced-page document does not describe `Base`; a value
  other than 10 or 16 is refused with its own reason.
* **Defaults already present.** A default is written only when the
  adapter key has no value of that name, so a default is validated only
  then (3Com `W9X90XBC.INF` writes `HKR,,SWCblDet,,"0"` and declares an
  enum default "Off" that names no enumeration entry).
* **Key names.** A global or private key name may contain any printable
  character but `\` (Microsoft "Structure of the Registry"; the CiukiOS
  registry server's `wr_name` already accepts them); 3Com `W9XEL90X.INF`
  writes `Software\InstalledOptions\3Com\NIC\3Com\???`. `/` stays refused
  because it separates the package's private views (`adapter/`), and `.`
  or `..` components as traversal.

Census after these rules (`build/codex/ndis-r13b-census-*.log`): 50 of the
64 INFs with a PCI ID preview (33 before). The 14 left: Win9x-only INFs
(`$Chicago$` without an NT section: Broadcom `bcmwl5a.inf`, Linksys
`WMP54GSa.inf`, Realtek `Netrtlx.inf`/`NetrtOEM.inf`; Win9x model selection
and VxD loading, later items), Intel `e100ant5.inf` (its Manufacturer line lists `NTx86`
but only the undecorated `[Intel]` exists; Microsoft [INF Manufacturer
Section](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-manufacturer-section):
"If your INF contains Manufacturer section entries with decorations, it
must also include INF Models sections with names that match", the
undecorated section serving systems before Windows XP; CiukiOS selects as
NT 5.2, so the refusal stands; Wine's `SetupDiGetActualSectionToInstallW`
would fall back to `[Intel]`), Intel `e100a325.inf`/`e100b325.inf` (a 266-byte REG_SZ help string
above the 256-byte package value record, lead decision on value size),
Intel `e1e5132.inf` 8086:105E (more than the 192 private records, same
decision), Intel `w39n51.inf` (registers its co-installer through the
DDInstall AddReg instead of a `.CoInstallers` section), Intersil PRISM
`PRISMNIC.inf` (empty copy sections: the package ships no driver file, a
correct refusal). These are parsing results; no original driver ran.

Host tests: `tests/host/ndis/inf_operations_test.c` `installer_effects`
(empty and missing sections, `DelFiles=@`, DDInstall and Needs DriverVer,
Port1 bounds, RegisterDlls refused, long lines read and unread, Base 16
bounds/step/default and invalid base, enum default with and without the
INF's own value) and `global` (DelReg with 0x8000, ignored AddReg-flag
lines, extra fields, MULTI_SZ_DELSTRING with an extra field, `?`/`:`/`*`
key names sealed, `/` and `..` refused); `package_test.c`
`deletion_cases` (private DelReg forms and a missing DelReg section).

## Round 14: no co-installer deadline, NDP v8, AddReg co-installers

Lead decisions of 2026-11-28 16:30 (directive fx-ndis, Round 14). Host
evidence only; no Round 14 code has run on a guest.

### Decision 1-4 (recorded)

1. The whole DIF sequence runs before the SYSTEM transaction's BEGIN and
   EXECUTE applies the package and the captured changes in one durable
   transaction (accepted: same atomicity).
2. **No deadline.** SetupAPI has none (Microsoft "Co-installer Operation"
   states no timeout), so `DP_COINSTALL_DEADLINE_MS` is gone. Device
   Manager runs the installation on a worker (`cp_job`) behind a progress
   dialog; a co-installer that shows its own dialog is visible to the user
   meanwhile. The dialog's Cancel sets the host's cancel flag
   (`cp_host.pack_cancel`); the helper wait (`coinst_wait`, 50 ms steps)
   sees it, kills and reaps `ndhelper.exe` and aborts the capture; a Cancel
   after the helper ended drops the ended capture before EXECUTE. Either
   way nothing was installed ("The installation was cancelled. No change
   was made."). While the worker runs, the Device Manager buttons are
   disabled and leaving the page or closing the Control Panel waits for it.
3. The helper runs with the installing administrator's ordinary rights, as
   Windows runs co-installers inside the device installer's process; no
   spawn restriction.
4. Files the helper writes are neither recorded nor rolled back, as on
   Windows.

### Decision 6: NDP v8, values and effects without fixed bounds

The v7 record bounded a value at 256 data bytes (`NDP_DATA`), the private
values at 192 and the declared effects at 96. Real INFs exceed them: Intel
`e100a325.inf`/`e100b325.inf` (82557/8/9, `MiniHelp` REG_SZ strings of
216-266 bytes) and Intel `e1e5132.inf` (more than 192 private values).
Microsoft ["General Syntax Rules for INF Files"](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/general-syntax-rules-for-inf-files),
"INF Size Limits": "The maximum length, in characters, of an INF file
field, before string substitution and including a terminating NULL
character, is 4096" and "After string substitution, the maximum length, in
characters, of an INF file string is 4096"; the [INF AddReg
directive](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-addreg-directive)
gives binary data as "a sequence of bytes separated by commas" with no
maximum. The registry's own value limit ([Registry Element Size
Limits](https://learn.microsoft.com/en-us/windows/win32/sysinfo/registry-element-size-limits):
"Available memory (latest format)") is, in CiukiOS, the registry server's
`W32R_DATA` (64 KiB).

Format (`src/kernel/ndis/package.h`):

* `NDP_VERSION` 8. A v8 record is the v7 struct (every fixed field at its
  v7 offset, the in-place `parameters`/`extra_parameters`/`effects`
  arrays zero) followed by a tail: `struct ndp_tail` (value pool size,
  effect pool size, helper phases, reserved zero), `parameter_count`
  `struct ndp_value` records (key, name, type, bytes, offset), their data
  pool, `effect_count` `struct ndp_effect` records (root, operation,
  flags, line, INF, section and a value record) and their pool. Each
  datum sits at its canonical offset (4-byte aligned, record order, no
  gap, zero padding), so a manifest has exactly one byte image and one
  seal; the seal covers the tail. A value holds up to `NDP_VALUE_MAX`
  (65,536) bytes; counts are bounded only by the record, at most
  `NDP_MANIFEST_MAX` (4 MiB, the store's existing file bound).
  `CIUKI_DRIVER_PACK_MANIFEST_BYTES` is now that maximum.
* Keeping the v7 layout as the header keeps the v1-v7 readers and seals
  exact (a v5-v7 record is read as before) and every header field shared;
  the cost is about 150 KiB of zero arrays per v8 record (on disk and in
  memory), the same as a v7 record. Compacting it would be a v9 decision.
* `registry.ndp` of a v8 package is the value records and their pool
  (`ndp_registry_bytes`, `ndp_registry_tail`), verified byte for byte by
  `ndp_verify` as before.
* Access: `ndp_value_at` / `ndp_effect_at` give read-only views of any
  version (header inline functions, so the NDIS host models need not link
  the reader); `ndp_effect_view_valid` holds the effect rules for both
  limits; the hosted builder (`struct ndp_build`, `ndp_build_put`,
  `ndp_build_effect`, `ndp_build_load`, `ndp_build_finish[_into]`) is the
  only writer of v8 records.

Producers and consumers:

* Importer (`apps/control/driver_pack.c`): private values and effects in
  the builder; AddReg lines are split into up to 2,049 fields with a
  64 KiB expansion buffer (a 4,095-character string after substitution,
  binary data as long as one INF line); MULTI_SZ append/remove work on 64
  KiB values (`ndp_multi_append_into`, `ndp_multi_remove_into`); the
  manifest is finished in place in `struct dp_plan`, whose manifest member
  is now last and followed by `tail_room` up to `NDP_MANIFEST_MAX`.
  A package is staged only as v8 (`dp_verify_staged` refuses another
  version; installed v1-v7 packages are read, never staged again) and the
  staged comparison is one byte compare of the canonical record.
* Capture (`dp_capture_apply`, `dp_capture_apply_new`): applied through the
  builder; the old "more registry values than a package can record"
  refusal now means only the store record.
* REGISTRY broker: uploads up to `NDP_MANIFEST_MAX`; staged manifests read
  at their own size (`ndp_read_size`, `ndp_read_manifest_into`); the
  checkpoint's manifests are owned records of their own length
  (`RB_NDP_CHECKPOINT_MAX` and `NDS_CHECKPOINT_MAX` grow by two records);
  the capture view takes private values through views.
* Kernel: the SYSTEM store keeps its three manifests and the snapshot's in
  records reserved at the file's length (`struct pack_record`), writes
  `registry.ndp` from the tail; `syscalls_sysvc.c` copies an upload into a
  record of its length; `ndis_package_find` returns an MM_NET record of
  the manifest's length (`ndis_package_release`), which the installed host
  keeps; NdisReadConfiguration measures a value and writes its NT form in
  256-byte pieces into the miniport's pool (a string is counted by a
  UNICODE_STRING, so one longer than 32,767 characters has no NDIS form:
  reading it fails, as on Windows, and the adapter still starts).

Still bounded (Remaining): the REGISTRY plan/ledger records
(`struct ndp_reg_state`, `NDP_REG_RECORDS`) keep 256-byte before/after
images and 192 changes, so a v8 package with a global value longer than
256 bytes is refused when its plan is prepared (E2BIG), and the capture
record (`struct ndp_capture`) keeps 96 effects, 192 private changes and
256-byte values per run. No pack INF needs either today (the census below
found only private values beyond the old bounds). Making them
variable-length is the next format step (plan v3, ledger v3, capture v2).

### Decision 8: CoInstallers32 written by a plain AddReg line

Wine 10.0 `SetupDiCallClassInstaller` (devinst.c) reads the device's driver
key `CoInstallers32` at every request and calls each entry
(`call_coinstallers`); DDInstall's AddReg is applied by
DIF_INSTALLDEVICE's default handler. So an entry written by a DDInstall
AddReg line (Intel `w39n51.inf`:
`HKR,,CoInstallers32,0x00010000,"w39NCPA.dll,ClassCoInstallerEntryPoint"`)
takes part from the request after DIF_INSTALLDEVICE on, and the
`.CoInstallers` entries stay for every later request unless the plain line
replaced them. The importer records, per helper, `NDP_HELPER_REGISTERED`
(in the value after `.CoInstallers`) and `NDP_HELPER_INSTALLED` (in the
value after DDInstall's AddReg, which starts from the registered list; a
plain line replaces it, `0x00010008` appends); v7 helpers are both. The
DLL must still be one of the package's DIRID 11 files (Wine:
`LOAD_LIBRARY_SEARCH_SYSTEM32`). The capture view writes the registered
list at DIF_REGISTER_COINSTALLERS and the installed list at
DIF_INSTALLDEVICE when they differ.

### Decision 5: DIF_REMOVE at removal

Microsoft ["DIF_REMOVE"](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/dif-remove)
is sent to co-installers before the default handler, SetupDiRemoveDevice,
"removes the device from the system"; Wine's `SetupDiCallClassInstaller`
reaches the co-installers of the installed driver key's CoInstallers32.
CiukiOS removal now does the same before the SYSTEM removal transaction:

* Device Manager (`pack_transaction` for a removal) reads the installed
  manifest (`dp_installed_manifest`); when its CoInstallers32 list
  (`NDP_HELPER_INSTALLED` helpers) is not empty, `dp_coinstall_remove`
  sends `RB_NDP_CAPTURE` with the removal upload, starts `ndhelper.exe
  remove TOKEN INSTANCE DLL ENTRY PHASES...` with the installed copies
  (`C:\WINDOWS\SYSTEM\<name>`, as GetSystemDirectory names the system
  directory; nothing is extracted, no INF: a removal selects no driver),
  waits (Cancel as for an installation) and ends the capture; EXECUTE
  follows on the same link. The removal runs on the same worker behind a
  progress dialog with Cancel.
* The REGISTRY broker opens a removal capture (`rb_ndp_capture_build`,
  `removal`): the view and the reference are the live hives (which already
  hold the installed package's global values) plus the installed device as
  the manifest describes it (instance key with `Driver`, the driver key
  with its private values, CoInstallers32 and SetupAPI values, the service
  keys). Only `PHASE(DIF_REMOVE)` is accepted; its default handler deletes
  the instance key and the driver key with everything below them
  (`remove_tree`), and the reference has it applied. END keeps only global
  changes (the device keys and the package's private views go away with
  it) in an `NDC_REMOVAL` record, which `dp_capture_apply` refuses for any
  installation.
* EXECUTE of the removal of a package with such helpers takes the link's
  ended removal capture (without it: `-EOPNOTSUPP`, as SetupAPI's
  DIF_REMOVE precedes a removal); `rb_ndp_prepare` passes its effects to
  `ndp_reg_prepare_unowned`: after the package's own values are undone,
  SET/DELETE/KEY/TREE are applied as Windows keeps them, never claimed (no
  ledger record, zero owner) whoever owned the object, with unowned missing
  parents; a TREE never removes a machine or account root; an owned claim
  an unowned change overwrote is relinquished. The plan carries them, so
  the checkpoint, crash recovery and replay are those of every removal.

### Census

Read-only preview of every `Class=Net` INF of the owner's pack
(`build/codex/ndis-r14-census.log`; this census also reads UTF-16 INFs,
89 INFs, 73 with a PCI ID): 62 preview. Of the round 13 census's 64 PCI
INFs, 56 preview (50 before): Intel `e100a325.inf` and `e100b325.inf` (both
copies), `e1e5132.inf` 8086:105E and `w39n51.inf` now pass. Parsing
evidence only; no driver ran.

### Host tests

`tests/host/ndis/manifest_versions_test.c` `v8` (600 values, a
4,096-character string, a 64 KiB binary value, 130 effects, a 300-byte
effect value, the record bound, odd-chunk reads, `registry.ndp` slices,
thirteen corruptions, builder round trip); `package_gate_test.c` (a v8
record admitted at its own size, registry tail tampering, extra byte,
allocation failure); `installed_test.c` (NT forms in pieces, a
4,096-character value, a 40,000-character value without an NDIS form);
`coinstaller_test.c` (AddReg-registered co-installer phases, replace and
append over a `.CoInstallers` list, phase-bit validation, a full capture
record appended); `inf_operations_test.c` (257- and 1,350-byte binary
values, more than 192 values and keys, a 257-byte multi-string append,
4,095- and 4,096-character strings); `coinstall_run_test.c` (Cancel ends
the helper: kill, reap, abort); `tests/host/desktop/device_manager_test.c`
(the installation worker, its progress dialog, disabled buttons, no
deadline, Cancel and the cancelled result; the removal on the worker);
`reg_effects_test.c` `unowned_removal` (undo then unowned SET over the
package's own and another package's values, a new key tree, TREE of a
system key, every replay cut, refusals); `registry_participant_test.c`
(removal capture: EXECUTE refused before DIF_REMOVE, the installed device
in the view, install phases refused, SetupDiRemoveDevice, global-only
`NDC_REMOVAL` record, the unowned change in the prepared removal plan,
EXECUTE taking the record); `coinstall_run_test.c` (the removal command
line, installed DLL paths, only installed-list helpers, cancel, failure,
END, busy, seal mismatch, no run without helpers); `dif_test.c` (phase
masks over install and removal sequences); the SYSTEM-services runner's
joined transaction now stages the importer's v8 record (registry.ndp tail,
checkpoint, recovery, removal) and its kernel-store fixtures the v7 layout.

## Round 15: NDP v9, dynamic registry records, long lines, REG_LINK, large INFs

Lead decisions of 2026-11-28 18:25 (directive fx-ndis, Round 15). Host
evidence only; no Round 15 code has run on a guest.

### Decision 1: the compact v9 record

v8 kept the 162,060-byte v7 struct as its header (about 150 KiB of zero
arrays per record). The 1998-2004 targets have 64-128 MiB, so v9
(`NDP_VERSION` 9, `src/kernel/ndis/package.h`) keeps only the fixed v7
fields (same names, types and meaning), `ownership_bytes`, a
`struct ndp_origin` and the tail header: a 13,952-byte header
(`NDP_V9_HEADER_BYTES`) followed by the v8 tail format (value records and
pool, effect records and pool, canonical offsets, one byte image, one
seal). Intel `e1e5132.inf` 8086:108B (180 values, 8 effects) is a
58,524-byte record (v8: 217,068 for its 8086:105E model).

Every in-memory manifest is v9. A v1-v8 `manifest.ndp` of an installed
package is converted when read (`ndp_upgrade`, `ndp_load`): the origin
records the file's version, its exact `manifest.ndp`/`registry.ndp`
lengths, its own seal and the SHA-256 of its `registry.ndp`, and that
version's rules keep applying (`ndp_rules`). The conversion is
deterministic, so every reader of one installed file computes the same v9
record and seal; a v2 `ownership.ndp` is converted to the v3 ledger below
(`ndp_reg_ledger_upgrade`) and bound to the converted record.

### Decision 2: a failed or missing co-installer blocks removal

Accepted as implemented in Round 14 (Windows fails the removal when a
co-installer fails DIF_REMOVE). No change.

### Decision 3: new installations only in the current format

A native v9 record has a zero origin. The REGISTRY broker refuses a staged
next package that is not one (`apps/registry/driver_pack.c`, after
`ndp_load_malloc`), the importer stages only v9 (`dp_verify_staged`), and
the kernel's direct path accepts a new installation only as a native
record (`sysvc_drivers.c`, `pack_current`); a package's own `manifest.ndp`
must have a zero origin, only the journal's `old.ndp` (the previous
package's in-memory record) may be a converted one. Installed records of
v1-v8 stay readable.

### Decision 4: registry plan, ownership ledger and capture without caps

The v2 plan (192 changes of 804 bytes, 308,860 bytes), ledger (154,448)
and capture (96 global and 192 private changes) held 256-byte values; a
global value above 256 bytes was refused at plan preparation.

* Registry records v3 (`src/kernel/ndis/reg_effects.h`): a 32-byte plan
  header, `count` changes (object, before and after slots of 48 bytes
  whose data sit in the record's pool at canonical 4-byte-aligned
  offsets), the pool, the plan's v3 ownership ledger (a 64-byte header,
  its records, pool and seal) and the plan's seal. Values up to
  `NDP_VALUE_MAX` (64 KiB), counts bounded only by one record
  (`NDP_REG_RECORD_MAX`, 4 MiB). The io callbacks exchange
  `struct ndp_reg_state` with a data pointer (reads go to the caller's
  64 KiB buffer); `ndp_reg_prepare` returns a malloc'ed sealed plan.
* Capture v2 (`sdk/private/ndis_capture.h`, magic `NDC2`): header, global
  effect records and pool, private records and pool, seal; at most
  `NDP_CAPTURE_MAX` (4 MiB). Built by `dp_capture_add_private`,
  `dp_capture_add_effect` and `dp_capture_finish`; `wr_ndp_delta` carries
  a data pointer.
* Checkpoint: NDJ1 word 32 is the plan's own length (between the smallest
  plan, 160 bytes, and 4 MiB); the kernel's selection check
  (`checkpoint_selection`) and journal binding (`journal_bound`) read the
  plan header and its ledger at their recorded offsets.
  `NDS_CHECKPOINT_MAX` grows from `+308,860` to `+4 MiB` for the plan
  (installer scratch, not the F6 budget).

### Other installer effects

* **REG_LINK.** An INF line with flags `0x00060001` writes a value of
  type 6 with the raw bytes given: Microsoft's AddReg directive allows any
  type number in the high word with `FLG_ADDREG_BINVALUETYPE`; a REG_LINK
  value is a link only in a key created with `REG_OPTION_CREATE_LINK`
  ([RegCreateKeyEx](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regcreatekeyexa):
  "The target path is assigned to the L"SymbolicLinkValue" value of the
  key"), which no INF flag requests; Wine 10.0 `install.c` marks its own
  link creation as "Wine extension: magic support for symlinks". So the
  importer, the record validators (`ndp_data_valid`, `ndp_value_valid`,
  `NDP_LINK`) and the registry server (`wr_put`, also `RegSetValueEx`)
  store type 6 as data, as Windows does in an ordinary key; Windows 98's
  registry has no links. The NDIS configuration services have no
  representation for it (read fails, as for other raw types).
* **Lines of any length.** SetupAPI bounds a field and a substituted
  string at 4,096 characters with the NUL, not a line (Microsoft "General
  Syntax Rules for INF Files"). Each loaded INF now sizes its line buffers
  from its longest logical line (`struct document.line`, at least 4,096):
  a 6,013-character binary AddReg line and a 4,556-character directive list
  are read; directive and Include lists hold as many sections as the line
  holds. A field of 4,096 characters or more, and a `[Strings]` value of
  4,096 or more, refuse ("Oversized or malformed INF line.").
* **Large INFs.** Broadcom's UTF-16 `bcmwl5.inf` (1,208,610 bytes, 22,615
  entries; 555,872 bytes in another copy) was refused as a "missing or
  oversized INF dependency": it exceeded the importer's 512 KiB INF bound
  and its 8,192-entry table. It has no Include/Needs. Entries are now a
  growing table, and `DP_INF_LIMIT` is 16 MiB (SetupAPI documents no INF
  size limit; the bound keeps one INF's in-memory text, twice its size,
  within installer memory). All three copies now preview (the 1.2 MB one
  for its subsystem-specific model `PCI\VEN_14E4&DEV_4301&SUBSYS_12F3103C`).
* **Values outside the system code page** stay refused (see the report's
  decisions): the hive stores strings as UTF-16, but NDP string data,
  identities, the plan's before-images and the NDIS configuration
  conversion are CP1252 throughout.

Census (read-only, `build/codex/ndis-r15-census.log`): 65 of the pack's 89
Class=Net INFs preview (62 in Round 14); the remaining PCI refusals are
Win9x-only INFs (Broadcom `bcmwl5a.inf`, Linksys `WMP54GSa.inf`, Realtek
`NetrtOEM.inf`/`Netrtlx.inf`) and Intersil `PRISMNIC.inf` (co-installer DLL
not copied to the system directory).

Tests: `manifest_versions_test.c` (v1-v8 seals read and converted, v9
compact record), `reg_effects_test.c` (4,096-character and 64 KiB values,
300 effects, v3 plan/ledger, v2 ownership converted),
`registry_participant_test.c` (live broker with v3 records, REG_LINK raw
values through plan, eight hive cuts, restart and exact removal),
`coinstaller_test.c` (v2 captures, 300 global changes and 3,000/4,000-byte
values applied), `inf_operations_test.c` (REG_LINK, long lines, 9,000
entries, the 4,095/4,096-character field edge), `parser_allocation_test.c`
(row-table growth failures), the SYSTEM-services runner (v9 records, v3
checkpoint plan) and `tests/host/win32/registry_test.c` (REG_LINK through
`RegSetValueEx`/`RegQueryValueEx`/`RegGetValue`).

## Round 16: code-page refusal, INFs of any size, DIRID substitution, Windows 98 selection

Lead decisions of 2026-11-29 00:50 (directive `fx-ndis` "Round 16"):
follow Windows 98 where it is unambiguous.

### Decision 1: values outside the system code page are refused

Windows 98 cannot store them: its INF processing and registry are ANSI.
SetupX writes registry strings in the ANSI code page (Windows 98 Resource
Kit, appendix C `wrkappc_6.htm`, [DestinationDirs]: "OEM/SFN LDIDs are used
for file copying, ANSI/LFN are used for strings written to the registry");
Microsoft's [Creating International INF
Files](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/creating-international-inf-files)
describes the only alternative as the NT path ("If the INF file is in
Unicode (UTF-16) format, Windows uses the full Unicode character set";
otherwise "Windows uses the current locale to translate characters"), and
[RegSetValueEx](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regsetvalueexa)
converts ANSI strings "to Unicode before it is stored in the registry" only
on Windows 2000 and later (its minimum client). The importer therefore keeps
refusing a selected UTF-16 value, name, key, label or source field that the
system code page (CP1252 for the supported English/Italian locales) cannot
represent: "Selected INF text is not lossless in the system ANSI code page."
Unused non-ACP text (other locales' `[Strings]`, comments, unselected
models) has no effect, as before. Host coverage: `inf_encoding_test.c`
(U+0100, U+4E00, U+1F600 and unpaired surrogates in AddReg data, service
DisplayName and SourceDisksFiles refuse; all 128 high CP1252 bytes in five
encodings round-trip).

### Decision 2: no INF size limit

SetupAPI and SetupX read an INF of any size into memory; Microsoft bounds a
field and a substituted string, not a file ([General Syntax Rules for INF
Files](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/general-syntax-rules-for-inf-files),
"INF Size Limits"). The 16 MiB `DP_INF_LIMIT` is gone, and so is the 4 MiB
bound the source stream and the record applied to every package file when
that file is an INF:

* `ndp_file_limit(name)` (`package.h`): an `.inf` package file has no bound
  but its 32-bit size (the FAT32 file limit, `NDP_INF_LIMIT`); every other
  package file keeps the 4 MiB bound (`NDP_FILE_LIMIT`). `ndp_manifest_valid`,
  the importer's media reads (`media_open`, preview hashing, staging copies),
  the trusted reparse (`fetch_staged_inf`) and the SYSTEM store's `copy_in`
  all use it.
* The private source stream carries its own limit
  (`ciuki_pack_stream_init_limit`, `CIUKI_PACK_INF_LIMIT`): an ordinary,
  SZDD, KWAJ or CAB INF source decodes past 4 MiB; the default
  initialisation keeps 4 MiB for the other files.
* Memory is the only bound: the importer's INF fetch reports a failed
  allocation as `-ENOMEM` and the parser refuses cleanly ("Not enough memory
  for INF parser."), never as a missing file or a fallback; the UTF-16
  text buffer (twice the file) checks its size arithmetic on 32-bit hosts.

Host coverage: `package_test.c` previews, installs, verifies (staged
reparse) and removes a 17 MiB ANSI INF and a 5 MiB UTF-16 INF and keeps a
4 MiB + 1 byte `.dat` refused; `pack_stream_test.c` decodes a lengthless
4 MiB + 1 byte LZSS stream and a declared SZDD length past 4 MiB only under
the INF limit; `parser_allocation_test.c` adds the out-of-memory fetch to its
95 allocation failure points.

### Decision 3: fields of 4,096 characters or more refuse

Kept as Round 15 implemented it: "The maximum length, in characters, of an
INF file field, before string substitution and including a terminating NULL
character, is 4096" and "After string substitution, the maximum length, in
characters, of an INF file string is 4096" ([General Syntax Rules for INF
Files](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/general-syntax-rules-for-inf-files)).
A longer field or `[Strings]` value refuses the install ("Oversized or
malformed INF line."); Wine truncates at 511 characters instead
(`MAX_FIELD_LEN`), which is not Windows behaviour. `inf_operations_test.c`
keeps the 4,095/4,096 edge.

### DIRID substitution in string fields

Microsoft [Using Dirids](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/using-dirids):
"the string substitution, or %dirid% form, can be used anywhere a string is
expected, with the exception of the INF Strings section". Windows 98 does
the same with LDIDs (Resource Kit appendix C, [Update INI]: "Setup replaces
an LDID with an actual name during installation. An LDID has the form
%ldid%"). The importer's `expand` now follows SetupAPI's order (Wine 10.0
`dlls/setupapi/parser.c` `get_string_subst`): a `[Strings]` key first, then
a decimal number (as `wcstol`: leading blanks, a sign, every character
consumed) as a directory ID, whose trailing backslash is dropped before a
`\`. Substitution happens once; `%%` stays an escape; REG_EXPAND_SZ
environment references stay unexpanded. The paths are the Win32 view CiukiOS
gives drivers and Win32 programs (kernel32 `GetWindowsDirectory`/
`GetSystemDirectory`, Windows 98 SE answers):

| DIRID | Value |
| --- | --- |
| 10 | `C:\WINDOWS` |
| 11 | `C:\WINDOWS\SYSTEM` (Windows 98's system directory) |
| 12 | `C:\WINDOWS\SYSTEM32\DRIVERS` (Round 10 decision 2) |
| 17, 18, 20 | `C:\WINDOWS\INF`, `\HELP`, `\FONTS` |
| -1, 65535 | empty (absolute path) |
| 24, 30 | `C:\` (applications, boot drive root; as SetupAPI) |
| 1 | `C:\System\drivers\<package>` (see below) |

DIRID 1 is "the directory from which the INF file was installed". CiukiOS's
SYSTEM transaction processes the staged INF from the installed package
directory, which keeps the INF and every file it copied, and the trusted
reparse must produce the same values, so DIRID 1 names that directory (the
package name is fixed before any string is expanded). Recording the
original media folder instead would need a new manifest field (a decision
in the report). Any other number stays literal: CiukiOS maps no folder for
it and no pack INF uses one. `ServiceBinary` keeps its literal `%12%\` form
for the service policy. Pack demand (read-only scan of the 89 Class=Net
INFs): NVIDIA `nvenetxp.inf` `HKR, Uninstall, INFSrcDir, 0, %01%`, now
`C:\System\drivers\nvenetxp-<bus>-<slot>-<function>`. Host coverage:
`inf_operations_test.c` `dirids()`.

### Windows 98 signature and model selection

* **`$Windows 95$` signature.** Linksys `WMP54GSa.inf` and Broadcom
  `bcmwl5a.inf` carry `Signature = "$Windows 95$" ; Combined Win9x/Win2k
  inf`. SetupAPI opens it as a Windows 4 INF (Wine 10.0 `parser.c`
  `SetupOpenInfFileW` accepts `$Chicago$`, `$Windows NT$` and `$Windows 95$`);
  the current [INF Version
  Section](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-version-section)
  lists only `$Windows NT$` and `$Chicago$` (a decision in the report). Their
  NT install sections now preview: `bcmwl5a.inf` (A0100, 14E4:4320, 164
  values; A0200, 14E4:4301 SUBSYS 12F3103C, 98 values) and `WMP54GSa.inf`
  (14E4:4318 SUBSYS 00421737, 149 values).
* **Windows 98 install selection.** A Windows 4 INF (`$Chicago$`/`$Windows
  95$`) whose matching model and install section have no NT variant is
  installed as Windows 98 installs it: the undecorated install section
  (Resource Kit appendix C: [Version] `Signature="$Chicago$"`,
  [Manufacturer], [Install] without platform extensions), whose AddReg sets
  the adapter's driver key `HKR,,DevLoader,,*ndis` and
  `HKR,,DeviceVxDs,,<miniport>` (Realtek `Netrtlx.inf` `[rtl8139.id.reg]`).
  The miniport named by DeviceVxDs must be a package file; a PE `.sys`
  (Windows 98's NDIS 3.1-5 miniport format, shared with NT: Realtek
  `Rtnic.sys` for 98/ME is a native-subsystem PE importing NDIS.SYS,
  ntoskrnl.exe and HAL.dll) becomes the package's miniport and service name
  and runs in the same isolated host; an LE VxD (`.vxd`/`.386`) refuses
  ("Windows 98 VxD (LE) miniports are not supported yet."). NT selection
  keeps priority whenever the INF has an NT install for the device;
  `$Windows NT$` INFs never take this path. Host coverage:
  `inf_operations_test.c` `win9x()`.

Read-only census after these changes (`build/codex/ndis-r16-census.log`):
68 of the pack's 89 Class=Net INFs preview (65 in Round 15). Every pack INF
with `DevLoader=*ndis` and a PCI model also has an NT install for it, except
Realtek `Netrtlx.inf` on its 98/ME-only media, whose NT install names
`Rtnicxp.sys`, absent from that folder (Windows XP fails the same way;
Windows 98 would use `[RTL8139.ndi]` and `Rtnic.sys`); a fallback to the
Windows 98 install when the NT install's files are missing is a decision in
the report.

## Round 17: DIRID 1, Windows 98 install preference, every DIRID, no file bound, CardBus

Lead decisions of 2026-11-29 01:09 (directive `fx-ndis`, "Round 17").

### Decision 1: DIRID 1 is the source media folder

Microsoft [Using Dirids](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/using-dirids)
defines DIRID 01 as "SourceDrive:\pathname (the directory from which the INF
file was installed)"; the Windows 98 Resource Kit appendix C (`wrkappc_6.htm`,
"LDID Information") calls LDID 1 `LDID_SRCPATH`, the source directory "that
contains the INF and other binary files". The v9 manifest header gains
`char media[260]` (MAX_PATH), the Win32 path of the folder the INF was
previewed from, ANSI in the manifest's code page, NUL padded
(`ndp_media_valid`: empty or `X:\...` without control characters, zero after
the terminator). v9 was never released (no image, `main` or `wt/staging`
carried it), so the header grows in place: `NDP_V9_HEADER_BYTES` is 14,212.
Records converted from v1-v8 have an empty media field (`ndp_manifest_valid`
requires it). `dp_preview` names the folder with `dp_win32_path` (moved from
the co-installer unit to `driver_pack.c`): `/mnt/<letter>/...` is that drive,
as the native namespace mounts every drive but C: (`posixpath.c`), any other
native path is below C:. A folder the system code page cannot name records no
media; an INF that then uses `%1%` is refused with the DIRID named. The
trusted staged reparse (`dp_verify_staged`) parses with the recorded media,
so the value is part of the one canonical manifest image. Public entry
point: `dp_parse_media` (`dp_parse_language` passes no media).

### Decision 3: a Windows 4 INF installs as Windows 98 installs it

Windows 98's Setup reads the first field of a [Manufacturer] entry (the
undecorated model section) and the install section its model row names, with
no platform extension (Resource Kit appendix C; Microsoft
[Creating INF Files for Multiple Platforms and Operating Systems](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/creating-inf-files-for-multiple-platforms-and-operating-systems):
the `.nt` extensions are Windows 2000-and-later). `select_model` now does
that first for every `$Chicago$`/`$Windows 95$` INF (`win98`), whatever NT
sections it also has. The NT selection (`DP_PARSE_NT_ONLY`) is used when:

* the Windows 98 selection fails (no undecorated model or install for the
  device, no `DevLoader=*ndis`, an LE VxD miniport, ...); the reason of a
  failed NT retry with no NT install at all is the Windows 98 one;
* or one of its files is not on the media (`dp_preview`), as when a
  combined INF sits in a folder holding only the NT binaries. The staged
  reparse makes the same choice from the staged file set: a Windows 98
  selection whose files are not all staged was not the preview's.

Windows 9x network INFs often write `DevLoader`/`DeviceVxDs` in the section
the adapter key's `Ndi\Install` default value names (`HKR,Ndi\Install,,,
"section"`; 30 of the pack's Windows 4 network INFs): the Windows 95 DDK
[Network INF Files](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S2405.HTM)
says NETDI executes that Install section when the Network control panel or
Setup saves the changes. `ndi_install` walks it into the adapter key before
the miniport is read.

Pack results (`build/codex/ndis-r17-census-installs.log`, read-only):
Realtek `Netrtlx.inf` on its 98/ME media installs `RTL8139.ndi` with
`Rtnic.sys` (it was refused in Round 16); Cisco `netX500.inf`/`netA504.inf`,
Broadcom `bcmwl5.inf`/`bcmwl5a.inf`, Linksys `WMP54GSa.inf`, 3Com
`W9XEL90X.INF`, `NET100VT.INF` and Atheros `UIU/net5211.inf` take their
Windows 98 installs; 3Com `W9X90XBC.INF` (its `El90xBC3.sys` is not in the
folder) and Atheros `NET5211.INF` fall back to NT. 69 of the 89 Class=Net
INFs preview (68 in Round 16). `tests/host/ndis/pack_selection_test.c`
previews four of them from the owner's pack, stages their verified files and
passes the trusted reparse (skipped when the pack is absent).

### Decision 4: every Windows 98 and shell-folder DIRID

`%dirid%` in string fields (`dirid_win32`) maps every Windows 98 LDID and
NT/shell DIRID that has a CiukiOS equivalent to the Win32 spelling programs
see (compatibility spellings, `docs/design/native-layout-contract.md`):

| DIRID | Windows meaning | CiukiOS |
| --- | --- | --- |
| 1 | LDID_SRCPATH | the recorded media folder |
| 0, -1, 65535 | null, absolute path | empty |
| 10, 25, 36 | LDID_WIN, NT shared, LDID_MOUSE ("same as LDID_WIN") | `C:\WINDOWS` |
| 11, 50 | LDID_SYS, NT system (Windows 4) | `C:\WINDOWS\SYSTEM` |
| 12 | drivers (lead decision, round 10) | `C:\WINDOWS\SYSTEM32\DRIVERS` |
| 13 | LDID_CMD | `C:\WINDOWS\COMMAND` |
| 17, 18, 20 | INF, HELP, FONTS | `C:\WINDOWS\INF`, `\HELP`, `\FONTS` |
| 51 | spool | `C:\WINDOWS\SPOOL` |
| 24, 26, 28, 30, 31, 54 | LDID_APPS, LDID_WINBOOT, LDID_HOST_WINBOOT, LDID_BOOT, LDID_BOOT_HOST, NT loader | `C:\` (CiukiOS has no compressed volume: host = boot drive) |
| 16384+CSIDL | shell folders (Wine `MIN_CSIDL_DIRID`..`MAX_CSIDL_DIRID`) | SHGetFolderPath's machine folder (`sdk/private/csidl_folders.h`, now shared with `sdk/win32/shell/folders.c`) |

Refused, with "The INF uses directory ID N, which has no CiukiOS folder."
(no equivalent): 2-5 (Setup's temporary, uninstall, backup and scratch
folders, which exist only while Windows 98 Setup runs), 14 LDID_CPL, 15
LDID_PRINT, 16 LDID_MAIL, 21 LDID_VIEWERS, 22 LDID_VMM32, 23 LDID_COLOR, 27
LDID_MACHINE, 32-35 (the previous Windows/DOS/network installation, defined
only during an upgrade), 52 (spool drivers), 53 (user profile: the SYSTEM
installer has none), 55 (print processors), 66000-66004 (printer DIRIDs), a
CSIDL without a machine folder (virtual folders, `CSIDL_PROFILE`) and every
other number. A `[Strings]` key of the same name still wins (SetupAPI
order); numbers beyond nine digits and non-decimal keys stay literal text.

DestinationDirs: the destination folders the SYSTEM transaction writes stay
below the Windows compatibility folder (`ndp_dirid_folder`), now also 25, 36
(`C:\WINDOWS`), 50 (`SYSTEM`), 16404 (FONTS), 16420 (WINDOWS) and 16421
(SYSTEM). `COMMAND` and `SPOOL` are views onto other machine folders
(native-layout table, folders 46/84 and 69), and the drive root, Program
Files and the shared folders lie outside the Windows folder: a CopyFiles
destination there refuses with "The INF copies files to directory ID N,
outside the Windows folder driver packages install into." No pack INF
copies files there (pack DestinationDirs: 11, 12, 10, 17 and 26, the last
only in 3Com's NDIS2/ODI sections that no selection reaches).

Needs: a needed section's own refusal is now reported (it was replaced by
"Unresolved or cyclic Include/Needs dependency.").

### Decision 5: no fixed bound for any package file

`ndp_file_limit` returns the FAT32 32-bit size for every file
(`NDP_FILE_LIMIT` = `NDP_INF_LIMIT`); preview hashing, staging, the trusted
reparse and the SYSTEM store's `copy_in` stream every file, so only an INF
is held in memory (and fails cleanly when memory runs out). SetupAPI and
SetupX copy files of any size (INF CopyFiles names no limit). The
`ciuki_pack_stream_init_alloc` default (`CIUKI_PACK_FILE_LIMIT`) stays for
other callers. Host test: a 6 MiB data file previews, installs, passes the
staged reparse and uninstalls (`package_test.c`).

### PC Card and CardBus enumeration

CardBus: a CardBus card's functions are PCI functions on the CardBus bus of
its PCI-to-CardBus bridge (Resource Kit chapters 24 and 30: CardBus "brings
... the benefits of the PCI bus to the PC Card format"). `pci_scan` now
descends, beside PCI-PCI bridges, every bridge of header type 2 and class
06/07 whose CardBus bus number firmware has set (Linux
`include/uapi/linux/pci_regs.h`: `PCI_CB_PRIMARY_BUS` 0x18,
`PCI_CB_CARD_BUS` 0x19, `PCI_CB_SUBORDINATE_BUS` 0x1a), reads the bridge's
own subsystem IDs (0x40) and interrupt line, and gives the card's
interrupting functions the bridge's line: the card's CINT# reaches the host
through the bridge, so `pci_irq_routed` qualifies a CardBus function by the
bridge's route. The functions then reach the unchanged INF ranking
(`PCI\VEN_&DEV_&SUBSYS_&REV_`), install and NDIS host paths. Host tests:
`tests/host/registry_cardbus_test.c` (two sockets, one with firmware bus
numbers and a two-function card, one unset and never scanned) and a CardBus
case in `tests/host/pci_irq_test.c`.

Not done here, and why: a socket firmware left unpowered or without bus
numbers needs the CardBus socket services Windows 98's CBSS/PCI bus driver
provide (socket power by the CardBus socket registers, reset through bridge
control bit 6, bus-number assignment and memory/I/O windows 1Ch-38h); 16-bit
PC Cards need a Card Services layer (ExCA registers, CIS tuples,
`PCMCIA\` hardware IDs). CiukiOS has neither (no socket layer exists in
`src/kernel`), QEMU has no CardBus bridge model, and the upstream Linux
yenta/cardbus sources could not be fetched for this round; both are
remaining items with the interface in the lane report.

## Round 18: the Windows 98 "Insert Disk" prompt, files outside the Windows folder

Lead decisions of 2026-11-29 02:02 (directive fx-ndis, round 18).

### Decision 1: Insert Disk before the NT fallback

Windows 98 Setup asks for the disk when a file of the selected install is
not on the media: the prompt names the disk by its `[SourceDisksNames]`
description (Resource Kit appendix C, `wrkappc_6.htm`: `disk-ordinal=
"disk-description",disk-label,...`) and the file, and offers a "Copy files
from" location the user may change or browse to. SetupAPI's
SetupPromptForDisk is the same dialog (Wine 10.0
`dlls/setupapi/dialog.c`: the text names FileSought and DiskName, the path
box is pre-filled with PathToSource, Browse strips the file name, OK returns
DPROMPT_SUCCESS with the typed path, Cancel DPROMPT_CANCEL), and the file
queue retries until the file is found or the user cancels: an absent file
(ERROR_FILE_NOT_FOUND/ERROR_PATH_NOT_FOUND) sends SPFILENOTIFY_NEEDMEDIA
again, and FILEOP_NEWPATH makes the returned folder the disk's root for its
later files (Wine 10.0 `dlls/setupapi/queue.c` SetupCommitFileQueueW,
`op->media->root`).

CiukiOS (`apps/control/driver_pack_io.c` `dp_preview_media`):

* The Windows 98 install of a Windows 4 INF is selected first (round 17).
  When one of its files is on neither the INF's folder nor a declared
  cabinet, the preview returns `DP_NEED_MEDIA` with the file, its disk's
  description (`dp_plan.disk[]`, recorded by the parser from
  `[SourceDisksNames]`) and the folder looked in.
* Device Manager shows "Insert Disk" (`driver_pack_ui.c` `insert_disk`):
  "Please insert the disk labeled '...', and then click OK. The Windows 98
  file '...' is needed." with the "Copy files from:" location. OK previews
  again reading the missing files from that location (their declared path
  below it, then their name); a location without them asks again ("The
  file '...' on ... cannot be found in that location."), as the queue's
  retry does.
* Cancel installs the INF's NT driver, the round 17 fallback (lead
  decision 1: it adds hardware Windows 98 would not run). Without an NT
  install, Cancel refuses with the missing file. The prompt text says so.
* Sources from two folders: every plan source is relative to the deepest
  folder the INF folder and the given location share (`dp_plan.root`), and
  the installation reads from it, so the SYSTEM transaction, the broker
  upload and the co-installer extraction keep one root and relative
  sources (no wire change). A source path the strict source names cannot
  carry (a folder with a space) refuses with "copy them into one folder".
* A Windows 98 selection that fails for another reason (an LE VxD miniport,
  no `DevLoader=*ndis`) uses the NT install directly: no file is missing,
  so Windows 98 itself would not prompt (it would load the VxD, which the
  NDIS host cannot yet).
* `dp_preview` (non-interactive callers, the trusted staged reparse) keeps
  round 17's behaviour (`DP_MEDIA_CANCELLED`). The staged reparse selects
  the Windows 98 install whenever its files were staged, so a package whose
  Windows 98 files came from the prompted location verifies as Windows 98.

Host tests: `tests/host/ndis/package_test.c` `insert_disk_cases` (11 cases:
prompt facts, an absent location, a location without the file, a relative
location, the Windows 98 install from the given location with every source
read from the common folder and the staged reparse, the INF selected from
its own folder, a location with a space, Cancel to the NT install,
`dp_preview`, no NT install), `tests/host/desktop/device_manager_test.c`
(the prompt, the retry text, the install reading from the preview's root,
Cancel to the NT driver, a fresh prompt for the next selection).

### Decision 3: CopyFiles and DelFiles outside the Windows folder

SetupAPI and SetupX copy to every DIRID (Microsoft "Using Dirids";
"INF DestinationDirs Section"); round 17 refused the DIRIDs whose CiukiOS
folder is outside the Windows folder because the SYSTEM transaction's
records were paths below it. Now:

* One table (`package.h` `ndp_dirid_win32`) gives every Windows 98 and
  shell-folder DIRID its Win32 folder, shared by the importer's string
  substitution and the destination files (it was `driver_pack.c`
  `dirid_win32`). `ndp_dirid_folder` is the folder below the system
  volume's root ("WINDOWS\SYSTEM", "Program Files", "" for 24/26/28/30/31/54);
  every DIRID with a CiukiOS folder is a destination, including 13
  (`C:\WINDOWS\COMMAND`, decision 4), 51 (SPOOL), the drive root and the
  machine shell folders (16422 Program Files, 16427 Common Files, the
  common Start Menu/Desktop/AppData folders).
* DIRID -1 (an absolute path) is accepted on the system volume: `-1,C:\...`
  is stored as `NDP_DIRID_ABSOLUTE` with the path below the root as its
  subdirectory; another drive refuses ("The INF copies files to drive D:,
  outside the system volume driver packages install into."), because every
  original the transaction keeps moves by rename on one volume (round 12
  decision 3).
* DIRID 1 (the media) as a destination refuses ("...directory ID 1, the
  installation media."); 0, 65535 and DIRIDs without a folder refuse as in
  round 17.
* Manifest validation compares destination targets by path, not DIRID, so
  `%10%\x` and `%24%\WINDOWS\x` are one target.
* The SYSTEM transaction (`sysvc_drivers.c`) records a target as its Win32
  path below the volume root ("WINDOWS/SYSTEM/x.sys", "Program Files/
  Vendor/x.exe", "x.ini") and opens it through the volume's logical
  namespace, as a Win32 program opens it, so a compatibility view resolves
  it the same way (folder ID 77 is no longer the record's base). Owned,
  plan and restart records are version 3 (`PACK_REL` 260: MAX_PATH less
  "C:\"); version 2 records were never on an image (round 13 decision 3)
  and are not read. Backups, restart replacement, rollback, recovery and
  removal are unchanged. The driver store itself (either spelling of its
  folder) is never a target (`-EACCES`), so no INF rewrites another
  package's records through DIRID 24 or -1; SYSTEM still writes only where
  the installing administrator's own open could.

Host tests: `tests/host/security/system_services_test.c`
`test_driver_pack_round18` (31 cases: a Program Files copy replacing an
original, a drive-root copy, a DIRID -1 deletion in a long-named root
folder; update, removal, 11 install and 10 removal cuts, interrupted
rollback, restart replacement of an in-use Program Files file, a foreign
change kept, four store-target refusals), `setup_files_test.c` (the leaf of
every new DIRID), `inf_operations_test.c` (24 DestinationDirs forms and the
by-path duplicate check), `package_test.c` (13 accepted, 14 refused).

## Round 19: DIRID 1 and other volumes as destinations, long source folders

Lead decisions of 2026-11-29 (follow Windows; nothing refused that Windows
allows).

### Decision 1: DIRID 1 as a destination

SetupAPI and SetupX resolve DIRID 1 to the directory the INF was installed
from and copy to it like any other DIRID (Microsoft "Using Dirids": 01,
"SourceDrive:\pathname (the directory from which the INF file was
installed)"). The parser accepts it when the v9 `media` field holds the
folder's Windows name (round 17); without one it refuses ("The INF copies
files to directory ID 1, but its folder has no Windows name."). The path
is `ndp_destination_win32` (package.c): the media folder, the
subdirectory and the name. On the system volume the SYSTEM transaction
records and renames as round 18; on another volume decision 2 applies; on a
read-only CD the copy fails and the transaction rolls back.

### Decision 2: DIRID -1 on other volumes

`-1,D:\Tools` is stored as subdirectory `D:\Tools` (the C: form keeps the
round 18 relative spelling, one canonical image; `ndp_drive_form`). The
SYSTEM record path of a target on another volume is `X:/...` (FAT names
never hold `:`, so no system-volume path has that form; records stay
version 3, no earlier record was ever on an image). Same-volume transfers
keep the round 12 renames. A transfer between the store (system volume) and
another volume is an exact copy (`file_copy`: size and SHA-256 checked,
exclusive create) and, for a move, the source is removed only after the copy
is committed: keeping a replaced target (aside rename beside it, copy into
the store, aside removed), restoring a previous original (copy; the
`.remove` source stays until COMMIT), recovery's restore (store copy beside
the target, renamed over it, store copy removed last), and the restart
keep (target copied into the owner's `oNN.ndp`, an incomplete copy from an
interrupted boot written again). Recovery trusts an aside copy on another
volume only when its size and hash match the step's before-image while the
store still holds the bytes, so an interrupted restore cannot leave a torn
file. Every barrier flushes the other volumes the plan touches as well as
the store's.

### Decision 3: an LE VxD without a prompt

Confirmed (no VxD loader yet). No change.

### Decision 4: prompted folders with spaces or non-ASCII names

Package source paths (the plan's sources, the broker/SYSTEM request's
source names, `[SourceDisksNames]` directories and SourceDisksFiles
subdirectories) accept Windows long-name components: `ndp_source_relative`
(package.c), the long-name rule of round 12 with no leading separator, so
`.` and `..` never form a component and a source never leaves the root.
The strict 8.3-style names remain for the package's internal file names. A
relative source longer than the request's 192-byte field still refuses
("copy them into one folder").

Host evidence: `package_test.c` Insert Disk cases (a folder with a space,
a UTF-8 accented folder, a 3x61-byte path refused); `inf_operations_test.c`
DestinationDirs forms (`-1,D:\Tools`, `-1,e:`, a long-name D: folder,
`1`, `1,Sub Dir` accepted; `-1,D:\..\x` and `-1,D:Tools` refused), DIRID 1
without media refused, resolved paths, the C: drive form invalid,
media removed invalid; `system_services_test.c` `test_driver_pack_round19`
(files runner): DIRID -1 and DIRID 1 on D: with originals copied into the
store, update, removal, 11 install and 10 removal cuts with double recovery,
an interrupted rollback, 16 interrupted renames across install, removal and
rollback, restart replacement of an in-use D: target, a foreign change
kept, DIRID 1 on C:, and no `~nd` file left beside any D: target.

## Round 21: the driver's written configuration in the package directory

Lead decision 1 of 2026-11-29 12:03: the values a miniport writes with
`NdisWriteConfiguration` persist across reboots, as Windows keeps them in
the adapter's registry key, in a sealed per-package record of the SYSTEM
store. An installed package directory may therefore hold two more files the
manifest does not list: `config.ndp` (the record, `src/kernel/ndis/
config_store.h`: the written values, a sequence number, the manifest's
seal and a SHA-256 digest) and, after an interrupted write, `config.tmp`.
`sysvc_pack_config_store` writes them under the store lock and refuses
during an install/update/removal transaction (`-EBUSY`, the NDIS worker
retries) or when the seal names no installed package (`-ESTALE`);
`sysvc_pack_config_load` returns the valid record with the higher sequence.
Removal (`cleanup`) deletes both before the directory, so a removed
package's values go with it as Windows deletes the instance key. An update
installs a new package directory: the old record is removed with the old
package and the updated driver starts from its INF's values (Windows keeps
the instance key across a driver update; recorded as a difference in the
lane report). Host evidence: `tests/host/security/system_services_test.c`
`test_driver_pack_round21` (durable replacement, cuts after the write,
after and inside the replacement, torn temporary, other seal or package,
transaction busy, removal).

## Round 22: written configuration kept across a driver update

Lead decision 4 of 2026-11-29 12:50 (directive fx-ndis, "Round 22"): a
driver update carries the written configuration to the new package, as
Windows keeps the adapter's instance key, and with it the values
`NdisWriteConfiguration` stored there, when the device's driver is updated.
This replaces the round 21 behaviour (the record was removed with the old
package).

`stage_build` (`src/kernel/fs/sysvc_drivers.c`, both install paths: the
direct SYSTEM transaction and the REGISTRY-participant snapshot) calls
`config_carry` after the staged package is verified and before the
`stage-verified` barrier:

* the previous package's newest valid record (`config_select`: the valid
  record with the higher sequence of `config.ndp` and `config.tmp`, the
  same selection `sysvc_pack_config_load` makes) is read into a buffer
  sized to the larger file (at most `NDIS_CONFIG_RECORD_MAX`);
* `ndis_config_reseal` (`src/kernel/ndis/config_store.c`) validates it
  whole under the previous manifest's seal and binds it to the new one
  (header seal and SHA-256 rewritten; sequence and entries byte for byte);
* it is staged as the new package's `config.ndp`, so it is published,
  rolled back and recovered with the rest of the staged package: a cut
  before COMMIT leaves the previous package with its own record, a cut
  after leaves the new package with the carried record; the previous
  package's files (its record included) go with its `.remove` folder only
  after COMMIT.

No valid record (none written, or only a torn one) carries nothing and does
not block the update. A store that cannot be read fails the update ("Install
failed and was rolled back"), so values that could not be read are never
silently dropped. The update already requires the adapter disabled, so no
driver host writes during it. Same-name and renamed updates are handled
alike; reinstalling the same package (same seal) keeps its record.

Host evidence (`tests/host/security/system_services_test.c`
`test_driver_pack_round22`, files runner): 27 cases: the ten install cuts
(`stage-verified` to `journal-cleared`) of a same-name and of a renamed
update, each with double recovery, plus the completed updates (the record
read back under the installed package's seal with its sequence; no
`.stage`/`.remove` leftovers), no record, a newer valid `config.tmp`
carried, an invalid record not carried, the same seal, and the reseal
refusals (wrong previous seal or a corrupted record change nothing).

## Round 26: WDM bus packages and the child device's NDIS package

Lead decision 3 of 2026-11-29 17:01.

The record's kind is `tail.kind`, carved from the v9 tail header's
reserved bytes. It is zero in every earlier and every converted record, and
the validator refuses any other value for converted records.

| Kind | INF | Device | hardware_id |
| --- | --- | --- | --- |
| `NDP_KIND_MINIPORT` (0) | Net class | the wired Ethernet PCI function | its PCI ID |
| `NDP_KIND_BUS` (1) | System class, or an INF-defined setup class (`[ClassInstall32]`); NT install only | the PCI function, any class | its PCI ID |
| `NDP_KIND_CHILD` (2) | Net class | the PCI function the bus package is on | the child's ID the INF matched (`ndp_child_id`: `<enumerator>\<device>`) |

* NVIDIA's `nvnetbus.inf` declares its own class, "NVIDIA Network Bus
  Enumerator" with ClassGuid {1a3e09be-1e45-494b-9174-d7385b45bbf5}, through
  `[ClassInstall32]`; it is not System.
* NVIDIA's MCP2A/CK8 networking functions report PCI class 06/80 (other
  bridge). The kernel's admission therefore binds bus and child packages by
  their INF IDs whatever the class.
* `dp_parse_child_media(plan, inf, device, hardware, compatible, ...)` takes
  the child's ID lists (multi-sz, as IRP_MN_QUERY_ID returned them). It
  ranks the models by Microsoft's identifier score:
  - device hardware ID = INF hardware ID: 0x0000+j;
  - device hardware ID = INF compatible ID: 0x1000+j;
  - device compatible ID = INF hardware ID: 0x2000+j;
  - device compatible ID = INF compatible ID: 0x3000+j+k·0x100.
* A child package's INF may declare NCF_VIRTUAL (0x1) or NCF_PHYSICAL
  (0x4), with or without NCF_HAS_UI, and any INTERFACE_TYPE bus type. NVIDIA's
  `nvenetfd.inf` installs NCF_VIRTUAL|NCF_HAS_UI with BusType 1. A miniport
  package keeps the physical-PCI rule.
* `dp_verify_staged` reparses a child package against its matching ID.

Kernel side:

* `ndis_package_find_kind` returns one package of a kind for a function.
* At start (`installed.c` `lookup`):
  - a miniport package on an Ethernet function, or
  - a bus package together with the child package on the same function.

  Both kinds on one function are contradictory, and neither starts. A bus
  package without a child package is logged and not started; see the
  report's "Remaining" for the child-device interface the installer needs.

Owner pack check (ignored input, read only):

* `UIU/nvnetbus.inf` parses as a bus package: service nvnetbus, PCI
  `VEN_10DE&DEV_00DF`, install `nvnetBus_Device.NT`, its two co-installers.
  It needs its media folder, because `%1%` is used.
* `UIU/nvenetfd.inf` parses as a child package for
  `{1a3e09be-…}\NVNET_DEV00DF`: install `NVENET_XP.NDI.NT`, service
  NVENETFD, binary NVENETFD.sys copied from `nvefdxp.sys`.

## Round 27: the INF's setup class, ClassInstall32, one package per devnode

Lead decisions of 2026-11-29 17:50. Sources: Microsoft "INF ClassInstall32 Section" and "INF Version
Section" (windows-driver-docs); Wine 10.0 `dlls/setupapi/devinst.c` CreateClassKey and SetupDiInstallClassW
(copies in `build/codex/r27/`).

**Manifest v10 (decision 5).** The header grows by `class_name[32]` (MAX_CLASS_NAME_LEN) and `class_guid[40]`
(the canonical upper-case registry text) after `media`; NDP_V10_HEADER_BYTES 14,284. A miniport or child
package records Net {4D36E972-E325-11CE-BFC1-08002BE10318} (a Net INF naming another ClassGuid is no Net
package; a Windows 95-style INF without ClassGuid gets Net's, as SetupDiClassGuidsFromName finds it); a bus
package records its INF's class (nvnetbus.inf: "NVIDIA Network Bus Enumerator",
{1A3E09BE-1E45-494B-9174-D7385B45BBF5}; a System INF without ClassGuid: System's GUID). Migration: a v9 file
(the v10 header without the class fields) converts deterministically when read, as v1-v8 files do: origin 9
(its length, seal and registry.ndp hash), its kind, media and tail kept, Net for a miniport or child record
and no class for a v9 bus record (v9 did not keep it); v1-v8 records convert to Net. Only a converted v9 bus
record may lack a class; new installations require v10. The co-installer capture writes the device's
Class/ClassGUID, class key and driver key from the recorded class.

**ClassInstall32 (decision 1).** As SetupDiInstallClass: the class key
HKLM\System\CurrentControlSet\Control\Class\{ClassGUID} with "Class" = the INF's class name, then the
section's DelReg and AddReg (deletions first) with HKR naming that key; ".NTx86", then ".NT", then the
undecorated section. The effects carry NDP_REG_CLASS_INSTALL (v10 only; SET, DELETE, TREE, KEY). "The system
processes a ClassInstall32 section only if a class is not already installed": the REGISTRY participant
(`rb_ndp_prepare`) applies them only when the class key is absent (`ndp_reg_class_installed`), as unowned
changes: never in the ledger, rolled back with a failed install, kept when the device's package is removed
(Windows keeps an installed class). Other directives of the section (CopyFiles, BitReg, UpdateInis, ...) are
refused by name. The pack's nvnetbus.inf gives four class-installation effects (Class, the class name,
Icon -19, NoInstallClass 1).

**One package per devnode.** The SYSTEM store held one package per PCI function. A child package belongs to
the child devnode: `find_package` selects the function's slot (a miniport or bus package) or the child's,
so a child package installs and updates beside its bus package; a device's removal request removes the
function's package (a child package's removal from Device Manager remains). User space's device lookups
(`device_package`) return the function's package. The SYSTEM service and `/dev/net`'s qualification query
accept a package for any PCI class with the exact identity (the nForce functions are 06/80); the per-kind
class rule stays with kernel admission.

**Kinds (decisions 2 and 3).** NCF_VIRTUAL (0x81) and BusType 1 for child packages, accepted in round 26, are
confirmed. Device Manager lists the bus function under System devices and each child as its own row; Install
from pack on a child row uses `dp_parse_child_media` through `dp_preview_child_media`.

## Round 28: removing a child package, the rest of ClassInstall32

Lead decisions of 2026-11-29 18:50. Sources: Microsoft "INF ClassInstall32 Section" (windows-driver-docs);
Wine 10.0 `dlls/setupapi/devinst.c` SetupDiInstallClassW (SPINST_COPYINF | SPINST_FILES | SPINST_REGISTRY);
ReactOS 0.4.15 `ntoskrnl/io/pnpmgr/devaction.c` (copies in `build/codex/r27/`).

**Removing a child package (decision 1).** A removal request names the devnode, as Windows uninstalls one
devnode's driver: `struct ndp_removal` (package.h) is the PCI function's `struct ndp_device` followed by the
installed package's 4-byte kind (36 bytes). The REGISTRY broker (`store_prepare`) accepts exactly that size
and a known kind; the call-99 NDS_OPEN with NDS_REMOVE carries it; `sysvc_pack_snapshot_open` selects the
child's slot for NDP_KIND_CHILD and the function's otherwise, and refuses (ENOENT) an installed package of
another kind. The round-27 32-byte form is refused. Device Manager enables Remove on a child row whose package
is bound (CIUKI_BUS_CHILD_DRIVER). Before the transaction it stops the child as Windows removes a running
child's stack: the function's Disable (CIUKI_DRIVER_UNBIND_DEVICE: MiniportHalt, the bus left running), then
a bounded, cancellable wait (10 s) until `/dev/net` reports the host replaceable; a child with a problem
(NDIS_ACT_BUS) is replaceable as it is. After the commit the rescan (`child_removed`) stops that host in order
and starts it again with the bus alone, whose child Device Manager then shows without a driver (code 28). The
kernel's direct removal call (CIUKI_DRIVER_PACK_REMOVE, local-only packages) keeps naming the function's
package; a child package always has registry effects, so it is removed through the broker.

**[ClassInstall32] (decision 2).** Besides AddReg/DelReg:

* BitReg, after the additions as in an install section, with HKR the class key: NDP_REG_BITS effects with
  NDP_REG_CLASS_INSTALL (v10). The participant applies them under the same class condition as unowned
  changes, to an existing REG_BINARY byte only (an absent value stays absent, as the owned path does).
* CopyFiles (including `CopyFiles=@file` for DefaultDestDir) and DelFiles: the entries carry
  NDP_DEST_CLASS_INSTALL (0x80000000, v10, outside the COPYFLG_/DELFLG_ sets). Preparation, which decides
  whether the class is installed, passes that decision to the SYSTEM transaction: SEAL carries NDS_CLASS
  (`sdk/private/ndis_store.h`, 32) when the class key is absent. `pack_files_prepare` then plans the class's
  copies and deletions as unowned steps (KEEP_JOURNAL, no ownership record): rolled back with an interrupted
  install, never undone by the package's removal or update, as Windows keeps an installed class. Without
  NDS_CLASS they are skipped, as Windows ignores the section for an installed class. A target another
  package owns is left to it; a class entry never takes over a previous package's owned target.
* RenFiles, UpdateInis, UpdateIniFields and Ini2Reg stay refused by name: no install section of the importer
  applies them yet (they need a rename step and INI-file effects in the transaction; "Remaining"). Superseded by
  round 30 below: all four are applied.

## Round 30: RenFiles and the INI directives; components installed without a device

Lead decisions of 2026-11-29 19:36 (round 29, decision 2) and 20:12 (round 30, decision 4). Sources: Microsoft
"INF RenFiles Directive", "INF UpdateInis Directive", "INF UpdateIniFields Directive", "INF Ini2Reg Directive",
"INF AddService Directive" (Description), "Specifying Binding Interfaces", "Adding Service-Related Values to the
Ndi Key", "Installing an Intermediate Driver", "Notify Objects for Network Components" (copies in the lane's
`build/codex/r30/msdocs/` and `msdocs2/`); Wine 10.0 `dlls/setupapi/install.c` (SetupInstallFromInfSectionW's
order: files, INI changes, Ini2Reg before the registry) and `queue.c` (SetupCommitFileQueueW: deletions, renames,
copies; the default queue callback skips a failed rename, SPFILENOTIFY_RENAMEERROR → FILEOP_SKIP); the Windows 98
Resource Kit, appendix C ([Rename Files], [Update INI], [Update IniFields], [Ini2Reg]); Intel's ANSP2KXP.INF and
ANSM2KXP.INF in the owner's pack (read only).

**Setup records (manifest v11).** RenFiles, UpdateInis and UpdateIniFields entries of every install section and
of `[ClassInstall32]` become `struct ndp_setup` records after the effect pool (`ndp_tail.setup_count`,
`setup_pool`; zero in every earlier record, so a v10 file converts in place): the kind (RENAME, INI, INI_FIELDS),
the directive's flags (plus NDP_DEST_CLASS_INSTALL for a class entry), the target as DelFiles resolves one
(DIRID, subdirectory, name) and the entry's text fields (the old name; or section, old entry, new entry; or
section, profile, old field, new field), each at most 4,096 characters (Microsoft "General Syntax Rules for INF
Files"). The same entry reached twice is one record, as the file queue holds one operation. Ini2Reg has no record:
the importer reads the machine's INI file (`dp_set_ini_reader`; drive C: is the VFS root) and turns each matching
line into a REG_SZ AddReg value (flag bit 1 clear: NOCLOBBER, an existing value kept; set: replaced), and with
flag bit 0 an INI deletion record for the moved line. An absent INI or section moves nothing.

**The transaction (sysvc_drivers.c, setup_files.c).** In SetupAPI's order, after the deletions and copies are
planned: renames, then INI files. A rename writes the new name from a journal copy of the old file's bytes and
deletes the old name, keeping its bytes as the package's original; removal deletes the new name and restores the
old one. A missing old file, an existing new name or an old file in use is skipped, as SetupAPI's default
callback skips a failed rename. An INI file's new bytes are computed on the file as it is: the previous package's
own changes undone first (update or removal), then the next package's applied, written as one journaled WRITE
step with its before-image for rollback. The package owns its change log (`uNN.ndp`), never the whole file:
removal undoes exactly its lines and keeps the user's and other packages' changes (another package's lines are
kept in either removal order). UpdateInis follows Microsoft's flags 0-3 (the asterisk a wild card, omitted
old/new entries) and the Resource Kit ("any previous comments in the line are removed"); where the text says
"that entry", the first matching line in the section is changed. UpdateIniFields splits fields on spaces, tabs
and commas (flag bit 0: an asterisk is a wild card; bit 1: a comma, not a space, separates an added field). A class entry applies only while the class is
being installed (NDS_CLASS), unowned, as round 27's class copies. Tests: `inf_operations_test.c` (round 30
RenFiles/UpdateInis/UpdateIniFields/Ini2Reg parsing), `manifest_versions_test` (v10 → v11 conversion, setup
records round-trip exactly, fifteen corruptions refused), `bus_inf_test.c` (class entries flagged), and the H16
runner (`test_driver_pack_files.py`): 30 cases (install, same-name update, removal, a user's line and a
user-changed line kept, another package's lines kept in either removal order, skipped rename, 11 install and 10
removal cuts with double recovery, interrupted rollback).

**Components without a device (Intel ANS stage (b)).** Windows installs a network protocol or an intermediate
driver's virtual miniport by its component ID (INetCfgClassSetup::Install), not on a detected device.
`dp_parse_component_media(plan, inf, component, ...)` selects the INF model whose first ID is that component
ID (case-insensitive), NT install only:

* a NetTrans INF becomes NDP_KIND_PROTOCOL (class NetTrans, {4D36E975-E325-11CE-BFC1-08002BE10318}); its
  AddService need not carry SPSVCINST_ASSOCSERVICE (ANSP2KXP.INF: `AddService = iANSProtocol, 0, ...`) and its
  `Ndi\Service` must name the service its INF adds;
* a Net INF whose install declares NCF_VIRTUAL and not NCF_PHYSICAL becomes NDP_KIND_VIRTUAL (Microsoft: the
  virtual miniport's INF "must specify NCF_VIRTUAL"); a physical or non-virtual Net component is refused.

Both must declare `Ndi\Interfaces` UpperRange and LowerRange. The record names no device (all zero) and the
component ID as its hardware_id (`ndp_component_id`: printable, no comma, space or backslash, not PCI's); the
package is `<INF stem>-<component ID in lower case>`. Staged verification reparses it by that ID. The AddService
section's `Description` is metadata, as the other service values. The SYSTEM store keys packages by devnode
group: a function's own package, a bus child's, and one group per component kind, matched by component ID
(`find_package_group`), so a protocol and a virtual package coexist beside the adapter's and installing one again
replaces only it; a removal request (`struct ndp_removal`, unchanged) names the component by its kind and the
all-zero device (the registry broker and the kernel both refuse a component kind with a device, or a device
kind without one). The
kernel's device observation answers for the all-zero device as for a root-enumerated devnode: present, no device
evidence, busy while an NDIS host has a protocol loaded (`ndis_installed_components_busy`).

On the owner's pack, `ANSP2KXP.INF` installs as NDP_KIND_PROTOCOL (service iANSProtocol, `ianswxp.sys`,
LowerRange "ndis5,ndisatm") and `ANSM2KXP.INF` as NDP_KIND_VIRTUAL (service iANSMiniport, the same image, the
IntelNic.dll co-installer, UpperRange "ndis5"), read only (`bus_inf_test` with the pack folder).

Not done: no user interface installs a component yet (Windows' Network control panel Add > Protocol / the
notify object's Add of a virtual adapter: stage (c)); the direct removal call (CIUKI_DRIVER_PACK_REMOVE, by
device) cannot name a component.


## Round 31: notify objects, network components from the Network control panel (Intel ANS stage (c))

Lead decisions of 2026-11-29 22:15 (round 31, decision 3: PRONtObj.dll in the co-installer helper, INetCfg
ported from ReactOS netcfgx, the same capture model, the Windows 98-style UI to add network components and
Device Manager rows for virtual adapters). Sources: Microsoft "Notify Objects for Network Components", "About
Notify Objects", "Adding Registry Values for a Notify Object", "Loading the Notify Object DLL and Class
Object", "Creating and Initializing an Instance of a Notify Object", "Defining a Notify Class", "Applying
Component Changes to the Registry", "Intermediate Driver Notify Object", "Changing Bindings for a Component",
"Dynamic Binding in an Intermediate Driver" (MicrosoftDocs/windows-driver-docs, copies in the lane's
`build/codex/r31/msdocs/`); interface layouts, IIDs and HRESULTs from mingw-w64 `netcfgx.idl` and
`netcfgn.idl` (public domain; `build/codex/r31/src/`); ReactOS 0.4.15 `dll/win32/netcfgx` (`netcfg_iface.c`
EnumClientServiceProtocol, `inetcfgcomp_iface.c` INetCfgComponent_fnOpenParamKey and CreateNotificationObject;
`build/codex/r29/reactos/`); Intel's ANSP2KXP.INF / ANSM2KXP.INF and PRONtObj.dll's import and export tables
in the owner's pack (read only).

**The notify object in the package.** A NetTrans component whose INF writes `HKR,Ndi,ClsID` and
`HKR,Ndi,ComponentDll` has a notify object (Net components have none: they use co-installers). The importer
(`driver_pack.c notify_object`) makes the DLL the package's helper with the entry `DllGetClassObject`
(`NDP_NOTIFY_ENTRY`, `ndp_notify_helper`, `ndp_notify_clsid`): no manifest format change, the helper record
and its DIRID 11 copy are the co-installers'. ComponentDll is a bare name or a path in the system directory
(`%11%\name`); a path elsewhere is refused with a clear reason. Microsoft requires the INF to copy the DLL;
Intel's ANSP2KXP.INF leaves it to the PROSet setup program, so a DLL the INF does not copy is taken from the
INF's own folder and copied to DIRID 11, as that program copies it (owner's pack: `Driver/D/PRONtObj.dll`
beside ANSP2KXP.INF; see the report's decision 1).

**The run (ndhelper.exe notify).** Inside the same capture session as co-installers (round 13): Device
Manager (`driver_pack_coinst.c`) writes the component list (`apps/ndhelper/netcfg_list.h`, a tab-separated
text file in the helper's private folder): the protocol (its NetCfg instance GUID, service, Parameters key,
binding ranges), every installed adapter package (its NetCfgInstanceId as its NDIS host names its
`\Device\{GUID}`, devnode, driver key, ranges) and `NDP_VIRTUAL_SLOTS` (8) pre-assigned virtual adapter
slots of the installed virtual packages (`ndp_virtual_slot`: GUID and driver key `Class\{4D36E972-...}\01NN`
from the protocol package). `ndhelper.exe notify TOKEN DLL CLSID LIST` joins the capture, sends
DIF_REGISTER_COINSTALLERS and DIF_INSTALLDEVICE (the class installer's own registry), loads the DLL and
creates the object as CoCreateInstance creates an in-process server (LoadLibrary, DllGetClassObject,
IClassFactory::CreateInstance), and runs `apps/ndhelper/netcfg.c`:

* the network configuration subsystem's objects: INetCfg (already initialized and write-locked for the
  notify object: Initialize answers NETCFG_E_ALREADY_INITIALIZED, Apply/Cancel/Uninitialize NETCFG_E_IN_USE),
  INetCfgLock, INetCfgClass, INetCfgClassSetup, INetCfgComponent, INetCfgComponentBindings,
  INetCfgBindingPath, INetCfgBindingInterface, their enumerators, INetCfgPnpReconfigCallback;
* binding paths by NetCfg's rule (an upper component's LowerRange sharing a name with a lower component's
  UpperRange, "noupper"/"nolower" never; package.c `ndp_ranges_bind`), depth 1;
* OpenParamKey: an adapter's driver key; a protocol's `Services\<service>\Parameters` (ReactOS);
* INetCfgClassSetup::Install takes the next pre-assigned slot of that component ID and writes the values the
  network class installer gives a new adapter's driver key (ComponentId, NetCfgInstanceId, Characteristics,
  DriverDesc); without an installed virtual package of that ID it fails (NETCFG_E_ADAPTER_NOT_FOUND);
  DeInstall removes only what the session installed; SelectAndInstall (a selection dialog) is not offered;
* the sequence: QueryInterface for INetCfgComponentControl (required), Setup, NotifyBinding, NotifyGlobal;
  Initialize(component, INetCfg, TRUE); Install(NSF_POSTSYSINSTALL); for every new binding path of the
  component QueryBindingPath(NCN_ADD|NCN_ENABLE) then NotifyBindingPath (NCN_DISABLE when the query answered
  NETCFG_S_DISABLE_QUERY); SysNotifyComponent / SysQuery/SysNotifyBindingPath to an object that asked for
  them; ApplyRegistryChanges; ApplyPnpChanges(callback). A failed Install or ApplyRegistryChanges calls
  CancelChanges and fails the installation (rolled back). A removal (`unnotify`) runs Initialize(FALSE),
  Removing, NCN_REMOVE for its paths, ApplyRegistryChanges, ApplyPnpChanges, then DIF_REMOVE removes the
  component's key.

**The capture of a protocol package** (`apps/registry/driver_pack_capture.c`). Its HKR is the component's
instance key below its class key, `Control\Class\{4D36E975-...}\0000` with ComponentId, Description and
NetCfgInstanceId (Windows 2000/XP's layout for NetTrans components; ReactOS 0.4.15 reads
`Control\Network\{class}\{instance}`, whose `Ndi\Interfaces` path exceeds the 128-byte key paths of the
package formats). It has no devnode and no CoInstallers32 (the notify object is no co-installer). The view's
net changes below `Services\<service>\Parameters\Adapters\<adapter>` become the protocol package's
`binding/<adapter>` private values (the per-binding key the kernel reads, round 30 decision 1; UpperBindings
names the virtual miniports it starts) and those below a virtual slot's driver key `instance/<GUID>` values
(package.c accepts both as private keys under the v11 rules). Global changes are the package's declared
effects, as co-installers'. `dp_capture_apply` keeps the package's kind (it was reset to 0 by
`ndp_build_finish`, which made a bus package's or a protocol's capture invalid).

**The Network control panel.** Add... opens Windows 98's "Select Network Component Type" (Adapter, Protocol,
Service), then "Install From Disk" ("Copy manufacturer's files from:"); every INF of the folder of that class
offers its models (`dp_component_models`: the NT model rows of the best decoration, description and first
ID); each is previewed (`dp_preview_component`: files hashed from the folder) and installed through the same
SYSTEM transaction and worker as Device Manager's installs (Cancel ends the notify object). Remove lists the
installed protocols and virtual adapters and removes the selected one (removal kind 3 or 4, the all-zero
device; `dp_installed_manifest_kind`; a protocol's notify object runs first, `dp_notify_remove`).
**Device Manager** shows each virtual adapter a protocol's notify object created (its `instance/{GUID}`
record, named by DriverDesc or its virtual package) under Network adapters, "(not bound)" when no adapter's
UpperBindings lists it, with a General page (device type, intermediate driver, component ID, location
Virtual, instance).

Tests: `tests/host/ndis/netcfg_test.c` (object model, a model MUX-style notify object installing a virtual
adapter and disabling the path to it, failures with CancelChanges, removal, every interface a client uses,
the component list and the notify command lines; 10 checks), `coinstall_run_test.c` round 31 (importer:
notify helper, companion DLL, system-directory path, refusals; the component list's identities;
dp_coinstall's notify run and its aborts; dp_notify_remove), `registry_participant_test.c`
`component_capture` (the component key, no CoInstallers32, binding/ and instance/ private values, global
effect, the capture applies), `bus_inf_test.c` (models of an authored INF; on the owner's pack ANSP2KXP.INF's
notify helper PRONtObj.dll at DIRID 11 and the model lists of ANSP2KXP.INF and ANSM2KXP.INF). The Win32 run
of PRONtObj.dll itself (an MFC DLL with property pages) is the lead's runtime step.

## Round 32: a bus child's own children (the devnode tree)

### Sources

* ReactOS 0.4.15 `ntoskrnl/io/pnpmgr/devaction.c` (copy `build/codex/r25/reactos/ntoskrnl_io_pnpmgr_devaction.c`):
  `PiDevNodeStateMachine` (depth-first walk, each devnode advanced as far as it goes before its first child, then
  its siblings, then up; devnodes with a problem skipped), `PiEnumerateDevice` (a PDO without a devnode becomes the
  bus's last child through `PipAllocateDeviceNode`/`PiInsertDevNode`; a PDO that already has one is only marked
  enumerated and its reference dropped; a child no longer reported becomes `DNF_DEVICE_GONE` and
  `DeviceNodeAwaitingQueuedRemoval`), `PiCallDriverAddDevice` (`CM_PROB_FAILED_ADD` and queued removal after a failed
  AddDevice), `PiAttachFilterDriversCallback` (load failures: `CM_PROB_OUT_OF_MEMORY`, `CM_PROB_FAILED_DRIVER_ENTRY`,
  `CM_PROB_DRIVER_FAILED_LOAD`), `IopPrepareDeviceForRemoval` / `IopQueryRemoveChildDevices` /
  `IopSendRemoveChildDevices` / `IopRemoveDevice` (a device's children removed before it), and
  `ntoskrnl/io/pnpmgr/pnpmgr.c` (`IoInvalidateDeviceRelations`: `PNP_DETECTED_FATAL_ERROR` 0xCA, 2 for an object that is
  not a PDO; `PiInitializeDevNode`: 0xCA, 1 for a duplicate instance).
* Microsoft windows-driver-docs (copies in `build/codex/r32/c/`): "Device Tree" (a bus device is configured before
  any of its child devices; no other order may be assumed), "IRP_MN_QUERY_DEVICE_RELATIONS" (BusRelations on a
  started bus device, at enumeration "and at other times while the device is active"; RemovalRelations order
  undefined), "Adding a PnP Device to a Running System" (the PnP manager compares the new BusRelations with the
  recorded children, creates devnodes for new ones and removes vanished ones), "Removing a Device in a Function
  Driver" ("the PnP manager ensures that any function and filter drivers have been removed from the child device …
  before it sends a remove IRP to the parent bus device"), "Understanding When Remove IRPs Are Issued" (a failed START
  is followed by IRP_MN_REMOVE_DEVICE on Windows 2000 and later), "IRP_MN_SURPRISE_REMOVAL" / "Handling an
  IRP_MN_SURPRISE_REMOVAL Request", "IRP_MN_QUERY_REMOVE_DEVICE", "IRP_MN_REMOVE_DEVICE", "PnP Driver's Unload
  Routine" (Unload "can be called at any time after all the driver's devices have been removed").

### Behaviour

* **Bus packages on devnodes.** A WDM bus package (`NDP_KIND_BUS`) whose hardware ID is a devnode's ID
  (`ndp_child_id` form, as a child package's) is that devnode's function driver. `package_kernel.c
  ndis_package_child_buses` lists them for a function (verified and admitted as every installed package; package-name
  order; two naming the same devnode ID contradict each other and neither loads); `ndis_package_find_kind(…,
  NDP_KIND_BUS)` keeps finding only the function's own (PCI-ID) bus package. `installed.c` keeps them with the host
  (`child_bus[]`, at most `NDIS_BUS_CHILD_PACKAGES` = 4, bounded by the host's module table), plans each image and
  its export drivers into the host's modules (`child_bus_plan`, as round 26's bus driver) and registers each with the
  bus host (`ndis_bus_add_driver`: matching ID, image, service, INF name).
* **The walk** (`bus.c`, phase `NDIS_BUS_SUBTREE`), after the function's bus enumerated its children: depth first, a
  devnode before its children, children in report order (`ndis_bus_preorder_next`). A devnode without a problem whose
  IDs a registered bus package matches (best identifier score; a network child package that matches it at least as
  well leaves it to NDIS when better, and makes it contradictory, `CM_PROB_FAILED_INSTALL`, when equal) gets:
  DriverEntry once per driver (`DRIVER_OBJECT` through `ndis_nt_driver_create`, RegistryPath its service key; failure
  `CM_PROB_FAILED_DRIVER_ENTRY` 37, no DRIVER_OBJECT `CM_PROB_OUT_OF_MEMORY` 3), AddDevice on its PDO (failure or none
  `CM_PROB_FAILED_ADD` 31 and the stack's queued removal), FILTER/assignment/START from the function's resources (a
  failed START removes the stack), PiStartDeviceFinal's pass, then BusRelations on its stack: every fresh PDO becomes
  its child (parent link, depth), gets PiInitializeDevNode's queries, and the walk continues into it.
* **Tree records.** `struct ndis_bus_child` gains `parent` (0 below the function's bus, else 1 + the parent's index,
  always lower than the child's), `depth`, `driver`, `added`, `enumerated`; the flat table keeps its indices (devnodes
  are appended) and grows with the reports (round 30). No depth or width bound: a devnode is only made for a fresh PDO,
  so a bus reporting itself, an ancestor or another branch's PDO adds nothing (ReactOS; counted in `foreign`), and an
  FDO or filter reported as a child is a contained fault (`bus-relations-not-pdo`; Windows stops with 0xCA, 2). The
  host's device table (`NDIS_NT_DEVICES` = 64) bounds the tree.
* **Problems stay in their subtree.** A devnode's problem (37, 31, conflict, failed START, post-start state) stops
  only its own subtree; its parent bus and the function's bus keep running (round 27 decision 3 generalized).
* **The network child** may be any devnode of the tree not driven by a bus package and without a problem
  (`ndis_bus_host_poll`: best score, the first in the PnP manager's order on a tie); its AddDevice, START, resources
  and `IoGetDeviceProperty` view work on a grandchild as on a child. The view is refreshed when a re-enumeration
  grows (moves) the child table (a latent round-30 issue: the pointers could dangle).
* **Removal** walks the tree bottom-up: QUERY_REMOVE to every devnode after its descendants, the function's bus device
  last; a veto sends CANCEL_REMOVE to every device queried (in that order); then REMOVE in the same order. Children
  are queried before their parent, as rounds 25-28 did for one level (ReactOS queries the parent first; Microsoft only
  fixes the REMOVE order). Then each child bus's DriverUnload (registration order reversed), then the function's bus
  driver's.
* **Re-enumeration** (`IoInvalidateDeviceRelations(BusRelations)`): BusRelations to every started bus of the tree, the
  function's first, then each child bus in walk order (`IoInvalidateDeviceRelations` records only the relation type
  in `nt_services.c`, not the device; Microsoft lets the PnP manager query BusRelations at any time while the device
  is active). A vanished devnode and everything below it are gone: SURPRISE_REMOVAL then REMOVE, bottom-up; the bound
  network child and any bus above it stay until the bus removal (NDIS leaves first). New devnodes are initialized and
  the walk runs again for new bus devnodes.
* **Device Manager data.** The children page v2 (call 76, `struct ciuki_device_children_page`, unchanged ABI) lists
  the whole tree in the PnP manager's order (`first` counts positions in it), `parent` is the parent devnode's index
  (`CIUKI_BUS_CHILD_ROOT` below the function's bus), `reported` the devnodes it reported; a child bus's record
  carries `CIUKI_BUS_CHILD_DRIVER`, its package's INF name and service, its own problem and reason. Version 1 answers
  the first four in the same order.
* **Driver lifetime.** A child bus's driver is loaded once per host and stays until the bus is removed: the host
  cannot load its image afresh while running, and Microsoft allows the Unload routine at any time after the driver's
  devices are gone. A child bus driver whose DriverEntry failed is not entered again in that host (the image's data
  may already be modified).
* **Restart on install/removal.** A bus package installed on or removed from a devnode below a bus with no running
  network function restarts that host in order (`child_installed`, as round 27 does for a child package). While a
  network child runs, the new package takes effect at the next start (hot loading a bus driver into a running host is
  agent B's module hot-load, see the report's interfaces).

### Tests

* `tests/host/ndis/r32_bus_tree.inc` (in `miniport_test.c`; "PASS NT round 32 bus devnode tree", required by
  `test_miniport.py`): a model function bus A reporting C0 and C1, C0 driven by a second bus package B reporting G0
  (network) and G1 (no driver): DriverEntry once with B's RegistryPath, AddDevice on C0, START, BusRelations, G0/G1
  initialized before the walk enters them, the PnP manager's order (C0, G0, G1, C1), NDIS on the grandchild (START with
  its boot configuration, the property view), re-enumeration (G1 leaving: SURPRISE+REMOVE; G2 arriving below C0, the
  view following the moved table), removal bottom-up (`qgqiqcqdqargrircrdra`) with both DriverUnloads, a veto inside the
  subtree (`qgqhqcxgxhxc`), G0's failed START keeping both buses running, B's DriverEntry failure (37), AddDevice
  failure (31 with `qcrc`), self and foreign reports ignored, an FDO report contained, contradictory packages, no bus
  package (C0 a leaf), and the bus allocations returned (ASan leak check).
* `tests/host/ndis/installed_test.c round32_children_tree` ("PASS round 32 children tree", required by
  `test_admission.py`): the children page in tree order with parents and reported counts, paging from a middle
  position, version 1's order, a child bus named by its package with its own problem, the network child on a
  grandchild, `lookup` keeping and releasing the bus packages below the function.

## Round 32: stage (c) gaps on the application side

### Decision 1: PRONtObj.dll, the PROSet step the copy replaces

The importer keeps the round-31 behaviour: a NetTrans INF whose notify object DLL (`Ndi\ComponentDll`) is not copied
by the INF gets the DLL from the INF's folder, copied to the system directory (DIRID 11). This reproduces the step of
Intel's PROSet II setup that the INF leaves out (driver rule 2: copy the vendor's working sequence). Evidence in the
owner's pack (read only):

* `Driver/D/ANSP2KXP.INF` (Revision 7, (c) 1999-2004): lines 62-63 and 117-118 write `Ndi\ClsId`
  `{B9849E51-3495-11D3-883A-0004AC066F24}` and `Ndi\ComponentDll` `"PRONtObj.dll"`, but its CopyFiles sections
  (`[iANSProtocol.ndi.CopyFiles.w2k]`, `.wxp`) copy only `iansw2k.sys`/`ianswxp.sys` and `iansmsg.dll` to DIRID 12
  (`[DestinationDirs]`, lines 160-163) and `[SourceDisksFiles]` does not list the DLL. `A0200/ANSPXP.INF` and
  `A0500/ANSPXP.INF` (XP-only copies, line 74) do the same.
* `Driver/D/PRONtObj.dll`'s version resource: ProductName "Intel(R) PROSet II", FileDescription "PRONtObj Module",
  Comments "Configures and tests Intel(R) Virtual Network adapters.", and the names `PROSETP.CPL`/`PROSETP.DLL` (the
  PROSet control panel the DLL belongs to). The pack holds PROSet's uninstaller (`Driver/D/PROUnstl.exe`, which imports
  SETUPAPI and names `\system32`) but not the PROSet setup itself, so no setup script naming the destination exists;
  the destination follows from Microsoft's rule that a bare `ComponentDll` name is resolved in the system directory.
* Microsoft "Adding Registry Values for a Notify Object": "The ComponentDll must specify the complete path to the DLL if
  the DLL is not in the Windows\System32 directory", and the DDInstall section "must also contain a CopyFiles
  directive ... that copies the notify object DLL" (the requirement ANSP2KXP.INF does not meet; PROSet meets it).

The record is the comment at `notify_object` in `apps/control/driver_pack.c`.

### Network clients and services (NetClient, NetService)

Sources: Microsoft "INF DDInstall Section in a Network INF File" (Characteristics, NCF_* table); devguid.h class
GUIDs (`{4D36E973-...}` NetClient, `{4D36E974-...}` NetService); ReactOS 0.4.15 `dll/win32/netcfgx/installer.c`
`InstallNetDevice` (writes `Characteristics` REG_DWORD into the component's driver key); the Windows 98 Resource Kit
("Windows 98 INF Files": `HKR,Ndi\Install`, `DeviceVxDs`, `StaticVxD`); Windows 98 SE `netcli.inf`, `netcli3.inf`,
`netbw.inf`, `netfam.inf`, `netservr.inf`, `ndscli.inf`, `nettrans.inf` (ignored input).

* `dp_parse_component_media` installs a NetClient or NetService INF by component ID as it installs a NetTrans one:
  the same `NDP_KIND_PROTOCOL` record, with the INF's class recorded in `class_name`/`class_guid` (v10 fields; no new
  kind and no manifest format change: NetCfg binds every class with the same UpperRange/LowerRange rule, so a client
  whose LowerRange is `netbios` never binds an adapter and never loads into an adapter's host). `ndp_manifest_valid`
  accepts the three classes for that kind (`package.c`), each only with its own GUID. Notify objects (`Ndi\ClsID`,
  `ComponentDll`) are accepted for all three classes ("Notify Objects for Network Components").
* Every component record now carries `adapter/` `Characteristics` (REG_DWORD, the DDInstall section's value), as the
  network class installer writes it; Device Manager and NetCfg read `NCF_NOT_USER_REMOVABLE` there.
* A Windows 4 component INF without an NT install (Windows 98's own clients, services and protocols are VxDs) is listed
  by the Network panel and refused at install with the driver named: the model's Windows 98 install section, its AddReg
  sections and the section `HKR,Ndi\Install` names are read as SetupX reads them, and the first `DeviceVxDs` or
  `StaticVxD` value (else the first `.vxd`/`.386` file its CopyFiles copies) names the VxD: "Client per reti Microsoft
  is a Windows 98 network component: its driver vredir.vxd is a virtual device driver (VxD), which CiukiOS does not
  load." Windows 98 SE: 26 models listed, 15 refused naming their VxD, 11 (real-mode NETX/VLM, Banyan, BW-NFS, PC-NFS,
  the family logon, IPX ODI) with the missing NT install. Windows 98's own INFs have no `DriverVer`; the reason that
  matters is still given.
* The Network panel's "Select Network Component Type" offers Client, Adapter, Protocol and Service, as Windows 98 does.

### Properties of a component (INetCfgComponentPropertyUi, RaisePropertyUi)

Sources: Microsoft "Creating Property Pages for the Component", "Installing, Upgrading, and Removing the Component",
"Removing Network Components", "Intermediate Driver Notify Object" (windows-driver-docs, copies in
`build/codex/r32/d/`); ReactOS 0.4.15 `dll/win32/netcfgx/inetcfgcomp_iface.c` (`CreateNotificationObject`,
`INetCfgComponent_fnRaisePropertyUi`) and `dll/shellext/netshell/lanconnectui.cpp`; Windows-driver-samples
`network/ndis/mux/notifyob/notify.cpp` (the MUX notify object: MergePropPages with CoTaskMemAlloc, ApplyProperties
removing virtual miniports); mingw-w64 `netcfgn.idl` (INetLanConnectionUiInfo `c08956a6-1cd3-11d1-b1c5-00805fc1270e`).

* `ncx_run_properties` (`apps/ndhelper/netcfg.c`): the object's INetCfgComponentPropertyUi and Control;
  `QueryPropertyUi(context)` (S_FALSE: no properties); `Initialize(component, INetCfg, FALSE)`; `SetContext`;
  `MergePropPages`; the sheet (`PropertySheetW`, caption the component's name, `PSH_NOCONTEXTHELP | PSH_PROPTITLE |
  PSH_NOAPPLYNOW` as ReactOS); on OK `ValidateProperties`, then `ApplyProperties` and the subsystem's apply
  (`ApplyRegistryChanges`, `ApplyPnpChanges`); on Cancel `CancelProperties`. Windows keeps the sheet open when
  validation fails; the helper shows freshly merged pages again (at most 16 times). Pages a failed sheet did not show
  are destroyed (`DestroyPropertySheetPage`). The context is an INetLanConnectionUiInfo naming an adapter's instance
  GUID, or none.
* `INetCfgComponent::RaisePropertyUi` on the notify object's own component: NCRP_QUERY_PROPERTY_UI asks the object's
  PropertyUi; NCRP_SHOW_PROPERTY_UI shows the pages of a new instance of the object's class (as
  `CreateNotificationObject` creates one). Another component's object is not loaded in the helper (S_FALSE).
* `ndhelper.exe properties TOKEN DLL CLSID LIST [ADAPTER]`; exit status 4 when the user cancels or there are no
  pages (nothing to record).
* The Network panel's Properties button (beside Add... and Remove) lists the installed components with a notify
  object and runs the chosen one's pages.

### SelectAndInstall

`INetCfgClassSetup::SelectAndInstall` shows "Select Network Component" (a list box with OK and Cancel, built from an
in-memory dialog template in ndhelper.exe) over the components of the class the session can install (its `I` lines),
then installs the choice as Install does; Cancel answers HRESULT_FROM_WIN32(ERROR_CANCELLED). Have Disk is the Network
panel's own Add path; the helper offers what the installation prepared (a notify object that needs a component no
installed package provides fails as Install fails, NETCFG_E_ADAPTER_NOT_FOUND).

### A virtual adapter's removal from Device Manager

* A virtual adapter whose characteristics include `NCF_NOT_USER_REMOVABLE` (0x20; Intel ANSM2KXP.INF declares 0x80a1)
  is not removed: "Component cannot be removed by the user (for example, through Control Panel or Device Manager)"
  (Microsoft, DDInstall Characteristics table); its intermediate driver's own configuration removes it (PRONtObj's pages:
  "Remove teams and VLANs configured on Intel PRO Network Connections before removing drivers", PROUnstl.exe).
* Otherwise Remove runs `ncx_run_component_removal`: the protocol's notify object initialized, NotifyBindingPath
  (NCN_REMOVE) for its paths to the adapter, SysNotifyComponent(NCN_REMOVE|NCN_NET) when it asked for them,
  SysNotifyBindingPath for other components' paths, the adapter's driver key removed with everything below it (as
  SetupDiRemoveDevice removes a devnode's driver key), ApplyRegistryChanges, ApplyPnpChanges.
  `ndhelper.exe deinstall TOKEN DLL CLSID LIST COMPONENT`.
* The component list (`dp_netcfg_list`) lists a slot the protocol's notify object already filled as an installed
  component (a `C` line: ComponentId, DriverDesc and Characteristics from its `instance/{GUID}` record) instead of a free
  slot, so INetCfg enumerates the installed virtual adapters and a notify object may DeInstall them (a MUX object does
  so from ApplyProperties).

### Reconfiguration transaction (mode 2)

Properties and a virtual adapter's removal change an installed protocol package's own configuration (its private
`instance/` and `binding/` values and its notify object's global writes). They run as an update of the same package:

* `dp_preview_installed` re-stages the package from its store folder (`/System/drivers/<package>`): the INF reparsed with
  the installed record's language, media (DIRID 1 unchanged) and component ID, every file read flat from the store and
  identical to the installed one (else refused: "Install it again from its media").
* The upload's mode word is 2 (`apps/registry/driver_pack.c store_prepare`): an installation everywhere, but only over
  the installed record of the same component package. The capture session (`rb_ndp_capture_build_from`) seeds the view
  at DIF_INSTALLDEVICE with the installed configuration (every private value of the installed record where SetupAPI and
  NetCfg keep it; INF values the installed record no longer has removed), so the notify object reads what it wrote
  before; the reference holds only the INF's defaults, so the new capture is the complete configuration relative to the
  INF (dp_verify_staged_capture reproduces it from the INF). The installed record's captured global effects are carried
  into the new record before the session's own changes (`dp_capture_carry_effects`), so the update keeps owning them.
* The EXECUTE is the ordinary update transaction (configuration values written with NdisWriteConfiguration are carried
  by the kernel as for any update, round 22 decision 4).

Kernel interface still needed (not this agent's files): `sysvc_drivers.c` refuses a component update while
`ops->busy` reports the component loaded in a live host ("Disable the adapter before updating its driver"). A
reconfiguration of a running protocol therefore needs either its hot unload/reload (agent B's hot binding) or an
acceptance of the update while it runs with the new record used at its next load (Windows 98 asks for a restart after
network changes; Windows 2000/XP reconfigure through ApplyPnpChanges/SendPnpReconfig). The Control Panel reports the
refusal with its own text.

## Round 32: removal naming the package, bus packages on devnodes, the two Device Manager views

### Sources

* Microsoft "DIF_REMOVE" (windows-driver-docs `install/dif-remove.md`, copy in `build/codex/r32/f/msdocs/`): sent
  "when a user removes a device in Device Manager", for one device information element (DeviceInfoData) of the
  set; the removal concerns that devnode's driver only.
* Microsoft "Device Tree" (`kernel/device-tree.md`, copy in `build/codex/r32/f/msdocs/`): one devnode per device stack;
  the PnP manager asks a bus driver for its children with IRP_MN_QUERY_DEVICE_RELATIONS; "You can see the hierarchy
  of devices in the device tree using Device Manager and choosing the view option that allows you to view devices by
  connection".
* Windows 98 Resource Kit (`build/rskt`): chapter 24 `wrkc24_1.htm` "Displaying Hardware Tree Information in Device
  Manager" (Device Manager represents the active hardware tree) and "The Hardware Tree"; chapter 28 `wrkc28_6.htm`
  "Bus enumerators" and Figure 28.11 (the hierarchical representation of all buses and devices).
* ReactOS 0.4.15 `dll/win32/devmgr/devmgmt/DeviceView.cpp` (copy in `build/codex/r32/f/`): `ListDevicesByType`
  (devices grouped under their class), `ListDevicesByConnection` / `RecurseChildDevices` (CM_Get_Child /
  CM_Get_Sibling from the root devnode).
* devguid.h / Microsoft "System-Defined Device Setup Classes": System is {4D36E97D-E325-11CE-BFC1-08002BE10318};
  Net, NetTrans, NetClient and NetService have their own fixed GUIDs (`package.h`).

### The removal request names the package (lead decision, round 32)

`struct ndp_removal` (36 bytes: device and kind, round 28) cannot tell apart two installed packages of one kind
(two protocols; the function's bus package and the bus packages of its devnodes). Its successor
`struct ndp_removal_v2` (`src/kernel/ndis/package.h`, 204 bytes, static-asserted) is the v1 record followed by
`version` (`NDP_REMOVAL_VERSION` 2), `size`, `package[64]` (the installed folder, `ndp_manifest.package`) and
`hardware_id[96]` (the ID it is installed on: the devnode's MatchingDeviceId or the component's ComponentId), both
required and NUL terminated. As DIF_REMOVE concerns one device information element, the request names exactly one
package.

* Producers: the Control Panel (`apps/control/main.c pack_remove_exact`, new host op `pack_remove_exact`) always
  sends v2 when it finds the package it removes: the Network panel names the component's package (two protocols
  are no longer ambiguous), a bus devnode row names the bus package installed on that devnode (matched by the row's
  hardware/compatible/device IDs and service), any other row the package the round-28 selection finds. It falls
  back to the 36-byte v1 record only when it finds no package to name for a reason other than "none installed".
  DIF_REMOVE's co-installer lookup reads the named package itself.
* Relay: the REGISTRY broker (`apps/registry/driver_pack.c`) accepts 36 or 204 bytes for a removal and refuses an
  invalid v2 record before the kernel is called; it relays it as uploaded.
* Kernel binding (`src/kernel/proc/syscalls_sysvc.c`): 36 bytes are carried as version 1 with empty names; 204 bytes
  must be a valid v2 record (a version-1 field in a v2-sized record is refused).
* Consumer (`src/kernel/fs/sysvc_drivers.c sysvc_pack_snapshot_open`): v1 is served exactly as round 28 serves it; v2
  selects only that package's folder (or its importer tombstone `<package>.remove`) of the package's own group
  and ID, and the installed record must carry that package name, kind and ID; a tombstone/stage name, an
  unterminated name, a component kind naming a device or a child kind naming a non-child ID are refused (EINVAL).

### Bus packages on devnodes (agent C's devnode tree, end to end)

* **Store groups** (`sysvc_drivers.c package_group`): group 4 is a bus package installed on a devnode below the
  function (`NDP_KIND_BUS` whose hardware_id is a child-form device ID, `package.h ndp_child_bus`), keyed by the
  devnode ID (compared case-insensitively, as the PnP manager compares device IDs; component IDs keep round 30's exact
  comparison). It is no longer the function's own package (group 0): the function's package, and the bus packages
  of several devnodes, coexist; a new package for the same devnode replaces that devnode's driver (a renamed update),
  as Windows installs a new driver on a devnode.
* **Importer** (`apps/control/driver_pack.c`): a System-class INF (or one with its own class and ClassInstall32)
  matched on a child row is that devnode's bus package (`NDP_KIND_BUS`, hardware_id the matched devnode ID), its
  class installation processed as a function bus's; its folder adds the FNV-1a hash of the upper-cased devnode ID
  (`<inf>-BB-SS-F-xxxxxxxx`), as each Windows devnode has its own driver key, so two devnodes' bus packages never share
  a folder. Staged verification reparses it against that ID. The class GUID now names the class as
  SetupDiGetINFClass returns it: a "System" class must carry System's GUID, and a network class GUID (Net, NetTrans,
  NetClient, NetService) is never a bus INF's class.
* **Installed lookups** (`apps/control/driver_pack_io.c`): the function's package and a child's network package never
  select a devnode's bus package (they had answered EEXIST when one was installed).
* The install of a devnode's bus package is still refused while the function's host runs a network child (the
  SYSTEM service's device-level busy observation); with the bus alone or a child with a problem it installs and the
  host restarts in order (agent C's `child_installed`). A devnode-level busy observation is a remaining item.

### Device Manager

* `abi.h CIUKI_BUS_CHILD_BUS` (16, set with `CIUKI_BUS_CHILD_DRIVER` by `installed.c child_record`): a bus package's
  driver drives the devnode. No layout change (a flag value of the existing field; row in `abi_layout_test.c`).
* **View devices by type** (the default, as Windows 98): a devnode a bus package drives is listed under System
  devices (its INF's System class), a devnode with its network package under Network adapters, one without a driver
  under Other devices, whatever its depth.
* **View devices by connection** (new, Windows 98's second view; the two radio buttons above the tree): the computer,
  each device below it, and below a bus function its devnodes nested by the devnode that reported them
  (`parent[]` of the children page v2, kept per devnode), in the PnP manager's order; root-enumerated virtual adapters
  directly below the computer.
* A devnode's Properties name its class and its real parent: the devnode that reported it (name and instance ID), or
  the function's bus driver for the function bus's own children.
* Remove on a bus devnode row removes that devnode's bus package (v2 request, "Remove this bus device's driver? The
  devices it found are removed with it; the parent bus driver keeps running").

### Network components after hot binding

* A running protocol is no longer busy (busy only while a component loads, enters or leaves a host): a mode-2
  reconfiguration (Properties, a virtual adapter's removal) is accepted while it runs, and the replaced component is
  reloaded by hot binding. The Control Panel's texts no longer ask to disable adapters or restart for a component
  change (installed, removed, reconfigured, virtual adapter removed); the transition answer is "A network component is
  starting or stopping. Try again in a moment."
* Properties for one binding: the Network panel offers "<protocol> -> <adapter>" for the installed adapter packages
  (at most two shown, as the panel's other choice dialogs) and "All adapters"; the chosen adapter's bind name
  (`ndp_adapter_guid`) goes to `ndhelper properties … [ADAPTER]` as the LAN connection context (agent D's helper verb),
  as Windows 98 lists "<protocol> -> <adapter>" bindings and Windows 2000/XP pass the connection
  (INetLanConnectionUiInfo) to SetContext.

### Tests

* `tests/host/security/system_services_test.c test_driver_pack_round32` (driver-pack files suite, required line
  "fx-ndis round 32 H16 driver pack exact removal" in `test_driver_pack_files.py`): two protocols (v1 EEXIST, v2 each
  exactly, the frozen OLD inventory read back), refusals (other ID, other kind, tombstone name, unterminated name,
  version 1 in the v2 size, device on a component, wrong size), a running component's update open and EBUSY while a
  component is in transition (`ndis_installed_components_busy` modelled), exact live removal leaving the other
  protocol, v1 still served with one protocol, bus packages on two devnodes beside the function's package, a
  case-insensitive replacement and a renamed update of one devnode's package, v1 of the function slot never
  selecting them, each removed alone through the live path.
* `tests/host/ndis/bus_inf_test.c round32_child_bus` (required line "PASS fx-ndis round 32 bus package on a devnode"
  in `test_package.py`): System-class and vendor-class bus INFs matched on a child row, the hashed folder, staged
  reverification and its mismatch, Display class refused; the round-26 case of a System-named INF carrying Net's GUID
  stays refused (now by the class GUID rule).
* `tests/host/ndis/registry_participant_test.c`: the broker relays a v2 removal as uploaded and refuses invalid ones
  before the kernel.
* `tests/host/ndis/installed_test.c`: the child bus record carries `CIUKI_BUS_CHILD_DRIVER|CIUKI_BUS_CHILD_BUS`.
* No render test: `tests.host.test_devices` does not build since before round 31 (`voodoo_settings.inc` needs
  `sdk/win32/include` on its include path); when it builds again, the Devices page frames change (the two view radio
  buttons; the tree starts 22 pixels lower).

## Round 32: RaisePropertyUi on another component's notify object, every binding in Properties

### Sources

* Microsoft, "INetCfgComponent::RaisePropertyUi method"
  (https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff547895(v=vs.85), copy in
  `build/codex/r32/i/ff547895.txt`): NCRP_QUERY_PROPERTY_UI answers S_OK when the component supports a property
  sheet and S_FALSE when it does not; NCRP_SHOW_PROPERTY_UI answers S_OK when changes were applied and S_FALSE when
  none were made.
* Microsoft, "INetCfgComponentPropertyUi::QueryPropertyUi method" (ff547749, copy `ff547749.txt`): called before any
  other method of the interface, for the component that owns the notify object.
* Microsoft, "Displaying and Changing Properties" (copy `displaying-and-changing-properties.txt`): the network
  configuration subsystem "creates an instance of the notify object" of the component whose properties are shown,
  Initialize, then RaisePropertyUi calls QueryPropertyUi, SetContext, MergePropPages, ApplyProperties, and the
  subsystem calls ApplyRegistryChanges and ApplyPnpChanges.
* ReactOS 0.4.15 `dll/win32/netcfgx/inetcfgcomp_iface.c` (`build/codex/r29/reactos/`): `CreateNotificationObject`
  reads the component's own `Ndi\ClsID` and creates that class with CoCreateInstance (QueryPropertyUi, Initialize
  with that component, SetContext); `INetCfgComponent_fnRaisePropertyUi` creates it on the first call.
  `netcfg_iface.c` `EnumClientServiceProtocol` lists every installed protocol, client and service.

### Behaviour

* **Each component's own object.** `INetCfgComponent::RaisePropertyUi` on any component now drives that component's
  own notify object (`apps/ndhelper/netcfg.c` `component_property_ui`): component 0 as before (the run's object for the
  query, a new instance for SHOW), any other component through the new optional `ncx_ops.create_for(index)`. The
  query creates the object, asks its INetCfgComponentPropertyUi::QueryPropertyUi and releases it; SHOW creates a new
  instance and runs the property sequence with **that** component (`Initialize(component[index], INetCfg, FALSE)`,
  the sheet captioned with its display name). A component without a notify object, or one the helper cannot load,
  shows no property UI (S_FALSE), as the method's documentation says.
* **The component list, version 2** (`apps/ndhelper/netcfg_list.h/.c`): `CiukiOS-NetCfg 2` adds
  `N <component> <clsid> <dll>` lines (the C line index, its Ndi\ClsID, the Win32 path of a verified copy of its
  Ndi\ComponentDll, at most MAX_PATH-1 bytes, one per component, after its C line). Version-1 lists are still read;
  an N line in a version-1 list, before its C line, twice, or without a DLL is refused.
* **ndhelper.exe** (`apps/ndhelper/main.c` `n_create_for`): LoadLibraryA, DllGetClassObject(CLSID,
  IID_IClassFactory), IClassFactory::CreateInstance, as the round-31 run creates component 0's object and as
  CoCreateInstance loads an in-process server; each DLL loads once and its factory is kept until the helper ends; a
  failed step is logged (`component-load-dll`, `component-entry-point`, `component-class-object`,
  `component-create-instance`).
* **Every installed component is listed** (`apps/control/driver_pack_coinst.c` `dp_netcfg_list_ex`): after the
  adapters and the virtual slots, every other installed NetTrans/NetClient/NetService package (C lines with their
  own class, service, Parameters key, ranges and recorded Characteristics), as INetCfg enumerates every installed
  component; component 0's own class is now its INF's class (a NetClient or NetService package was listed as
  NetTrans). For each that has a notify object, `notify_run` copies its DLL from that package's store folder, verified
  against its record's size and SHA-256 (`dp_extract_installed`, `driver_pack_io.c`; the store copy
  `dp_preview_installed` verifies), into its own subfolder of the private folder (`c<line>\<name>`: two components
  may ship a DLL of the same name) and writes its N line; the copies go with the folder after the helper. A DLL that
  cannot be verified or copied gives no N line (that component has no property UI); the run goes on.
* **Binding paths of other components** (`ncx_session_init`, `run`): the paths between other installed components
  (another protocol above an adapter) exist already, so no notify object is told of them at install (only a path the
  session creates, such as another protocol's path to a new virtual adapter, is reported through
  SysNotifyBindingPath), and a removal reports only the paths through the component that goes.
* **Every binding in Properties** (`apps/control/driver_pack_ui.c`, `netc_choice.h`): the Network panel's choice of
  a component (Remove, Properties) and of a binding (`<component> -> <adapter>` for every installed adapter, then
  "All adapters") is no longer bounded at three components / two adapters: three entries or fewer show as before;
  more show two per message box with "More..." (the next two, wrapping) and Cancel. The adapter list is allocated for
  as many adapters as are installed (`pack_adapters` now returns the full count, as snprintf does).

### Gap (capture model)

The notify object of another component writes through the same REGISTRY capture as the run's own component: its
writes below its own keys (e.g. `Services\<its service>\Parameters`) are outside the run's package's private views
and are recorded as **global effects of the run's package** (applied by its transaction; reverted at that package's
removal where it still owns them). Windows keeps them with the component they belong to. Attributing them to the
other package needs a capture session that knows a second package's views (its service, binding and instance roots)
and a SYSTEM transaction that applies two package records atomically (or a follow-up mode-2 update of the other
package carrying them); neither exists in the current capture model (`apps/registry/driver_pack_capture.c` holds one
base manifest per session; `sysvc_drivers.c` applies one package per transaction).

### Tests

* `tests/host/ndis/netcfg_test.c` `other_components` and `list_v2` ("PASS fx-ndis round 32 RaisePropertyUi on
  another component's notify object, component list v2", required in `test_coinstallers.py`): a model notify object
  raising a NetClient component's property UI from its Install (QUERY: the client's object created, asked, released;
  SHOW: Initialize with the client, its caption, its own parameter key; Cancel; no object; no create_for; component 0
  through create_for(0)); the other component's existing paths not announced at install nor removed at the protocol's
  removal; EnumComponents(NetClient); the N-line writer and reader with every refusal, the longest path, version 1.
* `tests/host/ndis/coinstall_run_test.c` `other_component_run`, `choice_paging` and the `restage` addition ("PASS
  fx-ndis round 32 another component's notify object listed", required): line indexes, the client's class and key,
  the run's order (`m`, `Y`, the N line, removal after the helper, also after a helper failure), a DLL that cannot be
  verified or a folder that cannot be made, an older caller without the seam; the paged choice over seven adapters
  and "All adapters"; `dp_extract_installed` on the host file system (verified copy, existing name, bad index,
  relative store, unsafe names, a changed hash leaves nothing, a traversal package name).

## Round 33: a network component leaves before its files are deleted; the restart Windows asks for

Lead decisions 2 and 7 of round 33. The installed worker's side is summarised in
[the user host](ndis-user-host.md), "Round 33: a component released by a package transaction".

### The order Windows uses (decision 2)

Sources read:

* Microsoft, "Removing Network Components" (windows-driver-docs `network/removing-network-components.md`,
  copy `build/codex/r32/d/removing-network-components.md`): the network configuration subsystem creates the
  notify object, calls `INetCfgComponentSetup::Removing` ("performs cleanup operations to prepare for the
  component's removal"), then `INetCfgComponentControl::ApplyRegistryChanges` ("to remove information about the
  network component from the registry").
* Microsoft, "Removing a NIC" (`network/removing-a-nic.md`, copy `build/codex/r32/d/removing-a-nic.md`): NDIS
  calls `ProtocolUnbindAdapter(Ex)` of every bound protocol before the miniport is halted.
* Microsoft, "INF DelService Directive" (`install/inf-delservice-directive.md`, copy
  `build/codex/r33/a/ms-inf-delservice-directive.md`): flag `0x00000200` (SPSVCINST_STOPSERVICE) "Stop the
  service before deleting it." A network component's INF remove section stops its service (its driver's
  `DriverUnload`, after NDIS 5's `ProtocolUnload`: round 32 decision 4) before deleting it and its files.
* Microsoft, "DIF_REMOVE" (`install/dif-remove.md`, copy `ms-dif-remove.md`): the default handler is
  `SetupDiRemoveDevice`; co-installers delete their registry information in post-processing only after the
  removal succeeded.
* ReactOS 0.4.15 (copies in `build/codex/r33/a/`): `dll/win32/netcfgx/netcfg_iface.c` `INetCfg_fnApply` only
  applies registry changes per class (`ApplyOrCancelChanges`; `ApplyPnpChanges` is commented out) and
  implements no component removal; `dll/win32/setupapi/stubs.c` `SetupDiRemoveDevice` is a stub
  (ERROR_CALL_NOT_IMPLEMENTED); `install.c` `SetupInstallServicesFromInfSectionExW` leaves
  SPSVCINST_STOPSERVICE as a FIXME and has no DelService. ReactOS therefore gives no order to follow; the
  Microsoft pages above are the source.
* Windows 98 Resource Kit (`build/rskt`, read-only): Windows 98's own network components are static VxDs; their
  removal ends with "Click OK, and then restart your computer when you are prompted" (`wrkc09_9.htm`, removing
  Client for NetWare Networks). The lead's round-32 decision (NDIS 5 hot binding) supersedes that restart for
  NDIS 4/5 components that can unload; the restart stays where the driver cannot unload (decision 7).

The order implemented: unbind (ProtocolUnbindAdapter per binding, the IM's virtual miniports halted),
ProtocolUnload, DriverUnload (deferred while a device object of the driver is referenced, ReactOS
`IopUnloadDriver`), the DllUnload walk and the image unload — round 32's removal, unchanged — then the INF's
remove effects: the package folder detached, DelFiles/DelReg/DelService, the commit.

### Where the release runs in the SYSTEM transaction

`struct sysvc_pack_ops` (`src/kernel/fs/sysvc.h`) gains the optional `release(ctx, leaving, arriving, keep,
kctx)`; `sysvc_drivers.c` `component_release` calls it only when the leaving or arriving package is a network
component (`ndp_root_kind`):

* direct path (`sysvc_pack_install`, replacing update or fresh install; `sysvc_pack_remove`): after the
  preparation (`pack_files_prepare`; nothing durable has changed) and before `journal_begin`;
* registry path (`sysvc_pack_live` NDS_APPLY): after BEGIN (SEAL) and the APPLY checks
  (`live_eligible`, `snapshot_current`, the directory verifications) and before any APPLY mutation (ownership
  publication, the old folder detached, `pack_files_apply`).

Results: 0; `SYSVC_PACK_RESTART` (an image of the leaving or arriving package stays held by device objects:
the change completes after a restart, NETCFG_S_REBOOT; the reason says so); <0 refuses the transaction before
any change (direct path: staging cleaned, prepared journal cleared; registry path: the APPLY fails like a
`live_eligible` refusal and the BEGIN rolls back at recovery).

The release is runtime state only. A transaction that fails or rolls back after it leaves the package
installed: `ndis_installed_release_end` (called by the call-99 adapter after every direct transaction, after a
failed APPLY/COMMIT, after FINISH, CLOSE and registry recovery) schedules the hosts' comparison of their
components with the installed packages, which loads it again (round 32 hot binding), as Windows' binding
engine rebinds a component whose removal did not complete. After a crash between the release and COMMIT the
journal decides at the next start (rollback: the package loads with its host; forward: it is gone); nothing
of the release needs recovering. The old post-commit removal (the rescan finding a component whose package is
gone) stays as the fallback for a host that started during the transaction or a kernel without the release.

While a release is active the worker does not compare components with the installed packages (the store is
the transaction's and the leaving package is still listed; a comparison then would read an empty catalogue);
the hold ends with the transaction, bounded at 120 s if a broker dies between APPLY and FINISH.

### The leaving component's written values

NdisWriteConfiguration values live, on Windows, in the component's service key, so they survive the stop. The
transaction holds the store while the component leaves, so its final persist (`persist_part`) would be
refused (-EBUSY). The removal step instead encodes its newer part record (`release_record`) and the waiting
transaction receives it through `keep`: it is written to the leaving package's own `config.ndp` (kept if the
transaction rolls back) and, for an update, bound to the arriving seal and staged as its `config.ndp`
(round 22 decision 4). On the registry path the ownership binding re-seals the staged record after staging;
`stage_config_rebind` now binds the staged `config.ndp` to that final seal (this also corrects round 22's carry
on the registry path, which kept the pre-binding seal).

### Decision 7: the restart Windows asks for

A component reinstalled while its earlier image of the same module name is still held by device objects
(round 32 agent G) cannot load: phase 6 (`installed.c`, decision 7), not retried until its package changes or
its host restarts, as accepted. The kernel keeps the driver images owed a restart (by SHA-256: the record's
seal changes with its ownership binding, the image does not) and answers the all-zero-device
`NET_QUERY_DRIVER_PACK` with `busy = CIUKI_DRIVER_PACK_BUSY_RESTART` (2) for them, until the component loads
again.

User-visible behaviour, from the owner's Windows 98 SE media (Italian; strings parsed from the resource
tables, `build/codex/r33/a/win98/`):

* After the change, Windows' RestartDialog: `shell32.dll` string 4272 "Modifica delle impostazioni di sistema"
  (English Windows: "System Settings Change") and 4274 "%1Riavviare il computer per rendere effettive le nuove
  impostazioni.\n\nRiavviare il computer ora?" ("You must restart your computer before the new settings will
  take effect.\n\nDo you want to restart your computer now?"), Yes/No. Yes sends the new desktop settings
  request `DESK_SETTINGS_RESTART` (14), which begins the shell's restart session as ExitWindowsEx(EWX_REBOOT)
  does (programs are asked first, G3); No keeps the change pending.
* Device Manager, a virtual adapter whose intermediate driver waits for the restart: "(problem code 14)" on its
  row and Windows 98's General text for code 14, `sysdm.cpl` string 919 "La periferica non può funzionare
  correttamente se non si riavvia il sistema%s\n\nPer riavviare il sistema adesso, fare clic su Riavvia il
  sistema." with the Restart Computer button (string 2073 "&Riavvia il computer"); Microsoft "Code 14 -
  CM_PROB_NEED_RESTART" (`install/cm-prob-need-restart.md`, copy `ms-cm-prob-need-restart.md`): "This device
  cannot work properly until you restart your computer. (Code 14)" / "To restart your computer now, click
  Restart Computer." The Italian text names the button "Riavvia il computer" (the button's own string) instead
  of 919's "Riavvia il sistema", so the instruction matches the button shown.

### Interfaces and numbers

* `abi.h`: `CIUKI_DRIVER_PACK_BUSY_RESTART 2u` (a value of the existing `busy` field for the all-zero device;
  no layout change). Row in `tests/host/abi_layout_test.c`.
* Desktop settings request `DESK_SETTINGS_RESTART 14u` (`apps/desktop/settings_catalog.h`, next after 13
  SHELLSTATE; Control Panel only), static assert in `abi_layout_test.c`.
* No syscall or message number.

### Runtime runs to name

* `ndis-protocol-remove-order`: remove an IM protocol (Intel ANS) from the Network panel while it runs. Expected
  serial order: `[ndis] package <p> leaves 1 running component(s) before its files are deleted`, the unbind /
  ProtocolUnload / DriverUnload lines, `[sysvc] driver pack release leaving=<p> arriving=- result=0`, then the
  file and commit lines; no ProtocolUnload after the commit.
* `ndis-protocol-update-values`: write a value through the protocol (NdisWriteConfiguration), update its package
  within a second; the new package's `config.ndp` holds it.
* `ndis-protocol-held-restart`: hold the IM's control device open (round 31 tool), remove and reinstall the
  protocol: the System Settings Change prompt appears; Device Manager shows its virtual adapters with code 14;
  Yes restarts through the shell; after the restart the protocol runs.

## Round 33: removal order, driver selection on a devnode, child bus drivers replaced in place

Lead decisions of round 33, item 3 (device tree), and the round-32 remaining item on the deferred
`NdisIMQueueMiniportCallback` path. Code: `src/kernel/ndis/bus.c/.h` (PnP manager model),
`src/kernel/ndis/installed.c` (the installed worker), `src/kernel/ndis/native_ndis.c/.h` (held-image hand-over).

### Sources read

Microsoft WDK documentation (MicrosoftDocs/windows-driver-docs, branch `staging`, fetched into
`build/codex/r33/b/`):

* "Handling an IRP_MN_QUERY_REMOVE_DEVICE Request"
  (https://learn.microsoft.com/windows-hardware/drivers/kernel/handling-an-irp-mn-query-remove-device-request):
  before sending the IRP to a device's drivers the PnP manager notifies registrants "on the device, on one of the
  device's descendants ... or on one of the device's removal relations", then "Sends IRP_MN_QUERY_REMOVE_DEVICE IRPs
  to the drivers for the device's descendants"; "If all of the above steps succeed, the PnP manager sends the
  IRP_MN_QUERY_REMOVE_DEVICE to the drivers for the device."
* "Handling an IRP_MN_REMOVE_DEVICE Request": "Sends IRP_MN_REMOVE_DEVICE requests to the device's children, if any"
  before the device; "The PnP manager coordinates the removal of the additional device objects from the top level
  down to the root-device level."
* "Handling an IRP_MN_CANCEL_REMOVE_DEVICE Request": "In addition to sending an IRP_MN_CANCEL_REMOVE_DEVICE to a
  device, the PnP manager sends the IRP to the device's removal relations, if any. The PnP manager also sends a
  cancel-remove IRP to the device's children."
* "IRP_MN_CANCEL_REMOVE_DEVICE": the device "may not be in the remove-pending state, because, for example, the driver
  failed the previous IRP_MN_QUERY_REMOVE_DEVICE" (the vetoing device gets the cancel too); within a stack the parent
  bus driver handles it first.
* "IRP_MN_QUERY_DEVICE_RELATIONS", RemovalRelations: queried "before it removes a device's drivers"; "Do not report
  the PDOs of children of the device; the PnP manager already requests the removal of child devices before removing a
  device"; "The order in which removal relations are removed is undefined."
* "IRP_MN_QUERY_REMOVE_DEVICE", "Understanding When Remove IRPs Are Issued" (3: a reenumerated device is reinstated
  through AddDevice and IRP_MN_START_DEVICE; the IRP is also sent "when a user requests to update driver(s)"),
  "Removing a Device in a Function Driver", "Removing a Device in a Bus Driver", "State Transitions for PnP Devices".
* "Overview of the Driver Package Selection Process"
  (https://learn.microsoft.com/windows-hardware/drivers/install/overview-of-the-driver-selection-process), section
  "How Windows Selects Driver Packages": lowest rank; "For driver package matches that have equal rank, Windows
  selects the driver package that has the most recent date"; then "the highest version"; "For driver packages that
  have equal rank, date, and version, Windows can select any driver package." Also "How Windows Ranks Driver
  Packages" (rank = signature + feature + identifier score), "Identifier Score", "INF DriverVer Directive"
  (mm/dd/yyyy or mm-dd-yyyy, w.x.y.z each below 65535).

ReactOS 0.4.15 (`build/codex/r25/reactos/ntoskrnl_io_pnpmgr_devaction.c`, and fetched into `build/codex/r33/b/`
`reactos_setupapi_driver.c`, `reactos_setupapi_devinst.c`):

* `IopPrepareDeviceForRemoval`: NOT_DISABLEABLE refuses ("Removal not allowed"); the device's own QUERY_REMOVE; its
  RemovalRelations and `IopQueryRemoveDeviceRelations`; then `IopQueryRemoveChildDevices` (children prepared after
  the device); on success `IopSendRemoveDeviceRelations` then `IopSendRemoveChildDevices`, and `IopRemoveDevice`
  sends the device's own REMOVE last. `IopCancelPrepareDeviceForRemoval` cancels the device, then its relations.
  ReactOS states in `IopRemoveDevice` that this all-in-one implementation "is completely wrong" (no removal worker
  or state transitions), and it queries children after their parent, the opposite of Microsoft's text.
* `AddKnownDriverToList` inserts a driver before the first one with a higher rank or the same rank and an older
  date, after its equals; `SetupDiSelectBestCompatDrv` takes the first entry ("Drivers are sorted by rank in the
  driver list, so the first driver in the list is the best one"). ReactOS does not compare versions.

Windows 98 Resource Kit (`build/rskt/wrkc28_2.htm`): "Windows 98 then searches all available media for the driver
that best matches the device" — no tie rule is stated.

### Decision 3a: the removal order

Recorded order (Microsoft's documented order where it states one; ReactOS's where Microsoft leaves it open):

1. QUERY_REMOVE: every devnode of the removal after its descendants (post-order; the function's bus device last in a
   whole-tree removal). This is Microsoft's order, so rounds 25-32's children-first query is kept. ReactOS queries
   the parent first; its own comment calls that implementation wrong, and Microsoft's text is the primary source.
2. RemovalRelations of each device right after its own QUERY_REMOVE succeeds (ReactOS), then QUERY_REMOVE to each
   relation that is not already part of the removal. A relation that names a devnode of the removal, the function's
   device, or a relation another device reported keeps a single entry (its extra reference is released). Microsoft
   does not place relations relative to the device ("undefined").
3. A veto: IRP_MN_CANCEL_REMOVE_DEVICE goes to every device queried, including the one that failed, in the reverse of
   the query order. The vetoing device comes first, then the devices queried before it, so a device is cancelled
   before its removal relations and its descendants. This matches Microsoft's listing (device, removal relations,
   children), the cancel IRP's in-stack order (parent bus driver first) and "Device Tree" (a bus device is configured
   before its children). Rounds 25-32 cancelled in query order; that changed this round.
4. REMOVE: in the removal order; each device's removal relations just before the device itself, every relation's
   reference released.
5. A gone (surprise-removed) devnode gets no QUERY_REMOVE, CANCEL or relation query (round 28 unchanged). An in-place
   removal (3c) refuses a NOT_DISABLEABLE device without sending it an IRP (ReactOS "Removal not allowed").
   Whole-host stops keep their round-28 behaviour.

Implementation: `struct ndis_bus_target` (bus.h), one list per removal in query order, grown with ops.alloc. It is
released at the end and by `ndis_bus_release`, and kept across starts like the child table. Relations are not
followed transitively (a relation's own relations and children are not queried), as the round-28 queued removal does
and as ReactOS's `IopQueryRemoveDeviceRelations` would only through devnodes. The round-28 queued removal after a
post-start problem already had this order (device, relations; cancel relations then device; remove relations then
device) and is unchanged.

### Decision 3b: one devnode, a network package and a bus package

The round-32 rule gave code 28 to both packages on an exact identifier-score tie. Now the match follows Windows'
selection (`ndis_bus_better`):

1. The lowest rank wins. The rank is the identifier score (`ndis_bus_id_score`). CiukiOS packages carry no signature
   or feature score, so those parts are equal.
2. On equal rank, the most recent DriverVer date wins.
3. On equal rank and date, the highest DriverVer version wins.
4. On a full tie ("Windows can select any driver package") the network package keeps the devnode. It is the first
   candidate of the devnode's list, and SetupAPI keeps the earlier of two equal drivers (ReactOS
   `AddKnownDriverToList` and `SetupDiSelectBestCompatDrv`). Among bus packages, the one registered first wins.

An undated package (no DriverVer, or an invalid date) ranks after every dated one with the same rank. DriverVer
comes from `struct ndp_manifest.driver_version`, already recorded by the importer, so there is no format change. It
is parsed by `ndis_bus_driver_ver` ("mm/dd/yyyy" or "mm-dd-yyyy", optional ",w.x.y.z", blanks allowed).
`installed.c` passes the network package's value through `ndis_bus_net_dated` and each bus package's through
`ndis_bus_driver_dated`, both at start and for hot-loaded packages. The same rule now chooses between two bus
packages for one devnode (`driver_for`). Code 28 for both is gone.

The same selection applies to the PCI function itself. When both a miniport package and a bus package are
installed for one function, `installed.c lookup` used to start neither ("a miniport and a bus package are both
installed; neither starts"). It now picks one: the better `ndp_id_rank` (larger is better there), then the newer
date, then the higher version, and the miniport package on a full tie. The selection is logged.
`ndis_bus_better` and `ndis_bus_driver_ver` are static inlines in `bus.h`, so `installed.c` uses them without
linking bus.c.

### Decision 3c: a running child bus driver replaced (or removed) in place

Windows changes one device's driver by removing that device's stack alone (QUERY_REMOVE/REMOVE are sent "when a user
requests to update driver(s)"). It then reinstates the device with the new driver through AddDevice and START.
Implementation:

* `ndis_bus_devnode_remove(b,k)`: the orderly removal above, limited to devnode k's subtree, with the rest of the tree
  running. k keeps its devnode (its PDO belongs to its parent bus) with no stack, driver, resources, problem or
  children. Its descendants' devnodes go with their stacks. Results: 1 removed, -EBUSY vetoed, -EXDEV when a removal
  relation lies outside the subtree (after the cancels; a wider removal is needed).
* `ndis_bus_host_driver_remove(h,d)`: the child-bus driver d leaves every devnode it drives, one subtree at a time,
  then becomes `NDIS_BUS_DRIVER_RETIRED`: no devnode matches it, and bus.c never calls its DriverUnload. A devnode
  whose DriverEntry failed (no stack) is freed at once. A veto keeps the driver on the devnodes still on it, each
  marked CM_PROB_NEED_RESTART (code 14), the restart Windows asks for. The running network child in one of the subtrees is halted and bound again in the same host: see "Round 33 follow-up" below, which replaces this round's first host-restart fallback.
* `installed.c child_buses_hot`: a loaded devnode bus package that is no longer installed (removed, or replaced: a
  different seal) leaves first through `ndis_bus_host_driver_remove` (phase 1). Its DriverUnload (DRIVER_OBJECT+0x34)
  and image are handed to the held-image release, `ndis_native_driver_release` (round 32 agent G's mechanism):
  DriverUnload once none of its devices is referenced, then the DllUnload walk and the image after its last device
  object. The worker waits for that release (phase 2, at most 5 s). Then the new package hot-loads and the walk gives
  it the devnode (DriverEntry, AddDevice, START, BusRelations).
* A driver without DriverUnload stays loaded (ReactOS `IopUnloadDriver`). The same applies to an image that device
  objects keep. If a new image with the same name cannot load because of this, its devnodes get code 14.
* Device Manager shows the devnode through `child_record` unchanged: a driver row while driven, code 28 after a
  removal in place, code 14 when a restart is needed.
* Busy rule: `ndis_installed_devnode_busy` no longer refuses an install because the devnode is driven. It is busy
  only while a replacement is in progress, while a walk or re-enumeration runs, or while the control path is busy. A
  host running a bus without a network function (`NDIS_ACT_BUS`) now also changes devnode packages in place, from its
  service loop, instead of restarting.
* After a veto, or when a restart is due, the replacement state stays in phase 3 and nothing more changes until the
  host starts again. `child_buses`, called from the start's `lookup`, clears it.
* A host stop during an in-place removal first lets the subtree removal finish (`native_ndis.c` UNLOAD_BUS polls
  `ndis_bus_host_service`; each IRP keeps its bound). Only then does the whole-tree removal begin.

### Remaining item: NdisIMQueueMiniportCallback's deferred path for module code

`ndis_nt_deferred_call` checks `ntimage_executable(host image, routine)`. Since round 32, `native.c` always gives the
host image the host's module set, including images loaded later into the running host. `ntimage_executable` then
accepts the code of any module (`ntimage.c`: "Executable code of this image or of an export driver in its module
set"). So the deferred path already serves an intermediate driver loaded as a module, and no code change is needed.
The test `r33b_deferred.inc` shows it: a module routine is refused without the module set and queued at
DISPATCH_LEVEL (NDIS_STATUS_PENDING) with it. The held-image check (`ndis_nt_pending_in`, "queued miniport
callback") keeps that module loaded while the callback is queued.

### Runtime runs to name

* `ndis-bus-removal-order-runtime`: a bus driver whose devnode reports a removal relation; the serial log shows the
  QUERY_REMOVE/RemovalRelations/REMOVE sequence and, with a veto, CANCEL_REMOVE in reverse order. No pack driver
  reports removal relations; this needs a test driver.
* `ndis-devnode-driver-update-runtime`: a devnode bus package replaced in Device Manager while a sibling network
  child runs. Expected: "bus driver ... leaves devnode ... in place", then the old DriverUnload and "held driver image
  was unloaded", then "bus driver ... loaded into the running host", with the network adapter's traffic uninterrupted.
* `ndis-devnode-driver-update-network-below`: the same with the network child below the devnode. Expected: "the
  network device lies below the bus driver's devnode; the host restarts".
* `ndis-devnode-selection-runtime`: a network package and a bus package naming one devnode ID with different
  DriverVer dates. The newer one drives it.

### Round 33 follow-up (lead, decision 3c: "restart that device alone")

**The network child below a replaced devnode restarts alone, in the same host.** Before, the host restarted. Now
the in-place removal queries the network child like any devnode; QUERY_REMOVE does not halt the miniport. Before the
child's IRP_MN_REMOVE_DEVICE, the removal waits (`bus.net_halt_wanted`) while the installed worker halts the miniport
in the running host. This is what NDIS does on that REMOVE: ReactOS 0.4.15 `drivers/network/ndis/ndis/miniport.c`
`NdisIDispatchPnp` → `NdisIPnPRemoveDevice` → `NdisIPnPStopDevice` → MiniportHalt, after the protocols are unbound.

* The halt reuses round 32 agent H's single-adapter halt (`admin_halted`, `ndis_mp_halt`): the protocols are
  unbound first, and the adapter leaves the binding engine. The netif goes down with the reason
  `child_device_restarting`. The wait is bounded by NDIS_BIND_PENDING_US plus 2 s; a halt that does not end stops
  the host as a contained fault ("child-halt-hang").
* Then `ndis_bus_net_halted` releases the wait: NDIS leaves the child's stack and the REMOVE goes on.
* After the replacement the bus host is ENUMERATED with no child (`rebind`). Once the new driver's walk has ended,
  `ndis_bus_host_rebind` and `ndis_bus_host_poll` select the child from the tree again, as at the host's start. Then
  come NDIS's AddDevice (`ndis_bus_host_attach`, with Setup's registry values), IRP_MN_START_DEVICE with the child's
  resources, and MiniportInitialize on the kept driver registration (`ndis_mp_readapt`). The netif comes back up.
* No matching device, a failed START or a failed MiniportInitialize is the child's own problem, shown in Device
  Manager. The function's bus driver, sibling devnodes and the host keep running.
* Deviation, recorded: Windows also unloads the miniport driver after its last device and runs DriverEntry again for
  the new device. Here the driver's registration stays in the host, as agent H's in-host restart keeps it, and
  DriverEntry does not run again.
* NDIS's QUERY_REMOVE protocol notification (NetEventQueryRemoveDevice, through which a protocol could veto) is not
  modelled; the child's own stack answers QUERY_REMOVE.

**A devnode whose stack a queued removal took gets the new driver.** This covers a child bus devnode that failed
AddDevice (code 31) or START (code 10). It now keeps its devnode's PDO reference (`pdo_held`). When its bus package
is replaced, the devnode is reset and the walk tries the new driver on it, as Windows does. The reference goes with
the devnode: at a removal, or when the devnode disappears (DNF_DEVICE_GONE). The network child's queued removal is
unchanged (round 28: its reference goes at once).

**A host stop during a replacement.** `native_ndis.c` UNLOAD_BUS lets the in-place removal finish first; each of its
IRPs keeps its bound. A host test now covers this (`r33b_native.inc`).

Runtime run to name: `ndis-devnode-driver-update-network-below`. Expected log lines, in order: "the network device is
removed with its parent bus device; its miniport halts", "bus driver ... leaves devnode ... in place", then the old
bus driver's unload, then "bus driver ... loaded into the running host", then "the network device runs again on its
new bus device". The host never restarts.

## Round 33: components (lead decision 5): settings under their owner, the two-package transaction, Have Disk, list boxes

### Sources

* Microsoft, "INetCfgComponent::RaisePropertyUi" and "Displaying and Changing Properties": RaisePropertyUi creates the
  notify object of the component it is called on; that object writes that component's settings.
* ReactOS 0.4.15 `dll/win32/netcfgx/inetcfgcomp_iface.c` (`CreateNotificationObject`, `OpenParamKey`:
  `Services\<bind name>\Parameters`, the component's own key) and `netcfg_iface.c` (`EnumClientServiceProtocol`).
* Microsoft, "INetCfgClassSetup::SelectAndInstall": the Select dialog of the class; the selected component is installed
  in the same write-locked INetCfg session and applied with it (INetCfg::Apply).
* Microsoft, "SetupDiSelectDevice" / "DIF_SELECTDEVICE" (`DI_SHOWOEM`: the "Have Disk" button) and the Windows 98
  Resource Kit, chapter 17 ("Installing Network Components": Network > Add > component type > Have Disk, "Install From
  Disk", "Copy manufacturer's files from:", then the disk's own "Select Network Protocol" list; read in
  `build/rskt`).
* Windows 98 "Select Network Component Type" and "Select Network Protocol/Client/Service/adapters" dialogs: list boxes with
  OK/Cancel (Add... and a Description box for the component type) (Resource Kit chapter 17 figures).

### Settings recorded under their owner (5b)

* `ncx_ops.owner` (`apps/ndhelper/netcfg.h/.c`): `component_property_ui` names the other component (its NetCfg
  instance GUID) before creating its notify object and returns to the session's own component after releasing it,
  for both NCRP_QUERY_PROPERTY_UI and NCRP_SHOW_PROPERTY_UI. `ndhelper.exe` (`n_owner`) sends it to the REGISTRY broker
  as `W32R_CAPTURE_OWNER` (index 3 of `W32R_DRIVER_CAPTURE`, 16-byte GUID or none; `sdk/win32/include/w32/server.h`,
  ABI row added).
* The capture session (`apps/registry/driver_pack_capture.c`) keeps owner segments: at the switch it records the view's
  net changes, at the switch back (or END) the objects whose state changed meanwhile are that component's (their latest
  state). END now keeps the net changes, builds the run's record without the other component's changes (except below the
  run's own private keys: device, service, event-log, binding and virtual-slot keys stay the run's), and reports the other
  component's instance GUID in reply bytes 16-31 (zero: none). A second other component refuses END (`-EXDEV`).
* EXECUTE splits the changes (`rb_ndp_capture_split`): the other component's package (its re-staged INF-only package,
  the companion) receives what its object wrote and what lies below its own service, event-log, binding and slot keys;
  over its installed configuration (the installed record's private values relative to its INF, as the round-32
  reconfiguration view holds them) and with its captured global effects carried. Without that package
  (`rb_ndp_capture_take`, an older caller) a run with another component's changes is refused (`-EXDEV`), so its
  settings are never recorded under the wrong package.
* The Control Panel (`apps/control/main.c`): `coinst_capture_ended` keeps the GUID; `companion_restage` finds the installed
  component with that GUID (`dp_component_by_guid`) and re-stages it from its store copy (`dp_preview_installed`); the
  EXECUTE upload carries it after the initiator's (`RB_NDP_COMPANION`, `companion_input`).

### The two-package SYSTEM transaction

* Upload (`sdk/private/registry_protocol.h`): mode-word bit `RB_NDP_COMPANION` (0x100); header words 16, 20, 24, 28 are
  then the initiator's root length and the companion's manifest, sources and root lengths.
* Kernel (`src/kernel/fs/sysvc_drivers.c`, private call 99, `sdk/private/ndis_store.h`): `NDS_COMPANION` (15) after an
  installation's OPEN. With flags `NDS_OLD2` it finds and freezes the companion's installed record (`NDS_READ` which 3);
  with flags 0 it stages the companion (`<package>.stage`, which 2), re-checking that the frozen record is unchanged.
  Snapshot flags `NDS_NEXT2` (64), `NDS_OLD2` (128). The companion is a component package: the reconfiguration of an
  installed one with exactly the same files and destinations (its owned-file record `files.ndp` and originals are
  carried, verified byte-exact, into the stage at SEAL: the destination files stay owned and nothing on disk changes),
  or a fresh one without file effects; any other companion is refused (`-EXDEV`) before any change.
* Checkpoint NDJ2 (`apps/registry/driver_pack_checkpoint.c`, `sysvc_drivers.c checkpoint_selection`): version 2, words
  44/48/52 the companion's staged and installed manifest lengths and its plan length; they follow the initiator's plan.
  `NDS_CHECKPOINT_MAX`/`RB_NDP_CHECKPOINT_MAX` grow by two manifests and one plan. NDJ1 is read as before. BEGIN stays
  version 3: the companion's identity is bound by the checkpoint hash BEGIN already carries.
* REGISTRY participant (`apps/registry/driver_pack.c`): `rb_ndp_prepare_companion` prepares the companion's plan on a
  detached view with the initiator's plan applied (its own owner; its installed ledger's user must be one the
  participant holds), `rb_ndp_checkpoint_companion` adds it to the checkpoint, `rb_ndp_apply_checkpoint` replays: the
  companion's plan undone, the initiator's forward or backward, then (forward) the companion's, so an object both change
  (a shared parent key) replays correctly from any cut. Recovery at REGISTRY start uses it (`apps/registry/main.c`).
* APPLY (`sysvc_pack_live`): after the initiator's ownership binding, the companion's (ledger from plan 2,
  `bound2.ndp`, barriers `companion-ownership-prepared/-unlinked/-published`, its staged `config.ndp` re-bound to the new
  seal); after the initiator's namespace switch, the companion's (`companion-previous-detached`, `companion-published`).
  COMMIT checks both folders. Recovery (`journal_recover`, BEGIN v3 with NDJ2) loads both companion records from the
  checkpoint and rolls the companion back or finishes it with the same decision (`companion-recovered-commit/-rollback`);
  a stage left before BEGIN is found through `new2.ndp`.

### Have Disk inside SelectAndInstall (5a)

* `ndhelper.exe`'s Select dialog has Have Disk (button 3). It writes `havedisk.req` (`CiukiOS-HaveDisk 1`, the class) in
  the private folder (temporary file, then MoveFile) and waits for `havedisk.ans` (no deadline: the Control Panel's
  Cancel ends the helper). The answer holds the chosen component's I lines, or CANCEL, then END; a cancelled answer shows
  the Select dialog again. With no prepared component the dialog asks whether to install one from a disk.
* The Control Panel's worker (`driver_pack_coinst.c run_helper_in`, ops `wait_step`, `read_file`, `have_disk`) serves the
  request between 50 ms wait steps; `main.c coinst_have_disk` wakes the window (`pack_havedisk_pending`), which stacks
  "Install From Disk" and the location's "Select Network <class>" list on the progress dialog
  (`driver_pack_ui.c havedisk_*`), previews the chosen model (`pack_preview_component`) and answers
  (`pack_havedisk_answer`). The answer lines are `dp_havedisk_answer`: a protocol, client or service its own line (its
  instance GUID, service and Parameters key), a virtual adapter one line per pre-assigned slot of the protocol that asked.
  The chosen package becomes the transaction's companion (fresh: installed with the component that asked, in one
  transaction).

### List boxes (5c)

`netc_choice.h` replaces round 32's paging: every choice of the Network panel is a list box in a dialog (form dialog,
list control `CP_NETC_LIST`): "Select Network Component Type" (Client, Adapter, Protocol, Service with a Description
line; Add...), the location's models ("Select Network Protocol", "Client", "Service", "adapters"; OK, then the preview
with Install/Back/Cancel), Remove and Properties (every installed component), the bindings (`<component> -> <adapter>`
for every adapter, then All adapters). A double click is OK. New IDs `CP_NETC_MODELS` 1466, `CP_NETC_LIST` 1467,
`CP_NETC_HAVEDISK` 1468, `CP_NETC_HAVEMODELS` 1469 (`apps/control/control.h`).

### Tests

* `tests/host/ndis/registry_participant_test.c owner_capture` (required line "PASS fx-ndis round 33 settings recorded
  under their owner"): segments, END's GUID, take refused, split with the wrong/no companion refused, the records (the
  other component's Parameters and global value; the initiator's own key kept), over the installed configuration, the
  records apply; two other components refuse END.
* `tests/host/security/ndis_transaction.inc test_joined_ndis_companion` (required in `test_system_services.py`): the real
  broker, call 99, FAT store and CRG hives: a NetTrans component with a DIRID 12 driver installed, then the miniport's
  installation carrying it as companion, at 11 cuts (none, companion ownership, previous detached, published,
  files-applied, apply-durable, commit-durable, recovered-commit, companion-recovered-commit, journal-retired), recovery,
  both records or neither, the owned files carried, a fresh companion with file effects refused before any change.
* `tests/host/ndis/netcfg_test.c owner_and_disk` (owner bracketing, Have Disk request/answer codec);
  `coinstall_run_test.c have_disk_run` (served between wait steps, answer written, cancel) and `choice_list`;
  `tests/host/desktop/device_manager_test.c netc_lists` (the list boxes through the real toolkit, four new pinned frames).
* `tests/host/test_devices.py`: `-idirafter sdk/win32/include` for `voodoo_settings.inc`'s `w32/server.h` (the include
  fix); `ndp_notify_helper` inline in `package.h` (the fixtures link `driver_pack_ui.c` without `package.c`); the full-tree
  assertion corrected (round 27's "Other devices" row and round 31's reserved rows).

## Round 33: the non-PCI device path (ISA PnP, ACPI/PnP BIOS, legacy ISA) and the Configuration Manager

Lead decision 6 of round 33: open the non-PCI device path for NDIS (ISA PnP and legacy ISA network cards of
Windows 98 class machines, and `smcirda.sys`'s `*SMCF010`), following the Windows 98 Configuration Manager model
for resources.

### Sources

* Windows 98 Resource Kit (`build/rskt`): ch. 28 "Configuration Manager" (`wrkc28_6.htm`: enumerators report
  devices and requirements, the I/O, memory, IRQ and DMA arbitrators allocate without conflict, the driver is told
  the result); ch. 24 "Configuring Device Settings" (`wrkc24_3.htm`: legacy devices have fixed settings found by
  Setup or Add New Hardware; Resources tab, "Use automatic settings", "Change Setting", basic configurations,
  "Conflicting device list"); ch. 15 (`wrkc15_7.htm`: Resources tab of a network adapter, `#` current and `*`
  conflicting values, "Specifying the Driver Type"); ch. 14 (`wrkc14_3.htm`: "To install a driver for a legacy
  network adapter" through Add New Hardware); appendix C (`wrkappc_6.htm`: `[Logical Configuration]` sections,
  "For each entry, Setup builds binary logical configuration records and adds these to the driver section of the
  registry").
* Microsoft "INF LogConfig directive"
  (<https://learn.microsoft.com/windows-hardware/drivers/install/inf-logconfig-directive>, copy
  `build/codex/r33/e/inf-logconfig-directive.md`): ConfigPriority values, IOConfig Type 1/Type 2 ranges, decode
  masks 3ff/fff/ffff/0, attribute M, MemConfig attributes and the 4K default alignment, IRQConfig L/LS, DMAConfig
  D/W/N/M; "the LogConfig directive under a DDInstall section is ignored for PnP devices".
* Windows SDK `shared/cfg.h` (`LCPRI_*` values, `CM_PROB_*` codes; copy `build/codex/r33/e/winsdk_cfg.h`);
  Microsoft "CM_Add_Empty_Log_Conf" (the priority names and order).
* ReactOS 0.4.15: `drivers/bus/isapnp/pdo.c` (`IsaPdoQueryId`: device ID `ISAPNP\<card>[_DEV<LDN>]`, hardware IDs
  that and `*<logical device>`, compatible `*<compatible ID>`, instance the serial number),
  `drivers/bus/isapnp/isapnp.c` (CM descriptors of ISA PnP resources: `CM_RESOURCE_PORT_IO` with the 10- or
  16-bit decode flag, latched exclusive interrupts, `CM_RESOURCE_DMA_8`, `CM_RESOURCE_MEMORY_24`, InterfaceType
  `Isa`), `drivers/bus/acpi/buspdo.c` (`ACPI\<HID>`, `*<HID>`, compatible `ACPI\<CID>`, `*<CID>`),
  `sdk/include/xdk/cmtypes.h` (`INTERFACE_TYPE`: Isa 1, PNPISABus 14; `CM_RESOURCE_*` flags),
  `sdk/include/ddk/ndis.h` (`NdisInterfaceIsa = Isa`, `NdisInterfacePNPISABus`), `dll/win32/setupapi/install.c`
  (LogConfig is a FIXME there: no ReactOS code to port; the Microsoft page is the specification). Copies in
  `build/codex/r33/e/`.
* Windows 98 SE INFs (`/home/peronslayer/Desktop/CiukiOS/build/win98se/inf`, owner's media, ignored input):
  `netnovel.inf` (`[*pnp80D6.LogConfig]`, `HKR,Ndi\Install,ndis3,,"ne2000.ndis3"`), `netel5x9.inf`
  (`ISAPNP\TCM5090`), SCSI INFs (`ISAPNP\ADP1522_DEV0001`), 52 network INFs with `resc` parameters
  (`HKR,NDI\params\IOBaseAddress,resc,1,02,00,00,00`: 1 memory, 2 I/O, 3 DMA, 4 IRQ, the Windows 9x
  `ResType_*` codes).
* The owner's pack: `UIU/netX500.inf` (Cisco Aironet ISA, `ISAPNP\AWL2500`..`AWL4800`, `[ISA.LogConfig]`,
  BusType 14/1), `Driver/D/A0500/IRDASMC.INF` (`*SMCF010`, Infrared class, BusType 14).

### The Configuration Manager model (`src/kernel/ndis/isa_cm.c`, freestanding)

* **Requirements.** A device's logical configurations: the INF's LogConfig sections (one basic configuration
  each, `ConfigPriority` default NORMAL; FORCECONFIG as config-type makes it priority 0; BASICCONFIG and
  OVERRIDECONFIG accepted), or an ISA PnP card's resource data (one configuration per dependent function, the
  independent entries in each; priority good/acceptable/sub-optimal as DESIRED/NORMAL/SUBOPTIMAL), each entry one
  resource with its alternatives. IOConfig Type 1 `start-end`, Type 2 `size@min-max[%align]` (max is the highest
  ending address; the alignment is the align-mask's lowest set bit; no mask: any byte for I/O, 4K for memory),
  decode masks 3ff (10-bit), fff (12-bit), ffff, 0 (positive), attribute M; MemConfig attributes R W C H F D (R
  and W together: read/write); IRQConfig `[L|S|LS:]` numbers, IRQ 2 recorded as line 9 (the AT bus's IRQ2 pin);
  DMAConfig `[D|W|N|M|A|B|F:]`, channel 4 (the cascade) refused. `PcCardConfig`/`MfCardConfig` are refused as
  fx-cardbus's; any other key (Windows 98 SE `nettpro.inf` has a stray line of asterisks inside
  `[*PNP8132.LogConfig]`) is ignored. Bounds: 16 configurations, 96 entries, 256 ranges per device (the Windows
  98 SE network INFs need at most 9, 19 and 16, measured).
* **Allocation** (`ndis_cm_allocate`), Windows 98's order: a forced configuration first (kept as set: it must
  describe one of the device's configurations and be free, otherwise code 12, never silently moved); then the
  boot configuration when nothing else holds it (its basic configuration named when it fits one); then the
  basic configurations by priority (ties in INF order), DISABLED and IMPOSSIBLE skipped; in an entry the
  alternatives in order, IRQ and DMA numbers ascending (the CM records them as masks, so the INF's listing order
  is not kept, as in Windows' binary records). Conflicts: another owner's claim, or another entry of the same
  configuration; a 10- or 12-bit decoder also conflicts through its aliases (every 0x400 or 0x1000 bytes up to
  0xFFFF; two aliasing decoders meet when their ranges meet modulo the finer step); shareable IRQs share only
  with shareable holders. The search is bounded (20,000 candidate steps). Results: code 12
  `CM_PROB_NORMAL_CONFLICT` when nothing fits; code 6 `CM_PROB_BOOT_CONFIG_CONFLICT` when a device with only a
  boot configuration (an ACPI node's `_CRS`) is held by another owner; code 27 `CM_PROB_NO_VALID_LOG_CONF` when an
  installed legacy device's recorded LogConfig no longer parses.
* **Resources tab** (`ndis_cm_value`): every possible value of an entry with its conflict flag (Windows 98 marks
  it `*`; the current value is the assignment's, `#`).
* **`resc` parameters** (`ndis_cm_resc_value`): NdisReadConfiguration of a Windows 98 `resc` parameter returns
  the allocated value of that type (I/O and memory base, IRQ and DMA number).
* **Resource lists** (`ndis_cm_resource_list`, `ndis_cm_partial_list`): one full descriptor, InterfaceType Isa,
  bus 0, descriptors as ReactOS isapnp builds them; `pnp_resources.c` accepts them and translates line L to
  vector 0x30+L at IRQL 27-L; the partial list is what NdisMQueryAdapterResources returns.
* **Persistent record** (`ndis_cm_record_write/read`): "CKCM" v1, flags (FORCED), the device ID, the assignment,
  an FNV-1a checksum over the whole record; any changed byte, wrong size or nonzero padding is refused. This is
  the content Windows 98 keeps as the device's ForcedConfig.

### Device identity (the IDs Windows' enumerators report)

* ISA PnP: device ID `ISAPNP\<card ID>[_DEV<LDN 4 hex>]` (the suffix when the card has several logical
  devices), hardware IDs that and `*<logical device ID>`, compatible IDs `*<compatible ID>`, instance the serial
  number. ACPI: `ACPI\<HID>`, hardware `ACPI\<HID>`, `*<HID>`, compatible `ACPI\<CID>`, `*<CID>`. PnP BIOS:
  `BIOS\*<ID>`, hardware `*<ID>`. Legacy: `ROOT\NET\<instance 4 digits>`, its hardware ID the chosen model's.
* Ranking (`ndis_isa_id_rank`, Windows 98): a hardware-ID match above every compatible-ID match, earlier IDs
  above later ones, case-insensitive; on `ndp_id_rank`'s scale (hardware matches above 16).
* Package device record (`ndis_isa_device_key`, `package.h` `NDP_DEVICE_NONPCI`): bus 0x100 (above every PCI bus
  number, so a PCI function never matches), slot the enumerator (1 ISA PnP, 2 ACPI, 3 PnP BIOS, 4 root);
  ISA PnP: function the LDN, vendor/device the card ID compressed, sub_vendor/sub_device the serial number; ACPI
  and PnP BIOS: function the firmware node, vendor/device the HID's EISA form (0xffff each otherwise); root:
  function the instance. `ndp_device_valid` accepts these in the manifest validation (revision 0, function up
  to 0xffff); `ndp_adapter_guid` keeps the 0x100 bus whole.
* Attempt record (`ndis_isa_attempt_id`, `keyed_attempt.h` `KATTEMPT_ISAPNP`): `ndisp<LDN><serial>`,
  `ndisa<node>`, `ndisb<node>`, `ndisr<instance>`, with the EISA vendor/product: keyed by the device's identity,
  not a slot or an I/O address.

### Kernel glue (`src/kernel/ndis/isa_kernel.c`)

* Candidates (`ndis_isa_enumerate`): ISA PnP logical devices of the shared enumerator (a new read-only accessor
  `audiomore_pnp_inventory_describe`, `isapnp_inventory.h`: card ID, serial, LDN, card's device count, IDs,
  current resources, resource options with their dependent function and priority, whether a native network
  client leases it); skipped when a native client leases it or when its current resources are another owner's
  (audio, a native driver): native drivers keep priority. ACPI devices of the firmware inventory with resources
  (`_CRS` as the boot configuration), skipped when another owner holds any of them (an SMC IrCC's SIR UART that
  the COM driver owns). PnP BIOS node calls stay disabled in `src/kernel/acpi/inventory.c`, so no `BIOS\` device
  is reported. Root (legacy) devices are kept across re-enumerations.
* Allocation (`ndis_isa_allocate`) against the registry (`ndis_isa_registry_busy`: every live claim of another
  owner; released and discovered entries do not count; quarantined ones do).
* Claims (`ndis_isa_claim`): every resource claimed, then activated; a claim failure releases the CLAIMED ones
  (no hardware touched), an activation failure quarantines all; `ndis_isa_quarantine` is the host's fault fence
  for the claims.
* Packages (`package_kernel.c` `ndis_package_nonpci`): the enabled, verified miniport packages on non-PCI devices;
  `ndis_isa_roots_from_packages` creates `ROOT\NET\<n>` devices from them with the recorded LogConfig;
  `ndis_isa_package_for` picks a candidate's package (its device record, then the best ID rank);
  `ndis_isa_attempt_key`.

### Importer (`apps/control/driver_pack.c`)

* `dp_parse_nonpci_media`: a Net INF on a non-PCI device, its ID lists ranked as a bus child's (Windows'
  identifier score); the package is the device's `NDP_KIND_MINIPORT`, named `<stem>-isa<slot>-<function>-<serial>`
  (two identical ISA cards keep two packages); a bus INF there is refused. `dp_instance_id` gives the non-PCI
  instance paths (`ISAPNP\EDI0216\00C0FFEE`, `ROOT\NET\0000`).
* `dp_parse_root_media`: Add New Hardware's manual path; the user's manufacturer (the undecorated models section)
  restricts the rows, as Windows 98's list does (Windows 98 SE `netnovel.inf` lists `*pnp80d6` under Novell and
  Linksys: by ID alone that is ambiguous).
* `LogConfig=` in the install section: each section checked with the CM's parser (`isa_cm.c`, linked into the
  Control Panel by `apps/desktop/build_desktop.py`; programs built without it record the text unchecked, the
  kernel checks it again) and recorded in the driver key as `HKR\LogConfig\<NNNN>`, a multi-string of its
  `Key=Value` lines (the text of Windows' records, not their binary layout).
* Windows 98's own network INFs: without a default `Ndi\Install` value, the `ndis3` driver-type install section
  runs (RK ch. 15 "Specifying the Driver Type": the enhanced-mode NDIS driver), so `netnovel.inf` installs
  `ne2000.sys`; a Windows 4 INF without `DriverVer` (Windows 98's own) is accepted with an empty version (NT INFs
  still need it).

### Measured

* Windows 98 SE INFs: 336 INF files, 494 LogConfig sections referenced, all parsed and allocated alone, none
  refused. Owner's pack: `UIU` 285 INFs, 89 sections, `Driver/D` 199 INFs, 55 sections, all parsed and
  allocated, 24 PC Card override sections counted apart (fx-cardbus).
* Windows 98 SE `netnovel.inf` "NE2000 Compatible" installs on `ROOT\NET\0001` (Novell chosen) with service
  `ne2000` and its LogConfig recorded.

### Not yet: the host for a non-PCI device

The isolated host, the installed worker and
the network interface are keyed on `struct pci_func` and on PCI INTx masking and bus-master disable for their
containment. The exact interface needed, in the order it can be built:

1. `struct ndis_native` (`native.h`): `bool nonpci; struct ndis_cm_assignment isa; struct ndis_isa_identity
   isa_id;`. With `nonpci` set: the `pci` service answers 0 bytes (NdisReadPciSlotInformation on an Isa adapter;
   HalGetBusData on a bus without configuration space returns 0); `ports` and `mmio` check the assignment's I/O
   and memory ranges instead of BARs; `resources` returns `ndis_cm_partial_list`; `n->ndis.bus_number` 0 and the
   `BusType`/`InterfaceType` keyword `Isa` (1) or `PNPISABus` (14); NdisReadConfiguration of a `resc` parameter
   answers `ndis_cm_resc_value`; an assigned 8237 channel is the system-DMA channel round 32's `sysdma.c` serves.
2. Interrupt containment without INTx: an ISA line is exclusive and latched (edge), so the host's mask step
   (`n->hardware->mask`, `ndis_native_pci_intx_mask`) becomes the PIC line mask of the claimed line
   (`irq_chain_remove` plus the line's mask in the IRQ layer) and the fence is `ndis_isa_quarantine` (no
   bus-master disable exists for an ISA card; a bus-master ISA card's DMA channel is masked at the 8237).
3. `installed.c`: `ndis_installed_start` also walks `ndis_isa_enumerate()` candidates with
   `ndis_package_nonpci`/`ndis_isa_roots_from_packages`/`ndis_isa_package_for`, allocates (`ndis_isa_allocate`;
   problem codes 6/12/27 shown, no start), claims with `ndis_isa_claim` instead of the BAR loop, keys the attempt
   record with `ndis_isa_attempt_key`, and starts the same `start()` path without `ndis_native_pci_decode`.
4. `netif_publish_external` and `pnp_place` take a device identity instead of `&n->pci` (the netif name of an ISA
   adapter, ACPI placement of an ACPI node).
5. Device Manager: non-PCI rows (`ciuki_device_record` from the candidate table, problem codes 6/12/27/14), the
   Resources tab (`ndis_cm_value`: `#` current, `*` conflicting, "Use automatic settings", "Change Setting"), the
   forced configuration stored as the device's CKCM record through the SYSTEM store, and the Add New Hardware
   wizard's manual network-adapter path driving `dp_parse_root_media`. These need a new kernel call (the next free
   number after 108 on main at that time; 107 stays reserved for fx-cardbus).
6. ISA PnP activation of a configuration other than the boot one (the enumerator writes the logical device's
   resource registers), and PnP BIOS node calls (disabled in `src/kernel/acpi/inventory.c`).


## Round 34: selection and the non-PCI runtime boundary

[The user-host Round 34 section](ndis-user-host.md#round-34-isa-host-contract-and-ans-capacity)
records the implemented ISA host, read-only call 109, eight-port ANS capacity
and the exact application/activation gaps. On a complete driver rank/date/
version tie the package enumerated first wins; there is no Net-class
preference, on a PCI function or a recursive devnode. Microsoft permits any
package on a full tie; enumeration order is the lead's deterministic choice
([driver selection](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/overview-of-the-driver-selection-process)).

The continuation removes the companion-package destination-file rejection.
Both packages are staged and verified before BEGIN. After the initiator's
file queue applies, the companion's queue is prepared against that result,
under `_ndp.transaction/files2`. This preserves package order for overlapping
CopyFiles/DelFiles, version checks, originals and INI/RenFiles effects.
The ordinary file planner and apply/undo implementation are reused, with
the companion's own seals, package directories and ownership inventory.

The second queue's plan, sources and originals are flushed before a
`ready.tmp` marker is renamed to `ready.ndp` and flushed; only then can its
destination mutations start. Recovery without this marker has no second
queue to undo. With it, recovery validates the seal and reverses the second
queue before the first. COMMIT remains the single decision for registry,
both file queues and both namespaces. Cleanup retires both queue journals.
There is no companion-file `-EXDEV` rule. The durable-cut tests include
fresh companions and two packages writing the same destination.

This implements the existing Round 9 transaction contract and the
[SetupAPI copy queue semantics](https://learn.microsoft.com/en-us/windows/win32/api/setupapi/nf-setupapi-setupcommitfilequeuea),
alongside the Resource Kit's `wrkappc_6.htm` INF installation effects.
It does not claim that Windows' installer provides CiukiOS's crash-atomic
multi-package store; that is the approved CiukiOS transaction boundary.


## Round 34 continuation: editable ISA resources

The Resource Kit chapter 24 (`wrkc24_3.htm`, Resources / Use automatic
settings / Change Setting) and chapter 28 (`wrkc28_6.htm`, enumerators and
resource arbitrators), read from the owner’s read-only kit, define the UI
and allocation order. Microsoft’s [LogConfig reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-logconfig-directive)
defines configuration priorities, ranges and manual jumper changes.
[Linux ISA PnP](https://github.com/torvalds/linux/blob/master/drivers/pnp/isapnp/core.c)
provides the hardware programming reference; [Linux PnP BIOS calls](https://github.com/torvalds/linux/blob/v6.12/drivers/pnp/pnpbios/bioscalls.c)
distinguishes current and nonvolatile boot nodes.

Call 109 retains its existing read-only 1,600-byte inventory record. A
separate exact-size versioned Resources request selects the device by its
complete package key. It reads configurations and individual candidate
values, validates conflicts, and saves forced or automatic settings through
SYSTEM with administrator authorization. Saving never retunes a live card:
the current tuple remains owned until its orderly stop or restart. The UI
reports the restart requirement. The stored CKCM is scoped to the complete
identity (including the ISA PnP serial), with two independently checksummed,
sequence-numbered slots so a torn replacement preserves the previous slot.
Boot applies the newest valid slot before the allocator claims resources;
an invalid forced tuple reports a conflict rather than silently moving it.


The implemented Resources record is `ciuki_isa_resources` (484 bytes),
selected by exact size on call 109. The existing inventory layout and
version are unchanged. STATE/CONFIG/VALUE are read-only; SAVE/AUTOMATIC
require a live administrator or SYSTEM subject. The kernel checks the full
identity, pins it across sleeping store work, verifies every descriptor and
checks conflicts including intra-device aliases. The selected alternative's
attributes travel with its value. Own active claims do not mark a current
value as conflicting; quarantined claims still do. Settings filenames
`isa-*.ckcm` are sealed privileged boot inputs in the existing security
policy, including on the native folder layout. Each 424-byte CKCS slot
contains a version, monotonic sequence, full device key, CKCM payload and
whole-record checksum. A failed store does not publish an in-memory setting.
A complete newest valid slot wins after restart; torn slots never provide a
partial tuple. No live hardware reconfiguration is performed by the dialog.

The ISA PnP activation bridge now validates all claims against one complete
dependent configuration before programming the logical device. It supports
the specification's eight port, two IRQ, two DMA and four memory descriptor
registers. Both 24-bit and 32-bit memory banks retain their actual address
width; the parser preserves the descriptor-bank bit in private option
metadata. Snapshots retain the hardware registers and the enumerator's
resource arrays until byte-exact restore succeeds. Failed readback retains
the lease for the existing containment/restore path. This is host fixture
and target compile evidence, not a physical-card result.

Hardware programming source: original **Plug and Play ISA Specification
1.0a**, sections A.3.1 and Tables A-2 through A-4 ([original specification mirror](https://ethw.org/w/images/7/7f/PNP-ISA-v1.0a.pdf)),
and the pinned Linux v6.12 ISA PnP parser. The first memory descriptor selects
the register bank; mixing 24-bit and 32-bit descriptors is invalid. The
memory control register selects length versus upper-limit interpretation;
fixed naturally aligned windows may omit programmable length registers.
The generic bridge also reconstructs boot range lengths from a complete
matching descriptor set instead of granting Linux's base-only readback as
one-byte I/O/MMIO windows. If no complete set matches, CM allocates and
programs a whole tuple; raw boot bases still protect native owners.

Still separate work at the part-3 boundary: ACPI `_PRS`/`_SRS` resource application, PnP BIOS
Get/Set System Device Node transport, secondary IRQ delivery, full non-PCI
update/removal and Add New Hardware application flow, the IrDA protocol
path, and the NDIS 3 full-MAC VxD host. The Resources and ISA PnP tests do
not discharge any of those items.

Memory control follows the selected descriptor's information byte: 8-bit,
16-bit, either 8/16, or (32-bit descriptors only) 32-bit data access. The
programmed control value is read back while preserving its read-only
length/upper-limit bit (ISA PnP Tables A-3/A-4). Snapshots access only the
advertised memory bank; PIO-only clients do not read or write either bank.
Snapshot storage is charged to MM_NET and freed after successful restore.

ISA PnP section 6.2.2.5 encodes DMA transfer capability as 00 = 8-bit,
01 = 8/16-bit, 10 = 16-bit. The CM requirement retains channel-dependent
width for a dual-width descriptor; assignments and driver resource lists
contain the concrete width of the selected AT DMA channel. Section 4.6.2
requires CM line 9 to be programmed as ISA pin 2 when the descriptor names
pin 2, and requires unused memory base and limit registers to be zeroed.
These are deterministic programming rules, covered by the host card model
([original specification](https://www.osdever.net/documents/PNP-ISA-v1.0a.pdf)).
Section A.3.1 defines the range-length registers as an address comparator
mask, not a byte count: a 64 KiB decode uses `FF00` in the 24-bit bank.
The bridge writes `~(length - 1)` in range mode, with a naturally aligned
power-of-two window; upper-limit mode writes the exclusive end address.

### Round 34 continuation: ACPI resource methods

Research checked against [ACPI 6.5, 6.2.2, 6.2.12 and 6.2.16](https://uefi.org/specs/ACPI/6.5/06_Device_Configuration.html)
and [Linux v6.12 pnpacpi](https://github.com/torvalds/linux/blob/v6.12/drivers/pnp/pnpacpi/core.c),
`pnpacpi_set_resources`/`pnpacpi_disable_resources` and
[`rsparser.c`](https://github.com/torvalds/linux/blob/v6.12/drivers/pnp/pnpacpi/rsparser.c):
enumerate present nodes, distinguish enabled `_CRS` from possible `_PRS`,
apply `_SRS` before driver start, and use `_DIS` when disabling a configurable
node. `_SRS` must retain the descriptor shapes, lengths and order of `_CRS`,
including the IRQ flags byte and opaque vendor descriptors. Independent
resources occur in every alternative; separate dependent groups form a
Cartesian product. Re-read `_CRS` and `_STA` before accepting the change.

The repository previously had only the eight-resource inventory projection
and treated firmware activation as success without executing any method.
The private CM bridge now needs the complete raw templates, not that lossy
projection. Cache the templates during discovery; execute changes only in
the existing ACPI worker, using its budgets and region authority. Preserve
the original enabled state and exact template for restoration. Failed or
unverified firmware changes retain ownership for containment; no false
activation success or new panic path is permitted. These are implementation
details of the approved ISA lifecycle, not new hardware qualification.

The ACPI implementation (`acpi/device.c`) caches complete templates during
discovery and serializes `_SRS`, `_STA`, `_CRS` and restoration with the
power worker. A disabled node's inactive `_CRS` values are ignored, while
its descriptor shapes remain usable. Configuration methods borrow unowned
SystemIO bytes through generation-checked registry claims for that operation;
native owners cannot be displaced. These temporary PIO claims are released
only after the worker leaves AML; an uncertain operation quarantines them.
Memory and PCI authority retain their existing policy. A terminated ACPI
namespace cannot be used to activate a device from a stale inventory row.

PnP BIOS research: [Plug and Play BIOS Specification 1.0A](https://www.osdever.net/documents/PNPBIOSSpecification-v1.0a.pdf),
the upstream Linux [`pnpbios.h`](https://codebrowser.dev/linux/linux/drivers/pnp/pnpbios/pnpbios.h.html),
[`bioscalls.c`](https://codebrowser.dev/linux/linux/drivers/pnp/pnpbios/bioscalls.c.html)
and [`core.c`](https://codebrowser.dev/linux/linux/drivers/pnp/pnpbios/core.c.html).
The implementation validates the installation structure and node streams,
uses functions 00h/01h/02h, and distinguishes current (control 1) from boot
(control 2). Current-node readback is required after Set Node; a boot-only
node cannot be silently reconfigured live. The private real-mode broker
serializes with input, APM and video, preserves the existing reserved video
work area and faults only its PnP family. The temporary backup costs 16 KiB
charged to MM_NET. A node larger than the existing 16 KiB real-mode work
area fails with ENOMEM; the low-memory reservation has not been enlarged.
The node manager has host execution evidence over a modeled broker; the
real-mode broker has target compile evidence only. PnP event notification,
device IRPs, live rebalance and orderly removal integration remain separate
implementation work.

The Resources value dialog marks the actual live tuple with `#`, obtained
using call 109 action `CIUKI_ISA_RES_CURRENT` (6), independently of the
pending forced configuration. This adds a constant, with its ABI oracle
row; it does not change either copied record's layout.

The raw Memory24 alignment is a byte increment, unlike its base/length
fields, which use 256-byte units. A zero alignment means 64 KiB
([ACPI 6.5 6.4.3.1, Table 6.40](https://uefi.org/specs/ACPI/6.5/06_Device_Configuration.html#bit-memory-range-descriptor)).
The codec must preserve that distinction; shifting the alignment by eight
would skip legal configurations. The firmware encoder also rejects a
tuple whose immutable decode/width attributes cannot be represented by
the retained template before invoking a method; a later readback mismatch
must not be used to discover a predictable encoding failure.


### Round 34 continuation: ISA Resources and manual adapter installation (2026-12-03)

The application follows the Windows 98 Resource Kit, chapter 24, “Configuring
Device Settings” (`wrkc24_3.htm`, the owner's read-only extracted media): select
a resource, clear Use automatic settings, choose Change Setting, inspect conflict
information and choose a value. Chapter 14, “Installing Network Components”
(`wrkc14_3.htm`), routes legacy adapters through Add New Hardware and describes
manufacturer/model selection. The
[Microsoft LogConfig reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-logconfig-directive)
defines alternative configurations and the distinct DMA widths, IRQ modes,
I/O decode and memory attributes; these are part of a setting, not just its base.

`apps/control/isa_resources.inc` now presents the complete VALUE enumeration in
a scrollable value list. `#` marks an exact match to the live CURRENT tuple,
including flags; `*` marks a conflict. IRQ sharing/trigger, DMA width/master, I/O decode and memory access/cache
attributes are named, with every alternative’s complete attributes retained. Cancel changes no assignment. Save/Apply reports a required
restart only when the kernel returns RESTART; a successful live change reports
that it applied, and CURRENT is read again for later value selections. A
non-PCI device with a pending resource restart has Code 14 and a Restart
Computer action on its General view, while Resources remains accessible.

Add New Hardware's manual Network adapters page offers Have Disk. Each INF's
manufacturer/model rows are read with the same Windows 98 section preference
as installation, without a model-count cap. Identical IDs under different
manufacturers remain separate choices. `dp_parse_root_media` prepares the chosen
model on a free ROOT\NET instance, `dp_preview_root_media` uses the ordinary
file hashing and Insert Disk path, and the ordinary SYSTEM package transaction
installs it. The root instance is checked against the sealed package store and
the boot's devnodes. Non-PCI packages' trusted staged reparse uses their
MatchingDeviceId and chosen model table; a numeric ISA key is never treated as
a PCI ID. Device Manager Update Driver, transactional Remove and live
Disable/Enable use the same paths for non-PCI adapters as their PCI counterparts.

Host verification: `DeviceTests.test_applets_and_renders` passed under ASan and
UBSan with all 60 existing render pins unchanged, including new Resources
selection/cancellation/attribute and live-versus-restart assertions and a manual
Have Disk install selecting the last of twelve model rows. The native main.c
fixture `DeviceTests.test_native_readonly_log_io` passed. The importer fixture
passed ASan and UBSan on a synthetic root package and the owner's read-only
Windows 98 SE `netnovel.inf`: all manufacturer rows, duplicate `*PNP80D6` IDs,
the Novell selection and the trusted staged reparse. These are host observations;
no QEMU, image or hardware run was performed for this application change.
