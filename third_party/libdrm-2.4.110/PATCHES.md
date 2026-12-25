# libdrm 2.4.110 in CiukiOS: changes to upstream

**No upstream file is modified.** One tree since fx-nv30 round 8 (directive "Round 8"): the radeon subset of fx-r300 and the nouveau subset of fx-nv30, formerly `third_party/libdrm-2.4.110-radeon` and `third_party/libdrm-2.4.110-nouveau`; `libdrm_macros.h` (in both, byte-identical) is kept once. fx-i915 round 9 added the intel subset of the former `third_party/libdrm-2.4.110-intel`; its six files in common with this tree were byte-identical and are kept once. `tests/host/test_nv30_port.py` and `tests/host/test_gallium_r300.py` verify `SHA256SUMS`.

## radeon subset (fx-r300)

**No upstream file is modified** (fx-r300 round 1, 2026-11-25). The files are
byte-exact members of `libdrm-2.4.110.tar.xz` (SHA-256
`eecee4c4b47ed6d6ce1a9be3d6d92102548ea35e442282216d47d05293cf9737`,
<https://dri.freedesktop.org/libdrm/libdrm-2.4.110.tar.xz>), listed in
`SHA256SUMS`. `radeon/radeon_surface.c` is the only libdrm_radeon code the
Mesa 21.3.9 radeon winsys calls (`radeon_surface_manager_new`,
`radeon_surface_init`, `radeon_surface_best`,
`radeon_surface_manager_free`); the libdrm core (`xf86drm`) personality is
fx-gpuplat's. Compiled from round 3.

## fx-r300 round 2 (2026-11-25)

Still **no upstream byte changed**. Added from the same archive:
`include/drm/drm.h`, `include/drm/drm_mode.h`, `xf86drm.h` and
`radeon/r600_pci_ids.h`, the headers `radeon_surface.c` and the Mesa radeon
winsys include. `radeon_surface.c` is now compiled into the Gallium module
(`sdk/gallium/build.py`, `LIBDRM_RADEON`) with libdrm's own meson flags and
`config.h` (taken from a meson 1.3.2 build of this archive with
`-Dradeon=true`); the Mesa r300/radeon-winsys units find these headers where
the oracle host used `/usr/include/libdrm`. The r300 path never calls the
surface allocator at run time (`radeon_drm_winsys.c` creates the surface
manager only for `gen >= DRV_R600`), but the winsys references it, so it is
linked unchanged rather than stubbed. The xf86drm *functions* are not taken
from libdrm: the module's personality (`sdk/gallium/drm_thin.c`) implements
the subset the winsys calls on CiukiOS DRM devices.

## nouveau subset (fx-nv30)

None. Every file is byte-identical to the upstream archive; `SHA256SUMS` records the upstream bytes and `tests/host/test_nv30_port.py` verifies them.

The CiukiOS libdrm personality these units call (`drmIoctl`, `drmCommand*`, `drmGetVersion`, `drmCloseBufferHandle`, `drmPrime*`, `drmOpen`/`drmClose`) is the shared personality `sdk/gallium/libdrm.c` (fx-gpuplat; fx-nv30 round 2 had its own `sdk/gallium/nouveau/drm.c`, deleted in round 4 decision 7); `sdk/gallium/drm_platform.h`, forced into these four units only, binds `drm_mmap`/`drm_munmap` (`libdrm_macros.h:57-60`) to it. libdrm's generated `config.h` is spelled out as defines in `sdk/gallium/build.py` (`LIBDRM_NOUVEAU`). None of this changes these files.

## intel subset (fx-i915)

**No upstream file is modified** (fx-i915 round 4, 2026-11-25; one tree since round 9). The files are
byte-exact members of `libdrm-2.4.110.tar.xz` (SHA-256
`eecee4c4b47ed6d6ce1a9be3d6d92102548ea35e442282216d47d05293cf9737`,
<https://dri.freedesktop.org/libdrm/libdrm-2.4.110.tar.xz>), listed with their
hashes in `SHA256SUMS` and `UPSTREAM.json`.

The six units of libdrm's own `intel/meson.build` (`intel_bufmgr.c`,
`intel_bufmgr_fake.c`, `intel_bufmgr_gem.c`, `intel_decode.c`, `mm.c`,
`intel_chipset.c`) are compiled into the CiukiOS Gallium module
(`sdk/gallium/build.py`, `LIBDRM_INTEL`) with the compiler arguments and the
`config.h` of a meson 1.3.2 build of this archive with `-Dintel=true` (every
other driver off). They are the buffer manager the Mesa 21.3.9 Gallium i915
DRM winsys calls (gen3: 915G/915GM/945G/945GM).

What CiukiOS supplies around the unchanged files (build-level only, no byte
of a vendored file changes):

- **Forced includes** (`-include`, `sdk/gallium/build.py`
  `LIBRARY_FORCED_INCLUDES['libdrm_intel']`):
  - `sdk/gallium/drm_platform.h`: `drm_mmap`/`drm_munmap` of a DRM descriptor
    (`intel_bufmgr_gem.c` GTT/CPU maps, 1160-1169, 1258-1268, 1515, 3423)
    become requests on the module's DRM personality (`cg_drm_mmap`,
    `cg_drm_munmap`), any other descriptor is the C library's;
  - `sdk/gallium/drm_platform_ioctl.h`: the direct `ioctl(2)` of
    `intel_bufmgr_gem.c:2509` (`DRM_IOCTL_I915_GEM_SET_TILING`, open-coded
    instead of `drmIoctl`) is bound to `cg_drm_ioctl`.
