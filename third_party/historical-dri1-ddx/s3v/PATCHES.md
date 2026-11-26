# Upstream preservation

No changes to any recovered upstream file. The snapshot covers the complete
original family directory, including Imakefile, manual and development notes.
It is a locally packed subset of the preserved CVS conversion, not a complete
XFree86 distribution or an upstream release archive.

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
