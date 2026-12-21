# fontsproto 2.1.0 (X font records)

The X font records the xorg-server 1.7.7 fb/mi GC layer of the one native X
server names (fx-intelops round 3): `FontRec`, `CharInfoRec`,
`FontPathElementRec`, `FPEFunctionsRec` and the glyph padding macros, used
by fb's glyph code (fbglyph.c, fbPolyGlyphBlt/fbImageGlyphBlt), mi's text
(mipolytext.c), dix/gc.c's GC font and dix/dixfonts.c CloseFont.
`third_party/xorg-server-headers/ciuki/fbmi_generate.py` (`fonts()`) copies
their text into the generated `native_fbmi.h`; nothing here is compiled
directly.

Upstream release: fontsproto **2.1.0** (xorg-server 1.7.7 configure.ac 748
requires `fontsproto` without a minimum version; this release is pinned),
archive
<https://www.x.org/archive/individual/proto/fontsproto-2.1.0.tar.bz2>,
downloaded 2026-12-19, SHA-256 in `SHA256SUMS` and `UPSTREAM.json`.

The four headers and `COPYING` are byte-identical to the archive members
(`tests/host/test_intel_uxa.py` checks the generated view against them
through `fbmi_generate.py --check`). Licence: MIT/X11 (`COPYING`).
