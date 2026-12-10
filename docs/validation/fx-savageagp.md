# fx-savageagp: Savage 3D command transport and AGP like upstream

Directive: fx-savageagp (`docs/directives/fx-savageagp.md`, in git history) (owner 2026-11-21,
"Fai funzionare anche DMA E AGP"). Record written 2026-11-21 (date taken
with `date`). Worktree `wt/savageagp` on `c7a0faa45`. Host evidence only:
no QEMU, image build or hardware run. The lead runs the trial machine
(section 7). Private trial logs were read in place; only record fields are
quoted.

## 1. Sources

Vendored, hash-checked trees unless a URL is given.

- **xf86-video-savage 2.3.9** (`third_party/xf86-video-savage-2.3.9/upstream`):
  - `src/savage_driver.c`:
    - 1577-1612: DMA mode; 1598-1602 "DMA is not supported on
      SuperSavages", CommandDMA = VertexDMA = FALSE.
    - 1615-1666: agpMode `SAVAGE_DEFAULT_AGP_MODE` (1), agpSize 16 MB.
    - 1903-1946: 128 KiB COB, cobIndex 2,
      bciThresholdHi = cobSize/4 + 32 - 2560.
    - 3277-3300: DRI needs tiling and the COB.
  - `ChangeLog` 1758-1763, commit 4629f974 (Felix Kuehling, 2005-04-14):
    "User reports indicate that both command and vertex DMA on
    SuperSavages lock up the engine. Disabling DMA on SuperSavages until
    someone figures out how to make it work."
    ([gitlab](https://gitlab.freedesktop.org/xorg/driver/xf86-video-savage/-/commit/4629f974734368bc354bbccaec80b72ec10a66a2)).
  - `src/savage_accel.c` 154-195, `SavageInitialize2DEngine` for
    S3_SUPERSAVAGE:
    - MM48C14 = `(cobOffset >> 11) | (cobIndex << 29)`;
    - MM48C10 = the thresholds;
    - MM48C0C = shadow page | 1 only with ShadowStatus;
    - MM48C18 |= 0Ch (0Eh with ShadowStatus).
  - `src/savage_dri.c`:
    - 362-395 `SAVAGESetAgpMode`;
    - 397-475 `SAVAGEDRIAgpInit` (acquire, mode, alloc 16 MB, bind at 0;
      without command/vertex DMA or AGPforXv the texture map is the whole
      allocation);
    - 649-686: ShadowStatus enabled by default for DRI, a DRM_CONSISTENT
      status page in system memory;
    - 740-776 `SAVAGEDRIKernelInit`: cob_size, thresholds, dma_type,
      agp_textures_offset.
  - `man/savage.man` 196-250: AGPMode, AGPSize, DmaMode, DmaType and
    BusType. DmaMode reads: "Which DMA mode is actually used in the end
    also depends on the DRM version (only >= 2.4.0 supports command DMA)
    and the hardware (Savage3D/MX/IX doesn't support command DMA)."
    No register writes for a Savage-side AGP or BIU control exist in the
    DDX or the DRM: AGP texturing needs only the AGP command register
    (agpgart) and texture addresses with location bit 0.
- **Mesa 7.11.2** savage (`third_party/mesa-7.11.2/src/mesa/drivers/dri/savage`):
  - `savage_xmesa.c` 506-507:
    `if (!savageScreen->bufs || savageScreen->chipset == S3_SUPERSAVAGE) imesa->enable_vdma = GL_FALSE;`.
    Mesa commit 66b48d6d (2005-02-05), "Disable vertex DMA on
    SuperSavages"
    ([gitlab](https://gitlab.freedesktop.org/mesa/mesa/-/commit/66b48d6df6a586be57a9e442410b1ec90d58019e)).
  - `savagetex.c`:
    - 999-1068: every upload waits for the heap's event or for idle
      (`WAIT_IDLE_EMPTY_LOCKED`);
    - 1391-1393: texAddr | 2, | 1 for the AGP heap.
  - `savageioctl.c` 440-474: one frame in flight.
- **Linux v6.1.100** savage DRM (`third_party/linux-savage-drm`):
  - `savage_bci.c`:
    - 103-121 `savage_bci_wait_fifo_s4`: poll ALT_STATUS_WORD0 with
      `udelay(1)`, return as soon as used <= cob_size + 32 - n;
    - 158-174 `savage_bci_wait_event_reg`;
    - 523-556 `savage_fake_dma_flush`;
    - 761-816: command DMA is refused only on Savage3D/MX/IX; without a
      command DMA map the driver "falls back to faked command DMA";
    - 857-878: the status-word waits without a shadow status page;
    - 561-574 `savage_driver_load`: `pci_set_master`.
- **Linux v6.1.100** PCI core, from the stable mirror
  `raw.githubusercontent.com/gregkh/linux/v6.1.100/` (git.kernel.org refused
  automated fetches):
  - `drivers/pci/pci.c` 1989-2009 `pci_enable_bridge` (enable every
    upstream bridge, then `pci_set_master` on it);
  - 2011-2044 `pci_enable_device_flags` (calls `pci_enable_bridge` on
    `pci_upstream_bridge(dev)` before the device's own resources);
  - 4419-4434 `__pci_set_master`; 4456-4471 `pcibios_set_master`;
  - `drivers/pci/probe.c` 399-512: the bridge windows;
  - `drivers/gpu/drm/drm_pci.c` `drm_legacy_get_pci_dev`
    (`pci_enable_device(pdev)` for every legacy DRM driver, savage
    included);
  - `include/linux/pci.h` `pci_upstream_bridge`.
- **Linux v6.1.100** agpgart (`third_party/linux-agpgart`):
  - `intel-agp.c` 353-378 `intel_830mp_configure`, 82-88
    `intel_8xx_tlbflush`;
  - `generic.c` 1025-1101 `agp_generic_insert_memory` (cache flush on
    first bind, entries, posting read, TLB flush).
- **S3 Savage4 Hardware Reference** (April 1999,
  [vgamuseum.info](https://vgamuseum.info/images/doc/s3/savage4_hw_ref.pdf)),
  section 6.2: AGP 2.0 master, "Up to 32 outstanding AGP requests",
  "Master read for 3D textures in system memory". No public SuperSavage or
  BCI register document was found; the status-word bits come from the
  driver code (`savage_regs.h`: idle-empty = `(ALT_STATUS_WORD0 & 0x00e1ffff)
  == 0x00e00000`).
- **Windows 98 Resource Kit** (`build/rskt`):
  - chapter 26, "Setting Graphics Compatibility Options" (`wrkc26_5.htm`):
    "graphics hardware acceleration features can be turned off when
    system performance indicates incompatibility problems ... so that the
    computer can still be used if there is a problem with the display
    adapter";
  - chapter 24, "Changing Hardware Acceleration Settings" (`wrkc24_3.htm`).
  - The Resource Kit has no AGP texture rule beyond this. The fallback in
    section 4 is the CiukiOS form of turning the feature off after trouble.
- **Reference frame rates.** No measured Quake III figure for a SuperSavage
  IX or IX/C was found under Windows or Linux. The closest published figures:

  | Chip | Machine | Driver | Mode | fps | Source |
  | --- | --- | --- | --- | --- | --- |
  | SuperSavage (S3 projection) | - | - | 800x600 | 40-50, against about 30 for Savage MX/IX | [AnandTech 2001-03-14](https://web.archive.org/web/20240907223654/https://www.anandtech.com/print/736/) |
  | Savage IX 8 MB | ThinkPad T22, PIII 900 | Windows XP IBM 7.90.50 | 640x480 timedemo | 74 | [thinkpads.com forum, 2007](https://web.archive.org/web/20230421103201/https://forum.thinkpads.com/viewtopic.php?t=38684) |
  | Savage IX 8 MB | same thread | Linux xorg | in play | "10-30 fps" lower than the XP drivers | same thread |
  | SuperSavage IX/C | T23 | Linux Mesa savage DRI ("AGP 1x") | glxgears | 485 | [debian-x 2013-06](https://lists.debian.org/debian-x/2013/06/msg00228.html) |

  **Target:** Quake III timedemo at 640x480x16 of 40 fps or more on the
  trial machine. This is S3's own SuperSavage projection, and the Savage
  IX's 74 fps on Windows XP less the 10-30 fps its users report for the
  Linux Mesa path. Boot 48 measured 12-17 fps.

## 2. DMA (directive item 1)

| Source | Command DMA on SuperSavage | Vertex DMA on SuperSavage |
| --- | --- | --- |
| xf86-video-savage 2.3.9 savage_driver.c 1598-1602 (commit 4629f97) | off ("lock up the engine") | off |
| Mesa 7.11.2 savage_xmesa.c 506-507 (commit 66b48d6d) | - | off |
| Linux savage DRM savage_bci.c 761-816 | refused only for Savage3D/MX/IX; the DDX never asks for it on SuperSavage, so the DRM takes the faked DMA (797-815) | needs DMA buffers, which SAVAGEDRIBuffersInit allocates only with VertexDMA |
| S3 documentation | not public | not public |

No upstream enables either path for this chip, so nothing is ported. The
faked DMA stays (`mesa_drm.c`: the Linux verifier stages the pages, and
the owner writes them into the BCI exactly as `savage_fake_dma_flush`).
Records now name it: `[3d] queue ... transport=fake-dma ... dma=0` and
`[3d] mesa cost transport=fake-dma` (formerly `transport=pio`).

## 3. Transport speed (directive item 2)

### Evidence, boot 48 (`d44cde08`, agp=0, read in place)

| Phase | frames/s | `[3d] driver fifo_wait_us` | `[3d] sleep fifo_sleeps / sleep_us` | `[3d] queue fifo_avg` | `[3d] gpu` | `[3d] cpu game_us` |
| --- | --- | --- | --- | --- | --- | --- |
| Menu, client 1 (561 frames, 7345124 words: 13093 words a frame) | 24 | 714090-748102 | 724-727 / 734120-746032 | 24073-24976 | busy_us = pending_us = window, bound=gpu | 183391-188029 |
| Match, client 2 (9784 frames, 848998495 words: 86773 words a frame) | 12-18 | 0-20798 | 0-19 | 644-8829 | busy 117033-337676 of 1 s, bound=cpu | 585693-614585 |

- **Menu.** The queue was never seen empty in those seconds: `busy_us`
  (time proven to hold work) equals the window. Only this CPU adds words,
  so a count that is still non-zero after a sleep proves the engine had
  work for the whole sleep. The fx-q3disp FIFO sleeps therefore did not
  idle the engine there. The engine took about 42 ms for each 13k-word
  menu frame: the GPU bounds the menu.
- **Match.** The game thread used 585-614 ms of CPU a second, the display
  worker about 150 ms, and the FIFO wait was nearly zero. The match is
  bound by the CPU in the game process (Quake III plus Mesa's software
  T&L), not by the transport. The 40 fps target is not reachable through
  the transport (section 8).
- **The fx-q3disp rule that could idle the engine** was in the event and
  idle waits: 200 us of polling, then a sleep of whole ticks whatever the
  engine still held. Mesa waits for idle before every texture upload, so
  a level load is batch, wait, upload, batch. A batch that completes
  0.2 ms into a tick leaves the engine idle for the rest of it. In the
  timed model this cost 32 % (below).

### Change (`src/kernel/drivers/video/s3savage/owner.c`)

- **FIFO credit is Linux's `savage_bci_wait_fifo_s4`.** The wait returns as
  soon as the words fit (used <= cob_size + 32 - n). The fx-q3disp
  low-water mark (refill only from half the COB, at most 50 ms) is gone.
  The COB size and thresholds stay as the DDX programs them: 128 KiB,
  index 2, threshold_hi 30240, all upstream code.
- **Feed rule.** A runtime job sleeps a tick only while the words the status
  word shows queued cover two ticks at the fastest drain rate measured
  (`feed_covers_sleep`). Otherwise it polls every 5 us as Linux does,
  with the existing presenter-yield slices. This applies to the FIFO
  credit wait, the ring-event wait (one status-word read per iteration
  besides the event tag) and the final idle wait. The drain rate is
  measured from the status word. It counts the entries consumed between
  reads, over at least half a tick, only across pure drain: the queue seen
  non-empty at both reads and no word written in between. The rate is then
  the engine's own, never the CPU's write rate. Any status read outside a
  runtime job restarts the accounting.
  The rate is the maximum of the current and the previous one-second
  window. The tick is the measured sleep length.
- **Real GPU-idle measurement.** Every status read of a runtime 3D wait is
  classified by the hardware status word:
  - `busy`: an engine idle bit clear;
  - `queued`: entries queued but every engine idle;
  - `idle`: WaitIdleEmpty4.

  Every sleep is audited by the read that follows it. Words still queued,
  or an engine busy, mean the sleep was fed. An idle, empty engine means
  a starved sleep, charged with its length as an upper bound.
- **New periodic record, one per Mesa client second:**
  `[3d] feed pid= busy= queued= idle= fed_sleeps= starved_sleeps= starve_us= drain_wpms= tick_us= frozen= side=`.
  The `side=` values are:
  - `sleep`: the sleeps may have idled the engine for 5 % of the second or
    more;
  - `stall`: most reads saw work queued with every engine idle;
  - `gpu`, `cpu` or `mixed` otherwise, as `[3d] gpu bound=`.
- **Stall detection.** Before the CR66 reset of a hung 3D job, a
  `[accel] savage feed-stop status= queued= frozen= unchanged_us= consumed_ago_us= drain_wpms= agp=`
  line says whether the status word was frozen (entries queued or an
  engine busy, unchanged for at least 100 ms) and whether the AGP heap was
  bound. The existing `3d-hang` line, the qualified reset (X.Org
  `SavageGEReset` through the DDX) and the quarantine follow unchanged.

### Model figures (`tests/host/savage_cob_test.c`, production `owner.c`)

These are model results, not hardware measurements.

| Case | Before (HEAD owner.c) | After |
| --- | --- | --- |
| Upload-sync: 40 batches of 8 surfaces (about 1.9 ms engine each), each followed by the idle wait and a 0.3 ms CPU upload; polling reference 89896 us | 118616 us with sleeps (+32 %) | 90016 us (+0.1 %), 0 starved sleeps |
| GPU-bound 90 ms frames: frame / display-worker poll (polling reference 93002 us) | (fx-q3disp) | 93081 us / 18974 us of a 1675339 us window |
| Trial-like 45 ms GPU, 20 ms CPU (polling 48001 us) | (fx-q3disp) | 47976 us / 6335 us |
| Fence-bound 30 ms (polling 33001 us) | (fx-q3disp) | 32970 us / 5841 us |
| CPU-bound | 74348 us, no sleep | 74348 us, no sleep |
| A GPU that never drains, from a fresh engine | contained at the 3D bound, with sleeps | contained at the 3D bound (870 ms); no drain was ever measured, so it polls as Linux does |
| Healthy burst, then a 4 s raster | - | contained within the 3D bound with sleeps (a rate was measured); `feed-stop ... queued=32800 frozen=1` named first |

The "before" upload-sync figure comes from building the same case against
HEAD's `owner.c` and `savage2d.h` in a scratch copy (exit 1: the
sleeping run took 118616 us against 89896 us polling).

## 4. AGP (directive item 3)

### Step-by-step audit

| # | Step | Upstream | CiukiOS before | Result |
| --- | --- | --- | --- | --- |
| 1 | 830MP probe, GATT, aperture | intel-agp.c `intel_830mp_configure`, `agp_generic_create_gatt_table` | the same code (fx-agpport); boot 40: `aperture=d0000000 aperture_mb=256 gatt=0b2cd000 entries=65536` | same |
| 2 | GATT coherence | `set_memory_uc` on the table | write-back map, `wbinvd` before every bridge configuration write (fx-agpport decision 1) | equivalent |
| 3 | Bind | `agp_generic_insert_memory`: cache flush, entries, posting read, `intel_8xx_tlbflush` | upstream code, then pages pinned (fx-gq3b) | same |
| 4 | AGP command | SAVAGESetAgpMode 1x, `agp_generic_enable` on bridge and card | same; boot 40: `requested=1f000211 bridge_command=00000101 device_command=1f000101 rate=1x sba=0 fw=0` | same |
| 5 | Device enable at driver load | `drm_legacy_get_pci_dev` → `pci_enable_device` → `pci_enable_bridge` on the PCI-to-AGP bridge (00:01.0): decode for its open windows, **bus mastering**, latency timer; then `savage_driver_load` → `pci_set_master` | only `pci_set_master` on the card; the bridge's command register never checked or set | **deviation, fixed** |
| 6 | DDX AGP layout | agpTextures = the whole 16 MB from offset 0 | same | same |
| 7 | DRM agp_textures | `savage_verify_texaddr` bounds bit-0 addresses to the map | `mesa_drm.c` `texture_valid`, plus the whole footprint | same or stricter |
| 8 | Mesa heaps | card heap, then AGP; upload waits for the event or idle | same heaps; `savage3d_mesa_sync` before every AGP write | stricter |
| 9 | CPU texture writes | written through the WC aperture map (via the GART) | RAM write, then `wbinvd` | equivalent |
| 10 | Savage BIU/AGP control | no register in the DDX or DRM | none | nothing to port |
| 11 | Shadow status page | DRI default: a bus-master status page (MM48C0C) | MMIO status reads, as Linux without a page | not adopted (decision 1, section 8) |
| 12 | Fetch from unready pages | impossible by construction | true by construction, never checked | **gate added** |
| 13 | A freeze leaves no record | - | fx-gq3/gq3b records only | **attempt marker and boot fallback added** |

### Fix 5: the upstream bridge (`src/kernel/drivers/agp/linux_port.c`)

The glue's `pci_enable_device` now follows `pci_enable_device_flags`:

- it counts the enable;
- it enables the upstream bridge first (`pci_enable_bridge`, recursive,
  bus mastering set even after an enable error);
- then it enables the device's own resources.

A PCI-to-PCI bridge also gets the decode bits of its open windows
(`probe.c` `pci_read_bridge_io/_mmio/_mmio_pref`). `pci_set_master` records
`is_busmaster`. Each bridge is the `self` of its secondary bus (config
19h). `ciuki_agp_set_master` now runs `pci_enable_device` and then
`pci_set_master` on the requester, as `drm_legacy_get_pci_dev` and
`savage_driver_load` do. New record:
`[agp] master device= command= bridge= bridge_command=`.

The freeze class this closes: with the bridge's bus master enable off, the
82830's PCI-to-AGP bridge need not forward the card's master cycles. The
card would then wait forever for texture data, and the next CPU access to
its full FIFO stalls the CPU. Whether boot 40's firmware left it off is
unknown: no record shows the bridge's command register. The `[agp] master`
record answers that on the next run.

### Freeze containment (`savage3d_owner.c`, `linux_port.c`)

- **Fetch gate.** Before every command buffer of a client with an AGP heap,
  `ciuki_agp_ready(handle)` must return 0: bound (and `is_bound`), pinned,
  and no CPU write since the last `wbinvd`. Otherwise the buffer is
  refused (`[agp] fetch refused handle= command= error=`) and the client
  ends, so the engine never fetches from an unready page.
- **Durable attempt.** Each agp=1 client opens a durable display attempt
  (`attempt.c`, key `agp`, the display's PCI id:
  `C:/system/settings/accel-agp-5333-8c2e.cfg`) before any bridge or GART
  access. Only its clean close clears it (idle proof, heap freed). The
  record is `[agp] attempt begin|end pci= marker= previous= error=`.
  Marker I/O runs in the display worker with no presenter held, bounded to
  2 s like the 3D probe's marker. If the marker cannot be written, AGP
  stays off for that client (`agp=marker_unavailable`), fail closed like
  the 2D attempt.
- **Fallback.** A marker an earlier client left (a freeze, a reset, a
  refused close) turns AGP off:
  - this boot keeps the card heap;
  - `display3d.cfg` is rewritten through the SYSTEM rewrite with a comment
    line, `agp=0`, and `present_overlap` as it was;
  - the marker is cleared only after that write;
  - `[agp] fallback agp=0 reason=previous_attempt display3d=agp=0 error=0 marker_cleared=1 present_overlap=N retry="ciuki-update display3d agp=1"`.

  The next boot reads `[settings] display3d agp=0 source=display3d.cfg`.
  `ciuki-update display3d agp=1` re-enables AGP.
- **Faults.** A runtime engine fault with the heap bound keeps the marker:
  `[agp] fault reason= status= frozen_stops= marker=retained next=agp_off`,
  plus `ciuki_agp_disable` as before.

## 5. Tests

Exact commands and results are in `build/codex/savageagp-report.md`.

- `tests/host/agp_test.c` (`test_agpgart.py`):
  - `t23-bridge-master`: firmware left the PCI-to-AGP bridge with decode
    and bus master off. After the Savage init the bridge reads 0007h,
    latency 64, and is written before the card. Fails on HEAD's glue:
    `agp_test.c:771 CHECK(t23_p2p->cfg[0x04] == 0x07 && ...) failed`.
  - `agp-ready`: the gate refuses before bring-up, an unbound or unknown
    handle, an unbound heap and AGP after a fault, and admits bound,
    pinned, written-back pages.
  - The T23 model now has the real bus topology: secondary bus 1 and the
    bridge's windows.
- `tests/host/savage_cob_test.c` (`test_mesa_savage.py`):
  - `sync_model`: fails on HEAD's `owner.c` (118616 against 89896 us);
  - `feed_model`: status classes, fed sleeps, drain rate, `feed-stop
    frozen=1` before the reset;
  - the existing COB, GPU-estimate, overlap and sleep models pass
    unchanged, except one check. The sleep model's never-draining GPU no
    longer requires sleeps (no drain measured: it polls), while still
    requiring containment within the bound. `feed_model` now checks that
    sleeps after a measured drain move no deadline.
- `tests/host/mesa_perf_records_test.c` (`test_q3perf3.py`): `transport=fake-dma`,
  `[3d] feed` with `side=gpu|cpu|sleep|stall`.
- `tests/host/savage3d_owner_test.c` (`test_render3d.py` `test_owner`,
  variants 1-76):
  - 74: the marker is open while the heap is bound and closed by the clean
    close; every command buffer passes the gate; a refused gate gives
    -EIO and one record.
  - 75: a read-only volume gives `agp=marker_unavailable`, with no
    further seam call.
  - 76 (new): an earlier boot's marker means no agpgart call at all,
    `display3d.cfg` rewritten to agp=0 with a comment, marker cleared,
    `agp=previous_attempt` for every client of the boot.

## 6. Inventory

- `docs/design/os-feature-inventory.md`, row "Savage/SuperSavage": stays
  partial. It now names fake-dma, the feed rule, the bridge enable and the
  AGP fallback.
- Runtime status is set by the lead from the trial evidence.

## 7. Hardware procedure for the lead (trial machine)

1. Install the image, boot, and note the boot id (`ciuki-status`).
2. First an `agp=0` run for the transport (the current default):
   `ciuki-areatest start only=games.q3`, then `ciuki-logs boot`. Read:
   - `[3d] queue ... transport=fake-dma ... dma=0`;
   - `[3d] feed ... side=` per second: `gpu` in the menu with
     `starved_sleeps=0`; `cpu` in the match; never `sleep` or `stall`;
   - `[3d] second frames=` for the menu and timedemo against boot 48
     (menu 24, timedemo 12-17).
3. Then AGP:
   `ssh ... 'ciuki-update display3d agp=1'`, `ssh ... reboot`, and check
   that the boot id is new (`ciuki-status`) and
   `[settings] display3d agp=1 ... source=display3d.cfg`.
4. `ciuki-areatest start only=games.q3`. Read in this order:
   - `[agp] attempt begin pci=5333:8c2e marker=... previous=0 error=0`;
   - `[agp] bridge ...`, `[agp] enable ... rate=1x`;
   - `[agp] master device=0000:01:00.0 command=0007 bridge=0000:00:01.0 bridge_command=...`:
     bit 2 (04h) must be set in `bridge_command`. A preceding
     `[agp] linux: info 0000:00:01.0: enabling bus mastering` means the
     firmware had left it off (the fixed deviation);
   - `[agp] bind ... pinned=4161`, `[3d] mesa heaps ... agp=on`;
   - after the level load: `[3d] queue ... upload_bytes=` near 0, and no
     `[agp] fetch refused`;
   - at exit: `[agp] free`, `[3d] mesa agp close ... error=0 refused=0`,
     `[agp] attempt end ... error=0`.
5. If the machine freezes again:
   - power-cycle;
   - the next Quake III start must log
     `[agp] attempt begin ... previous=1`, then
     `[agp] fallback agp=0 reason=previous_attempt display3d=agp=0 error=0 marker_cleared=1`,
     and play on the card heap;
   - the boot after that must read `[settings] display3d agp=0 source=display3d.cfg`;
   - the last lines of the frozen boot decide the class:
     - `feed-stop ... frozen=1 agp=1` before `3d-hang`: the engine stopped
       consuming with AGP bound;
     - `event-late` without `3d-hang`: the CPU froze inside the wait;
     - neither: not the 3D engine.
6. To retry AGP after a fallback: `ciuki-update display3d agp=1`, then reboot.

## 8. Decisions needed and limits

1. **Shadow status (DRI default upstream).**
   - Linux with X.Org DRI polls a bus-master status page in RAM, enabled
     by default for DRI (`savage_dri.c` 649-686). It does not poll MMIO.
   - fx-savagecob chose MMIO, which is Linux's path without a page.
     Adopting the page means a new bus-master write path (MM48C0C) on the
     trial machine.
   - It would remove the MMIO status reads, which fx-savagecob measured at
     about 105 us each while the queue is full.
   - Lead or owner decision; not implemented.
2. **The match is CPU-bound in the game process.** The 40 fps target needs
   a CPU profile of Quake III plus Mesa 7.11 TNL on the trial machine
   (`[3d] prof` tops). That is outside the transport and AGP. A separate
   lane is proposed.
3. **CPU cost of the feed rule.** Where the queue does not cover two ticks,
   the display worker now polls like Linux, with presenter yields.
   `[3d] cpu display_us` and `[3d] feed` show the cost per second.
4. **Root cause of the agp=1 freeze is not proven.** Fix 5 removes one
   deviation that fits it; the procedure in section 7 decides.
