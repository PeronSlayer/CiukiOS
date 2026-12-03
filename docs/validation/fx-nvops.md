# NVIDIA operational admission reconciliation (fx-nvops)

Status: partial implementation. The whole-family admission requested by
`docs/directives/fx-nvops.md` is not established by this change.

## Continuation: v3.3 trusted display transport research

Date checked before writing: 2026-12-03T11:49:16+01:00.
Rechecked the [X.Org driver lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
and [DRM primary/master authentication](https://docs.kernel.org/6.1/gpu/drm-uapi.html)
online. The version-specific raw v3.3 authentication/master requests were
unavailable; the retained Linux v3.3 archive supplies the original code.
`drm_auth.c:49-201` implements magic issuance/consumption; `drm_stub.c:138-268`
defines reference-counted master lifetime and drop/set; `drm_drv.c:147-181`
dispatches KMS to the original CRTC handlers. libdrm 2.4.110
`nouveau/abi16.c:37-65,130-156` still drives the old channel/object ABI.
The DDX need not change releases or share Linux records with NV61.

Decision before implementation: add a private display-file seam to the
existing v3.3 device, compile the complete original authentication unit,
and dispatch KMS through the existing complete v3.3 CRTC core. A native
mapping owns a GEM reference, a VRAM pin and a TTM CPU view until checked
release. Display files block native scanout/PM/destruction until retired.
Trusted kernel nested pointers are enabled only inside this private seam;
the existing process wire retains its bounded copy rules. The read-only
Resource Kit `wrkc30_3.htm:426-436` retains OS-owned device/GART mappings;
it provides no additional NVIDIA programming contract.

Older bridge comparison: xf86-video-nv 2.1.17
`upstream/src/nv_driver.c:712-758,895-923` resolves 00f/02e aliases through
BAR0+0x1800 and then checks its full supported-chip table; it has no NV30
lower bound. The existing bound function remains the PCI/AGP requester.
Use the resolved identity for architecture selection only, retain the real
PCI identity in the v3.3 configuration, and recheck the alias at native
entry. This is the same owner transaction for both direct and bridged
devices; it does not invent an unlisted PCI alias or bypass UMA ownership.

The first whole-DDX teardown exposed two outstanding temporary allocations
from v3.3 `drm_mode_setcrtc:1859-1938`: its created mode is neither checked
for allocation failure nor destroyed after `set_config`. The retained
v6.1.100 `drm_crtc.c:776-781,900-901` checks and destroys that temporary;
the helper copies its mode into the CRTC and does not take ownership.
Apply the same lifetime correction as an explicit derived-source patch,
then test successful DDX teardown and refused allocation. The new auth
path also exposed the existing host-only `hash_long` overflow: match
v3.3 `include/linux/hash.h:60-67`'s 32-bit multiplication before shifting.
Canonical i686 behavior is unchanged.

Bridge-model follow-up: the original v3.3 `nouveau_drv.h:1641-1680`
uses `drm_device.pci_device` for physical display architecture/PLL quirks,
whereas its `nouveau_getparam:1207` exposes that field as the PCI identity.
An NV10 model behind 00f1 consequently acquired a second head incorrectly.
Keep the real ID in `pci_dev.device` and config, and supply the owner's
independently resolved GPU programming ID to the private DRM device field.
Verify that split against the actual 0x1800 alias before loading; patch
only GETPARAM's PCI_DEVICE return to use the real PCI function. The pinned
newer `dispnv04/disp.h:130-145` also uses the PCI ID in its display helpers;
it therefore supplies no missing older-bridge identity reconciliation.
Both identities remain explicit; neither PCI configuration nor
the requester-bound AGP owner is synthesized.

## Source comparison and decisions

Online research checked the [X.Org DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt),
[DRM primary/master authentication](https://docs.kernel.org/6.1/gpu/drm-uapi.html),
[PCI support API](https://docs.kernel.org/driver-api/pci/pci.html),
[PCI power management](https://docs.kernel.org/power/pci.html),
[NV4 DMA pusher](https://envytools.readthedocs.io/en/latest/hw/fifo/dma-pusher.html),
[X.Org release index](https://xorg.freedesktop.org/archive/individual/driver/),
[Mesa 7.11.2 archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/)
and [libdrm release index](https://dri.freedesktop.org/libdrm/).
Raw version-specific Linux source fetches were unavailable through the web
tool. Exact version-specific comparisons use the existing pinned original
release files, whose hashes are checked by the family suites.

| Source | Behavior retained |
| --- | --- |
| Linux v6.1.100 `nvkm/engine/device/base.c:427-470` | NV35/NV36 choose NV04 instance memory and MMU, NV17 FIFO and original NV35 graphics; bridge PCI identity does not select NV40 storage. |
| Linux v6.1.100 `nvkm/subdev/instmem/nv40.c:240-257` | NV40 instance memory uses BAR2 or BAR3. The native platform needs this extra mapping only for the corresponding resolved GPU architecture. |
| Linux v6.1.100 `nvkm/engine/device/pci.c:835-847` | PCX 5300/5900/5750 identities are 00fc/00fb/00fa; retain them in config and the DDX PCI bus identity. |
| xf86-video-nouveau 1.0.1 `src/nv_driver.c:208-275,665-691` | Probe/PreInit select the chip architecture from the DRM-reported chipset. The original driver runs whole on the shared server. |
| Mesa 21.3.9 `src/gallium/drivers/nouveau/nv30/nv30_screen.c:43-48,548-571` | NV34 uses RANKINE 0697; NV35/NV36 use RANKINE 0497 regardless of bridge identity. |
| Linux v6.1.100 `nvkm/engine/gr/nv35.c:110-130` | Original class inventory for the NV35/NV36 Mesa fixture. |
| Linux v6.1.100 `nvkm/subdev/fb/ramnv1a.c:27-58`, `ramnv4e.c:27-32`, `ramnv44.c:27-32` | Integrated memory size comes from host-bridge config or PFB. These units do not prove the host physical backing reservation. |
| Linux v3.3 `nouveau_fence.c:232-267`; v6.1.100 `nouveau_fence.c:298-335` | Original bounded fence waits do not constitute a complete retained-device recovery transaction. |

Read-only Windows 98 Resource Kit `wrkc30_3.htm:426-436` assigns AGP/GART
setup and mapping to the OS. It supplies neither NVIDIA stolen-memory
backing addresses nor a reset/idle proof. No memory limit is changed.

Additional PCI capability audit before implementation: the pinned Linux
v3.3 archive's `drivers/pci/pci.c:161-180` masks the reserved low two bits
of every capability pointer before reading its header, including the first
pointer. NV61's native `config_of` masked only subsequent pointers. Match
the upstream normalization for the initial pointer too, preserving the
existing 48-step bound and actual AGP/PCIe classification. The traversal
also stops at an `0xff` capability header, as upstream does, so a later
apparent PCIe header cannot revive an inaccessible list. The online raw
PCI source requests were unavailable; the read-only pinned archive supplied
the exact comparison. This changes native PCI glue, not either donor tree.


Exact release references: [Linux v3.3 nouveau](https://github.com/torvalds/linux/tree/v3.3/drivers/gpu/drm/nouveau), [Linux v6.1.100 nouveau](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/nouveau?h=v6.1.100), [xf86-video-nouveau 1.0.1 archive](https://xorg.freedesktop.org/archive/individual/driver/xf86-video-nouveau-1.0.1.tar.bz2), and [Mesa 21.3.9 release notes/checksum](https://docs.mesa3d.org/relnotes/21.3.9.html). The Mesa checksum was verified online as `91fe6f20339884e37a7c47bfba42fb1cd397512c9ed5ad423de369f047cd8b5c`. The Linux source browsers/raw requests were unavailable; the hash-checked retained original trees supplied the cited source lines. No failed fetch is counted as a successful online source read.

## Implementation

`nv2d/nouveau61_platform.c` reads back PCI Command after its word write.
Possible DMA ownership survives a failed enable or disable. Teardown
propagates failure to disable bus mastering and quarantines the claims,
retaining the heap and uncertain backing. It cannot grant an idle proof
by clearing a software flag. PCI Status W1C bits are never replayed. An
inaccessible bound function retains possible DMA ownership even before a
write can be attempted.
Disable remains available after memory decode is withdrawn. Both DDX and
rendering-only handback refuse while possible bus-master ownership remains.

The extra RAMIN BAR now follows only the already resolved architecture;
the former 00f-series override was redundant for the production adapter,
which resolves bridge IDs before creating its engine. This is a platform
invariant clarification plus new functional coverage, not a new chipset
implementation or a claim that the earlier bridge path always failed.

The platform fixture covers NV34 PCX without a RAMIN BAR and NV40 behind
a bridge with it, actual PCI identity/capability retention, clean handback,
dropped enable/disable writes, inaccessible command reads, lost disable readback, disabled memory decode,
preserved W1C status,
verified retry, and retained claims/heap after teardown refusal. The full
DDX model adds PCX NV34/NV35/NV36/NV40 and reverse AGP-HSI NV43 through
original Linux and DDX units:
KMS, solid/copy/composite, Xv, DRI2 import/swap, VT transitions and teardown.
The Mesa fixture independently checks the three bridge IDs with the
original NV34/NV35 shader-class selection and full driver command stream.
LP64 models supplement the canonical i686 compile/link gates; they do not
replace i386/H1 execution or hardware evidence.

Round 1 changed no donor bytes, compile units, public SDK records or syscall ABI.
The source provenance update is in the existing Linux nouveau 6.1.100
`PATCHES.md`/`UPSTREAM.json`. NVIDIA.CKM continues to import one shared
server and DRM layer. The host gates check its symbol namespaces and
cross-library collisions. Sanitizer defaults retain leak detection; the
NV30 runner now honors an explicitly supplied ASAN_OPTIONS like the
v3.3 family runner does.

## Remaining admission obligations

1. NV04–NV2x still needs the production accelerated DDX lifecycle on its
   v3.3 device. The continuation supplies typed trusted display files,
   original KMS/auth/GEM handlers, mappings/events and native descriptor
   aliases. The complete DDX host composition covers EXA, DRI2, VT and
   teardown. Front publication, GL borrowing, DOS/retained-PM/IRQ/unload
   reconciliation with the existing native provider are still missing.
   That publisher retires its whole heap alias before splitting the front
   claim to fbdev; persistent DDX front views/pixmap headers must join the
   exact transfer/reacquisition rather than survive over revoked memory.
2. UMA needs chip-specific host backing address/size discovery and proof
   that the complete backing is excluded from PMM and overlaps no other
   owner, followed by registry/POST/DMA/restore lifetimes. BAR1 and a PFB
   size are not that proof. Existing integrated-device refusals remain.
3. Recovery after a hang without a mode change is absent. Current faults
   retain resources and quarantine for the boot. Clearing lost/fault flags
   or rebinding against unproved writers would violate the ownership
   contract; no such shortcut is introduced.
4. The complete-DDX requirement also remains broader than the currently
   selected linear, unrotated desktop path: native WFB/swizzled access and
   rotated CRTC shadows are refused, and production `nouveau_ddx_start`
   supplies false for GLXVBlank, PageFlip and HWCursor. This change does
   not enable or qualify those paths. The original source composition is
   complete; that fact alone does not close these runtime obligations.
5. NV61's owner-kept platform services must be reconciled individually
   against the whole-module requirement: `excluded_drm.c:101-113` still
   supplies successful hwmon/fbcon initialization no-ops and owner VGA
   hooks, with six original units excluded by `DISPLAY_OWNER`. Native
   console/VGA replacements have existing ownership contracts; complete
   NV30/NV40 monitoring/backlight/ACPI/PM publication is not demonstrated
   by the DDX models here. NV50+/DisplayPort exclusions remain chipset
   boundaries rather than a request to enable unrelated hardware.
6. Bridge resolution now admits the whole known chip table. Native entry
   rechecks the alias, while v3.3 config/requester/GETPARAM retain the real
   PCI identity and the original programming helpers use a separately
   verified GPU identity. Ten synthetic older bridge DDX models cover the
   original device's KMS/EXA/DRI2/VT/teardown paths and malformed aliases.
   The production native bridge front/GL/PM transaction still needs item 1.

The exact command/result table, exhaustive source-line statement inventory
and required outside-sandbox leak/H1/i386 reruns are in
`build/codex/nvops-report.md`. These missing implementations are independent
of sandbox restrictions. No whole-family admission or physical evidence is
claimed.

## Shared host fixture reconciliation

The broad ASan/UBSan render3d suite exposed duplicate private-global
COMDAT signatures in its two separately owned hardware fixtures.
`llvm-readelf --section-groups build/host/render3d/owner_mode_0.o` showed
`.group [g_boot]` owning `.bss.g_boot` and ASan metadata. `objcopy` localized
the symbol after compilation, but the linker still selected by the original
COMDAT signature and discarded that fixture's storage. Renaming only the
boot record exposed the same problem on `g_current`. The bridge now retains
all its ASan-instrumented globals with Clang's documented
`-fno-sanitize-address-globals-dead-stripping` before localization. This
changes linker garbage collection, preserving the independent fixture state
and all sanitizer checks. Production globals and ABI are unchanged. The
[LLVM COMDAT contract](https://llvm.org/docs/LangRef.html#comdats) and
[Clang option reference](https://clang.llvm.org/docs/ClangCommandLineReference.html#cmdoption-clang-fsanitize-address-globals-dead-stripping)
were checked before the corresponding corrections. Failed and corrected
runs are recorded separately in the implementation report.

With linkage corrected, ASan found a real fixture overread: the CDS bridge
copied the current eight-word `dd_lease` from a seven-word temporary. Both
bridge ends now use the existing typed `struct dd_lease`, including its
RGB565 format. No public header changes. The focused ASan/UBSan owner test
then passes all 92 owner variants and 24 allocation-failure cases.

## Host verification and ledger

The final K2 run passes all 73 groups with H1 omitted, including all nine
NV2D tests with the latest capability and DMA-fault cases. The full shared
render run has 39 passing tests and the fixture-link error above; the
corrected owner test passes separately. ABI checks pass 5,225 target/native
contracts, 126 devctl commands and 130 desk opcodes. Schema, hwreport, API
reference generation/check, ledger generation/check and all 16 ledger tests
pass. LeakSanitizer and i386/H1 execution retain the authorized sandbox
exclusions and exact lead reruns in the implementation report.

The generated ledger keeps NV04 and NV1x/NV2x OpenGL partial because UMA
ownership and accelerated DDX admission remain incomplete. The bridge
descriptor records only the modeled architectures above. All eight field
evidence records and the empty unknown-device list retain their pre-change
digests; hardware qualification is unchanged.

## Continuation host verification

The continuation's full v3.3 port/Mesa suite passes with 142 original
source pins and 93 i686 compile units. The new whole-DDX composition
passes ten direct and ten synthetic older-bridge models, with the normal
ASan/UBSan runner and an independent UBSan run. Original KMS/EXA/DRI2/VT
paths, trusted native descriptor aliases, allocation refusals and retained
mapping faults are covered. The existing nouveau DDX, kernel WGL, Mesa,
NV30 DDX/Gallium, shared xddx/presenter, focused render3d owner and DRM
suites pass. This remains host evidence for selected display paths.

The full module suite passes all 73 groups with H1 omitted. Standalone
NV2D and nouveau lock reruns pass all nine and two tests respectively
after correcting a misplaced layout assignment and a fixture result
marker. ABI checks pass the same 5,225 target/native contracts, 126 devctl
commands and 130 desk opcodes; API reference generation/check passes.

The first log-schema check correctly rejects the stale generated file.
Regeneration adds exactly the three code literals `ddx_vieux.h`,
`display_unpin` and `display_map_cleanup`; no literals are removed and
the tag/pattern/key/enum counts stay unchanged. The regenerated check,
all four hwreport tests and all 14 log-filter tests pass. Canonical DRM
and combined DDX object namespace inspection finds no duplicate external
symbols. Ledger generation/check and all 16 ledger tests pass, preserving
the exact eight field-evidence records and empty unknown-device list.

The continuation command/result table and exact outside-sandbox LSan,
H1 and i386 reruns are in `build/codex/nvops-report.md`. Sanitizer defaults
are unchanged. Production DDX front/GL/DOS/PM ownership, UMA backing,
same-mode hang recovery and the remaining DDX/platform services remain
open; the generated hardware ledger retains partial admission.