- **xf86drm functions** (`drmIoctl`, `drmCommand*`, `drmGetVersion`, ...) are
  not libdrm's `xf86drm.c`: they are the module's one libdrm personality
  (`sdk/gallium/libdrm.c`).
- **libpciaccess** is not vendored: `intel_bufmgr.c` includes
  `<pciaccess.h>` for `drm_intel_probe_agp_aperture_size` (327-352);
  `sdk/gallium/compat/i915/pciaccess.h` declares the four functions and the
  members it reads, and `sdk/gallium/i915.c` answers them as a system
  without PCI access (`pci_system_init` fails, so upstream reports no
  mappable aperture and the helper uses its 64 MiB minimum, 373-374).

fx-viadrm Round 2 adds xf86drmMode.h unchanged from the same pinned archive for OpenChrome via_dri.c declarations.

## Nouveau DDX KMS source prerequisites (fx-ddxnouveau)

Added pristine `xf86drmMode.c` and `xf86drmMode.h` from the same pinned
2.4.110 archive, with hashes in `SHA256SUMS` and paths in `UPSTREAM.json`.
Their per-file MIT notices are retained. No upstream byte changes. The
header is consumed by the complete DDX source-compilation gate; the C unit
is retained for the pending owner-backed native KMS transport, not added to
Gallium or the current kernel. There is no second active libdrm core.

Round 2 also imports pristine `include/drm/drm_fourcc.h` from that exact
archive. The DDX now compiles all four nouveau units and `xf86drmMode.c`
through its `ciuki/libdrm_*.c` include wrappers. `native_libc.h` binds only
those compilation units to native allocation/errno/mmap/logging and the
serialized display-owner mutex personality. `libdrm_mode.c` parses platform
headers first, then disables the Linux sysfs branch and renames
`drmCheckModesettingSupported`/`drmHandleEvent` to private unused names;
the active implementations are checked native functions in `xddx/drm.c`.
Nothing changes in the Gallium build or the original libdrm source bytes.
The DDX target test links all definitions before localization and runs nm
to detect duplicate globals, including these included-C units.

## fx-r300 Round 12 (2026-11-27)

No upstream file is modified. Added the complete radeon/meson.build BO/CS
input (radeon_bo.c, radeon_bo_gem.c, radeon_cs.c, radeon_cs_gem.c,
radeon_cs_space.c, their BO/CS headers; radeon_surface.c already present)
and xf86drmMode.h from the same verified 2.4.110 archive. The exact archive
is now retained here as libdrm-2.4.110.tar.xz; its original SHA-256 is
unchanged. Every selected file is checked against that archive. There is
still one libdrm 2.4.110 tree. The DDX host composition runs the real BO/CS
code on a modeled transport, with host pthreads/atomics and unchanged
upstream bytes; native target transport and locking are not fabricated.

## fx-r300 Round 13 continuation

Added exact archive members `xf86drmMode.c`, `include/drm/drm_fourcc.h`
and `core-symbols.txt`; archive pin and all existing upstream bytes remain
unchanged. The ATI generator compiles a view of xf86drmMode.c which replaces
only the sysfs device lookup and POSIX event reader with native services,
omitting their unused dirent/unistd includes. All mode ioctl bodies are
original. The six Radeon library units now also compile in the KMS DDX
target composition. No second libdrm tree is introduced.

