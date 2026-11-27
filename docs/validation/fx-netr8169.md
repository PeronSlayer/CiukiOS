# RTL8169/8110 PCI host evidence

Validation date: 2026-11-25 (`date -Is` checked before writing). Contract:
`docs/design/rtl8169-port.md`; source provenance and full adaptation inventory:
`third_party/linux-r8169-6.12/UPSTREAM.json` and `PATCHES.md`.

Production `net_r8169.c` binds Realtek 8169/8167 and only Linux v6.12 MAC
versions 02–06, copper. It uses the shared netif lifecycle, ownership,
interrupt chain, copied queues, statistics, bounded quarantine and power
barrier. The entire upstream r8169 source family is preserved unchanged;
the compiled port implements the early PCI base path, with adaptations and
unexposed Linux facilities itemized in PATCHES.md. This record does not
qualify removed MAC version 01, PCIe RTL8168/8111, rebadges or TBI/fiber.

Primary research links and resulting choices are in the contract. Additional
cross-check: [FreeBSD releng/14.2 descriptor status definitions](https://github.com/freebsd/freebsd-src/blob/releng/14.2/sys/dev/rl/if_rlreg.h#L674)
confirm early TX error-summary bit 23; no FreeBSD source was imported.
The [Linux PHY library](https://github.com/torvalds/linux/blob/v6.12/drivers/net/phy/phy_device.c)
provides the generic copper ability/autonegotiation and reset reference.

Run host jobs sequentially, with `nice -n 19`:

| Command | Result and boundary |
| --- | --- |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 bash tests/host/net/run.sh` | PASS, two upstream integrity tests and 1,956,234 production/model checks; ASan and UBSan, LSan excluded by sandbox instruction. |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B tests/host/lwip/run.py` | PASS, real-stack runtime and separate OTA netlog case; copied Ethernet TCP/UDP, DHCP/DNS/link recovery, resources and backpressure. |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B tests/host/lwip/run.py --kernel` | PASS, 97 translation units with production i686 flags, relocatable links and FPU/SIMD audit; network ceiling 3,117,056 < 4,194,304 bytes. This compiles target objects; it does not execute an i386 H1 adapter or build an image. |

The existing Device Manager C fixture also passed using its host-kernel
section's ASan/UBSan command, including r8169 in the bounded catalogue.
`nm` over all 97 target objects found no duplicate strong external symbols;
the adapter exports `net_r8169` once and its helpers remain private. The
session report `build/codex/netr8169-report.md` preserves exact commands,
hashes, skipped gates and the lead's rerun list.

The new register/DMA model covers all five XIDs and both PCI IDs; exact PHY
batches and SB paged write; Gigabyte/8211/B/C quirks; 10/100/1000 and link
loss; station/broadcast/all-multicast and explicit promiscuity; port widths,
DMA base ordering and mastering; RX/TX content, zero padding, FCS removal,
start/readback with ChipCmd.RxBufEmpty set independently of enable bits,
wrap/full rings; shared/missed IRQ; error/fragment/length drops; RX and TX
address/high-half/EOR corruption; TX timeout, system error, absence,
reset/MDIO/PHY-reset/delay failure; rejected PCI/XID/PHY/TBI/MAC, safe mode,
disabled profile, failed claims/allocation and active firmware; retained
claims/IRQ/DMA over two suspend/resume cycles without stale TX replay.

Remaining evidence: LSan and i386 H1 outside the sandbox; lead canonical
build/integration and acceptance; real copper boards for each claimed
revision, EEPROM autoload, PHY negotiation/cable loss, sustained traffic,
DMA/interrupt timing, error recovery and platform suspend/resume. There is
no stock RTL8169 QEMU device in the audited matrix; no QEMU device pass is
claimed. Record final image SHA-256 and board/tester logs before hardware
qualification. No memory availability measurements or image-runtime claims
are inferred from host object sizes.

## Round 2 (2026-11-25)

The Round 2 source state adds upstream-derived worker recovery for TX timeout
and PCI SYSErr; the exact early-chip hardware tally DMA/offset path; chip
MSI-mode disabling before INTx; and the mandatory SCd RxVlan interrupt-loss
workaround. The original sources/archive and their hashes are unchanged.
See `docs/design/rtl8169-port.md` for the contract written before these changes
and PATCHES.md for every adaptation. No public ABI/SDK layout changes.

| Exact command | Final result |
| --- | --- |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 bash tests/host/net/run.sh` | PASS: three source-integrity/layout tests; **1,987,100** model/framework checks under ASan/UBSan. |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B tests/host/lwip/run.py` | PASS: full real-stack regression and separate OTA netlog case (51 datagrams). Inherited Amendment 1.8 FIN-policy note remains outside this port's scope. |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B tests/host/lwip/run.py --kernel` | PASS: all 97 target units, relocatable link and FPU/SIMD audit; **3,121,152 < 4,194,304 bytes**, no allocation/ceiling changes. |
| Device Manager ASan/UBSan compile/run and `nm` audit (exact commands in session report) | PASS: inventory checks; no duplicate strong external symbol among the 97 target objects, `net_r8169` exported once; adapter imports only existing net, memory and compiler/runtime services. |
| `git diff --check` | PASS. |

Added model evidence: two successful resets per MAC revision for both TX
timeout and PCI error, exact status W1C with command/unrelated status
preserved, stopped-DMA proof before ring reuse, retained claims/IRQ/DMA/
generation/filter, pending traffic discarded, successful subsequent RX/TX,
and immediate fault-storm quarantine. Unproved reset, corrupted descriptors,
failed PCI acknowledgement and absent hardware retain pins. Hardware tally
checks cover all 64 bytes' field order/widths, high/commit/low/dump ordering,
no early CounterReset, nonzero boot baselines, 64-bit TX-error and 16-bit
missed-RX wrap, descriptor/tally reconciliation, nonblocking worker dumps,
completion/deadline and malformed address/timeout failures, final snapshot,
and rebaseline after two simulated power losses without inflated totals.
All five revisions clear chip MSI mode while preserving the 66 MHz bit;
the check runs on initial start, recovery and resume. SCd alone retains
RxVlan; stripped tagged frames are dropped without becoming native untagged
traffic, metadata is cleared, and subsequent ordinary RX succeeds. Invalid
metadata and unproved MSI disable fail closed.

No QEMU, image build, hardware qualification, LSan or H1 execution was run.
Those evidence boundaries and exact outside-sandbox reruns remain in the
session report. The archived Linux sources are not compiled as unchanged
Linux modules: the production early-PCI adaptation is compiled, while
firmware/LED/PCIe facilities that do not apply to MAC 02–06 remain source
provenance. The lead must review that source-port boundary before calling
the directive's whole-module requirement fulfilled.

## Round 3 (2026-11-25)

The upstream audit found and corrected the PHY reset cutoff and the missing
TX completion doorbell workaround. The adapter now allows 600 ms of PHY
reset, polls every 50 ms, waits a further 1 ms after completion, includes
ANRESTART with RESET and preserves unrelated advertisement/control bits.
PHYs without extended status receive no gigabit-register accesses. A partial
TX burst completion reissues one TxPoll for queued descriptors, matching
upstream `rtl_tx`. Contract and source decisions precede the implementation
in `docs/design/rtl8169-port.md`; PATCHES.md records each adaptation.

| Exact command | Final result |
| --- | --- |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 bash tests/host/net/run.sh` | PASS: four source-integrity/applicability tests and **2,034,005** checks under ASan/UBSan, including every earlier NIC/framework regression. |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B tests/host/lwip/run.py` | PASS: complete real-stack regression and separate OTA netlog case (51 datagrams); the inherited Amendment 1.8 FIN-policy note remains. |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B tests/host/lwip/run.py --kernel` | PASS: 97 target units, relocatable link, FPU/SIMD audit; **3,121,152 < 4,194,304 bytes**. |
| Device Manager ASan/UBSan compile/run and `nm` audit (exact commands in session report) | PASS: inventory suite and all 97 objects; one `net_r8169`, no duplicate strong symbols or new adapter platform-service interface. |
| `git diff --check` | PASS. |

The model now tests 0/150/500/600 ms reset completion on every admitted MAC,
the final retry, a permanently stuck reset and a 650 ms reset rejected at
600 ms with all pins retained. It enforces the post-reset settling interval
before ability/advertisement accesses. Restricted 10/100/gigabit abilities,
ANAR selector/unrelated-bit preservation, pause masking, CTRL1000 master
preferences and absence of gigabit-register access without extended status
are covered for all five revisions. Dropped burst doorbells with partial
DMA completion are exercised through repeated EOR wrap in IRQ and polling
modes with concurrent RX; the model checks one progress kick, no empty-ring
or no-completion kick, no duplicate TX, reset or error.

The source oracle also verifies firmware-free early chip entries, exact PHY
dispatch and the LED probe's MAC > 06 guard against the unchanged pinned
sources. Production still builds their documented netif adaptation, not
every original Linux translation unit. That literal continuation obligation
remains open; this record does not mark the lane complete. No other lane or
new service interface blocks the existing adaptation.

The complete publisher release remains unavailable through the shell's DNS.
The expected SHA-256 is now pinned separately in UPSTREAM.json from the
[publisher checksum list](https://cdn.kernel.org/pub/linux/kernel/v6.x/sha256sums.asc);
the full archive has not been downloaded or locally verified. The original
subset/archive and every original blob remain unchanged and verified.
LSan/H1, full integration, the canonical image/acceptance and real copper
board evidence remain with the lead. Exact external commands are in the
session report; no QEMU, image build, H1 or LSan execution is claimed here.

## Round 4 (2026-11-25)

The continuing upstream audit found overly broad masked PHY-ID admission
and a missing generic-PHY resume interval. The adapter now requires exactly
`001cc800`, `001cc910`, `001cc912` or `001cc913`. For `001cc800`, it preserves
upstream's page `0xa61`/register `0x13` discriminator and page-zero restore,
rejecting the 2.5G (`0x2000`) path rather than programming it as FE/GE.
MDIO selection/read/restore errors propagate, with page restoration attempted
after probe errors. Generic power-up waits 20 ms before the PHY batches on
admission and every resume; 8211/B/C retain their own callbacks.
Research, exact masks and the pre-implementation contract are in
`docs/design/rtl8169-port.md`; PATCHES.md records all adaptations. No upstream
byte/hash, ABI/SDK header, allocation or memory ceiling changed.

| Exact command | Final result |
| --- | --- |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 bash tests/host/net/run.sh` | PASS: **5** pinned-source/provenance/applicability tests and **2,102,811** production/model checks under ASan/UBSan, including all previous NIC/framework regressions. |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B tests/host/lwip/run.py` | PASS: full real-stack regression and separate OTA netlog case (51 datagrams); inherited Amendment 1.8 FIN-policy note remains. |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B tests/host/lwip/run.py --kernel` | PASS: 97 target units, production flags, relocatable link and FPU/SIMD audit; **3,121,152 < 4,194,304 bytes**. |
| Device Manager ASan/UBSan compile/run and `nm` audit (exact commands in session report) | PASS: complete inventory suite; no duplicate strong external symbols across the 97 target objects, one `net_r8169`, only existing platform imports. No vendored `.c` inclusion. |
| `git diff --check` | PASS for tracked changes. |

The new timing assertion fails against the pre-fix adapter. Final model
coverage checks all four exact PHYs on each MAC revision, ten nearby rejected
IDs, the correct discriminator bit with unrelated bits set, failure of each
probe MDIO operation during admission and resume, page restoration or
retained quarantine, two complete power replays per admitted identity, no
stale transmission and subsequent bidirectional traffic. Failed resumes
retain DMA/IRQ/claims/generation and never start the MAC.

The original Linux translation units are still not compiled. This remains
an open literal source-build obligation; the session report lists concrete
Linux networking, DMA/PCI, PHY, scheduling and control-service interfaces
that would be needed. No graphics-lane service currently blocks the existing
netif adaptation, and no successful no-op compatibility service was added.
The full publisher release archive is still absent; its expected hash stays
separate from the verified subset archive. This round does not mark the lane
complete or claim LSan/H1, QEMU, image or physical-board evidence. Exact
outside-sandbox LSan/H1/full-host and archive commands remain in the session
report. Real-board qualification still requires the lead's image SHA-256
and board/tester logs.
