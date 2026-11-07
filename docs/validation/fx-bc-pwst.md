## P2 and remaining-contract round

The owner authorizes completing emergency APM resume and the ST-14 interfaces
in this round. Windows 98 remains the behavior rule. Resource Kit
`wrkc24_4.htm` (Display Settings) requires refresh choices to follow monitor
capabilities and restoration on an unsupported selection. VBE 3.0 refresh
control is per mode, so Advanced must query the pending resolution/depth,
clear an incompatible pending rate when either changes, and requery before
Apply. Query failure refuses an explicit rate; adapter default remains valid.

Resource Kit `wrkc30_4.htm` (APM) describes firmware-controlled sleep and
preparation before acknowledging it. [Intel/Microsoft APM 1.2 §4.3.9 and
§4.6.8](https://intel-vintage-developer.eu5.org/IAL/POWERMGM/APMV12.PDF)
requires critical suspend acknowledgement within five seconds; it does not
make native device shutdown terminal. [Microsoft critical resume](https://learn.microsoft.com/en-us/windows/win32/power/pbt-apmresumecritical)
requires restoration after an unannounced suspension (network connections may
be lost). Current documentation's minimum-client table is not a replacement
for Windows 98 behavior. Separate reversible emergency preparation from the
forced-Off fence; keep the fence terminal and restore completed sleep stages
on the device worker, including work that finishes after the deadline.

Resource Kit `wrkc27_2.htm` (Backup and System Recovery) requires tape and
removable/network media, registry backup, and a minimal protected-mode Setup
environment followed by Backup restoration. The published
[QIC-113G](https://www.qic.org/html/standards/11x.x/qic113g.pdf) and
[QIC-122B](https://www.qic.org/html/standards/12x.x/qic122b.pdf) remain the
format references. Full system recovery must coordinate sealed registry,
ACCOUNT and ownership state; ordinary file copies cannot grant restore
permission. Interface and implementation evidence follows below.

# fx-bc pwst: power, storage and display

### P2 outcome and limits

The real-toolkit regression failed against the incoming implementation on
the explicit selected-mode assertion (800×600 queries 0x114, not the active
0x118). It now passes. Different depth/resolution invalidates a retained
incompatible rate; capability loss before or during the Apply inventory
refresh refuses an explicit timing before issuing a mode request.

Critical APM preparation now uses the DOS-display hold, VBE save, input and
reversible device coordinator on the owned worker. A distinct terminal fence
serves forced Off. The APM RESUME phase retries pending restoration without
reacknowledging firmware; native stages unwind in reverse, with ATA context
loss and resume-readiness failure handling. A provider fault requests owned
late cleanup. The original emergency fixture failed before the fix because
devices stayed terminally stopped. See the amendment in
[ACPI/APM design](../design/acpi-events-power.md#pwst-p2-amendment-reversible-critical-apm-suspend).
The historical terminal limitation below is superseded.

ST-14 now has a production broker machine-registry export and private,
host-tested capture/restore/media coordinators. The complete
[interface contract](../design/backup-recovery-contract.md) lists actual
production bindings still needed. No public ABI, kernel authority, Setup
rescue write permission, ACCOUNT credential exposure or tape device is
invented. These interfaces do **not** constitute complete System Recovery.
The existing QIC format work is unchanged.

Exact commands, results, default LeakSanitizer inspection blocks,
supplemental UBSan results, i686 compilation and frame review are recorded
in build/codex/fx-bc-pwst-report.md. No image, guest or hardware claim is made.

## Fix-round research decisions

The merge review's four P1 findings are reproducible contracts for this round.
[ACPI 6.4 §16.3/16.3.1](https://uefi.org/htmlspecs/ACPI_Spec_6_4_html/16_Waking_and_Sleeping/initialization.html)
permits S4 firmware to return in legacy mode: inspect SCI_EN and complete the
bounded ACPI_ENABLE handshake before wake AML/event restoration. SCI_EN is
hardware-owned; writing a saved PM1 control register does not enable ACPI.
Failure must retire the backend and finish the wake-vector lease without
running wake AML in legacy mode.

[VBE 3.0, refresh control and functions 02h/04h/0Bh](https://pdos.csail.mit.edu/6.828/2005/readings/hardware/vbe3.pdf)
requires the programmable clock and monitor limits to agree. Keep the validated
EDID request separately from the actual normalized rate for every restoration;
check unrounded horizontal/vertical frequencies and maximum pixel clock before
4F02. The range descriptor units/EDID 1.4 offsets and CVT clock precision are
cross-checked against upstream [Linux EDID records](https://github.com/torvalds/linux/blob/v6.12/include/drm/drm_edid.h)
and [EDID range handling](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/drm_edid.c).
A failed VBE save has not changed the display mode: recommit the saved desktop
mapping before releasing the framebuffer transaction. If DPMS entry and its
power-on rollback both fail, retain the transaction for a bounded wake retry.

Read-only Resource Kit checks: `wrkc30_4.htm`, Hibernate (manufacturer support
and restoration of the previous desktop); `wrkc24_4.htm`, display safeguards
and automatic return to the original rate. These reinforce the existing
capability gate and the requirement to restore the original scanout.

The audit also found that Control Panel saved the measured rate for Revert
and close rollback. A separate additive operation,
`CIUKI_DISPLAY_REFRESH_REQUEST` (7), uses the unchanged 92-byte copied refresh
record to expose the validated selection; operation 5 keeps its actual-rate
meaning. Control Panel captures this selection, verifies both selection and
normalized result, and persists/reverts the request. The SDK headers agree and
the new constant has a literal ABI-oracle row; no existing record grows.
Range checks deliberately use the published maximum clock without Linux's
legacy fuzz allowance, and include EDID 1.4 range offsets/CVT precision.

The four pre-fix regressions are recorded in
`build/codex/pwst-fix-{acpi,display,vbe}-red.log`; the additional real-toolkit
Revert regression is `pwst-fix-control-rounded-red.log`. These fail against
the uncommitted implementation that entered this fix round, before production
fixes were applied. The updated report distinguishes passing functional tests
from the required LeakSanitizer checks blocked by sandbox inspection.

### Transaction error-path audit

| Boundary reviewed | Restoration/error disposition |
| --- | --- |
| ACPI `enter_sleep`, `sleep_registers_enter`, FACS preparation/finish | PM1 values are restored for every successfully read bank; wake vectors finish on prep, entry, timeout, wake and ACPI-enable failures. S4 checks mode before wake AML; failed enable retires the provider, with no wake AML in legacy mode. S1/S3 preserve the specification's ACPI-mode assumption. Existing sleep errors latch further sleep unavailable. |
| x86 wake workspace/checkpoint, PCI/MTRR/PAT/FPU/debug/PIC/PIT | Allocation failure occurs before changing FACS; partial page-table allocation frees its page. Retained workspace is a boot-lifetime reservation. CPU/PCI restoration continues after an endpoint readback error and reports failure. Actual reset and chipset state remain physical qualification. |
| `acpi_sleep`, APM standby/critical resume and `power_source` | ACPI display, input and device stages unwind after every later refusal. Completed stages are reversed; device owners undo partial local entry. All ACPI device/input/video resumes are attempted even after another resume fails; failure removes the resume-ready capability. Ordinary APM standby uses reversible device entry; its older critical-emergency contract is terminal, as recorded below. Terminal shutdown is not treated as a reversible sleep. |
| Native device coordinator and ATA/add-in, USB, audio/EC, network, PS/2/firmware input boundaries | Prior stages roll back in reverse order, locks/worker holds are released, and failed restoration is latched or quarantined by the owner. ATA restores its selector/timing/device settings; USB validates port continuity; network/audio refuse an unproven restart. Existing host fault matrices cover these boundaries; no new hardware success is inferred. |
| Display set/preview, first-frame watchdog and hardware-check sweep | Mode/decode/inventory/commit failures restore within the still-open framebuffer transaction. Failed proof leaves scanout unavailable and avoids watchdog retry. All refresh snapshots now keep the request rather than the normalized measurement. |
| Delegated presentation and native SuperSavage/DOS fullscreen | Native aliases end before firmware fallback; failed restoration keeps quarantined ownership. Entry refusal/rollback, revoke, first-frame timeout, return and fallback preserve the validated selection. Native mode publication marks its temporary rate as default and restores the saved request/actual pair on return. |
| DPMS on/standby/off | A failed off call with a successful on rollback recommits the old framebuffer. If on rollback also fails, ownership remains suspended for explicit wake retry. Unsupported capability refusal is known to precede the set. Mapping failure also retains retry ownership. |
| Deep-sleep VBE save/restore | Failed save recommits the untouched desktop before ending/resuming grants and publishes the changed framebuffer generation; failed recommit latches sleep unavailable. Native failed-entry rollback also publishes its new mapping generation. Unsupported state saving uses mode/CRTC fallback. Restore/readback failure uses one bounded fallback; an unprovable final framebuffer stays unavailable, and repeated resume does not issue stale BIOS work. |
| Control Panel Keep/Revert/close/save failure | Request and measured state are distinct. Revert and close request the original validated selection; Keep checks selection and measured tolerance and persists the selection. Real-toolkit tests cover both rounded-rate returns. |
| VBE mode/pixel-clock/state firmware transactions | Query/range/readback failures revoke temporary aperture/callbacks and release healthy leases; execution faults retain only quarantined/recovery leases. H/V frequency products and maximum pixel clock are checked after normalization and before mode programming. The caller's returned rate changes only after complete success. |

The audit adds no panic path, ownership bypass, hardware-specific image or
sanitizer suppression. Unrestorable hardware state is reported as unavailable;
recommitting an unverified scanout is never used as proof of a successful wake.

**Historical APM emergency limitation, superseded by the P2 amendment above:**
`core/power_platform.c` explicitly specifies a terminal `quiesce_dma` service
shared with forced Off. Critical APM suspend uses it; `platform_resume` restores
PIC/PIT/RTC but deliberately reports native devices `stopped_until_reboot`.
The ordinary APM standby path instead uses `power_devices_suspend/resume`.
This is a pre-existing contract limitation, not a failure of the four reviewed
fixes or a hardware-only qualification item. Fully reversible critical APM
resume needs a lead amendment separating emergency suspend from the terminal
forced-Off fence; silently redefining the shared callback could resume devices
inside a forced shutdown. PW-6 remains partial for this boundary, alongside
the independent ST-14 blockers already recorded below.

## Research and implementation boundary

Read `AGENTS.md` and the complete `docs/directives/fx-bc.md` in this
worktree. The supplied directive has 31 lines and no appended amendment or
lead note. This lane covers PW-1/2/6/7/8, ST-8/10/11/12/14/15 and
DS-1/4/5/9. Host evidence is distinguished from firmware and hardware
qualification throughout. The Round 3 section supersedes earlier lists of
unimplemented items. ST-14's cross-service blockers remain explicit below.

Primary sources consulted before implementation:

* Owner's read-only Windows 98 Resource Kit, chapter 30,
  `wrkc30_4.htm`: ACPI gives power policy to the OS; APM retains firmware
  ownership. APM 1.2 requires a capability check before standby. Hibernate
  preserves memory on disk and restores programs/documents after power-on;
  its tab is offered only on supported machines. Power-button/lid actions
  and the resume password depend on capabilities.
* [Microsoft WM_POWERBROADCAST](https://learn.microsoft.com/en-us/windows/win32/power/wm-powerbroadcast):
  notifications describe suspend/resume and power status; they do not
  implement a suspend provider. The current page's XP-or-later support
  table is not evidence for removing the Windows 98 query/veto events.
* [Microsoft system sleeping states](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/system-sleeping-states):
  S3 loses CPU/chipset context; S4 requires a memory image and a loader
  restore path. Merely calling an ACPI entry function cannot supply them.
* Resource Kit chapter 10, `wrkc10_3.htm` and `wrkc10_5.htm`, Disk
  Defragmenter, Disk Cleanup, Using ScanDisk and Backup: the tools are
  available from System Tools; Defragmenter has drive selection, remembered
  settings, Pause and Stop; Thorough ScanDisk reads the surface in addition
  to checking metadata. Cleanup offers safe categories, rather than
  arbitrary system-file deletion. Maintenance tasks can run on a schedule.
  Differential Backup deliberately retains the full backup's file set;
  excluding subsequently created names is the documented Windows 98
  behaviour, not by itself a missing feature.
* Resource Kit `wrkc26_3.htm`: virtual memory is dynamic, can use a
  different hard disk, and accepts minimum/maximum sizes in kilobytes.
* Resource Kit `wrkc23_2.htm` and Appendix H: display settings include Web
  content and scalable colours/fonts/metrics.
* Resource Kit `wrkc24_3.htm`: adapter/monitor replacement is a real driver
  operation, and acceleration settings are also reachable from Advanced
  Display. Appendix H `wrkapph_3.htm` describes changing title, border,
  scrollbar and menu metrics through Appearance. Resource Kit
  `wrkc27_2.htm` distinguishes ordinary Backup from System Recovery's
  minimal protected-mode environment; the existing archive tool alone
  cannot be called complete System Recovery.
* [Microsoft WM_SYSCOMMAND](https://learn.microsoft.com/en-us/windows/win32/menurc/wm-syscommand):
  SC_MONITORPOWER uses -1/on, 1/low-power, 2/off. A software acceleration
  preference or firmware-default timing is not proof of arbitrary refresh
  programming or monitor power-off on hardware.

## Round 1 comparison and decisions (historical)

The following baseline describes Round 1. Round 2 below supersedes its
statements about missing KiB limits, live paging, intermediate acceleration,
Web content and conditional Cleanup removal.

Repository comparison: ScanDisk's `surface()` already reads system sectors
and data clusters and its host harness injects unreadable sectors. Its GUI,
however, calls that long operation on the event thread. Defragmenter,
Cleanup, Converter and Backup already have worker-backed Files controllers
but lack System Tools entry points. Maintenance Wizard refers to absent
`/bin/defrag`, `/bin/scandisk` and `/bin/cleanmgr` programs. Existing
power qualification refuses unsafe providers/devices; no new power
capability should be advertised without a functioning resume path.

Implementation decisions: reuse these engines and their existing durability
and capability gates. Add graphical entry points without copying entire
applications or introducing a second filesystem writer. Store Defragmenter
preferences per user. Keep pending disk work behind initial media discovery.
Move ScanDisk checking/logging to an owned worker; stop/close at a completed
drive boundary, since the current kernel call has no cancellable mid-drive
interface. Do not implement hibernation as shutdown or claim absent S3/S4
restore code as complete.

ST-15 drive selection reuses `storage_pagefile_bind()`, whose existing fixed
FAT, writable-volume and exclusive pagefile gates already accept a non-C:
drive (the disk-management host tests exercise D:). Persist a drive index in
the private performance-settings grammar; automatic mode continues to use
C:. Wait for the selected volume's deferred integrity gate and retain its
pagefile dependency. An absent, removable or read-only selected drive must
leave RAM-only commit and a diagnostic, rather than silently using a
different disk. Keep the existing memory limits and extent size unchanged;
kilobyte-sized partial extents need separate pagefile/pager qualification.

Resource Kit `wrkc26_5.htm`, Setting Graphics Compatibility Options,
describes a slider from Full to None plus intermediate driver-feature
restrictions. The current driver admission consumes a two-state
`system_perf.graphics` setting. Expose those two real choices with a slider
in both Graphics and Advanced Display, persisting through the existing
administrator service. Do not label an intermediate position as supported
without a corresponding driver operation mask.

## Round 1 evidence (historical)

Commands, results, frame review and outstanding requirements are recorded in
`build/codex/fx-bc-pwst-report.md`. This document and the inventory must not
be read as guest or hardware pass evidence.

Implemented host scope: four System Tools links and a drive chooser;
Defragmenter settings and unattended jobs; a responsive ScanDisk worker;
manual fixed-FAT swap-drive selection; and the existing None/Full policy
exposed through real sliders. The complete directive is still unmet. The
inventory retains partial/missing states for unsupported power transitions,
filesystem/Backup breadth, Active Desktop, historical font fidelity and
refresh/driver replacement. LeakSanitizer completion also remains open in
this sandbox; no detector was disabled to obtain a pass.

## Round 2 decisions (2026-11-06)

Resource Kit `wrkc26_3.htm` explicitly specifies kilobytes for the manual
minimum/maximum. Keep the existing 1 GiB backing-store limit and disk reserve,
accept KiB settings, round capacity down to whole 4 KiB pages, and permit a
partial last 16 MiB metadata extent. Retain parsing of old MiB settings.
A configured maximum must never admit or allocate slots above that maximum.

Resource Kit `wrkc26_5.htm` defines four acceleration positions: Full; disable
hardware cursor; disable cursor and unsafe blits/MMIO; None (DIB only).
Keep persisted 0=None and 1=Full compatible, add explicit Most and Basic
values, and apply restrictions at driver admission and cursor dispatch.
Basic conservatively uses software for all 2D operations on the currently
MMIO-based drivers. This is a real restriction, not a cosmetic slider notch.

[Microsoft IActiveDesktop](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nn-shlobj_core-iactivedesktop)
confirms that desktop Web items are managed with wallpaper and persisted
component positions. It is not enough to add a tab which only opens a browser.
[Microsoft WM_POWERBROADCAST](https://learn.microsoft.com/en-us/windows/win32/power/wm-powerbroadcast)
remains the notification reference; the Resource Kit retains Windows 98 veto
and firmware-capability semantics despite the modern API support table.

Cleanup decision: Resource Kit chapter 10 requires safe old-temporary-file
removal; [Microsoft DeleteFile](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-deletefilea)
documents refusal of open/mapped files without deletion sharing. The native
cleanup operation now adds stricter open-file exclusion and compares device,
inode, size, modification time, mode and attributes under one volume-writer
turn. POSIX unlink semantics remain unchanged for ordinary programs.

Power decision: [ACPI sleeping states, sections 16.1.1 and 16.1.4](https://uefi.org/htmlspecs/ACPI_Spec_6_4_html/16_Waking_and_Sleeping/sleeping-states.html)
explicitly preserves CPU/memory/chipset context for S1. Add a real S1 provider
using the existing reversible device barrier and a fixed power-button wake
source. S3 and S4BIOS both require an OS waking vector; S4BIOS is not a safe
shortcut around a missing CPU-context trampoline. Never advertise either
merely because `_S3`/`_S4` exists. The register ordering and wake cleanup are
compared with [upstream ACPICA hwsleep.c](https://github.com/acpica/acpica/blob/master/source/components/hardware/hwsleep.c).
The sleep register wait is bounded by executed reads, not elapsed wall time:
a machine may remain asleep for hours without executing any polling steps.

Display Web decision: Resource Kit `wrkc06_2.htm` permits Web URLs and local
HTML as desktop items and wallpaper. Use the existing NetSurf renderer in
native frameless desktop surfaces, below icons and normal windows; do not
write a second HTML engine. Store up to four component URLs and rectangles
in the user's ordinary desktop settings. Disabling Web or changing a
component closes its old surface and starts the new one. The trusted console,
saver and fullscreen gates continue to conceal all client surfaces.

Storage decisions: Cleanup recognizes only the current user's NetSurf `Cache`
subdirectory, separately from cookies, history, credentials and bookmarks.
The browser's existing disabled disk-cache policy is retained. An absent
cache therefore contributes zero bytes; it does not authorize deleting
unrelated browser state. All native candidate removal uses the conditional
operation described above.

Defragmenter: retain whole-file COW and its existing data/FAT/directory/reclaim
barriers. Pack already-contiguous files only toward lower free runs; when a
whole run is unavailable, accept a bounded set of free runs only if it strictly
reduces the file's run count. No in-place cluster overwrite is introduced.
Resource Kit `wrkc10_3.htm` remains the Windows 98 application-start reference.
[Microsoft's current defragmentation description](https://learn.microsoft.com/en-us/windows/win32/fileio/defragmenting-files)
corroborates moving other files to make room and renewing stale allocation
maps; its NT FSCTL interface is not treated as a Windows 98 implementation.

## Round 2 final implementation and limits

The new copied ABI records are `ciuki_file_remove` and
`ciuki_pager_status`; all fields, sizes, alignments and ABI constants have
literal oracle entries. The desktop Web style constants have compile-time
oracle checks. `scripts/gen_api_reference.py` regenerates the public record
documentation. No external code was vendored.

Virtual memory has KiB persistence, legacy MiB migration, page-aligned bounds
and a short final extent. The pager reserve uses actual allocation units.
The selected drive test reopens a 20 KiB file under a 13 KiB cap and proves
that only three pages remain. A zero minimum permits a live empty store;
an absent selected drive remains RAM-only without silently falling back.
The new query reports the actual active/quiesced/failed capacity rather than
presenting a saved preference as an active backing store.

Cleanup's new operation holds the existing writer reservation from identity
comparison through removal. File identity, length, modification time, mode
and attributes must match; existing opens, mappings, leases and protected
objects refuse deletion. The portable host VFS fallback checks the same
snapshot but is not atomic against foreign Linux processes. The production
native syscall has separate tests against FAT. An optional current-profile
NetSurf cache root is the only Internet category; no cookies, bookmarks or
history are candidates. NetSurf disk caching remains disabled by its existing
policy, so a missing cache is normal.

The native idle check is repeated after policy/creator-label resolution,
immediately before the FAT namespace transaction. Those resolutions can
yield; read-only opens do not take the writer turn. The transaction's busy
identity then excludes new opens through publication. Tests cover both
read/write and read-only existing descriptions.

Web components are rendered by the installed NetSurf port using normal
unprivileged surfaces. They remain below icons and ordinary windows and have
no task buttons; page input, exposure repaint and the trusted display gate
are exercised by the production desktop model. Control Panel persists up to
four per-user rectangles and URLs through Apply/Cancel and offers removal
and refresh. This implements HTML components, not Microsoft's ActiveX COM
binary interface or offline subscription engine. The port tests compile
current transport/clipboard code rather than trusting stale cached browser
SDK records. The full browser and OS image were not built.

Advanced Display's adapter button opens the existing driver-selection
workflow, with normal unsaved-display handling. Acceleration uses four real
operation restrictions; Basic is conservative software on current MMIO
drivers. No arbitrary refresh timing is fabricated from EDID capabilities.

The defragmenter's four publication barriers now also cover segmented
targets on FAT12/16/32. Source bytes are never overwritten before directory
publication. Allocation fails safely if temporary free space cannot improve
the chain. Directory moves and complete compaction without temporary space
need a different transaction and are not implemented.

Windows 98 FDISK does not require GPT, partition resize or dynamic disks;
those former inventory gaps are classified outside ST-8's reference
behaviour. Existing MBR/LBA28 create/delete/logical/active/FAT32 operations
remain subject to their existing system/busy protection and lead guest
qualification.

No lead answer is required for the behavior decisions above. The required
beta work is nevertheless incomplete: S3/S4 restore, add-in ATA restoration,
directory/application-wide defragmenter optimization, foreign boot conversion,
Microsoft Backup/tape/spanning/compression/coherent System Recovery and
arbitrary refresh programming remain unimplemented. Historical appearance
fidelity and hardware DPMS/power/monitor evidence also remain open. These are
reported as remaining implementation or qualification, not waived scope.

Exact sequential `nice -n 19` commands, outcomes, source citations, reviewed
frames and every inventory row's state are in the Round 2 section of
`build/codex/fx-bc-pwst-report.md`. Sanitizer options follow the repository
runners: filesystem and existing UI runners explicitly use
`ASAN_OPTIONS=detect_leaks=0`; scripts which require LSan keep it enabled and
are blocked at teardown under this sandbox's ptrace policy. No passing LSan
gate is claimed.

## Round 3 research decisions (2026-11-06)

The Resource Kit `wrkc30_4.htm` describes manufacturer-supported Hibernate.
ACPI 6.4 section 16.1.4 distinguishes S4BIOS, where firmware saves and restores
RAM, from OS-managed S4. Implement the former only with FACS S4BIOS support,
the FADT request byte, and a real x86 waking vector; never substitute S5.
S3 uses the same reset-to-protected-mode context restoration. The reference
for register ordering is [Linux's x86 wakeup assembly](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/arch/x86/realmode/rm/wakeup_asm.S)
and [ACPI sleeping states](https://uefi.org/htmlspecs/ACPI_Spec_6_4_html/16_Waking_and_Sleeping/sleeping-states.html).
The existing no-global-lock policy stays: only validated FACS waking-vector
fields may be written, with the previous values restored on return.

For refresh programming use [VESA VBE Core 3.0](https://pdos.csail.mit.edu/6.828/2005/readings/hardware/vbe3.pdf),
functions 02h and 0Bh: explicit CRTC totals/syncs, normalized pixel clock,
and D11 in the mode request. Read monitor limits and detailed timings from
validated EDID. A monitor timing alone does not establish adapter support;
VBE 2.0 and missing/invalid timings refuse explicit refresh. Use the existing
display transaction, repaint watchdog and confirmation rollback.

Directory relocation must preserve FAT's dot entries and the parent directory
entry across interruption. A subtree is copied with translated directory
references, then published through its existing parent entry; file payloads
stay shared only until the old unreachable directories are reclaimed.
For compaction with small free runs, a private FAT-link redo record must be
durable before changing a reachable predecessor link in either FAT copy.
Replay precedes the ordinary mount ownership scan. This follows the FAT
layout in [Microsoft FAT 1.03](https://www.pcjs.org/documents/papers/microsoft/MS_FAT_OVERVIEW_103-2000-12-06.pdf)
and the repository's existing atomic-sector/truthful-flush assumption.

Round 3 boot-conversion geometry decision: the source FAT16 limit remains
2 GiB/32 KiB clusters, as required by the Microsoft FAT specification and
Windows 98. The loader's former 8,192-record journal index was an artificial
32 KiB workspace limit. Store each validated target in 24 bits (source
sector numbers are below 2^22; 0xFFFFFF represents the partition-table
record), permitting 10,922 records in the same reserved 32 KiB. The existing
hardware-profile buffer remains at GS:8000..DFFF. No physical-memory limit
or loader handoff extent changes. Partitions may start at any LBA >=49,
including traditional LBA63, provided the independently validated native
48-sector loader fits before the partition. The canonical image stays LBA2048.

Round 3 foreign-loader decision: a system FAT16 conversion may install the
current native MBR/loader from protected `/System/Boot` templates, after the
normal destructive-change confirmation. Require the running system's
`System/VMM.ELF`, a valid template CRC/capability marker, an active first
primary partition and 48 consecutive zero sectors before the partition.
Stage the loader in those sectors, flush and verify it, then publish only
the MBR boot-code bytes in one sector. Preserve the disk signature and all
partition records. No existing nonzero boot-stage sector is overwritten.
The MBR carries its loader LBA in the four formerly padded bytes at offset
432; zero retains the old LBA1 meaning. Both stages remain bounded to the
BIOS-supported pre-partition extent. Opaque foreign boot configurations with
no staging space refuse before writing; no boot-code relocation is guessed.

## Round 3 implementation and host evidence

This section supersedes the Round 1/2 missing-implementation lists. It does
not claim guest, firmware or physical qualification.

ACPI now prefers a typed `_S3` over `_S1`. The wake page at physical 18000h
must fit BDA conventional memory, precede EBDA, be E820 RAM and already be
excluded from PMM. Its temporary page tables share the existing kernel high
mapping. `wake_entry.asm` restores paging, GDT/IDT, TSS/LDT and CPU registers;
the private C context preserves lazy FPU ownership, MTRR/PAT, debug registers,
TSC, PCI configuration, ELCR and PIC/PIT. Its distinct assembly basename
avoids clobbering `sleep.c` in the canonical builder. PCI restoration excludes
W1C Status and BIST fields, restores bridge windows before endpoints, and
checks identities before writing. Native driver resume restores chipset
state, ATA transfer/multiple/standby settings, add-in timing/clock registers,
PS/2 controller/mouse protocol and video state. Firmware input is paused at
a completed worker batch. The DOS display owner returns before the VBE save;
power inhibition lasts through restored scanout publication.

S4BIOS uses the same context and the firmware's memory-image/boot restore.
It requires `_S4`, FACS S4_BIOS_PRESENT, FADT S4BiosRequest and a valid wake
vector. Unsupported firmware offers no Hibernate tab/choice. Per-user enable,
shutdown, button/lid/alarm actions, veto and the existing trusted password
gate share the normal power pipeline. Missing/failed wake, vector preparation
and concurrent transitions refuse; an uncertain failure disables subsequent
sleep. Input/video resume and rollback failures latch the same unavailable state. [Linux i8042 resume](https://github.com/torvalds/linux/blob/v6.12/drivers/input/serio/i8042.c)
corroborates restoring controller configuration and reactivating the ports.
The ACPI fixture covers 358 cases; native power, PCI and PS/2 models and
Promise/HighPoint matrices pass. Reset instructions are compiled and linked
for i686; host models cannot execute a physical firmware reset.

Defragmenter now relocates complete directory subtrees with translated dot
and child links, publishes the parent last, and reclaims only old directory
clusters. Root directories stay pinned. Small-hole compaction moves one
cluster using a checksummed FAT-sector redo log. A read-only mount validates
and reads its overlay with zero writes; write enable applies it only after
the normal ownership proof. Every new write/flush cut under four persistence
models passes the independent FAT oracle and fsck: directory boundaries
101/101/112 and compaction boundaries 617/661/749 for FAT12/16/32. Existing
whole-file and segmented COW cases still pass. Startup profiles now also
record native/DOS data-file reads: first 16 distinct clusters in 30 seconds,
no writes, final-close queuing, existing bounded durable worker. Real
descriptor/VFS tests verify order, duplicate suppression and publication.
The existing ELF/PE dependency loader profiling remains.

The Converter's assembled loader is exercised by the existing host x86
instruction interpreter, without QEMU: LBA2048, LBA63, LBA4096 and a near-2 GiB
FAT16 source with more than 8192 redo records. Committed/partial replay and
corrupt-journal refusal pass. Foreign-loader installation passes 351
interruption boundaries and preserves disk ID/table and original nonzero
stages. The catalogue version 1 follows Resource Kit `wrkc10_2.htm` and
[Microsoft Windows 98 SE General.txt, KB234856](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/234/856.HTM):
six firmware hibernation files, System Commander >=3, PhDISK >=5 plus BIOS,
Disk Manager >=7.04 plus /L=0, Jaz Tools, SyQuest drivers and ASPIDISK >=4.01.
Unknown driver versions warn; old/unknown System Commander blocks. Registry
enumeration errors/overflow are incomplete scans and block conversion. No
application or firmware image is deleted automatically. The production
registry fixture verifies version boundaries and the blocking decision.

Refresh uses an exact validated EDID separate-sync, non-interlaced detailed
timing and VBE 3.0 4F0B normalized pixel clock/4F02 CRTC block. It checks
monitor vertical limits after normalization. VBE2 or a missing/incompatible
timing refuses explicit refresh; adapter default remains available. The
copied existing refresh record is input to additive operation 6, with the
literal ABI oracle entry and SDK wrapper. Advanced exposes the rates; the
same-mode preview, first-frame barrier, 15-second Keep/Revert, persistence,
close rollback, firmware refusal and delegated full-screen return retain the
original rate. Host kernel/protocol/toolkit tests pass. No arbitrary timing
synthesis or unqualified adapter register programming is implied.

## Round 3 Backup format and remaining service dependencies

Resource Kit `wrkc27_2.htm` requires QIC interchange, compression, supported
media and the minimal System Recovery environment; ordinary file restore
alone does not meet ST-14. The primary format references are
[QIC-113G](https://www.qic.org/html/standards/11x.x/qic113g.pdf),
[QIC-122B](https://www.qic.org/html/standards/12x.x/qic122b.pdf), and
[samuel/datarescue's Windows 95/98 parser and test writer](https://github.com/samuel/datarescue/tree/main/qic).
The Windows variant differs from generic QIC-113. A bounded C port implements
its VTBL/MDID, catalogue/inline records, QFA logical volumes, 29696-byte
segments, raw and QIC-122 compressed data. The QIC-122 published Appendix A
vector passes. Upstream synthetic Windows 95/98 raw/compressed archives are
produced independently by upstream Go helpers, with only the package name changed for the test CLI. Native compressed/raw
round trips, multi-segment files, deep directories, overwrite/cancel and
compression savings pass (200163 checks). This is independent-format host
evidence, not a run of Microsoft's Backup binary.

Restore validates the complete source before creating outputs, transcodes
to a synced CRC archive on the writable destination/profile volume, then
uses the existing staged restore. QIC has no per-file payload CRC: arbitrary
otherwise-valid bit changes cannot be detected without an external original
checksum. Password-protected sets and multi-cartridge continuation explicitly
refuse. A `.qic` output compresses by default; the UI checkbox and Terminal
FULLRAW select stored segments. `.cbk` retains its original CRC/differential
semantics. QIC scratch buffers are owned heap allocations; native compilation
enforces the 4 KiB frame limit. MIT notices are retained in `qic.NOTICE` and
`tests/host/qic_reference/NOTICE`, and the image recipe installs the notice.
No vendored source includes a `.c` file.

ST-14 remains blocked on these cross-owner interfaces, not on hardware-only
qualification:

1. The kernel's published media ABI has no sequential-tape record I/O,
   filemarks/position/rewind or authenticated media-exchange lease. The ATA
   packet path exposes optical/block media. Tape and multi-cartridge/media
   spanning require that storage transport and its change/identity rules;
   the Files archive engine cannot manufacture them.
2. `registry_protocol.h` exposes Checker LIST/BACKUP/RESTORE/FIX/DAILY/STATUS,
   with SYSTEM-owned local CRB files, but no authenticated immutable snapshot
   export/import stream. `user-security-contract.md` sections 3.3/3.4 also
   reserve accounts and ownership generations to ACCOUNT/kernel. A coherent
   machine recovery set needs a broker-owned snapshot and a coordinated
   account/owner-generation restore; ordinary Files reads cannot access or
   replace those sealed stores. Existing Registry Checker remains intact.
3. Setup's current rescue path explicitly permits ATA reads only; the frozen
   `setup_txn.h` contract installs/reformats and has no offline backup-restore
   transaction. Minimal System Recovery needs a lead-amended, authenticated
   destination/write lease and recovery entry, preserving the account/owner
   generation rules above. Running ordinary Backup as SYSTEM is not a
   substitute for that transaction.

These dependencies are not waived beta requirements. ST-14 stays partial.
The lead must supply/reconcile those security, storage and Setup contracts
before their client integration can be host-qualified. All other Round 3
implementations and exact commands/results are recorded in
`build/codex/fx-bc-pwst-report.md`. Reviewed real-toolkit frames cover the
refresh combo, Hibernate tab and QIC compression control. LeakSanitizer gates
that require ptrace remain blocked; no passing LSan result is claimed.

## Claude review and completion (2026-11-07)

Codex ran out of credit; Claude reviewed the uncommitted P2 round and fixed
three defects, each with a regression that fails on the P2 code.

1. **Apply refused unrelated display settings when the refresh query
   failed.** The first refresh check ran before the store-only path, so a
   failed capability query (or no known mode) with a stored rate blocked
   saving wallpaper, saver and appearance; reselecting the active
   resolution also dropped the active rate. The check now runs only for a
   changed mode/rate pair; the active pair is valid without a new query.
   Windows 98 validates refresh against the target mode (Resource Kit
   wrkc24_4.htm; VBE 3.0 refresh belongs to the requested mode) and never
   ties the other Display settings to it. Regression:
   `control_modes_test.c` `unchanged_refresh_store`.
2. **A refused reversible critical-APM preparation left devices running
   through the power transition and retired the provider.** APM 1.2 §4.3.9:
   critical suspend cannot be rejected, firmware suspends anyway. The worker
   now falls back to the terminal fence (the pre-P2 behaviour) after a
   proved unwind, reports the refusal as the emergency error, keeps the
   provider connected and reuses the fence for later cycles and forced Off.
   Only a failed unwind/restoration (`restore_error`) retires it.
   Regression: `power_platform_test.c` (fallback, reuse, failed-unwind
   retirement).
3. **The ST-14 registry export rotated ScanReg's backups.** It used
   `rc_backup`, which writes a new CRB and deletes the oldest of five
   recovery points per export. `rc_snapshot` builds the same CRB image in
   memory only (shared `crb_build` with `rc_backup`). Regression:
   `registry_checker_test.c` compares the backup list before/after BEGIN.
