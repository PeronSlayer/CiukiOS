# CiukiOS port of Wine 10.0 GLU

The selected SGI implementation files retain their copyright and permission
notices. `UPSTREAM.json` records their original byte hashes. `vendor/glu.h`
is the unmodified public-domain Wine/mingw-w64 header; the public CiukiOS
header declares only the implemented subset. No file includes another `.c`.

Local algorithm changes:

- `mipmap.c`: bound input dimensions and pixel-store row/skip values to 4096.
  Reject null buffers and incorrect texture targets. Route 2D mipmaps through
  the upstream generic ushort path, also used by 1D and bitmap mipmaps. The
  optimized typed NPOT resamplers in Wine 10.0 lose the last row in the
  3×2-to-4×2 RGB constant-image oracle. Count unpacked components when scaling
  packed formats. All generated uploads go through the existing OpenGL DLL.
  Use its actual GL_MAX_TEXTURE_SIZE for closest-fit calculation; proxy
  textures are unavailable in this renderer and must not poison GL error state.
  Convert the ushort working mip images into unsigned-byte uploads because
  the existing renderer accepts byte components and packed 565, not plain
  ushort components. Preserve and restore unpack alignment on every path.
  Indexed, stencil and depth mipmaps return GLU_INVALID_ENUM explicitly.
  The renderer has no swap-bytes or LSB-first pixel-store states. Use their
  fixed false defaults without querying or setting unsupported GL tokens.
  Alignment, row lengths and skips still come from the actual current context.
- `tess.h`, `tess.c`: add private input counters, limit polygons to 8192 input
  vertices, reject nonfinite coordinates/properties/normals, and check winding
  values before conversion to unsigned. Stop accumulating a polygon after
  allocation failure, so a later cache retry cannot overwrite its mesh.
  Unwind partial sweep structures and mesh on nonlocal allocation failure.
  Local allocation failures in EndPolygon use the same cleanup label without
  jumping into the function's own compiler jump buffer (which is unsupported).
- `sweep.c`: use a correctly typed dictionary comparator adapter; free partial
  sentinel/region allocations; clear completed sweep pointers and provide an
  abort cleanup for the dictionary, regions and priority queue.
- `quad.c`: bound stacks/loops to 4096; reject nonfinite or excessive radii,
  heights and angles. Preserve upstream's fixed 240-entry angular cache
  limit (239 subdivisions) and existing error callbacks.

Private compatibility headers replace Wine platform headers with the existing
CiukiOS Win32 and GL APIs. Heap requests larger than 64 MiB fail normally.
The release build omits upstream internal invariant assertions; host builds
keep them and use ASan/UBSan with the host CRT's sanitizer-aware jump buffer.
A separate unsanitized oracle exercises the target's private five-pointer
compiler jump buffer. Neither buffer crosses a public ABI.
The small target CRT uses scalar x87 trigonometry and
square root and byte copy/fill.

`util.c` supplies authored error/version/extension strings. No NURBS stubs,
Wine debug infrastructure or assertion-based NURBS entry points are linked.
