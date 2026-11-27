# Savage family 3D: Savage3D, Savage/MX/IX, Savage4, ProSavage, Twister, ProSavage DDR

- **Written:** 2026-11-25 04:52 (fx-savagefam, contract before code).
- **Directive:** `docs/directives/fx-savagefam.md`; lane row "S3 Savage" of
  `build/codex/cxhwmatrix-report.md`; obligation row "S3 Savage" of
  `docs/design/mesa-drm-port.md` section L.3 (branch `wt/legacydrm`): "Chip coverage: M".
- **Rule (AGENTS.md, owner 2026-11-25):** the complete upstream driver stack
  (Mesa 7.11.2 classic `savage`, Linux 6.1.100 `drivers/gpu/drm/savage`, xf86-video-savage 2.3.9)
  runs every chip it supports; CiukiOS writes the platform glue only and lists every change to
  upstream code. The T23 SuperSavage behaviour stays unchanged.

## 1. Sources

Byte authority: the pinned local originals (hashes in `third_party/linux-savage-drm/SHA256SUMS`,
`third_party/xf86-video-savage-2.3.9/SHA256SUMS`, `third_party/mesa-7.11.2/UPSTREAM.json`; the
unmodified Linux files are also in `build/downloads/linux-savage-drm/`, same hashes). Online copies:
[Linux stable v6.1.100 savage](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/savage?h=v6.1.100),
[xf86-video-savage 2.3.9](https://www.x.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2),
[Mesa 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/), S3 *Savage4 Registers*
RE046-B (Savage4 family only; no public data book exists for Savage3D/MX/IX, see
`savage-3d-architecture.md` section Sources). Line numbers below are the pinned files'.

| Key | File | What it decides per chip |
| --- | --- | --- |
| L-BCI | Linux `savage_bci.c` 593-640 (`savage_driver_firstopen`), 757-799, 822-881 (`savage_do_init_bci`) | apertures, command DMA refusal on S3D, bitmap-descriptor tile format (`chipset <= S3_SAVAGE4` → TILE_16BPP/32BPP, else TILE_DEST), FIFO wait (`_s3d` reads STATUS_WORD0 0x48C00 mask 0x1ffff, `_s4` ALT_STATUS_WORD0 0x48C60 mask 0x1fffff), event wait (STATUS_WORD1 0x48C04), clip emitter |
| L-STATE | Linux `savage_state.c` 38-80, 130-200, 218-260, 469-506, 600-700 | S3D scissor (SCSTART/SCEND 0x35/0x36, 11-bit X and Y), S4 scissor (DRAWCTRL0/1), `savage_verify_state_s3d` (0x18..0x38, one texture unit, `TEXCTRL_TEXEN` bit 16), `_s4` (0x1e..0x39, two units), vertex size 8 (S3D, `SKIP_ALL_S3D` 0x3f) or 10 (S4, 0xff), the S3D 63-WAIT workaround |
| X-DRV | xf86-video-savage `savage_driver.c` 1577-1603 (DMA modes), 1667-1676 (DisableTile), 1919-1940 (COB), 3266-3300 (DRI admission list) | DRI on Savage3D, MX/IX, Savage4, ProSavage, Twister, ProSavage DDR and SuperSavage; **not Savage2000**; COB required for DRI; DMA default "Any": command DMA on the Savage4 family, vertex DMA on Savage3D/MX/IX ("does not support command DMA"), none on SuperSavage ("DMA is not supported") |
| X-DRI | xf86-video-savage `savage_dri.c` 1024-1066 (`SAVAGEDRISetupTiledSurfaceRegs`), 1098-1103 (cpp, zpp = cpp), 745-790 (`SAVAGEDRIKernelInit`), 649-653 ("Enable ShadowStatus by default for direct rendering" unless `Option "ShadowStatus"` forced it off) | tiled-surface register MM48C40 per chip: S3D/MX `(lDelta/4 >> 5) << 24 | bpp << 30 | offset`; others `tiles << 20 | bpp << 30 | offset >> 5` (SuperSavage `>> 6`) |
| X-ACC | xf86-video-savage `savage_accel.c` 248-262 | tiled aperture pitch: S3D/MX 0x2000; Savage4 family and SuperSavage 0x1000 at 16 bpp, 0x2000 at 32 bpp |
| X-MAP | xf86-video-savage `savage_driver.c` 2957-2975 | aperture: SuperSavage/Savage2000 PCI BAR2; every other chip framebuffer BAR + 0x02000000 (Savage3D/MX: BAR0, framebuffer and MMIO in it; Savage4 family: BAR1) |
| M-STATE | Mesa `savagestate.c` 1532-1640, `savage_3d_reg.h` 560-690 | S3D register file 0x18..0x38; DestCtrl (0x34) and ZBufOffset (0x33) "have the same position and layout on savage4 and savage3d"; S3D ZBufCtrl bit 5 zBufEn as S4 |
| M-TEX | Mesa `savagetex.c` 67-90, 296-300, 916-918, 1580-1720 | S3D: one unit, TexDescr width 3:0 / height 11:8 / format 18:16 (formats 0-7 only), TexCtrl texEn bit 16 and `mipmapDisable` bit 2 (no maximum level: all levels down to 1x1 are read); texture tiling `tileInfo_s3d_s4` for chipset <= Savage4, `tileInfo_pro` after; S3D 32 bpp vertically incomplete tiles use a 2048-byte stride |
| M-XMESA | Mesa `savage_xmesa.c` 417-420, 506-509, 529-542 | 1 texture unit on S3D, 2 on Savage4 and later; vertex DMA off without DMA buffers and always on SuperSavage; DXT3/5 only on Savage4 and later |

## 2. Per-class upstream behaviour and the CiukiOS mapping

Classes: **S3D** = Savage3D (8a20, 8a21) and Savage/MX/IX (8c10-8c13); **S4** = Savage4 (8a22),
ProSavage PM/KM133 (8a25, 8a26), Twister (8d01, 8d02), ProSavage DDR (8d03, 8d04);
**SS** = SuperSavage (8c22-8c2f, the T23 is 8c2e). Savage2000 (9102) is outside the X.Org DRI list.

| Item | S3D | S4 | SS (T23, unchanged) | CiukiOS |
| --- | --- | --- | --- | --- |
| Linux chipset | 1, 2 | 3, 4, 5, 6 | 7 | `savage_family_chipset()`; the Mesa screen gets it in `ciuki_drm_info.chipset` (SDK unchanged) |
| DRI admitted upstream | yes | yes | yes (with tiling forced on) | yes; Savage2000: 2D only, reported |
| 3D register set | S3D 0x18-0x38 | S4 0x1e-0x39 | S4 | verifier dispatches on chipset as upstream |
| Vertex | 8 dwords, skip ≤ 0x3f | 10 dwords, skip ≤ 0xff | 10 | upstream; CiukiOS vertex check uses the class layout |
| Scissor | SCSTART/SCEND | DRAWCTRL0/1 | DRAWCTRL0/1 | upstream emitter per class, CiukiOS clip memo per class |
| BD tile format (CLEAR/SWAP) | 16BPP/32BPP (2/3) | Savage4: 2/3; ProSavage/Twister/DDR: DEST (1) | DEST (1) | Linux rule `chipset <= S3_SAVAGE4` |
| Status / FIFO | 0x48C00, mask 0xffff (X.Org) | 0x48C60 | 0x48C60 | existing 2D owner (unchanged) |
| Event tag | 0x48C04 (Linux STATUS_WORD1) | 0x48C64 (RE046-B p. 231: same as 0x48C04; T23 evidence) | 0x48C64 | **new** per class: S3D reads 0x48C04 (RE046 does not cover S3D; Linux reads 0x48C04 on every chip) |
| COB | required (X.Org) | default on | default on | existing (fx-savagecob); admission requires it on every class (X.Org: "Direct Rendering requires the COB") |
| Tiled surface MM48C40 | stride field | `>> 5` | `>> 6` | per class (X-DRI) for CPU transfers |
| Aperture | BAR0 + 32 MiB, pitch 0x2000 | BAR1 + 32 MiB, pitch 0x1000/0x2000 | BAR2, 0x1000/0x2000 | per class (X-MAP, X-ACC) |
| MM48C24 (BCI power) | never written upstream | never written upstream | vendor value 1F17 (fx-savage3d, T23 evidence) | per class: only SS writes it |
| Shadow status page | upstream DRI default on (X-DRI 649-653), off with `Option "ShadowStatus" "off"` | same | `display3d.cfg shadow` (fx-q3cpu round 6, T23 evidence) | S3D/S4: upstream's `ShadowStatus "off"` configuration, i.e. Linux's register waits (`savage_bci_wait_fifo_s3d`/`_s4`, `savage_bci_wait_event_reg`), the path `savage_do_init_bci` selects without a status map; the 2D owner refuses the page by chip and the 3D owner makes no attempt there (no marker I/O, no DMA page). Decision D6 |
| Command transport | faked DMA (PIO); upstream default vertex DMA | faked DMA (PIO); upstream default **command DMA** | faked DMA, as upstream | all classes: Linux faked DMA through the owner's bounded PIO = X.Org `DmaMode "None"` (an upstream mode, class S). Command and vertex DMA: section 5 |
| Texture heaps | card + AGP | card + AGP | card + AGP | unchanged (fx-agpport) on every class |
| Depth | zpp = cpp (16/16, 32/24+8) | same | CiukiOS SS also admits 32/16 and 16 bpp (qualified on the T23) | non-SS: upstream zpp = cpp only |

## 3. Admission

- **SS:** unchanged. The boot worker's native minimum qualification (`savage3d_probe`, durable
  marker, functional cache) admits the T23; nothing in its sequence, budgets or logs changes.
