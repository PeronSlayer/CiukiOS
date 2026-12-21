# Mesa 7.11.2 shared classic core: changes to upstream code

The vendored files stay byte-identical to `MesaLib-7.11.2.tar.bz2` (SHA-256 in
`UPSTREAM.json`). A listed change is a unified diff in `sdk/mesa/patches/`,
applied exactly (`patch --fuzz=0`) by `sdk/mesa/build.py` (`CORE_PATCHES`,
`core_patched`) to a copy in `build/external/mesa-7.11.2-core-ciuki/`, which
every classic driver, profile (host, ciuki-i686, PE) and test tier compiles in
place of the vendored file. Driver-specific changes are listed beside their
driver (`I915-PATCHES.md`).

| File | Patch | Change | Origin |
| --- | --- | --- | --- |
| `src/mesa/program/prog_cache.c` | `sdk/mesa/patches/0001-mesa-dont-memcmp-off-the-end-of-a-cache-key.patch` | `struct cache_item` keeps its key's size; `_mesa_search_program_cache` compares it before `memcmp` (the `last` shortcut and the bucket walk); both insert functions record it | Backport of upstream Mesa commit `c4629ad3f9440ec7ad3d9f4881d0aba41a93f2f5` ("mesa: don't memcmp() off the end of a cache key.", Chris Forbes, authored 2013-04-01, committed to master 2013-04-06, Reviewed-by Paul Berry, marked a stable-branch candidate; parent `302f53dc2059`; Mesa 21.3.9 `prog_cache.c` 179-191 still has it). Commit checked 2026-11-25 on the Android mirror of Mesa's history, https://android.googlesource.com/platform/external/mesa3d/+/c4629ad3f9440ec7ad3d9f4881d0aba41a93f2f5 (one file, hunks `-37,6 +37,7`, `-174,7 +175,8`, `-183,7 +185,10`, `-207,6 +212,7`, `-235,6 +241,7`, identical to the listed patch); review thread https://lists.freedesktop.org/archives/mesa-dev/2013-March/036949.html, .../2013-April/037012.html, .../2013-April/037121.html. The upstream diff unchanged; it applies to the 7.11.2 release file with no offset. |

## Why (fx-i915 round 7, lead directive)

Mesa 7.11.2's `_mesa_search_program_cache` (173-190) compared a cached key
with `memcmp(c->key, key, keysize)`, the size of the key being looked up: a
read past a shorter cached key. The fixed-function program keys differ in size
(`texenvprogram.c` `make_state_key` returns `offsetof(struct state_key,
unit[nr_enabled_units])`), so any classic context that keeps fixed-function
fragment programs reads beyond a heap block; Mesa 7.11.2's i915 context (E7221)
showed it under ASan in fx-i915 round 6, which then suppressed the report in
its test. The backport removes the read; the suppression is gone.

Test: `tests/host/test_mesa_prog_cache.py` (`tests/host/mesa_prog_cache_test.c`,
ASan/UBSan): the patched copy passes; the unpatched release file stops with
`heap-buffer-overflow` in `_mesa_search_program_cache` on both paths.

## fx-intelops Round 8: i810 native frontend (platform glue only)

No pristine Mesa source changed. `sdk/mesa/drivers/i810/i810.c` and
`i810_wire.c` connect the real original InitScreen/CreateContext/CreateBuffer/
MakeCurrent/UnbindContext/SwapBuffers/Destroy methods to the kernel's native
DRI records through private `glx_wire.h` requests. The complete configuration
list comes from original InitScreen; this is not a substituted renderer or
in-kernel Mesa. Failed creation rolls native PREPARE back. Rebound compares
server/connection generations and reinstalls the records for surviving real
Mesa objects after a file/lease transition. The old copied verifier explicitly
refuses this transport, preserving its existing personality.

A newly tested failure before the texture group was installed exposed a heap
whose swapped-list head lived inside the soon-freed i810 context. The native
loader now destroys that unpublished heap through original driDestroyTextureHeap
while its head is live; normal shared-group lifetime is unchanged. This fixes
the entire pre-group failure path, including context-commit/OOM failures.
Read-only QUERY capability contexts have no opened DRM file: they skip the
native GLX handshake while retaining the actual Mesa visual/context API and
the existing prohibition on hardware operations. The WGL capability/window
regression exercises this alongside ordinary rendering contexts.

## fx-intelops Round 9 private transport corrections

No original Mesa unit changed. drivers/i810/glx_wire.h (private, uninstalled)
documents HELLO's output-only epoch/connection and CONFIG-needed flag. Native
module no-DRI returns ENODEV, so frontend fallback on EOPNOTSUPP continues to
mean transport absent. Kernel admission is shared with the copied verifier;
Mesa i810EmitDrawingRectangle's DR3 (width/height, one past the last pixel
on an inclusive hardware maximum; "exclusive" corrected in Round 10) stays
accepted. The kernel
keeps no texel copy: module clients share the original AGP texture heap, one
owner at a time; a claim empties it and answers -ESTALE, and sdk/mesa/device.c
(CiukiOS glue, not a Mesa unit) replays every uploaded granule from the
process's RAM image and retries the request (bounded), as a DRI1 client
re-uploads textures another context kicked out (driAgeTextures). The
original heap capacity is retained.

## fx-intelops Round 10 (review r3 findings 2 and 5)

No original Mesa unit changed. i810state.c:660-667's DR3 stays accepted; the
kernel module gives each client one guard scanline after its depth plane
(third_party/linux-dri1-drm/i810/PATCHES.md, Round 10). sdk/mesa/device.c
(CiukiOS glue) documents its replay bound: a request still -ESTALE after four
replays (four claims by other processes, each between a replay and its
retry) returns -ESTALE to the driver, and i810FlushPrimsLocked ignores
DRM_I810_VERTEX's result (i810ioctl.c:407-409, 454-456), so that batch is
dropped from the frame. The heap scrub on a claim is a CiukiOS isolation
addition, now limited to the granules written since the previous claim.
