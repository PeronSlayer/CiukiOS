# fx-emfunits — physical units in Win32 metafile playback

Directive: `docs/directives/fx-emfunits.md`. Host evidence only.

## Source and decision

Microsoft's [SetMapMode reference](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-setmapmode)
defines the five fixed physical mapping modes below. All have positive x
pointing right and positive y pointing up.

| Mode | Logical unit | Units per inch | Rounded units per 100 metres |
| --- | --- | ---: | ---: |
| MM_LOMETRIC | 0.1 mm | 254 | 1,000,000 |
| MM_HIMETRIC | 0.01 mm | 2,540 | 10,000,000 |
| MM_LOENGLISH | 0.01 inch | 100 | 393,701 |
| MM_HIENGLISH | 0.001 inch | 1,000 | 3,937,008 |
| MM_TWIPS | 1/1440 inch | 1,440 | 5,669,291 |

`sdk/win32/gdi32/metafile.c:emf_frame` computes reference pixels per 100 metres
from the header's pixel and millimetre dimensions. `emf_ref` divides logical
coordinates times that density by logical units per 100 metres. Its English
divisors were 3,937,008 and 39,370,079, making English-mode output one tenth
of the required size. Use 393,701 and 3,937,008, matching the existing native
player in `apps/libdeskui/metafile.c`. Retain the existing integer rounding,
metric and twips divisors, origin handling and y inversion.

WMF playback delegates mapping to `SetMapMode` in
`sdk/win32/gdi32/objects.c`, whose existing units-per-inch values already
match the table. It needs no production change.

## Verification design

The gdi32 host test independently encodes WMF and EMF records using the
native player's fixture helpers. For each physical mode, it draws a half-inch
red square within a one-inch frame at 96 pixels per inch, with a nonzero
window origin and a viewport origin below the square. Every pixel must match
the expected 48 by 48 red square on white. EMF playback also translates the
destination rectangle, checking both axes, y orientation and frame placement.
This uses the same physical-size oracle as the native player's mapping tests,
without copying production divisors into the test.

Exact commands, outcomes and integration limits are recorded in
`build/codex/fx-emfunits-report.md`.

The regression fails with the original English divisors at EMF mode 4,
pixel (3,5). With the corrected divisors, all 20 gdi32 tests pass, including
the ten WMF/EMF physical-mode cases, pinned frames and the i686 instruction
audit. The gdi32 harness retains its existing sanitizer configuration.
The native test prints its PASS result, then fails during LeakSanitizer
shutdown because the sandbox does not permit the required ptrace operation.
An additional leak-enabled gdi32 run encounters the same runtime restriction;
neither run is counted as a sanitizer pass.
