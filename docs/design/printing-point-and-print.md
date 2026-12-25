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

L1-L6 were accepted by the directive's Round 2 amendment. These are the
binding answers, not pending approval questions.

| Item | Accepted decision and qualification inputs |
| --- | --- |
| L1 Signing | Policy 0/1/2 with Windows 98 default 0. Invalid/unavailable verification is allowed at 0, warns at 1, blocks at 2; no stricter policy-0 override. Verifier/catalog trust uses period Microsoft roots. |
| L2 Local authority | Standard and Administrator may install through the checked broker after consent; Guest may not. Downloads and vendor callbacks retain the initiating account/session. |
| L3 Driver hosting | Win16 printer DDI inside the existing Win16 host, plus PE where supported. Qualify the owner's original HP LaserJet Unidrv/PCL and PostScript packages. A native PCL substitute does not close this gate. |
| L4 Network adapters | NT spoolss; Win9x PRINTER$/RAP listing with Samba as working-peer reference; Microsoft Client for NetWare Networks bindery/NDS configuration. Exact NetWare property/wire schema still needs primary evidence. |
| L5 Persistence/oracles | Protected store, private sidecars and journal/commit fence; Windows 98 Control\\Print layout. Exact registry oracle remains qualification work. |
| L6 Bounds and qualification | Proposed parser/work bounds accepted; NT, Win9x and NetWare models. No system memory admission limit changed. |

After review: first freeze provider metadata and driver-host interfaces plus
authored failure fixtures; then implement discovery/copy and the common
transactional installer; then connect the existing entry points, installed
driver rendering and NetWare delivery; finally run P1–P8 and existing regressions.
Each intermediate gap stays visible. This round ends with the design and report
for the lead's review only in the original design round; Round 2 authorizes
implementation and host verification.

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

### Continuation round 2: driver-share reads

Before implementing source reads, the local Resource Kit chapter 11's remote
installation and Windows 98/NT/NetWare server sections were reread. Microsoft's
[Q203604](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/203/604.HTM)
requires extracting the listed basenames under the separate driver share.
[MS-CIFS attribute queries](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/e7027383-7f8e-45a1-8e7f-81604dedd759)
specify querying an open file by FID, rather than re-resolving its pathname.
The [ALL_INFO layout](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/162baf45-4201-4b07-a397-060e868599d7)
and [period STANDARD layout](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/a6ec7008-abfc-4322-9ed9-30ba50839a7c)
define the NT and LANMAN responses respectively. Use TRANS2_QUERY_FILE_INFORMATION
on the held handle; never substitute a path stat after an unsupported query.
Retain the raw last-write timestamp as a consistency token, excluding access
time (which reads themselves can change). The double content read remains
necessary for coarse timestamps and is not publisher authentication.

The private SMB download adapter will combine rediscovery, an independently
authorized disk-share lease, held-handle reads, and the existing copy/staging
engine. A lease must be supplied by the initiating session's network owner;
the adapter accepts no password, does not borrow an origin credential for a
referral, does not change the discovery tree, and releases only that lease.
Every wire operation must arm the owner's blocking deadline and poll the live
attempt. A failed acquire owns its own partial cleanup. Invalid file information,
directories/reparse points, changed metadata/content, cancelled/stale attempts,
and failed cleanup cannot return a sealed successful package. This private
boundary still needs the runtime router/subject binding and is not installation
authority or an end-to-end P1/P2 pass.

The next discovery boundary is a fixed read-only `/dev/net` operation, not
arbitrary spoolss/SMB forwarding. It derives the identity from the retained
caller, restores that session's provider state, and creates a private IPC$
connection with only that server's router-owned credentials. The operation
returns bounded inert metadata or an explicit model-only result, then retires
its private connection. It never authenticates as SYSTEM, maps a drive, creates
a queue or installs a driver. NT and Win9x are explicit query kinds; malformed
or wrong-environment NT data must not be hidden by trying a different listing.
Network deadlines/cancellation use the existing filesystem request context;
check the live subject again before returning any discovery result. This
extends the production provider registration, without changing the existing
file-provider positional callback layout.

Implemented in this continuation: `NET_PRINT_DISCOVER` and its fixed
`ciuki_print_discovery` record, its complete ABI oracle and generated API
reference, the runtime subject check, private router connection, SMB provider
registration, and shared discovery objects in the canonical kernel source
scan. A model-only result projects only the bounded exact model/environment;
no NT defaults/source or hidden file set can escape through that outcome.
Large workspaces use the existing contiguous-page allocator, not an oversized
small-heap request. No new process/VM/cache memory limit is introduced.

`smb_file_snapshot` and `pp_smb_download` implement the held-FID disk reads
described above. Authored peers exercise both spoolss and RAP rediscovery,
separate IPC$/disk identities, NT and LANMAN disk dialects, referrals reaching
independent authorization, actual file bytes, empty/short files, changed data,
coarse timestamps, malformed file info, cancellation, deadlines and cleanup.
The runtime test uses the real router and read-only control handler with a
deterministic provider to check session-specific credentials, no new mappings,
error cleanup, malformed requests, logoff and stale-result suppression.
These are distinct component oracles, not one independent NT interoperability
test or a complete Point and Print installation.

The native source lease/copy binding was completed in round 3 below; the shared
SMB adapter is not exposed to untrusted user code. Still open: INF/source
selection and peer defaults, installer/broker recovery, UI, the verifier and
real Win16/PE printer DDIs, and NetWare metadata/files/queue transport. P1-P8
are not yet passed. The graphics/xddx dependency names in the continuation
boilerplate do not describe a dependency of this printing lane.


### Continuation round 3: native source descriptors and staging

Reread R1/R2 locally, R3/R4 and Microsoft's general Point and Print document,
the CIFS held-FID/ALL_INFO/STANDARD references above, Samba's printing guide
and Novell's period Client 32 article before this continuation. The resulting
decision is to keep source access read-only and distinct from the printer
transport and machine installer. R3's listed basenames select files below the
explicit driver root. CIFS held-FID queries remain the consistency oracle;
no path stat, cached node time or access timestamp replaces them. Novell's
article remains evidence of high-level setup behavior, not a Microsoft
bindery/NDS property encoding or an implemented provider.

`NET_PRINT_SOURCE` uses a fixed 33400-byte record with OPEN, SNAPSHOT and READ.
OPEN accepts only a canonical driver-source UNC basename, obtains target-server
credentials inside the session router, and returns an ordinary read-only,
CLOEXEC file descriptor. The descriptor retains the initiating subject and
uid/session; it owns a private connection absent from the mapping table.
It denies write/delete sharing and inspects the held FID before publication.
Only regular, online, non-reparse sources within the 8 MiB file bound pass.
The private open flag is kernel-only and refused by public open(2).

SNAPSHOT returns size, raw last-write consistency token and attributes from
that descriptor's retained FID. READ performs a bounded positioned read, up to
32 KiB, under the supplied remaining operation budget. Current and descriptor
subjects and the node's original uid/session must agree and remain live.
Each control uses a task-scoped filesystem request with a 1..20000 ms budget,
inheriting outer cancellation/deadline. Suppress late bytes/snapshots on timeout,
revocation or interruption. A failed OPEN completion or failed user output copy
closes its new fd. Duplication, normal close and process teardown use the existing
native fd lifetime; final close retires only that private connection even when
remote CLOSE fails. Logoff retires private-source transports and wipes their
credentials immediately, leaving dead tokens only until their owners close.
Existing mappings are never force-disconnected by attempt cleanup.

Discovery now accepts `timeout_ms` (zero selects 20000) in its fixed record;
the record is 9756 bytes and its entire ABI oracle has been updated. This bounds
the whole discovery exchange and rundown, in addition to individual TCP waits.
`pp_native_discover` and `pp_native_download` are the application-side binding:
validated listing pinned by value, rediscovery before/after copy, only listed
source fds, two content reads, SHA-256, flush and sealed staging through the
existing copy engine. No SMB pointer, password, arbitrary RPC or vendor callback
crosses this native ABI. The Printers build recipe compiles these source units;
the wizard/controller still needs to call the completed installation path.

The native fixture exercises the production fd/path/syscall/source controls
and router, with an authored provider. It checks duplicate and stale descriptors,
read-only authority, source FIDs, cross-session refusal, private transport
lifetime, independent target-server credentials, cancellation, revocation,
operation budgets, failed close, user-copy rollback, logoff and unchanged mapped
connections. The native downloader also copies authored bytes through that
runtime into real sealed staging, including failed copy cleanup. The existing
independent SMB/RAP/spoolss byte peers remain separate protocol evidence.
These checks do not qualify a period Windows server or a downloaded driver.

Remaining acceptance: INF/media resolution and validated peer defaults; the
common wizard/open/drag controller; protected consent-bound installation,
registry oracle and recovery; audited signature/catalog verification and period
roots; complete binary/import/DDI validation; original Unidrv/PCL and PostScript
execution through Win16/PE hosts; authenticated NetWare metadata/files/queues;
and full P1-P8 lifetime/authority and independent period-peer evidence. No
installed printer or executable driver is published by the source/staging code.

## Round 4 source-INF decision

