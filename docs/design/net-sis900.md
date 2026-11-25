# SiS 900/7016 native network driver

The fx-netsis900 directive selects Linux v6.12
[sis900.c](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/sis/sis900.c)
and [sis900.h](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/sis/sis900.h).
The exact files and GPL notice are pinned in `third_party/linux-sis900/`.
The hardware-matrix SiS900 row and lane 14 identify this missing native
driver; graphics source pins in that matrix do not apply to this lane.

## Platform contract

Use the existing netif admission, registry, contiguous pinned DMA, INTx,
thread service, copied queues, timeout/quarantine and power lifecycle.
Match only Ethernet functions 1039:0900 and 1039:7016. BAR0 is a 256-byte
I/O aperture. Firmware-active engines are refused before any reset.
Do not add a scanner, network stack, public ABI, or panic path.

Preserve upstream serial EEPROM and MDIO waveforms, PHY identification,
isolation/selection, autonegotiation, ICS1893 and RTL8201 workarounds,
630 equalizer rules, EDB burst limits and revision-dependent backoff.
MAC sources are standalone EEPROM, 630E APC CMOS through the SiS ISA
bridge, 635 reload/filter registers, and 96x shared EEPROM arbitration.
APC access uses the sole native `fs_cmos_read` accessor, whose software
shadow restores the selector/NMI state (port 70h is not readable). A UP,
non-preemptible IF=0 transaction covers the temporary ISA-bridge mapping
and restores its original byte; inability to identify or enable the bridge
fails admission. No waits or scheduling occur inside that transaction.
Unlike Linux's random-address fallback, unreadable/invalid permanent
addresses fail closed under the existing CiukiOS MAC policy.

Hardware descriptors contain three 32-bit words, with upstream ownership
semantics: TX OWN transfers to the NIC; RX OWN transfers to the CPU.
Use eight RX/four TX slots and the existing seven-page pinned arena.
Payloads are copied into private buffers; no Linux skb allocation is
needed. Validate links, buffer addresses and lengths before copying.
Publish descriptors with DMA barriers. Strip the four-byte RX FCS;
software-pad short TX frames. Never reclaim buffers after an unproved stop.

Read-to-clear ISR handling only masks and publishes causes in INTx.
Thread service handles descriptors and checks TX deadlines even without
interrupts. Bus errors or invalid DMA metadata quarantine through netif.
Reset and stop waits are bounded and return errors. Suspend stops DMA
before disabling mastering; common resume reruns init and start, preserving
the selected receive mode. Full reset also proves that stopped DMA no
longer references the rings.

Receive mode uses upstream station/broadcast filtering and the 128/256-bit
multicast hash. The current netif has no multicast-list callback, so its
default accepts all multicast using upstream's ALLMULTI mode. A private
driver entry point supports a bounded exact multicast list for host
verification/future integration. Promiscuous mode uses the existing callback.
Configured forced media is not added to the public control interface;
10/100 half/full autonegotiation and carrier changes synchronize the MAC.

Linux registration, skb allocation, ethtool/ioctl and module management are
replaced by existing CiukiOS services. Hardware logic adaptations and every
source change are listed in `third_party/linux-sis900/PATCHES.md`.
Host register/DMA models must exercise production admission, serial
interfaces, bidirectional traffic, wrap, IRQ masking, errors, timeouts,
link loss, multicast, reset and suspend/resume. Hardware support remains
unqualified until exact-controller board/tester evidence; the matrix
reports no stock QEMU SiS900 device.

## Continuation: stop-proof and fault replay

Linux v6.12 `sis900_reset` accumulates the independent TX/RX reset-complete
bits across read-to-clear ISR samples. Host replay must deliver those bits
on separate reads, in either order; one completion alone must not permit
DMA reclamation. CiukiOS additionally requires command-register idle even
after both completions. Missing completion, persistent busy state or a
failed delay must terminate with an error and retain claims and pinned DMA.
Exercise these conditions through stop, suspend and resume as well as init.
Also replay corrupted TX metadata and cold cable-down recovery at all four
ordinary 10/100 half/full modes through the production worker seam.