The ATI platform header supplies the existing xddx allocation/log/errno
services, native GEM mapping and 4 KiB page-size query, a nonallocating
property-vector sort, and an atomic mutex for the CS ID bitmap under the
existing serialized display reservation (hosted tests use host pthreads).
It forces the modern radeon_drm.h before ATI's older bundled header.
The generated symbol map namespaces every core and Radeon library export
into `ciuki_ddx_libdrm_`, preventing kernel Radeon/other DDX library
collisions before localization. Raw nm checks include the real module and
shared DRM objects in the integrated host fixture. No upstream file is
edited and no native display ownership is inferred from this composition.
The KMS recipe selects `_FILE_OFFSET_BITS=64`, as required by the original
libdrm mapping ABI/static assertion on hosted ILP32 as well as the target.

The native ATI DDX additionally selects a generated
`xf86-video-ati-6.14.6/ciuki/gen/libdrm_bo_gem.c` view of this tree's unchanged
`radeon/radeon_bo_gem.c`. Kernel views name the current TTM placement and can become stale after a
move, so the final BO unmap releases the view instead of retaining Linux's
faultable mmap cache. ttm_bo_vmap does not pin placement.
Failed ioctl/mmap/wait paths balance map_count; unmap refusal retains the
view/count, and unmatched/overflowing nesting is refused. The exact
adaptations and original notice are in that generated view and the ATI
PATCHES.md; the generator checks every anchor. The native library also
implements GET_MAGIC/AUTH_MAGIC over the real primary ioctl transport.
No original libdrm member, inventory or SHA-256 changed. Gallium's winsys
does not select this native view. Raw nm checks precede both the target
localization and the real-module/library host link.

The generated native BO view now records a private, monotonic kernel-view
lease instead of selecting unmap by address alone. File/handle/offset/size
authorize mapping; lease/address/size authorize release. This admits
same-address TTM aliases for repeated views and authenticated-primary BO
imports while preserving independent lifetimes. Final destruction releases
a live lease; a refused release retains the BO and faults the native server.
It does not pin placement or emulate process faults. The original mmap
cache remains unchanged in the Gallium library personality.

## ATI native legacy ioctl personality (Round 13 continuation)

xf86drm.c is an additional unchanged member of the retained 2.4.110 archive,
listed in UPSTREAM.json and SHA256SUMS. ATI's ciuki/generate.py selects 23
whole legacy routines into its namespaced libdrm_legacy.c; see the ATI
PATCHES.md for every native-page, transport and checked-allocation adaptation.
The actual KMS module decides ioctl support. No legacy GART/DMA/IRQ state or
map is synthesised. Both the original wire contract in a transport fixture
and real KMS refusal/cleanup paths are tested; raw nm and actual links prove
that the selected routines do not duplicate another library's externals.

## fx-gpumerge round 3 (merge of fx-r300 into the installed line)

Both lanes imported `xf86drmMode.c`, `xf86drmMode.h` and
`include/drm/drm_fourcc.h` from the same pinned archive; the merged tree has
one copy of each (identical bytes, one `SHA256SUMS` line, one `UPSTREAM.json`
path). Two native compilation views of the unchanged units remain, each
private to its DDX: the nouveau DDX's `ciuki/libdrm_*.c` include wrappers,
whose core xf86drm entry points are the shared server's `xddx/drm.c`, and
the ATI DDX's generated, `ciuki_ddx_libdrm_`-namespaced view over the
RADEON.CKM transport (`ciuki/radeon_drm.c`). Neither changes an upstream
byte; their namespaces do not meet (the ATI composition localizes every
library name before the module link, `xddx/build.py link_ports` refuses a
port that defines a server name).

## fx-gpumerge round 6: one native libdrm core

The round-3 parallel native core personalities are superseded. Both DDX
compositions use `xddx/drm.c`, the port of this release's core over
`xddx_drm_ops`. ATI's `radeon_drm_transport.c` binds its primary-file
operations; it defines no libdrm core functions. Only libdrm_radeon's
exports remain in `ciuki_ddx_libdrm_`. `radeon_drm_platform.h` binds mmap
and munmap to the shared core, and the generated native BO view releases
its own shared-core map record, not another same-address mapping. Original
archive members, inventory and hashes are unchanged. The included-C mode
and selected legacy views remain source-stage and raw-`nm` checked before
localization; the integrated target links prove unique strong definitions.