Researched before implementation on 2026-11-27 (host `date -Is`): R1/R2 locally,
R3/R4/R7/R8 and the upstream Samba printing guide online. Additional period
Microsoft references: [Windows 95 Version section](https://techshelps.github.io/MSDN/DNWIN95/HTML/S734C.HTM),
[INF syntax](https://techshelps.github.io/MSDN/SETUPAPI/devdoc/good/pdsms/setup/setupapi_5wkl.htm),
[SetupQueueCopySection](https://techshelps.github.io/MSDN/SETUPAPI/devdoc/good/pdsms/setup/setupapi_9yni.htm),
and [Windows 95 DestinationDirs](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S23C2.HTM).

Decision: resolve supplied INF bytes and an explicitly supplied LayoutFile into
an inert file/media plan for an exact model. Never fetch an Include/LayoutFile
implicitly. Keep source names, disk identity, relative subdirectories and copy
flags separate from destination basenames. System destinations use period
LDID 11, not the later NT printer dirid 66000. String expansion, sections,
lines, references and byte counts are bounded. Unsupported setup/registry/
monitor actions must fail visibly, never disappear from a successful plan.
An INF Signature string is a format identifier, never a cryptographic verdict.
Plan/source hashes bind observed input bytes only. Installer, trust verification,
media IO/decompression and DDI qualification remain separate required steps.

`pointprint_inf.[ch]` now implements this private planning boundary. It reads
at most 64 KiB across the INF and explicitly supplied layout, with at most 256
sections, 2048 entries, 1023 bytes per logical line, eight expansion/reference
levels and a bounded expansion/lookup budget. It supports quoted fields,
escaped quotes/percent, comments and continuations; exact case-insensitive
Manufacturer/model selection; CopyFiles lists/direct entries; shared data
sections; canonical source/destination names; and disk/description/tag/path/
declared-size records. Missing fields use the driver/data section name and
driver configuration default. Conflicting inherited values are refused.

The selected path accepts only the implemented directives. Round 6 extends
AddReg as described below. Include,
Needs, executable setup hooks, custom monitors/processors, arbitrary destinations,
unimplemented copy flags, NT-decorated manufacturer entries and non-ASCII fail
explicitly. Duplicate sections are refused. This is a supported subset, not a
complete SetupAPI or original OEM package qualification. Inert unselected model
sections grant no installation actions. All failures clear the output plan.
The catalog basename is copied as an additional file, without a trust claim.

`pp_inf_metadata` bridges only extracted flat files with unchanged source names
into the existing bounded copy engine. Renames/subdirectories stay in the media
plan and cannot bypass that restriction. This bridge is covered by real sealed
staging and independent byte/hash checks, but has no connected wizard or media
IO controller. Source planning does not turn a model-only discovery result into
a downloadable server listing; the existing native downloader still requires
fresh matching server metadata. The future installer must retain/reparse the
source plan and rehash its own bytes: the copy engine's metadata manifest alone
does not include the plan's raw INF/layout hashes or prove authorization.

Round 4 has 81 authored INF/model/media/staging cases plus 4096 deterministic
malformed-input cases under ASan/UBSan, and nine native units compile for i686
at the 4096-byte frame limit. These are component tests; none qualify signed
packages, original printer DDIs or completed P1-P8. Remaining work listed above
still applies, with the supported inert source-plan subset now available.

## Round 5 source-media copy decision

Researched before implementation on 2026-11-27 (`date -Is`): Resource Kit
chapter 11, Printer Drivers and Remote Installation Using Point and Print;
[Microsoft Q203604](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/203/604.HTM),
[LZCopy](https://learn.microsoft.com/en-us/windows/win32/api/lzexpand/nf-lzexpand-lzcopy),
[SourceDisksNames](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-sourcedisksnames-section),
and the upstream [Wine 10.0 LZ format reader](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/kernel32/lzexpand.c).
The latter supplies a working format reference, not a claim of Windows 98
qualification; no Wine implementation is vendored. Current Microsoft's INF
documentation includes later NT extensions, which remain outside this subset.
Samba's printing guide and Novell's Client 32 article were also rechecked.

Decision: consume the complete inert INF media plan, preserve source paths and
destination renames, and bind its INF/layout hashes and all media fields into
the sealed staging manifest. Use explicit source roots and independent live
plan snapshots; never infer a new server or installation authority from an INF.
Only ENOENT for the exact source name permits an underscore-extension candidate.
Support uncompressed and SZDD method A streams with bounded expanded sizes,
streaming memory, held-handle consistency checks and exact input consumption.
Cabinets/KWAJ, multi-cabinet traversal and other methods need separate support;
recognizable unsupported containers must fail rather than stage archive bytes
as an extracted driver. Source tags remain media identity data for the future
wizard; this copier does not silently skip a missing file or apply copy flags
to an installed System directory.

Native source descriptors may read canonical subdirectories beneath the same
PRINTER$ or print$/win40/0 roots already allowed. Every component is validated;
no extra share, traversal, alias, device or implicit referral becomes accepted.
The native media adapter re-reads and resolves the explicitly named INF/layout
from that root before and after staging. A local/removable-media provider and
the controller's source/password/retry/consent interactions remain separate.
All resulting bytes stay private staging, without signing or DDI qualification.
The inclusive 8 MiB native source bound permits a one-byte EOF/growth probe at
offset 8 MiB; larger requests there and all offsets beyond it remain errors.
This allows the existing copier to validate a file exactly at the accepted bound.

`pointprint_media.[ch]` implements this private boundary, and
`pp_native_media_download` supplies actual native descriptor IO and source-INF
snapshots. The ordinary listing copier is unchanged at its entry point. Media
staging additionally domain-separates the normalized metadata and complete plan
digest; the future broker must reparse/rehash its own immutable inputs and bytes,
not treat this user-owned manifest as publication authority. Source and expanded
files each retain the existing 8 MiB file/32 MiB package limits. Raw source bytes
are hashed before copying and rehashed on the held handle after each expanded
pass, including ignored SZDD header data; expanded output keeps the copier's
independent two-pass comparison. Source-tag validation for removable media and
cabinet extraction are not implemented by preserving those plan fields.

Round 5 component evidence comprises 112 authored media/failure cases and 4096
deterministic malformed SZDD inputs under ASan/UBSan, independent Python hashes
of the sealed manifest and output bytes, and the production native source/router
fixture with INF/layout rereads, compressed-file fallback, renaming, final-source
mutation, cancellation/logoff and descriptor cleanup. Ten native and eleven
kernel units compile with the i686 4096-byte frame gate and symbol checks. These
are component results; original OEM packages, period peers, installer authority,
Win16/PE DDIs and the complete P1-P8 acceptance remain unqualified.

## Round 6 implementation boundary: declarative registry planning

Research before implementation: rechecked the read-only Resource Kit chapter 11
(Printer Drivers and Remote Installation Using Point and Print) and chapter 27
(Signature Checking on Drivers). Also rechecked R3/R4, R7/R8 and Samba's
[printing guide](https://www.samba.org/samba/docs/old/Samba3-HOWTO/classicalprinting.html).
The copy operation still provides neither installed printer state nor a vendor
DDI. The existing resolver refuses every selected AddReg directive; that leaves
even ordinary declarative OEM settings outside the supported source plan.

Microsoft's [AddReg reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-addreg-directive)
defines relative-root records, type flags, no-clobber and key-only operations.
Its later NT device-key/security/64-bit behavior is not a Windows 98 printer
registry oracle. Microsoft's period [Windows 95 printer installation chapter](https://techshelps.github.io/MSDN/DNWIN95/HTML/S65E6.HTM)
and R3 establish that installation/registration is a separate class-installer
operation. Decision: extend only the inert plan with typed HKR records. The
protected installer must determine the exact period printer-relative key and
validate reserved values; this parser grants no choice of machine registry root.
Registry execution and the exact 9x registry layout remain P6 work.

Represent declared REG_SZ, REG_BINARY, REG_DWORD (including the four-byte binary
form), KEYONLY and NOCLOBBER in the inert plan. Preserve operational flags for the future
installer; never simulate their effect against the host registry. Unsupported
types, deletes, append/overwrite-only, security sections and absolute roots
fail explicitly. Reject ambiguous conflicting writes rather than silently
applying source order. Bound the plan to 128 records, 255-byte relative subkeys,
127-byte value names, 512 data bytes per record and 16 KiB data total. These are
parser work limits, not Windows 98 limits or memory admission changes. Canonical
relative key/value identities use ASCII case folding; string data retains case.
No path escaping, key aliases, controls or implicit environment expansion.

Do not confuse these declared types with verified Windows 98 class-installer
output. Microsoft's [SDK header comments](https://github.com/tpn/winsdk-10/blob/master/Include/10.0.16299.0/um/SetupAPI.h)
explicitly distinguish 16-bit Windows 95 SETUPX, which ignores the flags' high
word, from SetupAPI. Microsoft's [audio installation example](https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/setuppreferredaudiodevices)
uses four REG_BINARY bytes for the Win98/Me path, whereas the
[period Windows 2000 DDK setup reference](https://bitsavers.trailing-edge.com/pdf/microsoft/windows_2000/097-0002733_Windows_2000_Driver_Development_Reference_Vol_1_2000.pdf)
describes extended types and Windows 95 compatibility. Preserve source flags
and exact bytes; do not silently convert binary settings to DWORDs. Resolving
the exact printer class-installer/engine translation for the required original
packages remains part of P6's period registry oracle. No record here is an
installed registry value, supported callback or usable-package verdict.

Bind every record's key, value name, type, flags, length and exact bytes into a
separate registry-plan digest and include it in media-plan domain version 2.
Both caller-supplied and freshly parsed plans are validated before staging;
metadata-only copying refuses a registry-bearing plan because its old manifest
does not bind these actions. No public ABI or on-disk installed-printer layout
changes. Unsigned-policy behavior, signature verification and executable
eligibility remain separate from this declarative extension.

## Round 7 binary inspection boundary

Research before implementation: the Resource Kit's chapter 11 and chapter 27,
R3/R4/R7/R8 and Samba's printing guide were rechecked. Microsoft's
[PE format](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format)
and Microsoft Press's [NE Appendix K](https://msarchive.pcjs.org/mspl13/msdos/encyclopedia/appendix-k/)
define different import, ordinal, entry and relocation structures. The existing
`sdk/pe/pe.c` and `sdk/win16/ne/ne.c` already implement these mechanisms;
`sdk/win16/rt/ldr16.c` owns actual selectors, dependency binding and entry calls.
Decision: reuse those parsers through a private immutable binary-inspection
view, rather than treating a .DRV/.DLL suffix or an MZ header as qualification.
No upstream implementation or Microsoft payload is copied into this lane.

The inspector owns a byte snapshot and read-only parser metadata. PE mapping
uses ordinary non-executable heap storage, never the PE allocator or entrypoint.
The existing 32 MiB package work bound also caps an individual expanded audit
view; it is a parser work bound, not a process/VM memory admission change.
Require a Windows DLL (PE32 i386 GUI or NE Windows library); refuse native/NT
subsystems, EXEs, managed images, unsupported NE policy and delayed PE imports
that the shared import visitor cannot enumerate. A PE GUI DLL is still not
proof of a Windows 98 printer DDI. Preserve module dependencies even when their
import lists are empty. Preserve exact symbol spelling and ordinal identities;
reject paths, aliases, controls, oversized names and invalid ordinal zero.
Exports report code/data/constants/forwarders; a forwarder is an unresolved
edge, never evidence of a callable local printer callback.

Before exposure, validate both parsers' import/export records and the NE
relocation chains on private temporary segment buffers with symbolic addresses.
These are structural addresses only: no selector is installed, no guest code
runs and no import is claimed resolved. The owning view remains immutable;
caller buffers and visit records may not alter subsequent enumeration. All
large parser/segment storage is heap allocated and released on every failure.

This is an inspection mechanism, not executable admission, signature checking,
DDI support, a dependency resolver or protected installation. The controller
and broker must use their own immutable staged bytes, compare every file hash,
resolve the entire graph against the actual host's named/ordinal exports,
validate the required DDI and preserve account/session lifetime before use.
Period HP/PS packages and P1-P8 remain required; no "usable" result is added.

`pp_binary_link` now supplies graph inspection over an explicit table of those
immutable views and a host-export oracle. Snapshots the table before callbacks;
checks every declared module even without symbols; resolves package filenames,
extensionless .DLL/.DRV identities and NE resident names; refuses ambiguity,
missing names/ordinals, reserved core-file/extensionless/resident-name ownership
and cross-format links.
Normal dependency cycles are allowed. PE forwarders add recursively resolved
edges (name or ordinal), with an eight-edge bound and explicit cycle refusal.
An actual host oracle must affirm module availability and each supported export;
there are no unconditional-success production stubs. Oracle failure/cancellation
clears the result. A host oracle is not supplied by this component's test peer.
The aggregate mapped-view work bound is 32 MiB; per graph there are at most
256 module edges and 8192 imports/forwarders, reusing shared parser work limits.
Per image, export slots are bounded to 4096, export names to 512. No raw guest
address or executable allocation is exposed by the interface.

Remaining integration: construct the graph from installer-owned staged snapshots
and verified per-file manifest hashes; wire the authoritative PE/Win16 host
export inventories; validate the exact original printer DDI and private DEVMODE;
then execute only in the initiating user's helper. Passing an authored export
oracle proves closure against that oracle alone. It cannot establish period
driver compatibility, publisher identity, runtime rights or completed P5/P7.

## Round 8 staged package snapshot decision

Research before implementation: rechecked Resource Kit chapter 11's Printer
Drivers and Remote Installation sections, chapter 27's signature policies,
R3/R4/R7/R8, Samba's printing guide, Microsoft's PE format and NE Appendix K.
R3 separates copying the complete listed set from AddPrinterDriver/AddPrinter.
Decision: connect the existing sealed staging and binary inspectors through an
owned, immutable package snapshot. Validate the expected metadata/source-plan
binding, each file size/hash and the aggregate manifest before exposing any
inspection result. Read all listed data/help files as well as executable files;
inspect every MZ image and require valid images for driver/config and executable
suffixes. Close every opened source on failure. Snapshot caller records before
IO callbacks, enforce the existing file/package/time bounds, and construct the
dependency graph from the owned views rather than caller-supplied image tables.

The local staging adapter runs with the initiating account's ordinary read
rights and accepts only an attempt-owned sealed stage with the exact listed
filenames. It does not parse an on-disk manifest as authority. The expected
manifest and optional source-plan digest must be retained independently by the
controller; a user-provided manifest establishes no trust. File replacement
after snapshotting cannot change retained bytes. Reusing those bytes for a
future broker/driver host avoids reopening a checked pathname.

The package reader snapshots the callback table as well as source records.
Positive status values are refused; partial positive reads remain supported.
Monotonic-clock rollback, per-operation overruns, whole-operation overruns and
cancel/logoff failures clear output and retire the current handle. Parser view
allowance is charged before each PE map/NE inspection, so multiple individually
valid images cannot bypass the aggregate 32 MiB view-work bound. Raw retained
files separately obey the existing 32 MiB package-byte bound. These bounds do
not represent a system-wide physical-memory or process-admission change.

The local adapter uses nonblocking, close-on-exec regular-file reads; on POSIX
hosts it also refuses final-component symlinks. Native FAT has no symlinks.
It polls around local IO and between chunks; it relies on the common disk stack
for an in-flight synchronous syscall's completion/timeout, and cannot preempt
such a syscall itself. The final controller must retain cancellable worker and
session ownership; this helper provides no privileged traversal capability.

The native download handoff pins metadata, target and native callback records
before discovery/copy callbacks. It uses the existing private-descriptor
downloader, snapshots its sealed stage against the retained result, then removes
attempt-owned staging. Only the immutable package survives success. One outer
monotonic work budget covers copy, inspection and cleanup; cancellation/logoff
is rechecked before returning a package. Failure never removes preexisting
staging or publishes a partial package. This still performs no installation.

This mechanism supplies neither an installation broker nor a production export
oracle. Signature policy, catalog verification, exact printer DDI checks,
privileged publication and user/session-bound execution remain separate gates.
Tests using authored exports cannot establish that real original printer
drivers are supported. No rights, system memory limits or loader policy change.

## Round 2 continuation: persistent immutable package generations

Research before implementation: Resource Kit chapter 11 (Printer Drivers and
Remote Installation) and chapter 27 (Signature Checking), Microsoft Q203604
and Q142667, Samba's classical printing guide, and Novell's Client 32 printing
article were rechecked. Q203604 separates copying files, registering the driver
and adding the printer. The next persistence component retains that separation:
a content-addressed package directory is not a registered or usable printer.
Wine's current winspool and Microsoft's current AddPrinterDriver documentation
are useful comparisons, but their NT registry and privilege behavior are not
independent Windows 98 registry oracles.

The [fsync documentation](https://man7.org/linux/man-pages/man2/fsync.2.html)
requires the containing directory to be flushed for durable namespace changes;
[rename](https://man7.org/linux/man-pages/man2/rename.2.html) can replace an
existing empty directory. Repository `syscalls_file.c` and
`posixpath.c:rename_commit` were checked: native rename also has replacement
paths. Decision: require one exclusive, trusted service writer over an already
verified protected local root; explicitly inspect an existing generation and
refuse corrupt/empty/conflicting entries instead of renaming over them. No
claim of safety against a hostile writer to that root is made. The future
broker owns this serialization and kernel role/subject/session/consent binding;
this private storage helper does not grant any of those rights.

Use portable versioned, checksummed records with explicit little-endian fields
and bounded strings, never serialized C padding. Retain the complete metadata,
optional media binding and manifest. Create an exclusive nonce attempt with a
durable intent before copying files. Flush and re-read every copied byte into
an immutable package, then publish the entire generation with one rename and
flush its parent. Check cancellation before rename; after it, report a visible
but durability-uncertain result on a flush failure and never claim rollback.
This is a package-publication fence only; registry, queue, System projection,
references and the full printer commit journal remain separate P6 work.

At exclusive service startup, recover only recognized unpublished attempts
with valid intents and a fully validated namespace. Preserve corrupt/partial
records, links and unexpected files for repair without deleting their contents.
Deletion is idempotent; published generations are never garbage-collected by
this helper. Reopening a generation validates its record, exact file set,
metadata binding, every hash and binary structure anew, and confers no saved
trust or execution verdict. Original printer DDI and period registry/original
HP/PostScript qualification remain required.

The accepted broker exception also requires the store path itself to resist
ordinary client mutation. Repository comparison found `/System/PrintDrivers`
would inherit PROGRAM, allowing Administrator writes. Use the existing SEALED
policy (all subjects may read; only SYSTEM may mutate), as for `/System/Drivers`.
Anchor protection and resolved labels apply to both descendants and 8.3 aliases.
This uses the approved CiukiOS role contract, not a claim that Windows 98 had
XP account isolation. It provides a path boundary only: the future SYSTEM broker
still needs its narrow operation, validation, consent and session checks.

## Round 2 continuation: source cabinets

Research before implementation: R1 chapter 11 (read-only `wrkc11_1.htm`,
lines 173-270) and R3 keep media copying separate from installed printer
state. Microsoft's [1997 Cabinet Format, MSZIP and LZX specification](https://learn.microsoft.com/en-us/previous-versions/bb417343(v=msdn.10))
defines folders, file offsets, optional reserves, block checksums and compression
history. The [SourceDisksNames documentation](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-sourcedisksnames-section)
distinguishes the disk directory containing the cabinet from the per-file
subdirectory, and searches loose files before the named cabinet. Its XP-only
flags are outside the accepted Chicago grammar. The repository's
`sdk/win32/ldr/dxredist.c` already handles cabinets for a different installer;
it does not provide this media provider's held-handle/lifetime semantics.
The pinned [libmspack cabinet controller](https://raw.githubusercontent.com/kyz/libmspack/55d501976171397ccd5d5a7a1ca7da065b1d9a06/libmspack/mspack/cabd.c)
documents LZX's normal 32 KiB frame constraint. Reuse the existing unmodified
LZX decoder and zlib inflater; do not duplicate their external definitions.

Decision: bind an explicit cabinet-relative path in the private INF plan,
without deriving it from a merged file subdirectory. Preserve existing v2
digests for plans without a cabinet; cabinet-bearing plans use a v3 domain
and include every cabinet path. A previous cabinet-bearing binding therefore
fails closed when re-resolved. Only ENOENT from loose/underscore files permits
cabinet fallback; authorization and malformed loose files never do. Decode
only in memory, validate the complete namespace and data before exposing a
requested member, and keep the original source handle for the existing raw
hash/generation checks. Cabinet entries never choose output paths.

Use the existing 8 MiB raw-file, 32 MiB package/work and 128-entry bounds.
MSZIP checks each frame exactly with its preceding dictionary. LZX accepts
ordinary 32 KiB frames (a short final frame), windows 15-21, and no DELTA.
Uncompressed folders and optional header/folder/data reserves are supported.
Quantum, non-ASCII/UTF-8 names, aliases/traversal, ambiguous names, unknown
encodings and exceeded bounds fail explicitly. A lone cabinet that is linked,
or continues a member or CFDATA block, is unsupported through the single-cabinet
entry point; linked sets are the next section's continuation. These limits
do not change kernel memory admission or establish trust, installation, DDI
compatibility, original-driver or period-peer qualification.

The media attempt pins each opened cabinet's path, size, generation and full
hash, refusing a changed generation when later members reopen that path.
One decoded cabinet is cached; every reopen still authenticates the source and
rechecks its raw bytes. Charge unique raw sources and all actual folder decode
work against the existing aggregate bounds, before expansion. MSZIP uses the
repository's zlib 1.3.1 raw inflater with explicit prior-folder dictionary,
exact input consumption, stream end and per-block output size; the
[upstream manual](https://zlib.net/manual.html) and [RFC 1951](https://www.rfc-editor.org/rfc/rfc1951)
were compared with the pinned header/source, without upgrading it.

`pp_media_describe` derives normalized destination metadata and the source-plan
binding for the package reader. `pp_native_media_package` snapshots raw INF,
layout, model, root and callback records before its first callback, reuses the
native media copier, snapshots the sealed stage into immutable binary records
and removes the attempt-owned stage. One outer monotonic budget covers copy,
inspection, cleanup and the final lifetime poll, including time spent inside
that poll. This extends the already accepted snapshot handoff; it creates no
new broker capability or guest executable eligibility. The native provider
fixture uses authored NE bytes inside an authored MSZIP cabinet, not a working
Unidrv/PostScript driver or independent period peer.

## Round 2 continuation: shared connection preparation

Research rechecked on 2026-11-27: Resource Kit chapter 11,
`wrkc11_1.htm` lines 173-285 (read-only local text), Microsoft-authored
[Q203604](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/203/604.HTM),
[Installing a Printer](https://techshelps.github.io/MSDN/DNWIN95/HTML/S65E6.HTM)
and Microsoft's [Point and Print introduction](https://learn.microsoft.com/en-us/windows-hardware/drivers/print/introduction-to-point-and-print).
The first two distinguish files/model discovery, copying, driver registration
and printer creation. Decision: replace the wizard's unconditional assumption
that no server driver exists with actual read-only discovery; sharing a
preparation controller must not turn a successful copy into an installed queue.

`pp_connect` retains the exact queue, copied source callback table and metadata.
It serializes discovery, displayed-metadata confirmation, native source or
explicit INF/media copying, and immutable package handoff. Each discovery/retry
invalidates previous consent and advances a ticket; stale answers cannot copy
or take a later package. Model-only discovery requires the exact model on the
selected INF. Automatic SMB probing tries spoolss first, falling back to RAP
only on missing/unsupported service (`ENOENT`, `ENOSYS`, `EOPNOTSUPP`), never on
access denial, malformed data, timeout or other transport errors. Every retry
rediscovers and requires consent again. No password/mapping mutation occurs.

Only cancellation may run concurrently with the worker; the owner joins it
before viewing or destroying state. Cancellation is permanent, including while
awaiting consent and after copying. Each work operation enforces monotonic
time and the accepted work budget; UI think time is excluded. The retained
source poll checks the initiating session; late results and handoffs check it
again. Temporary files belong to the existing staging pipeline. The controller
owns a successful immutable package until transfer or destruction.

The Printers adapter snapshots its kernel-reported interactive credential and
rechecks it and ACTIVE session state during work; Guest credentials/groups
are refused. Window close/session shutdown cancels and drains the worker.
Every window attempt gets a fresh, single-use dialog ID as well as the core's
revision ticket, so replies from a previous controller instance cannot consent
to a new one. Discovery and copying bypass all queue initialization/writes.
Native copying uses strong nonblocking entropy and the caller's profile Temp;
it never falls back to a machine-wide temporary directory. A successful copy
is disposed with an unsupported-driver result until the real broker/DDI is
available; it cannot create a Text/native fallback queue.

This is a preparation interface, with no Installed state or registry/queue/
store mutation callback. Its UI confirmation authorizes user-mode copying
only, and is not a privileged broker consent receipt. The eventual broker
must bind its own kernel-authenticated subject, session, operation and bytes,
and revalidate signing/DDI support before a serialized printer commit. No
Keep/Replace, period-settings import, NetWare provider, Authenticode verifier
or original printer DDI is supplied by this controller. Its actual discovery
uses existing redirector credentials; the wizard's entered-password/source
authentication interactions remain unconnected. Model-only discovery now uses
the Have Disk and local-source retry path described below. A source
control that reports access denial must not silently probe another protocol
or change shared credentials/mappings. Cross-window duplicate coalescing and
installed-driver conflict resolution remain part of the common installer.

## Round 2 continuation: explicit local installation media

Compared the Resource Kit chapter 11's model-only/local-or-network installation
source behavior, Microsoft-authored [Q203604](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/203/604.HTM)
and the period [Installing a Printer](https://techshelps.github.io/MSDN/DNWIN95/HTML/S65E6.HTM)
with the existing INF/media copier and wizard. The previous implementation only
offered the native driver selector after model-only discovery; the actual
Have Disk flow is now connected to the common preparation controller.
Microsoft's current [SourceDisksNames reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-sourcedisksnames-section)
was also checked for loose-file/cabinet source semantics. Its XP-only flags and
current [Version reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-version-section)
do not establish Windows 98 class-installer/SETUPX behavior. The previously
supported single LayoutFile subset is unchanged; the helper only locates its
explicit basename. No newer directive or runtime capability is inferred.

`pp_local_media_package` accepts one explicitly selected absolute INF path and
the retained discovered model. It snapshots path/model/callbacks before any
callback, reads that INF and its optional declared LayoutFile from the same
directory, resolves the exact model, and feeds the common two-pass media copier.
Only copied ordinary file bytes reach the immutable package reader; no setup
application or vendor callback runs. Raw/SZDD and the existing NONE/MSZIP/LZX
single-cabinet subset work for loose installation media, including a mounted
removable source. Every normalized source-plan field, raw INF/layout hash and
expanded output digest is bound as before. Initial and final snapshots re-read
the source descriptions; missing, changed, malformed and unsupported inputs
fail with no printer/default/capture/store/registry changes.

Private metadata uses the new PP_LOCAL source discriminator and a canonical
absolute native directory, preserving existing peer numbers and serialized
field widths. The metadata digest already includes the source discriminator
and directory. NT/RAP parsers, native discovery and SMB source-file validation
retain their original UNC whitelist: a server response cannot select a local
path. No ABI or public SDK record changed. This source identity is descriptive;
it is never a broker capability, publisher or signing verdict.

Compared host descriptor semantics with the Linux man-pages project's
[open/openat](https://man7.org/linux/man-pages/man2/open.2.html) and
[pread](https://man7.org/linux/man-pages/man2/pread.2.html) documentation.
On POSIX hosts the source root and every ancestor are opened with directory
descriptors and NOFOLLOW; each relative lookup stays beneath the held root.
Every case-insensitive lookup scans at most 8,192 entries and refuses ambiguous
case aliases. Intermediate symlinks, final symlinks and nonregular files fail;
NONBLOCK avoids waiting on FIFO open. Native FAT has no symlink/openat API:
the native branch uses ordinary authorized path opens and retains each source
descriptor through its reads and rechecks. Host directory-fd evidence does not
establish native directory-rename or media-removal race behavior. Native IO
latency is bounded by the VFS; this adapter checks active-work/operation
deadlines and session/cancellation before and after IO, without claiming it can
preempt a blocked local filesystem syscall. Native root/media lifetime still
needs integration qualification.

The wizard enters the existing file picker after model-only metadata consent.
Source failures offer Retry, Have Disk or Cancel, defaulting to Cancel. Retry
re-resolves all files for the same retained model and copying consent; a new
source selection is explicit. Recoverable errors return SOURCE with an error;
timeout, cancellation and logoff fail the attempt. Every dialog has a distinct
single-use ID, including source/retry dialogs. Replayed replies or an edited
printer target cannot select a new source or authorize work. The worker keeps
all source IO off the UI thread and still disposes the byte snapshot with an
unsupported-driver result until the real broker and printer DDI are supplied.
The host UI injects its private staging allocator and discovery adapter; native
profile/credential/entropy service execution is not established by that test.

This implements selection from one mounted source root, not split cabinets
(a later continuation), per-disk/tag validation, multi-disk traversal, the denied-resource password
protocol, arbitrary manufacturer/model selection, Keep/Replace or the original
HP/PostScript execution gates. Those remain explicit P2/P4/P5/P7 work. No
P1-P8 acceptance or installed-printer interoperability is claimed.

## Round 2 continuation: explicitly mounted disk sets

Research before implementation (2026-11-27): reread the Resource Kit chapter
11's installation and Point and Print sections, Microsoft's period
[Q203604](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/203/604.HTM)
and [Installing a Printer](https://techshelps.github.io/MSDN/DNWIN95/HTML/S65E6.HTM).
The [SourceDisksNames reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-sourcedisksnames-section)
distinguishes the disk path and tag/cabinet from per-file subdirectories.
[SetupPromptForDisk](https://learn.microsoft.com/en-us/windows/win32/api/setupapi/nf-setupapi-setuppromptfordiskw)
describes removable-media tag lookup at the root, then the source path, and
file lookup when no tag is supplied. These current references do not supply
a period SETUPX oracle or authorize XP-only separate tag/cabinet flags.

Decision: add a private, explicit map from INF disk IDs to already mounted
absolute roots, with a caller-specified removable-media bit. Copy and bind
the entire map before callbacks; require exactly the selected plan's disks.
Keep the old single-root operation as fixed/unspecified media. Never infer
removability from a pathname or change fixed-media tag behavior. Retain the
disk path separately from the per-file subdirectory. On explicitly removable
roots, validate a declared tag at the root, then the disk path only on
ENOENT; retain and recheck its path, size, generation and two-pass hash.
Tags identify media, not trust. Recheck all used tags at the final source
snapshot, including cabinet tags when loose files exist. A source change
fails and cleans the whole preparation attempt.

The map grants no mount, credential, broker or install authority. Host root
descriptors stay pinned with the existing no-symlink traversal; the native
adapter retains its documented VFS limitations. Multiple simultaneously
mounted disks can share a preparation attempt. Interactive disk swapping,
GUI disk-set collection and split-cabinet traversal remain separate work.

## Round 2 continuation: linked cabinet sets

Research before implementation (2026-11-27): the Cabinet file format is
specified in Microsoft's [MS-CAB] (CFHEADER flags/set ID/cabinet index and the
previous/next cabinet and disk strings; CFFILE folder indices 0xFFFD/0xFFFE/
0xFFFF; CFDATA blocks whose first piece carries cbUncomp==0). The upstream
[libmspack cabd.c](https://github.com/kyz/libmspack/blob/master/libmspack/mspack/cabd.c)
`cabd_merge`, `cabd_can_merge_folders` and `cabd_sys_read_block` are the working
peer reference for merging the last folder of one cabinet with the first of the
next, for requiring identical continued file lists (same order, offsets and
lengths), and for joining split blocks with each piece checksummed on its own.
The Windows 98 Resource Kit chapter 11 and the period Setup documentation say
only that a driver's files may span installation disks; they give no cabinet
set algorithm, so the structure follows [MS-CAB] and the peer reference, not an
invented rule. Disk labels (`szDiskNext`) are informational only: no label ever
selects, authorizes or names a source.

Decision: `pp_cab_open_set` decodes one complete, ordered set of cabinets in
memory (at most `PP_CAB_SET`=32): first without a previous link, last without
a next link, same set ID, cabinet index 0..n-1. Continued CFFILE entries must
repeat the earlier entry exactly (name, size, folder offset, order). The last
folder of a cabinet and the first of the next merge when a member or a split
CFDATA block crosses (also when only a split block does); both must use the
same compression type and the folder keeps one dictionary/LZX stream. A split
piece may end only a cabinet's folder, needs a continuation, and joins within
the 38 KiB compressed-block bound; each piece's checksum covers that piece.
Any inconsistency is EPROTO; the single-cabinet entry keeps EOPNOTSUPP for
linked/continued input. The cabinet layer never names or locates files:
`pp_cab_link` exposes only the validated link fields (names canonicalized as
plain cabinet names, never paths).

The media copier finds the other cabinets only by link name: through a plan file
that declares that cabinet (its own disk and disk path, so removable-media tag
validation and the mounted-root map apply), otherwise beside the named cabinet
(its disk path, then the root only after ENOENT). The named cabinet may be any
member of its set: it walks previous links to the head and next links to the
tail, requiring reciprocal names that never repeat. With one live handle, it
closes the first cabinet, reads and hashes each other cabinet completely under
the shared deadline/budget, reopens and re-hashes the first, and records every
part's disk, path, size, generation and digest. A cached set re-hashes every
other part before another member is served, so a part changed between members
is ESTALE and nothing is staged. A missing continuation is ENOENT (Have Disk
and Retry already treat it as a source error); budget, size and aggregate
bounds are the existing ones, charged once per distinct cabinet.

Remaining limits at that point (closed by the next section except KWAJ/SZDD
split members, which no Windows 98 tool produces, and Quantum): intermediate
cabinets declared only as an unreferenced INF disk, interactive disk prompting.

## Continuation 15: plan disk table, interactive disk switching, source password, KWAJ

Researched and implemented 2026-11-27 (after `date -Is`). Sources: Resource
Kit chapter 11 (build/rskt, read-only), whose Setup text gives no disk-prompt or
cabinet algorithm; Microsoft Learn
[SetupPromptForDisk](https://learn.microsoft.com/en-us/windows/win32/api/setupapi/nf-setupapi-setuppromptfordiska),
[SOURCE_MEDIA](https://learn.microsoft.com/en-us/windows/win32/api/setupapi/ns-setupapi-source_media_a)
and the SPFILENOTIFY_NEEDMEDIA / SPFILENOTIFY_COPYERROR notifications (return
codes FILEOP_NEWPATH, SKIP, ABORT, RETRY; IDF_NOBROWSE/NOSKIP flags; tag file
looked up at the drive root of a new path first, then the original path). Those
pages state a Windows XP minimum, so they are the behavioural contract, not a
claim about Windows 98's SETUPX text; the English strings are proposed. KWAJ/SZDD:
libmspack `szdd_kwaj_format.html` and `kwajd.c` (pinned in
`sdk/win32/lz32/mspack/UPSTREAM.json`); that document says the formats are those
of the MS-DOS COMPRESS.EXE/EXPAND.EXE. Microsoft's LZInit/LZCopy pages name no
format list and no Microsoft page found says Windows 98's EXPAND reads KWAJ.

**Plan disk table (owner decision of continuation 14).** `pp_inf_plan.disks[]`
holds every SourceDisksNames entry (the INF's, then the explicit LayoutFile's,
first id wins) that a plan file references or that names a `.cab` tag; other
unreferenced entries, and malformed entries nothing references, are not part of
the plan (a malformed entry cannot matter unless a cabinet link names it, which
then reports the missing continuation). At most 64 entries (E2BIG), strictly
ascending ids, every file's disk present and identical. The media digest domain
is unchanged (plans 2, 3, 4) unless a cabinet disk exists that no file
references; then it is `media plan 5`: plan 4's fields with the root-map slot
and the per-file cabinet and disk path always present, followed by the disk
count and each disk's id, description, tag, disk path and cabinet. The Python
oracles serialize it independently (`pointprint_disks_cases.binding`). A link
name matching two disks' cabinets is EEXIST (never guessed). The mounted-root
map accepts such a disk as a mapping target; unmapped it is ENOENT when first
needed. The select callback receives a file-less record of the disk
(`pp_inf_disk_file`).

**Interactive disk switching.** A source attempt that ends ENOENT because media
is missing reports `pp_local_need` (reason UNMAPPED, TAG or FILE, disk id,
description, tag, root, disk path, sought file, and every plan disk id) through
`pp_local_media_package_need`; the controller keeps it in `view.need` while in
SOURCE. The sought file is the first path tried, never its SZDD `_` variant; a
declared cabinet replaces it. The wizard shows Windows 98's "Insert Disk"
situation with Retry, Browse and Cancel (Skip is not offered: every listed file
is required, IDF_NOSKIP). Retry repeats the attempt; Browse locates the sought
file, derives the disk root by removing the relative path (or disk path and
tag) from the chosen path, classifies it removable through /dev/media, and calls
`pp_local_need_browse`, which completes an empty map with every plan disk at the
INF folder. Each answer starts a whole new attempt, which re-reads and re-binds
the INF, layout, map, tags and files, under the same consent ticket, so no answer
mixes with an earlier snapshot. This also is the wizard's disk-set collection:
roots are gathered disk by disk as needed, as Windows does, not up front.

**Source password.** Discovery, the driver copy and the network media read that
end in EACCES while the initiating session is live move the controller to
PASSWORD with `view.denied` (the exact `\\server\share`) and `view.resume`.
`pp_connect_password` connects only that share, device-less, in the initiating
session's own mapping store (`pp_native_connect_share`: CIUKI_NETWORK_MAP, the
password list when "save" is chosen, a forced disconnect of an older device-less
connection to the same share when one exists; lettered mappings are never
touched), then returns to the interrupted step with the same ticket. A refused
password stays in PASSWORD; the third refusal in a row fails the attempt. The
wizard prompt masks the entry, names the share and resumes discovery or the
copy by itself. The record sent to the redirector is erased; no SYSTEM or
server-origin credential is used. The prompt asks only for the password (the
session account is used; a user-name field is a later UI step).

**KWAJ.** `pp_kwaj_expand` expands one KWAJ member in memory through the pinned
libmspack decoder with a bounded memory system (8 MiB, poll on every read and
write). Methods 0-4. Beyond libmspack it requires the declared expanded length
(a truncated LZSS/LZH stream is otherwise undetectable), equal declared and
actual lengths, only header flag bits 0-5, data not inside the announced header
fields, and for MSZIP the zero block as the last two bytes. The raw bytes that
were expanded must hash to the held-handle digest (ESTALE otherwise). The
QBasic SZDD variant is not read (LZ32 does not read it). Method 3 (LZ+Huffman)
has no encoder in the independent oracle: its valid streams are decoded only by
the pinned upstream code, which the lz32 facade already ships.

Evidence: 420 mounted-set calls (12 new: a continuation disk no file references
with the plan 5 binding oracle, unmapped and unknown disks, tag mutation, the
prompt answers), 190 local/controller calls (prompt, browse, cancel and the
password-flow scenarios), 232 media cases (87 new, mostly KWAJ and forged disk
tables), the KWAJ sanitizer corpus (cancellation at every poll boundary,
4096+n corruptions per vector), the INF disk-table cases, and the Printers UI
(password prompt, Insert Disk). The rest of P1 and P3-P8 is unchanged and listed in the report: they need the period
registry oracle, the NetWare wire schema, the original HP/PostScript packages,
the Win16 printer DDI host and the kernel broker channel.

## Continuation 16: password prompt, install sequencing, registry layout, Authenticode, broker core, NetWare codec

Implemented 2026-11-27/28 (dates from `date -Is`). It supersedes three statements of "Continuation 15": the disk
table has no bound of 64 (decision 3 of the lead), the source password prompt does not stop after three refusals
(decision 2) and chooses its fields from the server's security mode.

**Source password as Windows 98.** The prompt follows "Enter Network Password": a password only for a share-level
server, a user name and a password for a user-level (NT or Samba user security) server. The mode is the server's own
answer: `CIUKI_NETWORK_SECURITY` (14, the next free number after `CIUKI_NETWORK_DOMAIN_LOGON` = 13 on main; every
other value of that namespace is taken or a flag) makes the kernel run an SMB NEGOTIATE on a private connection and
return `SecurityMode` bit 0 ([MS-CIFS] 2.2.4.52.2 "SMB_COM_NEGOTIATE (NT LM 0.12)": 1 user level, 0 share level) in `index`; no
credential is sent and nothing is kept (`smb_server_security`, `np_server_security`, `network_print_security`). A
server whose mode cannot be learned (no provider, timeout) gets the user-level form: an empty user name means the
session's own account, so nothing is lost. `pp_connect_password` refuses a user name for a share-level server
(EINVAL) and never limits attempts: a refused password keeps the controller in PASSWORD until the user cancels.
Authority is unchanged: the initiating session's own mapping store, no SYSTEM credential.

**P4: Keep/Replace, commit-only application, test page, one attempt per printer** (`pointprint_install.[ch]`,
`pp_store_find`). Detection reads the checksummed records of the protected store's `p-<digest>` generations for the
exact model (case-insensitive) and treats an unreadable record as repair-needed (fail closed, never "not installed").
SAME (the candidate's own manifest digest anywhere in the list) needs no answer; DIFFERENT (the highest revision)
asks "Keep existing driver (recommended)" or "Replace existing driver"; replacing a generation used by printers is
EBUSY, replacing with a lower revision needs its own explicit answer (ESTALE otherwise). The printer name, the default
flag and the DOS capture are only stored until the commit callback applies them together; a failed or cancelled
attempt leaves nothing applied. The test page runs after the printer exists and its failure never undoes the
installation. One attempt per printer across windows: an exclusive lock directory named from the canonical target, owned
by the process and stolen only from a dead owner (EBUSY otherwise: the other window is raised). The wizard's commit
callback is still the broker stub (ENOSYS: "not available on this system yet. No printer was added."): see the broker
channel below. Sources: Resource Kit chapter 11 ("Installing a NetWare Printer with Point and Print", the Add Printer
Wizard sections), Microsoft Q203604 (copy files, register the driver, add the printer are separate steps); the Keep/Replace
wording is the Windows 98 Add Printer Wizard's, the English strings are proposed.

**Registry layout** (`pointprint_registry.[ch]`, inert records, nothing is written). The Resource Kit text (build/rskt,
searched for `Control\Print`, `Environments`, `Printers`, `PrinterPorts`) contains no Print registry path; it only
mentions the WIN.INI sections `[ports]` and `[PrinterPorts]` (chapter 31, `wrkc31_3.htm`) and the spool directory
`Windows System\Spool\Printers`. The layout therefore follows Wine 10.0 (tag `wine-10.0`, commit
`b073859675060c9211fcbccfd90e4e87520dc2c2`): `dlls/localspl/provider.c` `fpAddPrinterDriverEx` (driver key values Version,
Driver, Data File, Configuration File, Help File, Dependent Files, Monitor, Datatype, Previous Names, Print Processor)
and `dlls/winspool.drv/info.c` `AddPrinterW` (printer key values in the alphabetical order Wine writes them, then
Default DevMode); the environment table gives "Windows 4.0" with `\Version-0`. The independent oracle
`pointprint_registry_cases.py` serializes the same values without reading the C sources. WIN.INI `[Devices]` and
`[PrinterPorts]` text is `<driver stem>,<port>` and `<driver stem>,<port>,15,45` (RK chapter 31 lists the sections; the
retry values are the Windows 9x convention). **Risk to qualify:** this is the NT/Wine registry spelling. To my
knowledge, and not verified against a cited source, the Windows 9x client itself keeps the installed driver in the
hardware class key `HKLM\System\CurrentControlSet\Services\Class\Printer\<nnnn>` beside `Control\Print\Printers\<name>`.
The lead's period export (see "Owner material") decides whether the broker writes the NT layout, the 9x layout or both.

**Authenticode** (`pointprint_trust.[ch]`, `pointprint_roots.c`). A bounded verifier authored for CiukiOS from Microsoft's
"Windows Authenticode Portable Executable Signature Format", RFC 2315 (PKCS #7 SignedData, signature over the DER of the
authenticated attributes with a SET OF tag), RFC 5280 (certificate fields, basicConstraints, keyUsage, extendedKeyUsage,
times) and the structure of Wine 10.0 `dlls/wintrust/softpub.c` and `dlls/crypt32` (`msg.c`, `chain.c`): the signer is
found by issuer and serial, the chain is built from the message's certificates to a trust anchor, a countersignature
(`szOID_RSA_counterSign`) supplies the signing time. Wine's WinVerifyTrust is not linked (it needs the whole crypt32,
advapi32 and bcrypt stack); the RSA PKCS #1 v1.5 verification and the hashes (MD5, SHA-1, SHA-256/384/512) are BearSSL 0.6
(already vendored). Definite-length DER only (BER indefinite lengths and multi-byte tags are UNSUPPORTED, never
accepted), no allocation, no I/O, bounded certificates (16) and chain (8), RSA up to 4096 bits. It returns a statement
about bytes, never an installation decision: `PP_VERIFIED`, `PP_UNSIGNED` (no certificate table, or a Win16 NE
driver, which cannot carry one), `PP_INVALID_SIGNATURE` (digest mismatch, bad signature, untrusted root, expired or
not yet valid, wrong usage or CA) and `PP_UNVERIFIED` (unsupported algorithm or encoding, and any package with a `.cat`
catalog: the Windows catalog verifier is not implemented, so a catalog is never reported as Signed). The policy table
of "Copy integrity, signatures and execution" (L1: Windows 98's Driver Signing policy 0/1/2, default 0) is applied by
`pp_signature_action` on this verdict, only where the policy asks for it; the stricter "refuse every invalid signature
under policy 0" is not adopted. Trust anchors (`third_party/pointprint-roots/`, regenerated and checked by
`generate_roots.py`): the 70 certificates of Mozilla NSS tag `NSS_3_4_RTM` (2001) whose trust object has
`CKA_TRUST_CODE_SIGNING = CKT_NETSCAPE_TRUSTED_DELEGATOR`, plus the two Microsoft roots published at
`microsoft.com/pki/certs` ("Microsoft Root Authority" 1997-2020, "Microsoft Root Certificate Authority" 2001-2021); the
files' SHA-256 are in the README there. This is Mozilla's historical list standing in for the Windows 98 root store,
which this repository does not hold (see "Owner material").

**Broker core** (`pointprint_broker.[ch]`). The portable part of the SYSTEM broker of the user-security-kernel
amendment: every privileged effect is a callback; the function decides and sequences. `pp_broker_commit` takes the
subject from the kernel (never from the request), refuses Guest (EACCES) and an unknown role, validates the target
grammar, rechecks the session, compares the request's manifest digest and model with the broker's own immutable
snapshot (ESTALE), asks the consent callback (bound to subject, target and generation), re-detects the installed
generation itself and refuses a client view that no longer matches (ESTALE), applies Keep/Replace/busy/downgrade again,
applies the signature policy (BLOCK is EPERM, WARN without the user's Continue is EAGAIN with the verdict in the result;
a kept driver is not re-judged), and only then, after a final session check, publishes into the store, journals
PUBLISHED, registers the driver key (journals DRIVER_REGISTERED), checks the session again, creates the user's printer
(journals PRINTER_CREATED). The store publication is content-addressed and never rolled back; a failed first-time
registration removes only the driver key this call wrote; a replaced or kept key stays (it describes a complete
published generation); a failure after the printer exists is never reported as a rollback. Host test: authority, stale view, policy, Keep/Replace, effect failures, plus
a cancellation sweep over every poll position (success, or no printer and no leftover new driver key).

**The broker channel (not implemented, interface needed).** Nothing delivers a request to the broker yet. The channel
the lead must provide, by the pattern of the registry and ACCOUNTS brokers: a SYSTEM service that accepts a connection
from the kernel's authenticated channel, receives `{subject (uid, session, role) from the kernel, struct
pp_install_request, acknowledged, staging reference}` and returns `struct pp_broker_result` plus errno; the kernel
consent record per (subject, target, manifest digest) that `ops->consent` reads and that the wizard's confirmation
creates; `ops->poll` bound to the session's liveness; `registry_put`/`registry_remove` over the existing registry broker;
`printer_create` into the initiating profile; a durable journal for `fence`. The staging reference must name a directory
the broker re-opens with `pp_stage_package`/`pp_package_open` itself and verifies against the manifest digest (the
package handed over is never a client path). The client side replaces `install_commit_missing` in `apps/printers/main.c`.

**NetWare** (`pointprint_ncp.[ch]`). A bounded codec for the bindery read path, from ncpfs 2.2.6 (Debian
`ncpfs/2.2.6-9`; `lib/ncplib.c` sha256 `fba8486f...cefeb8f`, `lib/queue.c`, `include/ncp/ncp.h`): NCP function 23 with the
big-endian length of subfunction byte plus arguments (`fill_size`), subfunctions 53 (Get Bindery Object ID), 55 (Scan
Bindery Object), 60 (Scan Property) and 61 (Read Property Value, segments of 128 bytes starting at segment 1 with the
"more segments" flag), reply decoders with ncpfs's minimum lengths (54, 57, 24, 130) and strict name fields, and a whole
value reader bounded to 32 segments. The NCP header and the transport (IPX or NCP over TCP/IP, signing) are the
transport's. The Microsoft Point and Print property of the bindery queue (the driver model and the server or directory
that holds the files) is private to Microsoft's Client for NetWare Networks: Resource Kit chapter 11 only says the
information is stored "in the NetWare bindery or the NDS tree" and gives no property name or format, and no source this
project can cite defines it; the decoder is therefore not written. The queue job calls (subfunctions 121 and 127,
`ncp_create_queue_job_and_file`, `ncp_close_file_and_start_job`) are in the same source but need the 280-byte job
entry layout of `nwcalls.h` and a transport; they are the next NetWare step, not done. CiukiOS has no IPX or NCP
transport today.

**Owner material** (what only the owner can provide):
1. A period Windows 98 (or 98 SE) registry export after installing one local and one Point and Print printer
   (`HKLM\System\CurrentControlSet\Control\Print`, `HKLM\System\CurrentControlSet\Services\Class\Printer`,
   `HKLM\Software\Microsoft\Windows\CurrentVersion\Print` if present, `HKLM\Software\Microsoft\Driver Signing`,
   `WIN.INI` `[Devices]`, `[PrinterPorts]`, `[ports]`).
2. The Windows 98 root store: `HKLM\Software\Microsoft\SystemCertificates\ROOT\Certificates` (or the 98 `wintrust` and
   `softpub` data) exported from the period installation, to replace the Mozilla NSS 3.4 stand-in list.
3. The original driver packages: HP LaserJet (PCL, Unidrv minidriver) and a PostScript printer (PSCRIPT.DRV with its
   PPD) for Windows 9x, from the owner's driver pack.
4. A NetWare 3.x/4.x server capture (a pcap, or the bindery dump of a queue after "Set Printer Model") from a Windows 98
   Client for NetWare Networks configured for Point and Print, to define the printer property.
5. A Windows 98 install with a Point and Print connection to an NT server and to a Samba server, with a packet capture, to
   qualify the SMB and RAP interoperability.

**Depends on the Win16 plan (after the beta).** Executing Windows 9x printer drivers (P7): the 16-bit printer DDI, the
Unidrv minidriver interface and PSCRIPT inside the Win16 host; the DDI import inventory that decides "unsupported import
or DDI" refusals. The broker core, the verifier and the registry projection do not depend on it.

## Continuation 17: registry layout, the broker channel, wizard commit, NetWare queue jobs

Implemented 2026-11-28 (`date -Is`). It supersedes the registry spelling of "Continuation 16" (decision 1 of the lead): the
driver key has no `Version-N` level.

**Registry layout (decision 1).** Windows 9x keeps printers and drivers under
`HKLM\System\CurrentControlSet\Control\Print`: `Printers\<name>`, `Environments\Windows 4.0\Drivers\<driver name>`,
`Monitors` and `Providers`. What the sources establish and what they do not:
- Windows 95/98/Me use `HKLM\System\CurrentControlSet\Control\Print\Printers` (value `Default` names the default printer):
  Microsoft Knowledge Base Q143274 ("Retrieve Printer Name from Windows 95/98/Me Registry in VB",
  `GetCurrPrinter = RegGetString$(HKEY_CURRENT_CONFIG, "System\CurrentControlSet\Control\Print\Printers", "Default")`) and
  MSDN Technical Article "Tip 146: Retrieving the Printer Name from the Windows 95 Registry" (31 Aug 1995).
- The `Windows 4.0` environment name and driver version 0 for Windows 95/98/Me: [MS-RPRN] 2.2.1.5.2 DRIVER_INFO_3 (driver
  version 0x00000000 is the Windows 95, Windows 98 and Windows Millennium Edition driver); Wine 10.0 `dlls/localspl`
  environment table. The `Environments\Windows 4.0\Drivers\<name>` key with the value names Configuration File, Data
  File, Driver, Datatype, Dependent Files, Help File, Monitor, Version: Wine `documentation/psdrv.reg` at tag
  `wine-20000716` (a Windows 4.0 sample), and the printer key's Name, Port, Print Processor, Printer Driver, Attributes,
  Priority, Status, Default Devmode from the same file and from Microsoft KB Q102966 "Registry Entries for Printing"
  (the NT-era description of the per-printer key, Share Name included).
- Not established by any source this project can cite: a Windows 98 export of these keys. The Windows 98 Resource Kit text
  (build/rskt) has no `Control\Print` path; Microsoft TechNet's "Windows 95 Printing and Fonts: The Basics"
  (cc751102) says only that "all information about an installed printer is stored in the Registry"; "Point and Print Setup
  for Windows 95 Printers" (cc768076) names the PRINTER$ share and the NetWare bindery but no key. The `Services\Class\Printer\<nnnn>`
  hardware-class key a Windows 9x client also keeps is therefore **not** written, and `Start Time`/`StartTime` (Wine's
  2000 sample spells it with a space, NT without) stays the NT spelling. The owner's period export (Owner material 1) closes
  both; until then the record is the one of the lead's decision.
- `pp_reg_driver` now writes `...\Environments\Windows 4.0\Drivers\<model>` (constant `PP_REG_DRIVERS`);
  `PP_REG_MONITORS` and `PP_REG_PROVIDERS` name the other two keys. The broker never creates a monitor or a provider
  (user-security-kernel.md), so they are names for refusal tests and for the registry adapter's path allowlist.

**Root store (decision 3), error mapping (decision 4).** Unchanged list (Mozilla NSS 3.4 and the two Microsoft roots).
The broker's errno values are translated at the API boundary by `pp_win32_error` (pointprint_client.h), the table the
Windows-facing callers (winspool AddPrinterDriver/AddPrinterConnection, the Add Printer wizard's text) use:

| Broker result | errno | Win32 error | Why |
| --- | --- | --- | --- |
| Guest, no or foreign consent, protected store | EACCES | 5 ERROR_ACCESS_DENIED | |
| Driver Signing policy 2 (Block) | EPERM | 5 ERROR_ACCESS_DENIED | a refusal by policy; no more specific documented code fits |
| Policy 1 needs the user's Continue | EAGAIN | 1237 ERROR_RETRY | the wizard asks; an API caller retries with consent |
| Replacing a driver other printers use | EBUSY | 3001 ERROR_PRINTER_DRIVER_IN_USE | Windows' own code |
| Package, consent or installed state no longer matches | ESTALE | 13 ERROR_INVALID_DATA | |
| Printer already exists | EEXIST | 1802 ERROR_PRINTER_ALREADY_EXISTS | Windows' own code |
| No broker running | ESRCH | 1722 RPC_S_SERVER_UNAVAILABLE | the spooler service is unreachable |
| Bad parameter, name too long, no memory, disk full, timeout, cancel, not implemented | EINVAL, ENAMETOOLONG, ENOMEM, ENOSPC, ETIMEDOUT, ECANCELED, ENOSYS | 87, 206, 14, 112, 1460, 1223, 120 | |
| Anything else | | 31 ERROR_GEN_FAILURE | |

Codes are from Microsoft's "System Error Codes" pages and Wine 10.0 `include/winerror.h`. The block case maps to
ERROR_ACCESS_DENIED because I found no documented Windows code for "driver signing policy refused the install" that
spooler clients receive (ERROR_PRINTER_DRIVER_BLOCKED, 3014, means a driver known to be unreliable): decision for the lead
if a different code is wanted. The Win32 winspool entry points that would call it (AddPrinterDriver, AddPrinterConnection
to an external driver) are not connected to the broker yet.

**The broker channel.** Kernel: role `CIUKI_SECURITY_ROLE_PRINT` = 10, service `CIUKI_SECURITY_SERVICE_PRINT` = 8, call
101 operation `CIUKI_SECURITY_PRINT_CONSENT` = 25 (the highest numbers on main are role 9, service 7, operation 24; no syscall
or message number added), record `struct ciuki_security_print_consent` (256 bytes) and its table in
`src/kernel/include/ciuki/print_consent.h`; rules in user-security-kernel.md "Point and Print broker channel". Service
`apps/printbroker` (`main.c`, `server.c`, `registry_w32r.c`, `build_printbroker.py`): a CSC1 loop over the accounts
`kernel_sys` seam like the registry broker's (accept, whole requests only, 5 s stream deadline, one reply), the request
handling `pointprint_service.[ch]`, the registry effects through the registry broker's Win32 protocol (W32R CREATE, SET,
DELETE_KEY and QUERY over `reg_remote_win32`, strings as UTF-16LE, only the driver key may be written or removed, the
Driver Signing `Policy` is read). Client `pointprint_client.[ch]` over the logon CSC1 client (`lgn_client_*`, wire in
`pointprint_wire.h`): COMMIT, FINISH, REMOVE. The sequence of one installation:
1. The wizard's final confirmation calls GRANT (kernel consent for this user, queue and manifest digest).
2. The client writes the verified package snapshot into a fresh sealed `pp-<nonce>` directory of its own profile Temp
   (`ppc_restage`) and sends COMMIT (the request carries the install choices and the metadata proposal, never a subject).
3. The broker asks the kernel for the link's peer and the consent (CHECK, not consuming; the answer carries the profile path),
   refuses a stage outside that profile (`pps_stage_allowed`), reads `manifest.pp`, requires its digest to be the consented
   one, snapshots the files into its own package (hashed against the manifest chain) and runs the checked commit sequence
   (`pp_broker_commit` with `defer_printer`): signature policy, Keep/Replace, publication, journal PUBLISHED, driver key,
   journal DRIVER_REGISTERED. The reply says `pending`, or carries the refusal and the verdict (a refusal travels in the
   reply body; the CSC1 frame status is for malformed requests only).
4. The user's own process creates the printer (`cp_add_printer`, default, capture, the binding line in
   `<queue>/pointprint.bind`) and sends FINISH. On success the broker journals PRINTER_CREATED, records the reference
   (uid, generation, printer name) and spends the consent; on a creation error it removes the driver key this call wrote
   (a replaced or kept key stays) and the client returns that error. A client that vanishes between 3 and 4 leaves the
   driver key and the generation (a complete published generation), no reference, a journal ending at DRIVER_REGISTERED.
5. REMOVE releases a printer's reference (its owner, or an administrator); in-use counts come from the references, so a
   driver other printers use can never be replaced (`EBUSY`).

The core change that makes step 4 possible is `defer_printer`/`pp_broker_finish` in `pointprint_broker.[ch]`; under KEEP
the pending generation is the installed one. `pp_install_commit` treats the callback's `-EAGAIN` (the signature warning,
nothing applied) as "stay READY": the Printers app shows "Continue / Cancel" with the verdict, sets the acknowledgement and
asks again; `EPERM`, `EBUSY`, `EACCES`, `ESRCH` have their own text (Italian catalog complete, `l10n.py check`).

**NetWare queue jobs.** `pp_ncp_create_job`, `pp_ncp_parse_create_job`, `pp_ncp_close_job` (`pointprint_ncp.[ch]`): subfunction
121 "Create Queue Job And File" (request: length word 285, subfunction, queue ID big-endian, the 280-byte NetWare 3.11+ job
structure; reply: the first 78 bytes) and 127 "Close File And Start Queue Job" (length word 9, queue ID big-endian, job number
little-endian). Sources: Ralf Brown's Interrupt List, Int 21/AX=F217h/SF=79h and Table 02210 (the 280-byte structure and the
reply fields to offset 0x4E; it does not cover 127); ncpfs 2.2.6-9 `lib/queue.c` and `include/ncp/ncp.h` as fetched from
`sources.debian.org/data/main/n/ncpfs/2.2.6-9/` (the same layout, `ncp_add_dword_hl` for the queue ID, `ncp_add_dword_lh` and
`DVAL_LH` for the job number, 78 reply bytes). The Micro Focus NCP reference and Wireshark's `ncp2222.py` were unreachable
(HTTP 403, a bot check), so the byte order of the other multi-byte fields is **not verified**: the encoder writes only values
where order cannot matter (target server `FFFFFFFF`, execution time `FFFFFFFFFFFF`, type 0, flags 0, zero station, task
and object fields) and the reply decoder returns every other multi-byte field raw. Still missing for P3: the printer
property schema, the file-write calls that send the job bytes with the returned handle, and the IPX/NCP transport.

**Package build.** `apps/printbroker/build_printbroker.py` is registered in `apps/build_apps.py` and `scripts/build_image.py`
(`/system/services/` is already in the SFC set). The link of its sources with `ciuki-cc -lreg` has no unresolved symbol
(verified with a shadow of this tree's `abi.h`, the installed SDK predating the new numbers).

**What the host tests cover** (`test_pointprint.py`: `test_broker_channel`, `test_broker_core`, `test_netware_ncp_codec`,
the credentials suite `fx-pointprint c17 H01`, the Printers UI suite): P1/P2 install through the real client, loop,
service, core, store and registry adapter over an authored kernel; P5 tampered byte and forged metadata; signature policy
read from the registry; P6 failure after registration, abandoned commit, Keep/Replace/in-use/release/replace, startup
recovery; P8 Guest, missing, foreign, wrong-queue and wrong-digest consent, stage outside the profile, logoff, registry
refusal and half-written key, the registry write allowlist; the kernel consent table (grantor, subject, expiry, bound,
session end). **They do not cover** a real kernel boot of the role (QEMU/hardware), the SYSTEM process's view of the
user's profile path (the kernel's profile string is opened as given), or the registry broker accepting W32R from the
SYSTEM role (the host peer decodes the wire as documented in `w32/server.h`).

## Continuation 18: the broker's assumptions as host tests, deletion, the binding reader, recovery, NetWare transport

Implemented 2026-11-28. No syscall, message, ABI constant or struct changed (the numbers of continuation 17 stand: role 10,
service 8, call 101 operation 25; the lead reconciles them at merge).

**Policy-2 refusal code (decision 2).** One search of Microsoft's driver-signing documentation and of the SetupAPI/spooler error
lists found no code that spoolss or SetupAPI return for "the Driver Signing policy blocked this install": the pages describe the
Block setting only as refusing the installation ("Troubleshooting Driver Signing Installation", "Code signing for device drivers",
learn.microsoft.com / TechNet cc975910); the codes that appear are Windows 2000+ SetupAPI device-install codes (CM_PROB_UNSIGNED_DRIVER,
0xE0000242-class) that belong to PnP device installation, not to the Windows 98 spooler. **Kept: ERROR_ACCESS_DENIED (5).**

**Assumptions turned into host tests (decisions 3-5).**
1. *Registry broker admission* (`tests/host/net/pointprint_registry_broker_test.c`, `test_pointprint.py::test_registry_broker_admission`):
   the print broker's real registry client (`apps/printbroker/registry_w32r.c`) linked with the PRODUCTION registry broker
   (`apps/registry/broker.c`), the production Win32 hive (`apps/w32srv/registry.c`, `storage.c`, `defaults.c`) and libreg's transport;
   only the kernel boundary is a spy, answering exactly what `apps/registry/kernel_adapter.c` builds from QUERY_PEER for a SYSTEM service
   (uid 0, session 0, not interactive, no groups, role 10). The SYSTEM print role is admitted (`rb_connect`, `admin()` treats uid 0 as an
   administrator) and creates, replaces and removes `HKLM\System\CurrentControlSet\Control\Print\Environments\Windows 4.0\Drivers\<model>`:
   the key is addressable in the Win32 hive view (`wr_walk`), values are UTF-16LE strings/MULTI_SZ/DWORD, a replace is complete, `Drivers` survives
   a removal, the key is in the machine hive after `rb_flush` and after a reload (`wr_init_secure` on the bytes written, only below
   `/System/Security/Registry/Machine/`), `Software\Microsoft\Driver Signing\Policy` is read (absent = Windows 98 default 0, an
   administrator's value 2 is returned) and the client's allowlist refuses `Printers`, `Run`, `Monitors` and nested names. A Standard user and
   a Guest read the Printers layout (HKLM open 0x20019) and cannot create, delete or open it for write (ERROR_ACCESS_DENIED, no hive write).
2. *Path policy* (`tests/host/security/file_enforcement_test.c::test_printer_broker_paths`, in the existing H04 suite over the production
   `security_policy.c`/OWNER/VFS): SYSTEM creates `/System/Security/PrintDrivers` (SECRET), a directory and a file below it, renames the journal
   file in place and removes them; Administrator, Standard, Guest, REMOTE administrator and REMOTE member are refused open/create/mkdir/unlink/rename
   (native and Win32). SYSTEM creates `/System/PrintDrivers/store/g-0001/<file>` (SEALED): every other subject reads it and none changes it.
3. *SYSTEM's view of the user's profile path* (same function): `security_session_profile`, whose string the consent CHECK returns, is the string the session's
   `USERPROFILE` carries (`spawn.c:547`, `profile_root_path`), and the namespace is one global tree: SYSTEM (uid 0) opens and reads
   `<profile>/Temp/pp-<hex>/manifest.pp` that the consenting user created; a different standard user cannot. The profile root is an OWNER-recorded
   PROFILE object, so `policy_check` reaches its `uid == 0` allowance (a profile *directory without an OWNER record* is DENY for everyone, including SYSTEM,
   which is the case the production profile provisioning avoids).
4. *Finding, for a decision*: the printer configuration is the MACHINE file `C:\WINDOWS\SPOOL\printers` (`print.c config_base`), and the same test records that the
   path policy refuses a Standard user `O_TRUNC`, `printers.tmp` and `config.lock` below `/Windows/SPOOL` (read is allowed): every writer of the printer list
   (`cp_add_printer`, `cp_remove_printer`, default, capture, the Printers app's user-side creation between the broker's COMMIT and FINISH) runs as the user, so on
   an image a Standard user's Add Printer, Point and Print commit and Delete Printer fail with EACCES unless an administrator does them. Windows XP keeps per-user printer
   *connections* in the user's profile and machine printers need Administrator rights. Needs a decision: (a) a per-user printer configuration under
   `<profile>/Settings/Spool` that readers merge with the machine list, or (b) these operations are administrator-only on this image.

**What still needs a QEMU boot (exact markers, for the lead).** Boot with an image carrying `/System/Services/printbroker` (`apps/printbroker`), then:
- serial/klog: `[supervisor]` spawn of role 10 (no `[supervisor] ... unavailable` for the print role) and **`[printbroker] ready`**; the failure markers are
  `[printbroker] refused: not the SYSTEM service`, `[printbroker] start failed: <errno>` and `[printbroker] journal recovery incomplete: <errno> (retried every minute)`.
- as a Standard user in the Printers app: Add Printer > Network printer to a modelled server; the broker's accepted link (CSC1) and one COMMIT; the registry broker log
  line `[registry] ...` for the SYSTEM link must not say `lease refused` (decision 4 of continuation 17); the machine hive must contain
  `System\CurrentControlSet\Control\Print\Environments\Windows 4.0\Drivers\<model>` after `reg query`-style read from a user session (Registry Editor, read only).
- `/System/PrintDrivers/store/p-<digest>` and `/System/Security/PrintDrivers/{journal,refs}` exist after the commit, are unreadable to the user (journal/refs) and readable
  (store), and the stage `Temp/pp-<hex>` of the user is read by the broker without `EACCES` (decisions 3 and 5).
- the finding 4 above: whether the Standard user's `cp_add_printer` succeeds on `/WINDOWS/SPOOL`.

**Delete Printer (Printers app).** Printer menu "Delete Printer" (Delete key) and the printer context menu; the question names the printer and counts its waiting
documents (the wording is not from the Resource Kit, which has no text for it; it follows the Windows 98 printers-folder prompt in sense only). Yes cancels the printer's
documents (`cp_purge`), waits for the queue worker to clear them (5 s; a printer whose documents are still queued is never removed: `EBUSY`, "still being cancelled"),
then `cp_remove_printer` (print.c): the printer leaves `printers`; a deleted default hands over to the first remaining printer (as `DeletePrinter` already did in
the Win32 layer); the DOS capture of its slot, its offline flag and its driver binding go with it and are reset again whenever `cp_add_printer` reuses the slot, so nothing
of a removed printer reaches the next one. The last printer cannot be deleted (`ENOTEMPTY`: every reader requires a default printer); it is stated in the UI. After the
removal the broker's reference to the generation is released (`ppc_remove`; a failure is reported in the status line, the printer is gone either way, and the reference
is the broker's to reconcile).

**The binding reader.** `<config>/pointprint.bind`, one line `"<slot> <64-hex manifest digest> <model>\t<printer name>\n"` (format in `apps/libprint/binding.h`, shared by
the native queue and the Win32 layer). `cp_binding_set/get/clear` (print.c) rewrite the whole file under `config.lock` (the old code appended and could not forget a slot); a line
matches only with the printer's slot AND name; a damaged file means *unknown* binding (`EILSEQ`). The design rule "every reader must refuse an unknown external-driver
binding rather than render as Text" is enforced for the readers of this tree: `cp_submit_text/image/doc` (through `options()`) and `cp_submit_emf`
refuse a bound printer with `ENODEV` while no driver host is registered (`cp_bound_driver_host`, the seam the Win16/Win32 DDI host of P7 sets), and
the Win32 layer (`sdk/win32/gdi32/printing.c`) refuses EMF `StartDocPrinter` and `CreateDC`/`CreateIC` for it with ERROR_UNKNOWN_PRINTER_DRIVER (1797); RAW jobs
(`cp_submit_raw`, `cp_submit_file`, DOS capture, RAW datatype), `OpenPrinter`, enumeration and every property call are unaffected. `install_create` now writes the binding through `cp_binding_set` and removes the printer again
when the binding cannot be written (it would print as a text printer). **Consequence for the user, stated plainly:** until the driver host exists, a Point and Print
printer accepts RAW jobs only (and the wizard's test page, rendered text, is refused with the explanation "no driver host"). The kernel DOS capture reader
(`src/kernel/vm/dosvm_print.c`) submits RAW and does not read the binding (not changed). `DeletePrinter` (Win32) and `AddPrinter` drop the slot's binding line.

**Journal-driven recovery (broker).** Journal lines carry the UTC second (`"<phase> <hex> <uid> <utc>"`, old lines without it count as old); phase 4 `RECONCILED` is new.
`pps_reconcile(min_age_s)` settles every group whose highest phase is PUBLISHED or DRIVER_REGISTERED, that no live pending commit holds (`pps.open`, one entry per
COMMIT awaiting its FINISH) and whose last line is at least `min_age_s` old: a printer already references the generation -> the journal gets PRINTER_CREATED (the
fence was lost), nothing else; another generation of the model is referenced -> the model's driver key is re-registered from that generation (an abandoned Replace
must not leave the key describing files no printer uses); otherwise the key is removed (the published generation stays: no deletion of published generations exists).
A group whose generation cannot be read, or whose registry effect fails, stays open and the pass returns the error ("repair needed", nothing guessed). The service
runs the pass at startup with no age bound (no link can be pending after a restart; `pps_journal_compact` first drops closed groups) and every 60 s with the
consent lifetime (`PPS_RECONCILE_AGE_S` = 600) as the bound; a startup pass that failed (registry not ready) retries without the bound. The abandoned commit of
continuation 17 therefore still leaves the key and the journal at DRIVER_REGISTERED until the bound passes.

**NetWare (P3).** Sources read for this round (ncpfs 2.2.6-9, `sources.debian.org/data/main/n/ncpfs/2.2.6-9/`, GPL, code not copied): `include/ncp/kernel/ncp.h`
(NCP_PTYPE 0x11, NCP_PORT 0x0451, 0x1111/0x2222/0x5555/0x3333/0x9999, 7- and 8-byte headers), `lib/ncplib.c` (`do_ncp_call`: sequence per call, up to 20 sends, 3000 ms
each, foreign replies dropped without using a retry; `ncp_connect_ipx_addr`/`ncp_finish_connect`; `ncp_login_encrypted` 23/24), `lib/filemgmt.c` (`ncp_write`,
function 73: reserved byte, 6-byte handle, offset BE32, count BE16, data), `lib/queue.c` and `lib/ncplib_i.h` (`ncp_reply_queue_job`, `ConvertToNWfromDWORD`: the 6-byte
handle is `(JobFileHandle+1)` LE16 then `JobFileHandle` LE32; the close call uses the job number only), `include/ncp/ncp.h` (`nw_queue_job_entry` offsets, 280 bytes),
`include/ncp/ipxlib.h` and `lib/resolve.c` (SAP: IPX type 4, socket 0x0452, nearest 0x0003 / specific 0x000E queries, responses 0x0004/0x000F, 64-byte entries).
`apps/libprint/pointprint_ncp_ipx.[ch]` implements SAP lookup, the NCP service connection over a datagram seam (`struct pp_ipx_ops`, to be bound to the kernel's AF_IPX socket),
bindery reads over it (`pp_ncpc_bindery_ops` for `pp_ncp_read_value`) and `pp_ncpc_send_job` (create 23/121, writes in 512-byte pieces, close 23/127); tested against an authored server model
(`tests/host/net/pointprint_ncpipx_test.c`: exact slot-request and header bytes, lost replies retransmitted once, stray/short/foreign replies ignored, completion codes, never-started job on failure,
20 x 3000 ms before ETIMEDOUT, cancellation). **Not done, and why:** (1) the printer property schema: neither Novell's "Point and Print for Client 32" articles (ana19961107, ana19970505)
nor Microsoft's TechNet "Point and Print Setup for Windows 95 Printers" (cc768076) names the bindery object, property, type or format; they say only that Setup Point and Print (an Admin/Supervisor
equivalent) writes a driver path and a printer model and that `MSPRINT.INF` lists the files: **Owner material 4 is unchanged**, nothing is decoded or guessed; (2) login: the encrypted login needs
`shuffle`/`nw_encrypt`, which were not read, and the plain 23/20 login would put a password on the wire in the clear: the transport takes an already authenticated connection; (3) removing a
created-but-unfinished job (queue operator calls) and NDS; (4) binding the datagram seam to the kernel socket and a UI for NetWare queues. The earlier byte-order caveat on 121/127 is closed for what ncpfs
shows (queue ID big-endian, job number little-endian, file handle little-endian dword).

**Win32 winspool wiring to the broker (not done, interface stated).** `AddPrinterDriver`, `AddPrinterDriverEx` and `AddPrinterConnection` to an external driver are not implemented in the Win32 layer. A Win32 process runs the
gdi32 code in its own address space with the Win32 file services only; it has no CSC1 client and no kernel security call. The connection needs a w32srv relay: a new W32 server request that carries
the DRIVER_INFO_2/3 names, the source directory and the user's choices to the native Printers/broker client (`ppc_*`) of the same session, and returns `pp_win32_error` values. Until the lead decides to add that
request (w32srv protocol numbers), the Win32 layer only honours what exists in the queue (bindings, deletion, refusals above).

## Continuation 19: per-user connections, empty printer list, winspool relay, NetWare login/removal/socket

Decisions of the lead (directive "Continuation 19"). Date of writing: 2026-11-28.

**Per-user connections (decision 1).** Windows XP keeps a Point and Print connection per user (`HKCU\Printers\Connections`) and local printers per
machine; a Standard user connects without an administrator and deletes their own connections. Sources: Microsoft's troubleshooting article
[Error when you try to install a shared network printer](https://learn.microsoft.com/en-us/troubleshoot/windows-server/printing/cannot-install-shared-network-printer-locally)
(Point and Print restrictions are per-user policy) and Microsoft Q&A threads that describe the per-user/per-machine split
(e.g. [Stale printer entries from a retired print server](https://learn.microsoft.com/en-us/answers/questions/6037275/stale-printer-entries-from-a-retired-print-server));
**no official Microsoft page documents the key layout, so the split (per user / per machine) is taken from the lead's decision and the forum descriptions, not from a specification.**
Layout: the machine list `CP_ROOT/printers` is unchanged (slots 0..7; the kernel DOS capture and every older reader still parse it); the user's connections are
`<profile>/Settings/Spool/connections` (`apps/libprint/userqueue.h`, valid profile roots only), slots 8..15, record `struct cp_config_file` with magic `CP_USER_MAGIC`.
`cp_config_load` returns the merged view (`cp_view_merge`, shared by print.c, the Files printers folder and the Win32 layer); slot numbers are the merged numbers in jobs, capture, bindings and offline flags;
the default is the user's own choice while installed, else the machine's, else the first printer. `cp_add_connection` (network ports, no administrator) and `cp_add_printer` (machine list,
administrator) are separate; `cp_remove_printer` removes a connection from the user's side without rights. The DOS capture record is version 2 (`CP_CAPTURE_MAGIC` 0x32504143, "no printer" = 16);
version 1 records are read as machine slots. The Printers wizard and the Point and Print commit create network printers as connections.

**No printer installed (decision 3).** Windows lets the user delete every printer. `cp_remove_printer` no longer refuses the last printer; `cp_config_has_default` is the test readers use; submissions
return `ENODEV`, the print/page dialogs show comdlg32's text for PD32_NO_DEVICES ("Before you can perform printer-related tasks ... you need to install a printer"), the Win32 layer enumerates nothing and
`GetDefaultPrinter` returns ERROR_FILE_NOT_FOUND (2).

**Bound printers (decision 2).** A printer bound to a Windows 98 driver prints RAW only until a driver host exists (the Win16 host follows the owner's plan, after the beta). The refusal is now `ENOTSUP`
(not `ENODEV`, which means "no printer"), `cp_error_text` gives the dialogs and the Printers status line a specific message, and the Printers list marks the printer " [Raw only]".

**Deletion wording (decision 5).** The Resource Kit, Wine 10.0 (`shell32.rc`, `printui.rc` and every `po/*.po`) hold no printer-specific deletion string; they hold only the shell's generic file text
(`IDS_DELETEITEM_TEXT` "Are you sure you want to delete '%1'?", caption "Confirm file deletion"). The dialog now uses that wording, `Are you sure you want to delete '%s'?`, with the
Italian wording the Files catalog already uses for the same shell text ("Eliminare '%s'?"; Wine's own Italian "Sei sicuro di voler cancellare" is not Windows terminology and was not used). The sentence about waiting
documents is the lane's own (flagged); the caption stays "Delete Printer".

### Winspool relay (decision 4): `W32R_PRINT_CONNECT` = 29

Number: the highest operation of the sequential group is 28 (`W32R_HIVE`); 29 is the next free one. The 0x100/0x140/0x180 groups end at 0x182 and the private operations 0x1c0
(`DESK_W32_PROFILE`, `apps/desktop/session_profile.h`) and 0x1d0 (`W32C_OP`) are in use, so a number in 0x1c0..0x1df would have collided (a first attempt at 0x1c0 did: the desktop op answered it).
The lead may prefer a number in a new group; nothing but `server.h` and `abi_layout_test.c` names it.

Protocol (full text in `sdk/win32/include/w32/server.h`): a Win32 client sends CONNECT (`\\server\printer`) or DRIVER (INF directory + driver name, bit 0 = AddPrinterDriverEx), polls STATUS, may CANCEL; the session's
desktop (the authenticated `compat_writer_pid`) takes the oldest queued request with TAKE and reports the Win32 result with DONE. `apps/w32srv/printconn.inc` (included by registry.c, so no build list changes) keeps at most
8 requests, 2 per client (170), answers other clients' tokens with 5 and drops a client's requests at exit; the desktop's exit finishes what it had taken as ERROR_CANCELLED. The service never opens a path or
starts a program: the consent, the media prompts, the driver copy and the SYSTEM broker stay in the Printers program the desktop launches (`--network=\\server\printer` already opens the wizard on that target).
The Win32 side (`sdk/win32/gdi32/printing.c`): `AddPrinterConnectionA/W`, `AddPrinterDriverA/W`, `AddPrinterDriverExA/W`: local machine only (1801), levels 2 and 3 (124), environment "Windows 4.0"/"Windows x86" (1805), copy flags
within APD_* (87), the system's own driver is already installed (TRUE), an already-connected port succeeds without a request, and the call returns when the desktop reports the result; the wait for the desktop to take the request is
30 s (then CANCEL and RPC_S_SERVER_UNAVAILABLE 1722), the wait for the user is unbounded as Windows' modal Point and Print prompts are. AddPrinterDriver has no INF in its API: the directory of `pDriverPath` is the source of the INF, the
documented limitation of installing a driver whose files were copied by the caller.
**Not wired (needs the desktop and a QEMU boot):** the desktop's TAKE/DONE loop and launch of Printers, and Printers' exit status per request. Until they exist AddPrinterConnection to a server not yet connected fails after 30 s with 1722.

### NetWare (public sources only)

- **Login**: `pointprint_ncp_login.[ch]`, `pp_ncpc_login`/`pp_ncpc_logout`. Order of ncpfs 2.2.6-9 `ncp_login_object`: 23/23 login key, 23/53 object ID, 23/24 keyed login (proof 8 bytes, type big-endian, Pascal name; a completion 0xDF,
  `NWE_PASSWORD_EXPIRED` in `include/ncp/ncplib.h`, is "logged in, expired"); logout is function 25 (`NWLogoutFromFileServer`). The password is upper-cased (ncpfs `str_upper` in the connection spec) and only a derived
  proof leaves the machine; a server without the key call is never retried with the plain-text 23/20. The algorithm and its two tables are the ones of Dr. Dobb's Journal, November 1993 (Pawel Szczerbina, from Barry Nance, Byte March 1993) as
  carried by ncpfs `lib/nwcrypt.c`, whose header quotes Jon Erickson (12 October 1995): the journal's code "is provided for anyone to use. Clearly, the author of the article should be given credit." The tables were extracted mechanically.
  **Licence note for the lead:** ncpfs publishes that file under the GPL; the permission above is for the DDJ code. Test: an independent Python oracle with its own transcription, 137 vectors (every password length 0..127), plus a known-answer proof in the transport model.
  Not done: packet signing (`ncpsign.c`), NDS, the Client for NetWare Networks printer property (owner material 4).
- **Removal of an unfinished job**: subfunction 128 (`NWRemoveJobFromQueue2`, queue ID big-endian, job number little-endian); `pp_ncpc_send_job` removes a job it created and could not finish (two sends, so a dead server costs the write's budget once; the caller still sees the original completion code).
- **Kernel socket binding**: `pointprint_ipx_sock.[ch]`: one SOCK_DGRAM AF_IPX socket, SO_BROADCAST, IPX_PTYPE set per packet type (4 SAP, 0x11 NCP) only when it changes, the carrier's socket in wire byte order as `src/kernel/net/ipx.c` keeps it; the libc calls sit behind a table (native shims under `__CIUKIOS__`).
  Constants are repeated to avoid libc socket headers and asserted against `abi.h` by `pointprint_ipxsock_abi.c`.
- **UI / provider**: the print worker's network provider (`netprint.c`) still speaks SMB only; choosing NetWare by server name (SAP versus NetBIOS), queue name to ID, credentials, progress and cancel are not built (see the report).

## Continuation 20 (2026-11-28): relay executor, NetWare print provider, packet signing, licence record

### Relay executor (`W32R_PRINT_CONNECT` approved by the lead; no new number)

The desktop takes the requests of `AddPrinterConnection` and reports their result, so the call completes instead of failing after 30 s.

- **Pieces.** `apps/desktop/printconn_exec.[ch]` (state machine and the TAKE/DONE wire, no desktop dependency, host-tested against the production service in
  `tests/host/win32/registry_test.c`), `apps/desktop/printconn.[ch]` (a worker thread for the two RPCs; the frame thread launches), hooks in `desktop.c`
  (`desk_printconn_tick` beside the scheduler's, the early-exit path), `client.c` (origin `DESK_LAUNCH_PRINTCONN` completion, `desk_child_exited`), `win32_native.c`
  (`desk_w32_printconn_event`, the drain of the watch channel) and `apps/w32srv` (`W32C_WATCH_PRINTCONN`, sent when a request is queued and once when the desktop
  enrolls its watch channel). The desktop never polls the service: the worker looks at start, on the event and every 10 s as a safety look
  (a lost notification must not strand a caller); a failed look is logged once per distinct error.
- **One request at a time.** The prompts are modal, so one request is active; the others stay queued in the service, whose bounds apply (8 in all, 2 per client)
  and whose 30 s "nobody took it" rule makes a caller wait behind a slow user fail with 1722, as it would behind a modal dialog of another program.
- **Launch.** `printers --relay --network=\\server\printer` through `desk_task_launch_args` (the launcher every program uses; a deferred launch completes in
  `desk_launch_completed`, an exit seen before the pid was bound is kept in a four-entry ring; a busy launcher (`EAGAIN`/`EBUSY`) is retried for 600 frames, then 170
  ERROR_BUSY; nothing starts while the session ends). The user sees the same consent, media, password and signature prompts as in the Printers wizard.
- **Result.** An exit status has eight bits, a Win32 result sixteen: `apps/libprint/printconn_status.h` maps 23 results (the codes of `pp_win32_error` and
  ERROR_CANCELLED 1223, ERROR_NOT_SUPPORTED 50, ERROR_INVALID_PRINTER_NAME 1801, ERROR_BUSY 170, ERROR_UNKNOWN_PRINTER_DRIVER 1797, ERROR_INVALID_ENVIRONMENT 1805) to `100 + index`;
  status 2 (bad arguments) is 87, other non-zero statuses 31, a process ended by a signal (End Task, a crash) 1223. In relay mode Printers decides the result
  from what the machine holds when its window ends, not from a path through the prompts: connected (the printer list has the target) is 0; otherwise the last real error
  of a finished step through `pp_win32_error` (`EAGAIN`, the signature question, is not an error), else the user closed or cancelled it, 1223. The window closes by itself
  when the setup is over (no step running, no prompt, the wizard closed) and the target is in the list.
- **AddPrinterDriver(Ex).** The installer needs a discovered target and a consent ticket (`pp_install_open`); there is no server-less install path. The request is answered at
  once with ERROR_NOT_SUPPORTED (50) and Printers is not started. (Decision for the lead below.)
- **A caller that cancels** while Printers is open already has ERROR_CANCELLED from the service; the window stays until the user closes it and the desktop's late DONE
  (87) is dropped.

### NetWare print provider (`netprint_netware.[ch]`)

Windows 98's Microsoft Client for NetWare Networks prints to `\\server\queue` through the redirector; here the spooler's provider seam (`cp_net_backend`) gets a second
half. Per spooler handle: one IPX endpoint, SAP lookup of the server by name (two attempts of 500 ms), NCP slot, size/signature negotiation, bindery login, queue by name
(`pp_ncp_get_object_id`, type 3), Create Queue Job And File (121), Write To File (73) in 512-byte pieces at sequential offsets as the spooler hands the data over, Close File And
Start Queue Job (127) on close; abort removes the unfinished job (128) and logs out; a lost connection sends nothing. Failures map to errno (the spooler keeps the job offline for any
error): 0xD1/0xFC ENOENT, 0xD3/0xD6 EACCES, 0xD4 ENOSPC, 0xD2/0xD7/0xD8/0xDA EAGAIN (queue-service completion codes as used by ncpfs).
- **Chain.** SMB first (the canonical provider is untouched when it answers), NetWare only when SMB reports no such server (ENOENT, ENODEV, ENXIO, EHOSTUNREACH, ENETUNREACH,
  EADDRNOTAVAIL); an SMB server that exists and refuses or is slow is never retried as NetWare; a NetWare handle is `CP_NETWARE_BASE + slot`. The print worker installs the chain at start
  (`cp_netware_install`, weak reference in `apps/printers/spool.c`, linked in `printspool` by `build_desktop.py`).
- **Credentials.** The worker has no UI: `cp_netware_env.credentials` supplies user and password per server (the store the "Enter Network Password" dialog would feed); without one the
  bindery's GUEST account without a password is used. No credential is cached here. (Decision below.)
- **Transport fix found by the model.** `pp_ncpc_call` spent the sequence number (and, signed, the running signature) before a stop request could end the call, so a cancelled
  request left the connection one step ahead of the server. A request is now polled before either is spent.

### Packet signing (`pointprint_ncp_sign.[ch]`)

`pp_ncpc_negotiate` is NCP function 0x61 as ncpfs' signature level 1 (ask without; ask with when the answer has option bit 1; a server that still disagrees is a conflict, -EPROTO), 0x21 for a
server without 0x61, buffer 1024 (ncpfs `NCP_DEFAULT_BUFSIZE`), at least 512. The login starts the signatures (also with an expired password, never after a refused login): every request, the slot release
included, carries 8 bytes (the root, the little-endian total length, the first 52 bytes after the six-byte header, hashed from a running value that every signed request replaces); every reply is checked against
that value and dropped, without using a retry, when it does not verify. The hash is the compression function of MD4: the test oracle is written from RFC 1320 (its own test vectors pass; the C hash matches it
on 300 vectors, and `nwsign` from the standard initial state over a padded block equals MD4 of the message). The signature root and the login proof of the model server are known answers of the two oracles.
Not verified against a real NetWare server (owner material 4).

### NDS and the property schema

- **NDS** is not part of Microsoft Client for NetWare Networks: the Resource Kit (`wrkc18_3.htm`, "Browsing the NDS Tree Using Service for NetWare Directory Services") and the Point and Print text
  (`wrkc11_1.htm`) treat "Microsoft Service for NDS" as a separate add-on, and NetWare 4.x servers answer the bindery calls through bindery emulation ("enabled by default", `wrkc18_4.htm`), which is
  what the print provider uses. ncpfs' NDS client (`lib/nwnet.c` 6632 lines, `lib/ndslib.c` 1885 lines with RSA through its own multiple-precision `mp_modexp`, `lib/ndscrypt.c`) needs name resolution through NDS verbs,
  wide-character contexts and RSA authentication; none of that has a consumer in the print path. Not built.
- **Property schema.** Searched again (Resource Kit chapter 11 text, Microsoft Q134747/TechNet, Novell and ncpfs sources): no public source names the bindery properties that "Set Driver Path" and "Set Printer Model" write.
  The Resource Kit says only that the print server's bindery stores the driver path and model. Nothing to implement from public sources; owner material 4 stands.

### Licence inventory

`docs/licenses/ncpfs-2.2.6-9-NOTICES.txt` (GPL-2.0-or-later files named, the DDJ permission and credit for the password routine), a row in `docs/credits.md` and `apps/desktop/credits.inc`, the notice in the image payload
(`scripts/build_image.py`). The trust anchors of continuation 16 (`third_party/pointprint-roots`) were missing from the inventory (`tests/host/test_credits.py` listed them as a failure): added.

## Continuation 21 (2026-11-28): server-less Have Disk, NetWare credentials, provider order, per-printer worker concurrency, window closing

Decisions of the lead (directive "Continuation 21"); implementation and host tests only (no QEMU). No syscall, message, kernel record or SDK struct was added; one
sub-operation constant is new: `W32R_PC_POLL = 7` of `W32R_PRINT_CONNECT` (29), the next free index of that operation (1..6 are CONNECT, DRIVER, STATUS, CANCEL, TAKE, DONE),
in `abi_layout_test.c`.

### 1. AddPrinterDriver: the server-less "Have Disk" install

- **Behaviour followed.** In the Add Printer Wizard Have Disk copies the driver files of an INF and registers the driver as for a server's; `AddPrinterDriver` does the
  driver half without a printer ([Microsoft Learn, AddPrinterDriver](https://learn.microsoft.com/en-us/windows/win32/printdocs/addprinterdriver)). The search found no statement on
  the access it needs (the AddPrinter page requires SERVER_ACCESS_ADMINISTER, and KB5005652 made driver installation an administrator's act on current Windows); the rule here is the
  owner's XP-class one already applied to Point and Print, whose complement it is: a Standard user installs through Point and Print *from a server* after the consent prompt;
  installing from local media, or making a printer on a local port, is an administrator's act. Windows 98 itself had no such split (no accounts); the lead's decision 1 asks for
  the Windows 98 files and registry, which are unchanged (`Environments\Windows 4.0\Drivers\<model>`), under the project's role model.
- **Target.** `PP_LOCAL_TARGET` = `\\.\LOCAL` (`pointprint.h`): a valid kernel consent target (host part, queue part), never a server (`.` and `..` are refused as server names by
  `pp_install_target_valid` and `pp_connect_open` alike), so no Point and Print connection can carry it and no Standard user can reach the administrator rule through a
  "server" called `.`. Test: `pointprint_install_test.c` section 11.
- **Library.** `pp_connect_open_local(model, ops)`: the controller starts in CONFIRM for the exact model (no discovery, ticket 1, `view.target` = the local target); `pp_connect_confirm`
  then `pp_connect_local_media_disks` are the existing model-only Have Disk path (the Insert Disk flow, held no-symlink descriptors, two-pass copy); `discover`, `copy` and the
  network media call are `-EINVAL` on it. `pp_local_find_inf(dir, model)`: AddPrinterDriver names a directory and a driver, so the INF is the first (case-insensitive name order)
  `*.inf` of the directory whose models resolve the name through `pp_inf_resolve` with its optional LayoutFile (no recursion, 64 INFs at most); only a selection, the real read is the
  held traversal. Test: `pointprint_local_test.c` fault `server-less`.
- **Installer and broker.** `pp_install_request.driver_only`/`port`, `pp_install_set_driver_only`/`pp_install_set_port`; `PPW_FLAG_DRIVER_ONLY`; the service and `pp_broker_commit` refuse the
  local target from every role but Administrator and `driver_only` anywhere but the local target; a driver-only commit stops after the driver key (journal phase
  `PP_PHASE_DRIVER_INSTALLED` = 5, complete for recovery), builds no printer key, makes no FINISH, records no reference and spends the consent at once; the replace/keep answer, the
  in-use rule and the signature policy apply unchanged. Test: `pointprint_channel_test.c` ("continuation 21 server-less install"): administrator installs (driver key, journal 5, no
  Printers key, consent spent, recovery leaves it), a Standard user is refused (`EACCES`, nothing written, Win32 5) for both a driver and a local printer, a server's queue with
  `driver_only` is `EINVAL`, Guest has no consent, a different installed driver needs the answer and replaces, a local printer on a port is made by the user's own process.
  Amended: [user-security-kernel.md](user-security-kernel.md), "Server-less driver installation".
- **Relay.** The desktop launches `printers --relay --driver-dir=<dir> --driver-name=<driver>` for a DRIVER request (`pcx_io.launch(kind, path, name)`); Printers asks once ("A program asks to
  install the printer driver ... Continue?"), finds the INF, copies, detects (Keep/Replace as for a printer), commits driver-only and closes by itself when installed; the exit status
  is the Win32 result (installed 0, ordinary user 5, no INF 2, cancelled 1223). The earlier answer "ERROR_NOT_SUPPORTED at once" is gone. Tests: `printers_test.c` ("AddPrinterDriver
  through Printers"), `printconn_test.c`, `registry_test.c` (executor).
- **Printing stays RAW-only** until the Win16 driver host (the binding is not written by a driver-only install; a printer created later on the driver is bound by the wizard as before).
- **Not done:** the wizard's own *Local printer > Have Disk* page (a model list of the chosen INF and a port page) needs UI; the library and the broker already carry it
  (`pp_connect_open_local`, `pp_install_set_port`, the local-port printer in the channel test). Listed in the report.

### 2. NetWare credentials as Windows 98

- **Sources.** Windows 98 Resource Kit chapter 17 (`wrkc17_17.htm`): Client for NetWare Networks "uses the credentials provided for preferred server authentication to access other NetWare
  servers", asks for a password when the one used differs and "you can save the password in the cache by using 'attach as'"; the password list (PWL) is the per-user cache. The
  kernel does not hand a user's logon password to a program, so the credential the print provider uses is the one entered at "Enter Network Password" and cached.
- **Cache** (`nwcred.[ch]`): `<profile>/Settings/Security/netware.pwl`, owner-only, atomic. It keeps, per server, the user name, the object ID and the 16-byte stored form of the password
  (`pp_nw_password_stored`: upper-cased, shuffled with the object ID), not the typed text: a password-equivalent for that one server and account (the NetWare proof and the packet-signature root
  derive from it; the same trade as the LM hashes of the file-sharing list), useless elsewhere; a different object ID is refused (`pp_ncpc_login_stored` -ESTALE, nothing sent). GUEST only
  when the user chose it (flag, no password). No profile, no cache (a machine-wide one would serve every user).
- **Order of use** (`netprint_netware.c nw_login`): the environment's override (tests), the cache, else the user is asked: the open fails with EACCES, `need_password` records the server
  (`netware.want`) and the worker sends the ordinary notification whose action ("Enter Password") opens the printer's queue; Printers shows "Enter Network Password" once
  (user name defaulting to the logon name, password, GUEST by typing it without a password), checks it with the server (`cp_netware_verify`: SAP, connection, login, logout), saves the stored
  form, answers the want and rings the spooler. A refused password asks again (no limit, as Windows); Cancel leaves the documents waiting and is not asked again in that window; an unknown server
  is said so. The silent GUEST login of continuation 20 is gone. Tests: `netprint_netware_test.c` (cache, verify, refusal, stale object, signing, GUEST by choice),
  `printers_test.c` ("Enter Network Password for NetWare"), channel of the password flow of the bindery.

### 3. Provider order (Multiple Provider Router)

- **Sources.** [Microsoft Q155857](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/155/857.HTM) (Windows 95 Multiple Provider Router): the router passes a call to each installed provider in a defined order,
  lower values first, and stops at the first provider that resolves it; the order is a per-provider `CallOrder` under `HKLM\System\CurrentControlSet\Services` (defaults NetWare `00 00 00 20`,
  Microsoft `00 00 00 40`, so NetWare first); changing it means editing the registry. Resource Kit appendix D names the Windows 98 provider services `MSNP32` and `NWNP32`.
  [Microsoft Learn, Authentication Registry Keys](https://learn.microsoft.com/en-us/windows/win32/secauthn/authentication-registry-keys) and Wine 10.0 `dlls/mpr/wnet.c` read
  `HKLM\System\CurrentControlSet\Control\NetworkProvider\Order\ProviderOrder`, a comma-separated REG_SZ in call order (NT family).
- **Decision (the lead's key, with the Win9x one as the fallback).** `cp_provider_order_read`: `Control\NetworkProvider\Order\ProviderOrder` first (MSNP32/LanmanWorkstation = Microsoft Network,
  NWNP32/NWCWorkstation = NetWare, unknown names skipped); a list naming neither falls to the two `CallOrder` values when both exist (lower first); else the lead's default, **Microsoft Network
  first**. **Flag for the lead:** Q155857's Windows 95 defaults call NetWare first; no Windows 98 export was found, so the default stays the lead's. The chain asks the providers in that order and
  only "no such server" (SMB: ENOENT/ENODEV/ENXIO/EHOSTUNREACH/ENETUNREACH/EADDRNOTAVAIL; NetWare: no IPX stack or no SAP answer) lets the next one try: a provider that knows the server and
  refuses, is slow, or lacks the queue ends the open with its own reason (Q155857: "once a provider returns a successful resolution ... additional providers are not tried"). The order is read once at
  the worker's start (a registry change needs a restart, as for MUP). Tests: `netprint_netware_test.c` (order and resolver), `pointprint_registry_broker_test.c` (read through the production registry).

### 4. The worker no longer stalls every queue on a dead server

- The spooler worker was one thread stepping through every job, and every provider open, write and close blocked it (SMB open, SAP lookup, up to 5 x 2 s per NCP call). The lead's rule is "one job or
  connection per queue at a time, the others keep printing, as the Windows spooler does". Microsoft's published component chain (print router, local print provider, print processor, language
  monitor, port monitor: [Language and Port Monitor Interaction](https://learn.microsoft.com/windows-hardware/drivers/print/language-and-port-monitor-interaction), [Basic Printing Architecture](https://techcommunity.microsoft.com/blog/askperf/basic-printing-architecture/372420))
  does not state the threading, so that sentence is the directive's, not a cited fact.
- **Design.** `netprint_async.[ch]` wraps the backend: each network connection gets a helper thread (128 KiB stack, at most 8); `open` returns a handle at once, `write`/`close` hand work to the
  helper and return `CP_NET_PENDING`, the same call repeated returns the helper's result (accepted bytes or errno, as the synchronous backend would have); `abort` never waits. A failed open is the first write's
  errno. `netprint.c` maps pending to `CP_NETWORK_PENDING` (`provider.h`), `cp_service_pass` (`print.c`) leaves such a job as it is, counts it, and **holds its printer for the rest of the pass** (one
  job and one connection per printer; a network printer whose job failed is held too, so a queue of documents for a dead server costs one attempt per pass, not one per document); other printers
  keep printing. The helper rings the worker's doorbell with a futex wake, the worker sleeps until then (`CP_PENDING_RESCAN_MS` is only a safety look). `spool_netware.c` (printspool only) wires
  the chain in the registry order, the async wrapper and the password want; the stop signal ends the native waits (`cp_netware_native_stop`). The NetWare provider's slot table is locked for the
  several threads. Tests: `netprint_async_test.c` (a blocked open holds only its connection, results equal the synchronous ones, errors, abort never waits and abandons the inner handle later,
  bounded slots, shutdown joins; the spooler over it: the live printer prints while the dead server is still connecting, no second connection for a second document, offline retry, both delivered; ten
  consecutive runs green).

### 5. A caller that cancels closes the Printers window it opened

`W32R_PC_POLL` (desktop only): the service answers whether the caller of a taken request still waits (LAUNCHED) or cancelled/exited (FINISHED; an unknown token, i.e. the caller already collected
its result, means the same, 87). A cancel of a launched request and the exit of its client notify the desktop on the existing watch channel (`W32C_WATCH_PRINTCONN`); the worker polls on
that event (and at its slow safety look), `pcx_check` marks the request abandoned and the frame thread (`pcx_abandon_tick`) asks the program's windows to close with the user's own Close
(`desk_request_close`: a modal prompt is the target it picks, its Cancel), again every 120 frames, and ends the process after three requests; a request not yet started never launches. The
Printers program's own close handling still applies (it waits for a running operation); the late DONE is refused (87) and dropped. Tests: `registry_test.c` (production service),
`printconn_test.c` (desktop binding).

## Continuation 22 (2026-11-28): password-list credentials, "Save this password", Standard-user refusal, the wizard's Have Disk page, the redirector under threads, NDS slice

Decisions of the lead (directive "Continuation 22"); implementation and host tests only (no QEMU).

### 1. NetWare credentials in the user's password list (replaces `netware.pwl`)

- **What changed.** The continuation 21 file `<profile>/Settings/Security/netware.pwl` (an owner-only user file holding a password-equivalent) is gone. Credentials now live in the
  kernel's per-logon password list, which is the Windows 98 MPR password cache (`WNetCachePassword` family, `CIUKI_NETWORK_CACHE_SET/GET/REMOVE` on `/dev/net`; the kernel part is the
  fx-bc-nw3 list: unlocked at logon, wiped from memory at logoff, stored in the SYSTEM-only security folder that no user, administrator or program reads as a file). `nwcred.c` keeps its
  API (`cp_nwcred_find/save/forget`; `dir` is only the proof of a profile) and encodes one entry per server: resource `NWNP32\<SERVER>` (NWNP32 is the Windows 98 NetWare provider service,
  Resource Kit appendix D), private type byte `CP_NWCRED_TYPE` (0x4E), the user in the entry's user field, and in its password field the object ID (8 hex digits), `1`/`0` for a GUEST
  choice, the 32 hex digits of the stored form and the user name again (the kernel's GET returns the password field only). Damaged or foreign entries read as "ask again". A save removes a leftover
  `netware.pwl`. The want records (`netware.want`, no secret) stay in the profile.
- **Encryption at rest: not done, with the reason.** Windows 98 encrypts `USERNAME.PWL` with a key derived from the logon password (Resource Kit chapter 17: Microsoft Service for NDS "uses the
  Windows 98 logon password as the master password for both the bindery and the NDS tree logon attempts"). The published sources describe the cipher (OSR2/98: one RC4 stream, 128-bit key from nine
  rounds of MD5 over the upper-cased password: the cryptography mailing-list posts and the GIAC paper found by search; Microsoft's 1995 "enhanced password cache" update note), but I found no
  primary Microsoft format specification (header signature and field layout), so a byte-compatible PWL cannot be written from the sources, and a CiukiOS-private cipher would add nothing without a key.
  The key is the real obstacle: the CiukiOS logon verifies the password in the account service (PBKDF2 verifiers) and never gives the kernel or a program the password or a derivative. Providing one
  means a new interface (account service hands a logon-derived key to the kernel network runtime at session creation, which encrypts `PWL<uid>.PWL`), kernel and account-service work with a QEMU
  logon test: **a decision for the lead** (report, "Decisions needed"). Until then the protection is the SYSTEM-only path policy plus the stored form (not the typed password).
- **Session-only entries.** `CIUKI_NETWORK_CACHE_SESSION` (32) is a new flag of `CACHE_SET`: the entry serves this logon and is never written to the stored list (kernel: `NP_CACHE_SESSION_ONLY`, a
  modifier bit of the entry's type, masked out of every match and of ENUM; `cache_save` skips it; an entry replaced by a session-only one drops out of the stored list). Tests: `network_provider_test.c`.

### 2. "Save this password in your password list" in the NetWare prompt

Enter Network Password for NetWare has the Windows 98 check box (checked by default, as in the share prompt). Checked: the credential is saved (stored list). Unchecked: `CP_NWCRED_SESSION`, kept for
this logon only, so the worker still prints but nothing reaches the stored list. Tests: `printers_test.c` (box present and checked, session entry not stored), `netprint_netware_test.c` (a session
entry logs in, a damaged entry or an unreadable list asks again and sends nothing, `nwcred_fake.h` is the host stand-in of the kernel list).

### 3. A Standard user is refused before the local-install dialog

`driver_admin_fn` (Printers): the caller's credential decides before any dialog; the wizard's Have Disk Finish and the `AddPrinterDriver` relay report "Only an administrator can install a printer driver
from this computer's disks" with no consent question, broker link or file read, and the relay caller gets `ERROR_ACCESS_DENIED` (5). The broker and the service still refuse (amended in `user-security-kernel.md`).

### 4. The wizard's Local printer > Have Disk page

- **Windows 98 flow.** Add Printer Wizard, Local printer: the manufacturer/model page has *Have Disk*, which asks for the manufacturer's disk (Install From Disk) and lists the models of its INFs; the port
  page and the name page follow. The CiukiOS wizard is one page, so: **Have Disk...** (local attachment only) opens the INF chooser, `pp_local_list_models` lists the models of the chosen folder (new:
  every Windows 9x printer INF of the directory, `pp_inf_models` reads `[Manufacturer]` and the model sections with `[Strings]` expanded; other INFs are skipped; 64 INFs, 256 models), a **Have Disk** dialog
  ("Select the manufacturer and model of your printer, and then click OK.", columns Manufacturers / Printers) takes the model, the choice is named under the button and proposes the printer name; the port
  page is the port field. A built-in renderer chosen afterwards, or a network attachment, replaces the choice. **Finish** installs: administrator check, one confirmation, the INF found by
  `pp_local_find_inf`, the media copied through the consented local path (Insert Disk / Browse / Retry as for a server), Keep/Replace, the default-printer question, `pp_install_set_port` and the broker commit,
  after which the user's own process creates the printer on the port (`install_create` now uses the request's port for a local target) and the test page question follows. Printing stays RAW-only until the Win16 host.
- Tests: `pointprint_infmodels_test.c` (models, manufacturers, tokens, duplicates, cap, refusals), `pointprint_local_test.c` (the directory list), `printers_test.c` ("wizard Local printer Have Disk": empty folder,
  models, Cancel, choice, renderer replaces it, network port and Standard user refused before any question, copy, commit with the port, cancellation, no leak).

### 5. The redirector from several threads (host test) and what it found

`network_threads_test.c` drives the real router (`network_provider.c`) in front of a provider model from eight threads, each opening, writing in chunks and closing device-less printer connections, plus a shared one; ASan/UBSan
and ThreadSanitizer builds (`test_smb.py` `test_threads_asan`, `test_threads_tsan`). **Safety holds**: no handle crosses, every byte arrives once at the right offset, every provider call is alone in its connection, every
connection is released, nothing leaks, TSan reports nothing. **Isolation does not**: `lookup`/`ready`, `np_open`, `np_io` and `np_close` run the provider call (connect, open, write, close) with the router-wide `r->lock`
held. A thread inside the connect of a server that never answers therefore blocks every other network operation of every process (a live printer's open, write and close, drive access, name queries) until that call
returns; the test measures it (a live job did not finish in 1.5 s while the dead connect was stuck, and finished at once after it returned) and prints `LIMITATION`. `CIUKI_NP_REQUIRE_ISOLATION=1` turns the measure into
an assertion (it fails today). In production the bound is the request budget of the print path, not the router. So the helper-thread design of section 4 above protects the *worker* from a dead SMB server but
not the other queues' *kernel* calls: the guarantee "the live printer keeps printing" holds for NetWare (user-mode NCP, no router) and for a dead server whose call fails inside the print request budget, not for an
SMB server that is slow to fail. Removing it means dropping the lock around provider calls with a per-connection busy state and handle pinning (refcount discipline across `np_close`/`release`): kernel work, a
**decision for the lead**.

### 6. NDS: the first slice (`pointprint_nds.[ch]`)

- **Sources.** Resource Kit chapter 17 (`wrkc17_3.htm`, `wrkc17_6.htm`, `wrkc17_7.htm`, `wrkc17_8.htm`, `wrkc17_17.htm`): Microsoft Service for NetWare Directory Services is an optional component over Client for NetWare
  Networks; it is configured with a preferred tree and a name context (`[NWRedir4] PreferredTree`, `NameContext` of Msbatch.inf), needs the Novell-supplied `Nwnetapi.dll`/`Nwpsrv.dll` family for the NDS API, uses the logon
  password as the master password for bindery and NDS logons, `DisableDefaultPassword` under `HKLM\System\CurrentControlSet\Services\NWNP32\NetworkProvider`; NetWare 4.x servers are otherwise reached through bindery
  emulation with the server's bindery context. Wire layouts: ncpfs 2.2.6-9 (GPL-2.0-or-later, owner decision 2026-10-22) `lib/ndslib.c` (`NWIsDSServer`: NCP 104/1), `lib/ncplib.c` (`ncp_send_nds_frag`: NCP 104/2 fragments),
  `lib/nwnet.c` (`__NWDSResolvePrep`, `NWDSMapNameToID`, `NWDSBufPutCIString`, ROUNDPKT), `lib/nwnet_i.h` (`DS_RESOLVE_*`), `include/ncp/nwnet.h.in` (`DSV_RESOLVE_NAME`, `DSPING_*`), all from `sources.debian.org/data/main/n/ncpfs/2.2.6-9/`.
- **Built.** Name completion with Novell's rules (current context, leading period = complete, each trailing period removes one object of the context; rule text from Novell's NDS naming documentation as commonly stated, **not**
  re-fetched here: flagged), ping (`NCP 104`, body `01 00 00 00`; a tree name of at most 32 characters, NUL-terminated, else not a directory server), the fragment transport (the request cut into packets of 514
  data bytes, the reply reassembled), the resolve-name message (version 0, flags `CREATE_ID|ENTRY_ID`, confidence 0, the name as a counted UTF-16LE string padded to four bytes, the transport list twice) and its reply
  kinds (local entry: big-endian entry ID; remote entry; alias and referral recognised, not followed), and the directory-result to errno map (601 no such entry, 672/669 access). Test: `pointprint_nds_test.c` against an
  authored directory-server model on the NetWare transport model (it decodes the message itself, byte for byte against a hand-derived golden, with a request that needs two packets and a reply in three pieces).
- **Not built, and why.** (1) NDS authentication: `nds_login_auth` is an RSA exchange (server public key, background authenticator, 512-bit RSA with ncpfs's own bignum code, `ndscrypt.c`) over more than 2000 lines of
  ncpfs, with no authored server model; without it an NDS name resolves only for what the server answers an unauthenticated connection, and a bindery-emulation login (already built) is what prints. (2) Reading the queue's
  host server and volume (`DSV_READ`, attribute syntax decoding). (3) Server discovery by SAP type 0x0278. (4) The Windows 98 configuration surface (preferred tree, name context, `DisableDefaultPassword`) and the
  provider chain integration (an NDS-named queue `\\TREE\.Queue.Org`). None of this changes the printing path; the slice is codecs and a connection-level client, unlinked from the spooler.

## Continuation 23 (2026-11-28): sealed password list, the router without a lock across provider calls, NDS authentication, Have Disk naming

Lead decisions of 2026-11-28 18:10 (`docs/directives/fx-pointprint.md`, "Continuation 23"): (1) encrypt the cached network passwords; (2) drop the router lock around provider calls; (3) build NDS
authentication; (4) the Have Disk wizard names the printer after the model.

### 1. The user's password list sealed with a key from the logon

- **Interface (new numbers, the lead reconciles against `main`).** `CIUKI_NETWORK_LOGON_KEY = 8` (next after `CIUKI_NETWORK_LOGON_PROMPT = 7`) and `CIUKI_NETWORK_LOGON_KEY_BYTES = 32`, an operation of
  `NET_LOGON_CONTROL` (`src/kernel/include/ciuki/abi.h`, rows in `tests/host/abi_layout_test.c`). No new struct: the key travels in `data[0..31]` of `struct ciuki_network_logon` with `length = 32`, the
  caller's copy is wiped on every outcome. Only ACCOUNT (the SYSTEM process of role `ACCOUNT`) may call it, before the session exists, with the `uid` and `attempt` of the staged logon (the same pair as
  `PREPARE`); a second key for the same attempt is `EEXIST`, a bound record is never matched again, so nobody can swap the key under a running session.
- **The per-session key store.** The key lives in the logon record the router already keeps per uid/attempt and binds to the session at BIND (`struct np_logon.key`, `np_logon_key`,
  `np_session_key[_locked]`). Its lifetime is the record's: `logon_drop` wipes the whole structure at logoff, CANCEL or expiry. No call returns it; only the kernel's password-list persistence reads it.
- **Who derives it.** ACCOUNT, in `acct_auth_result`, from the password it just verified, after the staged network logon and only when that was staged (not for an unlock, safe mode or the forced-logoff
  proof): `acct_pwl_key` = PBKDF2-HMAC-SHA-256 (the verifier's own function and work factor, 10000 iterations) of the logon password with its own salt, the first 16 bytes of
  SHA-256("CiukiOS password list v1" || account salt || uid little endian). Another salt than the verifier's, so the stored verifier gives no help in recomputing the key; stable across logons for the same
  password; a changed or reset password (or a new account salt) gives another key and the old list becomes unreadable (the user types the network passwords again; the next save replaces the file), the
  situation after an administrator's reset in Windows 98. A failure to hand the key over never fails the logon. Tests: the independent hashlib PBKDF2 vector in
  `tests/host/security/network_logon_test.inc` (also: not the verifier, stable, differs by password, uid and salt; the hook runs once per staged success and never for a refusal).
- **The cipher.** Windows 98 encrypts `USERNAME.PWL` with RC4 over MD5-derived keys; Microsoft published no format specification (c22 research), and the owner decided byte compatibility is not required. The
  file is sealed with constructions that need only the kernel's SHA-256 (`src/kernel/fs/pwl_crypt.[ch]`): sub-keys `HMAC(master, "CiukiOS PWL v2 encrypt")` and `HMAC(master, "CiukiOS PWL v2 authenticate")`;
  keystream block *i* = HMAC-SHA-256(enc, nonce || be32(i)) (a counter mode with an HMAC PRF, NIST SP 800-38A section 6.5's idea); tag = HMAC-SHA-256(mac, magic || uid || count || nonce || ciphertext)
  (encrypt-then-MAC, Bellare and Namprempre 2000), compared without early exit. RFC 2104 for HMAC, RFC 8018 for PBKDF2. File: `"PWL2"`, uid, count, 16-byte nonce (fresh from the kernel entropy pool for
  every save), the entries, the 32-byte tag; the uid is authenticated, so another user's file under the right key is refused. The primitives are tested byte for byte against Python `hmac`/`hashlib`
  (`tests/host/net/test_pwl_crypt.py`: layout, round trip, wrong key, wrong uid, every single-bit flip, every truncation, bounds, nonces).
- **Behaviour.** A session with a key loads the list at restore (BIND) and saves it sealed; one without a key (a remote or restored session without a logon through ACCOUNT, safe mode) keeps the list in
  memory only and neither reads nor writes the file. A plaintext `PWL1` list of the first kernel is read once under a key and rewritten sealed; without a key it is left untouched and not loaded. A
  damaged file or one sealed under another key is ignored. Evidence on the real FAT volume (`tests/host/net/network_profile_test.c`, `test_network_integration.py test_profiles`): sealed file with no secret
  bytes in it, the same key reads it back, another key does not (and the next save replaces it), a keyless session leaves the file byte for byte, the legacy file migration, a flipped bit.
- **Sources.** Resource Kit chapter 17 (`wrkc17_17.htm`): Service for NDS uses the Windows 98 logon password as the master password; HKLM `...\NWNP32\NetworkProvider\DisableDefaultPassword`;
  the secondary descriptions of USERNAME.PWL (c22) for what Windows does; RFC 2104, RFC 8018, NIST SP 800-38A, Bellare/Namprempre "Authenticated Encryption" (ASIACRYPT 2000) for the construction.

### 2. The router lock is no longer held across provider calls

Design in `docs/design/network-provider-contract.md` ("Concurrency and failure"); summary of what changed in `src/kernel/fs/network_provider.c`:

- A per-connection `io` lock serializes provider calls on that connection; the router lock guards only the router's state. Order io, then router; `call_begin` drops the router lock before it waits for `io`.
  Both are `fs_lock`s (the native ticket lock with its preemption hold, the host pthread mutex).
- `call_begin` (pin, io, connect when the connection has no context, with the connect itself outside the router lock), the provider call, `call_end` (the transport-loss rule, both locks), `call_done`
  (collect a retired context outside the router lock, release `io`, unpin, free a detached connection nobody uses). A connection made by a request (`lookup`) enters the table unconnected (`fresh`) and
  leaves it again when its first connect fails; `np_map` puts its connection in the table `pending` before the server is asked (so duplicates see `-EEXIST`) and removes it on failure; `save()` skips
  pending entries.
- Handles: `np_close` unlinks the handle first, the server's close runs outside the router lock, and the last operation using the handle (`busy`) frees it; operations revalidate after they obtain `io`
  (a handle closed, killed or made for another context of the connection while they waited is `EBADF`/`ENOTCONN`: `handle->ctx`). Forced disconnect, logoff, password change and the retirement of a
  lost transport take the context away at once and the io holder disconnects it when its call ends, never under a running call; a forced disconnect never waits for a stuck server.
- Provider-level callbacks (`np_password_change`, `np_domain_logon`, `np_server_security`, `np_print_discover`, `np_source_open`) run outside the router lock too. The SMB provider's DFS referral
  code used router-locked calldowns; it now calls `np_target_credentials`/`np_auth_refused`, which take the lock.
- **Still under the router lock, on purpose (c24: only the first; the domain-logon callback now runs without it, see Continuation 24):** the host's `save` and `save_cache` (local file writes), and `np_logon_prepare`'s domain-logon callback (an ACCOUNT worker's boot-time call; making it
  lock-free needs a slot reservation for the unpublished logon record, which this change does not attempt). The transport's policy readers (`network_binding_mask`, `network_name_policy_node`) read
  router fields without the lock, as before; they now run while a connect is in flight without it; a binding change is refused while a connect is pinned and the scope label is always terminated.
- **Evidence.** `tests/host/net/network_threads_test.c` (ASan/UBSan, ThreadSanitizer; `CIUKI_NP_REQUIRE_ISOLATION` is now the default assertion): eight threads on their own and a shared printer
  (sequential offsets, one call at a time per context), a live job finishing while another server's connect is stuck, a stuck write mid-transfer with a forced disconnect that returns at once and a
  context disconnected exactly once and only after the call, a close of the handle whose write is stuck waits for it and the handle is invisible meanwhile, six churn threads against forced
  disconnects, stats and logoffs; the provider asserts no call on a disconnected context. All other router suites stay green (`test_smb.py`, `test_network_logon.py`, `test_network_integration.py`,
  `control_admin_run.py`, `netbios_run.py`, `test_fsnotify.py`, `test_fx_bc_pr.py`, `test_pointprint.py`). The pre-existing `network_provider_test.c:102` failure was a stale assertion (a write on a
  read-only handle is `EBADF` since handles carry `writable`): the test now opens a writable handle for the write-failure case.
- **What a QEMU boot should check** (nothing run here): a print to an unreachable UNC while a document goes to a live printer and a directory listing runs on a mapped drive (the live job's delay
  is now the live server's own); logoff with a connection stuck in a call; `[network]` lines unchanged.

### 3. NDS authentication (`pointprint_nds_auth.[ch]`)

- **Sources.** ncpfs 2.2.6-9 (GPL-2.0-or-later; owner decision 2026-10-22): `lib/ndscrypt.c` (the tables, `nwhash1`, `nwhash2`, `nwcryptinit`, `nwencrypt`/`nwdecrypt`, `nwencryptblock`/`nwdecryptblock`),
  `lib/ndslib.c` (`initkey`, `findchunk`, `checkkey`, `modexpkey`, `nds_beginauth2`, `gen_auth_data`, `NWDSAuthenticateConn`), `lib/nwnet.c` (`__NWDSBeginAuthenticationV0`,
  `__NWDSFinishAuthenticationV0`), `include/ncp/nwnet.h.in` (`DSV_BEGIN_AUTHENTICATION` 59, `DSV_FINISH_AUTHENTICATION` 60), all read from `sources.debian.org/data/main/n/ncpfs/2.2.6-9/`. Notice added
  to `docs/licenses/ncpfs-2.2.6-9-NOTICES.txt`. ncpfs' PGP-derived `mpilib.c` is not imported: BearSSL's i31 integers do the modular arithmetic.
- **Built.** The primitives; the key blob parser (header `1 0 0 0 3 0 1 0`, chunks `NN EN PN QN DP DQ CR MA`, little-endian numbers, the `MA` hash check); the RSA public operation and the CRT private
  operation (Garner) over those blobs; the **BeginAuthentication** request and the verification of the reply with the server's public key (the signed structure, its two hashes, the session key from ten
  rounds of the hash, the chained decryption of the final block with the seed echo); the **FinishAuthentication** request: the login identity (version, login data, four random bytes, the user's DN),
  the second hash over a header, the identity and three commitments, the three responses of the Guillou-Quisquater style proof of the user's private key (`y_i = s^h_i * r_i mod n`, commitments `r_i^e`,
  `s = H^d`), and the message layout (`__NWDSFinishAuthenticationV0`). Callers supply the random bytes (`pp_nds_finish_auth_entropy` says how many).
- **Faithful to ncpfs, including its oddities:** the base-4 "bit count" (`countbits_l`), the block size `((bits + 31) & ~15) / 8`, chunk lengths as the sum of two bytes, the final block accepted when the
  hash OR the seed echo matches (a stricter AND would be safe against a forged server only through the signature check; it is not adopted so that a real server is not refused for a quirk). Deviations:
  the 4-byte alignment after the signed block is taken relative to the reply (ncpfs aligns the buffer's address); a random number is reduced modulo n and a zero asks for other entropy (ncpfs folds
  values at or above n).
- **Tests.** `tests/host/net/pointprint_nds_auth_test.c` + `test_pointprint_nds_auth.py`: the authored directory-server model on the NetWare transport model signs the BeginAuthentication structure with
  the server's private key and verifies the FinishAuthentication proof with the user's public key; every byte of the server's reply and of the user's request is flipped in turn; truncations; another
  authentication id, other login data and keys that are not the user's are refused; the script generates two 512-bit RSA key pairs and recomputes **independently** the primitive vectors (a separate port
  of the hashes and the block cipher, both tables checked to be permutations), the RSA relation of the C private operation (Python `pow`) and the whole transcript (`y^e = H^h * c mod n` with the script's own
  hash of the identity and commitments). ASan/UBSan.
- **Not built in c23 (the login, the attribute reads and the DN read are built in c24, see Continuation 24).** The login that turns the password into the user's private key (`__NWDSGetPrivateKey`: BeginLogin 57 / FinishLogin 58, `rsa_crypt2`'s RSA-wrapped password proof, the password hash, the
  decryption of the key the server returns); reading the `Public Key` attributes (an NDS read verb with attribute syntax decoding); the user's DN from the directory (`DSI_ENTRY_DN`); packet signing
  after authentication; SAP 0x0278 discovery; the Windows 98 Service for NDS configuration; linking any of it into the print worker. Each of the unbuilt items has ncpfs source to port; none changes the
  verified exchange above. A live NDS capture would confirm the wire shapes the authored model checks.

### 4. Have Disk names the printer after the model

The wizard proposes the model name in the name field when a model is chosen from a disk, and again when another model is chosen, as long as the name is the one the wizard proposed (`hd_proposed`) or the
untouched "My Printer"; a name the user typed is kept (`apps/printers/main.c`, `hd_chosen`; test in `printers_test.c`).

## Continuation 24 (2026-11-28): re-key on password change, the domain logon without the router lock, policy snapshots, NDS password login and attribute reads

Lead decisions of 2026-11-28 19:15: (1) operation 8 is reconciled by the lead at merge; (2) sessions without an interactive logon have no persisted list (accepted); (3) re-key the list when the
account password changes; (4) `np_logon_prepare` must not hold the router lock across the domain-logon callback; (5) the transport's policy readers take a consistent snapshot; (6) NDS password
login and attribute reads; (7) the final-block rule (hash or seed echo) stays as upstream.

### 1. Re-key on the user's own password change

`CIUKI_NETWORK_LOGON_REKEY = 9` (the next free operation after `CIUKI_NETWORK_LOGON_KEY = 8`; reconcile at merge), `struct ciuki_network_logon` unchanged: `uid`, `session` 0, `length` 64, old key in `data[0..31]`,
new key in `data[32..63]`; ACCOUNT role only. Contract and failure model: `docs/design/user-security-kernel.md`, "Re-key on the user's own password change". ACCOUNT side (`apps/accounts/service.c`): in the
`ACCT_PASSWORD` case with `self` (the old password proved) the key of the old password is derived from the old record before `acct_set_password` draws the new salt, the key of the new one from the new
record, both held in `acct_service.rekey` (the commit can resume across jobs); `commit_mutation` hands them to the new `network_rekey` hook after the commit succeeded and wipes them on every exit path
(`mutate` also clears a stale pair at its start). An administrator's reset and `ACCT_UPDATE` carry no old password and send nothing. Kernel side: `np_logon_rekey_locked` (every logon record of the uid
whose key equals the old one, compared without early exit) and `network_pwl_rekey` (`network_runtime.c`: under the router lock, which also serializes the list's saves, it re-keys the live records and
rewrites `PWL<uid>.PWL` when it opens under the old key; `pwl_load` is the file reader `load_cache` now shares). Source of the behaviour: the Windows 98 Resource Kit's account chapter on the password list
and "Change Windows Password" (the list follows the new password; an administrator's reset loses it).
Tests: `tests/host/security/network_logon_test.inc` (`network_rekey_boundary`: own change hands over exactly the independently derived old and new keys once, after the commit; wrong old password, reset and a
service without the hook hand none; keys wiped; the next change re-keys from the current password), `tests/host/net/network_logon_runtime_test.c` (authorization of KEY and REKEY by role, session and
length, the live session takes the new key, a stranger's records and a wrong old key change nothing, no key in the reply), `tests/host/net/network_profile_test.c` (on the real FAT volume: a wrong old key
leaves the file as it is; the right one rewrites it, the live session keeps saving under the new key, the next logon with the new key reads both entries and the old key reads none; no list file: nothing to do).

### 2. The domain logon without the router lock; policy snapshots

`np_logon_prepare` took the router lock across the domain controller's answer. It now takes `logon_gate` (new in `struct np_router`; order gate, then router, never the reverse), chooses an empty slot and copies
the callback and its context under the router lock, releases it, asks the controller with the record private to the thread, and publishes the finished record under the lock again. Only this function fills an
empty slot, so the slot stays free; the second of two concurrent prepares of one uid and attempt waits at the gate and takes the idempotent path (one controller call). `network_binding_mask` and
`network_name_policy_node` (scope, WINS mode and the two manual servers) read the router under its lock and release it before the DHCP lookup; neither is called with the router lock held (callers: the
TCP/NetBIOS transport and the admin reply, which drops the lock first). Test: `network_threads_test.c` section 5 (ASan/UBSan, ThreadSanitizer): while the controller's answer is stuck, resolve, logon control,
a cache write and a live printer's job finish; a duplicate prepare waits and the controller is asked once; the ABI view of the logon record is in `network_threads_logon_abi.c` because `ciuki/abi.h` clashes
with the host's `<unistd.h>`.

### 3. NDS password login and attribute reads (`pointprint_nds_login.[ch]`)

- **Sources** (ncpfs 2.2.6-9, GPL-2.0-or-later, `sources.debian.org/data/main/n/ncpfs/2.2.6-9/`): `lib/ndslib.c` (`__NWEncryptWithSK`, `rsa_crypt2`, `__NWDSGetPrivateKey`, `get_public_key`, `nds_read_pk`),
  `lib/ds/setkeys.c` (`nds_login`, `__NWDSHashPasswordUpper`), `lib/nwnet.c` (`__NWDSBeginLoginV0`, `__NWDSFinishLoginV2`, `__NWDSGetObjectDNUnicode`, `NWDSGetDSIRaw`, the attribute buffer rules: every item
  rounded to four bytes), `lib/ds/dsread.c` (`__NWDSReadV1`), `lib/ncplib.c` (`ncp_send_nds_frag` maps an NDS result of -1..-255 to the NCP error 0x89xx, so `NWE_PASSWORD_EXPIRED` = 0x89DF is NDS -223).
  Notice added to `docs/licenses/ncpfs-2.2.6-9-NOTICES.txt`.
- **Built.** `pp_nds_encrypt_sk` (padding, hash, chained block encryption, 12-byte header); `pp_nds_wrap` (`rsa_crypt2`: the fixed heads, the 56-byte block `11 | 28 random | 11 x 11 | hash5 | hash2 | 5 random`
  raised to the server's exponent, the data encrypted with the 28 random bytes); `pp_nds_password_hash` (upper-cased as `nds_login` does, shuffled with the **pseudo** ID the server gives; the password-change verbs
  do not upper-case, `upper` = 0); BeginLogin request and reply; FinishLogin request (version 2, flags 0 when the login data is wanted, the wrapped proof of the seed encrypted under the password hash plus 1024 random
  bytes) and reply (the 8 login-data bytes, then the outer layer opened with the hash of the proof, its hash and the echo of the four random bytes checked, the 1024-byte mask removed, the inner layer opened with
  the password hash, the key rebuilt with its header and checked with its own `MA` hash); the `Public Key` attribute read (`DSV_READ` version 1, values only, typeless names) with its reply parser and the location of
  the key in the value (`0x1a` plus the 16-bit word at byte 10, `MA` checked); the entry's distinguished name (`DSV_READ_ENTRY_INFO`, `DSI_ENTRY_DN`) as UTF-16LE, the login identity `pp_nds_finish_auth_message`
  takes; on a connection `pp_nds_read_public_key`, `pp_nds_entry_dn` and `pp_nds_login` (a grace login, NDS -223, is a success flagged `grace`; a refused password is `-EACCES`; a reply that does not verify is
  `-EPROTO`; the session and every internal buffer are wiped on failure).
- **Differences from ncpfs, deliberate.** Every length the server sends is bounded before use (ncpfs trusts `n2`, `n3` and the value lengths); the outer and inner block lengths must be multiples of eight; a server
  key whose modulus is wider than 56 bytes is refused with `-EPROTO` (ncpfs raises a 56-byte block and keeps 56 bytes of the result, which silently loses the top of the result for a wider modulus: NDS servers'
  connection keys are 448-bit); decryption is done on a copy, never in the caller's reply. The callers supply the entropy (`PP_NDS_LOGIN_ENTROPY` = 1061 bytes).
- **Tests.** `tests/host/net/pointprint_nds_login_test.c` + `test_pointprint_nds_login.py`: an authored directory-server model unwraps the proof with the server's private key (a 448-bit fixture), checks it against
  the password it stores, and seals the user's real private key twice; it answers the `Public Key` reads and the DN read. The client logs in with a lower-case password, is refused with a wrong one (-669), takes a
  grace login (-223), refuses a tampered reply (inside the outer layer; a self-consistent reply carrying a damaged key), a server key that cannot wrap, a missing user; every changed byte of a genuine reply is
  refused except the 8 login-data bytes and the two header bytes nothing reads, and every truncation is refused. The script recomputes **independently**: the password hashes (its own port of `nwcrypt.c`'s shuffle,
  tables extracted mechanically from the source text; lengths 0 to 70 including the 32-byte folding), the block-encryption vectors, the unwrapping of the request with Python big integers (the 56-byte block, both
  hashes, the proof under the password hash, the 1024 random bytes) and the whole server reply (outer hash, echo, mask, inner layer, the user's private key byte for byte). Mutation check: dropping the echo check,
  the key check or the upper-casing each fails the suite.
- **Not built.** `__NWDSGetServerDN` (the server's own entry: the caller resolves it with `pp_nds_resolve`), the DSV_SET_KEYS / password-change verbs, packet signing after authentication, SAP 0x0278 discovery,
  the Windows 98 Service for NDS configuration, and linking the login into the print worker (it needs the print worker's entropy and credential flow). A live capture against NetWare 4.x/5.x would confirm the
  wire shapes the authored model checks.

## Round c25 (2026-11-29): journalled re-key, NDS linked into the print worker, the NetWare protocol gaps

Lead decisions of 2026-11-29 00:40 (`docs/directives/fx-pointprint.md`, "Round c25"): (1) operation number 9 for REKEY stays; (2) the re-key is journalled with crash-point tests; (3) `test_netgaps.py` must
compile against the current header; (4) link the NDS login into the print worker with the worker's entropy and credential flow and `__NWDSGetServerDN` as ncpfs does; then close the protocol gaps as
Windows 98's Client for NetWare Networks and Microsoft Service for NDS do, ported from ncpfs where it has the code: packet signing, SAP 0x0278 discovery, the Service-for-NDS configuration, the
password-change verbs.

### 1. The journalled re-key

Contract in `docs/design/user-security-kernel.md` ("Re-key on the user's own password change"). Interface: `CIUKI_NETWORK_LOGON_REKEY = 9` keeps its number; `struct ciuki_network_logon.flags` selects the phase
(`CIUKI_NETWORK_REKEY_PREPARE 1`, `_COMMIT 2`, `_ABANDON 3`; any other value, including 0, is `EINVAL`), the keys stay in `data[0..63]`, no new struct, syscall, message or devctl. ACCOUNT: the hook
`network_rekey(ctx, uid, phase, old, new)` (`apps/accounts/adapter.h`); `mutate` sends PREPARE as soon as both keys exist, `commit_mutation` sends COMMIT after a durable commit, the failed-validation exit of
`mutate` sends ABANDON, and the keys are wiped on every exit. Kernel: `pwl_kind` (list, temporary, journal `.RKY`), `network_pwl_rekey_prepare`, `network_pwl_rekey` (= COMMIT, as before for a caller that never prepared:
it re-seals the list directly), `network_pwl_rekey_abandon`, `pwl_open_recovering` (called by `load_cache`). Mutation check: a recovery that never promotes the journal, and a COMMIT that never retires it, each fail
the crash-point suite.

### 2. `test_netgaps.py`

The browser relink of `test_netgaps.py` compiled the current `chrome.c` with the prepared NetSurf core's include directory first, which holds an older copy of `ciuki/abi.h` (no `struct ciuki_user_input`);
`-Isrc/kernel/include` now precedes it. The prepared `libdeskui.a` also predates `du_pointer_release` (current `chrome.c` calls it): the current `apps/libdeskui/widgets.c` is linked ahead of the archive. What the
test checks is unchanged (4 tests pass).

### 3. NDS on a connection, linked into the print worker (`pointprint_nds_conn.[ch]`, `netprint_nds.[ch]`, `netprint_netware.c`)

Sources (ncpfs 2.2.6-9, GPL-2.0-or-later, owner decision 2026-10-22; read from `sources.debian.org/data/main/n/ncpfs/2.2.6-9/`): `lib/ndslib.c` (`nds_login_auth`: the user is tried in the current context, then in the
context of the server's own entry; `NWDSAuthenticateConn`: server name, BeginAuthentication, the user's public key, the login identity, the signing key wrapped with `rsa_crypt`, FinishAuthentication,
`ncp_sign_start`), `lib/nwnet.c` (`__NWDSGetServerDN` = `NWDSGetServerNameAddress` DSV_GET_SERVER_ADDRESS 53, version 0, name form 0, then `NWDSBufDN`), `lib/ds/setkeys.c` (`NWDSChangeObjectPassword`,
`NWDSVerifyObjectPassword`), `include/ncp/nwnet.h.in`.

- **Order of a logon** (`pp_nds_logon`): complete the typed user name with the name context; the server's own DN (`pp_nds_server_dn`), its entry (resolve); the user (`ENOENT` in the current context and a
  relative name without a trailing period: the user name plus the server's context, from the first period of the server's DN); password login (`pp_nds_login`); authentication of the connection
  (`pp_nds_authenticate`: the server's key, BeginAuthentication, the user's DN and public key, FinishAuthentication). A grace login (-223) still authenticates and is reported. Entries that are aliases,
  referrals or on another server are not followed (`EXDEV`).
- **Packet signing.** `pp_nds_finish_auth_message_sk` carries what ncpfs puts in front of the identity when the connection signs: the 8-byte signing root wrapped for the server with `rsa_crypt`
  (`pp_nds_wrap`); after FinishAuthentication succeeds the connection starts signing with that root (`pp_ncp_sign_start`; the bindery login derives the root from the password instead). The server model
  unwraps the root with its private key and signs from the next request on; a signed queue job is written and closed in the test.
- **SAP 0x0278.** NDS servers advertise the tree name upper-cased and padded with `_` to 32 characters (`pp_nds_sap_tree_name`); `pp_sap_find_tree` finds the nearest directory server of a tree. The provider uses
  it when the name in `\\name\queue` is the preferred tree and no file server of that name answers.
- **Service for NDS configuration** (`netprint_nds.[ch]`): `PreferredTree` and `NameContext` (REG_SZ) read from HKLM through the registry broker. Sources: Windows 98 Resource Kit (Msbatch.inf section
  `[NWRedir4]` with exactly these two keys; chapter 17: "For NetWare 4.x, set a Preferred Server, Preferred Tree, Name Context ..."; chapter 8: the policies "Preferred Tree" and "Default Name Context").
  **The registry path is an assumption**: no source available to this lane names it. The lane keeps the two values under `HKLM\System\CurrentControlSet\Services\NWNP32\NetworkProvider` (the NetWare provider's
  key, where chapter 17 puts `DisableDefaultPassword`), and only `netprint_nds.h` knows the path. A tree that is empty, over 32 characters or not printable is no Service for NDS; a context that is not a name is the
  root. **Not built: the Network control panel page** (Client for NetWare Networks / Service for NetWare Directory Services Properties with preferred server, preferred tree, name context): the panel has no
  NetWare component today and a new one needs its own host interface; until then the values are set with regedit.
- **The provider** (`netprint_netware.c`): with all three environment hooks (`random`, `nds_config`, `nds_credentials` optional) and a preferred tree, an open pings the server (`pp_nds_ping`); a directory server
  of the preferred tree is logged in through the directory with the user's NDS credential, otherwise the bindery path runs as before. The NDS credential decides: none kept for the tree -> the bindery path (which
  asks "Enter Network Password" when it has nothing either); a refused password -> asked again, never tried as a bindery user; the tree does not know the user (`-ENOENT` in both contexts) -> a bindery user.
  The queue is resolved as an NDS object in the name context first (the entry ID is the queue ID of the queue calls: an assumption from ncpfs' use of object IDs, to be confirmed on a live server) and found in
  the bindery emulation of the same authenticated connection when the directory does not know it. The worker's entropy is `getentropy` (the kernel pool) in chunks of 256 bytes.
- **The credential** (`nwcred.[ch]`, `struct cp_ndscred`): an NDS password cannot be kept in the bindery's stored form (the login hash is shuffled with a pseudo object ID the server draws per login), so the sealed
  per-logon password list keeps, per tree, resource `NWNP32\NDS\<TREE>` with the user name and the password (`user\npassword` in the 128-byte password field: the kernel's get returns that field only; a pair longer than
  127 characters is refused with `ENAMETOOLONG`). `cp_netware_verify_nds` is the Enter Network Password check for a tree (`-ENOTSUP` = use the bindery check, nothing sent); Printers (`nw_verify_job`) tries it first and
  saves the answer with the "Save this password" choice as for the bindery.
- **Password verbs.** `pp_nds_change_password` (BeginLogin, the server's key, FinishLogin with the old password's hash and no login data, the key re-sealed under the new hash with the 10-byte header rewritten as ncpfs
  does, DSV_CHANGE_PASSWORD 55 version 0 wrapped for the server) and `pp_nds_verify_password` (DSV_VERIFY_PASSWORD 56 version 1). Neither upper-cases the password (ncpfs: "other NWDS*Password functions do NOT uppercase
  password"), so a password changed with mixed case does not match the login's upper-cased hash: kept faithful to ncpfs and flagged. Not wired to a user interface (Windows 98's "Change Windows Password" lists
  NetWare clients under "Change other passwords"; a caller needs the user's entry and a connection to the server that holds it).
- **Image build.** `apps/desktop/build_desktop.py` links the NDS units and the BearSSL integer core into Printers and the print worker (`NDS_SOURCES`, `-I third_party/bearssl/{src,inc}`).

### 4. Tests

`tests/host/net/test_pointprint_nds_conn.py` builds and runs `pointprint_nds_conn_test.c` (the server DN, the SAP tree name, the logon with both context lookups, refusals, signing, the password verbs) and
`netprint_nds_test.c` (the provider: configuration reader, credential list, NDS print, queue fallback, signing, no credential, refused password, unknown user, bindery-only server, another tree, no entropy, the tree
by SAP, the Enter Network Password check) against the models of the earlier NDS tests combined (login, authentication, resolve, server address, change/verify verbs), and recomputes independently in Python with
big integers: the wrapped signing root (unwrapped with the server's private exponent), the change request (old and new hashes, the re-sealed key) and the verify request. The earlier models gained: a signature key in
FinishAuthentication, a settable signed-block size (56 bytes for the 448-bit server key), an after-reply hook (signing starts after the reply), and a type 0x0278 SAP answer. `test_pointprint.py`,
`test_printing.py` and `test_fx_bc_w32b.py` link the new sources and BearSSL's integer core.

## Round c26 (2026-11-29): the real registry keys, the NetWare Network pages, referrals, Change Other Passwords

Lead decisions of 2026-11-29 01:19 (`docs/directives/fx-pointprint.md`, "Round c26"): (1) find the real keys of the preferred tree and name context in a primary source (Resource Kit text, the INF and
policy files of the owner's Resource Kit media, `third_party/mswin98rskt`, read-only, never copied) before keeping the assumption; (2) build the Network pages Windows 98 has for Client for NetWare Networks
and Service for NDS, Italian and English, with host tests; (3) follow a queue that lives on another server of the tree as Windows 98's NDS client follows referrals; (4) NDS passwords in the sealed list:
accepted; (5) keep the 126-character user+password bound only if Windows 98's PWL has it, else match Windows 98; (6) the shared SDK refresh is the lead's; then the UI for the password-change verbs as
Windows 98's Passwords control panel ("Change Other Passwords" for NetWare/NDS). No new operation, syscall, message, devctl or ABI record in this round (`abi.h` is untouched); the Control Panel's host
interface (`cp_host.nw_begin/nw_poll`, `struct cp_nw_password_request`) is private to the application.

### 1. The registry keys (supersedes the c25 assumption)

**Primary source.** The Resource Kit CD's system policy template `NETADMIN\POLEDIT\WINDOWS.ADM` (the file Policy Editor reads: every `KEYNAME`/`VALUENAME` pair is where Windows 98 itself reads the
setting), categories "Microsoft Client for NetWare Networks" and "NetWare Directory Services" (strings `PrefServer`, `PrefTree`, `DefaultNameContext`, `DefaultLogonType` in the template's `[strings]`):

| Setting (policy text) | Key under `HKLM` | Value | Limit in the template |
| --- | --- | --- | --- |
| Preferred server | `System\CurrentControlSet\Services\NWNP32\NetworkProvider` | `AuthenticatingAgent` (string) | `MAXLEN 48` |
| Preferred Tree | `System\CurrentControlSet\Services\VxD\NWREDIR` | `PreferredNDSTree` (string) | `MAXLEN 32` |
| Default Name Context | `System\CurrentControlSet\Services\VxD\NWREDIR` | `DefaultNameContext` (string) | `MAXLEN 250` |
| Default type of NetWare login | `...\NWNP32\NetworkProvider` | `LogonType` (0 bindery, 1 tree) | (not used here) |

The other documents agree: Resource Kit appendix D, `[NWRedir]` (`FirstNetDrive`, default `F:`; `PreferredServer`; `ProcessLoginScript`, 0/1, default 1) and `[NWRedir4]` (`PreferredTree`,
`NameContext`) are Msbatch.inf **setup parameter** names, not registry names (the preferred server's setup name is `PreferredServer`, its registry value `AuthenticatingAgent`); chapter 17 puts
`SupportLFN`, `MaxLIP`, `SupportBurst`, `ShellVersion` under `VxD\Nwredir` and `DisableDefaultPassword` under `NWNP32\NetworkProvider`; chapter 17's troubleshooting: "Make sure the correct preferred
server is set and that Enable logon script processing is checked in the properties for Client for NetWare Networks". The c25 values `PreferredTree` / `NameContext` under `NWNP32\NetworkProvider`
were the setup names in the wrong key and are gone; only `apps/libprint/netware_config.h` knows the locations.

**Still an assumption, one place.** No source this lane can read (the Resource Kit text, its media, Microsoft's public TechNet pages found by search, the Windows 95 DDK) names the registry values
behind "First network drive" and "Enable logon script processing". They are kept in the `VxD\NWREDIR` key under the setup names `FirstNetDrive` (string `"F:"`) and `ProcessLoginScript` (DWORD 0/1);
nothing but the Network page reads them. Owner material (below, report): a Windows 98 registry export with Client for NetWare Networks installed.

**Code.** `apps/libprint/netware_config.[ch]` (MIT; weak declarations for the Control Panel's many fixtures): `struct cp_nw_config` (server, drive, script flag, tree, context), Windows 98's defaults,
`cp_nw_config_validate` (server 1-47 characters without blanks or `\ / : * ? " < > | , ; = + [ ]`, tree 1-32 printable without blanks, context a complete NDS name of at most 250, drive `A`-`Z`, flag 0/1),
`cp_nw_config_read` (the print worker reads it through the registry broker's reader; a value that is absent, invalid, over-long or of the wrong type is the default), `cp_nw_config_write` over a
`struct cp_order_writer` (only what differs, an empty server/tree/context removes its value, nothing written for an invalid configuration). `cp_nds_config_read` (`netprint_nds.[ch]`) is now a view of it and
carries the preferred server (`struct pp_nds_config.server`).

**The preferred server in the provider.** When the name in `\\name\queue` is the preferred tree and no file server of that name answers, the connection goes to the preferred server if it advertises and
is a directory server of that tree (ping), else to the nearest directory server by SAP type 0x0278 as in c25 (the server the client connects to first, as the Resource Kit describes the preferred server).

### 2. The Network pages (`apps/control/network_admin.inc`, `netware_settings.inc`, `netware_ui.h`)

Windows 98 lists "Client for NetWare Networks" and "Service for NetWare Directory Services" among the installed clients and services (Resource Kit chapter 17, "Setting Up Microsoft Service for NetWare
Directory Services"); the Network > Configuration page of the Control Panel now lists both (when the registry exchange is there, `cp_host.w32_registry`) with their description. Properties opens:
- **Client for NetWare Networks Properties**, General: Preferred server (edit), First network drive (A: to Z:), Enable logon script processing (check box).
- **Service for NetWare Directory Services Properties**, General: Preferred tree, Workstation default context.
Values are validated in the dialog (the warning stays on top of the sheet, the sheet keeps what was typed), kept in `a->nw_config` and written by **Apply** before the provider settings; a write the
registry service refuses (a non-administrator) says so and sends nothing further; a standard user's machine-locked page does not open the property pages at all (as for Client for Microsoft Networks). The
registry transport is the W32R exchange the panel already uses (`desk_w32_exchange`), as `voodoo_settings.inc` does; its fixture can refuse a write. English and Italian (`apps/control/po/it.po`:
"Client per reti NetWare", "Servizio per NetWare Directory Services", "Server preferito", "Prima unità di rete", "Albero preferito", "Contesto predefinito della workstation"; the Italian Windows 98 wording is
Wine's/Microsoft's terminology where known, otherwise a direct rendering to be checked against Windows 98 Italian media).

### 3. Referrals, remote entries and aliases (`pointprint_nds.[ch]`, `netprint_netware.c`)

Sources (ncpfs 2.2.6-9 `lib/nwnet.c`, GPL-2.0-or-later, fetched from `sources.debian.org`): `NWDSResolveName99` (the reply kinds), `__NWDSResolveName2` (the loop: alias -> resolve the aliased name, up to 64 levels,
`ERR_ALIAS_OF_AN_ALIAS`; referral -> ask each referred server in turn), `NWDSFindConnection2` and `NWDSBufGetPtr`/`NWDSBufUnicodeString` (the address and string encodings, padding to four bytes),
`lib/nwnet_i.h` (`DS_RESOLVE_REPLY_*`).
- **Parser.** `pp_nds_parse_resolve_full` decodes LOCAL (ID), REMOTE (ID, reserved, the addresses of the server that holds it), ALIAS (counted UTF-16 name, printable ASCII, terminated), REFERRAL (depth, server count,
  per server an address count) and REFERRAL_AND_ENTRY (an ID, or `0xffffffff` and the servers); only IPX addresses (type 0, 12 bytes) are used, at most 8 candidates kept, at most 1024 listed servers read,
  at most 64 addresses per server; every other shape is `EPROTO`, every truncation tested.
- **Provider.** `nw_nds_queue` resolves the queue's name on the authenticated connection and follows the answer: an alias on the same connection; a remote entry or a referral by moving the slot's connection
  to a referred server (`nw_hop`: logout and close the old one, the endpoint stays, open, negotiate, NDS-log in with the user's credential: a server of another tree or one that refuses the credential is
  skipped, the next candidate is tried); the queue ID is the entry ID on the server that holds it. Bounds (the lane's, ncpfs has none beyond the alias limit): 64 alias levels, 8 servers followed per name;
  more is `EDEADLK` (CiukiOS has no `ELOOP`). When no candidate can be used the open fails with the last reason (`ETIMEDOUT` for a dead server, `EACCES` with the "Enter Network Password" want for a refused
  credential); the first connection is gone by then (a failed referral has no bindery fallback: a name the directory refers elsewhere is not in this server's bindery context either). A reply without a usable
  address leaves the decision to the bindery of the current connection, as before.
- **Not done.** The queue's "Host Server" attribute (a queue object can live in a partition of one server while its queue volume is on another) is not read: the queue calls go to the server that holds the
  entry, which is where ncpfs sends them too. Named in the report as the next live-capture item.

### 4. The password list: no pair bound (decision 5)

Windows 98's own password cache documents none: the Password Cache Services of the Windows 95 DDK (`WIN95DDK/HTML/S2DD3.HTM`) name no limit, the Resource Kit none, and `WNetCachePassword`'s length parameters
are 16-bit (Wine `dlls/mpr/pwcache.c`, ReactOS `dll/win32/mpr/pwcache.c`, derived from the Windows for Workgroups SDK); the only limit found is Windows for Workgroups' 255 entries per PWL (Microsoft
Q90271). The 126-character user+password bound of c25 came from packing both into one 128-byte field and is gone: a tree's credential is two entries of the sealed list, `NWNP32\NDS\<TREE>` (the password)
and `NWNP32\NDSUSER\<TREE>` (the user name), each in the password field of its own; the c25 form is still read when no user entry exists and is replaced at the next save; a failure between the two writes
removes the new user entry (never a new user with the old password). What remains is the kernel entry's 127 characters per field, which is also the longest NetWare password (`PP_NW_PASSWORD`). NDS
passwords stay in the sealed per-logon list (decision 4: accepted; the NDS login hash needs the password at every login).

### 5. Change Other Passwords for NetWare and NDS

Windows 98's Passwords control panel > Change Other Passwords asks which provider ("Microsoft Networking", "NetWare or compatible network") and then the old, new and confirmed password. The page now
carries a **Network provider** list (Microsoft Networking always; NetWare or compatible network when the host can change one; Service for NetWare Directory Services when a preferred tree is set), the
server (or tree) and user fields follow the choice (NetWare: the preferred server prefilled; NDS: the tree prefilled), passwords up to 127 characters, shown as stars, wiped on every exit.
- **Bindery** (`pp_ncpc_change_password`, `pp_ncp_change_password_body`, `pp_nw_new_password_block`): ncpfs `ncp_change_login_passwd` (NCP 23/75 "Keyed Change Password": the old stored form encrypted with the
  connection's login key, the object type and name, a length byte `((min(len,63) ^ old[0] ^ old[1]) & 0x7f) | 0x40`, the new stored form through `newpassencrypt` in two blocks keyed by the old one) and
  `lib/nwcrypt.c` `newpassencrypt` with its 272-entry table extracted mechanically from the file. No login is needed (the old password proves itself, as `nwpasswd` does); a server without encrypted
  login is `EOPNOTSUPP` and nothing is sent in clear. Verified against an independent Python port (`test_pointprint_ncp_change.py`, 75 cases of every length) and against the model server, which accepts
  one golden request only.
- **NDS** (`cp_netware_change_password` with `nds` = 1): the logon with the old password (it proves the password and finds the user's and the server's entries), then `pp_nds_change_password` (c25). ncpfs'
  rule is kept: the change verbs hash the password as typed, the login upper-cases, so an old password typed in lower case is refused by the verb's own login (the Control Panel says "refused").
- **Cache.** On success the user's cached credential for that server or tree is replaced by the new password when it names the same user (case-insensitively); another user's entry is left alone; a cache
  that cannot be written leaves the change done and the stale entry (the next use asks again).
- **Host.** `cp_host.nw_begin/nw_poll` run `cp_netware_change_password(cp_netware_native_env(), ...)` on a job thread (`apps/control/main.c`), the request is wiped when the work ends, the UI shows
  "Changing the NetWare password..." with every control disabled and the result in plain words (refused, no such server or user, no answer, no encryption, no directory service, other). The Control
  Panel's sources now include the NetWare client (`apps/desktop/build_desktop.py`; BearSSL's integer core is already among its certificate sources, each file linked once).
- **Error codes** (CiukiOS errno set): refusal `EACCES` (the server's refusal of the old or of the new password: a completion code other than "no such object" is read as a refusal), unknown user
  `ENOENT`, `ENOTSUP` for NDS without the service or a server that is no directory server of the tree and for a bindery server without encrypted login (`EOPNOTSUPP` is `ENOTSUP`; the page words it by
  the provider chosen), `EDEADLK` too many aliases or servers, `EIO` for our own failures (no entropy). The completion codes of a real NetWare server for a refused keyed change are not documented in
  anything readable here (the model uses 0xde for a wrong old password and 0xff otherwise): to be confirmed against a live server.

### 6. Tests

`test_netware_config.py` (the settings: locations, defaults, read, validate, write, round trip), `test_pointprint_nds_conn.py` (provider test: configuration reader on the new keys, the two-entry credential
with the c25 form, referrals and the preferred server on a two-server model with dead servers, NDS change password), `test_pointprint.py` (the full resolve-reply parser with every truncation; bindery change
password; all earlier tests), `test_pointprint_ncp_change.py` (the independent port), `test_control_netware.py` (the production Control Panel: components, both property sheets, Apply writing and removing
the registry values, refusals, non-administrators, the provider list and the three password flows; six frames pinned in `control-completion-goldens.json`).

## Round c27 (2026-11-29): the NetWare settings linked everywhere, the lint, the Printers frames, stale pins

No new operation, syscall, message or ABI record: `abi.h` and the public SDK headers are untouched. The round is host-test and build hygiene around the c26 pages.

### 1. The NetWare settings are linked, not weakly declared

`apps/libprint/netware_config.c` needs one function of the NDS codec, `pp_nds_name_complete` (the Novell name rules). The codec file `pointprint_nds.c` also calls the NCP transport (`pp_ncpc_call`), so
linking it into every fixture that compiles the Control Panel would have dragged the whole NetWare stack into about thirty programs. The name rules (`pp_nds_name_complete`, and `pp_nds_name_printable`,
the printable-ASCII rule they share with the resolve message) moved, unchanged, to `apps/libprint/pointprint_nds_name.c`, which depends on libc only. Every program that compiles `apps/control/app.c`
links `netware_config.c` and `pointprint_nds_name.c`; the `CP_NW_WEAK` declarations and `cpn_available()` of c26 are gone (the page no longer tests a symbol address). The production images link both
(`apps/desktop/build_desktop.py`: the `NDS_SOURCES` list gained the new file for the Control Panel, the Printers application and the print worker).

Fixtures updated (list of sources only): every `tests/host` program that links `app.c` (about 20 files, all in the verification table); `tests/host/security/test_control_panel_accounts.py` also links the
NetWare client units that `apps/control/main.c` (Change Other Passwords) needs and a `desk_worker_spill` seam stub in `control_desktop_test.c` (desktop.c is not linked there; with no launcher started the
real function refuses with `EAGAIN`, and so does the stub). `tests/host/pointprint_sources.py` is the one list of the Point and Print / NetWare units that `apps/printers/main.c` links;
`test_printing.py` and `test_control_ui.py` take it instead of repeating it.

### 2. Lint of this lane's literals

`scripts/l10n.py lint --area control` reported 35 unmarked literals in files of earlier rounds. 34 are not user text and carry `/* l10n-ignore: <reason> */`: batch lines written to GLIDE.BAT, digest
domain tags, the INF `Signature` values, the `Windows 4.0` print environment, the NCP signature constant (ncpfs), NDS attribute names, the staged-file magic and the Windows 98 registry value names. Two
were user-visible and are now translated: the test page's text and its print job name (`apps/printers/main.c` `install_test_page`, `_()` at use; `apps/printers/po/it.po`: "Pagina di prova di CiukiOS ..." and
"Pagina di prova"). `scripts/l10n.py check` and the lint are clean.

### 3. Printers fixture of the Control Panel UI test

`test_control_ui.py`'s `printers_review` fixture did not link the Point and Print units (c9-c26), nor did it pass their include paths. Besides the shared list it now takes BearSSL, mspack and the Win32
headers (as `test_printing.py`). Linking it with the Control Panel's replay header exposed a latent clash: eight units of `apps/libprint` defined a static function called `poll`, which collides with the POSIX
`poll()` as soon as `<poll.h>` is in scope; they are now `pp_<unit>_poll` (no behaviour change). The only frame that changed is `printers-add-local` (the Add Printer wizard's local page with the Have Disk
button added in c21/c22); it was viewed in Ciuki Blue Italian and Windows Standard English, nothing clipped, and the four pins were re-recorded for that fixture only.

### 4. Stale pins against the integration

`wt/staging` re-pinned the Control Panel frames in `fx-integfix10` (704724430). This tree renders exactly those pins, so the failure was a stale pin, not a rendering change of this lane: `cp-internet-general`
in `control-completion-goldens.json`, and in `control-ui-goldens.json` 76 changed frames (the Internet Options and Network pages) and four new `control-internet-action1845` frames; every one of the 80
values was checked equal to staging's pin before it was written. `tests/host/test_devices.py`'s `control-internet` pin (`control-goldens.json`) is stale on staging too (the same test fails there with
the same hashes) and was left alone.

### 5. NetSurf's print units

`sdk/netsurf/build.py` linked every `apps/libprint/*.c` into the browser's toolkit archive. On `main` that directory holds five files; with the Point and Print and NetWare client units the browser build
fails (`ciuki/sha256.h`, BearSSL and mspack headers are not on its include path) and the browser never calls them. It now names the five print units it uses (`NETSURF_LIBPRINT`). This would have broken the
NetSurf host suites at integration.

## Round c28 (2026-11-29): the Win16 printer-driver host

Implemented 2026-11-29 (`date -Is` 2026-11-29T07:14+01:00). It supersedes the "Depends on the Win16 plan" note of continuation 16 and
decision 2 of continuation 19 ("bound printers stay RAW-only until a driver host exists"): a printer bound to an installed Windows 9x
driver now prints through that driver.

**Sources.** Microsoft Windows 3.1 DDK, *Device Driver Adaptation Guide* (ddag31qh.hlp, read through the mirror
<https://dos-help.soulsphere.org/ddag31qh.hlp/>): "Enabling and Disabling Physical Devices" (Enable called twice, GDIINFO then the
PDEVICE sized by `dpDEVICEsize`, the PDEVICE's first word nonzero), "Physical Objects" (RealizeObject twice: size, then realize), "Print
Jobs" (SETABORTPROC, STARTDOC with the job title and the Windows 3.1 `DOCINFO`, NEWFRAME, ENDDOC, ABORTDOC "normally the driver cleans
up and calls DeleteJob"), "Print Manager Support" and the reference topics `Control`, `Output` (styles OS_ARC 3 ... OS_ROUNDRECT 72; 1
done, 0 error, -1 "GDI simulates"), `RealizeObject` (OBJ_PEN 1, OBJ_BRUSH 2, OBJ_FONT 3; NULL `lpOutObj` asks the size; a negative style
deletes), `ExtTextOut` (twelve arguments; a negative count measures), `StretchDIBits` (seventeen arguments; scan lines copied, -1
simulate), `OpenJob` (SP_ERROR -1 ... SP_OUTOFMEMORY -5), `GDIINFO`, `DRAWMODE`. Wine's 16-bit printer-driver host, removed from Wine in
2003: `include/win16drv.h` at tag wine-20011004 (the export ordinals ORD_COLORINFO 2, ORD_CONTROL 3, ORD_DISABLE 4, ORD_ENABLE 5,
ORD_OUTPUT 8, ORD_REALIZEOBJECT 10, ORD_EXTTEXTOUT 14, ORD_STRETCHDIBITS 28, ORD_EXTDEVICEMODE 90, ORD_DEVICECAPABILITIES 91;
GETGDIINFO 1 and INITPDEVICE 0; DRAWMODE with the Windows 95 tail), `graphics/win16drv/prtdrv.c` (the argument order and widths of
PRTDRV_Enable/Control/RealizeObject/ExtTextOut) and `init.c` at tag wine-20020228 (CreateDC: GETGDIINFO, a PDEVICE of `dpDEVICEsize`,
INITPDEVICE; Copyright 1996 John Harvey, 1998 Huw Davies, LGPL). Wine 10.0 `dlls/gdi.exe16/printdrv.c` and `gdi.exe16.spec` (GDI.240-247
OpenJob ... EndSpoolPage, their argument words). Windows 98 Resource Kit ch. 11 (build/rskt `wrkc11_1.htm`), "Enhanced Metafile
Spooling": "all output to non-PostScript printers spools as enhanced metafiles (EMFs) ... The 32-bit printing subsystem spooler
interprets the EMF in a background thread and sends the information to the printer driver", and "Printer Drivers" (the universal
driver and the minidrivers installed with a local or network printer).

**Architecture (as Windows 98).** A Win16 or Win32 program prints through GDI (a Win16 program's GDI calls are bridged to the Win32 GDI
by `sdk/win16/ui`); for a bound printer the Win32 GDI always spools EMF (`sdk/win32/gdi32/printing.c`: the bound check now refuses only
an unreadable binding, and a printer DC of a bound printer starts its document with the EMF datatype, since CiukiOS's own PCL/PostScript
would bypass the driver). The spooler (`apps/printers/spool.c` with `apps/libprint/print.c`) gives an EMF job of a bound printer to
`cp_bound_render` (`apps/libprint/w16render.c`) instead of the native replay:
1. the binding's generation is read back from the sealed store `/System/PrintDrivers/store` with `pp_store_get`, which revalidates the
   record, the exact file set, every byte against the manifest and the binary structure (the integrity of the copied files at every
   use, not only at install); the driver file must be a Win16 NE (`PP_BINARY_NE`; a PE driver gets `ENOTSUP`: no PE DDI host exists,
   and Windows 9x printer drivers are 16-bit);
2. the spooler starts the driver file itself in the store (`p-<digest>/files/<driver>`), current directory its files directory: the
   kernel starts `/System/Win16/win16host.exe` for a Windows NE image (`personality.c w32_spawn`), in the user's account and session
   like every user process; the host's command tail is `/PRINTDRIVER "<EMF>" "<output>" "<model>" "<port>" "<title>"`;
3. the host (`sdk/win16/host/main.c print_driver`) makes a service task, enables the driver for the model (`lpDestDevType`) and port,
   plays the EMF through the DDI (`sdk/win16/host/prndrv.c`) and writes what the driver sends to GDI's Print Manager functions to the
   output file; exit code 0 only when the driver closed its job;
4. the output is the job's rendered data, delivered by the worker exactly as every rendered job (port, SMB queue, NetWare queue). A
   failed render, a driver fault or a render longer than 10 minutes (`CP_RENDER_MS`, the process is killed) leaves no output and the job
   in Error: no partial device data is sent ("Print path after installation").

**The DDI client (`prndrv.c`).** Every call is a far call on the service task's 16-bit stack (`w16_host_far_call`, the frame discipline
of the 32->16 thunks) with the DDK's Pascal argument order. Strings, rectangles, points, logical objects and DIB bands are copied to a
64 KiB scratch segment the task owns; realized physical objects live in their own blocks while selected and are deleted with a negative
style before Disable. CreateDC = `w16prn_open` (LoadLibrary of the driver on the task, LibEntry runs; the DDI entries by ordinal; Enable
GETGDIINFO, a printer's `dpTechnology` DT_PLOTTER/DT_RASPRINTER/DT_CHARSTREAM required; Enable INITPDEVICE; a zero first PDEVICE word
refuses); DeleteDC = `w16prn_close` (ABORTDOC of an open document, object deletion, Disable, FreeLibrary: WEP runs). Physical colours come
from ColorInfo when the driver exports it. A rectangle or ellipse the driver declines (-1) is drawn as its outline polyline, as GDI
simulates; bitmaps go in bottom-up bands that fit the scratch segment (a top-down EMF DIB is reordered). The EMF playback accepts the
records the CiukiOS spool contains (header, EOF, SETBKMODE, SETTEXTCOLOR, SETBKCOLOR, MOVETOEX, LINETO, SELECTOBJECT with the stock
objects, CREATEPEN, CREATEBRUSHINDIRECT, DELETEOBJECT, ELLIPSE, RECTANGLE, STRETCHDIBITS, EXTCREATEFONTINDIRECTW, EXTTEXTOUTA/W,
POLYGON16, POLYLINE16) and refuses any other record, as the text replay does: a page is never printed partially. The whole spool file is
checked before the job opens; NEWFRAME follows each page, ENDDOC the last; any failure sends ABORTDOC.

**The Print Manager functions (GDI.240-247, `run.c spool`).** OpenJob opens a job in the host's spool ops (the output file in
production) and returns a handle 1..4 (`W16_PRINT_JOBS`), WriteSpool writes, StartSpoolPage/EndSpoolPage reach the spool ops, CloseJob
commits, DeleteJob discards (the DDK: "deletes an open job, removing it from the print queue"; Wine 10.0 closes it like CloseJob),
WriteDialog shows the driver's text with OK/Cancel and the caption "Printing Error" as Wine, GetSpoolJob answers 0 as Wine. Without spool
ops OpenJob answers SP_ERROR; an SP_ code of the spooler reaches the driver and through STARTDOC the caller (`last_escape`).

**Runtime additions (`sdk/win16/host`).** `w16_host_service_task`/`w16_host_service_end` (a task without a program module: TDB, PSP,
environment, a 16 KiB stack that is also its DS, run on the calling thread, holding the Win16 token), `w16_host_load_library`/
`w16_host_free_library` (KERNEL.LoadLibrary/FreeLibrary for a task, through the loader's open callback), `w16_host_far_call`. A guest
fault in the driver ends the host as any task fault does.

**Security.** The driver runs in a separate Win16 host process of the printing user, never in the spooler, a service or the kernel; it
reads the EMF of that user's own job and writes only the job's output file; the driver bytes are revalidated against the generation's
manifest at every job; the store is SEALED (every subject reads, none changes it). No new privilege, syscall or ABI record.

**Point and Print and drivers of Windows 98.** Installation is unchanged (the copy, verification, store, registry and binding of the
earlier rounds); what changes is that a bound printer prints. Windows 98 checks a driver's imports only when GDI loads it: an import the
host does not provide is bound to an undefined-dynalink stub (`W16_LDR_UNDEFINED_DYNALINK`), which faults if called, and that job ends in
Error. The GDI exports a universal-driver minidriver set needs beyond the Print Manager functions (the brute functions `dm*`, GDI's
raster-font realization for "print TrueType as graphics", UNIDRV.DLL's own imports) are not implemented: listed under Remaining.

**Tests.** `tests/host/win16/test_prndrv.py`: the authored driver `tests/host/win16/apps/testprn.c` (Open Watcom 1.9, MIT, the DDK
ordinals, a line-oriented page language) on the production Win16 host with the libx86emu CPU: GDIINFO/PDEVICE through Enable,
QUERYESCSUPPORT, a two-page EMF job (text, pen, brush, rectangle, a declined ellipse drawn as its outline, a polyline, a top-down DIB band)
compared byte for byte, page brackets, no device font, cancellation, damaged spool files, SP_OUTOFDISK, DeleteDC with an open document,
Enable refused, a display driver, a missing file, a faulting driver; `CIUKI_W16_PRINTER_DRIVER='<path>|<device>'` probes an original
driver the owner supplies (ignored input). `tests/host/test_print_w16render.py`: the spooler's render over a real sealed generation (the
spawn seam checks the host's command and plays its part): delivery, a failed render, a damaged generation, a missing generation, RAW.
The owner's driver pack (`third_party/Ultimate Windows Driver Pack`) has no printer driver (no `.DRV`/PPD files, no INF of class
Printer among its 6599 files), so no original driver ran.

**Needs a QEMU boot (for the lead).** An image with a printer bound to a Win16 driver generation: printing from WordPad (Win32) and from a
Win16 program; serial/klog `[win32] is5 path=win16` for the driver host's start, the host record `win16-print-driver-done` (or
`win16-print-driver-failed <error>`), the job's rendered output on the port, and no `qemu` exit of the spooler.

## Round c29 (2026-11-29): GDI output of every program through the driver, PostScript as RAW, GDI's services to drivers

Implemented 2026-11-29 (`date -Is` 2026-11-29T11:36+01:00). Lead decisions of 2026-11-29 10:52 (`docs/directives/fx-pointprint.md`,
"Round c29"): (1) native CiukiOS programs printing to a printer bound to a Windows driver go through EMF so the driver renders, and the
Printers test page works on bound printers; (2) PostScript printers follow Windows 98 (the driver renders while the application
prints, the spooler receives RAW PostScript), non-PostScript printers keep EMF spooling; (3) no licence line for the Wine 16-bit host
that was only read. Then the GDI services Windows 3.1/98 gives Unidrv minidrivers and PSCRIPT.DRV.

**Sources.** Microsoft Windows 3.1 DDK, *Device Driver Adaptation Guide* (ddag31qh.hlp, mirror
<https://dos-help.soulsphere.org/ddag31qh.hlp/>): "Brute Functions" (`printbrute.html`: dmRealizeObject, dmEnumDFonts, dmEnumObject,
dmColorInfo, dmBitBlt, dmOutput, dmPixel, dmStrBlt, dmScanLR "take the same parameters and return values as the corresponding driver
functions", lpDevice a BITMAP; "use the brute functions only for monochrome (not color) bitmaps"; a colour whose weighted average is
128 or more is white), `PBITMAP.html` (the 32-byte BITMAP, rows 16-bit aligned, bmSegmentIndex/bmScanSegment/bmFillBytes for huge
bitmaps), `FONTINFO.html` (fields, dfType PF_RASTER_TYPE 0 / PF_DEVICE_REALIZED 0x80, the character table after the structure,
offsets from the FONTINFO segment, the Windows 3.x extension only with RC_BIGFONT), `ScanLR.html` (0x0001 find the colour / its
absence, 0x0002 scan left; -1 none, 0x8000 outside), `Pixel.html` (NULL lpDrawMode reads), `Output(OS_SCANLINES).html`,
`ColorInfo.html`, `RealizeObject.html` (0 for a font the device cannot realize), `StrBlt.html`, `ExtTextOut.html` (ETO_OPAQUE 2,
ETO_CLIPPED 4; negative count measures), `GDIINFO.html` (dpRaster RC_BITBLT 0x0001, RC_BANDING 0x0002, RC_BIGFONT 0x0400, ...;
dpText), `NEXTBAND.html` (3), `BANDINFO.html`/`BANDINFOSTRUCT.html` (24), `printesc.html` (the empty band ends the page),
`SETABORTPROC.html` (9; lpInData points to the hDC the driver passes to OpenJob), `GETTECHNOLOGY.html` (20; "PostScript"),
`ExtDeviceMode.html` (90; DM_UPDATE 1, DM_COPY 2, DM_PROMPT 4, DM_MODIFY 8; wMode 0 returns the size; IDOK/IDCANCEL),
`DeviceCapabilities.html` (91), `LPDEVMODE.html` (Windows 3.1 DEVMODE, dmSpecVersion 0x30A, the DM_ field bits). Wine 10.0
`dlls/gdi.exe16/gdi.exe16.spec` (QueryAbort 155; DMBITBLT 201 ... DMTRANSPOSE 220, all Wine stubs) and `include/wingdi.h` (DC_PAPERS 2,
DC_COPIES 18, DMORIENT_, DMPAPER_ values) and `include/wine/wingdi16.h` (FONTINFO16, BITMAP16). Windows 98 Resource Kit ch. 11
(`build/rskt/wrkc11_1.htm`, read-only): "In Windows 98, all output to non-PostScript printers spools as enhanced metafiles (EMFs). By
contrast, output to PostScript printers spools as PostScript-language raw printer data." [MS-EMF] for the records the native
producers write. The DDK pages read do not define dmTranspose, dmStretchBlt, dmStretchDIBits, dmDIBBits or dmSetDIBToDev for GDI's
monochrome library: they are not provided (an import of them binds to an undefined-dynalink stub).

**1. Native documents to a bound printer (`apps/libprint/render.c`).** `options()` now tells a bound printer apart (its binding read;
an unreadable binding refuses, EILSEQ; a producer-side host hook still decides) and the text, picture and formatted-document
submitters draw standard EMF pages for it (`bound_text`, `bound_image`, `bound_doc`, an in-memory [MS-EMF] writer): logical units are
twips of the upright paper, text in 10-point Courier New on the native 6 x 12 point grid, formatted text at its baseline
(EMR_SETTEXTALIGN TA_BASELINE) in Arial, Times New Roman or Courier New with weight and italic, rules as filled rectangles without an
outline, pictures as 24-bpp top-down EMR_STRETCHDIBITS sampled to at most 1.2 Mpixel. The pages go to `cp_submit_emf`; the native
PCL/PostScript/text writers never see a bound printer. The Printers test page (`cp_submit_text`) is therefore printed by the driver
on a bound printer. A page range that selects no page has nothing to print (EINVAL); uncollated copies are not applied to EMF (the
spooler repeats the rendered job).

**2. PostScript printers.** Windows 98's GDI calls PSCRIPT.DRV inside the application, so the spool file is RAW PostScript. CiukiOS
cannot load a 16-bit driver into a Win32 or native process; the equivalent is a render in the application's own session, before the
job is queued, by a child the application waits for:
- `printspool --render-postscript <root|-> <printer> <EMF> <output> <title> <width> <height> <landscape>`
  (`cp_render_postscript_command`, `apps/libprint/w16render.c`; dispatched by `apps/printers/spool.c` main) reads the producer's
  binding and runs `cp_bound_render_ex(..., CP_RENDER_POSTSCRIPT)`: the Win16 host gets `/POSTSCRIPT`, enables the driver and plays the
  EMF only when GETTECHNOLOGY says "PostScript" (`w16prn_is_postscript`); otherwise it exits 3 without output. Exit 0 rendered, 3 not
  PostScript, 1 failure.
- Native producers: `cp_submit_emf` (`apps/libprint/print.c`) runs it for a bound printer (`cp_prerender_spawn`, the program
  `/System/printspool`); exit 0 queues the PostScript as RAW (`cp_submit_file`), 3 queues the EMF (the spooler renders it, the
  non-PostScript path), a failure fails the submission (no job, EIO); no spooler program on the system keeps EMF.
- Win32 programs: `EndDocPrinter` (`sdk/win32/gdi32/printing.c postscript_prerender`) resolves CreateProcessA, WaitForSingleObject
  and GetExitCodeProcess from kernel32 and runs the same command on the job's data; exit 0 with output replaces the data with the
  PostScript and removes the `type` record (the job is RAW). Every other outcome keeps the EMF, so a process service missing at run
  time never loses a job (the spooler then renders it through the driver).
The render's DEVMODE carries the job's orientation and paper; bounded by `CP_RENDER_MS` (10 minutes) plus a minute for the child.

**3. The job's DEVMODE.** `cp_bound_render_ex` writes a Windows 3.1 DEVMODE (`<output>.dm`: the model as dmDeviceName, spec 0x30A,
DM_ORIENTATION | DM_PAPERSIZE, DMPAPER_LETTER/LEGAL/A4 or DMPAPER_USER with DM_PAPERLENGTH/WIDTH in tenths of a millimetre; copies
are left to the spooler, which sends the rendered job once per copy) and passes `/DEVMODE "<file>"`. The host (`w16prn_open_ex`)
asks the driver's ExtDeviceMode for its DEVMODE size (wMode 0) and merges the job's public fields into the driver's full DEVMODE
(DM_COPY | DM_MODIFY, as DocumentProperties does for a Win32 application), and Enable receives that (both calls); a driver without
ExtDeviceMode receives the job's DEVMODE itself. `w16prn_device_mode` (any mode, DM_PROMPT included: the driver shows its own
dialog) and `w16prn_device_caps` (DeviceCapabilities) are the API for the setup dialogs.

**4. GDI's services to drivers (`sdk/win16/host/brute.c`, `prndrv.c`).**
- *Brute functions* (GDI.201-215 above): ROP2 from DRAWMODE (result bit 2·pen + dest of Rop2 − 1) and ROP3 for dmBitBlt (bit
  4·P + 2·S + D of the operation index; the source copied before the destination is written); Output styles OS_POLYLINE (the last
  point excluded, as LineTo), OS_RECTANGLE and OS_ELLIPSE ([l, r) x [t, b), fill by the brush, outline by the pen), OS_ALTPOLYGON
  and OS_WINDPOLYGON (pixel-centre scan conversion), OS_SCANLINES; other styles answer 0xFFFF so the driver can let GDI simulate.
  GDI's physical pen (style, width, colour bit) and brush (solid, hollow, the six hatches with the DRAWMODE background) are its own
  records; dmRealizeObject answers 0 for OBJ_FONT. dmPixel, dmScanLR and dmColorInfo follow the DDK pages; dmEnumObj enumerates the
  12 pens and 9 brushes a monochrome device has through the driver's callback; dmEnumDFonts answers 1 (no device fonts). The host
  has no FPU in its freestanding build and links no runtime: 64-bit divisions are done by a shift-subtract routine.
- *Raster fonts.* When the driver's RealizeObject answers 0 for a logical font, GDI realizes its raster font: the CiukiOS face
  nearest the logical font (fixed pitch or a typewriter face: Inconsolata; FF_ROMAN or a serif face: Noto Serif; otherwise CiukiOS
  Sans; `/system/fonts/*.CFN`, OFL), scaled by the integer factor nearest the requested size, as a FONTINFO with its character table
  and column-ordered glyphs in one global block: the Windows 2.x layout within 64 KiB, or with RC_BIGFONT the Windows 3.x layout
  (DFF_FIXED/DFF_PROPORTIONAL, 32-bit offsets, a glyph never across a 64 KiB tile) up to 1 MiB, the scale shrinking until it fits.
  The driver's ExtTextOut receives it ("whether realized by the device or provided by GDI"); dmExtTextOut/dmStrBlt draw it with the
  DRAWMODE colours, CharExtra, lpCharWidths, ETO_OPAQUE/ETO_CLIPPED, dfUnderline/dfStrikeOut; dmGetCharWidth gives its advances.
  Italic is not simulated (dfItalic 0).
- *Abort procedures.* At STARTDOC GDI sends SETABORTPROC with the hDC (the PDEVICE's global handle) and records it with the job's
  cancellation flag; QueryAbort(hDC) answers FALSE once the job is cancelled, which the driver turns into SP_APPABORT and GDI into
  ABORTDOC (the job is removed).
- *Banding.* A driver with RC_BANDING gets no NEWFRAME: for each page GDI scans the page (text, graphics and their bounds), asks
  NEXTBAND for each band, sends BANDINFO when the driver has it (the page's content in, the driver's wish out), plays the page clipped
  to the band (only the text or graphics the band asked for), and an empty band ends the page; at most 32768 bands a page.
- *StretchDIBits simulation.* A driver without StretchDIBits (or answering -1 on the first band) but with RC_BITBLT gets the DIB as
  monochrome BITMAP strips stretched to the destination (white when the weighted average is 128 or more) through its BitBlt, limited
  to the current band.
- *EMF playback.* EMR_SETTEXTALIGN (TA_TOP/BOTTOM/BASELINE, TA_LEFT/RIGHT/CENTER; TA_UPDATECP refused); the cell placed from the
  realized font's dfAscent/dfPixHeight and the measured extent; strings up to 8192 characters in pieces of 1024 that continue at the
  returned extent; UTF-16 text converted to Windows-1252 for the driver.

**Security.** Unchanged from c28 for the spooler path; the application-side PostScript render runs the same host in the application's
account and session (a child of the producer), reads the job's EMF and writes only the job's output file; the store generation is
revalidated as at every render. The brute functions only touch guest memory through the host's selector checks
(`w16_host_pointer`: LDT, window, probe) and bound every loop by the BITMAP and the arguments.

**Tests.** `tests/host/win16/test_prndrv.py`: the authored drivers TESTPRN.DRV and TESTBAND.DRV (`tests/host/win16/apps/testband.c`,
Open Watcom 1.9, MIT: a banding raster driver that keeps its band as a monochrome BITMAP and draws only with the brute functions) on the
production host with the libx86emu CPU: the page bitmap spooled band by band is checked pixel by pixel (a solid rectangle across two
bands, an outline, a hatch on an opaque background, a line, a polygon, an ellipse, GDI raster-font text at the top and at the baseline
compared with the .CFN glyphs, a DIB simulated with BitBlt); RC_BIGFONT and dmStrBlt give the same pixels; BANDINFO text and
graphics bands; the brute self-test (dmColorInfo, dmPixel, dmScanLR, dmEnumObj callbacks, dmRealizeObject sizes); QueryAbort
cancellation; no faces; ExtDeviceMode merge, prompt and cancel; DeviceCapabilities; GETTECHNOLOGY; TESTPRN with GDI's raster font.
`tests/host/test_print_w16render.py`: the DEVMODE file the spooler's render passes, the producer's PostScript render (RAW job), a
driver that is not PostScript (EMF kept and rendered by the spooler), a failed render (no job). `tests/host/printing_test.c`: native
text/picture/document EMF for a bound printer, record by record. `tests/host/win32/gdi32/printing_test.c`: EndDocPrinter's render
(RAW job) and the EMF kept for a driver that is not PostScript.

**Needs a QEMU boot (for the lead).** With a printer bound to a Win16 driver generation: (a) the Printers test page and a CiukNote/
WordPad (native) print reach the driver (host record `win16-print-driver-done`, the job's `render` file); (b) a PostScript-bound
printer: `printspool --render-postscript` started by the producer (klog spawn of `/System/printspool`), host record
`win16-print-driver-done` from the producer's child, the queued job without a `type` record; a non-PostScript driver gives
`win16-print-driver-not-postscript` then the spooler's `win16-print-driver-done`; (c) a Win32 program (WordPad 32) printing to the
PostScript-bound printer: CreateProcessA of the native `/System/printspool` from gdi32 succeeds (if it does not, the job stays EMF:
record which); (d) GDI fonts: `/system/fonts/CIUKIOS.CFN`, `NOTOSERF.CFN`, `INCONSOL.CFN` readable by the host process.

## Round c30 (2026-11-29): the PostScript answer cached, one hook call, Printer Setup, italic simulation, TrueType to printers

Lead decisions (c30): (1) the EMF fallback when the PostScript check cannot be answered is accepted; (2) the per-driver PostScript
answer is cached as Windows caches driver data, invalidated when the driver changes; (3) the producer-side check hook is called once
per native document. Then the Printer Setup dialog, italic simulation for GDI raster fonts and the TrueType path GDI gives drivers.

**Sources.**
- Windows 3.1 DDK, *Device Driver Adaptation Guide* (https://dos-help.soulsphere.org/ddag31qh.hlp/): ExtDeviceMode (DM_PROMPT,
  DM_COPY, DM_MODIFY, DM_UPDATE; IDOK/IDCANCEL), DeviceMode; TEXTXFORM ("the driver should check the bitwise difference between the
  txfAccelerator member and the dpText member to determine what abilities it should simulate. If the driver can not carry out the
  modifications, GDI is responsible"); GDIINFO dpText (TC_IA_ABLE 0x0400 "Can generate italic characters by skewing", TC_UA_ABLE
  0x0800, TC_SO_ABLE 0x1000, TC_RA_ABLE 0x2000) and dpCaps1 (TC_TT_ABLE 0x0002); printfonts (GDI supports TrueType for DT_RASPRINTER
  drivers that support raster fonts by generating "a raster font from the TrueType outlines"; the engine "fills a FONTINFO structure
  with information about the font as well as the bitmap data for the individual glyphs"); EngineEnumerateFont, EngineDeleteFont,
  EngineRealizeFont, EngineGetCharWidth, EngineSetFontContext, EngineGetGlyphBmp, BITMAPMETRICS; RealizeObject (OBJ_FONT: 0 when the
  device cannot realize the font; GDI then realizes it).
- Windows 95 DDK (https://techshelps.github.io/MSDN/WIN95DDK/): DEVMODE dmTTOption (DMTT_BITMAP 1 "Prints TrueType fonts as
  graphics", DMTT_DOWNLOAD 2, DMTT_SUBDEV 3, DMTT_DOWNLOAD_OUTLINE 4); drivers without ExtDeviceModePropSheet "have to support the
  Windows 3.x ExtDeviceMode DDI and the user will access the driver-controlled settings by pressing a button on one of the
  system-supplied property sheets"; DrvSetPrinterData INT_PD_DEFAULT_DEVMODE (the printer's default DEVMODE kept by the system).
- Windows 98 Resource Kit ch. 11 (`build/rskt/wrkc11_1.htm`, `wrkc11_4.htm`, read-only): Unidrv "supports downloading TrueType font
  outlines to HP PCL printers as bitmap soft fonts or as graphics"; the printer's Fonts tab ("Print TrueType as Graphics",
  "Download TrueType fonts as bitmap soft fonts").
- Microsoft Learn: TEXTMETRIC tmOverhang ("GDI ... italicizes a font by shearing the string ... For italic strings, the overhang is
  the amount the top of the font is sheared past the bottom of the font"); "Drawing Text from Different Fonts on the Same Line"
  ("the system draws two rows of pixels at the bottom of the character cell, moves the starting point one pixel to the right, draws
  the next two rows, and so on").
- Wine 10.0 (local `build/external/wine-10.0`, read only, nothing copied): `dlls/winspool.drv/info.c` (`set_reg_devmode(...,
  L"Default DevMode", ...)` in AddPrinterW/SetPrinterW), `dlls/gdi.exe16/printdrv.c` (INT_PD_DEFAULT_DEVMODE ↔ "Default DevMode"),
  `dlls/gdi.exe16/gdi.exe16.spec` (Engine* ordinals 300-305; 302 returns a long), `include/wine/wingdi16.h` (TEXTXFORM16, packed),
  `dlls/win32u/freetype.c` (fake italic of outline fonts: shear 1/4; bitmap fonts are not sheared there). Microsoft KB Q102966 names
  "Default DevMode" under `Control\Print\Printers\<name>` for Windows NT; no Microsoft source naming the Windows 9x value was found
  (owner material: a Windows 98 registry export decides).

**1. The PostScript answer (decision 2).** `apps/libprint/drvtech.h` (pure, shared by libprint and gdi32): `<user queue folder>/
pointprint.tech`, one line per answer "`<64 hex digest> <P|O> <model>`", the newest 64 kept. The key is the installed generation's
manifest digest plus the device name Enable receives: a changed driver is a new generation with a new digest and a rebinding changes
the binding's digest, so a stale answer is never found (the Windows rule "driver data is rebuilt when the driver changes" holds by
construction). The render mode (`printspool --render-postscript`) writes the answer it learned (0 → P, 3 → O) under the user side's
lock (a busy lock skips the write); `cp_submit_emf` and gdi32's EndDocPrinter read it and skip the host start for an "O". The cache
can only save a start: "O" queues EMF, which the spooler plays through the driver (the accepted fallback of decision 1); "P" still
starts the render, which asks GETTECHNOLOGY again; a damaged line is ignored and dropped by the next rewrite.

**2. One hook call (decision 3).** `render.c options()` asks `cp_bound_driver_host` for the printer; the EMF it produces goes through
the internal `cp_submit_emf_hooked`, which skips the second call (`bound_guard(..., hooked)`). A direct `cp_submit_emf` asks once.

**3. Printer Setup.**
- *Host mode* (`sdk/win16/host/main.c printer_setup`, `prndrv.c w16prn_load/w16prn_setup/w16prn_unload`):
  `/PRINTERSETUP "<stored DEVMODE or ->" "<new DEVMODE>" "<device>" "<port>"`. The driver is loaded on a service task without Enable
  (Windows calls ExtDeviceMode on the loaded driver, no DC), ExtDeviceMode(hWnd 0, hInstance, out, device, port, in, NULL,
  DM_COPY | DM_PROMPT [| DM_MODIFY]) shows the driver's own dialog through the Win16 USER bridge; a stored DEVMODE of another device
  or size is not offered (the driver's current settings are shown). IDOK: the new DEVMODE (dmDeviceName this device, dmSize +
  dmDriverExtra its length) is written, exit 0; IDCANCEL: exit 2; anything else exit 1 (host record `win16-printer-setup-*`). A
  Windows 3.0 driver without ExtDeviceMode gets DeviceMode(hWnd, hInstance, device, port) and keeps its settings itself (empty
  output). DM_UPDATE is not passed: the system keeps the result, as the Windows spooler keeps a printer's "Default DevMode".
- *Stored default DEVMODE* (`print.c cp_devmode_get/cp_devmode_set/cp_devmode_page`): a record "CDM1", length, printer name (64),
  DEVMODE (68..8192 bytes, dmSize + dmDriverExtra = length, dmSize >= 64), written with save_record under its side's lock, in the
  printer's side (`<config>/devmode<slot>`, or the user's folder for a connection). XP-class roles (owner): a user who cannot write
  the machine folder keeps the Setup result as his own preference (`<user folder>/devmode-m<slot>`, Windows XP
  `HKCU\Printers\DevModePerUser`), read before the machine default and invisible to other users; an administrator's Setup writes the
  machine default and drops his own earlier preference. Delete Printer (slot reset) removes the machine/connection record; a
  per-user record names its printer, so it never applies to another printer in the slot.
- *Spooler* (`w16render.c write_devmode`): the stored default of the bound model is the base of every job's DEVMODE, the job's
  orientation and paper (DMPAPER_LETTER/LEGAL/A4 or DMPAPER_USER with the size) over its public fields; its private part reaches
  ExtDeviceMode(DM_COPY | DM_MODIFY) before Enable unchanged. Another model's stored DEVMODE is not used; without a stored DEVMODE
  and without a page nothing is passed (the driver's defaults, as in c28).
- *Printers* (`w16render.c cp_setup_start/cp_setup_poll/cp_setup_abort`, `dialog.c`, `apps/printers/main.c`): Printer Properties
  shows **Set&up...** on the Details page beside the driver when the printer is bound to an installed Windows driver (the Windows 95
  DDK's "button on one of the system-supplied property sheets"; the exact Windows 98 tab and label are owner material). The button
  starts the driver from the revalidated generation (as printing does) with the stored DEVMODE; the Printers window polls the child
  without blocking (one hour bound, then it is killed), stores the result, and the open dialog takes the new orientation and paper
  (`cp_ui_driver_setup_done`); Cancel changes nothing; closing the window ends the dialog. Unbound printers have no button.

**4. Italic simulation.** GDI's raster faces (the CiukiOS .CFN faces) have no italic style. For an italic logical font GDI's
TEXTXFORM asks for TC_IA_ABLE, txfItalic 1, txfOverhang (height - 1) / 2 (the shear of the top of the cell past its bottom); the
FONTINFO keeps dfItalic 0. GDI's text functions (dmExtTextOut, dmStrBlt) shear a glyph row r of the cell by (height - 1 - r) / 2
pixels to the right, two rows per pixel from the bottom, as Microsoft describes; advances and extents are unchanged (the overhang is
per string). A driver whose dpText has TC_IA_ABLE may italicize itself from the same TEXTXFORM. Wine's freetype.c shears outline
fonts by 1/4 and does not shear bitmap fonts; the Microsoft rule above is used because it describes GDI's raster simulation.

**5. TrueType to printer drivers** (`sdk/win16/host/ttengine.c`).
- *Rasterizer:* CiukiOS's TrueType GDI (`sdk/win32/gdi32/font.c`: Arial, Times New Roman, Courier New → Liberation), resolved at run
  time through the host's native resolver (CreateCompatibleDC, CreateFontIndirectA with OUT_TT_ONLY_PRECIS, SelectObject,
  GetTextMetricsA, GetGlyphOutlineA GGO_BITMAP, DeleteObject, DeleteDC). win16host.exe keeps its import table
  (kernel32/user32/ntdll).
- *Print TrueType as graphics:* when the driver's RealizeObject answers 0, GDI realizes the logical font from the TrueType engine
  (`prndrv.c tt_font`) as a raster FONTINFO: Windows 3.x layout with RC_BIGFONT (82-byte header, 6-byte entries, ≤ 1 MiB, no glyph
  across a 64 KiB tile), else Windows 2.x within 64 KiB; characters 32-255; each glyph's GGO_BITMAP ink at its origin below the
  ascent, clipped to its raster cell (a raster font has no ABC widths). The driver draws it with dmExtTextOut/dmStrBlt like GDI's
  other raster fonts. When the engine cannot (no rasterizer, a 2.x font over 64 KiB) the .CFN faces serve as in c29.
- *Download as soft fonts:* GDI.300-305 for a driver that realizes TrueType itself: EngineRealizeFont (size in DX:AX, then the
  FONTINFO in the driver's block, which the driver may mark in dfType's high byte; the TEXTXFORM filled), EngineGetCharWidth,
  EngineSetFontContext (rotation in tenths of a degree, applied to the glyph queries), EngineGetGlyphBmp (FD_QUERY_CHARIMAGE: the
  DWORD-aligned monochrome bitmap, copied across 64 KiB tiles; FD_QUERY_BITMAPMETRICS: black box, origin of its upper-left corner in
  device coordinates with y downwards, advance, FIXED 16.16; 0 for a short buffer), EngineEnumerateFont (the three TrueType faces,
  LOGFONT/TEXTMETRIC in device units, RASTER_FONTTYPE as the DDAG states), EngineDeleteFont. Engine fonts are registered so GDI's
  text functions draw them too.
- *Outlines:* the engine interface has no outline query; drivers that download outlines (PSCRIPT Type 1/Type 42, Unidrv
  DMTT_DOWNLOAD_OUTLINE) read them with GetGlyphOutline/GetFontData on an application DC: not provided to drivers here (Remaining).
- *Open point:* the DDAG gives EngineGetGlyphBmp six arguments (20 bytes); Wine's spec has a seventh leading WORD. The DDAG is
  followed; an original driver's import settles it (owner material).

**Security.** The Setup host runs in the user's account and session like printing, on the revalidated generation; it reads the
stored DEVMODE copy and writes one temporary file in the user's queue folder, which the poller validates (device name, length,
dmSize + dmDriverExtra) before storing; nothing else is accepted. The PostScript cache cannot change output (only spares a start).
The TrueType engine writes only into blocks GDI or the driver owns, through `w16_host_pointer`, bounded by the FONTINFO limits and
a 64 KiB glyph image.

**Tests.** `tests/host/win16/test_prndrv.py` (TESTBAND.DRV gains the "Engine" device that realizes fonts through GDI.300-305 and an
EnumFace callback; the harness gains a stand-in gdi32 rasterizer behind the resolver): printer setup (OK over the stored DEVMODE,
another device's DEVMODE not offered, short buffer, Cancel, unload, the result as the next job's DEVMODE: `d=2`); italic shear pixel
by pixel and the TEXTXFORM (txfItalic, TC_IA_ABLE, overhang 7); TrueType as graphics in the 3.x and 2.x FONTINFO (same pixels, native
objects released); the engine report line (size 4352, widths, glyph image and metrics, short buffer, enumeration of all/one face),
engine-font text through dmExtTextOut, engine state released, fallback to the .CFN faces without a rasterizer.
`tests/host/test_print_w16render.py`: the cached "not PostScript" answer spares the render; the stored DEVMODE under the job's page
reaches the driver (private part kept; another model's not used); the Setup runner (OK stores, Cancel, failure, another model refused,
a Windows 3.0 driver, abort, an unbound printer). `tests/host/printing_test.c`: one hook call per native document; DEVMODE records
(validation, name, damage, size), drvtech.h (newest 64, damaged lines, per generation/model), cp_tech_get/put; Delete Printer removes
the DEVMODE. `print_connections_test.c`: a Standard user's per-user Setup result, another user does not see it, the administrator's
machine default. `tests/host/desktop/printers_test.c`: Set&up... on the Details page of a bound printer, start failure, a finished run
updating the Paper page, none for unbound printers. `tests/host/win32/gdi32/printing_test.c`: EndDocPrinter skips the render for a
cached "O", renders for "P".

**Needs a QEMU boot (for the lead).** (e) Printers → a bound printer → Properties → Details → Set&up...: klog spawn of the driver file
with `/PRINTERSETUP`, the driver's dialog on screen through the Win16 USER bridge, host record `win16-printer-setup-done`, a
`devmode<slot>` file in `/System/Printers` (administrator) or `devmode-m<slot>` in the user's spool folder (Standard user);
(f) a document to a non-PostScript bound printer twice: `pointprint.tech` written by the first `printspool --render-postscript`, no
second spawn; (g) the TrueType path: a document in Arial to a bound raster driver without device fonts: `GetGlyphOutlineA` reached
from win16host.exe (gdi32 loaded by the resolver), glyphs from Liberation Sans in the device output.

## Round c31 (2026-11-29): the Windows 98 SE media — the real NetWare keys, original drivers on the Win16 host, outline data

Sources: the owner's Windows 98 SE media (third_party/mswin98se/Win98SE.iso, CABs extracted by the lead to
`build/win98se/cabs` and INFs to `build/win98se/inf` of the main checkout; ignored, read-only, never copied into tracked files,
never committed or redistributed). Binaries were read in an ignored `build/` directory of this worktree and deleted afterwards. The
media is the **Italian** build despite the "English" label (PSCRIPT.DRV "versione 4.0", NWREDIR.VXD "Periferica virtuale NWREDIR",
Italian dialog strings): it can serve the Italian wording questions of c26/c30 (left to the lead). Wine 10.0
`dlls/gdi.exe16/gdi.exe16.spec`, `dlls/krnl386.exe16/krnl386.exe16.spec`, `dlls/user.exe16/user.exe16.spec`,
`dlls/gdi.exe16/printdrv.c` and `include/wine/wingdi16.h` were read (nothing copied).

### 1. The NetWare / NDS registry values (decision 1)

| Setting | Key (HKLM) | Value, type | Evidence |
| --- | --- | --- | --- |
| Preferred server | `System\CurrentControlSet\Services\NWNP32\NetworkProvider` | `AuthenticatingAgent`, REG_SZ | NETDI.DLL, NWNP32.DLL and NWREDIR.VXD strings (BASE4.CAB); c26's WINDOWS.ADM |
| Preferred tree | `System\CurrentControlSet\Services\VxD\NWREDIR` | `PreferredNDSTree`, REG_SZ | NDSCLI.INF lines 76-79 (`[NWREDIR4.ndi.reg.obsolete]`, location `System\CurrentControlSet\Services\Vxd\NWRedir`); NWREDIR.VXD strings |
| Workstation default context | same | `DefaultNameContext`, REG_SZ | NDSCLI.INF lines 71-74; NWREDIR.VXD strings |
| First network drive | same | `FirstNetworkDrive`, **REG_BINARY, 1 byte, A = 1** | NWREDIR.VXD (BASE4.CAB): the name sits in its parameter block (`ShellVersion`, `MaxConnections`, ... `FirstNetworkDrive`, `SearchMode`, ...); its init code calls VMM `_RegQueryValueEx` (service 0x10151) with `cbData = 1` into a byte, and the redirector decrements it to a drive index (0 = not set). NETDI.DLL maps NET.CFG's `First Network Drive` to the same name |
| Logon script processing | `Network\Logon` | `ProcessLoginScript`, 4-byte number (written REG_DWORD) | NWNP32.DLL (BASE4.CAB) opens HKEY_LOCAL_MACHINE `Network\Logon` and reads `ProcessLoginScript` with RegQueryValueExA, `cbData = 4`, type not checked (Windows 9x RegEntry::GetNumber: REG_DWORD or a 4-byte REG_BINARY), absent = 0; NDSCLI.INF lines 81-86 (`location "Network\Logon"`, int 0..1) |

No INF of the media names a value for First network drive or logon scripts (the msbatch names `FirstNetDrive` /
`ProcessLoginScript` of the Resource Kit appendix D are setup parameters). The c26 assumption (`FirstNetDrive` REG_SZ and
`ProcessLoginScript` under `VxD\NWREDIR`) is replaced; no published image carried it, so it is not read back. The readers accept a
4-byte REG_BINARY where a number is read (`cp_order_reader` kind 2), as Windows 9x does, and gain kind 3 (a REG_BINARY of an exact
length); the Control Panel's exchange writes REG_BINARY. The defaults stay the Resource Kit's (F:, scripts on).

### 2. Original Windows 98 printer drivers on the Win16 host (decisions 1 and 2)

**Qualification set.** From BASE4.CAB: PSCRIPT.DRV (with PSCRIPT.INI, APPLE380.SPD, HP4M_V4.SPD, FONTS.MFM, ICONLIB.DLL), the
Unidrv minidrivers HPPCL5MS.DRV (LaserJet 4, PCL 5e), HPPCL.DRV (LaserJet Plus, PCL 4), HPDSKJET.DRV (DeskJet Plus) with
UNIDRV.DLL, and DIBENG.DLL. `tests/host/win16/test_prndrv.py` `test_original_windows98_drivers` extracts them into
`build/host/win16/prndrv/original` (ignored), runs them and deletes the copy; it is skipped without the media.

**What the drivers needed from CiukiOS's Win16 GDI/KERNEL/USER** (each found by running them; ordinals and widths from Wine 10.0's
specs, checked against the drivers' own call sites):

- NE: up to 393 resources per module (HPPCL.DRV; 10 of 190 printer drivers on the media exceed 256): `NE_MAX_RESOURCES` 1024; the
  parser keeps raw ids in the resource records instead of two stack arrays, and the loader's per-module resource handles are
  allocated by the module's resource count (no fixed array per module slot).
- KERNEL.167 GetExpWinVer, KERNEL.354 GetAppCompatFlags (the task's WIN.INI [Compatibility] flags), KERNEL.230/231
  GlobalSmartPageLock/Unlock (DIBENG.DLL); USER.427 FindWindowEx (typed adapter; both drivers look for the "Windows 32-bit VxD
  Message Server" window, which does not exist here).
- GDI.281 DrvSetPrinterData / GDI.282 DrvGetPrinterData (`sdk/win16/host/prndata.c`): see 3.
- The TrueType engine of Windows 9x: GDI.305 EngineGetGlyphBmp takes **22 bytes** (a leading WORD, then the DDK's six arguments):
  every call site of UNIDRV.DLL (3) and PSCRIPT.DRV (4) pushes 22, so the c30 six-argument form was wrong (decision 1 of c30, settled;
  TESTBAND.DRV now calls the 9x form). The leading WORD is the hDC GDI gave the driver (567 in the run, `ORIGINAL hDC 567`).
  GDI.315 EngineRealizeFontExt (16 bytes: hDC, LOGFONT, TEXTXFORM, FONTINFO, a trailing WORD that was 0 in every call: EngineRealizeFont
  of the engine), GDI.316 EngineGetCharWidthStr (FONTINFO, string, count, widths: 14 bytes), GDI.317 EngineGetGlyphBmpExt (the 22 bytes
  of 305, DWORD answer). Wine only stubs 299 and 314-317; their shapes come from the call sites (`DEMAND` log of the run).
- RealizeObject answers in AX: PSCRIPT's size query left DX undefined (0x026E00DA for a 218-byte font); a physical object is one
  segment, so `prndrv.c` reads AX for the size and the result.
- The test host's stand-ins (not production code): KERNEL32/USER32/GDI32 functions the drivers reach through the adapters
  (profiles, directories, atoms, rectangles, stock objects), a read-only INT 21h file service over the media set with a bounded
  writable work directory (PSCRIPT builds its `.WPX` cache and `wpxindex.lst`/`ppdindex.lst` in C:\WINDOWS; UNIDRV writes its
  `HPPCL5MS.X06` font cache there), a fixed DOS date for `%%CreationDate`.

**Results** (the authored two-page EMF job of c28: Courier text, pens, brushes, rectangle, ellipse, polyline, a 1-bpp DIB; spool
captured; `ORIGINAL ...` lines of the run):

| Driver / device | Enable | Job | Output |
| --- | --- | --- | --- |
| PSCRIPT.DRV, Apple LaserWriter Plus | 2391x3233, GETTECHNOLOGY "PostScript" | committed, 2/2 pages, 19.7 KB, no fault | DSC PostScript 3.0, Courier as a device font (`%%IncludeFont: Courier`), `(Hello, Ciuki)S`, `rr`, `ellp`, the DIB as `image` hex rows, `%%Pages: 2`, `%%EOF` |
| PSCRIPT.DRV, HP LaserJet 4/4M PostScript | 4883x6391 | committed | `ESC%-12345X@PJL JOB ... ENTER LANGUAGE = POSTSCRIPT`, then PostScript |
| HPPCL5MS.DRV + UNIDRV.DLL + DIBENG.DLL, HP LaserJet 4 | 4800x6324 (600 dpi) | committed | PJL, `ESC E`, `ESC*t600R`, HP-GL/2 for the vectors, PCL device fonts for the text, delta-row raster for the DIB, two form feeds |
| HPPCL.DRV, HP LaserJet Plus | 2334x3167 | committed | PCL 4, 300 dpi, device fonts, raster |
| HPDSKJET.DRV, HP DeskJet Plus | 2400x3075 | committed | DeskJet PCL raster |

The c29 job DEVMODE merge works with the originals: a Windows 3.1 DEVMODE asking for A4 (as `w16render.c` writes it) gives
`%%BeginFeature: *PageSize A4` (PSCRIPT) and `ESC&l26A` (LaserJet 4). ExtDeviceMode returns the **Windows 95 DEVMODE** (dmSpecVersion
0x400, dmSize 148, dmDriverExtra 696 for PSCRIPT and 64 for Unidrv); the c30 Setup validation (name, dmSize + dmDriverExtra = length)
accepts it. Observed: ExtDeviceMode (DM_COPY) on the open DC makes UNIDRV refuse the next STARTDOC; production calls it before Enable
(job merge) or without Enable (Setup), so the test asks after the job.

**DIBENG.DLL.** UNIDRV.DLL loads `DIBENG.DLL` (Windows 9x's DIB engine, part of the OS, not of the printer driver set; it has 32-bit
code segments) at Enable and draws its bands through it (`DIB_*` ordinals, CreateDIBPDevice 300). Without it Enable fails
(`W16PRN_E_ENABLE`). The qualification loads the media's DIBENG.DLL with the host's explicit USE32 opt-in (`CIUKI_W16_USE32`, test
only); production does not change its load policy. Every Unidrv minidriver (90 of 190 printer drivers on the media import UNIDRV)
therefore needs a DIB engine on CiukiOS: a decision for the lead (report).

### 3. The printer data of Windows 9x drivers and the default DEVMODE name (decision 2)

Windows 98 SE's GDI.EXE contains `System\CurrentControlSet\Control\Print\Printers\`, `Default DevMode`, `Printer Driver` and
`\PrinterDriverData` (SPOOLSS.DLL the same three names); no setup INF names a DEVMODE value. So the 9x name of the stored default
DEVMODE is **`Default DevMode`** (REG_BINARY in the printer's key), the same as NT and Wine; the model is `Printer Driver` (Wine's
`Printer Model` is not in Windows 98's GDI.EXE). `prndata.c` is GDI's store for GDI.281/282 (Wine `printdrv.c` behaviour; integer
profiles INT_PD_DEFAULT_DEVMODE 1 and INT_PD_DEFAULT_MODEL 2; ERROR_MORE_DATA, ERROR_INVALID_PRINTER_NAME, a missing value
ERROR_FILE_NOT_FOUND; bounded: 64 values, 16 KiB each, 128 KiB in all, an 8 KiB DEVMODE). Both originals call it at Enable
(PSCRIPT: the model, the default DEVMODE, then sets it; Unidrv: the default DEVMODE, `Installed Memory`, and sets the DEVMODE).
Production: `win16host /PRINTDRIVER ... /DEFAULTDEVMODE "<file>"` (the printer's stored default, written by `w16render.c` beside the
job DEVMODE when it is this model's) and `/PRINTERSETUP` (the stored input) fill it. The PrinterDriverData values a driver sets live
for the run only; their persistence (a record per printer, with the DEVMODE's per-user rules) waits for the lead's decision.

### 4. Outline download (item 3)

What Windows 98 GDI gives drivers that download TrueType outlines is **GDI.311 GetFontData**: neither PSCRIPT.DRV nor UNIDRV.DLL
imports GetGlyphOutline; both import GetFontData (18-byte call sites: hDC, table, offset, buffer, count) and convert the TrueType
tables themselves (PSCRIPT reads the 12-byte offset table first). `ttengine.c` serves it: the DC's current logical font (found
through the printer DC GDI registered; else the engine font realized last) is selected into a gdi32 DC and gdi32's GetFontData
(sdk/win32/gdi32/font.c) answers; a buffer beyond one segment is filled tile by tile (__AHINCR). With the original PSCRIPT and a face
it cannot substitute ("Liberation Sans"), the text is downloaded as a **Type 3 bitmap font** (`Pscript_Win_Type3_Hdr`,
`%%DocumentSuppliedFonts: Liberation Sans`) at 20 px. At 808 px the engine's size answer is 182786 bytes but the FONTINFO fill
fails, and PSCRIPT falls back to its device font, so its outline path (where it would call GetFontData) is not reached in this
qualification: remaining (report).

### 5. Tests

- `tests/host/net/netware_config_test.c`, `tests/host/desktop/control_netware_test.c`: the new names, locations and types (one-byte
  drive number, `Network\Logon`), old location not read, string where a byte is expected refused.
- `tests/host/win16/prndrv_host_test.c` (`test_prndrv.py`): printer-data unit cases; TESTBAND.DRV calls the 9x EngineGetGlyphBmp,
  GetFontData (offset table, a table, its size, an absent table) and EngineGetCharWidthStr; `--original` mode and
  `test_original_windows98_drivers` (eight runs, markers above).
- `scripts/win16/ui.py --check` (the FindWindowEx, GlobalSmartPageLock/Unlock rows); `tests/host/win16` suites for the NE and loader
  changes.

**Needs a QEMU boot (for the lead).** (h) A bound PostScript printer with the original PSCRIPT.DRV installed by Point and Print from a
Windows 98 PRINTER$ share: the job reaches `printspool --render-postscript`, host record `win16-print-driver-done`, the RAW output
starts with `%!PS-Adobe-3.0`; the driver's `.WPX` files appear in the Windows directory the host's DOS service maps. (i) A Unidrv
printer: host record `win16-print-driver-failed` with Enable refused (no DIBENG.DLL), until the lead's decision.

## Round c32 (2026-11-29): DIBENG for Unidrv, driver settings kept per printer, Windows 98's engine fonts, setup dialogs

Lead decisions of round c32: (1) DIBENG.DLL "both": a CiukiOS-written DIB engine shipped with the OS, and the user's own copy
from their own Windows media when they install it; Microsoft's is never redistributed. (2) The drivers' private settings
(GDI.281) persist per printer with the c30 per-user rules. (3) The media is the Italian Windows 98 build: its strings settle the
pending Italian wording. (4) Settings requested while a job DC is open: recorded; production never does it. Then the font engine
for PSCRIPT's outline download at every size, and the Win16 USER functions the original drivers' setup dialogs need.

Sources added in this round (all read-only; nothing copied): the owner's Windows 98 SE media (`build/win98se/cabs`,
`build/win98se/inf` of the main checkout) — GDI.EXE (segment 5: export 302 at 0E0Ah, export 315 at 0C6Bh; segment 13: 305, 311,
317), PSCRIPT.DRV (segments 1, 6 and 11: the GDI.315 and GDI.317 call sites and the parser of the outline buffer), DIBENG.DLL
(export RETF widths and behaviour observed through `--dibcompare`), NETDI.DLL, NWNDS.DLL, SHELL32.DLL, NDSCLI.INF, NETCLI.INF
(Italian resources), all decoded with `objdump -m i8086` or read as resources in an ignored `build/` directory of this worktree,
deleted afterwards; Microsoft Windows 95 DDK, Display Drivers, "DIB Engine" reference
(https://techshelps.github.io/MSDN/WIN95DDK/HTML/, S2801-S288B; cited per entry in `sdk/win16/host/dibeng.c`); Microsoft KB
Q141207; Windows 3.1 DDK DDAG (https://dos-help.soulsphere.org/ddag31qh.hlp/: FONTINFO, EngineRealizeFont, EngineGetGlyphBmp,
RealizeObject, BitmapBits, StretchDIBits); Win32 SDK GetGlyphOutline GGO_NATIVE (TTPOLYGONHEADER, TTPOLYCURVE); the TrueType
reference (Apple/Microsoft: `cmap` format 4, `head`, `maxp`, `loca`, `glyf`, `hhea`); Wine 10.0
`dlls/user.exe16/user.exe16.spec` (95 GetDlgItemInt, 609 SetForegroundWindow, 827 MessageBoxIndirect; read through the
wine-mirror GitHub copy) and `dlls/gdi.exe16/gdi.exe16.spec` as in c31.

### 1. DIBENG: the builtin DIB engine and the user's own copy (decision 1)

- **Builtin module `DIBENG`** (`sdk/win16/host/dibeng.c`, `run.c` export table `DIB(...)`, `tasks.c` builtin list): the DIB_*
  DDI of the Windows 95 DDK at the ordinals and argument widths of Windows 98 SE's DIBENG.DLL (DIB_BitBlt 1 ... DIB_BitmapBits
  30, CreateDIBPDevice 300, DIB_RealizeObjectExt 400, DIB_DibBltExt 401, DIB_EnumObjExt 402). Surfaces: DIBENGINE at 1, 4, 8,
  16 (5-5-5, FIVE6FIVE), 24, 32 bpp (16:32 deBits, negative deDeltaScan for bottom-up) and monochrome PBITMAPs; cosmetic pens,
  solid, hatched, dithered and pattern brushes, scan lines, polylines, StretchBlt, DibToDevice, StretchDIBits, Pixel, ScanLR,
  ExtTextOut/StrBlt with GDI's raster fonts and (this round) engine fonts. Every UNIDRV.DLL band goes through it.
- **The user's own DIBENG.DLL**: Windows 98 loads DIBENG.DLL only from the system directory (MSBASE.INF Known16DLLs; SUBASE.INF
  `dibeng.drv=dibeng.dll` keeps it resident from boot). `GetModuleHandle("DIBENG")` (UNIDRV asks it before LoadLibrary) and
  `LoadLibrary("DIBENG")` load `<system>\DIBENG.DLL` when the user installed one, with its 32-bit segments admitted for that
  module only (`W16_LDR_ALLOW_USE32` for that load; the host's policy is otherwise unchanged); else the builtin engine answers.
  The qualification's former test-only `CIUKI_W16_USE32` is no longer used.
- **RealizeObject's lpTextXForm for brushes** (`prndrv.c realize`): for OBJ_BRUSH the DDK passes the brush origin POINT by
  value (DIB_RealizeObjectExt; Windows 3.1 RealizeObject), (0, 0) here; it was the TEXTXFORM pointer (UNIDRV read its selector
  as the origin and moved its HP-GL/2 fill anchor). The LBRUSH now carries lbHatch and the DC's background colour (lbBkColor,
  DIB_Brush dpxBgColor), and a hatched brush is realized again when the background colour changes; the EMF brush record's lbHatch
  ([MS-EMF] 2.2.12 LogBrushEx) reaches it.
- Evidence: the ignored-input qualification runs every Unidrv job (HP LaserJet 4 and A4, LaserJet Plus, DeskJet Plus, Epson FX-80
  and LQ-850, IBM Proprinter, Canon Bubble-Jet BJ-10e) twice, on Windows 98 SE's DIBENG.DLL from the system directory and on the
  builtin engine (`CIUKI_W16_BUILTIN_DIBENG` hides the file): the spooled bytes are identical. `--dibcompare` calls both engines
  with the same arguments: 653 cases, 0 differences, 61 recorded differences (the dash phase of styled polylines after their
  first joint on a monochrome PBITMAP; dithered non-black/white solid colours, which Windows 98's engine draws solid with
  R2_COPYPEN or with shifted pattern rows — UNIDRV gives the engine its own halftone brushes, so no Unidrv job draws them).

### 2. The drivers' settings per printer (decision 2)

`cp_prndata_get`/`cp_prndata_set` (`apps/libprint/print.[ch]`) keep the drivers' PrinterDriverData (what a Windows 9x driver
writes with DrvSetPrinterData, Windows 98's `Printers\<name>\PrinterDriverData`) with the rules of c30's default DEVMODE: the
printer's side (`prndata<slot>`), or, for a Standard user who may not change a machine printer, the user's own record
(`<user folder>/prndata-m<slot>`), read first; an administrator's write replaces their own per-user record. The record is "CPD1",
the length, the printer's name and the Win16 host's W16PD1 store (`sdk/win16/host/prndata.c`), at most `CP_PRNDATA_MAX`; removing
the printer removes it. The spooler gives the store to the host (`/PRINTERDATA "<file>"` for `/PRINTDRIVER` and
`/PRINTERSETUP`); the host writes what the driver changed to `<file>.new`, and a first default DEVMODE a driver set to
`<file>.ddm`; the spooler validates both (W16PD1 header and bound; a DEVMODE of this model) and stores them whatever became of
the job (Windows writes them when the driver sets them); a damaged record is not used (the driver starts without settings, as
with an absent key); a killed host's files are dropped.

### 3. The Italian wording from the media (decision 3)

| Item (round) | English | Italian before | Windows 98 SE Italian (resource) |
| --- | --- | --- | --- |
| Printer Details, c30 | Set&up... | I&mposta... | **&Imposta...** — SHELL32.DLL, "Dettagli" dialog (beside Aggiungi po&rta..., &Elimina porta..., &Nuovo driver..., Imp&osta spooler..., I&mposta porta...) |
| Client for NetWare, c26 | &Preferred server: | Server &preferito: | **&Server preferenziale:** — NETDI.DLL, "Generale" page |
| | First network &drive: | Prima &unità di rete: | **&Prima unità di rete:** — NETDI.DLL |
| | &Enable logon script processing | A&bilita l'elaborazione dello script di accesso | **&Abilita l'esecuzione degli script di accesso** — NETDI.DLL |
| Service for NDS, c26 | Service for NetWare Directory Services | Servizio per NetWare Directory Services | **Servizi per NetWare Directory Services** — NDSCLI.INF `NWREDIR4.DeviceDesc`; NWNP32.NW4 |
| | Preferred &tree: | &Albero preferito: | **&Struttura directory preferita:** — NWNDS.DLL, "Generale" page |
| | &Workstation default context: | Contesto &predefinito della workstation: | **Contesto predefinito della &workstation:** — NWNDS.DLL |
| | Client for NetWare Networks | Client per reti NetWare | unchanged: NETCLI.INF `NWREDIR.DeviceDesc` |
| Network, c26 | NetWare or compatible network | Rete NetWare o compatibile | not found in NWNP32.DLL/.NW4, NETDI.DLL, NWNDS.DLL or the INFs searched: kept |

The descriptive texts follow the names (the "server preferenziale"; "Servizi per NetWare Directory Services consente ...", the
media's own singular construction in NDSCLI.INF). `&Imposta...` and the Paper page's `&Inferiore:` share the catalogue context of
the Properties sheet but never show together (`config/l10n.json` `access_key_exclusive`, as Port/Portrait). The media can settle
Italian terminology generally: its resources are the Windows 98 SE Italian UI (dialogs in the 16-bit and 32-bit binaries, INF
`[Strings]`).

### 4. Settings requested on an open job DC (decision 4)

Recorded: Windows 98 SE's UNIDRV.DLL refuses the next STARTDOC after ExtDeviceMode runs on its open DC (observed in c31). The
spooler never does this: the host asks ExtDeviceMode before Enable for the job's DEVMODE merge, and Printer Setup runs in its own
host (`/PRINTERSETUP`); the qualification test asks it after the job.

### 5. Windows 98's engine fonts, and the outline query PSCRIPT uses (item: large glyphs)

c31 found PSCRIPT falling back to its device font at large sizes. The cause: Windows 98 SE's PSCRIPT.DRV allocates the size
EngineRealizeFontExt answers from **AX alone** (GlobalReAlloc of 51714 bytes for c30's answer of 182786 at 400 pixels), so the
engine's FONTINFO with every glyph bitmap overran the block. Windows 98 SE's GDI.EXE shows what an engine font is:

- **EngineRealizeFontExt (GDI.315, 0C6Bh)**: the leading WORD is the hDC (looked up first); a LOGFONT with neither a face nor a
  height is refused (0); a height of 0 becomes `MulDiv(12, dpLogPixelsY, 72)` — 12 points — and is **written back into the
  caller's LOGFONT**; with lpFont NULL the answer is the constant **0D3h (211 bytes)** whatever the size; the realization ORs
  dfType's low byte with **3** and answers flags (bit 0 always). The trailing WORD's bit 0 clears a font-mapping flag of the DC
  for the call. **EngineRealizeFont (GDI.302, 0E0Ah)** is the same body with GDI's own DC and flags 0, answering 0D3h on success.
- So an engine font holds no character table and no glyphs: drivers take widths from EngineGetCharWidth/EngineGetCharWidthStr and
  glyphs from EngineGetGlyphBmp. `sdk/win16/host/ttengine.c` now does the same: a 211-byte FONTINFO (the Windows 3.x header,
  dfType 3, the face after it), the widths kept in the engine's slot, glyphs rasterized on request; GDI's own text functions
  (brute.c dmExtTextOut/dmStrBlt, dibeng.c DIB_ExtTextOut) recognize the engine font and draw it through the engine. The device
  resolution fills dfPoints/dfVertRes/dfHorizRes. GDI's raster realization of TrueType for drivers without device fonts (c30) is
  unchanged.
- **FD_QUERY_OUTLINE (wQueryType 2)**: PSCRIPT's four GDI.317 call sites ask the outline (size with a NULL buffer, then the
  data), with the BITMAPMETRICS filled by the same call; its parser (segment 11) reads TTPOLYGONHEADER (cb, then pfxStart's
  integer parts at +0Ah/+0Eh) and TTPOLYCURVE records (wType 2 = TT_PRIM_QSPLINE) — GetGlyphOutline's GGO_NATIVE layout — and
  moves to pfxStart − pfxOrigin after `sbw pfxOrigin pfxCharInc`. CiukiOS's gdi32 rasterizes and does not give GGO_NATIVE, so the
  engine reads the outline from the font file through gdi32 GetFontData, as GDI's own TrueType engine reads its font: `cmap` format
  4 (3,1; a symbol font (3,0) at U+F000 + code; the ANSI code through Windows-1252), `head` (unitsPerEm, indexToLocFormat),
  `maxp`, `loca`, `glyf` (simple and composite glyphs, 2.14 scales, depth 4), unhinted, scaled to the realized pixels per em
  (cell height less internal leading) in FIXED 16.16, rounded half up; contours from their first on-curve point (an all-off-curve
  contour from the midpoint of its first two points), TT_PRIM_LINE runs and TT_PRIM_QSPLINE runs ending on the next on-curve
  point, back to the start. Metrics: pfxOrigin (0, 0), pfxCharInc GDI's advance, sizlExtent the outline's box. Bounded: 2048
  points, 256 contours, 64 KiB tables, 256 KiB output; a malformed table answers GDI_ERROR; a short buffer GDI_ERROR.
- Result with the original PSCRIPT.DRV on the ignored-input fixture: at 20 pixels a Type 3 bitmap font as before; at 400 and
  1000 pixels PSCRIPT now downloads Liberation Sans as a **Type 1 font** from these outlines (`Pscript_Win_Type1_Hdr`,
  `%%DocumentSuppliedFonts: Liberation Sans`, charstrings matching the glyphs, e.g. 'H' advance 36 and height 34 at the 12-point
  realization). **Open**: PSCRIPT's em-scale argument of `Type1Hdr` is 0 (`32 255 0 0 /MSTT31c000 Type1Hdr`), then its C runtime
  raises a floating-point error (PostQuitMessage(0FFh), twice) and the text's advance correction is garbage (`-5319.333 0 (Hello,
  Ciuki)A`). The value comes from data only Windows' GDI supplies: candidates are GDI-private fields of the 211-byte engine
  FONTINFO (GDI.EXE tests its offset 4Ch against 100h and byte 33h to form the realization's answer bits) — not identified this
  round. Changing the answer bits (3, 83h), pfxOrigin, the advance source or the resolution fields did not change it. The fixture's
  stand-in rasterizer (fixed 6-7 pixel advances) is not the cause tested; a run on CiukiOS's real gdi32 is the next evidence.
- Page 2 of the qualification job selects a stock font whose LOGFONT has neither face nor height; GDI.EXE refuses that LOGFONT
  in the engine, so PSCRIPT now prints "Woof" with its Courier device font and an `ashow` correction, where c31's engine
  realized it (the qualification marker follows).

### 6. Win16 USER for the original drivers' setup dialogs

The drivers' setup dialogs are ordinary Win16 dialogs (PSCRIPT.DRV, UNIDRV.DLL and the minidrivers import only KERNEL, GDI and
USER; no 16-bit COMMCTRL property sheet). Of the USER ordinals they import, the Win16 subsystem lacked three, now typed adapters
(`sdk/win16/ui/exports.json`, `special.c`): **USER.95 GetDlgItemInt** (PSCRIPT, UNIDRV; a BOOL16 out-pointer, 16-bit int/UINT
ranges, 0 and FALSE otherwise), **USER.609 SetForegroundWindow** (UNIDRV), **USER.827 MessageBoxIndirect** (HPPCL5MS.DRV;
MSGBOXPARAMS16 of 36 bytes, string text and caption, the owner, dwStyle without MB_USERICON; a resource-id text or a short
cbSize answers 0). With them every USER import of the four drivers resolves. Running a driver's dialog needs the real USER32 and a
window station, which the `--original` fixture does not have: the Printers "Setup" of an original driver is a QEMU item.

### 7. Tests

- `tests/host/win16/test_prndrv.py::test_win16_printer_driver` (authored): the DIBENG unit cases and the user's own DIBENG.DLL
  (c32 markers), the engine font (`PASS c32 engine font`: 211 bytes, dfType 3, no bits, 12 points written back, an empty LOGFONT
  refused, GDI's widths, EngineRealizeFont's 0D3h), and FD_QUERY_OUTLINE of 'H', 'o', 'e', 'Ä', 'é', '%', the space and the Euro
  sign of Liberation Sans at 100 pixels per em, each compared with an independent Python reading of the same file
  (`TrueTypeOracle`), a short buffer refused; the c30 engine report now expects `E size 211` and dfType 8003h.
- `test_original_windows98_drivers` (ignored input): as in section 1, plus `--dibcompare`.
- `tests/host/print_connections_test.c` and `test_print_w16render.py`: PrinterDriverData per printer and per user, the host's
  `/PRINTERDATA` round trip, a first default DEVMODE kept only where none is, a damaged record not used.
- `tests/host/win16/ui_production_test.c` (`test_ui`): USER.95/609/827 on the production USER32 model.

## Round c33 (2026-11-29): the em square of the engine font, Windows 98's stock LOGFONTs, MessageBoxIndirect completed

Lead decisions of c33: (1) PSCRIPT at large sizes: continue reading the media's GDI.EXE for the engine-font header fields PSCRIPT
uses for its em scale (cite offsets); the lead adds the QEMU run on the real gdi32; (2) stock fonts get their real Windows
LOGFONTs; (3) MessageBoxIndirect complete (resource-ID text, custom icons) as Windows does. Sources: the owner's Windows 98 SE media
(Italian build; `build/win98se/cabs` of the main checkout, read only; GDI.EXE, PSCRIPT.DRV, VGASYS.FON, VGAFIX.FON extracted to
this worktree's ignored `build/pp33orig` and deleted at the end of the round), decoded with `objdump -b binary -m i8086` and a
scratchpad NE relocation walker (deleted); Wine 10.0 `dlls/user32/msgbox.c`, `dlls/user.exe16/window.c` and
`include/wine/winuser16.h` (https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/..., read only: msgbox.c is already
LGPL-2.1-or-later in CiukiOS; nothing copied verbatim); Microsoft's MessageBoxIndirect and MSGBOXPARAMS documentation; the TrueType
reference ('head', 'post', 'OS/2').

### 1. Where PSCRIPT's em scale comes from (decision 1)

- **PSCRIPT.DRV**: the Type 1 header is `wsprintf("%d %d %ld %d /%s Type1Hdr", ...)`, the format at offset 1DF9h of its data
  segment (segment 36), pushed in segment 11 at 38A1h-38C1h. The arguments are the first and last character, the `%ld` from the
  word at +4 of PSCRIPT's download record, a constant 0 and the font name at record +6Bh. The record is PSCRIPT's own block after
  the realized font (its dfBitsOffset); PSCRIPT fills it in segment 6, function 1410h: after EngineRealizeFontExt it copies the
  engine FONTINFO (segment 4 call at 15A9h), sets dfBitsOffset to the engine's size (15CAh) and stores **FONTINFO word 3Eh at
  record +4** (15EEh-15F5h). The `Type1Hdr` procedure then makes the FontMatrix `[1 em div 0 0 1 em div 0 0]`, so an em of 0 is
  PSCRIPT's division by zero (c32's floating-point exit and its `-5319.333` advance correction).
- **GDI.EXE, what 3Eh is**: GDI.315's realization body (segment 5: the mapper at 0909h, the writer at 0476h, the header part at
  02F4h) zeroes 0ABh bytes and fills them; at 06F1h it stores at 3Eh the word at offset 24h of the 9Ah-byte font record it reads
  through its 32-bit thunk (segment 43, thunk 7Ch). GDI.308 GetOutlineTextMetrics (segment 13, 08D6h) reads the same record and
  scales each font-unit metric as `MulDiv(value, FONTINFO[4Eh], FONTINFO[3Eh])` (09B1h-09BFh, the scaler at 0ADAh); 4Eh is the em
  height in pixels (070Eh), so **3Eh is the em square in font design units**, the TrueType `head.unitsPerEm` (otmEMSquare).
- **The other private fields** GDI.EXE writes (0476h-0774h), all now in CiukiOS's engine FONTINFO (`sdk/win16/host/ttengine.c`
  `engine_private`): 34h the underline's offset from the cell top (dfAscent − the scaled position), 36h its thickness (at least 1),
  38h/3Ah the strikeout's offset and thickness (the record's two pairs follow `post.underlinePosition/underlineThickness` and
  `OS/2.yStrikeoutSize/yStrikeoutPosition`, by their order and GDI's fallbacks), 3Eh the em square, 48h/4Ah lfEscapement and
  lfOrientation mod 3600, 4Ch the horizontal scale 100h (GDI.315 answers bit 1 when it is not 100h), 4Eh the em height. dfPoints
  is truncated, `48h * em / dpLogPixelsY` (030Eh-0319h). dfFace is the relative offset 83h (0650h-0656h; GDI.315 adds it to the
  block's address at 0D95h), followed after its NUL by the realized font's face name (0DA4h-0DB9h), at most 28h bytes each: the
  copy a driver makes stays valid. 3Ch (GDI's font-file index), 40h-47h (two values of GDI's DC), 50h-5Bh and the flags at 5Ch/75h
  are GDI-private and stay 0. The units are read from the font file through gdi32 GetFontData, as the outline query does; a font
  without TrueType tables has em square 0 and the minimum underline/strikeout values.
- **Result** (ignored-input qualification, original PSCRIPT.DRV, Liberation Sans at 400 pixels): `32 255 2048 0 /MSTT31c000
  Type1Hdr`, no C-runtime exit, advance correction `-2.597 0 (Hello, Ciuki)A`; at 1000 pixels the same em and `-6.493`. The
  correction is small but not 0 because the fixture's stand-in rasterizer reports fixed 6-7 pixel advances: the size and the
  advances on CiukiOS's real gdi32 are the lead's QEMU item.
- **Not adopted (decision needed)**: GDI.EXE also sets dfType bit 20h on every engine font (02F4h writes 20h before GDI.315 ORs 3)
  and overwrites the dfFirstChar/dfLastChar word with the font's glyph count (07EDh). PSCRIPT treats a 20h font as a glyph-index
  font: it downloads 256-glyph blocks named by glyph index (segment 11 at 3807h: first 0, last `(count - 1) & FFh` within the
  block), takes widths through GDI.299 (segment 6 at 03BBh, instead of GDI.303), and GDI.317 translates a character code to a
  glyph index through GDI's charset table unless FONTINFO byte 33h bit 2 says the caller already passes glyph indices (GDI.EXE
  segment 13, 0054h-009Dh; bit 2 comes from a DC flag that GDI.315's trailing flags word clears, PSCRIPT passing 1 when its font
  lacks 20h). CiukiOS keeps the character-code engine font (no 20h), which PSCRIPT also supports (its Windows 3.1 path); the
  glyph-index model would need GDI.299, glyph-index outline/bitmap queries and the charset table. Recorded as a decision for the
  lead.

### 2. The stock fonts' LOGFONTs (decision 2)

Windows 98 SE's GDI.EXE creates the stock fonts at boot; GetStockObject(i) answers GDI's slot 42Ch + 2i (segment 1,
025Ah-026Fh). From segment 11 (2B91h-2C8Eh, 2DD3h-2EA9h) and the system font files (`w16prn_stock_font`, `sdk/win16/host/prndrv.c`):

| Index | Object | LOGFONT (height, width, weight, charset, out/clip precision, quality, pitch and family, face) | Source |
| --- | --- | --- | --- |
| 10 | OEM_FIXED_FONT | 12, 8, 0, OEM_CHARSET, 0/2, 2, FIXED_PITCH, "Terminal" | segment 11 LOGFONT at 26AAh |
| 11 | ANSI_FIXED_FONT | 12, 9, 0, default charset, 0/2, 2, FIXED_PITCH, "Courier" | 26C5h (charset from GDI's default, 2BB1h) |
| 12 | ANSI_VAR_FONT | 12, 9, 0, default charset, 0/2, 2, VARIABLE_PITCH, "MS Sans Serif" | 26DFh |
| 13 | SYSTEM_FONT | 16, 7, 700, ANSI, 1/2, 2, VARIABLE_PITCH \| FF_SWISS, "System" | 1DB8h from VGASYS.FON's header |
| 14 | DEVICE_DEFAULT_FONT | 0, 0, 0, default charset, 0/0, 0, FIXED_PITCH, "Courier New" | LOGFONT at 268Ch (2C17h-2C3Bh) |
| 16 | SYSTEM_FIXED_FONT | 15, 8, 400, ANSI, 1/2, 2, FIXED_PITCH \| FF_MODERN, "Fixedsys" | 1DB8h from VGAFIX.FON's header |
| 17 | DEFAULT_GUI_FONT | −11, 0, 400, default charset, 0/0, 0, 0, "MS Sans Serif" | strings 200-204 ("8", "400", "0", "0", "MS Sans Serif"), height −(8·96+36)/72 |

The system font files are those FONTS.INF installs for 96 dpi (`HKLM,%KEY_FontSize%\96\System,vgasys.fon,,fonts.fon` and
`vgafix.fon,,fixedfon.fon`, lines 793-794); 1DB8h builds the LOGFONT from the file's dfPixHeight, dfAvgWidth, dfWeight, dfItalic,
dfUnderline, dfStrikeOut, dfCharSet, out precision 1 (3 for a vector font), clip 2, quality 2, and VARIABLE_PITCH when
dfPitchAndFamily bit 0 is set (else FIXED_PITCH) with the family bits. The default charset is ANSI_CHARSET on the Western builds.
The EMF playback selects these LOGFONTs for stock-object records and for each page's default font (SYSTEM_FONT), heights and
widths scaled to the driver's resolution like every other coordinate of the page; `struct w16prn_font` gains the out/clip
precision and quality (also taken from EMR_EXTCREATEFONTINDIRECTW). Effect on the qualification: page 2's OEM_FIXED_FONT reaches
the authored driver as `12 Terminal`, and the original PSCRIPT.DRV realizes it through GDI's engine and downloads it as a Type 3
font (`%%DocumentSuppliedFonts: Terminal`, `(Woof)S`), where c32's empty LOGFONT was refused and printed with device Courier.
Windows 98's mapper always picks a TrueType font for an engine request (the mapper loop of 0909h has no refusal besides "no
TrueType font at all"), so a Terminal request realized through the engine is Windows 98 behaviour; the face string GDI.EXE writes
first is the requested name only when it names the realized font (0D91h), which the CiukiOS engine approximates with the
requested face followed by gdi32's GetTextFace (CiukiOS maps faces through aliases, e.g. Arial to Liberation Sans).
Not changed (decision needed): CiukiOS's gdi32 stock table (`sdk/win32/gdi32/font.c` `stock_specs`) differs from Windows 98 for
ANSI_FIXED_FONT and ANSI_VAR_FONT (height 13 with width 0 instead of 12x9), DEVICE_DEFAULT_FONT (System instead of Courier New) and
the width/precision fields; aligning it changes every Win32 program's stock fonts and pinned frames.

### 3. MessageBoxIndirect completed (decision 3)

- **USER32** (`sdk/win32/user32/msgbox.c`, MessageBoxIndirectA/W moved there from `wide.c`): lpszText/lpszCaption may be
  MAKEINTRESOURCE ids of hInstance's string table (LoadStringA/W; as Wine's MSGBOX_OnInit, a caption id that does not load gives the
  default caption "Error", a text id the empty text); MB_USERICON (80h) shows LoadIcon(hInstance, lpszIcon) in the box's icon place
  (STM_SETICON at WM_INITDIALOG; one that does not load leaves no icon, as Windows lays the box out); dwContextHelpId becomes the
  box's context help id and the dwContextId of its help events; lpfnMsgBoxCallback receives the HELPINFO of the Help button (and of
  F1 in an MB_HELP box) instead of the owner's WM_HELP; dwLanguageId selects the buttons' language as before. Strings from a string
  table are taken up to 1023 characters.
- **Win16 USER.827** (`sdk/win16/ui/special.c`): string-table ids from the Win16 module hInstance (LoadString16 into 256-byte
  buffers, as Wine 10.0's MessageBoxIndirect16); MB_USERICON from the Win16 module (LoadIcon16: `w16ui_module_image32`, the
  group/image path of `images.c`, now shared), which Wine 10.0 drops ("user icon not supported"). USER32 loads a user icon only
  from a Win32 module, so the adapter asks USER32's box with IDI_APPLICATION in that place and a WH_CBT hook of the calling thread,
  installed for the call (newest hooks run first), puts the module's icon in the place when the box takes the focus
  (HCBT_SETFOCUS/HCBT_ACTIVATE, STM_SETICON); the native icon is destroyed after the box. A module without that icon: no icon. The
  help id and the language reach USER32. **Not done**: a Win16 lpfnMsgBoxCallback (a 16-bit procedure taking a HELPINFO16) is
  not called; the owner receives WM_HELP, as for a NULL callback (Wine 10.0 passes the 16-bit pointer to USER32 unconverted).

### 4. Tests

- `tests/host/win16/test_prndrv.py`: `ENGINEINFO` (34h-3Ah, 3Eh, 4Ch, 4Eh of Liberation Sans at 100 pixels per em) checked against
  an independent Python reading of 'head', 'post' and 'OS/2' with Windows MulDiv rounding; the authored engine font's dfFace 83h
  and the face pair, scale 100h, em height; `PASS c33 stock fonts` (each LOGFONT of the table, index 9/15/18 refused); the authored
  driver's page 2 now `T 5 7 12 Terminal 0 "Woof"`; the c30 engine report's DWORD at 34h is GDI's underline pair (65545).
  Ignored input (owner's media): a 400-pixel Liberation Sans case asserting `\n32 255 2048 0 /MSTT31c000 Type1Hdr\r\n`, the Type 1
  header, the supplied font and an advance correction below 100 device units; no `PostQuitMessage` in any original-driver log;
  case 0 now expects `(Woof)S` and `%%DocumentSuppliedFonts: Terminal`.
- `tests/host/win32/user32/msgboxindirect_test.inc` (in `test_user32`, the production USER32 model; the box runs modally and a
  CBT hook presses Enter as fx-instfocus does): string-table text and caption, missing ids, MB_USERICON by id and by name, a
  missing icon, the Help button's HELPINFO to the callback or the owner with the context id, the W form, a wrong cbSize.
- `tests/host/win16/ui_production_test.c` (`test_ui`): USER.827 with strings, string-table ids of a Win16 module (a fake NE
  resource manager), the help id and language, MB_USERICON running the production box (the module's icon replaces the placeholder
  under the adapter's hook), a module without the icon, a short cbSize.

## Round c34 (2026-11-29): Windows 98's glyph-index engine fonts, gdi32's stock fonts, the Win16 help callback, F1 in a message box

Lead decisions of c34: (1) adopt Windows 98's glyph-index engine fonts (dfType 20h with the GDI.299 widths) as its GDI does;
(2) align CiukiOS gdi32's stock-font table with Windows 98's, re-pinning only the frames the change alters (list them);
(3) implement the Win16 help callback (a new procedure-thunk kind, a 16-bit test); (4) F1 in a message box without MB_HELP sends
WM_HELP as Windows does. Sources: the owner's Windows 98 SE media (`build/win98se/cabs` of the main checkout, read only; GDI.EXE,
PSCRIPT.DRV, UNIDRV.DLL extracted to this worktree's ignored `build/pp34orig` and deleted at the end of the round), decoded with
`objdump -b binary -m i8086` and a scratchpad NE walker (segments, relocations, entries, resources); Wine 10.0
(https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/, read only): `include/wingdi.h` (the dpCaps1 bits: C1_GLYPH_INDEX
0100h, C1_DIBENGINE 0010h), `dlls/user32/msgbox.c` (MSGBOX_DlgProc's WM_HELP), `dlls/user.exe16/window.c` (MessageBoxIndirect16);
Microsoft's MessageBox (MB_HELP: "When the user clicks the Help button or presses F1, the system sends a WM_HELP message to the
owner"), MSGBOXPARAMS, MSGBOXCALLBACK and HELPINFO documentation; the Windows 95 SDK's 16-bit HELPINFO (WINVER 0x0400).

### 1. The glyph-index engine font (decision 1)

What Windows 98 SE's GDI.EXE does (segment:offset in GDI.EXE):

- **Realization** (segment 5: header writer 02F4h, body 0476h-0909h): every engine font is a glyph-index font. dfType is written
  20h (030Bh) and GDI.315 ORs 3 (0D4Eh); the word at 1Dh (dfFirstChar/dfLastChar) is the font's glyph count (07EDh; a count
  above 400h sets bit 0 of the word at 75h, GDI's lazy width cache); the word at 1Fh (dfDefaultChar/dfBreakChar) is the glyph of
  the break character (07E2h-07E9h: the charset range's first character plus its break offset through GDI's character-to-glyph
  table); the dword at 52h is the charset's character range (03CFh: a 10-byte table keyed by charset, filled from GDI.EXE's
  RT_RCDATA resource of the charset, whose default answer is 0100FF1Fh — first 1Fh, last FFh, default +0, break +1; GDI.EXE has
  such tables only for charsets 161, 162, 177, 178, 186, 204 and 238, so ANSI, symbol and OEM fonts use the default).
- **Byte 33h bit 2, "the driver takes glyph indices"** (04F7h-0505h): set when the device's GDIINFO dpCaps1 (offset 5Eh of the
  GDIINFO GDI keeps for the DC) has C1_GLYPH_INDEX (0100h), or for GDI's own realizations without a FONTINFO buffer. GDI.315's
  trailing flags word bit 0 clears that capability bit of the DC for the call (0D04h-0D0Eh, restored at 0DFCh); GDI.302 passes 0.
- **The two forms** (segment 1: 3A33h, called by GDI.315 at 0DF0h before it returns; 3A86h, called on entry by GDI.303/316/314):
  a font without bit 2 is handed to the driver in its character form — 20h cleared and the dwords at 1Dh and 52h swapped, so the
  driver sees dfType 3 and the range 1Fh-FFh, the glyph count and break glyph at 52h/54h — and GDI's engine functions turn it
  back for their duration. So a driver sees either the **glyph form** (dfType 23h, glyph count, break glyph, the range at 52h,
  33h bit 2) or the **character form** (dfType 03h, range 1Fh-FFh, count and break glyph at 52h).
- **GDI.299 EngineGetCharWidthEx = GDI.303 EngineGetCharWidth** (one entry point, segment 5 102Eh): in the glyph form first..last
  are glyph indices, the widths below the glyph count and then glyph 0's advance (106Eh-1103h); in the character form character
  codes, mapped through GDI's table (the call at 108Ch). Windows 98 SE's PSCRIPT.DRV calls 299 when its font has 20h (segment 6
  03BBh-03CFh), 303 otherwise.
- **GDI.316 EngineGetCharWidthStr** (111Ah): the character form's string is mapped to glyph WORDs first (segment 38 0F5Dh); the
  glyph form's string is glyph WORDs (the loop at 11C4h reads words).
- **GDI.305/317** (segment 13 0054h): without bit 2 the code goes through the table (0084h-009Dh); with it the code is a glyph.
- **GDI's text output to the driver** (segment 5 1C0Dh-1CB4h): on a C1_GLYPH_INDEX device, for a realized engine font (the
  realized font's flag 40h, set at segment 1 35B1h when the FONTINFO's dfType has 3) with 20h and bit 2, the string is converted
  by the TrueType engine (segment 43 thunk) and the call returns DX = 10h, ETO_GLYPH_INDEX: the driver's ExtTextOut receives glyph
  indices with that option.

What the original drivers advertise (the host's new `ORIGINAL dpCaps1` line): PSCRIPT.DRV 144h (C1_GLYPH_INDEX among them); every
UNIDRV minidriver 108h or 10Ah on Windows 98's DIBENG.DLL — UNIDRV passes on the C1_GLYPH_INDEX of the DIB engine's GDIINFO, whose
DIB_Enable answers dpCaps1 110h (C1_GLYPH_INDEX | C1_DIBENGINE) and dpDCManage 4 (the `--dibcompare` "Enable real" line). So on
Windows 98 both get glyph-form engine fonts.

CiukiOS (`sdk/win16/host/ttengine.c`):

- `engine_font` writes the form: the glyph count from 'maxp', the break glyph through the font's 'cmap' (the outline reader's
  lookup, split into `cmap_load`/`cmap_lookup` for batches), the range 0100FF1Fh, bit 2 when `engine_realize`'s device
  (`device_caps1`: the printer DC's GDIINFO) has C1_GLYPH_INDEX and GDI.315's flags lack bit 0 (GDI.302: flags 0). A font without
  'maxp' stays in the character form. The character form now uses GDI.EXE's range (first 1Fh, default 1Fh) instead of 20h-FFh
  and '?'; the default character's advance is kept (`default_width`). GDI's other byte-33h bits stay 0 (GDI-private).
- GDI.299 is routed with 303 (`brute.c`; `run.c` exports `EngineGetCharWidthEx`, 12 argument bytes as 303); in the glyph form
  `glyph_widths` answers glyph indices (GetGlyphOutline GGO_GLYPH_INDEX) with glyph 0's advance past the count; GDI.316 reads
  glyph WORDs; GDI.305/317 rasterize a glyph (GGO_BITMAP | GGO_GLYPH_INDEX) and give its outline without the 'cmap' lookup.
- `prndrv.c text_out`: a C1_GLYPH_INDEX driver whose realized font is in the glyph form (`glyph_form`: dfType 23h, 33h bit 2)
  receives the string as glyph WORDs (`w16_tt_text_glyphs`, ANSI codes through Windows-1252 into 'cmap', symbol fonts at U+F000)
  with ETO_GLYPH_INDEX; the count is unchanged.
- GDI's own text functions (`brute.c` dmStrBlt/dmExtTextOut and `dibeng.c` DIB_ExtTextOut) recognize the glyph form as an engine
  font and draw an ETO_GLYPH_INDEX string of an engine font as glyph WORDs (`w16_tt_glyph_width`, `w16_tt_glyph_columns`).
- The builtin DIB engine's DIB_Enable answers dpCaps1 0110h as Windows 98's DIBENG.DLL does (the other GDIINFO differences the
  comparison prints, e.g. dpHorzSize and dpRaster bit 15, are unchanged and do not reach UNIDRV's GDIINFO).

Result with the original drivers (ignored input, Liberation Sans through the fixture's GetFontData): PSCRIPT.DRV downloads 256-glyph
blocks — `0 255 2048 0 /MSTT31c000 0 Type1Hdr` at 400 pixels, `/MSTT31c000 0 ... GreNewFont` (Type 3) at 20 pixels, glyph names
`G00`-`Gff` (its FE procedure), `(MSTT31c000 0) cvn mF` — and shows the glyph indices of the text: "Hello, Ciuki" is
`(+HOOR\017\003&LXNL)A` (H = glyph 43, e = 72, l = 79, ...), the form Windows 98 prints. HPPCL5MS.DRV (UNIDRV) reads the font file
on a screen DC (GetDC(NULL), CreateFontIndirect, SelectObject, GetFontData: UNIDRV segment 16 1550h) and downloads a PCL 5
TrueType soft font (`ESC )s14308W` naming Liberation Sans, glyphs `ESC (s...W`), the same bytes on Windows 98's DIBENG.DLL and on
the builtin engine. The fixture's `--original` mode gained USER32 GetDC/ReleaseDC stand-ins for that path (balanced at the end of
each job). Not modelled: GDI's lazy width cache for fonts above 1024 glyphs (no observable difference) and the code-page tables of
the non-Western charsets (CiukiOS maps ANSI codes through Windows-1252 as its gdi32 does).

### 2. gdi32's stock fonts (decision 2)

`sdk/win32/gdi32/font.c` `stock_specs` now holds the round-c33 table of Windows 98 SE's stock LOGFONTs (section 2 of round c33):
OEM_FIXED 12x8 Terminal, ANSI_FIXED 12x9 Courier, ANSI_VAR 12x9 MS Sans Serif (weight 0, clip 2, quality 2, FIXED/VARIABLE_PITCH
without a family), SYSTEM 16x7 System 700 (out 1, clip 2, quality 2, 22h), DEVICE_DEFAULT FIXED_PITCH Courier New (every other field
0), SYSTEM_FIXED 15x8 Fixedsys 400 (out 1, clip 2, quality 2, 31h), DEFAULT_GUI −11 MS Sans Serif 400 (pitch 0); `gdi_font_stock`
now also sets lfWidth, lfOutPrecision, lfClipPrecision and lfQuality. The realization ignores lfWidth and treats weight 0 as
FW_NORMAL; the faces are the same aliases, so SYSTEM_FONT and DEFAULT_GUI_FONT render as before; ANSI_FIXED/ANSI_VAR are one pixel
smaller and DEVICE_DEFAULT_FONT is Courier New (Liberation Mono) at the default 16-pixel em.

**Frames re-pinned: none.** The gdi32 suite (instpaint, wineblt, w32r4, copyrows, the dialog fonts of `fonts.inc`) and the
production USER32 suite pass unchanged. One output changed: the WMF→EMF clipboard conversion (`SetWinMetaFileBits`) records the
stock SYSTEM_FONT that a RestoreDC selects again as an EMR_EXTCREATEFONTINDIRECTW whose lfWidth is now 7, and the desktop's native
metafile preview (`apps/libdeskui/metafile.c`) refused any font record with a width (`metaview_test.h`: native playback error
−95 in three USER32 fixtures). The native player now accepts lfWidth and draws its bundled face with its own advances at the
record's height (`docs/design/native-metafile.md` updated): the fixture's expected pixels are unchanged. (Windows records a stock
object selection as ENHMETA_STOCK_OBJECT; CiukiOS's recorder writes stock objects as font records — not changed here.)

### 3. The Win16 help callback (decision 3)

A Win16 MSGBOXCALLBACK is `void CALLBACK MsgBoxCallback(LPHELPINFO)`, FAR PASCAL: one far pointer, no result. The Win16 HELPINFO
(Windows 95 SDK 16-bit WINUSER.H, WINVER 0x0400) is DWORD cbSize, int iContextType, int iCtrlId, HANDLE hItemHandle, DWORD
dwContextId, POINT MousePos — 18 bytes with 16-bit int, HANDLE and POINT, every field at its natural 2-byte alignment.

- New procedure-thunk kind `W16UI_PROC_HELP` (`sdk/win16/ui/internal.h`): `w16ui_runtime_emit_help` emits a stdcall entry with
  one argument (RET 4) whose relay (`procedures.c relay_help`, under the binding's native lock) checks the ledger and calls
  `w16ui_help16` (`procedures.c`, beside the relay; the fixture of `test_apps` calls it too): the HELPINFO16 built in a guest temporary (cbSize 18, context type and control id truncated to 16
  bits, the item's 16-bit HWND (HELPINFO_WINDOW) or HMENU (HELPINFO_MENUITEM), 0 when it has none, the context id, the pointer
  position), the 16-bit procedure entered with the far pointer (segment pushed first), the temporary freed.
- USER.827 (`special.c message_box_indirect`) makes the entry for lpfnMsgBoxCallback (instance 0, as an abort procedure: a
  MakeProcInstance thunk or an exported procedure loads its own data segment) before the icon, and passes it to USER32's box.
  Wine 10.0 passes the 16-bit pointer unconverted (MessageBoxIndirect16), so a help event there would call a 16:16 address as a
  32-bit one.
- Not changed: WM_HELP itself is still a Win32-only message for Win16 windows (`messages.inc`: DROP, no HELPINFO16 conversion), so
  a Win16 owner of a box without a callback receives nothing on a help event; Windows 95/98 delivers WM_HELP with a HELPINFO16 to
  4.0 Win16 programs (decision needed).

### 4. F1 in a message box (decision 4)

`sdk/win32/user32/msgbox.c box_proc` treats every WM_HELP of the box as a help event (Wine 10.0 MSGBOX_DlgProc has no MB_HELP
condition; Microsoft, MessageBox MB_HELP: F1 sends WM_HELP to the owner, the flag only adds the button): the HELPINFO with the box's
context id to lpfnMsgBoxCallback, else WM_HELP to the owner. F1 on a focused button reaches the box through DefWindowProc's F1 and
WM_HELP-to-parent handling (`classic.c`).

### 5. Tests

- `tests/host/win16/prndrv_host_test.c` `glyph_form_unit` (in `test_prndrv`): on a printer GDIINFO with C1_GLYPH_INDEX, the glyph
  form (dfType 23h, count, break glyph, range, 33h = 4) by GDI.315 flags 0 and by GDI.302; the character form with flags bit 0;
  GDI.299 and GDI.303 by glyph index with glyph 0's advance past the count; the character form's codes; GDI.316 glyph WORDs;
  GDI.317 metrics and outlines by glyph index (`GOUTLINE` lines); `w16_tt_text_glyphs`. `test_prndrv.py` compares the count with
  'maxp', the break glyph and the converted text with an independent 'cmap' reading (`TrueTypeOracle.glyph_of`), and each outline
  with `TrueTypeOracle.native(..., glyph=g)`. The authored font without 'maxp' stays in the character form (range 1Fh-FFh); the
  engine report of the authored banding driver now reads `first 31`. The stand-in rasterizer answers GGO_GLYPH_INDEX (glyph g is
  its character g + 29).
- Ignored input (owner's media): PSCRIPT reports dpCaps1 144h; the 400-pixel case expects `\n0 255 2048 0 /MSTT31c000 0
  Type1Hdr\r\n`, `(MSTT31c000 0) cvn` and the glyph string of "Hello, Ciuki" computed from the font file; a new 20-pixel case
  expects `/MSTT31c000 0 GreNewFont` and the glyph string with `S`; a new HPPCL5MS case with the same font expects the PCL TrueType
  download, the same bytes on both DIB engines; every UNIDRV driver reports C1_GLYPH_INDEX, the same value on both engines.
- `tests/host/win16/test_ui.py` (ui_runtime_binding_test.c): the help entry's bytes, and the callback mapping of every kind
  including W16UI_PROC_HELP.
- `tests/host/win16/test_apps.py test_messagebox_help_callback`: a Watcom-built Win16 program (`apps/helpbox16.c`) calls USER.827
  (GetProcAddress by ordinal) with a MakeProcInstance callback and no MB_HELP; the fixture runs USER32's real box and presses F1 on
  its focused OK button; the 16-bit callback receives cbSize 18, HELPINFO_WINDOW, IDOK, the button's 16-bit HWND (USER answers its
  control id and its box's caption), the box's context id and the GetCursorPos position; a second box reuses the entry.
- `tests/host/win32/user32/msgboxindirect_test.inc`: F1 in a box without MB_HELP sends WM_HELP to the owner (or the callback) with
  the box's context id and IDOK; MessageBox (no MSGBOXPARAMS) sends WM_HELP with context id 0.

## Round c35 (2026-11-29): WM_HELP to Win16 windows, stock objects in the EMF recorder, the builtin DIB engine's GDIINFO

Lead decisions of c35: (1) WM_HELP reaches Win16 windows with the 16-bit HELPINFO as Windows 95/98 do; (2) the EMF recorder
saves stock-object selections as stock references as Windows does (review and re-pin only the spool pins the change alters,
listed); (3) the builtin DIB engine's GDIINFO fields match Microsoft's DIBENG.DLL. Sources: Microsoft's WM_HELP, HELPINFO,
DefWindowProc and PostMessage documentation ("If you send a message in the range below WM_USER to the asynchronous message
functions ... its message parameters cannot include pointers"); the Windows 95 SDK's 16-bit HELPINFO (WINVER 0x0400; the layout
already used by c34's MSGBOXCALLBACK); [MS-EMF] 2.1.31 StockObject and 2.3.8.5 EMR_SELECTOBJECT ("If the high-order bit of the
index is set, it refers to a stock object"); [MS-WMF] 2.3.4.10 META_SELECTOBJECT (an object-table index only); Wine 10.0
(https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/, read only, nothing copied): `dlls/gdi32/emfdc.c`
(emfdc_select_brush/_pen/_font: stock brushes WHITE_BRUSH..DC_BRUSH, pens WHITE_PEN..DC_PEN, fonts OEM_FIXED_FONT..
DEFAULT_GUI_FONT except DEFAULT_PALETTE, `index = i | 0x80000000`, no creation record), `dlls/gdi32/metadc.c` (WMF: no stock
reference), `dlls/win32u/message.c` (message_pointer_flags lists WM_HELP: sync-only), `dlls/win32u/defwnd.c` (WM_KEYF1 builds
the HELPINFO; DefWindowProc sends WM_HELP to the parent), `dlls/user.exe16/message.c` (no WM_HELP conversion: its default case
passes lParam unchanged, so Wine gives a 16-bit procedure a flat 32-bit pointer); the owner's Windows 98 SE DIBENG.DLL
(`build/win98se/cabs` of the main checkout, read only), called side by side with the builtin engine by `--dibcompare`.

### 1. WM_HELP to Win16 code (decision 1)

WM_HELP (53h) was a DROP message for the Win16 bridge (a Win32-only message never delivered): a Win16 owner of a message box
without a callback, a Win16 window with the focus on F1, a Win16 dialog in What's This? mode got nothing, and a Win16
SendMessage/DefWindowProc of WM_HELP was declined. Windows 95/98's 16-bit USER is the one that sends WM_HELP: 16-bit code
receives it with lParam a far pointer to the 16-bit HELPINFO (18 bytes: DWORD cbSize; int iContextType; int iCtrlId; HANDLE
hItemHandle; DWORD dwContextId; POINT MousePos). Now:
- `messages.inc` classes WM_HELP as POINTER: deliverable, synchronous only (PostMessage16 fails with ERROR_MESSAGE_SYNC_ONLY as
  USER32's PostMessage refuses 53h, `sdk/win32/user32/messages.c u32_sync_only_message`, Wine's message_pointer_flags).
- `records.c w16ui_helpinfo16` / `w16ui_helpinfo32` convert the record both ways: to 16 bits cbSize 18, the context type and
  control id truncated, the item's 16-bit window (HELPINFO_WINDOW) or menu (HELPINFO_MENUITEM) handle (0 when it has none), the
  context id and the position as 16-bit coordinates; to 32 bits cbSize sizeof(HELPINFO), the 16-bit fields sign-extended, the
  item through `w16ui_window32` (a destroyed window gives a handle USER fails, as the window of every message call) or the menu
  table (a menu that names nothing fails the call). c34's `w16ui_help16` (MSGBOXCALLBACK) uses the same converter.
- 32 -> 16 (`callback.c w16ui_call16_as`): the record goes to a guest temporary for the call, for window and dialog procedures.
  A NULL lParam stays NULL.
- 16 -> 32 (`messages.c prepare`): SendMessage16, DefWindowProc16 and CallWindowProc16 give USER32 a native HELPINFO in the call
  scope; USER32's DefWindowProc passes it to a child's parent (`sdk/win32/user32/classic.c`), which may be a Win16 window again.
- The WH_CALLWNDPROC hook of a Win16 task (`inst16.c`) carries the 16-bit HELPINFO after the CWPSTRUCT16, as the window
  procedure receives it; the packer (`reverse.c`) takes WM_HELP without a HELPINFO as a scalar message.
No version check: Windows 95/98's USER sends WM_HELP to the window with the focus whatever its expected Windows version; a
Windows 3.x procedure that does not know 53h passes it to DefWindowProc, which forwards it to the parent or ends it.

### 2. Stock objects in the EMF recorder (decision 2)

`sdk/win32/gdi32/metafile.c gdi_record_select`: in an enhanced metafile a stock brush (0-18), pen (6-19) or font (10-17, not
15) is recorded as EMR_SELECTOBJECT with 80000000h | its GetStockObject index (`objects.c gdi_stock_index`: only the real stock
objects, not a system-colour brush marked stock), with no creation record and no handle-table slot; created objects keep their
creation records numbered from 1. A WMF still creates the stock object it selects (META_SELECTOBJECT has no stock form). The
players of the recorder's output take every index it can now emit:
- gdi32's own EMF player already selected `GetStockObject(index)`.
- The Win16 printer-driver host's EMF playback (`sdk/win16/host/prndrv.c select_object`) adds LTGRAY/GRAY/DKGRAY_BRUSH
  (C0C0C0h, 808080h, 404040h), DC_BRUSH (white) and DC_PEN (black) — a fresh DC's DC colours (Microsoft, SetDCBrushColor /
  SetDCPenColor); its stock fonts were Windows 98's LOGFONTs since c33.
- The desktop's native preview (`apps/libdeskui/metafile.c`) maps DC_BRUSH/DC_PEN to the white brush and black pen. Its stock
  fonts stay its own approximation (every stock font 16 pixels, regular; also the default font of a fresh DC), so a stock
  reference to SYSTEM_FONT now previews regular where the creation record it replaces previewed bold. Giving the preview Windows
  98's stock heights and weights (SYSTEM_FONT 16 bold) changes the default font of every preview and two preview pins (USER32
  `metaview_test.h` "metafile 3 -> 14 pixel 19,3", `test_native_metafile test_pixels_and_bounds`): not done in c35; adopted in c36
  (section "Round c36" below).
Spool pins: none of the job spools the host suites pin is produced by this recorder — gdi32's printer DC spools its raster
pages (`printing.c print_emf_page`/`print_text_emf`), the native writers (`apps/libprint/render.c`) already wrote stock
references; the recorder's output reaches the clipboard/OLE conversions (SetWinMetaFileBits, GetWinMetaFileBits, WordPad's OLE
presentation) and EnumEnhMetaFile. Re-pinned: none (no host suite pins the recorder's bytes after a stock selection; the
gdi32, USER32 and native-metafile suites pass unchanged).
Not recorded in c35: SetDCBrushColor/SetDCPenColor while DC_BRUSH/DC_PEN is selected (Wine's EMFDC_SetDCBrushColor creates
a solid brush/pen record); DC_BRUSH and DC_PEN are Windows 2000 objects, absent from Windows 98. Recorded since c36.

### 3. The builtin DIB engine's GDIINFO (decision 3)

`sdk/win16/host/dibeng.c enable` now writes, word for word, the GDIINFO Windows 98 SE's DIBENG.DLL writes for the same
DIB_Enable call (the `--dibcompare` "DIBCMP Enable real" line): dpHorzSize/dpVertSize 208 x 156 mm (was 169 x 127), dpLines 23h
(adds LC_POLYSCANLINE 0001h), dpRaster EE99h (adds RC_DEVBITS 8000h, "Supports device bitmaps. Driver exports the BitmapBits and
SelectBitmap function": the builtin engine exports both, ordinals 21 and 29), the mapping-mode extents of a 208 x 156 mm surface
in Windows 98's reduced ratios (MM_LOMETRIC 2080x1560 : 640x-480, MM_HIMETRIC 20800x15600 : 640x-480, MM_LOENGLISH 325x325 :
254x-254, MM_HIENGLISH 1625x1625 : 127x-127, MM_TWIPS 2340x2340 : 127x-127; the old ones were 169 x 127 mm values against
640x-480), dpDCManage DC_IGNOREDFNP (4, "Driver allows multiple DCs but only creates one PDEVICE structure"), with dpCaps1 0110h
(c34) and the other members unchanged. Names and flag values: the Windows 95 DDK GDIINFO reference
(https://techshelps.github.io/MSDN/WIN95DDK/HTML/S267B.HTM) and the Windows 3.1 DDK's
(https://dos-help.soulsphere.org/ddag31qh.hlp/GDIINFO.html; it lacks LC_POLYSCANLINE). UNIDRV replaces these members with its
own minidriver's values, so no Unidrv job changes: the qualification still spools the same bytes on both engines.

### 4. Tests

- `tests/host/win16/ui_help_test.c` (`test_ui.py test_help_message`, ASan/UBSan, leak check): WM_HELP is a deliverable POINTER
  message; USER32 -> a Win16 window procedure and a dialog procedure give the exact 18 bytes (HELPINFO_WINDOW with control -1,
  a button's 16-bit handle, negative position; HELPINFO_MENUITEM with the 16-bit menu), a NULL HELPINFO stays NULL; Win16 ->
  USER32 gives a native HELPINFO with sign-extended fields and the native item, and converting it back gives the same bytes; an
  item menu that names nothing fails the call; PostMessage16 of WM_HELP fails with ERROR_MESSAGE_SYNC_ONLY; the packer takes a
  WM_HELP without a HELPINFO and refuses one with a pointer.
- `tests/host/win16/test_apps.py test_messagebox_help_callback` (Watcom `apps/helpbox16.c` on the production USER32 and Win16
  host): after c34's two callback boxes, a third box without a callback owned by a Win16 window: F1 is WM_HELP to the owner's
  16-bit procedure (cbSize 18, HELPINFO_WINDOW, IDOK, the OK button of the box, the box's context id 0C0FFEE5h); then the
  program's own SendMessage of WM_HELP to its child window, whose procedure calls DefWindowProc, reaches the parent with the
  program's record (cbSize 18, control 77, the child, context 00ABCDEFh, position -3,1000).
- `tests/host/win32/gdi32/w32r4_test.c emf_stock_objects` (`test_gdi32.py`): the EMF of GRAY_BRUSH, NULL_PEN, a created pen,
  BLACK_PEN, the created pen again, DEFAULT_GUI_FONT, SYSTEM_FONT, DC_BRUSH, DC_PEN, WHITE_BRUSH has exactly the selections
  80000002h, 80000008h, 1, 80000007h, 1, 80000011h, 8000000Dh, 80000012h, 80000013h, 80000000h, one EMR_CREATEPEN (index 1) and
  no font or brush creation; PlayEnhMetaFile fills the page with the stock grey; a WMF of GRAY_BRUSH still has
  META_CREATEBRUSHINDIRECT and META_SELECTOBJECT.
- `tests/host/win16/prndrv_host_test.c`: the authored banding job's second page selects LTGRAY, GRAY, DKGRAY, DC_BRUSH and DC_PEN
  by stock reference before its rectangle (refused as W16PRN_E_FORMAT before c35); the builtin DIB_Enable GDIINFO is pinned to
  DIBENG.DLL's 55 words; with the owner's media (ignored input), `--dibcompare` prints `DIBCMP Enable GDIINFO equal`.

## Round c36: the preview's Windows 98 stock fonts, SetDCBrushColor/SetDCPenColor in an EMF

Lead decisions (2026-11-29 20:39): (1) the desktop preview draws Windows 98's stock fonts (SYSTEM_FONT bold) and its two pins are
re-pinned and listed; (2) SetDCBrushColor/SetDCPenColor are recorded in EMFs as Wine and Windows 2000+ do (CiukiOS runs programs
written for those systems).

### 1. The preview's stock fonts

`apps/libdeskui/metafile.c` (the object table of a fresh player): slots 10-17 take the LOGFONT heights and weights of gdi32's
stock table (`sdk/win32/gdi32/font.c stock_specs`, which c34 aligned with Windows 98 SE's GDI.EXE): OEM_FIXED (10), ANSI_FIXED
(11), ANSI_VAR (12) 12 high, regular; SYSTEM_FONT (13) 16 high, bold; DEVICE_DEFAULT (14) lfHeight 0, which the preview's font
creation already takes as 16, regular; slot 15 (DEFAULT_PALETTE, never a font) 16 regular; SYSTEM_FIXED (16) 15 regular;
DEFAULT_GUI (17) -11 regular (a negative lfHeight is the character height; `text()` already takes |size|). A fresh DC's font is
SYSTEM_FONT (slot 13, unchanged), so default text previews bold, as Windows 98 draws it; the bundled face is scaled to the height
by the existing glyph scaler. No change to the WMF/EMF parsing or to the unsupported-record list.

Pins re-pinned (both come from the one oracle `tests/host/desktop/metafile_fixture.h mf_expected`, the glyph rows of the fixture's
'A'): the USER32 production fixtures' `metaview_test.h` "metafile 3 -> 14" frame (the WMF converted to an EMF by gdi32 and
previewed; pixel 19,3 is the bold 'A''s second row) and `test_native_metafile test_pixels_and_bounds` (the WMF and EMF fixtures'
preview). The 'A' rows changed from the regular glyph `0800 1400 1400 1600 2200 2200 7f00 4100 4100 8080` to the bold glyph
`1c00 1c00 1400 3600 3600 2200 7f00 6300 6300 c180` (rows 3-12 of the 16-row cell, 9 pixels wide); the other pixels of both frames
are unchanged. New unit `stock_font_glyphs` pins every stock font (default, 10-14, 16, 17) pixel by pixel against the bundled
rows scaled to each height. The other suites that link the preview (thumbnails, WordPad, clipboard viewer, print previews) passed
without a re-pin (listed in the report).

### 2. SetDCBrushColor/SetDCPenColor in an enhanced metafile

Sources: Wine 10.0 `dlls/gdi32/emfdc.c` `EMFDC_SetDCBrushColor`/`EMFDC_SetDCPenColor`/`EMFDC_CloseEnhMetaFile`/`emfdc_delete_object`,
and `dlls/gdi32/tests/metafile.c test_emf_DCBrush` / `test_mf_DCBrush` with `EMF_DCBRUSH_BITS` (the record bytes a Windows GDI
writes for the test's call sequence); Microsoft, SetDCBrushColor / SetDCPenColor (Windows 2000 and later: the colour of the DC_BRUSH
and DC_PEN stock objects; both default to white/black). The Windows 98 recorder has no such calls.

Behaviour (`sdk/win32/gdi32/metafile.c gdi_record_dc_color`, called by `SetDCBrushColor`/`SetDCPenColor` in `objects.c`):
- Enhanced metafile DC, current brush (pen) is the stock DC_BRUSH (DC_PEN): the previous colour object, if any, is deleted
  (EMR_DELETEOBJECT; it is still selected, as in Windows' bytes), then a solid brush (style 0, hatch 0) or a PS_SOLID pen of width 0
  in the new colour is created at the lowest free handle index (EMR_CREATEBRUSHINDIRECT / EMR_CREATEPEN) and selected
  (EMR_SELECTOBJECT). The test sequence gives exactly the bytes of EMF_DCBRUSH_BITS: select 80000012h, select 80000013h, create
  brush 1, select 1, create pen 2, select 2, rectangle, delete 1, create brush 1 again, select 1, and at close delete 1, delete 2,
  EMR_EOF.
- Any other current brush or pen: nothing is recorded (Wine's GetCurrentObject test); the colour stays on the DC. Like Wine, a colour
  set before DC_BRUSH is selected is therefore not in the stream (the player's DC_BRUSH is white): this is Wine's and Windows'
  recording, kept as is.
- `CloseEnhMetaFile` deletes the pen/brush colour objects before EMR_EOF (brush first).
- The call returns the DC's previous colour as before. On a Windows metafile (WMF) DC it fails with CLR_INVALID (Windows; Wine's
  `test_mf_DCBrush` expects CLR_INVALID from both calls); nothing is recorded there.
- The recorder's 64-handle table: a colour object takes a table slot and releases it at its delete; a creation record's index is
  now the table slot + 1 (it was a separate counter, equal to it while no slot was ever freed). When the table is full the colour
  stays on the DC without a record.
Players of the new stream: gdi32's EMF player already deletes a selected object after selecting the default one; the native preview
now does the same for EMR_DELETEOBJECT (`delete_object(..., deselect)`; a META_DELETEOBJECT and a state saved with the object still
fail) and the Win16 printer-driver host's playback already clears the table entry and takes the re-created index.

### 3. Tests

- `tests/host/win32/gdi32/w32r4_test.c emf_dc_colours` (`test_gdi32.py`): the exact record sequence above, the playback colours,
  no record while another brush is selected, index reuse (a created pen after a deleted colour brush gets index 2), WMF
  CLR_INVALID with no colour object recorded, an ordinary DC keeping its colours.
- `tests/host/desktop/native_metafile_test.c dc_colour_stream` / `stock_font_glyphs`: Windows' stream plays (fill, pen frame, the
  re-created brush, the delete while selected), a handle created twice, a WMF delete of a selected object and a delete while a
  saved state holds the object are still refused; every stock font's pixels.
- `tests/host/win16/prndrv_host_test.c`: the banding job's second page plays the DC colour records before its stock selections.

## upd13c integration: paper provenance and per-user connections

The combined printer list keeps Point and Print machine/user slot ownership and the newer
paper provenance flags. Legacy Letter defaults migrate once under the owning side's lock;
AUTO paper follows regional settings in both native and Win32 readers, and an explicit
paper selection clears AUTO. Driver bindings, per-user preferences and the driver Setup
callback remain available alongside the localized queue columns and submission time.

References checked for this merge: Windows 98 Resource Kit chapter 11,
`build/rskt/wrkc11_1.htm` (Remote Installation Using Point and Print, lines 224–265,
read-only lead tree); Microsoft [Q203604](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/203/604.HTM)
(Windows 95/98 driver discovery/copy/install); Microsoft
[Point and Print](https://learn.microsoft.com/en-us/windows-hardware/drivers/print/introduction-to-point-and-print)
and [DEVMODEA](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-devmodea)
(explicit DM_PAPERSIZE / DM_PAPERLENGTH / DM_PAPERWIDTH). The Resource Kit explicitly
requires local adjustment of paper settings for NT/NetWare servers; downloaded driver
bindings do not erase a local explicit paper selection. The migration of old unmarked
Letter records is the existing lead decision, preserved here rather than inferred from
the Microsoft documentation. No new public ABI or driver interface is introduced.

The incoming wizard/deletion UI's six cancellation messages also use US spelling
(`canceled`, `Canceling`), preserving fx-usspell's accepted rule and the existing
Italian translations. Reference: Microsoft's [US spelling guidance](https://learn.microsoft.com/en-us/style-guide/word-choice/use-us-spelling-avoid-non-english-words).

The seven preserved queue columns exceed the viewport. Enable the toolkit's
existing pixel horizontal scrolling (`DU_LIST_SCROLL_COLUMNS`), as Windows
report lists allow horizontal scrolling ([LVM_SCROLL](https://learn.microsoft.com/en-us/windows/win32/controls/lvm-scroll),
[list-view styles](https://learn.microsoft.com/en-us/windows/win32/controls/list-view-window-styles)).
The layout audit checks column content against its configured width for such
scrollable lists, rather than treating off-screen columns as negative-width
controls; non-scrolling lists retain the viewport check.

## upd13d Round 3 integration

The desktop shell build includes both the PC Card service and the Point and Print
connection launcher. Its launch-origin enum retains the self-test origin and adds
the printer-connection origin after it. This preserves existing foreground and
self-test admission while keeping the per-user connection workflow available.
The printer queue retains horizontal scrolling and explicit paper provenance.

Research rechecked against the licensed Windows 98 Resource Kit chapter 11,
`wrkc11_1.htm`, lines 224–265 (read only in the lead tree), and Microsoft's
[Point and Print description](https://learn.microsoft.com/en-us/windows-hardware/drivers/print/introduction-to-point-and-print)
and [AddPrinterConnection contract](https://learn.microsoft.com/en-us/windows/win32/printdocs/addprinterconnection).
The kit distinguishes driver files, server pointers and model information; the API
associates a connection with the current user. This merge preserves the accepted
provider, installation and user-connection behavior without introducing new policy.
The modern API documentation corroborates the API contract; the local Resource Kit
remains the period-specific source for Windows 98 behavior.
