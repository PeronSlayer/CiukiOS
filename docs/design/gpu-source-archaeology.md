# Historical GPU source audit (fx-gpuarch)

Research clock: `date -Is` → `2026-11-25T01:30:47+01:00`.
Source state: `wt/gpuarch`, `1287ab9660d600ba31088b57afac07b4b7e701f6`.
This is a research record under `docs/directives/fx-gpuarch.md`, including its
common context and lead decisions. It authorizes no rendering implementation,
new register programming, vendor import, or change to hardware admission.

## Result and meaning of completeness

**No newly viable complete Mesa client + Linux DRM pair was established for
the six requested research families.** ViRGE and Trident have historical
kernel branches as well as Mesa directories; their existence must no longer
be described as an absence of any historical DRM. Both stacks were unfinished.
NV03 has a substantive Utah-GLX lead, but that is a different platform model.
The other missing clients cannot be supplied by a framebuffer or DDX driver.

| Exact target | Conclusion under the complete-upstream-pair rule | What prevents admission |
| --- | --- | --- |
| ViRGE 325/VX/DX/GX/GX2/MX/MX+ | **Only partial**: Mesa 6.5.3 `s3v` + historical DRM/DDX branch; Utah-GLX alternative | Unfinished GL/state support, unsafe/unbounded legacy transport assumptions, documented 2D/3D lockups; immutable DRM/DDX recovery still needed |
| Trio3D / Trio3D/2X | **None established for these exact chips** | The ViRGE historical support statement is not exact-ID/engine proof for either Trio3D generation |
| Riva 128 / 128ZX (NV03) | **Only partial toward the required method**: Utah-GLX rendering source candidate, no established matched DRI/DRM pair | Recover and inspect exact NV03 source; Utah-GLX has a different Mesa/server/transport ABI and no qualifying Linux DRM module |
| Intel i740 | **None established** | DRI explicitly excludes it; the released i740 X driver and Linux fbdev are display/2D sources |
| SiS 315/E/H/PRO, 330/Xabre and related 315-generation IGPs | **Only partial infrastructure**, no complete rendering pair | Preliminary DDX glue and an allocator do not supply `sis315_dri.so`; SiS 300 is a different renderer |
| Trident Blade/CyberBlade | **Only partial**, specifically a CyberBladeXP experiment | Texture initialization/state is disabled/missing; unfinished DRM/DDX branch; no evidence of complete coverage for Blade3D, i1/Ai1 and XP as a group |
| ATI 3D Rage / Rage II/II+/IIc / Rage LT (pre-Pro) | **None established for these engines** | Existing Mach64 renderer requires the Pro triangle setup engine; old Rage is not the Pro command interface |

“None established” is a bounded source-search result, not a mathematical claim
that no code exists anywhere, and not a claim that a new implementation is
physically impossible. “Only partial” is not a beta hardware-3D pass. Software
fallback is still necessary but does not satisfy the renewed beta requirement.
Mach64 GX/CX/VT without a 3D engine remain the lead's separate 2D-only exception;
do not place the actual early Rage 3D engines in that exception.

## Primary source ledger and reproducibility

Archive hashes below were computed from the lead's read-only cache at
`/home/peronslayer/Desktop/CiukiOS/build/downloads/f7-sources/`. No archive or
driver was added to this worktree. A URL or branch listing is marked separately
from a byte-inspected artifact; it is not a substitute for a SHA-256 manifest.

