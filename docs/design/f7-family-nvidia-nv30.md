# F7 NVIDIA GeForce FX / GeForce 6 (NV30–NV4x): complete upstream 3D stack

Date: 2026-11-25 01:33 CET. Directive: [fx-nv30](../directives/fx-nv30.md)
(lane 10 of the hardware matrix, `build/codex/cxhwmatrix-report.md`).
Status: **contract (round 1)** — design, source import, kernel port plan
and the first host-tested submission path; **round 2** (section 14): the
Gallium nv30 driver built from the shared Mesa tree, the libdrm 2.4.110
personality, the nv30 family registered on the gpuplat seam with an end to
end host test, and the round-2 kernel units (VBIOS, devinit, clocks, GPIO,
I2C, thermal, voltage, AGP, MPEG, PM) brought up on the host models;
**round 3** (section 15): the CiukiOS pushbuffer verifier (gpuplat D5), a
3D engine model and the first rendered triangle on the NV34/NV40 models
(through the unmodified Mesa nv30 driver and through nvkm's own channel),
nv2d routing NV30+ boards to `nv61_create` by PMC_BOOT_0, and the service
inventory of the nouveau DRM units; **round 4** (section 16): the whole
module (nvkm, nvif and the 18 nouveau DRM units) on the shared Linux DRM
layer with one service header, nouveau's own registration and probe, the
owner's VRAM reservation (D3), the verifier in `GEM_PUSHBUF` through a
listed change (CALLs of verified kernel copies, the sync service, kernel
copies of fragment programs), the round-1 harness and `nv61_create`
replaced by `nv61_bind`, and a client triangle through the real units on
the NV34/NV40 models; **round 5** (section 17): index data fetched from a
kernel-owned copy, libdrm_nouveau 2.4.110 (-m32) on the real units (which
found that libdrm creates engine objects through NVIF: listed change 4,
proposed), the DOS hand-off on the owner-stop/restore contract, GeForce 7
(2D owner table, 3D models NV4B/NV46 through the NV41/NV44 GARTs, Mesa tier)
and a recorded refusal for the nForce IGPs; **round 6** (section 18): the
v3.3 port (NV04-NV2x) adopts the DOS hand-off, the 3D heap claim of both
ports lives with the port's load, a claim-release defect of the 6.1.100
glue fixed, the NV47/NV49 and AGP NV4A models, and a correction to 17.5 (the
round-5 NV4B/NV46 runs were AGP devices on the NV04 MMU; the PCIe GART path
is now exercised and asserted); **round 7** (section 19): the merge with
fx-gpuplat round 5 (the layer's PCI vocabulary, BAR sizes, sync service, I2C
core and helper adopted, the lane's copies deleted), client mappings through
the layer's own MAP with the D2 amendment (VRAM through BAR1,
write-combined), the unmodified Mesa nv30 driver drawing on the real units
in a -m32 build of the Gallium module, the kernel link staged behind
`NOUVEAU61_LINK`, and the owner's "trust the hardware" correction (16
samplers, MAX_LOD-bounded RANKINE chains, vertex buffers at or above
256 MiB); **round 8** (section 20): the merge with fx-gpuplat round 6 (the
layer's `vram_frame` wins), BAR1 lent whole as upstream nouveau sees it and
mapped on demand (the owner's `io_map`), the render3d backend and
`ciukigl-nv30.dll`, so `NOUVEAU61_LINK` gives hardware GL, the nouveau
tree's duplicate Linux files deleted and one libdrm 2.4.110 tree; **round 9** (section 21): boards
with more VRAM than BAR1 get 2D and 3D in the BAR-sized window as xf86-video-nv/nouveau do, the 3D heap
ends at nouveau's `ram_user` (a defect that failed every bind), the About rows and notices tied to
`NOUVEAU61_LINK`, the KMS contract, and the display units linked under the layer's OBJECTS policy (21.10:
dispnv04's CRTCs, encoders and connectors probed and never committed; upstream's devinit restores the
firmware CR44; BAR1 ioremaps through the layer's `io_map`); **round 10** (section 22): the module bound once
per mode at the 2D owner's device binding, as Linux binds nouveau at boot (display setup, DDC polling and
cursor objects once; GL programs open and close files), under a Windows 98 Automatic Skip Driver session
marker; the VRAM above BAR1 given to nouveau's TTM manager for the GPU with upstream's CPU access rule
(objects moved below BAR1 for a client's fault, the owner's PRESENT view and the verifier's reads); OBJECTS
kept until the DDX; the I2C client-device interface written as an fx-gpuplat amendment. Decisions marked
*proposed* need the lead's review before the rounds that depend on them.

Owner decisions applied (2026-11-25 00:30, recorded in the directive's
common context): the 1.0 beta needs complete hardware 3D for every
graphics-card family through the complete upstream Mesa driver and its
complete Linux DRM module (AGENTS.md driver rule 3), CiukiOS writing only
platform glue and listing every upstream change; this reverses D1 of
2026-11-22 and reopens the 2026-11-20 NVIDIA exception (whose full-module
part is lane fx-nouveaufull; this lane covers what NV30/NV40 3D needs, and
its unit list below is already the complete module for these chips).

## 1. Boards and ownership

The exact candidates are the NV3x/NV4x entries of the existing display
owner's table, `src/kernel/drivers/video/nv2d/matches.h` (X.Org nv pin
`0b6619fe`); product names from `nvkm/engine/device/pci.c` of Linux
6.1.100. The PCI ID never selects the driver: the owner reads PMC_BOOT_0
(BAR0 + 0) and the chipset (`(boot0 & 0x1ff00000) >> 20`,
`nvkm/engine/device/base.c` `nvkm_device_ctor`) decides (D2).

| Group | PCI IDs (vendor 10de) | Chipsets (PMC_BOOT_0) |
| --- | --- | --- |
| GeForce FX / Quadro FX, AGP/PCI (38) | 0301 0302 0308 0309 0311 0312 0314 031a 031b 031c 0320 0321 0322 0323 0324 0325 0326 0327 0328 032a 032b 032c 032d 0330 0331 0332 0333 0334 0338 033f 0341 0342 0343 0344 0347 0348 034c 034e | NV30, NV31, NV34, NV35, NV36 |
| GeForce 6 / Quadro FX 4x0/NVS, AGP/PCIe (56) | 0040–0048, 004e, 00c0–00c3, 00c8, 00c9, 00cc–00ce, 0140–014f (without 014b), 0160–0169, 0211 0212 0215 0218 0221 0222, 0240 0241 0242 0244 0245 0247 | NV40, NV41, NV42, NV43, NV44, NV44A (0x4a), C51 (0x4e) |
| Bridged PCIe/AGP (13): architecture only from PMC_BOOT_0 | 00f1 00f2 00f3 00f4 00f6 00f8 00f9 00fa 00fb 00fc 00fd 00fe 00ff | NV3x/NV4x behind BR02/HSI, **00ff is NV18** (goes to the v3.3 port) |

Upstream nvkm and the Mesa nv30 driver also cover NV47/NV49/NV4B/NV4C and
the NV63/NV67/NV68 IGPs (GeForce 7, 2005–2006). The port accepts every
chipset its compiled units support (0x30–0x4f, 0x63, 0x67, 0x68), but
admission stays the owner's ID table: extending it is lane 0's coverage
decision (matrix decision 4), not this lane's.

## 2. Upstream inputs (pins and hashes)

| Component | Version | Archive and SHA-256 | Vendored at |
| --- | --- | --- | --- |
| Kernel module | Linux stable **6.1.100** `drivers/gpu/drm/nouveau` (nouveau DRM 1.3.1, NVIF/nvkm) | `linux-6.1.tar.xz` `2ca1f170…5b65a8b9` + `patch-6.1.100.xz` `6b901fd4…b173a95` (both in kernel.org `sha256sums.asc`; four files cross-checked against git.kernel.org tag v6.1.100) | `third_party/linux-nouveau-6.1.100/` (561 files) |
| Client kernel library | **libdrm 2.4.110** libdrm_nouveau (2.x API) | `libdrm-2.4.110.tar.xz` `eecee4c4…f9737` (dri.freedesktop.org) | `third_party/libdrm-2.4.110-nouveau/` (20 files) |
| GL driver | **Mesa 21.3.9** Gallium `nouveau` (the complete `libnouveau`: common, nv30, nv50, nvc0, codegen) and `winsys/nouveau/drm` | `mesa-21.3.9.tar.xz` `91fe6f20…8b5c` (docs.mesa3d.org relnotes) | the shared `third_party/mesa-21.3.9/` of fx-gpuplat (round 2: 230 files added through `sdk/gallium/derive_manifest.py`; the round-1 copy `third_party/mesa-21.3.9-nouveau/` is deleted) |
| 2D/KMS client | **xf86-video-nouveau 1.0.1** | `xf86-video-nouveau-1.0.1.tar.bz2` `0b27a3bb…f839f1` (x.org archive) | `third_party/xf86-video-nouveau-1.0.1/` (58 files) |

Every directory has `SHA256SUMS` (upstream bytes), `NOTICE.txt` (original
notices), `UPSTREAM.json` (source, selection, consumers) and `PATCHES.md`
(changes: **none**). Full hashes are in each `UPSTREAM.json`.

Why these pins: Mesa 21.3.9 is the lead's MG21 pin for Gallium families;
its `meson.build:1597` needs libdrm_nouveau ≥ 2.4.102 and libdrm 2.4.110
is its contemporary (cached by the lead, official hash verified). Linux
6.1.100 is the lead's default kernel pin and carries the nouveau DRM 1.3.1
ABI that libdrm 2.4.110 targets (`nouveau.c:361` selects NVIF for
`version >= 0x01000301`). The DDX 1.0.1 (2012) calls the libdrm_nouveau
2.x API (`nv_driver.c:578-585` `nouveau_device_wrap`, `nouveau_client_new`;
`nv_dma.c:53-98` `nouveau_pushbuf_new`, `nouveau_bufctx_new`), which libdrm
2.4.110 still provides; so the four inputs form one consistent stack. The
classic Mesa 7.11.2 tree has no NV30+ driver (nouveau_vieux stops at NV2x),
and the matrix pins NV30/NV40 to Gallium.

## 3. Decisions

**D1 — one Linux release per chip family, one ABI per board.** NV04–NV2x
stay on the Linux v3.3 port (DRM 0.0.16, libdrm 2.4.33, Mesa 7.11.2
nouveau_vieux, `nv2d/mesa`); NV30–NV4x use Linux 6.1.100 (DRM 1.3.1,
libdrm 2.4.110, Mesa 21.3.9 nv30). *Proposed; needs review.* Reason: the
v3.3 tree has no NV30+ engines (`third_party/linux-nouveau-3.3/UPSTREAM.json`
"NV30+ engines" excluded), and its nouveau_vieux client cannot drive them;
the 6.1.100 tree is the only release pinned for this lane that contains
both the NV30/NV40 engines and the ABI the Gallium driver expects.
Alternative considered: move NV04–NV2x to 6.1.100 too (nvkm still supports
them and Mesa 21.3 still ships nouveau_vieux on libdrm 2.x). That would
replace the M7 classic pin the lead set for NV04–NV2x and the finished
v3.3 port; it is a lane-6 (fx-nouveaufull) question, recorded here as an
option, not taken.

**D2 — the display owner partitions boards by PMC_BOOT_0.** nv2d keeps the
PCI function, scanout, cursor and VBE fallback for every NVIDIA board. It
hands PFIFO, PGRAPH, PRAMIN/RAMIN and the RAMIN tail of VRAM to exactly one
3D port: chipset 0x04–0x2a → `nv2d/mesa` (v3.3), 0x30–0x4f/0x63/0x67/0x68 →
`nv2d/nouveau61` (6.1.100). `nv61_create` itself re-checks PMC_BOOT_0 and
returns `-ENODEV` after that single read, before any write (host test:
NV25, NV04, NV05, NV50 and an all-ones lost device each cause exactly one
read and no write). Never two ABIs on one device, and never two kernel
modules touching one PFIFO.

**D3 — VRAM partition with the owner.** Pre-NV50 nouveau gives TTM a plain
range manager over `[0, ram_user)` (`nouveau_ttm.c`), where `ram_user` is
VRAM minus nvkm's RAMIN reservation (`nvkm/engine/device/user.c:158-162`;
for NV40 `instmem/nv40.c:127-140`: per-channel graphics contexts, PCI(e)
GART table, object storage — 6.5 MiB on a 6-vertex-unit NV40). The owner
must therefore (a) never scan out of or allocate in `[ram_user, vram)`,
and (b) hand its own scanout/cursor ranges to the platform's TTM VRAM
manager as pinned reservations, as the v3.3 port does with
`ciuki_nv_ttm_bo_init_mm`. Round 1's harness places each channel's 64 KiB
push buffer in one of eight slots at the top of `ram_user`, a range nv2d
never scans out of.

**D4 — the two libdrm_nouveau versions never meet in one link unit.**
libdrm 2.4.33 and 2.4.110 export the same names (`nouveau_bo_new`,
`nouveau_device_open`, …). The NV30 client is built into the Gallium
library of the shared GPU platform (lane fx-gpuplat), never into the Mesa
7.11.2 SDK library that holds the 2.4.33 copy; the SDK's duplicate
external-symbol gate (matrix "Exact lead host commands") must include the
Gallium library. If the platform links both GL stacks into one module,
the NV30 libdrm units get a forced-include rename header (glue, no
upstream edit).

**D5 — kernel symbol isolation.** As `nv2d/mesa` (exports only
`nv_mesa_*`), the 6.1.100 port is one relocatable object that exports only
`nv61_*` (`build.py` `combine`; the host test checks the i686 object).
Until the platform publishes its shared DRM/TTM core, the port carries no
DRM/TTM code at all; from round 3 it links against the platform's single
6.1 DRM/TTM core instead of vendoring a second one.

