# ISA NDIS orderly lifetime

The Windows 98 Resource Kit's Configuration Manager chapter
(`wrkc28_6.htm`, owner's read-only media) assigns resources before driver
start and repeats configuration when enumerators report changes.
Microsoft distinguishes [Windows 98/Me disable](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/stopping-a-device)
from later Windows removal: the former uses query-stop and stop.
[Resource rebalance](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/stopping-a-device-to-rebalance-resources)
queries, stops, releases resources and starts with the new assignment;
a refused query leaves the device operational.

Previously both a fault and a successful service stop entered
`ndis_host_stop`: all resources were quarantined, all backing retained,
and the native record could not prepare another image. That cannot
implement an ordinary ISA Disable/Enable or driver update.

`ndis_native_stop` has a separate ISA orderly path after Halt and the
bounded unload walk. Only a blocked host outside a syscall/callback can
enter it. It prevents further user dispatch, masks all assigned PIC lines
and 8237 channels, rejects ISA bus-master DMA without an independent idle
proof, removes every connected interrupt, revokes user mappings and cancels
deferred work. Before a sleeping firmware request, the CM reserves every
part of the original tuple outside the current claims. These additional
registry claims prevent a concurrent owner from acquiring an original IRQ,
DMA channel or decoded range between the ownership check and the final
fence. The linked reservation records are charged to MM_NET and have no
separate count limit. A collision rolls back unused reservations.

The enumerator restores the original tuple **inactive** and verifies that
state while the current and original resources stay claimed. Both IRQ/DMA
tuples are fenced again before any DMA pin is released. Restoring an
initially active tuple without this step could re-enable DMA after its
memory was freed. ISA PnP keeps activation zero; ACPI requires `_DIS` and
verified `_STA`; PnP BIOS clears the allocated resource payloads using its
dynamic current-node call. A firmware device which cannot be disabled is
retained for restart. A failed restore quarantines both sets of claims. No
resource can be reused on the basis of a driver's Halt return alone.

After those proofs, the worker retires the entered image and its export
drivers, unregisters the raw task and releases its address space backing.
Only then does `registry_quiesce` see a stopped host with no task, IRQ
handler or mapping; all claims quiesce before any is released. Failure
retains or quarantines uncertain resources. The fault path remains
unchanged. CM clears the active assignment only on successful retirement;
its durable ForcedConfig and the package's written settings survive an
ordinary stop.

The raw user-host attach predicate must recognize the ISA hardware
description rather than require a PCI resource descriptor. This is the
same private identity test already used by host admission.

The resource registry and IRQ chains copy owner names into their own
storage (`core/registry.c`, KM10.7.1). Native binding, ownership revalidation,
interrupt delivery and system-DMA reuse therefore compare complete owner
names, alongside their handle/generation/state checks. Pointer equality
incorrectly refused the real registry's copies; host fixtures now use
distinct storage for equal names.

Runtime veneer mapping follows the actual NT plus NDIS export count. With
201 NT and 184 NDIS veneers the old three-page mapping needed 12,576 bytes,
exceeding its 12,288-byte capacity. Preparation now rounds the actual
veneer bytes to pages and seals all fixed runtime pages. These bytes remain
inside the existing charged host reservation; no quota was raised.

Host models exercise successful release, restoration failure and the
no-partial-release condition. They do not establish original-driver,
real-mode PnP BIOS or physical DMA/interrupt evidence.

Firmware notification implementation, checked 2026-12-03:

- [ACPI 6.5 5.6.6, Device Object Notifications](https://uefi.org/specs/ACPI/6.5/05_ACPI_Software_Programming_Model.html#device-object-notifications)
  defines Bus Check (0), Device Check (1), Eject Request (3) and Device
  Check Light (4). The handler queues private CM work. It never waits for
  SYSTEM stop on the ACPI worker: resource restore itself waits for that
  worker. Failed enqueue retries checks; eject enqueue failure reports
  unsuccessful `_OST`, without ejecting hardware.
- [ACPI 6.5 6.2–6.3](https://uefi.org/specs/ACPI/6.5/06_Device_Configuration.html)
  supplies `_STA`, `_CRS`, `_PRS`, `_SRS`, `_DIS`, `_EDL`, `_EJD`, `_LCK`,
  `_EJ0` and `_OST`. Current resource caches are separate from immutable
  initial descriptors/status. Absent slots keep namespace handles and IDs;
  rewalks reuse IDs and append newly discovered children. Ejection follows
  driver quiescence, unlock, eject and status refresh. Cached dependency
  closure includes `_EDL`/`_EJD` and descendants; `_EDL` is refreshed before
  the request is queued. Remaining registry owners veto physical ejection.
  An affected present `_ADR` device without `_CRS` needs its bus's removal
  proof and is refused by this ISA-only path. Malformed dependencies and
  unavailable `_EJ0` are reported as actual failures.
  The eject worker invokes optional `_DCK(0)` before `_EJ0`, ignoring the
  undock return value as section 6.5.2 requires. Section 6.3.3 requires
  verifying disappearance after `_EJ0`: this path reads `_STA` and refuses
  success while Present remains set. A swallowed eject reports failure
  rather than publishing `_OST` success.
- The [original Plug and Play BIOS Specification 1.0A](https://www.osdever.net/documents/PNPBIOSSpecification-v1.0a.pdf),
  sections 4.4 and 4.6.1–4.6.2, defines the installation control event
  mechanism, Get Event (function 3), Send Message (function 4), the
  about-to-change event, and OK/ABORT. The original Intel publication is
  linked by the [UEFI Forum](https://uefi.org/acpi). The serialized real-mode
  broker implements the argument layouts. The NDIS service polls at a
  100 ms cadence, at most one Get Event per pass, only when BIOS enumeration
  owns the platform. Optional PNP_OS_ACTIVE refusal does not invalidate
  supported enumeration. CM must quiesce drivers before OK; a queue refusal
  sends ABORT. Changed/docking events schedule requery, and a configuration
  failure is delivered as failure even when BIOS AX carries its cause.
  Requery retains original node bytes and compatible IDs after disappearance;
  BIOS handle reuse with a different identity is contained.
  Before sending OK, current and original tuples are checked for remaining
  resource owners. Claimed, active, quiescing and quarantined claims veto;
  firmware, discovered and released descriptions do not. A claim outside
  every affected tuple does not veto. A matching native client must provide
  its own stop proof before docking can complete; until then the BIOS
  receives ABORT. `firmware_pnp_respond` returns 1 for this confirmed veto,
  0 for the requested reply, and negative errors for unconfirmed replies.
- [Upstream Linux pnpbios/core.c](https://kernel.googlesource.com/pub/scm/linux/kernel/git/mricon/linux/+/refs/heads/b4/docs-pgp-guide/drivers/pnp/pnpbios/core.c)
  (`pnpbios_disable_resources`, `pnpbios_zero_data_stream`) supplies the
  disable algorithm: retain allocated descriptor tags/lengths and clear
  payloads through EndTag, leaving possible/compatible streams intact;
  submit the current node. CiukiOS verifies the resulting empty assignment
  before releasing resources. NO_DISABLE and absent dynamic capability are
  real refusals. [Linux bioscalls.c](https://code.googlesource.com/linux/torvalds/linux/+/b8910630c967ffee582289451ddb5f9f19c26872/drivers/pnp/pnpbios/bioscalls.c)
  provides the comparison for BIOS word arguments and return codes.

The private boundary is `ndis_installed_firmware_notify(origin, source,
event)` returning whether work was queued, plus serialized firmware
requery/eject/restore-inactive operations. No public SDK or syscall layout
changes are involved. Original descriptor queries let the native stop path
guard every resource that restoration can briefly enable. Unsupported or
uncertain firmware operations keep claims held for restart.

The first eject host tests exposed an existing OSL zero-allocation defect.
The pinned ACPICA 20260930
`source/components/utilities/utcopy.c:AcpiUtCopyEsimpleToIsimple` allocates
the external buffer's exact length and requires a non-NULL allocation.
[Linux `acpi_evaluate_ost`](https://code.googlesource.com/linux/torvalds/linux/+/69ffab9b9e698248cbb4042e47f82afb00dc1bb4/drivers/acpi/utils.c)
supplies NULL/zero for absent optional status data;
[Linux slab.h](https://linux.googlesource.com/linux/kernel/git/torvalds/linux/+/e96493229a6399e902062213c6381162464cdd50/include/linux/slab.h)
defines a non-NULL freeable zero-size allocation result. CiukiOS now
accounts and allocates one byte for a zero-byte OSL allocation, retaining
the firmware argument's true zero length. Both allocator variants and real
AML `_OST` execution are covered by the host tests.

Terminal shutdown integration, checked 2026-12-03:

[Microsoft's desktop ADAPTER_SHUTDOWN_HANDLER contract](https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff550533(v=vs.85))
calls the registered routine on system shutdown, at PASSIVE_LEVEL for an
ordinary user request. It distinguishes this callback from Halt and from
power-state transitions. The repository had a miniport shutdown scheduler
but no terminal caller; its suspend notification could not supply this
distinction. The private native shutdown entry is therefore called before
the network fence in both terminal power barriers. The reversible standby
transaction does not call it. Foreign callbacks retain their ordinary host
deadline and containment; a callback return alone does not release device
claims or establish DMA idle. The native entry records each issued callback
so a repeated terminal barrier cannot invoke it twice.
