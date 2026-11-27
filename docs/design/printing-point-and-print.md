# Windows 98 Point and Print (fx-pointprint)

Status: accepted with the Round 2 amendments of
[fx-pointprint](../directives/fx-pointprint.md). Implementation and acceptance
coverage are recorded below; acceptance of the design is not runtime evidence.

## Scope and reference behavior

Connecting a shared printer must discover its Windows 95/98 driver, obtain
consent, copy and install that driver, create the printer, and print through
the installed driver. Add Printer > Network printer, opening a shared queue,
and dragging it into Printers enter the same operation. Reopening an installed
connection opens its queue. Browsing alone never downloads or executes code.
The existing native Text, PostScript and PCL drivers remain valid choices in
the manual missing-driver branch; selecting one is not automatic installation
of the server's Windows driver.

Research read before drafting:

| Reference | Relevant evidence |
| --- | --- |
| R1. Microsoft Windows 98 Resource Kit, chapter 11, `wrkc11_1.htm`, “Standard Installation Using the Add Printer Wizard”, “Remote Installation Using Point and Print”, Windows 98/NT/NetWare server subsections, “Installing a NetWare Printer with Point and Print”, and “Printer Drivers” | Describes driver files, model-only discovery and pointers to another server; Windows 98 peer settings, NT model-name fallback, NetWare bindery/NDS configuration, System-directory installation and the universal driver/minidriver model. |
| R2. Same book, chapter 27, `wrkc27_2.htm`, “Verifying Digital Signatures on Drivers” and “Signature Checking on Drivers” | Signature policies 0, 1 and 2 respectively allow, warn, or block drivers that fail signature checks. Blanket rejection of unsigned drivers is not the only Windows 98 behavior. |
| R3. [Microsoft KB Q203604, How to install printer drivers from a network print server](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/203/604.HTM), Microsoft-authored archival copy | Covers Windows 95/98/98 SE/Me clients: DRIVER_INFO_3 discovery, keep/replace conflicts, local driver directory, file copying, AddPrinterDriver and AddPrinter. NT's Win9x files are in `\\server\print$\win40\0`; remote GetPrinterDriverDirectory is unavailable on those clients. |
| R4. [Microsoft KB Q142667, How to Share a Windows 95 Printer Driver in Windows NT 4.0](https://techshelps.github.io/MSDN/KB/Source/winnt/q142667.htm), Microsoft-authored archival copy | The server must have a separately installed Windows 95 driver set; MSPRINT.INF and distribution files are installation inputs. An NT driver is not a Win9x client driver. |
| R5. [Microsoft MS-RPRN, RpcGetPrinterDriver, opnum 11](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rprn/00d91852-785d-42e4-a774-b1d96361b0ce) and [method table](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rprn/700f007d-72b7-4b44-9517-56569704bb8d) | Defines the typed remote driver query and printer-handle lifetime. Use the period-compatible subset, not modern package installation RPCs. |
| R6. [Samba upstream rpcclient manual, getdriver/getdriverdir](https://www.samba.org/samba/docs/current/man-html/rpcclient.1.html) | The environment identifier for Windows 95/98 is `Windows 4.0`. |
| R7. [Novell, Setting Up Network Printing with Client 32 for Windows 95](https://support.novell.com/techcenter/articles/ana19961107.html), “Using Point-and-Print for Network Printers” | Bindery/NDS setup associates model and driver location; clients need read/scan rights. Printer settings require local adjustment. The Microsoft and Novell client configurations are distinct. |
| R8. [Microsoft, Introduction to Point and Print](https://learn.microsoft.com/en-us/windows-hardware/drivers/print/introduction-to-point-and-print) | General download/install terminology. Its current queue-associated DLL/configuration description is not proof of Windows 98 NT-settings import or modern policy requirements. |
| R9. [Microsoft, Installing a Printer, Windows 95 Resource Kit](https://techshelps.github.io/MSDN/DNWIN95/HTML/S65E6.HTM), Microsoft-authored archival copy | INF installation and printer registry state are shared with the Add Printer wizard. |

R1/R2 were read from the owner's read-only extraction at
`/home/peronslayer/Desktop/CiukiOS/build/rskt`. Do not copy the book or original
driver payloads into the repository. The local book is the period behavior
reference; modern protocol documents describe encodings, not replacement UX.

Two distinctions matter. “Windows 95/98” is the user-facing driver family;
`Windows 4.0` is its protocol environment. Also, R1's NT model-only path
uses the client's Windows installation source and does not import NT printer
settings. R3 additionally documents servers with downloadable Win9x files.
Implement both outcomes; absence of a downloadable set must enter source/model
selection, not pretend that an NT binary is compatible.

## Repository comparison

| Existing implementation | Consequence for round 2 |
| --- | --- |
| `apps/printers/main.c`, `wizard_kind`, `printer_add_requested` and FINISH handling | There is already a `--network=` entry and an explicit manual-driver prompt. Replace the unconditional missing-driver assumption with discovery; preserve honest fallback and the worker/UI split. |
| `apps/libprint/print.h`, `cp_config`/`cp_job`, `enum cp_driver` | Fixed records currently identify three native renderers. A downloaded package needs its own identity and a job-pinned version; it cannot be encoded as an existing PCL/Text enum value. DOS also consumes these records. |
| `sdk/win32/gdi32/printing.c`, `driver_info`, `driver_record`, `add_printer`, `driver_directory` and `gdi_printer_create` | Driver reporting and GDI DCs currently use “CiukiOS native”; driver directory is `C:\WINDOWS\SYSTEM`. No vendor printer DDI is supplied by these functions. WIN.INI compatibility is already projected from the shared queue. |
| `apps/libprint/netprint.c` and [printer transport](printing-network-provider.md) | Existing SMB delivery sends rendered bytes through a printer tree. This is reusable output transport, not driver discovery or installation. |
| `src/kernel/fs/network_provider.[ch]`, `network_smb.c` and `apps/files/smb_client.h` | Session-owned disk/printer connections, signing, share browsing and a specific RAP logon operation exist. The inspected interfaces do not supply a spoolss driver query or a NetWare bindery/NDS provider. Add typed operations; never expose an arbitrary RPC/credential calldown to applications. |
| `src/kernel/proc/win32/loader.c`, `w32_loader_open` | Executable opens authorize READ/EXEC against the loading process subject before snapshotting. Downloaded files must use this path and its immutable-image rules. |
| `sdk/win16/rt/ldr16.c` and `sdk/win16/ui/print.c` | An NE loader and PrintDlg bridge exist. The dialog bridge is not a printer-driver DDI. Reuse reviewed selector/thunk machinery where required; do not claim that PE LoadLibrary can execute an NE .DRV. |
| [User security contract](user-security-contract.md), ``6.1/6.2/7.1 | System files and machine registry are protected; driver changes require an authorized administrator/trusted installation path. Network authorization and local installation authority are separate. |

This draft proposes extending the exclusions in [native printing](printing.md)
and [Win32 printing](printing-win32.md) only after review and implementation.
It does not claim an existing general Windows printer-driver host.

## One installation operation and the wizard

The Printers worker owns an attempt identified by a random nonce, retained
caller subject, uid, live logon session and canonical provider/queue identity.
Files/Network Neighborhood and drag-and-drop pass an object reference or
validated UNC to that entry. They cannot supply an executable, installation
destination, token or shell command. Repeated opens of that printer coalesce
within the session; separate users keep independent queue/default state.

The proposed state machine is:

```text
Selected -> Discovering -> Awaiting confirmation -> Resolving existing driver
         -> Selecting source (if needed) -> Copying -> Validating
         -> Preparing installation -> Committing -> Installed -> Optional test page
Any precommit state -> Cancelled/Failed -> Cleanup
```

UI actions remain on the input thread; metadata/copy/install work runs off it.
The English flow is:

1. Add Printer asks Local/Network and the network path/browse selection.
   Opening or dropping an uninstalled shared printer asks whether to set it up;
   declining changes nothing. Display the selected server, printer and driver
   model before consent. These are proposed English strings, not verified
   transcriptions of every Windows 98 dialog.
2. Discover metadata without executing downloaded code. Use the existing
   “Enter Network Password” interaction for a denied printer or driver share,
   identifying the exact resource; saving a password retains existing consent.
3. If a driver is already installed, offer “Keep existing driver (recommended)”
   or “Replace existing driver”. Replacement cannot overwrite an in-use
   module, delete another printer's shared file or silently downgrade it.
4. If files/model are unavailable, show manufacturer/model and Have Disk/source
   selection. Resolve an exact model through MSPRINT*.INF or the selected OEM
   INF and layout/source descriptions. Missing media prompts Retry, Browse or
   Cancel. Never claim that every server publishes MSPRINT.INF.
5. Ask for printer name, default-printer choice, and optional DOS LPT capture.
   Apply none of these until commit. After installation, offer a test page
   through the installed driver and existing spooler. Test-page failure keeps
   a successfully installed printer and reports the print error separately.

Signature warnings follow the policy below. Cancellation is available through
all copy/validation stages. Commit is short and serialized: a cancellation
accepted before the commit fence rolls back; after durable publication, return
Installed and offer the ordinary Remove action. Closing the window/logging off
must not leave an unowned background installation or apply a stale completion
to a later session.

## Network metadata and source selection

Define a private normalized description, independent of server packet layouts:
provider and stable queue/object identity; originating server; model and
environment; driver revision; driver/data/config/help file names; a complete
dependent-file list; optional INF/model-section source; advertised monitor and
datatype; configuration origin; allowed source roots; metadata generation or
snapshot digest. Absence, unsupported query, access denial and malformed data
are distinct results. No result contains credentials or remote function pointers.

| Server | Discovery and source decision |
| --- | --- |
| Windows NT | Bind the print service through the existing authenticated IPC$ session, open the selected printer, request level-3 driver metadata for `Windows 4.0`, and close the remote handle on every outcome. The local Win9x facade maps NULL environment to that family. Read only listed files from the known `print$\win40\0` disk tree. A model-only response enters local/source-INF matching; no Windows NT x86/modern driver substitution. |
| Windows 95/98 | Query the selected queue's period print-provider metadata. When its spoolss query is supported, decode the compatible driver listing; obtain listed files from its `PRINTER$` disk share. An INF is an input only when actually provided or selected as installation media. Peer printer settings may initialize the matching driver's defaults after structural validation. A server without a supported listing enters the model/source branch. The exact legacy non-spoolss query needs the evidence called out in L4 below. |
| NetWare | Resolve bindery printer/queue or NDS tree/object using that provider's authenticated subject. Read the configured model and driver directory/reference, then read the files through its file provider. The directory may point to another server. Import no opaque NT/NetWare DEVMODE as peer settings. Consumer connections do not require Supervisor merely because server-side Point and Print setup did. |

Do not equate a printer share and a driver disk share. A print connection
currently rejects reads/listings; `PRINTER$`/`print$` needs a separate disk
tree with independent access errors. A NetWare source directory has volume and
path components, and an NDS queue has a tree/object identity; neither fits the
current two-component SMB printer validator. Preserve the provider and object
identity in a private installed-printer sidecar rather than stripping them
into an SMB-looking string.

All discovery/copy requests use the initiating uid/session and router-owned
credentials. A driver location on another server gets a separate authenticated
connection and resource prompt. Never forward the origin server's explicit
password to a referral. Use the existing signing policy and response verifier;
failure retires the transport and aborts the attempt. Compatibility with an
unsigned-only Windows 98 SMB peer does not imply cryptographic source identity.
A local SHA-256 establishes copied-content identity, not server authenticity.

The network implementation needs bounded spoolss named-pipe/RPC framing and
NDR decoding (NT), a documented Windows 9x listing adapter, and NetWare metadata,
file and queue delivery adapters. These are dependencies, not features supplied
by the current SMB spool writer. Fixtures must exercise those production
decoders, including reply fragmentation, offsets/counts, status and cleanup.

Proposed review bounds: one active install per session; at most 128 distinct
files, 8 MiB per file and 32 MiB total expanded package bytes; 64 KiB metadata/
INF inputs; 32 KiB streaming copy buffer; 20-second network-operation deadline
and 120-second active-work budget, excluding time awaiting user input. Bound
INF expansion depth and reference cycles too. Report oversize/timeout and allow
a new explicit attempt. These are proposed parser/work limits, not measured
Windows 98 limits or a change to system memory admission. Host/target memory
measurements must precede changing existing process/VM/cache limits.

## Copy integrity, signatures and execution

Download into an exclusively created directory under the verified profile's
Temp tree. Use new files, exact size/read checks, streaming SHA-256, fsync and
a sealed manifest before privileged publication. Hold stable source handles;
recheck the metadata identity after copying. A changed listing/file invalidates
the attempt rather than mixing generations. Without a server snapshot or
authenticated manifest, consistency checks cannot prove publisher authenticity.

Reject traversal, embedded NULs, device names, alternate-stream syntax, absolute
destination paths, case/8.3 alias collisions and names escaping an approved
source root. DRIVER_INFO paths that are legitimate server-local paths are
reduced to validated basenames under that root; they never select a local
destination or an arbitrary second server. Deduplicate identical dependent
files; conflicting duplicate names fail. Parse MULTI_SZ with explicit bounds
and its final double NUL. INF file lists are declarative inputs: validate
expanded CopyFiles/data dependencies and typed supported AddReg values, not
arbitrary registry writes, RunOnce, services or execution of SETUP.EXE.
Unsupported install directives need a visible failure, not silent omission.

R2 identifies `HKLM\Software\Microsoft\Driver Signing`, Policy values 0/1/2.
Behavior approved by L1 (the default is level 0, checking disabled):

| Payload/policy | Result |
| --- | --- |
| Structurally invalid, wrong environment/format, missing listed dependency or unsupported required import/DDI | Refuse before printer publication under every policy; report the reason. No new `panic()` path. |
| Unsigned, policy 0 | Allow after ordinary installation consent. |
| Unsigned, policy 1 | Warn and allow explicit Continue or Cancel. |
| Unsigned, policy 2 | Refuse with a signature explanation. |
| Present signature/catalog that fails verification, or verifier unavailable | Allow under policy 0; warn with explicit Continue/Cancel under policy 1; refuse under policy 2. Never report Signed without successful verification. |

Catalog/Authenticode trust must use an audited verifier and a defined trusted
root policy; a filename, hash or syntactically valid certificate is insufficient.
Do not report Signed when verification is unavailable. That must be an explicit
Unverified result, warning/blocking as policy requires. R2's system policy is
not proof that every historic provider consulted it; exact printer-specific
prompt coverage still needs period validation. Never apply modern NT Point
and Print administrator restrictions as purported Windows 98 behavior.

Downloaded binaries execute only in a user-mode helper under the initiating
account/session, using ordinary PE authorization/snapshot loading and the
existing Win16 host for NE modules where required. No driver runs in the kernel,
SYSTEM registry broker, native desktop or network credential owner. A signature
does not grant additional rights. Reuse current process admission, teardown,
fault handling and handle ownership; no arbitrary native pointer callbacks,
raw port/device grants, privileged descriptor inheritance or secret transfer.
Ordinary same-user rights remain; this does not claim a new application sandbox.

Before marking a package usable, classify real image headers, map its complete
import/ordinal and dependency graph, and provide the appropriate printer DDI,
DEVMODE/configuration callbacks and universal-driver/minidriver interface.
The existing NE loader and dialog thunks are building blocks, not that DDI.
An NT PE printer driver must not pass as a Win9x driver just because it is x86.
L3 must identify supported original packages and the DDI work before coding;
unsupported packages fail explicitly and remain an open compatibility item.

## Installation, registry and recovery

Approved authority rule (L2): a live Standard or Administrator session may
install through the narrowly checked Point and Print broker after consent.
Guest may not. This exception permits the broker to publish a validated package
into its protected machine store; it grants no direct file or registry writes
to the client. See the explicit amendment in user-security-kernel.md.
Do not invent elevation, request SYSTEM network authentication or weaken
protected paths. An administrator installing for the current session still
downloads and runs vendor callbacks as that administrator, never as SYSTEM.

Use one common installer backend for Point and Print, Have Disk and AddPrinter/
AddPrinterDriver-compatible operations. It must:

1. Resolve the local destination through GetPrinterDriverDirectory's existing
   `C:\WINDOWS\SYSTEM` namespace. Preserve builtin DLL protections and detect
   collisions before mutation. Keep an immutable, hash-addressed package record
   in a protected proposed `/System/PrintDrivers` store, including ownership
   and references; register the actual installed filenames in the System view.
   Do not replace CiukiOS GDI32/USER/KERNEL or bundle Microsoft binaries.
2. Record driver registration under the Windows 9x compatibility view
   `HKLM\System\CurrentControlSet\Control\Print\Environments\Windows 4.0\Drivers`,
   and printer association under `...\Control\Print\Printers\<name>`, with
   driver/data/config/help/dependent names, datatype, port and validated defaults.
   Exact 9x key/value spelling and layout require the oracle in L5; do not use
   `Windows NT\CurrentVersion\Print` as a convenient substitute.
3. Route machine registration through the existing checked registry broker.
   The user's installed printer association/default remains backed by their
   authoritative native queue; project the corresponding Win32 view and
   Devices/PrinterPorts/default WIN.INI data from that state. A profile-private
   queue must not appear in another user's enumeration through a global key.
4. Add versioned private package/printer/job sidecars with generation, package
   digest and driver identity. Keep existing `cp_config`/`cp_job` binary layout
   until a reviewed migration requires otherwise. Every reader, including DOS,
   must refuse an unknown external-driver binding rather than render as Text.
   Job/DC references pin a package generation before rendering/publication.
5. Serialize the machine driver writer and the session queue writer in a
   defined order, after network/copy work. Journal the attempt, previous
   generation, owned files, package references, registry changes and printer
   state; flush prepared data before publishing the committed generation.
   Update only expected generations so concurrent manual changes are not lost.
   Readers must honor the commit fence; multiple renames alone are not a
   transaction spanning registry, files and queue.

The backend validates copied bytes again from installer-owned immutable storage;
a manifest in user-writable Temp alone is not an authorization proof. No vendor
code participates in privileged file/registry commit. Driver initialization and
required callbacks run in the user host before publication and produce bounded
typed results that the backend revalidates.

On failure/cancel before commit, close remote printer/pipe/file handles, release
only attempt-owned temporary connections, erase transient credentials through
the provider, and remove staged files/unpublished state. Preserve existing
mappings, saved-password choices, defaults, capture settings and packages.
Never disconnect all of a server's user connections merely to stop a download.
Crash recovery rolls back a prepared attempt or completes a durable commit
idempotently before exposing it; unrecognized/corrupt journals fail closed and
report repair needed without executing staged code or panicking. Logoff revokes
the attempt; completion rechecks the subject/session at the commit fence.

Keep/Replace acts on package identity as well as filename. In-use versions stay
pinned; defer replacement with a visible busy result or a reviewed next-logon
mechanism, never silently overwrite. Removing a printer releases its reference;
delete only installer-owned, unreferenced package files. Failure after commit
must not be described as installation rollback if a printer is already visible.

## Print path after installation

Native and Win32 producers resolve the installed package, defaults and
capabilities through the common printer record. Win32 CreateDC, DeviceCapabilities
and DocumentProperties dispatch to the installed driver's reviewed DDI/config
bridge; GetPrinterDriver/EnumPrinterDrivers describe that package, not
“CiukiOS native”. Properties cancellation leaves defaults unchanged.

GDI/EMF work is rendered locally through that driver in the user-mode host;
native document/raster producers use the same driver adapter. Complete validated
RAW output is sealed before network transmission, then the existing worker sends
it through `cp_network_write/finish/cancel` and the SMB printer redirector.
NetWare requires its actual queue-delivery adapter. Do not send the native
private EMF framing to a server that expects device bytes. DOS captured RAW
continues through the same selected queue without a second rendering pass.

The job pins destination, driver/package generation and DEVMODE with existing
token/copy state. A driver crash or failed render retains Error without sending
partial device data; an offline server retains the completed job for retry.
Replacement/default edits affect new jobs. Preserve explicit cancellation,
restart and the transport's documented at-least-once failure boundary; this
feature does not guarantee exactly-once physical paper delivery.

## Host acceptance plan for round 2

Add a proposed `tests/host/net/test_pointprint.py` with authored NT and Windows
98 byte-level peers and production discovery/parser/copy/install/driver code.
An authored driver fixture must execute recognizable rendering/configuration
callbacks and produce independently checked output; a copy-only mock or RAW
passthrough is not proof of driver hosting. NetWare needs its own bindery and
NDS peers through the real provider; SMB emulation cannot qualify it.

| Gate | Required observations |
| --- | --- |
| P1 NT discovery | Windows 4.0 request and level-3 list, all dependencies including double-NUL termination, separate print$/printer trees, absent Win9x set, exact model fallback, no NT-settings import; fragmented/truncated/oversized RPC and handle cleanup. |
| P2 Windows 98 discovery | PRINTER$ lookup and real provider listing/INF source cases, validated peer defaults; absent share/file/INF, unsupported listing, model mismatch and authentication refusal. |
| P3 NetWare | Bindery and NDS queue identities, disabled/missing metadata, directory and other-server reference, independent authorization, file reads and genuine queue delivery; insufficient read/scan rights. |
| P4 UX | Every entry path reaches one controller; consent refusal, Keep/Replace, Have Disk/source retry, password prompt, name/default/capture, optional test page, duplicate opening and cancellation at each state. |
| P5 Files and trust | Actual copied bytes and hashes; source mutation; aliases/traversal; malformed INF/MULTI_SZ/PE/NE/imports; missing dependencies, short reads, size/deadline limits, disk full, signatures at policies 0/1/2, invalid signature and unavailable verifier. |
| P6 Install/recovery | Same backend for wizard/API, correct System/registry/queue visibility, actual driver records, protected builtin conflicts, busy/shared-file replacement, concurrent default edits, fault injection at every durable step, restart recovery and reference-safe removal. |
| P7 Execution/print | Installed driver callbacks, NE/thunks when required, bounded DEVMODE including private bytes, actual native/Win32 render output, RAW DOS preservation, driver fault/timeout, unavailable server and restart/cancel semantics; no partial output on failed render. |
| P8 Security/lifetime | User/session provenance at all boundaries; Standard consent through the checked broker, Guest refusal, direct machine-write denial, callback executes without SYSTEM rights, no privileged fd/secret exposure, logoff/cancel/reconnect races and stale-result refusal; no new panic paths. |

Existing regression commands, run separately with `nice -n 19`:

```sh
ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B tests/host/test_printing.py
ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B tests/host/net/test_netprint.py NetprintTests.test_cases
ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B tests/host/desktop/test_printing.py
ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B tests/host/win32/test_printing.py
```

These test existing functionality, not Point and Print acceptance. The sandbox
override is explicitly authorized for this task; it is not a repository-script
change or LeakSanitizer evidence. Rerun with `detect_leaks=1` outside the sandbox.
Original driver execution needs unrestricted i386 H1 and subsequently independent
Windows 98/NT/NetWare interoperability and hardware evidence owned by the lead.
No QEMU, full image build or H1 run belongs to this round.

If round 2 changes `abi.h` or a public SDK header, add each new record/constant
to `tests/host/abi_layout_test.c`, use one field per line in `abi.h`, run
`ASAN_OPTIONS=detect_leaks=0 nice -n 19 bash scripts/test/host_kernel_tests.sh --abi`
and `nice -n 19 python3 scripts/gen_api_reference.py`. A vendored .c inclusion
requires an `nm` external-symbol collision check against the other libraries.
Neither condition has been triggered by the private Round 2 components.

## Lead review items and implementation sequence

| Item | Decision/evidence needed before the affected implementation |
| --- | --- |
| L1 Signing | Reconcile “refusal of unsigned” in the directive with R2's three policies. Recommend preserving 0/1/2 and an explicitly chosen default, not inventing a blanket historical rule. Approve the stricter invalid-signature proposal and select verifier/trust roots; printer-specific policy behavior needs evidence. |
| L2 Local authority | Approve the protected machine-store/admin installation path plus per-user queue projections. If automatic new-driver installation for Standard/Guest is required, review an explicit security-contract amendment rather than granting implicit SYSTEM access. |
| L3 Driver hosting | Choose original Win9x packages for qualification, inventory PE/NE imports/DDIs/minidriver dependencies, and approve the required driver bridge within the existing hosts. Reconcile any newly required Win16 printer work with the existing Win16 phase decision. A native PCL substitute cannot close this item. |
| L4 Network adapters | Approve spoolss, Windows 9x provider metadata and NetWare provider work as named dependencies. Obtain the exact legacy Windows 9x listing encoding and Microsoft bindery/NDS property/schema encodings from primary documentation or a controlled period peer before freezing those decoders; the high-level sources do not specify them. |
| L5 Persistence/oracles | Approve private sidecars, protected package store and broker transaction/recovery boundary. Obtain exact Windows 9x Print registry values and an independent installation snapshot for the oracle; the high-level kit is not a complete registry schema. |
| L6 Bounds and qualification | Review proposed work/input bounds and select independent peers/original driver evidence. No new system memory limit is proposed without target measurements. |

After review: first freeze provider metadata and driver-host interfaces plus
authored failure fixtures; then implement discovery/copy and the common
transactional installer; then connect the existing entry points, installed
driver rendering and NetWare delivery; finally run P1–P8 and existing regressions.
Each intermediate gap stays visible. This round ends with the design and report
for the lead's review, as required by the directive.

## Round 2 implementation research and decisions

Read again on 2026-11-27: the local Resource Kit chapter 11, Printer Drivers and
Remote Installation Using Point and Print, and chapter 27, Signature Checking
on Drivers. Their installation/source distinctions and policy table above are
retained. The Round 2 directive supersedes L1-L6 questions; they are historical
review context, not pending permission requests.

The Microsoft-authored [Q203604](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/203/604.HTM)
defines the Win9x driver file set and local installation sequence. Use only
the selected model's files, validate the dependent MULTI_SZ terminator, and
reduce server-local file paths to safe destination basenames. The
[period DRIVER_INFO_3 reference](https://techshelps.github.io/Win32/html/cbmz93.htm)
calls cVersion a driver version number; modern V3/V4-only API prose must not
exclude Windows 4.0 revision 0 packages. [MS-RPRN RpcGetPrinterDriver](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rprn/00d91852-785d-42e4-a774-b1d96361b0ce)
requires level 3 and a printer handle. Packed driver metadata decoding alone
does not supply RPC bind/open/query/close or authenticated SMB pipe transport.

The upstream [Samba Windows 9x listing implementation](https://raw.githubusercontent.com/samba-team/samba/master/source3/smbd/smb1_lanman.c),
check_printq_info and fill_printq_info_52, identifies RAP level 52 as the Win9x
driver query, with descriptor WzzzzzzzzN and dependent entries z. The eight
strings are model, driver, data, monitor, source location, datatype, help and
driver name; the final WORD counts dependent files. These are protocol facts;
no Samba implementation is copied. The upstream [printing guide](https://www.samba.org/samba/docs/old/Samba3-HOWTO/classicalprinting.html#id2554118)
distinguishes Windows 9x PRINTER$ from NT print$. The decoder must preserve
that location distinction, and a referral never supplies credentials.

[MS-RPRN's custom-marshaled _DRIVER_INFO_3](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rprn/b9a54cc1-e79f-45c8-a126-1acd1f0f8663)
confirms ten DWORD fields followed by UTF-16 variable data, with offsets relative
to the record. The decoder bounds each referenced allocation independently;
an unterminated dependent list cannot borrow a following field's terminator.
[MS-RAP's opcode table](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rap/231c9549-4248-41aa-8e6c-ff97df1379d7)
identifies NetPrintQGetInfo as 0x46. The private SMB operation fixes this opcode,
the level-52 descriptors and the selected queue; it exposes no arbitrary RPC.

[Novell's period Point and Print documentation](https://support.novell.com/techcenter/articles/ana19961107.html)
describes model/directory configuration and read/scan rights. It does not
specify Microsoft's bindery/NDS wire schema. Do not invent that schema or
label an SMB fixture a NetWare acceptance peer.

### Implemented component boundary, 2026-11-27

`apps/libprint/pointprint*` supplies private normalized metadata, custom-marshaled
DRIVER_INFO_3 and RAP-52 decoding, the 0/1/2 policy decision table, a streaming
copy engine and an exclusive user staging directory with a flushed manifest.
`pp_smb_discover98` uses the actual SMB transaction decoder on an already
authenticated IPC$ connection. It leaves that connection and its tree intact;
the returned driver source needs its own provider authorization. The target
objects compile for i686 with the native 4096-byte frame limit.

The copy engine pins its input, compares fresh metadata before and after copy,
retains each source handle, checks size/generation, reads each file twice and
compares SHA-256, bounds reads and total work, and drops its attempt-owned
staging on failures. A provider must enforce passed deadlines while blocked
and bind the callback context to its real retained subject/session. The stager
does not check a kernel subject, choose a profile from environment variables,
install files, publish a printer or authorize a manifest. A future broker must
rehash its own immutable copy. It must never trust a user-owned stage manifest.

Current filename support is ASCII and refuses explicit tilde aliases, traversal,
streams, device names and protected core DLL names. Non-ASCII/OEM packages need
an explicit code-page-aware extension. The trust table consumes an independent
verifier result; it supplies no Authenticode/catalog verifier or trust roots.
Bindings to the router, bindery/NDS, source/INF resolution, UI,
privileged transaction/recovery, package pinning and real printer DDIs are still
required. NT's fixed discovery transport is described in the continuation
below. Existing native renderers and queue layouts are unchanged. The new
suite tests components and is deliberately not labeled a P1-P8 pass.

### Round 2 continuation: bounded NT spoolss discovery

Additional primary sources checked before the transport implementation:
[MS-RPRN RpcOpenPrinter](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rprn/989357e2-446e-4872-bb38-1dce21e1313f),
[RpcGetPrinter](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rprn/ccbf288a-0768-416d-bede-0ef1987fc286),
[custom-marshaled PRINTER_INFO_2](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rprn/9e327375-7ac9-419f-a610-61b88bbbd918),
[MS-RPCE presentation-context negotiation](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rpce/ca4d3552-4647-4f40-830b-fd2090adec8f),
and Samba's upstream [spoolss IDL](https://raw.githubusercontent.com/samba-team/samba/master/librpc/idl/spoolss.idl)
and [DCE/RPC PDU IDL](https://raw.githubusercontent.com/samba-team/samba/master/librpc/idl/dcerpc.idl).
The Open Group C706 chapter link returned HTTP 403; the upstream PDU definitions
and Microsoft protocol text were available. These sources specify encodings;
the Resource Kit and the Microsoft-authored period KB articles remain the
Windows 98 behavior references. No source implementation was vendored.

`pp_smb_discover_nt` opens only the private spoolss pipe on an existing IPC$
session and explicitly sets byte read mode with
[TRANS_SET_NMPIPE_STATE](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/2481644c-7259-44b8-9b8b-ae539f7b3eb6).
The [CIFS named-pipe read rule](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/9fef605a-9431-4328-9a00-f4599a691745)
then permits READ_ANDX. Writes keep one RPC fragment within one SMB write;
an insufficient negotiated SMB buffer fails explicitly. This avoids silently
splitting a message without the
[CIFS multi-write pipe flags](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/13ec5da3-6774-4618-a4a0-709002cda9dc).
It retains the authenticated session's signing behavior and changes no trees,
credentials or user mappings. The router binding must supply that session and
enforce blocking-I/O deadlines; the private component is not itself a router
or subject-retention service.

`pointprint_rpc.c` exposes only the fixed discovery operation: NDR32 bind,
OpenPrinter with PRINTER_ACCESS_USE, GetPrinterDriver level 3 for Windows 4.0,
and ClosePrinter. It probes the required buffer once and fetches once, bounds
metadata at 64 KiB, fragments requests at the peer's accepted maximum and
assembles bounded responses. It rejects wrong call/context, flags, data
representation, authentication trailers and malformed NDR lengths. RPC
alloc_hint never controls allocation. A broken RPC stream is closed through
the private pipe, which runs down its context; a synchronized stream receives
ClosePrinter. Ordinary server errors do not close the shared IPC$ session.
The owner's poll callback rejects cancellation/logoff before each transfer.

An absent/unsupported Win9x driver query enters GetPrinter level 2 to obtain
only the exact model. A successful model-only result returns PP_MODEL_ONLY,
with no file set, source or NT DEVMODE/settings. It still needs source-INF
selection and cannot pass `pp_metadata_valid` or the copy engine. Wrong
environment/malformed DRIVER_INFO bytes never become a successful fallback.
The caller must not interpret PP_MODEL_ONLY as installed or ready to render.

The authored NT peer in `test_pointprint.py` checks the SMB commands and
NDR request bytes independently, including the 64 KiB metadata boundary,
small negotiated request fragments, split response DWORDs/strings, probe/fetch,
model-only fallback, server refusals, malformed frames, RPC faults, cancellation
and pipe/printer cleanup. This is component coverage of P1; the runtime router,
driver-share copy, installer and independent Windows NT interoperability are
not qualified by it. RAP strings now also have individual allocation bounds,
so an absent terminator cannot borrow a following field's NUL.

The available local driver-pack tree was checked by filenames and INF printer
class/model references. No HP LaserJet/Unidrv or PSCRIPT qualification package
was found there. No private payloads were copied or published. Original-driver
qualification remains open; existing native PCL/PostScript output is not a
substitute for that evidence. L1-L6 remain accepted, not pending approvals.
