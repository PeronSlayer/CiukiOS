# fx-rawdisk: device-open authorization

Current amendment: [fx-diskmgmt](../directives/fx-diskmgmt.md) supersedes
the administrator whole-system-disk open refusal below. Administrators may
open a system disk for MBR/EBR metadata and acquire a constrained editor
lease. Every data-sector read is still refused; every write must be a
validated table sector preserving system/active/mounted/busy extents.
The typed format operation additionally requires an exact unmounted FAT
data extent. Standard/Guest admission remains EACCES; inherited descriptors
retain no authority. The original matrix below records the earlier gate.

Research checked on 2026-10-30 before implementation. The binding policy is
[user-security-kernel.md](../design/user-security-kernel.md), K-Q4 and the
device/action inventory; fx-rawdisk (`docs/directives/fx-rawdisk.md`, in git history) requires a
denied raw-disk open to fail before a descriptor is returned.

Primary sources:

- Microsoft [CreateFile, Physical Disks and Volumes](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createfilea#physical-disks-and-volumes)
  requires administrative privilege for direct disk opens and distinguishes
  metadata queries from data access. Decision: CiukiOS's stronger K-Q4 rule
  also denies administrators on the whole managed system disk; do not infer
  sector permission from public geometry or an existing descriptor.
- Microsoft [access tokens](https://learn.microsoft.com/en-us/windows/win32/secauthz/access-tokens)
  describes identity and group membership used during object access. Decision:
  authorize the retained opening subject, never an executable name, capability
  flag or the ambient worker's identity.
- Microsoft [removable-media policy](https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-server-2012-r2-and-2012/jj852171(v=ws.11))
  separates formatting/ejection rights from ordinary file access. Decision:
  preserve public media/network control-node opens and authorize their private
  commands at dispatch; closing these nodes to ordinary users would break the
  contract's public status and local-session operations.
- Windows 98 Resource Kit, chapter 28, "Installable File Systems"
  (`build/rskt/wrkc28_5.htm`, read from the lead checkout): IFS Manager routes
  file operations to filesystem drivers, separately from physical block I/O.
  Decision: audit the DOS VM's logical volumes separately from native raw
  physical-disk nodes; keep the Windows 9x V86/IFS model.

The Open Group open() pages for Issues 7 and 8 returned HTTP 403; no behavior
is attributed to their unavailable contents. Use the directive's documented
EACCES refusal, already accepted by sectest's st_denied().

Repository comparison: `b4587a748` introduced the presence-only disk open
(`proc/posixpath.c:531` in that commit, baseline line 1475;
`proc/devnodes.c:19` explicitly said "for anyone"). `79fdc8ddb` added K-Q4
authorization to sector I/O, not open. `4b36eb08f`'s file-policy adapter deliberately leaves device authority
to k04. Integration 12 (`025d4cc07`) and 11b (`4f776c20c`) both retain the
same presence-only open at line 1475. This is a pre-existing admission gap,
not a permission check removed by the Beta merge.

Implementation decision: check a live retained subject at the shared resolved
PX_DISK open, using the disk lease's existing physical-system classification
under the namespace lock. Present managed disks and aliases deny every user
with EACCES; present data disks admit administrators; SYSTEM keeps its existing
access. Presence errors remain ENXIO. Admission grants no lease and does not
replace authorization at each I/O. Explicit kernel-internal PX_KERNEL opens
remain internal work; public entry points supply their actual subject.

Device namespace audit (valid access mode, live subject, present/available
hardware; S = Standard, G = Guest, A = administrator):

| Node / interface | S / G / A / SYSTEM at open | Enforcement and remaining operation checks |
| --- | --- | --- |
| `/dev/ata0` | EACCES / EACCES / EACCES / allow in an ordinary installed boot | `open_inner` -> `disk_node_open_locked` -> `storage_disk_open_locked`; `system_disk` protects disk 0 and its physical aliases outside Setup. |
| `/dev/ata1` | EACCES / EACCES / allow on data disk / allow | Same gate; A also gets EACCES if this slot holds C: or aliases the system disk. |
| `/dev/ata2` | EACCES / EACCES / allow on data disk / allow | Same gate, including a moved C: volume. |
| `/dev/ata3` | EACCES / EACCES / allow on data disk / allow | Same gate, including physical aliases. All four nodes keep ENXIO for absent hardware. |
| Partitions, CD, floppy, USB/raw media | No separate raw `/dev` node | Files go through mounted-volume policy. `/dev/media` handles the typed controls below. ATAPI slots are absent from the ATA raw namespace. |
| `/dev/media` | allow / allow / allow / allow, O_RDONLY | Public status, geometry, CD info; private format/convert/defrag/raw floppy snapshots require administrator at `media_devctl_subject` (system maintenance: retained-client SYSTEM broker). Volume scans use the separate checked recovery service. Local-session safe removal/CD audio/tray use remains available to S/G. No raw system-sector read command. |
| `/dev/net` | allow / allow / allow / allow, O_RDONLY | Copied public state/driver-package metadata; Setup identity query requires SYSTEM Setup and Setup boot in `net_devctl`. NETCTL mutations separately require administrator; sockets retain uid/session scope. No raw NIC-register node. |
| `/dev/comN`, `/dev/lptN` | all four subject roles admitted, subject to device leases | `com_device_open`/`lpt_device_open` reserve the device; logger/mouse/another owner can cause EBUSY. I/O/control requires a live local session or SYSTEM; serial mouse configuration requires administrator. These are port streams, not arbitrary port I/O. |
| `/dev/audio`, `/dev/mixer` | all four subject roles admitted, subject to stream/device availability | `device_open` and `audio_device_open`; capture/stream ownership stays enforced. Mixer mutation additionally requires the designated desktop or SYSTEM and the original control handle. |
| `/dev/null`, `/dev/console` | all four subject roles admitted | `device_open`; console user opens are write-only. No input-snooping or raw-hardware grant. |
| Physical memory / arbitrary I/O ports | No published node | `files_attach` constructs the complete synthetic namespace; `/dev/mem`, `/dev/kmem`, `/dev/port` fail ENOENT. No device mmap is supported. |

Only ATA data-node admission lacked the required role check. Public control
nodes deliberately authorize private commands at dispatch rather than refusing
their public opens. `DISK_GET_INFO` and `DISK_LEASE_STATE` command bodies remain
public copied queries; newly obtaining their raw descriptor now follows the
open gate. Public media inventory and stat are unaffected.

Alternate data paths were already closed to denied users:

- Native `read` on PX_DISK returns ESPIPE in `disk_byte_io`; positive-length,
  valid `pread`/`pwrite` requests reach `storage_disk_io`, which checks the
  actual issuer's administrator/SYSTEM identity and physical system disk.
  Open admission adds no cached authority; leases and writes remain unchanged.
- Native `ua_mmap` permits anonymous private mappings only. Win32 file opens
  share `px_open_as_locked`; Win32 file I/O rejects non-file disk nodes through
  `description_io_locked`, and file sections require PX_FILE. There is no
  alternate Win32 physical-disk adapter that returns system sectors.
- DOS host views are credential-bound and clamped to physical filesystem
  entries (`px_resolve_volume_subject_locked`), not the synthetic `/dev`
  namespace. Guest BIOS sector requests use `dosvm_file_disk`'s private
  logical-volume provider, never the host ATA disk. Managed absolute-sector
  calls stay refused by the existing security contract.

Host evidence: H05 completed all 1,151 functional assertions, including the
new four-role/all-slot open matrix, and its final resource accounting
(`heap=1 pages=0`, the fixture's expected baseline). LeakSanitizer then failed
its exit check because this sandbox prevents ptrace; the command failed and
is not a green sanitizer result. The unchanged sectest C model completed 84
records with zero failures and accepts the new EACCES result. Its sanitized
process also failed at exit. The policy census passed: 316 selectors in nine
families, three tests.

The complete security run attempted 134 tests (159 failed subtests, six
errors, one skip). 158 failed-subtest blocks contain the LeakSanitizer fatal
diagnostic; that does not establish completion of all their later functional
assertions. The remaining failure is the unchanged suite-wiring timeout check:
12 acc-install cases use 7,200 seconds against its 2,400-second ceiling. The
kernel host script passed the two heap-limit tests, then stopped at COM's
LeakSanitizer exit failure; later sections were not reached. Leak detection
was never disabled or weakened.

The implementation report at `build/codex/fx-rawdisk-report.md` records exact
commands, logs, lead decisions and remaining integration evidence. The lead
must rerun the sanitizer suites in a ptrace-capable environment, reconcile the
unrelated timeout check, and rerun acc-accounts before acceptance.