The shared core marks BO views as scoped: plain `xddx_munmap` cannot
release one by an aliased kernel address. Process exit walks the mapping
records directly, including scoped views, before closing files. The host
fixture mixes plain and scoped same-address views and verifies independent
release, refusal retention and exit cleanup.

## fx-radeonops Round 2: classic Radeon GEM/CS composition

No upstream bytes changed. `sdk/mesa/drivers/radeon/recipe.py` compiles the
complete six-unit libdrm_radeon source group from `radeon/meson.build`
alongside Mesa 7.11.2's legacy managers. It defines HAVE_LIBDRM_RADEON and
uses the pinned radeon_drm.h, replacing the three bundled CS_SOURCES.
`gem_platform.h` binds only the libdrm units' raw GEM/PRIME ioctl and BO
mmap/munmap calls to the private process transport (`gem_transport.c`).
The latter forwards actual kernel errors, retains refused UNMAP records
and does not allocate GPU storage or encode graphics commands. The
existing classic command callback still carries drmCommand requests.
The PE build reuses the already shared i915 pthread compatibility header.
`test_mesa_radeon_gem.py` checks raw archive strong definitions before
collection and runs real BO/name/CS code with transport error fixtures.
This source/transport port does not complete the DRI2 context loader.

The recipe forces this release's radeon_bo.h/radeon_bo_int.h and
radeon_cs.h/radeon_cs_int.h before Mesa's copied declarations in every
classic Radeon unit. The internal CS id added since Mesa's copy must be
part of the legacy constructor's allocation too. The sanitized fixture
reads a legacy CS with the modern libdrm getter to check that boundary.

The GEM command binding preserves both the classic callback's negative
error result and libdrm's errno convention, including EINTR/EAGAIN retries.
Non-page-sized BO mappings
are passed intact to linuxdrm_map/ld_unmap, which perform the kernel's
page rounding. A retained release uses its original callback even after
the descriptor slot is reused. The PE-only O_CLOEXEC spelling imports the
existing Linux DRM flag value from CiukiOS abi.h; it is never passed to
msvcrt open. Reference: [upstream mmap manual](https://www.kernel.org/doc/man-pages/online/pages/man2/mmap.2.html),
libdrm 2.4.110 xf86drm.c command helpers and radeon_bo_gem.c.

The classic PE binding selects a private 64-bit off_t spelling after the
CRT declarations, preserving CRT _off_t/stat and libdrm's large-file
static assertion. This follows the existing Gallium PE binding; the
process MAP protocol already has a 64-bit offset. No public SDK type changes.

### fx-radeonops Round 2 continuation

No additional upstream patch. The production classic DRI2 loader now uses
this complete source group for GEM attachments, flink/import, tiling and
CS, alongside the retained DRI1 managers. Retained UNMAPs are drained
before private device disposal; a refusal retains the owner and kernel
client and a later open/close retries it. Both the raw classic archive and
PE source composition are audited for duplicate external definitions;
no symbols are localized to conceal a duplicate implementation.

The same audit corrects the shared Gallium platform's release ordering:
`sdk/gallium/libdrm.c` retains a mapping record until UNMAP succeeds.
Private cg_drm_retire and the shared wire descriptors prevent disposal of
an active/saved callback owner and drain exact releases after descriptor
close. This is native platform glue; pinned libdrm source bytes and public
SDK types are unchanged. The native mapping-retirement fixture runs from
test_gallium_r300.py; its i386 wire fixture checks callback registration.

## fx-intelops: shared legacy client services

`xddx/drm_legacy_generate.py` selects complete original functions from
`xf86drm.c` into `xddx/gen/libdrm_legacy.c.inc`, included by the shared
`drm_legacy.c`. The exact function inventory is `UPSTREAM.json.xddx_legacy`.
It includes ATI's earlier 23 wrappers and the context, drawable, lock,
SAREA, buffer-info, watermark and AGP queries required by i810 DRI1.
ATI's generator consumes the same inventory for its shared-core namespace
exclusions and no longer supplies a private legacy implementation.
All pristine files, archive bytes and hashes remain unchanged.

Every compilation-view adaptation:

- Replace host includes with the shared native declarations; bind errno,
  allocation, ioctl, mmap and munmap to existing server services. Use the
  native 4096-byte page size and reject map-size rounding overflow.
- Validate negative/overflowing buffer and reserved-context counts before
  `drmMalloc(int)`. Save first-pass capacity and reject a growing/negative
  second response. Check all result/list allocations and release temporaries.
  Fix `drmGetReservedContextList` failure labels: its original second-list
  allocation failure frees an uninitialized result, and second-ioctl failure
  loses the temporary context list. Both lists now have balanced cleanup.
- `drmGetLock` propagates a failed bounded native ioctl instead of repeating
  it forever. No lock is reported acquired on failure; original flag mapping
  and successful transport remain unchanged.
- Validate required DMA/AGP/SG output pointers, initialize the DMA record and
  route its direct ioctl through the existing native retry boundary.
- Check `drmUnmapBufs` input and each release result; preserve the buffer list
  on failure and clear only successfully released addresses for safe retry.
- Validate finite, ordered watermark fractions in [0,1] and nonnegative
  buffer counts before the original double-to-int calculation; reject
  malformed second-pass results and free the temporary list.

No DRM context, map, SAREA, DMA buffer or hardware state is manufactured.
Actual capabilities remain the provider's ioctl decision. This service does
not implement `DRIScreenInit`, the i810 DRM DMA lifecycle or operational
ownership. `test_xddx_drm_legacy.py` covers original wire structures,
two-pass list changes, every allocation ordinal, failed-release retry and
bounded lock failure. Intel BO/server and unified DDX target gates audit
raw `nm` definitions before localization to detect included-C collisions.

## fx-intelops round 5: the X server's DRI1 module

xorg-server 1.7.7 `hw/xfree86/dri/dri.c` is now compiled whole in the
shared server (`xddx/dri.c`), with `xf86dri.c` and `drimodule.c`
(`xddx/dri_ext.c`). They call six more `xf86drm.c` functions, added to
the inventory: `drmSetServerInfo`, `drmGetHashTable`, `drmGetEntry`,
`drmAddContextTag`, `drmDelContextTag`, `drmGetContextTag`. Those keep the
X context tags in libdrm's hash table, so `xf86drmHash.c` and
`xf86drmRandom.c` (its key scatter) are appended whole with their headers.
`xf86drmRandom.c` and `xf86drmRandom.h` were added to this tree from the
same archive, byte for byte (`SHA256SUMS`, `UPSTREAM.json` paths).

View adaptations (`xddx/drm_legacy_generate.py`):

- `drmHashTable` and `drm_server_info`, process statics in libdrm, are
  members of the running server (`xddx_current->drm_hash_table`,
  `->drm_server_info`), so that a server's end (`xddx_drm_fini`, which
  destroys the table) leaves nothing to the next one.
