# Shared X.Org server import

The single pristine xorg-server 1.7.7 inventory, original release paths and
hashes are in UPSTREAM.json and SHA256SUMS. See PATCHES.md for compilation
views and src/kernel/drivers/video/xddx/ for shared services. VESA, ViRGE
and Savage use this same import; no upstream/ or separate VBE tree exists.
The original `xorg-server-1.7.7.tar.bz2` is retained here; the host inventory
gate checks its hash and every imported file against its original path.


The shared GC record and rectangle/span clipping views also come from this
inventory. Their checked native CPU dispatch is in `xddx/gc.c`; other GC
operations and GC/window lifecycle remain unfinished. See PATCHES.md for
all view changes and the borrowed-record boundary.


The shared native scratch-GC slice also imports original `mi/migc.c`
(see UPSTREAM.json/SHA256SUMS). Its generated pixmap-only composite clip
and cleanup routines support checked native GC lifetime/client regions;
full Window/protocol GC dispatch is not supplied by this slice. Every
selection/check is listed in PATCHES.md.

`native_fbbitmap.c` selects bitmap-to-region conversion from that same
original `src/fbpixmap.c`; the checked shared boundary supports bitmap
scratch-GC clips and Screen.BitmapToRegion without retaining source pixmaps.
See PATCHES.md for the allocation/access adaptations.
