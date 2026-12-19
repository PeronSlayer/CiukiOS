# libXfont 1.4.1 (GetGlyphs and the font pattern cache)

Two units of the font library xorg-server 1.7.7 links (fx-intelops round 3),
for the fb/mi GC layer of the one native X server:

- `src/util/fontutil.c` `GetGlyphs` (declared by xorg-server 1.7.7
  `include/dixfont.h` 122): the glyph lookup fb's and mi's text paths call;
- `src/util/patcache.c` whole: `RemoveCachedFontPattern` and the rest of the
  pattern cache dix/dixfonts.c `CloseFont` references.

`third_party/xorg-server-headers/ciuki/fbmi_generate.py` writes them, with
their includes replaced by the generated `native_fbmi.h`, to
`third_party/xorg-server-headers/ciuki/fbmi/fontutil.c` and `patcache.c`
(listed in that directory's PATCHES.md section). The native server opens
no fonts, so no GC carries a font; the code is the complete upstream path
for a GC that would.

Upstream release: libXfont **1.4.1** (xorg-server 1.7.7 configure.ac 749
requires `xfont` without a minimum version; this release is pinned), archive
<https://www.x.org/archive/individual/lib/libXfont-1.4.1.tar.bz2>,
downloaded 2026-12-19, SHA-256 in `SHA256SUMS` and `UPSTREAM.json`. The
files are byte-identical to the archive members. Licence: MIT/X11 and the
other notices in `COPYING`.
