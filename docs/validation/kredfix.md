# kredfix: host kernel suite reds after the Radeon 3D merge

Sources: the kernel build script's recipe loop for drivers/video/radeon2d/mesa/build.py,
docs/validation/fx-gap61-gpufam.md, the native-layout contract in docs/design and
scripts/native_layout_inventory.py (classification rules).

## Radeon DRI1 sources

The Radeon DRI1 port (mesa/port.c, verifier.c, transport.c plus the unmodified
upstream units) is already compiled into the kernel: the build script runs the
recipe `drivers/video/radeon2d/mesa/build.py` and links one object exporting
only radeon_mesa_*. The test's graph reader only recognised recipes one level
below drivers/video (`drivers/video/<family>/build.py`), so it missed the nested
recipe. Decision: the expectation was right (every in-tree video source is part
of the build graph); the reader was wrong. It now accepts nested recipe paths.
The attempt-file test preprocesses nested-recipe sources with that recipe's own
include path (as the kernel build does), because port.h includes
ciuki_radeon_linux.h from mesa/include.

Compile proof: every recipe source compiled with the kernel CFLAGS
(-Wall -Wextra -Werror, -Wframe-larger-than=4096) and the recipe flags, then
combined; exit 0.

## Native layout classes

The manifest keys hits by (path, sha256 of line text and tags). Stale
fingerprints (edited lines) were dropped and every new hit was classified by
what it does: path literals by their folder (licences, firmware, fonts,
settings, DOS, Win32, Programs/Games, Windows compatibility spellings, the user
Documents alias), command/desktop vocabulary and API names as lexical
references, URLs and comments as incidental, test fixtures as test
infrastructure, Windows file formats as retained formats.
