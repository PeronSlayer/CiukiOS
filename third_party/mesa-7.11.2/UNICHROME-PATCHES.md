# Mesa 7.11.2 unichrome classic driver: memory-safety fixes of upstream code

The unichrome driver (`src/mesa/drivers/dri/unichrome/`) is compiled from the
vendored tree, changed in place. `UPSTREAM.json` keeps each file's
`MesaLib-7.11.2.tar.bz2` SHA-256, and `docs/validation/fx-mesaunichrome.md`
("Upstream modifications") lists every changed hunk by its first changed new
line. This file records the hunks that fix memory-safety defects of the
upstream code itself, not platform adaptations. The driver was dropped after
Mesa 7.11 ([Mesa 8.0 release notes](https://docs.mesa3d.org/relnotes/8.0.html):
DRI drivers without DRI2 removed), so none of these has an upstream fix to
backport.

| File and new lines | Defect | Change | Origin and test |
| --- | --- | --- | --- |
| `src/mesa/drivers/dri/unichrome/via_tex.c:388`, `:397` (`viaSwapOutWork`) | `done += s->size` ran after `viaMoveTexBuffers(vmesa, &s, 1, VIA_MEM_SYSTEM)` had freed `s` (`via_free_texture` -> `via_do_free_texture` -> `FREE(t)`): a 4-byte read of freed memory that steers the eviction loop's `done`/break decision. Upstream line 396; the function is identical in the pristine tarball (`via_tex.c` SHA-256 `aee039b70bd224a6291f76f07a2803ab214a58c208010861c0a56a3f631c2f83`) | `GLuint moved = s->size;` before the move, `done += moved;` after it | CiukiOS fix, fx-chromefin Part 17 (2026-12-22, review r8 finding 3). AddressSanitizer reported `heap-use-after-free` in `viaSwapOutWork` on texture eviction; `tests/host/mesa_unichrome_wgl_test.c` `composed_case` evicts three textures under ASan and fails with the upstream line restored |
| `src/mesa/drivers/dri/unichrome/via_tex.c:40`, `:910` (`viaFreeTextureImageData`) | An image the core stored without driver texture memory (`_mesa_store_teximage3d`) was never freed (upstream only nulled `Data`) | freed through the core's `_mesa_free_texture_image_data` | CiukiOS fix, fx-i740 round 8 (2026-11-29), recorded in `docs/validation/fx-mesaunichrome.md`; LeakSanitizer in `tests/host/win32/d3d9/build.py --driver unichrome --sanitize` |