**D6 — kernel ABI = the unmodified nouveau DRM 1.3.1.** The client sees
`drmGetVersion` 1.3.1 and the original `nouveau_ioctls[]`
(`nouveau_drm.c:1184-1197`) plus the NVIF ioctl through `usif_ioctl`
(`nouveau_usif.c`: ctxdma classes refused from userspace at lines 63-67,
NV_DEVICE limited to the caller's device). The CiukiOS transport only
copies records and user pointers (the platform's DRM file/ioctl service,
the same model as the v3.3 port's CONTROL_REF). SVM ioctls belong to
excluded Pascal+ units and return `-ENOSYS`.

**D7 — no firmware files.** NV40-class PGRAPH context programs are
generated at run time (`nvkm/engine/gr/ctxnv40.c`; the host test sees
the upload through `NV40_PGRAPH_CTXCTL_UCODE_INDEX/DATA`), NV30–NV36 use
the static context images of `gr/nv30.c`, `nv34.c`, `nv35.c`; no
`request_firmware` call exists on these paths. (`firmware_request_nowarn`
returns `-ENOENT` in the service layer.)

**D8 — interrupts and bus mastering.** Round 1 never arms the PCI line:
`request_irq` records nvkm's handler (`subdev/pci/base.c`) and the owner's
poll (`nv61_poll`) or every wait point calls it, the model already used by
the v3.3 port. Bus mastering is requested through the owner
(`nv61_io.bus_master`) when nvkm calls `pci_set_master`; host-memory
(GART/AGP) objects need the platform's page allocator and arrive in
round 3. Real IRQ sharing is a platform service (fx-gpuplat).

**D9 — failure is bounded and falls back.** No new panic path: `BUG()`
marks the port quarantined and returns (`port.c ciuki_nv61_bug`); every
seam call then refuses with `-EIO`, and the owner restores 2D/VBE as it
does after a v3.3 quarantine. An I/O access outside every mapping is
treated the same way (a stale or wild `__iomem` pointer can never reach
memory: cookies live in an owner-reserved, never-mapped range).

## 4. Architecture

```
GL app ── opengl32/WGL front end ── Gallium core + state tracker (fx-gpuplat, MG21)
                                        └─ nv30 Gallium driver (third_party/mesa-21.3.9, sdk/gallium/nouveau)
                                           └─ nouveau DRM winsys ── libdrm_nouveau 2.4.110
                                              └─ CiukiOS DRM transport (copied ioctls, fx-gpuplat)
kernel:   nouveau DRM units 6.1.100: abi16, gem, chan, dma, fence/nv17_fence, bo/ttm, usif/nvif
             └─ DRM core / GEM / TTM / dma-fence / KMS helpers 6.1 (fx-gpuplat, one copy)
          nvif (client library) ── nvkm (NV30/NV40 units) ── Linux services (nv2d/nouveau61/port.c)
             └─ display owner nv2d: PCI function, BARs, scanout, VBE fallback, quarantine
2D/KMS:   xf86-video-nouveau 1.0.1 (EXA nv30/nv40, drmmode on dispnv04) on xddx
```

## 5. Kernel port plan

Unit lists live in `src/kernel/drivers/video/nv2d/nouveau61/build.py`
(`ROUND1`, `LATER`); every upstream unit is compiled unmodified.

| Round | Units | Lines | Needs | Evidence |
| --- | --- | --- | --- | --- |
| **1 (done)** | nvkm core (16), device base/pci/user/ctrl/acpi, DMA objects, FIFO nv04/nv10/nv17/nv40 + DMA channels, PGRAPH nv20/nv30/nv34/nv35/nv40/nv44 + ctxnv40 (+nv04/nv10 helpers they call), SW engine, bar/top bases, bus, FB/RAM nv04–nv4e, instmem nv04/nv40, MC, MMU nv04/nv41/nv44 + VMM, PCI + PCIe, timer; nvif client/device/driver/mem/mmu/notify/object/user/vmm; `lib/rbtree.c` | 122 units, 27,169 | service layer only | host (this round) |
| 2 | VBIOS parser and shadows (`subdev/bios/*` without OF), devinit nv04–nv20/nv1a (POST of un-POSTed secondary boards), clocks nv04/nv40 + PLL, GPIO nv10, I2C nv04/nv4e + bit-banging, thermal nv40 (+ fan/ic), voltage nv40, AGP (`subdev/pci/agp.c`), MPEG nv31/nv40/nv44, PM counters nv40; nvif fifo/timer | 81 units, 16,020 | i2c core + i2c-algo-bit, ACPI (`shadowacpi`, ACPICA present), AGP bridge (existing `third_party/linux-agpgart` 6.1.100 port), a real VBIOS image for tests | host with captured VBIOS images; real board |
| 3 | nouveau DRM: `nouveau_drm.c` (probe/open/ioctl table), `nouveau_abi16.c`, `nouveau_gem.c`, `nouveau_chan.c`, `nouveau_dma.c`, `nouveau_fence.c`, `nv04/nv10/nv17_fence.c`, `nouveau_bo.c`, `nouveau_bo0039.c` (M2MF moves), `nouveau_ttm.c`, `nouveau_mem.c`, `nouveau_vmm.c`, `nouveau_sgdma.c`, `nouveau_nvif.c`, `nouveau_usif.c`, `nouveau_prime.c` | 18 units, 7,455 | the platform's DRM core, GEM, TTM (range manager, tt pages, AGP backend), dma-fence/resv, ww_mutex, drm_file/ioctl dispatch, workqueues | host end to end with libdrm 2.4.110 and the nv30 driver; QEMU impossible (no NV device); real board |
| 4 | KMS for pre-NV50: `dispnv04/*` (CRTC, DAC, DFP, TV nv04/nv17, cursor, overlay, arbitration, VGA state save/restore in `hw.c`), `nouveau_display.c`, `nouveau_connector.c`, `nouveau_fbcon.c`/`nv04_fbcon.c`, `nouveau_bios.c` (DCB/encoder tables), `nouveau_backlight.c`, `nouveau_acpi.c`, `nouveau_hwmon.c` (→ CiukiOS power interface), `nouveau_vga.c` (→ owner instead of vga_switcheroo/vgaarb); nvkm disp nv04 + nvif conn/disp/outp; CH7006/SIL164 encoders | 35 units, 15,739 (+ encoders) | KMS helpers (legacy `drm_crtc_helper`, EDID, mode config, fb helper), backlight, the display-owner switch from VBE/nv2d to KMS | host modeset model; real boards per output type |

**Excluded upstream units and why** (never part of this module): NV50+
display (`dispnv50/`, `nouveau_dp.c`), Pascal+ SVM/HMM (`nouveau_svm.c`,
`nouveau_dmem.c`), `nouveau_led.c` (GP100 boards), `nouveau_platform.c`
and `engine/device/tegra.c` (ARM SoCs), `nouveau_ioc32.c` (64-bit compat),
`nouveau_debugfs.c` (diagnostics), every G80+ engine and subdevice
(outside the 1998–2004 baseline). The 6.1.100 nouveau directory has 1,077
source files; 561 are vendored.

**What replaces Linux registration and what is a real feature path.**
Replaced by glue: PCI driver registration/probe (the owner calls
`nv61_create` with the function it owns), module init/params (owner
config strings `cfg`/`dbg` = nouveau's `config=`/`debug=`), sysfs/hwmon
(CiukiOS power interface), vga_switcheroo/vgaarb (the owner), fbdev
console registration (the CiukiOS console stays the owner's). Real
feature paths that must be ported, not stubbed: VBIOS/devinit (secondary
and un-POSTed boards), clocks/PM (reclocking, thermal protection), AGP
GART, interrupts (fences, PGRAPH traps, FIFO errors), KMS modesetting
and its VGA save/restore (DOS hand-off), backlight on Go parts.

**Round-1 stubs** (`excluded.c`, generated from the object's undefined
symbols, the test fails if one is missing): 277 constructors return
`-ENODEV` ("subdevice not present", `NVKM_LAYOUT_ONCE` in
`engine/device/base.c`) — 16 are NV30–NV4x units of rounds 2/4, 261
belong to other generations; 11 functions of round-2 units are reachable
only through those absent subdevices (reclocking in `fb/ramnv40.c`, clock
states in `engine/device/ctrl.c`, devinit/therm calls with a NULL
subdevice, for which the stub does exactly what the upstream function
does with NULL). On the host runs exactly the deferred chip-table
constructors are reached (ten on NV40, seven on NV34) and nothing else.

**Services the port needs from fx-gpuplat** (interface requests; the
round-1 nvkm subset needs none of them): DRM device/file/ioctl dispatch
with the copied-record transport; GEM handles and names; TTM 6.1
(`ttm_device`, `ttm_bo_init_reserved/validate`, range manager, `ttm_tt`
pages, `ttm_pool`, AGP backend); `dma_fence`/`dma_resv`/`ww_mutex`;
`drm_mm`; workqueues and timers; i2c core + i2c-algo-bit; legacy KMS
helpers; backlight. The round-1 Linux service header
(`include/ciuki_nv61_linux.h`) is deliberately limited to what nvkm/nvif
use and will be rebased onto the platform's shared Linux 6.1 headers when
they exist, not grown into a second copy.

## 6. The round-1 submission path (host-tested)

`tests/host/test_nv30_port.py` builds the 122 unmodified units plus the
glue twice: as the i686 kernel object with the `scripts/build_kernel.py`
flags (exports only `nv61_*`; needs only `memcpy`, `memset`, `strcmp`,
`strlen` and the stack protector), and for the host with ASan+UBSan
(`--ubsan`: UBSan only) as a shared object linked with `-z defs`. The
test program runs the same sequence on two chips of
`tests/host/nv40_gpu_model.h`: an **NV40** (GeForce 6800 Ultra, 10de:0040;
NV40 FIFO, 128-byte RAMFC, RAMIN behind BAR2, CURIE 0x4097, run-time
ctxprog) and an **NV34** (GeForce FX 5200, 10de:0322; NV17-class FIFO,
64-byte RAMFC, RAMIN in the BAR0 PRAMIN window, RANKINE 0x0697, PGRAPH
channel-context table). The model implements the registers nvkm reads,
the PFIFO context switch (the RAMFC layouts of `fifo/nv40.c:28-50` and
`fifo/nv17.c:31-46`), the DMA pusher (NV04 method headers,
non-incrementing methods, old JMP, NV25+ CALL/RET), the RAMHT lookup
(`core/ramht.c` hash, both context formats of `fifo/dmanv40.c` and
`fifo/dmanv04.c`) and a PGRAPH method log. It decodes what nvkm wrote to
RAMIN; it never reads nvkm's structures. Expected values are computed in
the test from the cited lines. Sequence and upstream correspondence:

1. `nv61_create`: the detect-only then full `nvkm_device_pci_new` of
   `nouveau_drm_probe` (`nouveau_drm.c:776-792`, mask `~0ULL`), then the
   nvif part of `nouveau_cli_init`: `nvif_driver_init`, NV_DEVICE, MMU,
   VMM (`nouveau_vmm_init`), MEM class. Checked: chipset/revision, card
   type, family (CURIE 5 / RANKINE 4), 64 MiB, `ram_user` equal to the
   value computed from `instmem/nv40.c:127-140` (6.5 MiB reserved) or
   `instmem/nv04.c` (512 KiB), 32 channels, exactly the chip table's
   deferred constructors reached (10 on NV40, 7 on NV34), no
   warning/BUG/lock fault, FIFO/PGRAPH untouched until first use (nvkm
   initialises engines lazily).
2. `nv61_chan_new`: `nouveau_channel_prep` (VRAM push buffer, push ctxdma
   `NV_DMA_FROM_MEMORY`), `nouveau_channel_dma` (class list NV40→NV03: the
   NV40 accepts `NV40_CHANNEL_DMA` 0x406e, the NV34 refuses it and accepts
   `NV17_CHANNEL_DMA` 0x176e), `nouveau_channel_init` (USER map, VRAM/GART
   ctxdmas with the client's handles, the 32 skip words). Checked against
   the cited lines: FIFO registers (RAMHT `0x03030100`; RAMRO; RAMFC
   `0x00030002` on NV40, `0x00010180` on NV34; caches on), RAMFC words
   (PUT/GET, DMA_FETCH `0x30086078` / `0x00086078`, NV40 timeslice), the
   ctxdma words (`0x00003002`, limit, RDWR), DMA mode bit, RAMHT entries.
3. `nv61_chan_object`: NULL (0x0030), M2MF (0x0039) and the chip's 3D
   class as `nouveau_abi16_ioctl_grobj_alloc`; the other family's 3D class
   is refused. Checked: RAMHT engine/class words; NV40: 99-word ctxprog
   upload and the graphics context in RAMFC +0x38 whose word 0 is its own
   address; NV34: the PGRAPH channel-context table and the context word
   `gr/nv34.c:42` writes.
4. `nv61_chan_emit`/`nv61_chan_kick`: OUT_RING and WRITE_PUT of
   `nouveau_dma.h`, with `READ_GET`/`nouveau_dma_wait` reproduced from
   `nouveau_dma.c:40-245`. Checked: six PGRAPH methods with the right
   subchannel/class/method/data (incrementing and non-incrementing), the
   bind of two subchannels, the reference counter method 0x50, GET = PUT;
   then 30,720 words through a ring wrap (JMP to the start, PUT = skips)
   in order.
5. Two channels with the same object handles, eight interleaved
   submissions: every kick makes the model leave one channel (RAMFC save)
   and load the other (RAMFC restore); checked: per-channel method order
   and class, the channel id in the RAMHT hash (same handle, two
   entries), distinct graphics contexts, the first channel's saved
   PUT/GET and DMA instance, and that deleting channel 1 removes only its
   own RAMHT entries.
6. Teardown: channel fini clears the DMA mode bit, RAMHT entries go,
   the null channel is loaded; client, device and every allocation and
   page are released (`nv61_destroy` returns 0, ASan leak check clean).
7. Refusal: boards that are not this port's (NV25, NV04, NV05, NV50, a
   lost device reading all ones) get `-ENODEV` after one register read and
   no write, no PCI configuration access and no allocation left.

The checks were themselves checked with model mutants (applied to a
scratch copy, not committed): a wrong RAMHT fold, a RAMHT hash without
the channel id, a missing JMP, a non-incrementing method decoder and a
wrong NV3x USER stride each fail the test; swapping the NV17 DCOUNT
field shifts is behaviourally equivalent (the model does not implement
DCOUNT and the swapped save/restore round trip is self-consistent).

nvkm's own log on both chips contains only the chip identification, the
RAM line and upstream's "timer: unknown input clock freq". (Correction,
round 2: `timer/nv40.c:39-46` and `timer/nv04.c` hard-code the input
frequency as unknown, `u32 f = 0; /*XXX: figure this out */`, and keep the
numerator/denominator the VBIOS programmed; the clock subdevice does not
change that, so the warning is upstream's normal output on these chips.)

The channel/object/ring helpers are the only round-1 code that mirrors
upstream DRM-side logic; round 3 deletes them in favour of the
unmodified `nouveau_chan.c`, `nouveau_dma.c` and `nouveau_abi16.c`.

## 7. Client plan (round 3)

- Build `nv30/*.c` and the common nouveau units with the Gallium core of
  fx-gpuplat; `nouveau_drm_winsys.c` is compiled unchanged and its
  `nv50_screen_create`/`nvc0_screen_create` references are answered by
  glue returning NULL (out-of-baseline chipsets; the winsys then reports
  "unknown chipset" exactly as for unsupported hardware).
- libdrm 2.4.110 personality: `drmGetVersion`, `drmCommandWrite[Read]`,
  `drmIoctl`, `drmPrime*` (refused), `drmOpen/Close` bound to the CiukiOS
  DRM transport; buffer mapping follows the platform's mapping policy
  (the v3.3 port's shadow model, or a real BAR1/GART mapping if
  fx-gpuplat admits client mappings).
- WGL/opengl32 integration, render3d ownership and quarantine are the
  platform's (one display owner, D2).
- Video decode (`nouveau_video.c`, NV31/NV40 MPEG) is built with the
  driver; its kernel engines are round 2.

## 8. DDX plan (round 4)

xf86-video-nouveau 1.0.1 requires `xorg-server >= 1.8`, KMS and DRI2; the
shared `xddx` framework carries server headers 1.7.7. The gap is resolved
once in xddx (lead rule), by auditing the 1.0.1 sources against the 1.7.7
headers: expected items are the `compat-api.h` screen/scrn signatures
(1.0.1 ships its own `compat-api.h`), `xf86CrtcConfig`/RandR 1.2 usage in
`drmmode_display.c`, DRI2 `DRI2InfoRec` version fields, and the EXA
version. Acceleration (`nv30_exa.c`, `nv40_exa.c`, `nv04_exa.c` for
2D objects, `nv_accel_common.c`) runs on its own channel through libdrm
2.4.110, sharing PGRAPH through nvkm's channel switching; nv2d's donor 2D
then retires for these chips. Until round 4, nv2d keeps 2D/VBE.

## 9. Firmware, clocks, modes, power, DOS hand-off

- Firmware: none (D7).
- Clocks: `clk/nv04.c` (NV30–NV36), `clk/nv40.c` (NV4x) with VBIOS PLL
  limits and performance tables (round 2). Until then nvkm runs at the
  BIOS-programmed clocks (no clk subdevice: no reclocking requested).
- Modes: dispnv04 KMS (round 4); until then the owner's VBE modes.
- Power/thermal: therm/volt/pm nv40 (round 2); laptop backlight
  (`nouveau_backlight.c`, nv40 path) and ACPI (round 4).
- DOS full-screen: refused while a nouveau client is open (current owner
  rule); with KMS, the `dispnv04/hw.c` VGA state save/restore is used
  around the switch, as in the nouveau complete-module plan.

## 10. Evidence ladder

| Piece | Host | QEMU | Real board | Tester logs |
| --- | --- | --- | --- | --- |
| Source pins/hashes | done (test) | — | — | — |
| nvkm NV40 bring-up and DMA-channel submission | done (model) | not possible: QEMU emulates no NVIDIA GPU | needed (NV40/NV43/NV44) | yes |
| nvkm NV34 bring-up and DMA-channel submission (nv17 FIFO, nv04 instmem, nv3x PGRAPH) | done (model); NV30/NV31/NV35/NV36 compiled, not modelled | not possible | needed (FX 5200 0322/0320, FX 5700) | yes |
| VBIOS/devinit/clocks/thermal | round 2 | not possible | needed (POSTed primary, secondary) | yes |
| DRM ABI + libdrm 2.4.110 + Mesa nv30 | round 3 (host end to end) | not possible | needed (GL scenes, fences) | yes |
| KMS/DDX/DOS hand-off | round 4 | not possible | needed per output type (VGA, DVI, TV) | yes |

A host pass is evidence of the code paths against the documented
interface, not of silicon behaviour (`docs/design/test-architecture.md`).

## 11. Research sources

- Linux stable 6.1.100 nouveau (vendored, hashes in `UPSTREAM.json`);
  [kernel.org sha256sums.asc](https://cdn.kernel.org/pub/linux/kernel/v6.x/sha256sums.asc);
  [git.kernel.org stable tree, v6.1.100](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/nouveau?h=v6.1.100).
- [Mesa 21.3.9 release notes](https://docs.mesa3d.org/relnotes/21.3.9.html)
  (archive hash), `meson.build:1597` (libdrm_nouveau requirement),
  `src/gallium/drivers/nouveau/meson.build` (source list),
  `winsys/nouveau/drm/nouveau_drm_winsys.c:88-117` (chipset dispatch).
- [libdrm 2.4.110](https://dri.freedesktop.org/libdrm/) `nouveau/nouveau.c`
  (NVIF/ABI16 selection), `abi16.c` (channel/grobj/notifier paths).
- [xf86-video-nouveau 1.0.1](https://xorg.freedesktop.org/archive/individual/driver/)
  `configure.ac:70-74`, `nv_driver.c`, `nv_dma.c`.
- Windows 98 Resource Kit (owner's media, read-only):
  `wrkc30_3.htm` "Supporting Accelerated Graphics Port" (SHA-256
  `51c1d5d8…`): the OS enumerates and initialises AGP and owns the GART
  mapping, drivers publish AGP heaps through DirectDraw — the model for
  D8/round 2 (the OS, not the client, owns GART and heaps);
  `wrkc12_1.htm:18-22` (`1baa4413…`): Direct3D exposes the adapter's
  3D through the API — applications reach PGRAPH only through the GL/D3D
  stack, never directly (D6); `wrkc24_1.htm:131` (`3cb5205d…`): PCI before
  AGP resource assignment, consistent with the owner claiming the
  function before any 3D port runs (D2).
- Existing CiukiOS records: [nouveau complete-module plan](nouveau-complete-module-plan.md),
  [NV04–NV20 family record](f7-family-nvidia-nv04-nv20.md),
  [fx-mesanv](../validation/fx-mesanv.md), [Mesa DRM port](mesa-drm-port.md).

## 12. Upstream defects found (contained in glue, upstream untouched)

1. `nouveau_nvif.c` `nvif_driver_nvkm` has no `.fini`, but
   `nvif/driver.c:51` calls `client->driver->fini` when `.init` fails
   (e.g. `nvkm_client_new` out of memory): a NULL call on that error
   path. Round 1's binding supplies a no-op `.fini`; round 3, which
   compiles `nouveau_nvif.c` unchanged, must keep the allocation from
   failing there or wrap the driver table. Recorded for upstream
   comparison (later mainline replaced this code).
2. `engine/device/user.c:329` evaluates `__ffs64(0)` (value discarded):
   harmless with Linux's x86 `bsf`, undefined behaviour for a C builtin;
   the service layer implements `__ffs`/`__ffs64` like the generic
   `asm-generic/bitops/__ffs.h` (total), so no upstream change is needed.
3. (Round 2, Mesa 21.3.9) `src/mesa/state_tracker/st_glsl_to_tgsi.cpp:6669/6705`
   `st_translate_program` copies `sizeof(inputMapping)` =
   `VARYING_SLOT_TESS_MAX` bytes from `attrToIndex`, but
   `st_translate_fragment_program` (`st_program.c:1058`) passes a
   `VARYING_SLOT_MAX`-byte array: a 32-byte read past the caller's array
   for every fragment program of a TGSI driver (nv30, r300, i915g, svga).
   The extra bytes land in tessellation slots a fragment program never
   reads, so the result is unaffected; ASan reports it. Unchanged in
   mesa-22.0.0 and 22.1.0 (checked on gitlab.freedesktop.org), removed with
   `glsl_to_tgsi` afterwards. Contained by a one-function sanitizer
   exemption (`sdk/gallium/compat/sanitize-ignorelist.txt`); the one-token
   upstream fix (`st_program.c:1058` sized `VARYING_SLOT_TESS_MAX`, as the
   tessellation caller at :1725 already is) would be a listed change in the
   shared tree: decision 6 below.
4. (Round 2, libdrm 2.4.110) `nouveau.c:277-279` `memcpy` with a NULL
   source and zero length for objects created without class data
   (undefined in ISO C, harmless in practice); UBSan `nonnull-attribute`
   exempted for the four libdrm units.

## 13. Decisions needed

1. D1 (Linux release split by family) and D4 (never link both
   libdrm_nouveau) — lead review; the D1 alternative (6.1.100 for all
   NVIDIA) belongs to fx-nouveaufull.
2. Coverage: whether NV47/NV49/NV4B/NV4C/NV63/NV67/NV68 (GeForce 7 and
   IGPs, 2005–2006) join the owner's ID table (lane 0).
3. Client buffer mapping policy (shadow copies as the v3.3 port, or real
   BAR1/GART mappings) — fx-gpuplat's mapping service decides; it
   affects round 3 performance.
4. Hardware: at least one NV3x and one NV4x board (and ideally one
   bridged PCIe part) for the round 2+ evidence; QEMU cannot provide it.
5. (Round 2) The frontend amendment (24-bit depth layout chosen as the DRI
   frontend does) and the three private personality requests MAP, UNMAP,
   PRESENT (`sdk/gallium/nouveau/cg_drm.h`) — fx-gpuplat to adopt, change
   or replace (`gpu-platform-complete.md`, "Amendment requests from fx-nv30
   round 2").
6. (Round 2) The Mesa `st_glsl_to_tgsi` over-read (section 12 item 3): keep
   the sanitizer exemption, or apply the one-token listed fix in the
   shared tree (it affects every TGSI lane).
7. (Round 2) gpuplat D5 for nouveau: a CiukiOS pushbuffer verifier built
   from the upstream class definitions (`nv30-40_3d.xml.h`,
   `nv_object.xml.h`, rnndb) must sit in the kernel's GEM_PUSHBUF path
   before round 3 admits real submissions; its contract is round 3's first
   item.

## 14. Round 2 (2026-11-25, fx-nv30)

Lead inputs: round 1 committed (D1/D2 accepted, matching gpuplat D7);
`wt/beta-img53L` merged into this worktree with fx-gpuplat round 1; gpuplat
lead decisions D1–D8 (`docs/directives/fx-gpuplat.md`, Round 2): D1
separate module per family, D2 GTT/system BO pages mapped and VRAM BOs as a
RAM shadow, D3 nouveau 1.0.1 needs KMS so the module becomes the mode
provider, D5 a CiukiOS command verifier for families without an upstream
one (nouveau pre-NV50), D6 W^X, D7 one nouveau module per boot chosen by the
board, D8 the firmware path.

### 14.1 One Mesa tree

The nouveau driver now comes from the shared `third_party/mesa-21.3.9`
only. The gpuplat oracle procedure (`sdk/gallium/derive_manifest.py`
docstring) was re-run with `-Dgallium-drivers=swrast,nouveau` (meson 1.3.2,
same options, scratch build of the hash-checked archive) and the manifest
derived for the core libraries plus `libnouveau`, `libnouveauwinsys` and
`libgalliumvl_stub`: 939 units (113 new: 83 C and 28 C++ in `libnouveau`,
the winsys, the video-layer stub), 49 generators (none new), 1814 vendored
files (230 new, byte for byte, hashes in `UPSTREAM.json`, notices in
`NOTICE.txt`). The core libraries' entries, the host profile and the
generators are identical to round 1's manifest (checked). `libnouveau` is
upstream's complete library (common, nv30, nv50, nvc0, codegen): the winsys
dispatches on the chipset (`nouveau_drm_winsys.c:88-117`) and the kernel only
nominates NV30–NV4x, so no glue stands in for nv50/nvc0. The video layer is
`libgalliumvl_stub`, as upstream links it into targets without a video
front end (`src/gallium/auxiliary/meson.build:547-556`). Build-time
adaptations are listed in `third_party/mesa-21.3.9/PATCHES.md`; no vendored
byte changed.

### 14.2 libdrm 2.4.110 on the personality

`libdrm_nouveau` (`nouveau.c`, `pushbuf.c`, `bufctx.c`, `abi16.c`) is compiled
unchanged into the module (`sdk/gallium/build.py` `LIBDRM_NOUVEAU`). Its libdrm
core calls are answered by `sdk/gallium/nouveau/drm.c`, written as libdrm's
`xf86drm.c` writes them (line numbers cited per function) over
`cm_display.ioctl` instead of `ioctl(2)`: the Linux request number and its
argument travel unchanged (on CiukiOS `sdk/mesa/device.c` carries them as
`CIUKI_DRM_CONTROL_REF` with the request in `resource`, gpuplat 4.2).
`mmap`/`munmap` of a GEM `map_handle` (`libdrm_macros.h:57-60`) are bound by
the forced include `sdk/gallium/nouveau/platform.h` to private MAP/UNMAP
requests; presentation uses a private PRESENT request (`cg_drm.h`). The
device descriptor is a real one (memfd on the host profile,
`/dev/dri/card0` on CiukiOS native) because the winsys `dup()`s, `fstat()`s
and `close()`s it (`nouveau_drm_winsys.c:73`, `util/u_hash_table.c:58-90`,
`nouveau_screen.c:379`).

**Seams still needed from fx-gpuplat:** (a) the shared libdrm personality
(7.4): when it lands, the libdrm functions of `drm.c` are deleted in favour
of it (the linker reports the duplicate names); (b) the MAP/UNMAP/PRESENT
records (proposed here, `cg_drm.h`) need the platform's mapping service
(4.3) and present path (4.8); (c) the PE profile needs a CRT descriptor
for the device (round 4). Requests are listed in
`docs/design/gpu-platform-complete.md`, "Amendment requests from fx-nv30
round 2".

### 14.3 The nv30 family

`sdk/gallium/nouveau/nv30_family.c` registers `cg_nv30_family`
(`CG_FAMILY_NV30`) in `sdk/gallium/families.c`: `screen_create` is the DRI
loader's `nouveau_drm_screen_create(fd)` on the personality's descriptor;
`present` blits the finished colour buffer into a linear scanout object
(`PIPE_BIND_SCANOUT`; nv30 keeps power-of-two render targets swizzled,
`nv30_miptree.c:443-449`), flushes and sends PRESENT. The frontend needed
one change, applied here and requested as an amendment: a 24-bit depth
visual takes the first supported of the two layouts, as
`frontends/dri/dri_screen.c:184-196, 395-402` does (softpipe has Z24S8,
nv30 and r300 only S8Z24).

Host evidence (`tests/host/test_gallium_nv30.py`, ASan/UBSan with leak
detection): GL through `cm_*` on an NV34 (RANKINE 0x0697) and an NV40
(CURIE 0x4097) fixture of the nouveau DRM 1.3.1 interface
(`tests/host/gallium_nv30_test.c`, semantics of `nouveau_abi16.c`,
`nouveau_gem.c`, usif cited per handler; it executes pushed ranges with
the NV04 method format, models only the 3D fence write and M2MF copies,
rasterizes nothing): screen creation creates exactly upstream's objects and
notifiers (`nv30_screen.c:632-815`); a clear produces
`CLEAR_DEPTH_VALUE`/`CLEAR_COLOR_VALUE`/`CLEAR_BUFFERS` with the GL values;
a triangle's three positions reach the GPU between `VERTEX_BEGIN_END`
(TRIANGLES) and STOP; fences reach the notifier the client polls; a TTM
move of the back buffer between frames makes the fixture apply the
relocations and the next `COLOR0_OFFSET` names the new range; the swap
presents a linear object — on NV34 through upstream's CPU de-swizzle
(`nv30_transfer.c:55-58, 631-650`, both objects as D2 VRAM shadows), checked
pixel by pixel, on NV40 through the 3D copy whose colour target is the
scanout object; teardown leaves no object, mapping or allocation; an NV25
is refused by the winsys with nothing left. The gpuplat core test still
passes on the same module.

**Upstream defect found:** `st_glsl_to_tgsi.cpp:6669/6705` over-reads 32
bytes of the caller's stack for every fragment program on TGSI drivers
(section 12, item 3).

### 14.4 Kernel round 2

All 82 units of the round-2 list (81 planned plus `bios/shadowof.c`, which
upstream compiles everywhere and which is empty off PowerPC) and
`engine/disp/vga.c` (the VGA register helpers devinit needs; the rest of
the display is round 4) are compiled unchanged, with
`drivers/i2c/algos/i2c-algo-bit.c` of Linux 6.1.100 (byte-identical to
git.kernel.org stable `v6.1.100`, vendored with its notice). The i686
object has 210 units (207 upstream) and still needs only
`memcpy/memset/strcmp/strlen` and the stack protector. New Linux services
(`include/ciuki_nv61_linux.h`, `port.c`): `io_mapping` over the cookie
windows, `pci_map_rom`/`pdev->rom` over owner copies of the expansion ROM
and of the 0xC0000 platform shadow (read-only RAM windows), the I2C core
(`i2c_add_adapter`, clients without Linux client drivers), DMI (no table,
no match), `orderly_poweroff` → owner `thermal_shutdown` (else record and
quarantine), `div64_s64`, `str_yes_no`. The seam (`nv61.h`) gains the
optional `rom` and `thermal_shutdown` callbacks and round-2 stats.
`excluded.c` keeps only the display constructor for these chips plus two
out-of-baseline references (ANX9805 pads, GT215+ PMU fan control, whose
upstream answer for `pmu == NULL` it reproduces).

Host evidence (`tests/host/test_nv30_port.py`, ASan/UBSan and UBSan-only):
both models now show a VBIOS image in the format the nvkm parsers read
(PCI ROM header, PCIR, BIT with an `'i'` version entry, checksum) and a
POSTed VGA CRTC; nvkm takes the image from PROM, from the owner's PCI ROM
copy when the PROM window is empty, or from the platform shadow, logs its
version, keeps the POSTed board, reads the NV40 core/shader/memory clocks
back from the PLLs exactly (399600/399600/548100 kHz from N1/M1), reports
no temperature where upstream has no sensor (NV40: `therm/nv40.c`
`nv40_sensor_style`; NV34: no thermal subdevice) and no clock read on NV3x
(`clk/nv04.c` has none); the round-1 submission tests pass unchanged on top.

Not yet exercised on the host: I2C transfers through `i2c-algo-bit` (the
synthetic VBIOS has no DCB, so no bus is created; a DCB I2C table plus a
model I2C slave is the next step), VBIOS init scripts on an un-POSTed
secondary board, the thermal tables and fan control (NV43/NV44-class
sensors), AGP (`pci/agp.c` compiled; its bridge seam is gpuplat 4.6), MPEG
and PM engines (compiled and constructed, not used).

## 15. Round 3 (2026-11-25, fx-nv30)

Lead inputs: round 2 committed with the integration merge; directive section
"Round 3": the round-3 units (TTM/GEM/BO on gpuplat's services as they
land, the nouveau DRM ioctl surface, fences), the libdrm_nouveau
personality and the nv30 family through sdk/gallium's seam, nv2d calling
`nv61_create` for NV30+ boards, the verifier of gpuplat D5, host tests to a
first rendered triangle. State of the platform: gpuplat's round 2 (DRM
core, GEM, `drm_vma_manager`, `drm_mm`, dma-fence/resv, `linuxdrm` headers,
commit 4776170b9) and round 3 (TTM, page/DMA/io service, AGP seam,
IRQ/vblank, firmware, fe637d3ad) are committed on `wt/gpuplat` but not
merged into `wt/nv30`; this lane cannot merge. The nouveau DRM units are
therefore not built in this tree; a compile probe against gpuplat's
committed layer (15.6) measures what the integration still needs, and
everything else of the round is done on what exists.

### 15.1 The pushbuffer verifier (gpuplat D5): contract

**Why.** Linux 6.1.100 `nouveau_gem_ioctl_pushbuf`
(`nouveau_gem.c:719-945`) validates the buffer list and applies relocations
(`:643-717`, `:818`), then on NV25+ emits a CALL into the client's own push
buffer (`:840-853`; JMP before NV25). Pre-NV50 boards have no per-channel
address space: every channel's VRAM context DMA covers `[0, ram_user)` and
the GART one the whole aperture (`nouveau_chan.c:405-445`). An unverified
client can make PGRAPH, M2MF or the 2D engines read and write any VRAM — the
owner's scanout at offset 0, other clients' buffers — and can write the
NV10 reference counter (method 0x50) that the kernel's own fences read
(`nv10_fence.c`), faking fence completion so buffers are freed under the
GPU. Upstream accepts that trust model; CiukiOS does not (gpuplat D5).

**Where.** `src/kernel/drivers/video/nv2d/nouveau61/verify.c` (kernel,
freestanding, exports `nv61_vfy_*` from the port object). It runs in
GEM_PUSHBUF after validation and relocation, on a **kernel-owned copy** of
every pushed range, and the GPU executes the verified copy (the kernel CALLs
its copy, not the client's buffer, so a later write by the client — GART
pages are client-mapped under gpuplat D2 — cannot change what runs). When
the unmodified `nouveau_gem.c` lands (15.6), this is one listed change at
the CALL/JMP emission (`:840-905`): copy, verify, CALL the copy. *Proposed.*

**Rules** (each refusal names its rule; errors are the Linux values the
DRM ABI returns, `-EINVAL` for a malformed stream, `-EACCES` otherwise):

| Area | Rule | Source |
| --- | --- | --- |
| Stream | only NV04 method headers (incrementing, non-incrementing); bits 0-1, 16-17, 29, 31 zero; no old jump, jump, call or return inside a range; the count stays in the range; every range ends with exactly the kernel suffix (RET 0x00020000, 0 on NV25+) | `nouveau_gem.c:931-945`, `pushbuf.c:716-720` (libdrm appends it) |
| Subchannel | methods 0x0004-0x00fc refused (reference counter 0x50, NV11 semaphores 0x60-0x6c, ...); method 0 binds only an object this channel created whose class has rules; one 3D, one M2MF, one SIFM object per channel (their registers are shadowed) | `nv_object.xml.h:223-262`, `nv30_screen.c:632-815` |
| Methods | a method is admitted only if the class group's table in `methods.h` has it | `gen_methods.py` (below) |
| DMA objects | DMA methods name one of the channel's DMA objects or the NULL object; NOTIFY/FENCE/QUERY DMA only a notifier object (never the whole VRAM/GART one); DMA_UNK190/1AC/1B0 only NULL (upstream's binding) | `nv30_screen.c:695-723`, `nv30-40_3d.xml.h:89-117` |
| 3D launches | CLEAR_BUFFERS: the enabled colour targets and (with depth/stencil bits) zeta; VERTEX_BEGIN_END: colour targets, zeta when a depth, depth-bounds or stencil test is on, the fragment program, every enabled texture; VB_VERTEX_BATCH, VB_ELEMENT_U16/U32 (with NV40 VB_ELEMENT_BASE), VB_INDEX_BATCH: every enabled vertex array over the element range; FENCE_VALUE, QUERY_GET, NOTIFY: inside their notifier | `nv30_state_validate.c`, `nv30_vbo.c:212-251`, `nv30_texture.c:236-300`, `nv30_miptree.c` (layout), `nv30-40_3d.xml.h` |
| M2MF | BUF_NOTIFY: source and destination spans (signed pitch, line count, length x format increment) | `nv_m2mf.xml.h:78-153` |
| 2D | surface objects keep their own state; SIFM POINT: source span, destination clipped inside the bound surface (swizzled: its size; linear: pitch x rows); pattern/ROP/beta objects refused | `nv01_2d.xml.h:219-301, 890-984`, `nv30_transfer.c` `nv30_transfer_rect_sifm` |
| Memory | an address through the channel's VRAM/GART object must lie, with its whole extent, inside one buffer of **this** submission's list in the same domain; through a notifier object, inside that object's range. State left by an earlier submission is checked against the current list | — |
| Shadow | per-channel copy of the registers above; a refused submission leaves it (and the hardware) as at its last sync point | — |

**Method tables.** `gen_methods.py` reads the Mesa 21.3.9 rnndb headers of
the shared tree (`nv30-40_3d.xml.h`, `nv01_2d.xml.h`, `nv_m2mf.xml.h`,
`nv_object.xml.h`) and writes `methods.h` (the runner checks the file is the
script's output). Admitted per group: RANKINE (0x0397/0x0497/0x0697) 743
methods, CURIE (0x4097/0x4497) 761, M2MF 13, SURFACE_2D 9, SURFACE_SWZ 6,
SIFM 22. Every method below 0x100 is excluded. The 3D groups also admit the
42 method words the upstream driver writes without an rnndb name
(`BEGIN_NV04(push, SUBC_3D(0x....), n)` in `nv30_*.c` and the scalar
defines of `nv30_winsys.h`). 48 stripe members without any `__LEN`
(fixed-function lights, register combiners, texture clip planes) are
admitted at element 0 only. The NV40 vertex-texture stripes of
`nv30_winsys.h` are not admitted: the driver exposes no vertex sampler
(`nv30_screen.c:344-346`). Check: every method of the real Gallium streams
(NV34 and NV40 frames, present paths) is admitted.

**Content reads and sync.** Two checks read GPU memory: the fragment
program scan (the GPU fetches 16-byte instructions, plus a 16-byte constant
after an instruction with a CONST source, until the END bit,
`nvfx_shader.h:177, 351-355`) and the maximum index of VB_INDEX_BATCH.
Upstream writes both with M2MF copies earlier in the same submission
(`nv30_fragprog.c:35-61` through `nouveau_buffer.c` transfers), so a scan
before execution sees stale memory (the first host run refused upstream's
own frame exactly there). The verifier therefore asks the kernel, before a
burst that draws, to execute every verified word before that burst's header
and wait for idle (`nv61_vfy_reader.sync`), commits its shadow at that
point, and only then reads. Within one incrementing 3D burst nothing before
VERTEX_BEGIN_END (0x1808) can write a client buffer (only QUERY_GET and
NOTIFY, into notifier objects), so header granularity is sound. Cost: one
GPU idle per drawing burst whose FP or index data must be read; a cache of
scanned programs (address + buffer generation) is the obvious optimisation
when real-board timing asks for it.

**Known limits** (recorded, not hidden):

1. The FP scan and the index scan are checked at submission; another
   channel of the same client could rewrite that memory before the GPU
   fetches it (GPU-to-GPU race), and so can the client's CPU when the
   program or index buffer is in GART (client-mapped pages under gpuplat
   D2; VRAM objects reach the GPU only through the kernel's shadow flush).
   The GPU would then read past the buffer —
   read-only, but an FP constant read from another client's memory can be
   rendered into a pixel (information disclosure). Hardening: copy the
   program and index data into kernel-owned memory at the sync point and
   patch FP_ACTIVE_PROGRAM / IDXBUF_OFFSET in the verified copy. *Proposed
   for round 4*, decision 3 below.
2. Methods with unknown semantics are admitted because the rnndb defines
   them for the class or the driver writes them (UNK names, ZCULL
   0x1ea4-0x1eac, 0x1d80, 0x1f80-0x1fbc on RANKINE, the NV40 output-routing
   words 0x1fc4-0x1fd4). Pinning raw methods to the values upstream writes
   is possible; it is not done this round.
3. Hardware assumptions a board must confirm: rendering is clipped to the
   surface size (RT_HORIZ/RT_VERT, swizzled log2 sizes); zeta is not
   touched when depth, depth-bounds and stencil tests are off (upstream's
   3D blit leaves ZETA_OFFSET naming a buffer it does not list); DMA objects
   bound to NULL are never used.
4. Coverage gaps: texture units 8-15 are refused (the rnndb arrays stop at
   8, `nv30-40_3d.xml.h:1637-1781`) although the driver exposes 16 fragment
   samplers on NV40 (`nv30_screen.c:399-401`): a GL program using more than
   8 textures on CURIE gets a refused submission. Index buffers in memory
   need the reader (they are refused without one). The DDX's 2D classes
   (IMAGE_BLIT, GDI, ...) get rules with the DDX (round 4); until then a
   bind of them is refused.
5. Packed fields are checked as the hardware can read them, never as
   upstream happens to fill them (review correction, same round): the
   RANKINE mip chain is selected by `NV30_3D_TEX_FORMAT_MIPMAP` (bit 19,
   `nv30-40_3d.xml.h:1713`; bit 3 is NO_BORDER, which upstream always sets,
   `nv30_texture.c:236`), and with it set the whole chain of the log2 base
   sizes must fit (a partial chain, `GL_TEXTURE_MAX_LEVEL` below the full
   chain, is refused unless its buffer covers the full chain: whether the
   hardware stops fetching at the TEX_ENABLE MAX_LOD clamp is a board
   question); CURIE swizzled (non-LINEAR) textures are sized at the next
   power of two (upstream gives every NPOT texture a uniform pitch,
   `nv30_miptree.c:443-468`, so no upstream stream is affected); VTXBUF words
   with bits 28-30 set are refused because the rnndb OFFSET mask is
   0x0fffffff (`nv30-40_3d.xml.h:1456`) and the hardware's use of those bits
   is unknown — a vertex buffer at or above 256 MiB of VRAM is therefore
   refused, which matters only on 512 MiB NV4x boards (the kernel can place
   vertex buffers below 256 MiB, or a board shows the field width).

### 15.2 The 3D engine model (test infrastructure)

`tests/host/nv30_gr3d_model.h` executes the RANKINE/CURIE methods a
channel's PGRAPH receives: vertex program upload and execution (both
encodings, decoded as `nvfx_vertprog.c` emit_src/emit_dst/nvfx_vp_emit
encode them; vector and scalar slots, swizzle, negate, abs, write masks,
saturate, outputs per chip), fragment programs fetched from memory through
the DMA selector (the `nvfx_fragprog.c` encoding, immediates, R/H register
files, TEX/TXP nearest on A8R8G8B8 2D swizzled or linear/RECT), viewport
transform, clears (colour mask, depth/stencil), triangle rasterization
(TRIANGLES, STRIP, FAN, QUADS, POLYGON; centres at +0.5, top-left rule,
perspective-correct interpolation, flat shading), depth test/write, colour
mask, vertex fetch from VTXBUF/VTXFMT, inline VERTEX_DATA, VB_ELEMENT and
immediate VTX_ATTR_* (2I/2F/3F/4F/4UB). Unmodelled features (blending,
alpha/stencil test, culling, clipping of w <= 0, branches, condition codes,
other texture formats and filters) raise an error instead of drawing an
approximation. Memory is reached only through the context DMA objects the
methods name. It is a model of the command interface the upstream driver
programs, not of silicon (`docs/design/test-architecture.md`).

### 15.3 Host evidence: the first rendered triangle

- **Through the unmodified Mesa nv30 driver** (`tests/host/test_gallium_nv30.py`):
  the round-2 fixture now copies every pushed range, runs the kernel
  verifier on the copies with the sync contract above, executes only the
  verified copies, and sends 3D methods to the model. GL frame of the test
  (Gouraud triangle (8,8) (56,8) (32,56), depth test LESS, glOrtho 64x64):
  on **NV34** and **NV40** the back buffer holds exactly the 1152 pixels
  whose centres are inside, each with the barycentric interpolation of the
  vertex colours (+-1 per channel), the other 2944 at the clear colour, and
  the Z24S8 buffer holds depth 0.375 (z 0.25 through glOrtho and the depth
  range) on exactly the covered pixels. The second frame (moved back buffer,
  relocations applied) renders the blue triangle; the swap presents it:
  NV34 through upstream's CPU de-swizzle, NV40 through upstream's 3D blit
  (`nv30_transfer_rect_blit`: immediate-mode quad, RECT texture, the blit
  fragment program) executed by the model — the display holds the rendered
  image in both cases. The verifier admitted every upstream submission (NV34
  4 ranges / 518 words, NV40 5 ranges / 810 words) and, on the live channel
  the client opened, refused a clear aimed at a VRAM buffer the submission
  does not name (memory unchanged) and admitted the same clear of a named
  buffer.
- **Through nvkm's own channel** (`tests/host/test_nv30_port.py`): on the
  NV34 and NV40 GPU models, after the unmodified nvkm units created the
  channel and the 3D object, a frame (render target, viewport, clear, the
  vertex program words upstream emits for each chip, the fragment program in
  VRAM, three inline vertices) goes through `nv61_chan_emit`/`kick`; the
  model's DMA pusher fetches it, PGRAPH binds the object found in RAMHT, the
  3D model resolves DMA_COLOR0/DMA_TEXTURE0 through RAMHT and the context
  DMA words nvkm wrote (`usernv04.c:59-127`) and renders the same 1152-pixel
  interpolated triangle.
- **Verifier unit test** (`tests/host/nv30_verify_test.c`, both chips): an
  upstream-shaped frame admitted; 44 hostile or malformed submissions
  refused with their rule (render target over the scanout or one line past
  its buffer, unlisted FP buffer, vertex fetch past the array, inherited
  state against a shorter list, missing suffix, jump/call/return/reserved
  headers, count overrun, FIFO methods, foreign/GDI/NULL/second-3D binds,
  undefined method, fence/unknown DMA on the whole VRAM, foreign DMA handle,
  fence and query past their notifier, FP without END, oversized texture,
  M2MF source/destination spans incl. negative pitch, SIFM surface past its
  buffer / pattern object / non-surface SURFACE, element and index batches
  past the array, draws outside BEGIN/END, use after GPUOBJ_FREE, a RANKINE
  mip chain that does not fit while its first level does, a CURIE swizzled
  NPOT texture, VTXBUF bits 28-30), and the shadow never takes refused
  state; a one-level RANKINE texture that exactly fills its buffer and a
  CURIE LINEAR NPOT texture with upstream's pitch are admitted. Three
  mutants of `verify.c` (bit 3 for the mip flag, no power-of-two sizing, no
  VTXBUF bit check) each fail the test.

### 15.4 nv2d: one 3D port per board

`nv2d_3d_port(boot0)` (`nv2d/engine.c`) decodes PMC_BOOT_0 exactly as
`nvkm_device_ctor` (`engine/device/base.c:2962-3005`): NV04-NV2x → the v3.3
port, NV30-NV4x and NV63/67/68 → the 6.1.100 port, NV03, NV50+ and a lost
device → none. `adapter.c` `qualify_3d` reads PMC_BOOT_0 through the
owner's mapping and calls exactly one probe (both weak: a kernel without a
port answers `-ENOSYS`); host test `tests/host/test_nv2d.py` (14 PMC_BOOT_0
values on the four fixture boards: the right probe, once, never both).

`nv2d/nouveau61_platform.c` `nv2d_nv61_probe`: inside one presenter 3D
section the owner stops through its own path (as for the v3.3 port); the
memory BARs are sized by the PCI procedure with decoding off and interrupts
off (PCI 3.0 6.2.5.1; Linux `__pci_read_base`); the rest of BAR0 beyond the
owner's 0x810000 claim (the NV04 USER area reaches 0x9fffff,
`dmanv04.c:197`; NV40's 0xc1ffff, `dmanv40.c:224`) and the NV40 RAMIN BAR
(`instmem/nv40.c:250-256`) are claimed for the probe only; BAR1 reaches only
the 3D heap (D3); configuration writes other than the bus-master bit are
refused, and the Command register is always written as a word, never
with the Status register beside it (its error bits are write-1-to-clear,
PCI 3.0 6.2.3; Linux uses `pci_write_config_word` in `pci_set_master` and
`__pci_read_base`; review correction of this round); `nv61_create` runs the original bring-up, a DMA channel with an
M2MF object fetches a bind and a NOP (GET reaches PUT), `nv61_destroy`
releases everything, the owner takes the engines back. A passing probe
returns `-EOPNOTSUPP` ("nvkm=pass drm=pending"): there is no render3d
backend for these boards until the DRM units run (15.6). Compiled with the
`scripts/build_kernel.py` flags and link-checked against the port object
(every `nv61_*` it calls is exported). **Not added to
`scripts/build_kernel.py`**: linking the port puts 211 units into the
canonical kernel and no QEMU device can exercise it; decision 1 below.

### 15.5 libdrm personality and the nv30 family

Unchanged from round 2 (`sdk/gallium/nouveau/drm.c`, `nv30_family.c`); the
family seam, personality and fixture now carry the verifier and the
rendering model. They wait for gpuplat's shared personality (7.4) to
replace `drm.c`'s libdrm functions.

### 15.6 The nouveau DRM units: services they need

The 18 units of `build.py` `LATER[3]` (vendored, unmodified) call, outside
the port's own nvif/nvkm: 36 functions that gpuplat's round-2 sources
define (dma_fence_* 11, dma_resv_* 9, drm_dev_* 6, drm_gem_* 4,
drm_vma_node_* 3, `drm_ioctl`, `drm_drv_uses_atomic_modeset`); 42 TTM
functions (gpuplat round 3: `ttm_device_init/fini`, `ttm_bo_init_validate`,
`ttm_bo_validate`, `ttm_bo_kmap`, `ttm_bo_move_memcpy`,
`ttm_bo_move_accel_cleanup`, `ttm_range_man_init`, `ttm_pool_alloc/free`,
`ttm_sg_tt_init`, `ttm_agp_*`, `ttm_bo_vm_*`, `ttm_resource_*`, ...); 10
found under no name in gpuplat round 2 (`dma_fence_is_signaled[_locked]`,
`dma_resv_for_each_fence`, `dma_resv_iter_usage` — header inlines in
Linux; `drm_gem_object_put`; `drm_prime_gem_destroy`,
`drm_prime_pages_to_sg`, `drm_prime_sg_to_dma_addr_array` — refused PRIME
paths, gpuplat 4.2; `drm_aperture_remove_conflicting_pci_framebuffers`,
`drm_firmware_drivers_only` — registration the owner replaces); 11
runtime-PM/vga_switcheroo calls (registration, replaced by the owner).
When those services land: the units compile unmodified against
`linuxdrm`'s headers, link against its object (gpuplat combine, names in
`linuxdrm__`), the round-1 harness and `nvif_driver_nvkm` copy in
`device.c` are deleted, the verifier hook goes into `nouveau_gem.c` (15.1,
listed change), and the Gallium fixture is replaced by the real units on
the nvkm models (the client test then runs end to end on nvkm). The
upstream defect of section 12 item 1 (`nvif_driver_nvkm` without `.fini`)
must be handled then.

**Compile probe against gpuplat rounds 2-3 (2026-11-25).** The committed
`wt/gpuplat` layer (`git archive wt/gpuplat src/kernel/drivers/video/linuxdrm
third_party/linux-drm-6.1.100`, extracted under `build/host`, read-only,
deleted afterwards) was put on the include path of the 18 units as
`linuxdrm/build.py` orders it, followed by the nouveau Kbuild order; an
overlay supplied each missing `<linux/...>` header as a one-line
`#include <ciuki_linuxdrm.h>` (gpuplat's convention) and each missing
`<drm/...>` header from the Linux 6.1 release archive. Compiled for i686
with `-fsyntax-only` and implicit declarations, implicit int, int
conversions and incompatible pointers as errors. Result:

- **Covered by the layer:** every `drm_*`, `ttm_*`, `dma_fence_*`,
  `dma_resv_*` and GEM/PRIME-fd call and every address-taken DRM/TTM helper
  of the units is declared and defined, except the four of
  `drm_gem_ttm_helper.c` (`drm_gem_ttm_dumb_map_offset`, `_mmap`, `_vmap`,
  `_vunmap`; header `drm/drm_gem_ttm_helper.h`), an upstream unit gpuplat has
  not vendored, and the already-known refused PRIME helpers
  (`drm_prime_gem_destroy`, `drm_prime_pages_to_sg`,
  `drm_prime_sg_to_dma_addr_array`) and registration functions
  (`drm_aperture_remove_conflicting_pci_framebuffers`,
  `drm_firmware_drivers_only`).
- **Missing from the layer, all outside DRM:** the PCI device model
  (`struct pci_dev`/`pci_driver`/`pci_device_id`, `to_pci_dev`,
  `pci_get_drvdata`, `pci_enable_device`, `pci_set_master`, power states and
  `pci_save/restore_state`, IDs), runtime PM (`pm_runtime_*`, 11 functions,
  `struct dev_pm_ops`/`dev_pm_domain`), `platform_device`,
  `vga_switcheroo_client_probe_defer`, I2C types (`struct i2c_adapter`,
  `i2c_msg`, `i2c_board_info`, `i2c_driver`, `I2C_M_RD`, through
  `nvkm/subdev/i2c.h`), the rbtree types through `nvkm/core/object.h`,
  hrtimers (`schedule_hrtimeout`, `HRTIMER_MODE_REL`, legacy fence wait),
  `struct mmu_notifier` (`nouveau_svm.h`, included by `nouveau_drv.h`),
  `struct led_classdev` (`nouveau_led.h`), `get_task_comm`, `strcpy`,
  `strncasecmp`, `is_swiotlb_active`. Most of these (PCI, I2C, platform
  device, rbtree, PM ops) exist today in the port's own service header
  `include/ciuki_nv61_linux.h`.
- **Consequence:** one translation unit includes both nvkm headers and
  DRM/TTM headers, so the module cannot use two Linux service universes
  (two definitions of `struct mutex`, `struct list_head` users and the
  allocation API across the nvif boundary). The integration is: after the
  lead merges `wt/gpuplat` here, `ciuki_nv61_linux.h` becomes an addition on
  top of `ciuki_linuxdrm.h` (only what nvkm needs beyond the layer: PCI device
  model, I2C, VGA/PM stubs as recorded refusals), all 229 units (the 211 of the port object and the 18 DRM units) are rebuilt
  on it, and the module links against the combined layer object
  (`combine_module`). Decision 7 below.

### 15.7 Decisions needed (round 3)

1. **Kernel link of the port.** Add the nouveau61 object and
   `nv2d/nouveau61_platform.c` to `scripts/build_kernel.py` now (the probe
   runs on testers' NV30/NV40 boards and logs, 3D stays off) or after the
   DRM units land. Cost: 211 units in the canonical kernel; QEMU cannot
   exercise any of it.
2. **The verifier hook** in `nouveau_gem.c` (copy, verify, CALL the copy) as
   a listed upstream change, and its sync service (execute the verified
   prefix, wait idle) — gpuplat should offer the sync as a generic DRM
   service for every verifier that reads GPU memory (amendment 6 in
   `gpu-platform-complete.md`, "Amendment requests from fx-nv30 round 3").
3. **Hardening of content-dependent fetches** (15.1 limit 1): kernel-owned
   copies of fragment programs and index data with the stream patched.
4. **Texture units 8-15 on CURIE** (15.1 limit 4): extend the tables from a
   second upstream definition (the DDX's `src/hwdefs`, envytools rnndb) or
   accept the refusal.
5. **PCI BAR sizes** as a kernel service recorded at enumeration
   (amendment 7) instead of sizing in each platform.
6. Still open: D1/D4 reviews are accepted; GeForce 7/IGP coverage (lane 0);
   boards for evidence (NV3x, NV4x, bridged PCIe).
7. **Merge `wt/gpuplat` (rounds 2-3) into `wt/nv30`** and accept the single
   service header for the nouveau module (15.6 probe): `ciuki_nv61_linux.h`
   rebased onto `ciuki_linuxdrm.h`, the PCI device model and runtime-PM
   calls supplied by the nv2d owner as recorded no-ops or refusals (the
   device is always active; no D3), `drm_gem_ttm_helper.c` vendored once in
   gpuplat's `third_party/linux-drm-6.1.100` (every TTM module uses it;
   amendment 9 in `gpu-platform-complete.md`). This is the first step of
   the next round.
8. **Mip chains and large VRAM** (15.1 limit 5): accept the refusal of
   partial RANKINE chains and of vertex buffers at or above 256 MiB until a
   board shows the hardware behaviour, or have the kernel place vertex and
   index buffers below 256 MiB.

### 15.8 Evidence each round-3 piece needs

| Piece | Host | QEMU | Real board | Tester logs |
| --- | --- | --- | --- | --- |
| Verifier rules on upstream and hostile streams | done (unit test, live channel) | impossible (no NVIDIA device) | needed: assumptions of 15.1 limit 3 | yes (refusal records) |
| First rendered triangle (Mesa nv30 and nvkm paths) | done (models) | impossible | needed: real pixels, NV3x and NV4x | yes |
| nv2d routing by PMC_BOOT_0 | done (adapter fixture) | boot smoke only (no NVIDIA device) | needed | yes |
| `nv2d_nv61_probe` (BAR sizing, claims, smoke) | compile + link check | impossible | needed (POSTed primary NV34, NV40; PCIe NV4x) | yes |
| nouveau DRM units | compile probe against `wt/gpuplat` rounds 2-3 (15.6); build blocked on the merge and decision 7 | — | — | — |
| Verifier corrections (mip flag, NPOT swizzle, VTXBUF bits) | done (unit test with mutants) | impossible | needed: MAX_LOD fetch limit, VTXBUF field width on a 512 MiB NV4x | — |

## 16. Round 4 (2026-11-25, fx-nv30)

Lead inputs (directive section "Round 4"): decisions 1-8 on the round-3
list (15.7), the integration merge of `wt/beta-img53L` (fx-gpuplat rounds
1-3) into this worktree, then in order the nouveau DRM units (on one
service header, the verifier hook, the real units replacing the round-1
harness and the Gallium fixture, the `nvif_driver_nvkm` `.fini` defect),
dispnv04 KMS and connectors, DDX 1.0.1 on xddx after fx-xddxinteg lands,
and the DOS hand-off. This round completes the first group; the display
group has not started (16.9).

### 16.1 One module on the shared layer

- **Merge** (`git merge --no-commit --no-ff wt/beta-img53L`, lead decision
  7): the two conflicts are resolved in the working tree and left unmerged
  in the index for the lead: `docs/design/gpu-platform-complete.md` keeps
  gpuplat's sections 11-12 and this lane's amendment sections renumbered
  13 (round 2, items 1-5) and 14 (round 3, items 6-9); section 15 (items
  10-16) is new. `sdk/gallium/build.py` takes gpuplat's GLUE
  (`libdrm.c`, `drm_wire.c`, `../mesa/device.c`) and its forced include
  `drm_platform.h` for libdrm_nouveau; `sdk/gallium/nouveau/drm.c`,
  `cg_drm.h` and `platform.h` are deleted in favour of gpuplat's
  `sdk/gallium/libdrm.c` and `cg_drm.h` (same records), as decided in
  round 2.
- **Service header**: every unit of the module (nvkm, nvif, the 18 nouveau
  DRM units, `i2c-algo-bit.c`, the glue) is compiled with
  `nouveau61/include/ciuki_nv61_linux.h` forced first; it includes the
  layer's `ciuki_linuxdrm.h` and adds only what nouveau needs beyond it:
  MMIO through the owner (ioremap cookies; addresses outside the cookie
  range are layer mappings and are accessed directly), the PCI device
  model of the owner's function (`struct pci_dev` embedding the layer's
  `struct device`), I2C core entry points and records, DMI (no table), VGA
  ports, the critical-temperature power-off, the runtime-PM/PCI-PM/
  switcheroo calls as recorded no-ops (the device is always active, lead
  decision 7), and `module_param_named` accessors (16.3). The 32 one-line
  `linux/*.h` headers of the round-1 universe are gone (the layer's own
  serve); `lib/rbtree.c` is the layer's (linked, not compiled twice).
- **Link**: `build.py` `combine` is `scripts/linuxdrm_combine.py`
  `combine_module` against the layer's combined object: the module
  defines no layer name, its 151 references to the layer take the
  `linuxdrm__` namespace, it exports only `nv61_*` (12 functions) and
  needs only the layer's seam and the kernel's `memcpy/memset/strcmp/
  strlen`, 64-bit division helpers and stack protector (i686 kernel
  flags, `tests/host/test_nv30_port.py`).
- **Seam** (`nv61.h`): `nv61_bind(io, cfg, owner, &nv)` replaces
  `nv61_create` and the round-1 channel harness (`nv61_chan_*`): it reads
  PMC_BOOT_0 through the owner (D2: anything outside NV30-NV4x/NV6x is
  `-ENODEV` after that one read), runs nouveau's own module init once per
  boot (`nouveau_drm_init`, which registers `nouveau_drm_pci_driver`), then
  `linuxdrm_bind` with a probe that builds the owner's PCI function,
  matches the driver's ID table as `pci_match_one_device` does and calls
  `nouveau_drm_probe` (detect-only nvkm device, aperture removal, the full
  nvkm device, `drm_dev_alloc`, `nouveau_drm_device_init`,
  `drm_dev_register`). `nv61_unbind` is `linuxdrm_unbind`
  (`nouveau_drm_remove`). Clients use the layer's files and ioctls on
  `nv61_device()`. `nv61_smoke` makes one fence round trip on the kernel
  channel. The nv2d probe (`nv2d/nouveau61_platform.c`) is rebased on
  `nv61_bind`/`nv61_smoke`/`nv61_unbind`; the layer's kernel platform
  (`linuxdrm_init` with the kernel's pages, time and log) is fx-gpuplat's
  kernel integration, and without it the probe records `drm=layer-absent`.

### 16.2 D3 implemented: the owner's VRAM outside the 3D heap

Pre-NV50 nouveau gives TTM a plain range manager over `[0, ram_user)`
(`nouveau_ttm.c:180-200`, `:317`) and uses the TTM offset as the GPU's VRAM
offset (`nouveau_bo.c:940-941`), so the first VRAM object (the NV17 fence
page) would land at offset 0, inside the owner's scanout. The module
therefore pins nouveau buffer objects over `[0, vram_first)` and
`[vram_first + vram_bytes, ram_user)` (`linuxdrm_owner`'s 3D heap) at the
first point where TTM exists and nothing is allocated: the
`nouveau_bios_init` slot of `nouveau_drm_device_init`
(`nouveau_drm.c:597-603`; `nouveau_bios.c` is a display unit, stubbed in
`excluded_drm.c`; when it is compiled its two entry points are renamed by
the build and called from the slot after the reservation). Placement uses
the documented drm_mm rule of TTM's range manager (`ttm_range_manager.c`:
`DRM_MM_INSERT_BEST` without `TTM_PL_FLAG_TOPDOWN`; `drm_mm.c`: the
smallest hole that fits, from its bottom): the head object fills
`[0, vram_first)` of the empty manager, a temporary heap-sized object the
heap, the tail object the only hole left, and the temporary object is
released. Each offset is checked; a mismatch fails the bind with a record.
The release is in the `nouveau_bios_takedown` slot, before `nouveau_ttm_fini`.
Host evidence: `vram_available` equals the heap minus the fence page
(nouveau subtracts pinned VRAM, `nouveau_bo.c` `nouveau_bo_pin`), the
colour target of the client triangle lands inside the heap.

### 16.3 What the owner replaces (registration, not features)

- PCI core: `pci_register_driver` records the driver; the probe of 16.1
  is the only match; configuration cycles, capabilities and the expansion
  ROM go through the owner (`struct nv61_io`).
- Runtime PM, PCI PM, vga_switcheroo, VGA arbiter, aperture removal:
  recorded no-ops or the answers Linux gives for an active device without
  runtime PM (`ciuki_nv61_linux.h`; `excluded_drm.c`).
- Module options: `module_param_named` defines, next to each static
  parameter, `ciuki_nv61_param_<name>()` returning its address;
  `nv61_bind` sets `nouveau.config`/`nouveau.debug` from the owner's
  `cfg`/`dbg` strings (copied into the instance: nvkm keeps the pointers,
  `nvkm_device_ctor`). Every other parameter keeps its upstream default
  (`nouveau_vram_pushbuf` 0: push buffers in GART).
- Display, legacy VBIOS tables, fbcon, hwmon, VGA switching: until the
  display units are compiled (16.9) the module is headless (no CRTC, so
  `nouveau_drm_device_init` skips `nouveau_display_init`,
  `nouveau_drm.c:603-607`); `nouveau_display_create`, `nouveau_bios_init`
  and `nv04_disp_new` are the only excluded entry points the bind reaches.
- NV50+ copy and fence classes, Tegra: refusals, never reached on these
  chips (`nouveau_bo.c:1012-1067`, `nouveau_drm.c:330-360`).
- The layer amendments the module needed are in
  `gpu-platform-complete.md` section 15 (items 11, 13, 14 applied, 12
  and 16 module-side, 10 and 15 requested).

### 16.4 Verified submissions (lead decision 2; gpuplat D5)

Listed changes (`third_party/linux-nouveau-6.1.100/PATCHES.md`; the
vendored bytes stay identical to the release archive; `nouveau61/build.py`
applies the unified diffs of `nouveau61/patches/` exactly, no fuzz, to
copies under `build/nouveau61-patched/` that are compiled instead):

1. `nouveau_gem.c` `nouveau_gem_ioctl_pushbuf`: after validation and
   relocations, `ciuki_nv61_vpush_verify` copies every pushed range into a
   kernel buffer object, verifies the copies (`verify.c` against the
   channel's shadow) and the NV25+ CALL loop CALLs the copies
   (`ciuki_nv61_vpush_addr`); at `out:` the copies are fenced with the
   submission's fence (`ciuki_nv61_vpush_end`).
2. `nouveau_abi16.c` `nouveau_abi16_chan_fini`: the channel's verifier
   state, spare copy object and program area are released after
   `nouveau_channel_idle`; `nouveau_abi16_ioctl_gpuobj_free`: after
   `nouveau_channel_idle` and before the object is destroyed, the verifier
   forgets it (`ciuki_nv61_vpush_object_fini`, 16.12).
3. `nvif/driver.c` (16.7).

`nouveau61/vpush.c` (glue):

- **Objects**: the verifier's view is rebuilt at every submission from
  nouveau's own records: the channel's whole VRAM (`[0, ram_user)`) and
  GART DMA objects (`chan->vram`, `chan->gart`), each NOTIFIEROBJ_ALLOC
  DMA object over its notifier memory (`nouveau_abi16.c:566-597`), each
  GROBJ_ALLOC object with its class; a handle that left the list is
  removed from the shadow. An object created by any other path (the NVIF
  ioctl) is unknown, and its bind is refused. Each buffer of the
  submission is placed from TTM's record (`bo.resource->mem_type`,
  `nvbo->offset`), never from the client's `presumed` fields (16.12).
- **Copies**: one buffer object of the kernel's own client
  (`nouveau_bo_new(&drm->client, ...)`, as the channel push buffers and the
  fence page): no GEM handle names it, so no client can map it; in the
  domain of the channel's push buffer (which the push DMA object covers,
  `nouveau_chan.c:188-235`); pinned and mapped while the submission runs,
  fenced afterwards (TTM keeps it until the fence signals), kept as the
  channel's spare when idle. Layout: per range two spare words and the
  range, a RET stub (CALLed for a range a sync already ran). The fragment
  program area is a second kernel object per channel, pinned for the
  channel's life (16.5, 16.12). Ranges must be 4-byte aligned, inside their
  object and at least the suffix long (upstream checks none of this before
  its CALL).
- **Sync** (the module's side of amendment 10): before a drawing burst
  whose fragment program or index data the verifier reads, the verified
  words before the burst header are CALLed (a partial range ends at a RET
  written over the header, restored after), an NV17 fence is emitted and
  waited for, and `NV04_PGRAPH_STATUS` (0x400700) is polled to 0, as
  nvkm's `nv04_gr_idle` does. Counted in `nv61_stats.verifier_syncs`.
- **Refusals**: `-EACCES`/`-EINVAL` with one record each
  (`[nouveau61] pushbuf refused on channel N: range r word w subc s class c
  method m data d: <rule>`), counted in `nv61_stats.refused_pushes`;
  nothing of a refused submission is queued after its last sync.

### 16.5 Kernel copies of what the GPU fetches by content (lead decision 3)

**Fragment programs (done).** The verifier's reader gained three optional
callbacks (`verify.h` `own_begin/own_append/own_end`): the scan hands every
16 bytes it read (instructions and their inline constants) to the kernel,
so the kernel's copy is exactly what was checked, with no second read.
At the end of the program the kernel writes `FP_ACTIVE_PROGRAM` = copy
address | the `DMA_TEXTURE0/1` selector that names the channel's whole DMA
object of the copy's domain (Mesa binds `DMA_TEXTURE1` to the GART object,
`nv30_screen.c`), on the draw's 3D subchannel, into the two words before
the burst header: the burst's sync has executed them, and every range
starts with two spare words. The burst is then CALLed from that method.
The sync of each drawing burst waits for idle before the scan, so every
earlier program copy has been fetched: one 128 KiB area per channel (the
scan's bound: 4096 instructions, each with a constant) serves every draw.
The area is pinned for the channel's life, not part of a submission's copy
object: a primitive can continue in the next submission (16.12), and the
GPU keeps fetching the program the BEGIN's submission named. If neither
selector names a whole DMA object of the copy's domain the draw is
refused ("the fragment program copy is out of the GPU's reach"). The
shadow keeps the client's value; every draw gets its own copy and method.
Host evidence: the 3D engine's `FP_ACTIVE_PROGRAM` after the client
triangle names GART memory outside the client's program object, and the
pixels are right.

**Index data (remaining).** `VB_INDEX_BATCH` reads the index buffer named
by `IDXBUF_OFFSET`/`IDXBUF_FORMAT`; the same mechanism applies (copy the
span the burst's batches read while the verifier reads it, write
`IDXBUF_OFFSET`/`IDXBUF_FORMAT` naming the copy before the burst, rebase
the batch start fields in the copy). Until then section 15.1 limit 1
stands for index data: on real hardware the GPU fetches the client's index
buffer after the ioctl returns, so the client's CPU (GART) or another of
its channels could rewrite it between the scan and the fetch.

### 16.6 Texture units and refusals with a record (lead decisions 4 and 8)

Mesa's nv30 driver advertises 16 fragment samplers on RANKINE and CURIE
(`nv30_screen.c:399-401`, unconditional) and indexes every texture method
by unit (`nv30_fragtex.c:36-149`: the 8-word block `TEX_OFFSET..
TEX_BORDER_COLOR` at 0x1a00 + 0x20u, `TEX_FILTER_OPTIMIZATION(u)` at
0x0b00 + 4u, on CURIE `TEX_SIZE1(u)` at 0x1840 + 4u). The upstream method
definitions stop at 8 units: Mesa's `nv30-40_3d.xml.h` (rnndb of
2012-02-10) and envytools `rnndb/graph/nv30-40_3d.xml` at its latest
revision for that file, `058c4f7092a2bda5e8bafede26c0e5710a22dd34`
(2015-06-29, "rnndb/nv40: add base vertex"), both give the TEX arrays a
length of 8 and `TEX_FILTER_OPTIMIZATION` a length of 4. Decision 4 as
applied:

- units 8-15 are refused, with the rule "texture units 8-15 have no
  upstream method definition" (0x1b00-0x1bff, 0x0b20-0x0b3c, CURIE
  0x1860-0x187c);
- the family (`sdk/gallium/nouveau/nv30_family.c`) reports 8 fragment
  samplers and sampler views (a wrapper of the screen's
  `get_shader_param`), so GL clients see `GL_MAX_TEXTURE_IMAGE_UNITS` 8
  instead of refused submissions;
- `TEX_FILTER_OPTIMIZATION` of units 4-7, which the driver writes for every
  enabled unit and whose texture blocks the rnndb defines, is admitted as
  a driver-written method (`gen_methods.py` `indexed_driver_methods`;
  RANKINE 747, CURIE 765 methods admitted). Before, any client using more
  than 4 textures was refused there.

Decision 8: a RANKINE mip chain shorter than the full chain of its log2
sizes is refused with "partial RANKINE mip chain (refused until a board
shows the MAX_LOD fetch limit)" when level 0 fits; a vertex buffer at or
above 256 MiB with "VTXBUF bits 28-30 outside the rnndb OFFSET mask (a
vertex buffer at or above 256 MiB)". Each refusal is a record (16.4).

### 16.7 Upstream defect of section 12 item 1

`nvif_driver_nvkm` (`nouveau_nvif.c`) has no `.fini`; `nvif_driver_init`
(`nvif/driver.c:51`) called it when `.init` failed. Listed change 3 makes
the call only when `.fini` exists. Round 1's private copy of the driver
table in `device.c` is gone; `nouveau_nvif.c` is compiled unchanged.

### 16.8 Host evidence (round 4)

`tests/host/test_nv30_port.py` (all `nice -n 19`, ASan+UBSan, `-m32`):
the i686 kernel object (230 units: 224 upstream, of which 221
byte-identical and 3 with the listed changes, and 6 glue units) against
the layer's object; `nv2d/nouveau61_platform.c` with the kernel flags
against its exports; the listed changes against the hashes of PATCHES.md;
the verifier unit test (174 checks); then the
module on the NV40 and NV34 models: refusal of NV25/NV04/NV05/NV50/lost
boards after one read and before any Linux code; bind with the VBIOS from
PROM, the owner's PCI ROM copy or the platform shadow (`nouveau.debug=
bios=debug` shows the source); the owner heap reserved; the kernel channel
in GART with NV17 fences; a fence round trip; a client file with
GETPARAM, CHANNEL_ALLOC, GROBJ (foreign class refused), NOTIFIEROBJ; the
triangle of 15.3 from a client buffer object through GEM_PUSHBUF (copied,
verified with a sync, the copy CALLed, the program from a kernel copy,
1152 interpolated pixels), then the same triangle as one primitive
split across two submissions (16.12 item 4); five hostile submissions
refused and recorded with nothing reaching the GPU and the owner's VRAM
unchanged; the object lifetimes of 16.12 items 1-3; 4,600
verified submissions wrapping the kernel ring in order; two channels of
one client interleaved; teardown leaving only the caches Linux keeps (the
radix-tree preload pool, the task's `struct pid`).
`tests/host/test_gallium_nv30.py` (Mesa nv30 on the in-process fixture,
16.9) and `tests/host/test_linuxdrm.py` (gpuplat's tiers with the
amendments of 16.3) pass.

### 16.9 Remaining, in the lead's order

- **Client on the real units**: the Mesa tier needs a 32-bit Gallium
  profile (gpuplat 7.6; amendment 15) and the kernel side of client
  mappings (gpuplat 12.9); the in-process fixture stays until then.
  libdrm_nouveau through the shared personality on the real units (a
  `-m32` tier without Mesa) is the next step that needs neither.
- **Index data copies** (16.5).
- **Kernel link** of the module and the layer (lead decision 1: after the
  DRM units, which are now built and linked against the layer) — for the
  lead.
- **Display**: dispnv04 KMS, connectors, `nouveau_bios.c` (DCB/encoder
  tables), the CH7006/SIL164 encoders, the display-owner switch from
  VBE/nv2d to KMS (`build.py` `LATER[4]`, 35 units); needs the layer's
  KMS objects and legacy helpers (gpuplat 4.8, `LINUXDRM_SVC_KMS`). Not
  started this round. Compile probe on 2026-11-25 (`-fsyntax-only`, i686,
  the module's flags and includes, implicit declarations as errors): 24 of
  the 34 units of `LATER[4]` compile against today's layer; the other 10
  need the fbdev records (`nouveau_fbcon.c`, `nv04_fbcon.c`: fbcon, which
  the owner replaces), `acpi/video.h`, `acpi/button.h`, `linux/hwmon.h`,
  `linux/apple-gmux.h`, `linux/mxm-wmi.h`, `linux/tty.h` and the VGA
  arbiter/switcheroo declarations (`nouveau_acpi.c`, `nouveau_backlight.c`,
  `nouveau_hwmon.c`, `nouveau_vga.c`: registration the owner replaces),
  and `drm/drm_plane_helper.h`, `drm/drm_probe_helper.h` (KMS helpers,
  to vendor from the same release with their units).
- **DDX 1.0.1 on xddx**: waits for fx-xddxinteg (`wt/xddxinteg`, 12
  commits ahead, not in `wt/beta-img53L` on 2026-11-25).
- **DOS hand-off**: dispnv04's VGA state save/restore (`hw.c`) with the
  display units.

### 16.10 Decisions needed (round 4)

1. **Merge**: the two conflicted files are resolved in the tree and still
   unmerged in the index (`UU`); the lead stages and commits.
2. **Listed changes 1-3** and the build-time patch mechanism (vendored
   bytes unchanged, exact diffs in `nouveau61/patches/`), or in-place
   edits with recorded hashes. Change 2 now also has the GPUOBJ_FREE hook
   of 16.12 item 2.
3. **Layer amendments 13 and 14** applied in `linuxdrm/` (gpuplat's
   files): adopt, change or replace in gpuplat round 5.
4. **Sampler count 8** reported by the family (16.6), a deviation from the
   upstream driver's answer, made in CiukiOS glue.
5. **Kernel link** now (16.9).
6. Boards: NV3x and NV4x (and a PCIe NV4x) for the D3 reservation on real
   VRAM, the sync's PGRAPH idle, the program copies and the refusal
   assumptions of 15.1.

### 16.11 Evidence each round-4 piece needs

| Piece | Host | QEMU | Real board | Tester logs |
| --- | --- | --- | --- | --- |
| Module on the layer (bind, probe, teardown) | done (models, ASan/UBSan, -m32) | impossible (no NVIDIA device) | needed (POSTed NV34, NV40; PCIe NV4x) | yes (`[3d] nouveau61 probe`, layer records) |
| D3 reservation | done (offsets checked, heap placement) | impossible | needed (scanout intact while 3D allocates) | yes |
| Verified submissions, sync, program copies | done (triangle, hostile, ring, channels) | impossible | needed (timing of syncs, PGRAPH idle) | yes (refusal records) |
| Texture units 8-15 / sampler count | done (unit test, Mesa tier) | — | needed (units 4-7 on a board) | — |
| Mesa on the real units | blocked (32-bit Gallium profile, client mappings) | — | — | — |
| Review corrections (16.12) | done (unit test, module on the models, mutants) | impossible | needed (program re-fetch on FP_ACTIVE_PROGRAM, per-object surface state, primitive rule) | yes (refusal records) |
| Display, DDX, DOS hand-off | not started | boot smoke only | needed | yes |

### 16.12 Review corrections (second session of round 4)

The round's code was reviewed before its report; five defects were found
and corrected, each with a host test that fails on the old code (mutant
runs in `build/codex/nv30-report.md`):

1. **Buffer placement came from the client.** `vpush.c` classified each
   buffer by `presumed.domain == NOUVEAU_GEM_DOMAIN_VRAM`; `validate_list`
   (`nouveau_gem.c:561-566`) leaves the client's presumed fields as they
   are when the offset is right and any domain bit matches, so a VRAM
   object given as VRAM|GART was registered as a GART buffer at its VRAM
   offset, and a clear through the channel's GART DMA object at that
   offset was admitted (the old code let the 3 methods reach PGRAPH in the
   test). TTM's record now decides (`bo.resource->mem_type` VRAM or TT,
   `nvbo->offset`); any other placement is refused with a record.
2. **Freed objects.** PFIFO resolves the handle of every object method
   (0x0180-0x01fc) to the instance address when the method runs (Linux
   6.1.100 `nvkm/engine/fifo/nv04.c:153`, `nv04_fifo_swmthd`: "handle ->
   instance", the looked-up instance read from PFIFO 0x003258 is what the
   engine receives as data); the channel's context keeps
   that address after GPUOBJ_FREE, and nvkm may give the instance to
   another object. The shadow noticed a free only at the next submission
   and only when the handle had not been reused, so a notifier freed and
   created again under the same handle made the old DMA slot valid again.
   Listed change 2 now calls `ciuki_nv61_vpush_object_fini` from
   `nouveau_abi16_ioctl_gpuobj_free` (channel idle, object not yet
   destroyed), and `nv61_vfy_remove` poisons every shadow register naming
   the handle with `NV61_VFY_POISON` (~0, which upstream refuses as a
   GROBJ or channel handle, `nouveau_abi16.c:291`, `:463`; the module
   refuses a notifier named ~0): the next use is refused until the client
   sends the method again, which makes PFIFO look the handle up afresh.
3. **Engine state of a freed object.** `nv61_vfy_remove` cleared the 3D
   register shadow when the 3D object was freed and then admitted a new 3D
   object, although that state is the channel's context and the hardware
   keeps it. A freed 3D, M2MF, SIFM, SURFACE_2D or SURFACE_SWZ object now
   retires its group on the channel: the shadow keeps the state and a
   second object of the group is refused (upstream creates one of each per
   channel, `nv30_screen.c:632-810`, and frees them with the channel). The
   one-object rule now also covers the two surface groups, whose state the
   verifier shadows per object.
4. **Primitives across submissions.** libdrm submits a full push buffer
   between VERTEX_BEGIN_END and its STOP (`nv30_push.c` BEGIN_NI04 →
   PUSH_SPACE → `pushbuf_flush`). The program copy lived in the
   submission's copy object, which goes back to TTM at its fence when the
   channel already has a spare, while the GPU still fetches the program
   for the rest of the primitive: in the host test the client's new GART
   objects took that memory and the GPU ran the client's bytes as the
   fragment program. The area is now per channel (16.5).
5. **State inside a primitive.** The draw state (render targets, fragment
   program, textures) is checked at VERTEX_BEGIN_END, and nothing stopped a
   client from changing it before the vertex batches. Between the BEGIN
   and its STOP the verifier now admits only vertex data on the 3D
   subchannel, also in a submission that continues the primitive: the
   STOP or a new BEGIN, VB_ELEMENT_U16/U32, VB_VERTEX_BATCH, VERTEX_DATA
   and VB_INDEX_BATCH (`nv30_vbo.c:345-542`, `nv30_push.c:259-280`,
   `nv30_draw.c:140-197`), and the immediate vertex attributes of
   `nv30-40_3d.xml.h` (VTX_ATTR_3I 0x0a80-0x0aff, EDGEFLAG 0x145c, 3F
   0x1500-0x15ff, 2F/2I/4UB/4I 0x1880-0x19ff, 4F 0x1c00-0x1cff, 1F
   0x1e40-0x1e7f), which upstream's 3D blit sends inside its quad
   (`nv30_transfer.c:344-366`; the Mesa tier found it on NV40 when the
   first version of the rule refused 0x1580). None reaches memory. In depth for the program copy: an FP_ACTIVE_PROGRAM inside
   the drawing burst itself is refused (it would follow the kernel's
   method); no burst reaches that rule today, because an incrementing
   burst from 0x08e4 to 0x1808 crosses methods the tables refuse
   (0x0b20-0x0b3c).

Also corrected: a round-3 unit-test case sent VERTEX_BEGIN_END 5 and 0 as
one incrementing burst (the 0 went to VB_ELEMENT_U16) and left its
primitive open, which rule 5 then refused; it now sends BEGIN and STOP as
two methods. `tests/host/test_nv30_port.py` applies every listed change
and compares both hashes with PATCHES.md.

Assumptions a board must confirm: PGRAPH fetches the fragment program
again when FP_ACTIVE_PROGRAM is written with the same address and new
contents (the kernel writes it before every drawing burst); the per-object
surface state matches the hardware while each group has one object (the
2D surface registers are channel context; whether SURFACE_2D and
SURFACE_SWZ share any of them is not settled by the sources read); index
data is still fetched from the client's buffer (16.5).

## 17. Round 5 (2026-11-25, fx-nv30)

Lead inputs (directive section "Round 5", 2026-11-25 09:16): listed changes
1-3 accepted (change 2 with the GPUOBJ_FREE hook); the layer amendments 11,
13 and 14 stay until fx-gpuplat round 5 and are listed with their exact diff
(`gpu-platform-complete.md` section 16); the family reports 8 samplers; the
round-4 verifier restrictions are accepted; the kernel link waits for gpuplat
amendment 15 and the real-unit Mesa test; this lane is not merged into the
integration before fx-gpuplat round 4. Items of this round, none of which
needs gpuplat round 4: (1) index data from a kernel-owned copy with mutant
tests, (2) the 32-bit libdrm_nouveau test on the real units, (3) GeForce 7
and the C51/MCP6x IGPs, (4) the DOS hand-off.

### 17.1 Index data from a kernel-owned copy (round-4 decision 3, second half)

`VB_INDEX_BATCH` (`nv30-40_3d.xml.h:1549-1553`: START 0-23, COUNT-1
24-31) fetches indices at `IDXBUF_OFFSET` + START × size through the
DMA_VTXBUF slot `IDXBUF_FORMAT` bit 0 selects (TYPE U32 0x00 / U16 0x10,
`:1540-1547`). Upstream emits `IDXBUF_OFFSET` and `IDXBUF_FORMAT` as one
burst before `VERTEX_BEGIN_END` and then the batches, at most 2047 batch
words of 256 indices per burst (`nv30_vbo.c:477-511`); only the NV40 class
0x4097 uses it (`:480`), NV3x and the nv44 class inline the indices.

The kernel copy cannot be named by a method of the kernel's own before the
burst, as the fragment program copy is (16.5): the batches come after
`VERTEX_BEGIN_END`, upstream never sends a state method inside a primitive,
and the round-4 rule refuses one. So the kernel names its copy where the
client names its buffer:

- the channel's **index area** (`vpush.c` `struct vchan idx`): a kernel
  buffer object of `IDX_AREA` = 2 MiB (≥ 2047 × 256 × 4 bytes, one burst of
  upstream batches) in the domain of the channel's push buffer, created at
  the channel's first IDXBUF method, pinned and mapped for the channel's
  life; its address never changes, because the GPU's `IDXBUF_OFFSET` keeps
  naming it between submissions and a primitive can continue in the next
  one;
- the client's `IDXBUF_OFFSET` data word is rewritten in the kernel's copy
  of the stream to the area's address; its `IDXBUF_FORMAT` keeps the TYPE
  and takes the DMA_VTXBUF slot that names the channel's whole DMA object of
  the area's domain (the client's own slot when it does). The shadow keeps
  the client's values: the scan reads the client's indices through them.
  `nv61_vfy_state` records what the GPU holds (`idxown`, `idxfmt`,
  `idxsel`), committed with the rest of the shadow at each sync;
- each batch's indices are copied into the area exactly as the scan read
  them (one read, verify.h `idx_copy`), and the batch word's START is
  rewritten to the copy's position (`rewrite`). Every burst with a batch is
  preceded by a sync that waited for the GPU to be idle (the predicate of
  `range()` since round 3), so each burst fills the area from its start.

Refusals, each with its record: a batch on a channel whose GPU
`IDXBUF_OFFSET` does not name the area ("index batch without an
IDXBUF_OFFSET naming the kernel's index area"); a DMA_VTXBUF slot that no
longer names the area's whole object at the batch ("the index copy is out of
the GPU's reach"); a burst larger than the area; no area within the 32-bit
`IDXBUF_OFFSET`. With these, section 15.1 limit 1 no longer holds for index
data: the GPU never fetches the client's index buffer. The design requires
the sync service (`own_index` checks it); without the callbacks the verifier
behaves as before (the Gallium fixture).

Host evidence (`tests/host/test_nv30_port.py`): the verifier unit test
(case 18: rewrites, copies, rebasing across two batches of one burst and the
refill of the next burst, the VRAM-area slot switch, five refusals) and seven
verifier mutants, each a safeguard taken out of a scratch copy of
`verify.c`, all caught; on every chip model an indexed triangle through
`GEM_PUSHBUF` whose index buffer the model's hook rewrites (to indices far
past the vertex buffer) when `VB_INDEX_BATCH` reaches PGRAPH, before the
fetch: 1152 correct pixels, the GPU's `IDXBUF_OFFSET` outside the client's
object; the same primitive split across two submissions; and module mutants
(`vpush.c` without index copies: the model fetches vertex 0x7000 and the
frame check fails; without program copies: `FP_ACTIVE_PROGRAM` names the
client's program).

### 17.2 libdrm_nouveau 2.4.110 on the real units (-m32)

`tests/host/nv30_libdrm_client.c`: libdrm 2.4.110's `nouveau.c`,
`pushbuf.c`, `bufctx.c`, `abi16.c` compiled unchanged with the gpuplat
recipe's flags, defines and forced include (`sdk/gallium/build.py`
`LIBDRM_NOUVEAU`, `drm_platform.h`), over gpuplat's personality
(`sdk/gallium/libdrm.c`), all `-m32` in the module test's process: the
display ioctl is a DRM file of the bound module (one copy of the argument,
the reply bytes back), `CG_DRM_IOCTL_MAP` is `mmap(2)` of the file through
its `f_op->mmap` (`nouveau_driver_fops.mmap = drm_gem_mmap`,
`nouveau_drm.c:1233`; `tests/host/nv30_port_linux.c` `nv30t_mmap_op`). The
client does what Mesa's screen and draw do: `nouveau_drm_new` (DRM 1.3.1,
NVIF), `nouveau_device_new` (NVIF NEW of NV_DEVICE, `NV_DEVICE_V0_INFO`),
`nouveau_client_new`, an nv04_fifo channel, `nouveau_pushbuf_new` (learns
the suffix), bufctx, the 3D object and a notifier, four buffer objects
mapped through the personality, the indexed triangle of 17.1 with
relocations (`nouveau_pushbuf_reloc` LOW/OR), kick, `nouveau_bo_wait`, a
scanout clear the kernel refuses, a submission after it, the 3D object
deleted and created again through NVIF, and the teardown through libdrm.

Findings:

1. **Engine objects through NVIF (listed change 4, proposed).** libdrm
   2.4.110 creates engine objects on an abi16 channel through the NVIF
   ioctl before it tries `GROBJ_ALLOC` (`abi16.c` `abi16_object`: "try NVIF,
   if supported, before calling func"; `nouveau.c` `nouveau_object_init`).
   `usif_object_new` keeps only a route/token record of such an object
   (`nouveau_usif.c:36-102`), and the round-4 verifier built its view from
   abi16's records only, so on the real units every bind of Mesa's 3D
   object was refused (the Gallium fixture had registered NVIF objects
   itself and could not show it). Listed change 4 (`nouveau_usif.c`,
   `0004-usif-verifier-objects.patch`) reports an object created on an
   abi16 channel to the verifier after nvkm created it (the channel
   `nouveau_abi16_usif` resolved, the handle, the class) and a successful
   NVIF DEL; `vpush.c` keeps them per channel (`vusifs`), adds them to the
   view in `sync_objects`, and poisons the shadow at DEL as for
   `GPUOBJ_FREE`.
2. **Upstream: NVIF DEL answers 1.** `nvkm_ioctl_del` returns 1 for a
   deleted object (`nvkm/core/ioctl.c:162`), so `usif_ioctl`'s
   `ret == 0 && DEL` branch never frees the usif record (a leak until the
   client closes) and the ioctl returns 1 to user space. Recorded, not
   changed; listed change 4 tests `ret == 1`.
3. **Upstream libdrm: refused submissions are only printed.** For an
   immediate pushbuf `nouveau_pushbuf_kick` returns `pushbuf_validate`'s
   result, not the submission's (`pushbuf.c:787-788`); the refusal is the
   "kernel rejected pushbuf" line. The test reads the kernel's counter.
4. **Build:** libdrm needs a 64-bit `off_t` (`libdrm_macros.h:76-80`); Meson
   always compiles with `-D_FILE_OFFSET_BITS=64`, so the -m32 tier does.
   The libdrm units take the gpuplat sanitizer tier's exemptions
   (`pointer-overflow`: `pushbuf.c:655` adds to a NULL `cur`).

### 17.3 The DOS hand-off: the owner-stop/restore contract

The other 3D owners follow one contract (`matrox3d_owner_stop`,
`intel3d_owner_stop`, `sis3d_owner_stop`, called from their 2D driver's
stop under the presenter before a mode change revokes the 2D owner's
mappings): the qualification of the generation ends, the render3d service
is closed (a service quarantined with nothing in flight stays retained and
does not block; anything busy keeps the refusal), the 3D owner's claims go,
and the 2D stop proves the engine idle; restore is the 2D start of the new
mode and a fresh qualification in the new generation. For the 6.1.100 port:

- `nv2d/engine.c` `stop`: while the engines are lent, the port's owner stop
  (`struct nv2d.port_stop`, set by `adapter.c` `nv2d_nv61_lend`) runs first;
  when it gives the engines back the 2D stop proves PFIFO and PGRAPH stopped
  (`pfifo_off`: pusher, puller, caches and DMA push off, PGRAPH not busy;
  a failed proof quarantines the 2D owner and the mode set falls back to
  VESA). The v3.3 port has no owner stop: a live client of it keeps the
  refusal, as before.
- `nv2d/nouveau61_platform.c` `nv2d_nv61_owner_stop` → `port_down`, the
  teardown the probe also runs: render3d close, `nv61_unbind`
  (`nouveau_drm_remove`; `-EBUSY` while a DRM file is open, nothing
  changed), bus mastering off, the probe's claims released; a failed remove
  or a quarantined layer device loses the port (retained, never reused) and
  the 2D stop's proof decides.
- Restore: nothing of the old generation is reused. A VBE mode set or a DOS
  program may write any VRAM below its frame size, the VBIOS may reprogram
  the board; Windows 98 likewise manages the video memory of a full-screen
  MS-DOS session itself (Resource Kit `wrkc25_3.htm`: the PIF settings
  "Retain video memory" and "video memory usage").

Today the module is bound only inside the probe's presenter section, so
the owner stop is reached only once the kernel link (round-4 decision 1)
keeps it bound with a render3d service; the probe already uses
`port_down`. Host evidence: `tests/host/nv2d_test.c` `lent_stop` (no owner
stop, a refusing one, one that keeps the engines, a busy PGRAPH, a
successful one turning off what nvkm left enabled); `nv30_port_test.c`
`test_dos_handoff` on NV40 and NV34 (unbind refused while a client is open
and the module unchanged; released after the client's close; all of VRAM
and the instance memory overwritten; a fresh bind in the new generation
draws correctly; no allocation left).

### 17.4 Upstream defect contained in glue: the accel teardown order

`nouveau_bo_move_init` queues the M2MF `SET_OBJECT` and
`SET_CONTEXT_DMA_NOTIFIES` on the kernel channel without a kick
(`nouveau_bo0039.c:97-109`). At teardown `nouveau_accel_ce_fini` idles only
`drm->cechan` (NULL before Kepler) and destroys `drm->ttm.copy`, which lives
on `drm->channel`; `nouveau_accel_gr_fini` then idles `drm->channel`, and
PFIFO executes the `SET_OBJECT` of the destroyed object (a CACHE_ERROR;
`nouveau_drm.c:313-357`). On Linux the first TTM move or fence kicks the
channel long before; the DOS restore (a bind, then an unbind before any
kick) reaches it, and `test_dos_handoff` showed it. `nv61_bind` (glue) now
ends with `nouveau_channel_idle` on the kernel channel; a failure unbinds
and returns the error. Module mutant: without it the restore's teardown
fails the model.

### 17.5 GeForce 7 and the nForce IGPs

**2D owner.** `nv2d/matches.h` takes the GeForce 7 rows of
`NVKnownChipsets` at the pinned donor commit (xf86-video-nv
`0b6619fe`, `src/nv_driver.c:307-368`: 016a, G70 0090-009d, G72 01d0-01df,
G73 0390-039e, G71 0290-029f), the AGP-bridged G7x 02e0-02e4 (Linux
6.1.100 `nvkm/engine/device/pci.c:972-976`), resolved through BAR0+1800 as
the donor's `NVPciProbe` does for 02E0 and 00F0 (`nv_driver.c:909-911`),
and the nForce IGP rows (`:377-386`). `nv2d_architecture` gives them
NV_ARCH_40 (`NVPreInit`, `nv_driver.c:1814-1840`); `dma_hw.c` restores the
G7x branches of `NVLoadStateExt` that the port had trimmed (`nv_hw.c`
968-975: 15 tile regions; 1214-1255: the 01D0/0240/03D0/0530 group and the
0090/0290/0390 case; 1306-1347: 60 tile words at 0x400d00, the tile config
at 0x400df0). 232 rows (168 + 64). Sources fetched read-only from
gitlab.freedesktop.org at that commit (`nv_driver.c` SHA-256
`80c6c124…cf8b5e`, `nv_hw.c` `afaad820…05dd7f`).

**3D.** `nv2d_3d_port` already sends chipsets 0x46/0x47/0x49/0x4b to this
port; nvkm compiles their device entries (`engine/device/base.c`: nv41 MMU
for NV47/49/4B, nv44 MMU for NV46/4C/4E/63/67/68). Mesa 21.3.9 picks CURIE
0x4097 for NV40-43/45/47/49/4B and 0x4497 for NV44/46/4A/4C/4E and NV63/67
(`nv30_screen.c:43-48, 548-571`); NV68 gets no 3D class there. The verifier
tables need no change: envytools `rnndb/graph/nv30-40_3d.xml` at
`058c4f7092a2` (SHA-256 `fbe43672…d9ce`) gives every NV40-variant method to
both classes (34 `NV40_3D-NV44_3D`, one `NV40_3D-`, none NV40_3D only).
Host models: `tests/host/nv40_gpu_model.h` gains the NV41 PCIE GART
(`mmu/nv41.c:35-37`, `vmmnv41.c:27-35`: 0x100800 = PT | 2, PTE = bus >> 7 |
1) and the NV44 GART (`mmu/nv44.c:39-52`, `vmmnv44.c:30-75`: four packed
27-bit page numbers, the PT named by its VRAM address), PRAMIN's top-down
512 KiB block mapping, and NV44-class RAMFC named by its VRAM address
(`fifo/nv40.c` `nv40_fifo_init` default case). NV4B (G73, 10de:0391) and
NV46 (G72, 10de:01d1) then pass every section of the module test (bind,
smoke, client, triangle, indexed triangle, hostile, 4,600-submission ring,
two channels, object lifetimes, libdrm, teardown), the verifier unit test
and the Mesa tier (classes 0x4097 and 0x4497).

**IGPs (recorded refusal).** Linux nouveau's IGP handling is a
classification and a size: `nvkm/engine/device/user.c:101-112` reports
chipsets 0x4c/0x4e/0x63/0x67/0x68 as `NV_DEVICE_INFO_V0_IGP`,
`fb/ramnv4e.c` reads the UMA size from PFB 0x10020c; nothing proves that
the firmware reserved that system memory from the OS, which Linux takes from
the firmware's memory map like any other reservation. There is no upstream
proof to port, so C51, C61 and MCP67/68 stay declined
(`uma_ownership_unproved`, `nv2d_uma`), now with their rows in the table so
a tester's log names them; the evidence a later proof needs is the board's
E820 map beside PFB 0x10020c and the chipset's top-of-memory registers.

### 17.6 Host evidence (round 5)

`tests/host/test_nv30_port.py` (ASan+UBSan, -m32): vendored hashes;
PATCHES.md with four listed changes; `methods.h`; the verifier unit test on
NV34/NV40/NV4B/NV46 (447 checks) and seven verifier mutants; the i686
kernel object (230 units: 220 byte-identical, 4 with listed changes) against the layer; the module on NV40, NV34,
NV4B and NV46 (each section of 16.8 plus 17.1-17.2), the DOS hand-off on
NV40 and NV34; five module mutants. `--ubsan` likewise.
`tests/host/test_nv2d.py`, `tests/host/test_gallium_nv30.py` (NV34, NV40,
NV4B, NV46). Commands and exit codes: `build/codex/nv30-report.md`.

### 17.7 Decisions needed (round 5)

1. **Listed change 4** (`nouveau_usif.c`, two hooks): without it no
   libdrm 2.4.110 client (Mesa) can bind an engine object on the real
   units.
2. **The bind's kernel-channel idle** (17.4), glue only.
3. **The index area** (17.1): 2 MiB of the push buffer's domain per
   channel that issues an IDXBUF method, pinned for the channel's life
   (inside `NV61_RAM_BUDGET`, 16 MiB of TT pages, when in GART).
4. **The DOS hand-off contract** (17.3) for this port, and whether the v3.3
   port should adopt the same owner stop (its lane), instead of refusing
   while a client is open.
5. **GeForce 7 in the 2D owner** (64 rows, the donor's trimmed branches)
   and the recorded IGP refusal.

### 17.8 Evidence each round-5 piece needs

| Piece | Host | QEMU | Real board | Tester logs |
| --- | --- | --- | --- | --- |
| Index copies | done (unit, mutants, race on 4 models) | impossible | needed (NV40-class index fetch from the area) | yes (refusal records) |
| libdrm on the real units, listed change 4 | done (4 models) | impossible | needed (Mesa GL client) | yes |
| Kernel-channel idle at bind | done (restore test, mutant) | impossible | needed (bind/unbind cycles) | yes |
| DOS hand-off | done (nv2d model, module restore) | boot smoke only | needed (DOS mode 13h/VBE after a GL program, after the kernel link) | yes (`[3d] nouveau61 stop` records) |
| GeForce 7 2D | done (nv2d model and adapter) | impossible | needed (G70/G71/G72/G73, AGP bridge) | yes |
| GeForce 7 3D | done (NV4B, NV46 models; Mesa tier) | impossible | needed (PCIe GART on real NV41/NV44 MMUs) | yes |
| IGP refusal | done (adapter, model) | — | — | yes (`declined=uma_ownership_unproved`) |

## 18. Round 6 (2026-11-25, fx-nv30)

Lead inputs (directive section "Round 6", 2026-11-25 10:20): listed change 4,
the idle wait at the end of `nv61_bind`, the 2 MiB index area per channel,
the DOS hand-off contract (17.3), GeForce 7 in the 2D owner and the recorded
IGP refusal are accepted; the v3.3 port (NV04-NV2x) adopts the hand-off
instead of refusing mode changes while a client is open. Items: that
adoption; host models for NV47/NV49 and the AGP NV4A with their tests; the
nouveau 1.0.1 DDX on xddx only if fx-xddxinteg has landed on the integration
(it has not: `git log wt/beta-img53L --oneline | grep xddxinteg` is empty at
10:53, integration head `fb8413388`). KMS waits for fx-gpuplat round 5.

### 18.1 The v3.3 port adopts the DOS hand-off

`nv2d/mesa_platform.c` `nv2d_mesa_owner_stop`, installed as the lent
engines' owner stop by `begin` through `adapter.c` `nv2d_mesa_lend` (the
lend both ports now use; `nv2d_nv61_lend` is a one-line alias). nv2d's stop
(`engine.c`, unchanged since round 5) calls it under the presenter before a
mode change revokes the 2D owner's mappings:

1. The qualification of the generation ends (`qualified`, `owner.ready`
   cleared; `ended` names the reason `owner_stopped` in later declines).
2. The open client is closed exactly as its CLOSE closes it (`mesa_owner.c`
   `close_device`: `nv_mesa_destroy`, i.e. nouveau's lastclose and
   `module_exit`, then `end`), under the render3d service's DRM lifetime
   exclusion and only with no request at work (`drm_users == 0`, drm.c
   `drm_use`). That pair guarantees no other DRM operation of the service
   is running or can start (drm.c: a user publishes its count before reading
   the exclusion, a closer takes the exclusion before reading the count).
   Inside that window, and only there, `stopping` lets the client's
   sections run under the stop's presenter (the presenter mutex is not
   recursive) and makes `end` give the engines back unlent instead of
   taking the 2D owner back itself (the take-back is the mode set's: its 2D
   start). The hardware probe never takes that path: it enters the
   presenter itself (`probe_enter`) and the stop refuses while it runs.
   Bus mastering, the 8 MiB of DMA pages and the heap claim (18.2) go.
3. The render3d service is closed (`render3d_close`: admission closed,
   backend detached). A service quarantined with nothing in flight stays
   retained and does not block (`render3d_close_retained`); a request at
   work, a CLOSE/OPEN/teardown holding the exclusion, or the probe keeps the
   refusal (`-EBUSY`, the mode set retries) with the client and the port
   untouched.
4. A lost port is never called again: bus mastering off, the engines go
   back unlent, the client, its memory and the heap claim stay retained for
   the boot, the service quarantined.

nv2d's stop then proves PFIFO and PGRAPH stopped (`pfifo_off`; a failed
proof quarantines the 2D owner and the mode set falls back to VESA).
Records: `[3d] nouveau-mesa stop result=... lost=... service=...`,
`stop refused=...`, `end ... stop=1`.

**Restore.** The new mode's 2D start (`nv2d_engine_init`, DM9) and a fresh
qualification in the new generation; nothing of the old generation is
reused (a VBE mode set or a DOS program may write any VRAM below its frame
size; Windows 98 manages a full-screen MS-DOS session's video memory itself,
Resource Kit `wrkc25_3.htm`, Apps.inf PIF flag `rvm` "Retain video
memory"). Under fx-mesanv lead decision 3 (2026-11-20) the port's
qualification is only its hardware probe inside the self-test check
`display.3d_qualification`, so after a hand-off OpenGL uses the software
provider until that check runs in a later generation. The probe was already
generation-bound before this round (`attach` admits only the probe's
generation), so the same holds after any mode change, hand-off or not.
Decision needed: allow the same probe again on the first OPEN of a new
generation (backend `prepare`, once per generation, only after a pass of
this boot), or keep decision 3 as is.

### 18.2 The 3D heap claim lives with the port's load (both ports)

`adapter.c` `nv2d_mesa_heap` claimed the heap (VRAM from the first MiB
after the scanout to below the owner's tail) once, pinned for the boot. The
heap starts in the mode it was claimed in, so a later, larger mode's
framebuffer (a game's lease, the desktop after a DOS session) overlaps it
and the mode set's framebuffer claim conflicts: the fx-q3exit failure class
("a device lost by a 3D fault never keeps VRAM a later mode's framebuffer
needs"; the contract's "the 3D owner's claims go"). Now:

- `nv2d_mesa_heap` claims in the current mode through one VA window reserved
  once for the largest possible heap (`vmm.h`: reserve once, replace after
  ownership is validated); a claim that cannot be activated is quarantined
  and never reused (no 3D for the boot), as before;
- `nv2d_mesa_heap_release` (new) quiesces it with an idle proof that revokes
  the CPU mapping and releases it; called only after a clean unload: the v3.3
  port's `end` (normal close and owner stop; a failed release quarantines
  the claim, the 2D take-back still runs), the 6.1.100 port's `port_down`
  after `nv61_unbind`. A lost port keeps it.

### 18.3 Claim audit: the 6.1.100 glue lost the port at every probe

The audit of the hand-off's claims found that `nouveau61_platform.c`
`claim_release` called `registry_release` on the BAR0-tail and RAMIN claims
that `claim_map` had activated. `core/registry.c` releases only a CLAIMED
claim or a QUIESCING one whose idle proof passed, so the release failed and
`lose()` marked the port lost at every probe: the probe then skipped the 2D
take-back (the desktop stayed in software rendering for the boot) and
logged `lost=1`. The glue was compiled with the kernel flags but never run
on the host. Fixed: the release quiesces first with a proof (the module is
unbound or was never bound; the mapping is revoked), a lost port's claims
are quarantined instead of released, and the VA window of each claim slot is
reserved once and reused (each probe reserved a new one). Host evidence: a
new test of the glue against the real registry (18.6), with the round-5
release as a mutant.

### 18.4 NV47, NV49 and the AGP NV4A; a correction to 17.5

**Models.** nvkm's device entries (`engine/device/base.c:654-729`): G70
(NV47: nv47 fb with nv41 RAM, nv41 MMU, nv17 MC, nv40 GR), G71 (NV49: nv49
fb, nv41 MMU), NV44A (NV4A: nv44 fb and MC, the NV04 MMU, nv44 GR). The host
model needed no new register behaviour; the chips differ in what nvkm
programs (tile regions `gr/nv40.c:183-226`, `gr/nv44.c:41-71`, RAM config
`gr/nv40.c:388-427`, RAMIN reservations `instmem/nv40.c:168-176` with
`nv44_gr_class` `gr/nv40.h:39-45`: 0x4a40 per vertex unit for NV47/NV49,
0x4980 for NV4A, RAMFC addressing `fifo/nv40.c` `nv40_fifo_init`). Mesa
21.3.9 picks CURIE 0x4097 for NV47/NV49 and 0x4497 for NV4A
(`nv30_screen.c:43-48`, `CURIE_4097_CHIPSET` 0x0baf, `CURIE_4497_CHIPSET`
0x5450). Devices: 10de:0091 GeForce 7800 GTX, 10de:0291 GeForce 7900
GT/GTO, 10de:0221 GeForce 6200 (AGP).

**Correction to 17.5.** The test fixture's configuration space offered an
AGP capability for every chip. nvkm types the device by its capabilities
(`engine/device/pci.c:1669-1671`) and `nv41_mmu_new`/`nv44_mmu_new` fall back
to the NV04 MMU on an AGP device (`mmu/nv41.c:53-55`, `mmu/nv44.c:68-70`), so
the round-5 NV4B and NV46 runs used the NV04 MMU's scatter-gather ctxdmas;
the NV41/NV44 PCIE GART code of the model was never reached. The fixture now
gives the PCIe parts (NV46, NV47, NV49, NV4B) a PCI Express capability and
`nv61_config.pcie`, the AGP parts (NV34, NV40, NV4A) the AGP one, and the
model counts GART walks and scatter-gather fetches: every chip's smoke
asserts the path its MMU takes (NV41 GART on NV47/NV49/NV4B, NV44 GART on
NV46, NV04 scatter-gather on NV34/NV40/NV4A) and that the other one was not
used. With that, NV46/NV4B pass again on the real GART path. On a real AGP
board with an agpgart bridge, nouveau would use the AGP aperture instead
(`nouveau_chan.c:224-229`, `drm->agp.bridge`); the bridge seam is gpuplat
4.6 and the port runs without it, as Linux does without agpgart.

**Record budget.** The shared layer keeps 512 records per boot
(`linuxdrm/port.h` `LDRM_RECORDS`), a production rate limit. One test
process plays one boot; with three more chips the NV4A records were dropped
and its log checks failed. `test_nv30_port.py` now runs the G7x/NV44A set
(NV47, NV49, NV4A, the DOS hand-off on NV4A and NV49) in a second process.

### 18.5 DDX 1.0.1 on xddx

Not started: fx-xddxinteg has not landed on the integration (18, first
paragraph). Plan unchanged (section 8).

### 18.6 Host evidence (round 6)

- `tests/host/test_mesa_lock.py` (Nouveau, ASan+UBSan, the real
  `mesa_platform.c`, `mesa_owner.c`, `drm.c` and now `render3d.c`):
  scenarios `handoff` (a mode change against two live Mesa submitters:
  refused while a request was at work, then the client closed and the port
  unloaded under the stop's presenter with no register access outside it,
  no presenter re-entry, no take-back; pages, bus mastering and the heap
  claim released; the qualification ended; a fresh probe in the new
  generation qualifies, claims the new mode's heap and serves a new client),
  `handoff_refused` (a request at work, a held exclusion, the probe: refusal,
  nothing touched), `handoff_lost` (the engines given back with nothing of
  the port called, everything retained), plus the earlier `concurrent`,
  `refused`, `probe`; six mesa_platform.c mutants, each caught by its
  scenario.
- `tests/host/test_nv2d.py`: the adapter test gains the lend with owner
  stops and the per-load heap claim (a larger mode's framebuffer conflicts
  with a held claim and claims once it is released; re-claim in the new
  mode with the same window; a quarantined claim never reused); the new
  `nv2d_nv61_platform_test.c` runs `nouveau61_platform.c` against the real
  `core/registry.c` (probe teardown, owner stop, lost unbind) with three
  mutants (the round-5 release, the heap kept, a lost port's claims
  released).
- `tests/host/test_nv30_port.py` (and `--ubsan`): NV47, NV49, NV4A through
  every module section, the DOS hand-off on NV4A and NV49, the per-chip MMU
  path assertions; the verifier unit test on seven chips (741 checks).
- `tests/host/test_gallium_nv30.py`: unmodified Mesa nv30 on NV47/NV49
  (0x4097) and NV4A (0x4497).

### 18.7 Decisions needed (round 6)

1. The restore's requalification (18.1): keep fx-mesanv decision 3 (the
   probe only in `display.3d_qualification`; software OpenGL after any mode
   change until then) or allow the same probe once on the first OPEN of a
   new generation after a pass of this boot.
2. The heap claim's new lifetime (18.2), for both ports.
3. The `stopping` window (18.1 item 2): the client's close inside the stop
   runs its sections under the stop's presenter, guarded by the DRM
   exclusion with no user.

### 18.8 Evidence each round-6 piece needs

| Piece | Host | QEMU | Real board | Tester logs |
| --- | --- | --- | --- | --- |
| v3.3 owner stop | done (lock test: race, refusals, lost port, mutants) | impossible (no NV device) | needed (DOS full screen and a Win32 lease while a GL program runs on an NV1x/NV2x) | yes (`[3d] nouveau-mesa stop` records) |
| Heap claim per load | done (adapter test; lock test) | boot smoke only | needed (a lease to a larger mode after a GL program) | yes (no `mode_refused` / claim conflict) |
| 6.1.100 claim release | done (glue test against the real registry, mutants) | impossible | needed (`[3d] nouveau61 probe ... lost=0` at a self-test boot, 2D accelerated afterwards) | yes |
| NV47/NV49/NV4A 3D | done (module, verifier, Mesa tiers; MMU path asserted) | impossible | needed (G70/G71 PCIe GART, NV44A on an AGP board) | yes |

## 19. Round 7 (2026-11-25, fx-nv30)

Directive section "Round 7" and its addendum (owner correction, 14:31).
Worktree `wt/nv30` at 1a6d74e69 (round 6) with
`git merge --no-commit --no-ff wt/beta-img53L` of 008d27d22 (fx-gpuplat round
5 on the integration); nothing committed. fx-gpuplat round 6 reached the
integration later (76ccc4bb2, merged at 8adc8d4e2) and is not in this merge
(19.2, 19.8).

### 19.1 The merge: the layer's versions win, the lane's copies go

The 14 conflicting files are resolved with the layer's text for everything
the layer owns and both sides' records for the rest:
- `gpu-platform-complete.md`: the integration's sections 13-15 kept; this
  lane's amendment requests renumbered 16-19 (with a status note: adopted or
  replaced by section 14 and the D2 amendment); the round-7 requests are
  section 20.
- `linuxdrm/build.py`: the layer's (dma_pool, KMS units, listed patches).
- `sdk/gallium`: `build.py` (r300/svga lane links and forced includes, the
  nouveau libraries, `LIBDRM_NV` beside r300's `LIBDRM`, one include
  helper for both system-include mappings), `families.c` (the D1 profile
  shape with `CG_MODULE_FAMILY_NV30`), `frontend.c` (r300's identical depth
  rule), `ciuki_gallium.h`, `manifest.json` (union of the three lanes'
  derivations; the core identical), `derive_manifest.py` (`nouveau` lane in
  `LANE_LIBRARIES`), `profiles.py` (the nouveau libraries and glue left out
  of the softpipe and svga modules; a library two families share stays in
  either's module).
- `third_party/mesa-21.3.9`: `UPSTREAM.json` = union (2065 files, every hash
  checked against the vendored bytes), `NOTICE.txt` = `derive_manifest.notice()`
  on the union plus fx-gpuplat's two hand-written notes, `PATCHES.md` rows of
  both lanes; the lane's sanitizer ignore list for `st_translate_program` is
  deleted (listed patch 0001 bounds the copy).
- `third_party/linux-drm-6.1.100`: `UPSTREAM.json`/`SHA256SUMS` = union
  (229 files, hashes checked), `NOTICE.txt` = the integration's blocks plus
  this lane's four headers.
- A merge defect found by the -m32 build (19.3): `libdrm_commands` lost its
  `return out` (it returned None); fixed.

Adopted from the layer (deleted in the lane):
- **PCI vocabulary** (14.3): `struct resource`, `struct pci_bus`,
  `struct pci_dev`, `to_pci_dev`, `pci_resource_*`. The glue's own state
  leaves the record: `pci_is_pcie` asks the owner's capability walk
  (`nv61_config.pcie`), `pci_set_master` sets Linux's `is_busmaster`.
  `max_bus_speed` (read by `nvkm/subdev/pci/pcie.c:137`) is amendment request
  16; fx-gpuplat round 6 added the same member with Linux's whole enum, whose
  text this tree now carries verbatim.
- **BAR sizes** (14.10): `nouveau61_platform.c` reads `pci_bar_bytes`; its
  own sizing writes at probe time are gone. `nv2d_nv61_platform_test.c` sizes
  its function with the registry's `pci_size_bars` (the config model now
  keeps the read-only Status half).
- **Sync service** (14.2): `vpush.c` `vsync` is `linuxdrm_vsync` with
  `queue_prefix` (the verified prefix, a fence behind it) and `engines_idle`
  (one poll of NV04_PGRAPH_STATUS).
- **I2C core and i2c-algo-bit** (fx-gpuplat round 4, `kms.c`, `KMS_EXTRA`):
  the module's I2C core in `port.c`, its `<linux/i2c*.h>` overrides and its
  compile of `i2c-algo-bit.c` are gone; `nv61_stats.i2c_adapters` counts
  nvkm's bus and AUX lists. `therm/ic.c:76` needs `struct i2c_driver.detect`:
  amendment request 17. `strcpy` is the layer's.
- `drm_gem_ttm_helper.c` and libdrm were already the layer's (round 4/5).

Defects of the merged tree, found by the module's host tier:
- `ldrm_kms_policy` dereferenced `m->driver`, NULL for modules whose probe
  registers the drm_device (amendment 11, adopted in 14.11): amendment
  request 18 treats such a module as DRIVER_MODESET for the declaration
  check; `ldrm_kms_bind` already drops a non-modeset driver to NONE.
- The layer now runs the upstream KMS core in `drm_dev_register`, which needs
  the mode configuration initialised; the headless `nouveau_display_create`
  stand-in (`excluded_drm.c`) is now upstream's headless branch
  (`nouveau_display.c:659-743` without a DCB entry: the display record,
  `drm_mode_config_init`, nouveau's limits, `drm_mode_config_reset`) and
  `nouveau_display_destroy` its cleanup.

### 19.2 VRAM mapping per the D2 amendment

The lead amended D2: a client may map a VRAM object through the BAR window,
write-combined, as upstream nouveau does (`nouveau_bo.c:1128-1139`
`nouveau_ttm_io_mem_reserve`: BAR1 + the object's VRAM offset,
`ttm_write_combined`; `ttm_bo_vm.c` inserts that frame with `ttm_io_prot`).
In the merged layer `linuxdrm_map_pages` still refused every non-RAM frame.
Amendment request 19 (applied): `struct linuxdrm_owner.client_bars`
(appended) names the BAR windows an owner lends for client mappings; a
non-RAM frame is accepted only inside such a window with its `bar_map`, and
only write-combined or uncached. An owner that names none keeps the
refusal (gpuplat's own VRAM refusal test passes unchanged).
`nouveau61_platform.c` names BAR1, whose window is the 3D heap (D3).

The module test now maps through the layer's own MAP (`linuxdrm_map`,
`linuxdrm_map_pages`), as the adapter's MAP runs it; the round-4/5 stand-in
(`nv30_port_linux.c` `nv30t_map_op`/`nv30t_mmap_op`) is deleted, and a file's
mappings end before its close (the layer refuses a close with live
mappings, as Linux's vma holds the file). New section "VRAM MAP": a VRAM
object's frames are BAR1 + its offset, write-combined; the client's stores
land in the board's VRAM, the GPU's writes reach the client. The DOS
hand-off's second generation binds an owner without a client window: the
same MAP is refused while a GART object still maps.

fx-gpuplat round 6 (76ccc4bb2, after this merge) implements the amendment
as `vram_frame`: a frame inside `bar[b] + vram_first .. + vram_bytes` of any
BAR, without an opt-in. That reading takes `bar[]` as the whole BAR, while
this lane's owner lends only the heap window of BAR1 (`bar[1]` = BAR1 +
heap_first, as `ldrm_ioremap` maps `[bar, bar + bar_bytes)` from `bar_map`,
`mem.c:438-449`). After the next merge the layer's rule wins: the owner must
then describe BAR1 from offset 0 with a mapping from offset 0 (fx-r300's
workaround, gpu-platform-complete.md 15 (f)), or the layer gains a window
field (fx-r300's request (f)). Decision needed 1.

### 19.3 Mesa nv30 on the real units

The unmodified Mesa 21.3.9 nv30 driver, the nouveau winsys and
libdrm_nouveau now draw on the real nouveau units in one -m32 process
(`tests/host/test_nv30_port.py --mesa`):
- **Module build** (`gallium32`): the same manifest, sanitizer tier and glue
  as `test_gallium_nv30.py`, compiled -m32 with what meson would answer for
  a 32-bit x86 host (no x86-64 assembly, no SSE4.1 streaming loads, no
  `__int128`), softpipe and the nv30 family only (`CG_MODULE_FAMILY_NV30`):
  939 upstream + 8 glue units, a shared object exporting `cm_*`.
- **Client** (`tests/host/nv30_mesa_client.c`): GL through `cm_get_proc`/
  `cm_create`/`cm_swap`, the 64x64 frame of the fixture test.
- **Display** (`nv30_port_test.c` `mesa_frame`, built with `-DNV30_MESA`):
  Linux DRM requests go to a DRM file of the bound module as the transport
  sends them; the personality's MAP/UNMAP go through the layer's MAP (19.2);
  PRESENT runs as the adapter's CPU present (14.1): the writers' wait
  (`GEM_CPU_PREP`), the object's kernel view (`linuxdrm_bo_vmap`), the rows
  copied. The channel Mesa's winsys allocates drives the board model's 3D
  engine.
- **Board model**: the 3D engine's fence write (DMA_FENCE 0x01a4,
  FENCE_OFFSET 0x1d6c, FENCE_VALUE 0x1d70 of nv30-40_3d.xml.h; Mesa's
  `nv30_screen_fence_emit/update`, `nv30_screen.c:481-501`); the NV44 GART
  flush completes (`vmmnv44.c` `nv44_vmm_flush` polls 0x100808 bit 0; the 142
  WARNs of every earlier NV46 run were its 2-second timeouts).

Result on NV34, NV40, NV4B, NV46, NV47, NV49, NV4A: `GL_RENDERER` NVxx,
16 texture image units, every Mesa submission verified (3-5) and none
refused, 2 fences, MAP/UNMAP balanced (NV34: 12 VRAM frames through BAR1,
Mesa's CPU de-swizzle of the colour buffer), the swap presented with the
1152 pixels of the triangle and the clear colour elsewhere.

Found on the way, amendment request 20: `linuxdrm_bo_vmap` held the
object's reservation around `drm_gem_vmap`, whose v6.1.100 TTM callback
takes it itself (`drm_gem_ttm_helper.c:69`; callers do not hold it,
`drm_client.c:347`), so every PRESENT of a nouveau (or vmwgfx: also
`drm_gem_ttm_vmap`) object was a BUG of the layer's wait-die check
(`port.c:678`) and quarantined the device. The integration still has it.

### 19.4 The kernel link behind one switch

`scripts/build_kernel.py` `stage_nouveau61` and `NOUVEAU61_LINK = False`
(RADEON_KMS_LINK pattern): the canonical build compiles the module's 229
units with the kernel CFLAGS, combines them against the layer library it
built once (`combine_module`: only `nv61_*` global), links nv2d's platform
glue, and dry-runs the link: every import is the layer's (namespaced or
seam), the kernel libc or one of `NOUVEAU61_OWNER_KERNEL_IMPORTS` (29,
checked against the kernel's objects), nothing defined twice, no data
object of 16 KiB or more, no FPU/SIMD instruction. Measured: text 548 848,
data 1 232, bss 5 084 bytes. With the switch on, adapter.c's weak
`nv2d_nv61_probe` resolves: the 3D qualification of an NV30+ board binds
the module (`linuxdrm_kernel_init` first, now called by the probe), makes
one fence round trip and unbinds; the DOS hand-off is live. GL clients
still get the software provider: no render3d backend registers the layer's
adapter for these boards yet, and `ciukigl-nv30.dll` does not exist (19.5).
`test_nv30_port.py` runs the stage against its layer library.

### 19.5 Open: the render3d backend and the nv30 profile module

- The render3d backend (radeon2d `kms_owner.c` pattern: register
  `linuxdrm_ciuki_driver`, bind at the first OPEN in the presenter, layout
  with `CG_FAMILY_NV30`) is the next kernel piece.
- `profiles.py` lists the nv30 libraries and glue for the other modules;
  `MODULE_FAMILIES` does not yet contain `nv30`: its module needs the 28
  NV50+ codegen units excluded (R4-G2) while `nouveau_drm_winsys.c` still
  references `nv50_screen_create`/`nvc0_screen_create`, and libdrm_nouveau
  compiled with the profile flags.

### 19.6 Owner correction: trust the hardware

Replaces round-4 lead decisions 4 and 8:
- **Samplers.** `nv30_family.c` no longer caps them: every screen answer is
  upstream's, 16 fragment samplers (`nv30_screen.c:399-401`). The verifier
  admits the texture methods of units 8-15 at the rnndb strides
  (`gen_methods.py` `indexed_driver_methods`: TEX_* at 0x1a00 + 0x20*unit,
  CURIE TEX_SIZE1 at 0x1840 + 4*unit, TEX_FILTER_OPTIMIZATION at 0xb00 +
  4*unit, as `nv30_fragtex.c:90,126-143` writes them) and bounds each enabled
  unit's fetch (`textures()` over `NV61_VFY_TEX_UNITS` = 16). RANKINE 819,
  CURIE 845 methods admitted (747/765 before). envytools has no definition
  of units 8-15: `rnndb/graph/nv30-40_3d.xml` at master, whose latest commit
  is still 058c4f7092a2 (2015-06-29, "rnndb/nv40: add base vertex"), gives
  the TEX arrays length 8, TEX_SIZE1 8 and TEX_FILTER_OPTIMIZATION 4; the
  ranges units 8-15 take under those strides (0x1b00-0x1bff, 0x1860-0x187f,
  0xb10-0xb3f) hold no other register, and the next ones (VTX_ATTR_4F
  0x1c00, VTX_ATTR_2F 0x1880, UNK0B40 0xb40) start exactly where a 16th unit
  ends. Decision needed 2.
- **Partial RANKINE mip chains.** The levels the sampler reads are bounded
  by TEX_ENABLE's MIPMAP_MAX_LOD (rnndb: bits 14-17 on RANKINE,
  `nv30-40_3d.xml.h:1798-1799`), one more when upstream's fraction bits
  (6-13, `nv30_fragtex.c:123`, `nv30_texture.c:178`) are set; the chain's
  extent up to that level must lie in the buffer.
- **Vertex buffers at or above 256 MiB.** VTXBUF's DMA1 is bit 31; OFFSET
  is documented as bits 0-27 and 28-30 are undocumented; upstream relocates
  the buffer's whole offset there (`nv30_vbo.c:158-161`,
  `nv30_draw.c:130-134`), so bits 0-30 are read as the address and the fetch
  must lie in one buffer of the submission. With it, every access through a
  whole DMA object is also bounded by the object's limit (word 1 of the
  ctxdma, `nvkm/engine/dma/usernv04.c:48,66`): the GPU faults past it.

`nv30_verify_test.c` (793 checks): units 8 and 12 admitted and bounded, the
MAX_LOD bounds (level 0 only fits, MAX_LOD 5 and 0.5 do not), a vertex array
at 258 MiB admitted through a 512 MiB GART object and refused past its
buffer or through the 8 MiB one. The Mesa tier reads
`GL_MAX_TEXTURE_IMAGE_UNITS` = 16.

### 19.7 Host evidence (round 7)

`build/codex/nv30-report.md`, round 7 section, has the commands and exit
codes: the module suite (both chip sets, kernel stage, 12 mutants, the Mesa
tier), the verifier unit test, the Gallium fixture tier, the layer's
suites (both tiers, kernel platform), vmwgfx, radeon (its tiers after a
kernel-tier assertion that fails on the merged integration commit and is
fixed upstream), nv2d, display driver model, boot statics.

### 19.8 Decisions needed (round 7)

1. **VRAM mapping rule after gpuplat round 6** (19.2): the owner describes
   BAR1 from offset 0 (a VA window from offset 0 to the heap's end, only the
   heap mapped) or the layer gains a mapped-window field; until the next
   merge this tree keeps `client_bars`.
2. **Units 8-15** (19.6): envytools defines 8; the admitted layout is the
   rnndb stride as upstream addresses it. The lead may ask for a
   hardware-trace confirmation (tester logs with a 16-unit program).
3. **VTXBUF bits 28-30** (19.6): read as address bits, as upstream writes
   them. If a board shows the hardware ignores them, the bound must use the
   documented 28 bits instead (a refusal would then be wrong too).
4. **Vendored duplicates**: `lib/rbtree.c` (round 4) and
   `drivers/i2c/algos/i2c-algo-bit.c` (now) stay in
   `third_party/linux-nouveau-6.1.100` though the layer compiles its
   identical copies; delete both, or keep them as the lane's record.
5. **One libdrm 2.4.110 tree**: `third_party/libdrm-2.4.110-nouveau` and
   `-radeon` share only `libdrm_macros.h` (identical); merging them is a
   cross-lane change.

### 19.9 Evidence each round-7 piece needs

| Piece | Host | QEMU | Real board | Tester logs |
| --- | --- | --- | --- | --- |
| Layer adoption (PCI, BAR sizes, sync, I2C) | done (module suite, platform test) | boot smoke of the canonical image (the registry's BAR line) | needed | yes (`[3d] nouveau61 probe ... bars=` equals the registry's sizes) |
| VRAM MAP (D2) | done (layer MAP, BAR1 WC frames, refusal without a window) | impossible | needed (a GL program reading back VRAM, NV34 de-swizzle path) | yes |
| Mesa nv30 on the real units | done (-m32, seven chips) | impossible | needed (the first GL frame on an FX/6/7 board) | yes |
| Kernel link (NOUVEAU61_LINK) | staged and dry-run | boot smoke with the switch on (lead) | needed (probe at a self-test boot) | yes |
| Owner correction (units, MAX_LOD, VTXBUF) | done (verifier unit test, Mesa tier unit count) | impossible | needed (a 16-unit program; a 512 MiB GeForce 7) | yes |

## 20. Round 8 (2026-11-25, fx-nv30)

Directive "Round 8" (15:01): merge `wt/beta-img53L` (fx-gpuplat round 6:
`linuxdrm/map.c` `vram_frame(owner, ...)` against this lane's
`bar_frame(device, ...)`, and `gpu-platform-complete.md`) with the layer's
version winning; map BAR1 as upstream nouveau does (the whole aperture, as
the owner decided for R300: no reduced window), the 2D owner's area
protected by the owner's existing rules; carry this lane's struct field,
KMS-policy fix and vmap lock fix as listed layer changes; delete the
nouveau tree's duplicate `rbtree.c` and `i2c-algo-bit.c`; one libdrm 2.4.110
subset; then the render3d backend and `ciukigl-nv30.dll`, so that
`NOUVEAU61_LINK` gives hardware GL. Nothing committed.

### 20.1 The merge: one helper, the layer's

`git merge --no-commit --no-ff wt/beta-img53L` (d340fe080) conflicted in two
files only. `linuxdrm/map.c`: the layer's `vram_frame` is the one helper
(`bar_frame` deleted); `gpu-platform-complete.md`: fx-gpuplat round 6 keeps
section 16, this lane's amendment requests move to 17-21 (every code
reference to "doc section 20" follows to 21). The index still marks both
files unmerged; `git add` and the commit are the lead's.

### 20.2 BAR1 as upstream nouveau maps it

Upstream (Linux 6.1.100) never maps BAR1 whole into the kernel:

- the module addresses the whole aperture from offset 0:
  `nouveau_ttm_io_mem_reserve` puts a VRAM object at BAR1 + its VRAM offset
  (`nouveau_bo.c:1128-1139`), `nouveau_ttm_fault_reserve_notify` takes the
  BAR's size as the CPU-mappable VRAM (`:1222`), `nv40_gr_init` and
  `nv20_gr_init` program the BAR's size (`nvkm/engine/gr/nv40.c:389`,
  `nv20.c:300`);
- the kernel maps one object's range when it needs it: TTM's kmap/vmap
  `ioremap_wc` of `bus.offset` (`ttm_bo_util.c:283-304, 420-428`);
- a client mapping inserts the object's BAR1 frames (`ttm_bo_vm.c`);
- the aperture is write-combined by an MTRR/PAT range
  (`nouveau_ttm.c:319-329`).

Before this round the owner lent the layer a BAR1 "window" (`bar[1]` = BAR1 +
heap start, `bar_bytes[1]` = the heap, `bar_map[1]` = the whole heap mapped
by `nv2d_mesa_heap`). With fx-gpuplat round 6's `vram_frame`, which reads
`bar[b]` as the BAR's start plus `vram_first`, that description is wrong,
and the whole-heap mapping costs the heap's size of the kernel's MMIO
region (`core/vmm.c` `MMIO_REGION..MMIO_END`, 120 MiB, never freed): a
128 MiB board's heap alone does not fit, so every board of 128 MiB or more
would have failed its probe on hardware.

Now (`nouveau61_platform.c` `owner_of`, `io_map`):

- `bar[1]`/`bar_bytes[1]` are the whole BAR1 (the registry's size),
  `bar_map[1]` is NULL, `vram_first`/`vram_bytes` are the 3D heap (D3);
- the module's ioremaps of BAR1 reach the owner's `io_map` (the layer change
  of 20.3, item 22). It maps exactly the range asked for from one window
  reserved once per boot (16 MiB, an unmapped guard page after each
  mapping; the largest mapping is a PRESENT view, 12 MiB at 2048x1536x32).
  It maps write-combined where the kernel can (the framebuffer's MTRR range
  grown and a PAT-index-0 alias, the radeon2d `kms_host.c` rule), and
  uncached when asked or when no WC range exists;
- the 2D owner's area stays protected by the owner's existing rules:
  - `io_map` refuses anything outside the heap (the scanout below it, the
    cursor and the owner's tail above it) and any other BAR;
  - TTM's VRAM manager holds only the heap (D3, `nouveau61/device.c`
    reservations);
  - clients map only heap frames of BAR1 (`vram_frame` narrowed by
    `client_bars`, 20.3 item 19);
- the heap is claimed without a CPU mapping (`adapter.c` `nv2d_nv61_heap`,
  same claim and release as `nv2d_mesa_heap`);
- nvkm's own BAR1 cookie accesses (only devinit's meminit of an unPOSTed
  board, `devinit/fbmem.h`; never the boot display) are refused with a
  record and lose the port, as before outside the heap.

The ioremap cookie range (D9) was a fixed 48 MiB. It is now sized from the
board: BAR0 + the RAMIN BAR + 4 MiB of VBIOS images. nvkm ioremaps BAR0
whole (`engine/device/base.c:2917-2921`) and the RAMIN BAR whole
(`instmem/nv40.c:250-256`). The module test checks every chip's measured
use against this bound (`nv61_stats.cookie_used`).

Kernel virtual budget of the port on an NV40 (BAR0 16 MiB, RAMIN 16 MiB):

| Window | Size |
| --- | --- |
| BAR0 beyond the 2D owner's registers | 7.9 MiB |
| RAMIN BAR | 16 MiB |
| cookie range (reserved, never mapped) | 36 MiB |
| io window | 16 MiB |
| **total** | **75.9 MiB** |

This replaces 63 MiB or more of heap window plus 48 MiB of cookie range,
which with the 2D owner's 9 MiB already exceeded the 120 MiB region on a
64 MiB board. The platform test asserts the total.

### 20.3 Layer changes carried (gpu-platform-complete.md 22)

- 17, `i2c_driver.detect`: kept.
- 18, the KMS-policy fix (`ldrm_kms_policy` with no driver record): kept.
- 19, `struct linuxdrm_owner.client_bars`: kept as a narrowing of the
  layer's `vram_frame`. When nonzero, only the named BARs' heap frames are
  client-mappable. 0 leaves the layer's rule unchanged for every BAR, so
  r300 and svga are unaffected. Nouveau names BAR1, so a frame at
  `vram_first` of BAR0 (registers) or of the NV40 RAMIN BAR is never taken
  for VRAM.
- 20, the vmap lock fix (`linuxdrm_bo_vmap` without the reservation that
  6.1.100's `drm_gem_ttm_vmap` takes itself): kept.
- 22 (new), `linuxdrm_owner.io_ctx/io_map/io_unmap` and `ldrm_ioremap`'s
  on-demand path. The text is identical to fx-r300 round 7's pending change
  (its worktree, read-only, 15:10), so the two merges coincide; the
  interface is the layer's to adopt.

### 20.4 The render3d backend (`NOUVEAU61_LINK` gives hardware GL)

`nouveau61_platform.c` follows the radeon2d `kms_owner.c` and
`vmwgfx_owner.c` pattern on the layer's adapter (`linuxdrm_ciuki_driver`):

- **Selection** (`adapter.c`): nv2d's render3d family serves the board's one
  port. PMC_BOOT_0 at the 2D start picks `nv2d_nv61_backend` (weak: absent
  without the link) for NV30-NV4x/NV6x, else the v3.3 backend.
- **Qualification**: the hardware probe (self-test `display.3d_
  qualification`) binds, smokes and unbinds as before. A passing probe now
  returns 0 and qualifies that generation; before, it returned -EOPNOTSUPP,
  "no backend". `attach` refuses an unqualified generation with a record.
- **QUERY/OPEN layout**: `CG_FAMILY_NV30` (12, `GL_MODULE_FAMILY_NV30`,
  opengl32 loads `ciukigl-nv30.dll`), the board's PCI ID, the client's size
  within the mode (at most 4096), the mode's pixel size, depth 0/16/24.
- **First OPEN** (`reserve`): one presenter section. In it the 2D owner
  lends PFIFO/PGRAPH/RAMIN, the heap and windows are claimed, the cookie is
  reserved and `nv61_bind` runs. A refused section touches nothing.
- **PRESENT** (`present_bo`): nouveau's own writers' wait first
  (`DRM_IOCTL_NOUVEAU_GEM_CPU_PREP`, flags 0: `nouveau_gem.c:956-967`
  waits for the write fences, 30 s, inside the layer's bounded wait). Then
  the object's kernel view (`linuxdrm_ciuki_present_view`: for a VRAM
  object an `io_map` of its heap range), and the rows copied to the leased
  scanout in one presenter section. The 2D engine is lent to the port, so
  the CPU is the scanout's only writer.
- **Last CLOSE** (`unreserve`): `nv61_unbind`, leftover io mappings
  revoked, claims released, and the 2D engine taken back (setup and DM9
  comparison) after the section.
- **DOS hand-off with a client** (`nv2d_nv61_owner_stop`): the client is
  closed as its CLOSE closes it, under the service's DRM lifetime exclusion
  with no request at work, as the v3.3 port does (18.1). Unreserve then
  runs without a section or take-back of its own (`stopping`): nv2d's stop
  holds the presenter and its mode set takes the engines back. The service
  is closed and the qualification ends, so the new generation needs a new
  probe.
- **A lost port** is never probed again and its module is retained.

`scripts/build_kernel.py`: `NOUVEAU61_OWNER_KERNEL_IMPORTS` now lists
`drm_close_excluded`, `render3d_init`, `render3d_device_lost`,
`vmm_cache_alias_ok`, `nv2d_nv61_heap` and the weak WC services. The stage
exports only `nv2d_nv61_*`/`nv61_*`. `NOUVEAU61_LINK` stays False (the
lead's switch after the QEMU boot smoke).

### 20.5 `ciukigl-nv30.dll` (sdk/gallium)

`profiles.MODULE_FAMILIES` gains `nv30`. Lead decision R4-G2, applied
(`FAMILY_EXCLUDED_UNITS['nv30']`, 85 units with their reasons):

- the 28 NV50+ shader-compiler units (C++ containers outside the profiles'
  subset);
- the NV50 (26) and NVC0+ (28) pipe drivers that call the compiler;
- the 3 VP3+ video units only they use.

The winsys' NV50+ entry points (`nouveau_drm_winsys.c:94-111`) are answered
by the module-only glue `nouveau/nv30_module.c` (NULL: the winsys' err path,
`:119-140`); upstream is unchanged. libdrm_nouveau is compiled with the
profile's toolchain after libdrm's own flags, and the family's lane archive
`libgalliumvl_stub` joins its link.

Results:
- `ciukigl-nv30.dll`: 853 upstream + 16 glue units, an i386 DLL for
  subsystem 4.0 at 0x6A000000.
  - Exports exactly the 31 boundary names.
  - Imports 82 msvcrt.dll names, all in Wine 10.0's msvcrt.spec, and the 20
    reviewed kernel32 names.
  - i686/x87 only: 600 TZCNT encodings execute as BSF.
  - SizeOfImage 9 351 168; file 8 821 760 bytes; SHA-256 `44df0903…d9c7`.
  - It holds `nv30_screen_create`, the winsys and libdrm_nouveau, and no
    NV50+ code except the two answers.
- The native nv30 module (854 + 12 units) links with `ciuki-cc` into
  `gallium_native_link.c`.

### 20.6 Duplicates and one libdrm tree

- `third_party/linux-nouveau-6.1.100`: `lib/rbtree.c`,
  `drivers/i2c/algos/i2c-algo-bit.c` and `include/linux/rbtree*.h` are
  deleted. They were byte-identical to the layer's
  `third_party/linux-drm-6.1.100` copies, which the layer compiles once and
  whose include directory comes first. SHA256SUMS, UPSTREAM.json
  (`shared_with_layer`) and NOTICE.txt are updated.
- `third_party/libdrm-2.4.110` replaces `libdrm-2.4.110-radeon` (fx-r300) and
  `libdrm-2.4.110-nouveau`: the union of both subsets, 29 upstream files,
  `libdrm_macros.h` (in both, identical) once, every hash re-verified.
  NOTICE.txt, UPSTREAM.json and PATCHES.md are merged, and PATCHES.md's
  stale `sdk/gallium/nouveau/drm.c` reference is corrected. The libdrm
  functions remain `sdk/gallium/libdrm.c`.
- With one tree, `nouveau_drm.h`'s `#include "drm.h"` now resolves to
  libdrm 2.4.110's own `include/drm/drm.h`, as libdrm's own build of
  libdrm_nouveau does; before, it resolved to `third_party/libdrm-headers`.
- References updated: `sdk/gallium/build.py` (`LIBDRM`, `LIBDRM_NV` one
  tree), `tests/host/test_nv30_port.py`, `tests/host/test_radeon_kms.py`,
  `scripts/build_image.py` (the image's libdrm notice),
  `config/release-sources.json`, `config/cd-components.json`,
  `docs/credits.md` and `apps/desktop/credits.inc` (also the missing rows of
  `linux-nouveau-6.1.100` and `xf86-video-nouveau-1.0.1`, status
  integrating), `third_party/mesa-21.3.9/PATCHES.md`.

### 20.7 Host evidence (round 8)

All runs were on the merged tree with the final sources. The report
(`build/codex/nv30-report.md`, round 8) has the commands and exit codes.

- **Module suite** (`test_nv30_port.py --mesa`, then `--ubsan`):
  - vendored hashes: 557 Linux files, 29 in the one libdrm tree, 58 DDX;
  - verifier: 793 checks and 7 mutants;
  - the i686 kernel object and `stage_nouveau61`: exports `nv2d_nv61_*` and
    `nv61_*`, the listed kernel imports, text/data/bss
    553 584 / 1 232 / 6 036, no FPU/SIMD;
  - seven chips (NV40, NV34, NV4B, NV46, NV47, NV49, NV4A): bind, VRAM MAP
    through BAR1, every BAR1 ioremap through the owner's `io_map` and
    balanced at the unbind, cookie use within the new bound, DOS hand-off
    with the BAR0-only owner refused;
  - Mesa nv30 on the real units on all seven (`GL_RENDERER` NVxx, 16
    units, frames presented);
  - 5 module mutants.
- **Platform test** (`test_nv2d.py`):
  - probe qualification;
  - BAR1 lent whole and `io_map`'s rules: heap only, WC, UC, bounded
    window, leaks revoked;
  - the backend's lifecycle and the owner stop with a client;
  - the 92 MiB virtual-budget bound;
  - the lost port;
  - 10 mutants, 7 of them new.
- **Gallium**: `test_gallium_profiles.py` (`ciukigl-nv30.dll` audited beside
  softpipe and svga), the native nv30 module linked with `ciuki-cc`,
  `test_gallium_nv30.py` (693 934 checks), `test_gallium_core.py`,
  `test_gallium_r300.py`, `test_gallium_svga.py`.
- **Layer and the other whole modules**: `test_linuxdrm.py` (both tiers),
  `test_linuxdrm_kernel.py`, `test_vmwgfx_port.py`, `test_radeon_kms.py`.
- **Kernel and display**: `test_display_driver_model.py`,
  `test_display_driver_names.py`, `test_kernel_boot_statics.py`,
  `test_mesa_lock.py`, the l10n desktop lane.

Found and fixed: round 7's `nouveau` lane in `derive_manifest.LANE_LIBRARIES`
broke the library-list assertions of `test_gallium_r300.py` and
`test_gallium_svga.py`, which round 7 had not run. Both now follow the
tool's own deduplicated order.

### 20.8 Decisions needed (round 8)

1. **Layer change 22 (`io_map`)**: this lane carries fx-r300 round 7's text
   verbatim. The lead merges one of the two; fx-gpuplat owns the interface.
2. **Cookie range**: nvkm maps BAR0 twice per bind, for the detect-only
   device and the real one (`nouveau_drm.c:773-791`), so the range is
   2 × BAR0 + RAMIN + 4 MiB (52 MiB on an NV40, 36 MiB on an NV3x). Reusing
   freed cookie space within a bind would save 16 MiB, but it would let a
   stale cookie alias a new mapping, and the lane keeps the old rule.
3. **Credits**: the 6.1.100 stack is listed in `docs/credits.md`'s
   retained-source inventory, with no dialog rows while `NOUVEAU61_LINK` is
   off. When the switch goes on, the lead adds dialog rows (`credits.inc`)
   and re-pins the About frames. Those 36 frames already fail on the
   integration with an unchanged `credits.inc`; that failure predates this
   round.
4. **Boards whose VRAM exceeds BAR1** (512 MiB GeForce 7 with a 256 MiB
   BAR1): nv2d's 2D start already declines them (the owner's tail lies
   beyond the BAR), so no 3D either. Upstream supports them with
   non-mappable VRAM (`nouveau_bo.c:1222`). Supporting them means changing
   the 2D owner's tail rule first.

### 20.9 Evidence each round-8 piece needs

| Piece | Host | QEMU | Real board | Tester logs |
| --- | --- | --- | --- | --- |
| BAR1 whole + `io_map` | done (platform test, seven chips) | impossible (no NV device) | needed: first GL frame on a 128 MiB+ FX/6/7 | yes (`[3d] nouveau61 load ... cookie=`, no `io_map ... refused`) |
| Virtual budget | done (platform test bound) | boot smoke with the switch on: the kernel's MMIO use | needed | yes |
| render3d backend | done (platform test lifecycle, mutants) | boot smoke with the switch on (no NV board: the backend stays unselected) | needed (a GL program, a DOS session in between) | yes (`[3d] nouveau61 load/unload/stop`) |
| `ciukigl-nv30.dll` | done (PE audit, native link) | a CiukiOS loader run of the DLL (the lead) | needed | yes (opengl32's module record) |
| One libdrm tree, duplicates deleted | done (hashes, every Gallium suite) | n/a | n/a | n/a |

## 21. Round 9 (2026-11-25, fx-nv30)

Directive "Round 9" (16:14). The theme is to follow upstream, not lead
choices. The integration head `aa3e4366c` holds neither a new fx-gpuplat
round (`wt/gpuplat` is still `76ccc4bb2`, round 6) nor fx-xddxinteg
(`git merge-base --is-ancestor wt/xddxinteg wt/beta-img53L` answered no at
16:16), so this round needs no merge.

### 21.1 Boards with more VRAM than BAR1: the 2D window (nv2d)

A 512 MiB GeForce 6/7 behind a 256 MiB BAR1 reaches only BAR1's window
through the CPU. Both upstream drivers lay themselves out in that window:

- xf86-video-nv 2.1.17 clamps the VRAM it uses to 256 MiB for every
  architecture (`nv_setup.c:319-320`, `RamAmountKBytes`).
  - `FbMapSize` is that figure (`nv_driver.c:1771`).
  - The push buffer, scratch and cursor sit below it
    (`nv_driver.c:1786-1793`).
  - Every limit is `FbMapSize - 1`: tiles, DMA objects and PGRAPH
    (`nv_hw.c:962, 978, 1000, 1186-1187`).
  - libpciaccess maps exactly that range from BAR1 (`nv_driver.c:2013`).
- Linux 6.1.100 nouveau: the CPU-reachable VRAM is BAR1's size
  (`nouveau_bo.c:1222`, `mappable = resource_size(device, 1)`).

nv2d now does the same:

- `adapter.c aperture()`: the framebuffer aperture is the registry's BAR1
  size (`pci_size_bars`, `pci_bar_bytes`), bounded by the firmware's VBE
  total memory. `owns()` checks the scanout and BAR0 overlap against it.
  Before, a 512 MiB VBE figure could reach 4 GiB or BAR0, and the board
  was refused.
- `start()`: the 2D window is the smallest of three values: the VRAM
  (`nv2d_vram`), the aperture and the firmware's figure. Every layout limit
  derives from the window, as above.
- `engine.c nv2d_vram`: the donor's 256 MiB clamp now applies to every
  architecture. Before, NV40 returned 0 above 256 MiB.
- The NV40 refusal "instance_extent_unproved" is gone. The NV40 instance
  storage sits at the physical end of VRAM (`instmem/nv40.c:164`: "PRAMIN
  aperture maps over the end of vram"). nv2d writes it only through BAR0's
  PRAMIN window (`dma_hw.c`/`hardware.c` 0x710000+, as xf86-video-nv's
  `PRAMIN = REGS + 0x710000`, `nv_setup.c:394`), never through BAR1.
  - When the window ends below the instance storage, no BAR1 user reaches
    it: the owner, fbdev, the 3D heap (inside the window and below
    `ram_user`, 21.2) and client mappings (`vram_frame`, the heap only).
  - When the window is the whole VRAM, the owner's tail covers the end, as
    before.
  - The same reasoning admits an NV40 whose firmware figure is below its
    VRAM, as NV04-NV3x boards were already admitted.
- `nv2d_mesa_view.bar1_bytes` is the aperture, no longer the firmware's
  figure. For the v3.3 port's boards this is the same value whenever the
  firmware's figure is not larger than BAR1.

The 3D heap lies inside the window, so such a board gets 3D with the
window's VRAM. The VRAM above BAR1 stays unused by both owners, as in
xf86-video-nv. Upstream nouveau gives it to TTM as non-mappable VRAM
(`nouveau_ttm.c:317`). Its fault path moves an object below `mappable`
before a CPU mapping (`nouveau_bo.c:1217-1260`), but the CiukiOS PRESENT
copy (`linuxdrm_bo_vmap`, 20.4) has no such move. Decision 21.8-1.

### 21.2 The 3D heap ends at nouveau's `ram_user` (defect)

Pre-NV50 nouveau gives TTM `[0, ram_user)` (`nouveau_ttm.c:317`), where
`ram_user` is the RAM size minus nvkm's instance memory
(`engine/device/user.c:158-162`).

- **NV40 class**: the instance memory is
  `((units' context size × vs + 16 KiB) × 32 + 1 MiB)`, rounded to pages
  (`instmem/nv40.c:164-177`). That is 6.5 MiB with 6 units and about
  8.2 MiB with 8.
- **NV3x**: 512 KiB (`instmem/nv04.c:165`).

The platform's heap ended at the owner's tail (1 MiB, or 128 KiB), past
`ram_user`. `ciuki_nv61_reserve_vram` refuses such a heap ("owner 3D heap
... unusable"), so every real bind would have failed. The tests missed it
because the platform test and the module test each used their own heap
constants.

The fix, `nv61.h nv61_ram_user()`, computes nvkm's figure from the same
registers before the bind, and `layout()` ends the heap at
`min(window - tail, ram_user)`:

- RAM size: `0x10020c & 0xff000000` (`fb/ramnv10.c:30`, `ramnv20.c:31`,
  `ramnv40.c:206`, `ramnv41.c:30`, `ramnv44.c:30`, `ramnv49.c:30`,
  `ramnv4e.c:30`).
- Chipset: decoded as `nvkm_device_ctor` does (`base.c:2962-2963`).
- Vertex units: `vs` from 0x001540.
- Class rule: `nv44_gr_class` (`engine/gr/nv40.h:39-45`).

The module test checks the function against the bound module's own
`ram_user` on all seven chip models. The platform test checks the heap end
on NV40, NV34, G70 and a 512 MiB G71 behind a 256 MiB BAR1, and has a
mutant for the old end.

### 21.3 The About rows come with the link switch

Lead decision: "the nouveau 6.1.100 rows in the About credits come with the
link switch".

- `scripts/build_kernel.py` defines `NOUVEAU61_CREDITS` (one System row,
  "Linux nouveau DRM module (GeForce FX-7)", Linux v6.1.100, MIT;
  GPL-2.0) and `NOUVEAU61_NOTICES` (NOTICE, COPYING, GPL-2.0 and MIT of
  `third_party/linux-nouveau-6.1.100`; its one UAPI header carries an MIT
  notice, so there is no syscall-note file).
- `scripts/build_image.py desktop_license_payloads(nouveau61_link=None)`
  ships the notices if and only if the switch is on.
- `tests/host/test_nv30_port.py check_link_switch_records` checks the
  following:
  - with the switch on, the row is in `docs/credits.md` (Status image) and
    in `apps/desktop/credits.inc`;
  - with the switch off, the row is in neither, and the retained-source
    paragraph names the switch;
  - flipping the switch without the row is caught.

Turning the switch on therefore means adding the row in both files and
re-pinning the About frames, in the same change.

### 21.4 One `io_map` seam; the cookie rule kept

`linuxdrm_owner.io_ctx/io_map/io_unmap` and `ldrm_ioremap`/`ldrm_iounmap`
are byte-identical to fx-r300 round 7's committed text (`wt/r300`
`45209f30f`). The comment block was compared line for line. The other
differences in `mem.c` and `linuxdrm.h` are fx-gpuplat round 6 code (N7,
D20), which fx-r300's base predates. fx-gpuplat owns the interface: one
copy is merged. The cookie range stays 2 × BAR0 + RAMIN + 4 MiB, never
reused within a bind (20.8-2).

### 21.5 KMS: dispnv04 on fx-gpuplat's KMS core (contract, first stage)

**Units.** `build.py` lists `DISPLAY`: the 28 units of `LATER[4]`, all
compiled unchanged:

- nvkm `engine/disp`: base, chan, conn, head, ior, outp, nv04, rootnv04,
  udisp, uconn, uoutp;
- `nouveau_display.c`, `nouveau_connector.c`, `nouveau_bios.c`;
- dispnv04: arb, crtc, cursor, dac, dfp, disp, hw, overlay, tvmodesnv17,
  tvnv04, tvnv17;
- nvif: conn, disp, outp.

`DISPLAY_I2C` adds the CH7006 and SIL164 encoder drivers that dispnv04
binds through `drm_encoder_slave` (`dfp.c:624-634`, `tvnv04.c:35-41`).

`DISPLAY_OWNER` lists the units whose service the nv2d owner keeps
(six until the fx-nvops final round, which links `nouveau_hwmon.c` and
`nouveau_vga.c`; section 31). Their entry points stay `excluded_drm.c`
no-ops or are configured out as upstream does:

| Unit | Service the owner keeps |
| --- | --- |
| `nouveau_fbcon.c`, `nv04_fbcon.c` | the console and the scanout; fbdev emulation stays off (gpu-platform-complete.md 13.2; section 31) |
| `nouveau_backlight.c` | backlight (`CONFIG_DRM_NOUVEAU_BACKLIGHT` off; section 31) |
| `nouveau_acpi.c` | ACPI _DSM/_ROM/MXM (`CONFIG_ACPI` off, Kbuild `nouveau-$(CONFIG_ACPI)`; section 31) |

**Services added** (`ciuki_nv61_linux.h`, `port.c`):

- the `acpi/video.h` and `acpi/button.h` headers;
- `acpi_lid_open` as Linux's `!CONFIG_ACPI_BUTTON` form
  (`include/acpi/button.h:12-15`);
- `VGA_SWITCHEROO_CAN_SWITCH_DDC` and the DDC lock refusals
  (CONFIG_VGA_SWITCHEROO off);
- `match_string`, upstream's body (`lib/string_helpers.c:906-920`,
  GPL-2.0-only) with one `(size_t)` cast for the glue's `-Werror`;
- the module parameters of the I2C encoder drivers (another Linux module:
  `ch7006.debug` would have collided with `nouveau.debug`'s accessor) now
  keep their defaults without an accessor (`CIUKI_NV61_OTHER_MODULE`).

The two upstream files were read from the gregkh/linux v6.1.100 mirror,
because git.kernel.org answered 403.

**Stage** (first part of the round; since 21.10 the 28 units are linked
and only the three I2C encoder drivers stay staged;
`tests/host/test_nv30_port.py display_stage`, in the kernel tier):

- The 31 units compile unchanged with the kernel's flags
  (text/data/bss 139 784/3 356/24).
- 280 references resolve against the module's units, the layer library
  and the kernel's allowed names.
- 15 references stay open, each listed in `DISPLAY_SEAMS` with the
  upstream line that keeps it unreachable on NV30-NV4x:
  - NV50+ display and DisplayPort: `nv50_display_create`,
    `nv50_disp_root_mthd_`, `nvkm_dp_new`/`nvkm_dp_disable`, the
    `nouveau_dp_*`/`nv50_dp_*`/`nv50_has_mst` functions and the layer's
    absent `drm_dp_aux_*` and `drm_dp_mst_root_conn_atomic_check`;
  - the fbcon entry points `nouveau_fbcon_output_poll_changed` and
    `nouveau_fbcon_accel_save_disable`/`_restore`.

  These become recorded refusals and no-ops at the bring-up.
- The units replace exactly 16 stubs of `excluded.c` and `excluded_drm.c`
  (`DISPLAY_REPLACES`), among them the headless `nouveau_display_create`.
  `nouveau_bios_init` keeps the owner's VRAM reservation in its slot under
  a build rename.

The bound module was unchanged by this first stage. The bring-up of 21.10
then linked the units.

**Probe-time programming** (the part the layer's OBJECTS wrap cannot cover,
gpu-platform-complete.md 13.2). `nv04_display_create` (`disp.c:213-309`)
runs at every bind:

- `nouveau_hw_save_vga_fonts` (`hw.c:308-370`) writes CR44 (head A owner)
  and toggles the attribute palette enable. In graphics mode it returns
  there. In text mode it maps BAR1 0-64 KiB, which `io_map` refuses
  outside the heap, so upstream logs the error and returns (`hw.c:332-337`).
  **Correction (21.10):** this holds only since 21.10. Before, the port's
  own `ioremap` gave BAR1 a cookie, and the owner lost the port at the
  first access.
- The CRTC save writes CR44 per head (`crtc.c:674-675`) and reads the state.

`nv04_display_destroy` restores the encoders and CRTCs (`crtc.c:693-697`).
This leaves CR44 at the last head that dispnv04 touched (`NVSetOwner`,
`hw.c:84-101`). **Correction (21.10):** the unbind does not end there.
nvkm's devinit saves the firmware owner at its first preinit and writes it
back at the device's destruction, after the display's destroy
(`devinit/nv04.c:410-412, 428-433`; `nouveau_drm.c:844-846`). The take-back
therefore finds the firmware routing, and the module test checks this on
every chip.

nv2d's take-back checks the firmware routing (`engine.c:660-663`: owner 0
with head A, or owner 3 with head B) and refuses any disagreement. A
display-enabled bind/unbind on a two-head board would therefore quarantine
the 2D owner at its take-back.

Bring-up precondition (*proposed* in the first part; **withdrawn** in
21.10): nv2d would save CR44 before it lends the engines and write it back
before the take-back. Upstream already does this (see the correction above),
so nv2d is unchanged.

**Policy** (*proposed*, decision 21.8-2):

- **Until the DDX lands: `LINUXDRM_KMS_OBJECTS`.** The module creates and
  probes its CRTCs, encoders and connectors (DCB and EDID through nvkm's
  I2C) and never commits. nv2d stays the display owner, and the module is
  bound only while a GL client is open (20.4).
- **With xf86-video-nouveau 1.0.1, `LINUXDRM_KMS_PROVIDER`.** The DDX is
  KMS-only. The module then becomes the family's mode provider for the
  session (V/registry.c). nv2d hands it the scanout, and the DOS hand-off
  runs through `linuxdrm_kms_suspend`/`_resume`, the legacy sequence of
  gpu-platform 14.8.

**Next steps of the bring-up:**

1. Link `DISPLAY` and `DISPLAY_I2C` in place of the 16 stubs, with the 15
   seams as recorded refusals and no-ops.
2. Give the model VBIOS a DCB, or rely on upstream's fabricated CRT for a
   missing DCB (`nouveau_bios.c`).
3. Have the model answer DAC load detection and DDC (NACK).
4. Set `kms = LINUXDRM_KMS_OBJECTS` in `device.c nv61_module`.
5. Test the objects through GETRESOURCES/GETCONNECTOR on the layer and
   check that CR44 and the CRTC state are the same after an unbind.

The layer's `i2c_new_client_device` answers -ENODEV (no client drivers),
so the CH7006 and SIL164 slaves do not bind. TV-out on NV4x external
encoders and DVI through an external SIL164 need that layer service.
Request to fx-gpuplat: decision 21.8-3.

### 21.6 DDX 1.0.1

The DDX waits for fx-xddxinteg round 2 on the integration. At 16:16 it was
absent and `wt/xddxinteg` held round 1 only (`6ee7c5478`). At 19:17
`wt/xddxinteg` holds round 2 (`d1dc07f30`), but the integration head
`1bc22ccd8` does not contain it (`git merge-base --is-ancestor wt/xddxinteg
wt/beta-img53L` answered no; `git log wt/beta-img53L --oneline | grep
xddxinteg` is empty).

### 21.7 Host evidence (round 9)

`build/codex/nv30-report.md` "Round 9" has the commands and exit codes.
Summary:

- the nv2d adapter (4 new mutants) and the model;
- the platform (heap layout on four boards, 1 new mutant);
- the module test, seven chips, with `nv61_ram_user` equal to the module's
  `ram_user`;
- the display stage;
- the link-switch records with their flipped-switch self-test;
- (21.10) the display units linked: the kernel tier's link check, the
  module test's display objects and CR44/lock checks on seven chips (ASan
  and UBSan tiers, Mesa tier), 3 new module mutants.

### 21.8 Decisions needed (round 9)

1. **VRAM above BAR1.** Option (a): keep it unused, as xf86-video-nv does
   (this round). Option (b): give it to TTM as upstream nouveau does. (b)
   needs PRESENT to read a colour object placed above BAR1, either by
   moving it below `mappable` first (the upstream fault path's move, a
   layer hook in `linuxdrm_bo_vmap`) or by a GPU blit into the scanout
   (fx-r300 round 7's form).
2. **The KMS policy and owner switch** (21.5): OBJECTS until the DDX
   (now declared in the module record, 21.10), then PROVIDER with nv2d
   handing the scanout over. The CR44 precondition is withdrawn: upstream's
   devinit restores the firmware owner (21.10).
3. **fx-gpuplat**: I2C client devices (`i2c_new_client_device` with
   `drm_encoder_slave`) for the CH7006 and SIL164 encoders, and the
   DisplayPort helpers stay absent (pre-NV50 has no DP).
4. **The About row's text**: "Linux nouveau DRM module (GeForce FX-7)" is
   this lane's proposal. The lead adds it, with the frames re-pinned, when
   the switch goes on.
5. **(21.10) The display in every bind.** With the display units linked,
   every bind (each GL client's OPEN and CLOSE) runs upstream's display
   create/init/destroy: state saves and restores of both CRTCs and the DAC,
   DDC polling every 10 s while bound, 32 KiB of cursor objects in the
   heap. These are upstream's actions; the alternative is a bound module
   without its display (rounds 7-8), which is not upstream's shape.
   Accepting it is the lead's call when `NOUVEAU61_LINK` goes on. The
   board test of 21.9 shows whether a CRT or DVI picture flickers at an
   OPEN/CLOSE.
6. **(21.10) Two listed port-glue rules**: a BAR1 `ioremap` of the module
   goes to the layer's `io_map` (one seam), and an identical BAR range
   shares a live cookie. Both are in `nouveau61/port.c` (glue, not layer
   or upstream code); recorded for review.

### 21.9 Evidence each round-9 piece needs

| Piece | Host | QEMU | Real board | Tester logs |
| --- | --- | --- | --- | --- |
| 2D window of a 512 MiB board | done (adapter test, mutants) | impossible (no NV device) | needed: a 512 MiB GeForce 7 (7900 GS/GT/GTX 512) with 2D, then GL | yes (`[accel] driver=nv2d ready=1`, `[3d] nouveau61 load ... heap=`) |
| Heap end at `ram_user` | done (platform layout, module cross-check, mutant) | impossible | needed: the first GL OPEN on any FX/6/7 (the bind no longer refuses the heap) | yes (no "owner 3D heap ... unusable") |
| About rows with the switch | done (records check, flipped self-test) | the boot smoke with the switch on (About frames) | n/a | n/a |
| `io_map` identity | done (text comparison) | n/a | n/a | n/a |
| Display units staged | done (display stage) | n/a | needed after the bring-up: per output type (VGA, DVI, TV) | yes (`[nouveau61]` DCB/connector records) |
| Display units linked (21.10): objects, load detection, OBJECTS refusals | done (model: seven chips, CRT with and without load, mutants) | impossible (no NV device) | needed: one GL OPEN/CLOSE on a FX/6/7 with a CRT and one with a DVI panel; the DCB, connector and CR44 records, no lost port, no visible flicker | yes (`DCB version`, `DCB outp`, the take-back's `[accel] driver=nv2d ready=1`) |
| CR44 restored by upstream at the unbind | done (model: head A and head B firmware owners, every chip) | impossible | needed: a board whose firmware uses head B (a panel on head B), the take-back after a GL client | yes (no `nouveau_takeback_failed`) |
| Text-mode font save refused, not lost | done (model NV3x runs, mutant 5) | impossible | not reachable on CiukiOS (binds happen in graphics mode) | n/a |

### 21.10 KMS bring-up: the display units linked (OBJECTS)

The second part of the round (resumed session, 2026-11-25 18:51-19:30)
carried out the next steps of 21.5.

**CR44: upstream restores it.** nvkm's NV04-family devinit (used by every
NV30-NV4x chip: `nv04/nv05/nv10/nv1a/nv20` devinit all name
`nv04_devinit_preinit` and `nv04_devinit_dtor`) does two things:

- At the first preinit it saves the VGA owner (`nvkm_rdvgaowner`: CR44 on
  CRTC0, `engine/disp/vga.c:162-185`) and unslaves the CRTCs, writing owner
  0 (`devinit/nv04.c:410-412`). Then it unlocks the extended CRTC registers
  (`devinit/base.c:93`).
- At its destruction it writes the saved owner back (`nv04.c:428-433`,
  `nvkm_wrvgaowner`, with NVSetOwner's NV11 sequence) and locks them again
  (`base.c:116`).

`nouveau_drm_device_remove` destroys the nvkm device after
`nouveau_drm_device_fini`, which includes the display's destroy
(`nouveau_drm.c:844-846`). Whatever head dispnv04 left in CR44, the unbind
ends with the firmware's owner. So the precondition proposed in 21.5 is
withdrawn: nv2d is unchanged. nv2d's take-back reads CR44 before its own
unlock, as upstream's preinit does (it reads the owner before
`nvkm_devinit_preinit` unlocks).

The module test now starts every bind from a firmware owner: head A (CR44
0) on the PROM runs and head B (CR44 3) on the PCI-ROM and platform runs.
While bound it checks that the registers are unlocked (CR1F 0x57) with
CR44 at 0 or 3. After every unbind it checks the firmware owner and the
lock (CR1F 0x99). This passes on all seven chips and in the DOS hand-off
runs.

**The units are linked** (`build.py`):

- `DISPLAY` is part of `upstream()`: 257 units, 251 of them upstream (247
  byte-identical, 4 with the listed changes).
- `excluded.c` loses `nv04_disp_new`. `excluded_drm.c` loses the headless
  `nouveau_display_create` and 12 other stubs of `DISPLAY_REPLACES`.
- The 15 references of `DISPLAY_SEAMS` are recorded refusals and no-ops in
  `excluded.c` (nvkm side: `nv50_disp_root_mthd_`, `nvkm_dp_new`,
  `nvkm_dp_disable`) and `excluded_drm.c` (the rest). Each answers what
  upstream would for a board without that hardware:
  - `nouveau_dp_detect` answers `NOUVEAU_DP_NONE` and `nv50_dp_mode_valid`
    answers `MODE_BAD`;
  - `nv50_has_mst` answers false;
  - `nouveau_fbcon_output_poll_changed` is upstream's return without an
    fbdev helper (`nouveau_fbcon.c:497-498`).
- `nouveau_bios.c` is compiled with its `nouveau_bios_init`/`_takedown`
  renamed (`BIOS_RENAMES`, a build-level rename recorded in `PATCHES.md`).
  `excluded_drm.c`'s `nouveau_bios_init` reserves the owner's VRAM (D3)
  in the slot of `nouveau_drm_device_init` and then runs upstream's parse.
  The takedown runs upstream's, then releases the reservation.
- `DISPLAY_I2C` (CH7006, SIL164) stays staged: other Linux modules, reached
  only through `i2c_new_client_device`, which the layer refuses (21.8-3).
- The module record declares `.kms = LINUXDRM_KMS_OBJECTS`. This was
  already the layer's default for a module without a driver record; the
  bind's "no mode policy declared" record line is gone.
- Size: text/data/bss of the staged object grows from 554 544/1 232/6 036
  to 685 392/4 580/6 168. It still has 41 listed kernel imports and no
  FPU/SIMD instructions.

**One `io_map` seam in the port (BAR1).** The port's `ioremap`
(`port.c ciuki_nv61_ioremap`) used to give any BAR range a cookie. The
owner then answered the first access to a BAR1 cookie by losing the port
(`nouveau61_platform.c at()`: "no CPU window"). The one upstream caller that
ioremaps BAR1 is dispnv04's VGA font save on a board in text mode
(`hw.c:332-337`, VRAM 0-64 KiB). With the display linked, that save would
have lost the port at its first bind in text mode.

A BAR1 ioremap is now the layer's `ldrm_ioremap` with the caching each
`ioremap*` variant asks for (UC, WC, cached), i.e. the owner's `io_map` with
its heap rule, like the TTM kmaps. `iounmap` of a non-cookie address goes
back to `ldrm_iounmap`. Outside the heap the owner refuses, and upstream
logs "Failed to map VRAM, cannot save/restore VGA fonts" and skips the save
and the restore. On CiukiOS the bind happens in the desktop's graphics mode
(a GL client's OPEN), where `nouveau_hw_save_vga_fonts` returns before the
map (`hw.c:322-327`); the text-mode path is a bounded refusal.

**Shared cookie for an identical BAR range.** `nv04_display_create` maps the
device object (`dispnv04/disp.c:230`). `nvkm_udevice_map` answers BAR0 whole
(`engine/device/user.c:253-261`), the same range as nvkm's own `device->pri`.
A fresh cookie would have taken a third BAR0-sized range (16 MiB on these
boards) from the board's reservation. `nouveau61_platform.c cookie_need`
covers two (D9, 20.2), and it lives in a kernel MMIO region of 120 MiB
(`core/vmm.c` `MMIO_REGION`-`MMIO_END`). Without room, `nvif_object_map`
fails silently and dispnv04 falls back to the ioctl path.

A further ioremap of the identical range now shares the live window's
cookie, with a reference count. The window ends at the last `iounmap`, and
cookie space is still never reused. Linux maps the same physical range at
two addresses; here both decode to the same BAR offsets. The measured
cookie use is unchanged: the bound `2 x BAR0 + RAMIN BAR + 4 MiB` holds.

**The model** (`tests/host/nv30_port_test.c vbios_build`,
`nv40_gpu_model.h`) gains what every BIT VBIOS of these boards carries and
the linked `nouveau_bios.c` requires (`parse_bit_structure`: 'i' and 'I'
are mandatory; `parse_dcb_table`: a BIT image without a DCB is -EINVAL):

- an 'I' entry of 14 bytes;
- a DCB 3.0 at the 0x36 pointer (signature 0x4edcbdcb, header 0x16) with
  one on-chip CRT on DAC A for heads A and B, I2C index 0, 400 MHz, plus
  the end-of-list entry;
- an I2C table 3.0 with the NV04 bit-banged bus CR3F/CR3E.

The DDC bus is open-drain without a slave, so every address is NACKed and
there is no EDID. The DAC's comparator sets PRAMDAC_TEST_CONTROL bit 28
(read-only) while a test point is inserted and a monitor is attached
(`dac_load`). The attribute controller (AR10 bit 0) puts the board in
graphics mode on every run except the NV3x runs, which are in text mode for
the bounded font-save refusal.

**The objects through the layer** (`display_objects`, every chip, on a
primary file, the DRM master):

- GETRESOURCES: 2 CRTCs, 1 encoder, 1 connector, no framebuffer, maximum
  4096x4096.
- GETCONNECTOR with a monitor's load: VGA, connected, found by DAC load
  (`nv17_dac_detect`), modes up to 1024x768 (`drm_add_modes_noedid`).
  Every register the probe borrowed is put back (TEST_CONTROL of both
  heads, DACCLK, TESTPOINT_DATA, POWERCTRL_2) and CR44 is not moved.
- GETENCODER: a DAC for heads A and B, on no CRTC.
- GETCRTC: no framebuffer, no mode, gamma size 256.
- SETCRTC: -EACCES before the driver (OBJECTS), with no register write.
- GETCONNECTOR without the load: disconnected, no mode.

`info.vram_available` now also subtracts the two 16 KiB cursor objects that
dispnv04 pins in VRAM (`crtc.c:1327-1333`). No excluded entry point is
reached by the bind.

**Mutants** (module tier, all caught):

- 5: a BAR1 ioremap gets a port cookie again ("BAR1 io maps").
- 6: no shared cookie ("cookie bytes used").
- 7: `nouveau_bios_init` without the owner's VRAM reservation ("owner
  heap").

**What the bind does on a real board now** (the lead's information for
`NOUVEAU61_LINK`). These are upstream's actions, at every GL client's
OPEN/CLOSE (round 8: the module is bound only while a client is open):

- `nv04_display_create`: the attribute-palette toggle of the font check (a
  blank of microseconds), the CRTC and encoder state saves (reads, CR44
  moved per head).
- `nv04_display_init`: the same saves again.
- `drm_kms_helper_poll_enable`: every 10 s while bound, the analog
  connector is polled by DDC only (no load detection without force,
  `nouveau_connector.c`).
- At the unbind: the encoder and CRTC restores write the saved state back
  (the same values the owner's mode set programmed), then nvkm writes back
  the firmware's CR44.
- The cursor objects take 32 KiB of the 3D heap.

Nothing is committed. Load detection, which borrows a head's DAC routing
for about 10 ms (`nv17_dac_sample_load` sleeps 4+1+5 ms), runs only for a
DRM master's GETCONNECTOR, and no CiukiOS client is a master until the
DDX. The board-level evidence (one bind/unbind on a FX/6/7 with a CRT and
with a DVI panel, flicker and the take-back observed) is listed in 21.9.

**Still open in KMS:**

- PROVIDER and the owner switch with the DDX (decision 21.8-2).
- TMDS/LVDS outputs (`nv04_dfp_create`) and on-chip TV (`nv17_tv_create`)
  are compiled and linked but not yet exercised by a model DCB entry.
- The external encoders need the layer's I2C client devices (21.8-3).

## 22. Round 10 (2026-11-25, fx-nv30)

Directive "Round 10" (19:22). No merge this round: at 19:23 `git log
wt/beta-img53L --oneline | grep xddxinteg` is empty (the integration head
is `1bc22ccd8`; fx-xddxinteg round 2 is `d1dc07f30` on `wt/xddxinteg`
only), so the directive's "otherwise do the rest" applies and the nouveau
1.0.1 DDX waits (22.5). Nothing is committed.

### 22.1 The module binds once, as Linux binds nouveau at boot

**Upstream's lifetime.** Linux registers nouveau's PCI driver once
(`nouveau_drm_init`, `nouveau_drm.c:1371-1397`) and the PCI core probes the
device once (`nouveau_drm_probe`, `:762-834`). `nouveau_drm_device_init`
(`:559`) creates the display (`nouveau_display_create`,
`nouveau_display.c:659`, with dispnv04's CRTC and encoder state saves and
its two pinned cursor objects, `dispnv04/crtc.c:1320-1345`) and
`nouveau_display_init` enables the output polling
(`drm_kms_helper_poll_enable`, `nouveau_display.c:587`). All of it lives
until the device goes. A file's open and close (`nouveau_drm_open`,
`nouveau_drm_postclose`, `nouveau_drm.c:1105-1175`) create and free that
client's state only; they take runtime-PM references, but on a desktop
board runtime PM is off (`nouveau_pmops_runtime`, `:1024-1029`: only
Optimus or a v1 DSM), so nothing is suspended between clients.

**Before round 10** the first GL client's OPEN bound the module and the
last CLOSE unbound it (20.4), so every GL program ran upstream's display
create/init/destroy, the DDC polling and the cursor objects (21.10, the
"display in every bind" decision 21.8-5). Without the self-test boot no
generation was ever qualified, so hardware GL was not reachable on an
ordinary boot at all (the probe was the only qualification).

**Round 10** (`nouveau61_platform.c`, `adapter.c`):

- **The device binding** is the 2D owner's start: after nv2d's activation
  of an NV30-NV4x/NV6x board passed (the DM9 comparison), `start` calls
  `nv2d_nv61_detected(generation)`. With fx-kmod this is where the module
  is loaded (`docs/design/kernel-modules.md`, owner decision R2-3: a
  display module loads when its provider is nominated).
- **The bind** runs once per mode generation, in the shared idle-priority
  worker (`render3d_probe_worker.h`, the other 3D owners' boot pattern):
  released by the desktop's first frame (`display_driver.desktop_presented`,
  new in nv2d), with the mode pinned (`fbdev_render3d_prepare`), in one
  presenter section (the round-8 sequence: the 2D owner lends PFIFO, PGRAPH
  and RAMIN, the claims, the cookie range, `nv61_bind`, then `nv61_smoke`).
  A GL program's OPEN that comes first binds at once through the backend's
  `prepare` hook (the same bind; the worker then finds it bound), and a
  QUERY in between answers "pending" (`admission_pending`). A busy
  presenter is waited for in 1 ms steps (2000 at most), never across a mode
  change.
- **Automatic Skip Driver.** Binding at the device binding instead of at a
  user's GL OPEN means a hang in nvkm's devinit, the engines' bring-up,
  the display's probe or the first fence would hang every boot on that
  board. Windows 98 handles exactly this with Automatic Skip Driver
  (Resource Kit, `wrkc27_3.htm`, ch. 27: "ASD tracks device load failures
  ... If Windows 98 stops responding when enumerating the same device on
  subsequent startups, ASD will automatically disable the device"). The
  bind runs under the session marker of `attempt.c`
  (`display_attempt_session`, key `3d-nouveau61`, fx-glacc's two-failure
  rule, the radeon2d `kms_host.c` D23 form): BEGIN before the bind, END
  after the bind and its fence round trip; a lost bind keeps the marker
  for the next boot's count; a marker an earlier boot left, or a store
  that fails, keeps 3D off for this boot with nothing touched ("bind
  refused ... 3D off for this boot"; attach declines `attempt_retained`).
- **GL programs** open and close DRM files on the bound device: the
  backend's `reserve`/`unreserve` only count (`opens`, `closes`); no
  presenter section, no bind, no unbind. The self-test's probe
  (`qualify_3d`) binds if needed and makes one more fence round trip on
  the bound module; it never unbinds.
- **The end of the bind** is the 2D owner's stop: a mode change or a DOS
  full-screen session (the round-5 DOS hand-off contract, unchanged) closes
  the client, unbinds and gives the engines back; the next 2D start detects
  the board again and binds in the new generation. The bind is not carried
  across a mode change for the reasons of 17.3 and 18.2: the VBE mode set
  and DOS programs may write any VRAM and reprogram the board, and the 3D
  heap starts after the scanout of the mode it was laid out in. (Upstream's
  analogue is a resume, where nouveau re-runs the VBIOS init scripts,
  `nouveau_do_resume`, `nouveau_drm.c:928`.) Decision 22.7-1.
- **2D while bound.** One owner of PFIFO/PGRAPH per board (D1/D2) means the
  engines stay lent for as long as the module is bound: the desktop draws on
  the CPU and uses the software cursor, as it did while a GL client was
  open before round 10. nv2d's summary now names this ("lent_to_3d_port")
  instead of a stale reason. With `NOUVEAU61_LINK` on, an FX/6/7 desktop
  therefore loses nv2d's 2D acceleration and hardware cursor until the
  DDX's EXA (on its own channel, PROVIDER, 22.3) or an in-kernel 2D path on
  the module brings them back. Decision 22.7-2.
- **Records:** `[3d] probe driver=nouveau61 phase=queued ...` (the worker),
  `[3d] nouveau61 attempt begin/end ...`, `[3d] nouveau61 bind why=detection|open|selftest
  ... result= ... gpu_only= ... 2d=lent|owner|retained`, `[3d] nouveau61
  probe generation= ... drm=qualified|retained|fail`, `[3d] nouveau61
  declined reason=not_detected|bind_pending|bind_failed|attempt_retained|lost`.
- `scripts/build_kernel.py` lists the new kernel imports (the worker's task
  and wait, fbdev's mode pin and `fbdev_get`, the session marker and its
  VFS request scope) in `NOUVEAU61_OWNER_KERNEL_IMPORTS`; the
  `NOUVEAU61_LINK` comment describes the new lifetime.

### 22.2 VRAM above BAR1: the BAR-sized CPU window, the rest for the GPU

**Upstream.** Pre-NV50 nouveau gives TTM a range manager over the whole
`[0, ram_user)` whatever BAR1's size (`nouveau_ttm.c:181-200`
`nouveau_ttm_init_vram`, `:317` `vram_available = ram_user`). The CPU
reaches `[0, mappable)` with `mappable` = BAR1's size
(`nouveau_bo.c:1222`). A CPU access to an object above it moves the object
below first: a client's fault runs `nouveau_ttm_fault`
(`nouveau_gem.c:42-67`), which calls `nouveau_ttm_fault_reserve_notify`
(`nouveau_bo.c:1217-1260`: placements limited to `[0, mappable)`,
validated, i.e. moved by nouveau's M2MF copy). The limit stays on the
object, because `set_placement_list` never resets `fpfn`/`lpfn`
(`nouveau_bo.c:349-369, 404-417`). xf86-video-nv keeps the 2D owner in the
BAR-sized window (round 9, 21.1); nv2d is unchanged.

**Module side** (`nouveau61/device.c`):

- `reserve_end`: when VRAM is larger than BAR1, the owner's reservations
  are `[0, vram_first)` and `[vram_first + vram_bytes, mappable)` (its 2D
  tail and anything else in the window), and `[mappable, ram_user)` stays
  in nouveau's manager, GPU-only. Otherwise nothing changes (everything
  above the heap reserved). Record: "VRAM above BAR1: ... for the GPU
  only"; `nv61_stats.vram_gpu_bytes`.
- **Held during the bind.** Upstream's manager is empty at init, so
  drm_mm puts nouveau's first objects at the bottom of its one hole. Here
  the reservations leave two holes, and drm_mm's best fit (the smallest
  hole that fits) would place the NV17 fence page (`nv17_fence.c:133-140`)
  and the cursor objects, which the kernel maps, in the GPU-only hole
  whenever that one is smaller. A temporary pinned object holds
  `[mappable, ram_user)` while `nouveau_drm_device_init` runs and the end
  of `nv61_bind` releases it (`release_gpu_hold`).
- **The owner's PRESENT view** (`nv61_cpu_reach`/`nv61_cpu_release`, called
  by `present_bo` after the writers' wait): under the object's reservation,
  upstream's `nouveau_ttm_fault_reserve_notify`, then `ttm_bo_pin` (as
  `nouveau_bo_pin` ends) until the rows are copied. No room below BAR1:
  -ENOMEM, nothing copied, the port kept.
- **The verifier's reads** (`nouveau61/vpush.c`: the copies of the pushed
  ranges and the scans of fragment programs and index data) are CPU
  accesses too. `cpu_reachable` applies the same upstream function to a
  VRAM object that does not end below `mappable`; if it moved, the
  submission answers -EAGAIN. The client's relocations were applied for the
  old offset, so libdrm's restart (`xf86drm.c` `drmIoctl`'s EINTR/EAGAIN
  loop, kept and bounded in `sdk/gallium/libdrm.c`, `CG_DRM_RESTARTS`) runs
  the submission again: its validation finds the new offset and applies
  the relocations again (`nouveau_gem.c` `validate_list` presumed offsets,
  `nouveau_gem_pushbuf_reloc_apply`), and the object now stays below
  BAR1. If a verified prefix had already run (the sync service, 15.7), a
  restart would run it twice, so that submission is refused instead
  (recorded) and the next one reads the moved object. The verifier's
  contract (`verify.h`): a reader's -11 returns -11 at once, not counted as
  refused, with the channel state unchanged (`verify.c` `restart`,
  `stats.restarts`).
- **Other kernel maps.** nouveau's own kernel objects live in the window
  (the fence page and cursors through the hold; channel push buffers,
  abi16 notifiers and the verifier's copy objects are GART:
  `nouveau_chan.c:157`, `nouveau_abi16.c:353`, `vpush.c copy_object`).
  Upstream's relocation patch (`nouveau_gem_pushbuf_reloc_apply`) kmaps the
  push object, which libdrm places in GART; a VRAM push object above BAR1
  reaches the verifier's copy first, which moves it. TTM's memcpy move
  fallback cannot map above BAR1 (the owner's `io_map` refuses, bounded);
  nouveau uses its M2MF move on these chips (`nouveau_bo_move_init`).

**Platform and nv2d.** Unchanged: the owner's `vram_first`/`vram_bytes`
stay the CPU part of the heap (what `io_map` and the layer's `vram_frame`
admit); the module derives the GPU-only range from BAR1's size and
`ram_user`. A 512 MiB GeForce 7 behind a 256 MiB BAR1 now gives 3D about
248 MiB above the window besides the heap in it.

### 22.3 KMS policy: OBJECTS until the DDX, then PROVIDER (D3)

As the lead recorded: the module keeps `LINUXDRM_KMS_OBJECTS`
(gpu-platform-complete.md 13.2, D3 (b)): its CRTCs, encoders and
connectors exist for the bind's lifetime (now the mode's, 22.1), nothing
commits them, and no CiukiOS file is a DRM master, so load detection runs
only if a master asks. With xf86-video-nouveau 1.0.1 (KMS-only) the module
becomes the family's mode provider (`LINUXDRM_KMS_PROVIDER`, D3 (a)),
nv2d hands over the scanout, and the DOS hand-off uses
`linuxdrm_kms_suspend`/`_resume` (the legacy sequence of 14.8): 21.5's
plan, unchanged.

### 22.4 I2C client devices: an amendment for fx-gpuplat

dispnv04 binds its external encoders through `drm_i2c_encoder_init`
(`drm_encoder_slave.c`): the CH7006 TV encoder (`tvnv04.c:37-59, 238-241`)
and the SiI 164 TMDS transmitter of a DVI output (`dfp.c:624-653`,
`nv04_tmds_slave_init`). The layer answers `i2c_new_client_device` with
-ENODEV, so those outputs are not created. The interface this lane needs
is written as an amendment request for fx-gpuplat in
`gpu-platform-complete.md` section 23 (the layer owns the I2C core); this
lane's side (linking `DISPLAY_I2C` and registering the two drivers from the
module's init) follows when the layer adopts it.

### 22.5 DDX 1.0.1

Waits for fx-xddxinteg round 2 on the integration (22, preamble).

Update from fx-ddxnouveau Round 3: the pinned DDX now has a private recipe
on the unified server. Its additional channel objects, methods, arguments,
BO bounds and independent model effects are specified in
[`nouveau-ddx-methods.md`](nouveau-ddx-methods.md); lifecycle and K2 handoff
are in [`nouveau-ddx-port.md`](nouveau-ddx-port.md). This extends section
15.1's former refusal of pattern/ROP/beta groups under the existing
per-channel ownership and transactional shadow contract. It does not enable
`NOUVEAU61_LINK` or replace the production owner by itself.

### 22.6 Host evidence (round 10)

`build/codex/nv30-report.md` "Round 10" has the commands and exit codes.

- Platform (`tests/host/nv2d_nv61_platform_test.c`, the real resource
  registry): the bind at detection (queued at the 2D start, run after the
  desktop's frame under BEGIN/END, bound once with its claims, the engines
  kept lent), three GL programs' OPEN/CLOSE with no section, bind or unbind,
  PRESENT pinned and released (a refused pin copies nothing), the owner
  stop and the next mode's bind, the first OPEN binding before the worker,
  a busy presenter, the retained marker, a failed store, a failed bind not
  retried in its mode, a lost bind keeping its marker; 15 mutants
  (`tests/host/test_nv2d.py`), 6 of them new.
- Module (`tests/host/nv30_port_test.c`, the real units): `test_above_bar1`
  on an AGP NV40 and a PCIe G71 (NV49) with 64 MiB of VRAM behind a 32 MiB
  BAR1: TTM's GPU-only range, the kernel's objects in the window, a
  client's MAP moved by M2MF with its contents, the PRESENT view moved and
  pinned, a pushed range above BAR1 restarted (-EAGAIN, then verified and
  executed); every earlier chip run unchanged; 4 new module mutants.
- Verifier (`tests/host/nv30_verify_test.c`): the reader's -EAGAIN on NV34
  and NV49; 1 new verifier mutant.

### 22.7 Decisions needed (round 10)

1. **The bind's lifetime across mode changes** (22.1). Implemented: one
   bind per mode generation, ended by the 2D owner's stop (the round-5 DOS
   hand-off contract). The alternative is to keep the module bound across
   a mode change with nouveau's suspend/resume (`nouveau_do_suspend`/
   `_resume`, `nouveau_drm.c:863, 928`: VRAM evicted, the VBIOS init
   scripts run again) and a heap start that does not depend on the mode
   (the largest scanout the board offers). Proposed: keep the per-mode
   bind.
2. **2D and the cursor while bound** (22.1). With `NOUVEAU61_LINK` on, an
   FX/6/7 desktop draws on the CPU with a software cursor whenever the
   module is bound, now the whole session. Options: (a) accept it until the
   DDX's EXA (PROVIDER) brings 2D back on the module's channels; (b) route
   nv2d's accel operations through upstream's in-kernel 2D on the module's
   kernel channel (`nv04_fbcon.c` fillrect/copyarea/imageblit on
   `drm->channel`, an owner-kept unit today), with its own design; (c) keep
   the hardware cursor with nv2d (display registers, not PFIFO/PGRAPH)
   under a CRTC-index lock shared with the module's DDC polling. Proposed:
   (a) now, (c) as a small follow-up, (b) only if the DDX is late.
3. **The session marker's END point** (22.1): after the bind and its first
   fence round trip (the bring-up). A hang later in GL use is the layer's
   bounded GPU-hang path (fence timeout, quarantine), not a boot hang.
4. **fx-gpuplat amendment 23** (I2C client devices, 22.4).
5. **Restart of a verified submission** (22.2): -EAGAIN and libdrm's
   restart for an object moved by a verifier read, a refusal when a prefix
   already ran. For review.

### 22.8 Evidence each round-10 piece needs

| Piece | Host | QEMU | Real board | Tester logs |
| --- | --- | --- | --- | --- |
| Bind at detection, once per mode | done (platform test, mutants) | the boot smoke with `NOUVEAU61_LINK` on: no NV device in QEMU, so only "no detection" on other boards | needed: an FX/6/7 boot to the desktop, then two GL programs one after the other, then a mode change and a DOS session | yes (`[3d] probe driver=nouveau61 phase=queued`, `bind why=detection result=0`, one bind per mode, no `unload` between programs) |
| ASD session marker | done (platform test: retained, store failure, lost) | n/a | needed once: a forced reset during the bind, then two boots (3D off after the second) | yes (`attempt begin/end`, `3D off for this boot`) |
| CPU 2D while bound | n/a (behavioural) | n/a | the desktop's responsiveness on an FX/6/7 with the link on (decision 22.7-2) | `[accel] ... reason=lent_to_3d_port` |
| VRAM above BAR1 for the GPU | done (module test on NV40 and NV49 models, mutants) | impossible | needed: a 512 MiB GeForce 7 (7900 GS/GT/GTX 512, 7950 GT 512) running a GL program that allocates more than 256 MiB | yes (`VRAM above BAR1: ... for the GPU only`, `moved ... below BAR1`) |
| Verifier restart | done (unit and module tests) | impossible | the same board | yes (`the submission restarts` without a following `pushbuf refused`) |
| I2C client devices | interface only (gpu-platform-complete.md 23) | n/a | after the layer's implementation: a board with a CH7006 (TV-out) and one with an external SiI 164 (DVI) | yes (the encoders in GETRESOURCES) |

## fx-gpugates: functional admission supersedes evidence holds

The owner's driver rule 1 and fx-gpugates supersede historical requirements in
this record to wait for a board, tester, qualified profile or pixel-reference
result. Implemented paths attempt bring-up on the running machine. Successful
command completion and safe ownership/restoration authorize use; bounded hangs,
bus faults and memory-containment failures quarantine the affected path for this
boot and keep unproved writers' resources retained. Attempts and fallback causes
are recorded. Comparisons and field reports remain diagnostics.

This amendment does not complete an absent port or invent a hardware capability.
Upstream chip tables describe programming differences, not tested-board lists;
explicit user settings and live resource/protocol checks still apply. See the
[source/decision record](../validation/fx-gpugates.md) and the family ledger in
`config/hardware-support.json` (implementation tiers are independent of report
status).

Round 2 correction: `NOUVEAU61_LINK` stays **False** under the owner's decision
of 2026-11-25 (dev diary 2026-11-25-02), as clarified by the lead in
`fx-gpugates`: NV30/NV40/G7x hardware 3D turns on only when the X.Org nouveau
DDX supplies accelerated 2D as well. The hold is lifted when that DDX lands;
it does not wait for board or tester confirmation. The staged module remains
implemented, but the canonical hardware OpenGL/Direct3D provider is unlinked;
its About row and module image notices remain absent while the switch is off.

Once linked, the ordinary desktop bind and first fence authorize hardware.
Session history and failed marker storage are diagnostic, including END
failures and section retries; a live failed bind is still cached, and a lost
device retains claims and its attempt record for this boot. These runtime
changes remain in place. UMA ownership and unsupported NV68 3D remain
incomplete. NV04–NV20 belongs to fx-nvvieux and is untouched.

## 24. Accelerated DDX production owner (fx-ddxnouveau Round 4)

The owner's accelerated-2D condition is met by the complete nouveau 1.0.1
DDX on the shared server: real NV34/NV40/G7x channel models verify
solid/copy/composite, Xv and DRI2, including readback from the pinned KMS
front buffer and fault retention. `NOUVEAU61_LINK=True` packages the staged
6.1.100 object and the DDX in NVIDIA.CKM, beside the existing NV04–NV2x
service. The switch no longer holds these sources or their credits out of
the image. This does not claim physical-board qualification.

`nv2d_nv61_start` is the production activation under the fbdev presenter.
It borrows the existing display owner's claims, binds KMS PROVIDER and
publishes the DDX front BO; normal desktop fill/copy/sync run its EXA
callbacks. The owner closes clients and withdraws the BO before DDX/DRM
teardown, restoring the firmware view and saved CRTC/encoder state before
the generic DOS/mode transaction. The next activation binds fresh objects.
Actual startup faults permit the old adapter fallback only after successful
teardown; lost fences retain the owner and reject further access.

See [nouveau-ddx-port.md](nouveau-ddx-port.md#round-4-production-integration)
for primary-source comparisons, retained framebuffer ownership and the
host/LP64 versus i386/hardware evidence boundary. The primary-file DRI2
model does not change the SDK render-file personality or its ABI.

## 25. fx-nvops ownership and PCX reconciliation

The original Linux v6.1.100 chipset constructors, instance-memory units
and nouveau 1.0.1 DDX remain the programming authority. The native platform
verifies PCI Command writes, preserves possible bus-master ownership on
failed enable/disable, and prevents resource release after unproved DMA
disable. Only a verified word write clears that ownership; Status W1C bits
are preserved. No new donor patch, reset, panic or userspace ABI is added.

PCX fixtures retain the real bridge PCI ID and PCIe capability while the
original module and DDX discover the underlying NV34/NV35/NV36 chipset.
Those NV3x constructors use NV04 instance memory and MMU, not the NV40
RAMIN BAR. The platform removes its redundant 00f-series override and uses
the already resolved GPU architecture. The native capability walk masks
the reserved bits of its initial pointer
and stops at an `0xff` header, matching the pinned Linux PCI helper. An
inaccessible list cannot authorize a later apparent PCIe capability.
The original source files, exact versions, host boundaries and current
acceptance gaps are recorded in
[fx-nvops validation](../validation/fx-nvops.md).

This reconciliation does not admit UMA memory without its host backing
reservation, provide the missing v3.3 accelerated DDX transport, or turn
boot-long hang quarantine into recovery without a mode change. These
remain implementation obligations of fx-nvops; the existing functional
NV30/NV40 DDX integration and containment policy continue to apply.

## 26. fx-nvops original KMS cursor integration

The complete 1.0.1 DDX now uses its default hardware cursor configuration.
Its original `drmmode_display.c:380-439,1242-1251` calls the common native
X server CRTC cursor multiplexer and original DRM cursor requests. The
v6.1.100 `dispnv04/crtc.c:928-1040,1250-1251` backend remains unchanged.
`nouveau61_platform.c` exposes those wrappers through native cursor
operations; `nv2d/ddx_cursor.h` converts only native bitmap order/colours.
The shared registration service supports nouveau's ScreenInit ordering
before vtSema while retaining runtime VT checks. The module import
allowlist names the exact wrappers. Complete DDX GPU models and separate
production presenter fixtures exercise the path. This adds no host-memory
ownership or same-mode hang-recovery claim; those obligations remain.

## 27. fx-nvops continuation: LVDS and Render services

Linux v6.1.100 `nouveau_connector.c:665-733` now reaches its original LCD
ACPI fallback and lid test. Private typed callbacks supply the existing
kernel-owned cached panel EDID and lid fact; `nouveau_acpi.c:367-392`
defines the copied base-block semantics. Listed change 5 replaces only the connector ACPI include with the typed
owner declaration; CONFIG_ACPI stays uniform to preserve nouveau_drm
layout, while CONFIG_ACPI_BUTTON enables the original lid test. No AML interpreter,
hybrid-graphics provider or Linux record crosses the owner boundary.

The rotation investigation remains an admission gap. The attempted
Render/shadow integration is withdrawn because mapped BO relocation needs
stable native CPU views before 2D reuse and retained PM can be proved.
Native multiple/different scanouts, vblank/MSC/event/page-flip scheduling,
monitor/backlight publication, retained NV61 PM and same-mode hang recovery
remain incomplete. UMA still requires host physical backing ownership,
not just the original size detection. See the latest fx-nvops validation.

## 28. fx-nvops continuation: original Render and power query

The common DDX Render opt-in reaches the original rotated shadow/FB/mode
lifecycle. The Rankine verifier generator now expands the full 8x16
texture-matrix stripe from the pinned 1.0.1 class definition. G3 corrects
NV30 RepeatNone to its already supplied zero border; the original NV40
border choice is unchanged. Pristine release bytes and all draw-time
buffer ownership checks remain. The full host composition includes the
production pixman bridge and all 32 original library units, checked with
nm before localization. Native rotated/multiple/different-front publication
and vblank/page-flip scheduling remain open; see the latest validation.

The original v6.1.100 clock work now reads an owner-mediated cached power
supply fact instead of the port's constant-true inline. The query preserves
battery/external/backup, the upstream no-class mains default, unknown/error
and revoked-owner results. It evaluates no firmware and replaces no
original clock policy. The upstream comparison is Linux v6.1
power_supply_core.c:322-352 and pinned nvkm/subdev/clk/base.c:308-315.
Power-change notification, original monitoring/backlight publication,
VGA/console reconciliation and full retained NV61 PM remain incomplete.
UMA backing ownership and same-mode hang recovery still block admission.

## 29. fx-nvops continuation: owner-mediated PCI services

Primary-source comparison before implementation used Linux v6.1
[PCI services](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/pci/pci.c)
(`pci_save_pcie_state:1404-1427`, `pci_save_state:1548-1572`,
`pci_restore_state:1657-1689`, `do_pci_disable_device:2067-2077`,
`pci_power_up:1129-1181`) and
[configuration access](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/pci/access.c).
The [PCI PM contract](https://docs.kernel.org/power/pci.html) distinguishes
native D3hot from firmware power removal. The pinned v6.1.100
`nouveau_drm.c:974-994` calls these OS services around its original retained
suspend/resume; successful no-ops cannot supply that contract.

The private NV61 PCI adapter must validate object/BDF/identity and width,
keep peer handles read-only for their bound lifetime, and preserve failed
configuration as a retained-owner fault. Normal-header restore saves all
header words but replays only writable controls, with PCIe controls before
BARs and Command last; Status/PME W1C bits are never replayed. AGP state
belongs to the existing requester bridge. Device disable clears bus mastering
without withdrawing inherited VGA/MMIO decode, matching Linux's x86 service.
D0/D3hot require actual PMCSR writes, delay and readback. A state-changing
request additionally requires the native owner's explicit drained-IRQ,
client and CPU/BAR-view boundary; absent proof refuses it. This supplies
PCI services and does not by itself complete retained NV61 console PM.
No device reset, mode change, memory limit or new panic is introduced.

## 30. fx-nvops resume: original external encoders and I2C lifetime

The three complete pinned Linux v6.1.100 external encoder units now link
in the NV61 object: `drivers/gpu/drm/i2c/ch7006_drv.c`, `ch7006_mode.c`
and `sil164_drv.c`. Their original module entries register before the
original nouveau PCI probe and unregister after clean failed probe or
original device removal. The existing serialized shared LinuxDRM I2C
service now creates real client/device records, matches IDs and executes
original probe/remove callbacks, including managed-action and last-device-
reference lifetimes. Adapter removal retires clients first; driver removal
allows rebind and tolerates a callback retiring a sibling. The K2 scanner
covers registered/active callbacks, including retained failed lifetimes.

Linux v6.1 `drivers/i2c/i2c-core-base.c` supplies the service semantics;
the exact comparison and links are in the NVIDIA I2C continuation of
[gpu-platform-complete.md](gpu-platform-complete.md). Pinned original
encoder programming remains authoritative. CH7006 allocation guards
(change 6) and shared `drm_encoder_slave.c` failed-initializer cleanup are
listed exact derived-source patches. Pristine release hashes are unchanged.
Independent register fixtures run the complete original probe, mode,
DPMS, save/restore, dual-link and refusal/rebind callbacks, with initializer
and resource/mode allocation injections and balanced teardown. Full-family
and module evidence is recorded in [fx-nvops](../validation/fx-nvops.md).
This supersedes only the staged-encoder/I2C-client implementation hold;
whole-family admission remains partial.

The saved NV61 `pci.c` continuation has also been exercised after the
merge: bound and read-only peer identity/configuration, capability walk,
header/PCIe/PCI-X save/verified restore, preserved W1C bits, checked DMA
ownership, D0/D3hot delay/readback and I/O revocation. These are OS PCI
services. The native `power_ready` boundary still refuses retained console
PM until that complete BAR/CPU-view/IRQ/AGP/device transaction exists.
It is not a successful no-op suspend or a retained-PM admission claim.

## 31. fx-nvops final round: original hwmon and VGA units, owner decisions

Primary sources: Linux v6.1.100 `drivers/gpu/drm/nouveau/Kbuild`
(`nouveau-y += nouveau_hwmon.o`, `nouveau_vga.o`, `nouveau_fbcon.o`,
`nv04_fbcon.o`; `nouveau-$(CONFIG_ACPI) += nouveau_acpi.o` inside
`ifdef CONFIG_X86`; `nouveau-$(CONFIG_DRM_NOUVEAU_BACKLIGHT) +=
nouveau_backlight.o`), `nouveau_drm.c:594-680` (init and fini order),
`drivers/hwmon/hwmon.c` (SHA-256
`ba7b6501ebf82011adf645c731b72a7e69607e15e575c3e81a28e17d3b4ff36c`),
`include/linux/hwmon.h`, `hwmon-sysfs.h`, `vgaarb.h` (SHA-256
`cc543cc887b147746c09545a23ff9f66d3f1567054592a395cc09a5533a7d47e`),
`vga_switcheroo.h` and `drivers/pci/vgaarb.c:1478-1500`, all at
https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/?h=v6.1.100
(cross-checked with the GitHub mirror's v6.1.100 tag).

**hwmon (linked).** `nouveau_hwmon.c` is compiled unchanged with
`CONFIG_HWMON`, as every distribution kernel builds it.
`nouveau61/hwmon.c` reproduces the registration half of
`drivers/hwmon/hwmon.c`: the attribute templates, `hwmon_genattr(s)`,
`__hwmon_create_attrs`, the show/store dispatch to the chip's ops, the
`name` class attribute, the hwmonN id and the argument checks of
`hwmon_device_register_with_info` and `hwmon_device_unregister`. Without
sysfs, `device_add`'s attribute files are the module's registry; the owner
reads them through `nv61_attribute_next`/`nv61_attribute_read`, inside the
layer's call context, as the v3.3 port's `nv_mesa_attribute_next/read`
(`nv2d/mesa/monitor.c`). A read refuses while the board's PCI
access failed or it is in D3; a quarantined device refuses as its clients'
requests do. The original removal unregisters the device; `device.c`
checks after every removal and unwound probe that nothing was left
(`ciuki_nv61_hwmon_teardown`, logged when it finds a leftover). The bind
logs `[3d] nouveau61 attribute ...` for the temperature, fan and voltage
inputs and `pwm1` (at most 16 lines) and one `[3d] nouveau61 hwmon` summary.
NV3x chip tables have no therm, volt or iccsense (`device/base.c`), so
`nouveau_hwmon_init` skips the registration there, as upstream.
`nvkm_iccsense_read_all` is a recorded refusal: iccsense exists from
`nvc0_chipset` on (`base.c:1349`); without it no power attribute is
visible (`nouveau_hwmon.c:246-252`) and the read returns -EOPNOTSUPP first.
Not built, as on an x86 PCI GPU: thermal-zone registration
(CONFIG_THERMAL_OF, an OF node), trace events, `hwmon_notify_event`
(nouveau never calls it).

**VGA arbiter and switcheroo (linked).** `nouveau_vga.c` is compiled
unchanged with `CONFIG_VGA_ARB` and `CONFIG_VGA_SWITCHEROO` off, the
configuration the i915 port already uses: `vga_client_register` answers 0
without keeping the decode callback (the module's
`include/linux/vgaarb.h` reproduces the v6.1.100 header's `!CONFIG_VGA_ARB`
branch; `video/vga.h` is left out because nothing in the module uses it),
and the switcheroo calls are the shared tree's v6.1.100
`vga_switcheroo.h` inline stubs, replacing the hand-written ones (one of
which answered -EINVAL where upstream answers 0). Linux calls the decode
callback only once userspace has used the arbiter and only while two VGA
devices exist (`vgaarb.c:1478-1500`); CiukiOS decodes legacy VGA through
its owner (DOS sessions, nv2d hand-back), so no second arbiter runs.

**fbcon (owner-kept).** `nouveau_fbcon.c` is `nouveau-y`, but its init
calls `drm_helper_disable_unused_functions` (`nouveau_fbcon.c:583`) even
with `CONFIG_DRM_FBDEV_EMULATION` off. That helper switches off every CRTC
without a bound connector (`drm_crtc_helper.c`), which is the CRTC the
owner scans out from when the module binds (the module creates its KMS
objects and never commits a mode; section 22.3). `excluded_drm.c` keeps
upstream's answers for a driver without an fbdev (`drm->fbcon` NULL:
`nouveau_fbcon.c:475-480`, `:491-498`, `:602-607`). Linking it needs a
lead decision on the console/scanout contract at bind, not more glue.

**ACPI (configured out, as upstream without CONFIG_ACPI).**
`nouveau_acpi.c` is built only with `CONFIG_ACPI`; the module is compiled
without it (section 27: one `nouveau_drm` layout for every unit, the LVDS
EDID and lid calls served by the owner's typed adapters, change 5). Its
services are the _DSM Optimus/hybrid switch, the _ROM VBIOS fetch and MXM;
CiukiOS's ACPICA interpreter runs in the acpi-power worker, so a
synchronous _DSM/_ROM bridge from the module's call context is a new
kernel interface (a lead decision, listed in the lane report).

**Backlight (configured out).** `nouveau_backlight.c` needs
`CONFIG_DRM_NOUVEAU_BACKLIGHT` and a backlight class provider. Linux
v6.1 registers `nv40_bl_ops` (`NV40_PMC_BACKLIGHT`) for an LVDS connector
from `nouveau_connector_late_register`, after asking ACPI video whether the
native interface should be used. The shared layer has no backlight class
yet: i915 keeps a module-local class device that nothing publishes, and
radeon refuses the registration. Publishing a native method through
`core/backlight.c` needs a new `CIUKI_BACKLIGHT_*` method value and a
precedence rule against ACPI video and the ThinkPad method; that is a
common-layer decision for all three Linux families, recorded for the lead.

Host evidence: `tests/host/test_nv30_port.py` (NV40/NV4x registration,
enumeration and reads through the original callbacks, a calibrated VBIOS
sensor on NV4B/NV46 for `temp1_input`, `temp1_crit` and the extra group's
`temp1_auto_point1_temp`, short/unknown/no-page refusals, every allocation
of the registration failed in turn with no leak, NV3x skipped,
removal leaving nothing); `DISPLAY_REPLACES` keeps the old hwmon/VGA
no-ops from returning; `DISPLAY_SEAMS` records the iccsense refusal.


## 32. fx-gpunv round after the restart: vblank, UMA, recorded boundaries (2026-12-19)

Primary sources: Linux v6.1.100 `drivers/gpu/drm/drm_vblank.c`
(`drm_wait_vblank_ioctl`, compiled unchanged in the shared layer),
`drm_ioctl.c` (`drm_ioctl_permit`), `nvkm/subdev/fb/ramnv1a.c:27-56`,
`ramnv44.c:27-30`, `nv4e.c:36`, `nv46.c:50`, `nvkm/engine/fifo/base.c:37-45`,
`fifo/nv04.c:169-300,383` (https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/?h=v6.1.100);
xorg-server 1.11.0 `hw/xfree86/dri2/dri2.c:845-887` (upstream the DRI2 swap
interval is the X server's).

**32.1 Vblank waits (A9).** The shared layer's `linuxdrm_wait_vblank` runs
`DRM_IOCTL_WAIT_VBLANK` through `drm_ioctl` on a window of its own (nothing
else of a user is read). Waits must not hold the render3d service reservation
(`w32_render3d_locked`) the whole layer is serialized by, so the adapter's
`ld_wait_vblank` loops: each attempt takes the reservation, enters a frame
with `restart` 1 and calls the unchanged ioctl. `wait_event_interruptible_timeout`
on a CRTC's vblank queue (only those: `ldrm_wait_restart`) takes one wait
step and answers `-ERESTARTSYS` when the condition is false; upstream's
`drm_wait_vblank_ioctl` then rewrites the request to the absolute target with
`_DRM_VBLANK_RELATIVE` and `NEXTONMISS` cleared (libdrm's `EINTR` restart), the
adapter releases the reservation, yields 1 ms (`render3d_host.yield`) and
retries. After 3 s the attempt is `restart` 2, which answers the timeout
(`-EBUSY`) at once. Without the host clock and yield the answer is
`-EOPNOTSUPP`. A device held for Stand by answers `-EAGAIN` (34.5).

Routing: the NV30 lease holder's file is a render-minor client (nouveau61 has
no `.authenticate`), and v6.1 refuses `WAIT_VBLANK` to render files
(`drm_ioctl_permit`). Upstream a DRI2 client's swaps are scheduled by the X
server on its own primary file. `linuxdrm_wait_vblank` therefore answers a
render client's wait on the display server's file: the DDX master
(`linuxdrm_open_display`) first, else the owner's in-kernel KMS client
(`ldrm_kms_wait_vblank`); alone, the render file gets upstream's `-EACCES`.
Gallium's frontend (`sdk/gallium/frontend.c`) schedules swaps as
`DRI2SwapBuffers` does (`target = max(last + interval, current + 1)`, re-based
on the current MSC) with an absolute wait before the present, and offers
swap control only after a `RELATIVE 0` probe answers (`cg_family.vblank`, the
nv30 family sets it).

**32.2 UMA ownership (A3, D4).** C51 (`0240`), C61 (`03d0`) and C67/C68
(`0531-053e`) bind under the same proof as the nForce IGPs
(f7-family-nvidia-nv04-nv20.md, "fx-gpunv: vblank, swap interval and UMA
ownership"). Their size is PFB `0x10020c` as v6.1 reads it for every one of
them (`nv4e.c` and `nv46.c` use `nv44_ram_new`: `& 0xff000000`); the owner
takes the 2D donor's wider `& 0xfff00000` so the proved interval covers both.
This supersedes the IGP refusal of section 17.5 (and its "IGP refusal" table
row): the proof the earlier round asked for is now the E820 map itself.

**32.3 Recorded boundaries (lead decisions of 2026-12-19).**

- **D2 _DSM/_ROM/MXM (not implemented).** Optimus and _DSM hybrid laptops are
  2009+, outside the 1998-2004 baseline (`hardware-baseline.md`). The module
  stays built without `CONFIG_ACPI` (section 31). Remaining.
- **D3 fbcon (intentional boundary).** `nouveau_fbcon.c` and `nv04_fbcon.c`
  are not linked. CiukiOS has no Linux console; the scanout owner is the
  CiukiOS display owner, and `nouveau_fbcon_init`'s
  `drm_helper_disable_unused_functions` would switch off the CRTC the owner
  scans out from at bind (section 31). `excluded_drm.c` keeps upstream's
  answers for a driver without an fbdev.
- **D4 A5 same-mode recovery (upstream behaviour).** Linux v6.1 has no
  pre-NV50 channel recovery: `nvkm_fifo_recover_chan` WARNs and returns when
  the FIFO has no `recover_chan` (`base.c:37-45`), and the NV04-family FIFO
  (`nv04.c:383`) sets none; its cache and DMA-pusher error handlers report and
  skip (`nv04.c:169-300`). The faulting channel's client gets the error; the
  CiukiOS device is retained and quarantined as before.

**32.4 A6 retained console PM (remaining; superseded by section 33).** The production
`nv61_io.power_ready` is still not installed, and the NV61 platform has no
system-sleep provider (`display_mode_provider.suspend/resume`); without it
`pci_set_power_state` refuses state changes (`nouveau61/pci.c:311`).
Installing it needs the whole transaction the v3.3 provider has
(`mesa_platform.c` `native_suspend/resume`): the DDX paused and its front
reclaimed, every client and the IRQ drained, CPU/BAR views and the AGP
aperture revoked, then upstream `nouveau_pmops_suspend` ->
`nouveau_do_suspend` and the PCI save/D3hot, and the reverse on resume with
the front republished, plus NV61's movable native views (nouveau-ddx-port.md).
That transaction was not built in this round; `power_ready` returning 0
without it would be a no-op claim, which the contract forbids.

## 33. fx-nvops round A6: retained Stand by of the 6.1 port (2026-12-20)

Lead decision D9 (directive "Round A6"): NV30/NV40 desktop boards and the
nouveau61 IGPs (C51, C61, C67/C68, C73) keep the bound module and the
desktop's mode across Stand by, as upstream nouveau does, instead of the stop
path (module unbound, mode set again). This supersedes 32.4.

Primary sources: Linux v6.1.100
`drivers/gpu/drm/nouveau/nouveau_drm.c` (vendored:
`third_party/linux-nouveau-6.1.100`): `nouveau_do_suspend` :863 (display
suspended, `ttm_resource_manager_evict_all` of VRAM :885, kernel channels
idle, fences suspended, `nvif_client_suspend`), `nouveau_do_resume` :928
(object tree, fences, `nouveau_run_vbios_init` :944, display),
`nouveau_pmops_suspend` :960-980 (`pci_save_state`, `pci_disable_device`,
`pci_set_power_state(D3hot)` :976 with its answer ignored, `udelay(200)`),
`nouveau_pmops_resume` :982-1005 (`pci_set_power_state(D0)` :992,
`pci_restore_state`, `pci_enable_device`, `pci_set_master`),
`nouveau_pm_ops` :1315, `.driver.pm` :1333; `dispnv04/disp.c`
`nv04_display_fini` :57-97 (the CRTCs' framebuffers and cursors unpinned on
suspend), `nv04_display_init` :99-180 (re-pinned, CLUT reloaded,
`drm_helper_resume_force_mode` :170, cursor offset and position);
`nvkm/subdev/devinit/base.c:69-74` (`post` set on suspend: the resume
re-POSTs); `nvkm/subdev/instmem/base.c:160-205` (every instance object
saved on suspend, `nvkm_instobj_load` on resume); `nv17_fence.c:110-115`;
`drm/ttm/ttm_bo.c:696` (`ttm_bo_pin`: a pinned object leaves the LRU, so
`evict_all` keeps it in place); the PM core's order
(https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/?h=v6.1.100:
`drivers/base/power/main.c` `dpm_suspend`/`dpm_suspend_noirq`,
`drivers/pci/pci-driver.c` `pci_pm_suspend`, `pci_pm_resume_noirq`
-> `pci_pm_default_resume_early`, `pci_pm_resume`; `kernel/irq/pm.c`
`suspend_device_irqs`/`resume_device_irqs`; `drivers/pci/pci.c`
`pci_set_low_power_state` and `pci_power_up`: `-EIO` without a PM
capability). X.Org: xf86-video-nouveau 1.0.1 registers no `PMEvent`, so
xorg-server's `hw/xfree86/common/xf86PM.c` suspends with `LeaveVT` and
resumes with `EnterVT` (`nv_driver.c:328-367`: `NVEnterVT` `drmSetMaster`
and `xf86SetDesiredModes`, `NVLeaveVT` `drmDropMaster`). PCI Bus Power
Management Interface Specification 1.2, the D3hot state (memory and I/O
decode off; D3hot -> D0 is an internal reset unless No_Soft_Reset).
Windows 98 Resource Kit, chapter 27 "Troubleshooting Tools" (Automatic Skip
Driver: "Setting a graphics device power state", "Posting a video BIOS
after standby": Windows 98 also re-POSTs the adapter after Stand by) and
chapter 24 "Configuring Device Settings" (Power Management: Stand by).

**33.1 The cycle (production).** `display.c`'s kept path
(`power_suspend_kept`, unchanged) runs it inside fbdev's power transaction:

- Suspend. Under the presenter, the accelerator's `power(false)`
  (`nouveau61_platform.c` `ddx_power`): refused with `-EBUSY` while a
  render3d client is attached, a probe or bind runs, a flipped row is shown
  or a present view is pinned (display.c then takes the stop path, as
  before this round); otherwise the DDX is synced, its cursor hidden,
  `nouveau_ddx_leave` (LeaveVT) runs and fbdev's alias of the front is
  withdrawn (`fbdev_accel_scanout(gen, NULL)`, now accepted inside the
  power transaction). Then, outside the presenter, the display driver's
  `power(false)` (`adapter.c` -> `nv2d_nv61_power`) under the render3d
  service reservation (`w32_render3d_locked`, as the v3.3 provider's
  `native_suspend`): the layer device is held with exactly the DDX's kernel
  views (`linuxdrm_device_hold_views`; up to 100 retries of 1 ms while a
  layer operation runs), then `nv61_suspend`: the registered driver's own
  `dev_pm_ops.suspend` (`nouveau_pmops_suspend`) through the layer. Its
  `pci_set_power_state(D3hot)` asks the owner's proof
  (`nv61_io.power_ready`) after the PCI core's own preconditions (bus
  mastering off, state saved): the proof refuses unless the DDX is away, no
  client or present view exists and the device is held; it then suspends
  the device's interrupt dispatch (`linuxdrm_irq_suspend`; `-EBUSY` while a
  threaded handler is still queued) and revokes the PTEs of every io
  mapping (the VA stays reserved). A refused proof leaves nvkm suspended in
  D0: `nv61_suspend` runs `pm->resume` at once (the PM core's
  `dpm_resume` after a failed suspend) and answers `-EBUSY`.
- Resume. `nv2d_nv61_power(true)`: the io mappings are re-entered at the
  same VAs on the same pages (`pm_io_restore`; another VA is a fault), then
  `nv61_resume`: D0 through the proof, `pci_restore_state`, the dispatch
  resumed (`linuxdrm_irq_resume`, the PM core's `resume_device_irqs`), and
  `nouveau_pmops_resume` (devinit re-POST, instance memory reloaded,
  fences, VBIOS init tables, `nv04_display_init(resume)` with every CRTC's
  mode forced again); the hold is released. Then the accelerator's
  `power(true)`: `nouveau_ddx_enter` (EnterVT) with the stored layout and
  mode, the resident rows re-applied, the DDX's front checked to be the
  same object at the same place (same pixels, offset, pitch, height) and
  republished to fbdev.
- Content. VRAM has no power in S3. fbdev now invalidates its resident
  video cache at every power resume (`video_cache_epoch`, all families) and
  the desktop repaints after display.c's change; the cursor is set again.
- Failure. A failed `nv61_resume` (nouveau's resume has no unwind) leaves
  the module out of service for the boot: `nv61_resume`/`suspend`/`smoke`/
  `poll`/`cpu_reach`/`attribute_read`/`unbind` answer `-EIO`, the owner
  quarantines the layer device
  (`linuxdrm_quarantine_by_owner(dev, "power-resume")`), marks itself lost
  and keeps every claim and its backing, as after any loss of this owner.
  A failed suspend after the proof (a PCI fault) does the same
  (`"power-suspend"`). Since review r1 both paths first turn
  bus mastering off and set Interrupt Disable on the function (34.2).
- A function without a PCI PM capability (the port does not assume every
  board has one; no capability dump of a target board is recorded yet)
  sleeps in D0 as on Linux: `pci_set_power_state`
  answers `-ENODEV` (Linux `-EIO`), ignored by nouveau; `nv61_suspend` then
  asks `power_ready(D3hot)` itself (the PM core's `suspend_device_irqs`
  runs for every device) and `nv61_resume` asks `power_ready(D0)`.

**33.2 Glue changes (upstream unchanged).** `nouveau61/device.c`
`nv61_suspend`/`nv61_resume` (the PCI core's part, as `pci-driver.c`), the
system-sleep refusals of `nv61_smoke`, `nv61_poll`, `nv61_cpu_reach`,
`nv61_attribute_read`, `nv61_unbind` (`-EBUSY`, `-EIO` after a failed
resume), the `pm_*` statistics; `nouveau61/pci.c`
`pci_set_power_state` checks the PCI core's preconditions before the
proof and treats a failed PMCSR write after it as a PCI fault; the shared
layer gains `linuxdrm_device_hold_views` and the dispatch suspend
(`irq.c`). No upstream unit changed (`PATCHES.md` unchanged).

**33.3 Deviations from upstream (recorded).**

- *Dispatch suspended before D3hot.* Linux enters D3hot inside `.suspend`
  and suspends the device's IRQ in the later noirq phase; here the port's
  register gate faults on any BAR access in D3hot, so the proof suspends the
  dispatch first. nvkm's own suspend has already unarmed the GPU's
  interrupts (`nvkm/subdev/mc/base.c:181-185` `nvkm_mc_fini` -> `nvkm_mc_intr_unarm`), so nothing is lost.
- *DDX objects stay pinned.* The DDX's buffer objects carry persistent
  kernel views (`ddx/drm_linux.c` `map_file` pins before `vmap`), so
  `evict_all` does not move them and their contents do not survive S3
  (on Linux the X server's pixmaps are evicted and the front is unpinned
  by `nv04_display_fini` and evicted too). In exchange every kernel view
  keeps its VA and physical pages across the cycle, which fbdev's alias,
  the presenter and the resident rows rely on. Contents are regenerated
  (33.1). Movable views were rejected: the MMIO VA allocator keeps only 32
  released spans (`vmm_release_mmio`), so re-mapping every view per cycle
  could exhaust it.
- *Eviction is bounded by the owner's budget.* TTM's copies go to system
  pages under `NV61_RAM_BUDGET` (16 MiB); `nouveau_do_suspend` ignores
  `evict_all`'s answer, so an object that did not fit stays in VRAM and
  loses its contents, as on a Linux system out of memory.
- *AGP.* The 6.1 owner binds no AGP bridge (section 18.4, the port runs as
  Linux without agpgart): its GART is the NV04 MMU's PCI page table or the
  NV41/NV44 PCIE GART, all in instance memory, restored with it. Nothing of
  a chipset GATT needs restoring.
- *GL clients.* A render3d client refuses the kept path (`-EBUSY`, the
  stop path, the client's device lost), as the v3.3 provider's
  `native_suspend`. Linux keeps clients across sleep; here a client's
  access while the device is held would fault outside the layer (the shared
  `k_fault` path answers a held device with `SIGSEGV`), so the kept path
  is offered only without clients. Decision D11, accepted by the lead for
  the beta (34.4).

**33.4 Evidence (host).** `tests/host/nv30_port_test.c` (the real module
on the GPU model, which now has a PM capability at 0x60, no memory decode
in D3hot and an internal reset at D3hot -> D0): `test_power` on NV40,
NV34, NV46, the C61 IGP identity (`nv4c_chipset`, its VBIOS from the
platform shadow because `nvkm/subdev/bios/shadowrom.c:51` skips PROM on
chipsets 0x4c and later), PCX-NV36, HSI-NV43, NV49 and NV4A (Stand by with
the board's whole context lost: VRAM, instance memory, engine registers,
CRTC timing; an evicted client object comes back intact, the kernel fence
and the 3D engine work after resume; a refused proof resumes in D0; no PM
capability sleeps in D0; on an IGP the stolen framebuffer is system memory
kept in self-refresh during S3, and the model wipes it anyway, the worst
case); `test_power_fault` (the function stuck in D3hot: `-EIO`, out of
service, the owner's quarantine); `ddx_power_chip` through the whole
DDX (`nv30_ddx_client.c` `nouveau_ddx_model_power`: LeaveVT, Stand by,
EnterVT on the same pinned front, `PCRTC_START` and the CRTC's mode forced
again by nouveau, repaint and cursor; then a mode change to 800x600x16 and
a second cycle); seven `PM_MUTANTS` in `test_nv30_port.py`.
`nv2d_nv61_platform_test.c` `NV61_DDX_POWER` (`cycle`, `resume_fail`,
`restore_fail`, `moved`) with 15 `NV61_POWER_MUTANTS` in `test_nv2d.py`;
`display_test.c` (fbdev's power transaction, the epoch);
`linuxdrm_round3_test.c` (dispatch suspend); `nv61_pci_test.c`
(preconditions before the proof, a PMCSR write fault). Hardware: pending
(the T23 and the desktop twins have no NV30/NV40 board; an NV34/NV43/C61
machine is needed).

## 34. fx-gpunv review r1 fixes (2026-12-20)

The review of the round after the restart and of round A6
(`build/codex/evidence/gpunv-review-r1.md`) found one High, two Medium and
three Low items. Primary sources for this section: Linux v6.1.100
`include/uapi/linux/pci_regs.h` (`PCI_COMMAND_MASTER` 0x4,
`PCI_COMMAND_INTX_DISABLE` 0x400), `drivers/pci/pci.c` (`pci_intx`,
`pci_clear_master`), `drivers/gpu/drm/drm_vblank.c`
(`drm_wait_vblank_ioctl`), `nouveau_chan.c:407-418` and
`nouveau_drm.c:1183-1198` (vendored,
https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/?h=v6.1.100);
Linux v3.3 `nouveau_object.c:829-832` and `nouveau_mem.c:436-442`
(vendored); PCI Local Bus Specification 2.3, Command register bit 10
(Interrupt Disable); PCI Bus Power Management Interface Specification 1.2,
5.4.1 (configuration space stays accessible in D3hot).

**34.1 UMA ownership through the shared rule (High 1).** The IGP proof of
32.2 and of f7-family-nvidia-nv04-nv20.md ("UMA ownership") was nv2d's own
(`nv2d_uma_stolen`): the E820 conflict, a PCI BAR loop and the alias check,
but no memory-manager check and no registry claim, so the PC Card port's
allocator, whose window minimum is the start of the largest E820 gap
(`pcp_min_mem`, exactly an unlisted top-of-memory base), could place a
CardBus window over the IGP's memory. It is replaced by the one rule every
family uses (gpu-platform-complete.md section 29): `nv2d/adapter.c`
`uma_owned` keeps nouveau's size reading (host bridge 0:0.1 for
NV1A/NV1F, PFB `0x10020c` for C51/C61/C67/C68), derives the base as before
(`engine.c` `nv2d_uma_base`: the end of the highest RAM/ACPI/NVS entry
below 4 GiB, on a MiB, the interval ending at or below 4 GiB), then asks
`display_stolen_memory` (`linuxdrm/stolen_kernel.c`, exported to
NVIDIA.CKM through `ciuki/display_driver.h`). That answer applies the
E820 rule (`stolen_rule.h`), asks the PMM for every managed page
(`pmm_owned`), refuses a cacheable kernel alias (`cached_alias`) and an
assigned memory BAR inside (`pci_bar`), and claims the range in the
resource registry for the boot (`RES_MMIO "stolen-memory"`): a reload of
the same range reuses the claim, another range is `other_range_claimed`,
a live claim inside is `claimed`. The record keeps its form
(`[accel] driver=nv2d uma=owned|refused ... proof=`); `proof=` is now the
shared class (`top_of_memory`, `e820_reserved`, `reserved_to_top`) or
reason, or the derivation's own refusal (`uma_size_invalid`,
`uma_map_absent`, `uma_map_invalid`, `uma_top_unaligned`, `uma_above_4g`).
The earlier `uma_e820_conflict`, `uma_bar_conflict` and `uma_cached_alias`
reasons are gone. Linux reads only the size and relies on the firmware's
reservation; CiukiOS proves it, as for radeon's IGPs.

**34.2 Containment after a failed power transition (Medium 3).** A failed
resume, or a suspend that faults after the owner's proof, used to
quarantine the layer device and mark the owner lost while the function
kept bus mastering on and its interrupt line live (the dispatch stopped,
so a shared level-triggered line could stay asserted). Both owners now
contain the function first: one Command write clears Bus Master (bit 2,
Linux `pci_clear_master`) and sets Interrupt Disable (bit 10, as
`pci_intx(dev, 0)` writes it), under the bound-owner identity check, with
the value read back (`nv2d/mesa_pci.h` `nv2d_pci_contain`: `-EIO` when
bus mastering does not read back off, `-ENODEV` when the function is not
the bound owner). Configuration space answers in D3hot, so the write works
in whatever state the failure left. The 6.1 owner (`nouveau61_platform.c`
`pm_contain`, before `linuxdrm_quarantine_by_owner` on both paths) records
`[3d] nouveau61 power phase=suspend|resume result=%d lost=1 contain=%d
command=%04x`; the v3.3 owner (`mesa_platform.c` `pm_contain`, on
`native_suspend_serialized`'s and `native_resume_serialized`'s `-EIO`
paths) records `[3d] nouveau-v3.3 power lost contain=%d command=%04x`.
After an unverified disable the owner keeps counting the function as a
possible bus master. Linux leaves a failed device to the PM core; this is
CiukiOS's own containment requirement. A function older than PCI 2.3
hardwires bit 10 to 0; the read-back records it.

**34.3 Render clients are isolated at the API level only (Medium 2).** The
render minor of both ports (fx-drmrender for nouveau61, the v3.3 render
minor of f7-family-nvidia-nv04-nv20.md) lets a render file name only what
it owns: no present, mode set, scanout or master ioctl, no other file's
handle, a channel per file. The GPU is not isolated: NV04-NV2x channels
get a VRAM ctxdma over `[0, fb_available_size)` (v3.3
`nouveau_object.c:829-832`, `nouveau_mem.c:436-442`), and the NV30/NV40
6.1 port builds the same pre-Tesla ctxdma over `[0, ram_user)`
(`nouveau_chan.c:414-418`, `NV_DMA_V0_TARGET_VRAM`) on one shared GPU
address space (the NV04/NV41/NV44 MMU). A render client's push buffer can
therefore read and write the scanout and another client's buffers by
offset. Linux v6.1 behaves the same (`DRM_RENDER_ALLOW` on the pre-NV50
nouveau ioctls); CiukiOS adds no mitigation (it would need command-stream
validation of every method that names an offset, which neither Linux nor
the Windows 9x drivers of these boards do). Lead acceptance for the beta:
pending (review r1 report, decision needed).

**34.4 Recorded decisions (Low 6).**

- **D10 (lead, 2026-12-20, directive "Round A6").** Native publication of
  multi-head, rotated and non-origin scanouts moves to a common display
  directive after the ISO. `ciuki_nv_display_target` keeps publishing one
  front at origin (nouveau-ddx-port.md); this supersedes the "stays open"
  wording there and in f7-family-nvidia-nv04-nv20.md.
- **D11 (lead, 2026-12-20, directive "Review r1 fixes and integration
  merge").** For the beta, a GL (render3d) client open at Stand by loses
  its device, as Direct3D programs lose theirs on Windows: the cycle takes
  the stop path (33.3, "GL clients"), the client's context answers device
  lost and the program recreates it. A client-retaining cycle is not
  planned for the beta.

**34.5 Vblank answers (Low 4).** `-EBUSY` now means only the 3 s timeout
(v3.3 `DRM_WAIT_ON`, v6.1 `wait_event_interruptible_timeout` at the last
attempt), the answer the Gallium frontend (`sdk/gallium/frontend.c`
`vblank_wait`) and classic Mesa (`sdk/mesa/dri_platform.c`
`drmWaitVBlank`) take as "the interrupt does not deliver" and withdraw
swap control for. Transient conditions answer `-EAGAIN`, a failure of that
frame only: on the 6.1 port a layer device held for Stand by
(`linuxdrm_wait_vblank` checks `held` before every route, with the request
untouched); on the v3.3 port the device asleep, the borrowed client or
device not there yet, and a presenter still busy at the 3 s bound. The
restart between attempts is an internal value (`LINUXDRM_VBLANK_PENDING`,
`NV_MESA_VBLANK_PENDING`), so it can no longer be confused with a
transient `-EAGAIN`; at the last attempt it becomes the timeout.

**34.6 Host evidence.** `nv2d_test.c` (`nv2d_uma_base` and the shared rule
on nForce, nForce2 and C51 maps: each class, firmware types inside,
the derivation refusals); `nv2d_adapter_test.c` (the bind through
`display_stolen_memory`: 2048 PMM questions for 8 MiB, one claim, a PC Card
claim inside refused, the claim kept by stop and reused by a restart,
`uma_top_unaligned`, `uma_map_absent`, `e820_firmware`, `pmm_owned`,
`cached_alias`, `pci_bar`, an I/O and an unset BAR ignored, `claimed`,
`other_range_claimed`); `linuxdrm_kernel_test.c` built with
`drivers/pcmcia/kernel_platform.c` (a 512 MiB nForce2 map: `pcp_min_mem`
is the proved base, the range is free before the claim and busy up to its
end after it, a PC Card claim inside is refused, a reload reuses the
claim); `nv2d_nv61_platform_test.c` (`resume_fail`, `restore_fail` and
the new `suspend_fail`: bus mastering off, Interrupt Disable set, the
record, the owner lost and quarantined) with two `NV61_POWER_MUTANTS`
that drop `pm_contain`; `nvvieux_display_test.c --sleep-fault` (the v3.3
owner's refused D3hot: contained, lost); `linuxdrm_round3_test.c`,
`linuxdrm_kms_test.c`, `linuxdrm_adapter_test.c` (a held device answers
`-EAGAIN` at both attempts, nothing copied back, no clock advance);
`mesa_nouveau_kernel_test.c` (`-EAGAIN` while a drawable is not borrowed
and while suspended); `mesa_nouveau_wgl_kernel_test.c` (a presenter busy
through the 3 s bound: the swap presents, swap control stays offered and
the next swap waits). Hardware: pending (an nForce2 or C51 machine with a
CardBus bridge for 34.1; a board that fails its resume is not producible on
demand).
