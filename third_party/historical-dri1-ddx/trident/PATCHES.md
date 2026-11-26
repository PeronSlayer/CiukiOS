# Upstream preservation

No changes to any recovered upstream file. The snapshot covers the complete
original family directory, including Imakefile and manual. It is a locally
packed subset of the preserved CVS conversion, not a complete XFree86
distribution or an upstream release archive.

The shared-record host/target oracle includes the original headers. No old
DDX translation unit is yet selected by the production kernel. The existing
Trident 2D owner is preserved; the recovered old server's DRI services must
be adapted through xddx before runtime admission.

## Round 10 source recovery

The complete original `xc/programs/Xserver/GL/dri/` directory is included
at this same pin, byte for byte. Git blob checks verify the connector
response before any file is written. Both revisions have the same DRIInfo
record and callback signatures (their dri.h differs only in identification
and author email), not the newer X server 1.7.7 DRIInfo 5.4 layout. No
server success stub or replacement DRI core is added. These units are not
yet selected by the kernel; native DIX window/resource dispatch, GLX visual
ownership and authenticated shared DRM mapping services still need binding.

## Round 12 continuation: whole DRI server host view

`src/kernel/drivers/video/historical/dri_server.py` verifies all four original
Git blobs and generates complete compilation copies of dri.c, dri.h,
dristruct.h and sarea.h. No original definitions are removed; no section GC
is used in the complete-module link. Every DRI token is namespaced with
`gpuhist_`. OS includes are supplied by private dri_native.h and the one
native xddx server. Array-style old privates use separate legacyPrivates
slots, never the keyed DIX storage. DRIContextType is intptr_t for the 64-bit
host view (unchanged int width on i386); old libdrm type spellings alias the
existing 32-bit DRM tokens. Protocol 4.1.0 matches the retained original Mesa
xf86dristr.h. No newer DRIInfoRec is cast to the historical record.

The checked view adds screen/record extent preflight; closes fd after private
allocation OOM; frees private storage on all four original screen setup
transport failures; publishes fd only after success; destroys the hardware
context after context-private OOM; propagates native AddResource OOM through
the existing original destructors; checks resource-type and handler creation;
refuses repeated extension initialization; avoids indexing drawable slot -1
before first assignment; makes info destruction NULL-safe; uses a typed NULL
box in REGION_INIT; and removes unconditional debug printf/strerror dependency.
All changes are build-copy adaptations, listed here as CiukiOS additions.

The gate uses actual native resource, legacy-private and callback services,
with an explicit host DRM model and borrowed GLX visual table. The 47-export
module passes screen/context/drawable/clip/client-death and tested setup/OOM
paths, namespace collision checks and canonical i686/no-FPU compilation.
This is the entire dri.c unit; drimodule.c and xf86dri.c are still not built
or bound, so it is not the complete extension/loader/protocol provider.
It is not included in a production recipe. Actual GLX registration, original
DDX/DRM binding, generation reset, full error-retention/lock audit, SAREA and
display-owner/D5 execution remain open. No model operation grants a runtime
hardware lease and no successful DRM stub is added to the kernel.