- **S3D and S4:** admitted the way X.Org admits DRI (`SavageScreenInit`): the chip is in the DRI list,
  acceleration is on (the 2D owner is active, not quarantined, CPU-safe), the COB exists
  (`cob_entries`), and the mode leaves a heap for front, back, depth and a texture pool
  (`SavageCheckAvailableRamFor3D`, here the same `available_heap` inventory the SS path uses). There is
  no native raster probe: `savage3d.c`'s native encoder and probe use SuperSavage registers and
  stay SuperSavage-only (`qualified()`), so Direct3D's native backend stays software on S3D/S4
  until a qualified source exists; OpenGL (Mesa) and Direct3D through WineD3D-on-Mesa use the
  upstream stack. The admission is logged `[3d] admission source=upstream_dri family=<class>
  chip=<id> ...`.
- **Session attempt marker (new, bounded failure).** A hard machine hang in a Mesa session on a
  chip CiukiOS has never run cannot be contained at run time. The first Mesa client OPEN of a
  boot on an S3D/S4 chip writes the durable attempt marker of its PCI identity
  (`display_attempt_session`, key `3d-savagefam`, the same store as the T23 probe marker); a clean
  close clears it. Round 2 (section 9): the first unfinished session gives one software boot,
  then a retry; a second holds 3D until the existing explicit device retry. A refused OPEN logs
  `[3d] family session=previous_attempt fallback=software`. The desktop's own animation client
  (`CIUKI_DRM_DESKTOP_TOKEN`) is not admitted on S3D/S4: window animations stay CPU-drawn on
  chips without hardware evidence (decision D2 below).