- `drmGetKeyFromFd` (an `fstat` of the descriptor's character device) is
  `xddx_drm_key` (`xddx/drm.c`): the DRM major's key for a live libdrm
  descriptor, 0 otherwise.
- The NULL results of `drmGetEntry` (table or entry allocation failure)
  are checked by the callers that dereference them: `drmGetEntry` itself
  returns NULL, `drmAddContextTag` -ENOMEM, `drmDelContextTag` 1 (not
  found), `drmGetContextTag` NULL.
  The whole X server DRI module's `drmInstallSIGIOHandler` and
  `drmRemoveSIGIOHandler` also check the result, through generated-view
  patches L8/L9 in `third_party/xorg-server-headers/PATCHES.md` (fx-intelops
  Round 7); neither installs/removes a handler on allocation failure.

`xddx/drm.c` also defines `drmAvailable` (the server has a DRM provider)
and `drmClose` releases the descriptor's hash entry and its tag table as
libdrm's `drmClose` does (xf86drm.c 1688-1700). The `DRIOpenDRMMaster` and
`DRIMasterFD` of the DRI1 screens are `dri.c`'s now; the KMS master open
the nouveau DDX used is `xddx_kms_open_master` (xf86-video-nouveau
PATCHES.md item 18).

# fx-chromeops shared legacy DRI wrappers

Pristine source bytes remain unchanged. The shared xddx generator selects
30 whole `xf86drm.c` 2.4.110 functions (map/AGP/IRQ/context/lock) into
`xddx/gen/drm_legacy.c.inc`; there is one native core, not a VIA-private
libdrm. `xddx/drm_legacy.c` binds errno, mmap and munmap to that core.
View LD1 adds null/overflow checks, native 4096-byte page rounding (also
on munmap), and makes drmGetLock propagate the core's bounded retry/error
instead of restarting its transaction forever. Missing provider ioctls
remain errors. Whole wrapper fixtures check exact records and retained
mappings; full DRI1 screen registration remains a separate requirement.
ATI's former compiled legacy view is removed. Its whole AddBufs/MapBufs/
UnmapBufs/DMA/scatter-gather wrappers and existing checked allocation/unmap
adaptations are included here too, with their original fixture. There are
30 functions in the shared union and no private native-core duplicate.

# fx-chromefin Part 8 drawable hash

Extract complete xf86drmHash.c/.h and xf86drmRandom.c/.h byte-for-byte from
the existing authenticated 2.4.110 archive. UPSTREAM and SHA256SUMS record
all four files. The OpenChrome private generator removes includes, binds
the existing server allocator and prefixes Hash/Random symbols with NXD_.
HashHash propagates scatter-state allocation refusal through HashFind and
HashInsert, instead of dereferencing NULL or publishing an unstable hash.
HashFirst starts its next-bucket cursor at one because p1 already names
bucket zero; otherwise that bucket is visited twice during clip destruction.
HashNext also drains its queued last-bucket entries when the next-bucket
cursor reaches HASH_SIZE. Deterministic first/last bucket and last-bucket
collision fixtures check one visit per payload and balanced retirement.
The original hash, collision lists, iteration and PRNG remain whole. No
shared libdrm ioctl/device policy changes. The complete sources included in
the drawable unit are checked by nm against both client libraries, the
shared server and actual Mesa/master compositions before collection.

## fx-vialand: one legacy libdrm view after the chromefin merge

fx-intelops and fx-chromefin each moved ATI's former private legacy view into
the shared server; the integration keeps one implementation. The kept
generator is `xddx/drm_legacy_generate.py` (fx-intelops, view
`xddx/gen/libdrm_legacy.c.inc`, 56 whole `xf86drm.c` functions plus
`xf86drmHash.c`/`xf86drmRandom.c`), which is a superset of the 36 functions
of fx-chromefin's `xddx/generate.py` LD1 view (`xddx/gen/drm_legacy.c.inc`,
retired with its generator function). LD1's adaptations that fx-intelops did
not have are now patches of the kept generator, with the same effect:

