# Generated platform changes

Immutable donor files have no edits. The following changes are applied only
to generated files by `src/kernel/drivers/netlinux/prepare_remaining.py`.
The exact old/new strings and their required occurrence counts are executable
in that recipe; a changed context fails preparation.

- `realtek/8139cp.c`: RX/TX ring sizes 64/64 become 8/4. The RX null-SKB
  assertion returns the completed-work count after faulting the owner; TX's
  null-SKB assertion faults and returns. The unexpected strings selector and
  statistics-count assertions fault and return. Reset exhaustion faults the
  owner as well as retaining the original error message.
- `natsemi/natsemi.c`: RX/TX ring sizes 32/16 become 8/4; TX queue limit 10
  becomes 4. The resume `hands_off` assertion faults, unlocks RTNL and returns
  `-EIO`. All five `NATSEMI_HW_TIMEOUT` exhaustion branches fault the owner.
  The DSP timeout also faults outside its optional logging predicate.
- `smsc/epic100.c`: RX/TX rings 256/256 become 8/4, TX queue limit 240
  becomes 4. No register or interrupt sequences are replaced.
- `via/via-velocity.c`: RX minimum/default 64/64 become 8/8, TX minimum/default
  16/64 become 4/4; the packed RX status clear becomes two typed 16-bit stores.
- `via/via-velocity.h`: the MIB clear and MIB flush busy loops use a bounded
  1000-microsecond platform wait, which faults on timeout or missing hardware.
  A failed flush returns from the query.

- `broadcom/b44.c`: pending RX/TX counts 200/511 become 4/3, retaining
  both 512-entry, 4096-byte descriptor tables. The wake threshold becomes 1.
  Null TX-SKB and missing PHY assertions fault and return with the correct
  return type; the ioctl failure unlocks its held lock. The bounded register
  wait faults on exhaustion. RX length and error flags are checked again
  after the existing late-DMA wait, before subtracting the four-byte CRC.
  This prevents a short length underflow and a late invalid length/flag.
  Both donor retirement paths recheck the latest hardware cursor against the
  posted window before dereferencing or retiring any entry; a cursor changing
  after the native guard faults rather than walking outside its live window.

Private glue supplies allocation alignment, bounded SKBs/DMA, serialized
callbacks, requested-mask reads while native IRQs are held masked, MII media
queries, and per-family descriptor/stop validation. All external services
use the existing `nlc_` namespace. Assertions introduce no panic path.

- `marvell/skge.c`: TX/RX counts 128/512 become 8/4, low-water mark becomes
  1 for the native linear-frame producer. Four assertions become typed fault
  returns. VPD ready/busy waits use bounded platform polling. PHY read/write
  exhaustion faults the owner. Every examined RX descriptor consumes NAPI
  budget, including malformed packets. The incorrect D-Link 1186:4302 row is
  removed, matching upstream d01103fdcb871fd83fd06ef5803d576507c6a801
  ([upstream stable mirror](https://cos.googlesource.com/third_party/kernel/+/f73c042724d95caab95b196b8603574ae32b825a)).
- `marvell/sky2.c`: RX LE count 1024 becomes 64, default pending RX becomes
  4, maximum/default TX pending become 15 and the minimum TX LE ring becomes
  16. The original shared status size formula consequently produces 64 or
  128 entries. Three BUG_ON assertions and the unknown-clock BUG become
  typed fault returns. TX completion must lie in the posted window. The
  Yukon-XL A0 port-reset loop is bounded. Both MDIO timeout/I/O branches fault
  the owner. Native restart work faults and retains resources before entering
  the independent donor whole-device restart; non-native donor code remains.
  Status ports/indices are checked before dereference, unknown opcodes fault,
  and an unexpected PHY2 interrupt on a single-port device fails closed.
  Every RX status consumes budget, including rejected packets. One producer
  snapshot bounds each poll; an unfinished snapshot stays scheduled. RX
  length is checked against the linear buffer and frame ceiling before copy.
  RX stop exhaustion faults. The zero-packet second-port statistics path
  returns before evaluating the private pointer of its absent netdevice.

Private Marvell services preserve byte/word MMIO and bounded VPD access.
No firmware path is added. MSI, Device Tree MAC overrides and non-linear
page allocation are unsupported and cannot report fabricated success.
Conservative DMI workarounds select 32-bit DMA and INTx without claiming an
SMBIOS match. Network-core activation starts sky2 queues after ndo_open.
Timer shutdown cancels future dispatch and suppresses rearm until setup.
The native root proves both port engines, prefetch units and status writer
stopped before the original close/remove callbacks can free DMA storage.

- `3com/3c509.c`: each receive loop examines at most eight frames; reject
  lengths outside the native frame bounds before allocation/copy. Discard
  completion has a bounded wait that faults and returns `-EIO` on exhaustion.
- `3com/3c515.c`: the PIO receive loop has the same budget and length bounds.
  Both EEPROM-ready exhaustion paths fault and return with the correct type.
  The private wrapper additionally bounds command completion. RX/TX ring
  counts 16/16 become 8/4, and embedded arrays become pointers into borrowed
  coherent storage. Both original descriptor algorithms remain intact.
  Descriptor receive work is bounded to one ring and cannot lap unrefilled
  entries; every examined payload is bounded before copy. Refilling and
  descriptor publication stop on a mapping fault. TX mapping faults return
  before linking a new descriptor; a late invalid hardware TX cursor faults
  and unlocks before any retirement changes.
- `8390/lib8390.c`: validate current/boundary pages before reading a card
  header, and use the native maximum frame length before copying payloads.
- `8390/ne.c`: reset exhaustion faults; TX remote-DMA completion exhaustion
  faults and returns before the donor reset/restart path.
- `natsemi/natsemi.c`: use an unsigned preamble bit mask and unsigned PHY-ID
  high words. External-PHY model tests exposed these three signed shifts
  under UBSan (the high-word expression appears twice).

The complete `lib8390.c` and `ne.c` share one private translation unit. Delayed
8390 entry points use `nlc_` names and preserve the generic core callbacks.
`nm` checks cover strong-symbol uniqueness across network and other libraries.
ISA native top halves mask sources; original worker handlers acknowledge them.
Shared PnP glue requires and verifies port/IRQ/DMA leases and configuration
readback, and restores configuration only after stop. Independent tests model
card FIFO/RAM, command windows, IRQ status and 8237 mask/mode writes. PIO TX
completion has a bounded native watchdog even after the donor consumes its SKB.

Private 8237 glue follows Intel's write-only register contract: mask the
leased cascade channel, program mode, then honor the donor's adjacent enable
request. No mask or shared read-clear status register is read. NIC engine
status supplies the stop predicate; configuration decode removal retains the
already established stop proof for subsequent lease release.

3c515 private DMA glue prefers a seven-page run from the existing 24-bit DMA
allocator and falls back to NORMAL memory with PIO selected if it fails.
No pool or memory limit grows. Coherent descriptors and SKB slots map only
within this owned arena. Legacy bidirectional maps transfer to CPU ownership
before SKB length/publication/free operations; queued CPU-owned buffers remain
addressable by the donor's diagnostic comparison. Fragment abort storage is
released only after stop proof. Native TX retirement publishes missing legacy
byte counters. Descriptor holes caused by SKB pressure remain CPU-owned and
are refilled as the copied queues drain. No address is a cast of a CPU pointer.