| ID | Exact input / upstream reference | Pin, licence and inspection boundary |
| --- | --- | --- |
| M6 | [MesaLib-6.5.3.tar.gz](https://archive.mesa3d.org/older-versions/6.x/MesaLib-6.5.3.tar.gz) | SHA-256 `4818e4bad10155dcf0507c5290aec38e21aa029a260fd272754baddf23a06caf`. Inspected `src/mesa/drivers/dri/{s3v,trident}` and `docs/license.html`. Core MIT; driver notices separately below. Computed MD5 `39f33ea64e34e2d5b20640b008b57649` matches the [official release notes](https://docs.mesa3d.org/relnotes/6.5.3.html). |
| M7 | [MesaLib-7.11.2.tar.bz2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2) | SHA-256 `57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357`. Archive inventory and existing local Mach64/nouveau sources checked. This is the current classic core, not a compatible loader for arbitrary M6 drivers. |
| M5 | [MesaLib-5.0.2.tar.gz](https://archive.mesa3d.org/older-versions/5.x/MesaLib-5.0.2.tar.gz), [official 5.x index](https://archive.mesa3d.org/older-versions/5.x/) | Exact historical release candidate, **not downloaded or hashed here**. The [DRI branch record](https://dri.freedesktop.org/wiki/CvsBranches/) describes the Mesa 5-era trunk and sleeping ViRGE work requiring DRM/DRI-interface/newmesa changes; it does not establish a finished Mesa 5 pair. Do not assign M6 features or licence audit results to this uninspected archive. |
| S3 | [DRI ViRGE status](https://dri.freedesktop.org/wiki/S3Virge/), [DRI CVS branch record](https://dri.freedesktop.org/wiki/CvsBranches/), [preserved upstream refs](https://chromium.googlesource.com/chromiumos/third_party/libdrm/+refs) | Exact historical name `s3virge-0-0-1-branch` (DRI wiki shortens it to `s3virge-0-0-1`). DRM/DDX existence established; immutable branch-tip commit, complete source and file licences **not recovered here**. Direct freedesktop and mirror branch requests failed. |
| TR | [drm.git Trident branch preserved by Chromium](https://chromium.googlesource.com/chromiumos/third_party/libdrm/+/refs/heads/upstream/trident-0-0-2-branch), [kernel source](https://chromium.googlesource.com/chromiumos/third_party/libdrm/+/refs/heads/upstream/trident-0-0-2-branch/linux/trident_drv.c) | Commit `774076fdf65587255ff17e9fcd53b842775eadbf`, tree `6615fb8037073c5716a7d52b66b42a67ad1da3bc`; inspected file blob `df77495c6697af606da8f71bbe9bba46ededb163`, permissive MIT-style notice. Chromium preserves upstream source; it is not an independent statement of driver quality. No archive SHA-256 claimed. |
| UT | [Utah-GLX source release directory](https://sourceforge.net/projects/utah-glx/files/Utah-GLX/levent-20030220/), [older releases](https://sourceforge.net/projects/utah-glx/files/OldFiles/), [project CVS recovery](https://sourceforge.net/p/utah-glx/code/) | Exact source artifacts: `utah-glx-src-levent-20030220.tar.gz`, `utah-glx-nvworks-src.tar.gz` in the [nv-works directory](https://sourceforge.net/projects/utah-glx/files/Utah-GLX/snapshot%20of%20nv-works/); CVS modules `glx` (XFree3), `glx-xf4` (XFree4). Listings inspected, payloads **not acquired or hashed**. The [project metadata](https://sourceforge.net/projects/utah-glx/) declares MIT; per-file/vendor notices still require payload inspection. |
| U32 | [MesaLib-3.2.tar.gz](https://archive.mesa3d.org/older-versions/3.x/MesaLib-3.2.tar.gz) | Exact Mesa dependency named by Utah upstream; official index checked, bytes/hash unverified here. Core licence must be checked in the chosen payload; no inference from Mesa 7's licence. |
| SIS | [xf86-video-sis-0.12.0.tar.bz2](https://www.x.org/releases/individual/driver/xf86-video-sis-0.12.0.tar.bz2) | SHA-256 `119d3f17d53c862ec4bf891ed696a6f1d32cdf8bd11d944a9f0ad24625333a5b`. Inspected `src/sis_dri.c`, `src/sis_dri.h`, `COPYING`: permissive Thomas Winischhofer/Alan Hourihane notices, including BSD-style and no-publicity terms. This is DDX infrastructure, not a GL client release. |
| TDX | [xf86-video-trident-1.4.0.tar.xz](https://www.x.org/releases/individual/driver/xf86-video-trident-1.4.0.tar.xz) | SHA-256 `7f76219ca7d7dc6061aa3c2aa59bc2a63895b8e6217e413ce315949f57b0189b`. Archive inventory checked for historical DRI material; contemporary DDX is not proof of the old DRI branch or 3D completeness. |
| M64 | [drm.git/libdrm-2.4.14](https://gitlab.freedesktop.org/mesa/libdrm/-/tree/libdrm-2.4.14/shared-core), [DRI Mach64 status](https://dri.freedesktop.org/wiki/ATIMach64/) | Existing manifest `third_party/linux-dri1-drm/mach64/UPSTREAM.json`: `ac71f0849928f4b2fbb69c01304ac6f9df8916a1`, `shared-core/mach64_*`, `linux-core/mach64_drv.c`; permissive file notices. An existing Pro-class pair, **not** an early Rage candidate. Local manifest reviewed; no new remote payload verification claimed. |

M6's distribution licence explicitly separates driver licences from the MIT
core. Trident's driver files carry Alan Hourihane's permission to use, modify,
distribute and sell with attribution and no publicity without permission.
Several inspected `s3v` files have only Max Lingua author comments; do not
invent an SPDX licence for them. Preserve the distribution notice and recover
the original branch notices before any proposed import. The uninspected S3
kernel/DDX files cannot inherit Trident's licence by analogy.

## ViRGE and Trio3D

The DRI project's [status record](https://dri.freedesktop.org/wiki/S3Virge/)
identifies an unfinished XFree86 4.2/Mesa 4 driver, later adjusted to compile
with Mesa 6. It documents accelerated primitives, depth, blending and textures,
but missing fog/lighting/clipping work and intermittent 2D/3D locking failures.
The claim about supported ViRGE chips is an intention, not board qualification.

M6 confirms actual implementation, not merely a directory name:

- `s3v_screen.c:20–45` checks `S3VDRIRec` size and calls `drmMapBufs`.
- `s3v_common.h:5–7` requires constants to match kernel `s3v_drm.h`.
- `s3v_macros.h:117–139` requests DRM DMA buffers and retries until granted,
  without a bounded exit. `SEND_DMA` also uses `drmDMA`.
- `s3v_context.c:92–94` has unresolved texture limits; `s3v_state.c:54–70`
  and `:849–868` show incomplete alpha/blend/depth/state hooks;
  `s3v_tex.c:56,110` has unresolved wrapping/filter behavior.
- `s3v_dd.c:79–82` adds no driver extensions. Mesa 6.5.3's overall GL 2.1
  capability is **not** this hardware driver's supported GL version or proof of
  conformance. Its evidence establishes a partial fixed-function GL-era path.
- `s3v_xmesa.c:350–356` uses the old `__driCreateScreen`/`__driUtilCreateScreen`
  interface, not the current Ciuki adapter interface.

The paired kernel and DDX work is on the named old DRI branch, not Linux
6.1.100. An old branch's module must be recovered together with its ioctl
headers, libdrm expectations, DDX SAREA layout and matching client revision.
Selecting the latest M6 client and the branch tip does not establish ABI
compatibility automatically.

Utah's [hardware list](https://utah-glx.sourceforge.net/) also identifies an
XFree3 ViRGE backend. Its GL coverage, exact PCI cases and notices need source
inspection; the later XFree4 source archive is not proof that the XFree3
ViRGE backend was migrated. Neither source establishes Trio3D `5333:8904`
or Trio3D/2X `5333:8a13`. These are explicit research gaps, even though the
present DDX matches both.

Conditional recovery plan: pin the complete DRI CVS snapshot and corresponding
Mesa revision; preserve all notices; reproduce its build before adapting it;
audit ownership, DMA buffers, validation, waits and 2D handback; resolve actual
GL fallbacks and exact chip variants. Finishing missing hardware renderer/state
logic is outside platform glue and requires a separate owner/lead decision.

## Riva 128 / NV03

[DRI's NVIDIA history](https://dri.freedesktop.org/wiki/NVIDIA/) distinguishes
the vendor-provided `nv` 2D driver, early experimental DRM work, and a still
needed Utah-to-DRI rendering port. A DRM experiment alone is not a complete
NV03 pair. [Ian Romanick's developer record](https://web.cecs.pdx.edu/~idr/graphics/cards_i_have.html)
specifically identifies Riva 128 as NV3 and discusses the uncompleted DRI port.

Utah UT is the strongest historical rendering lead. It provides a Mesa 3.x
driver/server framework and reports working NVIDIA acceleration; this is not
an exact source-level guarantee for every chip behind the Riva/TNT/GeForce
label. Inspect the `nv`/Riva backend in both CVS modules, or the fixed nv-works
source archive, for NV03/128ZX branches, supported visuals, texture formats and
fallbacks. No per-NV03 GL version or conformance result was established here.

The [Utah architecture description](https://utah-glx.sourceforge.net/docs/overview.txt)
uses old Mesa `ctx->Driver` and `GLXProcs`, X server context/drawable services and
hardware access. It also describes an optional direct mode, whereas the later
[FAQ](https://utah-glx.sourceforge.net/faq.html) describes indirect-only service.
Those historical pages are not an exact snapshot ABI specification. Inspect
the selected release instead of assuming either mode is supported there.
In either case no matched Linux DRM rendering module was established.

The existing M7 client does not fix this: its `nouveau_screen.c:113–124` selects
`nv04_driver`, `nv10_driver`, `nv20_driver`. The `0x00` family case does not
mean NV03. Linux v3.3 `nouveau_state.c:1036–1077` recognizes NV04/05 using a
specific boot-register signature and rejects unrecognized chips. Even a
register named `NV03_PMC_BOOT_0` is not NV03 engine support.
M6 already contains a `nouveau` directory too: its `nouveau_context.c:217–224`
has an `NV_03` case with `nv03TriInitFunctions` commented out, whereas the
NV04/05 initializer is called. Its `nouveau_card_list.h:2–4` has NV03-labelled
entries with zero triangle-class values. Those placeholders are additional
evidence of an unfinished path, not a hidden complete NV03 renderer.

A Utah port would need either its old core and GLX service model isolated from
M7, or a substantial renderer migration to the shared core; a copied, bounded
kernel hardware-access boundary; exact NV03 owner/display handoff and
protection from hostile submissions. This is an alternative-method proposal,
not a complete upstream DRM port or permission to write a new one. Preserve
`R3D_NOT_IMPLEMENTED` until a separate directive and qualification exist.

## Intel i740

[DRI's Intel support record](https://dri.freedesktop.org/wiki/Intel/) explicitly
lists i740 as unsupported. The [Red Hat/Precision Insight release announcement](https://www.redhat.com/en/about/press-releases/press-i740)
does establish a vendor-authorized open XFree86 driver release; its discussion
of future DRI work is not a release of an i740 GL implementation.
[X.Org's i740 project](https://www.x.org/i740/) identifies an MIT display driver.
The exact later DDX input remains `xf86-video-i740-1.3.6.tar.bz2` in the
[official release index](https://www.x.org/releases/individual/driver/).

Neither a Mesa `i740` renderer nor a Linux i740 DRM was found in the inspected
inventories. Utah's published Intel target is i810, not i740. Similar chip
ancestry, the `i740fb` framebuffer driver, AGP support and XFree86's
“accelerated” [display-driver status](https://www.xfree86.org/4.3.0/Status17.html)
cannot establish hardware OpenGL. There is no GL implementation/version to
assign to the MIT DDX. A new command/state/texture renderer and kernel
submission service would be substantive new driver work, forbidden by the
current method. Record an exception or obtain a genuinely released pair;
do not relabel the i810 adapter.

## SiS 315 / 330

The [DRI SiS status](https://dri.freedesktop.org/wiki/SiS/) excludes 315/Xabre;
the DDX author's [X.Org documentation](https://xorg.freedesktop.org/archive/X11R7.5/doc/SiS.html)
restricts its meaningful DRI option to the 300 series. These are rendering
support statements, separate from the DDX's extensive display-chip list.

SIS `src/sis_dri.c:1–7,103,164–170` contains preliminary 315/330 support and
names the client `sis315`. It supplies old DRI screen mappings/SAREA/AGP
infrastructure, including the framebuffer command queue (`:198–203`), not a
Mesa implementation. The libc/X server/DRI1 ABI and DRM allocation services
must agree, but agreement cannot create the missing GL texture/state code.
The existing `sis` allocator and modern `sisfb` may serve newer PCI IDs without
providing a renderer for those chips. No separate open vendor `sis315` client
archive with a verified licence, ABI and matching DRM was located.

Utah's SiS 6326/300-era work, SiS 300's M7 renderer, DirectFB 2D code and XGI
branding are not substitutions for a 315 pair. No GL version is established
for this missing client. Preserve the current software-only 315 descriptor.
A future proposal must first produce the exact complete client and matching
module, or explicitly request an alternative development method. A DDX port
may proceed independently under its own directive.

## Trident Blade / CyberBlade

[DRI's Trident status](https://dri.freedesktop.org/wiki/Trident/) identifies the
unfinished client plus DRM/DDX branch `trident-0-0-2`. TR pins the surviving
DRM branch exactly. Its `linux/trident_drv.c` describes CyberBladeXP, DRM
version **1.0.0**, and includes the old templated DRM headers for authentication,
AGP, buffers, DMA, locking, mapping and Linux module setup. This is a real
kernel skeleton, not evidence of a complete validating 3D submission module.
The full `linux/trident.h`/DDX branch payload still needs recovery and inspection.

M6 demonstrates why it cannot be admitted as a complete textured renderer:

- `trident_context.c:24` identifies CyberBladeXP, not every Blade/CyberBlade.
- Its `:115–119` texture limits still contain uncertain/copied comments;
  texture heap/object setup at `:133–143` is disabled.
- `trident_tris.c:1022–1025` disables texture-state update. There is no
  dedicated texture implementation in the five-file Makefile source set.
- `trident_state.c:68–89` emits a small amount of MMIO state with unfinished
  clipping. Old direct MMIO mapping occurs in `trident_context.c:384–392`.
- `trident_context.c:446–455` expects **DDX 4.0.0, DRI 3.1.0, DRM 1.0.0**.
  Those are independently versioned interfaces, not Linux releases.
- `trident_dd.c:98–101` adds no extensions. Partial primitive/clear/blit
  routines and generic Mesa software helpers do not establish an OpenGL
  conformance level or complete texture rendering.

Porting the historical skeleton would require exact compatible DDX and
libdrm headers, a Mesa core/loader adaptation, bounded ownership-safe hardware
transport, and completion of renderer functionality. A contemporary Trident
1.4.0 DDX is a separate display port; it is not the old DRI branch. CyberBlade
i1/Ai1, XP and Blade3D need separate exact-ID source and board evidence; do
not conflate VIA UniChrome or SiS-based XGI chips with this experiment.

## Early ATI Rage, with the Pro boundary preserved

The [Mach64 DRI authors' support statement](https://dri.freedesktop.org/wiki/ATIMach64/)
excludes original 3D Rage, Rage II/II+/IIc and Rage LT because they lack the
triangle setup engine expected by their renderer. That is a limitation of this
upstream stack, not evidence that these chips have no 3D hardware. Utah's ATI
candidate is also identified as Rage **Pro**; no verified pre-Pro backend or
vendor-released open GL/DRM pair was located.

The current DDX independently enforces the boundary:
`third_party/xf86-video-mach64-6.9.7/upstream/src/atiscreen.c:401–409` tests
`Chip < ATI_CHIP_264GTPRO` and disables direct rendering. Simply extending the
Mesa/Mach64 PCI admission list would send Pro vertex commands to an older
engine. Retain its existing refusal.

M7 + M64 is the viable **already known** pair for Rage Pro/LT Pro/XL/XC/Mobility;
its module was out of tree, not a mainline Linux Mach64 DRM. The current Ciuki
port uses MMIO pseudo-DMA; complete-module/lifecycle and board work remain in
the other lanes. It is a fixed-function classic GL stack with software
fallbacks, not proof of GPU execution of every GL operation. None of this
extends it to Rage I/II/LT. Implementing their older setup/raster command path
would be new renderer work requiring a changed method and a new directive.

The read-only Windows 98 Resource Kit, chapter 24 `wrkc24_3.htm`, table 24.4,
separates the early ATI display driver from Rage Pro's driver. That is useful
historical display context; the book is neither an open GPU driver source nor
a licence to redistribute the Windows payload. No book text or binaries are
imported here.

## Historical Linux and XFree86 search boundary

XFree86 4.3.0 has an exact [release CVS tag `xf-4_3_0`](https://www.xfree86.org/releases/rel430.html)
and a [DRI guide](https://www.xfree86.org/4.3.0/DRI.html); its driver tables
include 2D drivers and must not be read as a list of GL implementations.
The old DRI side branches above were separate experiments. Their archive,
header and DDX revisions must be pinned together; selecting a whole XFree86
release by date alone is insufficient.

Searches covered official DRI status/branch records, the freedesktop drm.git
history endpoints and preserved upstream refs, Mesa 5/6 release locations,
the byte-inspected M6/M7 inventories, Utah releases/CVS, the i740 vendor
release announcement, and Linux 2.4/2.6 historical DRM build-list endpoints.
Several historical endpoints could not be fetched: the Linux 2.4.27 tree,
2.6.12 raw Makefile/Kconfig, S3 branch payload and Utah source downloads.
The Linux initial Git-import Makefile at commit
`1da177e4c3f41524e886b7f1b8a0c1fc7321cac2` was located by search, but its
full text was not fetched. Therefore this record **does not claim an exhaustive
byte audit of every Linux 2.4/2.6 release or every XFree86 CVS revision**.
The positive unfinished-driver evidence is stronger than an inference from a
modern Linux directory's absence. Cached search snippets are not used to
certify missing-driver nonexistence, licensing or ABI compatibility.

## Decisions and evidence for a later directive

The complete-upstream-pair requirement and these source findings conflict for
the unresolved families. The owner/lead must explicitly choose whether those
families block beta, receive a documented base-display/software exception, or
receive an alternative-method research/development directive. This audit does
not choose for them. No new source finding here authorizes invented register
programming. Utah is the clearest NV03 alternative; ViRGE/Trident are recovery
and completion projects, not routine platform ports.

Before an approved future import: acquire the unresolved immutable pins and
full payloads, hash original archives, audit all notices, write the contract,
cross-review it, and list every upstream edit in `PATCHES.md`. Keep one display
owner, copied/validated kernel commands, bounded failure and VBE/software
recovery. No new panic paths are needed.

| Evidence stage | Required result |
| --- | --- |
| Host/source | Immutable client/module/DDX source and licence closure; compatible loader/SAREA/ioctl records; reproducible compilation; tests of hostile commands, bounds, allocation failure, timeout, revoke, close and 2D/3D handoff; sanitizer and target ABI evidence. Compilation alone cannot close missing GL features. |
| QEMU device | Only if a reviewed emulator actually implements the target engine. Stock x86 QEMU does not qualify any of these six historical 3D engines; a different emulated GPU is not substitute evidence. Lead owns any future runtime work. |
| Real board | Each exact supported chip/revision and PCI/AGP/UMA variant: texture/depth/blend/fog semantics and reference images, measured GPU use, hang recovery, mode/DPMS/cursor and DOS/display restoration. A Pro board cannot qualify Rage II; ViRGE cannot automatically qualify Trio3D. |
| Tester logs | PCI/subsystem/revision, firmware, RAM/VRAM/resources, source/image SHA-256, selected renderer/caps/fallback reason, acceptance/self-test and reproducible application output. Detection or a GL vendor string alone is not acceleration evidence. |

The remaining source-recovery gaps are technical follow-ups, not sandbox
approval requests: pin/hash the S3 DRM and DDX, inspect/hash Utah's exact NV03
and XFree3 ViRGE sources and notices, inspect the old Trident DDX/header set,
and recover M5/Linux historical payloads if further exhaustion of historical
alternatives is required. None currently reverses the incomplete-pair finding.
