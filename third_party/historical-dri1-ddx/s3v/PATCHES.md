# Upstream preservation

No changes to any recovered upstream file. The snapshot covers the complete
original family directory, including Imakefile, manual and development notes.
It is a locally packed subset of the preserved CVS conversion, not a complete
XFree86 distribution or an upstream release archive.

## Round 13 continuation: native file retirement and setup rollback

The checked s3v_dri.c build view now routes failed DRIScreenInit through its
original S3VDRICloseScreen instead of freeing the DRIInfoRec/devPrivate that
a refused native rollback still borrows. Preclose uses the SAME backend's
retained fd, including init failures before the original output fd is set.
The original DMA CLEANUP, buffer unmapping and DRI destructor ordering remain.
All shared server/private-allocation/transport retirement adaptations are
listed in ../trident/PATCHES.md, “Round 13 continuation: native file retirement
and setup rollback”. Original source bytes, notices, blobs, manifests and
archives are unchanged. No runtime owner/verifier or hardware-3D admission
is implied by the native host lifecycle gate.

The shared-record host/target oracle includes the original headers. No old
DDX translation unit is yet selected by the production kernel. The current
X.Org 1.10.4 2D DDX remains its mode/acceleration provider; the recovered old
server's DRI services must be adapted through xddx before runtime admission.

The complete upstream `xf86drmHash.c` and `xf86drmRandom.c` supply the old
loader's pure data utilities to both historical modules. Only the build copy
of the hash file changes: initialize the scatter table at HashCreate so a
PRNG allocation failure rolls back the new table; release the temporary PRNG
after initialization; avoid reading bucket 512 after the last iteration.
The hash algorithm and the complete PRNG remain upstream implementations.
`sdk/mesa-historical/libdrm_util.c` supplies the zeroing allocator/free service
of upstream xf86drm.c without importing its OS/device-I/O personality.

## Round 10 source recovery

The complete original `xc/programs/Xserver/GL/dri/` directory is included
at this same pin, byte for byte. Git blob checks verify the connector
response before any file is written. Both revisions have the same DRIInfo
record and callback signatures (their dri.h differs only in identification
and author email), not the newer X server 1.7.7 DRIInfo 5.4 layout. No
server success stub or replacement DRI core is added. These units are not
yet selected by the kernel; native DIX window/resource dispatch, GLX visual
ownership and authenticated shared DRM mapping services still need binding.

## Round 12 continuation

The shared whole historical DRI server host view now builds from the
Trident branch's retained 2003 server revision. Its DRIInfoRec/callback ABI
is identical to this branch's original header (only notices differ), as
the original-record oracle verifies. Every build-copy adaptation and the
remaining production boundary are listed in
`../trident/PATCHES.md`, “Round 12 continuation: whole DRI server host view”.
This is a shared extension on the existing native X server, not a second
server or a production ViRGE DDX binding. No file in this snapshot changes.

The subsequent Round 12 view also builds the complete matching xf86dri.c and
drimodule.c alongside dri.c, and uses the shared native GLX/window/extension
services. See the new “Round 12: complete protocol/loader native view” section
in ../trident/PATCHES.md for every checked build-copy adaptation, bounded lock
behavior and remaining runtime owner/D5/cleanup boundary. Original files and
their manifests stay unchanged.

The optional native view now binds those complete units to the actual 22
server imports on the shared DRI1 DMA/SAREA device. See ../trident/PATCHES.md,
“Round 12: actual native DRI1 server imports”, for every checked lifetime,
allocation-scope and cleanup adaptation. The whole-server gate uses ViRGE's
actual `s3v` kernel name and KERNEL_SWAP method. The outer hardware owner is
still modeled; historical DDX/family/D5 admission remains unfinished.

The next continuation adds mandatory reserved-context allocation rollback and
native module/extension startup ordering to the shared whole DRI build view.
See ../trident/PATCHES.md, “Round 12: complete original Trident DRI DDX build
view”, for the complete adaptation list. The two new version imports and
exact owner register descriptor service are shared. ViRGE's original family
DDX unit is still unbound; no production admission is implied.

## Round 12: complete original ViRGE DRI DDX native binding

The subsequent checked `generate_s3v` view in
`src/kernel/drivers/video/historical/dri_server.py` now compiles every
definition of `s3v_dri.c`, with blob-verified `s3v_dri.h` and `s3v_common.h`,
alongside the same three whole historical server units and shared native X
server. Nothing in `upstream/`, its archive or manifest changes. No section
GC hides imports. The newer 2D driver record is never reinterpreted.

Every build-copy addition/correction:

- Replace the OS/DDX umbrella includes with the private native adapter;
  prefix DRI and externally visible family/libdrm names, resolve actual
  loader symbols and use the matching PCI record vocabulary. Retain all
  disabled source bodies. GLX EXT spelling aliases are the existing
  equivalent token values. Replace the visual-count assert with checked
  allocation cleanup and failure; introduce no panic path.
- Check exact native screen/backend/generation and a separate retained
  family record; validate RGB565, owner framebuffer size, the original
  16 MiB register-base displacement and 64 KiB register extent, bus ID and
  nonoverlapping/aligned front/back/depth/texture layout before binding.
  ScreenInit/Finish refuse repeated calls and Close is idempotent.
- Check bus-string allocation, unavailable version, the first AddBufs count
  and MapBufs failure. Route setup errors through complete family Close
  and leave failed shared-server initialization's own rollback intact.
- Fill the original INIT's missing back/depth dimensions/pitches and
  texture offset from the validated family layout. Require the complete
  native INIT record to match the already initialized original DMA module;
  never initialize another module/device or grant submission through INIT.
  Clear the complete DDX private SAREA rather than sizeof(pointer). This
  does not solve the incompatible client/kernel SAREA layout or synchronize
  their dirty/vertex_prim fields.
- Request PCI bus mastering through the existing display owner's bounded
  callback and propagate failure. Keep IRQ install and scatter/gather code
  disabled exactly as upstream; no invented IRQ/SG success provider exists.
- Keep all three original GLX allocation arrays and the shared server's
  visual copies until guarded Close succeeds. Verify actual GLX staging
  and release the arrays/pointers exactly once.
- Require shared idle/revoke before original CLEANUP and buffer unmap.
  Refuse to free any DDX state if a lower cleanup callback fails; invalidate
  the earlier drain proof, quarantine and retry idle/revoke. Preserve
  cleanup authority after liveness loss. Native buffer views own their
  descriptor/list independently and expose staging only, never hardware
  DMA pages or the address table. Forged records cannot free storage.

The native loader now resolves 28 actual DRM imports, including AddBufs,
MapBufs, UnmapBufs and CommandWrite. Tests link the original DMA inclusion
once, check every linked object's strong symbols with nm, and exercise all
17 native setup allocation failures, version/INIT/PCI-owner refusal,
eight original GLX templates, an actual context, busy/revoke and post-preflight
cleanup retention, mutable-return-field cleanup and canonical i686/no-FPU.

This remains an explicit production admission hold. Native descriptor
pointers are kernel-private records and cannot be copied into a client
transport. Physical-owner binding, full D5 state/resource validation,
client SAREA synchronization, real aliases/revoke and 2D hand-back are still
required. Original rendering callbacks and disabled hardware paths retain
their upstream limitations; no runtime hardware 3D or image inclusion is
claimed.

Round 13 supersedes the packaging hold above: the complete generated original
ViRGE DRI DDX and record adapter join S3.CKM, together with the original DMA
unit and narrow verifier. The kernel carries one matching historical DRI
server/DMA core, imported through K2's versioned X server library. No second
DDX server or included-.c copy is linked; nm checks both family and shared
objects. Native creation uses the preallocated DIX tickets, context-first
private allocation and retained rollback list documented in the matching
Trident PATCHES.md. Original source bytes remain unchanged. Packaging does
not grant physical 3D admission; full D5/client/SAREA/2D integration remains.

Round 18 (2026-11-28, lead decision 4): the original off-screen arithmetic of `s3v_driver.c` (lines 1630-1688,
`S3V_BUFFER_ALIGN` 0xfff) is an upstream bug that this port does not carry into the runtime. Each of texture heap,
depth buffer and back buffer is placed at `(previous - size + 0xfff) & ~0xfff`, which rounds UP: on a 4 MiB board at
800x600x16 with the default 640 KiB heap it gives back 0x18c000, depth 0x276000, texture 0x360000, so the depth
and back buffers overlap by 0x600 bytes and the heap covers the hardware cursor at `videoRambytes - 1024` (the
source's own comment is `FIXME: alignment`). The upstream bytes are unchanged; the physical owner computes the
layout with the CiukiOS planner `src/kernel/drivers/video/historical/s3v_layout.c` instead and passes it to
`s3virge_dri_open_native` (and the DDX's `texOffset/depthOffset/backOffset` are taken from that same result):
every size is rounded UP to a page and every offset is placed by subtracting from the previous one, so all are exact
page multiples, nothing overlaps, and the heap ends at the last page that contains no cursor byte. The defaults
(248 KiB on 2 MiB, 640 KiB on 4 MiB) shrink to what fits (at least 64 KiB); an explicit size that does not fit is
refused. 3D is offered only at 16 bits per pixel and at most 1024 wide (the verifier's range).
