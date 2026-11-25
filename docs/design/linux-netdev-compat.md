# Linux network driver compatibility contract

Directive: `fx-netport`. This addition supersedes the translated-unit build
descriptions in `forcedeth-contract.md`, `rtl8169-port.md` and `net-sis900.md`
for all three integrated original-unit adapters. It does not change
hardware qualification or claim that preservation of a donor is compilation.

## Source and execution model

The donors are Linux **v6.12**: NVIDIA `forcedeth.c` (0.64), Realtek
`r8169_main.c`, `r8169_phy_config.c`, `r8169_firmware.c`, and SiS
`sis900.c`/`sis900.h`. Keep the pinned originals and their provenance intact.
Compile each complete unit through private headers; document every deliberate
source patch in the relevant `PATCHES.md`. The existing audio original-unit
adapters establish the integration pattern, not a network service ABI.

References consulted before implementation:

- [Linux v6.12 forcedeth](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/nvidia/forcedeth.c),
  especially probe/open/close, DMA rings, NAPI and timer cancellation.
- [Linux v6.12 r8169 MAC](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/realtek/r8169_main.c),
  [PHY configuration](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/realtek/r8169_phy_config.c),
  and [firmware interpreter](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/realtek/r8169_firmware.c).
- [Linux v6.12 SiS900](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/sis/sis900.c).
- [NAPI](https://docs.kernel.org/6.12/networking/napi.html): scheduling owns
  the instance until completion; disable prevents later polls; budget exhaustion
  retains scheduling. TX completion is permitted with an RX budget of zero.
- [DMA API](https://docs.kernel.org/6.12/core-api/dma-api-howto.html): CPU and
  bus addresses are distinct; coherent allocation still needs publication and
  consumption barriers. Unmapping does not itself prove stopped DMA.
- [RTL8111 datasheet](https://pccomponents.com/datasheets/RLTK-RTL8111.pdf),
  revision 1.2, and [RTL8168 datasheet](https://vminko.org/storage/micropc/specs/r8168.pdf).
  The former establishes an August 2004 first document release, but not a
  TxConfig-to-original-part mapping. A B-labelled XID cannot establish that
  mapping. Preserve that evidence distinction.

## Shared services and ownership

The private compatibility core belongs to the existing `netif` owner. It must
not scan PCI, acquire a second IRQ chain, introduce a second network stack,
export Linux symbols into the SDK, or call `panic()`. PCI configuration and
MMIO/I/O access use the owner's mocked or native services and claimed bounds.
MSI, MSI-X, unsupported offload, jumbo and wake features are not advertised.
Unsupported requests return errors, rather than successful service stubs.

The normal device mutex serializes probe/open, worker polls, transmit, receive
mode, link and power callbacks. The top half only reads/masks/acknowledges
causes and schedules work. Work and timer callbacks execute on the existing
network worker, outside hard IRQ context, with a bounded pass count. Cancel
revokes pending callbacks before storage can be released. Stop and suspend
disable scheduling, join the serialized callback execution, and require a
hardware stop proof before freeing any DMA-visible object. Faults retain
uncertain buffers, mappings and claims through existing quarantine.

`net_device` registration publishes one private owner and callback table.
`sk_buff` objects use bounded copied-frame storage with explicit headroom,
tailroom, length and lifetime. DMA mappings are tracked separately from CPU
pointers, including direction and extent. An RX consumer copies a complete
Ethernet frame before releasing its skb. TX busy retains the caller's skb;
accepted TX transfers ownership until completion. Invalid lengths, double
free/unmap, wrong direction, out-of-range DMA and queue overflow fail closed.
Ring depth and pinned-memory ceilings may not silently increase to Linux's
large desktop defaults; each original-unit adapter must state its settings.

NAPI instances start disabled, have exactly one scheduling owner, and are
polled only by the worker. An IRQ scheduling an already scheduled instance
does not create another callback. Completion releases ownership; a full
budget schedules another bounded worker pass. Disable and deletion revoke
polls. Deferred work/timer callbacks may reschedule themselves, but cannot
recurse synchronously or run after cancellation/removal.

The phylib/MII seam must preserve double-read latch-low link sampling,
autonegotiation restart/completion guards, speed/duplex/pause resolution,
reset and PHY suspend/resume, including upstream vendor recipes. A PHY read
failure is an error, not link-up. Firmware requests must use the native
firmware/file owner, validate names and sizes, preserve interpreter errors,
and release both firmware data and request records. Missing firmware fails
the requesting path; no binary firmware is bundled by this directive.

## Admission and validation

Use the donor PCI tables and exact XID ordering, including subsystem matches.
Admit every documented 1998–2004 entry; retain later families as absent in
the hardware ledger. Historical restorations need independently pinned
upstream evidence, with their source differences listed explicitly.

Required host evidence executes original code for mock PCI bring-up, ring
publication, TX/RX, interrupt deferral, link changes and suspend for each
family. Preserve the existing admission, stop-proof, corrupt-DMA, negotiation,
deadline and ownership regressions. Verify source hashes, production i686
compilation and symbol uniqueness with `nm`; compiling dead original units
beside the translated implementations does not fulfill the directive.
Host commands run sequentially with `nice -n 19`. The sandbox run uses the
explicitly authorized `ASAN_OPTIONS=detect_leaks=0`; the lead reruns leak
detection and the i386 H1 adapter outside the sandbox. No QEMU or image build
belongs to this implementer lane.

## Current implementation boundary

The production build compiles all required Linux translation units through the
private `netlinux/` service layer. The three `net_*.c` entry points are thin
native callback declarations; they contain no translated MAC implementation.
Boot binds the existing VFS firmware service before network enumeration.
The kernel network owner retains PCI discovery, claims, IRQ chaining, worker,
frame queues, power barrier and quarantine. Realtek selects its first nonzero MMIO BAR as upstream does: BAR1 on
legacy PCI, BAR2 on the PCIe fixture. A 64-bit window requires a zero upper
half on this 32-bit platform; missing/reserved/unaddressable BARs are refused
before claims, mappings or hardware callbacks.

Host models exercise the actual production framework, entry points and original
units for all eleven forcedeth identities, both SiS identities, Realtek MAC
01–06/11, TBI and supported PHYs. They cover attach, rings, traffic, deferred
IRQ, link, filtering, repeated power transitions, permanent address retention,
DMA faults and stop refusal. Historical translated implementations live only in
`tests/host/net/reference/`, preserving the earlier regression oracles; their
results are explicitly separate from evidence executing current production.
No hardware qualification follows from these host models.

## Round 2: remaining original translation units

The online v6.12 sources were checked again before extending the layer:
[forcedeth](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/net/ethernet/nvidia/forcedeth.c),
[Realtek MAC](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/net/ethernet/realtek/r8169_main.c),
[Realtek PHY](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/net/ethernet/realtek/r8169_phy_config.c),
and [PHY core](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/net/phy/phy-core.c).
The PHY page helpers must hold the serialized MDIO owner across page selection,
operation and restoration, preserve the first error, and restore even after an
operation fails. Original MAC helper calls must resolve to the original MAC
unit, never a successful placeholder. Unsupported MSI, fragmented/checksummed
frames and diagnostics must be refused at the private service boundary.
Forcedeth's default 512/256 rings exceed the existing arena: its generated
compiler input will use eight RX/four TX descriptors, with every substitution
recorded and hash checked. No new PCI admission follows from compilation alone.

The original Realtek MAC unit's only page allocation supplies RX packet
storage. At this seam it uses private 2 KiB receive-buffer records borrowed
from the existing arena (eight RX buffers, four shared TX/copied-RX buffers),
not additional physical pages. Generated source substitutions reduce the
rings and receive size and name that allocator explicitly; the compiler
checks its signature and the host checks DMA ownership. Streaming sync
validates the requested subrange before the original copy.

Early Realtek PHY service operations follow the exact v6.12
[realtek PHY table and callbacks](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/net/phy/realtek.c)
and generic C22 negotiation. Bind only explicitly implemented PHY identities;
a missing dedicated PHY returns `EUNATCH`. MAC-specific recipes execute the
complete `r8169_phy_config.c`. These private phylib services are glue, with
upstream register ordering recorded; they are not a second translated MAC.
Runtime autosuspend stays under the native power owner. Linux runtime-PM
references account active operations; a request for autonomous sleep is refused.
Optional absent clocks are represented as NULL, as Linux's optional-clock API
requires. Unsupported LED, EEE, offload and PCIe management are not advertised.

The firmware service follows the [Linux v6.12 request_firmware lifetime](https://docs.kernel.org/6.12/driver-api/firmware/request_firmware.html):
owned stable bytes, NULL output on failure, release after use, sleepable caller.
Its native binding uses the existing VFS and firmware folder owner, no embedded
payload or helper process. One image of at most 64 KiB can be retained per
owner. Donor private records larger than `KHEAP_MAX_REQUEST` use the existing
NORMAL/MM_NET page allocator, capped at 16 KiB per record and 64 KiB total
private records; the DMA arena remains seven pages. This is allocation of the
original records, not a change to the physical memory manager's limits.

The shared driver registration actively clears offload and jumbo features
through the original feature callback before publication. The existing netif
MMIO service supports 32-bit accesses only; the compatibility adapter performs
checked volatile byte/word accesses in the already claimed mapping for the
Realtek original API. Tests install private register callbacks and check narrow
transactions preserve neighboring bytes. No public net_io layout is changed.

## Round 3: native worker boundary

The v6.12 original handlers were compared again with the sources linked above.
SiS reads its interrupt status to clear it; forcedeth and Realtek acknowledge
with writes. A native top half must preserve those causes before returning,
mask the device and leave all original handlers to the serialized worker.
The private register service replays the saved causes exactly once to the
original handler. Original attempts to unmask during a worker pass are held
until the native owner explicitly unmasks. Deadline polling supplies RX/TX
service causes even if an interrupt or doorbell completion notification is lost.

Before an original handler, poll or transmit touches rings, validate descriptor
links, frame extents and bus addresses against the live private mapping records.
Malformed descriptors latch a fault and retain ownership. Stop first masks and
uses the original engine-stop/reset functions, then samples idle state before
the original close may unmap buffers. A timeout retains all private records and
the DMA arena for native quarantine. Disabling PCI mastering alone is never
treated as proof that an engine has stopped. Suspend closes and retires the
original rings; resume reprobes/reopens them so stale RX frames cannot cross
the transition. These callbacks are exercised both in the original-unit harness and through
the actual production network framework.

The original 2.6.20-rc7 MAC 01 record is restored as a distinct enum/table
entry, with a strict zero-pattern XID match rather than its old catch-all.
The commented v6.12 MAC 11 match is restored only after all active matches.
MAC and unchanged PHY configuration units share the generated enum header.
MAC 01 TBI has explicit TBICSR reset/negotiation/link operations and never
accesses copper MDIO. MAC 01 alone may bind an external generic C22 PHY;
other versions require an implemented dedicated identity. RTL generic PHY
selection preserves the 2.5G exclusion, page restoration and resume delay
from the v6.12 Realtek PHY source. MAC 11 must have a valid endpoint PCIe
capability; MSI and L1 are disabled on that endpoint, without bridge writes.

Timeout recovery permits one original close/open cycle per device lifetime,
after descriptor validation and engine idle proof. Failed proof retains all
DMA ownership. The operation has a 2 s deadline in addition to donor bounded
register/reset waits; a second stall faults. Original native queues and the
copied ingress queue are drained across recovery, and the bridge epoch is
advanced. Statistics are sampled before close and baselined after reopen.
Implicit Linux service scopes are keyed to the current kernel task in a
fixed two-entry table, so another NIC can sleep/run without stealing the
active context. No global mutex is held across firmware filesystem calls.
In native mode the inherited Linux spinlocks track critical scopes under the
device mutex without disabling host IRQs: the original handlers are workers,
so they cannot race a native top half over skb/ring state. Short explicit
PCI transactions and pending-cause publication retain actual IRQ exclusion.
Sleeping while an inherited spin scope is held remains an error.

## Round 3: production integration and historical identification

[Realtek RTL8169 Rev. 1.21](https://www.iitg.ac.in/asahu/cs421/RealTek.pdf)
(2002-03-27), section 6.8, identifies RTL8169 with all six HWVERID bits
(30:26 and 23) zero. Section 6.19 documents TBICSR reset and negotiation.
Together with the separately pinned historical upstream record, this supports
the strict non-B MAC 01 restoration without treating unknown XIDs as RTL8169.
The literal original PCI RTL8169/8110 family requirement is covered; the
previously noted original-2004-PCIe RTL8168/8111 mapping is still unproven and
is not inferred from MAC 11's B-labelled upstream name.

The service follows Linux v6.12 [permanent-address registration](https://github.com/torvalds/linux/blob/v6.12/net/core/dev.c#L10539)
by capturing `perm_addr` when the current address is permanent. This prevents
the original Realtek removal from restoring a zero address during native power
reprobe. Multicast records preserve the alignment required by original
forcedeth's word loads. A checksum-validated receive-mode cache occupies the
last 256 bytes of the existing descriptor page, outside coherent allocations;
it preserves multicast/promiscuous state across close/remove/probe without
another pinned page. Invalid state faults and retains the arena.

Realtek DMA counters accumulate modulo each hardware field width, including
64/32/16-bit rollover and missed RX. A timed-out counter dump retains DMA
ownership. Frames with ordinary wire errors are dropped/counted; malformed
ownership or descriptor extents quarantine. Linux jiffies comparisons retain
i686's signed 32-bit wrap semantics; timers convert relative delay into the
native owner's 64-bit epoch. A host regression crosses the 32-bit wrap.

The combined production network relocatable link includes the originals and
is audited for undefined services, forbidden allocation/FPU use, symbol
collisions and the unchanged 4 MiB reservation ceiling. Firmware/private
record caps are included in that ceiling. No SDK or public ABI changes.

Original v6.12 `rtl_init_one` selects the first MMIO resource rather than a
fixed index. The common claim path and private PCI/iomap services use the same
private selector, so a PCIe BAR2 cannot be silently replaced with BAR1. The
production framework covers both 64-bit BAR1 and BAR2 layouts, plus rejection
of absent MMIO, nonzero 64-bit upper halves and reserved memory types.

The 64 KiB private-record budget charges the allocator's real geometry: page
rounding for records above `KHEAP_MAX_REQUEST`, and heap class plus header for
smaller records. A regression fills the budget with sixteen minimally large
page allocations, refuses a seventeenth and releases every record. Payload
sizes alone would undercount the pages; the reservation proof includes this
bounded rounded cost.