- Engine faults keep the existing runtime containment on every class: bounded waits, hang
  classification, `SavageGEReset` (the DDX's own reset), quarantine and the software fallback.

## 4. Verifier changes (Linux module, platform glue)

- `mesa_drm.c config_valid`: chipset 1-7 (Savage2000 refused).
- Bitmap descriptors from Linux `savage_do_init_bci`'s rule (was the SS value for every chip).
- Clip emitter per class (`savage_emit_clip_rect_s3d` / `_s4`), with the CiukiOS scissor memo and the
  per-buffer cache invalidation for both state layouts.
- CiukiOS checks (fx-q3cpu round 4: target, texture footprint, palette, vertex, clip) for the S3D
  state: a new `CIUKI_DRM_PORT` hook after `savage_verify_state_s3d` in `savage_dispatch_state`
  (vendored file change, listed in `third_party/linux-savage-drm/PATCHES.md`). The mirror covers
  0x18..0x39 for both sets. S3D footprint: one unit, formats 0 (DXT1) and 3-6 (paletted formats
  1, 2, 7 are never chosen by Mesa and refused), levels 0..max(log2 w, log2 h) when `mipmapDisable`
  is clear (the S3D has no maximum level), the 2048-byte stride of vertically incomplete 32 bpp tiles.
- Vertex check: S3D layout (no U1/V1).

## 5. Command DMA (Savage4 family) and vertex DMA (Savage3D/MX/IX): not activated in this lane round

Upstream's defaults move command words through bus-mastered system memory: Savage4-family
command DMA (`savage_dma_flush`: `SET_REGISTER DMABUFADDR` + `BCI_CMD_DMA`, pages aged by events)
and S3D vertex DMA buffers (`savage_dispatch_dma_prim`). Both need: a physically contiguous,
pinned DMA region (PCI consistent, 1 MiB `SAVAGE_CMDDMA_SIZE`) or AGP buffers; bus mastering;
the owner's kick validation (only the kernel's own region, kicks only between the owner's fences);
page aging on the owner's physical event namespace (logical tags never enter it); the ring sharing
model of `mesa-drm-port.md` L.8.1; and a real board, since QEMU has no Savage model. The faked-DMA
PIO path is the upstream `DmaMode "None"` mode, so every class runs the complete verifier and
dispatch code today. Decision D1 (lead): implement command DMA for S4 as the next round (with the
transport, kick validation and page aging in the PIO owner, off by default behind
`display3d.cfg savage_dma=command` until a board log passes), or record `DmaMode "None"` as the
beta mode for S3D/S4.

## 6. Evidence each piece needs

| Piece | Host | QEMU | Real board / tester log |
| --- | --- | --- | --- |
| Family descriptor (chipset, BD, tiled surface, aperture, event register) | `savage_family_test.c` against independent goldens from the upstream formulas | none (no Savage model) | `[3d] admission source=upstream_dri` line with BARs |
| Verifier S3D/S4 | Mesa 7.11.2 replays per chipset through the pinned verifier (`mesa_savage_test.c family_frames`); S3D refusals | none | first frame per class |
| Owner transport per class | owner model with the S3D status/event registers | none | `[3d] mesa open` / `mesa totals` lines |
| Admission and marker | owner tests (`savage3d_owner_test.c` variants 88 Savage4, 89 Savage3D) | none | tester log of one boot with a GL title per class |
| Command/vertex DMA | (D1) | none | required before enabling |

## 7. Implementation (fx-savagefam round 1, 2026-11-25)

| Piece | Files | Upstream rule |
| --- | --- | --- |
| Per-class rules | `src/kernel/drivers/video/s3savage/savage_family.h` (new, header-only: chipset, DRI list, register set, BD tile, tiled surface, aperture/pitch, event register, framebuffer BAR, DMA defaults, MM48C24) | section 1 table |
| Verifier | `mesa_drm.c` (chipset 1-7, BD per `savage_do_init_bci`, clip emitter per class, S3D mirror/texture footprint/vertex layout, scissor cache per layout); `third_party/linux-savage-drm/savage_state.c` (one hook, `PATCHES.md` item 6) | L-BCI, L-STATE, M-TEX |
| PIO owner | `owner.c` (event register per class, 8-dword S3D framing, DRM transport and give-back for every DRI chip; the native encoder stays SuperSavage-only); `savage2d.h` (`savage2d_drm_validate_chip`) | L-BCI 152-169, L-STATE 469-506 |
| Mesa helpers | `savage3d.c` (`mesa_qualified`, `drm_qualified`, per-class MM48C40 and aperture pitch for CPU transfers, per-class present descriptor, ring presentation off the SuperSavage, MM48C24 untouched off the SuperSavage, `savage3d_family_heap`) | X-DRI, X-ACC, X-DRV 3122-3152 |
| Admission | `savage3d_owner.c` (`family_admission` in the boot worker, `mode_heap`, layout key alias per class, OPEN rules, session attempt `3d-savagefam`, owed END); `savage3d.h` (`upstream`) | X-DRV 3266-3300, section 3 |
| DRM framework | `render3d.h` (optional `drm_qualified`), `drm.c` (`drm_backend_qualified`): NULL keeps every other family's behaviour | — |
| Round 1 completion (2026-11-25 09:00) | `savage3d_owner.c savage_shadow_client`: no shadow attempt off the SuperSavage (logged once `[3d] shadow screen on=0 reason=chip family=<class>`); `savage3d_owner_test.c` variant 89 (Savage3D admission, BAR0 framebuffer, BAR0 + 32 MiB aperture, the 16 MiB heap bound, OPEN chipset 1 RGB565/D16) and variant 88 tightened (no shadow I/O) | X-DRV 2957-2975, X-DRI 1024-1066 and 649-653 |

Every 3D owner, this one included, runs only with the boot option `3d=probe` or the self-test
boot (`token()`); a Savage3D/Savage4-family tester boots with the option to get hardware GL.

## 8. Decisions for the lead

- **D1 (section 5): command DMA on the Savage4 family / vertex DMA on the Savage3D series.** Recommended:
  `DmaMode "None"` (faked DMA, this round) for the beta, command DMA as the next round behind a
  `display3d.cfg` switch, default off until a Savage4 board log passes.
- **D2: the desktop's own animation client** (`CIUKI_DRM_DESKTOP_TOKEN`) is refused on S3D/S4 (window
  animations stay CPU-drawn there). Alternative: admit it under the same session marker.