- `drmUnmap` rejects a zero or overflowing size and passes the native page
  rounding of `drmMap` to munmap (`(size + 4095) & ~4095`).
- `drmCreateContext` and `drmGetContextFlags` reject a NULL output pointer
  before the ioctl (LD1; `drmAgpAlloc`/`drmScatterGatherAlloc` were common).
- `drmGetReservedContextList` also bounds the first-pass count at 4096
  contexts (LD1), besides the kept INT_MAX allocation bounds and the
  `*count = 0` initialization.

fx-chromefin's `tests/host/xddx_drm_legacy_test.c` is kept as
`tests/host/xddx_drm_legacy_core_test.c` (fx-intelops has a test of that
name); its early refused `drmClose` of a mapped file is replaced by the
close(2) semantics check at its end (descriptor gone at once, file released
at the last unmap, a refused unmap keeps both).

The X context tags stay in libdrm's hash table (fx-intelops round 5):
fx-chromefin's per-descriptor tag list in `xddx/drm.c` is not kept, and
`drmClose` drops the descriptor's tag entry as upstream does instead of
refusing a descriptor with live tags. The OpenChrome drawable-hash unit of
fx-chromefin Part 8 above is a separate, NXD_-prefixed private copy and is
unchanged.

fx-vialand review r1 (finding 4): `drmClose` (`xddx/drm.c` `drop_tag_entry`)
drops the device's tag entry only when the closing descriptor is the one
that created it (`entry->fd`, which `drmGetEntry` sets, xf86drm.c 643-661);
libdrm's `drmClose` (xf86drm.c 1688-1700) drops it for any descriptor of the
device. Reason: upstream the XvMC client (libviaXvMC, openchrome 0.6.0
`src/xvmc/viaXvMC.c` 414 `drmOpen`, 229 `drmClose`) is a separate process
with its own libdrm and table, whereas VIA's in-kernel XvMC client
(`via_xvmc_client_impl.h` `CX_drmOpen`/`CX_drmClose`) shares the X server's
libdrm instance; without the check its session end destroyed the server's
tags, and `DRICloseScreen` no longer found the reserved context's tag
(`drmGetContextTag`, xorg-server 1.7.7 dri.c 718). The creator's close still
drops the entry and its tag table, and `xddx_drm_fini` destroys the whole
table. `tests/host/xddx_drm_legacy_core_test.c` pins both cases.
