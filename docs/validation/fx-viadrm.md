# fx-viadrm validation: VIA/S3 UniChrome complete DRM module

Directive [fx-viadrm](../directives/fx-viadrm.md) (lane 7 of
`build/codex/cxhwmatrix-report.md`, 2026-11-25). Contract:
[via-drm-complete.md](../design/via-drm-complete.md). This record covers
host evidence only; no QEMU, image build or board run was performed. The
[Round 2 section](#round-2) supersedes the original remaining-items table:
the kernel platform, OpenChrome master, mapped SAREA and owner integration
are implemented. Board evidence remains to be collected by the lead and
testers; it introduces no new runtime admission gate.

## Upstream inputs

| Input | SHA-256 | Use |
| --- | --- | --- |
| Linux stable v6.1.100 `drivers/gpu/drm/via/via_dri1.c` | `a771a2993492494c09bf611a286711efd4df5111d9b1d1096202f4f7f78271c1` (original) | compiled whole (Linux branch) and as the PIO port |
| `drivers/gpu/drm/via/via_3d_reg.h` | `3a15988e861069e1052abd4ab4dde428d7ed5efb257da316715ab6db04bf2c64` | unchanged |
| `include/uapi/drm/via_drm.h` | `a9bb25c36bd50066a9e56302b4da2687814dd58ae806c129c0183063ce02ea3b` (original) | UAPI; one include guard |
| `include/drm/drm_pciids.h` ([plain](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/plain/include/drm/drm_pciids.h?h=v6.1.100)) | `cb85b74ac0055192fe44d17e1d2b9f20a6dda14b8c3a21bf4d55315c8586e733` | newly vendored, `viadrv_PCI_IDS`; identical to `tdfx/drm_pciids.h` |
| Linux v6.1.100 `drivers/gpu/drm/drm_vblank.c` (reference, not vendored) | `31c68389687b9625aedcdf87489b3d293521432ff316424fca30ed3595007220` | legacy vblank subset in `services.c` (line numbers cited there) |
| `drivers/gpu/drm/drm_irq.c` (reference) | `39c05bc718ca6d5584097b6deb8b82f0d7bcaea8c95cbd71a86650b23cebc17f` | `drm_legacy_irq_install/uninstall` order |
| `drivers/gpu/drm/drm_ioctl.c` (reference) | `c3a364783bb600fd3a5da71bf1f303ebd38be072cffd8876ecf7b653c0a61038` | `drm_ioctl_permit`, `out_size` rule (driver descriptor's `IOC_OUT`) |
| `include/drm/drm_legacy.h` (reference) | `a5e3e5013ba5c908aa6e277e3beb011fb24e0b639f42656cd49ec19c277496bc` | `LOCK_TEST_WITH_RETURN` (used unchanged), maps |
| `drivers/gpu/drm/drm_lock.c`, `drm_bufs.c` (reference) | `b826f1a7…278`, `7b6caab3…4f` | idle lock, `getsarea`/`findmap`, `addmap` lock pointer |
| xf86-video-openchrome 0.6.0 (fx-ddxchrome archive) | `da2975c6379358de52c1257710c67eb59139a7f0a1cd28d00cc64cc3e1c02f75` | master sequence (`via_dri.c`), DMA blit use (`viaDRIFBMemcpy`, `via_xv.c`) |
| Mesa 7.11.2 (pinned) | `57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357` | `useAgp`, `fire_buffer`, `viaFlushDma` padding |

The reference files were fetched read-only from git.kernel.org into the
session scratchpad and are not part of the tree; their code is not copied,
the glue cites their functions and lines.

## Files

New: `src/kernel/drivers/video/unichrome/via_drm/{module.c, services.c,
uc_via_drm.h, via_drm_internal.h, build.py}`,
`via_drm/include/ciuki_via_linux.h` and its forwarding headers
(`linux/{delay,module,pci,vmalloc}.h`, `drm/{drm_drv,drm_file,drm_ioctl,
drm_legacy,drm_mm,drm_pciids,drm_print,drm_vblank,via_drm}.h`, `drm.h`),
`third_party/linux-dri1-drm/via/{drm_pciids.h, PATCHES.md}`,
`tests/host/via_drm_module_test.c`, `tests/host/test_via_drm.py`,
`docs/design/via-drm-complete.md`, this record.

Changed: `third_party/linux-dri1-drm/via/via_dri1.c` (fix guards renamed to
`CIUKI_VIA_FIXES`, guarded `VIA_IRQ_GLOBAL`; see PATCHES.md),
`third_party/linux-dri1-drm/{README.md, SHA256SUMS, UPSTREAM.json}`,
`src/kernel/drivers/video/unichrome/mesa_drm.{c,h}` (PIO port: dry run,
settle, prologue, ownership query; `uc_mesa_user.write`),
`mesa_owner.c` (passes the transport's `write`),
`sdk/mesa/drivers/unichrome/{unichrome.c, unichrome_wire.c}` (Mesa's
`VIA_DMA_INITIALIZED` reaches the kernel; CMDBUFFER gets PCICMD's texture
upload; DMA_INIT/CMDBUF_SIZE records), `scripts/build_kernel.py` (module
recipe, one object exporting `uc_via_*`), `scripts/test/host_kernel_tests.sh`,
`tests/host/mesa_unichrome_mock.h`, `tests/host/mesa_unichrome_wgl_test.c`.
No public ABI or SDK header changed; no syscall or message number is added.

## What is complete

- **Whole module compiled**: all of `via_dri1.c` in its Linux branch —
  AGP ring, IRQ/vblank, PCI DMA blit engines, XvMC futex, lifecycle,
  `via_ioctls[]`, `struct drm_driver`, PCI table — with only `module_init`/
  `pci_driver`/file-operation registration replaced. `via_init` runs once;
  `driver.load` takes the family from `viadrv_PCI_IDS`.
- **Linux services** (`services.c`): budgeted waits and sleeps, timers and
  work run by the owner poll and every wait step, legacy maps, idr, drm_mm,
  user-page pins and DMA mapping over the owner platform, `drm_irq.c` legacy
  install/uninstall, the `drm_vblank.c` legacy subset (enable/disable with
  the 5000 ms offdelay, `drm_handle_vblank`, `drm_wait_vblank_ioctl`).
- **Registration replacement** (`module.c`): device/file lifecycle in
  `drm_open_helper`/`drm_file_free` order, contexts on `ctxlist` so the
  master's last context runs `via_final_context`, `drm_ioctl_permit`,
  `LOCK_TEST_WITH_RETURN` with the hardware lock held per call, i686 UAPI
  records and Linux `out_size`, preconditions where Linux would oops.
- **Client safety**: CMDBUFFER footprint dry run on the client's PIO port
  plus the state prologue before the upstream ring verifier; client DMA blits
  bounded to private surfaces, staged and synchronous; master-only entries.
- **Fallbacks**: PIO path whenever the ring is down, lost, or the stream is
  not whole quadwords; polled interrupts when no line is attached.

## Host evidence

Commands, exit codes and the exact PASS lines are in
`build/codex/viadrm-report.md`. The model (`via_drm_module_test.c`) has a
64 KiB MMIO file with write-one-to-clear interrupt status, a command
regulator that executes AGP memory with PreCR breakpoints (PAUSE/JUMP/STOP)
and a reader pointer at `reg_pause_addr`, two DMA engines walking descriptor
chains into a 16 MiB VRAM array, a vblank generator gated by the CR11 0x30
bits, a simulated clock (1 µs per MMIO read) and page-granular bus
translation. Checks:

- 1 MiB and 2 MiB rings, reader bias 0 and 8 (`dma_diff` 8 and 0), and a
  lagging regulator: 3,310–6,620 submissions over three wraps; the executed
  command stream equals the submitted prologue+client payloads word for
  word; the PCI pause restart and the in-memory pause path are both taken.
- Refusal before any ring write (dma_low, executed stream and PIO image
  unchanged); 29-word streams to the PIO owner; dead regulator bounded at the
  500 ms budget with `-EIO`; flush on a never-idle engine bounded and lost.
- IRQ register programming for UniChrome and Pro group A; WAIT_VBLANK on an
  attached line and polled; WAIT_IRQ tables and HQV waits; 3 s bounds.
- DMA blit: exact reverse descriptor order, staging up/down with negative
  stride, refusals before the engine, abort after 1 s, dead engine retention
  and recovery, 7-slot queue, handle wraparound, unpin/free by the work item.
- Futex wait/wake/timeout and lock release at context close; lifecycle with
  no leaked allocation, page or pin.
- i686 kernel objects with the canonical flags, `combine` exports exactly 22
  `uc_via_*` symbols, undefined symbols limited to the kernel runtime and
  the PIO seam, every frame ≤ 4 KiB.
- Regressions: `test_mesa_unichrome.py` (8 chipset/depth replays, 40,000
  mutations), `test_mesa_unichrome_wgl.py`, `test_mesa_ref_wire.py` (i686
  CONTROL_REF), `test_unichrome.py`, `test_unichrome3d.py`.

Model limitation: upstream's `CMDBUF_SIZE` with `wait` busy-reads the reader
through the raw pointer; the model advances only on register reads and
sleeps, so the lagging-regulator run asks LAG without waiting.

## Findings

Recorded with their reasons in `third_party/linux-dri1-drm/via/PATCHES.md`
and contract section 10a: the ring must be a power of two of at least
1 MiB (now enforced at `VIA_INIT_DMA`); the `drm_via_irqwait_t` reply
overlay; UniChrome refuses every `WAIT_IRQ`; the futex timeout arithmetic;
aborted blits count as done; the partial-pin unpin; `1 << 31` in
`VIA_IRQ_GLOBAL` (guarded fix).

## Round 1 remaining items (superseded by Round 2 below)

| Piece | Status | Evidence needed |
| --- | --- | --- |
| Kernel platform (`uc_via_platform` over vmm/pmm pins/irq_chain/clock) and owner wiring (create, master sequence behind `agp=1` and an `irq` switch, engine claim around every engine entry, routing in `mesa_owner.c`) | not done; lead decision (contract 11.1, 11.4) | host owner fixtures, then board |
| SDK: Mesa vblank waits (`drmWaitVBlank` is `-ENOTSUP` in the shared `sdk/mesa/dri_platform.c`; DRI screen `irqEnabled` is 0) | not done (shared SDK file, other families) | host WGL fixture |
| Real Mesa streams through the ring | not done | host replay harness, then board |
| User-space XvMC lock words | decision (contract 11.2) | — |
| Ring/IRQ/DMA on CLE266, KM400, K8M800, PM800 | none | real board with agp=1, tester logs |
| QEMU | not applicable (no VIA device model) | — |


## Round 2

The owner is now wired: UNICHROM.CKM contains the Linux module, the
unchanged OpenChrome 0.6.0 DRI1 master unit and the kernel platform.
The AGP allocation, ring and IRQ calls execute through the upstream master
functions, with the existing explicit AGP-off setting and PCI fallback.
The 32 MiB allocation includes its final 2 MiB ring, as VIADRIAgpInit does.

Added evidence covers the complete production owner with a real module,
SAREA MAP/UNMAP through the shared VM service (including partial unmap,
address reuse and inherited alias retention), preserved DRI lock words,
unlocked vblank waits with drawing during sleep and refused concurrent
close, pinned kernel DMA runs, checked MMIO, IRQ detach retention, and the
actual Mesa driver's streams through the command-regulator model. Both AGP
modes replay 12,002 submissions / six wraps / 2,664,388 command words,
excluding specified NOP/jump padding; PCI fallback also completes.

The exact Round 2 commands and their results, sandbox exclusions and lead
reruns are in `build/codex/viadrm-report.md`. No QEMU, systemd scope or image
build is part of this implementer evidence. LeakSanitizer is excluded only
by the user's sandbox override; the default test scripts retain it. No
public syscall/SDK record changed. Real VIA boards and tester logs remain
the evidence for interrupt routing, DMA coherency, UMA sizes and physical
ring execution.

Final serial verification passes the VIA module/platform/SAREA/replay,
complete Mesa UniChrome and owner, WGL, UniChrome 2D/3D, shared Linux DRM,
XDDX/DDC/I2C, OpenChrome and DRI1 IRQ checks, with LeakSanitizer and i386 H1
excluded as directed. The full Kmod run passed 70/72 groups; its two stale
VIA build-graph assertions were corrected, and both complete affected test
programs passed on rerun (72 Kmod build tests and 18 display-model tests).
The original full-run exit and successful reruns remain separate evidence;
no second full Kmod run or default LeakSanitizer/H1 pass is claimed.
