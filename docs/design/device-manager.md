# F2-41: read-only device inventory and Control Panel applets

Research checked on 2026-10-12 before implementation:

- [Microsoft Device Manager](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/using-device-manager)
  presents device classes, status and driver details through device Properties.
- [Linux PCI resource attributes](https://kernel.org/doc/html/v6.7/PCI/sysfs-pci.html)
  separate read-only IDs, class, IRQ and resource addresses from operations which
  enable hardware, map registers or remove devices.
- [Upstream PCI product IDs](https://github.com/pciutils/pciids/blob/master/pci.ids)
  identify the baseline chips. A small UI naming table does not confer driver support.
- [Linux x86 CPU identification](https://github.com/torvalds/linux/blob/master/arch/x86/kernel/cpu/common.c)
  checks supported CPUID leaves before reading extended brand strings.
- fx-ndis round 27 (2026-11-29): `struct ciuki_device_children` is a size-dispatched query of call 76 (version 1,
  7,920 bytes, no new call number): the caller names a PCI function; the kernel returns the children its WDM bus
  driver enumerated (IDs, device texts, CM_PROB_* problem, started, PnP flags, the bound child package). Device
  Manager lists the function as a System device named by the bus INF and each visible child under Network adapters
  (a driver bound) or "Other devices" (code 28), with a General/Details dialog ([user host](ndis-user-host.md),
  "Round 27").
- fx-ndis round 28 (2026-11-29): Remove on a child row removes the child's package (the removal request names the
  devnode: `struct ndp_removal`, function and kind); the child is stopped first (the function's Disable), the bus
  keeps running and the child returns as a device without a driver ([driver pack install](ndis-driver-pack-install.md),
  "Round 28").
- fx-aboutui (2026-11-19): version 3 of the call 76 record also carries the CPUID signature, the Intel Brand ID, the
  extended-function limit, the cache sizes (Intel function 2 descriptors, AMD `8000_0005h`/`8000_0006h`) and the build
  number; sources, the processor-name tables and what is not decoded are in
  [docs/validation/2026-11-19-aboutui-cpuid.md](../validation/2026-11-19-aboutui-cpuid.md), the layout in the
  fx-aboutui amendment of [execution-abi.md](execution-abi.md).

Repository comparison: registry.c retains read-only boot PCI configuration,
resource leases and generations. core/init.c retains activation results and
reasons. ATA's normal lookup hides quarantined devices, so inventory needs a
separate read-only accessor. No PCI BAR extents exist for unbound devices.
(fx-gpuplat round 5, gpu-platform-complete.md 14.10: the registry now sizes
every BAR once at enumeration and publishes the sizes with `pci_bar_bytes`;
the device manager's snapshot and refresh still never size a BAR. Round 6,
16.1: every function as Linux `pci_read_bases` does, the expansion ROM
included, with the resource flags published by `pci_bar_flags`.)
fs/fs_port.c owns native CMOS calendar reads (IRQ8 stays masked); its service is represented as rtc, without
reading CMOS during inventory queries.

Decision: call 76 copies a version-1, fixed-size snapshot, capped at 64 devices,
16 built-in drivers and 64 leases. Caller supplies version and size and the SDK
supplies the buffer extent. Invalid versions/extents return EINVAL; inaccessible
ranges return EFAULT before snapshot/copy. The entire output is zeroed, contains
no pointers, and all strings terminate. Truncation is explicit. Snapshot storage
is static, following call 70: the UP kernel does not preempt kernel code, and
snapshot/copy never sleeps. If IRQ quarantine changes the registry generation
while formatting, query retries once and returns EAGAIN if it changes again.
Registry fields are copied under a short IRQ lock;
formatting and CPUID run with interrupts restored. Refresh never probes ports,
sizes BARs, changes claims, retries activation or recovers quarantine.

Resources use start inclusive/end exclusive. A PCI BAR with unknown size has
end=start and the UNKNOWN_SIZE flag; it is displayed as a base address only.
Known extents come from retained registry claims. Matching an address alone
never proves a native driver is bound. AC97 binding uses the driver's retained
BDF; VBE framebuffer and legacy ATA are separate logical devices. Unbound PCI
functions retain firmware configuration and report that policy explicitly.
Activation sequence 0 means no ledger entry (core/loader initialization).
Generation 0 means an immutable boot inventory record without a registry claim.
Lease state is exposed separately from device status. Built-in drivers use the
kernel build ID rather than invented independent version numbers.

Control Panel starts in an icon folder. Opening an applet replaces the contents
of the same window; Back returns to the folder. System and device Properties
offer General/Hardware/Advanced tabs and General/Resources views, respectively. The existing
Display, Mouse, Keyboard, Sounds and Date & Time settings retain their behavior.
Network is reserved for F6. Power explains the existing Start > Shut Down flow;
power calls remain restricted to the desktop, which owns program closure and disk flushing.
Advanced edits serial logging for the next boot only, preserving other BOOT.CFG
tokens, respecting the loader's 127-byte ASCII limit and syncing the existing
file through the native VFS. The checkbox follows ciukldr/menu.inc: serial
logging defaults on and any serial=0 token latches it off. Saving rewrites all
serial tokens consistently. This write uses the existing native pwrite,
ftruncate and fsync calls, with best-effort rollback on an I/O error; it does
not promise an atomic replacement during power loss. Read/write/sync errors
are shown to the user.

Host tests and review renders are implementation evidence; the lead must qualify
call 76 and navigation in QEMU and on the T23 before integration.

Merge reconciliation (2026-10-12): main retains Display at call 74 and launch
records at call 75; DEVICES moves to the next free call, 76. The SDK derives
its raw call number from the shared ABI enum. The folder includes main's Adapter
page and System's display summary, and Display keeps its timed Keep/Revert
transaction. Sounds retains its event list, persisted enable switch, preview
and hardware test. Distinct widget IDs separate audio testing and System data.
The upstream PCI and Device Manager references above were rechecked for this
merge: inventory continues to read retained metadata only. NIC bindings use
main's retained net_count/net_get contexts under an IRQ lock; exact BDF and IDs
must match, and resources come from their owner leases. Unattempted adapters
keep firmware-first status; failed attempts expose their retained reason.

F1-42 USB extension (2026-10-13; [contract](usb-contract.md)): bus value 3
uses vendor/device as USB VID/PID, bus as host index, slot as address,
function as downstream port, subclass as parent record index+1 (zero for
root), and prog_if as low-speed flag. Stable IDs use 0x60000 + host*16 +
record slot. Record shape/version and the 16-driver limit are unchanged. One
aggregate usb-host entry covers controllers and HID devices. Both bus ID
databases are loaded on first lookup; no lookup causes USB enumeration or
controller access. Controller binding still requires exact retained PCI BDF
and IDs. Failed/disconnected devices keep their identity and reason.
