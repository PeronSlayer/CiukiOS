# CiukiOS system icons

The official CiukiOS system icon family is based on **Tango Icon Theme 0.8.90**.
It provides the desktop's shared visual vocabulary for applications, files,
folders, storage and controls. Computer, About and other CiukiOS identity icons
incorporate the owner's approved portrait of **Ciuki**, the dog to whom this
operating system is dedicated.

## Source and license

- Upstream release: [Tango Icon Theme 0.8.90](https://tango.freedesktop.org/releases/).
- Original archive: [tango-icon-theme-0.8.90.tar.gz](https://tango.freedesktop.org/releases/tango-icon-theme-0.8.90.tar.gz).
- Vendored archive: `upstream/tango-icon-theme-0.8.90.tar.gz`.
- Archive SHA-256: `6e98d8032d57d818acc907ec47e6a718851ff251ae7c29aafb868743eb65c88e`.
- Upstream license statement: [COPYING](upstream/COPYING), which releases the
  icons into the **Public Domain**.
- Upstream authors: [AUTHORS](upstream/AUTHORS).

Tango's authors are Ulisse Perusin, Steven Garrity, Lapo Calamandrei, Ryan Collier,
Rodney Dawes, Andreas Nilsson, Tuomas Kuosmanen, Garrett LeSage and Jakub Steiner.
CiukiOS preserves these credits even though the upstream icon release does not
require attribution. Its Public Domain declaration applies to the upstream
icons; this document does not relabel it as a different license such as CC0.

The desktop retains the complete Tango 0.8.90 vocabulary as its default
family; selected Haiku application icons fill subjects Tango lacks (see below). This family does not import extracted Microsoft
Windows or Apple Macintosh icons. It does not imply an endorsement by Tango's
authors.

## Ciuki identity

The portrait in [`assets/brand/ciuki-logo.png`](../brand/ciuki-logo.png) remains
the exact approved original. Its [provenance](../brand/generation.md) and
[identity requirements](../brand/README.md) are maintained separately.
Deterministic size, format and palette conversions may place this portrait
within Computer and About icons; they must preserve its shape, pose and
colours. Do not redraw it, substitute a different dog, or use a rejected logo.

The Ciuki portrait and the CiukiOS composites are separate project assets.
They are **not** covered by Tango's Public Domain declaration merely because
they are displayed alongside or composed with Tango artwork. No new license
for the portrait is granted by this document. The original photograph remains
in the boot splash.

## System icon store (F2 desktop)

`apps/desktop/convert_icons.py` converts every PNG member of the vendored
Tango archive into a pinned baseline. `apps/desktop/system_icons.py` adds the
selected Haiku subjects to the production store file, `build/apps/desktop/tango.cis`, installed as
`/system/icons/tango.cis` next to `TANGO.TXT` (upstream COPYING), `AUTHORS.TXT`
and `CREDITS.TXT`. The desktop, libdeskui and every libdeskui application read
it at run time; no sprite is compiled into a binary.

- Original Tango baseline content (production supplements are described below): 246 names (214 Tango icons of actions, apps, categories, devices,
  emblems, emotes, mimetypes, places and status, plus the 32 frames
  `process-working-00` to `-31` of `animations/process-working`), each at 16,
  22, 32 and 48 pixels; 645 archive members.
- Conversion: 16, 22 and 32 px are the archive PNGs decoded exactly (standard
  library decoder, cross-checked against Pillow; 16-bit samples keep the high
  byte); the RGB of fully transparent pixels is stored as zero. Tango 0.8.90
  has no 48x48 PNGs: 48 px entries, and any missing size, are the integer area
  filter (overlap- and alpha-weighted average, premultiplied, rounded half up)
  of the nearest PNG size, larger preferred, computed by the reader with the
  same arithmetic as the converter.
- Size: 726,504 bytes (710 KiB) for 984 images, 738 QOI-coded and 246 derived.
  Only the index (24,524 bytes) is read at start; each icon is read and decoded on first
  use and then cached, about 9 KB of memory per 48 px icon.
- Pinned: store SHA-256
  `5892ae32d3f1a121c6fb06dc0d9848e00923fe080919e72ee42fad5612bfceb4`, decoded
  pixels SHA-256 `a8a5101d4c0953ea455dacaa5cb5844925659de7ab8f7ca1744ec4c7120904e2`,
  the archive SHA-256 and every member's SHA-256, in
  `apps/desktop/tango-store.json`. `make desktop` rebuilds the store and refuses
  a different result; `python3 apps/desktop/convert_icons.py --prepare-store`
  rewrites the record after a deliberate conversion change.

File format `CIUKICS1` version 1, little-endian:

| Part | Layout |
| --- | --- |
| Header, 48 bytes | magic `CIUKICS1`; u16 version 1; u16 header size 48; u16 name count; u16 image count; u8 sizes 16, 22, 32, 48; u32 offsets of names, images and strings; u32 strings length; u32 data offset; u32 data length; u32 notice offset (into the strings) |
| Names, 16 bytes each, sorted by `strcmp` | u32 name offset; u32 context offset (strings); u16 image index per size, `0xffff` for none |
| Images, 16 bytes each | u8 size; u8 encoding; u16 source image; u32 data offset; u32 data length; u32 FNV-1a 32 of the decoded R, G, B, A bytes |
| Strings | NUL-terminated ASCII names, contexts and the Tango licence notice |
| Data | encoding 0: a [QOI 1.0](https://qoiformat.org/qoi-specification.pdf) chunk stream without its 14-byte header and end marker, straight alpha, exactly size x size pixels; encoding 1 has no data: the area filter of image `source` |

The file ends at data offset plus data length; the reader rejects any other
length, out-of-range offsets, unsorted or unterminated strings and an image
whose checksum differs (that icon only). QOI is used for its short integer-only
decoder; its specification is by Dominic Szablewski, and the CiukiOS encoder
and decoder are original implementations of it.

`apps/libdeskui/icons.c` is the reader (`du_icon(name, size)`, see
`docs/desktop.md`); `apps/libdeskui/icon_map.c` maps CiukiOS objects (programs,
menu entries, toolbar actions, places, file extensions, status, dialogs,
devices, settings, window buttons) to Tango names. The identity name `ciuki`
is not in the store: it is the pinned portrait conversion
(`/system/assets/ciuki-portrait.xrgb`, `apps/desktop/convert_portrait.py`)
reduced with the same area filter, used for Computer, About and the Ciuki
button.

`startup.cia` is an optional decoded first-frame working set generated by
`apps/desktop/system_icons.py` from these same pinned store pixels and the
exact approved portrait conversion. It changes no icon or source license.
The image builder ships it through the existing system-icon payload list;
`MANIFEST.JSON` records its SHA-256. Atlas allocations retain at most 256 KiB
per process, plus a bounded static directory; ordinary fallback caches are
additional. Failures use the ordinary store/portrait loader.

Private format `CIUKIA01`, little-endian: a 32-byte header contains the
eight-byte magic, followed by six u32 fields: version (1), image count
(1–128), pixel-data offset (`32 + count * 80`), total file size (at most
262144), and two zero reserved fields. Each 80-byte directory entry contains
a nonempty NUL-terminated 64-byte icon name and four u32 fields: size
(16/22/32/48), pixel offset, FNV-1a of the RGBA bytes, and reserved (zero).
Names with the same size cannot repeat. Pixel ranges are consecutive,
nonoverlapping, and consume the whole file. Pixels are little-endian ARGB
(BGRA bytes); the checksum is checked before the first use of each image.
The reader handles short/interrupted reads and rejects malformed ranges.
It reads the header and directory first (5632 bytes in the current atlas).
A name/size miss never loads or allocates the pixel data; the small directory
remains available for a later hit, with no retained atlas descriptor. A later
hit reopens the read-only atlas and checks its bounded size again. On a hit it
loads the 171504-byte pixel block, checks the requested image checksum and
closes the descriptor. Cold hits take
three Linux reads or five CiukiOS reads under the regular-file 65536-byte
transfer cap. Warm hits issue no I/O. Qualified names and custom asset paths
use the original loader and its context checks.
The cache contains raw pixels, so theme changes need no invalidation. Live
replacement of the source store/portrait requires regenerating this derived
atlas and restarting affected processes; there is no runtime generation or
invalidation protocol. Per-image FNV detects corruption, not authenticity.
This atlas is derived renderer data; it is not a public SDK or wire ABI.

`apps/desktop/shell_icons.h`, the earlier set of 43 compiled-in sprites, is no
longer included by any production source; it remains verified until the
branches that still reference it are merged.

## Legacy 0.8 runtime assets

`scripts/build_ui_icons.py` records the selected sources and produces the
renderer data in `native/`. Conversion takes place during asset preparation;
the operating system does not decode PNG or SVG at runtime. The normal build
runs `python3 scripts/build_ui_icons.py --check` to reject changed sources or
stale generated output before packaging.

`native/ICONS.DAT` contains a 16-byte header: the eight-byte magic `CIUKICO1`,
then four little-endian 16-bit fields for icon count, width, height and reserved
value. This version contains 18 icons of 32 by 32 pixels, reserved value zero,
followed by 18,432 bytes of palette indices. The resource is stored at
`\SYSTEM\UI\ICONS.DAT` on the boot volume, alongside `CREDITS.TXT`,
`TANGO.TXT` and `AUTHORS.TXT`.

The graphical installer copies the complete source FAT16 volume, including
these resources and credits. The legacy nine-entry demonstration manifest is
not the source of the graphical HDD installer's file selection.

See [CREDITS.TXT](CREDITS.TXT) for the plain ASCII attribution shipped with
CiukiOS.

## Selected supplemental application icons

The pinned `upstream/haiku-icons.tar.gz` (SHA-256
`e956e60f84c12bd1d946a68c4df6f49c49ab7329365390c434e6dbbdb9a560b5`)
comes from [darealshinji/haiku-icons](https://github.com/darealshinji/haiku-icons).
Its exact [MIT license](upstream/HAIKU-LICENSE), copyright Haiku, Inc., and
[upstream source/author/trademark notes](upstream/HAIKU-README.md) stay beside
it. They ship as `HAIKU.TXT` and `HAIKU-AUTHORS.TXT` in `/system/icons`.
No Haiku logo or leaf is selected.

Two subjects supplement Tango: Clock and Minesweeper (fx-iconaudit replaced
the former Log Viewer, Serial Terminal, Registry Editor, System Monitor,
Resource Meter and System Information exports with Tango composites).
The archive is preserved; only selected exports enter the runtime store.
`system-store.json` pins this combined store independently of the original
Tango baseline above. `inventory.json` records object and drawing references,
prior stand-ins, generic fallbacks and source-size gaps. Preparation emits
only referenced PNGs at 16/32/48, and ships `MANIFEST.JSON` (set, source paths,
license and PNG hashes) plus `INVENTORY.JSON`. Runtime still uses the same
CIUKICS1 reader. Existing Tango pixels and identity sources are unchanged.

## Tango composites (fx-iconaudit)

Where Tango 0.8.90 has no single icon for a program, `system_icons.py`
`COMPOSITES` names a `tango-*` store entry made of two pinned Tango icons: the
base icon at each store size (16, 22, 32, 48) with a second icon, its largest
PNG area-filtered to 5/8 of the size, composited source-over on the
bottom-right corner (integer arithmetic, rounding half up), as the Computer +
portrait composite. These are deterministic conversions of Public Domain
Tango artwork, not new drawings; `system-store.json` records each recipe and
`MANIFEST.JSON` the Tango members it uses. The inventory of programs and their
icons is in [docs/validation/fx-iconaudit.md](../../docs/validation/fx-iconaudit.md).

See [the preparation contract](../../docs/design/system-icons.md) for source
research, selection, conversion, identity composition and host verification.
