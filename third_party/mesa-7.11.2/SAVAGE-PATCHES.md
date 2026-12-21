# Savage texture upload changes

Upstream: [Mesa 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2),
archive SHA-256 `57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357`.
The existing vendored port is preserved. Its original source pin in
`UPSTREAM.json` is unchanged. `sdk/mesa/build.py` applies
`0011-savage-dirty-texture-upload.patch` with `--fuzz=0` to a content-addressed
copy of the complete `src/mesa/drivers/dri/savage/savagetex.c` in every
host/native/PE profile. No replacement texture renderer or new source import.

Changes in that patch (fx-hlslow):

- Compute the number of tiles as the product of two rounded dimensions.
  The original left-associated multiply/divide overcounted, e.g. 17 instead
  of 16 for 128x128 at 16 bits. This prevented `savageMarkDirtyTiles` from
  accepting the vector. Compute each mip's count from that mip's image,
  rather than the previous iteration's image.
- Use an unsigned mask when marking tile 31.
- Submit Mesa's buffered readers before overwriting a resident allocation
  that its command buffer names. Always submit before newly allocated
  storage is reused, including partial overlap with an evicted allocation.
  Replace the DRM-minor upload wait branch with the port's verified
  per-page reader tickets. The loader still reports DRM 2.2, preserving
  batching without an extra event on every texture bind.
- Keep the original `savageUploadTexLevel` and subtile copier. For complete,
  uncompressed 2 KiB tiles, transport contiguous dirty runs through the
  existing `cm_texture_update`, then consume the dirty vector. New storage
  is transported whole. Compressed, tiny and incomplete layouts are marked
  whole and retain the whole-object transport, so consuming other vectors
  cannot lose a later update. No cache invalidation register sequence changes.

The kernel tracks both validated texture units, complete mip footprints,
card and AGP heaps, inherited state and rejected command prefixes by the
existing physical command-buffer tickets. It conservatively rounds to
4 KiB pages. Reads, framebuffer access and teardown keep their full barriers;
WC write drains, uncached fallback and AGP cache writeback are retained.
See [validation](../../docs/validation/fx-hlslow.md) for sources, evidence and
hardware limits. Tests: `tests/host/test_mesa_savage.py` and the Mesa transfer,
async and owner cases in `tests/host/test_render3d.py`.