- **D3: the session marker's fallback** clears the marker after one software boot (the next boot
  retries hardware). Alternative, as the AGP attempt: write a persistent `display3d.cfg` key that
  only `ciuki-update display3d` re-enables.
- **D4: Direct3D on S3D/S4** goes through WineD3D on the upstream Mesa stack only; the native
  Direct3D encoder (`savage3d.c` native backend, `direct3d-savage-qualification.md`) stays the
  SuperSavage's (its probe and registers are SuperSavage-specific).
- **D6: shadow status on S3D/S4.** Upstream DRI turns ShadowStatus on by default on every chip (X-DRI
  649-653); CiukiOS's shadow page is qualified on the SuperSavage only (owner.c `shadow_refusal`), so
  S3D/S4 run upstream's `ShadowStatus "off"` configuration (Linux register waits). Recommended: keep
  it for the beta. For DRI the DDX uses one consistent system-memory page (`savage_dri.c` 656-680),
  the same kind as the CiukiOS page, but the owner's shadow programming (MM48C0C/MM48C10 and the
  bus-master checks) and its qualification were measured on the SuperSavage only: enabling it on
  S3D/S4 needs the owner's shadow qualification per class and a board log.
- **D5: the obligation row** "S3 Savage" of `mesa-drm-port.md` L.3 (branch `wt/legacydrm`) becomes, at
  merge: chip coverage **C (fx-savagefam r1)** for Savage3D/MX/IX and the Savage4 family (S3D paths
  `savage_verify_state_s3d`, `savage_emit_clip_rect_s3d` and the S3D vertex reachable);
  `savage_bci_wait_fifo_s3d`: **S** (the owner's PIO credit on MM48C00); command DMA
  (`savage_dma_flush`, init 758-799) and vertex DMA: **S/M** (upstream `DmaMode "None"` today; D1).

## 9. Round 2: durable session ASD (2026-11-25)

D3 supersedes section 3's unlimited retry. Reuse `attempt.c`'s ASD parser,
fixed-width record, phases and two-failure limit for the `3d-savagefam` PCI key.
The first unfinished session counts once, is rearmed durably (counted before
truncation, armed afterwards), and denies 3D for that boot. The next boot may
retry; a second unfinished session holds its marker until explicit user retry.
A successful session close activates the history; the next clean boot clears it.
No 2D activation may clear this separate session history. Session panics are not
exempted by the 2D marker-worker test: the application's stack can be executing
GPU work. Missing boot history or storage errors fail closed.

Declare the family marker as a preserved 3D attempt in the Savage registration.
The existing device-keyed Display properties / CIUKI-ACCEL RETRY clears both
its marker and its ASD companion before consuming the request. The existing
`attempt_retained` reason and translated explanation describe the hold; keep
2D readiness truthful and enable the same retry control for the 3D hold.
No public ABI, new syscall, upstream driver or register programming changes.

Sources checked before implementation: Microsoft Windows 98 Resource Kit,
chapter 27, “Using Automatic Skip Driver Agent”, local read-only
`/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc27_2.htm` lines 871-886
(two failures, per-device disable, explicit re-enable), and the existing
fx-glacc state machine in `attempt.c`. Online primary-source check:
[X.Org Savage manual](https://www.x.org/archive/X11R7.5/doc/man/man4/savage.4.html)
confirms the family and existing DRI/COB/DMA choices;
[Mesa 7.11.2 archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/)
is reachable. The directive's Linux stable v6.1.100 Savage tree and exact X.Org
2.3.9 archive were attempted online but unavailable; their pinned inputs and
hashes remain those of round 1. Round 2 changes platform persistence only.

## 10. Round 3: upstream defaults and desktop admission (2026-11-25)

The owner's Round 3 correction supersedes D2 and D6 and their earlier
implementation/evidence rows above. Every admitted DRI class accepts the desktop
animation token under the same durable two-failure session policy as other Mesa
clients. The compositor keeps SuperSavage's 32/16 preference and negotiates
32/24 on owners requiring upstream zpp = cpp, for QUERY and OPEN alike.

Every DRI class attempts the upstream default system-memory shadow status page
unless explicitly disabled or a real platform/functional failure refuses it.
Keep the existing bus-master checks, bounded event/latency proof, durable shadow
attempt and register-wait fallback. The proof emits a fresh, nonzero WAIT/event
on every class with a requested page; it must never accept the initial zero
word as completion. SuperSavage retains its existing event sequence.
The optional framebuffer status area remains
outside this correction. No tester-log prerequisite remains for these two paths.

Source comparison before implementation: pinned X.Org 2.3.9
`savage_dri.c` 649-686 enables ShadowStatus by default without a chip-class gate;
`savage_accel.c` 126-195 programs both S3D/MX and S4-family pages with their own
threshold encodings. Pinned Linux 6.1.100 `savage_bci.c` 859-880 selects shadow
waits whenever the status map exists, with a per-class status mask. Online
[upstream Linux mirror](https://kernel.googlesource.com/pub/scm/linux/kernel/git/gregkh/driver-core/+/7cfde0af731c14664e3882c7ba77ace1059f2c5e/drivers/gpu/drm/savage/savage_bci.c)
confirms that dispatch; the exact stable tree and X.Org archive links in section
1 were attempted but unavailable to the web tool. The official Mesa archive
index in section 1 was reachable. Local pinned originals remain byte authority.

## fx-gpugates: evidence is diagnostic

Historical board/profile/precision waits in this record do not gate implemented
features. The existing Savage owner already admits by live command completion,
ownership, idle/restoration and guard checks, with bounded hangs quarantined.
Precision comparisons remain diagnostic in production; strict flags are host
fixture controls. The wider DRM family admission remains distinct from the
SuperSavage native encoder's implementation limits. No port is extended here.
See [the audit and primary sources](../validation/fx-gpugates.md); the ledger
now states the same functional-admission rule independently of field status.
