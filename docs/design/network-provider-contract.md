# Network filesystem providers

## Point and Print implementation status

The accepted [fx-pointprint design](printing-point-and-print.md#network-metadata-and-source-selection)
defines NT/Windows 95/98/NetWare discovery, session ownership and separate driver
disk shares. Fixed spoolss and RAP discovery now run through the live caller's
router identity and a private IPC$ connection via `NET_PRINT_DISCOVER`; the
complete fixed record has an ABI oracle. `NET_PRINT_SOURCE` opens ordinary
read-only/CLOEXEC native descriptors on private driver-share connections, queries
held FIDs and performs bounded positioned reads. The native application adapter
uses these controls for sealed staging; the earlier SMB adapter remains tested.
Source OPEN accepts canonical media subdirectories beneath the existing PRINTER$
or print$/win40/0 roots. READ permits a one-byte EOF/growth probe at the inclusive
8 MiB file bound; larger reads there or offsets beyond it remain errors. The
native media adapter re-reads/resolves the explicit INF/layout before and after
copying, binds their hashes and all media fields into the sealed manifest, and
streams SZDD method A or INF-named cabinets (NONE/MSZIP/standard LZX) into
renamed staging files. Cabinet paths bind the disk directory separately from
the per-file subdirectory; archives never choose local output paths. Repeated
cabinet opens retain a byte/generation binding for the whole attempt. The
native INF/media package helper then snapshots the sealed bytes and disposes
staging with one outer lifetime/work budget. This is not installation.
The shared preparation controller now connects the Printers worker to actual
discovery, metadata-bound confirmation and native package copying; retry
invalidates old consent. Explicit local/mounted source media uses ordinary
initiating-user file access and a separate private PP_LOCAL source identity;
server metadata and native SMB source controls still require their original
UNC roots. Model-only wizard discovery now reaches Have Disk/Retry/Cancel.
It performs no credential/mapping mutation or printer
publication. NetWare, protected installation and the remaining media-set/password
UI flow remain open. The
existing printer byte transport does not install downloaded drivers.

Round 4 adds the public MPR DLL over the same `/dev/net` session controls,
including device-less connections, remembered/connected enumeration, and live
RAP share enumeration through IPC$. The DLL owns bounded enumeration snapshots;
it never owns a second mapping table. `WNetConnectionDialog` uses USER's modal
controls and a worker for map/browse/disconnect I/O. Native Files remains on the
same provider through its existing toolkit. Canonical CiukiDOS short and LFN
UNC requests now have an internal view/SFT identity without consuming a drive
letter or CDS. CIFS classic sessions negotiate and verify signing with their
derived NTLMv1/v2 key; integrity failure retires the transport and its tokens.
The review fix retains directory connection tokens, uses them for Win32 shared
and exclusive SMB range locks, preserves required MPR Restore/GetLastError A/W
exports, and adds session-private DRIVE_REMOTE discovery. Copied legacy search
records carry an expiring connection epoch, without increasing their stack
footprint. Space queries explicitly fail while the discovery record remains
available. See the current evidence and remaining lane gaps in
`docs/validation/fx-bc-nw1.md`.

Review 1435 keeps asynchronous TCP connect pending until lwIP completes it,
including delayed 445 refusal followed by RFC1002 on 139. Request cancellation
and request deadlines become EINTR/ETIMEDOUT at the transport boundary; they
cannot start a fallback connection. Each uncancelled transport attempt has
its own deadline. Copied searches acquire the connection epoch from the same
drive/cwd expansion used for listing. Both behaviors have production host
fixtures, including relative searches and invalidation across remap.

The lead's fx-bc nw1 decision uses the Windows 98 IFS Manager and Multiple
Provider Router model. Network redirectors register as filesystem providers;
file APIs resolve UNC paths and redirected drive letters through the same
provider. The provider owns connections and remote handles for a logon session.

The router, VFS ownership, SMB provider, production registration and profile
backend are implemented. Host fixtures exercise real native descriptors,
Win32 file-service calls, DOS INT 21h dispatch and persistent mapping restore
against the shared router. The kernel netconn transport compiles for i686;
independent Windows 98/Samba interoperability and guest qualification remain
unverified. This remains a partial NW-12 implementation: it does not provide
every WNet entry point, SMB authentication mode or file API. Files supplies the
remembered-drive credential prompt through its storage worker.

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

## Sources and comparison

Windows 98 Resource Kit `wrkc28_5.htm`, **Installable File System Manager**,
describes redirectors as filesystems registered under IFS Manager. Chapter 29
describes the MPR; chapters 16 and 18 describe persistent connections and
network logon. The local book was read from the owner's read-only extraction.
[Microsoft's redirector description](https://learn.microsoft.com/en-us/windows/win32/fileio/network-redirectors)
confirms that remote file operations pass through a filesystem driver.
[WNetAddConnection2](https://learn.microsoft.com/en-us/windows/win32/api/winnetwk/nf-winnetwk-wnetaddconnection2w)
distinguishes successful remembered device mappings from temporary connections.
[WNetCancelConnection2](https://learn.microsoft.com/en-us/windows/win32/api/winnetwk/nf-winnetwk-wnetcancelconnection2w)
defines busy disconnect and removal of remembered mappings.
These are operation semantics; NT authentication/session architecture is not
used as a description of Windows 98.

The round-1 Files VFS kept its connection and mapping tables in each process.
The new `src/kernel/fs/network_provider.[ch]` is the shared router core. Its
`np_ops` registration interface separates filesystem operations from SMB wire
transport and from user-profile storage. A registration is kernel-owned, never
an arbitrary function pointer supplied by an application.
`vfs_network_register` attaches that router to a VFS instance and
`vfs_destroy` releases it. `vfs_network_smb_register` registers the SMB engine
through `np_ops`; its platform transport supplies open/close and deadline
callbacks. The kernel compiles the original SMB engine in its own translation
unit. Native Files now uses ordinary file descriptors and
`NET_PROVIDER_CONTROL`; its earlier private adapter is retained only for the
standalone host wire/VFS fixture and is excluded from the native build.

`files_bootstrap` registers the production SMB provider. `network_runtime.c`
uses the verified session profile and the existing local FAT rename-replace
transaction for `NETWORK.DAT`. A missing network provider cannot redirect a UNC
path to an identically named local directory. `VFS_PROVIDER_IO` releases
namespace and volume mutexes without requiring a physical disk reservation.
Native descriptors retain server tokens and their opener's subject. SMB share
masks and NT delete-on-close are sent to the server; a legacy dialect unable
to express delete-on-close returns an explicit unsupported error.

The canonical unified DOS backend consumes the same 5F parser through its
existing direct-AH bitmap. It synchronizes mapped letters into the existing
local-IFS CDS transport and routes their SFT operations to the shared VFS;
IOCTL reports those letters as remote. CDS removal retains an owned tombstone
for old SFTs, so force disconnect cannot chain a stale network handle into FAT.
Canonical short/LFN UNC requests use the internal device-less view/SFT identity
described above; the older dispatcher has separate host coverage.

## Printer connections (fx-netprint)

Windows 98 prints to `\\server\printer` through the same redirector: a
printer connection (`WNetAddConnection2` with `RESOURCETYPE_PRINT`, or the
first print job) tree-connects with service `LPT1:` (MS-CIFS 2.2.4.55.1),
and a file opened for writing on it is a spool file that the server queues
when it is closed. The router marks such a device-less connection
`NP_PRINT` (`CIUKI_NETWORK_PRINT` in `CIUKI_NETWORK_MAP` and in query
results). `np_print_request` defines a print request: a literal UNC share
root opened write-only. Native `open`, Win32 `CreateFile` and the legacy
DOS/Win32 table open it without a stat of the root; the SMB provider then
sends `SMB_COM_OPEN_PRINT_FILE` (binary mode), `WRITE_ANDX` and `SMB_COM_CLOSE`.
A printer connection refuses reads, listings, metadata, truncation and locks.
Disk and printer connections to one root are distinct; a server rejects a
mismatched service with `STATUS_BAD_DEVICE_TYPE` (reported as ENODEV), which
the nw2 server now enforces as MS-CIFS 3.3.5.45 requires.

Device-less connections (disk or printer) now reconnect implicitly: after a
transport loss they keep their in-memory password, and the next lookup that
reaches them reconnects; old handle tokens stay dead. Mapped letters keep the
explicit-reconnect rule. The password is still wiped at disconnect and
logoff. This is what lets deferred network print jobs resume when the server
returns. See `docs/validation/fx-netprint.md`.

## Ownership and resolution

Every connection is identified by both UID and logon session ID, obtained by
the frontend from a retained live security subject. A caller cannot choose
another session. Multiple processes in the same session share mapping state.
UNC paths retain their server/share root; normalization rejects traversal above
it. Native `/mnt/x/path` and DOS/Win32 `X:\path` resolve to the corresponding
session map. Drive-relative `X:path` requires the frontend's drive cwd expansion.
Physical drives, including empty removable-media slots, reserve their letters.
Late physical-letter conflicts fail explicitly; they never redirect an existing
handle to the physical device.

Canonical UNC names identify cached objects, while the actual calldown retains
the original mapped letter. Two letters pointing at the same share must still
have separate disconnect lifetimes. Native/legacy/metadata/listing/executable
paths follow that rule; the integration test removes Y with Z still mapped
and checks native handles, legacy handles and unified DOS SFTs.

Remote handles carry monotonically increasing tokens, not SMB FIDs. Ownership
is checked on every operation. Closing a handle retires it even if the server's
close fails. No ordinary operation retries a failed write, rename or deletion.
Force disconnect invalidates surviving handles; subsequent operations fail,
and closing them only retires bookkeeping. A reused letter cannot revive them.
Directory descriptors retain their original connection and relative path, so
nonforced disconnect is busy. Their list, seek and authorization paths reject
dead tokens. Copied DOS/legacy search records have no close operation; they
retain only a checked connection epoch and never reconnect during next.
Win32 byte-range locks use the retained provider FID, including shared mode
and 64-bit ranges; the local FAT lock table does not identify remote objects.
Session logoff disconnects all providers and erases credentials; remembered
targets remain available for the next logon. Router destruction is quiescent.

## Persistence and reconnect

The profile backend atomically replaces the complete remembered-map set for
the verified user. The router serializes map/disconnect and storage updates;
a failed save leaves the prior published map intact. Records contain only
letter, flags, canonical target, user, domain and the DOS user-data word.
Passwords never enter that backend.
Only a successfully connected, directory-checked Map becomes remembered.
Logon restores records using `NP_RESTORE`, reserving the letters while offline;
first access connects through the registered provider. Authentication failure
must be presented by the interactive frontend; it is never a successful map.
Credentials may be supplied to reconnect during the same session and are wiped
at disconnect/logoff. A persistent password-cache facility is a separate service.
Implicit UNC access to another share on an authenticated server reuses that
session's account and in-memory password; another UID/session's secrets are
never borrowed. Offline restore records still need successful authentication
or explicit reconnect. Files queries an offline mapping after an authentication
failure, prompts with its immutable target/account, and retries the original
folder after successful reconnect. A rejected password is erased before the
prompt is displayed again. A refusal on an already connected file is treated
as an access error, rather than prompting for a different password. Other
frontends do not yet supply an interactive prompt.
Disconnect without profile removal retains an inactive remembered record;
ordinary access fails until explicit reconnect. It remains in later complete
profile saves. Force disconnect leaves old handle tokens invalid even after
the same mapping reconnects.

The kernel transport provides fresh client nonce bytes from the entropy service.
Encrypted user sessions use LMv2/NTLMv2; the private test adapter retains an
explicit legacy v1 mode, and share-level Windows 9x tree passwords use LM.
An entropy error aborts user authentication without downgrading it. Classic
session setup uses the negotiate FILETIME and a bounded domain target-info
record. NTLMSSP/SPNEGO and mandatory signing remain unsupported, as does
non-ASCII account uppercasing. Passwords and file paths may be UTF-16.

## Concurrency and failure

The router has one sleepable mutex for its own state (tables, handles, the
password list, the logon records) and, since fx-pointprint c23, one more per
connection (`io`). A provider call runs holding only that connection's `io`
lock: the router mutex is dropped before the provider is entered and taken
again afterwards, so a server that does not answer stalls only the calls on
its own connection (Windows' MPR keeps no global lock across a provider
either). Lock order is `io`, then router; nobody waits for an `io` lock while
holding the router mutex (`call_begin` drops it first), and a provider
callback calls back only `np_target_credentials`/`np_auth_refused`, which take
the router mutex themselves. A connection is pinned (`pins`) from the moment a
call is queued until it ends and is freed only at zero pins and zero handles;
a handle is used by operations that hold its pointer across the unlocked call
(`busy`) and is freed by the last of them; `np_close` unlinks it first, so no
new operation can find it. A context that a call retires (lost transport) or a
forced disconnect takes away while a call is running is disconnected by the
io holder when its call ends, outside the router mutex, never under a running
call; `np_map` puts its connection in the table (pending, never saved) before
the server is asked, so duplicates see it. Provider calls run without any VFS
namespace, volume or block-cache lock. Callbacks must not reenter the router
otherwise. Transport callbacks enforce deadlines and cancellation. Still
under the router mutex: the host's `save`/`save_cache` (local files). Since
fx-pointprint c24 `np_logon_prepare` awaits the domain controller without the
router mutex: its callers are serialized by a separate gate (`logon_gate`,
taken before the router mutex and never while holding it), the empty slot
chosen under the router mutex stays free (only this function fills one) and
the finished record is published under the mutex again, so a duplicate of the
same attempt waits at the gate and takes the idempotent path (the controller
is asked once). The transport's policy readers (`network_binding_mask`,
`network_name_policy_node`) take a consistent snapshot of the router fields
under the mutex and release it before they use them; they are never called
with the mutex held. Evidence:
`tests/host/net/network_threads_test.c` (ASan/UBSan and ThreadSanitizer:
isolation from a dead connect and from a call stuck mid-transfer, forced
disconnect, close racing a write, churn, and a stuck domain controller: other
router calls and a live print finish meanwhile, a duplicate prepare reuses the
record).
There are at most four providers, 26 live connections and 128 remote handles;
exhaustion returns an error. Connections and handles allocate on demand.
No panic is introduced. A device-less UNC connection may share an existing
server/share connection in its session; a mapped subfolder changes only the
letter's path prefix. Provider handles remain pinned through callbacks.
Timeout, lost connection and invalid framing invalidate every token for that
connection. A mapped letter becomes offline and explicit reconnect is required
(a device-less connection reconnects on its next use, see Printer connections);
close still retires the invalid tokens. The interrupted request is never
replayed. Server file errors such as access denied and disk full leave the
connection live.

## Required integration evidence

The shared core alone does not prove native/Win32/DOS integration. Each frontend
must call it with its actual security subject, release namespace locks for
transport, and preserve file sharing, cancellation and descriptor lifetimes.
Logon must restore the verified user's records; logoff must invoke cleanup.
The SMB provider must register at startup. Host tests must exercise the actual
adapter, persistence failures, concurrent callers, stale tokens, cross-session
denial, physical conflicts and interrupted writes. Guest and independent-peer
qualification are recorded separately in the lane validation document.

## Current implementation limits

Native and legacy metadata updates cover attributes and the creation, access
and write times (fx-bc-nw4); remote free space and volume data come from nw3,
mapped-section coherence from nw4. Legacy searches reject names exceeding
the bounded stored search path. The native directory adapter re-enumerates to
advance its cursor; the wire engine itself implements paged FindFirst/FindNext.
The MPR control and public connection/query/enumeration/restore/error APIs are
bound. This does not provide the entire Windows MPR export surface. Host fixtures do not imply an independent
peer, hardware result or complete NW client-row gate. See the validation and
lane report for the remaining rows and exact commands.


## fx-bc cp administration extension

`NET_PROVIDER_ADMIN` is **0x4305**. nw1's independently added
`NET_GET_COUNTERS` owns 0x4304; they must remain distinct at integration.
The version-1 `ciuki_network_admin` record is 516 bytes, all fields copied
and the writable response pinned before a mutation. GET returns the current
machine generation, installed client/transport bits, adapter bindings and
WINS policy. SET requires the retained SYSTEM/Administrator credential,
checks the generation and refuses active connections/open network handles.
The native transaction publishes NETWORK.CFG before publishing the new
router policy. Failed/stale/busy saves leave the old policy in force. Recheck subject
liveness after blocking persistence and immediately before namespace publication.

The private `np_configure` and `np_configuration` interface preserves the
positional `np_ops` layout. `np_password_register` attaches a password callback
to an already registered provider; `np_password_change` selects it with the
verified UID/session identity. The old/new password is transient. Successful
change retires only that session's matching server/user credentials and marks
old handles dead. The router never retries a lost password-change reply.
The SMB provider uses MS-RAP NetUserPasswordSet2 (opcode 0x73), the exact
LANMAN parameter descriptors and IPC$ transport. Its legacy remote-password
format accepts 1..14 ASCII characters; rejected/malformed replies are errors.
This operation is separate from map/reconnect authentication and from the
native account service and local sharing-resource password store.

WINS policy selects DHCP option 44 (up to twelve servers), two explicit
servers, or no WINS; an explicit scope overrides DHCP option 47. DNS-encoded
scope labels are bounded. Transport queries WINS before broadcast and checks
transaction, owner name, source port and unicast server. A single adapter
binding is also applied to the actual lwIP connection; no bound live adapter
returns ENETDOWN. The bindings are client policy; they do not uninstall the
machine's shared IP stack. The transport's policy reads (bindings, WINS,
scope) are plain reads of word-sized fields and a 64-byte scope label: a
binding change is refused while a connection is connecting or connected
(`np_configure` sees its pin), the WINS and scope fields can change under a
connect in flight (the scope label is terminated on every read); DHCP's
acquired values use the core port protection.

Protocol and failure evidence: `tests/host/net/control_admin_run.py` and
`tests/host/lwip/run.py`; the CP pages use completion workers and masked
secret canvases. Independent Windows 98/Samba acceptance remains a lead run.

## fx-bc nw3: volume data, password list, NetBIOS

`np_ops.volume` is appended after `lock` (positional layout preserved; NULL
answers `-EOPNOTSUPP`). `np_volume` resolves a UNC or mapped path to its
connection like `np_stat`; the SMB provider asks the server with
TRANS2_QUERY_FS_INFORMATION. `W32_F_DISK` and the unified DOS redirector
(AH=36h, 110Ch) consume it; `vfs_network_space` is the frontend entry.

The router keeps each session's password list (`np_cached`, at most 32
entries, keyed by resource and type). `np_host.save_cache` (appended) writes
the account's list atomically; the runtime stores it under the SYSTEM-only
`/System/Security` tree and unlocks it when the logon session is restored.
`NP_SAVE_PASSWORD` on a map keeps an accepted share password; `ready_locked()`
uses the list only when no password and no same-server session credential
exists. Logoff wipes the session's entries from memory. fx-pointprint c23: the
stored list is sealed with a key the ACCOUNT service derives from the logon
password (`CIUKI_NETWORK_LOGON_KEY`, kept in the logon record, bound to the
session by BIND, never returned): `pwl_crypt.h`; a session without a key keeps
its list in memory only. The control operations are
`CIUKI_NETWORK_CACHE_SET/GET/REMOVE/ENUM`; GET never returns the
redirector's own share entries (type 6).

The NetBIOS NCB engine is separate from this router (`net/netbios.c`,
`net/netbios_runtime.c`); the sharing server's port 139 retargets called names
other than its own to the engine's port 7139. See
`docs/validation/fx-bc-nw3.md`.

## fx-bc nw4: metadata fields, handle metadata, mapped files

`np_info` carries `created`, `accessed` (UTC seconds), `created_ms` and, for a
change, `set` (NP_SET_ATTRIBUTES/CREATED/ACCESSED/MODIFIED; 0 keeps the older
"attributes and write time"). `np_ops.metadata` is appended after `volume`
(positional layout preserved; NULL falls back to `mutate` op 4 by path) and
receives the provider FID of an open file or NULL for a name. The router keeps
each file handle's provider path and whether it was opened for writing;
`np_handle_metadata` passes the FID only for a writable handle (an NT server
needs FILE_WRITE_ATTRIBUTES on it), by name otherwise. The SMB provider sends
SMB_SET_FILE_BASIC_INFO by FID or name, and to a server without NT levels
SMB_INFO_STANDARD in the server's time zone plus SMB_COM_SET_INFORMATION for
attributes. `np_reconnect_ex(..., NP_SAVE_PASSWORD)` keeps an accepted password
as `np_map` does. Frontends: Win32 `W32_F_TIMES`/`W32_F_ATTR`, native
`ciuki_file_info`, `vfs_handle_set_times`/`vfs_set_times` (DOS 5701h/5705h/
5707h, 4301h, 7143h). Win32 sections on a network file write back only changed
pages and drop their pages after the last view (`docs/validation/fx-bc-nw4.md`).
